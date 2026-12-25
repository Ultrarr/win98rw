# ATI Rage Pro on 86Box

[Manual testing](../TESTING.md) · [What to send](../TESTING.md#what-to-send)

Use the [AGP and PCI profiles](../../86box/README.md#ati-display-profiles)
and one copy of the system disk per package. Put either DXATI.INF
and the 15 files from its ATIR3.CopyFiles section (Windows 98 SE),
or the [BASE Mach64 package](../DRIVERPACK.md#ati-display-drivers)
in C:\DRV. Start with F5 as in the [driver setup](display.md). On AGP use

    C:\WINDOWS\W98RW
    C:\WINDOWS\W32RUN C:\WINDOWS\DRVINST /F C:\DRV
    C:\WINDOWS\W32RUN C:\WINDOWS\DRVINST C:\DRV\DXATI.INF PCI\VEN_1002&DEV_4742

Use ATII9XAE.INF for BASE and replace 4742 with 4750 on PCI.
Reboot with F5. For Windows 98 SE run

    SET W98RW_PCSPK=0
    SET W98RW_VIDEO=640x480x8
    C:\WINDOWS\W98RW C:\WINDOWS\SYSTEM\ATIR3.VXD
    C:\WINDOWS\W32RUN C:\TESTS\W16TEST /V /F C:\DRV\ATI.LOG /L C:\WINDOWS\SYSTEM\ATIR3.DRV /E /D

For BASE substitute ATI2VXAE.VXD and ATI2DRAE.DRV. To stop after
InquireInfo replace `/E /D` with `/I`. Use `/N` to call both Enable
stages without drawing.

On build 11669 both IDs had revision 5Ch. Each mini-VDD reported
chip ID 64h. These are the first results with the complete packages and
default settings, before the fixes of #446 to #478.

| Package | Files installed | Mini-VDD functions | Last stage on AGP and PCI |
|---|---:|---:|---|
| Windows 98 SE | 15 | 29 of 62 | InquireInfo returned 6Eh in AX, 640×480×8, PDEVICE size 458h. General protection fault during EnableDevice. |
| BASE | 69 | 21 of 62 | General protection fault during InquireInfo. |

Neither reached the drawing checks then. Both packages now pass on both
buses with the [default start](../plan/display.md#c01-rage-pro). See the
[observed calls and separate HAL control](../cleanroom/win16-display.md#rage-pro-in-86box-build-11669).

For the experimental ATIR3 probe on a separate test disk, use

    SET W98RW_PCSPK=0
    SET W98RW_VIDEO=640x480x16
    SET W98RW_DDRAW_WC=0
    C:\WINDOWS\W98RW C:\WINDOWS\SYSTEM\ATIR3.VXD
    C:\WINDOWS\W32RUN C:\TESTS\W16TEST /V /F C:\DRV\ATI.LOG /L C:\WINDOWS\SYSTEM\ATIR3.DRV /E /P

Leave `W98RW_VDD_PNP` unset for the default display notification.
The WC override above reproduces the earlier control. Omit it for the
[default start](../plan/display.md#c-rage-and-agp). Since #478,
[DDRAW service 1](../cleanroom/vxd-services.md#17-the-directdraw-devices-services-for-display-vxds)
removes its arguments on return. The old `W98RW_W16PTR` switch was removed.

Before the PG_VM mapping fix, on both Rage Pro buses EnableDevice
returned 1 at 640×480×16 with
pitch 1280. PATCOPY and SRCCOPY both returned 1 in AX. Readback
failed for all 24,000 pixels of each rectangle. Both first pixels were
zero, with 7C00h expected. An earlier PCI probe with `/D` for DirectDraw
faulted after drawing. Test these stages separately.

When the source contains non-red pixels and the screen is writable,
`/P` preserves the counts, writes the source red and the destination
black with the CPU, then calls SRCCOPY again. The second readback
checks the source and destination independently. A correct copy
has zero non-red pixels in both rectangles and zero red pixels on
their borders. An AX value of 1 alone cannot establish that a copy
occurred.

After [fixing the PG_VM mappings](../cleanroom/vxd-services.md#remapping-individual-pages-of-an-allocation),
both Rage Pro profiles passed the two rectangle and border checks
on the first attempt. Neither needed a CPU fill. Adding `/D` on both
profiles still gave a general protection fault at 039F:0133h after
the pixel checks. With `/F`, W16TEST records each pending call and
the previous results. QUERYESCSUPPORT(DCICOMMAND) returned FFh,
DDVERSIONINFO returned zero, DDGET32BITDRIVERNAME supplied
ATIR3D32.DLL and DriverInit returned 1. DDNEWCALLBACKFNS succeeded.
The fault occurred during DDCREATEDRIVEROBJECT.

For the GDI check copy `build/DISPCHK.EXE` to C:\ and boot a fresh
copy of the installed disk with the same four SET lines above, then run

    SET W98RW_DISPLAY=C:\WINDOWS\SYSTEM\ATIR3.DRV
    C:\WINDOWS\W98RW C:\WINDOWS\SYSTEM\ATIR3.VXD
    C:\WINDOWS\W32RUN C:\DISPCHK

To inspect DirectDraw object creation on the active screen, replace
the last command on a fresh boot with

    C:\WINDOWS\W32RUN C:\TESTS\W16TEST /V /F C:\DRV\ATI.LOG /D

Omit `/L` here. GDI32 enables the driver once and handles its nested
escapes. Require `W16TEST: GDI driver object: PASS` and exit code 0.
The check requires a new DDHAL_SetInfo during DDCREATEDRIVEROBJECT.
It passed on [PCI and AGP](../cleanroom/win16-display.md#rage-pro-directdraw-object-creation)
even though DriverInit returned zero. Check drawing separately with
HALTEST. The QEMU boot test runs `W16TEST /T /D` on W16RECT.DRV,
which checks a nested Escape before supplying the object.

For DirectDraw on this same GDI path, set `W98RW_DDHAL=1` before
W98RW and replace the last command with `W32RUN C:\TESTS\HALTEST /T`.
At 640×480×16 both PCI and AGP reported HAL inactive after
the [shared VirtualAlloc change](win32.md#shared-virtualalloc-on-windows-98).
The primary locked at F0000000h with pitch 1280. Check 7 returned
8876017Ch when asked for an offscreen video surface. The
[driver startup trace](../cleanroom/win16-display.md#win16-escape-during-driverinit)
explains how this differs from calling the driver directly with /D.

After the [selector and HAL startup changes](../cleanroom/win16-display.md#rebased-display-data),
repeat this /T command on a new boot. Require the active HAL message,
primary F0000000h with pitch 1280, offscreen pitch 512, a nonzero
handled count and exit code zero. PCI passed with 62,875 handled
calls and AGP with 68,315. The count includes timed loops and varies
between runs.

Run `HALTEST /T /M` on separate 8 and 16 bpp boots. On PCI the
8 → 16 → 8 test passed. The reverse path originally failed check 8
with flags 0Bh and a VBE address. With the original RGB555 format
preferred for the HAL's desktop, 16 → 8 → 16 also passed. This test
checks that the driver is suspended at the other depth, that the
original primary locks again and that the driver handles a fill
whose last pixel reads back correctly.
Both round trips also passed on AGP, with primary F0000000h.

Since the [driver's own modes](../directx/ddraw.md) are used for
SetDisplayMode, ATIR3 keeps the screen and its HAL at the other
depth, as on Windows 98 SE, and HALTEST /M accepts that instead of
the VBE suspension. It still requires the original primary, heap and
a HAL fill after the return.

For an 8-bit test set `W98RW_VIDEO=640x480x8` before W98RW and run
`W32RUN C:\DISPCHK /8`. Use the same driver and WC settings.
At fixed 8 and 16 bpp both buses passed GDI readback and the screen
copy with the driver flag set throughout.

To test a change of depth, boot at 8 bpp and omit `/8`, or boot at
16 bpp and pass `/8`. Both PCI and AGP passed both round trips.
CDS_TEST left the original depth in place. The driver flag stayed set,
the address stayed F0000000h and the pitch was 640 at 8 bpp and
1280 at 16 bpp (red mask 7C00h). See the [PDEVICE size check](../cleanroom/win16-display.md#changing-the-desktop-depth).
This exercises GDI. DirectDraw has a
separate path through VBE and ReEnable. In the [PCI race](../BENCH.md#nfs-ii-se-on-the-86box-rage-pro-pci)
this returned the 8-bit primary to ATIR3 after the 16-bit menu.

The same BASE procedure on [two further cards](../../86box/README.md#ati-display-profiles)
also installed 69 files per device. Both reported chip ID 64h, 21
mini-VDD functions and 8 MiB. Both stopped in InquireInfo with the
same fault offset and error as the Rage Pro controls.

| Card | ID | Subsystem | Revision |
|---|---|---|---|
| Rage XL PCI | 1002:4752 | 80081002 | 27h |
| Rage LT Pro AGP | 1002:4C42 | 69871002 | DCh |

To repeat the BASE probe with the display devnode, set the following
before starting W98RW with ATI2VXAE.VXD on the installed disk.

    SET W98RW_VIDEO=640x480x16
    SET W98RW_VDD_PNP=ATI2VXAE.VXD

The setting neither installs nor loads a driver. The enabled PCI display
must name the same mini-VDD in its `*vdd` software key. On Rage Pro PCI
and AGP and Rage XL PCI, 25 of 62 functions were registered. LT Pro
AGP registered 26. All four returned CR 0 with carry set, then supplied
valid selectors to the Win16 driver. Before the
[primary display fix](#ati-base-primary-display) both Enable calls
returned zero without a fault. With the setting omitted, Rage Pro
PCI reproduced the InquireInfo fault at 16 bpp.

On PCI the old caller still got zero at both stages
after extending [VDD_GET_DISPLAY_CONFIG](../cleanroom/vdd.md#displayinfo-on-windows-98-se).
For the automatic control set `W98RW_DISPLAY=W16RECT.DRV` and run
`W32RUN DISPCHK /T` in C:\TESTS. Each ReEnable checks rejected
queries, the 34 and 50 byte requests with untouched trailing data
and the 74-byte stack reply used by both ATI packages. Require
the Win16 driver flag at both depths and `DISPCHK: PASS`.
On the 486 profiles with DDRAW WC disabled, the Cirrus GD5429 and
S3 drivers also passed `W16TEST /E /P` at 640×480×16 after this
change. Both rectangles and their borders matched on each card.

For the ring 0 [VDD_Get_DISPLAYINFO](../cleanroom/vdd.md#displayinfo-on-windows-98-se)
check, run VMTEST then VXDTEST with TESTVXD installed. The PCI test
checks carry and EAX on a short request, a separate untouched buffer
in EDI, the bounds of the 50- and 74-byte replies and both desktop
dimensions. The earlier kernel failed check 15 with a service mask
of 191 instead of 255.

Check 14 uses the Sound Blaster node to test [CONFIGMG strings](../cleanroom/configmg.md#device-ids-and-registry-key-lengths).
It checks an exact fit for the device ID and a short buffer for a
hardware key longer than 160 bytes. Both calls check the last byte
written and the guard immediately after it.

On Rage Pro PCI with BASE, compare the CONFIGMG writes from the
explicit PnP boot above. With the buffer passed in EAX, Reference Clock
changed from `????` to `598` and Hardware Table Length from 0 to 2,
matching Windows 98 SE. Both Enable calls still returned zero.

Leave the setting unset for ATIR3.VXD and ATI2VXAG.VXD in normal use.
Both used to stop the guest at [vector 2Eh](../cleanroom/vdd.md#display-devnode-notification)
when given the display node. The kernel now answers that call, and
ATI2VXAG.VXD gets through the notification on QEMU RV100
([Radeon 7000 on QEMU](radeon.md)). ATIR3.VXD was tried again on
86Box build 11669 (16.12, AGP and PCI, 640×480×8): with
`W98RW_VDD_PNP=ATIR3.VXD` it now makes 16 `INT 2Eh 800000ec
KeQueryPerformanceCounter` calls, answers PNP_NEW_DEVNODE with CR 0 and
carry set, and registers 29 of 62 functions (chip ID 64h). Its
GET_TOTAL_VRAM_SIZE returns carry set (handled) with ECX = 0, so the
kernel reported 0 KiB, although the driver writes VideoMemory 800000h
to the registry. The size is not used for ATI chips; see
[vdd.md](../cleanroom/vdd.md).
InquireInfo returned 6Eh in AX as before. EnableDevice faulted in
the driver's code segment at the same place with and without the
setting on both buses. This run (#444) predates the [NE fixup
change](../cleanroom/win16-display.md#ne-fixups-of-types-11-and-13)
in #446. [C01b](../plan/display.md#c01-rage-pro) covers the retest.

The standalone W16TEST checks 68–71 and 83–85 exercise the
[Win16 selector calls](../cleanroom/win16-display.md#win16-selectors-on-windows-98-se)
without a vendor driver. SetSelectorLimit clears AX and preserves DX.
GetSelectorLimit returns zero on an empty selector, 12345h after
PrestoChangoSelector supplies a data type and the test sets the limit
again, and zero after FreeSelector. Freeing the selector held in ES
clears ES, with FreeSelector (85) and GlobalDOSFree (118). Look for the full line `W16TEST: PASS` in the log. The
GDI driver object test runs separately with /D.
Check 73 changes the base of an allocated selector
through DPMI 0007h, outside W16HOST. W16_MapSL must return the new
base plus the offset.

W16TEST checks 86–94 exercise [Win16 global block flags](../cleanroom/win16-display.md#global-lock-counts-on-windows-98-se).
The test locks a discardable block twice, grows it across a 64 KiB
boundary while locked, and changes flags with GMEM_MODIFY. It checks
GlobalWire on an ordinary block, the GlobalLock counter wrapping at
256 and a discarded block with the discardable bit still set.

W16TEST checks 95–99 compare a short read of the stored Name string
with a short read of HardWareKey on a [dynamic device](../cleanroom/configmg.md#reading-dynamic-device-values).
The latter keeps the supplied length. A separate call with a null
buffer asks for the full size. Both Problem and Status should be
four-byte REG_BINARY values. On the earlier kernel and W16HOST,
check 97 got the device ID length instead of 1.

Check 74 calls DIBENG.5 with InquireInfo on a prefilled GDIINFO. It
checks the [initial mode and capabilities](../cleanroom/win16-display.md#initial-gdiinfo),
including the mapping mode extents, both DPI fields and the end of
the 110-byte result. With the earlier W16HOST the first untouched
word was at offset zero. A minidriver that fails after calling
DIB_Enable can now leave 640×480×24 in the buffer. Always check
the return in AX before interpreting those fields.

## Display LDT test

Use the Rage Pro PCI disk with ATI2VXAE.VXD from BASE. Assemble the
standalone Win16 test on the host and copy VDDLDT.EXE to C:\TESTS.

    nasm -f bin -o VDDLDT.EXE tests/vddldt.asm

Start a fresh guest with the settings under
[ATI BASE primary display](#ati-base-primary-display), changing
W98RW_VIDEO to 640x480x8. Leave W98RW_DISPLAY unset. After the
W98RW /T command, run

    C:\WINDOWS\W32RUN C:\WINDOWS\W16RUN.EXE C:\TESTS\VDDLDT.EXE

On Windows 98 SE with the same display package, run VDDLDT.EXE
directly. Expect `VDDLDT: PASS` in C:\VDDLDT.LOG on both systems.
The program allocates a selector, calls [VDD 83h](../cleanroom/vdd.md#display-access-to-the-ldt)
and reads its own descriptor twice after changing the limit through
DPMI. With the #341 kernel the same executable faulted on the first
read at C01A16A4h + F0h and the client exited with code 255. With
the read-only view it exited with code zero. The two systems may
have different LDT addresses and sizes.

Since #801 the test then takes 3000 more descriptors, so that the LDT
grows, reads the last one through the address it got before and calls VDD
83h again: the same address, a limit that covers it. On cloud 86Box
(2026-12-25, 56A5, Rage Pro PCI, BASE installed by DRVINST, 640x480x8) it
passes, and fails with the kernel before #801, which has no 3000
descriptors. This part has not been run on Windows 98 SE.

On the same machine 700 waiting threads held the LDT past its first page
while `ATI2DRAE.DRV` drew: `DISPCHK /I` and `HALTEST` passed at 8 and
16 bpp, `HALTEST /M` from 8 to 16 bpp and back. With the kernel before #801 `HALTEST` failed there (check
46, bitmaps not moved to video memory): the selectors were used up.
This test requires a mini-VDD that implements this registration
query. Use W16TEST /D separately to check DirectDraw.

## ATI BASE primary display

Use a fresh copy of the Rage Pro PCI disk with the BASE package
installed. The direct probe calls Enable twice with the
[primary display arguments](../cleanroom/win16-display.md#primary-display-enable-arguments)
seen on Windows 98 SE.

    SET W98RW_PCSPK=0
    SET W98RW_VIDEO=640x480x16
    SET W98RW_DDHAL=1
    SET W98RW_W16TRACE=1
    SET W98RW_LINKS=1
    SET W98RW_VDD_PNP=ATI2VXAE.VXD
    SET W98RW_DDRAW_WC=0
    C:\WINDOWS\W98RW /T C:\WINDOWS\SYSTEM\ATI2VXAE.VXD
    C:\WINDOWS\W32RUN C:\TESTS\W16TEST /V /F C:\DRV\S3E.LOG /L C:\WINDOWS\SYSTEM\ATI2DRAE.DRV /E /P /D

On 86Box 11669 the first Enable returned 6Eh, 640×480×16 and a
58h-byte PDEVICE. The second returned 1, type 5250h and pitch 1280.
Both rectangles read back F800h with zero wrong pixels inside and
zero red pixels outside. DDGET32BITDRIVERNAME named ATID32AE.DLL.
DriverInit returned zero. DDCREATEDRIVEROBJECT returned 1 and
DDHALINFO reported primary F0000000h, 640×480, pitch 1280.
The same direct probe passed on Rage Pro AGP, LT Pro AGP and
Rage XL PCI. All three reported primary F0800000h.

On another fresh disk set W98RW_DISPLAY=C:\WINDOWS\SYSTEM\ATI2DRAE.DRV
before starting W98RW and replace the entire /L tail with /D.
This checks the active GDI screen. Verify the final GDI driver
object result separately. The direct probe does not cover callbacks
through the active screen during DriverInit.

To check the desktop independently, keep W98RW_DISPLAY and run
`W32RUN C:\TESTS\DISPCHK /8` from a 16 bpp boot. At 8 bpp omit /8.
On Rage Pro PCI both starting depths passed with the
[larger PDEVICE](../cleanroom/win16-display.md#changing-the-desktop-depth).
The 16 bpp start also passed on Rage Pro AGP. Check the native
driver flag, pitch 640 at 8 bpp and 1280 at 16 bpp, the two colours
and the copied pixel in both active and restored modes.

The QEMU test drivers W16DISP.DRV and W16RECT.DRV reject a non-null
device type, output file or mode pointer in either Enable call.
With the former GDI32 both W16TEST /D checks failed and DISPCHK
reported a fallback. The updated GDI32 passed both checks and the
8 → 16 → 8 bpp test.

## Reopening the Rage Pro desktop

On the [Rage Pro PCI profile](../../86box/README.md#ati-display-profiles)
boot win98rw once at 640×480×8 with the full BASE package as below.
Keep DDHAL enabled and PCSPK off. Use two separate W32RUN invocations
from a writable disk with no old FIRST.LOG or SECOND.LOG.

    C:\WINDOWS\W32RUN C:\TESTS\DISPCHK.EXE /I
    REN C:\DISPCHK.LOG FIRST.LOG
    C:\WINDOWS\W32RUN C:\TESTS\DISPCHK.EXE /I
    REN C:\DISPCHK.LOG SECOND.LOG

Repeat on the ATIR3 installation with ATIR3.DRV and ATIR3.VXD,
omitting W98RW_VDD_PNP. Keep W98RW_DDRAW_WC=0
on both boots. Set these variables before starting W98RW.
A pass requires two complete reports with Win16
driver 1, pitch 640, red and green read back correctly, a red copy
and PASS. On stock 86Box 11669 ATIR3 passed twice. With BASE the
first report passed and the second stopped at `opening initial desktop`
in DISPCHK.LOG. Windows 98 SE with BASE hangs the same way on its
second start from DOS. See the [scan line comparison](../cleanroom/ati-base.md#second-desktop-on-rage-pro-pci).

## ATI BASE with the default settings

Use the full installation and the [primary display settings](#ati-base-primary-display)
on a fresh disk. Keep the installed binary eBMMode of 01 and
ATI3DRAE.DLL. Do not import OPTIONS.REG. For 8 bpp use

    SET W98RW_PCSPK=0
    SET W98RW_VIDEO=640x480x8
    SET W98RW_DDHAL=1
    SET W98RW_DISPLAY=C:\WINDOWS\SYSTEM\ATI2DRAE.DRV
    C:\WINDOWS\W98RW /T C:\WINDOWS\SYSTEM\ATI2VXAE.VXD
    C:\WINDOWS\W32RUN C:\DISPCHK.EXE /D

With [display buffer support](../cleanroom/vdd.md#the-display-directory-query)
on 86Box 11669, Rage Pro PCI and AGP, LT Pro AGP and XL PCI all passed
from 8 bpp. A recheck on 2026-12-16 (both 86Box builds, GART on
or off, also with the 2026-12-15 build) found that Rage Pro AGP with
the full installation no longer opens the desktop. Without the
display node the driver loads selector 0016h, the raw value the
mini-VDD returned for VDD function 83h (ECX 475C0001h), and stops with
#GP on PCI and AGP alike. The kernel now offers the node at every boot
([C01a](../plan/display.md#c01-rage-pro)). With
`W98RW_VDD_PNP=ATI2VXAE.VXD` and `W98RW_DDRAW_WC=0` the selectors are
right, and after VDD function 87h the driver's USE32 code read a
descriptor through a selector with base 0 at linear 234h. The
[null-pointer page](../STRUCTURE.md) shut since #411 treated that
segment as Win32 code and the read became a page fault; the kernel now
opens the page to every USE32 segment that is not flat (W16TEST 114).
With that fix and the two settings, DISPCHK /D passed from 8 bpp on
Rage Pro AGP and PCI, and HALTEST /V and /T passed at 16 bpp on both
buses (AGP 7,749,632 bytes free, PCI 3,555,328). The same checks
passed with the node as the default and `W98RW_VDD_PNP` unset, and
`DISPCHK /D` on AGP also without `W98RW_DDRAW_WC=0`.

Without `W98RW_DDRAW_WC=0` (C08, build 8ca2425, no other settings):
BASE passed `DISPCHK /D` on PCI and AGP and HALTEST `/V` and `/T` at
16 bpp on PCI (3,555,328 bytes, 86,693 copies/s); ATIR3 passed the same
on PCI (99,573 copies/s). ATIR3 on AGP stopped the kernel at EIP = CR2
= E2000000h right after asking DDRAW.VXD for write combining on its
frame buffer: the Pentium II has MTRRs, so the request is made there
only, and the service left its arguments for the caller to pop, which
ATIR3.VXD does not
([vxd-services.md section 17](../cleanroom/vxd-services.md#17-the-directdraw-devices-services-for-display-vxds)).
With #478 (build 0a1e53a) ATIR3 on AGP passes `DISPCHK /D` and
HALTEST `/V` (7,750,912 bytes) and `/T` (109,093 copies/s, primary
F0800000h) without the override; `DIOCTEST /P` reports no argument
bytes left after service 1, as on Windows 98 SE.

The four parent disks (`atiafull`, `atibase`, `atiasys`, `atistock`)
were lost on 17 December 2026 and rebuilt from the 14 December
`system.img` grown to 1200 MiB (63/16/2438), the BASE files and the
exported registries, or one `DRVINST C:\DRV\DXATI.INF` install boot
for ATIR3. They have no `GAMES` folder; the four `DISPCHK /D` checks
above pass on them.
For a working desktop check display HAL 1, both mode changes, the two colours
and SRCCOPY, DirectDraw released and PASS. PCI also passed from
640x480x16 with /D /8. In the VMM trace check that _LinPageLock
and _LinPageUnLock have the same start page and count of 1,024.
The start page varies. W98RW /T checks the table lifetime at boot.

On Rage Pro PCI, replace DISPCHK with one HALTEST command from the
next section per boot. At 16 bpp /V passed 24 checks with pitch 512
and 3,555,328 bytes free. /T passed repeated copies and fills and
reported driver calls. /M passed the 8 → 16 → 8 and 16 → 8 → 16 round
trips. The 00 control passed /D from 8 bpp with no display buffer
lock in its trace. Also check
[recreation and the GART values](../cleanroom/ati-base.md#locked-display-buffers)
and [Jazz 2](../GAMES.md#jazz-jackrabbit-2-on-rage-pro-pci) at 8 bpp.
After separating [HAL and HEL caps](../cleanroom/ati-base.md#capabilities-and-video-memory),
/T passed at 16 bpp on both PCI and AGP. Jazz 2 again reached CASTLE1
on PCI with all 21 samples readable.

For [driver allocation](../cleanroom/ati-base.md#driver-placement-of-offscreen-surfaces)
record the pitch and free bytes with two identical offscreen surfaces
alive at once. Compare with the same driver on Windows 98 SE. Include
65×32 to distinguish the driver's pitch from DWORD alignment. On PCI
at 16 bpp, BASE and ATIR3 both gave pitch 192 and used 6,208 bytes
per surface. At 8 bpp BASE gave pitch 128 and used 4,160 bytes.

Run /M with two 65×32 video surfaces held across the mode changes.
Both must be lost in the intermediate mode. After returning to the
driver, check that the heap is free. Create a new surface, release
one old surface and restore the other. Check free bytes after each
step and read distinct pixels back from the new and restored surfaces.
On PCI with BASE both directions passed. The 16 → 8 → 16 run also
passed with BASE on AGP, with the 00 control on PCI and with ATIR3
on PCI. With the new placement code and BASE defaults, /T passed
at 16 bpp on Rage Pro PCI and AGP, LT Pro AGP and XL PCI. On PCI
Jazz 2 again started the CASTLE1 game loop at 8 bpp. All 21 samples
were readable, including those after movement and jump input.

### LT Pro AGP and XL PCI with the default start

On 17 December 2026 (build 0a1e53a, 86Box 11669, P3B-F with a
Pentium II for LT Pro AGP `1002:4C42`, the PCI profile for XL
`1002:4752`) BASE was installed with `DRVINST` from `ATII9XAE.INF` and
started without `W98RW_DDRAW_WC` or `W98RW_VDD_PNP`. Each check used a
fresh disk. Both cards passed:

| Check | LT Pro AGP | XL PCI |
|---|---|---|
| `DISPCHK /D` from 8 bpp (8 → 16 → 8) | pass, primary F0800000h | pass, primary F0800000h |
| HALTEST `/V` at 16 bpp | pass, 7,749,632 bytes free, pitch 512 | pass, same values |
| HALTEST `/T` at 16 bpp | 95,013 copies/s, 92,053 fills/s | 86,720 copies/s, 86,720 fills/s |
| HALTEST `/M` 8 → 16 → 8 | pass | pass |
| HALTEST `/M` 16 → 8 → 16 | pass | pass |
| Jazz 2 at 8 bpp | CASTLE1, 16/16 samples | CASTLE1, 16/16 samples |

Jazz 2 1.23 at 640×480×8 on the BASE desktop reached the CASTLE1
game loop on both cards. All 16 samples had the game in front, and
the last four showed the level. JAZZ2.LOG reported 8168 KB of video
memory and found DirectDraw and Direct3D.

No log had a panic or a fault.

## ATI BASE with eBMMode off

The [Windows 98 SE reference](../cleanroom/ati-base.md#windows-98-se-controls)
compares the two settings on PCI. Both passed the 8 and 16 bpp Blt
checks. Only the 3D submission test added bus master transfers.
Use the [escape results](../cleanroom/ati-base.md#escape-controls) to
separate the startup failure from the display version check.

This is an optional control for the full BASE driver on a fresh
win98rw guest disk. Keep ATI3DRAE.DLL in the system directory.
Check that Display\0000 belongs to the BASE adapter and that
its INFO\INFO\3DHAL key contains a one-byte binary eBMMode of 01.
Copy [ATIBASE.REG](../../tests/registry/ATIBASE.REG) to C:\OPTIONS.REG
on that copy only. Do not import it on the host or the Windows 98
reference disk. Use a new copy of the installed disk for each test.

Use the [primary display settings](#ati-base-primary-display) above.
Leave W98RW_DISPLAY unset until after REGEDIT. For the 8 bpp start
the end of AUTOEXEC.BAT is

    SET W98RW_VIDEO=640x480x8
    C:\WINDOWS\W98RW /T C:\WINDOWS\SYSTEM\ATI2VXAE.VXD
    C:\WINDOWS\W32RUN C:\WINDOWS\REGEDIT.EXE /S C:\OPTIONS.REG
    SET W98RW_DISPLAY=C:\WINDOWS\SYSTEM\ATI2DRAE.DRV
    C:\WINDOWS\W32RUN C:\DISPCHK.EXE /D

For 16 bpp use 640x480x16 and append /8 to /D. Check for
`display HAL 1`, both depth changes, matching colours and SRCCOPY,
DirectDraw release and PASS. Both starting depths passed on Rage
Pro PCI and AGP, LT Pro AGP and XL PCI. Before display buffer support
changing only hex:00 to hex:01 on another fresh copy at 8 bpp on
Rage Pro PCI reproduced the
[DirectDrawCreate fault](../cleanroom/win16-display.md#base-driver-settings).

Run [Jazz 2](../GAMES.md#jazz-jackrabbit-2-on-rage-pro-pci) at 8 bpp
on PCI using the same import before starting the shell. Discard
the copy to restore the initial settings.

To check the [driver context](../cleanroom/win16-display.md#directdraw-driver-context)
replace the DISPCHK line with one of the following on each fresh
boot. Keep the same import and W98RW_DDHAL=1.

    C:\WINDOWS\W32RUN C:\TESTS\HALTEST /V
    C:\WINDOWS\W32RUN C:\TESTS\HALTEST /M
    C:\WINDOWS\W32RUN C:\TESTS\HALTEST /T

| Check | Rage Pro PCI | Rage Pro AGP |
| --- | --- | --- |
| /V at 16 bpp | 24 checks, pitch 512, 3,555,328 bytes free | 24 checks, pitch 512, 7,749,632 bytes free |
| /M from 8 bpp | 8 → 16 → 8, primary F0000000h | 8 → 16 → 8, primary F0800000h |
| /M from 16 bpp | 16 → 8 → 16, primary F0000000h | 16 → 8 → 16, primary F0800000h |

The /M test locks the primary after returning from VBE and checks
a driver fill. On PCI at 16 bpp /T also completed the repeated
copy and fill checks with a nonzero count of calls handled by the
display driver. Compare with the [default settings](#ati-base-with-the-default-settings).

## ATI BASE 2D control

Keep the complete BASE installation. On a separate copy of that
disk, before starting win98rw, check that ATI3DRAE.SAV is unused.
From DOS on the copy, run

    REN C:\WINDOWS\SYSTEM\ATI3DRAE.DLL ATI3DRAE.SAV

This isolates the [auxiliary DLL](../cleanroom/win16-display.md#base-driverinit-and-the-auxiliary-dll).
Keep ATI2DRAE.DRV, ATI2VXAE.VXD, ATI2I9AE.DLL and ATID32AE.DLL
in place. To restore the full package on the copy, rename the
file back before boot. The driver files themselves are unchanged.

Use the [BASE settings](#ati-base-primary-display) at 640×480×16.
Set `W98RW_DISPLAY=C:\WINDOWS\SYSTEM\ATI2DRAE.DRV` before W98RW
and keep W98RW_DDHAL=1. Run each check on a fresh boot.

    C:\WINDOWS\W32RUN C:\TESTS\W16TEST /V /F C:\DRV\S3E.LOG /D
    C:\WINDOWS\W32RUN C:\TESTS\HALTEST /V
    C:\WINDOWS\W32RUN C:\TESTS\HALTEST /T
    C:\WINDOWS\W32RUN C:\TESTS\HALTEST /M

On #342 the 2D copy passed W16TEST on Rage Pro PCI and AGP.
DriverInit returned E0007870h and DDCREATEDRIVEROBJECT returned 1.
On PCI, HALTEST /V passed 24 checks including offscreen fills and
copies. It reported 3,555,328 bytes free. HALTEST /T reported
ATID32AE.DLL, primary F0000000h, pitch 1280 and a nonzero count
of calls handled by the display driver. On a fresh copy with the
complete package, W16TEST /D stopped in DriverInit.

Repeat /M starting at 640×480×8 too. Both PCI runs on the 2D copy
activated the ATI HAL, selected the intermediate VBE mode and then
faulted before the mode return check passed. With a diagnostic GDI32
on the 16 bpp start, GDI entered ReEnable for the original 16 bpp
desktop. The client reported an access violation at 0000000Ch
before the driver call returned. DISPCHK exercises a
different GDI path. [Jazz 2](../GAMES.md#jazz-jackrabbit-2-on-rage-pro-pci)
can start at 8 bpp without that round trip.

To isolate ReEnable from the intermediate VBE mode, boot the 2D
copy at 640×480×8. Use the same display settings as above and run

    C:\WINDOWS\W32RUN C:\DISPCHK.EXE /D

Repeat with W98RW_DDHAL=0 on a fresh boot. With DDHAL enabled on
Rage Pro PCI, the 2D control reached CDS_TEST and then faulted
during the real mode change. With DDHAL disabled, DISPCHK passed
the change, readback and restore with ATI2DRAE.DRV still driving
the screen. ATIR3 passed with its HAL enabled. See the
[DriverInit controls](../cleanroom/win16-display.md#reenable-after-driverinit).

On Windows 98 SE run `C:\DISPCHK.EXE /D` from the 8 bpp desktop
with the complete package. Expect 8 → 16 → 8, matching readback
and PASS. Removing the auxiliary DLL from the load path there
also caused a [fault during the mode change](../cleanroom/win16-display.md#changing-depth-with-directdraw-open-on-windows-98-se).

## Offscreen DirectDraw control

Run the same `HALTEST.EXE /V` on both systems at the desktop depth.
Use `W32RUN HALTEST /V` with the display settings of the /T run above
on win98rw. On Windows 98 SE use a writable current directory and
read HALTEST.LOG there. This check uses DDSCL_NORMAL, queries both
sets of caps and requests two 256×256 offscreen video surfaces.
It locks one, checks the pitch, fills both with different colours and
checks opposite corners after the first fill and the copy. It skips
the primary lock and speed loops. HALTEST stops on the first failure,
so a failed creation cannot be followed by a call on a missing surface.

The [PCI reference](#windows-98-se-control-on-rage-pro-pci) used the
in-box driver. Set Windows 98 SE to 640×480×16 before running the test.
On win98rw boot at that depth with W98RW_DDHAL=1. The same test binary
gave these results in 86Box build 11669.

| System | Device caps | Total / free video bytes before creation | Result |
|---|---|---:|---|
| Windows 98 SE | 14C07FC1h | 3,556,608 / 3,556,608 | 24 checks passed, pitch 512, 2 bytes per pixel |
| win98rw #308 | F4408240h | 614,400 / 0 | Check 5, first CreateSurface returned 8876017Ch |
| win98rw after fixing selector bases | F4C0FFC1h | 4,179,968 / 3,556,608 | Both surfaces and pixel checks passed, pitch 512, 2 bytes per pixel |
| win98rw with separate HAL and HEL caps | 14C07FC1h | 3,556,608 / 3,556,608 | 24 checks passed, pitch 512, 2 bytes per pixel |

The Windows 98 SE device caps match the caps in the
[diagnostic SetInfo](../cleanroom/win16-display.md#win16-escape-during-driverinit)
on win98rw. The old GetCaps combined the driver and HEL flags and
included the 623,360 bytes before the heap in the total. The current
driver result excludes them. HALTEST /T with W16DISP and W16RECT
also checks that the total stays constant while two surfaces occupy
video memory, compares GetAvailableVidMem and checks free space on
release. Run those tests at 8 bpp in QEMU. W16DISP also exercises
the display HAL's FourCC list and overlay callbacks. Look for
`driver FourCC overlays: PASS`. W16THAL accepts a 70×32 UYVY
offscreen and leaves allocation to DirectDraw. HALTEST reads the
last byte of the last row and checks that a short driver buffer is
rejected. W16THAL also checks both resolved keys
in the UpdateOverlay callback. HALTEST checks a missing key, conflicting
flags, range rejection, creation with a key and an override after
removing a key. To compare displayed pixels, use the
[colour bars on Rage Pro PCI](../cleanroom/ati-base.md#packed-yuv-overlays)
and [two background colours](../cleanroom/ati-base.md#overlay-colour-keys)
with 86Box screenshots on both systems.

W16DISP also tests [overlay chains](../cleanroom/ati-base.md#overlay-flipping-chains).
W16THAL checks the complete attachment list, returns busy on a
nonwaiting flip and makes the first waiting flip retry. Check the
front byte after each call and free memory after a partial rotation.
The test driver also fails partway through creation and returns two
pointers into the same block in a separate request. Both failures
must leave the original amount of video memory free.

Look for `driver primary pages: PASS` in the W16DISP run. The test
driver first allocates each back buffer with a 64-byte prefix, then
supplies only the pitch. The heap fits one back buffer. Request two
to check rollback with explicit video memory and the system memory
fallback with automatic placement. With one back buffer check the
displayed address, Lock bytes, busy reply, GDI page, loss on re-entry
to exclusive mode, Restore and final release after a flip.

Look for `GDI desktop change: PASS` in both HALTEST runs. W16DISP
rejects the request for 16 bpp. W16RECT changes to RGB555 while its
test HAL still reports the 8 bpp heap. The window procedure must
already see the new depth in DirectDraw during `WM_DISPLAYCHANGE`.
Check that the stale HAL stays inactive, the old video surfaces are
lost, the system surface keeps its pixels and colour key and the heap
returns at 8 bpp. Check that a lost surface rejects key changes and
retains its original value on Restore. Compare the
[overlay mode changes](../cleanroom/ati-base.md#overlay-mode-changes)
on both ATI packages. Repeat the switch between opens with DDRAW.DLL
still loaded.
Compare with [Rage Pro on Windows 98 SE](../cleanroom/ati-base.md#desktop-changes-with-directdraw-loaded).

HALTEST checks [certification](../cleanroom/ati-base.md#directdraw-certification)
on the device and HEL, including the disabled device in emulation-only
mode. Hardware-only mode must keep the disabled HEL's dwCaps2 at zero.
Check that IDirectDraw7 reports WHQL level 1 with the test HAL.
DXTEST also requires HEL dwCaps2 to equal DDCAPS2_CERTIFIED and each
enabled or disabled device to report CANRENDERWINDOWED.

On W16RECT look for `DirectDraw desktop return: PASS`. Start at
640×480×8, switch temporarily to 16 bpp through GDI and restore before
changing modes. The temporary mode must stay. Use SetDisplayMode to
switch to 8 bpp and back to 16. Leave exclusive through version 1 and
release the object. Check that the DC still reports 16 bpp. Reopen,
switch to 800×600×16 and back to 640×480×16, then call
RestoreDisplayMode. Check the original RGB555 masks. Switch to 800×600×16
through DirectDraw and leave exclusive mode through version 1.
The window must still see the game mode. Explicit restore must bring
back the 8 bpp driver heap and report 8 bpp during WM_DISPLAYCHANGE.
Also check automatic restore through version 2 and on final release.

The same test toggles each source bit on 33-pixel XRGB8888 rows.
Check the [effective key masks](../cleanroom/ati-base.md#reproducing-the-comparison)
on the 8 bpp desktop and on W16RECT's RGB555 desktop. A mirror and
a stretch must leave the plain copy's remembered mask intact. A
read-only source lock must clear it. On W16RECT also check that an
emulation-only object opened at 16 bpp still reports RGB555 after
GDI switches to 32 bpp and that a new primary has 32 bpp.
HALTEST also checks overlapping BltFast and partial source copies.
DXTEST checks [clipped stretches](../cleanroom/ati-base.md#clipped-stretches)
at 8, 16 and 32 bpp, including mirrors, one-pixel intervals and
the border around a keyed copy.
Check that all four HEL effect masks include integer scaling on
both axes and that W16THAL's directional masks stay zero. In an
emulation-only session, [arithmetic stretching](../cleanroom/ati-base.md#stretch-effects)
must fail without writing pixels, including on an equal-size copy.

The available byte counts come from GetCaps. No driver call count
is inferred on Windows 98 SE, which lacks W98RW_DDHalCalls.

## Windows 98 SE control on Rage Pro PCI

Use a copy of the Windows 98 SE disk on the same Soltek PCI profile,
build 11669, 1002:4750 revision 5Ch, 4 MiB. The in-box DXATI.INF
selected ATIR3. Reboot after hardware detection. The first boot wrote
FailReason 0Bh. On the next boot the active device reported zero.

For the BASE control a second copy used the 69 installed files from
the win98rw ATII9XAE.INF installation and its display class and ATI
software keys. A fresh Display class number was used and the PCI
instance's Driver value pointed to it. This exercises the installed
package. Leaving the package in C:\DRIVER alone did not select it
automatically. Check the active PCI instance, its Driver value and
the corresponding DEFAULT and INFO subkeys before comparing results.

| Active package | DEFAULT driver and mini-VDD | MMIO | Linear | Desktop test |
|---|---|---:|---:|---|
| Windows 98 SE | ATIR3.DRV and ATIR3.VXD | 1 | 0 | 640×480×8 → 16 bpp, both colours read back |
| BASE | ATI2DRAE.DRV and ATI2VXAE.VXD | 1 | 1 | 640×480×8 → 16 bpp, both colours read back |

The [control results](../cleanroom/win16-display.md#rage-pro-in-86box-build-11669)
rule out a missing driver package or an unsupported PCI ID as the
explanation for both failures. They do not test DirectDraw or the
actual Mobility M1.

## Windows 98 SE control on Rage Pro AGP

Use a separate copy of the SE disk with the [AGP profile](../../86box/README.md#ati-display-profiles)
and saved board NVR. The control used 86Box 11669, ASUS P3B-F,
Pentium II Deschutes 233 MHz, 64 MiB RAM and mach64_ragepro with
8 MiB, 1002:4742 revision 5Ch.

1. In the hardware wizard for the Intel 82443BX Pentium II Processor
   to PCI bridge with GART support, use the recommended search with
   no extra media. SE finds C:\WINDOWS\INF\MACHINE2.INF. Finish the
   wizard and let Plug and Play select ATI 3D Rage Pro (atir3) from
   DXATI.INF. Restart before checking the display class.
2. Check the Driver value under
   `Enum\PCI\VEN_1002&DEV_4742&SUBSYS_00000000&REV_5C\000800`.
   The in-box installation used Display\0003 on this disk.
3. Clone the booted SE disk for BASE. As in the PCI control, copy
   the 69 files installed by ATII9XAE.INF for this adapter on win98rw.
   Check each by SHA-256. Copy the corresponding Display\0000 and ATI
   software keys under a free number (0004 here), preserving the AGP
   MatchingDeviceId. Set the active instance's Driver to Display\0004.
   Reboot and check for RAGE PRO TURBO AGP 2X. This tests an installed
   package and does not exercise automatic INF selection for BASE.

The first wizard used a local SDL build for screenshots and keyboard
input. Both installations passed on fresh boots with unmodified 11669.
FailReason and ErrorCode were zero. ATIR3.DRV and ATIR3.VXD reported
MMIO 1 and Linear 0. ATI2DRAE.DRV and ATI2VXAE.VXD reported MMIO 1
and Linear 1. From 640×480×8 both CDS_TEST and the actual switch to
16 bpp returned zero. Red and green FillRect read back as 000000FFh
and 0000FF00h. Run the [DirectDraw memory comparison](../cleanroom/ati-base.md#local-and-nonlocal-video-memory)
from a fresh 8 bpp desktop with BASE defaults.
