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

| # | Stage | Status |
|---|---|---|
| 1 | Test bench: container build, CI, tests in QEMU, 86Box profiles, the Windows 98 reference | done |
| 2 | Kernel instead of VMM32: V86, XMS, EMS, DPMI, VCPI, DOS machines, its own disks, CD-ROM drives, USB and the swap file | done |
| 3 | VxD drivers: LE loader, VMM services, the built-in VxDs (IOS, IFSMgr and VCACHE among them), registry and SYSTEM.INI | `SB16.VXD`, display mini-VDDs and Windows 98's disk drivers run, Win32 programs reach VxDs, file system drivers mount volumes; left: Windows 98's CDFS and VFAT, real-mode initialisation |
| 4 | Win32: the system DLLs, processes, threads, exceptions; the Win16 that drivers and installers need | Winamp, IrfanView, 3DMark99 Max, 3DMark2000, PCMark2002 and the Windows games of [GAMES.md](GAMES.md) run, most of them installed by their own InstallShield setup; the Visual C++ runtimes install, 16-bit installers and property pages of drivers run; left: see below |
| 5 | Shell and programs: SHELL, FM, CONTROL (with the Device Manager), REGEDIT, the DOS window | first versions done; DOS games run in the DOS window or full screen ([GAMES.md](GAMES.md)) |
| 6 | DirectX 1–9 and display and sound drivers | software rendering, existing 2D acceleration and sound playback work. Open work includes native display drivers beyond Cirrus, laptop WDM sound and finally hardware 3D through vendor drivers |
| 7 | Real hardware and speed | in QEMU ahead of Windows 98 on boot time, memory, program start, messages and file calls; creating, painting and closing a window is behind it on the Pentium MMX and Pentium III profiles; games within a few percent of it; a system disk for CF/SD cards; the kernel log in a file on it; power management through the APM BIOS; a serial test link to another computer; left: the window row and the laptops themselves |

## Stage 1. Test bench

Done:

- The toolchain and QEMU are built from source in a container, always
  from the latest releases (versions in `scripts/toolchain.env` and
  `scripts/qemu.env`; #1, #16). FreeDOS is a pinned commit of
  freedos-libretto with the release build of FreeCOM.
- CI in two levels (#260, [STRUCTURE.md](STRUCTURE.md#ci)): a quick
  check of the Pentium MMX build on every PR, and a full run (by hand,
  on a release tag and after every 10 merges) that builds and tests the
  three CPU builds in QEMU and measures each against Windows 98 (#45,
  #75, #123; [BUILD.md](BUILD.md), [BENCH.md](BENCH.md)).
- Wine's conformance tests in the full run
  ([directx/winetest.md](directx/winetest.md)): the DirectX ones, and
  those of `kernel32`, `user32`, `gdi32` and `comctl32` with what
  Windows 98 itself gives as the reference (#258). A test that does
  worse than its record fails the run.
- 86Box profiles for the main laptops (#2,
  [../86box/README.md](../86box/README.md)).
- `system.img`, a bootable disk image for CF/SD cards (#118,
  [TESTING.md](TESTING.md#the-system-disk)); `system.vdi` for VirtualBox
  from the newest CI disk (workflow `VDI`, #349). For VirtualBox's BIOS
  the loader turns A20 on again after its last BIOS call (#353).
- A serial test link for real hardware (#326–#331,
  [SERIAL.md](SERIAL.md), [W98LINK.md](W98LINK.md)): the kernel drives a
  16550 port, and over a null-modem cable the agent `W98AGENT.EXE` runs
  programs, moves files, takes screenshots and types for `w98link` on
  another computer; the machine restarts after a panic or a hang, and
  `W98SYNC` updates the disk before the kernel starts.

## Stage 2. Kernel instead of VMM32

Done:

- `W98RW.COM` starts `W98RW.SYS` at 1 MiB, as WIN.COM starts VMM32 (#3).
  The kernel runs in the upper half with paging and continues DOS in VM 1
  in V86 mode.
- Virtual PIC, XMS 3.0 (#4), a DPMI 0.9 host that runs DOS/4GW programs
  (#5) and gives each Win32 process an address space (#35).
- Up to eight DOS machines with a scheduler, shared DOS, their own timers
  (VTD) and DMA (VDMAD); `NEWVM`, Ctrl+Alt+F1…F8 (#6).
- DOS windows for the GUI: a VM's text screen, keys and full screen
  switch for a Win32 program (INT 2Fh AH=D9h, #30).
- Pentium Pro instructions (CMOV, FCMOV, FCOMI) emulated on the 486 and
  Pentium for programs built for i686; `SET W98RW_P6EMU=0` turns it off
  (#14, #15).
- The kernel's own disks (#124, [cleanroom/disk.md](cleanroom/disk.md)):
  an IDE/ATA driver, one disk cache with lazy writes, FAT12/16/32 with
  long names. DOS programs in every VM reach the files through DOS's
  redirector interface, Win32 programs straight through the kernel.
  Transfers use READ/WRITE MULTIPLE and bus master DMA (#137). Requests
  are moved on by the disk's interrupt (IRQ 14/15): the kernel waits with
  interrupts on, and the cache goes to the disk in the background (#170).
  `SET W98RW_DISK=BIOS` switches it off.
- IOS built into the kernel (#130, [cleanroom/ios.md](cleanroom/ios.md)):
  Windows 98's layered disk drivers in `SYSTEM\IOSUBSYS` load and
  register over the kernel's disks, which stay on the kernel's own
  driver and cache; with `ESDI_506.PDR` present a CD-ROM drive goes to
  it with the CD-ROM drivers above it, without it to the kernel's own
  CD-ROM driver (below).
- IFSMgr and VCACHE built into the kernel (#163,
  [cleanroom/ifsmgr.md](cleanroom/ifsmgr.md)): file system drivers
  register and mount the volumes IOS finds (other partitions of the
  kernel's disks, CD-ROM drives); their files are reached from Win32, DOS
  and `IFSMgr_Ring0_FileIO`, and file system API hooks see the calls.
- CD-ROM drives (#164, [cleanroom/isofs.md](cleanroom/isofs.md)): the
  kernel's own ATAPI driver on a channel with no disk, a CD-ROM DCB with
  its own letter in IOS, ISO 9660 with Joliet long names as the kernel's
  own read-only FSD, and MSCDEX's INT 2Fh calls for DOS programs.
- Long file names for DOS programs (#166, [cleanroom/lfn.md](cleanroom/lfn.md)):
  INT 21h AX=71xxh as in Windows 98 on the kernel's FAT drives and the
  drives of file system drivers (Joliet names on CD-ROM discs), from V86
  code and from DPMI programs (INT 31h AX=0300h, as DJGPP calls DOS).
- DOS programs that need DPMI start from the desktop: the desktop goes out
  of memory as an LZ4 image (in memory with 20 MiB or more free, else in a
  file) and comes back when the program ends (#128, [DOSRUN.md](DOSRUN.md)).
  Since every DOS VM has its own DPMI host this is an option, off by
  default.
- A DPMI host for every DOS VM (#171, [DOSRUN.md](DOSRUN.md#dpmi-in-dos-windows)):
  DOS/4GW and other DPMI programs run in a DOS window or a full-screen DOS
  session next to the desktop; the client runs at IOPL 0 with its ports
  and interrupt flag virtualised, IRQs reach its protected-mode handlers
  from real mode too, real-mode callbacks (0303h). A GUI program's DOS
  child opens in a DOS window. The host's tables of memory blocks,
  address spaces and threads grow on demand (#172).
- The kernel's own USB 1.1 stack (#156, [USB.md](USB.md)): UHCI and OHCI
  controllers, hubs, HID mice and keyboards, flash drives as disks with
  hot plugging, serial adapters that carry the kernel log.
- A swap file (#175, #177, [SWAP.md](SWAP.md)): when memory runs short,
  pages of Win32 programs go to `C:\pagefile.swap`
  (32 MiB by default) and come back on a fault, so programs can commit
  more memory than the machine has.
- Expanded memory and upper memory blocks for every DOS VM (#187,
  [EMS.md](EMS.md)): LIM EMS 4.0 on INT 67h with the `EMMXXXX0` device,
  a 64 KiB page frame and UMBs linked into DOS's chain, taken from upper
  memory pages where nothing answers (or the ranges `W98RW_UMB` names);
  each VM has its own handles, mapping and copy of upper memory.
- Pages of files (#189, [SWAP.md](SWAP.md#pages-of-files), `kernel/fmap.c`):
  programs' code and data and views of file mappings are read from their
  files when first touched, and unwritten pages are dropped instead of
  written to the swap file; a running program's file is not opened for
  writing (`FILEPAGES` on the settings page turns it off).
- The sound card for one user at a time (#190, [SOUNDARB.md](SOUNDARB.md)):
  a DOS VM that touches the Sound Blaster first has it until its program
  ends, WINMM while it plays or records; the others do not see the card
  or are told it is busy.
- The swap file grows when programs commit more than it holds, up to half
  of the drive's room and 1024 MiB (`SWAPGROW`, on by default,
  [SWAP.md](SWAP.md#growing)); the shell says when a program cannot start
  for lack of memory (#192). A page table emptied by a release is freed
  (a 1 GiB reservation kept 1 MiB of them until its process ended).
- DOS VMs as Windows 98's DOS boxes
  ([DOSRUN.md](DOSRUN.md#dpmi-in-dos-windows)): a DPMI program may start
  another one (a nested host) and each VM has its own current
  directories (#207), a freed memory block comes back at its address
  (#209), exception handlers get DPMI 0.9's frame and a chained IRQ
  keeps the interrupted code's flags (#216), a DOS VM's program may take
  half the RAM, 64 MiB at most (#217), 16-bit clients get Windows'
  "MS-DOS" extensions and translated DOS calls (#227), INT 2Fh answers
  as Windows 4.10 with critical sections and window titles, DPMI has
  000Dh and the watchpoints 0B00h–0B03h (#237). A fault or a privileged
  instruction in V86 mode ends that VM or program, not the machine
  (#221, #229).
- More conventional memory (#200, #206): a new DOS VM gives W32RUN's
  memory back, and the system disk starts the kernel from `FDCONFIG.SYS`
  so that FreeCOM swaps itself out; a DOS window has about 570 KiB free.
- VCPI 1.0 for a DOS program that has the machine (#208,
  [VCPI.md](VCPI.md)), and MS-DOS mode (#210, #231,
  [VCPI.md](VCPI.md#ms-dos-mode)): a program that gives up in a DOS
  window for want of VCPI is offered a run without the desktop, which is
  remembered for it; `DOSMOUSE.COM` is the mouse there (#212).
- XMS as DOS games expect it (#222): the XMS 2.0 query reports at most
  32767 KiB (`VMXMS`), and blocks start low in the top free run.
- CDs for DOS programs ([cleanroom/isofs.md](cleanroom/isofs.md)):
  MSCDEX's device requests and the driver's own entry points, the table
  of contents, and CD audio played by the drive (#197, #202, #226, #236).
- Windows programs from DOS windows (#228,
  [cleanroom/winexec.md](cleanroom/winexec.md)): a DOS program's EXEC of
  a PE or NE file starts it on the desktop, and `START [/W]` starts a
  program or document by name.
  Without the desktop (the DOS prompt, MS-DOS mode) the same EXEC runs
  it through `W32RUN` and waits, so its name is enough there too.
- The DOS program that gets the machine with the desktop unloaded has
  real-mode callbacks and its interrupt handlers called from real mode,
  as a DOS VM's program has (#235).
- The Windows clipboard for DOS programs (INT 2Fh AX=1700h–1709h, #254,
  [cleanroom/dosclip.md](cleanroom/dosclip.md)): one clipboard for all
  DOS VMs, whose text the DOS window passes to and from the desktop's.

Left:

- [ ] The protected-mode interrupt handlers of an outer DPMI client
  while a nested one runs

## Stage 3. VxD drivers

Done:

- LE loader, INT 20h dynamic links patched in place, the VMM service
  table with Windows 98 numbering: 224 of its 446 numbers are
  implemented, an unknown service is logged by name and returns CF
  (`kernel/vmm.c`, names in `kernel/vmmsvc.h`), VM control blocks and life cycle messages, V86 and PM
  APIs; `tools/mkvxd.py` builds our own VxDs from ELF (#7, #8, #10, #39).
- Built into the kernel instead of the Windows 98 ones: VPICD and VDMAD
  (#9), CONFIGMG and MMDEVLDR (#11), VXDLDR and V86MMGR (#33), VDD with
  the mini-VDD table (#39), CONFIGMG's display devnode (#64). Written
  from the specifications in [cleanroom/](cleanroom/).
- Configuration as in Windows 98: `SYSTEM.INI` (`[386Enh] device=`) and
  the registry; CONFIGMG finds a device's driver through
  `HKLM\Enum\<id>\Driver` and loads it (#17).
- The Windows 98 `SB16.VXD` gets the card as a Plug and Play device, and
  DOS programs in a DOS window play through it.
- `DeviceIoControl` from Win32 programs to VxDs (#134,
  [cleanroom/dioc.md](cleanroom/dioc.md)).
- What the display and sound VxDs of hardware makers link to: page
  services, events and time-outs (#147), the SHELL, VWIN32, VTD, VKD, VMD
  and DirectDraw devices (#149, #154, #157), NTKERN's services for plain
  VxDs (#150), nested execution into a protected-mode driver (#158)
  ([cleanroom/vxd-services.md](cleanroom/vxd-services.md)).
- `scripts/vxd-survey.sh DIR` runs each VxD of a local Windows 98 on its
  own ([VXD-SURVEY.md](VXD-SURVEY.md)). Last run (2026-12-08, after
  #184): of 49 VxDs in `SYSTEM` and `SYSTEM\VMM32`, 23 run alone and 26
  with VCOMM loaded first; 7 are built into the kernel; the rest are
  networking and modems, two devices of the `VMM32.VXD` bundle (VFAT,
  VFD), `PCI`, two joystick minidrivers, and two that need more than the
  loader's 1 KiB global V86 data pool (`NDIS2SUP`, `VRTWD.386`).
  `--iosubsys` puts each in `SYSTEM\IOSUBSYS` for the kernel's IOS: 15
  of the 19 drivers there register; `CDFS` fails its init, and our IOS
  does not load `SCSIPORT.PDR`, `HSFLOP.PDR` or `RMM.PDR`.
- IFSMgr, VCACHE and VCDFSD are built in (#163, #164); what they do is
  under stage 2.

Left:

- [ ] Windows 98's CDFS and UDF (CDFS fails its init after VCDFSD's
  service 1, which nothing public describes); Windows 98's CD-ROM
  drivers under IOS (ESDI_506, CDVSD, VOLTRACK): their requests (IOS
  queueing, synchronous internal requests); UDF discs; VFAT for FAT
  volumes the kernel does not serve (floppies)
- [ ] MSSBLST.VXD answers CR_FAILURE to CONFIG_START on an SB16; the
  SB16 child drivers (msopl, msmpu401)
- [ ] Real-mode initialisation, a bigger global V86 data pool
- [ ] Selectors as in 9x (flat code 28h, data 30h), if some VxD relies on
  them

## Stage 4. Win32

All system DLLs are our own, built with MinGW, and import only each
other; no Windows 98 DLL is used. What each DLL holds:
[STRUCTURE.md](STRUCTURE.md#w32).

Done:

- `W32RUN.COM` and the PE loader; KERNEL32 (files, memory, modules,
  console, resources, INI files, long file names) and MSVCRT with Visual
  C++ structured and C++ exceptions and RTTI (#13, #14, #21, #29, #30,
  #125).
- GDI32 and USER32: a desktop in 8, 16, 24 and 32 bpp, windows with
  Windows 98 frames, the standard controls, dialogs, menus, MDI, hooks,
  bitmap fonts (#20, #24, #27, #29, #31, #52, #81, #125).
- The registry: ADVAPI32 on the kernel's registry, shared with the VxDs,
  in the Windows 98 `SYSTEM.DAT`/`USER.DAT` format (#23).
- Processes with their own address spaces (#35), threads preempted on
  the timer (#49), structured exceptions and the "illegal operation" box
  (#50, #59).
- WINMM: wave output and input, mixer, MIDI on FM and MPU-401, MCI
  (sequencer, waveaudio, installable drivers), joysticks, on Sound
  Blaster, ESS, WSS, AC'97, DS-XG and the PC speaker (#43, #53, #55, #60,
  #98, #101, #103, #114), or on a card's own WDM or 16-bit Windows 98
  driver (stage 6).
- What programs of the period import on top: COMCTL32, COMDLG32, SHELL32,
  OLE32, OLEAUT32, VERSION, CFGMGR32, SETUPAPI, WSOCK32 (no network),
  WINSPOOL (no printers) (#65, #77, #125), and the WebBrowser control
  as a stub with an empty page (SHDOCVW, #136, for Winamp's Minibrowser).
  `APPTEST` and `COMTEST` check them in CI without third-party files.
- Flat thunks from Win32 programs to their 16-bit DLLs (`QT_Thunk`,
  thunk compiler pairs), with the Win16 KERNEL, USER, GDI and SETUPX
  subsets such DLLs call built into `W16HOST.DLL` (#133, #141), then
  dialogs and 16/32 message translation, MMSYSTEM MIDI and timers,
  VER, LZEXPAND, SHELL, COMMDLG, OLE2NLS, KEYBOARD, logging stubs for
  every other known Win16 entry and a Win16 lock (#176; W16DLG test DLL
  in C; [cleanroom/win16-thunks.md](cleanroom/win16-thunks.md),
  [cleanroom/setupx.md](cleanroom/setupx.md)).
- Win16 [static imports](cleanroom/win16-display.md#static-imports-from-the-system-directory)
  can resolve a DLL in the Windows system directory when the
  importing module has no local DLL or DRV.
- Win16 tasks: a 16-bit Windows program started with `CreateProcess`
  runs in a process of its own (`W16RUN.EXE`) with its windows and
  message loop on W16HOST (#179). This is for the setup programs and
  tools that come with drivers; Windows 1–3 applications as such are not
  a goal.
- The 16-bit device installer: SETUPX's `Di*` functions and
  `InstallHinfSection`, so 16-bit INF installers install a driver
  through DRVINST (#180); device property pages, both 16-bit
  (`EnumPropPages`, COMMCTRL pages) and 32-bit (`EnumPropPages32`), in a
  Control Panel properties sheet (#181, #182).
- What installers need: NTDLL, RPCRT4 and IMM32, structured storage in
  OLE32, type libraries in OLEAUT32, `REGSVR32.EXE`, the shell's `Run`
  and `RunOnce`, long file names on the kernel's drives (#139, #142;
  [REGSVR32.md](REGSVR32.md)). Windows Installer 2.0 and the Visual C++
  6.0 and 2005 runtime installers install; they are fetched only with
  `make system VCREDIST=1` (#138, [VCREDIST.md](VCREDIST.md)).
- Programs that run: Winamp 2.9x (MP3, skins, preferences), IrfanView
  4.44 (BMP, JPEG), Grand Theft Auto's Windows version through SciTech
  WinDirect (#132, #133), 3DMark99 Max and 3DMark2000 on the software
  rasterizer, PCMark2002 with its HDD test (#134, #137), and the games
  listed in [GAMES.md](GAMES.md) with what each one needed (#194–#241).
- Cyrillic: code pages, locales, fonts, the Russian keyboard layout and
  user interface (#42, #44, #48, [NLS.md](NLS.md)).
- TrueType fonts: `.TTF`/`.TTC` from the Fonts key, FreeType's hinted
  monochrome glyphs in `W98TTF.DLL` (loaded at the first TrueType
  glyph), the Liberation fonts for Arial, Times New Roman and Courier
  New, outlines, and the system's text in TrueType unless
  `W98RW_TRUETYPE=0` (#169, #174, [NLS.md](NLS.md#truetype)).
- The Win32 tables grow on demand instead of being fixed (#168,
  `w32/lib/dyntab.h`): processes (up to 255), threads (1024), handles
  (16384), events, mutexes and semaphores (4096), `VirtualAlloc` regions
  (16384), windows (12288) and GDI objects (15360). Address space is
  reserved once in the shared arena and pages are committed as a table
  fills; handles of windows and GDI objects stay 16-bit.
- A program that stops responding holds up no other (#188,
  `w32/user32/msg.c`, `taskman.c`): a thread that has not looked for
  messages for 5 s and does not wait is "not responding";
  `SendMessageTimeout` keeps its time, `SMTO_ABORTIFHUNG` and
  `SMTO_NOTIMEOUTIFNOTHUNG`, and USER32's own messages (activation,
  focus, text, shutdown) give up on such a thread at once; one thread
  holds at most half of the shared 512-message queue. Ctrl+Alt+Del opens
  Close Program (End Task, Shut Down) in a thread of the shell that runs
  while every other thread is busy. The kernel's watchdog notes a thread
  stuck inside a system DLL for 5 s, and Ctrl+Alt+Del then ends its
  process (`kernel/dpmi.c`).
- Keys come from the kernel's queue of scan codes, the one DirectInput
  reads, not from INT 16h (#193): every key, Shift, Ctrl, Alt and the
  Windows keys included, gives its own `WM_KEYDOWN`/`WM_KEYUP`; USER32
  repeats a held key by `SPI_GETKEYBOARDDELAY`/`SPEED`; `GetAsyncKeyState`
  is the keys' state now, also for a game that reads no messages; an
  empty `PeekMessage` makes no call (the hint page has the queue's
  number). Without the kernel's queue, the BIOS as before.
- The scheduler and timers games rely on (#214, #223,
  [STRUCTURE.md](STRUCTURE.md#how-it-works)): a thread that starts to
  wait hands the CPU to the ready thread of the highest priority,
  `WaitForMultipleObjects` blocks in the kernel, WINMM's timers fire on
  a timer thread of the program, and `timeBeginPeriod` and live timers
  make the timer tick faster, as on Windows 98.
- The exports Windows 98 has. `tools/apigap.py` compares our DLLs'
  export lists with Windows 98's and with what programs import. From it
  came local atoms, `QueueUserAPC`, change notifications, the clipboard
  with delayed rendering, the W message-loop calls and more in KERNEL32,
  USER32 and GDI32 (#230), every export of Windows 98's `MSVCRT.DLL`
  (#239), and the DLLs `SHLWAPI`, `OLEDLG` and `CRTDLL` (#197), `MPR`
  (#215), `LZ32` and `CTL3D32` (#230). An import we still lack fails
  softly when it is called, as Windows 98's own stubs do (0 or -1 with
  `ERROR_CALL_NOT_IMPLEMENTED`, logged once; `tools/w32stubs.py`).
- GDI32 beyond what the desktop draws: mapping modes, arcs, Bezier
  curves, paths, fill modes and flood fill (#234), enhanced and Windows
  metafiles (#242), palettes shared between the foreground window and
  the others as in Windows (#205), drawing in DirectDraw's full-screen
  mode (#225), DIB calls that answer with the lines done (#243),
  kerning pairs of TrueType fonts from their `kern` table (#253).
- USER32 as installers and games use it: Windows 98's foreground lock
  (#213), `SendNotifyMessage`, `SendMessageCallback` and `ReplyMessage`
  that do not wait (#243), `WM_DISPLAYCHANGE` sent during the mode
  change (#215), registered messages across processes (#211), the
  background erased when a window is shown (#203; its children only
  under a parent with `WS_CLIPCHILDREN`, so Half-Life's skill buttons
  get their `WM_PAINT`), any number of window
  properties (#197).
- KERNEL32's loader and threads as programs rely on them: PE headers
  wherever the DOS stub puts them (#211), `DllMain`'s `lpReserved` and a
  loader stack below 2 GiB (#197), DLLs detached in reverse order and
  the file's `ImageBase` kept in the header (#214),
  `GetThreadContext`/`SetThreadContext` (#213).
- The shell's side of installers: shell links (`.lnk`), the desktop
  folder and the shell folders in the registry (#197), `.PIF` files
  (#227), `SHFileOperation` making folders, `WIN.INI`, and
  `GRPCONV.EXE` for setup programs that write program groups (#241,
  [GRPCONV.md](GRPCONV.md)).
- DDE (#402, [cleanroom/dde.md](cleanroom/dde.md)): the `WM_DDE_*`
  messages between processes with their memory copied, DDEML with
  clients and servers (requests, pokes, executes, advise loops,
  asynchronous transactions, conversation lists), and Program Manager's
  DDE server in SHELL32, started by the shell: `CreateGroup`, `AddItem`,
  `DeleteItem`, `ReplaceItem`, `DeleteGroup` and `ShowGroup` work on the
  folders and links of the Start menu's Programs, the `Groups` request
  lists them (GUITEST 176-179, `SHELL /T` 40-44). For 16-bit programs
  (#404): the `WM_DDE_*` messages between 16-bit and 32-bit windows
  (the two-word lParam, each memory block copied to the other kind of
  handle) and Win16's `DDEML.DLL` on USER32's, so a 16-bit setup
  program's commands to Program Manager make its Start menu group
  (W16TEST 107-113, `SHELL /T` 45).
- Win16 for setup programs (#203, #213, #238): two tasks at once under
  a Win16 lock that keeps each thread's 16-bit state, DOS file handles,
  installable drivers (`OpenDriver`), and the rectangle, GDI and file
  functions their 16-bit parts import. InstallShield 3 and 5 setups run
  to the end.
- WINMM: the MCI `cdaudio` device on the kernel's CD-ROM drives and
  `MCI_BREAK` (#225), auxiliary devices for the CD and line volumes
  (#236).
- Sound with a reserve (#255, [directx/dsound.md](directx/dsound.md)):
  WINMM's ring for the card is 64 KiB, and DirectSound writes silence
  ahead of its mixer, so a mixer that comes late is heard as silence.
- What Wine's tests of the system DLLs showed
  ([directx/winetest.md](directx/winetest.md#the-system-dlls-tests)):
  scroll bars as Windows 98 has them (#259); COMCTL32's toolbar, list
  view, month calendar, date and time picker and its DPA, DSA and MRU
  lists (#261); `GetQueueStatus`, the order of hooks and what a thread
  may do with another thread's window (#262).
- Windows move and size by the caption and the border (#388): `SC_MOVE`
  and `SC_SIZE` with `WM_MOVING`, `WM_SIZING` and the keyboard, the
  contents or an outline while dragging (`DRAGFULL`,
  [SETTINGS.md](SETTINGS.md)). A message to a subclassed window of
  another process runs in that process (#383).
- Waitable timers (#374): `CreateWaitableTimer`, `OpenWaitableTimer`,
  `SetWaitableTimer` with periods and completion routines (run in the
  setting thread's alertable waits, also `MsgWaitForMultipleObjectsEx`
  with `MWMO_ALERTABLE`), `CancelWaitableTimer` (W32TEST 135-138).
- KERNEL32 as Windows 98 drivers' DLLs and programs meet it:
  `GetSystemInfo` and `IsProcessorFeaturePresent` report the processor
  found (#291, [BUILD.md](BUILD.md#processor-information-at-run-time)),
  shared `VirtualAlloc` blocks (#308,
  [TESTING.md](TESTING.md#shared-virtualalloc-on-windows-98)), DLLs with
  shared writable sections (#345, [TESTING.md](TESTING.md#shared-dll-data)),
  `HeapValidate` and heap calls that refuse stale and foreign blocks
  (#287, [TESTING.md](TESTING.md#heap-damage)).
- The debugging API ([cleanroom/debug-api.md](cleanroom/debug-api.md)):
  `CreateProcess` with `DEBUG_PROCESS`, `WaitForDebugEvent`,
  `ContinueDebugEvent`, `DebugActiveProcess`, every debug event in
  Windows 98's order, first and last chance of exceptions with the
  context a debugger changes, `INT 3` and the single step as exceptions,
  `ReadProcessMemory`/`WriteProcessMemory` of another process (vendor
  API 324h), a debugger's end ending its debuggees, and the just-in-time
  debugger of WIN.INI `[AeDebug]` (`DBGTEST`).
- The registry tree in memory: one allocation per key or value, name
  and data included (#282,
  [memory measurement](BENCH.md#registry-tree-memory)).

Left:

- [ ] Programs on a CD or on drives DOS serves are read whole when they
  start, not paged in from their files
  ([SWAP.md](SWAP.md#pages-of-files))
- [ ] The exports of Windows 98's KERNEL32, USER32 and GDI32 that no
  program has asked for yet (`tools/apigap.py` lists them)
- [ ] The Winamp browser window stays empty (it hosts Internet Explorer)
- [ ] Win16: only what drivers, their installers and thunked DLLs call
  is built in; a missing entry is a logging stub that returns 0
  ([cleanroom/win16-thunks.md](cleanroom/win16-thunks.md) §7). Long
  file names for 16-bit code's INT 21h; serial ports and printing for
  16-bit code

## Stage 5. Shell and programs

Done:

- `SHELL.EXE` (#18, #28): a desktop with shortcuts, a taskbar with the
  Start button, task buttons, a clock and the En/Ru indicator; menu,
  shortcuts and autostart from `SHELL.INI`; Programs also lists the
  `Start Menu\Programs` folder (installers' shortcuts and their folders,
  read each time the menu opens, #232). No C runtime, no CPU use when
  idle. Window classes `Progman` and `Shell_TrayWnd`, as in 95/98. The
  taskbar goes behind a full-screen window (#214). The desktop's
  wallpaper (centred, tiled or stretched, from
  `HKCU\Control Panel\Desktop` and `SPI_SETDESKWALLPAPER`) and
  background colour, kept as a bitmap in the screen's format so a repaint
  is a few blits; the desktop's shortcut menu (Open on an item; Refresh
  and Properties, which opens Control Panel → Display) (#386).
- `FM.EXE` (#19, #26): a two-panel file manager instead of Explorer
  windows ([../apps/fm/README.md](../apps/fm/README.md)).
- `CONTROL.EXE` (#22, #25, #95): Display (with the wallpaper, its layout
  and the background colour), Sound, Mouse, Game controllers,
  Language, Drivers, win98rw Settings (#167, [SETTINGS.md](SETTINGS.md))
  and Device Manager pages; settings in the registry.
- The Device Manager (#182, #183): every device of `HKLM\Enum` in a tree
  by class, a device's Properties with Windows 98's General (status,
  "Disable in this hardware profile"), Driver and Resources pages and the
  driver's own property pages, and Remove
  ([cleanroom/configmg.md](cleanroom/configmg.md),
  [cleanroom/win16-thunks.md](cleanroom/win16-thunks.md) §9).
- `DRVINST.EXE` (#17, #144, #152): installs a driver from a Windows 95/98
  INF the way the Windows 98 device installer does, and removes it;
  `DRVINST /F` and the Drivers page find drivers for the computer's
  devices in a driver pack (`make system DRIVERPACK=1`,
  [DRIVERPACK.md](DRIVERPACK.md)).
- `REGEDIT.EXE` (#23, #34, #380): the window as in Windows 98, .REG
  import and export, a text mode, the Windows 98 command line; shortcut
  menus on keys and values, going to a name by typing its first letters.
- `DOSPRMPT.EXE` (#32): the MS-DOS window, Alt+Enter for full screen; the
  mouse (INT 33h from the kernel, clicks queued, #220), marking, copying
  and pasting text (#140, [MOUSE.md](MOUSE.md)); a key goes down and up
  in the VM when it does on the keyboard (#224), the title the program
  sets (#237), the offer of MS-DOS mode (#210).
- Graphics in the DOS window: a virtual VGA for modes 4-6, 0Dh-13h and
  mode X, planar memory and the video BIOS emulated, Alt+Enter both ways
  (#155, [DOSGFX.md](DOSGFX.md)); mode sets of DPMI programs, which go
  to the full screen when they draw planar graphics from protected mode
  (#194); what games probe: the retrace bit by the clock (#221), the
  VGA's registers read back (#226), the VBE window function and
  protected-mode table (#202, #224), files read into EGA memory (#222).
- The desktop's mouse without a DOS driver: USER32 reads the kernel's PS/2
  driver or a USB mouse (#140, #156, [MOUSE.md](MOUSE.md)).
- Icons (#195, [../icons/README.md](../icons/README.md)): the system icons,
  folders, drives and file types, our programs', the Start button, desktop
  items, task buttons and title bars; 16 or 256 colours by the screen;
  programs' own icons read from their EXE files. The Start menu and the
  Control Panel's page buttons, the mouse pointers and COMCTL32's toolbar
  images (#196); animated pointers (`.ani`) and OLE32's `DoDragDrop` with
  its move and copy pointers (#198); the animated starting pointer and
  start feedback for programs started from the shell (#199).
- The notification area: programs' icons from `Shell_NotifyIcon` next to
  the clock (16x16 copies kept by the shell), their tips, the mouse to the
  program as its callback message, icons of ended programs dropped,
  `TaskbarCreated` when the shell starts; tips over the battery and the
  clock (the date) (#382). The battery's charge is shown next to the
  clock on a machine with an APM BIOS, with Stand By in the Start menu
  (#376, stage 7).

Left:

- [ ] DOS window: emulation of INT 10h output in text modes for BIOSes
  with their own mode state; a graphics cursor drawn by the mouse driver
  for full-screen graphics programs; serial mice
- [ ] Device Manager: changing a device's resources, hardware profiles
  other than the first, "Update Driver"

## Stage 6. DirectX and drivers

The state of each stage DX-0…DX-10 and what is left of it is in
[directx/plan.md](directx/plan.md); it is not repeated here. In short:
DirectDraw 1–7, DirectSound with capture, DirectInput with joysticks,
Direct3D 3–9 on a software rasterizer, retained mode, DirectMusic, Video
for Windows, DirectShow and MPEG-1 work and are tested in CI. Our own 2D
drivers cover the Cirrus, C&T, NeoMagic, Mach64 and Radeon chips of the
main laptops. The Windows 98 Cirrus driver draws the desktop and serves
DirectDraw through its HAL at desktop mode. On the 86Box GD5429 the
banked VBE path (#279) and the driver's VFlatD mapping (#280) both
reach a race in [NFS II SE](BENCH.md#nfs-ii-se-on-the-86box-gd5429).
Hardware 3D through vendor drivers (DX-7) follows laptop validation.

Hardware makers' Windows 98 display drivers: a static check of a
driver pack ([DRIVERPACK-SURVEY.md](DRIVERPACK-SURVEY.md), #145) says
which imports each file misses. After the work on it (#146–#150, #154,
#157) 43 of the pack's 44 display `.DRV` files and 85 of their 100 VxDs
find everything they link to. Keep these historical import counts separate
from [INF selection](DRIVERPACK.md#display-coverage-on-the-laptop-profiles)
and from [runtime results](directx/plan.md#display-driver-checks-in-86box).

Next display work on emulators, in order:

1. The [Windows 98 SE S3 Trio64V2/DX driver](TESTING.md#s3-trio64v2dx-on-86box)
   on the 486 PCI control passed the pixel checks, primary Lock and
   offscreen HAL copies at desktop depths of 8 and 16 bpp. The
   [paired race](BENCH.md#nfs-ii-se-on-the-86box-trio64v2dx)
   now returns to the driver's primary after a 16-bit VBE intro
   when the desktop starts at 8 bpp. Changing to a depth other than
   the driver's initial depth still requires VBE.
   Defer the DDRAW service 1 ABI investigation on CPUs with WC MTRRs
   while testing ATI. Keep the existing calling convention.
2. [Windows 98 SE and BASE](TESTING.md#ati-rage-pro-on-86box) install on
   Rage Pro AGP and PCI. With explicit display PnP, BASE returns valid
   selectors on both cards, Rage XL and LT Pro. With W98RW_W16PTR=16
   and DDRAW WC disabled, ATIR3 passes the 16 bpp GDI check on
   PCI and AGP. [Software NFS II SE on PCI](BENCH.md#nfs-ii-se-on-the-86box-rage-pro-pci)
   returns to the driver's 8-bit primary. [Long gaps after Unlock](BENCH.md#time-from-unlock-to-the-next-lock)
   account for nearly all the difference in time until the next Lock.
   [Client samples](BENCH.md#client-samples-in-long-gaps) mostly land
   in the game on both guests. [Kernel dispatch](BENCH.md#kernel-dispatch-during-long-gaps)
   took 2.33–2.38% of the long gaps on win98rw. [Skipping idle USB
   polling](BENCH.md#irq0-and-controllers-without-polled-usb-endpoints)
   saved 367 ticks per interrupt. The [ATIR3 paired races](BENCH.md#atir3-startup-and-paired-races)
   still trail Windows 98 SE by about 1%. The variable delay before
   the menu occurred with both #319 and #322 kernels. Fixing
   [zero-time alertable sleep](BENCH.md#zero-time-alertable-sleep)
   brought menu detection down to the controller's first check.
   Preserve the second PIT read needed for clock wrap detection
   when evaluating timer costs.
   The [PG_VM mapping fix](cleanroom/vxd-services.md#remapping-individual-pages-of-an-allocation)
   restored direct PATCOPY and SRCCOPY on both buses. GDI now passes
   8 → 16 → 8 and 16 → 8 → 16 bpp through ReEnable on both.
   Following [rebased display data](cleanroom/win16-display.md#rebased-display-data)
   and validating SetInfo after a zero DriverInit restored the ATIR3
   2D HAL at 16 bpp. PCI and AGP pass primary Lock and offscreen
   fills and copies. [HALTEST /V](TESTING.md#offscreen-directdraw-control)
   reports the same free memory on PCI as Windows 98 SE. Both buses pass
   HAL mode returns from both desktop depths.
   [W16TEST /D](cleanroom/win16-display.md#rage-pro-directdraw-object-creation)
   now observes object creation on the active GDI screen on both buses.
   The separate /L probe still faults in ATIR3D16 without that screen.
   With explicit PnP and the [primary display arguments](cleanroom/win16-display.md#primary-display-enable-arguments)
   used by Windows 98 SE, the [direct BASE test](TESTING.md#ati-base-primary-display)
   now passes both Enable calls, PATCOPY, SRCCOPY, pixel readback
   and DirectDraw object creation at 16 bpp on Rage Pro PCI and
   AGP, LT Pro AGP and XL PCI. With [room for the 8 bpp PDEVICE](cleanroom/win16-display.md#changing-the-desktop-depth),
   GDI passes 16 → 8 → 16 on Rage Pro PCI and AGP and the reverse
   on PCI. With the default BASE settings the active GDI case stops
   during DriverInit on PCI and AGP. The
   [2D control](TESTING.md#ati-base-2d-control) with ATI3DRAE.DLL
   set aside passes active W16TEST /D on both buses. On PCI at
   16 bpp it passes HALTEST /V and /T. The 2D copy fails /M from
   both depths. [DISPCHK /D](TESTING.md#desktop-mode-and-readback-on-both-systems)
   reproduces the [ReEnable failure](cleanroom/win16-display.md#reenable-after-driverinit)
   without VBE. With the same test Windows 98 SE completed the
   round trip on the full installation only.
   [Shared writable sections](cleanroom/win16-display.md#dlls-with-shared-writable-sections)
   now let the full PCI installation get past the auxiliary DLL's
   detach fault. With [eBMMode off](TESTING.md#ati-base-with-ebmmode-off)
   the complete driver passes DISPCHK /D from both depths on Rage
   Pro PCI and AGP, LT Pro AGP and XL PCI.
   [Jazz 2](GAMES.md#jazz-jackrabbit-2-on-rage-pro-pci)
   reaches the first level on PCI with the HAL enabled. Keep the
   override optional. Windows 98 SE succeeds with eBMMode on.
   Preserving the [driver context](cleanroom/win16-display.md#directdraw-driver-context)
   fixed the first Lock with the override. Rage Pro PCI and AGP
   pass /V at 16 bpp and /M from both depths. PCI also passes /T.
   The [version query](cleanroom/win16-display.md#display-version-query)
   now matches Windows 98 SE on PCI. The corrected
   [Win16 KERNEL return values](cleanroom/win16-thunks.md#76-generic-thunk-return-values)
   and [flat ES in QT_Thunk](cleanroom/ati-base.md#qt_thunk-with-a-win16-data-selector)
   let the driver reach its buffer lock. A separate read-only
   [VDD view](cleanroom/vdd.md#the-display-directory-query) provides
   translations for locked display buffers. With the
   [installed eBMMode of 01](TESTING.md#ati-base-with-the-default-settings)
   all four adapters now pass DISPCHK /D from 8 bpp. PCI also passes
   from 16 bpp, runs /V, /M, /T and reaches the first level of Jazz 2.
   Two creations and both GART values passed on PCI. The
   [GetCaps comparison](cleanroom/ati-base.md#capabilities-and-video-memory)
   matches SE at 8 bpp on PCI. /T also passes on Rage Pro AGP.
   Both profiles have [SE controls](TESTING.md#windows-98-se-control-on-rage-pro-agp).
   On PCI all [memory queries and creations](cleanroom/ati-base.md#local-and-nonlocal-video-memory)
   match SE. On AGP, SE exposes 28 MiB of nonlocal memory. Check
   how the installed Windows 98 chipset driver registers with the
   VMM before enabling any GART services or advertising this heap.
   [Default placement and fallback](cleanroom/ati-base.md#default-placement-and-low-video-memory)
   match on both buses. The [creation modes](cleanroom/ati-base.md#shared-directdraw-creation-modes)
   and [blit readback](cleanroom/ati-base.md#blits-with-and-without-software-fallback)
   now agree with SE on the tested PCI paths.
   [Packed YUV overlays](cleanroom/ati-base.md#packed-yuv-overlays)
   match BASE on SE for YUY2 and UYVY allocation, Lock and scanout
   on PCI. Leave IYUV, IF09, YVU9 and YV12 unadvertised until verified.
   The [software stretch comparison](cleanroom/ati-base.md#software-stretch-sampling)
   covers reduction, enlargement and mirrors on system surfaces.
   The [colour key checks](cleanroom/ati-base.md#colour-key-comparison-results)
   match SE for missing keys, ranges, combinations and the distinct
   Blt and BltFast destination comparisons on PCI. The four HEL
   key fields now report single source keys with a hosted HAL.
   [GDI desktop changes](cleanroom/ati-base.md#desktop-changes-with-directdraw-loaded)
   refresh DirectDraw's mode, caps and local heap on PCI and AGP.
   [32 bpp](cleanroom/ati-base.md#the-32-bpp-desktop) also works at
   640×480 with BASE on both buses. Check how to enumerate modes
   offered by the installed driver beyond the VBE list.
   The [32-bit source key comparison](cleanroom/ati-base.md#source-key-comparison-at-32-bpp)
   now matches BASE and ATIR3 on PCI for ordinary and stretched
   copies, mirrors and retained system surfaces. BASE also matches
   all 360 [partial and overlapping copies](cleanroom/ati-base.md#partial-copies-and-overlap).
   Keep writes inside the clip in the two [8 bpp cases](cleanroom/ati-base.md#clipped-stretches)
   where SE writes beyond it. Keep the experimental
   [display node notification](cleanroom/vdd.md#display-devnode-notification)
   off for ATIR3.
   [Stretch effects](cleanroom/ati-base.md#stretch-effects) now match
   the two PCI reference packages for system memory. With BASE, the
   [video source sampling](cleanroom/ati-base.md#sampling-from-video-memory)
   and [wait after a fill](cleanroom/ati-base.md#software-copies-after-a-hardware-fill)
   bring both 640-call mixed-memory checks into agreement with SE.
   The [alpha flags](cleanroom/ati-base.md#alpha-flags-on-blt) and
   [desktop pixel format](cleanroom/ati-base.md#desktop-format-and-the-high-bit)
   now give matching 16-bit video copies on BASE and ATIR3, including
   the high bit on RGB565. Keep general HEL blending disabled.
   [Depth surfaces](cleanroom/ati-base.md#depth-surfaces) now match
   SE on BASE and ATIR3 on PCI for the DirectDraw 2 and 7 creation,
   placement and fill probes. [Alpha surfaces and textures](cleanroom/ati-base.md#alpha-surfaces-and-textures)
   now distinguish the two obsolete flags from DDPF_ALPHA. Ordinary
   RGB textures use the installed driver's heap when available.
   Leave packed alpha BltFast unsupported after the SE timeout on BASE.
   [Overlay colour keys](cleanroom/ati-base.md#overlay-colour-keys)
   match SE on Rage Pro PCI with both packages. The 16 bpp YUY2
   scanout also matches outside the cursor with stored source and
   destination keys and with overrides. The [mode change checks](cleanroom/ati-base.md#overlay-mode-changes)
   cover loss, restoration and showing the overlay again. On ATIR3 at
   8 bpp keep [full rows](cleanroom/ati-base.md#packed-yuv-overlays)
   for packed offscreen surfaces. Both packages now accept
   [overlay chains](cleanroom/ati-base.md#overlay-flipping-chains)
   with one or two back buffers. Placement, Flip, release and
   restoration after a mode change agree with SE.
   [Primary flipping](cleanroom/ati-base.md#primary-flipping-chains)
   on Rage Pro PCI now uses the installed driver's Flip callback.
   Both packages match SE for page placement, switching back to GDI
   and loss and restoration on re-entry to fullscreen mode.
   [GDI colours](cleanroom/ati-base.md#gdi-pixel-colours) now match
   for the default indexed desktop and for GetPixel on RGB555 and
   RGB565. The same checks pass before and after primary flips.
   [System and halftone palettes](cleanroom/ati-base.md#system-and-halftone-palettes)
   now match on the screen, compatible bitmaps and DIB sections.
   [16-bit solid brushes](cleanroom/ati-base.md#solid-brushes-at-16-bpp)
   reproduce the SE pattern for FillRect and PatBlt. The
   [shape interiors and source blits](cleanroom/ati-base.md#brushes-in-shapes-and-source-blits)
   use the same brush phase, including after origin changes.
   [Ellipse and rounded rectangle outlines](cleanroom/ati-base.md#ellipse-and-rounded-rectangle-outlines)
   match SE with the stock black and null pens, including clipped
   drawing and XOR. Check wide and styled pens separately.
   [StretchBlt sampling](cleanroom/ati-base.md#stretchblt-sampling-at-16-bpp)
   matches SE for 12 to 6 and 8 to 12 between separate RGB555
   or RGB565 bitmaps, including the stretch mode and alignment.
   [Copies within a bitmap](cleanroom/ati-base.md#stretchblt-within-one-bitmap)
   cover overlapping RGB555 and RGB565 stretches, split clips and
   one-pixel changes. Keep missing source groups unchanged where SE
   has no consistent result. [Mirrored 16-bit stretches](cleanroom/ati-base.md#mirrored-stretchblt-at-16-bpp)
   now match both drivers for all sign combinations, including
   overlaps and clipped reductions. [StretchDIBits](cleanroom/ati-base.md#stretchdibits-at-16-bpp)
   matches SE for RGB555 to RGB555 and RGB565 to RGB565, including
   a raw source that points to the selected DIB. Transfers
   [between RGB555 and RGB565](cleanroom/ati-base.md#converting-rgb555-and-rgb565)
   now match for copies, stretches and reflections.
   [16-bit and true-colour transfers](cleanroom/ati-base.md#scaling-between-16-bit-and-true-colour-dibs)
   cover both directions with 24-bit and 32-bit DIBs, including
   the spare bits, odd widths and clipping before reflection.
   [Two successive clients](TESTING.md#reopening-the-rage-pro-desktop)
   pass on ATIR3. On 86Box 11669 the second BASE client waits for
   [a scan line outside the text mode](cleanroom/ati-base.md#second-desktop-on-rage-pro-pci).
   Windows 98 SE hangs the same way when it restarts from DOS, so this
   is the emulator's Rage Pro model, not win98rw. Keep separate BASE
   boots until the stock emulator passes both runs.
   Continue game checks with the installed drivers.
   [Driver placement](cleanroom/ati-base.md#driver-placement-of-offscreen-surfaces)
   now matches the SE offscreen pitches and allocation costs for
   BASE at 8 and 16 bpp and ATIR3 at 16 bpp on PCI. /M checks lost
   surfaces across a depth change, late release and Restore.
   The [gamma comparison](cleanroom/ati-base.md#gamma-on-primary-and-offscreen-surfaces)
   covers both drivers, both depths and both cooperative levels on
   PCI. DirectDraw reports DDCAPS2_PRIMARYGAMMA from the active
   [driver mode](cleanroom/win16-display.md#gdi-gamma-ramps), also
   without the HAL and on an emulation-only object as SE does, and
   applies changes during exclusive access. Without a driver ramp
   [both methods fail](directx/ddraw.md#gamma-control) as on SE,
   except through the palette of the built-in 8-bit desktop. Normal, exclusive and
   focus changes match SE. After an explicit 16 → 8 → 16 change
   the [screen and primary ramps](cleanroom/ati-base.md#gamma-and-the-lifetime-of-the-primary)
   also match SE on both PCI drivers and BASE on AGP.
   [Return to the saved desktop](cleanroom/ati-base.md#return-to-the-saved-desktop)
   covers temporary and persistent depths, deferred changes during
   play and the cooperative level transitions on interfaces 1/2/4/7.
   An explicit switch back to the temporary mode keeps it on release.
   On BASE the 16-bit primary restores after that switch and returns
   DDERR_WRONGMODE after restoring the saved 8-bit desktop.
   The [HEL palette flags](cleanroom/ati-base.md#hel-palette-formats)
   cover the same formats as SE. The [colour key comparison](cleanroom/ati-base.md#colour-keys-on-offscreen-copies)
   found a lost transparency value on video memory copies. Passing the
   resolved source key fixes Blt and BltFast on PCI. [Worms Armageddon](GAMES.md#worms-armageddon-on-rage-pro-pci)
   now reaches the first turn of a quick match after the USER32 dialog
   font fix. Its menus use source keys. Jazz 2 used no keys through Dungeon Dilemma.
   Look for games that use destination or combined keys before narrowing
   HEL support. The [certification comparison](cleanroom/ati-base.md#directdraw-certification)
   covers both PCI drivers. win98rw reports certification for all
   drivers as a compatibility policy, including BASE.
   The [HEL dwCaps2](cleanroom/ati-base.md#hel-dwcaps2) now matches SE.
   Keep the [LDT check](cleanroom/vdd.md#display-access-to-the-ldt)
   as a separate control.
   The [registration results](cleanroom/vdd.md#remaining-base-registration-queries),
   [register views](cleanroom/vdd.md#registers-behind-the-base-selectors),
   [Win16 selector limits](cleanroom/win16-display.md#win16-selectors-on-windows-98-se),
   [global memory tests](cleanroom/win16-display.md#global-lock-counts-on-windows-98-se)
   and [dynamic device queries](cleanroom/configmg.md#reading-dynamic-device-values)
   remain useful controls. [Repeating registration](cleanroom/vdd.md#repeating-base-registration)
   after a client exit works on PCI.
   [Jazz Jackrabbit 2](GAMES.md#jazz-jackrabbit-2-on-rage-pro-pci)
   now keeps the foreground after the splash (#328) and loads Dungeon
   Dilemma on PCI with ATIR3 and either setting of W98RW_DDHAL.
   Sharing W16HOST's log fixed the failure after Single Player.
   The trace confirmed the driver's WaitForVerticalBlank callback.
   With full BASE and W98RW_DDHAL=1 the old crash during the mode
   check is resolved. Both the default settings and the 2D control
   reach the level and accept input. A diagnostic build with the
   normal DirectX version resource confirmed WaitForVerticalBlank
   in ATID32AE.DLL too.
   [Both packages pass on Windows 98 SE](TESTING.md#windows-98-se-control-on-rage-pro-pci)
   on the PCI profile, including ATIR3 with Linear = 0.
   [EXTRA's Radeon 7000](TESTING.md#radeon-7000-on-qemu)
   installs on QEMU RV100 and passes InquireInfo. Vector 2Eh was a
   ring 0 call of KeQueryPerformanceCounter by number, which the kernel
   now answers as Windows 98 SE does. With `W98RW_VDD_PNP` the mini-VDD
   now takes the display node and registers. Make the node start
   (CONFIG_START) before enabling display PnP by default. Check
   EnableDevice at 8 and 16 bpp.
   Check the [ATI IDs](ATI.md)
   and which driver owns the primary after mode changes.
3. Find an INF for C&T 69000 (102C:00C0) before testing the 70CT
   stand-in. Keep the 65550 and NeoMagic NM2200 checks separate until
   the corresponding devices and driver packages are available.

For later sound and storage work use the same progression from a
matching INF to a class-specific functional test. A network INF in the
index does not provide the NDIS stack.

WDM drivers ([WDM.md](WDM.md)). Done:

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
[cleanroom/mmsystem-drivers.md](cleanroom/mmsystem-drivers.md)). CI runs
it with drivers of ours; by hand the Windows 98 Sound Blaster 16 driver
plays in QEMU ([TESTING.md](TESTING.md#native-windows-98-sound-drivers)).

Left:

- [ ] The WDM sound drivers of the laptops
- [ ] MIDI input and DirectMusic's kernel path for WDM drivers
- [ ] Native sound drivers other than the Sound Blaster 16's: QEMU's
  other sound devices cannot run them, so they wait for the laptops

## Stage 7. Real hardware and speed

Done:

- Speed and memory against Windows 98 in every full CI run
  ([BENCH.md](BENCH.md), #45, #54, #57, #68, #76, #162). On all three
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
  ([BENCH.md](BENCH.md#games)): Doom II's and Quake II's time demos are
  within 1 to 2 % of Windows 98 (#240), Need for Speed II SE's race
  draws 6 to 8 % less with sound and 1 % less without (#244).
- The IDE driver works by interrupt (#170): the cache is written back in
  the background, and on a disk throttled to 1 MB/s a program keeps
  97–99 % of the CPU during the write-back instead of 80 %
  ([BENCH.md](BENCH.md#the-disk-by-interrupt)).
- A profiler for QEMU (`scripts/qprof.sh`, [BENCH.md](BENCH.md)).
- Three CPU builds, 486, Pentium MMX and Pentium II/Crusoe (#75,
  [BUILD.md](BUILD.md)).
- The system disk boots in QEMU on the 486 and Pentium III profiles and
  with a CF card's geometry on a BIOS without LBA (#118).
- Small and lit Direct3D triangles are faster than on Windows 98 (#135).
- The kernel log in `C:\W98RW.LOG` (`kernel/klog.c`,
  [TESTING.md](TESTING.md#the-kernel-log)): written every 2 seconds, when
  the desktop ends and on a panic, so the first runs on a laptop need no
  serial port or USB serial adapter; the previous start's log stays in
  `C:\W98RW.OLD`.
- Power management through the APM BIOS (#376,
  [cleanroom/apm.md](cleanroom/apm.md)): the battery's charge, standby
  and suspend, `WM_POWERBROADCAST`. Checked in QEMU, whose BIOS has no
  battery and comes straight back from standby.

Left:

- [ ] Running on the laptops ([HARDWARE.md](HARDWARE.md)), the main tier
  first; the manual checks are collected in [TESTING.md](TESTING.md)
- [ ] Need for Speed II SE's race with sound: WINMM's mixing and the PC
  speaker's timer ([BENCH.md](BENCH.md#games))
- [ ] Extend [86Box tests](../86box/README.md) beyond the existing
  Parkan and Half-Life CD audio checks and the NFS II SE profiles.
- [ ] Power management on a laptop: the battery next to the clock, the
  lid, the sleep key and the devices after waking
  ([cleanroom/apm.md](cleanroom/apm.md#7-on-real-hardware))
- [ ] PC Card (PCMCIA, CardBus) sockets: no driver, so no CF card in an
  adapter, CD-ROM drive or floppy drive on a card
- [ ] Real drawing speed (the blitters) on 86Box and the laptops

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
  [heap checker](TESTING.md#heap-damage) showed no heap damage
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
