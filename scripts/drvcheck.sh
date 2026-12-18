#!/usr/bin/env bash
# Installs drivers from the driver pack on a copy of the system disk in
# QEMU, restarts it and runs a check for each device's class (task G07 of
# docs/plan/vxd.md, docs/DRIVERPACK.md "Installing on a disk copy").
# Nothing it uses goes into the repository or into CI: the pack is
# fetched by scripts/driverpack.sh, as for `make system DRIVERPACK=all`.
#
#   drvcheck.sh [PROFILE...]   (default: every profile below)
#
# For each profile, in $b/drvcheck/PROFILE/:
#   1. disk.img, a sparse copy of the system disk ($b/system.img, or
#      DRVCHECK_IMG); the pack is drive D: (pack.img, read-only through
#      QEMU's snapshot), with DEVPROBE, DISPCHK and DONE.COM in D:\DRVCHECK
#   2. boot 1: `DRVINST /F /A D:\DRIVERS` installs the best driver of
#      each device that has none, as Control Panel's "Find drivers" does;
#      DONE.COM ends QEMU
#   3. on the host: the device's driver key must name the INF that host
#      DRVINST /F selects for the same ids from the same pack
#      (expected.txt), the files its install section copies must be on the
#      disk, fsck.fat must find the file system clean; reg-before.txt and
#      reg-after.txt are the registry (mkreg -d), reg.diff what changed
#   4. boot 2 (the restart): the class check, then DONE.COM again:
#        display  W98RW_DISPLAY = the installed DEFAULT drv, DEVPROBE,
#                 DISPCHK /I /T (the desktop on the installed driver)
#        media    SNDTEST /T and DSTEST /T; WINMM must use the installed
#                 driver (backend wdm or native), not its own chip driver
#   install.log and check.log are the debug console (port E9h) of the two
#   boots; summary.txt has one PASS or FAIL line per step.
#
# Environment: CPU/B as for make (scripts/cpu.sh); DRVCHECK_IMG, the disk
# to copy; DRVCHECK_PACK, a pack made by scripts/driverpack.sh (default
# $b/drvcheck/pack, made with DRIVERPACK=all DRIVERPACK_CLASSES="GFX SND
# MBD" when missing); QEMU (default qemu-system-i386). Needs mtools,
# mkfs.fat and fsck.fat. Exit status 1 when a step failed.
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$root/scripts/cpu.sh"
qemu=${QEMU:-qemu-system-i386}
work="$b/drvcheck"
img=${DRVCHECK_IMG:-$b/system.img}
pack=${DRVCHECK_PACK:-$work/pack}
mkdir -p "$work"

