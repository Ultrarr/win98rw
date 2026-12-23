# Driver pack and automatic driver matching (opt-in)

win98rw installs Windows 95/98 drivers from their INF files (`DRVINST`,
Control Panel, Drivers). To have drivers at hand for whatever machine
the system disk boots on, the build can put a large collection of them on
the disk, and win98rw can pick the right one for each device:

    make system DRIVERPACK=1

`build/system.img` then has `C:\DRIVERS\` with the drivers, their index
`DRVINDEX.TXT` and a `README.TXT`. Nothing is installed by the build; on
the machine:

- Control Panel, Drivers, **Find drivers** lists the computer's devices,
  each with the best driver of the pack (or "no driver in the pack", or
  "has a driver"). Choose one and press **Install**.
- `DRVINST /F` prints the same list, with up to six candidates per device
  (the best marked `*`), their rank and date. `DRVINST /F /A` installs
  the best driver of every device that has none.

A driver takes effect at the next start of win98rw. **Properties** (or a
double click) on an installed device shows its sheet, with the pages its
driver or its class brings: a 16-bit property page provider
(`EnumPropPages`) or a 32-bit one (`EnumPropPages32`;
[cleanroom/win16-thunks.md](cleanroom/win16-thunks.md) section 9). The
**Device Manager** page of the Control Panel shows all devices in a tree
by type, with the same Properties (General with the status and a
Disable box, Driver, Resources) and Remove.

## The pack

The drivers come from the driver libraries of
[Windows 98 QuickInstall](https://github.com/oerg866/win98-quickinstall)
(oerg866): the hardware makers' own Windows 95/98 drivers, collected and
sorted into one folder per driver. The list, with the commit the build
takes, is [`scripts/driverpack.list`](../scripts/driverpack.list):

| Name | Repository | What is in it |
|---|---|---|
| `BASE` | [win98-driver-lib-base](https://github.com/oerg866/win98-driver-lib-base) | the drivers QuickInstall integrates into its setup: display (ATI Rage family, Cirrus 546x, S3, Trident, SiS, Intel 740, 3dfx Voodoo 1-3, QEMU's VGA), sound (ESS ISA chips, ES1938 Solo, Yamaha DS-XG and OPL3-SAx, Crystal, OPTi, Analog Devices, VIA 686), disk controllers, USB 2.0 and USB mass storage |
| `EXTRA` | [win98-driver-lib-extra](https://github.com/oerg866/win98-driver-lib-extra) | those it keeps out of its automatic setup because they are big, cover many chips or are less stable: ATI Radeon and Rage 128, GeForce, Matrox, VBEMP (a generic VESA driver for any display adapter), Sound Blaster Live and PCI128, Aureal Vortex, Ensoniq, AC'97 (Avance, VIA Vinyl), HD Audio |

The drivers belong to their makers; the libraries carry no licence of
their own. Like the Visual C++ installers ([VCREDIST.md](VCREDIST.md)),
they are never stored in this repository: the build fetches them, CI never
does, and an image built with `DRIVERPACK` must not be published.

`make setup DRIVERPACK=1` puts the pack on the [setup medium](SETUP.md)
too; Setup then offers to run `DRVINST /F /A` at the first start.

## Options

- `DRIVERPACK=1` takes `BASE`; `DRIVERPACK=all` both;
  `DRIVERPACK=BASE,EXTRA` names them.
- `DRIVERPACK_CLASSES` (default `GFX SND HDC MBD`): the kinds of driver,
  from the folder names (`[GFX]_...` display, `[SND]_...` sound, `[HDC]_...`
  disk controllers, `[MBD]_...` system board). win98rw has no network, so
  network cards (`NIC`) and the DOS network drivers (`NDIS2`) are left
  out; `all` takes everything.
- `DRIVERPACK_LOCAL=dir`: every subfolder of `dir` goes in as well, as
  `C:\DRIVERS\LOCAL\<name>` (the drivers of your own machines, such as the
  ones Windows 98 brings for the Cirrus 7548 and C&T 65550, or a
  vendor package for the NeoMagic NM2200).
- `DRIVERPACK_DIR` (default `build/driverpack`) keeps the clones. A folder
  `<name>` there without `.git` (a copy of the repository) is used as it
  is, so a machine that cannot reach GitHub can still build.
- Without `SYSTEM_MB` the disk grows by the size of the pack: about 90 MiB
  for `BASE`, 250 MiB more for `EXTRA`. The build warns when the disk
  passes 504 MiB, the most a BIOS without LBA (the Libretto 20CT's)
  reaches.

On the disk each driver folder gets a DOS name, `C:\DRIVERS\<pack>\<kind><n>`
(`BASE\GFX002`, `EXTRA\SND017`); `README.TXT` lists the original names.
Files without a DOS (8.3) name, mostly manuals, and folders for other
systems (`NT`, `WIN2000`, `LINUX`, `OS2`, `MANUAL`) stay behind.

## Display coverage on the laptop profiles

On 2026-12-13 the pins matched the upstream master commits
[BASE 40ba878](https://github.com/oerg866/win98-driver-lib-base/tree/40ba8786ed0e45e251ecf7064be622abbf222123)
and [EXTRA 71694ea](https://github.com/oerg866/win98-driver-lib-extra/tree/71694eab859d52048a444952f4fd51498753322a).
The host DRVINST from #280 indexed the INF metadata of both packs
with all classes, including NIC and NDIS2. It counted 257 INFs, of
which 225 supplied 2,404 index entries for 1,943 distinct IDs.
Hardware, compatible and class IDs all count. This check covers
selection only. The [import survey](DRIVERPACK-SURVEY.md) measures a
different property. Installation and runtime checks need complete
driver packages on a private test disk.

| Adapter | ID supplied to DRVINST | BASE + EXTRA | With three local Windows 98 SE INFs |
|---|---|---|---|
| 86Box GD5429 | `*PNP0914` | none | DXCIRRUS |
| Libretto 20CT GD7548 | 1013:0038 | VBEMP | DXCIRRUS |
| Libretto 70CT C&T 65550 | 102C:00E0 | VBEMP | DXCHIPS |
| 86Box C&T 69000 | 102C:00C0 | VBEMP | VBEMP |
| VAIO C1X NeoMagic NM2200 | 10C8:0005 | VBEMP | VBEMP |
| 86Box S3 Trio64V2/DX | 5333:8901 | VBEMP | DXS3 |

VBEMP matched the PCI VGA class (`PCI\CC_0300`). The Cirrus 546x
package in BASE matched 1013:00D6, a different device. Other positive
controls were ATI 1002:4C4D and 3dfx 121A:0005 in BASE, and NVIDIA
10DE:0110 in EXTRA. Matching a generic VGA driver does not demonstrate
chip-specific acceleration.

To repeat at the project root, stage the packs into a fresh local
directory with the host tool. For the last two commands set `local_drivers`
to a directory containing one subfolder each for DXCIRRUS, DXCHIPS
and DXS3 from Windows 98 SE.

    make build/host/drvinst
    pack=$(mktemp -d)
    DRIVERPACK=all DRIVERPACK_CLASSES=all bash scripts/driverpack.sh "$pack"
    python3 tools/check-display-pack.py "$pack"
    combined=$(mktemp -d)
    DRIVERPACK=all DRIVERPACK_CLASSES=all DRIVERPACK_LOCAL="${local_drivers:?}" bash scripts/driverpack.sh "$combined"
    python3 tools/check-display-pack.py --with-se "$combined"

The [check](../tools/check-display-pack.py) runs host DRVINST with
`/F /H` against a temporary Windows directory, without installing
anything. It checks the first INF and matched ID for each of the ten
devices and exits with status 1 on a mismatch. The explicit PCI
probes use zero subsystem and revision values.
For an actual machine check its enumerated IDs as well. Some BASE
paths contain `:Zone.Identifier`, which prevents a normal Windows
checkout. Use a Linux filesystem for the build's driver cache.

### ATI display drivers

[ATI.md](ATI.md) lists every ATI card QEMU and 86Box emulate, with its
PCI ID, the driver DRVINST selects from these packs or Windows 98 SE
`DXATI.INF`, and how close it is to the laptops' Rage Mobility M1 and
Mobility Radeon M6. In short, BASE `ATIi9xae` covers the Mach64 Rage
Pro, XL, LT Pro and 4C4D (M1). EXTRA `C8_11774` covers the Radeon 7000
(5159) but not the M6 IDs, and EXTRA `Atii9xaa` covers the Rage 128.
The only M6 INF found, Compaq's, names 4C59 with two Compaq subsystems
only ([D08](ATI.md#mobility-radeon-m6-oem-inf)).

Use [86Box](../86box/README.md#ati-display-profiles) for Mach64.
On both Rage Pro devices the Windows 98 SE and BASE packages
installed on separate win98rw disks. See [the runtime checks](testing/rage-pro.md)
for where each stopped after the reboot.
The [QEMU video test](../scripts/test-qemu.sh) runs the built-in
RV100 path. The separate [EXTRA test](testing/radeon.md)
installed all 24 files on RV100. InquireInfo passes. Comparing
EnableDevice needs a [matching video BIOS](plan/display.md#d-radeon-and-mobility).

## The index

`DRVINDEX.TXT` has one line per id of every model of every INF in the
pack (made by the build with the host's `drvinst /X`, or on the machine by
`DRVINST /X C:\DRIVERS`, and by `/F` when it is missing):

    ; win98rw driver index 1
    PCI\VEN_1002&DEV_4C4D <TAB> 0 <TAB> 20020228 <TAB> 0.0.0.0 <TAB> DISPLAY <TAB> BASE\GFX006\ATII9XAE.INF <TAB> ati.install <TAB> XPERT 98 AGP 2X

Fields: the id (upper case); its place in the model line (0 the model's
hardware id, 1 and on its compatible ids); `DriverVer`'s date as
`yyyymmdd` (0 when the INF has none) and version; the INF's `Class`; the
INF's path below the pack; the install section; the device description.
INFs with `Signature="$Windows NT$"` are left out. A 486 reads the whole
file in about a second: each line costs one hash of its id; the rest of a
line is read only when a device has that id.

After you add drivers to `C:\DRIVERS`, run `DRVINST /X C:\DRIVERS`.

## The devices

`DRVINST /F` and the control panel find the devices themselves
(`tools/drvinst/hwscan.c`):

- **PCI**: every function on bus 0 and behind PCI-to-PCI bridges, through
  configuration mechanism 1 (ports CF8h/CFCh). Each gets the ids Windows
  98's PCI enumerator gives it: hardware ids
  `PCI\VEN_v&DEV_d&SUBSYS_s&REV_r`, `PCI\VEN_v&DEV_d&SUBSYS_s`,
  `PCI\VEN_v&DEV_d&REV_r`, `PCI\VEN_v&DEV_d`; compatible ids
  `PCI\VEN_v&CC_ccsspp`, `PCI\VEN_v&CC_ccss`, `PCI\CC_ccsspp`,
  `PCI\CC_ccss`. Its key is `HKLM\Enum\PCI\VEN_v&DEV_d&SUBSYS_s&REV_r\BUS_b&DEV_d&FUNC_f`
  on bus 0 and `...\REV_r\<path>` behind a bridge (such as `000800` for
  an AGP card, [cleanroom/configmg.md](cleanroom/configmg.md) section 1),
  the one the kernel's CONFIGMG uses for the device node.
- **PnP BIOS**: the system board's device nodes (Plug and Play BIOS
  Specification 1.0A): the `$PnP` installation structure in F0000h-FFFFFh,
  functions 0 (number of nodes) and 1 (get node, current configuration)
  through its real-mode entry, called with DPMI function 0301h on a stack
  in DOS memory. The node's EISA id is its hardware id (`*PNP0B00`,
  `*ESS1879`, `*YMH0021`), the compatible-id tags of its third resource
  list its compatible ids; its key is `HKLM\Enum\BIOS\<id>\<node>`. The
  built-in sound chips of the notebooks are found this way. Setting
  `W98RW_NOPNPBIOS=1` skips the PnP BIOS.

- **ISA Plug and Play**: the kernel isolates the cards at boot and has a
  node for each of their functions ([cleanroom/isapnp.md](cleanroom/isapnp.md));
  the ids are those of its hardware key, such as `*YMH0021`.
- **Functions that a card's driver makes devices for** (`VIRTUAL\...`,
  `MF\...`: Sound Blaster emulation, joystick, MIDI port). They exist only
  after that driver has started. Installing a driver of class `MEDIA` or
  `MultiFunction` therefore writes `DRVINST /F /A /C` to `RunOnce`: at the
  next start it installs the pack's drivers for these functions alone and
  starts them without another restart. Run it by hand if the desktop is
  not used.

`/H` gives devices instead of the computer's, for tests and on the host:
`/H PCI:1013:00D6` (vendor and device, optionally `:subsys:rev:class` in
hex) or `/H *ESS1879`, up to 16 times.

## The match

A device takes the model whose ids share one of its own. The candidates
are ranked as Windows 98 ranks drivers, best first:

1. a hardware id of the device is the model's hardware id,
2. a hardware id of the device is one of the model's compatible ids,
3. a compatible id of the device is the model's hardware id,
4. a compatible id of the device is one of the model's compatible ids;

within each, an earlier id in the device's list, then in the model's,
goes first. Among equal ranks the newer `DriverVer` date wins, then the
higher version, then the earlier line of the index. The rank DRVINST
prints is `kind << 12 | device position << 6 | model position`.

So an exact `PCI\VEN_1002&DEV_4C4D` model of the ATI driver beats VBEMP,
which every display adapter matches by `PCI\CC_0300`, and VBEMP is still
there for a chip no driver knows. The standard PCI adapter the kernel
writes at boot for a display card without a driver counts as no driver
here, and the new driver takes its key
([configmg.md](cleanroom/configmg.md#a-display-adapter-without-a-driver)).

The install is the same as `DRVINST file.INF id` ([TESTING.md](TESTING.md),
installing drivers), with the device's own Enum key: files from
`CopyFiles` (compressed ones expanded, below), `AddReg`, `UpdateInis`, the
INF kept as `INF\OEMn.INF`, and `Driver=`, `HardwareID`, `DeviceDesc`,
`Mfg`, `MatchingDeviceId` in the registry.

## INF directives

DRVINST (`tools/drvinst/install.c`, `dosedit.c`) carries out these
directives of an install section, in this order:

| Directive | What it does |
|---|---|
| `Include` | loads the INFs it names: next to the driver's INF first (ATI's `ativmvxx.inf`), else in `C:\WINDOWS\INF` |
| `Needs` | runs the named sections of the included INFs as part of this install (same `HKR`), each once, before the section's own work |
| `AlsoInstall` | `Section(file.inf)`: `Include` and `Needs` in one (Windows 98 SE) |
| `DelFiles`, `RenFiles`, `CopyFiles` | files; a section a directive names may also come from an included INF (`DVCR.UpdateIni` of `msdv.inf`) |
| `UpdateInis` | whole INI lines |
| `UpdateIniFields` | fields of one INI line (`drivers=mmsystem.dll msmixmgr.dll`): replaced, removed or appended; flags bit 0 makes `*` a wildcard, bit 1 appends with `,` |
| `UpdateAutoBat` | `AUTOEXEC.BAT` in the boot drive's root: `CmdDelete`, `UnSet`, `PrefixPath`, `RemOldPath`, `TmpDir`, then `CmdAdd` |
| `UpdateCfgSys` | `FDCONFIG.SYS` (FreeDOS reads it before `CONFIG.SYS`; `CONFIG.SYS` when there is none): `DevRename`, `DevDelete`, then `DevAddDev`, `Files`, `Buffers`, `Stacks`, `LastDrive` |
| `DelReg`, `AddReg` | the registry; `HKR` is the driver key |
| `<section>.HW` | its `DelReg`/`AddReg` with `HKR` the device's own key in `HKLM\Enum` |
| `Reboot`, `Restart` | DRVINST says a restart is needed |

The syntax is the Windows 95/98 one (Resource Kit appendix on INF files,
the DDK's INF reference). Where those say nothing, our choices:

- `CmdAdd` inserts each new command before the first `W98RW`, `W32RUN`
  or `WIN` in `AUTOEXEC.BAT`, or appends it if none is present. Existing
  lines are skipped. On `system.img` the kernel has already started via
  `INSTALL=` in `FDCONFIG.SYS`. The inserted commands run before the
  desktop, too late for CONFIGMG's boot scan. Save kernel settings in
  the registry before restarting. If hardware needs a DOS utility before
  the kernel starts, run that utility before starting `W98RW` manually
  on a boot without the `INSTALL=` line.
- `DevAddDev` with a bare file name loads it from `C:\WINDOWS\`; flag 1
  puts the line first, otherwise last; a driver already loaded is not
  added twice.
- `Files`, `Buffers` and `LastDrive` are only raised, never lowered.
- `UpdateIniFields` keeps the line's own separator, drops its comment, and
  adds the line (and section) when it is missing and a new field is given;
  a new field whose old field is not there is appended.
- On the host, DRVINST edits the boot files in the parent of the staged
  Windows directory. Both slash styles work, including paths with a host
  drive letter. Device lines in the staged DOS configuration refer to
  `C:\WINDOWS\`. With win98rw's live registry, DRVINST uses the boot
  drive root and the actual Windows directory.

### win98rw's own system INFs

WDM drivers' INFs include INFs that come with Windows 98 (`ks.inf`,
`wdmaudio.inf`, `kscaptur.inf`, `ksfilter.inf`, `msdv.inf`) and name
sections of them with `Needs` and `AlsoInstall`. win98rw has its own
files under those names in `tools/drvinst/inf/`, written for our WDM layer
(only the section names are the interface); `make system` puts them in
`C:\WINDOWS\INF`. `KS.Registration` sets `DevLoader=*ntkern` unless the
driver's INF gives one; the others have nothing to do on win98rw (WINMM
finds WDM sound cards by their device interfaces, there is no DirectShow
kernel-streaming proxy or DV codec) and are there so the install finds
them.

### For a device, by install section

`DRVINST /I device /M section file.INF` installs the model whose install
section is `section` (an INF may give one hardware id to several models)
for the device whose key below `HKLM\Enum` is `device` (such as
`PCI\VEN_1002&DEV_4C4D\000800`), instead of the node the
hardware id would name. SETUPX's `DiInstallDevice` installs a 16-bit
installer's chosen driver this way
([cleanroom/setupx.md](cleanroom/setupx.md), section 5).

### Removing a driver

`DRVINST /R device` (a hardware id, or the device's key below
`HKLM\Enum`) removes its driver key and Enum key. If the INF the driver
came from (`InfPath`, `InfSection` in the driver key) has uninstall
directives, as ATI's have, they run first: `UninstallFiles` and
`CleanFiles` delete the files of the `CopyFiles` sections they name,
`UninstallReg` and `CleanReg` take away the values of the `AddReg`
sections they name (and their keys once empty), `UninstallUpdateInis`
removes the lines an `UpdateInis` section wrote.

## Compressed files

DRVINST looks up the original filename in
[SourceDisksFiles](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-sourcedisksfiles-section).
The disk ID selects the fourth field of
[SourceDisksNames](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/inf-sourcedisksnames-section),
relative to the INF directory. A per-file subdirectory goes below
that path. DRVINST tries both the plain and compressed filenames
there before trying the per-file subdirectory alone and finally the
INF directory. This also supports flattened copies of driver disks.

Driver disks of that time ship most files compressed by Microsoft's
`COMPRESS.EXE`, the last letter of the name replaced by `_` (`546X.DR_`
for `546X.DRV`). DRVINST looks for that name when the plain one is not
there and expands any file that starts with the `SZDD` header as it copies
it (`tools/drvinst/szdd.c`; the format is in
[cleanroom/szdd.md](cleanroom/szdd.md)).

## What loads an installed driver

The registry and files are as Windows 98 has them; what win98rw does
with them depends on the class:

- WDM drivers (`DevLoader=*NTKERN`, such as the HD Audio and VIA Vinyl
  AC'97 drivers of `EXTRA`) are started by the kernel at the next boot
  ([WDM.md](WDM.md)).
- Display drivers start from the display adapter's driver key at the
  next boot: the kernel loads the mini-VDD of `DEFAULT\minivdd` and GDI32
  enables the `.DRV` of `DEFAULT\drv`, both from `WINDOWS\SYSTEM`. A
  driver that is missing, damaged or refuses leaves the desktop on VBE.
  One that hung or crashed is left alone from the next start on, until
  DRVINST installs a display driver again. `W98RW_DISPLAY` set by hand
  comes first: a `.DRV` name, or `OFF` for VBE. Holding Shift while the
  kernel starts skips the driver once
  ([vdd.md](cleanroom/vdd.md#loading-the-installed-driver)).
- CONFIGMG makes up to four PCI VxD nodes for functions with a
  `Driver=*.vxd` entry outside the display and `DevLoader=*NTKERN` paths.
  At boot it looks for the named VxD among the loaded drivers, then
  tries VXDLDR if necessary. Disabling the device in Device Manager
  skips that start. Check the `configmg:` log lines for load errors.
- A PnP BIOS match alone does not create a kernel node. CONFIGMG handles
  the Sound Blaster (`BLASTER`) and the Windows Sound System codec
  (`W98RW_WSS`) separately. Other legacy ISA cards installed by hand
  (`DRVINST /H *ESS1681`) get a node from the `Resources` DRVINST writes
  from the INF ([configmg.md](cleanroom/configmg.md#5-legacy-devices-from-the-registry)).

## Installing on a disk copy

`scripts/drvcheck.sh` installs drivers from the pack the way a user does
and checks them after a restart, on QEMU, for one device of each class
it has a driver for (task [G07](plan/vxd.md#g-storage-and-driver-packs)).
It is run by hand: CI does not fetch the pack.

    make CPU=pmmx system images      # system.img, DEVPROBE, DISPCHK, DONE.COM
    CPU=pmmx bash scripts/drvcheck.sh [vga es1370 ac97 hda]

Without `DRVCHECK_PACK` it fetches BASE and EXTRA (classes GFX, SND,
MBD) into `build/pmmx/drvcheck/pack`; `DRVCHECK_IMG` takes another
system disk, such as a release image. For each profile, in
`build/pmmx/drvcheck/PROFILE/`:

1. a sparse copy of `system.img` is drive C:, the pack drive D:
   (read-only through QEMU's snapshot);
2. the first boot runs `DRVINST /F /A D:\DRIVERS`, as Control Panel's
   "Find drivers" does, and DONE.COM ends QEMU;
3. on the host the device's driver key must name the INF that host
   DRVINST `/F` selects for the same PCI ids from the same pack (DRVINST
   keeps it as `WINDOWS\INF\OEMn.INF`, compared byte for byte), the
   drivers it copied must be on the disk with their data and
   `fsck.fat -n` must find the file system clean. `reg.diff` and
   `files.diff` are what changed;
4. the second boot is the restart and runs the class check: for a
   display adapter `DEVPROBE` and `DISPCHK /I` on the installed `.DRV`
   (started from the driver key, nothing is set by hand), for a sound
   card `SNDTEST /T` and `DSTEST /T`, through the installed driver
   (WINMM's `wdm` or `native` backend, not its own chip drivers).

`summary.txt` has one PASS or FAIL line per step; `install.log` and
`check.log` are the debug console of the two boots. On 18 December 2026,
main at 23dfe0c with the two fixes below, Pentium MMX build, QEMU 8.2:

| Profile | Device | Driver selected and installed | Restart and class check |
|---|---|---|---|
| `vga` | QEMU VGA `1234:1111` | BASE `boxv9x.inf`, QEMU SVGA PCI | PASS: `BOXVMINI.DRV` owns the 640×480×8 desktop, `DISPCHK /I` reads back what it wrote |
| `es1370` | Ensoniq `1274:5000` | EXTRA `EAPCI95.INF` (`EAPCI.VXD`, `EAPCI95.DRV`, 11 files) | FAIL: the `.DRV` loads with its node, then shows "cannot load MIDI waveset" and waits for a click. Fixed since: [passes](testing/sound.md#es1370-audiopci-on-qemu-against-windows-98-se-g07) on a corrected QEMU |
| `ac97` | Intel AC'97 `8086:2415` | EXTRA `VinylCmp.inf` (WDM), newer than `VALCX95.INF` | FAIL: plays through WDM, but SNDTEST 36 (0.5 s done in 13 ms) and DSTEST 42. Explained since: [QEMU's Run bit](testing/sound.md#wavepci-playback-vinyl-ac97-on-qemu) |
| `hda` | Intel HDA `8086:2668` | EXTRA `HDA.inf` (WDM) by `PCI\CC_0403` | FAIL: SNDTEST 40, the pin refuses 11025 Hz stereo. DSTEST passed in this run. Fixed since: [all five steps pass](testing/sound.md#hd-audio-clock-and-capture-speed) (22 December 2026) |

Installation, selection, files and the file system passed on all four.
The first runs found two faults on the display path, now fixed: the
display node gave `CM_Get_First_Log_Conf(ALLOC_LOG_CONF)` nothing, so
BOXV9X's LibMain found no frame buffer ([configmg.md](cleanroom/configmg.md#2-the-protected-mode-api-int-2fh-ax1684h-bx33h)),
and DIBENG's `CreateDIBPDevice` made its screen bottom-up
([win16-display.md](cleanroom/win16-display.md)). The sound results are
open issues of [G07](plan/vxd.md#other-open-issues).

### Sound checks with individual packages

On the d9baafc Pentium MMX image, install one package at a time from
EXTRA 71694ea with DRVINST `/F /A`. Reboot QEMU with
`-cpu pentium,mmx=on -m 64`, the corresponding sound device, the null
audio backend and the PC speaker disabled. Run SNDTEST and DSTEST with
`/T`. This isolates playback from driver selection.

* ES1370 installed 11 files. Before the restart, SHA-256 checks of
  `EAPCI2M.ECW` and `EAPCI4M.ECW` in `WINDOWS\SYSTEM` matched the pack.
  `DEFAULT.ECW` matched the 2 MB bank. For the repeat use the rebuilt
  i486 kernel and W16HOST with the updated WINMM on the Pentium MMX
  disk. With `W98RW_W16LOG=1`, the
  driver opened that default file and `_hread` returned all 2,257,237
  bytes. The next [Map_Flat](cleanroom/vxd-services.md#19-what-native-sound-drivers-rely-on)
  used a packed pointer in Client_EBP. With that mapping supported,
  both programs reached playback without the MIDI error. This checks
  waveset loading only. SNDTEST 29 still timed out waiting for buffers
  and DSTEST 16 saw a stationary cursor. With `-trace enable=es1370*`,
  QEMU rejected a 705600 Hz stream on channel 1, logged frame and
  sample count writes and reported no audio transfers. A separate
  [qtest run](testing/sound.md#es1370-register-check-on-qemu-g07)
  reproduced a register access problem without a guest.
  With the model corrected both programs and the MIDI synthesizer
  [match Windows 98 SE](testing/sound.md#es1370-audiopci-on-qemu-against-windows-98-se-g07).
* Vinyl AC'97 failed SNDTEST 36 with both the original WINMM and the
  [HDA fixes](testing/sound.md#hd-audio-rate-conversion-and-underruns).
  The 500 ms buffer completed in 19 and 36 ms respectively. Both runs
  failed DSTEST 16 (stationary cursor). With the updated WINMM and
  `-icount shift=4,align=off,sleep=on`, the same buffer completed in
  31 ms and DSTEST failed at 42.
  Two causes were found (#552): PortCls's WavePci pin, now fixed, and
  QEMU's AC'97 emulation, which loses sound on Windows 98 SE too. With
  both fixed SNDTEST, DSTEST and RECTEST pass
  ([comparison and QEMU change](testing/sound.md#wavepci-playback-vinyl-ac97-on-qemu)).

## Compatibility

Which of the pack's drivers can load on win98rw at all, and what they
miss, is in [DRIVERPACK-SURVEY.md](DRIVERPACK-SURVEY.md).

## Test

`test.img`'s run on QEMU has `W32RUN DRVINST /T /Q /F /A C:\PACK` with the
small pack in `tests/drivers/pack` (made into `C:\PACK` on `test.img`, its
file compressed by `scripts/mkszdd.py`): DRVINST finds the i440FX host
bridge and the PIIX3 on the PCI bus, makes the index on the machine,
must rank the exact id over a newer class-code match and the newer of
two drivers with the same id over the older, installs both and expands
the compressed file. It prints `DRVFIND: PASS`. The host run
(`make check-drivers`, `tests/drivers/packtest.sh`) also checks that a
model listed only with a subsystem (`SUBSYS\OEMSUB.INF`, the shape of
Compaq's [M6 INF](ATI.md#the-laptop-chips)) is chosen for that
subsystem and for no other.
