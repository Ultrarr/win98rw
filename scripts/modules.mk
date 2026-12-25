# Short local iterations. Keep all compiler flags and prerequisites in mk/.
MODULES_WITH_TESTS := kernel32 gdi32 user32 ddraw d3d input w16 sound registry shell serial
WINDOWS_SUITES := $(MODULES_WITH_TESTS) sound-native sound-ac97 ddraw-hal user32-edit dosloop exit start apis dlls vxd
SUITES := kernel dpmi $(WINDOWS_SUITES)
BUILDS := kernel dpmi $(MODULES_WITH_TESTS) wdm usb
.PHONY: help test-wininit test-fm test-setup $(addprefix build-,$(BUILDS)) $(addprefix test-,$(SUITES))

help:
	@echo 'Build a component and its probes without images:'
	@echo '  make build-NAME   NAME = $(BUILDS)'
	@echo 'Run host checks without a guest:'
	@echo '  make check-NAME   NAME = $(patsubst check-%,%,$(HOST_CHECKS))'
	@echo 'Boot one test suite in QEMU on a temporary disk:'
	@echo '  make test-NAME    NAME = $(SUITES) fm wininit setup'
	@echo 'Pack the setup medium for a CD or a USB stick (docs/SETUP.md):'
	@echo '  make setup        -> $(B)/setup.iso'
	@echo 'Pack the system disk for a manual run without the test disks:'
	@echo '  make system-only  -> $(B)/system.img'
	@echo 'CPU=$(CPU)  B=$(B)  See docs/BUILD.md for examples and full runs.'

build-kernel: $(addprefix $(B)/,W98RW.COM W98RW.SYS V86TEST.COM XMSTEST.COM EMSTEST.COM PICTEST.COM)
build-dpmi: $(addprefix $(B)/,W98RW.SYS DPMITEST.COM)
build-kernel32: $(addprefix $(B)/,KERNEL32.DLL W32RUN.COM W32TEST.EXE CONTEST.EXE DBGTEST.EXE)
build-gdi32: $(addprefix $(B)/,GDI32.DLL GUITEST.EXE ACCTEST.EXE PENPROBE.EXE CLRPROBE.EXE HATCHPRB.EXE PATHPRB.EXE FONTPRB.EXE ROTPRB.EXE W98TTF.DLL) $(filter $(B)/drivers/DISPLAY/%,$(DEVICE_DLLS))
build-user32: $(addprefix $(B)/,USER32.DLL GUITEST.EXE)
build-ddraw: $(addprefix $(B)/,DDRAW.DLL DXTEST.EXE HALTEST.EXE)
build-d3d: $(addprefix $(B)/,D3DIM.DLL D3D8.DLL D3D9.DLL D3DRM.DLL D3DXOF.DLL D3DTEST.EXE D3D8TEST.EXE D3D9TEST.EXE RMTEST.EXE)
build-w16: $(addprefix $(B)/,W16HOST.DLL W16TEST.EXE W16TEST.DRV)
build-sound: $(addprefix $(B)/,WINMM.DLL DSOUND.DLL DSDMO.DLL SNDTEST.EXE DSTEST.EXE RECTEST.EXE MIDITEST.EXE) $(filter $(B)/drivers/SOUND/%,$(DEVICE_DLLS))
build-registry: $(addprefix $(B)/,ADVAPI32.DLL REGEDIT.EXE REGTEST.EXE)
build-shell: $(addprefix $(B)/,SHELL.EXE SHELL32.DLL CONTROL.EXE APPTEST.EXE)
build-input: $(addprefix $(B)/,DINPUT.DLL DINPUT8.DLL DITEST.EXE)
build-wdm: $(WDM) $(addprefix $(B)/,TESTWDM.SYS WDMTEST.EXE TESTMP.PCI GARTTEST.EXE)
build-usb: $(addprefix $(B)/,W98RW.SYS USBTEST.EXE)
build-serial: $(addprefix $(B)/,W98RW.SYS SERTEST.EXE SERDOS.COM)

