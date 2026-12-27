#!/usr/bin/env bash
# Runs Wine's conformance tests on Windows 98 in QEMU, for the numbers
# win98rw's are compared with (docs/directx/winetest.md). Local only: the
# Windows image is never part of the repository or of CI.
#   scripts/winetest-ref.sh DISK.IMG [OUT.LST]
# DISK.IMG  a raw hard disk image with Windows 98 installed (the first
#           partition FAT32 or FAT16) that boots to the desktop without
#           questions, such as the reference image of docs/BENCH.md after
#           its first boot. Its desktop has to be at 16 bits a pixel: at
#           8 Direct3D has no RGB device. It is not changed: the tests run on a copy,
#           $b/wine/ref.img.
# OUT.LST   where the results go, in tests/wine/winetest.lst's format
#           (default $b/wine/win98.lst); the log is $b/logs/winetest-ref.log
# WINETEST_LIST= runs another list (some of the tests) instead of
# tests/wine/winetest.lst; WINETEST_ARGS= and WINETEST_REPORT_SUCCESS= see
# below. Needs `scripts/winetest.sh fetch build` first. The tests go to
# C:\WINETEST with the list, a batch file in the StartUp folder starts
# WINETEST.EXE /T, and the
# runner writes its results to port E9h (QEMU's debug console), which
# Win32 programs reach on Windows 98. QEMU stops at the runner's last line,
# or after a test that hangs, and starts again for the tests left.
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$root/scripts/cpu.sh"
[[ $# -ge 1 && -f $1 ]] || { echo "usage: $0 DISK.IMG [OUT.LST]" >&2; exit 2; }
w="$b/wine"
out=${2:-$w/win98.lst}
logs=${LOGS:-$b/logs}
log="$logs/winetest-ref.log"
img="$w/ref.img"
[[ -f $w/WINETEST.EXE ]] || { echo "run scripts/winetest.sh fetch build first" >&2; exit 1; }
mkdir -p "$logs" "$w/tmp"
cp --sparse=always "$1" "$img"
# the first partition's start, from the MBR
start=$(python3 -c 'import struct,sys; d=open(sys.argv[1],"rb").read(512); print(struct.unpack_from("<I", d, 454)[0])' "$img")
p="$img@@$((start * 512))"

list=${WINETEST_LIST:-$root/tests/wine/winetest.lst}
grep -v '^#' "$list" | grep -v '^[[:space:]]*$' > "$w/tmp/remaining.lst" || true
: > "$w/tmp/results.lst"
rm -f "$log"
qemu=${QEMU:-qemu-system-i386}
pid=
trap '[[ -n $pid ]] && kill $pid 2>/dev/null || true' EXIT
limit=$(( $(date +%s) + ${WINETEST_TIMEOUT:-3600} ))
# One boot runs the tests left. A test that is still running at its limit
# is ended by the runner, but Windows 98 often starts nothing after that
# (error 8): the boot ends there and the next one, on a fresh copy of the
# disk, goes on with the test after it. A boot that gives no result for a
# test's limit and two more minutes counts that test as a timeout too.
while [[ -s $w/tmp/remaining.lst ]]; do
    cp --sparse=always "$1" "$img"
    mmd -i "$p" ::/WINETEST 2>/dev/null || true
    sed 's/$/\r/' "$w/tmp/remaining.lst" > "$w/tmp/WINETEST.LST"
    mcopy -o -i "$p" "$w"/*_T.EXE "$w/WINETEST.EXE" "$w/tmp/WINETEST.LST" ::/WINETEST/
    # started from the StartUp folder (WIN.INI's run= takes no arguments)
    # WINETEST_ARGS=/A: every line of each test's output, to see where it
    # stops; WINETEST_REPORT_SUCCESS=1: each check that passes too, so the
    # last line names the check a crash or hang comes after (tests/wine/skip.lst)
    {
        printf '@ECHO OFF\r\n'
        [[ -n ${WINETEST_REPORT_SUCCESS:-} ]] && printf 'SET WINETEST_REPORT_SUCCESS=%s\r\n' "$WINETEST_REPORT_SUCCESS"
        printf 'C:\\WINETEST\\WINETEST.EXE /T %s\r\n' "${WINETEST_ARGS:-}"
    } > "$w/tmp/WINETEST.BAT"
    mcopy -o -i "$p" "$w/tmp/WINETEST.BAT" "::/WINDOWS/Start Menu/Programs/StartUp/"
    part="$log.part"
    rm -f "$part"
    "$qemu" -cpu pentium3 -m 64 -vga cirrus -display none -nic none -monitor "${WINETEST_MONITOR:-none}" -serial none \
        -audiodev none,id=snd -device sb16,audiodev=snd -debugcon "file:$part" \
        -drive "file=$img,format=raw,if=ide,index=0" -boot c &
    pid=$!
    first=$(head -n 1 "$w/tmp/remaining.lst")
    secs=$(awk '{ print ($4 ? $4 : 120) }' <<< "$first")
    since=$(date +%s) done_n=0 boot_ok=0
    while kill -0 $pid 2>/dev/null; do
        sleep 5
        n=$(grep -ac '^WINETEST-LST: ' "$part" 2>/dev/null || true)
        if (( n > done_n )); then
            done_n=$n since=$(date +%s)
            secs=$(awk -v k=$((n + 1)) 'NR == k { print ($4 ? $4 : 120) }' "$w/tmp/remaining.lst")
        fi
        grep -aqE '^WINETEST: (PASS|FAIL)' "$part" && break
        grep -aqE '^WINETEST-LST: .* timeout [0-9]+' "$part" && break
        if (( $(date +%s) - since > ${secs:-120} + 120 + (done_n ? 0 : 300) )) || (( $(date +%s) > limit )); then
            # no word from the test: Windows itself is stuck
            read -r exe test _ s <<< "$(sed -n "$((done_n + 1))p" "$w/tmp/remaining.lst")"
            [[ -n ${exe:-} ]] && printf 'WINETEST-LST: %s %s timeout %s\r\n' "$exe" "$test" "${s:-120}" >> "$part"
            break
        fi
    done
    kill $pid 2>/dev/null || true
    wait $pid 2>/dev/null || true
    pid=
    cat "$part" >> "$log"
    grep -a '^WINETEST-LST: ' "$part" | sed 's/^WINETEST-LST: //; s/\r$//' >> "$w/tmp/results.lst"
    n=$(grep -ac '^WINETEST-LST: ' "$part" || true)
    (( n > 0 )) || { echo "winetest-ref: no test ran in this boot (log: $log)" >&2; exit 1; }
    tail -n +$((n + 1)) "$w/tmp/remaining.lst" > "$w/tmp/rest.lst"
    mv "$w/tmp/rest.lst" "$w/tmp/remaining.lst"
    (( $(date +%s) <= limit )) || { echo "winetest-ref: out of time (log: $log)" >&2; exit 1; }
done
grep -a '^WINETEST: ' "$log" | grep -av '^WINETEST: [A-Z0-9_]*\.EXE '
{
    echo "# Wine's conformance tests on Windows 98 (scripts/winetest-ref.sh), $(date -u +%F)"
    cat "$w/tmp/results.lst"
} > "$out"
echo "winetest-ref: results in $out"
