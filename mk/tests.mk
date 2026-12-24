# DOS test programs: tests/foo.asm -> build/FOO.COM
TESTS := v86test xmstest emstest vcpitest arbtest pictest dpmitest nestprob vmtest doswtest moustest gfxtest winxtest cliptest vxdtest sbtest hdtest fslock ifsdos cddos lfndos fatdos serdos done
# Convert the whole list once. Pair each FOO.COM with its own foo.asm
# before adding the common prerequisites, so $< stays the assembly file.
TESTCOMS := $(addprefix $(B)/,$(addsuffix .COM,$(shell echo $(TESTS) | tr a-z A-Z)))
TESTASM := $(addprefix tests/,$(addsuffix .asm,$(TESTS)))
define testrule
$(1) tests/common.inc tests/blaster.inc
	@mkdir -p $(B)
	$(NASM) -f bin -w+all -I tests/ -o $$@ $$<
endef
$(foreach pair,$(join $(addsuffix :,$(TESTCOMS)),$(TESTASM)),$(eval $(call testrule,$(pair))))

# VxDs: NASM ELF object -> linked at 0 with relocations -> LE (tools/mkvxd.py)
$(B)/TESTVXD.VXD: tests/testvxd.asm tools/mkvxd.py tools/vxd.ld
	@mkdir -p $(B)
	$(NASM) -f elf32 -w+all -o $(B)/testvxd.o $<
	$(LD) -m elf_i386 -q --no-warn-rwx-segments -T tools/vxd.ld -o $(B)/testvxd.elf $(B)/testvxd.o
	python3 tools/mkvxd.py $(B)/testvxd.elf $@ TESTVXD

$(B)/VDDFAIL.VXD: tests/testvxd.asm tools/mkvxd.py tools/vxd.ld
	@mkdir -p $(B)
	$(NASM) -f elf32 -w+all -DVDDFAIL -o $(B)/vddfail.o $<
	$(LD) -m elf_i386 -q --no-warn-rwx-segments -T tools/vxd.ld -o $(B)/vddfail.elf $(B)/vddfail.o
	python3 tools/mkvxd.py $(B)/vddfail.elf $@ TESTVXD

$(B)/SBUPDATE.VXD: tests/testvxd.asm tools/mkvxd.py tools/vxd.ld
	@mkdir -p $(B)
	$(NASM) -DSBUPDATE -f elf32 -w+all -o $(B)/sbupdate.o $<
	$(LD) -m elf_i386 -q --no-warn-rwx-segments -T tools/vxd.ld -o $(B)/sbupdate.elf $(B)/sbupdate.o
	python3 tools/mkvxd.py --dynamic $(B)/sbupdate.elf $@ SBUPDATE

# Standalone comparison on Windows 98 SE and win98rw (docs/cleanroom/isofs.md).
$(B)/CDQUERY.VXD: tests/cdquery.asm tools/mkvxd.py tools/vxd.ld
	@mkdir -p $(B)
	$(NASM) -f elf32 -w+all -o $(B)/cdquery.o $<
	$(LD) -m elf_i386 -q --no-warn-rwx-segments -T tools/vxd.ld -o $(B)/cdquery.elf $(B)/cdquery.o
	python3 tools/mkvxd.py $(B)/cdquery.elf $@ CDQUERY

# IOSTEST.VXD: an IOS value-added driver, loaded by the kernel's IOS from
# test.img's C:\SYSTEM\IOSUBSYS (kernel/ios.c)
$(B)/IOSTEST.VXD: tests/iostest.asm tools/mkvxd.py tools/vxd.ld
	@mkdir -p $(B)
	$(NASM) -f elf32 -w+all -o $(B)/iostest.o $<
	$(LD) -m elf_i386 -q --no-warn-rwx-segments -T tools/vxd.ld -o $(B)/iostest.elf $(B)/iostest.o
	python3 tools/mkvxd.py --dynamic $(B)/iostest.elf $@ IOSTEST

$(B)/W32PROBE.EXE: tools/w32probe/w32probe.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lkernel32 -luser32 -lgcc

# Same desktop test on Windows 98 and win98rw (docs/TESTING.md).
$(B)/DISPCHK.EXE: tools/dispchk/dispchk.c w32/lib/w98disp.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# Drawing on the screen through the driver (docs/testing/gd5429.md).
$(B)/SCRPAINT.EXE: tools/scrpaint/scrpaint.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# Display modes on Windows 98 and win98rw (docs/TESTING.md).
$(B)/MODEPROBE.EXE: tools/modeprobe/modeprobe.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -ladvapi32 -lkernel32 -luser32 -lgdi32 -lgcc

# SMART requests through SE's SMARTVSD.VXD on Windows 98 and win98rw (docs/testing/drivers.md).
$(B)/SMRTPROB.EXE: tools/smartprobe/smartprobe.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lkernel32 -luser32 -lgcc

# The display adapter's registry keys on Windows 98 and win98rw (docs/testing/display-ids.md).
$(B)/DEVPROBE.EXE: tools/devprobe/devprobe.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -ladvapi32 -lkernel32 -luser32 -lgcc

# DirectDraw video memory management on Windows 98 and win98rw (docs/TESTING.md).
$(B)/VMPROBE.EXE: tools/vmprobe/vmprobe.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lddraw -lkernel32 -luser32 -lgdi32 -lgcc

# DirectDraw's answers with a display driver that has no HAL, on both systems.
$(B)/NOHAL.EXE: tools/nohal/nohal.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lddraw -lkernel32 -luser32 -lgdi32 -lgcc

# DirectDraw HAL start (DriverInit) from Win32 on the active screen, both systems.
$(B)/DIPROBE.EXE: tools/diprobe/diprobe.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# Nonlocal (AGP) video memory on Windows 98 and win98rw (docs/cleanroom/gart.md).
$(B)/NLPROBE.EXE: tools/nlprobe/nlprobe.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lddraw -ladvapi32 -lkernel32 -luser32 -lgdi32 -lgcc

# Flip, FlipToGDISurface and GetScanLine on Windows 98 and win98rw (docs/TESTING.md).
$(B)/FLIPPROBE.EXE: tools/flipprobe/flipprobe.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lddraw -lkernel32 -luser32 -lgdi32 -lgcc

# The descriptor that Lock and GetSurfaceDesc give back on Windows 98 and win98rw (docs/directx/ddraw.md).
$(B)/LOCKPROBE.EXE: tools/lockprobe/lockprobe.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lddraw -lkernel32 -luser32 -lgdi32 -lgcc

# The PLAY AUDIO MSF range of MCI cdaudio on Windows 98 and win98rw (docs/testing/sound.md).
$(B)/CDAPROBE.EXE: tools/cdaprobe/cdaprobe.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lwinmm -lkernel32 -luser32 -lgcc

# The disc in the CD-ROM drive changed, taken out or with audio tracks, seen
# by Win32 and DOS programs (docs/cleanroom/isofs.md, the G05 comparisons).
$(B)/CDSWAP.EXE: tools/cdswap/cdswap.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lwinmm -lkernel32 -luser32 -lgcc
$(B)/CDSWAPD.COM: tools/cdswap/cdswapd.c tools/cdswap/com.ld
	@mkdir -p $(B)
	$(CC) -m16 -march=i386 -Os $(filter-out -O2,$(KERNEL_FLAGS)) -fomit-frame-pointer -c -o $(B)/cdswapd.o $<
	$(LD) -m elf_i386 --no-warn-rwx-segments -T tools/cdswap/com.ld -o $(B)/cdswapd.elf $(B)/cdswapd.o
	$(OBJCOPY) -O binary $(B)/cdswapd.elf $@

