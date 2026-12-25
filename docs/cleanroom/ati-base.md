# ATI BASE on Rage Pro PCI and AGP

`eBMMode` selects how the 3D part of this package submits work. With
`01` the driver tries to let the chip fetch command packets from system
memory. With `00` the CPU writes the setup registers directly. Both
paths rendered through the Direct3D HAL on Windows 98 SE. A 2D program
can encounter this choice while creating its first DirectDraw object.

This is a compatibility specification for an independent implementer
following [the clean-room rules](../CLEANROOM.md). The goal is to run
the supplied display driver unchanged. No device-specific implementation
is needed in win98rw to reproduce the tests.

## Scope and sources

- [BASE Mach64 package](../DRIVERPACK.md#ati-display-drivers),
  J5.30.1-B02, ATIi9xae.inf, DriverVer 02/28/2002, 4.13.1.2655.
  The driver behavior section describes a focused disassembly of ATI's
  own ATI3DRAE.DLL, ATI2DRAE.DRV and ATID32AE.DLL. No Microsoft binary
  was disassembled. There is no driver code here.
- ATI, [RAGE PRO and Derivatives Programmer's Guide, section 8.10](https://www.dosdays.co.uk/media/ati/Mach64%20and%20Rage%20Pro/PRG-215R3-00-10.pdf#page=154).
  The chip can copy bytes between RAM and the frame buffer or consume
  a queue of register writes from RAM. These are separate operations.
- [86Box build 11669](../../86box/README.md#ati-display-profiles),
  [Rage Pro model](https://github.com/86Box/86Box/blob/79b1cbfd718bb085a8b39b1863a716bd2b9a4af5/src/video/vid_ati_mach64_ragepro.c).
  Unless marked AGP, the Windows 98 SE tests below use the PCI model,
  64 MiB of RAM, a 266 MHz Tillamook and a 640×480×8 desktop. The emulator processes
  GUI transfers synchronously. Counts establish which path ran.
  They cannot measure CPU/GPU overlap on a physical card.
- External observations on Windows 98 SE and win98rw at
  [488bd3d](https://github.com/Ultrarr/win98rw/commit/488bd3dec2ff96eefeac7a9cd677231ad453c180).
  The independent [Win16 return-value test](win16-thunks.md#76-generic-thunk-return-values)
  only calls KERNEL exports.

The same five installed files were checked on the two guests. SHA-256
identifies the package if different driver revisions give other results.

| File | SHA-256 |
| --- | --- |
| ATI2DRAE.DRV | `14406EACD5314C4DA8893522134D6608B2625C6E8D128DB20F713259D9225347` |
| ATI2VXAE.VXD | `D000A46146EC946664277AD4711F16F6151D0D3BBA4EE3AC07CBFB1B36E1D5FD` |
| ATI2I9AE.DLL | `8442E6579C28B756EAFC1C4363C16FF25D4E44186850555EC117B8F02FE56DCD` |
| ATID32AE.DLL | `AFF9C5479E02392A167B915B2588675826B078ABDE53F9724F3CF740C1F6FB30` |
| ATI3DRAE.DLL | `6F3ED054CE21CE4FEB980882778E4AB3AD6D2A987183B14D8E7884803F979D1D` |

## Driver behavior

1. ATIi9xae.inf installs the one-byte binary setting `eBMMode=01` in
   the device's `INFO\INFO\3DHAL` key. The string `BMDefault="0"` at
   the driver root is a different value. In this sample ATI3DRAE.DLL
   reads the per-adapter setting during DirectDraw initialization,
   before any application request to create a 3D device.
2. A missing or zero value skips bus master setup. A nonzero value
   permits an attempt. The driver clears the bus master disable bit
   in BUS_CNTL and checks whether it can use that path. The driver
   writes `OpMode` during setup and again when it selects a submission
   path. Zero selects the command queue and one selects direct writes.
   A preliminary zero alone does not prove initialization succeeded.
3. The queue path asks for 1,024 pages of 4 KiB each. The 4 MiB is
   system-side command storage. A separate table has one 16-byte
   descriptor per page, aimed at the chip's command register (BM_ADDR).
   The initial size is not an increase in reported video memory.
4. The driver tries the graphics address remapping table (GART) path.
   With the settings key open for writing, it records `GARTAddress`,
   calls the display driver's address translation helper even for a
   zero address, then records `GARTPhysAddress`. It reaches the normal
   system memory fallback **after** this query. The PCI control below
   succeeds with both addresses zero.
5. Without a usable GART allocation, the driver requests shared
   writable memory, asks its helper to lock it and obtains translations
   for individual pages when setting up the descriptors. Failure
   returned by the allocator or the lock helper can lead to direct
   submission. A fault in the earlier translation prevents that choice.
   Making just the first zero query succeed would leave the real buffer
   queries untested.

## Windows 98 SE controls

Use a fresh copy of the [installed SE guest](../testing/rage-pro.md#windows-98-se-control-on-rage-pro-pci)
per run. On the test disk the active adapter used
`HKLM\Software\ATI Technologies\Driver\0004\3DHAL`. Verify the index
first. Leave the default alone for one run. On the other copy, set
only the one-byte `eBMMode` there to 00 after the display has started
and before loading DDRAW.DLL. On win98rw the display copies settings
from the class key at startup. Use the
[separate win98rw procedure](../testing/rage-pro.md#ati-base-with-ebmmode-off).

Read the values before and after DirectDrawCreate and after Release
and FreeLibrary. OpMode and both GART values were initially absent.
The results after creation persisted after release. An absent value
means RegQueryValueExA returned ERROR_FILE_NOT_FOUND.

| Observation on Windows 98 SE | 01 | 00 |
| --- | --- | --- |
| DirectDrawCreate and GetCaps | DD_OK | DD_OK |
| OpMode, REG_BINARY | 00 | 01 |
| GARTAddress, REG_DWORD | 0 | absent |
| GARTPhysAddress, REG_DWORD | 0 | absent |
| HAL dwCaps / dwCaps2 | 944AFCC1h / 0048B87Ch | 944AFCC1h / 0048B87Ch |
| HAL ddsCaps.dwCaps | 48621AD2h | 48621AD2h |
| HAL free and total bytes at 8 bpp | 3,862,528 each | 3,862,528 each |

### Transfers seen by the emulator

The same probe executable ran in each pair. A diagnostic build counted
descriptor fetches, their byte counts and the transfer destination in
the Rage Pro model. A separate MMIO trace counted CPU writes to the
triangle setup range and BM_GUI_TABLE_CMD. The model did one 256-byte
transfer to video RAM in **every** boot, including the 00 controls.
It matches the startup check described by the model. The following
table excludes that common transfer and counts a descriptor once,
even when both fetch and execution were logged.

| Test on SE, 32 iterations each | 01 | 00 |
| --- | --- | --- |
| DirectDraw Blt, 320×200×8 | 0 extra descriptors | 0 extra descriptors |
| DirectDraw Blt, 640×480×16 | 0 extra descriptors | 0 extra descriptors |
| Direct3D 2 HAL, 320×200 target at 16 bpp | 32 GUI register packets | 0 extra descriptors |
| CPU writes to triangle setup registers in the 3D run | 0 | 736 |
| CPU writes to BM_GUI_TABLE_CMD in the 3D run | 32 | 0 |

- **DirectDraw**. Use normal cooperative level at 8 bpp. For 16 bpp use
  exclusive fullscreen and set 640×480×16. Create three offscreen
  surfaces of the indicated size, one in system memory and two in
  video memory. Fill the first with the low byte of the sum of byte
  column, row and iteration number. Blt the whole surface to the
  first video surface and then to the second with DDBLT_WAIT. Lock
  the second video surface and check all active bytes using its
  pitch. Both pairs passed 32 iterations. At 16 bpp each source row
  had 1,280 bytes. The 32 uploads totalled 18.75 MiB. This test does
  not establish the path used by a game writing to its primary.
- **Direct3D**. Set 640×480×16 in exclusive mode. Request
  IID_IDirect3DHALDevice from IDirect3D2 with an offscreen video
  surface carrying DDSCAPS_3DDEVICE. Disable culling, depth testing
  and dithering. Draw one transformed, lit, untextured triangle per
  scene at (12,12), (112,12), (12,112), alternating black and white.
  Lock after each EndScene and check the low 15 bits at (24,24).
  Both paths passed all 32 samples. With 01 the first command packet
  was 260 bytes and the other 31 were 236 bytes each, 7,576 bytes in
  total. With 00 the CPU wrote the setup registers 23 times per
  triangle. This exercise did not measure texture uploads or FPS.

## Where win98rw stops

The [initialization trace](win16-display.md#base-driver-settings)
puts the failure between the GART writes. The 01 run gets
`GARTAddress=0`. The translation helper in ATI2DRAE.DRV receives
zero and tries to read the first entry of the directory reported by
[VDD 83h, ECX = 4](vdd.md#the-display-directory-query). That read
faults. The same VDD reply occurs with 00, which skips this use of it.
The directory address depends on the guest build.

A second dependency is the Win16 driver's lookup of QT_Thunk in
KERNEL32.DLL. The driver uses the entire EAX returned by KERNEL.513
and KERNEL.515. Before the [register fix](win16-thunks.md#76-generic-thunk-return-values),
513 logged a successful load of KERNEL32 at BFF70000h but 515 and
514 did not follow. With the fix, W98RW_W16TRACE=1 shows 513, 515
resolving QT_Thunk to a nonzero address, then 514 in both modes.
On Rage Pro PCI, HALTEST /M from 8 bpp with 00 passed 27 checks.
With 01, DISPCHK /D and HALTEST /M still stopped on the directory read.

To isolate the later call, two diagnostic boots substituted a separate
read-only zero page and declined VDD 83h subfunction 0Fh. Only
W16HOST.DLL differed between the two sets of guest binaries. The old
run stopped at address 3. The new run reached win98rw KERNEL32's
GetEnvironmentVariableA and stopped in memcpy before the subfunction
was reached. The diagnostic kernel changes are outside the project.

### QT_Thunk with a Win16 data selector

On the diagnostic kernel, the exception inside the first call to
QT_Thunk had DS and SS equal to the flat data selector and ES equal
to a Win16 selector. Using [flat ES during the helper call](win16-thunks.md#2-kernel32-the-32---16-side)
and restoring ES afterwards let the driver call back through VDD.
The same HALTEST /M from 8 bpp passed 27 checks on PCI in this
experiment. On the regular kernel the 00 control also passed 27
checks. The 01 case still stopped at the earlier directory read.

The diagnostic 01 run made 1,026 requests with ECX = 0Fh. In a
second run a separate test directory contained a marker referring
only to an empty test page. The marker reached the mini-VDD interface
in EDI. The first request preceded a _LinPageLock of 1,024 shared
pages with flags zero. Declining the requests let DirectDrawCreate
and Release complete, but GARTPhysAddress was nonzero with a zero
GARTAddress. This does not satisfy the SE control.

Both that diagnostic run and the regular 00 control reported HAL
dwCaps F44AFEC1h, 3,862,528 free bytes and 4,188,160 total bytes.
The free count matched SE. The capability flags and total differed
in both cases, so check them separately from address translation.

### Locked display buffers

The [VDD display view](vdd.md#the-display-directory-query) handles
the zero query and locked shared pages separately. On Rage Pro PCI,
a diagnostic kernel checked all 1,024 page addresses against the
locked buffer. The addresses covered two tables. After unlock no
buffer entries remained. The empty table received one translation
request and the two populated tables received 1,025 between them.
Request count alone does not give the buffer length.

With the regular implementation, full package and eBMMode 01, the
8 bpp PCI probe got DD_OK on two DirectDrawCreate / GetCaps / Release
cycles in one process. OpMode was 00 and both GART values were present
and zero after creation and after release, matching SE. The trace
contained 1,026 table requests across both cycles. A repeat creation
can reuse driver state.

### Capabilities and video memory

Use the same DX5 program on both guests at 640×480×8 with eBMMode 01.
Call GetCaps with separate driver and HEL outputs. Compare the
driver's DDHALINFO received through DDHAL_SetInfo with the old public
result. The final column gives the matching public results on
Windows 98 SE and win98rw after separating the driver caps.

| PCI at 8 bpp | BASE DDHALINFO | win98rw #354 | SE and corrected win98rw |
| --- | --- | --- | --- |
| dwCaps | 944AFCC1h | F44AFEC1h | 944AFCC1h |
| dwCaps2 | 0040B87Ch | 0048B87Ch | 0048B87Ch |
| ddsCaps.dwCaps | 08421AD2h | 1002CB7Ch | 48621AD2h |
| dwCKeyCaps | 0003A3D1h | 0003A7D3h | 0003A3D1h |
| dwFXCaps | 02AC0000h | 02AD54C0h | 02AC0000h |
| dwPalCaps | 4h | 14h | 4h |
| dwZBufferBitDepths | 400h | 500h | 400h |
| Free bytes before creation | 0 | 3,862,528 | 3,862,528 |
| Total bytes | 0 | 4,188,160 | 3,862,528 |

The three extra public flags compared with DDHALINFO are
CANRENDERWINDOWED, MODEX and STANDARDVGAMODE. The driver described
a heap at offsets 4F800h to 3FE800h (exclusive) from the primary.
Its size is 3,862,528 bytes. The first 325,632 bytes are outside it.
The software result reports zero total and free video bytes.

Query IDirectDraw2 and set DDSCL_NORMAL. Call GetCaps and
GetAvailableVidMem (OFFSCREENPLAIN | VIDEOMEMORY) before creating
a 256×128 surface, while holding it, and after Release. Both calls
reported a constant total on each system. Free space returned to the
initial value. Repeat with pairs of equal surfaces. Record lPitch
and the drop in free bytes from the initial reading.

| One surface | win98rw #355 pitch / bytes used | SE and updated win98rw pitch / bytes used |
| --- | --- | --- |
| 64×32 | 64 / 2,048 | 64 / 2,112 |
| 65×32 | 68 / 2,176 | 128 / 4,160 |
| 127×31 | 128 / 3,968 | 128 / 4,032 |
| 256×128 | 256 / 32,768 | 256 / 32,832 |
| 256×256 | 256 / 65,536 | 256 / 65,600 |

In each pair the second surface cost the same as the first. SE
charged pitch × height plus 64 bytes. The BASE reply on win98rw
had dwOffscreenAlign 8 and dwAlignStrideAlign 0. These fields alone
do not explain the 65-pixel case.

### Local and nonlocal video memory

Repeat the PCI test on the [SE AGP control](../testing/rage-pro.md#windows-98-se-control-on-rage-pro-agp)
using the same BASE files and eBMMode 01. Query the two GART values
under the active ATI driver software key before DirectDrawCreate,
after creation and after releasing the object and unloading DDRAW.DLL.
On SE AGP both values were initially absent. GARTAddress became
C89EA000h and GARTPhysAddress E6000000h. Both remained present after
unload. These addresses identify one boot. On win98rw AGP and on
both PCI systems the two DWORDs read zero after creation.

| DirectDraw at 640×480×8 | PCI, both systems | AGP, SE | AGP, win98rw |
| --- | ---: | ---: | ---: |
| dwCaps | 944AFCC1h | 944AFCC1h | 944AFCC1h |
| dwCaps2 | 0048B87Ch | 0048BE7Ch | 0048B87Ch |
| ddsCaps.dwCaps | 48621AD2h | 68621AD2h | 48621AD2h |
| dwRops[6] | 00001000h | 00001000h | 00001000h |
| Local bytes before allocation | 3,862,528 | 8,056,832 | 8,056,832 |
| Nonlocal bytes before allocation | 0 | 29,360,128 | 0 |

The extra SE AGP flags are DDCAPS2_NONLOCALVIDMEM,
DDCAPS2_NONLOCALVIDMEMCAPS and DDSCAPS_NONLOCALVIDMEM. SE created
and locked both 64×32 offscreen surfaces and textures in the requested
heap, including the 28 MiB nonlocal heap. This test measures available
space and placement. It did not measure transfers or texture rendering.
The [command queue](#transfers-seen-by-the-emulator) also works on SE
PCI where the nonlocal heap is absent.

Run each IDirectDraw2 query in normal and exclusive fullscreen mode. For
GetAvailableVidMem, initialise total and free to 12121212h and
34343434h. For CreateSurface, record the HRESULT and on success the
returned caps and Lock pitch. Release each surface before the next.

- A SYSTEMMEMORY query returns DDERR_INVALIDPARAMS and preserves both
  outputs. Asking for both locations returns DD_OK with two zeros.
  NONLOCALVIDMEM alone also returns zero bytes when there is no heap.
- For creation the [location flags](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/ns-ddraw-ddscaps)
  require VIDEOMEMORY and are mutually exclusive. An invalid combination
  returns DDERR_INVALIDCAPS (88760064h). A valid nonlocal request without
  a heap returns DDERR_NONONLOCALVIDMEM (88760276h).
- On #361 a nonlocal query counted local bytes. A successful allocation
  could even report both flags (30004040h). On PCI the corrected runtime
  matches 42/42 queries and 26/26 creations, up from 18 and 10. On AGP
  32/42 and 22/26 match. The remaining cases require nonlocal memory.
  Since the kernel has GART services ([gart.md](gart.md)) the runtime
  reserves a driver's nonlocal heap and sets these caps once the heap is
  reserved ([gart.md section 7](gart.md#7-directdraw-nonlocal-heaps)).
  The heap itself is there since [the AGP query](#the-agp-query-to-the-mini-vdd)
  is answered; the 42 queries and 26 creations have not been repeated.

What BASE does on AGP before it describes its heaps, on win98rw with
`W98RW_TRACE=2`, `W98RW_DDTRACE=1` and `W98RW_REGTRACE=1` (86Box P3B-F,
eBMMode 01, NLPROBE):

1. During `DirectDrawCreate`, `ATID32AE.DLL` loads. It reads `DDHAL`
   values (DebugLevel, ColorControl, PageFlipping and other overlay
   options) and opens `DDHAL\AGPEmulate` four times; on win98rw the key is
   absent (not yet checked on SE).
2. `ATI3DRAE.DLL` loads, reads `3DHAL` (D3DPixelCentre, PBFlag,
   GuardBand, PalTex, eBMMode, noagpwc; only PBFlag and eBMMode exist; the
   [reply for the others](d3dhal.md#global-state-that-a-driver-reads) matters),
   writes `OpMode` 0 and asks the mini-VDD for the GART through VDD 83h
   `ECX=1Eh` (reserve, reply EAX = linear address, ECX = aperture
   address) and `1Fh` (commit, EAX = 1).
3. It writes `GARTAddress`, translates it through the directory view
   and writes `GARTPhysAddress`, then translates the command buffer page
   by page (VDD 83h `ECX=0Fh`) and writes `OpMode` 0 again.
4. The 16-bit driver checks `DDRAW.DLL`'s version (`GetFileVersionInfo`,
   52 bytes), calls VDD API BFh once per mode (win98rw does not provide
   it), writes `DDMemBegin`/`DDMemEnd` and calls `DDHAL_SetInfo`.

With the [directory view](vdd.md#the-display-directory-query) mapping
GART pages and [AGP enabled](gart.md#agp-enable) at boot, steps 1–3 end
as on SE (`GARTAddress` E0008000h, `GARTPhysAddress` E6000000h; the
PCI configuration of bridge, AGP bridge and adapter equals SE's apart
from the table base). The SetInfo of step 4 still lists one local heap
with caps 0 and caps2 40B87Ch. SE's runtime keeps two: the local one
with `DDSCAPS_NONLOCALVIDMEM` excluded (caps 20000000h) and a 28 MiB
heap with flags 19h (linear, nonlocal, write combining) and caps
10000214h. Reporting the `DDRAW.DLL` version as 4.08, 4.07 or 4.06
instead of 4.09 changes nothing.

### Driver data before DirectDrawCreate

`NLPROBE /D` saved the 7F00h bytes of `ATI2DRAE.DRV`'s data segment on
the C06b AGP profile, on SE (atirefagpvendor) and on win98rw, before and
after `DirectDrawCreate`. The strings match up to the registry paths
(SE `Display\0004`, win98rw `DISPLAY\0000`) and the PCI instance. About
400 words differ before `DirectDrawCreate`; examples, win98rw / SE:

| Offset | win98rw | SE |
| --- | --- | --- |
| 2FA4h | 00000004h | 01000004h |
| 2FD8h | 00100004h | 00181010h |
| 2FDCh, 2FE0h, 046Ch | 0 / 0 / FFFFFFFFh | 00F00140h each |
| 3000h–303Ch | zero | filled |
| 4A0Ch | 00475C00h | 00475C03h |
| 7AF0h | 0 | 3 |
| 0680h | 0 | AA55AA55h |

Some of these are desktop state (cursor, brush); others look like
bus or capability flags. During `DirectDrawCreate` only SE adds the
aperture address (0148h = E6000000h in four 800h blocks) and the heap
pointers, which follow from its second heap. So the driver decides at
`Enable`, from what it reads at boot (VDD and mini-VDD replies, BIOS
INT 10h A0xxh and INT 1Ah PCI calls, registry, CONFIGMG), not from
the escapes of `DirectDrawCreate`. The driver walks
`HKEY_DYN_DATA\Config Manager\Enum` and reads each `HardWareKey`; the
PCI instance it finds is now SE's `000800`, which changed none of the
flags above.

### The AGP query to the mini-VDD

`VDDPROBE /A` replays on a running desktop the mini-VDD queries (VDD
API 83h, EBX = 1) that BASE makes before `DDHAL_SetInfo`. On SE query
16h (EDX = the display devnode) returns ECX = 3; win98rw returned 0.
The driver keeps this value at 7AF0h. To answer it, `ATI2VXAE.VXD`
takes VMM's DDB with `Get_DDB(1)`, reads the `_GARTReserve` entry of
its service table and passes it to `_GetVxDName`. Only when that names
a module does it go on: it reserves a GART page, reads the card's PCI
configuration at 4, 34h and 50h (the AGP capability) and answers 3.
win98rw's built-in services are in the kernel, not in a loaded VxD, so
`_GetVxDName` returned no name and the mini-VDD answered 0. The kernel
now [names kernel addresses after VMM](vxd-services.md#182-vmm-c-convention).
With that, on the C06b profile (86Box 11669, build 0a1e53a with the
new kernel) BASE lists a second heap (flags 19h, 0–1BFFFFFh), the
runtime reserves 7,168 GART pages for it, and NLPROBE reports
29,360,128 nonlocal bytes as on SE, caps2 48BE7Dh (SE 48BE7Ch; bit 0
is the HEL's [CERTIFIED](#active-hel-caps)), and creates plain and
texture surfaces in nonlocal memory with correct readback.

### Default placement and low video memory

Use the same two cooperative levels and an 8 bpp desktop. Create
65×32 OFFSCREENPLAIN surfaces with no location, SYSTEMMEMORY and
VIDEOMEMORY. Try the desktop format first, then explicit pixel formats.
Check the returned caps, pitch and change in free local bytes.

| Format | Default or video pitch | Local bytes used | System pitch |
| --- | ---: | ---: | ---: |
| Desktop or explicit 8 bpp | 128 | 4,160 | 72 |
| 16 bpp | 192 | 6,208 | 136 |
| 32 bpp | 320 | 10,304 | 264 |

Hold 640×480×8 video surfaces until the next one fails. Each costs
307,264 bytes. PCI held 12 with 175,360 bytes left. AGP held 26 with
67,968 left. An explicit video request returned DDERR_OUTOFVIDEOMEMORY.
The default request then used SYSTEMMEMORY on both buses, even with a
nonlocal heap available on SE AGP. After releasing all surfaces the
next default request used local memory again. The corrected win98rw
results match SE for all 54 PCI and 82 AGP requests.

Check system pitch separately on PCI at widths 1, 4, 5, 8, 9, 13,
17, 19, 32, 63, 64, 65, 67, 73, 127 and 257 at 8, 16 and 32 bpp.
Use DDSCL_NORMAL and create DirectDraw once with NULL and once with
DDCREATE_EMULATIONONLY. All 192 SE samples across BASE and ATIR3
rounded the row up to a multiple of eight bytes. All 96 win98rw BASE
samples now agree on pitch. The second creation on #362 still reported
BASE hardware caps. SE reported the same disabled driver caps with
either package. The following test isolates that difference.

### Shared DirectDraw creation modes

On the [PCI control](../testing/rage-pro.md#windows-98-se-control-on-rage-pro-pci)
with BASE and the 8 bpp desktop, load DDRAW.DLL once per run. Repeat
with [DirectDrawCreate](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-directdrawcreate),
[DirectDrawCreateEx](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-directdrawcreateex)
requesting IDirectDraw7, and the DirectDraw class factory followed by
Initialize. Query IDirectDraw2 on each object and set DDSCL_NORMAL on
the same window. Release the original interfaces.

Use N for NULL, H for DDCREATE_HARDWAREONLY and E for
DDCREATE_EMULATIONONLY. Read both GetCaps results after each
creation. Check the first object again while the second is alive,
then release one and check the survivor. Release both before the
next pair. On SE all three entry points gave the same results.

| Order | Second request | While both live | Survivor tested | After release |
| --- | --- | --- | --- | --- |
| E then N | DD_OK | HEL only | N | HEL only |
| H then N | DD_OK | HAL and HEL | H | HAL and HEL |
| N then E | E_FAIL, NULL object | N unchanged | N | HAL and HEL |
| H then E | E_FAIL, NULL object | H unchanged | H | HAL only |
| E then H | DD_OK | HEL only | H | HEL only |
| N then H | DD_OK | HAL and HEL | H | HAL and HEL |
| E then E | DD_OK | HEL only | E | HEL only |
| H then H | DD_OK | HAL only | H | HAL only |

The selection lasts until the last initialized object is released.
An ordinary open can enable software fallback on an existing
hardware-only object. Releasing that ordinary object leaves fallback
enabled. The conflicting E request fails during creation or Initialize.
The test never calls SetCooperativeLevel on a failed creation.

| Public query or operation | HEL only | HAL only |
| --- | --- | --- |
| Disabled side, dwCaps / dwCaps2 | 02000000h / 00080001h | 0 / 0 |
| Disabled side, surface caps | 40200000h | 40200000h |
| GetAvailableVidMem for video surfaces | DDERR_NODIRECTDRAWHW, outputs unchanged | DD_OK, 3,862,528 bytes free |
| 65×32 offscreen with no location | system, pitch 72 | local, pitch 128 |
| Same with SYSTEMMEMORY | system, pitch 72 | DDERR_OUTOFVIDEOMEMORY |
| Same with VIDEOMEMORY | DDERR_NODIRECTDRAWHW | local, pitch 128 |
| Primary with no location | 00008A00h | 1000C200h |
| Primary with SYSTEMMEMORY | 00008A00h | 00008A00h |

In exclusive fullscreen mode with E, request a primary flipping chain
with one back buffer. The front and back reported 00008A38h and
0000081Ch. Flip succeeded. The run kept the 8 bpp desktop format.

On win98rw the paired tests now agree on all 16 creation results,
28 video memory queries, 84 offscreen and 9 primary requests per
entry point. Compare these separately from the following differences.

- The active HEL has different [software caps](#active-hel-caps).
- GetFourCCCodes returns zero codes on both with E. With the HAL
  both list the six codes of [packed](#packed-yuv-overlays) and
  [planar YUV overlays](#planar-yuv-overlays).
- GetModuleHandleA for ATID32AE.DLL was zero in the SE test process.
  On win98rw the first E open leaves the DLL unloaded. Once loaded by
  a hardware session, it stays mapped even during later HEL sessions.

### Active HEL caps

In the normal BASE session at 640×480×8, compare the second result
of IDirectDraw2::GetCaps. Both systems reported zero video memory
and zero FourCCs on that side, with dwPalCaps 347h. The following
differences need operation tests before changing what DDRAW advertises.

| Field | Windows 98 SE | win98rw |
| --- | ---: | ---: |
| dwCaps | F4C08241h | F4408240h |
| dwCaps2 | 00000001h | 00081800h |
| dwCKeyCaps | 00000200h | 00000200h |
| dwFXCaps | 0003FCE3h | 0003FCC0h |
| [dwZBufferBitDepths](#depth-surfaces) | 00000400h | 00000400h |
| ddsCaps.dwCaps | 00421350h | 1002CB7Ch |

#### HEL dwCaps2

The win98rw value above predates the certification change, which
made it 00081801h. The extra bits were DDCAPS2_NOPAGELOCKREQUIRED
(800h), DDCAPS2_WIDESURFACES (1000h) and DDCAPS2_CANRENDERWINDOWED
(80000h). SE reported 00000001h on the active HEL for both packages,
at 8 and 16 bpp, in normal and exclusive mode. The disabled device in
emulation-only mode reported 00080001h, and the runtime added
CANRENDERWINDOWED to the ATIR3 device caps. So SE treats windowed
rendering as a device property and gives the HEL none of the three.

The three bits describe the device side of our VBE driver. Its heap
is linear, so a video memory surface may be wider than the primary.
Its blits run on the CPU and need no page lock. Nothing in DDRAW or
D3DIM reads these bits from the HEL result. Applications that pick
windowed rendering or wide surfaces read the device result, which
keeps them. Our choice: the HEL result carries DDCAPS2_CERTIFIED alone, and
every device result gets CANRENDERWINDOWED from the runtime. Without
a display driver HAL the device keeps WIDESURFACES and
NOPAGELOCKREQUIRED. DXTEST checks both results in normal,
emulation-only and HAL sessions.

The earlier HEL reported 00000603h. Check dwCKeyCaps, dwSSBCKeyCaps,
dwSVBCKeyCaps and dwVSBCKeyCaps in that order. SE returned 200h
four times for the active HEL, including DDCREATE_EMULATIONONLY.
For the active BASE HAL it returned 3A3D1h, 0, 0, 0. The disabled
side returned four zeroes. Take the driver's directional fields
from its own caps. The HEL's values used to leak into those fields.

#### Depth surfaces

On Rage Pro PCI in 86Box, compare the full BASE installation
(eBMMode 01) and the inbox ATIR3 driver separately with Windows 98
SE. Run each probe at 640×480×8 and again after switching to 16 bpp.
Use the same executable and driver files in each pair. Open DirectDraw
normally, hardware only and emulation only with DDSCL_NORMAL. For each
selection request a 32×16 Z buffer in default, system and video memory
at 8, 16, 24 and 32 bits per sample.

IDirectDraw2 takes either DDSD_ZBUFFERBITDEPTH or a DDPF_ZBUFFER
pixel format. GetSurfaceDesc returns flags 4Fh with the depth field
and also fills in the pixel format. IDirectDraw7 takes a pixel format
and returns flags 100Fh. A missing Z mask on that interface gives
DDERR_INVALIDPARAMS, except that emulation only rejects video memory
first. The older descriptor accepts an omitted mask.

| Selection with a full depth mask | 16 bits | 32 bits | 8 or 24 bits |
| --- | --- | --- | --- |
| Normal, default memory | Local video | System | DDERR_INVALIDPIXELFORMAT |
| Normal, system memory or emulation without video memory | System | System | DDERR_INVALIDPIXELFORMAT |
| Normal, video memory or hardware only without system memory | Local video | DDERR_UNSUPPORTED | DDERR_UNSUPPORTED |
| Hardware only, system memory | DDERR_NOZBUFFERHW | DDERR_NOZBUFFERHW | DDERR_NOZBUFFERHW |
| Emulation only, video memory | DDERR_NODIRECTDRAWHW | DDERR_NODIRECTDRAWHW | DDERR_NODIRECTDRAWHW |

The active HEL reports DDBD_16 (400h), previously 500h on win98rw.
It accepts 32-bit storage too, including 24 bits of depth with an
8-bit stencil. Keep the device mask separate. Both tested drivers
advertise DDBD_16. Fill with DDBLT_DEPTHFILL | DDBLT_WAIT and
dwFillDepth 3Ah. The first DWORD after Lock reads 003A003Ah at
16 bits and 0000003Ah at 32 bits on the 32×16 surfaces.

In a diagnostic win98rw build both drivers returned HANDLED with
DDERR_UNSUPPORTED from CanCreateSurface for DDSD_PIXELFORMAT, and
HANDLED with DD_OK for DDSD_ZBUFFERBITDEPTH. Changing bIsDifferentPixelFormat
alone made no difference. Keep DDRAWISURF_HASPIXELFORMAT on the local
surface so CreateSurface sees the depth format even at 8 bpp. Both
drivers reported dwZBufferAlign 8. Use the returned global pitch.

| Width in pixels, Z16 | BASE video pitch | ATIR3 video pitch |
| --- | ---: | ---: |
| 1, 7, 16, 31, 32 | 128 | 64 |
| 33, 61, 64 | 128 | 128 |
| 65 | 192 | 192 |
| 319, 320 | 640 | 640 |
| 321 | 704 | 704 |
| 640 | 1280 | 1280 |
| 641 | 1344 | 1344 |

The two public probes agree with SE on all 144 cases per interface
and driver, including failure codes, placement, pitch, format, Lock,
fill and pixel readback. A separate video sweep on both drivers
matched at 18 widths per desktop depth. Two more BASE runs matched
at 33×16, 144 cases each. For DD2 omit the explicit Z mask. For DD7
repeat the full mask and substitute a fixed FFFFFF00h depth mask
and FFh stencil mask for the missing mask cases. Only the 32-bit
request describes a complete 24+8 layout. The 16 and 32-bit system
rows use 72 and 136 bytes. These are DirectDraw operations. The
probes do not render a hardware 3D scene.

#### Alpha flags on Blt

Use Rage Pro PCI on 86Box 11669. Compare full BASE at eBMMode=01
and the ATIR3 driver from Windows 98 SE. Start at 640×480×8, use
IDirectDraw2 at DDSCL_NORMAL and repeat after ChangeDisplaySettings
to 16 bpp. On SE both drivers report zero for dwFXAlphaCaps and
the three alpha depths for Blt. ATIR3 sets DDCAPS_ALPHA and BASE
clears it. Neither advertises DDFXCAPS_BLTALPHA. The HEL sets that
effect bit but lists no constant depths.

With 8×8 OFFSCREENPLAIN surfaces, fill the 16-bit source with F800h
and the destination with 001Fh using Lock. Copy with DDBLT_WAIT,
an 8-bit alpha constant of 128 on each side and the following
additional flags. Lock the destination and check all pixels.

| Flags | Both surfaces in video memory | Either in system memory |
| --- | --- | --- |
| None | F800h | F800h |
| ALPHASRCCONSTOVERRIDE | 001Fh | F800h |
| ALPHADESTCONSTOVERRIDE | F800h | F800h |
| Both constant overrides | 001Fh | F800h |
| ALPHASRC alone or with its constant override | F800h | F800h |

In the 8 bpp runs the equivalent copies always copied the source.
On BASE the video-to-video result was the same for constant depths
1, 4, 8, 16 and 32 and 18 values from 0 through FFFFFFFFh, including
values outside the indicated range. A constant override requires
a DDBLTFX of the right size. Missing data and size zero returned
DDERR_INVALIDPARAMS without changing pixels.

At ffe5cf5 the runtime discarded the constant flags. Passing both
flags and the caller's constants through produced intermediate colours
on BASE that SE never wrote. Keep the flags on the driver's copy and
zero the corresponding constant and depth when the HAL lists no
constant depths. Leave the caller's structure unchanged. This is
a model of the observed results. The probes read public surfaces
and caps and do not inspect SE's callback data.

#### Desktop format and the high bit

Use 56×24 video surfaces. At (x,y) write the low 16 bits of
8241h + 431h × x + 860h × y on the source and
7F0Ah + 861h × x + 1027h × y on the destination. Copy 48×16 from
(3,2) to (4,1) with DDBLT_ALPHASRC. On SE, BASE (RGB565) copies
all 768 pixels. ATIR3 (RGB555) copies the 312 pixels whose high bit
is set and leaves the other 456 alone. Starting at zero and updating
the hash with 65599 × hash + pixel across the whole destination in
row order gives 716FCEE0h on ATIR3. Repeat with the source constant
override as well. The pixel selection stays the same.

The format distinction matters for ordinary copies too. Stretch
22×10 to 16×10 at the same origins. BASE on both guests reports
F800h, 07E0h and 001Fh for RGB. SE's first three destination pixels
are 9B63h, A3C5h and A7F6h. With DDRAWISURF_HASPIXELFORMAT set on
both local surface records the driver on win98rw gave 1B63h, 23C5h
and 27F6h. Clearing that flag for the desktop format restores all
three pixels. Use the same comparison with ddpfDisplay as for
CanCreateSurface. Keep a distinct format for FourCC surfaces.

Both packages now match SE in 130 mixed tests each. These include
horizontal and vertical stretches, equal sizes, stored and override
source keys, SRCCOPY, an empty DDFX and the invalid effect size.
General alpha blending remains unadvertised in the HEL. Test the
[surface formats](#alpha-surfaces-and-textures) independently.

#### Alpha surfaces and textures

Use Rage Pro PCI in 86Box, full BASE with eBMMode 01 and inbox ATIR3
on separate installations. Start at 640×480×8 and switch to 16 bpp
with GDI. Use DDSCL_NORMAL. Compare the same probe and ATI files on
win98rw with W98RW_DDHAL=1 and on Windows 98 SE. Read the creation
status and, on success, the descriptor, location, pitch, Lock, Blt
and a second Lock for pixel readback.

**Old alpha flags.** With BASE request a 33×16 DDSCAPS_ALPHA surface
through IDirectDraw2 and IDirectDraw7. Use 1, 2, 4, 8 and 16 bits,
the old depth field or an explicit format on DD2 and a format with
or without a mask on DD7. Repeat in normal, hardware-only and
emulation-only mode with default, system and video memory. Each
interface gives 160 DDERR_INVALIDPARAMS and 20 DDERR_NODIRECTDRAWHW.
Emulation only checks for explicit video memory first. Previously
70 DD2 requests succeeded with the desktop RGB format.

In a second test request 32×16 in normal mode. Use DDSCAPS_ALPHA
alone, plain offscreen and texture, the latter two with and without
DDSCAPS_ALPHA. Use the default format, DDSD_ALPHABITDEPTH alone,
DDPF_ALPHA with and without DDSD_ALPHABITDEPTH, RGB555 and ARGB1555.
All 132 requests per interface containing either old alpha flag give
DDERR_INVALIDPARAMS. RGB with DDPF_ALPHAPIXELS remains valid. Together
the two tests match SE in 720 cases, up from 104 on #378.

**DDPF_ALPHA.** Set only the pixel format, omitting both old flags.
For each package repeat the three memory choices and three creation
modes at widths 32 and 33 with height 16. Test 1, 2, 4, 8, 16 and 32
bits with a zero or full mask. Both drivers list zero alpha surface
depths in GetCaps. Their CanCreateSurface replies distinguish them.

| Request for local video memory | BASE | ATIR3 |
| --- | --- | --- |
| Plain DDPF_ALPHA | HANDLED, DD_OK | NOTHANDLED |
| Texture DDPF_ALPHA | HANDLED, DDERR_UNSUPPORTED | HANDLED, DDERR_UNSUPPORTED |

BASE accepts plain offscreen alpha in default and video memory.
CreateSurface leaves allocation to DirectDraw. Use the mode's
dwOffscreenAlign for packed rows. For 33 pixels at 4 bits, 17 bytes
of samples take 24 bytes on the 8 bpp desktop and 32 on the 16 bpp
desktop. The respective alignments are 8 and 16. ATIR3 and the HEL
give DDERR_INVALIDPIXELFORMAT for plain alpha surfaces.

Both packages accept alpha-only textures in system memory, including
default placement after the driver declines. Preserve a zero mask.
Round system rows up to eight bytes. Hardware only gives
DDERR_NOTEXTUREHW for system memory. Requiring hardware placement
of an alpha texture gives DDERR_UNSUPPORTED on these drivers.

**Drawing.** Fill with 3Ah after writing 77777777h to the first DWORD.
BASE handles the plain video fill and leaves the sentinel unchanged
at 1, 2 and 4 bits. The system texture returns DDERR_UNSUPPORTED.
For a separate copy check write 12345678h at the source. Check GetDC,
Lock, Blt and BltFast. At 8, 16, 24 and 32 bits GetDC returns
DDERR_INVALIDPIXELFORMAT. BASE copies the plain video pixels. Both
copies on system alpha textures return DDERR_UNSUPPORTED and preserve
the sentinel.

At 1, 2 and 4 bits the 12 BASE plain video Blt cases return
DDERR_EXCEPTION without changing the destination. Return the error
directly. The SE run with BltFast stopped at the first 1-bit copy
before readback. Keep DDERR_UNSUPPORTED on win98rw for packed
BltFast and exclude this call from the paired results.

**RGB texture placement.** Repeat with the desktop format, RGB555
and ARGB1555 at widths 8, 16, 31, 32, 33, 64, 65 and 128. Single
unmanaged textures default to the advertised texture heap. At width
33 for RGB555, BASE returns pitch 66 and ATIR3 returns 80. A system
row takes 72 bytes on both. Use the driver's returned pitch and
release its allocation. These tests do not submit a hardware 3D scene.

#### Alpha flags and software stretching

Reuse the 24×24 [numbered surfaces](#sampling-from-video-memory)
with BASE. Reset the entire destination before each call and compare
its hash, the first row and column, the HRESULT and any writes outside
the rectangle. For square copies from 8×8 to 5×5 at (2,2) the HEL on
SE chose these source positions, relative to the top left.

| Flags in addition to WAIT | Columns | Rows |
| --- | --- | --- |
| None, system source | 1 2 4 6 7 | 1 2 4 5 7 |
| None, video source | 0 2 3 5 6 | 0 2 3 5 6 |
| KEYSRC | 0 2 3 5 6 | 0 2 3 5 6 |
| ALPHASRC or ALPHASRCCONSTOVERRIDE | 1 2 4 6 7 | 1 2 4 5 7 |
| Either of those with KEYSRC | 0 1 3 4 6 | 0 1 3 4 6 |
| DDFX with dwDDFX zero | 0 1 3 4 6 | 0 1 3 4 6 |

The last two cases use the leading edge on each axis without
reversing either. Repeat with 15 pairs of input and output sizes
from 2 to 15, using 14 flag combinations per pair including a
destination override. All 840 results at 8 bpp matched for the
four memory combinations. At 16 bpp the three combinations with a
system surface matched on all 630 calls. The driver takes the fourth.

For two video surfaces also try a stored destination key of FDh
and an inline override. At 8 bpp BASE has no DDCAPS_BLTSTRETCH.
SE rejects stretches with either destination key using
DDERR_NOSTRETCHHW, including when a source key is present. Equal
sizes still work. At 16 bpp the driver accepts both sizes. The
separate test matched on 330 calls including both depths.

#### Stretch effects

On Rage Pro PCI use BASE and the inbox ATIR3 package on separate
disks. Test both at 640×480×8 and 640×480×16. Call DirectDrawCreate
with NULL and with DDCREATE_EMULATIONONLY. Use IDirectDraw2 with
DDSCL_NORMAL. Compare the hardware and software results of GetCaps.
The [DDCAPS fields](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/ns-ddraw-ddcaps_dx5)
distinguish integer scaling from arbitrary scaling.

| Active side on SE | dwFXCaps | dwSSBFXCaps | dwSVBFXCaps | dwVSBFXCaps |
| --- | --- | --- | --- | --- |
| Driver at 8 bpp | 02AC0000h | 0 | 0 | 0 |
| Driver at 16 bpp | 02AF5420h | 0 | 0 | 0 |
| HEL at either depth | 0003FCE3h | 0003FCE3h | 0003FCE3h | 0003FCE3h |

The disabled hardware side returned four zeroes. On win98rw take
the three directional fields from the installed driver. These used
to retain 000154C0h from the HEL after the primary field was replaced.

For each session use system memory surfaces at 8, 16 and 32 bpp.
Write 1 + x + 12y into a 12×12 source and set the source key to 55
decimal. Clear a 40×40 destination to BBh before each Blt. Try the
original size, 2× and 3× enlargement and reduction on each axis,
mixed scaling and fractional changes to 7 or 17. At each of 20
sizes try all combinations of the stored key and DDBLT_DDFX with
DDBLTFX_ARITHSTRETCHY. Compare the HRESULT, first column and hash
of the whole destination, including its border.

Both drivers on SE gave the same 960 results. All 480 ordinary
copies succeeded. All 480 requests for arithmetic stretching returned
DDERR_NOSTRETCHHW (88760136h) and preserved the destination, even at
1:1. The advertised arithmetic stretch bit alone cannot predict
success. The same test on win98rw used to perform an ordinary copy
for these requests. It now matches SE on both packages.

The HEL now includes the four integer stretch and shrink flags,
giving 0003FCC0h in all four fields. The remaining difference is
23h. Leave the arithmetic and alpha bits out until supported. The
test does not establish the meaning of bit 2h.

Repeat with BASE, normal creation and the desktop pixel format.
Try all four system and video memory combinations. Initialize the
destination through Lock. All 320 arithmetic requests matched SE.
Of the 320 ordinary calls, 21 unkeyed reductions differed at 2b4b754.
Seven were video to system at each depth and seven were video to video
at 8 bpp. W98RW_DDHalCalls did not advance for those calls. It advanced
for all 40 ordinary video-to-video operations at 16 bpp, where all
results matched. At 8 bpp it advanced for the two equal-size copies.

Keep a second control that clears the destination with DDBLT_COLORFILL.
On SE all 640 results were identical to the Lock run. On win98rw
before the effect fix, five additional system-to-video results differed
after a fill. The next two tests separate completion of the preceding
fill from sampling of a video source.

#### Software copies after a hardware fill

On Rage Pro PCI with the full BASE package and eBMMode=01, create two
96×96 offscreen surfaces through IDirectDraw2 in normal mode. Set every
system memory pixel to 35h. Fill the video surface with BBh using
DDBLT_COLORFILL | DDBLT_WAIT, then copy the system surface over it with
Blt and DDBLT_WAIT. Lock the destination with DDLOCK_WAIT and count
pixels still equal to BBh. Repeat 96 times per depth and per case.

| Between fill and copy | Failed copies at 8 bpp, 2b4b754 | At 16 bpp |
| --- | ---: | ---: |
| No intervening call | 89 | 76 |
| Read GetBltStatus once, ignore the result | 77 | 60 |
| Poll DDGBS_ISBLTDONE until ready | 0 | 0 |
| Read-only Lock with DDLOCK_WAIT, then Unlock | 0 | 0 |

Windows 98 SE passed all 768 copies. It too returned
DDERR_WASSTILLDRAWING on the first poll. A successful fill can still
be writing pixels when the HEL starts the next copy. A Lock after
both operations cannot recover the overwritten pixels.

In a second run omit the intervening call and vary the copy flags
between DDBLT_WAIT, zero, DDBLT_DONOTWAIT and DDBLT_ASYNC. SE accepted
all 768 copies and returned the expected pixels. At 2b4b754 the
failures occurred with all four flags. Waiting for the hosted driver's
completion before CPU access passed all 1,536 copies across both tests
on win98rw. The count of first polls reporting busy varies with timing.

### Software stretch sampling

Use two OFFSCREENPLAIN | SYSTEMMEMORY surfaces, IDirectDraw2 and
DDSCL_NORMAL on the 640×480×8 BASE desktop. On Windows 98 SE both
normal creation and DDCREATE_EMULATIONONLY accept a single source
key. At 8, 16 and 32 bpp, with and without this key, the same
eight-pixel source row gave the same results in both modes. Widths
2 through 12 exposed different choices on win98rw at 5ff8f73 for
widths 2, 3, 5, 6 and 7 without a key, and 3 and 5 with a key.

To measure both axes in one Blt, use 64×64 RGB565 surfaces. Write
1000h + 64y + x to each source pixel. Set a source key of 7FFEh,
outside the written range. Use Blt with DDBLT_WAIT and optionally
DDBLT_KEYSRC and DDBLT_DDFX. Read the first output row and column
with Lock and subtract the source origin from the decoded coordinates.
The table shows zero-based indices at a DWORD-aligned destination.

| Request | Source columns | Source rows |
| --- | --- | --- |
| 6×6 to 4×4 | 0 2 4 5 | 0 2 3 5 |
| 8×8 to 5×5 | 1 2 4 6 7 | 1 2 4 5 7 |
| 8×8 to 5×5 with source key | 0 2 3 5 6 | 0 2 3 5 6 |
| 8×8 to 5×5 with both mirrors | 6 4 3 1 0 | 6 4 3 1 0 |
| 8×8 to 16×4 | each twice | 0 2 4 6 |
| 7×7 to 10×10 | 0 0 1 2 3 3 4 5 5 6 | 0 1 1 2 3 3 4 5 5 6 |

An integer model that fits these observations uses source length S,
destination length D and position i relative to the full destination.
Use floor((i × S + bias) / D). All divisions below round down.

- With either mirror, use bias zero on **both** axes. Replace i
  with D − 1 − i on each reversed axis.
- For enlargement, use S / 2 vertically. Horizontally use
  max(0, S / 2 − 1) for a plain copy and (S − 1) / 2 for a keyed copy.
- For keyed reduction, use (S / D / 2) × D + D / 2 on both axes.
- For plain reduction, use S − D / 2 − 1 vertically and on the first
  column, then S − D / 2 on later columns. If the width doubles
  exactly, use D / 2 for vertical reduction.
- At 16 bpp only, a plain stretch starting at an odd destination X
  repeats the first column and drops the last one. Use max(0, i − 1)
  for the horizontal position before applying the rule above.
  Equal and exactly doubled widths, keyed copies and mirrors do
  not have this shift. For example, 8 to 5 at X=3 reads 1 1 2 4 6.

On 86Box build 11669 (Rage Pro PCI), vary the two dimensions from
1 through 18. Compare squares, horizontal and vertical stretches in
isolation, and crosswise stretches (W×H to H×W). With the source at
(3,5), repeat the crosswise test at (2,4) and (3,4). The 5,184
row and column pairs matched SE, including the keyed and mirrored
variants. All 2,160 rows matched when moving the destination from
X=0 through 7 at 8, 16 and 32 bpp, with six even input widths from
6 through 16 and output widths 1 through 15. A separate comparison
of 96 longer rows included widths 513 to 259 and 511 to 1023 at
both even and odd X.

#### Sampling from video memory

On the same PCI installation create two 24×24 offscreen surfaces,
the source in video memory and the destination in system memory.
Write 1 + x + 16y to the first 15×15 source pixels. Clear the
destination to FDh before each Blt. For U and V from 1 through 15
copy U×U to V×V at (2,2), then U×V to V×U at (3,2). Run at 8 and
16 bpp with and without a source key of FEh. Read all 576 pixels
including those outside the destination rectangle.

SE uses the keyed sampling rule for a video source even without
a key. For example, 3×3 to 1×1 reads (1,1) and 3×3 to 4×4 reads
0 1 1 2 along both axes. A plain copy with exactly double width
keeps the D / 2 bias for vertical reduction. For example, 6×12 to
12×6 reads rows 0 2 4 6 8 10. This changes only the selected pixels.
The source key comparison still requires a key flag.

With this rule and the fill wait, both [mixed-memory tests](#stretch-effects)
match SE on all 640 calls each, including the 21 reductions above.
The 24×24 tests match on 897 of 900 square copies and 898 of 900
crosswise copies. The five differences are plain 8 bpp copies with
doubled width. For 1×1, 3×3 and 5×5 squares the SE results agree
with the last two columns left at FDh. For 2×4 to 4×2 and 4×8 to
8×4 SE changed four and eight pixels outside the rectangle. Keep
all writes inside the rectangle and fill it completely on win98rw.

#### Clipped stretches

On the same BASE desktop, put the source and destination origins at
(8,8). Number the source columns starting at one, then repeat with
numbered rows. Keep the other dimension at four pixels. Apply a
clip list with one rectangle, removing 0 to 3 pixels from either
end of the stretched axis. Test at 8, 16 and 32 bpp, with and without
a white source key and with and without a mirror on that axis.

The following integer model predicts which source pixels SE selects.
The coordinates below are relative to the requested rectangles.

1. For each visible rectangle project both edges onto the source.
   For original lengths S and D use `step = floor(65536 × S / D)`
   and `edge(i) = floor((i × step + 32768) / 65536)`. Keep the
   rounding of the step. At 11 → 6, clipping the first three pixels
   puts the new start at 5 even though 3 × 11 / 6 is 5.5.
2. If both edges round to the same position, use one source pixel
   there, clamping to the last pixel at the far edge. With a
   one-pixel clip moved across 4 → 8 the indices are 0 1 1 2 2 3 3 3.
3. For a mirror replace the projected interval [a,b) with
   [S − b,S − a). Apply the stretch rules above, including the
   reversal, to that interval and the visible destination. For
   example, at 5 → 11 with [1,9) visible the ordinary keyed copy
   reads 0 0 1 1 2 2 3 3. Its mirror reads 4 4 3 3 2 2 1 1.

On Rage Pro PCI, 1,140 mirrored rows and columns matched SE. Of
1,140 without mirrors, the only two differences were outside the
clip. At 8 bpp with no key, stretching 5 or 6 columns to 11 and
showing [1,9) also wrote columns 9 and 10 on SE. win98rw leaves
those columns untouched. All 816 single-pixel cases matched,
including reduction and both directions of enlargement.

DXTEST checks the entire result including the border and an actual
transparent pixel. Internal strips share the same projection for
each clip rectangle. For destinations above 65,535 pixels on
either axis win98rw retains the full-width calculation. That
extreme case has only been tested locally.

### Source key comparison at 32 bpp

Colour comparison can hide a correctly selected pixel. In a separate
test use 8, 16 and 32 bpp surfaces in that order, write the column
number as the pixel, and set the source key to 7Eh. For widths 1
through 12, stretch W×H to H×W with and without both mirrors and
with and without the key. Of 1,728 first rows, 114 differed from SE.
All differences occurred at 32 bpp with a key (60 without mirrors,
54 with mirrors). For example, when stretching 7 columns to 3, SE
left the destination at column 2 unchanged for source colour 06h.
A control with source colours starting at 1000h, white as the key
and a cleared destination matched in all 1,296 cases at 32 bpp
for widths and heights 1 through 18.

To isolate the comparison, fill a 40×4 source with the key value
and toggle bit x in column x for each stored bit. Clear the
destination to 55h before every operation. Read which columns
were copied. Test the original size, widths 80 and 61, height 7
and each mirror. Repeat with an override key, then with another
key. Use 0, 7Eh, 123456h, FFFFFFh and 3175BAh truncated to the
surface depth. Repeat in normal and emulation-only sessions.

In the 8, 16, 32 bpp sequence both systems compared all bits at
8 and 16 bpp. At 32 bpp the effective mask on SE was 00070006h,
versus 00FFFFFFh on win98rw. Starting another SE process with only
32 bpp surfaces gave 00FFFFFFh for the first four copies and
00070006h for the mirrors. The first override copy used 00FFFFFFh
again.

Keep DDRAW.DLL loaded and change the desktop depth on Rage Pro PCI
with BASE. Request 8, 16, 32, 24, 16 and 8 bpp at 640×480 in order.
Skip rejected modes. Open DirectDraw2 anew for each sequence of 16
source-keyed Blts. Always use 32 bpp system memory surfaces, 40×4
and 80×8, with the same bit test as above. Use a horizontal mirror
on the third call only, then repeat with a mirror on the first call
only. Try keys 0 and 123456h in each case. For the last sequence
alternate widths 40 and 80 with key 0 and no mirrors.

On SE all 80 copies gave 00FFFFFFh at 32 bpp and 0000FFFFh on
both visits to 16 bpp. At 8 bpp a mirror on the third call gave
00070006h after two 00FFFFFFh results. The next plain copy went
back to 00FFFFFFh for key 0 but kept 00070006h for 123456h.
Starting with a mirror gave 00070006h throughout. Alternating
widths without mirrors gave 00FFFFFFh throughout. Call history
matters even at a fixed desktop depth.

To isolate the key, test 0, 1, 2, 4, 6, 7, 8, 7Eh, FFh, 100h,
7FFFh, 8000h, FFFFh, 10000h, 1007Eh, 20000h, 40000h, 70006h,
80000h, 123456h and FFFFFFh. Use a fresh DirectDraw2 object per key
and sequence. Make five copies, clear the destination to 55h before
each one, and verify the value of every copied pixel as well as the
columns skipped. Use the offscreen system surfaces above.

- At 8 bpp start with two plain copies, mirror the third, then make
  two more plain copies. The first two gave 00FFFFFFh and the mirror
  gave 00070006h. The last two returned to 00FFFFFFh exactly when
  `(key & 0x70006) == key`. Starting with the mirror gave 00070006h
  on all five calls for every key.
- At 16 bpp the same sequences gave 0000FFFFh throughout. Instead,
  after the second ordinary copy, make one keyed horizontal mirror
  on **another pair** of 40×4 surfaces at 8 or 16 bpp with key 0.
  On the original pair the next three copies gave 0000FFFFh for
  keys up to FFFFh and 00FFFFFFh from 10000h up. If the extra
  pair was 32 bpp all five results stayed at 0000FFFFh. Moving the
  8 bpp mirror before the first copy gave 00FFFFFFh throughout.

Separate controls changed just the extra pair's key from 0 to 7Eh,
then just the original key from 123456h to 7Eh. Only the latter
changed the 16 bpp result after the second copy. A rule based on
whether the two keys are equal cannot explain this. Before the fix
win98rw used 00FFFFFFh for all 2,100 comparisons in the 21-key test.

#### Reproducing the comparison

The following model predicts the observed pixels for one source key
on two offscreen XRGB8888 system surfaces. It describes public API
results only. Run on Rage Pro PCI in 86Box with BASE and repeat on
the inbox ATIR3 driver. Match the test executable and the five
display driver files on each pair of guests.

1. Start with the desktop depth selected and no image. Creating
   an offscreen RGB system surface replaces the last image depth.
   Releasing it does not undo this. A mirror between two such
   surfaces sets both depths to the source depth, even with no key.
   A stretch or a source-keyed copy with overlapping input and output
   does the same. The two depths are shared across pairs.
2. Use 00FFFFFFh unless the last image was 32 bpp and the selected
   depth exceeds 8 bpp. In that case use the table below. A stretch
   or mirror uses this result immediately.
3. For a plain copy of the entire source, mask the key first. If this source
   already remembers that value, reuse its previous comparison mask.
   Otherwise remember the new value and mask. Blt, BltFast and an
   override key share this comparison. Partial copies, stretches and
   mirrors use the current mask and leave the remembered value alone.
   Locking the source, even read-only, or filling it
   invalidates it. Clearing the destination does not.

| Reported desktop | Mask when both conditions hold |
| --- | --- |
| 8 bpp indexed | 00070006h |
| 16 bpp BASE, RGB565 | 0000FFFFh |
| 16 bpp ATIR3, RGB555 | 00007FFFh |
| 32 bpp XRGB8888 | 00FFFFFFh |

The high colour values are the union of the desktop RGB masks.
The indexed value also has a simple numerical interpretation.
[BITMAPINFO](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/ns-wingdi-bitmapinfo)
can hold 16-bit palette indices. With indices 0 through 5, grouping
the first six into three little-endian DWORDs as for
[BI_BITFIELDS](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/ns-wingdi-bitmapinfoheader)
gives `00010000h | 00030002h | 00050004h = 00070006h`. This
coincidence does not establish how SE produces the value.

For a small control at 8 bpp with key zero, do a plain Blt, a mirror,
another plain Blt and a double-width stretch. Expect 00FFFFFFh,
00070006h, 00FFFFFFh and 00070006h. Lock the source read-only,
unlock and repeat the plain Blt. Expect 00070006h. Create and
release one 8 bpp surface. The stretch now uses 00FFFFFFh while the
plain copy still uses 00070006h. The [hosted HAL test](../TESTING.md)
also checks the individual pixel values and the exact key.

Keep both surfaces alive through ChangeDisplaySettings. In a normal
session a depth change selects the new desktop and clears the last
image depth. It preserves the source's remembered comparison. In
DDCREATE_EMULATIONONLY the selection and GetDisplayMode stay at
the original depth even though GetDeviceCaps on the screen DC
reports the new depth. Reopening DirectDraw picks up the new mode.
The 16 → 8 → 16 → 32 → 16 test on BASE matched SE for all 40
steps with and without creating an extra 8, 16 or 32 bpp surface
after each change. The 8 → 16 → 32 → 16 → 8 → 32 → 8 test on
ATIR3 matched for all 224 copies across both sessions and keys.
Use the regular ATIR3.VXD startup, which now includes the
[display node notification](vdd.md#display-devnode-notification).

Two further PCI controls compared the complete sequence of masks.
On BASE run 16 sequences of 24 calls for both keys, switching the
desktop from 8 to 16 to 32 and back to 8 bpp. Mix widths 20, 40,
61 and 80, height 7, both mirror directions, BltFast and override
keys. All 3,072 copies matched. For the second control, create
another pair at 8, 16 or 32 bpp before the original pair or after
its second copy. Try creation alone, setting the key, a fill and
the three copy operations (plain, double width and mirrored) with
and without a key. On 8 and 16 bpp desktops the four nine-call
sequences with both keys matched SE in all 3,888 comparisons per
driver.

#### Partial copies and overlap

Use 32 bpp offscreen system surfaces on the 8 bpp BASE desktop.
Fill the source with 1 and set its key to 0. Clear the destination
to 55h between calls. Write F for a copied pixel (mask 00FFFFFFh)
and M for an unchanged one (00070006h). In five calls make the
second a mirror. Start each sequence with a fresh DirectDraw2 object.

| First copy | Third copy | Fourth and fifth | SE result |
| --- | --- | --- | --- |
| Full | Full | Full | FMFFF |
| Full | Partial | Full | FMMFF |
| Partial | Either | Partial then full | FMMMM |

Remove a row or column at either end or use only the first 32×4
pixels. Vary the source dimensions between 40×4, 96×4, 33×4 and
40×8. The mirror can cover the full source or a subrectangle.

For a separate control copy 32 pixels one position to the right
on the same surface, with each source pixel holding a different
bit. Compare with a shift of 32 pixels so the two areas just touch.
On the first keyed copy SE uses 00070006h with overlap and
00FFFFFFh otherwise. Repeat with BltFast. Check a separate pair
after the copy to distinguish a change of selected format from
an effect confined to the overlapping pixels.

On Rage Pro PCI, compare hashes of the full 96×4 output and the
individual copied bits across two desktop depths, normal and
emulation-only creation, two keys, three prior call sequences,
three clip lists and five operations. The operations are plain,
double width, mirror and one-pixel shifts in either direction.
Before this change 48 clipped stretches, 24 overlapping copies
and six partial copies differed. All 360 now match SE.

### Stored keys after an error

Use two 8×2 offscreen surfaces. Write 31h through 38h in row zero
of the source and reset the destination row to 41h through 48h
before each call. Try Blt, BltFast and Blt with a one-off override.
Read back after each operation. Repeat with system surfaces at
8, 16 and 32 bpp in normal and emulation-only sessions, and with
8 bpp video surfaces in a normal BASE session.

On SE, set a single source key of 33h and then try 32h through 35h
with DDCKEY_COLORSPACE. The latter returned DDERR_NOCOLORKEYHW.
GetColorKey still returned 33h for both limits. Both stored-key
copies left the row at 31 32 43 34 35 36 37 38 in all seven cases.
After removing the key, another failed range request left no key.
For both source and destination, whenever GetColorKey returned
DDERR_NOCOLORKEY, a copy requiring that stored key returned
80070057h and left the destination unchanged (188 calls). A key
in DDBLTFX is a separate case. On this single-colour device both
source and destination overrides use the low value. The caller's
structure and the stored keys stay unchanged.

At creation time, set neither, either or both of DDSD_CKSRCBLT and
DDSD_CKDESTBLT on an 8×2 surface with no explicit pixel format.
Use 32h for the source and 43h for the destination. Repeat with
the high values one greater. SE accepts a single source colour
anywhere, a single destination colour in video memory, and both
single colours together in video memory. Other requested keys
return DDERR_NOCOLORKEYHW. Repeat normal creation in both memory
types, hardware-only in video and emulation-only in system memory.

### Blt and BltFast key combinations

Use the same two 8×2 surfaces at 8 bpp. Set neither, either or
both of the single keys above. Reset the destination row before
each call. Try all 16 combinations of KEYSRC, KEYDEST and their
OVERRIDE flags in Blt with inline values 35h and 46h. Try all
four flag combinations in BltFast. Use WAIT throughout. On SE,
BASE accepts a stored destination key only on a video surface.

* Blt checks an unsupported destination override first, returning
  DDERR_NOCOLORKEYHW even if the source key is missing. Otherwise
  a missing key or two forms of the same key give DDERR_INVALIDPARAMS.
* A destination key on a video surface is valid, but copying from
  system memory with it gives DDERR_NOCOLORKEYHW. Both calls leave
  all eight bytes unchanged on failure.
* With both flags, BltFast ignores stored keys. It makes an opaque
  copy when either surface is in system memory. Between video
  surfaces it returns E_NOTIMPL and leaves the row alone.

### Destination key palette ramp

Use two 256×2 video surfaces. For columns x from 0 through 255,
write x to the destination and 255 − x to the source. A single
changed column reveals the exact destination comparison. With no
destination key ever set on the source, Blt selected column zero.
Vary the two surfaces independently, keeping a source key of 34h
on the source and 78h on the destination for the last three rows.

| Source's DESTBLT | Destination's DESTBLT | Blt KEYDEST | BltFast DESTCOLORKEY | Blt KEYDESTOVERRIDE |
| --- | --- | --- | --- | --- |
| Never set | 43h | 00h | 43h | 46h |
| 66h | 44h | 66h | 44h | 46h |
| 67h | 45h | 67h | 45h | 46h |
| Cleared | 46h | 67h | 46h | 46h |
| Still clear | Cleared | 80070057h | 80070057h | 46h |

Passing null for DDBLTFX, supplying unused fields or requesting
SRCCOPY explicitly made no difference to KEYDEST. With both stored
keys requested and available, Blt changed 255 pixels, skipping
the one source match. These observations describe the public
operations on BASE. The tests do not expose SE's internal packet.

### Colour key comparison results

86Box build 11669, Rage Pro PCI, BASE, 640×480×8. Match the five
driver files and each probe executable by SHA-256. Compare the
return code and the full first row for each copy. The first two
counts in the middle column use win98rw at 4c076f2.

| Probe | Before | With key validation and HAL packet changes |
| --- | ---: | ---: |
| Stored keys after an error | 132/378 | 378/378 |
| Blt and BltFast flag combinations | 152/480 | 480/480 |
| Palette ramp, normal and hardware-only | | 70/70 |
| Creation with keys, including readback | | 32/32 |

The 480 calls include four placements in normal mode, video to
video in hardware-only mode and system to system in emulation-only
mode. All 24 setup rows and all four GetCaps samples matched.
These totals cover the named operations on this driver. The
[32-bit comparison](#source-key-comparison-at-32-bpp) in a longer
sequence is a separate test.

### Packed YUV overlays

86Box build 11669, Rage Pro PCI, 4 MiB, 640×480×8. Open DirectDraw
normally, query IDirectDraw2 and set DDSCL_NORMAL. Query GetCaps and
call GetFourCCCodes with a null array, one slot and 32 slots. On SE,
BASE lists IYUV, IF09, YVU9, YV12, YUY2 and UYVY, in that order.
The inbox ATIR3 lists IF09, YVU9, YV12, YUY2, UYVY and VBID. With one
slot SE returns one and copies the first code. win98rw lists the
same six codes in the same order (see
[planar YUV overlays](#planar-yuv-overlays)). The same count appears
in the hardware caps.

Ask for each of those seven codes and ZZZZ, 64×32, DDPF_FOURCC,
with dwYUVBitCount 12 for IYUV and YV12, 9 for IF09 and YVU9, 16
otherwise. Try OFFSCREENPLAIN and OVERLAY, each with no location,
VIDEOMEMORY and SYSTEMMEMORY. Repeat the seven video overlays at
68×32. For each success, compare GetSurfaceDesc with Lock, write
29h through 30h in the first eight bytes if the pitch permits, then
unlock and lock again for readback. Measure free bytes before,
during and after each request with GetAvailableVidMem.

All 14 packed YUY2 and UYVY results agree between BASE on SE and
win98rw. Each successful Lock preserved all eight bytes, reported
16 bits and returned the same pitch as the descriptor. Release
restored the free count.

| Request for either packed code | Result | Pitch | Bytes used |
| --- | --- | ---: | ---: |
| 64×32 offscreen, implicit or video | 10004040h surface caps | 128 | 4160 |
| 64×32 overlay, implicit or video | 10004080h surface caps | 128 | 4160 |
| 68×32 video overlay | 10004080h surface caps | 144 | 4672 |
| 64×32 system offscreen | DDERR_INVALIDPIXELFORMAT | | |
| 64×32 system overlay | DDERR_NOOVERLAYHW | | |

There are two important exceptions when interpreting a successful
offscreen request. With dwYUVBitCount **zero**, BASE on SE returned
pitch 64 for 64 packed pixels. ATIR3 on SE returned pitch **one**
even with 16 specified, and the reported free count remained 32
bytes lower after release. win98rw supplies 16 bits for these codes
and requires the allocation to cover two bytes per pixel on every row.

To isolate the ATIR3 case, request 128×64 explicit video offscreens
with dwYUVBitCount 16. On SE, GetSurfaceDesc gives pitch 1 at 8 bpp
and 256 at 16 bpp for both packed formats. A YUY2 overlay gives 256
at either depth. Observe the callbacks separately on win98rw. At
8 bpp CanCreateSurface accepts both offscreen formats (HANDLED,
DD_OK). CreateSurface returns NOTHANDLED without a pointer for
those surfaces. It supplies the overlay allocation. At 16 bpp it
supplies all three allocations.

If the driver explicitly accepts a plain packed surface and leaves
allocation to DirectDraw, allocate local video memory with the
mode's dwOffscreenAlign. Use pitch 256 at this width, including
the two cases where SE reports 1. Reject a supplied buffer with
short rows. Continue to require a driver allocation for the overlay.
For a readback check keep all three surfaces alive, write distinct
bytes at offset 255 of row 63 and lock each again before releasing.

For scanout, repeat on both 8 and 16 bpp desktops. Use a 128×64
video overlay on a primary, with eight vertical bars of 16 pixels.
Use these Y, U, V triples in order, storing each pair as Y U Y V or
U Y V Y according to the code.

    235 128 128     210  16 146     170 166  16     145  54  34
    106 202 222      81  90 240      41 240 110      16 128 128

Show the entire source in (32,48)–(416,240), then call
SetOverlayPosition(208,240). Compare the 384×192 rectangles in
86Box screenshots. Reading the primary alone misses the scaler.
All eight pairs of images (two formats × two depths × two positions)
matched outside the SE cursor at x=314…326, y=230…251. The bar
centres at both positions were EBEBEB, EBEC0B, 0CEDED, 0DEE0E,
ED0EEC, EE0E0D, 0F10EF and 101010 in RGB.

The surface gained DDSCAPS_VISIBLE (1000C080h). The driver caps
still reported maximum one, current zero. Hiding with a null
destination on SE returned 80070057h and left the position intact.
With the primary and null rectangles, DDOVER_HIDE succeeded, cleared
VISIBLE and GetOverlayPosition wrote (0,0) with 88760241h.

The remaining BASE codes need separate investigation. IYUV failed
even as an explicit video overlay (8876017Ch). IF09, YVU9 and YV12
passed overlay allocation and Lock on SE, with pitch 64 and a 4160
byte charge at 64×32. At width 68 the pitches were 96, 96 and 80
and the charges were 4672, 4672 and 5184 bytes. At 128×64, writing
the same bars as Y followed by V and U, subsampled 4×4 for the
9-bit formats and 2×2 for YV12, produced a distorted image for
YV12 and solid magenta for the other two on SE. Show, move and
hide all returned success. This test does not distinguish a layout
issue from a limitation of the emulated scaler. See
[planar YUV overlays](#planar-yuv-overlays) for how DirectDraw
treats these codes.

#### Planar YUV overlays

Windows 98 SE gives the driver's FourCC list unchanged, including a
code DirectDraw has no layout for (ATIR3's VBID), and lets the
driver's CanCreateSurface and CreateSurface decide (IYUV above). So
win98rw lists every code of a hosted driver, in its order, without
duplicates, and passes requests for any of them to the driver.

DirectDraw still checks what it can. For YUY2 and UYVY it stores
16 bits. For YV12 and IYUV it stores 12 and for YVU9 and IF09 9. It
takes the planar layout as a Y plane of the driver's pitch, then
two chroma planes at half the pitch and height (a quarter for the
9-bit codes; IF09 adds one bit per 4×4 block). The driver's block
must cover every plane. BASE's blocks above do: 4160 bytes at pitch
64 hold the 3072 of 64×32 YV12. A rectangle passed to Lock is in
the Y plane. The HEL does not fill or copy planar YUV or a code it
does not know. Without a driver buffer for an accepted offscreen
request, the runtime places all planes, for a known layout only.
For an unknown code the driver's buffer is taken as it is.

**Comparison.** The same probe as in the packed YUV test, 86Box build
11669, Rage Pro PCI, full BASE, 640×480 at 8 and 16 bpp (identical
results). win98rw lists IYUV, IF09, YVU9, YV12, YUY2 and UYVY; with one
slot it returns IYUV. For the eight codes (the six, VBID and ZZZZ),
64×32 offscreen and overlay surfaces with each location and the 68×32
video overlays, 58 of 60 rows match SE. IF09, YVU9 and YV12 overlays
get pitch 64 and use 4160 bytes; at width 68 pitch 96, 96 and 80 and
4672, 4672 and 5184 bytes; Lock agrees and the written bytes read back.
Offscreen requests for them give DDERR_INVALIDPIXELFORMAT, system
memory overlays DDERR_NOOVERLAYHW. IYUV fails in the driver with
DDERR_OUTOFVIDEOMEMORY when video memory is named. With no location
SE then reports DDERR_NOOVERLAYHW, as if system memory had been tried
next; win98rw now does the same. VBID, which BASE does not list, was
the difference left; the next section has its rule.

The regression test is the test HAL (W16DISP.DRV with W16THAL.DLL),
which lists a duplicate, an unknown code, two packed and two planar
codes, refuses YVU9 offscreen surfaces and allocates planar buffers
as BASE does; HALTEST prints "driver planar YUV: PASS".

#### FourCC codes that the driver does not list

Cloud 86Box, Rage Pro PCI, full BASE, 640×480 at 8 and 16 bpp. Ask for
64×32 surfaces of 36 codes: the seven above, ZZZZ, I420, YVYU, NV12, DXT1
to DXT5, zero and others. Take each as a plain surface, as an overlay,
as a texture and with no kind, with each location, on normal, hardware
only and emulation only objects, the first eight codes also with
dwYUVBitCount 0, 8, 12 and 16. Repeat for five codes with video memory
full and as flipping overlay chains.

Windows 98 SE's rule: the driver's list only answers GetFourCCCodes.
Any code asked for in video memory goes to CanCreateSurface and then to
CreateSurface.

- When the request names video memory, or the object is hardware only,
  the program gets the driver's error unchanged. BASE refuses most
  unlisted codes in CanCreateSurface with DDERR_INVALIDPIXELFORMAT. It
  accepts VBID there. Its CreateSurface makes the surface when
  dwYUVBitCount is 8 (pitch 64) and returns 80004001h otherwise. That
  number is both E_NOTIMPL and DDERR_UNSUPPORTED.
- When the request names no memory, SE tries system memory after any
  refusal of the driver and reports that second failure:
  DDERR_NOOVERLAYHW for an overlay or a chain of them, otherwise
  DDERR_INVALIDPIXELFORMAT. This also holds with video memory full.
- A surface with no kind is a plain surface here.

win98rw follows this rule. Every plain, kindless and overlay request
above gives SE's result at both depths, also with full memory and as
chains. The differences left:

- YUY2 and UYVY with a dwYUVBitCount other than 16: SE's plain surfaces
  can have pitch 64 for 64 pixels; win98rw keeps 128 (see
  [packed YUV](#packed-yuv-overlays)).
- Textures in video memory go to BASE on both systems, which makes VBID,
  YUY2 and UYVY. At 8 bpp BASE gives YUY2 and UYVY half the bytes that a
  row needs, and win98rw refuses such a buffer. Those in system memory
  have [their own rules](#fourcc-textures-in-system-memory).

The inbox ATIR3 lists VBID and accepts all its codes in CanCreateSurface.
For a plain VBID that is not 8 bits CreateSurface leaves the memory to
DirectDraw, and SE returns success with pitch 1: 32 bytes for the whole
surface. win98rw refuses such a surface, as it does every unknown layout
without a driver buffer. For a plain YV12 ATIR3 sets only the pitch, 64;
win98rw then places all three planes itself. An overlay request with full
video memory crashes ATIR3D32.DLL on both systems.

HALTEST checks the rule with the test HAL, which takes VBID with 8 bits
only and refuses ZZZZ, neither of them listed.

#### FourCC textures in system memory

Same machine and driver, 640×480×8, normal, hardware-only and
emulation-only objects. Create textures of YUY2, UYVY, DXT1 to DXT5 and
RGB565 with 21 sizes, 18 caps combinations, other flags and bit counts in
the format and memory of the program. Read GetSurfaceDesc, Lock and
the mip levels. Then copy each format to each of these and to 1555,
4444, 888, x888, 8888 and 8-bit with Blt and BltFast.

Seen on Windows 98 SE:

- All seven are made in system memory on normal and emulation-only
  objects. DXTn needs sides that are multiples of 4 (80070057h
  otherwise). Another flag beside DDPF_FOURCC gives
  DDERR_INVALIDPIXELFORMAT. A request without a location goes to
  the driver first: BASE makes YUY2 and UYVY itself and refuses DXTn.
- YUY2 and UYVY: flags 100Fh, pitch width × 2 rounded up to 8. DXTn:
  flags 81007h, no pitch, the linear size in blocks of 8 or 16 bytes.
- Blt from DXTn: 5- and 6-bit values are widened by repeating their high
  bits, c2 = (2a + b + 1) / 3, the middle of three colours (a + b) / 2,
  and results are cut down to the target's bits. The unused byte of
  x888 receives the alpha. A pixel of an enlarged copy is i × sn / dn, of
  a reduced one (2i + 1) × sn / (2dn). The colours of DXT2 and DXT4 are
  limited to the alpha.
- Refusals of a DXTn Blt: a colour key 80004001h, DDBLTFX_ARITHSTRETCHY
  88760136h, DDBLTFX_NOTEARING 80004001h, SRCAND 88760118h, a clip list
  with two pieces 80004001h.
- Fills 80004001h, GetDC 88760091h, SetPalette(NULL) without a palette
  8876023Ch for any format.
- Direct3D 7, RGB and MMX devices: EnumTextureFormats does not list them.
  SetTexture and DrawPrimitive return DD_OK, ValidateDevice 80070057h,
  nothing is drawn and EndScene returns 887602FBh.

win98rw gives the same creation results, descriptors, errors and pixels
of the DXT1 to DXT3 copies to RGB. The [differences kept on
purpose](../directx/ddraw.md#fourcc-textures-in-system-memory) are the
order of the DXT4 and DXT5 alpha steps, our own compressor and the
address of a locked rectangle. DXTEST and HALTEST check the rules,
D3DTEST the refused scene, `make check-ddraw` the codec.

#### Overlay colour keys

Use Rage Pro PCI with full BASE (eBMMode 01) and inbox ATIR3. Run
DirectDraw 2 in normal cooperative mode at 640×480×8, then at 16 bpp
after a desktop depth change. Both BASE and ATIR3 report dwCKeyCaps
0003A3D1h. Compare each package with the same files on Windows 98 SE.

**Stored keys.** Test a primary and the 128×64 overlay above in YUY2
and UYVY. On each, set both types of overlay key. Start with a null
key, then set 1Ch, request 1Ch…2Dh with DDCKEY_COLORSPACE and clear
again. For each SetColorKey call, read the same slot with GetColorKey.

- A single colour succeeds. Without DDCKEY_COLORSPACE the low value
  supplies both endpoints. Equal endpoints with the flag also work.
  Different endpoints in either order give DDERR_NOCOLORKEYHW and
  leave the single key intact. Both drivers list the YUV range flags.
  Those bits alone do not predict support for a stored range, even
  on the YUY2 and UYVY surfaces.
- GetColorKey for DDCKEY_SRCOVERLAY on the primary gives
  DDERR_INVALIDPARAMS and leaves the output untouched even when
  SetColorKey succeeds and GetSurfaceDesc reports the key. On the
  overlay a missing source key gives DDERR_NOCOLORKEY.
- A destination key on a plain offscreen surface in video memory
  gives DDERR_NOTAOVERLAYSURFACE. In system memory it gives
  DDERR_NOCOLORKEYHW. Hardware-only creation with explicit system
  memory fails for lack of video memory, except that a requested
  unsupported range fails first. A separate SE client stopped after
  setting and clearing a source overlay key on a plain video surface.
  Exclude that sequence from the paired results.

**Showing.** At each step call UpdateOverlay with DDOVER_SHOW alone,
each stored key and each override separately, both stored keys, both
overrides and each stored key combined with its own override. Record
GetOverlayPosition, GetCaps and the result of hiding with a primary.
SE rejects a missing stored key or conflicting flags on one side
with DDERR_INVALIDPARAMS. Explicit overrides work without a stored
key, even with different endpoints. The two packages together match
in 128 set/read pairs and 288 show/position/hide sequences, up from
248 matches in 416 on #381.

**Creation and readback.** Repeat with YUY2, the primary and plain
surfaces in video and system memory. Compare normal and hardware-only
creation, plus emulation-only system memory. Supply keys at creation
and after creation. Check 11h alone and 11h…23h at creation. After
creation include equal, ascending and descending endpoints and read
the descriptor after each call. The 70 creation and 184 readback
cases per package match SE.

**Destination pixels.** At 16 bpp write F81Fh in rows 48…143 and
07E0h in rows 144…239 of the primary behind the YUY2 bars. Compare
the 384×192 rectangle in the emulator output. In order, show without
a key, with F81Fh stored on the primary and with an explicit 07E0h
override. Hide after each call. Both packages show all bars, then
only the upper half, then only the lower half. Each frame differs
from SE in 110 pixels inside the cursor at x=314…326 and y=230…239.

On BASE the stored-key call used to succeed while both halves showed
the background. Copying the key into the local surface alone had the
same result. Passing the value as a destination override to the HAL
restored the upper half. Resolve each side in the callback data,
keeping the application's stored keys.

**Source pixels.** Retain the two background colours. Replace the
first two YUY2 stripes with triples (128,128,128) and (64,64,64).
Show without a key, with 00808080h stored on the source, then with
a source override of 00404040h. With the stored key the background
shows through the first stripe. With the override that stripe is
grey again. The second stripe stays green on both systems, including
with the override. This is a comparison of the displayed pixels.
It does not establish the scaler's internal comparison format.
All three 384×192 rectangles on both packages match SE outside the
same 110 cursor pixels.

#### Overlay mode changes

Use the same PCI installations with the normal cooperative level.
Create the primary and a 128×64 video overlay. Set the primary's
destination key to 1Ch and the overlay's source key to 2Fh. Show
using the destination key at (32,48). Switch the desktop through
8 → 16 → 8 bpp with ChangeDisplaySettings, keeping both surfaces
alive. Repeat from 16 bpp in the opposite order and with each of
YUY2 and UYVY. For both packages the eight sequences agree with SE.

| Call | Other depth | Back at the original depth, after Restore |
| --- | --- | --- |
| IsLost on either surface | DDERR_SURFACELOST | DD_OK |
| GetOverlayPosition | DDERR_SURFACELOST, (0,0) | DDERR_OVERLAYNOTVISIBLE, (0,0) |
| GetColorKey on either surface | DDERR_SURFACELOST, output untouched | DD_OK, original key |
| Lock on the overlay | DDERR_SURFACELOST | DD_OK, pitch 256 |
| Restore on either surface | DDERR_WRONGMODE | DD_OK |

At the other depth, moving, showing and hiding all give
DDERR_SURFACELOST. GetSurfaceDesc still returns the overlay format,
pitch and key. DDSCAPS_VISIBLE is clear. Returning to the original
depth alone leaves both surfaces lost. After restoring both, another
show with the stored key succeeds at (32,48).

Repeat with a primary, RGB offscreens in video and system memory,
YUY2 and UYVY video offscreens and a hidden YUY2 overlay. Set a
source Blt key on each. Read it, query a missing destination key and
try to change the source key before and after each Restore. The
system surface remains usable. Lost video surfaces reject key reads
and writes. On a live surface without DDSCAPS_OVERLAY a position
query gives DDERR_NOTAOVERLAYSURFACE and writes (0,0).

The two packed offscreens follow the same depth rule as the overlay.
Their own pixel format always uses 16 bits. Record the display depth
separately to avoid restoring at the wrong depth.

#### Overlay flipping chains

86Box Rage Pro PCI, 4 MiB. Compare Windows 98 SE and win98rw with
the same BASE or inbox ATIR3 files at 640×480, first 8 then 16 bpp.
Use IDirectDraw2 with DDSCL_NORMAL and a primary. Create a 64×32
YUY2 overlay in video memory. Repeat with FLIP, COMPLEX and
DDSD_BACKBUFFERCOUNT, first one back buffer then two. Try UYVY
the same way. Measure the change in GetAvailableVidMem for video
memory before creation, while live and after release.

| Back buffers | Bytes charged | Front bytes after successive Flip calls |
| --- | ---: | --- |
| 0 | 4160 | No flip |
| 1 | 8320 | 66h, 80h, 66h |
| 2 | 12480 | 66h, 44h, 80h, 66h |

GetAttachedSurface(BACKBUFFER) on the front gives the first back
buffer. For three surfaces, GetAttachedSurface(FLIP) on that buffer
gives the third. Only the front reports a back buffer count. Only
the first back carries BACKBUFFER. Lock each and fill all 32 rows
of 128 bytes with 80h, 66h and 44h respectively. Show at (32,48)
scaled to 192×96. Flip with a null target and DDFLIP_WAIT, read the
position and lock the front after each call. Stop one flip past a
complete rotation. Hide and release the surfaces.

Both packages agree across the two systems on all 24 creations,
56 flips and 24 free memory checks after release. The position
stays at (32,48). Asking BASE to create a separate overlay per
buffer gave DDERR_CURRENTLYNOTAVAIL. A single CreateSurface with
the attached surfaces in order accepts the chain. Both drivers can
return DDERR_WASSTILLDRAWING on the next Flip even with DDFLIP_WAIT.

Repeat with a null target before showing the overlay. Once visible,
request the last buffer explicitly for a three-surface chain, use a
null target, request the first back and make two more untargeted
calls. For a pair, start with a null target. Read all buffers after
each visible flip. A hidden chain rotates too. An explicit target
exchanges just that buffer with the front. Both packages match on
16 hidden flips, 80 visible flips and 120 back buffer readbacks.

For a scanout check at 16 bpp leave each frame on screen for
3.6 seconds. Start with three YUY2 buffers, then two UYVY buffers.
Capture the initial frame and one full rotation of each chain.
Compare the 192×96 rectangle at (32,48) in 86Box screenshots.
All 14 pairs across both drivers match pixel for pixel. The colour
at the centre cycles through 808080h, 418237h, 008400h, 808080h
for YUY2 and 808080h, 418237h, 808080h for UYVY.

For mode changes, use a 128×64 YUY2 overlay with two back buffers
and UYVY with one. Keep a reference to the first back. Show with
the stored destination key and flip once. Change the desktop depth
and repeat the loss and restore checks above. Flip while lost gives
DDERR_SURFACELOST. After returning to the original depth, restore
the front and check the back too. Show and flip again. All eight
cycles agree, including the failed Restore at the other depth.

### Primary flipping chains

Use Rage Pro PCI with the BASE defaults and, separately, the ATIR3
driver from SE. At 640×480, request exclusive fullscreen access at
the desktop depth. Create a PRIMARYSURFACE with FLIP, COMPLEX and
one or two back buffers. Subtract the free video memory after creation
from the value before. Both systems charge only for the backs.

| Driver | 8 bpp bytes per back | 16 bpp bytes per back |
| --- | ---: | ---: |
| BASE | 307264 | 614464 |
| ATIR3 | 307200 | 614400 |

On win98rw give the HAL one CreateSurface list with the desktop
address first. BASE handles the call and allocates each back with
64 extra bytes. ATIR3 returns NOTHANDLED, clears the addresses
and supplies the display pitch throughout. The runtime reserves
the rows in the linear heap. Both accept the Flip callback.

Repeat with automatic placement, explicit system or video memory
and normal, hardware-only and emulation-only creation. Force a
shortage with 13 backs at 8 bpp and six at 16 bpp. Only normal
creation with automatic placement falls back to a system chain on
shortage. Explicit video memory or hardware-only creation gives
OUTOFVIDEOMEMORY. Hardware-only creation also rejects explicit
system memory with that error. Emulation-only creation rejects
explicit video memory with NODIRECTDRAWHW. All 88 placement checks
agree with SE, including caps and free memory after Release.

Write bytes 34, 85 and 136 to the three pages. After a waiting
Flip with a null target, Lock reads 85, 136 and 34. GetGDISurface
finds the original desktop page at the front or in the first back
buffer. It returns NOTFOUND when that page is in the third slot.
FlipToGDISurface still swaps that page with the front, giving
34, 136 and 85. With two pages the first Flip gives 85 and 34.
The previous copy path gave 85 and 85 even though Flip succeeded.

Change to normal cooperation after flipping three pages. Both
surfaces queried (front and first back) remain valid and the two
allocations stay charged. Re-entering exclusive mode loses them
and returns the memory. Restore on the front charges both pages
again. Rewrite the markers, flip to the second back explicitly
and release the rotated chain. All four driver and depth pairs
match SE, including zero outstanding bytes.

At 16 bpp pause after each step. Compare the 88×48 rectangle
at (32,48) in 86Box screenshots. On each package the six front
bytes are 34, 85, 34, 136, 85 and 34. All 50,688 pixels in the
twelve comparisons agree. A screen DC keeps reading the original
page throughout. With an explicit SetDisplayMode at each depth,
the locked bytes and GDI page lookup match at all 48 checkpoints.
Before the GDI correction, GetPixel differed even before the first
Flip. With the [pixel colour rules](#gdi-pixel-colours) below all 48
screen DC readings also match. The marker is the repeated byte 34.

| Mode | SE and current win98rw COLORREF | win98rw at #390 |
| --- | --- | --- |
| 8 bpp, both drivers | 003F9FBFh | 0000CC00h |
| 16 bpp, BASE | 00184828h | 00104420h |
| 16 bpp, ATIR3 | 00189048h | 00108B41h |

### GDI pixel colours

On Rage Pro PCI, use the BASE defaults and then the ATIR3 driver
from SE. Start at 640×480×8 and change the desktop to 16 bpp. On
each system try a plain exclusive DirectDraw primary without backs.
Lock and write 256 consecutive pixels in row 64 starting at x=32.
Unlock, then call GetPixel on the screen DC. Repeat the GDI checks
on a fresh desktop without loading DirectDraw.

At 8 bpp write the indices 0 to 255 and compare each result with
GetSystemPaletteEntries. Every read gives the corresponding entry.
The two systems used to agree only on indices 0–9 and 246–255.
For the intervening entries on SE take n = index − 9. In order
of increasing index, red cycles fastest, then green and then blue.
Each level is 63 plus 32 times the corresponding base-seven digit
of n, starting at the least significant digit for red. Index 34
gives RGB(191,159,63). Applications can replace these colours by
realizing their own palettes.

At 16 bpp BASE uses RGB565 and ATIR3 uses RGB555. Write each
possible level of one channel at a time and mixed values. For an
encoded channel x, let the step be 8 for five bits and 4 for six
bits. GetPixel returns zero for zero, 255 for the maximum and
(x + 1) × step in between. The 512 indexed and 512 high-colour
readings across the two packages all agree with SE.

Without DirectDraw, set grey levels 0–255 on the 16-bit screen and
a compatible bitmap. Compare the return from SetPixel, the subsequent
GetPixel and GetNearestColor. All three agree. Subtract half a step
from the input, clamp at zero and divide by the step, rounding down,
to get the stored channel. The first nonzero inputs are 12 and 6.
The same conversion holds in RGB555 and RGB565 DIB sections on both
desktop depths.

BitBlt has separate rules. Copy between a 16-bit DIB and a 32-bit
BI_RGB DIB in both directions and inspect the destination bytes.
Narrowing drops the low bits. Widening fills the extra positions
with copies of the lowest source bit. For example, the five-bit
value 1 becomes 15 on a copy and 16 through GetPixel.

For each driver repeat on both desktop depths and both 16-bit
formats. All 2,048 samples match for both directions of the copy
and for the stored SetPixel words. A separate FillRect column used
to differ in 1,256 positions. Comparing the stored words isolates
this from GetPixel. See [solid brushes](#solid-brushes-at-16-bpp).

### System and halftone palettes

Use the same two Rage Pro PCI installations. Without DirectDraw,
switch the desktop from 8 to 16 bpp and back. Query the screen DC
and a compatible DC before and after selecting a 1-bit bitmap, a
screen-compatible colour bitmap and 8, 16 and 32 bpp DIB sections.
For each DC, read 256 entries with GetSystemPaletteEntries. Compare
the handle from CreateHalftonePalette with GetStockObject(DEFAULT_PALETTE)
and read its entries with GetPaletteEntries.

| DC | GetSystemPaletteEntries | CreateHalftonePalette |
| --- | --- | --- |
| Screen or device bitmap at 8 bpp | Current system colours | New 256-colour halftone palette |
| Screen or colour device bitmap at 16 bpp | Halftone colours | Stock 20-colour palette |
| Fresh compatible DC or 1-bit device bitmap at 16 bpp | RGB(252,252,252) throughout | Stock 20-colour palette |
| DIB section at either desktop depth | Halftone colours | Stock 20-colour palette |
| NULL | No entries | New 256-colour halftone palette |

The full halftone table starts and ends with the ten static colours
from each end of the system palette. Entries 10–28 and 233–245
include greys and UI colours. Entries 29–232 select 204 colours
from a six-level RGB cube in a specific order. Only entries 10–245
have PC_NOCOLLAPSE. The indexed system table and stock palette have
zero flags. To check the RGB order, start a DWORD at zero and for
each entry multiply by 31 and XOR with its COLORREF. The initial
indexed, full halftone and stock tables give B87F1D87h, B764606Bh
and 3C0E671Bh respectively.

With a valid DC and no output buffer, GetSystemPaletteEntries
returns 20 even for a request starting at 15 with length 3.
Starting at 254 with space for eight entries returns two. Starting
at 256 returns zero. The monochrome case on a 16-bit desktop
returns the same grey independently of the index, including eight
and one entries for those two requests. win98rw caps a single
monochrome read at 256 entries. Both drivers match SE on all 68
lines of this comparison, including flags and partial reads. A
second run comparing every entry on the screen DC also agrees,
including the 236 previously different system colours at 16 bpp.

### Solid brushes at 16 bpp

On the two PCI installations, start at 8 bpp and create top-down
8×8 RGB555 and RGB565 DIB sections. Select each into a compatible
DC. Use FillRect with a solid brush and inspect the words in memory.
For i from 0 to 255 take red = i, green = 89i + 23 and blue = 27i + 71,
keeping the low eight bits of each. Each channel covers every level.
For RGB(133,134,135) also try PATCOPY and PATINVERT, starting the
latter with 52A5h in each pixel. Use SetBrushOrgEx with (k,3k) for
k from 0 to 3. Both driver packages give the same results.

Each 8×8 block repeats a 4×4 tile. Subtract the brush origin from
the destination coordinates and take both modulo four. The rows of
thresholds for five-bit channels are

```
0 6 1 7
4 2 5 3
1 7 0 6
5 3 4 2
```

For six-bit green halve each threshold, rounding down. Use a step
of 8 for five bits and 4 for six. If SetPixel would store black,
the whole brush is black. Otherwise handle each channel separately.
Input 255 gives the maximum. Below one step, use 1 only if the
input exceeds the threshold, else 0. From one step up to but
excluding two steps use 1 throughout. For larger inputs subtract
the threshold and one, then divide by the step, rounding down.
For example, RGB(133,133,133) alternates 4210h and 3DEFh in the
first row on RGB555. Apply the raster operation to the chosen word.

Check the low end separately with all combinations of red and green
from 0 to 15 and blue from 0 to 18 in steps of three. At 16 bpp
also compare GetPixel across the screen, a compatible colour bitmap
and both DIB formats for 22 colours. On BASE the screen and compatible
bitmap follow the RGB565 DIB. On ATIR3 both follow RGB555.

### Brushes in shapes and source blits

On each Rage Pro PCI installation at 8 bpp, select a top-down
16×16 RGB555 DIB into a compatible DC. Repeat with RGB565. Fill the
words with 52A5h and select NULL_PEN. Use a solid RGB(133,134,135)
brush at origins (0,0) and (1,3), then RGB(200,104,48) at (0,0).
For each of the 16 SetROP2 values reset the bitmap and draw a
rectangle, ellipse, four-point polygon or rounded rectangle with
corners 6×6. The bounds run from (1,1) to (15,15). Check the
central 4×4 words starting at (6,6) independently of a hash of
all 256 words. For the hash start at zero, multiply by 31 and XOR
the next word in row order, keeping the low 32 bits.

Use the [same brush tile](#solid-brushes-at-16-bpp) as FillRect.
Select its word at the destination coordinate relative to the brush
origin, then apply the binary operation with the destination word.
All 384 interiors per driver now agree with SE, up from 96. With
the [rounded outlines](#ellipse-and-rounded-rectangle-outlines)
the whole bitmap now matches in all 384 cases as well, including
the 90 cases each for Ellipse and RoundRect that differed at the
boundary.

For BitBlt, start the source at (1,1) and the destination at (2,2).
Use the same format for both DIBs. For source index i use FFFFh at
multiples of three and 7AF1h + 31i elsewhere. Fill the 12×12
destination from 12×12 and then use StretchBlt from 6×6. Compare
MERGECOPY, PATPAINT, 00CA0749h, 00B8074Ah and SRCCOPY. Apply the
ternary operation to the brush word at the destination, the sampled
source and the original destination. All 60 cases per driver now
agree, including the whole bitmap.

Bit 15 of an RGB555 source survives unscaled operations and the
ordinary SRCCOPY stretch. In the other tested stretch operations,
including SRCCOPY in HALFTONE mode, clear that bit on the sampled
source before applying the raster operation. Keep all 16 bits for
RGB565. For example, stretching FFFFh with PATPAINT on a zero
destination sets bit 15 on RGB555, even though the brush uses
only the low 15 bits. A change of one pixel can use a plain copy
as described below.

A second comparison also covers NOTSRCCOPY, SRCAND, SRCPAINT,
SRCINVERT, SRCERASE, NOTSRCERASE and MERGEPAINT with alternating
high bits. Both packages now agree with SE in all 336 cases.
This includes the 96 former differences at 12×12 to 6×6 and 8×8
to 12×12, plus unscaled operations and 2× expansion on either or
both axes.

### StretchBlt sampling at 16 bpp

Use two separate 16×16 DIB sections of the same format on each
Rage Pro PCI installation. On a zero destination, compare SRCCOPY
and SRCINVERT with the source word 8000h + 16y + x. Read the low
nibbles of each destination diagonal word to identify both sampled
coordinates. Check bit 15 and the hash of the complete destination
independently. Compare both orientations, RGB555 and RGB565,
even and odd origins, BLACKONWHITE and COLORONCOLOR. A second
sweep covers all source and destination side lengths from 1 to 16
on RGB565. Use rectangular transfers as well to separate X from Y.

When both dimensions change by at most one pixel, copy the common
extent and repeat or drop the last column or row as needed. Keep
the spare bit of RGB555 even for SRCINVERT. When either dimension
changes by more, apply the following rule on **both** axes.

For a source length S, destination length D and zero-based output
coordinate i relative to the original destination, the observed
source index is floor((i × S + bias) / D). Use zero bias when
S equals D. All divisions in the table round down.

| Direction | X bias | Y bias |
| --- | --- | --- |
| Expansion | max(0, S/2 − 1) | S/2 |
| Reduction | min(S−1, S − D/2) | S − D/2 − 1 |

At 8 to 12 the columns are 001223445667 and the rows 011233455677.
For a reduction, the index ends a group starting one past the
previous index, or at zero for the first output. For SRCINVERT in
BLACKONWHITE, combine all source words in that group by bitwise
AND before applying XOR to the destination. WHITEONBLACK uses OR.
In two dimensions use the product of the two groups. An unchanged
or expanding axis contributes one source coordinate. COLORONCOLOR
and HALFTONE take the endpoint. Clip the output after computing
its position relative to the whole rectangle. In particular, keep
the beginning of the first visible group when clipping.

SRCCOPY outside HALFTONE samples endpoints in all three modes.
It uses the Y rounding rule for the original first column during
horizontal reduction. When the first visible destination X is odd,
it emits its first visible word twice, dropping the last sample.
For 12 to 8 at source X zero with no clipping, destination X zero
gives 024578AB and destination X one gives 0024578A. A left clip
keeps the phase of the original columns and the parity of the
first visible column controls the repeated word.

These observations cover positive extents between separate DIBs.
See [mirroring](#mirrored-stretchblt-at-16-bpp) for negative extents.
See [StretchDIBits](#stretchdibits-at-16-bpp) for raw sources.
For 16-bit conversions see [RGB555 and RGB565](#converting-rgb555-and-rgb565).

### StretchBlt within one bitmap

On both Rage Pro PCI installations at 8 bpp use two identical
32×32 top-down DIBs, first RGB555 and then RGB565. Initialise
the word at (x,y) to 8000h + 32y + x. Use the destination DC as
the source and repeat with the second DC as a control. Test
BLACKONWHITE and COLORONCOLOR with SRCCOPY and SRCINVERT.
Compare the destination diagonal and the whole bitmap hash
after each call. Include disjoint rectangles as well as overlaps
in both directions. Keep a copy without scaling as a control.

On SE, 96 of 288 pairs differ between these two arrangements.
For a stretch within one bitmap, SRCCOPY uses the same sampling
as the other raster operations. In particular, BLACKONWHITE
reduces a 12×12 area to 6×6 by AND over 2×2 groups even when the
destination starts at (16,16). For a source at (0,0), RGB555 gives
0000h in the first output word. A separate source gives 8021h.
There is no odd-X repeat within the bitmap.

A size change greater than one pixel along either axis reads the
initial contents for the entire call. For smaller changes, SE
copies the common rectangle first. When growing, copy the last
source column to the extra column, then the last source row to
the extra row, then the lower right pixel to the corner. Each
step reads the result of the preceding steps. For example, grow
7×7 at (5,5) to 8×8 at (5,4) with SRCINVERT. The last column
above the corner, the last row to its left and the corner itself
give 0027h, 0000h and 816Ch. The order holds in both formats.

When the clip excludes an interior rectangle, the remaining
pieces of a single copy must share the same source contents.
This also applies to BitBlt at the original size. win98rw saves
the in-bounds source rectangle for an overlapping stretch or a
copy with a split clip. Disjoint transfers and single-rectangle
unscaled copies can use the bitmap directly.

Keep partially missing sources separate. In a sweep with 17 source
positions, four size pairs and two stretch modes, the two SE
installations gave different whole hashes for 82 of 136 calls
within a bitmap. For these calls win98rw leaves a destination
pixel unchanged when its required source group extends outside
the bitmap. Compare all fully backed groups and the untouched
background with SE. Test the missing groups against the win98rw
rule separately.

#### The same at 8 and 24 bits

SE stretches a surface of 8 or 24 bits onto itself by the same rule, on the
screen and in bitmaps ([#693](https://github.com/Ultrarr/win98rw/pull/693), [times and counts](../testing/gd5429.md#the-screen-onto-itself)):
the same sampled columns and rows, mirrored ones too, AND over a group in BLACKONWHITE,
OR in WHITEONBLACK, the source as it was before the call. A change
of at most one pixel in size is an unscaled copy as above.

At 8 bits AND and OR work on the palette indexes. What becomes of the result
depends on the surface:

- **One DIB section** with its own table keeps the index.
- **The screen and bitmaps like it** keep an index only if the DC's selected palette has
  an entry there. Others become 0. With the default palette 0 to 9 and
  246 to 255 stay.
- **Two DCs, the destination with the default palette** and the source with another
  one: the source's colour is looked up, the nearest of the default colours is taken.

This comes after AND and OR and before the raster operation. Copies
without scaling keep every index. The 0 is that of the default palette:
with another one it is [the slot of its first entry](#between-two-surfaces-at-8-24-and-32-bits).

#### Between two surfaces at 8, 24 and 32 bits

Measured on SE in QEMU with random stretches of noise
([#699](https://github.com/Ultrarr/win98rw/pull/699),
[counts and times](../testing/gd5429.md#pictures-stretched-onto-the-screen)).
The [columns and rows](#stretchblt-sampling-at-16-bpp) are those of 16 bits,
between surfaces of any two depths, from 4-bit DIBs and raw 1-bit DIBs too,
and at 32 bits [within one bitmap](#stretchblt-within-one-bitmap). What depends on the depth:

- **SRCCOPY that takes endpoints** (with the rows' rule for the first column of a
  reduction) needs one format on both sides, or 8 bits onto 16, no mirroring and
  a mode other than HALFTONE. At 24 bits the mode must be COLORONCOLOR: BLACKONWHITE and
  WHITEONBLACK join groups in SRCCOPY too. From 8 to 8 bits every
  raster operation takes this path, so none joins groups.
- **The word emitted twice at odd X** is seen with 16-bit destinations only.
- **A DIB on one side**, a section or raw, and the screen or a compatible bitmap on the
  other: a change of one pixel is a stretch like others, not a copy with a repeated
  edge. Endpoints are taken only when all four extents are positive. Negative
  extents include their starting pixel at equal sizes too.
- **Colour tables** (4 and 8 bits): groups are joined on the indexes, the result is
  converted.
- **8-bit screen and bitmaps like it**, where groups can be joined (mirrored, HALFTONE, onto
  itself): an index without an entry in the DC's palette becomes that of the palette's
  first entry, which is 0 for the default palette.

Not copied:

- the fourth byte at 32 bits, which SE fills with colours and nobody sees (0 here);
- a raw DIB with mirrored rows whose rectangle reaches a row beyond the bitmap, where SE
  reads outside it;
- at 24 bits, wrong pixels of SE at the left or right edge of unscaled copies with
  NOTSRCCOPY, SRCAND, SRCPAINT and 00B8074Ah;
- with the Cirrus driver, a single column or row that StretchDIBits draws for a
  destination that is clipped away. ATI BASE draws none.

### Mirrored StretchBlt at 16 bpp

Use 32×32 DIBs of the same format on both Rage Pro PCI
installations. Test all sixteen sign combinations of the source
and destination widths and heights. Start with positive sizes and
add the magnitude of each negative dimension to its input origin.
For a source at (3,3), destination at (4,4) or (5,4) and a source
word of 8000h + 32y + x, compare the first changed pixel, the
sampled coordinates across the first row and down the first column,
and the hash of the whole destination. Initialise it to 1000h and
use COLORONCOLOR with SRCCOPY and SRCINVERT. Try RGB555 and RGB565
for 8×8 to 8×8 and 12×12, 12×12 to 6×6, 12×8 to 8×12 and 7×8 to 8×7.

If both signed dimensions match, use the ordinary BitBlt bounds.
For each negative extent the lower bound is the origin plus the
signed extent. Otherwise add one to each such lower bound so
that the starting pixel is included.
For example, a source at X = 11 of width −8 transferred to a
positive width of 8 reads columns 11 through 4. For a destination
width of −8 with both heights equal, the same source contributes
columns 3 through 10 in ascending order. When both widths are
negative but their magnitudes differ, shift both origins.

Reflect only the axes where the signs differ. A reflection on
either axis disables both the one-pixel shortcut and the packed
SRCCOPY path, even when the sizes have equal magnitudes. Apply
the [stretch rounding rules](#stretchblt-sampling-at-16-bpp)
with these changes.

- For X, replace each sampled source column x by S−1−x. When
  combining a group its reflected endpoint is the leftmost word.
- For Y, replace the destination row i by D−1−i before sampling.
  Measure each clipped piece from the full destination.
- Take only the colour bits of RGB555. When source and destination
  overlap, read the original source throughout the reflection.

The coordinate probe now matches SE on all 640 calls per driver,
up from 64 at #399. Of these, 480 are reflections. The other 160
include 96 stretches with negative sizes but no reflection.

Two further sweeps each cover 6,144 whole destination hashes per
driver. Use all four stretch modes, both raster operations, both
formats and all signs. Repeat within one bitmap and between two.
Use a top-down destination without clipping, then a bottom-up
destination with the rectangle (7,6) to (10,9) excluded. Start
at (3,3) and (5,4). Hash in logical row order from zero, replacing
the 32-bit hash h with (31 × h) XOR the next word.

1. Initialise both bitmaps with the coordinate pattern above.
   Use the same orientation, the five size pairs above and
   11×13 to 8×7.
2. Set each word to 71A3h XOR the low word of (32y + x) × 7213.
   Reverse the orientation of the separate source. Use 1×9 to 7×4,
   14×5 to 1×8, 12×9 to 7×1, 13×7 to 10×13, 8×6 to 9×7 and
   11×13 to 8×7. For the last three pairs on the top-down
   destination start the output at (−2,−1).

All 12,288 hashes match SE on BASE and ATIR3. These tests use
fully backed sources. For a reflected group that runs past the
bitmap edge, win98rw leaves the destination word unchanged.

### StretchDIBits at 16 bpp

Use the two Rage Pro PCI drivers at 640×480×8. Pass the raw words
of a 32×32 RGB555 or RGB565 DIB to StretchDIBits with DIB_RGB_COLORS.
Select a DIB of the same format into the destination DC. Check the
signed scan count and hash the whole destination in logical row
order as in the [mirror tests](#mirrored-stretchblt-at-16-bpp).

On Windows 98 SE the source Y counts from the bottom for **both**
storage orders. For a signed source height H the logical top is
bitmap height − Y − H before correcting negative extents. For
example, Y = 3 and H = 8 in a top-down source start at logical
row 21. Y = 21 and H = 8 in a bottom-up source start at row 3.
The function returns H, including its sign. Apply the one-pixel
origin correction to every negative extent, even when both signed
sizes match.

For positive SRCCOPY outside HALFTONE, a size change of just one
pixel already uses the [packed sampler](#stretchblt-sampling-at-16-bpp).
With an even destination X, stretching 7×8 to 8×7 selects relative
columns 0,1,2,2,3,4,5,6 and rows 0,1,2,4,5,6,7. SRCINVERT repeats
the last column and drops the last row. A reflection uses the
ordinary raster sampler on both axes.

To reproduce the separate-buffer checks, start with the five
mirror sizes and COLORONCOLOR. Use a top-down destination at (4,4)
and both source orientations with the Y values above, adjusted
for height. Then run both six-size mirror sweeps with separate
input in each storage order. Give both orientations the same
logical source at (3,3). On each driver the coordinate checks and
the two sweeps now match SE in all 12,928 cases, up from 36 at #400.

For another 6,144 cases, use the second sweep's word pattern and
initialise the destination to 52A5h. For k from 0 through 15 use
width 2 + k and height 2 + ((3k + 5) mod 16). Alternate source
coordinates (3,5) and (0,0). Place the destination at (4,4) for
top-down and (5,4) for bottom-up, with matching input orientation.
Vary each size by −1, 0 and +1 independently. Repeat the three
height increases clipped to (6,5) through (18,21) exclusive.

#### Reading the selected DIB

Pass the destination's own bits as input and compare with a
separate copy of the same initial words. On SE, 406 of 3,072
pairs differ in the first six-size sweep with matching storage
orders. All 2,304 reflected pairs agree. Reflections and stretches
through the ordinary raster sampler read the original words.

For a row copy or packed stretch, later reads can see earlier
writes. A model that matches both drivers reads aligned horizontal
pairs before writing either word and walks rows from top to bottom
within each clip rectangle. Visit rectangles on the same band from
left to right. For positive unscaled and positive packed copies
visit lower bands first. For other unscaled and one-pixel edge
copies start with lower bands if the destination starts below the
source. For packed copies with negative extents start at the top.
The shared-buffer check in win98rw requires the same first row,
pitch and dimensions. Offset views remain untested.

Repeat with the second word pattern, source (5,5) and destinations
(5,5), (7,5), (7,6), (6,7), (4,3) and (2,6). Add 7×7 to 8×8 and
8×7 to 7×8 to the first six sizes. Use COLORONCOLOR and HALFTONE,
both raster operations and all four sign combinations without
reflection. Exclude (7,6) to (10,9) on the bottom-up destination
only, then on the top-down destination only. In each run 1,372
of 3,072 pairs differ on SE.

In total, all 37,504 calls per driver agree with SE. A separate
RGB565 check also matches 624 rows of 15 sampled coordinates
for SRCCOPY using the first six sizes with positive extents or
both widths negative.

### Converting RGB555 and RGB565

On each Rage Pro PCI driver at 640×480×8, use separate 16-bit
DIBs of opposite formats. Use BI_RGB for RGB555 and BI_BITFIELDS
with masks F800h, 07E0h and 001Fh for RGB565. Inspect the stored
words directly. [GetPixel](#gdi-pixel-colours) has its own rounding.

- From RGB565 to RGB555, drop the lowest green bit, shift red and
  the remaining green bits down one place and leave blue alone.
- From RGB555 to RGB565, discard the spare bit and shift red and
  green up one place. On ordinary copies the lowest green bit is
  zero. On raster stretches copy the previous lowest green bit
  into that position. Apply the raster operation after conversion.

For example, FFFFh in RGB555 becomes FFDFh on a copy and FFFFh
on a stretch. FC20h becomes F840h and F860h respectively. The
reverse conversion gives 7E00h for an RGB565 input of FC20h.

For unscaled transfers, put all 65,536 words in ascending order
in a 256×256 source. Initialise the destination to 52A5h. Use
BitBlt, StretchBlt and StretchDIBits in COLORONCOLOR, with SRCCOPY
and SRCINVERT. Repeat in both directions and both row orders.
Hash each destination row independently with the [mirror test](#mirrored-stretchblt-at-16-bpp)
hash. Each driver now matches all 6,144 reference rows, up from
4,608 at #403. All previous discrepancies were on widening.

For scaling, repeat the first six-size mirror sweep with the
second sweep's word pattern. Use the same storage order for both
images. Replace the same-bitmap cases with StretchDIBits using
the same logical source rectangle. On SE the conversion always
disables the packed SRCCOPY sampler. A change of at most one
pixel per axis without reflection still copies the edges and
leaves the extra green bit clear. This includes positive SRCCOPY
from raw bits. A reflection uses raster sampling even at equal
magnitudes. All 6,144 destination hashes now match per driver,
up from 72 at #403.

### Scaling between 16-bit and true-colour DIBs

Use the [RGB555 and RGB565 sweep](#converting-rgb555-and-rgb565)
on both Rage Pro PCI installations at 640×480×8. Select one
16-bit DIB and one 24-bit or 32-bit BI_RGB DIB. Test each direction.
Check the destination in memory, including the fourth byte at
32 bpp. This avoids rounding through GetPixel.

Windows 98 SE uses the raster sampler for stretches between depths.
Widening a colour channel fills the new positions with the original
low bit. Narrowing keeps the high bits. For a copy without scaling
between RGB555 and 32-bit RGB, bit 15 of the 16-bit word corresponds
to bit 24 of the 32-bit pixel. The same rule applies to the one-pixel
edge copies. A raster stretch into RGB555 clears the spare bit on
the converted source before the raster operation.

For a raster stretch from 16 to 32 bpp, the high byte follows the
previous converted sample in logical destination order. It starts
at zero. In odd columns take the previous red byte. In even columns
take the previous green byte, including at the start of a new row.
Count columns from the left edge of the full destination. The
preceding colour comes from before clipping and before applying
the raster operation. Start each clipped span by sampling its
logical predecessor once. With the first pattern below, a separate
RGB555 expansion from 8×8 to 12×12 began with 002F3020h,
2F2F3020h, 30E00FBFh and E0DF1F10h.

Run the following checks with both StretchBlt and StretchDIBits,
all four stretch modes, SRCCOPY and SRCINVERT and all signs.
Use the [mirror hash](#mirrored-stretchblt-at-16-bpp) over full
pixel values. In the first two sweeps n = 32y + x. Take the low
bits of the pattern appropriate to each format.

1. Use 32×32 images with D35571A3h XOR (n × 315B1C2Dh). Use
   24 bpp in the top-down run, 32 bpp in the bottom-up run with
   a hole. Use the first six mirror sizes and start at (5,4).
2. Reverse the source storage order and swap the true-colour
   depths. Use 33 columns with a pattern of 0F2CB913h XOR
   (n × 813CC73Bh) in the first 32. Start at (4,4). Check the
   last destination column and the row padding against 5Ch.
3. Test odd destination widths at 32 bpp with the first pattern.
   Use 8×8 to 7×11 and 13×13, 12×12 to 5×5, 12×8 to 9×13,
   7×8 to 1×7 and 11×13 to 9×7. Start at (1,1) and intersect
   with (2,3) to (21,21) on top-down images. Use (5,4) with
   the hole on bottom-up images.
4. Repeat the third sweep from (3,2). On top-down images start
   the clip at the right edge of the original destination. On
   bottom-up images start it at the bottom edge instead.

When the entire rectangle falls outside the clip bounds,
StretchDIBits can reject it before correcting a negative width
or height. StretchBlt tests the adjusted rectangle. The difference
shows up when only the extra column or row would be visible.
The fourth sweep distinguishes the two orders on 1,518 of 6,144
calls per driver. These checks use complete, independent sources.

The first two sweeps each give 6,144 hashes per direction. The
last two each give 6,144 for 16 to 32 bpp. Both SE drivers agree
on all 36,864 hashes. A separate check of 6,144 individual pixels
uses the first pattern and COLORONCOLOR. Use 32 bpp output, both
row orders without a hole and positive sizes. Read the 8×8 area
at (5,4) after each call, including any unchanged background.

### Ellipse and rounded rectangle outlines

On Rage Pro PCI with both ATI packages, select a top-down RGB565
DIB into a memory DC on the 8 bpp desktop. Reset it to 52A5h
before each call. Use WHITE_BRUSH and either BLACK_PEN or NULL_PEN.
Inspect the words directly. Record the first and last changed word
and the first and last white word in each row. Include unchanged
background pixels in the [bitmap hash](#brushes-in-shapes-and-source-blits).

The following integer construction reproduces the observed pixels.
For an ellipse of width W and height H, use radii (W−1)/2 and
(H−1)/2 rounded down. For RoundRect, limit each radius to half the
corresponding corner dimension rounded down. A one-pixel bounding
width or height leaves the bitmap unchanged. Reflect the quadrant
at the opposite sides of the box, leaving any straight section in
the middle. A 23×13 ellipse starts at columns 7, 4, 3, 2, 1, 0, 0
on its first seven rows. A 16×16 RoundRect with 8×8 corners starts
at 3, 2, 1, 0 and continues vertically.

Start at the end of the longer radius. Step along the other axis
until the tangent reaches a slope of magnitude one, then exchange
the roles of the axes. At each step use the ellipse equation at
the midpoint between the two candidate pixels. Retain the least
inset on each row. If the inset falls by more than one pixel and
then stays constant, increase the first of the equal insets by one.
This last adjustment matters even for a circle of diameter nine.

Let L be the inset, P the preceding inset and N the next. Paint
the brush first, omitting the last row. Its first column is
max(L, N−1) and its last is W−2 minus the first. With BLACK_PEN
the outline covers the full first and last runs. On the other
rows it covers columns L through max(L+1, P, N)−1 and their
reflections. Paint a shared pen pixel only once. R2_XORPEN with
a black pen leaves the underlying brush visible along the upper
and left edges. Clip the spans after computing the adjoining rows.

Sweep both ellipse radii independently from 1 through 32. Use a
72×72 bitmap with the upper left of the bounds at (3,3), odd
diameters and BLACK_PEN. Both drivers now match SE for all 1,024
bitmap hashes and 17,920 left edges from top through centre.
The 384 small figures now match SE on both drivers, up from three.
The comparison covers 6,816 rows per driver with and without a pen.
Another 400 calls per driver include narrow boxes, oversized corner
dimensions, clipping and XOR. These checks cover direct drawing
with the stock pens. Paths and wide or styled pens need separate
comparisons.

### Blits with and without software fallback

Use fresh objects in order N, H, E, releasing each before the next.
Create two 64×32 OFFSCREENPLAIN surfaces without a location flag. Fill
each source row with the repeating bytes 09h through 10h and each
destination row with four 14h and four 15h bytes, repeated. Reset the
pixels before every Blt, pass DDBLT_WAIT and read the first eight
destination bytes after unlocking and locking again.

| Full copy with inline DDBLTFX | N | H | E |
| --- | --- | --- | --- |
| Source key 0Ah | 09140B0C 0D0E0F10 | same | same |
| Destination key 14h | 090A0B0C 15151515 | same | NOCOLORKEYHW |
| Both overrides | 09140B0C 0D0E0F10 | same | NOCOLORKEYHW |
| Source override 0Ah through 0Fh | 09140B0C 0D0E0F10 | same | same |
| SRCINVERT | 1D1E1F18 181B1A05 | same | NORASTEROPHW |
| ROTATE180 | NOROTATIONHW | NOROTATIONHW | NOROTATIONHW |
| MIRRORLEFTRIGHT | 100F0E0D 0C0B0A09 | NOMIRRORHW | same as N |
| Plain copy | 090A0B0C 0D0E0F10 | same | same |

Errors are DDERR values. Each left the original eight bytes intact.
A separate 24×16 to 48×29 stretch returned DDERR_NOSTRETCHHW with H
and DD_OK with N and E. The two mirror directions agreed on status.
BASE advertises SRCINVERT in bit 6 of dwRops[3]. Passing the requested
ROP to the HAL reproduced the SE pixels. All 24 status and byte samples
now match. These override results do not specify how to store ranges
with [SetColorKey](#colour-keys-on-offscreen-copies).

### Desktop changes with DirectDraw loaded

Use the full BASE driver with eBMMode=01 on Rage Pro PCI and AGP
in 86Box build 11669. Run the same executable on Windows 98 SE
with DirectX 8.1 and on win98rw with DDHAL enabled. Keep DDRAW.DLL
loaded throughout. Request 640×480 at 8 → 16 → 8 bpp three times
through ChangeDisplaySettings. First release all objects between
changes. Then keep a normal DirectDraw2 object and compare with a
second object opened after each switch. Finally also hold the primary
and two 65×32 offscreen surfaces, one in video memory and one in
system memory.

Check BITSPIXEL on a new screen DC against GetDisplayMode, GetCaps,
GetAvailableVidMem and the created surfaces. Pitches and local heap
sizes are in bytes. The heap columns give total and free before
creating surfaces in the new mode.

| Desktop | Primary pitch | Video pitch | System pitch | Driver caps | PCI heap | AGP heap |
|---|---:|---:|---:|---|---:|---:|
| 8 bpp indexed | 640 | 128 | 72 | 944AFCC1h | 3,862,528 | 8,056,832 |
| 16 bpp RGB565 | 1,280 | 192 | 136 | 944AFFC1h | 3,555,328 | 7,749,632 |

On SE the old primary and video surface both return DDERR_SURFACELOST
from IsLost and DDERR_WRONGMODE from Restore at the other depth.
The system surface returns DD_OK for both. On win98rw at #366 the
screen DC reported 16 bpp while DirectDraw still reported 8 bpp,
kept the old heap and considered the video surfaces valid. After
[refreshing the desktop](../directx/ddraw.md) all 68 result rows
match SE on each bus.

In a second PCI run, keep the original three surfaces across repeated
switches. Neither CDS_TEST nor selecting the current mode loses them.
After each switch create two more video surfaces, fill them, copy with
BltFast and read pixel (64,31) with Lock. At 16 bpp 7264h replaces
1234h. At 8 bpp 23h replaces 30h. The original system surface retains
35h. On the first return to 8 bpp restore the primary and old video
surface and fill the latter with 7Bh. On the second return release
them without restoring them. In both cases both new surfaces still
read 23h. All 69 result rows match SE.

### The 32 bpp desktop

Repeat the desktop comparison above with the same BASE package on
both buses. Start at 640×480×8, test 32 bpp with CDS_TEST, then
request 32 → 8 → 32 → 16 → 32 → 8 → 16 → 32 → 16 → 8. First
release the objects between changes, then keep a DirectDraw2 object
open and finally keep its primary and two offscreen surfaces as well.

At 32 bpp both desktops report XRGB8888 and a pitch of 2560. The
65×32 surfaces have a pitch of 320 in video memory and 264 in system
memory. Driver caps are 944AFFC1h. Local memory before creation is
2,940,928 bytes on PCI and 7,135,232 on AGP. On each visit write
COLORREF 0056C42Bh at (64,31) with SetPixel. GetPixel reads it back
and Lock on the primary gives 002BC456h. Fill the two offscreen
surfaces with 001177BBh and 002AC1D7h. After BltFast from system to
video memory, Lock on the video surface gives 002AC1D7h.

On win98rw a VBE mode check initially gave DISP_CHANGE_BADMODE
even for CDS_TEST. With [ReEnable](win16-display.md#changing-the-desktop-depth)
handling the switch, all 128 rows matched Windows 98 SE on each bus.
In a separate win98rw boot at 32 bpp the same pixel checks passed
before any mode change. From the first return to 8 bpp the remaining
109 rows matched on each bus. On PCI the two systems also passed
DISPCHK /D /32 including the screen to screen SRCCOPY and return to
8 bpp. These tests cover a GDI desktop change at a fixed resolution.
Enumeration of the driver's other modes is described in
[Display modes of the driver](win16-display.md#display-modes-of-the-driver).

### Offscreen surfaces at 16 bpp

Repeat the same calls on Rage Pro PCI with the full BASE package
and the inbox ATIR3 driver on separate disks. The same executable
ran on all four disks. On SE it requested 640×480×16 through
ChangeDisplaySettings before loading DDRAW. On win98rw it started
at that depth so the native HAL remained active. Verify the screen
depth with GetDeviceCaps and read each surface's lPitch through
GetSurfaceDesc. The primary is outside the heap in all four runs.

| Driver | dwCaps on both | Total and initial free on both | dwCaps2 win98rw before gamma support | dwCaps2 SE |
| --- | --- | --- | --- | --- |
| BASE | 944AFFC1h | 3,555,328 | 0048B87Ch | 004AB87Ch |
| ATIR3 | 14C07FC1h | 3,556,608 | 0008102Ch | 000A102Dh |

SE also reported DDCAPS2_PRIMARYGAMMA for both and DDCAPS2_CERTIFIED
for ATIR3. See the [gamma probe](#gamma-on-primary-and-offscreen-surfaces)
for the current flags. In both pairs
the sampled colour key, effect, palette, Z depth, surface and ROP
fields agreed. The two drivers gave the same pitches and allocation
costs within each OS.

| One surface | win98rw #355 pitch / bytes used | SE and updated win98rw pitch / bytes used |
| --- | --- | --- |
| 32×32 | 64 / 2,048 | 64 / 2,112 |
| 33×32 | 68 / 2,176 | 128 / 4,160 |
| 63×32 | 128 / 4,096 | 128 / 4,160 |
| 64×32 | 128 / 4,096 | 128 / 4,160 |
| 65×32 | 132 / 4,224 | 192 / 6,208 |
| 97×32 | 196 / 6,272 | 256 / 8,256 |
| 127×31 | 256 / 7,936 | 256 / 8,000 |
| 256×128 | 512 / 65,536 | 512 / 65,600 |
| 256×256 | 512 / 131,072 | 512 / 131,136 |

Each second surface doubled the cost. SE rounded row bytes up to a
multiple of 64 for these widths and charged another 64 bytes per
surface at both depths.

### Driver placement of offscreen surfaces

On Rage Pro PCI at 16 bpp a diagnostic DDRAW based on #355 sent a
second, independent request directly to the advertised callbacks.
It used one surface with fpVidMem cleared and destroyed it before
returning to the test. It never drew on the diagnostic surface.
Each driver saw the first 256×128 request and two of each size above.

| Driver | CanCreateSurface | CreateSurface | DestroySurface |
| --- | --- | --- | --- |
| BASE ATID32AE.DLL, eBMMode 01 | HANDLED, DD_OK | HANDLED, DD_OK | HANDLED, DD_OK |
| Inbox ATIR3HAL.DLL | NOTHANDLED | HANDLED, DD_OK | HANDLED, DD_OK |

Read lPitch from DDRAWI_DDRAWSURFACE_GBL. The input descriptor's
pitch stayed unchanged. For 65×32, BASE returned 192 with an initial
pitch of either 0 or 132. The surface global reported a block of
6,144 × 1 and the heap lost 6,208 bytes. DestroySurface returned
all 6,208 bytes. Free space recovered after each of the 38 requests.

Repeat the public DX5 test with [driver placement](ddhal.md#7-ddrawdll-over-the-hal-our-design)
enabled and no extra requests. The program and driver files matched
the SE control by SHA-256 within each pair. All 36 surfaces in the
16 bpp pairs and all 10 in the BASE 8 bpp pairs matched the SE pitch
and allocation costs above. The runtime uses the driver's returned
pitch and accounts for its actual allocations. The observed 64-byte
increments are specific to these measurements. Keep the dwCaps2
differences and the [rectangular heap](ddhal.md#8-heap-manager-exported-by-ddrawdll)
test separate.

Other kinds with `VMPROBE /L` at 8 and 16 bpp on SE (memory taken; row = width in bytes):

| Request | BASE | ATIR3 |
| --- | --- | --- |
| target, `3DDEVICE` alone, texture with or without `3DDEVICE` or `ALLOCONLOAD` | row to 64 × height + 64 | the same |
| no kind | the same | declined: DirectDraw takes row × height |
| flipping chain | a block for each page, as above | the same |
| mipmap chain | one block for all levels, their sum + 64, pitches down to 1 pixel | a block for each level, pitch at least 8 |

The driver must see the whole list at once: asked level by level, BASE takes 64 bytes more for each.
ATIR3 lists no FourCC codes at 8 bpp but creates overlays there, RGB ones too. An overlay whose format the
program names is passed as a different format even if it is the screen's.

See the [2D results](../testing/rage-pro.md#ati-base-with-the-default-settings)
and [Jazz 2](../GAMES.md#jazz-jackrabbit-2-on-rage-pro-pci). None of
these tests submits a 3D scene.

### Gamma on primary and offscreen surfaces

On Rage Pro PCI use 640×480 at 8 and 16 bpp. Test the full BASE
package with eBMMode 01 and the inbox ATIR3 package separately.
Start at the test depth on win98rw. On Windows 98 SE change the
desktop depth before loading DDRAW if needed. Query the screen DC
with GetDeviceGammaRamp, call DirectDrawCreate and record dwCaps2.
Use DDSCL_NORMAL first, then DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN
on the same window without changing the mode. At each step create
a primary, release it after testing and repeat with a 65×32
OFFSCREENPLAIN surface in local video memory.

On SE both drivers returned S_OK from QueryInterface for
IDirectDrawGammaControl in every case. Use zero flags for the
methods. When reading fails try writing an identity ramp with
entry i equal to i × 256 for each channel.

| SE surface | DDCAPS2_PRIMARYGAMMA on device | GetGammaRamp | SetGammaRamp |
| --- | --- | --- | --- |
| 8 bpp primary | Clear | E_INVALIDARG | E_INVALIDARG |
| 8 bpp offscreen | Clear | E_INVALIDARG | E_INVALIDARG |
| 16 bpp primary | Set | DD_OK | DD_OK |
| 16 bpp offscreen | Set | E_INVALIDARG | E_INVALIDARG |

The results were the same at both cooperative levels. E_INVALIDARG
is 80070057h, also called DDERR_INVALIDPARAMS. At 8 bpp the initial
GDI query returned FALSE. At 16 bpp it succeeded. The initial red
samples at indices 0, 1, 128 and 255 through DirectDraw were 0000h,
0100h, 8000h and FF00h.

At 16 bpp save the primary ramp. For each channel set entry i to
257 × (i − floor(i × (255 − i) / 1024)). Read it back with DirectDraw,
query the screen DC again, then restore the saved ramp. At index
128 DirectDraw returned 7171h in both modes. GDI returned 8000h
in normal mode and 7100h in exclusive mode with both drivers.
These reads distinguish the saved value from the screen DC's value.
They do not measure light output or prove how the driver programs
the display.

In win98rw #356, GetGammaRamp also succeeded on offscreen surfaces
and both methods succeeded on the 8 bpp primary without the flag.
With the [surface checks](../directx/ddraw.md#gamma-control) in
place, the same probe and driver files matched by SHA-256 in each
pair. All 32 GetGammaRamp and SetGammaRamp results matched SE across
both drivers, depths, cooperative levels and surface types. After
connecting the primary to [DDIGammaRamp](win16-display.md#gdi-gamma-ramps)
the initial samples and the screen DC during the trial matched too.

| Driver | Depth | Device dwCaps2 on SE | Device dwCaps2 on win98rw |
| --- | --- | --- | --- |
| BASE | 8 | 0048B87Ch | 0048B87Ch |
| BASE | 16 | 004AB87Ch | 004AB87Ch |
| ATIR3 | 8 | 0008102Dh | 0008102Ch |
| ATIR3 | 16 | 000A102Dh | 000A102Ch |

DDCAPS2_PRIMARYGAMMA is 00020000h. Before the certification change
the device difference on ATIR3 was DDCAPS2_CERTIFIED. The HEL dwCaps2
field was 00000001h on SE and 00081800h on win98rw in all four pairs.

### DirectDraw certification

Boot 86Box with Rage Pro PCI at 640×480×8. Repeat at 16 bpp after
ChangeDisplaySettings and before loading DDRAW. Compare identical
probes and driver files, including ATIR3D16.DLL and ATIR3D32.DLL.
Open and release DirectDraw in normal, hardware-only, emulation-only
and normal mode again. Read both GetCaps outputs before setting a
cooperative level. Check IDirectDraw4 on the first object, then open
IDirectDraw7 with DirectDrawCreateEx and repeat GetCaps before and
after GetDeviceIdentifier.

On SE, observing the Win16 DDHAL_SetInfo argument at the emulator's
call boundary on ATIR3 at 8 bpp gave ddCaps.dwCaps2 = 0000102Ch.
W16HOST recorded the same value. SE returned 0008102Dh to the
application. The runtime added CANRENDERWINDOWED and CERTIFIED.
This establishes where the bit appears. The rule SE uses to decide
certification remains unknown.

| Active driver | SE certified | SE WHQL level | win98rw certified | win98rw WHQL level |
| --- | --- | --- | --- | --- |
| ATIR3 | 1 | 1 | 1 | 1 |
| BASE | 0 | 0 | 1 | 1 |

Both depths and the three interfaces agreed on the certification bit.
SE set the bit on the active HEL for both packages and on the disabled
device in emulation-only mode. In hardware-only mode the disabled HEL
returned zero in dwCaps2. At 16 bpp the disabled device on SE also
reported PRIMARYGAMMA. win98rw now reports it there too, from the
driver's ramp in the current mode. See [gamma control](../directx/ddraw.md#gamma-control).

Our choice is to advertise certification to applications for every
driver and the active HEL. The BASE result intentionally differs from
SE. This policy neither checks signatures nor changes driver loading.
The SDK documents the [capability bit](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/ns-ddraw-ddcaps_dx3)
and [device identification field](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/ns-ddraw-dddeviceidentifier2).

### Gamma and the lifetime of the primary

On the same PCI profile start at 640×480×16. Save the screen ramp,
run each case on a new DirectDraw object and verify all 768 words
after resetting the screen DC between cases. The second trial curve
uses the formula above with divisor 2048. Its red entry 128 reads
7979h through DirectDraw and 7900h through GDI. Both packages gave
the same results on SE.

| Action | DirectDraw on SE | Screen DC red entry 128 on SE |
| --- | --- | --- |
| Set the first curve in normal mode | 7171h | 8000h |
| Enter exclusive mode with that primary | Lost | 7100h |
| Restore the primary | 7171h | 7100h |
| Set the second curve and leave exclusive mode | 7979h | 8000h |
| Start exclusive, set the second curve, release just the gamma interface | Primary valid | 7900h |
| Release that primary | No primary | 8000h |
| Minimize the exclusive window with the second curve active | Lost | 8000h |
| Restore the window and set it foreground | Still lost | 7900h |
| Restore the primary | 7979h | 7900h |
| Switch from 16 to 8 bpp with the second curve active | Lost, gamma returns E_INVALIDARG | Read fails |
| Switch back to 16 bpp | Still lost | 7900h |
| Restore and release the primary after the two switches | No primary | 7900h |

At 16 bpp GetGammaRamp on a lost primary returned DDERR_SURFACELOST
(887601C2h). The earlier win98rw runs each matched 68 of 71 log lines,
excluding initial desktop setup. All three differences occurred after
the explicit 16 → 8 → 16 round trip. SE retained 7900h at primary
release, after returning to normal and after releasing DirectDraw.
win98rw originally restored the desktop curve at primary release and read 8000h
at all three points. Keep this case separate from Alt+Tab and the
ordinary release test when checking other drivers.

For the AGP control, run the same BASE probes on win98rw with
mach64_ragepro on the Pentium II profile. Compare against win98rw
on mach64_ragepro_pci. All 13 file hashes matched per pair. The
gamma probes gave identical logs at 8 bpp (23 lines), at 16 bpp
(29 lines) and through the four lifetime cases (71 lines).

On SE AGP the three identical executables and all five BASE files
matched the PCI hashes. The lifetime reports on SE matched across
buses, including the initial change to 16 bpp. All 16 gamma method
results matched win98rw on AGP. The device dwCaps2 values on SE AGP
were 0048BE7Ch and 004ABE7Ch. The additional 0600h flags describe
[nonlocal video memory](#local-and-nonlocal-video-memory). The HEL
difference above also applies on AGP.

#### Separating the screen curve from the primary

On SE PCI use the same 16-bit desktop and both installed packages.
At red entry 128 the curves with divisors 1024, 2048 and 4096 give
7100h, 7900h and 7D00h on the screen. Use an exclusive primary.
Write the second curve through DirectDraw. Switch explicitly with
SetDisplayMode from 16 to 8 and back to 16, then restore the lost
primary. At each step query both the screen DC and the gamma interface.

| Additional operation | Screen after Restore | Screen after a new DirectDraw write of the first curve | Screen after releasing the primary |
| --- | --- | --- | --- |
| None | 7900h | 7100h | 7900h |
| Set the third curve via GDI before switching | 7D00h | 7100h | 7D00h |
| Set the third curve via GDI just after Restore | 7900h before that write | 7100h | 7D00h |

DirectDraw still reads 7979h after Restore in all three cases.
Omitting the new DirectDraw write in the second case leaves 7D00h
on release. A GDI-only round trip also preserves the screen curve.
Requesting the current mode without a switch preserves the original
desktop backup. Ordinary release then restores 8000h. In a separate
BASE test reversing the game curves restored 7100h on release.

The mode change ends DirectDraw's screen override. The next
exclusive write saves the current screen curve. The primary keeps
its own copy throughout. Both PCI drivers now match SE on all 125
records of the seven cases after initial setup. The BASE lifetime
test also matches SE on AGP through release.

### Return to the saved desktop

In the initial BASE PCI gamma test SE started at 8 bpp and changed
temporarily to 16 bpp. After a switch to 8 bpp in DirectDraw,
RestoreDisplayMode succeeded and the screen stayed at 8 bpp. Restoring
the 16-bit primary returned 8876024Bh. The win98rw test had booted
at 16 bpp. Use the same starting conditions for the following checks.

Boot Rage Pro PCI at 640×480×8. On disposable disks only, save a depth
with ChangeDisplaySettings and CDS_UPDATEREGISTRY. Select a temporary
depth with flags zero. Create DirectDraw, enter exclusive full screen
and change to 800×600 at the temporary depth. Sample the screen DC,
ENUM_CURRENT_SETTINGS, ENUM_REGISTRY_SETTINGS and GetDisplayMode.
Repeat with 8 and 16 bpp in both orders and with no temporary change.
On SE both BASE and ATIR3 return to 640×480 at the saved depth on
explicit restore and on final release. Check again after unloading
DDRAW.DLL and waiting 400 ms. On BASE a request for the current mode
or no SetDisplayMode leaves the temporary desktop in place.

To separate a return by SetDisplayMode from RestoreDisplayMode, start
with a saved 640×480×8 desktop and a temporary 640×480×16 desktop.
Switch to 640×480×8 and back to 640×480×16 through DirectDraw.
The temporary mode survives RestoreDisplayMode, DDSCL_NORMAL and
final release. The saved depth remains 8. Repeat with the depths
reversed, without DDSCL_NORMAL and with both cooperative calls on
version 2. No primary or gamma interface is needed.

The same rule holds after a trip to 800×600 and back. Ending at
800×600 with the original depth still restores the saved 640×480
desktop on release. So does switching to 800×600 again after the
explicit return. Check the screen again 400 ms after unloading DDRAW.

On BASE, repeat the gamma test with both guests starting at 8 bpp.
At 8 bpp after RestoreDisplayMode the lost 16-bit primary still
returns DDERR_WRONGMODE and a gamma write returns E_INVALIDARG.
An explicit SetDisplayMode back to 16 bpp instead lets the primary
restore. After releasing the primary, leaving exclusive through v1
and releasing DirectDraw, the DC stays at 16 bpp with red[128] at
7900h, or 7D00h if GDI changed the ramp before the switch.

On BASE, also save a new depth during play with CDS_UPDATEREGISTRY
and CDS_NORESET. The game remains at 800×600. RestoreDisplayMode
returns to 640×480 with the newly saved depth in both directions.

Use QueryInterface on the same object to vary the two cooperative
level calls. The following widths are measured on SE immediately
after DDSCL_NORMAL, before releasing either interface.

| Exclusive interface | Normal 1 | Normal 2 | Normal 4 | Normal 7 |
| --- | --- | --- | --- | --- |
| 1 | 800 | 800 | 800 | 800 |
| 2 | 800 | 640 | 640 | 640 |
| 4 | 800 | 640 | 640 | 640 |
| 7 | 800 | 640 | 640 | 640 |

Switching the SetDisplayMode call between versions 1 and 2 left the
first two rows' results for Normal 1 and 2 unchanged. The saved
desktop returned at final release in every case.

### HEL palette formats

Use Rage Pro PCI, full BASE and 640×480. In each OS repeat the test
at 8 and 16 bpp. Call IDirectDraw::GetCaps before SetCooperativeLevel,
in normal mode and in exclusive mode without changing the depth.
Use DDCAPS sizes 316, 364 and 380 bytes (DX3, DX5 and DX6/7).
Compare the HEL result with and without the device output pointer.
Both calls succeeded and returned identical HEL bytes within each
case. The following fields stayed constant across depths and modes.

| Field | Windows 98 SE | win98rw #357 |
| --- | --- | --- |
| Device dwPalCaps | 00000004h | 00000004h |
| HEL dwPalCaps | 00000347h | 00000014h |
| HEL dwCaps | F4C08241h | F4408240h |
| HEL dwCaps2 | 00000001h | 00081800h |
| HEL dwCKeyCaps | 00000200h | 00000603h |
| HEL dwFXCaps | 0003FCE3h | 000154C0h |
| HEL dwZBufferBitDepths | 00000400h | 00000500h |
| HEL video memory, total and free | 0 / 0 | 0 / 0 |

Check the meaning of dwPalCaps with CreatePalette, GetCaps on the
palette and GetEntries. Test these eight requests at each depth in
both cooperative levels. Use distinct RGB entries with peFlags zero
or consecutive byte indices starting at 31. Preserve the input for
the comparison.

| Entries | RGB request | Second request | Expected readback |
| --- | --- | --- | --- |
| 2 | 100h | 102h, byte indices | Both exact |
| 4 | 200h | 202h, byte indices | Both exact |
| 16 | 001h | 003h, byte indices | Both exact |
| 256 | 004h | 044h, ALLOW256 | RGB reserves black and white, ALLOW256 exact |

SE returned the requested palette flags in all cases. With 004h
only the six colour bytes at the endpoints changed. The corrected
HEL advertises 347h, the union of the eight requests. The device
still reports 4h. With the same probe and five driver files verified
by SHA-256, all 40 log lines matched per depth after desktop setup.
Check the remaining HEL differences against the corresponding
operations before changing those fields.

### Colour keys on offscreen copies

On 86Box Rage Pro PCI with BASE, use the same setup as the palette
test. Create two 8×2 OFFSCREENPLAIN surfaces in system memory. Repeat
with both in video memory. Use the desktop format and DDBLT_WAIT or
DDBLTFAST_WAIT. Fill both rows of the source with 1 through 8. Before
each copy set each destination row to 99, 100, 101, 102, 103, 99,
100, 101. Lock after each operation. Set bit i of a byte if the first
row at x = i now holds the source pixel. FFh means all eight pixels
copied. FBh means the pixel with value 3 was transparent.

Set the source key to 3 and the destination key to 100, then request
neither, either or both on a full-surface copy. Clear the keys and
repeat with DDCKEY_COLORSPACE and ranges 3 to 5 and 100 to 102.
Read back the keys after setting them. Check the HRESULT as well as
the pixels. These single-key results in video memory were the same
at 8 and 16 bpp and in normal and exclusive mode.

| Requested operation | Windows 98 SE | win98rw #359 | First fix in #360 |
| --- | --- | --- | --- |
| No key, Blt or BltFast | FFh | FFh | FFh |
| Source, Blt or BltFast | FBh | FFh | FBh |
| Destination, Blt | 00h | FFh | 42h |
| Destination, BltFast | 42h | FFh | 42h |
| Both, Blt | FBh | FFh | 42h |
| Both, BltFast | E_NOTIMPL, 00h | FFh | 42h |

All entries without an error code returned DD_OK. The older DDRAW
passed the surface flag to the hosted Blt callback. The callback
completed the copy with no transparent pixels. Supplying the key
in DDBLTFX with DDBLT_KEYSRCOVERRIDE or DDBLT_KEYDESTOVERRIDE
lets the tested driver compare the requested value. A key supplied
by the caller for one operation takes precedence over the surface
key. Preserve the surface's own value for subsequent operations.
The [palette ramp](#destination-key-palette-ramp) isolates which
surface supplies the value for Blt.

SE rejected destination keys in system memory and ranges in both
memory types with DDERR_NOCOLORKEYHW. The following GetColorKey
returned DDERR_NOCOLORKEY. Both systems accepted a single source
key and returned FBh on system memory. The driver dwCKeyCaps was
0003A3D1h on both, the HEL returned 00000200h on SE and 00000603h
on win98rw before the [HEL caps change](#active-hel-caps).
The built-in software driver still supports ranges and both keys.
At #360 the video memory comparison matched 14 of 32 operations
per depth, up from 8. System memory matched 12 of 32. Repeating
the same check with the new key handling matched all 32 in each
memory type at both depths, 128 in total. The comparison includes
the error codes and copy masks for requests SE rejected.

### Escape controls

Use ExtEscape on a DISPLAY DC, code 7306h. The input is six DWORDs
giving 24, request, input bytes, input pointer, output bytes and
output pointer. Use no separate ExtEscape output buffer. Run this
before DirectDrawCreate on the 8 bpp desktop.

| Request | Nested buffers | Result on both SE and win98rw after #348 |
| --- | --- | --- |
| 10007h | Input size 4 with null pointer, output one zero DWORD | 1, output still zero |
| 70200h | Both sizes and pointers zero | 1 |
| 70201h | Input 28 bytes holding 28, 0, 0, 0, 1024, 0, 2. Output 12 bytes holding 12, 0 and a pointer to a zero DWORD | −1, output and pointed-to DWORD unchanged |

10007h can report success without proving that the thunk was resolved.
Keep 70201h separate from [70100h](win16-display.md#display-version-query).
Forcing a success result on 70201h would disagree with the PCI control.

### Second desktop on Rage Pro PCI

Use [two separate W32RUN clients](../testing/rage-pro.md#reopening-the-rage-pro-desktop)
at 640×480×8 on the same boot. The first returns to DOS text mode.
With BASE on 86Box 11669, the second gets through mini-VDD
[registration](vdd.md#repeating-base-registration) but stalls before
GDI reports the screen. ATIR3 completes both runs. The test requests
no mode changes and creates no DirectDraw object.

A second reproducer ran the same GDI bitmap probe twice. In a traced
build, the first BASE client read zero from E0FFFC08h
(CRTC_V_TOTAL_DISP) before programming the desktop. It then set
01DF020Ch, with the last visible line at 479. The next client read
01DF020Ch again in text mode. It kept reading E0FFFC10h, where the
current line cycled from 0 through 448. The trace stopped at its
750,000 access limit. The second report still had only its start
marker when the guest was stopped. Rebooting a copy of this disk
retained the new DALRagePro_CRT_GDO_MaxModeInfo registry value
and the first run passed again.

Two independent controls separate the scan line wait from registry
state and bitmap contents.

* Set standard VGA mode 12h via INT 10h between runs in the test
  batch. With the taller raster the second run finished even though
  the old 01DF020Ch value remained.
* In a separate build of 86Box 11669, extend the existing VGA
  CRTC index 12h write handling in `src/video/vid_ati_mach64.c`
  to Rage Pro. Copy the byte into bits 23:16 of CRTC_V_TOTAL_DISP
  as the emulator already does for LT Pro and XL. With no intermediate
  mode set, the second client read 018F020Ch (last visible line 399).
  Both bitmap reports matched the Windows 98 SE reference. Three
  consecutive `DISPCHK /I` runs produced identical reports. Rebuilding
  the same sources without this change reproduced the bitmap stall.

**Windows 98 SE control.** Boot the SE reference disk with the same
BASE files on the same Rage Pro PCI profile. Start Windows, leave it
for real-mode DOS with `RUNDLL USER.EXE,ExitWindowsExec` and start
Windows again. (ExitWindowsEx with EWX_SHUTDOWN powers the machine
off through APM instead.) On traced 86Box 11669 the first start
passes and the second hangs. The trace has the same sequence as on
win98rw: zero read from CRTC_V_TOTAL_DISP after POST, 01DF020Ch
written, 01DF020Ch read again from text mode, then CRTC_VLINE_CRNT_VLINE
polled with lines 0 to 448 until the trace limit. On the build with
the CRTC 12h change SE starts twice. The win98rw controls on the same
day: BASE hangs on the second client on the traced build and on a
plain rebuild of 11669, passes twice with the change; ATIR3 and VBE
pass twice on the stock build. The second client's kernel log ends
with a successful mini-VDD registration and shows no fault.

The wait is therefore the BASE driver's own loop on this emulator,
which leaves V_DISP at the driver's 479 while the text raster ends at
line 448; SE behaves the same, so win98rw needs no change. The
low-byte experiment leaves the high bits alone and does not establish
how a physical chip handles VGA overflow bits or other resolutions.
Keep the stock emulator results separate. No guest driver changes or
extra mode switches are part of win98rw.

### Second desktop on Rage Pro AGP

The same wait stops BASE on AGP (P3B-F, `1002:4742`, 640×480×8, 86Box
285ef18e, 25 December 2026). The driver enters it while it is enabled,
before the program's DirectDraw call gets an answer, so the log ends
near the program's `DirectDrawCreate`.

| Run | win98rw | Windows 98 SE |
| --- | --- | --- |
| NLPROBE several times under one desktop | three complete reports | two complete reports |
| NLPROBE, desktop ends, text mode, desktop starts again | hangs | hangs (Restart in MS-DOS mode, then `exit`) |
| The same with CRTC 12h copied to CRTC_V_TOTAL_DISP on the Rage Pro | passes, also DISPCHK `/D /8` | passes |

In both hangs the processor is in the same loop of ATI2DRAE.DRV. The
driver took 479 as the last visible line from CRTC_V_TOTAL_DISP and waits
for line 481, while the text mode's lines end at 448. The PCI card hangs
the same way between two NLPROBE runs on win98rw.

A BIOS mode set to VBE mode 100h (640×400) and back to mode 3 between the
two runs also lets the second one finish on win98rw, on AGP and PCI,
because it leaves a smaller last line in the register. Saving the card's
state with VBE function 4F04h before the first run and restoring it after
does not help. As on PCI, nothing of this is built into win98rw.

## Handoff to the implementer

1. Keep the [generic Win16 return checks](win16-thunks.md#76-generic-thunk-return-values)
   and the [QT_Thunk selector control](#qt_thunk-with-a-win16-data-selector).
2. Keep the zero query, buffer address and release checks above.
   A successful DirectDrawCreate alone cannot establish that the
   driver received the correct addresses.
3. Repeat the [paired allocation test](#driver-placement-of-offscreen-surfaces)
   when changing heap ownership or driver callbacks. Keep the
   [screen DC checks](#gamma-on-primary-and-offscreen-surfaces)
   when working on gamma. The [ramp lifetime check](#gamma-and-the-lifetime-of-the-primary)
   also covers BASE on AGP. Repeat the [AGP memory comparison](#local-and-nonlocal-video-memory)
   with the [440BX miniport](../testing/gart.md).
   Do not hardcode addresses from a trace.
4. Treat the triangle counts as a Windows 98 SE reference for later
   3D work. The current milestone is DirectDraw compatibility with
   the unmodified package. No speedup follows from the setting alone.
