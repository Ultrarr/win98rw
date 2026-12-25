# Display adapters by PCI ID

[Manual testing](../TESTING.md) · [What to send](../TESTING.md#what-to-send)

One line per display adapter the emulators offer, with the result of
each step reported apart: which INF is selected, whether it installs,
what is registered, the desktop, GDI, the DirectDraw HAL and a game.
Each cell names the build and the page with the reproducer. A pass
applies only to the driver, bus and profile in that cell
([work order](../PLAN.md#work-order)). The ATI cards have their own
table in [ATI.md](../ATI.md#emulated-cards).

## A card without a driver

On 18 December 2026 Windows 98 SE (QuickInstall micro 1.1.0) and
win98rw (release build cad70bc for the Pentium MMX) booted in QEMU
8.2.2 with `-vga vmware` (VMware SVGA `15AD:0405`, subsystem `040515AD`),
a card no INF of either system names by its own ids. SE installed
`Standard PCI Graphics Adapter (VGA)` from `MSDISP.INF` by the class
code at its first boot, without a question. Before this check win98rw
left the card without a hardware key, without a `Display` driver key
and with `EnumDisplayDevices` giving `VESA display`, flags 5 and no ids.
Now the kernel writes the same entry ([configmg.md](../cleanroom/configmg.md#a-display-adapter-without-a-driver)):

| `DEVPROBE` line | Windows 98 SE | win98rw |
|---|---|---|
| `EnumDisplayDevices 0` | `\\.\Display1`, `Standard PCI Graphics Adapter (VGA)`, flags 15h, the hardware key, `...\Class\Display\0001` | the same with `\\.\DISPLAY1` and `Display\0000` |
| `EnumDisplayDevices "\\.\DISPLAY1" 0`, in any case (the adapter's monitor) | `\\.\DISPLAY1\Monitor1` (the name as it was given), `Default Monitor`, flags 15h, `MONITOR\DEFAULT_MONITOR\0001`, `...\Class\Monitor\0001` | the same |
| `EnumDisplayDevices` with index 1 and up, `"\\.\DISPLAY" 0` and any other name | FALSE | FALSE |
| `EnumDisplayDevicesW` | FALSE, error 120: a stub | works, with the answers of the A call |
| Hardware key: `HardwareID`, `CompatibleIDs`, `HWRevision`, `Class`, `ClassGUID`, `DeviceDesc`, `Mfg`, `Driver` | written | the same values |
| Hardware key: `Capabilities`, `ConfigFlags`, `FailReason`, `FailReasonID`, `FailReasonString`, `InitAdapterPowerState` | written | not written |
| Driver key: `DriverDesc`, `MatchingDeviceId` (`PCI\CC_0300`), `DevLoader` (`*vdd`), `Ver` | written | the same values |
| Driver key: `InfPath`, `InfSection`, `ProviderName`, `DriverDate`, `DEFAULT` (`vga.drv`, 640×480×4), `MODES` | written | not written: there is no INF and no `VGA.DRV` behind it |
| Class key: default value, `Link` | written | the same values |
| Class key: `Installer`, `EnumDriverStack`, `Icon` | written | not written |
| `HKEY_DYN_DATA` node: `HardWareKey`, `Problem` | written | the same values |
| Desktop | `VGA.DRV`, 640×480×4 | GDI32's VBE path, 640×480×8 |
| `DISPCHK /I` | PASS | PASS |

On QEMU's VGA (`1234:1111`, which only BASE's `boxv9x.inf` names) win98rw
writes the same entry, and the main run of `make test` checks it
(`W32RUN DEVPROBE` on `test.img`, [test-qemu.sh](../../scripts/test-qemu.sh)).
`DRVINST /F /A` with BASE's `boxv9x.inf` then installs `QEMU SVGA PCI`
into the same `Display\0000`, which keeps it after a restart; installing
it by hardware id (`DRVINST BOXV9X.INF PCI\VEN_1234&DEV_1111`) gives the
same keys. The host check is `make check-drivers` (`test_stdvga` in
[cfgtest.c](../../tests/host/cfgtest.c)).

### The monitor

Compared on 25 December 2026 on 86Box, Rage Pro PCI and AGP with BASE:
the monitor's node, its hardware and driver key and `EnumDisplayDevices`
are those of SE except for `DriverDate`, `InfPath`, `InfSection`,
`ProviderName`, `Installer` and `SilentInstall`, which come from an INF
([configmg.md](../cleanroom/configmg.md#the-monitors-devnode)). The numbers
in DISPLAYINFO were read on both systems with `VDDPROBE` for each case:
`RefreshRate` values, `MonitorRanges`, `MODES` keys and EDID blocks with and
without ranges, at 640x480 to 1600x1200. They are equal except where SE
reads a malformed range string
([vdd.md](../cleanroom/vdd.md#monitor-data)). With DDC off in 86Box both
keep the monitor found before.

The rules are checked by `test_monitor` in `make check-drivers`. `W16TEST`
checks 85h against 8085h, and the main run of `make test` the node of QEMU's
monitor.

### Running it

`DEVPROBE.EXE` (`make images`, or `make B=dir dir/DEVPROBE.EXE`) writes
`C:\DEVPROBE.LOG` and the debug console (port E9h): `EnumDisplayDevices`,
every hardware key below `HKLM\Enum` of class `Display` (or with a
display class code among its ids), the `Display` class key with its
driver keys, the same for the monitor, and the `HKEY_DYN_DATA` nodes. Values
are sorted by name, so the logs of both systems compare with `diff`.

For SE in the cloud: the QuickInstall ISO into a 2000 MB raw disk
(FAT32 at sector 63) with `-vga cirrus`, then boot with the card under
test and press Enter until the desktop appears; a later boot that
needs a restart for new hardware ends QEMU when it runs with
`-no-reboot`, so boot again. A starter in `WIN.INI` `run=` runs the
probes and shuts down; on win98rw the same starter goes under
`[Startup]` in `SHELL.INI`. Pass `-debugcon file:e9.log -global
isa-debugcon.iobase=0xe9` to QEMU. The scripts are in the private
helpers repository, `templates/qemu/e07`.

## The matrix

Build and reproducer are given per cell. "—" means not run. The packs
are BASE `40ba878` and EXTRA `71694ea` ([DRIVERPACK.md](../DRIVERPACK.md#display-coverage-on-the-laptop-profiles));
"SE" is the INF Windows 98 SE itself selects.

| Card, emulator | ID | INF: packs / SE | Installation | Registration | Desktop | GDI | HAL | Game |
|---|---|---|---|---|---|---|---|---|
| VGA, QEMU | `1234:1111` | BASE `boxv9x.inf` exact / — | `DRVINST /F /A` and by id, into the standard adapter's key (cad70bc, above) | standard adapter as SE without a driver; `QEMU SVGA PCI` after the install (cad70bc, above); after a restart `BOXVMINI.VXD` takes the display node ([G07](../DRIVERPACK.md#installing-on-a-disk-copy)) | GDI32's VBE path, every CI run; `BOXVMINI.DRV` at 640×480×8 after the install and a restart, `DISPCHK /I` PASS (G07) | `DISPCHK /I`, `/G`, `/D` in the main run ([test-qemu.sh](../../scripts/test-qemu.sh)) | HEL; driver HALs only through the test drivers `W16DISP`, `W16BANK`, `W16RECT` in the main run | the Windows games of [GAMES.md](../GAMES.md) in QEMU |
| VMware SVGA, QEMU | `15AD:0405` | EXTRA `vbemp.inf` by `PCI\CC_0300` / `MSDISP.INF` standard VGA | — (no driver for the chip) | standard adapter, the same as SE (cad70bc, above) | SE `VGA.DRV` 640×480×4; win98rw VBE 640×480×8 | `DISPCHK /I` PASS on both (above) | — | — |
| Cirrus 5446, QEMU | `1013:00B8` | `vbemp.inf` / `DXCIRRUS.INF` | Windows 98 SE `DXCIRRUS.INF` by DRVINST ([display.md](display.md#native-windows-98-display-drivers-on-the-laptops)) | mini-VDD `CIRRUS.VXD` [from the driver key](#started-from-the-driver-key) | `CIRRUSMM.DRV` desktop ([display.md](display.md#the-desktop-on-the-windows-98-driver)) | readback and modes against SE ([display.md](display.md#desktop-mode-and-readback-on-both-systems)) | `CIRRUSMM.DLL`; SE reports `04427CE0h` ([gd5429.md](gd5429.md#vflatd-banked-vbe-lost-surfaces-and-the-return-to-8-bpp-e05)) | Dune Runner full screen at 320×240 with the driver HAL, as on SE (#496, [GAMES.md](../GAMES.md#windows-programs)) |
| Cirrus GD5429 VLB, 86Box (20CT) | `*PNP0914` (ISA, no PCI ID) | none / `DXCIRRUS.INF` after SE's detection | `DXCIRRUS.INF *PNP0914` by DRVINST (E05, a68f410) | `CIRRUS.VXD`, VFlatD base in `W98RW.LOG` | driver and banked VBE, both as SE where comparable (E05, [gd5429.md](gd5429.md#vflatd-banked-vbe-lost-surfaces-and-the-return-to-8-bpp-e05)) | `DISPCHK /I`, `/D`, `/D /8` PASS on both | `HALTEST /M /T` 8 → 16 → 8 PASS on both; LOSTPROBE as SE | NFS II SE race, driver against banked VBE ([BENCH.md](../BENCH.md#nfs-ii-se-on-the-86box-gd5429)) |
| S3 Trio64V2/DX, 86Box | `5333:8901` | `vbemp.inf` / `DXS3.INF` | Windows 98 SE `DXS3.INF` by DRVINST, nine files ([s3.md](s3.md)) | `S3.VXD`, 35 registered functions | `S3MM.DRV` at 8 and 16 bpp | W16TEST readback | `HALTEST /M /T` both directions as SE (E02, e01780f, [s3.md](s3.md#depth-change-against-windows-98-se-e02)) | NFS II SE race, VBE against `S3MM.DRV` ([BENCH.md](../BENCH.md#nfs-ii-se-on-the-86box-trio64v2dx)) |
| C&T 69000, 86Box (70CT stand-in) | `102C:00C0` | `vbemp.inf` / `MSDISP.INF` standard VGA | — (no INF names the chip, [E03](../plan/display.md#e-other-display-drivers)) | standard adapter as SE: the same code path as VMware SVGA above (cad70bc); the E04 boots predate it | SE `VGA.DRV` 640×480×4; win98rw VBE 640×480×8 with the C&T blitter (E04, e01780f, [chips.md](chips.md#boot-gdi-and-modes-against-windows-98-se-e04)) | `DISPCHK /I` PASS on both; `/D`, `/D /8` on win98rw only | DirectDraw refused on SE at 4 bpp; HEL on win98rw | — |
| ATI Rage Pro, LT Pro, XL; Radeon 7000 | `1002:4750`, `4742`, `4C42`, `4752`; `5159` | BASE `ATIi9xae`; EXTRA `C8_11774` | see [ATI.md](../ATI.md#emulated-cards) and the [C and D tasks](../plan/display.md#c-rage-and-agp) | | | | | Worms, Jazz 2, NFS II SE and III on Rage Pro PCI ([GAMES.md](../GAMES.md#windows-programs)) |
| Matrox Millennium, Mystique, 86Box | `102B:0519`, `051A` | EXTRA `vbemp.inf` / `MGAPDX64` | SE's INF by DRVINST ([drivers.md](drivers.md#matrox-rendition-rage-128-and-others)) | `MGAPDX64.VXD` from the driver key | `MGAPDX64.DRV` at 8 and 16 bpp | `DISPCHK /I` | `HALTEST /T`, `/M`, `/2` pass; `/T` on SE too (Millennium) | — |
| Rage 128, Verite V1000, V2200, TGUI9440, MediaGX, 86Box | `1002:5245`; `1163:0001`, `2000`; `1023:9440`; `1078:0104` | exact / — | `DRVINST /F /A` ([drivers.md](drivers.md#matrox-rendition-rage-128-and-others)) | each one's own mini-VDD | the driver at 8 and 16 bpp | `DISPCHK /I` | `HALTEST /T`, `/M`, `/2` pass | — |

The laptops' own chips (Cirrus GD7548, C&T 65550, NeoMagic NM2200) have
no emulated model: [E06](../plan/display.md#e-other-display-drivers).

### Started from the driver key

On 22 December 2026 (PR #556, Pentium MMX build) each driver was
installed with `DRVINST /F /A` and the machine restarted, with no
`W98RW_DISPLAY`, no `device=` line and nothing on the `W98RW` line. The
[rules](../cleanroom/vdd.md#loading-the-installed-driver) say what
starts. "DOS and back" is a DOS window, Alt+Enter twice, with
screenshots.

| Card, emulator | Driver, INF | Desktop | DOS and back |
|---|---|---|---|
| VGA `1234:1111`, QEMU 8.2 | `boxvmini.drv`, `boxvmini.vxd`; BASE `boxv9x.inf` | the driver, 640×480×8 | works |
| Cirrus 5446 `1013:00B8`, QEMU 8.2 | `cirrusmm.drv`, `cirrus.vxd`; SE `DXCIRRUS.INF` | the driver, 640×480×8 | works |
| S3 Trio64V2/DX `5333:8901`, 86Box | `s3mm.drv`, `s3.vxd`; SE `DXS3.INF` | the driver, 640×480×8 | works |
| ATI Rage Pro PCI `1002:4750`, 86Box | `atir3.drv`, `atir3.vxd`; SE `DXATI.INF` | the driver, 640×480×8 | works |
| Radeon 7000 `1002:5159`, QEMU 8.2 | `ATI2DRAG.DRV`, `ATI2VXAG.VXD`; EXTRA `C8_11774.INF` | Enable refuses, VBE 640×480×16 in the same start | works |

With BOXV9X on QEMU's VGA, every broken start below ended on the VBE
desktop: in the same start for a file that is missing or full of random
bytes (`.DRV`, `.VXD`), after a reset for a `.DRV` or a mini-VDD that
loops in Enable or `Device_Init` and for a mini-VDD that faults there,
and at the next `W32RUN` for a `.DRV` with an invalid instruction in
Enable. `W98RW_DISPLAY=OFF`, Shift at the start and a disabled device
gave VBE; a bare `W98RW_DISPLAY=BOXVMINI.DRV` started that file, and
installing the driver again removed the block. `dispdrv.img` in the
`video` group of `make test` repeats the main cases with
`W16DISP.DRV` ([test-qemu.sh](../../scripts/test-qemu.sh)).

86Box is master of 22 December 2026 on the `56a5` board with a Pentium
MMX 233; this version refuses the mobile 266 of the older recipes on
that board.

### Notes

- Whether a card counts as having a driver: DRVINST `/F` and the Control
  Panel's **Find drivers** show the standard adapter as no driver, so a
  pack driver can be chosen; the Device Manager lists it under Display
  adapters with its name, as SE does.
- Under load (three QEMU guests on four host threads) the shell started
  the programs of `[Startup]` in 1 of 3 boots late or not at all, with
  and without this change (builds e01780f and cad70bc). Single runs
  always started them.
