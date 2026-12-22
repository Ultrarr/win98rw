#!/usr/bin/env bash
# CALLGAP.EXE in QEMU (docs/testing/win32.md, "Pauses in long DLL calls"):
# a copy of build/bench.img whose desktop starts CALLGAP instead of the probe.
# Prints its lines. B= picks the build, CALLGAP= another build's probe,
# ICOUNT= the 2^n ns an instruction takes (default 5, the 486 of bench.sh;
# empty: the host's speed), QCPU= and RAM= the machine (486, 20 MiB),
# KEEP=file saves the whole log.
set -uo pipefail
qemu=${QEMU:-qemu-system-i386}
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
b=${B:-$root/build}
export MTOOLS_SKIP_CHECK=1
tmp=$(mktemp -d)
pid=
trap '[[ -n $pid ]] && kill "$pid" 2>/dev/null; rm -rf "$tmp"' EXIT
img="$tmp/c.img" m="$tmp/c.img@@32256" log="$tmp/debug.log"
cp --sparse=always "$b/bench.img" "$img" || exit 1
mcopy -o -i "$m" "${CALLGAP:-$b/CALLGAP.EXE}" "$b/WINMM.DLL" ::/ || exit 1
mtype -i "$m" ::/SHELL.INI | sed 's/^Probe=W32PROBE.EXE.*/Probe=CALLGAP.EXE\r/' > "$tmp/SHELL.INI"
grep -qF 'Probe=CALLGAP.EXE' "$tmp/SHELL.INI" || exit 1
head -c 700000 "$b/KERNEL32.DLL" "$b/USER32.DLL" "$b/GDI32.DLL" -q > "$tmp/CALLGAP.DAT"    # any bytes: a source on the disk
mcopy -o -i "$m" "$tmp/CALLGAP.DAT" ::/ || exit 1
printf '@ECHO OFF\r\nW98RW /T\r\nW32RUN SHELL\r\n' > "$tmp/AUTOEXEC.BAT"
mcopy -o -i "$m" "$tmp/SHELL.INI" "$tmp/AUTOEXEC.BAT" ::/ || exit 1
icount=${ICOUNT-5}
"$qemu" -cpu "${QCPU:-486}" -m "${RAM:-20}" ${icount:+-icount "shift=$icount,sleep=off"} \
    -rtc base=2026-01-15T12:00:00 -vga cirrus -display none \
    -no-reboot -nic none -monitor none -serial none -debugcon "file:$log" \
    -drive "file=$img,format=raw,if=ide,index=0" -boot c &
pid=$!
for (( i = 0; i < ${CALLGAP_TIMEOUT:-180} * 2; i++ )); do
    grep -aqE '^CALLGAP (done|FAIL)|panic:' "$log" 2>/dev/null && break
    kill -0 $pid 2>/dev/null || break
    sleep 0.5
done
printf 'CALLGAPCFG cpu=%s ram=%s icount=%s\n' "${QCPU:-486}" "${RAM:-20}" "$icount"
grep -aE '^CALLGAP|watchdog|panic' "$log" | tr -d '\r'
[[ -n ${KEEP:-} ]] && cp "$log" "$KEEP"
grep -aq '^CALLGAP done' "$log" && ! grep -aqE 'panic:|watchdog:' "$log"
