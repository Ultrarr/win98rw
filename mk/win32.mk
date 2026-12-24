# Screen fonts: .FON files for the ANSI and OEM code pages (tools/mkfon.py)
# from the Terminus Font (fonts/, SIL Open Font License)
FONTS := $(B)/SYS1251.FON $(B)/SYS1252.FON $(B)/OEM866.FON $(B)/OEM437.FON
FONTDEPS := tools/mkfon.py tools/mkcp.py fonts/ter-u16b.bdf fonts/ter-u16n.bdf fonts/ter-u12n.bdf
$(B)/SYS%.FON: $(FONTDEPS)
	@mkdir -p $(B)
	python3 tools/mkfon.py $@ $* W98SYS "W98RW System:fonts/ter-u16b.bdf:700:3" \
		"W98RW Fixed:fonts/ter-u16n.bdf:400:2" "W98RW Small:fonts/ter-u12n.bdf:400:1" \
		"W98RW Sans:fonts/ter-u12n.bdf:400:1:prop:pad=1"
$(B)/OEM%.FON: $(FONTDEPS)
	@mkdir -p $(B)
	python3 tools/mkfon.py $@ $* W98OEM "W98RW Terminal:fonts/ter-u16n.bdf:400:2" \
		"W98RW Terminal:fonts/ter-u12n.bdf:400:1"

# Win32 layer: W32RUN.COM, our KERNEL32.DLL and the W32TEST.EXE program
$(B)/W32RUN.COM: w32/w32run.asm
	@mkdir -p $(B)
	$(NASM) -f bin -w+all -o $@ $<

