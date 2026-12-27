# OpenGL through the video card's driver

`OPENGL32.DLL` gives programs the OpenGL 1.1 functions and the `wgl`
functions that join OpenGL to windows. It draws nothing itself: the
drawing is done by the *installable client driver* (ICD) that comes with
the display driver, as on Windows 98. The code is in `w32/opengl32/`,
loaded at 73400000h, and `w32/gdi32/obj.c` has GDI32's four pixel format
functions, which load `OPENGL32.DLL` and hand over to it.

Without such a driver there is no OpenGL yet: `ChoosePixelFormat` fails
and programs say so. Windows 98 has a software renderer of its own for
that case; ours is [later work](#what-is-not-there).

Sources:

- the OpenGL 1.1 specification and the public headers `GL/gl.h` and
  `wingdi.h` (as MinGW-w64 has them), the Win32 SDK's pages about the
  `wgl` functions, pixel formats and `SwapBuffers`;
- ReactOS's public headers for the names and arguments of the ICD's
  functions and the order of its table of 336 entries; none of its code;
- the calls that vendors' drivers get and what programs are told on
  Windows 98 SE, seen from outside in 86Box with `GLPROBE.EXE`
  (`tools/glprobe/`) and an ICD of ours that logs its calls and passes
  them on. The drivers were ATI's for the Rage Pro and the Rage 128, S3's
  for the Savage4 and 3dfx's for the Banshee and the Voodoo 3.

What is marked "our choice" is not documented, or differs on purpose.

## Finding the driver

1. The display driver is asked with `ExtEscape(QUERYESCSUPPORT)` whether
   it knows escape 4353 (`OPENGL_GETINFO`), then with that escape. The
   input is a DWORD of 0. The answer is a DWORD 2, the driver's version
   as a DWORD and a name, in ANSI on Windows 98.
2. The name is a value under
   `HKLM\Software\Microsoft\Windows\CurrentVersion\OpenGLdrivers`. The
   value is the DLL's file name. The driver's INF writes it.
3. The DLL is loaded and its `Drv...` functions are looked up. If it has
   `DrvValidateVersion`, that gets the version from step 1 and may refuse.

| Card | Name | DLL |
|---|---|---|
| Rage Pro | `ATOGLRP9` | `ATIO9XAE.DLL` |
| Rage 128 | `ATIO9XAA` | `ATIO9XAA.DLL` |
| Savage4 | `Savage4` | `S3MICD.DLL` |
| Banshee, Voodoo 3 | `3Dfx` | `3DFXOGL.DLL`, which loads `3DFXICD.DLL` |

It happens at the first question about a pixel format, not when
`OPENGL32.DLL` is loaded, and the driver stays until the process ends.
`Drv...` functions that a driver may lack: `ValidateVersion`,
`SwapLayerBuffers`, `CopyContext`, `ShareLists`, `GetProcAddress`, the
layer functions and one of `CreateContext` and `CreateLayerContext`. A
driver without any other is not used, and the log says why (our choice).

The escape leaves GDI32 through the 16-bit display driver, and drivers
use escapes of their own for drawing too, thousands in a second. So the
buffers for an escape are cleared only as far as the previous one used
them (`drv_escape` in `w32/gdi32/drv.c`).

## Pixel formats

`DescribePixelFormat` first asks the driver for the number of its formats
(format 1, size 0, no descriptor). On SE the driver's formats come first
and 24 of the software renderer follow; ours are the driver's alone.

| Call | Answer |
|---|---|
| `DescribePixelFormat` without a descriptor | the number of formats |
| with a format out of range or a size below 40 | 0, error 87 |
| without a DC | 0, error 6 |
| `GetPixelFormat` on a window without one | 0, error 2000 |
| `SetPixelFormat` with 0 or one too many | 0, error 87 |
| without a DC | 0, error 6 |
| the window's own format again | 1, the driver is not called |
| another format than the window has | 0, error 2000 |

A format belongs to the window and not to the DC: every DC of the window
has it. We keep it as a property of the window. The descriptor given to
`SetPixelFormat` does not matter.

`ChoosePixelFormat` is described only in outline, so the rule here is
[our choice](../../w32/opengl32/format.c), adjusted until `GLPROBE /F`
got the formats that SE takes on the five cards:

- A format must be able to draw what the request names (window, bitmap,
  OpenGL) and have its pixel type. A format for windows will do for a
  request for windows and bitmaps.
- Then the least distance wins, the first of equal ones. One buffer
  instead of two, or the reverse, counts most, then a kind of bits that
  is asked for and missing altogether, a format without acceleration,
  fewer bits than asked, and least of all more bits than asked.
- `PFD_DOUBLEBUFFER_DONTCARE`, `PFD_STEREO_DONTCARE` and
  `PFD_DEPTH_DONTCARE` leave these out.

Where SE takes a format of its software renderer, we take one of the
driver's or none. Quake II on the Rage Pro is such a case.

## Contexts

| Call | Answer on SE and here |
|---|---|
| `wglCreateContext` on a window without a format | NULL, error 2000 |
| `wglMakeCurrent(dc, NULL)`, `(NULL, NULL)` | 1 |
| with a handle that is no context | 0, error 6 |
| with a window without a format, or with another one than the context's | 0, error 2000 |
| with a context that is current in another thread | 0, error 170 |
| `wglDeleteContext` of the thread's current context | releases and deletes it |
| of another thread's current one | 0, error 170 |
| `wglGetProcAddress` without a context | NULL, error 6 |
| for a name the driver does not know | NULL, error 127 |
| `wglGetDefaultProcAddress` | NULL, error 127 |
| `wglCopyContext` to a current context | 0, error 6 |
| `SwapBuffers` on a window without a format, or that is gone | 0, error 6 |
| on a memory DC | 1, the driver is not called |
| the layer functions for a layer the format does not have | 0, error 87, the driver is not called |

`wglCreateContext` calls `DrvCreateLayerContext(dc, 0)` when the driver
has it. `wglMakeCurrent` calls `DrvReleaseContext` for the thread's old
context, the same one too, and then `DrvSetContext`. `SwapBuffers` and
`wglSwapLayerBuffers` call the driver's `glFinish` first when the thread
has a context, then `DrvSwapBuffers` or `DrvSwapLayerBuffers`.

Where that `glFinish` is called from matters. ATI's driver compares the
return address with the entries of `wglSwapBuffers` and
`wglSwapLayerBuffers`: nearer than 256 bytes to one of them it only sends
what is left, otherwise it waits until the chip has drawn everything. So
the call stands in these two functions themselves. From a helper farther
away `GLPROBE /S` made 1250 frames instead of 1550, SE's number.

A handle is a place in a list with a count above it, so that the handle of
a deleted context does not come back soon (our choice).

Three calls hang or crash inside vendors' drivers on SE. Two of them fail
here instead, with error 87 (our choice): `wglShareLists` and
`wglCopyContext` with the same context twice. `SwapBuffers` on a window
whose context was never current goes to the driver as on SE, where ATI's
hangs.

## The table

`DrvSetContext` gets the DC, the driver's context and a callback. It
returns a count and that many function pointers, in the fixed order of
the 336 functions of OpenGL 1.1 (`w32/opengl32/glfuncs.h`). A driver
gives a new table through the callback whenever it likes, also inside
`DrvSetContext`: ATI's does so at almost every change of state.

- The table is copied for each context. Writing into the driver's own
  after that has no effect, on SE either.
- Functions beyond the count do nothing and return 0.
- Without a current context every function does nothing, except
  `glGetError`, which says `GL_INVALID_OPERATION`. `glGetString` is NULL.

Each exported function is a few instructions that go on to the table's
entry without touching the arguments (`glstubs.c`). The thread's place in
its own block (`fs:`) has the *distance* from the empty table to that of
its context. It is 0 in a new thread, so nothing is compared.

## Fonts

`wglUseFontBitmaps` draws each character of the DC's font black and white
and makes a display list with one `glBitmap` of it, moving on by the
character's width. The bitmap's origin is the character's on the
baseline. The program's `glPixelStore` values are put back.

## Outlines

`wglUseFontOutlines` makes a display list of lines or of solid polygons
from each character of a TrueType font (`outline.c`). SE's rules were
read from the OpenGL calls that reach the display driver's client driver:
a logging driver stood before the Rage 128's, the characters were those
of Liberation Sans, Times New Roman and a font made for this, with known
corners. The outline is `GetGlyphOutline`'s with `GGO_NATIVE`.

- **Size.** The font is taken with `lfHeight` equal to the size of its em
  square, 2048 mostly, and `lfWidth` 0. A height above 0 is that of the
  cell, so 1.0 in the lists is the height of the cell, not of the em
  square as the SDK says. The size of the program's font does not matter.
- **The list**: `glNormal3f(0, 0, 1)`, `glFrontFace(GL_CCW)`, the
  character, `glTranslatef` by its advance. `glGetError` is called before
  and after.
- **Curves** are drawn as the control points of 1, 2, 4, 8... equal parts,
  not as points of the curve. With A, B the ends of a curve and C its
  control point, the distance is |A - 2C + B| / 4, a quarter of it for
  twice the parts. The parts are doubled until it is no more than
  *deviation* (1.0 is the em square, 0 means one unit of the font), and
  no more than 0.035 whatever the deviation is: SE changes between
  0.0342 and 0.0352.
- **Points left out**: one between a curve and a curve or a line where the
  outline turns by less than half a degree. The next side counts as what
  begins there. A contour whose first point is left out begins with its
  last one.
- **Lines** (`WGL_FONT_LINES`): a `GL_LINE_LOOP` with `glVertex2fv` for
  each contour, the first point again at the end. With an extrusion each
  contour then has its loop at the back, without that repetition, and
  `GL_LINES` from front to back.
- **Solid characters** (`WGL_FONT_POLYGONS`) without an extrusion are the
  front face alone. With one there are first the sides, with
  `glFrontFace(GL_CW)`: lines are `GL_QUADS` with a normal each, curves
  are `GL_QUAD_STRIP`s with a normal for each point. Within curves it is
  that of the line between the points before and after. Two curves that
  meet at 90 degrees or more are two strips. At the end of a curve it is
  the line's normal if the two meet at less than 45 degrees, else the
  curve's own. A character whose contours go around the other way
  altogether (by their area) has the normals and `glFrontFace` the other
  way. Then come the front and the same polygons at the back.
- **Faces** are cut by GLU's tessellator with the normal (0, 0, 1) and the
  nonzero winding rule.
- **Errors.** Without a context, 0 with error 6. Everything else, a font
  without outlines or a count of 0 too, is 0 with error 8 after
  `glDeleteLists` of what was made.

With the same font file all calls are the same as SE's, up to the last
digits of a few normals.

Different on purpose or by the fonts:

- `wglUseFontOutlinesW` works for the characters of the ANSI code page. On
  SE it makes empty lists with wrong metrics.
- A DC with a mapping mode does not change the size. On SE it does.
- SE makes bold and italic from the regular file where there is no other.
  Here Liberation's own bold and italic files are used.

## GLU32

`GLU32.DLL` has the 52 functions of Windows 98's GLU 1.2. The code is
SGI's own GLU, which SGI published and Mesa keeps (`scripts/glu.sh`,
[THIRD_PARTY.md](../../THIRD_PARTY.md)). It is loaded at 73600000h and
stands on `MSVCRT.DLL` and `OPENGL32.DLL`. Ours, in `w32/glu32/`:
`gluErrorUnicodeStringEXT`, which is Windows' own, and `gluGetString`,
which says `1.2.2.0 win98rw` and `GL_EXT_bgra` as SE's says its version.
Mipmaps of three dimensions are OpenGL 1.2's and are left out.

