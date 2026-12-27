# OpenGL in software

`W98GL.DLL` draws OpenGL 1.1 without a card's help. It takes the place of
Windows 98's own software renderer ("GDI Generic"): its pixel formats are
there on every machine, behind those of the
[card's driver](opengl.md) if there is one. The code is in `w32/w98gl/`,
loaded at 73800000h by `OPENGL32.DLL` when a program first uses one of
its formats.

Sources: the OpenGL 1.1 specification with the specifications of
`GL_EXT_bgra`, `GL_EXT_paletted_texture` and `GL_WIN_swap_hint`, the
public headers, and what programs are told and see on Windows 98 SE,
asked with `GLPROBE.EXE` (`tools/glprobe/`) and `GLSOFT.EXE`
(`tests/glsoft.c`) in QEMU.

## Its place

To `OPENGL32.DLL` it is a client driver like a card's: it has the same
`Drv...` functions and the same table of 336 functions. What a driver
does not get told is which format a new context is for, because the
display driver keeps that for its own; so there is one more export,
`DrvCreateContextFormat(dc, format)`.

| Files | |
|---|---|
| `drv.c` | formats, contexts, the tables of functions |
| `attrib.c`, `get.c`, `matrix.c` | state |
| `vertex.c`, `array.c`, `eval.c`, `light.c` | vertices and what is computed for each |
| `clip.c`, `raster.c` | points, lines, polygons; feedback and selection |
| `span.c` | the pixels |
| `texture.c`, `pixel.c`, `image.c` | textures, pixel rectangles, the program's memory |
| `buffer.c` | colour, depth, stencil and accumulation buffers and the way to the screen |
| `list.c` | display lists |

Triangles are set up by the code of [Direct3D's rasterizer](../directx/d3d.md)
(`w32/d3dim/rast/tri.c`, built in). The pixel loops are its own: a run of
pixels goes through one pass after another (depth, colour, texture, fog,
tests, blending, dithering), each with MMX where the processor has it, and
a pass that the state does not need is left out. One colour, and colours
or a texture in 16 bits, have shorter ways.

## Pixel formats

There are 24, as on SE. `n` is the number of the driver's formats.

| Format | Colours | Depth | |
|---|---|---|---|
| n + 1 to n + 4 | RGBA, the screen's bits | 32, 16, 32, 16 | the first two one buffer, the others two |
| n + 5 to n + 8 | colour index | the same | |
| n + 9 to n + 24 | bitmaps of 24, 32, 16 and 8 bits, then 4, without the screen's own number | 32, 16 | four each: RGBA, then colour index |

All have 8 bits of stencil, an accumulation buffer, no alpha and no
auxiliary buffers. A format for a bitmap can be set only on a memory DC.
A memory DC may change its format; a window may not.

The rules of `ChoosePixelFormat` for them are SE's as far as `GLPROBE /F`
asks: [the driver's formats](opengl.md#pixel-formats) are looked through
first, and a software format is taken only when none of those will do.

`glGetString` answers as SE does (`Microsoft Corporation`, `GDI Generic`,
`1.1.0`), since programs look for these words to know what they have.

## Buffers

Buffers have 16 bits a pixel in the order of the screen, or 32 on screens
of 24 and 32 bits. On a screen of 256 colours they have 16 bits as well and
are dithered to three bits of red, three of green and two of blue on the
way to the screen: the program makes and selects the palette that the
format describes, as Windows 98 asks of it.

Drawing to the front buffer goes to a copy of the window, which is shown
at `glFlush` and `glFinish` and otherwise a few times a second.

## As on SE

Found by comparing pictures; the specification leaves these open:

- which pixels triangles, lines, wide lines and points cover;
- the order of the 4×4 dither pattern;
- feedback and `glPolygonMode`: a polygon comes out as triangles, a
  quadrilateral as its corners 1 2 3 and 3 4 1, and the edges of a
  polygon drawn as lines as line tokens.

What differs:

| | SE | Here |
|---|---|---|
| Screens of 5-6-5 bits | formats say 5-5-5 and that is what is drawn | six bits of green |
| Reading back on a screen of 256 colours | what is left after the cut to 3-3-2 | 16 bits |
| Smooth lines | half a pixel off | centred |
| `GL_MAX_PIXEL_MAP_TABLE` | 65536 | 256 |
| `glReadPixels` after `glPixelTransfer` with a scale | wrong colours | scaled |
| A new memory DC | may have the format of a deleted one with the same handle | the same |

## Speed

A Pentium MMX in QEMU, [counted in instructions](../BENCH.md),
`GLPROBE /S` in a window of 320×240 and `GLPROBE /L`, on 27 December
2026. SE / win98rw:

| | 8 bits | 16 bits | 24 bits |
|---|---|---|---|
| frames of 1000 small triangles in 10 s | 348 / 361 | 446 / 465 | 492 / 431 |
| empty frames in 10 s | 3253 / 1446 | 12582 / 12246 | 7694 / 2652 |
| frames with 200 textures in 10 s | 156 / 191 | 203 / 216 | 166 / 228 |
| one colour, million pixels a second | 7.9 / 98 | 25 / 98 | 15 / 54 |
| Gouraud, depth | 0.35 / 4.7 | 2.7 / 4.7 | 3.4 / 3.3 |
| texture | 0.87 / 4.4 | 1.1 / 4.4 | 1.0 / 5.4 |
| texture, depth, perspective | 1.1 / 1.5 | 0.97 / 1.5 | 0.95 / 1.6 |
| bilinear, depth, perspective | 0.31 / 0.94 | 0.27 / 0.94 | 0.29 / 0.98 |
| texture, blended | 0.83 / 1.7 | 0.74 / 1.7 | 0.73 / 2.2 |
| light map: bilinear, multiplied | 0.23 / 0.71 | 0.19 / 0.71 | 0.21 / 0.80 |

The way to a screen of 8 or 24 bits costs more than on SE, whose back
buffer has the screen's own bits: that is what the empty frames show. A
game that fills its window makes up for it many times.

Quake II: [GAMES.md](../GAMES.md#quake-ii-with-opengl).

## Checks

`GLSOFT.EXE` ([tests](../structure/tests.md)) checks 303 answers and pixels:
every part of OpenGL 1.1, windows, bitmaps of four depths, colour indices,
shared lists and a second thread. It passes on Windows 98 SE too, on
screens of 8, 16 and 24 bits. `make test-opengl` runs it in CI.
`GLPROBE /D` draws eleven pictures; on SE and here they differ by one step
of a colour on a screen of 24 bits.

## What is not there

- A loop for SSE; triangles are set up with x87 and drawn with MMX.
- Layer planes and pbuffers, as on SE.
- Real machines: everything above is from QEMU.
