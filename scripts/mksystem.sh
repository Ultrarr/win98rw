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
#     C:\WINDOWS\DRIVERS\  optional win98rw display and sound modules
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
sys=(W98RW.COM W98RW.SYS W32RUN.COM NEWVM.COM DOSMOUSE.COM START.COM SUBST.COM KERNEL32.DLL USER32.DLL GDI32.DLL ADVAPI32.DLL MSVCRT.DLL CRTDLL.DLL
     SHELL32.DLL COMCTL32.DLL COMDLG32.DLL OLE32.DLL OLEAUT32.DLL CFGMGR32.DLL SETUPAPI.DLL SHLWAPI.DLL OLEDLG.DLL VERSION.DLL WSOCK32.DLL WINSPOOL.DRV SHDOCVW.DLL W16HOST.DLL W16RUN.EXE
     RPCRT4.DLL IMM32.DLL MPR.DLL TAPI32.DLL RASAPI32.DLL NTDLL.DLL LZ32.DLL CTL3D32.DLL MSIMG32.DLL
     WINMM.DLL MSVFW32.DLL AVIFIL32.DLL MSACM32.DLL MCIAVI32.DLL MPGFILE.DLL
     SHELL.EXE SHELL.INI FM.EXE CONTROL.EXE DOSPRMPT.EXE DOSPRMPT.DLL REGEDIT.EXE DRVINST.EXE GRPCONV.EXE W98AGENT.EXE W98SYNC.EXE WININIT.EXE
     SYS1251.FON SYS1252.FON OEM866.FON OEM437.FON W98TTF.DLL)
# C:\WINDOWS\FONTS: the TrueType fonts (scripts/ttfonts.sh), named in the
# registry's Fonts key by TTFONTS.INF, and their licence
ttf=(LSANS.TTF LSANSB.TTF LSANSI.TTF LSANSBI.TTF LSERIF.TTF LSERIFB.TTF LSERIFI.TTF LSERIFBI.TTF
     LMONO.TTF LMONOB.TTF LMONOI.TTF LMONOBI.TTF LIBERATN.TXT)
# C:\WINDOWS\SYSTEM: DirectX, where DirectX's setup puts it on Windows 98:
# some games look for GetSystemDirectory()\DDRAW.DLL before they load it
# (GTA). KERNEL32 finds DLLs there too (after the program's folder and its own).
# REGSVR32.EXE is there too: installers name it by that path.
# GDI.EXE, USER.EXE and KRNL386.EXE only tell their version
# (docs/cleanroom/file-versions.md).
dx=(REGSVR32.EXE GDI.EXE USER.EXE KRNL386.EXE DSOUND.DLL DSDMO.DLL DINPUT.DLL DINPUT8.DLL DMUSIC.DLL DMSYNTH.DLL DMIME.DLL DMLOADER.DLL
    DDRAW.DLL D3DIM.DLL D3D8.DLL D3D9.DLL D3DRM.DLL D3DXOF.DLL OPENGL32.DLL W98GL.DLL GLU32.DLL DSETUP.DLL DPLAYX.DLL DPLAY.DLL DPNET.DLL
    QUARTZ.DLL AMSTREAM.DLL)
# C:\TESTS: what checks the hardware of a laptop (docs/TESTING.md); the
# DLLs that only the tests load sit next to them
tests=(V86TEST.COM XMSTEST.COM EMSTEST.COM VCPITEST.COM ARBTEST.COM PICTEST.COM DPMITEST.COM DOSHANG.COM VMTEST.COM DOSWTEST.COM SBTEST.COM
       W32TEST.EXE W32TDLL.DLL W32TDL2.DLL W32TSHR.DLL W32TMIX.DLL CONTEST.EXE CRTTEST.EXE NLSTEST.EXE GUITEST.EXE
       SNDTEST.EXE DSTEST.EXE RECTEST.EXE DMTEST.EXE DITEST.EXE DXTEST.EXE HALTEST.EXE W16THAL.DLL W16DISP.DRV
       D3DTEST.EXE D3D8TEST.EXE D3D9TEST.EXE RMTEST.EXE GLSOFT.EXE GLTEST.EXE GLTICD.DLL GLPROBE.EXE AVITEST.EXE QZTEST.EXE APPTEST.EXE FSTEST.EXE FSLOCK.COM
       COMTEST.EXE COMTDLL.DLL TTTEST.EXE W16TEST.EXE W16TEST.DRV W16DLG.DLL W16FAIL.DLL W16MID.DRV W16APP.EXE LFNPROBE.EXE NODEV16.EXE TIMEPRBW.EXE
       REGTEST.EXE W32PROBE.EXE W98BENCH.EXE W98BNCHX.EXE DISKBG.EXE NLPROBE.EXE VDDPROBE.EXE VDSPROBE.EXE TASKPROB.EXE GARTTEST.EXE ACCTEST.EXE KDRVTEST.EXE OVLTEST.EXE DRUNTEST.EXE SWAPTEST.EXE DIOCTEST.EXE DIOCTEST.VXD)