# A big program started from a CD: its start, and what becomes of it when its
# disc goes (docs/testing/win32.md, scripts/cdpage.sh). 8 MiB: not in images.
$(B)/cdpage.bin: tools/cdpage/mkpages.py
	@mkdir -p $(B)
	python3 $< $@ 2048
$(B)/CDPAGE.EXE: tools/cdpage/cdpage.c $(B)/cdpage.bin
	$(MINGW) $(TESTFLAGS) -DPAGES_BIN='"$(B)/cdpage.bin"' \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lkernel32 -luser32 -lgcc

# The device IDs MCI gives out on Windows 98 and win98rw (docs/testing/sound.md).
$(B)/MCIPROBE.EXE: tools/mciprobe/mciprobe.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lwinmm -lkernel32 -luser32 -lgcc

# GDI's colours under a DirectDraw palette on Windows 98 and win98rw (docs/TESTING.md).
$(B)/PALPROBE.EXE: tools/palprobe/palprobe.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lddraw -lkernel32 -luser32 -lgdi32 -lgcc

# Off-screen video memory surfaces to the primary on Windows 98 and win98rw (docs/TESTING.md).
$(B)/VSPROBE.EXE: tools/vsprobe/vsprobe.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lddraw -lkernel32 -luser32 -lgdi32 -lgcc

# Lost surfaces, Restore and free video memory on Windows 98 and win98rw (docs/TESTING.md).
$(B)/LOSTPROBE.EXE: tools/lostprobe/lostprobe.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lddraw -lkernel32 -luser32 -lgdi32 -lgcc

# Alt+Tab, focus and palette around full screen on Windows 98 and win98rw (docs/TESTING.md).
$(B)/FSPROBE.EXE: tools/fsprobe/fsprobe.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lddraw -lkernel32 -luser32 -lgdi32 -lgcc

# The primary after exclusive mode, the pointer in what is read from the
# screen and the taskbar behind full-screen windows (docs/testing/display.md).
$(B)/SCRPROBE.EXE: tools/scrprobe/scrprobe.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lddraw -ldinput -ldxguid -lkernel32 -luser32 -lgdi32 -lgcc

# The foreground lock and the taskbar's buttons on Windows 98 and win98rw (docs/TESTING.md).
$(B)/TASKPROB.EXE: tools/taskprobe/taskprobe.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lkernel32 -luser32 -lgcc

# What a program's windows get when it ends, stack overflows (docs/testing/win32.md).
$(B)/EXITPROB.EXE: tools/exitprobe/exitprobe.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lkernel32 -luser32 -lgcc

# A program's own stack overflow (docs/testing/win32.md).
$(B)/STKPROBE.EXE: tools/stkprobe/stkprobe.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -mno-stack-arg-probe \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lkernel32 -luser32 -lgcc

# The environment and STARTUPINFO a started program gets (docs/testing/win32.md),
# with its 16-bit and DOS children.
$(B)/STRTPROB.EXE: tools/startprob/startprob.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lkernel32 -luser32 -lgcc
$(B)/STRTPRBW.EXE: tools/startprob/strtprbw.c $(OW)/binl64/wcc
	@mkdir -p $(B)/startprob
	$(OWENV) wcc -q -bt=windows -ml -zW -zu -we -fo=$(B)/startprob/strtprbw.obj tools/startprob/strtprbw.c
	$(OWENV) wlink op q system windows name $@ file $(B)/startprob/strtprbw.obj
$(B)/STRTPRBD.COM: tools/startprob/strtprbd.asm
	@mkdir -p $(B)
	$(NASM) -f bin -w+all -o $@ $<

# A window's clipper on the shared primary on Windows 98 and win98rw (docs/TESTING.md).
$(B)/WCLPROBE.EXE: tools/wclprobe/wclprobe.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lddraw -lkernel32 -luser32 -lgdi32 -lgcc

# Primary gamma caps and results on Windows 98 and win98rw (docs/TESTING.md).
$(B)/GAMPROBE.EXE: tools/gamprobe/gamprobe.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# Styled and wide pens drawn as on Windows 98; PENPROBE /C is the check
# in the main run (docs/cleanroom/pens.md).
$(B)/PENPROBE.EXE: tools/penprobe/penprobe.c tools/penprobe/penref.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# Hatched brushes drawn as on Windows 98; HATCHPRB /C is the check in the
# main run (docs/cleanroom/hatches.md).
$(B)/HATCHPRB.EXE: tools/hatchprb/hatchprb.c tools/hatchprb/hatchref.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# Colours of pens, text, brushes and bitmaps as on Windows 98; CLRPROBE /C
# is the check in the main run (docs/cleanroom/colours.md).
$(B)/CLRPROBE.EXE: tools/clrprobe/clrprobe.c tools/clrprobe/clrref.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# The less common exports of KERNEL32 and GDI32 as on Windows 98; APIPROBE
# /C is the check in the main run (docs/testing/win32.md).
$(B)/APIPROBE.EXE: tools/apiprobe/apiprobe.c tools/apiprobe/drives.c tools/apiprobe/files.c tools/apiprobe/protect.c tools/apiprobe/owner.c tools/apiprobe/subst.c tools/apiprobe/levels.c tools/apiprobe/user.c tools/apiprobe/events.c tools/apiprobe/classes.c tools/apiprobe/probe.h tools/apiprobe/apiref.h tools/apiprobe/stubs.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $(filter %.c,$^) -lkernel32 -luser32 -lgdi32 -ladvapi32 -lgcc
# its DOS side: SUBST drives as a DOS program sees and makes them
$(B)/APIPROBD.COM: tools/apiprobe/apiprobd.c tools/cdswap/com.ld
	@mkdir -p $(B)
	$(CC) -m16 -march=i386 -Os $(filter-out -O2,$(KERNEL_FLAGS)) -fomit-frame-pointer -c -o $(B)/apiprobd.o $<
	$(LD) -m elf_i386 --no-warn-rwx-segments -T tools/cdswap/com.ld -o $(B)/apiprobd.elf $(B)/apiprobd.o
	$(OBJCOPY) -O binary $(B)/apiprobd.elf $@

# Paths, regions, clipping and brush objects as on Windows 98; PATHPRB /C
# is the check in the main run (docs/cleanroom/paths.md).
$(B)/PATHPRB.EXE: tools/pathprb/pathprb.c tools/pathprb/pathref.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# Raster fonts chosen, enlarged and drawn as on Windows 98; FONTPRB /C is
# the check in the main run (docs/cleanroom/raster-fonts.md).
$(B)/fontprb.h: tools/fontprb/mkfont.py tools/mkfon.py tools/mkcp.py
	@mkdir -p $(B)
	python3 $< > $@
$(B)/FONTPRB.EXE: tools/fontprb/fontprb.c tools/fontprb/fontref.h $(B)/fontprb.h $(B)/rotprb.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -I$(B) \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# Turned text as on Windows 98; ROTPRB /C is the check in the main run
# (docs/cleanroom/rotated-text.md).
$(B)/rotprb.h: tools/rotprb/mkfont.py
	@mkdir -p $(B)
	python3 $< > $@
