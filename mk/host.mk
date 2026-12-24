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

# its programs run at addresses below 4 GiB, as the kernel's do
$(B)/host/vbanktest: tests/host/vbanktest.c kernel/vflatbank.h
	@mkdir -p $(B)/host
	$(HOSTCC) $(HOSTCFLAGS) -Wno-int-to-pointer-cast -no-pie -fno-pie -o $@ $<

$(B)/host/cachetest: tests/host/cachetest.c kernel/bcache.c kernel/kfs.h kernel/kernel.h kernel/types.h
	@mkdir -p $(B)/host
	$(HOSTCC) $(HOSTCFLAGS) $(HOSTSAN) -o $@ $<

$(B)/host/borrowtest: tests/host/cachetest.c kernel/bcache.c kernel/kfs.h kernel/kernel.h kernel/types.h
	@mkdir -p $(B)/host
	$(HOSTCC) $(HOSTCFLAGS) $(HOSTSAN) -DBORROW -o $@ $<

$(B)/host/msdtest: tests/host/msdtest.c kernel/usbmsd.c kernel/usb.h kernel/kfs.h
	@mkdir -p $(B)/host
	$(HOSTCC) $(HOSTCFLAGS) $(HOSTSAN) -o $@ $<

$(B)/host/shortwrite.inc: tests/host/shortwrite.py kernel/kfs.c kernel/kfsint.h
	@mkdir -p $(B)/host
	python3 $< $@

$(B)/host/shortwrite: tests/host/shortwrite.c $(B)/host/shortwrite.inc tests/host/cachetest.c kernel/fat.c kernel/bcache.c kernel/kfs.h kernel/kernel.h kernel/types.h
	$(HOSTCC) $(HOSTCFLAGS) $(HOSTSAN) -I$(B)/host -o $@ $<

$(B)/host/writeyield.inc: tests/host/writeyield.py w32/kernel32/file.c w32/kernel32/k32.h
	@mkdir -p $(B)/host
	python3 $< --emit $@

WRITEYIELD := $(addprefix $(B)/host/writeyield-,0 1 default)
$(B)/host/writeyield-0: WRITEYIELD_FLAGS := -DK32_WRITE_PASS=0
$(B)/host/writeyield-1: WRITEYIELD_FLAGS := -DK32_WRITE_PASS=1
# Exercise the actual WriteFile default without defining K32_WRITE_PASS.
$(B)/host/writeyield-default: WRITEYIELD_FLAGS := -DEXPECT_FINAL=1
$(WRITEYIELD): tests/host/writeyield.c $(B)/host/writeyield.inc common/vendor/files.h mk/host.mk
	$(HOSTCC) $(HOSTCFLAGS) $(HOSTSAN) $(WRITEYIELD_FLAGS) -I$(B)/host -o $@ $<

$(B)/host/banktest: tests/host/banktest.c w32/gdi32/bank.h
	@mkdir -p $(B)/host
	$(HOSTCC) $(HOSTCFLAGS) $(HOSTSAN) -o $@ $<

# 32-bit like GDI32, for its assembly, and like it without a frame pointer,
# which the ELF compiler keeps by default: the loops need all seven
# registers. No C library.
$(B)/host/walktest: tests/host/walktest.c w32/gdi32/walk.h w32/gdi32/pix24.h w32/gdi32/bankwin.h common/vendor/bankwin.h
	@mkdir -p $(B)/host
	$(CC) -m32 -march=i486 -O2 -fomit-frame-pointer -std=gnu11 -Wall -Wextra -Werror -ffreestanding -fno-stack-protector -fno-pie -fno-asynchronous-unwind-tables -static -nostdlib -Wl,--build-id=none -o $@ $<

$(B)/host/pix24test: tests/host/pix24test.c w32/gdi32/pix24.h
	@mkdir -p $(B)/host
	$(CC) -m32 -march=i486 -O2 -fomit-frame-pointer -std=gnu11 -Wall -Wextra -Werror -ffreestanding -fno-stack-protector -fno-pie -fno-asynchronous-unwind-tables -static -nostdlib -Wl,--build-id=none -o $@ $<

$(B)/host/pix16test: tests/host/pix16test.c w32/gdi32/pix16.h
	@mkdir -p $(B)/host
	$(CC) -m32 -march=i486 -O2 -fomit-frame-pointer -std=gnu11 -Wall -Wextra -Werror -ffreestanding -fno-stack-protector -fno-pie -fno-asynchronous-unwind-tables -static -nostdlib -Wl,--build-id=none -o $@ $<

$(B)/host/settingtest: tests/host/settingtest.c kernel/settings.h common/isasound.c common/isasound.h
	@mkdir -p $(B)/host
	$(HOSTCC) $(HOSTCFLAGS) $(HOSTSAN) -o $@ $(filter %.c,$^)

$(B)/host/cptest: tests/host/cptest.c $(B)/cptab.h
	@mkdir -p $(B)/host
	$(HOSTCC) $(HOSTCFLAGS) $(HOSTSAN) -Wno-unused-variable -I$(B) -o $@ $<

$(B)/host/joytest: tests/host/joytest.c common/joy.c common/joymap.c common/joy.h
	@mkdir -p $(B)/host
	$(HOSTCC) $(HOSTCFLAGS) $(HOSTSAN) -o $@ $(filter %.c,$^)

