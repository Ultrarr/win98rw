# kernel/

[System overview](../STRUCTURE.md) · [Kernel tests](tests.md#kernel-dos-and-drivers)

[`kernel.h`](../../kernel/kernel.h) declares the interfaces shared by the
kernel modules, including the types and settings used across subsystems.

| File | What it does |
|---|---|
| `entry.asm`, `main.c`, `bootinfo.h`, `settings.h` | entry from the loader and what it passes (`bootinfo.h`), move to the upper half, initialisation order; the `W98RW_*` settings from the environment and the registry (`settings.h`) |
| `cpu.c`, `pic.c`, `isr.asm` | GDT, TSS with a full I/O permission map, IDT; PIC at 50h; interrupt stubs; a page fault of kernel code working for the DPMI client becomes the client's |
| `mm.c`, `heap.c` | physical pages and the count of those promised to committed pages (the swap file's free slots back promises past the free memory), page tables, page faults (demand-zero pages, pages in the swap file), the checks of a program's buffer (`mm_user_ok`, `mm_mapped_range`) and the pages kept in while the kernel uses them, kernel heap (_HeapAllocate); single frames are the lowest free ones, so that free memory stays in one piece for contiguous blocks, and the last 2 MiB below 16 MiB are kept for DOS windows and DMA while others are free |
| `v86.c` | V86 monitor for VM 1: reflecting INT n and IRQs |
| `vm.c` | several VMs: memory, scheduler, shared DOS, screens, keyboard, DOS windows for the GUI (INT 2Fh AH=D9h), the end of a machine from outside ([dos.md](../testing/dos.md#a-dos-window-ended-from-outside)) |
| `vpic.c`, `vtd.c`, `vdmad.c` | virtual PIC, timer and DMA for each VM; `vtd.c` also keeps the clock (`vtd_ms`): the PIT count, with each IRQ 0 counting one period (`vtd_ms_irq0`), and adds an interrupt where a VxD's time-out or a Win32 thread's wait is due and while two threads want the CPU (`vtd_arm`, [5 ms steps](../cleanroom/vxd-services.md#how-exact-time-outs-are)); conventional memory of a VM is a run below 16 MiB for each 128 KiB of its addresses, or for each 64 KiB when memory is broken up (`conv_alloc` in `vm.c`) |
| `xms.c` | XMS 3.0; the HMA, which every VM has from the start (A20 enabled, as under Windows 98: [vxd-services.md](../cleanroom/vxd-services.md#23-the-hma)) |
| `ems.c` | EMS 4.0 (INT 67h) and upper memory blocks, one set per VM ([EMS.md](../EMS.md)) |
| `vcpi.c`, `vcpisw.asm` | VCPI 1.0 (INT 67h AH=DEh) for a DOS program that has the machine, and the trampoline for its mode switches ([VCPI.md](../VCPI.md)) |
| `sndarb.c` | the sound card for one user at a time: a DOS VM or WINMM (vendor API 418h–41Bh, [SOUNDARB.md](../SOUNDARB.md)) |
| `dpmi.c`, [`dpmi/`](../../kernel/dpmi/), `dpmi.h` | DPMI 0.9 host; process address spaces; the "W98RW" vendor entry (INT 2Fh AX=168Ah) with [function numbers by subsystem](../../common/vendor/) (W98RW extensions use `W98RW_*`, shared VMM registry services use `VMM_REG_*`); client threads and address spaces (vendor API 300h–32Eh, but for the files below); the tables of memory blocks, address spaces and threads grow on demand in the kernel heap (`host_grow`), the LDT by pages (`dpmi/ldt.inc`); the scheduler runs the ready thread of the highest priority when a quantum ends; a host of its own for every DOS VM's client (IOPL 0, virtual interrupt flag, IRQs from real mode, real-mode callbacks, [DOSRUN.md](../DOSRUN.md#dpmi-in-dos-windows)); `dpmi.h` is what the host's files share (the host's state `struct dpmi_host`, the selector and client-memory helpers) |
| `dpmi21.c` | the DPMI host's INT 21h translation for 16-bit clients of DOS VMs: calls with selector:offset pointers go to DOS through a buffer in the client's DOS memory |
| `dosrun.c` | the DPMI host handing the machine to a DOS program with DPMI and bringing the desktop back (vendor API 320h/321h, an option, [DOSRUN.md](../DOSRUN.md)) |
| `p6emu.c` | the DPMI host's emulation of Pentium Pro instructions (CMOVcc, FCMOVcc, FCOMI) on older CPUs |
| `swap.c` | the swap file: made when first needed, its runs on the disk, slots, paging out by the clock in batches and back in on a fault ([SWAP.md](../SWAP.md)) |
| `cold.c` | the pages that a program's message had to read inside the system DLLs, brought back before it is handled again (vendor API 32Dh, [SWAP.md](../SWAP.md#when)) |
| `fmap.c` | pages of files: programs' images and views of file mappings read from their files (FAT drives, CDs) when first touched, segments, the vendor API's 306h-308h and 329h ([SWAP.md](../SWAP.md#pages-of-files)) |
| `dsound.c` | [DirectSound VxD's](../cleanroom/vxd-services.md#20-the-directsound-devices-services-for-sound-vxds) primary and [secondary buffers](../cleanroom/vxd-services.md#secondary-buffers) for WINMM (vendor API 41Dh), DMA mapping, position, playback and cleanup |
| `kdrv.c` | services for ring-3 drivers (vendor API 400h–405h, 40Ch–40Eh): clock, linear to physical address, IRQs with an acknowledge program (ports or memory-mapped registers) and a counter, device memory mapped uncached or write combining (PAT, else the variable MTRRs), the caching of physical ranges for VxDs, physically contiguous memory for bus masters |
| `pcspk.c` | the PC speaker (vendor API 406h–40Bh): samples by pulse width from IRQ 0's fast path in `isr.asm` (the PIT at the carrier, the kernel's timer every k-th tick, `vtd.c`), the clock checked against the RTC while they play, no carrier in [silence](../testing/sound.md#what-the-pc-speaker-costs), tones |
| `input.c` | the input queue for DirectInput and USER32 (vendor API 410h–415h): keys with their time from port 60h, the kernel's PS/2 mouse driver on IRQ 12, the game port read (port 201h); keys that a program or a USB keyboard types, through the 8042 |
| `vvga.c` | graphics in DOS windows: the virtual VGA, planar memory through an instruction emulator, the video BIOS in graphics modes, the picture for the window, full screen and back ([DOSGFX.md](../DOSGFX.md)) |
| `vmouse.c` | INT 33h for the programs in DOS windows: the text cursor, the event handler, positions from the window or the PS/2 driver ([MOUSE.md](../MOUSE.md)) |
| `ntk.c`, `ntkapi.h` | the kernel's side of the WDM layer ([WDM.md](../WDM.md)): devices with `DevLoader=*NTKERN`, loading `NTKERN.VXD` only for them, its IRQs and timer tick, vendor API 430h–438h for Win32 |
| `dioc.c` | `DeviceIoControl` from Win32 programs to VxDs ([cleanroom/dioc.md](../cleanroom/dioc.md)): opening a loaded VxD by name or loading a dynamic one from the image KERNEL32 read, the `W32_DEVICEIOCONTROL` message with its `DIOCParams` (vendor API 440h–443h) |
| `le.c` | LE (VxD) loader |
| `vmm.c`, `vmmint.h`, `vmmsvc.h`, `vxdcall.asm` | VMM services for VxDs, INT 20h dynamic links, service names for the log, PM API |
| `vmmpage.c` | Page reservation and commit (`_PageReserve`, `_PageCommitPhys`, `_LinPageLock`, `_CopyPageTable`), registration of [GART services](../cleanroom/gart.md#4-the-vmm-services) implemented in `gart.c`, registry path, string and debug services |
| `vmmev.c` | Global/VM/priority events and time-outs, run from IRQ 0; `vmmev_next` tells `vtd.c` when the first is due |
| `vmmfault.c` | fault, NMI and invalid page fault handlers of VxDs ([cleanroom/vxd-services.md](../cleanroom/vxd-services.md#24-handlers-v86-pages-time-slices-must-complete-sections)) |
| `vmmv86.c` | V86 pages for VxDs: who owns them, memory mapped there, pages filled in when touched (24.4) |
| `vmmsched.c` | time slice priorities, idle callbacks, must-complete sections (24.6) |
| `appy.c` | the SHELL device's application time and posted messages: the queue, the callbacks on a ring-0 stack of their own, `ShellExecute`, the error box and WM_DEVICECHANGE, and the requests to the message server (`w16/msgsrv16.c`); vendor API 470h–472h ([cleanroom/vxd-services.md](../cleanroom/vxd-services.md#21-application-time-and-posted-messages)) |
| `rminit.c` | real-mode initialisation of static VxDs: the 16-bit object run in V86 mode before Sys_Critical_Init, the loader services, reference data ([cleanroom/vxd-services.md](../cleanroom/vxd-services.md#22-static-loading-and-real-mode-initialisation)) |
| `vxdsys.c` | SHELL (17h), VWIN32 (2Ah), VTD (05h), VKD (0Dh), VMD (0Ch) and DDRAW (4Ah, write combining) services that display drivers' VxDs link to, VWIN32's waits and error box, DSOUND (357Eh) for sound VxDs with a DirectSound HAL; ring-0 event handles |
| `vpicd.c` (03h), `vdmad.c` (04h), `v86mmgr.c` (06h), `vdd.c` (0Ah), `vxdldr.c` (27h), `configmg.c` (33h, and MMDEVLDR 44Ah; device nodes for the PCI display adapters and the BIOS fixed disks, with their `HKLM\Enum` and `HKEY_DYN_DATA\Config Manager\Enum` keys) | VxDs built into the kernel; `vflat.h` and `vflatbank.h` are [VFlatD](../cleanroom/vdd.md#6-vflatd) for the GD5429's two windows and for a window that the driver switches |
| `cmnode.c`, `cmrange.c`, `cmint.h` | CONFIGMG's nodes at work: driver, resources, start, stop, removal, power states; range lists ([cleanroom/configmg.md](../cleanroom/configmg.md#7-nodes-at-work)) |
| `isapnp.c` | ISA Plug and Play cards: isolation, resource data, a node for each function ([cleanroom/isapnp.md](../cleanroom/isapnp.md)) |
| `perf.c` (48h), `vmcpd.c` (11h), `vpowerd.c` (26h) | performance counters (`HKEY_DYN_DATA\PerfStats`), coprocessor state and power handlers for VxDs ([cleanroom/vxd-services.md](../cleanroom/vxd-services.md#25-devices-next-to-the-vmm-that-sound-and-display-drivers-use)) |
| `ifsmgr.c`, `vcache.c`, `ifs.h`, `ifsfsd.h` | IFSMgr (40h) and VCACHE (48Bh) ([cleanroom/ifsmgr.md](../cleanroom/ifsmgr.md)): file system drivers register and mount the drives IOS has that the kernel's FAT layer does not serve; requests with parsed Unicode paths, API hooks, events, `IFSMgr_Ring0_FileIO`, the string and time services; the cache blocks FSDs keep their buffers in |
| `vcdfsd.c` | VCDFSD (41h) ([cleanroom/isofs.md](../cleanroom/isofs.md#windows-98s-cdfsvxd)): the data shared with Windows 98's CDFS.VXD and the mounts, INT 2Fh, control messages and DOS device driver calls passed on to it |
| `winexec.c` | Windows programs that DOS programs in DOS windows run (INT 21h AX=4B00h of a PE or NE file, `START.COM`): the VM waits while its window starts the program (INT 2Fh AX=D910h-D913h, [cleanroom/winexec.md](../cleanroom/winexec.md)) |
| `dosstd.c` | A DOS program that a Win32 process runs (vendor API 490h-493h, INT 2Fh AX=D919h-D91Bh): standard handles that are the process's files and pipes, the exit code ([testing/dos.md](../testing/dos.md#dos-programs-of-console-programs)) |
| `vmclip.c` | The clipboard of DOS programs (INT 2Fh AX=1700h-1709h): one copy for every DOS VM, which the DOS window shares with USER32's clipboard (INT 2Fh AX=D915h/D916h, [cleanroom/dosclip.md](../cleanroom/dosclip.md)) |
| `fatfsd.c` | [FAT through IOS](../cleanroom/fatfsd.md) on a selected second drive, with the FAT code and open-file nodes shared with KFS |
| `clock.c` | the files' clock: the RTC read once and counted on by `vtd_ms`, DOS and FAT time stamps, conversions between DOS times and FILETIMEs |
| `lfn.c` | long file names for DOS programs: INT 21h AX=71xxh on the kernel's FAT drives and FSDs' drives, the 8.3 open and change of directory through DOS with a stub ([cleanroom/lfn.md](../cleanroom/lfn.md)) |
| `fsdcall.c` | calls of file system drivers written for Windows 98 on a ring-0 stack of their own, so that others run while the driver waits ([cleanroom/ifsmgr.md](../cleanroom/ifsmgr.md#11-a-drivers-calls-on-a-stack-of-their-own)): the parked call, whose turn it is, callers that end, flushes of removable disks |
| `subst.c` | SUBST drives: the directory each letter stands for, put in front of paths for `kfs.c`, `ifsmgr.c` and `lfn.c`; the changes USER32 tells the programs ([cleanroom/subst.md](../cleanroom/subst.md)); vendor API 480h |
| `isofs.c` | the kernel's ISO 9660 and Joliet file system driver on IFSMgr's FSD interface, for CD-ROM drives served by IOS ([cleanroom/isofs.md](../cleanroom/isofs.md)): long names and 8.3 aliases, read only |
| `ios.c`, `ios.h`, `iosent.asm` | IOS (10h) ([cleanroom/ios.md](../cleanroom/ios.md)): loads Windows 98's port and layer drivers from `SYSTEM\IOSUBSYS`, registers them, keeps the DCBs and their calldown lists and passes I/O packets through them; the kernel's ATA disks are DCBs served from the block cache, the kernel's ATAPI CD-ROM drives CD-ROM DCBs with letters of their own, and a channel with a CD-ROM drive gets an IDE controller node for `ESDI_506.PDR` when that file is there |
| `dispdrv.c` | the installed display driver: its mini-VDD from the driver key, the `.DRV` for GDI32 and the marker of a start that did not finish ([cleanroom/vdd.md](../cleanroom/vdd.md#loading-the-installed-driver)) |
| `config.c`, `regapi.c` | SYSTEM.INI and the registry for VxDs; the SYSTEM.DAT/USER.DAT hives and the registry for Win32 |
| `com.c` | the serial port ([SERIAL.md](../SERIAL.md)): a 16550 UART on COM1-COM4 by IRQ, the kernel log and panics out of it, given up to a DOS program that touches it; vendor API 458h–45Dh |
| `usb.c`, `usb.h`, `uhci.c`, `ohci.c`, `usbhid.c`, `usbmsd.c`, `usbser.c`, `usbgate.c` | the USB stack ([USB.md](../USB.md)): UHCI and OHCI controllers (EHCI handed to its companions), polled from the timer, hubs, HID mice (into `input.c`) and keyboards (scan codes through the 8042), mass storage as disks of `kfsvol.c` (`DISK_USB0` and up), CDC-ACM, FTDI and CH340 serial adapters with the kernel log on the first one; vendor API 450h–455h; without a controller all but `usbgate.c`, which answers for it, is freed |
| `ata.c`, `fdc.c`, `bcache.c`, `fat.c`, `kfs.h`, `kio.c`, `kfs.c`, `kfsint.h`, `kfsvol.c`, `kfsdos.c`, `kfslock.c`, `kfsw32.c`, `kfsrange.c`, `mscdex.c` | the kernel's own disks ([cleanroom/disk.md](../cleanroom/disk.md)): the [diskette driver](../cleanroom/disk.md#11-diskettes), the IDE/ATA driver (PIO, DMA, LBA28/48, CHS, by IRQ 14/15) and ATAPI CD-ROM drives ([cleanroom/isofs.md](../cleanroom/isofs.md)), the shared disk cache with lazy writes, FAT12/16/32, reads and flushes that give their caller up while the drive works (`kio.c`), and the glue: open files and the operations on them (`kfs.c`; `kfsint.h` is what its parts share), the volumes, their drive letters, changed media and the start (`kfsvol.c`), DOS's redirector calls (INT 2Fh AH=11h) for the served drives in every VM (`kfsdos.c`), INT 13h/25h/26h from the cache and volume locks that hand a drive back to DOS (`kfslock.c`), MSCDEX's INT 2Fh calls for the CD-ROM drives (`mscdex.c`), and the Win32 file calls (`kfsw32.c`, vendor API 420h–42Fh) and locked byte ranges (`kfsrange.c`, 481h) |
| `pccard.c`, `pccard.h` | PC Card sockets behind an Intel 82365 or a compatible controller ([cleanroom/pccard.md](../cleanroom/pccard.md)): cards that come and go, their power and description, ports and an IRQ, and what a driver for a kind of card provides. The only driver is in `ata.c`: CompactFlash and other ATA cards as disks. Looked at from the timer |
| `pcivxd.c` (43h) | the PCI bus device's configuration space services for VxDs |
| `pci.c` | PCI configuration space (`pci_read`, `pci_write`, and `pci_next`, the functions of a bus one after the other) for the kernel's drivers: disks, USB, CONFIGMG, the WDM layer |
| `console.c`, `lib.c` | kernel log (port E9h in `/T` mode, a ring in memory: 32 KiB for the boot, 16 KiB once `klog.c` has its file; `panic`), a small libc and the text helpers the other files share (`str_add`, `file_base`, `hex_digit`, `snprintf`) |
| `byteq.h` | the ring of bytes that `com.c`, `usbser.c` and `input.c` keep |
| `apm.c`, `apmcall.asm` | the APM BIOS ([cleanroom/apm.md](../cleanroom/apm.md)): its 32-bit interface the loader connected, its events once a second from the timer, standby and suspend with the PICs, the PIT and the clocks set again on waking; vendor API 460h–463h |
| `gart.c` | AGP's GART ([cleanroom/gart.md](../cleanroom/gart.md)): the host bridge's GART miniport from the registry (`GARTMiniports`), loaded by NTKERN at boot when there is an AGP display adapter; the VMM's GART services on it; vendor API 464h–467h for DirectDraw's nonlocal heaps |
| `klog.c` | the kernel log in `C:\W98RW.LOG` on a kernel-managed IDE disk, made at start, written through the cache every 2 s and when the desktop ends, by polling on a panic ([Kernel log](../testing/boot.md#the-kernel-log)); vendor API 456h flushes it and the disk cache, 457h adds a program's trace line (`W98RW_TRACE=2`) |
| `dpmivideo.c` | a read-only page directory of the desktop for display drivers that ask their mini-VDD for it: only the shared buffers the mini-VDD locked are translated ([cleanroom/ati-base.md](../cleanroom/ati-base.md)) |

## Memory

The kernel is never paged out, so what it does not need costs every machine.
[`kernel.ld`](../../kernel/kernel.ld) lays it out in parts that live
differently long:

| Marked | What it is | Its memory |
|---|---|---|
| `INIT`, `INITBSS` ([`common/init.h`](../../common/init.h)) | code and zeroed data that only run until VM 1 starts | freed then (`mm_init_free` in `mm.c`) |
| the objects in `KERNEL_USB` ([`mk/kernel.mk`](../../mk/kernel.mk)) | the USB stack | freed too when no controller was found; the rest of the kernel gets at it through `usbgate.c` |
| `LAZY(group)` ([`types.h`](../../kernel/types.h)) | tables and buffers that many machines do not use, or not all of | each page at its first touch (`mm_lazy_fault`), at FF780000h. A frame is promised to it from the start, so the touch cannot fail. `V2P` does not work there; `mm_lin_to_phys` does |
| `COLD` | rarely called functions | stays, compiled for size and away from the busy code |

`tools/kerninit.py` checks each linked kernel: nothing that stays may call,
or keep the address of, something that is freed. The build stops otherwise and names
both sides. `tests/host/test_kerninit.py` tests the check.

All files are optimized together at the link (`-flto`): for size, and for
speed those in `KERNEL_HOT`. Assembly may call a C function
only if it is not `static`; one that the compiler alone calls is marked `USED`.
Interrupts, ports and CR0 are compiler barriers, as a caller in another file is no
longer one. For a kernel with all its functions in the symbols, build with
`make KERNEL_LTO=`.

`fat_lookup` remembers where the last 64 names are, or that they are not
there. Whatever adds or removes a name, or changes a FAT, calls
`names_forget` or `fat_walk_forget`.
