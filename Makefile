# win98rw top-level build. Run inside the toolchain container (see Dockerfile)
# or on any Linux with the packages from scripts/deps.sh and the compilers
# from scripts/toolchain.sh.
# The i686-elf cross compiler from scripts/toolchain.sh when it is on PATH,
# otherwise the host's GCC with -m32.
TC := $(if $(shell command -v i686-elf-gcc 2>/dev/null),i686-elf-,)
NASM ?= nasm
ifeq ($(origin CC),default)
CC := $(TC)gcc
endif
ifeq ($(origin LD),default)
LD := $(TC)ld
endif
OBJCOPY ?= $(TC)objcopy
comma := ,

# Target CPU. Each build is compiled for one class of processor and its
# loader refuses to start on an older one (docs/BUILD.md):
#   CPU=486   (default) i486 instructions, tuned for the 486; runs on every
#             supported CPU. Output in build/.
#   CPU=pmmx  Pentium MMX (and AMD K6): Pentium scheduling, MMX guaranteed.
#             Output in build/pmmx/.
#   CPU=p2    Pentium II/III and Transmeta Crusoe: i686 with CMOV, FCMOV and
#             FCOMI, MMX, no SSE. Output in build/p2/.
# `make cpus` builds the images of all three.
# W32PROBE.EXE (the benchmark probe) and the test programs stay i486
# programs in every build, so that what measures and what checks the
# system is the same code on all three.
CPU ?= 486
ifeq ($(CPU),486)
ARCH := -march=i486 -mtune=i486
CPULEVEL := 4
else ifeq ($(CPU),pmmx)
ARCH := -march=pentium-mmx -mtune=pentium-mmx
CPULEVEL := 5
else ifeq ($(CPU),p2)
# Inline copies and fills (struct assignments, memset of a structure): GCC's
# Pentium Pro tuning uses a load/store loop at every size; the P6 and the
# Crusoe move strings fast from about 64 bytes on, so rep movsd/stosd there
P6STRING := -mmemcpy-strategy=unrolled_loop:64:noalign,rep_4byte:-1:noalign \
	-mmemset-strategy=unrolled_loop:64:noalign,rep_4byte:-1:noalign
ARCH := -march=pentium2 -mtune=pentium2 $(P6STRING)
CPULEVEL := 6
else
$(error CPU must be 486, pmmx or p2)
endif
B ?= $(if $(filter 486,$(CPU)),build,build/$(CPU))
# FreeDOS (scripts/freedos.sh) does not depend on the target CPU
FD := build/freedos

CFLAGS := -m32 $(ARCH) -O2 -std=gnu11 -Wall -Wextra -Werror \
	-ffreestanding -fno-pic -fno-pie -fno-stack-protector -fno-builtin \
	-fno-asynchronous-unwind-tables -fno-omit-frame-pointer -mgeneral-regs-only \
	-fno-delete-null-pointer-checks
KOBJS := $(addprefix $(B)/kernel/,entry.o isr.o main.o cpu.o pic.o mm.o v86.o vpic.o vtd.o vdmad.o vm.o vmouse.o vvga.o xms.o ems.o sndarb.o dpmi.o dpmi21.o dpmivideo.o dosrun.o p6emu.o heap.o le.o vmm.o vmmpage.o vmmev.o vxdsys.o vpicd.o configmg.o ntk.o vxdldr.o dioc.o v86mmgr.o config.o regapi.o vxdcall.o console.o vdd.o kdrv.o pcspk.o input.o ata.o bcache.o fat.o kfs.o usb.o uhci.o ohci.o usbhid.o usbmsd.o usbser.o com.o ios.o iosent.o ifsmgr.o vcache.o isofs.o lfn.o kio.o winexec.o vmclip.o lz4.o swap.o klog.o apm.o apmcall.o vcpi.o vcpisw.o fmap.o pci.o gart.o lib.o) \
	$(B)/kernel/reg.o $(B)/kernel/creg.o $(B)/kernel/ini.o $(B)/kernel/joy.o $(B)/kernel/isasound.o

all: images $(B)/W32PROBE.EXE $(B)/FM.EXE $(B)/CONTROL.EXE $(B)/DOSPRMPT.EXE $(B)/DOSPRMPT.DLL

$(B)/W98RW.COM: loader/w98rw.asm
	@mkdir -p $(B)
	$(NASM) -f bin -w+all -DMIN_CPU=$(CPULEVEL) -o $@ $<

# DOS test programs: tests/foo.asm -> build/FOO.COM
TESTS := v86test xmstest emstest vcpitest arbtest pictest dpmitest vmtest doswtest moustest gfxtest winxtest cliptest vxdtest sbtest hdtest fslock ifsdos cddos lfndos serdos done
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

# IOSTEST.VXD: an IOS value-added driver, loaded by the kernel's IOS from
# test.img's C:\SYSTEM\IOSUBSYS (kernel/ios.c)
$(B)/IOSTEST.VXD: tests/iostest.asm tools/mkvxd.py tools/vxd.ld
	@mkdir -p $(B)
	$(NASM) -f elf32 -w+all -o $(B)/iostest.o $<
	$(LD) -m elf_i386 -q --no-warn-rwx-segments -T tools/vxd.ld -o $(B)/iostest.elf $(B)/iostest.o
	python3 tools/mkvxd.py --dynamic $(B)/iostest.elf $@ IOSTEST

$(B)/NEWVM.COM: tools/newvm/newvm.asm
	@mkdir -p $(B)
	$(NASM) -f bin -w+all -o $@ $<

$(B)/DOSMOUSE.COM: tools/dosmouse/dosmouse.asm
	@mkdir -p $(B)
	$(NASM) -f bin -w+all -o $@ $<

$(B)/START.COM: tools/start/start.asm
	@mkdir -p $(B)
	$(NASM) -f bin -w+all -o $@ $<

$(B)/kernel/configmg.o $(B)/kernel/sndarb.o: common/isasound.h

$(B)/kernel/vdd.o: common/vidmode.h
$(B)/kernel/dpmi.o: $(wildcard kernel/dpmi/*.inc)
$(B)/kernel/%.o: kernel/%.c kernel/*.h
	@mkdir -p $(B)/kernel
	$(CC) $(CFLAGS) -c -o $@ $<

$(B)/kernel/ifsmgr.o: kernel/ifsmgr.c kernel/*.h $(B)/cptab.h
	@mkdir -p $(B)/kernel
	$(CC) $(CFLAGS) -I$(B) -c -o $@ $<

# shared with the Win32 tools (registry, INI files)
$(B)/kernel/%.o: common/%.c common/*.h
	@mkdir -p $(B)/kernel
	$(CC) $(CFLAGS) -c -o $@ $<

$(B)/kernel/%.o: kernel/%.asm
	@mkdir -p $(B)/kernel
	$(NASM) -f elf32 -w+all -o $@ $<

$(B)/kernel.elf: $(KOBJS) kernel/kernel.ld
	$(LD) -m elf_i386 -nostdlib -z noexecstack --no-warn-rwx-segments -T kernel/kernel.ld -Map $(B)/kernel.map -o $@ $(KOBJS)

$(B)/W98RW.SYS: $(B)/kernel.elf
	$(OBJCOPY) -O binary $< $@

MINGW ?= i686-w64-mingw32-gcc
# The icons (icons/, icons/README.md) are resources of the programs and
# DLLs that show them; windres finds them from the top directory.
ICONS := $(wildcard icons/*.ico icons/cursors/*.cur icons/toolbars/*.bmp icons/avi/*.avi)
WINDRES ?= $(patsubst %gcc,%windres,$(MINGW))
$(B)/W32PROBE.EXE: tools/w32probe/w32probe.c
	@mkdir -p $(B)
	$(MINGW) -Os -march=i486 -mtune=pentium -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lkernel32 -luser32 -lgcc

# Same desktop test on Windows 98 and win98rw (docs/TESTING.md).
$(B)/DISPCHK.EXE: tools/dispchk/dispchk.c w32/lib/w98disp.h
	@mkdir -p $(B)
	$(MINGW) -Os -march=i486 -mtune=pentium -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# Display modes on Windows 98 and win98rw (docs/TESTING.md).
$(B)/MODEPROBE.EXE: tools/modeprobe/modeprobe.c
	@mkdir -p $(B)
	$(MINGW) -Os -march=i486 -mtune=pentium -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -ladvapi32 -lkernel32 -luser32 -lgdi32 -lgcc

# DirectDraw video memory management on Windows 98 and win98rw (docs/TESTING.md).
$(B)/VMPROBE.EXE: tools/vmprobe/vmprobe.c
	@mkdir -p $(B)
	$(MINGW) -Os -march=i486 -mtune=pentium -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lddraw -lkernel32 -luser32 -lgdi32 -lgcc

# Nonlocal (AGP) video memory on Windows 98 and win98rw (docs/cleanroom/gart.md).
$(B)/NLPROBE.EXE: tools/nlprobe/nlprobe.c
	@mkdir -p $(B)
	$(MINGW) -Os -march=i486 -mtune=pentium -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lddraw -ladvapi32 -lkernel32 -luser32 -lgdi32 -lgcc

# Flip, FlipToGDISurface and GetScanLine on Windows 98 and win98rw (docs/TESTING.md).
$(B)/FLIPPROBE.EXE: tools/flipprobe/flipprobe.c
	@mkdir -p $(B)
	$(MINGW) -Os -march=i486 -mtune=pentium -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lddraw -lkernel32 -luser32 -lgdi32 -lgcc

# Primary gamma caps and results on Windows 98 and win98rw (docs/TESTING.md).
$(B)/GAMPROBE.EXE: tools/gamprobe/gamprobe.c
	@mkdir -p $(B)
	$(MINGW) -Os -march=i486 -mtune=pentium -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# Styled and wide pens drawn as on Windows 98; PENPROBE /C is the check
# in the main run (docs/cleanroom/pens.md).
$(B)/PENPROBE.EXE: tools/penprobe/penprobe.c tools/penprobe/penref.h
	@mkdir -p $(B)
	$(MINGW) -Os -march=i486 -mtune=pentium -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lkernel32 -luser32 -lgdi32 -lgcc

# DISKBG.EXE: what a program keeps of the CPU while the cache goes to the
# disk, and the disk's read speed (docs/BENCH.md, "The disk by interrupt")
$(B)/DISKBG.EXE: tools/diskbg/diskbg.c
	@mkdir -p $(B)
	$(MINGW) -Os -march=i486 -mtune=pentium -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -o $@ $< -lkernel32 -luser32 -lgcc

# The WDM layer (docs/WDM.md): NTKERN.VXD, a dynamic VxD in C that the
# kernel loads only when a device has a WDM driver; it loads NTOSKRNL.EXE
# and HAL.DLL (below) and the drivers.
LIBGCC32 := $(shell $(CC) -m32 -print-libgcc-file-name)
NTKVXDOBJ := $(B)/ntkern/ddb.o $(B)/ntkern/ntkern.o
$(B)/ntkern/ddb.o: ntkern/vxd/ddb.asm
	@mkdir -p $(B)/ntkern
	$(NASM) -f elf32 -w+all -o $@ $<
$(B)/ntkern/ntkern.o: ntkern/vxd/ntkern.c ntkern/vxd/ntkern.h kernel/ntkapi.h
	@mkdir -p $(B)/ntkern
	$(CC) $(CFLAGS) -Os -c -o $@ $<
$(B)/NTKERN.VXD: $(NTKVXDOBJ) tools/mkvxd.py tools/vxd.ld
	$(LD) -m elf_i386 -q -z noexecstack --no-warn-rwx-segments -T tools/vxd.ld -o $(B)/ntkern/ntkern.elf $(NTKVXDOBJ) $(LIBGCC32)
	python3 tools/mkvxd.py --dynamic $(B)/ntkern/ntkern.elf $@ NTKERN

# NTOSKRNL.EXE, the kernel-mode API of the drivers, against the DDK headers
# that come with mingw-w64 (include/ddk); its export table is made from
# its objects (tools/mkntdef.py). HAL.DLL only forwards to it.
DDKINC := $(shell printf '\043include <ntdef.h>\n' | $(MINGW) -E -x c - 2>/dev/null | sed -n 's|^\# [0-9]* "\(.*\)/ntdef.h".*|\1|p' | head -1)/ddk
NTKFLAGS := -Os $(ARCH) -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter -Wno-attributes -Wno-multichar \
	-ffreestanding -fno-builtin-printf -fno-tree-loop-distribute-patterns -fno-stack-protector \
	-fno-asynchronous-unwind-tables -D_CRTIMP= -I$(DDKINC)
NTKSRC := $(addprefix ntkern/ntoskrnl/,ke.c ob.c mm.c reg.c io.c rtl.c printf.c se.c init.c hal.c pci.c wine/iomgr.c)
NTKOBJ := $(patsubst ntkern/ntoskrnl/%.c,$(B)/ntoskrnl/%.o,$(NTKSRC))
$(B)/ntoskrnl/%.o: ntkern/ntoskrnl/%.c ntkern/ntoskrnl/ntk.h kernel/ntkapi.h ntkern/vxd/ntkern.h ntkern/ntoskrnl/wine/wine/debug.h
	@mkdir -p $(dir $@)
	$(MINGW) $(NTKFLAGS) -c -o $@ $<
$(B)/ntoskrnl/ntoskrnl.def: $(NTKOBJ) tools/mkntdef.py
	$(patsubst %gcc,%nm,$(MINGW)) -g --defined-only $(NTKOBJ) | python3 tools/mkntdef.py > $@
$(B)/NTOSKRNL.EXE: $(NTKOBJ) $(B)/ntoskrnl/ntoskrnl.def
	$(MINGW) -shared -nostdlib -nostartfiles -s -o $@ $(NTKOBJ) $(B)/ntoskrnl/ntoskrnl.def \
		-Wl,--enable-stdcall-fixup -Wl,--subsystem,native -Wl,-e,_W98NtkInit -Wl,--image-base,0x10000 \
		-Wl,--enable-reloc-section -lgcc
$(B)/HAL.DLL: ntkern/hal/hal.c ntkern/hal/hal.def
	$(MINGW) -shared -nostdlib -nostartfiles -s -Os -o $@ $^ -Wl,--subsystem,native -Wl,-e,_HalW98Entry@12 \
		-Wl,--image-base,0x10000 -Wl,--enable-reloc-section
# PCI.DLL: what a chipset's GART miniport imports (docs/cleanroom/gart.md),
# forwarded to NTOSKRNL.EXE like HAL.DLL
$(B)/PCI.DLL: ntkern/pci/pci.c ntkern/pci/pci.def
	$(MINGW) -shared -nostdlib -nostartfiles -s -Os -o $@ $^ -Wl,--subsystem,native -Wl,-e,_PciW98Entry@12 \
		-Wl,--image-base,0x10000 -Wl,--enable-reloc-section
WDM := $(B)/NTKERN.VXD $(B)/NTOSKRNL.EXE $(B)/HAL.DLL $(B)/PCI.DLL
# KS.SYS, PORTCLS.SYS and DRMK.SYS: ReactOS's kernel streaming, PortCls and
# its DRM stubs (docs/WDM.md), from the pinned sources scripts/reactos.sh
# fetches into $(RS), built with ReactOS's own headers. They do not depend
# on our NTOSKRNL's headers: only on its exports, through mingw-w64's
# import libraries
MINGWXX ?= i686-w64-mingw32-g++
RS := build/reactos-src
RSI := $(RS)/sdk/include
ROSFLAGS = -nostdinc -isystem $(shell $(MINGW) -print-file-name=include) -Intkern/reactos/include \
	-I$(RSI)/vcruntime -I$(RSI)/ndk -I$(RS)/gen/ddk -I$(RS)/gen/psdk -I$(RSI)/ddk -I$(RSI)/psdk \
	-I$(RSI)/crt -I$(RSI)/reactos -I$(RSI)/reactos/libs -I$(RSI)/dxsdk -I$(RSI) \
	-D__REACTOS__ -D_NTDRIVER_ -D_KERNEL_MODE -D_CRT_NON_CONFORMING_SWPRINTFS -DWIN32_LEAN_AND_MEAN -D_X86_ -Di386 \
	-Os $(ARCH) -ffreestanding -fno-builtin -fno-strict-aliasing -fno-asynchronous-unwind-tables -w
ROSLINK := -shared -nostdlib -nostartfiles -s -Wl,--subsystem,native -Wl,--image-base,0x10000 \
	-Wl,--enable-reloc-section -Wl,--enable-stdcall-fixup -Wl,-e,_DllInitialize@4
KSSRC := api allocators bag device deviceinterface driver clocks connectivity event filter filterfactory \
	image irp methods misc pin property topology unknown worker kcom swenum
PCSRC := adapter api connection dispatcher dll dma_slave drm drm_port filter_topology filter_dmus \
	filter_wavecyclic filter_wavepci filter_wavert guid interrupt irp irpstream miniport \
	pin_dmus pin_wavecyclic pin_wavepci pin_wavert pool port port_dmus port_topology \
	port_wavecyclic port_wavepci port_wavert port_wavertstream power propertyhandler purecall registry \
	resource service_group undoc unregister version
$(RS)/gen/ddk/wdm.h: scripts/reactos.sh scripts/reactos.env tools/xdkgen.py $(wildcard ntkern/reactos/patches/*.patch)
	bash scripts/reactos.sh
	@touch $@
$(RS)/drivers/%: $(RS)/gen/ddk/wdm.h ;
# the extracted sources are not intermediates: keep them for the next build
.PRECIOUS: $(RS)/drivers/%
$(B)/ros/ks/%.o: $(RS)/drivers/ksfilter/ks/%.c $(RS)/gen/ddk/wdm.h
	@mkdir -p $(@D)
	$(MINGW) -c $(ROSFLAGS) -D_WIN32_WINNT=0x502 -DNTDDI_VERSION=0x05020400 -DBUILDING_KS -D_COMDDK_ -o $@ $<
# PortCls: miniport.cpp defines operator new and delete, so kcom.h does not
$(B)/ros/pc/%.o: $(RS)/drivers/wdm/audio/backpln/portcls/%.cpp $(RS)/gen/ddk/wdm.h
	@mkdir -p $(@D)
	$(MINGWXX) -c $(ROSFLAGS) -D_WIN32_WINNT=0x600 -DNTDDI_VERSION=0x06000000 -D_NEW_DELETE_OPERATORS_ \
		-fno-exceptions -fno-rtti -fno-threadsafe-statics -o $@ $<
# its MIDI miniports are ours (ntkern/portcls), the FM synthesizer's engine WINMM's
PCOURS := $(B)/ros/pc/our/midiports.o $(B)/ros/pc/our/fm.o
$(B)/ros/pc/our/midiports.o: ntkern/portcls/midiports.cpp ntkern/portcls/fmkern.h $(RS)/gen/ddk/wdm.h
	@mkdir -p $(@D)
	$(MINGWXX) -c $(ROSFLAGS) -I$(RS)/drivers/wdm/audio/backpln/portcls -Intkern/portcls -D_WIN32_WINNT=0x600 \
		-DNTDDI_VERSION=0x06000000 -D_NEW_DELETE_OPERATORS_ -fno-exceptions -fno-rtti -fno-threadsafe-statics \
		-Wall -Wextra -Werror -Wno-unused-parameter -o $@ $<
$(B)/ros/pc/our/fm.o: w32/winmm/fm.c ntkern/portcls/fmkern.h
	@mkdir -p $(@D)
	$(MINGW) -c $(ROSFLAGS) -DFM_KERNEL -Intkern/portcls -Wall -Wextra -Werror -o $@ $<
$(B)/ros/drmk.o: $(RS)/drivers/wdm/audio/drm/drmk/stubs.cpp $(RS)/gen/ddk/wdm.h
	@mkdir -p $(@D)
	$(MINGWXX) -c $(ROSFLAGS) -D_WIN32_WINNT=0x600 -DNTDDI_VERSION=0x06000000 -fno-exceptions -fno-rtti -o $@ $<
$(B)/ros/%.def: $(RS)/gen/ddk/wdm.h tools/spec2def.py
	@mkdir -p $(@D)
	python3 tools/spec2def.py $(firstword $(wildcard $(RS)/drivers/ksfilter/$*/$*.spec \
		$(RS)/drivers/wdm/audio/backpln/$*/$*.spec $(RS)/drivers/wdm/audio/drm/$*/$*.spec)) $(shell echo $* | tr a-z A-Z).SYS $@
