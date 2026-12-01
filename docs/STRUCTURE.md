# How the code is organised

A map of the repository: how the system boots, where each module lives,
how everything is built and tested. Status and plans: [PLAN.md](PLAN.md).

## How it works

```
 DOS (FreeDOS)  ──  W98RW.COM [/T] [file.VXD ...]          loader/
                      │ checks the CPU, A20, EMM386/HIMEM,
                      │ reads W98RW.SYS, SYSTEM.DAT, USER.DAT
                      ▼
 kernel W98RW.SYS  (ring 0, 0xC0100000)                     kernel/
   ├─ VM 1: the same DOS in V86 (identity mapped)
   ├─ VM 2..8: DOS machines (NEWVM, DOS windows)
   ├─ VxDs: our built-in ones + ones loaded from Windows 98 (LE)
   └─ DPMI host ── one 32-bit client in VM 1:
                      W32RUN.COM PROG.EXE                   w32/w32run.asm
                        └─ KERNEL32.DLL ── Win32 processes  w32/
                             USER32, GDI32, ADVAPI32, MSVCRT, W16HOST
                             SHELL.EXE, FM.EXE, CONTROL.EXE, ...
```

1. `W98RW.COM` (`loader/w98rw.asm`) starts from DOS, like `WIN.COM`: it
   detects the processor, refuses to run under EMM386/JemmEx and HIMEM,
   turns on A20, reads the kernel and the registry hives, switches to
   protected mode and jumps to the kernel at 1 MiB. A small part stays
   resident: the stubs for calls from V86 and the V86MMGR buffer.
2. The kernel turns on paging, maps all physical memory at 0xC0000000 and
   continues DOS in VM 1 in V86 mode. Software interrupts and IRQs are
   reflected into the VM; XMS, DPMI, VxD calls and the kernel's own API
   (INT 2Fh) are handled in the kernel.
3. Win32 programs run inside one DPMI client, just as in Windows 9x they
   run inside the system VM. `W32RUN.COM` becomes that client and maps our
   `KERNEL32.DLL`; from there KERNEL32 loads the program, its DLLs and
   child processes itself.

### Address space

| Range | What is there |
|---|---|
| 00000000–0010FFFF | VM 1 (DOS): 1 MiB identity mapped + HMA |
| 00400000–AFFFFFFF | memory of a Win32 process; each process has its own (DPMI, vendor API 300h–304h; threads 310h–315h, exceptions 316h/317h, waiting for messages 318h/319h); pages are allocated on first touch |
| 78000000 | MSVCRT.DLL (in process memory) |
| B8000000–BFFFFFFF | shared area of the system DLLs, one copy for all processes, shared heap |
| BF700000 | W16HOST.DLL |
| BF800000 | GDI32.DLL |
| BF900000 | USER32.DLL |
| BFE80000 | ADVAPI32.DLL |
| BFF70000 | KERNEL32.DLL (the W32RUN boot stack right below it) |
| C0000000– | all physical memory; the kernel from C0100000 |

A DLL that does not fit at its base is relocated into process memory and
is no longer shared.

## Directories

| Path | What | Language, compiler |
|---|---|---|
| `loader/` | `W98RW.COM`, the loader started from DOS | NASM |
| `kernel/` | `W98RW.SYS`, the kernel that replaces VMM32 | C + NASM, `i686-elf-gcc`, `-march=i486` |
| `common/` | registry (tree, REGEDIT4 text, CREG files), INI; shared by the kernel, Win32 and the host tools | C |
| `w32/` | the Win32 layer: `W32RUN.COM` and the system DLLs | C, `i686-w64-mingw32-gcc` |
| `w16/` | `W16HOST.DLL`: Win16 host for native 16-bit drivers | C + GAS |
| `shell/` | `SHELL.EXE` and `SHELL.INI` | C (MinGW) |
| `apps/` | `FM.EXE`, `DOSPRMPT.EXE/.DLL` | C (MinGW) |
| `tools/` | system utilities (`CONTROL`, `DRVINST`, `NEWVM`, `W32PROBE`) and build tools (`bench/bench.py` measurement table, `qprof` profiler for QEMU, `mkreg`, `mkvxd.py`, `mkres.py`, `mkcp.py` code page tables, `mkfon.py` .FON fonts) | C, NASM, Python |
| `tests/` | DOS and Win32 test programs, `TESTVXD.VXD`, host tests, test INFs and registry | NASM, C |
| `fonts/` | sources of the screen fonts (Terminus Font, SIL OFL 1.1), see [NLS.md](NLS.md) | BDF |
| `scripts/` | toolchain, QEMU, FreeDOS, floppy images, running tests, measurements and the profiler (`qprof.sh`) | bash |
| `86box/` | 86Box profiles for the main laptops | cfg |
| `docs/` | documentation, see [README.md](README.md) | |

