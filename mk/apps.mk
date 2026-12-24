# Applications. FM.EXE, the file manager: no C runtime, imports only
# KERNEL32, USER32 and GDI32, so it also runs on a bare Windows 95/98.
# Its texts are in fm.rc, in English and in Russian.
$(B)/fm.res.o: apps/fm/fm.rc apps/fm/fmres.h $(ICONS)
	@mkdir -p $(B)
	$(WINDRES) -o $@ $<
$(B)/FM.EXE: apps/fm/fm.c apps/fm/fmres.h apps/app.h $(B)/fm.res.o
	@mkdir -p $(B)
	$(MINGW) -Os $(ARCH) -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter \
		-ffreestanding -fno-builtin -fno-tree-loop-distribute-patterns -nostdlib \
		-fno-asynchronous-unwind-tables -e _start@0 -Wl,--subsystem,windows:4.0 \
		-Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,--disable-dynamicbase \
		-Wl,--no-insert-timestamp -s -o $@ $< $(B)/fm.res.o -lkernel32 -luser32 -lgdi32 -lgcc

# W98AGENT.EXE, the test agent on the kernel's serial port (docs/W98LINK.md)
$(B)/W98AGENT.EXE: apps/w98agent/agent.c apps/app.h common/lz4.c common/lz4.h common/vendor/serial.h
	@mkdir -p $(B)
	$(MINGW) -Os $(ARCH) -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter \
		-ffreestanding -fno-builtin -fno-tree-loop-distribute-patterns -nostdlib \
		-fno-asynchronous-unwind-tables -e _start@0 -Wl,--subsystem,windows:4.0 \
		-Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,--disable-dynamicbase \
		-Wl,--no-insert-timestamp -s -o $@ apps/w98agent/agent.c common/lz4.c -lkernel32 -luser32 -lgdi32 -lgcc

