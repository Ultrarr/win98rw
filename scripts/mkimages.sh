#!/usr/bin/env bash
# Makes the disks of the automatic tests and of the manual checks. Each is
# a hard disk image (scripts/disk.sh: our MBR, one FAT16 partition with
# FreeDOS) that QEMU or 86Box boots as C:, sized to its files with room to
# spare. The integration disks share the test set below. Each gets its
# own AUTOEXEC.BAT and may have extra probes, drivers or configuration
# from $tmp/add. scripts/test-qemu.sh checks each program's PASS line.
# With --test NAME FILE..., stage only the files from scripts/modules.mk.
#
#   build/test.img        AUTOEXEC runs W98RW /T and the main test suite
#                         (scripts/test-qemu.sh "main": QEMU with a Sound
#                         Blaster 16, BLASTER is set, and floppy.img in A:)
#   build/interactive.img W98RW and the DOS tests one by one, SNDTEST, DSTEST,
#                         then the desktop shell (QEMU, 86Box)
#   build/input.img       W98RW, then DITEST showing the keyboard, the mouse
#                         and the joystick live, and the control panel's
#                         game controllers page (86Box)
#   build/sound.img       SNDTEST, DSTEST, RECTEST, DMTEST and SNDGAP, for QEMU with
#                         other sound chips (WSS, AC'97) and the PC speaker
#   build/rec.img         RECTEST /R: recording from QEMU's AC'97 input
#   build/native.img      SNDTEST and DSTEST through a native 16-bit sound
#                         driver (the hand-made W16SND.DRV)
#   build/video.img       KDRVTEST, ACCTEST, GUITEST, DXTEST, D3DTEST and
#                         OVLTEST on QEMU's Cirrus Logic card
#   build/ati.img         ACCTEST, DISPCHK and D3DTEST on QEMU's ATI Radeon (rv100)
#   build/wdm.img         the WDM layer: TESTWDM.SYS on QEMU's edu device
#                         and WDMTEST talking to it
#   build/wdmsnd.img      kernel streaming: AC97WDM.SYS with KSTEST,
#                         DMKSTEST, KSPOS, SNDTEST and DSTEST on QEMU's AC'97
#   build/wdmrec.img      the same driver, RECTEST /R recording
#   build/usb.img         USBTEST with QEMU's USB mouse, keyboard, flash
#                         drive and serial adapter
#   build/serial.img      SERTEST and SERDOS on QEMU's COM1 (16550)
#   build/ifs.img         a file system driver through IFSMgr (with
#                         ifs-disk.img), the CD-ROM (cd.iso), long names
#                         for DOS programs
#   build/bench.img       not the test set: the files of a user's machine,
#                         booting into the desktop shell, whose [Startup]
#                         runs W32PROBE /B (scripts/bench.sh, docs/BENCH.md)
#   build/floppy.img      a 1.44 MB data floppy (FreeDOS's boot floppy) for
#                         drive A: of the main and ifs runs: HDTEST reads
#                         its boot sector by the BIOS, FDDOS works on it by
#                         long names, the BIOS and sectors
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$root/scripts/cpu.sh"
source "$root/scripts/disk.sh"
fd="$root/build/freedos"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

# disk IMAGE [EXTRA-MIB] -- AUTOEXEC-LINES...: the test set plus what is in
# $tmp/add (copied over it; made empty again afterwards) on a new disk
disk_dir=$b
disk() {
    local img=$1 extra=16
    shift
    [[ $1 != -- ]] && { extra=$1; shift; }
    shift
    local t="$tmp/disk"
    rm -rf "$t"
    cp -a "$set" "$t"
    [[ -d "$tmp/add" ]] && cp -a "$tmp/add/." "$t/"
    printf '%s\r\nSHELL=C:\\COMMAND.COM C:\\ /E:512 /P\r\n' "$fdconfig" > "$t/FDCONFIG.SYS"
    printf '%s\r\n' "$@" > "$t/AUTOEXEC.BAT"
    mkdisk_from "$disk_dir/$img" "$t" W98RW-TEST "$extra"
    rm -rf "$t" "$tmp/add"
    mkdir -p "$tmp/add"
}
mkdir -p "$tmp/add"

set="$tmp/set"
mkdir -p "$set"
main_boot=('@ECHO OFF' 'SET BLASTER=A220 I5 D1 H5 P330 T6' 'SET W98RW_IDEDMA=ON' 'SET W98RW_UMB=D000-E6FF' 'W98RW /T TESTVXD.VXD')
vxd_boot=("${main_boot[@]/%TESTVXD.VXD/TESTVXD.VXD SVCTEST.VXD DEVTEST.VXD}")   # with the probes of the VxD services
install_drivers=('W32RUN DRVINST /T /Q TESTDRV.INF ROOT\W98RW0001' 'W32RUN DRVINST /T /Q /F /A C:\PACK')
fdconfig=$'FILES=40\r\nLASTDRIVE=Z'

sound_boot=('@ECHO OFF' 'SET W98RW_PCSPKTAP=12000' 'W98RW /T /H TESTVXD.VXD' 'W32RUN SNDTEST /T' 'W32RUN DSTEST /T' \
    'W32RUN DMTEST /T' 'W32RUN RECTEST /T' 'W32RUN SNDGAP /T' 'SET W98RW_AC97=48' 'W32RUN SNDTEST /T' 'W32RUN DSTEST /T' 'W32RUN RECTEST /T' 'DONE')
