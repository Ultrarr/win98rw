# Applications.

# $(call app,FILE,sources,flags,libraries,objects): no C runtime, imports
# only what it names and KERNEL32, USER32 and GDI32
define app
DEPFILES += $(call dep,$1)
$(B)/$1: $2 $5
	$(guest_dirs)
	$(MINGW) -Os $(ARCH) -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter \
		-ffreestanding -fno-builtin -fno-tree-loop-distribute-patterns -nostdlib \
		-fno-asynchronous-unwind-tables $(guest_deps) $(if $(filter %.EXE,$1),-e _start@0 -Wl$(comma)--subsystem$(comma)windows:4.0) $3 \
		$(OSVER) -Wl,--disable-dynamicbase -Wl,--no-insert-timestamp -s -o $$@ $(filter %.c,$2) $5 $(addprefix -l,$4) $(GUESTLIBS)
endef

# FM.EXE, the file manager: it also runs on a bare Windows 95/98.
# Its texts are in fm.rc, in English and in Russian.
$(eval $(call resource,fm,apps/fm/fm.rc apps/fm/fmres.h $(ICONS)))
$(eval $(call app,FM.EXE,apps/fm/fm.c,,,$(B)/fm.res.o))

# W98AGENT.EXE, the test agent on the kernel's serial port (docs/W98LINK.md).
# The compiler lists the headers of the last source only.
$(eval $(call app,W98AGENT.EXE,common/lz4.c apps/w98agent/agent.c))

