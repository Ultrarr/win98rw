# DirectDraw HAL of a Windows 98 display driver: specification

How DirectDraw finds and uses the hardware abstraction layer (HAL) of a
Windows 95/98 display driver: the escapes of the 16-bit driver, the
32-bit HAL DLL it names, the `DDHALINFO` it hands over and the 16-bit
DirectDraw functions it calls. Stage DX-10
([../directx/plan.md](../directx/plan.md)).

Sources: the DirectX DDK headers `ddrawi.h` and `dciddi.h` (the 16-bit
adaptation in the MIT-licensed vmdisp9x project, `ddk/ddrawi.h`), the
DirectX 5 DDK documentation on HAL initialization, vmdisp9x's own
16-bit driver (`control.c`, `dddrv.c`, MIT), which implements the driver
side of this protocol, mingw-w64's `ddrawi.h` (the 32-bit layouts), and
observation of the Windows 98 Cirrus Logic driver (`CIRRUSMM.DRV` with
`CIRRUSMM.DLL`) under W16HOST in QEMU `-vga cirrus` (section 6). No
Microsoft code was read.

## 1. The picture

```
DDRAW.DLL (32-bit) --ExtEscape(DCICOMMAND)--> GDI --Control--> display .DRV (16-bit)
     |                                                             |
     |  LoadLibrary + DriverInit(dwContext)                        | DDHAL_SetInfo(lpDDHALInfo)
     v                                                             v
HAL DLL (32-bit, e.g. CIRRUSMM.DLL) <--shared memory--> DDRAW16 (16-bit functions)
```

The 16-bit driver knows the mode, the frame buffer and the video memory;
the 32-bit HAL DLL holds the functions DirectDraw calls per operation
(create surface, blit, flip, lock, wait for vertical blank ...). The two
halves share a block of memory: the 16-bit driver gives DirectDraw a
16:16 pointer to it (`dwContext`), DirectDraw hands it to the DLL's entry
point, which converts it with `MapSL` and writes its function addresses
there. When the 16-bit driver then builds its `DDHALINFO`, it puts those
32-bit addresses into the callback tables.

On Windows 98 the 16-bit half of DirectDraw is `DDRAW16.DLL`. On
win98rw it is a built-in module of W16HOST, `W16DDHAL` (private name,
our choice), and the DirectDraw side is our `DDRAW.DLL`.

## 2. The escapes

`Control(lpDevice, wFunction, lpInput, lpOutput)` (the driver's ordinal
3; Pascal, 14 bytes of arguments; returns a 16-bit value in AX, DX:AX
read as a 32-bit value).

- `QUERYESCSUPPORT` (8), `lpInput` -> WORD 3075 (`DCICOMMAND`): nonzero
  when the driver has DirectDraw. (`dciddi.h` says the driver returns its
  HAL version, `DD_HAL_VERSION` 0100h; `CIRRUSMM.DRV` returns 00FFh.
  Treat any nonzero value as "supported".)
- `DCICOMMAND` (3075, 0C03h), `lpInput` -> `DCICMD`:

  | Offset | Field | |
  |---|---|---|
  | 0 | dwCommand | the DirectDraw command below |
  | 4 | dwParam1 | |
  | 8 | dwParam2 | |
  | 12 | dwVersion | `DD_VERSION` (0200h) for DirectDraw commands; `DCI_VERSION` (0100h) for DCI's own |
  | 16 | dwReserved | 0 |

  | dwCommand | Name | Input / output |
  |---|---|---|
  | 10 | DDCREATEDRIVEROBJECT | the driver builds its `DDHALINFO` and calls `DDHAL_SetInfo` with it (section 4); `lpOutput` -> DWORD: the driver's hInstance. Returns nonzero on success |
  | 11 | DDGET32BITDRIVERNAME | `lpOutput` -> `DD32BITDRIVERDATA`: `char szName[260]` (the DLL), `char szEntryPoint[64]` (its init function), `DWORD dwContext` (16:16 pointer to the shared block) |
  | 12 | DDNEWCALLBACKFNS | `dwParam1` = 16:16 pointer to `DDHALDDRAWFNS`: `DWORD dwSize` (16), then 16:16 pointers to `DDHAL_SetInfo`, `DDHAL_VidMemAlloc`, `DDHAL_VidMemFree`; the driver keeps them |
  | 13 | DDVERSIONINFO | `dwParam1` = DirectDraw's runtime version; `lpOutput` -> `DDVERSIONDATA` (`dwHALVersion`, two reserved DWORDs). Optional: `CIRRUSMM.DRV` answers -1 (not supported) |

  A `DCICMD` with another `dwVersion` is DCI's (create primary surface
  and so on); not used by DirectDraw here.

