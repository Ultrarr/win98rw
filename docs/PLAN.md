# Plan and status

What is done, what is left and what was decided. PR numbers are given so
that the discussions can be found on GitHub. This file keeps the state
only; how things work is described elsewhere:

- the code, module by module: [STRUCTURE.md](STRUCTURE.md);
- the DirectX stages DX-0…DX-10: [directx/plan.md](directx/plan.md);
- the games and programs that were run: [GAMES.md](GAMES.md);
- speed and memory against Windows 98: [BENCH.md](BENCH.md).

## Goal and approach

Windows 98 stands on two layers: the VMM32 kernel with its VxD drivers,
and real-mode DOS underneath. win98rw replaces VMM32 and keeps DOS
(FreeDOS), so that real Windows 98 drivers and DOS games serve as
compatibility tests from the start. On top of the kernel come our own
Win32 layer, our own shell and system programs, DirectX and support for
existing Windows 98 drivers on the test laptops
([HARDWARE.md](HARDWARE.md)). The point
of the project is to do the same work with less memory and CPU than the
original, which is measured in every full CI run.

The system is minimal. Our own programs: a shell with a taskbar, a file
manager, a control panel, a registry editor, a DOS window. The media
player and the image viewer are third-party (Winamp, IrfanView). There is
no Internet Explorer, help, networking (modems included), printing or
wizards.

## Work order

