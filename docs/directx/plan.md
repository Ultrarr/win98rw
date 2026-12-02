# DirectX implementation plan

Stages from what the most games need to what the fewest need. Each stage
ends with tests in CI (QEMU) and a list for Egor to check in 86Box and on
the laptops. Sizes are relative: **S** a few PRs, **M** about one Win32
milestone (like USER32 menus), **L** several milestones, **XL** a
subproject.

Background: [components.md](components.md) (what programs call),
[driver-model.md](driver-model.md) (how drivers are reached),
[hardware.md](hardware.md) (the chips).

## Where the plan stands (2026-12-02)

Every DirectX interface a Windows 98 game calls now exists and runs on
the software paths; what is left needs the chips' drivers, Egor's
hardware, or a game that asks for it.

| Stage | State | Left |
|---|---|---|
| DX-0 prerequisites | done | MCI CD audio |
| DX-1 identity, stubs, tests | done: COM, the DirectX keys and versions, DSETUP and DirectPlay stubs, Wine's tests, the call logger | the tests' remaining failures ([winetest.md](winetest.md)) |
| DX-2 DirectDraw | done on the HEL | overlays, Wine's test failures, speed on the laptops |
| DX-3 DirectSound | done on the HEL, with capture | native DS-XG, recording checked on the laptops |
| DX-4 DirectInput | done: keyboard, mouse, game port joysticks | the joystick in 86Box and on hardware, Wine's dinput tests |
| DX-5 2D chip drivers | Cirrus done; kernel services and Radeon, Mach64, C&T and NeoMagic 2D in review (#102) | overlays, the hardware cursor, the checks on the laptops |
| DX-6 Direct3D 2 to 7 | done on the software device | — |
| DX-7 3D chip drivers | not started | needs DX-5's Mach64 and Radeon drivers, and 86Box or the laptops to test on (QEMU has no 3D chip) |
| DX-8 Direct3D 8 and 9 | done on the software device | pixel shaders, cube and volume textures, hardware vertex processing (with DX-7), DX8 games on the laptops |
| DX-9 the rest | video (Video for Windows, ACM, MCI AVI, DirectShow, MPEG-1), DirectMusic (first part) and retained mode done | DirectMusic bands, styles and wave tracks; what Egor's games need |
| DX-10 native drivers | the Cirrus driver draws the desktop and DirectDraw through its HAL | mode changes through the driver, overlays, the other chips' drivers (ATI's stops in `EnableDevice`) |

## Principles

1. **One internal driver interface**, shaped like the DDK's: DDHAL-style
   callbacks for DirectDraw, `DrawPrimitives2` for all 3D, an
   `IDsDriver`-style buffer interface for sound. Our software paths, our
   chip drivers and a later native-driver host all plug into it.
2. **Speed over generality, measured.** Compared with Windows 98 we save:
   no Win16 lock and no 16-bit thunks on `Lock`, `Blt`, `Flip`; no
   DDRAW16/DIBENG layer; one DLL per API instead of several; CPU-specific
   blitters, mixers and geometry chosen once at load. Every stage records
   numbers against the reference image in the same QEMU profile
   (`docs/BASELINE.md` style) and, for real speed, on the laptops.
3. **CPU paths:** 486 (x87 maybe absent on SX, integer only for blits and
   mixing), Pentium (x87, U/V pairing, 64-bit FPU copies), MMX (Pentium
   MMX, Crusoe), SSE (Pentium III, Pentium M). The collection has no K6 or
   Athlon, so 3DNow! is optional. **No run-time code generation**: Crusoe's
   code morphing retranslates self-modifying code at a high cost, so the
   rasterizer and shader paths use precompiled specialised functions and
   an interpreter, not a JIT **(our choice; revisit with measurements)**.
4. **Memory:** the Libretto 20CT (20 MB) must still run DirectDraw games.
   DLLs are small, loaded only when a program asks, and share pages
   between processes (the shared arena of PR #35).
5. **Wine for semantics and tests, our code for the engine.** See the
   table at the end.
6. **Clean room** as in [README.md](README.md): no Microsoft or vendor
   driver binary is disassembled; behaviour comes from documentation,
   Wine, and observation of the reference image.

## Stage DX-0: prerequisites in the Win32 layer and kernel (L)

Not DirectX itself, but nothing below works without it. Several items are
already next on the Win32 roadmap.

- **Done (PR 49 and the SEH PR):** threads and synchronisation below,
  with only the program's own code preempted (priorities came with
  DX-1); SEH with RaiseException, RtlUnwind and the
  unhandled-exception filter.
- **Threads** inside a process, preemptive (games run sound and loading
  threads and expect them to run while the main thread renders), with
  `CreateThread`, `ExitThread`, `SuspendThread`/`ResumeThread`,
  priorities, TLS. The cooperative switch between processes can stay for
  now.
- **Synchronisation:** events, mutexes, semaphores, critical sections
  across threads, `WaitForMultipleObjects`, `MsgWaitForMultipleObjects`.
- **Time:** `timeGetTime`, `timeBeginPeriod` (1 ms), `timeSetEvent`
  multimedia timers, `QueryPerformanceCounter`/`Frequency` (RDTSC where
  present and stable, else the PIT; Crusoe's TSC runs at a constant rate
  **(verify)**).
- **SEH** (`__try`/`__except` frames on FS:0, `RaiseException`,
  `UnhandledExceptionFilter`), needed by many games and by the D3D
  front end for bad pointers.
- **Minimal OLE32:** `CoInitialize(Ex)`, `CoUninitialize`,
  `CoCreateInstance`, `CoGetClassObject`, `CoTaskMemAlloc/Free`,
  `CLSIDFromString` and friends, `InprocServer32` lookup in our registry.
  No marshalling, no apartments beyond the bookkeeping.