# mkreg writes a matching pair, even when just one hive is missing.
$(B)/SYSTEM.DAT $(B)/USER.DAT &: tests/registry/base.reg $(B)/host/mkreg
	$(B)/host/mkreg -s $(B)/SYSTEM.DAT -u $(B)/USER.DAT $<

# the DirectSound mixer's integer and MMX kernels against the plain mixer
$(B)/host/mixtest: tests/host/mixtest.c w32/dsound/mixk.c w32/dsound/mixmmx.c w32/dsound/mixk.h
	@mkdir -p $(B)/host
	$(HOSTCC) $(HOSTCFLAGS) $(HOSTSAN) -o $@ $(filter %.c,$^)

# the chip files no emulator in CI has, against models of their blitters
$(B)/host/chiptest: tests/host/chiptest.c tests/host/chip/gdi.h w32/gdi32/mach64.c w32/gdi32/ct.c w32/gdi32/neomagic.c w32/gdi32/radeon.c w32/gdi32/cirrus.c
	@mkdir -p $(B)/host
	$(HOSTCC) $(HOSTCFLAGS) $(HOSTSAN) -include tests/host/chip/gdi.h -o $@ tests/host/chiptest.c w32/gdi32/mach64.c w32/gdi32/ct.c w32/gdi32/neomagic.c w32/gdi32/radeon.c w32/gdi32/cirrus.c

# DirectDraw's rectangular video memory heaps against Windows 98 SE's placement
$(B)/host/recttest: tests/host/recttest.c w32/ddraw/rectheap.c w32/ddraw/rectheap.h
	@mkdir -p $(B)/host
	$(HOSTCC) $(HOSTCFLAGS) -DRECT_HOST $(HOSTSAN) -o $@ $<

# MPGFILE's MPEG-1 decoders against FFmpeg's decoding of the test files
$(B)/host/mpgtest: tests/host/mpgtest.c w32/mpgfile/video.c w32/mpgfile/audio.c w32/mpgfile/demux.c w32/mpgfile/mpg.h tests/host/mpghost.h
	@mkdir -p $(B)/host
	$(HOSTCC) $(HOSTCFLAGS) -DMPG_HOST $(HOSTSAN) -o $@ $(filter %.c,$^)

HOST_CHECKS := check-kernel check-gdi32 check-ddraw check-drivers check-registry check-sound check-input check-mpeg check-bench check-ci check-settings check-survey check-nls
.PHONY: $(HOST_CHECKS)
hosttest: $(HOST_CHECKS)

check-kernel: $(B)/host/vflattest $(B)/host/vbanktest $(B)/host/settingtest $(B)/host/cachetest $(B)/host/borrowtest $(B)/host/msdtest $(B)/host/shortwrite $(WRITEYIELD)
	$(B)/host/vflattest
	$(B)/host/vbanktest
	$(B)/host/settingtest
	$(B)/host/cachetest
	$(B)/host/borrowtest
	$(B)/host/msdtest
	$(B)/host/shortwrite
	$(B)/host/writeyield-0
	$(B)/host/writeyield-1
	$(B)/host/writeyield-default

check-gdi32: $(B)/host/banktest $(B)/host/chiptest $(B)/host/walktest $(B)/host/pix16test $(B)/host/pix24test
	$(B)/host/banktest
	$(B)/host/walktest
	$(B)/host/pix16test
	$(B)/host/pix24test
	$(B)/host/chiptest

check-ddraw: $(B)/host/recttest
	$(B)/host/recttest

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

check-nls: $(B)/host/cptest
	$<

check-mpeg: $(B)/host/mpgtest
	$< tests/video

check-bench:
	python3 -m unittest discover -s tests/host -p 'test_series.py'
	python3 -m unittest discover -s tests/host -p 'test_stack.py'
	python3 -m unittest discover -s tests/host -p 'test_vxd_peer.py'
	python3 -m unittest discover -s tests/host -p 'test_vxd_queue.py'
	python3 -m unittest discover -s tests/host -p 'test_vxd_burst.py'
	python3 -m unittest discover -s tests/host -p 'test_vxd_life.py'
	python3 -m unittest discover -s tests/host -p 'test_vxd_cross.py'
	python3 -m unittest discover -s tests/host -p 'test_vxd_controlled.py'
	python3 -m unittest discover -s tests/host -p 'test_vxd_dual.py'
	python3 -m unittest discover -s tests/host -p 'test_vxd_suspend.py'
	python3 -m unittest discover -s tests/host -p 'test_vxd_owner.py'
	python3 -m unittest discover -s tests/host -p 'test_vxd_race.py'
	python3 -m unittest discover -s tests/host -p 'test_vxd_tail.py'
	python3 -m unittest discover -s tests/host -p 'test_waits.py'

check-ci:
	python3 -m unittest discover -s tests/host -p 'test_ci_summary.py'

check-settings:
	python3 -m unittest discover -s tests/host -p 'test_settings.py'

# drvsurvey.py's inventory of the kernel's VxD services (no driver pack)
check-survey:
	python3 -m unittest discover -s tests/host -p 'test_drvsurvey.py'
