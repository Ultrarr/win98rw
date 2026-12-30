# win98rw

An open operating system that is binary compatible with Windows 95/98:
drivers (VxDs, 16-bit display drivers) and applications (DOS, Win32). It
builds entirely from source. The main difference from the original: lower
memory and CPU use. Target machines: 486 to Pentium III (Intel, AMD,
Transmeta Crusoe); it is tested on a collection of old laptops
([docs/HARDWARE.md](docs/HARDWARE.md)).

> **Independent project.** win98rw is not affiliated with, endorsed by or
> sponsored by Microsoft Corporation, and it contains no Microsoft code.
> See [Trademarks and affiliation](#trademarks-and-affiliation).

## What works today

The system starts from DOS, like Windows 98 from `WIN.COM`, and boots
from a hard disk or CF card straight into its desktop.

- **Our kernel instead of VMM32.** `W98RW.COM` loads the `W98RW.SYS`
  kernel, which turns on paging and continues DOS in V86 mode. Built in:
  XMS 3.0, up to eight DOS machines, each with a DPMI 0.9 host of its
  own (DOS/4GW games run in a DOS window next to the desktop) and its
  own EMS 4.0 and upper memory blocks, VCPI for a DOS program that gets
  the machine to itself (MS-DOS mode), its own
  IDE disk driver by interrupt, cache and FAT file system with long file
  names for DOS programs too, CD-ROM drives with ISO 9660, Joliet and CD
  audio, a swap file, and its own USB stack (mice, keyboards, flash
  drives, serial adapters).
- **Windows 98 VxD drivers.** LE loader, VMM services and the built-in
  VPICD, VDMAD, VXDLDR, V86MMGR, CONFIGMG, VDD, IOS, IFSMgr and VCACHE
  (file system drivers mount the volumes IOS finds). The real
  `SB16.VXD` gets its card as a Plug and Play device, and DOS games in a
  DOS window play sound through it; Windows 98's layered disk drivers
  load over the kernel's disks.
- **WDM drivers.** `.SYS` drivers load into our own `NTKERN.VXD` and
  `NTOSKRNL.EXE`, only when a device needs them; WDM sound drivers play
  and record through kernel streaming (KS and PortCls from ReactOS).
- **Win16 for drivers.** 16-bit display and sound drivers, the 16-bit
  DLLs of Win32 programs (flat thunks), 16-bit INF installers (SETUPX)
  and drivers' property pages run on our own `W16HOST`; a 16-bit setup
  program runs as a Win16 task of its own.
- **A Windows 98 registry.** `SYSTEM.DAT`/`USER.DAT` in the 98 format,
  shared by the kernel, drivers and programs; `SYSTEM.INI`; drivers
  installed from INF files, found for the computer's devices in an
  optional pack of hardware makers' drivers.
- **Win32.** Our own `KERNEL32`, `USER32`, `GDI32`, `ADVAPI32`, `MSVCRT`,
  `COMCTL32`, `COMDLG32`, `SHELL32`, `OLE32`, `WINMM` and more: processes
  with their own address spaces, threads, structured and C++ exceptions,
  tables of processes, handles, windows and GDI objects that grow on
  demand, [controls](docs/testing/win32.md#syspager) and
  [window messages](docs/testing/win32.md#the-order-of-messages-and-events)
  checked against Windows 98 SE, TrueType fonts
  (FreeType), a desktop in 8 to 32 bpp, sound
  on Sound Blaster, ESS, WSS, AC'97, DS-XG and the PC speaker, or
  through a card's own Windows 98 driver (16-bit or WDM). Every export
  of Windows 98's C runtime is there, and what the other system DLLs
  still lack fails softly, as Windows 98's own stubs do. Winamp 2.9x,
  IrfanView 4.44, 3DMark99 Max, 3DMark2000 and PCMark2002 run; the
  Visual C++ 6.0 and 2005 runtime installers and InstallShield setups
  work.
- **Games.** More than thirty DOS and Windows games have been run, many
  of them installed by their own setup programs: Doom II, Duke Nukem 3D, Warcraft II
  and Privateer among the DOS ones, Diablo, Fallout, Quake II, Dungeon
  Keeper, Need for Speed II and III, Half-Life and Grand Theft Auto
  among the Windows ones. The list, with what does not work yet:
  [docs/GAMES.md](docs/GAMES.md).
- **DirectX 1 to 9.** DirectDraw, DirectSound with capture, DirectInput
  with joysticks, Direct3D 3 to 9 on a software rasterizer, retained
  mode, DirectMusic, Video for Windows, DirectShow and MPEG-1.
- **Display drivers.** Our own 2D drivers (blitter, hardware cursor,
  video overlay) for the Cirrus Logic, C&T, NeoMagic, ATI Mach64 and
  Radeon chips of the test laptops. On selected profiles, Windows 98
  drivers for Cirrus, S3 and ATI draw the desktop and serve DirectDraw
  through their HAL. See the [tested configurations and limits](docs/directx/plan.md#display-driver-checks-in-86box).
- **Shell and programs.** A desktop with wallpaper, a taskbar with a
  Start menu, a notification area and the battery's charge (APM, with
  standby), a two-panel file manager, a control panel with a Device
  Manager and a page for all of win98rw's own settings, a registry
  editor and an
  MS-DOS window (text and the VGA's graphics modes, with the mouse and
  the clipboard; Windows programs start from it too), in English and
  Russian.
- **Speed.** Measured against Windows 98 in every full CI run: the desktop
  comes up in a third to two thirds of the time and takes about a
  third of the memory. Starting a small program, sending messages and
  making file calls are faster. [Creating, painting and closing a window](docs/plan/hardware.md#i-performance)
  also takes less time on all three QEMU profiles. Doom II and Quake II
  run within 1 to 2 % of their speed on
  Windows 98 ([docs/BENCH.md](docs/BENCH.md)).

[Plan and next checks](docs/PLAN.md#work-order) · [System structure](docs/STRUCTURE.md) · [Documentation index](docs/README.md)

## Trying it

The quick and full CI runs publish `system.img`, a disk image with the
whole system, in `win98rw-system-pmmx`. The full run also publishes
`win98rw-system` and `win98rw-system-p2` for the other CPU builds. Write
it to a CF or SD card in an IDE adapter, or attach it to QEMU or 86Box,
and it boots into the desktop; there is no install step. For a disk that
stays in its computer there is an installer on a CD or a USB stick,
`setup.iso` ([docs/SETUP.md](docs/SETUP.md)). Details, the other
images and the manual checks: [docs/TESTING.md](docs/TESTING.md).
Artifacts need a GitHub login; the workflow **Release images** (run by
hand) publishes `system.img` and a VirtualBox `.vdi` of any commit as a
pre-release that downloads without one
([docs/testing/boot.md](docs/testing/boot.md#downloads-without-a-github-account)).

    qemu-system-i386 -cpu pentium3 -m 64 -hda system.img

## Building and testing

With the [local toolchain](docs/BUILD.md#local-tools), run `make help`
for focused checks or `make test` for the QEMU profiles. To build the
toolchain and QEMU in a container instead, use

    docker build -t win98rw-tools .
    docker run --rm -v "${PWD}:/src" -w /src win98rw-tools make test

The first build of the image compiles the toolchain and QEMU from source
(about half an hour). `make test` builds FreeDOS, the loader, the kernel,
the Win32 part and the programs, makes the disk images in `build/` and
runs the tests in QEMU on a 486, a Pentium MMX and a Pentium III;
`make bench` measures speed and memory against Windows 98. There are
three builds, one per class of processor: `make` (486, runs everywhere),
`make CPU=pmmx` and `make CPU=p2`.

- [Focused builds and tests](docs/BUILD.md#focused-builds-and-tests) for one component (`make help`)
- [Manual checks](docs/TESTING.md) with just the system disk (`make system-only`)
- Build targets, tests and CI: [docs/STRUCTURE.md](docs/STRUCTURE.md#build)
- The three CPU builds: [docs/BUILD.md](docs/BUILD.md)
- [Compare Wine test results with Windows 98 SE](docs/directx/winetest.md#user32msg-on-windows-98-se)
- Measurements: [docs/BENCH.md](docs/BENCH.md)

## Rules

- **Clean-room.** Not a byte of Microsoft code: code is never written
  from disassembled or decompiled files, only from specifications, public
  documentation and observed behaviour
  ([docs/CLEANROOM.md](docs/CLEANROOM.md)).
- **No Microsoft files are stored**, neither in the repository nor in CI
  artifacts. Windows 98 is used only locally, as a reference to measure
  against and as a source of drivers to test with.
- **Toolchain:** always the latest stable releases.
- **Documentation, comments and commit messages** are in English.

## Trademarks and affiliation

win98rw is an independent, community-written project. It is not affiliated
with, endorsed by, sponsored by or otherwise connected to Microsoft
Corporation.

- Microsoft, Windows, Windows 95, Windows 98, MS-DOS, DirectX, Direct3D,
  DirectDraw, DirectSound, DirectInput, DirectMusic, Win32 and other
  Microsoft product names are trademarks or registered trademarks of
  Microsoft Corporation in the United States and/or other countries. Other
  product and company names (Winamp, IrfanView, Sound Blaster, Pentium,
  Crusoe and so on) belong to their respective owners.
- These names are used only to describe what win98rw is compatible with.
  Such use does not imply any endorsement or connection.
- The repository and its build artifacts contain no Microsoft code or
  files. Everything is written from public documentation, open projects and
  observed behaviour under the clean-room rules in
  [docs/CLEANROOM.md](docs/CLEANROOM.md). File and DLL names such as
  `KERNEL32.DLL` are kept only because programs look them up by name.
- win98rw does not ship any part of Windows 98. Where a real Windows 98
  driver or other file is wanted (for example `SB16.VXD`), users supply it
  from their own licensed copy of Windows.
- Third-party programs mentioned here (Winamp, IrfanView) are not part of
  win98rw and are distributed under their own licenses.

## License

GPL-2.0-or-later (see `LICENSE`). Third-party code and data keep their
own copyright notices and licenses: Wine's Direct3D Retained Mode code,
the IRP code of the WDM layer and the Win16 and Win32 interface tables,
and FFmpeg's Indeo 3 decoder
(LGPL-2.1-or-later, `LICENSES/LGPL-2.1.txt`) and the Terminus fonts
(SIL OFL 1.1, `fonts/OFL.txt`). The FreeDOS kernel and FreeCOM in the
disk images are GPL-2.0-or-later; `KS.SYS`, `PORTCLS.SYS` and
`DRMK.SYS` there are built from ReactOS sources, `W98TTF.DLL` from
FreeType (under the GPL-2.0), and the Liberation fonts there are under
the SIL OFL 1.1. The full list, with what is only used as a
reference: [THIRD_PARTY.md](THIRD_PARTY.md).
