# Focus frames, as Windows 98 draws them

Which pixels `DrawFocusRect` inverts and in what colours. Written from what
Windows 98 SE draws, measured pixel by pixel with
[INVPROBE](../testing/win32.md#inverting-rectangles) at 8, 16, 24 and 32 bits
a pixel, on the screen (CIRRUSMM.DRV and a driver without acceleration)
and in memory. `W98RW_GdiFocus` in `w32/gdi32/draw/shapes.inc`, `grey_xor` in
`draw.c` and `DrawFocusRect` in `w32/user32/draw.c` are written from it.

## The dots

The frame is four lines, each combined with the screen by exclusive or
(`PATINVERT`) under a brush whose pixels alternate like a chessboard:

- top: the row `top`, from `left` to `right`;
- bottom: the row `bottom - 1`, the same width;
- left and right: the columns `left` and `right - 1`, from `top + 1` to
  `bottom - 1`.

A pixel whose x and y, counted from the DC's brush origin, have an even sum
takes the DC's text colour, one with an odd sum its background colour. The background
mode and the ROP2 do not matter. With black text on white, the
colours of a new DC, that inverts every other pixel. In other colours both kinds of
pixels change, so a program that sets them for its text gets a
frame in them.

## Sizes

All four lines are drawn whatever the size, and what two of them cover is back as it was:

- One unit wide: the two sides cancel, the dots of the first and last row stay.
- One unit high: top and bottom cancel. The sides are then -1 units high
  and give one pixel at each end.
- 0 units wide: the sides alone, in the columns `left` and `left - 1`.
- 0 units high, or with `right` below `left` or `bottom` below `top`: nothing.

The lines are one logical unit wide, so two pixels at a scale of 2. When the y
axis is mirrored nothing is drawn. When only the x axis is, a frame shows if its `left` is greater than its `right`, that
is if it is the right way round on the surface.

`InvertRect` inverts the rectangle in any order of its edges. The result of both is
nonzero in all these cases.

## Controls

The colours in the DC when controls draw their frame, which decide what the
dots look like:

| Control | Even pixels (text) | Odd pixels (background) |
|---|---|---|
| push buttons, check boxes, radio buttons, tabs | button text | button face |
| list boxes, list views | black | white |
| closed combo boxes, tree views | highlighted text | highlight |
| track bars | black | white |

With the default colours the dots on a button are black, not dark grey, and those around a
selected tree item yellow and black.