$(B)/ROTPRB.EXE: tools/rotprb/rotprb.c tools/rotprb/rotref.h $(B)/rotprb.h $(B)/fontprb.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -I$(B) \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# Optional responsiveness probes. Keep them off the regular system disks.
WAITFLAGS := -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,--disable-dynamicbase
$(B)/WAITPROB.EXE: tools/diskbg/waitprobe.c
$(B)/INIRACE.EXE: tools/diskbg/inirace.c
$(B)/WRITEC.EXE: tools/diskbg/writecheck.c
$(B)/WRITEPAS.EXE: tools/diskbg/writepass.c
$(B)/NODECAP.EXE: tools/diskbg/nodecap.c
$(B)/FSDCAP.EXE: tools/diskbg/fsdcap.c
$(B)/IOLIFE.EXE: tools/diskbg/iolife.c
$(B)/FAULTCHK.EXE: tools/diskbg/faultchk.c
$(B)/MEMCHECK.EXE: tools/diskbg/memcheck.c
$(B)/FILECTRL.EXE: tools/diskbg/filectrl.c
$(B)/LOADTEST.EXE: tools/diskbg/loadtest.c tools/diskbg/loadlink.h
$(B)/LOADRACE.EXE: tools/diskbg/loadrace.c tools/diskbg/loadlink.h
$(B)/LOADFAIL.EXE: tools/diskbg/loadfail.c
$(B)/LDOWNER.EXE: tools/diskbg/ldowner.c
$(B)/WAITPROB.EXE $(B)/INIRACE.EXE $(B)/WRITEC.EXE $(B)/MEMCHECK.EXE \
$(B)/IOLIFE.EXE $(B)/FILECTRL.EXE $(B)/LOADTEST.EXE $(B)/LOADRACE.EXE \
$(B)/LOADFAIL.EXE \
$(B)/NODECAP.EXE $(B)/FSDCAP.EXE $(B)/LDOWNER.EXE $(B)/WRITEPAS.EXE \
$(B)/FAULTCHK.EXE:
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) $(WAITFLAGS) -e _start@0 -o $@ $< -lkernel32 -luser32 -lgcc

$(B)/FAULTDOS.COM: tools/diskbg/faultdos.asm
	@mkdir -p $(B)
	$(NASM) -f bin -o $@ $<

$(B)/LDGATE.DLL: tools/diskbg/ldowner.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) $(WAITFLAGS) -shared -DH03_GATE_DLL -e _entry@12 -o $@ $< -lkernel32 -lgcc

# H03b forced exit uses the same guest names as the normal exit test.
# Stage this set separately. Keep the preferred base from the SE comparison.
$(B)/forced/LDOWNER.EXE: tools/diskbg/ldforce.c
$(B)/forced/O9REPORT.EXE: tools/diskbg/ldreport.c
$(B)/forced/LDOWNER.EXE $(B)/forced/O9REPORT.EXE:
	@mkdir -p $(@D)
	$(MINGW) -pipe $(TESTFLAGS) -Werror $(WAITFLAGS) -e _start@0 -o $@ $< -lkernel32 -luser32 -lgcc

$(B)/forced/LDGATE.DLL: tools/diskbg/ldforce.c
	@mkdir -p $(@D)
	$(MINGW) -pipe $(TESTFLAGS) -Werror $(WAITFLAGS) -shared -DH03_GATE_DLL -e _entry@12 \
		-Wl,--exclude-all-symbols,--image-base,0x6a540000 -o $@ $< -lkernel32 -luser32 -lgcc

# H03: pauses of first loads and a program start (scripts/loadgap.sh). The
# first two DLLs want the same place.
$(B)/LOADGAP.EXE: tools/diskbg/loadgap.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) $(WAITFLAGS) -e _start@0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

$(B)/LGTHREE.DLL: LGBASE := 0x6a800000
$(B)/LGONE.DLL $(B)/LGTWO.DLL $(B)/LGTHREE.DLL $(B)/LGFOUR.DLL: tools/diskbg/loadgap.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) $(WAITFLAGS) -shared -DLG_DLL -e _entry@12 \
		-Wl,--image-base,$(or $(LGBASE),0x6a700000) -o $@ $< -lkernel32 -lgcc

$(B)/LGEXE.EXE: tools/diskbg/loadgap.c $(B)/LGFOUR.DLL
	$(MINGW) $(TESTFLAGS) $(WAITFLAGS) -DLG_EXE -e _start@0 -o $@ $< $(B)/LGFOUR.DLL -lkernel32 -lgcc

LOADGAP_FILES := $(addprefix $(B)/,LOADGAP.EXE LGONE.DLL LGTWO.DLL LGTHREE.DLL LGFOUR.DLL LGEXE.EXE)
loadgap-files: $(LOADGAP_FILES)
.PHONY: loadgap-files

# H02b: pauses of writes and flushes (scripts/flushgap.sh)
$(B)/FLUSHGAP.EXE: tools/diskbg/flushgap.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -e _start@0 -o $@ $< -lkernel32 -luser32 -lgcc

# How long a program waits when it writes files (scripts/flushgap.sh PROBE=WRITESPD)
$(B)/WRITESPD.EXE: tools/diskbg/writespd.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -e _entry@0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# H08b: pauses of one long call that computes in a system DLL (scripts/callgap.sh)
$(B)/CALLGAP.EXE: tools/diskbg/callgap.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -e _start@0 -o $@ $< -lkernel32 -luser32 -lgcc

# H08c: GUITEST's checks of SendMessage alone, for Windows 98 too
$(B)/SENDTEST.EXE: tests/guitest/sends.c tests/guitest/guitest.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -DSENDS_MAIN -e _start@0 -o $@ $< -lkernel32 -luser32 -lgcc

