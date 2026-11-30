#!/usr/bin/env bash
# Makes two 1.44 MB boot floppies from the FreeDOS base:
#   build/test.img        AUTOEXEC runs W98RW /T and the tests with /T (QEMU
#                         only, with a Sound Blaster 16: BLASTER is set)
#   build/interactive.img AUTOEXEC runs W98RW and V86TEST, then the FreeCOM
#                         prompt keeps running inside VM 1 (86Box, real hardware)
#   build/bench.img       W98RW and the desktop shell with W32PROBE /B in its
#                         [Startup] (scripts/bench.sh, docs/BENCH.md)
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
b="$root/build"
fd="$b/freedos"
tests=("$b/SYS1251.FON" "$b/SYS1252.FON" "$b/OEM866.FON" "$b/OEM437.FON" "$b/NLSTEST.EXE" "$b/WINMM.DLL" "$b/SNDTEST.EXE" "$b/DSOUND.DLL" "$b/DSTEST.EXE" "$b/W16HOST.DLL" "$b/W16TEST.EXE" "$b/W16TEST.DRV" "$b/ADVAPI32.DLL" "$b/REGEDIT.EXE" "$b/REGTEST.EXE" "$root/tests/registry/REGTEST.REG" "$b/SHELL.EXE" "$b/SHELL.INI" "$b/CONTROL.EXE" "$b/DRVINST.EXE" "$root/tests/drivers/TESTDRV.INF" "$b/W32RUN.COM" "$b/KERNEL32.DLL" "$b/W32TEST.EXE" "$b/CONTEST.EXE" "$b/MSVCRT.DLL" "$b/CRTTEST.EXE" "$b/GDI32.DLL" "$b/USER32.DLL" "$b/GUITEST.EXE" "$b/DDRAW.DLL" "$b/DXTEST.EXE" "$b/DOSPRMPT.EXE" "$b/DOSPRMPT.DLL" "$b/V86TEST.COM" "$b/XMSTEST.COM" "$b/PICTEST.COM" "$b/DPMITEST.COM" "$b/VMTEST.COM" "$b/DOSWTEST.COM" "$b/VXDTEST.COM" "$b/SBTEST.COM" "$b/TESTVXD.VXD")
for f in "$b/W32PROBE.EXE" "$b/CONTROL.EXE" "$b/host/drvinst" "$fd/boot.img" "$fd/KERNEL.SYS" "$fd/COMMAND.COM" "$b/W98RW.COM" "$b/W98RW.SYS" "$b/DONE.COM" "$b/NEWVM.COM" "${tests[@]}"; do
    [[ -f "$f" ]] || { echo "Missing $f" >&2; exit 1; }
done
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

# The Windows directory's configuration, made the way a user makes it:
# DRVINST installs TESTDRV.INF (TESTVXD.VXD as the driver of the Sound
# Blaster node) into SYSTEM.INI and the base registry (SYSTEM.DAT and
# USER.DAT from tests/registry/base.reg).
win="$tmp/win"; src="$tmp/src"
mkdir -p "$win" "$src"
cp "$root/tests/drivers/TESTDRV.INF" "$src/TESTDRV.INF"
cp "$b/TESTVXD.VXD" "$src/TESTVXD.VXD"
printf '[boot]\r\nshell=COMMAND.COM\r\n\r\n[386Enh]\r\n' > "$win/SYSTEM.INI"
cp "$b/SYSTEM.DAT" "$b/USER.DAT" "$win/"
"$b/host/drvinst" /Q /D "$win" "$src/TESTDRV.INF" '*PNPB003'
config=("$win/SYSTEM.INI" "$win/SYSTEM.DAT" "$win/USER.DAT")

