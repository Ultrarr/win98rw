# Pens: styled and wide lines, as Windows 98 draws them

What GDI draws for a pen: which pixels a line, a polyline and the
outline of a shape cover, how the dash styles fall on them, what a
pen wider than one pixel covers, how polygons are filled, and what
`CreatePen`, `ExtCreatePen` and `GetObject` answer. Written from what
Windows 98 SE draws, measured pixel by pixel; `w32/gdi32/pen.c`,
`draw.c`, `curve.c` and `obj.c` are written from it.

## How it was measured

`tools/penprobe/penprobe.c` (PENPROBE.EXE) draws 218 cases, each on a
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

Clipping moves the phase too. Windows 98 clips a segment first and counts
the 4-pixel units from what is left of it. Let f be the number of the first
pixel drawn in the clip rectangle, counted from the left end (from the start
for x1 ≥ x0):

- a segment walked as given: pixel i uses M[(K − 8·⌊(K + f)/4⌋ + i) mod 32];
- one walked from its other end: p0 = K − 8·⌊(K + n − f)/4⌋, where f is 1
  for a whole segment, as its left end is not drawn.

A clip region of a few rectangles does this in each of them. K grows by n
as if the whole segment were drawn. It is the same on the screen and in a bitmap in memory,
with every ROP2. With many rectangles the rules are others.

### Many clip rectangles

The visible part (the clip region inside the surface) is taken as bands of
rows with as few rectangles as possible: bands with equal columns are one
band, also when they became equal only by the surface's edge. If the number of
bands times the rectangles of the fullest band is more than 8, one-pixel
lines, solid and dashed, are clipped in another way (one rule for all
depths, the screen and bitmaps in memory):

- Every segment starts with K = 0, in a `Polyline` too.
- f counts for each *run* of visible pixels, not for each rectangle. A run
  goes on from one rectangle to the next if its pixels follow each other.
- A diagonal step between two visible pixels ends the run if a corner next to
  it is not visible. For a line along y that is the corner in the old column
  and the new row (in the line's direction), for a line along x either of
  the two.
- A pixel of a line along x that lies half way between two rows is taken as
  visible or not by the lower of them. If a run does not begin at the start of
  a line that goes down, and its first pixel is such a tie, that pixel is not drawn.
- On a line along y, a tie at the beginning of a run after an invisible pixel
  is not drawn if the line goes down or the other pixel is not visible. One at the
  end of a run before an invisible pixel is not drawn if the other
  pixel is not visible.

A line that lies in one rectangle is drawn as without a region, with K = 0.

Of 14,700 random lines and polylines (regions of 0 to 100 rectangles, all styles,
raster operations and background modes, bitmaps of 8, 16, 24 and 32 bits)
about 10 differ from SE, all by a tie at a corner of a complicated region; SE even
draws pixels outside the region there. PENPROBE has 40 pictures of lines through five regions.

A `Rectangle` outline is the closed polyline (l, t) → (r−1, t) →
(r−1, b−1) → (l, b−1) → (l, t), one style counter for all four sides.
Its brush fills l+1 … r−2 by t+1 … b−2 first.

## Arcs, pies and chords

The one-pixel outline of an ellipse (what `Ellipse` draws for the box)
is the base of every one-pixel arc. Order its pixels counterclockwise
on screen by the angle of each pixel's centre (x + ½, y + ½) about the
centre of the box ((l + r)/2, (t + b)/2), starting from the right.
`SetArcDirection` plays no part outside a path: a clockwise arc draws
the same pixels as the counterclockwise one.

- Each radial point (x1, y1), (x2, y2) gives the point P where the ray
  from the centre through it meets the ellipse of radii (r − l)/2 and
  (b − t)/2 about that centre.
- The arc starts at the outline pixel nearest to the start's P and runs
  counterclockwise to the one nearest to the end's P, which `Arc` leaves
  out and `Pie` and `Chord` draw. For `Arc` nearest means the distance to
  the pixel's centre (with P moved by +0.01 in x and y, which settles
  ties toward the lower right). For `Pie` and `Chord` it is the larger of
  the distances along x and y; the ray starts from the middle pixel (the
  centre given below), P moves by −0.25 in x and y, and of equal pixels
  the one farther right wins, then the one farther down. When the two are the same pixel the arc is the whole
  outline.
- `Pie` and `Chord` draw their straight lines from whole-pixel points:
  x = (l + r + trunc(2·(Px − cx)) + 1) / 2 rounded down, y the same way
  (twice the offset from the centre cut toward it, then halved with a
  half rounded up). A pie's lines go from the end point to the centre
  ((l + r − 1)/2, (t + b − 1)/2, rounded down) and on to the start
  point, which is drawn too; a chord's line goes from the end point to
  the start point, both drawn. The brush fills the inside first.
- With a styled pen the arc is a polyline (one style counter) from the
  start's whole-pixel point through the outline pixels to the end's,
  whose vertices are as for styled ellipses below; the end point is
  drawn.

Wide pens (of `CreatePen`) draw an arc as a polyline through the same
outline pixels, start to end, both included, each segment with the nib
as for wide lines. `PS_INSIDEFRAME` first shrinks the box by ⌊w/2⌋ on
every side.