# and its checks of windows and drawing beside busy threads
$(B)/TURNTEST.EXE: tests/guitest/turns.c tests/guitest/guitest.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -DTURNS_MAIN -e _start@0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# GUITEST's checks of DeferWindowPos alone, for Windows 98 too
$(B)/DEFERTST.EXE: tests/guitest/defer.c tests/guitest/guitest.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -DDEFER_MAIN -e _start@0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# GUITEST's check of an EDIT control's lines alone, for Windows 98 too
$(B)/EDITTEST.EXE: tests/guitest/edits.c tests/guitest/guitest.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -DEDITS_MAIN -e _start@0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# GUITEST's checks of the EDIT control's messages alone, for Windows 98 too
$(B)/FIELDTST.EXE: tests/guitest/fields.c tests/guitest/guitest.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -DFIELDS_MAIN -e _start@0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# GUITEST's checks of the EDIT control's menu alone, for Windows 98 too
$(B)/FLDMENU.EXE: tests/guitest/fieldmenu.c tests/guitest/guitest.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -DFLDMENU_MAIN -e _start@0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# GUITEST's checks of buttons and the focus alone, for Windows 98 too
$(B)/CLICKTST.EXE: tests/guitest/clicks.c tests/guitest/guitest.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -DCLICKS_MAIN -e _start@0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# GUITEST's checks of the states of windows alone, for Windows 98 too
$(B)/WNDSTATE.EXE: tests/guitest/states.c tests/guitest/guitest.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -DSTATES_MAIN -e _start@0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# GUITEST's checks of DrawText alone, for Windows 98 too
$(B)/DRAWTEST.EXE: tests/guitest/texts.c tests/guitest/guitest.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -DTEXTS_MAIN -e _start@0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# GUITEST's checks of dialogs and menus alone, for Windows 98 too
$(B)/DLGTEST.EXE: tests/guitest/dialogs.c tests/guitest/guitest.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -DDIALOGS_MAIN -e _start@0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# GUITEST's checks of list boxes and combo boxes alone, for Windows 98 too
$(B)/LISTTEST.EXE: tests/guitest/lists.c tests/guitest/guitest.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -DLISTS_MAIN -e _start@0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# GUITEST's checks of image lists and the tree view alone, for Windows 98 too
$(B)/CCTEST.EXE: tests/guitest/commctl.c tests/guitest/guitest.h tests/guitest/records.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -DCOMMCTL_MAIN -e _start@0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# GUITEST's checks of the list view alone, for Windows 98 too
$(B)/LVTEST.EXE: tests/guitest/listview.c tests/guitest/guitest.h tests/guitest/records.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -DLISTVIEW_MAIN -e _start@0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# GUITEST's checks of the keyboard in a tool bar alone, for Windows 98 too
$(B)/TOOLKEYS.EXE: tests/guitest/toolkeys.c tests/guitest/guitest.h tests/guitest/records.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -DTOOLKEYS_MAIN -e _start@0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# GUITEST's checks of the common controls' WinEvents alone, for Windows 98 too
$(B)/CCEVENT.EXE: tests/guitest/ccevents.c tests/guitest/guitest.h tests/guitest/records.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -DCCEVENTS_MAIN -e _start@0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# GUITEST's checks of the tab control's sizes alone, for Windows 98 too
$(B)/TABSIZES.EXE: tests/guitest/tabsizes.c tests/guitest/guitest.h tests/guitest/records.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -DTABSIZES_MAIN -e _start@0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# GUITEST's checks of DrawFrameControl alone, for Windows 98 too
$(B)/FRAMECTL.EXE: tests/guitest/framectl.c tests/guitest/guitest.h tests/guitest/records.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -DFRAMECTL_MAIN -e _start@0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# GUITEST's checks of the parts of scroll bars alone, for Windows 98 too
$(B)/SCROLBAR.EXE: tests/guitest/scrollbar.c tests/guitest/guitest.h tests/guitest/records.h tests/guitest/pictures.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -DSCROLBAR_MAIN -e _start@0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# GUITEST's checks of how a combo box looks alone, for Windows 98 too
$(B)/COMBOLK.EXE: tests/guitest/combolook.c tests/guitest/guitest.h tests/guitest/records.h tests/guitest/pictures.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -DCOMBOLOOK_MAIN -e _start@0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# GUITEST's checks of the system's settings alone, for Windows 98 too
$(B)/PARTEST.EXE: tests/guitest/params.c tests/guitest/guitest.h tests/guitest/records.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -DPARAMS_MAIN -e _start@0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# GUITEST's checks of what is painted when alone, for Windows 98 too
$(B)/UPDTEST.EXE: tests/guitest/updates.c tests/guitest/guitest.h tests/guitest/records.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -DUPDATES_MAIN -e _start@0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# GUITEST's check of the pixels of windows that move alone, for Windows 98 too
$(B)/MOVETEST.EXE: tests/guitest/moves.c tests/guitest/guitest.h tests/guitest/records.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -DMOVES_MAIN -e _start@0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# GUITEST's checks of the pictures under windows alone, for Windows 98 too
$(B)/SAVETEST.EXE: tests/guitest/saves.c tests/guitest/guitest.h tests/guitest/records.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -DSAVES_MAIN -e _start@0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# GUITEST's checks of MDI windows alone, for Windows 98 too
$(B)/MDITEST.EXE: tests/guitest/mdi.c tests/guitest/guitest.h tests/guitest/records.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -DMDI_MAIN -e _start@0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# H08c: pauses of window operations (scripts/wndgap.sh)
$(B)/WNDGAP.EXE: tools/diskbg/wndgap.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -e _start@0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# H13: what a property sheet or wizard tells its pages and where it puts
# its controls, for Windows 98 too
$(B)/SHEETPRB.EXE: tools/sheetprb/sheetprb.c tools/sheetprb/sheetprb.rc
	@mkdir -p $(B)
	$(WINDRES) -o $(B)/sheetprb.res.o tools/sheetprb/sheetprb.rc
	$(MINGW) $(TESTFLAGS) -Wextra -Werror $(WAITFLAGS) -e _start@0 -o $@ $< $(B)/sheetprb.res.o \
		-lcomctl32 -lkernel32 -luser32 -lgdi32 -lgcc

# H08d: GUITEST's checks of drawing in parts alone, for Windows 98 too
$(B)/PAINTTEST.EXE: tests/guitest/paints.c tests/guitest/guitest.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -DPAINTS_MAIN -e _start@0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# H08d: pauses of drawing operations (PROBE=GDIGAP scripts/wndgap.sh)
$(B)/GDIGAP.EXE: tools/diskbg/gdigap.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -e _start@0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# how the processor is divided between programs (PROBE=CPUSHARE scripts/wndgap.sh), for Windows 98 too
$(B)/CPUSHARE.EXE: tools/diskbg/cpushare.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -e _start@0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# how soon a thread runs that waits for a busy one's signal (PROBE=SIGNALS scripts/wndgap.sh), for Windows 98 too
$(B)/SIGNALS.EXE: tools/diskbg/signals.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -e _start@0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# InvertRect and DrawFocusRect: time and pixels (PROBE=INVPROBE scripts/wndgap.sh), for Windows 98 too
$(B)/INVPROBE.EXE: tools/diskbg/invprobe.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -e _start@0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# how long DrawText takes (PROBE=TEXTTIME scripts/wndgap.sh)
$(B)/TEXTTIME.EXE: tools/diskbg/texttime.c tools/diskbg/opphase.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -e _start@0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# how long a window with a picture of what is below takes (PROBE=SAVETIME scripts/wndgap.sh)
$(B)/SAVETIME.EXE: tools/diskbg/savetime.c tools/diskbg/opphase.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -e _start@0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# how long a list view takes (PROBE=LVTIME scripts/wndgap.sh), and GDI's
# paths, curves and regions (PROBE=CURVTIME)
$(B)/LVTIME.EXE: tools/diskbg/lvtime.c tools/diskbg/opphase.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -e _start@0 -o $@ $< -lcomctl32 -lkernel32 -luser32 -lgdi32 -lgcc
$(B)/CURVTIME.EXE: tools/diskbg/curvtime.c tools/diskbg/opphase.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -e _start@0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# checksums of random drawing, the same on two builds of GDI32
# (PROBE=DRAWSUM scripts/wndgap.sh)
$(B)/DRAWSUM.EXE: tools/diskbg/drawsum.c tools/diskbg/opphase.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Werror $(WAITFLAGS) -e _start@0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

$(B)/WAITDLL.DLL: tools/diskbg/waitdll.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) $(WAITFLAGS) -shared -e _entry@12 -o $@ $< -lkernel32 -lgcc

$(B)/VXDWAIT.EXE: tools/diskbg/vxdwait.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) $(WAITFLAGS) -e _start@0 -o $@ $< -lkernel32 -lgcc

$(B)/WAITVXD.VXD: tools/diskbg/waitvxd.asm tools/mkvxd.py tools/vxd.ld
	@mkdir -p $(B)
	$(NASM) -f elf32 -w+all -o $(B)/waitvxd.o $<
	$(LD) -m elf_i386 -q --no-warn-rwx-segments -T tools/vxd.ld -o $(B)/waitvxd.elf $(B)/waitvxd.o
	python3 tools/mkvxd.py --dynamic $(B)/waitvxd.elf $@ WAITVXD

