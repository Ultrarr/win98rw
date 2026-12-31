#!/usr/bin/env bash
# Wine's conformance tests on win98rw (docs/directx/winetest.md).
#   scripts/winetest.sh [fetch|build|run]...   (default: all three)
#   scripts/winetest.sh late WIN98-EXPORTS.tsv  (remakes tests/wine/late.lst)
# fetch  downloads the test sources of the Wine release named below into
#        $b/wine/src (checked against tests/wine/SHA256SUMS), and clones
#        that release's tree into $b/wine/tree (checked against its commit);
#        neither is kept in the repository
# build  compiles one program per DLL: the DirectX ones with MinGW's headers
#        (DDRAW_T.EXE, DSOUND_T.EXE, D3D8_T.EXE, D3D9_T.EXE, DSDMO_T.EXE), the system DLLs'
#        ones in Wine's own tree, by Wine's build, with its headers
#        (KERNEL32_T.EXE, USER32_T.EXE, GDI32_T.EXE, COMCTL32_T.EXE), and
#        WINETEST.EXE, the runner, then makes
#        $b/wine.img, a disk (C:) with everything from test.img plus the
#        tests and tests/wine/winetest.lst as WINETEST.LST, whose
#        AUTOEXEC.BAT runs W98RW and WINETEST
# run    boots them in QEMU (Pentium III, 64 MiB, Sound Blaster 16) and
#        checks for "WINETEST: PASS"; the log is $b/logs/winetest.log
# Needs `make images` first. CPU=, B= as for the other scripts.
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$root/scripts/cpu.sh"
wine_tag=wine-11.0
wine_commit=db11d0fe6a169c457e23d007e20404643d067aa8
url="https://raw.githubusercontent.com/wine-mirror/wine/$wine_tag"
w="$b/wine"
mingw=${MINGW:-i686-w64-mingw32-gcc}
# the test files of each program, as the tests' Makefile.in lists them
declare -A sources=(
    [ddraw]="d3d.c ddraw1.c ddraw2.c ddraw4.c ddraw7.c ddrawmodes.c dsurface.c refcount.c visual.c"
    [dsound]="capture.c ds3d.c ds3d8.c dsound.c dsound8.c duplex.c propset.c dsound_test.h"
    [d3d8]="device.c stateblock.c visual.c"
    [d3d9]="d3d9ex.c device.c stateblock.c visual.c utils.h"
    [dsdmo]="dsdmo.c"
)
modules="ddraw dsound d3d8 d3d9 dsdmo"
# the tests built in Wine's tree, by Wine's own build
tree_modules="kernel32 user32 gdi32 comctl32"
# what Wine's configure may leave out: the tests need none of it
wine_without="x freetype gstreamer wayland vulkan pulse alsa dbus cups gnutls sane usb v4l2 pcap krb5
              netapi sdl capi opencl oss udev unwind fontconfig inotify ffmpeg"

fetch() {
    mkdir -p "$w/src/include/wine"
    local f
    for f in include/wine/test.h include/wine/debug.h; do
        [[ -s $w/src/$f ]] || curl -sSfL --retry 3 -o "$w/src/$f" "$url/$f"
    done
    for m in $modules; do
        mkdir -p "$w/src/$m"
        for f in ${sources[$m]}; do
            [[ -s $w/src/$m/$f ]] || curl -sSfL --retry 3 -o "$w/src/$m/$f" "$url/dlls/$m/tests/$f"
        done
    done
    (cd "$w/src" && sha256sum --quiet -c "$root/tests/wine/SHA256SUMS")
    if [[ ! -d $w/tree/.git ]]; then
        rm -rf "$w/tree"
        git -c advice.detachedHead=false clone -q --depth 1 --branch "$wine_tag" \
            https://github.com/wine-mirror/wine.git "$w/tree"
    fi
    [[ $(git -C "$w/tree" rev-parse HEAD) == "$wine_commit" ]] ||
        { echo "winetest: $w/tree is not $wine_tag ($wine_commit)" >&2; exit 1; }
}

