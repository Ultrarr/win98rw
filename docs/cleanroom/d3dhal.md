# A display driver's Direct3D HAL

What Windows 98 SE's Direct3D asks of a display driver and what its
devices report and draw through one. Measured on 25 December 2026 in
86Box (P3B-F, Rage Pro PCI and AGP) with ATI's BASE package
(`ATI2DRAE.DRV`, a DirectX 7 driver with `DrawPrimitives2`) and with SE's
own ATIR3 (execute buffers only), DirectX 8.1 runtime. The rules marked with
other cards come from [their own drivers](#cards-compared). Sources: the public
[DDK callback table](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dhal/ns-d3dhal-_d3dhal_callbacks),
the public headers, `D3DPROBE` on both systems, and a logger that a probe puts
into the driver's callback tables in its own process.

win98rw's side: `w32/d3dim/hal.c` (DP2 drivers), `legacy.c` (execute
buffers and DirectX 5's `DrawPrimitives`), `pipe.c`, `cmd.c`, `geom.c` and `light.c`; see [d3d.md](../directx/d3d.md#display-driver-hal).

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
of 1, FVF caps 0 and texture operation caps 100Bh, with `ADD` (40h) if the
driver lists that blend. `dwDevCaps` and `dwDeviceRenderBitDepth` are the driver's own,
the depth buffer's bits are 400h. A DP2 driver's device has
`D3DDEVCAPS_DRAWPRIMITIVES2`.

`EnumZBufferFormats` gives the driver's list (`GUID_ZPixelFormats`: Savage4,
Rage 128) as it is.

## The DrawPrimitives2 stream

- The first instruction of a context is `WINFO` with w 1 and 1.
- `BeginScene` and `EndScene` come as render state 62 (`SCENECAPTURE`), 1
  and 0, in the stream.
- `Clear` is `D3DDP2OP_CLEAR` when the driver has it.
- After a flip the surfaces of a chain have changed places, and their handles went with the
  memory: the driver gets no `CreateSurfaceEx` for them again. The render target must be announced
  again (`SETRENDERTARGET`, with the other handle) before the next draw **and before the next clear**.
  Without it BASE clears the buffer on the screen.
- `IDirect3DDevice7::Load` from system to video memory is `D3DDP2OP_TEXBLT` with the handles of the two
  textures. Every level of a mipmap has a handle of its own. win98rw does so when format, size and number of levels
  are the same, else the levels go one by one through the driver's Blt. Savage4's driver copies at once and draws
  later: a texture that is loaded again within a scene shows its last picture in the earlier draws, on SE too
  (`D3DTEST /H` names it).
- BASE refuses a stream of states with a null vertex pointer. The runtime
  passes a valid one.
- `DrawPrimitives2` may answer `DDERR_WASSTILLDRAWING`; the call is repeated.
- `TEXCOORDINDEX` starts as 0 for every stage.
- On interfaces before DirectX 7 the old texture states go to the driver as render states.
  Setting a stage to the value it has sends nothing.
- A driver learns by `GUID_D3DParseUnknownCommandCallback` which function to call for a
  command that it does not know. The Rage 128's knows no `WINFO`.
- Strips and fans that need no clipping keep the program's primitive
  (indexed: `INDEXEDTRIANGLESTRIP`, `INDEXEDTRIANGLEFAN`). A clipped triangle is a
  `TRIANGLEFAN_IMM` with edge flags FFFFFFFFh and its vertices on a 4-byte boundary.

### Batches

The draw calls of a scene go to the driver together: one command buffer and
one vertex buffer of 64 KiB (1980 vertices of 32 bytes). Each call of the
driver can wait for the card, so this decides the speed: with a call for every
draw 3DMark2000 ran at half of SE's frame rate. Measured with a program that
logs the driver's calls.

| Sends what waits | Leaves it waiting |
|---|---|
| `EndScene` | `Clear` (it goes in the stream), before `BeginScene` too, `SetViewport`, render states, `SetTexture`, `Load` |
| a draw with another vertex format | a draw of another primitive, indexed or not |
| a full vertex buffer | `PreLoad`, creating a surface, `SetColorKey` |
| `Lock`, `Blt` or `GetDC` of the target, the depth buffer or a texture in use | the same on a texture that no waiting draw uses, on an offscreen surface; `Lock` of the front buffer |
| `Release` of a texture in use | `GetFlipStatus`, `GetBltStatus` |
| `SetRenderTarget`, `ValidateDevice` | `GetRenderState` |

