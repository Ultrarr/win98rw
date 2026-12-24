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
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$root/scripts/guest.sh"
out=${BENCH_OUT:-$root/build/bench-win98}
mkdir -p "$out"
"$qemu" --version | head -1
names=()
while read -r key cpu ram shift; do
    [[ -n $profiles && " $profiles " != *" $key "* ]] && continue
    name=$key-${ram}m log=$out/$key-${ram}m.log start=$SECONDS
    timed "$cpu" "$ram" "$shift" "$log" -drive "$snap,file=$disk,index=0"
    until_line "${BENCH_TIMEOUT:-900}" 'PROBE done' || echo "FAIL $name: no PROBE done"
    stop
    echo "ran $name in $(( SECONDS - start )) s"
    names+=("$name:$shift:$ram:$log")
done < <(bench_machines)
python3 "$root/tools/bench/bench.py" --system win98 ${vmm32:+--kernel-kb "$vmm32"} \
    --out "$out" "${names[@]}"
cat "$out/results.json"
