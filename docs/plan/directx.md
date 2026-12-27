# Stage 6. DirectX and drivers

[All stages](../PLAN.md#stages) · [Work order](../PLAN.md#work-order)

The state of each stage DX-0…DX-10 and what is left of it is in
[directx/plan.md](../directx/plan.md); it is not repeated here. In short:
DirectDraw 1–7, DirectSound with capture, DirectInput with joysticks,
Direct3D 3–9 on a software rasterizer, retained mode, DirectMusic, Video
for Windows, DirectShow and MPEG-1 work and are tested in CI. Our own 2D
drivers cover the Cirrus, C&T, NeoMagic, Mach64 and Radeon chips of the
main laptops. The Windows 98 Cirrus driver draws the desktop and serves
DirectDraw through its HAL at desktop mode. On the 86Box GD5429 the
banked VBE path (#279) and the driver's VFlatD mapping (#280) both
reach a race in [NFS II SE](../BENCH.md#nfs-ii-se-on-the-86box-gd5429).
The [first hardware 3D path](#k-hardware-3d) uses the ATI driver in 86Box.

Hardware makers' Windows 98 display drivers: a static check of a
driver pack ([DRIVERPACK-SURVEY.md](../DRIVERPACK-SURVEY.md), #145) says
which imports each file misses. After the work on it (#146–#150, #154,
#157) 43 of the pack's 44 display `.DRV` files and 85 of their 100 VxDs
find everything they link to. Keep these historical import counts separate
from [INF selection](../DRIVERPACK.md#display-coverage-on-the-laptop-profiles)
and from [runtime results](../directx/plan.md#display-driver-checks-in-86box).

## Display and game results

The [display plan](display.md) tracks installed drivers. Use the
[game plan](games.md) for 2D comparisons and the scenes that need another
run. The following results are controls for those tasks.

| Configuration | What the comparison established |
|---|---|
| [Trio64V2/DX on a 486](../testing/s3.md) | SE's driver passed pixel readback, primary Lock and HAL copies at 8 and 16 bpp. The [race](../BENCH.md#nfs-ii-se-on-the-86box-trio64v2dx) returned to the 8-bit primary after the VBE intro. Keep the WC/MTRR case separate. |
| [ATIR3 on Rage Pro](../testing/rage-pro.md) | [C01 and C08](display.md#c-rage-and-agp) cover PCI and AGP with the common loader, default display PnP and automatic write combining. |
| [Full BASE](../testing/rage-pro.md#ati-base-with-the-default-settings) | The [default start](display.md#c01-rage-pro) passes on PCI and AGP. Keep the [override](../testing/rage-pro.md#ati-base-with-ebmmode-off) and [2D-only](../testing/rage-pro.md#ati-base-2d-control) runs separate. |
| [Radeon 7000](../testing/radeon.md) | InquireInfo passes and [default PnP](../testing/radeon.md#mini-vdd-registration-d03) matches SE. [D04](display.md#d-radeon-and-mobility) tracks EnableDevice with the ATI BIOS. |

The [ATI comparison](../cleanroom/ati-base.md) records the paired tests
for surface creation, memory placement, colour keys, flips, overlays,
gamma and GDI drawing. Keep the [LDT probe](../cleanroom/vdd.md#display-access-to-the-ldt),
[registration replies](../cleanroom/vdd.md#remaining-base-registration-queries)
and [selector limits](../cleanroom/win16-display.md#win16-selectors-on-windows-98-se)
as independent controls. [GART](../testing/gart.md) has passed on 440BX.
The [nonlocal heap comparison](display.md#c06-nonlocal-video-memory)
with full BASE on AGP matches SE's heap size and texture placement.

For sound and storage, follow the same progression from matching INF to
a functional check. A network INF in the index does not provide NDIS.

## F. Sound

WDM drivers ([WDM.md](../WDM.md)). Done:

- `NTKERN.VXD`, `NTOSKRNL.EXE` and `HAL.DLL`, loaded only when a
  device's driver key says `DevLoader=*NTKERN` (#129). A `.SYS` driver
  gets its PCI device's resources, interrupt and bus-master DMA, and
  serves Win32 programs through `CreateFile` and `DeviceIoControl`;
  tested in CI on QEMU's `edu` device.
- `KS.SYS`, `PORTCLS.SYS` and `DRMK.SYS` built from ReactOS; a WDM AC'97
  miniport plays through kernel streaming from a Win32 program
  (`KSUSER.DLL`, SETUPAPI device interfaces, overlapped stream writes;
  #131), tested in CI on QEMU's AC'97.
- WINMM and DirectSound play and record through a WDM sound driver
  (`w32/winmm/wdm.c`, #151), with the mixer through the driver's
  topology filter and MIDI through a MIDI pin on PortCls's MPU-401 and
  FM synthesizer miniports, which are ours (#153). Tested in CI with
  `AC97WDM.SYS`, and by hand with the HD Audio driver of the driver pack.

Windows 98's own 16-bit sound drivers (a `.DRV` with its VxD) play and
record through WINMM's `native` backend (#158), with MIDI output and
the mixer through the card's 16-bit MIDI and mixer drivers (#178,
[cleanroom/mmsystem-drivers.md](../cleanroom/mmsystem-drivers.md)). CI runs
it with drivers of ours; by hand the Windows 98 Sound Blaster 16 driver
plays in QEMU ([Native sound drivers](../testing/sound.md#native-windows-98-sound-drivers)).

Multiple objects on one device and DirectSound 8 effects have coverage
(#415). The streaming and one-shot 3D playback checks were strengthened
in #421 and #445. Keep [driver tests](../testing/sound.md) distinct
from a successful game run.

| ID | State | Next result |
|---|---|---|
| F01 | Done (#509) | Use the [SB16 package](../testing/sound.md#native-windows-98-sound-drivers) as a control. On the next available matching device check installation, playback, recording and release with its VxD and `.DRV`. [Yamaha DS-XG](../testing/sound.md#yamaha-ds-xg-ymf744-on-86box) (YMF744, the Z505LE chip) on 86Box: installation, playback, recording and release as SE. |
| F02 | Done (#510) | [Against SE](../testing/sound.md#hd-audio-hdasys-on-qemu) the first HDA sound, positions and `WOM_DONE` follow the hardware. [WINMM conversion](../testing/sound.md#hd-audio-rate-conversion-and-underruns) covers 11025 Hz stereo playback. The half-speed 22.05 kHz recording and the early end in DSTEST 42 are [fixed](../testing/sound.md#hd-audio-clock-and-capture-speed) (#568): PortCls took one frame per interrupt, and the clock lost timer periods. The driver itself records only silence, on SE too. |
| F03 | Done (#512) | Follow real input to `midiIn*`. Verify event times, buffers, stop, reset and close. [MIDI input](../testing/sound.md#midi-input-on-86box-f03) through a native driver's `midMessage` matches SE in MIDITEST (W16MID in CI; SE's SB16 driver on the 86Box bench with a scripted MIDI source). SE's SB16SND.DRV passes MIDITEST on win98rw too (open descriptor layout, `MHDR_INQUEUE`, VxD events after their interrupt). SBFM's FM device, left out then, is listed since #562. |
| F04 | Done (#514) | Test `IMiniportDMus` and timestamped WDM events. Track [DirectMusic](../directx/dmusic.md) bands, styles and wave tracks separately as applications require them. [DirectMusic pins](../WDM.md#directmusic-pins) of an `IMiniportDMus` miniport work in PortCls (render sequenced by presentation time, capture, allocator, master clock); DMKSTEST checks them in CI through AC97WDM's loop miniport. Against SE with the same driver: render times, clock and state steps match. Left: SE's capture reads never complete with the loop miniport; DMUSIC.DLL does not list WDM DirectMusic ports; PortCls's DMusUART is not an `IMiniportDMus`. |
| F05 | Done (#452, #460, #475, #868) | [Mercenaries](#f05a-mercenaries) passes the menu check. [F05b](#f05b-focus-loss) covers sound, input and device release across mode changes and focus loss. |
| F06 | Done (#515) | Time WINMM, the DirectSound mixer and PC speaker timer separately on the same scene, including a sound-off control. [Sound on the NFS II SE race](../BENCH.md#sound-on-the-race) by part, silent, PC speaker, SB16 and AC'97 on the Pentium MMX profile: sound costs 4.3 % of the unlocks on a card and 5.9 % on the speaker; about half is the system (DirectSound mixer 0.4–0.7 %, WINMM 0.3 %, the speaker's 18.6 kHz timer 1.1 %, thread switches and waits), half the game's own code. |
| F07 | Done (#777) | [Deferred 3D settings](../directx/dsound.md#deferred-3d-settings-and-focus) wait for one `CommitDeferredSettings`. Return values, getters and the moment a setting is heard [match SE](../testing/sound.md#deferred-3d-settings-and-focus-against-windows-98-se) in every step of DSPROBE `/3`. DSTEST 100 checks getters and the mixed sound. |
| F08 | Done (#777) | Default buffers go silent when a window of another thread or process is in front, `DSBCAPS_GLOBALFOCUS` ones do not, `DSBCAPS_STICKYFOCUS` ones only for another DirectSound object's window. Output, cursor, status and notifications [match SE](../testing/sound.md#deferred-3d-settings-and-focus-against-windows-98-se) (DSPROBE `/F`, `/G`; DSTEST 99). Several programs have DirectSound at once and are heard together, and a program that writes the primary takes the others' buffers, [as on SE](../testing/sound.md#two-programs-with-directsound-against-windows-98-se) (DSPROBE `/S`, `/T`; DSTEST 101; #809). Keep [F05b](#f05b-focus-loss) as the game control. |
| F09 | Done (#848) | What the [DirectSound calls, the mixer and the DirectMusic synthesizer cost](../testing/sound.md#the-cost-of-directsound-calls-against-windows-98-se) against SE (DSCOST). Calls no longer mix, 11 kHz buffers are interpolated once together, and the loops of both mixers are faster: 32 buffers take 4.5 % of a Pentium MMX (SE 4.2 %, before 11.0 %), 32 notes 18 % (SE 20 %, before 33 %). |

### F05a. Mercenaries

Done 16 December 2026. The [menu stop](../directx/ddraw-games.md#next-tasks)
seen in #438 was a deadlock: WINMM's pump mixed for DirectSound on the
game's main thread, and the Miles Sound System's 5 ms timer callback
suspends that thread and then calls DirectSound, which waited for the
lock the suspended thread held. DirectSound now mixes on a thread of its
own ([the mixer's thread](../directx/dsound.md#the-mixers-thread)); DSTEST
check 98 repeats the callback. Checked on QEMU 11.1 (Windows host),
Pentium MMX build, `-vga std`, `-device sb16`: menu, Instant Action, the
simulation, Abort Mission and a second launch, and the no-card control.

With QEMU's `dsound` audio backend on a Windows host the Sound Blaster 16
consumes its DMA about four times faster than real time, so the game's
mixer runs four times as often and mouse input lags in the menus. With
`-audiodev none` it does not, so the lag comes from that backend.

Menu colours: done 16 December 2026 (#460). After #436 the menus at
640x480x8 came out green: the exclusive object now sets the desktop's
own mode, and the colours the game realizes with GDI no longer reached
the DAC. GDI's palette is now the screen's palette while GDI draws in
DirectDraw's 8-bit mode ([GDI in DirectDraw's mode](../directx/ddraw.md#display)).
Bisected on CI builds with QEMU `-vga std`; DXTEST `t_gdi_palette8`.

Shifted menu: done 27 December 2026 (#868). With the mouse at the upper edge of
the screen the game gives its window a menu bar and takes it away again. The
client area moved by the bar's 19 lines and win98rw kept the pixels, so the
menu stood 19 lines too high. The window's class has `CS_VREDRAW`, and
Windows 98 SE then draws all of the client area again
([rules](../testing/win32.md#windows-placed-in-a-batch)); MOVETEST, GUITEST check 220.
In the game on QEMU the menu now stays in SE's place after each visit to the
edge (the compared parts agree to 99.5 % of the pixels or more), and a mission
still starts. Not compared: the turning mech, and SE's picture while the mouse
is at the edge.

### F05b. Focus loss

Done 17 December 2026 (#475). MechWarrior 2 Mercenaries on QEMU
(Pentium MMX build, `-vga std`, `-device sb16`, sound recorded with
`-audiodev wav`): sound in the intro, menus and the 320x200 simulation,
the mode changes, input, Ctrl+Esc out of the menu and the simulation and
back by the taskbar button, and the card free after the game (DSTEST
plays). Three faults were ours and are fixed:

- Ctrl+Esc did not leave the game: the shell's process was not allowed
  the foreground ([Windows 98's foreground lock](win32.md#h-stability-and-compatibility)).
  The key now counts as the shell's input; `SHELL /T` check 52.
- After Ctrl+Esc from the simulation the desktop took the game's palette:
  `WM_ACTIVATEAPP(FALSE)` to another thread was posted, so the shell drew
  before DirectDraw gave the display back. It is now sent, with a time
  limit, as in Windows 98; DXTEST checks it from another thread.
- The Start menu then opened at the top left: the shell read the bar's
  place before the `WM_DISPLAYCHANGE` that moves it back.

The simulation's DirectSound sound stops while the game is in the
background and comes back with it; the menu music, which does not go
through DirectSound, keeps playing, as WINMM output does on Windows 98.
Alt+Tab with the game as the only task window does nothing, as on
Windows 98.

## D. DirectInput speed

Done (#847): the calls that games make are [timed against SE](../directx/dinput.md#speed-against-windows-98-se).
Reading the keyboard and the mouse with nothing new costs a fifth or less of
what it did and about what SE takes; event notification wakes with the input. Calls that
bring news stay 1 to 2.4 us longer than SE's, which works in the interrupt.

## DirectDraw speed

Done (#849): the calls that games make are [timed against SE](../directx/ddraw-games.md#cost-of-the-calls-games-make).
Most now take SE's time or less. Left as they are, because the logged games
make them rarely or never: stretches other than twice the size, blits inside
video memory and a Lock of the screen under a visible pointer with SE's driver.

## K. Hardware 3D

Keep the [ATIR3 execute-buffer comparison in 86Box](../GAMES.md#rage-pro-direct3d-on-pentium-mmx)
as the control for the [implemented subset](../directx/d3d.md#display-driver-hal).

Done (#835): ten cards and drivers [compared with SE](../cleanroom/d3dhal.md#cards-compared) in
86Box: Rage Pro, XL and 128, Savage4, Banshee, Voodoo 3, ViRGE, Verite 1000 and
Mystique draw the same scenes, except for the
[differences left on purpose](../cleanroom/d3dhal.md#what-still-differs).

OpenGL (26 December 2026):

- Done: [OPENGL32.DLL through the card's OpenGL driver](../cleanroom/opengl.md), with
  [Quake II](../GAMES.md#quake-ii-with-opengl) on five cards in 86Box,
  [Half-Life and Unreal Gold](../GAMES.md#half-life-and-unreal-gold-with-opengl) on four.
- Done (#862): [`GLU32.DLL`](../cleanroom/opengl.md#glu32) and
  [solid characters](../cleanroom/opengl.md#outlines).
- Done (#864): [OpenGL in software](../cleanroom/opengl-software.md) for cards without
  such a driver, with [Quake II](../GAMES.md#quake-ii-with-opengl).
- Measured: [Direct3D against OpenGL](../GAMES.md#direct3d-against-opengl-in-unreal-gold) in Unreal Gold on four cards.
  Done: Direct3D's runtime there costs [half of what it did](../GAMES.md#direct3d-against-opengl-in-unreal-gold).
  Open: the same comparison in Half-Life (needs the CD key of its box).
- Left: more games.

After [laptop validation](hardware.md#j-laptop-preparation), compare
[advertised Direct3D callbacks](../directx/plan.md#dx-7-hardware-3d)
with software rendering and SE on the same scenes. Start with Rage/M1,
then Radeon/M6. Keep early Direct3D interfaces and the software path
working. Voodoo is a lower priority.
