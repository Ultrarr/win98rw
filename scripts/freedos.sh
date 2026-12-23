#!/usr/bin/env bash
# Builds the pinned FreeDOS kernel and fetches FreeCOM into build/freedos/.
# Output: build/freedos/{boot.img,KERNEL.SYS,COMMAND.COM,FAT16.BIN,
# FAT32LBA.BIN,FAT32CHS.BIN}
# FAT16.BIN is FreeDOS's FAT16 hard-disk boot sector (boot/boot.asm), for
# the system disk; scripts/mksystem.sh puts the partition's BPB into it.
# The FAT32 ones (boot32lb.asm for a BIOS with the INT 13h extensions,
# boot32.asm for one without) are for SETUP (docs/SETUP.md).
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$root/scripts/freedos.env"
out="$root/build/freedos"
src="$root/build/freedos-src"
mkdir -p "$out"

fetch() {
    [[ -f "$src/boot/boot.asm" && "$(git -C "$src" rev-parse HEAD 2>/dev/null)" == "$FREEDOS_COMMIT" ]] && return
    if [[ ! -d "$src/.git" ]]; then
        git init -q "$src"
        git -C "$src" remote add origin "$FREEDOS_REPO"
    fi
    git -C "$src" fetch -q --depth 1 origin "$FREEDOS_COMMIT"
    git -C "$src" checkout -q --force FETCH_HEAD
    git -C "$src" submodule update -q --init --depth 1
}

if [[ ! -f "$out/boot.img" ]]; then
    fetch
    bash "$src/scripts/libretto/bootstrap.sh" >/dev/null
    # build.sh builds KERNEL.SYS and a bootable FAT12 floppy test image, then
    # goes on to package optional runtime tools; only the first part is needed.
    bash "$src/scripts/libretto/build.sh" "$FREEDOS_PROFILE" >"$out/build.log" 2>&1 || true
    k="$src/_output/libretto-$FREEDOS_PROFILE-fat32"
    [[ -f "$k/KERNEL.SYS" && -f "$k/boot-test-32.img" ]] || {
        tail -40 "$out/build.log" >&2; echo 'FreeDOS build failed' >&2; exit 1; }
    cp "$k/KERNEL.SYS" "$out/KERNEL.SYS"
    cp "$k/boot-test-32.img" "$out/boot.img"
fi

if [[ ! -f "$out/FAT16.BIN" ]]; then
    fetch
    nasm -dISFAT16 -f bin -I "$src/boot/" -o "$out/FAT16.BIN" "$src/boot/boot.asm"
fi

if [[ ! -f "$out/FAT32LBA.BIN" || ! -f "$out/FAT32CHS.BIN" ]]; then
    fetch
    nasm -f bin -I "$src/boot/" -o "$out/FAT32LBA.BIN" "$src/boot/boot32lb.asm"
    nasm -f bin -I "$src/boot/" -o "$out/FAT32CHS.BIN" "$src/boot/boot32.asm"
fi

if [[ ! -f "$out/COMMAND.COM" ]]; then
    zip="$root/build/freecom.zip"
    curl -fsSL --retry 3 -o "$zip" "$FREECOM_URL"
    echo "$FREECOM_SHA256  $zip" | sha256sum -c --status
    python3 - "$zip" "$out/COMMAND.COM" <<'PY'
import sys, zipfile
z = zipfile.ZipFile(sys.argv[1])
# the release build (XMS swap, as FreeDOS ships it), not debug/: under
# win98rw the debug build crashes as a secondary shell (COMMAND /C, a new
# DOS VM) with its stack corrupted; the release build runs fine
name = next(n for n in z.namelist() if n.lower() == 'xmsswap/command.com')
open(sys.argv[2], 'wb').write(z.read(name))
PY
fi
echo "FreeDOS ready in $out"