# test.img is a 2.88 MB floppy (QEMU takes it; 1.44 MB no longer holds all
# the tests): FreeDOS's boot sector from its 1.44 MB image with a 2.88 MB
# BPB, then KERNEL.SYS as the first file. interactive.img stays a 1.44 MB
# floppy, as it goes on real floppies for the notebooks, without the files
# only the automatic tests use. Its registry is Russian (1251/866), so it
# takes the 1251 and 866 fonts only (GDI32 falls back to them on another
# code page; they hold ASCII too).
testonly=("$b/SYS1252.FON" "$b/OEM437.FON" "$b/CRTTEST.EXE" "$b/NLSTEST.EXE" "$b/W16HOST.DLL" "$b/W16TEST.EXE" "$b/W16TEST.DRV" "$b/REGTEST.EXE" "$root/tests/registry/REGTEST.REG")
dd if="$fd/boot.img" of="$tmp/BOOT.BIN" bs=512 count=1 status=none
mk() { # image autoexec-lines...
    local img=$1; shift
    local files=("${tests[@]}")
    if [[ $img == */test.img ]]; then
        rm -f "$img"
        mformat -C -i "$img" -f 2880 -B "$tmp/BOOT.BIN" ::
        mcopy -i "$img" "$fd/KERNEL.SYS" ::/
    else
        cp "$fd/boot.img" "$img"
        for f in TEST.COM RESULT.TXT FDCONFIG.SYS; do mdel -i "$img" "::/$f" 2>/dev/null || true; done
        files=()
        for f in "${tests[@]}"; do [[ " ${testonly[*]} " == *" $f "* ]] || files+=("$f"); done
    fi
    printf 'SHELL=A:\\COMMAND.COM A:\\ /E:512 /P\r\n' > "$tmp/FDCONFIG.SYS"
    : > "$tmp/AUTOEXEC.BAT"
    for l in "$@"; do printf '%s\r\n' "$l" >> "$tmp/AUTOEXEC.BAT"; done
    mcopy -o -i "$img" "$tmp/FDCONFIG.SYS" "$tmp/AUTOEXEC.BAT" "$fd/COMMAND.COM" \
        "$b/W98RW.COM" "$b/W98RW.SYS" "${files[@]}" "${config[@]}" ::/ ||
        { echo "${img##*/} does not fit" >&2; exit 1; }
    mcopy -o -s -i "$img" "$win/SYSTEM" "$win/INF" ::/ ||
        { echo "${img##*/} does not fit" >&2; exit 1; }
}
mk "$b/test.img" '@ECHO OFF' 'SET BLASTER=A220 I5 D1 H5 P330 T6' 'W98RW /T TESTVXD.VXD' 'V86TEST /T' 'XMSTEST /T' 'PICTEST /T' 'DPMITEST /T' 'VMTEST /T' 'DOSWTEST /T' 'VXDTEST /T' 'SBTEST /T' 'SBTEST /T /V' 'W32RUN W32TEST /T' 'W32RUN CONTEST /T' 'W32RUN CRTTEST /T' 'W32RUN NLSTEST /T' 'W32RUN DRVINST /T /Q TESTDRV.INF ROOT\W98RW0001' 'W32RUN GUITEST /T' 'W32RUN DOSPRMPT /T' 'W32RUN CONTROL /T' 'W32RUN SHELL /T' 'W32RUN REGEDIT /S REGTEST.REG' 'W32RUN REGEDIT /E REGOUT.REG HKEY_LOCAL_MACHINE\Software\win98rw\Imported' 'W32RUN REGTEST /T' 'W32RUN REGEDIT /T' 'W32RUN W16TEST /T' 'W32RUN SNDTEST /T' 'W32RUN DSTEST /T' 'W32RUN DXTEST /T' 'SET W98RW_DDCPU=pentium' 'W32RUN DXTEST /T' 'SET W98RW_DDCPU=' 'DONE'
mcopy -o -i "$b/test.img" "$b/DONE.COM" ::/
mk "$b/interactive.img" '@ECHO OFF' 'W98RW TESTVXD.VXD' 'IF ERRORLEVEL 1 GOTO END' 'V86TEST' 'XMSTEST' 'PICTEST' 'DPMITEST' 'VMTEST' 'DOSWTEST' 'VXDTEST' 'SBTEST' 'W32RUN W32TEST' 'W32RUN CONTEST' 'W32RUN DRVINST /L TESTDRV.INF' 'W32RUN GUITEST' 'W32RUN SNDTEST' 'W32RUN DSTEST' 'W32RUN DXTEST' 'W32RUN SHELL' ':END'
mcopy -o -i "$b/interactive.img" "$b/NEWVM.COM" "$b/FM.EXE" "$root/apps/fm/FM.INI" ::/ ||
    { echo "interactive.img does not fit" >&2; exit 1; }

# build/bench.img: boots like a user's machine (no /T, no tests) into the
# desktop shell, whose [Startup] runs W32PROBE /B (scripts/bench.sh).
# A floppy, like the other images: under QEMU, BIOS disk calls for an IDE
# disk do not work from VM 1 yet (docs/BENCH.md).
cp "$fd/boot.img" "$b/bench.img"
for f in TEST.COM RESULT.TXT FDCONFIG.SYS; do mdel -i "$b/bench.img" "::/$f" 2>/dev/null || true; done
printf 'SHELL=A:\\COMMAND.COM A:\\ /E:512 /P\r\n' > "$tmp/FDCONFIG.SYS"
printf '@ECHO OFF\r\nW98RW\r\nW32RUN SHELL\r\n' > "$tmp/AUTOEXEC.BAT"
sed 's/^\[Startup\]/[Startup]\r\nProbe=W32PROBE.EXE \/B \/D\r/' "$b/SHELL.INI" > "$tmp/SHELL.INI"
grep -q 'W32PROBE' "$tmp/SHELL.INI" || { echo 'SHELL.INI has no [Startup]' >&2; exit 1; }
mcopy -o -i "$b/bench.img" "$tmp/FDCONFIG.SYS" "$tmp/AUTOEXEC.BAT" "$fd/COMMAND.COM" \
    "$b/W98RW.COM" "$b/W98RW.SYS" "$b/W32RUN.COM" "$b/KERNEL32.DLL" "$b/USER32.DLL" \
    "$b/GDI32.DLL" "$b/ADVAPI32.DLL" "$b/MSVCRT.DLL" "$b/SHELL.EXE" "$tmp/SHELL.INI" \
    "$b/DOSPRMPT.DLL" "$b/FM.EXE" "$root/apps/fm/FM.INI" "$b/W32PROBE.EXE" \
    "$b/SYS1251.FON" "$b/SYS1252.FON" "$b/OEM866.FON" "$b/OEM437.FON" "${config[@]}" ::/

mdir -i "$b/interactive.img" ::/
