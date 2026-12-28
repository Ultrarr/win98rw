# win98rw Settings

The **win98rw Settings** page of the Control Panel (`CONTROL settings`)
stores its switches in the registry. DOS environment variables override
those values. A few [diagnostic switches](#diagnostic-switches-outside-the-control-panel)
have no control on the page.

## Where a setting lives

| | |
|---|---|
| Registry | `HKEY_LOCAL_MACHINE\Software\win98rw\Settings`, value `<NAME>` (a string; a DWORD is read as its decimal number), saved in `SYSTEM.DAT` |
| Environment | `SET W98RW_<NAME>=value` before `W98RW` (the kernel's switches) or before `W32RUN` (the others): wins over the registry |
| Default | no value and no variable; picking the default on the page removes the value |

Who reads them:

- **The kernel** through `vmm_getenv` (`kernel/vmm.c`): a `W98RW_` name
  that is not in the loader's environment is looked up with
  `registry_setting` (`kernel/regapi.c`). The hives are read before the
  kernel's own drivers start (`registry_hives_early` in `kernel/v86.c`),
  so even `DISK`, `IDEDMA` and `USB` come from the registry. VxDs that call
  `Get_Environment_String` for a `W98RW_` name get the same answer.
- **Win32 DLLs and programs** through `GetEnvironmentVariableA`: KERNEL32
  answers a `W98RW_` name that is not set from the same key (`k32_setting`,
  `w32/kernel32/nls.c`). Nothing else in the DLLs had to change.
  `SetEnvironmentVariable(name, NULL)` removes only the variable; the
  registry's value is then seen again.

The page tells you when to restart win98rw. Some kernel limits are read
on demand. For example, a DOS VM gets its DPMI limit when it starts a
client, and XMS reads its limit on each memory query. Most Win32 switches
take effect the next time the program starts. KERNEL32 reads `TRACE` once
per `W32RUN`, so restart the desktop to change tracing for its children.

## The switches

The page has two lists: **General** and **Advanced** (switches for tests
and logs). The table follows `cpl_opts` in `tools/control/settings.c`.
The numeric ranges are the limits enforced by the Control Panel.

| Name | Values (default first or as said) | Read by | What it does |
|---|---|---|---|
| `DISK` | `ON`, `BIOS` | kernel | `BIOS` leaves every drive and USB controller to DOS and the BIOS, even with `USB=ON` |
| `IDEDMA` | `AUTO`, `ON`, `OFF` | kernel | DMA on IDE drives: where the BIOS set it up, always, never ([cleanroom/disk.md](cleanroom/disk.md)) |
| `IDE32` | `AUTO`, `OFF` | kernel | PIO transfers of IDE drives in 32-bit units, where a test read at startup shows that the controller takes them ([cleanroom/disk.md](cleanroom/disk.md)) |
| `FLOPPY` | `ON`, `OFF` | kernel | the kernel's own driver of the diskette drives, with long file names ([cleanroom/disk.md](cleanroom/disk.md#11-diskettes)). `OFF`: DOS and the BIOS serve them, names are 8.3. Close files and wait for writes to finish before changing disks. Inserting another disk can discard pending writes. |
| `DISKWAIT` | `ON`, `OFF` | kernel | a Win32 thread or a DOS VM that waits for a read of the disk or CD lets the others run meanwhile ([cleanroom/disk.md](cleanroom/disk.md#10-waiting-for-the-disk-without-stopping-the-others)); `OFF`: the kernel waits inside the call, and everything waits with it |
| `VCACHE` | 32–4096, default 256 | kernel | VCACHE's size in KiB |
| `USB` | `ON`, `OFF` | kernel | `ON` enables the USB stack with `DISK=ON`. `OFF` leaves the controllers with the BIOS ([USB.md](USB.md#environment-variables)) |
| `PCCARD` | `AUTO`, `ON`, `OFF` | kernel | memory cards in PC Card (PCMCIA) sockets become drives ([cleanroom/pccard.md](cleanroom/pccard.md)). `AUTO` leaves the sockets of a CardBus bridge alone, and a card the BIOS or a DOS driver already uses; `ON` takes both |
| `P6EMU` | `1`, `0` | kernel | P6 instruction emulation (CMOV and others) |
| `SWAP` | `ON`, `OFF` | kernel | the swap file: pages of programs go to disk when memory runs short ([SWAP.md](SWAP.md)) |
| `SWAPSIZE` | 1–1024, default 32 | kernel | the swap file's size in MiB, at most half the drive's free room |
| `SWAPGROW` | `ON`, `OFF` | kernel | the swap file grows when programs commit more than it holds, up to half of the drive's room (its free room and the file) and 1024 MiB; back to `SWAPSIZE` at the next start ([SWAP.md](SWAP.md#settings)). `OFF`: it stays at `SWAPSIZE` |
| `FILEPAGES` | `ON`, `OFF` | KERNEL32 | programs' code and data and views of mapped files are read from their files when first touched, and unwritten pages are dropped instead of swapped ([SWAP.md](SWAP.md#pages-of-files)); `OFF`: a program's file is read whole when it starts. Read at the next start of win98rw |
| `EMS` | `ON`, `OFF` | kernel | expanded memory (EMS 4.0) in every DOS VM, with its page frame in upper memory ([EMS.md](EMS.md)) |
| `UMB` | `AUTO`, `OFF`, ranges | kernel | which upper memory pages the EMS page frame and the upper memory blocks use: the free ones, none, or segment ranges such as `D000-E6FF,C800-CBFF` ([EMS.md](EMS.md#where-it-goes)) |
| `APM` | `ON`, `OFF` | kernel | power management through the APM BIOS: the battery, Stand By, the BIOS's sleep requests ([cleanroom/apm.md](cleanroom/apm.md)); `OFF`: the kernel disconnects and the BIOS manages power by itself |
| `GART` | `AUTO`, `ON`, `OFF` | kernel | AGP memory: the chipset's GART through Windows 98's GART miniport for the host bridge (`PCIMP.PCI`, [cleanroom/gart.md](cleanroom/gart.md)); `AUTO` loads it when a display adapter has the AGP capability, `ON` also without one (tests), `OFF` never |
| `ISAPNP` | `ON`, `OFF` | kernel | find Plug and Play cards in ISA slots, give them resources and load their drivers ([cleanroom/isapnp.md](cleanroom/isapnp.md)); off, the cards stay as the BIOS or a DOS program set them |
| `VCPI` | `ON`, `OFF` | kernel | VCPI 1.0 for a DOS program that has the machine to itself (no desktop, no other VM), as in MS-DOS mode; never in DOS windows ([VCPI.md](VCPI.md)) |
| `SNDARB` | `ON`, `OFF` | kernel | the sound card for one user at a time, a DOS program or Windows programs ([SOUNDARB.md](SOUNDARB.md)); `OFF`: everyone writes to it |
| `DOSRUN` | `OFF`, `AUTO`, `RAM`, `DISK` | KERNEL32 | `OFF` (default): a DOS program runs in a DOS window next to the desktop; the others hand it the whole machine, with the desktop's image where the kernel decides, in memory or on disk ([DOSRUN.md](DOSRUN.md)) |
| `VMDPMI` | `ON`, `OFF` | kernel | a DPMI host in every DOS VM ([DOSRUN.md](DOSRUN.md#dpmi-in-dos-windows)); `OFF`: only the system VM has DPMI |
| `VMDPMIMEM` | 0–1048576 KiB, default 0 (auto) | kernel | [DPMI memory per DOS client](DOSRUN.md#dpmi-in-dos-windows). Nonzero values are rounded down to whole 4 KiB pages with a 1 MiB minimum. |
| `VMXMS` | 0–1048576 KiB, default 0 (auto) | kernel | the most free extended memory XMS reports to DOS programs; 0 (auto): at most 32767 KiB through the XMS 2.0 query (08h), as games that read it as a signed number need (Aladdin), everything through the XMS 3.0 query (88h). Allocation is not limited |
| `IMPORTS` | `lazy`, `strict` | KERNEL32 | `strict` refuses to load a program with a missing import (by default the import fails only when called) |
| `SOUND` | `auto`, `wdm`, `native`, `sb`, `wss`, `ac97`, `spk`, `none` | WINMM | the sound driver ([WINMM tests](testing/sound.md#sound-in-win32-programs-winmm)) |
| `MIDI` | `fm`, `mpu` | WINMM | which MIDI port `MIDI_MAPPER` plays on first |
| `FM` | `3`, `2`, `0` | WINMM | the OPL chip as an OPL3, as an OPL2, or not used |
| `PCSPK` | 0–149, default 64 | WINMM | 0 disables the PC speaker as a wave device. Values 40–149 set the PIT counts per carrier tick ([what it costs](testing/sound.md#what-the-pc-speaker-costs)). Values 1–39 leave the default unchanged. |
| `AC97` | `AUTO`, `48` | WINMM | `48`: fixed 48 kHz on an AC'97 codec whose variable rate is broken |
| `WSS` | text, `A530 I5 D1` | WINMM, kernel | a Windows Sound System codec's resources (also the kernel's WSS device node) |
| `DMPORT` | `auto`, `synth`, `fm`, `mpu` | DMUSIC | the default DirectMusic port ([directx/dmusic.md](directx/dmusic.md)) |
| `DMLATENCY` | 20–400, default 80 | DMSYNTH | how many ms ahead the synthesizer writes |
| `ACCEL` | `1`, `compat`, `0` | GDI32, DDRAW | the chip driver: full, the older Cirrus chips' subset, none ([directx/hal.md](directx/hal.md)) |
| `HWCURSOR` | `1`, `0` | GDI32 | hardware cursor |
| `OVERLAY` | `1`, `0` | GDI32 | the chip's overlay |
| `DDHAL` | `1`, `0` | DDRAW | DirectDraw on the chip driver |
| `FPS` | `0`, `1`, `2`, `3` | DDRAW | the [frame counter](directx/framerate.md) of full-screen programs: off, the rate in the corner of the screen, a report in `C:\FPS.TXT`, both. Read when a program starts |
| `MODEX` | `0`, `1` | GDI32 | `1`: VGA Mode X in place of VBE modes of 320x240, 320x400, 360x240, 360x480 at 8 bpp |
| `D3DHAL` | `0`, `1` | D3DIM, DDRAW | the software device shown as a HAL ([directx/d3d.md](directx/d3d.md)) |
| `D3DTEXMEM` | 0–262144 KiB, default 0 | D3DIM | the [budget for texture copies](directx/d3d.md). Zero uses a quarter of total physical memory, at least 1 MiB. |
| `TRUETYPE` | `1`, `0` | GDI32 | the system's text (menus, captions, dialogs, the shell) in TrueType; `0`: the raster fonts. Read at the next start of win98rw: the stock fonts are made once ([NLS.md](NLS.md#truetype)) |
| `DRAGFULL` | `AUTO`, `1`, `0` | USER32 | "Show window contents while dragging" (`SPI_GETDRAGFULLWINDOWS`): `1` a window moving or sizing is redrawn at every step, `0` only an outline moves; `AUTO` (the default): `1` on a Pentium or later, `0` on a 486 ([MOUSE.md](MOUSE.md#moving-and-sizing-windows)) |
| Advanced | | | |
| `VIDEO` | `WxH`, `WxHxBPP`, `off` | GDI32, VDD | desktop mode instead of the Display page's (`HKLM\Config\0001\Display\Settings`). Set before W98RW to give the mode to Windows 98 drivers via VDD as well. `off` disables graphics in GDI32. |
| `DISPLAY` | `AUTO`, `OFF`, `NAME.DRV` | GDI32, kernel | the display driver of the desktop. `AUTO` or empty: the [driver installed](DRIVERPACK.md#what-loads-an-installed-driver) for the adapter, else VBE. `OFF`: VBE. `NAME.DRV`: this Windows 98 display driver, from the path given, the current directory or `WINDOWS\SYSTEM` ([cleanroom/win16-display.md](cleanroom/win16-display.md)); its mini-VDD loads by itself only when it is the installed driver's |
| `DRV16` | `FILE.DRV` | WINMM | the native sound backend's driver, chosen by hand |
| `IOS` | `ON`, `OFF` | kernel | Windows 98 IOS port drivers at start ([cleanroom/ios.md](cleanroom/ios.md)) |
| `SWAPFILE` | path, `C:\pagefile.swap` | kernel | where the swap file is (a FAT drive of the kernel's IDE disks) |
| `NOPNPBIOS` | `0`, `1` | DRVINST, CONTROL | finding drivers looks at PCI devices only |
| `DDCPU` | `auto`, `486`, `pentium`, `mmx` | DDRAW | blitter choice (`mmx`: no SSE, which only the Pentium II build has) ([directx/ddraw.md](directx/ddraw.md)) |
| `DSCPU` | `auto`, `486`, `pentium` | DSOUND | the mixer's integer kernels on a CPU with MMX ([directx/dsound.md](directx/dsound.md)) |
| `D3DCPU` | `auto`, `486`, `pentium` | D3DIM, D3D8, D3D9 | Direct3D's code for an older processor (either: no SSE) |
| `D3DSPAN` | `auto`, `generic` | D3DIM | no specialised pixel loops |
| `DDOVERLAY` | `auto`, `soft` | DDRAW | overlays drawn by the CPU when the chip has none (tests) |
| `USBCON` | `ON`, `OFF` | kernel | the kernel log on a USB serial adapter |
| `COM` | `ON`, `OFF`, `COM1`, `COM2`, `COM3`, `COM4` | kernel | the kernel's serial port ([SERIAL.md](SERIAL.md)): the first of COM1, COM2 that answers, none, or that one |
| `COMBAUD` | `115200`, `57600`, `38400`, `19200`, `9600` | kernel | its speed |
| `COMFLOW` | `AUTO`, `ON`, `OFF` | kernel | RTS/CTS: once CTS is seen, always, never |
| `COMLOG` | `ON`, `OFF` | kernel | the kernel log on the serial port |
| `COMAGENT` | `ON`, `OFF` | W98AGENT | the serial test agent starts with the desktop ([W98LINK.md](W98LINK.md)) |
| `COMWATCHDOG` | 0–3600 seconds, default 0 (off) | W98AGENT | the agent arms the kernel's watchdog: the machine restarts when the agent stops answering it for that long ([SERIAL.md](SERIAL.md#restarts)) |
| `COMBREAK` | `ON`, `OFF` | kernel | three breaks on the serial line within 3 s restart the machine |
| `PANICREBOOT` | 0–3600 seconds, default 0 (off) | kernel | a panic restarts the machine after that long |
| `LOGFILE` | `ON`, `OFF` | kernel | the kernel log on a kernel-managed IDE FAT drive C: in `C:\W98RW.LOG` (the previous start's in `C:\W98RW.OLD`), see [Kernel log](testing/boot.md#the-kernel-log) |
| `TRACE` | `0`, `1`, `2` | KERNEL32 | loader messages and every program's debug output (OutputDebugString, the other `*TRACE` logs) on the debug console (port E9h); `2` also puts each line in the kernel log as `w32: ...`, for emulators without that port (86Box: the COM1 log) |
| `APITRACE` | `0`, `1` | KERNEL32 | every call a program or its DLLs make to another module (`api MODULE!name from address`), except calls into Delphi packages (`.DPL`, `.BPL`), which export class tables as data: slow, for finding where a program gives up |
| `W16TRACE` | `0`, `1` | GDI32, WINMM, W16HOST | the 16-bit drivers' calls |
| `DDTRACE`, `D3DTRACE` | `0`, `1` | DDRAW; D3DIM, D3D8, D3D9 | call logs |
| `NTKTRACE` | `0`, `1`, `2` | NTOSKRNL | the WDM layer's messages ([WDM.md](WDM.md)) |
| `REGTRACE` | `0`, `1` | kernel | each registry open, create, query and write a Win32 program makes, with the key path, value name and result, in the kernel log (`reg: ...`) |
| `VMMTRACE` | `0`, `1` | kernel | trace VMM selector, page and VDD services (`vmm: ...`). Test boots (`W98RW /T`) always enable this trace. |
| `LINKS` | `0`, `1` | kernel | every VMM/VxD service a VxD links to, in order |
| `IFSLOG`, `IOSLOG`, `LFNLOG`, `USBLOG` | `0`, `1` | kernel | every file system driver call, IOS request, long file name call from DOS, USB transfer |
| `VDSBDA` | `0`, `1` | kernel | experiment: sets the VDS bits (28h) of the BIOS data byte 40:7Bh as Windows 98 SE shows them ([vds.md](cleanroom/vds.md#the-bios-data-byte-407bh)); DOS programs would then expect VDS in V86 mode, which is not answered |
| `PMAPILOG` | `0`, `1` | kernel | every VxD protected-mode API entry a program asks for (INT 2Fh AX=1684h) and every call into a loaded VxD's API, with registers in and out, ES and DS included (`vmm: PM API ...`) |
| `DPMITRACE` | `0`, `1` | kernel | every software interrupt a protected-mode program or 16-bit driver makes (except INT 31h and the idle call INT 2Fh AX=1680h), with registers and the caller's address (`dpmi: INT ...`); DOS machines' programs are marked `(DOS VM)`. Very long: for one program's start-up |
| `PCSPKTAP` | 0–1000000, default 0 (off) | WINMM | log the first N PC speaker pulse widths of each sound, when it stops, for tests |

For `UMB`, `SOUND` and `DMPORT`, an explicit `auto` (any case) selects
the same automatic choice as the default. A valid DirectMusic
`DefaultOutputPort` in the registry still takes precedence.
Use an explicit `0` in the environment to disable
`NOPNPBIOS`, `LINKS`, `IFSLOG`, `IOSLOG` or `W16TRACE` even if the registry
sets it to `1`.

## Diagnostic switches outside the Control Panel

Set the following in DOS before starting `W98RW`. They use the kernel's
normal environment and registry lookup.

| Variable | Default | Effect |
|---|---|---|
| `W98RW_FATFSD=D` | No letters | Reserve a second primary ATA FAT partition for a registered [file system driver](cleanroom/ifsmgr.md#stock-vfat-on-a-second-volume) through IOS. Letters D–Z, case insensitive (e.g. `DE`). A–C are ignored. Use a disposable disk. The [built-in FAT FSD](cleanroom/fatfsd.md) runs below the priority of stock VFAT. |
| `W98RW_NOVXD=1` | Off | The kernel loads no VxDs named by the registry's `StaticVxD` or SYSTEM.INI's `device=`: a way to start when one of them stops the machine, as Windows 98's Safe Mode. Those on W98RW.COM's command line still load. |
| `W98RW_VDD_PNP=0` or `NAME.VXD` | On, any name | CONFIGMG offers the enabled display node to the loaded mini-VDD that the installed `*vdd` entry names, as Windows 98 SE does. `0` turns this off; a name limits it to that mini-VDD. Compare [BASE and ATIR3](testing/rage-pro.md) separately. On [Radeon](testing/radeon.md) the mini-VDD registers but declines the node, as on SE. |
| `W98RW_DDC=0` | On | Do not ask the monitor for its EDID block at boot. The adapter then keeps the monitor it had, or gets [Default Monitor](cleanroom/configmg.md#the-monitors-devnode). For a video BIOS that hangs or takes long in `INT 10h` AX=4F15h. |
| `W98RW_DDRAW_WC=0` | Automatic | DDRAW.VXD withholds physical write combining from mini-VDDs. CPU detection and other mapping interfaces are unchanged. |

Set the following before `W32RUN`. They use the Win32 lookup described above.

| Variable | Default | Effect |
|---|---|---|
| `W98RW_VBEBANK=1` | Off | GDI32 uses the 64 KiB bank window of VBE 1.2 on any card (`video.img` tests [DOS windows](structure/tests.md#windows-and-applications) with it). |
| `W98RW_W16LOG=file` | Off | W16HOST enables tracing and appends Win16 calls to the named file. |
| `W98RW_ACCEL_VLB=0` | Automatic | Disable [legacy local bus acceleration](testing/drivers.md#chip-drivers-on-the-laptops) while keeping PCI detection. |
| `W98RW_ESCTRACE=1` | Off | Trace [display escapes and profile reads](testing/gart.md#agp-gart-on-86box) with `W98RW_TRACE` enabled. |
| `W98RW_DRV16MORE=FILE.DRV` | None | WINMM loads [a second 16-bit driver](cleanroom/mmsystem-drivers.md) for MIDI output and the mixer. |

A [tracing build of D3DRM](directx/d3drm.md#tests-and-debugging)
(`RMTRACE=1`) also reads `W98RW_D3DRMTRACE`. It is off by default.

The old `W98RW_W16PTR` override was removed in #446.
[NE fixups 11 and 13](cleanroom/win16-display.md#ne-fixups-of-types-11-and-13)
now follow the same rules for every module.

`BLASTER` stays a plain DOS variable because DOS programs read it too.

## Adding a switch

1. Read it with `vmm_getenv("W98RW_NAME")` in the kernel or
   `GetEnvironmentVariableA("W98RW_NAME", ...)` in a DLL; the registry
   comes with it. Treat a missing value as the default.
2. Add a row to `cpl_opts` in `tools/control/settings.c`: `CH` (a
   choice: the values with `|` between them and the default's index),
   `NUM` (a number: default, lowest, highest) or `TXT` (free text); the
   group (`GEN` or `ADV`) and 1 if the change needs a system or desktop restart.
3. Give it the next free block in `tools/control/cplres.h`
   (`#define S_OPT_NAME 1000 + 4 * n`) and three strings in each language
   of `tools/control/control.rc`: `S_OPT_NAME` the name, `S_OPT_NAME + 1`
   one line of help, `S_OPT_NAME + 2` the choices' labels with `|`
   between them, in the order of the values (not for numbers and text).
4. Add it to the table above. List each choice in backticks, default first.
   For numbers, give the range and default as in `VCACHE`.
   Run `make check-settings` to compare names, groups, choices, ranges
   and defaults with the table and verify the labels in both languages.

`make hosttest` checks the table (unique names and strings, defaults in
range); `CONTROL /T` sets a number and a choice through the page, checks
that KERNEL32 hands the number to programs, and removes both; the test
images carry `VCACHE=320` in the registry (`tests/registry/SETTINGS.INF`)
and the main run checks that the kernel used it.
