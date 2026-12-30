# AGP GART services and chipset miniports

How Windows 98 gives a display adapter system memory through the AGP
graphics address remapping table (GART), and what win98rw provides for it.
This is a specification for an independent implementer under
[the clean-room rules](../CLEANROOM.md). The implementation is
`kernel/gart.c`, `ntkern/ntoskrnl/pci.c` and `ntkern/pci/`.

## Sources

- The Windows 98 DDK (1999) and Windows Me DDK (2000) headers `pci.h`,
  `gart.h` and `vmm.h`, and the DDK's skeleton miniport
  (`src/pcimp/miniport`: `EXPCIMP.INF`, `GART.C`, `MISC.C`, `README.TXT`).
  They give the interface, the registry entries and the prototypes. No
  Microsoft binary was disassembled.
- The INF data of Windows 98 SE's `MACHINE.INF` (the `GARTMiniports` lines
  only) and the import and export tables of `PCIMP.PCI` 4.10.2222, read
  with `objdump -p`.
- The 3dfx GART sample VxD released with the 3dfx driver sources
  (`FXGART/CVXDSAMP.C`): how a VxD calls the five VMM services.
- The DirectX 7 DDK chapters "Specifying Nonlocal Display Memory Heaps" and
  "Callback Handling Of Nonlocal Display Memory Surfaces".
