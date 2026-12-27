# Video for Windows (docs/directx/video.md, stage DX-9): MSVFW32.DLL (the
# compression manager, DrawDib, our Cinepak / Video 1 / RLE decompressors)
# and AVIFIL32.DLL (reading AVI files), private to each process at
# 070000000h and 070200000h. The decompressors are built for speed.
# AVITEST.EXE checks them on the AVI files in tests/video.
VFWSRC := w32/msvfw32/icm.c w32/msvfw32/drawdib.c w32/msvfw32/vidmem.c w32/msvfw32/codec.c w32/msvfw32/mciwnd.c w32/lib/mini.c
VFWDEC := w32/msvfw32/cvid.c w32/msvfw32/msvc.c w32/msvfw32/rle.c w32/msvfw32/iv32.c
# A 486 takes longer for the movzbl that gcc makes for it than for the xor and
# movb of a Pentium.
$(eval $(call pe_objects,VFWDEC,$(VFWDEC),$(GUIFLAGS)$(if $(filter 486,$(CPU)), -mtune=pentium)))
$(eval $(call system_dll,MSVFW32.DLL,0x70000000,$(VFWSRC),winmm user32 gdi32,$(VFWDEC_OBJS)))

AVISRC := $(wildcard w32/avifil32/*.c) w32/lib/com.c w32/lib/mini.c
$(eval $(call system_dll,AVIFIL32.DLL,0x70200000,$(AVISRC),msvfw32 advapi32 uuid))

# MSACM32.DLL: the audio compression manager with built-in PCM, IMA ADPCM,
# Microsoft ADPCM, G.711 and MPEG Layer III drivers, and the wave mapper WINMM loads for formats
# the card cannot take, private at 070400000h.
ACMSRC := $(wildcard w32/msacm32/*.c) w32/lib/mini.c
$(eval $(call pe_objects,ACMDEC,w32/lib/mpa.c,$(GUIFLAGS)))
$(eval $(call system_dll,MSACM32.DLL,0x70400000,$(ACMSRC),winmm user32,$(ACMDEC_OBJS)))

# MCIAVI32.DLL: the MCI "avivideo" driver WINMM loads for AVI files,
# private at 070600000h.
MCIAVISRC := $(wildcard w32/mciavi32/*.c) w32/winmm/mcistr.c w32/lib/mini.c
$(eval $(call system_dll,MCIAVI32.DLL,0x70600000,$(MCIAVISRC),avifil32 msvfw32 msacm32 winmm user32 gdi32))

# QUARTZ.DLL: the DirectShow filter graph manager over the MCI devices,
# private at 070800000h.
QUARTZSRC := $(wildcard w32/quartz/*.c) w32/lib/com.c w32/lib/comreg.c w32/lib/mini.c
$(eval $(call system_dll,QUARTZ.DLL,0x70800000,$(QUARTZSRC),winmm advapi32 user32 gdi32,w32/quartz/quartz.def $(B)/obj/ver-QUARTZ.o))

# AMSTREAM.DLL: DirectShow multimedia streams into DirectDraw surfaces
# and sound buffers,
# private at 070C00000h.
AMSSRC := $(wildcard w32/amstream/*.c) w32/lib/com.c w32/lib/comreg.c w32/lib/mini.c
$(eval $(call system_dll,AMSTREAM.DLL,0x70C00000,$(AMSSRC),avifil32 msacm32 msvfw32 ddraw winmm advapi32 user32 gdi32,w32/amstream/amstream.def $(B)/obj/ver-AMSTREAM.o))

# MPGFILE.DLL: the AVIFile file handler for MPEG-1 (system streams, video
# and Layer II and III audio elementary streams), private at 070A00000h. AVIFIL32
# finds it through HKCR\AVIFile\Extensions; the decoders are built for speed.
MPGSRC := w32/mpgfile/handler.c w32/mpgfile/demux.c w32/lib/com.c w32/lib/comreg.c w32/lib/mini.c
$(eval $(call pe_objects,MPGDEC,w32/mpgfile/video.c w32/mpgfile/audio.c w32/lib/mpa.c,$(GUIFLAGS)))
$(eval $(call system_dll,MPGFILE.DLL,0x70A00000,$(MPGSRC),advapi32,$(MPGDEC_OBJS) w32/mpgfile/mpgfile.def))

# SHDOCVW.DLL: the WebBrowser control (Shell.Explorer) as a stub: an empty
# page that programs can embed and navigate (Winamp's Minibrowser); there
# is no web browser. Private at 070E00000h; SHDOCVW.INF registers it.
$(eval $(call system_dll,SHDOCVW.DLL,0x70E00000,w32/shdocvw/shdocvw.c w32/lib/com.c w32/lib/mini.c,oleaut32 user32 gdi32,w32/shdocvw/shdocvw.def))
