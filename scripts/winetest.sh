#!/usr/bin/env bash
# Wine's conformance tests for DirectX on win98rw (docs/directx/winetest.md).
#   scripts/winetest.sh [fetch|build|run]...   (default: all three)
# fetch  downloads the test sources of the Wine release named below into
#        $b/wine/src (checked against tests/wine/SHA256SUMS); they are not
#        kept in the repository
# build  compiles one program per DLL with MinGW (DDRAW_T.EXE, DSOUND_T.EXE,
#        D3D8_T.EXE, D3D9_T.EXE) and WINETEST.EXE, the runner, then makes
#        $b/wine-hd.img (C:, everything from test.img plus the tests and
#        tests/wine/winetest.lst as WINETEST.LST) and $b/wine.img, a floppy
#        that starts DOS and runs W98RW and WINETEST from C:
# run    boots them in QEMU (Pentium III, 64 MiB, Sound Blaster 16) and
#        checks for "WINETEST: PASS"; the log is $b/logs/winetest.log
# Needs `make images` first. CPU=, B= as for the other scripts.
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$root/scripts/cpu.sh"
wine_tag=wine-11.0
url="https://raw.githubusercontent.com/wine-mirror/wine/$wine_tag"
w="$b/wine"
mingw=${MINGW:-i686-w64-mingw32-gcc}
# the test files of each program, as the tests' Makefile.in lists them
declare -A sources=(
    [ddraw]="d3d.c ddraw1.c ddraw2.c ddraw4.c ddraw7.c ddrawmodes.c dsurface.c refcount.c visual.c"
    [dsound]="capture.c ds3d.c ds3d8.c dsound.c dsound8.c duplex.c propset.c dsound_test.h"
    [d3d8]="device.c stateblock.c visual.c"
    [d3d9]="d3d9ex.c device.c stateblock.c visual.c utils.h"
)
modules="ddraw dsound d3d8 d3d9"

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
        if [[ -f $w/${up}_T.EXE && -z $(find "$w/src/$m" "$root/tests/wine/compat.h" "$root/tests/wine/support.c" "$root/tests/wine/include" -newer "$w/${up}_T.EXE" -name '*.[ch]') ]]; then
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
            # a 64-bit TEB field MinGW's TEB does not have (WoW64 only)
            if grep -q 'NtCurrentTeb()->GdiBatchCount' "$src"; then
                sed 's/NtCurrentTeb()->GdiBatchCount/0/' "$src" > "$w/tmp/$f"
                src="$w/tmp/$f"
            fi
            # MinGW's ksmedia.h and strmif.h define the same types unless
            # strmif.h (through dmo.h) comes first
            [[ $m/$f == dsound/dsound8.c ]] && extra=(-include dmo.h)
            $mingw -c "${cflags[@]}" "${extra[@]}" -I"$w/src/$m" -o "$w/obj/${m}_${f%.c}.o" "$src"
            objs+=("$w/obj/${m}_${f%.c}.o")
        done
        $mingw "${cflags[@]}" -o "$w/${up}_T.EXE" "$list" "${objs[@]}" "$w/obj/support.o" "${libs[@]}"
    done
    $mingw -Os -s -std=gnu11 -march=i486 -Wall -Wextra -Werror -o "$w/WINETEST.EXE" "$root/tests/wine/winetest.c" "$w/obj/support.o"

    # the hard disk: test.img's files and the tests
    local hd="$b/wine-hd.img" t="$w/tmp/img"
    rm -rf "$t" "$hd"
    mkdir -p "$t"
    mcopy -s -n -i "$b/test.img" '::/*' "$t/"
    rm -f "$t/AUTOEXEC.BAT" "$t/FDCONFIG.SYS" "$t/KERNEL.SYS"
    # and the DLLs that are kept off test.img (on the test run's IDE disk)
    for f in D3D8.DLL D3D9.DLL; do if [[ -f "$b/$f" ]]; then cp "$b/$f" "$t/"; fi; done
    # a 32-bit desktop, as Direct3D's windowed devices need one (an 8-bit
    # desktop takes none, on Windows 98 too); in the registry, so that the
    # tests that change modes and go back to the registry's come back to it
    printf 'REGEDIT4\r\n\r\n[HKEY_LOCAL_MACHINE\\Config\\0001\\Display\\Settings]\r\n"BitsPerPixel"="32"\r\n' > "$t/WINETEST.REG"
    truncate -s 64M "$hd"
    python3 - "$hd" <<'PY'
