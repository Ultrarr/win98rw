#!/usr/bin/env bash
# FAULTCHK.EXE and FAULTDOS.COM on a disk that fails when asked to (scripts/faultdisk.py),
# then a restart on the same disk without faults, and fsck.fat
# (docs/testing/win32.md, "Disk faults"). Six parts: the second disk
# served by the kernel's FAT driver, through IFSMgr and the FAT FSD, and
# the kernel's again, as slow as an old drive, with other threads running
# during the flushes; a drive that is silent for 20 s; and a USB disk with the
# kernel's FAT driver, then a removable one through IFSMgr.
# B= picks the build, whose usb.img and probes are used; PARTS="kfs
# fsd busy silent usb usbfsd" the parts; RAM= the MiB (20); KEEP=directory keeps the logs.
set -uo pipefail
qemu=${QEMU:-qemu-system-i386}
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
b=${B:-$root/build}
chk=${FAULTCHK:-$b}              # where FAULTCHK.EXE and FAULTDOS.COM are
source "$root/scripts/disk.sh"
tmp=$(mktemp -d)
server=
trap '[[ -n $server ]] && kill "$server" 2>/dev/null; rm -rf "$tmp"' EXIT
export MTOOLS_SKIP_CHECK=1
bad=0
for part in ${PARTS:-kfs fsd busy silent usb usbfsd}; do
    c="$tmp/c.img" d="$tmp/d.img"
    cp "$b/usb.img" "$c" || exit 1
    rm -f "$d"
    mkdisk "$d" 32 FAULTS
    mcopy -o -i "$c@@32256" "$chk/FAULTCHK.EXE" "$chk/FAULTDOS.COM" ::/ || exit 1
    for mode in run verify; do
        {
            printf '%s\r\n' '@ECHO OFF' 'SET W98RW_LOGFILE=OFF'
            [[ $part == *fsd ]] && printf 'SET W98RW_FATFSD=D\r\n'
            printf '%s\r\n' 'W98RW /T' "W32RUN FAULTCHK D:$([[ $part == busy || $part == silent ]] && echo " $part")$([[ $mode == verify ]] && echo ' verify')"
            # a volume of IFSMgr's has no lock: the DOS part is for the kernel's
            [[ $part == kfs && $mode == run ]] && printf 'FAULTDOS\r\n'
            printf 'DONE\r\n'
        } > "$tmp/AUTOEXEC.BAT"
        mcopy -o -i "$c@@32256" "$tmp/AUTOEXEC.BAT" ::/ || exit 1
        log="$tmp/$part-$mode.log"
        disk="file=$d,format=raw"
        if [[ $mode == run ]]; then
            rm -f "$tmp/nbd"
            python3 "$root/scripts/faultdisk.py" "$d" "$tmp/nbd" $([[ $part == busy ]] && echo "5 4096") > "$tmp/$part-faults.log" &
            server=$!
            until [[ -S $tmp/nbd ]]; do sleep 0.1; kill -0 "$server" || exit 1; done
            disk="driver=raw,file.driver=nbd,file.server.type=unix,file.server.path=$tmp/nbd"
        fi
        drive=(-drive "$disk,if=ide,index=1,cache=writeback,werror=report,rerror=report")
        [[ $part == usb* ]] && drive=(-device piix3-usb-uhci,id=hc
            -drive "$disk,if=none,id=stick,cache=writeback,werror=report,rerror=report"
            -device "usb-storage,bus=hc.0,drive=stick,removable=$([[ $part == usbfsd ]] && echo on || echo off)")
        rc=0
        timeout 90 "$qemu" -cpu "${PROFILE:-486}" -m "${RAM:-20}" -display none -no-reboot -nic none -serial none -monitor none \
            -debugcon "file:$log" -device isa-debug-exit,iobase=0xf4,iosize=0x01 \
            -drive "file=$c,format=raw,if=ide,index=0,snapshot=on" \
            "${drive[@]}" -boot c || rc=$?
        wait_server=$server
        server=
        [[ -n $wait_server ]] && wait "$wait_server"
        sed "s/^/$part: /" "$log" | tr -d '\r' | grep -aE 'FAULTCHK|FAULTDOS|panic|watchdog'
        [[ $rc == 1 ]] && grep -aq "FAULTCHK $mode PASS" "$log" &&
            { [[ $part$mode != kfsrun ]] || grep -aq 'FAULTDOS PASS' "$log"; } || { echo "$part $mode: FAIL (QEMU $rc)"; bad=1; }
    done
    dd if="$d" of="$tmp/part.img" bs=512 skip=63 status=none
    fsck.fat -nv "$tmp/part.img" > "$tmp/$part-fsck.log" || { echo "$part: fsck.fat FAIL"; tail -n +20 "$tmp/$part-fsck.log"; bad=1; }
    if [[ -n ${KEEP:-} ]]; then mkdir -p "$KEEP" && cp "$tmp"/*.log "$KEEP"; fi
done
(( bad )) && echo "diskfault: FAIL" || echo "diskfault: PASS"
exit $bad
