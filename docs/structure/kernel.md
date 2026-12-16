# kernel/

[System overview](../STRUCTURE.md) · [Kernel tests](tests.md#kernel-dos-and-drivers)

| File | What it does |
|---|---|
| `entry.asm`, `main.c` | entry from the loader, move to the upper half, initialisation order |
| `cpu.c`, `pic.c`, `isr.asm` | GDT, TSS with a full I/O permission map, IDT; PIC at 50h; interrupt stubs; a page fault of kernel code working for the DPMI client becomes the client's |
| `mm.c`, `heap.c` | physical pages and the count of those promised to committed pages (the swap file's free slots back promises past the free memory), page tables, page faults (demand-zero pages, pages in the swap file), the checks of a program's buffer (`mm_user_ok`, `mm_mapped_range`) and the pages kept in while the kernel uses them, kernel heap (_HeapAllocate) |
| `v86.c` | V86 monitor for VM 1: reflecting INT n and IRQs |
| `vm.c` | several VMs: memory, scheduler, shared DOS, screens, keyboard, DOS windows for the GUI (INT 2Fh AH=D9h) |
| `vpic.c`, `vtd.c`, `vdmad.c` | virtual PIC, timer and DMA for each VM |
| `xms.c` | XMS 3.0 |
| `ems.c` | EMS 4.0 (INT 67h) and upper memory blocks, one set per VM ([EMS.md](../EMS.md)) |
| `vcpi.c`, `vcpisw.asm` | VCPI 1.0 (INT 67h AH=DEh) for a DOS program that has the machine, and the trampoline for its mode switches ([VCPI.md](../VCPI.md)) |
| `sndarb.c` | the sound card for one user at a time: a DOS VM or WINMM (vendor API 418h–41Bh, [SOUNDARB.md](../SOUNDARB.md)) |
| `dpmi.c`, [`dpmi/`](../../kernel/dpmi/), `dpmi.h` | DPMI 0.9 host; process address spaces; the "W98RW" vendor entry (INT 2Fh AX=168Ah) with [function numbers by subsystem](../../common/vendor/) (W98RW extensions use `W98RW_*`, shared VMM registry services use `VMM_REG_*`); client threads and address spaces (vendor API 300h–31Fh); the tables of memory blocks, address spaces and threads grow on demand in the kernel heap (`host_grow`); the scheduler runs the ready thread of the highest priority when a quantum ends; a host of its own for every DOS VM's client (IOPL 0, virtual interrupt flag, IRQs from real mode, real-mode callbacks, [DOSRUN.md](../DOSRUN.md#dpmi-in-dos-windows)); `dpmi.h` is what the host's files share (the host's state `struct dpmi_host`, the selector and client-memory helpers) |
| `dpmi21.c` | the DPMI host's INT 21h translation for 16-bit clients of DOS VMs: calls with selector:offset pointers go to DOS through a buffer in the client's DOS memory |
| `dosrun.c` | the DPMI host handing the machine to a DOS program with DPMI and bringing the desktop back (vendor API 320h/321h, an option, [DOSRUN.md](../DOSRUN.md)) |
| `p6emu.c` | the DPMI host's emulation of Pentium Pro instructions (CMOVcc, FCMOVcc, FCOMI) on older CPUs |
| `swap.c` | the swap file: made when first needed, its runs on the disk, slots, paging out by the clock in batches and back in on a fault ([SWAP.md](../SWAP.md)) |
| `fmap.c` | pages of files: programs' images and views of file mappings read from their files when first touched, segments, the vendor API's 306h-308h ([SWAP.md](../SWAP.md#pages-of-files)) |
| `kdrv.c` | services for ring-3 drivers (vendor API 400h–405h, 40Ch–40Eh, 41Ch): clock, linear to physical address, IRQs with an acknowledge program (ports or memory-mapped registers) and a counter, device memory mapped uncached or write combining (PAT, else a variable MTRR), physically contiguous memory for bus masters, the audio commands of the kernel's CD-ROM drives for WINMM's `cdaudio` (41Ch) |
| `pcspk.c` | the PC speaker (vendor API 406h–40Bh): samples by pulse width from IRQ 0's fast path in `isr.asm` (the PIT at the carrier, the kernel's timer every k-th tick, `vtd.c`), the clock checked against the RTC while they play, tones |
| `input.c` | the input queue for DirectInput and USER32 (vendor API 410h–414h): keys with their time from port 60h, the kernel's PS/2 mouse driver on IRQ 12, the game port read (port 201h) |
| `vvga.c` | graphics in DOS windows: the virtual VGA, planar memory through an instruction emulator, the video BIOS in graphics modes, the picture for the window, full screen and back ([DOSGFX.md](../DOSGFX.md)) |
| `vmouse.c` | INT 33h for the programs in DOS windows: the text cursor, the event handler, positions from the window or the PS/2 driver ([MOUSE.md](../MOUSE.md)) |
| `ntk.c`, `ntkapi.h` | the kernel's side of the WDM layer ([WDM.md](../WDM.md)): devices with `DevLoader=*NTKERN`, loading `NTKERN.VXD` only for them, its IRQs and timer tick, vendor API 430h–438h for Win32 |
| `dioc.c` | `DeviceIoControl` from Win32 programs to VxDs ([cleanroom/dioc.md](../cleanroom/dioc.md)): opening a loaded VxD by name or loading a dynamic one from the image KERNEL32 read, the `W32_DEVICEIOCONTROL` message with its `DIOCParams` (vendor API 440h–443h) |
| `le.c` | LE (VxD) loader |
| `vmm.c`, `vmmint.h`, `vmmsvc.h`, `vxdcall.asm` | VMM services for VxDs, INT 20h dynamic links, service names for the log, PM API |
| `vmmpage.c` | Page reservation and commit (`_PageReserve`, `_PageCommitPhys`, `_LinPageLock`, `_CopyPageTable`), registration of [GART services](../cleanroom/gart.md#4-the-vmm-services) implemented in `gart.c`, registry path, string and debug services |
| `vmmev.c` | Global/VM/priority events and time-outs, run from IRQ 0 |
| `vxdsys.c` | SHELL (17h), VWIN32 (2Ah), VTD (05h), VKD (0Dh) and DDRAW (4Ah, write combining) services that display drivers' VxDs link to; ring-0 event handles |
| `vpicd.c` (03h), `vdmad.c` (04h), `v86mmgr.c` (06h), `vdd.c` (0Ah), `vxdldr.c` (27h), `configmg.c` (33h, and MMDEVLDR 44Ah; device nodes for the PCI display adapters and the BIOS fixed disks, with their `HKLM\Enum` and `HKEY_DYN_DATA\Config Manager\Enum` keys) | VxDs built into the kernel |
| `ifsmgr.c`, `vcache.c`, `ifs.h`, `ifsfsd.h` | IFSMgr (40h) and VCACHE (48Bh) ([cleanroom/ifsmgr.md](../cleanroom/ifsmgr.md)): file system drivers register and mount the drives IOS has that the kernel's FAT layer does not serve; requests with parsed Unicode paths, API hooks, events, `IFSMgr_Ring0_FileIO`, the string and time services; the cache blocks FSDs keep their buffers in; VCDFSD (41h) with its version only |
| `winexec.c` | Windows programs that DOS programs in DOS windows run (INT 21h AX=4B00h of a PE or NE file, `START.COM`): the VM waits while its window starts the program (INT 2Fh AX=D910h-D913h, [cleanroom/winexec.md](../cleanroom/winexec.md)) |
| `vmclip.c` | The clipboard of DOS programs (INT 2Fh AX=1700h-1709h): one copy for every DOS VM, which the DOS window shares with USER32's clipboard (INT 2Fh AX=D915h/D916h, [cleanroom/dosclip.md](../cleanroom/dosclip.md)) |
| `lfn.c` | long file names for DOS programs: INT 21h AX=71xxh on the kernel's FAT drives and FSDs' drives, the 8.3 open and change of directory through DOS with a stub ([cleanroom/lfn.md](../cleanroom/lfn.md)) |
| `isofs.c` | the kernel's ISO 9660 and Joliet file system driver on IFSMgr's FSD interface, for the kernel's own CD-ROM drives ([cleanroom/isofs.md](../cleanroom/isofs.md)): long names and 8.3 aliases, read only |
| `ios.c`, `ios.h`, `iosent.asm` | IOS (10h) ([cleanroom/ios.md](../cleanroom/ios.md)): loads Windows 98's port and layer drivers from `SYSTEM\IOSUBSYS`, registers them, keeps the DCBs and their calldown lists and passes I/O packets through them; the kernel's ATA disks are DCBs served from the block cache, the kernel's ATAPI CD-ROM drives CD-ROM DCBs with letters of their own, and a channel with a CD-ROM drive gets an IDE controller node for `ESDI_506.PDR` when that file is there |
| `config.c`, `regapi.c` | SYSTEM.INI and the registry for VxDs; the SYSTEM.DAT/USER.DAT hives and the registry for Win32 |
| `com.c` | the serial port ([SERIAL.md](../SERIAL.md)): a 16550 UART on COM1-COM4 by IRQ, the kernel log and panics out of it, given up to a DOS program that touches it; vendor API 458h–45Dh |
| `usb.c`, `usb.h`, `uhci.c`, `ohci.c`, `usbhid.c`, `usbmsd.c`, `usbser.c` | the USB stack ([USB.md](../USB.md)): UHCI and OHCI controllers (EHCI handed to its companions), polled from the timer, hubs, HID mice (into `input.c`) and keyboards (scan codes through the 8042), mass storage as disks of `kfs.c` (`DISK_USB0` and up), CDC-ACM, FTDI and CH340 serial adapters with the kernel log on the first one; vendor API 450h–455h |
| `ata.c`, `bcache.c`, `fat.c`, `kfs.c`, `kfs.h`, `kio.c` | the kernel's own disks ([cleanroom/disk.md](../cleanroom/disk.md)): the IDE/ATA driver (PIO, DMA, LBA28/48, CHS, by IRQ 14/15) and ATAPI CD-ROM drives ([cleanroom/isofs.md](../cleanroom/isofs.md)), the shared disk cache with lazy writes, FAT12/16/32, reads that give their caller up while the drive works (`kio.c`), and the glue: DOS's redirector calls (INT 2Fh AH=11h) for the served drives in every VM, INT 13h/25h/26h from the cache, volume locks that hand a drive back to DOS, MSCDEX's INT 2Fh calls for the CD-ROM drives, and the Win32 file calls (vendor API 420h–42Fh) |
| `pci.c` | PCI configuration space (`pci_read`, `pci_write`) for the kernel's drivers: disks, USB, CONFIGMG, the WDM layer |
| `console.c`, `lib.c` | kernel log (port E9h in `/T` mode, a ring in memory, `panic`), a small libc |
| `apm.c`, `apmcall.asm` | the APM BIOS ([cleanroom/apm.md](../cleanroom/apm.md)): its 32-bit interface the loader connected, its events once a second from the timer, standby and suspend with the PICs, the PIT and the clocks set again on waking; vendor API 460h–463h |
| `gart.c` | AGP's GART ([cleanroom/gart.md](../cleanroom/gart.md)): the host bridge's GART miniport from the registry (`GARTMiniports`), loaded by NTKERN at boot when there is an AGP display adapter; the VMM's GART services on it; vendor API 464h–467h for DirectDraw's nonlocal heaps |
| `klog.c` | the kernel log in `C:\W98RW.LOG` on a kernel-managed IDE disk, made at start, written through the cache every 2 s and when the desktop ends, by polling on a panic ([Kernel log](../testing/boot.md#the-kernel-log)) |
| `dpmivideo.c` | a read-only page directory of the desktop for display drivers that ask their mini-VDD for it: only the shared buffers the mini-VDD locked are translated ([cleanroom/ati-base.md](../cleanroom/ati-base.md)) |