Order (DDK documentation, and what vmdisp9x's driver expects: create
needs the callbacks first; our choice where the DDK is silent):

1. `QUERYESCSUPPORT(DCICOMMAND)`; zero: no HAL, DirectDraw uses its own
   drivers or the HEL.
2. `DDVERSIONINFO` (its failure is not an error).
3. `DDGET32BITDRIVERNAME`; load the DLL (by name, then from the system
   folder), call `DWORD WINAPI szEntryPoint(DWORD dwContext)`. The entry
   must exist. Save the full DWORD result. `CIRRUSMM.DLL` returns a
   nonzero flat address.
   [ATIR3D32.DLL](win16-display.md#rebased-display-data) can return
   zero after writing its callback addresses.
4. `DDNEWCALLBACKFNS`.
5. `DDCREATEDRIVEROBJECT`: during this escape the driver calls
   `DDHAL_SetInfo` once. Our choice when the DLL returned zero is to
   require a new SetInfo with a flagged, non-null 32-bit Blt, the
   desktop primary address, dimensions and pitch, and an offscreen
   heap the allocator can use. Reject it before changing the HEL heap
   if any check fails. W16RECT.DRV exercises this path through the
   InitZero entry of W16THAL.DLL. W16DISP.DRV keeps the nonzero entry.
6. On acceptance, put the result of step 3 in the driver's
   `DDRAWI_DIRECTDRAW_GBL.dwReserved3` once, before dispatching any
   surface callbacks. Leave it to the driver thereafter. See the
   [comparison on Windows 98 SE](win16-display.md#directdraw-driver-context).

Each process loads its own DLL and registers callbacks once. After GDI
switches the hosted desktop with ReEnable, win98rw repeats step 5 for
the new mode. With no initialized objects this waits until the next
open that needs the driver. Require a new SetInfo during that escape
regardless of the reset flag. Check the primary address, dimensions
and pitch before accepting the new callbacks, caps and heap. A stale
reply leaves the HEL active. See the [Rage Pro measurements](ati-base.md#desktop-changes-with-directdraw-loaded).
DirectDraw's temporary VBE modes use a separate path.

## 3. The 16-bit DirectDraw functions

Far Pascal (`DDAPI` is `WINAPI` in the 16-bit header):

- `BOOL DDHAL_SetInfo(LPDDHALINFO lpDDHalInfo, BOOL reset)`: 6 bytes of
  arguments. DirectDraw copies the `DDHALINFO` and everything it points
  to; the driver may reuse its memory afterwards. Returns TRUE.
  On win98rw the optional FOURCC array is copied with
  `ReadProcessMemory` on the current process. If the copy fails,
  SetInfo reports zero codes and a null list for this call. It
  still updates the modes, heaps and callbacks. See the
  [ATIR3 restart](../GAMES.md#level-transition-and-restart).
- `FLATPTR DDHAL_VidMemAlloc(LPDDRAWI_DIRECTDRAW_GBL lpDD, int heap,
  DWORD dwWidth, DWORD dwHeight)`: 14 bytes; allocates from heap
  `heap` (index into `vmiData.pvmList`) a block of dwWidth bytes by
  dwHeight lines (a linear heap: dwWidth * dwHeight bytes), returns its
  flat address or 0 (DX:AX, also EAX).
- `void DDHAL_VidMemFree(LPDDRAWI_DIRECTDRAW_GBL lpDD, int heap, FLATPTR
  fpMem)`: 10 bytes.

## 4. DDHALINFO

As the 16-bit driver builds it: the 32-bit layout of mingw-w64's
`ddrawi.h`, with every pointer to a structure a 16:16 far pointer, and
the function pointers inside the callback tables flat 32-bit addresses
(the HAL DLL's), except where a table's flags say otherwise (section 6).

| Offset | Field | |
|---|---|---|
| 0 | dwSize | 460 (DirectX 5+ layout); at least 436 is accepted (our choice: earlier sizes end before `lpD3D...`) |
| 4 | lpDDCallbacks | 16:16 -> `DDHAL_DDCALLBACKS` (dwSize 48, dwFlags, DestroyDriver, CreateSurface, SetColorKey, SetMode, WaitForVerticalBlank, CanCreateSurface, CreatePalette, GetScanLine, SetExclusiveMode, FlipToGDISurface) |
| 8 | lpDDSurfaceCallbacks | 16:16 -> `DDHAL_DDSURFACECALLBACKS` (dwSize 64, dwFlags, DestroySurface, Flip, SetClipList, Lock, Unlock, Blt, SetColorKey, AddAttachedSurface, GetBltStatus, GetFlipStatus, UpdateOverlay, SetOverlayPosition, reserved, SetPalette) |
| 12 | lpDDPaletteCallbacks | 16:16 -> `DDHAL_DDPALETTECALLBACKS` (dwSize 16, dwFlags, DestroyPalette, SetEntries) |
| 16 | vmiData | `VIDMEMINFO`, 80 bytes: fpPrimary (flat), dwFlags, dwDisplayWidth, dwDisplayHeight, lDisplayPitch, ddpfDisplay (32), dwOffscreenAlign, dwOverlayAlign, dwTextureAlign, dwZBufferAlign, dwAlphaAlign, dwNumHeaps (+72), pvmList (+76, 16:16 -> `VIDMEM` array) |
| 96 | ddCaps | `DDCORECAPS`, 316 bytes (dwNumFourCCCodes at +76) |
| 412 | dwMonitorFrequency | |
| 416 | GetDriverInfo | flat 32-bit function, valid when dwFlags has `DDHALINFO_GETDRIVERINFOSET` (4) |
| 420 | dwModeIndex | the current mode in lpModeInfo |
| 424 | lpdwFourCC | 16:16 -> dwNumFourCCCodes DWORDs |
| 428 | dwNumModes | |
| 432 | lpModeInfo | 16:16 -> `DDHALMODEINFO` array (36 bytes each: width, height, pitch, bpp, WORD flags, WORD refresh rate, R, G, B, alpha masks) |
| 436 | dwFlags | `DDHALINFO_ISPRIMARYDISPLAY` 1, `MODEXILLEGAL` 2, `GETDRIVERINFOSET` 4 |
| 440 | lpPDevice | 16:16 -> the driver's PDEVICE |
| 444 | hInstance | |
| 448, 452 | lpD3DGlobalDriverData, lpD3DHALCallbacks | Direct3D HAL, handed on to `D3DIM.DLL` |
| 456 | lpDDExeBufCallbacks | 16:16 -> execute buffer callbacks |

`VIDMEM` (24 bytes): dwFlags (`VIDMEM_ISLINEAR` 1, `VIDMEM_ISRECTANGULAR`
2, `VIDMEM_ISHEAP` 4, `VIDMEM_ISNONLOCAL` 8, `VIDMEM_ISWC` 10h),
fpStart (flat), fpEnd (flat, inclusive) or dwWidth for a rectangular
heap, dwHeight, ddsCaps (surfaces that must not go there), ddsCapsAlt.

A table's `dwFlags` bit n says entry n is a 32-bit function to call. An
entry whose bit is clear may hold the driver's 16-bit function
(observed: `DestroyDriver`), which DDRAW.DLL does not call. GDI32 calls a 16-bit
`DestroyDriver` when the last program that used DirectDraw has ended and it wants
[bitmaps in video memory](win16-display.md#bitmaps-in-video-memory) again (`W16_DDDestroyDriver`). The
argument is a 16:16 pointer to `DDHAL_DESTROYDRIVERDATA`: lpDD (16:16, to a zeroed structure, as the
program's own is gone), ddRVal, the function. Before that call S3MM.DRV refused every bitmap.
It is also called before a mode change and before the next program starts with DirectDraw, if the programs before it have
ended: `ATI2DRAA.DRV` (Rage 128) writes to its HAL's DLL in `ReEnable` until then, and the DLL has gone with them.
W16RECT.DRV does the same in `HALTEST /2`.

## 5. The 32-bit callbacks

DirectDraw calls the HAL DLL's functions as on Windows 98 (stdcall, one
argument: a pointer to the operation's `DDHAL_*DATA` structure; returns
`DDHAL_DRIVER_HANDLED` 1 or `NOTHANDLED` 0, the result in its `ddRVal`)
with the 32-bit structures of `ddrawi.h`: `DDRAWI_DIRECTDRAW_GBL` (the
device; the driver reads `vmiData`, `dwReserved1..3` are its own),
`DDRAWI_DDRAWSURFACE_LCL` / `_GBL` / `_MORE` (`fpVidMem`, `lPitch`,
`wWidth`, `wHeight`, `ddpfSurface`, `ddsCaps`, `dwReserved1`). These are
the structures our DDRAW.DLL already fills for its drivers
([../directx/ddraw.md](../directx/ddraw.md)); their layouts are those of
mingw-w64's `ddrawi.h`. Video memory: when CreateSurface returns
NOTHANDLED (or HANDLED with `fpVidMem` 0) for a surface in video memory,
DirectDraw allocates it from the heaps of `vmiData` itself (DDK). For the back
buffers of the primary the driver may give the screen's pitch or leave it 0 (`CIRRUSMM.DRV` on the GD5446); HALTEST has both.

### Several heaps

S3MM.DRV lists two rectangular heaps, the large one after the
[VGA 4-plane area](vdd.md#the-vga-4-plane-area) and the few rows before
that area. MGAPDX64.DRV on a Millennium with 8 MiB lists two linear ones of
about 4 MiB. Windows 98 SE counts them all in `GetCaps` and
`GetAvailableVidMem`. The DDK defines `ddsCaps` and `ddsCapsAlt` of a
`VIDMEM` as the surfaces that must not go there on the first and on the
second pass over the list.

Observed on SE with the S3 ([numbers](../testing/s3.md#free-video-memory-as-on-windows-98-se-e02)):

- A surface goes to the first heap in the driver's order that has room,
  even if a later one has a hole of just its size.
- Fewer than four rows left over in a rectangular heap are not kept as a free block. They
  belong to the surface above them: a hole of four rows takes one surface of
  one row, and `GetAvailableVidMem` then counts nothing free in it.
- Surfaces narrower than the heap [lie side by side](#rectangular-heaps).

DDRAW does the same. A heap that overlaps an earlier one is left out.

### Rectangular heaps

How Windows 98 SE divides a rectangular heap, from the outside: `VMPROBE /R` (tools/vmprobe)
makes and releases surfaces and logs each one's column, row and pitch and the free bytes. These rules
give every place and every count in 10,888 steps on the S3 Trio64V2/DX with S3MM.DRV, at 640×480 with 8 and 16 bits a
pixel. They were found on half of the steps and checked on the other half. `w32/ddraw/rectheap.c` follows them.

- The pitch of every surface is the heap's. The width in bytes is rounded up to 8; rows are not rounded.
- Of the free rectangles that hold the request, the narrowest is taken, of those the lowest (fewest rows), of
  those the one that has been free for the longest time.
- With fewer than four rows left under the surface, they stay with it. What is left beside it is
  always free, even 8 bytes.
- The rest is cut off with one or two straight cuts. If more bytes are left on the right than rows
  below, the first cut goes down the full height of the rectangle: the right part keeps this height,
  the part below is as wide as the surface. Otherwise the first cut goes across the full width: the
  part below keeps this width, the right part is as high as the surface.
- A released rectangle joins the other part of its own cut when that is free, and the joined one again
  the other part of its cut, and so on.
- If the other part is taken, one more pair joins: rectangles cut one after the other in the same direction
  lie in a row, each cut off the rest of the one before. A released one at the end of such a row joins the
  free rest behind it that an older cut in this direction left. When it is that rest that
  is released later, it does not join the free one before it.
- Two free neighbours from different cuts stay apart, so a request can fail although they would hold it
  together. When everything is released the heap is one rectangle again.

The primary's flipping chain lies in these heaps too. The driver gets one `CreateSurface` with the front and
all back buffers and answers `DDHAL_PLEASEALLOC_BLOCKSIZE` for the back buffers (S3MM.DRV), and DirectDraw finds each a
place: 307,200 bytes at 640×480×8. The front keeps the screen's own page.

The host test `recttest` (`make check-ddraw`) repeats the random sequences of the probe and compares
checksums of the places with SE's; `recttest LOG` replays a log of `VMPROBE /R`.

In win98rw a surface with a planar YUV layout takes whole rows, as its second and third
plane have shorter rows than the pitch. S3MM.DRV refuses the FourCC surfaces that it lists, so SE's way is not known.

### A driver without heaps

The HAL of `VERITE.DRV` and `V2000.DRV` (Rendition Verite V1000 and V2200) reports dwNumHeaps 0: it
manages the video memory alone. Then every video memory surface comes from its `CreateSurface`,
which returns HANDLED with `fpVidMem` set, and DirectDraw keeps no account of it. It
notes each surface it is shown in `dwReserved1`, and `Lock` and `Blt` look the note
up. So the single primary goes through `CanCreateSurface` and `CreateSurface` as well
(caps PRIMARYSURFACE, one surface); its memory stays the one GDI
draws in. This is done for every HAL that has `CreateSurface`.

A driver can also note a surface and return NOTHANDLED, which leaves the memory to
DirectDraw. The note then stays, and `DestroySurface` is called for it.

The free memory comes from `GetAvailDriverMemory` in `DDHAL_DDMISCELLANEOUSCALLBACKS`
(`GetDriverInfo`, DDK), added to what the heaps have, in `GetCaps` and
`GetAvailableVidMem`.

`lpSurfMore->lpDD_lcl` names the DirectDraw object: `ATI3DRAA.DLL` (Rage 128) reads its
`dwLocalFlags` for `DDRAWILCL_HASEXCLUSIVEMODE` in `CreateSurface` and faults on a null
pointer.

## 6. Observed: CIRRUSMM.DRV and CIRRUSMM.DLL

QEMU `-vga cirrus`, 640x480x8, the driver enabled by `W16TEST /N /D`
(Windows files from a licensed copy, never committed):

- `QUERYESCSUPPORT(DCICOMMAND)` returns 00FFh; `DDVERSIONINFO` returns
  -1.
- `DDGET32BITDRIVERNAME`: `cirrusmm.dll`, `DriverInit`, dwContext a
  16:16 pointer into the driver's data segment. The DLL imports only
  KERNEL32 (`MapSL`, `GlobalAlloc`/`Lock`/`Unlock`/`Free`/`Handle`,
  `QueryPerformanceCounter`/`Frequency`, `Get`/`SetPriorityClass`,
  `GetCurrentProcess`, `DisableThreadLibraryCalls`) and exports only
  `DriverInit`, which returns nonzero.
- `DDCREATEDRIVEROBJECT` returns 1, the output DWORD is the driver's
  module handle, and `DDHAL_SetInfo` is called once with dwSize 460
  (01CCh): fpPrimary the frame buffer, 640x480, pitch 640; one linear
  heap from the end of the visible screen to the end of video memory;
  23 modes; GetDriverInfo set. `DDHAL_DDCALLBACKS` flags B2h
  (CreateSurface, WaitForVerticalBlank, CanCreateSurface, GetScanLine:
  32-bit); its DestroyDriver entry is a 16:16 address (flag clear).
  Surface callbacks flags F7Bh (DestroySurface, Flip, Lock, Unlock, Blt,
  SetColorKey, GetBltStatus, GetFlipStatus, UpdateOverlay,
  SetOverlayPosition). Without `DriverInit` first the 32-bit entries are
  0 and the flags say so.
- With our DDRAW over these tables (section 7) the whole `DXTEST /T`
  passes on the driver; surfaces in video memory are filled and copied
  by `CIRRUSMM.DLL`'s Blt (every call HANDLED). Speed in QEMU, 256x256x8
  between two surfaces in video memory (`HALTEST /T`): 14 500 copies
  and 14 900 fills per second through the HAL, 22 500 and 30 200 by our
  HEL on the same card through VESA. QEMU emulates the blitter on the
  CPU, so there it is slower than our blitters; on real hardware the
  chip blits while the CPU goes on.

## 7. DDRAW.DLL over the HAL (our design)

`w32/ddraw/native.c`. After the HEL has started, DDRAW looks for the HAL
when GDI32 runs the screen on a hosted display driver (W16HOST.DLL is
loaded and the driver answers `QUERYESCSUPPORT(DCICOMMAND)`), and makes
the escapes of section 2 in that order: `DDVERSIONINFO`,
`DDGET32BITDRIVERNAME`, LoadLibrary of the named DLL (its own name, then
the system folder) and its entry point with dwContext,
`DDNEWCALLBACKFNS` with W16DDHAL's three functions, then
`DDCREATEDRIVEROBJECT`, which must call `DDHAL_SetInfo`.
`W98RW_DDHAL=0` skips all of it (the HEL only).

The [creation mode tests](ati-base.md#shared-directdraw-creation-modes)
cover a separate choice made by the caller. An emulation-only first
open defers the HAL probe and uses the HEL callback table. A later
session can reuse the loaded HAL and restore its heap. A hardware-only
session rejects unsupported blits until a normal open enables the HEL.
The choice belongs to the initialized objects sharing the display.
QueryInterface and an uninitialized class factory object do not select
a new mode.

- **Video memory.** The driver's `fpPrimary` must be GDI32's frame
  buffer and its mode the desktop's, or DDRAW stays on the HEL. All
  usable local heaps are [used](#several-heaps), up to four. A linear one may lie
  below the primary: offsets in it are modulo 2^32. A driver may [move
  the primary](3dfx.md#4-the-screen-moves) in `DDCREATEDRIVEROBJECT`;
  GDI32 and DDRAW follow it. Of the
  [rectangular heaps](https://learn.microsoft.com/en-us/windows/win32/api/ddrawint/ns-ddrawint-videomemory),
  DDRAW uses those not wider than the display pitch, with a width that is a multiple of 8.
  Surfaces [lie side by side](#rectangular-heaps). Their pitch in the
  descriptor, the HAL and Lock is the display pitch, so the bytes after
  a row's last pixel belong to a neighbour. The Banshee has a narrower heap,
  1280 bytes by 480 rows at a pitch of 2048, and takes its 3D back buffers from there
  by `HeapVidMemAllocAligned`.
- **The request.** The descriptor is a `DDSURFACEDESC2` for `IDirectDraw4` and later
  and a `DDSURFACEDESC` for older interfaces. A depth buffer has its pixel
  format there, and its depth in the old field unless it has a stencil. `bIsDifferentPixelFormat`
  is set for a depth buffer only if the driver lists its depth formats.
  `DDSCAPS_LOCALVIDMEM` is there only if the program named it: the
  Banshee's driver refuses a primary chain with it.
- **Tiled surfaces.** Savage4 (`S3_8.DRV`) shows GDI a window with rows of 2048
  bytes and gives DirectDraw the memory itself with the mode's pitch. The CPU
  reaches a surface only through the driver's Lock, which also sets the pitch.
- **Offscreen placement.** For any surface in local video memory and
  a linear heap, DDRAW tries the driver's 32-bit CreateSurface before allocating
  space itself. If present, CanCreateSurface runs first. A driver
  can decline that query and still handle creation, as observed
  with [ATIR3](ati-base.md#driver-placement-of-offscreen-surfaces).
  A flipping chain or a mipmap chain is one call with all its surfaces,
  the root first, and DDSD_BACKBUFFERCOUNT or DDSD_MIPMAPCOUNT in the
  descriptor; others are passed alone. fpVidMem is zero and lPitch the bytes of
  a row, -1 for a FourCC format.
  It reads both results from the surface global. The pitch must
  cover the visible row and the whole pitch × height range must fit
  within a block allocated for this surface through the heap exports.
  The first pixel may lie inside the block. The levels of a mipmap
  chain may share a block, which goes with the root. If one address is
  missing, DDRAW places every surface of the chain itself.
- **Blocks for DirectDraw to allocate.** The ViRGE answers a primary chain with NOTHANDLED and
  `DDHAL_PLEASEALLOC_BLOCKSIZE` in the back buffers, on a linear heap. DDRAW allocates
  each block.
- **Overlays in rectangular heaps.** S3MM.DRV answers CreateSurface for
  an overlay with NOTHANDLED, fpVidMem = 2 (the DDK's
  DDHAL_PLEASEALLOC_BLOCKSIZE), its pitch and dwBlockSizeX × dwBlockSizeY:
  YUY2 64×64 at 640×480×8 has pitch 128 and takes 8,960 bytes, 14 rows
  of 640, one more than it fills. DDRAW takes that block from the heap, for each surface
  of a chain, and frees it after DestroySurface.
- **Release and fallback.** DDRAW tracks which surface owns each
  block allocated during CreateSurface. A declined request, an
  unsupported operation or a missing or invalid placement leaves
  RGB allocation to DDRAW. Other handled errors reach the caller.
  DDRAW reclaims leftover blocks on failure and after DestroySurface.
  A free in either callback can only release that surface's blocks.
  After a successful mode switch, DDRAW releases driver placements
  before replacing the old heap. Restore can request a new placement.
  Releasing a lost surface later cannot return a block in the new heap.
- **YUV formats.** With DDCAPS_OVERLAY, a 32-bit CreateSurface and
  a 32-bit UpdateOverlay (0400h), take every code in driver order
  from the flattened FourCC array, skipping duplicates and zero. The
  driver is also asked for [codes outside the
  list](ati-base.md#fourcc-codes-that-the-driver-does-not-list). A
  single local offscreen or overlay surface requires driver placement,
  including on Restore. Reject a missing or short allocation: for
  packed and planar YUV the block must hold the rows of every plane
  at the driver's pitch, for an unknown code it only has to belong
  to the surface. Pass
  show and hide to UpdateOverlay and moves to SetOverlayPosition
  (0800h), or refresh the destination through UpdateOverlay when
  that entry is absent. Keep visibility on the surface, separate
  from the SetInfo count reported through GetCaps. See the
  [Rage Pro comparison](ati-base.md#packed-yuv-overlays).
- **Overlay chains.** Build the attachments first. Pass the front
  and backs to one CreateSurface in flip order. Attribute allocations
  to the front during the callback. Claim a separate block for each
  back and check the front last. Require complete rows in every block
  before using any of them. Recreate the whole list on Restore.
  Call the driver's Flip (0002h) with current and target surfaces
  before exchanging their memory. Rotate the heap ownership, pitch
  and global driver data with the pixels. Keep local data with the
  surface. See [the chain checks](ati-base.md#overlay-flipping-chains).
- **Callbacks used**, each only when its flag says it is 32-bit:
  Blt, when the destination (and the source, if any) are in video
  memory and the driver's own caps cover the operation (`DDCAPS_BLT`,
  `DDCAPS_BLTCOLORFILL` for fills, `DDCAPS_COLORKEY` for colour keys,
  `DDCAPS_BLTSTRETCH` for different sizes; DDFX, depth, alpha and
  rotation never); a copy without a raster operation is passed as
  `DDBLT_ROP` with `SRCCOPY`. A keyed copy also requires
  `DDCKEYCAPS_SRCBLT` or `DDCKEYCAPS_DESTBLT` for the selected side.
  Pass the [resolved key](ati-base.md#colour-keys-on-offscreen-copies)
  in bltFX with the corresponding override bit. Keep the application's
  override when supplied. Two keys and ranges go to the HEL.
  Lock: HANDLED with `lpSurfData` is the
  driver's pointer, NOTHANDLED (the driver only waited for its blitter)
  lets DDRAW compute it, an error other than `DDERR_UNSUPPORTED` is the
  program's. With DDLOCK_WAIT, DDRAW retries DDERR_WASSTILLDRAWING for
  up to one second. DDLOCK_DONOTWAIT returns the busy result immediately.
  Unlock, GetBltStatus, GetFlipStatus, GetScanLine,
  WaitForVerticalBlank (not `DDWAITVB_BLOCKBEGINEVENT`). What the
  driver does not handle, the HEL does.
- **Capabilities.** The driver and software results of GetCaps are
  separate. For a hosted HAL the main flags, colour keys, effects,
  palettes, Z depths, ROPs and surface flags come from DDHALINFO.
  The runtime adds windowed rendering and available VGA modes.
  The HEL can still perform a blit declined by the driver.
  While the native heap is active, GetCaps and GetAvailableVidMem
  report its capacity and free space. The HEL reports zero video bytes.
  The mapped frame buffer still includes the screen. See the
  [paired PCI probe](ati-base.md#capabilities-and-video-memory).
- **Mode changes.** GDI32 can lend the screen to banked or linear VBE
  at 8 or 16 bpp while a hosted driver is suspended. The HAL is off
  then. When DirectDraw explicitly requests the original desktop mode,
  GDI32 calls ReEnable and checks the PDEVICE geometry, depth, masks
  and pitch. DDRAW checks the driver ownership flag and the HAL's
  original primary address, dimensions and pitch before using its
  heap and callbacks again. This also works before RestoreDisplayMode.
  SetDisplayMode specifies a depth without masks. Our choice for a
  16-bit desktop with a native HAL is to prefer the mode matching
  the original screen size, pitch and all three colour masks. The
  default last match, usually RGB565, would leave an RGB555 desktop
  on VBE. Other sizes and desktops keep the usual selection.
- CI: the hand-made `W16DISP.DRV` (`tests/w16disp.asm`) is GDI32's
  screen, 640x480x8 in memory with 512 KiB of "video memory" after it,
  and `W16THAL.DLL` its 32-bit half, which fills and copies 8-bit
  surfaces and counts its calls; `HALTEST /T` (DXTEST's HAL checks, built on their own) checks which operations
  reach it. W16TEST checks that DriverInit returns the shared
  address from MapSL. Lock checks that dwReserved3 matches the
  return value, including zero for InitZero. The same fixture
  built as W16RECT.DRV supplies a 640-byte
  by 786-row rectangular heap and a second one with the 14 rows before
  it, with OFFSCREENPLAIN allowed on the second pass. Both runs check nonblocking and waiting locks, pitch,
  copies, fills and the free count after releasing all surfaces.
  On the linear heap, widths 65 through 70 at height 32 exercise
  an aligned pointer inside a block, a failed CanCreateSurface,
  allocation followed by an error, an undersized block, a pointer
  into another live surface and a declined CreateSurface. HALTEST
  checks the pitch, pixel contents, callback counts and free bytes.
  The same driver supplies UYVY, TEST, UYVY and YUY2. HALTEST
  checks the filtered list, packed allocations, short pitch rejection,
  show, position, rollback after a failed move, hide and release.
  W16DISP also advertises DDSCAPS_FLIP. For a [primary chain](ati-base.md#primary-flipping-chains)
  the 32-bit callbacks check that CreateSurface receives the desktop
  address, a list including all backs and no explicit pixel format.
  Flip checks that the current address is still on display. The
  test covers driver allocation and runtime allocation on the same
  linear heap.
  W16RECT.DRV advertises one source key. Its 32-bit Blt accepts the
  resolved override. HALTEST checks the callback count and the pixels
  for Blt, BltFast and a one-off override on the same source. W16DISP
  leaves these operations to the HEL. W16RECT.DRV also exports
  ReEnable, so HALTEST can exercise a
  round trip through a 16-bit VBE mode and back to the 8-bit driver.
  During DDCREATEDRIVEROBJECT it creates a DC and calls Win16 GDI.38
  (Escape) with a zero count and two pointers. The nested Control
  adds one to a word. The driver checks the reply, the return value
  and the original DCICMD before registering its HAL. The old transfer
  path failed HALTEST check 3 with this fixture.

## 8. Heap manager (exported by DDRAW.DLL)

A HAL DLL takes video memory for its own use (command buffers, cursor
images, texture staging) from the heaps it described, through four
functions of DDRAW.DLL. Their prototypes are in the DirectX DDK headers
(`ddrawi.h`, `dmemmgr.h`; all `WINAPI`):

| Function | Arguments | Result |
|---|---|---|
| `DDHAL32_VidMemAlloc` | `LPDDRAWI_DIRECTDRAW_GBL`, heap index, width in bytes, height | the linear address (`FLATPTR`), 0 when it does not fit |
| `DDHAL32_VidMemFree` | `LPDDRAWI_DIRECTDRAW_GBL`, heap index, address | none |
| `HeapVidMemAllocAligned` | `LPVIDMEM`, width in bytes, height, `LPSURFACEALIGNMENT` (may be NULL), `LPLONG` pitch out | the address, 0 when it does not fit |
| `VidMemFree` | `LPVMEMHEAP` (the `lpHeap` of a `VIDMEM`), address | none |

`SURFACEALIGNMENT` for a linear heap starts with `dwStartAlignment` and
`dwPitchAlignment` (bytes); the pitch is the width rounded up to the
pitch alignment, and the block is pitch x height bytes.

The exported heap manager (`w32/ddraw/hel.c`) handles the driver's
linear heaps. Rectangular heaps support surface allocation only. The heap
index names a `VIDMEM` in `vmiData.pvmList` of the `DDRAWI_DIRECTDRAW_GBL`
the callbacks are given; one we do not use answers 0. Its
`lpHeap` points at our record that `VidMemFree` checks. Blocks come from
the same best-fit list as surfaces (4-byte blocks, see
[the heap comparison](../directx/ddraw.md#video-memory-heap)); a start
alignment above 4 bytes takes a larger block and returns an aligned
address inside it, which `VidMemFree` frees by the block that holds it.
After a mode change through the driver DirectDraw repeats
DDCREATEDRIVEROBJECT and takes the new DDHALINFO and heap.
