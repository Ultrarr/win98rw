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

A driver takes effect at the next start of win98rw.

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
  ones Windows 98 brings for the Cirrus 7548, C&T 65550 or NeoMagic chips,
  which these libraries do not have).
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
  `PCI\CC_ccss`. Its key is `HKLM\Enum\PCI\VEN_v&DEV_d&SUBSYS_s&REV_r\BUS_b&DEV_d&FUNC_f`,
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

Cards that only ISA Plug and Play isolation would find (an ISA sound card
in a desktop) are not found yet; `DRVINST /F /H` takes their ids by hand.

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
there for a chip no driver knows.

The install is the same as `DRVINST file.INF id` ([TESTING.md](TESTING.md),
installing drivers), with the device's own Enum key: files from
`CopyFiles` (compressed ones expanded, below), `AddReg`, `UpdateInis`, the
INF kept as `INF\OEMn.INF`, and `Driver=`, `HardwareID`, `DeviceDesc`,
`Mfg`, `MatchingDeviceId` in the registry.

## Compressed files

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
- Display drivers are used by GDI32 when `W98RW_DISPLAY` names their
  `.DRV` (as with the Cirrus driver,
  [TESTING.md](TESTING.md#native-display-drivers)).
- Sound and other VxD drivers of PCI and PnP BIOS devices are installed
  but not loaded yet: the kernel's CONFIGMG makes device nodes only for
  display adapters, WDM devices, disks and the `BLASTER` card. win98rw's
  own drivers (WINMM's sound drivers, the chip drivers of DirectDraw) keep
  working as before.

## Compatibility

Which of the pack's drivers can load on win98rw at all, and what they
miss, is in [DRIVERPACK-SURVEY.md](DRIVERPACK-SURVEY.md).

## Test

`test.img`'s run on QEMU has `W32RUN DRVINST /T /Q /F /A C:\PACK` with the
small pack in `tests/drivers/pack` (made into `C:\PACK` on `hd.img`, its
file compressed by `scripts/mkszdd.py`): DRVINST finds the i440FX host
bridge and the PIIX3 on the PCI bus, makes the index on the machine,
must rank the exact id over a newer class-code match and the newer of
two drivers with the same id over the older, installs both and expands
the compressed file. It prints `DRVFIND: PASS`.
