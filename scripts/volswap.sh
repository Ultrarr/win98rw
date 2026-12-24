#!/usr/bin/env bash
# A removable disk (a USB one) changed and taken out under a program, with
# and without files open on it (tools/volswap/volswap.c): each disk may
# only get what was meant for it (docs/cleanroom/fatfsd.md, "Removable
# disks").
#
#   scripts/volswap.sh LOGDIR [CPU] [RAM] [CASE...]
#
# The CASEs, VFAT= and IOSUBSYS= are explained in scripts/fatcase.sh. Without
# cases 12-kfs, 16-fsd and 32-kfs. A line per case; 0 if all passed.
# SPDX-License-Identifier: GPL-2.0-or-later
set -u
source "$(dirname -- "$0")/fatcase.sh"

run_case() {
    log=$logs/volswap-${cpu%%,*}-$1-$2.log rc=0
    rm -f "$log"
    python3 "$root/scripts/volswap.py" make "$dir" "$1"
    case_disk "$2" "$b/VOLSWAP.EXE"
    case_autoexec 'W32RUN VOLSWAP D:'
    boot 90 "$cpu" "$ram" "$log" -monitor "unix:$dir/mon,server=on,wait=off" -drive "$snap,file=$c,index=0" \
        -device piix3-usb-uhci,id=hc -drive "file=$dir/a.img,format=raw,if=none,id=stick" \
        -device usb-storage,bus=hc.0,drive=stick,removable=on & pid=$!
    python3 "$root/scripts/volswap.py" serve "$dir" "$log" "$pid" || true
    wait "$pid" || rc=$?
    [[ $rc == 1 ]] || echo "volswap: QEMU ended with $rc" >> "$log"
    python3 "$root/scripts/volswap.py" check "$dir" "$log" >> "$log" 2>&1 && [[ $rc == 1 ]]
}
run_cases volswap 12-kfs 16-fsd 32-kfs
