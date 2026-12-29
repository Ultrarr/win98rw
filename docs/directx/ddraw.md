# DDRAW.DLL: DirectDraw on the HEL

Stage DX-2 of [plan.md](plan.md). Sources: `w32/ddraw/`, the display side
in `w32/gdi32/ddi.c`, the shared interface `w32/lib/w98disp.h`, the test
`tests/dxtest.c` and [its checks](../../tests/dxtest/). Written from the DirectX SDK documentation (3 to 7), the
DDK's `ddrawi.h` and DirectDraw driver documentation, and Wine's ddraw
tests as a description of observed behaviour. No Microsoft code was
looked at ([CLEANROOM.md](../CLEANROOM.md)).

## Layers

```
 game
  |  COM: IDirectDraw 1/2/4/7, IDirectDrawSurface 1/2/3/4/7, palettes,
  |       clippers, gamma control             (ddraw.c, surface.c, desc.c,
  |                                             surf*.c, gamma.c, palette.c,
  |                                             clipper.c)
 front end: validation, reference counts, attachments, flip chains,
  |          lost surfaces, clipping, the GDI path for windowed blits
  |  DDHAL_*DATA structures, DDRAWI_DDRAWSURFACE_LCL/GBL/MORE
 driver (struct dd_driver): DDCORECAPS + DDHAL_DDCALLBACKS,
  |  DDHAL_DDSURFACECALLBACKS, DDHAL_DDPALETTECALLBACKS
 HEL (hel.c, its Blt helblt.c): SetMode, CreateSurface, DestroySurface, Lock, Unlock, Blt,
  |  Flip, WaitForVerticalBlank, GetScanLine, Get*Status, palettes,
  |  the video memory heap; blitters (blt.c)
 GDI32 display driver (ddi.c): W98RW_DispModes / DispInfo / DispSetMode /
    DispSetStart / DispSetPalette / DispSetDac; VBE 4F00-4F09, mode 13h, the VGA DAC
```

The front end uses the DDK's structures and callback signatures for
driver calls, so a chip driver (DX-5) or a host for a vendor's
Windows 98 driver (DX-10) fills in a `struct dd_driver` of its own and the
COM side does not change. The front end calls the driver `ddrv` points at
(`&hel` when there is no other); `GetCaps` reports `ddrv`'s caps as the
driver's and the HEL's as the emulation's, and `GetBltStatus`/
`GetFlipStatus` ask the driver. The chip driver (`hal.c`, [hal.md](hal.md))
uses the HEL's table for most operations. For video destinations the
front end passes rectangles and keys directly to `chip_blt`. If the chip
declines, `dd_sync` waits for the previous blit before `hel_blt` draws.
With the HEL alone, and with any driver when the destination is in system
memory, where no driver draws, `Blt` and `BltFast` pass validated rectangles
and keys straight to `hel_blt`. Hosted driver callbacks that fall back to software
use the same routine after unpacking the driver packet.
Attachments (flip chains, mipmap levels, an attached depth buffer) are
also listed the DDK's way, in each surface's `lpAttachList`
(`DDAL_IMPLICIT` for those created with it), so drivers walk them as
they would on Windows 98; D3DIM's rasterizer finds mipmap levels there.

### The device identifier

With the HAL of a display driver `GetDeviceIdentifier` answers as on SE:
`szDriver` is the driver's 32-bit DLL in lower case (`atid32ae.dll`),
`szDescription` the card's name, the four IDs come from the PCI device and
the version from the DLL's version resource. The GUID is
{D7B70EE0-4340-11CF-B063-0020AFC2CD35} with its first DWORD XORed with the
vendor, the second with the device, the third with the subsystem and the
low part of the version and the last with the revision and the high part
(checked with CIRRUSMM.DRV on a card with a subsystem ID). Half-Life's
Direct3D renderer looks at the IDs. The built-in drivers and the HEL
answer the same way with `ddraw.dll`, where they are, and their own
description. Flags other than `DDGDI_GETHOSTIDENTIFIER` are
`DDERR_INVALIDPARAMS`.

`DirectDrawEnumerateW` and `DirectDrawEnumerateExW` never call back on
Windows 98: `DDERR_UNSUPPORTED`, and `DirectDrawEnumerateW` without a
callback `DDERR_INVALIDPARAMS`. `DirectDrawEnumerateExA` refuses flags it does
not know.

### Focus and device windows

`DDSCL_SETFOCUSWINDOW` is given alone, with `DDSCL_NOWINDOWCHANGES`
(which changes nothing), or together with
`DDSCL_CREATEDEVICEWINDOW | DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN`. The other
two window flags need a focus window named before (`DDERR_NOFOCUSWINDOW`),
and `CREATEDEVICEWINDOW` takes no window of the program. A new focus window
is refused while exclusive (`DDERR_HWNDALREADYSET`), and `DDSCL_NORMAL`
forgets it. The window that DirectDraw makes (class `DirectDrawDeviceWnd`,
a topmost popup as large as the screen) belongs to the focus window, which
keeps the focus and the keyboard. Half-Life starts Direct3D this way.
`COOPWIN.EXE` (`tools/coopwin`) logs all this; its answers are SE's.

### Certification

