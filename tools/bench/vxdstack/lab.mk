# SPDX-License-Identifier: GPL-2.0-or-later
# Read after Makefile. Require a private output root for each mode.
v14 := build/vxdstack
ifneq ($(CPU),486)
$(error CPU=486 required)
endif
v14_modes := positive refusal pressure irq nested stress warm wait cost policy peer queue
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
VQ_PREEMPTIBLE ?= 0
VQ_RETRY_UNLOAD ?= 0
VQ_TRACE_WAIT ?= 0
v14_flags += -DVQ_STACK_PAGES=$(VQ_STACK_PAGES) -DVQ_PREEMPTIBLE=$(VQ_PREEMPTIBLE) \
             -DVQ_RETRY_UNLOAD=$(VQ_RETRY_UNLOAD) -DVQ_TRACE_WAIT=$(VQ_TRACE_WAIT)
.PHONY: vq-guests vq-scale vq-burst vq-runtime
vq-runtime: $(B)/KERNEL32.DLL
# Only the queue lab's DLL knows the pending result of thread termination.
$(addprefix $(B)/obj/KERNEL32/w32/kernel32/,thread.o device.o proc.o api.o exc.o start.o file.o): $(B)/obj/KERNEL32/w32/kernel32/%.o: $(v14_src)/%.c $(v14_src)/k32.h $(v14_tools)/lab.mk
	@mkdir -p $(@D)
	$(MINGW) $(filter-out -Wl% -s,$(KERNEL32_FLAGS)) -Iw32/kernel32 $(PE_EXTRA) $(DEPFLAGS) -c -o $@ $<
.PHONY: vq-life
vq-life: $(B)/VLTEST.EXE $(B)/LIFEVXD.VXD
vq-burst: $(B)/VBTEST.EXE $(B)/BURSTVXD.VXD
vq-guests: $(B)/VQTEST.EXE $(B)/QUEUEVXD.VXD
vq-scale: $(B)/VQSCALE.EXE $(B)/SCALEVXD.VXD
v14-lab: $(B)/W98RW.SYS vq-guests
v14_objects := dioc vmm vmmev cpu dpmi vxdldr ios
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
$(B)/VLTEST.EXE: $(v14_tools)/life.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) $(WAITFLAGS) -Wextra -Werror -e _start@0 -o $@ $< -lkernel32 -lgcc
$(B)/LIFEVXD.VXD: $(v14_tools)/life.asm tools/mkvxd.py tools/vxd.ld
	@mkdir -p $(B)
	$(NASM) -f elf32 -w+all -o $(B)/life.o $<
	$(LD) -m elf_i386 -q --no-warn-rwx-segments -T tools/vxd.ld -o $(B)/life.elf $(B)/life.o
	python3 tools/mkvxd.py --dynamic $(B)/life.elf $@ LIFEVXD
# Keep the guest DDB and filename, but never replace the comparison pair.
.PHONY: vq-residency
vq-residency: $(B)/residency/LIFEVXD.VXD $(B)/VLTEST.EXE
$(B)/residency/LIFEVXD.VXD: $(v14_tools)/life.asm tools/mkvxd.py tools/vxd.ld
	@mkdir -p $(@D)
	$(NASM) -DLIFE_RESIDENCY -f elf32 -w+all -o $(@D)/life.o $<
	$(LD) -m elf_i386 -q --no-warn-rwx-segments -T tools/vxd.ld -o $(@D)/life.elf $(@D)/life.o
	python3 tools/mkvxd.py --dynamic $(@D)/life.elf $@ LIFEVXD
# Explicit parent signals bracket TerminateProcess.
.PHONY: vq-controlled
vq-controlled: $(B)/VCTEST.EXE $(B)/EXITVXD.VXD
.PHONY: vq-late
vq-late: $(B)/late/VCTEST.EXE $(B)/EXITVXD.VXD
include $(v14_tools)/primary.mk
.PHONY: vq-suspend
vq-suspend: $(B)/suspend/VCTEST.EXE $(B)/EXITVXD.VXD
$(B)/suspend/VCTEST.EXE: $(v14_tools)/controlled.c
	@mkdir -p $(@D)
	$(MINGW) $(TESTFLAGS) $(WAITFLAGS) -DVC_SUSPEND -Wextra -Werror -e _start@0 -o $@ $< -lkernel32 -lgcc