# DISKBG.EXE: what a program keeps of the CPU while the cache goes to the
# disk, and the disk's read speed (docs/BENCH.md, "The disk by interrupt")
$(B)/DISKBG.EXE: tools/diskbg/diskbg.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lkernel32 -luser32 -lgcc

$(B)/DITEST.EXE: tests/ditest.c common/joy.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Wextra -Werror -Wno-unused-parameter \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -ldinput8 -ldinput -lwinmm -ladvapi32 -luser32 -lgdi32 -lkernel32 -ldxguid -luuid -lgcc

$(B)/DSTEST.EXE: tests/dstest.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -ldsound -lwinmm -lkernel32 -lgcc

# RECTEST.EXE: waveIn and DirectSound capture; /R records QEMU's input
$(B)/RECTEST.EXE: tests/rectest.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -ldsound -lwinmm -lkernel32 -lgcc

$(B)/DMTEST.EXE: tests/dmtest.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -lole32 -luuid -lwinmm -lkernel32 -lgcc

$(B)/CRTTEST.EXE: tests/crttest.c
	@mkdir -p $(B)
	$(MINGW) -O2 $(TESTARCH) -s -Wall -Wl,--major-os-version,4 -Wl,--minor-os-version,0 \
		-Wl,--subsystem,console:4.0 -Wl,--disable-dynamicbase -o $@ $<

# the DLLs W32TEST loads: one that can refuse to load, one whose import is missing
TDLLFLAGS := -shared $(TESTFLAGS) \
	-Wl,-e,_DllMain@12 -Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,--disable-dynamicbase
# Optional H03 controls. LOADFAIL publishes LFNEED.DLL only after two refusals.
$(B)/LOADPEER.DLL: tools/diskbg/loadtest.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) $(WAITFLAGS) -shared -DH03_PEER -Wl,--image-base,0x65000000 \
		-e _entry@12 -o $@ $< -lkernel32 -lgcc
# dlltool derives import symbols from -l. Keep the DLL import order
# independent of the name and depth of the build directory.
$(B)/lfneed.a: tools/diskbg/lfneed.def
	@mkdir -p $(B)
	cd $(B) && $(MINGW:gcc=dlltool) -d "$(abspath $<)" -l lfneed.a
$(B)/LFBAD.DLL: tools/diskbg/lffixture.c $(B)/lfneed.a
	cd $(B) && $(MINGW) $(TDLLFLAGS) -DNEEDS_PROVIDER -Wl,--image-base,0x67000000 \
		-o $(@F) "$(abspath $<)" lfneed.a -lkernel32 -lgcc
$(B)/LFNEED.BIN: tools/diskbg/lffixture.c
	@mkdir -p $(B)
	$(MINGW) $(TDLLFLAGS) -DPROVIDER -Wl,--image-base,0x66000000 -o $@ $< -lkernel32 -lgcc
$(B)/LFSHARE.DLL: LF_BSS := ,share
$(B)/LFSHARE.DLL $(B)/LFPRIV.DLL: tools/diskbg/lffixture.c
	@mkdir -p $(B)
	$(MINGW) $(TDLLFLAGS) -Wl,--image-base,0xC1000000 -o $@ $< -lkernel32 -lgcc
	$(MINGW:gcc=objcopy) --set-section-flags .bss=alloc$(LF_BSS) \
		--set-section-flags .data=alloc,load,data,contents,share \
		--set-section-flags .idata=alloc,load,data,contents,share $@

$(B)/W32TDLL.DLL: tests/w32tdll.c
	@mkdir -p $(B)
	$(MINGW) $(TDLLFLAGS) -o $@ $< -lkernel32
# Force relocation. Vary sharing of the counter in .bss. Depending on
# the MinGW toolchain .idata may be read-only, so mark it shared in both.
$(B)/W32TSHR.DLL: TDLLBSS := ,share
$(B)/W32TSHR.DLL $(B)/W32TMIX.DLL: tests/w32tdll.c
	@mkdir -p $(B)
	$(MINGW) $(TDLLFLAGS) -Wl,--image-base,0xC1000000 -o $@ $< -lkernel32
	$(MINGW:gcc=objcopy) --set-section-flags .bss=alloc$(TDLLBSS) \
		--set-section-flags .data=alloc,load,data,contents,share \
		--set-section-flags .idata=alloc,load,data,contents,share $@
# W32PROP.DLL: a 32-bit device property page provider for CONTROL /T
$(B)/W32PROP.DLL: tests/w32prop/w32prop.c
	@mkdir -p $(B)
	$(MINGW) $(TDLLFLAGS) -Wl,--kill-at -o $@ $< -luser32 -lcomctl32 -lkernel32
# Name the test import library directly. Searching B for -lkernel32 can
# pick up the guest DLL before the toolchain import library.
$(B)/libnosuch.a: tests/nosuch.def
	@mkdir -p $(B)
	$(MINGW:gcc=dlltool) -d $< -l $@
$(B)/W32TDL2.DLL: tests/w32tdll.c $(B)/libnosuch.a
	$(MINGW) $(TDLLFLAGS) -DNEEDS_MISSING -o $@ $^ -lkernel32

$(B)/W32TEST.EXE: tests/w32test.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -lkernel32

$(B)/SNDTEST.EXE: tests/sndtest.c common/vendor/drivers.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -lwinmm -lkernel32 -lgcc

# WINXW.EXE: the Win32 program WINXTEST.COM starts from a DOS window
$(B)/WINXW.EXE: tests/winxw.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -lkernel32

$(B)/CONTEST.EXE: tests/contest.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -lkernel32

# national language support: code pages, locales, resources by language, fonts
$(B)/nlstest.res.o: tests/nlstest.rc
	@mkdir -p $(B)
	$(WINDRES) -o $@ $<
$(B)/NLSTEST.EXE: tests/nlstest.c $(B)/nlstest.res.o
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $^ -luser32 -lgdi32 -lkernel32

# TrueType fonts (w32/gdi32/ttf.c, W98TTF.DLL); the Liberation fonts it
# uses come from scripts/ttfonts.sh
$(B)/TTTEST.EXE: tests/tttest.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -luser32 -lgdi32 -lkernel32
$(B)/ttf/LSANS.TTF: scripts/ttfonts.sh
	B=$(B) bash scripts/ttfonts.sh
	@touch $@

