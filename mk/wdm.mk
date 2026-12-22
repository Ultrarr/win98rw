# The WDM layer (docs/WDM.md): NTKERN.VXD, a dynamic VxD in C that the
# kernel loads only when a device has a WDM driver; it loads NTOSKRNL.EXE
# and HAL.DLL (below) and the drivers.
LIBGCC32 = $(shell $(CC) -m32 -print-libgcc-file-name)
NTKVXDOBJ := $(B)/ntkern/ddb.o $(B)/ntkern/ntkern.o
$(B)/ntkern/ddb.o: ntkern/vxd/ddb.asm
	@mkdir -p $(B)/ntkern
	$(NASM) -f elf32 -w+all -o $@ $<
$(B)/ntkern/ntkern.o: ntkern/vxd/ntkern.c mk/wdm.mk mk/toolchain.mk
	@mkdir -p $(B)/ntkern
	$(CC) $(CFLAGS) -Os $(DEPFLAGS) -c -o $@ $<
$(B)/NTKERN.VXD: $(NTKVXDOBJ) tools/mkvxd.py tools/vxd.ld
	$(LD) -m elf_i386 -q -z noexecstack --no-warn-rwx-segments -T tools/vxd.ld -o $(B)/ntkern/ntkern.elf $(NTKVXDOBJ) $(LIBGCC32)
	python3 tools/mkvxd.py --dynamic $(B)/ntkern/ntkern.elf $@ NTKERN

# NTOSKRNL.EXE, the kernel-mode API of the drivers, against the DDK headers
# that come with mingw-w64 (include/ddk); its export table is made from
# its objects (tools/mkntdef.py). HAL.DLL only forwards to it.
DDKINC = $(shell printf '\043include <ntdef.h>\n' | $(MINGW) -E -x c - 2>/dev/null | sed -n 's|^\# [0-9]* "\(.*\)/ntdef.h".*|\1|p' | head -1)/ddk
NTKFLAGS = -Os $(ARCH) -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter -Wno-attributes -Wno-multichar \
	-ffreestanding -fno-builtin-printf -fno-tree-loop-distribute-patterns -fno-stack-protector \
	-fno-asynchronous-unwind-tables -D_CRTIMP= -I$(DDKINC)
NTKSRC := $(addprefix ntkern/ntoskrnl/,ke.c ob.c mm.c reg.c io.c rtl.c printf.c se.c init.c hal.c pci.c wine/iomgr.c)
NTKOBJ := $(patsubst ntkern/ntoskrnl/%.c,$(B)/ntoskrnl/%.o,$(NTKSRC))
DEPFILES += $(NTKOBJ:.o=.d) $(B)/ntkern/ntkern.d
$(B)/ntoskrnl/%.o: ntkern/ntoskrnl/%.c mk/wdm.mk mk/toolchain.mk
	@mkdir -p $(dir $@)
	$(MINGW) $(NTKFLAGS) $(DEPFLAGS) -c -o $@ $<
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
$(B)/AC97WDM.SYS: private ARCH := $(TESTARCH)
$(B)/AC97WDM.SYS: tests/wdm/ac97wdm.cpp tests/wdm/dmloop.cpp tests/wdm/pciloop.cpp $(RS)/gen/ddk/wdm.h $(B)/ros/libportcls.a
	@mkdir -p $(B)
	$(MINGWXX) $(filter-out -w,$(ROSFLAGS)) -D_WIN32_WINNT=0x502 -DNTDDI_VERSION=0x05020400 -Wall -Wextra -Werror \
		-Wno-unused-parameter -Wno-multichar -fno-exceptions -fno-rtti -fno-threadsafe-statics \
		-shared -nostdlib -nostartfiles -s -Wl,--subsystem,native -Wl,--image-base,0x10000 \
		-Wl,--enable-reloc-section -Wl,-e,_DriverEntry@8 -o $@ $< -L$(B)/ros -lportcls -lntoskrnl -lhal -lgcc
