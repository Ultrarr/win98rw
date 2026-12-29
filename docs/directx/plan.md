# DirectX plan

DX-0 to DX-10 identify subsystems. Follow the
[project work order](../PLAN.md#work-order) for priorities. How a finished
part works is in its own document (the last column); the background is in
[components.md](components.md) (what programs call),
[driver-model.md](driver-model.md) (how drivers are reached) and
[hardware.md](hardware.md) (the chips).

<a id="where-the-plan-stands-2026-12-13"></a>
## Where the plan stands

Keep the software paths and existing [optional modules](../BUILD.md#optional-device-modules)
as fallbacks. For a new chip, run its Windows 98 driver through the
shared driver interfaces (DX-10). We can extend those interfaces and
write [system drivers](../PLAN.md#decisions). The [first native 3D path](#dx-7-hardware-3d) works on an emulated
Rage Pro. [Ten cards and drivers](../cleanroom/d3dhal.md#cards-compared) were compared in 86Box (#835).

| Stage | State | Left | Described in |
|---|---|---|---|
| DX-0 prerequisites in Win32 and the kernel | done, with MCI CD audio on the kernel's CD-ROM drives (#225) | CD audio heard on a real drive (the emulators in CI have no audio tracks) | [../STRUCTURE.md](../STRUCTURE.md) |
| DX-1 identity, stubs, tests | done: COM activation, the DirectX keys and versions, DSETUP and DirectPlay without a network, Wine's tests, the call logger | the failures Wine's tests still find | [files.md](files.md), [winetest.md](winetest.md), [dxlog.md](dxlog.md) |
| DX-2 DirectDraw 1–7 | HEL, driver Flip, mode changes, local heaps and a tested nonlocal path | nothing planned; [games and 2D](../plan/games.md) and [nonlocal memory on ATI](../plan/display.md#c06-nonlocal-video-memory) are done | [ddraw.md](ddraw.md) |
| DX-3 DirectSound 1–8 | software mixer and capture, [deferred 3D settings and focus](dsound.md#deferred-3d-settings-and-focus) as Windows 98 SE (F07, F08), [several programs at once](dsound.md#several-programs) | check hardware mixing through Yamaha's Windows 98 DS-XG driver and test recording on the laptops | [dsound.md](dsound.md) |
| DX-4 DirectInput 3–8 | done: keyboard, mouse, game port joysticks, action maps | the joystick checked in 86Box and on hardware | [dinput.md](dinput.md) |
| DX-5 Existing 2D acceleration | Cirrus Logic, C&T HiQV, NeoMagic, ATI Mach64 and Radeon (#87, #102, #119–#122) | retain as fallback and compare with installed drivers on matching hardware | [hal.md](hal.md) |
| DX-6 Direct3D 3–7 | done on the software rasterizer (RGB, MMX and Ramp devices) | MMX in more pixel loops | [d3d.md](d3d.md) |
| DX-7 Hardware 3D | partial: ATI drivers with execute buffers and with DrawPrimitives2, equal to Windows 98 SE on a Rage Pro in 86Box | extend callback coverage after laptop validation | [DX-7](#dx-7-hardware-3d) |
| DX-8 Direct3D 8 and 9 | done on the software rasterizer, with vertex shaders 1.1 and 2.0, also with SSE (#861) | pixel shaders, cube maps through a display driver, hardware vertex processing (with DX-7), DX8 games on the laptops | [d3d8.md](d3d8.md) |
| DX-9 the rest | Video for Windows, ACM, MCI AVI, DirectShow, MPEG-1, MPEG audio Layers II and III, DirectMusic (first part) and retained mode done | Remaining band settings, interval pitches, command tracks and clock-time waves; MPEG audio Layer I; what Egor's games need | [video.md](video.md), [dmusic.md](dmusic.md), [d3drm.md](d3drm.md) |
| DX-10 native Windows 98 drivers | Cirrus, S3 and ATI have working paths on specific profiles. Native and WDM sound have separate checks | [Display tasks C–E](../plan/display.md) and [sound tasks F](../plan/directx.md#f-sound) | [Display checks](#display-driver-checks-in-86box) |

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
   MMX (Pentium MMX, Crusoe), SSE (Pentium III, Pentium M; only in the
   Pentium II build). **No run-time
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
thread whose wait ends gets in at the next timer tick, and one of a
lower priority gets [short turns](../BENCH.md#below-a-busy-program), so a
busy high-priority thread does not stop the others.

### DX-7: hardware 3D

The [display driver HAL](d3d.md#display-driver-hal) draws through
ATIR3's execute buffers and through BASE's DrawPrimitives2. With both
drivers `D3DPROBE` gives [SE's results](../cleanroom/d3dhal.md) at 16
and 32 bits. The [Rage Pro PCI comparison](../GAMES.md#rage-pro-direct3d-on-pentium-mmx)
covers specific 16-bit scenes on an emulated Pentium MMX, and
[six games and 3DMark2000](../GAMES.md#direct3d-games-on-the-rage-pro-pci) ran
through BASE. The 486
build was compiled only. Physical laptops remain untested here.

After laptop validation, check what Direct3D capabilities the installed
Windows 98 drivers expose, starting with ATI M1 and M6. Route supported
operations through the advertised callbacks. Compare D3DTEST scenes
with software rendering and games with Windows 98 on the same laptop.
QEMU's RV100 only exercises 2D. New chip-specific drivers are out of scope.

### DX-10: hosting native Windows 98 drivers

Test the original package on Windows 98 first, then check the same
INF, files and device on win98rw. Fix gaps in the loader, registry,
VDD services and HAL interfaces. Keep driver files private. Use a local
Windows 98 installation or the vendor's package
([Display driver tests](../testing/display.md)).

| Step | State |
|---|---|
| Win16 host `W16HOST.DLL`: NE loader, 32↔16-bit calls, the KERNEL and USER entry points display drivers import ([../cleanroom/win16-display.md](../cleanroom/win16-display.md)) | done (#38) |
| VDD in the kernel with the mini-VDD table and its protected mode API ([../cleanroom/vdd.md](../cleanroom/vdd.md)) | done (#39); [VFlatD](../cleanroom/vdd.md#6-vflatd) for the GD5429 with up to 2 MiB (#280, #708) and for a window that the driver switches (#698) |
| DIB engine built into W16HOST: devices, pens and brushes, BitBlt with every ROP3, text, stretching, the software cursor, 1–32 bpp | done (#40, #79) |
| The driver's `Enable`; GDI32 draws solid fills, screen copies and text through the driver, the rest into the frame buffer (`W98RW_DISPLAY`) | done for `CIRRUSMM.DRV` (#58, #62, #66) |
| CONFIGMG's PCI display devnode and 16-bit protected mode API ([../cleanroom/configmg.md](../cleanroom/configmg.md)) | done (#64) |
| DirectDraw over the driver's HAL through the DirectDraw escapes, Win16 `DDHAL_*` functions and `native.c` ([DDHAL](../cleanroom/ddhal.md)) | Cirrus blits, locks and vertical blank (#85, #105). On supported configurations the runtime also uses [driver modes](ddraw.md#display), [primary flips](ddraw.md#page-flips), [overlays](ddraw.md#overlays) and [nonlocal memory](../cleanroom/gart.md#7-directdraw-nonlocal-heaps). Check each capability on its own driver. |
| Laptop drivers | Windows 98 supplies Cirrus 7548 (`CIRRUSMM.DRV`) and C&T 65550 (`CHIPS.DRV`). NeoMagic NM2200 and Rage Mobility M1 need vendor drivers (`NMGC5.DRV`, `ATI2DRAE.DRV`; #88). Emulated substitutes cannot validate those chips. |

The [DirectSound VxD](../plan/vxd.md#g09-directsound-vxd) accepts HAL
registration and DSOUND plays through that HAL (G09c). Support for
Windows 98 VJoyD mini-drivers for digital joysticks remains open.

### Display driver checks in 86Box

Record the INF and ID, installed files, mini-VDD chip and VRAM report,
then the result of `EnableDevice` and both visible rectangles. Check
`DDHALINFO` separately. In a game verify the primary address, mode and
pitch after every mode change. A successful desktop can hide a VBE fallback.
See [driver selection](../DRIVERPACK.md#display-coverage-on-the-laptop-profiles)
and [how to test](../testing/display.md#the-desktop-on-the-windows-98-driver).

| Adapter | Furthest verified step | Next check |
|---|---|---|
| GD5429 VLB | Windows 98 SE CIRRUSMM.DRV passed drawing and HAL discovery. ReEnable restored the driver's 8-bit primary after the 16-bit VBE intro. [Race results](../BENCH.md#nfs-ii-se-on-the-86box-gd5429) | Full-screen HAL operations beyond the desktop mode |
| Trio64V2/DX PCI | [Windows 98 SE DXS3.INF](../testing/s3.md) on the 486 PCI control. Win16 readback passed at 16 bpp. HALTEST verified the primary and HAL after 8 → 16 → 8 and 16 → 8 → 16 bpp. [NFS II SE](../BENCH.md#nfs-ii-se-on-the-86box-trio64v2dx) returns to S3 for the race from an 8-bit desktop. | On a Pentium II [the frame buffer is write combining](../testing/s3.md#write-combining-with-and-without-mtrrs-e01) as on SE. Other depths still need VBE. |
| Rage Pro PCI and AGP | [BASE and ATIR3](../plan/display.md#c01-rage-pro) pass with the default start. On AGP, BASE exposes the [28 MiB nonlocal heap](../plan/display.md#c06-nonlocal-video-memory). | Use fresh boots for [independent PCI probes](../plan/games.md#a-directdraw-and-gdi). Keep the [eBMMode=00 control](../testing/rage-pro.md#ati-base-with-ebmmode-off) separate. |
| Rage LT Pro AGP and XL PCI | Both passed [BASE mode and HAL checks](../testing/rage-pro.md#lt-pro-agp-and-xl-pci-with-the-default-start) and reached the Jazz 2 game loop. | [C02 and C03](../plan/display.md#c-rage-and-agp) cover emulated cards. The [M1](../ATI.md) panel and power states still need hardware checks. |
| Radeon 7000 (QEMU control) | [RV100 with EXTRA](../testing/radeon.md) registers 20 functions with default PnP. With the ATI BIOS, win98rw and SE set up the same PCI GART and command ring. | [D04](../plan/display.md#d-radeon-and-mobility) requires a model with an RV100 command processor to finish EnableDevice. |

The S3 mini-VDD skips DDRAW service 1 when the processor has no
variable write-combining MTRRs and service 0 reports that fact.
[DDRAW service 1](../cleanroom/vxd-services.md#17-the-directdraw-devices-services-for-display-vxds)
removes its four arguments (`stdcall`). DIOCTEST saves ESP around the
call and checks that zero argument bytes remain. The S3 failure
after VDD function 82h was a separate Win16 call to USER.602.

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
