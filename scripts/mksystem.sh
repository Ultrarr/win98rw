#!/usr/bin/env bash
# Makes build/system.img: the system disk for real hardware. Write it to a
# CF or SD card (in a CF/SD-to-IDE adapter) or to a laptop's hard disk and
# boot from it: FreeDOS starts win98rw and the desktop shell, no install
# step (docs/TESTING.md, "The system disk").
#
#   sector 0      MBR.BIN (loader/mbr.asm), one active FAT16 partition
#   sector 63...  FAT16, label WIN98RW, FreeDOS's FAT16 boot sector
#     C:\KERNEL.SYS, COMMAND.COM, FDCONFIG.SYS, AUTOEXEC.BAT
#     C:\WINDOWS\   the system: W98RW, KERNEL32 and the system DLLs, the
#                   shell, file manager, control panel, MS-DOS Prompt,
#                   registry editor, fonts, SYSTEM.INI and the registry
#     C:\WINDOWS\SYSTEM\  DirectX (as on Windows 98) and installed drivers
#     C:\TESTS\     the test programs that are useful on a laptop
#     C:\VCREDIST\  only with VCREDIST=1: Microsoft's Visual C++ runtime
#                   installers, unchanged (scripts/vcredist.sh,
#                   docs/VCREDIST.md); never in the images CI publishes
#     C:\DRIVERS\   only with DRIVERPACK=1 (or all, or a list): the hardware
#                   makers' Windows 98 drivers and their index, found for
#                   the computer's devices by Control Panel and DRVINST /F
#                   (scripts/driverpack.sh, docs/DRIVERPACK.md); never in
#                   the images CI publishes
#
# Size: SYSTEM_MB (default 120) MiB, rounded down to whole cylinders of
# 16 heads x 63 sectors. 120 MiB fits any "128 MB" card (about 122 MiB in
# fact) and leaves about 100 MiB for games. Up to 500 MiB the partition
# ends below cylinder 1024 of that geometry, which every BIOS since 1994
# can reach by CHS; FAT16 itself goes to 2 GiB, but a BIOS without LBA (the
# Libretto 20CT's) sees only the first 504 MiB. With DRIVERPACK and no
# SYSTEM_MB the disk grows by the size of the pack.
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$root/scripts/cpu.sh"
fd="$root/build/freedos"
mb=${SYSTEM_MB:-120}
(( mb >= 16 && mb <= 2047 )) || { echo "SYSTEM_MB must be 16 to 2047" >&2; exit 1; }

# C:\WINDOWS: the system DLLs and programs
sys=(W98RW.COM W98RW.SYS W32RUN.COM NEWVM.COM KERNEL32.DLL USER32.DLL GDI32.DLL ADVAPI32.DLL MSVCRT.DLL
     SHELL32.DLL COMCTL32.DLL COMDLG32.DLL OLE32.DLL OLEAUT32.DLL CFGMGR32.DLL SETUPAPI.DLL VERSION.DLL WSOCK32.DLL WINSPOOL.DRV SHDOCVW.DLL W16HOST.DLL
     RPCRT4.DLL IMM32.DLL NTDLL.DLL
     WINMM.DLL MSVFW32.DLL AVIFIL32.DLL MSACM32.DLL MCIAVI32.DLL MPGFILE.DLL
     SHELL.EXE SHELL.INI FM.EXE CONTROL.EXE DOSPRMPT.EXE DOSPRMPT.DLL REGEDIT.EXE DRVINST.EXE
     SYS1251.FON SYS1252.FON OEM866.FON OEM437.FON W98TTF.DLL)
# C:\WINDOWS\FONTS: the TrueType fonts (scripts/ttfonts.sh), named in the
# registry's Fonts key by TTFONTS.INF, and their licence
ttf=(LSANS.TTF LSANSB.TTF LSANSI.TTF LSANSBI.TTF LSERIF.TTF LSERIFB.TTF LSERIFI.TTF LSERIFBI.TTF
     LMONO.TTF LMONOB.TTF LMONOI.TTF LMONOBI.TTF LIBERATN.TXT)
# C:\WINDOWS\SYSTEM: DirectX, where DirectX's setup puts it on Windows 98:
# some games look for GetSystemDirectory()\DDRAW.DLL before they load it
# (GTA). KERNEL32 finds DLLs there too (after the program's folder and its own).
# REGSVR32.EXE is there too: installers name it by that path.
dx=(REGSVR32.EXE DSOUND.DLL DINPUT.DLL DINPUT8.DLL DMUSIC.DLL DMSYNTH.DLL DMIME.DLL DMLOADER.DLL
    DDRAW.DLL D3DIM.DLL D3D8.DLL D3D9.DLL D3DRM.DLL D3DXOF.DLL DSETUP.DLL DPLAYX.DLL DPLAY.DLL DPNET.DLL
    QUARTZ.DLL AMSTREAM.DLL)
