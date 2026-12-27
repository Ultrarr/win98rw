#!/usr/bin/env bash
# Fetches the pinned GLU sources GLU32.DLL is built from (THIRD_PARTY.md)
# into build/glu-src. They are not kept in the repository.
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$root/scripts/glu.env"
src="$root/build/glu-src"
[[ "$(cat "$src/.version" 2>/dev/null)" == "$GLU_SHA256" ]] && exit 0
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
name="glu-$GLU_VERSION.tar.xz"
fetch() { curl -fsSL --retry 3 --connect-timeout 20 -o "$tmp/$name" "$1/$name" && sha256sum -c --quiet <<< "$GLU_SHA256  $tmp/$name"; }
fetch https://archive.mesa3d.org/glu || fetch https://mesa.freedesktop.org/archive/glu ||
    { echo "cannot fetch $name" >&2; exit 1; }
rm -rf "$src"
mkdir -p "$src"
tar -xJf "$tmp/$name" -C "$src" --strip-components=1
echo "$GLU_SHA256" > "$src/.version"