$(B)/late/VCTEST.EXE: $(v14_tools)/controlled.c
	@mkdir -p $(@D)
	$(MINGW) $(TESTFLAGS) $(WAITFLAGS) -DVC_LATE -Wextra -Werror -e _start@0 -o $@ $< -lkernel32 -lgcc
$(B)/VCTEST.EXE: $(v14_tools)/controlled.c
	@mkdir -p $(@D)
	$(MINGW) $(TESTFLAGS) $(WAITFLAGS) -Wextra -Werror -e _start@0 -o $@ $< -lkernel32 -lgcc
$(B)/EXITVXD.VXD: $(v14_tools)/controlled.asm tools/mkvxd.py tools/vxd.ld
	@mkdir -p $(@D)
	$(NASM) -f elf32 -w+all -o $(B)/controlled.o $<
	$(LD) -m elf_i386 -q --no-warn-rwx-segments -T tools/vxd.ld -o $(B)/controlled.elf $(B)/controlled.o
	python3 tools/mkvxd.py --dynamic $(B)/controlled.elf $@ EXITVXD

# What a driver finds after a wait, and page faults on a private stack.
# control/ needs no queue kernel. se/ and se-freed/ hold single rounds.
.PHONY: vq-owner
vq-owner: $(addprefix $(B)/,VOTEST.EXE control/VOTEST.EXE se/VOTEST.EXE se-freed/VOTEST.EXE OWNRVXD.VXD OWNRVXB.VXD)
$(B)/control/VOTEST.EXE: VO_FLAGS := -DVO_FIRST=0 -DVO_LAST=0
$(B)/se/VOTEST.EXE: VO_FLAGS := -DVO_FIRST=1 -DVO_LAST=1
$(B)/se-freed/VOTEST.EXE: VO_FLAGS := -DVO_FIRST=3 -DVO_LAST=3
$(B)/VOTEST.EXE $(B)/control/VOTEST.EXE $(B)/se/VOTEST.EXE $(B)/se-freed/VOTEST.EXE: $(v14_tools)/owner.c
	@mkdir -p $(@D)
	$(MINGW) $(TESTFLAGS) $(WAITFLAGS) $(VO_FLAGS) -Wextra -Werror -e _start@0 -o $@ $< -lkernel32 -lgcc
$(B)/OWNRVXB.VXD: VO_SECOND := -DVO_SECOND
$(B)/OWNRVXD.VXD $(B)/OWNRVXB.VXD: $(B)/%.VXD: $(v14_tools)/owner.asm tools/mkvxd.py tools/vxd.ld
	@mkdir -p $(@D)
	$(NASM) $(VO_SECOND) -f elf32 -w+all -o $(B)/$*.o $<
	$(LD) -m elf_i386 -q --no-warn-rwx-segments -T tools/vxd.ld -o $(B)/$*.elf $(B)/$*.o
	python3 tools/mkvxd.py --dynamic $(B)/$*.elf $@ $*

# Posts before and during a wait, deeper nesting and unrelated IRQs.
.PHONY: vq-race
vq-race: $(B)/VRTEST.EXE $(B)/RACEVXD.VXD
$(B)/VRTEST.EXE: $(v14_tools)/race.c
	@mkdir -p $(@D)
	$(MINGW) $(TESTFLAGS) $(WAITFLAGS) -Wextra -Werror -e _start@0 -o $@ $< -lkernel32 -lgcc
$(B)/RACEVXD.VXD: $(v14_tools)/race.asm tools/mkvxd.py tools/vxd.ld
	@mkdir -p $(@D)
	$(NASM) -f elf32 -w+all -o $(B)/race.o $<
	$(LD) -m elf_i386 -q --no-warn-rwx-segments -T tools/vxd.ld -o $(B)/race.elf $(B)/race.o
	python3 tools/mkvxd.py --dynamic $(B)/race.elf $@ RACEVXD

# Disk waits, shared owners, late and missing posts at process exit.
.PHONY: vq-tail
vq-tail: $(B)/VTTEST.EXE $(B)/lost/VTTEST.EXE $(B)/TAILVXD.VXD
$(B)/lost/VTTEST.EXE: VT_FLAGS := -DVT_LOST
$(B)/VTTEST.EXE $(B)/lost/VTTEST.EXE: $(v14_tools)/tail.c
	@mkdir -p $(@D)
	$(MINGW) $(TESTFLAGS) $(WAITFLAGS) $(VT_FLAGS) -Wextra -Werror -e _start@0 -o $@ $< -lkernel32 -lgcc
