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

No call in these logs failed. Jazz 2 asked for Direct3D 2 and got it after
the logger fix described [below](#the-logger-and-direct3d). None of the seven
used a clipper, an overlay, gamma or colour controls, GetDC on a surface,
a destination colour key, a key range, or a copy between two video memory
surfaces.

## Games without a call log yet

What is known from earlier runs and from the executables.

| Game | DX | What is known | Status ([GAMES.md](../GAMES.md)) |
|---|---|---|---|
| Worms Armageddon 3.6 | 6 | Team17's `DirectX2D.dll` imports `DirectDrawCreate` and `DirectDrawEnumerateA`. A diagnostic DDRAW counted BltFast with a source key (63,909 in the menus) and without a key, colour fills with Blt, no destination key, combined key or range ([details](../GAMES.md#worms-armageddon-on-rage-pro-pci)) | menus and a quick match |
| Diablo 1.08 | 3 | 640x480x8 with a palette | setup and game |
| Carmageddon (`CARM95.EXE`) | 3 | imports `DirectDrawCreate`; 320x200 | setup, menus, a race |
| MechWarrior 2: Mercenaries | 5 | software renderer | setup, intro, Instant Action |
| X-COM UFO Defense, Terror from the Deep | 3–5 | 8 bpp | menus, the globe, a base |
| Dune Runner (Windows) | 5 | a race in a 320x240 window | menus, a race |
| Parkan | 3–5 | `NGI32.DLL` loads DirectDraw by name (`DirectDrawCreate`, `DirectDrawEnumerate`) | intro and cockpit (86Box, CD audio check) |
| Half-Life 1.0 (software) | 6 | `hl.exe` imports `DirectDrawCreate` and `DirectDrawEnumerateA`; `sw.dll` draws | menus, a new game on 86Box |
| GTA 1 (Windows) | 3 | SciTech MGL: WinDirect through Win16, DirectDraw for the modes | menu and game |
| Carmageddon 2 (software) | 6 | not run: SafeDisc 1 | launcher only |

## What the table says

- **Everything is drawn by the CPU.** Every logged game draws into system
  memory or into a locked primary or back buffer. The driver sees display
  modes, Lock, Flip, colour fills and copies from system memory. Hardware
  copies between video memory surfaces were not used by any of them in our
  HEL configuration.
- **Colour keys are source keys only.** Dungeon Keeper and Worms copy with
  a source key between system memory surfaces. Need for Speed II SE sets a
  source key on its primary chain but never copies with it. No game here
  uses a destination key, a key range or both keys at once, so task A03
  needs other games.
- **Overlays, gamma, colour controls and clippers are unused** in these
  scenes. Both Need for Speed executables contain the string `YUY2`. Whether
  they use an overlay when a HAL offers one is open (see the tasks below).
- **Modes:** 640x480 in 8 and 16 bits, and 320x200x8 (Dungeon Keeper's
  movies). Three of the seven pass `DDSCL_ALLOWMODEX`.
- **Busy waiting.** Jazz 2 calls WaitForVerticalBlank(BEGIN) about seven
  times and IsLost about ten times per frame, 350,000 and 540,000 calls in
  three minutes. Dungeon Keeper polls GetVerticalBlankStatus. The cost of
  these calls counts on a slow machine.
- **Unusual requests that work:** a primary flip chain with
  `DDSCAPS_SYSTEMMEMORY` (Need for Speed II SE), a second primary with
  `DDSCAPS_VIDEOMEMORY` (Need for Speed III), a flip chain that is never
  flipped (Quake II).

## The logger and Direct3D

Under the logger the module named `DDRAW.DLL` is the logger itself, and our
DirectDraw is its copy `DDRAW_.DLL`. `D3DIM.DLL` looked for our exports in
`DDRAW.DLL` only. It refused to load, so every request for Direct3D failed
with `E_NOINTERFACE` (seen with Jazz 2). `D3DIM.DLL` now falls back to
`DDRAW_.DLL` when `DDRAW.DLL` lacks them. Without the logger nothing
changes.

## Next tasks

Each of these needs its own thread:

1. Log the games of the second table, as far as each can be driven
   (B04–B06). Worms needs a full match, Diablo a level.
2. Run the same scenes under the logger on Windows 98 SE and compare the
   calls and results (caps, modes, the order of calls).
3. Run Need for Speed II SE and III under the logger on the 86Box ATI
   profiles with `W98RW_DDHAL=1`. Check whether either game uses video
   memory or a `YUY2` overlay when the driver reports one (A05, B06).
4. Find games with destination or combined colour keys for A03. None of
   the games above uses them.
5. Measure WaitForVerticalBlank, IsLost and GetVerticalBlankStatus against
   Windows 98 in the speed stage.

## Repeating a log

1. `make dxlog`, then copy `build/dxlog/DDRAW.DLL` and our `DDRAW.DLL` (as
   `DDRAW_.DLL`) into the game's folder ([dxlog.md](dxlog.md)).
2. Start the game from a test disk and drive it to the scene.
3. Copy `DXLOG.TXT` from the disk and run
   `python3 tools/dxlog/summary.py DXLOG.TXT`.