# Driver installer: a MinGW C program on our MSVCRT.DLL, and the same code
# for the host (unit tests; the test images' SYSTEM.REG is made with it)
APPFLAGS := -Os $(ARCH) -std=gnu11 -Wall -Wextra -Werror -Wno-format-truncation
DRVSRC := tools/drvinst/main.c tools/drvinst/inf.c tools/drvinst/install.c tools/drvinst/dosedit.c tools/drvinst/szdd.c tools/drvinst/match.c tools/drvinst/hwscan.c tools/drvinst/dirlist.c common/reg.c common/stdvga.c common/ini.c common/creg.c common/regstore.c
DRVHDR := $(wildcard tools/drvinst/*.h common/*.h)

$(eval $(call pe_objects,DRVINST,$(DRVSRC) w32/lib/vendor.c,$(APPFLAGS)))
$(B)/DRVINST.EXE: $(DRVINST_OBJS)
	$(MINGW) $(APPFLAGS) -s \
		-Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,--subsystem,console:4.0 \
		-Wl,--disable-dynamicbase -o $@ $(DRVINST_OBJS)

# Control panel: a Win32 GUI program with the settings and installer code
CPLSRC := tools/control/control.c tools/control/settings.c tools/drvinst/inf.c tools/drvinst/install.c tools/drvinst/dosedit.c tools/drvinst/szdd.c tools/drvinst/match.c tools/drvinst/hwscan.c tools/drvinst/dirlist.c common/reg.c common/stdvga.c common/ini.c common/creg.c common/regstore.c common/joymap.c w32/lib/vendor.c
$(B)/control.res.o: tools/control/control.rc tools/control/cplres.h $(ICONS)
	@mkdir -p $(B)
	$(WINDRES) -o $@ $<

$(eval $(call pe_objects,CONTROL,$(CPLSRC),$(APPFLAGS) -Wno-cast-function-type))
$(B)/CONTROL.EXE: $(CONTROL_OBJS) $(B)/control.res.o
	$(MINGW) $(APPFLAGS) -s -Wno-cast-function-type \
		-Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,--subsystem,windows:4.0 \
		-Wl,--disable-dynamicbase -o $@ $(CONTROL_OBJS) $(B)/control.res.o -luser32 -lgdi32

REGEDITSRC := w32/regedit/regedit.c w32/regedit/regtext.c w32/regedit/regwin.c
$(B)/regedit.res.o: w32/regedit/regedit.rc w32/regedit/regwin.h $(ICONS)
	@mkdir -p $(B)
	$(WINDRES) -o $@ $<

# REGSVR32.EXE: calls a DLL's DllRegisterServer / DllUnregisterServer /
# DllInstall, as installers and RunOnce entries do (docs/REGSVR32.md).
# In C:\WINDOWS\SYSTEM, where installers name it.
$(B)/REGSVR32.EXE: w32/regsvr32/regsvr32.c
	@mkdir -p $(B)
	$(MINGW) -Os $(ARCH) -s -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter -Wno-format-truncation \
		-Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,--subsystem,windows:4.0 \
		-Wl,--disable-dynamicbase -o $@ $< -lole32 -luser32

# GRPCONV.EXE: SETUP.INI's [progman.groups] into Start menu shortcuts, as
# old setup programs run it ("grpconv -o"); in C:\WINDOWS (docs/GRPCONV.md)
$(B)/GRPCONV.EXE: w32/grpconv/grpconv.c
	@mkdir -p $(B)
	$(MINGW) -Os $(ARCH) -s -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter -Wno-format-truncation \
		-Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,--subsystem,windows:4.0 \
		-Wl,--disable-dynamicbase -o $@ $< -lshell32 -lole32 -luuid

$(eval $(call pe_objects,REGEDIT,$(REGEDITSRC),$(APPFLAGS)))
$(B)/REGEDIT.EXE: $(REGEDIT_OBJS) $(B)/regedit.res.o
	$(MINGW) $(APPFLAGS) -s \
		-Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,--subsystem,console:4.0 \
		-Wl,--disable-dynamicbase -o $@ $(REGEDIT_OBJS) $(B)/regedit.res.o -ladvapi32 -luser32 -lgdi32

# Desktop shell: an ordinary Win32 GUI program, no C runtime (shell/);
# its strings in English and Russian are resources (shell/shell.rc)
$(B)/shell.res.o: shell/shell.rc shell/shellres.h $(ICONS)
	@mkdir -p $(B)
	$(WINDRES) -o $@ $<
$(B)/SHELL.INI: shell/SHELL.INI
	@mkdir -p $(B)
	cp $< $@
$(B)/SHELL.EXE: shell/shell.c shell/selftest.h shell/shellres.h apps/app.h apps/dosprmpt/dosprmptres.h $(B)/shell.res.o | $(B)/SHELL.INI
	@mkdir -p $(B)
	$(MINGW) -Os $(ARCH) -std=gnu11 -Wall -Wextra -Werror -s -nostdlib \
		-ffreestanding -fno-builtin -fno-asynchronous-unwind-tables -e _start@0 \
		-Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 -Wl,--minor-os-version,0 \
		-Wl,--disable-dynamicbase -Wl,--no-insert-timestamp -o $@ $< $(B)/shell.res.o -lkernel32 -luser32 -lgdi32

# MS-DOS Prompt: a DOS VM in a window (KERNEL32's W98RW_DosVm* functions);
# the EXE and the DLL link the same string resources (apps/dosprmpt/dosprmpt.rc)
$(B)/dosprmpt.res.o: apps/dosprmpt/dosprmpt.rc apps/dosprmpt/dosprmptres.h $(ICONS)
	@mkdir -p $(B)
	$(WINDRES) -o $@ $<
$(B)/DOSPRMPT.EXE: apps/dosprmpt/dosprmpt.c apps/dosprmpt/selftest.h apps/dosprmpt/dosprmptres.h apps/app.h $(B)/dosprmpt.res.o
	@mkdir -p $(B)
	$(MINGW) -Os $(ARCH) -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter \
		-ffreestanding -fno-builtin -fno-tree-loop-distribute-patterns -nostdlib \
		-fno-asynchronous-unwind-tables -e _start@0 -Wl,--subsystem,windows:4.0 \
		-Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,--disable-dynamicbase \
		-Wl,--no-insert-timestamp -s -o $@ $< $(B)/dosprmpt.res.o -lkernel32 -luser32 -lgdi32 -ladvapi32 -lgcc

# The same as a DLL for the desktop shell. DosPromptOpen(cmd) opens a DOS
# window in the calling program.
$(B)/DOSPRMPT.DLL: apps/dosprmpt/dosprmpt.c apps/dosprmpt/selftest.h apps/dosprmpt/dosprmptres.h apps/app.h $(B)/dosprmpt.res.o
	@mkdir -p $(B)
	$(MINGW) -Os $(ARCH) -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter \
		-DDOSPRMPT_DLL -ffreestanding -fno-builtin -fno-tree-loop-distribute-patterns -nostdlib \
		-fno-asynchronous-unwind-tables -shared -Wl,-e,_DllMain@12 -Wl,--kill-at \
		-Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,--disable-dynamicbase \
		-Wl,--no-insert-timestamp -s -o $@ $< $(B)/dosprmpt.res.o -lkernel32 -luser32 -lgdi32 -ladvapi32 -lgcc

# The DirectX call logger (docs/directx/dxlog.md): DDRAW, DSOUND, DINPUT
# and DINPUT8 that log the program's calls and forward them, a tool to put
# next to a game on Windows 98 or win98rw; not on the images
DXLOG := $(B)/dxlog/DDRAW.DLL $(B)/dxlog/DSOUND.DLL $(B)/dxlog/DINPUT.DLL $(B)/dxlog/DINPUT8.DLL
# No mingw start files and msvcrt's own printf: their i686 code has CMOV,
# which a Pentium MMX running Windows 98 cannot execute
DXLOGFLAGS := -Os -s -std=gnu11 -march=i486 -D__USE_MINGW_ANSI_STDIO=0 -Wall -Wextra -Werror \
	-Wno-unused-parameter -shared -nostartfiles -Wl,-e,_DllMain@12 -Wl,--kill-at -Itools/dxlog
$(B)/dxlog/ifaces.c: tools/dxlog/gen.py
	@mkdir -p $(B)/dxlog
	python3 tools/dxlog/gen.py $@ $(MINGW) ddraw.h d3d.h dsound.h dinput.h
$(B)/dxlog/%.DLL: tools/dxlog/dxlog.c tools/dxlog/dxlog.h $(B)/dxlog/ifaces.c tools/dxlog/ddraw.c tools/dxlog/dsound.c tools/dxlog/dinput.c
	$(MINGW) $(DXLOGFLAGS) $(if $(filter DINPUT8,$*),-DDXLOG_DINPUT8) -o $@ tools/dxlog/dxlog.c $(B)/dxlog/ifaces.c \
		tools/dxlog/$(if $(filter DINPUT%,$*),dinput,$(shell echo $* | tr A-Z a-z)).c -ldxguid -ldinput8 -luuid -lole32 -lmsvcrt -lkernel32
dxlog: $(DXLOG)
