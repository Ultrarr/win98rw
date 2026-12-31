# Plan and status

What is done, what is left and what was decided. PR numbers are given so
that the discussions can be found on GitHub. This file keeps the state
only; how things work is described elsewhere:

- the code, module by module: [STRUCTURE.md](STRUCTURE.md);
- the DirectX stages DX-0…DX-10: [directx/plan.md](directx/plan.md);
- the games and programs that were run: [GAMES.md](GAMES.md);
- speed and memory against Windows 98: [BENCH.md](BENCH.md).

## Goal and approach

Windows 98 stands on two layers: the VMM32 kernel with its VxD drivers,
and real-mode DOS underneath. win98rw replaces VMM32 and keeps DOS
(FreeDOS), so that real Windows 98 drivers and DOS games serve as
compatibility tests from the start. On top of the kernel come our own
Win32 layer, our own shell and system programs, DirectX and support for
existing Windows 98 drivers on the test laptops
([HARDWARE.md](HARDWARE.md)). The point
of the project is to do the same work with less memory and CPU than the
original, which is measured in every full CI run.

The system is minimal. Our own programs: a shell with a taskbar, a file
manager, a control panel, a registry editor, a DOS window. The media
player and the image viewer are third-party (Winamp, IrfanView). There is
no Internet Explorer, help system, networking (modems included) or
printing. Applications can use COMCTL32's [property sheets and wizards](cleanroom/propsheet.md).

## Work order