DXCHECKS := $(filter-out tests/dxtest/hal%.inc,$(wildcard tests/dxtest/*.inc))
$(B)/DXTEST.EXE: tests/dxtest.c $(DXCHECKS) w32/lib/w98d3d.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -lddraw -luser32 -lgdi32 -lkernel32 -luuid -lgcc
# OVLTEST.EXE: DirectDraw overlays (video.img, with W98RW_DDOVERLAY=soft)
$(B)/OVLTEST.EXE: tests/ovltest.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -lddraw -luser32 -lgdi32 -lkernel32 -luuid -lgcc
# HALTEST.EXE: DXTEST's checks of a display driver's own HAL (test.img only)
$(B)/HALTEST.EXE: tests/dxtest.c $(wildcard tests/dxtest/*.inc) w32/lib/w98d3d.h w32/lib/w98disp.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Wextra -Werror -Wno-unused-function \
		-DDXTEST_HAL -e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -lddraw -luser32 -lgdi32 -lkernel32 -luuid -lgcc

# ACCTEST.EXE: our chip drivers' 2D accelerator (w32/gdi32/accel.c)
$(B)/ACCTEST.EXE: tests/acctest.c w32/lib/w98disp.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -lgdi32 -luser32 -lkernel32 -lgcc
# SWAPTEST.EXE: paging to the swap file (kernel/swap.c, docs/SWAP.md)
# DOSCYCLE.EXE: a DOS window opened and closed eleven times, with free memory
# after each close (make test-dosloop: the 486 with 8 MiB)
$(B)/DOSCYCLE.EXE: tests/doscycle.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -luser32 -lkernel32 -lgcc
$(B)/SWAPTEST.EXE: tests/swaptest.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -luser32 -lkernel32 -lgcc
# BIGIMG.EXE: an image too big for any memory (the shell's no-memory box)
$(B)/BIGIMG.EXE: tests/bigimg.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -lkernel32 -lgcc
# DRUNTEST.EXE: a DOS program with DPMI gets the machine (docs/DOSRUN.md)
$(B)/DRUNTEST.EXE: tests/druntest.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -luser32 -lkernel32 -lgcc
# SERTEST.EXE: the kernel's serial port (kernel/com.c, docs/SERIAL.md)
$(B)/SERTEST.EXE: tests/sertest.c common/vendor/drivers.h common/vendor/serial.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -luser32 -lkernel32 -lgcc
# USBTEST.EXE: the kernel's USB stack (kernel/usb*.c, docs/USB.md)
$(B)/USBTEST.EXE: tests/usbtest.c common/vendor/drivers.h common/vendor/serial.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -luser32 -lkernel32 -lgcc
# DBGTEST.EXE: the Win32 debugging API (w32/kernel32/debug.c)
$(B)/DBGTEST.EXE: tests/dbgtest.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -luser32 -lkernel32 -lgcc
# APMTEST.EXE: power management through the APM BIOS (kernel/apm.c)
$(B)/APMTEST.EXE: tests/apmtest.c common/vendor/platform.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -luser32 -lkernel32 -lgcc
# KDRVTEST.EXE: the kernel's services for ring-3 chip drivers (kernel/kdrv.c)
$(B)/KDRVTEST.EXE: tests/kdrvtest.c common/vendor/drivers.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -luser32 -lkernel32 -lgcc
# GARTTEST.EXE and TESTMP.PCI: AGP memory through the kernel's GART
# services on a pretend GART miniport for QEMU's host bridge
# (docs/cleanroom/gart.md); the miniport imports PCI.DLL like Windows 98's
$(B)/GARTTEST.EXE: tests/garttest.c common/vendor/drivers.h common/vendor/platform.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -luser32 -lkernel32 -lgcc
$(B)/gart/libpci.a: tests/gart/pcilib.def
	@mkdir -p $(B)/gart
	$(patsubst %gcc,%dlltool,$(MINGW)) -d $< -l $@
$(B)/TESTMP.PCI: tests/gart/testmp.c tests/gart/testmp.def $(B)/gart/libpci.a
	$(MINGW) $(TESTFLAGS) -Wextra -Werror \
		-Wno-multichar -shared -Wl,--subsystem,native -Wl,-e,_DriverEntry@8 -Wl,--image-base,0x10000 \
		-Wl,--enable-reloc-section -o $@ tests/gart/testmp.c tests/gart/testmp.def -L$(B)/gart -lpci -lntoskrnl -lgcc

# WDMTEST.EXE and TESTWDM.SYS: a WDM driver on QEMU's edu device, and a
# program using it (docs/WDM.md); the driver is built like any WDM driver,
# against mingw-w64's DDK headers and import libraries
$(B)/WDMTEST.EXE: tests/wdmtest.c tests/wdm/testwdm.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -luser32 -lkernel32 -lgcc
# DIOCTEST.EXE and DIOCTEST.VXD: DeviceIoControl from Win32 to a VxD
# (docs/cleanroom/dioc.md)
$(B)/DIOCTEST.EXE: tests/dioctest.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -luser32 -lkernel32 -lgcc
$(B)/DIOCTEST.VXD: tests/dioctest.asm tools/mkvxd.py tools/vxd.ld
	@mkdir -p $(B)
	$(NASM) -f elf32 -w+all -o $(B)/dioctest.o $<
	$(LD) -m elf_i386 -q --no-warn-rwx-segments -T tools/vxd.ld -o $(B)/dioctest.elf $(B)/dioctest.o
	python3 tools/mkvxd.py --dynamic $(B)/dioctest.elf $@ DIOCTEST
# APPYTEST.EXE, APPYTST.VXD, APPYDRV.DRV and APPYREF.DRV: application time for VxDs and
# SYSTEM.INI's drivers= (docs/cleanroom/vxd-services.md, section 21).
# APPYST.VXD is the same VxD as a static one
$(B)/APPYTEST.EXE: tests/appytest/appytest.c tests/appytest/appytest.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -luser32 -lkernel32 -lgcc
$(B)/APPYTST.VXD: tests/appytest/appytst.asm tests/appytest/appytst.c tests/appytest/appytest.h tools/mkvxd.py tools/vxd.ld
	@mkdir -p $(B)/appytst
	$(NASM) -f elf32 -w+all -o $(B)/appytst/appytsta.o tests/appytest/appytst.asm
	$(CC) $(TESTVXD_FLAGS) -Os -c -o $(B)/appytst/appytst.o tests/appytest/appytst.c
	$(LD) -m elf_i386 -q -z noexecstack --no-warn-rwx-segments -T tools/vxd.ld -o $(B)/appytst/appytst.elf \
		$(B)/appytst/appytsta.o $(B)/appytst/appytst.o $(LIBGCC32)
	python3 tools/mkvxd.py --dynamic $(B)/appytst/appytst.elf $@ APPYTST
$(B)/APPYST.VXD: $(B)/APPYTST.VXD
	python3 tools/mkvxd.py $(B)/appytst/appytst.elf $@ APPYTST
$(B)/APPYDRV.DRV: tests/appytest/appydrv.c $(OW)/binl64/wcc
	@mkdir -p $(B)/appytst
	$(OWENV) wcc -q -bt=windows -bd -ml -zW -zu -we -fo=$(B)/appytst/appydrv.obj tests/appytest/appydrv.c
	$(OWENV) wlink op q system windows_dll name $@ file $(B)/appytst/appydrv.obj \
		export DRIVERPROC.1 export APPYADD.2 export APPYSTR.3 export APPYWAIT.4 export APPYENABLED.5 export APPYREFUSED.6
# the same driver, answering DRV_LOAD with 0
$(B)/APPYREF.DRV: tests/appytest/appydrv.c $(OW)/binl64/wcc
	@mkdir -p $(B)/appytst
	$(OWENV) wcc -q -bt=windows -bd -ml -zW -zu -we -dREFUSE -fo=$(B)/appytst/appyref.obj tests/appytest/appydrv.c
	$(OWENV) wlink op q system windows_dll name $@ file $(B)/appytst/appyref.obj export DRIVERPROC.1
$(B)/KSTEST.EXE: tests/kstest.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -lsetupapi -lksuser -luser32 -lkernel32 -lgcc
# KSPOS.EXE: when a render pin's writes complete, and its position (docs/WDM.md)
$(B)/KSPOS.EXE: tests/kspos.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -lsetupapi -lksuser -luser32 -lkernel32 -lgcc
# DMKSTEST.EXE: DirectMusic events through AC97WDM.SYS's DirectMusic loop (docs/WDM.md)
$(B)/DMKSTEST.EXE: tests/dmkstest.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -lsetupapi -lksuser -luser32 -lkernel32 -lgcc
# REALINIT.VXD and REALREF.VXD: real-mode initialisation of static VxDs
# (docs/cleanroom/vxd-services.md, section 22); the second one refuses
$(B)/REALINIT.VXD: $(wildcard tests/realinit/*.asm) tools/mkvxd.py tools/vxd.ld
	@mkdir -p $(B)/realinit
	$(NASM) -f bin -w+all -o $(B)/realinit/init.bin tests/realinit/real.asm
	$(NASM) -f elf32 -w+all -o $(B)/realinit/init.o tests/realinit/pm.asm
	$(LD) -m elf_i386 -q -z noexecstack --no-warn-rwx-segments -T tools/vxd.ld -o $(B)/realinit/init.elf $(B)/realinit/init.o
	python3 tools/mkvxd.py --dynamic --real $(B)/realinit/init.bin@13 $(B)/realinit/init.elf $@ REALINIT
$(B)/REALREF.VXD: $(wildcard tests/realinit/*.asm) tools/mkvxd.py tools/vxd.ld
	@mkdir -p $(B)/realinit
	$(NASM) -f bin -w+all -DREFUSE -o $(B)/realinit/ref.bin tests/realinit/real.asm
	$(NASM) -f elf32 -w+all -DREFUSE -o $(B)/realinit/ref.o tests/realinit/pm.asm
	$(LD) -m elf_i386 -q -z noexecstack --no-warn-rwx-segments -T tools/vxd.ld -o $(B)/realinit/ref.elf $(B)/realinit/ref.o
	python3 tools/mkvxd.py --real $(B)/realinit/ref.bin@13 $(B)/realinit/ref.elf $@ REALREF

# IFSTEST.VXD: a file system driver for IFSMgr (tests/ifstest.c); IFSW32.EXE
# reads its files from Win32
$(B)/IFSTEST.VXD: tests/ifstest.asm tests/ifstest.c tools/mkvxd.py tools/vxd.ld
	@mkdir -p $(B)/ifstest
	$(NASM) -f elf32 -w+all -o $(B)/ifstest/ifstesta.o tests/ifstest.asm
	$(CC) $(TESTVXD_FLAGS) -Os -c -o $(B)/ifstest/ifstest.o tests/ifstest.c
	$(LD) -m elf_i386 -q -z noexecstack --no-warn-rwx-segments -T tools/vxd.ld -o $(B)/ifstest/ifstest.elf \
		$(B)/ifstest/ifstesta.o $(B)/ifstest/ifstest.o $(LIBGCC32)
	python3 tools/mkvxd.py $(B)/ifstest/ifstest.elf $@ IFSTEST

# SVCTEST and DEVTEST (.VXD, .COM): services of the VMM and of the devices
# next to it that the driver packs' sound and display VxDs call, on win98rw
# and on Windows 98 SE (tests/svctest)
# $(1) = the VxD, $(2) = its assembly part, $(3) = its C part
define SVCVXD
$(B)/$(1).VXD: tests/svctest/$(2).asm tests/svctest/$(3).c tests/svctest/svc.inc tests/svctest/svc.h tools/mkvxd.py tools/vxd.ld
	@mkdir -p $(B)/svctest
	$(NASM) -f elf32 -w+all -I tests/svctest/ -o $(B)/svctest/$(2)a.o tests/svctest/$(2).asm
	$(CC) $(TESTVXD_FLAGS) -Os -c -o $(B)/svctest/$(3).o tests/svctest/$(3).c
	$(LD) -m elf_i386 -q -z noexecstack --no-warn-rwx-segments -T tools/vxd.ld -o $(B)/svctest/$(3).elf \
		$(B)/svctest/$(2)a.o $(B)/svctest/$(3).o $(LIBGCC32)
	python3 tools/mkvxd.py $(B)/svctest/$(3).elf $$@ $(1)
endef
$(eval $(call SVCVXD,SVCTEST,vxd,svctest))
$(eval $(call SVCVXD,DEVTEST,dev,devtest))
$(B)/SVCTEST.COM: tests/svctest/dos.asm
	@mkdir -p $(B)
	$(NASM) -f bin -w+all -o $@ $<
$(B)/DEVTEST.COM: tests/svctest/devdos.asm
	@mkdir -p $(B)
	$(NASM) -f bin -w+all -o $@ $<

$(B)/FATW32.EXE: tests/fatw32.c
	@mkdir -p $(B)
	$(MINGW) -Os $(TESTARCH) -s -std=gnu11 -Wall -Wextra -Werror -nostdlib -ffreestanding \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -lkernel32
# FATVOL.EXE: names, aliases, times and a full disk on a FAT volume, on
# win98rw and Windows 98 SE (scripts/fatvol.sh)
$(B)/FATVOL.EXE: tests/fatvol.c
	@mkdir -p $(B)
	$(MINGW) -Os $(TESTARCH) -s -std=gnu11 -Wall -Wextra -Werror -nostdlib -ffreestanding \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -luser32 -lkernel32 -lgcc
# VOLSWAP.EXE: the disk of a removable drive changed under it
# (scripts/volswap.sh)
$(B)/VOLSWAP.EXE: tools/volswap/volswap.c
	@mkdir -p $(B)
	$(MINGW) -Os $(TESTARCH) -s -std=gnu11 -Wall -Wextra -Werror -nostdlib -ffreestanding \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -luser32 -lkernel32 -lgcc
$(B)/IFSW32.EXE: tests/ifsw32.c
	@mkdir -p $(B)
	$(MINGW) -O2 $(TESTARCH) -s -std=gnu11 -Wall -Wextra -Werror -Wno-format-truncation -Wno-unused-parameter \
		-Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,--subsystem,console:4.0 \
		-Wl,--disable-dynamicbase -o $@ $<
# CDW32.EXE: a CD-ROM through the kernel's ATAPI driver and ISO 9660 (kernel/isofs.c)
$(B)/CDW32.EXE: tests/cdw32.c
	@mkdir -p $(B)
	$(MINGW) -O2 $(TESTARCH) -s -std=gnu11 -Wall -Wextra -Werror -Wno-format-truncation -Wno-unused-parameter \
		-Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,--subsystem,console:4.0 \
		-Wl,--disable-dynamicbase -o $@ $< -lwinmm
# NTKTEST.VXD: a static VxD calling NTKERN's VxD services (tests/ntktest.c)
$(B)/NTKTEST.VXD: tests/ntktest.asm tests/ntktest.c tests/wdm/testwdm.h tools/mkvxd.py tools/vxd.ld
	@mkdir -p $(B)/ntktest
	$(NASM) -f elf32 -w+all -o $(B)/ntktest/ntktesta.o tests/ntktest.asm
	$(CC) $(TESTVXD_FLAGS) -Os -Itests -c -o $(B)/ntktest/ntktest.o tests/ntktest.c
	$(LD) -m elf_i386 -q -z noexecstack --no-warn-rwx-segments -T tools/vxd.ld -o $(B)/ntktest/ntktest.elf \
		$(B)/ntktest/ntktesta.o $(B)/ntktest/ntktest.o $(LIBGCC32)
	python3 tools/mkvxd.py $(B)/ntktest/ntktest.elf $@ NTKTEST
$(B)/TESTWDM.SYS: tests/wdm/testwdm.c tests/wdm/testwdm.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Wextra -Werror \
		-Wno-unused-parameter -Wno-multichar -I$(DDKINC) -shared -Wl,--subsystem,native -Wl,-e,_DriverEntry@8 \
		-Wl,--image-base,0x10000 -Wl,--enable-reloc-section -o $@ $< -lntoskrnl -lhal -lgcc

$(B)/D3DTEST.EXE: tests/d3dtest.c
	@mkdir -p $(B)
	$(MINGW) -O2 $(TESTARCH) -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall -Wextra -Werror -Wno-unused-parameter \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -lddraw -luser32 -lgdi32 -lkernel32 -luuid -lgcc

$(B)/D3D8TEST.EXE: tests/d3d8test.c
	@mkdir -p $(B)
	$(MINGW) -O2 $(TESTARCH) -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall -Wextra -Werror -Wno-unused-parameter \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -ld3d8 -luser32 -lgdi32 -lkernel32 -luuid -lgcc

$(B)/D3D9TEST.EXE: tests/d3d9test.c
	@mkdir -p $(B)
	$(MINGW) -O2 $(TESTARCH) -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall -Wextra -Werror -Wno-unused-parameter \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -ld3d9 -luser32 -lgdi32 -lkernel32 -luuid -lgcc

$(B)/RMTEST.EXE: tests/rmtest.c
	@mkdir -p $(B)
	$(MINGW) -O2 $(TESTARCH) -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall -Wextra -Werror -Wno-unused-parameter \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -ld3drm -lddraw -luser32 -lgdi32 -lkernel32 -ldxguid -luuid -lgcc

# FSTEST.EXE: Win32 files on the kernel's own disk, with FSLOCK.COM (the
# volume lock); both on the test run's IDE disk, in C:\FS
$(B)/FSTEST.EXE: tests/fstest.c
	@mkdir -p $(B)
	$(MINGW) -O2 $(TESTARCH) -s -std=gnu11 -Wall -Wextra -Werror -Wno-format-truncation -Wno-unused-parameter \
		-Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,--subsystem,console:4.0 \
		-Wl,--disable-dynamicbase -o $@ $<

# APPTEST.EXE: the calls Winamp 2 and IrfanView need, on all the new DLLs
$(B)/apptest.res.o: tests/apptest.rc
	@mkdir -p $(B)
	$(WINDRES) -o $@ $<

$(B)/APPTEST.EXE: tests/apptest.c tests/apptest/filedlg.c tests/apptest/filedlg.h $(B)/apptest.res.o
	@mkdir -p $(B)
	$(MINGW) -O2 $(TESTARCH) -s -std=gnu11 -Wall -Wextra -Werror -Wno-format-truncation -Wno-unused-parameter \
		-Wno-cast-function-type -Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,--subsystem,console:4.0 \
		-Wl,--disable-dynamicbase -o $@ $(filter-out %.h,$^) -lcomctl32 -lcomdlg32 -lshell32 -lole32 -luuid -lversion -lwsock32 \
		-lwinspool -luser32 -lgdi32

# COMTEST.EXE: COM activation in OLE32, with COMTDLL.DLL as the server
$(B)/COMTDLL.DLL: tests/comtdll.c tests/comtest.h
	@mkdir -p $(B)
	$(MINGW) $(TDLLFLAGS) -Wl,--kill-at -o $@ $< -ladvapi32 -lkernel32 -luuid
$(B)/COMTEST.EXE: tests/comtest.c tests/comtest.h
	@mkdir -p $(B)
	$(MINGW) -O2 $(TESTARCH) -s -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter \
		-Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,--subsystem,console:4.0 \
		-Wl,--disable-dynamicbase -o $@ $< -loleaut32 -lole32 -lshell32 -luser32 -ladvapi32 -lversion -luuid

$(B)/REGTEST.EXE: tests/regtest.c
	@mkdir -p $(B)
	$(MINGW) -O2 $(TESTARCH) -s -std=gnu11 -Wall -Wextra -Werror -Wno-format-truncation \
		-Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,--subsystem,console:4.0 \
		-Wl,--disable-dynamicbase -o $@ $< -ladvapi32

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
	$(MINGW) -Os $(TESTARCH) -ffreestanding -fno-asynchronous-unwind-tables -Wall $(DEPFLAGS) -c -o $@ $<

$(B)/GUITEST.EXE: $(GUIOBJ) $(B)/guitest.res.o
	$(MINGW) -s -nostdlib -e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $^ -luser32 -lgdi32 -lkernel32

$(B)/AVITEST.EXE: tests/avitest.c tests/video/frames.h tests/video/iv32.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -lavifil32 -lmsvfw32 -lmsacm32 -lwinmm -luser32 -lgdi32 -lkernel32 -luuid -lgcc
$(B)/QZTEST.EXE: tests/qztest.c tests/video/frames.h
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -lole32 -ladvapi32 -lddraw -lavifil32 -lmsvfw32 -luser32 -lgdi32 -lkernel32 -lstrmiids -luuid -lgcc

# MIDITEST.EXE: MIDI input (midiIn*) from W16MID.DRV or, with /S, from the
# bench's scripted MIDI source on port EAh (86Box, docs/testing/sound.md)
$(B)/MIDITEST.EXE: tests/miditest.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -lwinmm -luser32 -lkernel32 -lgcc

# DLLs of the same name (docs/testing/win32.md): the probe, the DLL it
# copies, one that imports DLLPRBC.DLL, and a program with such imports.
$(B)/dllprobe/dllprbc.a: tools/dllprobe/dllprobe.c
	@mkdir -p $(B)/dllprobe
	printf 'LIBRARY DLLPRBC.DLL\nEXPORTS\nWhoC@0\n' > $(B)/dllprobe/dllprbc.def
	$(MINGW:gcc=dlltool) -k -d $(B)/dllprobe/dllprbc.def -l $@
DLLPRB_DLL = $(MINGW) $(TESTFLAGS) -shared -Wl,--kill-at -e _DllMain@12
$(B)/dllprobe/dllprba.res: tools/dllprobe/dllprba.rc
	@mkdir -p $(B)/dllprobe
	$(MINGW:gcc=windres) -O coff $< $@
$(B)/DLLPRBA.DLL: tools/dllprobe/dllprba.c $(B)/dllprobe/dllprba.res
	$(DLLPRB_DLL) -o $@ $^ -lkernel32 -luser32 -lgcc
$(B)/DLLPRBB.DLL: tools/dllprobe/dllprba.c $(B)/dllprobe/dllprbc.a
	$(DLLPRB_DLL) -DUSER -o $@ $^ -lkernel32 -luser32 -lgcc
DLLPRB_EXE = $(MINGW) $(TESTFLAGS) -e _start@4 -Wl,--subsystem,windows:4.0 \
	-Wl,--major-os-version,4 -Wl,--minor-os-version,0
$(B)/DLLPRBS.EXE: tools/dllprobe/dllprobe.c $(B)/dllprobe/dllprbc.a
	$(DLLPRB_EXE) -DSTATIC -o $@ $^ -lkernel32 -luser32 -lversion -lddraw -lgcc
$(B)/DLLPROB.EXE: tools/dllprobe/dllprobe.c tools/dllprobe/dllref.h
	@mkdir -p $(B)
	$(DLLPRB_EXE) -o $@ $< -lkernel32 -luser32 -lgcc
