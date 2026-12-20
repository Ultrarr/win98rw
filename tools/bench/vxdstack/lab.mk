# SPDX-License-Identifier: GPL-2.0-or-later
# Read after Makefile. Require a private output root for each mode.
v14 := build/vxdstack
ifneq ($(CPU),486)
$(error CPU=486 required)
endif
ifeq ($(B),$(v14)/positive)
v14_fail := 0
v14_guest := $(B)/DIOCTEST.EXE
else ifeq ($(B),$(v14)/refusal)
v14_fail := 1
v14_guest := $(B)/V14NEG.EXE
else
$(error Select B=$(v14)/positive or B=$(v14)/refusal)
endif

.PHONY: v14-lab
v14-lab: $(B)/W98RW.SYS $(v14_guest) $(B)/DIOCTEST.VXD

$(B)/kernel/dioc.o $(B)/kernel/vmm.o $(B)/kernel/cpu.o: $(B)/kernel/%.o: $(v14)/%.c $(v14)/roundtrip.inc tools/bench/vxdstack/lab.mk
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(DEPFLAGS) -Ikernel -DV14_REFUSE=$(v14_fail) -c -o $@ $<

$(B)/kernel/vxdcall.o: $(v14)/vxdcall.asm tools/bench/vxdstack/lab.mk
	@mkdir -p $(@D)
	$(NASM) -f elf32 -w+all -o $@ $<

$(B)/DIOCTEST.VXD: private override NASM += -DDIOC_STACK_TRACE
$(B)/V14NEG.EXE: $(v14)/negative.c
	@mkdir -p $(B)
	$(MINGW) $(TESTFLAGS) -Wextra -Werror \
		-e _start@0 -Wl,--subsystem,console:4.0 -Wl,--major-os-version,4 \
		-Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -o $@ $< -luser32 -lkernel32 -lgcc
