# DirectX driver model on Windows 9x

How the DirectX runtime of Windows 95/98 reaches the hardware, from the
DDK documentation. This is what a native Windows 98 driver expects to be
called with, and the shape we give our own internal driver interface.

Details that come from memory of the DDK and must be checked against the
DDK documentation before code is written are marked **(verify)**.

## 1. HAL and HEL

- **HAL** (hardware abstraction layer): the vendor's code. It reports
  capabilities (`DDCAPS`, `D3DDEVICEDESC`, `DSCAPS`) and implements the
  operations it accelerates through callback tables. It is thin: no
  emulation, no policy.
- **HEL** (hardware emulation layer): the runtime's own software
  implementation of everything the HAL does not do: system memory
  surfaces, blits the card cannot do (stretching, colour keys on some
  cards), the software Direct3D rasterizers (Ramp, RGB, MMX), the
  DirectSound software mixer, 3D sound.
- The runtime decides per operation: if both surfaces are in video memory
  and the HAL reports the capability, the HAL does it; otherwise the HEL.
  `GetCaps` returns both sets. `HKLM\Software\Microsoft\DirectDraw`,
  value `EmulationOnly` (DWORD 1) forces the HEL for testing.

For win98rw this split stays, but inside our own runtime: the HEL is our
code tuned for the 486 to Pentium III, the HAL is one of our drivers or a
hosted native driver.

## 2. The Windows 98 DirectDraw stack

```
 program
   |  COM
 DDRAW.DLL (32-bit)  ---- HEL (software blits, Mode X, emulated surfaces)
   |  thunks                         |
 DDRAW16.DLL (16-bit)                |  32-bit HAL callbacks
   |  Escape(DCICOMMAND, ...)        v
 display driver .DRV (16-bit, on DIBENG.DLL)   +  32-bit HAL DLL or 32-bit
   |                                               code in the .DRV
 VDD.VXD + mini-VDD (VxD)  <---- DDRAW.VXD / DXAPI (kernel mode DirectDraw)
   |
 hardware
```

### 2.1 The display driver (16-bit)

A Windows 95/98 display driver is a 16-bit Windows DLL (`.DRV`) built on
the **DIB engine** (`DIBENG.DLL`), which does all GDI drawing in software
on a "device independent bitmap" that is the frame buffer; the driver
overrides what the chip accelerates. GDI (16-bit `GDI.EXE`) calls it
through the documented display driver entry points (`Enable`, `Disable`,
`BitBlt`, `Output`, `StrBlt`/`ExtTextOut`, `SetPalette`, `Control`
(escapes), `SetCursor`, `MoveCursor`, ...). It is described in the
Windows 95 DDK "Display Drivers" part. **Our GDI32 does not use this
model:** it draws straight into the frame buffer from 32-bit code. Loading
a native display driver therefore needs a Win16 display driver host (see
[plan.md](plan.md), stage DX-10).

### 2.2 The DirectDraw handshake

DirectDraw finds the driver's HAL through escapes to the display driver
**(verify the numbers and order)**:

- `Escape(QUERYESCSUPPORT, DCICOMMAND)` - does the driver know DCI/DD?
- `Escape(DCICOMMAND, DDVERSIONINFO)` - the DD version the driver supports.
- `Escape(DCICOMMAND, DDNEWCALLBACKFNS)` - the runtime passes
  `DDHALDDRAWFNS`: pointers into the runtime that the driver calls,
  `lpSetInfo` (the driver hands over its `DDHALINFO`), `lpVidMemAlloc`,
  `lpVidMemFree` (the driver can allocate from the runtime's video memory
  heaps).
- `Escape(DCICOMMAND, DDCREATEDRIVEROBJECT)` - the driver fills a
  `DDHALINFO` and calls `lpSetInfo`.
- `Escape(DCICOMMAND, DDGET32BITDRIVERNAME)` - returns
  `DD32BITDRIVERDATA`: the name of a 32-bit DLL, an entry point name and a
  context value. The runtime loads that DLL and calls the entry point,
  which gives the 32-bit callbacks. Many drivers put their HAL there (the
  16-bit `.DRV` only sets modes); others put 32-bit code inside the `.DRV`.

`DDHALINFO` describes the device:

- `vmiData` (`VIDMEMINFO`): frame buffer address, display size, pitch,
  pixel format, and the list of **video memory heaps** (`VIDMEM`: linear
  or rectangular ranges, with the surface types each may hold). The
  runtime manages these heaps itself.
- `ddCaps` (`DDCORECAPS`): blit caps, colour key caps, FX caps, overlay
  caps, alignment rules, the number of visible overlays, ...