### kernel/

| File | What it does |
|---|---|
| `entry.asm`, `main.c` | entry from the loader, move to the upper half, initialisation order |
| `cpu.c`, `pic.c`, `isr.asm` | GDT, TSS with a full I/O permission map, IDT; PIC at 50h; interrupt stubs |
| `mm.c`, `heap.c` | physical pages, page tables, kernel heap (_HeapAllocate) |
| `v86.c` | V86 monitor for VM 1: reflecting INT n and IRQs |
| `vm.c` | several VMs: memory, scheduler, shared DOS, screens, keyboard, DOS windows for the GUI (INT 2Fh AH=D9h) |
| `vpic.c`, `vtd.c`, `vdmad.c` | virtual PIC, timer and DMA for each VM |
| `xms.c` | XMS 3.0 |
| `dpmi.c` | DPMI 0.9 host; process address spaces; P6 instruction emulation; the "W98RW" vendor entry (INT 2Fh AX=168Ah) |
| `kdrv.c` | services for ring-3 drivers (vendor API 400h–40Fh): clock, linear to physical address, IRQs with an acknowledge program and a counter |
| `le.c` | LE (VxD) loader |
| `vmm.c`, `vmmint.h`, `vmmsvc.h`, `vxdcall.asm` | VMM services for VxDs, INT 20h dynamic links, service names for the log, PM API |
| `vpicd.c` (03h), `vdmad.c` (04h), `v86mmgr.c` (06h), `vdd.c` (0Ah), `vxdldr.c` (27h), `configmg.c` (33h, and MMDEVLDR 44Ah) | VxDs built into the kernel |
| `config.c`, `regapi.c` | SYSTEM.INI and the registry for VxDs; the SYSTEM.DAT/USER.DAT hives and the registry for Win32 |
| `console.c`, `lib.c` | kernel log (port E9h in `/T` mode, a ring in memory, `panic`), a small libc |

### w32/