# The system DLLs' tests, built as Wine builds them (out of its tree, in
# $w/wbuild), then linked again with tests/wine/late.c and the thunks of
# tools/winelate.py, so that they start on Windows 98, and marked as
# Windows 4.0 programs (Wine marks them 5.2 or 6.0, which Windows 98 does
# not start).
tree_build() {
    local o="$w/wbuild" m targets=()
    mkdir -p "$o"
    if [[ ! -f $o/Makefile ]]; then
        local opts=() x
        for x in $wine_without; do opts+=("--without-$x"); done
        (cd "$o" && "$w/tree/configure" -q --enable-archs=i386 "${opts[@]}" >/dev/null)
    fi
    for m in $tree_modules; do targets+=("dlls/$m/tests/i386-windows/${m}_test-stripped.exe"); done
    # the parts tests/wine/skip.lst leaves out, patched into the tree's
    # tests (from their committed text, so make rebuilds only what changed)
    python3 "$root/tools/wineskip.py" tree "$w/tree" "$root/tests/wine/skip.lst" $tree_modules
    # the tests' objects again when tests/wine/tree.h changes (make does
    # not see it: it comes in by the command line)
    if [[ ! $o/tree.stamp -nt $root/tests/wine/tree.h ]]; then
        for m in $tree_modules; do rm -f "$o/dlls/$m/tests/i386-windows/"*.o; done
        touch "$o/tree.stamp"
    fi
    # Wine's own static libraries the tests link with are built as Wine
    # builds them, without tree.h (they need what __WINESRC__ declares)
    make -s -C "$o" -j"$(nproc)" i386_CFLAGS="-O2" \
        dlls/winecrt0/i386-windows/libwinecrt0.a dlls/msvcrt/i386-windows/libmsvcrt.a >/dev/null
    # tree.h reads the headers without __WINESRC__, so a few names (RT_* as
    # ANSI strings) give the tests warnings that GCC 14 makes errors
    local relax="-Wno-error=int-conversion -Wno-error=incompatible-pointer-types"
    make -s -C "$o" -j"$(nproc)" i386_CFLAGS="-O2 $relax -include $root/tests/wine/tree.h" "${targets[@]}" >/dev/null
    $mingw -c -O1 -Wall -Werror -o "$o/late.o" "$root/tests/wine/late.c"
    python3 "$root/tools/winelate.py" asm "$root/tests/wine/late.lst" "$o" > "$o/late.s"
    $mingw -c -o "$o/late_s.o" "$o/late.s"
    for m in $tree_modules; do
        local t="dlls/$m/tests/i386-windows" up=${m^^} cmd
        # Wine's own command for the stripped program, printed by make
        cmd=$(make -s -n -C "$o" -W "$t/testlist.o" "$t/${m}_test-stripped.exe" | tr -d '\\\n')
        cmd=${cmd/-o $t\/${m}_test-stripped.exe/-o $w/${up}_T.EXE $o/late.o $o/late_s.o}
        (cd "$o" && eval "$cmd")
        python3 - "$w/${up}_T.EXE" <<'PY'
import struct, sys
f = open(sys.argv[1], 'r+b')
d = f.read(0x400)
pe = struct.unpack_from('<I', d, 0x3c)[0]
opt = pe + 24
# MajorOperatingSystemVersion .. MinorSubsystemVersion
f.seek(opt + 40); f.write(struct.pack('<HH', 4, 0))
f.seek(opt + 48); f.write(struct.pack('<HH', 4, 0))
PY
    done
}

# tests/wine/late.lst again, from the exports of Windows 98's DLLs
# (tools/apigap.py exports of its SYSTEM folder; local only)
late() {
    local ref=${1:?usage: $0 late WIN98-EXPORTS.tsv} o="$w/wbuild" m exes=()
    for m in $tree_modules; do exes+=("$o/dlls/$m/tests/i386-windows/${m}_test-stripped.exe"); done
    {
        sed -n '/^#/p' "$root/tests/wine/late.lst"
        # late.c gives __iob_func itself
        python3 "$root/tools/winelate.py" list "$ref" "${exes[@]}" | grep -v $'\t__iob_func$'
    } > "$w/late.lst"
    mv "$w/late.lst" "$root/tests/wine/late.lst"
}

