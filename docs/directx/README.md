# DirectX 1 to 9 in win98rw

What DirectX is on Windows 95/98, what a game expects from it, how the
original runtime talks to drivers, and how win98rw provides it. This is
the DirectX document index. See [DX-0 through DX-10](plan.md) for
capabilities and the [project work order](../PLAN.md#work-order) for
the current [game](../plan/games.md), [display](../plan/display.md) and
[sound](../plan/directx.md#f-sound) checks.

Background, written before the code:

| Document | Contents |
|---|---|
| [components.md](components.md) | every DirectX component from 1.0 to 9.0c: versions, COM interfaces, entry points, files, registry keys, what games of the 486 to Pentium III era use |
| [driver-model.md](driver-model.md) | HAL and HEL, the Windows 9x driver interfaces (DirectDraw and Direct3D by version, the display driver and mini-VDD, DirectSound drivers, VJoyD), our internal interface |
| [hardware.md](hardware.md) | the video and sound chips of the test laptops: what they can accelerate, which DirectX level they reach, public sources, emulators |
| [plan.md](plan.md) | the stages DX-0…DX-10: state, what is left, principles, native driver hosting, what comes from Wine |

How our parts work (layers, our choices, what is missing, tests):

| Document | Part |
|---|---|
| [files.md](files.md) | DirectX identity (DX-1): the reference image's files, versions, registry keys and COM classes, and what win98rw reports |
| [ddraw.md](ddraw.md) | `DDRAW.DLL` (DX-2): the driver interface, display modes, surfaces, blitters, overlays, speed against Windows 98 |
| [dsound.md](dsound.md) | `DSOUND.DLL` (DX-3): the software mixer and its integer and MMX kernels, capture, CPU load |
| [dinput.md](dinput.md) | `DINPUT.DLL` and `DINPUT8.DLL` (DX-4): the kernel's input queue, the PS/2 mouse, joysticks, data formats, action maps |
| [hal.md](hal.md) | existing 2D acceleration (DX-5) shared by GDI32 and DDRAW, the five chip families, the hardware cursor, video overlays, kernel services |
| [d3d.md](d3d.md) | `D3DIM.DLL` (DX-6): Direct3D 3 to 7 over a DrawPrimitives2 driver interface, geometry, the software rasterizer, speed against Windows 98 |
| [d3d8.md](d3d8.md) | `D3D8.DLL` and `D3D9.DLL` (DX-8): the core shared by both over Direct3D 7, the vertex shader interpreter, caps |
| [video.md](video.md) | video (DX-9): Video for Windows, the audio compression manager, MCI `avivideo`, DirectShow, MPEG-1 |
| [dmusic.md](dmusic.md) | DirectMusic (DX-9): ports, the software synthesizer, the loader, the performance, segments |
| [d3drm.md](d3drm.md) | `D3DRM.DLL` and `D3DXOF.DLL` (DX-9): Direct3D retained mode, what comes from Wine and what is ours |

Tools:

| Document | Tool |
|---|---|
| [dxlog.md](dxlog.md) | the call logger: stand-in DDRAW, DSOUND, DINPUT, DINPUT8 that log what a game asks of DirectX, on Windows 98 or win98rw |
| [framerate.md](framerate.md) | the frame counter of full-screen programs: what counts as a frame, the report, the cost |
| [ddraw-games.md](ddraw-games.md) | which DirectDraw features the tested games use (from call logs and their executables), and what that means for the next checks |
| [winetest.md](winetest.md) | Wine's conformance tests for ddraw, dsound, d3d8 and d3d9: building them, the runner and its records, Windows 98 runs, what they find |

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
  test laptops, and a host for the vendors' Windows 98 display drivers.
- Wine gives us the API semantics and, above all, its conformance tests.
  Its back end (wined3d over OpenGL/Vulkan, dsound over mmdevapi) does not
  fit a machine without OpenGL, so the back end is ours
  ([plan.md](plan.md#wine)).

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
