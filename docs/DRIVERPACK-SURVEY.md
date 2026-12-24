# Driver pack compatibility survey

A static check of every driver in the driver pack
([DRIVERPACK.md](DRIVERPACK.md), `BASE` and `EXTRA`, all classes) against
the interfaces win98rw provides. Nothing is run: `tools/drvsurvey.py`
reads what each driver file imports and compares it with what our kernel,
W16HOST and DLLs export. The full tables it writes are in
[survey/driverpack-tables.md](survey/driverpack-tables.md); this page is
the reading of them (December 2026, pinned pack commits of
`scripts/driverpack.list`).

A driver that imports everything it needs is not proven to work: the
calls must also behave like Windows 98's, and some driver models need a
host we do not have at all (see below). A missing import can prevent a
driver from loading or leave it with a stub at run time. The survey
counts either case as a missing import.

## What is read

| Kind | Read | Compared with |
|---|---|---|
| VxD (LE) | dynamic links (`INT 20h` + device/service dword), own device id from the DDB | services registered in `kernel/*.c` (VMM and every built-in VxD: VPICD, VDMAD, V86MMGR, VXDLDR, VDD, IOS, IFSMGR, VCDFSD, VCACHE, CONFIGMG, MMDEVLDR, PERF, VMCPD, VPOWERD, SHELL, VWIN32, VTD, VKD, VMOUSE, DDRAW, DSOUND), NTKERN.VXD (`ntkern/vxd/ddb.asm`) and VxDs of the pack itself |
| 16-bit (NE) | module reference table, relocation records | W16HOST built-in modules (`w16/*.c`); entries whose handler is `unimpl` count as missing |
| Win32 (PE) | import directory | export tables of our built DLLs |
| Kernel mode (PE .SYS/.MPD) | import directory | NTOSKRNL.EXE, HAL.DLL, and the ReactOS PortCls/KS/DRMK `.spec` exports |
| INF | directives of every install section | the directives DRVINST handles |

The kernel's services are found where they are registered: VMM's by
`reg`, `creg` and `svc_tab[...]`; every other built-in VxD from its
`struct ddb` and the `vmm_builtin` call that fills its table, with the
`builtin_svc` array it passes, direct stores into that table, `TAB_FN`
and similar macros, and `{ n, fn }` arrays stored in a loop. Handlers
named `*unimpl*` are skipped. A service number may be a C integer literal
or an uppercase `#define` name of the file or of a header it
includes, such as the registry services of
[common/vendor/registry.h](../common/vendor/registry.h); comments and
strings are skipped, and a name that does not resolve to a number stops
the survey with its file and line. `make check-survey` tests this on the
host without a pack: literals, names, comments, unused definitions,
unknown names, devices in any kernel file and the specific registry,
profile, VXDLDR, IFSMGR, VCDFSD, VCACHE and DSOUND services of the real tree.

Only files a Windows 98 INF of their folder copies are judged; setup
programs, tools and NT-only drivers are counted and left out. Files whose
version information names Microsoft are not examined
([CLEANROOM.md](CLEANROOM.md)).

## Summary

| Kind | Judged | Import everything they need |
|---|---|---|
| VxD | 300 | 269 |
| 16-bit `.DRV`/`.DLL` | 233 | 208 |
| Win32 `.DLL`/`.EXE`/`.CPL` | 483 | 437 |
| Kernel mode `.SYS`/`.MPD` | 123 | 7 |

