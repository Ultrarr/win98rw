#!/usr/bin/env bash
# FAT12, FAT16 and FAT32 on a second disk: names, aliases, time stamps, a
# full root directory and a full disk from DOS and Win32 (tests/fatdos.asm,
# tests/fatw32.c, tests/fatvol.c), a second boot, and fsck.fat after each.
#
#   scripts/fatvol.sh LOGDIR [CPU] [RAM] [CASE...]
#
# A CASE is FAT-DRIVER: 12, 16 or 32, and kfs (the kernel's own file
# system) or fsd (the FAT file system driver through IFSMgr and IOS).
# Without cases: FAT12 and FAT32 with both, up to four at once. With
# VFAT=path/of/VFAT.VXD the fsd cases use Windows 98's driver, and with
# IOSUBSYS="files" the disk drivers named (docs/cleanroom/fatfsd.md).
# B is the build to test. Prints a line per case; 0 if all passed.
# SPDX-License-Identifier: GPL-2.0-or-later
set -u
root=$(cd -- "$(dirname -- "$0")/.." && pwd)
source "$root/scripts/cpu.sh"
qemu=${QEMU:-qemu-system-i386}
logs=$1 cpu=${2:-pentium,mmx=on} ram=${3:-32}
shift $(( $# < 3 ? $# : 3 ))
cases=("$@")
(( $# )) || cases=(12-kfs 12-fsd 32-kfs 32-fsd)
mkdir -p "$logs"

# one partition at sector 63: 12 MiB of FAT12, 64 of FAT16, 40 of FAT32
mkdata() {
    local img=$1 fat=$2 mb type spc
    case $fat in
        12) mb=12 type=1 spc=8;;
        16) mb=64 type=6 spc=4;;
        32) mb=40 type=11 spc=1;;
    esac
    python3 - "$img" $mb $type <<'PY' || return
import struct, sys
img, mb, kind = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
heads, spt = 16, 63
total = mb * 2048 // (heads * spt) * heads * spt
def chs(lba):
    c, r = divmod(lba, heads * spt)
    h, s = divmod(r, spt)
    return bytes([h, ((c >> 2) & 0xC0) | (s + 1), c & 0xFF])
with open(img, 'wb') as f:
    f.truncate(total * 512)
    f.seek(446)
    f.write(b'\0' + chs(spt) + bytes([kind]) + chs(total - 1) + struct.pack('<II', spt, total - spt))
    f.seek(510)
    f.write(b'\x55\xaa')
PY
    mkfs.fat -F "$fat" -s "$spc" -n "FATVOL$fat" -i "123400$fat" -g 16/63 -h 63 --offset 63 "$img" \
        $(( ($(stat -c %s "$img") / 512 - 63) / 2 )) > /dev/null
}

run_case() (
    set -e
    fat=${1%-*} driver=${1#*-}
    dir=$(mktemp -d "$logs/fatvol.XXXXXX")
    trap 'rm -rf "$dir"' EXIT
    c="$dir/boot.img" d="$dir/data.img"
    cp "$b/usb.img" "$c"
    mkdata "$d" "$fat"
    mcopy -o -i "$c@@32256" "$b/FATDOS.COM" "$b/FATW32.EXE" "$b/FATVOL.EXE" ::/
    vxd=
    if [[ $driver == fsd && -n ${VFAT:-} ]]; then
        mcopy -o -i "$c@@32256" "$VFAT" ::/VFAT.VXD
        vxd=' VFAT.VXD'
    fi
    if [[ -n ${IOSUBSYS:-} ]]; then
        mmd -D s -i "$c@@32256" ::/SYSTEM ::/SYSTEM/IOSUBSYS < /dev/null || true
        # shellcheck disable=SC2086
        mcopy -o -i "$c@@32256" $IOSUBSYS ::/SYSTEM/IOSUBSYS/
    fi
    for mode in write read; do
        {
            printf '@ECHO OFF\r\n'
            [[ $driver == kfs ]] || printf 'SET W98RW_FATFSD=D\r\n'
            printf 'W98RW /T%s\r\n' "$vxd"
            if [[ $mode == write ]]; then
                printf '%s\r\n' 'FATDOS /T' 'W32RUN FATW32 /T' 'FATDOS /T R' 'FATDOS /T F' 'W32RUN FATVOL /T D: W'
            else
                printf '%s\r\n' 'FATDOS /T R' 'W32RUN FATW32 /T R' 'W32RUN FATVOL /T D: R'
            fi
            printf 'DONE\r\n'
        } > "$dir/AUTOEXEC.BAT"
        mcopy -o -i "$c@@32256" "$dir/AUTOEXEC.BAT" ::/
        log="$logs/fatvol-${cpu%%,*}-$fat-$driver-$mode.log"
        rc=0
        timeout 150 "$qemu" -cpu "$cpu" -m "$ram" -display none -no-reboot -nic none -serial none -monitor none \
            -debugcon "file:$log" -device isa-debug-exit,iobase=0xf4,iosize=0x01 \
            -drive "file=$c,format=raw,if=ide,index=0,snapshot=on" \
            -drive "file=$d,format=raw,if=ide,index=1" -boot c || rc=$?
        [[ $rc == 1 ]] || { echo "fatvol: QEMU ended with $rc" >> "$log"; exit 1; }
        want=("FATDOS: PASS" "ALL TESTS DONE")
        if [[ $driver == kfs ]]; then
            want+=("kfs: D: is FAT$fat on ata1")
        else
            want+=("kfs: D: FAT$fat on ata1 at sector 63 is left to a file system driver")
            [[ -n $vxd ]] || want+=("fatfsd: D: FAT$fat through IOS")
        fi
        if [[ $mode == write ]]; then
            want+=("FATW32: PASS" "FATDOS: FULL PASS" "FATVOL: WRITE PASS")
        else
            want+=("FATW32: REMOUNT PASS" "FATVOL: REMOUNT PASS")
        fi
        for w in "${want[@]}"; do
            grep -qF "$w" "$log" || { echo "fatvol: missing: $w" >> "$log"; exit 1; }
        done
        dd if="$d" of="$dir/part.img" bs=512 skip=63 conv=sparse status=none
        fsck.fat -n "$dir/part.img" >> "$log" 2>&1
    done
)

pids=() fail=0
for i in "${!cases[@]}"; do
    (( i < 4 )) || wait "${pids[i - 4]}" || true
    ( run_case "${cases[i]}"; echo $? > "$logs/.fatvol-${cases[i]}" ) &
    pids+=($!)
done
wait
for t in "${cases[@]}"; do
    if [[ $(cat "$logs/.fatvol-$t") == 0 ]]; then
        echo "fatvol: FAT$t passed"
    else
        echo "fatvol: FAT$t FAILED"
        fail=1
    fi
    rm -f "$logs/.fatvol-$t"
done
exit $fail
