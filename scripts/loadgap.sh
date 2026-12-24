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
# SE=IMAGE runs them on a copy of a disk with Windows 98 SE (partition at sector 63).
set -uo pipefail
qemu=${QEMU:-qemu-system-i386}
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
b=${B:-$root/build}
files=${LOADGAP_FILES:-$b}         # where the probe and its DLLs are
export MTOOLS_SKIP_CHECK=1
tmp=$(mktemp -d)
server= cdserver= pid=
trap '[[ -n $pid ]] && kill "$pid" 2>/dev/null; kill $server $cdserver 2>/dev/null; rm -rf "$tmp"' EXIT
img="$tmp/c.img" m="$tmp/c.img@@32256" log="$tmp/debug.log"
cp --sparse=always "${SE:-$b/bench.img}" "$img" || exit 1
mode=${READS:+ reads}${STARTS:+ starts}
mcopy -o -i "$m" "$files"/{LOADGAP.EXE,LGONE.DLL,LGTWO.DLL,LGTHREE.DLL,LGFOUR.DLL,LGEXE.EXE} \
    ::/ || exit 1
[[ -n ${SE:-} ]] || mcopy -o -i "$m" "$b"/{WINMM,DSOUND,COMDLG32,COMCTL32,SHELL32}.DLL ::/ || exit 1
# the files LOADGAP deletes after it ended their loads
mcopy -o -i "$m" "$files/LGTWO.DLL" ::/LGKILL.DLL && mcopy -o -i "$m" "$b/CONTROL.EXE" ::/LGKILL.EXE || exit 1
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
    for i in 1 2; do mcopy -o -i "$m" "$tmp/pad" ::/LGP$i/PAD.BIN || exit 1; done
    mcopy -o -i "$m" "$files/LGEXE.EXE" ::/LGP3/LGPATH.EXE && mcopy -o -i "$m" "$files/LGFOUR.DLL" ::/LGP3/ || exit 1
    printf 'LGCD' > "$tmp/id"
    python3 "$root/scripts/mkiso.py" "$tmp/cd.iso" LOADGAP "LGCD.ID=$tmp/id" "PAD1.BIN=$tmp/pad" \
        "DLLS/LGONE.DLL=$files/LGONE.DLL" "PAD2.BIN=$tmp/pad" "DLLS/LGTWO.DLL=$files/LGTWO.DLL" "PAD3.BIN=$tmp/pad" \
        "PROGRAM/LGEXE.EXE=$files/LGEXE.EXE" "PAD4.BIN=$tmp/pad" "PROGRAM/LGFOUR.DLL=$files/LGFOUR.DLL" || exit 1
    python3 "$root/scripts/faultdisk.py" "$tmp/cd.iso" "$tmp/cdnbd" "${CDSEEK:-120}" "${CDKIBPS:-1200}" &
    cdserver=$!
    until [[ -S $tmp/cdnbd ]]; do sleep 0.1; kill -0 "$cdserver" || exit 1; done
    cd=(-drive "driver=raw,file.driver=nbd,file.server.type=unix,file.server.path=$tmp/cdnbd,if=ide,index=2,media=cdrom,readonly=on")
fi
path='SET PATH=C:\;C:\LGP1;C:\LGP2;C:\LGP3\r\n'
if [[ -n ${SE:-} ]]; then
    mtype -i "$m" ::/WINDOWS/WIN.INI | tr -d '\r' | sed "/^run=/d; s#^\[windows\]#[windows]\nrun=C:\\\\LOADGAP.EXE#" |
        sed 's/$/\r/' > "$tmp/WIN.INI"
    mcopy -o -i "$m" "$tmp/WIN.INI" ::/WINDOWS/WIN.INI || exit 1
    if [[ -n $mode ]]; then printf '%s' "${mode# }" > "$tmp/arg"; mcopy -o -i "$m" "$tmp/arg" ::/LOADGAP.ARG || exit 1; fi
    { mtype -i "$m" ::/AUTOEXEC.BAT; [[ -n ${STARTS:-} ]] && printf "${path/C:\\;/%%PATH%%;}"; } > "$tmp/AUTOEXEC.BAT" 2>/dev/null
else
    mtype -i "$m" ::/SHELL.INI | sed "s/^Probe=W32PROBE.EXE.*/Probe=LOADGAP.EXE$mode\r/" > "$tmp/SHELL.INI"
    grep -qF 'Probe=LOADGAP.EXE' "$tmp/SHELL.INI" || exit 1
    mcopy -o -i "$m" "$tmp/SHELL.INI" ::/ || exit 1
    {
        printf '@ECHO OFF\r\n'
        [[ -n ${STARTS:-} ]] && printf "$path"
        for s in ${SET:-}; do printf 'SET W98RW_%s\r\n' "$s"; done
        printf 'W98RW\r\nW32RUN SHELL\r\n'
    } > "$tmp/AUTOEXEC.BAT"
fi
mcopy -o -i "$m" "$tmp/AUTOEXEC.BAT" ::/ || exit 1
python3 "$root/scripts/faultdisk.py" "$img" "$tmp/nbd" "${SEEK:-12}" "${KIBPS:-1536}" &
server=$!
until [[ -S $tmp/nbd ]]; do sleep 0.1; kill -0 "$server" || exit 1; done
"$qemu" -cpu "${QCPU:-486}" -m "${RAM:-20}" -rtc base=2026-01-15T12:00:00 -vga cirrus -display none \
    -no-reboot -nic none -monitor none -serial none -debugcon "file:$log" \
    -drive "driver=raw,file.driver=nbd,file.server.type=unix,file.server.path=$tmp/nbd,if=ide,index=0" "${cd[@]}" -boot c &
pid=$!
for (( i = 0; i < ${LOADGAP_TIMEOUT:-120}; i++ )); do
    grep -aqE '^LOADGAP (done|FAIL)|panic:' "$log" 2>/dev/null && break
    kill -0 $pid 2>/dev/null || break
    sleep 1
done
printf 'LOADGAPCFG cpu=%s ram=%s seek=%s kibps=%s set=%s\n' "${QCPU:-486}" "${RAM:-20}" "${SEEK:-12}" "${KIBPS:-1536}" "${SET:-}"
grep -aE '^LOADGAP|^kio|^fmap|watchdog|panic' "$log" | tr -d '\r'
[[ -n ${KEEP:-} ]] && cp "$log" "$KEEP"
grep -aq '^LOADGAP done' "$log" && ! grep -aqE 'panic:|watchdog:' "$log"
