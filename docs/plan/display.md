# Stage 6. Installed display drivers

[Work order](../PLAN.md#work-order) · [ATI models and packages](../ATI.md) · [2D and games](games.md)

Use the driver selected for the guest PCI ID. Record the commit, emulator
build, board, CPU, RAM, video memory, BIOS settings, package version,
environment overrides and initial depth. Compare the two systems on the
same profile. The [86Box PCI and AGP profiles](../../86box/README.md#ati-display-profiles)
also differ in board, CPU and video memory.

## C. Rage and AGP

| ID | State | Next result or control |
|---|---|---|
| C01 | Done (#446, #456, #459, #462, #464) | [ATIR3 and full BASE](#c01-rage-pro) pass on Rage Pro PCI and AGP with the default start. Keep the `eBMMode=00` control separate. |
| C02 | Done (#482) | LT Pro AGP `1002:4C42` is the closest M1 stand-in. With the default start BASE [passed](../testing/rage-pro.md#lt-pro-agp-and-xl-pci-with-the-default-start) `DISPCHK /D`, HALTEST `/V`, `/T` and `/M` in both directions, and Jazz 2 reached the CASTLE1 game loop at 8 bpp. |
| C03 | Done (#482) | XL PCI `1002:4752` passed the same checks as C02, including Jazz 2. |
| C04 | Done (#434) | The [host bridge selects the miniport](../cleanroom/gart.md) through `GARTMiniports`. Registration and loading of `PCIMP.PCI` are covered. |
| C05 | Done on 440BX (#434) | Both [GARTTEST runs](../testing/gart.md) passed on 86Box, including reads and writes through the aperture. QEMU uses `TESTMP.PCI`. |
| C06 | Done (#439, #465, #467, #476, #486, #487, #791) | C06a passed with a 1 MiB test heap. [C06b](#c06-nonlocal-video-memory) is measured. C06d Done (#467, #476, #486): BASE on AGP lists SE's 28 MiB nonlocal heap. C06c Done (#487): driver blit caps per direction, textures placed in the nonlocal heap first as on SE. DISPLAYINFO has the monitor's data as on SE (#791). The [second start on AGP](#second-start-on-agp) is a limit of the emulator, the same on SE (#793). |
| C07 | Done (#464, #483) | The kernel offers the display node to the installed mini-VDD at every boot, as SE; `W98RW_VDD_PNP=0` turns it off. BASE and ATIR3 on Rage Pro, and BASE on LT Pro AGP and XL PCI (C02, C03), pass with it. On [QEMU RV100](../testing/radeon.md) the default boot gives the same `CR 0, CF 1` and 20 registered functions as SE; EnableDevice stays with D04. |
| C08 | Done (#446, #464, #478) | `W98RW_W16PTR` was removed and display PnP is the default. Without `W98RW_DDRAW_WC=0` and `W98RW_VDD_PNP` (build 0a1e53a): BASE passes `DISPCHK /D` on AGP (Pentium II) and PCI, HALTEST `/V` and `/T` on PCI; ATIR3 passes on PCI and, after #478 (DDRAW.VXD service 1 pops its arguments as on SE), on AGP (`/D`, HALTEST `/V`, `/T` 109,093 copies/s). `W98RW_DDRAW_WC=0` stays a diagnostic. |

### C01. Rage Pro

Use 86Box 11669 without a sound card. Start each independent probe on a
fresh disk copy. Keep a direct `/L` test separate from a test on the
active GDI screen.

1. **C01a · Full BASE.** Recheck the [first desktop](../testing/rage-pro.md#ati-base-with-the-default-settings)
   on P3B-F with Rage Pro AGP `1002:4742` at 640×480×8, `eBMMode=01`
   and `ATI3DRAE.DLL` present. Compare with SE and use PCI `1002:4750`
   as a control. On 16 December 2026, with GART both on and off,
   loading selector `0016h` after VDD 83h (`ECX=475C0001h`) caused a
   general protection fault. Compare the mini-VDD reply and selector
   at the first divergence. With explicit display PnP the stop at
   `DF:2380` after VDD 87h was the null-pointer page closed to the
   driver's USE32 segment: fixed in #462, W16TEST 114. With explicit
   PnP and `W98RW_DDRAW_WC=0` the first desktop, `DISPCHK /D` and
   HALTEST `/V` and `/T` now pass on AGP and PCI. Keep [A06](games.md#a-directdraw-and-gdi)
   separate. If the desktop opens, take the C06b measurements.

   **Done (#462, #464).** The selector `0016h` came from the mini-VDD
   never getting the display node: Windows 98 SE offers it at every
   boot, win98rw did so only with `W98RW_VDD_PNP`. With the node as the
   default (build 310914d, 86Box 11669, no override of display PnP),
   `DISPCHK /D` from 8 bpp passed on AGP and PCI with
   `W98RW_DDRAW_WC=0` and on AGP with no settings at all; HALTEST `/V`
   and `/T` at 16 bpp passed on AGP (7,749,632 bytes, 94,800 copies/s).
2. **C01b · Stock ATIR3.** The `EnableDevice` stop in #444 predates the
   [NE type 11/13 correction](../cleanroom/win16-display.md#ne-fixups-of-types-11-and-13)
   in #446. W16TEST 72 covers the fixups. Repeat the [driver test](../testing/rage-pro.md)
   on PCI and AGP, initially without `W98RW_VDD_PNP` and with `W98RW_DDRAW_WC=0`.
   Run the explicit PnP control separately. This can proceed if C01a stops.

   **Done (#446, #456, #459).** On 86Box 11669 with CI builds e7dadd9 and
   #456, without `W98RW_W16PTR`, with `W98RW_DDRAW_WC=0`, AGP and PCI:
   `EnableDevice` AX = 1 at 8 bpp (pitch 280h) and 16 bpp (pitch 500h),
   PDEVICE type 5250h; PATCOPY/SRCCOPY readback passes at 16 bpp;
   DISPCHK passes 8 → 16 → 8; active `W16TEST /D`, HALTEST `/V` and `/T`
   pass (HAL, primary F0000000h, pitch 1280); `/M` passes from 8 and
   16 bpp with the driver and its HAL kept at the other depth (#456).
   The explicit PnP control gives the same results. NE fixup type 9
   and the mini-VDD's zero VRAM size are explained in #459. Open: the
   direct `/L` probe [faults](../cleanroom/win16-display.md#rage-pro-directdraw-object-creation)
   (no Windows counterpart). `DriverInit` returns zero on the active
   screen on SE as well ([DIPROBE](../cleanroom/win16-display.md#driverinit-on-the-active-screen));
   only the DDVERSIONINFO escape result differs (−1 on SE, 0 here).

For each bus and package record both depths, `EnableDevice`, PDEVICE type
and pitch, pixel readback after PATCOPY and SRCCOPY, active `W16TEST /D`,
`DISPCHK /D` and [HALTEST](../testing/rage-pro.md#offscreen-directdraw-control)
`/V`, `/T` and `/M /T` starting at 8 and 16 bpp. Record HAL, HEL or VBE
use and primary ownership after the return to the desktop. At a failure
keep the smallest reproducer and mark the remaining checks untested.

### C06. Nonlocal video memory

**C06a.** [HALTEST /N](../cleanroom/gart.md#7-directdraw-nonlocal-heaps)
on `wdm.img` exercises the test heap in the video group
(`make test TEST_GROUPS=video`). A passing chipset test alone cannot
establish what the installed display driver exposes.

**C06b.** On P3B-F with `PCIMP.PCI` and full BASE, run [NLPROBE](../testing/gart.md)
at 640×480×8 on both systems. Capture `GARTAddress` and `GARTPhysAddress`
before and after `DirectDrawCreate` and after release. Compare caps, total
and free bytes, surface and texture creation, Lock and readback. Check
copies in both directions, memory return and mode changes separately.
[SE exposed 28 MiB](../cleanroom/ati-base.md#local-and-nonlocal-video-memory)
on this profile. Derive the size and address from the reservation.
Use PCI and `W98RW_GART=OFF` as controls. Without a reservation the
runtime must leave the nonlocal heap flags clear.

Measured (#465, 86Box 11669, build dc1f6e1, 640×480×8, no display
overrides but `W98RW_DDRAW_WC=0`). The kernel loads `PCIMP.PCI` (it
needs `PCI.DLL` in SYSTEM), the driver reserves 1,024 GART pages
through VDD 83h `ECX=1Eh` (linear E0008000h, aperture E6000000h) and
`GARTTEST /A` passes. DirectDraw still has 8,056,832 local bytes and no
nonlocal heap: caps2 48B87Dh, nonlocal requests fail with
`DDERR_NONONLOCALVIDMEM`, `GARTAddress` E0008000h, `GARTPhysAddress` 0.
SE on the same profile: caps2 48BE7Ch, 29,360,128 nonlocal bytes,
C89EA000h and E6000000h, and an untyped texture goes to nonlocal
memory. PCI and `W98RW_GART=OFF` leave the flags clear on win98rw, as
required. `W16TEST /D` shows why: on AGP and PCI the 16-bit DDHALINFO
lists one heap, the local one (`F084F800h`–`F0FFE7FFh` on AGP), with
caps2 40B87Ch, so the runtime has no nonlocal template. 32 MiB of
aperture less the driver's 4 MiB is SE's 28 MiB.

**C06d.** Find which answer makes BASE list a nonlocal heap on SE:
the VDD 83h `1Eh`/`1Fh` replies, the DDRAW VxD, the registry or a later
`DDHAL_SetInfo`. Copies, memory return and mode changes wait for it.

Partial (#467). Two differences from SE are fixed and measured on the
C06b profile. `GARTPhysAddress` is now E6000000h as on SE: the
driver translates `GARTAddress` through the
[read-only directory view](../cleanroom/vdd.md#the-display-directory-query),
which now maps committed GART pages to their aperture address. The
AGP command registers now match SE at boot (440BX A8h = 302h, Rage
Pro 58h = 07000302h, [gart.md](../cleanroom/gart.md#agp-enable)).
The 16-bit DDHALINFO still lists one heap with caps 0, where SE's
local heap excludes `DDSCAPS_NONLOCALVIDMEM`. Ruled out on win98rw:
the `DDRAW.DLL` file version (4.06 to 4.09 give the same result) and
the 32-bit driver's registry reads (`W98RW_REGTRACE=1`: only
`DDHAL\AGPEmulate` and `3DHAL\noagpwc`, both absent, see
[ati-base.md](../cleanroom/ati-base.md#local-and-nonlocal-video-memory)).
VDD API BFh, which the driver calls once per mode, is not provided on
SE either ([VDDPROBE](../cleanroom/vdd.md#displayinfo-on-windows-98-se)).
The two answers left then are now compared too (#791): win98rw finds
the monitor by DDC and gives [its data](../cleanroom/vdd.md#monitor-data)
in DISPLAYINFO as SE, and the mini-VDD's
[83h replies before `DDHAL_SetInfo`](../cleanroom/vdd.md#bases-queries-before-ddhal_setinfo)
are the same on both systems.

Also ruled out (#476): the escapes the ATI DLLs send before SetInfo (the
read escapes 7302h, 73F0h, 7306h, 7313h give SE's replies apart from
addresses), their INI reads (all defaults, no `ATIDDRAW.INI` on either
system), the runtime version in `DDVERSIONINFO` (5.00 to 8.00), the
first parameter of `DDCREATEDRIVEROBJECT`, and the PCI instance name:
SE calls the AGP card `PCI\...\000800`, win98rw called it
`BUS_01&DEV_00&FUNC_00`; the kernel now uses SE's name
([configmg.md](../cleanroom/configmg.md#1-the-display-adapters-devnode)),
with no change to the heaps. The driver's data segment (`NLPROBE /D`)
already differs from SE before `DirectDrawCreate` in about 400 words,
among them bus-type looking flags, so the choice is made when the
desktop is enabled, not during `DirectDrawCreate`
([ati-base.md](../cleanroom/ati-base.md#driver-data-before-directdrawcreate)).

Done (#486). The mini-VDD's AGP answer (query 16h) was the cause:
SE 3, win98rw 0, because `_GetVxDName` gave no name for VMM's
`_GARTReserve` entry ([ati-base.md](../cleanroom/ati-base.md#the-agp-query-to-the-mini-vdd)).
With the kernel naming it after VMM, BASE lists the nonlocal heap and
DirectDraw has 29,360,128 nonlocal bytes as on SE.

**C06c.** Compare direction-specific nonlocal blit caps and automatic
placement against the operations the installed driver actually accepts.

Done (#487). `NLPROBE /B` on SE and win98rw with BASE on Rage Pro AGP:
all 18 Blt/BltFast copies between system, local and nonlocal memory
matched. Two differences were fixed: win98rw reported the HEL's
SVB/VSB/SSB caps instead of the driver's, and placed textures with no
memory kind in local memory where SE uses the nonlocal heap first with BASE
([ddraw.md](../directx/ddraw.md#video-memory-heap)). HALTEST /N checks both.

#### Second start on AGP

**Done (#793), an emulator limit.** Reported while checking C06 on 86Box
(P3B-F, Rage Pro AGP, BASE): a second program that uses DirectDraw
stopped in `DirectDrawCreate` when both were started from the DOS
prompt. It is the wait already described for PCI under
[A06](games.md#a-directdraw-and-gdi): BASE polls for a scan line that the
text mode of 86Box's Rage Pro never reaches. It comes from starting the
desktop again, not from DirectDraw or AGP:

- While one desktop stays up, three DirectDraw programs in a row work
  on win98rw, and two on Windows 98 SE.
- Windows 98 SE hangs at the same instructions of the driver when it
  returns from "Restart in MS-DOS mode".
- PCI hangs too, contrary to the first report.
- With the changed Rage Pro model both systems start again on AGP.

The [scan line comparison](../cleanroom/ati-base.md#second-desktop-on-rage-pro-agp)
has the runs. win98rw needs no change.

## D. Radeon and Mobility

| ID | State | Next result or control |
|---|---|---|
| D01 | Done (#417) | Check the guest ID against the [package table](../ATI.md) before every comparison. |
| D02 | Done (#427) | The INT 2Eh request `800000ECh` is handled. Keep `KeQueryPerformanceCounter` in VXDTEST 15. |
| D03 | Done (#427, #430, #483, #502) | RV100 `1002:5159` with EXTRA registers 20 of 62 functions. SE also returns `CR=0, CF=1` and omits `CONFIG_START` for this mini-VDD. [Rechecked on 18 December 2026](../testing/radeon.md#mini-vdd-registration-d03): the default boot and `W98RW_VDD_PNP=ATI2VXAG.VXD` give SE's answer and InquireInfo 10FF006Eh, `W98RW_VDD_PNP=0` sends no notification. |
| D04 | Partial (#432, #442, #492, #494): matches SE as far as QEMU goes | [QEMU RV100](../testing/radeon.md#with-an-ati-video-bios) runs an ATI Radeon 7000 BIOS with a QEMU PLL patch. Five OS differences in EnableDevice fixed; win98rw now sets up the same PCI GART and CP ring as SE and waits for the CP at the same place as SE (QEMU has no CP). Require `EnableDevice` and a valid PDEVICE at 8 and 16 bpp: this needs an emulator with the RV100 command processor. |
| D05 | After D04 | Check GDI pixel readback and both mode transitions. |
| D06 | After D05 | Test primary ownership, Lock, copies and restore through the installed HAL. The built-in `ati.img` path is a separate control. |
| D07 | After D06 | Log a software-rendered game through play, focus changes and exit. |
| D08 | Done (#503) | M1 `4C4D` and LT Pro `4C42` share BASE `MACXW4`. Find an OEM INF for M6 `4C59/4C5A`. EXTRA for `5159` lacks these IDs. Record the limits of comparisons for panels, power and chip-specific behaviour. [Reviewed on 18 December 2026](../ATI.md#mobility-radeon-m6-oem-inf): Compaq SoftPaq SP20627 (4.13.9013) names 4C59 only with Compaq subsystems `B1110E11` and `B11B0E11`, so another maker's M6 and every 4C5A still select VBEMP; its `M6_ENU` uses the RV100 driver family at older versions. The [limits](../ATI.md#limits-of-the-emulated-comparisons) of the M1 and M6 stand-ins are listed there. Host check: `make check-drivers` (subsystem-only models). |

## E. Other display drivers

| ID | State | Next result |
|---|---|---|
| E01 | Done (#811) | S3 `DDRAW.VXD` service 1 [with and without MTRRs](../testing/s3.md#write-combining-with-and-without-mtrrs-e01) against Windows 98 SE on a 486, a Pentium MMX and a Pentium II. S3.VXD gets the same answers and the same write-combining MTRR for its 2 MiB. Without MTRRs service 0 answers as on SE. With them, other requests than the driver's differed: uncached and cached ranges, sizes that take several MTRRs and error codes now give SE's MTRRs and codes, for NTKERN's service 10 too. The gain in speed cannot be seen in 86Box, which gives write combining no timing of its own. |
| E02 | Done (#504) | [Trio64V2/DX](../testing/s3.md#depth-change-against-windows-98-se-e02) passes `HALTEST /M /T` in both directions on the 486 and Pentium MMX boards. The intermediate depth is set by the driver (VDD and ReEnable), not VBE, as on Windows 98 SE. GlobalDOSFree now clears a freed ES (W16TEST 118). Free video memory Done (#682): the VDD's 4-plane area (#513) and the driver's second heap, which DirectDraw did not use, made the difference; [totals and places are now SE's](../testing/s3.md#free-video-memory-as-on-windows-98-se-e02). Narrow surfaces side by side Done (#685): the heap is divided [by SE's rules](../testing/s3.md#narrow-surfaces-side-by-side-e02), 420 surfaces of 64×64 fit as on SE (42 before). Refusals by the driver's caps Done (#692): surfaces wider than the screen, and textures and depth buffers in video memory, [get SE's errors](../testing/s3.md#what-the-drivers-caps-rule-out-e02). Kinds and formats of surfaces and overlays on the S3 Done (#700): [as on SE](../testing/s3.md#kinds-and-formats-of-surfaces-overlays), with a few differences left there. |
| E03 | Needs a package | Find an exact C&T 69000 `102C:00C0` INF. Verify selection and installation separately from generic VBEMP. |
| E04 | Done (#505) | Reuse the [70CT stand-ins](../../86box/README.md#nfs-ii-se-profiles-for-86box-60-build-9001) at 120 and 166 MHz with the same board and GPU. Check boot, GDI and modes. [Checked on 18 December 2026](../testing/chips.md#boot-gdi-and-modes-against-windows-98-se-e04): both clocks give the same results on each system. SE has no 69000 driver and runs VGA.DRV at 640×480×4 (GDI passes, DirectDraw refused); win98rw's VBE desktop passes `DISPCHK /I`, `/D` and `/D /8` and sets all 9 GDI and 18 exclusive DirectDraw modes. 86Box master since 0d6c6389 crashes on the 69000 frame buffer; see the [fix](../testing/chips.md#86box-master-and-the-69000). |
| E05 | Done (#506) | On the Libretto 20 profile with GD5429 check VFlatD, banked VBE, surface loss and return to 8 bpp. [Checked on 18 December 2026](../testing/gd5429.md#vflatd-banked-vbe-lost-surfaces-and-the-return-to-8-bpp-e05) against Windows 98 SE (which detects the card as "Cirrus Logic 5429/30/34"): the driver desktop locks the primary at the VFlatD base, `DISPCHK /I`, `/D`, `/D /8` and `HALTEST /M` (8 → 16 → 8 through the driver) pass on both systems, and the banked VBE desktop passes its own checks. Fixed: `DDCAPS_BANKSWITCHED` for a VFlatD primary, and the back buffers of a primary chain go into the heap when the HAL has no `CreateSurface` (LOSTPROBE at 640×480×8 now matches SE; `HALTEST /B`, `W16BANK.DRV`). Heap size Done (#513): the VDD reserves the mini-VDD's VGA 4-plane area after the screen, so CIRRUSMM's heap starts where SE's does (`HALTEST /B /A`). [A04](../testing/gd5429.md#24-bpp-mode-masks-a04) now covers 24 bpp masks on W16BANK and the GD5429. [DOS windows](../testing/gd5429.md#dos-windows) Done (#704): they had no screen on any desktop behind a VBE 1.2 bank window. A [card with 2 MiB](../testing/gd5429.md#2-mib-of-video-memory) Done (#708): its driver did not start, as VFlatD and GDI32's bank windows ended at 1 MiB; all eight modes now have SE's pixels. Direct3D 8 and 9 Done (#711): [right colours](../testing/gd5429.md#colours-of-direct3d-8-and-9) when the driver lists 5-6-5 and shows 5-5-5. Done (#716): they [offer only the formats](../directx/d3d8.md#which-formats-are-offered) that have a mode, so none of 32 bits here, and `Present` converts faster. |
| E06 | Needs devices | Test C&T 65550 `102C:00E0` and NeoMagic NM2200 `10C8:0005` with matching models and packages. Neither 69000 nor Cirrus validates them. |
| E07 | Done (#507) | For each PCI ID report INF selection, installation, registration, desktop, GDI, HAL and game separately. Keep a version and reproducer for each result. [Reported on 18 December 2026](../testing/display-ids.md#the-matrix) for the emulated cards. A card without a driver now gets Windows 98 SE's standard PCI adapter (hardware key, `Display` driver key, `EnumDisplayDevices`), [checked against SE](../testing/display-ids.md#a-card-without-a-driver) on QEMU's VMware SVGA; DRVINST `/F` still offers a pack driver for it. Installation automation per class stays with G07. |
| E08 | Done (#674 and follow-ups) | The remaining display drivers that the pack and 86Box have in common [run and pass](../testing/drivers.md#matrox-rendition-rage-128-and-others): Rage 128, Verite V1000 and V2200, TGUI9440, MediaGX, VBEMP, and SE's own on the Matrox Millennium and Mystique. (1) Done (#698): the [Matrox Impression Plus](../testing/drivers.md#matrox-impression-plus) runs its `MGA.DRV` as on SE. It needed [VFlatD's function 3](../cleanroom/vdd.md#a-window-switched-by-the-driver) and the ES that DIBENG returns. Its lines: Done (#725), [SE's pixels](../testing/drivers.md#lines-of-the-impression-plus). DirectDraw's answers with a driver that has no HAL: Done (#705), [as on SE](../directx/ddraw.md#a-display-driver-without-a-hal). (2) Done (#682): DirectDraw now uses the second heap of the Millennium's HAL too and counts SE's 8,081,408 bytes at 640×480×8, 3,887,104 before. (3) Done (#784): GDI32 uses the [bitmaps that the Rage 128's driver keeps in video memory](../testing/drivers.md#rage-128-bitmaps-in-video-memory), which have a pitch of their own. (4) Done (#784): the V2200 no longer logs `Call_When_VM_Returns: too many waiting`; an interrupt simulated for a DPMI client went back past the VxD that waited for it. (5) Done (#796): [every mode of the drivers](../testing/drivers.md#every-mode) and [Glide, SGL, VeriteGL and RRedline](../testing/drivers.md#the-3d-boards-own-apis) run as on SE. RRedline's triangles and Glide in DOS programs: Done (#807), the same pixels as on SE; `GLIDE2X.OVL` of the Voodoo 3 and the Banshee did not run in a DOS window before. |
