#!/usr/bin/env bash
# FLUSHGAP.EXE in QEMU on a disk with an old drive's seeks (docs/testing/win32.md,
# "Pauses while files are flushed"): a copy of build/bench.img, served by
# scripts/faultdisk.py, whose desktop starts FLUSHGAP instead of the probe. The
# machine is stopped at FLUSHGAP's last flush, fsck.fat looks at the disk, and a
# second boot reads the files. Prints its lines. B= picks the build, EXE= another
# build's probe, SEEK= (ms, default 12) and KIBPS= (default 1536) the drive
# (both 0: no delays), QCPU= and RAM= the machine (plain 486, 20 MiB),
# SET="NAME=VALUE ..." W98RW_ switches without the prefix, VERIFY=0 leaves
# the second boot out, KEEP=file appends the whole log. PROBE=WRITESPD runs that
# probe instead (the same document, "Writing files"), on a disk with 48 MiB
# free, ARGS= its arguments (quick, memory). ARGS=dos: a DOS program writes and commits.
# ARGS=dirs: calls that read directories nobody has read before; no second boot.
# PROBE=FSDWAIT: callers that wait for a file system driver, ARGS=restart: a restart in the middle.
# DISK=usb, usbfsd or fsd: the files go to D:, a USB disk, a removable one behind
# IFSMgr or an IDE disk behind IFSMgr, and that is the slow disk. With VFAT=path/of/VFAT.VXD
# Windows 98's file system driver has the disk of usbfsd or fsd, and with IOSUBSYS="files"
# the disk drivers named serve it (scripts/fatcase.sh).
set -uo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
b=${B:-$root/build}
source "$root/scripts/guest.sh"
source "$root/scripts/probe.sh"
probe=${PROBE:-FLUSHGAP}
probe_disk
[[ $probe == FLUSHGAP ]] || probe_room 48
put "${EXE:-$b/$probe.EXE}" "::/$probe.EXE"
put "$b/WINMM.DLL" ::/
[[ " ${ARGS:-} " != *' dos '* && " ${ARGS:-} " != *' dirs '* && $probe != FSDWAIT ]] || put "$b/FLUSHDOS.COM" "$b/DOSPRMPT.EXE" ::/
other=${DISK:-} args=${ARGS:-} vxd=
slowed=$img
if [[ $other ]]; then
    source "$root/scripts/disk.sh"
    slowed=$tmp/d.img args="d:${args:+ $args}"
    mkdisk "$slowed" 32 GAPS
    [[ $other == usb ]] || SET="${SET:-} FATFSD=D"
    [[ -z ${VFAT:-} ]] || { put "$VFAT" ::/VFAT.VXD; vxd=VFAT.VXD; }
    if [[ -n ${IOSUBSYS:-} ]]; then
        mmd -D s -i "$m" ::/SYSTEM ::/SYSTEM/IOSUBSYS < /dev/null || true
        # shellcheck disable=SC2086
        put $IOSUBSYS ::/SYSTEM/IOSUBSYS/
    fi
fi
if [[ " $args " == *' dirs '* ]]; then     # the directories' clusters lie among each other
    mkdir "$tmp/one" "$tmp/tree"
    for k in {00..47}; do echo "$k" > "$tmp/one/A file with a longer name $k.txt"; done
    for d in {0..9} A B; do mkdir "$tmp/tree/T$d"; done
    mcopy -s -i "$slowed@@32256" "$tmp"/tree/T? ::/ || exit 1
    for k in {00..47}; do
        for d in {0..9}; do mcopy -i "$slowed@@32256" "$tmp/one/A file with a longer name $k.txt" "::/T$d/"; done
        for d in A B; do mcopy -i "$slowed@@32256" "$tmp/one/A file with a longer name $k.txt" "::/T$d/AFIL00$k.TXT"; done
    done || exit 1
fi
probe_autoexec "$vxd"

run() { # SEEK KIBPS DONE COMMAND: until the line DONE
    probe_in_shell "$4"
    slow "$slowed" "$tmp/nbd" "$1" "$2"
    local from drive=()
    from=$(slow_drive "$tmp/nbd"),cache=writeback
    case $other in
    '') drive=(-drive "$from,if=ide,index=0") ;;
    fsd) drive=(-drive "$disk,index=0" -drive "$from,if=ide,index=1") ;;
    *) drive=(-drive "$disk,index=0" -device piix3-usb-uhci,id=hc -drive "$from,if=none,id=stick"
              -device "usb-storage,bus=hc.0,drive=stick,removable=$([[ $other == usbfsd ]] && echo on || echo off)") ;;
    esac
    timed "$machine_cpu" "$machine_ram" '' "$log" "${drive[@]}"
    until_line "${LIMIT:-180}" "^$probe ($3|FAIL)|panic:"
    [[ $3 != restarts ]] || sleep 5         # the restart ends QEMU, after the disks are written
    stop
    wait "${servers[@]}" 2>/dev/null; servers=()
    probe_lines "$probe" '^kio'
    grep -aq "^$probe $3" "$log" && ! grep -aqE 'panic:|watchdog:' "$log"
}
printf '%sCFG cpu=%s ram=%s seek=%s kibps=%s disk=%s set=%s\n' "$probe" "$machine_cpu" "$machine_ram" "${SEEK:-12}" "${KIBPS:-1536}" "${other:-c}" "${SET:-}"
run "${SEEK:-12}" "${KIBPS:-1536}" $([[ " $args " == *' restart '* ]] && echo restarts || echo 'done') "$probe.EXE $args" || exit 1
[[ ${VERIFY:-1} == 0 ]] && exit 0
dd if="$slowed" of="$tmp/part.img" bs=512 skip=63 conv=sparse status=none
if [[ $vxd ]]; then                 # VFAT marks a volume while it is in use (FAT[1], bit 15), on Windows 98 too
    python3 - "$tmp/part.img" <<'PY'
import struct, sys
with open(sys.argv[1], 'r+b') as f:
    size, _, reserved, fats, _, _, _, per_fat = struct.unpack('<HBHBHHBH', f.read(24)[11:24])
    for i in range(fats):
        f.seek((reserved + i * per_fat) * size + 3)
        old = f.read(1)[0]
        f.seek(-1, 1)
        f.write(bytes([old | 0x80]))
PY
fi
fsck.fat -nv "$tmp/part.img" > "$tmp/fsck.log" || { echo "$probe fsck.fat FAIL"; tail -n +20 "$tmp/fsck.log"; exit 1; }
[[ $probe == FLUSHGAP && " $args " != *' dirs '* ]] || exit 0
run 0 0 'verify done' "$probe.EXE verify $args"
