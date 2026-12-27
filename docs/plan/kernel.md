# Stage 2. Kernel instead of VMM32

[All stages](../PLAN.md#stages) · [Work order](../PLAN.md#work-order)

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
- The kernel's own disks (#124, [cleanroom/disk.md](../cleanroom/disk.md)):
  an IDE/ATA driver, one disk cache with lazy writes, FAT12/16/32 with
  long names. DOS programs in every VM reach the files through DOS's
  redirector interface, Win32 programs straight through the kernel.
  Transfers use READ/WRITE MULTIPLE and bus master DMA (#137). Requests
  are moved on by the disk's interrupt (IRQ 14/15): the kernel waits with
  interrupts on, and the cache goes to the disk in the background (#170).
  `SET W98RW_DISK=BIOS` switches it off.
- IOS built into the kernel (#130, [cleanroom/ios.md](../cleanroom/ios.md)):
  Windows 98's layered disk drivers in `SYSTEM\IOSUBSYS` load and
  register over the kernel's disks, which stay on the kernel's own
  driver and cache; with `ESDI_506.PDR` present a CD-ROM drive goes to
  it with the CD-ROM drivers above it, without it to the kernel's own
  CD-ROM driver (below).
- IFSMgr and VCACHE built into the kernel (#163,
  [cleanroom/ifsmgr.md](../cleanroom/ifsmgr.md)): file system drivers
  register and mount the volumes IOS finds (other partitions of the
  kernel's disks, CD-ROM drives); their files are reached from Win32, DOS
  and `IFSMgr_Ring0_FileIO`, and file system API hooks see the calls.
- CD-ROM drives (#164, [cleanroom/isofs.md](../cleanroom/isofs.md)): the
  kernel's own ATAPI driver, a CD-ROM DCB with
  its own letter in IOS, ISO 9660 with Joliet long names as the kernel's
  own read-only FSD, and MSCDEX's INT 2Fh calls for DOS programs. The drive
  may be on the [disk's channel](../cleanroom/disk.md#a-cd-rom-drive-on-the-disks-channel) (#886).
- Long file names for DOS programs (#166, [cleanroom/lfn.md](../cleanroom/lfn.md)):
  INT 21h AX=71xxh as in Windows 98 on the kernel's FAT drives and the
  drives of file system drivers (Joliet names on CD-ROM discs), from V86
  code and from DPMI programs (INT 31h AX=0300h, as DJGPP calls DOS).
- DOS programs that need DPMI start from the desktop: the desktop goes out
  of memory as an LZ4 image (in memory with 20 MiB or more free, else in a
  file) and comes back when the program ends (#128, [DOSRUN.md](../DOSRUN.md)).
  Since every DOS VM has its own DPMI host this is an option, off by
  default.
- A DPMI host for every DOS VM (#171, [DOSRUN.md](../DOSRUN.md#dpmi-in-dos-windows)):
  DOS/4GW and other DPMI programs run in a DOS window or a full-screen DOS
  session next to the desktop; the client runs at IOPL 0 with its ports
  and interrupt flag virtualised, IRQs reach its protected-mode handlers
  from real mode too, real-mode callbacks (0303h). A GUI program's DOS
  child opens in a DOS window. The host's tables of memory blocks,
  address spaces and threads grow on demand (#172).
- The kernel's own USB 1.1 stack (#156, [USB.md](../USB.md)): UHCI and OHCI
  controllers, hubs, HID mice and keyboards, flash drives as disks with
  hot plugging, serial adapters that carry the kernel log.
- A swap file (#175, #177, [SWAP.md](../SWAP.md)): when memory runs short,
  pages of Win32 programs go to `C:\pagefile.swap`
  (32 MiB by default) and come back on a fault, so programs can commit
  more memory than the machine has.
- Expanded memory and upper memory blocks for every DOS VM (#187,
  [EMS.md](../EMS.md)): LIM EMS 4.0 on INT 67h with the `EMMXXXX0` device,
  a 64 KiB page frame and UMBs linked into DOS's chain, taken from upper
  memory pages where nothing answers (or the ranges `W98RW_UMB` names);
  each VM has its own handles, mapping and copy of upper memory.
- Pages of files (#189, [SWAP.md](../SWAP.md#pages-of-files), `kernel/fmap.c`):
  programs' code and data and views of file mappings are read from their
  files when first touched, and unwritten pages are dropped instead of
  written to the swap file; a running program's file is not opened for
  writing (`FILEPAGES` on the settings page turns it off). The same for
  [programs on a CD](../SWAP.md#pages-from-a-cd-rom) (#586).
- The sound card for one user at a time (#190, [SOUNDARB.md](../SOUNDARB.md)):
  a DOS VM that touches the Sound Blaster first has it until its program
  ends, WINMM while it plays or records; the others do not see the card
  or are told it is busy.
- The swap file grows when programs commit more than it holds, while the others run (#794), up to half
  of the drive's room and 1024 MiB (`SWAPGROW`, on by default,
  [SWAP.md](../SWAP.md#growing)); the shell says when a program cannot start
  for lack of memory (#192). A page table emptied by a release is freed
  (a 1 GiB reservation kept 1 MiB of them until its process ended).
- DOS VMs as Windows 98's DOS boxes
  ([DOSRUN.md](../DOSRUN.md#dpmi-in-dos-windows)): a DPMI program may start
  another one (nested) and each VM has its own current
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
  [VCPI.md](../VCPI.md)), and MS-DOS mode (#210, #231,
  [VCPI.md](../VCPI.md#ms-dos-mode)): a program that gives up in a DOS
  window for want of VCPI is offered a run without the desktop, which is
  remembered for it; `DOSMOUSE.COM` is the mouse there (#212).
- XMS as DOS games expect it (#222): the XMS 2.0 query reports at most
  32767 KiB (`VMXMS`), and blocks start low in the top free run.
- CDs for DOS programs ([cleanroom/isofs.md](../cleanroom/isofs.md)):
  MSCDEX's device requests and the driver's own entry points, the table
  of contents, and CD audio played by the drive (#197, #202, #226, #236).
- Windows programs from DOS windows (#228,
  [cleanroom/winexec.md](../cleanroom/winexec.md)): a DOS program's EXEC of
  a PE or NE file starts it on the desktop, and `START [/W]` starts a
  program or document by name.
  Without the desktop (the DOS prompt, MS-DOS mode) the same EXEC runs
  it through `W32RUN` and waits, so its name is enough there too.
- The DOS program that gets the machine with the desktop unloaded has
  real-mode callbacks and its interrupt handlers called from real mode,
  as a DOS VM's program has (#235).
- The Windows clipboard for DOS programs (INT 2Fh AX=1700h–1709h, #254,
  [cleanroom/dosclip.md](../cleanroom/dosclip.md)): one clipboard for all
  DOS VMs, whose text the DOS window passes to and from the desktop's.

- The protected-mode interrupt handlers of an outer DPMI client while a
  nested one runs: Done (#566). Clients of the same size share the LDT,
  vectors and exception handlers as
  [in Windows 98 SE](../testing/dos.md#a-dpmi-program-started-by-another).

Left: nothing.
