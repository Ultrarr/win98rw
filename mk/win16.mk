# Win16 subsystem for 16-bit Windows 98 drivers (native display drivers,
# docs/directx/plan.md stage DX-10): W16HOST.DLL in the shared arena at
# 0BF700000h, and its test: W16TEST.EXE loads the hand-made NE DLL
# W16TEST.DRV (tests/w16drv.asm) through it
W16SRC := $(wildcard w16/*.c) w16/thunk.S w32/lib/mini.c w32/lib/vendor.c
$(B)/obj/W16HOST/w16/thunk.o: w16/thunk.S mk/win16.mk mk/toolchain.mk
	@mkdir -p $(@D)
	$(MINGW) $(GUIFLAGS) $(DEPFLAGS) -c -o $@ $<

$(eval $(call system_dll,W16HOST.DLL,0xBF700000,$(W16SRC),advapi32,,-O2))

$(eval $(call console,W16TEST,tests/w16test.c,,advapi32))
$(eval $(call dll,W16THAL.DLL,tests/w16thal.c,-Wl$(comma)--kill-at))

# W16DLG.DLL: a 16-bit DLL in C for W16TEST (dialogs, GDI, VER, LZEXPAND,
# MMSYSTEM timers through W16HOST), built with Open Watcom
$(B)/obj/ow/w16dlg.res: tests/w16dlg/w16dlg.rc tests/w16dlg/w16dlg.h $(OW)/binl64/wcc
	@mkdir -p $(@D)
	$(OWENV) wrc -q -bt=windows -r -i=tests/w16dlg -fo=$@ $<
$(B)/W16DLG.DLL: $(B)/obj/ow/w16dlg.res
$(eval $(call ow,W16DLG.DLL,tests/w16dlg/w16dlg.c tests/w16dlg/w16dlg.h,-bd $(OWWIN),windows_dll,\
	library ver.lib$(comma)lzexpand.lib$(comma)mmsystem.lib op resource=$(B)/obj/ow/w16dlg.res \
	import CREATEPROPERTYSHEETPAGE COMMCTRL.160 import DESTROYPROPERTYSHEETPAGE COMMCTRL.161 \
	import CREATEDIRECTORY KERNEL.144 import REMOVEDIRECTORY KERNEL.145 import DELETEFILE KERNEL.146 \
	import ISTASK KERNEL.320 import OPENDRIVER USER.252 import CLOSEDRIVER USER.253 \
	import SENDDRIVERMESSAGE USER.251 import GETDRIVERMODULEHANDLE USER.254))
# W98SYNC.EXE: takes changed files over the serial port before W98RW starts
# (FDCONFIG.SYS, docs/W98LINK.md), a DOS program
$(eval $(call ow,W98SYNC.EXE,tools/w98sync/w98sync.c,-ml $(OWDOS),dos))
# WININIT.EXE: carries out WININIT.INI before W98RW starts (FDCONFIG.SYS,
# docs/cleanroom/wininit.md), a DOS program like it
$(eval $(call ow,WININIT.EXE,tools/wininit/wininit.c,-ms $(OWDOS),dos,op stack=8k))
# SETUP.EXE: installs the system from the setup medium (docs/SETUP.md), a DOS
# program like it. It checks the CPU for what this build needs.
$(eval $(call ow,SETUP.EXE,tools/setup/setup.c,-ml $(OWDOS) -DMIN_CPU=$(CPULEVEL),dos))
$(B)/SETUP.EXE: tools/setup/choose.inc tools/setup/files.inc
# W16MID.DRV: a 16-bit MIDI output and mixer driver in C for WINMM's
# native backend (native.img)
$(eval $(call ow,W16MID.DRV,tests/w16mid/w16mid.c,-bd $(OWWIN),windows_dll,library mmsystem.lib import DRIVERCALLBACK MMSYSTEM.31))
# W16FAIL.DLL: a 16-bit DLL whose LibMain fails, for W16TEST
$(eval $(call ow,W16FAIL.DLL,tests/w16fail.c,-bd $(OWWIN),windows_dll))
# W16APP.EXE: a 16-bit Windows program in C, run as a Win16 task
$(eval $(call ow,W16APP.EXE,tests/w16app/w16app.c,$(OWWIN),windows,library ddeml.lib \
	import DIGETCLASSDEVS SETUPX.304 import DIBUILDCOMPATDRVLIST SETUPX.300 \
	import DIBUILDCLASSDRVLIST SETUPX.301 import DICALLCLASSINSTALLER SETUPX.308 \
	import DIDESTROYDEVICEINFOLIST SETUPX.305))
# GDI.EXE, USER.EXE, KRNL386.EXE: only a version, for the programs that ask
# these files for one (docs/cleanroom/file-versions.md), in SYSTEM
$(addprefix $(B)/,GDI.EXE USER.EXE KRNL386.EXE) &: tools/mksysne.py
	@mkdir -p $(B)
	python3 tools/mksysne.py $(addprefix $(B)/,GDI.EXE USER.EXE KRNL386.EXE)
# W16RUN.EXE: the process of a Win16 task (KERNEL32 starts it for an NE
# .EXE; w16/task16.c), in C:\WINDOWS
$(eval $(call window,W16RUN,w32/w16run/w16run.c,$(ARCH)))

# Drivers in assembly. W16DISP is a display driver, the others variants of it.
$(eval $(call dosbin,W16TEST.DRV,tests/w16drv.asm))
$(eval $(call dosbin,W16SND.DRV,tests/w16snd.asm))
w16disp = $(call dosbin,$1.DRV,tests/w16disp.asm,$2)
$(eval $(call w16disp,W16DISP))
$(eval $(call w16disp,W16RECT,-DRECT_HEAP))
$(eval $(call w16disp,W16MODE,-DRECT_HEAP -DMODES))
$(eval $(call w16disp,W16AGP,-DAGP))
$(eval $(call w16disp,W16BANK,-DBANKED))
$(eval $(call w16disp,W16HIGH,-DRECT_HEAP -DHIGH_COLOR))
$(eval $(call w16disp,W16H555,-DRECT_HEAP -DHIGH_COLOR -DRGB555))
$(eval $(call w16disp,W16CRASH,-DCRASH))

# Win16 programs that log, on Windows 98 and win98rw, the Virtual DMA
# Services' answer to INT 4Bh AX=8102h (VDSPROBE, G09b), what GlobalFree and
# GlobalDOSFree do with GlobalDOSAlloc's DOS memory (DOSPROBE, F01: the
# Yamaha DS-XG driver), what DIBENG's DIB_SetPaletteExt does with a display
# driver's colours (DIBPROBE) and the VDD's PM API replies to functions 85h,
# BFh and 8Dh (VDDPROBE, C06d); LFNPROBE: the long file name functions of
# INT 21h, which W16TEST runs too; NODEV16: printing and ports without a
# printer and a modem, which W16TEST runs as well
probe16 = $(call ow,$1.EXE,tools/$2/$2.c,-bt=windows -ml -3 -zW -we,windows,$3)
$(eval $(call probe16,VDSPROBE,vdsprobe,import K_REGOPENKEY KERNEL.217 import K_REGENUMKEY KERNEL.216 \
	import K_REGQUERYVALUEEX KERNEL.225 import K_REGCLOSEKEY KERNEL.220))
$(eval $(call probe16,DOSPROBE,dosprobe))
$(eval $(call probe16,DIBPROBE,dibprobe))
$(eval $(call probe16,LFNPROBE,lfnprobe))
$(B)/LFNPROBE.EXE: tools/lfnprobe/lfnref.h
$(eval $(call probe16,NODEV16,nodev16,import PRINTDLG COMMDLG.20 import COMMDLGEXTENDEDERROR COMMDLG.26))
$(B)/NODEV16.EXE: tools/nodev16/nodevref.h
$(eval $(call probe16,VDDPROBE,vddprobe))
# The times of an open file, INT 21h AH=57h (docs/cleanroom/lfn.md): one
# source, a Win16 and a DOS program
TIMEPROB := tools/timeprob/timeprob.c tools/timeprob/timeref.h
$(eval $(call ow,TIMEPRBW.EXE,$(TIMEPROB),-bt=windows -ml -3 -zW -we,windows))
$(eval $(call ow,TIMEPRBD.EXE,$(TIMEPROB),-ml $(OWDOS),dos))