# A suite lists paths relative to B. Use the same list for building and
# staging so leftovers from a full build cannot change the guest.
BOOT_FILES := W98RW.COM W98RW.SYS TESTVXD.VXD DONE.COM
WIN_FILES := W32RUN.COM KERNEL32.DLL ADVAPI32.DLL USER32.DLL GDI32.DLL $(notdir $(FONTS))
GUI_FILES := GUITEST.EXE COMCTL32.DLL OLE32.DLL MPR.DLL TAPI32.DLL LZ32.DLL CTL3D32.DLL DOSPRMPT.EXE DPMITEST.COM
HAL_FILES := DDRAW.DLL HALTEST.EXE W16HOST.DLL W16THAL.DLL W16DISP.DRV
SOUND_FILES := WINMM.DLL DSOUND.DLL DSDMO.DLL OLE32.DLL SNDTEST.EXE DSTEST.EXE
INSTALL_FILES := MSVCRT.DLL DRVINST.EXE

FILES_kernel := V86TEST.COM XMSTEST.COM EMSTEST.COM PICTEST.COM
FILES_vxd := VMTEST.COM VXDTEST.COM SVCTEST.VXD SVCTEST.COM DEVTEST.VXD DEVTEST.COM DPMITEST.COM
FILES_dpmi := DPMITEST.COM
FILES_kernel32 := W32TEST.EXE CONTEST.EXE DBGTEST.EXE W32TDLL.DLL W32TDL2.DLL W32TSHR.DLL W32TMIX.DLL WINMM.DLL
FILES_gdi32 := $(GUI_FILES) PENPROBE.EXE CLRPROBE.EXE HATCHPRB.EXE PATHPRB.EXE FONTPRB.EXE ROTPRB.EXE W98TTF.DLL
FILES_user32 := $(GUI_FILES)
FILES_user32-edit := GUITEST.EXE
FILES_apis := APIPROBE.EXE APIPROBD.COM SUBST.COM DOSPRMPT.EXE W16HOST.DLL W98TTF.DLL ttf/LSANS.TTF VERSION.DLL MSVCRT.DLL LZ32.DLL
FILES_dlls := DLLPROB.EXE DLLPRBS.EXE DLLPRBA.DLL DLLPRBB.DLL DDRAW.DLL DSOUND.DLL DINPUT.DLL D3DIM.DLL MSVCRT.DLL WINMM.DLL \
              COMCTL32.DLL COMDLG32.DLL SHELL32.DLL OLE32.DLL OLEAUT32.DLL VERSION.DLL WSOCK32.DLL LZ32.DLL MSVFW32.DLL \
              AVIFIL32.DLL MSACM32.DLL MPR.DLL SETUPAPI.DLL
FILES_exit := EXITPROB.EXE STKPROBE.EXE
FILES_start := STRTPROB.EXE STRTPRBW.EXE STRTPRBD.COM DOSPRMPT.EXE W16RUN.EXE W16HOST.DLL VERSION.DLL WINMM.DLL COMCTL32.DLL OLE32.DLL MPR.DLL \
               LZ32.DLL CTL3D32.DLL
FILES_dosloop := DOSCYCLE.EXE DOSHANG.COM COMCTL32.DLL OLE32.DLL MPR.DLL LZ32.DLL CTL3D32.DLL DOSPRMPT.EXE
FILES_ddraw := $(HAL_FILES) DXTEST.EXE
FILES_ddraw-hal := $(HAL_FILES) W16BANK.DRV W16RECT.DRV W16HIGH.DRV VXDTEST.COM
FILES_d3d := $(HAL_FILES) W16H555.DRV D3DIM.DLL D3D8.DLL D3D9.DLL D3DRM.DLL D3DXOF.DLL D3DTEST.EXE D3D8TEST.EXE D3D9TEST.EXE RMTEST.EXE
FILES_input := DINPUT.DLL DINPUT8.DLL WINMM.DLL DITEST.EXE
# W16DLG's ApiTest opens W16MID by name through OpenDriver.
FILES_w16 := $(INSTALL_FILES) W16HOST.DLL W16TEST.EXE W16TEST.DRV W16DLG.DLL W16FAIL.DLL W16MID.DRV W16APP.EXE LFNPROBE.EXE TIMEPRBW.EXE W16RUN.EXE \
             COMCTL32.DLL WINMM.DLL VERSION.DLL LZ32.DLL DDRAW.DLL W16THAL.DLL drivers/SOUND/RWSB.DLL
