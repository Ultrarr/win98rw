# Pens: styled and wide lines, as Windows 98 draws them

What GDI draws for a pen: which pixels a line, a polyline and the
outline of a shape cover, how the dash styles fall on them, what a
pen wider than one pixel covers, how polygons are filled, and what
`CreatePen`, `ExtCreatePen` and `GetObject` answer. Written from what
Windows 98 SE draws, measured pixel by pixel; `w32/gdi32/pen.c`,
`draw.c`, `curve.c` and `obj.c` are written from it.

## How it was measured

`tools/penprobe/penprobe.c` (PENPROBE.EXE) draws 117 cases, each on a
fresh 40×40 32 bpp DIB section: white background, pen colour red,
background colour blue. For each case it logs a CRC of the picture and,
with `/A`, the picture as 40 rows of text (`.` white, `#` pen, `o`
background colour). It also logs what `ExtCreatePen`, `CreatePen` and
`GetObject` answer for a set of styles. On Windows 98 SE (the
QuickInstall image of the [bench method](../BENCH.md), in QEMU with
`-vga cirrus`) it ran from the StartUp folder; the small probes that
found the rules below drew single lines, dots and triangles in empty
areas so that no shape touched another.

`tools/penprobe/penref.h` keeps the Windows 98 results: the CRC of every
case and every API line. For the cases where win98rw still draws
otherwise (see [Limits](#limits)) it also keeps win98rw's CRC, so that
any change shows. `PENPROBE /C` checks a run against it and ends
`PENPROBE: PASS`; the main test run does this. `tools/penprobe/mkref.py`
remakes the file from two logs (Windows 98 and win98rw).

## Coordinates

Everything below is in device pixels, after the mapping mode. A pen's
device width is its logical width through the x scale of the mapping
(the absolute value); width 0 and every cosmetic pen are one pixel. A
width that scales to less than one pixel is one pixel. Under
`MM_ANISOTROPIC` with x scaled by 2 a `CreatePen` width 1 is 2 pixels
and width 3 is 6; the y scale plays no part.

## Lines one pixel wide

A line from (x0, y0) to (x1, y1) never draws its end point. It is
always walked from its left end:

- If x1 < x0 the line is drawn from (x1, y1) to (x0, y0) instead, and
  then the first pixel (the original end) is left out and the last
  (the original start) drawn. So a line and its reverse cover the same
  pixels except for the two end points.
- Let dx = right x − left x (never negative), dy = right y − left y,
  n = max(dx, |dy|). A line with n = 0 draws nothing.
- When dx ≥ |dy| (along x), pixel i (0 ≤ i ≤ n) is at x = left x + i,
  y = left y + dy·i/n rounded to the nearest whole number, a half
  rounded down (toward the smaller y).
- When |dy| > dx (along y), the pixels are counted from the top end
  (the end with the smaller y), whose x is xt; the other end's x is xo.
  Row j below the top (0 ≤ j ≤ n) has x = xt + (xo − xt)·j/n rounded to
  the nearest whole number, a half rounded toward xt. The pixels are
  then drawn in the order from the left end as above.

Solid horizontal and vertical lines follow from the same rules.

## Dash styles

The cosmetic styles repeat every 32 pixels. In units of 4 pixels, on
first:

| Style | Pattern (pixels) |
|---|---|
| `PS_DASH` | on 16, off 8, on 8 |
| `PS_DOT` | on 4, off 4, four times |
| `PS_DASHDOT` | on 4, off 8, on 4, off 8, on 8 |
| `PS_DASHDOTDOT` | on 4, off 4, on 4, off 4, on 4, off 4, on 8 |

In `OPAQUE` background mode the off pixels are drawn in the background
colour; in `TRANSPARENT` mode they are left alone. Both go through the
DC's ROP2. `PS_INSIDEFRAME` one pixel wide is solid; so are the styles
`CreatePen` takes past `PS_INSIDEFRAME` (7, 8, 9).

A style counter K starts at 0 for each `LineTo` (each line on its
own) and at the start of each `Polyline`, `Polygon` outline and
`Rectangle` outline, and carries on from segment to segment of those;
after a segment of n pixels (n as above) it grows by n. With M the
32-entry pattern:

- a segment walked as given (x1 ≥ x0): its pixel i uses
  M[(K − 8·⌊K/4⌋ + i) mod 32];
- a segment walked from its other end (x1 < x0): its pixel at the
  original start uses M[p0], and the pixels toward the original end use
  M[p0 + 1], M[p0 + 2] and so on, where p0 = K − 8·⌊(K + n − 1)/4⌋.

So the pattern runs from each segment's start whichever way it is
walked, but its phase moves by whole 4-pixel units.

A `Rectangle` outline is the closed polyline (l, t) → (r−1, t) →
(r−1, b−1) → (l, b−1) → (l, t), one style counter for all four sides.
Its brush fills l+1 … r−2 by t+1 … b−2 first.

## Wide pens

A pen wider than one device pixel is solid whatever its style, and the
background mode plays no part. `ExtCreatePen`'s geometric pen one unit
wide with a style draws as the cosmetic style above.

Outside a path, wide lines are made with a nib, a small polygon put at
each point:

- widths up to 5: a square, from −⌊w/2⌋ to w − ⌊w/2⌋ (the polygon's
  corners; filled, that is w pixels each way);
- widths 6 and more: a 16-sided polygon with corners at angles
  (k + ½)·22.5°, radius w/2, each coordinate rounded to the nearest
  whole number, a half rounded up. (For odd widths Windows 98's nib is
  not quite this one; see [Limits](#limits).)

Each segment covers the convex hull of the nib at its two end points;
a zero-length segment covers the nib. A polyline (and a closed shape's
outline) covers the union of its segments, and each pixel of the union
is drawn once: with `R2_NOTXORPEN` the result is the same as for an
opaque pen. The end caps and joins of `ExtCreatePen` play no part here:
every combination of them draws the same pixels.

### Wide shapes

- `Rectangle`: the pen's frame has square corners whatever the nib.
  With a = ⌊w/2⌋ and c = w − a the frame covers x from l − a to
  r − 1 + c (excluded) and y the same way, minus the inside from l + c
  to r − 1 − a. With `PS_INSIDEFRAME` the outside is the box itself
  (l … r, t … b, right and bottom excluded) and the frame w wide inside
  it. The brush is filled first as for a thin pen.
- `Ellipse`: the outline is the ring between two filled ellipses. Each
  is the area a brush fills for an ellipse in a box (the same rows as
  a one-pixel ellipse, without its right and bottom pixels): the box
  l − a, t − a, r + c, b + c on the outside and l + c, t + c, r − a,
  b − a on the inside. With `PS_INSIDEFRAME` the outside is the
  one-pixel ellipse of the box itself with everything it encloses, the
  inside the same for the box w further in on every side.
- `RoundRect`: the same ring, between rounded rectangles; the outside
  one's corner ellipse is w larger each way, the inside one's w smaller
  (down to a plain rectangle).
- Arcs, pies and chords with `PS_INSIDEFRAME` shrink their box by half
  the pen (a on the left and top, c on the right and bottom) first.

## Polygon fill

Polygons (and filled paths) are filled by edges. Horizontal edges are
skipped. An edge from its top (xt, yt) to its bottom (xb, yb) gives one
boundary on every row from yt to yb − 1:

- on row yt: xt;
- if |xb − xt| ≤ yb − yt (steep): the x of the edge at that row,
  xt + (xb − xt)·(y − yt)/(yb − yt), rounded to the nearest whole
  number, a half rounded up;
- otherwise (flat): the edge's own one-pixel line from its top end, with
  pixel i (0 ≤ i ≤ |xb − xt|) on the row yt + (yb − yt)·i/|xb − xt|
  rounded with a half rounded up (toward the bottom); the boundary on a
  row is the x of the last pixel of that row's run, walking from the
  top end.

On each row the boundaries are sorted by x; with `ALTERNATE` every
other pair is a span, with `WINDING` the spans are where the count of
edges (down +1, up −1) is not zero. A span covers its left boundary up
to, not including, its right one.

## Paths

`StrokePath` (and `StrokeAndFillPath`) with a one-pixel pen draws each
figure as a polyline with the style counter above, closed when the
figure is closed. With a wider pen the figure is made geometry: each
segment a band as wide as the pen, the pen's end cap at the two ends of
an open figure (round, square: the band goes on by half the width,
flat: nothing), and its join at each corner (round; bevel: the
triangle between the two bands' outer corners; miter: up to the point
where the outer edges meet; the miter limit was not measured, win98rw
makes it a bevel when that point is more than five pen widths from the
corner). `CreatePen`'s pens have round caps and joins.
All of it is filled as one area by the polygon rule above.

## Pen objects

- `CreatePen` takes any style; `GetObject` gives back the style (only
  its `PS_STYLE_MASK` bits), the width as given in `lopnWidth.x` and 0
  in `lopnWidth.y`.
- `ExtCreatePen` refuses (returns `NULL`) `PS_USERSTYLE`,
  `PS_ALTERNATE` and any style number past them, and a brush of style
  `BS_HATCHED`, for cosmetic and geometric pens. A cosmetic pen is one
  pixel whatever the width asked for: `GetObject` gives width 0, 0. A
  geometric pen gives its width in both `lopnWidth.x` and
  `lopnWidth.y`. A geometric pen of width 0, `PS_INSIDEFRAME` and
  `PS_NULL` are taken, and so is a pen type past `PS_GEOMETRIC`.
- `GetObject` of any pen fills a `LOGPEN` (16 bytes) and asks for 16
  bytes with a NULL buffer.
- The stock `BLACK_PEN`, `WHITE_PEN` and `NULL_PEN` have width 0.

## Limits

win98rw still draws these otherwise (PENPROBE's known differences):

- Round nibs of odd widths 7 and more: Windows 98's nib is between the
  one above for w and for w + 1; diagonal lines come out one pixel
  narrower or wider in places (about 14 pixels of 1600 for width 9).
- One-pixel arcs: the points on the ellipse differ by a pixel in places
  (`Arc`, `Pie`, `Chord`; about 14 pixels for an arc across the box).
- Styled one-pixel ellipses and rounded rectangles: Windows 98 runs the
  dash pattern along the curve; win98rw draws `Ellipse` solid and
  `RoundRect` as a styled polygon.
- Wide pens in paths: the geometry is rounded to whole pixels before it
  is filled, so edges are off by a pixel in places (15 to 65 pixels of
  a 40×40 picture).
- `MM_ANISOTROPIC` wide lines: a few pixels along diagonal lines.
