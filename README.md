# win98rw

An open, compilable operating system aiming at binary compatibility with
Windows 95/98 applications and drivers (including VxD), while using less CPU
and RAM than the original. Targets: 486 to Pentium III class PCs (Intel, AMD,
Transmeta), tested on a collection of retro laptops.

Status: **step 3, first VxDs load.** `W98RW.COM`
starts from DOS like WIN.COM, loads the kernel `W98RW.SYS` to 1 MiB and
jumps to it. The kernel sets up paging (kernel at 0xC0100000, as in 9x),
interrupts and memory management, then lets DOS continue inside VM 1 in
virtual 8086 mode, reflecting software interrupts and hardware IRQs. It
provides XMS 3.0 (no HIMEM.SYS needed), a DPMI 0.9 host (DOS/4GW programs
run), and further DOS VMs like the DOS boxes of 9x: `NEWVM` starts a
command or a shell in a new VM, Ctrl+Alt+F1..F8 switch screens. For
the GUI a DOS VM can run in a window (the GUI reads its text screen and
types into it) or full screen, switched with Alt+Enter as in 9x. Each VM
has its own timer, interrupt controller, keyboard queue and text screen;
DOS calls are shared between VMs as DOSMGR does, and DMA from a VM is
translated to its memory. `W98RW file.VXD ...` loads static VxDs (LE
format): the kernel applies their fixups, links their `INT 20h` service
calls, sends them the init messages and provides the first VMM services
(VM handles and control blocks, V86 interrupt hooks, I/O trapping, heap,
pages, V86 API entry points, nested V86 execution). VPICD and VDMAD are
built into the kernel: a VxD can take over an IRQ or a DMA channel and
pass its interrupts on to a VM. So are VXDLDR (dynamic VxDs), V86MMGR's
translation buffer and a small CONFIGMG and MMDEVLDR: with
`BLASTER` set, the Windows 98 Sound Blaster 16 driver (`SB16.VXD` from a
licensed copy) gets its card as a Plug and Play device node and DOS games
in a DOS box play sound through it.
Speed and memory against Windows 98, measured on every CI run: [docs/BENCH.md](docs/BENCH.md).

## Build and test

Nothing needs to be installed on your own computer except Docker:

    docker build -t win98rw-tools .
    docker run --rm -v "$PWD:/src" -w /src win98rw-tools make test

The image builds its compilers from source the first time (about half an
hour; versions in `scripts/toolchain.env`): GCC 16.2 and binutils 2.47 for
`i686-elf` (kernel) and for `i686-w64-mingw32` with mingw-w64 14.0 against
MSVCRT.DLL (Win32 side, defaulting to the 486), NASM 3.02, and QEMU 11.1
for the tests (`scripts/qemu.env`).

`make test` builds the pinned FreeDOS kernel from
[freedos-libretto](https://github.com/RabbitRu/freedos-libretto), assembles
the loader and the kernel, makes two boot floppies in `build/` and boots `test.img` in QEMU as
a 486/20 MiB, Pentium MMX/32 MiB and Pentium III/64 MiB machine.

`make bench` boots `bench.img` to the desktop on the same three machines
with a deterministic clock and compares boot time, memory, idle CPU and
program start times with Windows 98 ([docs/BENCH.md](docs/BENCH.md)).

GitHub Actions does both on every push, uploads the images as the
`win98rw-images` artifact and shows the speed table in the run summary. See [docs/TESTING.md](docs/TESTING.md) for manual
testing in 86Box and on real hardware.

## Layout

| Path | Contents |
| --- | --- |
| `loader/` | DOS loader (`W98RW.COM`), NASM |
| `kernel/` | Kernel (`W98RW.SYS`): C and NASM, GCC for i486 |
| `tests/` | DOS test programs run in QEMU (V86, XMS, PIC, DPMI, VMs, VxD, sound, Win32) and `TESTVXD.VXD`; `host/` unit tests, `drivers/` a test INF |
| `common/` | Registry tree, its files (`SYSTEM.DAT`/`USER.DAT` as in Windows 98, REGEDIT4 text, `regstore` for the tools) and INI files, shared by the kernel and the tools |
| `tools/control/` | `CONTROL.EXE`: control panel (display, sound, mouse, drivers) |
| `tools/drvinst/` | `DRVINST.EXE`: installs drivers from Windows 95/98 INF files |
| `w16/` | Win16 host for native 16-bit drivers: `W16HOST.DLL` (NE loader, KERNEL and DIBENG entry points), docs/cleanroom/win16-display.md |
| `w32/` | Win32 layer: `W32RUN.COM`, our `KERNEL32.DLL`, `MSVCRT.DLL`, `GDI32.DLL`, `USER32.DLL` and `ADVAPI32.DLL` (MinGW), `REGEDIT.EXE` |
| `tools/mkreg/` | Windows 98 registry files (SYSTEM.DAT, USER.DAT) from .REG text and back (host) |
| `apps/fm/` | `FM.EXE`, the two-panel file manager used instead of Explorer |
| `apps/dosprmpt/` | `DOSPRMPT.EXE`/`.DLL`, the MS-DOS Prompt: a DOS VM in a window, Alt+Enter full screen |
| `tools/newvm/` | `NEWVM.COM`: start a command or shell in a new DOS VM |
| `tools/mkvxd.py` | Turns a linked ELF file into an LE VxD (for our own VxDs) |
| `shell/` | Desktop shell `SHELL.EXE`: desktop, taskbar, Start menu (`SHELL.INI`) |
| `tools/w32probe/` | `W32PROBE.EXE`: Win32 probe for boot, memory and speed measurements (Windows 98 and win98rw) |
| `tools/bench/` | `bench.py`: probe logs to results and the comparison table |
| `scripts/` | FreeDOS base, image creation, QEMU tests and benchmarks, host packages |
| `docs/PLAN.md` | Project plan and progress |
| `docs/BENCH.md` | Speed and memory against Windows 98 (`make bench`, CI) |
| `docs/BASELINE.md` | First Windows 98 measurements (before `docs/BENCH.md`) |
| `docs/HARDWARE.md` | Test laptops and target tiers |
| `docs/TESTING.md` | Manual test guide |
| `docs/directx/` | DirectX 1 to 9: components, driver model, chips, implementation plan |

## License

GPL-2.0-or-later (see `LICENSE`). Code reused from FreeDOS, Wine or ReactOS
keeps its original notices. No Microsoft files are stored in this repository
or published in CI artifacts; a Windows 98 installation is used only locally,
as a reference for measurements.
