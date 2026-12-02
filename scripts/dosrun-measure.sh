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
qemu=${QEMU:-qemu-system-i386}
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$root/scripts/cpu.sh"
out=$b/dosrun
mkdir -p "$out"
hd=$out/hd.img
cp "$b/bench-hd.img" "$hd"

mtype -i "$hd@@32256" ::/SHELL.INI | sed 's/^Probe=.*$/Fm=FM.EXE\r\nDrun=DRUNTEST.EXE \/M\r/' > "$out/SHELL.INI"
mcopy -o -i "$hd@@32256" "$out/SHELL.INI" "$b/DRUNTEST.EXE" "$b/DPMITEST.COM" ::/
for p in "486 486,tsc=on 20 5" "pentium pentium,mmx=on 32 3"; do
    set -- $p
    [[ -n ${PROFILES:-} && " $PROFILES " != *" $1 "* ]] && continue
    log="$out/$1-${3}m.log"
    rm -f "$log"
    "$qemu" -cpu "$2" -m "$3" -icount "shift=$4,sleep=off" \
        -rtc base=2026-01-15T12:00:00 -vga cirrus -display none -no-reboot \
        -nic none -monitor none -serial none -debugcon "file:$log" \
        -drive "file=$b/bench.img,format=raw,if=floppy,snapshot=on" \
        -drive "file=$hd,format=raw,if=ide,index=0,snapshot=on" -boot a &
    pid=$!
    start=$(date +%s)
    until grep -q 'DRUNTEST: measured\|DRUNTEST: FAIL\|panic' "$log" 2>/dev/null; do
        if ! kill -0 $pid 2>/dev/null || (( $(date +%s) - start > 900 )); then
            echo "$1: no result"; break
        fi
        sleep 1
    done
    kill $pid 2>/dev/null; wait $pid 2>/dev/null
    echo "== $1, $3 MiB"
    grep -a 'DRUNTEST\|dosrun:' "$log"
done
