#!/usr/bin/env bash
# Fetches the pinned ReactOS sources the WDM layer builds from (KS.SYS,
# PORTCLS.SYS, DRMK.SYS and the headers they need; THIRD_PARTY.md) into
# build/reactos-src, and expands ReactOS's DDK header templates there with
# tools/xdkgen.py. They are not kept in the repository. Only the
# directories listed below are checked out (a sparse, blob-less clone).
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$root/scripts/reactos.env"
src="$root/build/reactos-src"
dirs=(drivers/ksfilter/ks drivers/wdm/audio/backpln/portcls drivers/wdm/audio/drm/drmk
      sdk/include/crt sdk/include/ddk sdk/include/psdk sdk/include/reactos sdk/include/vcruntime
      sdk/include/ndk sdk/include/xdk sdk/include/dxsdk)

if [[ "$(git -C "$src" rev-parse HEAD 2>/dev/null)" != "$REACTOS_COMMIT" || ! -f "$src/gen/ddk/wdm.h" ]]; then
    if [[ ! -d "$src/.git" ]]; then
        git init -q "$src"
        git -C "$src" remote add origin "$REACTOS_REPO"
    fi
    git -C "$src" sparse-checkout set --no-cone "${dirs[@]/%//}"
    # A blobless fetch defers file downloads until checkout. Retry both.
    for i in 1 2 3 4; do
        git -C "$src" fetch -q --depth 1 --filter=blob:none origin "$REACTOS_COMMIT" &&
            git -C "$src" checkout -q --force "$REACTOS_COMMIT" && break
        [[ $i -eq 4 ]] && { echo "cannot fetch ReactOS $REACTOS_COMMIT" >&2; exit 1; }
        sleep $((i * 5))
    done
    mkdir -p "$src/gen/ddk" "$src/gen/psdk"
    for t in wdm:ddk ntddk:ddk ntifs:ddk devioctl:psdk ntdef:psdk winnt:psdk; do
        (cd "$src/sdk/include/xdk" && python3 "$root/tools/xdkgen.py" "${t%%:*}.template.h" "$src/gen/${t#*:}/${t%%:*}.h")
    done
fi
# our changes to the ReactOS sources (ntkern/reactos/patches, docs/WDM.md),
# applied again whenever they change
want=$(cat "$root"/ntkern/reactos/patches/*.patch | sha256sum | cut -c1-16)
if [[ "$(cat "$src/gen/patched" 2>/dev/null)" != "$want" ]]; then
    git -C "$src" checkout -q --force HEAD
    for p in "$root"/ntkern/reactos/patches/*.patch; do
        git -C "$src" apply "$p"
    done
    echo "$want" > "$src/gen/patched"
fi
touch "$src/gen/ddk/wdm.h"
