#!/usr/bin/env bash
# DISKBG.EXE in QEMU with a slow disk (docs/BENCH.md, "The disk by
# interrupt" and "Waiting for the disk"): a copy of build/bench.img whose
# desktop starts DISKBG instead of the probe, the disk throttled to
# DISKBG_BPS bytes per second (default 1 MB/s). Prints DISKBG's lines.
# CPU= picks the build (scripts/cpu.sh), PROFILE=486|pentium|pentium3 the
# machine (default the build's own), ICOUNT=shift runs it with -icount
# (deterministic CPU shares, but the disk's waits look longer), SET="NAME=VALUE ..."
# puts W98RW_ switches into AUTOEXEC.BAT without the prefix (DISKWAIT=OFF: the old way).
set -uo pipefail
qemu=${QEMU:-qemu-system-i386}
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$root/scripts/cpu.sh"
bps=${DISKBG_BPS:-1048576}
case ${PROFILE:-$(case $cpu_level in 4) echo 486;; 5) echo pentium;; *) echo pentium3;; esac)} in
486) qcpu=486,tsc=on ram=20 ;;
pentium) qcpu=pentium,mmx=on ram=32 ;;
*) qcpu=pentium3 ram=64 ;;
esac
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
img="$tmp/diskbg.img"
cp "$b/bench.img" "$img"
m="$img@@32256"
mcopy -o -i "$m" "$b/DISKBG.EXE" "$b/WINMM.DLL" ::/
mtype -i "$m" ::/SHELL.INI | sed 's/^Probe=W32PROBE.EXE.*/Probe=DISKBG.EXE\r/' > "$tmp/SHELL.INI"
mcopy -o -i "$m" "$tmp/SHELL.INI" ::/SHELL.INI
{
    printf '@ECHO OFF\r\n'
    for s in ${SET:-}; do printf 'SET W98RW_%s\r\n' "$s"; done
    printf 'W98RW\r\nW32RUN SHELL\r\n'
} > "$tmp/AUTOEXEC.BAT"
mcopy -o -i "$m" "$tmp/AUTOEXEC.BAT" ::/AUTOEXEC.BAT
log="$tmp/debug.log"
args=()
[[ -n ${ICOUNT:-} ]] && args+=(-icount "shift=$ICOUNT,sleep=off")
"$qemu" -cpu "$qcpu" -m "$ram" "${args[@]}" -rtc base=2026-01-15T12:00:00 -vga cirrus -display none \
    -no-reboot -nic none -monitor none -serial none -debugcon "file:$log" \
    -drive "file=$img,format=raw,if=ide,index=0,throttling.bps-total=$bps" -boot c &
pid=$!
start=$(date +%s)
until grep -q 'DISKBG done\|DISKBG FAIL' "$log" 2>/dev/null; do
    if ! kill -0 $pid 2>/dev/null || (( $(date +%s) - start > ${DISKBG_TIMEOUT:-600} )); then
        echo "FAIL: no DISKBG done"
        break
    fi
    sleep 1
done
kill $pid 2>/dev/null
wait $pid 2>/dev/null
grep -a '^DISKBG\|^kio\|watchdog\|panic' "$log" | tr -d '\r'
