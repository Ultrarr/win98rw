# SPDX-License-Identifier: GPL-2.0-or-later
# Read after Makefile. Require a private output root for each mode.
v14 := build/vxdstack
ifneq ($(CPU),486)
$(error CPU=486 required)
endif
v14_modes := positive refusal pressure irq nested stress warm wait cost peer queue
ifeq ($(filter $(addprefix $(v14)/,$(v14_modes)),$(B)),)
$(error Select B=$(v14)/MODE with MODE in $(v14_modes))
endif
v14_mode := $(notdir $(B))
v14_src := $(B)/src
v14_tools := tools/bench/vxdstack
v14_flags := -DV14_WAIT=$(if $(filter wait,$(v14_mode)),1,0) \
             -DV14_REFUSE=$(if $(filter refusal,$(v14_mode)),1,0) \
             -DV14_PRESSURE=$(if $(filter pressure stress warm,$(v14_mode)),1,0) \
             -DV14_IRQ=$(if $(filter irq stress warm,$(v14_mode)),1,0) \
             -DV14_NESTED=$(if $(filter nested stress warm,$(v14_mode)),1,0)
v14_guest := $(B)/$(if $(filter refusal pressure stress warm,$(v14_mode)),V14NEG,DIOCTEST).EXE

.PHONY: v14-lab
ifeq ($(v14_mode),queue)
VQ_STACK_PAGES ?= 1
v14_flags += -DVQ_STACK_PAGES=$(VQ_STACK_PAGES)
.PHONY: vq-guests vq-scale vq-burst vq-runtime
vq-runtime: $(B)/KERNEL32.DLL
# Only the queue lab's DLL knows the pending result of thread termination.
$(addprefix $(B)/obj/KERNEL32/w32/kernel32/,thread.o device.o): $(B)/obj/KERNEL32/w32/kernel32/%.o: $(v14_src)/%.c $(v14_src)/k32.h $(v14_tools)/lab.mk
	@mkdir -p $(@D)
	$(MINGW) $(filter-out -Wl% -s,$(KERNEL32_FLAGS)) -Iw32/kernel32 $(PE_EXTRA) $(DEPFLAGS) -c -o $@ $<
vq-burst: $(B)/VBTEST.EXE $(B)/BURSTVXD.VXD
vq-guests: $(B)/VQTEST.EXE $(B)/QUEUEVXD.VXD
vq-scale: $(B)/VQSCALE.EXE $(B)/SCALEVXD.VXD
v14-lab: $(B)/W98RW.SYS vq-guests
v14_objects := dioc vmm cpu dpmi
v14_include := queue.inc
$(B)/VQTEST.EXE: $(v14_tools)/queue.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) $(WAITFLAGS) -Wextra -Werror -e _start@0 -o $@ $< -lkernel32 -lgcc
$(B)/QUEUEVXD.VXD: $(v14_tools)/queue.asm tools/mkvxd.py tools/vxd.ld
	@mkdir -p $(B)
	$(NASM) -f elf32 -w+all -o $(B)/queue.o $<
	$(LD) -m elf_i386 -q --no-warn-rwx-segments -T tools/vxd.ld -o $(B)/queue.elf $(B)/queue.o
	python3 tools/mkvxd.py --dynamic $(B)/queue.elf $@ QUEUEVXD
$(B)/VQSCALE.EXE: $(v14_tools)/scale.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) $(WAITFLAGS) -Wextra -Werror -e _start@0 -o $@ $< -lkernel32 -lgcc
$(B)/SCALEVXD.VXD: $(v14_tools)/scale.asm tools/mkvxd.py tools/vxd.ld
	@mkdir -p $(B)
	$(NASM) -f elf32 -w+all -o $(B)/scale.o $<
	$(LD) -m elf_i386 -q --no-warn-rwx-segments -T tools/vxd.ld -o $(B)/scale.elf $(B)/scale.o
	python3 tools/mkvxd.py --dynamic $(B)/scale.elf $@ SCALEVXD
$(B)/VBTEST.EXE: $(v14_tools)/burst.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) $(WAITFLAGS) -Wextra -Werror -e _start@0 -o $@ $< -lkernel32 -lgcc
$(B)/BURSTVXD.VXD: $(v14_tools)/burst.asm tools/mkvxd.py tools/vxd.ld
	@mkdir -p $(B)
	$(NASM) -f elf32 -w+all -o $(B)/burst.o $<
	$(LD) -m elf_i386 -q --no-warn-rwx-segments -T tools/vxd.ld -o $(B)/burst.elf $(B)/burst.o
	python3 tools/mkvxd.py --dynamic $(B)/burst.elf $@ BURSTVXD
else ifeq ($(v14_mode),peer)
v14-lab: $(B)/W98RW.SYS $(B)/VXDWAIT.EXE $(B)/WAITVXD.VXD $(B)/V15CTX.EXE
v14_objects := dioc vmm cpu dpmi
v14_include := peer.inc
$(B)/V15CTX.EXE: $(v14_src)/peer_x87.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) $(WAITFLAGS) -Wextra -Werror -e _start@0 -o $@ $< -lkernel32 -lgcc
else ifeq ($(v14_mode),cost)
v14-lab: $(B)/W98RW.SYS $(B)/V14COST.EXE $(B)/DIOCTEST.VXD
v14_objects := dioc
v14_include := cost.inc
$(B)/V14COST.EXE: $(v14_src)/guest.c $(v14_tools)/guest.inc
else
v14-lab: $(B)/W98RW.SYS $(v14_guest) $(B)/V14TEST.VXD
v14_objects := dioc vmm cpu
v14_include := roundtrip.inc
endif

$(addprefix $(B)/kernel/,$(addsuffix .o,$(v14_objects))): $(B)/kernel/%.o: $(v14_src)/%.c $(v14_tools)/$(v14_include) $(v14_tools)/lab.mk
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(DEPFLAGS) -Ikernel -I$(v14_tools) $(v14_flags) -c -o $@ $<

ifeq ($(v14_mode),queue)
# Make cannot see a changed VQ_STACK_PAGES in the command line.
# Only dioc.o uses the setting, so always recompile it for this lab.
.PHONY: vq-stack-size
$(B)/kernel/dioc.o: vq-stack-size
endif

$(B)/kernel/vxdcall.o: $(v14_src)/vxdcall.asm $(v14_tools)/lab.mk
	@mkdir -p $(@D)
	$(NASM) -f elf32 -w+all -o $@ $<

# Keep the generated driver separate from the ordinary DIOCTEST target.
$(B)/V14TEST.VXD: $(v14_src)/dioctest.asm tools/mkvxd.py tools/vxd.ld
	@mkdir -p $(@D)
	$(NASM) -DDIOC_STACK_TRACE -f elf32 -w+all -o $(B)/v14test.o $<
	$(LD) -m elf_i386 -q --no-warn-rwx-segments -T tools/vxd.ld -o $(B)/v14test.elf $(B)/v14test.o
	python3 tools/mkvxd.py --dynamic $(B)/v14test.elf $@ DIOCTEST

$(B)/V14NEG.EXE: $(v14_src)/negative.c
$(B)/V14NEG.EXE $(B)/V14COST.EXE:
	@mkdir -p $(B)
	$(MINGW) -I$(v14_tools) $(TESTFLAGS) -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -luser32 -lkernel32 -lgcc