- Observations on Windows 98 SE in 86Box with the ATI BASE package
  ([ati-base.md](ati-base.md#local-and-nonlocal-video-memory)).

## 1. The parts on Windows 98

1. `PCI.VXD` finds the host bridge and looks up its device and vendor ID
   in `HKLM\System\CurrentControlSet\Services\VxD\PCI\GARTMiniports\<dddd><vvvv>`
   (device first, upper-case hex, for example `71908086` for the Intel
   440BX). The key has `Name` (a string), `Path` (the file, in the
   system folder) and `Instance` (four bytes of binary data, a number the
   miniport uses to tell chipset families apart).
2. `MACHINE.INF` writes the keys for the chipsets Windows 98 supports with
   its own miniport `PCIMP.PCI`: Intel 440LX `7180`, 440BX `7190`, 440GX
   `71A0` and 820 `2500` with instance 0; VIA `0597`, `0598`, `0691` and
   `0501` with instance 1; ALi M1541 `1541` (vendor `10B9`) with instance
   2. A chipset maker's INF adds its own key and file the same way (the
   DDK's `EXPCIMP.INF` installs on the bridge's PCI ID with an `AddReg`
   section into `GARTMiniports`).
3. The miniport is a PE image (`PCIMP.PCI` says "native" subsystem, DLL).
   It imports `PCI.dll` (the functions in section 3), `ntoskrnl.exe`
   (`ExAllocatePoolWithTag`, `ExFreePool`, `DbgPrint`) and `HAL.dll`
   (`READ_PORT_UCHAR`, `WRITE_PORT_UCHAR`, `KeStallExecutionProcessor`).
   It exports `DriverEntry` and the `PCIMP_GART*` functions of section 2
   (and IRQ routing and IDE functions this document does not cover).
4. `PCI.VXD` registers a GART handler with the VMM
   (`_RegisterGARTHandler`, a table of Reserve, Map, UnMap and Free). The
   VMM's services `_GARTReserve`, `_GARTCommit`, `_GARTUnCommit`,
   `_GARTFree` and `_GARTMemAttributes` manage linear space and memory and
   call the handler for the table entries.
5. DirectDraw reserves a nonlocal heap through these services for every
   heap the display driver marks `VIDMEM_ISNONLOCAL`, commits memory as
   surfaces are created, and tells the driver the heap's linear and
   device addresses (`UpdateNonLocalHeap`, DirectDraw's miscellaneous
   callbacks).

## 2. The miniport interface

Every function is `cdecl`. `pHandle` is the handle of the GART's PCI
device that PCI gives the miniport; `pRefData` is what `GARTInit` returned.
`PCIMP_SUCCESS` is 0, `PCIMP_FAILURE` 1.

| Function | Arguments | Use |
|---|---|---|
| `DriverEntry` | `(DriverObject, RegistryPath)`, both null | first, once |
| `PCIMP_GARTInit` | `(ulInstance, pHandle, PVOID *ppRefData)` | the miniport reads the aperture's base and size from the bridge and returns its data |
| `PCIMP_GARTReset` | `(pHandle, pRefData, ulPhysPageCount, ulInvalidAddr1, ulInvalidAddr2, PULONG pulFeatures)` | allocates the table, points the chipset at it, marks every entry free. The two addresses are physical pages for entries that are reserved but not mapped and for free ones. Feature bit 0 (`MP_FLUSHES_L2_CACHE`): the miniport flushes the processor's caches itself |
| `PCIMP_GARTReserve` | `(pHandle, pRefData, ulNumPages, ulAlignMask, PVOID *ppMapHandle, PULONG pulGARTDev, ulFlags)` | finds `ulNumPages` free entries; `*pulGARTDev` their address in the aperture, `*ppMapHandle` for the calls below. The skeleton sets the entries to the "reserved" address |
| `PCIMP_GARTMap` | `(pHandle, pRefData, ulNumPages, pMapHandle, ulByteOffset, pSystemLin)` | writes the physical address of each page from `pSystemLin` (it asks `PCILinToPhys`) into the entries at `ulByteOffset` of the reservation |
| `PCIMP_GARTFlush` | `(pHandle, pRefData, ulNumPages, pMapHandle, ulByteOffset, pSystemLin)` | makes the chipset see new entries (the skeleton does nothing) |
| `PCIMP_GARTUnMap` | `(pHandle, pRefData, ulNumPages, pMapHandle, ulByteOffset)` | entries back to "reserved" |
| `PCIMP_GARTFree` | `(pHandle, pRefData, ulNumPages, pMapHandle)` | entries back to free |
| `PCIMP_GARTExit`, `Save`, `Restore` | `(pHandle, pRefData)` | not used by win98rw |

## 3. What the miniport imports from PCI.DLL

| Function | Behaviour required |
|---|---|
| `ULONG PCIGetVersion(void)` | a version number. The DDK gives no value; win98rw answers `0410h` |
| `VOID PCIGetHandleInfo(PVOID pHandle, PULONG pulBus, PULONG pulDevFunc)` | the bus and the device/function byte (`device << 3 \| function`) of the handle, each written as a ULONG |
| `ULONG PCIReadConfig(ULONG bus, ULONG devfunc, ULONG offset)` | the dword at a dword-aligned offset; the skeleton builds byte and word access from it |
| `VOID PCIWriteConfig(ULONG bus, ULONG devfunc, ULONG offset, ULONG value)` | the same for writing |
| `PVOID PCIAllocatePages(ULONG n, ULONG alignment, ULONG flags)` | linear address of `n` pages; flags `PCIPAGEZEROINIT` 1, `PCIPAGECACHEDISABLE` 2, `PCIPAGECONTIG` 4, `PCIPAGEWRITETHROUGH` 8. The table must be physically contiguous |
| `VOID PCIFreePages(PVOID lin)` | gives them back |
| `ULONG PCILinToPhys(PVOID lin)` | the physical address of a mapped linear address |
| `ULONG PCISetPhysicalCacheTypeRange(PVOID phys, ULONG bytes, type)` | caching of a physical range, `MEMORY_CACHING_TYPE` |

## 4. The VMM services

Prototypes from `vmm.h` and their use in the 3dfx sample; all `cdecl`.
`PG_UNCACHED` is 1 and `PG_WRITECOMBINED` 2.

| Service | Number | Arguments | Result |
|---|---|---|---|
| `_RegisterGARTHandler` | 1ADh | `(PGARTHANDLER)` | nonzero if registered |
| `_GARTReserve` | 1AEh | `(pDevObj, ulNumPages, ulAlignMask, PULONG pGARTDev, ulFlags)` | linear address of the reserved range, 0 on failure; `*pGARTDev` its address in the aperture. `pDevObj` is the display adapter's device node |
| `_GARTCommit` | 1AFh | `(pGARTLin, ulPageOffset, ulNumPages, PULONG pGARTDev, ulFlags)` | 1 on success; memory for the pages, mapped through the GART; `*pGARTDev` the device address of the first. The sample passes flags 0 ("don't fill with zeros") |
| `_GARTUnCommit` | 1B0h | `(pGARTLin, ulPageOffset, ulNumPages)` | none |
| `_GARTFree` | 1B1h | `(pGARTLin)` | none |
| `_GARTMemAttributes` | 1B2h | `(pGARTLin, PULONG pFlags)` | not documented further |

## 5. win98rw

The kernel takes `PCI.VXD`'s part.

- **When.** At the end of the boot (`gart_boot`, from `configmg_boot`,
  while files can still be read) the kernel reads the host bridge (bus 0,
  device 0, function 0, class 0600h) and looks for its `GARTMiniports`
  key. It goes on only if some display controller (class 03h) has the AGP
  capability (ID 2) in its capability list, or if the `GART` setting is
  `ON`; `OFF` never loads one ([SETTINGS.md](../SETTINGS.md)). A machine
  without AGP pays nothing. win98rw's base registry has the keys of
  section 1.2. `PCIMP.PCI` itself is Windows 98's file and is not part of
  win98rw.
- **Loading.** `NTKERN.VXD` loads the miniport like a WDM driver's image
  (message `W98RW_NTK_GART`), with `PCI.DLL`, which forwards the functions
  of section 3 to `NTOSKRNL.EXE` (`ntkern/ntoskrnl/pci.c`), and
  `NTOSKRNL.EXE` and `HAL.DLL`. `NTOSKRNL.EXE` gets only the kernel's
  table (`W98NtkAttach`); no WDM device is started for it. The VxD returns
  the miniport's entry points.
- **Start.** The kernel calls `DriverEntry(0, 0)`, `GARTInit(Instance,
  handle, &ref)` and `GARTReset(handle, ref, pages of memory, page, page,
  &features)`, where `page` is one zeroed page for both invalid addresses.
  Calls go through a thunk that restores the stack pointer, so the
  calling convention of an export does not matter. The handle is a block
  of the kernel's; `PCIGetHandleInfo` answers bus 0, device/function 0
  for it.
- **AGP enable.** <a id="agp-enable"></a>Once the GART is reset the
  kernel turns AGP on, target first: in the host bridge's AGP capability
  the command register (capability + 8) gets the fastest rate both the
  bridge and the display adapter report (status bits 0–2), sideband
  addressing if both have it (bit 9) and AGP_ENABLE (bit 8); the
  adapter's command register gets the same plus, in bits 31–24, the
  smaller of the two request queue depths. Windows 98 SE on 86Box's
  P3B-F with a Rage Pro AGP had set both before any display driver ran:
  440BX A8h = 302h (status 1F000203h), Rage Pro 58h = 07000302h (status
  07000203h); win98rw now writes the same values. Fast writes and 4 GiB
  addressing are not observed there and stay off.
- **The display's address translation.** Committed GART pages appear in
  the display driver's [read-only directory view](vdd.md#the-display-directory-query)
  with their aperture address, which is what ATI's BASE driver records
  as `GARTPhysAddress` (SE: E6000000h for the first page).
- **PCI.DLL.** `PCIAllocatePages` gives physically contiguous zeroed
  pages, mapped uncached for `PCIPAGECACHEDISABLE` (the alignment is
  taken as a page count). `PCISetPhysicalCacheTypeRange` follows
  [SE's rules for a physical range](vxd-services.md#caching-of-a-physical-range).
  Without MTRRs it refuses only write combining (our choice).
- **Services.** `_GARTReserve` takes linear space from the VMM's
  reservation range and calls `GARTReserve`. `_GARTCommit` commits zeroed
  pages, user-writable, uncached (or write combining through the PAT for a
  `PG_WRITECOMBINED` reservation where the processor has the PAT),
  writes back the processor's caches unless the miniport said it does,
  then calls `GARTMap` and `GARTFlush` for each run of new pages. Pages
  already committed stay as they are. `_GARTUnCommit` calls `GARTUnMap`
  and frees the pages; `_GARTFree` does that for all and calls
  `GARTFree`. `_GARTMemAttributes` returns 1 and the reservation's flags
  (our reading). `_RegisterGARTHandler` refuses other handlers (returns
  0): the kernel's own is the only one.
- **Win32.** DirectDraw reaches the same services through the vendor API
  (`kernel/gart.c` has the register interface): 464h reserve, 465h
  commit, 466h uncommit, 467h free, for the display adapter's node. A
  reservation belongs to the calling process and is freed when it ends.

## 6. Tests

- **CI** (`wdm.img`, `scripts/test-qemu.sh`): QEMU's i440FX has no GART.
  `TESTMP.INF` installs `TESTMP.PCI` (`tests/gart/testmp.c`, ours) for its
  host bridge `12378086` the way a chipset maker would; it keeps a table
  in memory, checks each entry it changes and marks each page it maps.
  `GARTTEST /T` reserves, commits overlapping ranges, uncommits, commits
  again, checks the marks at the linear addresses, and leaves one
  reservation for the end of the process. The log must show the
  miniport's calls and no `BAD`. Then `HALTEST /N` runs DirectDraw over
  `W16AGP.DRV` (section 7).
- **86Box** (Rage Pro AGP on the ASUS P3B-F, 440BX): with `PCIMP.PCI`
  from Windows 98 in `C:\WINDOWS\SYSTEM`, the kernel log names the
  miniport, and `GARTTEST /A` writes four committed pages at their linear
  address and reads them through the aperture (mapped with vendor API
  40Ch), then writes one through the aperture and reads it back at the
  linear address. 86Box translates the processor's aperture accesses
  through the chipset's table, so this checks the entries the miniport
  wrote. Results: [AGP GART](../testing/gart.md#agp-gart-on-86box).
- What `PCIMP.PCI` does on the 440BX (86Box, 2026-12-16): it sets the
  aperture at E4000000h, 64 MiB, a table of 16384 entries, reports no
  features (the kernel flushes the cache itself), and splits the
  aperture into two 32 MiB halves with `PCISetPhysicalCacheTypeRange`:
  E4000000h uncached (type 0) and E6000000h write combining (type 2).
  An uncached reservation comes from the top of the lower half
  (16 pages at E5C00000h), a write-combining one from the start of the
  upper half. Reservations with different flags are therefore not
  adjacent in the aperture.

## 7. DirectDraw nonlocal heaps

Source: the DirectDraw DDK's "AGP Support" pages (heaps, surface
allocation, `UpdateNonLocalHeap`) and `ddrawi.h`/`dmemmgr.h`.

- **The driver's side.** A display driver with AGP memory lists a heap
  in `DDHALINFO.vmiData` with `VIDMEM_ISNONLOCAL` (8), and
  `VIDMEM_ISWC` (10h) when it wants write combining. Only the size
  counts: `fpEnd - fpStart + 1`; the start means nothing. It sets
  `DDCAPS2_NONLOCALVIDMEM` (200h) and `DDSCAPS_NONLOCALVIDMEM` in its
  caps, and `DDCAPS2_NONLOCALVIDMEMCAPS` (400h) when its nonlocal blits
  have caps of their own.
- **The runtime's side.** When the driver lists such a heap and the
  system has a GART, DirectDraw reserves that much address space through
  the GART (write combining for `VIDMEM_ISWC`), commits pages as surfaces
  need them and calls the driver's `GetDriverInfo` with
  `GUID_MiscellaneousCallbacks`. If the driver returns
  `UpdateNonLocalHeap`, DirectDraw calls it with the heap's index and two
  addresses: `fpGARTLin`, the linear address programs see, and
  `fpGARTDev`, the address the card uses in the aperture. Without a GART
  the runtime clears the three nonlocal caps; a request for nonlocal
  memory then fails with `DDERR_NONONLOCALVIDMEM`.
- **Surfaces.** A request that names `DDSCAPS_NONLOCALVIDMEM` (with
  `DDSCAPS_VIDEOMEMORY`) goes to the heap, and a texture that names no
  kind of video memory [can go there](../directx/ddraw.md#video-memory-heap). The driver's
  `CreateSurface` sees the caps and the heap in `lpVidMemHeap`; it may
  take the block itself (`HeapVidMemAllocAligned`), otherwise the
  runtime allocates it. The surface's `fpVidMem` is the linear address,
  its `lpVidMemHeap` points to a `VMEMHEAP` whose `fpGARTLin` and
  `fpGARTDev` drivers read, and the "global more" part (the DWORD before
  the surface's global data) holds `fpPhysicalVidMem`, the card's
  address (`SURFACE_PHYSICALVIDMEM`).
- **win98rw** (`w32/ddraw/agp.c`, `native.c`). The heap is reserved
  through vendor API 464h when the driver's HAL starts and freed (467h)
  at a mode change or when the driver goes; pages are committed with
  465h the first time a block reaches them. The heap follows the rules below.
  `GetAvailableVidMem` with `DDSCAPS_NONLOCALVIDMEM` returns the heap's
  size and free bytes. The caps stay clear until the heap is reserved.
- **Windows 98 SE** with ATI's BASE driver on a Rage Pro AGP (86Box,
  P3B-F): a 28 MiB nonlocal heap (29,360,128 bytes), and the driver
  writes `GARTAddress` C89EA000h and `GARTPhysAddress` E6000000h under its
  `3DHAL` key only after `DirectDrawCreate`, which fits the driver
  learning them from `UpdateNonLocalHeap`
  ([ati-base.md](ati-base.md#local-and-nonlocal-video-memory)).
- **The heap's rules on SE**, from the outside: `VMPROBE /A` with BASE and
  ATIR3 on the same machine makes and releases surfaces in random order and
  logs address, pitch and free bytes.
  - Best fit; among equal blocks the one that has been free for the longest
    time. Sizes are rounded to 4 bytes, and a rest under 16 bytes stays with the
    block. These are the rules of a [linear local heap](../directx/ddraw.md#video-memory-heap).
  - Where the runtime finds the place only the pitch is aligned, not the start.
  - The heap's `ddsCaps` and `ddsCapsAlt` name what may not lie in it (BASE 214h:
    primary, flip, back buffer): an offscreen flipping chain in nonlocal
    memory is `DDERR_OUTOFVIDEOMEMORY`.
  - A mipmap chain is one `CreateSurface` with the whole list, as in local memory.
  - The driver may choose local memory: BASE puts a texture that is also a
    `3DDEVICE` there, and the surface then has the local caps.
  - An RGB format other than the screen's for anything but a texture or a depth
    buffer needs the driver's `CanCreateSurface`, as in local memory; else it is
    `DDERR_INVALIDPIXELFORMAT` (ATIR3).
  - Nonlocal surfaces are lost with the local ones, their bytes are free at once,
    and `Restore` works only in the mode they were made in.
- **Test** (`wdm.img`): `W16AGP.DRV` is `tests/w16disp.asm` with a
  1 MiB heap (`19h`: linear, nonlocal, write combining). Its HAL DLL
  `W16THAL.DLL` answers `GetDriverInfo`, records `UpdateNonLocalHeap`
  and checks every nonlocal surface it is given (address in the heap,
  `VMEMHEAP` addresses, card address = `fpGARTDev` + offset).
  `HALTEST /N` checks the caps, the heap's total and free bytes, creates
  a nonlocal plain surface and texture, writes and reads them, copies
  local to nonlocal and back, gets `DDERR_OUTOFVIDEOMEMORY` for a
  surface larger than the heap and all the bytes back after release.
  It also checks the choice between equal holes, textures with local memory
  free and full, and lost surfaces, their bytes and `Restore`.