- **WINMM:** `waveOut*` (games use it directly, and it is DirectSound's
  fallback), `midiOut*` to the OPL3/MPU-401 of the laptops, `joyGetPos(Ex)`,
  `joyGetDevCaps`, `mci*` for CD audio (many games play CD tracks; CD-ROM
  access exists through DOS/MSCDEX) **(scope: CD audio playback on the
  laptops' drives to be confirmed by Egor)**.
- **GDI32/USER32:** 16-, 24- and 32-bit display modes (today 8-bit only),
  `ChangeDisplaySettings` with a real mode change, `EnumDisplaySettings`,
  drawing into any surface format (for `GetDC` on DirectDraw surfaces),
  `WM_ACTIVATEAPP`, `WM_DISPLAYCHANGE`, the window manager stepping aside
  while a program owns the display.
- **Kernel services for drivers:** map physical memory (frame buffer,
  MMIO) into the shared arena; MTRR write-combining for the frame buffer on
  Pentium Pro and later; port I/O for ring 3 drivers (I/O permission bitmap
  per process) or a small VxD per driver; IRQ delivery to a driver;
  contiguous DMA memory for PCI bus masters.
- **DeviceIoControl to VxDs** (`W32_DEVICEIOCONTROL`), already on the
  roadmap; native-driver hosting needs it later, our own VxDs sooner.

Tests: extend W32TEST (threads, events, timers, SEH), a COM test DLL,
WINMM tests with QEMU's wav capture.

Status: WINMM's timers, `waveOut` (Sound Blaster 2.0/Pro/16), mixer,
`midiOut` on the OPL2/OPL3 FM synthesizer and the MPU-401, MIDI streams,
the MCI sequencer for .MID files, `PlaySound` and `mmio` are in (`w32/winmm/`, SNDTEST
with `scripts/wavcheck.py`); KERNEL32's `GetTickCount` counts in 1 ms
steps and `QueryPerformanceCounter` in PIT counts (1193182 Hz). The
joystick (DX-4) and MCI wave audio (DX-3) came later; MCI CD audio is
still a stub.

## Stage DX-1: infrastructure, identity, stubs (S)

**Status:** COM activation is in `OLE32.DLL` (`w32/ole32/com.c`):
`CoInitialize(Ex)` counted per thread (`S_FALSE` again,
`RPC_E_CHANGED_MODE` for the other model), `CoGetClassObject` and
`CoCreateInstance(Ex)` through the class objects the process registered
with `CoRegisterClassObject` and then
`HKCR\CLSID\{...}\InprocServer32`/`InprocHandler32`, `TreatAs`, each
server DLL loaded once per process, `CoFreeUnusedLibraries` with
`DllCanUnloadNow`, `CLSIDFromProgID`/`ProgIDFromCLSID`, a ProgID in
`CLSIDFromString`. Our choices: a thread may use COM once any thread of its
process has called `CoInitialize` (one implicit apartment); the last
`CoUninitialize` frees only the servers that say they can go; there are no
local (EXE) servers. `COMTEST` with its server `COMTDLL.DLL` checks it in
CI (from `C:\COM` on the test run's hard disk, with `DSETUP.DLL` and the
DirectPlay DLLs).

Identity ([files.md](files.md)): the reference image's DirectX files,
versions and registry keys are recorded there. `w32/directx/DIRECTX.INF`
(installed by `DRVINST /S DefaultInstall`) gives `Version` 4.09.00.0904
and `InstalledVersion` (DirectX 9.0c), the component keys and the COM
classes of DDRAW, DSOUND, DPLAYX and DPNET; every DirectX DLL has a
version resource with the same number (`w32/lib/dxver.rc`). `DSETUP.DLL`,
`DPLAYX.DLL`, `DPLAY.DLL` and `DPNET.DLL` are in, without a network.
`COMTEST` creates DirectDraw, DirectSound, DirectPlay and DirectPlay 8
objects by CLSID. Wine's conformance tests for ddraw, dsound, d3d8 and
d3d9 run in CI against a record of how far each gets
([winetest.md](winetest.md), `make winetest`), and
`scripts/winetest-ref.sh` runs them on Windows 98. The call logger
([dxlog.md](dxlog.md), `make dxlog`) logs what a game asks of DirectDraw,
Direct3D, DirectSound and DirectInput on Windows 98 or win98rw.
`SetThreadPriority` and `SetPriorityClass` reach the scheduler (vendor
API 31Dh): when a quantum ends, the ready thread of the highest priority
runs, and one that has not run for 2 s goes first once, so a busy
high-priority thread does not stop the others for good. With these,
DX-1 is done.

- `docs/directx/files.txt`: the file list and versions of the reference
  runtime (directory listing of the reference image), and the registry keys
  DirectX 8.1 creates (exported with REGEDIT from the reference image;
  key names and values are observation, not code).
- Registry: `HKLM\Software\Microsoft\DirectX` (`Version`,
  `InstalledVersion`), `...\DirectDraw`, `...\Direct3D`, `...\DirectSound`,
  `...\DirectPlay`, CLSIDs in `HKCR\CLSID` for every object we provide.
  Installed by DRVINST from an INF in the tree (`tests/drivers` style).
- `DSETUP.DLL` stub: `DirectXSetup` returns success and copies nothing,
  `DirectXSetupGetVersion` returns our version.
- `DPLAYX.DLL`/`DPLAY.DLL`/`DPNET.DLL` stubs: create, lobby "not lobbied",
  no service providers.
- Version resources on all our DirectX DLLs that match what we report.
- **Test harness:** a `DXTEST` framework like GUITEST (checks with
  pass/fail lines on the debug console, screen dumps through the QEMU
  monitor); a build of selected **Wine conformance tests**
  (`dlls/ddraw/tests`, `dlls/dsound/tests`, `dlls/dinput/tests`,
  `dlls/d3d8/tests`, `dlls/d3d9/tests`) with MinGW as separate test EXEs
  (LGPL, not linked into the system), run in CI on win98rw and locally on
  the reference image, recording which checks pass on Windows 98 as the
  expected result; a local-only script that runs a test EXE on the
  reference image in QEMU and collects its log and screenshots.
- A **call logger**: our own wrapper `DDRAW.DLL`/`DSOUND.DLL`/`DINPUT.DLL`
  that logs every call and result and forwards to the real DLL. Run with a
  game on the reference image (locally) it shows exactly what the game
  calls and what Windows 98 answers. This is observation of the interface,
  allowed by CLEANROOM.md.

## Stage DX-2: DirectDraw on the HEL (L) - first priority

**Status:** first part done, see [ddraw.md](ddraw.md): `DDRAW.DLL` with
all interfaces, VBE and 13h modes, video memory surfaces, page flips,
HEL blitters for 486/Pentium/MMX/SSE, palettes, clippers, gamma, `DXTEST`
in CI (with 24 bpp), 16/24/32 bpp GDI desktops with
`ChangeDisplaySettings`, Mode X, Alt+Tab out of exclusive mode, one lock
over all entry points, a first speed comparison with the reference image
([ddraw.md](ddraw.md#against-windows-98)). Left: Wine's tests, overlays,
the cost per flip and per call into the chip, SSE speed on the laptops.

The largest single win: almost every Windows game of 1996 to 2000 needs
DirectDraw, and most 2D games need nothing else from video.

- `DDRAW.DLL`: `DirectDrawCreate(Ex)`, `DirectDrawEnumerate(Ex)A/W`,
  `IDirectDraw` 1/2/4/7, `IDirectDrawSurface` 1 to 7, palettes, clippers,
  gamma control (on the VGA DAC in 8 bpp, emulated otherwise), with the
  object identity and reference counting rules checked by Wine's tests.
- Cooperative levels; exclusive full screen through the kernel's display
  owner API; restoring the desktop on exit or Alt+Tab; lost surfaces.
- Modes from VBE (all 8/16/24/32 bpp modes the BIOS lists) plus VGA mode
  13h and Mode X (320x200, 320x240, 320x400, 360x240 ...), with their own
  `Lock` emulation (a linear system memory surface copied to the planes on
  `Flip`/`Unlock`, as the HEL does).
- Surfaces in video memory (offscreen VRAM after the visible page, a
  simple heap manager like the DDK's `VIDMEM` heaps) and system memory;
  `Lock` returns the frame buffer itself; `Flip` through VBE display start
  (4F07h) with vertical retrace, or a fast copy when the BIOS lacks it.
- HEL blitters: copy, colour fill, source and destination colour keys,
  stretch (nearest), mirror, 8/16/24/32 bpp, with rep movsd / x87 / MMX /
  SSE variants chosen at load.
- `GetDC` through our GDI32 on surface memory.
- Windowed mode: the primary is the desktop, clipper from `HWND`.
- **Tests:** DXTEST pixel checks (mode set, flip chain, blits with colour
  keys, palette animation, Mode X), the Wine ddraw tests that do not need
  3D, a speed test (blits per second, flip rate) compared with the
  reference image on the same QEMU profile.
- **For Egor (86Box, laptops):** DirectX SDK samples (`donut`, `stretch`)
  built from their descriptions or our own equivalents; 2D games he owns,
  for example StarCraft, Diablo, Fallout 1/2, Age of Empires, Heroes of
  Might and Magic III (examples; Egor's list decides).

## Stage DX-3: DirectSound (L)

- `DSOUND.DLL`: `IDirectSound`/`8`, buffers, `IDirectSound3DBuffer/Listener`,
  notifications, capture later; `IKsPropertySet` answers "unsupported".
- **Software mixer**, the HEL: integer fixed point, resampling (linear;
  nearest on the 486), volume in dB converted to linear gain tables, pan,
  frequency changes per buffer, 8/16-bit mono/stereo, mixing ahead of the
  hardware play cursor with a configurable latency; MMX path. 3D sound in
  software (distance attenuation, pan, Doppler as a frequency change; no
  HRTF on these CPUs).
- **Audio drivers** behind an `IDsDriver`-like interface, in order:
  Sound Blaster 16/Pro (QEMU `sb16`, and the SB Pro mode of the ES1879 and
  DS-XG for early testing), WSS/OPL3-SA2 (70CT; QEMU `cs4231a`), ESS
  extended mode (C1X), Intel ICH AC'97 (QEMU `ac97`; U100, tc1100), Yamaha
  DS-XG native with hardware mixing (Z505LE, C1VP, C1MW; real hardware
  only), ALi (Flybook). The same drivers serve WINMM `waveOut`.
- Relationship with the Windows 98 sound VxDs already running under our
  kernel (SB16.VXD): DOS boxes keep using them; for Win32 programs our
  driver takes the card when the first program opens it. Hosting the VxDs'
  own DirectSound interface is part of stage DX-10.
- Null device option for the Libretto 20CT (see hardware.md 2.1).
- **Tests:** QEMU with `-audiodev wav`: play known buffers, compare the
  recorded wave with the expected mix (tolerance for resampling), position
  reporting, notifications at positions; Wine dsound tests; CPU load of
  16 and 32 voices at 22/44 kHz.

Status: `DSOUND.DLL` (`w32/dsound/`) is a private DLL at 6B000000h with
the export ordinals of Windows 98's (DirectX 3 games import
`DirectSoundCreate` as ordinal 1). It has `IDirectSound`/`8`, primary
and secondary buffers, `IDirectSoundNotify`, `IDirectSound3DBuffer` and
`IDirectSound3DListener`, duplicates, `DSSCL_WRITEPRIMARY`, and is
reported as an emulated driver (`DSCAPS_EMULDRIVER`). The HEL mixes in
Q15 fixed point from a dB table, with linear interpolation (nearest on
the 486), into WINMM's DMA ring ahead of the play cursor. The lead is
40 ms and grows by 20 ms after an underrun. It takes the card from
WINMM through `W98RW_Snd*` exports (`w32/winmm/sndapi.c`), and its
mixer runs from WINMM's pump. DSTEST in CI plays looping, mixed,
re-pitched, streamed and one-shot buffers, which `wavcheck.py` finds in
QEMU's recording. Notification events are set through KERNEL32's
`SetEvent`, and a critical section guards the buffers and the mixer
now that threads preempt. WINMM drives Sound Blaster and ESS AudioDrive,
Windows Sound System (AD1848/CS4231, OPL3-SA), AC'97 and Yamaha DS-XG
in its SB legacy mode, so DirectSound plays on all of them. The mixer's
inner loops are kernels picked at load: integer ones for every CPU and
MMX ones (Pentium MMX, Pentium II/III, Crusoe) that give the same bits,
checked by a host test and by DSTEST; with them 16 voices at 22 kHz take
6 % of a Pentium MMX instead of 17 %, and 28 % of the 486 instead of 44 %
(instructions under `-icount`, [dsound.md](dsound.md)). Capture works
as Windows 98 emulates it on `waveIn`: `IDirectSoundCapture`/`8`, capture
buffers with notifications and `IDirectSoundFullDuplex`; WINMM records
on all the chips above (full duplex on AC'97 only), and RECTEST in CI
records a tone fed into QEMU's AC'97. `IKsPropertySet` on the buffers
answers that there are no property sets. MCI `waveaudio` plays .WAV
files (`mciSendString("play x.wav")`, SNDTEST). Still to do: recording
checked on the laptops.

## Stage DX-4: DirectInput and joysticks (M)

- `DINPUT.DLL` (3 to 7) and `DINPUT8.DLL`: keyboard and mouse devices with
  data formats, immediate and buffered data, exclusive/non-exclusive and
  foreground/background, event notification; joystick devices.
- Kernel input queues: scan codes with timestamps from the keyboard
  handler, raw mouse deltas from the INT 33h/PS/2 driver, so DirectInput
  does not depend on window messages; in exclusive mouse mode USER32 hides
  the cursor and stops clipping.
- Joystick: analog game port driver (port 201h timing, 2 to 4 axes,
  4 buttons), calibration in the registry as Windows 98 keeps it, WINMM
  `joyGetPosEx` on the same data, a game controllers page in CONTROL.EXE.
  VJoyD mini-driver hosting belongs to stage DX-10.
- Action mapping (DI8) without its configuration UI first
  (`ConfigureDevices` returns `DIERR_UNSUPPORTED` **(verify what games
  accept)**).
- **Tests:** QEMU `sendkey` and mouse commands driving a DITEST program;
  Wine dinput tests; joystick in 86Box by Egor.

Status (2026-12-01): keyboard and mouse done, see [dinput.md](dinput.md).
`DINPUT.DLL` (6D000000h) and `DINPUT8.DLL` (6D200000h) from `w32/dinput/`
have `IDirectInput` 1/2/7/8 and devices 1/2/7/8 in ANSI and Unicode, data
formats, immediate and buffered data, cooperative levels, event
notification, properties, COM class objects, and DI8 action maps for the
keyboard and mouse semantics (`ConfigureDevices` is `DIERR_UNSUPPORTED`).
The kernel keeps an input queue (vendor API 410h-413h, `kernel/input.c`):
keys from port 60h with their time, and its own PS/2 mouse driver on
IRQ 12 with the IntelliMouse wheel when no DOS mouse driver uses the
port (with one, DINPUT reads INT 33h through USER32). An exclusive mouse
hides the cursor in USER32. DITEST in CI gets its keys and mouse from the
QEMU monitor (`scripts/qemu-input.py`). Joysticks: the kernel reads the
game port (vendor function 414h, the timing decoded by `common/joy.c`,
host test `joytest`), WINMM has `joy*` with the calibration in the
registry as Windows 98 keeps it (`JOYREGHWCONFIG`), DirectInput has a
device for each configured joystick, and CONTROL.EXE a game controllers
page (type, live test, calibration). QEMU has no game port, so CI checks
a configured joystick that is not plugged in; `input.img` is for 86Box
and the laptops. Still to do: the joystick checked in 86Box and on
hardware, Wine's dinput tests once stage DX-1 has the harness.

## Stage DX-5: DirectDraw HAL drivers for the chips (M per chip)

Acceleration for the 2D chips, through the DDHAL-style interface.

Status (2026-12-01): the Cirrus Logic driver works (fills, copies,
source colour keys; GDI and DirectDraw share the blitter), tested in CI
on QEMU's 5446, see [hal.md](hal.md). The kernel services the other chips
need are in (device memory with write combining, interrupts acknowledged
through memory-mapped registers, contiguous memory for bus masters;
KDRVTEST on QEMU's edu device). The Radeon R100 family (Mobility M6 of
the C1MW and the Flybook) has a 2D driver too, tested in CI on QEMU's
Radeon 7000; the Mach64 GT family (Rage Mobility M1 of the C1VP and the
Z505LE) has one, and so have the C&T HiQV chips (65550 of the Libretto
70CT) and the NeoMagic NM2200 (C1X): these three are checked on the
build machine against models of their blitters, and by the start-up
check on the laptops. Still to do: overlays, the hardware cursor, the
checks on the laptops.

1. **Cirrus BitBLT** (QEMU `cirrus-vga`, Libretto 20CT): video-to-video
   blits, fills, transparent blits; the first driver, testable in CI.
2. **C&T HiQV** (Libretto 70CT; 86Box 69000): blits, overlay.
3. **NeoMagic NM2200** (C1X): blits, overlay. Real hardware only.
4. **Mach64 2D** (Rage Mobility M1; 86Box Rage Pro): blits, overlay, the
   base for stage DX-7.
5. **Radeon 2D** (M6): when DX-7 needs it.

Each driver: mode setting from registers where VBE is lacking or slow,
offscreen heap, `Blt`/`BltFast` acceleration, `GetBltStatus`/
`GetFlipStatus`, vertical blank IRQ if the chip has one, overlay for
`UpdateOverlay` (YUY2/UYVY), hardware cursor for GDI. GDI32 uses the same
blitter for its own drawing (scrolling, window moves): a speed gain for
the whole system, not only games.

Tests: the stage DX-2 tests repeated with `EmulationOnly=0` on `-vga
cirrus`; speed comparison HEL against HAL.

## Stage DX-6: Direct3D 2 to 7 runtime with a software device (XL)

Status (2026-12-02): done. The runtime and the software device work, see
[d3d.md](d3d.md). The front end lives in its own `D3DIM.DLL`, which
`DDRAW.DLL` loads on the first Direct3D request (programs without 3D do
not pay for it), instead of inside `DDRAW.DLL`. Mipmaps, `WRAPn`, the W
buffer and the stencil buffer are in, and in the geometry user clip
planes, texture coordinate generation, texture matrices and vertex
blending. 8-bit palettized targets work
with all three devices, and the Ramp device lights in grey. Managed
textures (priorities, `SetLOD`, `PreLoad`, eviction) keep the
rasterizer's texture copies under a memory budget. The specialised
pixel loops do bilinear filtering (MMX in the MMX builds), and opaque
textures on 16-bit targets are copied in the target's format. Against
the reference image's RGB device (d3d.md, "Against Windows 98") texture
fill is 3 to 9 times faster on every profile; small Gouraud triangles
and vertex lighting are still about 1.8 times slower on the Pentiums.

- Front end in `DDRAW.DLL`: `IDirect3D` 1/2/3/7, devices 1/2/3/7,
  execute buffers, viewports, materials, lights, textures, vertex buffers,
  state blocks, `EnumDevices`, `EnumZBufferFormats`,
  `EnumTextureFormats`, `FindDevice`, `ValidateDevice`.
- Core: state tracking, **DP2 command builder** (all APIs end up as DP2),
  the **geometry pipeline** for devices without T&L (transform, lighting
  with up to 8 lights, fog, clipping against the frustum and user planes,
  texture coordinate generation), with x87 and SSE paths; texture manager
  (`DDSCAPS2_TEXTUREMANAGE`, priorities, eviction from video memory).
- **Software rasterizer** as a DP2 provider ("RGB" and "MMX" device):
  perspective-correct textures, bilinear (MMX) and point sampling, Gouraud,
  Z-buffer 16 bits, alpha blending, fog, colour keys, two texture stages;
  span functions specialised for the common state combinations. Ramp mode
  (DX3/5 8-bit games) mapped onto RGB with a palette at the end. Targets:
  correctness reference for tests and playable speed for simple DX5 games
  at 320x240 on the Pentium MMX 266 (C1X) and the Crusoe laptops.
- **Tests:** Wine ddraw/d3d tests (`d3d.c`, `visual.c`), DXTEST 3D scenes
  rendered on the reference image's software device and on ours, compared
  with a per-pixel tolerance.

## Stage DX-7: Direct3D hardware drivers (L per chip)

Status (2026-12-02): not started. It builds on DX-5's Mach64 and Radeon
2D drivers (in review in #102). QEMU's ATI device has no 3D engine, so
there is nothing to test a 3D driver on in CI; the first driver needs
86Box (if its Rage Pro 3D is good enough) or Egor's Z505LE or C1MW. DX-6 and DX-8 already draw through DP2 commands,
so a DP2 provider for a chip serves Direct3D 2 to 9 at once.

DP2 providers for the 3D chips, in order of the core laptops:

1. **ATI Rage Pro / Rage Mobility M1** (Z505LE, C1VP): DX6 DDI, one
   texture unit (multitexture by multipass in the core), 16-bit Z, the
   command FIFO first and bus-master DMA second. Test vehicle: 86Box Rage
   Pro if its 3D is emulated, otherwise the Z505LE by Egor.
2. **ATI Radeon M6** (C1MW, Flybook): DX7 DDI without T&L, 2 or 3 texture
   units, stencil, DOT3, cube maps; MMIO first, the command processor
   later. Real hardware only (Crusoe).
3. Stretch: GeForce4 420 Go (with hardware T&L), Intel 855GM, GMA 950.

Optional before 1: a driver for an emulated 3D chip (3dfx Voodoo or S3
ViRGE in 86Box) to debug the DP2 provider interface in an emulator, if
86Box's emulation of it is good and the documentation is public.

Tests: the stage DX-6 scenes on hardware compared with the software
device; Egor runs DirectX 5 to 7 games of his choice on the Z505LE and
C1MW, with FPS against Windows 98 on the same laptop.

## Stage DX-8: Direct3D 8 and 9 (XL)

Status (2026-12-01): both front ends work, see [d3d8.md](d3d8.md).
`D3D8.DLL` (6F000000h) and `D3D9.DLL` (6F800000h) share a core
(`w32/d3dc/`) that keeps state in Direct3D 9 numbering and draws through
the public `IDirect3DDevice7` of `D3DIM.DLL`, so they use the same DP2
commands, rasterizer and future chip drivers as DX-6/DX-7. All device
methods of both versions, resources in one system memory pool (the
device is never lost), swap chains, state blocks, vertex declarations,
event queries, `AUTOGENMIPMAP`, `StretchRect` and the other surface
copies. Vertex shaders 1.1 (D3D8) and 2.0 (D3D9, with loops and branches)
run in a validating parser and an x87 interpreter (no SSE path yet), at
about 80% of fixed function speed in QEMU. Caps are honest: no hardware
T&L, PS 0, no cube or volume textures. `D3D8TEST` (on `test.img`) and
`D3D9TEST` (on `hd.img`) in CI. Wine's d3d8 and d3d9 stateblock and
visual tests run in CI (#111, [winetest.md](winetest.md)); the device
tests stop at the first cube texture. Still to do: pixel shaders on the
software device, an SSE path for shaders, cube and volume textures,
world matrices above 3 and vertex shader handles in state blocks,
hardware vertex processing with DX-7's drivers, D3DX9 redistributables
and DX8 games on the laptops.

- `D3D8.DLL` and `D3D9.DLL` front ends (adapters, modes, formats, caps,
  devices, swap chains, resources and pools, lost devices and `Reset`,
  state blocks, queries in 9).
- Both on the same DP2 core and providers as DX-6/DX-7. Fixed-function
  vertex processing reuses the DX7 geometry pipeline.
- **Vertex shaders** 1.1 (8) and 2.0 (9) in software: a bytecode
  validator and a fast interpreter (x87 baseline, SSE on PIII/Pentium M),
  then output to the DP2 provider as transformed vertices.
- **Pixel shaders:** only on the software device (slow) and on the GMA 950
  (stretch). Games that require pixel shaders will not run on the core
  laptops; that matches Windows 98 on the same hardware.
- `D3DCAPS8/9` reported honestly from the provider, so games pick their
  DX7-class paths.
- Tests: Wine d3d8/d3d9 tests, D3DX9 DLLs from game redistributables
  loading on our `D3D9.DLL` (locally), DX8 games on the Radeon M6 and Rage
  laptops by Egor.

## Stage DX-9: the rest, on demand (M each)

- **Video playback:** `QUARTZ.DLL` (filter graph with AVI and MPEG-1
  splitters, Cinepak and MPEG-1 decoders, DirectSound renderer, a video
  renderer on DirectDraw overlays) and `AMSTREAM.DLL`; or first Video for
  Windows (`MSVFW32`, `AVIFIL32`, MCI AVI), which many games use instead.
  Indeo is proprietary: out unless a free decoder appears.
- **DirectMusic:** loader and performance playing MIDI-based segments
  through WINMM to OPL3/MPU-401 or through a small software synth on
  Pentium III-class machines; DLS synthesis last.

  Status (2026-12-01): first part done, see [dmusic.md](dmusic.md):
  `DMUSIC.DLL` (ports: the software synthesizer and WINMM's FM and
  MPU-401 outputs, DLS collections), `DMSYNTH.DLL` (DLS 1/2 wavetable
  synthesizer with a built-in GM set, into DirectSound), `DMLOADER.DLL`
  and `DMIME.DLL` (performance, segments from MIDI and segment files,
  sequence, tempo, time signature and sysex tracks, tool graphs,
  notifications, standard audiopaths), checked by DMTEST on `sound.img`.
  Next: bands and styles (DMBAND, DMSTYLE), wave tracks (DSWAVE), COM
  registration in `DIRECTX.INF`, an MMX mixing loop and CPU numbers from
  the laptops.
- **Direct3D retained mode** (`D3DRM.DLL`) on our immediate mode, and
  `D3DXOF.DLL`.
  Status (2026-12-02): done, see [d3drm.md](d3drm.md): Wine's `d3drm`
  and `d3dxof` with our frame movement, drawing through D3DIM, `Tick`,
  devices on surfaces and windows, animations and animation sets (also
  from `.X` files), picking (`Pick`, `RayPick`) and shadows; RMTEST in
  CI. User visuals, progressive meshes and saving are not done.
- Driven by Egor's game list: implement only what a game on it needs.

Status (video, 2026-12-01): Video for Windows first, see
[video.md](video.md). `MSVFW32.DLL` (70000000h: the compression manager
with codec DLLs from `[drivers32]`, DrawDib, our Cinepak, Microsoft
Video 1 and RLE decompressors, bit-exact with FFmpeg's, and MCIWnd),
`AVIFIL32.DLL` (70200000h: AVI files, streams, IGetFrame), `MSACM32.DLL`
(70400000h: PCM conversion, IMA and MS ADPCM decoding) and the MCI
`avivideo` driver `MCIAVI32.DLL` (70600000h) work; `AVITEST` in CI.
`QUARTZ.DLL` (70800000h: the DirectShow filter graph manager over the MCI
devices, RenderFile, the video window, events and seeking) works through
COM, and `AMSTREAM.DLL` (70C00000h: multimedia streams into DirectDraw
surfaces); `QZTEST` in CI. MPEG-1 (2026-12-02): `MPGFILE.DLL` (70A00000h),
an AVIFile file handler for MPEG-1 files with our video and Layer II
decoders, so AVIFile, MCI, QUARTZ and AMSTREAM play `.MPG`; `AVITEST` and
the host test `mpgtest`. The wave mapper (2026-12-02): `waveOutOpen` on
`WAVE_MAPPER` and `PlaySound` with ADPCM convert through MSACM32
(`wodMessage`), checked in `AVITEST`.

## Stage DX-10: hosting native Windows 98 drivers (XL, a decision)

Running the vendors' own Windows 98 drivers instead of, or next to, ours.

| Driver kind | What hosting needs | Value |
|---|---|---|
| Display driver with DirectDraw/Direct3D HAL | A Win16 subsystem able to load a 16-bit display `.DRV` (Win16 loader, KERNEL/GDI/USER entry points it imports), our own DIB engine implementing DIBENG's documented interface, VDD with the mini-VDD interface and VFLATD, the DCI/DD escapes, `ddrawi.h` structures laid out exactly, loading the 32-bit HAL DLL | Every chip with a Windows 98 driver gets 2D and 3D acceleration without our register-level driver; stretch chips (GeForce4 Go, Intel) become reachable |
| Sound VxD with DirectSound HAL | `DSOUND.VXD` services for registration, calling `IDsDriver` in ring 0 from our DSOUND (through DeviceIoControl or a VxD of ours), WINMM 16-bit driver messages | Hardware mixing on DS-XG and other cards without our own driver |
| VJoyD mini-drivers | VJoyD services | Digital joysticks (SideWinder etc.) |

Drivers from vendors, as Microsoft's, are run and observed but not
disassembled (our choice, see README). The display case is by far the
largest piece of work in this whole plan, because Windows 98 display
drivers are 16-bit GDI drivers.

**Decision (Egor, 2026-11-30): start now, in parallel** with stages
DX-2 to DX-7, not after them. Order inside this stage:

1. Win16 loader and the KERNEL/USER/GDI entry points a display `.DRV`
   imports (only those; observed from the driver's import table, which is
   allowed as observation of its interface).
2. VDD (device 0Ah) with the mini-VDD registration interface and VFLATD,
   from the DDK documentation, written as a clean-room specification in
   `docs/cleanroom/` first.
3. Our DIB engine with DIBENG's documented interface; GDI32 draws through
   the hosted driver when one is installed.
4. The DirectDraw escapes and `ddrawi.h` structures, so `DDRAW.DLL` can
   use the vendor HAL (and the vendor's 32-bit HAL DLL).
5. First targets: the Windows 98 driver for QEMU's Cirrus 5446 (testable
   in CI locally, never committed), then the ATI Rage Mobility and Radeon
   M6 drivers on the laptops.

Our own drivers (DX-5, DX-7) remain: they are smaller, faster and needed
where no Windows 98 driver exists. Sound VxD hosting is smaller and can
come earlier if the DS-XG microcode cannot be distributed (then the
Yamaha VxD, which the user installs, does the loading).

**Decision (Egor, 2026-11-30):** the display part starts now, in parallel
with the other stages, with the Cirrus Logic 5446 driver of Windows 98
(`CIRRUSMM.DRV`, mini-VDD `CIRRUS.VXD`) in QEMU `-vga cirrus` as the
first target. The driver files stay local and are never committed.
Specification: [../cleanroom/win16-display.md](../cleanroom/win16-display.md).
Steps:

1. **Win16 host** (`w16/`, `W16HOST.DLL`): NE loader, 32 <-> 16 bit
   calls, the KERNEL entry points display drivers import. Test: the
   hand-made NE DLL `W16TEST.DRV` in CI. Done: the Windows 98 Cirrus
   driver loads and its LibMain runs.
2. **VDD specification** (`docs/cleanroom/vdd.md`): VDD VxD services
   used by mini-VDDs, the mini-VDD dispatch table, the display driver's
   VDD API, VFLATD. Done (VFLATD part follows when a banked chip needs it).
3. **VDD in the kernel** (device 0Ah) with the protected mode API for
   `INT 2Fh` AX=1684h from DPMI clients, loading the mini-VDD named in
   the registry; VFLATD for banked chips. Done: `CIRRUS.VXD` registers
   its dispatch functions, `FRAMEBUF.DRV` reads the display configuration.
4. **DIB engine** (`DIBENG` built into W16HOST): `CreateDIBPDevice`,
   BitBlt, Output, ExtTextOut/StrBlt with GDI32's fonts, palettes,
   cursors, colour info, on 8, 16, 24 and 32 bpp. Done: device
   creation, colour info, pens and brushes, BitBlt with every ROP3,
   Output, pixels, DibToDevice, palettes (W16TEST checks them on a
   memory DIB), text (`ExtTextOut`, `ExtTextOutExt` with the driver's
   colour expansion callbacks), `StretchBlt` and `StretchDIBits`, the
   software cursor with exclusion (`DIB_SetCursorExt`, `DIB_MoveCursorExt`,
   `DIB_CheckCursorExt`, `DIB_BeginAccess`/`DIB_EndAccess`).
5. **Enable**: GDI32 calls the driver's `Enable` (inquire, then enable)
   and draws through `BitBlt`/`Output`/`ExtTextOut` of the driver as a
   display provider; mode changes, `Disable` for full screen DOS boxes.
   Done for `CIRRUSMM.DRV`: the driver sets the mode; solid fills, screen
   to screen copies and text go to its blitter, the rest GDI32 draws into
   the frame buffer.
6. **DirectDraw**: the DCI/DirectDraw escapes, `ddrawi.h` structures laid
   out exactly, the 32-bit HAL DLL (`CIRRUSMM.DLL`) behind our DDRAW.
   Specification: [../cleanroom/ddhal.md](../cleanroom/ddhal.md). Done:
   GDI32's `ExtEscape` goes to the driver's `Control`, W16HOST has the
   16-bit DirectDraw functions (`DDHAL_SetInfo`, `DDHAL_VidMemAlloc`/
   `Free`), KERNEL32 has `MapSL`/`MapLS`; DDRAW's `native.c` is a
   `struct dd_driver` over the driver's tables (blits, locks, vertical
   blank in video memory; the HEL does the rest). With `CIRRUSMM.DRV`
   `CIRRUSMM.DLL` blits DirectDraw surfaces and `DXTEST /T` passes. CI:
   W16TEST checks the escapes with `W16TEST.DRV`, `HALTEST /T` the HAL
   path with the hand-made screen driver `W16DISP.DRV` and `W16THAL.DLL`.
   Open: mode changes through the driver (until then the HAL is off
   outside the desktop's mode), the driver's CreateSurface, overlays.
7. Other chips' Windows 98 drivers (C&T, NeoMagic, ATI Rage, S3 in 86Box)
   as Egor tests them. In progress: CONFIGMG has the PCI display devnode
   and the 16-bit protected mode API ([../cleanroom/configmg.md](../cleanroom/configmg.md)),
   W16HOST has USER `LoadString`. The ATI Rage Pro driver (`ATIR3.DRV`,
   86Box) loads, answers `Enable(InquireInfo)` and fills its registry
   `INFO` key, but `EnableDevice` still fails with its error code 1Eh
   (its `INFO\Linear` is 0, cause open). Windows 98 ships drivers for the
   Cirrus 7548 (`CIRRUSMM.DRV`) and the C&T 65550 (`CHIPS.DRV`); the
   NeoMagic NM2200 and the Rage Mobility M1 need the vendors' drivers
   (`NMGC5.DRV`; ATI's `ATI2DRAE.DRV` with its `ATI2I9AE.DLL`). For ATI's
   driver W16HOST has CallProc32W, GetVersionEx, DOS3Call and LoadLibrary
   next to the caller, and the kernel VMM's LDT selector services; on
   86Box's Rage Pro it gets as far as its DLL's chip detection, which
   refuses. The hardware check for the laptops: [../TESTING.md](../TESTING.md).

## Order and dependencies

```
DX-0 (threads, sync, timers, SEH, OLE32, WINMM, GDI modes, kernel services)
  |
DX-1 (identity, stubs, test harness, call logger)
  |
  +-- DX-2 DirectDraw HEL ----+-- DX-5 2D HAL drivers --+
  |                           |                         |
  +-- DX-3 DirectSound        +-- DX-6 Direct3D 2-7 ----+-- DX-7 3D drivers -- DX-8 D3D 8/9
  |                                                     
  +-- DX-4 DirectInput                                  DX-9 on demand, DX-10 decision
```

DX-2, DX-3 and DX-4 are independent and can run in parallel threads once
DX-0 and DX-1 are in. DX-10 (native driver hosting) runs in parallel from
the start; it needs DeviceIoControl and the Win16 loader, not DX-1.

## What comes from Wine

| Component | Wine source | What we take | What we write |
|---|---|---|---|
| DirectDraw | `dlls/ddraw` | Object/interface relationships, version differences, error codes, parameter validation (as reference, adapting code where it fits) | Surface/heap manager, HEL, drivers (Wine's back end is wined3d over OpenGL) |
| Direct3D 2 to 7 | `dlls/ddraw` (d3d parts), `dlls/wined3d` | Execute buffer parsing, state semantics, FVF handling as reference | DP2 core, geometry pipeline, software rasterizer, drivers |
| Direct3D 8/9 | `dlls/d3d8`, `dlls/d3d9`, `dlls/wined3d` (shader parsing) | Front-end semantics, shader bytecode parsing (`wined3d/shader_sm1.c` style) | Core, software vertex shader interpreter |
| DirectSound | `dlls/dsound` | Buffer logic, cursors, mixer structure, 3D math, resampler design | Our drivers instead of mmdevapi, MMX/integer mixing for our CPUs |
| DirectInput | `dlls/dinput` | Data format translation, device object enumeration, action mapping logic | Back end on our kernel input queues and joystick driver |
| DirectPlay | `dlls/dplayx`, `dlls/dpnet` | Nothing beyond the interface definitions | Stubs |
| DirectMusic | `dlls/dm*`, `dlls/dswave` | Loader, file formats (RIFF chunks), performance as base | Output through WINMM/OPL, light synth |
| DirectShow | `dlls/quartz`, `dlls/amstream`, `dlls/strmbase` | Filter graph manager, base classes | Decoders (Wine uses GStreamer) |
| Retained mode | `dlls/d3drm`, `dlls/d3dxof` | Most of it | Glue to our immediate mode |
| Headers | `include/` (Wine), mingw-w64 | `ddraw.h`, `d3d*.h`, `dsound.h`, `dinput.h`, `ddrawi.h`, `d3dhal.h` if present **(verify which DDK headers mingw-w64/Wine have)** | Missing DDK headers written from the DDK documentation |
| Tests | `dlls/*/tests` | The conformance tests, built as separate EXEs | DXTEST pixel/sound tests, speed tests |

Wine is LGPL-2.1-or-later; adapted code goes into our GPL-2.0-or-later
tree with its copyright notices kept, as README.md already says for
reused code.

## Open questions for Egor

1. (Answered 2026-11-30: native driver hosting starts now, in parallel.)
2. The game list per stage: which games he owns and wants first; they
   become the manual checks of each stage.
3. CD audio (MCI CDAudio) in scope? Many games of the period play their
   music from CD tracks.
4. The null sound device on the Libretto 20CT: wanted?
