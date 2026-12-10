# Image list streams

The data `ImageList_Write` puts into an `IStream` and `ImageList_Read`
takes back (COMCTL32 4.7x/5.8x, as on Windows 98). Written from the
public descriptions of the format (the `ILHEAD` structure as documented
by third-party common-control references); no Microsoft code was looked
at. Used by `w32/comctl32/imagelist.c`.

## Header (28 bytes, little endian, no padding)

| Offset | Size | |
|---|---|---|
| 0 | 2 | magic `IL` (`49h 4Ch`) |
| 2 | 2 | version, `0101h` |
| 4 | 2 | number of images |
| 6 | 2 | room for images (at least the number) |
| 8 | 2 | grow step |
| 10 | 2 | image width |
| 12 | 2 | image height |
| 14 | 4 | background colour (`COLORREF`, `CLR_NONE` = `FFFFFFFFh`) |
| 18 | 2 | the `ILC_*` creation flags |
| 20 | 8 | overlay images 1 to 4 (signed words, -1 = none) |

## Bitmaps

Then the images as a bitmap file (`BITMAPFILEHEADER`, `BITMAPINFOHEADER`,
colour table, bits; `bfSize` is the whole file), and when the flags have
`ILC_MASK` the masks as a second, monochrome bitmap file (1 = transparent).
The images are tiled four to a row: image *i* is at column *i* mod 4,
row *i* / 4. A reader takes the column count from the bitmap's width
divided by the image width, so lists written one row wide read too.
