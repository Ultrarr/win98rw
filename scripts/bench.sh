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
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$root/scripts/cpu.sh"
source "$root/scripts/guest.sh"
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
names=()
while read -r key cpu ram shift; do
    name=$key-${ram}m
    [[ -n $profiles && " $profiles " != *" $key "* ]] && continue
    if [[ -n $profiles ]]; then
        (( $(qemu_level "$cpu") < cpu_level )) && continue  # the build needs a newer CPU
    else
        (( $(qemu_level "$cpu") != cpu_level )) && continue # the build's own CPU only
    fi
    log="$out/$name.log"
    start=$SECONDS
    timed "$cpu" "$ram" "$shift" "$log" -drive "$snap,file=$b/bench.img,index=0"
    # The shell keeps running after the probe. A probe that hangs is reported
    # as a regression by bench.py (fails only with BENCH_STRICT)
    until_line "${BENCH_TIMEOUT:-600}" 'PROBE done' || echo "FAIL $name: no PROBE done"
    stop
    # without the shell or the measured program the numbers mean nothing
    if grep -a 'the program ends' "$log"; then
        echo "FAIL $name: a program crashed"; fail=1
    fi
    echo "ran $name in $(( SECONDS - start )) s"
    names+=("$name:$shift:$ram:$log")
done < <(bench_machines)
[[ ${BENCH_STRICT:-0} == 1 ]] && args+=(--strict)
python3 "$root/tools/bench/bench.py" --build "$b" --baseline "$root/docs/bench/win98.json" \
    --out "$out" "${args[@]}" "${names[@]}" || fail=1
cat "$out/report.md"
exit $fail