import struct, sys
heads, spt = 16, 63
def chs(lba):
    c, r = divmod(lba, heads * spt)
    h, s = divmod(r, spt)
    return bytes([h, ((min(c, 1023) >> 2) & 0xC0) | (s + 1), min(c, 1023) & 0xFF])
size = 64 << 11
start, count = 63, size - 63
entry = bytes([0x80]) + chs(start) + bytes([0x06]) + chs(start + count - 1) + struct.pack('<II', start, count)
with open(sys.argv[1], 'r+b') as f:
    f.seek(446); f.write(entry)
    f.seek(510); f.write(b'\x55\xaa')
PY
    mkfs.fat -F 16 -n WINETEST -g 16/63 -h 63 --offset 63 "$hd" $(( (64 << 10) - 32 )) >/dev/null
    cp "$root/tests/wine/winetest.lst" "$t/WINETEST.LST"
    mcopy -s -o -i "$hd@@32256" "$t"/* "$w"/*_T.EXE "$w/WINETEST.EXE" ::/
    # the floppy: DOS, then everything from C:
    local fd="$root/build/freedos"
    cp "$fd/boot.img" "$b/wine.img"
    for f in TEST.COM RESULT.TXT FDCONFIG.SYS; do mdel -i "$b/wine.img" "::/$f" 2>/dev/null || true; done
    printf 'FILES=40\r\nSHELL=A:\\COMMAND.COM A:\\ /E:512 /P\r\n' > "$w/tmp/FDCONFIG.SYS"
    printf '@ECHO OFF\r\nSET BLASTER=A220 I5 D1 H5 P330 T6\r\nC:\r\nW98RW /T TESTVXD.VXD\r\nW32RUN REGEDIT /S WINETEST.REG\r\nW32RUN WINETEST /T\r\nDONE\r\n' > "$w/tmp/AUTOEXEC.BAT"
    mcopy -o -i "$b/wine.img" "$w/tmp/FDCONFIG.SYS" "$w/tmp/AUTOEXEC.BAT" "$fd/COMMAND.COM" ::/
}

run() {
    local qemu=${QEMU:-qemu-system-i386} logs=${LOGS:-$b/logs}
    mkdir -p "$logs"
    local log="$logs/winetest.log"
    timeout "${WINETEST_TIMEOUT:-1800}" "$qemu" -cpu pentium3 -m 64 -display none -no-reboot \
        -nic none -monitor none -serial none -audiodev none,id=snd -device sb16,audiodev=snd \
        -debugcon "file:$log" -device isa-debug-exit,iobase=0xf4,iosize=0x01 \
        -drive "file=$b/wine.img,format=raw,if=floppy,snapshot=on" \
        -drive "file=$b/wine-hd.img,format=raw,if=ide,snapshot=on" -boot a || true
    grep -a '^WINETEST: ' "$log" || true
    if grep -aq 'WINETEST: PASS' "$log"; then
        echo "winetest: PASS"
    else
        echo "winetest: FAIL (log: $log)"
        tail -n 40 "$log"
        return 1
    fi
}

steps=("$@")
[[ ${#steps[@]} -gt 0 ]] || steps=(fetch build run)
for s in "${steps[@]}"; do
    case $s in
        fetch|build|run) $s ;;
        *) echo "usage: $0 [fetch|build|run]..." >&2; exit 2 ;;
    esac
done