- `lpDDCallbacks` (`DDHAL_DDCALLBACKS`): `CreateSurface`,
  `CanCreateSurface`, `WaitForVerticalBlank`, `CreatePalette`,
  `GetScanLine`, `SetMode`, `DestroyDriver`, `SetColorKey`.
- `lpDDSurfaceCallbacks` (`DDHAL_DDSURFACECALLBACKS`): `DestroySurface`,
  `Flip`, `SetClipList`, `Lock`, `Unlock`, `Blt`, `SetColorKey`,
  `AddAttachedSurface`, `GetBltStatus`, `GetFlipStatus`, `UpdateOverlay`,
  `SetOverlayPosition`, `SetPalette`.
- `lpDDPaletteCallbacks`: `DestroyPalette`, `SetEntries`.
- `lpD3DGlobalDriverData`, `lpD3DHALCallbacks`, `lpDDExeBufCallbacks` for
  Direct3D (section 3).
- `GetDriverInfo`: a callback that, given a GUID, returns further
  callback tables and caps (the extension mechanism from DirectX 5 on).
- `dwFlags`, `lpdwFourCC` (FourCC formats such as YUY2, UYVY, DXT1),
  `dwNumModes` and `lpModeInfo` (`DDHALMODEINFO`: the modes the driver can
  set).

Each callback receives one structure (`DDHAL_BLTDATA`, `DDHAL_FLIPDATA`,
`DDHAL_LOCKDATA`, ...) and returns `DDHAL_DRIVER_HANDLED` or
`DDHAL_DRIVER_NOTHANDLED` with the result in `ddRVal`. Surfaces are
passed as `DDRAWI_DDRAWSURFACE_LCL` / `_GBL` structures from `ddrawi.h`,
whose layout is fixed by the DDK headers: a hosted native driver reads
them directly, so a native-driver host must lay them out exactly.

GUIDs for `GetDriverInfo` that matter to us **(verify the list)**:
`GUID_KernelCallbacks`, `GUID_KernelCaps` (kernel mode DirectDraw),
`GUID_VideoPortCallbacks`/`Caps` (video ports), `GUID_ColorControlCallbacks`,
`GUID_MiscellaneousCallbacks` (`GetAvailDriverMemory`),
`GUID_Miscellaneous2Callbacks` (DX7: `CreateSurfaceEx`, `GetDriverState`,
`DestroyDDLocal`), `GUID_DDMoreCaps`, `GUID_DDMoreSurfaceCaps`,
`GUID_NonLocalVidMemCaps` (AGP), `GUID_D3DCallbacks2`,
`GUID_D3DCallbacks3`, `GUID_D3DExtendedCaps`, `GUID_ZPixelFormats`,
`GUID_D3DParseUnknownCommandCallback`, `GUID_GetDriverInfo2` (DX8/9).

### 2.3 The mini-VDD and kernel mode DirectDraw

The **VDD** (virtual display device, VxD id 0Ah) virtualises the display
for DOS VMs and coordinates mode changes. Since Windows 95 it is Microsoft's
generic `VDD.VXD` plus a chip-specific **mini-VDD** that registers a
dispatch table of callbacks with it (register save/restore, mode set
notifications, VM switches, display I/O trapping). The mini-VDD interface
is described in the Windows 95 DDK ("Mini-VDD" chapter) **(verify the
callback names and numbering)**.

From DirectX 5 the mini-VDD can also serve **kernel mode DirectDraw**
(`DDRAW.VXD`/`DXAPI.SYS`): IRQ-driven flips, overlay flips and video ports
for capture devices. Games do not need it; video capture and some DVD
players do. Out of scope, but a hosted native mini-VDD may ask for the
services at start.

`VFLATD.VXD` makes a banked frame buffer look linear by mapping one bank
at a time on page faults. Display drivers for chips without a linear
frame buffer use it, and so would DirectDraw `Lock` on such a chip. Our
kernel can provide the same trick for our own drivers (the Libretto 20CT
case, see [hardware.md](hardware.md)).

## 3. The Direct3D driver interface (DDI) by version

Direct3D HAL drivers sit in the same driver as DirectDraw. The interface
grew with each release; a driver reports the newest it supports and the
runtime adapts older APIs to it.

