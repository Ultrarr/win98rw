# The outline of a character

What `GetGlyphOutline` with `GGO_NATIVE` gives on Windows 98 SE, and with it `GetPath` for text. The format is that of the Win32 SDK
documentation (`TTPOLYGONHEADER`, `TTPOLYCURVE`). Measured here is which points of the font's contours are told, and in which order, with fonts made for it: contours
that start on and off the curve, with equal points, with one or two points, and empty characters, at many sizes, turned and upright.
`outline_tidy` and `outline_out` of `w32/gdi32/ttf.c` follow it, and [ROTPRB](../testing/display.md) checks characters of its font.

## The points of a contour

- **The start** (`pfxStart`) is the contour's first point when that is on the curve. Otherwise it is the last point, when that is on the curve,
  or else the point halfway between the last and the first.
- **Then all points follow in order.** A line (`TT_PRIM_LINE`) or curve (`TT_PRIM_QSPLINE`) goes on as long as the kind stays the same.
- **The closing line is left out:** when the contour ends with a line back to the start, no point is told for it. A program closes the figure itself, as
  the documentation asks. An E of 12 points has 132 bytes, not 156.
- **A closing curve is told whole:** its last point is the start.
- **Equal points:** a point at the same place as the one before it, after scaling and hinting, is left out, also when the first equals the last. The
  one that is kept counts as on the curve. A contour with a single place is left out altogether.

In a path the points are the same, and the last has `PT_CLOSEFIGURE`.

## A character without an outline

`GetGlyphOutline` of a space gives a box of 0×0 at 0,0 and the size 0 in every format, with the advance in `gmCellIncX`.

## The matrix

`GetGlyphOutline` puts the glyph through the program's `MAT2` M first and then through what the font itself does to it (`lfEscapement`, `lfWidth`, made up italic). Measured with 51
characters and fonts times 17 matrices, in three formats. `turn_by` of `w32/gdi32/ttf.c` follows it.

- **The direction:** x' = eM11·x + eM21·y, y' = eM12·x + eM22·y, y up.
- **Hinting:** both together turn the em's width and its height into two vectors. The glyph is hinted for the larger component of each, as pixels an em across and up with a fraction,
  and the hinted points then go through what is left of the matrix. So a matrix that only makes it twice as large gives the same as a font of twice the size.
- **At exactly 45°**, of the baseline or of the stems, the points lie 1/64 pixel further right. That is so for text drawn with a font at 45° too.
- **`gmCellIncX/Y`** is the hinted advance through the matrix, rounded to 1/64 and then to pixels, a half up. The box, the origin and the points are those of the turned glyph.
- **A matrix that leaves nothing** (no area, or a vector of less than a pixel) gives an upright glyph of 1 pixel an em.
- **No matrix** (`NULL`) is the unit matrix.

A buffer that is too short: the bitmap formats give the size that is needed and write nothing, `GGO_NATIVE` gives `GDI_ERROR` with the error 87.

## What differs on win98rw

- `GGO_BEZIER` fails on SE. win98rw gives the outline in cubic curves.
- On SE the call fails when the matrix is in memory that cannot be written to, and overflows when the glyph gets huge. win98rw reads it only, and fails
  from 32767 pixels an em on.
- With a matrix 323 of 357 cases of ROTPRB are the same. In the others single points are 1/64 pixel off, or pixels on an edge, mostly in curves. For matrices that nearly
  leave nothing the cell increment can be 1 off.
- A box as narrow as nothing (a contour that is one upright line) can start one pixel further left.
- In paths of large or turned text single points are 1 unit off.
