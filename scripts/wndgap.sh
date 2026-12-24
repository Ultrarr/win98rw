#!/usr/bin/env bash
# A probe from tools/diskbg in QEMU: WNDGAP.EXE (docs/testing/win32.md,
# "Pauses in window operations"), or with PROBE= another: CALLGAP ("Pauses
# in long DLL calls"), GDIGAP ("Pauses in drawing"), CPUSHARE, SIGNALS ...
# A copy of build/bench.img whose desktop starts it instead of the usual
# probe. Prints its lines. B= picks the build, EXE= another build's probe,
# ARGS= its arguments, ICOUNT= the 2^n ns an instruction takes (default 5,
# the 486 of bench.sh; empty: the host's speed), QCPU= and RAM= the machine
# (486, 20 MiB), LIMIT= the seconds it may take (180), KEEP=file appends
# the whole log.
set -uo pipefail
probe=${PROBE:-WNDGAP}
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
b=${B:-$root/build}
source "$root/scripts/guest.sh"
source "$root/scripts/probe.sh"
probe_disk
put "${EXE:-$b/$probe.EXE}" "::/$probe.EXE"
put "$b/WINMM.DLL" "$b/COMCTL32.DLL" ::/
if [[ $probe == CALLGAP ]]; then
    cat "$b"/{KERNEL32,USER32,GDI32}.DLL | head -c 700000 > "$tmp/CALLGAP.DAT"    # any bytes: a source on the disk
    put "$tmp/CALLGAP.DAT" ::/
fi
probe_in_shell "$probe.EXE${ARGS:+ $ARGS}"
probe_autoexec /T
icount=${ICOUNT-5}
timed "$machine_cpu" "$machine_ram" "$icount" "$log" -drive "$ide,file=$img"
until_line "${LIMIT:-180}" "^$probe:? (done|FAIL)|panic:"
stop
printf '%sCFG cpu=%s ram=%s icount=%s\n' "$probe" "$machine_cpu" "$machine_ram" "$icount"
probe_lines "$probe"
