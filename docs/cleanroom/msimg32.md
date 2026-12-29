# MSIMG32: transparent copies and gradients

What `AlphaBlend`, `TransparentBlt` and `GradientFill` answer and draw.
Written from the published descriptions of the three functions (Windows
SDK, `wingdi.h`) and from what Windows 98 SE answers, draws and takes;
`w32/msimg32/msimg32.c` is written from it.

## How it was measured

`tools/msimgprb/msimgprb.c` (MSIMGPRB.EXE) runs every call in DIB sections
of 1, 4, 8, 16 (555 and 565), 24 and 32 bits, in windows and in bitmaps
like the screen, and logs a CRC of the pixels, the answer and the last
error. It ran on Windows 98 SE (the QuickInstall image of the
[bench method](../BENCH.md)) in QEMU with `-vga cirrus`, with a screen of 8
and of 16 bits (555 on SE's driver there).
[How to run it](../testing/display.md#comparing-msimg32-with-windows-98).

## The library

| Ordinal | Export |
|---|---|
| 1 | `vSetDdrawflag` |
| 2 | `AlphaBlend` |
| 3 | `DllInitialize` |
| 4 | `GradientFill` |
| 5 | `TransparentBlt` |

Programs import the three drawing calls by name. `vSetDdrawflag` is not
documented; ours does nothing.

## Answers

| Call | Answer | Last error |
|---|---|---|
| the destination is NULL or no DC | 0 | 6 |
| the source is NULL | 0 | unchanged |
| the source is no DC | 0 | 6 |
| a width or height of 0 | 0 | unchanged |
| a negative size: `AlphaBlend` | 0 | 87 |
| a negative size: `TransparentBlt` | 0 | unchanged |
| `BlendOp` other than `AC_SRC_OVER`, `BlendFlags` other than 0, an unknown `AlphaFormat`, or `AC_SRC_ALPHA` with a source that has not 32 bits | 0 | 87 |
| the source rectangle reaches outside its surface | 0 | unchanged |
| the destination lies wholly outside its surface | 0 | unchanged |
| the destination is hidden by the clip region only | nonzero | unchanged |
| a metafile DC | 0 | unchanged |
| `GradientFill`: an unknown mode, a bad DC, no mesh with a count above 0 | 0 | unchanged |
| `GradientFill`: fewer than two vertices | nonzero | unchanged |
| a rectangle names a vertex that is not there | 0, those before it are drawn | unchanged |
| a triangle names a vertex that is not there | nonzero, it is left out | unchanged |

SE's nonzero answers are not always 1; ours are. Our choice: `GradientFill`
without vertices answers TRUE and draws nothing, and vertices or a mesh
that cannot be read answer FALSE.

A mapping mode or window extents that turn an axis over do not mirror the
picture of `AlphaBlend` and `TransparentBlt`.

## AlphaBlend

R(v) = ((v + 128) + ((v + 128) >> 8)) >> 8 is v / 255, rounded.

- **One alpha for the picture** (`AlphaFormat` 0, a = `SourceConstantAlpha`):
  each of the four bytes becomes R(s·a + d·(255 − a)).
- **An alpha in each pixel** (`AC_SRC_ALPHA`): the source's colours are
  already multiplied by it. s' = R(s·a) for its four bytes, then
  min(255, s' + R(d·(255 − s'alpha))).
- **Between two surfaces of the same 16-bit format**, with one alpha, the
  fields themselves are mixed: a5 = (a·31 + 130) / 255, cut off, and each
  field is (s·a5 + d·(31 − a5)) / 31, rounded. The green field of 565
  counts as twice a5 of 63.
- In all other cases a surface of 16 bits is widened with zero low bits and
  the result is cut off again. A source without a fourth byte has 255 there.
- A surface of 8 bits or less takes the nearest colour of its table.
- The picture is stretched as by `StretchBlt` with `COLORONCOLOR`.

## TransparentBlt

- Pixels of the key colour are left out, all others are copied, stretched
  as by `StretchBlt` with `COLORONCOLOR`.
- On a 16-bit source the key is rounded as [`SetPixel` does](colours.md),
  on one of 8 bits or less it is the nearest colour of the table.