| Directory | Result | What is inside |
|---|---|---|
| `w32run.asm` | `W32RUN.COM` | becomes a 32-bit DPMI client, maps KERNEL32 |
| `kernel32/` | `KERNEL32.DLL` | `k32.c` entry and DOS/DPMI calls; `pe.c` PE loader; `proc.c` processes and switching; `api.c` the main API (files, memory, modules, synchronisation, CreateProcess); `console.c` console; `res.c` resources; `profile.c` INI; `dosvm.c` DOS windows (`W98RW_*`); `nls.c` code pages and locales |
| `msvcrt/` | `MSVCRT.DLL` | `crt.c` startup, memory, strings, maths; `stdio.c` descriptors, FILE, printf/scanf |
| `gdi32/` | `GDI32.DLL` | `disp.c` screen (VBE/VGA); `ddi.c` VBE mode list and mode switching for DirectDraw (`W98RW_Disp*`, `w32/lib/w98disp.h`); `obj.c` objects and DCs; `draw.c` drawing, text and BitBlt; `font.c` bitmap fonts from .FON; `dib.c` DIBs |
| `user32/` | `USER32.DLL` | `wnd.c` windows; `msg.c` queue, input, timers; `ctl.c` buttons, statics, dialogs, MessageBox; `edit.c`, `list.c`, `scroll.c`, `menu.c`; `dlg.c` dialog templates; `res.c` resources; `draw.c` colours, metrics, text, clipboard |
| `ddraw/` | `DDRAW.DLL` | DirectDraw ([directx/ddraw.md](directx/ddraw.md)): `main.c` exports; `ddraw.c` IDirectDraw 1–7; `surface.c` surfaces 1–7; `palette.c`, `clipper.c`; `hel.c` the software driver in DDHAL form; `blt.c` 486/Pentium/MMX blitters |
| `advapi32/` | `ADVAPI32.DLL` | Reg*A through the kernel registry |
| `winmm/` | `WINMM.DLL` | `core.c` card pump, timers, stubs; `card.c` driver selection, ring buffer, ISA DMA, PCI; `sb.c` Sound Blaster, ESS, DS-XG in SB Pro mode; `wss.c` WSS codecs and OPL3-SA; `ac97.c` AC'97; `wave.c` waveOut with format and rate conversion; `mixer.c`; `midi.c` midiOut on FM and MPU-401; `fm.c` FM synthesis on OPL2/OPL3; `mstream.c` MIDI streams; `mciseq.c` MCI sequencer (.MID); `sound.c` PlaySound and mmio; `sndapi.c` the card for DSOUND (`W98RW_Snd*`) |
| `d3dim/` | `D3DIM.DLL` | Direct3D 3–7 ([directx/d3d.md](directx/d3d.md)), loaded by DDRAW, 6C000000h: `main.c` link to DDRAW, x87 maths; `d3d.c` IDirect3D 1–7, enumeration; `device.c` devices 1–7, states; `objects.c` materials, lights, viewports, vertex buffers; `texture.c` textures and handles; `exec.c` execute buffers; `geom.c` transformation, lighting, clipping; `pipe.c` DP2 commands; `rast/` software rasterizer (`sw.c` driver and DP2 parsing, `tri.c` triangles, `tex.c` textures, `span.c` pixel loops) |
| `dsound/` | `DSOUND.DLL` | `ds.c` COM objects (device, buffers, 3D, notifications); `mix.c` software mixer; `dsound.def` ordinals |
| `comctl32/` | `COMCTL32.DLL` | common controls, 0BF500000h: `main.c` classes, InitCommonControls, DllGetVersion; `imagelist.c`; `status.c`; `toolbar.c`; `tooltip.c`; `trackbar.c`; `progress.c` progress, up-down, hot key; `tab.c`; `header.c`; `listview.c`; `treeview.c`; `propsheet.c` property sheets (template in `comctl32.rc`); `comctl32.def` ordinals |
| `comdlg32/` | `COMDLG32.DLL` | open and save dialogs, colour, font, find and replace; printing dialogs that cancel |
| `shell32/` | `SHELL32.DLL` | ShellExecute, SHGetFileInfo and the shell's icons, SHFileOperation, SHBrowseForFolder, drag and drop of files, special folders, ID lists, Shell_NotifyIcon (accepted) |
| `ole32/` | `OLE32.DLL` | COM without registered classes: CoCreateInstance fails as documented, the task allocator, GUID strings, HGLOBAL streams, drag and drop registration |
| `version/` | `VERSION.DLL` | version resources: GetFileVersionInfo, VerQueryValue |
| `wsock32/` | `WSOCK32.DLL` | WinSock 1.1 without a network (ordinals in `wsock32.def`) |
| `winspool/` | `WINSPOOL.DRV` | the spooler without printers |
| `regedit/` | `REGEDIT.EXE` | `regwin.c` window; `regtext.c` .REG; `regedit.c` command line and text mode |
| `lib/` | (in GDI32, USER32, W16HOST) | small shared functions |

### w16/

`W16HOST.DLL`: `ne.c` NE loader, `thunk.S` and `host.c` transitions
between 32- and 16-bit code and selectors, `kernel16.c` the built-in
KERNEL module, `dibeng.c` the built-in DIBENG. Specification:
[cleanroom/win16-display.md](cleanroom/win16-display.md).