native_boot=('@ECHO OFF' 'W98RW /T TESTVXD.VXD' 'SET W98RW_SOUND=native' 'SET W98RW_DRV16=W16SND.DRV' \
    'SET W98RW_DRV16MORE=W16MID.DRV' 'W32RUN SNDTEST /T' \
    'W32RUN MIDITEST /T' 'W32RUN DSTEST /T' 'W32RUN SNDGAP /T' \
    'SET W98RW_DRV16=' 'SET W98RW_DRV16MORE=' 'W32RUN SNDTEST /T /M' 'W32RUN DSHWTEST /T' 'DONE')
serial_boot=('@ECHO OFF' 'W98RW /T' 'W32RUN SERTEST /T' 'W32RUN W98AGENT /T' 'SERDOS /T' 'W32RUN SERTEST /T /G' 'DONE')

stage_pack() {
    # C:\PACK: the driver pack test (docs/DRIVERPACK.md): INFs for QEMU's i440FX
    # host bridge and PIIX3 and a file compressed as COMPRESS.EXE does; DRVINST
    # /F makes the index on the machine and installs the best drivers
    for d in EXACT CLASS OLD NEW SUBSYS; do
        mkdir -p "$set/PACK/$d"
        cp "$root/tests/drivers/pack/$d/"*.INF "$set/PACK/$d/"
    done
    mkdir -p "$set/PACK/NEW/DISK1/FILES"
    python3 "$root/scripts/mkszdd.py" "$root/tests/drivers/pack/PACKTEST.TXT" "$set/PACK/NEW/DISK1/FILES/PACKTEST.TX_"
}

stage_windows() {
    # The Windows directory's configuration, made the way a user makes it:
    # DRVINST installs TESTDRV.INF (TESTVXD.VXD as the driver of the Sound
    # Blaster node) into SYSTEM.INI and the base registry (SYSTEM.DAT and
    # USER.DAT from tests/registry/base.reg), DIRECTX.INF the DirectX
    # version and COM classes, SHDOCVW.INF the WebBrowser control,
    # SHELL32.INF the shell link class and
    # SETTINGS.INF a win98rw setting the kernel must find (docs/SETTINGS.md).
    win="$tmp/win"; src="$tmp/src"
    mkdir -p "$win" "$src"
    cp "$root/tests/drivers/TESTDRV.INF" "$b/TESTVXD.VXD" "$src/"
    printf '[boot]\r\nshell=COMMAND.COM\r\n\r\n[386Enh]\r\n' > "$win/SYSTEM.INI"
    cp "$b/SYSTEM.DAT" "$b/USER.DAT" "$win/"
    "$b/host/drvinst" /Q /D "$win" "$src/TESTDRV.INF" '*PNPB003'
    "$b/host/drvinst" /Q /D "$win" /S DefaultInstall "$root/w32/directx/DIRECTX.INF"
    "$b/host/drvinst" /Q /D "$win" /S DefaultInstall "$root/w32/shdocvw/SHDOCVW.INF"
    "$b/host/drvinst" /Q /D "$win" /S DefaultInstall "$root/w32/shell32/SHELL32.INF"
    "$b/host/drvinst" /Q /D "$win" /S DefaultInstall "$root/tests/registry/SETTINGS.INF"
    cp -r "$win/SYSTEM.INI" "$win/SYSTEM.DAT" "$win/USER.DAT" "$win/SYSTEM" "$win/INF" "$set/"
}

# native.img's configuration: also MIDIPORT.INF, a card with only a MIDI
# port. Not in the common one: every other sound test would list its device
stage_native() {
    cp -r "$win" "$tmp/midiwin"
    "$b/host/drvinst" /Q /D "$tmp/midiwin" "$root/tests/drivers/MIDIPORT.INF" '*W98RW02'
    cp -r "$tmp/midiwin/SYSTEM.INI" "$tmp/midiwin/SYSTEM.DAT" "$tmp/midiwin/SYSTEM" "$tmp/midiwin/INF" "$tmp/add/"
}