# C:\TESTS: what checks the hardware of a laptop (docs/TESTING.md); the
# DLLs that only the tests load sit next to them
tests=(V86TEST.COM XMSTEST.COM PICTEST.COM DPMITEST.COM VMTEST.COM DOSWTEST.COM SBTEST.COM
       W32TEST.EXE W32TDLL.DLL W32TDL2.DLL CONTEST.EXE CRTTEST.EXE NLSTEST.EXE GUITEST.EXE
       SNDTEST.EXE DSTEST.EXE RECTEST.EXE DMTEST.EXE DITEST.EXE DXTEST.EXE HALTEST.EXE W16THAL.DLL W16DISP.DRV
       D3DTEST.EXE D3D8TEST.EXE D3D9TEST.EXE RMTEST.EXE AVITEST.EXE QZTEST.EXE APPTEST.EXE FSTEST.EXE FSLOCK.COM
       COMTEST.EXE COMTDLL.DLL TTTEST.EXE W16TEST.EXE W16TEST.DRV REGTEST.EXE W32PROBE.EXE DISKBG.EXE ACCTEST.EXE KDRVTEST.EXE OVLTEST.EXE DRUNTEST.EXE DIOCTEST.EXE DIOCTEST.VXD)
media=(CVID.AVI MSVC.AVI RLE.AVI MPEG1.MPG MPEG1.REF)
# The WDM layer (docs/WDM.md), loaded only when a WDM driver is installed
# (DRVINST /F from the driver pack, or the laptop's own driver): in
# C:\WINDOWS\SYSTEM, and kernel streaming and PortCls for sound drivers in
# C:\WINDOWS\SYSTEM32\DRIVERS
wdm=(NTKERN.VXD NTOSKRNL.EXE HAL.DLL KSUSER.DLL)
wdmdrv=(KS.SYS PORTCLS.SYS DRMK.SYS)
for f in "${sys[@]/#/$b/}" "${ttf[@]/#/$b/ttf/}" "${dx[@]/#/$b/}" "${wdm[@]/#/$b/}" "${wdmdrv[@]/#/$b/}" "${tests[@]/#/$b/}" "${media[@]/#/$root/tests/video/}" \
         "$root/apps/fm/FM.INI" "$root/tests/registry/REGTEST.REG" "$b/MBR.BIN" "$b/SYSTEM.DAT" "$b/USER.DAT" \
         "$b/host/drvinst" "$fd/FAT16.BIN" "$fd/KERNEL.SYS" "$fd/COMMAND.COM"; do
    [[ -f "$f" ]] || { echo "Missing $f" >&2; exit 1; }
done
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
# Opt-in: the driver pack (docs/DRIVERPACK.md), fetched first for its size
pack=
if [[ -n ${DRIVERPACK:-} && ${DRIVERPACK:-} != 0 ]]; then
    pack="$tmp/pack"
    DRVINST="$b/host/drvinst" bash "$root/scripts/driverpack.sh" "$pack/DRIVERS"
    if [[ -z ${SYSTEM_MB:-} ]]; then
        mb=$(( mb + $(du -sm "$pack/DRIVERS" | cut -f1) * 11 / 10 + 8 ))
        (( mb <= 504 )) || echo "system.img: $mb MiB with the driver pack: a BIOS without LBA reaches only 504 MiB" >&2
    fi
fi
(( mb >= 16 && mb <= 2047 )) || { echo "SYSTEM_MB must be 16 to 2047 (the driver pack makes it $mb)" >&2; exit 1; }

