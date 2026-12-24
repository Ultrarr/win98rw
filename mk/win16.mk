# Win16 subsystem for 16-bit Windows 98 drivers (native display drivers,
# docs/directx/plan.md stage DX-10): W16HOST.DLL in the shared arena at
# 0BF700000h, and its test: W16TEST.EXE loads the hand-made NE DLL
# W16TEST.DRV (tests/w16drv.asm) through it
W16SRC := $(wildcard w16/*.c) w16/thunk.S w32/lib/mini.c w32/lib/vendor.c
$(B)/obj/W16HOST/w16/thunk.o: w16/thunk.S mk/win16.mk mk/toolchain.mk
	@mkdir -p $(@D)
	$(MINGW) $(GUIFLAGS) $(DEPFLAGS) -c -o $@ $<

$(eval $(call pe_objects,W16HOST,$(W16SRC),$(GUIFLAGS)))
$(B)/W16HOST.DLL: $(W16HOST_OBJS)
	$(MINGW) $(GUIFLAGS) -Wl,--image-base,0xBF700000 -Wl,-e,_DllMain@12 -o $@ $(W16HOST_OBJS) -ladvapi32 -lkernel32 -lgcc

$(B)/W16TEST.EXE: tests/w16test.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -luser32 -ladvapi32 -lkernel32
$(B)/W16THAL.DLL: tests/w16thal.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -shared \
		-Wl,--kill-at -Wl,-e,_DllMain@12 -Wl,--disable-dynamicbase -o $@ $< -lkernel32
# W16DLG.DLL: a 16-bit DLL in C for W16TEST (dialogs, GDI, VER, LZEXPAND,
# MMSYSTEM timers through W16HOST), built with Open Watcom (scripts/ow.sh)
OW := build/ow
OWENV := WATCOM=$(abspath $(OW)) PATH=$(abspath $(OW))/binl64:$$PATH INCLUDE=$(abspath $(OW))/h:$(abspath $(OW))/h/win
$(OW)/binl64/wcc: scripts/dos4gw.env scripts/ow.sh
	bash scripts/ow.sh
$(B)/W16DLG.DLL: tests/w16dlg/w16dlg.c tests/w16dlg/w16dlg.h tests/w16dlg/w16dlg.rc $(OW)/binl64/wcc
	@mkdir -p $(B)/w16dlg
	$(OWENV) wcc -q -bt=windows -bd -ml -zW -zu -we -fo=$(B)/w16dlg/w16dlg.obj tests/w16dlg/w16dlg.c
	$(OWENV) wrc -q -bt=windows -r -i=tests/w16dlg -fo=$(B)/w16dlg/w16dlg.res tests/w16dlg/w16dlg.rc
	$(OWENV) wlink op q system windows_dll name $@ file $(B)/w16dlg/w16dlg.obj \
		library ver.lib,lzexpand.lib,mmsystem.lib op resource=$(B)/w16dlg/w16dlg.res \
		import CREATEPROPERTYSHEETPAGE COMMCTRL.160 import DESTROYPROPERTYSHEETPAGE COMMCTRL.161 \
		import CREATEDIRECTORY KERNEL.144 import REMOVEDIRECTORY KERNEL.145 import DELETEFILE KERNEL.146 \
		import ISTASK KERNEL.320 import OPENDRIVER USER.252 import CLOSEDRIVER USER.253 \
		import SENDDRIVERMESSAGE USER.251 import GETDRIVERMODULEHANDLE USER.254
# W98SYNC.EXE: takes changed files over the serial port before W98RW starts
# (FDCONFIG.SYS, docs/W98LINK.md), a DOS program built with Open Watcom
$(B)/W98SYNC.EXE: tools/w98sync/w98sync.c $(OW)/binl64/wcc
	@mkdir -p $(B)/w98sync
	$(OWENV) wcc -q -bt=dos -ml -3 -os -s -we -wx -fo=$(B)/w98sync/w98sync.obj tools/w98sync/w98sync.c
	$(OWENV) wlink op q system dos name $@ file $(B)/w98sync/w98sync.obj
# WININIT.EXE: carries out WININIT.INI before W98RW starts (FDCONFIG.SYS,
# docs/cleanroom/wininit.md), a DOS program like it
$(B)/WININIT.EXE: tools/wininit/wininit.c $(OW)/binl64/wcc
	@mkdir -p $(B)/wininit
	$(OWENV) wcc -q -bt=dos -ms -3 -os -s -we -wx -fo=$(B)/wininit/wininit.obj tools/wininit/wininit.c
	$(OWENV) wlink op q op stack=8k system dos name $@ file $(B)/wininit/wininit.obj
# SETUP.EXE: installs the system from the setup medium (docs/SETUP.md), a DOS
# program like it. It checks the CPU for what this build needs.
$(B)/SETUP.EXE: tools/setup/setup.c $(OW)/binl64/wcc
	@mkdir -p $(B)/setup
	$(OWENV) wcc -q -bt=dos -ml -3 -os -s -we -wx -DMIN_CPU=$(CPULEVEL) -fo=$(B)/setup/setup.obj tools/setup/setup.c
	$(OWENV) wlink op q system dos name $@ file $(B)/setup/setup.obj
# W16MID.DRV: a 16-bit MIDI output and mixer driver in C for WINMM's
# native backend (native.img)
$(B)/W16MID.DRV: tests/w16mid/w16mid.c $(OW)/binl64/wcc
	@mkdir -p $(B)/w16mid
	$(OWENV) wcc -q -bt=windows -bd -ml -zW -zu -we -fo=$(B)/w16mid/w16mid.obj tests/w16mid/w16mid.c
	$(OWENV) wlink op q system windows_dll name $@ file $(B)/w16mid/w16mid.obj library mmsystem.lib \
		import DRIVERCALLBACK MMSYSTEM.31
# W16FAIL.DLL: a 16-bit DLL whose LibMain fails, for W16TEST
$(B)/W16FAIL.DLL: tests/w16fail.c $(OW)/binl64/wcc
	@mkdir -p $(B)/w16fail
	$(OWENV) wcc -q -bt=windows -bd -ml -zW -zu -we -fo=$(B)/w16fail/w16fail.obj tests/w16fail.c
	$(OWENV) wlink op q system windows_dll name $@ file $(B)/w16fail/w16fail.obj
# W16APP.EXE: a 16-bit Windows program in C, run as a Win16 task
$(B)/W16APP.EXE: tests/w16app/w16app.c $(OW)/binl64/wcc
	@mkdir -p $(B)/w16app
	$(OWENV) wcc -q -bt=windows -ml -zW -zu -we -fo=$(B)/w16app/w16app.obj tests/w16app/w16app.c
	$(OWENV) wlink op q system windows name $@ file $(B)/w16app/w16app.obj library ddeml.lib \
		import DIGETCLASSDEVS SETUPX.304 import DIBUILDCOMPATDRVLIST SETUPX.300 \
		import DIBUILDCLASSDRVLIST SETUPX.301 import DICALLCLASSINSTALLER SETUPX.308 \
		import DIDESTROYDEVICEINFOLIST SETUPX.305
# W16RUN.EXE: the process of a Win16 task (KERNEL32 starts it for an NE
# .EXE; w16/task16.c), in C:\WINDOWS
$(B)/W16RUN.EXE: w32/w16run/w16run.c
	@mkdir -p $(B)
	$(MINGW) -Os $(ARCH) -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -luser32 -lkernel32
$(B)/W16TEST.DRV: tests/w16drv.asm
	@mkdir -p $(B)
	$(NASM) -f bin -w+all -o $@ $<
$(B)/W16DISP.DRV: tests/w16disp.asm
	@mkdir -p $(B)
	$(NASM) -f bin -w+all -o $@ $<
$(B)/W16RECT.DRV: tests/w16disp.asm
	@mkdir -p $(B)
	$(NASM) -f bin -w+all -DRECT_HEAP -o $@ $<
$(B)/W16MODE.DRV: tests/w16disp.asm
	@mkdir -p $(B)
	$(NASM) -f bin -w+all -DRECT_HEAP -DMODES -o $@ $<
$(B)/W16AGP.DRV: tests/w16disp.asm
	@mkdir -p $(B)
	$(NASM) -f bin -w+all -DAGP -o $@ $<
$(B)/W16BANK.DRV: tests/w16disp.asm
	@mkdir -p $(B)
	$(NASM) -f bin -w+all -DBANKED -o $@ $<
$(B)/W16HIGH.DRV: tests/w16disp.asm
	@mkdir -p $(B)
	$(NASM) -f bin -w+all -DRECT_HEAP -DHIGH_COLOR -o $@ $<
$(B)/W16H555.DRV: tests/w16disp.asm
	@mkdir -p $(B)
	$(NASM) -f bin -w+all -DRECT_HEAP -DHIGH_COLOR -DRGB555 -o $@ $<
$(B)/W16CRASH.DRV: tests/w16disp.asm
	@mkdir -p $(B)
	$(NASM) -f bin -w+all -DCRASH -o $@ $<
$(B)/W16SND.DRV: tests/w16snd.asm
	@mkdir -p $(B)
	$(NASM) -f bin -w+all -o $@ $<
# VDSPROBE.EXE: a Win16 program that logs the Virtual DMA Services
# answer to INT 4Bh AX=8102h on Windows 98 and win98rw (G09b)
$(B)/VDSPROBE.EXE: tools/vdsprobe/vdsprobe.c $(OW)/binl64/wcc
	@mkdir -p $(B)/vdsprobe
	$(OWENV) wcc -q -bt=windows -ml -3 -zW -we -fo=$(B)/vdsprobe/vdsprobe.obj tools/vdsprobe/vdsprobe.c
	$(OWENV) wlink op q system windows name $@ file $(B)/vdsprobe/vdsprobe.obj \
		import K_REGOPENKEY KERNEL.217 import K_REGENUMKEY KERNEL.216 \
		import K_REGQUERYVALUEEX KERNEL.225 import K_REGCLOSEKEY KERNEL.220
# DOSPROBE.EXE: a Win16 program that logs what GlobalFree and
# GlobalDOSFree do with GlobalDOSAlloc's DOS memory on Windows 98 and
# win98rw (F01: the Yamaha DS-XG driver)
$(B)/DOSPROBE.EXE: tools/dosprobe/dosprobe.c $(OW)/binl64/wcc
	@mkdir -p $(B)/dosprobe
	$(OWENV) wcc -q -bt=windows -ml -3 -zW -we -fo=$(B)/dosprobe/dosprobe.obj tools/dosprobe/dosprobe.c
	$(OWENV) wlink op q system windows name $@ file $(B)/dosprobe/dosprobe.obj
# DIBPROBE.EXE: a Win16 program that logs what DIBENG's DIB_SetPaletteExt
# does with a display driver's colours on Windows 98 and win98rw
$(B)/DIBPROBE.EXE: tools/dibprobe/dibprobe.c $(OW)/binl64/wcc
	@mkdir -p $(B)/dibprobe
	$(OWENV) wcc -q -bt=windows -ml -3 -zW -we -fo=$(B)/dibprobe/dibprobe.obj tools/dibprobe/dibprobe.c
	$(OWENV) wlink op q system windows name $@ file $(B)/dibprobe/dibprobe.obj
# VDDPROBE.EXE: a Win16 program that logs the VDD's PM API replies
# (functions 85h, BFh, 8Dh) on Windows 98 and win98rw (C06d)
$(B)/VDDPROBE.EXE: tools/vddprobe/vddprobe.c $(OW)/binl64/wcc
	@mkdir -p $(B)/vddprobe
	$(OWENV) wcc -q -bt=windows -ml -3 -zW -we -fo=$(B)/vddprobe/vddprobe.obj tools/vddprobe/vddprobe.c
	$(OWENV) wlink op q system windows name $@ file $(B)/vddprobe/vddprobe.obj
