# Sourced by the scripts that start QEMU, after scripts/cpu.sh where the
# build matters. Needs $root. QEMU=path picks the emulator.
#
# Tests (test-qemu.sh, test-module.sh, fatvol.sh ...):
#   boot LIMIT CPU RAM LOG ARG...  the test machine: ends itself through
#       isa-debug-exit, so a passed run (DONE.COM) returns 1; the kernel's
#       log goes to LOG. No monitor and no serial port unless the ARGs have
#       them. Killed after LIMIT seconds. Drives: -drive "$ide,file=..."
#       writes to the file, "$snap,file=..." drops the writes.
#   has PATTERN...      each must be in $log (-F first: plain text)
#   never PATTERN...    none may be in $log
#   times N PATTERN     exactly N lines of $log, "N+": at least N
#   miss TEXT           something else is wrong
#       These print what is wrong and clear $ok.
#   machines CPU:RAM... those that PROFILES names (empty: all) and whose
#       CPU runs the build; "use" makes one of them $cpu, $ram and $id
#   report NAME [PATTERN]  PASS or FAIL from $ok and $rc, for the summary
#       too; a failure prints the log, a pass the lines with PATTERN (-E)
#
# Measurements (bench.sh, qprof.sh, the *gap.sh probes ...):
#   timed CPU RAM SHIFT LOG ARG...  the machine of docs/BENCH.md in the
#       background, $pid: with SHIFT an instruction takes 2^SHIFT ns of the
#       virtual clock, empty: the host's speed
#   until_line LIMIT PATTERN  waits for a line of $log (-E), at most LIMIT s
#   stop                ends that QEMU
#   bench_machines      the machines of docs/BENCH.md: "key cpu ram shift"
qemu=${QEMU:-qemu-system-i386}
profiles=${PROFILES:-}
ide=format=raw,if=ide
snap=$ide,snapshot=on
fail=0 summary=
export MTOOLS_SKIP_CHECK=1

boot() {
    local limit=$1 cpu=$2 ram=$3 log=$4 none=()
    shift 4
    [[ " $* " == *' -monitor '* ]] || none+=(-monitor none)
    [[ " $* " == *' -serial '* ]] || none+=(-serial none)
    timeout "$limit" "$qemu" -cpu "$cpu" -m "$ram" -display none -no-reboot -nic none "${none[@]}" \
        -debugcon "file:$log" -device isa-debug-exit,iobase=0xf4,iosize=0x01 "$@" -boot c
}

miss() { ok=0; echo "    $*"; }
has() {
    local how=-qa want
    [[ $1 == -F ]] && { how=-qaF; shift; }
    for want; do grep $how -- "$want" "$log" || miss "missing: $want"; done
}
never() {
    local bad
    for bad; do ! grep -qa -- "$bad" "$log" || miss "unexpected: $bad"; done
}
times() {
    local n
    n=$(grep -ac -- "$2" "$log") || true
    if [[ $1 == *+ ]]; then (( n >= ${1%+} )); else (( n == $1 )); fi || miss "$n times, not $1: $2"
}

machines() {
    local m key
    for m; do
        key=${m%%[,:]*}
        [[ -n $profiles && " $profiles " != *" $key "* ]] && continue
        (( $(qemu_level "${m%:*}") < cpu_level )) || echo "$m"
    done
}
use() { cpu=${1%:*} ram=${1#*:}; id=${cpu%%,*}-${ram}m; }

indent() { sed 's/^/    /' "$@"; }
result() { # NAME OK [DETAIL]: the line and the summary; false on a failure
    if (( $2 )); then
        echo "PASS $1${3:-}"; summary+="$1 1/1  "
    else
        echo "FAIL $1${3:-}"; summary+="$1 0/1  "; fail=1
        return 1
    fi
}
report() {
    if [[ $rc -eq 1 && $ok -eq 1 ]]; then
        result "$1" 1
        [[ -z ${2:-} ]] || grep -aE "$2" "$log" | indent
    else
        result "$1" 0 " (qemu exit $rc)"
        indent "$log"
    fi
}

timed() {
    local cpu=$1 ram=$2 shift=$3 log=$4 none=()
    shift 4
    [[ " $* " == *' -monitor '* ]] || none=(-monitor none)
    rm -f "$log"
    "$qemu" -cpu "$cpu" -m "$ram" ${shift:+-icount "shift=$shift,sleep=off"} -rtc base=2026-01-15T12:00:00 \
        -vga cirrus -display none -no-reboot -nic none "${none[@]}" -serial none -debugcon "file:$log" "$@" -boot c &
    pid=$!
}
until_line() {
    local end=$(( SECONDS + $1 ))
    until grep -aqE "$2" "$log" 2>/dev/null; do
        kill -0 "$pid" 2>/dev/null && (( SECONDS < end )) || return 1
        sleep 0.2
    done
}
stop() { kill "${pid:?}" 2>/dev/null; wait "$pid" 2>/dev/null; pid=; }
bench_machines() {
    printf '%s\n' '486 486,tsc=on 20 5' 'pentium pentium,mmx=on 32 3' 'pentium3 pentium3 64 1'
}
