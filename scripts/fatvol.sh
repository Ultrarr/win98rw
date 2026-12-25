#!/usr/bin/env bash
# FAT12, FAT16 and FAT32 on a second disk: names, aliases, time stamps, a
# full root directory and a full disk from DOS and Win32 (tests/fatdos.asm,
# tests/fatw32.c, tests/fatvol.c), a second boot, and fsck.fat after each. The
# second boot also compares share modes, attributes, views, find patterns,
# file times and locked ranges there with Windows 98 SE (tools/apiprobe).
#
#   scripts/fatvol.sh LOGDIR [CPU] [RAM] [CASE...]
#
# The CASEs, VFAT= and IOSUBSYS= are explained in scripts/fatcase.sh. Without
# cases: FAT12 and FAT32 with both drivers. Prints a line per case; 0 if all passed.
# SPDX-License-Identifier: GPL-2.0-or-later
set -u
source "$(dirname -- "$0")/fatcase.sh"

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

run_case() {
    local fat=$1 driver=$2 d=$dir/data.img mode tests
    mkdata "$d" "$fat"
    case_disk "$driver" "$b/FATDOS.COM" "$b/FATW32.EXE" "$b/FATVOL.EXE" "$b/APIPROBE.EXE" "$b/APIPROBD.COM" "$b/TIMEPRBD.EXE"
    for mode in write read; do
        tests=('FATDOS /T' 'W32RUN FATW32 /T' 'FATDOS /T R' 'FATDOS /T F' 'W32RUN FATVOL /T D: W')
        [[ $mode == write ]] || tests=('FATDOS /T R' 'W32RUN FATW32 /T R' 'W32RUN FATVOL /T D: R'
            'W32RUN APIPROBE /T /C /D:D /G:share /G:attr /G:view /G:locks /G:masks /G:times /G:files' 'TIMEPRBD /C /D:D')
        case_autoexec "${tests[@]}"
        log=$logs/fatvol-${cpu%%,*}-$fat-$driver-$mode.log rc=0 ok=1
        boot 150 "$cpu" "$ram" "$log" -drive "$snap,file=$c,index=0" -drive "$ide,file=$d,index=1" || rc=$?
        {
            [[ $rc == 1 ]] || miss "QEMU ended with $rc"
            has 'FATDOS: PASS' 'ALL TESTS DONE'
            if [[ $driver == kfs ]]; then
                has "kfs: D: is FAT$fat on ata1"
            else
                has "kfs: D: FAT$fat on ata1 at sector 63 is left to a file system driver"
                [[ -n $vxd ]] || has "fatfsd: D: FAT$fat through IOS"
            fi
            if [[ $mode == write ]]; then
                has 'FATW32: PASS' 'FATDOS: FULL PASS' 'FATVOL: WRITE PASS'
            else
                has 'FATW32: REMOUNT PASS' 'FATVOL: REMOUNT PASS' 'APIPROBE: PASS' 'TIMEPROB: PASS'
            fi
        } > "$dir/missing"
        cat "$dir/missing" >> "$log"
        (( ok )) || return 1
        dd if="$d" of="$dir/part.img" bs=512 skip=63 conv=sparse status=none
        fsck.fat -n "$dir/part.img" >> "$log" 2>&1 || return 1
    done
}
run_cases fatvol 12-kfs 12-fsd 32-kfs 32-fsd
