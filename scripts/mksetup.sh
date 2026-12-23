#!/usr/bin/env bash
# Makes the setup medium from build/system.img (docs/SETUP.md):
#
#   build/setup.iso   for a CD, and written as it is to a USB stick or a
#                     memory card: the BIOS starts both as a hard disk
#                     (SETUP_ISO= another name)
#
# In it is SETUP.IMG, a hard disk image like system.img's (one FAT16
# partition that starts FreeDOS) without the win98rw kernel, so SETUP.EXE
# (tools/setup) reaches every disk through the BIOS:
#
#   C:\SETUP\   SETUP.EXE, the boot sectors, SETUP.LST (the files to install
#               with size and CRC-32)
#   C:\FILES\   what is on system.img's C:, the driver pack too if it has
#               one (make setup DRIVERPACK=1)
#
# The files are those of system.img but for AUTOEXEC.BAT, which runs
# SETUP /F at the first start, and SETUP.EXE itself in C:\WINDOWS.
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$root/scripts/cpu.sh"
source "$root/scripts/disk.sh"
fd="$root/build/freedos"
iso=${SETUP_ISO:-$b/setup.iso}
for f in "$b/system.img" "$b/SETUP.EXE" "$b/MBR.BIN" "$b/SETUPMBR.BIN" "$fd"/FAT{16,32LBA,32CHS}.BIN; do
    [[ -f $f ]] || { echo "Missing $f" >&2; exit 1; }
done
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
disk="$tmp/disk"
mkdir -p "$disk/SETUP" "$disk/FILES"
mcopy -s -m -n -i "$b/system.img@@32256" '::/*' "$disk/FILES/"
sed -i 's/^PATH .*\r$/&\nIF EXIST C:\\WINDOWS\\SETUP.1ST C:\\WINDOWS\\SETUP \/F'"${SETUP_ARGS:+ ${SETUP_ARGS//\//\\/}}"'\r/' "$disk/FILES/AUTOEXEC.BAT"
grep -q 'SETUP /F' "$disk/FILES/AUTOEXEC.BAT" || { echo "AUTOEXEC.BAT has no PATH line" >&2; exit 1; }
cp "$b/SETUP.EXE" "$disk/FILES/WINDOWS/"
cp "$b/SETUP.EXE" "$b/MBR.BIN" "$fd"/FAT{16,32LBA,32CHS}.BIN "$disk/SETUP/"

# The list. The files of the root go last: until then the partition still
# starts what it started before.
python3 - "$disk/FILES" "$disk/SETUP/SETUP.LST" <<'PY'
import os, re, shutil, sys, zlib
top, out = sys.argv[1:]
short = re.compile(r"[A-Z0-9_$~!#%&'()@^`{}-]{1,8}(\.[A-Z0-9_$~!#%&'()@^`{}-]{1,3})?$")
dirs, longs, files, rootfiles = [], [], [], []
for path, sub, names in os.walk(top):
    sub.sort()
    rel = os.path.relpath(path, top).replace('/', '\\')
    rel = '' if rel == '.' else rel + '\\'
    for d in list(sub):
        tree = list(os.walk(os.path.join(path, d)))
        if short.match(d) or short.match(d.upper()) and any(t[2] for t in tree):
            dirs.append('D ' + rel + d.upper())
            continue
        # FreeDOS cannot make these (long or with small letters): the first
        # start does, and they are empty
        for p, _, inside in tree:
            if inside:
                sys.exit(f'files below the long name {rel}{d}: {inside}')
            longs.append('L ' + os.path.relpath(p, top).replace('/', '\\'))
        shutil.rmtree(os.path.join(path, d))
        sub.remove(d)
    for n in sorted(names):
        if not short.match(n.upper()):
            sys.exit(f'not a DOS name: {rel}{n}')
        data = open(os.path.join(path, n), 'rb').read()
        (files if rel else rootfiles).append(f'F {len(data)} {zlib.crc32(data):08X} {rel.upper()}{n.upper()}')
lines = dirs + longs + files + rootfiles
assert max(map(len, lines)) < 100
assert len(files) + len(rootfiles) <= 24000, 'more files than SETUP.EXE holds (MAXFILE)'
open(out, 'w', newline='').write(''.join(l + '\r\n' for l in lines))
print(f'setup.iso: {len(files) + len(rootfiles)} files to install')
PY

printf 'FILES=20\r\nBUFFERS=20\r\nLASTDRIVE=Z\r\nSHELL=C:\\COMMAND.COM C:\\ /E:512 /P=C:\\AUTOEXEC.BAT\r\n' > "$disk/FDCONFIG.SYS"
printf '@ECHO OFF\r\nPATH C:\\SETUP;C:\\\r\nSETUP%s\r\n' "${SETUP_ARGS:+ $SETUP_ARGS}" > "$disk/AUTOEXEC.BAT"
cat > "$tmp/README.TXT" <<'TXT'
win98rw setup disc

Start the computer from this disc. For a USB stick or a memory card write
the ISO file to it as it is ("DD image" in Rufus). SETUP.IMG is the hard
disk image the computer starts; there is nothing to run under Windows.
Instructions: https://github.com/Ultrarr/win98rw/blob/main/docs/SETUP.md
TXT
sed -i 's/$/\r/' "$tmp/README.TXT"
mkdisk_from "$tmp/SETUP.IMG" "$disk" W98RWSETUP 4
dd if="$b/SETUPMBR.BIN" of="$tmp/SETUP.IMG" bs=440 count=1 conv=notrunc status=none
python3 "$root/scripts/mkiso.py" --boot SETUP.IMG "$iso" W98RWSETUP "SETUP.IMG=$tmp/SETUP.IMG" "README.TXT=$tmp/README.TXT"
echo "setup.iso: $(( $(stat -c %s "$iso") >> 20 )) MiB"
