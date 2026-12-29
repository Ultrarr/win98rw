# a DOS/4GW program for the DPMI test in a DOS window (scripts/dos4gw.sh)
build/dos4gw/DOS4GW.EXE: scripts/dos4gw.env scripts/dos4gw.sh
	bash scripts/dos4gw.sh
images: build/dos4gw/DOS4GW.EXE

$(FD)/boot.img:
	bash scripts/freedos.sh
$(FD)/FAT16.BIN $(FD)/FAT32LBA.BIN $(FD)/FAT32CHS.BIN &: $(FD)/boot.img
	bash scripts/freedos.sh

# the master boot record of the system disk (scripts/mksystem.sh)
$(eval $(call dosbin,MBR.BIN,loader/mbr.asm))
# ... and of the setup medium (scripts/mksetup.sh)
$(eval $(call dosbin,SETUPMBR.BIN,loader/mbr.asm,-DSETUP))

# Graphics and hardware probes
image-files: $(addprefix $(B)/,W16THAL.DLL W16AGP.DRV W16BANK.DRV W16DISP.DRV W16RECT.DRV W16MODE.DRV W16HIGH.DRV W16H555.DRV W16CRASH.DRV)
image-files: $(B)/W16SND.DRV $(B)/HALTEST.EXE
image-files: $(addprefix $(B)/,NLPROBE.EXE DIBPROBE.EXE VDDPROBE.EXE VDSPROBE.EXE DIPROBE.EXE DISPCHK.EXE SCRPAINT.EXE DINSPEED.EXE FLIPPROBE.EXE GAMPROBE.EXE MODEPROBE.EXE NOHAL.EXE VMPROBE.EXE PENPROBE.EXE CLRPROBE.EXE HATCHPRB.EXE MSIMGPRB.EXE PATHPRB.EXE FONTPRB.EXE ROTPRB.EXE APIPROBE.EXE DLLPROB.EXE DLLPRBS.EXE DLLPRBA.DLL DLLPRBB.DLL APIPROBD.COM VSPROBE.EXE PALPROBE.EXE WCLPROBE.EXE LOCKPROBE.EXE CDAPROBE.EXE FSPROBE.EXE LOSTPROBE.EXE COOPWIN.EXE SCRPROBE.EXE MCIPROBE.EXE DEVPROBE.EXE SMRTPROB.EXE DOSPROBE.EXE LFNPROBE.EXE NODEV16.EXE TIMEPRBD.EXE TIMEPRBW.EXE TASKPROB.EXE HOTKPROB.EXE SHEETPRB.EXE EXITPROB.EXE STKPROBE.EXE GDIEND.EXE STRTPROB.EXE STRTPRBW.EXE STRTPRBD.COM CONDOS.EXE CONDKID.COM CDSWAP.EXE CDSWAPD.COM)
system-only: $(WDM) $(WDMAUDIO)
images: $(B)/TESTWDM.SYS $(B)/TWFAIL.SYS $(B)/TWDEP.SYS $(B)/TWNO.SYS $(B)/TESTMP.PCI $(B)/AC97WDM.SYS
image-files: $(addprefix $(B)/,WDMTEST.EXE GARTTEST.EXE NTKTEST.VXD KSUSER.DLL KSTEST.EXE DMKSTEST.EXE KSPOS.EXE KDRVTEST.EXE ACCTEST.EXE)
image-files: $(addprefix $(B)/,OVLTEST.EXE DRUNTEST.EXE SWAPTEST.EXE APMTEST.EXE DBGTEST.EXE BIGIMG.EXE)
system-only: $(B)/W98TTF.DLL $(B)/TTTEST.EXE $(B)/ttf/LSANS.TTF
image-files: $(addprefix $(B)/,USBTEST.EXE SERTEST.EXE W98AGENT.EXE W98SYNC.EXE WININIT.EXE W32PROBE.EXE W98BENCH.EXE W98BNCHX.EXE DISKBG.EXE)
image-files: $(FONTS) $(B)/NLSTEST.EXE

# Audio and input
image-files: $(addprefix $(B)/,WINMM.DLL SNDTEST.EXE SNDGAP.EXE MIDITEST.EXE DSOUND.DLL DSDMO.DLL DSTEST.EXE DSHWTEST.EXE DSDRV.VXD RECTEST.EXE)
image-files: $(addprefix $(B)/,DINPUT.DLL DINPUT8.DLL DITEST.EXE)
image-files: $(DMDLLS) $(B)/DMTEST.EXE

# Win16, registry and desktop
image-files: $(addprefix $(B)/,W16HOST.DLL W16TEST.EXE W16TEST.DRV W16DLG.DLL W16FAIL.DLL W16MID.DRV W16APP.EXE W16RUN.EXE GDI.EXE USER.EXE KRNL386.EXE)
image-files: $(addprefix $(B)/,ADVAPI32.DLL REGEDIT.EXE REGSVR32.EXE GRPCONV.EXE REGTEST.EXE SYSTEM.DAT USER.DAT)
image-files: $(addprefix $(B)/,SHELL.EXE SHELL.INI CONTROL.EXE FM.EXE DOSPRMPT.EXE DOSPRMPT.DLL DRVINST.EXE host/drvinst)

