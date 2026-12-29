# Test programs and probes. mk/rules.mk has the templates: window, console,
# dll and crt (Win32), dosbin and dosc (DOS), vxd, ow (Open Watcom).

# DOS test programs: tests/foo.asm -> FOO.COM
TESTS := v86test xmstest emstest vcpitest arbtest pictest dpmitest nestprob ldtprob vmtest doswtest moustest gfxtest winxtest cliptest vxdtest doshang sbtest hdtest fslock ifsdos cddos cdport lfndos fddos fatdos serdos done
TESTCOMS := $(addprefix $(B)/,$(addsuffix .COM,$(shell echo $(TESTS) | tr a-z A-Z)))
$(foreach p,$(join $(notdir $(TESTCOMS)),$(TESTS:%=:%)),$(eval $(call dosbin,$(word 1,$(subst :, ,$p)),tests/$(word 2,$(subst :, ,$p)).asm)))
# ldtprob.asm as a Win16 program too
$(eval $(call dosbin,LDTPROBW.EXE,tests/ldtprob.asm,-DWIN16))

# FM's copy and move, with failures (docs/testing/shell.md): FM.EXE's source
# in a test program
$(eval $(call window,FMTEST,tests/fmtest.c $(B)/fm.res.o))
# The same for SHELL32's SHFileOperation. The compiler lists the headers
# of the last source only.
$(eval $(call window,SHFTEST,w32/lib/mini.c tests/shftest.c))

# --- Probes that also run on Windows 98 -----------------------------------
# $(call probe,NAME,tools/ source without .c,flags,libraries,prerequisites)
probe = $(call window,$1,tools/$2.c $5,$3,$4)

$(eval $(call probe,W32PROBE,w32probe/w32probe))
# The benchmark for a real laptop, in its Windows and in win98rw (docs/BENCH.md).
$(eval $(call probe,W98BENCH,w98bench/w98bench))
$(eval $(call probe,W98BNCHX,w98bench/w98bench,-DWITH_DIRECTX))
# Same desktop test on Windows 98 and win98rw (docs/TESTING.md).
$(eval $(call probe,DISPCHK,dispchk/dispchk))
# Drawing on the screen through the driver (docs/testing/gd5429.md).
$(eval $(call probe,SCRPAINT,scrpaint/scrpaint))
# Display modes (docs/TESTING.md).
$(eval $(call probe,MODEPROBE,modeprobe/modeprobe,,advapi32))
# SMART requests through SE's SMARTVSD.VXD (docs/testing/drivers.md).
$(eval $(call probe,SMRTPROB,smartprobe/smartprobe))
# The display adapter's registry keys (docs/testing/display-ids.md).
$(eval $(call probe,DEVPROBE,devprobe/devprobe,,advapi32))
# DirectDraw video memory management (docs/TESTING.md).
$(eval $(call probe,VMPROBE,vmprobe/vmprobe,,ddraw))
# Direct3D through the display driver's HAL (docs/directx/d3d.md).
$(eval $(call probe,D3DPROBE,d3dprobe/d3dprobe,,ddraw))
# Answers of DirectDraw and Direct3D to unusual calls (docs/directx/winetest.md).
$(eval $(call probe,DDRULES,ddrules/ddrules,,ddraw))
# OpenGL through the display driver's client driver (docs/cleanroom/opengl.md).
$(eval $(call probe,GLPROBE,glprobe/glprobe,,opengl32))
# Focus and device windows of DirectDraw (docs/directx/ddraw.md).
$(eval $(call probe,COOPWIN,coopwin/coopwin,,ddraw))
# DirectDraw's answers with a display driver that has no HAL.
$(eval $(call probe,NOHAL,nohal/nohal,,ddraw))
# DirectDraw HAL start (DriverInit) from Win32 on the active screen.
$(eval $(call probe,DIPROBE,diprobe/diprobe))
# Nonlocal (AGP) video memory (docs/cleanroom/gart.md).
$(eval $(call probe,NLPROBE,nlprobe/nlprobe,,ddraw advapi32))
# Flip, FlipToGDISurface and GetScanLine (docs/TESTING.md).
$(eval $(call probe,FLIPPROBE,flipprobe/flipprobe,,ddraw))
# The descriptor that Lock and GetSurfaceDesc give back (docs/directx/ddraw.md).
$(eval $(call probe,LOCKPROBE,lockprobe/lockprobe,,ddraw))
# The PLAY AUDIO MSF range of MCI cdaudio (docs/testing/sound.md).
$(eval $(call probe,CDAPROBE,cdaprobe/cdaprobe,,winmm))
# The device IDs MCI gives out (docs/testing/sound.md).
$(eval $(call probe,MCIPROBE,mciprobe/mciprobe,,winmm))
# GDI's colours under a DirectDraw palette (docs/TESTING.md).
$(eval $(call probe,PALPROBE,palprobe/palprobe,,ddraw))
# Off-screen video memory surfaces to the primary (docs/TESTING.md).
$(eval $(call probe,VSPROBE,vsprobe/vsprobe,,ddraw))
# Lost surfaces, Restore and free video memory (docs/TESTING.md).
$(eval $(call probe,LOSTPROBE,lostprobe/lostprobe,,ddraw))
# Alt+Tab, focus and palette around full screen (docs/TESTING.md).
$(eval $(call probe,FSPROBE,fsprobe/fsprobe,,ddraw))
# The primary after exclusive mode, the pointer in what is read from the
# screen and the taskbar behind full-screen windows (docs/testing/display.md).
$(eval $(call probe,SCRPROBE,scrprobe/scrprobe,,ddraw dinput dxguid))
# What DirectInput's calls cost (docs/directx/dinput.md).
$(eval $(call probe,DINSPEED,dinspeed/dinspeed,,dinput dxguid))
# A game port joystick through WINMM and DirectInput (docs/directx/dinput.md).
$(eval $(call probe,JOYPROBE,joyprobe/joyprobe,,winmm dinput dxguid advapi32))
# The foreground lock and the taskbar's buttons (docs/TESTING.md).
$(eval $(call probe,TASKPROB,taskprobe/taskprobe))
# Hot keys and the Windows key's combinations (docs/testing/shell.md).
$(eval $(call probe,HOTKPROB,hotkprob/hotkprob))
# What a program's windows get when it ends (docs/testing/win32.md).
$(eval $(call probe,EXITPROB,exitprobe/exitprobe))
# A program's own stack overflow (docs/testing/win32.md).
$(eval $(call probe,STKPROBE,stkprobe/stkprobe,-mno-stack-arg-probe))
# A window's clipper on the shared primary (docs/TESTING.md).
$(eval $(call probe,WCLPROBE,wclprobe/wclprobe,,ddraw))
# Deferred 3D settings and window focus of DirectSound (docs/testing/sound.md).
$(eval $(call probe,DSPROBE,dsprobe/dsprobe,,dsound winmm))
# A sound driver's own mixing buffers in DirectSound (docs/testing/sound.md).
$(eval $(call probe,DSHWPROB,dshwprob/dshwprob,,dsound winmm))
# What DirectSound and DirectMusic cost a game (docs/testing/sound.md).
$(eval $(call probe,DSCOST,dscost/dscost,,dsound ole32 uuid winmm))
# Primary gamma caps and results (docs/TESTING.md).
$(eval $(call probe,GAMPROBE,gamprobe/gamprobe))

