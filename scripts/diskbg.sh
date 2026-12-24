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
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$root/scripts/cpu.sh"
source "$root/scripts/guest.sh"
source "$root/scripts/probe.sh"
bps=${DISKBG_BPS:-1048576}
case ${PROFILE:-$(case $cpu_level in 4) echo 486;; 5) echo pentium;; *) echo pentium3;; esac)} in
486) qcpu=486,tsc=on ram=20 ;;
pentium) qcpu=pentium,mmx=on ram=32 ;;
*) qcpu=pentium3 ram=64 ;;
esac
probe_disk
probe_room 32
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
    put "$b/WAITDLL.DLL" ::/
fi
put "$b/$exe" ::/
[[ $probe == MEMCHECK ]] || put "$b/WINMM.DLL" ::/
probe_in_shell "$exe"
probe_autoexec ''
args=()
if [[ -n ${WAIT_PC_LOG:-} ]]; then
    args+=(-chardev "file,id=pc,path=$WAIT_PC_LOG" -device isa-debugcon,iobase=0xe8,chardev=pc)
fi
timed "$qcpu" "$ram" "${ICOUNT:-}" "$log" "${args[@]}" -drive "$ide,file=$img,index=0,throttling.bps-total=$bps"
until_line "${DISKBG_TIMEOUT:-600}" "^$probe (done|FAIL)|panic:" || echo "FAIL: no $probe done"
stop
diskwait=on
for s in ${SET:-}; do
    case ${s^^} in
        DISKWAIT=OFF) diskwait=off ;;
        DISKWAIT=*) diskwait=on ;;
    esac
done
printf 'BENCHCFG cpu=%s ram=%s bps=%s icount=%s diskwait=%s\n' \
    "$qcpu" "$ram" "$bps" "${ICOUNT:-off}" "$diskwait"
probe_lines "$probe" '^WAITCLOCK |^(DISKCLOCK|KFSWAIT|KFLUSH|LOADTRACE|KSEG|SLICED|BPH) |^kio' && ! grep -aq "^$probe FAIL" "$log"