build() {
    local cflags=(-Os -s -w -std=gnu11 -march=i486 -DWINE_NO_LONG_TYPES -D_WIN32_WINNT=0x0601
                  -include "$root/tests/wine/compat.h" -I"$w/src/include" -I"$root/tests/wine/include")
    local libs=(-lddraw -ldsound -ld3d8 -ld3d9 -ldxguid -luser32 -lgdi32 -lole32 -loleaut32 -lversion
                -luuid -lwinmm -ladvapi32 -lmsdmo -ldmoguids -lksuser)
    mkdir -p "$w/obj" "$w/tmp"
    $mingw -c -O1 -Wall -Werror -o "$w/obj/support.o" "$root/tests/wine/support.c"
    for m in $modules; do
        local objs=() list="$w/obj/${m}_list.c" f up=${m^^}
        # up to date: no source, compat.h or support.c newer than the program
        if [[ -f $w/${up}_T.EXE && $w/${up}_T.EXE -nt $root/tools/wine_se.py &&
                $w/${up}_T.EXE -nt $root/scripts/winetest.sh && -z $(find "$w/src/$m" "$root/tests/wine/compat.h" "$root/tests/wine/support.c" "$root/tests/wine/include" "$root/tests/wine/skip.lst" -newer "$w/${up}_T.EXE" \( -name '*.[ch]' -o -name skip.lst \)) ]]; then
            continue
        fi
        {
            echo '#define STANDALONE'
            echo '#include <windows.h>'
            echo '#include "wine/test.h"'
            for f in ${sources[$m]}; do [[ $f == *.c ]] && echo "extern void func_${f%.c}(void);"; done
            echo 'const struct test winetest_testlist[] = {'
            for f in ${sources[$m]}; do [[ $f == *.c ]] && echo "    { \"${f%.c}\", func_${f%.c} },"; done
            echo '    { 0, 0 }'
            echo '};'
        } > "$list"
        for f in ${sources[$m]}; do
            [[ $f == *.c ]] || continue
            local src="$w/src/$m/$f" extra=()
            if [[ $m/$f == d3d8/device.c || $m/$f == d3d9/device.c ]]; then
                python3 "$root/tools/wine_se.py" "$m" "$src" "$w/tmp/$m-$f"
                src="$w/tmp/$m-$f"
            fi
            # a 64-bit TEB field MinGW's TEB does not have (WoW64 only)
            if grep -q 'NtCurrentTeb()->GdiBatchCount' "$src"; then
                sed 's/NtCurrentTeb()->GdiBatchCount/0/' "$src" > "$w/tmp/$f"
                src="$w/tmp/$f"
            fi
            # MinGW's ksmedia.h and strmif.h define the same types unless
            # strmif.h (through dmo.h) comes first
            # the parts tests/wine/skip.lst leaves out
            if python3 "$root/tools/wineskip.py" copy "$src" "$w/tmp/skip-$f" "$m" "$root/tests/wine/skip.lst"; then
                src="$w/tmp/skip-$f"
            fi
            [[ $m/$f == dsound/dsound8.c ]] && extra=(-include dmo.h)
            $mingw -c "${cflags[@]}" "${extra[@]}" -I"$w/src/$m" -o "$w/obj/${m}_${f%.c}.o" "$src"
            objs+=("$w/obj/${m}_${f%.c}.o")
        done
        $mingw "${cflags[@]}" -o "$w/${up}_T.EXE" "$list" "${objs[@]}" "$w/obj/support.o" "${libs[@]}"
    done
    tree_build
    $mingw -Os -s -std=gnu11 -march=i486 -Wall -Wextra -Werror -o "$w/WINETEST.EXE" "$root/tests/wine/winetest.c" "$w/obj/support.o"

    # the disk: test.img's files and the tests, booting into WINETEST
    local t="$w/tmp/img"
    rm -rf "$t" "$b/wine-hd.img" "$b/wine.img"
    mkdir -p "$t"
    mcopy -s -n -i "$b/test.img@@32256" '::/*' "$t/"
    rm -f "$t/KERNEL.SYS" "$t/COMMAND.COM"
    # a 32-bit desktop, as Direct3D's windowed devices need one (an 8-bit
    # desktop takes none, on Windows 98 too); in the registry, so that the
    # tests that change modes and go back to the registry's come back to it
    printf 'REGEDIT4\r\n\r\n[HKEY_LOCAL_MACHINE\\Config\\0001\\Display\\Settings]\r\n"BitsPerPixel"="32"\r\n' > "$t/WINETEST.REG"
    # the sizes of the window frame, which Windows 98 SE has in its registry
    # from the start: user32 sysparams puts back what it reads there
    sed -n '/WindowMetrics\]/,/^\r*$/p' "$root/tests/registry/base.reg" |
        sed 's/HKEY_USERS\\.DEFAULT/HKEY_CURRENT_USER/; s/\r*$/\r/' >> "$t/WINETEST.REG"
    cp "$root/tests/wine/winetest.lst" "$t/WINETEST.LST"
    cp "$w"/*_T.EXE "$w/WINETEST.EXE" "$t/"
    printf '@ECHO OFF\r\nSET BLASTER=A220 I5 D1 H5 P330 T6\r\nW98RW /T TESTVXD.VXD\r\nW32RUN REGEDIT /S WINETEST.REG\r\nW32RUN WINETEST /T\r\nDONE\r\n' > "$t/AUTOEXEC.BAT"
    source "$root/scripts/disk.sh"
    # room for a swap file that backs what the tests commit past the
    # 64 MiB of RAM (user32 msg: 64 MiB in each of two processes and
    # the copy between them); the file is at most half of the free room
    mkdisk_from "$b/wine.img" "$t" WINETEST 384
}

run() {
    local qemu=${QEMU:-qemu-system-i386} logs=${LOGS:-$b/logs}
    mkdir -p "$logs"
    local log="$logs/winetest.log"
    timeout "${WINETEST_TIMEOUT:-3600}" "$qemu" -cpu pentium3 -m 64 -display none -no-reboot \
        -nic none -monitor none -serial none -audiodev none,id=snd -device sb16,audiodev=snd \
        -debugcon "file:$log" -device isa-debug-exit,iobase=0xf4,iosize=0x01 \
        -drive "file=$b/wine.img,format=raw,if=ide,snapshot=on" -boot c || true
    grep -a '^WINETEST: ' "$log" || true
    if grep -aq 'WINETEST: PASS' "$log"; then
        echo "winetest: PASS"
    else
        echo "winetest: FAIL (log: $log)"
        tail -n 40 "$log"
        return 1
    fi
}

if [[ ${1:-} == late ]]; then
    late "${2:-}"
    exit
fi
steps=("$@")
[[ ${#steps[@]} -gt 0 ]] || steps=(fetch build run)
for s in "${steps[@]}"; do
    case $s in
        fetch|build|run) $s ;;
        *) echo "usage: $0 [fetch|build|run]..." >&2; exit 2 ;;
    esac
done
