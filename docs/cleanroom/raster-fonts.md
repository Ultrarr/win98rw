# Raster fonts: which size, enlarged how, and what the text looks like

What Windows 98 makes of a request for a raster font (`.FON`): the size it
takes from the file, how it enlarges it, the bold and italic it makes up,
the metrics and widths, and the pixels of the text. Written from
documentation and from what Windows 98 SE answers and draws;
`w32/gdi32/font.c` (the choice), `enlarge.c` (the characters) and
`draw/text.inc` (the text) are written from it.

Sources: the Windows 3.x font file format in the Windows SDK, "Font
Mapping" in the Win32 SDK documentation (the mapper's penalties and their
order of size), and the measurements below.

## How it was measured

`tools/fontprb/fontprb.c` (FONTPRB.EXE) runs 2598 cases on memory bitmaps
of 32 and 8 bits per pixel: heights from −1200 to 1200, widths, qualities,
precisions, weights, styles, the calls that draw and measure, and mapping
modes. Its fonts are made up (`tools/fontprb/mkfont.py`: characters 20h to
4Fh of noise), so both systems have the same ones: one size of 16 rows,
three sizes of 10, 13 and 20, a fixed one of 12 and 20, a normal and a bold
one, an OEM one, an italic one and three high ones of 36, 130 and 300 rows. Each case logs a CRC of the answers and the pixels. It ran on
Windows 98 SE (the QuickInstall image of the [bench method](../BENCH.md))
in QEMU; `tools/fontprb/fontref.h` keeps the CRCs, and win98rw's own for
the [differences](#limits).
[How to run it](../testing/display.md#comparing-raster-fonts-with-windows-98).

Windows 98 keeps enlarged fonts in memory and prefers one that is there to
a better one that would have to be made, so the answer depends on what ran
before. Each case therefore installs a copy of the font file under a name
of its own. That preference is not copied.

A `.FON` file that Windows 98 is to accept needs 0C50h as the flags of its
FONTDIR resource and 1C30h for the fonts; with other flags
`AddFontResource` returns 0 (`tools/mkfon.py`).

## Enlargement

A pixel is repeated `sx` times across and `sy` times down.

- E is the height of the font that the request speaks of: the cell for a
  positive `lfHeight`, the cell without the internal leading for a
  negative one. `lfHeight` 0 asks for −16, in pixels in every mapping mode.
- `sy = floor((4 × wanted + E) / (4 × E))`: the next step comes when a
  quarter of E or less is missing. At least 1, at most 8. A font with less than 11
  rows without the leading takes at most that number less 3.
- With `lfWidth` 0, `sx` is `sy`, at most 5. With a width it is
  `|lfWidth|` divided by the average width, rounded (exactly one and a half
  is still 1), at least 1, at most 5, whatever `sy` is.
- `PROOF_QUALITY` never enlarges. Draft, default and the rest do.
- The output precision changes nothing for a font asked for by its name.

## The choice between sizes

The size with the lowest sum is taken, the larger of two equal ones:

| Part | Penalty |
|---|---|
| each pixel of height missing or too many | 150 |
| higher than wanted | 600 once |
| each pixel of average width missing or too many | 50 |
| each step that `sx` is less than `sy` with `lfWidth` 0 (above 5) | 300 |
| enlarged | 50, and 20 × (`sx` + `sy`) |
| `sx` and `sy` differ | 400 × the larger / the smaller (whole number); 75 more when `sy` is the larger |
| weight | 3/10 of the difference; a made up bold counts as 120 heavier than its font |

Heights are those of the enlarged font. These numbers give Windows 98's
choice in all but three of the 2598 cases; the 150, 600, 50 and the order
of the rest are the documented ones, the others were fitted.

Our choice: how the character set, the pitch and the italic weigh, and what
the font does that has not the name asked for. When the best sum of a font with the
name is above 10000, a TrueType font [takes over](large-text.md#raster-fonts) as on Windows 98. With TrueType there, a request without a known name goes to it
rather than to an enlarged raster font.

## Metrics

- Height, ascent, descent, internal and external leading are `sy` times
  the font's; the average, maximum and each character's width `sx` times.
- `tmDigitizedAspectX` is 96 × `sy` and `tmDigitizedAspectY` is 96 × `sx`,
  the wrong way round.
- `EnumFontFamilies` gives the sizes of the file only, with
  `OUT_STRING_PRECIS`, `CLIP_STROKE_PRECIS` and `DRAFT_QUALITY`.
- `GetCharABCWidths` and `GetGlyphOutline` fail for a raster font.

## Bold and italic

Both are made from the enlarged characters, bold first.

- Bold is made up when the weight wanted is 600 or more and at least 200
  above the font's. Each row is drawn again one pixel to the right, whatever the
  enlargement. Each character is one pixel wider, as are the average and
  the maximum; `tmWeight` is 300 more than the font's; `tmOverhang` is 1.
- Italic: row r (from the top) of a cell of h rows is moved right by
  (h − 1)/2 − r/2 pixels, both rounded down. `tmOverhang` is (h − 1)/2, one more with bold.
- The overhang is added once to the width of a string, to each of the
  extents of `GetTextExtentExPoint` and to each width of `GetCharWidth`. The
  background and the current position go by the width of the string.
- The background of a made up italic is moved row by row with it; its
  bottom rows start at the text's origin.

## Underline and strikeout

For a cell of h rows, ascent a and internal leading i:

- Both are h/12 rows thick, at least one.
- The underline starts at row a + 1.
- The strikeout starts at row i + 2(a − i)/3 less half its thickness
  (each division rounded down).
- With made up bold they are two pixels longer than the characters. With
  made up italic they are moved right by half the rows below their top,
  without leaning.

## Text of any font

- The raster operation of `SetROP2` is not applied to text.
- `SetTextJustification`: after k spaces the text has moved by k ×
  extra / breaks, rounded, a half down. Spaces after the last break get
  their share too.
- `GetTextExtentExPoint` with a place for the count does not write the
  extents of the characters that do not fit.
- A negative `SetTextCharacterExtra` is left out after the last character
  of a string in a raster font, not in a TrueType one.

## Limits

win98rw still answers these otherwise (FONTPRB's known differences):

- Three requests that combine a height and a width far from each other take another
  size (`w-M0-38`, `w-M26-7`, `map1-M24x7`).
- The background of made up bold text with a negative character extra is a
  pixel narrower on Windows 98 (`call7`, eight cases).

Not copied: the preference for enlarged fonts already in memory. Our own
limit: the characters of all enlarged, bold and italic raster fonts together keep at
most 128 KiB; those used longest ago are made again when needed. Characters above 255 pixels
are [not kept at all](large-text.md#how-win98rw-draws-it).
