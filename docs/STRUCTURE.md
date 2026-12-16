# How the code is organised

A map of the repository: how the system boots, where each module lives,
how everything is built and tested. What is done and what is left:
[PLAN.md](PLAN.md). Running it by hand: [TESTING.md](TESTING.md). The
third-party programs that were run: [GAMES.md](GAMES.md).

## How it works

```
 DOS (FreeDOS)  ──  W98RW.COM [/T] [/H] [file.VXD ...]     loader/
                      │ checks the CPU, A20, EMM386/HIMEM,
                      │ reads W98RW.SYS, SYSTEM.DAT, USER.DAT
                      ▼
 kernel W98RW.SYS  (ring 0, 0xC0100000)                     kernel/
   ├─ VM 1: the same DOS in V86 (identity mapped)
   ├─ VM 2..8: DOS machines (NEWVM, DOS windows), each with a
   │           DPMI host of its own for a DOS/4GW or DJGPP program
   ├─ VxDs: our built-in ones + ones loaded from Windows 98 (LE)
   └─ DPMI host ── one 32-bit client in VM 1:
                      W32RUN.COM PROG.EXE                   w32/w32run.asm
                        └─ KERNEL32.DLL ── Win32 processes  w32/
                             USER32, GDI32, ADVAPI32, MSVCRT, W16HOST
                             SHELL.EXE, FM.EXE, CONTROL.EXE, ...
```

1. `W98RW.COM` (`loader/w98rw.asm`) starts from DOS, like `WIN.COM`: it
   detects the processor and the memory (INT 15h AX=E801h, with the
   hole some BIOSes leave at 15 MiB; `/H` pretends there is one),
   refuses to run under EMM386/JemmEx and HIMEM, turns on A20, reads the
   kernel and the registry hives, switches to protected mode and jumps to
   the kernel at 1 MiB. A small part stays resident: the stubs for calls
   from V86 and the V86MMGR buffer.
2. The kernel turns on paging, maps all physical memory at 0xC0000000 and
   continues DOS in VM 1 in V86 mode. Software interrupts and IRQs are
   reflected into the VM; XMS, DPMI, VxD calls and the kernel's own API
   (INT 2Fh) are handled in the kernel.
3. Win32 programs run inside one DPMI client, just as in Windows 9x they
   run inside the system VM. `W32RUN.COM` becomes that client and maps our
   `KERNEL32.DLL`; from there KERNEL32 loads the program, its DLLs and
   child processes itself.
4. Each Win32 process has its own address space; the system DLLs live
   once in a shared area with a shared heap. Each Win32 thread is a
   thread of the DPMI host with its own registers, FPU state and TEB.
   Threads are preempted on the timer (20 ms quantum), but only in
   program code: the system DLLs are never interrupted and need no locks.
   A thread that waits for a message or a kernel object (an event, a
   mutex, a semaphore, a thread or process) sleeps in the kernel; the
   thread that runs next is the ready one of the highest priority, and a
   higher-priority thread whose wait ends gets the CPU at the next timer
   tick. `timeBeginPeriod` and the multimedia timers make the timer tick
   faster, as on Windows 98 (vendor API 31Fh).
5. Disks: the kernel drives IDE disks itself, with its own cache and FAT
   file system. DOS programs in every VM reach those drives through
   DOS's redirector interface, Win32 programs straight through the
   kernel; CD-ROM drives too, with ISO 9660 through IFSMgr
   ([cleanroom/isofs.md](cleanroom/isofs.md)); floppies stay with DOS
   and the BIOS, unless a file system driver mounts them through IFSMgr
   ([cleanroom/ifsmgr.md](cleanroom/ifsmgr.md)).

### Address space

