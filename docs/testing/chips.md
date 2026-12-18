# C&T 69000 on 86Box (Libretto 70CT stand-ins)

[Manual testing](../TESTING.md) · [What to send](../TESTING.md#what-to-send)

86Box has no F65550, so the 70CT is stood in for by the later C&T 69000
(HiQV, 2 MiB) on PCI. Use the two Soltek SL-56A5 profiles of
[86box/README.md](../../86box/README.md#nfs-ii-se-profiles-for-86box-60-build-9001),
[120 MHz](../../86box/nfs2/libretto-70ct-120.cfg) and
[166 MHz](../../86box/nfs2/libretto-70ct-166.cfg): the same board, GPU
and 32 MiB, only the CPU clock differs. This is not a check of the
laptop's chip or of `CHIPS.DRV` ([E06](../plan/display.md#e-other-display-drivers)).

## Boot, GDI and modes against Windows 98 SE (E04)

On 18 December 2026 (release build e01780f for the Pentium MMX, 86Box
master ad1284d with the fix below) both systems booted to the desktop
on both profiles and passed their GDI checks. The two clocks gave the
same results line for line, on each system.

| | Windows 98 SE | win98rw |
|---|---|---|
| Driver | `Standard PCI Graphics Adapter (VGA)`, `VGA.DRV` (MSDISP.INF by the class code `PCI\CC_0300`) | GDI32's own VBE path, VBE 2.0 mode 101h, frame buffer at E0000000h; the C&T blitter (`RWCHIPS.DLL`) passes its self-test |
| Desktop | 640×480, 4 bpp | 640×480, 8 bpp |
| `DISPCHK /I` | PASS (two fills, SRCCOPY) | PASS |
| `DISPCHK /D` and `/D /8` | not possible: no other depth | PASS, 8 → 16 → 8 and back, DirectDraw object kept |
| `EnumDisplaySettings` | 640×480×1, 640×480×4 | 9 modes: 640×480, 800×600, 1024×768 and 1280×1024 at 8 bpp; the first three at 16 bpp; 640×480 and 800×600 at 24 bpp |
| `CDS_TEST` on eleven other sizes | only 640×480×4 (0) | 640×400×8, 640×480×24 and 800×600×24 (0); the rest `DISP_CHANGE_BADMODE` |
| DirectDraw | refused at 4 bpp with the message box "You must be running in 256 color mode or higher" | 14 normal and 18 exclusive modes (Mode X included), each set, read back and locked; 15 and 16 bpp both listed as 16 bpp with their masks |
| ChangeDisplaySettings of each GDI mode | — | all nine set and read back, desktop restored at 640×480×8 |

SE has no driver for `102C:00C0`: DXCHIPS.INF stops at the 65555. The
generic `Super VGA` entry of MSDISP.INF (FRAMEBUF.DRV with `*vdd,*vflatd`)
lists 8, 16 and 24 bpp modes once its registry keys are written, but
every `CDS_TEST` answers `DISP_CHANGE_RESTART`, and after a restart at
640×480×8 SE stops with "There is a problem with your display
settings". So the only SE comparison on this card is the VGA desktop
at 4 bpp. A VBE desktop at 8 to 24 bpp is win98rw's own fallback
([A04](../plan/games.md#a-directdraw-and-gdi) keeps it). An exact
69000 INF is [E03](../plan/display.md#e-other-display-drivers).

In these boots win98rw had no `Display` class key for this card, as no
INF was installed for it, while SE kept the VGA driver under
`Display\0000`. The kernel now writes SE's standard adapter for a card
without a driver ([E07](display-ids.md#a-card-without-a-driver)).

### 86Box master and the 69000

Since 86Box commit 0d6c6389 (28 November 2026, four adapters) the
69000 frame buffer crashes the emulator. `chips_69000_t` gained a
`reset_state` pointer before its `svga_t`, while the handlers of the
linear aperture still cast their `priv` to `svga_t`. Windows 98 SE
with VGA.DRV never touches the aperture. win98rw's desktop does: the
picture freezes during the GDI start and 86Box ends with a segmentation
fault in `svga_read_common`. Moving `svga` back to the first member
fixes it, or use 86Box 6.0
build 9001, which ran the [GDI timings](../BENCH.md#gdi-drawing-on-the-86box-laptop-profiles).

### Running it

Install SE from the QuickInstall ISO into a 2000 MB disk (FAT32 at
sector 63). Its first boot on the 166 MHz profile installs the VGA
driver. A starter in `WIN.INI` `run=` runs the probes one after another
and shuts down. On win98rw the same starter goes under `[Startup]` in
`SHELL.INI`:

    C:\E04\DISPCHK.EXE /I
    C:\E04\MODEPROBE.EXE /S /X
    C:\E04\DISPCHK.EXE /D /8
    C:\E04\DISPCHK.EXE /D

Build the probes with `make images` (or `make B=dir dir/DISPCHK.EXE
dir/MODEPROBE.EXE`). Each `DISPCHK` run replaces `C:\DISPCHK.LOG`.
MODEPROBE appends to `C:\MODEPROBE.LOG`. On SE run MODEPROBE without
switches and expect its DirectDraw step to wait on the message box.
