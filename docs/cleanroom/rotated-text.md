# Rotated text: `lfEscapement` and `lfOrientation`

What Windows 98 draws and answers for a font at an angle: which fonts turn,
the shapes of the characters, where they stand, the background, the lines,
alignment, metrics and mapping modes. Written from documentation and from
what Windows 98 SE answers and draws; `w32/gdi32/ttf.c` (the characters),
`draw/text.inc` (the text) and `w32/w98ttf/` (the bitmaps) are written from it.

Sources: `LOGFONT`, `SetTextAlign`, `ExtTextOut` and `GetGlyphOutline` in the
Win32 SDK documentation, the TrueType specification (`post` and `OS/2` tables,
the scan converter's rules), and the measurements below.

## How it was measured

`tools/rotprb/rotprb.c` (ROTPRB.EXE) runs 2599 cases on memory bitmaps: 39
angles, sizes from −48 to 48 and [up to 1000](large-text.md), bold, italic, underlined and struck out
text, `lfWidth`, every alignment, backgrounds, clipping, spacing, paths,
glyph outlines, mapping modes, metafiles (also [played into another size](text-mapping.md)), a raster font and all colour depths.
The TrueType font is made up and has no instructions (`mkfont.py`), so both
systems turn the same shapes. Each case logs a CRC of the answers and the
pixels. It ran on Windows 98 SE in QEMU; `tools/rotprb/rotref.h` keeps the
CRCs, and win98rw's own for the [differences](#limits).
[How to run it](../testing/display.md#comparing-rotated-text-with-windows-98).
The laws below were found with about 4500 more cases of the same kind, some of them with
the Liberation fonts.

## Which fonts turn

- Only `lfEscapement` counts, in tenths of a degree counterclockwise, as a signed 16-bit
  number modulo 3600. `lfOrientation` is not looked at.
- Only TrueType fonts turn. A raster font asked for by its name stays upright,
  and so does its text. When no font of the name exists, an angle makes the
  mapper take a TrueType font.
- When exactly one axis of the mapping mode is turned over (`MM_LOMETRIC` and the like, or
  a negative extent), the text turns clockwise on the screen. With both turned over it
  is as with none. `CLIP_LH_ANGLES` changes nothing.

## The matrix

- cos and sin come from a table of whole degrees, each value × 10000 and
  rounded, with straight lines between them. `mul(v, t) = v·t / 10000`,
  rounded, a half away from zero.
- With p the pixels an em, the em's axes are X = (mul(p, cos), mul(p, sin)) and
  Y = (−mul(p, sin), mul(p, cos)): whole pixels, y up. The characters are
  hinted for max |x| × max |y| of these pixels and then transformed.
- `lfWidth`: X is stretched by f = width / the font's own average width
  (24.8, rounded), each part rounded down.
- Made up italic: Y gets ⌊X·87 / 256⌋ added, X before the
  stretching. Upright made up italic leans by ⌊p·87 / 256⌋ whole pixels.
- Made up bold is the finished bitmap put on itself one pixel to the right on
  the screen, whatever the angle. Each advance is a pixel longer.
- A pixel's centre exactly on a sloping left edge is not drawn, on a right one it is.
  Of the scan converter's two passes only the horizontal one finds pixels.

## Where the text stands

- The metrics, widths and extents are those of upright text. Only the
  cell is always `usWinAscent` and `usWinDescent` scaled evenly: the tables by
  which Arial, Times New Roman and Courier New get other cells at some sizes are not used.
- Character i stands at the base line's origin + (mul(s, cos), −mul(s, sin)),
  s the sum of the whole upright advances before it, with `SetTextCharacterExtra`,
  justification and `lpDx`. An advance that spacing makes negative counts as 0 here, though the
  text's extent has the negative one. The same is true of upright TrueType text.
- `TA_RIGHT`, `TA_CENTER`: −|w| or −⌊|w|/2⌋ along the text, w its extent, which spacing can make negative; `TA_BASELINE`,
  `TA_BOTTOM`: −ascent or −height down from it. Each product is rounded on its own.
- `TA_UPDATECP`: with L the text's width in logical units the position moves by
  (mul(L, cos), −mul(L, sin)), at the angle the program asked for, also
  when an axis is turned over; by the opposite with `TA_RIGHT`, not at all with `TA_CENTER`.

## Background and lines

- `OPAQUE`: a polygon without a pen, its corners the four corners of the
  text's cell, filled as [polygons are](paths.md). It obeys `SetROP2`,
  unlike the background of upright text. Characters may stick out of it.
- With `ETO_OPAQUE` the rectangle is filled first, upright, then the text's background
  as well. That is so for upright text too, where the text leaves the rectangle.
- Underline: its top is `ascent − round(underlinePosition·p / em)`, its
  thickness `max(1, round(underlineThickness·p / em))`; strikeout the same with
  `yStrikeoutPosition` and `yStrikeoutSize`. For made up italic all four are about 1.08
  times as large. Upright TrueType text has the same lines; before, win98rw drew
  one row at a place of its own.
- At an angle a line is a figure of four corners, `w` long and `thickness − 1` high, with the
  pixels of its edges, which are lines from the top down; a tie goes to the upper row or towards the start.
  Made up bold: a pixel longer than the text's extent.
- In a path the characters are the turned outlines, behind them the four corners of the background.

## Made up bold and the width of the background

These hold for upright TrueType text too:

- `tmOverhang` is 1, and `GetCharWidth` and the extents have that pixel more;
  `GetCharABCWidths` does not have it in B.
- The background reaches as far as the pixels of the last character do, when
  that is further than the extent.
- A cell height takes the size nearest to it if its cell is just that high; otherwise the
  largest size whose cell is not higher. That is so for all fonts without a table of sizes.

## Characters pushed together

`SetTextCharacterExtra` with a negative value, or `lpDx` with negative steps, can put the end of the text
at or before its start. Here the last step counts with its sign: the *end* is the sum of the steps before the last character, where a negative one of
`SetTextCharacterExtra` counts as 0, plus the last advance with its spacing. The background is not simply left out then:

- **Turned text:** the background goes from the start to the end, also when that lies behind the start.
- **Large text** (above 255 pixels) has none when the end is not after the start.
- **Other TrueType text** whose end is not after the start is seen only from the first pixels of its first character on, background and characters. The background of
  made up bold starts one pixel before that.
- **The cut on the right:** without a rectangle, text with a negative `SetTextCharacterExtra` is seen only up to
  (n + 1) · (`tmMaxCharWidth` + extra) pixels from its start, when that is above 0, n the number of characters. A single E of a narrow spacing loses its right part so.
  Raster fonts have the same cut. Made up bold and large text do not.
- A space reaches as far as its own width, for the background too.
- [`SetTextJustification`](justification.md) with a negative value follows the same rules.
- **The extent of a raster font's text** with negative spacing is where the character ends that ends last, never less than the first one's width.
  Its characters do go back. TrueType extents can be negative.

What is not copied:

- On an 8-bit DIB section, SE mixes the colours where turned or large text stands on its own opaque background: the pixel gets the two colour numbers combined with OR.
  With black text on white, or red, nothing of that is seen.

## `GetGlyphOutline`

The points of an outline and the program's matrix are described in [glyph-outlines.md](glyph-outlines.md). Bitmaps and outlines are turned. `gmCellIncX/Y` is the hinted advance
transformed and rounded. Made up bold is left out: the bitmap and the box
are those of the font without it.

## Limits

2927 of ROTPRB's 3436 cases have every pixel and answer of Windows 98 SE. 66 of the
others are [large text](large-text.md#what-differs-on-win98rw). In the rest the answers are the same too, but for two sizes of a stretched font,
whose `tmMaxCharWidth` is one more, 33 cases of [justified text](justification.md#what-differs-on-win98rw) and
34 of [`GetGlyphOutline` with a matrix](glyph-outlines.md#what-differs-on-win98rw). The pixels differ so:

| What | Cases | How much |
|---|---|---|
| Characters with curves or slopes | about 290 | 1 to 10 pixels of a text, one here and there on an edge: FreeType decides ties otherwise |
| Made up bold, its background at an angle | about 40 | 12 to 36 pixels at the edge where the text starts; the rule of SE is not known |
| Text pushed together, turned by 225°, a raster font made bold or with `lpDx` | about 120 | edges as above; the extent of the bold raster font is 2 pixels less |
| Made up italic with `lpDx`, scaled | about 20 | 1 to 4 pixels of the background |
| [Metafiles played](text-mapping.md) with metric units or fonts of another width | 14 | the place or the width of the text, by a pixel |