FILES_sound := $(SOUND_FILES) RECTEST.EXE drivers/SOUND/RWSB.DLL drivers/SOUND/RWOPL.DLL drivers/SOUND/RWMPU.DLL
FILES_sound-native := $(SOUND_FILES) W16HOST.DLL W16SND.DRV W16MID.DRV MIDITEST.EXE VXDTEST.COM
FILES_sound-ac97 := $(SOUND_FILES) RECTEST.EXE drivers/SOUND/RWAC97.DLL drivers/SOUND/RWOPL.DLL \
                    DMTEST.EXE $(notdir $(DMDLLS))
FILES_registry := $(INSTALL_FILES) REGEDIT.EXE REGTEST.EXE COMDLG32.DLL
FILES_shell := $(INSTALL_FILES) SHELL.EXE SHELL.INI CONTROL.EXE APPTEST.EXE FM.EXE REGEDIT.EXE DOSPRMPT.EXE DOSPRMPT.DLL \
               GRPCONV.EXE W32PROP.DLL BIGIMG.EXE GUITEST.EXE XMSTEST.COM W16HOST.DLL W16APP.EXE W16RUN.EXE \
               COMCTL32.DLL COMDLG32.DLL SHELL32.DLL OLE32.DLL OLEAUT32.DLL VERSION.DLL WSOCK32.DLL WINSPOOL.DRV \
               CFGMGR32.DLL SETUPAPI.DLL SHLWAPI.DLL WINMM.DLL drivers/SOUND/RWSB.DLL VXDTEST.COM SBUPDATE.VXD
FILES_serial := SERTEST.EXE SERDOS.COM W98AGENT.EXE W98SYNC.EXE

$(addprefix test-,$(WINDOWS_SUITES)): $(B)/host/drvinst $(B)/SYSTEM.DAT $(B)/USER.DAT
guest_files = $(BOOT_FILES) $(if $(filter $1,$(WINDOWS_SUITES)),$(WIN_FILES)) $(FILES_$1)
$(foreach s,$(SUITES),$(eval test-$(s): $(addprefix $(B)/,$(call guest_files,$(s)))))
$(addprefix test-,$(SUITES)): test-%: $(B)/MBR.BIN $(FD)/FAT16.BIN
	B=$(B) CPU=$(CPU) bash scripts/mkimages.sh --test $* $(call guest_files,$*)

# Files replaced and deleted before the system starts (docs/cleanroom/wininit.md)
test-wininit: $(addprefix $(B)/,WININIT.EXE MBR.BIN W98RW.COM W98RW.SYS DONE.COM) $(FD)/FAT16.BIN
	B=$(B) CPU=$(CPU) TEST_GROUPS=wininit bash scripts/test-qemu.sh

# FM's and SHFileOperation's copy and move between two disks (docs/testing/shell.md)
test-fm: $(addprefix $(B)/,FMTEST.EXE SHFTEST.EXE MBR.BIN DONE.COM SYSTEM.DAT USER.DAT W98RW.COM W98RW.SYS $(WIN_FILES)) $(FD)/FAT16.BIN
	B=$(B) CPU=$(CPU) TEST_GROUPS=fm bash scripts/test-qemu.sh

# The setup medium installs on small disks (docs/SETUP.md)
test-setup: setup
	B=$(B) CPU=$(CPU) TEST_GROUPS=setup bash scripts/test-qemu.sh
