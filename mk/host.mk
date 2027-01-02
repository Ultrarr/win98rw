HOSTCC ?= gcc
HOSTSAN ?= -fsanitize=address,undefined
HOSTCFLAGS := -O1 -g -std=gnu11 -Wall -Wextra -Werror -Wno-format-truncation
$(B)/host/drvinst: $(DRVSRC) $(DRVHDR)
	@mkdir -p $(B)/host
	$(HOSTCC) $(HOSTCFLAGS) -o $@ $(DRVSRC)

# $(call hosttest_bin,NAME,sources,flags,other prerequisites,libraries): B/host/NAME.
# With one source the compiler lists its headers and the kernel or DLL
# sources it includes. With several, name the headers.
HOSTDEPS = -MMD -MP -MF $(B)/host/$1.d -MT $$@
define hosttest_bin
DEPFILES += $(B)/host/$1.d
$(B)/host/$1: $2 $4
	@mkdir -p $(B)/host
	$(HOSTCC) $(HOSTCFLAGS) $(HOSTSAN) $(HOSTDEPS) $3 -o $$@ $$(filter %.c,$2 $4) $5
endef
# Checks of code with 32-bit assembly: 32-bit like GDI32, and like it without
# a frame pointer, which the ELF compiler keeps by default (the loops need
# all seven registers). No C library.
define hosttest32
DEPFILES += $(B)/host/$1.d
$(B)/host/$1: tests/host/$1.c
	@mkdir -p $(B)/host
	$(CC) -m32 -march=i486 -O2 -fomit-frame-pointer -std=gnu11 -Wall -Wextra -Werror -ffreestanding \
		-fno-stack-protector -fno-pie -fno-asynchronous-unwind-tables -static -nostdlib -Wl,--build-id=none $(HOSTDEPS) -o $$@ $$<
endef

