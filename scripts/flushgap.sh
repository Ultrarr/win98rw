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
# free, ARGS= its arguments (quick, memory).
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
probe_autoexec ''

run() { # SEEK KIBPS DONE COMMAND: until the line DONE
    probe_in_shell "$4"
    slow "$img" "$tmp/nbd" "$1" "$2"
    timed "$machine_cpu" "$machine_ram" '' "$log" -drive "$(slow_drive "$tmp/nbd"),if=ide,index=0,cache=writeback"
    until_line "${LIMIT:-180}" "^$probe ($3|FAIL)|panic:"
    stop
    wait "${servers[@]}" 2>/dev/null; servers=()
    probe_lines "$probe" '^kio'
    grep -aq "^$probe $3" "$log" && ! grep -aqE 'panic:|watchdog:' "$log"
}
printf '%sCFG cpu=%s ram=%s seek=%s kibps=%s set=%s\n' "$probe" "$machine_cpu" "$machine_ram" "${SEEK:-12}" "${KIBPS:-1536}" "${SET:-}"
run "${SEEK:-12}" "${KIBPS:-1536}" 'done' "$probe.EXE ${ARGS:-}" || exit 1
[[ ${VERIFY:-1} == 0 ]] && exit 0
dd if="$img" of="$tmp/part.img" bs=512 skip=63 conv=sparse status=none
fsck.fat -nv "$tmp/part.img" > "$tmp/fsck.log" || { echo "$probe fsck.fat FAIL"; tail -n +20 "$tmp/fsck.log"; exit 1; }
run 0 0 'verify done' "$probe.EXE verify ${ARGS:-}"
