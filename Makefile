# win98rw top-level build. Run inside the toolchain container (see Dockerfile)
# or on any Linux with the packages from scripts/deps.sh and the compilers
# from scripts/toolchain.sh.

.DEFAULT_GOAL := all
# No implicit rules: everything is built by a rule of mk/.
MAKEFLAGS += --no-builtin-rules
include mk/toolchain.mk
include mk/rules.mk

all: images $(B)/W32PROBE.EXE $(B)/FM.EXE $(B)/CONTROL.EXE $(B)/DOSPRMPT.EXE $(B)/DOSPRMPT.DLL

include mk/kernel.mk
include mk/wdm.mk
include mk/drivers.mk
include mk/win32.mk
include mk/win16.mk
include mk/directx.mk
include mk/media.mk
include mk/apps.mk
include mk/tests.mk
include mk/host.mk
include mk/images.mk
include scripts/modules.mk

# The first build has no .d files yet. Read only this CPU's dependencies.
-include $(wildcard $(DEPFILES))

clean:
	rm -rf $(B)/obj $(B)/kernel $(B)/kernel.elf $(B)/kernel.map
	rm -f $(B)/*.COM $(B)/*.SYS $(B)/*.VXD $(B)/testvxd.* $(B)/iostest.* $(B)/*.img $(B)/cd.iso $(B)/setup.iso $(B)/MBR.BIN
	rm -rf $(B)/logs $(B)/host

distclean:
	rm -rf build

.PHONY: all images image-files system system-only setup cpus test hosttest winetest dxlog fpscount bench clean distclean
