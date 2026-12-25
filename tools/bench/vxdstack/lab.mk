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
$(addprefix $(B)/obj/KERNEL32/w32/kernel32/,thread.o device.o proc.o api.o exc.o file.o): $(B)/obj/KERNEL32/w32/kernel32/%.o: $(v14_src)/%.c $(v14_src)/k32.h $(v14_tools)/lab.mk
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
$(eval $(call console,VQTEST,$(v14_tools)/queue.c))
$(eval $(call vxd,QUEUEVXD.VXD,QUEUEVXD,$(v14_tools)/queue.asm,,,--dynamic))
$(eval $(call console,VQSCALE,$(v14_tools)/scale.c))
$(eval $(call vxd,SCALEVXD.VXD,SCALEVXD,$(v14_tools)/scale.asm,,,--dynamic))
$(eval $(call console,VLTEST,$(v14_tools)/life.c))
$(eval $(call vxd,LIFEVXD.VXD,LIFEVXD,$(v14_tools)/life.asm,,,--dynamic))
# Keep the guest DDB and filename, but never replace the comparison pair.
.PHONY: vq-residency
vq-residency: $(B)/residency/LIFEVXD.VXD $(B)/VLTEST.EXE
$(eval $(call vxd,residency/LIFEVXD.VXD,LIFEVXD,$(v14_tools)/life.asm,,-DLIFE_RESIDENCY,--dynamic))
# Explicit parent signals bracket TerminateProcess.
.PHONY: vq-controlled
vq-controlled: $(B)/VCTEST.EXE $(B)/EXITVXD.VXD
.PHONY: vq-late
vq-late: $(B)/late/VCTEST.EXE $(B)/EXITVXD.VXD
include $(v14_tools)/primary.mk
.PHONY: vq-suspend
vq-suspend: $(B)/suspend/VCTEST.EXE $(B)/EXITVXD.VXD
$(eval $(call console,suspend/VCTEST,$(v14_tools)/controlled.c,-DVC_SUSPEND))
$(eval $(call console,late/VCTEST,$(v14_tools)/controlled.c,-DVC_LATE))
$(eval $(call console,VCTEST,$(v14_tools)/controlled.c))
$(eval $(call vxd,EXITVXD.VXD,EXITVXD,$(v14_tools)/controlled.asm,,,--dynamic))

# What a driver finds after a wait, and page faults on a private stack.
# control/ needs no queue kernel. se/ and se-freed/ hold single rounds.
.PHONY: vq-owner
vq-owner: $(addprefix $(B)/,VOTEST.EXE control/VOTEST.EXE se/VOTEST.EXE se-freed/VOTEST.EXE OWNRVXD.VXD OWNRVXB.VXD)
$(eval $(call console,VOTEST,$(v14_tools)/owner.c))
$(eval $(call console,control/VOTEST,$(v14_tools)/owner.c,-DVO_FIRST=0 -DVO_LAST=0))
$(eval $(call console,se/VOTEST,$(v14_tools)/owner.c,-DVO_FIRST=1 -DVO_LAST=1))
$(eval $(call console,se-freed/VOTEST,$(v14_tools)/owner.c,-DVO_FIRST=3 -DVO_LAST=3))
$(eval $(call vxd,OWNRVXD.VXD,OWNRVXD,$(v14_tools)/owner.asm,,,--dynamic))
$(eval $(call vxd,OWNRVXB.VXD,OWNRVXB,$(v14_tools)/owner.asm,,-DVO_SECOND,--dynamic))

# Posts before and during a wait, deeper nesting and unrelated IRQs.
.PHONY: vq-race
vq-race: $(B)/VRTEST.EXE $(B)/RACEVXD.VXD
$(eval $(call console,VRTEST,$(v14_tools)/race.c))
$(eval $(call vxd,RACEVXD.VXD,RACEVXD,$(v14_tools)/race.asm,,,--dynamic))

# Disk waits, shared owners, late and missing posts at process exit.
.PHONY: vq-tail
vq-tail: $(B)/VTTEST.EXE $(B)/lost/VTTEST.EXE $(B)/TAILVXD.VXD
$(eval $(call console,VTTEST,$(v14_tools)/tail.c))
$(eval $(call console,lost/VTTEST,$(v14_tools)/tail.c,-DVT_LOST))
$(eval $(call vxd,TAILVXD.VXD,TAILVXD,$(v14_tools)/tail.asm,,,--dynamic))

# Two independent devices, with or without a post to the first.
.PHONY: vq-dual
vq-dual: $(B)/VDTEST.EXE $(B)/lost/VDTEST.EXE $(B)/EXITVXD.VXD $(B)/EXITVXB.VXD
$(eval $(call console,VDTEST,$(v14_tools)/dual.c))
$(eval $(call console,lost/VDTEST,$(v14_tools)/dual.c,-DVD_LOST))
$(eval $(call vxd,EXITVXB.VXD,EXITVXB,$(v14_tools)/controlled.asm,,-DVD_SECOND,--dynamic))

# Reuse the ordinary DIOCTEST driver for every kernel in the comparison.
.PHONY: vq-perf
vq-perf: $(B)/VPTEST.EXE $(B)/DIOCTEST.VXD
$(eval $(call console,VPTEST,$(v14_tools)/perf.c))

# Cross-process and nested event probe, separate from the VLTEST driver.
.PHONY: vq-cross
vq-cross: $(B)/cross/LIFEVXD.VXD $(B)/VXTEST.EXE
$(eval $(call console,VXTEST,$(v14_tools)/cross.c))
$(eval $(call vxd,cross/LIFEVXD.VXD,LIFEVXD,$(v14_tools)/life.asm,,-DLIFE_CROSS -DLIFE_RESIDENCY,--dynamic))
$(eval $(call console,VBTEST,$(v14_tools)/burst.c))
$(eval $(call vxd,BURSTVXD.VXD,BURSTVXD,$(v14_tools)/burst.asm,,,--dynamic))
else ifeq ($(v14_mode),peer)
v14-lab: $(B)/W98RW.SYS $(B)/VXDWAIT.EXE $(B)/WAITVXD.VXD $(B)/V15CTX.EXE
v14_objects := dioc vmm cpu dpmi
v14_include := peer.inc
$(eval $(call console,V15CTX,$(v14_src)/peer_x87.c,-Itests))
else ifneq ($(filter cost policy,$(v14_mode)),)
v14-lab: $(B)/W98RW.SYS $(B)/V14COST.EXE $(B)/DIOCTEST.VXD
v14_objects := dioc
v14_include := cost.inc
v14_flags += -DV14_POLICY=$(if $(filter policy,$(v14_mode)),1,0)
$(eval $(call console,V14COST,$(v14_src)/guest.c $(v14_tools)/guest.inc,-I$(v14_tools) -Itests \
	$(if $(filter policy,$(v14_mode)),-DV14_SLOTS=7 -DV14_ROUNDS=7)))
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
$(eval $(call vxd,V14TEST.VXD,DIOCTEST,$(v14_src)/dioctest.asm,,-DDIOC_STACK_TRACE,--dynamic))

$(eval $(call console,V14NEG,$(v14_src)/negative.c,-I$(v14_tools) -Itests))
