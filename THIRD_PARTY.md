# Third-party components

win98rw is GPL-2.0-or-later (see `LICENSE`). This file lists everything
in the repository, in the build and in the CI images that comes from
somewhere else, with its license. Third-party files keep their own
copyright notices and license headers; do not remove or change them.

When you add third-party code, data or a download to the build, add it
here in the same pull request.

## In the repository

### Wine: Direct3D Retained Mode and the .X file reader

| | |
|---|---|
| Where | `w32/d3drm/` (`D3DRM.DLL`) and `w32/d3dxof/` (`D3DXOF.DLL`) |
| Origin | Wine, `dlls/d3drm`, `dlls/d3dxof` and the headers they use, <https://www.winehq.org/> |
| License | LGPL-2.1-or-later, text in [`LICENSES/LGPL-2.1.txt`](LICENSES/LGPL-2.1.txt) |
| Copyright | the Wine authors named in each file: Aaryaman Vasishta, Alexandre Julliard, André Hentschel, Christian Costa, David Adam, Gerold Jens Wucherpfennig, Greg Turner, Ivan Leo Puoti, Patrik Stridvall, Stuart Caie, Vijay Kiran Kamuju |

Files from Wine (changed for win98rw where needed; the header of each
file says who wrote it):

- `w32/d3drm/`: `d3drm.c`, `d3drm_main.c`, `d3drm_private.h`,
  `d3drmwin.h`, `device.c`, `face.c`, `frame.c`, `light.c`,
  `material.c`, `math.c`, `meshbuilder.c`, `rmxfguid.h`, `texture.c`,
  `viewport.c`, `wine/list.h`
- `w32/d3dxof/`: `d3dxof.c`, `d3dxof_private.h`, `main.c`, `mszip.c`,
  `mszip.h`, `parsing.c`

Ours, GPL-2.0-or-later (marked with an SPDX line): `w32/d3drm/anim.c`,
`pick.c`, `render.c`, `rmlib.c`, `shadow.c`, `wine/debug.h` and
`d3drm.def`. What is Wine's and what is ours is described in
[docs/directx/d3drm.md](docs/directx/d3drm.md).

### Wine: IRPs and MDLs of the WDM layer

| | |
|---|---|
| Where | `ntkern/ntoskrnl/wine/iomgr.c`, linked into `NTOSKRNL.EXE` |
| Origin | Wine, `dlls/ntoskrnl.exe/ntoskrnl.c`, <https://www.winehq.org/> |
| License | LGPL-2.1-or-later, text in [`LICENSES/LGPL-2.1.txt`](LICENSES/LGPL-2.1.txt) |
| Copyright | Alexandre Julliard, Damjan Jovanovic, Sebastian Lackner, CodeWeavers (Aric Stewart), as named in the file |

The IRP, MDL, device stack and lookaside list functions, changed for
win98rw as the file's header says. The rest of the WDM layer is ours
(GPL-2.0-or-later, marked with an SPDX line): `ntkern/ntoskrnl/*.c`,
`ntkern/ntoskrnl/wine/wine/debug.h`, `ntkern/vxd/`, `ntkern/hal/`.
Details: [docs/WDM.md](docs/WDM.md).

### Terminus Font

| | |
|---|---|
| Where | `fonts/ter-u12n.bdf`, `fonts/ter-u16b.bdf`, `fonts/ter-u16n.bdf`, and the `.FON` files the build makes from them (`SYS1251.FON`, `SYS1252.FON`, `OEM866.FON`, `OEM437.FON`) |
| Origin | Terminus Font 4.48, <https://terminus-font.sourceforge.net/>, cut to our code pages by `tools/bdfsubset.py` |
| License | SIL Open Font License 1.1, text in [`fonts/OFL.txt`](fonts/OFL.txt) |
| Copyright | (c) 2010-2019 Dimitar Toshkov Zhekov, Reserved Font Name "Terminus Font" |

