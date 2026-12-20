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
| Winamp 2.9x, IrfanView 4.44 | MP3 playing, skins, preferences; BMP and JPEG viewing | #65, #77 | Winamp's browser window stays empty (it hosts Internet Explorer) |
| 3DMark99 Max, 3DMark2000, PCMark2002 | the benchmarks on the software rasterizer, PCMark's HDD test | #134, #135, #137 | |
| Grand Theft Auto (Windows version) | menu and game through SciTech WinDirect, as on Windows 98 | #132, #133 | [Anthology installer loop](#other-startup-failures) (B14) |
| Colin McRae Rally | full installation from CD, launch on two boots | | [Kernel panic](#colin-mcrae-rally-kernel-panic) (B11) |
| System Shock 2 | launch from a copy of the CD's SHOCK directory | | [Page fault](#other-startup-failures) (B12) |
| Need for Speed Porsche 3.0 | game startup and a separate 3DSetup check | | [3D initialisation](#other-startup-failures) (B13) |
| Diablo 1.08 | setup, [Tristram, dungeon level 1 and exit](#installed-games-on-qemu) | #197 | [Restart after save and load](#diablo-restart-on-qemu) failed on d9baafc (B10) |
| Worms Armageddon 3.6 | menus, a quick match to its end, exit and restart in QEMU and on the [86Box Rage Pro PCI](#worms-armageddon-on-rage-pro-pci) | #197, #206, the dialog template font, the taskbar after a full-screen exit (#479), colours through the driver's SetPalette (#481), BltFast(WAIT) on a busy BASE blitter (#484) | the intro stage stays black (QEMU) |
| Jazz Jackrabbit 2 | [level change, exit and restart](#level-transition-and-restart) in QEMU and on the 86Box Rage Pro PCI with ATIR3 (HAL enabled or disabled) | keep activation after the splash closes, share the Win16 log and handle an unreadable FOURCC list on restart | |
| Fallout (`FALLOUTW.EXE`) | setup, the movies with sound, menu, a new game | #201 | |
| Quake II 3.24 | InstallShield 5 setup from the CD, the software renderer at 640x480 in 8 bpp, DirectSound, the time demo | #203, #205 | |
| Dungeon Keeper (`KEEPER95.EXE`) | InstallShield 3 setup, intro, menu, [the map, level 1 and exit](#installed-games-on-qemu) | #211 | |
| MechWarrior 2: Mercenaries | setup, Smacker intro, menu and Instant Action in the earlier run. [#438 recheck](directx/ddraw-games.md#next-tasks) reached the sim without a sound card | #214 | [SB16 menu stop](plan/directx.md#f05a-mercenaries) under investigation. Setup rates the CD-ROM drive below 2X but Next works. |
| Age of Wonders | InstallShield 5 setup, the launcher, the intro video (Indeo 3), menu, a campaign scenario | #215, #218 | |
| Need for Speed II SE | intro, menu and race on the software renderer, including the 86Box GD5429 VLB with banked VBE and CIRRUSMM.DRV ([measurements](BENCH.md#nfs-ii-se-on-the-86box-gd5429)); intro, menu, race and exit on the 86Box Rage Pro PCI with ATIR3 and its HAL, the same DirectDraw calls as SE ([B09](directx/ddraw-games.md#need-for-speed-ii-se-and-iii-on-the-rage-pro-pci)) | #223, #244, #279, #280 | |
| Need for Speed III | intro, menu, a race on the software renderer; menu, race and exit on the 86Box Rage Pro PCI with ATIR3 and its HAL, the same DirectDraw calls as SE ([B09](directx/ddraw-games.md#need-for-speed-ii-se-and-iii-on-the-rage-pro-pci)) | #223, #244 | on SE the game asks for its CD when the machine has no CD-ROM drive (an empty drive will do); win98rw's mouse did not move in the 86Box run, the keyboard did |
| Carmageddon (`CARM95.EXE`) | setup, menus, a race | #226 | the car gains speed very slowly in QEMU, in the DOS version too; to be checked on hardware |
| Carmageddon 2 | setup, the registration program, the launcher | #213 | the game itself is not run: its SafeDisc 1 loader takes ring 0 by writing to the interrupt table, which the kernel does not allow, and checks the disc in a way a CD image cannot pass |
| Parkan | its installer with the program group; the intro and the cockpit | #225, #241 | starts only from a disc with its audio tracks (86Box, a real drive); the installer divides by zero on a machine that draws a frame in under 1 ms |
| Half-Life 1.0 | setup, the menu full screen and in a window, a new game on the software renderer: on 86Box with the audio tracks the tram ride runs with its CD music, 46 frames a second against SE's 50 (B06) | #225, B06 | a new game needs the disc's audio tracks (86Box, a real drive); the buttons of the difficulty menu show the background until the focus has passed over them |
| X-COM Collector's Edition (UFO Defense, Terror from the Deep) | InstallShield 5 setup, both games: menu, the globe, a base; UFO Defense: an interception, a landing and a ground assault (equipment, two turns) | the first Flip without `DDFLIP_WAIT` of each frame is refused as on Windows 98 SE, and the game flips on its second try | Terror from the Deep battles not tried. A copy made without the setup needs its empty `MISSDAT` and `GAME_1`…`GAME_10` folders, or the game stops when a mission starts |
| Dune Runner, Windows version | the CD's autorun and installer (a 16-bit DPMI program in a DOS window), its Start menu shortcuts, intro, menus, a race | #227, #228, #232, B05 | without a 320x240 mode (VBE in QEMU) the race runs in a 320x240 window drawn by GDI, as the game chooses; its menu, a window over it and Alt+Tab work. With `W98RW_DISPLAY=CIRRUSMM.DRV` (and `CIRRUSMM.DLL` in the system folder for its DirectDraw HAL) the race runs full screen at 320x240 with the right colours, as on SE with that driver (#496); without the HAL DLL it runs in the window. The "bail out" question is not shown |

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
  update and keep the default installation directory. Run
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

### Startup failures on QEMU

The [B11–B14 checks](plan/games.md#b-games) used d9baafc (Pentium MMX
build), QEMU 11.1.93, Pentium III, 64 MiB, standard VGA, IDE and SB16
with silent host audio. Each started on a separate disposable disk.
Current main and Windows 98 SE still need matching runs. The private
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
events. The cause of the fault is still unknown.

#### Other startup failures

* **System Shock 2** (`shock2`). With the CD mounted, start
  `C:\SHOCK2\SHOCK2.EXE` from the copied tree. Both launches
  faulted at `00a7:0042424c` and exited with `0xC0000005`.
  This run did not exercise the full installer.
* **Need for Speed Porsche 3.0** (`nfs5`). Both launches of
  `PORSCHE.EXE` reported that 3D graphics hardware could not be
  initialised and returned 1. Running 3DSetup separately reported
  a missing `OLEPRO32.DLL`. Its effect on game startup is unknown.
* **Grand Theft Auto** (`gta`). On a clean desktop, start the
  anthology's `D:\SETUP.EXE`. On each of two boots, dismissing
  runtime error 216 at `000031AD` led to repeated errors at
  `00001502`. Setup never exited normally. This check stopped
  before installation. The earlier WinDirect result still applies
  to the installed Windows game.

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
| Doom II 1.9 | the game and its time demo; it takes the full screen itself (planar graphics from protected mode) | #194, #240 | |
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
| Dangerous Dave 2 | the game in a window and full screen, also on the 486 profile with 20 MiB | #222 | in a window on an 8 bpp desktop the EGA colours are approximate, and horizontal panning is not shown |
| Another World (CD) | install, the intro up to the code wheel | #222 | |
| Aladdin | up to its question from the manual | #222 | |
| Flashback (CD) | the intro and cut scenes full screen | #222 | in a window the screen stays black until Alt+Enter |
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