media=(CVID.AVI MSVC.AVI RLE.AVI IV32.AVI MPEG1.MPG MPEG1.REF JOINT.MP3 JOINT.REF LOW.MP3 LOW.REF MP3.WAV MP3.REF)
# The WDM layer (docs/WDM.md), loaded only when a WDM driver is installed
# (DRVINST /F from the driver pack, or the laptop's own driver): in
# C:\WINDOWS\SYSTEM, and kernel streaming and PortCls for sound drivers in
# C:\WINDOWS\SYSTEM32\DRIVERS
wdm=(NTKERN.VXD NTOSKRNL.EXE HAL.DLL PCI.DLL KSUSER.DLL)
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
# WebBrowser control's from SHDOCVW.INF, the shell link class from
# SHELL32.INF. No test drivers: the test images
# install TESTVXD.VXD for the Sound Blaster.
win="$tmp/win"
mkdir -p "$win"
printf '[boot]\r\nshell=COMMAND.COM\r\n\r\n[386Enh]\r\n' > "$win/SYSTEM.INI"
# WIN.INI is there on every Windows 98: installers copy or edit it (Parkan's
# copies it to its own SMAG.INI and stops when the copy fails). [Ports] is
# where programs look for the names of ports; no device= line: no printer.
printf '[windows]\r\nload=\r\nrun=\r\nNullPort=None\r\n\r\n[Desktop]\r\nWallpaper=(None)\r\nTileWallpaper=0\r\n\r\n[Ports]\r\nLPT1:=\r\nLPT2:=\r\nLPT3:=\r\nCOM1:=9600,n,8,1,x\r\nCOM2:=9600,n,8,1,x\r\nCOM3:=9600,n,8,1,x\r\nCOM4:=9600,n,8,1,x\r\nFILE:=\r\n' > "$win/WIN.INI"
cp "$b/SYSTEM.DAT" "$b/USER.DAT" "$win/"
"$b/host/drvinst" /Q /D "$win" /S DefaultInstall "$root/w32/directx/DIRECTX.INF"
"$b/host/drvinst" /Q /D "$win" /S DefaultInstall "$root/w32/shdocvw/SHDOCVW.INF"
"$b/host/drvinst" /Q /D "$win" /S DefaultInstall "$root/w32/shell32/SHELL32.INF"
"$b/host/drvinst" /Q /D "$win" /S DefaultInstall "$root/fonts/TTFONTS.INF"
# the serial test agent starts with the desktop (docs/W98LINK.md)
"$b/host/drvinst" /Q /D "$win" /S DefaultInstall "$root/apps/w98agent/W98AGENT.INF"
# win98rw's own versions of the system INFs that drivers' INFs include
# (KS.INF, WDMAUDIO.INF...: tools/drvinst/inf/), where DRVINST looks
mkdir -p "$win/INF"
cp "$root"/tools/drvinst/inf/*.INF "$win/INF/"

# The disk (scripts/disk.sh): whole cylinders of 16 x 63, one active FAT16
# partition from sector 63, FreeDOS's boot sector, KERNEL.SYS and COMMAND.COM
source "$root/scripts/disk.sh"
heads=16 spt=63
cyls=$(( (mb << 11) / (heads * spt) ))
total=$(( cyls * heads * spt ))
img="$b/system.img"
mkdisk "$img" "$mb" WIN98RW
c="$img@@$(( spt * 512 ))"

# W98RW goes resident from FDCONFIG.SYS (INSTALL=), before the shell:
# COMMAND.COM then finds XMS and swaps itself out while a program runs,
# so it keeps 2 KiB of conventional memory instead of 70 KiB in every DOS
# window (Dune II needs about 530 KiB free). BUFFERS=5: the kernel's
# drives do not use DOS's buffers, and a VCPI game's loader has to sit low
# (Origin's JEMM: below segment 13B8h, docs/VCPI.md). If the loader refuses to
# start (wrong CPU build, too little memory), W32RUN says so and the DOS
# prompt stays. W98SYNC before it listens on COM1 for a second: the other
# computer may update the disk's files there (docs/W98LINK.md). WININIT after
# it replaces files that a setup program found in use (WININIT.INI,
# docs/cleanroom/wininit.md), before anything is in use again. F5 at FreeDOS's "Starting" skips FDCONFIG.SYS and
# AUTOEXEC.BAT, F8 asks line by line.
printf 'FILES=40\r\nBUFFERS=5\r\nLASTDRIVE=Z\r\nINSTALL=C:\\WINDOWS\\W98SYNC.EXE\r\nINSTALL=C:\\WINDOWS\\WININIT.EXE\r\nINSTALL=C:\\WINDOWS\\W98RW.COM\r\nSHELL=C:\\COMMAND.COM C:\\ /E:512 /P=C:\\AUTOEXEC.BAT\r\n' > "$tmp/FDCONFIG.SYS"
# MS-DOS mode (docs/VCPI.md): a DOS window that runs a program without
# the desktop writes DOSMODE.BAT and ends the desktop; it runs here, once,
# and the desktop starts again. Before each start of the desktop comes
# C:\WINDOWS\WINSTART.BAT, where setup programs finish their clean-up
# (docs/cleanroom/wininit.md).
sed 's/$/\r/' "$root/scripts/autoexec.bat" > "$tmp/AUTOEXEC.BAT"
mcopy -i "$c" "$tmp/FDCONFIG.SYS" "$tmp/AUTOEXEC.BAT" ::/
mmd -i "$c" ::/WINDOWS ::/TESTS
if [[ ${MODULES:-standard} != minimal ]]; then
    mods="$tmp/DRIVERS"
    if [[ ${MODULES:-standard} == standard ]]; then
        cp -r "$b/drivers" "$mods"
    else
        read -ra names <<< "$MODULES"
        for name in "${names[@]}"; do
            [[ $name =~ ^RW[A-Z0-9]{1,6}$ ]] || { echo "Invalid module: $name" >&2; exit 1; }
            found=0
            for sub in DISPLAY SOUND; do
                [[ -f "$b/drivers/$sub/$name.DLL" ]] || continue
                mkdir -p "$mods/$sub"
                cp "$b/drivers/$sub/$name.DLL" "$mods/$sub/"
                found=1
            done
            (( found )) || { echo "Unknown module: $name" >&2; exit 1; }
        done
    fi
    mcopy -s -i "$c" "$mods" ::/WINDOWS/
fi
mcopy -i "$c" "${sys[@]/#/$b/}" "$root/apps/fm/FM.INI" "$win/SYSTEM.INI" "$win/WIN.INI" "$win/SYSTEM.DAT" "$win/USER.DAT" ::/WINDOWS/
[[ -d "$win/INF" ]] && mcopy -s -i "$c" "$win/INF" ::/WINDOWS/
[[ -d "$win/SYSTEM" ]] && mcopy -s -i "$c" "$win/SYSTEM" ::/WINDOWS/
mmd -i "$c" ::/WINDOWS/SYSTEM ::/WINDOWS/FONTS 2>/dev/null || true
# the shell folders the registry names (base.reg, Explorer\Shell Folders):
# installers look for the Start menu's Programs folder before they copy, and
# ADVPACK.DLL takes ProgramFilesDir from the registry only if the folder exists
mmd -i "$c" "::/WINDOWS/Desktop" "::/WINDOWS/Start Menu" "::/WINDOWS/Start Menu/Programs" \
    "::/WINDOWS/Start Menu/Programs/StartUp" "::/My Documents" \
    "::/Program Files" "::/Program Files/Common Files" 2>/dev/null || true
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
