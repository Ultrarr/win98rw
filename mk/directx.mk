# Version resources of the DirectX DLLs: w32/lib/dxver.rc with the file
# name and description of each (they report DirectX 9.0c, 4.09.00.0904;
# DirectShow counts its own versions: 6.05.01.0904)
DXDESC_DDRAW := win98rw DirectDraw
DXDESC_DSOUND := win98rw DirectSound
DXDESC_DSDMO := win98rw DirectSound effects
DXDESC_D3DIM := win98rw Direct3D Immediate Mode
DXDESC_DSETUP := win98rw DirectX Setup
DXDESC_DPLAYX := win98rw DirectPlay
DXDESC_DPLAY := win98rw DirectPlay (DirectX 1 and 2)
DXDESC_DPNET := win98rw DirectPlay 8
DXDESC_D3DRM := win98rw Direct3D Retained Mode
DXDESC_D3DXOF := win98rw DirectX File
DXDESC_QUARTZ := win98rw DirectShow
DXDESC_AMSTREAM := win98rw multimedia streaming
DXSHOW := QUARTZ AMSTREAM
$(B)/obj/ver-%.o: w32/lib/dxver.rc
	@mkdir -p $(B)/obj
	printf '#define DX_FILE "%s.DLL"\n#define DX_DESC "%s"\n$(if $(filter $*,$(DXSHOW)),#define DX_SHOW\n)#include "%s"\n' $* "$(DXDESC_$*)" $(CURDIR)/w32/lib/dxver.rc > $(B)/obj/ver-$*.rc
	$(WINDRES) -o $@ $(B)/obj/ver-$*.rc

# DSETUP.DLL (DirectSetup: nothing to install) and DirectPlay without a
# network: DPLAYX.DLL, DPLAY.DLL (forwards to DPLAYX), DPNET.DLL. Private
# DLLs at 6E000000h, 6E100000h, 6E200000h, 6E300000h.

$(eval $(call pe_objects,DSETUP,w32/dsetup/dsetup.c w32/lib/mini.c,$(GUIFLAGS) -Os))
$(B)/DSETUP.DLL: $(DSETUP_OBJS) $(B)/obj/ver-DSETUP.o
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0x6E000000 -Wl,-e,_DllMain@12 -o $@ $(DSETUP_OBJS) $(B)/obj/ver-DSETUP.o -lkernel32 -lgcc

$(eval $(call pe_objects,DPLAYX,w32/dplay/dplayx.c w32/lib/mini.c,$(GUIFLAGS) -Os))
$(B)/DPLAYX.DLL: $(DPLAYX_OBJS) w32/dplay/dplayx.def $(B)/obj/ver-DPLAYX.o
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0x6E100000 -Wl,-e,_DllMain@12 -Wl,--enable-stdcall-fixup -o $@ $(DPLAYX_OBJS) $(B)/obj/ver-DPLAYX.o w32/dplay/dplayx.def -lkernel32 -luuid -lgcc

$(eval $(call pe_objects,DPLAY,w32/dplay/dplay.c,$(GUIFLAGS) -Os))
$(B)/DPLAY.DLL: $(DPLAY_OBJS) w32/dplay/dplay.def $(B)/obj/ver-DPLAY.o
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0x6E200000 -Wl,-e,_DllMain@12 -o $@ $(DPLAY_OBJS) $(B)/obj/ver-DPLAY.o w32/dplay/dplay.def -lkernel32 -lgcc

$(eval $(call pe_objects,DPNET,w32/dplay/dpnet.c w32/lib/mini.c,$(GUIFLAGS) -Os))
$(B)/DPNET.DLL: $(DPNET_OBJS) $(B)/obj/ver-DPNET.o
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0x6E300000 -Wl,-e,_DllMain@12 -o $@ $(DPNET_OBJS) $(B)/obj/ver-DPNET.o -lkernel32 -luuid -lgcc

# DSOUND.DLL: DirectSound with the software mixer (w32/dsound), a private
# DLL at 6B000000h on WINMM's card. The COM side is built for size, the
# mixer (mix.c and its kernels) for speed; the MMX kernels are built with
# MMX in every CPU build and used when the CPU has it.
DSSRC := w32/dsound/ds.c w32/dsound/capture.c w32/dsound/fx.c w32/lib/com.c w32/lib/mini.c