# Win32 and DirectX
image-files: $(addprefix $(B)/,W32RUN.COM KERNEL32.DLL W32TEST.EXE W32TDLL.DLL W32TDL2.DLL W32TSHR.DLL W32TMIX.DLL)
image-files: $(addprefix $(B)/,W32PROP.DLL CONTEST.EXE MSVCRT.DLL CRTDLL.DLL CRTTEST.EXE GDI32.DLL USER32.DLL GUITEST.EXE STRINGS.EXE)
image-files: $(addprefix $(B)/,DDRAW.DLL DXTEST.EXE D3DIM.DLL D3DTEST.EXE D3D8.DLL D3D8TEST.EXE D3D9.DLL D3D9TEST.EXE)
image-files: $(addprefix $(B)/,OPENGL32.DLL W98GL.DLL GLU32.DLL GLSOFT.EXE GLTEST.EXE GLTICD.DLL GLPROBE.EXE)
image-files: $(addprefix $(B)/,D3DRM.DLL D3DXOF.DLL RMTEST.EXE MSVFW32.DLL AVIFIL32.DLL AVITEST.EXE)
image-files: $(addprefix $(B)/,COMCTL32.DLL COMDLG32.DLL SHELL32.DLL OLE32.DLL OLEAUT32.DLL CFGMGR32.DLL SETUPAPI.DLL)
image-files: $(addprefix $(B)/,SHLWAPI.DLL OLEDLG.DLL VERSION.DLL WSOCK32.DLL WINSPOOL.DRV APPTEST.EXE FMTEST.EXE SHFTEST.EXE FSTEST.EXE)
image-files: $(addprefix $(B)/,COMTEST.EXE COMTDLL.DLL DSETUP.DLL DPLAYX.DLL DPLAY.DLL DPNET.DLL)

# Kernel, DOS and VxDs
image-files: $(addprefix $(B)/,W98RW.COM W98RW.SYS NEWVM.COM DOSMOUSE.COM START.COM SUBST.COM WINXW.EXE)
image-files: $(addprefix $(B)/,TESTVXD.VXD VDDFAIL.VXD SVCTEST.VXD SVCTEST.COM DEVTEST.VXD DEVTEST.COM IOSTEST.VXD IFSTEST.VXD FATW32.EXE FATVOL.EXE VOLSWAP.EXE FLOPPRB.EXE IFSW32.EXE CDW32.EXE CDSHARE.EXE DIOCTEST.VXD DIOCTEST.EXE)
image-files: $(addprefix $(B)/,REALINIT.VXD REALREF.VXD)
image-files: $(addprefix $(B)/,APPYTEST.EXE APPYTST.VXD APPYST.VXD APPYDRV.DRV APPYREF.DRV AUTOTEST.EXE)
image-files: $(TESTCOMS) $(B)/LDTPROBW.EXE $(FD)/boot.img

# Multimedia and compatibility DLLs
image-files: $(addprefix $(B)/,MSACM32.DLL MCIAVI32.DLL QUARTZ.DLL AMSTREAM.DLL QZTEST.EXE MPGFILE.DLL SHDOCVW.DLL)
image-files: $(addprefix $(B)/,RPCRT4.DLL IMM32.DLL MPR.DLL TAPI32.DLL RASAPI32.DLL NTDLL.DLL LZ32.DLL CTL3D32.DLL MSIMG32.DLL)

image-files: $(B)/MBR.BIN $(FD)/FAT16.BIN

images: setup
	B=$(B) bash scripts/mkimages.sh

# Reuse the compiled files for a manual run without repacking the test disks.
system-only: image-files
	B=$(B) VCREDIST=$(VCREDIST) DRIVERPACK=$(DRIVERPACK) MODULES="$(MODULES)" bash scripts/mksystem.sh

# build/setup.iso, the setup medium for a CD or a USB stick (docs/SETUP.md),
# from build/system.img and with the same options
setup: system-only $(B)/SETUP.EXE $(B)/SETUPMBR.BIN $(FD)/FAT32LBA.BIN $(FD)/FAT32CHS.BIN
	B=$(B) SETUP_ARGS="$(SETUP_ARGS)" bash scripts/mksetup.sh

# build/system.img, the system disk for a CF/SD card or a laptop's hard
# disk (docs/TESTING.md); SYSTEM_MB=n sets its size in MiB (default 120)
# and VCREDIST=1 adds Microsoft's Visual C++ runtime installers in
# C:\VCREDIST (docs/VCREDIST.md; off by default, never in CI); DRIVERPACK=1 (or all,
# or BASE,EXTRA) adds the hardware makers' Windows 98 drivers in
# C:\DRIVERS, with the index DRVINST /F and the control panel match them
# by (docs/DRIVERPACK.md; off by default, never in CI)
system: images

test: all hosttest
	B=$(B) CPU=$(CPU) bash scripts/test-qemu.sh

# Wine's conformance tests for DirectX (docs/directx/winetest.md)
winetest: images
	B=$(B) CPU=$(CPU) bash scripts/winetest.sh

# Speed and memory against Windows 98 in QEMU (docs/BENCH.md)
bench: images
	B=$(B) CPU=$(CPU) bash scripts/bench.sh

# The images of all three CPU builds: build/, build/pmmx/, build/p2/
cpus:
	$(MAKE) CPU=486 B=build images
	$(MAKE) CPU=pmmx B=build/pmmx images
	$(MAKE) CPU=p2 B=build/p2 images
