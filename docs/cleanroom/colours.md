# Which pixel a colour becomes, on Windows 98

What GDI stores for an RGB colour in each drawing call at 16 and 24 bits a
pixel, which colours a one-bit bitmap has, and which entry of its colour
table a pixel becomes in a bitmap of 8 bits. The 256-colour screen is in
[palette-colours.md](palette-colours.md). `w32/gdi32/draw.c` (`point_pixel`,
`dc_color`, `bmp_color`, `own_color`), `dib.c` and `draw/blit.inc` are written from it.

## How it was measured

`tools/clrprobe/clrprobe.c` (CLRPROBE.EXE), see
[testing/display.md](../testing/display.md#comparing-colours-with-windows-98).
It draws 1536 colours (ramps of grey, red, green and blue with all 256
levels, and 512 mixed ones) with every kind of call, and reads the pixels
back as they are stored: on the screen, on a bitmap compatible with it
and on DIB sections of 16 (565 and 555) and 24 bits. Bitmaps of 1 to 32
bits a pixel go through six calls each. It ran on Windows 98 SE with four
display drivers: Cirrus GD5446 (QEMU), and in 86Box Cirrus GD5429, S3
Trio64V2 and 3dfx Voodoo 3.

In DIB sections all four machines store the same pixels in all 384 calls.
The rules below hold there and, but for the [exceptions](#what-depends-on-the-driver),
on the four screens.

## 16 bits a pixel

A colour is stored by one of two rules:

- **Rounded down.** From each channel half a step is taken (4, for six bits
  of green 2), not below 0, then the upper bits count: 128 is 15 of 31,
  4 to 11 are 0, 255 is 31. So do `SetPixel`, pens of every kind and
  their gaps, text and its background, hatches, the text and background
  colour of a monochrome bitmap or pattern, the colour that a flood fill
  looks for, and the **colour table** of a bitmap of 1, 4 or 8 bits.
- **Cut off.** The upper bits alone count: 128 is 16 of 31. So do the pixels
  of bitmaps of 24 and 32 bits.

A solid brush is a 4×4 dither of its own, for which nothing changed here.

Between RGB555 and RGB565 the new low bit of green repeats the old one in
`BitBlt`, `StretchBlt` and `StretchDIBits`. `SetDIBitsToDevice`,
`SetDIBits` and `CreateDIBitmap` leave it 0.

`WHITENESS` stores FFFFh at 555 too, the spare bit included; drawing in
white stores 7FFFh. A flood fill takes both for the same colour.

`WHITENESS` and `BLACKNESS` do not look for a colour. They set or clear all
bits of a pixel: index 255 at 8 bits, 15 at 4 and 1 at 1, whatever colour the
table has there, and all four bytes at 32 bits.

## One bit a pixel

A DIB or DIB section of one bit always has the two colours of its own
table, at every depth and in every call, stretched or not. Only a bitmap
without a table (`CreateBitmap`) takes the DC's text and background
colours. How that one is stretched is in
[paths.md](paths.md#a-stretched-monochrome-bitmap).

## 8 bits with a colour table

A DIB section of 8 or 4 bits has colours of its own, and a pixel gets one of
them. It is the same at 8 and 16 bits on the screen, in `BitBlt`, `StretchBlt`,
`SetDIBitsToDevice`, `StretchDIBits`, `SetDIBits` and as a pattern brush, with
`SRCPAINT` and `SRCAND` (the operation then works on the indexes):

- **From 16, 24 and 32 bits.** The upper five bits of each channel make a
  cell, and the cell's middle, `(v & F8h) | 4`, is looked up: the entry with the
  smallest sum of squared differences, the first one of equals. A colour that
  is in the table can so become another entry. The sixth bit of RGB565's
  green does not count.
- **From 1, 4 and 8 bits.** Each colour of the source's table is looked up as it is.
  Between bitmaps of 8 bits with equal tables (or within one) the indexes are
  copied as they are in `BitBlt` and `StretchBlt`, so a colour that is in the table twice keeps
  its index. At 4 bits it does not, it becomes the first.

A bitmap like the 8-bit screen with a logical palette in its DC follows the
same rules over the palette's entries.

SE makes a table of all 32768 cells when the colours of a destination are
new, about 0.5 s on a 486. With 256 random colours 3 of its cells hold an entry
that is not the nearest; win98rw does not copy that.

`GetDIBits` with `DIB_RGB_COLORS` does not look at the caller's colours. It writes a table:

- **To 8 bits from more.** Always the same 256 colours: red and green are 0, 32, 64,
  96, 128, 160, 192 or 255, blue is 0, 64, 128 or 255. The index is the upper 3
  bits of red, 3 of green and 2 of blue.
- **To 4 bits from more.** The 16 VGA colours. From 16 bits and more the
  upper five bits of each channel choose, from 8 bits the colour itself.
- **From fewer bits.** The source's own table and indexes. SE leaves the rest of
  the table undefined, win98rw writes zeros.

Two cases of `GetDIBits` still differ: with `DIB_PAL_COLORS` SE writes places in
the DC's palette into the table, and to one bit it chooses black or white by brightness.

The rules were measured with TO8 of win98helpers (`templates/cloud86box/h08d/to8`),
309 pictures at 8 bits a pixel and the 48 cases of `GetDIBits`; GUITEST check 280
([pixels.c](../../tests/guitest/pixels.c)) holds them.

## What depends on the driver

win98rw follows the common rules here; the drivers' own habits are not
copied:

- Cirrus at 555: white from `SetPixel`, text and one-bit bitmaps is FFFFh.
- 3dfx: the colour tables of 8-bit bitmaps are cut off instead of
  rounded in `SetDIBitsToDevice`, `StretchDIBits` and `BitBlt`; `StretchBlt`
  from RGB555 leaves the low bit of green 0; at 8 bits a pixel pens
  and hatches also take colours from the desktop's palette between the
  static ones.
- S3 and 3dfx: the gaps of a dashed pen, and on the S3 mixing pens and the
  place where a dither or a hatch starts on a bitmap compatible with
  the screen. The screen itself is as on the others.
- QEMU's Cirrus chip loses text and one-bit bitmaps on the
  screen, and the vertical place of 8×8 patterns. In 86Box the same driver
  draws them right.
