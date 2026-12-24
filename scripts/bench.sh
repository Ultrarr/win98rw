#!/usr/bin/env bash
# Speed and memory measurements in QEMU (docs/BENCH.md): boots
# build/bench.img for each CPU/RAM profile with a deterministic virtual
# clock (-icount: every guest instruction takes 2^shift ns, idle time is
# skipped), lets W32PROBE /B measure from the desktop shell's [Startup],
# and compares the numbers with Windows 98 (docs/bench/win98.json) and,
# when BENCH_PREV names an earlier results.json, with that run.
#
# Profiles follow the test laptops: a 486 with 20 MiB at 2^5 ns per
# instruction (about 31 MIPS, Libretto 20CT), a Pentium MMX with 32 MiB at
# 2^3 ns (125 MIPS, Libretto 70CT), a Pentium III with 64 MiB at 2^1 ns
# (500 MIPS, VAIO Z505). The 486 gets a TSC so the probe can read the
# virtual clock (QEMU's TSC counts virtual nanoseconds under -icount).
#
# Each build is measured on its own CPU's profile: the 486 build (CPU=486)
# on the 486, CPU=pmmx on the Pentium MMX, CPU=p2 on the Pentium III
# (scripts/cpu.sh, B=dir). PROFILES="486 pentium3" picks the profiles
# instead, any the build's CPU can run (for a comparison by hand).
# QEMU=path picks the emulator,
# BENCH_OUT=dir the output folder (default B/bench), BENCH_PREV=file
# the results to compare with, BENCH_STRICT=1 fails on a regression (a
# probe that hangs or does not finish counts as one; a program that crashes
# fails it always), BENCH_TIMEOUT the
# seconds a profile may take (default 600; the Pentium III profile at
# 2^1 ns per instruction takes 130 to 360 s on GitHub's runners).
# Output: BENCH_OUT/{PROFILE.log,results.json,report.md}.
set -uo pipefail
qemu=${QEMU:-qemu-system-i386}
profiles=${PROFILES:-}
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$root/scripts/cpu.sh"
out=${BENCH_OUT:-$b/bench}
mkdir -p "$out"
args=()
if [[ -n ${BENCH_PREV:-} ]]; then
    if [[ ! -f $BENCH_PREV ]]; then
        echo "Missing previous benchmark: $BENCH_PREV" >&2
        # A first CI run can legitimately have no earlier artifact.
        if [[ ${BENCH_STRICT:-0} == 1 ]]; then exit 1; fi
    elif [[ $BENCH_PREV -ef $out/results.json || $BENCH_PREV -ef $out/report.md ]]; then
        echo "Choose a separate BENCH_OUT to preserve $BENCH_PREV" >&2
        exit 1
    else
        args+=(--prev "$BENCH_PREV")
    fi
fi
"$qemu" --version | head -1
fail=0
names=()
for p in "486 486,tsc=on 20 5" "pentium pentium,mmx=on 32 3" "pentium3 pentium3 64 1"; do
    set -- $p
    key=$1 cpu=$2 ram=$3 shift=$4 name="$1-${3}m"
    [[ -n $profiles && " $profiles " != *" $key "* ]] && continue
    if [[ -n $profiles ]]; then
        (( $(qemu_level "$cpu") < cpu_level )) && continue  # the build needs a newer CPU
    else
        (( $(qemu_level "$cpu") != cpu_level )) && continue # the build's own CPU only
    fi
    log="$out/$name.log"
    rm -f "$log"
    start=$(date +%s)
    "$qemu" -cpu "$cpu" -m "$ram" -icount "shift=$shift,sleep=off" \
        -rtc base=2026-01-15T12:00:00 -vga cirrus -display none -no-reboot \
        -nic none -monitor none -serial none -debugcon "file:$log" \
        -drive "file=$b/bench.img,format=raw,if=ide,index=0,snapshot=on" -boot c &
    pid=$!
    # the probe ends with "PROBE done"; the shell keeps running, so stop QEMU
    until grep -q 'PROBE done' "$log" 2>/dev/null; do
        if ! kill -0 $pid 2>/dev/null || (( $(date +%s) - start > ${BENCH_TIMEOUT:-600} )); then
            # reported as a regression by bench.py (fails only with BENCH_STRICT)
            echo "FAIL $name: no PROBE done"; break
        fi
        sleep 1
    done
    kill $pid 2>/dev/null; wait $pid 2>/dev/null
    # without the shell or the measured program the numbers mean nothing
    if grep -a 'the program ends' "$log"; then
        echo "FAIL $name: a program crashed"; fail=1
    fi
    echo "ran $name in $(( $(date +%s) - start )) s"
    names+=("$name:$shift:$ram:$log")
done
[[ ${BENCH_STRICT:-0} == 1 ]] && args+=(--strict)
python3 "$root/tools/bench/bench.py" --build "$b" --baseline "$root/docs/bench/win98.json" \
    --out "$out" "${args[@]}" "${names[@]}" || fail=1
cat "$out/report.md"
exit $fail
