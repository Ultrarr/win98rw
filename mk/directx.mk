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
$(eval $(call system_dll,DSETUP.DLL,0x6E000000,w32/dsetup/dsetup.c w32/lib/mini.c,,$(B)/obj/ver-DSETUP.o))
$(eval $(call system_dll,DPLAYX.DLL,0x6E100000,w32/dplay/dplayx.c w32/lib/com.c w32/lib/mini.c,uuid,w32/dplay/dplayx.def $(B)/obj/ver-DPLAYX.o))
$(eval $(call system_dll,DPLAY.DLL,0x6E200000,w32/dplay/dplay.c,,w32/dplay/dplay.def $(B)/obj/ver-DPLAY.o))
$(eval $(call system_dll,DPNET.DLL,0x6E300000,w32/dplay/dpnet.c w32/lib/com.c w32/lib/mini.c,uuid,$(B)/obj/ver-DPNET.o))

# DSOUND.DLL: DirectSound with the software mixer (w32/dsound), a private
# DLL at 6B000000h on WINMM's card. The COM side is built for size, the
# mixer (mix.c and its kernels) for speed; the MMX kernels are built with
# MMX in every CPU build and used when the CPU has it.
DSSRC := $(addprefix w32/dsound/,ds.c buf.c hw.c dsfmt.c ds3d.c capture.c fx.c) w32/lib/com.c w32/lib/mini.c

$(eval $(call pe_objects,DSMIX,w32/dsound/mix.c w32/dsound/mixk.c w32/dsound/mixmmx.c,$(GUIFLAGS)))
$(B)/obj/DSMIX/w32/dsound/mix.o: private PE_EXTRA := -fno-math-errno
$(B)/obj/DSMIX/w32/dsound/mixmmx.o: private PE_EXTRA := -mmmx
$(eval $(call system_dll,DSOUND.DLL,0x6B000000,$(DSSRC),winmm,$(DSMIX_OBJS) w32/dsound/dsound.def $(B)/obj/ver-DSOUND.o,-fno-math-errno))
$(B)/obj/DSOUND/w32/lib/com.o: private PE_EXTRA := -DCOM_NO_OUT=E_INVALIDARG

# DSDMO.DLL: DirectSound 8's standard effects as DMOs (w32/dsdmo,
# docs/directx/dsound.md "Effects"), a private DLL at 6B400000h. The COM
# side is built for size, the sound processing (fx.c) for speed.

$(eval $(call pe_objects,DSFX,w32/dsdmo/fx.c,$(GUIFLAGS) -fno-math-errno))
$(eval $(call system_dll,DSDMO.DLL,0x6B400000,w32/dsdmo/dmo.c w32/lib/com.c w32/lib/mini.c,,$(DSFX_OBJS) w32/dsdmo/dsdmo.def $(B)/obj/ver-DSDMO.o,-fno-math-errno))

