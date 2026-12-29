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
$(eval $(call dosbin,W32RUN.COM,w32/w32run.asm))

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

KERNEL32_FLAGS := -Os $(call code_order_flags,KERNEL32.DLL) $(ARCH) -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter \
		-ffreestanding -fno-builtin -nostdlib -shared -fno-asynchronous-unwind-tables -Icommon -I$(B)
$(eval $(call pe_objects,KERNEL32,$(K32SRC),$(KERNEL32_FLAGS)))
$(B)/obj/KERNEL32/w32/kernel32/nls.o: $(B)/cptab.h
$(B)/obj/KERNEL32/w32/kernel32/dosvm.o: $(B)/dosvmstub.h
$(eval $(call code_order,KERNEL32.DLL,w32/kernel32/order.txt))
$(B)/KERNEL32.DLL: $(KERNEL32_OBJS) w32/kernel32/kernel32.def
	$(MINGW) $(KERNEL32_FLAGS) \
		-Wl,--image-base,0xBFF70000 -Wl,--kill-at -Wl,-e,_k32_entry -Wl,--disable-dynamicbase \
		-Wl,--no-insert-timestamp -Wl,--major-os-version,4 -Wl,--minor-os-version,0 -s \
		-o $@ $(KERNEL32_OBJS) w32/kernel32/kernel32.def -lgcc