The fonts made from Terminus carry names of their own (W98RW System,
Fixed, Sans, Small, Terminal), as the OFL asks for modified versions.
Details: [fonts/README.md](fonts/README.md).

### Test media

`tests/video/` (`*.AVI`, `*.MPG`, `*.MP2`, `*.REF`) and
`tests/video/frames.h` are ours. `scripts/mkvideo.sh` made them with
FFmpeg's encoders from FFmpeg's built-in test pattern and tone generators;
no FFmpeg code is in the repository.

## Downloaded by the build

These are not stored in the repository. The scripts fetch pinned
versions, and some of them end up in the disk images that CI publishes.

| Component | License | Fetched by | Goes into |
|---|---|---|---|
| FreeDOS kernel (`KERNEL.SYS`, boot sector), from the fork <https://github.com/RabbitRu/freedos-libretto> at the commit in `scripts/freedos.env` | GPL-2.0-or-later | `scripts/freedos.sh` | the boot floppies and disk images |
| FreeCOM 0.86 (`COMMAND.COM`), <https://github.com/FDOS/freecom>, release `com086` | GPL-2.0-or-later | `scripts/freedos.sh` | the boot floppies and disk images |
| ReactOS 0.4.16 at the commit in `scripts/reactos.env`, <https://github.com/reactos/reactos>: `drivers/ksfilter/ks`, `drivers/wdm/audio/backpln/portcls`, `drivers/wdm/audio/drm/drmk` and the headers of `sdk/include` | GPL-2.0 (the headers: mostly public domain or LGPL-2.1-or-later, as each file says) | `scripts/reactos.sh` | `KS.SYS`, `PORTCLS.SYS`, `DRMK.SYS` in `wdmsnd.img` |
| Open Watcom V2 snapshot `2025-12-01-Build` (`ow-snapshot.tar.xz`, checked against `scripts/dos4gw.env`), <https://github.com/open-watcom/open-watcom-v2>: `binw/dos4gw.exe` (DOS/4GW 2.01, Tenberry Software, redistributable with Open Watcom programs) and `binw/wmake.exe` | Sybase Open Watcom Public License 1.0 | `scripts/dos4gw.sh` | `C:\W4G` on `hd.img`, a test of DPMI in a DOS window |
| FreeType 2.14.3 at the commit in `scripts/freetype.env`, <https://github.com/freetype/freetype>: `src/base`, `src/truetype`, `src/sfnt`, `src/raster` and `include` | dual FreeType License / GPL-2.0; win98rw uses it under the GPL-2.0 (its `LICENSE.TXT`, `docs/GPLv2.TXT`) | `scripts/freetype.sh` | `W98TTF.DLL` (with our glue `w32/w98ttf/`, GPL-2.0-or-later), on `system.img`, `bench-hd.img` and the test disk |
| Liberation Fonts 2.1.5 (Sans, Serif, Mono; regular, bold, italic, bold italic), from the Ubuntu 24.04 package `fonts-liberation` 1:2.1.5-3 (checked against its SHA-256 in the script), unchanged, renamed to 8.3 names (`LSANS.TTF`...) | SIL Open Font License 1.1, Reserved Font Name "Liberation"; copyright (c) 2012 Red Hat, Inc., digitized data (c) 2010 Google Corporation; the licence goes with them as `LIBERATN.TXT` | `scripts/ttfonts.sh` | `C:\WINDOWS\FONTS` on `system.img`, `bench-hd.img`, `C:\TT` of the test disk |
| Wine 11.0 conformance tests for ddraw, dsound, d3d8 and d3d9, plus `include/wine/test.h` and `include/wine/debug.h`, checked against `tests/wine/SHA256SUMS` | LGPL-2.1-or-later | `scripts/winetest.sh` | the test programs `*_T.EXE` and `wine-hd.img` of `make winetest` |

### Only with `make system VCREDIST=1`

