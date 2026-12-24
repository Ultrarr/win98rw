# Video for Windows (docs/directx/video.md, stage DX-9): MSVFW32.DLL (the
# compression manager, DrawDib, our Cinepak / Video 1 / RLE decompressors)
# and AVIFIL32.DLL (reading AVI files), private to each process at
# 070000000h and 070200000h. The decompressors are built for speed.
# AVITEST.EXE checks them on the AVI files in tests/video.
VFWSRC := w32/msvfw32/icm.c w32/msvfw32/drawdib.c w32/msvfw32/codec.c w32/msvfw32/mciwnd.c w32/lib/mini.c
VFWDEC := w32/msvfw32/cvid.c w32/msvfw32/msvc.c w32/msvfw32/rle.c w32/msvfw32/iv32.c
$(eval $(call pe_objects,VFWDEC,$(VFWDEC),$(GUIFLAGS)))

$(eval $(call pe_objects,MSVFW32,$(VFWSRC),$(GUIFLAGS) -Os $(GC)))
$(B)/MSVFW32.DLL: $(MSVFW32_OBJS) $(VFWDEC_OBJS)
	$(MINGW) $(GUIFLAGS) -Os $(GC) -Wl,--image-base,0x70000000 -Wl,-e,_DllMain@12 -o $@ $(MSVFW32_OBJS) $(VFWDEC_OBJS) \
		-lwinmm -luser32 -lgdi32 -lkernel32 -lgcc

AVISRC := $(wildcard w32/avifil32/*.c) w32/lib/com.c w32/lib/mini.c

$(eval $(call pe_objects,AVIFIL32,$(AVISRC),$(GUIFLAGS) -Os $(GC)))
$(B)/AVIFIL32.DLL: $(AVIFIL32_OBJS) $(B)/MSVFW32.DLL
	$(MINGW) $(GUIFLAGS) -Os $(GC) -Wl,--image-base,0x70200000 -Wl,-e,_DllMain@12 -o $@ $(AVIFIL32_OBJS) \
		-lmsvfw32 -ladvapi32 -lkernel32 -luuid -lgcc

# MSACM32.DLL: the audio compression manager with built-in PCM, IMA ADPCM
# and Microsoft ADPCM drivers, and the wave mapper WINMM loads for formats
# the card cannot take, private at 070400000h.
ACMSRC := $(wildcard w32/msacm32/*.c) w32/lib/mini.c

$(eval $(call pe_objects,MSACM32,$(ACMSRC),$(GUIFLAGS) -Os $(GC)))
$(B)/MSACM32.DLL: $(MSACM32_OBJS)
	$(MINGW) $(GUIFLAGS) -Os $(GC) -Wl,--image-base,0x70400000 -Wl,-e,_DllMain@12 -o $@ $(MSACM32_OBJS) \
		-lwinmm -luser32 -lkernel32 -lgcc

# MCIAVI32.DLL: the MCI "avivideo" driver WINMM loads for AVI files,
# private at 070600000h.
MCIAVISRC := $(wildcard w32/mciavi32/*.c) w32/winmm/mcistr.c w32/lib/mini.c

$(eval $(call pe_objects,MCIAVI32,$(MCIAVISRC),$(GUIFLAGS) -Os $(GC)))
$(B)/MCIAVI32.DLL: $(MCIAVI32_OBJS)
	$(MINGW) $(GUIFLAGS) -Os $(GC) -Wl,--image-base,0x70600000 -Wl,-e,_DllMain@12 -o $@ $(MCIAVI32_OBJS) \
		-lavifil32 -lmsvfw32 -lmsacm32 -lwinmm -luser32 -lgdi32 -lkernel32 -lgcc

# QUARTZ.DLL: the DirectShow filter graph manager over the MCI devices,
# private at 070800000h.
QUARTZSRC := $(wildcard w32/quartz/*.c) w32/lib/com.c w32/lib/comreg.c w32/lib/mini.c

$(eval $(call pe_objects,QUARTZ,$(QUARTZSRC),$(GUIFLAGS) -Os $(GC)))
$(B)/QUARTZ.DLL: $(QUARTZ_OBJS) w32/quartz/quartz.def $(B)/obj/ver-QUARTZ.o
	$(MINGW) $(GUIFLAGS) -Os $(GC) -Wl,--image-base,0x70800000 -Wl,-e,_DllMain@12 -Wl,--enable-stdcall-fixup -o $@ \
		$(QUARTZ_OBJS) $(B)/obj/ver-QUARTZ.o w32/quartz/quartz.def -lwinmm -ladvapi32 -luser32 -lgdi32 -lkernel32 -lgcc

# AMSTREAM.DLL: DirectShow multimedia streams into DirectDraw surfaces,
# private at 070C00000h.
AMSSRC := $(wildcard w32/amstream/*.c) w32/lib/com.c w32/lib/comreg.c w32/lib/mini.c

$(eval $(call pe_objects,AMSTREAM,$(AMSSRC),$(GUIFLAGS) -Os $(GC)))
$(B)/AMSTREAM.DLL: $(AMSTREAM_OBJS) w32/amstream/amstream.def $(B)/obj/ver-AMSTREAM.o
	$(MINGW) $(GUIFLAGS) -Os $(GC) -Wl,--image-base,0x70C00000 -Wl,-e,_DllMain@12 -Wl,--enable-stdcall-fixup -o $@ \
		$(AMSTREAM_OBJS) $(B)/obj/ver-AMSTREAM.o w32/amstream/amstream.def -lavifil32 -lmsvfw32 -lddraw -lwinmm -ladvapi32 -luser32 -lgdi32 -lkernel32 -lgcc

# MPGFILE.DLL: the AVIFile file handler for MPEG-1 (system streams, video
# and Layer II audio elementary streams), private at 070A00000h. AVIFIL32
# finds it through HKCR\AVIFile\Extensions; the decoders are built for speed.
MPGSRC := w32/mpgfile/handler.c w32/mpgfile/demux.c w32/lib/com.c w32/lib/comreg.c w32/lib/mini.c
$(eval $(call pe_objects,MPGDEC,w32/mpgfile/video.c w32/mpgfile/audio.c,$(GUIFLAGS)))

$(eval $(call pe_objects,MPGFILE,$(MPGSRC),$(GUIFLAGS) -Os $(GC)))
$(B)/MPGFILE.DLL: $(MPGFILE_OBJS) $(MPGDEC_OBJS) w32/mpgfile/mpgfile.def
	$(MINGW) $(GUIFLAGS) -Os $(GC) -Wl,--image-base,0x70A00000 -Wl,-e,_DllMain@12 -Wl,--enable-stdcall-fixup -o $@ \
		$(MPGFILE_OBJS) $(MPGDEC_OBJS) w32/mpgfile/mpgfile.def -ladvapi32 -lkernel32 -lgcc

# SHDOCVW.DLL: the WebBrowser control (Shell.Explorer) as a stub: an empty
# page that programs can embed and navigate (Winamp's Minibrowser); there
# is no web browser. Private at 070E00000h; SHDOCVW.INF registers it.

$(eval $(call pe_objects,SHDOCVW,w32/shdocvw/shdocvw.c w32/lib/mini.c,$(GUIFLAGS) -Os))
$(B)/SHDOCVW.DLL: $(SHDOCVW_OBJS) w32/shdocvw/shdocvw.def
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0x70E00000 -Wl,-e,_DllMain@12 -Wl,--enable-stdcall-fixup -o $@ \
		$(SHDOCVW_OBJS) w32/shdocvw/shdocvw.def -loleaut32 -luser32 -lgdi32 -lkernel32 -lgcc