# The environment and STARTUPINFO a started program gets, with its 16-bit
# and DOS children (docs/testing/win32.md).
$(eval $(call probe,STRTPROB,startprob/startprob))
$(eval $(call ow,STRTPRBW.EXE,tools/startprob/strtprbw.c,$(OWWIN),windows))
$(eval $(call dosbin,STRTPRBD.COM,tools/startprob/strtprbd.asm))

# The disc in the CD-ROM drive changed, taken out or with audio tracks, seen
# by Win32 and DOS programs (docs/cleanroom/isofs.md, the G05 comparisons).
$(eval $(call probe,CDSWAP,cdswap/cdswap,,winmm))
$(eval $(call dosc,CDSWAPD.COM,tools/cdswap/cdswapd.c))
$(eval $(call vxd,CDQUERY.VXD,CDQUERY,tests/cdquery.asm))

# A big program started from a CD: its start, and what becomes of it when its
# disc goes (docs/testing/win32.md, scripts/cdpage.sh). 8 MiB: not in images.
$(B)/cdpage.bin: tools/cdpage/mkpages.py
	@mkdir -p $(B)
	python3 $< $@ 2048
$(eval $(call probe,CDPAGE,cdpage/cdpage,-DPAGES_BIN='"$(B)/cdpage.bin"',,$(B)/cdpage.bin))

# What GDI draws, against tables of Windows 98 SE. With /C each is a check in
# the main run: pens, hatched brushes, colours, paths, raster fonts and
# turned text (docs/cleanroom/pens.md, hatches.md, colours.md, paths.md,
# raster-fonts.md, rotated-text.md).
$(eval $(call probe,PENPROBE,penprobe/penprobe))
$(eval $(call probe,HATCHPRB,hatchprb/hatchprb))
$(eval $(call probe,MSIMGPRB,msimgprb/msimgprb))
$(eval $(call probe,CLRPROBE,clrprobe/clrprobe))
$(eval $(call probe,PATHPRB,pathprb/pathprb))
$(B)/fontprb.h: tools/mkfon.py tools/mkcp.py
$(B)/fontprb.h $(B)/rotprb.h: $(B)/%.h: tools/%/mkfont.py
	@mkdir -p $(B)
	python3 $< > $@
