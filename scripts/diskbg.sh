#!/usr/bin/env bash
# DISKBG.EXE in QEMU with a slow disk (docs/BENCH.md, "The disk by
# interrupt" and "Waiting for the disk"): a copy of build/bench.img whose
# desktop starts DISKBG instead of the probe, the disk throttled to
# DISKBG_BPS bytes per second (default 1 MB/s). Prints DISKBG's lines.
# CPU= picks the build (scripts/cpu.sh), PROFILE=486|pentium|pentium3 the
# machine (default the build's own), ICOUNT=shift runs it with -icount
# (disk throttling and instruction counts use different clocks), SET="NAME=VALUE ..."
# puts W98RW_ switches into AUTOEXEC.BAT without the prefix (DISKWAIT=OFF: the old way).
# WAITPROBE=1 runs WAITPROB.EXE and WAITDLL.DLL instead (docs/testing/win32.md).
# MEMCHECK=1 runs ten FM restarts on a plain 486 without disk throttling.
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
cp "$b/bench.img" "$img" || exit 1
m="$img@@32256"
probe=DISKBG
exe=DISKBG.EXE
if [[ ${MEMCHECK:-0} == 1 ]]; then
    [[ $qcpu == 486,tsc=on && ${WAITPROBE:-0} == 0 && -z ${ICOUNT:-} ]] || {
        echo "MEMCHECK needs PROFILE=486 with ICOUNT and WAITPROBE unset" >&2
        exit 1
    }
    probe=MEMCHECK
    exe=MEMCHECK.EXE
    qcpu=486
    bps=0
elif [[ ${WAITPROBE:-0} == 1 ]]; then
    probe=WAITPROBE
    exe=WAITPROB.EXE
    if [[ ${PLAIN_486:-0} == 1 && $qcpu == 486,tsc=on ]]; then qcpu=486; fi
    mcopy -o -i "$m" "$b/WAITDLL.DLL" ::/ || exit 1
fi
if [[ $probe == MEMCHECK ]]; then
    mcopy -o -i "$m" "$b/$exe" ::/ || exit 1
else
    mcopy -o -i "$m" "$b/$exe" "$b/WINMM.DLL" ::/ || exit 1
fi
mtype -i "$m" ::/SHELL.INI | sed "s/^Probe=W32PROBE.EXE.*/Probe=$exe\\r/" > "$tmp/SHELL.INI" || exit 1
grep -qF "Probe=$exe" "$tmp/SHELL.INI" || exit 1
mcopy -o -i "$m" "$tmp/SHELL.INI" ::/SHELL.INI || exit 1
{
    printf '@ECHO OFF\r\n'
    for s in ${SET:-}; do printf 'SET W98RW_%s\r\n' "$s"; done
    printf 'W98RW\r\nW32RUN SHELL\r\n'
} > "$tmp/AUTOEXEC.BAT"
mcopy -o -i "$m" "$tmp/AUTOEXEC.BAT" ::/AUTOEXEC.BAT || exit 1
log="$tmp/debug.log"
args=()
if [[ -n ${WAIT_PC_LOG:-} ]]; then
    args+=(-chardev "file,id=pc,path=$WAIT_PC_LOG" -device isa-debugcon,iobase=0xe8,chardev=pc)
fi
[[ -n ${ICOUNT:-} ]] && args+=(-icount "shift=$ICOUNT,sleep=off")
"$qemu" -cpu "$qcpu" -m "$ram" "${args[@]}" -rtc base=2026-01-15T12:00:00 -vga cirrus -display none \
    -no-reboot -nic none -monitor none -serial none -debugcon "file:$log" \
    -drive "file=$img,format=raw,if=ide,index=0,throttling.bps-total=$bps" -boot c &
pid=$!
start=$(date +%s)
until grep -aqE "^$probe (done|FAIL)|panic:" "$log" 2>/dev/null; do
    if ! kill -0 $pid 2>/dev/null || (( $(date +%s) - start > ${DISKBG_TIMEOUT:-600} )); then
        echo "FAIL: no $probe done"
        break
    fi
    sleep 1
done
kill $pid 2>/dev/null
wait $pid 2>/dev/null
diskwait=on
for s in ${SET:-}; do
    case ${s^^} in
        DISKWAIT=OFF) diskwait=off ;;
        DISKWAIT=*) diskwait=on ;;
    esac
done
printf 'BENCHCFG cpu=%s ram=%s bps=%s icount=%s diskwait=%s\n' \
    "$qcpu" "$ram" "$bps" "${ICOUNT:-off}" "$diskwait"
grep -aE "^$probe|^WAITCLOCK |^(DISKCLOCK|KFSWAIT|KFLUSH|LOADTRACE|KSEG|SLICED|BPH) |^kio|watchdog|panic" "$log" | tr -d '\r'
grep -aq "^$probe done" "$log" && ! grep -aqE "^$probe FAIL|panic:|watchdog:" "$log"
