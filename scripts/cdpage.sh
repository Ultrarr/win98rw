#!/usr/bin/env bash
# CDPAGE.EXE in QEMU: a program of 8 MiB started from a CD (docs/testing/win32.md,
# "Programs on a CD"). usage: cdpage.sh [TESTS], default RTEWBS (R first: its
# bad sector goes when the disc is loaded again, after each test).
# Boots a copy of build/bench.img whose desktop starts CDPAGE, or with
# SE=IMAGE a copy of a disk with Windows 98 SE (its partition at sector 63).
# The CD is made here. SEEK= (ms) and KIBPS= make it as slow as a real drive
# (scripts/faultdisk.py; for T alone, the disc cannot be changed then).
# CDAT=1 puts the drive on the disk's channel. B= picks the build, QCPU= and RAM= the machine (plain 486, 20 MiB),
# SET="NAME=VALUE ..." W98RW_ switches without the prefix, KEEP=DIR keeps
# the logs and the pictures of Windows 98's questions.
set -uo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
b=${B:-$root/build}
exe=${CDPAGE:-$b/CDPAGE.EXE}
tests=${1:-RTEWBS}
source "$root/scripts/guest.sh"
source "$root/scripts/probe.sh"
mkdir "$tmp/discs"
printf 'disc B\r\n' > "$tmp/id"
python3 "$root/scripts/mkiso.py" "$tmp/discs/a.iso" DISC_A "CDPAGE.EXE=$exe" || exit 1
python3 "$root/scripts/mkiso.py" "$tmp/discs/b.iso" DISC_B "ID.TXT=$tmp/id" "CDPAGX.EXE=$exe" || exit 1
printf '%s' "$tests" > "$tmp/CDPAGE.ARG"
probe_disk "${SE:-}"
put "$exe" ::/CDPAGE.EXE
put "$tmp/CDPAGE.ARG" ::/
if [[ -n ${SE:-} ]]; then
    probe_in_win_ini 'C:\CDPAGE.EXE'
else
    probe_in_shell CDPAGE.EXE
    probe_autoexec ''
fi
cd="file=$tmp/discs/a.iso,format=raw"
if [[ -n ${SEEK:-}${KIBPS:-} ]]; then
    slow "$tmp/discs/a.iso" "$tmp/nbd" "${SEEK:-120}" "${KIBPS:-1200}"
    cd=$(slow_drive "$tmp/nbd")
elif [[ $tests == *R* ]]; then
    # the 512-byte sector 9000 of the file does not read: page 1123
    lba=$(( $(python3 -c 'import sys; d = open(sys.argv[1], "rb").read(); print(d.index(b"MZ") // 512)' "$tmp/discs/a.iso") + 9000 ))
    printf '[inject-error]\nevent = "read_aio"\nsector = "%s"\nonce = "off"\n' "$lba" > "$tmp/blkdebug"
    cd="driver=raw,file.driver=blkdebug,file.config=$tmp/blkdebug,file.image.filename=$tmp/discs/a.iso"
fi
timed "$machine_cpu" "$machine_ram" '' "$log" -monitor "unix:$tmp/mon,server,nowait" \
    -drive "$disk,index=0" -drive "$cd,if=ide,index=${CDAT:-2},media=cdrom,readonly=on"
until [[ -S $tmp/mon ]]; do sleep 0.1; done
python3 "$root/tools/cdswap/cddrive.py" "$log" "$tmp/discs" "$tmp/mon" --qemu "ide$(( ${CDAT:-2} / 2 ))-cd$(( ${CDAT:-2} % 2 ))" \
    --limit "${LIMIT:-600}" --stall "${STALL:-12}" > "$tmp/drive.log"
code=$?
printf 'CDPAGECFG %s cpu=%s ram=%s seek=%s kibps=%s set=%s\n' "${SE:+se}" "$machine_cpu" "$machine_ram" "${SEEK:-}" "${KIBPS:-}" "${SET:-}"
tr -d '\r' < "$log" | sed -n '/^CDPAGE /,$p'
if [[ -n ${KEEP:-} ]]; then
    mkdir -p "$KEEP"
    cp "$log" "$tmp"/drive.log "$KEEP"
    cp "$tmp"/mon.*.ppm "$KEEP" 2>/dev/null
fi
exit $code
