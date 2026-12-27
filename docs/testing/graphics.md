# DirectDraw, Direct3D and video

[Manual testing](../TESTING.md) · [What to send](../TESTING.md#what-to-send)

## DirectDraw and Direct3D

`W32RUN DXTEST` checks our `DDRAW.DLL`: interfaces, display modes,
surfaces, `Blt` with colour keys, stretching and clipping, `GetDC`,
palettes, flipping, lost surfaces, and prints blitter speeds. The screen
changes modes several times, then moving sprites show for eight seconds;
expect `DXTEST: PASS`.

For [colour keys](../cleanroom/ati-base.md#stored-keys-after-an-error),
DXTEST checks that a missing key leaves pixels alone and a failed
SetColorKey preserves the previous value. HALTEST checks system to
video copies and compares Blt and BltFast with both test drivers.
W16RECT takes single source and destination keys in the callback.
W16DISP leaves both comparisons to software.

The [software stretch cases](../cleanroom/ati-base.md#software-stretch-sampling)
in DXTEST compare source positions against Windows 98 SE at 8, 16
and 32 bpp. Run `W32RUN DXTEST /T` for the unattended version. This
checks both axes, mirrors, transparency, odd origins and the area
outside the destination. The 16-bit test also reduces a 513-pixel
row to 259 pixels, crossing the column table boundary.

With W16DISP and W16RECT, HALTEST makes GetBltStatus report busy
while a [software copy](../cleanroom/ati-base.md#software-copies-after-a-hardware-fill)
needs a video surface. It checks the number of completion polls for
video sources and destinations, and that a system memory fill skips
the check. It also compares [video source samples](../cleanroom/ati-base.md#sampling-from-video-memory)
on reduction, expansion and a doubled width with fewer rows.

HALTEST compares the [alpha fields](../cleanroom/ati-base.md#alpha-flags-on-blt)
that W16THAL receives. W16RECT advertises an 8-bit constant and
W16DISP lists no constant depths. Check invalid DDBLTFX inputs,
preservation of the caller's values and the HAL's copy of the
flags and constants. The fixture also checks inheritance of the
display format and the explicit format of FourCC surfaces.

For [depth surfaces](../cleanroom/ati-base.md#depth-surfaces) HALTEST
requests a 33×32 Z16 buffer with default placement. W16DISP requires
the old depth field and returns a 128-byte pitch. Its depth fill
must reach W16THAL. W16RECT has no depth support, so the HEL fills
a system surface with a 72-byte pitch. DXTEST repeats the software
case with emulation only. Both tests check the DD7 mask requirement,
32-bit system storage and pixel readback.

DXTEST and HALTEST also check [alpha surfaces](../cleanroom/ati-base.md#alpha-surfaces-and-textures).
W16DISP accepts 2-bit and 8-bit alpha-only offscreen formats and
declines alpha textures. Exercise both the explicit refusal and the
unhandled 4-bit case. Check legacy flag rejection, RGB texture
placement and the contents of an alpha texture after failed drawing.
D3DTEST uses a 32-bit alpha texture without an explicit mask. A
software alpha test must preserve the background on just one half.

DXTEST and the two 8 bpp HALTEST fixtures check the
[HEL palette flags](../cleanroom/ati-base.md#hel-palette-formats)
in DX3, DX5 and DX7 DDCAPS buffers. They query the HEL alone and
alongside the device, then create 2, 4 and 16-entry palettes with
RGB entries and byte indices. Each read must return the original
values. DXTEST also covers reserved black and white and ALLOW256.

On the laptops, check with a full-screen DirectDraw game or DXTEST's
sprites:

- Alt+Tab during the game: the desktop comes back in its own mode and
  colours, the game is a button on the task bar; Alt+Tab or a click on the
  button brings the game back with its picture.
- A game that uses Mode X (320x240 256 colours, many 1995-1997 games ask
  for it): the picture fills the screen, nothing is shifted or doubled.
  `SET W98RW_MODEX=1` forces Mode X where the card also has a VESA mode
  of that size; try both. Mode X is plain VGA and should work on every
  laptop; note any that shows a wrong or rolling picture.
  `SET W98RW_VBEBANK=1` likewise forces the 64 KiB bank window of old
  VBE 1.2 cards on any card ([DOS windows there](gd5429.md#dos-windows)).
- On the Pentium III and Pentium M laptops (VAIO Z505LE, Libretto U100,
  tc1100), with the Pentium II build: `W32RUN DXTEST` prints `SSE blitters` in its first lines and
  speed lines at the end. Run it once more after `SET W98RW_DDCPU=mmx`
  and send both sets of speed lines: the SSE loops (non-temporal stores,
  `maskmovq` for sprites) should be at least as fast as the MMX ones.
  If a program stops with an invalid opcode on one of these laptops, try
  again with `W98RW_DDCPU=mmx` and send the crash line.

Direct3D, each with pixel checks on the software rasterizer:

| Command | Checks | Expect |
|---|---|---|
| `W32RUN D3DTEST` | Direct3D 3–7 ([directx/d3d.md](../directx/d3d.md)) | `D3DTEST: PASS` |
| `W32RUN D3D8TEST` | Direct3D 8 and its vertex shaders ([directx/d3d8.md](../directx/d3d8.md)) | `D3D8TEST: PASS` |
| `W32RUN D3D9TEST` | Direct3D 9 | `D3D9TEST: PASS` |
| `W32RUN GLTEST /T` | [OpenGL](../cleanroom/opengl.md#checks) with `W98RW_DISPLAY=W16DISP.DRV`: formats, contexts, the driver's table; `/T /N` on a display driver without OpenGL | `GLTEST: PASS` |
| `W32RUN GLSOFT /T` | [OpenGL in software](../cleanroom/opengl-software.md#checks), at any depth of the screen | `GLSOFT: 303 checks: PASS` |
| `W32RUN RMTEST` | Direct3D retained mode ([directx/d3drm.md](../directx/d3drm.md)); a turning cube in a window for a few seconds | `RMTEST: PASS` |

Switches for comparing code paths: `SET W98RW_DDCPU=486` (or `pentium`,
`mmx`) and `SET W98RW_D3DSPAN=generic`
([directx/ddraw.md](../directx/ddraw.md), [directx/d3d.md](../directx/d3d.md)).

## Video

`W32RUN AVITEST` checks Video for Windows ([directx/video.md](../directx/video.md))
with the files next to it. It decodes every frame of four videos
(`CVID.AVI` Cinepak, `MSVC.AVI` Microsoft Video 1, `RLE.AVI` Microsoft
RLE, `IV32.AVI` Intel Indeo 3) and compares them with the expected pictures, draws an RLE frame
twice its size and plays the Cinepak video in its window. It converts
each video's sound (IMA ADPCM, Microsoft ADPCM, 8-bit PCM) to 16-bit PCM
with `MSACM32.DLL` and plays the ADPCM sounds through the wave mapper.
Then it plays the videos through MCI: `CVID.AVI` in its window (a 660 Hz
tone), `MSVC.AVI` full screen (880 Hz), `RLE.AVI` (550 Hz), and `RLE.AVI`
again in an MCIWnd window. Last, it decodes the MPEG-1 file `MPEG1.MPG`
through AVIFile and plays it through MCI (1650 Hz). Expect
`AVITEST: PASS` and a `speed:` line with frames per second. To compare
with Windows 98, put `AVITEST.EXE`, `CVID.AVI`, `MSVC.AVI`, `RLE.AVI`
and `IV32.AVI` in a writable directory and run `AVITEST /AVI`. This
requires an Indeo 3 decoder and writes `AVITEST.LOG`. It skips MPEG-1
and leaves the registered MPEG handler alone. `AVITEST /S` only draws videos
in their own size onto the screen, at 8, 16, 24 and 32 bits, and needs only
`CVID.AVI`.

For the full test on Windows 98, also supply `MPEG1.MPG`, `MPEG1.REF`
and `MPGFILE.DLL` alongside the program. Use a disposable copy of the
reference system. Running without `/AVI` calls `DllRegisterServer` in
`MPGFILE.DLL`, which changes the registered MPEG handler.

`W32RUN QZTEST` plays the same videos through DirectShow: the filter
graph from `CoCreateInstance`, `CVID.AVI` in a child window (to the end,
to a stop position, paused with a seek, full screen), the picture checked
by CRC, then `MSVC.AVI` in the graph's own "ActiveMovie Window" and
`RLE.AVI` stopped part way; then, through `AMSTREAM.DLL`, `CVID.AVI`
streamed frame by frame into a DirectDraw surface. Expect `QZTEST: PASS`;
on Windows 98 with DirectX Media it writes `QZTEST.LOG`.
