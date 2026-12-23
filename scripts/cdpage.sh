#!/usr/bin/env bash
# CDPAGE.EXE in QEMU: a program of 8 MiB started from a CD (docs/testing/win32.md,
# "Programs on a CD"). usage: cdpage.sh [TESTS], default RTEWBS (R first: its
# bad sector goes when the disc is loaded again, after each test).
# Boots a copy of build/bench.img whose desktop starts CDPAGE, or with
# SE=IMAGE a copy of a disk with Windows 98 SE (its partition at sector 63).
# The CD is made here. SEEK= (ms) and KIBPS= make it as slow as a real drive
# (scripts/faultdisk.py; for T alone, the disc cannot be changed then).
# B= picks the build, QCPU= and RAM= the machine (plain 486, 20 MiB),
# SET="NAME=VALUE ..." W98RW_ switches without the prefix, KEEP=DIR keeps
# the logs and the pictures of Windows 98's questions.
set -uo pipefail
qemu=${QEMU:-qemu-system-i386}
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
b=${B:-$root/build}
exe=${CDPAGE:-$b/CDPAGE.EXE}
tests=${1:-RTEWBS}
export MTOOLS_SKIP_CHECK=1
tmp=$(mktemp -d)
server= pid=
trap '[[ -n $pid ]] && kill "$pid" 2>/dev/null; [[ -n $server ]] && kill "$server" 2>/dev/null; wait 2>/dev/null; rm -rf "$tmp"' EXIT
img="$tmp/c.img" m="$tmp/c.img@@32256" log="$tmp/debug.log"
mkdir "$tmp/discs"
printf 'disc B\r\n' > "$tmp/id"
python3 "$root/scripts/mkiso.py" "$tmp/discs/a.iso" DISC_A "CDPAGE.EXE=$exe" || exit 1
python3 "$root/scripts/mkiso.py" "$tmp/discs/b.iso" DISC_B "ID.TXT=$tmp/id" "CDPAGX.EXE=$exe" || exit 1
printf '%s' "$tests" > "$tmp/CDPAGE.ARG"
if [[ -n ${SE:-} ]]; then
    cp --sparse=always "$SE" "$img" || exit 1
    mtype -i "$m" ::/WINDOWS/WIN.INI | tr -d '\r' | sed '/^run=/d; s#^\[windows\]#[windows]\nrun=C:\\CDPAGE.EXE#' |
        sed 's/$/\r/' > "$tmp/WIN.INI"
    mcopy -o -i "$m" "$tmp/WIN.INI" ::/WINDOWS/WIN.INI || exit 1
else
    cp "$b/bench.img" "$img" || exit 1
    mtype -i "$m" ::/SHELL.INI | sed 's/^Probe=W32PROBE.EXE.*/Probe=CDPAGE.EXE\r/' > "$tmp/SHELL.INI"
    grep -qF 'Probe=CDPAGE.EXE' "$tmp/SHELL.INI" || exit 1
    {
        printf '@ECHO OFF\r\n'
        for s in ${SET:-}; do printf 'SET W98RW_%s\r\n' "$s"; done
        printf 'W98RW\r\nW32RUN SHELL\r\n'
    } > "$tmp/AUTOEXEC.BAT"
    mcopy -o -i "$m" "$tmp/SHELL.INI" "$tmp/AUTOEXEC.BAT" ::/ || exit 1
fi
mcopy -o -i "$m" "$exe" ::/CDPAGE.EXE && mcopy -o -i "$m" "$tmp/CDPAGE.ARG" ::/ || exit 1
cd="file=$tmp/discs/a.iso,format=raw"
if [[ -n ${SEEK:-}${KIBPS:-} ]]; then
    python3 "$root/scripts/faultdisk.py" "$tmp/discs/a.iso" "$tmp/nbd" "${SEEK:-120}" "${KIBPS:-1200}" &
    server=$!
    until [[ -S $tmp/nbd ]]; do sleep 0.1; kill -0 "$server" || exit 1; done
    cd="driver=raw,file.driver=nbd,file.server.type=unix,file.server.path=$tmp/nbd"
elif [[ $tests == *R* ]]; then
    # the 512-byte sector 9000 of the file does not read: page 1123
    lba=$(( $(python3 -c 'import sys; d = open(sys.argv[1], "rb").read(); print(d.index(b"MZ") // 512)' "$tmp/discs/a.iso") + 9000 ))
    printf '[inject-error]\nevent = "read_aio"\nsector = "%s"\nonce = "off"\n' "$lba" > "$tmp/blkdebug"
    cd="driver=raw,file.driver=blkdebug,file.config=$tmp/blkdebug,file.image.filename=$tmp/discs/a.iso"
fi
"$qemu" -cpu "${QCPU:-486}" -m "${RAM:-20}" -rtc base=2026-01-15T12:00:00 -vga cirrus -display none \
    -no-reboot -nic none -serial none -debugcon "file:$log" -global isa-debugcon.iobase=0xe9 \
    -monitor "unix:$tmp/mon,server,nowait" -drive "file=$img,format=raw,if=ide,index=0" \
    -drive "$cd,if=ide,index=2,media=cdrom,readonly=on" -boot c &
pid=$!
until [[ -S $tmp/mon ]]; do sleep 0.1; done
python3 "$root/tools/cdswap/cddrive.py" "$log" "$tmp/discs" "$tmp/mon" --qemu ide1-cd0 \
    --limit "${LIMIT:-600}" --stall "${STALL:-12}" > "$tmp/drive.log"
code=$?
printf 'CDPAGECFG %s cpu=%s ram=%s seek=%s kibps=%s set=%s\n' "${SE:+se}" "${QCPU:-486}" "${RAM:-20}" "${SEEK:-}" "${KIBPS:-}" "${SET:-}"
tr -d '\r' < "$log" | sed -n '/^CDPAGE /,$p'
if [[ -n ${KEEP:-} ]]; then
    mkdir -p "$KEEP"
    cp "$log" "$tmp"/drive.log "$KEEP"
    cp "$tmp"/mon.*.ppm "$KEEP" 2>/dev/null
fi
exit $code
