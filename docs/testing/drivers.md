# USB and driver installation

[Manual testing](../TESTING.md) · [What to send](../TESTING.md#what-to-send)

## USB

On a laptop with USB (VAIO C1X and later), boot `system.img` with what
you have plugged in: a USB mouse, a keyboard, a flash drive, a hub.

- The mouse moves the desktop's pointer, the keyboard types in DOS
  windows and Win32 programs, and its Num Lock and Caps Lock lights
  follow the keys.
- The flash drive shows up as the next free drive letter (or keeps the
  letter the BIOS gave it). Copy a file on and off, wait two seconds,
  pull the stick, put it back: the letter returns and the file is there.
- With a USB serial cable (HL-340) in the laptop, joined to a second one
  in another computer ([USB.md](../USB.md#serial-adapters-and-the-debug-link)),
  the other computer shows the kernel log from boot on.
- If something is not found: the laptop's model, what is plugged in and,
  if the serial link works, the kernel log's lines starting with `usb`
  (`SET W98RW_USBLOG=1` before `W98RW` adds every transfer). `SET W98RW_USB=OFF` gives the BIOS
  back its USB keyboard and disk emulation.

## Installing drivers

The settings live next to `W98RW.SYS`: `SYSTEM.INI` (`device=` lines in
`[386Enh]` load VxDs at startup) and the registry. Installing a driver
from a Windows 95/98 INF:

    W32RUN DRVINST /L FOLDER\DRIVER.INF          list of devices and their ids
    W32RUN DRVINST FOLDER\DRIVER.INF *PNPB003    install for a device

The driver files must be next to the INF (from Windows 98 CAB archives
they need to be extracted first); DRVINST lists the missing ones. An
example with your own copy of Windows 98: find the sound card INF
(`FIND "*PNPB003" C:\WINDOWS\INF\*.INF` there), put it together with
`SB16.VXD` in one folder, install it for `*PNPB003`, set `BLASTER` and
start `W98RW` without arguments: CONFIGMG loads `SB16.VXD` from the
registry by itself. Expect the line
`configmg: ROOT\*PNPB003\0000 started by SB16.VXD`, then `SBTEST /V`
gives `SBTEST: PASS`. (The test disks have the test driver installed
this way from `TESTDRV.INF`: their log shows
`configmg: ROOT\*PNPB003\0000: driver testvxd.vxd (registry)`.)

The `CONTROL.EXE` control panel does the same on its Drivers page: path
to the INF, Read INF, pick the device, Install.

Its Device Manager page (`W32RUN CONTROL devices`) lists every device of
the registry by class, those without a driver under Other devices. What
to check on a laptop: each device's Properties opens with General (its
status), Driver and Resources (the I/O ports, IRQ and DMA it was given),
and with the driver's own pages where the driver has them; ticking
"Disable in this hardware profile" and starting win98rw again leaves the
device stopped (the General page says so); Remove takes a device off the
list. Send a photo of any device whose status is not "working properly"
or whose sheet does not open.

### H06 driver update and reboot

On a disposable disk, open **Device Manager → Properties → Driver**.
Enter the INF path and press **Update Driver**. The preview shows the
first matching model and hardware ID. OK installs it for the selected
instance. Cancel discards the preview. Reboot before comparing the
Driver and Resources pages with the CONFIGMG log.

`make test-shell` runs `CONTROL /T:H1` through `/T:H5` on one additional
disk with QEMU's SB16. Leave `BLASTER` unset for these boots so the node
gets its resources from the registry. The device is
`ROOT\*PNPB003\0000`, driver key `MEDIA\0000`. Both VxDs are project
test drivers. The second INF supplies the new resources via its hardware
section.

| Boot | Profile | Check and action |
|---|---|---|
| 1 | 0001 | Verify TESTVXD.VXD, I/O 0220–022F, IRQ 5 and DMA 1. Select `C:\UPDATE\SBUPDATE.INF` and accept. |
| 2 | 0001 | Verify SBUPDATE.VXD, section UpdateSB, with extra I/O 0330–0331, 0388–038B and DMA 5. Preview TESTDRV.INF and cancel. |
| 3 | 0002 | Check that the updated binding and allocations survived. Disable this device in General. |
| 4 | 0002 | Expect CM_PROB_DISABLED, no driver start and no allocated resources. |
| 5 | 0001 | Verify that SBUPDATE.VXD starts again with the same allocations. |

REGEDIT changes the `CurrentConfig` DWORD under
`HKLM\System\CurrentControlSet\Control\IDConfigDB` after boots 2 and 4.
The test logs are `build/logs/test-shell-h06-1.log` through
`test-shell-h06-5.log` for the 486 build. The check covers driver
selection and allocated resources. It does not exercise playback or physical
ISA hardware.

On `0a69481` with the H06 changes, QEMU 11.1.93 (486, 20 MiB) passed
the shell suite and all five boots. VXDLDR loaded `C:\SYSTEM\sbupdate.vxd`
from the registry on boots 2, 3 and 5. Boot 4 reported problem 22.
The original profile lookup in CONFIGMG always checked 0001 and started
the driver even when CONTROL had disabled it in 0002.

This Windows-hosted run used the project's local GCC 16.2 and Open Watcom,
FreeDOS from a lab image, native FAT16 and QEMU monitor adapters, and
win98rw's MSVCRT formatting functions to avoid SSE2 in the host MinGW
runtime. The [Docker build](https://github.com/Ultrarr/win98rw/actions/runs/51106541293)
passed all five boots on `fa25ce2`. After boot 5 DSTEST and SNDTEST
played on the updated binding and the recording had the DSTEST tones.
The Windows 98 SE comparison remains untested.

### Finding drivers in a pack

On a system disk made with `make system DRIVERPACK=1`, drivers come from
the pack in `C:\DRIVERS` ([DRIVERPACK.md](../DRIVERPACK.md)):

    W32RUN DRVINST /F          the devices of this computer and the best driver of each
    W32RUN DRVINST /F /A       install the best driver of every device without one

or Control Panel, Drivers, Find drivers, pick the device, Install. Send
the output of `W32RUN DRVINST /F > C:\DRVFIND.TXT` from each laptop: it shows
what the PCI bus and the PnP BIOS report there.

## Pack drivers in 86Box

On 23 December 2026 folders of the [driver pack](../DRIVERPACK.md) were
installed with `DRVINST /F /A` on a copy of `system.img` in 86Box (master
67d3a8d1f, Pentium MMX), restarted and checked: `SNDTEST /W /T` and
`DSTEST /T` with `W98RW_SOUND=native`, `DEVPROBE` and `DISPCHK /I /T` for
display drivers. `/W` runs the wave checks of SNDTEST only.

| Card in 86Box | Pack folder | Result |
|---|---|---|
| `ess_solo1` | `[SND]_ess_es1938_solo` | SNDTEST and DSTEST pass |
| `cmi8338` | `[SND]_cmedia_cm8338` | SNDTEST and DSTEST pass, [compared with SE](sound.md#three-more-cards-against-windows-98-se) |
| `es1371`, `ct5880` | `[SND]_creative_sbpci128` | SNDTEST and DSTEST pass; `es1371` [compared with SE](sound.md#three-more-cards-against-windows-98-se) |
| `trio3d2x` | `[GFX]_s3_trio3d_2x` | DISPCHK passes through `S3LC2X.DRV` |
| `tgui9660_pci` | `[GFX]_trident_9320_9440_9660_…` | DISPCHK passes through `TGIUL95.DRV` |
| `savage4_pci` | `[GFX]_s3_savage4` | DISPCHK passes through `S3_8.DRV` |
| `voodoo_banshee_pci`, `voodoo3_2k_pci` | `[GFX]_3dfx_voodoo_banshee`, `_3` | DISPCHK and HALTEST pass, [compared with SE](#3dfx-banshee-and-voodoo-3) |
| Rage 128, Verite V1000 and V2200, TGUI9440, MediaGX, `vbemp`; SE's own drivers on Millennium and Mystique | [below](#matrox-rendition-rage-128-and-others) | DISPCHK, HALTEST and DOSPRMPT pass; five of the cards compared with SE |

With the Savage4 and the Trio3D/2X, `DOSPRMPT /T` also passed GFXTEST: DOS
graphics in a window, mode 12h full screen and back, while the mini-VDD had
[port 3C2h](../cleanroom/vdd.md#taking-over-a-vga-port). The run then stopped
at DPMITEST's debug watchpoints (check 26) because of
[an 86Box setting](../../86box/README.md#debug-registers), not a driver. The test
no longer stops there. The Voodoo 3 gets as far since
#642, at 8 and 16 bpp. Before, the test ended at check 65, because the
kernel took the [mini-VDD's FPU instructions](../cleanroom/3dfx.md#7-the-mini-vdd-uses-the-fpu)
for a fault.

DISPCHK draws a few pixels and a `BitBlt`; it does not judge the picture
or the speed. The Trio3D/2X, the TGUI9660, the Savage4, the Mystique, the MediaGX and
VBEMP were not compared with Windows 98 SE.

The sound rows are of the build whose DirectSound plays on
[every pack driver's own primary](../cleanroom/vxd-services.md#20-the-directsound-devices-services-for-sound-vxds).
Before it DSTEST stopped on `cmi8338` (check 16), `es1371`, `ct5880`
and `cs4236b` (check 42), because it went through the wave driver's queue.

What these drivers needed from win98rw:

- a `Driver` value naming [several VxDs](../cleanroom/configmg.md#7-nodes-at-work)
  (SBPCI128);
- [an IRQ line the VxD opens itself](../cleanroom/vxd-services.md#8-vpicd-irqs-that-no-vxd-has-virtualised)
  and `VTD_Begin_Min_Int_Period` (Solo-1);
- a fresh selector for the 16-bit interrupt stack in every program
  (CM8338: the second sound program stopped the kernel);
- INT 31h 0800h for an aperture larger than the arena all programs share
  (Savage4, 128 MiB): it is then mapped in the VxDs' linear range
  (our choice);
- [a task database](../cleanroom/win16-thunks.md#3-win16-entry-points-of-a-thunked-dll)
  behind the task handle (Savage4).

### ISA Plug and Play and cards with several functions

The same day, with [ISA Plug and Play](../cleanroom/isapnp.md) and
[child nodes](../cleanroom/configmg.md#7-nodes-at-work), and with Windows
98 SE on the same virtual machine: a probe compared the names, ids and
resources of the nodes, and the wave position after a pause.

| Card in 86Box | Pack folder | Functions | Result |
|---|---|---|---|
| `ymf719` | `[SND]_yamaha_opl3sax` | sound, joystick | SNDTEST and DSTEST pass |
| `ess_es1868` | `[SND]_ess_isa_all` | control, sound; joystick and IDE have no driver in the pack | DSTEST passes. SNDTEST stops at check 44: the driver holds the position for up to 55 ms after `waveOutRestart`, to the millisecond as on SE |
| `ad1816` | `[SND]_analog_devices_ad1815_ad1816` | sound, MPU-401, joystick | SNDTEST passes. DSTEST stops at check 42: a 300 ms one-shot ends after 590 ms (SE: 700 ms) |
| `cs4236b` | `[SND]_crystal_cs423x` | sound, joystick, control, MPU-401 | SNDTEST and DSTEST pass, [compared with SE](sound.md#three-more-cards-against-windows-98-se) |
| `guspnp` | `[SND]_gus_pnp` | sound, Sound Blaster, MPU-401 | SNDTEST and DSTEST pass. SE's own first start left the card without resources (problem 15), so there is nothing to compare |
| `cmi8338` | `[SND]_cmedia_cm8338` | Sound Blaster, joystick, DOS box | SNDTEST and DSTEST pass |
| `vortex2` | `[SND]_aureal_vortex_2` | `MF\CHILD0000`; joystick, MPU-401, Sound Blaster | SNDTEST and DSTEST pass; the driver writes the same registers as on SE |

What they needed from win98rw besides the nodes:

- [shared IRQs](../cleanroom/vxd-services.md#83-several-vxds-on-one-irq)
  (Vortex 2);
- what [sound VxDs take for granted](../cleanroom/vxd-services.md#247-what-sound-vxds-take-for-granted):
  the FPU and the PM API of a VxD without an id (Vortex 2), the client's
  mode in `CB_VM_Status` and INT 21h while the Win16 driver runs
  (UltraSound);
- a DMA buffer for a VxD that asks for the first megabyte (UltraSound).

QEMU emulates none of these cards. The functions of SBPCI128 were not run
again.

### 3dfx Banshee and Voodoo 3

Before #636 the kernel stopped while the mini-VDD handled
`PNP_NEW_DEVNODE`. The reasons and what else the drivers need are in
[cleanroom/3dfx.md](../cleanroom/3dfx.md). On 23 December 2026, board
56A5 with 64 MiB, W98RW_VIDEO for the mode:

| Check | Voodoo 3 | Banshee |
|---|---|---|
| `DISPCHK /I /T`, 800×600 at 8 and 16 bpp | pass | pass |
| `HALTEST /T`, the same modes | pass, 14596 and 10700 KiB of video memory | pass, 14704 and 11280 KiB |
| `HALTEST /M`, 640×480, 8 → 16 → 8 and 16 → 8 → 16 | pass | pass |
| The desktop (`SHELL`), 800×600 at 8 and 16 bpp | drawn | the same picture |
| A second start on the same disk | the driver starts again, no `DISPDRV.STS` | the same |

Windows 98 SE on the same machine: DISPCHK and `HALTEST /T` pass on the
Voodoo 3. `HALTEST /M` on the Banshee gives the same surfaces, addresses
within the card and capabilities.

The cards were not tried in hardware. Glide runs [as on SE](#the-3d-boards-own-apis); Direct3D was not used.

### Matrox, Rendition, Rage 128 and others

On 23 December 2026 the display cards that both the pack and 86Box (master 9a0c0ee) have and that were
not tried yet ran on the machine above (board 56A5, 64 MiB; the MediaGX on its own board, `p5gxm`).
EXTRA's `[GFX]_matrox_all` is for the G200, G400, G450 and G550 only, which 86Box does not have. So the
older Matrox cards ran with the drivers of Windows 98 SE itself.

| Card in 86Box | PCI ID | Driver, mini-VDD | From |
|---|---|---|---|
| `millennium`, `mystique` | `102B:0519`, `051A` | `MGAPDX64.DRV`, `MGAPDX64.VXD` | SE |
| `ati_xpert128_pci` | `1002:5245` | `ATI2DRAA.DRV`, `ATI2VXAA.VXD` | `[GFX]_ati_rage_128` |
| `verite_v1000` | `1163:0001` | `VERITE.DRV`, `V1000.VXD` | `[GFX]_rendition_verite_1000` |
| `rdv2x_stealth_ii_s220` | `1163:2000` | `V2000.DRV`, `V2000VDD.VXD` | `[GFX]_rendition_verite_2200` |
| `tgui9440_pci`, 1 MiB | `1023:9440` | `TGIUL95.DRV`, `TRIDENT.VXD` | `[GFX]_trident_9320_9440_9660_…` |
| `mediagx` board | `1078:0104` | `GX95.DRV`, `GXMINI.VXD` | `[GFX]_mediagx` |
| `chips_69000` | `102C:00C0` | `VBEMP.DRV`, `VBE.VXD` | `[GFX]_vbemp` |

Each was installed with `DRVINST /F /A` (SE's with the INF's path), restarted, and starts by itself.

| Check | Result |
|---|---|
| `DISPCHK /I /T` and `HALTEST /T`, 640×480×8 | pass on all. VBEMP has [no DirectDraw HAL](../directx/ddraw.md#a-display-driver-without-a-hal) |
| The same at 800×600×16 | pass; the TGUI9440 at 640×480×16. Its 1 MiB leaves almost no video memory at 800×600×16, too little for HALTEST (check 11) |
| `HALTEST /T /M` and `/T /2`, 8 → 16 → 8 bits from the first and from a second program | pass on all but VBEMP, which was not asked |
| `DOSPRMPT /T`: a DOS window, graphics in it, full screen and back | pass on all |
| The desktop (`SHELL`), screenshots | right on all |

Windows 98 SE with the same drivers ran on the Millennium, Rage 128, both Verites and the TGUI9440, and
`HALTEST /T` ended without a failed check on each. The Mystique, the MediaGX and VBEMP were not run on SE.

3dfx Voodoo and Voodoo 2 (`[GFX]_3dfx_voodoo_1_(pyrogx_patched)`, `_2_`) and PowerVR PCX2
(`[GFX]_powervr_pcx1_pcx2`) are 3D boards next to a display card (GD5446). Their INFs install, the PCX's `VSGL.VXD` starts, DISPCHK
passes and the desktop stays as it was. DirectDraw offers no second device. [Their own APIs](#the-3d-boards-own-apis) draw as on SE.

DirectDraw's free memory on the Millennium (8 MiB) is SE's since #682, as it uses [both heaps](../cleanroom/ddhal.md#several-heaps) of the
driver: 8,081,408 bytes at 640×480×8 (3,887,104 before) and 7,774,208 at 16 bits, with the same free bytes after filling them.

The Matrox Impression Plus has [its own section](#matrox-impression-plus).

What was wrong in win98rw, by card:

- **Matrox**: modules are [known by file, not by their own name](../cleanroom/win16-display.md#2-loading-an-ne-module);
  the surface is higher than the mode; the driver has [its own brushes](../cleanroom/win16-display.md#fills-through-the-driver);
  VxD memory was closed to its DLL; INT 31h 0800h gave another address than
  [`_MapPhysToLinear`](../cleanroom/vxd-services.md#13-ldt-selectors-and-descriptors-for-vxds).
- **Rage 128**: the [VTDAPI device](../cleanroom/vxd-services.md#249-the-vtdapi-device), brushes with the
  chip's settings, the DirectDraw object behind a surface, [bitmaps in video memory](#rage-128-bitmaps-in-video-memory) (#784). DOS windows showed the desktop's pixels as text, as the kernel refused
  to guard a frame buffer that the mini-VDD had mapped in pages it had reserved itself.
- **Verite**: a [HAL without heaps](../cleanroom/ddhal.md#a-driver-without-heaps), CSVERITE.DLL's
  [own thunk stub](../cleanroom/win16-thunks.md#65-16---32-sl01), the mode in the registry while the driver sets it (V1000),
  wrong colours at 16 bits as [the masks alone say 5:6:5](../cleanroom/win16-display.md#5-dibeng), and a black square: the chip's own pointer (V1000).
  On the V2200 (#784) the mini-VDD's waits for the end of an INT 10h of its driver
  [never ended](../cleanroom/vxd-services.md#181-vmm-register-based), 137 of 139 in one HALTEST, which filled the kernel's table
  (`Call_When_VM_Returns: too many waiting`), and the first pattern after a mode change was drawn
  as [the one before it](../cleanroom/win16-display.md#fills-through-the-driver).
- **TGUI9440**: INT 31h took all of EDI from 16-bit code, whose high half was garbage. The driver then
  repeated its mode set through INT 10h many times. Its hook of INT 10h got a 32-bit frame. A second program
  crashed, because the connection of the 16-to-32-bit thunks was in the memory of the first.
- **MediaGX**: the card returns a palette register only while the screen does not use the palette, so a DOS picture came back from full screen in one colour.
  Its VGA BIOS hung in a DOS window on VBE function 4F05h, which the kernel now answers in text mode.

GDI32 uses the [bitmaps in video memory](../cleanroom/win16-display.md#bitmaps-in-video-memory) of the TGUI9440's and the Rage 128's driver.
The others have none that it could use.

W16HIGH.DRV and W16TEST check these without the cards: 5:6:5 by the masks, a surface higher than the mode, the pointer off, INT 31h from 16-bit code,
VTDAPI, and the thunks' connection. W16RECT.DRV (HALTEST) has bitmaps with a pitch of their own and takes a pattern brush where the last one was
for the same, and DPMITEST's check 29 waits with TESTVXD.VXD for a simulated interrupt; all three fail without #784. Lab scripts, probes and the SE disks' recipe: win98helpers, `templates/cloud86box/packgfx`.

#### Every mode

On 25 December 2026 (#796) MODEPROBE set every mode that a driver offers, through GDI32 and through DirectDraw, on both
systems: Rage 128, V2200, V1000, TGUI9440, Voodoo 3 and Banshee. The lists are the same, with the pitch, the masks and the
flags of each mode. The numbers are modes of GDI32 and of DirectDraw:

| Card | GDI32 | DirectDraw |
|---|---|---|
| Rage 128 | 40 | 54 |
| V2200 | 15 | 30 |
| V1000 | 13 | 43, among them 512×192 and 1024×384 |
| TGUI9440, 1 MiB | 9 | 15 |
| Voodoo 3 | 43 | 65 |
| Banshee | 57 | 70 |

HALTEST and DISPCHK pass in other modes up to 1600×1200 and at 24 and 32 bits on these, the MediaGX and VBEMP. Only
the MediaGX at 1280×1024×8 stops HALTEST (check 14), which has too little video memory left there.

Several programs one after the other crashed on two cards. Both were ours:

- **Rage 128**: `ATI2DRAA.DRV` writes to its HAL's DLL on each mode change until its
  [`DestroyDriver`](../cleanroom/ddhal.md#4-ddhalinfo) runs. GDI32 called that too late, after the DLL had gone.
- **V2200**: `V2000.DRV` works through `CSVERITE.DLL`, whose shared data was lost when the last program with a window ended.
  The DLL [stays now](../cleanroom/win16-thunks.md#65-16---32-sl01), and a call after its end gives the thunk's error value.

HALTEST `/2`, W16TEST (49) and W32TEST (134) check these without the cards.

#### The 3D boards' own APIs

Small programs drew three scenes through each API and took screenshots, on win98rw and on SE with the pack's libraries:

| API | Boards | Result |
|---|---|---|
| Glide 2 and 3 | Voodoo, Voodoo 2, Banshee, Voodoo 3 | the frame buffer has the same bytes |
| Glide 2 from a DOS/4GW program (`GLIDE2X.OVL`, #807) | the same four | the same bytes, and the same as from a Win32 program |
| SGL | PowerVR PCX2 next to a GD5446 with SE's `CIRRUSMM.DRV` | the same picture |
| VeriteGL | V1000 | the same picture |
| RRedline (#807) | V1000, V2200 | the buffers have the same bytes: fills, triangles (flat and Gouraud), strips, fans, rectangles, dots and lines |

The pictures differ only in the 58 or 230 pixels of the mouse pointer, which stood at the same place. On the V2200 the chip takes
no more RRedline commands after the first page flip, on SE too, so there it is one scene. The DOS program ran twice in one
session with a Win32 Glide program between, full screen from a DOS window, and the desktop came back each time. On the VBE desktop, without the Cirrus driver, SGL draws into system memory and nothing is seen.

What they needed:

- Glide: [thread local storage in the TIB](../cleanroom/3dfx.md#8-glide).
- Glide for DOS programs (#807), all in the [DPMI host of a DOS window](../DOSRUN.md#dpmi-in-dos-windows): data selectors with the B bit
  for a 32-bit client, or `GLIDE2X.OVL` said "DLL load aborted" on the Voodoo 3 and the Banshee, and a mapping of the frame buffer
  that [goes on as far as the mini-VDD's](../cleanroom/3dfx.md#glide-for-dos-programs), or Glide read and wrote the DOS
  program's own memory. Two more were found on the way with a program that crashed: DOS/4GW printed no error report but faulted for ever, and
  a return address without a segment stopped the kernel.
- SGL: a device whose [loader is its own VxD](../cleanroom/configmg.md#7-nodes-at-work),
  [`_GetFreePageCount`](../cleanroom/vxd-services.md#page-service-reference) with the lockable pages, a flipping chain in video
  memory from a driver that [leaves the pitch 0](../cleanroom/ddhal.md#several-heaps), and [the window's steps](../directx/ddraw.md#the-window-in-exclusive-mode)
  of exclusive mode: it draws nothing until its window hears `WM_ACTIVATEAPP`.
- VeriteGL: `CreateFile` for [a VxD that runs already](../cleanroom/dioc.md#2-names) under another module name,
  [`OpenFile`'s search](win32.md#where-openfile-looks), and an escape that reads
  [behind the bytes it was given](../cleanroom/win16-display.md#win16-escape-during-driverinit).

#### Rage 128: bitmaps in video memory

`ATI2DRAA.DRV` puts bitmaps like the screen in video memory through a selector of its own, in rows only as long as the
chip needs. GDI32 did not use them until #784, so each copy between such a bitmap and the screen went over the bus. The CPU also has to wait with
the bitmap as the argument of `BeginAccess`: with the screen it drew too early at 16 bits, and 13 of HALTEST's 42 scenes differed.

42 GDI pictures drawn in and out of bitmaps have the same pixels as before and as on SE at 640×480 with 8 and 16 bits, except
for one of lines, which differs from SE before and after. Times in ms, 86Box, 24 December 2026:

| | 8 bits: before | now | SE | 16 bits: before | now | SE |
|---|---|---|---|---|---|---|
| The screen into a bitmap | 399 | 1 | 2 | 2 | 4 | 3 |
| What is under a window, saved and put back | 148 | 3 | 2 | 8 | 8 | 3 |
| Masked pictures into a bitmap | 53 | 10 | 11 | 156 | 19 | 13 |
| Moves inside a bitmap | 12 | 10 | 5 | 54 | 18 | 5 |
| A bitmap to the screen | 56 | 0 | 3 | | | |

### Matrox Impression Plus

`mga_impression_plus_pci` (`102B:0D10`) with SE's `MGA.DRV`, `MGA.VXD` and `SXCIEXT.DLL` (`MSDISP.INF`), 86Box, 24 December 2026. The
card has no linear frame buffer: a 4 KiB bank on its 16 KiB PCI aperture, which the driver gives to
[VFlatD's function 3](../cleanroom/vdd.md#a-window-switched-by-the-driver). Its BIOS has no VBE mode either, so without its driver the
desktop is in VGA mode 13h, 320×200×8.

| Check | win98rw | Windows 98 SE |
|---|---|---|
| The desktop at 640×480×8 | right | right |
| `DISPCHK /I /T` | pass at 640×480×8 and 800×600×16 | pass at 640×480×8 |
| The desktop at 800×600×16 | right | not run |
| `DOSPRMPT /T` | pass | not run |
| `HALTEST /T` (#705) | pass, 121 checks; 240 fills as in memory | pass |
| Lines on the screen (#725, [below](#lines-of-the-impression-plus)) | SE's pixels | 27 of HALTEST's 40 line pictures differ from memory, by the chip's rounding |
| `CreateSurface` in video memory | 88760233h, no DirectDraw hardware (8876017Ch before #705) | 88760233h |
| Caps without a HAL (`GetCaps`), caps of the primary | hardware caps 0A000000h; 8A00h, in system memory (the HEL's caps and C200h before #705) | hardware caps 0A000000h; 8A00h |

The last two rows are DirectDraw's answers for [any driver without a HAL](../directx/ddraw.md#a-display-driver-without-a-hal).
HALTEST now checks them there and ends with `no HAL of the display driver: PASS`, on SE too.

What was wrong: the kernel had no function 3 of VFlatD, and [DIBENG's functions](../cleanroom/win16-display.md#5-dibeng) did not
return with the PDEVICE's selector in ES, through which `MGA.DRV` fills in its PDEVICE.

86Box (ad1284d) answers a 32-bit read at an address that is no multiple of 4 in this card's aperture with the dword around it (`athena_win_readl`).
A raster operation that reads the screen then gives wrong pixels: 162 of HALTEST's 240 fills differed. A real bus gets such a read in parts. The
runs above are with a fix of that, in win98helpers, `templates/cloud86box/packgfx`.

#### Lines of the Impression Plus

Until #725 the chip drew every solid line one pixel wide in black, and none at all in XOR: 28 of HALTEST's 40 line pictures
differed from memory, by up to 3873 pixels. The driver keeps [a copy of the pen's colour](../cleanroom/win16-display.md#lines-through-the-driver) behind the
engine's 12 bytes, and GDI32 changed the engine's colour only. That also applied to outlines that the chip draws.

Compared with SE on the same emulated machine, 24 December 2026, at 640×480 with 8 and 16 bits a pixel (`MGA.DRV` has no mode of 24):

| | Before | Now |
|---|---|---|
| HALTEST's 40 line pictures, on the screen and in memory | not compared | all pixels as on SE, both depths |
| 600 random lines and polylines, 16 raster operations, clip regions | not compared | all pixels as on SE, both depths |
| 20 pictures of lines in 14 colours, 8 bits | not compared | all pixels as on SE |

27 of the 40 pictures still differ from memory, by 2 to 95 pixels, on SE in the same places: where a line passes
midway between two pixels, the chip takes the one away from the line's start when it goes down and the one towards the start when it goes up, GDI the other one. HALTEST notes that and does not fail; it does fail when a line on the screen
does not start with the pen's colour, which finds the old fault.

A line cut by the screen's edge had one pixel less than on SE at its start (5 of the 600), because SE
[cuts level and upright lines itself](../cleanroom/win16-display.md#lines-through-the-driver). With that the S3 Trio64V2 has SE's pixels in all 600 too, 594 before.
The Millennium, Rage Pro and Voodoo 3 draw the same pictures as before, and `HALTEST /T` passes on them.

Not SE's, in 20 pictures of rectangles, ellipses and polygons in random raster operations at 8 bits: up to 3 pixels of an outline, mostly
at the picture's edge, and in two pictures SE has rows of a dithered brush across the whole screen, which are not in its own bitmap in memory. We draw those right.

## SMART through SMARTVSD

Disk monitoring programs open `\\.\SMARTVSD`, the `SMARTVSD.VXD` of
Windows 98 in `SYSTEM\IOSUBSYS`. `SMRTPROB.EXE` (`tools/smartprobe`,
`make images`) asks it for the version block, IDENTIFY and the SMART
commands on drives 0 to 4, and sends requests that must fail. It writes
`C:\SMRTPROB.LOG` and the debug console (port E9h). Copy the driver from
your own Windows 98 and run on `test.img`:

    W98RW /T TESTVXD.VXD
    W32RUN SMRTPROB

On 22 December 2026 Windows 98 SE (QuickInstall micro 1.1.0) and win98rw
(486 build) ran it in QEMU 8.2.2, with one disk and an empty CD-ROM drive
on the second channel:

| Request | Windows 98 SE | win98rw with ESDI_506 and VOLTRACK | win98rw, the kernel's disk driver |
|---|---|---|---|
| Version | 24 bytes, `01 02 00 45 07` | the same | the same since #680 (before: `01 02 00 01 07`, the disk only) |
| Disk: IDENTIFY, SMART attributes, thresholds | 512 bytes | the same | the same |
| Disk: enable, disable, return status | success, 12 bytes | the same | the same |
| Disk: a command the drive refuses | error 22 with data, else error 1, driver error 1 and the drive's error 4 | the same | the same |
| CD-ROM: IDENTIFY PACKET DEVICE | 512 bytes | the same | the same since #680 |
| No such drive, a reply buffer of the wrong size, other commands | error 1, the byte count left alone | the same | the same |

On 23 December 2026 the whole output of `SMRTPROB` on the kernel's own
drivers was identical to the run with ESDI_506 and VOLTRACK, with one and
with two CD-ROM drives (version `01 02 00 67 07` with two), empty and
with a disc. With all of SE's `IOSUBSYS` drivers present it still works.

The IDENTIFY data differ only by the geometry of the two disks. The
driver refuses a request (error 1, driver error 9) when the reserved
fields of the reply are not zero before the call, on both systems: a
probe that fills its buffer with a pattern sees no answer at all.

With ESDI_506 the calls that reach the drive wait inside
`DeviceIoControl`, in IOS's synchronous request (`sync_wait` in
`kernel/ios.c`), until the drive's interrupt. Breakpoints on
`Wait_Semaphore` and `_BlockOnID` were not reached during a call. No
call took more than a second.

## Chip drivers on the laptops

Our own drivers for the display chips ([directx/hal.md](../directx/hal.md))
are tested in CI on QEMU's Cirrus Logic 5446 and Radeon 7000. The laptops
with a chip we have a driver for: the Libretto 20CT (Cirrus Logic
CL-GD7548), the Libretto 70CT (C&T 65550), the VAIO PCG-C1X (NeoMagic
NM2200), the VAIO PCG-C1MW and the Flybook A33i (ATI Radeon Mobility M6),
the VAIO PCG-C1VP and PCG-Z505LE (ATI Rage Mobility M1).

The 70CT's C&T 65550 is on VESA Local Bus. If there is no PCI display
controller, the driver checks legacy VGA registers after the BIOS sets a
compatible 1 MiB linear framebuffer. The 20CT's GD7548 is also checked
this way if it is strapped for VL/486 local bus rather than PCI. 2D copy
is enabled on a recognized GD7548, while the 65550 also attempts fills
and keyed copies. The legacy path does not use the hardware cursor,
overlay, or fast page flips. Set `W98RW_ACCEL_VLB=0` before starting Win32
to disable only the legacy path. If the BIOS does not supply a compatible
linear mode, a recognized VLB chip is logged but uses software rendering;
save its log line and the VBE mode line.
These checks do not prove that a particular laptop has a linear VBE mode.

On each:

1. `W32RUN DXTEST`. It shows moving sprites for eight seconds, then the
   summary. Expect `DXTEST: device` with the chip's name (`Cirrus Logic
   CL-GD7548`, `C&T 65550`, `NeoMagic MagicMedia 256AV (NM2200)`, ...;
   on a chip we have no driver for: `win98rw DirectDraw HEL`), the speed
   lines, and `DXTEST: PASS`. Note any garbage on the screen during the
   sprites. Look in the log for `gdi: ... fills do not work`, `copies do
   not work` or `no source colour key`: the check at start-up found the
   chip drawing something else than the driver expects, and the CPU does
   that part. Send those lines: they say what to fix.
2. `SET W98RW_DDHAL=0`, then `W32RUN DXTEST` again: the same test with
   the CPU doing all blits, for comparison. `SET W98RW_DDHAL=` afterwards.
3. `W32RUN GUITEST` (expect `GUITEST: PASS` and a normal window), then
   `W32RUN SHELL`: open the Start menu and a few windows, drag them
   around and over each other, open and close the DOS window. Look for
   areas that are not redrawn, wrong colours or stripes. Where the log
   says `gdi: hardware cursor at`, the mouse arrow is the chip's own:
   check that it has the usual shape (black outline, white inside), no
   box around it, follows the mouse without leaving a trail, and stays
   right after the DOS window and after DXTEST. `SET W98RW_HWCURSOR=0`
   makes GDI draw it instead, for comparison.
4. If something is wrong: `SET W98RW_ACCEL=0` turns the chip driver off
   everywhere; repeat the step that failed, to see whether it is ours.
5. `W32RUN ACCTEST`: the blitter against the CPU at every depth, then
   the mouse arrow over a blue square for three seconds; expect
   `ACCTEST: PASS` and an arrow that looks like the usual one.
6. `W32RUN OVLTEST` (the Rage Mobility, Radeon M6, C&T and NeoMagic
   laptops): the overlay checks, then for five seconds a picture moving
   from the top left corner down and right: a red left half and a white
   right half inside a black frame. Expect `OVLTEST: ... PASS`, the
   picture inside the frame (not over it), sharp halves of the right
   colours, and nothing left behind on the screen afterwards. Note how
   far the picture is from where it should be if it is offset or cut.
   `SET W98RW_OVERLAY=0` turns the chip's overlay off (OVLTEST then
   checks that there is none).
7. On Windows 98 on the same laptop, DXTEST writes `DXTEST.LOG` next to
   itself: send it with the win98rw summary lines, for the comparison.
