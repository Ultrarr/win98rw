# Games and programs that were run

Which third-party programs have been run on win98rw, how far each one
got, what it needed from us and what is still wrong with it. The speed of
some of them against Windows 98 is in [BENCH.md](BENCH.md#games); how to
check Winamp, IrfanView and GTA by hand is in
[Winamp and IrfanView](testing/games.md#winamp-and-irfanview).
Which DirectDraw features the Windows games use is in
[directx/ddraw-games.md](directx/ddraw-games.md).

None of these programs is in the repository or in a CI artifact: each
was run from its owner's own copy (a CD image or an installed folder).
These checks run manually or in a private lab outside CI. What a program showed
us missing went into the system and, where a test could hold it, into
the automatic tests; the pull request numbers say where.

Unless a row says otherwise, a program was run in QEMU on the Pentium
MMX profile (32 or 64 MiB, a Sound Blaster 16) from the system disk
(`make CPU=pmmx system SYSTEM_MB=...` for room, [System disk](testing/boot.md#the-system-disk)),
with its CD image in QEMU's CD-ROM drive, and installed with its own
setup program where it has one.

## Windows programs

| Program | What was run | What it needed | Open |
|---|---|---|---|
| Winamp 2.9x, IrfanView 4.44 | MP3 playing, skins, preferences; [IrfanView's setup program](testing/games.md#irfanviews-setup-program), BMP and JPEG viewing | #65, #77, #638; the setup program needs `MFC42.DLL` | Winamp's browser window stays empty (it hosts Internet Explorer) |
| 3DMark99 Max, 3DMark2000, PCMark2002 | the benchmarks on the software rasterizer, PCMark's HDD test | #134, #135, #137 | |
| Grand Theft Auto (Windows version) | menu and game through SciTech WinDirect, as on Windows 98 | #132, #133 | [Anthology on Rage Pro](#gta-on-rage-pro-pci) (B14) |
| Colin McRae Rally | Full installation, driving in colour and pause at Wellsford with the software HAL | [IOS linkage block and installation](#colin-mcrae-rally-kernel-panic) (B11); [Direct3D on the Rage Pro PCI](#direct3d-games-on-the-rage-pro-pci) with sound | exit code 13 cannot be compared: SE asks for the original disc |
| System Shock 2 | Typical install and launcher exit | InstallShield broadcast, Toolhelp module list | the game itself is not run: its [SafeDisc 1 loader](#other-startup-failures) reads the interrupt table, and Windows 98 SE rejects the disc image too (B12) |
| Need for Speed Porsche 3.0 | [PMMX Rage Pro](#porsche-full-quick-race), profile, full race, replay and exit | B13 | [3D initialisation](#other-startup-failures) on 486 |
| StarCraft 1.00, Brood War 1.05 and 1.16.1 | [setup of both, custom games, a campaign briefing, save, load, exit and restart](#starcraft-and-brood-war), compared with Windows 98 SE | the character directory made with a trailing `\`, background palettes, `TAPI32.DLL`, the installer's colours, text and directory tree (B15) | multiplayer is not checked |
| Diablo 1.08 | setup, [Tristram, dungeon level 1 and exit](#installed-games-on-qemu), [save, load and restart](#diablo-restart-on-qemu) | #197, shared mapping lifetime (B10), [menu, pointer and drives](#diablo-against-windows-98-se) (#721) | multiplayer not tried |
| Worms Armageddon 3.6 | menus, a quick match to its end, exit and restart in QEMU and on the [86Box Rage Pro PCI](#worms-armageddon-on-rage-pro-pci) | #197, #206, the dialog template font, the taskbar after a full-screen exit (#479), colours through the driver's SetPalette (#481), BltFast(WAIT) on a busy BASE blitter (#484), [the city behind the land](#the-city-of-worms-armageddon) (#870) | the intro stage stays black (QEMU) |
| Jazz Jackrabbit 2 | [level change, exit and restart](#level-transition-and-restart) in QEMU and on the 86Box Rage Pro PCI with ATIR3 (HAL enabled or disabled) | keep activation after the splash closes, share the Win16 log and handle an unreadable FOURCC list on restart | |
| Fallout (`FALLOUTW.EXE`) | setup, the movies with sound, menu, a new game; menu and play again on the 86Box S3 Trio64V2/DX and GD5429 with their Windows 98 drivers after the [surface changes](testing/s3.md#kinds-and-formats-of-surfaces-overlays) | #201 | |
| Quake II 3.24 | InstallShield 5 setup from the CD, the software renderer at 640x480 in 8 bpp, DirectSound, the time demo; menu and play again on the 86Box S3 Trio64V2/DX and GD5429 with their Windows 98 drivers after the [surface changes](testing/s3.md#kinds-and-formats-of-surfaces-overlays); [OpenGL on five cards](#quake-ii-with-opengl) | #203, #205 | |
| Dungeon Keeper (`KEEPER95.EXE`) | InstallShield 3 setup, intro, menu, [the map, level 1 and exit](#installed-games-on-qemu) | #211 | |
| MechWarrior 2: Mercenaries | setup, Smacker intro, menu and Instant Action in the earlier run. [#438 recheck](directx/ddraw-games.md#next-tasks) reached the sim without a sound card | #214, [the menu bar at the upper edge](plan/directx.md#f05a-mercenaries) (#868) | [SB16 menu stop](plan/directx.md#f05a-mercenaries): done (#452). Setup rates the CD-ROM drive below 2X but Next works. |
| Age of Wonders | InstallShield 5 setup, the launcher, the intro video (Indeo 3), menu, a campaign scenario | #215, #218 | |
| Need for Speed II SE | intro, menu and race on the software renderer, including the 86Box GD5429 VLB with banked VBE and CIRRUSMM.DRV ([measurements](BENCH.md#nfs-ii-se-on-the-86box-gd5429)); intro, menu, race and exit on the 86Box Rage Pro PCI with ATIR3 and its HAL, the same DirectDraw calls as SE ([B09](directx/ddraw-games.md#need-for-speed-ii-se-and-iii-on-the-rage-pro-pci)); menu and play again on the 86Box S3 Trio64V2/DX and GD5429 with their Windows 98 drivers after the [surface changes](testing/s3.md#kinds-and-formats-of-surfaces-overlays) | #223, #244, #279, #280 | |
| Need for Speed III | intro, menu, a race on the software renderer; menu, race and exit on the 86Box Rage Pro PCI with ATIR3 and its HAL, the same DirectDraw calls as SE ([B09](directx/ddraw-games.md#need-for-speed-ii-se-and-iii-on-the-rage-pro-pci)) | #223, #244 | [Direct3D on the Rage Pro PCI](#direct3d-games-on-the-rage-pro-pci) works; on SE the game asks for its CD when the machine has no CD-ROM drive (an empty drive will do); win98rw's mouse did not move in the 86Box run, the keyboard did |
| Carmageddon (`CARM95.EXE`) | setup, menus, a race; menu and play again on the 86Box S3 Trio64V2/DX and GD5429 with their Windows 98 drivers after the [surface changes](testing/s3.md#kinds-and-formats-of-surfaces-overlays) | #226 | the car gains speed very slowly in QEMU, in the DOS version too; to be checked on hardware |
| Carmageddon 2 | US CD: setup, the registration program, the launcher. GOG 2.1.0.28 (the 1998 executables without protection, GOG's wrapper DLLs removed): `CARMA2_SW.EXE` intro movies, menus, a race in 640x480x8 with DirectSound and the DirectInput keyboard, the race menu, Quit, a second start from Start > Run (on 4c79a5f) | #213, #569 | the CD's SafeDisc 1 loader takes ring 0 by writing to the interrupt table, which the kernel does not allow, and checks the disc in a way a CD image cannot pass; no CD music (the GOG copy plays OGG files through its own `WINMM.DLL`); `CARMA2_HW.EXE` needs 3dfx Glide (`glide2x`), which win98rw does not have |
| Parkan | its installer with the program group; the intro and the cockpit | #225, #241 | starts only from a disc with its audio tracks (86Box, a real drive); the installer divides by zero on a machine that draws a frame in under 1 ms |
| Unreal Gold (GOG 2.0.0.6, version 226) | the first-start settings window, the intro flight, menus, New Game, the first level of Return to Na Pali with walking, jumping, sound and music, quick save and load, exit, a second start from Start > Run and the save loaded again; software renderer, 640x480x16 and in a window; the same on Windows 98 SE | #609 | Glide is not there; [OpenGL](#half-life-and-unreal-gold-with-opengl) and [Direct3D on the Rage Pro PCI](#direct3d-games-on-the-rage-pro-pci) works. In the first start the picture behind "Initial Configuration" is blank ([details](#unreal-gold)) |
| Age of Empires 1.0 and 1.0c | [setup, films, menus, a random map, save, load, exit, restart and the patch](#age-of-empires), the same on Windows 98 SE; CD music in 86Box | #617 | multiplayer was not tried; a match was not played to its end |
| Tomb Raider II (Russian edition) | [setup, films, menu, the first level, save, load, exit and restart](#tomb-raider-ii), the same on Windows 98 SE; Direct3D on the software HAL; CD music in 86Box | #630 | later levels were not tried; [Direct3D on the Rage Pro PCI](#direct3d-games-on-the-rage-pro-pci) works |
| LEGO Rock Raiders (Russian edition) | [setup with DirectX Media, films, menu, the first training mission, a mission's end, save, load, exit and restart](#lego-rock-raiders), the same picture and speed as on Windows 98 SE; Direct3D Retained Mode on the software rasteriser | #633 | later missions were not tried; [Direct3D on the Rage Pro PCI](#direct3d-games-on-the-rage-pro-pci) works; on SE the save itself was not compared |
| Half-Life 1.0 | setup, the menu full screen and in a window, a new game on the software renderer: on 86Box with the audio tracks the tram ride runs with its CD music, [as fast as on SE](#half-life-against-windows-98-se) (B06) | #225, B06 | [OpenGL](#half-life-and-unreal-gold-with-opengl) and [Direct3D on the Rage Pro PCI](#direct3d-games-on-the-rage-pro-pci) work; a new game needs the disc's audio tracks (86Box, a real drive) |
| X-COM Collector's Edition (UFO Defense, Terror from the Deep) | InstallShield 5 setup, both games: menu, the globe, a base; UFO Defense: an interception, a landing and a ground assault (equipment, two turns) | the first Flip without `DDFLIP_WAIT` of each frame is refused as on Windows 98 SE, and the game flips on its second try | Terror from the Deep battles not tried. A copy made without the setup needs its empty `MISSDAT` and `GAME_1`…`GAME_10` folders, or the game stops when a mission starts |
| Dune Runner, Windows version | the CD's autorun and installer (a 16-bit DPMI program in a DOS window), its Start menu shortcuts, intro, menus, a race | #227, #228, #232, B05 | without a 320x240 mode (VBE in QEMU) the race runs in a 320x240 window drawn by GDI, as the game chooses; its menu, a window over it and Alt+Tab work. With `W98RW_DISPLAY=CIRRUSMM.DRV` (and `CIRRUSMM.DLL` in the system folder for its DirectDraw HAL) the race runs full screen at 320x240 with the right colours, as on SE with that driver (#496); without the HAL DLL it runs in the window. The "bail out" question is not shown |

### The same games on both systems

26 December 2026, after the DirectX pass (#847 to #853): d853174e, from Fallout on with [#854](#need-for-speed-iiis-intro-film). Windows 98 SE is the
[reference image](BENCH.md#the-reference-image). QEMU 8.2, `-cpu pentium,mmx=on -m 64 -vga cirrus`, a Sound Blaster 16, SE's `CIRRUSMM` driver on
both systems, the same keys. Frames a second from [`fpscount`](directx/framerate.md#on-windows-95-and-98) next to the game under `-icount shift=3`.
One run each: differences of 1 to 2 % are not a result. Rows marked * ran without `-icount`; there the host's load shows and only a
rate that the game itself limits compares.

| Game | What was played | SE | win98rw |
|---|---|---:|---:|
| Quake II | `base1`, standing at the start, 640x480x8 | 11.3 | 11.3 |
| Need for Speed II SE | menu, race, pause, exit; primary unlocks a second in the race | 130.3 | 128.3 |
| Need for Speed III, software | film, menu, race, pause, exit; the race | 14.8 | 14.6 |
| Unreal Gold, software | `timedemo 1` in `Vortex2` | 6.47 | 7.16 |
| Fallout | films, new game, inventory, character, map, save, load, exit; film | 15.0 | 15.0 |
| the same | its loop when nothing moves (small updates) | 1900 | 1720 |
| Carmageddon 2, software | films, menu, a race; the first 5 s of the race | 11.0 | 10.9 |
| Carmageddon | films, menu, a race; the first 10 s of the race | 20.1 | 20.9 |
| Dungeon Keeper | film, menu, map, level 1, standing at the start (win98rw reaches the game's limit) | 18.9 | 20.0 |
| UFO Defense * | menu, globe, base, time, a UFO found; the globe | 50 to 58 | 59 to 62 |
| Terror from the Deep * | menu, globe, base; the globe | 50 to 58 | 59 to 62 |
| Dune Runner * | film, menu, the driving test at 320x240 (the game's limit) | 31 | 31 |
| Doom II | `-timedemo demo1`, realtics (fewer is faster) | 391 | 388 |
| Duke Nukem 3D, no sound | E1L1, standing at the start, `dnrate`, exit | 101 | 99 |

- All of them ran without a new fault. The one large lag was the [intro film](#need-for-speed-iiis-intro-film) of Need for Speed III.
- Fallout redraws without a limit while nothing moves; win98rw makes 9 % fewer of these updates. Films and play look the same. The cause was not looked for.
- Duke Nukem 3D with sound was not compared: on SE it does not find the Sound Blaster in QEMU. In its VESA mode SE's screen stayed black; both ran in the chained mode.
- Dungeon Keeper copied by hand stops at Start New Game on SE too.
- `Carma2_SW.exe` started from a batch file appears in the counter's report under its short name on win98rw (`CARMA2~2.EXE`), on SE under the long one. The game does not mind.
- The scripts are in the private helper repository, `templates/qemu/gamesrun`.

### Need for Speed III's intro film

On the software renderer in QEMU (Pentium MMX profile, SB16, `CIRRUSMM.DRV` on both systems) the film kept its 15 frames a second on
win98rw for 40 s and then fell to about 2 until it ended. A thread of the game reads the film in pieces of 8 KB and calls `PulseEvent`
after each one, while the main thread computes or polls without a pause. `PulseEvent` gave every other thread a turn before it returned,
about 65 ms a piece, so the reader made 120 KB/s and the film's buffer ran empty. Now it marks the threads that wait at that moment and
returns ([W32TEST 165](testing/win32.md#sharing-the-processor)). The film runs at 15 to the end. With `-icount shift=3`, where the CPU is
too slow for 15, win98rw makes 7.4 to 10.8 after the first 40 s (1.8 to 2.5 before), SE 7.5 to 10.

### StarCraft and Brood War

B15, on QEMU (Pentium MMX, 64 MiB, Cirrus, Sound Blaster 16) on win98rw
and on Windows 98 SE with the same disc images: StarCraft 1.00, the
expansion Brood War 1.05 installed over it, then the official 1.16.1
patch. There is no disc protection that stops them, and Brood War's setup
asks for no CD key.

On both systems: setup, the intro film, the menu, a new character, a
custom game against the computer with units moved by the mouse, save,
exit to the desktop, a second start and loading the save. The type of a
custom game (Melee, Free For All) is the last one played.

What StarCraft needed:

- Setup's screens: colours of text drawn over its palette, line breaks in
  the licence, the frame of the default button and the tree of folders,
  which starts at My Computer.
- "File error creating new character": it makes its directory with
  [a separator at the end](cleanroom/lfn.md#win32-a-separator-at-the-end-of-a-path).

What Brood War needed:

- The first briefing after the start was black, with its speech and music
  playing: [a black palette in the background](cleanroom/palette-colours.md#in-the-background).
- 1.16.1 stopped a new game with "Error initializing standard.snp":
  [TAPI32.DLL](cleanroom/tapi.md).
- The patch program's dialog lies on its own black full-screen window. The
  taskbar came up over it within a minute; it now stays behind a dialog
  whose owner covers the screen.

SE had no sound driver in this machine, so the sound was heard on win98rw
only: speech, music and effects went to the Sound Blaster 16 without
gaps. Multiplayer was not tried: win98rw has no network.

### Unreal Gold

B16, on QEMU (Pentium MMX, 64 MiB, Cirrus, Sound Blaster 16) on win98rw and
on Windows 98 SE with the same files: the GOG installer 2.0.0.6 unpacked,
without GOG's Glide and launcher files. `UNREAL.EXE` itself is the original
version 226. Start it from its `SYSTEM` folder and choose "Software
Rendering Support".

| `-icount shift=3`, 640x480x16 | win98rw | Windows 98 SE |
|---|---|---|
| `timedemo 1`, first view of the level `Vortex2` | 7.02 fps | 6.48 fps |
| Start-up time in `Unreal.log` | 9.5 s (9.3 to 10.5) | 9.4 s (9.3 to 9.4) |
| Quick save in the same view | 2.66 s | 2.57 s |

Medians of three runs on 25 December 2026, `main` at fdaf2fa. On
23 December it was 7.07 against 6.48 fps.

What the game needed:

- [`GetCommandLineW`](testing/win32.md#wide-character-calls): it stopped in
  `CORE.DLL` at the start.
- [Pictures and lines of static controls](testing/win32.md#frames-and-static-controls)
  in the settings window and the title picture.
- [The mouse level 10000h](MOUSE.md), which turns the speed up off: the
  view turned twice as fast as on Windows 98 SE.

The game deletes its title picture's bitmap while the window shows it. As
on SE, what the settings window of the first start covers is put back
without painting [since H19](testing/win32.md#the-picture-under-a-window)
(checked with a probe, not with the game again). Later starts have no
settings window.

Under `-icount` QEMU leaves holes of 10 ms in the recorded sound; without
it the recordings of both systems have none.

### Age of Empires

B17, on QEMU (Pentium MMX, 64 MiB, Cirrus, Sound Blaster 16) on win98rw and
on Windows 98 SE with the same disc image, version 1.0 and then the official
1.0c patch. Nothing on the disc stops a copy from running.

On both systems, with 1.0: setup (Full), the launcher, the films, the menus,
a random map with units ordered about, a house built, save, load, quit to the
menu, exit to the desktop and a second start. With 1.0c: the patch program, a
random map; on win98rw also save, quit and exit. After setup and after the
patch the program files are the same on both. The DirectSound calls and their
results are the same.

Music comes from the disc's audio tracks, which QEMU does not play. It was
checked on win98rw in 86Box (56A5 board, Cirrus GD5446, Sound Blaster 16)
with the audio tracks behind the data track in a CUE sheet: the menu plays
track 2 without gaps. The bare SE of this comparison had no MCI driver for CD
audio, so its music was not heard. With `MidiMusic` on the command line the
game plays MIDI files instead; the FM synthesizer played them.

What the game needed:

- Setup hung after "Install": it sets an event in a loop until another thread
  has taken it. `SetEvent`, `ReleaseMutex` and `ReleaseSemaphore` now
  [take their turn](STRUCTURE.md) (W32TEST 153).
- Setup's pictures, buttons and texts: a DIB section's description, a DC's own
  palette on the screen, [transparent siblings, `fErase`, `GrayString`, an EDIT
  control on a picture](testing/win32.md#transparent-windows-and-refused-backgrounds)
  and [the sizes of Arial and Times New Roman](NLS.md#truetype).
- "Could not initialize graphics system": the game decommits parts of its
  mapped data files and reads them again. `VirtualFree` and `VirtualAlloc`
  [refuse the pages of a view](testing/win32.md#pages-of-a-mapped-view).
- The system's arrow lay over the game's own pointer in a match:
  [no `WM_SETCURSOR` while a window has the capture](testing/win32.md#transparent-windows-and-refused-backgrounds).
- No music: it uses a mixer handle without the flag for one, and
  [the Sound Blaster 16's volumes](testing/sound.md#sound-blaster-16-volumes)
  were far lower than on Windows 98 SE.
- The patch could not write `Empires.exe`: it moves the game's folder onto
  itself, which [lost the folder's long name](cleanroom/lfn.md#win32-a-separator-at-the-end-of-a-path).

Still different: the licence page's scroll bar is grey instead of dithered,
and setup shows its "Copying" text, which SE did not. Multiplayer was not
tried: win98rw has no network. The game's intro and a match were watched for
minutes, not to a victory.

### Tomb Raider II

B18, on QEMU (Pentium MMX, 64 MiB, Cirrus, Sound Blaster 16) on win98rw and on
Windows 98 SE with the same disc image, a Russian edition with 59 audio
tracks. Nothing on the disc stops a copy from running.

On both systems, in the software renderer: setup, `INTRO.EXE` (a 16-bit
Delphi program), the settings window, the films, the menu, the first level,
save (F5), load (F6), the inventory, exit through the passport and a second
start. The loudness of the recorded shots is within 2 %. On win98rw also
Direct3D on the software HAL (`W98RW_D3DHAL=1`): the window's "Test", the films, the
menu, the level with bilinear filtering, the inventory and the exit.

The music was checked on win98rw in 86Box (56A5 board, Cirrus GD5446, Sound
Blaster 16): the first level plays track 29, and the recording matches the
disc. The menu is silent, as on Windows 98 SE: this disc has 60 tracks, the
game asks for "60 to 61", and [SE refuses that](testing/sound.md) with the
same error. SE's answer was measured with a probe, not by running the game
there in 86Box.

What the game needed:

- The arrow lay over the game: the pointer's shape is asked for again
  [after any visible window changes](testing/win32.md#title-buttons-and-help).
- The arrow flickered in the menu and the levels after a film: the shape is
  asked for again also when
  [the desktop's mode comes back](testing/win32.md#the-pointer-and-mode-changes) (#868).
  With the fix three starts on QEMU, two from the settings window and one
  without it, show no arrow in 90 pictures.
- The settings window's "?" button, and with it presses on title buttons and
  F1 (the same section).
- `INTRO.EXE` stopped at missing [Win16 functions](cleanroom/win16-thunks.md),
  and its form was too small: [the size of System](NLS.md#truetype).
- Black films in Direct3D mode: they play on a primary surface made after
  [a flipping chain was released](directx/ddraw.md) on its second page. No
  automatic test holds this one, since it shows only on the screen itself.

The disc's own InstallShield 5 setup, `D:\DATA\SETUP.EXE`, stopped with
"Error 106": it takes the system's language from the version of `GDI.EXE`,
and there was no such file. The system has
[16-bit files with versions](cleanroom/file-versions.md) now (#832). Checked on
QEMU: setup to a folder chosen with "Browse", both shortcuts of the program
group, also after a restart, the settings window, a film, the menu, Lara's
home and the exit; no temporary files stay.

In Direct3D mode some of the menu's words have Latin letters among the
Russian ones. That is in the edition's files: only the 8-bit font was
redrawn. A `DDRAW.DLL` put next to the game to log its calls made it
stop with "Render init failed"; without it the same disk starts.

### LEGO Rock Raiders

B19, on QEMU (Pentium MMX, 64 MiB, Cirrus, Sound Blaster 16) on win98rw and on
Windows 98 SE with the same disc image, a Russian edition: InstallShield 5.5,
DirectX Media and Direct3D Retained Mode ([D3DRM.DLL](directx/d3drm.md)). The
disc carries SafeDisc files; the game starts from the plain image on both
systems.

On both systems: setup, the films, the menu, the mission map and the first
training mission in 640x480x16 with the software rasteriser, at the same
speed (33 to 35 frames in 8 s on SE, 33 on win98rw, in the same scene).
That rate followed the host's clock. Counted by the guest's, the mission was
two to three times slower than on SE, because
[specular colour and fog](directx/d3d.md#pixels-by-state-against-windows-98-se)
took the slowest pixel loop. Since #867 it is faster than on SE, with the same
picture:

| First training mission, camera still, no sound card, frames a second | Windows 98 SE | win98rw before #867 | after |
|---|---:|---:|---:|
| 86Box, Pentium MMX 200, Cirrus GD5446 PCI (60 s) | 1.15 | 0.54 | 1.95 |
| QEMU, `-icount shift=3` (40 s) | 1.22 | 0.38 | 1.66 |

One run each, 27 December 2026.

On win98rw also the whole training mission, twice, with music, speech and
effects; the end of the first real mission, "Ночь бурения"; saving from its
results page; the map; exit; a second start and loading the save, which
opens the next two missions.

The game saves only after a real mission. To get there quickly the test disk
had two values changed inside the game's data: the first mission's goal and
the level a new game starts at. The disc and an ordinary installation are not
changed.

Both shortcuts that setup makes on the desktop ask for a 3D card and say "No
DirectX 3D accelerator could be found." without one, on SE too. `LegoRR.exe`
in the game's folder then lets one choose the software device.

What the game needed:

- A black menu that never came: the menu's music is read with `mmioAdvance`,
  which [did not refill the buffer](testing/sound.md).
- In Retained Mode [user visuals, a light's enable frame, the buffer count and
  the texture format search](directx/d3drm.md), and the device's own interface
  asked for [through an older one](directx/d3d.md).
- DirectX Media's setup stopped at SHELL32's ordinal 59 and at versions and
  classes it did not find ([files](directx/files.md)). QUARTZ has a
  [filter mapper](directx/video.md) now.
- The shortcuts setup puts on the desktop
  [did not show](testing/shell.md#shell-and-programs).
- Setup's "Browse" opened an ordinary Save As dialog, and the folder did not
  change: COMDLG32 ignored [the hook and the template](cleanroom/file-dialogs.md)
  of InstallShield (#722). Checked on QEMU with the setup programs of Dungeon
  Keeper and Carmageddon (InstallShield 3, on Windows 98 SE too), Quake II and
  X-COM (InstallShield 5), and since #832 with Rock Raiders' own setup and
  Tomb Raider II's.

Setup no longer warns that the swap file needs 100 MB: programs now see
[the size it may grow to](SWAP.md#what-programs-see), as on Windows 98 SE.

Setup leaves its temporary files to the `[rename]` section of
`WININIT.INI`. The restart carries it out since [#677](https://github.com/Ultrarr/win98rw/pull/677)
([rules](cleanroom/wininit.md)): run again on b99a042, all nine files were
gone. It leaves their empty folders to `WINSTART.BAT`, which runs since [#719](https://github.com/Ultrarr/win98rw/pull/719).

The whole setup was run again on 25 December 2026 on QEMU: "Browse" opens a
folder chooser, the game goes to the chosen folder, DirectX Media installs,
and after the restart `WININIT.INI` is `WININIT.BAK`, the temporary folder is
empty and both shortcuts are on the desktop. Films, menu and the first
training mission ran. The offer of DirectX 6 was declined on both systems.
Leaving the training mission was not checked in this run. Found:

- `mplayer2.exe` went to a folder named `%PROGRAMFILES%` in the root of the
  drive. ADVPACK takes the registry's `ProgramFilesDir`
  [only where that folder exists](cleanroom/setupx.md), and new disks had
  none. The system has `Program Files` now, and the drive's root (LDID 30) is
  right in 16-bit INF files.
  The setup repeated with this change makes no such folder, and
  `mplayer2.exe` is under `Program Files`.
- Setup's background window had lighter places where windows or the taskbar
  had been: [`PALETTERGB` colours](cleanroom/palette-colours.md#what-the-other-windows-hear)
  were rounded. The taskbar came over it with every message: it
  [stays behind](testing/shell.md#the-taskbar-and-full-screen-windows) now.

Loading times on QEMU with the same settings and disc image, each run from a
cold boot, one system at a time, screenshots every 0.3 s. Median (range), in
seconds:

| | win98rw | Windows 98 SE |
|---|---|---|
| Enter in the device window to the LEGO film | 1.5 (5 runs, all 1.5) | 14.4 (13.5 to 16.5, 5 runs) |
| Click on the first training mission to its first frame | 3.7 (3.7 to 5.1, 5 runs) | 27.0 (26.2 to 29.4, 3 runs) |

Why SE takes so long there was not looked into. These numbers are for the
emulator only: in 86Box with the Rage Pro win98rw seemed to load a little
slower than SE by eye, and that was not measured. One of SE's
starts ended in a blue screen (0E at 0028:00210216) at the mode change.

### Half-Life against Windows 98 SE

26 December 2026, the software renderer in 86Box (`p2bls`, Pentium II 300,
128 MiB, Rage Pro PCI): SE with its inbox Rage Pro driver, win98rw (P-MMX
build) on VBE with its own chip driver. Frames per second; the sound card is a
Sound Blaster 16 PnP. The game chooses 320x240x16 by itself on both.

| Scene | Windows 98 SE | win98rw before | win98rw now |
|---|---:|---:|---:|
| Tram ride from its start, 76 s, no sound card | 56.3 | 53.7 | 56.0 |
| the same with the sound card | 55.5 | 53.0 | 55.3 |
| the same at 640x480, 61 s, with the sound card | 26.6 | not measured | 26.3 |
| `timedemo`, a walk in `c1a0`, no sound card | 38.7 | 42.6 | 44.2 |
| `timedemo`, the ride's first 20 s, no sound card | 32.1 | 37.1 | 38.0 |
| `timedemo`, the walk at 640x480, no sound card | 24.0 | 26.3 | 26.3 |

Single runs; the first row was run twice and repeated within 0.1. The ride is the game as played, so its frames
follow the monitor: win98rw lost there because DirectDraw
[noticed a page flip too late](directx/ddraw.md#page-flips) when a frame took
longer than a refresh. The earlier 46 against 50 (B06) had compared
rides of different length, 169 and 272 s. In QEMU
(Pentium MMX profile, 64 MiB, 640x480x16, silent) the two demos run at 13.4 and 11.7 on
win98rw and 9.6 and 8.7 on SE, where the game waits for the Cirrus driver's
flips. 96 % of win98rw's instructions there are the game's own.

The live rate is the frame count of a demo recorded during the ride, divided
by its time. Scripts: win98helpers `templates/cloud86box/halflife`.

### Direct3D games on the Rage Pro PCI

25 December 2026, 86Box (56A5 board, Pentium MMX 200, 64 MiB, Rage Pro PCI with 4 MB),
the desktop driver's own HAL (`W98RW_DDHAL=1`) at 640x480x16. BASE is ATI's
later driver (`DrawPrimitives2`), ATIR3 the older one (execute buffers).
Each game: start, menu, a level, exit, a second start.

| Game | BASE | ATIR3 | Windows 98 SE on BASE |
|---|---|---|---|
| Tomb Raider II | works, save and load too | works | the same picture |
| Need for Speed III (`nfs3.exe -d3d0`) | a race, the race menu | the same | the same |
| Half-Life 1.0 (`-console +map c1a0`) | works | works | the same picture |
| Colin McRae Rally, 8 MB on the card, SB16 | Wellsford, pause, quit to the menu; the program ends with 13 | [earlier](#rage-pro-direct3d-on-pentium-mmx) | asks for the original disc |
| Unreal Gold, SB16 | intro, `Vortex2`, quick save and load | not tried | the same picture; `timedemo` in the first view 67.4 fps, win98rw 67.2 |
| LEGO Rock Raiders (`LegoRR.exe -best`), SB16 | films, menu, the first training mission | not tried | the same picture |
| 3DMark2000, 848x480x16 | game 1 and 2, CPU test | not tried | the same picture |

With 4 MB Rally has too little memory for its textures on win98rw. 3DMark2000's fill
rate test was stopped: it is too slow in the emulator. In Unreal's menus the
text is black boxes on both systems. SE has no sound driver on this machine, so sound was heard on win98rw only.

What the games needed:

- Tomb Raider II lost the lower part of its frames on ATIR3: a scene now
  [waits for the pending flip](cleanroom/d3dhal.md#execute-buffer-drivers).
- Half-Life refused Direct3D: it wants
  [the card's IDs](directx/ddraw.md#the-device-identifier) and
  [a window that DirectDraw makes](directx/ddraw.md#focus-and-device-windows).
- Rally and 3DMark2000 [draw a few vertices](cleanroom/d3dhal.md#clipping-vertices-that-are-already-transformed)
  out of a buffer with rubbish in the rest.
- Rally with sound crashed: its music opens [an open file](testing/sound.md)
  with `mmioOpen`.
- Unreal's textures were scrambled, copies failed with "Failed blt", and it
  ran at half of SE's speed: [copies from system memory](directx/ddraw.md)
  go to the driver, and it sees `DDSCAPS2_HINTSTATIC`.
- Rock Raiders' films were black: AMSTREAM took the cooperative level of the
  game's DirectDraw object. Its walking figures showed through the mission
  window: software blits wait for the triangles.
- A program that ended with a Direct3D device still open crashed in
  the driver: the desktop's mode is restored
  [before the DLLs are detached](directx/ddraw.md).
- Text written to a console while the desktop is shown left stripes at the
  top of the screen, where BASE maps B8000h to the frame buffer.

Frames per second on the same machine with BASE, 26 December 2026 (page flips counted in the emulator by the guest's
clock):

| Scene | Windows 98 SE | win98rw before | win98rw |
|---|---|---|---|
| Unreal Gold, `Vortex2`, a heavy view | 17.8 | 13.6 | 16.8 |
| Unreal Gold, `Vortex2`, the first view | 47 to 48 | not measured | 50.4 |
| Need for Speed III, standing in a race (the game's limit) | 64.0 | not measured | 64.0 |
| Need for Speed III, the start with eight cars | 43 to 55 | not measured | 48 to 51 |

With SE's inbox ATIR3 driver at 60 Hz Need for Speed III, standing in a race, runs at 60 frames a second on both systems. win98rw made
30 while each small draw was a call of the driver of its own; now they [wait for each other](cleanroom/d3dhal.md#execute-buffer-drivers).
What each Direct3D call costs on both: [d3d.md](directx/d3d.md#calls-against-windows-98-se-through-a-display-driver). Next to a program that computes: [BENCH.md](BENCH.md#a-game-next-to-a-busy-program).

Unreal gained most from [a clear that waits](cleanroom/d3dhal.md#batches) with the draws, then from a `Flip` that never makes the driver
wait, and from [the short way](directx/d3d.md) for draws from the program's memory. What is left there is
Direct3D's and DirectDraw's own work for each draw and texture copy. Half-Life and Tomb Raider II were not compared.

Scripts and the machine: win98helpers `templates/cloud86box/d3dgames`.

### Quake II with OpenGL

26 December 2026, 86Box (a Pentium MMX), the cards' own Windows 98
drivers through [OPENGL32.DLL](cleanroom/opengl.md). Version 3.24, the
retail demo `demo1` with `timedemo 1`, 640×480×16, full screen, without
sound, frames a second:

| Card | win98rw | Windows 98 SE |
|---|---|---|
| Savage4 | 44.1 | 44.6 |
| Rage Pro | 25.7 | 14.2: SE takes a format of its software renderer |
| Voodoo 3 | 23.0 | 24.1 |
| Rage 128 | 15.6 | 15.4 |
| Banshee | plays, the picture is coloured stripes | the same |

The figures are single runs. The Rage 128 was at 12 until `glFinish` was
called [from the right place](cleanroom/opengl.md#contexts). Quake II 3.05 stops at
"connect" with ATI's drivers, on SE too. The Banshee's driver takes 85 MB:
the machine had 128 MB.

Without a card's driver, [in software](cleanroom/opengl-software.md)
(27 December 2026, `gl_allow_software 1`): a Pentium MMX in QEMU, counted
in instructions, the same size and depth. The pictures are the same.

| | win98rw | Windows 98 SE |
|---|---|---|
| the first 40 frames of `demo1` | 60.1 s (0.67 a second) | 147.3 s (0.27) |
| all 689 frames | 1034 s (0.67) | not run |

### Half-Life and Unreal Gold with OpenGL

27 December 2026, 86Box (a Pentium MMX 200), the drivers of the section
above, 640×480×16, full screen, frames a second:

| Card | Half-Life, win98rw | SE | Unreal Gold, win98rw | SE |
|---|---|---|---|---|
| Savage4 | 18.3 | 15.2 | 27.1 | 26.9 |
| Voodoo 3 | 14.8 | 12.8 | 5.6 | 5.7 |
| Rage Pro | 13.2 | 11.8 | 10.7 | 9.4 |
| Rage 128 | 11.8 | 9.4 | 6.9 | 7.0 |

Half-Life 1.0 is a recorded demo with `timedemo`, Unreal Gold (226) the
level `Vortex2` with `timedemo 1`. The figures are single runs, those of
Half-Life from before the two changes below that made calls cheaper. Both games
start, play, and end from their menus.

What was wrong:

- Half-Life in 320×240 on the Voodoo 3 drew into a corner of the desktop's
  mode. 3dfx's driver sends an empty `DEVMODE`, which
  [has to fail](testing/display.md#changing-the-mode).
- Unreal ran at 4.8 on the Voodoo 3 and at 5.2 on the Rage Pro: 3dfx's
  driver sends hundreds of escapes and ATI's calls `IsBadReadPtr`
  for each vertex. [Both are cheap now](cleanroom/opengl.md#what-the-drivers-need-from-the-rest-of-the-system).
- Half-Life's menu had noise around the logo
  ([transparent clips](testing/win32.md#sysanimate32)), and the window of
  Unreal's `-log` stayed empty until the game was up
  ([EDIT](testing/win32.md#messages-of-an-edit-control)).

The same on SE: on the Savage4 some frames of Half-Life are 128 pixels to
the side. On that card SE shows purple holes in a floor of `Vortex2` that
win98rw draws black, as the other cards do.

At the new speed Unreal had wrong textures on the Rage Pro in 86Box. That
is the emulator: its GUI-master copy writes a texture while queued
triangles still read it. With a wait for the queue in
`mach64_ragepro_gui_copy` all frames are right (the Rage Pro's figures are
from that build).
An unchanged 86Box shows the fault.

Scripts and the patch: win98helpers `templates/cloud86box/opengl/games`.

### Direct3D against OpenGL in Unreal Gold

27 December 2026, `main` 462a8ca (P-MMX), 86Box (Pentium MMX 200, 64 MiB,
no sound), the cards' own Windows 98 drivers, 640×480×16, full screen, the
renderers' settings as the game sets them. The scene is `Vortex2` after its
opening fall, without a key touched, with `timedemo 1` for 20 seconds. Frames
a second, the mean of four such runs in two starts:

| Card | Direct3D, win98rw | OpenGL, win98rw | Direct3D against OpenGL | Direct3D, SE | OpenGL, SE | Direct3D against OpenGL |
|---|---:|---:|---:|---:|---:|---:|
| Voodoo 3 | 25.5 | 10.1 | 2.5 times as fast | 29.1 | 10.9 | 2.7 times |
| Rage Pro | 16.2 | 10.6 | 1.5 times | 16.9 | 9.6 | 1.8 times |
| Rage 128 | 22.0 | 17.0 | 1.3 times | 22.4 | 16.9 | 1.3 times |
| Savage4 | 26.4 | 27.1 | 3 % slower | 29.2 | 26.9 | 9 % faster |

The runs of one row lie within 1.5 %, on the Rage 128 within 6 %. The view is the
same everywhere; the picture is darker with OpenGL on all four cards, on SE too.

- Direct3D was 10 % slower than on SE on the Savage4 and 12 % on the Voodoo 3.
  There the processor sets the pace, and the difference was in the runtime:
  `D3DIM.DLL` and `DDRAW.DLL` took 1.2 and 1.4 million clocks of a frame,
  SE's 0.4 and 0.55, out of about 7.7. The game and the drivers cost nearly the same on both.
  The [next table](#direct3d-after-the-short-draws) has it after the change.
- OpenGL on the Voodoo 3 is 7 % slower than on SE. Most of the difference is
  in 3dfx's own `3DFXOGL.DLL`, 3.8 million clocks against 3.2; why is not known.
- 86Box draws for the Rage 128 and the Voodoo 3 in threads of the host, so
  these are speeds of the emulator, not of real cards. Each machine ran alone, the others
  stopped. With four at once Direct3D on the Rage 128 fell from 22 to 11 to 13.
  This is probably why the [table above](#half-life-and-unreal-gold-with-opengl)
  has lower figures for these two cards.

Half-Life has both renderers too, but was not compared: it asks for the CD key of its box.

#### Direct3D after the short draws

The same day, the same machines and scene, one machine at a time, the mean of two runs of `timedemo`:

| Card | Before | After | SE |
|---|---:|---:|---:|
| Voodoo 3 | 25.5 | 27.8 | 29.1 |
| Rage Pro | 16.2 | 16.7 | 16.9 |
| Rage 128 | 28.3 | 29.3 | 30.4 |
| Savage4 | 26.4 | 28.8 | 29.3 |

A frame has about 700 `DrawPrimitiveVB` calls of three to nine vertices. Between them the game
locks a small texture in system memory about 100 times, copies it with `Blt` to one in video memory and
sets that. Two things kept these draws off the [short way](directx/d3d.md) of `D3DIM.DLL`:

- The game asks for a W buffer where the card has one, and the short way refused it.
- Every new light map made the runtime look again at every texture and at the render
  target before the next draws, though their memory, key and palette were the same.

`D3DIM.DLL` and `DDRAW.DLL` now take 0.6 million clocks of a frame on the Savage4 and 0.8 on the Voodoo 3.
What is left against SE is spread over many small functions.
The pictures are the same as before and as on SE. All of the Rage 128's row was measured again, since
its rate moves with the load of the host; SE's rates on the other cards were those of the first table.

Scripts: win98helpers `templates/cloud86box/opengl/games/d3d-gl`.

### 3DMark on the Rage Pro PCI

26 December 2026 (SE: the 25th), the machine of the section above with 8 MB on the card, BASE,
one run each. 3DMark2000: 640x480x16, 16-bit depth, triple buffer, "D3D Software
T&L", without the fill rate, texture, bump and quality tests. 3DMark99 Max: the free
version, all its tests, 800x600x16; the frame rates of its single tests on win98rw are from a run of the 25th with 1649.

| 3DMark2000 | Windows 98 SE | win98rw | of SE |
|---|---|---|---|
| Score | 674 | 775 | 115% |
| CPU speed | 32 | 36 | 113% |
| Game 1, low / medium / high detail, fps | 14.3 / 8.1 / 2.5 | 17.7 / 10.2 / 3.2 | 124 to 128% |
| Game 2, low / medium / high detail, fps | 19.1 / 8.1 / 4.2 | 20.1 / 8.8 / 4.5 | 105 to 109% |
| High polygon count, 1 / 4 / 8 lights, KTriangles/s | 355 / 218 / 149 | 398 / 245 / 194 | 112, 112 and 130% |

| 3DMark99 Max | Windows 98 SE | win98rw | of SE |
|---|---|---|---|
| Score | 1671 | 1648 | 99% |
| Synthetic CPU 3D speed | 1785 | 1776 | 99% |
| Race, fps | 17.1 | 16.7 | 98% |
| First Person, fps | 16.3 | 16.3 | 100% |
| 2 MB / 4 MB / 8 MB of textures, fps | 1333 / 763 / 2.4 | 1312 / 764 / 2.4 | 98, 100 and 100% |

Before this comparison win98rw had 526 in 3DMark99. In 3DMark2000 it had 422 with
the batches below already in; without them its games ran at half of SE's rate or less.
What was slow, all of it in our Direct3D:

- Every draw call went to the driver by itself. It now waits for
  [the others of the scene](cleanroom/d3dhal.md#batches), as on SE.
- Transformation, lighting and clipping took two to three times the cycles for a
  vertex. Game 2 lights its scenes with point lights that have highlights:
  the usual vertex has [loops of its own](directx/d3d.md#geometry). Directional lights are turned into the model's
  space once, instead of every normal into the camera's.
- Each draw call searched a list of all the texture copies, looked at every mipmap
  level and compared the material. A table of the textures in use and
  [counters of changes](directx/d3d.md) do that now.
- While the card was busy, every question to the driver came with a read of
  the timer chip. The clock is now read at every 64th question.

- 3DMark99's First Person draws 500 to 800 pieces a frame from vertex buffers and sets
  texture stage states 17,000 times, about 100 of them to something new. Such a draw
  has [a short way](directx/d3d.md) now, the indices are searched and renumbered four
  at a time with MMX, and `AddRef` and `Release` of a texture need no lock.

What is left: Race is 2% behind SE. Our Direct3D takes 6% of its time, spread over many small functions. 3DMark99's
score is about 50 times the sum of the frame rates of its two games. The scores count the guest's time; an
emulator that makes the guest wait for the card gave the same ones.

3DMark99's Result Browser refused its file: a program that starts another one with an
unquoted path [gets quotes in the child's command line](testing/win32.md) on SE.
Its window still opens behind 3DMark's. In 3DMark2000's Game 2 both systems
show magenta patches. The high detail tests need swap space: a disk with 32 MB
free was too small, 500 MB is enough.

Scripts: win98helpers `templates/cloud86box/d3dmark`.

### Alt+Tab in games

On 23 and 24 December Alt+Tab away and back, twice in each place, was tried on
QEMU (Pentium MMX, 64 MiB, `-vga std` with the software pointer, Sound
Blaster 16):

| Game | Where | Result |
|---|---|---|
| Quake II 3.24, software renderer | a demo, the first level | the desktop, then the game in its own colours; its menu opens over a demo, as at any key |
| Carmageddon 2, `CARMA2_SW.EXE` | the films (320×200), menus, a race | works; the race goes on |
| Dungeon Keeper, `KEEPER95.EXE` | the menu, the map, the first level (320×200) | works |
| Fallout 1.2, `FALLOUTW.EXE` | the first cave, the game menu | works |
| Need for Speed II SE, `NFS2SEN.EXE` | the menu and the films on win98rw, the menu and a race on SE | stays in the game on both |

Each game was tried with the DOS box it was started from still open, and,
all but Need for Speed II SE, as the only window: then Alt+Tab goes to the
desktop, as on SE. The intro of Dungeon Keeper shows wrong colours after
the return until its next scene, on SE too.

Need for Speed II SE eats Tab and Esc in a keyboard hook, and on SE
[DirectDraw holds both keys](directx/ddraw.md#threads-alt-tab-and-lost-surfaces)
for a full-screen program. Without that win98rw let the user out, and the
race came back without the background of its instruments: the game draws it
once and does not expect to lose it. Setup is needed for Dungeon Keeper: the
CD's `KEEPER` folder copied by hand stops at Start New Game.

### Installed games on QEMU

On d9baafc the Pentium MMX build ran on QEMU's Pentium III with
64 MiB, standard VGA, a 640×480×8 desktop and sound disabled.
Each game started on a separate copy of the system disk. The CD
stayed in the drive. These runs used the shipping DirectDraw DLL
without DXLOG. The [call log](directx/ddraw-games.md) covers earlier
scenes, so its coverage does not extend to the levels below.

* **Diablo** (installed product version 1.0.8.1). Run setup from
  the CD, enter `C:\Diablo` in the empty
  directory field and select Play Diablo. No separate update was
  applied. Start a single-player Warrior in Tristram, walk to the
  cathedral and take the stairs marked **Down to dungeon**. Tab
  displayed the automap with **Level: 1**. Quit Diablo returned to
  the desktop.
* **Dungeon Keeper.** Use the CD data track, decline the DirectX 3
  update and keep the default installation directory. Setup also
  finishes with the update accepted, with a Sound Blaster 16 and without
  a sound card, on the 486 and P-MMX builds (23 December). Its log ends
  with the start of `ctdetect.exe` then, long before "Setup Complete".
  Enter pressed once more while files are copied asks "Exit Setup". Run
  `"C:\Program Files\Bullfrog\Keeper\Keeper95.exe"`. After the
  intro, Start New Game opened the campaign map. Selecting the
  first flag loaded the dungeon heart and the treasure room
  tutorial with 2,500 gold. The camera scrolled with the arrow
  keys. The mode log showed 320×200 for the intro, 640×480 for
  the menu and 640×400 for the level, all at 8 bpp. Leaving the
  level returned to the map, then the menu. Quit restored the
  desktop. This checks the installed game without CD audio.

#### Diablo restart on QEMU

In a separate [B10](plan/games.md#b-games) check, use the installed
1.08 game with its CD and start a single-player Warrior. Save in
Tristram, walk away, load and check that the original view returns.
Quit to the desktop and start Diablo again in the same session.

On d9baafc (PMMX build, QEMU 11.1.93, Pentium III, 64 MiB, standard
VGA, sound off) the save, load and first exit worked. The first launch
started a second Diablo process and entered DirectDraw at 640x480x8.
On relaunch the launcher returned 0, but neither event appeared in
the log and the desktop remained visible for the full 15-second menu
wait. Waiting five extra seconds before relaunch gave the same result.

On the B11 PMMX build (59ba803) the same failure followed a successful
restore. A diagnostic KERNEL32 traced a handle and a view each for
the launcher and the child on `Reload-C:/DIABLO/DIABLO.EXE`. The
launcher dropped both references. The child dropped one and exited
with 0. The second launcher found the old mapping with one reference
and exited with 0 without starting another child.

KERNEL32 now tracks which process mapped each view and releases its
shared views on exit. W32TEST check 144 keeps a parent view live
while a child leaves its view mapped. The focused check failed when
recreating the mapping before the fix and passed afterwards.

With the rebuilt KERNEL32, the save changed, the walk changed the view
and loading restored it. After five seconds on the desktop a second
launch started a child, set 640x480x8 and displayed the main menu.
Escape returned to the desktop. Both launch attempts returned 0.

A first attempt skipped past the menu during intro skips. The repeat
sampled the menu every 120 ms and spaced out Space presses by at least
2.5 seconds, with a 28-second menu limit.

#### Diablo against Windows 98 SE

On 24 December the same CD went through the same steps on win98rw (PMMX
build) and Windows 98 SE: QEMU 8.2, Pentium MMX, 64 MiB, Cirrus, Sound
Blaster 16, a desktop of 800x600 in 16 bits. The steps: setup from the
CD, the films, the menus, a new Warrior, the character sheet, Tab in town
("No automap available in town"), save, walk, load, quit, a second start,
the hero list, "Save File Exists", dungeon level 1 with its automap, save
and quit.

A save made on SE loads on win98rw. In the same place the two pictures
differ only where torches burn and the hero moves. The recorded music and
effects have the same levels.

Three things differed and are fixed:

- Up on the first item of the main menu did not go round to Exit Diablo.
  The game asks `GetNextDlgGroupItem`, see
  [Dialogs and menus](testing/win32.md#dialogs-and-menus).
- The pointer stayed where the desktop had it when the game set 640x480.
  See [the pointer and mode changes](testing/win32.md#the-pointer-and-mode-changes).
- The setup's folder list had no floppy drive, no drive labels and not the
  disc's own icon. See [Drives](testing/shell.md#drives).

Not tried: multiplayer, levels below the first.

#### Game regressions on 29 December 2026

[Plan item 21](PLAN.md#scheduled-runs) used the [PMMX build
at c106fd35](testing/boot.md#laptop-profiles-on-29-december-2026)
and QEMU 11.1.93. Use a fresh disk overlay per test. Check the
[nested drivers](#rally-on-the-29-december-build) when moving the system
onto an older installation.

For B10 use a Pentium III, 64 MiB, standard VGA and disabled sound.
The Diablo 1.08 installation already had one saved Warrior. Enter on that
row loaded the existing hero. Move down to New Hero first. Create a
Warrior named LAB. Two slots were present after saving. Walking changed
the view, Load restored it and Quit returned to the desktop. Wait five
seconds on the desktop. The second launch reached the menu in 3.49 s.
Both launches returned 0. The normal scene, save and exit checks passed.

For the comparison, attach the same installed game as a second IDE
disk and the 668592128-byte CD as E: on both systems. Start at
800×600×16 on a Pentium MMX with 64 MiB, Cirrus and SB16. Run the
two guests separately. Load the same existing Warrior, wait in
Tristram, quit, check for the desktop and launch again. Both systems
showed the 640×480 game and returned to the 640×480 desktop twice.
Both launchers returned 0 twice.

| One paired run | win98rw | Windows 98 SE |
|---|---:|---:|
| Launch to first menu | 15.22 s | 16.84 s |
| Selecting the Warrior to the town check | 3.89 s | 10.72 s |
| Relaunch to menu | 10.17 s | 11.30 s |
| Town audio RMS, signed 16-bit samples | 1740 | 1850 |

The host times include intro skips and screen detection. They do not
measure frame rate. Wait four seconds before the first Space and five
between presses. Stop skipping at the menu.

The mean absolute difference per RGB channel between the two systems
was 0.057 at the first town sample and 0.032 three seconds later
(0–255). Sound was active on both. Compare the five complete
half-second blocks of stereo output inside each three-second interval.
The blocks start on the audio stream's time grid and can sample
different parts of a sound.

The following controls used the Pentium III profile, standard VGA,
64 MiB and sound off. Keep the scene and exit checks unchanged when
adjusting the input sequence.

| Game | Steps on a clean overlay | Return codes |
|---|---|---|
| Dungeon Keeper | Wait for the menu to settle. Move until Continue Game is highlighted. Enter level 1, scroll, leave via Options, quit and relaunch. Check the button highlight before each click. | 0, 0 |
| Need for Speed II SE | Load the saved replay, verify movement, quit, relaunch and drive. | 0, 0 |
| Need for Speed III | Watch the Hometown replay, quit, relaunch and drive the Corvette. A longer Enter press at Single Player skipped past the name prompt. The repeat used 75 ms and checked the name and setup screens. | 0, 0 |
| Worms Armageddon | Start a quick match, pause, quit the match and confirm. Return to the main menu. Click Quit, then play the new recording. | 1215, 0 |

In Worms, Escape returned from Single Player to the main menu. A
second Escape left the process running on win98rw even after a 2.5 s
delay before the key and a 24 s wait for exit. On Windows 98 SE the
same installation also stayed in the menu four seconds after Escape,
both on a fresh launch and after a quick match. Clicking Quit returned
1215 in both SE runs. SE used a Pentium III with 64 MiB, Cirrus and
SB16. The two waits differ, so only the menu actions are comparable.

Check the highlighted Quit button before clicking it. Require 1215
for that exit and one new nonempty `.WAgame` file. On win98rw, launching
that file with `/play` showed the playback clock and returned 0. Both
exits reached the desktop. The older keyboard run returned 27 on its
first exit. Keep that result separate from a click on Quit.

### Startup failures on QEMU

The [B11–B14 checks](plan/games.md#b-games) used d9baafc (Pentium MMX
build), QEMU 11.1.93, Pentium III, 64 MiB, standard VGA, IDE and SB16
with silent host audio. Each started on a separate disposable disk.
The repeats below replace selected modules on those disks. The private
[game runner](TESTING.md#reusing-win98helpers) checks for the recorded
failures. If one disappears, check the new outcome before claiming a pass.

#### Colin McRae Rally kernel panic

Run `D:\SETUP\SETUP.EXE` from the data CD, choose Full (510 MB),
the default directory and Other – Auto detect. Keep the CD mounted.
Start `C:\CODEMA~1\CMRALLY\RALLY.EXE` from the desktop session,
then reboot the same disk and repeat. With the prepared installation,
run `../win98helpers/games.ps1 run colin -Boot` from the repository root.

On **both boots** the process started, the loader reported
`IOSLINK.VXD` loaded and the kernel stopped with
`PANIC: kernel general protection (vector 13)`. Both logs recorded
`CS:EIP=0008:0000000c` and `err=eb7c`. Neither run produced a process
exit or reached a stage. The load message establishes the order of
events. The first failed operation was earlier than the fault.

A PMMX rebuild of the kernel, W16HOST, WINMM and DDRAW from
110ddef on the same installation reproduced the panic twice. With
`W98RW_LINKS=1`, `W98RW_IOSLOG=1` and temporary logging in
`c_register` and `dioc.c:send`, the first service was IOS 10h:07h.
IOSLINK passed a stack DRP with no load groups, no event routine
and a non-null linkage block. IOS returned DRP_INVALID_LAYER (4)
without filling that block. Dynamic initialisation still succeeded.
DIOC_OPEN returned 0. The next DeviceIoControl (80E9h) faulted with
an ISP_GET_DCB packet (function 7, drive 3) on the stack.

With the [linkage-only request](cleanroom/ios.md#5-registration-ios_register)
supported, IOS logged success for ISP_GET_DCB, ISP_CREATE_IOP and
ISP_DEALLOC_MEM. The intervening IOR function 0Fh still returned
IORS_INVALID_COMMAND (16h). IOSLINK unloaded and DirectDraw switched
to 640x480x8. IOSTEST check 9 compares the same drive lookup through
a client and a layer driver.

On two boots without tracing, launch from the desktop with a
scheduled Enter after 13 seconds. Both runs returned 0, Ctrl+Esc opened
Start and the serial agent replied. One capture shows the Codemasters
splash. Neither run establishes that a menu or stage works. The private
panic detector expects a fault, so check process status and desktop
input separately.

On a disposable 86Box atirefse child (Pentium MMX, 64 MiB,
Rage Pro PCI), mount the same filesystem ISO as drive D. Windows
98 SE had 380 MB free. A smaller installation completed in the
default directory with Other – Auto detect and without installing
DirectX, DirectX Media or Indeo from the CD. The shortcut opened a
Colin McRae Rally window and Explorer responded afterwards. Starting
`RALLY.EXE` directly in Explorer showed "This application may only
be run from the original disc." No SE exit code was collected. This
is a startup control with different hardware and installation size.
It does not establish which IOS status SE returned.

Back on QEMU with KERNEL32 from 63d097a and `W98RW_TRACE=1`, delay Enter until
30 seconds. The game exited with 0 before any input. After controller
enumeration and font loading the last application diagnostic reported
an open failure for `NEW_FE\IMAGES\SLIDER\SLIDEBIT.BMP`. This is a
second problem after the IOS fix. A read-only comparison of FAT short
names under CMRALLY found only one SE entry absent on the prepared
win98rw disk. It was this 671-byte file. The 655-byte `SLIDEB~1.BMP`
was present on both.

Repeat Full on a clean win98rw desktop with the same CD. Log the
KERNEL32 open and path calls for the slider directory and read back
the files via the serial agent. Setup first wrote `SlideBit.BMP`. It
then opened and deleted the absent `SlideBit036.bmp` before copying
that file. With no long name to resolve, the native FAT service
truncated the literal to the existing 8.3 name. The delete (428h,
operation 2) succeeded, taking the first file with it. Only the new
655-byte file was left under its numbered alias.

Reject unresolved components longer than 8.3 in the native Win32
FAT calls. Creation still receives a short basis and a separate
long name. On the repeat the delete returned error 2. Reading back
both files after the copy gave 671 and 655 bytes, with the latter
unchanged by SHA-256. Setup reached Finish. Both sizes and hashes
were the same on the desktop after closing Setup. In a focused run of W32TEST 87 and 145 the
old kernel failed 145 on the delete and the new one passed both.

On another disposable disk with the same build, add only the missing
bitmap from the SE installation of the same CD. The game displayed
the main menu. Enter opened Championship with a Subaru Impreza WRC,
automatic transmission and Continue selected. The trace also contains
repeated wave stream setup errors. Audio quality was not checked.

Repeat without tracing on a fresh disk with the same bitmap.
Choose Championship, accept the default car, transmission and name,
then select Continue in the New Zealand service area. The display
changed to 800x600x16. Wellsford loaded and the countdown reached
GO. The stage looked almost monochrome. Escape opened and closed
a dark panel with no readable text. The first harness stopped on
an invalid QEMU key name after that.

On a second fresh disk repeat to GO. Hold Up for 11.5 seconds,
release and hold it again for 12.5 seconds. The car passed the
start and fence posts, and a bend indicator appeared. Holding
Right for 1.25 seconds after accelerating took the car to the
right fence. The pause panels still lacked text. Alt+F4 did not
exit. The harness stopped the guest while the game was running.

On the 800x600x16 stage the game chose the Direct3D 2 Ramp device.
A diagnostic build logged 51 conversions of indexed textures with
no palette. The rasterizer used the indices as grey levels. Moving RGB
ahead of Ramp in the device list did not change the choice. Omitting
PAL8 from the old texture callback on high-colour targets gave wrong
colours with RGB555. Limiting the list to RGB565 alone caused an
access violation before the countdown. Do not apply these restrictions
to other clients. For comparison the RGB device on the atirefse
Windows 98 SE profile offered X888, 8888, 565, 555, PAL4 and PAL8 on
a 565 system-memory target in a Direct3D 2 probe. That profile did
not list Ramp.

On a **dedicated Colin disk**, put `SET W98RW_D3DHAL=1` before
`C:\WINDOWS\W98RW /T` in AUTOEXEC.BAT and reboot. Keep the game on
Other – Auto detect. The same software rasterizer is available through
the [HAL interface](directx/d3d.md). The stage now uses 640x480x16 and
the indexed textures have palettes. The blue car, green vegetation,
timer and white and yellow lettering on the pause panel are visible.
Keep the normal DirectDraw defaults for other games.

On the earlier disk with one bitmap restored, hold Up past GO, then
press Escape. Choose Quit Game, confirm Yes and wait for the main
menu. Select Quit there. With the SB16 and diagnostic D3DIM the game
faulted in QMIXER.DLL at 18006097h reading 26E374C0h. After dismissing
the error the process returned C0000005h. Ctrl+Esc and the serial
agent responded. The earlier wave stream errors alone do not prove
what caused the fault.

On the new Full installation (aaf0ab0), take a clean child, remove
the setup trace and use the regular PMMX KERNEL32 and D3DIM with
the software HAL and SB16. Reboot and check the two files again.
Both matched the earlier readback and the two files on the SE child
by SHA-256. The car reached 74 mph at Wellsford and a bend indicator
appeared. Pause at 00:13.39. All five menu items were readable. Use
Quit Game and Yes to leave the stage before the finish.
Back in the main menu press Left from Championship and select Quit.
This time there was no exception or error dialog. PLAY.EXE forwarded
the game's exit code 13 (decimal). Ctrl+Esc opened Start and the serial
agent responded. A separate child of the same Full install with
`W98RW_SOUND=none` also drove, paused and returned 13 via both menus
without an exception. Start and the serial agent responded again.
This checks a user-initiated quit during a stage. The meaning of 13
and the result after crossing the finish line remain unverified.

#### Rally on the 29 December build

Use the Full installation and the [PMMX system disk](testing/boot.md#laptop-profiles-on-29-december-2026)
at `c106fd35`, QEMU 11.1.93, Pentium III, 64 MiB, standard VGA, SB16
and the same data CD. Keep `W98RW_D3DHAL=1` on this disk. Check the
671-byte and 655-byte bitmaps in the guest before starting. The SHA-256
prefixes were F20109A4920A083D and A530CF48BE4B6497 respectively.

When updating an installed disk, refresh the matching system modules
under `WINDOWS\DRIVERS\SOUND`, `WINDOWS\DRIVERS\DISPLAY` and
`WINDOWS\SYSTEM32\DRIVERS` as well as `WINDOWS` and `WINDOWS\SYSTEM`.
Keep the installed game, configuration and third-party drivers intact.
The two top-level directories alone gave a mixed build on this disk.
Both attempts reached the splash and then raised C000008Ch at
BF618094h in the data section of WINMM.DLL. Replacing the nested drivers
from the same CI disk and checking the copies by SHA-256 allowed the
race to start. No change to WINMM was required.

Select Championship, keep the Subaru Impreza WRC and automatic
transmission and select Continue at Wellsford. The stage ran at
800×600×16. After holding Up for 14 seconds the blue car reached
68 mph in fourth gear with a left bend indicator visible. Pause at
00:31.63 showed all five choices. Choose Quit Game, Yes, then Left
from Championship and Quit. The game returned 13 again. No exception
was logged. Ctrl+Esc opened Start and the serial agent answered a file
query. The log records the SB16 at 220h on IRQ 5 and the MMX DirectSound
mixer. The host output was silent. This run ends during the stage.

For the Windows 98 SE control use the same QEMU CPU, RAM, SB16,
game files and ISO, with Cirrus video. Attach the installed disk
as D: and the CD as E:. Start `D:\CODEMA~1\CMRALLY\RALLY.EXE` in
its own directory. The first launch failed with error 1157 because
the installation's `QMIXER.DLL` was in the system directory on D:.
Copying that file into the disposable SE system directory allowed the
process to start. SE could read the attributes of `E:\SETUP\SETUP.EXE`.
The game requested the original disc and returned 2000000Ch.
Stage graphics, sound and speed cannot be compared with SE using
this CD image.

#### 486 and Pentium MMX without the software HAL

Use 86Box 7.0 b11669 with 64 MiB, IDE and an ATAPI CD. These are
emulated PCs. The 486 profile selects Am486DX4 at 75 MHz on 486sp3c
with S3 Trio64V2/DX PCI. The BIOS banner instead identified a DX2
at 80 MHz. The Pentium MMX profile selects Tillamook
at 266 MHz on 56a5 with ATI Rage Pro PCI. Use the same profile for
Windows 98 SE and win98rw. On the latter use the CPU-specific loader,
kernel, Win32, display and sound modules built at 3b0db7f over the
private game disks. For 486 use the 486 system image for the remaining
common binaries. Leave `W98RW_D3DHAL` and `SoftwareHAL` unset.
On the Pentium MMX load ATIR3.VXD and ATIR3.DRV from SE and enable
the **driver's DirectDraw** callbacks with `W98RW_DDHAL=1`.

Start `C:\NFS5\PORSCHE.EXE` and `D:\CODEMA~1\CMRALLY\RALLY.EXE`
from their own directories. Use the same installed files on both
systems, including the 671-byte SLIDEBIT.BMP and the Colin data CD.
SHA-256 prefixes are D1E6E662E3BD2C12 for Porsche, E9C0CE751B551BC6
for Rally and F20109A4920A083D for the bitmap. Use distinct FAT serial
numbers for the two game volumes on win98rw. With duplicate numbers
the kernel left both volumes to DOS. Porsche complained about swap
space before the graphics check. With separate numbers the swap file
grew to 77 MiB on the 486 and 79 MiB on the Pentium MMX.

Check `IDirectDraw7::GetCaps` for the driver and enumerate devices
with `IDirect3D7::EnumDevices`. Check `D3DDEVCAPS_HWRASTERIZATION`
on each device. On Rage Pro both systems set `DDCAPS_3D`.
win98rw logged ATIR3D32.DLL as the DirectDraw HAL but only enumerated
RGB Emulation in Direct3D. SE additionally offered Direct3D HAL with hardware
rasterization. The probe ran independently of the games.
On the 486 both systems cleared `DDCAPS_3D` and enumerated only
RGB Emulation. The device list alone does not establish which call
failed in Porsche.

| Profile and game | win98rw | Windows 98 SE |
|---|---|---|
| 486, Porsche | Could not initialise 3D graphics hardware. OK returned 1. | Same dialog and return to the desktop after OK. |
| 486, Colin | Illegal instruction at 004D655Fh after IOSLINK unloaded. Exit C000001Dh. | Reported that the original disc was missing. See the CD limitation below. |
| Pentium MMX, Porsche | DX7 error DDERR_INVALIDPARAMS (80070057h) at `dx7dev.c` line 386 before the splash. | Splash, then back to the desktop without a visible error or menu. |
| Pentium MMX, Colin | Access violation at 005068C3h reading FFFFFFFFh. | Requested the original disc. OK returned to Explorer. |

On win98rw run each game from the desktop. Both Colin faults also
occurred before the shell with W32RUN. The Pentium MMX Porsche dialog
did not close with Enter, Space or Escape. Stop that run and use a
fresh boot for Colin. On SE use START /W or launch Rally in Explorer.
On the SE 486 the BIOS required LBA mode for the two hard disks.
Without the DOS CD driver, Explorer showed C: and D: only. With
OAKCDROM.SYS and MSCDEX it showed Colin on E: but DIR could not find
`E:\SETUP\SETUP.EXE`. Rally reported a missing disc in both cases.
Afterwards, opening E: in Explorer faulted in KERNEL32.DLL at
0167:BFF9BB5E. This is not a reliable check of the game's behaviour
with a readable original CD.
These are startup results. They do not establish hardware rendering,
frame rates, stage colours or pause behaviour in a race.

#### Rage Pro Direct3D on Pentium MMX

Repeat on the 56a5 configuration above (86Box b11669, Tillamook
266 MHz, 64 MiB, Rage Pro PCI). The PC and card are models in 86Box.
The guest uses the retail ATI driver and the new
[execute-buffer HAL path](directx/d3d.md#display-driver-hal).
Load ATIR3.VXD and ATIR3.DRV, set `W98RW_DDHAL=1`, leave both software
HAL switches off. Use `W98RW_D3DTRACE=1` to distinguish HAL enumeration,
context creation and drawing. The 2bb23ad PMMX build SHA-256 prefixes were
37BD238C9F3467AE (DDRAW), 747BAE3574C77986 (D3DIM) and 292FC02D8AC34809
(D3DTEST). The 486 build was compiled only.

On SE the restored desktop was 640x480x8. Creating a HAL device on the
default-format offscreen surface returned DDERR_NOPALETTEATTACHED.
Switch the desktop to High Color (16 bit) on both systems. Both now
report 3556608 bytes of video memory and advertise the HAL GUID with
hardware rasterization. Run the same standalone DX7 probe on both,
then repeat on win98rw with `D3DTEST /H`. These checks use a 128x128
RGB555 target in local video memory. The driver accepted ContextCreate,
SceneCapture, RenderState, TextureCreate and RenderPrimitive. The
86Box trace shows writes to the Rage Pro registers between RenderState
and RenderPrimitive returning. The pitch was 256 and the green mask
03E0h on both systems.

| Readback after EndScene | win98rw centre / corner | Windows 98 SE centre / corner |
|---|---|---|
| Green triangle on blue | 83E0h / 001Fh | 83E0h / 001Fh |
| White triangle with red 16x16 texture | FC00h / 001Fh | FC00h / 001Fh |

The game comparisons use the earlier SE runs above with the same game
files. The SE game runs started on the restored desktop. The pixel
comparison explicitly used 16-bit colour on both desktops.

- Porsche previously stopped with 80070057h at dx7dev.c line 386.
  With the driver it now creates two D3D7 HAL contexts at 640x480x16,
  the second with a Z buffer. It submits textures of 128x128, 8x8
  and 128x128 and three two-triangle batches. Each RenderPrimitive
  returned handled and DD_OK. After the splash PORSCHE.EXE faults at
  004DF01Eh with a reported read of FFFFFFFFh. The splash stayed on
  screen. SE returned to Explorer after the splash. Neither run
  reached a menu with the original disk import. See the
  [VFAT retest](#porsche-save-template-on-vfat).
- Colin McRae Rally from D: still fails at 005068C3h, before
  ContextCreate, on the two-disk startup check. SE asks for the original
  disc. For the gameplay check use the installed Colin disk itself as C:,
  with the matching SLIDEBIT.BMP and the CD on D:. These are different
  setups. There is no SE run of this stage with the available disc.
  The 8-bit front end selects the D3D2 Ramp device. Championship with
  the default car and Continue at Wellsford creates a D3D2 **HAL**
  device on a 640x480x16 back buffer with Z.
- The first indexed texture (256x128) exposed a missing piece of the
  surface interface. TextureCreate returned success, then ATIR3D3D.DLL
  faulted at B923AD10h before the first RenderState returned.
  DirectDraw kept the application's palette but left lpDDPalette null.
  With the palette interface and colour table published, the trace
  shows PAL8 textures, successful RenderPrimitive batches, the countdown
  and a moving car.
  The first drive reached 36 mph. Escape displayed five readable
  commands. Quit Game, Yes and Quit returned to the desktop. This tests
  a voluntary quit. The finish line remains untested. A second clean
  boot with the final DLLs repeated the drive, pause and return to
  the desktop. ContextDestroy reported success after 68684 batches.
  Broad bands obscured parts of the scenery and car on this build.

##### Rally coordinate wrap on Rage Pro

The software rasterizer's guard band allowed projected x up to 8000
pixels from the viewport centre. At 640x480 the driver received a
triangle at x = 3842, 8320, 8320. The corresponding Rage Pro XY writes
were 3C08F4F6h, 8200E18Dh and 8200E649h. The high word holds signed
quarter pixels. 8200h decodes to -8064 pixels, so a triangle entirely
to the right crossed the screen.

In 1dbffb2 the execute-buffer HAL clips transformed geometry to the
viewport before projection. The software path keeps its guard band.
In the sampled XY writes the horizontal range changed from
[-8179.75, 8188.25] to [0, 642]. Repeat the installed C: run above.
The car and road were visible without the broad bands at the countdown
and while driving (23 mph). Escape showed all five commands. Quit Game,
Yes and Quit returned to the desktop. ContextDestroy succeeded after
82852 batches. The finish line and frame rate were not tested.

The expanded PMMX `D3DTEST /H` used a 512x128 video-memory target.
A triangle crossing the right edge left the sample at (64,64) blue
(001Fh) and covered (384,64) in green (83E0h). The original two checks
also passed. Both 486 and PMMX targets compiled.

##### Porsche save template on VFAT

On the same PMMX setup, launch Porsche 3.0 from C:\NFS5 (archive
SHA-256 prefix B8844D8388C0749C, executable D1E6E662E3BD2C12).
A debugger on SE reported first- and second-chance C0000005h at
004DF01Eh reading FFFFFFFFh, matching win98rw. The apparent return
to Explorer was a crash. On win98rw both searches for
`SaveData\*.sav` returned only `XXDEFXX.SAV` immediately before the
fault. With a populated profile the player list included a bogus
`XDEFXX` entry. Adding another copy of the template as PLAYER.SAV
alone still crashed.

The ZIP importer had uppercased names that fit in a DOS directory
entry. On separate child disks for each OS, add just a VFAT name
`XXDefXX.sav` to the existing `XXDEFXX.SAV` entry. Keep its data,
short name, the other four files and the absence of `player.lst`
unchanged. Both systems now reach Main menu, Select user, with an
empty list. The win98rw trace confirms both searches return
`XXDefXX.sav` and the failed opens of `player.lst` still occur.

For new Porsche imports preserve the spelling of 8.3 names with
VFAT slots. Rebuild older imports or restore the template spelling
on a copy. A second boot with stock win98rw KERNEL32 and the five
SaveData names restored by the importer reached the same screen. The
ATI trace passed batch 4096. No game or driver patch is needed.

##### Porsche profile, race and exit

Use the 56a5 PMMX configuration above, a PS/2 mouse, no DOS mouse
driver and the installed Porsche 3.0 tree with the VFAT spelling fixed.
Use the retail ATI driver on both systems. Leave the software HAL off.

1. Select user opens with an empty list. On both systems the oval hides
   Create and the pointer over it after the animation. The button still
   takes clicks at (320,353) in the 640x480 menu. Enter `mmx`, choose
   the third portrait in the top row and press Done.
2. Choose Single Player, Quick Race, Advanced, 356 A Convertible,
   Côte d'Azur and four opponents in the same car. Start with the Race
   control at the bottom. Accelerate with Up after the countdown.
3. During the race press Escape, Quit, Exit to Windows and Yes. Open
   Start with the mouse. This checks a voluntary exit before the finish.

Both systems drew the car, track, opponents, instruments and pause
commands. Both reached about 40 km/h and wrote a 148040-byte `2MMX.SAV`, two
HUD files, `PLAYER.LST` and a replay. SE recorded `2mmx` in the list
and win98rw recorded `2MMX`. The SE event log recorded exit code 0.
The win98rw driver destroyed the context after 149348 batches with
DD_OK. No frame rate or race result was measured.

On win98rw two input problems affected this test.

- Before 1d63530 the 8042 returned 47h. IRQ 12 was unclaimed and
  the mouse had reporting off. The kernel said `in use`. Checking the
  device status enabled movement and clicks. See [PS/2 tests](testing/input.md#ps2-mouse-with-the-auxiliary-interrupt-already-enabled).
- On a reboot, selecting MMX and exiting from the main menu returned
  code 0 but left the shared cursor count at -26. Start responded to a
  blind click. With e81c0c3 the same profile loaded on a fresh boot,
  Quick Race reached second gear at about 60 km/h and Exit to Windows
  left a visible pointer. It moved and opened Start. PMMX GUITEST /T
  passed on QEMU, including the child process check (212).

The PMMX SHA-256 prefixes were C0A05173D2CD01BE (W98RW.SYS),
E37B0AB38C1EE9D1 (USER32) and 53C30CA616B760D9 (GUITEST). The 486
targets were compiled only. These early runs left Create obscured and
large mouse deltas moved twice as far on win98rw.

##### Porsche menu depth and pointer speed

On the unchanged 56a5 PMMX and the same ATI driver the SE desktop
reported `SPI_GETMOUSE` = (0,0,0) and `SPI_GETMOUSESPEED` = 10.
Porsche did not request acceleration. USER32 reported (6,10,1) and
doubled both components past six counts. With 16a3978 a single PS/2
move of (67,51) from the top left now places the game pointer at the
same point on both systems. [Mouse settings](MOUSE.md) also apply to
relative mouse_event calls. GUITEST /T passed on PMMX QEMU, including
the threshold and default movement checks (213).

SE still hid Create and the pointer over it. On reloading mmx the list
showed its name and an empty portrait frame. The 6960-byte picture file
in SaveData still contained the selected MO3 entry. On a separate
win98rw child with the SE profile, changing just the far depth of
vertices sent to the driver revealed both the button and the picture.

The win98rw trace at the native RenderPrimitive boundary shows why.
With depth writes and LESSEQUAL enabled, the popup at (113,100) to
(527,450) used Z=1. The fill of Create at (246,345) to (396,361),
its lettering and the pointer used Z near 0.9. The driver received
all three draws. A [two-panel test](directx/d3d.md) reproduced the
inverted order without any Porsche data. Before 0185a4a the background
hid the nearer panel. Bounding the far depth on the copy sent to the
16-bit execute-buffer HAL fixed it. D3DTEST /H passed on the PMMX
Rage Pro, including the clipping and texture checks. No driver, layout
or game files were patched. These observations concern 86Box b11669
and do not isolate the physical card from its model.

##### Porsche full Quick Race

Use a fresh VFAT import per system and the selection above. The
stand sends PS/2 mouse and keyboard input. Use Up and steer with Left
and Right according to the minimap, with R to recover when stuck.
The final runs used automated steering. The SE run also tested D,
which did not start the car. Opponent names, starts, collisions and
recoveries varied. The displayed times are game results, not CPU or
frame rate measurements.

| System | Profile in Race Summary | Finish | Position | Exit code |
|---|---|---|---|---|
| Windows 98 SE | mmx | 06:29.87 | 5/5 | 0 |
| win98rw 0185a4a | MMX | 05:33.90 | 5/5 | 0 |

Both returned from the replay to the garage with Escape. Click Exit
and OK to return to Windows. The pointer opened Start on win98rw.
Both wrote a 118312-byte REPLAY.RPL. The name spelling in PLAYER.LST
differed (`2mmx` on SE and `2MMX` on win98rw). PIC16.FSH was
6960 bytes on SE and 117944 on win98rw. Both files identified MO3 and
the 6912 bytes of 54x64 picture data at offset 48 matched exactly.
On a fresh boot from the win98rw race disk the list displayed MMX,
the chosen portrait and Create. Hovering over Create turned it yellow
and left the pointer visible. See the profile checks below for both
file differences. The PMMX SHA-256 prefixes were 9845AA7EEF4293F3 (D3DIM),
99663F49654208B8 (USER32), CA540F07A0A33FEE (D3DTEST) and
2DDAB343DD55B70E (GUITEST). The 486 targets were compiled only.

##### Porsche profile files

Use the PMMX Rage Pro setup above with a fresh VFAT import. Create
`mmx`, choose the third portrait (MO3), click Done and exit from the
main menu. Compare SaveData before racing so that race progress cannot
affect the comparison.

- The game created `2mmx.sav`. Before d6f3a74 Win32 file enumeration
  returned only the uppercase DOS alias. Porsche then rewrote
  PLAYER.LST with `2MMX` and the save retained the template name
  `XXDefXX`. SE stored a VFAT entry for the original spelling even
  though the name fit 8.3. Preserving that spelling alongside
  `2MMX.SAV` fixed both the list and the save. The picture still
  differed.
- Porsche wrote 117944 bytes to PIC16.TM1 and renamed it to PIC16.FSH.
  The 6912 picture bytes at offset 48 already matched SE. The extra
  record at 6960 had type 6Eh and count 3630h. The heap trace showed
  adjacent allocations of 28C0h and 3630h bytes. The first DWORD
  beyond the first buffer held the next block's size. Clearing
  discarded headers on coalescing had no effect. In a separate
  diagnostic build, placing 17 at the boundary changed the count to
  17 and the file size to 7104 even with the default portrait
  (`6960 + 8 + 8 * 17`). With 13872 the same calculation gives 117944.
- A HeapAlloc probe on SE measured a four-byte gap between the two
  requested payloads. The probe compared returned addresses and
  HeapSize values. It did not inspect SE heap internals. The normal
  win98rw heap now leaves a zero DWORD after each DWORD-rounded
  payload on allocation and in-place resize. This compatibility
  measure keeps the count clear without changing HeapSize. It can
  cost an extra 16 bytes for a block at an alignment boundary.

On the same 86Box 56a5 PMMX with the native ATI driver, the six
files matched byte for byte after exit (code 0 on both systems).
After a reboot win98rw displayed `mmx` and the selected portrait.
Continue and a second exit returned 0 with all six files unchanged.
These checks used new profiles. See the [later full race](#porsche-finish-and-replay-after-the-profile-fixes) below.

| File | Earlier win98rw | win98rw d6f3a74 + 14c3d48 and Windows 98 SE |
|---|---|---|
| PLAYER.LST | `2MMX` | `2mmx` |
| 2MMX.SAV | 147877 bytes | 147873 bytes |
| PIC16.FSH | 117944 bytes | 6960 bytes |
| MMX1.HUD, MMX2.HUD | 2400 and 520 bytes | 2400 and 520 bytes |
| XXDEFXX.SAV | 147836 bytes | 147836 bytes |

The SHA-256 prefix of PIC16.FSH was E7A671A6F21093D4. W32TEST
([148 and 149](testing/win32.md)), CONTEST, DBGTEST and GUITEST
passed on PMMX QEMU. The PMMX binary prefixes were 13B94C7396B9BBBE
(W98RW.SYS), 5FEA6CC2F831EC9E (KERNEL32) and 341766FDE216827F
(W32TEST). The 486 targets were compiled only.

##### Porsche finish and replay after the profile fixes

On win98rw 15ecc97 repeat the full Quick Race above with a fresh
`mmx` profile, portrait MO3 and the native ATI Rage Pro driver.
The 86Box configuration was 56a5, Pentium MMX 266 MHz and 64 MiB.
W98RW_DDHAL was enabled and W98RW_D3DHAL was unset. The six driver
files ATIR3.DRV, ATIR3.VXD, ATIR3D16.DLL, ATIR3D32.DLL, ATIR3HAL.DLL
and ATIR3D3D.DLL matched the SE image byte for byte.

1. Finish Côte d'Azur. The summary showed `mmx`, 5/5 in 06:15.46.
   The earlier SE reference was 5/5 in 06:29.87. Opponents and
   recoveries differed. This is a functional test.
2. Press Space twice, click the floppy disk on the replay bar and
   save as `mmxfin`. Escape returned to the garage. Exit and OK
   returned 0. The desktop pointer opened Start. Both MMXFIN.RPL
   and REPLAY.RPL were 118312 bytes with identical SHA-256 prefix
   A3845176F6BAD90B. SE's own race produced a different 118312-byte
   REPLAY.RPL (94FD6ED82A3EF3AF).
3. Reboot, check the portrait and name, click Continue, then exit
   from the main menu as in the SE reference. The garage exit left
   a 147982-byte save with four ID_COMBOBOX slider entries and one
   ID_MERGEDLISTCOLOR slider entry. The main menu exit replaced
   these with ID_USERSELECTBOX and updated the section length.
   The 147873-byte save, both HUD files, PLAYER.LST (`2mmx`) and
   PIC16.FSH (6960 bytes) now matched the five SE files exactly.
   Both replay files were unchanged.
4. On another boot choose Load Replay, select `mmxfin`, click Load,
   watch the car move and change the camera. Escape returned to the
   replay list. Cancel, Exit and OK returned 0.
5. On a disposable SE disk import only the five profile files from
   the garage exit and MMXFIN.RPL. SE's Registry Checker restored
   its registry and restarted before import. The selection showed
   `mmx` with the portrait and Create still hidden. Only `mmxfin`
   was listed initially. Playback, camera switch and exit 0 worked.
   On both systems clicking Summary during loaded playback did not
   display the standings. The times above come from the actual
   finishes. Only a portion of the replay was watched.

After playback the five profile files and both replay files matched
byte for byte across systems. The save now contained ID_LISTBOX
and measured 147867 bytes. MMXFIN.RPL was unchanged. Both systems
wrote REPLAY.RPL with bytes at offsets 2216 and 2217 changed from
90h and 01h to zero compared with the named recording. The SE run
generated this file independently from the imported recording.

#### Other startup failures

The repeat used the same d9baafc disks with the PMMX kernel,
W16HOST, WINMM and DDRAW rebuilt at 59ba803 (main fde0b62 plus
coordination and B11). Diagnostic runs also used KERNEL32 from
63d097a and `W98RW_TRACE=1`. SE comparisons below use disposable
86Box atirefse disks (Pentium MMX, 64 MiB, Rage Pro PCI). The QEMU
runs used standard VGA, so this is not a matched graphics test.

* **System Shock 2** (`shock2`). With the CD mounted, start
  `C:\SHOCK2\SHOCK2.EXE` from the copied tree. Both launches
  faulted at `00a7:0042424c` and exited with `0xC0000005`.
  The repeat read C019F284h both times. The same build's kernel
  symbol table places `idt` at C019F280h, so the read is inside
  the first interrupt descriptor. Keep kernel access unchanged.
  Separately, on a clean desktop with the same CD, `D:\SETUP.EXE`
  reached 100% preparing InstallShield. Despite the missing
  `CTL3D.DLL`, WinExec returned 33 for the temporary `._MP` and
  `_ISDEL.EXE`. The child loaded `ZDATAI51.DLL`, failed to load
  `_ISUSER.DLL` (error 2), then loaded `_WUTL951.DLL`. No install
  choices appeared. On aaf0ab0 the same sequence ended with the
  first W16RUN exiting with 41. After more than a minute there was
  still no wizard on Alt+Tab. Ctrl+Esc opened Start.

  A diagnostic USER32 build logged SendMessageA calls and returns.
  A probe used Toolhelp and EnumWindows at 18 and 42 seconds after
  launching Setup. The temporary `._MP` was still running
  with one thread. Its three top-level windows (InstallShield_Win,
  ISINSTALLSCLASS and DlgcacClsName) were all hidden both times.
  The last logged application SendMessageA was 040Ah to its own
  ISINSTALLSCLASS on the same thread and returned 0. The trace does
  not show a pending cross-thread send at that call. The isdelete
  window in the other W16RUN was hidden too.

  On SE the same CD reached Welcome, Choose Destination Location
  and Install Options. With 376.3 MB free the choices were Minimum
  (188.3 MB), Typical (312.6 MB, selected) and Full (503.2 MB). Back,
  Cancel and Exit Setup returned to the desktop.

  **InstallShield broadcast.** On QEMU the child was waking every
  100 ms in a message wait. Tracing inside USER32's `xsend` caught
  the broadcast that logging individual sends missed. For registered
  message C008h the initial W16RUN thread (100203h) answered at
  windows 4034h and 4010h. The next send to 4030h stayed in
  `X_WAIT` with that thread already gone. The broadcaster kept the
  next window pointer across a callback that could destroy it.
  The process cleanup could clear outstanding sends but could not
  answer a new one to the old window.

  Synchronous and callback broadcasts now use the existing
  `EnumWindows` handle snapshot and look up each live window before
  sending. GUITEST 211 creates three windows. The first recipient
  destroys the middle one and the other survivor must still receive
  the message. The isolated check returned 211 before and 0 after
  on QEMU. The full `GUITEST.EXE /T` also passed with the PMMX
  USER32. No extra DLLs, timeouts or scheduler changes were needed.

  **Installed copy.** With the same CD on a clean QEMU desktop, run
  `D:\SETUP.EXE`, accept `C:\Sshock2` and Typical (312.6 MB). The
  Install Options screen still showed Typical after an attempt to
  select Full. Keep the default program group. DXMEDIA returned
  80004005h (SETUPAPI reported missing SHELL32 ordinal 59, present since B19). Cancel
  the blank Intel codec dialog (no RICHED32.DLL or RICHEDIT class)
  and keep the newer DirectX. Setup reported completion. Both the
  temporary engine and cleanup process exited with 0. The CD panel
  opened with `-setup` and displayed version 1.15.

  On reboot the installed SHOCK2.EXE and D:\SHOCK\SHOCK2.EXE both
  measured 239351 bytes with CRC32 F7C8E429h. Play from the panel
  and a direct launch with the CD mounted both reproduced the copied
  tree's fault at 0042424Ch reading C019F284h. After dismissal the
  game returned C0000005h, Start and the serial agent responded.
  The game menu, a new game and an in-game exit remain unverified.
  Do not expose the kernel's interrupt table to the game.

  **Copy protection.** The disc carries SafeDisc 1. `SHOCK\` holds the
  239351-byte `SHOCK2.EXE`, `SHOCK2.ICD` (2873344 bytes), `CLCD16.DLL`,
  `CLCD32.DLL` and `DPLAYERX.DLL`, and the root `00000001.TMP`. This
  is the file set of the [Carmageddon 2](#windows-programs) CD, whose loader takes ring 0
  through the interrupt table. The fault happens in the loader's
  process, so the game's own code has not been seen to run. The MDF
  image has 793 deliberately bad sectors at LBA 819–10058, and its MDS
  file lists the same 793. An ISO cannot represent their read errors.

  On fa25ce2 (Pentium MMX build, QEMU 8.2, `-cpu pentium,mmx=on`,
  64 MiB) `D:\SHOCK\SHOCK2.EXE` started from the ISO faulted at
  0042424Ch reading C019C284h, again `idt` + 4. On Windows 98 SE on
  the same virtual machine, but with Cirrus instead of standard VGA,
  the same command showed **Cannot locate the CD-ROM: Please insert
  the correct CD-ROM, select OK and restart application**.
  SE does not fault there but refuses the image. The game
  does not start from this image on either system. Letting programs
  read the table would at best lead to the same refusal, and
  win98rw does not offer ring 0 to programs or work around the disc
  check. Continue B12 with a copy that has no copy protection.

  **CD panel.** Running `D:\PANEL.EXE` without arguments also exposed
  a separate fault in KERNEL32. Module32First walked another process's
  module list in the caller's address space. Copy the records from the
  owning process and rebase the name within the copied path. In a
  focused run the child of W32TEST 142 returned 146 before the fix
  and 0 after it. After reboot the panel opened without arguments and
  Quit returned 0. Reopening it and choosing Play still gave the same
  game fault. A further reboot with the executable TLS change below
  reproduced both results. Start and the serial agent still responded.

* **Need for Speed Porsche 3.0** (`nfs5`). Both launches of
  `PORSCHE.EXE` reported that 3D graphics hardware could not be
  initialised and returned 1. The [DirectDraw log](directx/ddraw-games.md#need-for-speed-porsche-30-on-qemu)
  stops after successful enumeration and a caps query without
  `DDCAPS_3D`. With `W98RW_D3DHAL=1` the game drew its splash
  before a null read at 004DF01Eh. No race was verified.
  Separately, `C:\NFS5\3DSETUP\3DSETUP.EXE` failed to load
  `OLEPRO32.DLL` (error 2) and exited with 255.
  On SE import the same private archive into C:\NFS5 on a clean child.
  Start PORSCHE.EXE from that directory. The splash appeared and the
  desktop returned without a visible error or menu. No status code
  was collected. From Explorer run 3DSETUP.EXE. It reported that it
  could not find or open the game key
  `SOFTWARE\Electronic Arts\Need For Speed - Porsche 2000`.
  OK returned to Explorer. This archive alone does not reproduce a
  known working installation on SE.

  On aaf0ab0 with `W98RW_REGTRACE=1`, `W98RW_TRACE=1` and the
  software HAL, the game tried the Porsche 2000, Porsche and Porsche
  Unleashed keys in HKLM. All three opens returned error 2. The game
  created the last key and wrote defaults. After the mode change
  it retried the three opens (2, 2, 0) and successfully queried
  Language from Porsche Unleashed before the same null read. Neither
  a missing key nor the earlier gamma query is a proven cause. The
  separate 3DSetup test again exited with 255.

  With the B12 fixes and the software HAL, a file trace showed
  two failed opens of `SaveData\player.lst` (error 2) before the
  null read. The archive and guest each had five files in SaveData
  and neither had player.lst. On another disposable disk, creating
  an empty player.lst let both opens succeed. The same null read
  and exit C0000005h followed. An empty file does not fix startup.

  On a separate child disk, put only `OLEPRO32.DLL` from the local
  [VC6 runtime](VCREDIST.md) beside `3DSETUP.EXE`. It now reported
  the same missing Porsche 2000 registry key as SE. OK returned 1
  and the desktop responded. This explains the earlier 3DSetup
  exit, but the game's null read remains unexplained.

* **Grand Theft Auto** (`gta`). On a clean desktop, start the
  anthology's `D:\SETUP.EXE`. On each of two boots, dismissing
  runtime error 216 at `000031AD` led to repeated errors at
  `00001502`. With `W98RW_APITRACE=1` the last logged imports
  before the first access violation (00404325h) were
  `GetModuleHandleA` and `GetCommandLineA`. The first dialog
  followed `RtlUnwind`. The next exceptions were at 0040267Ah.
  Logging the exception records before dispatch on two more boots
  showed a write to address 4 at both sites (page fault, error 7).
  Setup never exited normally on that build.
  On SE the same CD's D:\SETUP.EXE instead displayed one error saying
  that the Windows version was unsupported. OK returned to the desktop.

  Both SETUP.EXE and its temporary SETUP.tmp declare eight bytes of
  static thread-local storage. KERNEL32 provided only the dynamic
  TlsAlloc slots at `FS:2Ch`. The executable's slot was null.
  Giving the first thread its own data let both programs start.
  The loader now reads the [PE TLS directory](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format#the-tls-section)
  after relocation. The initial thread and each CreateThread worker
  get separate copies of the executable template with zero fill.
  Static DLL slots and TLS callbacks remain outside this change.

  W32TEST 147 returned 147 before the fix and passed afterwards.
  It checks the template, zero fill and isolation from other threads
  and TlsAlloc. On two boots, select Russian in the language dialog.
  Setup showed the same single version error as SE and exited with
  1 on OK. The desktop responded and error 216 did not recur.
  See [GTA on Rage Pro PCI](#gta-on-rage-pro-pci) for the same
  anthology's installed game.

### GTA on Rage Pro PCI

On 86Box 56a5 with Pentium MMX at 266 MHz, 64 MiB and the native
ATI Rage Pro PCI driver, both win98rw and Windows 98 SE rejected
the anthology's Setup with the same version error and exit 1.
The R.G. Origami disc (SHA-256 prefix `03F9F97F3FD0B06F`) contains
the Windows game with Rockstar's 2002 readme.

Run that Setup once in an offline ReactOS 0.4.16 LiveCD guest with
a writable FAT16 disk. Choose English, omit the online DirectX
installer and install to `C:\GTA`. Setup logged success despite the
read-only shortcut destinations. Give each system its own child of
this disk as D: and import the language and control values from the
[game key](testing/games.md#gta-windows-version). Language was 0 and
Control 0 through 9 were CB, CD, C8, D0, 39, 1C, 1D, 2D, 2C, 0F
(hex DWORDs). Start `GRANDT~1.EXE` in `D:\GTA\WINO` directly. This
checks the installed game independently of the repack's launcher.

On 95df16d WinDirect loaded WDIR16.DLL and both GlobalDOSAlloc
calls succeeded. After operation 5 the 32-bit side faulted in
WDIR32.DLL at 01223C3Ch. The CPU reported offset 5 below the
data segment's 400h lower bound. [QT_Thunk](cleanroom/win16-thunks.md#2-kernel32-the-32---16-side)
left the operation number on the flat stack ahead of the saved
pointers. Returning the actual byte count popped by the 16-bit
callee fixed the crash with the null guard still in place.
W16TEST 123 reproduces the misplaced arguments.

Both systems displayed Play, Troy and Liberty City (Gangsta Bang)
at 640×480, then Southwest Park at 800×600. The main menu captures
matched outside the animated logo. On a second win98rw boot the
opening Southwest Park frame matched SE pixel for pixel (PNG SHA-256
prefix `72ED374B755FD6B1`). Up moved the player. Esc and
Enter returned to the score page. Esc to the menu, Esc to the
credits and Esc again returned to the desktop with exit 0.
On win98rw DirectDraw reported ATIR3D32.DLL, 640×480×16 and
800×600×16. This is a WinDirect and DirectDraw test. It does
not exercise Direct3D.

### GTA driving and sound

Use the [same installation](#gta-on-rage-pro-pci) on the two
[86Box profiles](#486-and-pentium-mmx-without-the-software-hal).
On the 486 the BIOS geometry for the second disk did not cover
the large FAT16 partition. DOS skipped it and D: became the CD.
For both 486 runs use a 1000×16×63 disk with the same partition
start (sector 63). Check that every allocated cluster fits before
reducing the disk and partition lengths. The FATs, directories and
data through the new end matched the larger disk byte for byte.

Add an ISA Sound Blaster 16 at 220h, IRQ 5, DMA 1 and 5. Use
`BLASTER=A220 I5 D1 H5 T6` with win98rw's built-in sound driver.
On SE install Creative's Sound Blaster 16 or AWE-32 compatible
driver through Add New Hardware and reboot. Keep Sound 4, Music 3
and Radio. Record stereo PCM from the emulated SB16 after the
card mixer, with the stream rate at each change. This excludes
host volume, hard disk noise and the wall-clock speed of 86Box.

Select Troy and Gangsta Bang. Walk towards the parked car with Up,
enter with Enter, accelerate with Up and turn with Left. Check the
radio by matching the recorded signal against the ten MUSIC WAVs.
Use separate three-second windows, compare the change in the best
matching track position with elapsed samples at 22050 Hz and
check the effects separately. Silence at the idle menu is normal.

On e336421 and SE the Bulldog moved and turned, with engine
sound and radio on all four runs. The table gives two positions
in TRACK2.WAV per run, the time between those samples on the
sound card, and the absolute peak of the signed 16-bit city mix.

| Machine | System | Track positions (s) | Elapsed (s) | Peak | Exit |
| --- | --- | --- | ---: | ---: | ---: |
| 56a5, native Rage Pro | win98rw | 276.337 → 300.283 | 23.946 | 10922 | 0 |
| 56a5, native Rage Pro | SE | 78.977 → 93.127 | 14.150 | 5486 | 0 |
| 486sp3c, S3 without 3D | win98rw | 69.426 → 154.324 | 84.898 | 10922 | 0 |
| 486sp3c, S3 without 3D | SE | 277.030 → 353.216 | 76.190 | 5486 | 0 |

On the 486 at 800×600 both systems responded slowly and short key
presses could be missed. Hold the keys and use F11 to switch to
320×200 for driving. The S3 driver on SE offered 15 and 32 bits.
win98rw also offered 16. Driving and radio continued at 15 bits
on SE and 16 on win98rw. During the switch on SE, 8169 consecutive
stereo frames (0.37 s) repeated the output from 16384 frames
earlier. No such repeat occurred in the win98rw capture. This was
one switch per system in fast-forward mode. Frame rates were not measured.

On the 486 the SB16 master, voice and output gains were 1, 1 and 1
on win98rw and 0.501, 0.501 and 2 on SE. This accounts for the
6 dB peak difference. [The win98rw driver](../w32/winmm/sb.c)
reads the existing hardware levels at startup.

Esc and Enter returned to the score page. Esc through the menu
and credits restored the desktop. The launcher logged exit 0
and the SB16 output fell silent in all four runs.

### The city of Worms Armageddon

In a recorded match on QEMU's Cirrus card with SE's `CIRRUSMM.DRV`, Windows 98 SE shows a
city behind the land. win98rw showed the plain sky, or a few rows of coloured dots from
whatever was in video memory before. The game keeps the city in a 640x157 surface in video
memory, which it locks and fills once.

`ReadFile` failed with error 998 when its buffer was video memory, and `WriteFile` too.
win98rw maps the frame buffer at F0000000h, where the kernel took no
buffer from a program. A probe that reads and writes 100 to 100,480 bytes in such a surface
passes on SE and failed on win98rw for every size, with `CIRRUSMM.DRV` and with win98rw's own
Cirrus driver. Now KERNEL32 passes the data through ordinary
memory ([disk.md](cleanroom/disk.md#8-win32-programs-the-vendor-api-420h-42fh)). `HALTEST /T`,
`/V` and `/B` check it.

With the change, the same recorded match on QEMU's Cirrus card shows the city in all 12 frames
taken between second 2 and second 24, as on SE, and it stays whole after an explosion.

### Worms Armageddon on Rage Pro PCI

The installed copy of Worms Armageddon 3.6.22.1 ran from C:\GAMES\WA
on the same [86Box profile as Jazz 2](#jazz-jackrabbit-2-on-rage-pro-pci).
The 4,503 game files matched by SHA-256 on win98rw and Windows 98 SE.
With ATI BASE at its defaults, the first Flip succeeded on win98rw.
WA.EXE then stopped at 0040DABF while setting up a dialog. The same
failure occurred with W98RW_DDHAL=0 and with VBE alone. The QEMU
control reached the dialog without this failure.

The last two SendMessageA calls queried WM_GETFONT on the dialog
and its owner. Both returned NULL. A separate CreateDialogIndirectParamA
test on Windows 98 SE showed that a dialog with DS_SETFONT already
returns the template font when handling WM_SETFONT. It returns that
same handle during WM_INITDIALOG and after a later WM_SETFONT with
ANSI_FIXED_FONT. Without DS_SETFONT the query returns NULL. APPTEST
checks these cases. USER32 now keeps the template font with the dialog.

With the regular DDRAW.DLL, ATI BASE, eBMMode=01 and W98RW_DDHAL=1,
Enter advanced past the title and a click on the upper right button
opened the terrain, teams and scheme controls. VBE alone reached the
same screen. On the BASE profile the single player menu also led to
the first turn of a quick match. Worms2D was in the foreground for
11 of the 24 captures. The test stopped during that turn.

A separate run with a diagnostic DDRAW.DLL and BASE took the upper
left button to the single player menu. The last cumulative sample
recorded 111,168 BltFast calls. After resolving the keys for both
Blt and BltFast, 63,909 copies used just the source key. None used a
destination key, both keys or a range. The driver's Blt callback saw
only colour fills. In a separate quick match, between the samples at
82,681 and 131,165 ms, the BltFast count rose by 94,048. The count of
unkeyed copies rose by the same amount. The source key count stayed
at 60,004. No destination key, combined key or range was observed.

On 17.12 (B03) the same files ran from a second QEMU disk (D:\WA) on
the P-MMX build 456fb9978f: Pentium III, 64 MiB, Cirrus, no sound card,
`W98RW_DDTRACE=1`. After the intro stage (a black screen that only Esc
leaves, after a while) came the main menu, the single player menu and a
quick match. Turns, explosions, water and the camera ran until one team
was gone, and the game went back to its menus. The match set the
cooperative level again (flags 4018h, then 4010h back in the menus) and
the display mode each time; no call failed, and there was no
`DDERR_HWNDALREADYSET`. Quit restored the desktop's mode. A second start
in the same session reached the menu again. The taskbar stayed hidden
after Quit until Ctrl+Esc: it had gone behind the full-screen window and
no window became active when the game ended. The shell now looks again
once such a window is gone (SHELL /T check 54).

The same day the BASE PCI profile ran the same flow on the new builds:
splash, menus, a quick match until one team was gone, the menu, Quit
and a second start, with no fault. The colours on screen were wrong
while the game's frames were right: GDI32 wrote the 8 bpp palette only
to the VGA DAC ports, which the Rage Pro does not show in ATI BASE's
modes. GDI32 now gives the colours to the driver's `SetPalette`, red
first (#481); the match and the desktop after Quit then matched the
guest's own captures. The front-end menus then stayed black on screen
and in GDI captures, but drew with `W98RW_DDHAL=0`. VSPROBE showed why:
BASE's Blt callback answers `DDERR_WASSTILLDRAWING` for a copy right
after the fill of its source, and DDRAW passed that to Worms'
BltFast(WAIT) instead of asking the driver again
([busy blitter](directx/ddraw.md#hardware-blits-and-a-busy-blitter)).
With #484 the menus draw on the 86Box screen with the HAL on: logo,
panels, Quit and stars. A capture through GDI inside the guest still
shows them black, because with a hardware flip chain GDI reads the page
it draws on, not the page on screen. Windows 98 SE on the same profile
(ATI BASE from the vendor disk) does the same: the menu is drawn on
screen, the GDI capture is black apart from a sunken edge around the
logo (static 1753). The dialog has `DS_3DLOOK`; for such a dialog SE's
dialog manager turns each control's `WS_BORDER` into
`WS_EX_CLIENTEDGE` (the logo static: style 50020100, extended 224
against win98rw's 50820100 and 24, whose 1-pixel border is black on
black) and gives the dialog `WS_CLIPSIBLINGS` and
`WS_EX_CONTROLPARENT`. USER32 now does the same (APPTEST check 60). VSPROBE on
SE returned the same BltFast, Flip and read-back results; its GetPixel
after a flip gives GDI's own palette colours, never the DirectDraw
palette's; PALPROBE showed why (an exclusive program's DirectDraw
palette reaches only the DAC, GDI's system palette stays the desktop's),
and GDI32 now does the same
([ddraw.md](directx/ddraw.md#the-primarys-palette-and-gdi)). SE's
caps2 lacks `DDCAPS2_CERTIFIED`, which win98rw sets for every driver.

### Jazz Jackrabbit 2 on Rage Pro PCI

Fresh copies of the Soltek 56A5 profile in 86Box build 11669 used a
Mobile Pentium MMX 266, 64 MiB RAM, 640×480×8 and no sound card.
The 129 game files (version 1.23), controller and ATIR3 files matched
by SHA-256. On win98rw we set `W98RW_PCSPK=0`, `W98RW_W16PTR=16` and
`W98RW_DDRAW_WC=0`. The [loader](cleanroom/win16-display.md#ne-fixups-of-types-11-and-13)
now handles those fixups without the removed W16PTR switch. The ATIR3
driver came from Windows 98 SE.

A startup program launched Jazz2.exe. On win98rw the DDWndClass
window was visible but the taskbar had the foreground in all 16
checks. A USER32 trace showed that closing DDSplashClass activated
the taskbar. The foreground lock then refused both attempts to
activate the game's main window. DestroyWindow still tries a visible
owner first. Otherwise it skips tool windows when picking a replacement,
as hiding the window already did. The foreground lock itself is unchanged.

The controller sampled the screen and sent keys only while the game
had the foreground. With the fix, Escape skipped the intro and Enter
reached the main menu and the Single Player / Party Mode screen.
We then selected Single Player and continued with the defaults.

| System and display path | Result |
| --- | --- |
| Windows 98 SE, ATIR3 | Dungeon Dilemma in the last four samples |
| win98rw, ATIR3, W98RW_DDHAL=1 | Dungeon Dilemma with and without /T after the W16HOST fix |
| win98rw, ATIR3, W98RW_DDHAL=0 | Dungeon Dilemma with and without /T |
| win98rw, ATI2DRAE (full BASE), W98RW_DDHAL=0 | Dungeon Dilemma and movement in the level |
| win98rw, ATI2DRAE (full BASE), W98RW_DDHAL=1 | Access violation after the video mode check |
| win98rw, ATI2DRAE (BASE 2D control), W98RW_DDHAL=1 | Dungeon Dilemma and movement in the level |
| win98rw, VBE, W98RW_DDHAL=0 | Dungeon Dilemma with /T |

The two full BASE runs on #341 used the same game files and driver.
Only W98RW_DDHAL changed in the startup commands.

With the old W16HOST, selecting Single Player with the HAL enabled
led to an access violation or a DPMI client exit from real mode with
code 127. The game read the same six episode files in the same order
in the working and failing runs. A diagnostic build reproduced the
fault by loading ATIR3D32.DLL without calling DriverInit. An unsuccessful
lookup of its 16-bit partner by name alone also reproduced it.

W16HOST kept the address of its log in shared data but allocated the
buffer on the first caller's private heap. Logging a failed lookup in
another process could overwrite that process's data. The buffer now
uses the shared heap. [W16TEST](testing/display.md#w16host-log-ownership)
checks its ownership. In a separate run the launcher saw the log
grow from 109 to 155 bytes after starting Jazz2.exe. The new entry
named ATIR3D16.DLL. The initial lookup by name failed and the retry
in the system directory succeeded.

On two fresh disks with W98RW_DDHAL=1, JAZZ2.LOG recorded both
`Loading level 'Dungeon Dilemma' (CASTLE1.j2l)` and
`***gameloop started***`. Replacing only W16HOST.DLL with the old
build reproduced exit 127. A separate trace confirmed ATIR3D32.DLL
handled WaitForVerticalBlank successfully. It did not establish
hardware blits. These checks cover the start of the first level.

After the [primary display fix](cleanroom/win16-display.md#primary-display-enable-arguments),
another PCI run with W98RW_DDHAL=1 and ATIR3 reached Dungeon
Dilemma at 640×480×8. All 21 screen samples were readable. Compare
the level and response to input since the background scrolls.

On #342 we compared the full BASE package with the
[2D control](testing/rage-pro.md#ati-base-2d-control) on two new PCI disks.
The 129 game files, startup commands, controller and system binaries
matched. Both used explicit display PnP, W98RW_PCSPK=0 and
W98RW_DDHAL=1 at 640×480×8. Only the name of ATI3DRAE.DLL changed.
On the full installation JAZZ2.LOG reported an access violation at
01698B66h immediately after `VID: Checking for available video modes`.
A repeat with /T and W98RW_TRACE=1 logged ATI3DRAE.DLL at 01697000h
and the same exception address. The offset, 1B66h, matches the
[W16TEST detach fault](cleanroom/win16-display.md#base-driverinit-and-the-auxiliary-dll).
The game log alone does not identify the caller.

On the 2D copy it recorded CASTLE1.j2l and the start of the game
loop. All 21 samples were readable. The controller held Right and
sent Jump twice. The later samples show progress through the level.
The game reported a sound format warning. This run checks the
graphics and input path. On a separate 2D boot with /T, DirectDraw
selected ATID32AE.DLL with 3772 KiB of video memory. A diagnostic
DDRAW.DLL with the standard [version resource](cleanroom/win16-display.md#reenable-after-driverinit)
logged a successful WaitForVerticalBlank handled by ATID32AE.DLL.
The game entered the level and all 21 samples were readable. The
trace did not establish hardware blits in the game.

With the [shared DLL loader](cleanroom/win16-display.md#dlls-with-shared-writable-sections)
on #345 the full BASE installation reached a different fault. The
game reported a read of C024B000h while checking video modes.
Setting [eBMMode to 00](testing/rage-pro.md#ati-base-with-ebmmode-off) before
the first display start let the same game reach Dungeon Dilemma
with ATI3DRAE.DLL in place and W98RW_DDHAL=1. The 129 game files,
controller, display drivers and system binaries matched the failing
run. JAZZ2.LOG recorded CASTLE1.j2l and the game loop. All 21
samples were readable and the controller sent Right and Jump twice.
Judge movement through the level visually. The scrolling background
can move a few pixels between samples.

With the [locked display buffer support](cleanroom/ati-base.md#locked-display-buffers)
the full PCI installation also reached Dungeon Dilemma at the installed
eBMMode of 01. No settings were imported. W98RW_DDHAL was 1 and
W98RW_PCSPK was 0. The same controller recorded 21 readable samples
and sent Right and Jump twice. The game log confirmed CASTLE1.j2l and
the start of the game loop. These checks establish playability at the
start of the level. They do not measure the cost of command submission.

A separate run with a diagnostic DDRAW.DLL logged a successful
WaitForVerticalBlank through ATID32AE.DLL and reached the same
level. The separate [video memory tests](testing/rage-pro.md#ati-base-with-ebmmode-off)
now pass with the driver context preserved. Hardware blits in
Jazz 2 remain unconfirmed.

In another run with BASE and W98RW_DDHAL=1 the last sample recorded
4,575 Blt calls and 4,575 Flips through Dungeon Dilemma. The DirectDraw
trace saw no BltFast, colour key, or submission to the driver's Blt
callback. These are cumulative counts from a diagnostic build.

#### Level transition and restart

On d9baafc the same 129 files matched the version 1.23 set by
SHA-256. Use the single-player defaults and type `jjnext` during
Dungeon Dilemma to exercise level loading without playing through
the level. In the pause menu choose Quit and confirm, then quit
from the main menu past the credits. Keep the shell running.

On the [QEMU profile above](#installed-games-on-qemu), the new
castle scene appeared, the game returned to the menu and the
desktop, and launching the same executable from Run reached
Dungeon Dilemma again. The second exit also restored the desktop.

On the 86Box PCI profile above with ATIR3 and `W98RW_DDHAL=1`,
`JAZZ2.LOG` recorded the game loops for Dungeon Dilemma
(`CASTLE1.j2l`) and Knight Cap (`castle1n.j2l`). The first process
returned 0. The second launch from the same controller reported
an access violation at BF72EB38h reading B89D3984h just after
`VID: Checking for available video modes`. The same pair of
addresses appeared on another restart after exiting at the menu.
BF72EB38h is in the copy loop in this build of W16HOST.DLL.

With only `W98RW_DDHAL` changed to 0 on a fresh copy of the PCI
profile, the controller repeated the transition, exit and restart.
The second launch reached Dungeon Dilemma. Both processes exited
with code 0. The controller's small GDI samples had incorrect colours
in both PCI runs. Use the game log to identify levels. These samples
do not establish palette correctness on the display.

Tracing copies in a diagnostic W16HOST identified the source as
the optional array of six FOURCC codes in `DDHAL_SetInfo`. The same
24-byte read succeeded in the first process and failed in the second.
With the [guarded copy](cleanroom/ddhal.md) in a 486 build of
W16HOST on the same Pentium MMX system image, the HAL-enabled run
loaded Knight Cap, returned to the menu and exited. The second
process reached Dungeon Dilemma and ran for 1,106 game ticks.
Both processes returned 0 on the same desktop.

## DOS programs

They run in a DOS window (MS-DOS Prompt, or started from the file
manager) with Alt+Enter for the full screen, unless a row says MS-DOS
mode.

| Program | What was run | What it needed | Open |
|---|---|---|---|
| Doom II 1.9 | the game and its time demo; it takes the full screen itself (planar graphics from protected mode); with a Sound Blaster it needs [POPF to restore the interrupt flag](DOSRUN.md#dpmi-in-dos-windows) | #194, #240 | |
| Duke Nukem 3D | the game in a DOS window, and with the desktop unloaded (`DOSRUN=AUTO`) | #194, #229, #235 | |
| Wing Commander: Privateer | the game in MS-DOS mode (its JEMM needs VCPI), mouse, music and speech | #200, #208, #210, #212 | its floppy installer's PKUNZIP stops at the last disk, in plain FreeDOS too |
| Dune II (CD) | the CD's setup, the game starts | #197, #206 | |
| Warcraft II (DOS, CD) | install, menu, the CD check, intro, a campaign mission | #202 | on QEMU only with `-vga cirrus` (see below) |
| Mortal Kombat II | fights with Sound Blaster sound | #204 | |
| Mortal Kombat 3 (CD) | install, sound setup, intro, menu, a fight | #226 | its CD check needs the disc's own table of contents (47 tracks) |
| Fallout (`FALLOUT.EXE`) | install, the movies with sound, menu, a new game | #201, #207, #209 | |
| Dungeon Keeper (`KEEPER.EXE`) | the DOS setup, intro, menu, the map, level 1 | #211, #220 | the setup's sound test with the Sound Blaster 16 driver hangs on QEMU |
| System Shock (enhanced CD) | install from the CD, intro, menu, a new game | #216, #217 | the mouse moves about twice as fast across as it should at 640x400, four times as fast up and down |
| The Need for Speed | demo, menu, a race | nothing | |
| Carmageddon (DOS) | install, sound setup, a race in a window and full screen | #226 | see the Windows version |
| The 7th Guest | install, menu, the intro with sound, the first rooms | #221, #224 | |
| Rayman | menu, the map, level 1 | #221, #224, #231 | |
| Dangerous Dave 2 | the game in a window and full screen, also on the 486 profile with 20 MiB | #222 | in a window on an 8 bpp desktop the EGA colours are approximate; scrolling is smooth there too |
| Another World (CD) | install, the intro up to the code wheel | #222 | |
| Aladdin | up to its question from the manual | #222 | |
| Flashback (CD) | the intro and cut scenes, in a window and full screen | #222, #891 | in a window slower than full screen |
| Dune Runner, DOS version | menus (VESA), a race | #227 | |

## What the emulators cannot show

- **CD audio.** QEMU's CD-ROM drive takes an ISO image, which is one
  data track. Games that check their audio tracks (Parkan, Half-Life,
  Mortal Kombat 3) or play music from them need 86Box with a cue sheet
  or a real drive. Parkan and Half-Life passed their checks in 86Box
  (a Pentium II machine with an ATI Rage Pro and a Sound Blaster 16).
  On a 300 MHz Pentium II Half-Life's launcher started a new game only
  after SysAnimate32 played its logo on its own thread, as Windows
  does (B06): with the clip on the window's timer the message queue was
  never empty, so MFC's idle step that starts the game never ran.
- **The Sound Blaster 16's digital sound in QEMU.** Some sound drivers do
  not find it or wait for its DMA for ever (System Shock, Another World,
  Flashback with digital effects); the same happens in plain FreeDOS on
  the same QEMU.
- **The VGA's retrace bit in QEMU.** Without `retrace=precise`
  (`-vga std,retrace=precise`) QEMU flips the bit on every read, and
  sound drivers that time their card detection by it fail when the
  program has the machine ([VCPI.md](VCPI.md#sound)). In a DOS window the
  kernel's virtual VGA gives the bit by the clock
  ([DOSGFX.md](DOSGFX.md)).
- **QEMU's standard VGA lists 72 VBE modes**, more than Warcraft II's
  buffer holds; QEMU's Cirrus card lists fewer
  ([DOSGFX.md](DOSGFX.md#vbe-protected-mode-interface)).

- **The guest clock in QEMU on the Windows test PC.** While Worms ran,
  the taskbar clock moved one minute in about 19 and the game's timers
  ran as slowly. The kernel's time is the PIT periods it counts; when the
  emulator delivers timer interrupts late at a fast PIT rate, the time in
  between is lost. Measure timing on 86Box or QEMU on Linux.

## Adding a program

Run it, fix what it shows, and add a row here in the same pull request:
what was run, the pull request, what is still open. A check that can be
done without the program's files belongs in an automatic test
([STRUCTURE.md](STRUCTURE.md#tests)).
