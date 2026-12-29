# Metafile device contexts, bounds and pictures

What a metafile's DC answers and which records it writes, what
`SetBoundsRect` collects, whose a DC is, and how colours reach
monochrome pictures, as measured on Windows 98 SE. `w32/gdi32/meta.c`,
`obj.c`, `pen.c`, `draw.c`, `draw/blit.inc`, `draw/shapes.inc` and `dib.c`
are written from it.

## Names, conversions and paths

[FORMATS](../../tests/guitest/formats.c) records a rectangle into an
enhanced metafile with an application name and a title. On Windows 98 SE
the recording DC reports `DT_RASDISPLAY` for `TECHNOLOGY`. Its initial
clip box covers the screen and (5,5) is visible, even though it starts
with a one-pixel bitmap. See also [clipping](paths.md).

The probe asks for the WMF size, calls `GetWinMetaFileBits` with
`MM_ANISOTROPIC`, then passes the result and the display DC to
`SetWinMetaFileBits`. Both names and the final empty string survive.
The result distinguishes the original EMF from a recording of just
the drawing commands. The WMF writer in `w32/gdi32/meta.c` stores the
EMF in comment records and the reader checks them before using it.
For a plain WMF the reader records its playback instead.

[GUITEST](../../tests/guitest/drawing.c) also checks a plain WMF
recorder, which reports `DT_METAFILE`, and the pixels of the converted
picture. The [comparison setup](../testing/win32.md#the-clipboard)
describes the standalone run.

Wine's `test_emf_ExtTextOut_on_path` stopped on SE at the call to
`ExtTextOutA` with a count of −1. On win98rw the signed lengths used
in the drawing code must be nonnegative. The ANSI and wide entry points
reject a negative count before reading the string or changing the
recording. GUITEST checks the return values and the bounds after
subsequent drawing. The invalid call stays out of the SE probe.

## How it was measured

Small programs made each call on Windows 98 SE (the QuickInstall image of
the [bench method](../BENCH.md), QEMU, 640x480, 16 bits) and on win98rw,
and printed the answer, the last error, the pixels or the records. What a
later change could break is kept in APIPROBE's groups `records`, `bounds`,
`dclife` and `pics` ([how to run it](../testing/win32.md#less-common-exports)):
SE's lines are in `tools/apiprobe/apiref.h`. The groups draw into
memory only, so their lines hold at every colour depth.

## The DC of a Windows metafile

It has no state. `CreateMetaFile`'s DC writes a record and answers TRUE (1),
also where a DC would give the old value: `SetBkMode`, `SetBkColor`,
`SetTextAlign`, `SetMapMode`, `SaveDC`, `RestoreDC` with any number. The
place for an old point or size is left as it was.
Calls that ask fail: `GetMapMode` 0, `GetBkColor` `CLR_INVALID`,
`GetWindowExtEx`, `GetClipBox`, `GetCurrentObject`, `GetPixel` 0. No last
error is set. `GetDeviceCaps` gives 5 (`DT_METAFILE`) for `TECHNOLOGY` and 0
for the rest. `SelectObject` gives the object selected before.

Paths, Bézier curves, `PolylineTo` and `PolyDraw` do not exist there: 0 and no
record. `CreateCompatibleDC` and `DeleteDC` refuse the DC; only
`CloseMetaFile` ends it. An enhanced metafile's DC can be deleted, and the
recording is then lost.

## Records

- **Windows metafiles.** Objects are written when they are selected, once each;
  a region again when it has changed. A deleted object's number is free
  for the next one. Text stays as it was given. Pictures are DIBs of 24 bits
  unless they have a palette, a pattern brush of a monochrome bitmap is
  `DIBCREATEPATTERNBRUSH`. `SetPixel`, `FillRgn` and the clip calls each have their
  record; a region is a list of bands.
- **Enhanced metafiles.** Pens, brushes and fonts are written when
  something is drawn with them, not when they are selected. Coordinates are
  16 bits where they fit. Text is `EMR_EXTTEXTOUTW` with every step. The right and
  bottom edges of figures are recorded without the pixels that are not
  drawn. The colours of all palettes are in the end record, each once.
- **Conversions.** `GetWinMetaFileBits` starts the WMF with the whole EMF
  in comments ([MS-WMF] `META_ESCAPE_ENHANCED_METAFILE`), `SetWinMetaFileBits`
  puts the WMF into a comment of the EMF (`GDICOMMENT_WINDOWS_METAFILE`), and
  either way back gives the original.
- **Words that mean nothing.** Half a colour in a pen's record and the
  end of a region's hold what was in memory on SE. Ours are 0.

One thing is not copied: with some lines of a top-down DIB, SE plays other rows of a
`SetDIBitsToDevice` than the call draws. Ours draws the same ones ([DIB rows](dib-rows.md)).

## SetBoundsRect

The rectangle is in device units, and a call answers the state before it.
`SaveDC` and `RestoreDC` leave it alone. Rectangles, `PatBlt`, `BitBlt` and
regions add their own box, cut to the clip region. A line one pixel wide adds the
whole surface (or the clip region's box): `LineTo`, `Polyline`, `Arc`, the outline
of `Ellipse`, `RoundRect` and `Polygon`. So does `Rectangle` in a bitmap, but not on the
screen. A wide line adds its points and half the pen on each side, one
pixel less at the right and at the bottom when the pen is 3 or 5 wide. With
`PS_INSIDEFRAME` a rectangle keeps its size, and with no pen a shape adds what the brush
fills.

Not copied: with a wide pen or none, `PolyBezierTo` adds the box of its control points on SE,
ours the curve's; `PatBlt` with a raster operation that wants a source adds its box there though nothing is drawn.

## Whose DC it is

`DeleteDC` of a DC from `GetDC` or `GetWindowDC` answers TRUE and does nothing. `ReleaseDC` puts it
into a cache: the handle is still a DC, `GetObjectType` says so, but it
shows nothing, and the next `GetDC` gives the same handle. Releasing twice gives 0
the second time, 1 for the client DC of a `CS_OWNDC` or `CS_CLASSDC` window. A deleted
memory DC is gone.

## Colours and monochrome pictures

- **Drawing in a colour** (pens, solid brushes, `SetPixel`, DIBs) into
  1 bit: white from R + 2G + B = 508 on, else black. In a 1-bit DIB section white is the lighter of its two colours.
- **BitBlt from a colour bitmap onto a monochrome one**: what has the
  source DC's background colour is white, all else black. Onto a 1-bit DIB section the rule
  above holds instead.
- **The high byte of a colour**, on a surface that is not the 8-bit
  screen's: 01h (`PALETTEINDEX`) is the entry of the DC's palette, entry 0
  when there is none of that number; 10h (`DIBINDEX`) gives the pixel itself; any other
  value counts as RGB. On a monochrome bitmap a palette index of the default palette gives its [low bit](../testing/win32.md#icons-and-pictures).
- **DIBs with masks** are taken as 5:5:5, 5:6:5 (16 bits) and 8:8:8 (32 bits)
  only. `CreateDIBSection`, `SetDIBits`, `SetDIBitsToDevice` and `StretchDIBits` refuse others.
- **Shapes 0 wide or high** draw nothing, not even the outline. `FrameRect`
  of a rectangle 0 wide draws its sides.
- **Raster operations that want a source** without one: `PatBlt` answers TRUE and draws
  nothing, `BitBlt` answers 0. `BitBlt` without need of a source answers 1.
- **A pattern larger than 8x8** follows `SetBrushOrgEx` at once.
- **`ExtCreatePen`** takes `BS_SOLID` brushes only.

Not copied: a brush up to 8x8 keeps the origin of its first selection on SE until `UnrealizeObject`,
ours takes the DC's at each selection; a raster operation on 32 bits computes the
fourth byte there, ours writes 0; colours past `biClrUsed` are read from memory
there; the row that `StretchBlt` doubles onto 1 bit.
