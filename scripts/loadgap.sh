#!/usr/bin/env bash
# LOADGAP.EXE in QEMU on a disk with an old drive's seeks (docs/testing/win32.md,
# "Pauses while DLLs load"): a copy of build/bench.img, served by
# scripts/faultdisk.py, whose desktop starts LOADGAP instead of the probe.
# Prints its lines. B= picks the build, SEEK= (ms, default 12) and
# KIBPS= (default 1536) the drive, QCPU= and RAM= the machine (plain 486, 20 MiB),
# SET="NAME=VALUE ..." W98RW_ switches without the prefix. READS=1 times what
# the system reads and writes for itself instead (LOADGAP reads). STARTS=1: a
# program found along PATH, first texts, and first loads from a CD whose drive takes
# CDSEEK= (120) ms and gives CDKIBPS= (1200) (LOADGAP starts).
# CDAT=1 puts the CD-ROM drive (without STARTS an empty one) on the disk's channel.
# SE=IMAGE runs them on a copy of a disk with Windows 98 SE (partition at sector 63).
set -uo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
b=${B:-$root/build}
source "$root/scripts/guest.sh"
source "$root/scripts/probe.sh"
files=${LOADGAP_FILES:-$b}         # where the probe and its DLLs are
probe_disk "${SE:-}"
mode=${READS:+ reads}${STARTS:+ starts}
put "$files"/{LOADGAP.EXE,LGONE.DLL,LGTWO.DLL,LGTHREE.DLL,LGFOUR.DLL,LGEXE.EXE} ::/
[[ -n ${SE:-} ]] || put "$b"/{WINMM,DSOUND,COMDLG32,COMCTL32,SHELL32}.DLL ::/
# the files LOADGAP deletes after it ended their loads
put "$files/LGTWO.DLL" ::/LGKILL.DLL
put "$b/CONTROL.EXE" ::/LGKILL.EXE
if [[ -n ${READS:-} ]]; then
    source "$root/scripts/disk.sh"
    mkdir "$tmp/c" && mcopy -s -n -i "$m" '::/*' "$tmp/c/" && python3 "$root/scripts/loadgap-files.py" "$tmp/c/LGREADS" "$b/CONTROL.EXE" &&
        cp "$b"/{OLE32,DDRAW,VERSION}.DLL "$tmp/c/" && mkdisk_from "$img" "$tmp/c" BENCH 48 || exit 1
fi
cd=()
if [[ -n ${STARTS:-} ]]; then
    # PATH: folders without the program first
    head -c 300000 /dev/urandom > "$tmp/pad"
    mmd -i "$m" ::/LGP1 ::/LGP2 ::/LGP3 || exit 1
    for i in 1 2; do put "$tmp/pad" ::/LGP$i/PAD.BIN; done
    put "$files/LGEXE.EXE" ::/LGP3/LGPATH.EXE
    put "$files/LGFOUR.DLL" ::/LGP3/
    printf 'LGCD' > "$tmp/id"
    python3 "$root/scripts/mkiso.py" "$tmp/cd.iso" LOADGAP "LGCD.ID=$tmp/id" "PAD1.BIN=$tmp/pad" \
        "DLLS/LGONE.DLL=$files/LGONE.DLL" "PAD2.BIN=$tmp/pad" "DLLS/LGTWO.DLL=$files/LGTWO.DLL" "PAD3.BIN=$tmp/pad" \
        "PROGRAM/LGEXE.EXE=$files/LGEXE.EXE" "PAD4.BIN=$tmp/pad" "PROGRAM/LGFOUR.DLL=$files/LGFOUR.DLL" || exit 1
    slow "$tmp/cd.iso" "$tmp/cdnbd" "${CDSEEK:-120}" "${CDKIBPS:-1200}"
    cd=(-drive "$(slow_drive "$tmp/cdnbd"),if=ide,index=${CDAT:-2},media=cdrom,readonly=on")
elif [[ -n ${CDAT:-} ]]; then
    cd=(-drive "if=ide,index=$CDAT,media=cdrom")
fi
path='C:\LGP1;C:\LGP2;C:\LGP3'
if [[ -n ${SE:-} ]]; then
    probe_in_win_ini 'C:\LOADGAP.EXE'
    if [[ -n $mode ]]; then printf '%s' "${mode# }" > "$tmp/arg"; put "$tmp/arg" ::/LOADGAP.ARG; fi
    { mtype -i "$m" ::/AUTOEXEC.BAT; [[ -n ${STARTS:-} ]] && printf '%s\r\n' "SET PATH=%PATH%;$path"; } > "$tmp/AUTOEXEC.BAT" 2>/dev/null
    put "$tmp/AUTOEXEC.BAT" ::/
else
    probe_in_shell "LOADGAP.EXE$mode"
    probe_autoexec '' ${STARTS:+"SET PATH=C:\\;$path"}
fi
slow "$img" "$tmp/nbd" "${SEEK:-12}" "${KIBPS:-1536}"
timed "$machine_cpu" "$machine_ram" '' "$log" -drive "$(slow_drive "$tmp/nbd"),if=ide,index=0" "${cd[@]}"
until_line "${LIMIT:-120}" '^LOADGAP (done|FAIL)|panic:'
stop
printf 'LOADGAPCFG cpu=%s ram=%s seek=%s kibps=%s set=%s\n' "$machine_cpu" "$machine_ram" "${SEEK:-12}" "${KIBPS:-1536}" "${SET:-}"
probe_lines LOADGAP '^kio|^fmap'
