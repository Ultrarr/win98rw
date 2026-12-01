#!/usr/bin/env bash
# Runs Wine's conformance tests on Windows 98 in QEMU, for the numbers
# win98rw's are compared with (docs/directx/winetest.md). Local only: the
# Windows image is never part of the repository or of CI.
#   scripts/winetest-ref.sh DISK.IMG [OUT.LST]
# DISK.IMG  a raw hard disk image with Windows 98 installed (the first
#           partition FAT32 or FAT16) that boots to the desktop without
#           questions, such as the reference image of docs/BASELINE.md after
#           its first boot. It is not changed: the tests run on a copy,
#           $b/wine/ref.img.
# OUT.LST   where the results go, in tests/wine/winetest.lst's format
#           (default $b/wine/win98.lst); the log is $b/logs/winetest-ref.log
# Needs `scripts/winetest.sh fetch build` first. The tests go to
# C:\WINETEST with the list, WIN.INI's run= starts WINETEST.EXE /T, and the
# runner writes its results to port E9h (QEMU's debug console), which
# Win32 programs reach on Windows 98. QEMU stops at the runner's last line.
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

mmd -i "$p" ::/WINETEST 2>/dev/null || true
cp "$root/tests/wine/winetest.lst" "$w/tmp/WINETEST.LST"
mcopy -o -i "$p" "$w"/*_T.EXE "$w/WINETEST.EXE" "$w/tmp/WINETEST.LST" ::/WINETEST/
# WIN.INI: [windows] run=C:\WINETEST\WINETEST.EXE /T
mcopy -o -i "$p" ::/WINDOWS/WIN.INI "$w/tmp/WIN.INI"
python3 - "$w/tmp/WIN.INI" <<'PY'
import sys
path = sys.argv[1]
lines = open(path, 'rb').read().decode('latin-1').split('\r\n')
run = 'run=C:\\WINETEST\\WINETEST.EXE /T'
out, section, done = [], None, False
for l in lines:
    s = l.strip()
    if s.startswith('['):
        if section == 'windows' and not done:
            out.append(run); done = True
        section = s[1:-1].lower()
    elif section == 'windows' and s.lower().startswith('run='):
        l = run; done = True
    out.append(l)
if not done:
    if section != 'windows':
        out.append('[windows]')
    out.append(run)
open(path, 'wb').write('\r\n'.join(out).encode('latin-1'))
PY
mcopy -o -i "$p" "$w/tmp/WIN.INI" ::/WINDOWS/WIN.INI

rm -f "$log"
qemu=${QEMU:-qemu-system-i386}
"$qemu" -cpu pentium3 -m 64 -vga cirrus -display none -nic none -monitor none -serial none \
    -audiodev none,id=snd -device sb16,audiodev=snd -debugcon "file:$log" \
    -drive "file=$img,format=raw,if=ide,index=0" -boot c &
pid=$!
trap 'kill $pid 2>/dev/null || true' EXIT
limit=$(( $(date +%s) + ${WINETEST_TIMEOUT:-3600} ))
until grep -aqE '^WINETEST: (PASS|FAIL)' "$log" 2>/dev/null; do
    if ! kill -0 $pid 2>/dev/null || (( $(date +%s) > limit )); then
        echo "winetest-ref: the runner did not finish (log: $log)" >&2
        exit 1
    fi
    sleep 5
done
kill $pid 2>/dev/null || true
grep -a '^WINETEST: ' "$log" | grep -av '^WINETEST: [A-Z0-9_]*\.EXE '
{
    echo "# Wine's conformance tests on Windows 98 (scripts/winetest-ref.sh), $(date -u +%F)"
    grep -a '^WINETEST-LST: ' "$log" | sed 's/^WINETEST-LST: //; s/\r$//'
} > "$out"
echo "winetest-ref: results in $out"