| DDI level | Introduced | Callbacks | What the runtime sends |
|---|---|---|---|
| DX3 | DirectX 2/3 | `D3DHAL_CALLBACKS`: `ContextCreate`, `ContextDestroy`, `ContextDestroyAll`, `SceneCapture`, `Execute`, `ExecuteClipped`, `RenderState`, `RenderPrimitive`, `TextureCreate`, `TextureDestroy`, `TextureSwap`, `TextureGetSurf`, matrix and light callbacks, `GetState`; `DDHAL_D3DBUFCALLBACKS` for execute buffers in video memory **(verify)** | Execute buffers or individual primitives with transformed vertices |
| DX5 | DirectX 5 | `D3DHAL_CALLBACKS2` (`GUID_D3DCallbacks2`): `SetRenderTarget`, `Clear`, `DrawOnePrimitive`, `DrawOneIndexedPrimitive`, `DrawPrimitives` | Primitives of `D3DTLVERTEX` |
| DX6 | DirectX 6 | `D3DHAL_CALLBACKS3` (`GUID_D3DCallbacks3`): `Clear2`, `ValidateTextureStageState`, **`DrawPrimitives2`** | A command buffer of `D3DHAL_DP2COMMAND`s (`D3DDP2OP_RENDERSTATE`, `TEXTURESTAGESTATE`, `TRIANGLELIST`, `INDEXEDTRIANGLELIST2`, `VIEWPORTINFO`, `WINFO`, ...) plus a vertex buffer in a flexible vertex format; the driver may answer `D3DERR_COMMAND_UNPARSED` and the runtime handles the rest |
| DX7 | DirectX 7 | The same `DrawPrimitives2` with T&L commands (`D3DDP2OP_SETTRANSFORM`, `SETLIGHT`, `SETMATERIAL`, `CREATELIGHT`, `STATESET`, `SETCLIPPLANE`, `TEXBLT`, `SETPRIORITY`, `CLEAR`, ...), textures by handle (`CreateSurfaceEx`), `D3DHAL_D3DEXTENDEDCAPS`, `GUID_ZPixelFormats` | Untransformed vertices if the driver reports T&L, otherwise the runtime transforms |
| DX8 | DirectX 8 | `GUID_GetDriverInfo2` with `D3DGDI2_TYPE_GETD3DCAPS8`, `GETFORMATCOUNT`, `GETFORMAT`, `DXVERSION`, ...; DP2 commands for streams, index buffers, vertex and pixel shaders (`D3DDP2OP_CREATEVERTEXSHADER`, `SETVERTEXSHADER`, `SETSTREAMSOURCE`, `SETINDICES`, `DRAWPRIMITIVE`, `DRAWINDEXEDPRIMITIVE`, ...) | `D3DCAPS8` from the driver; shader bytecode |
| DX9 | DirectX 9 | `D3DGDI2_TYPE_GETD3DCAPS9`, `GETD3DQUERYCOUNT`, ...; more DP2 commands (vertex declarations, shader constants by type, scissor, ...) | `D3DCAPS9`; shader models 2 and 3 |

Consequences:

- **DrawPrimitives2 is the centre.** From DX6 on, every API (execute
  buffers, `DrawPrimitive`, DX6/7 vertex buffers, DX8 and DX9 calls) is
  turned by the runtime into DP2 command streams. Its command set is
  documented in the DDK and it is a compact, cache-friendly format.
  **Our internal 3D interface is DP2** (section 6).
- Direct3D 8 on Windows 9x requires a driver with at least the DX6
  (`DrawPrimitives2`) DDI; DX3/DX5-only drivers work for the older APIs
  only **(verify)**. Direct3D 9 needs at least the DX7 DDI **(verify)**.
- A driver without T&L gets transformed vertices; the runtime's software
  geometry pipeline (x87, 3DNow!, SSE) does the rest. On our CPUs that
  pipeline is a hot spot.
- Shaders the hardware cannot run: vertex shaders run on the CPU (software
  vertex processing), pixel shaders cannot be emulated except by a full
  software rasterizer.

## 4. DirectSound drivers

A Windows 98 sound card driver is a VxD (or WDM driver) plus a 16-bit
WINMM wave driver (`.DRV`) for `waveOut`; the VxD does the work. To
support DirectSound acceleration, the VxD implements the **DirectSound
driver interface** from `dsdriver.h` (Windows 95/98 DDK) **(verify the
details)**:

- `IDsDriver`: `GetDriverDesc`, `Open`, `Close`, `GetCaps` (`DSDRIVERCAPS`:
  formats, hardware buffer counts, 3D buffers, memory), `CreateSoundBuffer`,
  `DuplicateSoundBuffer`.
- `IDsDriverBuffer`: `Lock`, `Unlock`, `SetFormat`, `SetFrequency`,
  `SetVolumePan`, `SetPosition`, `GetPosition`, `Play`, `Stop`.
- `IDsDriverPropertySet` and 3D listener/buffer property sets for
  hardware 3D sound.
- The driver registers the interface with `DSOUND.VXD`
  (`DSOUND_RegisterDeviceDriver`, a VxD service) at initialisation; the
  runtime (`dsound.dll`) reaches it through `DSOUND.VXD`, or asks the wave
  driver for it with the `DRV_QUERYDSOUNDIFACE` message.