$(eval $(call pe_objects,DSMIX,w32/dsound/mix.c w32/dsound/mixk.c w32/dsound/mixmmx.c,$(GUIFLAGS)))
$(B)/obj/DSMIX/w32/dsound/mix.o: private PE_EXTRA := -fno-math-errno
$(B)/obj/DSMIX/w32/dsound/mixmmx.o: private PE_EXTRA := -mmmx
$(eval $(call pe_objects,DSOUND,$(DSSRC),$(GUIFLAGS) -Os $(GC) -fno-math-errno))
$(B)/obj/DSOUND/w32/lib/com.o: private PE_EXTRA := -DCOM_NO_OUT=E_INVALIDARG
$(B)/DSOUND.DLL: $(DSOUND_OBJS) $(DSMIX_OBJS) w32/dsound/dsound.def $(B)/obj/ver-DSOUND.o
	$(MINGW) $(GUIFLAGS) -Os -fno-math-errno -Wl,--image-base,0x6B000000 $(GC) -Wl,-e,_DllMain@12 -Wl,--enable-stdcall-fixup -o $@ $(DSOUND_OBJS) $(DSMIX_OBJS) $(B)/obj/ver-DSOUND.o w32/dsound/dsound.def -lwinmm -lkernel32 -lgcc

# DSDMO.DLL: DirectSound 8's standard effects as DMOs (w32/dsdmo,
# docs/directx/dsound.md "Effects"), a private DLL at 6B400000h. The COM
# side is built for size, the sound processing (fx.c) for speed.

$(eval $(call pe_objects,DSFX,w32/dsdmo/fx.c,$(GUIFLAGS) -fno-math-errno))
$(eval $(call pe_objects,DSDMO,w32/dsdmo/dmo.c w32/lib/com.c w32/lib/mini.c,$(GUIFLAGS) -Os $(GC) -fno-math-errno))
$(B)/DSDMO.DLL: $(DSDMO_OBJS) $(DSFX_OBJS) w32/dsdmo/dsdmo.def $(B)/obj/ver-DSDMO.o
	$(MINGW) $(GUIFLAGS) -Os -fno-math-errno -Wl,--image-base,0x6B400000 $(GC) -Wl,-e,_DllMain@12 -Wl,--enable-stdcall-fixup -o $@ $(DSDMO_OBJS) $(DSFX_OBJS) $(B)/obj/ver-DSDMO.o w32/dsdmo/dsdmo.def -lkernel32 -lgcc

