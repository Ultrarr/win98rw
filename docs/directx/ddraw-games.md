# DirectDraw features used by games

Which parts of DirectDraw the tested games use, and how far each one runs
on win98rw. The table is the starting point for the game checks of stage B
and for finding games that exercise a particular feature (colour keys,
overlays, gamma). How far each game got and what it needed from us is in
[GAMES.md](../GAMES.md); this page is only about DirectDraw.

## How the table was made

Two sources, both from the program's side only:

- **Call logs.** The [call logger](dxlog.md) sat between the game and our
  `DDRAW.DLL` on win98rw (QEMU, Pentium MMX, 64 MiB, `-vga cirrus`, no HAL,
  `W98RW_PCSPK=0`). A log holds every DirectDraw call of the scenes listed
  in the table, with its arguments and result.
  [`tools/dxlog/summary.py`](../../tools/dxlog/summary.py) turns a log into
  the counts below. A log shows what the game did with the caps our HEL
  reported. With a HAL that reports video memory, overlays or gamma the same
  game may take another path.
- **The executable's imports and data.** Which DirectDraw functions a
  module imports, or names for `GetProcAddress`. Interface IDs found in the
  data only show that the module was linked with them. Many games link all of
  `dxguid.lib`, so an ID does not prove that the game asks for it.

The logs, the summaries and the scripts that drove the games are kept with
the project's shared files, not in the repository (the games are not ours).

## Games with a call log

| Game | Scenes logged | Interfaces | Cooperative level | Modes | Surfaces | How a frame reaches the screen | Colour keys | Other |
|---|---|---|---|---|---|---|---|---|
| Need for Speed II SE (`NFS2SEN.EXE`) | intro, menu, a race | DirectDraw 2, Surface 1 | full screen, exclusive, Mode X allowed | 640x480x16 (menu), 640x480x8 (race) | primary flip chain with one back buffer, created with `DDSCAPS_SYSTEMMEMORY` | menu: Lock of the back buffer, Flip(WAIT); race: Lock/Unlock of the primary, about 20 per frame, no Flip | `SetColorKey(SRCBLT)` on the primary chain; no keyed copy | IsLost before each Flip, FlipToGDISurface, 8-bit palette |
| Need for Speed III (`nfs3.exe`, software) | intro, menu, a race | DirectDraw 2, Surface 2 and 3 | full screen, exclusive | 640x480x16 | primary only (the second time with `DDSCAPS_VIDEOMEMORY`) | Lock/Unlock of the primary | none | GetAvailableVidMem, GetCaps, EnumDisplayModes |
| Quake II 3.24 (`ref_soft.dll`) | the time demo | DirectDraw 1 | full screen, exclusive | 640x480x8 | primary flip chain, one 640x480 system memory surface | BltFast(WAIT) from system memory to the primary; the flip chain is never flipped | none | palette, 126 SetEntries |
| Jazz Jackrabbit 2 1.23 | menus, the first level | DirectDraw 2, Surface 1; asks for Direct3D 2 at start | full screen, exclusive, reboot allowed | 640x480x8 | primary flip chain, one 640x480x8 system memory surface | Blt(WAIT) from system memory to the back buffer, Flip(WAIT) | none | WaitForVerticalBlank(BEGIN) about 7 and IsLost about 10 times per frame; GetAvailableVidMem |
| Age of Wonders | the main menu | DirectDraw 2, Surface 1 and 2 | full screen, exclusive, Mode X allowed, reboot allowed, no window changes | 640x480x16 (5-6-5) | primary only, one 640x480x16 system memory surface | the CPU copies its own surface into the locked primary | none | WaitForVerticalBlank(BEGIN) once per frame |
| Dungeon Keeper (`KEEPER95.EXE`) | intro movies, the main menu | DirectDraw 1 | full screen, exclusive, Mode X allowed; normal between parts | 640x480x8, 320x200x8 | primary (alone and as a flip chain), 640x480, 320x200 and 52x40 system memory surfaces | BltFast(WAIT) from system memory to the primary or back buffer; Flip(WAIT) in 320x200 | source key `{FF-FF}` on two 52x40 surfaces; BltFast with `SRCCOLORKEY` between system memory surfaces | colour fills with Blt; GetVerticalBlankStatus polled |
| Fallout 1.2 (`FALLOUTW.EXE`) | intro movies, the main menu | DirectDraw 1 | full screen, exclusive | 640x480x8 | primary, six 432x320x8 system memory surfaces | Blt without flags from system memory to the primary; Lock of the primary for the menu | none | 19,260 palette SetEntries (fades) |
| X-COM UFO Defense (Windows 95) | the menus, the globe, an interception, a landing and two turns of a ground assault | DirectDraw 1 | full screen, exclusive, Mode X allowed | 320x200x8 | primary flip chain | Lock of the back buffer, Flip without `DDFLIP_WAIT` | none | one palette |
| Carmageddon (`CARM95.EXE`) | menus up to the race selection | DirectDraw 1 | full screen, exclusive, Mode X allowed, reboot allowed | 320x200x8 | primary flip chain with `DDSCAPS_SYSTEMMEMORY`; the back buffer is found with EnumAttachedSurfaces, so its Locks are not in the log | the CPU draws the back buffer, Flip(WAIT) | none | IsLost, 42,000 palette SetEntries; needs a sound card, or DirectSoundCreate fails and the game reports a DirectDraw error |
| Half-Life 1.0 (`hl.exe -soft`) | the main menu; on 86Box with the disc's audio tracks a new game, the tram ride (B06) | DirectDraw 1, 2 and 4, Surface 3 and 4 (probes) | normal for probing, then full screen, exclusive, reboot allowed | 640x480x16 (set twice), 320x240x16 in the game | none in the menu; in the game a primary flip chain with one back buffer and a 320x240 system memory surface | the menu is drawn with GDI; in the game Lock(WAIT) of the system memory surface, BltFast(WAIT) into the back buffer, Flip(WAIT) | none | FlipToGDISurface with no primary; SetCooperativeLevel(NULL, exclusive) fails with `E_INVALIDARG`, as on Windows 98 |
| Worms Armageddon 3.6 (`WA.EXE`, Team17's `DirectX2D.dll`) | the menus, a quick CPU match | DirectDraw 1 and 2 | full screen, exclusive; then a second object with no window changes for the match | 640x480x8 | primary flip chain (the match's with `DDSCAPS_3DDEVICE`), some 1,200 small offscreen surfaces, part of them asked for in video memory | BltFast(WAIT) into the back buffer from video memory and offscreen surfaces, with and without `SRCCOLORKEY`; Flip(WAIT) mostly with a target override | `SetColorKey(SRCBLT)` `{0-0}`; BltFast `SRCCOLORKEY` | colour fills; GetBltStatus polled; 188 video memory surfaces fail with `DDERR_OUTOFVIDEOMEMORY` and the game asks again without the flag |
| Diablo 1.08 | the menus, a new hero in Tristram | DirectDraw 1 | full screen, exclusive, reboot allowed | 640x480x8 | primary only | Lock of the primary (`WAIT`, `WAIT\|WRITEONLY`) | none | IsLost per Lock, WaitForVerticalBlank, GetVerticalBlankStatus |
| MechWarrior 2: Mercenaries (`MERCSWIN.EXE`) | the menus, Instant Action in the 320x200 sim | DirectDraw 1 | full screen, exclusive, Mode X allowed | 640x480x8 (menus), 320x200x8 (sim) | primary flip chain | colour fill and Lock of the back buffer, Flip(WAIT) | none | IsLost three times a frame |