| Range | What is there |
|---|---|
| 00000000–0010FFFF | VM 1 (DOS): 1 MiB identity mapped + HMA. Its first page (00000000–00000FFF, the IVT and BIOS data) is shut to the Win32 programs as on Windows 98: a null pointer there is an access violation (`dpmi_null_*` in `kernel/dpmi.c`); code of the system DLLs and VM 1 itself still reach it (the kernel opens the page for one instruction) |
| 00400000–AFFFFFFF | memory of a Win32 process; each process has its own (DPMI, vendor API 300h–304h; committing memory 305h; threads 310h–315h, the registers of another thread 309h (GetThreadContext/SetThreadContext), exceptions 316h/317h, waiting for messages 318h/319h, handing the CPU to the receiver of a message and back 31Ah/31Bh, the scheduler's read-only hint page 31Ch, thread priorities 31Dh; INT 21h of 16-bit code to W16HOST 31Eh; the multimedia timers' resolution 31Fh); pages get memory on first touch: committed pages are sure to, reserved ones (stacks, heap arenas, `MEM_RESERVE`) while there is some |
| 6A000000, 6B000000, 6B400000, 6C000000 | DDRAW.DLL, DSOUND.DLL, DSDMO.DLL, D3DIM.DLL (in process memory, a copy for each process) |
| 72000000, 72800000 | D3DRM.DLL, D3DXOF.DLL (in process memory, a copy for each process) |
| 73000000, 73100000 | LZ32.DLL, CTL3D32.DLL (in process memory, a copy for each process) |
| 6D000000, 6D200000 | DINPUT.DLL, DINPUT8.DLL (in process memory, a copy for each process) |
| 6E000000, 6E100000, 6E200000, 6E300000 | DSETUP.DLL, DPLAYX.DLL, DPLAY.DLL, DPNET.DLL (in process memory) |
| 6F000000 | D3D8.DLL (in process memory, a copy for each process) |
| 6F800000 | D3D9.DLL (in process memory, a copy for each process) |
| 70000000, 70200000, 70400000, 70600000, 70800000, 70A00000, 70C00000 | MSVFW32.DLL, AVIFIL32.DLL, MSACM32.DLL, MCIAVI32.DLL, QUARTZ.DLL, MPGFILE.DLL, AMSTREAM.DLL (in process memory, a copy for each process) |
| 70E00000 | SHDOCVW.DLL (in process memory, a copy for each process) |
| 71000000, 71200000, 71400000, 71600000 | DMUSIC.DLL, DMSYNTH.DLL, DMIME.DLL, DMLOADER.DLL (in process memory, a copy for each process; 71800000–71E00000 kept for the other DirectMusic DLLs) |
| 78000000 | MSVCRT.DLL (in process memory) |
| 78100000 | CRTDLL.DLL (forwarders to MSVCRT.DLL) |
| B8000000–BFFFFFFF | shared area of the system DLLs, one copy for all processes. Shared heap and memory blocks from B8000000, the DLLs at the top. [VirtualAlloc with flag 08000000h](TESTING.md#shared-virtualalloc-on-windows-98) uses page-aligned blocks here (304h). VirtualQuery reads consecutive pages with the same commit state (322h), and the memory block an address lies in, here or in the process's memory (323h: EBX the address; EDX 1 and EBX/ECX the block's start and size, or EDX 0 and the free span up to the next block). ReadProcessMemory and WriteProcessMemory of another process copy between two address spaces in the kernel (324h). |
| BE000000–BE0A0000 | optional display and sound DLLs, bases 64 KiB apart |
| BF000000 | W98TTF.DLL |
| BF320000 | KSUSER.DLL |
| BF330000 | MPR.DLL |
| BF340000, BF350000, BF360000, BF370000 | OLEDLG.DLL, NTDLL.DLL, RPCRT4.DLL, IMM32.DLL |
| BF380000, BF390000, BF3A0000, BF3B0000 | OLEAUT32.DLL, CFGMGR32.DLL, SETUPAPI.DLL, SHLWAPI.DLL |
| BF3C0000, BF3D0000, BF3E0000, BF3F0000 | OLE32.DLL, WINSPOOL.DRV, VERSION.DLL, WSOCK32.DLL |
| BF400000 | SHELL32.DLL |
| BF480000 | COMDLG32.DLL |
| BF500000 | COMCTL32.DLL |
| BF600000 | WINMM.DLL |
| BF700000 | W16HOST.DLL |
| BF800000 | GDI32.DLL |
| BF900000 | USER32.DLL |
| BFE80000 | ADVAPI32.DLL |
| BFF70000 | KERNEL32.DLL (the W32RUN boot stack right below it) |
| C0000000– | all physical memory; the kernel from C0100000 |
| F0000000–FF7FFFFF | device memory mapped by the kernel (frame buffers) |

The bases are set in the `Makefile` (`--image-base`).

A DLL that does not fit at its base is relocated into process memory and
is no longer shared.

## Directories

| Path | What | Language, compiler |
|---|---|---|
| `loader/` | `W98RW.COM`, the loader started from DOS (`w98rw.asm`); `mbr.asm`, the boot record of the system disk | NASM |
| `kernel/` | `W98RW.SYS`, the kernel that replaces VMM32 | C + NASM, `i686-elf-gcc` |
| `common/` | shared by the kernel, Win32 and the host tools: `reg.c` registry tree and REGEDIT4 text, `creg.c` CREG hive files, `ini.c` INI files, `regstore.c` the registry for the tools (the live one or hive files), `joy.c` decoding the game port's timing, `joymap.c` the axes of each joystick type, scaling with the calibration, `lz4.c` LZ4 blocks (the desktop's image, the serial test link) | C |
| `w32/` | the Win32 layer: `W32RUN.COM` and the system DLLs | C, `i686-w64-mingw32-gcc` |
| `ntkern/` | the WDM layer ([WDM.md](WDM.md)): `vxd/` `NTKERN.VXD` (PE loader for ring 0), `ntoskrnl/` `NTOSKRNL.EXE` (Ke, Io, Ob, Mm, Rtl, registry, HAL code; `wine/iomgr.c` from Wine), `hal/` `HAL.DLL` (forwarders), `pci/` `PCI.DLL` (forwarders, for AGP GART miniports), `reactos/include/` stand-ins for two ReactOS headers, `reactos/patches/` our changes to the ReactOS sources, `portcls/` PortCls's MPU-401 and FM synthesizer miniports (ours, the FM engine is `w32/winmm/fm.c`); `KS.SYS`, `PORTCLS.SYS` and `DRMK.SYS` are built from ReactOS sources that `scripts/reactos.sh` fetches | C, NASM; `NTKERN.VXD` with `i686-elf-gcc`, the PE modules with `i686-w64-mingw32-gcc` and the DDK headers |
| `w16/` | `W16HOST.DLL`: Win16 host for native 16-bit display and sound drivers and for the 16-bit DLLs of Win32 programs | C + GAS |
| `shell/` | `SHELL.EXE` (`shell.c`, `shell.rc`) and `SHELL.INI` | C (MinGW) |
| `apps/` | `fm/` `FM.EXE` and `FM.INI`; `dosprmpt/` `DOSPRMPT.EXE/.DLL`; `w98agent/` `W98AGENT.EXE`, the serial test agent, and `W98AGENT.INF` ([W98LINK.md](W98LINK.md)) | C (MinGW) |
| `tools/` | system utilities: `control/` `CONTROL.EXE` (`control.c` the window, its pages, the Device Manager and a device's properties sheet; `settings.c` settings in the registry and the device list), `drvinst/` `DRVINST.EXE` (`inf.c` INF parser, `install.c` installer, `dosedit.c` AUTOEXEC.BAT/CONFIG.SYS/INI-field edits, `inf/` win98rw's own `KS.INF`, `WDMAUDIO.INF` and other system INFs drivers include, `szdd.c` expands `COMPRESS.EXE` files, `match.c` driver pack index and ranking, `hwscan.c` PCI and PnP BIOS devices, `dirlist.c`, `main.c` command line; also built for the host; [DRIVERPACK.md](DRIVERPACK.md)), `newvm/` `NEWVM.COM`, `w98sync/` `W98SYNC.EXE`, the DOS loader that takes changed files over the serial port before the kernel starts (Open Watcom, [W98LINK.md](W98LINK.md#updating-the-disk)), `w98link/` `w98link.exe`, the other computer's end of the serial test link (C#, `build.cmd`, [W98LINK.md](W98LINK.md)), `dosmouse/` `DOSMOUSE.COM` (INT 33h on the BIOS, for DOS programs without the desktop, [VCPI.md](VCPI.md#the-mouse)), `start/` `START.COM` (starts a Windows program or document from a DOS window, `/W` waits, [cleanroom/winexec.md](cleanroom/winexec.md)), `w32probe/` `W32PROBE.EXE` (measurements), `diskbg/` `DISKBG.EXE` (what a program keeps of the CPU while the disk cache is written back, [BENCH.md](BENCH.md#the-disk-by-interrupt)), `nlprobe/` `NLPROBE.EXE` (DirectDraw's local and nonlocal video memory and the ATI drivers' GART values, Windows 98 and win98rw, [TESTING.md](TESTING.md#agp-gart-on-86box)), `dxlog/` the DirectX call logger (`gen.py` makes its wrappers from the headers, `summary.py` counts a log by DirectDraw feature). Build tools: `bench/bench.py` measurement table, `qprof/` profiler for QEMU (`qprof.c` plugin, `qprof.py` report), `mkreg/` hives from a .REG file, `mkvxd.py` ELF to LE, `xdkgen.py` expands ReactOS's header templates, `spec2def.py` export tables from ReactOS `.spec` files, `mkres.py` generates GUITEST's icon and bitmap, `mkcp.py` code page tables, `mkfon.py` .FON fonts, `drvsurvey.py` driver pack compatibility survey ([DRIVERPACK-SURVEY.md](DRIVERPACK-SURVEY.md)), `apigap.py` our DLLs' exports against a local Windows 98's and against what programs import ([TESTING.md](TESTING.md#api-gaps)), `w32stubs.py` writes `w32/kernel32/stubtab.c` for the loader's soft stubs, `winelate.py` the late-bound imports of Wine's system DLL tests ([directx/winetest.md](directx/winetest.md#the-system-dlls-tests)), `mkntdef.py` the export table of `NTOSKRNL.EXE`, `bdfsubset.py` cuts the BDF fonts to our code pages | C, NASM, Python |
| `tests/` | DOS and Win32 test programs, `TESTVXD.VXD`, host tests (`host/`), test INFs and driver pack fixtures (`drivers/`), registry; `wdm/`: the test WDM drivers `TESTWDM.SYS` and `AC97WDM.SYS` with their INFs; `wine/`: the runner and build support for Wine's conformance tests (`late.c`, `late.lst`, `tree.h`: the system DLLs' tests built in Wine's tree) | NASM, C, C++ |
| `icons/` | the system's icons (`.ico`, 32x32 and 16x16 in 16 and 256 colours), mouse pointers (`cursors/`, `.cur`/`.ani`) and COMCTL32 toolbar strips (`toolbars/`, `.bmp`), resources of USER32, SHELL32, COMCTL32 and our programs, see [../icons/README.md](../icons/README.md) | ICO, CUR, BMP |
| `fonts/` | sources of the screen fonts (Terminus Font, SIL OFL 1.1), see [NLS.md](NLS.md) | BDF |
| `scripts/` | toolchain, QEMU, FreeDOS, the disk images (`mkimages.sh`, `mksystem.sh`), running tests, measurements and the profiler (`qprof.sh`), the test videos (`mkvideo.sh`, needs FFmpeg, run by hand) | bash, Python |
| `dev-scripts/` | developer tools outside the build and CI, e.g. `nfs2bench/` (Need for Speed II SE speed of a branch, [README](../dev-scripts/nfs2bench/README.md)), `ddcost/` (cost of DirectDraw polling calls, [README](../dev-scripts/ddcost/README.md)) | bash, Python, C |
| `86box/` | 86Box profiles for the main laptops | cfg |
| `docs/` | documentation, see [README.md](README.md) | |
| `LICENSES/` | license texts of third-party code other than GPL-2.0 (see [../THIRD_PARTY.md](../THIRD_PARTY.md)) | |

### kernel/

| File | What it does |
|---|---|
| `entry.asm`, `main.c` | entry from the loader, move to the upper half, initialisation order |
| `cpu.c`, `pic.c`, `isr.asm` | GDT, TSS with a full I/O permission map, IDT; PIC at 50h; interrupt stubs; a page fault of kernel code working for the DPMI client becomes the client's |
| `mm.c`, `heap.c` | physical pages and the count of those promised to committed pages (the swap file's free slots back promises past the free memory), page tables, page faults (demand-zero pages, pages in the swap file), the checks of a program's buffer (`mm_user_ok`, `mm_mapped_range`) and the pages kept in while the kernel uses them, kernel heap (_HeapAllocate) |
| `v86.c` | V86 monitor for VM 1: reflecting INT n and IRQs |
| `vm.c` | several VMs: memory, scheduler, shared DOS, screens, keyboard, DOS windows for the GUI (INT 2Fh AH=D9h) |
| `vpic.c`, `vtd.c`, `vdmad.c` | virtual PIC, timer and DMA for each VM |
| `xms.c` | XMS 3.0 |
| `ems.c` | EMS 4.0 (INT 67h) and upper memory blocks, one set per VM ([EMS.md](EMS.md)) |
| `vcpi.c`, `vcpisw.asm` | VCPI 1.0 (INT 67h AH=DEh) for a DOS program that has the machine, and the trampoline for its mode switches ([VCPI.md](VCPI.md)) |
| `sndarb.c` | the sound card for one user at a time: a DOS VM or WINMM (vendor API 418h–41Bh, [SOUNDARB.md](SOUNDARB.md)) |
| `dpmi.c`, `dpmi.h` | DPMI 0.9 host; process address spaces; the "W98RW" vendor entry (INT 2Fh AX=168Ah); client threads and address spaces (vendor API 300h–31Fh); the tables of memory blocks, address spaces and threads grow on demand in the kernel heap (`host_grow`); the scheduler runs the ready thread of the highest priority when a quantum ends; a host of its own for every DOS VM's client (IOPL 0, virtual interrupt flag, IRQs from real mode, real-mode callbacks, [DOSRUN.md](DOSRUN.md#dpmi-in-dos-windows)); `dpmi.h` is what the host's files share (the host's state `struct dpmi_host`, the selector and client-memory helpers) |
| `dpmi21.c` | the DPMI host's INT 21h translation for 16-bit clients of DOS VMs: calls with selector:offset pointers go to DOS through a buffer in the client's DOS memory |
| `dosrun.c` | the DPMI host handing the machine to a DOS program with DPMI and bringing the desktop back (vendor API 320h/321h, an option, [DOSRUN.md](DOSRUN.md)) |
| `p6emu.c` | the DPMI host's emulation of Pentium Pro instructions (CMOVcc, FCMOVcc, FCOMI) on older CPUs |
| `swap.c` | the swap file: made when first needed, its runs on the disk, slots, paging out by the clock in batches and back in on a fault ([SWAP.md](SWAP.md)) |
| `fmap.c` | pages of files: programs' images and views of file mappings read from their files when first touched, segments, the vendor API's 306h-308h ([SWAP.md](SWAP.md#pages-of-files)) |
| `kdrv.c` | services for ring-3 drivers (vendor API 400h–405h, 40Ch–40Eh, 41Ch): clock, linear to physical address, IRQs with an acknowledge program (ports or memory-mapped registers) and a counter, device memory mapped uncached or write combining (PAT, else a variable MTRR), physically contiguous memory for bus masters, the audio commands of the kernel's CD-ROM drives for WINMM's `cdaudio` (41Ch) |
| `pcspk.c` | the PC speaker (vendor API 406h–40Bh): samples by pulse width from IRQ 0's fast path in `isr.asm` (the PIT at the carrier, the kernel's timer every k-th tick, `vtd.c`), the clock checked against the RTC while they play, tones |
| `input.c` | the input queue for DirectInput and USER32 (vendor API 410h–414h): keys with their time from port 60h, the kernel's PS/2 mouse driver on IRQ 12, the game port read (port 201h) |
| `vvga.c` | graphics in DOS windows: the virtual VGA, planar memory through an instruction emulator, the video BIOS in graphics modes, the picture for the window, full screen and back ([DOSGFX.md](DOSGFX.md)) |
| `vmouse.c` | INT 33h for the programs in DOS windows: the text cursor, the event handler, positions from the window or the PS/2 driver ([MOUSE.md](MOUSE.md)) |
| `ntk.c`, `ntkapi.h` | the kernel's side of the WDM layer ([WDM.md](WDM.md)): devices with `DevLoader=*NTKERN`, loading `NTKERN.VXD` only for them, its IRQs and timer tick, vendor API 430h–438h for Win32 |
| `dioc.c` | `DeviceIoControl` from Win32 programs to VxDs ([cleanroom/dioc.md](cleanroom/dioc.md)): opening a loaded VxD by name or loading a dynamic one from the image KERNEL32 read, the `W32_DEVICEIOCONTROL` message with its `DIOCParams` (vendor API 440h–443h) |
| `le.c` | LE (VxD) loader |
| `vmm.c`, `vmmint.h`, `vmmsvc.h`, `vxdcall.asm` | VMM services for VxDs, INT 20h dynamic links, service names for the log, PM API |
| `vmmpage.c` | Page reservation and commit (`_PageReserve`, `_PageCommitPhys`, `_LinPageLock`, `_CopyPageTable`), AGP GART stubs, registry path, string and debug services |
| `vmmev.c` | Global/VM/priority events and time-outs, run from IRQ 0 |
| `vxdsys.c` | SHELL (17h), VWIN32 (2Ah), VTD (05h), VKD (0Dh) and DDRAW (4Ah, write combining) services that display drivers' VxDs link to; ring-0 event handles |
| `vpicd.c` (03h), `vdmad.c` (04h), `v86mmgr.c` (06h), `vdd.c` (0Ah), `vxdldr.c` (27h), `configmg.c` (33h, and MMDEVLDR 44Ah; device nodes for the PCI display adapters and the BIOS fixed disks, with their `HKLM\Enum` and `HKEY_DYN_DATA\Config Manager\Enum` keys) | VxDs built into the kernel |
| `ifsmgr.c`, `vcache.c`, `ifs.h`, `ifsfsd.h` | IFSMgr (40h) and VCACHE (48Bh) ([cleanroom/ifsmgr.md](cleanroom/ifsmgr.md)): file system drivers register and mount the drives IOS has that the kernel's FAT layer does not serve; requests with parsed Unicode paths, API hooks, events, `IFSMgr_Ring0_FileIO`, the string and time services; the cache blocks FSDs keep their buffers in; VCDFSD (41h) with its version only |
| `winexec.c` | Windows programs that DOS programs in DOS windows run (INT 21h AX=4B00h of a PE or NE file, `START.COM`): the VM waits while its window starts the program (INT 2Fh AX=D910h-D913h, [cleanroom/winexec.md](cleanroom/winexec.md)) |
| `vmclip.c` | The clipboard of DOS programs (INT 2Fh AX=1700h-1709h): one copy for every DOS VM, which the DOS window shares with USER32's clipboard (INT 2Fh AX=D915h/D916h, [cleanroom/dosclip.md](cleanroom/dosclip.md)) |
| `lfn.c` | long file names for DOS programs: INT 21h AX=71xxh on the kernel's FAT drives and FSDs' drives, the 8.3 open and change of directory through DOS with a stub ([cleanroom/lfn.md](cleanroom/lfn.md)) |
| `isofs.c` | the kernel's ISO 9660 and Joliet file system driver on IFSMgr's FSD interface, for the kernel's own CD-ROM drives ([cleanroom/isofs.md](cleanroom/isofs.md)): long names and 8.3 aliases, read only |
| `ios.c`, `ios.h`, `iosent.asm` | IOS (10h) ([cleanroom/ios.md](cleanroom/ios.md)): loads Windows 98's port and layer drivers from `SYSTEM\IOSUBSYS`, registers them, keeps the DCBs and their calldown lists and passes I/O packets through them; the kernel's ATA disks are DCBs served from the block cache, the kernel's ATAPI CD-ROM drives CD-ROM DCBs with letters of their own, and a channel with a CD-ROM drive gets an IDE controller node for `ESDI_506.PDR` when that file is there |
| `config.c`, `regapi.c` | SYSTEM.INI and the registry for VxDs; the SYSTEM.DAT/USER.DAT hives and the registry for Win32 |
| `com.c` | the serial port ([SERIAL.md](SERIAL.md)): a 16550 UART on COM1-COM4 by IRQ, the kernel log and panics out of it, given up to a DOS program that touches it; vendor API 458h–45Dh |
| `usb.c`, `usb.h`, `uhci.c`, `ohci.c`, `usbhid.c`, `usbmsd.c`, `usbser.c` | the USB stack ([USB.md](USB.md)): UHCI and OHCI controllers (EHCI handed to its companions), polled from the timer, hubs, HID mice (into `input.c`) and keyboards (scan codes through the 8042), mass storage as disks of `kfs.c` (`DISK_USB0` and up), CDC-ACM, FTDI and CH340 serial adapters with the kernel log on the first one; vendor API 450h–455h |
| `ata.c`, `bcache.c`, `fat.c`, `kfs.c`, `kfs.h`, `kio.c` | the kernel's own disks ([cleanroom/disk.md](cleanroom/disk.md)): the IDE/ATA driver (PIO, DMA, LBA28/48, CHS, by IRQ 14/15) and ATAPI CD-ROM drives ([cleanroom/isofs.md](cleanroom/isofs.md)), the shared disk cache with lazy writes, FAT12/16/32, reads that give their caller up while the drive works (`kio.c`), and the glue: DOS's redirector calls (INT 2Fh AH=11h) for the served drives in every VM, INT 13h/25h/26h from the cache, volume locks that hand a drive back to DOS, MSCDEX's INT 2Fh calls for the CD-ROM drives, and the Win32 file calls (vendor API 420h–42Fh) |
| `pci.c` | PCI configuration space (`pci_read`, `pci_write`) for the kernel's drivers: disks, USB, CONFIGMG, the WDM layer |
| `console.c`, `lib.c` | kernel log (port E9h in `/T` mode, a ring in memory, `panic`), a small libc |
| `apm.c`, `apmcall.asm` | the APM BIOS ([cleanroom/apm.md](cleanroom/apm.md)): its 32-bit interface the loader connected, its events once a second from the timer, standby and suspend with the PICs, the PIT and the clocks set again on waking; vendor API 460h–463h |
| `gart.c` | AGP's GART ([cleanroom/gart.md](cleanroom/gart.md)): the host bridge's GART miniport from the registry (`GARTMiniports`), loaded by NTKERN at boot when there is an AGP display adapter; the VMM's GART services on it; vendor API 464h–467h for DirectDraw's nonlocal heaps |
| `klog.c` | the kernel log in `C:\W98RW.LOG` on a kernel-managed IDE disk, made at start, written through the cache every 2 s and when the desktop ends, by polling on a panic ([TESTING.md](TESTING.md#the-kernel-log)) |
| `dpmivideo.c` | a read-only page directory of the desktop for display drivers that ask their mini-VDD for it: only the shared buffers the mini-VDD locked are translated ([cleanroom/ati-base.md](cleanroom/ati-base.md)) |

### w32/

| Directory | Result | What is inside |
|---|---|---|
| `w32run.asm` | `W32RUN.COM` | becomes a 32-bit DPMI client, maps KERNEL32 |
| `kernel32/` | `KERNEL32.DLL` | `k32.c` entry and DOS/DPMI calls, the current directory of each process; `pe.c` PE loader (a failed load is undone, `FreeLibrary` unloads), with the copies of programs that are started again; `proc.c` processes, switching and waiting; `thread.c` threads and synchronisation objects; `exc.c` structured exceptions; `debug.c` the debugging API (debug events, `WaitForDebugEvent`, `DebugActiveProcess`, the just-in-time debugger of WIN.INI); `api.c` the core (the handle table, modules, environment, errors, version, strings, the start of a program); `file.c` open files (straight to the kernel on its own disks, through DOS elsewhere; the 16-bit file calls, copying); `path.c` what is done to a name (delete, move, attributes, directories, drives, volume information, FindFirstFile, temporary names, SearchPath); `device.c` devices behind file handles (WDM drivers, VxDs, DeviceIoControl); `mem.c` VirtualAlloc, VirtualQuery, heaps, global and local memory; `mapping.c` file mappings; `pipe.c` anonymous pipes (CreatePipe, PeekNamedPipe: ring buffers in shared memory, the ends are handles that child processes inherit as their standard handles); `start.c` CreateProcess, WinExec, DOS programs and their shortcuts; `toolhelp.c` Toolhelp32 snapshots; `time.c` the clock and time conversions; `atom.c` global and local atoms; `format.c` number, currency, date and calendar formats; `comm.c` serial port strings (there are no ports); `compat.c` small calls without a subject of their own (MulDiv, wide-character calls, speaker); `fmtmsg.c` FormatMessage (inserts with printf formats, message tables, line widths); `k32.h` what the files share (`LOCALCALL` marks a helper several files use: register arguments, as the compiler gives a file-local function); `stubtab.c` the argument sizes of the Win32 functions we do not export yet, made by `tools/w32stubs.py`: an import of one binds to a stub that fails the call as Windows 98's own stubs do; `lfn.c` long file names on the drives DOS serves (read from the directory entries through INT 21h 7305h: a long path becomes its short one for DOS, FindFirstFile returns the long names; on the kernel's own drives the kernel's FAT does long names itself); `console.c` console; `res.c` resources; `profile.c` INI (the file used last stays in memory); `dosvm.c` DOS windows (`W98RW_*`), with `dosvm.asm` the real-mode stub that starts a DOS VM and gives W32RUN's memory back in it; `nls.c` code pages and locales; `thunk16.c` flat thunks to 16-bit DLLs (`QT_Thunk`, ordinals 35-37 in `kernel32.def`) through W16HOST |
| `msvcrt/` | `MSVCRT.DLL` | `crt.c` startup, memory, strings, maths; `stdio.c` descriptors, FILE, printf/scanf; `eh.c` Visual C++ structured exception support (`_except_handler3`, operator new/delete); `cxx.c` C++ exceptions (`__CxxFrameHandler`, `_CxxThrowException`, try/catch matching and unwinding, `_setjmp3`/`longjmp`, RTTI `__RTDynamicCast`, `std::exception`); `more.c` multibyte, locale, time and wide-string calls that MFC 4.2 and the Visual C++ 6 runtime need; `more98.c`, `wide98.c` and `cxx98.c` the rest of Windows 98's `MSVCRT.DLL` (finding files, drives, spawn/exec/system, conio, time zones, number conversions, extra math, the _w calls through the ANSI ones, `bad_cast`/`bad_typeid`, `type_info` names, `__unDName`), so every export it has is there |
| `crtdll/` | `CRTDLL.DLL` | the C library name of Windows 95/98 programs from early Visual C++: `crtdll.def` forwards every export to `MSVCRT.DLL` |
| `gdi32/` | `GDI32.DLL` | `disp.c` screen (VBE/VGA); `ddi.c` VBE mode list and mode switching for DirectDraw (`W98RW_Disp*`, `w32/lib/w98disp.h`); `drv.c` a Windows 98 display driver as the screen (`W98RW_DISPLAY`, through W16HOST); `accel.c` our chip drivers' 2D accelerator, shared with DDRAW (`W98RW_DispAccel`, [directx/hal.md](directx/hal.md)), `cirrus.c` the Cirrus Logic blitter and display start, `radeon.c` the 2D engine of the Radeon R100 family (Radeon 7000, Mobility M6/M7), `mach64.c` that of the Mach64 GT family (Rage Pro, Rage LT Pro, Rage XL, Rage Mobility M1), `ct.c` the BitBLT engine of the C&T HiQV chips (65550, 69000), `neomagic.c` that of the NeoMagic MagicMedia chips (NM2200); `obj.c` objects and DCs; `draw.c` drawing (in the mapping mode's logical units), text and BitBlt, polygons in the fill mode, flood fill; `pen.c` how pens draw lines (styles, wide pens) and how polygons are filled, as Windows 98 does ([cleanroom/pens.md](cleanroom/pens.md)); `curve.c` arcs, pies, chords, rounded rectangles, AngleArc, Bezier curves and paths (BeginPath ... StrokePath, FillPath, WidenPath, PathToRegion); `meta.c` enhanced (EMF) and Windows (WMF) metafiles: a metafile DC records what the drawing and attribute calls were asked (the `MF` hooks in `gdi.h`), playback, files, EMF and WMF converted into each other; `font.c` bitmap fonts from .FON and the font mapper; `ttf.c` TrueType fonts (names, metrics, matching, glyph cache, outlines; glyphs from `W98TTF.DLL`); `dib.c` DIBs; `compat.c` polygon regions, region data, SetTextJustification, printing calls that find nothing; `misc98.c` more of Windows 98's exports (character sets, character placement, object enumeration, LineDDA, PolyTextOut) |
| `user32/` | `USER32.DLL` | `wnd.c` windows, activation and Windows 98's foreground lock (a background process does not take the active window: `may_take_foreground`); `msg.c` queue, input, timers; `ctl.c` buttons, statics, dialogs, MessageBox; `edit.c`, `list.c`, `combo.c`, `scroll.c`, `menu.c`; `dlg.c` dialog templates; `res.c` resources; `draw.c` colours, metrics, text, clipboard; `hook.c` accelerators, hooks (WH_CBT among them, which MFC needs to create its windows), window regions; `mdi.c` the multiple document interface (MDICLIENT, DefFrameProc, DefMDIChildProc); `kbd.c` keyboard layouts; `display.c` EnumDisplaySettings and ChangeDisplaySettings; `lang.c` USER's own words in English and Russian; `fault.c` the "illegal operation" box; `taskman.c` Close Program (Ctrl+Alt+Del); `sizemove.c` moving and sizing windows (`SC_MOVE`, `SC_SIZE`: the modal loop, the outline, `SPI_GETDRAGFULLWINDOWS`); `power.c` `WM_POWERBROADCAST`, standby and suspend from the kernel's APM events ([cleanroom/apm.md](cleanroom/apm.md)); `dde.c` the DDE messages (packed parameters, the copies a message takes to another process) and `ddeml.c` DDEML over them, clients and servers ([cleanroom/dde.md](cleanroom/dde.md)); `misc98.c` more of Windows 98's exports (`wsprintfW`, `MessageBoxW`, `SendInput`, window information and arrangement, directory lists in list and combo boxes) |
| `ddraw/` | `DDRAW.DLL` | DirectDraw ([directx/ddraw.md](directx/ddraw.md)): `main.c` exports; `ddraw.c` IDirectDraw 1–7; `surface.c` surfaces 1–7; `palette.c`, `clipper.c`; `hel.c` the software driver in DDHAL form; `native.c` a display driver's own HAL over the HEL; `agp.c` the driver's nonlocal (AGP) heap through the kernel's GART ([cleanroom/gart.md](cleanroom/gart.md#7-directdraw-nonlocal-heaps)); `hal.c` the chip driver (the HEL's table with GDI32's accelerator, [directx/hal.md](directx/hal.md)); `overlay.c` overlay surfaces; `blt.c` 486/Pentium/MMX/SSE blitters |
| `advapi32/` | `ADVAPI32.DLL` | Reg*A through the kernel registry; writes the changed hives two seconds after the last change (ten after the first at most), when a program ends and on RegFlushKey |
| `winmm/` | `WINMM.DLL` | `core.c` card pump, timers, stubs, the callback thread (a `CALLBACK_FUNCTION` callback runs on a WINMM thread of the program, as on Windows, not on the thread that the pump happens to run on: Miles suspends the program's main thread from its callback; the same thread fires the program's timers when they are due, also while its other threads only compute, and the timer resolution goes to the kernel); `card.c` driver selection, ring buffer, ISA DMA, PCI; `sb.c` Sound Blaster, ESS, DS-XG in SB Pro mode; `wss.c` WSS codecs and OPL3-SA; `ac97.c` AC'97; `drv16.c` a card's own 16-bit Windows 98 driver through W16HOST ([cleanroom/mmsystem-drivers.md](cleanroom/mmsystem-drivers.md)); `wdm.c` a WDM sound driver through kernel streaming (pins, overlapped stream reads and writes, the mixer on the topology filter's nodes, midiOut on a MIDI pin, [WDM.md](WDM.md#winmm-on-a-wdm-sound-driver)); `spk.c` the PC speaker (samples through the kernel, one-note MIDI); `wave.c` waveOut with format and rate conversion, other formats handed to the wave mapper in MSACM32; `wavein.c` waveIn; `mixer.c`, with the auxiliary devices for the CD and line volumes; `midi.c` midiOut on FM, MPU-401 and the speaker; `fm.c` FM synthesis on OPL2/OPL3; `mstream.c` MIDI streams; `mciseq.c` MCI commands and strings, the sequencer (.MID) and waveaudio (.WAV); `mcicda.c` the `cdaudio` device (the drive's table of contents and plays through the kernel, vendor API 41Ch; a silent play where the drive has no audio); `mcidrv.c` devices of MCI drivers, command strings handed to them (`mcistr.h`), `MCI_BREAK` and the yield procedure that ends a `wait` on the break key (`mciDriverYield`); `driver.c` installable drivers (OpenDriver); `sound.c` PlaySound and mmio; `sndapi.c` the card for DSOUND (`W98RW_Snd*`); `joy.c` the joystick API on the game port |
| `d3dim/` | `D3DIM.DLL` | Direct3D 3–7 ([directx/d3d.md](directx/d3d.md)), loaded by DDRAW, 6C000000h: `main.c` link to DDRAW, x87 maths; `d3d.c` IDirect3D 1–7, enumeration; `device.c` devices 1–7, states; `objects.c` materials, lights, viewports, vertex buffers; `texture.c` textures and handles; `exec.c` execute buffers; `geom.c` transformation, lighting, clipping; `pipe.c` DP2 commands; `rast/` software rasterizer (`sw.c` driver and DP2 parsing, `tri.c` triangles, `tex.c` textures, `span.c` pixel loops) |
| `d3dc/` | (linked into `D3D8.DLL` and `D3D9.DLL`) | the core of Direct3D 8 and 9 ([directx/d3d8.md](directx/d3d8.md)): `d3dc.h` its interface; `dc.c` device state in D3D9 numbering, state blocks, draw paths, clipping and batching of shader output; `decl.c` formats, vertex declarations and FVF; `vs.c` vertex shader 1.x/2.x parser and x87 interpreter; `be7.c` the back end on DirectDraw 7 and `IDirect3DDevice7` (the only file with the DX7 headers) |
| `d3d8/` | `D3D8.DLL` | Direct3D 8 ([directx/d3d8.md](directx/d3d8.md)), 6F000000h: `d3d8.c` `Direct3DCreate8`, IDirect3D8, caps; `dev8.c` IDirect3DDevice8, declarations and shader handles; `res8.c` surfaces, textures, buffers, swap chains, private data |
| `d3d9/` | `D3D9.DLL` | Direct3D 9 ([directx/d3d8.md](directx/d3d8.md)), 6F800000h: `d3d9.c` `Direct3DCreate9`, IDirect3D9, caps; `dev9.c` IDirect3DDevice9; `res9.c` surfaces, textures (with generated mipmaps), buffers, swap chains; `obj9.c` vertex declarations, vertex shaders, state blocks, queries |
| `dm/` | `DMUSIC.DLL`, `DMSYNTH.DLL`, `DMIME.DLL`, `DMLOADER.DLL` | DirectMusic ([directx/dmusic.md](directx/dmusic.md)): `dmcom.c` COM, RIFF and strings shared by all four, `stream.c` file and memory streams; DMUSIC: `dmusic.c` IDirectMusic8, buffers, default port, `port.c` synthesizer and WINMM MIDI ports, `dls.c` DLS collections and download buffers; DMSYNTH: `synth.c` IDirectMusicSynth8 and the DirectSound sink, `syneng.c` voices, envelopes, LFO, mixing, `syndl.c` downloads, `syngm.c` the built-in GM set, `syntab.c` tables; DMIME: `perf.c` performance, message queue, tempo map, output, audiopaths, `seg.c` segments and segment states, `track.c` sequence, tempo, time signature and sysex tracks, `smf.c` standard MIDI files, `graph.c` tool graphs; DMLOADER: `loader.c` |
| `dsound/` | `DSOUND.DLL` | `ds.c` COM objects (device, buffers, 3D, notifications, IKsPropertySet); `capture.c` capture and full duplex on waveIn; `mix.c` software mixer; `mixk.c` and `mixmmx.c` its integer and MMX kernels; `fx.c` DirectSound 8 effects on buffers (`SetFX`, `GetObjectInPath`); `dsound.def` ordinals ([directx/dsound.md](directx/dsound.md)) |
| `dsdmo/` | `DSDMO.DLL` | the nine standard DirectSound effect DMOs: `dmo.c` the COM objects (IMediaObject, IMediaObjectInPlace, IMediaParams, parameter interfaces, envelopes, `W98RW_FxBench`), `fx.c` their integer sound processing ([cleanroom/dsfx.md](cleanroom/dsfx.md)) |
| `dinput/` | `DINPUT.DLL`, `DINPUT8.DLL` | DirectInput 3–7 and 8 ([directx/dinput.md](directx/dinput.md)), one source for both (`DI8BUILD`): `main.c` DirectInput objects, creation, COM; `dev.c` devices: data formats, state, buffer, properties, cooperation; `kbm.c` keyboard and mouse on the kernel's input queue; `joy.c` joysticks through WINMM; `action.c` DirectInput 8 action maps; `fmt.c` the predefined data formats |
| `d3drm/` | `D3DRM.DLL` | Direct3D Retained Mode ([directx/d3drm.md](directx/d3drm.md)), 72000000h: Wine's `d3drm.c`, `frame.c`, `meshbuilder.c`, `device.c`, `viewport.c`, `texture.c`, `light.c`, `material.c`, `face.c`, `math.c` (LGPL) with our additions; `render.c` (ours) drawing through D3DIM; `rmlib.c` (ours) the C library and debug output of both DLLs; `wine/` stand-ins for Wine's headers |
| `d3dxof/` | `D3DXOF.DLL` | the DirectX file format (.X), 72800000h: Wine's `d3dxof.c`, `parsing.c`, `mszip.c` (LGPL) |
| `msvfw32/` | `MSVFW32.DLL` | Video for Windows ([directx/video.md](directx/video.md)), 70000000h: `icm.c` the compression manager (ICOpen, ICLocate, codec DLLs from `[drivers32]`); `drawdib.c` DrawDib; `codec.c` the ICM messages of our decompressors and the 8-bit dither palette; `cvid.c` Cinepak, `msvc.c` Microsoft Video 1, `rle.c` Microsoft RLE, `iv32.c` Intel Indeo 3 (`iv32tab.h` its delta tables) |
| `avifil32/` | `AVIFIL32.DLL` | reading AVI files, 70200000h: `avifile.c` RIFF parser, index, IAVIFile and IAVIStream, the AVIFile/AVIStream functions, other file handlers from the registry; `getframe.c` IGetFrame |
| `mpgfile/` | `MPGFILE.DLL` | the AVIFile file handler for MPEG-1, 70A00000h, a COM server: `demux.c` system streams; `video.c` the MPEG-1 video decoder; `audio.c` the Layer II decoder; `handler.c` IAVIFile, IAVIStream, IGetFrame, registration |
| `msacm32/` | `MSACM32.DLL` | the audio compression manager, 70400000h: `acm.c` drivers, format tags, formats, suggestions, streams; `codecs.c` our built-in drivers (PCM converter, IMA ADPCM and Microsoft ADPCM decoders) and their standard formats; `mapper.c` the wave mapper (`wodMessage`) WINMM uses for formats that are not PCM |
| `mciavi32/` | `MCIAVI32.DLL` | the MCI `avivideo` driver, 70600000h: `mciavi.c` DriverProc and the commands; `play.c` windows, drawing, the play loop with the sound as the clock; `string.c` the digital video command strings |
| `quartz/` | `QUARTZ.DLL` | DirectShow's filter graph manager, 70800000h, a COM server: `graph.c` the graph over one MCI device (RenderFile, states, events, seeking, audio), `window.c` the video window (IVideoWindow, IBasicVideo), `main.c` class factory, registration, AMGetErrorText |
| `amstream/` | `AMSTREAM.DLL` | DirectShow's multimedia streams, 70C00000h, a COM server: `amstream.c` the multimedia stream, the DirectDraw video stream and its samples (frames from IGetFrame into a surface's DC, the sound on MCI with the video off) |
| `comctl32/` | `COMCTL32.DLL` | common controls, 0BF500000h: `main.c` classes, InitCommonControls, DllGetVersion; `imagelist.c`; `status.c`; `toolbar.c`; `tooltip.c`; `trackbar.c`; `progress.c` progress, up-down, hot key; `animate.c` the animation control (AVI clips); `tab.c`; `header.c`; `listview.c`; `treeview.c` (state images from TVSIL_STATE or TVS_CHECKBOXES); `monthcal.c` the month calendar; `datetime.c` the date and time picker; `dpa.c` DPA and DSA arrays and the string helpers programs import by ordinal; `mru.c` most-recently-used lists; `propsheet.c` property sheets (template in `comctl32.rc`; pages are enabled child dialogs whatever their template says, Ctrl+Tab and Ctrl+PgUp/PgDn change pages); `comctl32.def` ordinals |
| `comdlg32/` | `COMDLG32.DLL` | 0BF480000h: `filedlg.c` open and save dialogs; `color.c` colour and font; `main.c` error code, find and replace, printing dialogs that report no printer |
| `shell32/` | `SHELL32.DLL` | 0BF400000h: `shell32.c` ShellExecute, drag and drop of files, special folders, ID lists, Shell_NotifyIcon (to SHELL.EXE as WM_COPYDATA, the icon as a 16x16 copy); `fileinfo.c` SHGetFileInfo and the shell's icons; `fileop.c` SHFileOperation, SHBrowseForFolder; `folder.c` SHGetDesktopFolder (IShellFolder, IEnumIDList over drives and directories); `progman.c` Program Manager's DDE server for setup programs (`ShellDDEInit`: groups are folders of the Start menu's Programs, items are shell links; [cleanroom/dde.md](cleanroom/dde.md)); `link.c` shell links (CLSID_ShellLink: IShellLinkA/W, IPersistFile, .lnk files; ShellExecute runs a link's target), registered by `SHELL32.INF` |
| `dsetup/` | `DSETUP.DLL` | DirectSetup: `DirectXSetup` installs nothing, `DirectXSetupGetVersion` gives 4.09.00.0904 |
| `dplay/` | `DPLAYX.DLL`, `DPLAY.DLL`, `DPNET.DLL` | DirectPlay 1–7 (`dplayx.c`; `DPLAY.DLL` forwards to it) and 8 (`dpnet.c`) without a network: objects, no service providers, never lobbied |
| `directx/` | `DIRECTX.INF` | the DirectX registry entries (version, component keys, COM classes), installed by `DRVINST /S DefaultInstall`; see [directx/files.md](directx/files.md) |
| `ole32/` | `OLE32.DLL` | `com.c` COM activation: CoInitialize(Ex) counts per thread, CoCreateInstance(Ex)/CoGetClassObject through the class objects a process registered and `HKCR\CLSID\{...}\InprocServer32`, a table of loaded servers per process, CoFreeUnusedLibraries, ProgIDs, TreatAs; `ole32.c` the task allocator, GUID strings, drag and drop (RegisterDragDrop, DoDragDrop's modal loop), `ole32.rc` its move/copy pointers; `storage.c` structured storage (compound files: IStorage, IStream, ILockBytes) |
| `shlwapi/` | `SHLWAPI.DLL` | the shell's light-weight helpers MFC programs import: paths (PathIsUNC, PathFindFileName, PathRemoveFileSpec, PathCombine, PathMatchSpec, ...), strings (StrChr, StrStrI, StrToInt, ...), registry shortcuts (SHGetValue, SHDeleteKey, ...), wnsprintf, DllGetVersion |
| `oledlg/` | `OLEDLG.DLL` | the OLE dialogs by Windows' ordinals (`oledlg.def`); without OLE embedding each one answers Cancel |
| `version/` | `VERSION.DLL` | version resources: GetFileVersionInfo (a bare file name is searched for as LoadLibrary would), VerQueryValue; VerFindFile and VerInstallFile (packed sources expanded, the installed file's version and language compared) |
| `lz32/` | `LZ32.DLL` | files packed by `COMPRESS.EXE` ([cleanroom/szdd.md](cleanroom/szdd.md)): LZOpenFile, LZRead, LZSeek, LZCopy, GetExpandedName |
| `ctl3d32/` | `CTL3D32.DLL` | the 3D-controls library of Windows 3.1-era programs; on Windows 95 and 98 it leaves the look to the system |
| `oleaut32/` | `OLEAUT32.DLL` | automation basics, by ordinal (`oleaut32.def`): BSTRs, VARIANTs and their conversions, SAFEARRAYs, variant dates, OleTranslateColor (OLE fonts and pictures fail with E_NOTIMPL); `typelib.c` type libraries (MSFT format: load, read attributes, register; [cleanroom/typelib.md](cleanroom/typelib.md)) |
| `cfgmgr32/` | `CFGMGR32.DLL` | the Configuration Manager calls programs make to find devices: the kernel's CONFIGMG nodes by id, their status and allocated resources (vendor API 448h, 449h; [cleanroom/configmg.md](cleanroom/configmg.md) section 4) |
| `setupapi/` | `SETUPAPI.DLL` | SetupDi device lists: no devices, so programs fall back to the registry; the device interfaces of WDM drivers (`DIGCF_DEVICEINTERFACE`, [WDM.md](WDM.md#win32-programs)) |
| `ksuser/` | `KSUSER.DLL` | `KsCreatePin`, `KsCreateAllocator`, `KsCreateClock`, `KsCreateTopologyNode`: kernel streaming objects on a WDM filter's handle |
| `wsock32/` | `WSOCK32.DLL` | WinSock 1.1 without a network (ordinals in `wsock32.def`) |
| `winspool/` | `WINSPOOL.DRV` | the spooler without printers |
| `ntdll/` | `NTDLL.DLL` | the 48 functions Windows 98's NTDLL exports (heaps through KERNEL32's, large integers, string conversions, `NtCreateFile` through `CreateFile`, `RtlNtStatusToDosError`, debug output) and the memory functions programs built for both Windows lines import (`RtlUnwind` forwarded to KERNEL32) |
| `rpcrt4/` | `RPCRT4.DLL` | the RPC run time without a network: UUID functions and the proxy/stub DLL entry points of MIDL's `dlldata.c` (nothing is marshalled) |
| `imm32/` | `IMM32.DLL` | the Input Method Manager of a system without input method editors |
| `mpr/` | `MPR.DLL` | the WNet functions of a system without a network client |
| `shdocvw/` | `SHDOCVW.DLL`, `SHDOCVW.INF` | the WebBrowser control (`Shell.Explorer`) as a stub: it embeds in place in a container's window, shows an empty white page, takes Navigate and reports the page complete (`NavigateComplete2`, `DocumentComplete`); there is no HTML engine and no network. `SHDOCVW.INF` registers the classes and ProgIDs, installed by `DRVINST /S DefaultInstall` |
| `w16run/` | `W16RUN.EXE` | the process of a 16-bit Windows program: KERNEL32's `CreateProcess` starts it for an NE `.EXE`, and it hands the program to W16HOST as a Win16 task (`w16/task16.c`) |
| `w98ttf/` | `W98TTF.DLL` | TrueType glyphs for GDI32: FreeType's TrueType driver, SFNT tables and monochrome rasterizer (fetched by `scripts/freetype.sh`), with `ttf.c` the glue and `ttlibc.c` the C functions FreeType needs; loaded at the first TrueType glyph ([NLS.md](NLS.md#truetype)) |
| `regsvr32/` | `REGSVR32.EXE` | registers COM servers, in `C:\WINDOWS\SYSTEM` ([REGSVR32.md](REGSVR32.md)) |
| `grpconv/` | `GRPCONV.EXE` | turns the program groups of `SETUP.INI` `[progman.groups]` into Start menu shortcuts, in `C:\WINDOWS` ([GRPCONV.md](GRPCONV.md)) |
| `regedit/` | `REGEDIT.EXE` | `regwin.c` window; `regtext.c` .REG; `regedit.c` command line and text mode |
| `lib/` | (linked into each system DLL) | `mini.c` small shared functions (memory, strings, rectangle lists, `dyntab_grow`), `mini.h` with the inline ones (`path_base`, `hexval`, `wlen`, rectangles); `portio.h` port I/O for the DLLs that drive hardware (GDI32's chip drivers, WINMM's sound cards); `dyntab.h` tables that grow on demand (KERNEL32's processes, threads, handles, sync objects and `VirtualAlloc` regions, USER32's windows, GDI32's objects): address space reserved once in the shared arena, pages committed as the table fills (`tab_grow` in `kernel32/k32.c`, exported as `W98RW_TableGrow`); `vendor.c` the call of the kernel's vendor API (INT 2Fh AX=168Ah "W98RW") for the DLLs that make such calls themselves (ADVAPI32, GDI32, USER32, WINMM, DINPUT, CFGMGR32, W16HOST; KERNEL32 has its own entry in `kernel32/proc.c`); `w98disp.h` the display interface between GDI32 and DDRAW; `w98d3d.h` the Direct3D driver interface between DDRAW and D3DIM; `dxver.rc` the version resource of the DirectX DLLs |

### w16/

`W16HOST.DLL`: `ne.c` NE loader, `thunk.S` and `host.c` transitions
between 32- and 16-bit code and selectors, `kernel16.c` the built-in
KERNEL module, `dibeng.c` the built-in DIBENG, `ddhal16.c` the 16-bit
side of DirectDraw a display driver calls (`W16DDHAL`: `DDHAL_SetInfo`,
`DDHAL_VidMemAlloc`/`Free`), `user16.c` the built-in USER,
`dialog16.c` its window procedures, message translation and dialog
boxes, `gdi16.c` the built-in GDI, `mmsys16.c` MMSYSTEM, TOOLHELP and
WIN87EM, `sys16.c` COMMCTRL, VER, LZEXPAND, SHELL, OLE2NLS, KEYBOARD
and COMMDLG, `dde16.c` the `WM_DDE_*` messages between 16-bit and
32-bit windows and Win16's DDEML ([cleanroom/dde.md](cleanroom/dde.md)), `spec16.c` the table of every known Win16 entry (generated
by `tools/w16spec.py`; stubs for the ones not built in), `task16.c` Win16 tasks (16-bit Windows programs run in a process of `W16RUN.EXE`, `w32/w16run/`), `dos16.c` INT 21h of 16-bit
code done with Win32 calls, `setupx16.c` the built-in SETUPX (the
Windows 95 setup engine for 16-bit INF installers: INF files, logical
disks, `GenInstall`, the copy queue; the device installer's `Di*`
functions, which install a driver through DRVINST, and
`InstallHinfSection`). KERNEL32's side of the thunks
(`QT_Thunk`, `LoadLibrary16` and the others by ordinal, `ThunkConnect32`,
`FT_Prolog`/`FT_Thunk`/`FT_ExitNN`, `SMapLS*`) is
`w32/kernel32/thunk16.c`.
Specifications:
[cleanroom/win16-display.md](cleanroom/win16-display.md),
[cleanroom/ddhal.md](cleanroom/ddhal.md),
[cleanroom/win16-thunks.md](cleanroom/win16-thunks.md),
[cleanroom/setupx.md](cleanroom/setupx.md).

### Optional device modules

`w32/drivers/` builds the chip sources listed under GDI32 and WINMM
above into [separate DLLs](BUILD.md#optional-device-modules). The host
keeps the screen or sound stream and passes the module a shared table
of services. KERNEL32 loads the DLL beside the system files under
`DRIVERS`, binds imports and calls `W98RW_Video1`, `W98RW_Wave1` or
`W98RW_Midi1`. These private DLLs have no process entry point. A failed
first probe releases the image immediately. A successful probe keeps
the DLL shared so that its function pointers stay valid across programs.
Change the entry name when changing the corresponding ABI.

## Build

Everything is built in a container from the `Dockerfile` (toolchain:
`scripts/toolchain.sh` and `.env`, QEMU: `scripts/qemu.sh` and `.env`,
host packages: `scripts/deps.sh`). Without the container you need Linux
with these packages and compilers in `PATH`.

| `make` target | What it does |
|---|---|
| `all` (default) | all programs and disk images; `CPU=pmmx` or `CPU=p2` for the Pentium MMX or Pentium II/Crusoe build in `build/pmmx/` or `build/p2/` ([BUILD.md](BUILD.md)); every target takes `CPU=` |
| `cpus` | `images` of all three CPU builds |
| `images` | the test disks (`scripts/mkimages.sh`) and the `system.img` system disk (`scripts/mksystem.sh`), all made by `scripts/disk.sh`, in `build/`; what each image holds: [TESTING.md](TESTING.md#images) |
| `system` | the same; `SYSTEM_MB=n` sets the size of `system.img`, `VCREDIST=1` adds the Visual C++ runtime installers ([VCREDIST.md](VCREDIST.md)), `DRIVERPACK=1` the driver pack ([DRIVERPACK.md](DRIVERPACK.md)) |
| `test` | `all` + `hosttest` + QEMU test groups (`scripts/test-qemu.sh`, see below) |
| `hosttest` | unit tests on the host under ASan/UBSan |
| `dxlog` | the DirectX call logger in `build/dxlog/` (`tools/dxlog/`, [directx/dxlog.md](directx/dxlog.md)): `DDRAW`, `DSOUND`, `DINPUT`, `DINPUT8` that log a program's calls and pass them on, to put next to a game |
| `winetest` | `images` + Wine's conformance tests for DirectX and the system DLLs in QEMU (`scripts/winetest.sh`, [directx/winetest.md](directx/winetest.md)); `scripts/winetest-ref.sh` runs them on a local Windows 98 |
| `bench` | `images` + speed and memory in QEMU against Windows 98 (`scripts/bench.sh`, [BENCH.md](BENCH.md)); `scripts/bench-win98.sh` measures a local Windows 98 the same way |
| `clean`, `distclean` | remove build output (`distclean`: all of `build/`, including FreeDOS) |

How the parts are built:

- kernel: C and NASM objects, linked with `kernel/kernel.ld`,
  `kernel.map` next to it;
- our own VxDs (`TESTVXD.VXD`): an ELF object, linked with
  `tools/vxd.ld`; `tools/mkvxd.py` turns it into LE;
- Win32: MinGW with `-nostdlib`; the system DLLs import only each other,
  programs import only our DLLs. MinGW's `windres` compiles the `.rc`
  files. For GUITEST, `tools/mkres.py` generates the icon and bitmap
  first.
- the registry of the test disks: `tests/registry/base.reg` →
  `tools/mkreg` → `SYSTEM.DAT`/`USER.DAT`, then the host `drvinst`
  installs `tests/drivers/TESTDRV.INF`;
- FreeDOS: `scripts/freedos.sh` builds the kernel from freedos-libretto
  (version in `scripts/freedos.env`) and takes FreeCOM.

## Tests

`make test` runs the host tests, then `scripts/test-qemu.sh`, which boots
the images in QEMU. Each test program runs with the `/T` switch and
writes `NAME: PASS` to the QEMU debug console (port E9h) or powers the
machine off with an error code. The script checks the exit status and
the expected log markers, including the standalone VCPI test and both
TTTEST modes. `TEST_GROUPS` selects groups of runs (all by default).
For example, `make test TEST_GROUPS=usb` selects the USB group.

| Group | Runs |
|---|---|
| `main` | `test.img` as the IDE disk C: with `floppy.img` in A: and a Sound Blaster 16, on three profiles: 486/20 MiB, Pentium MMX/32 MiB, Pentium III/64 MiB. `scripts/qemu-input.py` types DITEST's keys and moves its mouse through the QEMU monitor, `scripts/wavcheck.py` looks for the tests' tones in QEMU's recording of the card, `fsck.fat` checks the copy of C: the run wrote to, and `scripts/klogcheck.py` compares the kernel's `C:\W98RW.LOG` on it with the debug console. A build for a newer CPU is also started on the CPU below it, where its loader must refuse. The Pentium MMX profile also boots USB copies with `UMB=AuTo`, checks BIOS access, and verifies that neither swap nor logging changes files on the stick |
| `usb` | `usb.img` with a USB mouse, keyboard, flash drive and FTDI serial adapter: UHCI on the 486/20 MiB and Pentium III profiles, OHCI on the Pentium III profile (`USBTEST`, [USB.md](USB.md#tests)); `scripts/qemu-input.py` moves the mouse, types and pulls the stick out and back, `scripts/usbser-peer.py` is the far end of the serial line, `fsck.fat` checks the stick |
| `serial` | `serial.img` with QEMU's COM1 on a socket, on the 486/20 MiB and Pentium III profiles, also run by `main` (`SERTEST`, `SERDOS`, `W98AGENT`, [SERIAL.md](SERIAL.md#tests), [W98LINK.md](W98LINK.md#tests)); `scripts/serpeer.py` is the far end: it echoes 32 KiB back, then drives the agent with `scripts/w98link.py`; restarts by the watchdog, after a panic and by breaks (`scripts/serbreak.py`, [SERIAL.md](SERIAL.md#restarts)); `sync-pentium3` updates a disk twice through `W98SYNC` ([W98LINK.md](W98LINK.md#updating-the-disk)) |
| `sound` | `sound.img` (`SNDTEST`, `DSTEST` and `RECTEST`, each twice, and `DMTEST`) with QEMU's `cs4231a` and `AC97` and an `adlib` for FM, on the 486 and Pentium III profiles; once more with no sound device, for the PC speaker (its samples come back from the counts the kernel logs, `W98RW_PCSPKTAP`, `scripts/pcspk2wav.py`); `rec.img` (`RECTEST /R`) with `AC97` recording a tone from ALSA's file plugin, when QEMU has ALSA; `wdmsnd.img` with `AC97` on the 486 and Pentium III profiles (`AC97WDM.SYS` on PortCls and KS, `KSTEST`, then `SNDTEST` and `DSTEST` through WINMM's wdm backend, [WDM.md](WDM.md#sound)); `wdmrec.img` (`RECTEST /R` through the same driver) with the recorded tone, like `rec.img`; `native.img` (`SNDTEST` and `DSTEST` through WINMM's native backend and the test driver `W16SND.DRV`) on the 486 and Pentium III profiles |
| `video` | `video.img` on QEMU's Cirrus Logic card (`KDRVTEST`, `ACCTEST`, `GUITEST`, `DXTEST`, `D3DTEST`, `OVLTEST`, also as the older Cirrus chips and with DirectDraw on the HEL) and `ati.img` on its Radeon 7000 (`ACCTEST`, `D3DTEST`); `scripts/cursorshot.py` checks the hardware cursor in a screenshot; `wdm.img` with QEMU's `edu` device on the 486 and Pentium III profiles (`TESTWDM.SYS` and `WDMTEST`, [WDM.md](WDM.md#tests)) |
| `system` | `system.img` as the primary IDE disk: it must reach the shell on the 486 and Pentium III profiles (`scripts/sysboot.py` waits for it and takes a screenshot) and with a CF card's geometry on a BIOS without the INT 13h extensions; then the tests in `C:\TESTS` run from the disk; `ifs.img` with `ifs-disk.img` as the second IDE disk on the 486 and Pentium III profiles (`IFSTEST.VXD`, `IFSDOS`, `IFSW32`) and `cd.iso` (`scripts/mkiso.py`) in the CD-ROM drive (`CDDOS`, `CDW32`, `LFNDOS`) |

| Test | Source | What it checks |
|---|---|---|
| loader | `loader/` | `RESULT: PASS`: the kernel is running |
| `V86TEST` | `tests/v86test.asm` | DOS in V86, the timer ticks, DOS files, a program that runs a privileged instruction (LGDT) is ended with code FFh while the test goes on |
| `HDTEST` | `tests/hdtest.asm` | the hard disk from VM 1: INT 13h (CHS and LBA) for the disk and the floppy, a program on C: starts, files on C: can be read and written |
| `C:\FS\FSTEST` + `FSLOCK.COM` | `tests/fstest.c`, `tests/fslock.asm` | the kernel's own disk from Win32 and DOS: files, directories, long names, listing, rename and move, free space, another thread running during a long ReadFile/WriteFile, DOS and Win32 on the same file, the volume lock |
| `XMSTEST` | `tests/xmstest.asm` | XMS: blocks, moves, locking, resizing past free memory, HMA, A20 |
| `VCPITEST /W` | `tests/vcpitest.asm` | in a DOS window (run by `DOSPRMPT /T`): no VCPI there, and the window then offers MS-DOS mode ([VCPI.md](VCPI.md#ms-dos-mode)) |
| `EMSTEST` | `tests/emstest.asm` | EMS 4.0 and upper memory blocks: the driver, mapping, maps, moves, a UMB through DOS, a second VM with its own EMS and UMBs ([EMS.md](EMS.md#tests)); the main run sets `W98RW_UMB=D000-E6FF` (QEMU's free pages read 00h) |
| `VCPITEST` | `tests/vcpitest.asm` | VCPI 1.0: the functions, 200 switches into a protected mode of its own and back, none with a second VM ([VCPI.md](VCPI.md#tests)) |
| `ARBTEST` | `tests/arbtest.asm` | the sound card for one VM at a time: a second VM takes the Sound Blaster, this one does not see it, then gets it when that VM ends ([SOUNDARB.md](SOUNDARB.md)) |
| `PICTEST` | `tests/pictest.asm` | moving the PIC base to 50h and back |
| `DPMITEST` | `tests/dpmitest.asm` | 32-bit DPMI client: descriptors, memory, IRQs, real-mode calls; `DPMITEST /B` (a stack in unmapped memory) and `/K` (a stack in the kernel) break their own stack and must be ended by the host with DOS going on. In a DOS window (`DOSPRMPT /T`) also what a DOS VM's host adds ([DOSRUN.md](DOSRUN.md#dpmi-in-dos-windows)): a timer IRQ while in real mode, a real-mode callback, a mode set through 0302h, the conventional memory left, a nested client (`/N`), a freed block back at its address, exception handlers, the memory limit, 000Dh, watchpoints, stack words of 0300h, INT 2Fh's critical section and titles; `/D` runs the IRQ and callback checks in VM 1 for `DRUNTEST` |
| `VMTEST` | `tests/vmtest.asm` | two VMs: shared DOS, separate timers and current directories, screen switching |
| `DOSWTEST` | `tests/doswtest.asm` | DOS windows for the GUI (INT 2Fh AH=D9h); a key left unread in the keyboard controller still comes |
| `VXDTEST` + `TESTVXD.VXD` | `tests/vxdtest.asm`, `tests/testvxd.asm` | VMM services, V86 API, INT and port trapping, VPICD, the Sound Blaster node in CONFIGMG, VXDLDR, semaphores, V86MMGR |
| `IOSTEST.VXD` | `tests/iostest.asm` (in `SYSTEM\IOSUBSYS` of `test.img`) | IOS: a value-added driver in the hard disk's calldown list, IOPs, synchronous and asynchronous reads, a write, an internal request |
| `IFSTEST.VXD`, `IFSDOS`, `IFSW32` | `tests/ifstest.c`, `tests/ifstest.asm`, `tests/ifsdos.asm`, `tests/ifsw32.c` (on `ifs.img`) | IFSMgr: an FSD of our own mounts a partition of type 7Fh through the VRP and IOS; ring-0 file calls there and on C:, VCACHE blocks; the same files from DOS (the redirector) and Win32 (long names, patterns, a write in place) |
| `LFNDOS` | `tests/lfndos.asm` (on `ifs.img`, with `cd.iso`) | long file names for DOS programs (INT 21h AX=71xxh): directories, files, searches, 8.3 aliases, rename and delete on C:, long names on the CD-ROM, AX=7100h on DOS's floppy ([cleanroom/lfn.md](cleanroom/lfn.md)) |
| `DIOCTEST` + `DIOCTEST.VXD` | `tests/dioctest.c`, `tests/dioctest.asm` | `DeviceIoControl` to a VxD loaded by `CreateFile` and opened by name, with and without `OVERLAPPED`, unloading on the last close, ring-0 event handles through VWIN32, the SHELL, VTD and DirectDraw services ([cleanroom/dioc.md](cleanroom/dioc.md)) |
| `NTKTEST.VXD`, `WDMTEST`, `KSTEST` | `tests/ntktest.asm`, `tests/ntktest.c`, `tests/wdmtest.c`, `tests/kstest.c` (on `wdm.img`, `wdmsnd.img`) | NTKERN's services for plain VxDs, the test WDM driver from Win32, kernel streaming on `AC97WDM.SYS` ([WDM.md](WDM.md#tests)) |
| `CDDOS`, `CDW32` | `tests/cddos.asm`, `tests/cdw32.c` (on `ifs.img`, with `cd.iso`) | the CD-ROM through the kernel's ATAPI driver and ISO 9660 FSD: Joliet names and 8.3 aliases from DOS and Win32, `GetDriveType`, reads across blocks, read only, free space; MSCDEX's install check and its audio requests (play, stop, resume, the Q channel, the status) on a disc without audio; MCI `cdaudio` (the table of contents, a silent play, positions, time formats) |
| `SBTEST`, `SBTEST /V` | `tests/sbtest.asm` | SB16 sound through DMA and IRQ, in VM 1 and in a new VM |
| `W32TEST` | `tests/w32test.c` | KERNEL32: console, memory (reserving, committing, running out of it), files, modules (with `W32TDLL.DLL`, `W32TDL2.DLL`, `W32TSHR.DLL` and `W32TMIX.DLL` from `tests/w32tdll.c`: a `DllMain` that refuses, a missing import, unloading and shared writable sections), child processes, threads (also priorities: a busy thread above normal leaves one below normal little), a suspended thread's registers read and changed (GetThreadContext/SetThreadContext), exceptions, host calls with bad pointers, a thread without a stack, 30 files open at once, heaps made and destroyed, a current directory for each process, 2000 events, 40 processes, 100 threads and 1000 `VirtualAlloc` reservations at once (the tables of KERNEL32 and of the kernel grow) |
| `CONTEST` | `tests/contest.c` | the Win32 console |
| `CRTTEST` | `tests/crttest.c` | an ordinary C program through MSVCRT; the rest of Windows 98's exports by name: finding files, spawn and `system`, number conversions, wide strings and streams, the C++ classes (`bad_cast`, `type_info`), `__unDName` |
| `NLSTEST` | `tests/nlstest.c`, `nlstest.rc` | code pages, locales, resources by language, Cyrillic fonts, the Russian keyboard layout, ANSI and OEM file names |
| `TTTEST` | `tests/tttest.c` | TrueType fonts: mapping, metrics, Latin and Cyrillic text, bold and italic, outlines, enumeration, system text on and off ([NLS.md](NLS.md#truetype)) |
| `DRVINST /T` | `tools/drvinst/` | installing a driver from an INF |
| `DRVINST /T /F /A C:\PACK` | `tools/drvinst/`, `tests/drivers/pack/` | finding drivers in a pack for QEMU's PCI devices: the index made on the machine, the ranking, installing, a compressed (SZDD) file ([DRIVERPACK.md](DRIVERPACK.md)) |
| `GUITEST` | `tests/guitest.c`, `guitest.rc` | USER32/GDI32: windows, drawing with pixel checks, messages, controls, menus, resources, the pointers (animated ones, the starting pointer) and drag and drop, mapping modes, arcs, Bezier curves, paths and flood fill, metafiles recorded and played, `SendNotifyMessage`, `SendMessageCallback` and `ReplyMessage`, DIB calls past the DIB's rows, a process with a window (subclassed by a COMCTL32 tooltip: sends and `SendNotifyMessage` to it run in that process), 3000 GDI objects and 1600 windows at once (the tables grow, handles stay 16-bit), the desktop in 16/24/32 bpp through ChangeDisplaySettings, a program that stops responding (SendMessageTimeout, the queue's share per thread, Close Program by a test press of Ctrl+Alt+Del) and one stuck in a system DLL that the watchdog ends, DDE between two processes (DDEML and the messages by hand) |
| `DRUNTEST` | `tests/druntest.c` | a DOS program with DPMI (`DPMITEST`) started from a desktop with a window, a thread and 3 MiB of memory: the handover with the image where the rule puts it, on disk and in memory, the desktop as it was afterwards; no handover without DPMI or with `W98RW_DOSRUN=OFF` ([DOSRUN.md](DOSRUN.md)) |
| `SWAPTEST` | `tests/swaptest.c` | the swap file: more memory than the machine has committed, written and checked twice; a file written from and read into paged-out memory; a second process takes the memory while the first one waits; pages of files: only touched pages of a view are read, a written page reaches the file on flush, a running program's file is not opened for writing, unwritten pages are given up under pressure and read again right; the file grows past its set size when more is committed ([SWAP.md](SWAP.md)) |
| `APMTEST` | `tests/apmtest.c` | power management through the APM BIOS: the connection, `GetSystemPowerStatus`, `SetSystemPowerState` with the programs asked, told and woken (`WM_POWERBROADCAST`), a program that says no, the BIOS's events made by the kernel's test call, the clock after each sleep ([cleanroom/apm.md](cleanroom/apm.md)) |
| `DBGTEST` | `tests/dbgtest.c` | the debugging API with the program as its own debugger: a child started with `DEBUG_ONLY_THIS_PROCESS` (the start events in order, image names through `ReadProcessMemory`, `OutputDebugString`, a thread's events, `DebugBreak` and `WriteProcessMemory`, a fault the debugger skips with `SetThreadContext`, the exit code), `DebugActiveProcess` on a running child, a debugger that ends taking its debuggee, the just-in-time debugger of WIN.INI `[AeDebug]` ([cleanroom/debug-api.md](cleanroom/debug-api.md)) |
| `BIGIMG` | `tests/bigimg.c` | a program whose image is larger than memory and the swap file can promise: the shell's test start (`SHELL /T`) checks that it is refused with a message box |
| `DOSPRMPT /T` | `apps/dosprmpt/` | the DOS window: typing, the mouse through `MOUSTEST`, marking, copying and pasting, graphics through `GFXTEST`, Windows programs through `WINXTEST` and `START /W`, the clipboard through `CLIPTEST`, full screen and back |
| `WINXTEST` | `tests/winxtest.asm`, `tests/winxw.c` | Windows programs from a DOS window: EXEC of `WINXW.EXE` starts it on the desktop, `START /W` waits and gets its exit code, a missing program fails; run by `DOSPRMPT /T`. `WINXTEST /N`, in `AUTOEXEC.BAT` without the desktop: `WINXW` typed by name and EXEC run it through `W32RUN` and wait, AH=4Dh gives its exit code; the 16-bit `W16APP.EXE` runs through `W16RUN` the same way ([cleanroom/winexec.md](cleanroom/winexec.md)) |
| `CLIPTEST` | `tests/cliptest.asm` | the clipboard of DOS programs (INT 2Fh AX=1700h-1709h), run by `DOSPRMPT /T`: the desktop's text arrives in the DOS program, and the text it sets reaches the desktop's clipboard ([cleanroom/dosclip.md](cleanroom/dosclip.md)) |
| `GFXTEST` | `tests/gfxtest.asm` | graphics in a DOS window (modes 4, 13h, 12h, mode X), run by `DOSPRMPT /T` ([DOSGFX.md](DOSGFX.md)) |
| `USBTEST` | `tests/usbtest.c` (on `usb.img`) | the USB devices, the stick as a drive (writing, reading, listing, hot plugging), the serial line both ways, USB mouse and keyboard input ([USB.md](USB.md#tests)) |
| `SERTEST`, `SERDOS` | `tests/sertest.c`, `tests/serdos.asm` (on `serial.img`) | the kernel's serial port: a line out, a 32 KiB echo through the interrupt-driven buffers; a DOS program takes the port over ([SERIAL.md](SERIAL.md#tests)); `SERTEST /K` the keys and mouse the test agent makes ([W98LINK.md](W98LINK.md#tests)) |
| `MOUSTEST` | `tests/moustest.asm` | INT 33h in a DOS window, run by `DOSPRMPT /T` ([MOUSE.md](MOUSE.md)) |
| `CONTROL /T` | `tools/control/` | the control panel (each page, the joystick type saved and put back, the device manager and a device's sheet with the 32-bit test provider `W32PROP.DLL` from `tests/w32prop/`, the Sound Blaster's resources, a device disabled and removed) |
| `SHELL /T` | `shell/` | taskbar buttons, Ctrl+Esc, the Start menu, starting DOS and Win32 programs, the message box for a program that does not fit in memory (`BIGIMG.EXE`), the notification area (icons, mouse callbacks, tips, `TaskbarCreated`), Program Manager's DDE commands and requests (groups and items made, listed and deleted, also by a 16-bit program) |
| `REGTEST` | `tests/regtest.c`, `tests/registry/REGTEST.REG` | the registry from Win32, REGEDIT import and export, the limits of names and values, the write to `SYSTEM.DAT` after a change |
| `APPTEST` | `tests/apptest.c`, `apptest.rc` | what Winamp and IrfanView need: file mappings, profile structures, 16-bit file calls, polygon regions, RLE DIBs, hooks, dialog fonts, the common controls and a property sheet that runs itself, COMDLG32, SHELL32, OLE32, VERSION, WSOCK32, WINSPOOL, MSVCRT C++ exports, WM_NCCALCSIZE, class menus, owned window order, GetDIBColorTable, text measured in a proportional face, SendMessage between threads, a key a keyboard hook eats, `SHFileOperation` making folders, `GRPCONV.EXE` on a small `SETUP.INI` ([GRPCONV.md](GRPCONV.md)) |
| `COMTEST` + `COMTDLL.DLL` | `tests/comtest.c`, `tests/comtdll.c` (with `DSETUP.DLL`, the DirectPlay DLLs, `SHDOCVW.DLL` and `OLEAUT32.DLL`) | COM activation: a server that registers itself, loaded once and unloaded when unused, errors for classes without a server, ProgIDs, TreatAs, CoCreateInstanceEx, class objects of the program, a second thread; the DirectX version (registry, DSETUP, version resources) and DirectDraw, DirectSound, DirectPlay, DirectPlay 8 by CLSID; the WebBrowser control embedded in place as Winamp's Minibrowser does it; structured storage; type libraries (a small MSFT library made by the test: load, read, register, find, unregister) |
| `REGEDIT /T` | `w32/regedit/` | the REGEDIT window |
| `W16TEST` + `W16TEST.DRV` + `W16THAL.DLL` | `tests/w16test.c`, `tests/w16drv.asm`, `tests/w16thal.c` | Win16 host: loading NE, 32↔16 calls, KERNEL imports, DIBENG drawing, the DirectDraw escapes and a HAL DLL; through `W16DLG.DLL` the USER, GDI and KERNEL functions setup programs import and an installable driver opened with `OpenDriver` (`W16MID.DRV`) |
| `ACCTEST` | `tests/acctest.c` | our chip drivers' 2D accelerator at 8 to 32 bpp: random fills, copies (overlapping both ways) and keyed copies against the same drawing by the CPU; GDI's fills and copies on the desktop; the hardware cursor, checked in a screenshot by `scripts/cursorshot.py` |
| `KDRVTEST` | `tests/kdrvtest.c` | the kernel's services for chip drivers: the frame buffer mapped uncached, write combining and cached; with QEMU's edu device an interrupt acknowledged through its registers and DMA both ways through contiguous memory |
| `OVLTEST` | `tests/ovltest.c` | DirectDraw overlays: caps, FourCC codes, YUY2 and UYVY surfaces, UpdateOverlay with destination keys and stretching, moving, flipping, hiding, errors; with `W98RW_DDOVERLAY=soft` the overlay drawn by the CPU, read back from the primary |
| `DXTEST` | `tests/dxtest.c` | DirectDraw: interfaces, modes, surfaces, Blt with colour keys, stretching and clipping, GetDC, palettes, flip, lost surfaces, Alt+Tab, Mode X, speed; a second run with `W98RW_DDCPU=pentium` |
| `W16DLG.DLL` | `tests/w16dlg/` (Open Watcom C, `scripts/ow.sh`) | a 16-bit DLL in C that W16TEST calls: a dialog box, GDI, VER, LZEXPAND, MMSYSTEM timers |
| `W16APP.EXE` | `tests/w16app/` (Open Watcom C) | a 16-bit Windows program W16TEST starts with CreateProcess: a Win16 task with a window and a message loop; SETUPX's device installation; DDE with W16TEST in both directions and, started by `SHELL /T`, a group made through Program Manager's DDE server |
| `W16MID.DRV` | `tests/w16mid/` (Open Watcom C) | a 16-bit MIDI output and mixer driver (modMessage, mxdMessage) for WINMM's native backend in CI |
| `W16SND.DRV` | `tests/w16snd.asm` | a hand-made 16-bit wave driver (DriverProc, wodMessage) for WINMM's native backend in CI |
| `HALTEST` + `W16DISP.DRV` | `tests/dxtest.c` built with `DXTEST_HAL`, `tests/w16disp.asm`, `tests/w16thal.c` | DirectDraw over a display driver's own HAL: the hand-made screen driver `W16DISP.DRV` and its HAL DLL `W16THAL.DLL`; `HALTEST /N` on `wdm.img` with `W16AGP.DRV` (built with `-DAGP`), a nonlocal heap in the test GART |
| `RMTEST` | `tests/rmtest.c` | Direct3D Retained Mode: frames (positions, orientation, rotation, velocity, move callbacks, LookAt), .X loading (mesh builder and frames), pixel checks (lit and ambient-only face, texture, depth, a cube with two materials), Tick, a device on a window |
| `D3DTEST` | `tests/d3dtest.c` | Direct3D 3–7: interfaces and enumeration, devices on 16- and 32-bit targets, pixel checks (fill, fill rule, Gouraud, Z, textures, colour key, blending, fog, lighting, clipping), execute buffers, speed; a second run with `W98RW_D3DSPAN=generic` |
| `D3D8TEST` | `tests/d3d8test.c` | Direct3D 8: adapter, caps and formats, a full-screen device, pixel checks (clears, buffers, depth, lights, mipmapped textures), vertex shaders 1.1 (arithmetic, swizzles, relative addressing, clipping), state blocks, `Reset`, reference counts, speed of fixed function against shaders |
| `D3D9TEST` | `tests/d3d9test.c` | Direct3D 9: as D3D8TEST, plus the implicit swap chain, declarations with two streams, samplers, generated mipmaps, surface copies (`ColorFill`, `StretchRect`, `UpdateSurface`, `GetRenderTargetData`, `GetDC`), vertex shaders 2.0 with loops and branches, state block objects, queries |
| `AVITEST` | `tests/avitest.c` | Video for Windows: AVI files and streams, every frame of the Cinepak, Video 1, RLE and Indeo 3 videos in `tests/video/` against FFmpeg's decoding (`frames.h`, made by `scripts/mkvideo.sh`; `iv32.h` by `scripts/mkiv32.py`), seeking, output formats, audio reads, the compression manager, DrawDib; MSACM32: each video's sound to PCM against the expected samples, PCM rate and channel conversion; MCI `avivideo`: status, plays in a window, full screen and with `mciSendCommand`, the picture after a play, notifications; MPEG-1 through MPGFILE.DLL against FFmpeg (`MPEG1.REF`) and an MCI play; MCIWnd |
| `QZTEST` | `tests/qztest.c` | DirectShow: the filter graph through COM, RenderFile of the test videos, runs to the end and to a stop position, events, seeking, the picture by CRC, the video window owned and full screen; AMSTREAM: a video streamed frame by frame into a DirectDraw surface |
| `SNDTEST` | `tests/sndtest.c` | WINMM: timers, waveOut, PlaySound, mmio, mixer, the auxiliary devices, opening `cdaudio`; on the PC speaker also the clock against the RTC, Beep and its MIDI notes; the tones are checked by `scripts/wavcheck.py` from QEMU's recording |
| `DSTEST` | `tests/dstest.c` | DirectSound: buffers, mixing, frequency, streaming, 3D, IKsPropertySet, the mixer's kernels; the tones are checked by `wavcheck.py` |
| `RECTEST` | `tests/rectest.c` | recording: waveIn and DirectSound capture devices and buffers; with `/R` it records a 1000 Hz tone through waveIn, a capture buffer and full duplex; `/P` records 3 s and plays them back (by hand) |
| `DMTEST` | `tests/dmtest.c` | DirectMusic: ports, the loader with a MIDI file and a DLS collection from memory, segments played by the performance on the software synthesizer and on the FM port, notifications, a tempo change, a DLS download; `sound.img` only, the tones checked by `wavcheck.py` |
| `DITEST` | `tests/ditest.c` | DirectInput 3–8: versions, interfaces, enumeration, objects, data formats, properties, cooperative levels; keys and mouse typed through the QEMU monitor by `scripts/qemu-input.py`: buffered and immediate data, notification, a DI8 action map, exclusive mouse, losing the foreground, USER32's cursor following the kernel's PS/2 mouse, dragging a window by its caption and corner and moving it from the keyboard, the same keys as window messages (repeats of a held key, WM_CHAR, Shift on its own, an extended key) and GetAsyncKeyState; a joystick configured in the registry but not plugged in, through WINMM and DirectInput |
| `cfgtest`, `cregtest`, `joytest`, `mixtest` (host) | `tests/host/` | registry tree, INI, DRVINST, CREG files; the game port decode on simulated reads, joystick types, scaling; DirectSound's MMX mixer kernels against the integer ones, bit for bit |
| `mpgtest` (host) | `tests/host/mpgtest.c` | MPGFILE's MPEG-1 video and Layer II decoders against FFmpeg's decoding of `tests/video/*.MPG`, `TONE.MP2` (`.REF` files), frames read out of order |
| `chiptest` (host) | `tests/host/chiptest.c` | the chip files no emulator in CI has (`mach64.c`, `ct.c`, `neomagic.c`, and `radeon.c`'s overlay) against models of their blitters: offsets, pitches, directions of overlapping copies, the source key; their hardware cursors' images and registers; their video overlays' registers |

The images these runs boot, and the ones for people (`system.img`,
`interactive.img`, `input.img`), are described in
[TESTING.md](TESTING.md#images). `bench.img` belongs to the measurements
([BENCH.md](BENCH.md)).

### Test disks

Every run boots a hard disk image of its own as C: (the size follows
the files; only the main run has a floppy, `floppy.img` in A:, for
HDTEST's BIOS read). `scripts/mkimages.sh` puts the same files on
all of them, the "test set": the kernel, the system DLLs and programs,
the fonts, every test program, the configuration (`SYSTEM.INI` and the
registry with `TESTDRV.INF` installed) in `C:\`, and the tests that need
a folder of their own in it (`C:\FS`, `C:\TT`, `C:\VIDEO`, `C:\PACK`,
`C:\W4G`). A disk differs from the others in its `AUTOEXEC.BAT` and, for
a few, in its configuration (the WDM disks have a driver installed). To
add a test:

1. build its program in `make images` (the `images:` prerequisites in
   the `Makefile`) and add it to `set_files` in `scripts/mkimages.sh`, or
   copy it into a folder of the test set there if it needs one;
2. add its `/T` line to the `AUTOEXEC.BAT` of the disk whose run should
   start it (the `disk NAME.img -- lines...` calls), or add a new disk
   with a `disk` call of its own;
3. add its PASS line to the run's list in `scripts/test-qemu.sh` (a new
   disk needs a run there, in one of the groups);
4. if it is useful on a laptop too, add it to `tests` in
   `scripts/mksystem.sh` (`C:\TESTS` on the system disk).

Useful when debugging:

- `REPEAT=40 PROFILES=pentium3 bash scripts/test-qemu.sh`: catch rare
  hangs; `QEMU=` another binary, `LOGS=` the log folder;
- `scripts/vxd-survey.sh DIR`: run each VxD from a folder (a local
  Windows 98) and see which services it is missing; with `--iosubsys`
  each goes to `SYSTEM\IOSUBSYS` and the kernel's IOS loads it; last
  results in [VXD-SURVEY.md](VXD-SURVEY.md);
- in `/T` mode the kernel log goes to the QEMU debug console
  (`-debugcon file:...`); do not use `/T` on real hardware.

win98rw's own switches (`W98RW_*`: disk and sound drivers, logs, test
switches) are kept in the registry, `HKLM\Software\win98rw\Settings`,
and set on the Control Panel's win98rw Settings page; `SET W98RW_NAME=value`
before `W98RW` (the kernel's) or `W32RUN` (the others) wins over the
registry. The list and how to add one: [SETTINGS.md](SETTINGS.md).
`BLASTER` stays a DOS variable (the Sound Blaster node for CONFIGMG; the
card's address, IRQ and DMA for WINMM and DOS programs).

## CI

CI has two levels. Both use `.github/workflows/build-test.yml`, one
build booted in QEMU: it builds the container (the compiler and QEMU
layers are cached in GitHub Actions; the first build takes about half an
hour), caches FreeDOS and runs `make test` (the host tests and
`scripts/test-qemu.sh`) for its build, groups of runs and profiles.

**The quick check** (`.github/workflows/ci.yml`, workflow `CI`) runs on
every PR and every push to `main`, in about 6 minutes: the Pentium MMX
build, its host tests and the `main` group on the Pentium MMX profile
only (`PROFILES=pentium`), plus the loader's refusal on the 486. It does
not measure. Artifacts: `win98rw-images-pmmx`, `win98rw-system-pmmx`.

**The VirtualBox disk** (`.github/workflows/vdi.yml`, workflow `VDI`)
runs by hand only (Actions → VDI → Run workflow): it builds nothing,
takes `system.img` of the chosen CPU build from the newest successful
quick check or full run of the branch (or from the run given), converts
it with `qemu-img` and uploads `win98rw-system-vdi-<cpu>` with
`system.vdi`, in about a minute.

**The full run** (`.github/workflows/full.yml`, workflow `Full`) has
every build, every group of runs, Wine's tests and the measurements
against Windows 98 and the previous full run. It runs:

- by hand: Actions → Full → Run workflow, on `main` or any branch (a
  change that may cost speed, or touches what only the 486 build, the
  other sound chips, the chip drivers, USB or Wine's tests check, should
  get one before it is merged);
- on a release tag `v*` (prepare a release by tagging a commit that has
  passed a full run, or run one on the tag);
- after every 10 merges into `main`: the `full-every` job of the quick
  check on `main` counts the commits since the commit of the last
  finished full run on `main` (PRs are squash-merged, so one commit is one
  PR) and starts the full run when there are `FULL_EVERY` (10) or more,
  unless one is already queued or running. Its job summary says how many
  merges are left. A full run is never cancelled by a newer push.

| Job of the full run | Build | `TEST_GROUPS` | Also | Artifacts |
|---|---|---|---|---|
| `486` | 486 | `main` | `make bench` on the 486 profile | `win98rw-images`, `win98rw-system`, `bench-results` |
| `pmmx` | Pentium MMX | `main` | `make bench` on the Pentium MMX profile | `win98rw-images-pmmx`, `win98rw-system-pmmx`, `bench-results-pmmx` |
| `p2` | Pentium II/Crusoe | `main` | `make bench` on the Pentium III profile | `win98rw-images-p2`, `win98rw-system-p2`, `bench-results-p2` |
| `486 sound` | 486 | `sound` | | `win98rw-logs-sound` |
| `486 video, system, usb, wine` | 486 | `video system usb` | `make winetest dxlog` | `win98rw-logs-video` |

The measuring jobs download `bench-results` of the newest finished full
run on `main` that has them for the same build and put the table against
Windows 98 and that run into the job summary ([BENCH.md](BENCH.md)): a
metric behind Windows 98 is listed in a red box with an error annotation,
a regression against the previous full run in a yellow box. Look at
the summary of each full run; the run stays green either way. What the
artifacts hold: [TESTING.md](TESTING.md#images).