Start from `origin/main`. Use the [next checks](#next-checks) or choose an [area](#work-by-area).
Each linked task gives its status, prerequisites and completion checks.
In C06b, C is the area, 06 the task and b one step. The numbered
[stages](#stages) group subsystems. A pass applies only to the driver,
bus and profile tested.

### Next checks

A reproducible kernel panic, hang or data loss takes priority. For heap
damage, preserve the [H01 test order](testing/win32.md#wine-sequence-through-d3d9-stateblock).

#### Work without physical devices

The first checks for **18**, **26**, **25**, **23**, **24**, **20** and **21**
are recorded below under their original IDs. Start a repeat with the
[removable disk checks](#removable-disks-first). For Win32 regressions,
compare the parent process on both systems using the
[SE procedure](directx/winetest.md#user32msg-on-windows-98-se).
Keep per-thread input [H20](plan/win32.md#h-stability-and-compatibility) and KERNEL32 paging
[17](#deferred) deferred.

Use separate build directories and disposable disk copies for independent
lanes. Keep one task per pull request. Compare with Windows 98 SE on the
same profile and record the build, driver, settings and result. If SE has
the same limitation, document it and close the comparison. Keep data
integrity checks even where SE loses data.

| ID | Lane | Evidence | Result and remaining work |
|---|---|---|---|
| 18 | Sound · QEMU | `DMTEST` checks [DirectMusic band changes](directx/dmusic.md#segments) in a synthetic `DMSG`. The patch events and test tone were [checked against SE](directx/dmusic.md#testing). Style and chord parameters passed. The [wave comparison](directx/dmusic.md#testing) covers sequential variations, loops, offsets and streaming. The same DLS patch plays [pattern notes](directx/dmusic.md#testing) with alternating velocities and a chord-relative pitch. [Styles](directx/dmusic.md#styles) with commands, motifs, bands, mutes and chord intervals play the SDK's samples [note for note as SE does](directx/dmusic.md#styles-against-windows-98-se) (#952). [Chord maps and the composer](directx/dmusic.md#the-composer) follow SE's rules (#954). | Done (#952, #954): DMTEST checks events and recorded tones. The port now applies [reverb](directx/dmusic.md#testing). SE and win98rw both play the scheduled 250 ms tones with effects off. The recorded tails still differ with effects on. |
| 26 | COMCTL32 · QEMU | [SysPager](testing/win32.md#syspager) now runs the GUITEST cases on both axes. PAGETEST matched Windows 98 SE for child geometry, buttons, mouse, timers and child notifications including tooltips and date formats. | [Wine pager](directx/winetest.md#the-system-dlls) passed all 2960 checks on SE and win98rw on 30 December 2026. The test checks the two Unicode stubs and exercises both notification formats on ANSI windows. Drag and drop remains open. |
| 16 | Input · 86Box | [Virtual joystick checks](testing/input.md#virtual-joystick-on-the-sdl-backend) passed on SB16, including two and four axes, buttons, calibration, reconnect, Doom II in a DOS window and Quake II. The answers now [match Windows 98 SE](directx/dinput.md#joysticks-against-windows-98-se) (#950). | Emulator checks complete. Physical HID hotplug and laptop game ports remain hardware checks. |

#### Removable disks first

Repeat the [diskette](cleanroom/disk.md#11-diskettes) and
[USB](cleanroom/fatfsd.md#removable-disks) checks on disposable images.
The default swaps at once, `wait` waits five seconds before each change,
and `absent` ejects A after a write and leaves it out.

```sh
make CPU=pmmx images
for mode in normal wait absent; do
    CPU=pmmx VOLSWAP_MODE=$mode bash scripts/volswap.sh "build/pmmx/logs/$mode" || exit 1
done
```

<a id="scheduled-runs"></a>

#### Disk and game checks

| ID | When | Run and evidence |
|---|---|---|
| 20 | Rehearsed 29 December 2026 | [Fresh CI disks on 86Box](testing/boot.md#laptop-profiles-on-29-december-2026) reached the desktop on the 20CT, 70CT and C1X stand-ins. The 70CT completed W98BENCH and returned to DOS with acceleration both on and off. Allow at least 75 minutes on a similar host for the accelerated run. Retest the 20CT mouse on build 9001 and ES1869 sound with its PnP ROM. [CL-PD6722](testing/pccard.md#cold-boot-on-29-december-2026) passed the separate cold boot, write and host readback. |
| 21 | Repeated 29 December 2026 | [Diablo](GAMES.md#game-regressions-on-29-december-2026) saved, loaded and restarted. Compared the same Warrior on win98rw and SE. Dungeon Keeper and both NFS controls passed. Worms stayed in the menu after Escape on both systems. Quit returned 1215 on each. The new recording played to completion on win98rw. [Colin McRae Rally](GAMES.md#rally-on-the-29-december-build) drove and quit through both menus with status 13. SE requested the original disc. Keep the stage comparison open until a suitable disc is available. |

#### Deferred

| ID | Task | When to reconsider |
|---|---|---|
| 17 | Keep loading KERNEL32 in full in `w32/w32run.asm` (Egor, 28 December 2026). | Revisit only if a low-memory workload shows real pressure. The estimated 80–90 KB saving is shared across processes. First measure [memory and start times](BENCH.md#against-the-reference-27-december-2026) and disk stalls. Any experiment must preserve the fixed base and avoid recursive faults in the pager. Check `make test-kernel32`, `make test-dpmi`, `make test-start` and `make bench`. |

#### Emulator and host checks after SysPager

Repeat these checks when changing the corresponding code or test images.

| ID | Where | First test and decision |
|---|---|---|
| 23 | QEMU · [Direct3D 8 and 9](directx/winetest.md#what-is-left-of-direct3d-8-and-9) | [DXT, YUY2 and UYVY storage](directx/d3d8.md#dxt-and-packed-yuv-storage) passed the SE reference device in 86Box and win98rw in QEMU. D3D8TEST checks creation, sizes, pitches, locks and lifetime. D3D8TEST and D3D9TEST passed on VBE and W16H555. [Texture locks and mip levels](directx/d3d8.md#direct3d-8-texture-locks-and-mip-levels) also passed on SE and both drivers, including UpdateTexture. Direct3D 9 [adapter and validator checks](directx/d3d8.md#adapter-queries-and-shader-validation-on-se) passed on SE with 9.0c and win98rw. The vendor Rage Pro Turbo AGP driver also creates a HAL device on SE with DirectX 9.0c. D3D8TEST now covers volume and scratch cube storage against the 8.1 REF device. P8 and palette rejection match the SE Rage Pro HAL. The Wine tests check managed data across locks and independent texture size limits. Both Wine visual tests have a zero-failure limit after the windowed flip fix. Mode enumeration, type queries and Direct3D 9 conversion and autogen checks were compared with SE. GetFocus hides other threads’ windows. The full input queue work stays deferred under H20. |
| 24 | Host and QEMU · [Setup](SETUP.md#tests) | `make check-setup` injects delete failures during rollback, checks warnings, backups and the first-start marker, and verifies selection across three pages up to entry 32. `make test-setup` runs the host checks and the eight disposable disk scenarios. |
| 25 | QEMU · [DOS graphics](DOSGFX.md#tests) | `kernel/vvga.c` handles RCL and RCR on planar memory. [GFXTEST](DOSGFX.md#tests) compares both carry inputs with register results on VGA and in the window. DOSPRMPT checks pixels in mode 12h and mode X, including DPMI. Passed locally on QEMU 486 and Pentium III. The main and video groups cover the window. Video also runs the full-screen reference. [BIOS character reads](DOSGFX.md#reading-a-character-in-graphics-modes) matched SE in five modes. [Text panning](DOSGFX.md#text-mode-panning) and the [full-screen mode 13h mouse](MOUSE.md#full-screen-mode-13h) were checked against SE. [Remaining work](DOSGFX.md#left) includes other cursor modes and planar drawing speed. |

#### What still needs hardware

Leave [laptop checks](plan/hardware.md#checks-waiting-for-a-laptop) open
for real BIOS boot, battery and lid events, LCD output, dock ports, sound
and drive timing. A successful rehearsal covers only the emulated devices.
[D04](plan/display.md#d-radeon-and-mobility) needs an RV100 command
processor missing from QEMU. [G10](plan/vxd.md#blocking-vxd-calls) can
resume in an emulator if a driver that blocks in `DeviceIoControl` is found.

#### Completed checks from the 27 December queue

| ID | Lane | Task | Result | Checks | Code |
|---|---|---|---|---|---|
| 1 | Measure | Speed of `main` against the [reference of 25 December](BENCH.md#against-the-reference-27-december-2026) | Done (#883): nothing in the CI bench is more than 5 % worse. W98BENCH found small heap blocks, messages to another process, the clock and program starts; corrected. The new reference is of 27 December. | `make bench` on the pinned QEMU, W98BENCH and W98BNCHX on both systems. Every row more than 5 % worse gets its cause. | `docs/bench`; a fix goes to the lane that owns the code |
| 2 | Kernel | [DOS programs started by a console program](testing/dos.md#dos-programs-of-console-programs) | Done (#880): they have a DOS machine of their own, the desktop goes on, and output, exit code and redirection are as on SE. They ran in VM 1 and the desktop waited until they ended. Batch files, compilers and unpackers do this. | A console program starts a long DOS program: the desktop stays alive, output, exit code and redirection as on SE. | `w32/kernel32/start.c`, `kernel/vm.c`, DOSPRMPT |
| 3 | Direct3D | [Wine's DirectDraw tests](directx/winetest.md#what-they-find-today) | Done (#885): [cube maps, driver names](directx/ddraw.md#cube-maps-and-the-palettes-of-levels), [viewports, render targets, lights, loads and vertex buffers](directx/d3d.md#answers-as-on-windows-98-se) answer as on SE. `ddrawmodes` crashed, `d3d` had 42 failures and `dsurface` 51; now 0, 0 and 15, and with SE's own driver 1 against SE's 5. | Counts not above SE's, `DXTEST`, `D3DTEST`, the DirectDraw games of [GAMES.md](GAMES.md) used as controls. | `w32/ddraw`, `w32/d3dim` |
| 4 | Sound | [MPEG audio Layer III](directx/video.md#mpeg-1-mpgfiledll), WAV files and audio media streams in DirectShow | Done (#884, #887): MP3 and WAV files play through DirectShow and MCI, the ACM decodes MP3 and G.711, `IAudioMediaStream` gives samples. SE has no MP3 in its ACM, only in DirectShow. A program that only [sleeps](testing/sound.md#sound-while-the-program-sleeps) goes on playing. | The same probe on both systems: samples within 1 of SE's decoder and FFmpeg's, 17 % of the CPU against 28 %. Left: [Not yet](directx/video.md#not-yet), a [check on the laptops](plan/hardware.md#checks-waiting-for-a-laptop). | `w32/msacm32`, `w32/quartz`, `w32/amstream`, `w32/mpgfile`, `w32/lib/mpa.c` |
| 5 | Kernel | [CD-ROM drive on the disk's channel](cleanroom/disk.md) | Done (#886): the kernel [drives both](BENCH.md#a-cd-rom-drive-on-the-disks-channel), the longest pause of a DLL's load went from 296 to 1 ms, of FM.EXE's start from 189 to 45. Such a disk stayed with the BIOS, and all programs stopped while it worked. Many PCs have the disk and the CD on one cable. | Disk and CD together on one channel in QEMU and 86Box: `FSTEST`, `CDPAGE`, CD audio, pauses with `loadgap.sh`, SE's CDFS and `ESDI_506.PDR` as before. Left: a [check on a real drive](plan/hardware.md#checks-waiting-for-a-laptop). | `kernel/ata.c`, `kernel/mscdex.c`, `kernel/isofs.c` |
| 6 | Direct3D | [Wine's Direct3D 8 tests](directx/winetest.md#what-they-find-today), with cube and volume textures | Done (#889): the software rasterizer draws [cube maps](directx/d3d8.md#cube-and-volume-textures), volume textures exist in the scratch pool. `stateblock` 0 failures (20 before, 89 in Direct3D 9); `device` runs to its end in both versions (it crashed) with [713 and 48 left](directx/winetest.md#what-is-left-of-direct3d-8-and-9), SE itself crashes in it on the Rage Pro; `visual` 5, the same five as SE there. Left: cube maps through a display driver. | Counts not above SE's, Direct3D 9's records fall as well, `D3D8TEST`, `D3D9TEST`, the speed table of [d3d8.md](directx/d3d8.md). | `w32/d3dc`, `w32/d3d8`, `w32/d3d9` |
| 7 | Windows | [Controls and DDE worse than SE](directx/winetest.md#the-system-dlls) | Done (#888): `uitools`, `header`, `progress`, `trackbar` and `updown` are level with SE. `dde` never was worse: SE has 129 failures, not 0. The [sorted list](BENCH.md#against-the-reference-27-december-2026) is 22 % faster than SE's. | Counts not above SE's, `test-user32`, `test-shell`. Use the parent process for `dde`. The earlier zero came from a child. | `w32/user32`, `w32/comctl32` |
| 8 | Sound | [Hardware buffers of DirectSound](testing/sound.md#hardware-buffers-against-windows-98-se) | Done (#890): sounds go to the [driver's own buffers](directx/dsound.md#hardware-buffers) on SBPCI128 and Yamaha DS-XG and start after 2 to 7 ms (SE 3 to 9) instead of 29 to 39. | `DSHWPROB` on both cards in 86Box on both systems: the same capabilities, rules and times. Quake II and Unreal Gold play without a gap. Left: StarCraft and a [check on the YMF744](plan/hardware.md#checks-waiting-for-a-laptop). | `w32/dsound/hw.c`, `kernel/dsound.c` |
| 9 | Kernel | [DOS graphics in a window](DOSGFX.md#left) | Done (#891): Dangerous Dave 2, Flashback and Doom II play in a window and after Alt+Enter both ways; mode 0Fh, split screen, panning and drawing from protected mode work there. SE stops or garbles all three games in a window and refuses VESA modes, so those stay full screen. | `GFXTEST`, `DOSWTEST`, all three games in a window and after Alt+Enter, against SE. | `kernel/vvga.c`, DOSPRMPT |
| 10 | Direct3D | [Several textures and stencil](directx/d3d.md) in software | Done (#895): [30 to 350 clocks a pixel](directx/d3d.md#several-textures-and-stencil) instead of 280 to 2200, SE takes 80 to 1200. Light maps in one pass and shadows use them. Only squares of 8 pixels with stencil and no texture are still slower than SE's, by a sixth to a quarter. | The pixel table against SE, `D3DTEST` and `GLSOFT`, since `tri.c` is shared. | `w32/d3dim`, `w32/w98gl` |
| 11 | Windows | [Tests without a count on SE](testing/win32.md#the-clipboard) | Done (#896, #951). [Compared by function](testing/win32.md#wine-comparisons-by-function) on SE and win98rw. Fixed clipboard formats, cursor copies, bitmap reduction, DC reuse and metafile recording. `FORMATS` agrees on both systems. The comparable functions in four groups have fewer failures in total here. `dib` assumes a bitmap format both systems reject. Differences remain in individual functions, including cursor visibility across threads. | Keep the per-function counts. Revisit cross-thread `ShowCursor` if an application needs it ([H20](plan/win32.md#h-stability-and-compatibility)). | `w32/user32`, `w32/gdi32` |
| 12 | Sound | [Video at its own size](directx/video.md#speed-against-windows-98-se) | Done (#893): [the picture is in video memory](directx/video.md#a-picture-in-video-memory) and Cinepak is faster. A frame on an 8-bit screen takes 2.0 ms against 2.4 on SE (4.4 before), on a 486 at 16 bits 6.4 against 6.8 (9.8), and playing starts after 20 ms against 35 (105). | The same tables on both systems, `AVITEST`, pictures equal. | `w32/msvfw32`, `w32/quartz`, `w32/avifil32` |
| 13 | Kernel | [Long names on floppies](cleanroom/disk.md#11-diskettes) | Done (#892): the kernel drives the diskette controller itself, so files on diskettes have long names and all their times, for DOS and Windows programs. Changed, protected, full and damaged disks answer as on SE. Real drives are [left for the laptops](plan/hardware.md). | Files written on one system and read on the other, changing the disk, write protection, a damaged disk, DOS programs that use INT 13h. | `kernel/kfs*.c`, `kernel/lfn.c`, `kernel/subst.c` |
| 14 | DirectDraw | [Video copies](directx/ddraw-games.md#cost-of-the-calls-games-make) | On the QEMU 486 with Cirrus, 64×32 `BltFast` takes 24.1/24.3 µs at 8/16 bpp against the recorded 25.6/25.1 on SE. | `DDCOST` at 640×480, `486,tsc=on` and `-icount shift=5`. Synthetic Worms frame 6.63 ms at 8 bpp. Check pixels with `ACCTEST` and `DXTEST`. | `w32/ddraw`, `w32/gdi32/accel.c` |
| 15 | Windows | [Drawing through the Cirrus driver](testing/gd5429.md) | Done (#894): on the GD5429 at 16 bits [hatches take 27 % less time than on SE, `Rectangle` half](testing/gd5429.md#one-bit-patterns-and-repeated-fills), `PATINVERT` still 25 % more (was 45). DIBs of 4 to 32 bits take at most 5 % longer than on SE there, most less, [those of 4 bits](BENCH.md#whole-dibs-of-4-and-16-bits) half as long as before. Paint programs, charts, selections. | The probes of these tables, `DRAWSUM` unchanged. | `w32/gdi32` |
| 19 | Measure | Documentation against the code | Reviewed the [catalogue](CATALOG.md), [build targets](BUILD.md#focused-builds-and-tests), DLL bases, settings, [CI](STRUCTURE.md#ci) and [SE results](directx/winetest.md#user32msg-on-windows-98-se). | Check links, source paths, test records and build rules when their targets change. Hardware and game results still require the listed profiles. | `docs` |
| 22 | Kernel | [Removable disks](#removable-disks-first) | Done (#900): Win32 waits for writes to removable FAT volumes. A missing disk gives error 21. The original handles work when the disk returns. | QEMU Pentium MMX, 32 MiB, diskette and USB FAT12/32 via KFS and FAT16 via the built-in FSD. Compare both images and the original handles in all three modes. Physical drives remain open. | `kernel/kfs*.c`, `kernel/ifsmgr.c`, `scripts/volswap.*` |

#### Completed checks from 25 December

| Order | Task | What to verify |
|---|---|---|
| 1 | [DOS windows](plan/shell.md#h-desktop-tools) (H39) | Done ([#826](https://github.com/Ultrarr/win98rw/pull/826)). A DOS window [ended from outside](testing/dos.md#a-dos-window-ended-from-outside) takes its DOS machine, memory and open files along. |
| 2 | [G · storage](plan/vxd.md#g-storage-and-driver-packs) | Done (#824): the [boot with ESDI_506.PDR](BENCH.md#boots-that-stopped-after-the-cd-rom-drive) no longer stops on a loaded host. Done (#828): [VFAT.VXD's directory calls](BENCH.md#directories-and-dos-programs-behind-vfatvxd) and DOS programs that use it stop the others for 5 to 68 ms at most, before for up to 189. |
| 3 | [B18, B19 · installers](plan/games.md#b-games) | Done ([#832](https://github.com/Ultrarr/win98rw/pull/832)). Tomb Raider II's own setup finds [versions of 16-bit files](cleanroom/file-versions.md) and runs to its end, LEGO Rock Raiders' does too, and [the game loads faster than on SE](GAMES.md#lego-rock-raiders) on QEMU. |
| 4 | [Control Panel](plan/shell.md#h-desktop-tools) (H40) | Done ([#830](https://github.com/Ultrarr/win98rw/pull/830)). Every page [works from the keyboard](testing/shell.md#control-panel-from-the-keyboard) as a property sheet of SE does. |
| 5 | [I · speed on the 486](plan/hardware.md#i-performance) | Done ([#833](https://github.com/Ultrarr/win98rw/pull/833)). [Very short strings](BENCH.md#text-and-waking-a-thread-on-the-486) take as long as on SE, and [opening and reading files](BENCH.md#saved-reference-of-25-december-2026) less than on 23 December. `GetTickCount` stays slower than SE on purpose: it has steps of 1 ms, SE's of 5. Compare each change with the [I09 reference](BENCH.md#i09-on-the-pinned-qemu). |
| 6 | [K · hardware 3D](plan/directx.md#k-hardware-3d) | Done ([#835](https://github.com/Ultrarr/win98rw/pull/835)). In 86Box [ten cards and drivers](cleanroom/d3dhal.md#cards-compared) draw as on SE, except for a few [known differences](cleanroom/d3dhal.md#what-still-differs). |

#### Device and game controls

| Where | Start here | What decides the next step |
|---|---|---|
| 86Box | [C · Rage and AGP](plan/display.md#c-rage-and-agp) | Stage C is done: BASE on Rage Pro, LT Pro and XL, the GART and SE's 28 MiB nonlocal heap with SE's placement (C06c). D04 runs an ATI Radeon 7000 BIOS on QEMU; win98rw sets up the PCI GART and CP as SE and [both stop at the CP start there](testing/radeon.md#with-an-ati-video-bios) (QEMU has no CP). |
| 86Box and QEMU | [B · games](plan/games.md#b-games) | Keep the [Diablo restart](GAMES.md#diablo-restart-on-qemu) (B10, plays as on SE) and [Rally panic and file fixes](GAMES.md#colin-mcrae-rally-kernel-panic) as controls. System Shock 2 (B12) waits for a copy without SafeDisc. Preserve the verified Porsche and GTA paths on their tested profiles (B13–B14). StarCraft and Brood War (B15), [Unreal Gold](GAMES.md#unreal-gold) with software rendering (B16), Age of Empires (B17), Tomb Raider II (B18) and LEGO Rock Raiders (B19) play as on SE. Keep B02 through B09 as controls. |
| QEMU | [G · storage and driver packs](plan/vxd.md#g-storage-and-driver-packs) | [G09](plan/vxd.md#g09-directsound-vxd) passed on ES1688 in 86Box, and [waveOut plays as on SE](testing/sound.md#es1688-waveout-against-windows-98-se) (#680). The section has no open item left except a real driver that blocks in DeviceIoControl ([G10](plan/vxd.md#blocking-vxd-calls)). [G05](cleanroom/isofs.md#vcdfsd-comparison-g05) is done: the stock CDFS mounts the disc and reads as on SE, also after [disc changes and with audio discs](cleanroom/isofs.md#disc-change-and-audio-disc-comparison-g05) (#571). |

### Responsiveness on the 486

Keep the 486 with 20 MiB usable while I/O, drivers and other programs
are busy. Preserve Win32 and VxD calling conventions, fixed DLL bases
and Win16 serialization. Use the [486 comparison procedure](testing/win32.md#responsiveness-on-the-486)
at every step.

| Area | Ordinary build | Controls for the next change |
|---|---|---|
| [H02a–b · disk](plan/win32.md#h02b-write-checks) | Direct callers of `WriteFile` can yield after the last successful chunk if the cache was drained. [Explicit flush](BENCH.md#h02b-flush-in-the-background) uses background write-back on the kernel's ATA path, [parts](BENCH.md#h02b-flushes-in-parts) on USB disks and through IFSMgr. Done ([#808](https://github.com/Ultrarr/win98rw/pull/808)). | Compare [both builds](testing/win32.md#comparing-write-completion-on-the-486) with FILECTRL. Use `-DK32_WRITE_PASS=0` for the control. Check errors, counts, handle reuse and persisted bytes as well as pauses. |
| [H03a–b · loader](plan/win32.md#disk-and-loader-waits) | [Read ahead before taking the lock](BENCH.md#h03-reads-before-the-loader-lock). No new waits inside it. | Repeat failed imports, competing loads, owner exit and clean reload. A visible handle after [forced exit](BENCH.md#h03b-process-attach-after-forced-exit) does not prove that attach finished. |
| [G10 · VxD calls](plan/vxd.md#blocking-vxd-calls) | G10a–d passed in the lab. [Stack samples](BENCH.md#g10b-synchronous-stack-samples) give a lower bound. File system drivers block, and ordinary builds give their calls [a stack of their own](cleanroom/ifsmgr.md#11-a-drivers-calls-on-a-stack-of-their-own) ([#812](https://github.com/Ultrarr/win98rw/pull/812)). | Stacks for DeviceIoControl stay off until a real driver blocks there. |
| [H08a–f · system DLLs](plan/win32.md#system-dll-preemption) | Selected text and drawing calls can yield. Threads can also [give up the CPU on return](BENCH.md#sharing-the-processor). The scheduler gives [lower-priority threads](BENCH.md#below-a-busy-program) short turns, [about as much as SE](BENCH.md#the-rest-of-a-turn) (H08f). | Check [CPUSHARE](testing/win32.md#sharing-the-processor), wake latency and callback re-entry. Measure any new operation in isolation before extending preemption. |

Start with explicit waits because the caller can finish updating its
state before it yields. A VxD may wait several calls deep, so check its
entire call chain before suspending it. Timer preemption can expose
partly updated objects even between two instructions. Test that change
last, separately from the new ring-0 stacks. If a baseline shows no
stall, record the control and move on without changing that path.

### Work by area

| Area | Order and scope |
|---|---|
| [A · 2D and GDI](plan/games.md#a-directdraw-and-gdi) · [B · games](plan/games.md#b-games) | Keep the paired graphics checks as controls. Follow real calls through a scene, a mode or focus change, exit and restart. |
| [C · Rage and AGP](plan/display.md#c-rage-and-agp) · [D · Radeon](plan/display.md#d-radeon-and-mobility) · [E · other adapters](plan/display.md#e-other-display-drivers) | Keep the Stage C results as controls. D04 needs an RV100 command processor. Apply the D08 package and subsystem checks before testing Mobility cards. |
| [F · sound](plan/directx.md#f-sound) · [G · storage and driver packs](plan/vxd.md#g-storage-and-driver-packs) | Verify installation through first use. Exercise additional volumes without changing the boot disk path. |
| [H · compatibility](plan/win32.md#h-stability-and-compatibility) · [desktop](plan/shell.md#h-desktop-tools) | Check [FM](plan/shell.md#h-desktop-tools) alongside application, driver and installer failures. Use the [486 work order](#responsiveness-on-the-486) for disk, loader, VxD and system DLL waits. |
| [I · performance](plan/hardware.md#i-performance) · [J · hardware](plan/hardware.md#j-laptop-preparation) | Keep measuring in CI. Defer NFS II SE tuning. Egor [runs the laptops himself](plan/hardware.md#j-laptop-preparation). |
| [K · hardware 3D](plan/directx.md#k-hardware-3d) | Keep the [Rage Pro results and games](GAMES.md#direct3d-games-on-the-rage-pro-pci) as emulator controls. [Other cards' drivers](cleanroom/d3dhal.md#cards-compared) are compared in 86Box; laptops after validation. |

For a change, start with the [module guide](README.md) and the
[smallest relevant check](BUILD.md#focused-builds-and-tests). Update
the task and its [evidence](README.md#keeping-the-documentation-current)
in the same PR.

<a id="merging-dev-into-main"></a>

### Integration branches

Start work from `origin/main` and target `main`. The old `dev` integration
closed with [#545](https://github.com/Ultrarr/win98rw/pull/545).
Its tested tip `bc64548` and squash `15814e5` have the same tree.

For a combined integration PR, record both revisions, the candidate
tree, profile, result and log for each check. Use disposable copies of
the disks. Exclude private media, generated disks and tracing builds.

- **Coverage.** Run [CI](STRUCTURE.md#ci) on the PR and dispatch Full on
  the candidate. Review all CPU profiles, sound, video, system, USB and
  Wine results. Repeat the affected subsystem checks on that same tree.
  Keep three [plain 486 boots](testing/win32.md#compatibility) at 20 MiB
  (`make CPU=486 PROFILES=486 TEST_GROUPS=main REPEAT=3 test`), including
  sound and FAT logs. A failure, timeout, missing required result or
  unexplained change in expectations keeps the PR open.
- **Compatibility.** Preserve ABI, fixed DLL bases, file and registry
  contents, driver lifetimes and input across exit and restart. Block on
  a new panic, hang, corruption, leak or loss of functionality. Compare
  disputed behaviour with main and Windows 98 SE on matching profiles.
  Track unchanged limitations separately with evidence.
- **486 performance.** Use the [I09 procedure and thresholds](testing/win32.md#speed-and-memory)
  on serial, matched runs. Require complete results, no confirmed regression
  against fresh main and continued peer progress during writes. Explain
  differences from fixed I09 and SE. A stable extra 4 KiB alone is
  acceptable if the 8 MiB smoke test passes and repeated closes show no
  growing allocation. Keep 20 MiB as the timing profile.
- **Scope.** Preserve the [ordinary build's scheduling behaviour](#responsiveness-on-the-486).
  Check compatibility and cost before adding a switch point. Keep G10's
  stacks for DeviceIoControl in the lab until a real driver blocks there
  and passes the [termination checks](plan/vxd.md#termination-during-a-driver-wait).

Record the exact tested revisions in the PR. If either branch moves,
compare the resulting tree, renew CI and repeat the affected checks.
After squash, verify the main tree and its CI before closing integration.

## Stages

Open a stage number for completed work and remaining tasks.

| # | Stage | Status |
|---|---|---|
| <a id="stage-1-test-bench"></a>[1](plan/bench.md) | Test bench: container build, CI, tests in QEMU, 86Box profiles, the Windows 98 reference | In use. [Profile selection](plan/bench.md#main-profile-selection) and [report checks](plan/bench.md#report-checks) are done (#775). |
| <a id="stage-2-kernel-instead-of-vmm32"></a>[2](plan/kernel.md) | Kernel instead of VMM32: V86, XMS, EMS, DPMI, VCPI, DOS machines, its own disks, CD-ROM drives, USB and the swap file | done; an outer DPMI client's interrupt handlers run while a nested client does, [as in SE](testing/dos.md#a-dpmi-program-started-by-another) (#566) |
| <a id="stage-3-vxd-drivers"></a>[3](plan/vxd.md) | VxD drivers: LE loader, VMM services, the built-in VxDs (IOS, IFSMgr and VCACHE among them), registry and SYSTEM.INI | `SB16.VXD`, display mini-VDDs and Windows 98's disk drivers run, Win32 programs reach VxDs, file system drivers mount volumes; [stock VFAT](cleanroom/ifsmgr.md#stock-vfat-on-a-second-volume) and the [built-in FAT FSD](cleanroom/fatfsd.md) work on a second [FAT12, FAT16 or FAT32 volume](cleanroom/fatfsd.md#fat12-and-fat32). The [Windows 98 SE CD-ROM drivers](cleanroom/ios.md#g01-cd-rom-reads-on-qemu) serve ISO reads on QEMU and its [CDFS](cleanroom/isofs.md#windows-98s-cdfsvxd) mounts discs. The [real-mode part](cleanroom/vxd-services.md#22-static-loading-and-real-mode-initialisation) of static VxDs runs |
| <a id="stage-4-win32"></a>[4](plan/win32.md) | Win32: the system DLLs, processes, threads, exceptions; the Win16 that drivers and installers need | Winamp, IrfanView, 3DMark99 Max, 3DMark2000, PCMark2002 and [tested games](GAMES.md) run on the listed profiles, most of them installed by their own InstallShield setup; the Visual C++ runtimes install, 16-bit installers and property pages of drivers run; left: see [stage 4](plan/win32.md) |
| <a id="stage-5-shell-and-programs"></a>[5](plan/shell.md) | Shell and programs: SHELL, FM, CONTROL (with the Device Manager), REGEDIT, the DOS window | DOS games run in the DOS window or full screen ([GAMES.md](GAMES.md)). [FM and `SHFileOperation`](plan/shell.md#h-desktop-tools) keep both versions of a file when a move or replacement fails (#774, #779, #782), also when the disk fails later |
| <a id="stage-6-directx-and-drivers"></a>[6](plan/directx.md) | DirectX 1–9 and display and sound drivers | Software rendering and sound work. The [Rage Pro HAL](directx/d3d.md#display-driver-hal) also draws through the installed driver on a tested 86Box profile. Cirrus, S3 and ATI results are profile-specific. See the [display matrix](plan/display.md), [games](plan/games.md) and [sound checks](plan/directx.md#f-sound) |
| <a id="stage-7-real-hardware-and-speed"></a>[7](plan/hardware.md) | Real hardware and speed | [Creating, painting and closing a window](plan/hardware.md#i-performance) takes less time than on Windows 98 SE on all three QEMU profiles. CF/SD images, logging, APM and a serial link are available. Laptop validation remains open |

## Reliability

What must not happen whatever a program does: a kernel PANIC, a lost
registry, one program stopping the others. Done (#69–#74):

- Running out of memory fails one request (a DPMI or XMS error, a VM that
  does not start, a VxD allocation that returns 0) and takes nothing that
  was promised to committed pages.
- Memory is charged when it is committed: stack and heap reserves and
  `MEM_RESERVE` regions are address space only.
- Bad pointers and stacks of a DPMI client fault the client, not the
  kernel. A Win32 program gets an access violation it can handle, and
  its [first stack overflow](testing/win32.md#a-programs-own-stack-overflow)
  too; a thread whose stack cannot take the exception ends only its
  process, [also when it has windows](testing/win32.md#the-end-of-a-program)
  (H10).
- A failed DLL load leaves nothing behind; the last `FreeLibrary`
  unloads.
- The registry reaches the disk two seconds after the last change (ten
  after the first while a program keeps writing), when a program that
  uses it ends and on `RegFlushKey`. A change during a save stays pending
  for the next flush. Concurrent saves share a guard, so a competing
  explicit flush can return `ERROR_BUSY`. If the writer exits during I/O, a
  later save can take over. Names over 255 characters and values
  over 65535 bytes are refused: the hive format has 16-bit lengths.
- For DOS opens KERNEL32 requests 100 handles and the images set
  `FILES=40`. Win32 opens on the kernel's own disks use a separate
  [256-entry table](../kernel/kfsw32.c) and share [128 file nodes](../kernel/kfsint.h).
  Other users of these tables reduce the available slots. See the
  [NODECAP measurements](BENCH.md#h02b-capacity-check-before-create).
- Each Win32 process has its own current directory.
- A memory hole below 16 MiB (a BIOS setting for ISA cards) is left
  alone.
- Sizes are checked without wrap-around, a process's loads and unloads
  are one at a time (a loader lock), client stacks and real-mode call
  structures are checked before the host touches them.

- Tables grow on demand instead of being fixed: KERNEL32's, USER32's
  and GDI32's (#168, stage 4) and the DPMI host's (#172,
  `kernel/dpmi.c`, `host_grow`, kernel heap, per host): memory blocks
  (up to 16384, for all processes together, so also the `VirtualAlloc`
  regions), address spaces (254) and threads (1024). W32TEST and
  GUITEST hold 2000 events, 40 processes, 100 threads, 1000
  reservations, 3000 GDI objects and 1600 windows at once.
- Programs can commit more memory than the machine has: the swap file
  backs the promise ([SWAP.md](SWAP.md)).
- A disk access does not stop every thread (#257, #289, #587): a file call, a
  page of the swap file or of a program's file, a DOS VM's redirector
  call or a CD read that misses the cache gives its caller up while the
  drive reads in the background, and is made again then
  ([cleanroom/disk.md](cleanroom/disk.md#10-waiting-for-the-disk-without-stopping-the-others)).
  So do a write that waits for room in the cache and `FlushFileBuffers`.

Left:

- [x] The LDT stayed at 1024 selectors per DPMI host (one per thread's
  TEB; nested DOS clients share them). Done ([#801](https://github.com/Ultrarr/win98rw/pull/801)): it starts with 512 and
  [grows to all 8192](DOSRUN.md#dpmi-in-dos-windows) a selector can name, [as on SE](testing/dos.md#descriptors-a-program-can-have).
- [x] Internal reads, module loads and writes stalled the desktop. Done ([#667](https://github.com/Ultrarr/win98rw/pull/667)):
  [INI files, pictures, icons, sounds, COM servers and the FAT](BENCH.md#reads-and-writes-inside-the-system)
  now pause others for 1 to 22 ms instead of 31 to 90, SE 7 to 77. Module loads (1 to 3 ms) and an
  [explicit flush](BENCH.md#h02b-flush-in-the-background) were done before; flushes [on USB disks, through IFSMgr and from DOS](BENCH.md#h02b-flushes-in-parts) later ([#808](https://github.com/Ultrarr/win98rw/pull/808)). What is left is
  listed there.
- [x] The three pauses that were left after it. Done ([#676](https://github.com/Ultrarr/win98rw/pull/676)):
  [the first sound](BENCH.md#the-pauses-left-after-internal-reads) since the start 103 to 8 ms, FM.EXE's first window 69 to 20 (SE 24),
  and big writes with 8 MiB of memory 268 to 3. That last one was the memory for the program's buffer: it waited for the
  disk cache and the swap file.
- [x] A swap file that grows. Done ([#794](https://github.com/Ultrarr/win98rw/pull/794)): [the others run meanwhile](BENCH.md#a-swap-file-that-grows), so 8 MiB more stop them for
  1 to 6 ms instead of 41 to 58, SE 17 to 33, and a view of a new mapping for 2 to 17 (the first up to 122) instead of 3000. Two threads that brought in
  swapped pages could also take each other's reads and hardly get on: fixed.
- [x] FM.EXE's first window was slow again, 84 ms: USER32 had grown. Done ([#797](https://github.com/Ultrarr/win98rw/pull/797)): [the code for a window's title](BENCH.md#code-that-a-windows-title-needs)
  is kept together and read ahead, 14 ms (SE 24), and when the program ends 5 instead of 98.
- [x] The first text in a monochrome bitmap. Done ([#800](https://github.com/Ultrarr/win98rw/pull/800)): it [stops others](BENCH.md#the-first-text-in-a-monochrome-bitmap) for 5 ms instead of 88.
- [x] First starts from a slow disk or CD. Done ([#683](https://github.com/Ultrarr/win98rw/pull/683)): [a program found along PATH, a font's first text
  and loads from a CD](BENCH.md#first-starts-path-fonts-and-cds) stop others for 3 to 17 ms instead of 36 to 1010, SE 10 to 24.
- [ ] The general VxD wait services interrupts and events while holding
  the caller in ring 0. [Blocking file system calls](plan/vxd.md#blocking-vxd-calls)
  can already park their own stack, and an application-time callback
  can sleep through MSGSRV. Other long synchronous calls in shared DLL
  code can still hold up all Win32 threads. See the [ordered work](#responsiveness-on-the-486).

## Known problems

- [System Shock 2](GAMES.md#other-startup-failures) installs and its panel
  exits, but its SafeDisc 1 loader faults at 0042424Ch reading the
  interrupt table. SE rejects the same disc image (B12).
- The [second BASE desktop on the Rage Pro](plan/games.md#a-directdraw-and-gdi),
  PCI or AGP, hangs after text mode on both systems in 86Box, also on the
  way back from MS-DOS mode. Use fresh boots for independent runs, or
  start the programs from one desktop.
- With the [ATI video BIOS on QEMU](testing/radeon.md#with-an-ati-video-bios),
  both systems wait for the RV100 command processor during EnableDevice.
  QEMU does not emulate it.
- Below 5 MiB of RAM programs start with heavy paging, and below 6 MiB no
  DOS window opens ([minimum memory](LOW-MEMORY.md)).
- In VM 1 `SB16.VXD` takes the program for Windows (the system VM) and
  keeps the IRQ to itself: DOS games with the sound VxD must be run in a
  DOS window.
- The shared heap's block list looped during Wine's Direct3D 9 state
  block test while #239 was in work. #252 fixed several COM lifetime
  bugs. Five consecutive runs of that test in isolation with the
  [heap checker](testing/win32.md#heap-damage) showed no heap damage
  (14,463 checks and 89 known failures per run). The original sequence
  of tests remains relevant. W32TEST now checks heap ownership and
  block reuse independently.
- QEMU's own limits, met in several DOS games (not ours, the same in
  plain FreeDOS there): its Sound Blaster 16's digital output is not
  found by some sound drivers, and a CD image has one data track, so
  games that check their audio tracks or play music from them need
  86Box with a cue sheet or a real drive ([GAMES.md](GAMES.md)).
- The pages of the Control Panel did not follow Tab and the arrow keys.
  Done ([#830](https://github.com/Ultrarr/win98rw/pull/830)).
- DOS windows, left as they are for now:
  - planar VGA graphics drawn from protected mode and mode 0Fh were not
    shown in a window. Done (#891), queue item 9. VESA modes still need
    the full screen, as on SE;
  - a DOS program started by a console Win32 program ran in VM 1 and
    the desktop waited until it ended. Done (#880), queue item 2.

## Decisions

- **Clean-room.** Code is written from specifications, public
  documentation and observed behaviour, never from disassembled or
  decompiled code; the same rule applies to vendor drivers
  ([CLEANROOM.md](CLEANROOM.md)).
- **Toolchain and QEMU:** always the latest releases.
- **CPU builds:** one each for the 486, the Pentium MMX and the Pentium
  II/Crusoe. P6 instruction emulation is only turned off by a switch,
  never automatically.
- **Disks:** the kernel serves IDE disks and FAT itself; an
  IOS-compatible layer on top of it loads Windows 98's own disk drivers,
  while a CF card or disk in the IDE slot stays on the kernel's driver.
- **Running on hardware:** the system disk image on a CF or SD card in an
  IDE adapter, booting straight into the desktop with no install step. A
  1.44 MB floppy is not the main medium. For a disk that stays in the
  computer there is a simple [installer](SETUP.md) on a CD or a USB stick.
  It uses a partition that is already formatted; partitioning, formatting
  and updates that keep the settings are not started.
- **Hardware-specific drivers.** Use Windows 98, OEM or vendor packages
  for individual chips, cards and controllers. Do not write new drivers
  for particular devices. Fix installation, resource reporting and
  driver interfaces in win98rw. Keep existing modules for fallback and
  comparison. Keep vendor files on private test disks.
- **System drivers.** We can implement common services and drivers for
  whole classes of devices or file systems. For example, a FAT driver
  can mount a volume through IFSMgr and issue block requests through
  IOS without knowing which controller serves it. The kernel keeps its
  existing FAT path for volumes it already serves.
- **Wine** is a source of API semantics and compatibility tests, not a
  back end; its code is used only where
  [../THIRD_PARTY.md](../THIRD_PARTY.md) lists it.
- **Third-party benchmarks** (3DMark, PCMark) are measured on the Pentium
  MMX profile only.
- **The Windows 9x path first:** programs run the way they do on
  Windows 98 (WinDirect, `QT_Thunk`, Win16 USER and GDI for GTA), not
  through NT-style substitutes; the NT kernel layer (WDM) is there only
  for drivers.
- **Vendor calls.** Keep the [named function numbers](../common/vendor/)
  at the call sites and the registers visible. Preserve the Windows 98
  calling convention where it applies. Keep the existing HAL and HEL
  split and [DirectDraw certification policy](cleanroom/ati-base.md#directdraw-certification).
- **One input state for the whole system.** The active window, the focus,
  the capture and the key state are not kept for each thread as on
  Windows 98 SE. That is put off until a program is found that suffers
  from it ([H20](plan/win32.md#h-stability-and-compatibility)).
- **Win16:** 16-bit Windows 1–3 applications are not a goal. What
  Windows 98 drivers and their installers need in 16-bit code (MMSYSTEM
  MIDI, COMMCTRL, SETUPX, vendor setup programs) is built in.
- **Settings.** Use the [Control Panel](SETTINGS.md) for normal settings.
  Keep [diagnostic overrides](SETTINGS.md#diagnostic-switches-outside-the-control-panel)
  separate.
  Unloading the desktop for a DOS game is off by default; TrueType for
  the system's text is on.
- **Documentation** is in English, except the comparison with Windows 98 in Russian ([README.md](README.md)).
- **Printers, modems and networking** (VCOMM, NDIS) are not planned. Programs
  that ask are told so [as Windows 98 does](cleanroom/no-printer.md).
- **Memory protection.** General page protection is not planned for
  offline game machines. `VirtualProtect` and `VirtualQuery` answer as
  Windows 98's ([rules](testing/win32.md#less-common-exports)), but the
  pages stay open, except that
  it [guards a stack again](testing/win32.md#a-programs-own-stack-overflow).
  `PAGE_GUARD` is refused, as there. The [first page](STRUCTURE.md#address-space) is
  guarded for Win32 program code (#411), in addition to W32RUN's data
  selector limit at 3FFh (#264).
- **VCPI** only for a DOS program that has the machine (no desktop, no
  other VM), as Windows 98's MS-DOS mode; never in DOS windows, where
  Windows 98 has none either ([VCPI.md](VCPI.md)). A program that asks
  for it in a window is told there is none, and only one that then gives
  up is offered MS-DOS mode (the desktop ends and comes back).
- **Missing Win32 and Win16 functions** are implemented for real, not as
  stubs. A call fails with "not implemented" only where Windows 98's own
  does, or as a logged safety net for what is not done yet.
- **A DOS program's DPMI memory:** half the RAM by default, no more than
  what is free less 4 MiB, 64 MiB at most ([SETTINGS.md](SETTINGS.md)).
- **Test images** are hard disk images with no size limit: what matters
  is what they can check ([STRUCTURE.md](STRUCTURE.md#test-disks)).
- **Game speed** is measured by hand on the Pentium MMX profile, not in
  CI ([BENCH.md](BENCH.md#games)).
