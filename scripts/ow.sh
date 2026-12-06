#!/usr/bin/env bash
# Fetches the Open Watcom C compiler for 16-bit Windows (the snapshot that
# scripts/dos4gw.env pins) into build/ow/: wcc, wrc and wlink for Linux,
# the Win16 headers and the 286 libraries. Only the 16-bit test DLL
# W16DLG.DLL (tests/w16dlg/) is built with it; THIRD_PARTY.md lists it.
# OW_TAR=file uses an archive already downloaded.
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$root/scripts/dos4gw.env"
out="$root/build/ow"
stamp="$out/.sha256"
if [[ -x "$out/binl64/wcc" && -f "$stamp" && $(cat "$stamp") == "$OW_SHA256" ]]; then
    touch "$out/binl64/wcc"
    exit 0
fi
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
tar=${OW_TAR:-$tmp/ow.tar.xz}
[[ -f "$tar" ]] || curl -fsSL --retry 3 -o "$tar" "$OW_URL"
echo "$OW_SHA256  $tar" | sha256sum -c --quiet -
rm -rf "$out"
mkdir -p "$out"
tar xJf "$tar" -C "$out" ./binl64/wcc ./binl64/wcci8601.int ./binl64/wrc ./binl64/wlink \
    ./binl64/wlink.lnk ./h ./lib286
echo "$OW_SHA256" > "$stamp"
touch "$out/binl64/wcc"