A program's transformed vertices are copied into the buffer when there are few
of them. Above a limit between 120 and 150, whatever their size, what waits is sent and they go at once
from the program's memory. win98rw copies up to 128.
win98rw also sends the batch before every change of the surfaces that it cannot
assign to a texture, such as a mode change, and at once after a clear of the front buffer.

That the clear waits matters most. The Rage Pro's driver waits in it until the page of the last flip is on the
screen. Unreal Gold clears right after `Flip` and works out its next picture for 2.5 million
cycles before the first draw: sent at once, the clear took 2.2 million of them, sent with that draw nothing.

### Vertices that the runtime transformed

| Driver | Vertex format |
|---|---|
| with `D3DFVFCAPS_DONOTSTRIPELEMENTS` (Rage 128, Banshee) | always diffuse, specular and at least one coordinate set |
| without (Rage Pro, Savage4) | diffuse if the program's vertices have it or lighting is on; specular if they have it, or with lighting and `SPECULARENABLE`, or with fog; as many coordinate sets as the program's, or none |

A specular colour that nobody set is 0. Generated coordinates have three components on SE and
two on win98rw.

### Palettes, colour keys and managed textures

- A palette goes as `SETPALETTE` (surface's handle, flags 381h for 256 colours, the
  same handle) and `UPDATEPALETTE` with all entries. The surface callback
  `SetPalette` is not called for textures.
- A colour key goes to the surface callback `SetColorKey` with flags 8. Savage4's driver takes a
  texture's key from this call alone, and only after `CreateSurfaceEx`.
- A managed texture is copied by `D3DDP2OP_TEXBLT`, all levels at once. The Banshee's driver
  went on drawing the texture that had been in that memory before when the runtime
  copied it by itself.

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

The sides are those of the guard band in the driver's extended caps (Savage4: 2048
each way), else of the viewport. A cut point is computed from the inside vertex towards the outside
one. A coordinate that rounding still leaves outside is moved to the edge.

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

SE collects small draws with the same states into one `RenderPrimitive`, with
one buffer for their vertices, and sends only changed states before it with
`RenderState`. Draws from 12 triangles on go straight from the program's
memory, at most 84 triangles at once. win98rw collects up to 128 triangles
and lets the driver read the program's memory from 128 vertices on.

A program's own execute buffers reach a `DrawPrimitives2` driver as one call for each
`Execute`: vertices in the format 1C4h, triangles as `D3DDP2OP_INDEXEDTRIANGLELIST` (3)
with the edge flags of the program. An index of a transformed vertex
beyond the count that the program gave is not refused, in a draw call
either; only a vertex buffer has an end.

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
8876081Bh for other alpha operations. The second stage is ignored. The driver
gets `ADD` and `DECALALPHA` even if it does not list them.

- `dwhContext` of `ContextCreate` holds the interface's version on entry: 1, 2 or 3 for
  `IDirect3D2`, `IDirect3D3` and `IDirect3D7`.
- With `IDirect3DDevice7` the texture's handle goes with every draw, after the changed states.
  The Verite 1000's driver looks at a new blend only then. The older interfaces send
  it when it changes.
- One address mode for both directions goes as `TEXTUREADDRESS` alone. The Mystique's clamp
  looks different when `TEXTUREADDRESSU` and `TEXTUREADDRESSV` follow.
- A target may have another depth than the screen if the driver lists it in
  `dwDeviceRenderBitDepth` and makes the surface (Mystique, 32 bits on a 16-bit desktop).
- A texture format that the driver's `CanCreateSurface` does not handle is refused in video memory with
  `DDERR_INVALIDPIXELFORMAT` (Verite 1000).
- `DDSCAPS_MIPMAP` in video memory without that cap in the driver: `DDERR_NOMIPMAPHW`
  (Mystique).

### DirectX 5's DrawPrimitives