$(eval $(call hosttest_bin,cfgtest,tests/host/cfgtest.c tools/control/settings.c $(filter-out tools/drvinst/main.c,$(DRVSRC)),,$(DRVHDR) $(wildcard tools/control/*.h)))

# mkreg: Windows 98 registry files from .REG text (the test images' SYSTEM.DAT)
$(B)/host/mkreg: tools/mkreg/mkreg.c common/reg.c common/creg.c common/reg.h common/creg.h
	@mkdir -p $(B)/host
	$(HOSTCC) $(HOSTCFLAGS) -o $@ $(filter %.c,$^)
# mkreg writes a matching pair, even when just one hive is missing.
$(B)/SYSTEM.DAT $(B)/USER.DAT &: tests/registry/base.reg $(B)/host/mkreg
	$(B)/host/mkreg -s $(B)/SYSTEM.DAT -u $(B)/USER.DAT $<

$(eval $(call hosttest_bin,cregtest,tests/host/cregtest.c common/reg.c common/creg.c,,$(wildcard common/*.h)))
$(eval $(call hosttest_bin,vflattest,tests/host/vflattest.c))
$(eval $(call hosttest_bin,settingtest,tests/host/settingtest.c common/isasound.c,,$(wildcard kernel/settings.h common/*.h)))
$(eval $(call hosttest_bin,heaptest,tests/host/heaptest.c))
$(eval $(call hosttest_bin,cachetest,tests/host/cachetest.c))
$(eval $(call hosttest_bin,borrowtest,tests/host/cachetest.c,-DBORROW))
$(eval $(call hosttest_bin,msdtest,tests/host/msdtest.c))
$(eval $(call hosttest_bin,pcctest,tests/host/pcctest.c,-Wno-int-to-pointer-cast))
$(eval $(call hosttest_bin,banktest,tests/host/banktest.c))
$(eval $(call hosttest_bin,rollbacktest,tests/host/rollbacktest.c))
$(eval $(call hosttest_bin,cptest,tests/host/cptest.c,-Wno-unused-variable -I$(B),$(B)/cptab.h))
$(eval $(call hosttest_bin,joytest,tests/host/joytest.c common/joy.c common/joymap.c,,w32/dinput/axis.h $(wildcard common/*.h)))
# the DirectSound mixer's integer and MMX kernels against the plain mixer
$(eval $(call hosttest_bin,mixtest,tests/host/mixtest.c w32/dsound/mixk.c w32/dsound/mixmmx.c,,w32/dsound/mixk.h))
# the same for the DirectMusic synthesizer's loops
$(eval $(call hosttest_bin,smftest,tests/host/smftest.c))
$(eval $(call hosttest_bin,variationtest,tests/host/variationtest.c))
$(eval $(call hosttest_bin,pitchtest,tests/host/pitchtest.c w32/dm/pitch.c,,w32/dm/pitch.h))
$(eval $(call hosttest_bin,harmonytest,tests/host/harmonytest.c w32/dm/harmony.c,,w32/dm/harmony.h))
$(eval $(call hosttest_bin,sysextest,tests/host/sysextest.c,,w32/dm/events.h))
$(eval $(call hosttest_bin,dlbuildtest,tests/host/dlbuildtest.c,,w32/dm/dlbuild.h))
$(eval $(call hosttest_bin,syntest,tests/host/syntest.c w32/dm/synk.c w32/dm/synmmx.c,,w32/dm/synk.h w32/dm/synverb.h))
# the chip files no emulator in CI has, against models of their blitters
$(eval $(call hosttest_bin,chiptest,tests/host/chiptest.c $(VIDEO_CHIPS),-include tests/host/chip/gdi.h,$(wildcard tests/host/chip/*.h w32/gdi32/*.h)))
# DirectDraw's rectangular video memory heaps against Windows 98 SE's placement
$(eval $(call hosttest_bin,recttest,tests/host/recttest.c,-DRECT_HOST))
# DirectDraw's DXT1 to DXT5 blocks
$(eval $(call hosttest_bin,dxttest,tests/host/dxttest.c w32/ddraw/dxt.c,,w32/ddraw/dxt.h))
# the frame counter
$(eval $(call hosttest_bin,frtest,tests/host/frtest.c w32/lib/framerate.c,,w32/lib/framerate.h))
# MPGFILE's MPEG-1 decoders against FFmpeg's decoding of the test files
# (with the MMX code of the P-MMX and P2 builds, and without as on the 486)
MPGTEST := tests/host/mpgtest.c $(addprefix w32/mpgfile/,video.c audio.c demux.c) w32/lib/mpa.c
MPGTESTH := $(wildcard w32/mpgfile/*.h w32/lib/mpa*.h) w32/lib/yuvrgb.h tests/host/mpghost.h
$(eval $(call hosttest_bin,mpgtest,$(MPGTEST),-DMPG_HOST,$(MPGTESTH),-lm))
$(eval $(call hosttest_bin,mpgtest486,$(MPGTEST),-DMPG_HOST -U__MMX__,$(MPGTESTH),-lm))
$(foreach t,walktest pix16test pix24test,$(eval $(call hosttest32,$t)))

# its programs run at addresses below 4 GiB, as the kernel's do
$(B)/host/vbanktest: tests/host/vbanktest.c kernel/vflatbank.h
	@mkdir -p $(B)/host
	$(HOSTCC) $(HOSTCFLAGS) -Wno-int-to-pointer-cast -no-pie -fno-pie -o $@ $<

# Pieces of the kernel's and KERNEL32's sources, cut out at their marks
$(B)/host/shortwrite.inc: tests/host/shortwrite.py kernel/kfs.c kernel/kfsint.h
	@mkdir -p $(B)/host
	python3 $< $@
$(eval $(call hosttest_bin,shortwrite,tests/host/shortwrite.c,-I$(B)/host,$(B)/host/shortwrite.inc))

$(B)/host/writeyield.inc: tests/host/writeyield.py w32/kernel32/file.c w32/kernel32/k32.h
	@mkdir -p $(B)/host
	python3 $< --emit $@
writeyield = $(call hosttest_bin,writeyield-$1,tests/host/writeyield.c,$2 -I$(B)/host,$(B)/host/writeyield.inc)
$(eval $(call writeyield,0,-DK32_WRITE_PASS=0))
$(eval $(call writeyield,1,-DK32_WRITE_PASS=1))
# Exercise the actual WriteFile default without defining K32_WRITE_PASS.
$(eval $(call writeyield,default,-DEXPECT_FINAL=1))

# The CRC commands of W98AGENT and of W98SYNC, cut out of their sources
$(B)/host/linkcrc.inc: tests/host/linkcrc.py apps/w98agent/agent.c tools/w98sync/w98sync.c
	@mkdir -p $(B)/host
	python3 $< $@
linkcrc = $(call hosttest_bin,linkcrc-$1,tests/host/linkcrc.c,-D$2 -Wno-unused-function -I$(B)/host,$(B)/host/linkcrc.inc)
$(eval $(call linkcrc,agent,AGENT))
$(eval $(call linkcrc,sync,SYNC))

HOST_CHECKS := check-kernel check-analyzer check-gdi32 check-ddraw check-drivers check-registry check-sound check-input check-mpeg check-bench check-ci check-settings check-survey check-nls check-link check-setup
.PHONY: $(HOST_CHECKS)
hosttest: $(HOST_CHECKS)

# Analyse the freestanding 32-bit sources with host GCC. The analyser
# runs during compilation, so -fsyntax-only would skip it.
check-analyzer: kernel/heap.c kernel/bcache.c kernel/fat.c
	set -e; for src in $^; do \
		$(HOSTCC) -m32 -march=i486 -std=gnu11 -ffreestanding -fno-strict-aliasing \
			-Wall -Wextra -Werror -fanalyzer -c $$src -o /dev/null; \
	done

# Each of these runs its test programs in turn.
run_each = set -e; for t in $^; do $$t; done
KERNEL_CHECKS := vflattest vbanktest settingtest heaptest cachetest borrowtest msdtest pcctest shortwrite writeyield-0 writeyield-1 writeyield-default
check-kernel: $(addprefix $(B)/host/,$(KERNEL_CHECKS))
check-gdi32: $(addprefix $(B)/host/,banktest walktest pix16test pix24test chiptest)
check-ddraw: $(addprefix $(B)/host/,recttest dxttest frtest)
check-registry: $(B)/host/cregtest
check-sound: $(addprefix $(B)/host/,mixtest syntest dlbuildtest sysextest smftest variationtest pitchtest harmonytest)
check-input: $(B)/host/joytest
check-nls: $(B)/host/cptest
check-setup: $(B)/host/rollbacktest
check-kernel check-gdi32 check-ddraw check-registry check-sound check-input check-nls check-setup:
	$(run_each)

check-mpeg: $(B)/host/mpgtest $(B)/host/mpgtest486
	set -e; for t in $^; do $$t tests/video; done

check-drivers: $(B)/host/cfgtest $(B)/TESTVXD.VXD $(B)/host/drvinst
	$(B)/host/cfgtest $(B)/host/scratch tests/drivers/TESTDRV.INF $(B)/TESTVXD.VXD
	bash tests/drivers/packtest.sh $(B)/host/drvinst $(B)/host/packtest
	bash tests/drivers/rttest.sh $(B)/host/drvinst $(B)/host/rttest

# The serial test link: the CRC commands, then w98link.py and, where C# is there, w98link.exe against an agent in memory
check-link: $(B)/host/linkcrc-agent $(B)/host/linkcrc-sync
	$(run_each)
	$(call unittest,test_w98link test_w98link_cs)

# Python: the checkers of the measurements and of the VxD stack lab
# (tools/bench), the CI summary, what test-qemu.sh selects, the settings' translations and drvsurvey.py's
# inventory of the kernel's VxD services (no driver pack)
unittest = PYTHONPATH=tests/host python3 -m unittest $1
check-bench:
	$(call unittest,test_series test_stack test_waits $(basename $(notdir $(wildcard tests/host/test_vxd_*.py))))
check-ci:
	$(call unittest,test_ci_summary test_selection)
check-settings:
	$(call unittest,test_settings)
check-survey:
	$(call unittest,test_drvsurvey test_kerninit)