$(B)/TAILVXD.VXD: $(v14_tools)/tail.asm tools/mkvxd.py tools/vxd.ld
	@mkdir -p $(@D)
	$(NASM) -f elf32 -w+all -o $(B)/tail.o $<
	$(LD) -m elf_i386 -q --no-warn-rwx-segments -T tools/vxd.ld -o $(B)/tail.elf $(B)/tail.o
	python3 tools/mkvxd.py --dynamic $(B)/tail.elf $@ TAILVXD

# Two independent devices, with or without a post to the first.
.PHONY: vq-dual
vq-dual: $(B)/VDTEST.EXE $(B)/lost/VDTEST.EXE $(B)/EXITVXD.VXD $(B)/EXITVXB.VXD
$(B)/lost/VDTEST.EXE: VD_FLAGS := -DVD_LOST
$(B)/VDTEST.EXE $(B)/lost/VDTEST.EXE: $(v14_tools)/dual.c
	@mkdir -p $(@D)
	$(MINGW) $(TESTFLAGS) $(WAITFLAGS) $(VD_FLAGS) -Wextra -Werror -e _start@0 -o $@ $< -lkernel32 -lgcc
$(B)/EXITVXB.VXD: $(v14_tools)/controlled.asm tools/mkvxd.py tools/vxd.ld
	@mkdir -p $(@D)
	$(NASM) -DVD_SECOND -f elf32 -w+all -o $(B)/second.o $<
	$(LD) -m elf_i386 -q --no-warn-rwx-segments -T tools/vxd.ld -o $(B)/second.elf $(B)/second.o
	python3 tools/mkvxd.py --dynamic $(B)/second.elf $@ EXITVXB

# Reuse the ordinary DIOCTEST driver for every kernel in the comparison.
.PHONY: vq-perf
vq-perf: $(B)/VPTEST.EXE $(B)/DIOCTEST.VXD
$(B)/VPTEST.EXE: $(v14_tools)/perf.c
	@mkdir -p $(@D)
	$(MINGW) -pipe $(TESTFLAGS) -Wextra -Werror -e _start@0 $(WAITFLAGS) \
		-Wl,--no-insert-timestamp -o $@ $< -lkernel32 -lgcc

# Cross-process and nested event probe, separate from the VLTEST driver.
.PHONY: vq-cross
vq-cross: $(B)/cross/LIFEVXD.VXD $(B)/VXTEST.EXE
$(B)/VXTEST.EXE: $(v14_tools)/cross.c
	@mkdir -p $(@D)
	$(MINGW) $(TESTFLAGS) $(WAITFLAGS) -Wextra -Werror -e _start@0 -o $@ $< -lkernel32 -lgcc
$(B)/cross/LIFEVXD.VXD: $(v14_tools)/life.asm tools/mkvxd.py tools/vxd.ld
	@mkdir -p $(@D)
	$(NASM) -DLIFE_CROSS -DLIFE_RESIDENCY -f elf32 -w+all -o $(@D)/life.o $<
	$(LD) -m elf_i386 -q --no-warn-rwx-segments -T tools/vxd.ld -o $(@D)/life.elf $(@D)/life.o
	python3 tools/mkvxd.py --dynamic $(@D)/life.elf $@ LIFEVXD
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
else ifneq ($(filter cost policy,$(v14_mode)),)
v14-lab: $(B)/W98RW.SYS $(B)/V14COST.EXE $(B)/DIOCTEST.VXD
v14_objects := dioc
v14_include := cost.inc
v14_flags += -DV14_POLICY=$(if $(filter policy,$(v14_mode)),1,0)
$(B)/V14COST.EXE: V14_GUEST := $(if $(filter policy,$(v14_mode)),-DV14_SLOTS=7 -DV14_ROUNDS=7)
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
# Stack size, preemption and unload policy affect dioc.o.
.PHONY: vq-stack-size
$(B)/kernel/dioc.o $(B)/kernel/vmm.o $(B)/kernel/ios.o: vq-stack-size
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
	$(MINGW) -I$(v14_tools) $(V14_GUEST) $(TESTFLAGS) -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -luser32 -lkernel32 -lgcc