$(B)/ros/lib%.a: $(B)/ros/%.def
	python3 tools/spec2def.py $(firstword $(wildcard $(RS)/drivers/ksfilter/$*/$*.spec \
		$(RS)/drivers/wdm/audio/backpln/$*/$*.spec $(RS)/drivers/wdm/audio/drm/$*/$*.spec)) \
		$(shell echo $* | tr a-z A-Z).SYS $(B)/ros/$*.imp.def --implib
	$(MINGW:gcc=dlltool) -k -d $(B)/ros/$*.imp.def -l $@
$(B)/KS.SYS: $(addprefix $(B)/ros/ks/,$(addsuffix .o,$(KSSRC))) $(B)/ros/ks.def
	$(MINGW) $(ROSLINK) -o $@ $^ -lntoskrnl -lhal -lgcc
$(B)/DRMK.SYS: $(B)/ros/drmk.o $(B)/ros/drmk.def
	$(MINGWXX) $(ROSLINK) -o $@ $^ -lntoskrnl -lgcc
$(B)/PORTCLS.SYS: $(addprefix $(B)/ros/pc/,$(addsuffix .o,$(PCSRC))) $(PCOURS) $(B)/ros/portcls.def $(B)/ros/libks.a $(B)/ros/libdrmk.a
	$(MINGWXX) $(ROSLINK) -o $@ $(filter %.o %.def,$^) -L$(B)/ros -lks -ldrmk -lntoskrnl -lhal -lgcc
WDMAUDIO := $(B)/KS.SYS $(B)/PORTCLS.SYS $(B)/DRMK.SYS
# AC97WDM.SYS: our PortCls test driver for QEMU's AC'97 (docs/WDM.md)
$(B)/AC97WDM.SYS: tests/wdm/ac97wdm.cpp $(RS)/gen/ddk/wdm.h $(B)/ros/libportcls.a
	@mkdir -p $(B)
	$(MINGWXX) $(filter-out -w,$(ROSFLAGS)) -D_WIN32_WINNT=0x502 -DNTDDI_VERSION=0x05020400 -Wall -Wextra -Werror \
		-Wno-unused-parameter -Wno-multichar -fno-exceptions -fno-rtti -fno-threadsafe-statics \
		-shared -nostdlib -nostartfiles -s -Wl,--subsystem,native -Wl,--image-base,0x10000 \
		-Wl,--enable-reloc-section -Wl,-e,_DriverEntry@8 -o $@ $< -L$(B)/ros -lportcls -lntoskrnl -lhal -lgcc

# Applications. FM.EXE, the file manager: no C runtime, imports only
# KERNEL32, USER32 and GDI32, so it also runs on a bare Windows 95/98.
# Its texts are in fm.rc, in English and in Russian.
$(B)/fm.res.o: apps/fm/fm.rc apps/fm/fmres.h $(ICONS)
	@mkdir -p $(B)
	$(WINDRES) -o $@ $<
$(B)/FM.EXE: apps/fm/fm.c apps/fm/fmres.h $(B)/fm.res.o
	@mkdir -p $(B)
	$(MINGW) -Os $(ARCH) -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter \
		-ffreestanding -fno-builtin -fno-tree-loop-distribute-patterns -nostdlib \
		-fno-asynchronous-unwind-tables -e _start@0 -Wl,--subsystem,windows:4.0 \
		-Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,--disable-dynamicbase \
		-Wl,--no-insert-timestamp -s -o $@ $< $(B)/fm.res.o -lkernel32 -luser32 -lgdi32 -lgcc

# W98AGENT.EXE, the test agent on the kernel's serial port (docs/W98LINK.md)
$(B)/W98AGENT.EXE: apps/w98agent/agent.c common/lz4.c common/lz4.h
	@mkdir -p $(B)
	$(MINGW) -Os $(ARCH) -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter \
		-ffreestanding -fno-builtin -fno-tree-loop-distribute-patterns -nostdlib \
		-fno-asynchronous-unwind-tables -e _start@0 -Wl,--subsystem,windows:4.0 \
		-Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,--disable-dynamicbase \
		-Wl,--no-insert-timestamp -s -o $@ apps/w98agent/agent.c common/lz4.c -lkernel32 -luser32 -lgdi32 -lgcc

# Screen fonts: .FON files for the ANSI and OEM code pages (tools/mkfon.py)
# from the Terminus Font (fonts/, SIL Open Font License)
FONTS := $(B)/SYS1251.FON $(B)/SYS1252.FON $(B)/OEM866.FON $(B)/OEM437.FON
FONTDEPS := tools/mkfon.py tools/mkcp.py fonts/ter-u16b.bdf fonts/ter-u16n.bdf fonts/ter-u12n.bdf
$(B)/SYS%.FON: $(FONTDEPS)
	@mkdir -p $(B)
	python3 tools/mkfon.py $@ $* W98SYS "W98RW System:fonts/ter-u16b.bdf:700:2" \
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
$(B)/KERNEL32.DLL: $(K32SRC) w32/kernel32/kernel32.def w32/kernel32/k32.h common/ini.h w32/lib/dyntab.h $(B)/cptab.h $(B)/dosvmstub.h
	@mkdir -p $(B)
	$(MINGW) -Os $(ARCH) -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter \
		-ffreestanding -fno-builtin -nostdlib -shared -fno-asynchronous-unwind-tables -Icommon -I$(B) \
		-Wl,--image-base,0xBFF70000 -Wl,--kill-at -Wl,-e,_k32_entry -Wl,--disable-dynamicbase \
		-Wl,--no-insert-timestamp -Wl,--major-os-version,4 -Wl,--minor-os-version,0 -s \
		-o $@ $(K32SRC) w32/kernel32/kernel32.def -lgcc

