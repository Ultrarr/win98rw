# Documentation catalogue

[Short index](README.md) · [Clean-room specifications](cleanroom/README.md)

## Where to start

| Document | What it holds |
|---|---|
| [../README.md](../README.md) | what the project is, what works, how to try and build it, trademarks and license |
| [PLAN.md](PLAN.md) | [Next checks](PLAN.md#next-checks), [tasks A–K](PLAN.md#work-by-area), stages, known problems and decisions |
| [2D and games](plan/games.md), [display drivers](plan/display.md) | Per-task results, dependencies and remaining checks for DirectDraw, GDI, games and installed display drivers |
| [STRUCTURE.md](STRUCTURE.md) | the code: boot, address space and DLL bases, directories and modules, build targets, automatic tests, CI |
| [SETTINGS.md](SETTINGS.md) | win98rw's own switches: the registry key, `SET W98RW_*` overrides, who reads them, the list, how to add one |
| [TESTING.md](TESTING.md) | running it by hand: the images, the system disk, 86Box, checks for the laptops, test error codes |
| [SETUP.md](SETUP.md) | the setup medium for a CD or a USB stick: what it needs, its pages, what it changes on the disk and keeps, limits, how it starts, tests |
| [BUILD.md](BUILD.md) | focused build and test targets, CPU flags, the loader's CPU check and measured gain |
| [GAMES.md](GAMES.md) | the games and other third-party programs that were run: how far each got, what it needed, what is still wrong, what the emulators cannot show |
| [DOSRUN.md](DOSRUN.md) | DOS programs that need DPMI started from the desktop: a DPMI host in every DOS VM, so they run in a DOS window (nested and 16-bit clients, the memory limit, Windows' INT 2Fh calls); the option to unload the desktop as an LZ4 image (memory or disk) instead, with measured switch times |
| [EMS.md](EMS.md) | expanded memory (EMS 4.0) and upper memory blocks for DOS programs: which upper memory pages, the page frame, UMBs linked into DOS, one set per VM |
| [VCPI.md](VCPI.md) | VCPI for DOS extenders that need it (Privateer's JEMM): only when a DOS program has the machine, MS-DOS mode for a program started from the desktop, the functions, the mode switch, `DOSMOUSE.COM`, memory |
| [SOUNDARB.md](SOUNDARB.md) | the sound card shared by DOS programs and Windows programs: one user at a time, who takes it and when it comes back, the vendor API |
| [SWAP.md](SWAP.md) | the swap file: when pages of programs go to disk and come back, what never does, settings, cost |
| [LOW-MEMORY.md](LOW-MEMORY.md) | the least RAM for the desktop and DOS windows, against Windows 95 and 98 SE, and what takes the memory |
| [REGSVR32.md](REGSVR32.md) | how installers finish: `REGSVR32.EXE`, the shell's `Run` and `RunOnce`, our DLLs against the system folder's copies |
| [AUTOSTART.md](AUTOSTART.md) | what starts with the desktop: `load=` and `run=` of `WIN.INI`, the registry, the StartUp folders, `SHELL.INI`; the order, Shift, against Windows 98 SE |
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

### Working on the source

Read the [repository guide](../AGENTS.md) and the guide for the directory
being changed. The [NE tool](../tools/nefix/README.md) has separate instructions.

| Area | Local guides |
|---|---|
| Project | [Documentation](AGENTS.md), [scripts](../scripts/AGENTS.md), [tests](../tests/AGENTS.md) |
| System | [Shared code](../common/AGENTS.md), [kernel](../kernel/AGENTS.md), [NTKERN](../ntkern/AGENTS.md), [Win16](../w16/AGENTS.md), [shell](../shell/AGENTS.md) |
| Win32 | [DLLs](../w32/AGENTS.md), [KERNEL32](../w32/kernel32/AGENTS.md), [USER32](../w32/user32/AGENTS.md), [GDI32](../w32/gdi32/AGENTS.md) |
| DirectX | [DirectDraw](../w32/ddraw/AGENTS.md), [DirectSound](../w32/dsound/AGENTS.md) |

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