$(eval $(call system_dll,MSVCRT.DLL,0x78000000,$(wildcard w32/msvcrt/*.c),,,-O2))
# CRTDLL.DLL: forwarders to MSVCRT.DLL (w32/crtdll/crtdll.def)
$(eval $(call system_dll,CRTDLL.DLL,0x78100000,w32/crtdll/crtdll.c,,w32/crtdll/crtdll.def))

# USER32.DLL and GDI32.DLL import only our KERNEL32 (no C library)
# The system DLLs sit in the shared arena (0B8000000h-0C0000000h, see
# w32/kernel32/proc.c), one copy for all processes, with room between
# them: GDI32 at 0BF800000h, USER32 at 0BF900000h, ADVAPI32 at 0BFE80000h,
# KERNEL32 at 0BFF70000h with W32RUN's boot stack just below it. A DLL
# that does not fit at its base is relocated into the process's own
# memory instead and is no longer shared.

VIDEO_CHIPS := $(addprefix w32/gdi32/,cirrus.c ct.c mach64.c neomagic.c radeon.c)
GDISRC := $(filter-out $(VIDEO_CHIPS),$(wildcard w32/gdi32/*.c)) w32/lib/advreg.c w32/lib/mini.c w32/lib/vendor.c

$(eval $(call code_order,GDI32.DLL,w32/gdi32/order.txt))
$(eval $(call system_dll,GDI32.DLL,0xBF800000,$(GDISRC),,,-O2 $(call code_order_flags,GDI32.DLL)))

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
$(eval $(call system_dll,W98TTF.DLL,0xBF000000,w32/w98ttf/ttlibc.c w32/lib/mini.c,,$(TTF_OBJS) $(FTOBJ)))

USERSRC := $(wildcard w32/user32/*.c) w32/lib/advreg.c w32/lib/mini.c w32/lib/vendor.c
$(eval $(call resource,user32,w32/user32/user32.rc $(ICONS)))

$(eval $(call code_order,USER32.DLL,w32/user32/order.txt))
$(eval $(call system_dll,USER32.DLL,0xBF900000,$(USERSRC),gdi32,$(B)/user32.res.o,$(call code_order_flags,USER32.DLL)))

# WINMM.DLL: multimedia timers, waveOut on the Sound Blaster, mixer, MIDI
# (w32/winmm), in the shared arena at 0BF600000h
SOUND_CHIPS := $(addprefix w32/winmm/,ac97.c wss.c sb.c spk.c fm.c)
WINMMSRC := $(filter-out $(SOUND_CHIPS),$(wildcard w32/winmm/*.c)) w32/lib/advreg.c w32/lib/mini.c w32/lib/vendor.c common/joy.c common/joymap.c common/isasound.c

$(eval $(call system_dll,WINMM.DLL,0xBF600000,$(WINMMSRC),,,-D_WINMM_))

# Small system DLLs that programs of the Windows 98 era link (Winamp,
# IrfanView): OLE32 (COM activation of in-process servers, task allocator,
# GUID strings),
# VERSION (file version resources), WSOCK32 (sockets without a network,
# WinSock 1.1 ordinals), WINSPOOL.DRV (no printers). All in the shared
# arena below WINMM.
$(eval $(call resource,ole32,w32/ole32/ole32.rc $(ICONS)))

$(eval $(call system_dll,OLE32.DLL,0xBF3C0000,w32/ole32/ole32.c w32/ole32/com.c w32/ole32/storage.c w32/ole32/embed.c w32/lib/mini.c,advapi32 user32 gdi32 uuid,$(B)/ole32.res.o))

$(eval $(call system_dll,VERSION.DLL,0xBF3E0000,w32/version/version.c w32/lib/mini.c))

$(eval $(call system_dll,WSOCK32.DLL,0xBF3F0000,w32/wsock32/wsock32.c w32/lib/mini.c,,w32/wsock32/wsock32.def))

# OLEAUT32 (BSTR, VARIANT, SAFEARRAY, type libraries), CFGMGR32 and SETUPAPI (device
# lists, empty for now): what benchmarks of the era import. Shared arena,
# below OLE32.
$(eval $(call system_dll,OLEAUT32.DLL,0xBF380000,w32/oleaut32/oleaut32.c w32/oleaut32/typelib.c w32/lib/mini.c,advapi32 user32 gdi32,w32/oleaut32/oleaut32.def))

# SHLWAPI (path, string and registry helpers) and OLEDLG (the OLE dialogs,
# all answering Cancel): what MFC 6 programs such as Worms Armageddon
# import. Shared arena.
$(eval $(call system_dll,SHLWAPI.DLL,0xBF3B0000,w32/shlwapi/shlwapi.c w32/lib/mini.c,advapi32 user32))

$(eval $(call system_dll,OLEDLG.DLL,0xBF340000,w32/oledlg/oledlg.c w32/lib/mini.c,user32,w32/oledlg/oledlg.def))

$(eval $(call system_dll,CFGMGR32.DLL,0xBF390000,w32/cfgmgr32/cfgmgr32.c w32/lib/mini.c w32/lib/vendor.c))

$(eval $(call system_dll,SETUPAPI.DLL,0xBF3A0000,w32/setupapi/setupapi.c w32/lib/mini.c))

# RPCRT4 (UUIDs, the proxy/stub DLL entry points, no marshalling) and
# IMM32 (no input method editors): what Windows Installer's MSI.DLL and
# MSIHND.DLL import (docs/VCREDIST.md). Shared arena, below OLEAUT32.
$(eval $(call system_dll,RPCRT4.DLL,0xBF360000,w32/rpcrt4/rpcrt4.c w32/lib/mini.c))

$(eval $(call system_dll,IMM32.DLL,0xBF370000,w32/imm32/imm32.c w32/lib/mini.c))

# MPR.DLL (the WNet functions of a system without a network client): what
# Delphi's VCL imports (ExpandUNCFileName). Shared arena, below OLEDLG.
$(eval $(call system_dll,MPR.DLL,0xBF330000,w32/mpr/mpr.c w32/lib/mini.c))

# TAPI32.DLL (the Telephony API of a system without a telephony device):
# what games with modem play import. Not in the shared arena: who has
# called lineInitialize is each process's own matter.
$(eval $(call system_dll,TAPI32.DLL,0x73200000,w32/tapi32/tapi32.c w32/lib/mini.c))
# RASAPI32.DLL: Dial-Up Networking without a modem, no devices or connections
$(eval $(call system_dll,RASAPI32.DLL,0x73300000,w32/rasapi32/rasapi32.c w32/lib/mini.c))

# LZ32.DLL: expanding files packed by COMPRESS.EXE (SZDD), for the
# installers of the time; process memory, its handle table is per process
$(eval $(call system_dll,LZ32.DLL,0x73000000,w32/lz32/lz32.c w32/lib/mini.c))

# CTL3D32.DLL: the 3D-controls library of Windows 3.1-era programs, which
# leaves the look to the system on Windows 95 and 98
$(eval $(call system_dll,CTL3D32.DLL,0x73100000,w32/ctl3d32/ctl3d32.c,user32))

# NTDLL.DLL: the few Rtl functions Windows 98's NTDLL offers, RtlUnwind
# forwarded to KERNEL32 (ADVPACK.DLL imports it, docs/VCREDIST.md)
$(eval $(call system_dll,NTDLL.DLL,0xBF350000,w32/ntdll/ntdll.c w32/lib/mini.c,,w32/ntdll/ntdll.def))

# MSIMG32.DLL: AlphaBlend, TransparentBlt, GradientFill
# (docs/cleanroom/msimg32.md), a copy for each process
$(eval $(call system_dll,MSIMG32.DLL,0x73A00000,w32/msimg32/msimg32.c w32/lib/mini.c,gdi32,w32/msimg32/msimg32.def,-O2))

# KSUSER.DLL: kernel streaming's object creation for programs (docs/WDM.md)
$(eval $(call system_dll,KSUSER.DLL,0xBF320000,w32/ksuser/ksuser.c w32/lib/mini.c))

$(eval $(call system_dll,WINSPOOL.DRV,0xBF3D0000,w32/winspool/winspool.c w32/winspool/stub98.c w32/lib/mini.c))

# SHELL32.DLL (w32/shell32): ShellExecute, drag and drop, special
# folders, item ID lists, SHGetFileInfo, SHFileOperation, the folder
# browser, Shell_NotifyIcon; shared at 0BF400000h
SHELLSRC := $(wildcard w32/shell32/*.c) w32/lib/com.c w32/lib/mini.c
$(eval $(call resource,shell32,w32/shell32/shell32.rc w32/shell32/shell.h $(ICONS)))

$(eval $(call system_dll,SHELL32.DLL,0xBF400000,$(SHELLSRC),advapi32 comctl32 user32 gdi32,$(B)/shell32.res.o w32/shell32/shell32.def))

# COMDLG32.DLL (w32/comdlg32): Open/Save As, ChooseColor, ChooseFont,
# no printers; shared at 0BF480000h
CDLGSRC := $(wildcard w32/comdlg32/*.c) w32/lib/mini.c
$(eval $(call resource,comdlg32,w32/comdlg32/comdlg32.rc w32/comdlg32/cdlg.h))

$(eval $(call system_dll,COMDLG32.DLL,0xBF480000,$(CDLGSRC),user32 gdi32,$(B)/comdlg32.res.o))

# COMCTL32.DLL (w32/comctl32): the common controls of version 4.72
# (status bar, toolbar, trackbar, progress, up-down, hot key, tabs,
# tooltips, list view, header, tree view, image lists, property sheets);
# shared at 0BF500000h
CCSRC := $(wildcard w32/comctl32/*.c) w32/lib/mini.c
$(eval $(call resource,comctl32,w32/comctl32/comctl32.rc w32/comctl32/res.h))

$(eval $(call system_dll,COMCTL32.DLL,0xBF500000,$(CCSRC),user32 gdi32 advapi32,$(B)/comctl32.res.o w32/comctl32/comctl32.def))

# Registry for Win32 programs: our ADVAPI32.DLL (no imports but KERNEL32),
# REGEDIT.EXE and the REGTEST.EXE program (MinGW C on our MSVCRT.DLL)
$(eval $(call system_dll,ADVAPI32.DLL,0xBFE80000,w32/advapi32/advapi32.c w32/lib/vendor.c,,,-O2))