K32SRC := $(wildcard w32/kernel32/*.c) common/ini.c
# code page tables (tools/mkcp.py)
$(B)/cptab.h: tools/mkcp.py
	@mkdir -p $(B)
	python3 tools/mkcp.py $@

# the real-mode stub that starts a DOS VM (w32/kernel32/dosvm.asm)
$(B)/dosvmstub.h: w32/kernel32/dosvm.asm
	@mkdir -p $(B)
	$(NASM) -f bin -o $(B)/dosvmstub.bin $<
	python3 -c 'import sys; b = open(sys.argv[1], "rb").read(); open(sys.argv[2], "w").write("static const u8 dosvm_stub[] = {" + ",".join(str(x) for x in b) + "};\n")' $(B)/dosvmstub.bin $@

# -Os like USER32: about a quarter smaller than -O2, less memory on the
# 20 MiB 486

KERNEL32_FLAGS := -Os $(ARCH) -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter \
		-ffreestanding -fno-builtin -nostdlib -shared -fno-asynchronous-unwind-tables -Icommon -I$(B)
$(eval $(call pe_objects,KERNEL32,$(K32SRC),$(KERNEL32_FLAGS)))
$(B)/obj/KERNEL32/w32/kernel32/nls.o: $(B)/cptab.h
$(B)/obj/KERNEL32/w32/kernel32/dosvm.o: $(B)/dosvmstub.h
$(B)/KERNEL32.DLL: $(KERNEL32_OBJS) w32/kernel32/kernel32.def
	$(MINGW) $(KERNEL32_FLAGS) \
		-Wl,--image-base,0xBFF70000 -Wl,--kill-at -Wl,-e,_k32_entry -Wl,--disable-dynamicbase \
		-Wl,--no-insert-timestamp -Wl,--major-os-version,4 -Wl,--minor-os-version,0 -s \
		-o $@ $(KERNEL32_OBJS) w32/kernel32/kernel32.def -lgcc

CRTSRC := $(wildcard w32/msvcrt/*.c)

MSVCRT_FLAGS := -O2 $(ARCH) -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter \
		-ffreestanding -fno-builtin -fno-tree-loop-distribute-patterns -nostdlib -shared \
		-fno-asynchronous-unwind-tables
$(eval $(call pe_objects,MSVCRT,$(CRTSRC),$(MSVCRT_FLAGS)))
$(B)/MSVCRT.DLL: $(MSVCRT_OBJS)
	$(MINGW) $(MSVCRT_FLAGS) -Wl,--image-base,0x78000000 -Wl,-e,_DllMain@12 \
		-Wl,--no-insert-timestamp -Wl,--major-os-version,4 -Wl,--minor-os-version,0 -s \
		-o $@ $(MSVCRT_OBJS) -lkernel32 -lgcc

# CRTDLL.DLL: forwarders to MSVCRT.DLL (w32/crtdll/crtdll.def)

CRTDLL_FLAGS := -O2 $(ARCH) -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter \
		-ffreestanding -nostdlib -shared -fno-asynchronous-unwind-tables
$(eval $(call pe_objects,CRTDLL,w32/crtdll/crtdll.c,$(CRTDLL_FLAGS)))
$(B)/CRTDLL.DLL: $(CRTDLL_OBJS) w32/crtdll/crtdll.def
	$(MINGW) $(CRTDLL_FLAGS) \
		-Wl,--image-base,0x78100000 -Wl,-e,_DllMain@12 -Wl,--no-insert-timestamp \
		-Wl,--major-os-version,4 -Wl,--minor-os-version,0 -s -o $@ $(CRTDLL_OBJS) w32/crtdll/crtdll.def

# USER32.DLL and GDI32.DLL import only our KERNEL32 (no C library)
# The system DLLs sit in the shared arena (0B8000000h-0C0000000h, see
# w32/kernel32/proc.c), one copy for all processes, with room between
# them: GDI32 at 0BF800000h, USER32 at 0BF900000h, ADVAPI32 at 0BFE80000h,
# KERNEL32 at 0BFF70000h with W32RUN's boot stack just below it. A DLL
# that does not fit at its base is relocated into the process's own
# memory instead and is no longer shared.

VIDEO_CHIPS := $(addprefix w32/gdi32/,cirrus.c ct.c mach64.c neomagic.c radeon.c)
GDISRC := $(filter-out $(VIDEO_CHIPS),$(wildcard w32/gdi32/*.c)) w32/lib/mini.c w32/lib/vendor.c

$(eval $(call pe_objects,GDI32,$(GDISRC),$(GUIFLAGS)))
$(B)/GDI32.DLL: $(GDI32_OBJS)
	$(MINGW) $(GUIFLAGS) -Wl,--image-base,0xBF800000 -Wl,-e,_DllMain@12 -o $@ $(GDI32_OBJS) -lkernel32 -lgcc

# W98TTF.DLL: the TrueType rasterizer GDI32 loads when there are TrueType
# fonts (w32/w98ttf, docs/NLS.md): FreeType from scripts/freetype.sh
# (THIRD_PARTY.md) with only its TrueType driver, SFNT tables and the
# monochrome rasterizer. In the shared arena below GDI32, like it one copy
# for all processes.
FTSRC := build/freetype-src
FTFILES := base/ftbase.c base/ftinit.c base/ftdebug.c base/ftbitmap.c truetype/truetype.c sfnt/sfnt.c
FTFLAGS := -Os $(ARCH) -std=gnu11 -w -ffreestanding -fno-asynchronous-unwind-tables -DFT2_BUILD_LIBRARY \
	-DFT_CONFIG_OPTIONS_H='<w98ftopt.h>' -DFT_CONFIG_MODULES_H='<w98ftmod.h>' \
	-DFT_CONFIG_STANDARD_LIBRARY_H='<w98ftlib.h>' -Iw32/w98ttf -I$(FTSRC)/include
$(FTSRC)/include/ft2build.h: scripts/freetype.env scripts/freetype.sh
	bash scripts/freetype.sh
	@touch $@
# its rasterizer goes through w32/w98ttf/raster.c
FTOBJ := $(addprefix $(B)/obj/ft/,$(FTFILES:.c=.o)) $(B)/obj/ft/raster.o
DEPFILES += $(FTOBJ:.o=.d)
$(B)/obj/ft/%.o: $(FTSRC)/include/ft2build.h mk/win32.mk mk/toolchain.mk
	@mkdir -p $(@D)
	$(MINGW) $(FTFLAGS) $(DEPFLAGS) -c -o $@ $(FTSRC)/src/$*.c
$(B)/obj/ft/raster.o: w32/w98ttf/raster.c $(FTSRC)/include/ft2build.h mk/win32.mk mk/toolchain.mk
	@mkdir -p $(@D)
	$(MINGW) $(FTFLAGS) -I$(FTSRC)/src/raster $(DEPFLAGS) -c -o $@ $<
$(eval $(call pe_objects,TTF,w32/w98ttf/ttf.c,$(FTFLAGS) -Wall -Wextra -Werror -Wno-unused-parameter))
$(TTF_OBJS): $(FTSRC)/include/ft2build.h
$(eval $(call pe_objects,W98TTF,w32/w98ttf/ttlibc.c w32/lib/mini.c,$(GUIFLAGS) -Os))
$(B)/W98TTF.DLL: $(TTF_OBJS) $(W98TTF_OBJS) $(FTOBJ)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0xBF000000 -Wl,-e,_DllMain@12 -o $@ $^ -lkernel32 -lgcc

USERSRC := $(wildcard w32/user32/*.c) w32/lib/mini.c w32/lib/vendor.c
$(B)/user32.res.o: w32/user32/user32.rc $(ICONS)
	@mkdir -p $(B)
	$(WINDRES) -o $@ $<

$(eval $(call pe_objects,USER32,$(USERSRC),$(GUIFLAGS) -Os))
$(B)/USER32.DLL: $(USER32_OBJS) $(B)/user32.res.o
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0xBF900000 -Wl,-e,_DllMain@12 -o $@ $(USER32_OBJS) $(B)/user32.res.o -lgdi32 -lkernel32 -lgcc

# WINMM.DLL: multimedia timers, waveOut on the Sound Blaster, mixer, MIDI
# (w32/winmm), in the shared arena at 0BF600000h
SOUND_CHIPS := $(addprefix w32/winmm/,ac97.c wss.c sb.c spk.c fm.c)
WINMMSRC := $(filter-out $(SOUND_CHIPS),$(wildcard w32/winmm/*.c)) w32/lib/mini.c w32/lib/vendor.c common/joy.c common/joymap.c common/isasound.c

$(eval $(call pe_objects,WINMM,$(WINMMSRC),$(GUIFLAGS) -Os -D_WINMM_))
$(B)/WINMM.DLL: $(WINMM_OBJS)
	$(MINGW) $(GUIFLAGS) -Os -D_WINMM_ -Wl,--image-base,0xBF600000 -Wl,-e,_DllMain@12 -o $@ $(WINMM_OBJS) -lkernel32 -lgcc

# Small system DLLs that programs of the Windows 98 era link (Winamp,
# IrfanView): OLE32 (COM activation of in-process servers, task allocator,
# GUID strings),
# VERSION (file version resources), WSOCK32 (sockets without a network,
# WinSock 1.1 ordinals), WINSPOOL.DRV (no printers). All in the shared
# arena below WINMM.
$(B)/ole32.res.o: w32/ole32/ole32.rc $(ICONS)
	@mkdir -p $(B)
	$(WINDRES) -o $@ $<

$(eval $(call pe_objects,OLE32,w32/ole32/ole32.c w32/ole32/com.c w32/ole32/storage.c w32/ole32/embed.c w32/lib/mini.c,$(GUIFLAGS) -Os))
$(B)/OLE32.DLL: $(OLE32_OBJS) $(B)/ole32.res.o
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0xBF3C0000 -Wl,-e,_DllMain@12 -o $@ $(OLE32_OBJS) $(B)/ole32.res.o -ladvapi32 -luser32 -lgdi32 -lkernel32 -luuid -lgcc

$(eval $(call pe_objects,VERSION,w32/version/version.c w32/lib/mini.c,$(GUIFLAGS) -Os))
$(B)/VERSION.DLL: $(VERSION_OBJS)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0xBF3E0000 -Wl,-e,_DllMain@12 -o $@ $(VERSION_OBJS) -lkernel32 -lgcc

$(eval $(call pe_objects,WSOCK32,w32/wsock32/wsock32.c w32/lib/mini.c,$(GUIFLAGS) -Os))
$(B)/WSOCK32.DLL: $(WSOCK32_OBJS) w32/wsock32/wsock32.def
	$(MINGW) $(filter-out -Wl$(comma)--kill-at,$(GUIFLAGS)) -Os -Wl,--image-base,0xBF3F0000 -Wl,-e,_DllMain@12 -Wl,--enable-stdcall-fixup -o $@ $(WSOCK32_OBJS) w32/wsock32/wsock32.def -lkernel32 -lgcc

# OLEAUT32 (BSTR, VARIANT, SAFEARRAY, type libraries), CFGMGR32 and SETUPAPI (device
# lists, empty for now): what benchmarks of the era import. Shared arena,
# below OLE32.

$(eval $(call pe_objects,OLEAUT32,w32/oleaut32/oleaut32.c w32/oleaut32/typelib.c w32/lib/mini.c,$(GUIFLAGS) -Os))
$(B)/OLEAUT32.DLL: $(OLEAUT32_OBJS) w32/oleaut32/oleaut32.def
	$(MINGW) $(filter-out -Wl$(comma)--kill-at,$(GUIFLAGS)) -Os -Wl,--image-base,0xBF380000 -Wl,-e,_DllMain@12 -Wl,--enable-stdcall-fixup -o $@ $(OLEAUT32_OBJS) w32/oleaut32/oleaut32.def -ladvapi32 -luser32 -lgdi32 -lkernel32 -lgcc

# SHLWAPI (path, string and registry helpers) and OLEDLG (the OLE dialogs,
# all answering Cancel): what MFC 6 programs such as Worms Armageddon
# import. Shared arena.

$(eval $(call pe_objects,SHLWAPI,w32/shlwapi/shlwapi.c w32/lib/mini.c,$(GUIFLAGS) -Os))
$(B)/SHLWAPI.DLL: $(SHLWAPI_OBJS)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0xBF3B0000 -Wl,-e,_DllMain@12 -o $@ $(SHLWAPI_OBJS) -ladvapi32 -luser32 -lkernel32 -lgcc

$(eval $(call pe_objects,OLEDLG,w32/oledlg/oledlg.c w32/lib/mini.c,$(GUIFLAGS) -Os))
$(B)/OLEDLG.DLL: $(OLEDLG_OBJS) w32/oledlg/oledlg.def
	$(MINGW) $(filter-out -Wl$(comma)--kill-at,$(GUIFLAGS)) -Os -Wl,--image-base,0xBF340000 -Wl,-e,_DllMain@12 -Wl,--enable-stdcall-fixup -o $@ $(OLEDLG_OBJS) w32/oledlg/oledlg.def -luser32 -lkernel32 -lgcc

$(eval $(call pe_objects,CFGMGR32,w32/cfgmgr32/cfgmgr32.c w32/lib/mini.c w32/lib/vendor.c,$(GUIFLAGS) -Os))
$(B)/CFGMGR32.DLL: $(CFGMGR32_OBJS)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0xBF390000 -Wl,-e,_DllMain@12 -o $@ $(CFGMGR32_OBJS) -lkernel32 -lgcc

$(eval $(call pe_objects,SETUPAPI,w32/setupapi/setupapi.c w32/lib/mini.c,$(GUIFLAGS) -Os))
$(B)/SETUPAPI.DLL: $(SETUPAPI_OBJS)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0xBF3A0000 -Wl,-e,_DllMain@12 -o $@ $(SETUPAPI_OBJS) -lkernel32 -lgcc

# RPCRT4 (UUIDs, the proxy/stub DLL entry points, no marshalling) and
# IMM32 (no input method editors): what Windows Installer's MSI.DLL and
# MSIHND.DLL import (docs/VCREDIST.md). Shared arena, below OLEAUT32.

$(eval $(call pe_objects,RPCRT4,w32/rpcrt4/rpcrt4.c w32/lib/mini.c,$(GUIFLAGS) -Os))
$(B)/RPCRT4.DLL: $(RPCRT4_OBJS)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0xBF360000 -Wl,-e,_DllMain@12 -o $@ $(RPCRT4_OBJS) -lkernel32 -lgcc

$(eval $(call pe_objects,IMM32,w32/imm32/imm32.c w32/lib/mini.c,$(GUIFLAGS) -Os))
$(B)/IMM32.DLL: $(IMM32_OBJS)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0xBF370000 -Wl,-e,_DllMain@12 -o $@ $(IMM32_OBJS) -lkernel32 -lgcc

# MPR.DLL (the WNet functions of a system without a network client): what
# Delphi's VCL imports (ExpandUNCFileName). Shared arena, below OLEDLG.

$(eval $(call pe_objects,MPR,w32/mpr/mpr.c w32/lib/mini.c,$(GUIFLAGS) -Os))
$(B)/MPR.DLL: $(MPR_OBJS)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0xBF330000 -Wl,-e,_DllMain@12 -o $@ $(MPR_OBJS) -lkernel32 -lgcc

# TAPI32.DLL (the Telephony API of a system without a telephony device):
# what games with modem play import. Not in the shared arena: who has
# called lineInitialize is each process's own matter.

$(eval $(call pe_objects,TAPI32,w32/tapi32/tapi32.c w32/lib/mini.c,$(GUIFLAGS) -Os))
$(B)/TAPI32.DLL: $(TAPI32_OBJS)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0x73200000 -Wl,-e,_DllMain@12 -o $@ $(TAPI32_OBJS) -lkernel32 -lgcc

# LZ32.DLL: expanding files packed by COMPRESS.EXE (SZDD), for the
# installers of the time; process memory, its handle table is per process

$(eval $(call pe_objects,LZ32,w32/lz32/lz32.c w32/lib/mini.c,$(GUIFLAGS) -Os))
$(B)/LZ32.DLL: $(LZ32_OBJS)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0x73000000 -Wl,-e,_DllMain@12 -o $@ $(LZ32_OBJS) -lkernel32 -lgcc

# CTL3D32.DLL: the 3D-controls library of Windows 3.1-era programs, which
# leaves the look to the system on Windows 95 and 98

$(eval $(call pe_objects,CTL3D32,w32/ctl3d32/ctl3d32.c,$(GUIFLAGS) -Os))
$(B)/CTL3D32.DLL: $(CTL3D32_OBJS)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0x73100000 -Wl,-e,_DllMain@12 -o $@ $(CTL3D32_OBJS) -luser32 -lkernel32 -lgcc

# NTDLL.DLL: the few Rtl functions Windows 98's NTDLL offers, RtlUnwind
# forwarded to KERNEL32 (ADVPACK.DLL imports it, docs/VCREDIST.md)

$(eval $(call pe_objects,NTDLL,w32/ntdll/ntdll.c w32/lib/mini.c,$(GUIFLAGS) -Os))
$(B)/NTDLL.DLL: $(NTDLL_OBJS) w32/ntdll/ntdll.def
	$(MINGW) $(filter-out -Wl$(comma)--kill-at,$(GUIFLAGS)) -Os -Wl,--image-base,0xBF350000 -Wl,-e,_DllMain@12 -o $@ $(NTDLL_OBJS) w32/ntdll/ntdll.def -lkernel32 -lgcc

# KSUSER.DLL: kernel streaming's object creation for programs (docs/WDM.md)

$(eval $(call pe_objects,KSUSER,w32/ksuser/ksuser.c w32/lib/mini.c,$(GUIFLAGS) -Os))
$(B)/KSUSER.DLL: $(KSUSER_OBJS)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0xBF320000 -Wl,-e,_DllMain@12 -o $@ $(KSUSER_OBJS) -lkernel32 -lgcc

$(eval $(call pe_objects,WINSPOOL,w32/winspool/winspool.c w32/lib/mini.c,$(GUIFLAGS) -Os))
$(B)/WINSPOOL.DRV: $(WINSPOOL_OBJS)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0xBF3D0000 -Wl,-e,_DllMain@12 -o $@ $(WINSPOOL_OBJS) -lkernel32 -lgcc

# SHELL32.DLL (w32/shell32): ShellExecute, drag and drop, special
# folders, item ID lists, SHGetFileInfo, SHFileOperation, the folder
# browser, Shell_NotifyIcon; shared at 0BF400000h
SHELLSRC := $(wildcard w32/shell32/*.c) w32/lib/mini.c
$(B)/shell32.res.o: w32/shell32/shell32.rc w32/shell32/shell.h $(ICONS)
	@mkdir -p $(B)
	$(WINDRES) -o $@ $<

$(eval $(call pe_objects,SHELL32,$(SHELLSRC),$(GUIFLAGS) -Os))
$(B)/SHELL32.DLL: $(SHELL32_OBJS) $(B)/shell32.res.o w32/shell32/shell32.def
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0xBF400000 -Wl,-e,_DllMain@12 -Wl,--enable-stdcall-fixup -o $@ $(SHELL32_OBJS) $(B)/shell32.res.o w32/shell32/shell32.def -ladvapi32 -lcomctl32 -luser32 -lgdi32 -lkernel32 -lgcc

# COMDLG32.DLL (w32/comdlg32): Open/Save As, ChooseColor, ChooseFont,
# no printers; shared at 0BF480000h
CDLGSRC := $(wildcard w32/comdlg32/*.c) w32/lib/mini.c
$(B)/comdlg32.res.o: w32/comdlg32/comdlg32.rc w32/comdlg32/cdlg.h
	@mkdir -p $(B)
	$(WINDRES) -o $@ $<

$(eval $(call pe_objects,COMDLG32,$(CDLGSRC),$(GUIFLAGS) -Os))
$(B)/COMDLG32.DLL: $(COMDLG32_OBJS) $(B)/comdlg32.res.o
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0xBF480000 -Wl,-e,_DllMain@12 -o $@ $(COMDLG32_OBJS) $(B)/comdlg32.res.o -luser32 -lgdi32 -lkernel32 -lgcc

# COMCTL32.DLL (w32/comctl32): the common controls of version 4.72
# (status bar, toolbar, trackbar, progress, up-down, hot key, tabs,
# tooltips, list view, header, tree view, image lists, property sheets);
# shared at 0BF500000h
CCSRC := $(wildcard w32/comctl32/*.c) w32/lib/mini.c
$(B)/comctl32.res.o: w32/comctl32/comctl32.rc w32/comctl32/res.h
	@mkdir -p $(B)
	$(WINDRES) -o $@ $<

$(eval $(call pe_objects,COMCTL32,$(CCSRC),$(GUIFLAGS) -Os))
$(B)/COMCTL32.DLL: $(COMCTL32_OBJS) $(B)/comctl32.res.o w32/comctl32/comctl32.def
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0xBF500000 -Wl,-e,_DllMain@12 -Wl,--enable-stdcall-fixup -o $@ $(COMCTL32_OBJS) $(B)/comctl32.res.o w32/comctl32/comctl32.def -luser32 -lgdi32 -ladvapi32 -lkernel32 -lgcc

# Registry for Win32 programs: our ADVAPI32.DLL (no imports but KERNEL32),
# REGEDIT.EXE and the REGTEST.EXE program (MinGW C on our MSVCRT.DLL)

ADVAPI32_FLAGS := -O2 $(ARCH) -std=gnu11 -Wall -Wextra -Werror \
		-ffreestanding -fno-builtin -fno-tree-loop-distribute-patterns -nostdlib -shared \
		-fno-asynchronous-unwind-tables
$(eval $(call pe_objects,ADVAPI32,w32/advapi32/advapi32.c w32/lib/vendor.c,$(ADVAPI32_FLAGS)))
$(B)/ADVAPI32.DLL: $(ADVAPI32_OBJS)
	$(MINGW) $(ADVAPI32_FLAGS) -Wl,--image-base,0xBFE80000 -Wl,--kill-at -Wl,-e,_DllMain@12 \
		-Wl,--no-insert-timestamp -Wl,--major-os-version,4 -Wl,--minor-os-version,0 -s \
		-o $@ $(ADVAPI32_OBJS) -lkernel32 -lgcc