The drivers of the ViRGE (`S3V.DLL`) and the Mystique (`MGAXDD32.DLL`) answer
`GUID_D3DCallbacks2` with 1Ch bytes and flags 1Dh: `SetRenderTarget`, `Clear`,
`DrawOnePrimitive`, `DrawOneIndexedPrimitive`, `DrawPrimitives`. SE then draws by
`DrawPrimitives`. Its data is the context, flags 0, the pointer to a stream,
`dwFVFControl` 0 and the result. The stream is a run of

1. four words: how many states, the primitive type, the vertex type (3,
   `D3DVT_TLVERTEX`), how many vertices;
2. the states, 8 bytes each;
3. the vertices, from the next 32-byte boundary.

A record of zeros ends it. Indexed draws are expanded, with the program's primitive type; a clipped
polygon is a fan. SE uses `DrawOnePrimitive` for a draw without new states; win98rw sends a
stream for it too.

## Precision of the FPU

`CreateDevice` sets the FPU to single precision unless the program asked for
`DDSCL_FPUPRESERVE`, but only if the display driver has `DrawPrimitives2` (Rage
Pro, Banshee, also for the devices of older interfaces). With the ViRGE, the
Verite 1000 and the Mystique it stays in double precision. The Mystique's driver depends on
that: in single precision it puts every vertex at 0,0 and nothing appears.

## BASE's bus master and the page directory

BASE keeps the descriptor table for its bus master in memory that its VxD got from
`_PageAllocate` and asks [VDD's directory view](vdd.md#the-display-directory-query) for
the physical address. An empty entry gives address 0, and the card then
reads its commands from there.

## Cards compared

`D3DPROBE` on SE and win98rw in 86Box, 25 December 2026, 16 bits; also 32 bits on the
Rage Pro (BASE), Rage 128, Savage4 and Mystique. The number is the lines that differ out of about 450. The line with the caps always does
([certification](#what-still-differs)) and counts as two.

| Card | Driver | Interface | Differ |
|---|---|---|---|
| Rage Pro PCI, Rage XL | BASE | DP2 | 2 |
| Rage 128 | ATI's | DP2 | 2 |
| Savage4 | S3's | DP2 | 6 |
| Mystique | SE's | DirectX 5 | 16 |
| Rage Pro PCI | ATIR3 | execute buffers | 2 |
| Voodoo 3 | 3dfx's | DP2 | 2 |
| Voodoo Banshee | 3dfx's | DP2 | 14 |
| ViRGE/DX | SE's | DirectX 5 | 4 |
| Verite 1000 | Rendition's | execute buffers | 4 |

The Verite 2200 stops the probe on SE itself in 86Box and was not compared. SE has no
3D driver for the Rage IIc. The drivers of the Voodoo cards and the Verite let a program lock
a surface before the chip has drawn on it, on SE too: compare them with
`D3DPROBE /W`, and the Voodoo cards with `/V` as well.

## What still differs

On all cards:

- win98rw sets `DDCAPS2_CERTIFIED` and `ddsCaps` bit 40000000h
  ([why](../directx/ddraw.md)), and SE does not for these drivers;
- a texture stage filter set to the value that SE still remembers from before an
  old render state changed it. SE ignores the call; win98rw takes it;
- the last bit of some colours where a triangle is cut at the front plane
  (`D3DPROBE /B`, "plain behind", "buffer behind").

On single cards:

- Savage4: an 8-bit managed texture, which SE draws with wrong colours; the last bit of green
  in a 1024x1024 texture, after the same commands. On a 32-bit desktop SE refuses a target whose
  32-bit format is named; win98rw makes it.
- Banshee: `BLTFOURCC` in the caps, and the pitch of 32-bit textures that the driver does not
  list.
- Mystique: mipmaps in system memory or managed. SE draws black or
  fails with `DDERR_NOMIPMAPHW`; win98rw gives the driver the largest level. After `SetRenderTarget` to a
  target of 32 bits SE's picture is broken, win98rw's is right.
- ViRGE and Verite 1000: SE reports `DDSCAPS_MODEX`, for a reason not found. One
  scene that writes outside a vertex buffer's range differs.

Depth in (65535/65536, 1] goes to a driver that does not list its depth formats as
65535/65536, because the Rage Pro takes 1.0 as nearer than 0.9
([Porsche menu](../GAMES.md)). The others get it as it is.
