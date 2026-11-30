#!/usr/bin/env bash
# Makes two 1.44 MB boot floppies from the FreeDOS base:
#   build/test.img        AUTOEXEC runs W98RW /T and the tests with /T (QEMU
#                         only, with a Sound Blaster 16: BLASTER is set)
#   build/interactive.img AUTOEXEC runs W98RW and V86TEST, then the FreeCOM
#                         prompt keeps running inside VM 1 (86Box, real hardware)
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
b="$root/build"
fd="$b/freedos"
tests=("$b/W32RUN.COM" "$b/KERNEL32.DLL" "$b/W32TEST.EXE" "$b/CONTEST.EXE" "$b/MSVCRT.DLL" "$b/CRTTEST.EXE" "$b/V86TEST.COM" "$b/XMSTEST.COM" "$b/PICTEST.COM" "$b/DPMITEST.COM" "$b/VMTEST.COM" "$b/DOSWTEST.COM" "$b/VXDTEST.COM" "$b/SBTEST.COM" "$b/TESTVXD.VXD")
for f in "$fd/boot.img" "$fd/COMMAND.COM" "$b/W98RW.COM" "$b/W98RW.SYS" "$b/DONE.COM" "$b/NEWVM.COM" "${tests[@]}"; do
    [[ -f "$f" ]] || { echo "Missing $f" >&2; exit 1; }
done
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

mk() { # image autoexec-lines...
    local img=$1; shift
    cp "$fd/boot.img" "$img"
    for f in TEST.COM RESULT.TXT FDCONFIG.SYS; do mdel -i "$img" "::/$f" 2>/dev/null || true; done
    printf 'SHELL=A:\\COMMAND.COM A:\\ /E:512 /P\r\n' > "$tmp/FDCONFIG.SYS"
    : > "$tmp/AUTOEXEC.BAT"
    for l in "$@"; do printf '%s\r\n' "$l" >> "$tmp/AUTOEXEC.BAT"; done
    mcopy -o -i "$img" "$tmp/FDCONFIG.SYS" "$tmp/AUTOEXEC.BAT" "$fd/COMMAND.COM" \
        "$b/W98RW.COM" "$b/W98RW.SYS" "${tests[@]}" ::/
}
mk "$b/test.img" '@ECHO OFF' 'SET BLASTER=A220 I5 D1 H5 P330 T6' 'W98RW /T TESTVXD.VXD' 'V86TEST /T' 'XMSTEST /T' 'PICTEST /T' 'DPMITEST /T' 'VMTEST /T' 'DOSWTEST /T' 'VXDTEST /T' 'SBTEST /T' 'SBTEST /T /V' 'W32RUN W32TEST /T' 'W32RUN CONTEST /T' 'W32RUN CRTTEST /T' 'DONE'
mcopy -o -i "$b/test.img" "$b/DONE.COM" ::/
mk "$b/interactive.img" '@ECHO OFF' 'W98RW TESTVXD.VXD' 'IF ERRORLEVEL 1 GOTO END' 'V86TEST' 'XMSTEST' 'PICTEST' 'DPMITEST' 'VMTEST' 'DOSWTEST' 'VXDTEST' 'SBTEST' 'W32RUN W32TEST' 'W32RUN CONTEST' 'W32RUN CRTTEST' ':END'
mcopy -o -i "$b/interactive.img" "$b/NEWVM.COM" ::/
mdir -i "$b/interactive.img" ::/