For compatibility, `GetCaps` reports `DDCAPS2_CERTIFIED` for every
driver and the active HEL. `IDirectDraw7::GetDeviceIdentifier` reports
`dwWHQLLevel = 1` (SE gives 0 for the ATI drivers). These are application-facing values. They make no
claim about the signature of an installed file. The driver's callback
tables, capability checks and the choice of blitter are unchanged.
Windows 98 SE [distinguished the two Rage Pro packages](../cleanroom/ati-base.md#directdraw-certification).

The HEL result's `dwCaps2` is `DDCAPS2_CERTIFIED` alone, as on
Windows 98 SE. `DDCAPS2_CANRENDERWINDOWED` is added to every device
result. The VBE device also reports `DDCAPS2_WIDESURFACES` and
`DDCAPS2_NOPAGELOCKREQUIRED`. See [HEL dwCaps2](../cleanroom/ati-base.md#hel-dwcaps2).

## Display

GDI32 owns the screen. `ddi.c` scans the VBE mode list once (8, 15/16,
24 and 32 bpp linear modes; 15 bpp is reported as 16 with 555 masks) and
adds VGA mode 13h when the BIOS has no 320x200x8 VBE mode. It maps the
whole video memory once (the DPMI mapping is shared by all processes).

While DirectDraw has a linear mode of 8, 16, 24 or 32 bpp set, GDI takes
that mode as its own and draws on the screen, as in Windows 98: a game's
GDI windows (Half-Life 1.0's main menu, a message box) show over its
full-screen mode, and its full-screen window covers the desktop (the
taskbar goes behind it). In such an 8-bit mode GDI's system palette is
the screen's palette: the mode change loads it into the DAC and a palette
the program realizes reaches the DAC. MechWarrior 2
draws its 640x480x8 menus with GDI under an exclusive DirectDraw object
that has no palette (DXTEST `t_gdi_palette8`). The desktop's colours
come back when DirectDraw gives the screen back. Where a DirectDraw
palette on the primary goes is described in
[The primary's palette and GDI](#the-primarys-palette-and-gdi). `W98RW_DispInfo` reports such a mode with
`W98RW_DISP_GDI`, and HEL repaints every window after the change. In Mode
X, mode 13h and other depths GDI draws into a shadow buffer of the
desktop's size and does not touch the DAC. `DispSetMode(NULL)` gives the
screen back, and USER32
(`W98RW_UserDisplayChange`, `W98RW_UserScreenRestored`) resizes the
desktop, sends `WM_DISPLAYCHANGE` and repaints. Every mode change
(`SetDisplayMode`, giving the screen back, `ChangeDisplaySettings`) sends
`WM_DISPLAYCHANGE` to the calling thread's top-level windows before it
returns, as Windows 98 does, and posts it to the other threads' windows.

### The primary's palette and GDI

Measured with PALPROBE on Windows 98 SE
([testing/display.md](../testing/display.md#gdi-colours-under-a-directdraw-palette)),
and done the same way here:

- In exclusive mode a DirectDraw palette on the primary goes only into
  the DAC (`W98RW_DispSetDac` in GDI32). GDI's system palette, which
  `GetSystemPaletteEntries` reports and GDI matches colours to, keeps
  the colours it had, and `SetEntries` does not change it either. A
  GDI brush on the screen therefore writes the index of the nearest
  desktop colour, whatever the DirectDraw palette shows there.
- In normal mode the palette's entries 0–235 go into GDI's system
  palette at 10–245 (DirectDraw entry 0 at 10, 90 at 100); the 20 static
  colours stay.
- A program that realizes a GDI palette in exclusive mode changes
  entries 10–245 and the DAC; `RealizePalette` returns the number of
  entries of the logical palette (256 for a full one), not the 236
  slots it used.
- When the program leaves exclusive mode, is switched away from on the
  desktop's own mode, or releases DirectDraw, GDI's palette goes back
  into the DAC. After a normal-mode program the desktop's palette is
  set again (SE keeps the program's colours there until something
  realizes a palette).

DXTEST checks the first three (`t_palette`, `t_normal_palette`,
`t_gdi_palette8`). How GDI matches and dithers colours on the 8-bit
screen is in [cleanroom/palette-colours.md](../cleanroom/palette-colours.md)
(DXTEST `t_static_colours`).
Programs rely on the order: Age of Wonders' DirectDraw wrapper raises a
flag around its own `SetDisplayMode` and leaves full screen on a
`WM_DISPLAYCHANGE` that comes without it. When a program ends without
releasing DirectDraw, the screen comes back before any DLL is detached (the
driver's own DLLs must still work: ATI's 16-bit driver calls its Direct3D
DLL when the mode changes) with
every `WM_DISPLAYCHANGE` posted (its window procedures may be gone).

While DirectDraw owns a different mode, `RestoreDisplayMode` and
final release return to the saved desktop. If the application calls
`SetDisplayMode` with the original width, height and depth, GDI takes
the screen back in that mode. Even a temporary desktop then survives
restore and release. A subsequent switch away from that mode still
restores the saved desktop on release.

USER32 keeps the effective desktop across
temporary settings and accepts a new target with
`CDS_UPDATEREGISTRY | CDS_NORESET`. A test or a DirectDraw request for
the current mode leaves that choice alone. GDI and DirectDraw publish
the restored mode before notifying windows.

The two `SetCooperativeLevel` calls determine whether leaving exclusive
mode also restores the desktop. If either call uses the original
`IDirectDraw` interface, the game mode remains until explicit restore
or final release. With interfaces 2 and later the desktop comes back
at `DDSCL_NORMAL`. See the [Windows 98 SE comparison](../cleanroom/ati-base.md#return-to-the-saved-desktop).

When GDI changes the desktop through `ChangeDisplaySettings`, it
notifies a loaded DDRAW.DLL before USER32 sends `WM_DISPLAYCHANGE`.
DirectDraw retires the old video allocations and refreshes the mode
even when the last object has been released. On a hosted desktop it
[asks the driver for a new heap](../cleanroom/ddhal.md) if a live
client uses the driver. A test, a rejected request or a request for
the current mode leaves the surfaces intact.
With a hosted driver, a live `DDCREATE_EMULATIONONLY` session keeps
its original `GetDisplayMode` result across a GDI change. New
primaries use the current screen. Closing the session and reopening
DirectDraw updates the reported mode.

GDI's desktop can be 8, 16, 24 or 32 bpp (`disp.c`): the mode named in
`HKLM\Config\0001\Display\Settings` (`Resolution`, `BitsPerPixel`,
as Windows 98 keeps them) or `W98RW_VIDEO=WxHxBPP`, 640x480x8 when the
card lacks it. At 16 bpp the 5-6-5 mode is taken when the card has one.
`ChangeDisplaySettings` (USER32 `display.c`, GDI32 `W98RW_GdiSetMode`)
changes it at run time: the new VBE mode, every screen DC clipped to the
new size, `WM_DISPLAYCHANGE` to the top-level windows, a repaint, and with
`CDS_UPDATEREGISTRY` the registry. `EnumDisplaySettings` lists the card's
modes from 640x480 up (one 16 bpp mode per size), `ENUM_CURRENT_SETTINGS`
and `ENUM_REGISTRY_SETTINGS`. In windowed DirectDraw the primary has the
desktop's format. Solid fills and text have their own loops at 16 and 32
bpp (REP STOSD; a store per inked pixel, never a read of the frame
buffer); a window's paint costs about as much more as the bytes it
writes (`make bench`, Pentium MMX profile: create, paint and close a
window 0.94 ms at 8 bpp, 1.37 ms at 16 bpp; FM.EXE ready 12.2 / 14.4 ms).
For a Windows 98 display driver hosted by W16HOST (`W98RW_DISPLAY`),
GDI32 can [switch between 8, 16 and 32 bpp](../cleanroom/win16-display.md#changing-the-desktop-depth)
at the current resolution. CDS_TEST checks the request and the
availability of ReEnable without calling it. Only the actual change
can confirm driver support. GDI32 asks VDD to report the new depth,
calls ReEnable and checks the returned primary. A driver may support
[a depth missing from the VBE list](../cleanroom/ati-base.md#the-32-bpp-desktop).
When the driver's software key has a `MODES` list, enumeration follows
[Windows 98](../cleanroom/win16-display.md#display-modes-of-the-driver):
`EnumDisplaySettings` gives the registry modes the driver's ValidateMode
accepts, `CDS_TEST` asks ValidateMode, and a new resolution is set through
the VDD and ReEnable. On VBE modes `EnumDisplayModes` lists one 16-bit
mode per size, the one `SetDisplayMode` sets, also where the BIOS has both
5-5-5 and 5-6-5. A GUID of zeros given to `DirectDrawCreate` is the
primary display, as on Windows 98 SE. `EnumDisplayModes` gives the HAL's mode table
filtered the same way, or the registry list, 320x200x8 and Mode X
without a HAL. DirectDraw sets these modes through the driver and falls
back to VBE only when the driver refuses. Without such a list the BIOS
list governs enumeration and temporary VBE modes.
On the banked
GD5429, GDI can temporarily use
VBE for other DirectDraw modes. To return to the driver's 8 bpp mode,
it calls [ReEnable (KB Q141486)](https://www.betaarchive.com/wiki/index.php/Microsoft_KB_Archive/141486)
with the existing PDEVICE and GDIINFO. The primary then uses the driver's
[VFlatD mapping](../cleanroom/vdd.md#6-vflatd) directly. The HEL still
handles full-screen mode changes. This does not enable hardware blits
through the vendor HAL outside the desktop.

Mode X: where the card has no 8 bpp VBE mode of 320x240, 320x400, 360x240
or 360x480, `ddi.c` lists the unchained VGA mode (mode 13h with chain-4
off, the CRTC values for 240/480 lines and 360 columns from the VGA
register documentation). `SET W98RW_MODEX=1` uses Mode X even where a VBE
mode of that size exists. DirectDraw lists and sets these modes only after
`SetCooperativeLevel` with `DDSCL_ALLOWMODEX`; the primary then has
`DDSCAPS_MODEX`. Programs lock a linear system memory copy
(`W98RW_DISP_SHADOW`), and `Unlock`, `Blt` to the primary, `ReleaseDC`
and the flip copy hand the changed rectangle to `W98RW_DispUpdate`, which
writes it to the four planes (one plane per pass, the map mask at 3C4h
index 2). There is no page flipping in Mode X: back buffers are in system
memory and a flip is a copy.

The original `IDirectDraw` and `IDirectDraw2` return the same surface
interface. `Lock` writes its short descriptor directly into the caller's
buffer. A read-only lock still goes through the driver but leaves the
surface stamp, overlays and VGA planes alone. For a partial write in
Mode X, `Unlock` uses the rectangle saved by `Lock`.

### Clippers and windowed programs

For an explicit clip list, `GetClipList` and `Blt` walk all the rectangles
in the clipper's private copy. A window clipper uses the visible part of
the window's client area: the window DC's visible region
(`GetRandomRgn(SYSRGN)`) moved to screen coordinates and cut to the
screen, so windows above it are left out, top to bottom and left to
right as Windows 98 SE lists them. Colour fills, keyed and other HEL
copies through it leave a covering window alone, as SE does. With a
rectangle `GetClipList` writes only the pieces inside it, but the size it
asks for and `rcBound` describe the whole list and `*size` is left as
the caller gave it. `IsClipListChanged` answers `TRUE` every time, for a
window and for a list, before and after `GetClipList`, as SE does. A
destination clipper makes `BltFast` return `DDERR_BLTFASTCANTCLIP`
before any write, and a clipper with neither a window nor a list makes
`Blt` return `DDERR_NOCLIPLIST`. These results come from
[WCLPROBE](../testing/display.md#a-windows-clipper-on-the-shared-primary).

For an HWND clipper on the desktop primary, GDI handles plain copies
and stretches between indexed 8-bit, RGB555, RGB565 and conventional
24/32-bit RGB formats. `StretchDIBits` reads the source memory directly
with a top-down header and the current colour table. A screen palette
or a nonstandard pitch still uses a wrapped bitmap and `StretchBlt`.
The HEL's memory-to-memory copies still require matching formats.
A copy from video memory in the screen's format and without a stretch is
the exception on a display driver's HAL: the chip copies it piece by
piece through the visible region. [OpenGL drivers](../cleanroom/opengl.md)
show every frame this way.

The HEL result of `GetCaps` describes [palette creation](../cleanroom/ati-base.md#hel-palette-formats).
It includes the 1, 2, 4 and 8-bit palette sizes. A smaller palette
can hold byte indices with `DDPCAPS_8BITENTRIES`. A 256-entry palette
can use `DDPCAPS_ALLOW256` to change black and white at the endpoints.
The device result keeps the driver's own palette flags.

`SetEntries` in a mode set by DirectDraw sends the span from the first
changed entry to the last. In the desktop's own mode it sends the
requested range even in exclusive mode, since GDI may have realized
another palette. The [cooperative level](#the-primarys-palette-and-gdi)
determines which palette receives the entries.
Restoring a lost 8-bit primary reloads its attached palette and gamma
ramp.

## Gamma control

QueryInterface can return IDirectDrawGammaControl even when both
methods return DDERR_INVALIDPARAMS. This applies to offscreen surfaces
and to a hosted primary in a mode without driver gamma support.
HALTEST checks both cases on W16DISP and W16RECT at 8 bpp.

DDCAPS2_PRIMARYGAMMA follows the display driver's ramp in the current
mode, not the HAL. Every device result reports it when the driver
supports gamma: with the driver's HAL, with `W98RW_DDHAL=0` and on the
disabled device of a `DDCREATE_EMULATIONONLY` object. The primary's
methods work in all three. No HEL result reports it. Windows 98 SE
gave the same results with both Rage Pro packages: the disabled device
reported the flag at 16 bpp and not at 8 bpp, like the enabled one.
See the [Rage Pro certification probe](../cleanroom/ati-base.md#directdraw-certification).

Without a driver ramp Windows 98 SE fails everything. With the inbox
Cirrus 5446 driver in QEMU, at 8 and 16 bpp, no device reported the
flag. GetDeviceGammaRamp returned FALSE. GetGammaRamp and SetGammaRamp
returned DDERR_INVALIDPARAMS on the primary and on an offscreen
surface, for normal, emulation-only and hardware-only objects, in normal
and exclusive mode. The built-in desktop matches this except at 8 bpp.
There the HEL applies the primary's ramp through the palette and both
methods succeed, but the flag stays clear, as on SE. DXTEST changes
one red entry, reads the DAC and restores the original ramp after a
mode change. Above 8 bpp the built-in desktop has nothing to apply a
ramp to, so both methods and GDI fail. Earlier they succeeded and kept
the ramp in memory without changing the screen.

On a hosted desktop DDRAW queries GDI32's `W98RW_DispGamma` for
[current driver support](../cleanroom/win16-display.md#gdi-gamma-ramps)
before reporting DDCAPS2_PRIMARYGAMMA in the device caps. A read
with a null buffer tests support without calling the driver. A
temporary VBE mode suspends the hosted path. A normal read starts
with the driver's values. After SetGammaRamp, DirectDraw returns the
application's full 16-bit components even where the device rounds them.

Only the exclusive owner writes the screen through DirectDraw. DDRAW
saves the screen curve on the first write. Within that mode it restores
the saved curve on deactivation, leaving exclusive mode or destroying
the primary. Releasing the gamma interface alone leaves the primary's
ramp in effect. On reactivation DDRAW saves the current desktop curve
and reapplies the game's ramp before the application restores its primary.

A successful mode change ends that override. The display driver
manages the screen curve across the change. The lost primary keeps its
own full-precision copy. Restoring it does not write the screen. The
next exclusive SetGammaRamp saves the screen curve current at that
write, including any intervening GDI change. See the
[Rage Pro comparison](../cleanroom/ati-base.md#gamma-and-the-lifetime-of-the-primary).

<a id="threads-alt-tab-and-lost-surfaces"></a>

## Threads, Alt+Tab and lost surfaces

One recursive critical section guards every method of every interface and
the exports (`DD_LOCK()` in `dd.h`, released on every return path by the
compiler's cleanup attribute). `AcquireDDThreadLock` and
`ReleaseDDThreadLock` take and release the same section.

USER32 sends `WM_ACTIVATEAPP` when activation moves to a window of another
thread: `FALSE` to the windows of the thread that loses it, `TRUE` to the
windows of the thread that gains it (sent to the caller's own thread,
posted to others). Alt+Tab (and the BIOS scan code A5h for Alt+Tab) walks
the top-level windows in Z order and restores a minimized one.

Entering `DDSCL_EXCLUSIVE` subclasses the window and loses any existing
primary chain and every surface in video memory. Repeating the same
request keeps them valid.

Entering exclusive mode, and every repeated request for it, also sets
`SPI_SETSCREENSAVERRUNNING`, as SE does with and without
`DDSCL_ALLOWREBOOT`. Alt+Tab and Ctrl+Esc then only send the key's
release to the program. When the release of Tab or Esc reaches the
subclassed window, DDRAW clears the parameter and has USER32 switch or
open Start (`W98RW_UserSwitchKey`). With no other window to go to,
Alt+Tab goes to the shell's desktop (`SetShellWindow`). So a program keeps the user in when
its keyboard hook eats Tab ([Need for Speed II SE](../GAMES.md#alttab-in-games))
or a child window has the focus. Ctrl+Alt+Del works all the time.

#### The window in exclusive mode

What Windows 98 SE does to the program's window, seen with a probe (DDWIN, win98helpers `templates/cloud86box/packgfx`) and done here since #796:

- `SetCooperativeLevel` for exclusive mode sizes the window to the screen, unless `DDSCL_NOWINDOWCHANGES` is there, and brings
  it to the front, also one that is hidden and stays so. The window hears `WM_ACTIVATEAPP` then.
- The same request again makes it topmost and activates nothing.
- `SetDisplayMode` sizes it to the new mode, shows a hidden one and makes it topmost.

The messages come in a slightly different order here. `GetMonitorFrequency` gives 80004001h on SE and 60 here,
and `SetDisplayMode` with a refresh rate that the driver does not list 88760078h, here success. DXTEST checks the window.

#### Losing and regaining the screen

On `WM_ACTIVATEAPP FALSE` the primary chain becomes lost even when
the application kept the desktop mode. `TestCooperativeLevel` answers
`DDERR_NOEXCLUSIVEMODE` while away. DirectDraw restores the desktop
mode if it changed it, and minimizes the window unless
`DDSCL_NOWINDOWCHANGES` was requested. On `WM_ACTIVATEAPP TRUE` it
sets the game's mode again when needed, restores the window, holds the
keys again and calls the program's window
procedure, which can restore its surfaces.

The rest follows Windows 98 SE as [FSPROBE](../testing/display.md#leaving-and-regaining-full-screen)
shows it on the Cirrus driver, in the desktop's mode and in a larger one:

- While away, `Restore` of a lost surface answers `DDERR_WRONGMODE`;
  `Flip` and `Lock` keep answering `DDERR_SURFACELOST`. Nothing reaches
  the screen or the DAC, so the desktop keeps its own colours.
- A back buffer is lost whenever its primary is.
- The second Alt+Tab activates the minimized window and sends it
  `SC_RESTORE`. The restored window takes the focus, so keys go to the
  game again. The palette set on the primary goes back into the DAC
  with `Restore`.
- `SetCooperativeLevel(DDSCL_NORMAL)` from exclusive mode takes the
  window out of the topmost band. When the desktop's mode comes back,
  a window that covered the old screen exactly is sized to the
  desktop.
- In normal mode `TestCooperativeLevel` answers `DDERR_WRONGMODE` while
  a primary made in another mode is still there.
- GDI draws on and reads the original page (the GDI surface) whatever
  page a `Flip` shows. A window painted behind a flipping program stays
  off the screen until it flips back (`FlipToGDISurface`). Releasing the
  chain brings that page back too, with our HEL as with a driver's flip, so
  the next primary surface is the page on the screen.

[SCRPROBE](../testing/display.md#who-has-the-screen) adds what happens in
the desktop's own mode:

- Leaving exclusive mode there loses nothing, and neither does
  `SetDisplayMode` to the mode that is set: no mode is set and nothing is
  cleared. GDI's page comes back to the front, also of a chain that was
  flipped, and after a `SetDisplayMode` the window's background is painted
  before the call returns. `Flip` then answers `DDERR_NOEXCLUSIVEMODE`.
- `RestoreDisplayMode` in exclusive mode changes nothing there.
- `SetDisplayMode` puts the pointer in the middle of the screen when it sets a mode, see
  [the pointer and mode changes](../testing/win32.md#the-pointer-and-mode-changes).
- The mouse pointer is never in what a program reads with `Lock`, `Blt`,
  `BltFast` or `GetDC` and leaves nothing in what it draws. A pointer
  that software draws is taken off the area for as long as the call, the
  lock or the DC lasts (`W98RW_DispPointerOff`, `W98RW_DispPointerOn`).

[LOSTPROBE](../testing/display.md#lost-surfaces-and-restore) adds what
happens to the surfaces themselves (Cirrus driver, 4 MiB, SE against
win98rw on VBE):

- Away, in the game's own mode or in the desktop's, the primary, its back
  buffer and every offscreen surface in video memory are lost; system
  memory surfaces are not and keep their bytes. `Lock`, `GetDC`, `Blt`
  (either way), `BltFast` and a colour fill answer `DDERR_SURFACELOST`;
  `GetSurfaceDesc` succeeds. `Restore` and `RestoreAllSurfaces` answer
  `DDERR_WRONGMODE` until the program is active again.
- After the return the surfaces stay lost until restored. `Restore` of
  the primary brings its back buffers back with it.
- `RestoreAllSurfaces` goes through the surfaces in the order they were
  made and stops at the first that cannot be restored (made in another
  mode): its error is the result and the later surfaces stay lost.
- Neither a new nor a restored surface in video memory is cleared: it
  holds whatever bytes were there, often an older surface's. A mode
  change clears only the visible page (VBE mode numbers with bit 15),
  so the primary comes back black. The program has to redraw.
- `GetAvailableVidMem` and `dwVidMemTotal` count the heap, not the card:
  with nothing allocated the total equals the free bytes, and both
  change with the mode. Every byte comes back when the surfaces are
  released, when a DirectDraw object is released before its surfaces
  (they stay usable, not lost), and when a process ends without
  releasing anything, whether it had set a mode of its own or not.

Known differences: the focus and active window are global in win98rw,
not per thread. SE parks a minimized window at 3000,3000 and leaves it
topmost; win98rw keeps its rectangle and drops the topmost style. SE
sends the game's window `WM_ACTIVATEAPP FALSE` twice on Alt+Tab away,
win98rw once. The first Alt+Tab after the return does nothing on SE and
leaves here; a window of a process that ends gets one from win98rw and
none on SE. When another program's window comes to the front by
itself, SE goes on holding Alt+Tab and Ctrl+Esc; win98rw lets them go,
also when the process that held them ends. Alt+Esc does nothing here and
goes to the next window on SE. The taskbar's differences are in
[the shell's tests](../testing/shell.md#the-taskbar-and-full-screen-windows).

## Surfaces and memory

- The primary is the visible page. With exclusive mode and a VBE mode the
  back buffers of a flip chain go to video memory after it and `Flip`
  moves the display start (the chip driver's registers, or 4F07h). An
  exclusive program takes the display in the desktop's own mode too, so
  its chain is in video memory there as well. The flip reaches the
  screen at the next vertical retrace; see [page flips](#page-flips).
  Without 4F07h (mode 13h, some BIOSes) the back buffers are in system
  memory and `Flip` copies. A chain is all video or all system memory.
  A chain has up to 31 back buffers (GTA asks for 7) as far as memory
  goes.
- With an installed display HAL that advertises flipping, a 32-bit
  `Flip` callback and a linear heap, try the [whole primary chain](../cleanroom/ati-base.md#primary-flipping-chains)
  in one `CreateSurface`. Keep the existing desktop page. The driver
  can allocate the backs or return a matching pitch for each page
  and leave the addresses to DirectDraw. For automatic placement
  a shortage sends the entire chain to the copy path. Explicit video
  memory and hardware-only requests fail if the pages do not fit.
  Call `Flip` with the old addresses. Exchange allocations only on
  success. `FlipToGDISurface` can select the original desktop page
  anywhere in the ring. Give it back before releasing the pages.
- Offscreen surfaces go to video memory when there is room or system
  memory otherwise; `DDSCAPS_SYSTEMMEMORY` and `DDSCAPS_VIDEOMEMORY` are
  honoured. The heap (the driver's, or the video memory after the
  visible page) is managed as on [Windows 98 SE](#video-memory-heap):
  best fit, 4-byte blocks, as many surfaces as fit, reset on every mode
  change. After a driver mode change DirectDraw asks the driver for the
  new mode's heap.
- A mode change makes the primary and every video memory surface lost
  (`DDERR_SURFACELOST`). `Restore` gives them new memory, but only in
  the display mode (size and depth) they were made in; any other mode
  gives `DDERR_WRONGMODE`, as for the primary. The new memory is not
  cleared ([lost surfaces](#threads-alt-tab-and-lost-surfaces)).
  [System memory surfaces survive](../cleanroom/ati-base.md#desktop-changes-with-directdraw-loaded).

### What the driver's caps rule out

Windows 98 SE, seen with `VMPROBE /C` on the S3 Trio64V2/DX, the GD5429 and the
Rage Pro ([results](../testing/s3.md#what-the-drivers-caps-rule-out-e02)).
A surface that asks for system memory passes. For the others, in this order
and before the pixel format, a missing nonlocal heap or the free memory count:

1. Wider than the screen in its current mode: `DDERR_INVALIDPARAMS`, with or
   without a location, unless the driver has `DDCAPS2_WIDESURFACES`. An
   emulation-only object has no driver, so the limit always holds there.
2. `TEXTURE` in video memory without `DDSCAPS_TEXTURE` in the driver's surface
   caps: `DDERR_NOTEXTUREHW`. `MIPMAP` without `DDSCAPS_MIPMAP`:
   `DDERR_NOMIPMAPHW` (Mystique). `ZBUFFER` without `DDSCAPS_ZBUFFER`:
   `DDERR_NOZBUFFERHW`. With hardware-only creation a location is not needed.

Heights have no such limit. `driver_takes` in `surface.c` does this. The HEL and our
own chip drivers have all of these caps. The [software HAL](d3d.md) keeps textures and
depth buffers "in video memory". D3D8, D3D9 and the Direct3D Retained Mode windows ask for
targets in system memory by name, as our renderer reads what it drew.

### What no driver changes

Refused with any driver and in any location, before the width:

- `DDERR_INVALIDCAPS`: `TEXTURE` with `OFFSCREENPLAIN`, `OVERLAY` or `WRITEONLY`; `MIPMAP` without
  `TEXTURE`; `TEXTURE` with `COMPLEX` alone (no `MIPMAP`, `FLIP` or cube map).
- `DDERR_INVALIDPARAMS`: `MIPMAP` with a side that is not a power of two; `TEXTURE` with `ZBUFFER` in a
  format that is not a depth format; a DXTn texture whose sides are not multiples of 4.

So are caps that name a place in a flipping chain, all `DDERR_INVALIDCAPS` (`role_allowed` in `surface.c`;
seen on SE with the Rage 128's driver, 26 December 2026):

- `COMPLEX` without `FLIP`, `MIPMAP` or a cube map, for a primary too; `VISIBLE`; `PRIMARYSURFACE` with
  `OFFSCREENPLAIN`; `FRONTBUFFER` with `BACKBUFFER`.
- `FRONTBUFFER` or `BACKBUFFER` through `IDirectDraw2`, 4 and 7. The first `IDirectDraw` makes such a surface
  alone, without a chain: ATI's [OpenGL driver](../cleanroom/opengl.md) draws a full-screen window's frames there.
- `BACKBUFFER` with `PRIMARYSURFACE`, `OFFSCREENPLAIN`, `OVERLAY`, `PALETTE`, `ZBUFFER` or `FLIP`.

Two things differ from SE. In exclusive mode SE's `AddAttachedSurface` lets a plain surface in video memory join
the primary's chain, and `Flip` works with it; ours is `DDERR_CANNOTATTACHSURFACE`, as SE's is for system memory.
`BACKBUFFER` with `TEXTURE` and without a location goes to system memory on SE.

A mip chain without `DDSD_MIPMAPCOUNT` stops at the first level that has a side of 1: 32×16 gives 5 levels,
64×1 only one. It goes down to 1×1 only when `IDirectDraw7` makes it on a driver with DirectX 7's callbacks
(`CreateSurfaceEx` in `GUID_Miscellaneous2Callbacks`: BASE has it, ATIR3 does not, `VMPROBE /L`). The built-in
drivers go down to 1×1 for `IDirectDraw7` too. `MIPMAP` always comes back with `DDSD_MIPMAPCOUNT`, 1 for a single level.

### Cube maps and the palettes of levels

Measured on SE with `DDRULES.EXE` (`tools/ddrules`), whose log win98rw repeats. Only `IDirectDraw7` makes
a cube map: `DDSCAPS2_CUBEMAP` with one face or more.

- The surface that comes back is the first face named, in the order of the flags. The other faces are attached to
  it from the last (`NEGATIVEZ`) to the first, then its own levels. Each face has its own chain of levels.
- `GetAttachedSurface` of `IDirectDrawSurface7` finds a face by its flag and a level under
  the first face by `DDSCAPS2_MIPMAPSUBLEVEL`.
- `DDERR_INVALIDPARAMS`: no face, sides that differ or are no power of two, an older interface.
  `DDERR_INVALIDCAPS`: a face without `CUBEMAP`, no `TEXTURE`. `DDERR_DDSCAPSCOMPLEXREQUIRED`: no `COMPLEX`.
- They are in system memory. In video memory they are `DDERR_UNSUPPORTED`, as on SE with a driver
  that has none: no driver is asked for one yet. The software rasterizer [draws them](d3d.md#cube-maps).

`SetPalette` on a mipmap level is `DDERR_NOTONMIPMAPSUBLEVEL`, but only through `IDirectDrawSurface7`; the older
interfaces give the level a palette of its own.

### Kinds and formats

Also from `VMPROBE /C` on the S3 and the GD5429 ([results](../testing/s3.md#kinds-and-formats-of-surfaces-overlays)):

- An RGB format other than the screen's needs the driver's word in video memory: `CanCreateSurface` with
  `bIsDifferentPixelFormat`. S3MM.DRV refuses, CIRRUSMM.DRV has no such function, and both
  give `DDERR_INVALIDPIXELFORMAT`. Without a location the surface goes to system memory. Textures and depth
  buffers have their own checks.
- `3DDEVICE` alone and a request without a kind take only the screen's format, in system memory too. The ATI
  drivers accept others in video memory.
- Plain surfaces, `3DDEVICE` ones and those without a kind try video memory first when no location is
  given. The caps of a surface without a kind stay without one.
- An overlay without `DDCAPS_OVERLAY` in the driver's caps is `DDERR_NOOVERLAYHW` in any location, after the width.

### FourCC textures in system memory

Windows 98 SE makes textures of YUY2, UYVY and DXT1 to DXT5 in system memory with any driver and with
none ([measurements](../cleanroom/ati-base.md#fourcc-textures-in-system-memory)). `tex_fourcc` in
`surface.c` decides, `dxt.c` is the codec, `dxtblt.c` the copies.

- The format must have `DDPF_FOURCC` alone. Without a location the driver is asked first and system memory
  follows its refusal. Other kinds of surface in system memory are `DDERR_INVALIDPIXELFORMAT`, a
  hardware-only object gives `DDERR_NOTEXTUREHW`.
- YUY2 and UYVY take any size and have a pitch rounded up to 8 bytes. DXTn has no pitch: `GetSurfaceDesc`
  and `Lock` give `DDSD_LINEARSIZE` with 8 bytes (DXT1) or 16 bytes per 4×4 block. Mipmaps below the top
  level round up to whole blocks. `dwYUVBitCount` is reported as the program gave it.
- `IDirectDraw7::CreateSurface` takes the program's own memory (`DDSD_LPSURFACE`) for system memory
  surfaces: with `DDSD_LINEARSIZE` for DXTn, `DDSD_PITCH` for RGB, `DDERR_UNSUPPORTED` for YUY2 and UYVY.
  `SetSurfaceDesc` replaces the memory of all of them, but not their layout.
- `Blt` and `BltFast` convert between DXTn and RGB of 16, 24 and 32 bits in both directions, from
  palettized 8 bits, and among the DXTn formats, with any rectangles, stretching and mirroring. A copy of
  whole blocks between equal formats moves the bytes. DXT2 and DXT4 hold premultiplied colours: they convert
  only to each other, to DXT1 and to RGB without alpha. IDirect3DDevice7::Load uses the same conversions.
- YUY2 and UYVY copy only to their own format and only as a whole within system memory.
- Colour keys on DXTn, fills and `BLACKNESS` are `DDERR_UNSUPPORTED`, `GetDC` is `DDERR_INVALIDPIXELFORMAT`.
- The [software Direct3D devices](d3d.md) do not draw with these textures, as on SE.

Different from Windows 98 SE on purpose:

- SE decodes the alpha steps of DXT4 and DXT5 in the reverse order, and gives DXT2 to DXT5 blocks with
  `color_0 <= color_1` three colours and a transparent one. Ours follows the DirectX SDK, as the files and the hardware do.
- `Lock` with a rectangle on a DXTn surface gives the address of the rectangle's first block. SE's address
  is the top row times the size of the whole surface, usually outside it.
- The compressor is our own, so its blocks differ from SE's. `dxttest` limits its error.
- `Blt` between DXTn and RGB also accepts a clip list of several rectangles and `DDBLTFX_NOTEARING`, which SE
  refuses with `DDERR_UNSUPPORTED`. An unattached palette on an 8-bit source is `DDERR_NOPALETTEATTACHED`; SE crashes.
- After a creation with the program's memory SE reports a linear size of -1; ours reports the size.

## Video memory heap

`VMPROBE.EXE` (tools/vmprobe) compared the heap with Windows 98 SE on
CIRRUSMM in QEMU (`-vga cirrus`, 4 MiB, 640×480×8 exclusive mode):

- Blocks are the surface's rows (pitch × height) rounded to 4 bytes and
  start on 4 bytes: 33×7 costs 252 bytes and a 1×1 surface goes right
  after it. Release gives every byte back and joins neighbours.
- Placement is best fit: the smallest free block that holds the request.
  A 64×32 request goes into a 64×64 hole rather than a larger joined
  block at a lower address. Among equals the block that has been free the
  longest wins. What is left of a cut block, and a block joined with a
  free neighbour, count as free from that moment.
- A block that would leave less than 16 bytes is given whole: 244 bytes
  in a hole of 256 take all 256, 240 bytes leave 16.
- Video memory fills to the last block (922 surfaces of 64×64 on SE).
  Then explicit video requests give `DDERR_OUTOFVIDEOMEMORY` and requests
  without a location go to system memory. Two holes that are not
  neighbours do not hold a request larger than either.
- After `SetDisplayMode` the driver reports a new heap for the mode.
  Surfaces made in another mode, the same depth included, stay lost:
  `Restore` gives `DDERR_WRONGMODE` until that mode comes back, then
  puts them back in video memory.

win98rw used to keep at most 64 blocks (the 64th surface took the rest
of the heap), place first fit on 64-byte blocks, keep the 640×480 heap
description after a driver mode change (no video memory at 800×600)
and restore a surface of another mode into system memory. All four now
follow SE. CIRRUSMM's heap also starts where SE's does since the VDD
[reserves its 4-plane area](../testing/gd5429.md#vflatd-banked-vbe-lost-surfaces-and-the-return-to-8-bpp-e05) (#513),
and a driver's [other heaps](../cleanroom/ddhal.md#several-heaps) count too. DXTEST checks the heap at 640×480×8
("video memory heap"). VMPROBE logs to `C:\VMPROBE.LOG` from the
StartUp folder, or to the debug port with `/T`.

These rules are for linear heaps. In a [rectangular heap](../cleanroom/ddhal.md#rectangular-heaps) (S3) surfaces lie side by
side with the pitch of the screen. `VMPROBE /R` logs the places there and `VMPROBE /N` checks that
no access changes the pixels of a [neighbour](../testing/s3.md#narrow-surfaces-side-by-side-e02).

A driver may also report a [nonlocal heap](../cleanroom/gart.md#7-directdraw-nonlocal-heaps).
DirectDraw reserves it through the chipset miniport and commits pages for
surfaces requested with `DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM`.
Without a reservation it clears the nonlocal caps and returns
`DDERR_NONONLOCALVIDMEM` for an otherwise valid nonlocal request.
[HALTEST /N and NLPROBE](../testing/gart.md) distinguish the simulated
heap from one supplied by an installed driver.

Placement with a nonlocal heap follows SE on Rage Pro AGP
(`NLPROBE /B` and `VMPROBE /A`, 8 and 16 bpp, 86Box 440BX):

| Request | SE and win98rw |
|---|---|
| `TEXTURE`, `TEXTURE \| VIDEOMEMORY`, BASE | nonlocal first, even with local memory free; local when the nonlocal heap is full |
| The same, ATIR3 | local first; nonlocal when local memory is full |
| `TEXTURE \| VIDEOMEMORY \| LOCALVIDMEM` | local only |
| `OFFSCREENPLAIN`, with or without `VIDEOMEMORY` | local; never nonlocal unless `NONLOCALVIDMEM` is named |
| plain surface with local memory full | system memory without a location, `DDERR_OUTOFVIDEOMEMORY` with `VIDEOMEMORY` |

The driver's heap descriptions did not decide this: BASE lists the local
heap with caps 0 and the nonlocal heap with caps 214h, so both accept
textures, and ATIR3's are the same but for the nonlocal caps (614h). Nor do the drivers' caps bits. ATIR3's order is the one the SDK
documents. win98rw uses BASE's order for a driver with DirectX 7's
callbacks (`CreateSurfaceEx`): inferred from these two drivers only.
A mipmap chain goes to one kind of memory as a whole. Textures that the runtime keeps in system memory
(managed textures, the software Direct3D HAL) stay there. With no
nonlocal heap, placement is unchanged. HALTEST /N checks
all rows but BASE's on `W16AGP.DRV`, which has no DirectX 7 callbacks.

The nonlocal heap is managed [as SE does](../cleanroom/gart.md#7-directdraw-nonlocal-heaps): like a linear local one.

The blit caps for each direction (`dwSVBCaps`, `dwVSBCaps`, `dwSSBCaps`
and their ROP masks) are the driver's when a driver HAL is active, as on
SE (BASE: SVB `DDCAPS_BLT` only, VSB and SSB none). win98rw used to
report the HEL's caps for all three. Copies in every direction between
system, local and nonlocal memory read back correctly on both systems,
because the runtime emulates what the driver does not list.

What the driver does list goes to it: with `DDCAPS_CANBLTSYSMEM` a copy
from system to video memory that `dwSVBCaps`, `dwSVBCKeyCaps` and `dwSVBRops`
allow is the driver's Blt. This matters for more than speed: BASE keeps
some textures in 4x4 tiles, and only its own Blt or Lock puts the texels in
the right order (Unreal's walls were scrambled when the CPU wrote them). For the
same reason the HEL reaches video memory only between the driver's Lock
and Unlock. That Lock also waits for triangles still being drawn, which
`GetBltStatus` does not count (figures showed through Rock Raiders' mission
window).

The driver sees `dwCaps2` to `dwCaps4` in `lpSurfMore->ddsCapsEx`. BASE copies
into a `DDSCAPS2_HINTSTATIC` texture by bus master, four times as fast: 40
copies of 256x256x16 take 60 ms instead of 250 on both systems.

### Chains, mipmaps, lost surfaces and late releases

`VMPROBE /L` (and `/L /D` for 16 bpp) makes and releases every kind of surface in
random order, then releases surfaces late: lost ones in their own mode and in another,
after a flip, while locked, through a second interface, with a depth buffer attached,
after exclusive mode and after the DirectDraw object. Its 3,870 lines
(address, pitch and free bytes after each step) are the same on SE and win98rw with
BASE and with ATIR3 on Rage Pro PCI (86Box) and with CIRRUSMM (QEMU). SE's rules:

- An offscreen flipping chain or a mipmap chain is one `CreateSurface` with the whole
  list for the driver ([what the ATI drivers take](../cleanroom/ati-base.md#driver-placement-of-offscreen-surfaces)).
  If the driver declines, DirectDraw places each surface.
- Without a location chains, mipmaps, 3D targets and textures of any kind go to a driver's
  video memory if the whole chain fits, else to system memory. Managed textures and
  those of the software Direct3D HAL stay in system memory.
- A surface without a kind reaches the driver without `OFFSCREENPLAIN`. If DirectDraw
  places it, the pitch is a multiple of the driver's `dwOffscreenAlign`, on a
  driver with rectangular heaps (S3MM.DRV) of 8. The same holds for `3DDEVICE` alone.
- The video memory of a lost surface is free at once: when an object enters exclusive mode
  and on Alt+Tab away, also when the display mode stays. Returning to the desktop's own mode
  loses nothing.
- `AddAttachedSurface` holds a reference on the interface it was given.
- A `ZBUFFER` request without a depth is `DDERR_INVALIDPARAMS` from `IDirectDraw` and `IDirectDraw2`.

Drivers also read the runtime's own structures: the flags of the global object and
the attach lists of surfaces. win98rw keeps them [as SE does](../cleanroom/d3dhal.md#attached-surfaces)
(`dd_tell_driver` in `ddraw.c`, `att_sync` in `surface.c`).

`VMPROBE /C` differs only in YUY2 requests with a wrong bit count, whose short pitches are
[not copied](../cleanroom/ati-base.md#fourcc-codes-that-the-driver-does-not-list).

The same probe on the [S3](../testing/s3.md#random-load-chains-and-late-releases) and on the
[Rage Pro AGP](../testing/gart.md#the-nonlocal-heap-under-random-load-a08) with both ATI drivers gives SE's lines too, and
`VMPROBE /A` does it for the nonlocal heap.

## Blitters

Chosen once at load (`blt_init`) from CPUID:

| CPU | copy | fill | colour key |
|---|---|---|---|
| 486 (and anything without CPUID) | `rep movsd` of whole doublewords, or between the two ends of a row; under 16 bytes a doubleword loop | `rep stosd`, under 32 bytes a loop | C, 4 pixels per test in 8 bpp |
| Pentium (x87) | `fild`/`fistp` qword from 64 bytes a row | as the 486 | C |
| MMX (Pentium MMX, Crusoe, Pentium II/III, M) | `movq` | `movq` | system memory: `pcmpeqb/w/d` merge; video memory: 32 bytes per test, see below |
| SSE (Pentium III, Pentium M; only the Pentium II build), into video memory | `prefetchnta` + `movntq`, `sfence` | `movntq` | as MMX |

Each of these takes a whole rectangle, because most of what games copy is
small: 64x64 tiles, 32x32 and 13x17 sprites, columns two pixels wide. A row
is its first bytes in one unaligned move, the aligned middle, and its last
bytes in one more, which may overlap the middle, so no single bytes are
looped over and no `rep` starts for a few of them; `emms` runs once. Rows
that overlap their own source go through `memmove` instead.

Writes to video memory use write-only loops (no read-modify-write over the
bus). With SSE they use the SSE additions on MMX registers, which need no
operating system support for the XMM state: non-temporal stores that leave the cache alone and reach the
bus as whole lines. Destinations in system memory keep the MMX loops (the
program reads them again soon, so they should stay in the cache).

Keyed copies into video memory with MMX take the whole rectangle in one
call and test 32 source bytes at a time: four `pcmpeq` results packed by
`packsswb` into one 32-bit word, which is 0 only when no pixel is the key
and -1 only when all are (a word of two different bytes packs to neither).
No key: four `movq` stores; all key: nothing; mixed: the same test for
each quadword of the 32 bytes, and pixel by pixel only where both kinds
share one. A sprite's inside and its transparent border are mostly
whole blocks, so it costs about two instructions per 16-bit pixel and
the frame buffer is never read; the right edge past the last whole block
is a separate scalar pass. In system memory MMX merges eight bytes at a
time across all rows with one `emms` per rectangle and ends a row with its
last eight bytes, since merging a pixel twice changes nothing.

There is no run-time code generation (Crusoe). `W98RW_DDCPU=486`,
`pentium` or `mmx` forces the slower paths for tests. The speed of the
SSE stores counts only on the laptops (docs/TESTING.md).

24 bpp surfaces fill with three-byte stores (one `rep stosd` run when the
three bytes are equal), copy as bytes like the other depths, and use the
per-pixel loop for colour keys.

Full-width fills and copies between two surfaces, plain or with a source
key, with no row padding run as one block. Downward scrolling copies disjoint rows from bottom to top
using the selected CPU loop.

On a hosted desktop, a single source key between XRGB8888 offscreen
system surfaces follows the [SE comparison rules](../cleanroom/ati-base.md#reproducing-the-comparison).
Plain copies of the whole source can reuse its previous mask for the
same masked key. [Partial copies and overlaps](../cleanroom/ati-base.md#partial-copies-and-overlap),
mirrors and stretches use the currently selected formats.
The surface format itself stays unchanged. Destination keys, ranges,
video surfaces and WHITENESS still use the format mask.

An unclipped 2x stretch without keys or mirroring expands an 8 or
16 bpp source row directly into two destination rows. MMX duplicates
eight indices or four 16-bit pixels at once. The scalar loop handles
remaining pixels and CPUs without MMX. Neither path reads back the
destination.

Other stretches look their source columns up in a table made once for up
to 1024 destination columns (`stretch_columns`). Where an 8 or 16 bpp
picture grows, MMX takes eight destination bytes at a time: they come from
eight source bytes in the same order, each pixel as many places further
left as pixels were repeated before it, so the loop shifts the source one
pixel at a time and masks out what belongs to each shift. A source row
that fills several rows, or is drawn with a single key, is stretched in
memory once and copied from there with the loops above.

Before a software blit touches video memory, the HEL asks the hosted
driver for `DDGBS_ISBLTDONE` on each distinct video surface. A
[previous fill](../cleanroom/ati-base.md#software-copies-after-a-hardware-fill)
can still be in progress when its Blt returns. Retry a busy reply for
up to one second, then return `DDERR_WASSTILLDRAWING` without touching
pixels. Copies entirely in system memory skip this check.

### Hardware blits and a busy blitter

A display driver's Blt callback may answer `DDERR_WASSTILLDRAWING`
while its previous fill or copy still runs: ATI BASE on the Rage Pro
does so for a copy right after the colour fill of its source, with or
without a source key. With `DDBLT_WAIT` (BltFast: `DDBLTFAST_WAIT`)
DirectDraw calls the driver again for up to one second, as it does for
Lock and Flip; without it the program gets the busy answer. Worms
Armageddon builds every menu panel that way and checks the result, so
its menus stayed black on BASE until the runtime waited (VSPROBE on
86Box; HALTEST's busy blitter check).
A copy from system memory is always waited for, whatever the flags: SE never
gives a busy answer for one, and Unreal stops with "Failed blt" on it.

For a hosted driver the local surface record inherits the
[desktop format](../cleanroom/ati-base.md#desktop-format-and-the-high-bit)
when the pixel formats match. Refresh the flag on Restore. The public
surface description still includes the pixel format. Carry the
[alpha flags](../cleanroom/ati-base.md#alpha-flags-on-blt) on copies
sent to the driver. A constant override requires a valid DDBLTFX.
When the driver advertises no constant depths, clear the requested
constant fields in its callback packet. The HEL implements the
observed sampling rules without advertising alpha blending.

For [depth surfaces](../cleanroom/ati-base.md#depth-surfaces) the
legacy descriptor carries the bit depth. DDSURFACEDESC2 requires
the Z mask. The active HEL lists DDBD_16 and can store 16 or 32 bits
per sample. Round system pitches up to eight bytes. For a depth
advertised by the hosted driver, try local video memory first unless
the application requires system memory. Pass DDSD_ZBUFFERBITDEPTH
to the driver and retain the full format in the surface global.
Use its pitch and send depth fills to a HAL with DDCAPS_BLTDEPTHFILL.

The HEL advertises integer and arbitrary scaling on each axis. An
explicit request for [arithmetic vertical stretching](../cleanroom/ati-base.md#stretch-effects)
returns `DDERR_NOSTRETCHHW` without changing the destination.
The hosted HAL supplies its own directional effect masks.

Other stretches use [integer sampling](../cleanroom/ati-base.md#software-stretch-sampling)
with separate rounding for rows, columns, mirrors and keyed copies.
A [video source](../cleanroom/ati-base.md#sampling-from-video-memory)
uses the keyed rounding rule even on a plain copy, except for the
row choice when the width doubles. With [alpha flags](../cleanroom/ati-base.md#alpha-flags-and-software-stretching)
the HEL uses ordinary rounding on both kinds of memory. Combining
alpha and a key selects leading edges, as does DDBLT_DDFX even with
no mirror.
The HEL reuses the column indices across rows in strips of up to
256 pixels. Each strip keeps the origin of its visible rectangle.
The built-in driver supports mirroring, source and destination
colour keys and both together at every depth. `DDCKEY_COLORSPACE`
and blit overrides use inclusive ranges of packed pixel values or
palette indices. The HEL handles ranges for the built-in driver.
Simple clipped copies and fills go to the driver one rectangle at a
time. For [clipped stretches](../cleanroom/ati-base.md#clipped-stretches)
and mirrors the HEL projects both edges of each visible rectangle
onto the original source before sampling. Overlapping pieces share
one snapshot of the source.

### Colour keys

With a hosted HAL or `DDCREATE_EMULATIONONLY`, the HEL reports and
accepts a single source colour. This includes copies between system
and video memory. CreateSurface and SetColorKey check the surface's
actual placement. A rejected range leaves the
[previous key](../cleanroom/ati-base.md#stored-keys-after-an-error)
intact. An inline range on a single-colour path uses its low value.

Blt rejects a missing stored key or a request for both the stored
key and its override on one side with `DDERR_INVALIDPARAMS`.
An unsupported destination override takes priority and returns
`DDERR_NOCOLORKEYHW`. BltFast also requires a key when one flag
is set. With both flags SE copies without a key if either surface
is in system memory and returns `DDERR_UNSUPPORTED` between video
surfaces. The built-in HEL still combines two stored keys when
at least one is a range.

For two video surfaces, DDRAW passes supported keys to the hosted
driver as overrides. On the [SE palette ramp](../cleanroom/ati-base.md#destination-key-palette-ramp)
Blt checks for a destination key on the destination but uses the
last destination value on the source. BltFast uses the destination's
own value. This distinction applies to the HAL packet only.

No game logged so far needs a destination key. The
[game logs](ddraw-games.md) cover 13 programs on win98rw, several
also on Windows 98 SE, among them Dungeon Keeper, Worms Armageddon, Diablo,
MechWarrior 2, both Need for Speed games, Carmageddon, X-COM and
Half-Life. None of them asked for a destination key in Blt, BltFast,
SetColorKey or CreateSurface. None combined two keys, used a
`DDCKEY_COLORSPACE` range or keyed an overlay. Only source keys
appeared: SetColorKey(SRCBLT) and BltFast with `SRCCOLORKEY`. The
destination and combined paths above are therefore checked only by
the probes in [ati-base.md](../cleanroom/ati-base.md#blt-and-bltfast-key-combinations)
and by DXTEST. When a program that uses them is found, log it the
same way and compare it with SE.

## Against Windows 98

DXTEST runs on the reference image as well (it writes `DXTEST.LOG` there;
on Windows it logs every difference and goes on). Observed there and
followed here: `SetCooperativeLevel` accepts `DDSCL_NORMAL` together with
`DDSCL_FULLSCREEN` (taken as normal) or with `DDSCL_EXCLUSIVE` (taken as
exclusive); an object that is exclusive keeps its window, so
`DDSCL_EXCLUSIVE` with another window is `DDERR_HWNDALREADYSET` whether or
not it has surfaces, palettes or clippers and even when the first window
is gone, while `DDSCL_NORMAL` with any window is taken and frees the
object for a new exclusive window (the refused call leaves the mode and
the window as they were); a second primary surface on the same object is
`DDERR_PRIMARYSURFACEALREADYEXISTS`. Windows 98's own Cirrus Logic driver
has 5-5-5 at 640x480x16, ours 5-6-5.

Surface descriptors never report `DDSD_LPSURFACE` on Windows 98 SE
(LOCKPROBE, B06): `GetSurfaceDesc` gives `lpSurface` NULL, and `Lock`
gives the address without the flag in `dwFlags`, for the primary
(DirectDraw and DirectDraw2), system memory surfaces (DirectDraw and
DirectDraw7) and surfaces on the caller's memory, whether that memory
came from `SetSurfaceDesc` or from `CreateSurface` with
`DDSD_LPSURFACE`. The DXLOG runs of Half-Life (`100fh` on SE, `180fh`
here until 18 December 2026) and of 3DMark2000's textures and back
buffer on the Rage Pro HAL agree. win98rw follows this since B06
(DXTEST checks the helper `Lock`, the DirectDraw2 primary and a
caller's memory surface).

Speed, the same QEMU profile for both (Pentium III, 64 MB,
`-icount shift=1`, so a "second" is 500 million instructions;
`-vga cirrus`, 640x480x16, DXTEST timing with `QueryPerformanceCounter`,
measured 2 December 2026). Windows 98 uses its Cirrus Logic driver, win98rw
its chip driver ([hal.md](hal.md)), then the HEL alone:

| per second | Windows 98 | win98rw | win98rw HEL | win98rw HEL, MMX loops |
|---|---|---|---|---|
| copies of the screen, system to video memory | 1,070 | 2,453 | 2,456 | 2,153 |
| colour fills of the screen | 287,140 | 255,156 | 3,256 | |
| 32x32 keyed sprites, system to video memory | 167,333 | 180,000 | 189,000 | 180,000 |
| flips | 342,713 | 2,470 | 2,470 | |
| copies of the screen inside video memory | 514,143 | 334,116 | 2,460 | |
| 32x32 keyed sprites inside video memory | 631,000 | 497,333 | 189,000 | |

The Pentium MMX profile (`-cpu pentium,mmx=on`, 32 MB, `-icount shift=3`,
125 million instructions a "second", the rest as above; the MMX loops):

| per second | Windows 98 | win98rw |
|---|---|---|
| copies of the screen, system to video memory | 264 | 534 |
| colour fills of the screen | 71,103 | 63,770 |
| 32x32 keyed sprites, system to video memory | 42,192 | 45,000 |
| flips | 85,483 | 543 |
| copies of the screen inside video memory | 128,316 | 83,626 |
| 32x32 keyed sprites inside video memory | 157,666 | 124,333 |
| at 640x480x8: copies, fills, keyed sprites | 530, 71,716, 49,666 | 1,070, 63,713, 64,451 |

Those tables are from 2 December; the calls one by one, measured again on
26 December, are in [the cost of the calls games make](ddraw-games.md#cost-of-the-calls-games-make).

The instruction count is all this shows: QEMU's card and bus take no time
of their own, so a real card's speed (the blitter's own work, reads from
video memory) is not in these numbers; the laptops decide those. Copies
from system memory take less than half the instructions they take on
Windows 98. Calls the chip does cost more instructions than on Windows
98 (fills 12 %, copies inside video memory 54 %, keyed sprites inside
video memory 27 %). Keyed sprites from system memory, which no chip
driver does on either system, are a little faster than on Windows 98
since the block loop above; about a quarter of their instructions is the
work around each call (the lock, the checks, the chip driver). The flip
rows were measured when every flip after the first copied the whole
screen; see [page flips](#page-flips) for the cost since then.

## A display driver without a HAL

Some installed display drivers have no DirectDraw HAL: boxv9x, VBEMP,
`MGA.DRV` on the [Matrox Impression Plus](../testing/drivers.md#matrox-impression-plus).
On Windows 98 SE the default object then gives the answers of a
`DDCREATE_EMULATIONONLY` one. [NOHAL](../testing/display.md#a-driver-without-a-directdraw-hal)
ran on SE with boxv9x on QEMU's `-vga std` (24 December 2026): all 553
lines of the two objects are equal. SE with `MGA.DRV` in 86Box gives
the same answers. win98rw does the same for a hosted
driver without a HAL:

| Question | Before | Windows 98 SE, now win98rw |
|---|---|---|
| Hardware caps (`GetCaps`) | the HEL's | 02000000h, `DDCAPS_NOHARDWARE`, no video memory; 0A000000h if the frame buffer is banked |
| Primary | C200h, in video memory | 8A00h, in system memory (its Lock still gives the screen) |
| A surface in video memory | made, or `DDERR_OUTOFVIDEOMEMORY` | `DDERR_NODIRECTDRAWHW` |
| `DDCREATE_HARDWAREONLY` | `DDERR_NODIRECTDRAWHW` | the same |
| Flip | waits for the retrace, the back buffers turn | copies at once, never refused, the first back buffer stays the first |
| GetDisplayMode after GDI changed the desktop | the new mode | the mode the object started with |

The desktop without a card driver (VBE) is not such a device. Windows 98
has nothing like it, its HEL can put surfaces in video memory and turn
pages, and most games run on it, so its answers stay as they were. Only
a flip that has to copy (320×200, Mode X, back buffers in system memory)
goes to the screen at once, as on SE without a HAL: see
[flips that copy](#flips-that-copy). The
software renderer that stands in for a 3D chip (`W98RW_D3DHAL=1`) keeps
its video memory textures too. A driver whose HAL cannot serve one mode
is asked again after the next change of the desktop.

With boxv9x in QEMU Quake II, Need for Speed II SE, Fallout and
Carmageddon play as before. The time demo of Quake II takes the same
32.9 s with the DDRAW.DLL before and after (`-icount shift=2`, 20.9 fps).

These differences from SE on such a driver are left:

- `WaitForVerticalBlank` and `GetMonitorFrequency` work here; SE returns
  `DDERR_UNSUPPORTED`.
- 320×200 works as any other mode. On SE it is a Mode X mode: without
  `DDSCL_ALLOWMODEX` `SetDisplayMode` fails, and the primary cannot be locked.
- After a mode change SE loses surfaces that were made without a memory
  location. Here they stay, as those in `DDSCAPS_SYSTEMMEMORY` do on both.
- The order of the mode list, and some bits of the HEL's own caps.

## Page flips

What Windows 98 SE answers was measured with
[FLIPPROBE](../testing/display.md#comparing-flip-with-windows-98) in QEMU
(`-vga cirrus`, the inbox Cirrus Logic driver with its HAL, and an
emulation-only object for the case without a HAL):

| Call | SE with the Cirrus HAL | SE emulation only | win98rw |
|---|---|---|---|
| FlipToGDISurface, no primary of this object (also before any cooperative level) | `DDERR_NOTFOUND` | `DDERR_NOTFOUND` | the same |
| FlipToGDISurface, a primary that is no flip chain | `DDERR_NOTFLIPPABLE` | `DDERR_NOTFLIPPABLE` | the same |
| FlipToGDISurface, a flip chain, flipped or not | `DD_OK` | `DD_OK` | the same |
| GetScanLine | `DD_OK` with line 0, or `DDERR_VERTICALBLANKINPROGRESS` | `DDERR_UNSUPPORTED` every time, in the blank too | `DDERR_UNSUPPORTED` without a hosted HAL; a hosted HAL's own answer |
| Flip without `DDFLIP_WAIT` right after a flip | `DDERR_WASSTILLDRAWING` | `DD_OK` (it copies) | `DDERR_WASSTILLDRAWING` when the chain is in video memory |
| 200 such flips in a row | 100 refused | none refused | 133 refused before #493. See the X-COM counts below for the current retry rule. |
| Lock, Blt, GetDC of the new back buffer meanwhile | `DD_OK` | `DD_OK` | `DD_OK` |

The page flip of the HEL (`hel_Flip`) moves the display start at once.
The CRTC takes a new start address at the vertical retrace, so the old
front buffer stays on the screen until then and the flip is pending, as
a Windows 98 display driver reports it. It counts as done once the
status register (3DAh, bit 3) has been seen going from the display
period into the blank after the flip. A program that draws while the
retrace passes leaves nobody to see it, so `hel.c` also works out when it
came. The first flip in a mode that waits for the retrace times two refreshes (about 50 ms, once).
Later each retrace that a wait sees corrects the period, and the next ones are
counted on from it for up to 64 refreshes. A flip is done when a retrace must
have passed since, plus 1/32 of a refresh, and always after a whole refresh. On
the tram ride below the counted time was never off by more than 0.1 ms in
2,767 refreshes. Only cards that do not show the retrace, and QEMU without
`retrace=precise`, still count 20 ms.

Until 26 December 2026 the 20 ms held for every card: a frame that took a
little longer than a refresh lasted 22 ms where Windows 98 SE needs 18 to 21
([Half-Life](../GAMES.md#half-life-against-windows-98-se)). DXTEST flips, waits
a refresh without looking and expects the flip to be done; it needs
`-vga std,retrace=precise` or a real card, and only notes otherwise.
Meanwhile:

- A HAL's `Flip` never sees `DDFLIP_WAIT`, as on SE: DirectDraw asks again itself. With
  the flag ATI's BASE driver waits inside for a part of every frame.
- `Flip` without `DDFLIP_WAIT` fails with `DDERR_WASSTILLDRAWING`; with it,
  it waits for the retrace and then flips. `DDFLIP_NOVSYNC` (DirectX 7)
  flips at once and clears both the pending flip and the one-time refusal.
- The first synchronized `Flip` without `DDFLIP_WAIT` after an accepted
  synchronized flip in the same mode fails
  with `DDERR_WASSTILLDRAWING` even when that flip is long done: frames
  70 ms apart, a `WaitForVerticalBlank`, a `GetFlipStatus` that answers
  `DD_OK` or a `Lock` of the back buffer in between change nothing. The
  refused call looks at the retrace, and the next `Flip` is refused only
  while the flip is still pending. Windows 98 SE's Cirrus Logic driver in
  QEMU answers the same (FLIPPROBE, "70 ms apart"). X-COM therefore sees
  one refusal per frame and flips on its second try, as on SE.
- `GetFlipStatus` answers `DDERR_WASSTILLDRAWING` only while the page
  change is pending. It does not consume the one-time refusal.
- `Lock` and a CPU `Blt` into the page that is still on the screen
  wait for the retrace and then succeed, as on SE, where both return
  `DD_OK`.
- `WaitForVerticalBlank` and `GetVerticalBlankStatus` also observe the
  retrace. A retry after the refusal can succeed once the retrace has
  passed. Changing display modes clears both pieces of state.

QEMU's VGA turns the retrace bit over on every read, so the share of
refused flips in a row depends on how many reads a driver makes per
call. Back to back, both systems refuse every second Flip without
`DDFLIP_WAIT` (X-COM: 437 of 875 on SE, 218,159 of 436,319 here). On a
real card the time to the next retrace decides how often the second try
is refused as well.

Before 16 December 2026 an exclusive program that kept the desktop's
mode got its back buffers in system memory, and after the first flip
the page at the start of video memory was taken for system memory, so
every later flip copied the whole screen: 0.93 ms per flip at
640×480×8 on the Pentium MMX profile against 10 µs on SE
([dev-scripts/ddcost](../../dev-scripts/ddcost/README.md)). Now a flip
costs 10.4 µs with the Cirrus chip driver and 25 µs through VBE 4F07h (std VGA).

A hosted driver whose HAL has `Flip` but no `CreateSurface` callback
(`CIRRUSMM.DRV` on the banked GD5429) gets the back buffers of its
primary chain from DirectDraw: they are taken from the driver's heap at
the display pitch and flipped by the driver, as on Windows 98 SE.
Before E05 such a chain fell back to system memory. When the driver's
primary is banked memory behind VFlatD (`BANKEDVRAM` in its PDEVICE),
the device caps include `DDCAPS_BANKSWITCHED`, as on SE
([GD5429 results](../testing/gd5429.md#vflatd-banked-vbe-lost-surfaces-and-the-return-to-8-bpp-e05)).

### Flips that copy

Where the display start cannot be moved (320×200 through mode 13h,
Mode X) or the back buffer is in system memory, `Flip` copies the back
buffer to the screen. On Windows 98 SE without a HAL that copy starts at
once, whatever the flags. win98rw does the same with a driver without a
HAL and on the VBE desktop. With a driver that has a HAL the copy still
waits for the retrace, as many times as `DDFLIP_INTERVAL` asks, because
the driver's own flips on SE do.

X-COM (320×200×8, a chain that copies) on 86Box, 486 DX4 75, GD5429 on
the local bus, VBE desktop, speaker sound off, 25 December 2026. Frames
per second, Windows 95 with its own Cirrus Logic driver for comparison:

| Scene | With the wait | At once | Windows 95 |
|---|---|---|---|
| Globe, standing | 11.7 | 13.6 | 13.4 |
| Globe, turning | 13.2 | 14.9 | 14.5 |
| Battle, standing | 17.6 | 17.8 | 17.2 |
| Battle, the pointer moving | 16.2 | 17.6 | not measured |
| Battle, pointer held at the edge, map scrolled to its end | 17.6 | 22.0 | 20.6 |

The price is tearing: in ten seconds of the turning globe 5 of 156
different pictures showed the old page above the new one, each for one
refresh. With the wait it was none of 133, on Windows 95 none of 147. No
torn picture was found while the battle map scrolled. A program that
used the wait of such a flip as its only clock now runs faster, as it
does on SE without a HAL.

## What our choices are

Where the documentation is silent and the reference image has not been
measured yet, these are our choices (to check against Windows 98 with
DirectX 8.1 and Wine's tests):

- `GetMonitorFrequency` answers 60.
- A palette without `DDPCAPS_ALLOW256` keeps entry 0 black and 255 white.
- System memory pitches are multiples of 4 bytes.

## Direct3D

`DDRAW.DLL` has no 3D code. The first `QueryInterface` for a Direct3D
interface (on the DirectDraw object, or a texture or device GUID on a
surface) loads `D3DIM.DLL` and hands the call to its hooks
(`w32/lib/w98d3d.h`); `D3DIM.DLL` reads surfaces through six private
exports (`W98RW_DDSurfaceLcl`, `W98RW_DDSurfaceStamp`,
`W98RW_DDSurfacePalette`, `W98RW_DDSurfaceLost`,
`W98RW_DDSurfaceManaged`, `W98RW_DDSurfaceChanges`). The stamp changes with
the pixels (Unlock, Blt, ReleaseDC), the colour key and the palette,
including a palette inherited from the top level of a mipmap chain.
Each palette has its own generation. An identical `SetEntries` call or
an update to an unrelated palette leaves the surface stamp alone.
The separate `W98RW_DDSoftwareHAL` export gives device enumeration the
same cached setting as `GetCaps`. See [d3d.md](d3d.md).

For [alpha surfaces and textures](../cleanroom/ati-base.md#alpha-surfaces-and-textures)
reject DDSCAPS_ALPHA and DDSD_ALPHABITDEPTH. DDPF_ALPHA alone describes
packed samples. A plain alpha surface needs an explicit positive
CanCreateSurface response. Use the heap's offscreen alignment when the
driver leaves the allocation to DirectDraw. The HEL lets an application
lock an alpha texture in system memory but rejects drawing on it.

For an ordinary single texture with no requested location, try a
hosted HAL advertising DDSCAPS_TEXTURE, then system memory if the
driver declines. Hardware-only creation disables the fallback. Keep
the software HAL's textures in system memory.

A managed texture (`DDSCAPS2_TEXTUREMANAGE` or `D3DTEXTUREMANAGE`) must
be a texture and must not ask for system or video memory
(`DDERR_INVALIDCAPS` otherwise, as Wine does); it is placed in system
memory. `SetPriority`/`SetLOD` work only on managed textures
(`DDERR_INVALIDPARAMS` otherwise, as on Windows 98) and are read by
Direct3D through `W98RW_DDSurfaceManaged` (a mipmap sublevel answers with its top level's
values).

## Overlays

An overlay surface (`DDSCAPS_OVERLAY`) is shown by the display chip over
the primary: scaled, converted from YUV and only where the primary has
the destination colour key, without changing the primary's pixels. The
front end (`overlay.c`) checks what the program asks and keeps the
overlay's state in the surface (`rcOverlaySrc`, `rcOverlayDest` of its
`DDRAWI_DDRAWSURFACE_LCL`). The driver gets the DDK's `UpdateOverlay`
and `SetOverlayPosition` calls.

- A hosted HAL receives the [whole flipping chain](../cleanroom/ati-base.md#overlay-flipping-chains)
  in one `CreateSurface`. A visible overlay uses the driver's 32-bit
  `Flip` with the current and requested buffers. On a busy reply
  `DDFLIP_WAIT` allows retries for up to one second. A missing or
  unhandled callback uses `UpdateOverlay` with the new front.
  A failed call leaves the previous order intact. With a null target
  all buffers rotate. An explicit target swaps with the front.

- `GetFourCCCodes` lists supported formats in driver order. A hosted
  [display HAL](../cleanroom/ati-base.md#planar-yuv-overlays) gives
  every code of its list, as on Windows 98, without duplicates; the
  built-in drivers give YUY2 and UYVY. A hosted driver with overlays is
  also asked for [codes that it does not
  list](../cleanroom/ati-base.md#fourcc-codes-that-the-driver-does-not-list),
  and a request that names video memory gets its answer. FourCC widths must be even there;
  a display HAL decides itself (S3MM.DRV takes odd ones).
  DirectDraw knows these layouts and stores their bit count: YUY2 and
  UYVY (16, two bytes per pixel), YV12 and IYUV (12) and YVU9 and IF09
  (9). The planar ones are a Y plane of `lPitch` bytes per row, then
  two chroma planes with the pitch and height divided by 2 (by 4 for
  the 9-bit ones; IF09 adds one bit per 4×4 block); `Lock` with a
  rectangle points into the Y plane. A driver buffer must cover all
  planes. Other codes keep the program's bit count and the driver's
  buffer is taken as it is. The HEL does not fill or copy planar YUV
  or unknown codes (`DDERR_UNSUPPORTED`); the driver's `Blt` can.
- A hosted HAL can also place a single offscreen surface in these
  formats. If `CanCreateSurface` explicitly accepts it and
  `CreateSurface` returns `NOTHANDLED` without a buffer, or sets only
  a sufficient pitch, DirectDraw allocates complete rows for all planes in local video memory, for
  a known layout only. The driver must still place an overlay itself.
- Overlays live in video memory. A system-memory request gives
  `DDERR_NOOVERLAYHW`. The front of a flipping chain gets
  `DDSCAPS_FRONTBUFFER`. A hosted driver may take RGB overlays too.
  Without a location a format the driver refuses is `DDERR_NOOVERLAYHW`,
  and a plain FourCC surface `DDERR_INVALIDPIXELFORMAT`; a hardware-only
  object gets the driver's error.
- [FourCC textures](#fourcc-textures-in-system-memory) in system memory
  need no driver.
- On the hosted path the destination must lie on the screen: `UpdateOverlay`
  gives `DDERR_INVALIDRECT`, `SetOverlayPosition` `DDERR_INVALIDPOSITION`.
- `UpdateOverlay` shows over the visible primary only
  (`DDERR_INVALIDSURFACETYPE` otherwise), within the driver's stretch
  limits (`dwMinOverlayStretch`, `dwMaxOverlayStretch`, 1000 = 1:1;
  `DDERR_INVALIDPARAMS` past them).
- `DDOVER_KEYDEST` uses the primary's destination key and
  `DDOVER_KEYSRC` uses the overlay's source key. A missing stored key
  gives `DDERR_INVALIDPARAMS` on the hosted path and `DDERR_NOCOLORKEY`
  on the built-in path. Each side can instead take an explicit key
  from `DDOVERLAYFX`. Selecting both forms on one side is invalid.
  The [display HAL](../cleanroom/ati-base.md#overlay-colour-keys)
  receives both resolved values as overrides in its callback data.
  This leaves the application's stored keys unchanged.
- One overlay is visible at a time (`DDERR_OUTOFCAPS` for a second);
  `Release`, a mode change and the primary going away hide it.
- `SetOverlayPosition`/`GetOverlayPosition` on a hidden overlay give
  `DDERR_OVERLAYNOTVISIBLE`. Z order calls succeed and change nothing.
- After a [desktop depth change](../cleanroom/ati-base.md#overlay-mode-changes)
  a lost surface gives `DDERR_SURFACELOST` for the position and colour
  key calls. A failed position query zeros the coordinates. A failed
  key read leaves its output intact. Packed YUV in video memory can
  be restored at the original display depth. The overlay stays hidden
  until the next show.

Without overlay hardware (the HEL, as on Windows 98) creating one gives
`DDERR_NOOVERLAYHW`. For the tests, `W98RW_DDOVERLAY=soft` gives a
driver without overlays ones drawn by the CPU: each show, move, flip,
Unlock or Blt of the overlay puts back the primary's pixels it covered
and draws it again (BT.601 conversion, nearest-pixel stretching, the
key). What a program draws on the primary under it meanwhile is lost,
so it is only a stand-in for the chips' overlays
([hal.md](hal.md#video-overlays)).

## Not yet

Close the remaining gaps in [Wine's ddraw tests](winetest.md) and reduce
driver call overhead where measurements warrant it. Check primary
flipping on other installed HALs. The [Rage Pro colour](../cleanroom/ati-base.md#gdi-pixel-colours)
and [palette](../cleanroom/ati-base.md#system-and-halftone-palettes)
comparisons provide controls for [2D and game checks](../plan/games.md).
The flip rows in "Against Windows 98" predate the page flip fixes
described under [page flips](#page-flips).

## Tests

`test.img` also runs `DXTEST /T /W` with `W98RW_VIDEO=640x480x16`
to check the windowed primary on a 16-bit desktop. It reads pixels
after stretching an 8-bit image, changing its palette, and presenting
RGB565 with a caller-supplied pitch. The regular 640x480x16 speed
test reports three consecutive 100 ms flip rates alongside the total.
At 640x480x16 DXTEST also checks the [page flip](#page-flips) answers:
a Flip without `DDFLIP_WAIT` right after a flip is refused, accepted
after WaitForVerticalBlank, FlipToGDISurface without a primary or with
a single one, and GetScanLine.

`DXTEST /T` (on `test.img`, three QEMU profiles, once with the CPU's
blitters and once with `W98RW_DDCPU=pentium`): interfaces and reference
counts, cooperative levels, mode list, modes 640x480x8/16, 320x200x8 and
a 32 bpp mode, Lock/Unlock, colour fills, copies, overlapping copies,
missing and cleared colour keys, ranges and overrides, keyed sprites
of widths 1 to 37 at 8/16/32 bpp,
[FourCC textures](#fourcc-textures-in-system-memory), stretching (including 2x widths
1 to 19), copies, fills and growing stretches of every width at every
alignment with the border around them (`t_widths`), mirroring,
clipping with 70 rectangles, GetDC, [the driver's name, cube maps and
palettes of levels](#cube-maps-and-the-palettes-of-levels), windowed indexed and padded RGB565
copies, palette stamps and DAC readback after a mode switch, flip
chains of one and two back buffers, lost surfaces, Alt+Tab to a
window of another thread and back (`WM_ACTIVATEAPP`, the desktop mode,
`DDERR_SURFACELOST`, `TestCooperativeLevel`, minimizing, `Restore`), the
Mode X modes (hidden without `DDSCL_ALLOWMODEX`, the four planes read
back through the graphics controller after Lock, Blt, flip and GetDC),
640x480x24 (fills, copies, keys, GetDC, flips), copies, fills and keyed
copies into video memory at 8, 16 and 32 bpp with unaligned starts,
tails and whole 32-byte blocks,
the desktop and GDI working again, and speed numbers. Without `/T` it
also shows eight seconds of moving sprites at 640x480x16 and prints the
speed lines and the result on the console at the end. On Windows 98 it
writes `DXTEST.LOG` instead.

The `DD2 primary` line measures full and partial `Lock`/`Unlock` pairs
on a 640x480x16 primary in groups of twenty. It separately reports
320x240 to 640x480 blits from system memory. The lock loop excludes
drawing, flipping and sound. See the [game measurements](../BENCH.md#games)
for the difference between lock counts and frame rates.

`OVLTEST /T` (on `video.img`, with `W98RW_DDOVERLAY=soft`): overlay caps
and FourCC codes, the formats and caps that are refused, a YUY2 chain
shown 4 times as large through the primary's key, moved, flipped and
filled, a UYVY overlay with the key in `DDOVERLAYFX`, hiding, one
visible overlay at a time and the errors of each call. It also
switches 16 → 8 → 16 with a visible YUY2 chain, restores the surfaces,
shows the overlay again and reads the result from the primary.
Without overlays it checks
`DDERR_NOOVERLAYHW`.