No call in these logs failed, apart from Half-Life's probe and Worms'
video memory requests above. Jazz 2
asked for Direct3D 2 and got it after the logger fix described
[below](#the-logger-and-direct3d). None of the thirteen used a clipper, an overlay, gamma or colour controls, GetDC on a surface,
a destination colour key or a key range, and only Worms copies between
video memory surfaces.

## Games without a call log yet

What is known from earlier runs and from the executables.

| Game | DX | What is known | Status ([GAMES.md](../GAMES.md)) |
|---|---|---|---|
| Dune Runner (Windows) | 5 | Logged (B05): intro and menus are exclusive 640x480x8 with a flip chain, a system memory buffer, `Blt` and `Flip(WAIT)`; `IsLost` is polled in a loop. Before a race it enumerates the modes again. Without a 320x240x8 mode (the VBE desktop in QEMU) it releases its surfaces, returns to `DDSCL_NORMAL` and draws the race in a window with a DIB section and `BitBlt`, no DirectDraw. SE with `CIRRUSMM.DRV` lists 320x240 and races full screen; so does win98rw on that driver with its HAL (#496) | menus, a race |
| Parkan | 3–5 | `NGI32.DLL` loads DirectDraw by name (`DirectDrawCreate`, `DirectDrawEnumerate`) | intro and cockpit (86Box, CD audio check) |
| GTA 1 (Windows) | 3 | SciTech MGL: WinDirect through Win16, DirectDraw for the modes | menu and game |
| Carmageddon 2 (software) | 6 | GOG copy: DirectDraw 640x480x8, DirectSound; the keyboard through DirectInput `GetDeviceState`, several times a frame, so a key held less than a frame is missed in a race. The CD version does not start (SafeDisc 1) | intro, menus, a race |

## What the table says

- **Everything is drawn by the CPU.** Every logged game draws into system
  memory or into a locked primary or back buffer. The driver sees display
  modes, Lock, Flip, colour fills and copies from system memory. Hardware
  copies between video memory surfaces were not used by any of them in our
  HEL configuration.
- **Colour keys are source keys only.** Dungeon Keeper and Worms copy with
  a source key, Worms also from video memory into the back buffer. Need for Speed II SE sets a
  source key on its primary chain but never copies with it. No game here
  uses a destination key, a key range or both keys at once.
  [A03](../plan/games.md#a-directdraw-and-gdi) remains covered by synthetic probes.
- **Overlays, gamma, colour controls and clippers are unused** in these
  scenes. Both Need for Speed executables contain the string `YUY2`, but
  neither creates an overlay when a HAL offers one ([B09](../plan/games.md#b-games), below).
- **Modes:** 640x480 in 8 and 16 bits, and 320x200x8 (Dungeon Keeper's
  movies, X-COM, Carmageddon, MechWarrior 2). Six of the thirteen pass
  `DDSCL_ALLOWMODEX`.
- **Busy waiting.** Jazz 2 calls WaitForVerticalBlank(BEGIN) about seven
  times and IsLost about ten times per frame, 350,000 and 540,000 calls in
  three minutes. Dungeon Keeper polls GetVerticalBlankStatus. The cost of
  these calls counts on a slow machine.
- **Unusual requests that work:** a primary flip chain with
  `DDSCAPS_SYSTEMMEMORY` (Need for Speed II SE), a second primary with
  `DDSCAPS_VIDEOMEMORY` (Need for Speed III), a flip chain that is never
  flipped (Quake II).

## Windows 98 SE side by side

The same scenes were logged on Windows 98 SE (QuickInstall micro ISO, the
same QEMU profile, Windows 98's own Cirrus Logic driver with its HAL), with
the logger in front of the system's `DDRAW.DLL`. Eleven games were
compared. Their logs hold the same calls with the same flags, surface
descriptions and results, in the same order, and only the counts differ
with the length of the run, apart from these differences:

| Game | Windows 98 SE | win98rw | What it means |
|---|---|---|---|
| Age of Wonders | 16-bit mode and surfaces are 5-5-5 (`7c00/3e0/1f`) | 5-6-5 (`f800/7e0/1f`) | the pixel format comes from the display driver (Cirrus in Windows 98, VBE here); the game follows the primary's format either way |
| X-COM UFO Defense | every second Flip without `DDFLIP_WAIT` fails with `DDERR_WASSTILLDRAWING` (437 of 875); the game tries again | every Flip succeeded until 16 December 2026; from then until 17 December the flip was taken as done after 20 ms or a Lock of the back buffer, so X-COM, flipping about every 70 ms, was never refused | Windows 98's driver refuses the first Flip(0) after every accepted flip. Ours does too now: 218,159 of 436,319 refused, each followed by a successful retry ([page flips](ddraw.md#page-flips)) |
| Half-Life 1.0 | FlipToGDISurface with no primary surface returns `DDERR_NOTFOUND` | returned `DD_OK` until 16 December 2026; `DDERR_NOTFOUND` now | fixed with [page flips](ddraw.md#page-flips) |
| Half-Life 1.0, the tram ride (86Box `p2bls`, Pentium II 300, 128 MiB, Rage Pro PCI, B06) | the same calls, flags and results as win98rw; 13,538 flips in 272 s, 49.7 a second, on SE's Rage Pro driver | 7,792 flips in 169 s, 46.1 a second, on VBE (over the same stretch of the ride [both are equally fast](../GAMES.md#half-life-against-windows-98-se) now); `Lock` gave `DDSD_LPSURFACE` in `dwFlags` (`180fh` against SE's `100fh`) until 18 December 2026 | the flag is fixed ([against Windows 98](ddraw.md#against-windows-98)). The game's CD check and music need the audio tracks: both systems play track 3 from 32:09:29 at the start of the ride |
| Jazz Jackrabbit 2 | 57 frames per second, about 6 WaitForVerticalBlank and 3.6 IsLost per frame; most of the frame time is the Blt from system memory into the back buffer in video memory | 291 frames per second, about 7 WaitForVerticalBlank and 10 IsLost per frame | with the HAL the back buffer sits in video memory, and QEMU's Cirrus copy into it is slow; the game polls more when frames are faster |
| Worms Armageddon | SetCooperativeLevel(exclusive) for the match's window, on the object that the menus had set exclusive for another window, fails with `DDERR_HWNDALREADYSET`; the game goes on. All video memory surfaces fit in the Cirrus card's 4 MiB | returned `DD_OK` until 16 December 2026, `DDERR_HWNDALREADYSET` now; 188 video memory surfaces fail with `DDERR_OUTOFVIDEOMEMORY` and are made again without the flag | the first was a real difference in our DirectDraw, fixed in [#447](ddraw.md#against-windows-98); the second is the HEL's smaller video memory |
| Carmageddon | not compared: the reference install has no sound driver, so the game stops after DirectDrawCreate, as it does here without a card | | |
| Need for Speed III | only the start-up probe is logged | the whole game | the game draws from a DLL it loads later (its EnumDisplayModes callback is at 60002480h). Windows 98 binds such a DLL's import of `DDRAW.DLL` to the system's module, which the logger has loaded, so its calls go past the logger; confirmed with 3DMark2000 ([below](#a-direct3d-7-scene-3dmark2000)). With the import renamed the logs match ([on the Rage Pro](#need-for-speed-ii-se-and-iii-on-the-rage-pro-pci)) |

## Need for Speed II SE and III on the Rage Pro PCI

Plan item B09. Both games ran on 86Box's Soltek SL-56A5 (Mobile Pentium
MMX 266, 64 MiB, Rage Pro PCI 1002:4750 with 4 MiB, no sound card, an
empty ATAPI CD-ROM drive). Windows 98 SE (QuickInstall micro, DX 8.1)
installed its own ATIR3 driver on the first boot. win98rw (main at
9b672a7, the Pentium MMX build) got the same 15 ATIR3 files through
`DRVINST C:\DRV\DXATI.INF PCI\VEN_1002&DEV_4750` and started with
`W98RW_PCSPK=0`, `W98RW_VIDEO=640x480x8`, `W98RW_DDHAL=1`,
`W98RW_DISPLAY=C:\WINDOWS\SYSTEM\ATIR3.DRV` and `ATIR3.VXD` on the
`W98RW` line. The kernel log named `atir3d32.dll` as the HAL of the
display driver. The games came from the same installed folders on both
disks, with the [logger](dxlog.md) in front of DirectDraw.

| | Windows 98 SE | win98rw |
|---|---|---|
| NFS II SE scenes | intro, menu, a race, pause menu, exit to Windows | the same |
| NFS II SE calls | 952,817 | 543,717 (a shorter race) |
| NFS III scenes | menu, a race, pause menu, exit to Windows | the same |
| NFS III calls (both logs) | 36,617 | 36,253 |

The calls, flags, surface descriptions and results are the same on both
systems apart from the counts. The points the plan asked for:

- **Memory placement.** NFS II SE asks for a primary flip chain with
  `DDSCAPS_SYSTEMMEMORY` (caps `a18h`). Both systems give a primary at
  the start of the frame buffer and the back buffer in system memory
  (caps `81ch`), in the 16-bit menu and the 8-bit race alike. NFS III
  makes a `VIDEOMEMORY` primary only (caps `1000c200h`, local video
  memory) and draws into it with Lock. Its `GetCaps` driver result is
  the same on both: caps `14c07dc1h`, caps2 `8102dh`, colour key caps
  `3a3d1h`, FX caps `2ac0000h`, 3AFF00h bytes of video memory, all
  free, and so is `GetAvailableVidMem`. The HEL result keeps the known
  [difference](../cleanroom/ati-base.md#active-hel-caps) (`F4C08241h`
  and FX `3FCE3h` on SE, `F4408240h` and `3FCC0h` here); neither game
  acts on it.
- **Primary ownership.** Every Lock of the primary returned the first
  byte of the frame buffer: `C6E5C000h` (NFS II SE) and `C6E62000h`
  (NFS III) on SE, the linear address `F0000000h` on win98rw.
  `FlipToGDISurface` is called four times on both, before each mode
  change and at exit.
- **YUY2.** Neither game creates an overlay or a FourCC surface on
  either system, so the Rage Pro's YUY2 overlay is not used. NFS III's
  movies set 320x240x16 once on both.
- **The late DLL load in III.** `NFS3.EXE` itself only probes DirectDraw
  (a normal-mode primary, then Release). The renderer chosen in the
  registry (`Thrash Driver=softtri`) is `SOFTTRIA.DLL`, loaded after
  the start, and it does all the drawing. To log it on SE, its import
  of `DDRAW.dll` was renamed to `DDLOG.dll` in a copy of the DLL and
  the logger was put next to it under that name as well; see
  [dxlog.md](dxlog.md#building-and-using-it). On SE the renderer's
  calls then went to `DXLOG2.TXT` (a short second load of the logger
  at the start takes `DXLOG1.TXT`). On win98rw the renamed copy got the
  logger in `DDRAW.DLL` as its "real" DLL (`LoadLibrary` with a full path
  then gave back a loaded module of the same name), so the calls are in `DXLOG.TXT`. The installed registry picks
  the software renderer; `D3DA.DLL`, the Direct3D renderer, was not
  selected and did not run.

Three differences that these runs showed are gone: win98rw's pointer
follows a [PS/2 mouse](../testing/input.md) without a DOS driver,
`LoadLibrary` with a full path loads that very file even when a module of
the same base name is in memory, and a second `CreateFile` for writing of
a file held open with `FILE_SHARE_READ` is refused (error 32). The logger
keeps its copies apart with a named mutex per file.

## Need for Speed Porsche 3.0 on QEMU

On the [B13 installation](../GAMES.md#other-startup-failures), log
`PORSCHE.EXE` with DXLOG in the game directory. The game loads
`DRIVERS\DX7Z.DLL`. On standard VGA, `DirectDrawEnumerateExA` with
flags 1 and 4 and `IDirectDraw4::GetDeviceIdentifier` with flags
0 and 1 all return S_OK. It asks `IDirectDraw4::GetCaps` for the
driver caps alone. The result is S_OK, `dwCaps=F4408240h`, no
`DDCAPS_3D`, with FB5000h video bytes total and free. It releases
the interfaces and reports the initialisation error. There is no
failed graphics HRESULT in this log.

Repeat with the experimental software device (`W98RW_D3DHAL=1`).
The driver now reports F4408241h. The game selects 640x480x16
and `IDirect3D7::CreateDevice` succeeds twice for the HAL device.
The first failed call is `IDirectDrawGammaControl::GetGammaRamp`
(flags 0, 80070057h). Drawing continues, including successful
`DrawIndexedPrimitive` calls and a visible Porsche splash.
Late in the log `BeginScene` returns 887601C2h and `EndScene`
returns 887602F9h. The process faults reading address zero at
004DF01Eh. Separate logs cannot order these calls against the
exception. The proxy also hides the private `W98RW_DDSurfaceLcl`
export. With the same software HAL and no proxy or tracing,
the game again faulted at 004DF01Eh reading address zero.
The failure does not require DXLOG. A [matched PMMX retest](../GAMES.md#porsche-save-template-on-vfat)
reproduced the crash on SE and isolated it to the spelling of a
save template on the imported disk.

## A Direct3D 7 scene: 3DMark2000

B06 asked for a scene with confirmed DirectX 7 calls. 3DMark2000 (build
1.1, its demo mode) uses `DirectDrawCreateEx`, `IDirectDraw7`,
`IDirect3D7` (`EnumDevices`, `EnumZBufferFormats`, `CreateDevice` for the
HAL device, `CreateVertexBuffer`), `IDirect3DDevice7` (texture stage
states, `DrawIndexedPrimitiveVB`, lights, materials, `ValidateDevice`,
`PreLoad`) and `IDirect3DVertexBuffer7`. Both systems ran it on the same
86Box profile as Half-Life (Rage Pro PCI): SE on the Rage Pro driver's
HAL, win98rw with `W98RW_D3DHAL=1` (the software device behind the HAL
interface). The demo sets 640x480x16 with a flip chain marked
`DDSCAPS_3DDEVICE` and a 16-bit Z buffer and creates about 400 mipmapped
textures.

The two logs make the same calls with the same flags in the same order;
the differences come from the devices:

| | Windows 98 SE | win98rw |
|---|---|---|
| primary at 640x480x16 | 5-5-5 (Rage Pro driver) | 5-6-5 (VBE) |
| `CreateDevice` on the desktop's primary, `DDSCL_NORMAL` | fails (`8876023Ch`) on the 8 bpp desktop | succeeds; the software device draws at any depth |
| 32-bit RGB textures | 24-bit 8-8-8, the Rage Pro's format | 32-bit 8-8-8-8 |
| mipmap chains | down to 8x8 | down to 1x1 |
| `ValidateDevice` | 740 of 1,713 fail (`D3DERR_UNSUPPORTEDCOLORARG`, `...ALPHAOPERATION`, `...ALPHAARG`): the Rage Pro's single texture stage | all succeed |
| `PreLoad`, `DrawIndexedPrimitiveVB` | 349 fail with `D3DERR_OUTOFVIDEOMEMORY` (the card's video memory) | all succeed |
| frames, with the logger | 628 flips in 181 s, 3.5 a second (hardware) | 51 flips in 188 s, 0.27 a second (software rendering on a 300 MHz Pentium II) |

On SE the demo's calls come from `grphmfc.dll`, which 3DMark loads after
the logger: its import of `DDRAW.DLL` goes to the system's module, as
suspected for Need for Speed III above. To log it, the import name in a
copy of `grphmfc.dll` is changed to another 9-letter name and the logger
is put there under that name (the helper repository's B06 notes).
win98rw binds the import to the logger in the game's folder.

## Cost of the calls games make

[`dev-scripts/ddcost`](../../dev-scripts/ddcost/README.md) times the calls,
flags, sizes and kinds of memory that the logs above hold most of, on both
systems with the same profile (QEMU 8.2 `pentium,mmx=on` 64 MiB, `-vga cirrus`,
`-icount shift=3,sleep=off`, 26 December 2026). Windows 98 SE runs with its
Cirrus driver. win98rw runs with the same driver files before and after the
changes of that day, and on its own chip driver. Microseconds a call, 640x480,
8 bpp where nothing else is said:

| Call | Windows 98 SE | the same driver, before | the same driver, now | our chip driver, now |
|---|---|---|---|---|
| IsLost | 0.8 | 1.3 | 0.5 | 0.5 |
| GetSurfaceDesc | 1.7 | 2.2 | 1.9 | 1.9 |
| GetPixelFormat | 0.9 | 1.3 | 0.6 | 0.6 |
| GetVerticalBlankStatus | 1.5 | 1.7 | 1.7 | 1.6 |
| Lock+Unlock primary | 7.8 | 642 | 45.0 | 5.5 |
| Lock+Unlock back | 7.7 | 6.2 | 6.0 | 5.1 |
| Lock+Unlock system | 6.3 | 5.3 | 5.1 | 4.8 |
| BltFast system to primary screen | 1,879 | 1,570 | 895 | 854 |
| BltFast system to primary 64x64 | 39.9 | 59.9 | 28.1 | 25.2 |
| BltFast system to back screen | 1,880 | 934 | 856 | 854 |
| BltFast system to system 64x64 | 35.9 | 56.0 | 22.9 | 22.9 |
| BltFast system to system 64x32 | 22.1 | 32.5 | 14.7 | 14.7 |
| BltFast system to system 8x8 | 9.0 | 12.0 | 6.8 | 6.8 |
| BltFast system to system 2x64 | 11.3 | 34.0 | 12.7 | 12.7 |
| BltFast keyed system to system 64x64 | 65.8 | 61.8 | 51.7 | 51.7 |
| BltFast keyed system to system 13x17 | 13.5 | 23.8 | 10.6 | 10.6 |
| BltFast keyed system to back 64x64 | 215 | 268 | 212 | 210 |
| BltFast keyed system to back 32x32 | 67.5 | 78.2 | 63.0 | 61.0 |
| BltFast video to back 64x32 ([since](#a-frame-of-worms-armageddon)) | 6.2 | 8.9 | 6.0 | 8.3 |
| BltFast keyed video to back 64x32 (the same) | 6.5 | 9.6 | 6.6 | 8.8 |
| Blt system to back twice the size, screen | 1,313 | 1,027 | 1,031 | 1,029 |
| Blt system to back 4/3 the size, screen | 2,644 | 23,319 | 5,153 | 5,150 |
| Blt COLORFILL back screen | 7.0 | 7.6 | 7.2 | 7.8 |
| Blt COLORFILL system 10x11 | 8.8 | 12.3 | 5.8 | 5.8 |
| Flip WAIT | 9.8 | 8.0 | 8.0 | 8.9 |
| SetEntries 256 | 128 | 125 | 105 | 94.1 |
| SetEntries 16 | 32.2 | 40.8 | 20.4 | 9.6 |
| SetPalette | 148 | 199 | 166 | 43.2 |
| SetColorKey | 2.0 | 3.1 | 2.7 | 2.5 |
| GetDC+ReleaseDC back | 350 | 707 | 110 | 68.9 |
| CreateSurface+Release system screen | 165 | 137 | 137 | 136 |
| BltFast system to back screen, 16 bpp | 3,723 | 1,856 | 1,701 | 1,699 |
| BltFast system to system 64x64, 16 bpp | 60.6 | 68.4 | 34.2 | 34.2 |
| BltFast system to system 2x64, 16 bpp | 11.5 | 33.6 | 10.7 | 10.7 |
| BltFast keyed system to system 64x64, 16 bpp | 289 | 111 | 92.7 | 92.7 |
| BltFast keyed system to back 64x64, 16 bpp | 293 | 399 | 306 | 304 |
| Blt system to back 4/3 the size, screen, 16 bpp | 2,702 | 20,884 | 6,878 | 6,876 |

What was slow, and why:

- *Small copies* took three `rep` instructions a row, and a call for each
  row. The loops now take the whole rectangle ([blitters](ddraw.md#blitters)).
- *Stretches* other than twice the size looked up each pixel by itself.
  They are now four times faster, and still take twice the instructions of
  SE's. Few games draw every frame that way.
- *The mouse pointer.* A pointer that shows while a program locks the
  screen has to go and come back. SE's Cirrus driver has it in hardware;
  under a hosted driver ours is drawn by software, and was drawn pixel by
  pixel. It now goes by runs. A game that hides the pointer never paid.
- *Palettes* with a hosted driver went through two selectors made and freed
  for each call and two conversions of the colours.
- *Every Blt* into system memory filled a driver's packet and unpacked it
  again. No driver draws there, so it now goes straight to the HEL.

Behind SE by more than a tenth are still SetColorKey,
GetDisplayMode, `IDirectDraw::AddRef`, a stretch, a Lock of the screen
under a visible pointer, and the creation of a system memory surface of
less than 64 KiB, which is cleared at once (320x200x8: 168 against 80 µs).
On our own chip driver blits inside video memory are, by a third.

On a 486 without MMX (QEMU `486,tsc=on`, `shift=5`, our chip driver, 32 ns an
instruction), microseconds a call:

| Call | SE, 8 bpp | win98rw, 8 bpp | SE, 16 bpp | win98rw, 16 bpp |
|---|---|---|---|---|
| BltFast system to back screen | 2,677 | 2,495 | 5,088 | 4,954 |
| BltFast system to system 64x64 | 81.8 | 77.4 | 113 | 110 |
| BltFast system to system 24x24 | 43.8 | 37.7 | 48.0 | 42.5 |
| BltFast system to system 8x8 | 35.9 | 31.1 | 36.2 | 29.7 |
| BltFast keyed system to back 64x64 | 881 | 666 | 1,174 | 921 |
| BltFast keyed system to back 13x17 | 104 | 98.9 | 115 | 111 |
| BltFast video to back 64x32 (28 December) | 25.6 | 24.1 | 25.1 | 24.3 |
| Blt system to back twice the size, screen | 15,239 | 22,741 | 25,085 | 25,108 |
| Blt system to back 4/3 the size, screen | 10,829 | 30,765 | 10,824 | 61,571 |

On 28 December 2026, `DDCOST 640x480x8 640x480x16` on QEMU 11.1.93
(`-cpu 486,tsc=on -m 20 -vga cirrus -icount shift=5,sleep=off`, local 486
build, CL-GD5446) took 33.8 and 34.1 µs for the 64x32 video copy before
the change (019d6080). Passing rectangles straight to the chip driver
and checking the spans once under the GDI lock brought that to 28.3 and
28.6 µs. Inlining the bounds checks and taking the short `BltFast` path
gave the figures in the table. With a source colour key the same copy
went from 35.5 and 35.7 to 25.9 and 26.1 µs. `ACCTEST` checked pixels
at all four depths and `DXTEST` passed with the chip and with
`W98RW_DDHAL=0`. The SE columns use the previous recording.

The stretches are the furthest behind, up to 5.7 times at 16 bpp.

What is left was weighed against the call logs above and stays as it is:

- *Stretches.* No logged `Blt` changes the size of a picture (74,157 copies
  with `Blt` in Jazz 2, Dune Runner and Fallout). SE's speed on a
  486 is one instruction a pixel, which needs code made for each stretch.
- *Lock under a visible pointer* with a hosted driver: 37 µs, once for each
  Lock of the screen. It needs the pointer in the card's hardware.

QEMU counts instructions and gives a `rep` one for each step, so long copies
look better against SE's `rep movsd` than they are on a real processor, and
short ones worse. A card's own time is not in the numbers at all.

QEMU's VGA does not emulate the retrace in time, so WaitForVerticalBlank
returns at once on both systems; the numbers are the cost of the call, not
of a frame. The polling calls cost the same within a microsecond: Jazz 2's
17 polls per frame are about 20 µs. GetScanLine is not supported by our
HEL, as on Windows 98 without a display driver's HAL (Windows 98's
Cirrus HAL answers line 0 in QEMU). A Flip cost about 0.93 ms until 16
December 2026: not the BIOS call, as first thought, but a copy of the
whole screen, because the back buffer of a program that kept the
desktop's mode was in system memory and after the first flip the page
at the start of video memory was taken for system memory. Through VBE
4F07h (QEMU std VGA) a flip costs 25 µs. See
[page flips](ddraw.md#page-flips).

### A frame of Worms Armageddon

One recorded match (`WA.EXE /play`, 78 s, QEMU `-icount shift=3`, no sound,
SE's Cirrus driver on both) ran at 141 to 142 frames a second on win98rw and
at 153.7 on SE on 27 December 2026, 0.57 ms a frame behind. The table's first
version left copies inside video memory alone, with 36 of them a frame. That
was the average with the menus. A frame of the match has 150 to 260: the
sky goes from one 640x32 strip, locked and filled again 15 times, in tiles
of 64x32, and the land in keyed tiles of 64x58. DDCOST's last row makes
such a frame, without the game's own work. Milliseconds a frame, 640x480x8:

| | Windows 98 SE | win98rw before | now |
|---|---|---|---|
| P-MMX, SE's Cirrus driver | 1.71 | 2.16 | 1.69 |
| P-MMX, our chip driver | | 4.57 | 2.22 |
| 486 (`shift=5`), our chip driver (SE: its Cirrus driver) | 6.84 | 8.96 | 6.63 |

The 486 row uses the 28 December synthetic frame before and after the
video copy change above. At 16 bpp the same test went from 9.02 to
6.69 ms. The game recordings below are separate.

- SE's driver executes the same number of instructions for the row on both systems. The difference
  was in DDRAW: 685 instructions a copy here, about 470 on SE. `BltFast` between two surfaces of video memory now goes to the driver's Blt without the
  packet being filled, read and changed on the way.
- With our own chip driver the processor drew every other frame. The page at
  the start of the frame buffer counted as system memory while it was the
  back buffer, and the program read that from its caps as well. SE's log has
  video memory in every frame. `DXTEST` checks the caps after a flip.

The same recording after the fix, on 27 December 2026 (frames a second,
the average of the match; `/play` on the Windows test PC):

| | run 1 | run 2 |
|---|---|---|
| win98rw at 93e128ed77, before | 141.8 | 140.9 |
| win98rw at 7fd216e875 | 151.6 | 151.3 |
| Windows 98 SE | 153.7 | |

That leaves 0.10 ms a frame, 1.5 %. Its cause was not looked for. The
newer build also draws [the city](../GAMES.md#the-city-of-worms-armageddon),
which the older one left out. SE went on from a saved desktop and win98rw
from a fresh boot; the settings and the game's files were the same. Run
one `WA.EXE` at a time: a second copy beside it, from
[a batch file that starts both](../cleanroom/winexec.md#int-21h-ax4b00h-load-and-execute),
cost 3 frames a second.

## The logger and Direct3D

Under the logger the module named `DDRAW.DLL` is the logger itself, and our
DirectDraw is its copy `DDRAW_.DLL`. `D3DIM.DLL` looked for our exports in
`DDRAW.DLL` only. It refused to load, so every request for Direct3D failed
with `E_NOINTERFACE` (seen with Jazz 2). `D3DIM.DLL` now falls back to
`DDRAW_.DLL` when `DDRAW.DLL` lacks them. Without the logger nothing
changes.

## Next tasks

In the #438 run, clicking the Mercenaries menu in QEMU with
`-device sb16` stopped the menu. The cause was DirectSound mixing on the
game's main thread, which the Miles Sound System suspends from a timer
callback before it calls DirectSound itself; the mixer has a thread of
its own since 16 December 2026 ([the mixer's thread](dsound.md#the-mixers-thread)).
See [F05a](../plan/directx.md#f05a-mercenaries).

The [page flip fixes](ddraw.md#page-flips) in #436 changed timing,
GetScanLine, FlipToGDISurface and the reply to a non-waiting Flip while
one is pending. [Exclusive mode](ddraw.md#against-windows-98) in #447
now rejects a second window on the same exclusive object until
`DDSCL_NORMAL` frees it. DXTEST covers the calls. [B03 and B04](../plan/games.md#b-games)
track the full Worms match and X-COM retries; the two NFS runs on ATI
(B09) are [above](#need-for-speed-ii-se-and-iii-on-the-rage-pro-pci).

## Repeating a log

1. `make dxlog`, then copy `build/dxlog/DDRAW.DLL` and our `DDRAW.DLL` (as
   `DDRAW_.DLL`) into the game's folder ([dxlog.md](dxlog.md)).
2. Start the game from a test disk and drive it to the scene.
3. Copy `DXLOG.TXT` from the disk and run
   `python3 tools/dxlog/summary.py DXLOG.TXT`.
