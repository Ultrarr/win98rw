#!/usr/bin/env bash
# A removable disk (a USB one, or a diskette) changed and taken out under a
# program, with and without files open on it (tools/volswap/volswap.c): each
# disk may only get what was meant for it (docs/cleanroom/fatfsd.md,
# "Removable disks").
#
#   scripts/volswap.sh LOGDIR [CPU] [RAM] [CASE...]
#
# The CASEs, VFAT= and IOSUBSYS= are explained in scripts/fatcase.sh. Without
# cases 12-kfs, 16-fsd, 32-kfs, floppy-kfs (a diskette in A:) and
# floppy-names: long names, a full and a write-protected diskette against
# Windows 98 SE's answers (tools/flopprb). A line per case; 0 if all passed.
#
# VOLSWAP_MODE=wait adds /W. VOLSWAP_MODE=absent leaves A out after
# a successful write. Neither changes the separate FLOPPRB control.
# SPDX-License-Identifier: GPL-2.0-or-later
set -u
case ${VOLSWAP_MODE:-normal} in
    normal) option= ;;
    wait) option=/W ;;
    absent) option=/N ;;
    *) echo "Unknown VOLSWAP_MODE: $VOLSWAP_MODE" >&2; exit 2 ;;
esac
source "$(dirname -- "$0")/fatcase.sh"

run_case() {
    log=$logs/volswap-${cpu%%,*}-$1-$2.log rc=0
    rm -f "$log"
    python3 "$root/scripts/volswap.py" make "$dir" "$1" "$2"
    local prog=VOLSWAP flags=$option
    if [[ $2 == names ]]; then prog=FLOPPRB; flags=; fi
    case_disk "${2/names/kfs}" "$b/$prog.EXE"
    local drive=D: disk=(-device piix3-usb-uhci,id=hc -drive "file=$dir/a.img,format=raw,if=none,id=stick"
                         -device usb-storage,bus=hc.0,drive=stick,removable=on)
    [[ $1 != floppy ]] || drive=A: disk=(-drive "file=$dir/a.img,format=raw,if=floppy")
    case_autoexec "W32RUN $prog ${flags:+$flags }$drive"
    boot 150 "$cpu" "$ram" "$log" -monitor "unix:$dir/mon,server=on,wait=off" -drive "$snap,file=$c,index=0" \
        "${disk[@]}" & pid=$!
    python3 "$root/scripts/volswap.py" serve "$dir" "$log" "$pid" || true
    wait "$pid" || rc=$?
    [[ $rc == 1 ]] || echo "volswap: QEMU ended with $rc" >> "$log"
    python3 "$root/scripts/volswap.py" check "$dir" "$log" >> "$log" 2>&1 && [[ $rc == 1 ]]
}
run_cases volswap 12-kfs 16-fsd 32-kfs floppy-kfs floppy-names
