# One shared PE per device family. No process entry point, just the
# versioned probe in w32/drivers. Keep small images compact on a 486.
DEVICE_DLLS :=
define device_module
DEVICE_DLLS += $(B)/drivers/$1.DLL
DEPFILES += $(B)/obj/drivers/$1.d
$(B)/drivers/$1.DLL: w32/drivers/$2.c mk/drivers.mk mk/toolchain.mk
	@mkdir -p $$(@D) $(B)/obj/drivers/$(dir $1)
	$(MINGW) $(GUIFLAGS) -MMD -MP -MF $(B)/obj/drivers/$1.d -MT $$@ -Os -Wl,--image-base,$4 -Wl,-e,0 -Wl,--section-alignment,512 \
		-DDRIVER_SOURCE='"$3"' $5 -o $$@ $$< -lkernel32 -lgcc
endef

$(eval $(call device_module,DISPLAY/RWCIRRUS,video,../gdi32/cirrus.c,0xBE000000,-DPCI_PROBE=cirrus_probe -DVLB_PROBE=cirrus_vlb_probe -DVLB_IDENTIFY=cirrus_vlb_identify))
$(eval $(call device_module,DISPLAY/RWCHIPS,video,../gdi32/ct.c,0xBE010000,-DPCI_PROBE=ct_probe -DVLB_PROBE=ct_vlb_probe -DVLB_IDENTIFY=ct_vlb_identify))
$(eval $(call device_module,DISPLAY/RWNEO,video,../gdi32/neomagic.c,0xBE020000,-DPCI_PROBE=neomagic_probe))
$(eval $(call device_module,DISPLAY/RWMACH64,video,../gdi32/mach64.c,0xBE030000,-DPCI_PROBE=mach64_probe))
$(eval $(call device_module,DISPLAY/RWRADEON,video,../gdi32/radeon.c,0xBE040000,-DPCI_PROBE=radeon_probe))
$(eval $(call device_module,SOUND/RWSB,audio,../winmm/sb.c,0xBE050000,-DWAVE_DRIVER=sb_drv -D_WINMM_))
$(eval $(call device_module,SOUND/RWWSS,audio,../winmm/wss.c,0xBE060000,-DWAVE_DRIVER=wss_drv -D_WINMM_))
$(eval $(call device_module,SOUND/RWAC97,audio,../winmm/ac97.c,0xBE070000,-DWAVE_DRIVER=ac97_drv -D_WINMM_))
$(eval $(call device_module,SOUND/RWSPK,audio,../winmm/spk.c,0xBE080000,-DWAVE_DRIVER=spk_drv -DMIDI_DRIVER=3 -D_WINMM_))
$(eval $(call device_module,SOUND/RWOPL,audio,../winmm/fm.c,0xBE090000,-DMIDI_DRIVER=1 -D_WINMM_))
$(eval $(call device_module,SOUND/RWMPU,audio,mpu.c,0xBE0A0000,-DMIDI_DRIVER=2 -D_WINMM_))

image-files: $(DEVICE_DLLS)

# The test disks always have all drivers. Only system.img is configurable.
MODULES ?= standard
