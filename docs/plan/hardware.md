# Stage 7. Real hardware and speed

[All stages](../PLAN.md#stages) · [Work order](../PLAN.md#work-order)

Done:

- Speed and memory against Windows 98 in every full CI run
  ([BENCH.md](../BENCH.md), #45, #54, #57, #68, #76, #162). On all three
  profiles win98rw reaches the desktop in a third to two thirds of the
  time, uses about a third of the memory, starts and ends a small
  program 4 times faster, sends a message to another process 3 to 4
  times faster and takes less of the idle CPU. Starting a program that
  opens a window and starting FM.EXE are ahead again since #248 (they
  fell behind with the icons, #195, and the erase when a window is
  shown, #203); making, painting and closing a window, which #262 had
  put behind on the Pentium MMX and Pentium III profiles, is ahead on
  all three again (the frame drawn once when a window is shown, the
  clock read in GetMessage only for a thread with timers).
- File calls on the kernel's own disks are 1.7 to 7 times faster than
  through DOS (#124) and all faster than on Windows 98: opening a file
  and listing a folder by about 35 %, small files by more than half,
  reading by a third, writing a large file by 1 to 4 % (#162).
- Games against Windows 98 and FreeDOS on the Pentium MMX profile
  ([BENCH.md](../BENCH.md#games)): Doom II's and Quake II's time demos are
  within 1 to 2 % of Windows 98 (#240), Need for Speed II SE's race
  draws 6 to 8 % less with sound and 1 % less without (#244).
- [Optional modules](../BENCH.md#optional-device-modules) reduce the
  default image (#283). Restoring GDI32 to `-O2` (#284) added 44 KiB on
  the QEMU desktop and cut [TextOutA time](../BENCH.md#gdi-drawing-on-the-86box-laptop-profiles)
  by 25% on the two tested 86Box profiles. [Heap checks and temporary
  file records](../BENCH.md#kernel32-and-temporary-files) together saved
  4 KiB (#287, #288).
- The IDE driver works by interrupt (#170): the cache is written back in
  the background, and on a disk throttled to 1 MB/s a program keeps
  97–99 % of the CPU during the write-back instead of 80 %
  ([BENCH.md](../BENCH.md#the-disk-by-interrupt)).
- A profiler for QEMU (`scripts/qprof.sh`, [BENCH.md](../BENCH.md)).
- Three CPU builds, 486, Pentium MMX and Pentium II/Crusoe (#75,
  [BUILD.md](../BUILD.md)).
- The system disk boots in QEMU on the 486 and Pentium III profiles and
  with a CF card's geometry on a BIOS without LBA (#118).
- Small and lit Direct3D triangles are faster than on Windows 98 (#135).
- The kernel log in `C:\W98RW.LOG` (`kernel/klog.c`,
  [Kernel log](../testing/boot.md#the-kernel-log)): written every 2 seconds, when
  the desktop ends and on a panic, so the first runs on a laptop need no
  serial port or USB serial adapter; the previous start's log stays in
  `C:\W98RW.OLD`.
- Power management through the APM BIOS (#376,
  [cleanroom/apm.md](../cleanroom/apm.md)): the battery's charge, standby
  and suspend, `WM_POWERBROADCAST`. Checked in QEMU, whose BIOS has no
  battery and comes straight back from standby.
- The [setup medium](../SETUP.md) (#666): `setup.iso` for a CD or a USB
  stick installs on a partition that exists, for a disk that cannot be
  written on another computer.

## I. Performance

Keep the [paired measurements](../BENCH.md) in full CI. Investigate a
measured regression on the same profile and display path. Compatibility
with installed drivers and games comes first.

| ID | State | Next result or control |
|---|---|---|
| I01 | On a measured delay | Profile thread switches after separating disk waits, timer cost and application polling. |
| I02 | On a hot call | Use a real trace to identify frequent calls. Map the [named vendor functions](../../common/vendor/) to their numbers and registers. Renaming alone has no runtime benefit. |
| I03 | Monitor in CI | Creating, painting and closing a window was faster than SE on all three profiles in [Full for #449](https://github.com/Ultrarr/win98rw/actions/runs/49803858308). Reopen only on a repeatable slowdown. |
| I04 | Out of scope | Retain the HAL/HEL split. No general DirectDraw rewrite is planned. |
| I05 | On a measured delay | Account for the [Flip timing](../directx/ddraw.md#page-flips) in #436. Time Lock/Unlock, copy, wait and presentation separately on one display path. The calls themselves are timed in [#849](../directx/ddraw-games.md#cost-of-the-calls-games-make), without a card's own time. |
| I06 | Local 486 control | [Three ten-restart series](../BENCH.md#memory-during-fm-restarts) had 15268 KiB minimum sampled and 15388 KiB free after every close. Eight common stack pages reserved. Repeat [MEMCHECK](../testing/win32.md#memory-after-repeated-launches) after each step. |
| I07 | NFS II SE tuning deferred | Repeat the [software race](../BENCH.md#nfs-ii-se-on-the-86box-rage-pro-pci) without a sound card or game audio, with `W98RW_PCSPK=0`. Record the pre-W32RUN mode and primary owner. Keep the 640×480×16 control separate from the ATIR3 8-bit desktop, 16-bit menu and 8-bit race. |
| I08 | After compatibility | Compare the same scenes and blitter operations on available [86Box profiles](../../86box/README.md). List CPU, GPU and sound substitutions. Leave Crusoe unscored pending explicit approval. |
| I09 | Done ([#786](https://github.com/Ultrarr/win98rw/pull/786)) | The [reference on the pinned QEMU 11.1.0](../BENCH.md#i09-on-the-pinned-qemu) has `ce08798` and `main` at `443fa215`, built with one toolchain and measured in turn. The main group passed 3/3 on a plain 486 on both, and Full passed on `443fa215`. The earlier local series stay as they are: [ce08798 on QEMU](../BENCH.md#stage-0-on-the-486) has three desktop runs and latency controls. The [second serial series](../BENCH.md#serial-compatibility-controls) passed all local checks 3/3 with a longer host timeout. Keep earlier audio failures. [48 boots](../BENCH.md#h02b-default-desktop-and-memory) reproduced the timing spread on unchanged images. [The first 128 ATA waits](../BENCH.md#h02b-boot-phases) varied by 1011 ms. In [nine further boots](../BENCH.md#h02b-boot-controls) only request 7 sometimes reached 5 ms. [Halt intervals](../BENCH.md#h02b-request-7) included up to 199.700 ms on that two-sector write. I06, [86Box mode changes](../BENCH.md#i09-on-86box) and [game updates](../BENCH.md#i09-game-control) have local controls. The [integration checks for #545](https://github.com/Ultrarr/win98rw/pull/545) passed on their recorded builds. If a pinned tool changes, [capture both builds again](../testing/win32.md#establishing-a-separate-desktop-reference) and run Full on the same revision. Follow the [486 procedure](../testing/win32.md#responsiveness-on-the-486) after every change. Compare with both the parent and the fixed starting point, including worst pauses, throughput and idle cost. |
| I10 | Done ([#827](https://github.com/Ultrarr/win98rw/pull/827)) | [Program starts and desktop memory](../BENCH.md#saved-reference-of-25-december-2026) are better than before the slowdown of 23 and 24 December. Opening and reading files on the 486 is faster than on 23 December since [#833](https://github.com/Ultrarr/win98rw/pull/833). W32RUN keeps loading KERNEL32 whole ([deferred task 17](../PLAN.md#deferred)). |

For I03 the measured times in milliseconds for win98rw and SE were
[3.47 vs 5.90 on 486](https://github.com/Ultrarr/win98rw/actions/runs/49803858308/job/153442695799),
[0.89 vs 1.03 on Pentium MMX](https://github.com/Ultrarr/win98rw/actions/runs/49803858308/job/153442696462)
and [0.22 vs 0.26 on Pentium III](https://github.com/Ultrarr/win98rw/actions/runs/49803858308/job/153442696575).
Keep these results separate from the earlier benchmark tables.

## J. Laptop preparation

| ID | State | Next result |
|---|---|---|
| J01 | Done ([#666](https://github.com/Ultrarr/win98rw/pull/666)) | The [simple installer](../SETUP.md) from a CD or a USB stick: copies the system to a formatted FAT16 or FAT32 partition, shows and keeps what it replaces, makes the disk start, finds drivers when the medium has the pack. Checked by `make test-setup` in QEMU and on three Award BIOSes in 86Box. |
| J03 | Done ([#842](https://github.com/Ultrarr/win98rw/pull/842)) | [CompactFlash and other ATA cards in a PCMCIA socket](../cleanroom/pccard.md) are disks that come and go while the system runs. Checked on two controllers in [86Box](../testing/pccard.md); the first run on a Libretto is still to come. No interface for Windows 98's own PC Card drivers and no CardBus, by decision. |
| J02 | Not started, needs a decision | The full installer: partitioning, formatting, a choice of components, an update that keeps the registry and the settings. |

Use copies of virtual disks. Exercise early boot failure reporting,
CF geometry, low memory and resume where the emulator supports them.
Extend [86Box tests](../../86box/README.md) beyond the existing CD audio
and race controls. For each [target laptop](../HARDWARE.md) list its
drivers.
Check battery status, the lid, sleep keys, the panel and device recovery
[on the actual machine](../cleanroom/apm.md#7-on-real-hardware) when possible.

Egor installs win98rw on the laptops himself (since 25 December 2026),
starting with the Libretto 20CT; the 70CT and the C1X follow. Measure the
laptop's own Windows first with [W98BENCH](../BENCH.md#on-a-real-laptop),
then win98rw. Files go to the laptop on its disk, on
[a memory card in the PCMCIA socket](../testing/pccard.md#on-a-laptop) (J03,
not yet tried on a laptop) or [by cable](../SERIAL.md). Nothing else writes
to physical media or runs on a laptop unless Egor asks for it.
Start with the main tier and record [manual results](../TESTING.md)
per device. Extend [hardware 3D](directx.md#k-hardware-3d) to the laptops after validation.

### Checks waiting for a laptop

Collected while no laptop is at hand (27 December 2026 to 3 January 2027).
On each machine take the numbers of its own Windows first, keep its
original disk, and send `C:\W98RW.LOG` with every result. None of these
has been done.

| Where | Check |
|---|---|
| all, first | W98BENCH and W98BNCHX on the laptop's own Windows, then on win98rw from a CF card of 256 MB or more. No hibernation from that card: it writes over the end of the disk. |
| all | Boot, desktop, two DOS windows, one Windows game, shutdown; the [PC speaker](../testing/sound.md#pc-speaker), [input latency](../testing/input.md), the disk under load. |
| all | [Battery, standby, lid and the sleep key](../cleanroom/apm.md#7-on-real-hardware). |
| all | A [DOS program started by a console program](../testing/dos.md#dos-programs-of-console-programs) that runs a while, a DOS compiler or unpacker from a Win32 `make` for example: the desktop goes on, the text stays in the console. |
| all | [DOS graphics](../DOSGFX.md): Dangerous Dave 2, Flashback and Doom II, in a window and with Alt+Enter both ways: smooth scrolling on the real card, and how slow the window is on the 486. |
| 20CT | Text and windows through the GD7548. If they are garbled, `SET W98RW_ACCEL=0` and send the log. X-COM against Windows 95. |
| 20CT | [Hatches, patterns and outlined rectangles](../testing/gd5429.md#one-bit-patterns-and-repeated-fills) at 8 and 16 bits: `W32RUN HATCHPRB /T /C`, then a paint program with a hatched fill and a chart. The log must not have `wrong by the chip`; if it has, send it. |
| 20CT, 70CT | A [memory card in the PCMCIA socket](../testing/pccard.md#on-a-laptop): put in, copy, take out. |
| 20CT, 70CT | The [log by cable](../SERIAL.md); COM1 of the 20CT may be set to infrared in its setup. |
| all | An MP3 file (44.1 kHz stereo, 128 kbit/s) and a WAV file through `play` in [MCI](../directx/video.md#mci-the-avivideo-driver) and in a DirectShow player: no gaps, and on the 20CT whether its 486 keeps up at all. |
| all | [Sound while the program sleeps](../testing/sound.md#sound-while-the-program-sleeps): `W32RUN SNDGAP` with a card of each kind (ESS on the C1X, YMF711 on the 70CT, YMF744 on the Z505LE and C1VP, the PC speaker on the 20CT). Expect `SNDGAP: PASS` and no break in the tones. |
| all | A video in its own size, `play` in [MCI](../directx/video.md#mci-the-avivideo-driver) of a Cinepak file for example, with the [picture in video memory](../directx/video.md#a-picture-in-video-memory), on the desktop at 8 and 16 bits: right colours, no flicker or tearing worse than on its own Windows, right again after another window was over it. `W32RUN C:\TESTS\AVITEST /S` ends with `PASS`. |
| Z505LE, C1VP | [Hardware buffers](../testing/sound.md#hardware-buffers-against-windows-98-se) of the YMF744 with its Windows 98 driver: `DSHWPROB` on both systems and compare the two logs, `DSTEST /H`, then StarCraft and Unreal Gold: sound at once, no clicks, both sides right. On any PC with a PCI card (SBPCI128, Vortex 2) the same. |
| 70CT | Sound of the YMF711, display on the F65550, with our drivers and with those of its own Windows 98. |
| C1X | ES1879 sound, NM2200 display, the battery program of its own Windows 98. |
| Z505LE | [Transformation with SSE](../directx/d3d.md#transformation-and-lighting) on a Pentium III; Direct3D and OpenGL through the Rage Mobility driver; YMF744. |
| C1VP, C1MW, Flybook | The P2 build on a Crusoe, then Direct3D and OpenGL on Rage Mobility and Radeon M6. |
| any with a disk and a CD-ROM drive on one cable, a desktop PC too | [Both at once](../testing/win32.md#a-disk-and-a-cd-rom-drive-on-one-channel): the log has `ata: CD-ROM 0` and `ata0` on the same channel, copy a large folder from the CD and compare it, `CDSHARE` with a disc that has its `DATA.BIN`, an audio CD while files are copied, take the disc out during a copy. |
| any with a diskette drive | [Diskettes](../cleanroom/disk.md#11-diskettes): the log has `fdc: diskette drive A:`. Copy files with long names to a disk and back and compare them, read the disk on Windows, change it, take it out while the light is on and put it back, write-protect it, an old disk with bad sectors, `FORMAT A:`. How long 1 MB takes against Windows 98. |
| 20CT, 70CT, C1X | [Several textures and stencil](../directx/d3d.md#several-textures-and-stencil) in software: `D3DTEST` passes, and `SWMUL.EXE` (win98helpers) on the laptop's own Windows and on win98rw. 86Box does not charge for `EMMS`, a real Pentium MMX does. |
| C1MW, Flybook, a GeForce4 Go laptop | [Cube maps](../directx/d3d8.md#cube-and-volume-textures) with the laptop's own driver on its own Windows: `D3D8TEST` without win98rw writes `D3D8TEST.LOG`; ours offers none through a driver yet, so a game with reflections (2000 to 2002) has to run without them. |
| any with the port | A joystick: `JOYPROBE` at the centre and at each end (a worn stick may read unevenly), a USB stick, an audio CD in a real drive. |
