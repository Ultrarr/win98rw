# Documentation

All documentation is written in English.

## Where to start

| Document | What it is for |
|---|---|
| [../README.md](../README.md) | what the project is, what already works, how to build it |
| [PLAN.md](PLAN.md) | stages, what is done, what is in progress, what comes next, known problems, decisions |
| [STRUCTURE.md](STRUCTURE.md) | how the code is organised: boot, address space, directories and modules, build, tests, CI |
| [BUILD.md](BUILD.md) | the three CPU builds (486, Pentium MMX, Pentium II/Crusoe): flags, the loader's CPU check, tests, measured gain |
| [TESTING.md](TESTING.md) | manual testing: floppies, 86Box, real hardware, test error codes |

## Rules

| Document | What it is for |
|---|---|
| [CLEANROOM.md](CLEANROOM.md) | what code may be written from; how behaviour of the original is described in a specification and reimplemented from it; fault reports |
| [cleanroom/](cleanroom/) | word-only specifications for clean-room implementations: code is written from them, change them only together with the code |
| [../README.md#trademarks-and-affiliation](../README.md#trademarks-and-affiliation) | independence from Microsoft, trademarks, no Microsoft files: users supply their own Windows 98 drivers where needed |
| [../THIRD_PARTY.md](../THIRD_PARTY.md) | third-party code, fonts and downloads with their licenses; sources used only as references |

Clean-room specifications:

| File | What is written from it |
|---|---|
| [cleanroom/vxd-services.md](cleanroom/vxd-services.md) | VXDLDR, V86MMGR, semaphores, port trapping, IRQ ownership, EBDA (`kernel/vxdldr.c`, `v86mmgr.c`, parts of `vmm.c`, `vpicd.c`, `vm.c`) |
| [cleanroom/win16-display.md](cleanroom/win16-display.md) | Win16 host for display drivers: NE, 32↔16 transitions, KERNEL, DIBENG (`w16/`) |
| [cleanroom/vdd.md](cleanroom/vdd.md) | VDD, mini-VDD, VFLATD (`kernel/vdd.c`) |
| [cleanroom/disk.md](cleanroom/disk.md) | the kernel's own disks: ATA, the cache, FAT, DOS's redirector interface, volume locks, the Win32 file calls (`kernel/ata.c`, `bcache.c`, `fat.c`, `kfs.c`) |
| [cleanroom/configmg.md](cleanroom/configmg.md) | CONFIGMG for display drivers: the PCI display devnode, the 16-bit protected mode API (`kernel/configmg.c`) |

## Hardware and measurements

| Document | What it is for |
|---|---|
| [HARDWARE.md](HARDWARE.md) | test laptops, their chips and tiers (main, secondary) |
| [BENCH.md](BENCH.md) | speed and memory against Windows 98 on every CI run: method, metrics, results |
| [BASELINE.md](BASELINE.md) | first reference measurements of Windows 98 SE: memory, boot time; targets for win98rw |
| [../86box/README.md](../86box/README.md) | 86Box profiles for the laptops and how they differ from the real ones |

## DirectX and drivers

Reference and the plan for stages DX-0…DX-10:

| Document | What it is for |
|---|---|
| [directx/README.md](directx/README.md) | overview and clean-room rules for DirectX |
| [directx/components.md](directx/components.md) | all DirectX 1.0–9.0c components: interfaces, files, registry keys |
| [directx/driver-model.md](directx/driver-model.md) | HAL and HEL, Windows 9x driver interfaces |
| [directx/hardware.md](directx/hardware.md) | the laptops' video and sound chips: what they can do, which DirectX level |
| [directx/plan.md](directx/plan.md) | plan by stage, order, what we take from Wine |
| [directx/files.md](directx/files.md) | DirectX identity (DX-1): version, files, registry keys, COM classes |
| [directx/dxlog.md](directx/dxlog.md) | the DirectX call logger: what a game asks of DirectX, on Windows 98 |
| [directx/winetest.md](directx/winetest.md) | Wine's conformance tests for DirectX: running them, the records, Windows 98 runs |
| [directx/ddraw.md](directx/ddraw.md) | our DDRAW.DLL (DX-2): layers, driver interface, modes, memory, blitters |
| [directx/d3d.md](directx/d3d.md) | our D3DIM.DLL (DX-6): Direct3D 3–7, DrawPrimitives2, geometry, software rasterizer |
| [directx/dsound.md](directx/dsound.md) | our DSOUND.DLL (DX-3): the mixer, its integer and MMX kernels, CPU load |
| [directx/dinput.md](directx/dinput.md) | our DINPUT.DLL and DINPUT8.DLL (DX-4): the kernel's input queue, devices, data formats, cooperation, action maps |
| [directx/dmusic.md](directx/dmusic.md) | our DirectMusic DLLs (DX-9): ports, the software synthesizer, the loader, the performance, segments and MIDI files |
| [directx/video.md](directx/video.md) | video (DX-9): MSVFW32 (compression manager, DrawDib, Cinepak / Video 1 / RLE), AVIFIL32, what comes next |

## Programs and localisation

| Document | What it is for |
|---|---|
| [../apps/fm/README.md](../apps/fm/README.md) | the FM file manager: keys, FM.INI |
| [NLS.md](NLS.md) | code pages, fonts, keyboard layouts, Russian and English user interface |
| [../fonts/README.md](../fonts/README.md) | where the bitmap fonts come from and their license |

## Keeping the documentation current

- When you finish a notable piece of work, tick it in [PLAN.md](PLAN.md)
  (with the PR number) and, if new directories, modules or tests
  appeared, add them to [STRUCTURE.md](STRUCTURE.md).
- A detailed plan for one direction lives in its own document (like
  `directx/plan.md`); `PLAN.md` has only a short status and a link.
- A new way of testing by hand goes into [TESTING.md](TESTING.md).
- Specifications in `cleanroom/` may be written from any material; the
  code is written from the specification only, without disassembling the
  original ([CLEANROOM.md](CLEANROOM.md)).
- Documentation, code comments and commit messages are in English. The
  Russian text of the user interface (resources, NLS tables) is product
  localisation and stays as it is.