# DirectInput (docs/directx/dinput.md, stage DX-4): DINPUT.DLL (3 to 7) and
# DINPUT8.DLL, private to each process at 06D000000h and 06D200000h, both
# from w32/dinput (DI8BUILD makes the second); on the kernel's input queue
# (vendor API 410h-413h, kernel/input.c). DITEST.EXE checks them.
DISRC := $(wildcard w32/dinput/*.c) w32/lib/mini.c w32/lib/vendor.c

$(eval $(call pe_objects,DINPUT,$(DISRC),$(GUIFLAGS) -Os))
$(B)/DINPUT.DLL: $(DINPUT_OBJS) w32/dinput/dinput.def
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0x6D000000 -Wl,-e,_DllMain@12 -Wl,--enable-stdcall-fixup -o $@ $(DINPUT_OBJS) w32/dinput/dinput.def -ladvapi32 -luser32 -lkernel32 -lgcc

$(eval $(call pe_objects,DINPUT8,$(DISRC),$(GUIFLAGS) -Os -DDI8BUILD))
$(B)/DINPUT8.DLL: $(DINPUT8_OBJS) w32/dinput/dinput8.def
	$(MINGW) $(GUIFLAGS) -Os -DDI8BUILD -Wl,--image-base,0x6D200000 -Wl,-e,_DllMain@12 -Wl,--enable-stdcall-fixup -o $@ $(DINPUT8_OBJS) w32/dinput/dinput8.def -ladvapi32 -luser32 -lkernel32 -lgcc

# DirectMusic (w32/dm, docs/directx/dmusic.md), private DLLs from
# 71000000h up: DMUSIC (ports, buffers, DLS collections), DMSYNTH (the
# software synthesizer; its engine syneng.c built for speed), DMIME (the
# performance, segments, tracks), DMLOADER. Each links dmcom.c.
DMFLAGS = $(GUIFLAGS) -Os -fdata-sections $(GC) -Wl,-e,_DllMain@12
DMCOMMON := w32/dm/dmcom.c w32/lib/com.c w32/lib/mini.c

$(eval $(call pe_objects,DMUSIC,w32/dm/dmusic.c w32/dm/port.c w32/dm/dls.c $(DMCOMMON),$(DMFLAGS)))
$(B)/DMUSIC.DLL: $(DMUSIC_OBJS)
	$(MINGW) $(DMFLAGS) -Wl,--image-base,0x71000000 -o $@ $(DMUSIC_OBJS) -lwinmm -ladvapi32 -lole32 -lkernel32 -lgcc

$(eval $(call pe_objects,SYNENG,w32/dm/syneng.c,$(GUIFLAGS)))
$(eval $(call pe_objects,DMSYNTH,w32/dm/synth.c w32/dm/syngm.c w32/dm/syndl.c w32/dm/syntab.c $(DMCOMMON),$(DMFLAGS)))
$(B)/DMSYNTH.DLL: $(DMSYNTH_OBJS) $(SYNENG_OBJS)
	$(MINGW) $(DMFLAGS) -Wl,--image-base,0x71200000 -o $@ $(DMSYNTH_OBJS) $(SYNENG_OBJS) -lole32 -lkernel32 -lgcc

$(eval $(call pe_objects,DMIME,w32/dm/perf.c w32/dm/seg.c w32/dm/track.c w32/dm/smf.c w32/dm/graph.c w32/dm/stream.c $(DMCOMMON),$(DMFLAGS)))
$(B)/DMIME.DLL: $(DMIME_OBJS)
	$(MINGW) $(DMFLAGS) -Wl,--image-base,0x71400000 -o $@ $(DMIME_OBJS) -lole32 -lkernel32 -lgcc

$(eval $(call pe_objects,DMLOADER,w32/dm/loader.c w32/dm/stream.c $(DMCOMMON),$(DMFLAGS)))
$(B)/DMLOADER.DLL: $(DMLOADER_OBJS)
	$(MINGW) $(DMFLAGS) -Wl,--image-base,0x71600000 -o $@ $(DMLOADER_OBJS) -ladvapi32 -lole32 -lkernel32 -lgcc

DMDLLS := $(B)/DMUSIC.DLL $(B)/DMSYNTH.DLL $(B)/DMIME.DLL $(B)/DMLOADER.DLL

# DirectDraw (docs/directx/plan.md, stage DX-2): DDRAW.DLL, private to each
# process (base 06A000000h, outside the shared arena), on GDI32's display
# driver interface (w32/lib/w98disp.h); DXTEST.EXE checks it. Built for
# size except the blitters (blt.c asks for -O2): less memory for what is
# rarely called
DDSRC := $(wildcard w32/ddraw/*.c) w32/lib/mini.c w32/lib/vendor.c

$(eval $(call pe_objects,DDRAW,$(DDSRC),$(GUIFLAGS) -Os))
$(B)/DDRAW.DLL: $(DDRAW_OBJS) $(B)/obj/ver-DDRAW.o
	$(MINGW) $(GUIFLAGS) -Os -Wl,--image-base,0x6A000000 -Wl,-e,_DllMain@12 -o $@ $(DDRAW_OBJS) $(B)/obj/ver-DDRAW.o -luser32 -lgdi32 -lkernel32 -luuid -lgcc

# Direct3D Immediate Mode (docs/directx/d3d.md, stage DX-6): D3DIM.DLL,
# loaded by DDRAW.DLL when a program asks for Direct3D; private to each
# process at 06C000000h. The core is built for size, the software
# rasterizer (w32/d3dim/rast) for speed. D3DTEST.EXE checks it.
D3DSRC := $(wildcard w32/d3dim/*.c) w32/lib/mini.c
D3DRAST := $(wildcard w32/d3dim/rast/*.c)
$(eval $(call pe_objects,RAST,$(D3DRAST),$(GUIFLAGS) -fno-math-errno))

$(eval $(call pe_objects,D3DIM,$(D3DSRC),$(GUIFLAGS) -Os -fno-math-errno))
$(B)/D3DIM.DLL: $(D3DIM_OBJS) $(RAST_OBJS) $(B)/obj/ver-D3DIM.o
	$(MINGW) $(GUIFLAGS) -Os -fno-math-errno -Wl,--image-base,0x6C000000 -Wl,-e,_DllMain@12 -o $@ $(D3DIM_OBJS) $(RAST_OBJS) $(B)/obj/ver-D3DIM.o \
		-luser32 -lkernel32 -luuid -lgcc

# Direct3D 8 (docs/directx/d3d8.md, stage DX-8): D3D8.DLL, private to each
# process at 06F000000h, on the core shared with D3D9 (w32/d3dc): DirectDraw 7
# surfaces and D3DIM's IDirect3DDevice7 underneath, vertex shaders
# interpreted. D3D8TEST.EXE checks it.
D3DCSRC := $(wildcard w32/d3dc/*.c)

D3D8SRC := $(wildcard w32/d3d8/*.c) $(D3DCSRC) w32/lib/mini.c

$(eval $(call pe_objects,D3D8,$(D3D8SRC),$(GUIFLAGS) -Os -fno-math-errno))
$(B)/D3D8.DLL: $(D3D8_OBJS)
	$(MINGW) $(GUIFLAGS) -Os -fno-math-errno -Wl,--image-base,0x6F000000 -Wl,-e,_DllMain@12 -o $@ $(D3D8_OBJS) \
		-lddraw -luser32 -lkernel32 -luuid -lgcc

# Direct3D 9 (the same document): D3D9.DLL at 06F800000h on the same core;
# D3D9TEST.EXE checks it.
D3D9SRC := $(wildcard w32/d3d9/*.c) $(D3DCSRC) w32/lib/mini.c

$(eval $(call pe_objects,D3D9,$(D3D9SRC),$(GUIFLAGS) -Os -fno-math-errno))
$(B)/D3D9.DLL: $(D3D9_OBJS)
	$(MINGW) $(GUIFLAGS) -Os -fno-math-errno -Wl,--image-base,0x6F800000 -Wl,-e,_DllMain@12 -o $@ $(D3D9_OBJS) \
		-lddraw -luser32 -lkernel32 -luuid -lgcc

# Direct3D Retained Mode (docs/directx/d3drm.md, stage DX-9): D3DRM.DLL at
# 072000000h and D3DXOF.DLL (the DirectX file format) at 072800000h, private
# to each process. Most of the code is Wine's (w32/d3drm, w32/d3dxof, LGPL,
# built with Wine's warnings allowed); frames, drawing on D3DIM (render.c)
# and the C library (rmlib.c) are ours. RMTEST.EXE checks them; the three
# live on the IDE test disk (C:\RM), not on the floppies. RMTRACE=1 keeps
# Wine's debug messages (use a B= of its own: the objects differ).
RMFLAGS := -Os $(ARCH) -std=gnu11 -DNDEBUG -D_CRTIMP= -D__USE_MINGW_ANSI_STDIO=0 -ffreestanding \
	-fno-tree-loop-distribute-patterns -fno-math-errno -fno-asynchronous-unwind-tables -Wall -Wextra -Werror \
	-Wno-unused-parameter -Wno-discarded-qualifiers -Wno-sign-compare -Wno-missing-field-initializers -Wno-maybe-uninitialized -Iw32/d3drm $(if $(RMTRACE),-DW98RW_RMTRACE)
RMLINK := -shared -nostdlib -s -Wl,--kill-at -Wl,--disable-dynamicbase -Wl,--no-insert-timestamp \
	-Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,-e,_DllMain@12 -Wl,--enable-stdcall-fixup
XOFSRC := $(wildcard w32/d3dxof/*.c) w32/d3drm/rmlib.c w32/lib/mini.c

$(eval $(call pe_objects,D3DXOF,$(XOFSRC),$(RMFLAGS)))
$(B)/D3DXOF.DLL: $(D3DXOF_OBJS) w32/d3dxof/d3dxof.def $(B)/obj/ver-D3DXOF.o
	$(MINGW) $(RMFLAGS) $(RMLINK) -Wl,--image-base,0x72800000 -o $@ $(D3DXOF_OBJS) $(B)/obj/ver-D3DXOF.o w32/d3dxof/d3dxof.def \
		-lkernel32 -ldxguid -luuid -lgcc

RMSRC := $(wildcard w32/d3drm/*.c) w32/lib/mini.c

$(eval $(call pe_objects,D3DRM,$(RMSRC),$(RMFLAGS)))
$(B)/D3DRM.DLL: $(D3DRM_OBJS) w32/d3drm/d3drm.def $(B)/obj/ver-D3DRM.o
	$(MINGW) $(RMFLAGS) $(RMLINK) -Wl,--image-base,0x72000000 -o $@ $(D3DRM_OBJS) $(B)/obj/ver-D3DRM.o w32/d3drm/d3drm.def \
		-ld3dxof -lddraw -lgdi32 -luser32 -lkernel32 -ldxguid -luuid -lgcc
