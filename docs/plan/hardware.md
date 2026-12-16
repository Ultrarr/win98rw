# Stage 7. Real hardware and speed

[All stages](../PLAN.md#stages) · [Work order](../PLAN.md#work-order)

Done:

- Speed and memory against Windows 98 in every full CI run
  ([BENCH.md](../BENCH.md), #45, #54, #57, #68, #76, #162). On all three
  profiles win98rw reaches the desktop in a third to two thirds of the
  time, uses about a quarter of the memory, starts and ends a small
  program 5 times faster, sends a message to another process 3.5 to 4
  times faster and takes half of the idle CPU. Starting a program that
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

Left:

- [ ] Running on the laptops ([HARDWARE.md](../HARDWARE.md)), the main tier
  first; the manual checks are collected in [TESTING.md](../TESTING.md)
- [ ] Need for Speed II SE's race with sound: WINMM's mixing and the PC
  speaker's timer ([BENCH.md](../BENCH.md#games))
- [ ] Extend [86Box tests](../../86box/README.md) beyond the existing
  Parkan and Half-Life CD audio checks and the NFS II SE profiles.
- [ ] Power management on a laptop: the battery next to the clock, the
  lid, the sleep key and the devices after waking
  ([cleanroom/apm.md](../cleanroom/apm.md#7-on-real-hardware))
- [ ] PC Card (PCMCIA, CardBus) sockets: no driver, so no CF card in an
  adapter, CD-ROM drive or floppy drive on a card
- [ ] Real drawing speed (the blitters) on 86Box and the laptops
