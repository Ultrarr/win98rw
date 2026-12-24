#!/usr/bin/env bash
# Measures how long the desktop takes to go out and come back when a DOS
# program with DPMI gets the machine (docs/DOSRUN.md), by hand, in QEMU
# with the deterministic clock of the benchmarks (scripts/bench.sh): the
# benchmark disk boots into the shell, whose [Startup] runs FM.EXE and
# DRUNTEST /M; DRUNTEST starts DPMITEST three times (the image where the
# kernel puts it, on disk, in memory) and reports the times.
# PROFILES="486 pentium" (default both), B=dir for another build.
# Output: B/dosrun/PROFILE.log; the lines that matter are printed.
set -uo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$root/scripts/cpu.sh"
source "$root/scripts/guest.sh"
source "$root/scripts/probe.sh"
out=$b/dosrun
mkdir -p "$out"
probe_disk
probe_in_shell $'FM.EXE\r\nDrun=DRUNTEST.EXE /M'
put "$b/DRUNTEST.EXE" "$b/DPMITEST.COM" ::/
while read -r key cpu ram shift; do
    [[ $key == pentium3 || -n $profiles && " $profiles " != *" $key "* ]] && continue
    log=$out/$key-${ram}m.log
    timed "$cpu" "$ram" "$shift" "$log" -drive "$snap,file=$img"
    until_line 900 'DRUNTEST: (measured|FAIL)|panic' || echo "$key: no result"
    stop
    echo "== $key, $ram MiB"
    grep -a 'DRUNTEST\|dosrun:' "$log"
done < <(bench_machines)
