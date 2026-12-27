# Win16 host for native display drivers: specification

What a Windows 95/98 display minidriver (a 16-bit `.DRV`) expects from
the system around it, written for the implementation in `w16/`
(`W16HOST.DLL`). Stage DX-10 of [../directx/plan.md](../directx/plan.md).

Sources, all allowed by [../CLEANROOM.md](../CLEANROOM.md):

- Windows 95 DDK headers as republished in open projects: `dibeng.h`,
  `dibeng.def`, `gdidefs.h`, `minivdd.h`, `ddrawi.h` (copies in the MIT
  licensed VMDisp9x driver, github.com/JHRobotics/vmdisp9x, `ddk/`).
- The Windows 3.0 DDK "Device Driver Adaptation Guide" (display driver
  entry points, GDIINFO, PDEVICE), the Windows 95 DDK "Display Drivers"
  and "Virtual Display Device" chapters.
- The NE executable format as published by Microsoft (the "Executable-
  File Header Format" of the Windows 3.x SDK) and in public books (Pietrek,
  "Windows Internals"; Schulman et al., "Undocumented Windows").
- Wine's KERNEL spec file (`dlls/krnl386.exe16/krnl386.exe16.spec`,
  LGPL) for KERNEL ordinals.
- Open source display minidrivers built on the DIB engine (VMDisp9x and
  Michal Necasek's boxv9x it is based on): how a minidriver uses DIBENG,
  KERNEL and the VDD, from the driver's side.
- Velocity9x (github.com/michaeldale/velocity9x, GPL), an open source
  Windows 98 display driver: its notes on `DIB_ExtTextOutExt` and the two
  callbacks a minidriver hands it (section 5, text). Only the interface is
  taken from it, no code.
- Observed behaviour: our loader's log of what the Windows 98 drivers
  `CIRRUSMM.DRV` and `FRAMEBUF.DRV` import and call (section 8). Their
  code is never disassembled; a fault in them gives the usual fault
  report ([../CLEANROOM.md](../CLEANROOM.md), "Fault reports").

"Our choice" marks decisions that no source dictates. "(verify)" marks
facts to be confirmed by observation before code depends on them.

## 1. The picture

```
 our GDI32 (32-bit, flat)                  W16HOST.DLL (32-bit, flat)
   |  W16_CallProc(Enable/BitBlt/...)        - NE loader, selectors
   v                                         - built-in KERNEL, DIBENG
 display minidriver .DRV (16-bit NE DLL) ---> KERNEL.xxx, DIBENG.xxx imports
   |  INT 2Fh 1684h -> VDD PM API            (16-bit stubs into 32-bit C)
   v
 VDD (device 0Ah, in our kernel) + the vendor's mini-VDD (VxD)
   + VFLATD for banked frame buffers
```

Windows 98 runs the display driver inside GDI.EXE's 16-bit world in the
System VM. win98rw has no 16-bit GDI: the driver runs inside the Win32
client of our DPMI host (all Win32 processes share one LDT, as on 9x),
and the 32-bit side plays GDI's part. The driver imports only KERNEL and
DIBENG (section 8), so those two are all the 16-bit "system" it sees.

## 2. Loading an NE module

Header fields used (offsets from the `NE` signature): entry table (04h),
flags (0Ch; 8000h = library, 0001h = single data), automatic data segment
number (0Eh), heap (10h) and stack (12h) sizes, CS:IP of the entry point
(14h), number of segments (1Ch) and module references (1Eh), offsets of
the segment table (22h), resource table (24h), resident names (26h),
module reference table (28h), imported names (2Ah), the file offset of
the non-resident names (2Ch), the alignment shift (32h).

Segments: each entry of the segment table gives the file sector (shifted
by the alignment), the length in the file (0 = 64 KiB), flags (0001h data,
0100h has relocations; others: moveable, preload, discardable, privilege
level) and the size to allocate (0 = 64 KiB). The automatic data segment
grows by the heap and stack sizes. The [selector limit](#ne-segment-allocation)
includes the allocation padding. Each segment gets its own memory and
one LDT selector: code is execute/read, data read/write, DPL 3,
byte granular, 16-bit unless the segment flags have bit 2000h set: then
the selector is 32-bit (D bit). Windows 98 drivers such as `ATIR3.DRV`
have 32-bit code segments called through 16:32 pointers (source type
11); loaded as 16-bit they fault at their first 32-bit prologue. Our choice: nothing is discarded or moved, all segments
are loaded at once, the memory is never swapped.

Relocations follow the segment's data in the file: a word count, then 8
bytes each: source type (0 low byte, 2 selector, 3 16:16 pointer,
5 offset, 11 16:32 pointer, 13 32-bit offset), flags (target kind in bits
0-1: 0 internal reference, 1 import by ordinal, 2 import by name,
3 operating system fixup; bit 2 additive), the source offset, then two
words: segment number and offset (internal; segment 0FFh means a moveable
entry, the second word is then its ordinal), module reference index and
ordinal, or module index and the offset of the name in the imported
names table. A non-additive fixup is a chain: the word at the source
offset holds the offset of the next place to fix, 0FFFFh ends it. An
additive fixup adds the target to what is there. Operating system fixups
are for floating point emulation and are ignored (all our CPUs have an
FPU; the 486SX is not a target).

For bounds, count the bytes written at each location, including the
selector of a 16:32 pointer. Non-additive chains need room to read a
word even at a byte fixup. A selector in the last word is valid.

Our compatibility rule for a call from USE32 code to a built-in Win16
stub comes from the ATIR3.DRV probe below. For a non-additive import
with source type 11 and a target in our 16-bit thunk segment, supply
a 16:16 entry point. The stub expects a 16:16 return address. Leave
the next two bytes untouched. Keep 16:32 for ordinary type 11 pointers,
including internal references. This is an observed caller convention,
not a general change to the NE pointer format.

Entry table: bundles of a count and a type: 0 skips that many ordinals,
0FFh holds moveable entries of 6 bytes (flags, `INT 3Fh`, segment,
offset), 0FEh constants, other values the segment of fixed entries of 3
bytes (flags, offset). Flag 01h exported, 02h the function uses the
module's shared data segment.

Names: the resident and non-resident name tables are length-prefixed
strings each followed by an ordinal; the first entry is the module name
(or the description). Names compare case-insensitively.

### Static imports from the system directory

On Windows 98 SE in 86Box, a small NE executable in the StartUp
folder imported ordinal 1 from NEDLLSZ by name in the module table.
The only copy of NEDLLSZ.DLL was in the Windows system directory.
The DLL ran all 28 [segment checks](#ne-segment-allocation).
Under W16RUN on win98rw the same pair worked side by side. With
only the system copy the executable faulted at its first imported
call and exited with code 255. After adding the lookup, it exited
with code zero and logged the same 28 rows as the local copy.

Our search order for a static import is an already loaded module,
a built-in module, a DLL next to the importing module, then a DRV
there. If neither file exists and the name has no path component,
try the DLL in GetSystemDirectory. Keep an existing local file's
load failure. KERNEL.LoadLibrary shares this last directory lookup
and keeps its own earlier search steps.

### Library entry points

Exported functions of a library that start with `MOV AX,DS ; NOP` or
`PUSH DS ; POP AX ; NOP` get those three bytes replaced by
`MOV AX,<automatic data selector>`, so that the following standard
prologue loads the library's DS (the Windows loader does this, described
in the books listed above).

Library initialisation: after loading and fixing all segments, a library
with an entry point is called there with DI = instance handle (its data
selector), DS = its data segment, CX = heap size, ES:SI = command line
(we pass 0:0). AX = 0 on return means the library refuses to load.

Imported modules are looked up among the loaded ones, then our built-in
modules (KERNEL, DIBENG, USER, GDI and others), then `name.DLL` and
`name.DRV` next to the importing module. `GetModuleHandle` of a built-in
module's name finds it even when no module imports it: USER and KERNEL
are always loaded in Windows, and drivers look them up by name.

A module's own name can differ from its file's. SE's Matrox driver
`MGAPDX64.DRV` is the module DISPLAY, imports MGALLX64, and
`MGALLX64.DLL` calls itself MGAX64. So an entry of the module reference
table stands for the module that was loaded for it, whatever that calls
itself, and `GetModuleHandle` with a name that no module has looks for a
loaded file of that name (`MGAXDD.DRV` asks for `mgapdx64.drv`).

Resources: the resource table starts with the alignment shift, then type
entries (type id, count, a reserved dword) each followed by 12-byte name
entries (offset and length in alignment units, flags, id, two reserved
words), ended by a zero type id. Ids with bit 15 set are integers,
otherwise offsets of length-prefixed names in the resource table.

## 3. Calls between 32-bit and 16-bit code

- Pascal calling convention, far calls: arguments pushed from first to
  last, so the last argument is nearest the return address; the callee
  removes them (`RETF n`); results in AX or DX:AX. The callee keeps SI,
  DI, BP, DS, SS:SP (and the high halves of the 32-bit registers, our
  choice to keep all of them in both directions); AX, BX, CX, DX, ES and
  the flags are free.
- `CreateDIBPDevice` (DIBENG 300) returns its result in EAX, not DX:AX
  (stated in `dibeng.h`): our stubs set both.
- 32 -> 16: the host has one 16-bit stack segment (32 KiB). A call copies
  the arguments below the current top, puts a far return address to a
  return stub in the host's 16-bit thunk segment, loads the 16-bit SS:SP
  and the given registers and jumps. The return stub jumps far back to
  32-bit code, which restores the flat stack and selectors (FS for the
  thread block).
- The display driver has a shorter way (`W16_CallArgs`): GDI32 lays the arguments out as they are on the 16-bit
  stack, no registers go in and only DX:AX comes back through a return stub of its own. If nobody holds the Win16
  mutex and the thread was the last to call, taking it is a few stores: the DLLs are shared, so no other thread
  runs in them meanwhile. The thread finds its id in its TEB at 10Ch.
- 16 -> 32: every entry point of a built-in module is a stub in the thunk
  segment that pushes an id and jumps far to the 32-bit dispatcher. The
  dispatcher saves all registers on the 16-bit stack, switches to the flat
  stack, runs the C function with a pointer to the frame (arguments read
  from it), stores AX and DX and returns through the stub's `RETF n`.
- Calls nest (a driver calling DIBENG which calls back into the driver).
  Our choice: one 16-bit stack and one caller at a time (the "Win16
  mutex" of Windows 9x will be a lock around the host when GDI32 uses it
  from several threads and processes).

## 4. KERNEL entry points

Ordinals as Windows exports them (Wine's spec), argument bytes for the
Pascal `RETF`. Those imported by the observed drivers are marked *.

| Ord | Name | Args | Behaviour |
|---|---|---|---|
| 3 | GetVersion | 0 | AX = 5F03h (Windows 3.95), DX = DOS version 070Ah |
| 1, 137 | FatalExit, FatalAppExit | 2, 6 | logged, then the process ends |
| 4 | LocalInit | 6 | (segment, start, end): the local heap of that segment (0: the caller's DS) from start to end; start 0 puts it after the segment's data with end as its size. Returns 1 |
| 5, 6, 7 | LocalAlloc, LocalReAlloc, LocalFree | 4, 6, 2 | in the caller's DS. Without a LocalInit the heap is the NE header's heap size after the automatic data segment's data. Our choice: the block list is kept outside the segment and nothing moves, so a handle (moveable or not) is the block's near address; LocalReAlloc grows in place when the next block allows, else moves a moveable block. `LMEM_ZEROINIT` 40h, `LMEM_MOVEABLE` 2 |
| 8, 9, 10 | LocalLock, LocalUnlock, LocalSize | 2 | the handle itself; 0; the block's size (rounded to 4) |
| 22 | GlobalFlags | 2 | Low byte is the [lock count](#global-lock-counts-on-windows-98-se), bit 8 discardable, bit 14 discarded |
| 59 | WriteProfileString | 12 | (section, key, string) into WIN.INI |
| 74 | OpenFile | 10 | (name, OFSTRUCT, style): KERNEL32's OpenFile ([where it looks](../testing/win32.md#where-openfile-looks)), whose OFSTRUCT is the same 136 bytes; FFFFh on failure; 1 for OF_EXIST, OF_PARSE, OF_DELETE |
| 82, 83, 84, 86 | _lread, _lcreat, _llseek, _lwrite | 8, 6, 8, 8 | (file, buffer, count), (path, attributes), (file, offset, origin), (file, buffer, count); FFFFh / FFFFFFFFh on failure |
| 133 | GetExePtr | 2 | the module handle of an instance, module or segment handle; 0 if none |
| 169 | GetFreeSpace | 2 | DX:AX = the free physical memory KERNEL32 reports |
| 334, 335, 336 | IsBadReadPtr, IsBadWritePtr, IsBadCodePtr | 6, 6, 4 | 1 when the selector is null, a GDT selector, not present, of the wrong kind (code for IsBadCodePtr, writable data for IsBadWritePtr) or shorter than offset + size |
| 340 | DiagOutput | 4 | to our debug log |
| 348 | hmemcpy | 12 | (dest, src, count): our huge blocks are flat behind one selector, so one move |
| 349, 350 | _hread, _hwrite | 10 | 32-bit counts |
| 353 | lstrcpyn | 10 | (dest, src, n): at most n - 1 characters and a zero; returns dest |
| 357, 358, 359 | MapSL, MapLS, UnMapLS | 4 | 16:16 -> flat; flat -> a new 64 KiB data selector (offset 0); frees it |
| 518 | _CallProcEx32W | variable | (nParams, convert, proc, p1, ..., pn), C convention (the caller pops): bit i of convert marks parameter i + 1 as a 16:16 pointer to translate; the top bit of nParams (CPEX_DEST_CDECL) changes nothing here |
| 15 | GlobalAlloc | 6 | (flags, size) -> even handle, 40h requests zero initialization; DX = the flags, with 2 (moveable) added for 2000h (DDESHARE), as Windows 98 SE leaves it |
| 16 | GlobalReAlloc | 8 | (handle, size, flags) -> handle, contents kept up to the smaller size. May change handle on growth. GMEM_MODIFY changes flags only |
| 17 | GlobalFree | 2 | 0 on success, the handle if it fails; on a GlobalDOSAlloc selector it frees the block's conventional memory as GlobalDOSFree does (W16TEST 119) |
| 18 | GlobalLock | 2 | DX:AX = (handle + 1):0 for an allocated block, zero for a discarded block |
| 19, 20, 21 | GlobalUnlock, GlobalSize, GlobalHandle | 2 | Unlock returned the remaining count on discardable blocks and zero on ordinary blocks. Size in bytes rounded up to 32. GlobalHandle(selector) returned DX:AX = selector:handle |
| 111, 112 | GlobalWire, GlobalUnWire | 2 | GlobalWire counts locks on both kinds of block. GlobalUnWire returned 0 while still locked and FFFFh at zero |
| 23, 24 | LockSegment, UnlockSegment | 2 | Both returned the even handle. FFFFh selects the caller's DS |
| 47* | GetModuleHandle | 4 | name (or 0:handle) -> module handle |
| 48 | GetModuleUsage | 2 | the module's reference count |
| 49 | GetModuleFileName | 8 | (handle, buffer, size) |
| 50* | GetProcAddress | 6 | (handle, name or 0:ordinal) -> 16:16 |
| 57, 58 | GetProfileInt/String | 10/18 | WIN.INI |
| 60*, 61*, 62* | FindResource, LoadResource, LockResource | 10, 4, 2 | section 2; the loaded resource is a global block |
| 81, 85 | _lclose, _lopen | 2, 6 | through CreateFile; the Win32 handle is the HFILE (they fit 16 bits here), FFFFh on failure |
| 88* | lstrcpy | 8 | returns the destination |
| 91 | InitTask | 0 | returns 1 (DLLs that link a C startup import it) |
| 95 | LoadLibrary | 4 | an NE module. A name without a directory is tried as given, then in the directory of the module whose code calls, then in the system directory (`ATI2DRAE.DRV` loads its `ATI2I9AE.DLL` so) |
| 102 | DOS3Call | 0 | register based, as INT 21h. Our choice: AH=30h answers 7.10 (AX=0A07h, BX=FF00h). The carry flag comes back as from INT 21h |
| 115* | OutputDebugString | 4 | to our debug log |
| 127* | GetPrivateProfileInt | 14 | (section, key, default, file) |
| 128, 129 | Get/WritePrivateProfileString | 22, 16 | |
| 131 | GetDOSEnvironment | 0 | DX:AX = an empty environment |
| 132, 178 | GetWinFlags, `__WINFLAGS` | 0, constant | 2C29h as Windows 98 SE gives it: WF_PMODE, WF_CPU486, WF_ENHANCED, WF_80x87, WF_PAGING (800h) and 2000h |
| 149 | GetVersionEx | 4 | fills an OSVERSIONINFO of the size it states: 4.10, build 040A07CEh, platform 1 (Windows) |
| 166 | WinExec | 6 | refused (returns 2) |
| 170* | AllocCStoDSAlias | 2 | a data selector with the same base and limit |
| 171 | AllocDStoCSAlias | 2 | the reverse |
| 174*, 181, 182, 190*, 195*, 179, 194, 183, 193 | `__A000H`, `__B000H`, `__B800H`, `__E000H`, `__C000H`, `__D000H`, `__F000H`, `__0000H`, `__0040H` | constants | selectors (64 KiB) for those real-mode segments, written by offset or selector fixups |
| 113, 114 | `__AHSHIFT`, `__AHINCR` | constants | 3 and 8 |
| 175*, 176* | AllocSelector, FreeSelector | 2 | AllocSelector(0) = empty selector, else a copy; DX unchanged |
| 177* | PrestoChangoSelector | 4 | (source, destination): destination = source with code and data swapped; ES comes back 0, DX unchanged; source 0: destination gets base 0 and limit 0, result 0 |
| 184*, 185* | GlobalDOSAlloc, GlobalDOSFree | 4, 2 | conventional memory: DX = segment, AX = selector; the size is rounded up to 32 bytes (GlobalSize of a 1000-byte block is 1024); GlobalDOSFree returns 0 (the selector if it fails) and, like FreeSelector, gives the caller 0 in DS or ES where they held the freed selector (S3MM.DRV frees the block in ES; W16TEST 118) |
| 186*, 187*, 188, 189* | Get/SetSelectorBase, Get/SetSelectorLimit | 2, 6, 2, 6 | The getters return a DWORD. SetSelectorBase returns the selector on success. [SetSelectorLimit](#win16-selectors-on-windows-98-se) clears AX and preserves DX. |
| 196 | SelectorAccessRights | 6 | (selector, 0 get / 1 set, rights) |
| 217*, 218, 220*, 224*, 225*, 226* | RegOpenKey, RegCreateKey, RegCloseKey, RegQueryValue, RegQueryValueEx, RegSetValueEx | 12, 12, 4, 16, 24, 24 | the registry through ADVAPI32; keys are 32-bit on both sides |
| 216*, 219*, 221, 222, 223*, 227 | RegEnumKey, RegDeleteKey, RegSetValue, RegDeleteValue, RegEnumValue, RegFlushKey | 16, 8, 20, 8, 32, 4 | as above. Names and data come back through a buffer of ours and only the bytes they take are written to the caller: drivers pass a size larger than what is left of their stack segment (our 32-bit API checks the whole buffer and would answer 87) |
| 513, 514, 515, 516 | LoadLibraryEx32W, FreeLibrary32W, GetProcAddress32W, GetVDMPointer32W | 12, 4, 8, 6 | the generic thunk entry points: a 32-bit DLL's handle and procedures, a 16:16 pointer's flat address |
| 517 | CallProc32W | variable | (p1, ..., pn, proc, convert, n), Pascal: calls the 32-bit stdcall `proc(p1, ..., pn)`; bit i of `convert` marks parameter n - i as a 16:16 pointer to translate; the caller's 12 + 4n bytes are popped |
| 230*, 231, 191, 192, 197, 198, 23, 24 | page locks, fixing, segment locks | 2 | nothing to do: nothing moves or swaps |

USER (built in, ordinals as Windows exports them):

| Ord | Name | Args | Behaviour |
|---|---|---|---|
| 176 | LoadString | 10 | (instance, id, buffer, size): string id % 16 of the RT_STRING (6) block id / 16 + 1, each string a length byte and the characters; copied with a terminating zero, the length returned; 0 if absent |

AllocSelector, AllocCStoDSAlias and AllocDStoCSAlias keep the 32-bit (D)
bit of the source selector.

Still missing and to add when a driver asks: `Get/SetSelectorBase` on
selectors of other processes.

### NE segment allocation

On the Windows 98 SE Rage Pro PCI desktop in 86Box, two small NE
executables and a DLL compared the segment limit from LSL with
KERNEL.20 (GlobalSize). Each used a table of 28 segments. We recorded
the selector type with LAR, ignoring the accessed bit. The DLL had
a single automatic data segment with a 400h heap. Both executables
used their automatic data segment for the stack (1000h), one with
a 400h heap and one without a heap.

| Requested bytes | GlobalSize in bytes | Limit |
|---|---|---|
| 1, 15 through 30 | 32 | 31 |
| 31 through 33, 56 through 62 | 64 | 63 |
| 63 through 65 | 96 | 95 |
| 7EE0h or 7EECh | 7F00h | 7EFFh |
| FFF1h or FFFEh | 10000h | FFFFh |
| FFFFh or 10000h | 10020h | 1001Fh |

These results fit adding two bytes and rounding up to a multiple
of 32, including for code and uninitialized data. With 15Eh bytes
of initialized automatic data the DLL reported 560h. The executables
reported 1960h and 1560h respectively, an extra 400h in each case.
Our choice is to keep the logical size for fixups and initial SP.
We add the EXE reserve up to 64 KiB before rounding and allocate
the full range covered by the descriptor.

W16HOST still assigns one selector per NE segment. On Windows 98 SE
the selector for a 15-byte code segment immediately after the 64 KiB
data segment instead described 32 bytes of data, eight selector
numbers above the preceding selector. GlobalSize returned zero for
that selector. We did not reproduce this layout.

### Global memory handles on Windows 98 SE

On 86Box Rage Pro PCI with the BASE driver, three standalone NE
programs called KERNEL by ordinal. The first used the flags and sizes
seen in the display driver's Win16 calls. The second varied the flags
and tested allocation boundaries. The third resized blocks. The same
programs ran under W16RUN. We compared all 28 rows using the relation
between handle and selector, since selector numbers vary by process.

- The selector from GlobalLock was one greater than the handle with
  flags 0, 2, 40h, 42h, 2000h, 2002h, 2042h and 2070h. For example,
  with 2042h and 36 bytes Windows returned handle 257Eh, selector
  257Fh and size 64. With 2000h and 65,537 bytes it reported 65,568.
- A zero-byte allocation with flags 2 or 2000h returned a handle.
  GlobalLock and GlobalSize returned zero and GlobalFlags gave 4000h.
  Resizing an empty block to 36 bytes kept its handle. Resizing a
  36-byte block to zero with flags 0 or 2 returned zero and left the
  original block accessible at the old size.
- Growth from 32 to 65,537 bytes changed the handle. Shrinking from
  65,537 to 32 bytes kept it. W16HOST uses a new run of selectors
  when growth needs additional 64 KiB tiles. It releases the tail
  when shrinking. The host keeps its existing non-moving heap model.

Another NE probe passed FFFFh, DS, the even handle for DS, a global
allocation handle, its selector and zero to KERNEL.23, .24 and .21.
With DS = 27C7h both segment calls returned 27C6h for the first
three arguments. Both returned 25D6h for the allocation handle
25D6h and its selector 25D7h. GlobalHandle returned the selector
in DX and the even handle in AX for either form of each segment,
but returned zero for FFFFh. All three returned zero for zero.
A second probe passed each selector and handle to GlobalLock. In
each case DX was the odd selector. GlobalUnlock returned zero.
W16TEST.DRV checks the special argument and its own NE data segment.

### Global lock counts on Windows 98 SE

Four standalone Win16 programs compared GlobalFlags, the pointers
returned and the results in AX on the Rage Pro PCI guest and under
W16RUN. The programs included 36-byte blocks like the one passed to
[IDC_EnableCRTController](#the-base-controller-call). All 37 rows
now match after normalizing handles and selectors. The original
host differed in 27 rows, including every GlobalWire case.

* Two GlobalLock calls left GlobalFlags at zero with flags 2042h
  and 2070h, the two combinations used by the ATI driver and helper.
  With 0100h, 0102h, 0142h, 2102h or 2142h, GlobalFlags went from
  0100h to 0101h to 0102h. Four locks followed by two GlobalUnlock
  calls gave AX=3 then AX=2. Extra unlocks at zero returned zero.
  The 256th lock took the low byte from FFh to zero.
* Two GlobalWire calls raised the count to two even on blocks
  allocated with 2 or 2070h. GlobalUnWire returned 0 then FFFFh.
  A GlobalLock and GlobalUnlock pair between GlobalWire and
  GlobalUnWire left one lock. On a discardable block both APIs
  used the same counter.
* A zero-size allocation with 0102h gave 4100h and GlobalLock
  failed. Growing it to 36 bytes with flags 2 gave 0100h. Ordinary
  resizing preserved the original discardable bit and count, even
  when growing to 65537 bytes changed the handle.
* GMEM_MODIFY left the size at 64 bytes for requested sizes 0 and
  99. On an allocated block the new flags selected the discardable
  bit. Clearing it on a locked block left the count at one even
  after GlobalUnlock. Setting it on an empty block with flags 180h
  left GlobalFlags at 4000h.

## 5. DIBENG

`DIBENG.DLL` is the DIB engine: all GDI drawing operations on packed
pixel bitmaps of 1, 4, 8, 15/16, 24 and 32 bits per pixel, the screen
being one such bitmap. A minidriver exports GDI's display driver entry
points (section 6), forwards most of them to DIBENG and handles itself
only what is chip-specific: mode setting, palette registers, the
hardware cursor, accelerated blits, `Control` escapes for DirectDraw.

Entry points by ordinal, with argument bytes (from the prototypes in
`dibeng.h`; WORD 2, DWORD and far pointers 4):

| Ord | Function | Args | | Ord | Function | Args |
|---|---|---|---|---|---|---|
| 1 | DIB_BitBlt | 32 | | 21 | DIB_DibToDevice | 32 |
| 2 | DIB_ColorInfo | 12 | | 22 | DIB_SetPalette | 8 |
| 3 | DIB_Control | 14 | | 23 | DIB_GetPalette | 8 |
| 4 | DIB_Disable | 4 | | 24 | DIB_SetPaletteTranslate | 4 |
| 5 | DIB_Enable | 18 | | 25 | DIB_GetPaletteTranslate | 4 |
| 6 | DIB_EnumDFonts | 16 | | 26 | DIB_UpdateColors | 12 |
| 7 | DIB_EnumObj | 14 | | 27 | DIB_StretchBlt | 40 |
| 8 | DIB_Output | 28 | | 28 | DIB_StretchDIBits | 50 |
| 9 | DIB_Pixel | 16 | | 29 | DIB_SelectBitmap | 16 |
| 10 | DIB_RealizeObject | 18 | | 30 | DIB_BitmapBits | 16 |
| 11 | DIB_StrBlt | 30 | | 101 | DIB_Inquire | 4 |
| 12 | DIB_ScanLR | 14 | | 102 | DIB_SetCursorExt | 8 |
| 13 | DIB_DeviceMode | 12 | | 103 | DIB_MoveCursorExt | 8 |
| 14 | DIB_ExtTextOut | 40 | | 104 | DIB_CheckCursorExt | 4 |
| 15 | DIB_GetCharWidth | 24 | | 105 | DIB_BeginAccess | 14 |
| 16 | DIB_DeviceBitmap | 14 | | 106 | DIB_EndAccess | 6 |
| 17 | DIB_FastBorder | 28 **(verify)** | | 300 | CreateDIBPDevice | 14 |
| 18 | DIB_SetAttribute | 12 | | 400 | DIB_RealizeObjectExt | 22 |
| 19 | DIB_DibBlt | 26 | | 401 | DIB_DibBltExt | 30 |
| 20 | DIB_CreateDIBitmap | 0 | | 402 | DIB_EnumObjExt | 18 |
| | | | | 403 | DIB_ExtTextOutExt | 48 |
| | | | | 404 | DIB_UpdateColorsExt | 16 |
| | | | | 405-408 | DIB_Set/GetPalette(Translate)Ext | 12, 12, 8, 8 |

The `...Ext` forms take the display's PDEVICE as an extra last argument
(the engine can drive several screens). The cursor functions take the
cursor shape / position and the PDEVICE.

The screen's PDEVICE is a `DIBENGINE` header (layout in `dibeng.h`):
type `'RP'` (5250h) for a device the engine draws on, width, height,
bytes per line, planes (1), bits per pixel, the scan line delta, a far
pointer back to the PDEVICE, the 48-bit pointer to the bits
(`deBitsOffset` 32-bit offset + `deBitsSelector`: the frame buffer
selector), `deFlags` (MINIDRIVER, PALETTIZED, VRAM, BANKEDVRAM, FIVE6FIVE,
BUSY, ...), version 0400h, a far pointer to a BITMAPINFO (the colour
table for palettized modes), and the minidriver's `deBeginAccess` /
`deEndAccess` callbacks, which the engine calls around every access to
the frame buffer (to exclude the hardware cursor or wait for the
accelerator). The minidriver fills this header in its `Enable`; memory
bitmaps the engine makes itself (`CreateDIBPDevice`, `DIB_BitmapBits`,
`DIB_DeviceBitmap`) carry the same header.

Our DIBENG (`w16/dibeng.c`) is 32-bit C behind the stubs: it reads the
16:16 pointers it is given through the selectors' bases and draws into
flat memory. A BUSY bit in `deFlags` makes the engine fail the call so
that GDI retries later (**(verify)** how GDI treats it; we are GDI, so
our choice). What it does so far:

- `CreateDIBPDevice(lpInfo, lpDevice, lpBits, wFlags)` fills a
  DIBENGINE header for a DIB; a bottom-up DIB (positive height) gets
  the address of its top line and a negative delta. With `VRAM` (8000h)
  in `wFlags` the surface is the screen and stays top-down whatever the
  sign of the height. At 16 bpp with BI_BITFIELDS and the red mask F800h
  the header gets FIVE6FIVE (0040h) even when `wFlags` lacks it: the
  Rendition drivers rely on it. Without masks, or with those of 5:5:5,
  the caller's bit stays (a probe on SE; W16HIGH.DRV). BOXV9X (BASE `GFX010`, public source) describes
  its frame buffer with a positive height and `VRAM`, and draws the
  right way up on Windows 98 SE (QuickInstall installs it for QEMU's
  `-vga std`); W16TEST check 120. Returns the header size (30h) in DX:AX and EAX.
- `DIB_Enable` with InquireInfo supplies the [initial GDIINFO](#initial-gdiinfo)
  and returns 6Eh in AX. With EnableDevice it records the screen PDEVICE and makes its header that of
  a DIB in memory of one 24-bit pixel: type 4449h, width and height 1, width bytes and delta 4, flags 4, version 400h, with a
  BITMAPINFOHEADER of the engine's. The driver then sets the fields of its screen.
- `DIB_SetPaletteTranslate` returns with ES = the selector of the screen PDEVICE, `DIB_Enable` with that of its lpDevice (seen
  on Windows 98 SE in a log of the registers around the calls of Matrox's `MGA.DRV`). `MGA.DRV` writes its PDEVICE through that ES. With
  the caller's ES kept, it wrote into its own data, and the PDEVICE stayed that of one pixel. `W16DISP.DRV` checks both.
- `DIB_RealizeObject` for pens and brushes (solid, hatched, pattern;
  the DDK brush layout), `DIB_ColorInfo` (RGB <-> physical colour for
  every depth; palettized modes by nearest entry of the colour table),
  `DIB_BitBlt` with all 256 ROP3 codes, overlapping copies, mono <->
  colour conversion, `DIB_Output` (scan lines, rectangle, polyline;
  -1 for the rest so that GDI simulates them), `DIB_Pixel`,
  `DIB_DibToDevice`, palette and palette translate functions.
- Every access to a minidriver's surface goes between its
  `deBeginAccess` and `deEndAccess`.
- Text: `DIB_ExtTextOut` and `DIB_ExtTextOutExt` (below).
- Stretching: `DIB_StretchBlt(lpDestDev, x, y, cx, cy, lpSrcDev, sx, sy,
  scx, scy, dwRop3, lpPBrush, lpDrawMode, lpClipRect)` (ordinal 27, 40
  bytes) and `DIB_StretchDIBits(lpDestDev, fGet, x, y, cx, cy, sx, sy,
  scx, scy, lpBits, lpBitmapInfo, lpTranslate, dwRop3, lpPBrush,
  lpDrawMode, lpClipRect)` (ordinal 28, 50 bytes), from the prototypes in
  `dibeng.h`. A negative extent mirrors that axis (the rectangle then
  ends at the given coordinate, as in GDI). Every ROP3, brushes and the
  same colour conversions as `BitBlt`; a DIB's colours come from its
  colour table, or from `lpTranslate` (an index -> physical colour table
  of WORDs) when given. The source rectangle of a bottom-up DIB is
  counted from its bottom line, as GDI's `StretchDIBits` counts it. The
  pixel is the nearest one (`STRETCH_DELETESCANS`); when the DRAWMODE's
  `StretchBltMode` (offset 36) is `STRETCH_ANDSCANS` (1) or
  `STRETCH_ORSCANS` (2) and the image shrinks, the source pixels that
  fall on one destination pixel are ANDed or ORed (our choice: the
  halftone mode is treated as deleting scans). `fGet` (reading bits
  back) and RLE or unknown DIB formats return -1 so that GDI does them
  itself (our choice; our GDI32 never asks the driver for those).
- The software cursor, for minidrivers without a hardware one, which
  forward `SetCursor`, `MoveCursor` and `CheckCursor` to
  `DIB_SetCursorExt(lpCursorShape, lpDevice)` (102),
  `DIB_MoveCursorExt(absX, absY, lpDevice)` (103) and
  `DIB_CheckCursorExt(lpDevice)` (104). The shape is GDI's `CURSORSHAPE`
  (Wine's `CURSORICONINFO`): hot spot x and y, width, height, width
  bytes (WORDs), planes and bits per pixel (BYTEs), then the AND mask
  and the XOR mask. A monochrome cursor has both masks with the width
  bytes given; a colour cursor (bits per pixel equal to the screen's) has
  a 1 bpp AND mask with word aligned rows and the XOR mask in the
  screen's format (our reading of the layout; a colour cursor of another
  depth is refused and nothing is shown). AND 0 / XOR 0 is black, 0 / 1
  white, 1 / 0 the screen, 1 / 1 the screen inverted (32 bpp: the top
  byte stays). The engine draws the cursor into the surface and keeps
  the pixels under it; a null shape takes it off. At most 64x64 (our
  choice).
- Cursor exclusion: every access of the engine to the cursor's surface
  whose rectangle touches the cursor takes it off, and the last matching
  end of access draws it again (with the new position, if it moved in
  between). `DIB_BeginAccess(lpDevice, left, top, right, bottom, wFlags)`
  (105) and `DIB_EndAccess(lpDevice, wFlags)` (106) do the same for a
  minidriver's own drawing when `wFlags` has `CURSOREXCLUDE` (8);
  `FB_ACCESS` is 1. A minidriver may use them as its `deBeginAccess` /
  `deEndAccess`. The engine still calls the minidriver's callbacks with
  `FB_ACCESS` only (our choice: what Windows 98's engine passes is not
  documented; drivers with a hardware cursor have nothing to exclude).
  `DIB_CheckCursorExt` draws a cursor that an access or a BUSY surface
  kept off. There is one cursor (our choice), on the surface of the
  last `DIB_SetCursorExt`.
- Bits and scanning, from the Windows 3.1 DDK's descriptions of the
  driver entry points of the same numbers:
  - `DIB_ScanLR(lpDestDev, X, Y, dwPhysColor, wStyle)` (12, 14 bytes):
    from (X, Y) along the line, to the right or with `wStyle` bit 1 (2)
    to the left, the x of the first pixel that has the colour (bit 0
    set) or any other colour (bit 0 clear); -1 when the edge is reached,
    8000h when (X, Y) is off the surface. The starting pixel counts (our
    choice). GDI's flood fill uses it.
  - `DIB_GetCharWidth(lpDestDev, lpBuffer, wFirstChar, wLastChar,
    lpFontInfo, lpDrawMode, lpFontTrans)` (15, 24 bytes): one WORD per
    character of the range, the glyph width of a raster font (characters
    outside the font: the default character's); returns 1. The
    DRAWMODE's extra spacing is not added (our choice).
  - `DIB_StrBlt(lpDestDev, x, y, lpClipRect, lpString, wCount,
    lpFontInfo, lpDrawMode, lpTextXForm)` (11, 30 bytes): `ExtTextOut`
    without widths, opaque rectangle and options; 80000000h on failure.
  - `DIB_BitmapBits(lpDevice, fFlags, dwCount, lpBits)` (30, 16 bytes):
    a bitmap's bits as `Get/SetBitmapBits` see them, top line first,
    lines of the bitmap's width in bytes: `DBB_SET` (1) from `lpBits`,
    `DBB_GET` (2) into it, `DBB_COPY` (4) from the bitmap whose PDEVICE
    `lpBits` is (same depth). `dwCount` is taken as bytes (our reading
    of "bits"); returns what was copied.
  - `DIB_DibBlt(lpBitmap, fGet, iStart, cScans, lpDIBits, lpBitmapInfo,
    lpDrawMode, lpTranslate)` (19, 26 bytes) and `DIB_DibBltExt` (401,
    the same and the display's PDEVICE, 30 bytes): `Get/SetDIBits` of a
    device bitmap (the driver's `DeviceBitmapBits`). Scans count from the
    bottom line of a bottom-up DIB, from the top line of a top-down one;
    `lpDIBits` holds scans `iStart` .. `iStart + cScans - 1` in that
    order; the narrower width wins. Setting converts through the DIB's
    colour table (or `lpTranslate`, an index -> physical table); getting
    writes the colour table of an indexed DIB of the bitmap's own depth,
    the RGB values of a 16/24/32 bpp DIB, and for a 1 bpp DIB of a
    colour bitmap 1 where the pixel is the DRAWMODE's background colour
    and 0 elsewhere (the DDK's rule). A null `lpDIBits` only sets
    `biSizeImage`. Returns the scans copied, -1 for RLE and for an
    indexed DIB of another depth when getting (left to GDI, our choice).

### Text

`ExtTextOut(lpDevice, x, y, lpClipRect, lpString, nCount, lpFontInfo,
lpDrawMode, lpTextXForm, lpCharWidths, lpOpaqueRect, wOptions)` (ordinal
14, 40 bytes of arguments) draws a string with the top left corner of its
first character cell at (x, y), clipped to `lpClipRect` (RECT of 16-bit
coordinates, right and bottom exclusive). A negative `nCount` only
measures: DX:AX = height:width of the string. `lpCharWidths`, when given,
holds the advance of each character; otherwise it is the glyph width plus
the DRAWMODE's `CharExtra` (and `TBreakExtra` for the break character).
`ETO_OPAQUE` (2) with `lpOpaqueRect` fills that rectangle (clipped) with
the background colour first; DRAWMODE `bkMode` OPAQUE (2) also paints the
cells' background. Colours are the DRAWMODE's physical `TextColor` and
`bkColor`. Returns the extent as for a negative count.

`lpFontInfo` is GDI's realized raster font, `FONTINFO` in `gdidefs.h`:
the `.FNT` header from `dfType` on (`dfType` bit 0 clear: raster). Our
GDI32 hands it in the 3.0 layout (our choice): `dfFlags` .. `dfReserved1`
present, so the character table starts 82 bytes in, entries of 6 bytes
(width, 32-bit offset of the glyph from the start of the FONTINFO), one
per character from `dfFirstChar` to `dfLastChar` and one after; a glyph
is columns of 8 pixels, `dfPixHeight` bytes each; `dfBitsOffset` and
`dfBitsPointer` locate the glyphs.

`DIB_ExtTextOutExt` (ordinal 403, 48 bytes) takes the same twelve
arguments and two far procedures of the minidriver, so that its
accelerator draws while the engine lays the string out (Velocity9x's
notes):

- `DrawTextBitmap(lpDevice, lpBits, wFlags, dwBkColor, dwFgColor, x, y,
  wWidthBytes, wHeight, lpClipRect)`, Pascal: a 1 bit per pixel bitmap
  of the string, `wHeight` rows of `wWidthBytes` bytes, the leftmost pixel
  in bit 7. `wFlags` bit 0: transparent (0 bits leave the screen alone).
- `DrawOpaqueRect(lpDevice, dwBkColor, x, y, cx, cy)`: the opaque
  rectangle, already clipped.

Observed with `CIRRUSMM.DRV` (section 8): its `ExtTextOut` calls
`DIB_ExtTextOutExt`; its bitmap callback expects the first pixel of the
bitmap at bit 7 - (x & 7) of the first byte (the alignment of the chip's
colour expansion), and draws a clipped bitmap wrongly. So our engine lays
out only the visible columns and rows, from the clipped left edge at that
alignment, and passes a clip equal to the bitmap. The callbacks run with
the DS the minidriver called the engine with.

`W16TEST` checks CreateDIBPDevice, ColorInfo, RealizeObject, Output,
BitBlt, ExtTextOut, ScanLR, GetCharWidth, StrBlt, BitmapBits, DibBlt,
DibBltExt, KERNEL's local heap, StretchBlt (enlarged, mirrored, shrunk and clipped),
StretchDIBits (an 8 bpp bottom-up DIB), the software cursor (shape,
move, exclusion by BitBlt and by `DIB_BeginAccess`, hiding) on memory
DIBs.

## 6. The display driver's entry points

GDI calls the driver by ordinal. These include the Windows 3.x
entries and the gamma ramp entry used on Windows 98.

| Ord | Function | | Ord | Function |
|---|---|---|---|---|
| 1 | BitBlt | | 17 | FastBorder |
| 2 | ColorInfo | | 18 | SetAttribute |
| 3 | Control (escapes) | | 19 | DeviceBitmapBits |
| 4 | Disable | | 20 | CreateBitmap |
| 5 | Enable | | 21 | DIBScreenBlt |
| 6 | EnumDFonts | | 22 | SetPalette |
| 7 | EnumObj | | 23 | GetPalette |
| 8 | Output | | 24 | SetPaletteTranslate |
| 9 | Pixel | | 25 | GetPaletteTranslate |
| 10 | RealizeObject | | 26 | UpdateColors |
| 11 | StrBlt | | 27 | StretchBlt |
| 12 | ScanLR | | 28 | StretchDIBits |
| 13 | DeviceMode | | 29 | SelectBitmap |
| 14 | ExtTextOut | | 30 | BitmapBits |
| 15 | GetCharWidth | | 31 | ReEnable |
| 16 | DeviceBitmap | | 32 | [DDIGammaRamp](#gdi-gamma-ramps) |
| | | | 101-104 | Inquire, SetCursor, MoveCursor, CheckCursor |

For DIB engine calls the arguments follow the function of the same
number in section 5. `Enable(lpDevice, style, lpDeviceType, lpOutputFile,
lpData)`:

1. GDI first calls it with style `InquireInfo` (1): the driver fills the
   `GDIINFO` at `lpDevice` (layout in `gdidefs.h`: version, technology,
   sizes in mm and pixels, bits per pixel, planes, numbers of brushes,
   pens, fonts, colours, the size of the PDEVICE it needs
   (`dpDEVICEsize`), capability bits for curves, lines, polygons, text,
   clipping and raster operations, aspect ratios, logical pixels per
   inch, `dpCaps1` (e.g. C1_DIBENGINE, C1_COLORCURSOR), ...) and returns
   its size. With `InfoContext` (8000h) set, it only describes, without
   touching the hardware. For the primary screen Windows 98 SE
   [passes three null pointers](#primary-display-enable-arguments)
   after the style on both calls.
2. Then with style `EnableDevice` (0) and `lpDevice` pointing to a block
   of `dpDEVICEsize` bytes: the driver sets the mode, fills the
   `DIBENGINE` header and its own data after it, and returns nonzero.
   The surface can be higher than the mode: `MGAPDX64.DRV`'s has 8737 rows, all of
   the video memory. The mode is dpHorzRes × dpVertRes of the GDIINFO.
   The chip's pointer can be on after it with whatever shape is in its memory
   (a black square in the corner on the V1000). As win98rw draws the pointer
   itself, GDI32 calls `SetCursor` (102) with a null shape, which takes the
   pointer off, after every Enable and ReEnable (our choice).
3. `Disable(lpDevice)` before the mode goes away (to a full screen DOS
   box or at exit); `ReEnable` for a mode change without unloading.

The mode comes from the registry and `SYSTEM.INI`, read by the driver
itself (observed: `GetPrivateProfileInt` calls in LibMain) and from the
VDD (`VDD_GET_DISPLAY_CONFIG`, section 7). VERITE.DRV reads only the
registry's `Resolution` and `BitsPerPixel` under
`HKEY_CURRENT_CONFIG\Display\Settings`. A program that watched
these values on SE saw the new mode there while the driver set it, also for a change
without `CDS_UPDATEREGISTRY`, and the old one again after. GDI32 does the
same around Enable and ReEnable.

`Control` carries the escapes: `QUERYESCSUPPORT` (8), the DCI and
DirectDraw escapes (`DCICOMMAND` = 3075, with `DDVERSIONINFO`,
`DDGET32BITDRIVERNAME`, `DDNEWCALLBACKFNS`, `DDCREATEDRIVEROBJECT`), see
[../directx/driver-model.md](../directx/driver-model.md) section 2.2
**(verify the numbers against `ddrawi.h`)**.

## 7. The VDD as the display driver sees it

The driver gets the VDD's protected mode API entry with `INT 2Fh`
AX=1684h, BX=000Ah (ES:DI, 0:0 if there is no VDD) and the VM handle
("magic number") with `INT 2Fh` AX=1683h (BX). It calls the entry with EAX
= function, EBX = VM handle and further registers per function. Function
numbers from `minivdd.h` (base 80h):

| EAX | Function | Use |
|---|---|---|
| 80h | VDD_DRIVER_REGISTER | ECX = bytes of visible screen, EDX = 0 to let the VDD virtualise, ES:DI = the driver's routine to restore the desktop mode after a full screen DOS box. EAX = the visible screen plus the VDD's VGA 4-plane area after it, where the driver's off-screen memory starts ([vdd.md](vdd.md#the-vga-4-plane-area)), or 80h on failure |
| 81h | VDD_DRIVER_UNREGISTER | |
| 82h | VDD_SAVE_DRIVER_STATE | after a mode set, the VDD records the register state |
| 83h | VDD_REGISTER_DISPLAY_DRIVER_INFO | |
| 84h | VDD_REGISTER_SSB_FLAGS | |
| 85h | VDD_GET_DISPLAY_CONFIG | fills a `DISPLAYINFO` (layout in `minivdd.h`: resolution, DPI, bpp, refresh range, [monitor limits](vdd.md#monitor-data), flags). While `ValidateMode` runs it describes the mode being validated |
| 86h, 87h | VDD_PRE_MODE_CHANGE, VDD_POST_MODE_CHANGE | around a mode set |
| 88h | VDD_SET_USER_FLAGS | |
| 89h | VDD_SET_BUSY_FLAG_ADDR | where the driver keeps its busy flag |

The VDD hosts the chip's mini-VDD (a VxD, `cirrus.vxd` for the 5446,
from the registry value `minivdd`), which registers a table of up to 49
callbacks (`REGISTER_DISPLAY_DRIVER`, bank get/set, the switches between
VGA and the high resolution mode, register save/restore, virtualisation
of the CRTC, sequencer, graphics controller and DAC ports, `GET_CHIP_ID`,
`GET_TOTAL_VRAM_SIZE`, `CHECK_SCREEN_SWITCH_OK`, ...; numbers 0 to 48 in
`minivdd.h`). The VxD services of VDD that a mini-VDD links to, their
order and registers, and VFLATD's services are in
[vdd.md](vdd.md).

## 8. Observed behaviour

Loader log, QEMU with `-vga cirrus`, Windows 98 files from a licensed
copy, kept outside the repository:

- `CIRRUSMM.DRV` (module name DISPLAY; 4 code segments and a data
  segment; flags 8301h) imports from KERNEL ordinals 47, 50, 60, 61, 62,
  88, 115, 127, 170, 174, 175, 176, 177, 186, 187, 189, 217, 220, 224,
  225, 226, 230, and from DIBENG ordinals 1-3, 5, 6, 8, 9, 12-18, 20, 21,
  27-30, 101-106, 400-408. Its LibMain calls `GlobalSmartPageLock` and
  `GetPrivateProfileInt` once and returns 1 under W16HOST.
- `FRAMEBUF.DRV` (the DDK's generic frame buffer driver) imports the
  same DIBENG set and KERNEL 47, 50, 88, 127, 170, 174, 175, 176, 184,
  185, 186, 187, 189, 190, 195, 230. Its LibMain reads five profile
  values, then calls the VDD with EAX = 85h (VDD_GET_DISPLAY_CONFIG),
  EBX = 0Ah (see [vdd.md](vdd.md)).
- `FRAMEBUF.DRV`'s `Enable(EnableDevice)`, after allocating a selector
  (INT 31h 0000h, base and limit 0..1FFFh), issues two software
  interrupts: INT 10h AX=6F00h BX=0 (the Video7 / HP extended BIOS
  installation check in RBIL) and INT 10h AX=1203h BX=5506h (RBIL: ATI
  "get mode table" for mode 3), then returns 0 without calling DIBENG.
  On QEMU's standard VGA BIOS neither answers. What it expects to find
  is to be learnt (**(verify)**: the DDK's notes on the generic frame
  buffer driver).
- On the [86Box 486 PCI control](../testing/s3.md)
  the Windows 98 SE S3 display driver obtained USER.602
  (`SetCheckCursorTimer`) through GetProcAddress after VDD call 82h.
  At the host entry the first word was 55. With the unknown-arity
  stub that word stayed on the stack and the client faulted. Popping
  two bytes allowed EnableDevice and both rectangle operations to
  return. Our entry returns zero and consumes one WORD. No periodic
  cursor check is scheduled yet. W16TEST.DRV checks SP across the call.
- `CIRRUSMM.DRV`'s Enable(EnableDevice) also asks KERNEL for USER and GDI
  (`GetModuleHandle`, then `GetProcAddress`; it goes on when they are
  missing), calls `INT 2Fh` AX=4000h, and hooks the protected mode
  `INT 2Fh` with `INT 21h` AH=35h/25h from its 16-bit code. In protected
  mode those two DOS functions get and set the protected mode vector
  (DPMI specification); a host that passes them to DOS points the real
  mode vector into the driver's segment, and DOS hangs once the program
  that loaded the driver ends.
- On exit from GDI32 the Windows 98 SE S3 driver calls INT 2Fh with
  AX=4027h. Its protected-mode handler ends with a 16-bit IRET. With a
  32-bit frame the high word of EIP became CS=0 and the client faulted
  before VDD function 81h. For a Win16 caller and hook on a 16-bit stack
  we push IP, CS and FLAGS as words. Chaining to the default vector
  consumes the same six bytes. The W16HOST INT 21h thunk still uses
  IRETD. W16TEST.DRV installs a temporary INT 2Fh hook, checks both
  returns and restores the original vector. A Win32 program's own INT 2Fh
  [passes a 16-bit hook by](3dfx.md#3-the-int-2fh-hook).
  The same holds for INT 10h: TGIUL95.DRV hooks it to see mode sets.
  The driver calls it in a DirectDraw mode change too, and there the
  calling process is the game, not the one that enabled the driver. The
  kernel knows Win16 code by the [registration of its address
  space](win16-thunks.md#4-int-21h-from-16-bit-code), which W16HOST makes
  for each process that enters 16-bit code. W16RECT.DRV's ReEnable makes
  the same call, and `HALTEST /T /2` runs it from a second process.
- Colours at 8 bpp go to the driver's `SetPalette(start, count,
  lpColors)` (ordinal 22) when it exports one, four bytes each, red,
  green, blue, 0, as GDI on Windows 98 gives them; only a driver without
  it gets VBE 4F09h or the VGA DAC ports. A driver that programs its DAC
  from these bytes (ATI BASE) reads them red first. A driver that passes
  them to `DIB_SetPaletteExt` and loads the DAC from its colour table
  (CIRRUSMM.DRV) relies on DIBENG turning them round.
- `DIB_SetPalette(Ext)` (ordinals 22, 405) store red, green, blue, flags
  in the DIB's colour table as blue, green, red, then a flag byte:
  NONSTATIC (80h) always, plus MAPTOWHITE (01h) when R + 2G + B >= 508.
  The caller's flag byte is ignored. `DIB_GetPalette(Ext)` (ordinals 23,
  406) give red, green, blue, 0 back. Measured on Windows 98 SE with
  DIBPROBE (`tools/dibprobe`, `C:\DIBPROBE.LOG`): grey 127 and green
  254 get MAPTOWHITE, grey 126, green 253 and (255, 126, 0) do not.
  W16TEST check 117. A Mach64 (Rage Pro, ATI BASE in 86Box) does not show colours
  written to the VGA ports in its own modes. W16RECT.DRV counts the
  calls (escape 7018h, HALTEST /T).
- GDI32 with the installed driver or `W98RW_DISPLAY=CIRRUSMM.DRV`
  (`w32/gdi32/drv.c`, [which driver](vdd.md#loading-the-installed-driver)): the
  driver sets the mode, GDI32 hands it [fills](#fills-through-the-driver)
  and screen to screen copies, and draws the rest into the
  frame buffer after the driver's `deBeginAccess`. The desktop, the
  shell and every benchmark program run so at 8 bpp.
- At 16 bpp GDI32 uses the DIBENGINE screen's deDelta or width in
  bytes for pitch. Bit 0040h in deFlags selects RGB565 (S3MM.DRV).
  With it clear the format is RGB555 (CIRRUSMM.DRV on the GD5429).
  GDI32 passes screen copies, [fills](#fills-through-the-driver) and
  [lines](#lines-through-the-driver) to the driver. W98RW_DispInfo reports W98RW_DISP_DRIVER
  only while the Win16 driver supplies the active frame buffer.
- Text stays in GDI32 at all depths. Until H08d plain strings in `.FON` fonts went to the
  driver's `ExtTextOut` at 8 bpp. On the 486 with the GD5429 and the S3 that took 1.9 to 3.5 times as long as
  GDI32's own loop, which only stores and never reads video memory, and on the S3
  the result was not always the same. `CIRRUSMM.DRV` calls
  `DIB_ExtTextOutExt`, and its bitmap callback copies the bitmap into
  video memory after the screen (at the address `VDD_DRIVER_REGISTER`
  answered, plus D00h) and colour-expands it from there with the blitter.
  It never sets the blitter's source pitch for that; real chips ignore it
  in colour expansion, but QEMU's Cirrus refuses any blit from video
  memory whose source pitch is 0. GDI32 still makes one screen to
  screen copy at start, which leaves the pitch set.
- W16HOST keeps the bases of the selectors it makes, so a 16:16 pointer
  becomes flat without an INT 31h call; asking the DPMI host for every
  pointer made a text call cost more than drawing the string itself.

86Box (`mach64_ragepro`, AGP, 8 MB; Windows 98 `ATIR3.DRV` with
`ATIR3.VXD`, installed with `DRVINST DXATI.INF PCI\VEN_1002&DEV_4742`):

- `ATIR3.DRV` has 32 segments, 17 of them 32-bit code; it imports
  KERNEL 15, 17-19, 114, 127, 128, 170, 174-178, 183, 186, 187, 189,
  191, 192, 195, 216-220, 223-226, 230 and DIBENG 1-3, 5, 8, 9, 12, 14,
  15, 17, 20, 21, 27, 28, 30, 101-106, 300, 400-404, 407, 408. One
  relocation has source type 9 (DIBENG.8 in a 32-bit segment), unknown
  to the format descriptions we have; it is logged and skipped.
- LibMain and Enable read about 70 tuning values: first
  `GetPrivateProfileInt([display] name, 99, system.ini)`, then the same
  name with RegQueryValueEx; 99 / "not found" means "default". It finds
  its devnode through VDD API 85h and the registry ([configmg.md](configmg.md)),
  gets KERNEL's GetSelectorBase by `GetProcAddress(GetModuleHandle(...), 186)`
  (the name pointer it passes lies past its code segment's end, so the
  lookup fails and it carries on), calls INT 10h AX=A006h and A012h (ATI
  BIOS: aperture 8 MB at E2000000h, block I/O at D800h), tests the
  chip's two scratch registers through block I/O, and writes its
  findings under the software key's `INFO` with CONFIGMG's protected
  mode API.
- `Enable(InquireInfo)` returns 6Eh with a GDIINFO for 640x480x8
  (version 400h, PDEVICE 458h bytes). It looks for `ATIR3HAL.DLL` (its
  16-bit DirectDraw HAL) and goes on without it.
- Errors are reported through the registry: under
  `Class\Display\0000\DEFAULT`, `ErrorCode` (dword) and `ErrorMessage`
  (text built with USER's LoadString from the driver's resources plus
  the selected mode). InquireInfo leaves ErrorCode FFh.
- `Enable(EnableDevice)` sets VGA mode 12h through INT 10h, page-locks
  its data, then writes ErrorCode 1Eh and returns 0 without touching
  the chip's registers or calling anything else. During InquireInfo it
  wrote `INFO\Linear` = 0 although the BIOS reports the aperture.
  The successful Windows 98 SE PCI control below also wrote zero.
  This value alone cannot diagnose the EnableDevice failure.

ATI's own Windows 9x Mach64 driver (`ATI2DRAE.DRV` with `ATI2VXAE.VXD`
and `ATI2I9AE.DLL`, from ATI's package for Rage Pro, LT Pro, XL and Rage
Mobility), on 86Box's Rage Pro:

- An unprovided import points to 0:0, so calling it faults with a
  general protection error at the call. `ATI2DRAE.DRV` calls KERNEL 149
  (GetVersionEx) at the start of `Enable`; with it provided the driver
  goes on.
- `Enable(InquireInfo)` reads its devnode and keys as `ATIR3.DRV` does,
  about 70 tuning values, writes `ErrorMessage`, calls DIB_Enable, makes
  a selector of its own (AllocSelector, PrestoChangoSelector,
  SetSelectorBase/Limit) and then calls VDD API 83h several times with
  ECX = 475C0000h + n (n = 0 to 3) and EDX = devnode, then with ECX = 15h.
  For these the mini-VDD reports the frame buffer (ESI = E2000000h, EDI =
  800000h), allocates two flat LDT selectors (data, then code, base 0,
  4 GB) and returns them in ECX and EDX, and re-bases the driver's data
  selector onto its own memory with `_SetDescriptor` (see
  [vxd-services.md](vxd-services.md) section 13).
- It then loads `ATI2I9AE.DLL` (an NE DLL, module name `ATI2I9AB`; KERNEL
  imports only), whose startup calls LocalInit, LockSegment, GetVersion,
  DOS3Call AH=30h and GetDOSEnvironment. The driver gets
  `IDC_EnableCRTController` from it by name. The DLL reads the video BIOS
  through selectors at C0000h and B0000h, reads the chip's
  CONFIG_CHIP_ID, MEM_CNTL, CONFIG_STAT0 and CONFIG_CNTL registers
  through block I/O, looks for per-device keys
  `Display\Settings\<device id with \ as _>` (and `..._0001`) under
  HKEY_CURRENT_USER and HKEY_CURRENT_CONFIG and its own options under
  `HKLM\Software\ATI Technologies\Driver\0000\Dal`, then the driver
  used to free the DLL and return zero from Enable. With the
  [primary screen arguments](#primary-display-enable-arguments)
  seen on Windows 98 SE the PCI driver continues initialization.

NeoMagic's Windows 98 driver (`NMGC5.DRV`, mini-VDD `NMGC5VDD.VXD`): the
driver imports only KERNEL and DIBENG entry points we provide and its
LibMain succeeds. Without the chip (QEMU) the mini-VDD fails its
Sys_Dynamic_Device_Init after mapping A0000h and calling INT 10h
AX=4F14h (a NeoMagic VBE OEM function; QEMU's BIOS answers 100h), and
`Enable(InquireInfo)` fails.

### Rage Pro in 86Box build 11669

The [AGP and PCI probes](../testing/rage-pro.md)
used two clean installations of each package, one per bus. These
later results differ from the earlier tests above. The values
below are observations from the VDD and Win16 calls and the
processor's fault report. The fault addresses are specific to
these runs.

- On AGP (1002:4742) both mini-VDDs found 8 MiB at E2000000h.
  On PCI (1002:4750) they found 4 MiB at E0000000h.
  The Windows 98 SE driver wrote the corresponding VideoMemory,
  MMIO = 1 and Linear = 0 under INFO on both buses.
- With the whole Windows 98 SE package the driver loaded ATIR3HAL.DLL,
  which returned 1 from LibMain. InquireInfo succeeded. EnableDevice
  faulted at DF:06AAh with error 0 on both buses. On PCI the last
  observed KERNEL calls were GlobalSmartPageLock, GlobalAlloc and
  GlobalLock. With ATIR3HAL.DLL temporarily renamed on a separate
  PCI disk, InquireInfo still succeeded and EnableDevice returned
  zero with an empty PDEVICE. Omitting the HAL isolates the fault
  but does not make the driver usable.
- With BASE, ATI2DRAE.DRV faulted during InquireInfo at 23F:9AA9h
  with error 14h on both buses. On PCI the ATI2I9AE.DLL module
  returned 1 from LibMain. GetProcAddress found IDC_EnableCRTController.
  The last calls were AllocSelector, PrestoChangoSelector,
  SetSelectorBase with C0000h and SetSelectorLimit.

On the PCI control both the driver and ATI2I9AE.DLL allocated
selectors covering C0000h through CFFFFh. DPMI and the host agreed
on the base. The limit was FFFFh and the access byte FAh on that
build. Returning the selector from KERNEL.189 satisfied the original
W16TEST check 69, but a [Windows 98 SE probe](#win16-selectors-on-windows-98-se)
later disproved that expectation. Neither that change nor reading
the base through DPMI on each access fixed the BASE fault.

The same BASE package on Rage XL PCI and Rage LT Pro AGP faulted
at 23F:9AA9h with error 14h. On a separate Am486DX4/75 control
with Rage Pro PCI the selector was 207h. The offset and error were
the same with and without dynamic recompilation. The earlier
W16HOST from 9d2703c with the current kernel reproduced both faults
on Rage Pro PCI.

On the same four BASE installations, [offering the PCI node](vdd.md#display-devnode-notification)
to ATI2VXAE.VXD changed the VDD 83h replies to allocated selectors.
The 9AA9h fault disappeared. At 640×480×16 InquireInfo and EnableDevice
both returned zero and W16TEST exited normally. On Rage Pro PCI with
notification disabled the same kernel reproduced the fault. The driver
still has no working PDEVICE.

On the [Windows 98 SE control](../testing/rage-pro.md#windows-98-se-control-on-rage-pro-pci)
both packages passed a 16-bit GDI readback. SHA-256 matched across
systems for ATIR3.DRV, ATIR3.VXD and ATIR3HAL.DLL and for ATI2DRAE.DRV,
ATI2VXAE.VXD and ATI2I9AE.DLL. Both active display keys recorded
ErrorCode 0. ATIR3 reported MMIO 1, Linear 0 and BASE reported MMIO 1,
Linear 1 on the same PCI function.

On win98rw, importing the reference display settings, PCI instance,
display class and ATI driver keys into separate test copies did not
change either failure. BASE read the imported class key. In two
diagnostic boots, giving DISPLAYINFO a monitor node let ATI2I9AE.DLL
open its Enum key and query Driver for both the default monitor and
the 86Box monitor with EDID. Neither changed the zero Enable results.
Changing PCI versus disk enumeration order also made no difference.

On the stock ATIR3.DRV the NE loader logged a non-additive type 11
import of KERNEL.15 at segment 3 offset 06ACh. The segment has USE32
set. At the protection fault at DF:06AAh the stack began with two words
06B2h and DFh, followed by the GlobalAlloc arguments. With a 16:16
address in that import slot the Win16 dispatcher saw GlobalAlloc
returning to DF:06B2h, then GlobalLock. No code bytes were interpreted.

With the import slot written as a 16:16 pointer (then the opt-in
`W98RW_W16PTR=16`) and `W98RW_DDRAW_WC=0`, both the PCI and AGP
installations returned AX = 1 from EnableDevice, PDEVICE type 5250h,
640×480×16, pitch 1280. The first pixels of the two BitBlt rectangles
were zero. The loader now does this for every module, as Windows 98 SE
does; see the next section.

### NE fixups of types 11 and 13

The NE format names relocation source type 11 a 16:32 pointer and
type 13 a 32-bit offset. We measured how Windows 98 SE applies them
with our own probe DLL (NEFIX.DLL, built with NASM) and a Win32 caller
that loads it through LoadLibrary16, reads each slot through MapSL and
writes the bytes to the debug port. Each slot was filled with FFh
followed by the marker 5Ah A5h before loading. The DLL had a USE32
segment and a 16-bit segment, each with slots for:

* type 11, import by ordinal (KERNEL.3), by name and of a
  GlobalAlloc-style entry (KERNEL.15),
* type 11 to an internal entry point, and additive (initial offset 4),
* type 13, import and internal,
* type 3 as a control.

Results on Windows 98 SE, the same in both segment kinds:

* Type 11 writes 4 bytes exactly as type 3: offset, then selector.
  The next word keeps its FFFFh and the marker is untouched.
* Additive type 11 adds the target offset to the initial word and
  writes the selector.
* Type 13 writes only the low 16-bit offset. The high word stays FFFFh.

The loader (`w16/ne.c`) applies type 11 as type 3 and type 13 as
type 5. It previously wrote a 32-bit offset and the selector, so a
16:16 far call through the slot loaded selector 0. ATIR3.DRV makes
such a call to GlobalAlloc from its USE32 segment. W16TEST check 72
checks a USE32 segment with a Win16 GetVersion import through a far
call, an internal pointer, an additive 32-bit offset and a selector,
including the words after each slot. It requires no ATI files.

Source type 9 has no defined layout. ATIR3.DRV has one such fixup,
an import of DIBENG.8 by ordinal in segment 13. A second probe DLL
with type 9 slots (import by ordinal and by name, internal, additive,
in a USE32 and a 16-bit segment) loaded on Windows 98 SE, and every
type 9 slot kept its initial bytes while the type 3 and type 5
controls in the same table were applied. The loader skips type 9 the
same way. Check 72 includes a type 9 slot that must stay unchanged.

In a separate [GDI test](../testing/rage-pro.md) on both
buses, DISPCHK observed W98RW_DISP_DRIVER before, during and after a
same-depth request. The primary stayed at F0000000h, pitch 1280, red
mask 7C00h. FillRect followed by GetPixel returned both exact colours.
An invalid driver name in a QEMU control cleared the flag and failed
the test. These checks distinguish screen ownership from the success
of any particular rendering entry point.

On PCI, the physical brush returned by DIB_RealizeObjectExt had
flags 03h, depth 16 and foreground 7C00h. Both first pixels remained
zero after a further 90 ms. With the source filled red by the CPU,
the driver again returned AX = 1 from SRCCOPY. After another 90 ms
the source had all 24,000 pixels red and the destination had none.
This isolates the copy from the initial PATCOPY. At the time FillRect
at 16 bpp went through GDI32's CPU fill on a Win16 driver screen; it
goes through the driver [now](#fills-through-the-driver).

The VMM trace revealed two rejected [physical page commits](vxd-services.md#remapping-individual-pages-of-an-allocation)
inside a PG_VM allocation. After both mappings succeeded, W16TEST
read 7C00h throughout the two 200×120 rectangles on PCI and AGP.
All four one-pixel borders around each rectangle were clear of red.
The CPU-fill retry was unnecessary. This test used the same driver
files and the same two opt-in settings as before.

### Fills through the driver

GDI32 calls the driver's `BitBlt` without a source for solid brushes and
for brushes that repeat after 8 pixels both ways (dithered colours,
hatches, 8×8 patterns), with all 16 raster operations of a brush and the
destination, at 8, 16 and 24 bpp. At 32 bpp it passes PATCOPY only: other
operations would set the byte that GDI32 keeps 0. The rules:

- **The raster operation** is the whole dword of the documented table
  (`DSTINVERT` is 00550009h). Drivers may compare all of it.
- **A solid brush** above 8 bpp comes from `RealizeObject` with a black
  LOGBRUSH. GDI32 then writes the pixel value into its foreground
  (offset 4) and its 64 pixels (offset 78, the screen's depth), so no colour
  is converted twice.
- **A driver's own brush.** MGAPDX64.DRV returns 8001h instead of the size of the DIB
  engine's brush, and ATI2DRAA.DRV keeps the chip's settings behind it. GDI32 finds out
  once per depth with a black and a white brush: they may differ in the foreground and the
  pixels only. Otherwise the brush comes from a LOGBRUSH of the colour itself (FFh in the high
  byte: a palette index) and, when the pixel value in it is not the wanted one,
  from a pattern of that value.
- **A pattern** is a BS_PATTERN LOGBRUSH whose BITMAP has 8×8 pixels of the
  screen's depth, already turned to the place on the screen that they
  cover. The brush origin given to the driver is 0, 0. Once in a mode GDI32 compares what the driver makes of three patterns, with
  64, two and one pixel values. Where the brushes differ in the 64 pixels at offset 78 alone, as with CIRRUSMM.DRV,
  it writes the pixels of all others there itself; otherwise the driver makes each one, and the log says `the display driver makes each pattern itself`.
  The brushes of the last eight patterns are kept until the mode or the palette changes.
- **One-bit patterns** ([#894](https://github.com/Ultrarr/win98rw/pull/894)). For a BITMAP of one bit a pixel the DIB engine's brush has flag 4 in its first byte, the
  8 rows at offset 14 (the first byte of each 4) and pixels at 78. CIRRUSMM.DRV then lets the chip expand the bits, with the text colour of the DRAWMODE (offset 8) for
  a 0 and its background colour (offset 4) for a 1. The colours in the brush do not matter. GDI32 has the driver make two such brushes once in a mode. If they have the flag and
  differ in rows and pixels alone, it writes the rows of every pattern of two pixel values at 8 and 16 bpp itself, puts the two values into the DRAWMODE and
  the pixels at 78, for the engine. The first one that is drawn with PATCOPY or PATINVERT is read back (up to 8×8 pixels). If it is wrong, GDI32 goes on with pixels
  and the log says `one-bit patterns at 16 bpp: wrong by the chip`. W16HOST's own DIB engine makes such brushes too.
- **The last fill again** needs no new look at the brush: `drv_again` repeats the call with another rectangle, as long as no brush was made and no mode set since.
- **A new pattern at the old address.** V2000.DRV takes a pattern brush at the address of the last one
  for the same brush, whatever its pixels are now. So GDI32 never writes a new pattern where the last one was: it changes to a spare brush.
- **Greys and colours at 24 bpp.** A chip that fills bytes (GD5429) can fill a pixel of three equal bytes only,
  and its driver gives the DIB engine the others. GDI32 counts the engine's draws for the two kinds separately.
- **What the chip does** is not in the GDIINFO. A driver passes the rest to
  the DIB engine, which is slower than GDI32's own loops. W16HOST counts
  the engine's `DIB_BitBlt` calls on the driver's screen (`W16_EngineDraws`),
  and GDI32 compares the count around each call. After four calls in a row
  by the engine, GDI32 draws that kind of brush and operation itself until
  the mode changes. The log says `not by the chip` for PATCOPY and DSTINVERT.
- **Copies within the screen** go to the driver's `BitBlt` with the screen as source and destination, `SRCCOPY` always, the other 15
  operations of source and destination since [#693](https://github.com/Ultrarr/win98rw/pull/693). Each operation has its own count of engine calls. GDI32 first clips to where the
  source exists. At 32 bpp operations that turn 0 and 0 into 1 are not given, as they would set the fourth byte. CIRRUSMM.DRV on the GD5429 and S3MM.DRV have
  the chip do all of them ([times](../testing/gd5429.md#the-screen-onto-itself)).
- **Narrow rectangles.** CIRRUSMM.DRV on the GD5429 gives rectangles of up to 8 pixels
  to the engine and wider ones to the chip. GDI32 remembers the widest one of up
  to 32 pixels that came back and does not ask for that width again. While the
  chip may still work on an earlier call GDI32 asks for any other width, since drawing
  itself means waiting for the chip: with `ScrollDC` on the S3 that is a wait of some 6 ms per strip of
  4 pixels. With an idle chip it does not ask for less than 8 pixels. Patterns
  go to the driver from 256 pixels and 8 rows.
- **Stretches.** CIRRUSMM.DRV has RC_STRETCHBLT in its raster caps (EF99h), but the engine
  did all three trial `StretchBlt` calls. GDI32 does not ask.

### Lines through the driver

A solid line one pixel wide goes to the driver's `Output` (ordinal 8) at 8, 16 and 24 bpp,
in all 16 raster operations of a pen:

- The call is `OS_POLYLINE` (18) with up to 64 points in the program's order, once for each
  visible rectangle, which is the clip rectangle. Longer polylines go in several calls, a polygon's
  outline ends at its first point. The last point is left out, as in GDI.
- The pens come from `RealizeObject` with a black and a white PS_SOLID LOGPEN, once per depth. GDI32 writes the pixel
  value into the colour (offset 8 of the DIB engine's 12 bytes) of the white one, or takes the black one for the value 0: the
  dword before the colour is 0 for black and 1 for others. A driver with a pen of another size gets no lines.
- **A driver's own pen.** MGA.DRV (Matrox Impression) also returns 12, but writes 16 bytes: the last four are the pixel value repeated
  (F9F9F9F9h, 7C007C00h), and its chip draws with those. GDI32 clears 44 bytes before the call. Where the black and the white pen differ
  behind the 12 bytes, a dword with white's value repeated gets the new value repeated. A blue pen made by the driver must
  come out the same, or the driver gets no lines and outlines (`own pen format, unknown` in the log).
- **A level or upright line that is not all visible** goes to the driver as the pixels that show, from the left or the top on, if there is one
  visible rectangle and the call has two points. SE does so: with the rectangle (50,50)-(150,120), 100,70 to 20,70 arrives as 50,70 to 101,70 and
  150,70 to 60,70 as 61,70 to 150,70, but 100,70 to 50,70 as it is. Slanted lines, polylines and lines through several rectangles arrive
  uncut on SE. The drivers cut those themselves, and MGA.DRV and S3MM.DRV get an end pixel of such a line wrong.
- W16HOST's `DIB_Output` refuses (-1) what a driver passes on for its own screen, and
  counts it like the fills. After four in a row GDI32 draws lines itself until the mode
  changes, and the log says `lines at 8 bpp: not by the chip`.
- S3MM.DRV draws every line with the chip. Where a line runs between two pixels
  the chip decides some ties differently from [GDI's rule](pens.md#lines-one-pixel-wide), and a level
  line to the left also gets its end point. SE's pictures have these pixels, and so do ours. CIRRUSMM.DRV
  gives all lines but upright ones to the engine: the GD5429 has no line engine. The
  [3dfx chips](3dfx.md#6-lines) decide a tie towards the line's start.
- Where the driver does not draw lines, level and upright ones are fills. CIRRUSMM.DRV refuses fills up to
  8 pixels wide, but has the chip draw an upright line in `OS_POLYLINE`, so on a banked card
  a fill one pixel wide and at least 80 rows high goes there (`drv_upright`). Shorter ones are quicker by the CPU.
  Other solid lines, in raster operations too, go [through windows that GDI32 moves](vdd.md#windows-that-gdi32-moves) there. Dashed and wide pens and arcs stay in GDI32.

### Rectangles and ellipses through the driver

`Rectangle` and `Ellipse` (and `RoundRect` whose corners make it one) go to `Output` whole, with a solid pen one
pixel wide or none and a solid or 8×8 brush or none, in all 16 raster operations:

- The call is `OS_RECTANGLE` (6) or `OS_ELLIPSE` (7) with two points, once for each visible rectangle. A
  rectangle ends before its second point, an ellipse on it, so GDI32 gives the ellipse right − 1, bottom − 1.
- A missing pen or brush may be a null pointer by the DDK, but with a GD5429 CIRRUSMM.DRV faults on the pen, and it fills
  a rectangle without a brush with the last pattern. So GDI32 gives a realized pen (PS_NULL) and hollow brush (BS_HOLLOW).
  Other pens and brushes are those of the lines and fills.
- At 16 bpp the same driver draws the outline of a rectangle in the low byte of the pen's colour alone
  (2121h for 0421h). GDI32 reads the first outline of a mode back whose colour shows that, and draws all outlines
  itself if it is wrong. The S3's are right.
- A driver that leaves them to the engine is not asked any more after four in a row, as for lines. A `Rectangle` in R2_COPYPEN with a pen of
  one pixel is then [fills](#fills-through-the-driver): the inside and four sides or, up to 4,096 bytes, the whole in the pen's colour and the inside on it.
- On the S3 the pictures are SE's, also the corners of a rectangle in XOR and NOT, which the CPU's
  loop drew once and the chip draws twice. Other round rectangles stay in GDI32.
- Those are cut into rectangles there: rows with the same columns are one, so the middle of a `RoundRect` is one fill of
  the chip and each upright side one column. In R2_COPYPEN the outline is drawn first and the brush leaves its pixels
  out, so that nobody waits for the chip. In other operations the brush goes first, under the outline too, as on SE.

### Bitmaps in video memory

A driver with RC_DEVBITS (8000h) in its raster caps keeps device bitmaps in the video memory behind the screen. The
chip copies from them, with any raster operation, in the time of one call. The DDK's `RealizeObject` makes them:

- Style 5 (`OBJ_PBITMAP`) with a type 0 BITMAP without bits as the input. Without an output it returns the
  size, 0 or 80000000h if it does not want such a bitmap. S3MM.DRV refuses 8×8 and returns the room for the pixels
  too, in case they do not get into video memory. Those pages are never touched.
- The driver fills in a DIBENGINE (type 5250h). S3MM.DRV gives it the screen's selector and pitch. ATI2DRAA.DRV gives it a
  selector of its own, the VRAM flag (8000h) and a pitch only as long as the chip needs. GDI32 uses either, if the bitmap lies within
  the selector's limit, and writes the pixels at its bits offset itself. Style −5 deletes it.
- Before the CPU touches pixels, `BeginAccess` gets the object that the chip last drew on. ATI2DRAA.DRV does not wait for work on
  a bitmap when it gets the screen.
- `BitBlt` takes it as the source like a bitmap in memory. From one in memory S3MM.DRV leaves every `BitBlt` to the
  engine, so GDI32 does not hand it those.

Other drivers have RC_DEVBITS, but their bitmaps are no use to GDI32: GX95.DRV and V2000.DRV refuse them all, and MGAPDX64.DRV
leaves them in system memory (its own 16-bit block, DIBENGINE without VRAM). After 8 failures in a row without a single good bitmap GDI32 stops asking until the depth or the pitch changes.

On SE all bitmaps like the screen are there at 8 bits a pixel, as long as there is room. A bitmap of GDI32 starts in system memory and
moves to video memory when that pays (`drv_weigh` in `drvbmp.c`). Its surface then is the driver's object: the driver gets that as the
destination of `BitBlt` and `Output`, the CPU draws after `BeginAccess`. Its system memory is kept.

- What decides is counted in bytes written over the bus. Reading one costs 13 of them, so a bitmap that takes a large part of the screen moves
  at once. An operation with the pixels below (SRCAND) counts 5 a byte, showing the changed bitmap a half. Against it count text (3 for each
  pixel of its box), `GetDIBits` and copies to DIBs (13), `SetDIBits` (4) and copies inside memory (a half).
- At 8 times the bitmap's size and 16 KiB more it moves, at as much on the other side it comes back.
- It also comes back when another bitmap needs the room and it has not been used for 256 uses, before a mode change, a full-screen DOS program and
  DirectDraw, and for `GetBitmapBits`, flood fills and icons. Nothing is lost then, since the card still has our mode.
- In its own bitmaps S3MM.DRV has patterns start at the screen's (0,0) and leaves ellipses to the engine. GDI32 draws both itself there, and at 16
  bits a pixel lines too: the chip's take other pixels in places, and SE has 16-bit bitmaps in memory.

A bitmap in system memory gets a copy in video memory when it has been drawn from for as many pixels as it has, more than once, without
a change in between; `begin` and the calls that set bits count the changes. Up to 32 copies of up to 1024×1024 pixels
are kept, DIB sections never get one. What an operation other than SRCCOPY draws just once, or in another format, goes
through a bitmap of 256×64 pixels kept for that, since reading the screen over the bus is what
takes the time. Under 64 bytes the CPU draws. Monochrome sources too, and all of it if the engine
did four of an operation in a row, at 24 and 32 bpp, and with a banked frame buffer (the GD5429).

DirectDraw uses the same video memory. From the first DirectDraw call of a program until that program ends there are no
bitmaps there, nor over a mode change or while a DOS program has the screen. S3MM.DRV itself stops making them at
`DDCREATEDRIVEROBJECT` and starts again when it hears `DestroyDriver` ([ddhal.md](ddhal.md)).

HALTEST compares 240 fills on W16DISP.DRV's screen, which leaves them all to
the engine, 40 pictures of lines and 48 from bitmaps, also in the video memory that W16DISP.DRV gives, with the same in a memory bitmap, at 8 and 16 bpp.
On W16RECT.DRV it moves bitmaps to video memory (`t_moved_bitmaps`): 42 scenes drawn there, half of them after the screen was given away, and 24
bitmaps through a shortage, a change of the depth and DirectDraw's start. The chips are
checked with [SCRPAINT](../testing/gd5429.md#fills-inversions-patterns-and-stretches).

### Changing the desktop depth

On Rage Pro PCI and AGP, ATIR3 queried VDD_GET_DISPLAY_CONFIG twice
during ReEnable. With the [depth requested by GDI32](vdd.md#7-our-choices-for-the-first-version)
available to VDD, a desktop initially at 640×480×8 switched to 16 bpp
and back. Starting at 16 bpp and requesting 8 instead caused a general
protection fault at D7:10DFh with DI = 58h.

Enable(InquireInfo) reported dpDEVICEsize 58h at 16 bpp and 458h at
8 bpp. The difference fits 256 RGBQUADs. As ReEnable keeps the
original PDEVICE selector, GDI32 reserves that extra space when a
driver with ReEnable starts in high colour. This removed the fault
on both buses. No change to the driver files was needed.

The depth selected by Enable can differ from the VDD boot value.
In QEMU W16HIGH selected 16 bpp even with the VDD default of 8.
On returning from DirectDraw's 8-bit VBE mode, ReEnable read 8 and
GDI rejected the resulting format. A boot explicitly requesting 16
bpp passed. GDI now publishes the saved desktop depth to the VDD
before ReEnable on return from VBE. It still checks the returned
depth, pitch and masks. See the [gamma test](../testing/display.md#desktop-mode-and-readback-on-both-systems).

With the [primary display arguments](#primary-display-enable-arguments)
used by Windows 98 SE, the BASE driver on Rage Pro PCI requested
58h bytes at 16 bpp and 480h at 8 bpp. Starting at 8 bpp, DISPCHK
could switch to 16 bpp and back. From 16 bpp, CDS_TEST succeeded
but the switch to 8 bpp faulted at D7:0C44h with DI = 458h and an
ES limit of 457h.

The extra 428h bytes fit a BITMAPINFOHEADER and 256 RGBQUADs.
This is a size comparison. The driver's private layout is unknown.
Reserving that space instead of just the palette let the same test
go from 16 to 8 bpp and back on PCI and AGP. Both depths passed
colour readback and SRCCOPY. The 8 bpp start still passed on PCI.

GDI32 accepts a new primary only after checking the returned DIBENGINE,
dimensions, depth, pitch and address range. A return from DirectDraw
must also preserve the original pitch and colour layout. In a separate
QEMU control, a modified W16RECT.DRV returned success with a 640-byte
pitch at 640×480×16. ChangeDisplaySettingsA returned DISP_CHANGE_FAILED
and DISPCHK read both fills and the copy on the restored 8-bit driver
primary.

For a fixed resolution the driver can also report a 32 bpp DIBENGINE.
Use XRGB8888 with at least four bytes per pixel per row. On
[Rage Pro PCI and AGP](ati-base.md#the-32-bpp-desktop) a check for a
matching BIOS mode rejected the request before ReEnable. The driver
itself accepted it. On a hosted desktop win98rw checks that ReEnable
exists and the requested depth is supported by GDI32 (8, 16, 24 or 32).
CDS_TEST does not change the VDD setting or probe the driver by
switching modes. A driver can still refuse the actual change. In that
case restore the old depth and call ReEnable again.

### Display modes of the driver

Which modes Windows 98 SE offers with an installed display driver,
and where it takes them from. Observed with [MODEPROBE](../testing/display.md#display-modes-of-the-installed-driver)
on the QuickInstall reference in QEMU `-vga cirrus` (CL-GD5446, 4 MiB),
driver CIRRUSMM.DRV from DXCIRRUS.INF, then on win98rw with the same
files.

The list lives in the driver's software key, as its INF writes it:
`Class\Display\NNNN\MODES\<bpp>\<width>,<height>`. The key's default
value can list refresh rates (`"60,75"`). The values `drv` and `vdd`
name another driver for that one mode. DXCIRRUS gives 4 bpp to
VGA.DRV this way. The INF also writes `DDMODES` keys (low resolutions
at 8 and 16 bpp). None of the probes below reported those sizes, so
the list does not come from there.

The driver exports `ValidateMode` by name, ordinal 700 by convention
(CIRRUSMM and ATIR3 both do; [vmdisp9x](https://github.com/JHRobotics/vmdisp9x/blob/4bf7e8a170efae9dd85d73287cf2b2b75b54265d/ddk/valmode.h)
has the public declaration). It takes a far pointer to four Win16
UINTs: structure size, depth, width, height. It returns 0 for yes,
1 wrong hardware, 2 too little memory, 3 the DAC cannot do the depth,
4 another reason. It needs no PDEVICE.

| Call | Windows 98 SE on CIRRUSMM |
| --- | --- |
| `EnumDisplaySettings` | the registry modes, sorted by depth, then width, then height: 640×480×4; 640×480, 800×600, 1024×768, 1280×1024 at 8 and 16 bpp; 640×480, 800×600, 1024×768 at 24 bpp. Missing: 1600×1200 at 8 and 16 bpp, 1280×1024×24 and every 32 bpp mode, all present in the registry. `dmDisplayFrequency` 0, `dmFields` 001C0020h. `ENUM_CURRENT_SETTINGS` also gives 0 Hz. |
| `ChangeDisplaySettings(CDS_TEST)` | 0 for 320×200, 320×240 and 640×400 at 8 bpp, 640×480×24, 800×600×24 and 1280×1024×16; −2 (BADMODE) for 512×384×8, 1152×864×8, 1600×1200×8 and 2048×1536×32; 1 (RESTART) for 640×480×4. |
| `ChangeDisplaySettings(0)` | every listed mode is set and the screen DC reports it; 640×480×4 returns 1 and changes nothing. |
| `EnumDisplayModes` | 20 modes in the order of the HAL's `DDHALINFO.lpModeInfo` (8 and 16 bpp by size, then 320×200, 320×240, 640×400, then 24 bpp from large to small). The HAL table has 23 entries. The three 32 bpp ones are left out. 16 bpp is 5-6-5 only. 24 bpp masks are FFFFFFFFh, as in the HAL table. No Mode X even with `DDSCL_ALLOWMODEX`. 0 Hz throughout. The same in normal and exclusive mode. |
| `SetDisplayMode` | all 20 modes succeed. The primary's Lock reports the mode's pitch and DDSCAPS 1000C200h (no `DDSCAPS_MODEX`, also at 320×240). |

On win98rw the same files with ValidateMode called directly gave the
same yes and no answers for every size above. So the rules are:

- the GDI list is the registry list, keeping what ValidateMode
  accepts. A mode another driver serves stays listed;
- CDS_TEST is ValidateMode, whether or not the registry lists the
  mode. A mode another driver serves gives DISP_CHANGE_RESTART;
- with a HAL, the DirectDraw list is the HAL's table, keeping what
  ValidateMode accepts. The 32 bpp entries fail ValidateMode here.

Our implementation (GDI32 `disp.c`): GDI32 finds the instance whose
`DEFAULT\drv` is the file of the running driver, reads its `MODES`
and asks ValidateMode. `EnumDisplaySettings` gives that list as above.
To change the resolution, GDI32 tells the VDD the new mode
([vdd.md section 7](vdd.md#7-our-choices-for-the-first-version)) and calls
ReEnable. ReEnable reads it from `VDD_GET_DISPLAY_CONFIG`. GDI32 then
checks the PDEVICE as for a depth change. DirectDraw takes the HAL table
through ValidateMode when the driver has a HAL. Otherwise it takes the
registry list, 320×200×8 and the Mode X sizes the VBE list lacks. It
sets a mode the driver validates through the driver. It uses VBE only
when the driver refuses. Without a `MODES` key for the driver the VBE
list stays in use, as before.

DirectDraw now preserves the HAL's [24 bpp masks](../testing/gd5429.md#24-bpp-mode-masks-a04)
in EnumDisplayModes. The 32 bpp masks remain FF0000h, FF00h, FFh
where the HAL reports FFFFFFFFh. The registry's empty
default value under a mode key, present on Windows 98, is not written
by our DRVINST. Refresh rates are not used. Without a HAL table the
DirectDraw list can contain Mode X sizes. Windows 98 was not observed
in that case.

### GDI gamma ramps

The display driver advertises gamma control through C1_GAMMA_RAMP
in GDIINFO.dpCaps1 and exports DDIGammaRamp at ordinal 32. See the
[Cirrus manual, section 12.2](https://vgamuseum.info/images/doc/cirrus/cl-gd755x_srm.pdf#page=176),
the public [GDI definitions](https://github.com/JHRobotics/vmdisp9x/blob/4bf7e8a170efae9dd85d73287cf2b2b75b54265d/ddk/gdidefs.h#L428-L434)
and the [export](https://github.com/JHRobotics/vmdisp9x/blob/4bf7e8a170efae9dd85d73287cf2b2b75b54265d/makefile#L352)
and [calling convention](https://github.com/JHRobotics/vmdisp9x/blob/4bf7e8a170efae9dd85d73287cf2b2b75b54265d/dibcall.c#L183-L198)
in vmdisp9x.

Pass a far pointer to the current PDEVICE, a Win16 BOOL (zero to
read, one to write) and a far pointer to 1,536 bytes. Red, green
and blue each occupy 256 consecutive WORDs. AX reports success.
Bit 0020h of the WORD at byte 94 of GDIINFO can change on ReEnable.
Check it again before calling. Use a temporary 16:16 mapping and
copy a read back to the caller only on success.

In 86Box 11669 on Rage Pro PCI, both ATIR3.DRV and ATI2DRAE.DRV
exported DDIGammaRamp at both depths. The BASE installation kept
eBMMode 01. A diagnostic GDI32 recorded dpCaps1 after Enable and
read the initial ramp directly from the driver when advertised.

| Desktop | dpCaps1 on both | Initial red entries 0, 1, 128, 255 |
| --- | --- | --- |
| 640×480×8 | 0B90h | No call |
| 640×480×16 | 0BB0h | 0000h, 0100h, 8000h, FF00h |

For each driver run the same GDI program on Windows 98 SE and
win98rw. Test both 8 → 16 → 8 and 16 → 8 → 16 with
ChangeDisplaySettingsA. Use a fresh screen DC and a memory DC
from CreateCompatibleDC at each depth. Keep the DC alive for a
read, write, readback and restore. Try a memory DC write and
check that it leaves the screen ramp unchanged.

* On SE, GetDeviceGammaRamp and SetDeviceGammaRamp returned FALSE
  on the memory DC at both depths and on the 8-bit screen. The
  failed reads left the test buffer filled with A5h.
* On the 16-bit screen save the initial values. For entry i of
  channel c (red 1, green 2, blue 3), write
  257 × (i − floor(i × (255 − i) / (1024 × c))). Reading the ramp
  returned the high byte of each entry with the low byte cleared.
  At index 128 the three results were 7100h, 7900h and 7B00h.
  Restoring the saved values gave an exact match in all 768 entries.
* With GDI32 forwarding the calls, the four paired runs matched SE.
  The test executable and the driver files matched by SHA-256 in
  each pair. The drivers performed the conversion. GDI32 passes
  all 16 bits of each component in both directions.

The [DISPCHK gamma test](../testing/display.md#desktop-mode-and-readback-on-both-systems)
also exercises the driver after CDS_TEST. These results concern
the screen DC. [DirectDraw](../directx/ddraw.md#gamma-control) keeps
the application's exact values on the primary and forwards exclusive
changes through the same driver entry.

### Rage Pro DirectDraw object creation

On PCI the Win16 loader assigned selector 039Fh to segment 1 of
ATIR3D16.DLL. ThunkConnect16 ran and DllEntryPoint returned 1.
The last Win16 API call in the trace was GetProcAddress for
ModifyDDHALInfo, returning 039F:00C0h. W16TEST logged a pending
DDCREATEDRIVEROBJECT when the client faulted at 039F:0133h.
The same stage and address failed on AGP.

On a separate PCI test copy with ATIR3D16.DLL renamed, DriverInit
was unavailable. W16TEST continued probing and reached DDHAL_SetInfo
with 42 modes, one heap and zero surface callback flags. This does
not establish a working HAL. DDRAW.DLL requires the advertised DLL
entry to exist.

In a paired test on 86Box build 11669 with ATIR3 at 640×480×16,
the same W16TEST executable issued the DirectDraw commands either
through the active GDI32 screen or by loading the driver itself.
The former uses W98RW_GdiEscape16 with the original Win16 pointers.
The driver can issue further GDI escapes against the same PDEVICE.
On PCI the direct probe still faulted at 039F:0133h after DriverInit
returned 1. The active screen trace contained six GDI.38 calls.
DriverInit returned zero and DDCREATEDRIVEROBJECT succeeded with
a fresh SetInfo. These tests do not isolate a single missing call
in the direct probe.

After the [type 11 fix](#ne-fixups-of-types-11-and-13) (86Box build
11669, PCI, 16.12) the direct probe `W16TEST /L ATIR3.DRV /E /D` was
traced again with W98RW_W16TRACE=1. With the VBE desktop at 8 bpp,
ATIR3D16.DLL loaded (segment 1 at 0397h, data at 03AFh), its LibMain
called LockSegment, GetVersion, INT 21h AX=305Fh, GetDOSEnvironment,
GlobalAlloc, GlobalLock and GlobalSize and returned 1, ThunkConnect16
ran and DllEntryPoint returned 1. DriverInit returned 1 and the client
faulted at 0397:0133h during DDCREATEDRIVEROBJECT with ES = 0. No
import was missing or unimplemented. With ATIR3 as the desktop at
16 bpp (W98RW_DISPLAY), the same direct probe enables a second copy
of the active driver and hangs after DriverInit returned 0, while the
driver reads the Config Manager enumeration.

The direct probe enables the display driver while another driver owns
the screen, which Windows 98 never does, and it has no Windows 98 SE
counterpart to compare with. DirectDraw through the active screen
(W16TEST /D without /L, HALTEST /V, /T and /M) passes on both buses,
so the direct probe is kept as a diagnostic only. DriverInit returns
zero on the active screen on Windows 98 SE as well; see
[DriverInit on the active screen](#driverinit-on-the-active-screen).

Both PCI and AGP returned primary F0000000h, pitch 1280, DD callback
flags B2h and surface callback flags F3Bh through the active screen.
PCI reported 42 modes and one heap. AGP reported 46 modes and two
heaps. The first heap started at F0098300h on both.

### DriverInit on the active screen

`DIPROBE.EXE` (`tools/diprobe`) repeats the start of the HAL from Win32
on a DISPLAY DC, as DDRAW.DLL does: ExtEscape QUERYESCSUPPORT(DCICOMMAND),
DCICOMMAND DDVERSIONINFO and DDGET32BITDRIVERNAME, LoadLibrary of the
named DLL and a call of its entry with the returned context, twice.
On 86Box build 11669 with stock ATIR3 at 640×480×16 (16.12):

| Result | Windows 98 SE, AGP and PCI | win98rw, AGP and PCI |
|---|---|---|
| QUERYESCSUPPORT(DCICOMMAND) | 255 | 255 |
| DDVERSIONINFO | −1, HAL version 0 | 0, HAL version 0 |
| DDGET32BITDRIVERNAME | 1, ATIR3D32.DLL, DriverInit | the same |
| DriverInit | 0 | 0 |

Both passes gave the same results. So ATIR3's DriverInit returns zero
on Windows 98 SE too, and DirectDraw continues with DDNEWCALLBACKFNS
and DDCREATEDRIVEROBJECT. During DriverInit on win98rw, ATIR3D16.DLL
loads, connects its thunk, creates a DC and makes six GDI.38 Escape
calls; no import is missing. The DDVERSIONINFO result differs: −1 on
SE and 0 on win98rw, with no output on either. DDRAW.DLL does not use
this result, so the difference is recorded but not changed.

### Win16 Escape during DriverInit

The 86Box PCI HALTEST control uses GDI32 and DDRAW.DLL throughout.
Its sequence differs from calling the entries directly in W16TEST.
With GDI32 already using ATIR3.DRV at 16 bpp, DriverInit called back
into Win16 GDI. The first Escape used code 7302h, count zero and
two non-null far pointers. ExtEscape copied no input bytes and
returned no output to the caller. The driver returned zero.

Win16 GDI.38 now hands the two original pointers to the driver's
Control, which takes no count. This also leaves an outer ExtEscape
buffer intact during a nested call. The Win32 path keeps its bounded
copies, with up to 1 KiB more than the count of the input, as far as it can be read: on SE the driver can read on in the
caller's memory. VeriteGL's escape 525Eh gives a count of 4 for a number with the name of a microcode file behind it. The same Win16 request then returned 98h, followed by 73E2h,
735Ah, 7325h, 735Dh and 7312h, all with count zero and nonzero
results. These are observations at the GDI interface. DriverInit
still returned zero. HALTEST could lock the primary at F0000000h,
pitch 1280, but offscreen video surface creation returned 8876017Ch.

The two Win32 ExtEscape calls inside DriverInit both passed four
bytes of input. Requests 7312h and 7302h returned the requested 32
and 152 bytes respectively. The driver asked for DDRAW.DLL's version.
A local build omitting the version resource and one including the
usual DirectX version resource gave the same DriverInit result.

The PCI trace also showed two VirtualAlloc requests with NULL address,
sizes 28h and 138A8h, flags 08003000h and protection 4. The
[Windows 98 SE control](../testing/win32.md#shared-virtualalloc-on-windows-98)
showed that these are shared allocations. KERNEL32 now places them
in the shared arena. On repeat, the driver's VirtualFree calls used
B90F4000h and B90F6000h instead of 00790000h and 007A0000h.
DriverInit still returned zero.

A separate diagnostic run issued DDNEWCALLBACKFNS and
DDCREATEDRIVEROBJECT after that zero result without activating the
driver. Both returned 1. DDHAL_SetInfo supplied a 460-byte DDHALINFO,
42 modes, six FOURCCs and the correct primary and pitch. GetDriverInfo
was present. Both callback tables had zero flags, Blt and CreateSurface
were null and the single linear heap had both endpoints zero. This
was the view through W16HOST's cached selector bases. The same view
was empty at SetInfo entry and after DDCREATEDRIVEROBJECT returned.

### Initial GDIINFO

On Windows 98 SE a Win16 program called DIBENG ordinal 5 with a
GDIINFO buffer, InquireInfo (1), "DISPLAY" and two null pointers.
On 86Box Rage Pro PCI with BASE the desktop was 640×480×8. A second
run on ATIR3 switched to 800×600×16 and verified GetDeviceCaps
before running the same query. Both returned 110 in AX. DX varied.
The following fields were identical with an empty buffer and with
version 400h, 640×480×16 and one plane supplied by the caller.
On ATIR3 even the remaining words prefilled with A5A5h were replaced.

| Word offsets | Result |
|---|---|
| 0–7 | Version 400h, raster display, 208×156 mm, 640×480 pixels, 24 bpp, one plane |
| 8–13 | Brush count −1, 100 pens, no markers or fonts, 20 colours, 48-byte DIBENGINE |
| 14–19 | Curve, line, polygon, text, clipping and raster capabilities 0, 23h, 8, 2004h, 1, EE99h |
| 20–23 | Aspect 36, 36, 51 and style length 102 |
| 24–31 | Low and high metric window extents in tenths and hundredths of a millimetre, viewport 640 by −480 |
| 32–43 | Low English, high English and twips use equal X and Y window extents of 325, 1625 and 2340 respectively. Viewport extents are 254 by −254 for low English, 127 by −127 for both others |
| 44–54 | 96 DPI in both directions, word 46 set to 4, caps word 110h, seven zero words |

This is a starting point for the minidriver. It must still supply the
actual mode. On win98rw the working ATIR3 and BASE both write FFh
before calling DIB_Enable. ATIR3 later calls DIB_Enable again and
clears the error. BASE on PCI gives DIB_Enable an empty GDIINFO and
returns zero from InquireInfo even with the initial fields filled in.

### Rebased display data

On the Rage Pro PCI profile, build 11669, the ATIR3 mini-VDD used
VMM _SetDescriptor to move the driver's data segment to E0000000h.
The segment limit remained FBD3h. In one boot the selector was 1C7h
and the context from DDGET32BITDRIVERNAME was 01C7:F594h.
KERNEL32 MapSL used DPMI function 0006h to get the current base.
W16HOST still returned B8218E10h for GetSelectorBase and read the
old callback tables through that same selector.

Reading the current base in W16HOST gave DD and surface callback
flags B2h and F3Bh, non-null CreateSurface and Blt and one linear
heap from F0098300h through F03FC7FFh inclusive. DriverInit returned
zero in both runs. On a fresh Windows 98 SE test copy a separate
direct call of the advertised entry also returned zero. Subsequent
DirectDrawCreate, two video surfaces, fills and copy readback passed.
This probe does not observe any earlier initialization by the Windows
runtime. See [the activation checks](ddhal.md#2-the-escapes).

Our choice is to cache only fixed W16_MapLS buffer aliases. Setting
or freeing a selector in W16HOST clears its alias. For the driver's
segments, follow the current LDT descriptor. The mini-VDD can share
the new pages with ring 3 in the system arena. The registry service
accepts client buffers below C0000000h. Win16 stages names and
RegSetValueEx input data from those shared pages in client memory.
RegQueryValueEx already uses a client buffer for the reply.

With explicit PnP, BASE also moved its data segment to E0000000h.
With stale addresses RegOpenKey got a disk instance path instead of
the display class key. Using the new base alone gave error 87 opening
Config Manager\Enum. With staging the driver again found the PCI
instance and opened the display DEFAULT key. It still recorded
ErrorCode FFh and 640×480×8, although VDD returned 640×480×16 in
DISPLAYINFO. Both Enable calls returned zero.

On the same profile BASE still wrote the same message with the
[74-byte Windows 98 SE reply](vdd.md#displayinfo-on-windows-98-se).
The first ErrorCode and ErrorMessage writes occur before the first
DIB_Enable call. Even a separate 800×600×16 request produced a
640×480×8 message. The message alone cannot establish which mode
the driver read. The trace reaches ATI2I9AE.DLL and looks up
IDC_EnableCRTController, then writes the error again. InquireInfo
leaves the PDEVICE size at the DIB engine's 30h and returns zero.

On Rage Pro PCI, W16TEST /L /I separates InquireInfo from the forced
EnableDevice call in /L /E. After resolving IDC_EnableCRTController
the driver and helper made twelve GlobalAlloc and twelve GlobalLock
calls. All returned nonzero. The last traced calls were GlobalUnlock,
GlobalFree and FreeLibrary after the DAL option queries. The active
GDI path ended at the same FreeLibrary. VDD 83h with ECX = 18h and
the second error write appeared only with the forced EnableDevice
call. Correcting [global handles](#global-memory-handles-on-windows-98-se)
matched the Windows allocation probes but left InquireInfo at zero.
ATIR3 still passed the active GDI driver object check on PCI and AGP.

### BIOS queries during BASE InquireInfo

On the same PCI profile, a temporary DPMI trace of the isolated
probe saw three INT 10h calls with AX=A006h and two with AX=A012h
before the first VDD 83h. The mini-VDD also issued A006h through
Exec_VxD_Int during registration. After the last 83h query the only
INT 10h calls seen through DPMI set the cursor position.

A separate Win16 program issued these queries on Windows 98 SE
with BASE and under W16RUN on the same emulated board. With BX,
CX and DX zero, A006h returned AX=0042h, BX=0E00h, CX=8703h and
DX=475Ch. Setting CX=80h produced the same reply. Passing the
returned BX, CX and DX to A012h gave AX=BX=0, CX=1 and DX=6800h.
Carry was clear in all three cases on both guests. GetVersion
returned 070A5F03h and DOS3Call with AH=30h returned AX=0A07h on
both. GetWinFlags gave 2C29h on Windows, the value win98rw returns too; it
did not appear in the helper's startup trace. Matching the
segment handle results still left InquireInfo at zero.

### Win16 selectors on Windows 98 SE

On Rage Pro PCI with BASE, the same NE program ran on the Windows
98 SE desktop and under W16RUN. It tried six successive limits
(FFFFh, 1, FFFEh, 10000h, 12345h, FFFFh) on each of five selectors.
KERNEL.189 returned AX=0 and preserved DX=7777h in all 30 cases.
The program checked the result through KERNEL.188, LSL and LAR.

| Allocation | GetSelectorLimit | LSL | LAR access byte |
| --- | --- | --- | --- |
| AllocSelector(0) | 0 | invalid | invalid |
| Empty, then PrestoChangoSelector from DS | requested | requested | FBh |
| Empty, then PrestoChangoSelector from CS | requested | requested | F3h |
| AllocSelector(DS) | requested | requested | F3h |
| AllocSelector(CS) | requested | requested | FBh |

On the two aliases, KERNEL.187 set the base to C0000h and returned
the selector in AX. The 30 rows now agree after normalizing the
selector numbers. Separate probes freed a selector held in ES via
INT 31h AX=0001h and via KERNEL.176. Both cleared ES and both LSL
and LAR failed afterwards. DPMI 0006h still differs after KERNEL.176.
Windows returned base zero with carry clear. Our host releases the
slot immediately and reports carry set. After a direct DPMI free
both reported carry set.

Two more probes read 64 KiB at C0000h and B0000h through the data
and readable code aliases. Both guests reported the requested bases
and a limit of FFFFh. On both types of alias the FNV-1a checksums of
the eight 4 KiB pages at C0000h–C7FFFh matched across guests. The
eight pages at C8000h–CFFFFh and all sixteen at B0000h–BFFFFh
differed. The Windows desktop and the win98rw text screen were
active at different stages of display initialization. Selecting
VBE 101h on win98rw kept the C0000h–CFFFFh checksums unchanged.
With the selector fixes, ATI2DRAE.DRV still returns zero from the
first InquireInfo after the same GlobalUnlock, GlobalFree and
FreeLibrary calls.

Two temporary builds recorded the processor's page accessed bits.
After the driver set up its C0000h selector, mask 0023h marked pages
0, 1 and 5. The helper's last interval up to the return from
InquireInfo gave 0001h. The B0000h window stayed clear in those
intervals. The B8000h page first appeared after return, when the
test printed its result. A second sample before printing was empty.
Control reads of each 64 KiB window gave FFFFh on both alias types.
These are guest-wide observations at the specified linear addresses.

### The BASE controller call

On the same 86Box PCI profile a temporary W16HOST recorded the
call resolved by GetProcAddress for IDC_EnableCRTController.
The caller allocated 24h bytes with flags 2042h. The call consumed
four bytes of arguments, a far pointer to the start of that block.
The first word was 24h. The word at +4 was 6800h, the PCI I/O base.
The pointer at +0Ch used the second [registration selector](vdd.md#remaining-base-registration-queries)
at offset 800h. The dword at +14h matched the display devnode.

The helper allocated EEh bytes with flags 2070h, then ten larger
blocks with the same flags. All succeeded. It unlocked and freed
the EEh allocation after the DAL queries. DX:AX was zero on return.
The checksum of the caller's block stayed unchanged and all ten
larger blocks contained zeros at that point. W16TEST /L /I gave
the same zero result with and without the diagnostic build.

A separate boot sampled the page accessed bits for the six mapped
views of the two MMIO pages at E07FF000h and E0FFF000h. The view
at F0800000h, backed by E0FFF000h, was accessed between the C0000h
and B0000h selector calls and again before the first RegQueryValueEx
returned. None of the six showed a further access up to return
from IDC_EnableCRTController. These samples cannot identify register
offsets within a page or accesses through I/O ports.

### BASE register traffic during InquireInfo

On the Soltek Rage Pro PCI profile we recorded the block I/O and
MMIO transactions at the emulated card in a diagnostic build of
[86Box 11669](https://github.com/86Box/86Box/commit/79b1cbfd718bb085a8b39b1863a716bd2b9a4af5).
Both guests used identical copies of the BASE driver, mini-VDD and
controller DLL. The same Win16 probe read the PCI ports and the six
[register views](vdd.md#registers-behind-the-base-selectors) on both
systems. Its first seven dword reads, starting at port 68E0h, marked
the end of the startup sample.

On win98rw three fresh boots ran the probe alone, after W16TEST
`/L` and after `/L /I`. Each shorter trace was an exact prefix of
the next. The counts below exclude the probe itself.

| Added step | Port reads | Port writes | MMIO reads | MMIO writes |
|---|---:|---:|---:|---:|
| Load ATI2DRAE.DRV | 9 | 0 | 0 | 0 |
| Call Enable(InquireInfo) | 54 | 8 | 9 | 4 |

In two paired runs all 84 transactions matched a single continuous
sequence during Windows 98 SE startup, including widths, addresses
and values. The last two reads returned 5C004750h at E0FFFCE0h
and 10751A77h at E0FFFCB0h. Windows next read 00000015h at
E0FFFCE4h. On win98rw InquireInfo returned zero without that read.
The Windows sample covers the whole boot. It does not identify
which function made the next read. The follow-up below added call
boundaries to the same experiment.

The first win98rw run found no IDCMonitorInfo value. Supplying
four zero bytes as REG_BINARY in the display class's
`INFO\INFO\DAL` key let the driver copy it to the ATI software key.
The helper's query then succeeded. The register sequence and the
zero result stayed the same.

### Primary display Enable arguments

On Rage Pro PCI with BASE, a second diagnostic build of 86Box
numbered the raw register operations and recorded the boundaries
of Win16 calls with the 18-byte Enable signature. We compared the
style, the three trailing pointer arguments and the result in AX.
The two outer calls on Windows 98 SE looked like this.

| Call | Style | lpDeviceType | lpOutputFile | lpData | AX |
|---|---:|---|---|---|---:|
| InquireInfo | 1 | NULL | NULL | NULL | 006Eh |
| EnableDevice | 0 | NULL | NULL | NULL | 0001h |

The first call began just after the nine port reads also seen when
loading the module alone. It enclosed the earlier 75 transactions,
the next dword read at E0FFFCE4h and further initialization. The
shorter nested style 1 call returned 6Eh without a register access.
The outer call returned 6Eh before the style 0 call began.

On win98rw the former caller supplied a pointer to `"DISPLAY"` for
lpDeviceType. An isolated W16TEST build still mapped that string
but passed zero instead. This kept selector allocation unchanged.
The first InquireInfo now reached the E0FFFCE4h read and returned
6Eh. The driver reported 640×480×8 and requested 480h bytes for the
PDEVICE. EnableDevice returned 1. GDI32 and the direct driver test
now omit the string mapping and pass three null far pointers.

At 16 bpp the [direct test](../testing/rage-pro.md#ati-base-primary-display)
on the regular emulator got PDEVICE size 58h, type 5250h and pitch
1280. PATCOPY and SRCCOPY passed the pixel checks. The direct path
and an active GDI screen exercise different callbacks in DriverInit.

With ATI2DRAE.DRV as W98RW_DISPLAY, GDI accepted the 16 bpp screen.
On both PCI and AGP, W16TEST /D entered DriverInit in ATID32AE.DLL
and never logged its return. On PCI a diagnostic build of GDI32
logged two ExtEscape calls. The first (7302h, 4 bytes in, 152 out)
returned 152. The second (7306h, 16 bytes in, 8 out) returned zero
after a successful registry query for Portrait. Neither call
appeared in the direct test.

After a write of 00101000h to E0FFF950h the emulator reported a
segment limit fault. Selector 00AFh had base zero and allowed
offsets 400h through FFFFFFFFh. The effective offset was 2Ch.
W16TEST reported FFFFFFFFh as the read address. This observation
does not establish which input or callback led to that offset.

### BASE DriverInit and the auxiliary DLL

On Rage Pro PCI at 640×480×8 the same standalone Win32 program
called ExtEscape on the active screen of Windows 98 SE and win98rw.
The five ATI display files matched by SHA-256. With a DWORD input of
152 and a zeroed 152-byte output, 7302h returned 152 on each system.
Only the DWORDs at byte offsets 96, 108 and 148 differed. With the
four DWORDs 16, 110009h, 4 and 0, 7306h returned zero on both and
left the output DWORDs 8 and 0 unchanged. The fourth input DWORD
in the 16 bpp DriverInit trace on win98rw held the address reported
for DriverInit. The standalone call cannot check its effect. A
separate DirectDrawCreate on Windows 98 SE succeeded and GetCaps
reported 3,862,528 bytes of free video memory.

With the active display on win98rw, a diagnostic KERNEL32 logged
successful process attach for ATI3DRAE.DLL, then FreeLibrary and
an access violation during process detach at module offset 1B66h.
Loading and freeing that DLL alone reproduced the fault even without
the active screen. The same standalone load succeeded on Windows
98 SE at 82860000h. The log ended before FreeLibrary returned there,
so the outcome of detach on that system is unknown.

The original loader relocated both ATID32AE.DLL and ATI3DRAE.DLL
to low addresses. Moving only the former into the shared arena
in a test build still gave the detach fault. Moving the latter
there let the loader resolve DriverInit3D. This experiment changes
both address and module lifetime. It does not establish which
change matters or whether the entry point ran. A further test kept
the high allocation but used a private module record and ordinary
FreeLibrary handling. DriverInit3D still resolved and a VirtualAlloc
call came from the relocated DLL. Keeping the library loaded by
changing FreeLibrary was unnecessary for reaching that call.

With that test loader, the [LDT view](vdd.md#display-access-to-the-ldt)
let W16TEST /D pass the descriptor read on PCI and AGP. The next
fault on both was a read at C024B000h, the value in ESI from a
different registration call (ECX = 4). The test loader is local
to the experiment. With the full
package the desktop and its objects [work on both buses](../testing/rage-pro.md#ati-base-with-the-default-settings).

On a [2D test disk](../testing/rage-pro.md#ati-base-2d-control) with the
ordinary loader, only the name of ATI3DRAE.DLL changed. On both
PCI and AGP the active display now returned E0007870h from
DriverInit and passed W16TEST /D. The successful path on PCI
also received the ECX = 4 reply. Receiving that reply alone
does not establish that the client needs to read the address.

### DLLs with shared writable sections

On the same Windows 98 SE desktop, a test program loaded a small
test DLL twice, freed both references and loaded it again. With
ordinary sections and preferred bases B00B0000h and C00B0000h,
the two builds loaded at 00750000h. Marking all writable sections
IMAGE_SCN_MEM_SHARED put the first at B00B0000h and the second
at 82860000h. The first FreeLibrary kept the module. The second
removed it from GetModuleHandle and sent DLL_PROCESS_DETACH.
The counter in the DLL started at one again on reload.

At C00B0000h, marking all sections except .reloc shared also
gave 82860000h. Leaving any one of .data, .bss or .idata private
gave 00750000h. Leaving any one of .text, .rdata or .edata
private still gave 82860000h. The three sections in the first
group were the writable ones in these test files.

In a second test, a parent kept the DLL loaded. The child could
not find it with GetModuleHandle before LoadLibrary or after
FreeLibrary. It incremented the parent's counter. The parent
observed two attaches and one detach, and its next increment
gave three. This held for both high preferred bases and for a
control at 10000000h.

On win98rw the PE loader uses the shared arena for a high DLL
with at least one writable section and all such sections marked
shared. Each process has its own module record. An image with
imports bound to private addresses cannot be reused across
processes. The two high builds passed the counter and unload
checks. The low control still has separate data on win98rw.
Sharing individual sections of private images remains open.
See the [W32TEST checks](../testing/win32.md#shared-dll-data).

With the full BASE installation, the same DISPCHK /D on PCI at
640×480×8 now passes the previous fault at 00749B66h. During
DirectDrawCreate, VDD 83h with ECX = 4 and EDX = 0 returned
C024B000h in ESI. The client faulted reading that address.
The same test with the Windows 98 SE ATIR3 package on win98rw
passed both mode changes, pixel readback and release with the
display HAL active.

### BASE driver settings

See [ATI BASE on Rage Pro PCI](ati-base.md) for the two submission
paths, the paired Windows 98 SE controls and the remaining Win16 and
memory manager work.

ATIi9xae.inf sets the binary value eBMMode to 01 under
`INFO\INFO\3DHAL` in the device key. On a new Rage Pro PCI
installation the Win16 registry trace showed a read from the class
settings and a write of the same value name before the Win32
queries. Setting only `Software\ATI Technologies\Driver\0000\3DHAL`
to 00 on that disk still gave the read fault at C024B000h.

Two fresh copies ran DISPCHK /D at 640×480×8 with the same
REGEDIT command before the display started. With eBMMode = 01 in
the class key, DirectDrawCreate faulted at the same address.
With [00 in that key](../testing/rage-pro.md#ati-base-with-ebmmode-off),
DirectDrawCreate succeeded. Both desktop depths passed DISPCHK
in both directions on Rage Pro PCI and AGP, LT Pro AGP and XL PCI
with the full package.

In separate PCI traces of HALTEST /M, the 01 case wrote OpMode
00, queried eBMMode again and wrote GARTAddress before the fault.
The 00 case wrote OpMode 01 and activated ATID32AE.DLL. Both
received C024B000h from VDD 83h with ECX = 4. The mini-VDD called
_MapPhysToLinear for four bytes at 24B000h. This matched the
[guest page directory](vdd.md#the-display-directory-query).

On Windows 98 SE the active adapter used index 0004. Under
`Software\ATI Technologies\Driver\0004\3DHAL`, eBMMode remained
01 before and after a successful DirectDrawCreate. OpMode was
absent before the call and 00 afterwards. GetCaps reported
3,862,528 bytes free, equal to the 3772 KiB on win98rw with the
override. The override is a test setting only.

On #346 with eBMMode = 00, HALTEST /M from 8 bpp selected the intermediate
16 bpp VBE mode on both buses but did not pass. HALTEST /V at
16 bpp on PCI reported 3,555,328 bytes free before failing.
A diagnostic DDRAW.DLL logged the first call to the driver's
Lock at B89327D0h and a fault at B89327E2h in both PCI tests.
The primary after a mode change and an offscreen surface at the
desktop depth reproduced the failure separately.

### Display version query

On the full BASE Rage Pro PCI installation at 640×480×8, before
DirectDrawCreate, a Win32 test opened a DISPLAY DC. It issued two
ExtEscape calls with code 7306h, six input DWORDs and no separate
output buffer. The calls used the arguments observed during
DriverInit. The first input was 24, 70200h and four zeros. The
second was 24, 70100h, 24, an input pointer, 8 and an output
pointer. The pointed-to input held 0, 0, 0, 1024, 0, 2. Both output
DWORDs started and ended at zero.

| Guest | 70200h | 70100h |
| --- | ---: | ---: |
| Windows 98 SE | 1 | −1 |
| win98rw before the alignment fix | 0 | −1 |
| win98rw with only VERSION.DLL replaced | 1 | −1 |

For 70200h the Win16 driver looked up VER ordinals 6, 7 and 11.
It requested 52 bytes of ddraw.dll version data at an address
two bytes past a DWORD boundary and queried the root. In this PE
resource the fixed data starts at offset 40. Rounding the absolute
address put it at 38. The high DWORD of the file version came
back as 00090001h. With [relative alignment](win16-thunks.md)
it is 00040009h, matching DirectX 4.09. Only the first 12 bytes of
the fixed data fit in this short request. [APPTEST](../TESTING.md)
checks the complete resource in a shifted buffer.

With the corrected version query, DISPCHK /D from 8 bpp still
stopped on the directory read with the default eBMMode.

### DirectDraw driver context

On the Windows 98 SE Rage Pro PCI desktop at 640×480×8 a test
created a DirectDraw object and checked its fields as described
in ddrawi.h. It compared the global object's dwReserved3 with
the context returned by DDGET32BITDRIVERNAME and the flat address
from MapSL. Then it created a 256×256 offscreen video surface,
locked and unlocked it and repeated the checks.

| Windows 98 SE driver | dwReserved3 at creation and after Unlock |
| --- | --- |
| BASE, ATID32AE.DLL | Flat address of the shared block, different from the 16:16 context and lpDriverHandle |
| ATIR3, ATIR3D32.DLL | Zero, even though MapSL returned a nonzero address |

On win98rw with the full BASE package and eBMMode off, DriverInit
returned E0007870h and DirectDraw discarded it after checking for
zero. Calling the driver's CreateSurface in a diagnostic build
filled the surface local object's dwReserved1. The device's
dwReserved3 stayed zero and Lock still faulted. Passing E0007870h
in dwReserved3 alone let Lock, Unlock and Blt run and HALTEST /V
pass all 24 checks at 16 bpp. DirectDraw now preserves the
[driver's result](ddhal.md#2-the-escapes) in that field, including
zero when the driver supplied a usable HAL. The default BASE
initialization fault precedes this step.

### ReEnable after DriverInit

On Rage Pro PCI with the [BASE 2D control](../testing/rage-pro.md#ati-base-2d-control)
at 640×480×16, a test program kept a DirectDraw object open and
called ChangeDisplaySettingsA for 8 bpp, then 16 bpp. It used
DM_BITSPERPEL alone. There was no exclusive mode or VBE switch.
A diagnostic DDRAW.DLL stopped native initialization at different
points and let the caller continue with software drawing.

| Last completed step | First ReEnable |
| --- | --- |
| Load ATID32AE.DLL and look up DriverInit | Both depth changes passed and the client exited with code 0 |
| Call DriverInit (returned E0007870h) | Access violation at 0000000Ch |
| DDNEWCALLBACKFNS | Same fault |
| DDCREATEDRIVEROBJECT | Same fault |
| Activate the display HAL | Same fault |

With ATIR3 and the HAL active both changes passed. Relocating
ATID32AE.DLL into the shared arena in a test loader still gave the
fault with BASE. This reduces the failing sequence to DriverInit
followed by ReEnable. It leaves the cause inside that sequence open.

Keep the normal DDRAW.DLL version resource when adding diagnostics.
Building the same probe without ver-DDRAW.o changed the BASE
DriverInit result to zero. SetInfo then reported zero FOURCCs and
zero flags instead of six FOURCCs and flags 0Ch. DirectDraw rejected
the HAL. Both mode changes ran in software and the process faulted
on exit. A successful change alone cannot establish HAL operation.

### Changing depth with DirectDraw open on Windows 98 SE

On Rage Pro PCI the same [DISPCHK /D](../testing/display.md#desktop-mode-and-readback-on-both-systems)
binary started at 640×480×8 on both systems. The five BASE display
files matched by SHA-256. On separate copies we changed only the
name of ATI3DRAE.DLL to keep it out of the load path.

| System | Full BASE | 2D copy |
| --- | --- | --- |
| Windows 98 SE | 8 → 16 → 8, fills and SRCCOPY passed | Page fault after CDS_TEST |
| win98rw, W98RW_DDHAL=1 | Access violation during DirectDrawCreate at 00749B66h | Access violation after CDS_TEST at 0000000Ch |

On the 2D copy Windows 98 SE returned success from DirectDrawCreate
and CDS_TEST. A separate observer in the guest recorded the Details
dialog for DISPCHK. It reported an invalid page fault in an unknown
module at 0000:00000009. The application log stopped before the
first real mode change returned. Both systems fail at the same
step with the incomplete package. The different fault addresses
leave the exact cause open. Use the full package for the reference
mode change.

### Missing Win16 registry entries

On Windows 98 SE with the stock Rage Pro PCI driver, a standalone
NE program called KERNEL.217 on a missing subkey of HKLM\Software.
It returned ERROR_CANTOPEN (1011). Opening Software succeeded.
KERNEL.225 on a missing value there returned ERROR_CANTREAD (1012)
and wrote REG_NONE to the type. The input sizes 0, 4 and 64 stayed
unchanged, as did the data and guard bytes. Omitting the type, the
data, or both the data and size pointers gave the same error.

On the BASE desktop another NE program queried the five missing
IDCRegOption and DDLRegOption values seen at the end of InquireInfo.
Each gave the same 1012 result and cleared the type. The control
value IDCMonitorInfo returned four zero bytes and REG_BINARY.
A one-byte buffer gave ERROR_MORE_DATA (234), type REG_BINARY and
size 4 without a partial copy. We translate missing entries at the
Win16 boundary only. With the former device name argument the
helper saw 1012 for each option and InquireInfo still returned zero.