- The fourth byte of a 32-bit source does not count.

## GradientFill

- The corners of a rectangle are put in order before the DC's mapping. A
  mapping that turns an axis over therefore draws nothing.
- **Rectangles**: with n columns (or rows), step = (c1 − c0) / n in 16.16
  fixed point, and column i has c0 + (step·i >> 16). The right and bottom
  edges are left out.
- **Triangles** cover the pixels whose centres are inside, with the edge
  rule of `Polygon` without a pen; colours are linear between the corners.
- Only the high bytes of the 16-bit colours can be seen.
- **565** surfaces are dithered with a 4×4 pattern, those of 8 bits and less
  with an 8×8 pattern of the cube of six levels of red, green and blue.
- The pattern starts at the DC's origin: for a window at its client corner,
  so a window's gradient does not change when the window moves.

## What we do otherwise

These are SE's faults, or limits of its emulation in software. Programs do
not depend on them.

- SE ignores more than the first clip rectangle of a DIB section, and the
  source's window origin when a DIB section is copied at its own size.
- `TransparentBlt` on a 16-bit screen of SE draws some pictures in the wrong
  place, and from sources of 1 bit and 565 with wrong colours.
- When a stretched picture is clipped, SE starts its steps again at the
  clip's edge, so its pixels move. Ours stay where they are unclipped.
- SE sometimes loses the second rectangle of a mesh.
- SE clears the unused bit of 555 pixels, and writes pixels at alpha 0.
  Ours keep both as they were.
- 555 surfaces get the 4×4 dither; SE uses the coarse cube there.
- Colours of triangles differ by one step in 0.5 to 1.3 % of the pixels.
- Dithers on 8 bits differ in 2 to 6 % of the pixels, on 4 bits and 1 bit in
  about 40 %, with the same average colour.
- An information context as destination draws; we cannot tell it from a DC.
- The key against the 1×1 bitmap of a new memory DC.

`tools/msimgprb/msimgref.h` holds SE's line of each case, and ours where it
differs for one of these reasons.

## How it is made

- A DIB section of 16, 24 or 32 bits is used where it is when its clip is
  one rectangle. Every other surface goes through a canvas, a small DIB
  section in the surface's own format, a band of 16384 pixels at a time.
- The two canvases stay for the process's next call; a larger one is not
  kept. The DLL is in process memory, so they belong to one process.
- On surfaces of 8 bits or less, pixels that are not painted keep their
  index, also where two entries of the table have the same colour.

## Speed

On the 486 of QEMU (`-icount shift=5`), µs for one call, SE → win98rw.
Sources are DIB sections of 32 bits, "bitmap" is one like the screen.

| To the screen | 16×16 | 64×64 | 320×240 |
|---|---|---|---|
| 16 bits, `AlphaBlend`, one alpha | 3738 → 874 | 12708 → 10182 | 202220 → 181303 |
| the same from a bitmap | 6574 → 756 | 9068 → 6845 | 122113 → 114735 |
| 16 bits, `AlphaBlend`, alpha in the pixels | 4531 → 837 | 12260 → 9608 | 191729 → 170529 |
| 16 bits, `TransparentBlt` | 3707 → 527 | 14343 → 4653 | 111971 → 77578 |
| 16 bits, horizontal gradient | 1759 → 294 | 7419 → 1341 | 112377 → 20015 |
| 16 bits, vertical gradient | 1805 → 362 | 7424 → 1662 | 112314 → 17106 |
| 16 bits, triangle | 1872 → 642 | 5038 → 4245 | 62694 → 60454 |
| 8 bits, `AlphaBlend`, one alpha | 133814 → 732 | | 241014 → 137422 |
| 8 bits, `TransparentBlt` | 79156 → 953 | | |
| 8 bits, horizontal gradient | | | 150541 → 23335 |
| 8 bits, triangle | | | 85743 → 69188 |

Into DIB sections of 32 bits 320×240 takes 106 → 96 ms with one alpha,
95.7 → 95.7 with an alpha in the pixels, 50 → 22 for `TransparentBlt` and
3.4 → 3.0 for a horizontal gradient. No case measured is slower than on SE.
These are QEMU's instruction counts, not times of a real 486.
