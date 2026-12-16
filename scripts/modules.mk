# Short local iterations. Keep all compiler flags and prerequisites in Makefile.
WINDOWS_SUITES := kernel32 gdi32 user32 ddraw d3d w16 sound registry shell
SUITES := kernel dpmi $(WINDOWS_SUITES)
BUILDS := $(SUITES) input wdm usb serial
.PHONY: help $(addprefix build-,$(BUILDS)) $(addprefix test-,$(SUITES))

help:
	@echo 'Build a component and its probes without images:'
	@echo '  make build-NAME   NAME = $(BUILDS)'
	@echo 'Run host checks without a guest:'
	@echo '  make check-NAME   NAME = $(patsubst check-%,%,$(HOST_CHECKS))'
	@echo 'Boot one test suite in QEMU on a temporary disk:'
	@echo '  make test-NAME    NAME = $(SUITES)'
	@echo 'CPU=$(CPU)  B=$(B)  See docs/BUILD.md for examples and full runs.'

build-kernel: $(addprefix $(B)/,W98RW.COM W98RW.SYS V86TEST.COM XMSTEST.COM EMSTEST.COM PICTEST.COM)
build-dpmi: $(addprefix $(B)/,W98RW.SYS DPMITEST.COM)
build-kernel32: $(addprefix $(B)/,KERNEL32.DLL W32RUN.COM W32TEST.EXE CONTEST.EXE DBGTEST.EXE)
build-gdi32: $(addprefix $(B)/,GDI32.DLL GUITEST.EXE ACCTEST.EXE PENPROBE.EXE) $(filter $(B)/drivers/DISPLAY/%,$(DEVICE_DLLS))
build-user32: $(addprefix $(B)/,USER32.DLL GUITEST.EXE)
build-ddraw: $(addprefix $(B)/,DDRAW.DLL DXTEST.EXE HALTEST.EXE)
build-d3d: $(addprefix $(B)/,D3DIM.DLL D3D8.DLL D3D9.DLL D3DTEST.EXE D3D8TEST.EXE D3D9TEST.EXE)
build-w16: $(addprefix $(B)/,W16HOST.DLL W16TEST.EXE W16TEST.DRV)
build-sound: $(addprefix $(B)/,WINMM.DLL DSOUND.DLL DSDMO.DLL SNDTEST.EXE DSTEST.EXE RECTEST.EXE) $(filter $(B)/drivers/SOUND/%,$(DEVICE_DLLS))
build-registry: $(addprefix $(B)/,ADVAPI32.DLL REGEDIT.EXE REGTEST.EXE)
build-shell: $(addprefix $(B)/,SHELL.EXE SHELL32.DLL CONTROL.EXE APPTEST.EXE)
build-input: $(addprefix $(B)/,DINPUT.DLL DINPUT8.DLL DITEST.EXE)
build-wdm: $(WDM) $(addprefix $(B)/,TESTWDM.SYS WDMTEST.EXE TESTMP.PCI GARTTEST.EXE)
build-usb: $(addprefix $(B)/,W98RW.SYS USBTEST.EXE)
build-serial: $(addprefix $(B)/,W98RW.SYS SERTEST.EXE SERDOS.COM)

# DOS probes only need the kernel, a FreeDOS disk and the test VxD.
test-kernel: build-kernel
test-dpmi: build-dpmi
test-kernel test-dpmi: $(addprefix $(B)/,W98RW.COM TESTVXD.VXD DONE.COM MBR.BIN) $(FD)/FAT16.BIN

# Use the current DLLs, drivers and registry even after a cross-module change.
$(addprefix test-,$(WINDOWS_SUITES)): image-files
$(addprefix test-,$(SUITES)): test-%:
	B=$(B) CPU=$(CPU) bash scripts/mkimages.sh --test $*