if [[ ${1:-} == --test ]]; then
    suite=${2:?missing test name}
    shift 2
    if (( ! $# )); then
        # Direct invocations use the same prerequisites as make test-NAME.
        make -C "$root" B="$b" CPU="$build_cpu" "test-$suite"
        exit 0
    fi
    source "$root/scripts/test-module.sh" "$suite" "$@"
    exit 0
fi

# The test set: in C:\ (the current directory of the tests, and the
# Windows directory: W98RW's configuration is the directory of W98RW.COM)
set_files=(W98RW.COM W98RW.SYS W32RUN.COM NEWVM.COM DONE.COM
    KERNEL32.DLL USER32.DLL GDI32.DLL ADVAPI32.DLL MSVCRT.DLL CRTDLL.DLL COMCTL32.DLL COMDLG32.DLL SHELL32.DLL OLE32.DLL OLEAUT32.DLL
    VERSION.DLL WSOCK32.DLL WINSPOOL.DRV CFGMGR32.DLL SETUPAPI.DLL SHLWAPI.DLL OLEDLG.DLL SHDOCVW.DLL W16HOST.DLL MPR.DLL LZ32.DLL CTL3D32.DLL MSIMG32.DLL
    NTDLL.DLL IMM32.DLL TAPI32.DLL RASAPI32.DLL RPCRT4.DLL
    SYS1251.FON SYS1252.FON OEM866.FON OEM437.FON
    WINMM.DLL DSOUND.DLL DSDMO.DLL DINPUT.DLL DINPUT8.DLL DDRAW.DLL D3DIM.DLL D3D8.DLL D3D9.DLL D3DRM.DLL D3DXOF.DLL OPENGL32.DLL W98GL.DLL GLU32.DLL
    DMUSIC.DLL DMSYNTH.DLL DMIME.DLL DMLOADER.DLL DSETUP.DLL DPLAYX.DLL DPLAY.DLL DPNET.DLL KSUSER.DLL
    SHELL.EXE SHELL.INI CONTROL.EXE FM.EXE REGEDIT.EXE DOSPRMPT.EXE DOSPRMPT.DLL DRVINST.EXE GRPCONV.EXE
    W16THAL.DLL W16DISP.DRV W16AGP.DRV W16BANK.DRV W16RECT.DRV W16MODE.DRV W16SND.DRV W16TEST.EXE W16TEST.DRV W16DLG.DLL W16FAIL.DLL W16MID.DRV W16APP.EXE GDI.EXE LFNPROBE.EXE NODEV16.EXE TIMEPRBD.EXE TIMEPRBW.EXE W16RUN.EXE TESTVXD.VXD SVCTEST.VXD DEVTEST.VXD NTKTEST.VXD IFSTEST.VXD DIOCTEST.VXD DSDRV.VXD
    V86TEST.COM XMSTEST.COM EMSTEST.COM VCPITEST.COM ARBTEST.COM PICTEST.COM DPMITEST.COM DOSHANG.COM VMTEST.COM DOSWTEST.COM MOUSTEST.COM GFXTEST.COM VXDTEST.COM SVCTEST.COM DEVTEST.COM
    SBTEST.COM HDTEST.COM IFSDOS.COM CDDOS.COM LFNDOS.COM FDDOS.COM WINXTEST.COM CLIPTEST.COM SERDOS.COM START.COM WINXW.EXE
    W32TEST.EXE W32TDLL.DLL W32TDL2.DLL W32TSHR.DLL W32TMIX.DLL W32PROP.DLL CONTEST.EXE CRTTEST.EXE NLSTEST.EXE DIOCTEST.EXE GUITEST.EXE STRINGS.EXE DRUNTEST.EXE SWAPTEST.EXE APMTEST.EXE DBGTEST.EXE BIGIMG.EXE EXITPROB.EXE STKPROBE.EXE GDIEND.EXE STRTPROB.EXE STRTPRBW.EXE STRTPRBD.COM CONDOS.EXE CONDKID.COM
    REGTEST.EXE APPTEST.EXE COMTEST.EXE COMTDLL.DLL SNDTEST.EXE SNDGAP.EXE MIDITEST.EXE DSTEST.EXE DSHWTEST.EXE RECTEST.EXE DMTEST.EXE DITEST.EXE
    DXTEST.EXE HALTEST.EXE MODEPROBE.EXE DEVPROBE.EXE D3DTEST.EXE D3D8TEST.EXE D3D9TEST.EXE RMTEST.EXE GLSOFT.EXE GLTEST.EXE GLTICD.DLL KDRVTEST.EXE ACCTEST.EXE OVLTEST.EXE
    KSTEST.EXE DMKSTEST.EXE KSPOS.EXE WDMTEST.EXE GARTTEST.EXE USBTEST.EXE SERTEST.EXE W98AGENT.EXE W98SYNC.EXE IFSW32.EXE CDW32.EXE)
for f in "${set_files[@]/#/$b/}" "$b/host/drvinst" "$b/IOSTEST.VXD" "$fd/boot.img"; do
    [[ -f "$f" ]] || { echo "Missing $f" >&2; exit 1; }
done
cp -r "$b/drivers" "$set/DRIVERS"
cp "${set_files[@]/#/$b/}" "$root/apps/fm/FM.INI" "$root/tests/drivers/TESTDRV.INF" "$root/tests/registry/REGTEST.REG" "$set/"
printf 'win98rw hard disk test\r\n' > "$set/HDTEST.TXT"     # HDTEST reads it

# Folders of their own, where a test needs one:
# C:\TT: TrueType (TTTEST adds the fonts next to it and removes them again)
mkdir -p "$set/TT"
cp "$b/TTTEST.EXE" "$b/W98TTF.DLL" "$b/ttf/LSANS.TTF" "$b/ttf/LSANSB.TTF" "$b/ttf/LSANSI.TTF" \
    "$b/ttf/LSANSBI.TTF" "$b/ttf/LSERIF.TTF" "$b/ttf/LMONO.TTF" "$set/TT/"
# C:\FS: the kernel's file system checks (FSTEST, and FSLOCK, which DOS runs
# under FSTEST's volume lock)
mkdir -p "$set/FS"
cp "$b/FSTEST.EXE" "$b/FSLOCK.COM" "$set/FS/"
# C:\VIDEO: Video for Windows (MSVFW32, AVIFIL32, MSACM32, MCIAVI32, MPGFILE,
# AVITEST and its AVI, MPEG and MP3 files) and DirectShow (QUARTZ, AMSTREAM,
# QZTEST): AVITEST works in its own directory, and WINMM finds MCIAVI32.DLL
# in the program's directory
mkdir -p "$set/VIDEO"
cp "$b/MSVFW32.DLL" "$b/AVIFIL32.DLL" "$b/MSACM32.DLL" "$b/MCIAVI32.DLL" "$b/AVITEST.EXE" \
    "$b/QUARTZ.DLL" "$b/AMSTREAM.DLL" "$b/QZTEST.EXE" "$b/MPGFILE.DLL" \
    "$root/tests/video/CVID.AVI" "$root/tests/video/MSVC.AVI" "$root/tests/video/RLE.AVI" "$root/tests/video/IV32.AVI" \
    "$root/tests/video/MPEG1.MPG" "$root/tests/video/MPEG1.REF" \
    "$root/tests/video/JOINT.MP3" "$root/tests/video/JOINT.REF" "$root/tests/video/LOW.MP3" "$root/tests/video/LOW.REF" \
    "$root/tests/video/MP3.WAV" "$root/tests/video/MP3.REF" "$set/VIDEO/"
stage_pack
# C:\W4G: a DOS/4GW program (Open Watcom's WMAKE.EXE with DOS4GW.EXE,
# scripts/dos4gw.sh) for DOSPRMPT /T: W4GTEST.BAT runs a makefile in a DOS
# window, a DPMI client of the window's VM next to the desktop's; the
# makefile runs a second WMAKE, a nested client under the same DOS/4GW
mkdir -p "$set/W4G"
printf 'all: .SYMBOLIC\r\n\t@WMAKE -h -f C:\\W4G\\T2.MAK\r\n\t@echo W4GTEST: WMAKE under DOS/4GW in a DOS VM: PASS\r\n' > "$set/W4G/T.MAK"
printf 'all: .SYMBOLIC\r\n\t@echo W4GTEST: a second WMAKE, started by the first\r\n' > "$set/W4G/T2.MAK"
printf '@ECHO OFF\r\nSET DOS4G=QUIET\r\nSET PATH=C:\\W4G;%%PATH%%\r\nWMAKE -h -f C:\\W4G\\T.MAK\r\n' > "$set/W4G/W4GTEST.BAT"
cp "$root/build/dos4gw/WMAKE.EXE" "$root/build/dos4gw/DOS4GW.EXE" "$set/W4G/"
stage_windows

# test.img, the main run: all the tests on the Sound Blaster 16, with an
# IOS driver where IOS looks for them, SYSTEM\IOSUBSYS (IOSTEST.VXD). Room
# for what the tests write: REGTEST's hive, FSTEST's files, DRUNTEST's
# image of the desktop. LASTDRIVE=Z as on the system disk: 26 current
# directories, which each VM must still have of its own (VMTEST)
mkdir -p "$tmp/add/SYSTEM/IOSUBSYS"
cp "$b/IOSTEST.VXD" "$tmp/add/SYSTEM/IOSUBSYS/"
cp "$b/DISPCHK.EXE" "$b/W16HIGH.DRV" "$b/W16H555.DRV" "$b/PENPROBE.EXE" "$b/CLRPROBE.EXE" "$b/HATCHPRB.EXE" "$b/MSIMGPRB.EXE" "$b/PATHPRB.EXE" "$b/FONTPRB.EXE" "$b/ROTPRB.EXE" "$b/APIPROBE.EXE" "$b/APIPROBD.COM" "$b/SUBST.COM" \
    "$b/DLLPROB.EXE" "$b/DLLPRBS.EXE" "$b/DLLPRBA.DLL" "$b/DLLPRBB.DLL" "$tmp/add/"
# W16MODE.DRV's and W16H555.DRV's mode lists in their software keys, on test.img only
cp -r "$win" "$tmp/modewin"
"$b/host/drvinst" /Q /D "$tmp/modewin" "$root/tests/drivers/MODETEST.INF" 'ROOT\W98RW0002'
"$b/host/drvinst" /Q /D "$tmp/modewin" "$root/tests/drivers/H555TEST.INF" 'ROOT\W98RW0004'
cp "$tmp/modewin/SYSTEM.DAT" "$tmp/add/"
disk test.img 96 -- "${vxd_boot[@]}" \
    'V86TEST /T' 'HDTEST /T' 'XMSTEST /T' 'EMSTEST /T' 'VCPITEST /T' 'PICTEST /T' 'DPMITEST /T' 'DPMITEST /T /B' 'DPMITEST /T /K' 'DPMITEST /T /R' 'VMTEST /T' \
    'DOSWTEST /T' 'VXDTEST /T' 'SVCTEST' 'DEVTEST' 'SBTEST /T' 'SBTEST /T /V' 'ARBTEST /T' 'WINXW from batch' 'WINXTEST /T /N' 'W32RUN W32TEST /T' 'W32RUN DIOCTEST /T' 'W32RUN DIOCTEST /T /I' 'W32RUN CONTEST /T' \
    'W32RUN CRTTEST /T' 'W32RUN NLSTEST /T' 'W32RUN C:\TT\TTTEST /T' 'SET PATH=C:\TT;%PATH%' 'W32RUN TTTEST /T /OFF' \
    'W32RUN DEVPROBE' "${install_drivers[@]}" 'W32RUN GUITEST /T' 'W32RUN PENPROBE /T /C' 'W32RUN CLRPROBE /T /C' 'W32RUN HATCHPRB /T /C' 'W32RUN MSIMGPRB /T /C' 'W32RUN PATHPRB /T /C' 'W32RUN FONTPRB /T /C' 'W32RUN ROTPRB /T /C' 'W32RUN STRINGS /T' 'W32RUN APIPROBE /T /C' 'W32RUN DLLPROB /T' \
    'W32RUN DRUNTEST /T' 'W32RUN SWAPTEST /T' 'W32RUN APMTEST /T' 'W32RUN DBGTEST /T' 'W32RUN EXITPROB /T' 'W32RUN STKPROBE /T' 'W32RUN GDIEND /T' 'W32RUN STRTPROB /T' 'W32RUN CONDOS /T' 'W32RUN DOSPRMPT /T /K' 'W32RUN CONTROL /T' 'W32RUN SHELL /T' 'W32RUN REGEDIT /S REGTEST.REG' \
    'W32RUN REGEDIT /E REGOUT.REG HKEY_LOCAL_MACHINE\Software\win98rw\Imported' 'W32RUN REGTEST /T' 'W32RUN APPTEST /T' \
    'W32RUN C:\FS\FSTEST /T' 'W32RUN COMTEST /T' 'W32RUN REGEDIT /T' 'W32RUN W16TEST /T' 'SET W98RW_SOUND=auto' 'W32RUN SNDTEST /T' \
    'W32RUN DSTEST /T' 'SET W98RW_DSCPU=pentium' 'W32RUN DSTEST /T' 'SET W98RW_DSCPU=' 'W32RUN RECTEST /T' \
    'W32RUN DITEST /T' 'W32RUN DXTEST /T' 'SET W98RW_DDCPU=pentium' 'W32RUN DXTEST /T' 'SET W98RW_DDCPU=' \
    'SET W98RW_VIDEO=640x480x16' 'W32RUN DXTEST /T /W' 'SET W98RW_VIDEO=' \
    'SET W98RW_FPS=3' 'W32RUN DXTEST /T /F' 'SET W98RW_FPS=' \
    'SET W98RW_DISPLAY=W16DISP.DRV' 'W32RUN HALTEST /T' 'W32RUN HALTEST /V' 'W32RUN GLTEST /T' \
    'SET W98RW_DISPLAY=W16BANK.DRV' 'W32RUN HALTEST /T /B /A' \
    'SET W98RW_DISPLAY=W16RECT.DRV' 'W32RUN W16TEST /T /D' 'W32RUN HALTEST /T' 'W32RUN HALTEST /T /2' \
    'W32RUN DISPCHK /T /I' 'W32RUN DISPCHK /T /I' 'W32RUN DISPCHK /T /G' \
    'SET W98RW_DDHAL=0' 'W32RUN HALTEST /T' 'W32RUN DISPCHK /T /D' 'SET W98RW_DDHAL=1' 'W32RUN DISPCHK /T /D' \
    'W32RUN DISPCHK /T /D /32' 'SET W98RW_DDHAL=' \
    'SET W98RW_DISPLAY=W16MODE.DRV' 'W32RUN MODEPROBE /T /S /X' \
    'SET W98RW_DISPLAY=W16HIGH.DRV' 'W32RUN DISPCHK /T /8 /G' 'W32RUN HALTEST /T /G' \
    'SET W98RW_DISPLAY=' 'W32RUN GLTEST /T /N' 'W32RUN GLSOFT /T' 'W32RUN D3DTEST /T' \
    'SET W98RW_D3DSPAN=generic' 'SET W98RW_D3DHAL=1' 'W32RUN D3DTEST /T' 'SET W98RW_D3DHAL=' 'SET W98RW_D3DSPAN=' \
    'W32RUN D3D8TEST /T' 'W32RUN D3D9TEST /T' \
    'SET W98RW_DISPLAY=W16H555.DRV' 'W32RUN D3D8TEST /T' 'W32RUN D3D9TEST /T' 'SET W98RW_DISPLAY=' \
    'W32RUN RMTEST /T' 'W32RUN C:\VIDEO\AVITEST /T' 'W32RUN C:\VIDEO\QZTEST /T' 'W32RUN GDIEND /T /B' 'DONE'
fdconfig='FILES=40'
cp "$fd/boot.img" "$b/floppy.img"

# interactive.img: the start step by step, then the shell (docs/TESTING.md)
disk interactive.img -- '@ECHO OFF' 'W98RW TESTVXD.VXD' 'IF ERRORLEVEL 1 GOTO END' 'V86TEST' 'XMSTEST' 'EMSTEST' 'VCPITEST' 'PICTEST' 'DPMITEST' \
    'VMTEST' 'VXDTEST' 'SBTEST' 'W32RUN DRVINST /L TESTDRV.INF' 'W32RUN SNDTEST' 'W32RUN DSTEST' 'W32RUN SHELL' ':END'
# input.img: DirectInput and the joystick on hardware
disk input.img -- '@ECHO OFF' 'W98RW' 'IF ERRORLEVEL 1 GOTO END' 'W32RUN DITEST' 'W32RUN CONTROL joystick' ':END'

# sound.img: only the sound tests, for QEMU's other sound chips (WSS,
# AC'97), where SBTEST and the rest would fail; the second round makes
# AC'97 play 48 kHz only, so waveOut and DirectSound convert the rate.
# DMTEST plays DirectMusic on the codec (the software synthesizer) and on
# the AdLib (the FM port). Without a chip it plays on the PC speaker:
# W98RW_PCSPKTAP puts the first 0.64 s of each sound's pulse widths
# in the log (QEMU's speaker does not play them; scripts/pcspk2wav.py)
disk sound.img -- "${sound_boot[@]}"
# rec.img: RECTEST /R records QEMU's AC'97 input (a tone fed by
# scripts/test-qemu.sh), the second time with the codec at 48 kHz only
disk rec.img -- '@ECHO OFF' 'W98RW /T TESTVXD.VXD' 'W32RUN RECTEST /T /R' 'SET W98RW_AC97=48' 'W32RUN RECTEST /T /R' 'DONE'
# native.img: WINMM's backend for native 16-bit Windows 98 sound drivers
# (w32/winmm/drv16.c) with the hand-made W16SND.DRV, a "card" that plays
# by the clock, and W16MID.DRV (MIDI output and input and mixer, in C):
# SNDTEST, MIDITEST and DSTEST through them, no sound chip needed; last
# W16MID.DRV as the driver of a card with only a MIDI port (MIDIPORT.INF)
# and DirectSound on DSDRV.VXD, a driver that mixes itself (DSHWTEST)
stage_native
disk native.img -- "${native_boot[@]}"
# video.img: GDI and DirectDraw on our chip driver, with QEMU's Cirrus
# Logic CL-GD5446 (-vga cirrus): as it is, as the older Cirrus chips
# (W98RW_ACCEL=compat: pattern fills, no colour keys), and DirectDraw
# without it (W98RW_DDHAL=0) for the HEL's speed on the same card; first
# KDRVTEST, the kernel's services for chip drivers (with QEMU's edu device);
# OVLTEST with overlays drawn by the CPU (W98RW_DDOVERLAY=soft); last
# DOSPRMPT with the desktop behind a bank window (W98RW_VBEBANK=1)
# Install a display mini-VDD on both disks. ati.img gets the display node
# by default; video.img turns that off (W98RW_VDD_PNP=0).
cp -r "$win" "$tmp/vddwin"
for id in 'PCI\VEN_1013&DEV_00B8' 'PCI\VEN_1002&DEV_5159'; do
    "$b/host/drvinst" /Q /D "$tmp/vddwin" "$root/tests/drivers/VDDTEST.INF" "$id"
done
cp "$tmp/vddwin/SYSTEM.DAT" "$tmp/add/"
disk video.img -- '@ECHO OFF' 'GFXTEST /R /T' 'SET W98RW_VDD_PNP=0' 'W98RW /T TESTVXD.VXD' 'W32RUN KDRVTEST /T' 'W32RUN ACCTEST /T' 'W32RUN GUITEST /T' 'W32RUN STRINGS /T' \
    'W32RUN DXTEST /T' 'W32RUN D3DTEST /T' 'W32RUN C:\VIDEO\AVITEST /T /S' 'SET W98RW_DDOVERLAY=soft' 'W32RUN OVLTEST /T' 'SET W98RW_DDOVERLAY=' \
    'SET W98RW_ACCEL=compat' 'W32RUN GUITEST /T' 'W32RUN STRINGS /T' 'W32RUN DXTEST /T' 'SET W98RW_ACCEL=' 'SET W98RW_DDHAL=0' \
    'W32RUN DXTEST /T' 'SET W98RW_DDHAL=' 'SET W98RW_VBEBANK=1' 'W32RUN DOSPRMPT /T' 'SET W98RW_VBEBANK=' 'DONE'
# ati.img: the Radeon driver on QEMU's ati-vga (rv100), whose VGA BIOS has
# no 8-bit modes, so the desktop starts at 16 bits. Use a 32-bit desktop
# for DISPCHK so that both the change and restore switch depths.
cp "$tmp/vddwin/SYSTEM.DAT" "$b/DISPCHK.EXE" "$tmp/add/"
disk ati.img -- '@ECHO OFF' 'SET W98RW_DDRAW_WC=0' 'W98RW /T TESTVXD.VXD' 'W32RUN DIOCTEST /T' \
    'W32RUN ACCTEST /T' 'SET W98RW_VIDEO=640x480x32' 'W32RUN DISPCHK /T' 'SET W98RW_VIDEO=' 'W32RUN D3DTEST /T' 'DONE'
# dispdrv.img: the display driver of the driver key starts without any
# setting (kernel/dispdrv.c, w32/gdi32/drv.c), on QEMU's standard VGA with
# W16DISP.DRV and TESTVXD.VXD as its mini-VDD; then W98RW_DISPLAY=OFF.
# DISPDRV.STS then says that a start did not finish: the next desktop
# runs on VBE, and so does the next boot (test-qemu.sh boots the disk
# twice). No DOS window here: W16DISP.DRV's screen is ordinary memory,
# which the kernel cannot fence, so the desktop is no display owner.
"$b/host/drvinst" /Q /D "$tmp/vddwin" "$root/tests/drivers/VDDTEST.INF" 'PCI\VEN_1234&DEV_1111'
cp -r "$tmp/vddwin/SYSTEM.DAT" "$tmp/vddwin/SYSTEM" "$tmp/add/"
cp "$b/W16DISP.DRV" "$b/TESTVXD.VXD" "$tmp/add/SYSTEM/"
printf '%s\r\n' 'PCI\VEN_1234&DEV_1111&SUBSYS_11001AF4&REV_02\BUS_00&DEV_02&FUNC_00' 'w16disp.drv' > "$tmp/add/MARK.TXT"
cp "$b/DISPCHK.EXE" "$tmp/add/"
disk dispdrv.img -- '@ECHO OFF' 'W98RW /T' 'IF EXIST C:\DISPDRV.STS GOTO AGAIN' 'W32RUN HALTEST /T' \
    'SET W98RW_DISPLAY=OFF' 'W32RUN DISPCHK /I /T' 'SET W98RW_DISPLAY=' 'COPY C:\MARK.TXT C:\DISPDRV.STS' \
    ':AGAIN' 'W32RUN DISPCHK /I /T' 'DONE'

# The WDM disks: the configuration of the test set with a WDM driver
# installed by DRVINST, NTKERN.VXD, NTOSKRNL.EXE and HAL.DLL in SYSTEM, the
# drivers in SYSTEM32\DRIVERS (docs/WDM.md)
wdmconf() { # INF hardware-id file-it-must-install [INF hardware-id]...
    local w="$tmp/wdmwin" f=$3
    rm -rf "$w"
    cp -r "$win" "$w"
    "$b/host/drvinst" /Q /D "$w" "$src/$1" "$2"
    shift 3
    while (( $# >= 2 )); do
        "$b/host/drvinst" /Q /D "$w" "$src/$1" "$2"
        shift 2
    done
    cp "$b/NTKERN.VXD" "$b/NTOSKRNL.EXE" "$b/HAL.DLL" "$b/PCI.DLL" "$w/SYSTEM/"
    [[ -f "$w/SYSTEM32/DRIVERS/$f" ]] || { echo "the INF did not install $f" >&2; exit 1; }
    cp -r "$w/SYSTEM.INI" "$w/SYSTEM.DAT" "$w/USER.DAT" "$w/SYSTEM" "$w/INF" "$w/SYSTEM32" "$tmp/add/"
}
# wdm.img: TESTWDM.SYS on QEMU's edu device (DevLoader=*NTKERN), WDMTEST
# talks to it. NTKTEST.VXD, a static VxD on NTKERN's VxD services, makes
# the kernel load NTKERN.VXD early. TESTMP.INF installs the test GART
# miniport for QEMU's host bridge (docs/cleanroom/gart.md); QEMU has no
# AGP display adapter, so W98RW_GART=ON asks for it, and GARTTEST uses it
cp "$root/tests/wdm/TESTWDM.INF" "$b/TESTWDM.SYS" "$b/TWFAIL.SYS" "$b/TWDEP.SYS" "$b/TWNO.SYS" "$root/tests/gart/TESTMP.INF" "$b/TESTMP.PCI" "$src/"
wdmconf TESTWDM.INF 'PCI\VEN_1234&DEV_11E8' TESTWDM.SYS TESTMP.INF 'PCI\VEN_8086&DEV_1237'
# and HALTEST /N puts DirectDraw's nonlocal heap of W16AGP.DRV there
disk wdm.img -- '@ECHO OFF' 'SET W98RW_GART=ON' 'W98RW /T NTKTEST.VXD' 'W32RUN WDMTEST /T' 'W32RUN GARTTEST /T' \
    'SET W98RW_DISPLAY=W16AGP.DRV' 'W32RUN HALTEST /N' 'DONE'
# wdmsnd.img: kernel streaming and PortCls on QEMU's AC'97: DRVINST
# installs AC97WDM.INF (AC97WDM.SYS with KS.SYS, PORTCLS.SYS and
# DRMK.SYS); KSTEST plays a tone through the driver's pin, DMKSTEST sends
# timed DirectMusic events through its DirectMusic loop, KSPOS checks a
# WavePci pin's completions and positions on its PciLoop, SNDTEST and
# DSTEST play through WINMM's WDM backend
cp "$root/tests/wdm/AC97WDM.INF" "$b/AC97WDM.SYS" "$b/KS.SYS" "$b/PORTCLS.SYS" "$b/DRMK.SYS" "$src/"
wdmconf AC97WDM.INF 'PCI\VEN_8086&DEV_2415' PORTCLS.SYS
disk wdmsnd.img -- '@ECHO OFF' 'W98RW /T' 'W32RUN KSTEST /T' 'W32RUN DMKSTEST /T' 'W32RUN KSPOS /T /L' 'W32RUN SNDTEST /T' 'W32RUN DSTEST /T' 'W32RUN SNDGAP /T' 'DONE'
# wdmrec.img: the same driver records QEMU's AC'97 input for RECTEST /R
# through WINMM's WDM backend (scripts/test-qemu.sh feeds it a tone)
wdmconf AC97WDM.INF 'PCI\VEN_8086&DEV_2415' PORTCLS.SYS
disk wdmrec.img -- '@ECHO OFF' 'W98RW /T' 'W32RUN RECTEST /T /R' 'DONE'

# usb.img: the USB stack (docs/USB.md) on QEMU's USB controllers with a
# mouse, a keyboard, a flash drive and a serial adapter: USBTEST, then DOS
# on the flash drive's letter (D:, after C:), a directory made and files
# copied both ways, which USBTEST /D checks (and waits for the write)
fdconfig=$'FILES=40\r\nLASTDRIVE=Z'
disk usb.img -- '@ECHO OFF' 'W98RW /T' 'W32RUN USBTEST /T' 'MD D:\DOSDIR' 'COPY C:\DONE.COM D:\DOSDIR' \
    'COPY D:\HELLO.TXT C:\HELLO2.TXT' 'W32RUN USBTEST /T /D' 'DONE'
fdconfig='FILES=40'

# serial.img: the kernel's serial port (docs/SERIAL.md) on QEMU's COM1:
# SERTEST (a line out, an echo through the far end, scripts/serpeer.py),
# the test agent W98AGENT driven from the far end (docs/W98LINK.md) until
# it is told to quit, then SERDOS drives the port from DOS and SERTEST /G
# finds it given up
disk serial.img -- "${serial_boot[@]}"

# build/cd.iso: the disc in the CD-ROM drive of the ifs run, read by the
# kernel's ATAPI driver and ISO 9660 file system (kernel/isofs.c) from DOS
# (CDDOS) and Win32 (CDW32): Joliet names, a Cyrillic directory, a file of
# 49 blocks whose byte i is (i * 7 + 3) & 255.
mkdir -p "$tmp/cd"
printf 'Hello from the CD.\r\n' > "$tmp/cd/text"
printf 'A long name on a CD.\r\n' > "$tmp/cd/long"
printf 'Inside DIR: 0123456789\r\n' > "$tmp/cd/inner"
python3 -c 'import sys; open(sys.argv[1], "wb").write(bytes((i * 7 + 3) & 255 for i in range(100000)))' "$tmp/cd/big"
python3 "$root/scripts/mkiso.py" "$b/cd.iso" W98RW_CD "CDTEST.TXT=$tmp/cd/text" "Long File Name.txt=$tmp/cd/long" \
    "Папка/" "Папка/Inner File.txt=$tmp/cd/inner" "BIG.BIN=$tmp/cd/big"

# ifs.img + build/ifs-disk.img: a file system driver through IFSMgr
# (kernel/ifsmgr.c). IFSTEST.VXD mounts a partition of type 7Fh of the
# second IDE disk, in its own small format (tests/ifstest.c): IFSTEST
# checks ring 0 on C: and there, and VCACHE; IFSW32 the files from Win32,
# IFSDOS from DOS. LFNDOS: long file names for DOS programs (INT 21h
# AX=71xxh) on C: and the CD; FDDOS: on the diskette in A:, next to INT 13h.
disk ifs.img -- '@ECHO OFF' 'W98RW /T IFSTEST.VXD' 'IFSDOS /T' 'W32RUN IFSW32 /T' 'IFSDOS /T /Z' 'CDDOS /T' 'W32RUN CDW32 /T' 'LFNDOS /T' 'FDDOS /T' 'TIMEPRBD /C' 'DONE'
python3 - "$b/ifs-disk.img" <<'PY'
import struct, sys
start, size = 63, 2048
img = bytearray(size * 512)
img[446:462] = bytes([0, 1, 1, 0, 0x7F, 15, 63, 1]) + struct.pack('<II', start, size - start)
img[510:512] = b'\x55\xaa'
dt = ((2026 - 1980) << 9 | 12 << 5 | 5) << 16 | (12 << 11 | 0 << 5)
ents, data, nxt = [], {}, 8
def add(name, alt, attr, parent, body=b''):
    global nxt
    start, cap = (nxt, (len(body) + 511) // 512) if body else (0, 0)
    if body:
        data[nxt] = body
        nxt += cap
    ents.append(struct.pack('<36s13sBBBIII', name.encode(), alt.encode(), attr, parent, cap, start, len(body), dt))
add('IFS VOLUME', '', 0x08, 0)
add('README.TXT', '', 0x20, 0, b'Hello from the IFSTEST file system driver.\r\n')
add('Long File Name.txt', 'LONGFI~1.TXT', 0x20, 0, b'A long name, served by an FSD.\r\n')
add('SUB', '', 0x10, 0)
add('INNER.TXT', '', 0x20, 4, b'Inside SUB: 0123456789\r\n')
p = start * 512
img[p:p + 16] = b'W98RWIFS' + struct.pack('<II', len(ents), nxt)
blob = b''.join(ents)
img[p + 512:p + 512 + len(blob)] = blob
for s, body in data.items():
    img[p + s * 512:p + s * 512 + len(body)] = body
open(sys.argv[1], 'wb').write(img)
PY

# bench.img: boots like a user's machine (no /T, no tests) into the
# desktop shell, whose [Startup] runs W32PROBE /B (scripts/bench.sh), with
# the configuration of the test set
t="$tmp/bench"
mkdir -p "$t/BENCH" "$t/WINDOWS/FONTS"
cp -r "$b/drivers" "$t/DRIVERS"
cp "$b/W98RW.COM" "$b/W98RW.SYS" "$b/W32RUN.COM" "$b/KERNEL32.DLL" "$b/USER32.DLL" \
    "$b/GDI32.DLL" "$b/ADVAPI32.DLL" "$b/MSVCRT.DLL" "$b/SHELL.EXE" \
    "$b/DOSPRMPT.DLL" "$b/FM.EXE" "$root/apps/fm/FM.INI" "$b/W32PROBE.EXE" \
    "$b/SYS1251.FON" "$b/SYS1252.FON" "$b/OEM866.FON" "$b/OEM437.FON" "$win/SYSTEM.INI" "$win/SYSTEM.DAT" "$win/USER.DAT" "$t/"
sed 's/^\[Startup\]/[Startup]\r\nProbe=W32PROBE.EXE \/B \/D\r/' "$b/SHELL.INI" > "$t/SHELL.INI"
grep -q 'W32PROBE' "$t/SHELL.INI" || { echo 'SHELL.INI has no [Startup]' >&2; exit 1; }
# TrueType as on the system disk: W98TTF.DLL next to GDI32.DLL, the fonts in
# C:\WINDOWS\FONTS (found there without a Fonts key), system text in
# TrueType (the default)
cp "$b/W98TTF.DLL" "$t/"
cp "$b"/ttf/*.TTF "$t/WINDOWS/FONTS/"
# the folder the probe starts FM.EXE in: the same two files as on Windows 98
cp "$b/FM.EXE" "$root/apps/fm/FM.INI" "$t/BENCH/"
printf 'FILES=40\r\nSHELL=C:\\COMMAND.COM C:\\ /E:512 /P\r\n' > "$t/FDCONFIG.SYS"
printf '@ECHO OFF\r\nW98RW\r\nW32RUN SHELL\r\n' > "$t/AUTOEXEC.BAT"
# DISKBG needs room for six 2 MiB reads plus the 4 MiB and 2 MiB files.
# Keep the regular desktop benchmark's disk geometry unchanged.
mkdisk_from "$b/bench.img" "$t" W98RW-HD "${BENCH_EXTRA_MIB:-16}"

# the sizes, and the geometry 86Box asks for (16 heads, 63 sectors)
for f in test interactive input sound rec native video ati wdm wdmsnd wdmrec usb serial ifs bench; do
    n=$(stat -c %s "$b/$f.img")
    echo "$f.img: $(( n >> 20 )) MiB, $(( n / 516096 )) cylinders x 16 x 63"
done
