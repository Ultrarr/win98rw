#!/usr/bin/env bash
# Measures the reference Windows 98 the same way scripts/bench.sh measures
# win98rw, once, on a local machine; the results go to
# docs/bench/win98.json. Windows itself is never stored in this repository
# or in CI: only the numbers. It is only run and measured from outside
# (docs/CLEANROOM.md).
#
#   scripts/bench-win98.sh DISK.img [VMM32_KB]
#
# DISK.img: a raw IDE disk with Windows 98 QuickInstall installed and
# prepared as docs/BENCH.md describes (W32PROBE.EXE in the StartUp folder,
# FM.EXE and FM.INI in C:\BENCH, C:\PROBE.BEN and C:\PROBE.DBG, BootDelay=0
# in MSDOS.SYS). The disk is opened with snapshot=on and never changes.
# VMM32_KB is the size of C:\WINDOWS\SYSTEM\VMM32.VXD for the kernel line.
# QEMU, PROFILES, BENCH_OUT (default build/bench-win98) and BENCH_TIMEOUT
# work as in scripts/bench.sh.
set -uo pipefail
disk=${1:?usage: bench-win98.sh DISK.img [VMM32_KB]}
vmm32=${2:-}
qemu=${QEMU:-qemu-system-i386}
profiles=${PROFILES:-}
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
out=${BENCH_OUT:-$root/build/bench-win98}
mkdir -p "$out"
"$qemu" --version | head -1
names=()
for p in "486 486,tsc=on 20 5" "pentium pentium,mmx=on 32 3" "pentium3 pentium3 64 1"; do
    set -- $p
    key=$1 cpu=$2 ram=$3 shift=$4 name="$1-${3}m"
    [[ -n $profiles && " $profiles " != *" $key "* ]] && continue
    log="$out/$name.log"
    rm -f "$log"
    start=$(date +%s)
    "$qemu" -cpu "$cpu" -m "$ram" -icount "shift=$shift,sleep=off" \
        -rtc base=2026-01-15T12:00:00 -vga cirrus -display none -no-reboot \
        -nic none -monitor none -serial none -debugcon "file:$log" \
        -drive "file=$disk,format=raw,if=ide,index=0,snapshot=on" -boot c &
    pid=$!
    until grep -q 'PROBE done' "$log" 2>/dev/null; do
        if ! kill -0 $pid 2>/dev/null || (( $(date +%s) - start > ${BENCH_TIMEOUT:-900} )); then
            echo "FAIL $name: no PROBE done"; break
        fi
        sleep 1
    done
    kill $pid 2>/dev/null; wait $pid 2>/dev/null
    echo "ran $name in $(( $(date +%s) - start )) s"
    names+=("$name:$shift:$ram:$log")
done
python3 "$root/tools/bench/bench.py" --system win98 ${vmm32:+--kernel-kb "$vmm32"} \
    --out "$out" "${names[@]}"
cat "$out/results.json"