## Styled ellipses and rounded rectangles

A one-pixel `Ellipse` or `RoundRect` with a dash style draws its
outline (the same pixels as the solid one) as a closed polyline with
one style counter, counterclockwise. Its vertices are the outline
pixels where the step from one pixel to the next changes (each
straight run of steps is one segment), and some more:

- an ellipse (and a `RoundRect` whose corner ellipse is at least as
  big as the box both ways): with cx = ⌊(l + r − 1)/2⌋ and
  cy = ⌊(t + b − 1)/2⌋, the top and bottom row pixels in column cx, the
  left column pixel in row cy, and the right column pixels in rows cy
  (where it starts) and cy + 1;
- a rounded rectangle with corners cw × ch (each at most the box's
  size): with x0 = ⌊(2r − cw − 1)/2⌋, x1 = ⌊(2l + cw − 1)/2⌋,
  y0 = ⌊(2t + ch − 1)/2⌋ and y1 = ⌊(2b − ch − 1)/2⌋ (the middles of the
  corner boxes), the top row pixels in columns x0 and x1 + 1, the
  bottom row pixels in columns x1 + 1 and x0, the left column pixels in
  rows y0 + 1 and y1, and the right column pixels in rows y0 + 1 (where
  it starts) and y1.

The brush is filled first, as for a solid pen.

## Wide pens

A pen wider than one device pixel is solid whatever its style, and the
background mode plays no part. `ExtCreatePen`'s geometric pen one unit
wide with a style draws as the cosmetic style above.

Outside a path, wide lines are made with a nib, a small polygon put at
each point:

- widths up to 5: a square, from −⌊w/2⌋ to w − ⌊w/2⌋ (the polygon's
  corners; filled, that is w pixels each way);
- widths 6 and more: a 16-sided polygon with corners at angles
  (k + ½)·22.5° (k = 0 … 15, clockwise on screen from the right),
  radius w/2, each coordinate rounded to the nearest whole number, a
  half rounded up. An odd width uses the polygon of w + 1 with its
  coordinates clamped to −(w + 1)/2 … ⌊w/2⌋ (exact for 7, 9, 11 and 17;
  see [Limits](#limits)).

With the square nib each segment covers the convex hull of the nib at
its two end points. With the round nib a segment covers the nib at each
end and the band between them: the quadrilateral from the nib vertex
each side picks, at both ends. The side facing (nx, ny) (the segment's
normal, either way) picks vertex k by its sector, with slopes 1/2, 1
and 2 for the sector edges: q = 0 when 2|ny| < |nx|, else 1 when
|ny| < |nx|, else 2 when |ny| < 2|nx|, else 3; then k = q for nx ≥ 0,
ny ≥ 0; 7 − q for nx < 0, ny ≥ 0; 8 + q for nx < 0, ny < 0; 15 − q for
nx ≥ 0, ny < 0. (Not the hull: an odd nib's clamped vertices leave the
band narrower than the nibs in places.) A zero-length segment covers
the nib. A polyline (and a closed shape's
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
  (down to a plain rectangle). With `PS_INSIDEFRAME` the inside one's
  corner ellipse is 2w smaller.
- Arcs: see [Arcs, pies and chords](#arcs-pies-and-chords). Pies and
  chords with `PS_INSIDEFRAME` shrink their box by half the pen (a on
  the left and top, c on the right and bottom) first.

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
figure is closed. With a wider pen each figure becomes the outline that
`WidenPath` gives, with the pen's end caps (round; square: on by half the
width; flat: nothing) and joins (round; bevel; miter), as described in
[paths.md](paths.md#curves-and-wide-pens). `CreatePen`'s pens have round
caps and joins. All of it is filled as one area by the polygon rule above.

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

## Fourth byte

At 32 bits a raster operation works on the unused fourth byte like on the
others: `R2_NOT` makes FFh of 0. So do `PatBlt`, `InvertRect` and
`Rectangle`. `R2_WHITE` leaves 0 in a line on SE and FFh here.

## Limits

Solid upright lines of SE at 8 and 16 bits a pixel are sometimes one pixel short: if the
visible part has a multiple of 32 rows (always from 416 rows on, sometimes
from 32 in long lines), the first one is not drawn. It does not happen at 24 and
32 bits. This is a defect and not copied.

win98rw still draws these otherwise (PENPROBE's known differences):

- Round nibs of odd widths 13, 15 and 19 (7, 9, 11 and 17 are exact):
  Windows 98's nib is a little narrower in some rows; lines of odd
  widths also differ by a pixel at an end in places.
- One-pixel arcs: the end pixel on the outline is one off in some arcs
  of flat or tall ellipses (1 or 2 pixels per arc); a styled arc's
  last dash by a pixel.
- Styled ellipses of some sizes: a vertex where the top or left run
  crosses the middle sits one pixel off, so a dash moves (2 to 8
  pixels); the vertex rule above fits boxes 56×56, 53×30 and 10×6
  exactly.
- `Ellipse` with a wide `PS_INSIDEFRAME` pen on an odd-sized box: three
  pixels at the bottom.
- Wide pens in paths: a few pixels in places
  ([paths.md](paths.md#limits)). Pies and chords with wide pens are still
  drawn as polygons of the flattened ellipse.
