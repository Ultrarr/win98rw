# D3DIM.DLL: Direct3D Immediate Mode

Stage DX-6 of [plan.md](plan.md). Sources: `w32/d3dim/` (core),
`w32/d3dim/rast/` (software rasterizer), the header shared with DDRAW
`w32/lib/w98d3d.h`, the test `tests/d3dtest.c`. Written from the DirectX
SDK documentation (3–7), the DDK documentation and headers for
DrawPrimitives2, and observed behaviour. No Microsoft code was looked at
([CLEANROOM.md](../CLEANROOM.md)).

## What is there

- The interfaces of every Direct3D version up to DX7: `IDirect3D`/`2`/
  `3`/`7`, devices `IDirect3DDevice`/`2`/`3`/`7`, execute buffers (DX3),
  viewports 1/2/3, materials and lights 1/2/3, textures
  `IDirect3DTexture`/`2` (handles, `Load`, `PaletteChanged`), vertex
  buffers 1/7 (`ProcessVertices`, strided too), DX7 state blocks, DX5/6
  `Begin`/`Vertex`/`End`.
- Enumeration: `EnumDevices` (DX3: Ramp, RGB; DX5: Ramp, RGB, MMX; DX6 and DX7:
  RGB; with a driver its HAL after RGB),
  `FindDevice`, `EnumZBufferFormats` (16, 24+8, 32 bits),
  `EnumTextureFormats` (565, 1555, 555, 4444, 8888, X888, PAL8).
- Geometry for devices without T&L: matrices, lighting (directional,
  point and spot lights, materials and `COLORVERTEX`, specular with a
  local viewer), vertex fog (linear, EXP, EXP2, range-based), clipping
  to the view frustum and up to 6 user clip planes, vertex blending with
  up to 4 matrices, texture coordinate generation (camera-space normal,
  position and reflection vector) and texture matrices (`COUNT1`–`4`,
  `PROJECTED`).
- Software rasterizer: perspective-correct textures, point and bilinear
  sampling, mipmaps (nearest and linear between levels, LOD bias,
  `MAXMIPLEVEL`), WRAP/MIRROR/CLAMP/BORDER addressing, cylindrical
  wrapping (`WRAPn`), a chain of 8 texture
  blending stages (2 textures at once), Gouraud and flat shading,
  specular, fog (vertex and table), 16- and 32-bit Z buffer with all
  comparison functions, W buffer, stencil (15+1 and 24+8 depth surfaces,
  all eight operations, masks), alpha test, blending with all factors, texture
  colour key, face culling, wireframe and point fill modes, lines and
  points.
- [FourCC textures](ddraw.md#fourcc-textures-in-system-memory) (YUY2, UYVY,
  DXT1 to DXT5) are not listed and not drawn, as on Windows 98 SE: a primitive
  with one succeeds without drawing, then `EndScene` returns
  `D3DERR_SCENE_END_FAILED`; `ValidateDevice` returns `DDERR_INVALIDPARAMS`.
  `Load` converts DXTn to RGB.
- Managed textures (`DDSCAPS2_TEXTUREMANAGE`): priorities, `SetLOD`,
  `PreLoad`, `EvictManagedTextures`, see "Texture memory" below.
- Render targets: 8 bits with a palette (all three devices), 16 (565,
  555), 24 and 32 bits in system and video memory, including the back
  buffer of a flip chain.
- The Ramp device lights in grey (`D3DLIGHTINGMODEL_MONO`): a light's
  intensity is the luminance of its colour, which scales the material.

## Layers

```
 game
  |  COM: IDirect3D 1/2/3/7, devices 1/2/3/7, viewports, lights,
  |       materials, textures, vertex and execute buffers
  |          (d3d.c, device.c, draw.c, block.c, vbuf.c, old.c,
  |           objects.c, texture.c, exec.c)
 core: states, translating old states to DX7 (state.c), geometry
  |    (geom.c, light.c, sse.c), drawing (pipe.c), DP2 commands (cmd.c)
  |  D3DHAL_DRAWPRIMITIVES2DATA: D3DDP2OP_* commands + TL vertices
 driver (struct d3d_driver): D3DDEVICEDESC7 and DDK callbacks
  |  ContextCreate/Destroy, DrawPrimitives2, ValidateTextureStageState,
  |  CreateSurfaceEx, DestroySurface
 software rasterizer (rast/): sw.c DP2 parsing and state validation,
    tri.c triangles (W98GL.DLL's too), num.c its arithmetic,
    tex.c textures, span.c short pixel loops, mix.c the loop for the other
    states, filter.h four channels at once
```

The diagram shows the software path shared by RGB, MMX and Ramp.
A display driver's HAL branches off at pipe.c after geometry
processing: `hal.c` for DrawPrimitives2 drivers, `legacy.c` for
execute-buffer drivers. All paths use the DDK structures.

## Display driver HAL

With a hosted display driver and `W98RW_DDHAL=1`, DDRAW exposes the
current DDHALINFO and DirectDraw global object through the private
`W98RW_DDDriver3D` export. Keep `W98RW_D3DHAL` and the `SoftwareHAL`
registry value off. The explicit software option changes where DirectDraw
allocates textures, so it excludes the native path.

`hal.c` takes a driver that answers the DirectX 6 and 7 callback tables
and draws through `DrawPrimitives2`, such as ATI's BASE package. It
keeps the driver's context, announces textures and render targets, and
repeats a call that answers `DDERR_WASSTILLDRAWING` for up to 5 seconds.
In `D3DHAL_DRAWPRIMITIVES2DATA` the answer has the place of `dwVertexSize`,
so each repeat sets the vertex size again.