# PROFILE: QEMU arguments | class | PCI id of the device under test
# (vvvv:dddd:ssssssss:rr:cccccc, as QEMU presents it, for host DRVINST /H)
declare -A args class hwid
args[vga]='-cpu pentium,mmx=on -m 64 -vga std'
class[vga]=display; hwid[vga]=1234:1111:11001AF4:02:030000
args[es1370]='-cpu pentium,mmx=on -m 64 -vga std -device ES1370,audiodev=snd'
class[es1370]=media; hwid[es1370]=1274:5000:00000000:00:040100
args[ac97]='-cpu pentium,mmx=on -m 64 -vga std -device AC97,audiodev=snd'
class[ac97]=media; hwid[ac97]=8086:2415:11001AF4:01:040100
# HDA.SYS uses MFENCE (docs/WDM.md): an SSE2 processor
args[hda]='-cpu coreduo -m 128 -vga std -device intel-hda -device hda-duplex,audiodev=snd'
class[hda]=media; hwid[hda]=8086:2668:11001AF4:01:040300
all=(vga es1370 ac97 hda)
profiles=("$@")
(( ${#profiles[@]} )) || profiles=("${all[@]}")
for p in "${profiles[@]}"; do
    [[ -n ${class[$p]:-} ]] || { echo "drvcheck: no profile $p (${all[*]})" >&2; exit 1; }
done

for f in "$img" "$b/DEVPROBE.EXE" "$b/DISPCHK.EXE" "$b/DONE.COM" "$b/host/drvinst" "$b/host/mkreg"; do
    [[ -f $f ]] || { echo "drvcheck: missing $f (make CPU=$build_cpu system images, or B=dir)" >&2; exit 1; }
done
if [[ ! -f $pack/DRVINDEX.TXT ]]; then
    DRVINST="$b/host/drvinst" DRIVERPACK=${DRIVERPACK:-all} DRIVERPACK_CLASSES=${DRIVERPACK_CLASSES:-GFX SND MBD} \
        bash "$root/scripts/driverpack.sh" "$pack"
fi

part=$(( 63 * 512 ))
# a data disk of MIB MiB: one FAT16 partition from sector 63 (type 06h),
# no boot code
mkdata() { # IMG MIB
    local total=$(( ($2 << 11) / 1008 * 1008 ))
    rm -f "$1"
    truncate -s $(( total * 512 )) "$1"
    python3 - "$1" "$total" <<'PY'
import struct, sys
img, total = sys.argv[1], int(sys.argv[2])
e = bytes([0, 1, 1, 0, 6, 0xFE, 0xFF, 0xFF]) + struct.pack('<II', 63, total - 63)
with open(img, 'r+b') as f:
    f.write(bytes(446) + e + bytes(48) + b'\x55\xaa')
PY
    mkfs.fat -F 16 -n DRVPACK -g 16/63 -h 63 --offset 63 "$1" $(( (total - 63) / 2 )) >/dev/null
}
packimg="$work/pack.img"
if [[ ! -f $packimg || $pack/DRVINDEX.TXT -nt $packimg || $b/DISPCHK.EXE -nt $packimg ]]; then
    kib=$(du -sk --apparent-size "$pack" | cut -f1)
    mkdata "$packimg" $(( (kib + kib / 8) / 1024 + 16 ))
    mmd -i "$packimg@@$part" ::/DRVCHECK
    mcopy -i "$packimg@@$part" "$b/DEVPROBE.EXE" "$b/DISPCHK.EXE" "$b/DONE.COM" ::/DRVCHECK/
    mcopy -s -Q -i "$packimg@@$part" "$pack" ::/DRIVERS
fi

reg_dump() { # DISK OUT
    local t
    t=$(mktemp -d)
    mcopy -n -i "$1@@$part" ::/WINDOWS/SYSTEM.DAT ::/WINDOWS/USER.DAT "$t/"
    "$b/host/mkreg" -d -s "$t/SYSTEM.DAT" -u "$t/USER.DAT" > "$2"
    rm -rf "$t"
}
autoexec() { # DISK LINES...
    local disk=$1
    shift
    printf '%s\r\n' '@ECHO OFF' 'PATH C:\WINDOWS;C:\TESTS;C:\;D:\DRVCHECK' 'SET W98RW_PCSPK=0' "$@" 'D:\DRVCHECK\DONE.COM' \
        | mcopy -o -i "$disk@@$part" - ::/AUTOEXEC.BAT
}
boot() { # DIR LOG
    local rc=0
    # shellcheck disable=SC2086
    timeout "${DRVCHECK_TIMEOUT:-300}" "$qemu" ${args[$p]} -display none -no-reboot -nic none -monitor none -serial none \
        -audiodev none,id=snd -debugcon "file:$1/$2" -device isa-debug-exit,iobase=0xf4,iosize=0x01 \
        -drive "file=$1/disk.img,format=raw,if=ide,index=0" \
        -drive "file=$packimg,format=raw,if=ide,index=1,snapshot=on" -boot c 2>/dev/null || rc=$?
    echo $rc
}
# the device's driver key in a mkreg dump: the Enum key of the PCI id,
# its Driver value, that class key's InfPath, and a DEFAULT drv for display
dev_driver() { # DUMP VVVV DDDD
    python3 - "$@" <<'PY'
import re, sys
text = open(sys.argv[1], encoding='latin-1').read()
keys, cur = {}, None
for line in text.splitlines():
    if line.startswith('[') and line.endswith(']'):
        cur = keys.setdefault(line[1:-1].upper(), {})
    elif cur is not None and line.startswith('"') and '=' in line:
        k, v = line.split('=', 1)
        cur[k.strip('"').upper()] = v.strip('"').replace('\\\\', '\\')
want = 'HKEY_LOCAL_MACHINE\\ENUM\\PCI\\VEN_%s&DEV_%s' % (sys.argv[2].upper(), sys.argv[3].upper())
cls = 'HKEY_LOCAL_MACHINE\\SYSTEM\\CURRENTCONTROLSET\\SERVICES\\CLASS\\'
for k, v in sorted(keys.items()):
    if k.startswith(want) and k.count('\\') == want.count('\\') + 1 and 'DRIVER' in v:
        d = keys.get(cls + v['DRIVER'].upper(), {})
        dflt = keys.get(cls + v['DRIVER'].upper() + '\\DEFAULT', {})
        print(v['DRIVER'], d.get('INFPATH', '-'), d.get('INFSECTION', '-'), dflt.get('DRV') or '-',
              dflt.get('MINIVDD') or '-', v.get('DEVICEDESC', ''), sep='\t')
        break
PY
}

fail=0
for p in "${profiles[@]}"; do
    dir="$work/$p"
    rm -rf "$dir"
    mkdir -p "$dir"
    sum="$dir/summary.txt"
    : > "$sum"
    step() { echo "$1 $p: $2" | tee -a "$sum"; [[ $1 == PASS ]] || fail=1; }
    IFS=: read -r ven dev _ <<< "${hwid[$p]}"
    # what host DRVINST selects for the same ids from the same pack
    hw=$(mktemp -d)
    printf '[boot]\r\n' > "$hw/SYSTEM.INI"
    "$b/host/drvinst" /F /D "$hw/" /H "PCI:${hwid[$p]}" "$pack" > "$dir/expected.txt" || true
    rm -rf "$hw"
    want=$(sed -n 's/^  \* .*\] \([^,]*\),.*/\1/p' "$dir/expected.txt" | head -n1)
    [[ -n $want ]] || { step FAIL "the pack has no driver for PCI ${hwid[$p]}"; continue; }

    cp --sparse=always "$img" "$dir/disk.img"
    reg_dump "$dir/disk.img" "$dir/reg-before.txt"
    mdir -/ -b -i "$dir/disk.img@@$part" ::/ 2>/dev/null | sort > "$dir/files-before.txt" || true
    autoexec "$dir/disk.img" 'W32RUN C:\WINDOWS\DRVINST.EXE /F /A D:\DRIVERS > C:\DRVCHECK.TXT' 'TYPE C:\DRVCHECK.TXT > NUL'
    rc=$(boot "$dir" install.log)
    mcopy -n -i "$dir/disk.img@@$part" ::/DRVCHECK.TXT "$dir/drvinst.txt" 2>/dev/null || true
    mcopy -n -i "$dir/disk.img@@$part" ::/W98RW.LOG "$dir/install-w98rw.log" 2>/dev/null || true
    [[ $rc == 1 ]] && grep -q 'ALL TESTS DONE' "$dir/install.log" \
        && step PASS "boot 1 ran DRVINST /F /A" || step FAIL "boot 1 (qemu exit $rc), see install.log"

    reg_dump "$dir/disk.img" "$dir/reg-after.txt"
    diff "$dir/reg-before.txt" "$dir/reg-after.txt" > "$dir/reg.diff" || true
    got=$(dev_driver "$dir/reg-after.txt" "$ven" "$dev")
    IFS=$'\t' read -r key inf section drv minivdd desc <<< "${got:--	-	-	-	-	}"
    # DRVINST keeps the INF as WINDOWS\INF\OEMn.INF, as Windows 98 does:
    # it must be the pack's INF that host DRVINST selects
    t=$(mktemp)
    mcopy -n -i "$dir/disk.img@@$part" "::/WINDOWS/INF/$inf" "$t" 2>/dev/null || true
    if [[ $inf != - ]] && cmp -s "$t" "$pack/${want//\\//}"; then
        step PASS "installed $desc ($want as $inf [$section], $key), as host DRVINST selects"
    else
        step FAIL "driver key ${key:--} names ${inf:--} [$section], host DRVINST selects $want"
    fi
    rm -f "$t"
    # the files the installation wrote: drivers among them must have data
    # (files.diff: the disk's listing before and after)
    mdir -/ -b -i "$dir/disk.img@@$part" ::/ 2>/dev/null | sort > "$dir/files-after.txt" || true
    comm -13 "$dir/files-before.txt" "$dir/files-after.txt" > "$dir/files.diff"
    new=$(grep -vic 'DRVCHECK.TXT\|W98RW.LOG\|W98RW.OLD' "$dir/files.diff" || true)
    empty=0
    while read -r f; do
        t=$(mktemp)
        mcopy -n -i "$dir/disk.img@@$part" "$f" "$t" 2>/dev/null || true
        [[ -s $t ]] || { echo "empty $f" >> "$dir/files.txt"; empty=$((empty + 1)); }
        rm -f "$t"
    done < <(grep -i '\.\(VXD\|DRV\|SYS\|DLL\)$' "$dir/files.diff" || true)
    if (( new && !empty )); then step PASS "$new new files on the disk (files.diff)"; else step FAIL "$new new files, $empty empty (files.diff, files.txt)"; fi
    t=$(mktemp)
    dd if="$dir/disk.img" of="$t" bs=512 skip=63 status=none
    if fsck.fat -n "$t" > "$dir/fsck.txt" 2>&1; then step PASS "fsck.fat clean"; else step FAIL "fsck.fat (fsck.txt)"; fi
    rm -f "$t"

    case ${class[$p]} in
    display)
        [[ $drv != - ]] || { step FAIL "the display driver key has no DEFAULT drv"; continue; }
        # win98rw starts neither half of an installed display driver by
        # itself (docs/DRIVERPACK.md, "What loads an installed driver"):
        # the mini-VDD goes into SYSTEM.INI [386Enh] device=, the .DRV into
        # W98RW_DISPLAY, as a user does it by hand
        if [[ $minivdd != - ]]; then
            mtype -i "$dir/disk.img@@$part" ::/WINDOWS/SYSTEM.INI | tr -d '\r' \
                | sed "s/^\[386Enh\]\$/[386Enh]\ndevice=$minivdd/I" | sed 's/$/\r/' > "$dir/SYSTEM.INI"
            grep -qi "^device=$minivdd" "$dir/SYSTEM.INI" || { step FAIL "SYSTEM.INI has no [386Enh]"; continue; }
            mcopy -o -i "$dir/disk.img@@$part" "$dir/SYSTEM.INI" ::/WINDOWS/SYSTEM.INI
        fi
        autoexec "$dir/disk.img" "SET W98RW_DISPLAY=C:\\WINDOWS\\SYSTEM\\${drv^^}" 'W32RUN D:\DRVCHECK\DEVPROBE.EXE' 'W32RUN D:\DRVCHECK\DISPCHK.EXE /I /T'
        rc=$(boot "$dir" check.log)
        ok=1
        grep -q 'DISPCHK: PASS' "$dir/check.log" || ok=0
        grep -q 'DEVPROBE: done' "$dir/check.log" || ok=0
        grep -qi "gdi: display driver ${drv} not loaded" "$dir/check.log" && ok=0
        ;;
    media)
        autoexec "$dir/disk.img" 'W32RUN C:\TESTS\SNDTEST.EXE /T' 'W32RUN C:\TESTS\DSTEST.EXE /T'
        rc=$(boot "$dir" check.log)
        ok=1
        grep -q 'SNDTEST: PASS' "$dir/check.log" || ok=0
        grep -q 'DSTEST: PASS' "$dir/check.log" || ok=0
        grep -Eq '^winmm: .* \((wdm|native)\)' "$dir/check.log" || ok=0
        ;;
    esac
    mcopy -n -i "$dir/disk.img@@$part" ::/W98RW.LOG "$dir/check-w98rw.log" 2>/dev/null || true
    grep -q 'ALL TESTS DONE' "$dir/check.log" || ok=0
    if [[ $rc == 1 && $ok == 1 ]]; then
        step PASS "boot 2: ${class[$p]} check"
    else
        why=$(grep -a -m1 '^user32: MessageBox' "$dir/check.log" || true)
        step FAIL "boot 2: ${class[$p]} check (qemu exit $rc${why:+; $why}), see check.log"
    fi
done
exit $fail
