# Manual testing

How to run win98rw by hand in QEMU, in 86Box and on the laptops, what to
look for and what to send back. What the automatic tests check and how
CI runs them: [STRUCTURE.md](STRUCTURE.md#tests).

Start with [the system disk](testing/boot.md#the-system-disk). For a failed check, see [What to send](#what-to-send).

| Area | Checks |
|---|---|
| Wine and Windows 98 SE | [Run the tests on SE](directx/winetest.md#on-windows-98) · [Interpret a parent summary](directx/winetest.md#user32msg-on-windows-98-se) · [Compare individual functions](testing/win32.md#wine-comparisons-by-function) |
| Disks and boot | <a id="images"></a>[Images](testing/boot.md#images) · <a id="the-system-disk"></a>[The system disk](testing/boot.md#the-system-disk) · <a id="the-kernel-log"></a>[The kernel log](testing/boot.md#the-kernel-log) · <a id="the-step-by-step-disk-in-86box"></a>[The step-by-step disk in 86Box](testing/boot.md#the-step-by-step-disk-in-86box) · [A boot that stops in QEMU](testing/boot.md#a-boot-that-stops-in-qemu) |
| DOS and memory | <a id="several-dos-machines"></a>[Several DOS machines](testing/dos.md#several-dos-machines) · <a id="ems-and-upper-memory"></a>[EMS and upper memory](testing/dos.md#ems-and-upper-memory) · <a id="dos-games-from-the-desktop"></a>[DOS games from the desktop](testing/dos.md#dos-games-from-the-desktop) |
| Audio | <a id="sound"></a>[Sound](testing/sound.md#sound) · <a id="sound-blaster-16-from-dos"></a>[Sound Blaster 16 from DOS](testing/sound.md#sound-blaster-16-from-dos) · <a id="sound-in-win32-programs-winmm"></a>[Sound in Win32 programs (WINMM)](testing/sound.md#sound-in-win32-programs-winmm) · <a id="pc-speaker"></a>[PC speaker](testing/sound.md#pc-speaker) · <a id="native-windows-98-sound-drivers"></a>[Native Windows 98 sound drivers](testing/sound.md#native-windows-98-sound-drivers) · <a id="directsound"></a>[DirectSound](testing/sound.md#directsound) · <a id="recording"></a>[Recording](testing/sound.md#recording) · <a id="directmusic"></a>[DirectMusic](testing/sound.md#directmusic) |
| Input | <a id="directinput-and-joysticks"></a>[DirectInput and joysticks](testing/input.md#directinput-and-joysticks) · <a id="the-joystick-in-86box-and-on-a-laptop"></a>[The joystick in 86Box and on a laptop](testing/input.md#the-joystick-in-86box-and-on-a-laptop) |
| DirectDraw, Direct3D and video | <a id="directdraw-and-direct3d"></a>[DirectDraw and Direct3D](testing/graphics.md#directdraw-and-direct3d) · <a id="video"></a>[Video](testing/graphics.md#video) |
| Games and applications | <a id="winamp-and-irfanview"></a>[Winamp and IrfanView](testing/games.md#winamp-and-irfanview) · <a id="gta-windows-version"></a>[GTA (Windows version)](testing/games.md#gta-windows-version) · <a id="games"></a>[Games](testing/games.md#games) |
| Windows | <a id="win32"></a>[Win32](testing/win32.md#win32) · [Responsiveness on the 486](testing/win32.md#responsiveness-on-the-486) · <a id="shared-dll-data"></a>[Shared DLL data](testing/win32.md#shared-dll-data) · <a id="api-gaps"></a>[API gaps](testing/win32.md#api-gaps) · <a id="shared-virtualalloc-on-windows-98"></a>[Shared VirtualAlloc on Windows 98](testing/win32.md#shared-virtualalloc-on-windows-98) · <a id="heap-damage"></a>[Heap damage](testing/win32.md#heap-damage) |
| Shell and registry | <a id="shell-and-programs"></a>[Shell and programs](testing/shell.md#shell-and-programs) · <a id="registry-and-regedit"></a>[Registry and RegEdit](testing/shell.md#registry-and-regedit) |
| PCMCIA | [Memory cards in a PCMCIA socket](testing/pccard.md) |
| USB and driver installation | <a id="usb"></a>[USB](testing/drivers.md#usb) · <a id="installing-drivers"></a>[Installing drivers](testing/drivers.md#installing-drivers) · <a id="chip-drivers-on-the-laptops"></a>[Chip drivers on the laptops](testing/drivers.md#chip-drivers-on-the-laptops) |
| Win16 and GDI | <a id="native-windows-98-display-drivers-on-the-laptops"></a>[Native Windows 98 display drivers on the laptops](testing/display.md#native-windows-98-display-drivers-on-the-laptops) · <a id="w16host-log-ownership"></a>[W16HOST log ownership](testing/display.md#w16host-log-ownership) · <a id="ne-segment-sizes"></a>[NE segment sizes](testing/display.md#ne-segment-sizes) · <a id="win16-generic-thunk-results"></a>[Win16 generic thunk results](testing/display.md#win16-generic-thunk-results) · <a id="win16-static-imports"></a>[Win16 static imports](testing/display.md#win16-static-imports) · <a id="display-modes-of-the-installed-driver"></a>[Display modes of the installed driver](testing/display.md#display-modes-of-the-installed-driver) · <a id="desktop-mode-and-readback-on-both-systems"></a>[Desktop mode and readback on both systems](testing/display.md#desktop-mode-and-readback-on-both-systems) · <a id="comparing-pens-with-windows-98"></a>[Comparing pens with Windows 98](testing/display.md#comparing-pens-with-windows-98) · <a id="comparing-flip-with-windows-98"></a>[Comparing Flip with Windows 98](testing/display.md#comparing-flip-with-windows-98) · <a id="comparing-primary-gamma-with-windows-98"></a>[Comparing primary gamma with Windows 98](testing/display.md#comparing-primary-gamma-with-windows-98) · <a id="the-desktop-on-the-windows-98-driver"></a>[The desktop on the Windows 98 driver](testing/display.md#the-desktop-on-the-windows-98-driver) |
| Rage Pro | <a id="ati-rage-pro-on-86box"></a>[ATI Rage Pro on 86Box](testing/rage-pro.md#ati-rage-pro-on-86box) · <a id="display-ldt-test"></a>[Display LDT test](testing/rage-pro.md#display-ldt-test) · <a id="ati-base-primary-display"></a>[ATI BASE primary display](testing/rage-pro.md#ati-base-primary-display) · <a id="reopening-the-rage-pro-desktop"></a>[Reopening the Rage Pro desktop](testing/rage-pro.md#reopening-the-rage-pro-desktop) · <a id="ati-base-with-the-default-settings"></a>[ATI BASE with the default settings](testing/rage-pro.md#ati-base-with-the-default-settings) · <a id="ati-base-with-ebmmode-off"></a>[ATI BASE with eBMMode off](testing/rage-pro.md#ati-base-with-ebmmode-off) · <a id="ati-base-2d-control"></a>[ATI BASE 2D control](testing/rage-pro.md#ati-base-2d-control) · <a id="offscreen-directdraw-control"></a>[Offscreen DirectDraw control](testing/rage-pro.md#offscreen-directdraw-control) · <a id="windows-98-se-control-on-rage-pro-pci"></a>[Windows 98 SE control on Rage Pro PCI](testing/rage-pro.md#windows-98-se-control-on-rage-pro-pci) · <a id="windows-98-se-control-on-rage-pro-agp"></a>[Windows 98 SE control on Rage Pro AGP](testing/rage-pro.md#windows-98-se-control-on-rage-pro-agp) |
| Radeon | <a id="radeon-7000-on-qemu"></a>[Radeon 7000 on QEMU](testing/radeon.md#radeon-7000-on-qemu) |
| S3 | <a id="s3-trio64v2dx-on-86box"></a>[S3 Trio64V2/DX on 86Box](testing/s3.md#s3-trio64v2dx-on-86box) |
| Cirrus GD5429 | <a id="cirrus-gd5429-on-86box"></a>[Cirrus GD5429 on 86Box](testing/gd5429.md#cirrus-gd5429-on-86box-libretto-20ct-stand-in) |
| C&T | <a id="ct-69000-on-86box"></a>[C&T 69000 on 86Box](testing/chips.md#ct-69000-on-86box-libretto-70ct-stand-ins) |
| Display adapters by PCI ID | <a id="display-adapters-by-pci-id"></a>[Display adapters by PCI ID](testing/display-ids.md#display-adapters-by-pci-id) · <a id="a-card-without-a-driver"></a>[A card without a driver](testing/display-ids.md#a-card-without-a-driver) |
| AGP memory | <a id="agp-gart-on-86box"></a>[AGP GART on 86Box](testing/gart.md#agp-gart-on-86box) |

## Reusing win98helpers

If you have the private `win98helpers` checkout, read its `AGENTS.md` and
search its recipes by task ID, program and hardware profile. For 86Box,
use `../win98helpers/lab.ps1 list` and follow the helper's `docs/lab.md`
to create a fresh child of the matching profile. Keep the parent read-only.
Run one emulator at a time and never launch archived templates directly.
Without a matching lab, use the manual checks above.

Keep [focused tests](BUILD.md#focused-builds-and-tests), builds and
integration in win98rw. When the helper checkout includes `games.ps1`,
use `../win98helpers/games.ps1 list` to find a prepared game and add
`-Play` to list gameplay checks. The list shows disk availability and
the last saved result. Check the scenario in the helper's `docs/games.md`
before relying on it. Start with one game. For example,
[B10](GAMES.md#diablo-restart-on-qemu) needs a second launch in the same
session. A startup check alone misses the failure.

From the win98rw root in PowerShell 7.2+ on Windows, with the
[Docker toolchain](../README.md#building-and-testing) and a prepared library:

```powershell
docker run --rm -v "${PWD}:/src" -w /src win98rw-tools make CPU=pmmx system-only
if ($LASTEXITCODE) { throw 'System build failed' }
$revision = "$(git rev-parse HEAD) CPU=pmmx"
if ($LASTEXITCODE) { throw 'Cannot identify the build' }
if (git status --porcelain) { $revision += ' (local changes)' }
$link = (Resolve-Path ./scripts/w98link.py).Path
../win98helpers/games.ps1 run diablo -Play -LinkScript $link -System ./build/pmmx/system.img -Revision $revision -Boot
```

Passing `-LinkScript` selects the controller's serial link from the current
worktree. Without a build argument the game uses its sealed installation. For a
W16HOST-only change, build just `make CPU=pmmx build/pmmx/W16HOST.DLL`
and pass `-W16Host ./build/pmmx/W16HOST.DLL` with `-Revision` on a compatible
base. `-System` copies binaries directly under `WINDOWS` and `WINDOWS\SYSTEM`
from a stopped image. Use a fresh installation for boot files, registry
setup, nested drivers or removed files. Omitting `-Boot` only stages disks.

Read `result.txt` first. Check the profile, revision and artifact SHA-256
in `run.json` and record the build command and any local changes.
To recheck saved evidence without booting, use the helper's
`games.ps1 report diablo -Output <run>`. Compare two runs of the same
scenario and profile with
`games.ps1 compare diablo -Reference <before> -Output <after>`.

For a Windows 98 SE comparison, run the same scenario separately and
record the first difference. Keep media, raw logs and captures private.
Builds and CI must work without the lab.

## What to send

A photo or the text of the output, the laptop model and, if something
went wrong, what exactly was on the screen. The exit codes of the test
programs:

- W98RW: 0 success, 1 processor older than a 386, 2 a V86 memory manager
  is running (EMM386/JemmEx), 3 A20 did not turn on, 5 HIMEM is loaded,
  6 W98RW.SYS not found or unreadable, 7 DOS did not come back in V86
  mode after the kernel started, 8 a VxD file from the command line was
  not found (or there are more than 8), 9 the CPU is too old for this
  build.
- V86TEST: 1 DOS is not in V86, 2 the timer does not tick, 3 file error,
  4 the child running LGDT could not start or did not exit with FFh.
- HDTEST (`test.img` only; by hand: copy `HDTEST.COM` and a `HDTEST.TXT`
  holding the line `win98rw hard disk test` to the root of C: and run
  `C:\HDTEST`): 1 the BIOS does not see the hard disk, 2 the MBR cannot
  be read through INT 13h AH=02h, 3 through AH=42h (LBA), 4 the floppy
  in A: cannot be read (the automatic run has `floppy.img` there), 5 `C:\HDTEST.TXT` cannot be read, 6 `C:\HDTEST.OUT`
  cannot be written or read back; for a BIOS or DOS error its code is
  added on the screen.
- FSTEST (`W32RUN FSTEST`): the kernel's own disk from Win32 and DOS, all
  in `C:\FSTMP`, which it removes; `FSLOCK.COM` must be in its directory.
  The exit code is the number of the failed check, the line on the screen
  says what and the Win32 error: 1 GetDriveTypeA or GetDiskFreeSpaceA,
  2 making directories, 3-9 a 300,000-byte file (writing in odd pieces,
  reading back with seeks, a write past the end, SetEndOfFile, a
  duplicated handle, file times), 10 attributes and errors, 11-15 90
  files in a directory, listing with wildcards, relative names, rename
  and move, deleting, 16 free space, 17 DOS's COPY of the file, 18
  FSLOCK's volume lock refused while a file is open, 19-20 the lock: DOS
  writes `DOS.TXT` and deletes a file, the kernel reads them back after
  the unlock, 21 cleaning up (all the free space back), 22 another
  thread running during a long read or write, 23 `OVERLAPPED` offsets,
  the resulting file position, event, byte count and end of file.
  Afterwards check the card with SCANDISK or fsck.fat on another machine.
- [VCPITEST](VCPI.md#tests): 1 VCPI 1.0 missing, 2 PIC vectors,
  3 highest page, free pages or CR0, 4 page allocation or release,
  5 physical address, 6 protected-mode interface, 7 switch and return,
  8 CR3, a page or registers in protected mode, 9 VCPI with a second VM,
  10 VCPI in a DOS window (`/W`).
- XMSTEST, EMSTEST, PICTEST and DPMITEST: the number of the failed check; the text
  is printed on the screen. In a DOS window DPMITEST also prints the
  conventional memory DOS gave it (`DPMITEST: conventional memory in the
  DOS window: N KiB`, about 494 on QEMU); below 470 KiB is check 17.
  Check 18 (in a DOS window) starts a copy of DPMITEST from protected
  mode (`DPMITEST /N`): a nested client, which waits four timer ticks,
  sets a timer handler and exits with 42 (43: no ticks). `DPMITEST: a
  nested client ran` on the screen. Check 28 is the outer copy's timer
  handler, which must have run meanwhile. It must be set again afterwards
  (else check 18).
  Check 19 (in a DOS window): a 64 KiB block freed between two others and
  allocated again comes back at its address (first fit, as Windows 98's
  host; Fallout's sound driver keeps using a freed music buffer).
  Checks 20–22 cover a chained timer interrupt, exception handlers and
  coprocessor status. Check 23 in a DOS window allocates 1 MiB blocks up
  to the client's limit and checks that the machine still has free memory.
  Check 24 allocates a specific LDT slot, loads ES and frees the slot
  through INT 31h AX=0001h. ES must be zero on return and both LSL
  and LAR must reject the old selector. Check 25 passes two stack words
  to a real-mode procedure through 0301h. Check 26 sets, triggers, resets
  and clears a write watchpoint. 86Box leaves the debug registers without
  effect on a 486 and later unless [a setting](../86box/README.md#debug-registers)
  turns them on, and clears the DE bit of CPUID meanwhile. On a CPU without
  that bit DPMITEST says `no watchpoint hit (CPU without DE; ...)` and goes
  on; with the bit it is `FAIL 26`. The automatic runs in QEMU accept only
  the line `a watchpoint (0B00h) triggered on a write`. A real 486 without
  the bit must print that line too. Check 27 in a DOS window exercises
  INT 2Fh AX=1681h, 1682h and 168Eh (critical sections and the window title).
  Check 29, where TESTVXD.VXD is loaded: its `Call_When_VM_Returns` hears of the end
  of an interrupt that 0300h simulates (`a VxD hears when an interrupt of 0300h returns`).
  Check 30 requests 8192 LDT descriptors (must fail), then allocates
  and frees 6000 twice to check growth and reuse.
  Check 31 in a DOS window: the B bit of a 32-bit client's `DS`, and an
  exception handler that runs on a stack of the host's. It passes in a DOS box of Windows 98 SE too.
  `DPMITEST /B` is a program that breaks on
  purpose (its stack pointer is garbage when the timer interrupt
  arrives): the kernel log shows `dpmi: bad client memory at ...` and the
  fault report, the program ends and the DOS prompt comes back.
  `DPMITEST /K` does the same with a stack that points into the kernel, and
  `DPMITEST /R` returns through the host to a `CS` that is no selector
  (`dpmi: client general protection at ffff:00001234`). A
  `win98rw PANIC` or a hang there is the failure.
- VMTEST: 1 no VM API, 2 a VM cannot be created, 3 file error in VM 1,
  4 error in the second VM, 5 the second VM did not exit, 6 the timer is
  shared, 7 the current directory is shared, 8 the screen did not switch (`test.img` has
  `LASTDRIVE=Z`, as the system disk: the 26 current directories must still
  fit each VM's instance data, or the log says `vm: no room for N bytes of
  instance data`).
- IOSTEST (`test.img`, in the kernel log as `IOSTEST: FAIL at check N`):
  1 the hard disk's DCB was missing, EDI disagreed with the packet,
  the insert failed or it moved the port entry, 2 `ISP_GET_FIRST_NEXT_DCB`,
  3 `ISP_CREATE_IOP`, 4 a synchronous read of sector 0 (status, the done flag, 55AAh, its
  calldown or callback not passed), 5 an asynchronous read (no
  `IOR_callback` or a wrong handle), 6 writing sector 0 back and reading it
  again, 7 `ILB_internal_request` and its callback, 8 `ILB_enqueue_iop`
  and `ILB_dequeue_iop` in FIFO and sorted order on a private DCB,
  9 `IOS_Register` for a client without a layer or AER, the lookup of
  D: through both linkage blocks and preservation of registers.
- VXDTEST (`interactive.img`): 1 TESTVXD not loaded (no entry point),
  2 an unknown device ID got an entry point,
  3 wrong initialisation messages, 4 Create_VM/Destroy_VM did not arrive,
  5 and 6 hooking INT 66h, 7 port 1E0h, 8 reading VM memory through
  High_Linear, 9 the VM area in the control block, 10 nested execution
  or a DOS call from a VxD, 11 V86 callback, 12 IRQ 8 (RTC clock) did not
  reach the VM through VPICD, 13 a VxD's V86 breakpoint, 14 the Sound
  Blaster node from `BLASTER` in CONFIGMG (TESTVXD did not get the node
  through PNP_NEW_DEVNODE and MMDEVLDR, CONFIG_START did not arrive, the
  resources, node name or IRQ descriptor are wrong; without `BLASTER`
  the check is skipped), 15 VMM services: VXDLDR, semaphores (including
  a wait that IRQ 8 ends), V86MMGR, _GetPhysPageInfo, the temporary V86
  data area or local trapping of port 1E0h.
- SBTEST: 1 no DSP at the address from `BLASTER`, 2 the DSP is not
  version 4, 3 no IRQ after an 8-bit block, 4 no IRQ after a 16-bit
  block, 5 `BLASTER` lacks A, I, D or H, 6 a VM cannot be created, 7 the
  VM did not exit; the others print text on the screen.
- W32RUN: 250 no 32-bit DPMI (W98RW is not running), 251 KERNEL32.DLL not
  found or damaged, 252 out of memory, 253 no program given, 255 the
  program did not load (the reason is on the screen).
- W32TEST, CONTEST, CRTTEST, GUITEST and W16TEST: the number of the
  failed check. Read the full number from the failure line. On return
  to DOS [W32RUN](../w32/w32run.asm) passes only the low byte in AL.
  For example, `GUITEST: FAIL 301` gives 45. A multiple of 256 gives
  zero even on failure.