$(eval $(call probe,FONTPRB,fontprb/fontprb,-I$(B),,$(B)/fontprb.h $(B)/rotprb.h))
$(eval $(call probe,ROTPRB,rotprb/rotprb,-I$(B),,$(B)/fontprb.h $(B)/rotprb.h))

# The less common exports of KERNEL32 and GDI32; APIPROBE /C is the check in
# the main run (docs/testing/win32.md). APIPROBD.COM is its DOS side: SUBST
# drives as a DOS program sees and makes them.
$(eval $(call window,APIPROBE,$(filter-out %/apiprobd.c,$(wildcard tools/apiprobe/*.[ch])),,advapi32))
$(eval $(call dosc,APIPROBD.COM,tools/apiprobe/apiprobd.c))

# DLLs of the same name (docs/testing/win32.md): the probe, the DLL it
# copies, one that imports DLLPRBC.DLL, and a program with such imports.
$(B)/dllprobe/dllprbc.a: tools/dllprobe/dllprobe.c
	@mkdir -p $(@D)
	printf 'LIBRARY DLLPRBC.DLL\nEXPORTS\nWhoC@0\n' > $(@D)/dllprbc.def
	$(MINGW:gcc=dlltool) -k -d $(@D)/dllprbc.def -l $@
$(B)/dllprobe/dllprba.res.o: tools/dllprobe/dllprba.rc
	@mkdir -p $(@D)
	$(WINDRES) -o $@ $<
$(eval $(call dll,DLLPRBA.DLL,tools/dllprobe/dllprba.c $(B)/dllprobe/dllprba.res.o,-Wl$(comma)--kill-at))
$(eval $(call dll,DLLPRBB.DLL,tools/dllprobe/dllprba.c $(B)/dllprobe/dllprbc.a,-Wl$(comma)--kill-at -DUSER))
# KERNEL32 before VERSION: its import library has VerLanguageName too, and the
# log of Windows 98 (dllref.h) is of a program that takes it from there
$(eval $(call probe,DLLPRBS,dllprobe/dllprobe,-e _start@4 -DSTATIC,kernel32 version ddraw,$(B)/dllprobe/dllprbc.a))
$(eval $(call probe,DLLPROB,dllprobe/dllprobe,-e _start@4))

# H13: what a property sheet or wizard tells its pages and where it puts
# its controls
$(eval $(call resource,sheetprb,tools/sheetprb/sheetprb.rc))
$(eval $(call console,SHEETPRB,tools/sheetprb/sheetprb.c $(B)/sheetprb.res.o,,comctl32))

# --- Pauses, waits and speed (tools/diskbg), not on the system disk --------
# $(call diskbg,NAME,source without .c,flags,libraries,prerequisites)
diskbg = $(call console,$1,tools/diskbg/$2.c $5,$3,$4)
DISKBG := WAITPROB:waitprobe INIRACE:inirace WRITEC:writecheck WRITEPAS:writepass NODECAP:nodecap \
	FSDCAP:fsdcap IOLIFE:iolife FAULTCHK:faultchk MEMCHECK:memcheck FILECTRL:filectrl \
	LOADTEST:loadtest LOADRACE:loadrace LOADFAIL:loadfail LDOWNER:ldowner VXDWAIT:vxdwait
# What a program keeps of the CPU while the cache goes to the disk, and the
# disk's read speed (docs/BENCH.md, "The disk by interrupt")
DISKBG += DISKBG:diskbg
# H03: pauses of first loads and a program start (scripts/loadgap.sh); H02b:
# of writes and flushes, and how long a program waits when it writes files
# (scripts/flushgap.sh); H08b: of one long call that computes in a system
# DLL (scripts/wndgap.sh)
DISKBG += LOADGAP:loadgap FLUSHGAP:flushgap FSDWAIT:fsdwait WRITESPD:writespd SWAPGAP:swapgap CALLGAP:callgap
# scripts/wndgap.sh PROBE=NAME. Pauses of window operations (WNDGAP) and of
# drawing (GDIGAP); how the processor is divided between programs
# (CPUSHARE); how soon a thread runs that waits for a busy one's signal
# (SIGNALS), and one of a lower priority than a busy one (LOWPRIO); time and
# pixels of InvertRect and DrawFocusRect (INVPROBE);
# time of DrawText (TEXTTIME), of a window with a picture of what is below
# (SAVETIME), of a list view (LVTIME), of paths, curves and regions
# (CURVTIME); checksums of random drawing, the same on two builds of GDI32
# (DRAWSUM)
DISKBG += WNDGAP:wndgap GDIGAP:gdigap CPUSHARE:cpushare SIGNALS:signals LOWPRIO:lowprio LAPPROBE:lapprobe INVPROBE:invprobe \
	TEXTTIME:texttime SAVETIME:savetime CURVTIME:curvtime DRAWSUM:drawsum
$(foreach p,$(DISKBG),$(eval $(call diskbg,$(word 1,$(subst :, ,$p)),$(word 2,$(subst :, ,$p)))))
$(eval $(call diskbg,LVTIME,lvtime,,comctl32))

$(eval $(call dosbin,FAULTDOS.COM,tools/diskbg/faultdos.asm))
$(eval $(call dosbin,FLUSHDOS.COM,tools/diskbg/flushdos.asm))
$(eval $(call dll,LDGATE.DLL,tools/diskbg/ldowner.c,-DH03_GATE_DLL -e _entry@12))
$(eval $(call dll,WAITDLL.DLL,tools/diskbg/waitdll.c,-e _entry@12))
$(eval $(call vxd,WAITVXD.VXD,WAITVXD,tools/diskbg/waitvxd.asm,,,--dynamic))

# H03b forced exit uses the same guest names as the normal exit test.
# Stage this set separately. Keep the preferred base from the SE comparison.
$(eval $(call diskbg,forced/LDOWNER,ldforce))
$(eval $(call diskbg,forced/O9REPORT,ldreport))
$(eval $(call dll,forced/LDGATE.DLL,tools/diskbg/ldforce.c,-DH03_GATE_DLL -e _entry@12 \
	-Wl$(comma)--exclude-all-symbols$(comma)--image-base$(comma)0x6a540000))

# LOADGAP's DLLs. The first two want the same place.
define loadgap_dll
$(call dll,$1.DLL,tools/diskbg/loadgap.c,-DLG_DLL -e _entry@12 -Wl$(comma)--image-base$(comma)$2)
endef
$(foreach d,LGONE LGTWO LGFOUR,$(eval $(call loadgap_dll,$d,0x6a700000)))
$(eval $(call loadgap_dll,LGTHREE,0x6a800000))
$(B)/LGEXE.EXE: tools/diskbg/loadgap.c $(B)/LGFOUR.DLL
	$(MINGW) $(TESTFLAGS) $(TESTLINK) -Wl,--subsystem,console:4.0 -DLG_EXE -e _start@0 -o $@ $^ $(GUESTLIBS)
LOADGAP_FILES := $(addprefix $(B)/,LOADGAP.EXE LGONE.DLL LGTWO.DLL LGTHREE.DLL LGFOUR.DLL LGEXE.EXE)
loadgap-files: $(LOADGAP_FILES)
.PHONY: loadgap-files

# Optional H03 controls. LOADFAIL publishes LFNEED.DLL only after two refusals.
$(eval $(call dll,LOADPEER.DLL,tools/diskbg/loadtest.c,-DH03_PEER -e _entry@12 -Wl$(comma)--image-base$(comma)0x65000000))
# dlltool derives import symbols from -l. Keep the DLL import order
# independent of the name and depth of the build directory.
$(B)/lfneed.a: tools/diskbg/lfneed.def
	@mkdir -p $(B)
	cd $(B) && $(MINGW:gcc=dlltool) -d "$(abspath $<)" -l lfneed.a
$(B)/LFBAD.DLL: tools/diskbg/lffixture.c $(B)/lfneed.a
	cd $(B) && $(MINGW) $(TESTFLAGS) $(TESTLINK) -shared -e _DllMain@12 -DNEEDS_PROVIDER -Wl,--image-base,0x67000000 \
		-o $(@F) "$(abspath $<)" lfneed.a -lkernel32 -lgcc
$(eval $(call dll,LFNEED.BIN,tools/diskbg/lffixture.c,-DPROVIDER -Wl$(comma)--image-base$(comma)0x66000000))

# $(call shared_dll,FILE,source,sections to share): a DLL that must be
# relocated and shares its data. Depending on the MinGW toolchain .idata may
# be read-only, so mark it shared too.
define shared_dll
$(call dll,$1,$2,-Wl$(comma)--image-base$(comma)0xC1000000)
	$(MINGW:gcc=objcopy) --set-section-flags .bss=alloc$3 \
		--set-section-flags .data=alloc,load,data,contents,share \
		--set-section-flags .idata=alloc,load,data,contents,share $$@
endef
$(eval $(call shared_dll,LFSHARE.DLL,tools/diskbg/lffixture.c,$(comma)share))
$(eval $(call shared_dll,LFPRIV.DLL,tools/diskbg/lffixture.c))

# --- GUITEST and its parts -------------------------------------------------
$(B)/guitest.res.o: tests/guitest.rc tools/mkres.py
	@mkdir -p $(B)
	python3 tools/mkres.py $(B)/guitest.ico $(B)/guitest.bmp
	$(WINDRES) -I $(B) -o $@ $<

# Keep the test at i486 on every CPU. Recompile just the changed group.
GUISRC := tests/guitest.c $(wildcard tests/guitest/*.c)
GUIOBJ := $(patsubst tests/%.c,$(B)/obj/%.o,$(GUISRC))
DEPFILES += $(GUIOBJ:.o=.d)
$(GUIOBJ): $(B)/obj/%.o: tests/%.c mk/tests.mk mk/toolchain.mk
	@mkdir -p $(@D)
	$(MINGW) $(TESTFLAGS) $(DEPFLAGS) -c -o $@ $<
$(B)/GUITEST.EXE: $(GUIOBJ) $(B)/guitest.res.o
	$(MINGW) -nostdlib -s -e _start@0 $(TESTLINK) -Wl,--subsystem,windows:4.0 -o $@ $^ $(GUESTLIBS)

# One group of GUITEST's checks alone (-DALONE), for Windows 98 too. Most
# print their records, from which the tables in the sources were made.
GUIPARTS := SENDTEST:sends TURNTEST:turns DEFERTST:defer EDITTEST:edits FIELDTST:fields FLDMENU:fieldmenu \
	CLICKTST:clicks WNDSTATE:states DRAWTEST:texts DLGTEST:dialogs LISTTEST:lists CCTEST:commctl \
	LVTEST:listview TOOLKEYS:toolkeys CCEVENT:ccevents TABSIZES:tabsizes FRAMECTL:framectl \
	SCROLBAR:scrollbar COMBOLK:combolook PARTEST:params UPDTEST:updates MOVETEST:moves SAVETEST:saves \
	MDITEST:mdi PAINTTEST:paints TYPETEST:typing SMALLCTL:smallctl FORMATS:formats PAGETEST:pager
$(foreach p,$(GUIPARTS),$(eval $(call console,$(word 1,$(subst :, ,$p)),tests/guitest/$(word 2,$(subst :, ,$p)).c,-DALONE)))

# text as a whole string, on the screen and on bitmaps
$(eval $(call console,STRINGS,tests/strings.c))

# --- Win32 system tests ----------------------------------------------------
$(eval $(call console,W32TEST,tests/w32test.c))
# the DLLs W32TEST loads: one that can refuse to load, one whose import is
# missing, two that are relocated, with and without a shared counter
$(eval $(call dll,W32TDLL.DLL,tests/w32tdll.c))
$(eval $(call shared_dll,W32TSHR.DLL,tests/w32tdll.c,$(comma)share))
$(eval $(call shared_dll,W32TMIX.DLL,tests/w32tdll.c))
# Name the test import library directly. Searching B for -lkernel32 can
# pick up the guest DLL before the toolchain import library.
$(B)/libnosuch.a: tests/nosuch.def
	@mkdir -p $(B)
	$(MINGW:gcc=dlltool) -d $< -l $@
$(eval $(call dll,W32TDL2.DLL,tests/w32tdll.c $(B)/libnosuch.a,-DNEEDS_MISSING))
# W32PROP.DLL: a 32-bit device property page provider for CONTROL /T
$(eval $(call dll,W32PROP.DLL,tests/w32prop/w32prop.c,-Wl$(comma)--kill-at,comctl32))
$(eval $(call console,CONTEST,tests/contest.c))
$(eval $(call crt,CRTTEST,tests/crttest.c))
# WINXW.EXE: the Win32 program WINXTEST.COM starts from a DOS window
$(eval $(call window,WINXW,tests/winxw.c))
# national language support: code pages, locales, resources by language, fonts
$(eval $(call resource,nlstest,tests/nlstest.rc))
$(eval $(call console,NLSTEST,tests/nlstest.c $(B)/nlstest.res.o))
# TrueType fonts (w32/gdi32/ttf.c, W98TTF.DLL); the Liberation fonts it
# uses come from scripts/ttfonts.sh
$(eval $(call console,TTTEST,tests/tttest.c))
$(B)/ttf/LSANS.TTF: scripts/ttfonts.sh
	B=$(B) bash scripts/ttfonts.sh
	@touch $@
# a DOS window opened and closed eleven times, with free memory after each
# close (make test-dosloop: the 486 with 8 MiB)
$(eval $(call window,DOSCYCLE,tests/doscycle.c))
# DOS programs a console program starts
$(eval $(call console,CONDOS,tests/condos.c))
$(eval $(call dosbin,CONDKID.COM,tests/condkid.asm))
# the GDI objects of a program that ended without deleting them
$(eval $(call window,GDIEND,tests/gdiend.c,,comctl32 shell32))
# paging to the swap file (kernel/swap.c, docs/SWAP.md)
$(eval $(call console,SWAPTEST,tests/swaptest.c))
# an image too big for any memory (the shell's no-memory box)
$(eval $(call window,BIGIMG,tests/bigimg.c))
# a DOS program with DPMI gets the machine (docs/DOSRUN.md)
$(eval $(call console,DRUNTEST,tests/druntest.c))
# the Win32 debugging API (w32/kernel32/debug.c)
$(eval $(call console,DBGTEST,tests/dbgtest.c))
# Win32 files on the kernel's own disk, with FSLOCK.COM (the volume lock);
# both on the test run's IDE disk, in C:\FS
$(eval $(call crt,FSTEST,tests/fstest.c))
$(eval $(call console,FATW32,tests/fatw32.c))
# names, aliases, times and a full disk on a FAT volume (scripts/fatvol.sh)
$(eval $(call console,FATVOL,tests/fatvol.c))
# the disk of a removable drive changed under it (scripts/volswap.sh)
$(eval $(call console,VOLSWAP,tools/volswap/volswap.c))
# long names, a full and a write-protected diskette (the same script)
$(eval $(call console,FLOPPRB,tools/flopprb/flopprb.c))
# a CD-ROM through the kernel's ATAPI driver and ISO 9660 (kernel/isofs.c)
$(eval $(call crt,CDW32,tests/cdw32.c,,winmm))
# a disk and a CD-ROM drive on one IDE channel (scripts/cdshare.sh)
$(eval $(call crt,CDSHARE,tests/cdshare.c))
# the calls Winamp 2 and IrfanView need, on all the new DLLs
$(eval $(call resource,apptest,tests/apptest.rc))
$(eval $(call crt,APPTEST,tests/apptest.c tests/apptest/filedlg.c tests/apptest/colorfont.c tests/apptest/filedlg.h $(B)/apptest.res.o,-Wno-cast-function-type,\
	comctl32 comdlg32 shell32 ole32 uuid version wsock32 winspool user32 gdi32))
# COM activation in OLE32, with COMTDLL.DLL as the server
$(eval $(call dll,COMTDLL.DLL,tests/comtdll.c,-Wl$(comma)--kill-at,advapi32 uuid))
$(eval $(call crt,COMTEST,tests/comtest.c,,oleaut32 ole32 shell32 user32 advapi32 version uuid))
$(eval $(call crt,REGTEST,tests/regtest.c,,advapi32))

# --- Sound, input and video ------------------------------------------------
$(eval $(call console,SNDTEST,tests/sndtest.c,,winmm))
$(eval $(call console,DSTEST,tests/dstest.c,,dsound winmm))
# sound that goes on while its program sleeps or another one takes the processor
$(eval $(call console,SNDGAP,tests/sndgap.c,,winmm))
# waveIn and DirectSound capture; /R records QEMU's input
$(eval $(call console,RECTEST,tests/rectest.c,,dsound winmm))
$(eval $(call console,DMTEST,tests/dmtest.c,,ole32 uuid winmm))
# MIDI input (midiIn*) from W16MID.DRV or, with /S, from the bench's scripted
# MIDI source on port EAh (86Box, docs/testing/sound.md)
$(eval $(call console,MIDITEST,tests/miditest.c,,winmm))
$(eval $(call window,DITEST,tests/ditest.c,,dinput8 dinput winmm advapi32 dxguid uuid))
$(eval $(call window,AVITEST,tests/avitest.c,,avifil32 msvfw32 msacm32 winmm uuid))
$(eval $(call window,QZTEST,tests/qztest.c,,ole32 advapi32 ddraw avifil32 msvfw32 strmiids uuid))

# --- Display and Direct3D --------------------------------------------------
$(eval $(call window,DXTEST,tests/dxtest.c,,ddraw uuid))
# DXTEST's checks of a display driver's own HAL (test.img only)
$(eval $(call window,HALTEST,tests/dxtest.c,-Wno-unused-function -DDXTEST_HAL,ddraw uuid))
# OpenGL in software; OPENGL32.DLL with the test display driver's OpenGL driver
$(eval $(call window,GLSOFT,tests/glsoft.c,,opengl32))
$(eval $(call window,GLTEST,tests/gltest.c,,glu32 opengl32 advapi32))
$(eval $(call dll,GLTICD.DLL,tests/glticd.c,-Wl$(comma)--kill-at))
# DirectDraw overlays (video.img, with W98RW_DDOVERLAY=soft)
$(eval $(call window,OVLTEST,tests/ovltest.c,,ddraw uuid))
# our chip drivers' 2D accelerator (w32/gdi32/accel.c)
$(eval $(call console,ACCTEST,tests/acctest.c))
$(eval $(call window,D3DTEST,tests/d3dtest.c,-O2,ddraw uuid))
$(eval $(call window,D3D8TEST,tests/d3d8test.c,-O2,d3d8 uuid))
$(eval $(call window,D3D9TEST,tests/d3d9test.c,-O2,d3d9 uuid))
$(eval $(call window,RMTEST,tests/rmtest.c,-O2,d3drm ddraw dxguid uuid))

# --- Devices and drivers ---------------------------------------------------
# the kernel's serial port (kernel/com.c, docs/SERIAL.md)
$(eval $(call console,SERTEST,tests/sertest.c))
# the kernel's USB stack (kernel/usb*.c, docs/USB.md)
$(eval $(call console,USBTEST,tests/usbtest.c))
# power management through the APM BIOS (kernel/apm.c)
$(eval $(call console,APMTEST,tests/apmtest.c))
# the kernel's services for ring-3 chip drivers (kernel/kdrv.c)
$(eval $(call console,KDRVTEST,tests/kdrvtest.c))

# Native images: they keep relocations and get no Windows version.
NATIVEFLAGS = $(TESTFLAGS) -Wno-multichar -shared -Wl,--subsystem,native -Wl,-e,_DriverEntry@8 \
	-Wl,--image-base,0x10000 -Wl,--enable-reloc-section -Wl,--no-insert-timestamp
# GARTTEST.EXE and TESTMP.PCI: AGP memory through the kernel's GART
# services on a pretend GART miniport for QEMU's host bridge
# (docs/cleanroom/gart.md); the miniport imports PCI.DLL like Windows 98's
$(eval $(call console,GARTTEST,tests/garttest.c))
$(B)/gart/libpci.a: tests/gart/pcilib.def
	@mkdir -p $(@D)
	$(MINGW:gcc=dlltool) -d $< -l $@
$(B)/TESTMP.PCI: tests/gart/testmp.c tests/gart/testmp.def $(B)/gart/libpci.a
	$(MINGW) $(NATIVEFLAGS) -o $@ $^ -lntoskrnl -lgcc
# WDMTEST.EXE and TESTWDM.SYS: a WDM driver on QEMU's edu device, and a
# program using it (docs/WDM.md); the driver is built like any WDM driver,
# against mingw-w64's DDK headers and import libraries
$(eval $(call console,WDMTEST,tests/wdmtest.c))
$(B)/TESTWDM.SYS: tests/wdm/testwdm.c tests/wdm/testwdm.h
	@mkdir -p $(B)
	$(MINGW) $(NATIVEFLAGS) -I$(DDKINC) -o $@ $< -lntoskrnl -lhal -lgcc
# a driver whose import is missing from the module loaded for it
$(B)/libtwdep.a: tests/wdm/twdep.def
	@mkdir -p $(B)
	$(MINGW:gcc=dlltool) -d $< -l $@
$(B)/TWFAIL.SYS: tests/wdm/twfail.c $(B)/libtwdep.a
	$(MINGW) $(NATIVEFLAGS) -o $@ $^ -lgcc
$(B)/TWDEP.SYS: tests/wdm/twfail.c
	@mkdir -p $(B)
	$(MINGW) $(NATIVEFLAGS) -DTWDEP -Wl,--kill-at -o $@ $< -lgcc
# a driver whose DriverEntry fails
$(B)/TWNO.SYS: tests/wdm/twno.c $(B)/libtwdep.a
	$(MINGW) $(NATIVEFLAGS) -I$(DDKINC) -o $@ $^ -lntoskrnl -lgcc
$(eval $(call console,KSTEST,tests/kstest.c,,setupapi ksuser))
# when a render pin's writes complete, and its position (docs/WDM.md)
$(eval $(call console,KSPOS,tests/kspos.c,,setupapi ksuser))
# DirectMusic events through AC97WDM.SYS's DirectMusic loop (docs/WDM.md)
$(eval $(call console,DMKSTEST,tests/dmkstest.c,,setupapi ksuser))

# --- VxDs ------------------------------------------------------------------
$(eval $(call vxd,TESTVXD.VXD,TESTVXD,tests/testvxd.asm))
$(eval $(call vxd,VDDFAIL.VXD,TESTVXD,tests/testvxd.asm,,-DVDDFAIL))
$(eval $(call vxd,SBUPDATE.VXD,SBUPDATE,tests/testvxd.asm,,-DSBUPDATE,--dynamic))
# an IOS value-added driver, loaded by the kernel's IOS from test.img's
# C:\SYSTEM\IOSUBSYS (kernel/ios.c)
$(eval $(call vxd,IOSTEST.VXD,IOSTEST,tests/iostest.asm,,,--dynamic))
# DeviceIoControl from Win32 to a VxD (docs/cleanroom/dioc.md)
$(eval $(call console,DIOCTEST,tests/dioctest.c))
$(eval $(call vxd,DIOCTEST.VXD,DIOCTEST,tests/dioctest.asm,,,--dynamic))
# DirectSound on a driver that mixes sound buffers itself, without a card
$(eval $(call console,DSHWTEST,tests/dsdrv/dshwtest.c,,dsound winmm user32 advapi32))
$(eval $(call vxd,DSDRV.VXD,DSDRV,tests/dsdrv/vxd.asm,tests/dsdrv/dsdrv.c,,--dynamic))
# a file system driver for IFSMgr; IFSW32.EXE reads its files from Win32
$(eval $(call vxd,IFSTEST.VXD,IFSTEST,tests/ifstest.asm,tests/ifstest.c))
$(eval $(call crt,IFSW32,tests/ifsw32.c))
# a static VxD calling NTKERN's VxD services
$(eval $(call vxd,NTKTEST.VXD,NTKTEST,tests/ntktest.asm,tests/ntktest.c))
# SVCTEST and DEVTEST (.VXD, .COM): services of the VMM and of the devices
# next to it that the driver packs' sound and display VxDs call, on win98rw
# and on Windows 98 SE
$(eval $(call vxd,SVCTEST.VXD,SVCTEST,tests/svctest/vxd.asm,tests/svctest/svctest.c))
$(eval $(call vxd,DEVTEST.VXD,DEVTEST,tests/svctest/dev.asm,tests/svctest/devtest.c))
$(eval $(call dosbin,SVCTEST.COM,tests/svctest/dos.asm))
$(eval $(call dosbin,DEVTEST.COM,tests/svctest/devdos.asm))

# AUTOTEST.EXE: what the desktop starts (docs/AUTOSTART.md)
$(eval $(call window,AUTOTEST,tests/autostart/autotest.c,,ole32 uuid))

# APPYTEST.EXE, APPYTST.VXD, APPYDRV.DRV and APPYREF.DRV: application time for
# VxDs and SYSTEM.INI's drivers= (docs/cleanroom/vxd-services.md, section 21).
# APPYST.VXD is the same VxD as a static one, APPYREF.DRV the same driver
# answering DRV_LOAD with 0.
$(eval $(call window,APPYTEST,tests/appytest/appytest.c))
$(eval $(call vxd,APPYTST.VXD,APPYTST,tests/appytest/appytst.asm,tests/appytest/appytst.c,,--dynamic))
$(eval $(call vxd,APPYST.VXD,APPYTST,tests/appytest/appytst.asm,tests/appytest/appytst.c))
$(eval $(call ow,APPYDRV.DRV,tests/appytest/appydrv.c,-bd $(OWWIN),windows_dll,\
	export DRIVERPROC.1 export APPYADD.2 export APPYSTR.3 export APPYWAIT.4 export APPYENABLED.5 export APPYREFUSED.6))
$(eval $(call ow,APPYREF.DRV,tests/appytest/appydrv.c,-bd $(OWWIN) -dREFUSE,windows_dll,export DRIVERPROC.1))

# REALINIT.VXD and REALREF.VXD: real-mode initialisation of static VxDs
# (docs/cleanroom/vxd-services.md, section 22); the second one refuses
$(eval $(call dosbin,realinit/init.bin,tests/realinit/real.asm))
$(eval $(call dosbin,realinit/ref.bin,tests/realinit/real.asm,-DREFUSE))
$(eval $(call vxd,REALINIT.VXD,REALINIT,tests/realinit/pm.asm,,,--dynamic --real $(B)/realinit/init.bin@13))
$(eval $(call vxd,REALREF.VXD,REALREF,tests/realinit/pm.asm,,-DREFUSE,--real $(B)/realinit/ref.bin@13))
$(B)/REALINIT.VXD: $(B)/realinit/init.bin
$(B)/REALREF.VXD: $(B)/realinit/ref.bin
