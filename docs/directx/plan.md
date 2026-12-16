# DirectX plan

DX-0 to DX-10 identify subsystems. Follow the
[project work order](../PLAN.md#work-order) for priorities. How a finished
part works is in its own document (the last column); the background is in
[components.md](components.md) (what programs call),
[driver-model.md](driver-model.md) (how drivers are reached) and
[hardware.md](hardware.md) (the chips).

## Where the plan stands (2026-12-13)

Keep the software paths and existing [optional modules](../BUILD.md#optional-device-modules)
as fallbacks. For a new chip, run its Windows 98 driver through the
shared driver interfaces (DX-10). We can extend those interfaces and
write [system drivers](../PLAN.md#decisions). Hardware 3D through the
installed drivers comes last.

| Stage | State | Left | Described in |
|---|---|---|---|
| DX-0 prerequisites in Win32 and the kernel | done, with MCI CD audio on the kernel's CD-ROM drives (#225) | CD audio heard on a real drive (the emulators in CI have no audio tracks) | [../STRUCTURE.md](../STRUCTURE.md) |
| DX-1 identity, stubs, tests | done: COM activation, the DirectX keys and versions, DSETUP and DirectPlay without a network, Wine's tests, the call logger | the failures Wine's tests still find | [files.md](files.md), [winetest.md](winetest.md), [dxlog.md](dxlog.md) |
| DX-2 DirectDraw 1–7 | done on the HEL, with overlay surfaces for the chips that have overlays | reduce call overhead, use the installed driver's flip callback when supported, measure on laptops | [ddraw.md](ddraw.md) |
| DX-3 DirectSound 1–8 | done on the software mixer, with capture | check hardware mixing through Yamaha's Windows 98 DS-XG driver and test recording on the laptops | [dsound.md](dsound.md) |
| DX-4 DirectInput 3–8 | done: keyboard, mouse, game port joysticks, action maps | the joystick checked in 86Box and on hardware | [dinput.md](dinput.md) |
| DX-5 Existing 2D acceleration | Cirrus Logic, C&T HiQV, NeoMagic, ATI Mach64 and Radeon (#87, #102, #119–#122) | retain as fallback and compare with installed drivers on matching hardware | [hal.md](hal.md) |
| DX-6 Direct3D 3–7 | done on the software rasterizer (RGB, MMX and Ramp devices) | MMX in more pixel loops | [d3d.md](d3d.md) |
| DX-7 Hardware 3D | deferred to the final stage | use the installed driver's Direct3D callbacks | [DX-7](#dx-7-hardware-3d) |
| DX-8 Direct3D 8 and 9 | done on the software rasterizer, with vertex shaders 1.1 and 2.0 | pixel shaders, cube and volume textures, an SSE path for shaders, hardware vertex processing (with DX-7), DX8 games on the laptops | [d3d8.md](d3d8.md) |
| DX-9 the rest | Video for Windows, ACM, MCI AVI, DirectShow, MPEG-1, DirectMusic (first part) and retained mode done | DirectMusic bands, styles and wave tracks; MPEG audio layers I and III; what Egor's games need | [video.md](video.md), [dmusic.md](dmusic.md), [d3drm.md](d3drm.md) |
| DX-10 native Windows 98 drivers | Cirrus desktop and HAL, GD5429 VFlatD mapping and return to 8 bpp after a banked VBE mode | S3 screen registration, ATI initialization, driver mode changes, CreateSurface, overlays | [86Box checks](#display-driver-checks-in-86box) |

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

### DX-7: hardware 3D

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
| VDD in the kernel with the mini-VDD table and its protected mode API ([../cleanroom/vdd.md](../cleanroom/vdd.md)) | done (#39); VFlatD subset for the GD5429 with up to 1 MiB (#280) |
| DIB engine built into W16HOST: devices, pens and brushes, BitBlt with every ROP3, text, stretching, the software cursor, 1–32 bpp | done (#40, #79) |
| The driver's `Enable`; GDI32 draws solid fills, screen copies and text through the driver, the rest into the frame buffer (`W98RW_DISPLAY`) | done for `CIRRUSMM.DRV` (#58, #62, #66) |
| CONFIGMG's PCI display devnode and 16-bit protected mode API ([../cleanroom/configmg.md](../cleanroom/configmg.md)) | done (#64) |
| DirectDraw over the driver's own HAL: the DirectDraw escapes, the 16-bit `DDHAL_*` functions, the 32-bit HAL DLL behind DDRAW's `native.c` ([../cleanroom/ddhal.md](../cleanroom/ddhal.md)) | done for `CIRRUSMM.DLL` (#85, #105): blits, locks and vertical blank in video memory, the HEL does the rest. Open: mode changes through the driver (until then the HAL is off outside the desktop's mode), the driver's CreateSurface, overlays |
| Laptop drivers | Windows 98 supplies Cirrus 7548 (`CIRRUSMM.DRV`) and C&T 65550 (`CHIPS.DRV`). NeoMagic NM2200 and Rage Mobility M1 need vendor drivers (`NMGC5.DRV`, `ATI2DRAE.DRV`; #88). Emulated substitutes cannot validate those chips. |

The host still needs support for sound VxDs that expose a DirectSound
HAL and for Windows 98 VJoyD mini-drivers for digital joysticks.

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
| Trio64V2/DX PCI | [Windows 98 SE DXS3.INF](../testing/s3.md) on the 486 PCI control. Win16 readback passed at 16 bpp. HALTEST verified the primary and HAL after 8 → 16 → 8 and 16 → 8 → 16 bpp. [NFS II SE](../BENCH.md#nfs-ii-se-on-the-86box-trio64v2dx) returns to S3 for the race from an 8-bit desktop. | Check CPUs with MTRRs separately. Other depths still need VBE. |
| ATI Rage Pro, XL and LT Pro | [ATIR3 on AGP and PCI](../testing/rage-pro.md) passes GDI copies, 8/16 bpp GDI changes and 16 bpp DirectDraw HAL copies with [SE-style type 11 fixups](../cleanroom/win16-display.md#ne-fixups-of-types-11-and-13) and DDRAW_WC=0. HALTEST /M passes in both directions on both buses. [NFS II SE](../BENCH.md#nfs-ii-se-on-the-86box-rage-pro-pci) returns to the PCI driver's 8-bit primary. With [explicit PnP](../cleanroom/vdd.md#display-devnode-notification) BASE supplies valid selectors on all four cards. Both packages pass the [Windows 98 SE control](../testing/rage-pro.md#windows-98-se-control-on-rage-pro-pci) on PCI. | [W16TEST /D](../cleanroom/win16-display.md#rage-pro-directdraw-object-creation) passes with the active GDI screen. Direct /L still faults. [Full BASE with eBMMode off](../testing/rage-pro.md#ati-base-with-ebmmode-off) passes DISPCHK /D on Rage Pro PCI and AGP and reaches the first level of Jazz 2 on PCI. The [driver context fix](../cleanroom/win16-display.md#directdraw-driver-context) restores /V and both /M round trips on both buses with that setting. Investigate [initialization with the defaults](../cleanroom/win16-display.md#base-driver-settings). |
| ATI Radeon 7000 | [EXTRA on QEMU RV100](../testing/radeon.md) installed 24 files. ATI2I9AG.DLL loaded all 72 segments. InquireInfo passed at 640x480x8 and 640x480x16. | EnableDevice returns zero at both depths. With `W98RW_VDD_PNP` the mini-VDD gets past [vector 2Eh](../cleanroom/vxd-services.md#161-kernel-functions-by-number-int-2eh-in-ring-0) and registers, but the PnP notification sets carry. |

The S3 mini-VDD skips DDRAW service 1 when the processor has no
variable write-combining MTRRs and service 0 reports that fact.
Keep the [documented caller cleanup](../cleanroom/vxd-services.md)
for existing clients, including `tests/dioctest.asm`. The S3 failure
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
