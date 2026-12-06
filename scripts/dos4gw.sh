#!/usr/bin/env bash
# Fetches DOS4GW.EXE and WMAKE.EXE (scripts/dos4gw.env) into build/dos4gw/:
# a real DOS/4GW client for the DPMI host of a DOS VM (DOSPRMPT /T runs it
# in its window). The archive is checked and dropped; the two files stay.
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$root/scripts/dos4gw.env"
out="$root/build/dos4gw"
mkdir -p "$out"
ok() { echo "$2  $1" | sha256sum -c --quiet - >/dev/null 2>&1; }
if ok "$out/DOS4GW.EXE" "$DOS4GW_SHA256" && ok "$out/WMAKE.EXE" "$WMAKE_SHA256"; then
    touch "$out/DOS4GW.EXE"
    exit 0
fi
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
curl -fsSL --retry 3 -o "$tmp/ow.tar.xz" "$OW_URL"
echo "$OW_SHA256  $tmp/ow.tar.xz" | sha256sum -c --quiet -
tar xJf "$tmp/ow.tar.xz" -C "$tmp" ./binw/dos4gw.exe ./binw/wmake.exe
cp "$tmp/binw/dos4gw.exe" "$out/DOS4GW.EXE"
cp "$tmp/binw/wmake.exe" "$out/WMAKE.EXE"
ok "$out/DOS4GW.EXE" "$DOS4GW_SHA256" && ok "$out/WMAKE.EXE" "$WMAKE_SHA256" ||
    { echo 'dos4gw.sh: unexpected files in the archive' >&2; exit 1; }
