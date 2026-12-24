# Text in mapping modes and in scaled metafiles

What Windows 98 answers and draws for upright text when a logical unit is
not a pixel: the mapping modes' extents, how a font's metrics and a text's
steps become logical units, the text records of enhanced metafiles, and the
font of a metafile played into another size. Also where the pixels of a
character left of its origin go. Written from documentation and from what
Windows 98 SE answers and draws; `w32/gdi32/obj.c` (`SetMapMode`),
`draw/text.inc`, `ttf.c` and `meta.c` are written from it.
[Text at an angle](rotated-text.md) follows the same rules.

Sources: `SetMapMode`, `GetTextMetrics`, `GetTextExtentExPoint`, `EMREXTTEXTOUT` and
`PlayEnhMetaFile` in the Win32 SDK documentation, and measurements on
Windows 98 SE in QEMU: 336 text records and the pictures of 880 played
metafiles, 1677 widths of stretched fonts, every cell height
up to 400 pixels. ROTPRB keeps 310 cases of it
([how to run it](../testing/display.md#comparing-rotated-text-with-windows-98)).

## Mapping modes

- On the screen, in its bitmaps and in metafiles the metric and English modes, and twips, have 96 pixels an inch.
- With a DIB section selected they have other extents, the same at every screen size:

| Mode | Window | Viewport |
|---|---|---|
| `MM_LOMETRIC` | 2080, 1560 | 640, −480 |
| `MM_HIMETRIC` | 20800, 15600 | 640, −480 |
| `MM_LOENGLISH` | 325, 325 | 254, −254 |
| `MM_HIENGLISH` | 1625, 1625 | 127, −127 |
| `MM_TWIPS` | 2340, 2340 | 127, −127 |

- The mode keeps its extents when another bitmap is selected. `MM_ISOTROPIC` starts with those of
  `MM_LOMETRIC` each time it is set, `MM_ANISOTROPIC` with the ones there are.

## Metrics, extents and steps

- A length of v pixels in logical units is the distance of two points, L(v) − L(0), each converted with
  the viewport's origin and rounded. So the origin can move a metric by one.
- A text's extent is negative when a negative `SetTextCharacterExtra` makes the text run backwards. The height is
  0 for no characters. `GetTextExtentExPoint` stops where the sum becomes negative.
- `lpDx` is scaled by its sum: character i stands at the scaled sum of the steps before it, not at the sum of scaled steps.
- `tmMaxCharWidth` of a TrueType font is the width of the box around all its glyphs (`head`) at the size; for made up
  italic wider by 87/256 of the cell's height, for made up bold by 1.

## Characters that start left of their origin

Their pixels are drawn, also left of the text's start. The background of `OPAQUE` begins
where the pixels do. For made up bold it begins one pixel later. The text's extent does not change.

## Text records of an enhanced metafile

- `lpDx` is always written. If the program gave none, the steps are the character widths with
  what is rounded being the length of the rest of the text: step i = L(rest from i) − L(rest from i + 1).
- `rclBounds` is the upright cell of the text in device units, from its corner to extent − 1
  and height − 1, also for a font at an angle.
- `rclFrame` of the header is the bounds in hundredths of a millimetre, rounded to the nearest.

## Playing into another size

- The font is not scaled when its record is played. While a text is drawn, the mapping
  is the whole way from the metafile's logical units to the target's pixels, and the font is made for it as always.
- Each axis of that mapping with s pixels a unit has the window extent w = the largest power of two with s·w < 32768 and
  the viewport extent ⌊s·w⌋. The origin is on a whole pixel.
- A font without `lfWidth` is squeezed with the picture: its average width becomes
  a·kx/ky, rounded, with a the average at its height and kx, ky the scales of the picture. In
  the metric and English modes the ratio of the reference device's pixels a millimetre comes in too.
- With a world transform that turns, the font stays upright and is as large as the transform's axes are long.

## What differs on win98rw

- Characters are kept up to 250 pixels high; a larger font stays at that size. SE goes on.
- Of the 880 pictures 708 have every pixel of SE. 71 have fonts above 250 pixels, in 61 SE loses pixels of text at an angle, which
  is not copied, and the rest differ by a pixel in places.
- Text is recorded as `EMR_EXTTEXTOUTA`; SE writes `EMR_EXTTEXTOUTW`. Both play either.
- When a metafile is played into another metafile, the font is scaled on the way, as before.
