#!/usr/bin/env bash
# Makes boot floppies from the FreeDOS base, and a hard disk:
#   build/test.img        (2.88 MB) AUTOEXEC runs W98RW /T and the tests with
#                         /T (QEMU only, with a Sound Blaster 16: BLASTER is set)
#   build/interactive.img (2.88 MB) AUTOEXEC runs W98RW and V86TEST, then the
#                         FreeCOM prompt keeps running inside VM 1 (QEMU, 86Box;
#                         real hardware boots build/system.img, scripts/mksystem.sh)
#   build/sound.img       (2.88 MB) W98RW /T, SNDTEST, DSTEST, RECTEST and DMTEST only,
#                         for QEMU with other sound chips (WSS, AC'97)
#   build/rec.img         (2.88 MB) W98RW /T and RECTEST /R: recording from
#                         QEMU's AC'97 input
#   build/input.img       (2.88 MB) W98RW, then DITEST showing the keyboard,
#                         the mouse and the joystick live, and the control
#                         panel's game controllers page (86Box)
#   build/video.img       (2.88 MB) GUITEST, DXTEST and D3DTEST on QEMU's
#                         Cirrus Logic card, with our chip driver
#   build/ati.img         (2.88 MB) ACCTEST and D3DTEST on QEMU's ATI
#                         Radeon (ati-vga rv100), with our chip driver
#   build/native.img      (2.88 MB) SNDTEST and DSTEST through a native 16-bit
#                         sound driver (the hand-made W16SND.DRV)
#   build/wdm.img         (1.44 MB) the WDM layer: TESTWDM.SYS on QEMU's edu
#                         device and WDMTEST talking to it
#   build/wdmsnd.img      (2.88 MB) kernel streaming: AC97WDM.SYS with KSTEST,
#                         SNDTEST and DSTEST on QEMU's AC'97
#   build/wdmrec.img      (2.88 MB) the same driver, RECTEST /R recording
#   build/usb.img         (1.44 MB) the USB stack: USBTEST with QEMU's USB
#                         mouse, keyboard, flash drive and serial adapter
#   build/bench.img       starts DOS, then W98RW and the desktop shell from
#   build/bench-hd.img    this IDE disk, with W32PROBE /B in the shell's
#                         [Startup] (scripts/bench.sh, docs/BENCH.md)
#   build/hd.img          16 MiB IDE disk, one FAT16 partition (C:) with
#                         HDTEST.COM and HDTEST.TXT; test.img runs C:\HDTEST
#                         once the kernel is up (scripts/test-qemu.sh attaches it)
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$root/scripts/cpu.sh"
fd="$root/build/freedos"
tests=("$b/SYS1251.FON" "$b/SYS1252.FON" "$b/OEM866.FON" "$b/OEM437.FON" "$b/NLSTEST.EXE" "$b/WINMM.DLL" "$b/SNDTEST.EXE" "$b/DSOUND.DLL" "$b/DSTEST.EXE" "$b/RECTEST.EXE" "$b/DINPUT.DLL" "$b/DINPUT8.DLL" "$b/DITEST.EXE" "$b/W16HOST.DLL" "$b/W16TEST.EXE" "$b/W16TEST.DRV" "$b/ADVAPI32.DLL" "$b/REGEDIT.EXE" "$b/REGTEST.EXE" "$root/tests/registry/REGTEST.REG" "$b/SHELL.EXE" "$b/SHELL.INI" "$b/CONTROL.EXE" "$b/DRVINST.EXE" "$root/tests/drivers/TESTDRV.INF" "$b/W32RUN.COM" "$b/KERNEL32.DLL" "$b/W32TEST.EXE" "$b/W32TDLL.DLL" "$b/W32TDL2.DLL" "$b/CONTEST.EXE" "$b/MSVCRT.DLL" "$b/CRTTEST.EXE" "$b/GDI32.DLL" "$b/USER32.DLL" "$b/GUITEST.EXE" "$b/DRUNTEST.EXE" "$b/DDRAW.DLL" "$b/DXTEST.EXE" "$b/D3DIM.DLL" "$b/D3DTEST.EXE" "$b/COMCTL32.DLL" "$b/COMDLG32.DLL" "$b/SHELL32.DLL" "$b/OLE32.DLL" "$b/VERSION.DLL" "$b/WSOCK32.DLL" "$b/WINSPOOL.DRV" "$b/APPTEST.EXE" "$b/DOSPRMPT.EXE" "$b/DOSPRMPT.DLL" "$b/V86TEST.COM" "$b/XMSTEST.COM" "$b/PICTEST.COM" "$b/DPMITEST.COM" "$b/VMTEST.COM" "$b/DOSWTEST.COM" "$b/MOUSTEST.COM" "$b/GFXTEST.COM" "$b/VXDTEST.COM" "$b/SBTEST.COM" "$b/TESTVXD.VXD" "$b/DIOCTEST.EXE" "$b/DIOCTEST.VXD")
tests+=("$b/W16THAL.DLL" "$b/W16DISP.DRV" "$b/HALTEST.EXE")       # the test drivers' DirectDraw HAL (DX-10)
for f in "$b/W16SND.DRV" "$b/W32PROBE.EXE" "$b/HDTEST.COM" "$b/CONTROL.EXE" "$b/host/drvinst" "$fd/boot.img" "$fd/KERNEL.SYS" "$fd/COMMAND.COM" "$b/W98RW.COM" "$b/W98RW.SYS" "$b/DONE.COM" "$b/NEWVM.COM" "${tests[@]}"; do
    [[ -f "$f" ]] || { echo "Missing $f" >&2; exit 1; }
