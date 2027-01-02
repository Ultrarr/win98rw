# How the code is organised

A map of the repository: how the system boots, where each module lives,
how everything is built and tested. What is done and what is left:
[PLAN.md](PLAN.md). Running it by hand: [TESTING.md](TESTING.md). The
third-party programs that were run: [GAMES.md](GAMES.md).

<a id="kernel"></a>[`kernel/`](structure/kernel.md) · <a id="w32"></a>[`w32/`](structure/w32.md) · <a id="w16"></a>[`w16/`](structure/w16.md) · [Automatic tests](structure/tests.md) · [Focused builds](BUILD.md#focused-builds-and-tests)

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
   from V86, the V86MMGR buffer, EMS's device header and the global V86
   data that VxDs and the kernel took during initialisation (up to 16 KiB;
   the kernel tells the loader how much).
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
   program code: the system DLLs need no locks. When a quantum ends inside a DLL, the kernel
   puts breakpoints (DR0–DR3) on the return addresses to the program that it finds on the thread's stack, so the others
   run as soon as the call is over (`ret_arm` in `kernel/dpmi/threads.inc`). Without debug registers (86Box by default) or
   with a program's own watchpoints it is made up for only when `SendMessage` or a drawing call of GDI32 returns to the program
   (vendor API 327h, `take_turn` in `w32/user32/msg.c`, `GDI_TURN` in `w32/gdi32/gdi.h`), when a call of USER32 that makes, changes or
   draws something does (`USER_TURN` in `w32/user32/user.h`), when
   `SetEvent`, `ReleaseMutex` or `ReleaseSemaphore` returns (`K32_TURN` in `w32/kernel32/k32.h`), and
   between the rows of a picture that GDI32 converts or scales (`struct part`). The one exception is the loop
   of `MultiByteToWideChar` and `WideCharToMultiByte` when a program calls
   them, which reads constant tables and touches the program's memory only
   (vendor API 325h, `ct_open` in `kernel/dpmi/threads.inc`).
   A thread interrupted by one of a higher priority gets the rest of its quantum afterwards if it has run less than
   the next of its own priority (`ct_next_wait`), so threads of one priority get [equal parts](BENCH.md#sharing-the-processor).
   A thread that waits for a message or a kernel object (an event, a
   mutex, a semaphore, a thread or process) sleeps in the kernel; the
   thread that runs next is the ready one of the highest priority, and a
   higher-priority thread whose wait ends gets the CPU at the next timer
   tick. When a program's call ends the wait of another thread (vendor API 319h with ECX bit 0, `k32_signal`), that one runs as soon as the call
   is over, if its priority is higher, or equal and it has had [less than its part](BENCH.md#answering-a-busy-program) (`ct_early`).
   The interrupted thread then goes on with the rest of its quantum.
   A key or a mouse event does the same for one thread that waits in GetMessage, the active window's first ([`dpmi_input`](BENCH.md#input-next-to-a-busy-program)).
   KERNEL32 wakes only the threads whose wait the signal ends, by priority and then in the order in which they began to wait (`obj_signal`). `timeBeginPeriod` and the multimedia timers make the timer tick
   faster, as on Windows 98 (vendor API 31Fh).
5. Disks: the kernel drives IDE disks itself, with its own cache and FAT
   file system. DOS programs in every VM reach those drives through
   DOS's redirector interface, Win32 programs straight through the
   kernel. CD-ROM drives use [ISO 9660](cleanroom/isofs.md) through
   [IFSMgr](cleanroom/ifsmgr.md). The kernel also drives supported
   [diskette drives](cleanroom/disk.md#11-diskettes) with long file names.
   DOS and the BIOS serve them with `W98RW_FLOPPY=OFF`, `W98RW_DISK=BIOS`
   or when the kernel cannot take the controller.

### Address space

| Range | What is there |
|---|---|
| 00000000–0010FFFF | VM 1 (DOS): 1 MiB identity mapped + HMA (A20 starts enabled, as under Windows 98). Its first page (00000000–00000FFF, the IVT and BIOS data) is shut to the Win32 programs as on Windows 98: a null pointer there is an access violation (`dpmi_null_*` in `kernel/dpmi.c`); code of the system DLLs, 16-bit modules (their USE32 segments too, W16TEST 114) and VM 1 itself still reach it (the kernel opens the page for one instruction) |
| 00400000–AFFFFFFF | memory of a Win32 process; each process has its own (DPMI, vendor API 300h–304h; committing memory 305h, views of files 306h–308h and reading their pages ahead 326h, closing pages 328h, the CD a missing page is on 329h, room and state of memory 32Ah/32Ch, a message's missing pages 32Dh; threads 310h–315h, the registers of another thread 309h (GetThreadContext/SetThreadContext), exceptions 316h/317h, waiting for messages 318h/319h, handing the CPU to the receiver of a message and back 31Ah/31Bh, the scheduler's read-only hint page 31Ch, thread priorities 31Dh, the program with the active window 32Eh; INT 21h of 16-bit code to W16HOST 31Eh; the multimedia timers' resolution 31Fh); pages get memory on first touch: committed pages are sure to, reserved ones (stacks, heap arenas, `MEM_RESERVE`) while there is some |
| 6A000000, 6B000000, 6B400000, 6C000000 | DDRAW.DLL, DSOUND.DLL, DSDMO.DLL, D3DIM.DLL (in process memory, a copy for each process) |
| 72000000, 72800000 | D3DRM.DLL, D3DXOF.DLL (in process memory, a copy for each process) |
| 73000000, 73100000, 73200000, 73300000, 73400000, 73600000, 73800000, 73A00000 | LZ32.DLL, CTL3D32.DLL, TAPI32.DLL, RASAPI32.DLL, OPENGL32.DLL, GLU32.DLL, W98GL.DLL, MSIMG32.DLL (in process memory, a copy for each process) |
| 6D000000, 6D200000 | DINPUT.DLL, DINPUT8.DLL (in process memory, a copy for each process) |
| 6E000000, 6E100000, 6E200000, 6E300000 | DSETUP.DLL, DPLAYX.DLL, DPLAY.DLL, DPNET.DLL (in process memory) |
| 6F000000 | D3D8.DLL (in process memory, a copy for each process) |
| 6F800000 | D3D9.DLL (in process memory, a copy for each process) |
| 70000000, 70200000, 70400000, 70600000, 70800000, 70A00000, 70C00000 | MSVFW32.DLL, AVIFIL32.DLL, MSACM32.DLL, MCIAVI32.DLL, QUARTZ.DLL, MPGFILE.DLL, AMSTREAM.DLL (in process memory, a copy for each process) |
| 70E00000 | SHDOCVW.DLL (in process memory, a copy for each process) |
| 71000000, 71200000, 71400000, 71600000 | DMUSIC.DLL, DMSYNTH.DLL, DMIME.DLL, DMLOADER.DLL (in process memory, a copy for each process; 71800000–71E00000 kept for the other DirectMusic DLLs) |
| 78000000 | MSVCRT.DLL (in process memory) |
| 78100000 | CRTDLL.DLL (forwarders to MSVCRT.DLL) |
| B8000000–BFFFFFFF | shared area of the system DLLs, one copy for all processes. Shared heap and memory blocks from B8000000, the DLLs at the top. [VirtualAlloc with flag 08000000h](testing/win32.md#shared-virtualalloc-on-windows-98) uses page-aligned blocks here (304h). VirtualQuery reads consecutive pages with the same commit state (322h), and the memory block an address lies in, here or in the process's memory (323h: EBX the address, ESI 0 or another process's address space plus 1; EDX 1 and EBX/ECX the block's start and size, or EDX 0 and the free span up to the next block). ReadProcessMemory and WriteProcessMemory of another process copy between two address spaces in the kernel (324h). GetWriteWatch asks which pages of a range were written (32Bh, `common/vendor/process.h`). |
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
| F0000000–FF7FFFFF | device memory mapped by the kernel (frame buffers); at the end, memory it fills by pages (cache headers, LDTs) |

The bases are set in [mk/](../mk/) (`--image-base`).

A DLL that does not fit at its base is relocated into process memory and
is no longer shared.

## Directories

| Path | What | Language, compiler |
|---|---|---|
| `loader/` | `W98RW.COM`, the loader started from DOS (`w98rw.asm`); `mbr.asm`, the boot record of the system disk and, with `-DSETUP`, of the setup medium | NASM |
| `kernel/` | `W98RW.SYS`, the kernel that replaces VMM32 | C + NASM, `i686-elf-gcc` |
| `common/` | [vendor function numbers](../common/vendor/) shared by the kernel and callers, and code shared with the host tools, including `reg.c` registry tree and REGEDIT4 text, `creg.c` CREG hive files, `ini.c` INI files, `putfile.h` replacing and deleting files without losing one (FM, SHELL32 and W98AGENT), `regstore.c` the registry for the tools (the live one or hive files), `stdvga.c` the standard PCI display adapter of a card without a driver ([configmg.md](cleanroom/configmg.md#a-display-adapter-without-a-driver)), `joy.c` decoding the game port's timing, `joymap.c` the axes of each joystick type, scaling with the calibration, `lz4.c` LZ4 blocks (the desktop's image, the serial test link), `isasound.c` the ISA sound card's resources from `BLASTER` and `W98RW_WSS`, `vidmode.h` the `W98RW_VIDEO` value, `mask.h` file names against `*` and `?` | C |
| `w32/` | the Win32 layer: `W32RUN.COM` and the system DLLs | C, `i686-w64-mingw32-gcc` |
| `ntkern/` | the WDM layer ([WDM.md](WDM.md)): `vxd/` `NTKERN.VXD` (PE loader for ring 0), `ntoskrnl/` `NTOSKRNL.EXE` (Ke, Io, Ob, Mm, Rtl, registry, HAL code; `wine/iomgr.c` from Wine), `hal/` `HAL.DLL` (forwarders), `pci/` `PCI.DLL` (forwarders, for AGP GART miniports), `reactos/include/` stand-ins for two ReactOS headers, `reactos/patches/` our changes to the ReactOS sources, `portcls/` PortCls's MPU-401 and FM synthesizer miniports (ours, the FM engine is `w32/winmm/fm.c`); `KS.SYS`, `PORTCLS.SYS` and `DRMK.SYS` are built from ReactOS sources that `scripts/reactos.sh` fetches | C, NASM; `NTKERN.VXD` with `i686-elf-gcc`, the PE modules with `i686-w64-mingw32-gcc` and the DDK headers |
| `w16/` | `W16HOST.DLL`: Win16 host for native 16-bit display and sound drivers and for the 16-bit DLLs of Win32 programs | C + GAS |
| `shell/` | `SHELL.EXE` (`shell.c`, `shell.rc`; `selftest.h` is `SHELL /T`) and `SHELL.INI` | C (MinGW) |
| `apps/` | `app.h` what these programs and `SHELL.EXE` share in place of a C runtime (memory copies, resource strings, functions of DLLs loaded on demand); `fm/` `FM.EXE` and `FM.INI`; `dosprmpt/` `DOSPRMPT.EXE/.DLL` (`selftest.h` is `DOSPRMPT /T`); `w98agent/` `W98AGENT.EXE`, the serial test agent, and `W98AGENT.INF` ([W98LINK.md](W98LINK.md)) | C (MinGW) |
| `tools/` | system utilities: `setup/` `SETUP.EXE`, the installer ([SETUP.md](SETUP.md)); `control/` `CONTROL.EXE` (`control.c` the window, its pages, the Device Manager and a device's properties sheet; `settings.c` settings in the registry and the device list), `drvinst/` `DRVINST.EXE` (`inf.c` INF parser, `install.c` installer, `dosedit.c` AUTOEXEC.BAT/CONFIG.SYS/INI-field edits, `inf/` win98rw's own `KS.INF`, `WDMAUDIO.INF` and other system INFs drivers include, `szdd.c` expands `COMPRESS.EXE` files, `match.c` driver pack index and ranking, `hwscan.c` PCI and PnP BIOS devices, `dirlist.c`, `main.c` command line; also built for the host; [DRIVERPACK.md](DRIVERPACK.md)), `newvm/` `NEWVM.COM`, `w98sync/` `W98SYNC.EXE`, the DOS loader that takes changed files over the serial port before the kernel starts (Open Watcom, [W98LINK.md](W98LINK.md#updating-the-disk)), `wininit/` `WININIT.EXE`, the DOS program that replaces files that were in use before the kernel starts (Open Watcom, [cleanroom/wininit.md](cleanroom/wininit.md)), `w98link/` `w98link.exe`, the other computer's end of the serial test link (C#, `build.cmd`, [W98LINK.md](W98LINK.md)), `dosmouse/` `DOSMOUSE.COM` (INT 33h on the BIOS, for DOS programs without the desktop, [VCPI.md](VCPI.md#the-mouse)), `subst/` `SUBST.COM` ([SUBST drives](cleanroom/subst.md)), `start/` `START.COM` (starts a Windows program or document from a DOS window, `/W` waits, [cleanroom/winexec.md](cleanroom/winexec.md)), `w32probe/` `W32PROBE.EXE` (measurements), `w98bench/` `W98BENCH.EXE` and `W98BNCHX.EXE` (the benchmark to run on a real laptop in Windows 95/98 and in win98rw, [BENCH.md](BENCH.md#on-a-real-laptop)), `diskbg/` `DISKBG.EXE` (what a program keeps of the CPU while the disk cache is written back, [BENCH.md](BENCH.md#the-disk-by-interrupt)), `nlprobe/` `NLPROBE.EXE` (DirectDraw's local and nonlocal video memory and the ATI drivers' GART values, Windows 98 and win98rw, [AGP GART](testing/gart.md#agp-gart-on-86box)), `nohal/` `NOHAL.EXE` (DirectDraw's answers with a display driver that has no HAL, Windows 98 and win98rw, [display.md](testing/display.md#a-driver-without-a-directdraw-hal)), `vddprobe/` `VDDPROBE.EXE` (Win16: the VDD's PM API replies 85h, BFh, 8Dh, [vdd.md](cleanroom/vdd.md#displayinfo-on-windows-98-se)), `vdsprobe/` `VDSPROBE.EXE` (Win16: the Virtual DMA Services answer to INT 4Bh AX=8102h, GlobalAlloc's AX and DX, the ESS AudioDrive VxD's configuration call, [vds.md](cleanroom/vds.md)), `dosprobe/` `DOSPROBE.EXE` (Win16: what GlobalFree and GlobalDOSFree do with GlobalDOSAlloc's DOS memory, [sound.md](testing/sound.md#yamaha-ds-xg-ymf744-on-86box)), `lfnprobe/` `LFNPROBE.EXE` (Win16: the long file name functions of INT 21h, [win16-thunks.md](cleanroom/win16-thunks.md#41-long-file-names)), `timeprob/` `TIMEPRBD.EXE` and `TIMEPRBW.EXE` (DOS and Win16: the times of an open file, [lfn.md](cleanroom/lfn.md#the-times-of-an-open-file)), `devprobe/` `DEVPROBE.EXE` (the display adapter's hardware and driver keys and `EnumDisplayDevices`, Windows 98 and win98rw, [display-ids.md](testing/display-ids.md)), `smartprobe/` `SMRTPROB.EXE` (what `SMARTVSD.VXD` answers to SMART requests, Windows 98 and win98rw, [drivers.md](testing/drivers.md#smart-through-smartvsd)), `dxlog/` the DirectX call logger (`gen.py` makes its wrappers from the headers, `summary.py` counts a log by DirectDraw feature), `fpscount/` the [frame counter](directx/framerate.md#on-windows-95-and-98) as a `DDRAW.DLL` for Windows 95 and 98. More probes that run on Windows 98 and win98rw: those in the [test tables](structure/tests.md); of DirectDraw and the display (`flipprobe/`, `fsprobe/`, `gamprobe/`, `lockprobe/`, `lostprobe/`, `coopwin/`, `ddrules/`, `modeprobe/`, `palprobe/`, `vmprobe/`, `d3dprobe/` ([d3dhal.md](cleanroom/d3dhal.md)), `vsprobe/`, `wclprobe/`: [display.md](testing/display.md), [ddraw.md](directx/ddraw.md)), of Win16 display drivers (`dibprobe/`, `diprobe/`, [`nefix/`](../tools/nefix/README.md): [win16-display.md](cleanroom/win16-display.md)) of DirectSound (`dsprobe/`: [sound.md](testing/sound.md#deferred-3d-settings-and-focus-against-windows-98-se); `dscost/`, what its calls, the mixer and the DirectMusic synthesizer cost: [sound.md](testing/sound.md#the-cost-of-directsound-calls-against-windows-98-se)) and of MCI (`cdaprobe/`, `mciprobe/`: [sound.md](testing/sound.md)). Build tools: `bench/bench.py` measurement table, `qprof/` profiler for QEMU (`qprof.c` plugin, `qprof.py` report), `codeorder.py` puts the functions the desktop uses together in GDI32, USER32 and KERNEL32 (their `order.txt`, [BENCH.md](BENCH.md#the-desktops-code-on-fewer-pages)), `mkreg/` hives from a .REG file, `mkvxd.py` ELF to LE, `xdkgen.py` expands ReactOS's header templates, `spec2def.py` export tables from ReactOS `.spec` files, `mkres.py` generates GUITEST's icon and bitmap, `mkcp.py` code page tables, `mkfon.py` .FON fonts, `drvsurvey.py` driver pack compatibility survey ([DRIVERPACK-SURVEY.md](DRIVERPACK-SURVEY.md)), `apigap.py` our DLLs' exports against a local Windows 98's and against what programs import ([API gaps](testing/win32.md#api-gaps)), `w32stubs.py` writes `w32/kernel32/stubtab.c` for the loader's soft stubs, `winelate.py` the late-bound imports of Wine's system DLL tests ([directx/winetest.md](directx/winetest.md#the-system-dlls-tests)), `mkntdef.py` the export table of `NTOSKRNL.EXE`, `bdfsubset.py` cuts the BDF fonts to our code pages, `mkavi.py` the shell's animations ([icons](../icons/README.md#animations-avi)), `w16spec.py` the Win16 entry point table `w16/spec16.c`, `wineskip.py` leaves out the parts of Wine's tests listed in `tests/wine/skip.lst` | C, NASM, Python |
| `tests/` | DOS and Win32 test programs, `TESTVXD.VXD`, host tests (`host/`), test INFs and driver pack fixtures (`drivers/`), registry; `wdm/`: the test WDM drivers `TESTWDM.SYS` and `AC97WDM.SYS` with their INFs; `wine/`: the runner and build support for Wine's conformance tests (`late.c`, `late.lst`, `tree.h`: the system DLLs' tests built in Wine's tree; `skip.lst`, `edit.lst`: parts left out and set-up changed for Windows 98) | NASM, C, C++ |
| `icons/` | the system's icons (`.ico`, 32x32 and 16x16 in 16 and 256 colours), mouse pointers (`cursors/`, `.cur`/`.ani`), COMCTL32 toolbar strips (`toolbars/`, `.bmp`) and the shell's animations (`avi/`), resources of USER32, SHELL32, COMCTL32 and our programs, see [../icons/README.md](../icons/README.md) | ICO, CUR, BMP, AVI |
| `fonts/` | sources of the screen fonts (Terminus Font, SIL OFL 1.1), see [NLS.md](NLS.md) | BDF |
| `scripts/` | toolchain, QEMU, FreeDOS, the disk images (`mkimages.sh`, `mksystem.sh`), the setup medium (`mksetup.sh`), running tests, measurements and the profiler (`qprof.sh`, `codeorder.sh`), the test videos (`mkvideo.sh`, needs FFmpeg, run by hand) | bash, Python |
| `dev-scripts/` | developer tools outside the build and CI, e.g. `nfs2bench/` (Need for Speed II SE speed of a branch, [README](../dev-scripts/nfs2bench/README.md)), `ddcost/` (cost of the DirectDraw calls games make, [README](../dev-scripts/ddcost/README.md)) | bash, Python, C |
| `86box/` | 86Box profiles for the main laptops | cfg |
| `docs/` | documentation, see [README.md](README.md) | |
| `LICENSES/` | license texts of third-party code other than GPL-2.0 (see [../THIRD_PARTY.md](../THIRD_PARTY.md)) | |

### Optional device modules

`w32/drivers/` builds the chip sources listed under [GDI32 and WINMM](structure/w32.md) into [separate DLLs](BUILD.md#optional-device-modules). The host
keeps the screen or sound stream and passes the module a shared table
of services. KERNEL32 loads the DLL beside the system files under
`DRIVERS`, binds imports and calls `W98RW_Video1`, `W98RW_Wave1` or
`W98RW_Midi1`. These private DLLs have no process entry point. A failed
first probe releases the image immediately. A successful probe keeps
the DLL shared so that its function pointers stay valid across programs.
Change the entry name when changing the corresponding ABI.

## Build

The [Dockerfile](../Dockerfile) builds the CI environment. The same
[local tools](BUILD.md#local-tools) can run the build outside it. For the
Linux environment see [host packages](../scripts/deps.sh),
[compilers](../scripts/toolchain.sh) and [QEMU](../scripts/qemu.sh).
Grouped targets require GNU Make 4.3 or later.

The [Makefile](../Makefile) includes [mk/toolchain.mk](../mk/toolchain.mk)
for CPU selection, flags and object rules, and [mk/rules.mk](../mk/rules.mk)
for the rule templates: `window`, `console`, `dll`, `crt`, `vxd`, `dosbin`,
`dosc` and `ow` for one program or driver each, `system_dll` for our DLLs.
Add a file with one template line and use a rule of its own only when none
fits. Make's built-in rules are off. The subsystem rules live in
`mk/kernel.mk`, `mk/win16.mk`, `mk/win32.mk`, `mk/directx.mk`, `mk/media.mk`,
`mk/drivers.mk`, `mk/wdm.mk` and `mk/apps.mk`. Guest probes, host checks
and disk dependencies are in `mk/tests.mk`, `mk/host.mk` and `mk/images.mk`.

| `make` target | What it does |
|---|---|
| `all` (default) | all programs and disk images; `CPU=pmmx` or `CPU=p2` for the Pentium MMX or Pentium II/Crusoe build in `build/pmmx/` or `build/p2/` ([BUILD.md](BUILD.md)); every target takes `CPU=` |
| `help` | lists [focused build and test targets](BUILD.md#focused-builds-and-tests) in `scripts/modules.mk` |
| `cpus` | `images` of all three CPU builds |
| `images` | the test disks (`scripts/mkimages.sh`) and the `system.img` system disk (`scripts/mksystem.sh`), all made by `scripts/disk.sh`, in `build/`; what each image holds: [Images](testing/boot.md#images) |
| `system` | the same; `SYSTEM_MB=n` sets the size of `system.img`, `VCREDIST=1` adds the Visual C++ runtime installers ([VCREDIST.md](VCREDIST.md)), `DRIVERPACK=1` the driver pack ([DRIVERPACK.md](DRIVERPACK.md)) |
| `setup` | `system-only` and `setup.iso`, the [setup medium](SETUP.md) for a CD or a USB stick, with the same options; `images` makes it too |
| `system-only` | build the shared prerequisites and pack only `system.img` with the same options for [manual checks](TESTING.md) |
| `test` | `all` + `hosttest` + QEMU test groups (`scripts/test-qemu.sh`, see [Tests](#tests)) |
| `hosttest` | [C tests](structure/tests.md#host-tests) with ASan/UBSan by default, GCC static analysis of selected kernel files and Python tests for CI reports, settings and the driver survey |
| `dxlog` | the DirectX call logger in `build/dxlog/` (`tools/dxlog/`, [directx/dxlog.md](directx/dxlog.md)): `DDRAW`, `DSOUND`, `DINPUT`, `DINPUT8` that log a program's calls and pass them on, to put next to a game |
| `fpscount` | the [frame counter](directx/framerate.md#on-windows-95-and-98) for Windows 95 and 98, `build/fpscount/DDRAW.DLL` |
| `winetest` | `images` + Wine's conformance tests for DirectX and the system DLLs in QEMU (`scripts/winetest.sh`, [directx/winetest.md](directx/winetest.md)); `scripts/winetest-ref.sh` runs them on a local Windows 98 |
| `bench` | `images` + speed and memory in QEMU against Windows 98 (`scripts/bench.sh`, [BENCH.md](BENCH.md)); `scripts/bench-win98.sh` measures a local Windows 98 the same way |
| `clean`, `distclean` | remove build output (`distclean`: all of `build/`, including FreeDOS) |

How the parts are built:

- kernel: C and NASM objects, optimized together at the link with
  `kernel/kernel.ld`, `kernel.map` next to it, checked by
  `tools/kerninit.py` ([its memory](structure/kernel.md#memory));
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

Find a program and its source in [Automatic tests by subsystem](structure/tests.md).
Use [focused builds and tests](BUILD.md#focused-builds-and-tests) for one component.

`make test` runs the host tests, then `scripts/test-qemu.sh`, which boots
the images in QEMU: the runs are in `scripts/runs/`, one file for each
group, the machine and the checks they share in `scripts/guest.sh`. The scripts that measure one probe share `scripts/probe.sh`, the ones that try many disks `scripts/fatcase.sh`. `scripts/qemulib.py` holds QEMU's sockets and screen dumps for the Python ones. Each test program runs with the `/T` switch and
writes `NAME: PASS` to the QEMU debug console (port E9h) or powers the
machine off with an error code. The script checks the exit status and
the expected log markers, including the standalone VCPI test and both
TTTEST modes. `TEST_GROUPS` selects groups of runs (all by default).
For example, `make test TEST_GROUPS=usb` selects the USB group.

| Group | Runs |
|---|---|
| `main` | `test.img` as the IDE disk C: with `floppy.img` in A: and a Sound Blaster 16, on three profiles: 486/20 MiB, Pentium MMX/32 MiB, Pentium III/64 MiB. `scripts/qemu-input.py` types DITEST's keys and moves its mouse, and presses Ctrl+Esc and the Windows key for `SHELL /T`, through the QEMU monitor, `scripts/wavcheck.py` looks for the tests' tones in QEMU's recording of the card, `fsck.fat` checks the copy of C: the run wrote to, and `scripts/klogcheck.py` compares the kernel's `C:\W98RW.LOG` on it with the debug console. A build for a newer CPU is also started on the CPU below it, where its loader must refuse. The Pentium MMX profile also boots USB copies with `UMB=AuTo`, checks BIOS access, and verifies that neither swap nor logging changes files on the stick. It also runs the [two-boot FAT16 check](cleanroom/fatfsd.md#repeat-the-fat16-test) and the [FAT12 and FAT32 check](cleanroom/fatfsd.md#fat12-and-fat32) |
| `usb` | `usb.img` with a USB mouse, keyboard, flash drive and FTDI serial adapter: UHCI on the 486/20 MiB and Pentium III profiles, OHCI on the Pentium III profile (`USBTEST`, [USB.md](USB.md#tests)); `scripts/qemu-input.py` moves the mouse, types and pulls the stick out and back, `scripts/usbser-peer.py` is the far end of the serial line, `fsck.fat` checks the stick |
| `serial` | `serial.img` with QEMU's COM1 on a socket, on the 486/20 MiB and Pentium III profiles, also run by `main` when those profiles are selected (`SERTEST`, `SERDOS`, `W98AGENT`, [SERIAL.md](SERIAL.md#tests), [W98LINK.md](W98LINK.md#tests)); `scripts/serpeer.py` is the far end: it echoes 32 KiB back, then drives the agent with `scripts/w98link.py`; restarts by the watchdog, after a panic and by breaks (`scripts/serbreak.py`, [SERIAL.md](SERIAL.md#restarts)); `sync-pentium3` updates a disk twice through `W98SYNC` ([W98LINK.md](W98LINK.md#updating-the-disk)) |
| `wininit` | a small disk whose [WININIT.INI](cleanroom/wininit.md#tests) replaces and deletes files before the kernel starts, also run by `main`; alone: `make test-wininit` |
| `fm` | two small disks for [FM's copy and move](testing/shell.md#fm-copy-and-move-failures) (`FMTEST`) and [SHFileOperation's](testing/shell.md#shfileoperation-copy-and-move-failures) (`SHFTEST`), D: by the kernel, by the FAT driver and on a disk that fails its writes, also run by `main`; alone: `make test-fm` |
| `sound` | `sound.img` (`SNDTEST`, `DSTEST` and `RECTEST`, each twice, `SNDGAP` and `DMTEST`) with QEMU's `cs4231a` and `AC97` and an `adlib` for FM, on the 486 and Pentium III profiles; once more with no sound device, for the PC speaker (under `-icount`, see [PC speaker](testing/sound.md#pc-speaker); its samples come back from the counts the kernel logs, `W98RW_PCSPKTAP`, `scripts/pcspk2wav.py`); `rec.img` (`RECTEST /R`) with `AC97` recording a tone from ALSA's file plugin, when QEMU has ALSA; `wdmsnd.img` with `AC97` on the 486 and Pentium III profiles (`AC97WDM.SYS` on PortCls and KS, `KSTEST` and `DMKSTEST`, then `SNDTEST`, `SNDGAP` and `DSTEST` through WINMM's wdm backend, [WDM.md](WDM.md#sound)); `wdmrec.img` (`RECTEST /R` through the same driver) with the recorded tone, like `rec.img`; `native.img` (`SNDTEST`, `SNDGAP`, `MIDITEST` and `DSTEST` through WINMM's native backend and the test drivers `W16SND.DRV` and `W16MID.DRV`) on the 486 and Pentium III profiles |
| `video` | `video.img` on QEMU's Cirrus Logic card (`KDRVTEST`, `ACCTEST`, `GUITEST`, `DXTEST`, `D3DTEST`, `OVLTEST`, also as the older Cirrus chips and with DirectDraw on the HEL) and `ati.img` on its Radeon 7000 (`ACCTEST`, `D3DTEST`); `dispdrv.img`, booted twice on the standard VGA (the [display driver of the driver key](cleanroom/vdd.md#loading-the-installed-driver) and its fallback); `scripts/cursorshot.py` checks the hardware cursor in a screenshot; `wdm.img` with QEMU's `edu` device on the 486 and Pentium III profiles ([WDMTEST](WDM.md#tests), [GARTTEST and HALTEST /N](testing/gart.md) using the test miniport) |
| `system` | `system.img` as the primary IDE disk: it must reach the shell on the 486 and Pentium III profiles (`scripts/sysboot.py` waits for it and takes a screenshot) and with a CF card's geometry on a BIOS without the INT 13h extensions; then a selection from `C:\TESTS` runs on the Pentium III, and a copy checks [what starts with the desktop](AUTOSTART.md#test). Both profiles also run the [two-boot FAT16 check](cleanroom/fatfsd.md#repeat-the-fat16-test) and the [FAT12 and FAT32 check](cleanroom/fatfsd.md#fat12-and-fat32); `ifs.img` with `ifs-disk.img` as the second IDE disk on the 486 and Pentium III profiles (`IFSTEST.VXD`, `IFSDOS`, `IFSW32`) and `cd.iso` (`scripts/mkiso.py`) in the CD-ROM drive (`CDDOS`, `CDW32`, `LFNDOS`); the `setup` group |
| `setup` | the [setup medium](SETUP.md#tests) installs on small disks from CD and USB, and each starts alone (`scripts/setuptest.py`); alone: `make test-setup` |

The images these runs boot, and the ones for people (`system.img`,
`interactive.img`, `input.img`), are described in
[Images](testing/boot.md#images). `bench.img` belongs to the measurements
([BENCH.md](BENCH.md)).

### Test disks

The integration disks in `scripts/mkimages.sh` boot as C:. The main run
also uses `floppy.img` in A: for HDTEST's BIOS read. The disks share a
test set with the kernel, system DLLs, programs, fonts, common tests,
`SYSTEM.INI` and a registry with `TESTDRV.INF` installed. Some tests have
their own directories (`C:\FS`, `C:\TT`, `C:\VIDEO`, `C:\PACK`, `C:\W4G`).

Each disk gets its own `AUTOEXEC.BAT` and may have extra probes or drivers.
For example, `test.img` loads `SYSTEM\IOSUBSYS\IOSTEST.VXD`. When updating
a test disk by hand, keep this driver and the kernel from the same build.
The two-boot FAT16 check adds `FATDOS.COM` and `FATW32.EXE` to a copy of
`usb.img`. [Focused tests](BUILD.md#focused-builds-and-tests) stage their
files separately.

Follow these steps to add an integration test.

1. Add the program to `mk/tests.mk` with one line of a template from
   `mk/rules.mk`, such as `$(eval $(call console,MYTEST,tests/mytest.c))`.
   Name the headers only for a program with several sources; the compiler
   records the rest.
2. In `mk/images.mk`, add the program to `image-files` if both the system
   and test disks need it, or to `images` for test disks alone.
   Put it in `set_files` in `scripts/mkimages.sh` or copy
   it into `$tmp/add` just before the relevant `disk` call.
3. Add the command to that disk's `AUTOEXEC.BAT` in the `disk` call.
4. Check its PASS line in the corresponding run in `scripts/runs/`.
   A new disk also needs a run in one of the groups.
5. If it is useful on a laptop too, add it to `tests` in
   `scripts/mksystem.sh` (`C:\TESTS` on the system disk).

Useful when debugging:

- `REPEAT=40 PROFILES=pentium3 bash scripts/test-qemu.sh`: catch rare
  hangs; `QEMU=` another binary, `LOGS=` the log folder;
- `scripts/vxd-survey.sh DIR`: run each VxD from a folder (a local
  Windows 98) and see which services it is missing; with `--iosubsys`
  each goes to `SYSTEM\IOSUBSYS` and the kernel's IOS loads it; last
  results in [VXD-SURVEY.md](VXD-SURVEY.md);
- `scripts/drvcheck.sh [PROFILE...]`: install the driver pack's drivers
  on a copy of `system.img` in QEMU, restart and run a check for each
  device's class ([DRIVERPACK.md](DRIVERPACK.md#installing-on-a-disk-copy));
- in `/T` mode the kernel log goes to the QEMU debug console
  (`-debugcon file:...`); do not use `/T` on real hardware.

win98rw's own switches (`W98RW_*`: disk and sound drivers, logs, test
switches) are kept in the registry, `HKLM\Software\win98rw\Settings`,
and most can be set on the Control Panel's win98rw Settings page. `SET W98RW_NAME=value`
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

**Focused** ([focused.yml](../.github/workflows/focused.yml)) runs by
hand on a selected ref. Choose a [guest suite and CPU](BUILD.md#focused-builds-and-tests).
It reuses the toolchain and the log upload from `build-test.yml`.
The job summary shows failed profiles, the guest check and reproduction
command where available. A failed `fatfsd` run includes the write and
remount logs when present, with the group and profile to repeat both boots.
Wine regressions use the guest's baseline
verdict. Counts of repeated messages refer to lines present in the saved
log, which the guest can truncate. The artifacts keep the original logs.

**The quick check** (`.github/workflows/ci.yml`, workflow `CI`) runs on
every PR and every push to `main`. It builds for Pentium MMX, runs
the host checks and selects `TEST_GROUPS=main PROFILES=pentium`.
The [main runner](../scripts/runs/main.sh) boots the main disk on Pentium
MMX, checks three USB boot cases and tests loader refusal on a 486.
[The disk checks](../scripts/runs/disks.sh) include FAT on Pentium MMX
and a separate WININIT boot on Pentium III. See [profile selection](BUILD.md#focused-builds-and-tests).
The quick run omits benchmarks and the video group, including WDM edu.
It uploads `win98rw-images-pmmx` and `win98rw-system-pmmx`.

**The VirtualBox disk** (`.github/workflows/vdi.yml`, workflow `VDI`)
runs by hand only (Actions → VDI → Run workflow): it builds nothing,
takes `system.img` of the chosen CPU build from the newest successful
quick check or full run of the branch (or from the run given), converts
it with `qemu-img` and uploads `win98rw-system-vdi-<cpu>` with
`system.vdi`, in about a minute.

**Release images** (`.github/workflows/release.yml`, workflow `Release
images`) runs by hand only (Actions → Release images → Run workflow,
with a commit, branch or tag and a CPU build or `all`). It builds
`system.img` of that commit (`make system`, no tests, with `VCREDIST`
and `DRIVERPACK` forced off and a check that the disk has no
`C:\VCREDIST` or `C:\DRIVERS`), converts it to `.vdi` and publishes both
and the setup medium with `SHA256SUMS-<cpu>.txt` as the GitHub pre-release `build-<10-digit
commit>`: `win98rw-<cpu>-<commit>.img`, `.vdi` and `-setup.iso`. Running it again for
the same commit replaces or adds files in that release. Release files,
unlike artifacts, download without a GitHub account
([Downloads without a GitHub account](testing/boot.md#downloads-without-a-github-account)).
About 15 minutes per build.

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
  completed Full on `main` excluding cancelled runs. A failed run also
  resets the count. The job starts Full at `FULL_EVERY` (10) commits,
  unless one is already queued or running. Its job summary says how many
  merges are left. A full run is never cancelled by a newer push.

| Job of the full run | Build | `TEST_GROUPS` | Also | Artifacts |
|---|---|---|---|---|
| `486` | 486 | `main` | `make bench` on the 486 profile | `win98rw-images`, `win98rw-system`, `bench-results` |
| `pmmx` | Pentium MMX | `main` | `make bench` on the Pentium MMX profile | `win98rw-images-pmmx`, `win98rw-system-pmmx`, `bench-results-pmmx` |
| `p2` | Pentium II/Crusoe | `main` | `make bench` on the Pentium III profile | `win98rw-images-p2`, `win98rw-system-p2`, `bench-results-p2` |
| `486 sound` | 486 | `sound` | | `win98rw-logs-sound` |
| `486 video, system, usb, wine` | 486 | `video system usb` | `make winetest dxlog fpscount` | `win98rw-logs-video` |

The measuring jobs download `bench-results` of the newest finished full
run on `main` that has them for the same build and put the table against
Windows 98 and that run into the job summary ([BENCH.md](BENCH.md)): a
metric behind Windows 98 is listed in a red box with an error annotation,
a regression against the previous full run in a yellow box. Look at
the summary of each full run; the run stays green either way. What the
artifacts hold: [Images](testing/boot.md#images).
