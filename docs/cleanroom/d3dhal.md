# A display driver's Direct3D HAL

What Windows 98 SE's Direct3D asks of a display driver and what its
devices report and draw through one. Measured on 25 December 2026 in
86Box (P3B-F, Rage Pro PCI and AGP) with ATI's BASE package
(`ATI2DRAE.DRV`, a DirectX 7 driver with `DrawPrimitives2`) and with SE's
own ATIR3 (execute buffers only), DirectX 8.1 runtime. Sources: the public
[DDK callback table](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dhal/ns-d3dhal-_d3dhal_callbacks),
the public headers, `D3DPROBE` on both systems, and a logger that a probe puts
into the driver's callback tables in its own process.

win98rw's side: `w32/d3dim/hal.c` (DP2 drivers), `legacy.c` (execute
buffers), `pipe.c` and `geom.c`; see [d3d.md](../directx/d3d.md#display-driver-hal).

## The devices that each interface lists

| Interface | Devices, in order |
|---|---|
| `IDirect3D` | Ramp, RGB, HAL |
| `IDirect3D2` | Ramp, RGB, HAL, MMX |
| `IDirect3D3` | RGB, HAL |
| `IDirect3D7` | RGB, HAL |

The HAL's caps for the interfaces before DirectX 7 have dwFlags 1E3h, no
`HWRASTERIZATION` bit, and transform, clipping and lighting caps of 0. The
HEL description beside them has flags 1Fh, transform and clipping caps 1,
lighting for the four light types and `dwMaxVertexCount` 400h.
`TEXTURENONLOCALVIDMEM` is dropped when there is no nonlocal memory.

An execute-buffer driver has no DirectX 7 caps of its own. The runtime
reports `WFOG`, the DirectX 6 names of the filters, a maximum anisotropy
of 1, FVF caps 0 and texture operation caps 100Bh.

## The DrawPrimitives2 stream

- The first instruction of a context is `WINFO` with w 1 and 1.
- `BeginScene` and `EndScene` come as render state 62 (`SCENECAPTURE`), 1
  and 0, in the stream.
- `Clear` is `D3DDP2OP_CLEAR` when the driver has it.
- After a flip the surfaces of a chain have changed places. The render target must be announced
  again (`SETRENDERTARGET`) before the next draw **and before the next clear**.
  Without it BASE clears the buffer on the screen.
- BASE refuses a stream of states with a null vertex pointer. The runtime
  passes a valid one.
- `DrawPrimitives2` may answer `DDERR_WASSTILLDRAWING`; the call is repeated.

## Global state that a driver reads

BASE's Direct3D part reads `dwFlags` of the `DDRAWI_DIRECTDRAW_GBL` object.
SE has 21804020h there, plus 40h (`FULLSCREEN`) while a program holds
exclusive full-screen mode and is not minimized.

| Bit | Meaning |
|---|---|
| 20h | display driver |
| 40h | exclusive full screen |
| 4000h | emulation is up |
| 800000h | the driver is GDI's |
| 1000000h | attached to the desktop |
| 20000000h | `DDRAWI_DRIVERINFO2`; win98rw does not set it |

Without the bit 40h BASE moves pixel centres by half a pixel, unless
`3DHAL\D3DPixelCentre` says otherwise. Its default is 1. This shifted whole
pictures against SE.

BASE takes that default from the registry reply's **type**, not from the
return code: [a missing value](configmg.md#registry-replies-for-missing-values)
has to clear it.

## Attached surfaces

ATIR3 finds the levels of a texture through the attach list in the
surface's `DDRAWI_DDRAWSURFACE_LCL`, and there through `lpIAttached`, the
interface structure of the attached surface. A null pointer there means
no mipmaps, without an error.

| `dwFlags` | Set for |
|---|---|
| 1h `ATTACHED` | a surface with something in its attach list |
| 2h `IMPLICITCREATE` | surfaces that came with a chain |
| 8h `ATTACHED_FROM` | surfaces that hang on another one |
| 10h `IMPLICITROOT` | the first surface of a complex surface |

`lpAttachListFrom` lists the surfaces that this one hangs on.

## Clipping vertices that are already transformed

With `D3DRENDERSTATE_CLIPPING` on, SE clips transformed (`TLVERTEX`) triangles and
lines at the viewport before the driver sees them. In z it clips only while
the depth test is enabled. A transformed vertex with z >= 1 is then outside: a flat polygon wholly
at z = 1 is not drawn. With clipping off, or without a depth test, it is. An
untransformed vertex with z = w is inside.

The planes come in the order front, back, left, right, bottom, top. Each
plane walks the edges from the first one, gives out the cut point and then the
end of the edge, and the polygon for the next plane begins with the last
two points. Colours are cut to whole steps at every plane. The result is drawn as
triangles (i, i+1, 0). The order decides which vertex gives a flat colour and how shades
round, so a different order shows in pixels.

win98rw does not clip vertices with rhw <= 0.

- `D3DDP_DONOTCLIP` leaves these triangles alone.
- An indexed draw looks only at the vertices that its indices name. A vertex
  buffer may hold rubbish elsewhere (Rally, 3DMark2000).
- `ProcessVertices` with `D3DVOP_CLIP` keeps the clip codes with the buffer.
  Vertices outside the frustum are written as they are, and a draw from the
  buffer clips by the untransformed position.

## Filters

| `D3DTEXTUREFILTER` | Minification | Mipmaps |
|---|---|---|
| `MIPLINEAR` (4) | linear | nearest |
| `LINEARMIPNEAREST` (5) | nearest | linear |

## Execute-buffer drivers

The runtime sends all the driver's states once after the context is made, then
only changes. The source blend `BOTHSRCALPHA` goes out after the
destination blend. `LASTPIXEL` matters for lines. ATIR3 draws only the first
record of a point instruction, so each run of points is one record.

Before the first draw of a scene the runtime waits until the last flip
has taken place. ATIR3 draws into the page as it is, and without the wait the lower part
of the picture was drawn on the page still shown (Tomb Raider II).

Texture stage states become one `TEXTUREMAPBLEND`. The last pair that can be
expressed stays when a later one cannot:

| Colour of stage 0 | Alpha | Result |
|---|---|---|
| `SELECTARG1`, texture | texture | `DECAL` |
| `SELECTARG2`, diffuse | none or diffuse | no texture |
| `MODULATE` | texture or diffuse | `MODULATE` |
| `MODULATE` | `MODULATE` | `MODULATEALPHA` |
| `ADD` | any | `ADD` |
| `BLENDTEXTUREALPHA` | diffuse | `DECALALPHA` |

`ValidateDevice` returns 88760819h where the driver lacks the cap and
8876081Bh for other alpha operations. The second stage is ignored.

## BASE's bus master and the page directory

BASE keeps the descriptor table for its bus master in memory that its VxD got from
`_PageAllocate` and asks [VDD's directory view](vdd.md#the-display-directory-query) for
the physical address. An empty entry gives address 0, and the card then
reads its commands from there.

## What still differs

`D3DPROBE` gives the same lines on SE and win98rw with both drivers at 16
and 32 bits, except for:

- `DDCAPS2_CERTIFIED` and `ddsCaps` bit 40000000h, which win98rw does not report;
- a texture stage filter set to the value that SE still remembers from before an
  old render state changed it. SE ignores the call; win98rw takes it;
- the last bit of some colours where a triangle is cut at the front plane
  (`D3DPROBE /B`, "plain behind", "buffer behind").

Of its own, `IDirect3DDevice7::Load` copies level by level through the driver's Blt. SE
queues it as `D3DDP2OP_TEXBLT`; the time is the same once something is drawn.

Depth in (65535/65536, 1] goes to a display driver as 65535/65536, because the
Rage Pro takes 1.0 as nearer than 0.9 ([Porsche menu](../GAMES.md)).