done
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

# The Windows directory's configuration, made the way a user makes it:
# DRVINST installs TESTDRV.INF (TESTVXD.VXD as the driver of the Sound
# Blaster node) into SYSTEM.INI and the base registry (SYSTEM.DAT and
# USER.DAT from tests/registry/base.reg), DIRECTX.INF the DirectX
# version and COM classes, SHDOCVW.INF the WebBrowser control and
# SETTINGS.INF a win98rw setting the kernel must find (docs/SETTINGS.md).
win="$tmp/win"; src="$tmp/src"
mkdir -p "$win" "$src"
cp "$root/tests/drivers/TESTDRV.INF" "$src/TESTDRV.INF"
cp "$b/TESTVXD.VXD" "$src/TESTVXD.VXD"
printf '[boot]\r\nshell=COMMAND.COM\r\n\r\n[386Enh]\r\n' > "$win/SYSTEM.INI"
cp "$b/SYSTEM.DAT" "$b/USER.DAT" "$win/"
"$b/host/drvinst" /Q /D "$win" "$src/TESTDRV.INF" '*PNPB003'
"$b/host/drvinst" /Q /D "$win" /S DefaultInstall "$root/w32/directx/DIRECTX.INF"
"$b/host/drvinst" /Q /D "$win" /S DefaultInstall "$root/w32/shdocvw/SHDOCVW.INF"
"$b/host/drvinst" /Q /D "$win" /S DefaultInstall "$root/tests/registry/SETTINGS.INF"
config=("$win/SYSTEM.INI" "$win/SYSTEM.DAT" "$win/USER.DAT")