# Driver installer: a MinGW C program on our MSVCRT.DLL, and the same code
# for the host (unit tests; the test images' SYSTEM.REG is made with it)
APPFLAGS := -Os $(ARCH) -std=gnu11 -Wall -Wextra -Werror -Wno-format-truncation
DRVSRC := tools/drvinst/main.c tools/drvinst/inf.c tools/drvinst/install.c tools/drvinst/dosedit.c tools/drvinst/szdd.c tools/drvinst/match.c tools/drvinst/hwscan.c tools/drvinst/dirlist.c common/reg.c common/stdvga.c common/monitor.c common/ini.c common/creg.c common/regstore.c
DRVHDR := $(wildcard tools/drvinst/*.h common/*.h)

$(eval $(call pe_objects,DRVINST,$(DRVSRC) w32/lib/vendor.c,$(APPFLAGS)))
$(B)/DRVINST.EXE: $(DRVINST_OBJS)
	$(MINGW) $(APPFLAGS) -s \
		$(OSVER) -Wl,--disable-dynamicbase -Wl,--subsystem,console:4.0 -o $@ $(DRVINST_OBJS)

# Control panel: a Win32 GUI program with the settings and installer code
CPLSRC := tools/control/control.c tools/control/settings.c tools/drvinst/inf.c tools/drvinst/install.c tools/drvinst/dosedit.c tools/drvinst/szdd.c tools/drvinst/match.c tools/drvinst/hwscan.c tools/drvinst/dirlist.c common/reg.c common/stdvga.c common/monitor.c common/ini.c common/creg.c common/regstore.c common/joymap.c w32/lib/vendor.c
$(eval $(call resource,control,tools/control/control.rc tools/control/cplres.h $(ICONS)))

$(eval $(call pe_objects,CONTROL,$(CPLSRC),$(APPFLAGS) -Wno-cast-function-type))
$(B)/CONTROL.EXE: $(CONTROL_OBJS) $(B)/control.res.o
	$(MINGW) $(APPFLAGS) -s -Wno-cast-function-type \
		$(OSVER) -Wl,--disable-dynamicbase -Wl,--subsystem,windows:4.0 -o $@ $(CONTROL_OBJS) $(B)/control.res.o -luser32 -lgdi32

REGEDITSRC := w32/regedit/regedit.c w32/regedit/regtext.c w32/regedit/regwin.c
$(eval $(call resource,regedit,w32/regedit/regedit.rc w32/regedit/regwin.h $(ICONS)))

# REGSVR32.EXE: calls a DLL's DllRegisterServer / DllUnregisterServer /
# DllInstall, as installers and RunOnce entries do (docs/REGSVR32.md).
# In C:\WINDOWS\SYSTEM, where installers name it.
$(B)/REGSVR32.EXE: w32/regsvr32/regsvr32.c
	@mkdir -p $(B)
	$(MINGW) -Os $(ARCH) -s -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter -Wno-format-truncation \
		$(OSVER) -Wl,--disable-dynamicbase -Wl,--subsystem,windows:4.0 -o $@ $< -lole32 -luser32

# GRPCONV.EXE: SETUP.INI's [progman.groups] into Start menu shortcuts, as
# old setup programs run it ("grpconv -o"); in C:\WINDOWS (docs/GRPCONV.md)
$(B)/GRPCONV.EXE: w32/grpconv/grpconv.c
	@mkdir -p $(B)
	$(MINGW) -Os $(ARCH) -s -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter -Wno-format-truncation \
		$(OSVER) -Wl,--disable-dynamicbase -Wl,--subsystem,windows:4.0 -o $@ $< -lshell32 -lole32 -luuid

$(eval $(call pe_objects,REGEDIT,$(REGEDITSRC),$(APPFLAGS)))
$(B)/REGEDIT.EXE: $(REGEDIT_OBJS) $(B)/regedit.res.o
	$(MINGW) $(APPFLAGS) -s \
		$(OSVER) -Wl,--disable-dynamicbase -Wl,--subsystem,console:4.0 -o $@ $(REGEDIT_OBJS) $(B)/regedit.res.o -ladvapi32 -luser32 -lgdi32

# Desktop shell: an ordinary Win32 GUI program, no C runtime (shell/);
# its strings in English and Russian are resources (shell/shell.rc)
$(eval $(call resource,shell,shell/shell.rc shell/shellres.h $(ICONS)))
$(B)/SHELL.INI: shell/SHELL.INI
	@mkdir -p $(B)
	cp $< $@
$(eval $(call app,SHELL.EXE,shell/shell.c,,,$(B)/shell.res.o))
$(B)/SHELL.EXE: | $(B)/SHELL.INI

# MS-DOS Prompt: a DOS VM in a window (KERNEL32's W98RW_DosVm* functions);
# the EXE and the DLL link the same string resources (apps/dosprmpt/dosprmpt.rc)
$(eval $(call resource,dosprmpt,apps/dosprmpt/dosprmpt.rc apps/dosprmpt/dosprmptres.h $(ICONS)))
$(eval $(call app,DOSPRMPT.EXE,apps/dosprmpt/dosprmpt.c,,advapi32,$(B)/dosprmpt.res.o))

# The same as a DLL for the desktop shell. DosPromptOpen(cmd) opens a DOS
# window in the calling program.
$(eval $(call app,DOSPRMPT.DLL,apps/dosprmpt/dosprmpt.c,-DDOSPRMPT_DLL -shared -Wl$(comma)-e$(comma)_DllMain@12 -Wl$(comma)--kill-at,advapi32,$(B)/dosprmpt.res.o))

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
$(B)/dxlog/%.DLL: tools/dxlog/dxlog.c tools/dxlog/wrap.c tools/dxlog/dxlog.h $(B)/dxlog/ifaces.c tools/dxlog/ddraw.c tools/dxlog/dsound.c tools/dxlog/dinput.c
	$(MINGW) $(DXLOGFLAGS) $(if $(filter DINPUT8,$*),-DDXLOG_DINPUT8) -o $@ tools/dxlog/dxlog.c tools/dxlog/wrap.c $(B)/dxlog/ifaces.c \
		tools/dxlog/$(if $(filter DINPUT%,$*),dinput,$(shell echo $* | tr A-Z a-z)).c -ldxguid -ldinput8 -luuid -lole32 -lmsvcrt -lkernel32
dxlog: $(DXLOG)

# The frame counter as a DDRAW.DLL to put next to a game on Windows 95 or 98
# (docs/directx/framerate.md). Windows 95 has no MSVCRT.DLL.
$(B)/fpscount/ifaces.c: tools/dxlog/gen.py
	@mkdir -p $(B)/fpscount
	python3 tools/dxlog/gen.py --count $@ $(MINGW) ddraw.h d3d.h dsound.h dinput.h
FPSCOUNT := tools/fpscount/fpscount.c tools/dxlog/wrap.c w32/lib/framerate.c w32/lib/framereport.c w32/lib/mini.c
$(B)/fpscount/DDRAW.DLL: $(B)/fpscount/ifaces.c $(FPSCOUNT) tools/fpscount/fpscount.h tools/dxlog/dxlog.h $(wildcard w32/lib/*.h)
	$(MINGW) $(GUIFLAGS) -Os $(dll_gc) -DDXLOG_COUNT -Itools/dxlog -Wl,-e,_DllMain@12 -o $@ $(FPSCOUNT) $< -luser32 -lkernel32 -lgcc
fpscount: $(B)/fpscount/DDRAW.DLL
