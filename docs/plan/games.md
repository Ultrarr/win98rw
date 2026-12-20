# Stage 6. DirectDraw, GDI and games

[Work order](../PLAN.md#work-order) · [Driver support](directx.md) · [Display checks](display.md)

## A. DirectDraw and GDI

Keep these checks as controls while testing games. Reopen a comparison
when a new profile or an application exposes a difference. SE below
means Windows 98 Second Edition on the matching profile.

| ID | State | Evidence and remaining checks |
|---|---|---|
| A01 | Done (#416) | The active [HEL dwCaps2](../cleanroom/ati-base.md#hel-dwcaps2) is `00000001h`. Keep the [certification policy](../cleanroom/ati-base.md#directdraw-certification) for all drivers (#413). |
| A02 | Done (#420) | [PRIMARYGAMMA](../cleanroom/ati-base.md#gamma-and-the-lifetime-of-the-primary) follows the active mode's ramp even with the HAL disabled. Cover 8 and 16 bpp, normal and emulation-only objects. |
| A03 | Waiting for a game case (#437) | The 128 synthetic [colour key checks](../cleanroom/ati-base.md#colour-keys-on-offscreen-copies) match SE. None of the first 13 game logs uses destination or combined keys. Capture the arguments and compare the same frame on SE if one does. |
| A04 | Done (#424, #529) | The [driver's modes](../cleanroom/win16-display.md#display-modes-of-the-driver) go through `MODES`, `ValidateMode`, the HAL table and `ReEnable`, with VBE fallback. [S3 depth changes](display.md#e-other-display-drivers) passed in E02. [24 bpp mask enumeration](../testing/gd5429.md#24-bpp-mode-masks-a04) passed on W16BANK and the GD5429 in 86Box. All 15 exclusive modes set and locked. |
| A05 | Formats checked (#426) | On BASE PCI [planar overlays](../cleanroom/ati-base.md#planar-yuv-overlays) include IF09, YVU9 and YV12. SE rejects IYUV. Compare the remaining video offscreen VBID error (`E_NOTIMPL` on SE, `DDERR_INVALIDPIXELFORMAT` on win98rw) and verify actual display when a game asks for it. |
| A06 | Emulator limit (#429) | The [second BASE desktop on PCI](../cleanroom/ati-base.md#second-desktop-on-rage-pro-pci) after text mode hangs on both systems in 86Box 11669. Boot afresh between probes. Retest when the model changes. |
| A07 | Compared (#428, #433) | PENPROBE matches SE on 148 of 178 images and all 21 API results. Keep the [30 differences](../cleanroom/pens.md#limits) visible. Start with `StrokePath` or odd widths if a program shows a defect. |
| A08 | Local heap done (#429) | [Placement](../cleanroom/ati-base.md#driver-placement-of-offscreen-surfaces), block limits, heap recreation and wrong-mode `Restore` are covered. Check fragmentation, late release and free bytes on ATI. Track nonlocal memory under [C06](display.md#c06-nonlocal-video-memory). |

Other controls include the system palette (#412), [page flips](../directx/ddraw.md#page-flips),
`GetScanLine` and `FlipToGDISurface` (#436), explicit desktop return in
both HALTEST runs (#440), exclusive access with a different window (#447)
and GDI's palette in DirectDraw's 8-bit mode (#460, done).

## B. Games

Record the version, scene and exit in [GAMES.md](../GAMES.md). Use the
[call log](../directx/ddraw-games.md) to identify interfaces, callbacks
and memory placement. A game's release date or imports alone cannot
identify the DirectX path it took. Start each comparison without logging,
then capture the first difference with [DXLOG](../directx/dxlog.md).

| ID | State | Next result |
|---|---|---|
| B01 | Baseline (#422, #431, #438) | The first 13 logs include [11 SE comparisons](../directx/ddraw-games.md#windows-98-se-side-by-side). Extend the existing table. Check coverage against the external games catalogue when available. |
| B02 | Done | [Jazz Jackrabbit 2](../GAMES.md#level-transition-and-restart) changed levels with `jjnext`, returned to the menu, exited and restarted into gameplay in one desktop session on QEMU and Rage Pro PCI. On ATIR3 with the HAL enabled the second launch needed the [FOURCC list check](../cleanroom/ddhal.md). |
| B03 | Done (#479, #481, #484) | [Worms Armageddon](../GAMES.md#worms-armageddon-on-rage-pro-pci) completed a match, returned to the menus, exited and restarted on QEMU and BASE PCI. The checks cover the taskbar after exit, the 8-bit palette and HAL menu drawing with `BltFast(WAIT)`. |
| B04 | Done (#493) | X-COM UFO Defense reached combat from the globe. [FLIPPROBE and DXTEST](../directx/ddraw.md#page-flips) cover the first refusal and successful retry of Flip without WAIT. [Installed copies](../GAMES.md#installed-games-on-qemu) of Diablo and Dungeon Keeper reached their first dungeon levels and exited to the desktop on QEMU. |
| B05 | Done (#495, #496) | Log an uncovered path from the DX4–5 period. Try Dune Runner in a window. Check clipping and occlusion by another window. [WCLPROBE](../testing/display.md#a-windows-clipper-on-the-shared-primary) matches SE: a window clipper lists the visible client area and no HEL copy draws on a covering window. [Dune Runner](../directx/ddraw-games.md#games-without-a-call-log-yet) races in a GDI window without a 320x240 mode; SE with the Cirrus driver races full screen, and so does win98rw on `CIRRUSMM.DRV` after #496 (DIBENG keeps SetPalette colours blue first, as SE). |
| B06 | Done (#497) | The Half-Life menu works (#423). Log software gameplay on 86Box with CD audio tracks. Find a separate scene with confirmed DX7 calls. [Half-Life](../directx/ddraw-games.md#windows-98-se-side-by-side) starts a new game and rides the tram with its CD music on 86Box; its DirectDraw calls and results match SE (46 against 50 frames a second). The [3DMark2000 demo](../directx/ddraw-games.md#a-direct3d-7-scene-3dmark2000) makes the same DX7 calls as on SE; the rest are differences of the devices. Fixed: SysAnimate32 on its own thread, the game port read under the PC speaker, `DDSD_LPSURFACE` in surface descriptors, the end of a CD audio play. MCI device IDs as SE since #501. |
| B07 | Done (#498) | Where supported, switch between windowed and full screen. Check Alt+Tab, focus, input and palette recovery. [FSPROBE](../testing/display.md#leaving-and-regaining-full-screen) matches SE at 640x480 and 800x600: Alt+Tab away and back to a minimized exclusive window, keys after the return, the desktop's colours while away and the game's after `Restore`, a switch to a window and back, GDI over a flip chain. Fixed: Alt+Tab back, focus after restore, `Restore` while away, lost back buffers, topmost and size after leaving exclusive mode, `TestCooperativeLevel` in normal mode, GDI on the original page. [Known differences](../directx/ddraw.md#threads-alt-tab-and-lost-surfaces) remain. |
| B08 | Done (#499) | Record `IsLost`, `Restore` or recreation, the restored image and free video memory after exit. Reduce a difference to a small probe. The logged games poll `IsLost` every frame (Carmageddon, Diablo, Jazz 2, MW2, NFS II SE, Worms) and lost nothing without a focus change. [LOSTPROBE](../testing/display.md#lost-surfaces-and-restore) matches SE on Alt+Tab in the game's and the desktop's mode, a mode change, orphaned surfaces and a process that exits without releasing. Fixed: `RestoreAllSurfaces` stops at the first failure, the total video memory is the heap, video memory is not cleared for new or restored surfaces. [Open](../directx/ddraw.md#threads-alt-tab-and-lost-surfaces): `WM_ACTIVATEAPP` counts, the software pointer in a read-back primary. |
| B09 | Done (#500) | Trace NFS II SE and III on ATI in 86Box with `W98RW_DDHAL=1`. Check memory placement, primary ownership and YUY2 use. Cover the late DLL load in III. Leave timing to [I07](hardware.md#i-performance). On the Rage Pro PCI with ATIR3 and its HAL [both games](../directx/ddraw-games.md#need-for-speed-ii-se-and-iii-on-the-rage-pro-pci) make the same DirectDraw calls with the same results as SE, from the intro to the exit: the primary at the start of the frame buffer, NFS II SE's back buffer in system memory, the same driver caps and video memory, no overlay or YUY2. NFS III's late `SOFTTRIA.DLL` is logged through a renamed import. Found: the 86Box PS/2 mouse, `LoadLibrary` by full path of a same-named module, a second write open in one process. |
| B10 | Open | Fix the [Diablo 1.08 restart](../GAMES.md#diablo-restart-on-qemu) after saving, loading and quitting. Recheck current main and Windows 98 SE with the same installation. Trace process creation and exit before the second mode switch, isolate the first difference and add a regression test. Require a second main menu and a clean return to the desktop without rebooting. |
| B11 | Open · kernel panic | Reproduce the [Colin McRae Rally panic](../GAMES.md#colin-mcrae-rally-kernel-panic) on current main first. Trace the last successful driver call and the first fault during startup. Compare driver initialisation with Windows 98 SE and reduce the failing operation to a regression test. Require two boots with a responsive desktop after exit or a handled error. Track reaching a stage and quitting separately. |
| B12 | Open | Repeat [System Shock 2](../GAMES.md#other-startup-failures) from a full installation on main and SE. Compare it with the copied CD directory. Check dependencies and isolate the first difference before the page fault. Verify menu, new game, exit and relaunch. |
| B13 | Open | Compare [Need for Speed Porsche](../GAMES.md#other-startup-failures) on main and SE with the same video driver and renderer selection. Check 3DSetup dependencies separately. Record device enumeration and the first failing graphics call. Verify a race and exit on a profile that works on SE. |
| B14 | Open | Recheck the [GTA anthology installer](../GAMES.md#other-startup-failures) on main and SE with the same media. Compare with the original Windows release. Isolate any installer difference and verify setup can complete or cancel cleanly. Keep the installed game as a separate control. |
