# Direct3D Retained Mode: D3DRM.DLL and D3DXOF.DLL

Stage DX-9 of [plan.md](plan.md). Retained Mode is the scene graph API of
DirectX 2 to 6: frames in a hierarchy, meshes and mesh builders as their
visuals, lights, textures, and viewports on devices that draw with
Direct3D Immediate Mode. `D3DXOF.DLL` reads the DirectX file format
(`.X`) for it.

| DLL | Base | Sources |
|---|---|---|
| `D3DRM.DLL` | 72000000h | `w32/d3drm/` |
| `D3DXOF.DLL` | 72800000h | `w32/d3dxof/` |

Both are private DLLs (a copy in each process that loads them), like
`DDRAW.DLL` and `D3DIM.DLL`. `D3DRM.DLL` imports `D3DXOF`, `DDRAW`,
`GDI32`, `USER32` and `KERNEL32`, `D3DXOF.DLL` only `KERNEL32`; neither
needs a C runtime.

## What comes from Wine, what is ours

Most of the code is Wine's `dlls/d3drm` and `dlls/d3dxof` (LGPL 2.1, the
copyright notices kept in each file):

- `d3dxof/`: the whole `.X` reader (text, binary, MSZIP compressed),
  templates, data objects, references.
- `d3drm/`: the COM objects and their interfaces (IDirect3DRM 1–3,
  frames 1–3, mesh builders 2–3, meshes, faces, lights, materials,
  textures 1–3, viewports 1–2, devices 1–3, wraps, the arrays), object
  names and destroy callbacks, `.X` loading of meshes and frames,
  `math.c` (vectors, quaternions, colours).

Wine writes out every method of every interface version. Here the ones
that are the same everywhere come from the macros of `objects.h`
(`RM_QUERY`, `RM_ADDREF`, `RM_OBJECT_METHODS`, `RM_ARRAY`), a method that
is not there yet is one `RM_STUB` line, and a method that only passes the
call to the newest interface is one `return`. A fix from a newer Wine is
therefore carried over by hand.

Wine has no drawing and leaves much of the frame and device behaviour
as stubs. Ours, written from the DirectX documentation:

- `render.c` draws a scene through IDirect3DDevice2 of our D3DIM: frame
  hierarchy with world matrices, mesh builders (cached as indexed
  triangle batches, one per material, rebuilt when the builder changes),
  meshes (groups), frames used as visuals, lights (ambient summed, the
  others as D3D lights at the frame's world position and z axis), render
  quality (shade, lighting, fill), material modes, textures with colour
  key, scene background and fog, Z-buffer mode, and the viewport
  projection (front clip plane window, uniform scaling, perspective or
  orthographic, left- or right-handed). Also `Viewport::Transform` and
  `InverseTransform`, and `Device::Update` to the window.
- `frame.c` (additions): position, orientation, rotation, velocity,
  quaternions, transforms relative to any reference frame, `Move` with
  move callbacks, `LookAt`, `InverseTransform`, colour, material mode,
  texture, material, scene background, fog and sort/Z-buffer settings,
  `Load`, `GetVisuals`.
- `meshbuilder.c` (additions): `AddFaces`, `GenerateNormals`,
  `SetVertex`, `SetNormal`, `Translate`, `GetBox`, perspective and colour
  source; colours, materials and textures given to the whole builder
  apply to every face group; textures named in a `.X` file are loaded.
- `texture.c`, `device.c`, `viewport.c`, `light.c`, `d3drm.c`
  (additions): images converted to texture surfaces, decal transparency,
  `Tick` (moves every scene once, then clears, renders and updates every
  viewport of every device), update callbacks, triangle counts, texture
  quality, viewport sizes and uniform scaling.
- `light.c` and `render.c`: a light's enable frame (`SetEnableFrame`):
  the light shines on that frame and the frames below it only.
- `uservisual.c` and `render.c`: user visuals (`CreateUserVisual`,
  `CreateObject`). While its frame is drawn, the program's callback is
  asked with `D3DRMUSERVISUAL_CANSEE` and, unless it answers 0, called
  again with `D3DRMUSERVISUAL_RENDER` to draw with the Immediate Mode
  device itself.
- `anim.c`: animations played by `SetTime` (positions linear or along a
  Catmull-Rom spline, rotations by quaternion slerp, scales linear;
  closed animations loop, open ones hold their end keys), animation sets
  (`AddAnimation`, `DeleteAnimation`, `SetTime`, `GetAnimations`), and
  `AnimationSet` objects of `.X` files, through `AnimationSet::Load` or
  `IDirect3DRM::Load`.
- `pick.c`: `Viewport::Pick` and `Frame::RayPick` (also through
  `IDirect3DRMFrame2`, whose missing methods were added), ray against the
  faces of mesh builders and meshes, and the picked arrays.
- `shadow.c` and `render.c`: `CreateShadow` (all versions and
  `CreateObject`); the shadow, a visual, draws the faces of its visual
  flattened onto its plane along the light's rays.
- `rmlib.c`: the C library the Wine sources use (heap, strings, a
  `printf` formatter with floating point, the `sscanf` formats of the
  parser, x87 maths) and the debug output behind `wine/debug.h`.

## Our choices

- **Reference frames:** a NULL reference means world (scene) coordinates
  for positions, orientations, rotations and velocities. Version 3
  `GetTransform` with a NULL reference returns the frame's own matrix
  relative to its parent.
- **Devices:** every device is a version 1–3 D3DIM device made through
  IDirect3D2 or IDirect3D3 (RGB unless the program asks for another
  GUID), and drawing always uses its IDirect3DDevice2. D3DIM's devices
  answer `QueryInterface` for the older device interfaces for this, as
  on Windows.
- **Windows:** a device on a clipper draws into an off-screen surface;
  `Update` blits it to the window. On a palette (8-bit) desktop the RGB
  device cannot draw in the desktop's format, so the surface is 16-bit in
  system memory and `Update` copies it with `StretchDIBits`, which maps
  the colours. There is no Ramp device.
- **Textures:** a `D3DRMIMAGE` (RGB of 8 to 32 bits, or a palette of 1
  to 8 bits) becomes a 32-bit X888 system memory texture; with decal
  transparency the transparent colour becomes a source colour key.
- **Lights:** a parallel point light is drawn as a point light without
  attenuation. Light range 0 means no limit.
- **User visuals:** the renderer's own state is set again after each
  callback, so what the program leaves behind does not reach the next
  visual. On Windows 98 SE it does.
- **Memory:** Wine's `.X` reader sizes each top level object's table
  for 2000 sub-objects (about 3 MB); ours shrinks it to the sub-objects
  the object has once it is read, so files load on a 486 with 20 MB.
- **Mesh builder `.X` files** must start with a version 1.0 `Header`, as
  Wine's tests show for Windows.
- Vertex colours (`SetVertexColor`) are not used when drawing.
- **Animations:** `D3DRMANIMATION_POSITION` sets only the frame's
  position, `D3DRMANIMATION_SCALEANDROTATION` only its scale and
  rotation, neither flag all three (scale only when there are scale
  keys). A closed animation loops over the time span of its keys.
  `.X` animations find their frames by name: below the parent frame given
  to `AnimationSet::Load`, or among the top level frames that the same
  `IDirect3DRM::Load` call made. Frames loaded from `.X` keep their names.
- **Picking:** the texture coordinates and normal of a hit are right all
  over a face with four or more vertices. Windows 98 SE mixes up the
  vertices in every triangle after the first. A reference frame that has
  just moved counts at once; SE may use its last place once more. Fields
  that were not asked for are 0; SE leaves what was in memory.

## As on Windows 98 SE

Compared with probes on Windows 98 SE (RMTEST holds the results):

- A light's enable frame is not referenced; `GetEnableFrame` of a new
  light gives NULL. An ambient light lights the whole scene whatever its
  enable frame is. The light must be in the scene to shine at all.
- `GetBufferCount` starts at 1, `SetBufferCount(0)` is
  `D3DRMERR_BADVALUE`; other counts are only kept.
- `CreateMesh` of a mesh builder gives one group with the builder's colour,
  material, texture and quality, or one for each material that has faces,
  the last material first. A group has vertices of its own, one for each
  pair of position and normal, numbered as its faces first use them.
  `GetGroup`'s face data starts each face with its number of vertices
  only when the faces differ in size. (Wine leaves the vertices at zero
  and makes no group without materials.)
- A new mesh builder and a new group are white; a group without faces is
  `D3DRMERR_BADVALUE`; `GetGroup` with too small a buffer is
  `E_INVALIDARG` and sets the size to 0.
- **Picking:** only faces turned towards the viewer or the start of the ray
  are hit, and each one is an entry of its own, the nearest first. Faces
  are numbered in their builder (group 0) or in their group of the mesh.
  `Pick` looks between the front and back clipping planes and gives the
  position on the screen: the pixel asked for and the depth. Outside the
  viewport it finds nothing. `RayPick` gives positions in the scene and
  normals in the visual's own coordinates, and orders by the distance
  there too (it matters only in scaled frames). A reference frame moves
  the ray the opposite way, by the inverse of its transform.
  `D3DRMRAYPICK_IGNOREFURTHERPRIMITIVES` changes nothing.
  `D3DRMRAYPICK_ONLYBOUNDINGBOXES` gives one entry for each visual, with
  only the distance in `vPosition.z`. The colour is that of the vertices:
  white in a builder.
- **Shadows:** the plane is in world coordinates, and the shadowed visual
  takes the transform of the frame the shadow is in (normally the frame
  of the visual itself). Mesh builders and meshes cast shadows. A shadow
  is black at half strength. Faces that fall on one another darken twice,
  with `D3DRMSHADOW_TRUEALPHA` once. A point or spot light must be on the
  side the normal of the plane points to; with `D3DRMSHADOW_TRUEALPHA` a
  directional light must shine along the normal. (A device made without a
  GUID is a Ramp device on SE and draws a checkerboard instead of the half
  strength; ours is an RGB device.)
- **Perspective correct textures** are on in a new mesh builder made or
  loaded through the version 3 interfaces, off through versions 1 and 2.
- `AddFaces` makes the normals it is given unit ones, `AddNormal` and
  `SetNormal` keep theirs.
- `FindPreferredTextureFormat` picks the smallest depth asked for that the
  device has (depths 0: any), and of one depth the format without alpha
  unless alpha is asked for. Unknown depth bits and contradicting flags
  are `E_INVALIDARG`, no match `D3DRMERR_TEXTUREFORMATNOTFOUND`. Our
  devices list a 16-bit format with alpha and no 4-bit one, SE's RGB
  device the other way round.

## Not done yet

Matrix animation keys (`.X` key type 4), clipped visuals, progressive meshes, `Clone` and `Save` everywhere, frame
bounding boxes, material override, decal scale, search paths and
loading from resources, and many mesh builder editing methods
(`AddFace`, `DeleteFace`, `AddMesh`, submeshes, `Optimize`). Calling one
of them returns `E_NOTIMPL` and, with tracing on, prints a FIXME line.

## Tests and debugging

`RMTEST.EXE` (`tests/rmtest.c`) runs in CI on `test.img`: interfaces, frames,
`.X` loading from memory, animations (keys, open and closed, splines,
rotations, animation sets, both ways of loading them from `.X`), pixels
rendered on a 16-bit surface (scene background, a lit face, ambient
light only, a texture, the depth test, a cube with two materials from
both sides and through a child frame), `Pick` and `RayPick` on that
scene (mesh builders, meshes, several faces, bounding boxes, a reference
frame), the shadow of a builder (also of faces on one another) and of a
mesh on a wall, a light's enable
frame, a user visual, the texture format choice, `Tick`, and a
device on a window. It prints `RMTEST: PASS`; `make test-d3d` runs it
with the other Direct3D tests. It runs on
Windows 98 too, writing `RMTEST.LOG`. Without `/T` it shows a turning
cube in a window for five seconds.

Wine's debug messages would be half of the code of both DLLs, so a normal
build leaves them out. To see which missing call a program makes, build the
two DLLs with them into a directory of their own and copy them over the
system's:

    make CPU=pmmx B=build/rmtrace RMTRACE=1 build/rmtrace/D3DRM.DLL build/rmtrace/D3DXOF.DLL

There `SET W98RW_D3DRMTRACE=1` prints the FIXME, WARN and ERR messages on
the debug console; `2` adds every TRACE line (very many).
