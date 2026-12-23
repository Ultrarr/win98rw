# Image list streams

The data `ImageList_Write` puts into an `IStream` and `ImageList_Read`
takes back (COMCTL32 4.7x/5.8x, as on Windows 98). Written from the
public descriptions of the format (the `ILHEAD` structure as documented
by third-party common-control references); no Microsoft code was looked
at. Sizes, depths and what a damaged stream gives were measured on
Windows 98 SE with [CCTEST](../testing/win32.md#common-controls), which
prints every stream it writes. Used by `w32/comctl32/imagelist.c`.

## Header (28 bytes, little endian, no padding)

| Offset | Size | |
|---|---|---|
| 0 | 2 | magic `IL` (`49h 4Ch`) |
| 2 | 2 | version, `0101h`; a reader refuses any other |
| 4 | 2 | number of images |
| 6 | 2 | room for images (at least the number) |
| 8 | 2 | grow step |
| 10 | 2 | image width |
| 12 | 2 | image height |
| 14 | 4 | background colour (`COLORREF`, `CLR_NONE` = `FFFFFFFFh`) |
| 18 | 2 | the `ILC_*` creation flags |
| 20 | 8 | overlay images 1 to 4 (signed words, -1 = none); only a list with a mask has any |

## Bitmaps

Then the images as a bitmap file (`BITMAPFILEHEADER`, `BITMAPINFOHEADER`,
colour table, bits), and when the flags have
`ILC_MASK` the masks as a second, monochrome bitmap file (1 = transparent).
The images are tiled four to a row: image *i* is at column *i* mod 4,
row *i* / 4. A reader takes the column count from the bitmap's width
divided by the image width, so lists written one row wide read too. The
bitmap is as high as the *room* for images needs, not their number.

- `bfSize` counts the headers and the colour table only, not the bits: 54 with
  no table, 62 for the mask, 118 at 4 bits a pixel and 1078 at 8.
- The images keep the depth of the list. `ILC_COLORDDB` lists are written with
  the depth of the screen.

| Bits a pixel | Colour table |
|---|---|
| 1 | black, white |
| 4 | the 16 VGA colours, `C0C0C0` at 7 and `808080` at 8 |
| 8 | the 256 entries of the halftone palette |
| 16 | none, 5 bits a channel |
| 24, 32 | none |

`ImageList_Read` refuses a stream whose list header or bitmap headers
are damaged or cut short. It takes one that ends within the pixels.
