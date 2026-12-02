# DirectX 1 to 9 in win98rw

These documents describe what DirectX is on Windows 95/98, what a game
expects from it, how the original runtime talks to drivers, and how
win98rw will provide it.

| Document | Contents |
|---|---|
| [components.md](components.md) | Every DirectX component from 1.0 to 9.0c: versions, COM interfaces, entry points, files, registry keys, what games of the 486 to Pentium III era use |
| [driver-model.md](driver-model.md) | HAL and HEL, the Windows 9x driver interfaces (DirectDraw and Direct3D DDI by version, the display driver and mini-VDD, the DirectSound driver interface, VJoyD), what each needs from our kernel |
| [hardware.md](hardware.md) | The video and sound chips of the test laptops: what they can accelerate, which DirectX level they reach, which public sources document them, how to test them in emulators |
| [ddraw.md](ddraw.md) | Our DDRAW.DLL (stage DX-2): layers, the DDHAL-shaped driver interface, display modes, memory, blitters, our choices, tests |
| [hal.md](hal.md) | Our own chip drivers (stages DX-5, DX-7): the accelerator in GDI32 shared with DDRAW's chip driver, Cirrus Logic, speed, what is next |
| [d3d.md](d3d.md) | Our D3DIM.DLL (stage DX-6, in Russian): Direct3D 3 to 7 over a DrawPrimitives2 driver interface, geometry, the software rasterizer, our choices, what is missing, tests |
| [d3d8.md](d3d8.md) | Our D3D8.DLL and D3D9.DLL (stage DX-8): the core shared by Direct3D 8 and 9 over Direct3D 7, the vertex shader interpreter, caps, our choices, what is missing, tests |
| [dsound.md](dsound.md) | Our DSOUND.DLL (stage DX-3): the software mixer, its integer and MMX kernels, CPU load per voice count and rate, tests |
| [d3drm.md](d3drm.md) | Our D3DRM.DLL and D3DXOF.DLL (Direct3D Retained Mode, stage DX-9): what comes from Wine, what is ours, drawing on D3DIM, our choices, what is missing, tests |
| [dinput.md](dinput.md) | Our DINPUT.DLL and DINPUT8.DLL (stage DX-4): the kernel's input queue and PS/2 mouse driver, devices, data formats, buffered data, cooperative levels, action maps, our choices, tests |
| [dxlog.md](dxlog.md) | The DirectX call logger (DX-1): stand-in DDRAW, DSOUND, DINPUT, DINPUT8 that log a game's calls, how to use it on Windows 98, how it is made |
| [winetest.md](winetest.md) | Wine's conformance tests for ddraw, dsound, d3d8, d3d9 (DX-1): building them, the runner and the records, running them on Windows 98, what they find |
| [files.md](files.md) | DirectX identity (DX-1): the reference image's files, versions, registry keys and COM classes, and what win98rw reports |
| [video.md](video.md) | Video (stage DX-9): how games play video, MSVFW32 (compression manager, DrawDib, our Cinepak, Video 1 and RLE decompressors), AVIFIL32, tests, what is next |
| [plan.md](plan.md) | The implementation plan in stages, with priorities, prerequisites, what comes from Wine, where native Windows 98 drivers fit, and how each stage is tested |

## Summary

- Games of our era use, in order of frequency: **DirectDraw** (almost all
  Windows games from 1996 to 2000, 2D and as the base of Direct3D 3 to 7),
  **DirectSound**, **DirectInput**, then **Direct3D** immediate mode 5 to 7
  and, at the end of the period, **Direct3D 8**. DirectPlay is called at
  start-up by many games even when nobody plays over a network.
  DirectMusic, DirectShow and Direct3D retained mode are rare.
- On Windows 98 the runtime is split into a COM front end (`ddraw.dll`,
  `dsound.dll`, `dinput.dll`, ...), a software fallback (the **HEL**,
  hardware emulation layer, and the software rasterizers) and the vendor's
  **HAL**, reached through a documented driver interface (the DDI). The
  DDI is published in the Windows 95/98 DDK and later DDKs. It is the
  contract between the runtime and hardware vendors, so it is the natural
  internal contract for win98rw too.
- Our design: one COM front end per API, written for speed on the 486,
  driving a single internal DDI that has three kinds of providers: our
  software renderers and mixers, our own drivers for the chips of the
  test laptops, and (later, a decision for Egor) a host for the vendors'
  Windows 98 drivers.
- Wine gives us the API semantics and, above all, its conformance tests.
  Its back end (wined3d over OpenGL/Vulkan, dsound over mmdevapi) does not
  fit a machine without OpenGL, so the back end is ours.

## Clean-room sources for DirectX

[CLEANROOM.md](../CLEANROOM.md) applies in full. For DirectX this means:

**Allowed:**

- The DirectX SDK documentation (3.0 to 9.0c), its public headers, and
  its sample *descriptions*. SDK samples may be run locally to observe
  behaviour; their code is not copied into the tree (SDK licence).
- The Windows 95, 98 and 2000 DDK documentation on display drivers,
  DirectDraw, Direct3D, the mini-VDD, DirectSound drivers and VJoyD
  mini-drivers, and the DDK headers (`ddrawi.h`, `d3dhal.h`, `dsdriver.h`,
  `vjoyd.h`, ...) as interface definitions.
- MSDN and Knowledge Base articles, Microsoft's public DirectX blogs and
  conference papers.
- Open implementations under licences compatible with GPL-2.0-or-later:
  Wine (LGPL-2.1+), ReactOS (GPL/LGPL), the mingw-w64 headers, Mesa and
  X.Org drivers (MIT), d3d8to9 (check the licence of the version used),
  DXVK (zlib) as reading material.
- Chip documentation published by the vendors, and register-level
  knowledge from the X.Org, Mesa, Linux and BSD drivers.
- Observed behaviour: running the reference Windows 98 image with DirectX
  8.1 locally, running test programs and Wine's tests against it, logging
  what a game passes to and gets back from the runtime through a wrapper
  DLL that we write ourselves.

**Not allowed:** disassembling, decompiling or hex-dumping `ddraw.dll`,
`ddraw16.dll`, `d3dim*.dll`, `d3d8.dll`, `d3d9.dll`, `dsound.dll`,
`dsound.vxd`, `dinput*.dll`, `vjoyd.vxd`, the software rasterizers, or any
other Microsoft binary.

**Our choice:** the same rule is applied to the vendors' drivers (ATI,
NVIDIA, Intel, NeoMagic, Yamaha, ESS and so on). They may be run and
observed, but not disassembled. Where we need to know what a vendor driver
does, a describer writes it down from documentation and observation, as
for VxDs.

Statements in these documents that come from memory of the documentation
and still need to be checked against the source are marked **(verify)**.