## Build

Everything is built in a container from the `Dockerfile` (toolchain:
`scripts/toolchain.sh` and `.env`, QEMU: `scripts/qemu.sh` and `.env`,
host packages: `scripts/deps.sh`). Without the container you need Linux
with these packages and compilers in `PATH`.

| `make` target | What it does |
|---|---|
| `all` (default) | all programs and floppy images |
| `images` | `build/test.img`, `build/interactive.img` and the `build/hd.img` hard disk (`scripts/mkimages.sh`) |
| `test` | `all` + `hosttest` + running `test.img` in QEMU (`scripts/test-qemu.sh`) |
| `hosttest` | unit tests on the host under ASan/UBSan |
| `clean`, `distclean` | remove build output (`distclean`: all of `build/`, including FreeDOS) |

How the parts are built:

- kernel: C and NASM objects, linked with `kernel/kernel.ld`,
  `kernel.map` next to it;
- our own VxDs (`TESTVXD.VXD`): an ELF object, linked with
  `tools/vxd.ld`; `tools/mkvxd.py` turns it into LE;
- Win32: MinGW with `-nostdlib`; the system DLLs import only each other,
  programs import only our DLLs; `.rc` resources are built by
  `tools/mkres.py`;
- the registry of the test floppies: `tests/registry/base.reg` →
  `tools/mkreg` → `SYSTEM.DAT`/`USER.DAT`, then the host `drvinst`
  installs `tests/drivers/TESTDRV.INF`;
- FreeDOS: `scripts/freedos.sh` builds the kernel from freedos-libretto
  (version in `scripts/freedos.env`) and takes FreeCOM.

## Tests

`test.img` (a 2.88 MB floppy, QEMU only) runs the programs one by one
from `AUTOEXEC.BAT` with the `/T` switch; each writes `NAME: PASS` to the
QEMU debug console (port E9h) or powers the machine off with an error
code. `scripts/test-qemu.sh` boots the floppy in three profiles
(486/20 MiB, Pentium MMX/32 MiB, Pentium III/64 MiB, with an SB16 sound
card and the `hd.img` IDE disk: 16 MiB, one FAT16 partition, which is C:)
and checks that the log has all the PASS lines.