Off by default and never set in CI ([docs/VCREDIST.md](docs/VCREDIST.md)).
`scripts/vcredist.sh` fetches Microsoft's Visual C++ runtime installers
listed in `scripts/vcredist.list`, checks their SHA-256 and copies them,
unchanged, to `C:\VCREDIST\` on `system.img`. They are not run at build
time.

| Component | License | Source |
|---|---|---|
| Visual C++ 2005 SP1 Redistributable, MFC security update (`vcredist_x86.EXE`, KB2538242) | Microsoft software license terms, shown by the installer | Microsoft Download Center |
| Visual C++ 2005 SP1 and 2005 Redistributable (`vcredist_x86.exe`) | the same | Internet Archive copies of the Download Center files |
| Visual C++ 6.0 SP4 run-time components (`VC6RedistSetup_enu.exe`, KB259403) | Microsoft license terms, shown by the installer; KB259403 allows passing on `Vcredist.exe` with an application | Internet Archive copy |
| Windows Installer 2.0 for Windows 95, 98 and Me (`InstMsiA.exe`) | Microsoft license terms, shown by the installer | Internet Archive copy |

An image built with `VCREDIST=1` carries Microsoft's files; it is for
local testing and must not be published.

### Only with `make system DRIVERPACK=...`

Off by default and never set in CI ([docs/DRIVERPACK.md](docs/DRIVERPACK.md)).
`scripts/driverpack.sh` clones the driver libraries listed in
`scripts/driverpack.list` at their pinned commits and copies their driver
folders, unchanged (compressed files stay compressed), to `C:\DRIVERS\` on
`system.img`, with an index made by `drvinst /X`. Nothing is installed at
build time.

| Component | License | Source |
|---|---|---|
| Windows 98 QuickInstall base driver library: hardware makers' Windows 95/98 display, sound, disk controller and USB drivers | each driver's maker's terms; the collection states "All drivers belong to their respective vendors" and has no licence of its own | [oerg866/win98-driver-lib-base](https://github.com/oerg866/win98-driver-lib-base) at the commit in `scripts/driverpack.list` |
| Windows 98 QuickInstall extra driver library (Radeon, GeForce, Matrox, VBEMP, Sound Blaster Live, AC'97, HD Audio and others) | the same | [oerg866/win98-driver-lib-extra](https://github.com/oerg866/win98-driver-lib-extra) at the commit in `scripts/driverpack.list` |

An image built with `DRIVERPACK` carries those makers' files; it is for
local use and must not be published.

The source of the FreeDOS kernel, FreeCOM, FreeType and ReactOS binaries
in the images is at the pinned commits and release above. FreeType is
built as it is, with our option, module and C library headers
(`w32/w98ttf/w98ftopt.h`, `w98ftmod.h`, `w98ftlib.h`) and its memory and
file functions in `w32/w98ttf/ttf.c` in place of its `ftsystem.c`. The ReactOS drivers
are built from those sources with changes of ours in
`ntkern/reactos/patches/` (GPL-2.0 like the files they change): PortCls's
WaveCyclic render pin copies data ahead of the hardware position, its
MIDI pin takes states and writes, and a registered subdevice keeps its
port. Two files of PortCls are left out: `miniport_dmus.cpp`, which is
Microsoft's sample code (not used, by our clean-room rules), and
`miniport_fmsynth.cpp`, a stub; `ntkern/portcls/` (ours) takes their
place. `ntkern/reactos/include/`
(ours) stands in for two of its generated or library headers.

`tests/wine/` itself (`winetest.c`, `support.c`, `compat.h`,
`include/d3d9on12.h`, the lists) is ours, GPL-2.0-or-later.

## Toolchain

Built from source by `scripts/toolchain.sh` and `scripts/qemu.sh`
(versions in `scripts/toolchain.env` and `scripts/qemu.env`). They are
used to build and test win98rw and are not shipped, except for the
libraries below, which are linked into our binaries.

| Component | License | In our binaries |
|---|---|---|
| GCC (C and C++, without `libstdc++`) | GPL-3.0-or-later | `libgcc`, in our binaries, under the GCC Runtime Library Exception 3.1 |
| binutils | GPL-3.0-or-later | no |
| MinGW-w64 headers and runtime | mostly public domain, some parts ZPL 2.1 and other permissive licenses (`COPYING.MinGW-w64-runtime.txt` in its sources) | import libraries and GUID libraries (`libkernel32.a`, `libuuid.a`, `libdxguid.a`, ...) in every Win32 binary, `libntoskrnl.a` and `libhal.a` in `TESTWDM.SYS`; the DDK headers for the WDM layer; the start-up code and `libmingwex` in the programs built without `-nostdlib` (`CONTROL.EXE`, `REGEDIT.EXE`, `DRVINST.EXE`, the DirectX call logger, some test programs) |
| NASM | BSD-2-Clause | no |
| QEMU | GPL-2.0 | no (`tools/qprof/qprof.c` is a QEMU plugin of ours) |

## Not included

- No Microsoft files: no Windows 98 binaries, drivers, `GM.DLS` or
  DirectX runtime, neither in the repository nor in CI artifacts.
  The Visual C++ runtime installers are fetched only on request, for a
  local image (above).
  Windows 98 and vendor drivers are used only locally, for comparison
  and testing ([docs/CLEANROOM.md](docs/CLEANROOM.md),
  [docs/BENCH.md](docs/BENCH.md), [docs/TESTING.md](docs/TESTING.md)).
- Winamp and IrfanView, which win98rw runs, are not distributed with
  it; you install your own copies ([docs/TESTING.md](docs/TESTING.md)).
- 86Box is not included; `86box/` holds only our machine profiles.

## Used as references only

The following were read for how something behaves or how a format is
laid out. None of their code is in win98rw; the code that follows them
was written by us, and its comments name the source. The rules for
this are in [docs/CLEANROOM.md](docs/CLEANROOM.md).

| Source | License | What for |
|---|---|---|
| Wine conformance tests | LGPL-2.1-or-later | return codes and behaviour the documentation leaves open: DirectDraw, Direct3D, DirectSound, DirectInput, OLE32, QUARTZ, AMSTREAM, USER32 |
| Wine `mciavi32`, `dplayx.spec`, the MCI sequencer | LGPL-2.1-or-later | details of MCIAVI32 (`w32/mciavi32/mciavi.c`), the DPLAYX exports, MCI sequencer defaults (`w32/winmm/mciseq.c`) |
| Wine `misc/registry.c` (releases of 1998-2002), "The Windows 95 Registry File Format" by B.D. | LGPL-2.1-or-later; text | the CREG hive format (`common/creg.c`) |
| FFmpeg decoders (Cinepak, Microsoft Video 1, MS ADPCM, IMA ADPCM, MPEG-1) | LGPL-2.1-or-later | checking our decoders (`w32/msvfw32/cvid.c`, `msvc.c`, `w32/msacm32/codecs.c`) and the expected frames of the tests |
| Linux sound drivers (`intel8x0`, `es1688`, `es18xx`, `ymfpci`, `pcsp`) | GPL-2.0 | register details of the sound chips (`w32/winmm/ac97.c`, `sb.c`, `kernel/pcspk.c`) |
| The MultimediaWiki | text | the Cinepak and Microsoft Video 1 formats |
| The LZ4 block format description (`lz4_Block_format.md`, LZ4 project) | BSD-2-Clause | the image of the desktop while a DOS program has the machine (`kernel/lz4.c`, [docs/DOSRUN.md](docs/DOSRUN.md)); the output was checked against the reference decoder |
| ReactOS, Mesa, X.Org, DXVK, d3d8to9 | various | allowed reading material for DirectX ([docs/directx/README.md](docs/directx/README.md)) |
