#!/usr/bin/env bash
# FLUSHGAP.EXE in QEMU on a disk with an old drive's seeks (docs/testing/win32.md,
# "Pauses while files are flushed"): a copy of build/bench.img, served by
# scripts/faultdisk.py, whose desktop starts FLUSHGAP instead of the probe. The
# machine is stopped at FLUSHGAP's last flush, fsck.fat looks at the disk, and a
# second boot reads the files. Prints its lines. B= picks the build, EXE= another
# build's probe, SEEK= (ms, default 12) and KIBPS= (default 1536) the drive
# (both 0: no delays), QCPU= and RAM= the machine (plain 486, 20 MiB),
# SET="NAME=VALUE ..." W98RW_ switches without the prefix, VERIFY=0 leaves
# the second boot out, KEEP=file saves the whole log. PROBE=WRITESPD runs that
# probe instead (the same document, "Writing files"), on a disk with 48 MiB
# free, ARGS= its arguments (quick, memory).
set -uo pipefail
qemu=${QEMU:-qemu-system-i386}
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
b=${B:-$root/build}
export MTOOLS_SKIP_CHECK=1
tmp=$(mktemp -d)
server= pid=
trap '[[ -n $pid ]] && kill "$pid" 2>/dev/null; [[ -n $server ]] && kill "$server" 2>/dev/null; rm -rf "$tmp"' EXIT
img="$tmp/c.img" m="$tmp/c.img@@32256" log="$tmp/debug.log"
probe=${PROBE:-FLUSHGAP}
if [[ $probe == FLUSHGAP ]]; then
    cp --sparse=always "$b/bench.img" "$img" || exit 1
else
    source "$root/scripts/disk.sh"
    mkdir "$tmp/c" && mcopy -s -n -i "$b/bench.img@@32256" '::/*' "$tmp/c/" && mkdisk_from "$img" "$tmp/c" BENCH 48 || exit 1
fi
mcopy -o -i "$m" "${EXE:-$b/$probe.EXE}" "::/$probe.EXE" && mcopy -o -i "$m" "$b/WINMM.DLL" ::/ || exit 1
mtype -i "$m" ::/SHELL.INI | sed "s/^Probe=W32PROBE.EXE.*/Probe=$probe.EXE ${ARGS:-}\r/" > "$tmp/SHELL.INI"
grep -qF "Probe=$probe.EXE" "$tmp/SHELL.INI" || exit 1
{
    printf '@ECHO OFF\r\n'
    for s in ${SET:-}; do printf 'SET W98RW_%s\r\n' "$s"; done
    printf 'W98RW\r\nW32RUN SHELL\r\n'
} > "$tmp/AUTOEXEC.BAT"
mcopy -o -i "$m" "$tmp/SHELL.INI" "$tmp/AUTOEXEC.BAT" ::/ || exit 1

boot() {                            # boot SEEK KIBPS DONE: until the line DONE
    rm -f "$tmp/nbd" "$log"
    python3 "$root/scripts/faultdisk.py" "$img" "$tmp/nbd" "$1" "$2" &
    server=$!
    until [[ -S $tmp/nbd ]]; do sleep 0.1; kill -0 "$server" || exit 1; done
    "$qemu" -cpu "${QCPU:-486}" -m "${RAM:-20}" -rtc base=2026-01-15T12:00:00 -vga cirrus -display none \
        -no-reboot -nic none -monitor none -serial none -debugcon "file:$log" \
        -drive "driver=raw,file.driver=nbd,file.server.type=unix,file.server.path=$tmp/nbd,if=ide,index=0,cache=writeback" -boot c &
    pid=$!
    for (( i = 0; i < ${FLUSHGAP_TIMEOUT:-180} * 5; i++ )); do
        grep -aqE "^$probe ($3|FAIL)|panic:" "$log" 2>/dev/null && break
        kill -0 $pid 2>/dev/null || break
        sleep 0.2
    done
    kill $pid 2>/dev/null; wait $pid 2>/dev/null; pid=
    wait $server 2>/dev/null; server=
    grep -aE "^$probe|^kio|watchdog|panic" "$log" | tr -d '\r'
    [[ -n ${KEEP:-} ]] && cat "$log" >> "$KEEP"
    grep -aq "^$probe $3" "$log" && ! grep -aqE 'panic:|watchdog:' "$log"
}

printf '%sCFG cpu=%s ram=%s seek=%s kibps=%s set=%s\n' "$probe" "${QCPU:-486}" "${RAM:-20}" "${SEEK:-12}" "${KIBPS:-1536}" "${SET:-}"
boot "${SEEK:-12}" "${KIBPS:-1536}" done || exit 1
[[ ${VERIFY:-1} == 0 ]] && exit 0
dd if="$img" of="$tmp/part.img" bs=512 skip=63 conv=sparse status=none
fsck.fat -nv "$tmp/part.img" > "$tmp/fsck.log" || { echo "$probe fsck.fat FAIL"; tail -n +20 "$tmp/fsck.log"; exit 1; }
sed "s/Probe=$probe.EXE/Probe=$probe.EXE verify/" "$tmp/SHELL.INI" > "$tmp/S2" && mcopy -o -i "$m" "$tmp/S2" ::/SHELL.INI
boot 0 0 'verify done'
