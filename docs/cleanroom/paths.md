# Paths, regions, clipping and brush objects, as Windows 98 answers them

What `BeginPath` to `EndPath` collect and what the calls on a finished path
do with it, what a region's rectangles are, what a DC shows as visible,
what the brush functions take, and how a monochrome bitmap is stretched.
Written from what Windows 98 SE answers and draws; `w32/gdi32/path.c`,
`widen.c`, `region.c`, `obj.c`, `draw.c` and `draw/` are written from it.
How pens draw outside a path is in [pens.md](pens.md), what hatched
brushes draw in [hatches.md](hatches.md).

## How it was measured

`tools/pathprb/pathprb.c` (PATHPRB.EXE) runs 1238 cases on memory bitmaps
and DIB sections. For each it logs a line with a CRC: the results and
error codes, and the points, rectangles or pixels that came out. It ran
on Windows 98 SE (the QuickInstall image of the
[bench method](../BENCH.md)) in QEMU. `tools/pathprb/pathref.h` keeps the
CRCs, and win98rw's own where it still answers otherwise
([Limits](#limits)); `PATHPRB /C` checks a run against it.
[How to run it](../testing/display.md#comparing-paths-regions-and-brushes-with-windows-98).
The sampling of stretched bitmaps, metafile DCs and text in paths were
measured with small programs of their own.

## Collecting a path

- A path holds device coordinates in 1/16 of a pixel, relative to the
  DC's origin. A change of the mapping mode after a call does not move its
  points. `GetPath` gives whole pixels, turned back into logical units.
- `EndPath` and `CloseFigure` without an open path, and `StrokePath`,
  `FillPath`, `StrokeAndFillPath`, `FlattenPath`, `WidenPath`,
  `PathToRegion` and `SelectClipPath` without a finished one, return 0 and
  leave the last error alone. `AbortPath` always succeeds. `GetPath`
  without a finished path returns −1 with `ERROR_INVALID_PARAMETER`; for
  an empty path it returns 0 when asked for the size, −1 with room for
  points.
- `CloseFigure` marks the last point; the next line starts a figure at the
  current position.
- `MoveToEx`, `LineTo`, `Polyline`, `PolylineTo`, `PolyPolyline`, `Polygon`,
  `PolyPolygon`, `PolyBezier`, `PolyBezierTo` and text add to a path.
  `Rectangle`, `RoundRect`, `Ellipse`, `Arc`, `Pie` and `Chord` return 0
  while one is open, and draw nothing.
- `ArcTo`, `AngleArc` and `PolyDraw` are there but refuse, inside and
  outside a path: 0 with `ERROR_CALL_NOT_IMPLEMENTED`, the current
  position stays. (win98rw plays an enhanced metafile's records of these
  calls, which other systems wrote.)
- `StrokePath`, `FillPath`, `StrokeAndFillPath`, `PathToRegion` and
  `SelectClipPath` use the path up.
- **Text.** With a TrueType font `TextOut` and `ExtTextOut` add the
  outline of each glyph, its curves as Beziers, each contour a closed
  figure. The line back to a contour's first point is left to the
  closing. In `OPAQUE` background mode the text's rectangle comes first,
  with `ETO_OPAQUE` the call's, as a figure of five points that is not
  marked closed. Alignment and `TA_UPDATECP` work as in drawing;
  underlining adds nothing. A raster font has no outline: the call
  returns 0 and adds nothing.

## Curves and wide pens

- A Bezier curve is halved until neither end bends by more than 2/3 of a
  pixel: for points p0 to p3 the larger of |p0 − 2·p1 + p2| and
  |p1 − 2·p2 + p3|, along x and y each. The ends of the halves are the
  points of the lines. `PolyBezier` outside a path draws the same lines,
  its points rounded to pixels with a half down; the other calls round a
  half up.
- `WidenPath` (and `StrokePath` with a pen wider than a pixel) makes one
  polygon of an open figure: the start's cap, one side with its joins, the
  end's cap, the other side back. A closed figure gives two, one for each
  side. A corner's inner side passes through the corner itself. Points
  that repeat count once, and a figure of a single point shows only with
  round caps.
- The round nib is a polygon in half pixels: listed vertices up to width 6
  (`small_nib` in widen.c), above that points on a circle drawn as four
  Bezier curves (at eighths of each: 1, 3, 5 or 7 of them between the axes up to
  widths 11, 47, 58 and above, where each is halved by the rule for curves above).
  With r = 8w sixteenths of a pixel the control points are at ⌊0.547·r⌋ + 1. The points drawn along a cap or join are cut to whole
  sixteenths and lie up to a pixel nearer the centre than the vertices that the sides
  run through.
- **Two scales.** The pen is scaled along each axis by the mapping mode, so where
  the scales differ the nib is an ellipse: 6 at 2:1 is 12 pixels across and 6 high. Its
  width and height are rounded to whole sixteenths of a pixel, the halves of them up. If the two are
  equal it is the nib above, else always the Bezier curves, even below width 6. The
  vertices on the axes that the sides run through are rounded to half pixels, but which vertex
  is farthest from the line is told from the unrounded ones. An axis shorter than a
  pixel counts as one, and then no points lie between the axes. A square cap's length
  and the angle that a miter is judged by are those before the scaling.
- Whether the pen is wider than a pixel, so that `StrokePath` fills an area at all, only
  the horizontal scale decides. Outside a path the horizontal scale counts for both ways
  ([pens.md](pens.md#coordinates)).
- With a round cap and join a side runs through the vertex farthest from the
  line.
- With any other cap or join the side's distance from the line is a point on the nib's
  polygon. The middle of each of its sides stands for that side's direction. From
  there to the middle of the next side the direction turns from the one to the other,
  each weighted with its length. The point where it is the line's own direction,
  rounded to half pixels, is the end of the half pen.
- A miter goes up to the point where the outer sides meet, no farther
  than ten half widths (the default of `SetMiterLimit`); a sharper corner is bevelled.
- A cosmetic pen or `NULL_PEN` cannot widen: 0, and the path stays.
- `StrokePath` fills all of a wide pen's polygons as one area with the
  winding rule, whatever `SetPolyFillMode` says.

## Regions

A region is a list of rectangles in bands from top to bottom. In a band
all have the same rows, left to right, without touching; two bands one
under the other never have the same columns. `GetRegionData` gives that
list, so `EqualRgn` compares rectangles. There is no limit on their number.

- `CreateRectRgn` and `SetRectRgn` put swapped corners right.
- `CreateEllipticRgn` and `CreateRoundRectRgn` give the rows a brush fills
  in the same shape; boxes less than 2 wide or high give no region.
  `GetRgnBox` answers the whole box without its last column and row. A
  corner ellipse 0 wide or high gives a rectangle.
- `CreatePolygonRgn` and `CreatePolyPolygonRgn` give the rows `Polygon`
  [fills](pens.md#polygon-fill), from the low 16 bits of the coordinates.
  A polygon of fewer than two points makes the call fail. `GetRgnBox`
  answers the box of the points.
- `CombineRgn` refuses modes outside `RGN_AND` to `RGN_COPY`.
- `ExtCreateRegion` takes the rectangles in any order, whatever the size
  that is given; a transformation with rotation or shear gives no region.

## Clipping and the visible area

- Without a clip region, the calls that change one start from the whole
  surface; `OffsetClipRgn` starts from the screen's size, for a bitmap
  too. `ExtSelectClipRgn` with mode 0 works like `RGN_DIFF`, with modes
  above 5 it changes nothing; `NULL` is taken with `RGN_COPY` only.
- `SetMetaRgn` makes the clip region the meta region, or cuts it with it,
  and leaves the DC without a clip region. Drawing stays inside both.
  `GetMetaRgn` and `GetRandomRgn` (1 clip, 2 meta, 3 both, 4 visible)
  copy them. `SaveDC` keeps both.
- A new memory DC shows 1×1 pixel, that of its first bitmap.
- **An enhanced metafile's DC** shows the whole screen as visible though it
  draws nothing, and clips like any other DC. A path call that fails is
  recorded all the same, except the ones that would draw; `WidenPath` that
  fails is followed by an `AbortPath` record. `SetMetaRgn` is recorded.
- **A Windows metafile's DC** has no clipping to ask for: `GetClipBox`,
  `SetMetaRgn` and `ExtSelectClipRgn` return 0, `GetClipRgn` and
  `GetRandomRgn` −1 with `ERROR_INVALID_HANDLE`. It has no paths either:
  every path function, `PolyBezier`, `PolyBezierTo` and `FrameRgn`
  return 0.

## Brush objects

- `GetObject` gives back the `LOGBRUSH` a brush was made from.
  `CreateSolidBrush` of white, `RGB(192, 192, 192)`,
  `RGB(128, 128, 128)` and black returns the stock brush.
- `CreateHatchBrush` takes any style.
- `CreateBrushIndirect`: `BS_PATTERN8X8` is a pattern brush, styles 4, 9,
  10 and 11 draw black, and the DIB styles fail with
  `ERROR_INVALID_HANDLE` for what is no memory handle.
- A pattern narrower or shorter than 8 pixels makes a brush. On screen
  and memory DCs, `SelectObject` returns NULL and leaves both the current
  brush and the last error unchanged. `FORMATS` checks DDB and DIB
  patterns at 7×8, 8×7 and 8×8. The 7×8 selection also returns NULL on
  an enhanced metafile DC. A WMF DC reports success instead.
- `CreateDIBPatternBrushPt` and `CreateDIBPatternBrush` keep the DIB's own
  colours at every depth of the screen. With `DIB_PAL_COLORS` the indices
  are looked up in the palette of the DC at the time of drawing. A usage
  above 1, a negative height, a header of another size and compressed bits
  give no brush and set no error.
- `SetBrushOrgEx` keeps the low 16 bits, signed.
- **Solid colours on a 1-bit surface** whose palette is black and white
  are dithered: n = (r + 2g + b + 4)/16 of the 64 pixels of a tile are
  white, whole numbers.
- On a monochrome device-dependent bitmap, `GetNearestColor` and
  `SetPixel` for an RGB colour return black or white with the blue
  component in the high byte. If blue is 255 they return the original
  colour instead. `GetPixel` still reads the bit as black or white.
  The transition for greys is from 126 to 127. The `solid-on-mono-2`
  case in PATHPRB and the separate FORMATS probe check this on SE.

## A stretched monochrome bitmap

`StretchBlt` from a 1-bit bitmap picks its pixels by a rule of its own.
Along each axis, with S source and D destination pixels, less = min(S, D)
and more = max(S, D), the pixel i of the longer side belongs to pixel
(i·less + start)/more of the shorter one:

| Destination | start along x | start along y |
|---|---|---|
| DIB section | less/2 − 1, at least 0 | less/2 |
| any other | more mod less | (less − 1)/2 |
| mirrored, any | (less + 1)/2 | less/2 |

- On surfaces that are no DIB section a stretch by one pixel repeats the
  last pixel, a reduction by one drops it.
- Reducing with `BLACKONWHITE` a group is black if any of its pixels is,
  with `WHITEONBLACK` white if any is. `COLORONCOLOR` and `HALFTONE` take
  the group's first pixel (not on a DIB section, or mirrored in x), else
  its last (also mirrored in y).
- An extent below zero includes the pixel it starts at.
- The colours are the DC's text and background colours, 0 and 1. Into a
  DIB section they are black and white. The raster operation and its brush
  see the coloured pixels.

## Limits

win98rw still answers these otherwise (PATHPRB's known differences):

- The outline of a wide pen's path: about 7 of 100 straight lines with flat or square
  ends have a side half a pixel off, where the rounding to half pixels is nearly a tie.
  Pens wider than about 130 pixels have points that are 1/16 pixel off. Where the outline is the
  same, so are the pixels that `StrokePath` draws.
- The curves of a few flattened paths are a few pixels off.
- `BitBlt` and its kin return 1 on Windows 98; win98rw returns the number
  of rows for DIB transfers, which programs rely on elsewhere.
- A new memory DC: PATHPRB's was empty on Windows 98 after the cases before
  it, one in a fresh program shows 1×1. win98rw always answers 1×1.
- A pattern brush in a stretch starts where Windows remembers it from the
  brush's first use ([why not here](hatches.md#limits)).
- A DIB brush whose colour table is shorter than its bits need, and
  `DIB_PAL_COLORS` brushes after a palette change (Windows 98 keeps the
  colours of the first use).
- A clipped text (`ETO_CLIPPED`) in a path gives garbage on Windows 98;
  win98rw adds the outlines unclipped.
- A Windows metafile does not record region objects: `SelectClipRgn` is
  lost, and region fills become `PatBlt` records.