The numbered stages below group work by subsystem. For the next changes
use this order (2026-12-14). For a specific device, reuse an existing
Windows 98 driver. We can write [system drivers](#decisions) shared
across devices, including a FAT file system driver that uses IOS.

Prioritize compatibility with installed drivers and games. Use short
startup, drawing and mode change checks from [GAMES.md](GAMES.md)
where possible. Defer further NFS II SE tuning and refactoring until
these paths work.

1. **Kernel and memory.** The registry now uses less memory (#282).
   Five existing display drivers and six sound and MIDI drivers now
   ship as [optional modules](BUILD.md#optional-device-modules) (#283).
   Restoring GDI32 to `-O2` (#284) cost [44 KiB on the QEMU desktop](BENCH.md#optional-device-modules)
   and cut [TextOutA time by 25%](BENCH.md#gdi-drawing-on-the-86box-laptop-profiles)
   on both 86Box profiles tested. Heap validation (#287) and allocating
   temporary file records on demand (#288) together [saved 4 KiB](BENCH.md#kernel32-and-temporary-files).
   The [shared heap fault](#known-problems) needs the full test order
   to reproduce. Legacy file reads and file copies now let other
   threads run during disk reads. Measure remaining waits, especially
   writes and the module loader, before changing their locking.
2. **Windows 98 display drivers.** Bring up S3 and ATI through the
   existing driver interfaces. Check mode changes and surface creation
   through the driver's DirectDraw HAL.
3. **2D and games.** Check drawing, primary ownership and performance on
   matched emulator profiles. Compare with Windows 98 and record any
   software fallback.
4. **Sound.** Profile WINMM, DirectSound and PC speaker costs separately.
   Test existing sound VxDs and WDM packages.
5. **Driver packs and storage.** Test BASE, EXTRA and Windows 98 drivers
   from installation through use. Extend [IOS](cleanroom/ios.md) and
   [IFSMgr](cleanroom/ifsmgr.md) so file system drivers can serve more
   volumes through the same block I/O interface.
6. **Application compatibility.** Close Win32 and Win16 gaps exposed by
   games, installers and Wine tests. Finish the shell tools.
7. **Laptop preparation.** Provide the power management, PCMCIA and
   CardBus services that existing drivers need. Prepare boot media and
   diagnostics.
8. **Laptop validation.** Stay on emulators until hardware testing is
   explicitly started. Recheck each target device on its own machine.
9. **Hardware 3D comes last.** Use the installed driver's Direct3D
   interface. Keep software rendering available throughout.

## Stages

Open a stage number for completed work and remaining tasks.

| # | Stage | Status |
|---|---|---|
| <a id="stage-1-test-bench"></a>[1](plan/bench.md) | Test bench: container build, CI, tests in QEMU, 86Box profiles, the Windows 98 reference | done |
| <a id="stage-2-kernel-instead-of-vmm32"></a>[2](plan/kernel.md) | Kernel instead of VMM32: V86, XMS, EMS, DPMI, VCPI, DOS machines, its own disks, CD-ROM drives, USB and the swap file | done |
| <a id="stage-3-vxd-drivers"></a>[3](plan/vxd.md) | VxD drivers: LE loader, VMM services, the built-in VxDs (IOS, IFSMgr and VCACHE among them), registry and SYSTEM.INI | `SB16.VXD`, display mini-VDDs and Windows 98's disk drivers run, Win32 programs reach VxDs, file system drivers mount volumes; left: Windows 98's CDFS and VFAT, real-mode initialisation |
| <a id="stage-4-win32"></a>[4](plan/win32.md) | Win32: the system DLLs, processes, threads, exceptions; the Win16 that drivers and installers need | Winamp, IrfanView, 3DMark99 Max, 3DMark2000, PCMark2002 and the Windows games of [GAMES.md](GAMES.md) run, most of them installed by their own InstallShield setup; the Visual C++ runtimes install, 16-bit installers and property pages of drivers run; left: see [stage 4](plan/win32.md) |
| <a id="stage-5-shell-and-programs"></a>[5](plan/shell.md) | Shell and programs: SHELL, FM, CONTROL (with the Device Manager), REGEDIT, the DOS window | first versions done; DOS games run in the DOS window or full screen ([GAMES.md](GAMES.md)) |
| <a id="stage-6-directx-and-drivers"></a>[6](plan/directx.md) | DirectX 1–9 and display and sound drivers | software rendering, existing 2D acceleration and sound playback work. Open work includes native display drivers beyond Cirrus, laptop WDM sound and finally hardware 3D through vendor drivers |
| <a id="stage-7-real-hardware-and-speed"></a>[7](plan/hardware.md) | Real hardware and speed | in QEMU ahead of Windows 98 on boot time, memory, program start, messages and file calls; creating, painting and closing a window is behind it on the Pentium MMX and Pentium III profiles; games within a few percent of it; a system disk for CF/SD cards; the kernel log in a file on it; power management through the APM BIOS; a serial test link to another computer; left: the window row and the laptops themselves |

## Reliability

What must not happen whatever a program does: a kernel PANIC, a lost
registry, one program stopping the others. Done (#69–#74):

- Running out of memory fails one request (a DPMI or XMS error, a VM that
  does not start, a VxD allocation that returns 0) and takes nothing that
  was promised to committed pages.
- Memory is charged when it is committed: stack and heap reserves and
  `MEM_RESERVE` regions are address space only.
- Bad pointers and stacks of a DPMI client fault the client, not the
  kernel. A Win32 program gets an access violation it can handle; a
  thread whose stack cannot take the exception ends only its process.
- A failed DLL load leaves nothing behind; the last `FreeLibrary`
  unloads.
- The registry reaches the disk two seconds after the last change (ten
  after the first while a program keeps writing), when a program that
  uses it ends and on `RegFlushKey`. Names over 255 characters and values
  over 65535 bytes are refused: the hive format has 16-bit lengths.
- Open files: KERNEL32 asks DOS for a table of 100 handles; how many can
  really be open is `FILES=` in `FDCONFIG.SYS` (our images say 40).
- Each Win32 process has its own current directory.
- A memory hole below 16 MiB (a BIOS setting for ISA cards) is left
  alone.
- Sizes are checked without wrap-around, a process's loads and unloads
  are one at a time (a loader lock), client stacks and real-mode call
  structures are checked before the host touches them.

- Tables grow on demand instead of being fixed: KERNEL32's, USER32's
  and GDI32's (#168, stage 4) and the DPMI host's (#172,
  `kernel/dpmi.c`, `host_grow`, kernel heap, per host): memory blocks
  (up to 16384, for all processes together, so also the `VirtualAlloc`
  regions), address spaces (254) and threads (1024). W32TEST and
  GUITEST hold 2000 events, 40 processes, 100 threads, 1000
  reservations, 3000 GDI objects and 1600 windows at once.
- Programs can commit more memory than the machine has: the swap file
  backs the promise ([SWAP.md](SWAP.md)).
- A disk read does not stop every thread (#257, #289): a file call, a
  page of the swap file or of a program's file, a DOS VM's redirector
  call or a CD read that misses the cache gives its caller up while the
  drive reads in the background, and is made again then
  ([cleanroom/disk.md](cleanroom/disk.md#10-waiting-for-the-disk-without-stopping-the-others)).

Left:

- [ ] The LDT stays at 1024 selectors per DPMI client (one per thread's
  TEB)
- [ ] Reads the system DLLs make for themselves, the module loader's and
  writes past the cache still wait inside the kernel; a long call inside
  a system DLL stops the others too (the watchdog only ends one that
  never comes back, #188)

## Known problems

- The first megabyte is the DOS VM's. A Win32 program's data selector
  (DS, ES, SS, made by W32RUN) is expand-down and refuses offsets 0-3FFh,
  as Windows 98's stops programs below 4 MiB: a write through a null
  pointer is the program's access violation, not a new interrupt table
  for VM 1 (W32TEST 108). Only the interrupt table is guarded, as our
  system DLLs read the BIOS data area at 400h. QEMU does not check
  segment limits, so there such a write still lands in VM 1 (which then
  fails, at its next interrupt); real CPUs and 86Box check them.
- In VM 1 `SB16.VXD` takes the program for Windows (the system VM) and
  keeps the IRQ to itself: DOS games with the sound VxD must be run in a
  DOS window.
- The shared heap's block list looped during Wine's Direct3D 9 state
  block test while #239 was in work. #252 fixed several COM lifetime
  bugs. Five consecutive runs of that test in isolation with the
  [heap checker](testing/win32.md#heap-damage) showed no heap damage
  (14,463 checks and 89 known failures per run). The original sequence
  of tests remains relevant. W32TEST now checks heap ownership and
  block reuse independently.
- QEMU's own limits, met in several DOS games (not ours, the same in
  plain FreeDOS there): its Sound Blaster 16's digital output is not
  found by some sound drivers, and a CD image has one data track, so
  games that check their audio tracks or play music from them need
  86Box with a cue sheet or a real drive ([GAMES.md](GAMES.md)).
- DOS windows, left as they are for now:
  - planar VGA graphics drawn from protected mode, mode 0Fh and VESA
    modes are not shown in a window: the program waits for the full
    screen or goes there by itself;
  - a DOS program started by a console Win32 program runs in VM 1 and
    the desktop waits until it ends.

## Decisions

- **Clean-room.** Code is written from specifications, public
  documentation and observed behaviour, never from disassembled or
  decompiled code; the same rule applies to vendor drivers
  ([CLEANROOM.md](CLEANROOM.md)).
- **Toolchain and QEMU:** always the latest releases.
- **CPU builds:** one each for the 486, the Pentium MMX and the Pentium
  II/Crusoe. P6 instruction emulation is only turned off by a switch,
  never automatically.
- **Disks:** the kernel serves IDE disks and FAT itself; an
  IOS-compatible layer on top of it loads Windows 98's own disk drivers,
  while a CF card or disk in the IDE slot stays on the kernel's driver.
- **Running on hardware:** the system disk image on a CF or SD card in an
  IDE adapter, booting straight into the desktop with no install step. A
  1.44 MB floppy is not the main medium.
- **Hardware-specific drivers.** Use Windows 98, OEM or vendor packages
  for individual chips, cards and controllers. Do not write new drivers
  for particular devices. Fix installation, resource reporting and
  driver interfaces in win98rw. Keep existing modules for fallback and
  comparison. Keep vendor files on private test disks.
- **System drivers.** We can implement common services and drivers for
  whole classes of devices or file systems. For example, a FAT driver
  can mount a volume through IFSMgr and issue block requests through
  IOS without knowing which controller serves it. The kernel keeps its
  existing FAT path for volumes it already serves.
- **Wine** is a source of API semantics and compatibility tests, not a
  back end; its code is used only where
  [../THIRD_PARTY.md](../THIRD_PARTY.md) lists it.
- **Third-party benchmarks** (3DMark, PCMark) are measured on the Pentium
  MMX profile only.
- **The Windows 9x path first:** programs run the way they do on
  Windows 98 (WinDirect, `QT_Thunk`, Win16 USER and GDI for GTA), not
  through NT-style substitutes; the NT kernel layer (WDM) is there only
  for drivers.
- **Win16:** 16-bit Windows 1–3 applications are not a goal. What
  Windows 98 drivers and their installers need in 16-bit code (MMSYSTEM
  MIDI, COMMCTRL, SETUPX, vendor setup programs) is built in.
- **Settings:** all of win98rw's own switches are on the win98rw
  Settings page of the Control Panel ([SETTINGS.md](SETTINGS.md)).
  Unloading the desktop for a DOS game is off by default; TrueType for
  the system's text is on.
- **Documentation** is in English, except the comparison with Windows 98 in Russian ([README.md](README.md)).
- **Modems and networking** (VCOMM, NDIS) are not planned.
- **Memory protection** is not planned: `VirtualProtect` changes nothing
  (all pages of a program are writable, no `PAGE_GUARD`), and of the
  first megabyte only the interrupt table is closed to Win32 programs
  (#264, see Known problems). The system is for offline game machines.
- **VCPI** only for a DOS program that has the machine (no desktop, no
  other VM), as Windows 98's MS-DOS mode; never in DOS windows, where
  Windows 98 has none either ([VCPI.md](VCPI.md)). A program that asks
  for it in a window is told there is none, and only one that then gives
  up is offered MS-DOS mode (the desktop ends and comes back).
- **Missing Win32 and Win16 functions** are implemented for real, not as
  stubs. A call fails with "not implemented" only where Windows 98's own
  does, or as a logged safety net for what is not done yet.
- **A DOS program's DPMI memory:** half the RAM by default, no more than
  what is free less 4 MiB, 64 MiB at most ([SETTINGS.md](SETTINGS.md)).
- **Test images** are hard disk images with no size limit: what matters
  is what they can check ([STRUCTURE.md](STRUCTURE.md#test-disks)).
- **Game speed** is measured by hand on the Pentium MMX profile, not in
  CI ([BENCH.md](BENCH.md#games)).
