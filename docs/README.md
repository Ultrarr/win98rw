# Documentation

Each fact has one home; the other documents link to it.

## Where to start

| Document | What it holds |
|---|---|
| [../README.md](../README.md) | what the project is, what works, how to try and build it, trademarks and license |
| [PLAN.md](PLAN.md) | status: stages, what is done, what is left, known problems, decisions |
| [STRUCTURE.md](STRUCTURE.md) | the code: boot, address space and DLL bases, directories and modules, build targets, automatic tests, CI |
| [SETTINGS.md](SETTINGS.md) | win98rw's own switches: the registry key, `SET W98RW_*` overrides, who reads them, the list, how to add one |
| [TESTING.md](TESTING.md) | running it by hand: the images, the system disk, 86Box, checks for the laptops, test error codes |
| [BUILD.md](BUILD.md) | the three CPU builds (486, Pentium MMX, Pentium II/Crusoe): flags, the loader's CPU check, measured gain |
| [GAMES.md](GAMES.md) | the games and other third-party programs that were run: how far each got, what it needed, what is still wrong, what the emulators cannot show |
| [DOSRUN.md](DOSRUN.md) | DOS programs that need DPMI started from the desktop: a DPMI host in every DOS VM, so they run in a DOS window (nested and 16-bit clients, the memory limit, Windows' INT 2Fh calls); the option to unload the desktop as an LZ4 image (memory or disk) instead, with measured switch times |
| [EMS.md](EMS.md) | expanded memory (EMS 4.0) and upper memory blocks for DOS programs: which upper memory pages, the page frame, UMBs linked into DOS, one set per VM |
| [VCPI.md](VCPI.md) | VCPI for DOS extenders that need it (Privateer's JEMM): only when a DOS program has the machine, MS-DOS mode for a program started from the desktop, the functions, the mode switch, `DOSMOUSE.COM`, memory |
| [SOUNDARB.md](SOUNDARB.md) | the sound card shared by DOS programs and Windows programs: one user at a time, who takes it and when it comes back, the vendor API |
| [SWAP.md](SWAP.md) | the swap file: when pages of programs go to disk and come back, what never does, settings, cost |
| [REGSVR32.md](REGSVR32.md) | how installers finish: `REGSVR32.EXE`, the shell's `Run` and `RunOnce`, our DLLs against the system folder's copies |
| [GRPCONV.md](GRPCONV.md) | `GRPCONV.EXE`: the program groups old setup programs write to `SETUP.INI` become Start menu shortcuts |
| [DOSGFX.md](DOSGFX.md) | graphics in a DOS window: the virtual VGA (modes 4-6, 0Dh-13h, mode X), emulated planar memory and BIOS, the picture in the window, the keyboard there, the VBE window function and protected-mode table, full screen and back |
| [MOUSE.md](MOUSE.md) | the mouse without a DOS driver: the kernel's PS/2 driver for the desktop, INT 33h in DOS windows, marking, copying and pasting text there |
| [SERIAL.md](SERIAL.md) | the kernel's serial port (16550 UART on COM1-COM4) for a null-modem link: the kernel log and panics out of it, interrupt-driven buffers, RTS/CTS, DOS programs taking the port, vendor API 458h–45Dh, the `serial` test |
| [W98LINK.md](W98LINK.md) | the serial test link: the agent `W98AGENT.EXE`, `w98link.exe` (C#, built with Windows' own .NET Framework compiler) and `scripts/w98link.py` on the other computer, the cable test, the protocol (frames with CRC-32, retries) |
| [USB.md](USB.md) | the kernel's own USB stack: UHCI and OHCI, hubs, HID mice and keyboards, flash drives as disks with hot plugging, CDC-ACM/FTDI/CH340 serial adapters carrying the kernel log (a cable link to another computer), vendor API 450h–455h, the `usb` test |
| [WDM.md](WDM.md) | WDM drivers (`.SYS`): `NTKERN.VXD`, `NTOSKRNL.EXE` and `HAL.DLL`, loaded only when a driver needs them; NTKERN's services for VxDs; what comes from Wine and ReactOS (KS, PortCls); Win32 access; WINMM on a WDM sound driver (wave, mixer, MIDI); the edu and sound tests |
| [WIN98-COMPARISON.ru.md](WIN98-COMPARISON.ru.md) | in Russian: how our design differs from Windows 98's, its advantages, and its drawbacks, current and fundamental |

## Rules

| Document | What it holds |
|---|---|
| [CLEANROOM.md](CLEANROOM.md) | what code may be written from; how behaviour of the original is described in a specification and implemented from it; fault reports |
| [../THIRD_PARTY.md](../THIRD_PARTY.md) | third-party code, fonts and downloads with their licenses; sources used only as references |
| [../README.md#trademarks-and-affiliation](../README.md#trademarks-and-affiliation) | independence from Microsoft, trademarks, no Microsoft files |

Clean-room specifications ([cleanroom/](cleanroom/)): written in words,
from any material; the code is written from them only. Change one only
together with its code.

| Specification | What is written from it |
|---|---|
| [cleanroom/vxd-services.md](cleanroom/vxd-services.md) | VXDLDR, V86MMGR, semaphores, port trapping, IRQ ownership, EBDA; what display and sound VxDs link to: page services, events and time-outs, the SHELL, VWIN32, VTD, VKD, VMD, NTKERN and DirectDraw devices (`kernel/vxdldr.c`, `v86mmgr.c`, `vmmpage.c`, `vmmev.c`, `vxdsys.c`, parts of `vmm.c`, `vpicd.c`, `vm.c`) |
| [cleanroom/vdd.md](cleanroom/vdd.md) | VDD, mini-VDD, VFLATD (`kernel/vdd.c`) |
| [cleanroom/configmg.md](cleanroom/configmg.md) | CONFIGMG: the PCI display devnode, the 16-bit protected mode API, disabled devices, the device status and resources CFGMGR32 gives programs (`kernel/configmg.c`, `w32/cfgmgr32/`) |
| [cleanroom/disk.md](cleanroom/disk.md) | the kernel's own disks: ATA, the cache, FAT, DOS's redirector interface, volume locks, the Win32 file calls (`kernel/ata.c`, `bcache.c`, `fat.c`, `kfs.c`) |
| [cleanroom/ifsmgr.md](cleanroom/ifsmgr.md) | IFSMgr and VCACHE for file system drivers: registration and mounting, requests and parsed paths, Win32, DOS and ring-0 callers, hooks, events, the cache blocks (`kernel/ifsmgr.c`, `vcache.c`, `ifs.h`) |
| [cleanroom/ems.md](cleanroom/ems.md) | LIM EMS 4.0 (INT 67h) as the kernel gives it, the `EMMXXXX0` device, upper memory blocks in DOS's memory chain (`kernel/ems.c`) |
| [cleanroom/winexec.md](cleanroom/winexec.md) | Windows programs started from a DOS window: INT 21h AX=4B00h of a PE or NE file, `START [/W]`, the request the DOS window answers (`kernel/winexec.c`, `apps/dosprmpt/`, `tools/start/`) |
| [cleanroom/apm.md](cleanroom/apm.md) | Power management through the APM BIOS: connecting its 32-bit interface, its events, standby and suspend, `GetSystemPowerStatus`, `SetSystemPowerState`, `WM_POWERBROADCAST`, vendor API 460h–463h (`loader/w98rw.asm`, `kernel/apm.c`, `w32/user32/power.c`, `shell/shell.c`) |
| [cleanroom/gart.md](cleanroom/gart.md) | AGP: the VMM's GART services, Windows 98's chipset GART miniports (`GARTMiniports`, `PCIMP.PCI`) and what they import from `PCI.DLL`, vendor API 464h–467h (`kernel/gart.c`, `ntkern/ntoskrnl/pci.c`, `ntkern/pci/`) |
| [cleanroom/dosclip.md](cleanroom/dosclip.md) | The clipboard of DOS programs: INT 2Fh AX=1700h-1709h, shared with Windows programs through the DOS window (`kernel/vmclip.c`, `apps/dosprmpt/`) |
| [cleanroom/dde.md](cleanroom/dde.md) | DDE: the `WM_DDE_*` messages and their packed parameters between processes, DDEML over them, Program Manager's DDE commands and requests that make Start menu groups, the messages and DDEML for 16-bit programs (`w32/user32/dde.c`, `ddeml.c`, `w32/shell32/progman.c`, `w16/dde16.c`) |
| [cleanroom/debug-api.md](cleanroom/debug-api.md) | The Win32 debugging API: who debugs what, the debug events and their order, exceptions with a debugger (first and last chance, the context), `INT 3` and the single step, memory of another process (vendor API 324h), the just-in-time debugger of WIN.INI `[AeDebug]` (`w32/kernel32/debug.c`, `kernel/dpmi.c`) |
| [cleanroom/lfn.md](cleanroom/lfn.md) | long file names for DOS programs: INT 21h AX=71xxh on the kernel's drives, paths, searches, aliases (`kernel/lfn.c`) |
| [cleanroom/dsfx.md](cleanroom/dsfx.md) | DirectSound 8 effects: `SetFX`, `GetObjectInPath`, `AcquireResources`, the processed copy in the mixer, the nine standard DMOs (chorus to Waves reverb) with their COM interfaces, parameters, envelopes and integer sound processing (`w32/dsound/fx.c`, `w32/dsdmo/`) |
| [cleanroom/isofs.md](cleanroom/isofs.md) | CD-ROM drives: ATAPI, the CD-ROM DCB, ISO 9660 and Joliet, MSCDEX for DOS, why Windows 98's CDFS.VXD stays unused (`kernel/ata.c`, `ios.c`, `isofs.c`, `kfs.c`) |
| [cleanroom/ios.md](cleanroom/ios.md) | the I/O supervisor for Windows 98's layered disk drivers: registration, DCBs and calldowns, requests, the kernel's disks as IOS devices, ESDI_506.PDR for the CD-ROM channel (`kernel/ios.c`, `ios.h`, `iosent.asm`) |
| [cleanroom/dioc.md](cleanroom/dioc.md) | `DeviceIoControl` from Win32 programs to VxDs: `\\.\NAME` and `\\.\FILE.VXD`, `W32_DEVICEIOCONTROL`, `DIOCParams` (`kernel/dioc.c`, `w32/kernel32/api.c`) |
| [cleanroom/win16-display.md](cleanroom/win16-display.md) | the Win16 host for display drivers: NE, 32↔16 transitions, KERNEL, DIBENG (`w16/`) |
| [cleanroom/win16-thunks.md](cleanroom/win16-thunks.md) | flat thunks from Win32 programs to their 16-bit DLLs: `QT_Thunk`, `LoadLibrary16`, thunk compiler pairs (`ThunkConnect32`, `FT_Thunk`, `SMapLS`), the Win16 USER/GDI subset with `Death`/`Resurrection`, INT 21h of 16-bit code; what W16HOST's built-in modules give (stubs, the Win16 lock, dialogs, small modules); Win16 tasks; device property pages and the Device Manager (`w32/kernel32/thunk16.c`, `w16/`, `w32/w16run/`, `tools/control/`) |
| [cleanroom/typelib.md](cleanroom/typelib.md) | type libraries in `OLEAUT32.DLL`: the MSFT format, `LoadTypeLib`, `RegisterTypeLib` and the registry keys (`w32/oleaut32/typelib.c`) |
| [cleanroom/szdd.md](cleanroom/szdd.md) | files compressed by `COMPRESS.EXE` (`.DR_`, `.VX_`) on driver disks: the SZDD header and its LZSS (`tools/drvinst/szdd.c`) |
| [cleanroom/setupx.md](cleanroom/setupx.md) | the Windows 95 setup engine's 16-bit SETUPX for INF installers: INF files, logical disks, `GenInstall`, the copy queue, the device installer's `Di*` functions, `InstallHinfSection`, `SUReg*` (`w16/setupx16.c`) |
| [cleanroom/mmsystem-drivers.md](cleanroom/mmsystem-drivers.md) | native Windows 98 sound drivers: the 16-bit installable driver's entry points and messages, what it calls, what its VxD needs from the kernel, MIDI output and the mixer (`w32/winmm/drv16.c`, `w16/user16.c`) |
| [cleanroom/ddhal.md](cleanroom/ddhal.md) | DirectDraw over a display driver's own HAL: the escapes, the 16-bit side, the HAL DLL (`w16/ddhal16.c`, `w32/ddraw/native.c`) |
| [cleanroom/ati-base.md](cleanroom/ati-base.md) | ATI's Windows 98 display driver packages on the Rage Pro, run unchanged: how the driver behaves, the controls on Windows 98 SE and where win98rw differs (`w32/ddraw/native.c`, `hel.c`, `blt.c`, `kernel/dpmivideo.c`) |
| [cleanroom/pens.md](cleanroom/pens.md) | GDI pens as Windows 98 draws them: one-pixel lines and dash styles, wide pens and their nib, wide rectangles, ellipses and rounded rectangles, the polygon fill rule, wide pens in paths, `CreatePen`/`ExtCreatePen`/`GetObject` (`w32/gdi32/pen.c`, `draw.c`, `curve.c`, `obj.c`) |
| [cleanroom/imagelist-stream.md](cleanroom/imagelist-stream.md) | the stream `ImageList_Write` makes and `ImageList_Read` takes back (`w32/comctl32/imagelist.c`) |

## Hardware and measurements

| Document | What it holds |
|---|---|
| [HARDWARE.md](HARDWARE.md) | the test laptops, their chips and tiers |
| [ATI.md](ATI.md) | the ATI cards QEMU and 86Box emulate: PCI IDs, the Windows 98 driver each selects (BASE, EXTRA, SE), closeness to the laptops' Rage Mobility M1 and Mobility Radeon M6 |
| [DRIVERPACK.md](DRIVERPACK.md) | opt-in: a pack of hardware makers' Windows 98 drivers on the system disk (`make system DRIVERPACK=1`) and finding drivers for the computer's devices (`DRVINST /F`, Control Panel): the index, PCI and PnP BIOS ids, the ranking |
| [DRIVERPACK-SURVEY.md](DRIVERPACK-SURVEY.md) | static check of every driver in the pack against our interfaces (VxD services, 16-bit and Win32 imports, WDM, INF directives): what is missing, by class and by how many drivers need it; `tools/drvsurvey.py`, tables in [survey/driverpack-tables.md](survey/driverpack-tables.md) |
| [VXD-SURVEY.md](VXD-SURVEY.md) | Windows 98's own VxDs run one by one under the kernel (`scripts/vxd-survey.sh`): which run, which fail and why, the VMM and device services they miss |
| [VCREDIST.md](VCREDIST.md) | opt-in: Microsoft's Visual C++ runtime installers on the system disk (`make system VCREDIST=1`), where they come from, what they do |
| [BENCH.md](BENCH.md) | speed and memory against Windows 98 in every full CI run: method, metrics, results, games measured by hand, the profiler, the reference image |
| [../86box/README.md](../86box/README.md) | 86Box profiles for the laptops and how they differ from the real ones |

## DirectX, programs, localisation

| Document | What it holds |
|---|---|
| [directx/README.md](directx/README.md) | index of the DirectX documents: background, one document per component, tools, clean-room sources |
| [directx/plan.md](directx/plan.md) | the stages DX-0…DX-10: state and what is left |
| [NLS.md](NLS.md) | code pages, fonts, keyboard layouts, the Russian and English user interface |
| [../apps/fm/README.md](../apps/fm/README.md) | the FM file manager: keys, FM.INI |
| [../fonts/README.md](../fonts/README.md) | where the bitmap fonts come from and their license |

## Keeping the documentation current

| When you | Update |
|---|---|
| finish a notable piece of work | its stage in [PLAN.md](PLAN.md): move it from "Left" to "Done" with the PR number, and check the stage table at the top and "Known problems" (a DirectX stage: the table in [directx/plan.md](directx/plan.md)) |
| add a directory, module, test, DLL base, environment variable or CI job | [STRUCTURE.md](STRUCTURE.md) |
| add a disk image or a check to do by hand | [TESTING.md](TESTING.md) |
| change what is measured, or measure again | [BENCH.md](BENCH.md); if a row changes sides against Windows 98, also the speed lines of [../README.md](../README.md), stage 7 of [PLAN.md](PLAN.md) and the comparison |
| run a game or another third-party program, or fix what one showed | its row in [GAMES.md](GAMES.md) |
| log which DirectDraw features a game uses | its row in [directx/ddraw-games.md](directx/ddraw-games.md) |
| add third-party code, data or a download | [../THIRD_PARTY.md](../THIRD_PARTY.md), in the same pull request |
| describe how a component works | its own document (as in `directx/`); PLAN.md gets only the status and a link |

- Say a thing once and link to it. Before adding a paragraph, check
  that another document does not already hold it.
- Describe what is, not how it came to be: no change logs in the
  documents (the pull requests are the history).
- Documentation, code comments and commit messages are in English. The
  Russian text of the user interface (resources, NLS tables) is product
  localisation and stays as it is. The one exception is
  [WIN98-COMPARISON.ru.md](WIN98-COMPARISON.ru.md), kept in Russian;
  update it in the same pull request when something it describes changes.