# test.img holds all the tests. interactive.img goes without the files
# only the automatic tests use (it was a 1.44 MB floppy for the notebooks
# until the system disk, build/system.img, took that role; now it is a
# 2.88 MB one for QEMU and 86Box, and the list below can shrink). Its registry is Russian (1251/866), so it
# takes the 1251 and 866 fonts only (GDI32 falls back to them on another
# code page; they hold ASCII too). CONTEST and DOSWTEST do not depend on
# the hardware, so the automatic tests cover them. Direct3D (D3DIM.DLL,
# D3DTEST) does not fit on it any more: the test run's hard disk has it
# (as video, MSVFW32 to AVITEST, see below), and the DLLs
# that Winamp and IrfanView need (COMCTL32 ... WINSPOOL.DRV) with APPTEST,
# and DirectInput (DINPUT, DINPUT8, DITEST). W32TEST and GUITEST went
# there too when the system DLLs outgrew the floppy: run them from a
# disk of your own (docs/TESTING.md).
testonly=("$b/DXTEST.EXE" "$b/W32TDLL.DLL" "$b/W32TDL2.DLL" "$b/SYS1252.FON" "$b/OEM437.FON" "$b/CRTTEST.EXE" "$b/NLSTEST.EXE" "$b/W16HOST.DLL" "$b/W16TEST.EXE" "$b/W16TEST.DRV" "$b/REGTEST.EXE" "$root/tests/registry/REGTEST.REG" "$b/CONTEST.EXE" "$b/DOSWTEST.COM" "$b/MOUSTEST.COM" "$b/GFXTEST.COM" "$b/D3DIM.DLL" "$b/D3DTEST.EXE" "$b/COMCTL32.DLL" "$b/COMDLG32.DLL" "$b/SHELL32.DLL" "$b/OLE32.DLL" "$b/VERSION.DLL" "$b/WSOCK32.DLL" "$b/WINSPOOL.DRV" "$b/APPTEST.EXE" "$b/DINPUT.DLL" "$b/DINPUT8.DLL" "$b/DITEST.EXE" "$b/W32TEST.EXE" "$b/GUITEST.EXE" "$b/RECTEST.EXE")
# Direct3D (D3DIM.DLL, D3DTEST) runs from the test run's IDE disk, in
# C:\D3D, with a copy of D3DIM.DLL beside D3D8, D3D9 and D3DRM, which use
# it (see below): test.img keeps room for the registry hive REGTEST writes
# DirectInput (DITEST with DINPUT and DINPUT8) the same way, in C:\DI
hdonly=("$b/D3DIM.DLL" "$b/D3DTEST.EXE" "$b/DINPUT.DLL" "$b/DINPUT8.DLL" "$b/DITEST.EXE" "$b/CRTTEST.EXE" "$b/APPTEST.EXE")
testonly+=("$b/W16THAL.DLL" "$b/W16DISP.DRV" "$b/HALTEST.EXE" "$b/DIOCTEST.EXE" "$b/DIOCTEST.VXD")
dd if="$fd/boot.img" of="$tmp/BOOT.BIN" bs=512 count=1 status=none
# 2.88 MB floppies (QEMU and 86Box take them; real hardware boots the
# system disk, build/system.img): FreeDOS's boot sector from its 1.44 MB
# image with a 2.88 MB BPB, then KERNEL.SYS as the first file
big=(test.img interactive.img input.img video.img ati.img native.img wdmsnd.img wdmrec.img sound.img rec.img)
mk() { # image autoexec-lines...  (files: $only if set, else the tests)
    local img=$1; shift
    local files=("${tests[@]}")
    if [[ ${#only[@]} -gt 0 ]]; then
        files=("${only[@]}")
    elif [[ $img != */test.img ]]; then
        files=()
        for f in "${tests[@]}"; do [[ " ${testonly[*]} " == *" $f "* ]] || files+=("$f"); done
    else
        files=()
        for f in "${tests[@]}"; do [[ " ${hdonly[*]} " == *" $f "* ]] || files+=("$f"); done
    fi
    if [[ " ${big[*]} " == *" ${img##*/} "* ]]; then
        rm -f "$img"
        mformat -C -i "$img" -f 2880 -B "$tmp/BOOT.BIN" ::
        mcopy -i "$img" "$fd/KERNEL.SYS" ::/
    else
        cp "$fd/boot.img" "$img"
        for f in TEST.COM RESULT.TXT FDCONFIG.SYS; do mdel -i "$img" "::/$f" 2>/dev/null || true; done
    fi
    printf 'FILES=40\r\nSHELL=A:\\COMMAND.COM A:\\ /E:512 /P\r\n' > "$tmp/FDCONFIG.SYS"
    : > "$tmp/AUTOEXEC.BAT"
    for l in "$@"; do printf '%s\r\n' "$l" >> "$tmp/AUTOEXEC.BAT"; done
    mcopy -o -i "$img" "$tmp/FDCONFIG.SYS" "$tmp/AUTOEXEC.BAT" "$fd/COMMAND.COM" \
        "$b/W98RW.COM" "$b/W98RW.SYS" "${files[@]}" "${config[@]}" ::/ ||
        { echo "${img##*/} does not fit" >&2; exit 1; }
    mcopy -o -s -i "$img" "$win/SYSTEM" "$win/INF" ::/ ||
        { echo "${img##*/} does not fit" >&2; exit 1; }
}
only=()
mk "$b/test.img" '@ECHO OFF' 'SET BLASTER=A220 I5 D1 H5 P330 T6' 'SET W98RW_IDEDMA=ON' 'W98RW /T TESTVXD.VXD' 'V86TEST /T' 'C:\HDTEST /T' 'XMSTEST /T' 'PICTEST /T' 'DPMITEST /T' 'DPMITEST /T /B' 'DPMITEST /T /K' 'VMTEST /T' 'DOSWTEST /T' 'VXDTEST /T' 'SBTEST /T' 'SBTEST /T /V' 'W32RUN W32TEST /T' 'W32RUN DIOCTEST /T' 'W32RUN CONTEST /T' 'W32RUN C:\CRT\CRTTEST /T' 'W32RUN NLSTEST /T' 'W32RUN C:\TT\TTTEST /T' 'W32RUN C:\TT\TTTEST /T /OFF' 'W32RUN DRVINST /T /Q TESTDRV.INF ROOT\W98RW0001' 'W32RUN DRVINST /T /Q /F /A C:\PACK' 'W32RUN GUITEST /T' 'W32RUN DRUNTEST /T' 'W32RUN DOSPRMPT /T' 'W32RUN CONTROL /T' 'W32RUN SHELL /T' 'W32RUN REGEDIT /S REGTEST.REG' 'W32RUN REGEDIT /E REGOUT.REG HKEY_LOCAL_MACHINE\Software\win98rw\Imported' 'W32RUN REGTEST /T' 'W32RUN C:\APP\APPTEST /T' 'W32RUN C:\FS\FSTEST /T' 'W32RUN C:\COM\COMTEST /T' 'W32RUN REGEDIT /T' 'W32RUN W16TEST /T' 'W32RUN SNDTEST /T' 'W32RUN DSTEST /T' 'SET W98RW_DSCPU=pentium' 'W32RUN DSTEST /T' 'SET W98RW_DSCPU=' 'W32RUN RECTEST /T' 'W32RUN C:\DI\DITEST /T' 'W32RUN DXTEST /T' 'SET W98RW_DDCPU=pentium' 'W32RUN DXTEST /T' 'SET W98RW_DDCPU=' 'SET W98RW_DISPLAY=W16DISP.DRV' 'W32RUN HALTEST /T' 'SET W98RW_DISPLAY=' 'W32RUN C:\D3D\D3DTEST /T' 'SET W98RW_D3DSPAN=generic' 'W32RUN C:\D3D\D3DTEST /T' 'SET W98RW_D3DSPAN=' 'W32RUN C:\D3D8\D3D8TEST /T' 'W32RUN C:\D3D9\D3D9TEST /T' 'W32RUN C:\RM\RMTEST /T' 'W32RUN C:\VIDEO\AVITEST /T' 'W32RUN C:\VIDEO\QZTEST /T' 'DONE'
mcopy -o -i "$b/test.img" "$b/DONE.COM" ::/
# an IOS driver where IOS looks for them, SYSTEM\IOSUBSYS (IOSTEST.VXD)
mmd -i "$b/test.img" ::/SYSTEM/IOSUBSYS 2>/dev/null || true
mcopy -o -i "$b/test.img" "$b/IOSTEST.VXD" ::/SYSTEM/IOSUBSYS/
# The hard disk: an MBR with one FAT16 partition from sector 63, CHS fields
# for the 16 heads x 63 sectors geometry the BIOS reports for it (so
# FreeDOS takes the partition as it is), formatted by mkfs.fat.
hd="$b/hd.img"
rm -f "$hd"
truncate -s 16M "$hd"
python3 - "$hd" <<'PY'
import struct, sys
heads, spt = 16, 63
def chs(lba):
    c, r = divmod(lba, heads * spt)
    h, s = divmod(r, spt)
    return bytes([h, ((c >> 2) & 0xC0) | (s + 1), c & 0xFF])
size = 16 << 11                         # sectors
start, count = 63, size - 63
entry = bytes([0x80]) + chs(start) + bytes([0x04]) + chs(start + count - 1) + struct.pack('<II', start, count)
with open(sys.argv[1], 'r+b') as f:
    f.seek(446); f.write(entry)
    f.seek(510); f.write(b'\x55\xaa')
PY
mkfs.fat -F 16 -n W98RW-HD -g 16/63 -h 63 --offset 63 "$hd" $(( (16 << 10) - 63 / 2 - 1 )) >/dev/null
printf 'win98rw hard disk test\r\n' > "$tmp/HDTEST.TXT"
mcopy -o -i "$hd@@32256" "$b/HDTEST.COM" "$tmp/HDTEST.TXT" ::/
mk "$b/interactive.img" '@ECHO OFF' 'W98RW TESTVXD.VXD' 'IF ERRORLEVEL 1 GOTO END' 'V86TEST' 'XMSTEST' 'PICTEST' 'DPMITEST' 'VMTEST' 'VXDTEST' 'SBTEST' 'W32RUN DRVINST /L TESTDRV.INF' 'W32RUN SNDTEST' 'W32RUN DSTEST' 'W32RUN SHELL' ':END'
mcopy -o -i "$b/interactive.img" "$b/NEWVM.COM" "$b/FM.EXE" "$root/apps/fm/FM.INI" ::/ ||
    { echo "interactive.img does not fit" >&2; exit 1; }
# sound.img: only the sound tests, for QEMU's other sound chips (WSS,
# AC'97), where SBTEST and the rest would fail; the second round makes
# AC'97 play 48 kHz only, so waveOut and DirectSound convert the rate.
# DMTEST plays DirectMusic on the codec (the software synthesizer) and on
# the AdLib (the FM port). Without a chip it plays on the PC speaker:
# W98RW_PCSPKTAP puts the first half second of each sound's pulse widths
# in the log (QEMU's speaker does not play them; scripts/pcspk2wav.py)
only=("$b/W32RUN.COM" "$b/KERNEL32.DLL" "$b/WINMM.DLL" "$b/DSOUND.DLL" "$b/SNDTEST.EXE" "$b/DSTEST.EXE" "$b/RECTEST.EXE" "$b/TESTVXD.VXD"
      "$b/ADVAPI32.DLL" "$b/OLE32.DLL" "$b/USER32.DLL" "$b/GDI32.DLL" "$b/DMUSIC.DLL" "$b/DMSYNTH.DLL" "$b/DMIME.DLL" "$b/DMLOADER.DLL" "$b/DMTEST.EXE")
mk "$b/sound.img" '@ECHO OFF' 'SET W98RW_PCSPKTAP=9000' 'W98RW /T /H TESTVXD.VXD' 'W32RUN SNDTEST /T' 'W32RUN DSTEST /T' 'W32RUN DMTEST /T' 'W32RUN RECTEST /T' 'SET W98RW_AC97=48' 'W32RUN SNDTEST /T' 'W32RUN DSTEST /T' 'W32RUN RECTEST /T' 'DONE'
mcopy -o -i "$b/sound.img" "$b/DONE.COM" ::/
# rec.img: RECTEST /R records QEMU's AC'97 input (a tone fed by
# scripts/test-qemu.sh), the second time with the codec at 48 kHz only
mk "$b/rec.img" '@ECHO OFF' 'W98RW /T TESTVXD.VXD' 'W32RUN RECTEST /T /R' 'SET W98RW_AC97=48' 'W32RUN RECTEST /T /R' 'DONE'
mcopy -o -i "$b/rec.img" "$b/DONE.COM" ::/
# input.img: DirectInput and the joystick on hardware (DITEST and its DLLs
# do not fit on interactive.img)
only=("$b/W32RUN.COM" "$b/KERNEL32.DLL" "$b/USER32.DLL" "$b/GDI32.DLL" "$b/ADVAPI32.DLL" "$b/MSVCRT.DLL"
      "$b/SYS1251.FON" "$b/OEM866.FON" "$b/WINMM.DLL" "$b/DINPUT.DLL" "$b/DINPUT8.DLL" "$b/DITEST.EXE" "$b/CONTROL.EXE")
mk "$b/input.img" '@ECHO OFF' 'W98RW' 'IF ERRORLEVEL 1 GOTO END' 'W32RUN DITEST' 'W32RUN CONTROL joystick' ':END'
# video.img: GDI and DirectDraw on our chip driver, with QEMU's Cirrus
# Logic CL-GD5446 (-vga cirrus): as it is, as the older Cirrus chips
# (W98RW_ACCEL=compat: pattern fills, no colour keys), and DirectDraw
# without it (W98RW_DDHAL=0) for the HEL's speed on the same card; first
# KDRVTEST, the kernel's services for chip drivers (with QEMU's edu device);
# OVLTEST with overlays drawn by the CPU (W98RW_DDOVERLAY=soft)
only=("$b/W32RUN.COM" "$b/KERNEL32.DLL" "$b/USER32.DLL" "$b/GDI32.DLL" "$b/ADVAPI32.DLL" "$b/SYS1251.FON" "$b/SYS1252.FON" "$b/OEM866.FON" "$b/OEM437.FON" "$b/GUITEST.EXE" "$b/DDRAW.DLL" "$b/DXTEST.EXE" "$b/D3DIM.DLL" "$b/D3DTEST.EXE" "$b/KDRVTEST.EXE" "$b/ACCTEST.EXE" "$b/OVLTEST.EXE" "$b/TESTVXD.VXD")
mk "$b/video.img" '@ECHO OFF' 'W98RW /T TESTVXD.VXD' 'W32RUN KDRVTEST /T' 'W32RUN ACCTEST /T' 'W32RUN GUITEST /T' 'W32RUN DXTEST /T' 'W32RUN D3DTEST /T' 'SET W98RW_DDOVERLAY=soft' 'W32RUN OVLTEST /T' 'SET W98RW_DDOVERLAY=' 'SET W98RW_ACCEL=compat' 'W32RUN GUITEST /T' 'W32RUN DXTEST /T' 'SET W98RW_ACCEL=' 'SET W98RW_DDHAL=0' 'W32RUN DXTEST /T' 'SET W98RW_DDHAL=' 'DONE'
mcopy -o -i "$b/video.img" "$b/DONE.COM" ::/
# ati.img: the Radeon driver on QEMU's ati-vga (rv100), whose VGA BIOS has
# no 8-bit modes, so the desktop starts at 16 bits: ACCTEST and D3DTEST
only=("$b/W32RUN.COM" "$b/KERNEL32.DLL" "$b/USER32.DLL" "$b/GDI32.DLL" "$b/ADVAPI32.DLL" "$b/SYS1251.FON" "$b/SYS1252.FON" "$b/OEM866.FON" "$b/OEM437.FON" "$b/DDRAW.DLL" "$b/D3DIM.DLL" "$b/D3DTEST.EXE" "$b/ACCTEST.EXE" "$b/TESTVXD.VXD")
mk "$b/ati.img" '@ECHO OFF' 'W98RW /T TESTVXD.VXD' 'W32RUN ACCTEST /T' 'W32RUN D3DTEST /T' 'DONE'
mcopy -o -i "$b/ati.img" "$b/DONE.COM" ::/
# wdm.img: the WDM layer (docs/WDM.md) with QEMU's edu device: DRVINST
# installs TESTWDM.INF into a registry of its own (DevLoader=*NTKERN,
# TESTWDM.SYS in SYSTEM32\DRIVERS), NTKERN.VXD, NTOSKRNL.EXE and HAL.DLL
# are in SYSTEM; WDMTEST talks to the driver. NTKTEST.VXD, a static VxD
# on NTKERN's VxD services, makes the kernel load NTKERN.VXD early
win0=$win config0=("${config[@]}")
win="$tmp/wdmwin"
cp -r "$win0" "$win"
cp "$root/tests/wdm/TESTWDM.INF" "$b/TESTWDM.SYS" "$src/"
"$b/host/drvinst" /Q /D "$win" "$src/TESTWDM.INF" 'PCI\VEN_1234&DEV_11E8'
cp "$b/NTKERN.VXD" "$b/NTOSKRNL.EXE" "$b/HAL.DLL" "$win/SYSTEM/"
[[ -f "$win/SYSTEM32/DRIVERS/TESTWDM.SYS" ]] || { echo 'TESTWDM.INF did not install TESTWDM.SYS' >&2; exit 1; }
config=("$win/SYSTEM.INI" "$win/SYSTEM.DAT" "$win/USER.DAT")
# native.img: WINMM's backend for native 16-bit Windows 98 sound drivers
# (w32/winmm/drv16.c) with the hand-made W16SND.DRV, a "card" that plays
# by the clock: SNDTEST and DSTEST through it, no sound chip needed
only=("$b/W32RUN.COM" "$b/KERNEL32.DLL" "$b/WINMM.DLL" "$b/DSOUND.DLL" "$b/SNDTEST.EXE" "$b/DSTEST.EXE" "$b/ADVAPI32.DLL"
      "$b/USER32.DLL" "$b/GDI32.DLL" "$b/W16HOST.DLL" "$b/W16SND.DRV")
mk "$b/native.img" '@ECHO OFF' 'W98RW /T' 'SET W98RW_SOUND=native' 'SET W98RW_DRV16=W16SND.DRV' 'W32RUN SNDTEST /T' 'W32RUN DSTEST /T' 'DONE'
mcopy -o -i "$b/native.img" "$b/DONE.COM" ::/
only=("$b/W32RUN.COM" "$b/KERNEL32.DLL" "$b/USER32.DLL" "$b/GDI32.DLL" "$b/ADVAPI32.DLL" "$b/SYS1252.FON" "$b/OEM437.FON" "$b/WDMTEST.EXE" "$b/NTKTEST.VXD")
mk "$b/wdm.img" '@ECHO OFF' 'W98RW /T NTKTEST.VXD' 'W32RUN WDMTEST /T' 'DONE'
mcopy -o -s -i "$b/wdm.img" "$win/SYSTEM32" ::/
mcopy -o -i "$b/wdm.img" "$b/DONE.COM" ::/
win=$win0 config=("${config0[@]}")
only=()
# wdmsnd.img: kernel streaming and PortCls (docs/WDM.md) on QEMU's AC'97:
# DRVINST installs AC97WDM.INF (AC97WDM.SYS with KS.SYS, PORTCLS.SYS and
# DRMK.SYS); KSTEST plays a tone through the driver's pin
win="$tmp/wdmsndwin"
cp -r "$win0" "$win"
cp "$root/tests/wdm/AC97WDM.INF" "$b/AC97WDM.SYS" "$b/KS.SYS" "$b/PORTCLS.SYS" "$b/DRMK.SYS" "$src/"
"$b/host/drvinst" /Q /D "$win" "$src/AC97WDM.INF" 'PCI\VEN_8086&DEV_2415'
cp "$b/NTKERN.VXD" "$b/NTOSKRNL.EXE" "$b/HAL.DLL" "$win/SYSTEM/"
[[ -f "$win/SYSTEM32/DRIVERS/PORTCLS.SYS" ]] || { echo 'AC97WDM.INF did not install PORTCLS.SYS' >&2; exit 1; }
config=("$win/SYSTEM.INI" "$win/SYSTEM.DAT" "$win/USER.DAT")
only=("$b/W32RUN.COM" "$b/KERNEL32.DLL" "$b/USER32.DLL" "$b/GDI32.DLL" "$b/ADVAPI32.DLL" "$b/SYS1252.FON" "$b/OEM437.FON" "$b/SETUPAPI.DLL" "$b/KSUSER.DLL" "$b/KSTEST.EXE"
      "$b/WINMM.DLL" "$b/DSOUND.DLL" "$b/SNDTEST.EXE" "$b/DSTEST.EXE")
mk "$b/wdmsnd.img" '@ECHO OFF' 'W98RW /T' 'W32RUN KSTEST /T' 'W32RUN SNDTEST /T' 'W32RUN DSTEST /T' 'DONE'
mcopy -o -s -i "$b/wdmsnd.img" "$win/SYSTEM32" ::/ ||
    { echo "wdmsnd.img does not fit" >&2; exit 1; }
mcopy -o -i "$b/wdmsnd.img" "$b/DONE.COM" ::/
# wdmrec.img: the same driver records QEMU's AC'97 input for RECTEST /R
# through WINMM's WDM backend (scripts/test-qemu.sh feeds it a tone)
rec=()
for f in "${only[@]}"; do case ${f##*/} in KSTEST.EXE|SNDTEST.EXE|DSTEST.EXE) ;; *) rec+=("$f") ;; esac; done
only=("${rec[@]}" "$b/RECTEST.EXE")
mk "$b/wdmrec.img" '@ECHO OFF' 'W98RW /T' 'W32RUN RECTEST /T /R' 'DONE'
mcopy -o -s -i "$b/wdmrec.img" "$win/SYSTEM32" ::/ ||
    { echo "wdmrec.img does not fit" >&2; exit 1; }
mcopy -o -i "$b/wdmrec.img" "$b/DONE.COM" ::/
win=$win0 config=("${config0[@]}")
# usb.img: the USB stack (docs/USB.md) on QEMU's USB controllers with a
# mouse, a keyboard, a flash drive and a serial adapter: USBTEST, then DOS
# on the flash drive's letter (D:, after the IDE disk), a directory made and
# files copied both ways, which USBTEST /D checks (and waits for the write)
only=("$b/W32RUN.COM" "$b/KERNEL32.DLL" "$b/USER32.DLL" "$b/GDI32.DLL" "$b/ADVAPI32.DLL" "$b/SYS1252.FON" "$b/OEM437.FON" "$b/USBTEST.EXE")
mk "$b/usb.img" '@ECHO OFF' 'W98RW /T' 'W32RUN USBTEST /T' 'MD D:\DOSDIR' 'COPY A:\DONE.COM D:\DOSDIR' \
    'COPY D:\HELLO.TXT A:\HELLO2.TXT' 'W32RUN USBTEST /T /D' 'DONE'
mcopy -o -i "$b/usb.img" "$b/DONE.COM" ::/
printf 'FILES=40\r\nLASTDRIVE=Z\r\nSHELL=A:\\COMMAND.COM A:\\ /E:512 /P\r\n' > "$tmp/FDCONFIG.SYS"
mcopy -o -i "$b/usb.img" "$tmp/FDCONFIG.SYS" ::/
only=()

# build/bench.img + build/bench-hd.img: boot like a user's machine (no
# /T, no tests) into the desktop shell, whose [Startup] runs W32PROBE /B
# (scripts/bench.sh). The floppy only starts DOS; win98rw and the programs
# are on an IDE disk (C:), as Windows 98 is when it is measured.
cp "$fd/boot.img" "$b/bench.img"
for f in TEST.COM RESULT.TXT FDCONFIG.SYS; do mdel -i "$b/bench.img" "::/$f" 2>/dev/null || true; done
printf 'FILES=40\r\nSHELL=A:\\COMMAND.COM A:\\ /E:512 /P\r\n' > "$tmp/FDCONFIG.SYS"
printf '@ECHO OFF\r\nC:\r\nW98RW\r\nW32RUN SHELL\r\n' > "$tmp/AUTOEXEC.BAT"
mcopy -o -i "$b/bench.img" "$tmp/FDCONFIG.SYS" "$tmp/AUTOEXEC.BAT" "$fd/COMMAND.COM" ::/
sed 's/^\[Startup\]/[Startup]\r\nProbe=W32PROBE.EXE \/B \/D\r/' "$b/SHELL.INI" > "$tmp/SHELL.INI"
grep -q 'W32PROBE' "$tmp/SHELL.INI" || { echo 'SHELL.INI has no [Startup]' >&2; exit 1; }
cp "$hd" "$b/bench-hd.img"
mdel -i "$b/bench-hd.img@@32256" ::/HDTEST.COM ::/HDTEST.TXT 2>/dev/null || true
mcopy -o -i "$b/bench-hd.img@@32256" \
    "$b/W98RW.COM" "$b/W98RW.SYS" "$b/W32RUN.COM" "$b/KERNEL32.DLL" "$b/USER32.DLL" \
    "$b/GDI32.DLL" "$b/ADVAPI32.DLL" "$b/MSVCRT.DLL" "$b/SHELL.EXE" "$tmp/SHELL.INI" \
    "$b/DOSPRMPT.DLL" "$b/FM.EXE" "$root/apps/fm/FM.INI" "$b/W32PROBE.EXE" \
    "$b/SYS1251.FON" "$b/SYS1252.FON" "$b/OEM866.FON" "$b/OEM437.FON" "${config[@]}" ::/
# TrueType as on the system disk: W98TTF.DLL next to GDI32.DLL, the fonts in
# C:\WINDOWS\FONTS (found there without a Fonts key), system text in
# TrueType (the default)
mcopy -o -i "$b/bench-hd.img@@32256" "$b/W98TTF.DLL" ::/
mmd -i "$b/bench-hd.img@@32256" ::/WINDOWS ::/WINDOWS/FONTS
mcopy -o -i "$b/bench-hd.img@@32256" "$b"/ttf/*.TTF ::/WINDOWS/FONTS/
# the folder the probe starts FM.EXE in: the same two files as on Windows 98
mmd -i "$b/bench-hd.img@@32256" ::/BENCH
mcopy -o -i "$b/bench-hd.img@@32256" "$b/FM.EXE" "$root/apps/fm/FM.INI" ::/BENCH/
# Direct3D Retained Mode (D3DRM.DLL, D3DXOF.DLL, RMTEST) is too big for
# test.img: it goes on the test hard disk, in C:\RM, after bench-hd.img is
# made from it, so the bench disk stays the same
mmd -i "$hd@@32256" ::/RM
mcopy -o -i "$hd@@32256" "$b/D3DRM.DLL" "$b/D3DXOF.DLL" "$b/D3DIM.DLL" "$b/RMTEST.EXE" ::/RM/
# TrueType (TTTEST adds the fonts next to it and removes them again)
mmd -i "$hd@@32256" ::/TT
mcopy -o -i "$hd@@32256" "$b/TTTEST.EXE" "$b/W98TTF.DLL" "$b/ttf/LSANS.TTF" "$b/ttf/LSANSB.TTF" "$b/ttf/LSANSI.TTF" \
    "$b/ttf/LSANSBI.TTF" "$b/ttf/LSERIF.TTF" "$b/ttf/LMONO.TTF" ::/TT/
# Direct3D (D3DIM.DLL with D3DTEST) the same way, in C:\D3D
mmd -i "$hd@@32256" ::/D3D
mcopy -o -i "$hd@@32256" "$b/D3DIM.DLL" "$b/D3DTEST.EXE" ::/D3D/

# Direct3D 9 (D3D9.DLL, D3D9TEST) goes on the test run's IDE disk, as
# test.img has little room left; it is added after bench-hd.img is copied,
# so the measured disk does not change. W32RUN C:\D3D9\D3D9TEST finds the
# DLL in the program's directory.
mmd -i "$hd@@32256" ::/D3D9
mcopy -o -i "$hd@@32256" "$b/D3D9.DLL" "$b/D3DIM.DLL" "$b/D3D9TEST.EXE" ::/D3D9/

# COM activation and the DirectX stubs the same way, in C:\COM: COMTEST,
# its server COMTDLL.DLL, DSETUP.DLL and DirectPlay (DPLAYX, DPLAY, DPNET),
# found in the program's directory, and the WebBrowser control (SHDOCVW,
# with OLEAUT32 for its strings); test.img keeps room for REGTEST
mmd -i "$hd@@32256" ::/COM
mcopy -o -i "$hd@@32256" "$b/COMTEST.EXE" "$b/COMTDLL.DLL" "$b/DSETUP.DLL" "$b/DPLAYX.DLL" "$b/DPLAY.DLL" "$b/DPNET.DLL" \
    "$b/SHDOCVW.DLL" "$b/OLEAUT32.DLL" ::/COM/
mmd -i "$hd@@32256" ::/DI
mcopy -o -i "$hd@@32256" "$b/DINPUT.DLL" "$b/DINPUT8.DLL" "$b/DITEST.EXE" ::/DI/
# Direct3D 8 the same way, in C:\D3D8: test.img needs free room for the
# registry hive REGTEST writes
mmd -i "$hd@@32256" ::/D3D8
mcopy -o -i "$hd@@32256" "$b/D3D8.DLL" "$b/D3DIM.DLL" "$b/D3D8TEST.EXE" ::/D3D8/
# The driver pack test (docs/DRIVERPACK.md), in C:\PACK: INFs for QEMU's
# i440FX host bridge and PIIX3 and a file compressed as COMPRESS.EXE does;
# DRVINST /F makes the index on the machine and installs the best drivers
mmd -i "$hd@@32256" ::/PACK ::/PACK/EXACT ::/PACK/CLASS ::/PACK/OLD ::/PACK/NEW
for d in EXACT CLASS OLD NEW; do
    mcopy -o -i "$hd@@32256" "$root/tests/drivers/pack/$d/"*.INF "::/PACK/$d/"
done
python3 "$root/scripts/mkszdd.py" "$root/tests/drivers/pack/PACKTEST.TXT" "$tmp/PACKTEST.TX_"
mcopy -o -i "$hd@@32256" "$tmp/PACKTEST.TX_" ::/PACK/NEW/
# CRTTEST with its own MSVCRT.DLL the same way, in C:\CRT (room on
# test.img for the registry hive REGTEST writes)
mmd -i "$hd@@32256" ::/CRT
mcopy -o -i "$hd@@32256" "$b/CRTTEST.EXE" "$b/MSVCRT.DLL" ::/CRT/
# APPTEST too, in C:\APP (its DLLs stay on A:, the current directory)
mmd -i "$hd@@32256" ::/APP
mcopy -o -i "$hd@@32256" "$b/APPTEST.EXE" ::/APP/
# The kernel's file system checks (FSTEST, FSLOCK) the same way, in C:\FS
mmd -i "$hd@@32256" ::/FS
mcopy -o -i "$hd@@32256" "$b/FSTEST.EXE" "$b/FSLOCK.COM" ::/FS/
# Video for Windows (MSVFW32, AVIFIL32, MSACM32, MCIAVI32, MPGFILE, AVITEST
# and its AVI and MPEG files) and DirectShow (QUARTZ, AMSTREAM, QZTEST) go there too, in C:\VIDEO: AVITEST works in its own
# directory, and WINMM finds MCIAVI32.DLL in the program's directory.
mmd -i "$hd@@32256" ::/VIDEO
mcopy -o -i "$hd@@32256" "$b/MSVFW32.DLL" "$b/AVIFIL32.DLL" "$b/MSACM32.DLL" "$b/MCIAVI32.DLL" "$b/AVITEST.EXE" \
    "$b/QUARTZ.DLL" "$b/AMSTREAM.DLL" "$b/QZTEST.EXE" "$b/MPGFILE.DLL" \
    "$root/tests/video/CVID.AVI" "$root/tests/video/MSVC.AVI" "$root/tests/video/RLE.AVI" \
    "$root/tests/video/MPEG1.MPG" "$root/tests/video/MPEG1.REF" ::/VIDEO/
# A DOS/4GW program (Open Watcom's WMAKE.EXE with DOS4GW.EXE, scripts/dos4gw.sh)
# for DOSPRMPT /T: W4GTEST.BAT runs a makefile in a DOS window, a DPMI client
# of the window's VM next to the desktop's
mmd -i "$hd@@32256" ::/W4G
printf 'all: .SYMBOLIC\r\n\t@echo W4GTEST: WMAKE under DOS/4GW in a DOS VM: PASS\r\n' > "$tmp/T.MAK"
printf '@ECHO OFF\r\nSET DOS4G=QUIET\r\nSET PATH=C:\\W4G;%%PATH%%\r\nWMAKE -h -f C:\\W4G\\T.MAK\r\n' > "$tmp/W4GTEST.BAT"
mcopy -o -i "$hd@@32256" "$root/build/dos4gw/WMAKE.EXE" "$root/build/dos4gw/DOS4GW.EXE" "$tmp/T.MAK" "$tmp/W4GTEST.BAT" ::/W4G/

mdir -i "$b/interactive.img" ::/

# build/cd.iso: the disc in the CD-ROM drive of the same run, read by the
# kernel's ATAPI driver and ISO 9660 file system (kernel/isofs.c) from DOS
# (CDDOS) and Win32 (CDW32): Joliet names, a Cyrillic directory, a file of
# 49 blocks whose byte i is (i * 7 + 3) & 255.
mkdir -p "$tmp/cd"
printf 'Hello from the CD.\r\n' > "$tmp/cd/text"
printf 'A long name on a CD.\r\n' > "$tmp/cd/long"
printf 'Inside DIR: 0123456789\r\n' > "$tmp/cd/inner"
python3 -c 'import sys; open(sys.argv[1], "wb").write(bytes((i * 7 + 3) & 255 for i in range(100000)))' "$tmp/cd/big"
python3 scripts/mkiso.py "$b/cd.iso" W98RW_CD "CDTEST.TXT=$tmp/cd/text" "Long File Name.txt=$tmp/cd/long" \
    "Папка/" "Папка/Inner File.txt=$tmp/cd/inner" "BIG.BIN=$tmp/cd/big"

# build/ifs.img + build/ifs-disk.img: a file system driver through IFSMgr
# (kernel/ifsmgr.c). IFSTEST.VXD mounts a partition of type 7Fh of the
# second IDE disk, in its own small format (tests/ifstest.c): IFSTEST
# checks ring 0 and VCACHE, IFSW32 the files from Win32, IFSDOS from DOS.
# LFNDOS: long file names for DOS programs (INT 21h AX=71xxh) on C: and the CD.
# The run attaches hd.img as C: beside it.
only=("$b/W32RUN.COM" "$b/KERNEL32.DLL" "$b/IFSTEST.VXD" "$b/IFSW32.EXE" "$b/IFSDOS.COM" "$b/MSVCRT.DLL"
      "$b/CDDOS.COM" "$b/CDW32.EXE" "$b/LFNDOS.COM")
mk "$b/ifs.img" '@ECHO OFF' 'W98RW /T IFSTEST.VXD' 'IFSDOS /T' 'W32RUN IFSW32 /T' 'CDDOS /T' 'W32RUN CDW32 /T' 'LFNDOS /T' 'DONE'
mcopy -o -i "$b/ifs.img" "$b/DONE.COM" ::/
only=()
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
    start = nxt if body else 0
    if body:
        data[nxt] = body
        nxt += (len(body) + 511) // 512
    ents.append(struct.pack('<36s13sBBBIII', name.encode(), alt.encode(), attr, parent, 0, start, len(body), dt))
add('IFS VOLUME', '', 0x08, 0)
add('README.TXT', '', 0x20, 0, b'Hello from the IFSTEST file system driver.\r\n')
add('Long File Name.txt', 'LONGFI~1.TXT', 0x20, 0, b'A long name, served by an FSD.\r\n')
add('SUB', '', 0x10, 0)
add('INNER.TXT', '', 0x20, 4, b'Inside SUB: 0123456789\r\n')
p = start * 512
img[p:p + 12] = b'W98RWIFS' + struct.pack('<I', len(ents))
blob = b''.join(ents)
img[p + 512:p + 512 + len(blob)] = blob
for s, body in data.items():
    img[p + s * 512:p + s * 512 + len(body)] = body
open(sys.argv[1], 'wb').write(img)
PY
