# Disks and boot

[Manual testing](../TESTING.md) · [What to send](../TESTING.md#what-to-send)

## Images

GitHub Actions (Actions tab → the run you want → Artifacts) publishes
the images of each CPU build ([BUILD.md](../BUILD.md)). The quick check of
every PR and push (workflow `CI`) builds only the Pentium MMX one; the
full run (workflow `Full`, [STRUCTURE.md](../STRUCTURE.md#ci)) has all three:

| Artifacts | Build | Laptops |
|---|---|---|
| `win98rw-system`, `win98rw-images` | 486 | Libretto 20CT; runs on all of them |
| `win98rw-system-pmmx`, `win98rw-images-pmmx` | Pentium MMX | Libretto 70CT, VAIO C1X |
| `win98rw-system-p2`, `win98rw-images-p2` | Pentium II/Crusoe | VAIO Z505, C1VP, C1MW, Flybook A33i; the secondary tier |

`win98rw-system*` holds `system.img` and `setup.iso`, a small download.
`win98rw-images*` holds everything in the table below marked "yes", the
kernel (`W98RW.COM`, `W98RW.SYS`, `kernel.map`) and the logs of the
automatic tests (`logs/`). A build started on a CPU that is too old for
it stops in the loader with `This build of win98rw needs a CPU with ...`
(exit code 9); the loader's first line names the build.

| Image | What it is | In the artifacts |
|---|---|---|
| `system.img` | the system disk: a hard disk image with the whole system and the tests worth running on a laptop; boots straight into the desktop. For real hardware, 86Box and QEMU (next section) | yes |
| `setup.iso` | the [setup medium](../SETUP.md) for a CD or a USB stick: installs the system on a formatted partition | with `system.img` |
| `interactive.img` | a test disk for 86Box and QEMU: FreeDOS, the kernel with the `TESTVXD.VXD` test driver, the DOS tests one by one (`V86TEST` … `SBTEST`), `SNDTEST`, `DSTEST`, then the shell with `FM`, `CONTROL`, `REGEDIT`, `DOSPRMPT`, `DRVINST` and `NEWVM` | yes |
| `input.img` | a test disk for the joystick in 86Box: `DITEST` live, then the control panel's game controllers page | yes |
| `test.img` | the disk of the automatic tests; not needed by hand | yes |
| `bench.img` | the disk of the speed measurements ([BENCH.md](../BENCH.md)) | yes |
| `sound.img`, `rec.img`, `native.img`, `video.img`, `ati.img`, `dispdrv.img`, `wdm.img`, `wdmsnd.img`, `wdmrec.img`, `usb.img`, `serial.img`, `ifs.img` | the disks of the automatic runs on QEMU's other sound chips, its AC'97 input, a native sound driver, its Cirrus Logic and its ATI Radeon card, an installed display driver on its standard VGA, its `edu` device for the WDM layer, its AC'97 for WDM sound and recording, its USB controllers, its serial port with the test agent, and a file system driver with the CD-ROM | no; `make images` builds them |

All the images are hard disk images that boot by themselves (no floppy):
the test disks share a base set of files, with different startup
commands and some extra files per image. The builder adds 96 MiB to
`test.img` for the main tests and usually 16 MiB to the other images.
For example, a build with a 104 MiB `test.img` had a 24 MiB
`interactive.img`. Attach the image as the first IDE disk in 86Box or
QEMU with 16 heads, 63 sectors per track and the cylinder count printed
by `make images` for that build (image size in bytes divided by 516096).

## The system disk

`system.img` is a hard disk image with the whole system, made to be
written to a CF or SD card in a CF/SD-to-IDE adapter (or to the laptop's
own hard disk) and booted directly: there is no install step. For a
disk that has to stay in its computer or keep other files there is the
[setup medium](../SETUP.md). FreeDOS
starts `W98RW` from `FDCONFIG.SYS` (`INSTALL=`, before the shell, so
`COMMAND.COM` finds XMS and swaps itself out while a program runs:
about 570 KiB stay free in a DOS window), after
[WININIT](../cleanroom/wininit.md) has replaced the files a setup program
found in use, then `AUTOEXEC.BAT` (`scripts/autoexec.bat`) runs
`C:\WINDOWS\WINSTART.BAT` if a setup program left one, and starts the
desktop shell. Its
`Shut Down` returns to the DOS prompt, with our kernel still running
under it.

Layout (one FAT16 partition, C:, label `WIN98RW`):

| Path | Contents |
|---|---|
| `C:\` | FreeDOS (`KERNEL.SYS`, `COMMAND.COM`), `FDCONFIG.SYS`, `AUTOEXEC.BAT` |
| `C:\WINDOWS` | `W98RW.COM`, `W98RW.SYS`, `W32RUN.COM`, `NEWVM.COM`, `DOSMOUSE.COM`, `START.COM`, [`SUBST.COM`](../cleanroom/subst.md), the system DLLs, the programs `SHELL`, `FM`, `CONTROL`, `REGEDIT`, `DOSPRMPT`, `DRVINST`, `GRPCONV`, `W16RUN`, `W98AGENT`, `W98SYNC`, [`WININIT`](../cleanroom/wininit.md), the fonts, `SYSTEM.INI`, `WIN.INI` and the registry (Russian); the folders installers look for: `Desktop`, `Start Menu\Programs` (shown under Start → Programs), `StartUp`, `C:\My Documents` and `C:\Program Files\Common Files` |
| `C:\WINDOWS\DRIVERS` | [Optional display and sound modules](../BUILD.md#optional-device-modules). Omitted with `MODULES=minimal`. |
| `C:\WINDOWS\SYSTEM32\DRIVERS` | `KS.SYS`, `PORTCLS.SYS` and `DRMK.SYS` for [WDM sound](../WDM.md#sound) |
| `C:\WINDOWS\SYSTEM` | `REGSVR32.EXE`, `GDI.EXE`, `USER.EXE` and `KRNL386.EXE` ([versions only](../cleanroom/file-versions.md)), `NTKERN.VXD`, `NTOSKRNL.EXE`, `HAL.DLL`, `PCI.DLL`, `KSUSER.DLL` and DirectX (`DDRAW`, `DSOUND`, `DINPUT`, `D3D*`, `DM*`, `DPLAY*`, `QUARTZ` …) and `OPENGL32`, `GLU32` and `W98GL`, where Windows 98 has it: some games look for `DDRAW.DLL` there before loading it |
| `C:\TESTS` | the DOS tests (`V86TEST` … `SBTEST`, without `VXDTEST`), `W32TEST`, `CONTEST`, `CRTTEST`, `NLSTEST`, `TTTEST`, `GUITEST`, `REGTEST`, `DIOCTEST`, `APPTEST`, `COMTEST`, `FSTEST`, `SNDTEST`, `DSTEST`, `RECTEST`, `DMTEST`, `DITEST`, `DXTEST`, `HALTEST`, `GLSOFT`, `GLTEST` with `GLTICD.DLL`, `ACCTEST`, `KDRVTEST`, `OVLTEST`, `DRUNTEST`, `SWAPTEST`, `D3DTEST`, `D3D8TEST`, `D3D9TEST`, `RMTEST`, `AVITEST` and `QZTEST` with their video files, `W16TEST` with `W16TEST.DRV`, `W16DLG.DLL`, `W16FAIL.DLL`, `W16MID.DRV` and `W16APP.EXE`, `W32PROBE`, `W98BENCH` and `W98BNCHX` ([the benchmark for a real laptop](../BENCH.md#on-a-real-laptop)), `DISKBG`, `VDDPROBE`, `VDSPROBE`, `TASKPROB`, and for [AGP memory](gart.md) `NLPROBE` and `GARTTEST` |

The system disk does not install the test devices from `TESTDRV.INF`.
Use [`make test-w16`](../BUILD.md#focused-builds-and-tests) for the full
`W16TEST /T` run including SETUPX. The [display probes](display.md) can
run directly from the system disk.

`C:\WINDOWS` and `C:\TESTS` are on the `PATH`, so a test runs from
anywhere as `DXTEST` (a Windows program typed by name at the DOS prompt
runs through `W32RUN` by itself; `W32RUN DXTEST` does the same) or
`V86TEST` (DOS programs). For a bare program name, W32RUN tries the regular loader
directories and the current directory before searching `PATH`. Use
`W32RUN C:\TESTS\DXTEST` to select that copy explicitly. System DLLs
are found next to `KERNEL32.DLL` and in the system folder
(`GetSystemDirectory`). All the commands in this document are typed at
the DOS prompt after `Shut Down`, unless a section says otherwise.
Programs of your own (Winamp, IrfanView, games) go anywhere on C:.

**Size.** The image is about 120 MiB (243 cylinders of 16 heads x 63
sectors). Free space depends on the modules, fonts and drivers installed. A card sold as 128 MB holds about
122 MiB, so it fits on any card from 128 MB up; the rest of a bigger card
stays unused. `make system SYSTEM_MB=n` makes another size (16 to 2047).
`make system VCREDIST=1` adds Microsoft's Visual C++ runtime installers
in `C:\VCREDIST` for testing programs that need them ([VCREDIST.md](../VCREDIST.md)).
`make system DRIVERPACK=1` adds a pack of Windows 98 drivers in
`C:\DRIVERS`, and the disk grows by its size ([DRIVERPACK.md](../DRIVERPACK.md)).
Keep it at most 500 on the Libretto 20CT and other BIOSes without LBA
(the INT 13h extensions): they reach only the first 504 MiB of a disk.

**Writing it.** The whole card is overwritten, partition table
included.

- Windows: [Win32 Disk Imager](https://sourceforge.net/projects/win32diskimager/)
  (pick `system.img`, the card's drive letter, Write) or
  [Rufus](https://rufus.ie/) (Device: the card; Boot selection:
  `system.img`, choose "DD image" if it asks). Rufus hides cards it
  takes for fixed disks: "Show advanced drive properties", "List USB
  hard drives".
- Linux: `sudo dd if=system.img of=/dev/sdX bs=1M conv=fsync status=progress`
  (`lsblk` shows which `/dev/sdX` is the card).
- macOS: `diskutil list`, `diskutil unmountDisk /dev/diskN`, then
  `sudo dd if=system.img of=/dev/rdiskN bs=1m`.

Afterwards the card is an ordinary FAT16 disk: any computer can copy
files to it. Into the image itself, mtools copies them:
`mcopy -i system.img@@32256 PROGRAM.EXE ::/`.

**On the laptop.** In the BIOS setup the IDE disk type should be "Auto"
(or "User" with the geometry the BIOS detects for the card); boot from
the hard disk. The image does not depend on the geometry the BIOS
chooses for the card: the boot record reads the partition by its LBA
start and gives the FreeDOS boot sector the BIOS's own geometry, and
FreeDOS goes by LBA too. On a BIOS whose geometry differs from 16 x 63
FreeDOS may print a warning about the partition's CHS values at start;
it is harmless.

**If it does not start.** `No active partition`, `Disk read error` or
`No boot sector` come from the boot record: send a photo. At FreeDOS's
`Starting FreeDOS` F5 skips `FDCONFIG.SYS` and `AUTOEXEC.BAT` and F8
asks about each line. If `W98RW` refuses to start (a build for a newer
CPU, too little memory), `W32RUN` says there is no DPMI host and the
DOS prompt stays; `C:\WINDOWS\W98RW` can be
started by hand. A red `win98rw PANIC` line at any time: send a photo
and the kernel log (next section).

### Downloads without a GitHub account

CI artifacts can be downloaded only when logged in to GitHub. For a
test machine that should fetch an image with a plain URL (a browser,
`curl -LO`, PowerShell `Invoke-WebRequest`), run the workflow **Release
images** (Actions → Release images → Run workflow; enter a commit, a
branch or a tag, and the CPU build or `all`;
[STRUCTURE.md](../STRUCTURE.md#ci)). It publishes the pre-release
`build-<commit>` with `win98rw-<cpu>-<commit>.img`, the same disk as
`win98rw-<cpu>-<commit>.vdi` for VirtualBox, the setup medium
`win98rw-<cpu>-<commit>-setup.iso`, and SHA-256 sums; the job
summary lists the download links, which have the form
`https://github.com/Ultrarr/win98rw/releases/download/build-<commit>/win98rw-<cpu>-<commit>.img`.
The workflow builds the commit but does not test it: the CI run of the
commit says whether it passed. These images are built with the default
options and hold no Microsoft files; `VCREDIST=1` and `DRIVERPACK` images
are never published ([THIRD_PARTY.md](../../THIRD_PARTY.md)).
Old `build-*` pre-releases can be deleted on the Releases page when no
longer needed.

## Laptop profiles on 29 December 2026

For [plan item 20](../PLAN.md#scheduled-runs), use a fresh copy of
`system.img` from `c106fd35e924ce4c47853b71a908620ff5206223` for each
boot. SHA-256 before adding the test launcher:

| CI run | CPU | SHA-256 of the uncompressed disk |
|---|---|---|
| [Full](https://github.com/Ultrarr/win98rw/actions/runs/52450847722) | 486 | `cba5f92989a150f2b58b89cfb9bd316d6c2abdbcb90ec45f5f1caaad17c63168` |
| [CI](https://github.com/Ultrarr/win98rw/actions/runs/52450841139) | PMMX | `ae557adff2a9b47b25312531b7d464e7a71f63d6544e3b7cd577e56f65c674df` |

Use the [86Box profiles](../../86box/README.md) with saved BIOS settings,
a 1.44 MB floppy drive and clock synchronisation disabled. Attach the disk
as IDE primary master (243 cylinders, 16 heads and 63 sectors per track).
Keep the system binaries from CI. The local Startup program checked for
`Progman` and `Shell_TrayWnd`, played one second of 11025 Hz unsigned
8-bit mono PCM via the wave mapper and waited for `WHDR_DONE`. Run
`C:\TESTS\W98BENCH.EXE /a` from its directory. Close the taskbar and
confirm Shut Down. Verify that a command after the desktop loop in
`AUTOEXEC.BAT` runs. Calling `ExitWindowsEx` from a separate launcher
did not close the shell in the first C1X trial.

All rows below reached the 640×480×8 desktop. For completed runs the
benchmark returned 0, `C:\TESTS\WIN98RW.TXT` ended with `done` and
DOS wrote the marker. The clock column gives QPC and tick count against CMOS, with
one value when both readings agree. The times are guest readings. Audio completion says nothing
about speaker quality. The machines stand in for laptops.

| Profile and 86Box build | Wave device and completion | W98BENCH elapsed, clock | DOS |
|---|---|---|---|
| 20CT, 486SP3C, AMD DX4-75, 20 MiB, GD5428 VLB, 9001 | PC Speaker, 1025 ms | 107.29 s, 99.72% | yes |
| 70CT, TX97, Tillamook 166, 32 MiB, C&T 69000, 9001 | Yamaha OPL3-SA3, 1025 ms | 83.33 s, 100.03% | yes |
| Same 70CT with `W98RW_ACCEL=0` | Yamaha OPL3-SA3, 1025 ms | 83.40 s, 100.02% / 100.03% | yes |
| C1X, SL-56A5, Tillamook 266, 64 MiB, GD5446 PCI, 11669 | PC Speaker, 1039 ms | 94.08 s, 99.98% | yes |
| Same C1X with `ess_es1688` | ESS AudioDrive ES1688, 1029 ms | 94.08 s, 99.98% | yes |

Read back `C:\W98RW.LOG` after shutdown.

- On the 20CT the log recorded PC speaker output and a PS/2 mouse that
  did not answer. On the [separate CompactFlash boot](pccard.md#cold-boot-on-29-december-2026)
  with build 11669 the mouse initialised. No physical input was tested.
- On the 70CT the log identified PCI 102C:00C0 and reserved sound ports
  530h–537h. With the default display driver the full boot, stock
  benchmark and return to DOS took 4344 seconds on the host. Allow
  at least 75 minutes on a comparable host. The earlier stops at 625
  and 650 seconds preceded `gdi.fill`. At 922 seconds the third run
  had reached `gdi.arial` but the next result was still pending.
  The completed run measured 6.65 µs for `gdi.fill` and 3.87 µs for
  `gdi.scroll`. Setting `W98RW_ACCEL=0` before W32RUN on the same
  profile gave 1679.56 µs and 26344.36 µs respectively.

  The times in the report use the guest clock. In a separate diagnostic
  run, time batches of 1, 2, 4, …, 4096 calls to `draw_fill` with
  [round_of](../../tools/w98bench/w98bench.c) and log each batch.
  The last 4096 fills took 25.68 ms in the guest. The host saw about
  10 seconds between the last two log updates. Repeating this check
  with `draw_scroll` up to 1024 calls gave 3.87 ms for the last batch
  in the guest and about 7.6 seconds between host observations of
  the 512 and 1024 results. The stock benchmark doubles the batch
  size until it reaches 300 ms of guest time or the iteration limit,
  then repeats that batch twice. These timings describe the emulator
  and cannot predict the speed of the physical laptop.
- On the C1X build 9001 saved the TX97 at 233 MHz (3.5×) and dropped
  the sound card. Build 11669 retained the ES1869 on the SL-56A5 at
  266 MHz. The local ROM set lacked `ESS1869.BIN`. Both runs logged
  PC speaker playback. For the separate ES1688 control the log
  showed reservations at 220h–22Fh and 330h–331h. ES1869 output remains
  unverified.

## The kernel log

The kernel writes `C:\W98RW.LOG` only when C: is a writable FAT volume
on an IDE disk managed by the kernel. With a USB drive as C: or with
`DISK=BIOS`, the kernel leaves both log files untouched. An existing
file can then be from an older boot. On a supported drive the kernel
saves the log as follows (`kernel/klog.c`):

- every 2 seconds when there is something new, sooner when it is more than 2 KiB (a long piece in parts of
  0.5 KiB or more, one a timer tick, as interrupts are off meanwhile),
  when the desktop ends (`Shut Down`) and before a restart;
- on a kernel panic, at once: the red `win98rw PANIC` line is the
  file's last line. The disk is written by polling with interrupts off,
  whatever it was doing (only on IDE disks addressed by LBA, which every
  CF/SD adapter is);
- what the log said before the file could be made (the boot up to the
  disk driver) comes first: the kernel keeps 32 KiB of it in memory until then, 16 KiB afterwards.

The file is 256 KiB, read-only, made again at each start; the log of the
previous start becomes `C:\W98RW.OLD`. So after a crash the log is in
`W98RW.LOG` until the next start, and in `W98RW.OLD` after it: restart
once at most before copying it. Lines end in CR LF; the text ends at
the line `----- end of log -----`, followed by spaces up to 256 KiB.
The marker can span two sectors. In the last sector of the file, the
snapshot may omit the last few bytes to fit the marker. The live buffer
keeps those bytes until the sector fills. Writing then continues a
quarter of the way into the file, preserving the beginning of the boot.
After a wrap, text past the marker belongs to the previous pass.

To read it, take the CF/SD card out and copy the file on another
computer, or at the DOS prompt `TYPE C:\W98RW.LOG | MORE`, or open it in
`FM`. The setting "Kernel log file" on the win98rw settings page
(`LOGFILE`, [SETTINGS.md](../SETTINGS.md)) turns it off. The kernel also
writes its log to QEMU's and 86Box's debug port (`-debugcon`, test
images only), to a USB serial adapter ([USB.md](../USB.md)) and to the
serial port ([SERIAL.md](../SERIAL.md)); the file
holds the same lines.

**86Box.** Set the machine up from one of our profiles
([../86box/README.md](../../86box/README.md)). In its settings, Storage,
Hard disks: Add, Existing, `system.img` on IDE channel 0:0, with 63
sectors, 16 heads and 243 cylinders (the default size; for another
`SYSTEM_MB` the build prints the cylinders). Remove the floppy image so
the BIOS boots from C:.

**QEMU.** `qemu-system-i386 -cpu pentium3 -m 64 -hda system.img`.

**VirtualBox.** VirtualBox does not attach a raw `.img` as a hard disk.
The workflow `VDI` (Actions → VDI → Run workflow, by hand) turns the
newest CI disk into `system.vdi` (artifact `win98rw-system-vdi-<cpu>`,
[STRUCTURE.md](../STRUCTURE.md#ci)); for a local build convert it with
`VBoxManage convertfromraw system.img system.vdi --format VDI` (or
`qemu-img convert -f raw -O vdi system.img system.vdi`). New virtual
machine, type "Windows 98", without a new hard disk; then in Storage
attach `system.vdi` as the primary master of the **IDE** controller
(the kernel drives IDE disks only, not SATA/AHCI), 64 MiB of memory or
more, graphics VBoxVGA, audio Sound Blaster 16.

**Another DOS.** `W98RW.COM` and `W98RW.SYS` also start from any
bootable DOS medium: copy them into one folder and run `W98RW`. Boot
without EMM386, JemmEx and HIMEM: the loader refuses to work under them
and says so.

## The step-by-step disk in 86Box

`interactive.img` shows the start step by step, which helps when the
system disk does not come up.

1. Attach `interactive.img` as the hard disk instead of `system.img`
   (Storage, Hard disks, as for [the system disk](#the-system-disk), with the cylinders
   `make images` printed for it) and boot from C:. EMM386/JemmEx are
   not needed.
2. Expected output: `RESULT: PASS` from the loader, then `V86TEST: PASS`,
   `XMSTEST: PASS`, `EMSTEST: PASS`, `VCPITEST: PASS`, `PICTEST: PASS`, `DPMITEST: PASS`, `VMTEST: PASS` and
   `VXDTEST: PASS` (during VMTEST the screen switches to the second VM
   for a second and back). Without the `BLASTER` variable `SBTEST`
   prints `SBTEST: SKIP`. Then come `SNDTEST`, `DSTEST` and the shell.
   If something hangs or a red `win98rw PANIC` line appears, send a
   photo.

## A boot that stops in QEMU

When the desktop does not come up in the `system` and `setup` groups,
`scripts/sysboot.py` asks QEMU where the machine stands and puts it in
the run's log: the registers five times, 0.2 s apart, both interrupt
controllers and the text on the screen, with a screenshot next to the log.

- The last `screen:` line shows how far DOS, the loader or the kernel
  came. The system disk's log has no line before the desktop's `gdi:`
  ones, so an empty log only says that the boot stopped before those.
- `EIP` from C0000000 up is the kernel's: look it up in `kernel.map`.
  With VM in EFL (bit 17) it is DOS code at `CS:EIP`.
- `HLT=1` each time with IRQ 0 masked in pic0's `imr` (bit 0) or left in
  its `isr` means that nothing wakes the CPU any more. A changing `EIP`
  is a loop. No answer at all means that QEMU itself is stuck.

**486 boots, 27 December 2026.** One boot of `system-486-20m` had
stopped before its first log line for 90 s during #876, on a busy cloud
host. That log told no more, and the cause is not known. On `e18d046` it did not come back in
3145 boots of the 486 build's `system.img` (QEMU 8.2.2 with TCG,
`-cpu 486`, 20 MiB, four host CPUs), each until the desktop loaded its fonts:

| Machines at once, host | Boots | Stopped | Slowest |
|---|---:|---:|---:|
| 1 | 46 | 0 | 2.7 s |
| 4 | 631 | 0 | 3.0 s |
| 8 | 777 | 0 | 6.3 s |
| 20 | 176 | 0 | 40.2 s |
| 8, each QEMU stopped at random for 30 ms on average, 50 ms apart | 430 | 0 | 5.9 s |
| 12, for 150 ms, 200 ms apart | 480 | 0 | 9.6 s |
| 8, for 10 ms, 10 ms apart | 398 | 0 | 5.8 s |
| 5 by `system_boot` itself, next to the `main` group and a host that writes and flushes 300 MiB again and again | 207 | 0 | |

So under these loads it is rarer than about 1 in 1000 (95%). That does
not tell a fault of ours from one of QEMU's: the next one has to be read
from what `sysboot.py` prints.