CRTSRC := $(wildcard w32/msvcrt/*.c)
$(B)/MSVCRT.DLL: $(CRTSRC) w32/msvcrt/crt.h
	@mkdir -p $(B)
	$(MINGW) -O2 $(ARCH) -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter \
		-ffreestanding -fno-builtin -fno-tree-loop-distribute-patterns -nostdlib -shared \
		-fno-asynchronous-unwind-tables -Wl,--image-base,0x78000000 -Wl,-e,_DllMain@12 \
		-Wl,--no-insert-timestamp -Wl,--major-os-version,4 -Wl,--minor-os-version,0 -s \
		-o $@ $(CRTSRC) -lkernel32 -lgcc

# CRTDLL.DLL: forwarders to MSVCRT.DLL (w32/crtdll/crtdll.def)
$(B)/CRTDLL.DLL: w32/crtdll/crtdll.c w32/crtdll/crtdll.def
	@mkdir -p $(B)
	$(MINGW) -O2 $(ARCH) -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter \
		-ffreestanding -nostdlib -shared -fno-asynchronous-unwind-tables \
		-Wl,--image-base,0x78100000 -Wl,-e,_DllMain@12 -Wl,--no-insert-timestamp \
		-Wl,--major-os-version,4 -Wl,--minor-os-version,0 -s -o $@ w32/crtdll/crtdll.c w32/crtdll/crtdll.def

# USER32.DLL and GDI32.DLL import only our KERNEL32 (no C library)
# The system DLLs sit in the shared arena (0B8000000h-0C0000000h, see
# w32/kernel32/proc.c), one copy for all processes, with room between
# them: GDI32 at 0BF800000h, USER32 at 0BF900000h, ADVAPI32 at 0BFE80000h,
# KERNEL32 at 0BFF70000h with W32RUN's boot stack just below it. A DLL
# that does not fit at its base is relocated into the process's own
# memory instead and is no longer shared.
GUIFLAGS := -O2 $(ARCH) -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter \
	-ffreestanding -fno-builtin -fno-tree-loop-distribute-patterns -nostdlib -shared \
	-fno-asynchronous-unwind-tables -Wl,--kill-at -Wl,--disable-dynamicbase \
	-Wl,--no-insert-timestamp -Wl,--major-os-version,4 -Wl,--minor-os-version,0 -s
# One shared PE per device family. No process entry point, just the
# versioned probe in w32/drivers. Keep small images compact on a 486.
DEVICE_DLLS :=
define device_module
DEVICE_DLLS += $(B)/drivers/$1.DLL
$(B)/drivers/$1.DLL: w32/drivers/$2.c w32/drivers/$2.h w32/drivers/$3 \
        w32/gdi32/gdi.h w32/winmm/winmm.h w32/lib/mini.h w32/lib/portio.h \
        w32/lib/vendor.h w32/lib/w98disp.h common/isasound.h
	@mkdir -p $$(@D)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,$4 -Wl,-e,0 -Wl,--section-alignment,512 \
		-DDRIVER_SOURCE='"$3"' $5 -o $$@ $$< -lkernel32 -lgcc
endef

$(eval $(call device_module,DISPLAY/RWCIRRUS,video,../gdi32/cirrus.c,0xBE000000,-DPCI_PROBE=cirrus_probe -DVLB_PROBE=cirrus_vlb_probe -DVLB_IDENTIFY=cirrus_vlb_identify))
$(eval $(call device_module,DISPLAY/RWCHIPS,video,../gdi32/ct.c,0xBE010000,-DPCI_PROBE=ct_probe -DVLB_PROBE=ct_vlb_probe -DVLB_IDENTIFY=ct_vlb_identify))
$(eval $(call device_module,DISPLAY/RWNEO,video,../gdi32/neomagic.c,0xBE020000,-DPCI_PROBE=neomagic_probe))
$(eval $(call device_module,DISPLAY/RWMACH64,video,../gdi32/mach64.c,0xBE030000,-DPCI_PROBE=mach64_probe))
$(eval $(call device_module,DISPLAY/RWRADEON,video,../gdi32/radeon.c,0xBE040000,-DPCI_PROBE=radeon_probe))
$(eval $(call device_module,SOUND/RWSB,audio,../winmm/sb.c,0xBE050000,-DWAVE_DRIVER=sb_drv -D_WINMM_))
$(eval $(call device_module,SOUND/RWWSS,audio,../winmm/wss.c,0xBE060000,-DWAVE_DRIVER=wss_drv -D_WINMM_))
$(eval $(call device_module,SOUND/RWAC97,audio,../winmm/ac97.c,0xBE070000,-DWAVE_DRIVER=ac97_drv -D_WINMM_))
$(eval $(call device_module,SOUND/RWSPK,audio,../winmm/spk.c,0xBE080000,-DWAVE_DRIVER=spk_drv -DMIDI_DRIVER=3 -D_WINMM_))
$(eval $(call device_module,SOUND/RWOPL,audio,../winmm/fm.c,0xBE090000,-DMIDI_DRIVER=1 -D_WINMM_))
$(eval $(call device_module,SOUND/RWMPU,audio,mpu.c,0xBE0A0000,-DMIDI_DRIVER=2 -D_WINMM_))

image-files: $(DEVICE_DLLS)
$(B)/GDI32.DLL: w32/drivers/video.h w32/lib/drvmod.h common/vidmode.h
$(B)/WINMM.DLL: w32/drivers/audio.h w32/lib/drvmod.h common/isasound.h

# The test disks always have all drivers. Only system.img is configurable.
MODULES ?= standard

VIDEO_CHIPS := $(addprefix w32/gdi32/,cirrus.c ct.c mach64.c neomagic.c radeon.c)
GDISRC := $(filter-out $(VIDEO_CHIPS),$(wildcard w32/gdi32/*.c)) w32/lib/mini.c w32/lib/vendor.c
$(B)/GDI32.DLL: $(wildcard w32/gdi32/draw/*.inc)
$(B)/GDI32.DLL: $(GDISRC) w32/gdi32/gdi.h w32/gdi32/bank.h w32/lib/w98disp.h w32/lib/mini.h w32/lib/dyntab.h w32/lib/vendor.h
	@mkdir -p $(B)
	$(MINGW) $(GUIFLAGS) -Wl,--image-base,0xBF800000 -Wl,-e,_DllMain@12 -o $@ $(GDISRC) -lkernel32 -lgcc

# W98TTF.DLL: the TrueType rasterizer GDI32 loads when there are TrueType
# fonts (w32/w98ttf, docs/NLS.md): FreeType from scripts/freetype.sh
# (THIRD_PARTY.md) with only its TrueType driver, SFNT tables and the
# monochrome rasterizer. In the shared arena below GDI32, like it one copy
# for all processes.
FTSRC := build/freetype-src
FTFILES := base/ftbase.c base/ftinit.c base/ftdebug.c base/ftbitmap.c truetype/truetype.c sfnt/sfnt.c raster/raster.c
FTFLAGS := -Os $(ARCH) -std=gnu11 -w -ffreestanding -fno-asynchronous-unwind-tables -DFT2_BUILD_LIBRARY \
	-DFT_CONFIG_OPTIONS_H='<w98ftopt.h>' -DFT_CONFIG_MODULES_H='<w98ftmod.h>' \
	-DFT_CONFIG_STANDARD_LIBRARY_H='<w98ftlib.h>' -Iw32/w98ttf -I$(FTSRC)/include
$(FTSRC)/include/ft2build.h: scripts/freetype.env scripts/freetype.sh
	bash scripts/freetype.sh
	@touch $@
$(B)/obj/ft/%.o: $(FTSRC)/include/ft2build.h w32/w98ttf/w98ftopt.h w32/w98ttf/w98ftmod.h w32/w98ttf/w98ftlib.h
	@mkdir -p $(dir $@)
	$(MINGW) $(FTFLAGS) -c -o $@ $(FTSRC)/src/$*.c
$(B)/W98TTF.DLL: $(addprefix $(B)/obj/ft/,$(FTFILES:.c=.o)) w32/w98ttf/ttf.c w32/w98ttf/ttlibc.c w32/lib/w98ttf.h w32/lib/mini.c
	$(MINGW) $(FTFLAGS) -Wall -Wextra -Werror -Wno-unused-parameter -c -o $(B)/obj/ft/ttf.o w32/w98ttf/ttf.c
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0xBF000000 -Wl,-e,_DllMain@12 -o $@ $(B)/obj/ft/ttf.o \
		w32/w98ttf/ttlibc.c w32/lib/mini.c $(addprefix $(B)/obj/ft/,$(FTFILES:.c=.o)) -lkernel32 -lgcc

USERSRC := $(wildcard w32/user32/*.c) w32/lib/mini.c w32/lib/vendor.c
$(B)/user32.res.o: w32/user32/user32.rc $(ICONS)
	@mkdir -p $(B)
	$(WINDRES) -o $@ $<
$(B)/USER32.DLL: $(wildcard w32/user32/wnd/*.inc) w32/user32/ddepriv.h
$(B)/USER32.DLL: $(USERSRC) $(B)/user32.res.o w32/user32/user.h w32/lib/mini.h w32/lib/dyntab.h w32/lib/vendor.h
	@mkdir -p $(B)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0xBF900000 -Wl,-e,_DllMain@12 -o $@ $(USERSRC) $(B)/user32.res.o -lgdi32 -lkernel32 -lgcc

# WINMM.DLL: multimedia timers, waveOut on the Sound Blaster, mixer, MIDI
# (w32/winmm), in the shared arena at 0BF600000h
SOUND_CHIPS := $(addprefix w32/winmm/,ac97.c wss.c sb.c spk.c fm.c)
WINMMSRC := $(filter-out $(SOUND_CHIPS),$(wildcard w32/winmm/*.c)) w32/lib/mini.c w32/lib/vendor.c common/joy.c common/joymap.c common/isasound.c
$(B)/WINMM.DLL: $(WINMMSRC) w32/winmm/winmm.h w32/winmm/mcistr.h w32/lib/mini.h w32/lib/vendor.h common/joy.h common/isasound.h
	@mkdir -p $(B)
	$(MINGW) $(GUIFLAGS) -Os -D_WINMM_ -Wl,--image-base,0xBF600000 -Wl,-e,_DllMain@12 -o $@ $(WINMMSRC) -lkernel32 -lgcc

# Small system DLLs that programs of the Windows 98 era link (Winamp,
# IrfanView): OLE32 (COM activation of in-process servers, task allocator,
# GUID strings),
# VERSION (file version resources), WSOCK32 (sockets without a network,
# WinSock 1.1 ordinals), WINSPOOL.DRV (no printers). All in the shared
# arena below WINMM.
$(B)/ole32.res.o: w32/ole32/ole32.rc $(ICONS)
	@mkdir -p $(B)
	$(WINDRES) -o $@ $<
$(B)/OLE32.DLL: w32/ole32/ole32.c w32/ole32/com.c w32/ole32/storage.c w32/lib/mini.c w32/lib/mini.h $(B)/ole32.res.o
	@mkdir -p $(B)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0xBF3C0000 -Wl,-e,_DllMain@12 -o $@ w32/ole32/ole32.c w32/ole32/com.c w32/ole32/storage.c w32/lib/mini.c $(B)/ole32.res.o -ladvapi32 -luser32 -lgdi32 -lkernel32 -luuid -lgcc
$(B)/VERSION.DLL: w32/version/version.c tools/drvinst/szdd.c w32/lib/mini.c w32/lib/mini.h
	@mkdir -p $(B)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0xBF3E0000 -Wl,-e,_DllMain@12 -o $@ w32/version/version.c w32/lib/mini.c -lkernel32 -lgcc
$(B)/WSOCK32.DLL: w32/wsock32/wsock32.c w32/wsock32/wsock32.def w32/lib/mini.c w32/lib/mini.h
	@mkdir -p $(B)
	$(MINGW) $(filter-out -Wl$(comma)--kill-at,$(GUIFLAGS)) -Os -Wl,--image-base,0xBF3F0000 -Wl,-e,_DllMain@12 -Wl,--enable-stdcall-fixup -o $@ w32/wsock32/wsock32.c w32/lib/mini.c w32/wsock32/wsock32.def -lkernel32 -lgcc
# OLEAUT32 (BSTR, VARIANT, SAFEARRAY, type libraries), CFGMGR32 and SETUPAPI (device
# lists, empty for now): what benchmarks of the era import. Shared arena,
# below OLE32.
$(B)/OLEAUT32.DLL: w32/oleaut32/oleaut32.c w32/oleaut32/typelib.c w32/oleaut32/oleaut32.def w32/lib/mini.c w32/lib/mini.h
	@mkdir -p $(B)
	$(MINGW) $(filter-out -Wl$(comma)--kill-at,$(GUIFLAGS)) -Os -Wl,--image-base,0xBF380000 -Wl,-e,_DllMain@12 -Wl,--enable-stdcall-fixup -o $@ w32/oleaut32/oleaut32.c w32/oleaut32/typelib.c w32/lib/mini.c w32/oleaut32/oleaut32.def -ladvapi32 -luser32 -lgdi32 -lkernel32 -lgcc
# SHLWAPI (path, string and registry helpers) and OLEDLG (the OLE dialogs,
# all answering Cancel): what MFC 6 programs such as Worms Armageddon
# import. Shared arena.
$(B)/SHLWAPI.DLL: w32/shlwapi/shlwapi.c w32/lib/mini.c w32/lib/mini.h
	@mkdir -p $(B)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0xBF3B0000 -Wl,-e,_DllMain@12 -o $@ w32/shlwapi/shlwapi.c w32/lib/mini.c -ladvapi32 -luser32 -lkernel32 -lgcc
$(B)/OLEDLG.DLL: w32/oledlg/oledlg.c w32/oledlg/oledlg.def w32/lib/mini.c w32/lib/mini.h
	@mkdir -p $(B)
	$(MINGW) $(filter-out -Wl$(comma)--kill-at,$(GUIFLAGS)) -Os -Wl,--image-base,0xBF340000 -Wl,-e,_DllMain@12 -Wl,--enable-stdcall-fixup -o $@ w32/oledlg/oledlg.c w32/lib/mini.c w32/oledlg/oledlg.def -luser32 -lkernel32 -lgcc
$(B)/CFGMGR32.DLL: w32/cfgmgr32/cfgmgr32.c w32/lib/mini.c w32/lib/mini.h w32/lib/vendor.c w32/lib/vendor.h
	@mkdir -p $(B)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0xBF390000 -Wl,-e,_DllMain@12 -o $@ w32/cfgmgr32/cfgmgr32.c w32/lib/mini.c w32/lib/vendor.c -lkernel32 -lgcc
$(B)/SETUPAPI.DLL: w32/setupapi/setupapi.c w32/lib/mini.c w32/lib/mini.h
	@mkdir -p $(B)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0xBF3A0000 -Wl,-e,_DllMain@12 -o $@ w32/setupapi/setupapi.c w32/lib/mini.c -lkernel32 -lgcc
# RPCRT4 (UUIDs, the proxy/stub DLL entry points, no marshalling) and
# IMM32 (no input method editors): what Windows Installer's MSI.DLL and
# MSIHND.DLL import (docs/VCREDIST.md). Shared arena, below OLEAUT32.
$(B)/RPCRT4.DLL: w32/rpcrt4/rpcrt4.c w32/lib/mini.c w32/lib/mini.h
	@mkdir -p $(B)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0xBF360000 -Wl,-e,_DllMain@12 -o $@ w32/rpcrt4/rpcrt4.c w32/lib/mini.c -lkernel32 -lgcc
$(B)/IMM32.DLL: w32/imm32/imm32.c w32/lib/mini.c w32/lib/mini.h
	@mkdir -p $(B)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0xBF370000 -Wl,-e,_DllMain@12 -o $@ w32/imm32/imm32.c w32/lib/mini.c -lkernel32 -lgcc
# MPR.DLL (the WNet functions of a system without a network client): what
# Delphi's VCL imports (ExpandUNCFileName). Shared arena, below OLEDLG.
$(B)/MPR.DLL: w32/mpr/mpr.c w32/lib/mini.c w32/lib/mini.h
	@mkdir -p $(B)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0xBF330000 -Wl,-e,_DllMain@12 -o $@ w32/mpr/mpr.c w32/lib/mini.c -lkernel32 -lgcc
# LZ32.DLL: expanding files packed by COMPRESS.EXE (SZDD), for the
# installers of the time; process memory, its handle table is per process
$(B)/LZ32.DLL: w32/lz32/lz32.c tools/drvinst/szdd.c w32/lib/mini.c w32/lib/mini.h
	@mkdir -p $(B)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0x73000000 -Wl,-e,_DllMain@12 -o $@ w32/lz32/lz32.c w32/lib/mini.c -lkernel32 -lgcc
# CTL3D32.DLL: the 3D-controls library of Windows 3.1-era programs, which
# leaves the look to the system on Windows 95 and 98
$(B)/CTL3D32.DLL: w32/ctl3d32/ctl3d32.c
	@mkdir -p $(B)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0x73100000 -Wl,-e,_DllMain@12 -o $@ w32/ctl3d32/ctl3d32.c -luser32 -lkernel32 -lgcc
# NTDLL.DLL: the few Rtl functions Windows 98's NTDLL offers, RtlUnwind
# forwarded to KERNEL32 (ADVPACK.DLL imports it, docs/VCREDIST.md)
$(B)/NTDLL.DLL: w32/ntdll/ntdll.c w32/ntdll/ntdll.def w32/lib/mini.c w32/lib/mini.h
	@mkdir -p $(B)
	$(MINGW) $(filter-out -Wl$(comma)--kill-at,$(GUIFLAGS)) -Os -Wl,--image-base,0xBF350000 -Wl,-e,_DllMain@12 -o $@ w32/ntdll/ntdll.c w32/lib/mini.c w32/ntdll/ntdll.def -lkernel32 -lgcc
# KSUSER.DLL: kernel streaming's object creation for programs (docs/WDM.md)
$(B)/KSUSER.DLL: w32/ksuser/ksuser.c w32/lib/mini.c w32/lib/mini.h
	@mkdir -p $(B)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0xBF320000 -Wl,-e,_DllMain@12 -o $@ w32/ksuser/ksuser.c w32/lib/mini.c -lkernel32 -lgcc
$(B)/WINSPOOL.DRV: w32/winspool/winspool.c w32/lib/mini.c w32/lib/mini.h
	@mkdir -p $(B)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0xBF3D0000 -Wl,-e,_DllMain@12 -o $@ w32/winspool/winspool.c w32/lib/mini.c -lkernel32 -lgcc

# SHELL32.DLL (w32/shell32): ShellExecute, drag and drop, special
# folders, item ID lists, SHGetFileInfo, SHFileOperation, the folder
# browser, Shell_NotifyIcon; shared at 0BF400000h
SHELLSRC := $(wildcard w32/shell32/*.c) w32/lib/mini.c
$(B)/shell32.res.o: w32/shell32/shell32.rc w32/shell32/shell.h $(ICONS)
	@mkdir -p $(B)
	$(WINDRES) -o $@ $<
$(B)/SHELL32.DLL: $(SHELLSRC) $(B)/shell32.res.o w32/shell32/shell.h w32/shell32/shell32.def w32/lib/mini.h
	@mkdir -p $(B)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0xBF400000 -Wl,-e,_DllMain@12 -Wl,--enable-stdcall-fixup -o $@ $(SHELLSRC) $(B)/shell32.res.o w32/shell32/shell32.def -ladvapi32 -lcomctl32 -luser32 -lgdi32 -lkernel32 -lgcc

# COMDLG32.DLL (w32/comdlg32): Open/Save As, ChooseColor, ChooseFont,
# no printers; shared at 0BF480000h
CDLGSRC := $(wildcard w32/comdlg32/*.c) w32/lib/mini.c
$(B)/comdlg32.res.o: w32/comdlg32/comdlg32.rc w32/comdlg32/cdlg.h
	@mkdir -p $(B)
	$(WINDRES) -o $@ $<
$(B)/COMDLG32.DLL: $(CDLGSRC) $(B)/comdlg32.res.o w32/comdlg32/cdlg.h w32/lib/mini.h
	@mkdir -p $(B)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0xBF480000 -Wl,-e,_DllMain@12 -o $@ $(CDLGSRC) $(B)/comdlg32.res.o -luser32 -lgdi32 -lkernel32 -lgcc

# COMCTL32.DLL (w32/comctl32): the common controls of version 4.72
# (status bar, toolbar, trackbar, progress, up-down, hot key, tabs,
# tooltips, list view, header, tree view, image lists, property sheets);
# shared at 0BF500000h
CCSRC := $(wildcard w32/comctl32/*.c) w32/lib/mini.c
$(B)/comctl32.res.o: w32/comctl32/comctl32.rc w32/comctl32/res.h
	@mkdir -p $(B)
	$(WINDRES) -o $@ $<
$(B)/COMCTL32.DLL: $(CCSRC) $(B)/comctl32.res.o w32/comctl32/cc.h w32/comctl32/res.h w32/comctl32/comctl32.def w32/lib/mini.h
	@mkdir -p $(B)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0xBF500000 -Wl,-e,_DllMain@12 -Wl,--enable-stdcall-fixup -o $@ $(CCSRC) $(B)/comctl32.res.o w32/comctl32/comctl32.def -luser32 -lgdi32 -ladvapi32 -lkernel32 -lgcc

# Version resources of the DirectX DLLs: w32/lib/dxver.rc with the file
# name and description of each (they report DirectX 9.0c, 4.09.00.0904)
DXDESC_DDRAW := win98rw DirectDraw
DXDESC_DSOUND := win98rw DirectSound
DXDESC_DSDMO := win98rw DirectSound effects
DXDESC_D3DIM := win98rw Direct3D Immediate Mode
DXDESC_DSETUP := win98rw DirectX Setup
DXDESC_DPLAYX := win98rw DirectPlay
DXDESC_DPLAY := win98rw DirectPlay (DirectX 1 and 2)
DXDESC_DPNET := win98rw DirectPlay 8
$(B)/obj/ver-%.o: w32/lib/dxver.rc
	@mkdir -p $(B)/obj
	printf '#define DX_FILE "%s.DLL"\n#define DX_DESC "%s"\n#include "%s"\n' $* "$(DXDESC_$*)" $(CURDIR)/w32/lib/dxver.rc > $(B)/obj/ver-$*.rc
	$(WINDRES) -o $@ $(B)/obj/ver-$*.rc

# DSETUP.DLL (DirectSetup: nothing to install) and DirectPlay without a
# network: DPLAYX.DLL, DPLAY.DLL (forwards to DPLAYX), DPNET.DLL. Private
# DLLs at 6E000000h, 6E100000h, 6E200000h, 6E300000h.
$(B)/DSETUP.DLL: w32/dsetup/dsetup.c w32/lib/mini.c w32/lib/mini.h $(B)/obj/ver-DSETUP.o
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0x6E000000 -Wl,-e,_DllMain@12 -o $@ w32/dsetup/dsetup.c w32/lib/mini.c $(B)/obj/ver-DSETUP.o -lkernel32 -lgcc
$(B)/DPLAYX.DLL: w32/dplay/dplayx.c w32/dplay/dplayx.def w32/lib/mini.c w32/lib/mini.h $(B)/obj/ver-DPLAYX.o
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0x6E100000 -Wl,-e,_DllMain@12 -Wl,--enable-stdcall-fixup -o $@ w32/dplay/dplayx.c w32/lib/mini.c $(B)/obj/ver-DPLAYX.o w32/dplay/dplayx.def -lkernel32 -luuid -lgcc
$(B)/DPLAY.DLL: w32/dplay/dplay.c w32/dplay/dplay.def $(B)/obj/ver-DPLAY.o
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0x6E200000 -Wl,-e,_DllMain@12 -o $@ w32/dplay/dplay.c $(B)/obj/ver-DPLAY.o w32/dplay/dplay.def -lkernel32 -lgcc
$(B)/DPNET.DLL: w32/dplay/dpnet.c w32/lib/mini.c w32/lib/mini.h $(B)/obj/ver-DPNET.o
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0x6E300000 -Wl,-e,_DllMain@12 -o $@ w32/dplay/dpnet.c w32/lib/mini.c $(B)/obj/ver-DPNET.o -lkernel32 -luuid -lgcc

# DSOUND.DLL: DirectSound with the software mixer (w32/dsound), a private
# DLL at 6B000000h on WINMM's card. The COM side is built for size, the
# mixer (mix.c and its kernels) for speed; the MMX kernels are built with
# MMX in every CPU build and used when the CPU has it.
DSSRC := w32/dsound/ds.c w32/dsound/capture.c w32/dsound/fx.c w32/lib/mini.c
DSMIX := $(B)/obj/dsmix.o $(B)/obj/dsmixk.o $(B)/obj/dsmmx.o
$(B)/DSOUND.DLL: $(DSSRC) w32/dsound/mix.c w32/dsound/mixk.c w32/dsound/mixmmx.c w32/dsound/mixk.h w32/dsound/ds.h w32/dsound/dsound.def w32/lib/mini.h $(B)/obj/ver-DSOUND.o
	@mkdir -p $(B)/obj
	$(MINGW) $(GUIFLAGS) -fno-math-errno -c -o $(B)/obj/dsmix.o w32/dsound/mix.c
	$(MINGW) $(GUIFLAGS) -c -o $(B)/obj/dsmixk.o w32/dsound/mixk.c
	$(MINGW) $(GUIFLAGS) -mmmx -c -o $(B)/obj/dsmmx.o w32/dsound/mixmmx.c
	$(MINGW) $(GUIFLAGS) -Os -fno-math-errno -Wl,--image-base,0x6B000000 -Wl,-e,_DllMain@12 -Wl,--enable-stdcall-fixup -o $@ $(DSSRC) $(DSMIX) $(B)/obj/ver-DSOUND.o w32/dsound/dsound.def -lwinmm -lkernel32 -lgcc

# DSDMO.DLL: DirectSound 8's standard effects as DMOs (w32/dsdmo,
# docs/directx/dsound.md "Effects"), a private DLL at 6B400000h. The COM
# side is built for size, the sound processing (fx.c) for speed.
$(B)/DSDMO.DLL: w32/dsdmo/dmo.c w32/dsdmo/fx.c w32/dsdmo/dsdmo.h w32/dsdmo/dsdmo.def w32/lib/mini.c w32/lib/mini.h $(B)/obj/ver-DSDMO.o
	@mkdir -p $(B)/obj
	$(MINGW) $(GUIFLAGS) -fno-math-errno -c -o $(B)/obj/dsdmofx.o w32/dsdmo/fx.c
	$(MINGW) $(GUIFLAGS) -Os -fno-math-errno -Wl,--image-base,0x6B400000 -Wl,-e,_DllMain@12 -Wl,--enable-stdcall-fixup -o $@ w32/dsdmo/dmo.c w32/lib/mini.c $(B)/obj/dsdmofx.o $(B)/obj/ver-DSDMO.o w32/dsdmo/dsdmo.def -lkernel32 -lgcc

# DirectInput (docs/directx/dinput.md, stage DX-4): DINPUT.DLL (3 to 7) and
# DINPUT8.DLL, private to each process at 06D000000h and 06D200000h, both
# from w32/dinput (DI8BUILD makes the second); on the kernel's input queue
# (vendor API 410h-413h, kernel/input.c). DITEST.EXE checks them.
DISRC := $(wildcard w32/dinput/*.c) w32/lib/mini.c w32/lib/vendor.c
$(B)/DINPUT.DLL: $(DISRC) w32/dinput/di.h w32/dinput/dinput.def w32/lib/mini.h w32/lib/vendor.h
	@mkdir -p $(B)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0x6D000000 -Wl,-e,_DllMain@12 -Wl,--enable-stdcall-fixup -o $@ $(DISRC) w32/dinput/dinput.def -ladvapi32 -luser32 -lkernel32 -lgcc
$(B)/DINPUT8.DLL: $(DISRC) w32/dinput/di.h w32/dinput/dinput8.def w32/lib/mini.h w32/lib/vendor.h
	@mkdir -p $(B)
	$(MINGW) $(GUIFLAGS) -Os -DDI8BUILD -Wl,--image-base,0x6D200000 -Wl,-e,_DllMain@12 -Wl,--enable-stdcall-fixup -o $@ $(DISRC) w32/dinput/dinput8.def -ladvapi32 -luser32 -lkernel32 -lgcc
$(B)/DITEST.EXE: tests/ditest.c common/joy.h
	@mkdir -p $(B)
	$(MINGW) -Os -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall -Wextra -Werror -Wno-unused-parameter \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -ldinput8 -ldinput -lwinmm -ladvapi32 -luser32 -lgdi32 -lkernel32 -ldxguid -luuid -lgcc

$(B)/DSTEST.EXE: tests/dstest.c
	@mkdir -p $(B)
	$(MINGW) -Os -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -ldsound -lwinmm -lkernel32 -lgcc

# RECTEST.EXE: waveIn and DirectSound capture; /R records QEMU's input
$(B)/RECTEST.EXE: tests/rectest.c
	@mkdir -p $(B)
	$(MINGW) -Os -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -ldsound -lwinmm -lkernel32 -lgcc

# DirectMusic (w32/dm, docs/directx/dmusic.md), private DLLs from
# 71000000h up: DMUSIC (ports, buffers, DLS collections), DMSYNTH (the
# software synthesizer; its engine syneng.c built for speed), DMIME (the
# performance, segments, tracks), DMLOADER. Each links dmcom.c.
DMFLAGS = $(GUIFLAGS) -Os -fdata-sections -ffunction-sections -Wl,--gc-sections -Wl,-e,_DllMain@12
DMDEP := w32/dm/dm.h w32/dm/dmcom.c w32/lib/mini.h w32/lib/mini.c
$(B)/DMUSIC.DLL: w32/dm/dmusic.c w32/dm/port.c w32/dm/dls.c w32/dm/dmusic.h $(DMDEP)
	@mkdir -p $(B)
	$(MINGW) $(DMFLAGS) -Wl,--image-base,0x71000000 -o $@ $(filter %.c,$^) -lwinmm -ladvapi32 -lole32 -lkernel32 -lgcc
$(B)/DMSYNTH.DLL: w32/dm/synth.c w32/dm/syngm.c w32/dm/syndl.c w32/dm/syntab.c w32/dm/syneng.c w32/dm/synth.h $(DMDEP)
	@mkdir -p $(B)/obj
	$(MINGW) $(GUIFLAGS) -c -o $(B)/obj/syneng.o w32/dm/syneng.c
	$(MINGW) $(DMFLAGS) -Wl,--image-base,0x71200000 -o $@ $(filter-out %syneng.c,$(filter %.c,$^)) $(B)/obj/syneng.o -lole32 -lkernel32 -lgcc
$(B)/DMIME.DLL: w32/dm/perf.c w32/dm/seg.c w32/dm/track.c w32/dm/smf.c w32/dm/graph.c w32/dm/stream.c w32/dm/dmime.h $(DMDEP)
	@mkdir -p $(B)
	$(MINGW) $(DMFLAGS) -Wl,--image-base,0x71400000 -o $@ $(filter %.c,$^) -lole32 -lkernel32 -lgcc
$(B)/DMLOADER.DLL: w32/dm/loader.c w32/dm/stream.c $(DMDEP)
	@mkdir -p $(B)
	$(MINGW) $(DMFLAGS) -Wl,--image-base,0x71600000 -o $@ $(filter %.c,$^) -ladvapi32 -lole32 -lkernel32 -lgcc
DMDLLS := $(B)/DMUSIC.DLL $(B)/DMSYNTH.DLL $(B)/DMIME.DLL $(B)/DMLOADER.DLL

$(B)/DMTEST.EXE: tests/dmtest.c
	@mkdir -p $(B)
	$(MINGW) -Os -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -lole32 -luuid -lwinmm -lkernel32 -lgcc

$(B)/CRTTEST.EXE: tests/crttest.c
	@mkdir -p $(B)
	$(MINGW) -O2 -march=i486 -s -Wall -Wl,--major-os-version,4 -Wl,--minor-os-version,0 \
		-Wl,--subsystem,console:4.0 -Wl,--disable-dynamicbase -o $@ $<

# the DLLs W32TEST loads: one that can refuse to load, one whose import is missing
TDLLFLAGS := -shared -Os -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall \
	-Wl,-e,_DllMain@12 -Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,--disable-dynamicbase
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
$(B)/W32TDL2.DLL: tests/w32tdll.c tests/nosuch.def
	@mkdir -p $(B)
	$(MINGW:gcc=dlltool) -d tests/nosuch.def -l $(B)/libnosuch.a
	$(MINGW) $(TDLLFLAGS) -DNEEDS_MISSING -o $@ $< -L$(B) -lnosuch -lkernel32

$(B)/W32TEST.EXE: tests/w32test.c
	@mkdir -p $(B)
	$(MINGW) -Os -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -lkernel32

$(B)/SNDTEST.EXE: tests/sndtest.c
	@mkdir -p $(B)
	$(MINGW) -Os -march=i486 -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -lwinmm -lkernel32 -lgcc

# WINXW.EXE: the Win32 program WINXTEST.COM starts from a DOS window
$(B)/WINXW.EXE: tests/winxw.c
	@mkdir -p $(B)
	$(MINGW) -Os -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -lkernel32

$(B)/CONTEST.EXE: tests/contest.c
	@mkdir -p $(B)
	$(MINGW) -Os -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -lkernel32

# national language support: code pages, locales, resources by language, fonts
$(B)/nlstest.res.o: tests/nlstest.rc
	@mkdir -p $(B)
	$(WINDRES) -o $@ $<
$(B)/NLSTEST.EXE: tests/nlstest.c $(B)/nlstest.res.o
	@mkdir -p $(B)
	$(MINGW) -Os -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $^ -luser32 -lgdi32 -lkernel32

# TrueType fonts (w32/gdi32/ttf.c, W98TTF.DLL); the Liberation fonts it
# uses come from scripts/ttfonts.sh
$(B)/TTTEST.EXE: tests/tttest.c
	@mkdir -p $(B)
	$(MINGW) -Os -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -luser32 -lgdi32 -lkernel32
$(B)/ttf/LSANS.TTF: scripts/ttfonts.sh
	B=$(B) bash scripts/ttfonts.sh
	@touch $@

# DirectDraw (docs/directx/plan.md, stage DX-2): DDRAW.DLL, private to each
# process (base 06A000000h, outside the shared arena), on GDI32's display
# driver interface (w32/lib/w98disp.h); DXTEST.EXE checks it. Built for
# size except the blitters (blt.c asks for -O2): less memory for what is
# rarely called
DDSRC := $(wildcard w32/ddraw/*.c) w32/lib/mini.c w32/lib/vendor.c
$(B)/DDRAW.DLL: $(DDSRC) w32/ddraw/dd.h w32/lib/mini.h w32/lib/w98disp.h w32/lib/w98d3d.h $(B)/obj/ver-DDRAW.o
	@mkdir -p $(B)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0x6A000000 -Wl,-e,_DllMain@12 -o $@ $(DDSRC) $(B)/obj/ver-DDRAW.o -luser32 -lgdi32 -lkernel32 -luuid -lgcc
DXCHECKS := $(filter-out tests/dxtest/hal%.inc,$(wildcard tests/dxtest/*.inc))
$(B)/DXTEST.EXE: tests/dxtest.c $(DXCHECKS) w32/lib/w98d3d.h
	@mkdir -p $(B)
	$(MINGW) -Os -march=i486 -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -lddraw -luser32 -lgdi32 -lkernel32 -luuid -lgcc
# OVLTEST.EXE: DirectDraw overlays (video.img, with W98RW_DDOVERLAY=soft)
$(B)/OVLTEST.EXE: tests/ovltest.c
	@mkdir -p $(B)
	$(MINGW) -Os -march=i486 -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -lddraw -luser32 -lgdi32 -lkernel32 -luuid -lgcc
# HALTEST.EXE: DXTEST's checks of a display driver's own HAL (test.img only)
$(B)/HALTEST.EXE: tests/dxtest.c $(wildcard tests/dxtest/*.inc) w32/lib/w98d3d.h w32/lib/w98disp.h
	@mkdir -p $(B)
	$(MINGW) -Os -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall -Wextra -Werror -Wno-unused-function \
		-DDXTEST_HAL -e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -lddraw -luser32 -lgdi32 -lkernel32 -luuid -lgcc

# ACCTEST.EXE: our chip drivers' 2D accelerator (w32/gdi32/accel.c)
$(B)/ACCTEST.EXE: tests/acctest.c w32/lib/w98disp.h
	@mkdir -p $(B)
	$(MINGW) -Os -march=i486 -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -lgdi32 -luser32 -lkernel32 -lgcc
# SWAPTEST.EXE: paging to the swap file (kernel/swap.c, docs/SWAP.md)
$(B)/SWAPTEST.EXE: tests/swaptest.c
	@mkdir -p $(B)
	$(MINGW) -Os -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -luser32 -lkernel32 -lgcc
# BIGIMG.EXE: an image too big for any memory (the shell's no-memory box)
$(B)/BIGIMG.EXE: tests/bigimg.c
	@mkdir -p $(B)
	$(MINGW) -Os -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -lkernel32 -lgcc
# DRUNTEST.EXE: a DOS program with DPMI gets the machine (docs/DOSRUN.md)
$(B)/DRUNTEST.EXE: tests/druntest.c
	@mkdir -p $(B)
	$(MINGW) -Os -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -luser32 -lkernel32 -lgcc
# SERTEST.EXE: the kernel's serial port (kernel/com.c, docs/SERIAL.md)
$(B)/SERTEST.EXE: tests/sertest.c
	@mkdir -p $(B)
	$(MINGW) -Os -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -luser32 -lkernel32 -lgcc
# USBTEST.EXE: the kernel's USB stack (kernel/usb*.c, docs/USB.md)
$(B)/USBTEST.EXE: tests/usbtest.c
	@mkdir -p $(B)
	$(MINGW) -Os -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -luser32 -lkernel32 -lgcc
# DBGTEST.EXE: the Win32 debugging API (w32/kernel32/debug.c)
$(B)/DBGTEST.EXE: tests/dbgtest.c
	@mkdir -p $(B)
	$(MINGW) -Os -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -luser32 -lkernel32 -lgcc
# APMTEST.EXE: power management through the APM BIOS (kernel/apm.c)
$(B)/APMTEST.EXE: tests/apmtest.c
	@mkdir -p $(B)
	$(MINGW) -Os -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -luser32 -lkernel32 -lgcc
# KDRVTEST.EXE: the kernel's services for ring-3 chip drivers (kernel/kdrv.c)
$(B)/KDRVTEST.EXE: tests/kdrvtest.c
	@mkdir -p $(B)
	$(MINGW) -Os -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -luser32 -lkernel32 -lgcc
# GARTTEST.EXE and TESTMP.PCI: AGP memory through the kernel's GART
# services on a pretend GART miniport for QEMU's host bridge
# (docs/cleanroom/gart.md); the miniport imports PCI.DLL like Windows 98's
$(B)/GARTTEST.EXE: tests/garttest.c
	@mkdir -p $(B)
	$(MINGW) -Os -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -luser32 -lkernel32 -lgcc
$(B)/gart/libpci.a: tests/gart/pcilib.def
	@mkdir -p $(B)/gart
	$(patsubst %gcc,%dlltool,$(MINGW)) -d $< -l $@
$(B)/TESTMP.PCI: tests/gart/testmp.c tests/gart/testmp.def $(B)/gart/libpci.a
	$(MINGW) -Os -march=i486 -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall -Wextra -Werror \
		-Wno-multichar -shared -Wl,--subsystem,native -Wl,-e,_DriverEntry@8 -Wl,--image-base,0x10000 \
		-Wl,--enable-reloc-section -o $@ tests/gart/testmp.c tests/gart/testmp.def -L$(B)/gart -lpci -lntoskrnl -lgcc

# WDMTEST.EXE and TESTWDM.SYS: a WDM driver on QEMU's edu device, and a
# program using it (docs/WDM.md); the driver is built like any WDM driver,
# against mingw-w64's DDK headers and import libraries
$(B)/WDMTEST.EXE: tests/wdmtest.c tests/wdm/testwdm.h
	@mkdir -p $(B)
	$(MINGW) -Os -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -luser32 -lkernel32 -lgcc
# DIOCTEST.EXE and DIOCTEST.VXD: DeviceIoControl from Win32 to a VxD
# (docs/cleanroom/dioc.md)
$(B)/DIOCTEST.EXE: tests/dioctest.c
	@mkdir -p $(B)
	$(MINGW) -Os -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -luser32 -lkernel32 -lgcc
$(B)/DIOCTEST.VXD: tests/dioctest.asm tools/mkvxd.py tools/vxd.ld
	@mkdir -p $(B)
	$(NASM) -f elf32 -w+all -o $(B)/dioctest.o $<
	$(LD) -m elf_i386 -q --no-warn-rwx-segments -T tools/vxd.ld -o $(B)/dioctest.elf $(B)/dioctest.o
	python3 tools/mkvxd.py --dynamic $(B)/dioctest.elf $@ DIOCTEST
$(B)/KSTEST.EXE: tests/kstest.c
	@mkdir -p $(B)
	$(MINGW) -Os -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -lsetupapi -lksuser -luser32 -lkernel32 -lgcc
# IFSTEST.VXD: a file system driver for IFSMgr (tests/ifstest.c); IFSW32.EXE
# reads its files from Win32
$(B)/IFSTEST.VXD: tests/ifstest.asm tests/ifstest.c tools/mkvxd.py tools/vxd.ld
	@mkdir -p $(B)/ifstest
	$(NASM) -f elf32 -w+all -o $(B)/ifstest/ifstesta.o tests/ifstest.asm
	$(CC) $(CFLAGS) -Os -c -o $(B)/ifstest/ifstest.o tests/ifstest.c
	$(LD) -m elf_i386 -q -z noexecstack --no-warn-rwx-segments -T tools/vxd.ld -o $(B)/ifstest/ifstest.elf \
		$(B)/ifstest/ifstesta.o $(B)/ifstest/ifstest.o $(LIBGCC32)
	python3 tools/mkvxd.py $(B)/ifstest/ifstest.elf $@ IFSTEST
$(B)/IFSW32.EXE: tests/ifsw32.c
	@mkdir -p $(B)
	$(MINGW) -O2 -march=i486 -s -std=gnu11 -Wall -Wextra -Werror -Wno-format-truncation -Wno-unused-parameter \
		-Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,--subsystem,console:4.0 \
		-Wl,--disable-dynamicbase -o $@ $<
# CDW32.EXE: a CD-ROM through the kernel's ATAPI driver and ISO 9660 (kernel/isofs.c)
$(B)/CDW32.EXE: tests/cdw32.c
	@mkdir -p $(B)
	$(MINGW) -O2 -march=i486 -s -std=gnu11 -Wall -Wextra -Werror -Wno-format-truncation -Wno-unused-parameter \
		-Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,--subsystem,console:4.0 \
		-Wl,--disable-dynamicbase -o $@ $< -lwinmm
# NTKTEST.VXD: a static VxD calling NTKERN's VxD services (tests/ntktest.c)
$(B)/NTKTEST.VXD: tests/ntktest.asm tests/ntktest.c tests/wdm/testwdm.h tools/mkvxd.py tools/vxd.ld
	@mkdir -p $(B)/ntktest
	$(NASM) -f elf32 -w+all -o $(B)/ntktest/ntktesta.o tests/ntktest.asm
	$(CC) $(CFLAGS) -Os -Itests -c -o $(B)/ntktest/ntktest.o tests/ntktest.c
	$(LD) -m elf_i386 -q -z noexecstack --no-warn-rwx-segments -T tools/vxd.ld -o $(B)/ntktest/ntktest.elf \
		$(B)/ntktest/ntktesta.o $(B)/ntktest/ntktest.o $(LIBGCC32)
	python3 tools/mkvxd.py $(B)/ntktest/ntktest.elf $@ NTKTEST
$(B)/TESTWDM.SYS: tests/wdm/testwdm.c tests/wdm/testwdm.h
	@mkdir -p $(B)
	$(MINGW) -Os -march=i486 -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall -Wextra -Werror \
		-Wno-unused-parameter -Wno-multichar -I$(DDKINC) -shared -Wl,--subsystem,native -Wl,-e,_DriverEntry@8 \
		-Wl,--image-base,0x10000 -Wl,--enable-reloc-section -o $@ $< -lntoskrnl -lhal -lgcc

# Direct3D Immediate Mode (docs/directx/d3d.md, stage DX-6): D3DIM.DLL,
# loaded by DDRAW.DLL when a program asks for Direct3D; private to each
# process at 06C000000h. The core is built for size, the software
# rasterizer (w32/d3dim/rast) for speed. D3DTEST.EXE checks it.
D3DSRC := $(wildcard w32/d3dim/*.c) w32/lib/mini.c
D3DRAST := $(wildcard w32/d3dim/rast/*.c)
D3DRASTO := $(patsubst w32/d3dim/rast/%.c,$(B)/obj/d3d_%.o,$(D3DRAST))
$(B)/obj/d3d_%.o: w32/d3dim/rast/%.c w32/d3dim/rast/rast.h w32/d3dim/d3di.h w32/lib/w98d3d.h w32/lib/mini.h
	@mkdir -p $(B)/obj
	$(MINGW) $(GUIFLAGS) -fno-math-errno -c -o $@ $<
$(B)/D3DIM.DLL: $(D3DSRC) $(D3DRASTO) w32/d3dim/d3di.h w32/lib/w98d3d.h w32/lib/mini.h $(B)/obj/ver-D3DIM.o
	@mkdir -p $(B)
	$(MINGW) $(GUIFLAGS) -Os -fno-math-errno -Wl,--image-base,0x6C000000 -Wl,-e,_DllMain@12 -o $@ $(D3DSRC) $(D3DRASTO) $(B)/obj/ver-D3DIM.o \
		-luser32 -lkernel32 -luuid -lgcc
$(B)/D3DTEST.EXE: tests/d3dtest.c
	@mkdir -p $(B)
	$(MINGW) -O2 -march=i486 -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall -Wextra -Werror -Wno-unused-parameter \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -lddraw -luser32 -lgdi32 -lkernel32 -luuid -lgcc

# Direct3D 8 (docs/directx/d3d8.md, stage DX-8): D3D8.DLL, private to each
# process at 06F000000h, on the core shared with D3D9 (w32/d3dc): DirectDraw 7
# surfaces and D3DIM's IDirect3DDevice7 underneath, vertex shaders
# interpreted. D3D8TEST.EXE checks it.
D3DCSRC := $(wildcard w32/d3dc/*.c)
D3DCHDR := $(wildcard w32/d3dc/*.h) w32/lib/mini.h
D3D8SRC := $(wildcard w32/d3d8/*.c) $(D3DCSRC) w32/lib/mini.c
$(B)/D3D8.DLL: $(D3D8SRC) w32/d3d8/d3d8i.h $(D3DCHDR)
	@mkdir -p $(B)
	$(MINGW) $(GUIFLAGS) -Os -fno-math-errno -Wl,--image-base,0x6F000000 -Wl,-e,_DllMain@12 -o $@ $(D3D8SRC) \
		-lddraw -luser32 -lkernel32 -luuid -lgcc
$(B)/D3D8TEST.EXE: tests/d3d8test.c
	@mkdir -p $(B)
	$(MINGW) -O2 -march=i486 -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall -Wextra -Werror -Wno-unused-parameter \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -ld3d8 -luser32 -lgdi32 -lkernel32 -luuid -lgcc

# Direct3D 9 (the same document): D3D9.DLL at 06F800000h on the same core;
# D3D9TEST.EXE checks it.
D3D9SRC := $(wildcard w32/d3d9/*.c) $(D3DCSRC) w32/lib/mini.c
$(B)/D3D9.DLL: $(D3D9SRC) w32/d3d9/d3d9i.h $(D3DCHDR)
	@mkdir -p $(B)
	$(MINGW) $(GUIFLAGS) -Os -fno-math-errno -Wl,--image-base,0x6F800000 -Wl,-e,_DllMain@12 -o $@ $(D3D9SRC) \
		-lddraw -luser32 -lkernel32 -luuid -lgcc
$(B)/D3D9TEST.EXE: tests/d3d9test.c
	@mkdir -p $(B)
	$(MINGW) -O2 -march=i486 -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall -Wextra -Werror -Wno-unused-parameter \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -ld3d9 -luser32 -lgdi32 -lkernel32 -luuid -lgcc

# Direct3D Retained Mode (docs/directx/d3drm.md, stage DX-9): D3DRM.DLL at
# 072000000h and D3DXOF.DLL (the DirectX file format) at 072800000h, private
# to each process. Most of the code is Wine's (w32/d3drm, w32/d3dxof, LGPL,
# built with Wine's warnings allowed); frames, drawing on D3DIM (render.c)
# and the C library (rmlib.c) are ours. RMTEST.EXE checks them; the three
# live on the IDE test disk (C:\RM), not on the floppies.
RMFLAGS := -Os $(ARCH) -std=gnu11 -DNDEBUG -D_CRTIMP= -D__USE_MINGW_ANSI_STDIO=0 -ffreestanding \
	-fno-tree-loop-distribute-patterns -fno-math-errno -fno-asynchronous-unwind-tables -Wall -Wextra -Werror \
	-Wno-unused-parameter -Wno-discarded-qualifiers -Wno-sign-compare -Wno-missing-field-initializers -Wno-maybe-uninitialized -Iw32/d3drm
RMLINK := -shared -nostdlib -s -Wl,--kill-at -Wl,--disable-dynamicbase -Wl,--no-insert-timestamp \
	-Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,-e,_DllMain@12 -Wl,--enable-stdcall-fixup
XOFSRC := $(wildcard w32/d3dxof/*.c) w32/d3drm/rmlib.c w32/lib/mini.c
$(B)/D3DXOF.DLL: $(XOFSRC) $(wildcard w32/d3dxof/*.h) w32/d3drm/wine/debug.h w32/d3dxof/d3dxof.def
	@mkdir -p $(B)
	$(MINGW) $(RMFLAGS) $(RMLINK) -Wl,--image-base,0x72800000 -o $@ $(XOFSRC) w32/d3dxof/d3dxof.def \
		-lkernel32 -ldxguid -luuid -lgcc
RMSRC := $(wildcard w32/d3drm/*.c) w32/lib/mini.c
$(B)/D3DRM.DLL: $(RMSRC) $(wildcard w32/d3drm/*.h) w32/d3drm/wine/debug.h w32/d3drm/wine/list.h w32/d3drm/d3drm.def
	@mkdir -p $(B)
	$(MINGW) $(RMFLAGS) $(RMLINK) -Wl,--image-base,0x72000000 -o $@ $(RMSRC) w32/d3drm/d3drm.def \
		-ld3dxof -lddraw -lgdi32 -luser32 -lkernel32 -ldxguid -luuid -lgcc
$(B)/RMTEST.EXE: tests/rmtest.c
	@mkdir -p $(B)
	$(MINGW) -O2 -march=i486 -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall -Wextra -Werror -Wno-unused-parameter \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -ld3drm -lddraw -luser32 -lgdi32 -lkernel32 -ldxguid -luuid -lgcc

# Win16 subsystem for 16-bit Windows 98 drivers (native display drivers,
# docs/directx/plan.md stage DX-10): W16HOST.DLL in the shared arena at
# 0BF700000h, and its test: W16TEST.EXE loads the hand-made NE DLL
# W16TEST.DRV (tests/w16drv.asm) through it
W16SRC := $(wildcard w16/*.c) w16/thunk.S w32/lib/mini.c w32/lib/vendor.c
$(B)/W16HOST.DLL: $(W16SRC) w16/w16.h w16/api16.h tools/drvinst/szdd.c w32/lib/mini.h w32/lib/vendor.h
	@mkdir -p $(B)
	$(MINGW) $(GUIFLAGS) -Wl,--image-base,0xBF700000 -Wl,-e,_DllMain@12 -o $@ $(W16SRC) -ladvapi32 -lkernel32 -lgcc
$(B)/W16TEST.EXE: tests/w16test.c
	@mkdir -p $(B)
	$(MINGW) -Os -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -luser32 -ladvapi32 -lkernel32
$(B)/W16THAL.DLL: tests/w16thal.c
	@mkdir -p $(B)
	$(MINGW) -Os -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall -shared \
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
# W16MID.DRV: a 16-bit MIDI output and mixer driver in C for WINMM's
# native backend (native.img)
$(B)/W16MID.DRV: tests/w16mid/w16mid.c $(OW)/binl64/wcc
	@mkdir -p $(B)/w16mid
	$(OWENV) wcc -q -bt=windows -bd -ml -zW -zu -we -fo=$(B)/w16mid/w16mid.obj tests/w16mid/w16mid.c
	$(OWENV) wlink op q system windows_dll name $@ file $(B)/w16mid/w16mid.obj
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
	$(MINGW) -Os -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall -Wextra -Werror \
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
$(B)/W16HIGH.DRV: tests/w16disp.asm
	@mkdir -p $(B)
	$(NASM) -f bin -w+all -DRECT_HEAP -DHIGH_COLOR -o $@ $<
$(B)/W16SND.DRV: tests/w16snd.asm
	@mkdir -p $(B)
	$(NASM) -f bin -w+all -o $@ $<
# Driver installer: a MinGW C program on our MSVCRT.DLL, and the same code
# for the host (unit tests; the test images' SYSTEM.REG is made with it)
DRVSRC := tools/drvinst/main.c tools/drvinst/inf.c tools/drvinst/install.c tools/drvinst/dosedit.c tools/drvinst/szdd.c tools/drvinst/match.c tools/drvinst/hwscan.c tools/drvinst/dirlist.c common/reg.c common/ini.c common/creg.c common/regstore.c
DRVHDR := $(wildcard tools/drvinst/*.h common/*.h)
$(B)/DRVINST.EXE: $(DRVSRC) $(DRVHDR)
	@mkdir -p $(B)
	$(MINGW) -Os $(ARCH) -s -std=gnu11 -Wall -Wextra -Werror -Wno-format-truncation \
		-Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,--subsystem,console:4.0 \
		-Wl,--disable-dynamicbase -o $@ $(DRVSRC)

# Control panel: a Win32 GUI program with the settings and installer code
CPLSRC := tools/control/control.c tools/control/settings.c tools/drvinst/inf.c tools/drvinst/install.c tools/drvinst/dosedit.c tools/drvinst/szdd.c tools/drvinst/match.c tools/drvinst/hwscan.c tools/drvinst/dirlist.c common/reg.c common/ini.c common/creg.c common/regstore.c common/joymap.c
$(B)/control.res.o: tools/control/control.rc tools/control/cplres.h $(ICONS)
	@mkdir -p $(B)
	$(WINDRES) -o $@ $<
$(B)/CONTROL.EXE: $(CPLSRC) $(B)/control.res.o $(DRVHDR) tools/control/settings.h tools/control/cplres.h
	@mkdir -p $(B)
	$(MINGW) -Os $(ARCH) -s -std=gnu11 -Wall -Wextra -Werror -Wno-format-truncation -Wno-cast-function-type \
		-Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,--subsystem,windows:4.0 \
		-Wl,--disable-dynamicbase -o $@ $(CPLSRC) $(B)/control.res.o -luser32 -lgdi32

# Registry for Win32 programs: our ADVAPI32.DLL (no imports but KERNEL32),
# REGEDIT.EXE and the REGTEST.EXE program (MinGW C on our MSVCRT.DLL)
$(B)/ADVAPI32.DLL: w32/advapi32/advapi32.c w32/lib/vendor.c w32/lib/vendor.h
	@mkdir -p $(B)
	$(MINGW) -O2 $(ARCH) -std=gnu11 -Wall -Wextra -Werror \
		-ffreestanding -fno-builtin -fno-tree-loop-distribute-patterns -nostdlib -shared \
		-fno-asynchronous-unwind-tables -Wl,--image-base,0xBFE80000 -Wl,--kill-at -Wl,-e,_DllMain@12 \
		-Wl,--no-insert-timestamp -Wl,--major-os-version,4 -Wl,--minor-os-version,0 -s \
		-o $@ $< w32/lib/vendor.c -lkernel32 -lgcc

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

$(B)/REGEDIT.EXE: $(REGEDITSRC) $(B)/regedit.res.o w32/regedit/regtext.h w32/regedit/regwin.h
	@mkdir -p $(B)
	$(MINGW) -Os $(ARCH) -s -std=gnu11 -Wall -Wextra -Werror -Wno-format-truncation \
		-Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,--subsystem,console:4.0 \
		-Wl,--disable-dynamicbase -o $@ $(REGEDITSRC) $(B)/regedit.res.o -ladvapi32 -luser32 -lgdi32

# FSTEST.EXE: Win32 files on the kernel's own disk, with FSLOCK.COM (the
# volume lock); both on the test run's IDE disk, in C:\FS
$(B)/FSTEST.EXE: tests/fstest.c
	@mkdir -p $(B)
	$(MINGW) -O2 -march=i486 -s -std=gnu11 -Wall -Wextra -Werror -Wno-format-truncation -Wno-unused-parameter \
		-Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,--subsystem,console:4.0 \
		-Wl,--disable-dynamicbase -o $@ $<

# APPTEST.EXE: the calls Winamp 2 and IrfanView need, on all the new DLLs
$(B)/apptest.res.o: tests/apptest.rc
	@mkdir -p $(B)
	$(WINDRES) -o $@ $<

$(B)/APPTEST.EXE: tests/apptest.c $(B)/apptest.res.o
	@mkdir -p $(B)
	$(MINGW) -O2 -march=i486 -s -std=gnu11 -Wall -Wextra -Werror -Wno-format-truncation -Wno-unused-parameter \
		-Wno-cast-function-type -Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,--subsystem,console:4.0 \
		-Wl,--disable-dynamicbase -o $@ $^ -lcomctl32 -lcomdlg32 -lshell32 -lole32 -luuid -lversion -lwsock32 \
		-lwinspool -luser32 -lgdi32

# COMTEST.EXE: COM activation in OLE32, with COMTDLL.DLL as the server
$(B)/COMTDLL.DLL: tests/comtdll.c tests/comtest.h
	@mkdir -p $(B)
	$(MINGW) $(TDLLFLAGS) -Wl,--kill-at -o $@ $< -ladvapi32 -lkernel32 -luuid
$(B)/COMTEST.EXE: tests/comtest.c tests/comtest.h
	@mkdir -p $(B)
	$(MINGW) -O2 -march=i486 -s -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter \
		-Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,--subsystem,console:4.0 \
		-Wl,--disable-dynamicbase -o $@ $< -lole32 -loleaut32 -lshell32 -luser32 -ladvapi32 -lversion -luuid

$(B)/REGTEST.EXE: tests/regtest.c
	@mkdir -p $(B)
	$(MINGW) -O2 -march=i486 -s -std=gnu11 -Wall -Wextra -Werror -Wno-format-truncation \
		-Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,--subsystem,console:4.0 \
		-Wl,--disable-dynamicbase -o $@ $< -ladvapi32

HOSTCC ?= gcc
HOSTSAN ?= -fsanitize=address,undefined
HOSTCFLAGS := -O1 -g -std=gnu11 -Wall -Wextra -Werror -Wno-format-truncation
$(B)/host/drvinst: $(DRVSRC) $(DRVHDR)
	@mkdir -p $(B)/host
	$(HOSTCC) $(HOSTCFLAGS) -o $@ $(DRVSRC)

$(B)/host/cfgtest: tests/host/cfgtest.c tools/control/settings.c tools/control/settings.h tools/control/cplres.h $(filter-out tools/drvinst/main.c,$(DRVSRC)) $(DRVHDR)
	@mkdir -p $(B)/host
	$(HOSTCC) $(HOSTCFLAGS) $(HOSTSAN) -o $@ $(filter-out tools/drvinst/main.c,$(filter %.c,$^))

# mkreg: Windows 98 registry files from .REG text (the test images' SYSTEM.DAT)
$(B)/host/mkreg: tools/mkreg/mkreg.c common/reg.c common/creg.c common/reg.h common/creg.h
	@mkdir -p $(B)/host
	$(HOSTCC) $(HOSTCFLAGS) -o $@ $(filter %.c,$^)

$(B)/host/cregtest: tests/host/cregtest.c common/reg.c common/creg.c common/reg.h common/creg.h
	@mkdir -p $(B)/host
	$(HOSTCC) $(HOSTCFLAGS) $(HOSTSAN) -o $@ $(filter %.c,$^)

$(B)/host/vflattest: tests/host/vflattest.c kernel/vflat.h
	@mkdir -p $(B)/host
	$(HOSTCC) $(HOSTCFLAGS) $(HOSTSAN) -o $@ $<

$(B)/host/banktest: tests/host/banktest.c w32/gdi32/bank.h
	@mkdir -p $(B)/host
	$(HOSTCC) $(HOSTCFLAGS) $(HOSTSAN) -o $@ $<

$(B)/host/settingtest: tests/host/settingtest.c kernel/settings.h common/isasound.c common/isasound.h
	@mkdir -p $(B)/host
	$(HOSTCC) $(HOSTCFLAGS) $(HOSTSAN) -o $@ $(filter %.c,$^)

$(B)/host/joytest: tests/host/joytest.c common/joy.c common/joymap.c common/joy.h
	@mkdir -p $(B)/host
	$(HOSTCC) $(HOSTCFLAGS) $(HOSTSAN) -o $@ $(filter %.c,$^)

$(B)/SYSTEM.DAT: tests/registry/base.reg $(B)/host/mkreg
	$(B)/host/mkreg -s $@ -u $(B)/USER.DAT $<

# the DirectSound mixer's integer and MMX kernels against the plain mixer
$(B)/host/mixtest: tests/host/mixtest.c w32/dsound/mixk.c w32/dsound/mixmmx.c w32/dsound/mixk.h
	@mkdir -p $(B)/host
	$(HOSTCC) $(HOSTCFLAGS) $(HOSTSAN) -o $@ $(filter %.c,$^)

# the chip files no emulator in CI has, against models of their blitters
$(B)/host/chiptest: tests/host/chiptest.c tests/host/chip/gdi.h w32/gdi32/mach64.c w32/gdi32/ct.c w32/gdi32/neomagic.c w32/gdi32/radeon.c w32/gdi32/cirrus.c
	@mkdir -p $(B)/host
	$(HOSTCC) $(HOSTCFLAGS) $(HOSTSAN) -include tests/host/chip/gdi.h -o $@ tests/host/chiptest.c w32/gdi32/mach64.c w32/gdi32/ct.c w32/gdi32/neomagic.c w32/gdi32/radeon.c w32/gdi32/cirrus.c

# MPGFILE's MPEG-1 decoders against FFmpeg's decoding of the test files
$(B)/host/mpgtest: tests/host/mpgtest.c w32/mpgfile/video.c w32/mpgfile/audio.c w32/mpgfile/demux.c w32/mpgfile/mpg.h tests/host/mpghost.h
	@mkdir -p $(B)/host
	$(HOSTCC) $(HOSTCFLAGS) -DMPG_HOST $(HOSTSAN) -o $@ $(filter %.c,$^)

HOST_CHECKS := check-kernel check-gdi32 check-drivers check-registry check-sound check-input check-mpeg
.PHONY: $(HOST_CHECKS)
hosttest: $(HOST_CHECKS)

check-kernel: $(B)/host/vflattest $(B)/host/settingtest
	$(B)/host/vflattest
	$(B)/host/settingtest

check-gdi32: $(B)/host/banktest $(B)/host/chiptest
	$(B)/host/banktest
	$(B)/host/chiptest

check-drivers: $(B)/host/cfgtest $(B)/TESTVXD.VXD $(B)/host/drvinst
	$(B)/host/cfgtest $(B)/host/scratch tests/drivers/TESTDRV.INF $(B)/TESTVXD.VXD
	bash tests/drivers/packtest.sh $(B)/host/drvinst $(B)/host/packtest
	bash tests/drivers/rttest.sh $(B)/host/drvinst $(B)/host/rttest

check-registry: $(B)/host/cregtest
	$<

check-sound: $(B)/host/mixtest
	$<

check-input: $(B)/host/joytest
	$<

check-mpeg: $(B)/host/mpgtest
	$< tests/video

# Desktop shell: an ordinary Win32 GUI program, no C runtime (shell/);
# its strings in English and Russian are resources (shell/shell.rc)
$(B)/shell.res.o: shell/shell.rc shell/shellres.h $(ICONS)
	@mkdir -p $(B)
	$(WINDRES) -o $@ $<
$(B)/SHELL.EXE: shell/shell.c shell/shellres.h apps/dosprmpt/dosprmptres.h $(B)/shell.res.o shell/SHELL.INI
	@mkdir -p $(B)
	$(MINGW) -Os $(ARCH) -std=gnu11 -Wall -Wextra -Werror -s -nostdlib \
		-ffreestanding -fno-builtin -fno-asynchronous-unwind-tables -e _start@0 \
		-Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 -Wl,--minor-os-version,0 \
		-Wl,--disable-dynamicbase -Wl,--no-insert-timestamp -o $@ $< $(B)/shell.res.o -lkernel32 -luser32 -lgdi32
	cp shell/SHELL.INI $(B)/SHELL.INI

$(B)/guitest.res.o: tests/guitest.rc tools/mkres.py
	@mkdir -p $(B)
	python3 tools/mkres.py $(B)/guitest.ico $(B)/guitest.bmp
	$(WINDRES) -I $(B) -o $@ $<

# Keep the test at i486 on every CPU. Recompile just the changed group.
GUISRC := tests/guitest.c $(wildcard tests/guitest/*.c)
GUIOBJ := $(patsubst tests/%.c,$(B)/obj/%.o,$(GUISRC))
$(GUIOBJ): $(B)/obj/%.o: tests/%.c tests/guitest/guitest.h
	@mkdir -p $(@D)
	$(MINGW) -Os -march=i486 -mtune=pentium -ffreestanding -fno-asynchronous-unwind-tables -Wall -c -o $@ $<

$(B)/GUITEST.EXE: $(GUIOBJ) $(B)/guitest.res.o
	$(MINGW) -s -nostdlib -e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $^ -luser32 -lgdi32 -lkernel32

# MS-DOS Prompt: a DOS VM in a window (KERNEL32's W98RW_DosVm* functions);
# the EXE and the DLL link the same string resources (apps/dosprmpt/dosprmpt.rc)
$(B)/dosprmpt.res.o: apps/dosprmpt/dosprmpt.rc apps/dosprmpt/dosprmptres.h $(ICONS)
	@mkdir -p $(B)
	$(WINDRES) -o $@ $<
$(B)/DOSPRMPT.EXE: apps/dosprmpt/dosprmpt.c apps/dosprmpt/dosprmptres.h $(B)/dosprmpt.res.o
	@mkdir -p $(B)
	$(MINGW) -Os $(ARCH) -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter \
		-ffreestanding -fno-builtin -fno-tree-loop-distribute-patterns -nostdlib \
		-fno-asynchronous-unwind-tables -e _start@0 -Wl,--subsystem,windows:4.0 \
		-Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,--disable-dynamicbase \
		-Wl,--no-insert-timestamp -s -o $@ $< $(B)/dosprmpt.res.o -lkernel32 -luser32 -lgdi32 -ladvapi32 -lgcc

# Video for Windows (docs/directx/video.md, stage DX-9): MSVFW32.DLL (the
# compression manager, DrawDib, our Cinepak / Video 1 / RLE decompressors)
# and AVIFIL32.DLL (reading AVI files), private to each process at
# 070000000h and 070200000h. The decompressors are built for speed.
# AVITEST.EXE checks them on the AVI files in tests/video.
VFWSRC := w32/msvfw32/icm.c w32/msvfw32/drawdib.c w32/msvfw32/codec.c w32/msvfw32/mciwnd.c w32/lib/mini.c
VFWDEC := $(patsubst w32/msvfw32/%.c,$(B)/obj/vfw_%.o,w32/msvfw32/cvid.c w32/msvfw32/msvc.c w32/msvfw32/rle.c w32/msvfw32/iv32.c)
$(B)/obj/vfw_%.o: w32/msvfw32/%.c w32/msvfw32/msvfw.h w32/lib/mini.h
	@mkdir -p $(B)/obj
	$(MINGW) $(GUIFLAGS) -c -o $@ $<
$(B)/MSVFW32.DLL: $(VFWSRC) $(VFWDEC) w32/msvfw32/msvfw.h w32/lib/mini.h
	@mkdir -p $(B)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0x70000000 -Wl,-e,_DllMain@12 -o $@ $(VFWSRC) $(VFWDEC) \
		-lwinmm -luser32 -lgdi32 -lkernel32 -lgcc
AVISRC := $(wildcard w32/avifil32/*.c) w32/lib/mini.c
$(B)/AVIFIL32.DLL: $(AVISRC) w32/avifil32/avi.h w32/lib/mini.h $(B)/MSVFW32.DLL
	@mkdir -p $(B)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0x70200000 -Wl,-e,_DllMain@12 -o $@ $(AVISRC) \
		-lmsvfw32 -ladvapi32 -lkernel32 -luuid -lgcc
# MSACM32.DLL: the audio compression manager with built-in PCM, IMA ADPCM
# and Microsoft ADPCM drivers, and the wave mapper WINMM loads for formats
# the card cannot take, private at 070400000h.
ACMSRC := $(wildcard w32/msacm32/*.c) w32/lib/mini.c
$(B)/MSACM32.DLL: $(ACMSRC) w32/msacm32/acm.h w32/lib/mini.h
	@mkdir -p $(B)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0x70400000 -Wl,-e,_DllMain@12 -o $@ $(ACMSRC) \
		-lwinmm -luser32 -lkernel32 -lgcc
# MCIAVI32.DLL: the MCI "avivideo" driver WINMM loads for AVI files,
# private at 070600000h.
MCIAVISRC := $(wildcard w32/mciavi32/*.c) w32/lib/mini.c
$(B)/MCIAVI32.DLL: $(MCIAVISRC) w32/mciavi32/mciavi.h w32/winmm/mcistr.h w32/lib/mini.h
	@mkdir -p $(B)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0x70600000 -Wl,-e,_DllMain@12 -o $@ $(MCIAVISRC) \
		-lavifil32 -lmsvfw32 -lmsacm32 -lwinmm -luser32 -lgdi32 -lkernel32 -lgcc
# QUARTZ.DLL: the DirectShow filter graph manager over the MCI devices,
# private at 070800000h.
QUARTZSRC := $(wildcard w32/quartz/*.c) w32/lib/mini.c
$(B)/QUARTZ.DLL: $(QUARTZSRC) w32/quartz/quartz.h w32/quartz/quartz.def w32/lib/mini.h
	@mkdir -p $(B)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0x70800000 -Wl,-e,_DllMain@12 -Wl,--enable-stdcall-fixup -o $@ \
		$(QUARTZSRC) w32/quartz/quartz.def -lwinmm -ladvapi32 -luser32 -lgdi32 -lkernel32 -lgcc
# AMSTREAM.DLL: DirectShow multimedia streams into DirectDraw surfaces,
# private at 070C00000h.
AMSSRC := $(wildcard w32/amstream/*.c) w32/lib/mini.c
$(B)/AMSTREAM.DLL: $(AMSSRC) w32/amstream/amstream.def w32/lib/mini.h
	@mkdir -p $(B)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0x70C00000 -Wl,-e,_DllMain@12 -Wl,--enable-stdcall-fixup -o $@ \
		$(AMSSRC) w32/amstream/amstream.def -lavifil32 -lmsvfw32 -lddraw -lwinmm -ladvapi32 -luser32 -lgdi32 -lkernel32 -lgcc
# MPGFILE.DLL: the AVIFile file handler for MPEG-1 (system streams, video
# and Layer II audio elementary streams), private at 070A00000h. AVIFIL32
# finds it through HKCR\AVIFile\Extensions; the decoders are built for speed.
MPGSRC := w32/mpgfile/handler.c w32/mpgfile/demux.c w32/lib/mini.c
MPGDEC := $(B)/obj/mpg_video.o $(B)/obj/mpg_audio.o
$(B)/obj/mpg_%.o: w32/mpgfile/%.c w32/mpgfile/mpg.h w32/lib/mini.h
	@mkdir -p $(B)/obj
	$(MINGW) $(GUIFLAGS) -c -o $@ $<
$(B)/MPGFILE.DLL: $(MPGSRC) $(MPGDEC) w32/mpgfile/mpg.h w32/mpgfile/mpgfile.def w32/lib/mini.h
	@mkdir -p $(B)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0x70A00000 -Wl,-e,_DllMain@12 -Wl,--enable-stdcall-fixup -o $@ \
		$(MPGSRC) $(MPGDEC) w32/mpgfile/mpgfile.def -ladvapi32 -lkernel32 -lgcc
# SHDOCVW.DLL: the WebBrowser control (Shell.Explorer) as a stub: an empty
# page that programs can embed and navigate (Winamp's Minibrowser); there
# is no web browser. Private at 070E00000h; SHDOCVW.INF registers it.
$(B)/SHDOCVW.DLL: w32/shdocvw/shdocvw.c w32/shdocvw/shdocvw.def w32/lib/mini.c w32/lib/mini.h
	@mkdir -p $(B)
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0x70E00000 -Wl,-e,_DllMain@12 -Wl,--enable-stdcall-fixup -o $@ \
		w32/shdocvw/shdocvw.c w32/lib/mini.c w32/shdocvw/shdocvw.def -loleaut32 -luser32 -lgdi32 -lkernel32 -lgcc
$(B)/AVITEST.EXE: tests/avitest.c tests/video/frames.h tests/video/iv32.h
	@mkdir -p $(B)
	$(MINGW) -Os -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -lavifil32 -lmsvfw32 -lmsacm32 -lwinmm -luser32 -lgdi32 -lkernel32 -luuid -lgcc
$(B)/QZTEST.EXE: tests/qztest.c tests/video/frames.h
	@mkdir -p $(B)
	$(MINGW) -Os -s -nostdlib -ffreestanding -fno-asynchronous-unwind-tables -Wall -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -lole32 -lddraw -lavifil32 -lmsvfw32 -luser32 -lgdi32 -lkernel32 -lstrmiids -luuid -lgcc

# the same as a DLL, for the desktop shell: DosPromptOpen(cmd) opens a DOS
# window in the calling program (Win32 programs cannot start others yet)
$(B)/DOSPRMPT.DLL: apps/dosprmpt/dosprmpt.c apps/dosprmpt/dosprmptres.h $(B)/dosprmpt.res.o
	@mkdir -p $(B)
	$(MINGW) -Os $(ARCH) -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter \
		-DDOSPRMPT_DLL -ffreestanding -fno-builtin -fno-tree-loop-distribute-patterns -nostdlib \
		-fno-asynchronous-unwind-tables -shared -Wl,-e,_DllMain@12 -Wl,--kill-at \
		-Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,--disable-dynamicbase \
		-Wl,--no-insert-timestamp -s -o $@ $< $(B)/dosprmpt.res.o -lkernel32 -luser32 -lgdi32 -ladvapi32 -lgcc

# a DOS/4GW program for the DPMI test in a DOS window (scripts/dos4gw.sh)
build/dos4gw/DOS4GW.EXE: scripts/dos4gw.env scripts/dos4gw.sh
	bash scripts/dos4gw.sh
images: build/dos4gw/DOS4GW.EXE

$(FD)/boot.img:
	bash scripts/freedos.sh
$(FD)/FAT16.BIN: $(FD)/boot.img
	bash scripts/freedos.sh

# the master boot record of the system disk (scripts/mksystem.sh)
$(B)/MBR.BIN: loader/mbr.asm
	@mkdir -p $(B)
	$(NASM) -f bin -w+all -o $@ $<

# the DirectDraw HAL DLL of the test drivers (DX-10)
image-files: $(B)/W16THAL.DLL $(B)/W16AGP.DRV $(B)/W16DISP.DRV $(B)/W16RECT.DRV $(B)/W16MODE.DRV $(B)/W16HIGH.DRV $(B)/W16SND.DRV $(B)/HALTEST.EXE
image-files: $(B)/NLPROBE.EXE $(B)/DISPCHK.EXE $(B)/FLIPPROBE.EXE $(B)/GAMPROBE.EXE $(B)/MODEPROBE.EXE $(B)/VMPROBE.EXE $(B)/PENPROBE.EXE
# the chip drivers' tests (DX-5)
images: $(WDM) $(B)/TESTWDM.SYS $(B)/TESTMP.PCI $(WDMAUDIO) $(B)/AC97WDM.SYS
image-files: $(B)/WDMTEST.EXE $(B)/GARTTEST.EXE $(B)/NTKTEST.VXD $(B)/KSUSER.DLL $(B)/KSTEST.EXE $(B)/KDRVTEST.EXE $(B)/ACCTEST.EXE $(B)/OVLTEST.EXE $(B)/DRUNTEST.EXE $(B)/SWAPTEST.EXE $(B)/APMTEST.EXE $(B)/DBGTEST.EXE $(B)/BIGIMG.EXE
images: $(B)/W98TTF.DLL $(B)/TTTEST.EXE $(B)/ttf/LSANS.TTF
image-files: $(B)/USBTEST.EXE $(B)/SERTEST.EXE $(B)/W98AGENT.EXE $(B)/W98SYNC.EXE $(B)/W32PROBE.EXE $(B)/DISKBG.EXE $(FONTS) $(B)/NLSTEST.EXE $(B)/WINMM.DLL $(B)/SNDTEST.EXE $(B)/DSOUND.DLL $(B)/DSDMO.DLL $(B)/DSTEST.EXE $(B)/RECTEST.EXE $(B)/DINPUT.DLL $(B)/DINPUT8.DLL $(B)/DITEST.EXE $(DMDLLS) $(B)/DMTEST.EXE $(B)/W16HOST.DLL $(B)/W16TEST.EXE $(B)/W16TEST.DRV $(B)/W16DLG.DLL $(B)/W16MID.DRV $(B)/W16APP.EXE $(B)/W16RUN.EXE $(B)/ADVAPI32.DLL $(B)/REGEDIT.EXE $(B)/REGSVR32.EXE $(B)/GRPCONV.EXE $(B)/REGTEST.EXE $(B)/SYSTEM.DAT $(B)/SHELL.EXE $(B)/CONTROL.EXE $(B)/FM.EXE $(B)/DOSPRMPT.EXE $(B)/DOSPRMPT.DLL $(B)/DRVINST.EXE $(B)/host/drvinst $(B)/W32RUN.COM $(B)/KERNEL32.DLL $(B)/W32TEST.EXE $(B)/W32TDLL.DLL $(B)/W32TDL2.DLL $(B)/W32TSHR.DLL $(B)/W32TMIX.DLL $(B)/W32PROP.DLL $(B)/CONTEST.EXE $(B)/MSVCRT.DLL $(B)/CRTDLL.DLL $(B)/CRTTEST.EXE $(B)/GDI32.DLL $(B)/USER32.DLL $(B)/GUITEST.EXE $(B)/DDRAW.DLL $(B)/DXTEST.EXE $(B)/D3DIM.DLL $(B)/D3DTEST.EXE $(B)/D3D8.DLL $(B)/D3D8TEST.EXE $(B)/D3D9.DLL $(B)/D3D9TEST.EXE $(B)/D3DRM.DLL $(B)/D3DXOF.DLL $(B)/RMTEST.EXE $(B)/MSVFW32.DLL $(B)/AVIFIL32.DLL $(B)/AVITEST.EXE $(B)/COMCTL32.DLL $(B)/COMDLG32.DLL $(B)/SHELL32.DLL $(B)/OLE32.DLL $(B)/OLEAUT32.DLL $(B)/CFGMGR32.DLL $(B)/SETUPAPI.DLL $(B)/SHLWAPI.DLL $(B)/OLEDLG.DLL $(B)/VERSION.DLL $(B)/WSOCK32.DLL $(B)/WINSPOOL.DRV $(B)/APPTEST.EXE $(B)/FSTEST.EXE $(B)/COMTEST.EXE $(B)/COMTDLL.DLL $(B)/DSETUP.DLL $(B)/DPLAYX.DLL $(B)/DPLAY.DLL $(B)/DPNET.DLL $(B)/W98RW.COM $(B)/W98RW.SYS $(B)/NEWVM.COM $(B)/DOSMOUSE.COM $(B)/START.COM $(B)/WINXW.EXE $(B)/TESTVXD.VXD $(B)/IOSTEST.VXD $(B)/IFSTEST.VXD $(B)/IFSW32.EXE $(B)/CDW32.EXE $(B)/DIOCTEST.VXD $(B)/DIOCTEST.EXE $(TESTCOMS) $(FD)/boot.img $(B)/MSACM32.DLL $(B)/MCIAVI32.DLL $(B)/QUARTZ.DLL $(B)/AMSTREAM.DLL $(B)/QZTEST.EXE $(B)/MPGFILE.DLL $(B)/SHDOCVW.DLL $(B)/RPCRT4.DLL $(B)/IMM32.DLL $(B)/MPR.DLL $(B)/NTDLL.DLL $(B)/LZ32.DLL $(B)/CTL3D32.DLL

images: image-files
	B=$(B) bash scripts/mkimages.sh
	B=$(B) VCREDIST=$(VCREDIST) DRIVERPACK=$(DRIVERPACK) MODULES="$(MODULES)" bash scripts/mksystem.sh

# build/system.img, the system disk for a CF/SD card or a laptop's hard
# disk (docs/TESTING.md); SYSTEM_MB=n sets its size in MiB (default 120)
# and VCREDIST=1 adds Microsoft's Visual C++ runtime installers in
# C:\VCREDIST (docs/VCREDIST.md; off by default, never in CI); DRIVERPACK=1 (or all,
# or BASE,EXTRA) adds the hardware makers' Windows 98 drivers in
# C:\DRIVERS, with the index DRVINST /F and the control panel match them
# by (docs/DRIVERPACK.md; off by default, never in CI)
image-files: $(B)/MBR.BIN $(FD)/FAT16.BIN
system: images

test: all hosttest
	B=$(B) CPU=$(CPU) bash scripts/test-qemu.sh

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

clean:
	rm -rf $(B)/kernel $(B)/kernel.elf $(B)/kernel.map
	rm -f $(B)/*.COM $(B)/*.SYS $(B)/*.VXD $(B)/testvxd.* $(B)/iostest.* $(B)/*.img $(B)/cd.iso $(B)/MBR.BIN
	rm -rf $(B)/logs $(B)/host

distclean:
	rm -rf build

include scripts/modules.mk

.PHONY: all images image-files system cpus test hosttest winetest dxlog bench clean distclean
