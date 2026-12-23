# Hatched brushes, as Windows 98 draws them

What `CreateHatchBrush` brushes draw: the patterns, their colours, when
the pixels between the lines are left alone, and where the pattern
starts. Written from what Windows 98 SE draws, measured pixel by pixel;
`w32/gdi32/draw.c` (`prepare_brush`, `prepare_shape`) and `obj.c` are
written from it.

## How it was measured

`tools/hatchprb/hatchprb.c` (HATCHPRB.EXE) draws each case on a 24×24
square in DIB sections of 32, 24, 16 (565 and 555), 8, 4 and 1 bits, and
on a compatible bitmap, a window and the screen. It ran on Windows 98 SE
(the QuickInstall image of the [bench method](../BENCH.md)) in QEMU with
`-vga cirrus`, 8-bit screen, with the display driver's acceleration off
(`SafeMode=2` in `[windows]` of WIN.INI). With acceleration on, QEMU's
Cirrus blitter loses the vertical phase of every pattern on the screen,
so those pictures say nothing about Windows.
[How to run it](../testing/display.md#comparing-hatched-brushes-with-windows-98).

## The patterns

Every hatch is an 8×8 tile, the same at every colour depth. In the
tile's own coordinates (x, y from 0 to 7) these pixels are lines:

| Style | Lines |
|---|---|
| `HS_HORIZONTAL` | y = 4 |
| `HS_VERTICAL` | x = 4 |
| `HS_FDIAGONAL` | x = y |
| `HS_BDIAGONAL` | x + y = 7 |
| `HS_CROSS` | x = 4 or y = 4 |
| `HS_DIAGCROSS` | x = y or x + y = 7 |

The mapping mode does not scale the tile. A style past `HS_DIAGCROSS`
fills as a solid brush of the colour, dithered as one.

## Colours and background mode

- Lines have the brush's colour, the pixels between them the DC's
  background colour at the time of the call (not of the selection). Both
  are the nearest colour, never dithered; on a 16-bit surface rounded as
  `SetPixel` does. The two colours of a monochrome pattern brush follow
  the same rule.
- `PatBlt`, `BitBlt`, `StretchBlt`, `FillRect` and `FrameRect` always
  draw both, whatever the background mode.
- `Rectangle`, `Ellipse`, `RoundRect`, `Polygon`, `PolyPolygon`, `Pie`,
  `Chord`, `FillPath`, `StrokeAndFillPath`, `ExtFloodFill`, `FillRgn`,
  `PaintRgn` and `FrameRgn` draw both when the background mode is
  `OPAQUE`. When it is `TRANSPARENT` they draw the lines only, and the
  pixels between them keep their value under every `SetROP2` mode.
- A monochrome pattern brush is always drawn with both colours.

## Where the pattern starts

This holds for hatches, pattern brushes and dithered colours alike.

- The tile's (0, 0) is at the brush origin, in device units from the DC's
  origin (a window's client corner, the screen's or bitmap's corner).
  Viewport and window origins do not move it.
- The brush takes the origin when it is selected. `SetBrushOrgEx`
  afterwards changes what `GetBrushOrgEx` answers, not the selected brush;
  neither does selecting the same brush again. `SaveDC` and `RestoreDC`
  keep it.
- `FillRect` and `FillRgn` with a brush that is not selected use the
  current origin.

## Limits

- **The origin that Windows keeps with the brush.** Windows 98 fixes a
  brush's origin at its first use on a device, until `UnrealizeObject`.
  On the screen that is a place on the screen, so a brush first used in
  one window is out of step in the next. Programs are told to call
  `UnrealizeObject` and `SetBrushOrgEx` before they select it, which gives
  the same picture here. Our choice: a brush takes the DC's origin at
  each selection (HATCHPRB's `reselect` and `unselected`).
- `CreateHatchBrush` gives a brush for any style on Windows 98, and
  `GetObject` gives back that style. win98rw refuses styles below 0 and
  above 11, and calls 6 to 11 solid.
- A metafile records region fills as `PatBlt`, so they play back with the
  background.
- HATCHPRB also shows differences that are not the brush's: the
  [outlines of pies and chords](pens.md#limits), the source colours of a
  `StretchBlt` from a monochrome bitmap with a brush, solid colours on
  1-bit surfaces (Windows dithers them), and the dither of some solid
  colours on the 8-bit screen, where a channel has one pixel in 64 more
  than on Windows.
