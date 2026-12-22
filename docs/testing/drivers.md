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
| Version | 24 bytes, `01 02 00 45 07` | the same | 24 bytes, `01 02 00 01 07`: the disk only |
| Disk: IDENTIFY, SMART attributes, thresholds | 512 bytes | the same | the same |
| Disk: enable, disable, return status | success, 12 bytes | the same | the same |
| Disk: a command the drive refuses | error 22 with data, else error 1, driver error 1 and the drive's error 4 | the same | the same |
| CD-ROM: IDENTIFY PACKET DEVICE | 512 bytes | the same | error 1, driver error 0Ah: open |
| No such drive, a reply buffer of the wrong size, other commands | error 1, the byte count left alone | the same | the same |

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
