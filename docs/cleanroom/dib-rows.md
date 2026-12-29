# Which rows SetDIBitsToDevice and SetDIBits take, on Windows 98

Which rows of a DIB `SetDIBitsToDevice` and `SetDIBits` read, where they put
them and what they answer. `w32/gdi32/dib.c` (`dib_part`, `dib_part_answer`,
`dib_fits`, `set_dibits`) is written from it. The colours are in
[colours.md](colours.md).

## How it was measured

A probe (SDD.EXE, in win98helpers, `templates/qemu/dibrows`) draws small
DIBs of 1 to 32 bits whose pixels say which row and column of memory they
come from, and logs the rectangle that changed, the row and column it came
from, the answer and a checksum. The calls are random: both storage
orders, source rectangles in and outside the DIB, any first line and number
of lines, clip regions and mapping modes, onto the screen, a compatible
bitmap and DIB sections of 16 and 32 bits. It ran on Windows 98 SE in QEMU
with the Cirrus driver at 8, 16 and 24 bits and with boxv9x at 16 and 32
bits. No rule depends on the driver, the depth or the kind of target,
except the answer on the screen.

## SetDIBitsToDevice

H is the height of the DIB (`biHeight` without its sign), Y the target's
y in device units, `sy`, `cy`, `start` and `lines` as in the call. Scan
lines count **from the bottom of the picture, of a top-down DIB too**. So
the same part of the same picture is drawn in both storage orders.

1. If `start` is not 0 and larger than `sy`: n = min(`lines`, `cy`) rows
   are drawn from Y + H - `start` - n on. The y of the call is here the
   place of the whole DIB's top, whatever `sy` and `cy` are; a program that
   draws a picture in bands calls it so.
2. Otherwise n = min(`cy`, `start` + `lines` - `sy`) rows are drawn from Y
   on. If there are fewer lines than `cy` asks for, they are still at the
   top of the target, not where they would be in the whole part.

With b the scan line above the last one drawn (`start` + n in the first
case, `sy` + n in the second), the first row drawn is

- of a bottom-up DIB, row b - 1 - `start` of the memory given, the next
  ones before it;
- of a top-down DIB, row H - b + `start` of the memory given, the next ones
  after it. For `start` = 0 that is the row's place in a whole DIB. For
  bands it is not: SE reads behind the lines that the program gave.

Rows of memory outside 0 to H - 1 and columns outside the DIB are not
drawn.

**The answer** is n. On the screen, for a bottom-up DIB, it is H if
something of the DIB is drawn and 0 if nothing of it is in the part.

**Memory.** SE draws nothing and answers 0, without an error code, if not
all H rows from the pointer on can be read, also when it needs only some of
them. We ask only for those that are drawn: a bottom-up band at the end of
its memory is drawn.

**Metafiles.** An enhanced metafile records a `StretchDIBits` of a DIB
with only the part drawn. A WMF records `META_SETDIBTODEV`. On SE that
record contains just the lines given. For a short band of a top-down DIB
the call can draw rows beyond those lines, so playback on SE can differ
from the original drawing. In that case win98rw stores the drawn rows
in a smaller DIB and adjusts the destination. GUITEST 297 compares all
18 cases with direct drawing, including bands starting inside the DIB.

## SetDIBits

Scan lines count from the bottom here too: n = min(`lines`, H - `start`)
rows go to rows H - `start` - n and following of the bitmap, whose top row
is 0. The first of them is the first row of memory of a top-down DIB and
row n - 1 of a bottom-up one. H is the DIB's, also when the bitmap is
higher. The answer is n.

The call fails, with answer 0 and `ERROR_INVALID_PARAMETER`, if

- the bitmap is lower than the DIB, or
- it has another width, unless a row of both has the same number of bytes.
  Those of the bitmap are counted up to a word, those of the DIB up to a
  doubleword: 8 pixels of 32 bits go into a 16-bit bitmap of 16.

From 16 to 24 and 32 bits it repeats the lowest bit of a channel in the new
ones, as `BitBlt` does; `GetDIBits` widens in proportion.

## Wine's test

Wine's `gdi32:bitmap` expects NT's rows and answers, so it fails more often
with SE's: 349,606 failures, 347,930 before. The whole test crashes on SE.
Its six functions of `SetDIBits` and `SetDIBitsToDevice`, built as a program
of their own, ran on SE with boxv9x at 32 bits and on win98rw before and
after the change. Every line whose count changed now fails as often as on
SE. Most of the new failures are one case: a DIB of 2x2 pixels set into a
bitmap of 10x10, which SE refuses for its width.

For `SetDIBitsToDevice` with RLE8 the answers of the first 17 calls were
compared, and 16 are the same; SE draws nothing of a DIB 2 pixels wide and
answers 0, we draw it and answer 8, as before. SE crashed in the next call.

One line of the test differs from SE before and after: with a window extent
of -1, -1 the 4 pixels that Wine expects are not all there on SE.

## Asking for the format

`GetDIBits` with `biBitCount` 0 fills in the header alone, on SE and here
(seen 26 December 2026): size, planes, bits and `biCompression`, which is
`BI_BITFIELDS` for bitmaps of 16 and 32 bits a pixel. No masks come with
it, and with a `BITMAPCOREHEADER` the answer is 0. The next call with this
header, also with 0 lines, writes the three masks behind it: the bitmap's
own ones from 16 to 16 bits, else 5-5-5 or 8-8-8. The
[OpenGL drivers](opengl.md) of S3 and 3dfx learn the screen's format so.

Only the first of these calls answers with the bitmap's height. With 0 lines
and a `biBitCount` the masks and colours are written, but the answer is 0,
`biSizeImage` stays as it was, and the last error is 87. A `biBitCount` of 0
together with memory for the pixels gives 0 and 87 too, with the header as it
was. NT answers these calls, so Wine's `bitmap` test counts
[13 failures](../directx/winetest.md) here (GUITEST check 282; seen 27 December 2026
with DIB sections of 1 to 32 bits and a 16-bit screen).

## Not copied

- **Parts without a row.** If n is negative (the part begins above the
  lines given), SE draws upside down from Y upwards, with rows from outside
  the memory given. We draw nothing. The answer is SE's, n.
- **4 bits onto 24.** On a 24-bit screen or compatible bitmap, the first
  pixel of each row gets another colour of the table if the source starts at an odd
  column and the target at a column that leaves 2 when divided by 4 (47 of 9,068 calls).
