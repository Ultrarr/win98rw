# Large text: characters above 255 pixels

What Windows 98 answers and draws for a font whose characters are higher or
wider than 255 pixels, TrueType and raster. Written from documentation and
from what Windows 98 SE answers and draws; `w32/gdi32/ttlarge.inc` (the
characters), `ttf.c` (sizes), `font.c` and `enlarge.c` (raster fonts) and
`draw/text.inc` (the text) are written from it. Smaller text follows
[raster-fonts.md](raster-fonts.md), [rotated-text.md](rotated-text.md) and
[text-mapping.md](text-mapping.md), and so does large text in all that is
not said here.

Sources: `LOGFONT`, `GetTextMetrics`, `GetTextExtentPoint32` and
`GetGlyphOutline` in the Win32 SDK documentation, and measurements on
Windows 98 SE in QEMU: metrics, widths and pictures of made up fonts and of
Arial, Times New Roman and Courier New from 4 pixels up to 32767, upright
and turned, on memory bitmaps, in regions and with every call that draws or
measures. ROTPRB keeps 143 cases of large TrueType text and FONTPRB 249
of large raster text ([how to run them](../testing/display.md#comparing-raster-fonts-with-windows-98)).

## TrueType fonts

- There is no largest size: characters, metrics, widths and extents grow with the size asked for.
  `lfHeight` and `lfWidth` are signed 16-bit numbers.
- Text is drawn, turned, underlined, clipped and put in paths as at any size.
- A width that would stretch the characters 256 times or more is ignored.
- Arial, Times New Roman and Courier New have a table of cells up to 255 pixels an em. Above, ascent and descent are
  these parts of the em (in 1/2048), each rounded:

| Font | Ascent | Descent |
|---|---|---|
| Arial | 1854 | 434 |
| Times New Roman | 1825 | 443 |
| Courier New | 1705 | 615 |

- A positive height up to 255 takes the smallest size with that cell, a higher one the size
  nearest to height × 2048 / (ascent + descent).

## The background of opaque text

For upright TrueType text:

- With at most 255 pixels an em and an average width of at most 255, the background reaches as far as
  the pixels of the characters do on both sides, if that is more than the text's extent.
- From 256 on in either it starts at the text's origin, whatever is drawn left of it, and ends where the steps
  of the characters do.

## Raster fonts

- The [enlargement](raster-fonts.md#enlargement) has no limit but its factors, 8 down and 5 across. A font of
  130 rows becomes up to 1040 rows high, and a font in the file may itself have more than 255.
- When the font has the name asked for but its best size costs more than 10000 by the
  [penalties](raster-fonts.md#the-choice-between-sizes), a TrueType font is taken instead.

## How win98rw draws it

Our choices. A character of up to 255 × 255 pixels is kept in the glyph cache as before, and text of such
characters takes the same way as before. When a character of a font does not fit, the
font's bitmaps are dropped and only the measures of its characters are kept:

- A character's bitmap of up to 16 KiB is kept, within the same limit for all fonts (96 to 512 KiB, by the memory).
- A larger one is never whole in memory: it is made from its outline in bands of at most 16 KiB, only
  for the rows that are visible, each time it is drawn. `W98TTF.DLL` does it (`W98TT_Shape`, `W98TT_Rows`).
- Large enlarged raster characters are made row by row from the font's own and not kept.

On a machine with 8 MiB, text from 260 to 3000 pixels, upright and turned, leaves as much memory free
as before. The [probe of ordinary text](../BENCH.md) (TEXTTIME) takes 0.15% more instructions.

## What is not copied

- Cells above 32767 pixels: the height wraps to a negative number on Windows 98; here size and cell stop at 32767.
  Extents stop there on Windows 98 and go on here.
- `GetCharABCWidths`: A and C wrap to signed bytes in large sizes (C = −140 is answered as 116), and B makes up for it.
- An average width that stretches the characters 128 to 255 times gives negative widths and no text.

## What differs on win98rw

- 73 of the 143 large cases of ROTPRB have every pixel and answer of Windows 98 SE. Of the others 20 answer
  `GetCharABCWidths` as above or have an advance of exactly half a pixel rounded up (334 for 333 at 1000 pixels),
  two are the outline (`GGO_NATIVE`), which leaves out the closing point on Windows 98, and the rest differ by pixels on edges.
- Three heights take a size with a cell one row off: 288 for bold Arial, 284 for Times New Roman and its bold.
- All 249 large cases of FONTPRB are the same.