- A driver without the interface still works: DirectSound falls back to
  **wave emulation**, mixing in software and writing through `waveOut`,
  with higher latency (`DSCAPS_EMULDRIVER`).

WDM sound drivers (Windows 98 SE and later cards such as AC'97 codecs on
ICH, ALi, VIA) expose DirectSound through kernel streaming (`KSPROPERTY`
interfaces of `portcls`). That model needs the WDM layer
([../WDM.md](../WDM.md)); the layer is there, `portcls` and kernel
streaming are its next step.

The primary buffer of a non-accelerated card is the card's DMA buffer;
DirectSound mixes secondary buffers into it ahead of the play cursor.

## 5. DirectInput and joystick drivers

- **Keyboard and mouse:** on Windows 98 DirectInput reads them below USER
  through `DINPUT.VXD`, hooked into VKD and VMOUSE, so it gets scan codes
  and raw mouse motion even in exclusive mode **(verify)**. For us:
  our kernel and USER32 already own the keyboard (scan codes from VKD-like
  code) and the INT 33h mouse; DirectInput needs a raw event queue from
  them, not from window messages.
- **Joysticks:** `VJOYD.VXD` with **joystick mini-drivers** (VxDs) that
  register through `VJOYD_Register_Device_Driver` **(verify)**: the
  built-in analog game port poller (port 201h, timing four axes), and
  vendor mini-drivers for digital devices (Microsoft SideWinder, Gravis
  GrIP, ThrustMaster). The registry holds the joystick types
  (`HKLM\System\CurrentControlSet\Control\MediaProperties\
  PrivateProperties\Joystick\OEM`) and calibration. WINMM's
  `joyGetPosEx` and DirectInput both read through VJoyD. The interface is
  in the Windows 95/98 DDK (`vjoyd.h`, "Joystick Mini-Drivers").
- **Force feedback** devices are serial or USB. Out of scope (no hardware).
- **HID/USB:** WDM. Out of scope with USB.

## 6. win98rw: the internal interface

Our runtime keeps the DDK's division of work but not its 16-bit plumbing.

```
 program
   |  COM (our DDRAW.DLL, D3D8.DLL, D3D9.DLL, DSOUND.DLL, DINPUT.DLL)
 front end: object model, versions, errors, state, validation
   |
 core: surface/heap manager, DP2 command builder, geometry pipeline,
       DirectSound mixer and 3D, input event queues
   |  DDHAL-style callbacks + DrawPrimitives2 + DS driver buffers
 providers:
   - HEL: our blitters (x86/MMX), Mode X, software rasterizer, mixer
   - our chip drivers (32-bit DLLs, register level)
   - native driver host: 16-bit display driver + mini-VDD + vendor HAL DLL
     sound VxD with IDsDriver for primary playback
     (not started: VJoyD mini-drivers)
```

Rules for the internal interface:

1. **DirectDraw part:** `DDHALINFO`-like caps and the `DDHAL_*` callback
   set with the DDK's data structures, so a native HAL DLL can be plugged
   in behind an adapter with little translation. Our own drivers implement
   the same callbacks in flat 32-bit code with no thunks.
2. **Direct3D part:** `DrawPrimitives2` as the only drawing path, DX7
   command set plus the DX8/9 additions we use. Execute buffers and
   `DrawPrimitive` (DX3/DX5) are translated by the front end. The software
   rasterizer is a DP2 provider like any driver.
3. **DirectSound part.** The software mixer writes into the primary
   buffer of a card driver, including a [sound VxD's
   `IDsDriver`](dsound.md). Hardware mixing of secondary buffers
   (for example on DS-XG) remains open.
4. **Input:** kernel event queues (keyboard scan codes, mouse deltas,
   joystick samples) read by DINPUT and by USER32.
5. **Mode setting:** one owner of the display (kernel display-owner API of
   PR #30). DirectDraw's exclusive mode takes the display from GDI32 and
   gives it back; DOS VM switches make surfaces lost.

What the kernel and Win32 layer give DirectX (the calls are in
[hal.md](hal.md#kernel-services)):

- Mapping of physical ranges (frame buffer, MMIO registers) into a
  process with write-combining where the CPU has it (PAT or an MTRR on
  Pentium Pro and later, not on Pentium MMX).
- Port I/O for our drivers in ring 3.
- IRQ delivery to a driver (vertical blank, blitter idle, sound DMA
  buffer half/full): the kernel acknowledges the interrupt and counts it.
- Physically contiguous, below-16 MiB DMA buffers for ISA sound (exists:
  VDMAD's 64 KiB buffer) and contiguous PCI buffers for bus-master sound.
- Threads, events and timers for DirectSound streaming and DirectInput
  notifications.
