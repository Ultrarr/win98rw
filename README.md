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

The system starts from DOS, like Windows 98 from `WIN.COM`:

- **Our kernel instead of VMM32.** `W98RW.COM` loads the `W98RW.SYS`
  kernel at 1 MiB. The kernel turns on paging (kernel at 0xC0100000, as in
  9x) and continues DOS in VM 1 in V86 mode. Built in: XMS 3.0 (no
  HIMEM.SYS needed), a DPMI 0.9 host (DOS/4GW programs run), several DOS
  machines, each with its own timer, interrupt controller, keyboard and
  screen.
- **Windows 98 VxD drivers.** LE loader, VMM services, built-in VPICD,
  VDMAD, VXDLDR, V86MMGR, CONFIGMG, MMDEVLDR and VDD. The real `SB16.VXD`
  from Windows 98 gets the card as a Plug and Play device, and DOS games
  in a DOS window play sound through it.
- **A Windows 98 registry.** `SYSTEM.DAT`/`USER.DAT` in the 98 format, one
  registry shared by the kernel, drivers and programs; `SYSTEM.INI`; driver
  installation from INF files (`DRVINST.EXE`); `REGEDIT.EXE` with a window
  like the one in 98.
- **Win32.** Our own `KERNEL32.DLL`, `MSVCRT.DLL`, `GDI32.DLL`,
  `USER32.DLL`, `ADVAPI32.DLL`: processes with their own address spaces,
  console, windows, menus, dialogs, resources, standard controls, 8-bit
  graphics through VBE. `COMCTL32.DLL` (common controls and property
  sheets), `COMDLG32.DLL` (open/save dialogs), `SHELL32.DLL`, `OLE32.DLL`,
  `VERSION.DLL`, `WSOCK32.DLL` and `WINSPOOL.DRV` are enough for Winamp
  2.9x and IrfanView 4.44 to run: Winamp plays MP3 with its skin and
  preferences, IrfanView opens BMP and JPEG.
- **Shell and programs.** `SHELL.EXE` (desktop, taskbar, Start menu), the
  `FM.EXE` file manager, the `CONTROL.EXE` control panel, the
  `DOSPRMPT.EXE` MS-DOS window.
- **DirectX (first steps).** `DDRAW.DLL` (DirectDraw 1–7 on a software
  HEL), `DSOUND.DLL` (DirectSound on a software mixer), `D3DIM.DLL`
  (Direct3D 3–7 with a software rasterizer), `WINMM.DLL` with sound on
  Sound Blaster, ESS, WSS, AC'97 and DS-XG.
- **Native Windows 98 display drivers (first steps).** `W16HOST.DLL`
  loads 16-bit NE drivers, with built-in KERNEL and DIBENG; the VDD in the
  kernel accepts mini-VDDs. With the Cirrus driver from Windows 98 the
  driver sets the mode and GDI32 draws fills, copies and text through it.

Detailed status, current work and plans: [docs/PLAN.md](docs/PLAN.md).
How the code is organised: [docs/STRUCTURE.md](docs/STRUCTURE.md). All
documents: [docs/README.md](docs/README.md).

## Building and testing

All you need on your own computer is Docker:

    docker build -t win98rw-tools .
    docker run --rm -v "$PWD:/src" -w /src win98rw-tools make test

On the first build the image compiles the toolchain from source (about
half an hour; versions are in `scripts/toolchain.env` and
`scripts/qemu.env`): GCC 16.2 and binutils 2.47 for `i686-elf` (kernel,
VxDs) and for `i686-w64-mingw32` with mingw-w64 14.0 (Win32, `-march=i486`
by default), NASM 3.02 and QEMU 11.1 for the tests.

`make test` builds FreeDOS from
[freedos-libretto](https://github.com/RabbitRu/freedos-libretto), the
loader, the kernel, the Win32 part and the programs, makes the boot
floppies, a test hard disk and the system disk (`system.img`) in `build/`, and runs `test.img` (with the
IDE disk) in QEMU in three configurations: 486/20 MiB, Pentium MMX/32 MiB,
Pentium III/64 MiB. `make hosttest` separately runs the unit tests of the
registry, INI and driver installer on the host. What each test checks:
[docs/STRUCTURE.md](docs/STRUCTURE.md#tests).

`make bench` boots `bench.img` to the desktop on the same three machines
with QEMU's deterministic clock and compares boot time, memory, idle CPU
load and program start times with Windows 98
([docs/BENCH.md](docs/BENCH.md)).

There are three builds, one per class of processor: `make` for the 486
(runs everywhere, `build/`), `make CPU=pmmx` for the Pentium MMX
(`build/pmmx/`) and `make CPU=p2` for the Pentium II/III and the Crusoe
(`build/p2/`); `make cpus` makes the images of all three. Each loader
refuses a CPU older than its build ([docs/BUILD.md](docs/BUILD.md)).

GitHub Actions does both for each of the three builds on every push and
PR, publishes the floppies as the `win98rw-images` artifact (486 build),
`win98rw-images-pmmx` and `win98rw-images-p2`, and shows the speed tables
in the run summary. For a real laptop, `win98rw-system` (and `-pmmx`,
`-p2`) holds `system.img`, a disk image to write to a CF or SD card in an
IDE adapter: it boots straight into the desktop, no install step. How to
try them in 86Box and on a real laptop: [docs/TESTING.md](docs/TESTING.md).

## Rules

- **Clean-room.** Not a byte of Microsoft code: the code is never
  written from disassembled or decompiled files. DDK/SDK documentation, open
  projects and observed behaviour are allowed. Details:
  [docs/CLEANROOM.md](docs/CLEANROOM.md).
- **No Microsoft files are stored**, neither in the repository nor in CI
  artifacts. Windows 98 is used only locally, as a reference to compare
  against ([docs/BENCH.md](docs/BENCH.md); only the numbers are in the
  repository) and as a source of drivers to test with.
- **Toolchain:** always the latest stable releases.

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
own copyright notices and licenses: Wine's Direct3D Retained Mode code
(LGPL-2.1-or-later, `LICENSES/LGPL-2.1.txt`) and the Terminus fonts
(SIL OFL 1.1, `fonts/OFL.txt`). The FreeDOS kernel and FreeCOM in the disk
images are GPL-2.0-or-later. The full list, with what is only used as a
reference: [THIRD_PARTY.md](THIRD_PARTY.md).
