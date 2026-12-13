# DirectX plan

The stages DX-0 to DX-10, ordered from what the most games need to what
the fewest need: where each stands and what is left of it. How a finished
part works is in its own document (the last column); the background is in
[components.md](components.md) (what programs call),
[driver-model.md](driver-model.md) (how drivers are reached) and
[hardware.md](hardware.md) (the chips).

## Where the plan stands (2026-12-13)

Every DirectX interface a Windows 98 game calls exists and runs on the
software paths, and the 2D chips of the main laptops have drivers. What
is left needs 3D chip drivers, Egor's hardware, or a game that asks for
it.

| Stage | State | Left | Described in |
|---|---|---|---|
| DX-0 prerequisites in Win32 and the kernel | done, with MCI CD audio on the kernel's CD-ROM drives (#225) | CD audio heard on a real drive (the emulators in CI have no audio tracks) | [../STRUCTURE.md](../STRUCTURE.md) |
| DX-1 identity, stubs, tests | done: COM activation, the DirectX keys and versions, DSETUP and DirectPlay without a network, Wine's tests, the call logger | the failures Wine's tests still find | [files.md](files.md), [winetest.md](winetest.md), [dxlog.md](dxlog.md) |
| DX-2 DirectDraw 1–7 | done on the HEL, with overlay surfaces for the chips that have overlays | cheaper calls into the chip driver, flips without a VBE call on the chips other than Cirrus, speed on the laptops | [ddraw.md](ddraw.md) |
| DX-3 DirectSound 1–8 | done on the software mixer, with capture | native DS-XG with hardware mixing; recording checked on the laptops | [dsound.md](dsound.md) |
| DX-4 DirectInput 3–8 | done: keyboard, mouse, game port joysticks, action maps | the joystick checked in 86Box and on hardware | [dinput.md](dinput.md) |
| DX-5 2D chip drivers | done for Cirrus Logic, C&T HiQV, NeoMagic, ATI Mach64 and Radeon: fills, copies, source keys, the hardware cursor, video overlays (#87, #102, #119–#122) | the checks on the laptops; overlays on Cirrus; cursor shapes other than the arrow; text through the blitter | [hal.md](hal.md) |
| DX-6 Direct3D 3–7 | done on the software rasterizer (RGB, MMX and Ramp devices) | MMX in more pixel loops | [d3d.md](d3d.md) |
| DX-7 3D chip drivers | not started | everything, see below | [hal.md](hal.md) |
| DX-8 Direct3D 8 and 9 | done on the software rasterizer, with vertex shaders 1.1 and 2.0 | pixel shaders, cube and volume textures, an SSE path for shaders, hardware vertex processing (with DX-7), DX8 games on the laptops | [d3d8.md](d3d8.md) |
| DX-9 the rest | Video for Windows, ACM, MCI AVI, DirectShow, MPEG-1, DirectMusic (first part) and retained mode done | DirectMusic bands, styles and wave tracks; MPEG audio layers I and III; what Egor's games need | [video.md](video.md), [dmusic.md](dmusic.md), [d3drm.md](d3drm.md) |
| DX-10 native Windows 98 drivers | Cirrus desktop and HAL, GD5429 VFlatD mapping and return to 8 bpp after a banked VBE mode | S3 screen registration, general driver mode changes, CreateSurface, overlays | [86Box checks](#display-driver-checks-in-86box) |

## Principles

1. **One internal driver interface**, shaped like the DDK's: DDHAL-style
   callbacks for DirectDraw and `DrawPrimitives2` for all 3D. Our
   software paths, our chip drivers and hosted Windows 98 drivers all plug
   into it ([driver-model.md](driver-model.md#6-win98rw-the-internal-interface)).
2. **Speed over generality, measured.** Compared with Windows 98 we save
   the Win16 lock and the 16-bit thunks on `Lock`, `Blt` and `Flip`, and
   the DDRAW16/DIBENG layer; blitters, mixers and geometry are chosen for
   the CPU once at load. Each part records numbers against the reference
   image on the same QEMU profile (the "Against Windows 98" sections) and,
   for real speed, on the laptops.
3. **CPU paths:** 486 (integer only for blits and mixing), Pentium (x87),
   MMX (Pentium MMX, Crusoe), SSE (Pentium III, Pentium M). **No run-time
   code generation**: the Crusoe's code morphing retranslates
   self-modifying code at a high cost, so the rasterizer and the shaders
   use precompiled specialised functions and an interpreter, not a JIT
   (our choice; revisit with measurements).
4. **Memory:** the Libretto 20CT (20 MB) must still run DirectDraw games.
   The DLLs are small and loaded only when a program asks: `DDRAW.DLL`
   has no 3D code and loads `D3DIM.DLL` on the first Direct3D request.
5. **Wine for semantics and tests, our code for the engine** (see "Wine"
   below).
6. **Clean room** as in [README.md](README.md#clean-room-sources-for-directx):
   no Microsoft or vendor driver binary is disassembled.

## Notes on the stages

Only what the documents in the table do not hold.

### DX-0: prerequisites

Threads, synchronisation, multimedia timers, SEH, a small OLE32, WINMM
and the 16- to 32-bit GDI modes came with the Win32 work
([../PLAN.md](../PLAN.md), stage 4). `GetTickCount` counts in 1 ms steps
and `QueryPerformanceCounter` in PIT counts (1193182 Hz). The kernel's
services for ring-3 drivers (device memory with write combining, IRQs,
contiguous memory for bus masters) are in [hal.md](hal.md#kernel-services).

### DX-1: COM, identity, tests

`OLE32.DLL` activates in-process servers: class objects a process
registered, then `HKCR\CLSID\{...}\InprocServer32`, `TreatAs`, ProgIDs,
`CoFreeUnusedLibraries`. Our choices: a thread may use COM once any
thread of its process has called `CoInitialize` (one implicit apartment);
the last `CoUninitialize` frees only the servers that say they can go;
there are no local (EXE) servers and no marshalling. `COMTEST` checks it
in CI and creates DirectDraw, DirectSound and DirectPlay objects by
CLSID.

`SetThreadPriority` and `SetPriorityClass` reach the scheduler: when a
quantum ends or a thread starts to wait, the ready thread of the highest
priority runs (of equals, the one that waited longest), a higher-priority
thread whose wait ends gets in at the next timer tick, and one that has
not run for 2 s goes first once, so a busy high-priority thread does not
stop the others for good.

### DX-7: 3D chip drivers

DX-6 and DX-8 already draw through `DrawPrimitives2` commands, so a DP2
provider for a chip serves Direct3D 3 to 9 at once. In order:

1. **ATI Rage Pro / Rage Mobility M1** (Z505LE, C1VP): the DX6 driver
   interface, one texture unit (multitexture by several passes), 16-bit
   Z; the command FIFO first, bus-master DMA second.
2. **ATI Radeon M6** (C1MW, Flybook): the DX7 driver interface without
   T&L, two or three texture units, stencil; MMIO first, the command
   processor later.
3. Stretch: GeForce4 420 Go (hardware T&L), Intel 855GM, GMA 950.

QEMU's ATI device has no 3D engine, so nothing in CI can test such a
driver: the first one needs 86Box (if its Rage Pro 3D is good enough) or
the Z505LE or C1MW. Tests: D3DTEST's scenes on the chip against the
software device, then Egor's DirectX 5 to 7 games with FPS against
Windows 98 on the same laptop.

### DX-10: hosting native Windows 98 drivers

The vendors' own Windows 98 display drivers run next to our drivers
(Egor's decision of 2026-11-30: in parallel with the other stages). Our
own drivers remain: they are smaller, faster and needed where no Windows
98 driver exists. The driver files are never committed; users take them
from their own Windows 98 or the vendor's package
([../TESTING.md](../TESTING.md#native-windows-98-display-drivers-on-the-laptops)).

| Step | State |
|---|---|
| Win16 host `W16HOST.DLL`: NE loader, 32↔16-bit calls, the KERNEL and USER entry points display drivers import ([../cleanroom/win16-display.md](../cleanroom/win16-display.md)) | done (#38) |
| VDD in the kernel with the mini-VDD table and its protected mode API ([../cleanroom/vdd.md](../cleanroom/vdd.md)) | done (#39); VFlatD subset for the GD5429 with up to 1 MiB (#280) |
| DIB engine built into W16HOST: devices, pens and brushes, BitBlt with every ROP3, text, stretching, the software cursor, 1–32 bpp | done (#40, #79) |
| The driver's `Enable`; GDI32 draws solid fills, screen copies and text through the driver, the rest into the frame buffer (`W98RW_DISPLAY`) | done for `CIRRUSMM.DRV` (#58, #62, #66) |
| CONFIGMG's PCI display devnode and 16-bit protected mode API ([../cleanroom/configmg.md](../cleanroom/configmg.md)) | done (#64) |
| DirectDraw over the driver's own HAL: the DirectDraw escapes, the 16-bit `DDHAL_*` functions, the 32-bit HAL DLL behind DDRAW's `native.c` ([../cleanroom/ddhal.md](../cleanroom/ddhal.md)) | done for `CIRRUSMM.DLL` (#85, #105): blits, locks and vertical blank in video memory, the HEL does the rest. Open: mode changes through the driver (until then the HAL is off outside the desktop's mode), the driver's CreateSurface, overlays |
| Laptop drivers | Windows 98 supplies Cirrus 7548 (`CIRRUSMM.DRV`) and C&T 65550 (`CHIPS.DRV`). NeoMagic NM2200 and Rage Mobility M1 need vendor drivers (`NMGC5.DRV`, `ATI2DRAE.DRV`; #88). Emulated substitutes cannot validate those chips. |

Not started: sound VxDs with a DirectSound HAL (hardware mixing on DS-XG
without our own driver) and VJoyD mini-drivers (digital joysticks).

### Display driver checks in 86Box

Record the INF and ID, installed files, mini-VDD chip and VRAM report,
then the result of `EnableDevice` and both visible rectangles. Check
`DDHALINFO` separately. In a game verify the primary address, mode and
pitch after every mode change. A successful desktop can hide a VBE fallback.
See [driver selection](../DRIVERPACK.md#display-coverage-on-the-laptop-profiles)
and [how to test](../TESTING.md#the-desktop-on-the-windows-98-driver).

| Adapter | Furthest verified step | Next check |
|---|---|---|
| GD5429 VLB | Windows 98 SE CIRRUSMM.DRV passed drawing and HAL discovery. ReEnable restored the driver's 8-bit primary after the 16-bit VBE intro. [Race results](../BENCH.md#nfs-ii-se-on-the-86box-gd5429) | Full-screen HAL operations beyond the desktop mode |
| Trio64V2/DX PCI | [DXS3.INF installed](../TESTING.md#s3-trio64v2dx-on-86box). S3.VXD reported chip 890100h and 2 MiB. VDD call 83h failed during screen registration on #280. | Resolve DDRAW service 1 stack cleanup and the subsequent protection fault before testing drawing |
| ATI Rage Pro | InquireInfo returned. EnableDevice failed with ATIR3.DRV (1Eh, INFO\\Linear zero) and ATI2DRAE.DRV (chip detection). | Check PCI resource reporting and driver selection |

An S3 diagnostic build with the callee popping 16 bytes on DDRAW
service 1 reached VDD function 82h, then hit a general protection
fault before showing the rectangles. Keep the [documented caller
cleanup](../cleanroom/vxd-services.md) for other clients, including
`tests/dioctest.asm`. A global convention change would unbalance
their stacks. The diagnostic change is outside the shipped kernel.

## Wine

Wine gives the API semantics and its conformance tests; the engines are
ours, because Wine's back ends (wined3d over OpenGL, dsound over
mmdevapi, GStreamer decoders) do not fit a 486 without OpenGL.

- **Code from Wine** is in the tree only for Direct3D retained mode and
  the .X file reader (`w32/d3drm/`, `w32/d3dxof/`, LGPL-2.1-or-later,
  [../../THIRD_PARTY.md](../../THIRD_PARTY.md)).
- **Tests from Wine** (ddraw, dsound, d3d8, d3d9) are built as separate
  programs and run in CI against a record of how far each gets
  ([winetest.md](winetest.md)). DirectInput's tests are not built: they
  need a HID driver stack Windows 98 does not have.
- Everywhere else Wine's sources and its tests' expectations were read
  as a description of the behaviour, next to the SDK documentation and
  the reference image.

## Games

The games that were run on these DLLs, with what each one needed, are
listed in [../GAMES.md](../GAMES.md).