Of the 161 [driver folders](survey/driverpack-tables.md#by-class), 153 have
at least one judged file. All judged files link in 46 folders. These include
24 display drivers (`[GFX]_qemu`, `[GFX]_vbemp` (the generic VESA
driver), `[GFX]_mediagx`, `[GFX]_powervr_pcx1_pcx2`, 3dfx Voodoo 1,
Voodoo 2, Voodoo Rush and Banshee, Intel 740, Rendition Verite 1000 and
2200, S3
Savage 3D, Savage 4, Savage 2000 and Trio3D/2X, Silicon Motion SM712, `[GFX]_s3_unichrome_k8`,
SiS 559x, 6326 and the unified 3.57 driver, Trident 9320–9753 and
9385/9382, XGI Volari and Volari Reactor), the AHCI driver
(`[HDC]_rloew_generic_ahci`) and 21 [sound drivers](#sound-41-folders).

Win32 files that import Microsoft's Visual C++ runtime (`MFC42.DLL` and the like)
count as linking: `make system VCREDIST=1` brings it
([VCREDIST.md](VCREDIST.md)), and DRVINST says when it is missing.

A 16-bit import W16HOST does not implement does not stop a module from
loading: it becomes a logging stub that returns 0
([cleanroom/win16-thunks.md](cleanroom/win16-thunks.md) §7), but the
survey still counts it as missing.

## By driver model

### Display (41 folders)

Model: 16-bit display `.DRV` on DIBENG + mini-VDD VxD + 32-bit
DirectDraw/Direct3D HAL DLL. GDI32 can already run such a driver through
W16HOST (`W98RW_DISPLAY`, the Cirrus driver), so this is the closest
class.

Of the judged display files, 523 of 582 link: 44 of 44 display `.DRV`
files, 48 of 51 other 16-bit files, 92 of 100 VxDs, 337 of 364 Win32
files, 2 of 23 kernel-mode files. Done for them: the DIBENG
entries (`DIB_StrBlt`, `DIB_ScanLR`, `DIB_GetCharWidth`, `DIB_DibBlt`,
`DIB_DibBltExt`, `DIB_BitmapBits`), the 16-bit KERNEL local heap and file
calls, VMM page services and [AGP GART](cleanroom/gart.md) through
the host bridge's miniport when available, events and time-outs, the `SHELL`, `VWIN32`, `VTD` and `VKD`
devices ([cleanroom/vxd-services.md](cleanroom/vxd-services.md) 14-15),
DDRAW's heap manager, KERNEL32 thunk helpers and ToolHelp32, and
`NTKERN`'s VxD services (004Bh; the Matrox and PowerVR mini-VDDs use
service 9, PDO to device node), which load `NTKERN.VXD` without the rest
of the WDM layer ([WDM.md](WDM.md), "Services for VxDs"), the DirectDraw
device (004Ah) that 17 mini-VDDs and AGP miniports ask for write
combining on the frame buffer ([cleanroom/vxd-services.md](cleanroom/vxd-services.md)
17), and 16 -> 32 flat thunks (`C16ThkSL01`, KERNEL.631) for the 13
16-bit files that call a 32-bit DLL of their own, 5 of them display
`.DRV`s ([cleanroom/win16-thunks.md](cleanroom/win16-thunks.md) 6.5),
the `VMD` device (000Ch), VMM's `Call_When_VM_Returns`, `Suspend_VM`,
`Resume_VM`, `Close_VM`, `Simulate_IO`, `Simulate_VM_IO`,
`Unhook_V86_Int_Chain`, memory contexts, `_BlockOnID`, `_GetVxDName`
and `VMM_GetVxDLocationList`, `V86MMGR_Get_VM_Flat_Sel` and `VTD_Delay`
([cleanroom/vxd-services.md](cleanroom/vxd-services.md) 18), and GDI32's
`GetGlyphOutlineA`, `GetRasterizerCaps`, `GetRandomRgn` and
`SwapBuffers` for OpenGL drivers (bitmap fonts only, no OpenGL).

What still blocks:

1. Video capture (ATI All-in-Wonder, Rage 128): `STREAM.SYS` and
   `DXAPI.SYS` (18 files), left for later.
2. Single VxDs: the vendors' own devices
   (PowerVR Kyro, Trident, Cirrus 546x). `PCI` (0043h, 3dfx Voodoo 3/5):
   Done (#636).
3. Win32: `DCIMAN32.DLL`, SETUPAPI INF functions in setup programs,
   `OPENGL32.DLL` for the OpenGL drivers' helper DLLs.

### Sound (41 folders)

Model: VxD + 16-bit MMSYSTEM installable driver (`DriverProc`), or WDM
`.SYS`.

- The two WDM drivers (`[SND]_andrew-hoffman_hdaudio` and
  `[SND]_via_vinyl_ac97`) link completely and play through WINMM's `wdm`
  backend ([WDM.md](WDM.md)).
- WINMM offers a `native` backend for VxD + `.DRV` drivers. It
  hosts the 16-bit installable driver in W16HOST
  ([cleanroom/mmsystem-drivers.md](cleanroom/mmsystem-drivers.md)).
  Their property sheet pages (`COMMCTRL` 160/161, the `EnumPropPages`
  provider of the driver key) show in Control Panel, Drivers,
  Properties ([cleanroom/win16-thunks.md](cleanroom/win16-thunks.md),
  section 9).
- `SHELL_Message`, the boot log services and the VKD's local hot key
  services are there ([cleanroom/vxd-services.md](cleanroom/vxd-services.md)
  15), and so is the DirectSound device (357Eh) their HAL registers with
  (section 20), which completed 7 folders (Analog Devices AD1817, Avance
  ALS1xx and ALS300, C-Media CM8330, ESS ISA, MediaGX, Mozart).
  The VMM services that sound and display VxDs still lacked
  ([section 24](cleanroom/vxd-services.md#24-handlers-v86-pages-time-slices-must-complete-sections))
  completed SiS 7018. The [device services](cleanroom/vxd-services.md#25-devices-next-to-the-vmm-that-sound-and-display-drivers-use)
  (`PERF`, `VMCPD`, power handlers, [CONFIGMG's nodes and range lists](cleanroom/configmg.md#6-range-lists),
  VDMAD scatter/gather, waits, the error box, `ShellExecute`) completed
  eleven more: Analog Devices AD1812 and AD1815/1816, Aztech 3328,
  C-Media CM8378, Crystal CS4280 and CS462x, OPTi 924, 929 and 931,
  Rockwell Riptide and Yamaha SW1000XG. Of the 41 folders 21 are complete.
  This checks imports only; [four sound cards in 86Box](testing/drivers.md#pack-drivers-in-86box)
  were tried with the drivers themselves. The ESS driver registers its HAL, and
  DirectSound uses it ([plan G09](plan/vxd.md#g09-directsound-vxd)).

### Disk controllers (35 folders)

Model: SCSIPORT miniport (`.MPD`) under IOS, or VxD port driver (`.PDR`).
32 folders need `SCSIPORT.SYS`, which we do not have; 7 need nothing else.
win98rw reads disks with its own IDE driver in the kernel, so
this only matters for machines booting from SATA/SCSI controllers.

### Network (43 folders), USB 2.0 (1 folder)

Need `NDIS.SYS` and NETDI (network), `USBD.SYS`/`WMILIB.SYS` (USB). Out
of scope: win98rw has no network, and USB is planned as a native stack,
not through WDM.

## Most needed, all classes

VxD devices that are not there at all, by number of driver files:
`VCOMM` 7 (modems), 3AB7h 7 (nothing in the packs provides it; ES1370
[plays without it](DRIVERPACK.md#sound-checks-with-individual-packages)),
then three files or fewer for each. `IFSMGR` (31 before), the DirectDraw
VxD (17), the DirectSound VxD (41), the power management device (0026h,
17) and `VMCPD` (14) are built into the kernel.

VMM and device services: `_PELDR_*` (2 disk drivers), and one Intel
network VxD wants `_Call_On_My_Stack` and CONFIGMG 74h. The numbers of
the VMM that no sound or display driver asks for are listed in
[VXD-SURVEY.md](VXD-SURVEY.md#the-other-171-numbers). `SHELL_Message` (55), the boot log (31)
and the VKD's local hot keys (14) were added after this survey's first
run.

16-bit: MMSYSTEM `waveOut*` (3 files each), SETUPX `Ip*` INF line
functions and `DiOpenDevRegKey` (2). SETUPX's device installer (`Di*`),
its registry functions (`SUReg*`) and the property sheet pages (COMMCTRL
160/161) are there ([cleanroom/setupx.md](cleanroom/setupx.md), sections
5 and 7).

## Priority gaps

First report of 16.12.2026, tables of 23.12.2026: pack BASE `40ba878` + EXTRA `71694ea`, our DLLs
from the `build-de1189522d` system image (the export tables do not
change with #456), W16HOST at #457 and the kernel at #458. The
[DirectSound update](plan/vxd.md#g09-directsound-vxd) at #469 is included
in the totals above. Gaps are ranked by
the driver folders they block, outside network (NDIS, NETDI) and
SCSIPORT miniports, which are out of scope. These are imports that are
missing; they say nothing about whether a driver that links runs.
USER32's `CharUpperW`, `GetWindowLongW`, `SetWindowLongW` and
`ShowWindowAsync` in the [tables](survey/driverpack-tables.md) are exported since #641.

| Gap | Folders (files) | Class | How to test |
|---|---|---|---|
| `SHELL_Message` (0017h service 4) | 34 (55) | SND | Done: DIOCTEST code 7; a sound VxD from BASE (ESS, Yamaha) loading on QEMU or 86Box logs its messages |
| DirectSound VxD (357Eh) | 32 (41) | SND | DIOCTEST code 8 checks registration. [DSTEST /H on ES1688](plan/vxd.md#g09-directsound-vxd) plays through the registered HAL's primary on 86Box. |
| Boot log (VMM `Open/Write/Close_Boot_Log`) | 23 (31) | SND | Done: DIOCTEST code 7; the lines reach the kernel log |
| Power management VxD (0026h) | 17 (17) | HDC, GFX | Done: DEVTEST; APMTEST covers the BIOS side |
| `VKD_Local_Disable/Enable_Hot_Key` | 14 (14) | SND | Done: DIOCTEST code 7 |
| `PERF` (0048h), `VMCPD` (0011h) | 9 (14) each | SND | Done: DEVTEST |
| CONFIGMG, VDMAD, VTD, VWIN32 and SHELL services | up to 7 files each | SND, GFX | Done: DEVTEST and APPYTEST, the same answers on Windows 98 SE |
| `STREAM.SYS`, `DXAPI.SYS` | 2 (18) and 2 (4) | GFX | ATI Rage and Rage 128 video capture: left for later |
| `PCI` (0043h) | 2 (2) | GFX | Done (#636): the Voodoo 3's mini-VDD searches the bus with [`_PCI_Read_Config`](cleanroom/vxd-services.md#257-pci) |

Failures observed at run time with drivers that link are tracked where
they were seen, not here: [pack drivers in 86Box](testing/drivers.md#pack-drivers-in-86box), Rage Pro with BASE on the first desktop and
ATIR3's video memory size ([plan/display.md](plan/display.md)).

## INF directives

DRVINST handles every directive the pack's install sections use but two
vendor typos (`MaxInstance`, `UpdateInit`): `Include`/`Needs`/`AlsoInstall`
through win98rw's own `KS.INF`, `WDMAUDIO.INF`, `KSCAPTUR.INF`,
`KSFILTER.INF` and `MSDV.INF`, `.HW` sections, `UpdateIniFields`,
`UpdateAutoBat`, `UpdateCfgSys`, and the uninstall directives with
`DRVINST /R` ([DRIVERPACK.md](DRIVERPACK.md#inf-directives)). `LogConfig`,
`DriverVer` and Windows NT's `.Services`, `BusType`, `Characteristics`,
`DeviceID` need no action.

## Running it

```
make                      # W16HOST, our DLLs, NTOSKRNL/HAL
scripts/reactos.sh        # PortCls/KS/DRMK export lists
tools/drvsurvey.py PACK --ddk DDK_INC_DIR --names WINE_DLLS_DIR \
    --md docs/survey/driverpack-tables.md [--json OUT]
```

Without the toolchain, the DLLs can come from a published system image
instead of `make`: copy every `.DLL`, `.DRV` and `.EXE` of a `build-<sha>`
release image (FAT partition at sector 63, e.g. `mcopy -s -i IMG@@32256`)
into `build/`. Only their export tables are read; the kernel and W16HOST
are read from the sources. The DDK names come from the `.INC` files of
github.com/JackTrapper/WindowsInclude, the 16-bit names from the `.spec`
files under `dlls/` of a Wine tree.

`PACK` is the driver library tree (or `C:\DRIVERS` from
`scripts/driverpack.sh`). `--ddk` and `--names` only add names to the
report (DDK `.INC` files, e.g. github.com/JackTrapper/WindowsInclude;
Wine's 16-bit `.spec` files).
