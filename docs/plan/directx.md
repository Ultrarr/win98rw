# Stage 6. DirectX and drivers

[All stages](../PLAN.md#stages) · [Work order](../PLAN.md#work-order)

The state of each stage DX-0…DX-10 and what is left of it is in
[directx/plan.md](../directx/plan.md); it is not repeated here. In short:
DirectDraw 1–7, DirectSound with capture, DirectInput with joysticks,
Direct3D 3–9 on a software rasterizer, retained mode, DirectMusic, Video
for Windows, DirectShow and MPEG-1 work and are tested in CI. Our own 2D
drivers cover the Cirrus, C&T, NeoMagic, Mach64 and Radeon chips of the
main laptops. The Windows 98 Cirrus driver draws the desktop and serves
DirectDraw through its HAL at desktop mode. On the 86Box GD5429 the
banked VBE path (#279) and the driver's VFlatD mapping (#280) both
reach a race in [NFS II SE](../BENCH.md#nfs-ii-se-on-the-86box-gd5429).
Hardware 3D through vendor drivers (DX-7) follows laptop validation.

Hardware makers' Windows 98 display drivers: a static check of a
driver pack ([DRIVERPACK-SURVEY.md](../DRIVERPACK-SURVEY.md), #145) says
which imports each file misses. After the work on it (#146–#150, #154,
#157) 43 of the pack's 44 display `.DRV` files and 85 of their 100 VxDs
find everything they link to. Keep these historical import counts separate
from [INF selection](../DRIVERPACK.md#display-coverage-on-the-laptop-profiles)
and from [runtime results](../directx/plan.md#display-driver-checks-in-86box).

Next display work on emulators, in order:

1. The [Windows 98 SE S3 Trio64V2/DX driver](../testing/s3.md)
   on the 486 PCI control passed the pixel checks, primary Lock and
   offscreen HAL copies at desktop depths of 8 and 16 bpp. The
   [paired race](../BENCH.md#nfs-ii-se-on-the-86box-trio64v2dx)
   now returns to the driver's primary after a 16-bit VBE intro
   when the desktop starts at 8 bpp. Changing to a depth other than
   the driver's initial depth still requires VBE.
   Defer the DDRAW service 1 ABI investigation on CPUs with WC MTRRs
   while testing ATI. Keep the existing calling convention.
2. [Windows 98 SE and BASE](../testing/rage-pro.md) install on
   Rage Pro AGP and PCI. With explicit display PnP, BASE returns valid
   selectors on both cards, Rage XL and LT Pro. With [type 11 fixups applied as on SE](../cleanroom/win16-display.md#ne-fixups-of-types-11-and-13)
   and DDRAW WC disabled, ATIR3 passes the 16 bpp GDI check on
   PCI and AGP. [Software NFS II SE on PCI](../BENCH.md#nfs-ii-se-on-the-86box-rage-pro-pci)
   returns to the driver's 8-bit primary. [Long gaps after Unlock](../BENCH.md#time-from-unlock-to-the-next-lock)
   account for nearly all the difference in time until the next Lock.
   [Client samples](../BENCH.md#client-samples-in-long-gaps) mostly land
   in the game on both guests. [Kernel dispatch](../BENCH.md#kernel-dispatch-during-long-gaps)
   took 2.33–2.38% of the long gaps on win98rw. [Skipping idle USB
   polling](../BENCH.md#irq0-and-controllers-without-polled-usb-endpoints)
   saved 367 ticks per interrupt. The [ATIR3 paired races](../BENCH.md#atir3-startup-and-paired-races)
   still trail Windows 98 SE by about 1%. The variable delay before
   the menu occurred with both #319 and #322 kernels. Fixing
   [zero-time alertable sleep](../BENCH.md#zero-time-alertable-sleep)
   brought menu detection down to the controller's first check.
   Preserve the second PIT read needed for clock wrap detection
   when evaluating timer costs.
   The [PG_VM mapping fix](../cleanroom/vxd-services.md#remapping-individual-pages-of-an-allocation)
   restored direct PATCOPY and SRCCOPY on both buses. GDI now passes
   8 → 16 → 8 and 16 → 8 → 16 bpp through ReEnable on both.
   Following [rebased display data](../cleanroom/win16-display.md#rebased-display-data)
   and validating SetInfo after a zero DriverInit restored the ATIR3
   2D HAL at 16 bpp. PCI and AGP pass primary Lock and offscreen
   fills and copies. [HALTEST /V](../testing/rage-pro.md#offscreen-directdraw-control)
   reports the same free memory on PCI as Windows 98 SE. Both buses pass
   HAL mode returns from both desktop depths.
   [W16TEST /D](../cleanroom/win16-display.md#rage-pro-directdraw-object-creation)
   now observes object creation on the active GDI screen on both buses.
   The separate /L probe still faults in ATIR3D16 without that screen.
   With explicit PnP and the [primary display arguments](../cleanroom/win16-display.md#primary-display-enable-arguments)
   used by Windows 98 SE, the [direct BASE test](../testing/rage-pro.md#ati-base-primary-display)
   now passes both Enable calls, PATCOPY, SRCCOPY, pixel readback
   and DirectDraw object creation at 16 bpp on Rage Pro PCI and
   AGP, LT Pro AGP and XL PCI. With [room for the 8 bpp PDEVICE](../cleanroom/win16-display.md#changing-the-desktop-depth),
   GDI passes 16 → 8 → 16 on Rage Pro PCI and AGP and the reverse
   on PCI. With the default BASE settings the active GDI case stops
   during DriverInit on PCI and AGP. The
   [2D control](../testing/rage-pro.md#ati-base-2d-control) with ATI3DRAE.DLL
   set aside passes active W16TEST /D on both buses. On PCI at
   16 bpp it passes HALTEST /V and /T. The 2D copy fails /M from
   both depths. [DISPCHK /D](../testing/display.md#desktop-mode-and-readback-on-both-systems)
   reproduces the [ReEnable failure](../cleanroom/win16-display.md#reenable-after-driverinit)
   without VBE. With the same test Windows 98 SE completed the
   round trip on the full installation only.
   [Shared writable sections](../cleanroom/win16-display.md#dlls-with-shared-writable-sections)
   now let the full PCI installation get past the auxiliary DLL's
   detach fault. With [eBMMode off](../testing/rage-pro.md#ati-base-with-ebmmode-off)
   the complete driver passes DISPCHK /D from both depths on Rage
   Pro PCI and AGP, LT Pro AGP and XL PCI.
   [Jazz 2](../GAMES.md#jazz-jackrabbit-2-on-rage-pro-pci)
   reaches the first level on PCI with the HAL enabled. Keep the
   override optional. Windows 98 SE succeeds with eBMMode on.
   Preserving the [driver context](../cleanroom/win16-display.md#directdraw-driver-context)
   fixed the first Lock with the override. Rage Pro PCI and AGP
   pass /V at 16 bpp and /M from both depths. PCI also passes /T.
   The [version query](../cleanroom/win16-display.md#display-version-query)
   now matches Windows 98 SE on PCI. The corrected
   [Win16 KERNEL return values](../cleanroom/win16-thunks.md#76-generic-thunk-return-values)
   and [flat ES in QT_Thunk](../cleanroom/ati-base.md#qt_thunk-with-a-win16-data-selector)
   let the driver reach its buffer lock. A separate read-only
   [VDD view](../cleanroom/vdd.md#the-display-directory-query) provides
   translations for locked display buffers. With the
   [installed eBMMode of 01](../testing/rage-pro.md#ati-base-with-the-default-settings)
   all four adapters now pass DISPCHK /D from 8 bpp. PCI also passes
   from 16 bpp, runs /V, /M, /T and reaches the first level of Jazz 2.
   Two creations and both GART values passed on PCI. The
   [GetCaps comparison](../cleanroom/ati-base.md#capabilities-and-video-memory)
   matches SE at 8 bpp on PCI. /T also passes on Rage Pro AGP.
   Both profiles have [SE controls](../testing/rage-pro.md#windows-98-se-control-on-rage-pro-agp).
   On PCI all [memory queries and creations](../cleanroom/ati-base.md#local-and-nonlocal-video-memory)
   match SE. On AGP, SE exposes 28 MiB of nonlocal memory. Check
   how the installed Windows 98 chipset driver registers with the
   VMM before enabling any GART services or advertising this heap.
   [Default placement and fallback](../cleanroom/ati-base.md#default-placement-and-low-video-memory)
   match on both buses. The [creation modes](../cleanroom/ati-base.md#shared-directdraw-creation-modes)
   and [blit readback](../cleanroom/ati-base.md#blits-with-and-without-software-fallback)
   now agree with SE on the tested PCI paths.
   [Packed YUV overlays](../cleanroom/ati-base.md#packed-yuv-overlays)
   match BASE on SE for YUY2 and UYVY allocation, Lock and scanout
   on PCI. Leave IYUV, IF09, YVU9 and YV12 unadvertised until verified.
   The [software stretch comparison](../cleanroom/ati-base.md#software-stretch-sampling)
   covers reduction, enlargement and mirrors on system surfaces.
   The [colour key checks](../cleanroom/ati-base.md#colour-key-comparison-results)
   match SE for missing keys, ranges, combinations and the distinct
   Blt and BltFast destination comparisons on PCI. The four HEL
   key fields now report single source keys with a hosted HAL.
   [GDI desktop changes](../cleanroom/ati-base.md#desktop-changes-with-directdraw-loaded)
   refresh DirectDraw's mode, caps and local heap on PCI and AGP.
   [32 bpp](../cleanroom/ati-base.md#the-32-bpp-desktop) also works at
   640×480 with BASE on both buses. Check how to enumerate modes
   offered by the installed driver beyond the VBE list.
   The [32-bit source key comparison](../cleanroom/ati-base.md#source-key-comparison-at-32-bpp)
   now matches BASE and ATIR3 on PCI for ordinary and stretched
   copies, mirrors and retained system surfaces. BASE also matches
   all 360 [partial and overlapping copies](../cleanroom/ati-base.md#partial-copies-and-overlap).
   Keep writes inside the clip in the two [8 bpp cases](../cleanroom/ati-base.md#clipped-stretches)
   where SE writes beyond it. Keep the experimental
   [display node notification](../cleanroom/vdd.md#display-devnode-notification)
   off for ATIR3.
   [Stretch effects](../cleanroom/ati-base.md#stretch-effects) now match
   the two PCI reference packages for system memory. With BASE, the
   [video source sampling](../cleanroom/ati-base.md#sampling-from-video-memory)
   and [wait after a fill](../cleanroom/ati-base.md#software-copies-after-a-hardware-fill)
   bring both 640-call mixed-memory checks into agreement with SE.
   The [alpha flags](../cleanroom/ati-base.md#alpha-flags-on-blt) and
   [desktop pixel format](../cleanroom/ati-base.md#desktop-format-and-the-high-bit)
   now give matching 16-bit video copies on BASE and ATIR3, including
   the high bit on RGB565. Keep general HEL blending disabled.
   [Depth surfaces](../cleanroom/ati-base.md#depth-surfaces) now match
   SE on BASE and ATIR3 on PCI for the DirectDraw 2 and 7 creation,
   placement and fill probes. [Alpha surfaces and textures](../cleanroom/ati-base.md#alpha-surfaces-and-textures)
   now distinguish the two obsolete flags from DDPF_ALPHA. Ordinary
   RGB textures use the installed driver's heap when available.
   Leave packed alpha BltFast unsupported after the SE timeout on BASE.
   [Overlay colour keys](../cleanroom/ati-base.md#overlay-colour-keys)
   match SE on Rage Pro PCI with both packages. The 16 bpp YUY2
   scanout also matches outside the cursor with stored source and
   destination keys and with overrides. The [mode change checks](../cleanroom/ati-base.md#overlay-mode-changes)
   cover loss, restoration and showing the overlay again. On ATIR3 at
   8 bpp keep [full rows](../cleanroom/ati-base.md#packed-yuv-overlays)
   for packed offscreen surfaces. Both packages now accept
   [overlay chains](../cleanroom/ati-base.md#overlay-flipping-chains)
   with one or two back buffers. Placement, Flip, release and
   restoration after a mode change agree with SE.
   [Primary flipping](../cleanroom/ati-base.md#primary-flipping-chains)
   on Rage Pro PCI now uses the installed driver's Flip callback.
   Both packages match SE for page placement, switching back to GDI
   and loss and restoration on re-entry to fullscreen mode.
   [GDI colours](../cleanroom/ati-base.md#gdi-pixel-colours) now match
   for the default indexed desktop and for GetPixel on RGB555 and
   RGB565. The same checks pass before and after primary flips.
   [System and halftone palettes](../cleanroom/ati-base.md#system-and-halftone-palettes)
   now match on the screen, compatible bitmaps and DIB sections.
   [16-bit solid brushes](../cleanroom/ati-base.md#solid-brushes-at-16-bpp)
   reproduce the SE pattern for FillRect and PatBlt. The
   [shape interiors and source blits](../cleanroom/ati-base.md#brushes-in-shapes-and-source-blits)
   use the same brush phase, including after origin changes.
   [Ellipse and rounded rectangle outlines](../cleanroom/ati-base.md#ellipse-and-rounded-rectangle-outlines)
   match SE with the stock black and null pens, including clipped
   drawing and XOR. Check wide and styled pens separately.
   [StretchBlt sampling](../cleanroom/ati-base.md#stretchblt-sampling-at-16-bpp)
   matches SE for 12 to 6 and 8 to 12 between separate RGB555
   or RGB565 bitmaps, including the stretch mode and alignment.
   [Copies within a bitmap](../cleanroom/ati-base.md#stretchblt-within-one-bitmap)
   cover overlapping RGB555 and RGB565 stretches, split clips and
   one-pixel changes. Keep missing source groups unchanged where SE
   has no consistent result. [Mirrored 16-bit stretches](../cleanroom/ati-base.md#mirrored-stretchblt-at-16-bpp)
   now match both drivers for all sign combinations, including
   overlaps and clipped reductions. [StretchDIBits](../cleanroom/ati-base.md#stretchdibits-at-16-bpp)
   matches SE for RGB555 to RGB555 and RGB565 to RGB565, including
   a raw source that points to the selected DIB. Transfers
   [between RGB555 and RGB565](../cleanroom/ati-base.md#converting-rgb555-and-rgb565)
   now match for copies, stretches and reflections.
   [16-bit and true-colour transfers](../cleanroom/ati-base.md#scaling-between-16-bit-and-true-colour-dibs)
   cover both directions with 24-bit and 32-bit DIBs, including
   the spare bits, odd widths and clipping before reflection.
   [Two successive clients](../testing/rage-pro.md#reopening-the-rage-pro-desktop)
   pass on ATIR3. On 86Box 11669 the second BASE client waits for
   [a scan line outside the text mode](../cleanroom/ati-base.md#second-desktop-on-rage-pro-pci).
   Windows 98 SE hangs the same way when it restarts from DOS, so this
   is the emulator's Rage Pro model, not win98rw. Keep separate BASE
   boots until the stock emulator passes both runs.
   Continue game checks with the installed drivers.
   [Driver placement](../cleanroom/ati-base.md#driver-placement-of-offscreen-surfaces)
   now matches the SE offscreen pitches and allocation costs for
   BASE at 8 and 16 bpp and ATIR3 at 16 bpp on PCI. /M checks lost
   surfaces across a depth change, late release and Restore.
   The [gamma comparison](../cleanroom/ati-base.md#gamma-on-primary-and-offscreen-surfaces)
   covers both drivers, both depths and both cooperative levels on
   PCI. DirectDraw reports DDCAPS2_PRIMARYGAMMA from the active
   [driver mode](../cleanroom/win16-display.md#gdi-gamma-ramps), also
   without the HAL and on an emulation-only object as SE does, and
   applies changes during exclusive access. Without a driver ramp
   [both methods fail](../directx/ddraw.md#gamma-control) as on SE,
   except through the palette of the built-in 8-bit desktop. Normal, exclusive and
   focus changes match SE. After an explicit 16 → 8 → 16 change
   the [screen and primary ramps](../cleanroom/ati-base.md#gamma-and-the-lifetime-of-the-primary)
   also match SE on both PCI drivers and BASE on AGP.
   [Return to the saved desktop](../cleanroom/ati-base.md#return-to-the-saved-desktop)
   covers temporary and persistent depths, deferred changes during
   play and the cooperative level transitions on interfaces 1/2/4/7.
   An explicit switch back to the temporary mode keeps it on release.
   On BASE the 16-bit primary restores after that switch and returns
   DDERR_WRONGMODE after restoring the saved 8-bit desktop.
   The [HEL palette flags](../cleanroom/ati-base.md#hel-palette-formats)
   cover the same formats as SE. The [colour key comparison](../cleanroom/ati-base.md#colour-keys-on-offscreen-copies)
   found a lost transparency value on video memory copies. Passing the
   resolved source key fixes Blt and BltFast on PCI. [Worms Armageddon](../GAMES.md#worms-armageddon-on-rage-pro-pci)
   now reaches the first turn of a quick match after the USER32 dialog
   font fix. Its menus use source keys. Jazz 2 used no keys through Dungeon Dilemma.
   Look for games that use destination or combined keys before narrowing
   HEL support. The [certification comparison](../cleanroom/ati-base.md#directdraw-certification)
   covers both PCI drivers. win98rw reports certification for all
   drivers as a compatibility policy, including BASE.
   The [HEL dwCaps2](../cleanroom/ati-base.md#hel-dwcaps2) now matches SE.
   Keep the [LDT check](../cleanroom/vdd.md#display-access-to-the-ldt)
   as a separate control.
   The [registration results](../cleanroom/vdd.md#remaining-base-registration-queries),
   [register views](../cleanroom/vdd.md#registers-behind-the-base-selectors),
   [Win16 selector limits](../cleanroom/win16-display.md#win16-selectors-on-windows-98-se),
   [global memory tests](../cleanroom/win16-display.md#global-lock-counts-on-windows-98-se)
   and [dynamic device queries](../cleanroom/configmg.md#reading-dynamic-device-values)
   remain useful controls. [Repeating registration](../cleanroom/vdd.md#repeating-base-registration)
   after a client exit works on PCI.
   [Jazz Jackrabbit 2](../GAMES.md#jazz-jackrabbit-2-on-rage-pro-pci)
   now keeps the foreground after the splash (#328) and loads Dungeon
   Dilemma on PCI with ATIR3 and either setting of W98RW_DDHAL.
   Sharing W16HOST's log fixed the failure after Single Player.
   The trace confirmed the driver's WaitForVerticalBlank callback.
   With full BASE and W98RW_DDHAL=1 the old crash during the mode
   check is resolved. Both the default settings and the 2D control
   reach the level and accept input. A diagnostic build with the
   normal DirectX version resource confirmed WaitForVerticalBlank
   in ATID32AE.DLL too.
   [Both packages pass on Windows 98 SE](../testing/rage-pro.md#windows-98-se-control-on-rage-pro-pci)
   on the PCI profile, including ATIR3 with Linear = 0.
   [EXTRA's Radeon 7000](../testing/radeon.md)
   installs on QEMU RV100 and passes InquireInfo. Vector 2Eh was a
   ring 0 call of KeQueryPerformanceCounter by number, which the kernel
   now answers as Windows 98 SE does. With `W98RW_VDD_PNP` the mini-VDD
   now takes the display node and registers. Make the node start
   (CONFIG_START) before enabling display PnP by default. Check
   EnableDevice at 8 and 16 bpp.
   Check the [ATI IDs](../ATI.md)
   and which driver owns the primary after mode changes.
3. Find an INF for C&T 69000 (102C:00C0) before testing the 70CT
   stand-in. Keep the 65550 and NeoMagic NM2200 checks separate until
   the corresponding devices and driver packages are available.

For later sound and storage work use the same progression from a
matching INF to a class-specific functional test. A network INF in the
index does not provide the NDIS stack.

WDM drivers ([WDM.md](../WDM.md)). Done:

- `NTKERN.VXD`, `NTOSKRNL.EXE` and `HAL.DLL`, loaded only when a
  device's driver key says `DevLoader=*NTKERN` (#129). A `.SYS` driver
  gets its PCI device's resources, interrupt and bus-master DMA, and
  serves Win32 programs through `CreateFile` and `DeviceIoControl`;
  tested in CI on QEMU's `edu` device.
- `KS.SYS`, `PORTCLS.SYS` and `DRMK.SYS` built from ReactOS; a WDM AC'97
  miniport plays through kernel streaming from a Win32 program
  (`KSUSER.DLL`, SETUPAPI device interfaces, overlapped stream writes;
  #131), tested in CI on QEMU's AC'97.
- WINMM and DirectSound play and record through a WDM sound driver
  (`w32/winmm/wdm.c`, #151), with the mixer through the driver's
  topology filter and MIDI through a MIDI pin on PortCls's MPU-401 and
  FM synthesizer miniports, which are ours (#153). Tested in CI with
  `AC97WDM.SYS`, and by hand with the HD Audio driver of the driver pack.

Windows 98's own 16-bit sound drivers (a `.DRV` with its VxD) play and
record through WINMM's `native` backend (#158), with MIDI output and
the mixer through the card's 16-bit MIDI and mixer drivers (#178,
[cleanroom/mmsystem-drivers.md](../cleanroom/mmsystem-drivers.md)). CI runs
it with drivers of ours; by hand the Windows 98 Sound Blaster 16 driver
plays in QEMU ([Native sound drivers](../testing/sound.md#native-windows-98-sound-drivers)).

Left:

- [ ] The WDM sound drivers of the laptops
- [ ] MIDI input and DirectMusic's kernel path for WDM drivers
- [ ] Native sound drivers other than the Sound Blaster 16's: QEMU's
  other sound devices cannot run them, so they wait for the laptops
