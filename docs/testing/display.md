# Native Windows 98 display drivers on the laptops

[Manual testing](../TESTING.md) · [What to send](../TESTING.md#what-to-send)

This checks whether a display driver of Windows 98 itself runs under
win98rw: `W16TEST` loads the 16-bit driver (`.DRV`) through our
`W16HOST.DLL`, calls its `Enable` and draws a red rectangle and a copy of
it through the driver. Windows 98 files are not part of the project: take
them from your own copy.

| Laptop | Chip | Windows 98 files | INF and device id |
|---|---|---|---|
| Libretto 20CT | Cirrus CL-GD7548 | `CIRRUSMM.DRV`, `CIRRUS.VXD` | `DXCIRRUS.INF`, `PCI\VEN_1013&DEV_0038` |
| Libretto 70CT | C&T 65550 | `CHIPS.DRV`, `CHIPS.VXD` | `DXCHIPS.INF`, `PCI\VEN_102C&DEV_00E0` |
| VAIO C1X | NeoMagic NM2200 | vendor driver: `NMGC5.DRV`, `NMGC5VDD.VXD` | `NMGC5.INF`, `PCI\VEN_10C8&DEV_0005` |
| VAIO Z505LE, C1VP | ATI Rage Mobility M1 | vendor driver: `ATI2DRAE.DRV`, `ATI2VXAE.VXD`, `ATI2I9AE.DLL` | `ATII9XAE.INF`, `PCI\VEN_1002&DEV_4C4D` |

The Windows 98 files are in `C:\WINDOWS\SYSTEM` and `C:\WINDOWS\INF` of
an installed Windows 98, or in the CAB archives of the CD (`EXTRACT /A
D:\WIN98\BASE4.CAB CHIPS.DRV` walks the whole archive set). Windows 98
has no driver for the NeoMagic NM2200 or the Rage Mobility; the vendors'
Windows 98 packages have them:

- NeoMagic (Sony's `VCD_NM_41015203.EXE`, a ZIP): the files lie in
  `Video\` uncompressed. Use `NMGC5VDD.VXD` only (the INF also names a
  second mini-VDD, `NMGC5VD2.VXD`, which is not needed here).
- ATI (`wme-j5-30-1-b02.exe`, ATI's Mach64 package for Rage Pro to Rage
  Mobility): unpack it with 7-Zip on another computer; in `ATIDrive\`
  the files are compressed (`ATI2DRAE.DR_`, `ATI2VXAE.VX_`,
  `ATI2I9AE.DL_`), and 7-Zip unpacks those too (rename the last letter
  back: `.DRV`, `.VXD`, `.DLL`). `ATI2I9AE.DLL` must lie next to
  `ATI2DRAE.DRV`: the driver loads it at `Enable`. The other ATI package
  (`i37vid01.exe`, `Mobile9x\ATIDrive\`) has an older driver for the
  M1 only, `ATI2DRAB.DRV` with `ATI2VXAB.VXD`, `ATI2I9AB.DLL` and
  `ATII9XAB.INF`: try it if the first one fails. If DRVINST says the
  INF has no device with id `4C4D`, the laptop's chip is another
  Mobility. Check the actual ID (for example `4C52`) and send the
  `configmg:` line containing `PCI\VEN_1002` from the current kernel log
  or the ID from `W32RUN DRVINST /F`. The loader's `W98RW /T` switch is
  for QEMU only.

Checked in emulators: the Cirrus 5446 in QEMU works (the same
`CIRRUSMM.DRV` as for the 7548). On [Rage Pro in 86Box](rage-pro.md)
the Windows 98 SE driver and ATI's `ATI2DRAE.DRV` both work.
There is no emulation of the C&T, NeoMagic or Rage Mobility
chips (the NeoMagic driver loads in QEMU, its mini-VDD wants the chip's
BIOS).

Preparation (once, on another computer): copy the driver's files (the
INF, the `.DRV`, the `.VXD` and ATI's `.DLL`) into one folder on the
card, here `C:\DRV`. The mini-VDD must be named on the `W98RW` command
line, so each step starts with F5 at `Starting FreeDOS` (which skips
`AUTOEXEC.BAT`, so nothing is on the `PATH`) and full paths. The example
is the Libretto 70CT:

1. Boot with F5 and write the driver into the registry:

       C:\WINDOWS\W98RW
       C:\WINDOWS\W32RUN C:\WINDOWS\DRVINST C:\DRV\DXCHIPS.INF PCI\VEN_102C&DEV_00E0

   Expect `Installed: driver key Display\0000`.
2. Reboot with F5 again, and run:

       C:\WINDOWS\W98RW C:\DRV\CHIPS.VXD
       C:\WINDOWS\W32RUN C:\TESTS\W16TEST /V /F C:\DRV\CHIPS.LOG /L C:\DRV\CHIPS.DRV /E

What happens:

- **Success**: the screen switches to 640x480 and shows a red rectangle
  and its copy to the right and below. Send a photo and the file
  `C:\DRV\CHIPS.LOG`; reboot after the photo.
- **Failure**: `W16TEST: ...` lines on the screen, for example
  `Enable(EnableDevice) returned 0x00000000`. Send them and the file
  `C:\DRV\CHIPS.LOG`: it holds the available Win16 trace and, if the driver reports an error
  itself, the lines `RegSetValueEx(..., ErrorCode ...)` and
  `ErrorMessage` with its text.
- `win98rw PANIC` in red: a photo of the screen.

For another laptop the INF, the device id and the `.VXD`/`.DRV` names
change as in the table. `DRVINST /L C:\DRV\NAME.INF` lists an INF's
devices with their ids; the mini-VDD (`.VXD`) and the driver (`.DRV`)
are in its `minivdd` and `drv` lines.

With `/F`, W16TEST saves and flushes the results before loading the
driver, before each Enable call, before drawing and before the group
of DirectDraw escapes. If the client faults, the last `W16TEST: entering`
line identifies the pending stage. The trace in that file ends before
the stage. Check W98RW.LOG for the fault. On normal completion the
final log replaces the intermediate one. A successful process exit
alone only confirms that the module loaded. Check both Enable results.

## Optional FOURCC list

After the normal YUY2 list in check 35, W16TEST checks 121–122
send another `DDHAL_SetInfo` with a new mode and an alias of the
unmapped address from W32TEST 86. The call must succeed, replace
the mode and clear both the old FOURCC count and pointer. HALTEST
still checks valid FOURCC lists and planar overlays. See the
[Jazz 2 restart](../GAMES.md#level-transition-and-restart).

## W16HOST log ownership

The regular `W16TEST /T` run on win98rw requests a missing module
to produce a log entry even without /V. Check 78 uses HeapValidate
to confirm that the buffer returned by W16_GetLog belongs to the
shared heap. The display driver can start logging in the shell and
a [game](../GAMES.md#jazz-jackrabbit-2-on-rage-pro-pci) can append to
that same log when it loads a Win16 module.

## NE segment sizes

The regular W16TEST run checks three exported data segments in
W16TEST.DRV. A 30-byte request must expose 32 bytes, 31 must expose
64 and 65535 must expose 65568. Check 79 tests GetSelectorLimit
and check 80 tests GlobalSize. The old loader failed check 79 with
1Dh instead of 1Fh. See [NE segment allocation](../cleanroom/win16-display.md#ne-segment-allocation).

## Win16 generic thunk results

Run W16TEST /T with its usual test files. Checks 100–105 compare
the full register result with the Pascal return value and the
Win32 module and export addresses. They cover KERNEL.513–516,
including a missing export and the preserved high word of EAX on
GetVDMPointer32W. The [SE control](../cleanroom/win16-thunks.md#76-generic-thunk-return-values)
documents which registers each check can rely on. With the previous
W16HOST.DLL the same test failed check 101 with EAX = A55A0000h.

Check 106 repeats the [QT_Thunk](../cleanroom/win16-thunks.md#2-kernel32-the-32---16-side)
subtraction from check 37 with a mapped Win16 data selector in ES.
It checks both the result of 52 minus 9 and the returned selector.
The previous KERNEL32.DLL faulted in memset on this second call.

Check 123 pushes a saved DWORD before the two WORD arguments to the
same subtraction. After RETF 4, the top of the flat stack must be
4444AAAAh. Before the [WinDirect fix](../GAMES.md#gta-on-rage-pro-pci)
it was 00320008h, the two arguments.

## Win16 static imports

W16TEST check 81 prepares a temporary Windows directory under W16IMP
in the working directory. W16TEST.DRV imports W16DLG, with W16DLG.DLL
in its SYSTEM subdirectory. After loading the driver, check 82 looks
up the imported module by its resident name before any explicit load
by file name. The test restores WINDIR and keeps the copies until
the version resource test has reopened the DLL. The earlier loader
failed check 82. See [static imports](../cleanroom/win16-display.md#static-imports-from-the-system-directory).

## Display modes of the installed driver

`build/MODEPROBE.EXE` (from `make images`) logs the modes a system
offers: the `MODES` keys of every display driver in the registry,
`EnumDisplaySettings`, `CDS_TEST` on each listed mode and on eleven
other sizes, and `IDirectDraw2::EnumDisplayModes` in normal mode, with
refresh rates and in exclusive mode with `DDSCL_ALLOWMODEX`. `/S` then
sets every GDI mode with ChangeDisplaySettings and logs the screen DC's
size and depth, then restores. `/X` sets every exclusive DirectDraw mode
and logs GetDisplayMode and a Lock of the primary. On Windows 98 put it
in the StartUp folder: without switches it does all of that and appends
to `C:\MODEPROBE.LOG`. Every line also goes to port E9h (QEMU's debug
console). On win98rw use `W32RUN MODEPROBE /T /S /X`.

The main QEMU disk runs it on W16MODE.DRV, a test driver that takes the
resolution from VDD on ReEnable and has a ValidateMode (8, 16 and
32 bpp up to 1200 KiB, never 24 bpp). DRVINST installs
`tests/drivers/MODETEST.INF` into that disk's registry with eleven
modes. The test wants seven GDI modes, 640×480×4 with
DISP_CHANGE_RESTART, CDS_TEST through ValidateMode (1152×864×8 is
accepted although unlisted), DirectDraw and GDI setting 800×600 and
1024×768 through the driver, and the desktop restored at 640×480×8.

The [Windows 98 SE comparison](../cleanroom/win16-display.md#display-modes-of-the-driver)
used the QuickInstall image in QEMU `-vga cirrus` with CIRRUSMM.DRV.
For win98rw, install DXCIRRUS.INF for `PCI\VEN_1013&DEV_00B8` with the
host DRVINST into the disk's registry, copy the driver files, and run

    W98RW /T CIRRUS.VXD
    SET W98RW_DISPLAY=C:\SYSTEM\CIRRUSMM.DRV
    W32RUN MODEPROBE /T /S /X

`W16TEST /V` prints the HAL's mode table (`W16TEST: mode ...`).

## Desktop mode and readback on both systems

Build `build/DISPCHK.EXE` with `make images`. On a test desktop run it
from a writable system disk or put it in the Windows 98 StartUp folder.
It replaces `C:\DISPCHK.LOG` on each run. On win98rw in QEMU use
`W32RUN DISPCHK /T` for port E9h output instead. The ATI test disk
runs this on the RV100 after ACCTEST with a 32-bit starting depth.
The main test disk runs it after HALTEST with W16RECT.DRV for
8 → 16 → 8 and W16HIGH.DRV with /8 for 16 → 8 → 16. Both read the
depth through VDD_GET_DISPLAY_CONFIG on ReEnable. W16HIGH starts
with a 30h-byte PDEVICE and checks that the original selector can
also hold a 40-byte header and 256 four-byte colours at 8 bpp.
Require the initial, tested, active and restored depths for both
runs with the Win16 driver still in control.

Use `DISPCHK /I` to test just the initial desktop. It opens a screen
DC, checks driver ownership on win98rw when W98RW_DISPLAY is set,
then tests two fills and SRCCOPY. It skips ChangeDisplaySettings,
including CDS_TEST, even if /8 or /32 is present. The main QEMU disk
runs `DISPCHK /T /I` twice in succession with W16RECT.DRV. Expect
two opening markers and seven DISPCHK passes in all, with only the
five mode tests issuing CDS_TEST.

Use `DISPCHK /D /32` on an 8 bpp desktop to request 640×480×32 and
return to the starting mode. With `/D` the program keeps a DirectDraw
object open and compares GetDisplayMode with a fresh screen DC at all
four stages. If the driver has no DirectDraw HAL, the object must keep its
first mode instead, as on Windows 98 SE with boxv9x. The main QEMU
test includes `DISPCHK /T /D /32` with W16RECT. Expect a pitch of 2560 in the active mode and 640 after
restoration. HALTEST writes the bottom right pixel through GDI and
reads it through DirectDraw, then repeats in the other direction.
See the [BASE comparison](../cleanroom/ati-base.md#the-32-bpp-desktop).

Add `/D` to open DirectDraw before testing the desktop. The probe
holds the object until after the GDI changes and readback, then
releases it before reporting PASS. It requests no exclusive access
and creates no DirectDraw surfaces. Without /D the executable has
no dependency on DDRAW.DLL.

On win98rw the probe logs whether the display driver's HAL is active
at creation. If W98RW_DDHAL explicitly selects 0 or 1, check for
that value in the log. A mismatch fails the test. The Windows 98
runtime has no W98RW_DDHalCalls export, so there the log shows
the result of DirectDrawCreate and the same GDI checks. The main
QEMU test repeats the W16RECT case with /D and both HAL settings.

The probe records the initial mode, tests 640×480×16 (640×480×8
with `/8`) with CDS_TEST and
requests it with ChangeDisplaySettingsA without updating the registry.
It checks the actual width, height and depth with a fresh screen DC,
fills a red source rectangle and a green destination and reads a pixel
from each. It then copies all 200×120 pixels with BitBlt (SRCCOPY).
A pass requires both initial COLORREFs (000000FFh and 0000FF00h),
red samples in both rectangles after copying and a return to the
initial width, height and depth. The mode must stay unchanged after
CDS_TEST. Both fills and the copy are checked again after restoration.
Run on an idle
desktop because another window painting over the test area can spoil
the readback. On win98rw the probe uses W98RW_DispInfo to log the
frame buffer, pitch, red mask and driver flag. When W98RW_DISPLAY is
set, it requires the Win16 driver to own the screen at all three stages.
On Windows 98 check the active driver and device separately. The
SYSTEM.INI description can be stale.

Add `/G` to test [GDI gamma ramps](../cleanroom/win16-display.md#gdi-gamma-ramps)
on drivers with eight bits per channel at 16 bpp and no gamma
support at 8 bpp. Use a test desktop. The probe writes a temporary
curve, reads all three channels, restores the original and checks
every entry. It expects a memory DC to reject both operations.
The main QEMU test runs `DISPCHK /T /G` with W16RECT and
`DISPCHK /T /8 /G` with W16HIGH. Both drivers export DDIGammaRamp
at both depths and change dpCaps1 on ReEnable. Expect four
successful gamma checks at each depth across the two runs.

Run `W32RUN HALTEST /T /G` with W16HIGH at its 16 bpp desktop
depth to check [DirectDraw gamma](../directx/ddraw.md#gamma-control).
Use a disposable desktop. The test compares every component on the
primary and the screen DC, enters exclusive mode with a live primary
and sends WM_ACTIVATEAPP in both directions. It changes the desktop
curve while the game is inactive and checks which curve returns
when the game gives up exclusive access. Releasing the gamma interface
and releasing the primary are separate checks.

HALTEST /G first opens a normal and an emulation-only object and
expects DDCAPS2_PRIMARYGAMMA on both device results, never on the HEL
results, and working primary gamma on both. The other runs check the
same objects without the flag: HALTEST on the 8-bit W16DISP and
W16RECT desktops (both methods fail), DXTEST on the built-in 8-bit
desktop (the palette applies the ramp) and DXTEST /W at 16 bpp (both
methods fail, as does GDI). See [primary gamma without a driver
ramp](../directx/ddraw.md#gamma-control).

### Changing the mode

What SE's `ChangeDisplaySettings` does with a `DEVMODE` that is not
filled in, tried while a temporary 320×240 was on; GUITEST check 98 keeps
the first:

- A `dmSize` under 120 gives `DISP_CHANGE_BADMODE` with all flags, and the
  mode stays. 3dfx's OpenGL driver sends such an empty structure after
  Half-Life has set its own mode.
- What `dmFields` leaves out, and a value of 0, comes from the desktop's
  mode, not from the temporary one. The size counts only when both the
  width and the height are given.
- A null pointer goes back to the desktop's mode.

### Comparing pens with Windows 98

`build/PENPROBE.EXE` (`make images`) draws 277 cases of styled and wide
pens on a 40×40 DIB section and logs a CRC per case, with `/A` the
pictures as text, and what `ExtCreatePen`, `CreatePen` and `GetObject`
answer. Without switches it writes `C:\PENPROBE.LOG` (appended) with the
pictures, for a run from the Windows 98 StartUp folder; `/T` logs to
port E9h only. The main run (test.img) runs `PENPROBE /T /C`, which
checks every line against `tools/penprobe/penref.h` (the Windows 98 SE
results, and win98rw's own for the known differences) and ends
`PENPROBE: PASS`. After a deliberate change to drawing, remake the file
with `tools/penprobe/mkref.py WIN98.LOG WIN98RW.LOG` from a Windows 98
log and a win98rw `/A` log. The rules and the remaining differences are
in [cleanroom/pens.md](../cleanroom/pens.md).

### Comparing colours with Windows 98

`build/CLRPROBE.EXE` (`make images`) draws 1536 colours with every kind of
call and logs a CRC of the pixels of each call to port E9h. With `/S` it
draws on the screen and a bitmap like it too, writes the log to
`C:\CLRPROBE.LOG` and the pixels to `C:\CLR8.BIN`, `CLR16.BIN` (by the
screen's depth) and `CLRMEM.BIN`; `/8` and `/16` set the depth first, both
may be given. `tools/clrprobe/clrcmp.py WIN98.BIN WIN98RW.BIN` says which
calls differ and in which colours. The main run (test.img) and
`make test-gdi32` run `CLRPROBE /T /C`, which sets 8 bits a pixel, checks
the bitmap like the screen and those in memory against `tools/clrprobe/clrref.h`
(608 calls) and ends `CLRPROBE: PASS`. Remake that file with
`tools/clrprobe/mkref.py CLRPROBE.LOG` from an SE log with a Cirrus card.
The rules, and what depends on the driver, are in
[cleanroom/colours.md](../cleanroom/colours.md) and
[cleanroom/palette-colours.md](../cleanroom/palette-colours.md).

### Comparing hatched brushes with Windows 98

`build/HATCHPRB.EXE` (`make images`) draws hatched brushes on 24×24
squares: the patterns, colours, origins, shapes and raster operations.
It logs a CRC and the colours of each case to port E9h and, without
switches, everything with the pictures to `C:\HATCHPRB.LOG` (appended) too,
for `run=` in WIN.INI on Windows 98. There set `SafeMode=2` in
`[windows]` first: QEMU's Cirrus blitter draws patterns on the screen
[at the wrong height](../cleanroom/hatches.md#how-it-was-measured). `/T` logs
to port E9h only, `/A` adds the pictures, `/S` the cases on the screen.
The main run (test.img) and `make test-gdi32` run `HATCHPRB /T /C`, which
checks the bitmaps' cases against `tools/hatchprb/hatchref.h` and ends
`HATCHPRB: PASS`. After a deliberate change remake the file with
`tools/hatchprb/mkref.py WIN98.LOG WIN98RW.LOG`. The rules and the
remaining differences are in [cleanroom/hatches.md](../cleanroom/hatches.md).

### Comparing MSIMG32 with Windows 98

`build/MSIMGPRB.EXE` (`make images`) runs `AlphaBlend`, `TransparentBlt` and
`GradientFill` and logs a CRC, the answer and the last error of each case to
port E9h and `C:\MSIMGPRB.LOG`; `/T` logs to port E9h only. `/G:` picks a
group: `args`, `table`, `shapes`, `random` (`/N:` count, `/S:` first),
`parts`, `time`, and `bitmap`, which runs only when asked for. `/D` adds the
pixels. On Windows 98 run all groups with one command.
The main run (test.img) and `make test-gdi32` run `MSIMGPRB /T /C`, which
checks the cases against `tools/msimgprb/msimgref.h` and ends
`MSIMGPRB: PASS`. After a deliberate change remake the file with
`tools/msimgprb/mkref.py WIN98.LOG WIN98RW.LOG > tools/msimgprb/msimgref.h`.
The rules and the remaining differences are in
[cleanroom/msimg32.md](../cleanroom/msimg32.md).

### Comparing paths, regions and brushes with Windows 98

`build/PATHPRB.EXE` (`make images`) runs 1238 cases of paths, widened
pens, regions, clipping, brush objects, brushes on 1-bit bitmaps, pies,
chords and stretched monochrome bitmaps, and logs a CRC and the answers of
each. Without switches it also writes `C:\PATHPRB.LOG` (appended), for a
run from the Windows 98 StartUp folder; `/T` logs to port E9h only, `/A`
logs every case in full. The main run (test.img) and `make test-gdi32` run
`PATHPRB /T /C`, which checks each line against `tools/pathprb/pathref.h`
and ends `PATHPRB: PASS`. After a deliberate change remake the file with
`tools/pathprb/mkref.py WIN98.LOG WIN98RW.LOG > tools/pathprb/pathref.h`. The rules
and the remaining differences are in [cleanroom/paths.md](../cleanroom/paths.md).

### Comparing raster fonts with Windows 98

`build/FONTPRB.EXE` (`make images`) runs 2598 cases of raster fonts made
for it: sizes, widths, qualities, weights, styles, the calls that draw and
measure text, mapping modes, and [large text](../cleanroom/large-text.md). It logs a CRC and the answers of each.
Without switches it also writes `C:\FONTPRB.LOG` (appended) and tries the
system's own fonts with `/A`, for a run from the Windows 98 StartUp folder; `/T` logs to
port E9h only, `/A` adds the pictures. The main run (test.img) and
`make test-gdi32` run `FONTPRB /T /C`, which checks each case against
`tools/fontprb/fontref.h` and ends `FONTPRB: PASS`. After a deliberate
change remake the file with
`tools/fontprb/mkref.py FONTPRB WIN98.LOG WIN98RW.LOG > tools/fontprb/fontref.h`. The rules
and the remaining differences are in
[cleanroom/raster-fonts.md](../cleanroom/raster-fonts.md).

### Comparing rotated text with Windows 98

`build/ROTPRB.EXE` (`make images`) runs 3436 cases of text at an angle in a
TrueType font made for it, with every style, alignment, background, mapping
mode and colour depth, and logs a CRC and the answers of each. Without
switches it also writes `C:\ROTPRB.LOG` (appended), for a run from the
Windows 98 StartUp folder; `/T` logs to port E9h only, `/A` adds the
pictures (each row with its number and its first column). The main run
(test.img) and `make test-gdi32` run `ROTPRB /T /C`, which checks each case
against `tools/rotprb/rotref.h` and ends `ROTPRB: PASS`. After a deliberate
change remake the file with
`tools/fontprb/mkref.py ROTPRB WIN98.LOG WIN98RW.LOG > tools/rotprb/rotref.h`. The rules
and the remaining differences are in
[cleanroom/rotated-text.md](../cleanroom/rotated-text.md).

### Comparing Flip with Windows 98

Build `build/FLIPPROBE.EXE` with `make images`. On the default device
and on an emulation-only one (`DDCREATE_EMULATIONONLY`) it logs what
FlipToGDISurface answers with no primary, a single primary and a flip
chain, 400 GetScanLine and GetVerticalBlankStatus results, and Flip
without `DDFLIP_WAIT` right after a flip: GetFlipStatus, Lock, Blt and
GetDC of the back buffer meanwhile, 200 such flips in a row and a flip
after WaitForVerticalBlank, at 640×480×8 and 320×200×8 with one and two
back buffers. The "70 ms apart" line paces 20 frames like a game: how
often the first Flip without `DDFLIP_WAIT` of a frame is refused, alone,
after GetFlipStatus and after a Lock of the back buffer, and whether a
Lock right after a flip clears the refusal. Without switches it appends to `C:\FLIPPROBE.LOG` (for the
Windows 98 StartUp folder); every line also goes to port E9h. On
win98rw use `W32RUN FLIPPROBE /T`. The results are in
[directx/ddraw.md](../directx/ddraw.md#page-flips). QEMU's VGA turns the
retrace bit over on every read of port 3DAh, so the counts of refused
flips there depend on how often a driver reads it, not on time.

### A window's clipper on the shared primary

Build `build/WCLPROBE.EXE` with `make images`. On the 640×480×8 desktop
it opens a 260×200 window and a topmost 120×90 popup over part of its
client area, then works through `DDSCL_NORMAL`, the primary and a
clipper set to the window. It logs the clip list relative to the client
origin, `IsClipListChanged` around a move of the popup, and for each
kind of `Blt` to the primary (colour fill, copy, stretch, source key,
`DDBLT_ROP` `SRCCOPY`, a destination wider than the client area) which
of four points takes the fill value: inside the client area, under the
popup, in the window frame and on the desktop (`F` changed, `.` not).
It also logs `BltFast` and `Lock` through the clipper, a clipper without
a window, a clipper with its own list (`GetClipList` with a rectangle,
a buffer that is too small, `SetClipList` while a window is set), and the
list of a window that is partly off the screen, uncovered, minimized
and hidden. Each part runs on the default device and on an
emulation-only one. Without switches it appends to `C:\WCLPROBE.LOG`
(for the Windows 98 StartUp folder); every line also goes to port E9h.
On win98rw run `W32RUN WCLPROBE /T`, for example as the `Probe=` entry
of `SHELL.INI` on a copy of `bench.img`.

Windows 98 SE (QuickInstall with `CIRRUSMM.DRV` in QEMU `-vga cirrus`)
and win98rw now give the same results except for the client area's
height (173 lines on SE, 174 on win98rw: the caption). See
[ddraw.md](../directx/ddraw.md#clippers-and-windowed-programs).

### A driver without a DirectDraw HAL

`NOHAL.EXE` (`tools/nohal`, `make images`) asks DirectDraw what it offers
when the installed display driver has no HAL: caps, surfaces of each kind
and memory, flips, mode changes, lost surfaces, and which second objects
may be opened. It repeats this for a default, an emulation-only and a
hardware-only object, writes `C:\NOHAL.LOG` (with `/T` only the debug
console) and runs on both systems. Compare the three parts with each
other and the logs of the two systems by `diff`. Results:
[a display driver without a HAL](../directx/ddraw.md#a-display-driver-without-a-hal).

The regression test is `HALTEST /T` with `W98RW_DDHAL=0` on a hosted
driver. It sees `DDCAPS_NOHARDWARE` and checks SE's answers instead of
the HAL. Expect `HALTEST: no HAL of the display driver, ... PASS`. The
same program passes on Windows 98 SE with boxv9x.

### Leaving and regaining full screen

Build `build/FSPROBE.EXE` with `make images`. Window A (a popup, the
"game") takes exclusive mode at 640×480×8 (`/B`: 800×600×8) with one
back buffer and a palette of its own (entry i = red i, green 3i, blue
255−i), drawn as 16×16 colour blocks. Window B is an ordinary task
window on a second thread. The probe logs every activation, focus,
size, palette and key message of both windows in order, and at each
point the foreground, active and focus windows, minimized, visible,
topmost, the window rectangle, GDI's mode and system palette, the
DirectDraw mode, `TestCooperativeLevel` and `IsLost`. The sequence:

1. full screen; a GDI fill and an erase of window A after the Flip;
2. Alt+Tab away: `Restore`, `Flip`, `Lock` while away; a key;
3. Alt+Tab back: `Restore`, draw without setting the palette again, a key;
4. to a 360×300 window in normal mode with a clipper, Alt+Tab away and back, a key;
5. full screen again from the window;
6. normal mode with the surfaces kept, `RestoreDisplayMode`, release.

The probe writes `@ALTTAB`, `@KEY x` and `@SHOT name` and waits.
`tools/fsprobe/fsdrive.py MONITOR_SOCKET DEBUGCON_LOG OUT_DIR` answers
through QEMU's monitor, saves the pictures and counts how many of the
256 blocks show the probe's palette. On win98rw run
`W32RUN FSPROBE /T` (the `Probe=` entry of `SHELL.INI` on a copy of
`system.img`); on Windows 98 put `FSPROBE.EXE` in the StartUp folder
and its switches in `C:\FSPROBE.ARG`. The log goes to port E9h and,
without `/T`, to `C:\FSPROBE.LOG`.

Windows 98 SE (QuickInstall with the Cirrus driver in QEMU `-vga
cirrus`, Pentium MMX, 64 MB) and win98rw (VBE) now give the same
pictures (all blocks at full screen, after the return and again from
the window; none on the desktop) and the same call results and
states, apart from the [known differences](../directx/ddraw.md#threads-alt-tab-and-lost-surfaces).

### Lost surfaces and Restore

Build `build/LOSTPROBE.EXE` with `make images`. Window A takes exclusive
mode; window B is a task window on a second thread. With a flip chain,
two offscreen surfaces in video memory (64×64, 256×256) and one in
system memory, each filled with its own byte, the probe goes away with
Alt+Tab and back, once in 800×600×8 and once in the desktop's 640×480×8.
Away and after the return it logs `IsLost` of every surface, the results
of `Lock`, `GetDC`, `Blt` both ways, `BltFast`, a colour fill and
`GetSurfaceDesc` on the lost ones, `Restore`, `RestoreAllSurfaces`,
`TestCooperativeLevel`, the free and total video memory, GDI's mode and
how many bytes of each surface still hold the fill. Then a mode change
by the program itself, `RestoreAllSurfaces` with a surface of another
mode made before a restorable one, and a surface that outlives its
DirectDraw object. The probe also starts itself as child processes:
`/M` logs the free video memory of a fresh process, `/L` and `/K` end
without releasing a flip chain and five surfaces, in a mode of their own
and in the desktop's.

The probe writes `@ALTTAB` and `@SHOT name` and waits;
`tools/fsprobe/fsdrive.py MONITOR_SOCKET DEBUGCON_LOG OUT_DIR` answers
them. On win98rw run `W32RUN LOSTPROBE /T` (the `Probe=` entry of
`SHELL.INI` on a copy of `system.img`); on Windows 98 put `LOSTPROBE.EXE`
in the StartUp folder and its switches, if any, in `C:\LOSTPROBE.ARG`.
The log goes to port E9h and, without `/T`, to `C:\LOSTPROBE.LOG`.

Windows 98 SE (QuickInstall, Cirrus driver, QEMU `-vga cirrus`,
Pentium MMX, 64 MB) and win98rw (VBE) give the same results apart from
the sizes of the heaps (4 and 16 MiB cards) and the
[known differences](../directx/ddraw.md#threads-alt-tab-and-lost-surfaces);
what SE does is listed there.

### Who has the screen

Build `build/SCRPROBE.EXE` (`tools/scrprobe/scrprobe.c`) with `make images`.
Its switches choose the parts:

- `/P`: a flip chain and an offscreen surface leave exclusive mode in the
  desktop's own mode and enter it again, with and without
  `SetDisplayMode`; `IsLost`, `Restore`, `Flip` and the bytes after each step;
- `/C`: the mouse pointer in the primary read back with `Lock`, `Blt`,
  `BltFast` and `GetPixel`, and what it leaves when it moves away from
  what the program drew;
- `/B` and `/S`: when the [taskbar](shell.md#the-taskbar-and-full-screen-windows)
  goes behind a window that covers the screen;
- `/K`: what keeps Alt+Tab, Ctrl+Esc and Alt+Esc from the user:
  `SPI_SETSCREENSAVERRUNNING`, keyboard hooks, hot keys, DirectInput devices;
- `/D`: the same keys in DirectDraw's exclusive mode;
- `/A`: four presses of Alt+Tab when the program's window is the only one.

Without a switch it runs the first four. `/K`, `/D` and `/A` ask for keys:
`tools/scrprobe/keys.py MONITOR_SOCKET DEBUGCON_LOG` presses them in QEMU.
On win98rw run it from the `Probe=` entry of `SHELL.INI`; on Windows 98
set `run=C:\SCRPROBE.EXE` in `WIN.INI` and put the switches in
`C:\SCRPROBE.ARG`. The log goes to port E9h and `C:\SCRPROBE.LOG`.

Compared on 23 December with Windows 98 SE (QuickInstall, 640×480×8,
Cirrus driver, also with `SwCursor=1`; win98rw on `-vga std`, where the
pointer is drawn by software). `/P` and `/C` give the same lines; before,
leaving exclusive mode lost every surface and 179 pixels of the pointer
were in each picture read back. `/D` differs in Alt+Esc only. `/K` shows:

| | SE | win98rw |
|---|---|---|
| `SPI_SETSCREENSAVERRUNNING` set, by any process | Alt+Tab, Ctrl+Esc and Alt+Esc do nothing, the program gets the key's release | the same |
| its old value in `pvParam` | yes | yes |
| `SPI_GETSCREENSAVERRUNNING` | always 0 | always 0 |
| the process that set it ended | still set | cleared |
| a `WH_KEYBOARD` hook that eats every key, `RegisterHotKey` | the keys work, the hook does not see Tab or Esc | the same |
| exclusive DirectInput devices | the parameter is not set | the same |
| Alt+Esc | the next window | goes to the program |

`/A` shows where Alt+Tab goes without another window to go to:

| The only window | SE | win98rw |
|---|---|---|
| plain, or a popup over the whole screen | stays | stays |
| in exclusive mode, the desktop's or its own | is minimized, `Progman` comes to the front; the next Alt+Tab brings it back | the same; before 24 December it stayed |
| the first Alt+Tab after it came back | does nothing, the second leaves | leaves |

On SE a window that stays also gets Tab's `WM_SYSKEYUP`; on win98rw it
gets that only in exclusive mode.

A `WH_KEYBOARD` hook for every thread acts on all threads of the program
that set it, not only on the one that called `SetWindowsHookEx`
(GUITEST 285). It does not reach other processes.

### Surface descriptors from Lock and GetSurfaceDesc

Build `build/LOCKPROBE.EXE` with `make images`. On the desktop, with
`DDSCL_NORMAL`, it logs `dwFlags`, the pitch and whether `lpSurface` is
set for `GetSurfaceDesc` and `Lock` of the primary (through DirectDraw
and DirectDraw2), a 64×64 system memory surface (DirectDraw and
DirectDraw7), the same surface after `SetSurfaceDesc` on its own memory,
and a surface created with `DDSD_LPSURFACE`. It appends to
`C:\LOCKPROBE.LOG` and writes every line to port E9h. Windows 98 SE
(QuickInstall with the ATI Rage Pro driver on 86Box, 640×480×8) gives
`100fh` and no address from `GetSurfaceDesc`, and `100fh` with the
address from `Lock`, for every surface; see
[ddraw.md](../directx/ddraw.md#against-windows-98).

### Off-screen video memory to the screen

Build `build/VSPROBE.EXE` with `make images`. Full screen at 640×480×8
with a 256-colour palette, it fills a 240×150 off-screen surface in
video memory and in system memory four ways (Lock, colour fill, GetDC
with FillRect, GetDC with StretchDIBits) and copies it to the primary
three ways (Blt, BltFast, GDI BitBlt between the surfaces' DCs). Then
it draws as Worms Armageddon's menus do: a flip chain with and without
`DDSCAPS_3DDEVICE`, BltFast(WAIT) from a 240×150 and a 640×480
surface into the back buffer with and without the source key, and
Flip(WAIT) with the back buffer as target. Each line gives the value
wanted, every result, the bytes read back through Lock and GDI's
GetPixel. It runs on the default device and on an emulation-only one.
Without switches it appends to `C:\VSPROBE.LOG`; every line also goes
to the debugger output (`W98RW_TRACE=2` puts it in the kernel log on
86Box). After a flip GetPixel reads the page GDI draws on, so with a
hardware flip chain it shows every other frame. On the Rage Pro's BASE
HAL it found the blitter's busy answer reaching the program
([ddraw.md](../directx/ddraw.md#hardware-blits-and-a-busy-blitter)).

### GDI colours under a DirectDraw palette

Build `build/PALPROBE.EXE` with `make images`. It logs the system
palette (`GetSystemPaletteEntries`: a checksum and some entries) and,
for six solid brushes, `GetNearestColor`, the index the brush writes
into the primary (read back through Lock) and `GetPixel`. Phases: the
desktop; exclusive 640×480×8 with a DirectDraw palette of distinct
colours; after `SetEntries` on entry 100; exclusive with a realized
256-colour GDI palette and no DirectDraw palette (MechWarrior 2's
menus); normal mode with a DirectDraw palette on the primary; the
desktop afterwards. The log goes to `C:\PALPROBE.LOG` (appended) and
the debugger output, or to the debugger output alone with `/T`. Run it
once per boot on ATI BASE (one DirectDraw program per boot). `/D`
measures colour matching and brush dithering on the 8-bit desktop
instead (no DirectDraw); its lines start with `D` and give each brush's
8×8 pattern as letters for the 20 static colours. `/B` draws a
216×216 picture of 729 colours with StretchDIBits (24 and 8 bpp),
SetDIBitsToDevice, BitBlt from a DIB section and from a device bitmap,
and with a realized logical palette, and logs each 8×8 block. On SE, start it from a
batch file in StartUp: `WIN.INI` `run=` drops the arguments. `/R`
realizes logical palettes of up to 256 colours, with the static colours
in several places, with equal colours, `PC_NOCOLLAPSE`, `PC_RESERVED` and
`PC_EXPLICIT` entries, in the foreground, in the background
(`bForceBackground`) and with `SYSPAL_NOSTATIC`, and logs what
`RealizePalette` returned, where each entry went (`to`) and which entry
each hardware colour came from (`system`). Its log is the same on SE and
on win98rw. `/W` logs which windows of two
processes hear of a palette, and the entries `PALETTERGB` brushes, pens and text
take among 56 near blues; the pictures of the calls are the same on both except for
three numbers ([what the other windows hear](../cleanroom/palette-colours.md#what-the-other-windows-hear)).
GUITEST check 300 holds the main cases. The run without switches also realizes a black palette in the
foreground and in the background over a DirectDraw palette. The
results are in
[directx/ddraw.md](../directx/ddraw.md#the-primarys-palette-and-gdi)
and [cleanroom/palette-colours.md](../cleanroom/palette-colours.md).

### Comparing primary gamma with Windows 98

Build `build/GAMPROBE.EXE` with `make images`. It logs both GetCaps
dwCaps2 values and the IDirectDrawGammaControl results on a primary
and a 64×32 offscreen surface for normal, emulation-only and
hardware-only creation, in normal and exclusive mode. `/8` or `/16`
first switches the desktop to 640×480 at that depth. Without switches
it runs both depths in turn, so on Windows 98 put it in the StartUp
folder and read `C:\GAMPROBE.LOG` (appended) afterwards. The lines also go
to port E9h, the QEMU debug console. On win98rw use `W32RUN GAMPROBE
/T /16` and so on, with W98RW_DISPLAY and W98RW_DDHAL as needed.

For the Windows 98 SE control in QEMU we installed the QuickInstall
image named in the [bench method](../BENCH.md) on a 2 GB disk and booted it
with `-vga cirrus`, using the inbox Cirrus Logic 5446 PCI driver. Run
it under the Rage Pro profiles in 86Box for a driver with a ramp.

W16HIGH uses RGB565 to match the 16-bit VBE mode on QEMU when
DirectDraw returns from 8 bpp. W16RECT still exercises RGB555.
HALTEST sets distinct ramps on the primary and through GDI, switches
16 → 8 → 16 and checks that restoring the primary preserves both
curves. After one further DirectDraw write, releasing the primary
must restore the GDI curve. Check all 768 components, allowing the
driver to drop the low byte only on the screen. The QEMU test requires
`HALTEST: primary gamma` to pass alongside both 8 bpp HAL runs.

## The desktop on the Windows 98 driver

GDI32 can use such a driver as the screen instead of a VESA mode
(checked with the Cirrus driver in QEMU `-vga cirrus`). With the driver
installed in the registry as in the [driver setup](#native-windows-98-display-drivers-on-the-laptops), after F5:

    C:\WINDOWS\W98RW C:\DRV\CIRRUS.VXD
    SET W98RW_DISPLAY=C:\DRV\CIRRUSMM.DRV
    C:\WINDOWS\W32RUN C:\WINDOWS\SHELL.EXE

The driver sets the mode, copies on the screen, draws plain text at
8 bpp, [fills](../cleanroom/win16-display.md#fills-through-the-driver) and
[lines](../cleanroom/win16-display.md#lines-through-the-driver). GDI32 draws the rest. Without the
variable the driver in the registry starts by itself, mini-VDD included,
so neither line is needed after an installation with DRVINST
([rules](../cleanroom/vdd.md#loading-the-installed-driver)). If the
driver does not load, GDI32 uses VESA. `W98RW_DISPLAY=OFF` asks for
VESA.

For the 86Box GD5429 VLB (1 MiB), install `DXCIRRUS.INF *PNP0914`
with DRVINST on the first boot. Include SUPERVGA.DRV with CIRRUSMM.DRV,
CIRRUS.VXD and CIRRUSMM.DLL. Check that W98RW starts only once on
the next boot, with CIRRUS.VXD on its command line. An earlier INSTALL
in FDCONFIG.SYS without the VxD will preempt it. Check W98RW.LOG for
the mini-VDD, chip id 40, 1024 KiB and the GD5429 VFlatD base.
For this test set `W98RW_VIDEO=640x480x8` before starting W98RW.
W16TEST /E should give a 640x480x8 PDEVICE (type 5250h, pitch 640),
a red rectangle and its copy. For NFS II SE compare the race's 8-bit
primary Lock address against the VFlatD base in the same boot's log.
The 16-bit intro uses a separate VBE shadow.

`SET W98RW_W16TRACE=1` logs the driver's calls to the debug console.

The driver's DirectDraw HAL ([cleanroom/ddhal.md](../cleanroom/ddhal.md))
can be looked at without the desktop. With `CIRRUSMM.DLL` next to the
driver, after the same `W98RW` line,

    C:\WINDOWS\W32RUN C:\TESTS\W16TEST /V /L C:\DRV\CIRRUSMM.DRV /N /D

enables the driver, makes the DirectDraw escapes, loads the HAL DLL,
calls its `DriverInit` and prints the `DDHALINFO` the driver hands over
(callback tables, heaps, caps). Nothing is checked; for a laptop's
driver send the output (or the `/F` file) as above.

With the variable set, DirectDraw programs use the driver's HAL for
surfaces in video memory at the desktop's mode:

    SET W98RW_DISPLAY=C:\DRV\CIRRUSMM.DRV
    C:\WINDOWS\W32RUN C:\TESTS\HALTEST /T

prints `ddraw: HAL of the display driver: ...` and the speed of blits in
video memory through it (`SET W98RW_DDHAL=0` for the same numbers by our
HEL); `DXTEST /T` the same way runs all DirectDraw checks on it.
