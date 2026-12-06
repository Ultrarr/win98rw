# Bootable hard disk images, sourced by scripts/mksystem.sh and
# scripts/mkimages.sh (and the scripts that make disks of their own).
#
#   sector 0      MBR.BIN (loader/mbr.asm), one active FAT16 partition
#   sector 63...  FAT16 with FreeDOS's FAT16 boot sector, KERNEL.SYS and
#                 COMMAND.COM in the root
#
# Whole cylinders of 16 heads x 63 sectors. A BIOS may give the disk
# another geometry: the MBR reads the partition by its LBA start and puts
# the BIOS's geometry in the boot sector's BPB, and FreeDOS goes by the
# LBA fields too, so only the CHS fields of the table would be off.
#
# mkdisk IMG MIB LABEL     an empty bootable disk of MIB MiB (at least 8)
# disk_mib DIR [EXTRA]     the MiB a disk needs for the files in DIR plus
#                          EXTRA MiB (default 16) of free room
# mkdisk_from IMG DIR LABEL [EXTRA]
#                          a disk sized by disk_mib with DIR's tree in C:\
#                          (FDCONFIG.SYS and AUTOEXEC.BAT come from DIR too)
# Needs $b (scripts/cpu.sh): $b/MBR.BIN, and build/freedos.

disk_fd=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)/build/freedos

mkdisk() {
    local img=$1 mb=$2 label=$3 heads=16 spt=63
    local cyls=$(( (mb << 11) / (heads * spt) ))
    local total=$(( cyls * heads * spt ))
    for f in "$b/MBR.BIN" "$disk_fd/FAT16.BIN" "$disk_fd/KERNEL.SYS" "$disk_fd/COMMAND.COM"; do
        [[ -f $f ]] || { echo "Missing $f" >&2; return 1; }
    done
    rm -f "$img"
    truncate -s $(( total * 512 )) "$img"
    # type 04h below 32 MiB, 06h above (FAT16, CHS), active
    python3 - "$img" "$b/MBR.BIN" $total $heads $spt <<'PY'
import struct, sys
img, mbr, total, heads, spt = sys.argv[1], sys.argv[2], *map(int, sys.argv[3:])
def chs(lba):
    c, r = divmod(lba, heads * spt)
    h, s = divmod(r, spt)
    c = min(c, 1023)
    return bytes([h, ((c >> 2) & 0xC0) | (s + 1), c & 0xFF])
code = open(mbr, 'rb').read()
assert len(code) == 512 and code[510:] == b'\x55\xaa'
start, count = spt, total - spt
kind = 0x04 if count < 65536 else 0x06
entry = bytes([0x80]) + chs(start) + bytes([kind]) + chs(start + count - 1) + struct.pack('<II', start, count)
with open(img, 'r+b') as f:
    f.write(code[:446] + entry + bytes(48) + b'\x55\xaa')
PY
    # mkfs.fat's size is in KiB
    mkfs.fat -F 16 -n "$label" -g $heads/$spt -h $spt --offset $spt "$img" $(( (total - spt) / 2 )) >/dev/null
    # FreeDOS's boot sector with the BPB mkfs.fat wrote (bytes 3 to 3Dh), as
    # FreeDOS's SYS does it
    python3 - "$img" "$disk_fd/FAT16.BIN" $spt <<'PY'
import sys
img, bs, spt = sys.argv[1], sys.argv[2], int(sys.argv[3])
code = open(bs, 'rb').read()
assert len(code) == 512 and code[510:] == b'\x55\xaa'
with open(img, 'r+b') as f:
    f.seek(spt * 512)
    old = f.read(512)
    assert old[0x36:0x3E] == b'FAT16   ', old[0x36:0x3E]
    f.seek(spt * 512)
    f.write(code[:3] + old[3:0x3E] + code[0x3E:])
PY
    # FreeDOS first (KERNEL.SYS is looked up by name, but first is tidy)
    mcopy -i "$img@@$(( spt * 512 ))" "$disk_fd/KERNEL.SYS" "$disk_fd/COMMAND.COM" ::/
}

disk_mib() {
    local kib
    kib=$(du -sk --apparent-size "$1" | cut -f1)
    # FAT16 clusters round each file up: an eighth more, and the extra room
    local mb=$(( (kib + kib / 8) / 1024 + ${2:-16} ))
    (( mb < 8 )) && mb=8
    echo $mb
}

mkdisk_from() {
    local img=$1 dir=$2 label=$3
    mkdisk "$img" "$(disk_mib "$dir" "${4:-16}")" "$label"
    mcopy -s -o -i "$img@@32256" "$dir"/* ::/
}
