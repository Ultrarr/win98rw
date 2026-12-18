#!/usr/bin/env bash
# Fetches the pinned FreeType sources W98TTF.DLL is built from (THIRD_PARTY.md)
# into build/freetype-src. They are not kept in the repository. Only the
# directories the build needs are checked out (a sparse, blob-less clone).
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$root/scripts/freetype.env"
src="$root/build/freetype-src"
dirs=(include src/base src/truetype src/sfnt src/raster LICENSE.TXT docs/GPLv2.TXT docs/FTL.TXT)
if [[ "$(git -C "$src" rev-parse HEAD 2>/dev/null)" != "$FREETYPE_COMMIT" ]]; then
    if [[ ! -d "$src/.git" ]]; then
        git init -q "$src"
        git -C "$src" remote add origin "$FREETYPE_REPO"
    fi
    git -C "$src" sparse-checkout set --no-cone "${dirs[@]}"
    # A blobless fetch defers file downloads until checkout. Retry both.
    for i in 1 2 3 4; do
        git -C "$src" fetch -q --depth 1 --filter=blob:none origin "$FREETYPE_COMMIT" &&
            git -C "$src" checkout -q --force "$FREETYPE_COMMIT" && break
        [[ $i -eq 4 ]] && { echo "cannot fetch FreeType $FREETYPE_COMMIT" >&2; exit 1; }
        sleep $((i * 5))
    done
fi
