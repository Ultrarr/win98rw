#!/usr/bin/env bash
# SWAPGAP.EXE in QEMU on a disk with an old drive's seeks (docs/testing/win32.md,
# "Pauses while the swap file grows"): a copy of build/bench.img with ROOM=
# (512) MiB of free room, served by scripts/faultdisk.py, whose desktop starts
# SWAPGAP instead of the probe. Prints its lines and checks the disks. B= picks the
# build, EXE= another build's probe, ARGS=race its other half (a quicker drive then:
# it pages all the time), SEEK= (ms, default 12) and KIBPS= (default 1536) the drive, QCPU= and RAM= the machine (plain 486,
# 20 MiB), SET="NAME=VALUE ..." W98RW_ switches without the prefix,
# KEEP=file appends the whole log. FAT32=MIB: the swap file is on a second disk
# of that size with FAT32. SE=IMAGE runs it on a copy of a disk with
# Windows 98 SE (partition at sector 63).
set -uo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
b=${B:-$root/build}
source "$root/scripts/guest.sh"
source "$root/scripts/probe.sh"
[[ ${ARGS:-} == race ]] && : "${SEEK:=3}" "${KIBPS:=8192}"
probe_disk "${SE:-}"
[[ -n ${SE:-} ]] || probe_room "${ROOM:-512}"
put "${EXE:-$b/SWAPGAP.EXE}" ::/SWAPGAP.EXE
second=()
if [[ -n ${SE:-} ]]; then
    probe_in_win_ini 'C:\SWAPGAP.EXE'
else
    put "$b/WINMM.DLL" ::/
    if [[ -n ${FAT32:-} ]]; then
        python3 - "$tmp/d.img" "$FAT32" <<'PY' || exit 1
import struct, sys
n = int(sys.argv[2]) * 2048
with open(sys.argv[1], 'wb') as f:
    f.truncate(n * 512)
    f.seek(446)
    f.write(bytes([0, 1, 1, 0, 0x0C, 254, 255, 255]) + struct.pack('<II', 63, n - 63))
    f.seek(510)
    f.write(b'\x55\xaa')
PY
        mkfs.fat -F 32 -s 8 -h 63 --offset 63 "$tmp/d.img" $(( (FAT32 * 2048 - 63) / 2 )) > /dev/null || exit 1
        SET="SWAPFILE=D:\\pagefile.swap ${SET:-}"
        slow "$tmp/d.img" "$tmp/nbd2" "${SEEK:-12}" "${KIBPS:-1536}"
        second=(-drive "$(slow_drive "$tmp/nbd2"),if=ide,index=1,cache=writeback")
    fi
    probe_in_shell "SWAPGAP.EXE${ARGS:+ $ARGS}"
    probe_autoexec ''
fi
slow "$img" "$tmp/nbd" "${SEEK:-12}" "${KIBPS:-1536}"
timed "$machine_cpu" "$machine_ram" '' "$log" -drive "$(slow_drive "$tmp/nbd"),if=ide,index=0,cache=writeback" "${second[@]}"
until_line "${LIMIT:-240}" '^SWAPGAP (done|FAIL)|panic:'
[[ -n ${SE:-} ]] || sleep 5         # the last changes go out
stop
wait "${servers[@]}" 2>/dev/null; servers=()
printf 'SWAPGAPCFG cpu=%s ram=%s seek=%s kibps=%s fat32=%s set=%s\n' "$machine_cpu" "$machine_ram" "${SEEK:-12}" "${KIBPS:-1536}" "${FAT32:-}" "${SET:-}"
probe_lines SWAPGAP || exit 1
[[ -n ${SE:-} ]] && exit 0
for d in "$img" ${FAT32:+"$tmp/d.img"}; do
    dd if="$d" of="$tmp/part.img" bs=1M iflag=skip_bytes skip=32256 conv=sparse status=none
    fsck.fat -nv "$tmp/part.img" > "$tmp/fsck.log" || { echo "SWAPGAP fsck.fat FAIL"; tail -n +20 "$tmp/fsck.log"; exit 1; }
done
echo "SWAPGAP disks ok"