# The Windows directory's configuration: the base registry (Russian, as on
# interactive.img), DirectX's COM classes from DIRECTX.INF and the
# WebBrowser control's from SHDOCVW.INF. No test drivers: the test images
# install TESTVXD.VXD for the Sound Blaster.
win="$tmp/win"
mkdir -p "$win"
printf '[boot]\r\nshell=COMMAND.COM\r\n\r\n[386Enh]\r\n' > "$win/SYSTEM.INI"
cp "$b/SYSTEM.DAT" "$b/USER.DAT" "$win/"
"$b/host/drvinst" /Q /D "$win" /S DefaultInstall "$root/w32/directx/DIRECTX.INF"
"$b/host/drvinst" /Q /D "$win" /S DefaultInstall "$root/w32/shdocvw/SHDOCVW.INF"
"$b/host/drvinst" /Q /D "$win" /S DefaultInstall "$root/fonts/TTFONTS.INF"
# win98rw's own versions of the system INFs that drivers' INFs include
# (KS.INF, WDMAUDIO.INF...: tools/drvinst/inf/), where DRVINST looks
mkdir -p "$win/INF"
cp "$root"/tools/drvinst/inf/*.INF "$win/INF/"

# The disk: whole cylinders of 16 x 63, one partition from sector 63,
# type 06h (FAT16 over 32 MiB, CHS) and active. A BIOS may give a card
# another geometry: the MBR reads the partition by its LBA start and puts
# the BIOS's geometry in the boot sector's BPB, and FreeDOS goes by the
# LBA fields too, so only the CHS fields of the table would be off.
heads=16 spt=63
cyls=$(( (mb << 11) / (heads * spt) ))
total=$(( cyls * heads * spt ))
img="$b/system.img"
rm -f "$img"
truncate -s $(( total * 512 )) "$img"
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
entry = bytes([0x80]) + chs(start) + bytes([0x06]) + chs(start + count - 1) + struct.pack('<II', start, count)
with open(img, 'r+b') as f:
    f.write(code[:446] + entry + bytes(48) + b'\x55\xaa')
PY
# mkfs.fat's size is in KiB
mkfs.fat -F 16 -n WIN98RW -g $heads/$spt -h $spt --offset $spt "$img" $(( (total - spt) / 2 )) >/dev/null
# FreeDOS's boot sector with the BPB mkfs.fat wrote (bytes 3 to 3Dh), as
# FreeDOS's SYS does it
python3 - "$img" "$fd/FAT16.BIN" $spt <<'PY'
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
c="$img@@$(( spt * 512 ))"

# FreeDOS first (KERNEL.SYS is looked up by name, but first is tidy)
printf 'FILES=40\r\nBUFFERS=20\r\nLASTDRIVE=Z\r\nSHELL=C:\\COMMAND.COM C:\\ /E:512 /P\r\n' > "$tmp/FDCONFIG.SYS"
# Straight into the shell; if the loader refuses to start (wrong CPU
# build, too little memory), the DOS prompt stays. F5 at FreeDOS's
# "Starting" skips FDCONFIG.SYS and AUTOEXEC.BAT, F8 asks line by line.
printf '%s\r\n' '@ECHO OFF' 'PATH C:\WINDOWS;C:\TESTS;C:\' 'C:\WINDOWS\W98RW' 'IF ERRORLEVEL 1 GOTO END' \
    'C:\WINDOWS\W32RUN C:\WINDOWS\SHELL.EXE' ':END' > "$tmp/AUTOEXEC.BAT"
mcopy -i "$c" "$fd/KERNEL.SYS" "$fd/COMMAND.COM" "$tmp/FDCONFIG.SYS" "$tmp/AUTOEXEC.BAT" ::/
mmd -i "$c" ::/WINDOWS ::/TESTS
mcopy -i "$c" "${sys[@]/#/$b/}" "$root/apps/fm/FM.INI" "$win/SYSTEM.INI" "$win/SYSTEM.DAT" "$win/USER.DAT" ::/WINDOWS/
[[ -d "$win/INF" ]] && mcopy -s -i "$c" "$win/INF" ::/WINDOWS/
[[ -d "$win/SYSTEM" ]] && mcopy -s -i "$c" "$win/SYSTEM" ::/WINDOWS/
mmd -i "$c" ::/WINDOWS/SYSTEM ::/WINDOWS/FONTS 2>/dev/null || true
mcopy -o -i "$c" "${ttf[@]/#/$b/ttf/}" ::/WINDOWS/FONTS/
mcopy -o -i "$c" "${dx[@]/#/$b/}" "${wdm[@]/#/$b/}" ::/WINDOWS/SYSTEM/
mmd -i "$c" ::/WINDOWS/SYSTEM32 ::/WINDOWS/SYSTEM32/DRIVERS 2>/dev/null || true
mcopy -o -i "$c" "${wdmdrv[@]/#/$b/}" ::/WINDOWS/SYSTEM32/DRIVERS/
mcopy -i "$c" "${tests[@]/#/$b/}" "${media[@]/#/$root/tests/video/}" "$root/tests/registry/REGTEST.REG" ::/TESTS/
# Opt-in: Microsoft's Visual C++ runtime installers (docs/VCREDIST.md)
if [[ -n ${VCREDIST:-} && ${VCREDIST:-} != 0 ]]; then
    bash "$root/scripts/vcredist.sh" "$tmp/vcredist"
    mcopy -s -i "$c" "$tmp/vcredist" ::/VCREDIST
fi
if [[ -n $pack ]]; then
    mcopy -s -i "$c" "$pack/DRIVERS" ::/DRIVERS
fi
echo "system.img: $(( total / 2048 )) MiB, $cyls cylinders x $heads x $spt"
mdir -i "$c" -w ::/ | tail -1
