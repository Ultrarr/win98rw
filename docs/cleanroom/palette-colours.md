# Colours on the 8-bit screen, as Windows 98 matches and dithers them

Which pixel GDI writes for a colour on a 256-colour screen (and on
bitmaps compatible with it), and where DirectDraw's palette on the
primary goes. Written from what Windows 98 SE draws on the Rage Pro
BASE driver at 640×480×8, measured with PALPROBE; `w32/gdi32/draw.c`
(`static_index`, `dc_color`, `brush_tile8`), `obj.c`
(`pal_screen_index`, `RealizePalette`) and `w32/ddraw/hel.c`
(`hel_set_palette`), `draw.c` `bmp_color` and `draw/blit.inc` are written
from it.

## How it was measured

`tools/palprobe/palprobe.c` (PALPROBE.EXE), see
[testing/display.md](../testing/display.md#gdi-colours-under-a-directdraw-palette),
and CLRPROBE.EXE, see [colours.md](colours.md#how-it-was-measured).
`/D` fills an 8×8 rectangle with a solid brush for 729 RGB colours
(every channel 0, 20h, 40h ... E0h, FFh), ramps of grey, red and blue in
steps of 8, three colours away from the brush origin and three odd
colours, and reads every pixel back with `GetPixel`; it also logs
`GetNearestColor`, `SetPixel` and the same for `PALETTERGB`,
`PALETTEINDEX` and a realized 64-entry logical palette. The run without
`/D` covers DirectDraw (below).

## The static colours

The static colours are system palette entries 0–9 and 246–255:
000000, 800000, 008000, 808000, 000080, 800080, 008080, C0C0C0, C0DCC0,
A6CAF0, FFFBF0, A0A0A4, 808080, FF0000, 00FF00, FFFF00, 0000FF, FF00FF,
00FFFF, FFFFFF (RGB). Entries 10–245 belong to the program whose
palette is in the foreground and change with it, so GDI never matches a
plain RGB colour to them.

## Solid colours

Pens, text, `SetPixel`, `GetNearestColor`, flood fill keys and the
colour of a brush that is not dithered:

- A plain RGB colour equal to one of the 20 static colours takes that
  entry. Otherwise it takes the nearest of the 16 VGA colours and
  C0C0C0 (entries 0–7 and 248–255) by plain Euclidean distance, the
  lower entry on a tie (404040 goes to black). C0DCC0, A6CAF0, FFFBF0
  and A0A0A4 are taken only by an exact match.
- `PALETTEINDEX(i)` with the default palette: entries 0–9 for i 0–9,
  246–255 for i 10–19, black (entry 0) for every other i. With a
  logical palette selected: the entry where `RealizePalette` put entry
  i; an i past the palette's end counts as entry 0.
- `PALETTERGB` with the default palette: as a plain RGB colour. With a
  logical palette: the nearest entry of that palette to the colour as it
  is, in brushes, pens, text, `SetPixel` and `GetNearestColor` alike
  (PALPROBE `/W`: 56 blues 4 or 5 apart all keep their entry).
- A plain RGB colour ignores the selected logical palette.

## Dithered brushes

A solid brush of a plain RGB colour that is not a static colour is an
8×8 tile of static colours, aligned on the brush origin. Each tile
position (x, y) has a rank from 0 to 63:

    rank = 4 × R4[y mod 4][x mod 4] + R2[y div 4 mod 2][x div 4 mod 2]
    R4 = 15  7 13  5      R2 = 3 1
          3 11  1  9           0 2
         12  4 14  6
          0  8  2 10

A channel v wants 2⌊(v + 1)/4⌋ of the 64 positions, those of the lowest
ranks. For a colour whose largest channel m is at most 80h they are 80h
and the others 0. For a brighter colour, nb = 2⌊(m − 127)/4⌋ ranks
(0 … nb−1) get 0/FFh colours and the others 0/80h colours: a channel v is
FFh at ranks below ⌊(v − 127 + 2nb)/4⌋ and 0 at the others below nb, and
80h at ranks from nb up to nb + 2⌊(v + 1)/4⌋.
CLRPROBE's 1536 colours all give SE's tile, on the Cirrus and S3 screens alike.
Each position's three channels make one of the 16 VGA colours. The
average over the tile is the colour asked for (to 1/64 per channel).
Colours that are multiples of 8 below 80h, and of the 0/80h/FFh grid,
give tiles that repeat every 4 pixels.

## Bitmaps

`StretchDIBits`, `SetDIBitsToDevice`, `BitBlt` from a DIB section or a
device bitmap, and `CreateDIBitmap`/`SetDIBits` into a bitmap of the
screen's format (PALPROBE `/B`, and CLRPROBE with 1536 colours and a cube
of 33×33×33). Bitmaps are never dithered.

- With the default palette, a pixel of a bitmap with more than 8 bits
  takes the nearest of the 16 VGA colours and C0C0C0 by plain Euclidean
  distance between the upper five bits of the channels, the static
  colours' too (0, 16, 24 and 31 of 31). A tie goes to the first of: 808080, C0C0C0, the dark colours
  from entry 6 down to 1, the bright colours from entry 255 down to 249,
  black. (0, 0, 40h) is 000080h's blue, (0, 80h, FFh) is 008080h.
- With the default palette, an entry of a bitmap's colour table (1 to 8
  bits per pixel) takes the nearest of all 20 static colours, the lower
  entry on a tie: (0, 0, 40h) is black there.