# DirectInput (docs/directx/dinput.md, stage DX-4): DINPUT.DLL (3 to 7) and
# DINPUT8.DLL, private to each process at 06D000000h and 06D200000h, both
# from w32/dinput (DI8BUILD makes the second); on the kernel's input queue
# (vendor API 410h-413h, kernel/input.c). DITEST.EXE checks them.
DISRC := $(wildcard w32/dinput/*.c) w32/lib/com.c w32/lib/comreg.c w32/lib/mini.c w32/lib/vendor.c
# what a game calls several times a frame
$(foreach d,DINPUT DINPUT8,$(B)/obj/$d/w32/dinput/data.o $(B)/obj/$d/w32/dinput/kbm.o): private PE_EXTRA := -O2
$(eval $(call system_dll,DINPUT.DLL,0x6D000000,$(DISRC),advapi32 user32,w32/dinput/dinput.def))
$(eval $(call system_dll,DINPUT8.DLL,0x6D200000,$(DISRC),advapi32 user32,w32/dinput/dinput8.def,-DDI8BUILD))

# DirectMusic (w32/dm, docs/directx/dmusic.md), private DLLs from
# 71000000h up: DMUSIC (ports, buffers, DLS collections), DMSYNTH (the
# software synthesizer; its engine syneng.c built for speed), DMIME (the
# performance, segments, tracks), DMLOADER. Each links dmcom.c.
DMCOMMON := w32/dm/dmcom.c w32/lib/com.c w32/lib/mini.c
$(eval $(call system_dll,DMUSIC.DLL,0x71000000,w32/dm/dmusic.c w32/dm/port.c w32/dm/dls.c $(DMCOMMON),winmm advapi32 ole32,,-fdata-sections))

$(eval $(call pe_objects,SYNENG,w32/dm/syneng.c w32/dm/synk.c w32/dm/synmmx.c,$(GUIFLAGS)))
$(B)/obj/SYNENG/w32/dm/synmmx.o: private PE_EXTRA := -mmmx
$(eval $(call system_dll,DMSYNTH.DLL,0x71200000,w32/dm/synth.c w32/dm/syngm.c w32/dm/syndl.c w32/dm/syntab.c $(DMCOMMON),ole32,$(SYNENG_OBJS),-fdata-sections))
$(eval $(call system_dll,DMIME.DLL,0x71400000,$(addprefix w32/dm/,perf.c perfif.c apath.c seg.c track.c trackld.c style.c pattern.c player.c pitch.c chordmap.c compose.c harmony.c band.c wave.c smf.c graph.c stream.c) $(DMCOMMON),ole32,,-fdata-sections))
$(eval $(call system_dll,DMLOADER.DLL,0x71600000,w32/dm/loader.c w32/dm/stream.c $(DMCOMMON),advapi32 ole32,,-fdata-sections))

DMDLLS := $(B)/DMUSIC.DLL $(B)/DMSYNTH.DLL $(B)/DMIME.DLL $(B)/DMLOADER.DLL

# DirectDraw (docs/directx/plan.md, stage DX-2): DDRAW.DLL, private to each
# process (base 06A000000h, outside the shared arena), on GDI32's display
# driver interface (w32/lib/w98disp.h); DXTEST.EXE checks it. Built for
# size except the blitters (blt.c asks for -O2): less memory for what is
# rarely called
DDSRC := $(wildcard w32/ddraw/*.c) w32/lib/framerate.c w32/lib/framereport.c w32/lib/advreg.c w32/lib/mini.c w32/lib/vendor.c
# -fno-strict-aliasing: descriptors are written as one structure and changed as
# the other, and pixels are read as bytes, words and doublewords.
$(eval $(call system_dll,DDRAW.DLL,0x6A000000,$(DDSRC),user32 gdi32 uuid,$(B)/obj/ver-DDRAW.o,-fno-strict-aliasing))

# Direct3D Immediate Mode (docs/directx/d3d.md, stage DX-6): D3DIM.DLL,
# loaded by DDRAW.DLL when a program asks for Direct3D; private to each
# process at 06C000000h. The core is built for size, the software
# rasterizer (w32/d3dim/rast) for speed. D3DTEST.EXE checks it.
# -fno-strict-aliasing as for DDRAW: vertices and states are floats here and
# doublewords there. It costs no speed.
D3DSRC := $(wildcard w32/d3dim/*.c) w32/lib/mini.c
D3DRAST := $(wildcard w32/d3dim/rast/*.c)
$(eval $(call pe_objects,RAST,$(D3DRAST),$(GUIFLAGS) -fno-math-errno))
$(eval $(call system_dll,D3DIM.DLL,0x6C000000,$(D3DSRC),user32 uuid,$(RAST_OBJS) $(B)/obj/ver-D3DIM.o,-fno-math-errno -fno-strict-aliasing))

# Direct3D 8 (docs/directx/d3d8.md, stage DX-8): D3D8.DLL, private to each
# process at 06F000000h, on the core shared with D3D9 (w32/d3dc): DirectDraw 7
# surfaces and D3DIM's IDirect3DDevice7 underneath, vertex shaders
# interpreted. D3D8TEST.EXE checks it.
D3DCSRC := $(wildcard w32/d3dc/*.c)

D3D8SRC := $(wildcard w32/d3d8/*.c) $(D3DCSRC) w32/lib/mini.c
$(eval $(call system_dll,D3D8.DLL,0x6F000000,$(D3D8SRC),ddraw user32 uuid,,-DD3D_VER=8 -fno-math-errno))

# Direct3D 9 (the same document): D3D9.DLL at 06F800000h on the same core;
# D3D9TEST.EXE checks it.
D3D9SRC := $(wildcard w32/d3d9/*.c) $(D3DCSRC) w32/lib/mini.c
$(eval $(call system_dll,D3D9.DLL,0x6F800000,$(D3D9SRC),ddraw user32 uuid,,-DD3D_VER=9 -fno-math-errno))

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

# OPENGL32.DLL (docs/cleanroom/opengl.md): OpenGL through the display
# driver's own OpenGL driver, a private DLL at 73400000h
$(eval $(call system_dll,OPENGL32.DLL,0x73400000,$(addprefix w32/opengl32/,glstubs.c icd.c format.c wgl.c font.c outline.c) w32/lib/advreg.c w32/lib/mini.c,user32 gdi32,w32/opengl32/opengl32.def))

# W98GL.DLL (docs/cleanroom/opengl-software.md): OpenGL without a card's
# driver, loaded by OPENGL32.DLL when a program uses such a pixel format.
# Triangles are set up by Direct3D's rasterizer; the pixels are its own.
W98GLFAST := $(addprefix w32/w98gl/,span.c raster.c vertex.c clip.c light.c buffer.c)
$(eval $(call pe_objects,W98GLFAST,$(W98GLFAST) $(addprefix w32/d3dim/rast/,tri.c num.c),$(GUIFLAGS) -fno-math-errno -fno-strict-aliasing))
$(eval $(call system_dll,W98GL.DLL,0x73800000,$(filter-out $(W98GLFAST),$(wildcard w32/w98gl/*.c)) w32/lib/mini.c,user32 gdi32,$(W98GLFAST_OBJS),-fno-math-errno -fno-strict-aliasing))

# GLU32.DLL (docs/cleanroom/opengl.md "GLU32"): SGI's GLU from
# scripts/glu.sh (THIRD_PARTY.md), the exports of Windows 98's, a private
# DLL at 73600000h
GLUSRC := build/glu-src
GLUFLAGS := -Os $(ARCH) -w -fno-asynchronous-unwind-tables -ffunction-sections -fdata-sections -fno-jump-tables -DLIBRARYBUILD -DNDEBUG \
	-D_USE_MATH_DEFINES -D__USE_MINGW_ANSI_STDIO=0 -fno-math-errno -Iw32/glu32 -I$(GLUSRC)/include -I$(GLUSRC)/src/include \
	$(addprefix -I$(GLUSRC)/src/,libnurbs/internals libnurbs/interface libnurbs/nurbtess libutil)
# without jump tables, which would keep the mipmaps of OpenGL 1.2 in the DLL
GLUXX := -D_GLIBCXX_INCLUDE_NEXT_C_HEADERS -fno-exceptions -fno-rtti -fno-threadsafe-statics
GLUOBJ := $(patsubst %,$(B)/obj/glu/%.o,\
	libutil/error libutil/glue libutil/mipmap libutil/project libutil/quad libtess/dict \
	libtess/geom libtess/memalloc libtess/mesh libtess/normal libtess/priorityq libtess/render \
	libtess/sweep libtess/tess libtess/tessmono \
	$(addprefix libnurbs/interface/,bezierEval bezierPatch bezierPatchMesh glcurveval glinterface glrenderer glsurfeval incurveeval \
	insurfeval) \
	$(addprefix libnurbs/internals/,arc arcsorter arctess backend basiccrveval basicsurfeval bin bufpool cachingeval ccw coveandtiler \
	curve curvelist curvesub dataTransform displaylist flist flistsorter hull intersect knotvector \
	mapdesc mapdescv maplist mesher monoTriangulationBackend monotonizer mycode nurbsinterfac nurbstess \
	patch patchlist quilt reader renderhints slicer sorter splitarcs subdivider tobezier trimline \
	trimregion trimvertpool uarray varray) \
	$(addprefix libnurbs/nurbtess/,directedLine gridWrap monoChain monoPolyPart monoTriangulation partitionX partitionY polyDBG polyUtil \
	primitiveStream quicksort rectBlock sampleComp sampleCompBot sampleCompRight sampleCompTop \
	sampleMonoPoly sampledLine searchTree))
$(GLUSRC)/.version: scripts/glu.env scripts/glu.sh
	bash scripts/glu.sh
	@touch $@
$(GLUOBJ): $(GLUSRC)/.version w32/glu32/port.h mk/directx.mk mk/toolchain.mk
$(B)/obj/glu/libnurbs/%.o:
	@mkdir -p $(@D)
	$(MINGWXX) $(GLUFLAGS) $(GLUXX) -std=gnu++14 -include port.h -c -o $@ $(GLUSRC)/src/libnurbs/$*.cc
$(B)/obj/glu/%.o:
	@mkdir -p $(@D)
	$(MINGW) $(GLUFLAGS) -std=gnu11 -include port.h -c -o $@ $(GLUSRC)/src/$*.c
$(B)/obj/glu/glu32.o: w32/glu32/glu32.cpp mk/directx.mk mk/toolchain.mk
	@mkdir -p $(@D)
	$(MINGWXX) -Os $(ARCH) -Wall -Wextra -Werror -fno-exceptions -fno-rtti -fno-asynchronous-unwind-tables -c -o $@ $<
$(B)/GLU32.DLL: $(GLUOBJ) $(B)/obj/glu/glu32.o w32/glu32/glu32.def
	$(MINGW) -shared -nostdlib -s -Wl,--gc-sections -Wl,--kill-at -Wl,--enable-stdcall-fixup -Wl,--disable-dynamicbase -Wl,--no-insert-timestamp \
		-Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,-e,_DllMain@12 -Wl,--image-base,0x73600000 -o $@ $^ -lmsvcrt -lopengl32 -lkernel32 -lgcc