`legacy.c` takes the others. It checks the driver's global data, caps
and callback tables before offering IID_IDirect3DHALDevice, and uses the execute-buffer
interface in the [DDK callback table](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dhal/ns-d3dhal-_d3dhal_callbacks)
and [public d3dhal.h declarations](https://github.com/tpn/winsdk-10/blob/master/Include/10.0.14393.0/um/d3dhal.h).
ATIR3 and the Verite 1000's driver supply RenderState and RenderPrimitive only.
The drivers of the ViRGE and the Mystique have DirectX 5's
[DrawPrimitives](../cleanroom/d3dhal.md#directx-5s-drawprimitives), and
`legacy.c` draws by it. COM and the CPU geometry pipeline stay in D3DIM.
The driver receives DDRAWI surface interfaces for the target, optional
depth surface, instruction data and packed D3DTLVERTEX stream. Texture
handles belong to the context. DDRAW publishes the attached palette
and colour table for indexed surfaces. On this path DD blits clear the target and
depth buffer. Driver errors propagate to the caller.

The rules of Windows 98 SE that both follow are in
[A display driver's Direct3D HAL](../cleanroom/d3dhal.md).

This is a subset of the [hardware stage](plan.md#dx-7-hardware-3d).
It was compared on [ten cards and drivers](../cleanroom/d3dhal.md#cards-compared) in 86Box, with targets
of 16 and 32 bits. On a driver before `DrawPrimitives2`, switching
to another render target makes a new driver context. A successful HAL enumeration alone says nothing about the
pixels. `D3DPROBE.EXE` lists the devices with all their caps and draws
small scenes; its log is compared with Windows 98 SE line by line. They
give SE's lines except for
[known differences](../cleanroom/d3dhal.md#what-still-differs). `/B` draws only
the scenes with clipped vertices and vertex buffers, `/W` waits before it reads a picture, `/V` validates
one texture stage (the Banshee's driver crashes SE on the second).
[Games](../GAMES.md#direct3d-games-on-the-rage-pro-pci) run on both drivers.

Run `D3DTEST /H` on a 16-bit desktop. It requests the HAL by GUID,
checks a triangle crossing the right viewport edge on a 512x128 target,
overlaps two panels with a local 16-bit Z buffer, then draws green on
blue and white modulated with a red texture. Readback checks both sides
of the crossing triangle for coordinate wrap, the background and overlay
with depth writes on, and the centre and corner for the last two draws.
On win98rw this mode rejects the software HAL.

On the PMMX Rage Pro, with LESSEQUAL, a panel at Z=1 hid another at
Z=0.9. The green pixel at (64,64) and the red pixel at (240,64) both
read 83E0. For a driver that does not list its depth formats both paths cap the driver's copy of valid
vertex depths at 65535/65536 when a Z buffer is attached. The same
readback now gives 83E0 and FC00. With clipping on, a panel of transformed
vertices at Z=1 is not drawn at all, as on Windows 98. Depth clipping, depth clears and software
rasterisation are unchanged.
See [the Pentium MMX comparison](../GAMES.md#rage-pro-direct3d-on-pentium-mmx)
for driver traces and the limitations seen in games.

## How D3DIM is linked to DDRAW

`D3DIM.DLL` is a separate library (base 6C000000h, private to each
process, like `DDRAW.DLL` at 6A000000h). DDRAW loads it on the first
`QueryInterface` for a Direct3D interface (`LoadLibrary("D3DIM.DLL")` and
the `W98RW_D3DHooks` export); programs without Direct3D do not load it.

- `IDirectDraw*::QueryInterface(IID_IDirect3D*)` → `ddraw_qi`: one
  Direct3D object per DirectDraw object; `IDirect3D7` is given only from
  `IDirectDraw7`, the old ones only from the old ones.
- `IDirectDrawSurface*::QueryInterface` with a texture IID or a device
  GUID (this is how DX3 creates a device) → `surface_qi`.
- A device answers `QueryInterface` for the interface it was created with
  through its older interfaces too (LEGO Rock Raiders goes from
  `IDirect3DDevice2` back to `IDirect3DDevice3`).
- Destroying a surface or a DirectDraw object → `surface_gone`,
  `ddraw_gone`.

In the other direction DDRAW exports `W98RW_DDSurfaceLcl` (interface →
`DDRAWI_DDRAWSURFACE_LCL`), `W98RW_DDSurfaceStamp` (changes when the
pixels, colour key or palette change), `W98RW_DDSurfacePalette`,
`W98RW_DDSurfaceLost` and `W98RW_DDSurfaceManaged` (priority and level
of detail of a managed texture). `W98RW_DDSurfaceChanges` points to four counters
(`struct w98rw_ddchanges`):

| Counter | Moves with | What holds while it stands still |
|---|---|---|
| `surfaces` | a surface lost, restored, gone or in other memory (a flip), another colour key, palette, mipmap chain, priority or level of detail | what the driver was told of the render target and the depth buffer |
| `moved` | the same, but not a flip or a new place of a buffer that is no texture | the driver's handle of a texture that it draws from directly |
| `textures` | `moved`, and new pixels in a texture | our copy of a texture that the driver cannot take |

`ours` is not 0 while Direct3D works on its own copies, which do not count in `textures`.
New pixels must not cost more than that: Unreal Gold puts about 100 small light maps
into video memory between the 700 draw calls of a frame.
`W98RW_DDSoftwareHAL` supplies the
same software HAL setting used by DirectDraw's `GetCaps`.

The software driver knows surfaces (textures, targets, Z buffers) by the DX7
handle `lpSurfMore->dwSurfaceHandle`: the core assigns it on first use
and tells the driver through `CreateSurfaceEx`. The same number serves as
the `D3DTEXTUREHANDLE` in DX3/5 (our choice). Released handles form a
free list. `SwapTextureHandles` exchanges two live bindings in place,
so an unrelated free handle stays free.

## DP2 commands

All drawing of all versions goes one way: states, viewport, clears and
primitives become DrawPrimitives2 commands.

- `Clear` clips rectangles to the viewport and appends them directly to
  the command buffer. Lists that exceed 64 KiB continue in a new command
  after the driver processes the previous batch.
- Each batch of an indexed draw carries the same vertex stream. For
  transformed vertices the core copies list indices directly to the
  command buffer and expands strips and fans there.
- States: `RENDERSTATE` and `TEXTURESTAGESTATE` are sent only when the
  driver has a different value (the core remembers the driver's values in
  `lpdwRStates`); consecutive ones are merged into one command.
- The core translates old states (DX3/5) to DX7: `TEXTUREHANDLE` and
  `TEXTUREMAPBLEND` into stage 0 (a table for DECAL, MODULATE,
  DECALALPHA, MODULATEALPHA, COPY, ADD), `TEXTUREADDRESS`, the
  `TEXTUREMAG`/`MIN` filters, `WRAPU`/`V`, the lighting states into
  render states.
- The program's TL vertices (`D3DFVF_XYZRHW`) go to the driver as they
  are, from the program's memory (`D3DHALDP2_USERMEMVERTICES`), with the
  program's primitive.
- Untransformed vertices go through the geometry into our TL vertices
  (two pairs of texture coordinates); triangles entirely inside go as an
  `INDEXEDTRIANGLELIST2` command, those crossing the boundary are
  clipped.
- The software driver gets each draw call right away (our choice: it gains
  nothing from batching, and the program may lock the target at any
  moment). For a display driver the draw calls of a scene
  [gather in one batch](../cleanroom/d3dhal.md#batches), and DDRAW tells D3DIM before it
  touches a surface that the batch uses (`surface_use` in
  `w32/lib/w98d3d.h`).
- Small draws of transformed vertices take a short way (`pipe_draw_short`): from a vertex
  buffer (3DMark99, Unreal Gold) or from the program's memory when none needs
  clipping (Need for Speed III), by indices or in their order. While target and textures are
  ones the driver knows, only the vertices in use and the indices go behind
  those that wait. When nothing at all is new since the last such call (`same`, cleared by every
  state, target and flush) the states are not looked at either. A W buffer, which Unreal Gold
  asks for where the card has one, takes this way too: its range is worked out again only when
  the projection changes. Everything else goes through `pipe_draw`. `t_buffers` in D3DTEST
  draws one scene both ways, with new pixels, W buffers and other states in between, and
  compares the pixels.
- A flip moves the surfaces' handles together with their memory (`flipped` in
  `w32/lib/w98d3d.h`) while every device is the display driver's: it knows both pages already.
- `SetTextureStageState` with a value that is already set returns after one
  comparison with `settled`: 3DMark99 calls it 17,000 times a frame, about 100
  of them with something new.

## State blocks (DirectX 7)

As Windows 98 SE with DirectX 8.1 does it (D3DTEST runs the same checks
there):

- Between `BeginStateBlock` and `EndStateBlock` the `Set` calls and
  `LightEnable` go into the block and leave the device as it is.
  `MultiplyTransform` changes the device and is not recorded.
- `D3DSBT_ALL` holds the transforms, the material, the viewport, the clip
  planes, the textures, the lights and the render and stage states of the
  other two types. `D3DSBT_PIXELSTATE` holds its render states and all
  stage states, `D3DSBT_VERTEXSTATE` its render states, `TEXCOORDINDEX`,
  `TEXTURETRANSFORMFLAGS` and which lights are on. The lists of render
  states are in `block.c` (`block_pixel`, `block_vertex`).
- `SetLight` and `LightEnable` are recorded apart. A block made by
  `CreateStateBlock` knows the lights there were then, and `Capture` adds
  none. A recorded light that the device does not have makes `Capture`
  return `D3DERR_LIGHT_SET_FAILED`.
- A block has no reference to its textures. If the program releases one
  for good, ours forgets it and `Apply` sets no texture (our choice:
  Windows keeps the pointer).
- `Capture` and `Delete` of an unknown block return
  `D3DERR_INVALIDSTATEBLOCK`. So does `Apply` here; Windows reads through
  the bad handle and can crash.

## Geometry

- Matrices are row-major, as in D3D: `clip = v · World · View · Proj ·
  F`, where F converts the DX3/5 viewport into a common form
  ([what they answer](#answers-as-on-windows-98-se)).
- Up to 8 lights in one pass, with no limit on how many are enabled
  (`dwMaxActiveLights` = 8 in the caps).
- A draw goes through in parts of 64 vertices: positions and clip codes
  (`geom_transform`), then colours, fog and the other coordinates
  (`geom_shade`), so that the second step finds the vertices in the
  processor's cache. While all vertices so far are outside one plane, the
  light waits; if that stays so, there is none.
- Positions keep Windows 98 SE's order of steps, in single precision: the last
  digits decide about edges (D3DPROBE). While the FPU divides by w, the clip
  test and the copies of texture coordinates and unlit colours (`CARRY_*`) are made.
- A world and view matrix that only turns, moves and scales evenly leaves
  angles as they are. The lights and the viewer are then brought to the
  model (`lights_turn`), and no vertex and no normal goes through a matrix for
  the light; a new world matrix costs that once. Directional lights without
  highlights and `NORMALIZENORMALS` go with any matrix. For other matrices, blended
  vertices and generated coordinates the vertices are brought to camera space
  first, 32 at a time, and take the same loops.
- The material and the 255 steps of a colour are multiplied into the lights'
  colours once (`lights_colour`), also for a vertex's own diffuse colour
  (`tint` 1). With other sources from the vertex (`tint` 2) the products are
  made for each vertex. The second colour as the specular source, the
  default of DirectX 7, only counts while there are highlights.
- `light_far` takes directional lights, `light_high` those with highlights;
  other lights go one after the other through 32 vertices (`struct lit`).
  `1/x` and `1/√x` come from a table and one step of Newton's method, `x^p` from a table for each
  power (`struct gloss`), looked up by the square of x, which needs no root.
- With SSE (`sse.c`: only in the Pentium II build, on a Pentium III or later when the system keeps its registers)
  positions, lights and linear fog are worked out for four vertices at a time, by the same steps.
  The positions have the same bits. Draws of fewer than four vertices, a
  clip volume with a side inside the viewport, and `tint` 2 take the x87 loops.
- Clipping: exact in z (near and far planes), in x and y with a guard
  band: a triangle is clipped only if it goes far outside the viewport
  (the rasterizer accepts coordinates up to ±8192); the rasterizer cuts
  the rest by scanlines. Sutherland–Hodgman algorithm.
  Transformed vertices are clipped at the viewport, and in z while the depth
  test is on, in [Windows 98's order](../cleanroom/d3dhal.md#clipping-vertices-that-are-already-transformed).
- Vertex order for flat shading: the first vertex of the triangle; in a
  strip the odd triangles are (i, i+2, i+1); in a fan (i+1, i+2, 0).
- User clip planes (`SetClipPlane`, `CLIPPLANEENABLE`, DirectX 7) are
  given in world space; the core turns them into clip space once per
  change (the inverse of view · projection · fix-up times the plane), so
  each vertex costs one dot product per plane. A vertex outside plane i
  gets clip code bit 6 + i (the codes are 16 bits wide), and the
  Sutherland–Hodgman pass cuts against those planes like the frustum's.
- Vertex blending (`VERTEXBLEND` 1–3 weights, `WORLD1`–`3`): the
  position and the normal are the weighted sums of each matrix's
  (world_k · view, its inverse transpose), the last weight is 1 minus
  the others; weights missing from the vertex count as 0.
- Texture coordinates: for stage 0 and 1 the core makes the coordinates
  from the set `TEXCOORDINDEX` names, or generates them (camera-space
  normal, position, reflection vector R = 2(E·N)N − E with E towards the
  eye, (0, 0, −1) without a local viewer), as the vector (x, y, z, 1) or
  (u, v, 1, 0); `TEXTURETRANSFORMFLAGS` multiplies it by `TEXTUREn` and
  keeps `COUNTn` elements. Our vertices then carry stage n's
  coordinates in set n, and the core tells the driver so
  (`TEXCOORDINDEX` = n for our vertices, the program's own value for its
  transformed vertices).

## Rasterizer

- Each mipmap level has a DDRAW stamp. With an unchanged layout, a
  pixel edit refreshes just the affected level of the ARGB copy and
  marks its 16-bit copy for conversion on demand. Changes to the layout
  or the top-level stamp of a keyed or indexed chain refresh all active
  levels, even when `SetLOD` skips the top. A colour-key texel becomes
  0x00000000, no other texel looks like that, and the pixel loop checks
  the key with one comparison.
- Triangle: plane equations for each attribute needed (z, colours,
  specular, fog, u/w, v/w and 1/w), scanlines from top to bottom, pixel
  centres at integer coordinates and the top-left rule: an edge shared by
  two triangles is not drawn twice (D3DTEST checks this).
- Fixed point in the loops: colours 8.16, texture coordinates 16.16 in
  texels, depth z·2³⁰. The values at the start of a scanline are
  computed in float and clamped to the valid range at both ends of the
  scanline, so the loops do no checks.
- Perspective: exact u, v every 16 pixels, linear in between (one
  division per 16 pixels). Triangles with equal w are drawn without
  perspective.
- Mipmaps: the levels are the surfaces attached with `DDSCAPS_MIPMAP`
  (`lpAttachList` of the surface, the way the DDK gives them to a
  driver); all of them are converted together and again when any of
  them changes. The level of detail is log2 of the larger of the two
  texel gradients (along x and along y) plus `MIPMAPLODBIAS`; at or
  below 0 the magnification filter applies, above 0 the minification
  filter. `D3DTFP_POINT` takes the nearest level, `D3DTFP_LINEAR` the
  two around it and blends them, `MAXMIPLEVEL` is
  the largest level used. Without perspective the level of detail is
  the same for the whole triangle; with perspective it is computed at
  the start of every 16-pixel piece (our choice), so the specialised
  loops work with the point mipmap filter too.
- `WRAPn` (cylindrical wrapping of coordinate set n): before the planes
  are computed, the coordinate of the second and third vertex moves by
  whole turns to within half a turn of the first vertex's.
- W buffer (`ZENABLE` = `D3DZB_USEW`): the depth stored is
  (w − wnear) / (wfar − wnear), exact at the ends of each 16-pixel piece
  and linear in between, like the texture coordinates; the specialised
  depth loops need no change. The core sends wnear and wfar
  (`D3DDP2OP_WINFO`) from the projection matrix: w where z/w is 0 and
  where it is 1.
- Stencil: with it on, the order is the
  one the SDK describes: texture stages, alpha test, stencil test, depth
  test, then the operation for the outcome (`STENCILFAIL`, `ZFAIL` or
  `PASS`) through `STENCILWRITEMASK`; without it the depth test comes
  first (cheaper).
- Pixel loops, four kinds. The choice is made when the state changes, and
  once more for each triangle:
  - 198 short loops from one macro (`span.c`) for the common cases:
    565/555/32-bit or 8-bit palettized target; no Z, or 16-bit Z
    LESS/LESSEQUAL with or without writes; no texture, texture × vertex
    colour, or texture only (WRAP, power of two, point or bilinear
    sampling with both filters alike, nearest mipmap level); no blending,
    alpha, additive, or alpha test without blending. Bilinear ones exist
    for the 565 and 32-bit targets. A white triangle with "texture ×
    colour" takes the "texture only" loop (the multiplication is done so
    that on white the result is the same).
  - `mix_run` (`mix.c`) for what they leave out: specular colour, fog,
    mirrored and clamped textures, the linear mipmap filter, one bilinear
    and one point filter, every blend factor, depth and alpha comparison,
    bilinear on 555 and 8-bit targets. All four channels go through
    together: words of an MMX register, or two pairs of 16 bits in the 486
    build, with the same results (`filter.h`). Twelve copies have their
    flags built in: a 565 target with depth, with and without a texture, a
    bilinear one, specular colour and fog. The others test the flags for
    each pixel. With MMX the copies also draw a plain "texture × colour"
    on such a target, where they are quicker than the short loop.
  - `pass_span` (`pass.c`) for several texture stages, all texture
    operations, stencil, 32-bit depth, border colours, textures whose sizes
    are not powers of two and 24-bit targets. It takes up to 32 pixels at a time and
    makes one pass over them for each part of the work: depth and stencil,
    fetching texels, each stage, alpha test, fog, blending, the write.
    `pass_pick` chooses the passes once a triangle and leaves out what
    nobody reads: the alpha of a stage nothing uses, vertex colours that do
    not take part, all colour work of a face that changes only the stencil
    (`ZERO` + `ONE`, shadow volumes). Pixels that failed the tests are
    dropped before the texels are fetched. The arithmetic is MMX, or two
    pairs of 16 bits in the 486 build (`filter.h`).
  - `span_generic`, the plain C version of all of it, as the reference
    (`W98RW_D3DSPAN=generic`). `pass_span` gives the same pixels, depth and
    stencil bit for bit. That was checked on 200,000 random spans with every
    operation, target and depth format, in both builds.
- `mix_run` rounds once per channel and operation, `span_generic` keeps
  8.16 longer. On 100,000 random spans the depth buffers were the same and
  no channel of a 16-bit target was more than two steps off (9 % of the
  pixels one step, 0.03 % two). An alpha test at the very threshold can
  come out differently for a pixel.
- Bilinear filtering in the specialised loops uses the generic loop's
  arithmetic (9-bit weights, two channels per 32-bit multiply), so both
  give the same pixels. In the Pentium MMX and Pentium II builds
  (`CPU=pmmx`, `CPU=p2`, see [BUILD.md](../BUILD.md)) it is MMX code
  instead: the four texels unpacked to words, weights from a 256-entry
  table, the same results again; `EMMS` at the end of each scanline. The
  486 build has no MMX code (our choice: one build runs everywhere, the
  others are for CPUs that have it). The other short loops stay scalar.
- Textures in the target's format: an opaque texture (no colour key)
  drawn alone with no blending on a 565 or 555 target is also kept as
  16-bit texels, so the loop copies a word per pixel. The copy is made on
  first use and again after the texture changes, and counts against the
  texture budget.
- 8-bit targets: the loops work in RGB as for the other targets. A
  pixel is written as the nearest palette entry (distance weighted
  3:4:2 for red, green, blue) of its colour cut to 15 bits; a table of
  32768 entries remembers the answers and is emptied when the palette
  changes. Blending and the "read the target" paths take the entry's
  RGB. The 8-bit specialised loops are the same macro with a palette
  write.
- No code generation at run time (Crusoe) and no SSE code in the rasterizer (our choice).
  We do not touch the FPU control word (our choice):
  round to nearest, as the program leaves it.

### Cube maps

Only the software rasterizer draws them, and only a cube map with all six faces. Direct3D 8 and 9
offer them there ([d3d8.md](d3d8.md#cube-and-volume-textures)); the caps of Direct3D 7 do not
name them yet.

- Each face is converted like a texture of its own (`rast/cube.c`), with its levels. A changed face is
  converted again, the others stay.
- Such a stage needs three coordinates, a direction. The geometry keeps two for each stage, so the third ones
  have an array beside the vertices (`tw`), which exists only while a stage has a cube map
  (`geom_cubes`, `cube_vertices`). Without one a draw goes the old way.
- The direction is linear over the triangle. `cube_span` (`tri.c`) finds the face of its longest component,
  cuts the span where the face changes and divides at the ends of each piece. A piece has up to 16
  pixels, fewer where the division bends u or v by more than a quarter of a texel. The pixel loops see
  an ordinary texture. The level comes from how fast the point moves on the face.
- A face ends at its edges: the stage's address modes do not count, and the filter does not reach over to the
  next face (our choice, as on the cards of the time).

## Texture memory

The software devices need no video memory for textures: a managed
texture lives in system memory, like any texture they draw from. What
they keep besides is the rasterizer's converted copy (32-bit ARGB, all
mipmap levels) of every texture used; the copies are a cache that can be
dropped at any time and is rebuilt on the next use.

- Budget: a quarter of the physical memory, at least 1 MB
  (`W98RW_D3DTEXMEM`, in KB, sets it; read when a copy is made). When a
  new copy does not fit, other copies go first by priority (`SetPriority`
  of managed textures; 0 for the rest), then by last use. Textures the
  drawing being prepared uses are never dropped: two stages of textures
  larger than the budget go over it.
- `SetLOD(n)`: the n largest levels are neither used nor converted
  (memory saved); `MAXMIPLEVEL` still counts from the full-size level.
- `PreLoad`: the core sends `D3DDP2OP_TEXBLT` with no destination (the
  DDK's preload form) and the rasterizer converts the texture then.
- `EvictManagedTextures`: every driver's `EvictManaged` (our field in
  `struct d3d_driver`, may be NULL) drops its copies of managed textures.
- `D3DDP2OP_SETPRIORITY`/`SETTEXLOD` are accepted and ignored: the
  rasterizer reads both from the surface when it needs them.
- A hardware driver (stage DX-7) that keeps textures in video memory will
  need the runtime to make and fill its video memory copies; this is
  where that goes.

## Answers as on Windows 98 SE

Measured with `DDRULES.EXE` (`tools/ddrules`) on SE's software device, 27 December 2026.
Wine's [`d3d` test](winetest.md#what-they-find-today) asks for much of it; D3DTEST (`tests/d3dtest/rules.inc`) checks it on both systems.

- **Viewports.** `D3DVIEWPORT` and `D3DVIEWPORT2` are two sights of one viewport, and either can be read after the
  other was set. `D3DVIEWPORT`'s depth range is not used: it is 0 to 1. Devices from version 2 on
  refuse a viewport that goes past the target or has no clip rectangle or depth.
- **`TransformVertices`** with `D3DTRANSFORM_CLIPPED` writes the point before the viewport and the clip code to `lpHOut` and
  leaves the place of a vertex outside alone. With `UNCLIPPED` every vertex gets a place and there are no codes.
  `drExtent` grows by the points, by two pixels more on each side, and stays in the viewport.
- **`IDirect3DDevice7::SetViewport`** refuses a rectangle that goes past the target. `dvMaxZ` not above `dvMinZ` is taken as
  `dvMinZ` + 0.001.
- **Another render target** leaves the viewport alone, though it may now go past the target; what is drawn
  is clipped to the target. SE leaves a `Clear` out then, ours clears the part inside.
- **A refused render target** (`DDERR_INVALIDPIXELFORMAT`) still takes the place of the old one in the references and in
  `GetRenderTarget`. Without `DDSCAPS_3DDEVICE` it is `DDERR_INVALIDCAPS` on a DirectX 7 device and nothing changes.
- **`SetLight`** wants a range from 0 to the square root of the largest float (`D3DLIGHT_RANGE_MAX`) for every type. A spot light wants
  attenuations not below 0 and 0 ≤ `dvTheta` ≤ `dvPhi` ≤ π. Direct3D 8 programs are not held to that: `be7.c` puts their
  values into these ranges.
- **Vertex buffers** report the caps they were made with. `dwSize` is neither read nor written. `D3DVBCAPS_OPTIMIZED` is
  refused at creation.
- **`IDirect3DTexture::Load`** copies the palette into the one that the texture has. A palettized source with a palette and a
  texture without one: `DDERR_NOPALETTEATTACHED`. Another depth is `DDERR_UNSUPPORTED`, another size is stretched.
- **Depth formats** of the software devices are 16 bits, and 24 with 8 of stencil; the Ramp device has 16 only.

## Our choices

- A stage that needs a texture when there is none passes the colour on.
- No texture in stage 0 in DX3/5 with `MODULATE` gives the vertex
  colour.
- Table fog is computed at the vertices (by w or by z) and interpolated,
  not per pixel.
- `ValidateDevice` always answers "one pass".
- Texture handles are DX7 surface numbers, shared by all devices.
- `GetInfo` returns `S_FALSE` (no statistics).
- `D3DTTFF_PROJECTED` divides by the last element at the vertex, not per
  pixel: our vertices carry two coordinates per stage. Projected
  textures on big triangles are therefore not exact.
- The colour key of a mipmapped texture is the top level's, for all
  levels; a palettized level without a palette of its own uses the top
  level's palette.
- Ramp is not the DX5 ramp shader with its own palette slots: it is
  the RGB rasterizer with grey lighting, drawing to whatever palette the
  surface has (nearest entry). Programs that set up the palette from
  their materials and textures get the colours they chose.
- The level of detail is computed per 16-pixel piece, not per pixel;
  log2 is approximated from the float's exponent and mantissa (an error
  under 0.09 of a level).

Where Windows 98 (DirectX 8.1 runtime, its software RGB device) was
seen to behave otherwise:

- Its RGB device draws to an 8-bit target without looking at the
  surface's palette; ours takes the nearest palette entry.
- Its software device refuses to draw with a managed texture
  (`DDERR_NOTEXTUREHW`); ours draws it like any system memory texture.
- It reports vertex blend matrices but `DrawPrimitive` with
  `D3DFVF_XYZB1` vertices fails (`E_FAIL`); ours blends.
- `Begin` and `BeginIndexed` inside a `Begin` start anew, and `End` without
  one returns `DDERR_INVALIDPARAMS`; ours return `D3DERR_INBEGIN` and
  `D3DERR_NOTINBEGIN`. Ours copies the vertices in `BeginIndexed`, so it can
  return `DDERR_OUTOFMEMORY`, and then nothing has begun.
- It does not report `D3DDEVCAPS_DRAWPRIMITIVES2` or a W buffer on the
  RGB device.
- Its texture modulation rounds down (white times a full-red texel is
  `F70000` on a 565 target); ours gives `FF0000`.
- A second stage with `MODULATE` of the current colour and the texture
  factor gives the vertex colour there, and `ADDSMOOTH` a colour that fits
  no formula of the SDK. Its DX6 device draws nothing for `SUBTRACT` and
  `ADDSMOOTH`. Ours follow the SDK.
- Its DX7 RGB device keeps whole frames of commands and draws them
  later (a lock of the target or the end of the buffer flushes them);
  ours draws during the call.

The rest of D3DTEST (clip planes, texgen, texture matrices, mipmaps,
`WRAP0`, LOD bias, stencil, the DX3/5/6 interfaces) gives the same
pixels there, apart from that rounding.

## What is not there yet

- Gouraud triangles of 8x8 pixels with specular colour are a quarter
  slower than on Windows 98 (see
  [below](#pixels-by-state-against-windows-98-se)), those with stencil and
  no texture a sixth to a quarter: the set-up of the triangle, not its
  pixels.
- The explicit software option can also present the software
  rasterizer to programs as a "Direct3D HAL"
  (`W98RW_D3DHAL=1` or `HKLM\Software\win98rw\Direct3D`,
  `SoftwareHAL`=1), for games that will not start without a HAL.
  DirectDraw then keeps textures asked for in video memory in system
  memory (they report video memory): the rasterizer reads them faster
  there, and a 4 MB card has room for the frame buffers only.
  3DMark2000 and 3DMark99 Max run this way. For [Colin McRae Rally](../GAMES.md#colin-mcrae-rally-kernel-panic)
  enable this on the game disk to get palettes on the stage textures
  and readable pause text. The front end still uses Ramp.

## Speed

D3DTEST measures in QEMU with a deterministic clock (`-icount`, as in
[BENCH.md](../BENCH.md): 486 about 31 MIPS, Pentium MMX 125, Pentium III
500 MIPS; caches and the pipeline are not modelled, this is an
instruction count). Target 640x480x16 in system memory:

Each profile runs its own build (`CPU=486`, `pmmx`, `p2`; the last
column is the 486 build on the Pentium III, without MMX code):

| | 486 | Pentium MMX | Pentium III | PIII, 486 build |
|---|---|---|---|---|
| small Gouraud triangles (~50 pixels) with Z, per second | 9,500 | 39,700 | 168,500 | 165,500 |
| fill with a perspective-correct 64x64 texture, Mpixels/s | 0.8 | 3.1 | 12.8 | 13.1 |
| the same, bilinear, Mpixels/s | 0.2 | 1.1 | 5.1 | 3.7 |
| transformed and lit triangles (1 light), per second | 6,700 | 28,700 | 118,400 | 116,200 |

Before the 16-bit texture copies the fill was 0.6 / 2.4 / 9.9 Mpixels/s,
and before the bilinear loops the bilinear fill was 0.5 Mpixels/s on the
Pentium III (the generic loop). MMX makes the bilinear fill 38 % faster
on the Pentium III. The fill numbers move in steps of one frame (a
640x480 frame is 0.3 Mpixels in a 400 ms window), so small differences
between the columns are not significant.

### Against Windows 98

The same D3DTEST (`/T /S /Q`) on the reference Windows 98 image (the
QuickInstall image with DirectX 8.1, [../BENCH.md](../BENCH.md#the-reference-image)),
installed in QEMU and run with the same three `-icount` profiles; its
DX7 RGB device (the only software device it lists) against ours, each
profile with its own build. Windows 98 first, ours second:

| | 486 | Pentium MMX | Pentium III |
|---|---|---|---|
| small Gouraud triangles with Z, per second | 2,400 / 9,500 | 26,500 / 39,700 | 114,500 / 168,500 |
| perspective-correct textured fill, Mpixels/s | 0.09 / 0.8 | 0.68 / 3.1 | 2.7 / 12.8 |
| the same, bilinear, Mpixels/s | 0.05 / 0.2 | 0.43 / 1.1 | 1.7 / 5.1 |
| transformed and lit triangles, per second | 1,850 / 6,700 | 22,300 / 28,700 | 94,000 / 118,400 |

Everything is faster than Windows 98 on every profile. Texture fill is
3 to 9 times faster, small Gouraud triangles 1.5
times on the Pentiums (4 times on the 486), lit triangles 1.3 times
(3.6 times on the 486). Windows 98 has code for those processors (MMX on
the Pentium MMX), and `-icount` counts an MMX instruction like any
other, which favours packed code; ours is plain integer code, the same
in all three builds.

What made small triangles fast (they were 1.8 times slower than
Windows 98 on the Pentiums before):

- Triangle set-up (`tri.c`) computes each attribute as a plane (value
  at the origin, step in x and in y) once, in float, and then steps
  every scanline in fixed point: the start of a span is the value at
  x = 0 of the scanline plus x times the x step, so no float work or
  float-to-int conversion is left per scanline. Edges are 16.16 and are
  stepped from their first scanline, so an edge shared by two triangles
  gives the same pixels in both (no gaps, no double-drawn pixels).
- A Gouraud span (no texture, no blending, 16 or 32-bit target) is an
  assembly loop (`span.c`): 17 instructions a pixel, 15 on a 16-bit
  target with a 16-bit depth buffer, against about 37 for the C loop,
  with the same results. Colours are 8.24 so the top byte goes into the
  pixel with one shift.
- A triangle with depth and diffuse colour only on a 565 or 555 target
  with a 16-bit depth buffer skips the general set-up: `gtri_draw`
  checks the ranges with integer compares (non-negative floats compare
  like their bit patterns), computes four planes and hands the triangle
  to one assembly routine (`gtri_*`) that walks both edges and draws
  every scanline without leaving the loop.

The images are the same as before except for single pixels at the
edges and at depth ties (about 20 of 307,200 in a random scene), as the
fixed-point stepping rounds a little differently from the old float
loop. D3DTEST marks the two triangle measurements as qprof phases 1
(Gouraud) and 4 (lit), so the qprof plugin (`tools/qprof`, see
[BENCH.md](../BENCH.md)) can profile them alone; `qprof.py` knows the
DDRAW and D3DIM address ranges.

How it was measured: Windows 98 is installed from the reference ISO into
a raw disk image (partitioned and formatted before setup, as its
installer finds no partitions on an empty disk), a batch file in the
StartUp folder runs D3DTEST and a small program that calls
`ExitWindowsEx`, and D3DTEST's log is copied out with mtools. `/Q` times
by the TSC because Windows 98's `GetTickCount` lags behind under load.
Windows 98's DX7 RGB device keeps up to about 340 frames of commands and
draws them later, so every measurement ends with a lock of the target,
which waits for them; without it the frames still queued are counted
but not timed. Nothing of Windows 98 is kept or committed.

### Pixels by state against Windows 98 SE

LEGO Rock Raiders' missions ran three times slower than on SE under
`-icount`. Direct3D Retained Mode turns specular colour on for every material
with a highlight, and until 27 December 2026 a triangle with specular colour or
fog took `span_generic`. It was not an effect of the instruction count: 86Box
shows the same difference for these states, and
[in the game](../GAMES.md#lego-rock-raiders): 0.54 frames a second before and 1.95
now, against 1.15 on SE.

Processor cycles a pixel in 86Box (Pentium MMX 200), the DX7 RGB device,
640x480x16 in system memory with a 16-bit Z buffer, squares of 256 and of
8 pixels (set-up included; before the change only the large ones):

| State | Windows 98 SE, 256 / 8 | before, 256 | now, 256 / 8 |
|---|---:|---:|---:|
| Gouraud | 79 / 185 | 31 | 31 / 116 |
| Gouraud, specular | 94 / 217 | 343 | 55 / 270 |
| Gouraud, fog | 100 / 262 | 429 | 65 / 249 |
| texture × colour | 317 / 571 | 124 | 98 / 416 |
| the same, specular | 332 / 603 | 797 | 120 / 488 |
| fog in the vertices | 338 / 657 | 883 | 132 / 471 |
| table fog | 338 / 667 | 883 | 132 / 483 |
| specular and fog | 353 / 694 | 912 | 134 / 516 |
| alpha blending | 369 / 622 | - | 190 / 492 |
| alpha blending, fog | 390 / 708 | - | 268 / 614 |
| `SRCALPHA` + `ONE` | 366 / 619 | 1043 | 225 / 556 |
| clamped | 334 / 587 | - | 194 / 525 |
| mirrored | 318 / 571 | - | 200 / 531 |
| linear mipmap filter | 597 / 968 | - | 213 / 574 |
| bilinear | 459 / 712 | - | 149 / 472 |
| bilinear, specular | 473 / 744 | - | 187 / 557 |
| bilinear, fog | 480 / 798 | - | 197 / 537 |
| colour key, specular | 341 / 613 | - | 104 / 472 |

54 states were measured, on the DX7 device and through
`IDirect3DDevice3`; SE's numbers for the two are alike and so are ours.
Everything is faster than SE except the small Gouraud triangles with
specular colour. 86Box does not charge for the switch from MMX to floating
point (`EMMS`), which happens once for 16 pixels with perspective, so a
real Pentium MMX gains a little less.

#### Several textures and stencil

The same machine and squares, 27 December 2026. Until then all of this took
`span_generic`. The second texture has coordinates of its own, as a light
map has.

| State | Windows 98 SE, 256 / 8 | before, 256 / 8 | now, 256 / 8 |
|---|---:|---:|---:|
| texture × light map | 498 / 841 | 1145 / 1547 | 180 / 649 |
| the same without perspective | 391 / 600 | 1094 / 1342 | 119 / 439 |
| texture × colour × light map | 499 / 841 | 1222 / 1624 | 206 / 708 |
| bilinear light map | 631 / 973 | 1496 / 1898 | 224 / 694 |
| both bilinear | 772 / 1114 | 1847 / 2250 | 269 / 739 |
| light map, nearest mipmap level | 904 / 1310 | 1863 / 2297 | 284 / 786 |
| light map, linear mipmap filter | 1208 / 1614 | 2223 / 2622 | 345 / 849 |
| light map, `MODULATE2X` | 502 / 843 | 1220 / 1623 | 207 / 708 |
| light map, `ADD` | 499 / 841 | 1134 / 1537 | 204 / 705 |
| light map, `BLENDTEXTUREALPHA` | 506 / 847 | 1302 / 1705 | 214 / 716 |
| light map, specular and fog | 519 / 880 | 1336 / 1752 | 241 / 766 |
| light map, alpha blending | 551 / 892 | 1525 / 1927 | 275 / 804 |
| light map, alpha test | 517 / 859 | 1218 / 1621 | 256 / 772 |
| one texture, `MODULATE2X` | 320 / 581 | 768 / 1095 | 154 / 545 |
| one texture, `DECALALPHA` | 320 / 582 | 850 / 1177 | 161 / 554 |
| 24-bit depth, Gouraud | 83 / 194 | 305 / 478 | 33 / 193 |
| 24-bit depth, texture | 322 / 583 | 761 / 1088 | 147 / 538 |
| stencil `REPLACE`, texture | 365 / 627 | 795 / 1122 | 181 / 572 |
| stencil `EQUAL`, texture | 360 / 622 | 801 / 1129 | 171 / 562 |
| the same, no pixel passes | 179 / 441 | 736 / 1063 | 82 / 414 |
| stencil `EQUAL`, light map | 542 / 884 | 1254 / 1656 | 224 / 725 |
| stencil, Gouraud | 127 / 238 | 339 / 512 | 95 / 296 |
| shadow volume | 173 / 274 | 534 / 686 | 73 / 237 |
| the same, behind the scene | 98 / 199 | 281 / 432 | 77 / 231 |
| the shadow itself, blended | 173 / 284 | 646 / 819 | 132 / 343 |

46 states were measured on the DX7 and the DX6 device, which are alike.
Slower than SE are only the 8-pixel squares of the stencil states without a
texture. The 486 build on the same Pentium takes up to 2.7 times the MMX
one: 263 cycles for texture × light map, 266 for stencil `EQUAL`, 78 for a
shadow volume. There a blended light map (624), one with fog (532) and the
blended shadow (326) are slower than on SE.
The note on `EMMS` above holds here too.

The tools are in win98helpers, `templates/cloud86box/d3dgames/speed/pixels`.

### Calls against Windows 98 SE through a display driver

What a call costs a program, in processor cycles with what waits for the
end of the scene: 86Box, Pentium MMX 200, Rage Pro PCI, 26 December 2026.
The number before a call is the interface's version. BASE is a
DrawPrimitives2 driver, ATIR3 (SE's own) one for execute buffers.

| Call | SE, BASE | win98rw, BASE | SE, ATIR3 | win98rw, ATIR3 |
|---|---|---|---|---|
| 7 SetRenderState new | 137 | 176 | 502 | 104 |
| 7 SetTextureStageState same | 55 | 31 | 118 | 28 |
| 7 SetTextureStageState new | 169 | 226 | 153 | 128 |
| 7 SetTexture new | 100 | 284 | 160 | 293 |
| 7 MultiplyTransform | 470 | 370 | 469 | 369 |
| 7 ApplyStateBlock | 322 | 415 | 438 | 389 |
| 7 Clear z | 770 | 866 | 1,814 | 2,391 |
| 7 Draw TL fan 4 | 1,710 | 1,580 | 1,899 | 1,817 |
| 7 Draw TL list 100 tri | 54,248 | 36,382 | 75,338 | 57,582 |
| 7 DrawIndexed TL 4v 2 tri | 1,869 | 1,843 | 1,918 | 1,943 |
| 7 state + DrawIndexed 2 tri | 2,499 | 2,511 | 3,908 | 4,453 |
| 7 texture + DrawIndexed 2 tri | 2,857 | 2,886 | 4,122 | 4,608 |
| 7 Draw LVERTEX fan 4 | 2,426 | 2,573 | 3,148 | 3,098 |
| 7 Draw LVERTEX 100 tri | 115,468 | 71,876 | 137,589 | 116,212 |
| 7 Draw VERTEX dir light 100 tri | 167,693 | 84,195 | 193,272 | 122,433 |
| 7 Draw VERTEX point light 100 tri | 239,069 | 138,128 | 264,436 | 225,707 |
| 7 Draw VERTEX specular 100 tri | 169,158 | 176,571 | 191,921 | 269,738 |
| 7 DrawIndexedVB LVERTEX 20 tri | 25,502 | 17,552 | 29,733 | 24,845 |
| 7 ProcessVertices 300 | 79,852 | 61,321 | 79,832 | 84,504 |
| 6 Draw TL fan 4 | 2,139 | 1,580 | 2,276 | 1,808 |
| 5 handle + Draw TL fan 4 | 2,908 | 2,463 | 4,147 | 4,323 |
| 3 Execute 2 tri | 3,153 | 2,345 | 3,226 | 2,162 |
| 3 Execute 60 tri | 34,548 | 31,424 | 40,989 | 38,970 |
| 3 Execute 30 x state, 2 tri | 73,920 | 83,563 | 95,628 | 110,157 |

The transformation and lighting rows with BASE are from after the rewrite
[below](#transformation-and-lighting); those with ATIR3 are from before it.

80 calls were compared. Of those not in the table 20 points (13,518 to
11,197 with BASE), setting the same texture handle again (102 to 62) and a
texture's `Lock` (936 to 750, DDRAW's) are slower than SE's, the rest is as
fast or faster. The largest gaps left: a new texture (two questions to
DDRAW), a new state between small draws, four untransformed vertices with BASE
(6 % slower), a depth clear with ATIR3 (a `Blt` in DDRAW), and directional
lights with highlights for a viewer nearby (4 % slower, when every vertex is in
the highlight).

What made the difference:

- The device stands behind each of its interfaces, so a method finds it with
  one load, and a table (`rs_kind`) says what a render state touches.
- `struct shading` holds what the light, fog and texture coordinate states
  mean for a vertex. It is worked out again only after a change of them,
  and a new world matrix no longer counts as one.
- An older driver has one texture stage. The second one's `TEXCOORDINDEX` used to
  send every lit draw through the general loop there.
- `ApplyStateBlock` walks over the recorded states only.
- The triangles of an execute buffer go to the driver as they are, and its
  vertices are copied once for all of its instructions.
- A changed state of an older driver is noted when it is set
  (`legacy_place`) instead of found among all 38 at the next draw.

The program and the scripts: win98helpers
`templates/cloud86box/d3dgames/speed`.

### Transformation and lighting

Processor cycles for a vertex, in a draw of 64 in the cache: 86Box, Pentium
MMX 200, 26 December 2026. Before: `geom.c` and `light.c` of commit 558128f.

| Vertices | before | now |
|---|---|---|
| lit by the program | 170 | 127 |
| the same with linear fog | 243 | 162 |
| 1 directional light | 318 | 215 |
| 3 directional lights | 406 | 292 |
| 1 directional light, a diffuse colour in the vertex | 498 | 247 |
| 1 directional light, colours from the vertex (DirectX 7's defaults) | 527 | 240 |
| the same with highlights, viewer nearby | 517 | 375 |
| 1 point light | 505 | 338 |
| 3 point lights | 720 | 529 |
| 1 point light with highlights | 714 | 576 |
| 1 spot light | 704 | 350 |

The two versions were compared in 44 scenes of about 9,650 vertices each. Positions,
clip codes and coordinates are the same to the last bit, with x87 and with
SSE. Colours differ by 1 of 255 in 277 vertices of the 425,000 (264 with SSE),
nearly all of them with highlights. All 6,757 lines of D3DPROBE `/P` through the
Rage Pro's driver are the same.

86Box has no Pentium III. On the server processor that ran the comparison the SSE
loops took a third of the cycles of the old x87 code for positions, and between a
third and a sixth for the usual lights. Not measured on a real Pentium III.

86Box does not count whole-number instructions as time in which a division goes
on, as a Pentium does. In a copy with that corrected the vertex with one
directional light took 199 cycles.

## Debugging

- `W98RW_D3DTRACE=1`: D3DIM log to the debug console (object and device
  creation, DrawPrimitives2 errors).
- `W98RW_D3DSPAN=generic`: only the generic pixel loop (to compare with
  the specialised ones; CI runs D3DTEST twice).
- `W98RW_D3DCPU=486|pentium`: pretend to be an older processor. Either also
  turns SSE off, for the vertex shaders of `D3D8.DLL` and `D3D9.DLL` too.

## Test

`D3DTEST /T` (in `test.img`, on three QEMU profiles, a second time with
`W98RW_D3DSPAN=generic` and `W98RW_D3DHAL=1`) checks that the HAL device
list agrees with the DirectDraw caps. It covers interfaces and enumeration of
all versions; a DX7 device on a system memory target with a Z buffer:
clear (including 4,097 rectangles on win98rw), a triangle and its
corners by the fill rule, two triangles with a shared edge under
additive blending, Gouraud and flat shading, Z test, a
texture with point and bilinear sampling, wrapping, modulation, colour
key, alpha blending and alpha test, fog, specular, both together with blend
factors, texture addresses and depth comparisons, two textures with 15
operations of the second stage next to the SDK's formulas, projection and
near-plane clipping, indexed primitives (including draws with 32,772
indices on win98rw), lighting and ambient light, face
culling, a 32-bit target. Then the newer rasterizer features (each
skipped with a note on a device whose caps do not report it, as on
Windows 98): the mipmap levels a quad of 64, 8, 6 and 4 pixels takes
with no, nearest and linear mipmap filter, the LOD bias and
`MAXMIPLEVEL`, edits to one level, inherited keys and palettes,
a smaller level at the far end of a receding quad,
`WRAP0` across the seam, a W buffer (w decides, not z, and the stored
value), and on a 24+8 depth buffer: the stencil clear, `REPLACE`,
`EQUAL`, `INCRSAT`, `ZFAIL` and the write mask, and a shadow volume counted
down and up through 0. The geometry checks
draw a quad of untransformed vertices: one and two user clip planes, a
texture matrix that mirrors u, a projected coordinate, the camera-space
position, normal and reflection vector as coordinates, vertex blending
with weights 1, 0 and ½. DX5: viewport, `D3DVT_TLVERTEX`, a texture by
handle with `TEXTUREMAPBLEND` and a swap with a vacant handle elsewhere.
DX6: `IDirect3DDevice3`, `Clear2`,
`SetTexture`. DX3: a device from a surface, an execute buffer. An 8-bit
target with a palette, for the Ramp and the RGB device (DX5
interfaces): clear, a flat triangle, a colour that goes to the nearest
entry, half-transparent white over black, and a red ambient light on a
white material (grey on Ramp, red on RGB). The
[answers to unusual arguments](#answers-as-on-windows-98-se). Managed textures: the
creation rules, priority, `SetLOD` 0 to 2 and with `MAXMIPLEVEL`,
`PreLoad`, `EvictManagedTextures`, and a budget of 1 KB with textures
switched between draws and two at once. Then the
measurements: small Gouraud triangles with Z, filling a 640x480 screen
with a perspective-correct texture, transformed and lit triangles.
Without `/T`, after the checks a textured cube spins for 8 seconds in
640x480x16 (full screen, flip).

`/S` runs only the measurements; `/Q` times them by the TSC instead of
`GetTickCount` (under QEMU's `-icount` the TSC counts virtual
nanoseconds, and Windows 98's tick count lags behind under load). On
Windows 98 D3DTEST logs a failed check and goes on (on win98rw the first
failure ends the run), and the checks of what we chose to do differently
become notes: the Ramp device, the 8-bit target checks, drawing with
managed textures, vertex blending when the caps report no blend
matrices, two of the operations of the second stage.