- With a logical palette selected and realized, either kind of colour
  takes the nearest entry of the logical palette alone (never a static
  colour, not even for black or white), the first entry on a tie. A
  pixel of more than 8 bits is measured from the middle of its 15-bit cell
  ((v AND F8h) OR 4 per channel); an entry of a colour table and a
  `PALETTERGB` colour as they are. `SetDIBits` and `CreateDIBitmap` use the
  palette of the DC they get, too.

## Where a logical palette goes

`RealizePalette` in the foreground, measured with PALPROBE `/R` on SE's
Cirrus driver in QEMU (`w32/gdi32/obj.c`, `place`). The entries are
placed in order:

- `PC_EXPLICIT`: the hardware entry its red byte names.
- An entry without `PC_NOCOLLAPSE` and `PC_RESERVED` shares a hardware
  entry with exactly its colour: a static colour or one placed before it
  from this palette. The lowest such hardware entry counts.
- Every other entry takes the next free hardware entry, from 10 up to
  245. Nobody shares the place of a `PC_RESERVED` entry.
- When none is free, an entry takes the nearest colour there is (plain
  distance); a `PC_RESERVED` one gets entry 0.

So a palette that starts with the 20 static colours keeps its other
colours in order from entry 10. The first `RealizePalette`, and the first
after `SetPaletteEntries` or `ResizePalette`, returns the number of the
palette's entries, later ones 0. `AnimatePalette` changes only
`PC_RESERVED` entries. With `SYSPAL_NOSTATIC` only entries 0 (black) and
255 (white) are taken and the rest, 1 to 254, are free.

A bitmap in a memory DC gets the entries of the palette selected there
as if it were realized in the foreground.

### In the background

A palette selected with `bForceBackground` never changes a hardware entry
that belongs to the palette in the foreground or to one realized behind
it since then:

- Its entries share the colours that are on the screen (unless
  `PC_NOCOLLAPSE` or `PC_RESERVED`), then take the free entries: after a
  foreground palette of 64 colours that shares none, 74 to 245. The rest
  take the nearest colour.
- `RealizePalette` returns the number of entries whose place changed
  (from 0, or from its place in the foreground), so 256 black
  `PC_NOCOLLAPSE` entries behind 64 colours return 172 and behind 256
  colours 0. A palette realized in the foreground and then selected in the
  background returns 0.
- A DirectDraw palette on the primary in exclusive mode owns every entry:
  a background palette returns 0 and changes nothing.

SMACKW32 (Smacker films) realizes an all-black `PC_NOCOLLAPSE` palette in
the background before a film. When win98rw treated it as a foreground
one, StarCraft: Brood War's first mission briefing after the start stayed
black.

### What the other windows hear

PALPROBE `/W`, windows of two processes with palettes of 236 colours of
their own between the static ones:

- When a palette realized in the active window or its child changes the
  hardware palette, every top-level window gets `WM_PALETTECHANGED` with
  that window as wParam, itself, hidden, disabled and minimized ones too:
  those of the same thread during the call, the others later. Realized
  again without a change it sends nothing. `WM_PALETTEISCHANGING` is not
  sent.
- A window that is activated gets `WM_QUERYNEWPALETTE` first.
- In a window behind the active one, one that the active window owns or
  that owns it, and in the screen's own DC, `RealizePalette` gives the
  entries the places they would have in front, changes nothing in the
  hardware palette and sends nothing.
- `RealizePalette` returns the number of entries the first time in front;
  the number of its own (not static) colours the first time behind and each
  time the palette goes from behind to the front or back; 0 again.
- When the process that filled the hardware palette ends, the desktop's
  colours come back and `WM_PALETTECHANGED` names the desktop window.

InstallShield 5 paints the background of its full-screen window with a
`PALETTERGB` brush. Its colour (0, 128, 128) and one of its wizard's
picture, (0, 135, 135), are in the same 15-bit cell. win98rw measured from
the middle of the cell and took the picture's, so every place uncovered
after the picture had been shown became lighter.

Still different: a palette realized behind and then selected with
`bForceBackground` in front returns 0 on SE and keeps its places, 235 here;
in two more cases the number returned differs (235 and 52 on SE, 236 here).

## DirectDraw's palette

- In exclusive mode the primary's palette goes only into the DAC. GDI's
  system palette (`GetSystemPaletteEntries`, and the colours above)
  stays the desktop's, also after `SetEntries`.
- In normal mode entries 0–235 of the palette go into the system
  palette at 10–245; the static colours stay.
- A logical palette realized in the foreground in exclusive mode changes
  entries 10–245 and the DAC. `RealizePalette` returns the logical palette's size (256
  for a full one).

## Limits

- After a normal-mode program releases DirectDraw, SE keeps its colours
  in the system palette until something realizes a palette; win98rw
  puts the desktop's palette back (Fallout's installer leaves the
  desktop unreadable otherwise).