| Test | Source | What it checks |
|---|---|---|
| loader | `loader/` | `RESULT: PASS`: the kernel is running |
| `V86TEST` | `tests/v86test.asm` | DOS in V86, the timer ticks, DOS files |
| `C:\HDTEST` | `tests/hdtest.asm` (on `hd.img`) | the hard disk from VM 1: INT 13h (CHS and LBA) for the disk and the floppy, a program on C: starts, files on C: can be read and written |
| `XMSTEST` | `tests/xmstest.asm` | XMS: blocks, moves, locking, HMA, A20 |
| `PICTEST` | `tests/pictest.asm` | moving the PIC base to 50h and back |
| `DPMITEST` | `tests/dpmitest.asm` | 32-bit DPMI client: descriptors, memory, IRQs, real-mode calls |
| `VMTEST` | `tests/vmtest.asm` | two VMs: shared DOS, separate timers and current directories, screen switching |
| `DOSWTEST` | `tests/doswtest.asm` | DOS windows for the GUI (INT 2Fh AH=D9h) |
| `VXDTEST` + `TESTVXD.VXD` | `tests/vxdtest.asm`, `tests/testvxd.asm` | VMM services, V86 API, INT and port trapping, VPICD, the Sound Blaster node in CONFIGMG, VXDLDR, semaphores, V86MMGR |
| `SBTEST`, `SBTEST /V` | `tests/sbtest.asm` | SB16 sound through DMA and IRQ, in VM 1 and in a new VM |
| `W32TEST` | `tests/w32test.c` | KERNEL32: console, memory, files, modules, child processes |
| `CONTEST` | `tests/contest.c` | the Win32 console |
| `CRTTEST` | `tests/crttest.c` | an ordinary C program through MSVCRT |
| `DRVINST /T` | `tools/drvinst/` | installing a driver from an INF |
| `GUITEST` | `tests/guitest.c`, `guitest.rc` | USER32/GDI32: windows, drawing with pixel checks, messages, controls, menus, resources, a process with a window |
| `DOSPRMPT /T` | `apps/dosprmpt/` | the DOS window |
| `CONTROL /T` | `tools/control/` | the control panel |
| `SHELL /T` | `shell/` | taskbar buttons, Ctrl+Esc, the Start menu, starting DOS and Win32 programs |
| `REGTEST` | `tests/regtest.c`, `tests/registry/REGTEST.REG` | the registry from Win32, REGEDIT import and export |
| `APPTEST` | `tests/apptest.c`, `apptest.rc` | what Winamp and IrfanView need: file mappings, profile structures, 16-bit file calls, polygon regions, RLE DIBs, hooks, dialog fonts, the common controls and a property sheet that runs itself, COMDLG32, SHELL32, OLE32, VERSION, WSOCK32, WINSPOOL, MSVCRT C++ exports |
| `REGEDIT /T` | `w32/regedit/` | the REGEDIT window |
| `W16TEST` + `W16TEST.DRV` | `tests/w16test.c`, `tests/w16drv.asm` | Win16 host: loading NE, 32↔16 calls, KERNEL imports, DIBENG drawing |
| `DXTEST` | `tests/dxtest.c` | DirectDraw: interfaces, modes, surfaces, Blt with colour keys, stretching and clipping, GetDC, palettes, flip, lost surfaces, speed; a second run with `W98RW_DDCPU=pentium` |
| `D3DTEST` | `tests/d3dtest.c` | Direct3D 3–7: interfaces and enumeration, devices on 16- and 32-bit targets, pixel checks (fill, fill rule, Gouraud, Z, textures, colour key, blending, fog, lighting, clipping), execute buffers, speed; a second run with `W98RW_D3DSPAN=generic` |
| `SNDTEST` | `tests/sndtest.c` | WINMM: timers, waveOut, PlaySound, mmio, mixer; the tones are checked by `scripts/wavcheck.py` from QEMU's recording |
| `DSTEST` | `tests/dstest.c` | DirectSound: buffers, mixing, frequency, streaming, 3D; the tones are checked by `wavcheck.py` |
| `cfgtest`, `cregtest` (host) | `tests/host/` | registry tree, INI, DRVINST, CREG files |

`interactive.img` is the same floppy for people: without `/T`, the tests
one by one, then `GUITEST` (the window stays open), `DXTEST` and `SHELL`;
the programs only the automatic tests need (`NLSTEST`, `CRTTEST`,
`W16TEST`, `REGTEST`) do not fit on 1.44 MB. Plus `NEWVM.COM` and
`FM.EXE`. How to use it: [TESTING.md](TESTING.md).

Useful when debugging:

- `REPEAT=40 PROFILES=pentium3 bash scripts/test-qemu.sh`: catch rare
  hangs; `QEMU=` another binary, `LOGS=` the log folder;
- `scripts/vxd-survey.sh DIR`: run each VxD from a folder (a local
  Windows 98) and see which services it is missing;
- in `/T` mode the kernel log goes to the QEMU debug console
  (`-debugcon file:...`); do not use `/T` on real hardware.

DOS environment variables the system reads: `BLASTER` (the Sound Blaster
node for CONFIGMG), `W98RW_VIDEO=WxH|off` (GDI32 mode), `W98RW_P6EMU=0`
(turn off P6 instruction emulation).

## CI

`.github/workflows/ci.yml`: on every push to `main` and every PR it
builds the container (the compiler and QEMU layers are cached in GitHub
Actions; the first build takes about half an hour), caches FreeDOS, runs
`make test` and publishes the `win98rw-images` artifact (floppies,
`W98RW.COM/.SYS`, programs, `kernel.map`, test logs). Then it downloads
`bench-results` of the last green `main` run, runs `scripts/bench.sh`,
puts the table against Windows 98 and the previous run into the summary
and publishes `bench-results` ([BENCH.md](BENCH.md)).
