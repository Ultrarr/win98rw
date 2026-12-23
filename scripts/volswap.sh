#!/usr/bin/env bash
# A removable disk (a USB one) changed and taken out under a program, with
# and without files open on it (tools/volswap/volswap.c): each disk may
# only get what was meant for it (docs/cleanroom/fatfsd.md, "Removable
# disks").
#
#   scripts/volswap.sh LOGDIR [CPU] [RAM] [CASE...]
#
# A CASE is FAT-DRIVER as in scripts/fatvol.sh: 12, 16 or 32, and kfs (the
# kernel's own file system) or fsd (the FAT file system driver through
# IFSMgr and IOS); VFAT= and IOSUBSYS= as there. Without cases 12-kfs,
# 16-fsd and 32-kfs. B is the build to test. A line per case; 0 if all
# passed.
# SPDX-License-Identifier: GPL-2.0-or-later
set -u
root=$(cd -- "$(dirname -- "$0")/.." && pwd)
source "$root/scripts/cpu.sh"
qemu=${QEMU:-qemu-system-i386}
logs=$1 cpu=${2:-pentium,mmx=on} ram=${3:-32}
shift $(( $# < 3 ? $# : 3 ))
cases=("$@")
(( $# )) || cases=(12-kfs 16-fsd 32-kfs)
mkdir -p "$logs"
export MTOOLS_SKIP_CHECK=1

run_case() (
    set -e
    fat=${1%-*} driver=${1#*-}
    dir=$(mktemp -d "$logs/volswap.XXXXXX")
    trap 'rm -rf "$dir"' EXIT
    log="$logs/volswap-${cpu%%,*}-$fat-$driver.log"
    rm -f "$log"
    c="$dir/boot.img"
    cp "$b/usb.img" "$c"
    python3 "$root/scripts/volswap.py" make "$dir" "$fat"
    mcopy -o -i "$c@@32256" "$b/VOLSWAP.EXE" ::/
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
    {
        printf '@ECHO OFF\r\n'
        [[ $driver == kfs ]] || printf 'SET W98RW_FATFSD=D\r\n'
        printf 'W98RW /T%s\r\nW32RUN VOLSWAP D:\r\nDONE\r\n' "$vxd"
    } > "$dir/AUTOEXEC.BAT"
    mcopy -o -i "$c@@32256" "$dir/AUTOEXEC.BAT" ::/
    timeout 90 "$qemu" -cpu "$cpu" -m "$ram" -display none -no-reboot -nic none -serial none \
        -monitor "unix:$dir/mon,server=on,wait=off" \
        -debugcon "file:$log" -device isa-debug-exit,iobase=0xf4,iosize=0x01 \
        -drive "file=$c,format=raw,if=ide,index=0,snapshot=on" \
        -device piix3-usb-uhci,id=hc -drive "file=$dir/a.img,format=raw,if=none,id=stick" \
        -device usb-storage,bus=hc.0,drive=stick,removable=on -boot c &
    pid=$!
    python3 "$root/scripts/volswap.py" serve "$dir" "$log" "$pid" || true
    rc=0
    wait "$pid" || rc=$?
    [[ $rc == 1 ]] || echo "volswap: QEMU ended with $rc" >> "$log"
    python3 "$root/scripts/volswap.py" check "$dir" "$log" >> "$log" 2>&1
    [[ $rc == 1 ]]
)

pids=() fail=0
for i in "${!cases[@]}"; do
    (( i < 4 )) || wait "${pids[i - 4]}" || true
    ( run_case "${cases[i]}"; echo $? > "$logs/.volswap-${cases[i]}" ) &
    pids+=($!)
done
wait
for t in "${cases[@]}"; do
    if [[ $(cat "$logs/.volswap-$t") == 0 ]]; then
        echo "volswap: FAT$t passed"
    else
        echo "volswap: FAT$t FAILED"
        fail=1
    fi
    rm -f "$logs/.volswap-$t"
done
exit $fail