Compared with SE by the calls that reach the driver: the matrices,
`gluProject` and `gluUnProject`, spheres, cylinders and disks in all
styles, polygons with every winding rule, with edge flags and as
boundaries are the same, up to the last digits. Not the same:

- `gluBuild2DMipmaps` scales a picture whose sides are not powers of two
  with other samples, so its texels differ a little, and it gives the
  driver bytes where SE gives it 16-bit values. Sizes and errors are the
  same.
- NURBS surfaces are cut into other triangles.
- Some texts of `gluErrorString` are worded otherwise;
  `gluErrorUnicodeStringEXT` gives the text, on SE an empty one.

## What the drivers need from the rest of the system

- **[QT_Thunk](win16-thunks.md#2-kernel32-the-32---16-side)** (ATI): the
  16-bit half calls flat code of the 32-bit half and reads the caller's
  registers from its stack frame.
- **[Surfaces with a role](../directx/ddraw.md#what-no-driver-changes)**
  (ATI): a full-screen window's back buffer is made as a lone
  `BACKBUFFER` in video memory through `IDirectDraw`. When that failed the
  Rage 128's driver went on in software, a hundred times slower.
- **[Copies to the window](../directx/ddraw.md#clippers-and-windowed-programs)**
  (ATI): a frame is a `Blt` from video memory through the window's
  clipper. It must be the chip's copy.
- **`GetDIBits`** (S3, 3dfx): with 0 lines and `biBitCount` 0 it fills in
  the header with `BI_BITFIELDS` for 16 and 32 bits a pixel, and the next
  call, still with 0 lines, writes the masks.
- **Cheap escapes** (3dfx): hundreds of `ExtEscape` calls for each frame.
  GDI32 copies up to 264 bytes past the program's count, clears only what
  the last call left, and looks for a [moved screen](3dfx.md#4-the-screen-moves)
  only when the address in the PDEVICE has changed.
- **A cheap `IsBadReadPtr`** (ATI): called for every vertex. It and
  `IsBadWritePtr` [touch one byte of each page](../testing/win32.md#isbadreadptr-and-isbadwriteptr).
- **An empty `DEVMODE` that fails** (3dfx):
  [ChangeDisplaySettings](../testing/display.md#changing-the-mode).
- **DirectDraw's inner structures** (ATI): the `lpLcl` behind the
  interface pointers of the object and of its surfaces.
- **Memory** (Banshee): 3dfx's driver takes 85 MB in blocks of up to
  16 MB. With 64 MB of memory the swap file needs the room.

## Checks

`GLTEST.EXE` with the driver `GLTICD.DLL`, both ours, run in CI over the
hand-made display driver `W16DISP.DRV` (`make test-opengl`,
[BUILD.md](../BUILD.md#focused-builds-and-tests)): how the driver is
found, formats, contexts in two threads, the table and its change, the
order of the driver's calls and the errors above, characters as lines
and polygons, GLU's tessellator, a cylinder and a scaled picture. `GLTEST /T /N` checks a
display driver without OpenGL.

With the vendors' drivers in 86Box (a Pentium MMX), on SE and here, on
26 and 27 December 2026:

- `GLPROBE /D` draws the same on all five cards. On the Savage4 textures
  differ in the last bits; the text of `wglUseFontBitmaps` differs on the
  Rage 128 and the 3dfx cards.
- `GLPROBE /S`, frames of 1000 triangles in 10 s in a window:

  | | Rage Pro | Voodoo 3 | Savage4 | Banshee | Rage 128 |
  |---|---|---|---|---|---|
  | SE | 1235 | 1922 | 2240 | 1739 | 1558 |
  | win98rw | 1241 | 1819 | 2337 | 1845 | 1538 |

- Quake II 3.24, the time demo `demo1` in 640×480×16, is in
  [GAMES.md](../GAMES.md#quake-ii-with-opengl), Half-Life and Unreal Gold
  [below it](../GAMES.md#half-life-and-unreal-gold-with-opengl).

## What is not there

- A software renderer for cards without a driver, and the 24 formats of
  Windows 98's one.
- `GLPROBE` differs in the text of two drivers, as above.
- The Banshee shows Quake II as coloured stripes in 86Box, on SE too.
- Real cards: everything above is from emulators.
