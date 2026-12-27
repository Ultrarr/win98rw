#!/usr/bin/env bash
# CDSHARE.EXE in QEMU: a hard disk and a CD-ROM drive on one IDE channel
# work at once, then fsck.fat and a look at every file from outside
# (docs/testing/win32.md, "A disk and a CD-ROM drive on one channel").
# usage: cdshare.sh [PART...], default "slave master dma silent dos":
#   slave   the system disk with the CD-ROM drive as its slave
#   master  the CD-ROM drive with a second disk as its slave, which gets the files
#   dma     as slave, the disk by bus master DMA
#   silent  as slave, and one read of the CD takes 20 s: the drive is reset
#           and the disk goes on
#   dos     as slave, with a DOS CD-ROM driver loaded before W98RW (tests/cdport.asm):
#           the channel stays with the BIOS, DOS copies a file
#   apart   the CD-ROM drive on a channel of its own, to compare
# The CD is as slow as a real one: SEEK= (ms, 60) and KIBPS= (2400). B= picks the
# build, QCPU= and RAM= the machine (plain 486, 20 MiB), SECS= the time (12),
# SYS= another W98RW.SYS, SET="NAME=VALUE ..." W98RW_ switches without the
# prefix, KEEP=directory keeps the logs. SE=IMAGE: the same on a copy of a disk with
# Windows 98 SE (partition at sector 63; slave, master and apart), without fsck.fat, since it is not shut down.
set -uo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
b=${B:-$root/build}
source "$root/scripts/guest.sh"
source "$root/scripts/probe.sh"
source "$root/scripts/disk.sh"
python3 "$root/scripts/cdshare.py" make "$tmp/data" || exit 1
python3 "$root/scripts/mkiso.py" "$tmp/cd.iso" SHARE "DATA.BIN=$tmp/data" || exit 1
bad=0
parts=("$@")
(( $# )) || parts=(slave master dma silent dos)
for part in "${parts[@]}"; do
    drive=C
    [[ $part != master ]] || drive=D
    if [[ -n ${SE:-} ]]; then
        cp --sparse=always "$SE" "$img" && put "$b/CDSHARE.EXE" ::/ || exit 1
        printf '%s %s' "${SECS:-12}" "$drive" > "$tmp/CDSHARE.ARG" && put "$tmp/CDSHARE.ARG" ::/
        probe_in_win_ini 'C:\CDSHARE.EXE'
    else
        cp --sparse=always "$b/usb.img" "$img" || exit 1
        mkdir "$tmp/c" && mcopy -s -n -i "$m" '::/*' "$tmp/c/" && cp "$b/CDSHARE.EXE" "$b/CDPORT.COM" "$tmp/c/" || exit 1
        [[ -z ${SYS:-} ]] || cp "$SYS" "$tmp/c/W98RW.SYS"
        {
            printf '%s\r\n' '@ECHO OFF' 'SET W98RW_LOGFILE=OFF'
            [[ $part != dma ]] || printf 'SET W98RW_IDEDMA=ON\r\n'
            for s in ${SET:-}; do printf 'SET W98RW_%s\r\n' "$s"; done
            case $part in
            dos) printf '%s\r\n' CDPORT 'W98RW /T' 'COPY C:\KERNEL32.DLL C:\COPY.DLL' ;;
            slave | dma) printf '%s\r\n' 'W98RW /T' 'CDPORT /P' "W32RUN CDSHARE ${SECS:-12} $drive" ;;
            *) printf '%s\r\n' 'W98RW /T' "W32RUN CDSHARE ${SECS:-12} $drive" ;;
            esac
            printf 'DONE\r\n'
        } > "$tmp/c/AUTOEXEC.BAT"
        mkdisk_from "$img" "$tmp/c" SHARE 24 > /dev/null || exit 1
        rm -rf "$tmp/c"
    fi
    files=$img
    hd=(-drive "$ide,file=$img,index=0")
    if [[ $part == master ]]; then
        files=$tmp/d.img
        mkdisk "$files" 24 SHARE2 || exit 1
        hd+=(-drive "$ide,file=$files,index=3")
    fi
    slow "$tmp/cd.iso" "$tmp/nbd" "${SEEK:-60}" "${KIBPS:-2400}" $([[ $part != silent ]] || echo 20)
    at=1
    [[ $part != master && $part != apart ]] || at=2
    ok=1 rc=0
    cd=(-drive "$(slow_drive "$tmp/nbd"),if=ide,index=$at,media=cdrom,readonly=on")
    if [[ -n ${SE:-} ]]; then
        timed "$machine_cpu" "$machine_ram" '' "$log" "${hd[@]}" "${cd[@]}"
        until_line "${LIMIT:-300}" '^CDSHARE: (PASS|FAIL)' && sleep 10     # what it has not written yet
        stop
        rc=1
    else
        boot "${LIMIT:-150}" "$machine_cpu" "$machine_ram" "$log" "${hd[@]}" "${cd[@]}" || rc=$?
    fi
    wait "${servers[@]}" 2>/dev/null; servers=()
    [[ $rc == 1 ]] || miss "qemu exit $rc"
    never 'panic' 'watchdog' '^ata: .* error'
    if [[ $part == dos ]]; then has 'its disks stay with the BIOS'
    elif [[ -n ${SE:-} ]]; then has '^CDSHARE: PASS'; else
        has '^CDSHARE: PASS' 'is CD-ROM drive 0'
        never 'with the BIOS'
    fi
    # the server gives the read that is sent again no answer either, until its 20 s are over
    if [[ $part == silent ]]; then times 1+ 'does not answer'; never 'longest [0-9][0-9][0-9][0-9]'; else never 'does not answer'; fi
    [[ -n ${SE:-} || ( $part != slave && $part != dma ) ]] || has '^CDPORT: PASS'
    [[ $part != dma ]] || has 'ata0: .* DMA'
    dd if="$files" of="$tmp/part.img" bs=512 skip=63 conv=sparse status=none
    [[ -n ${SE:-} ]] || fsck.fat -nv "$tmp/part.img" > "$tmp/fsck.log" || { miss 'fsck.fat'; tail -n +20 "$tmp/fsck.log"; }
    if [[ $part == dos ]]; then
        mcopy -o -i "$tmp/part.img" ::/COPY.DLL "$tmp/" && cmp "$tmp/COPY.DLL" "$b/KERNEL32.DLL" || miss "DOS's copy"
        result cdshare-dos $ok || bad=1
        grep -aE '^(ata|kfs|panic)' "$log" | tr -d '\r' | indent
        continue
    fi
    rm -rf "$tmp/files" && mkdir "$tmp/files" && mcopy -s -i "$tmp/part.img" ::/CDSHARE "$tmp/files/" || miss 'no files'
    python3 "$root/scripts/cdshare.py" check "$log" "$tmp/files/CDSHARE" "$tmp/data" ||
        miss 'the files on the disk are not what was written'
    result "cdshare-$part" $ok || bad=1
    grep -aE '^(CDSHARE( pauses|: )|CDPORT|ata|kfs: a BIOS)|panic|watchdog' "$log" | tr -d '\r' | indent
    [[ -z ${KEEP:-} ]] || { mkdir -p "$KEEP" && cp "$log" "$KEEP/cdshare-$part.log"; }
done
exit $bad
