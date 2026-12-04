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
host we do not have at all (see below). A driver that misses an import
certainly fails to load, or fails when it reaches that call.

## What is read

| Kind | Read | Compared with |
|---|---|---|
| VxD (LE) | dynamic links (`INT 20h` + device/service dword), own device id from the DDB | services registered in `kernel/*.c` (VMM, VPICD, VDMAD, V86MMGR, VXDLDR, VDD, IOS, CONFIGMG, MMDEVLDR) and VxDs of the pack itself |
| 16-bit (NE) | module reference table, relocation records | W16HOST built-in modules (`w16/*.c`); entries whose handler is `unimpl` count as missing |
| Win32 (PE) | import directory | export tables of our built DLLs |
| Kernel mode (PE .SYS/.MPD) | import directory | NTOSKRNL.EXE, HAL.DLL, and the ReactOS PortCls/KS/DRMK `.spec` exports |
| INF | directives of every install section | the directives DRVINST handles |

Only files a Windows 98 INF of their folder copies are judged; setup
programs, tools and NT-only drivers are counted and left out. Files whose
version information names Microsoft are not examined
([CLEANROOM.md](CLEANROOM.md)).

## Summary

| Kind | Judged | Import everything they need |
|---|---|---|
| VxD | 300 | 44 |
| 16-bit `.DRV`/`.DLL` | 233 | 21 |
| Win32 `.DLL`/`.EXE`/`.CPL` | 483 | 295 |
| Kernel mode `.SYS`/`.MPD` | 123 | 5 |

Driver folders whose every judged file links: 2 of 161, both WDM sound
drivers (`[SND]_andrew-hoffman_hdaudio`, `[SND]_via_vinyl_ac97`).

## By driver model

### Display (41 folders)

Model: 16-bit display `.DRV` on DIBENG + mini-VDD VxD + 32-bit
DirectDraw/Direct3D HAL DLL. GDI32 can already run such a driver through
W16HOST (`W98RW_DISPLAY`, the Cirrus driver), so this is the closest
class.

What blocks most folders:

1. DIBENG entries we declare but have not implemented: `DIB_ScanLR` (12),
   `DIB_GetCharWidth` (15), `DIB_BitmapBits` (30), `DIB_DibBltExt` (401),
   `DIB_StrBlt` (11). Needed by ~40 of 41 folders.
2. VMM memory services for mini-VDDs: `_CopyPageTable`, `_SelectorMapFlat`,
   `_LinPageLock/_LinPageUnLock`, `_PageReserve`, `_PageCommitPhys`,
   `_GetDemandPageInfo`; AGP: `_GARTReserve/_GARTCommit/_GARTUnCommit/_GARTFree/_GARTMemAttributes`.
3. `CONFIGMG_Call_Enumerator_Function` (DDC monitor reads), `_GetRegistryPath`.
4. DirectDraw kernel side: the `DDRAW` VxD (004Ah) and `DDRAW.DLL`
   `DDHAL32_VidMemAlloc/Free`, `HeapVidMemAllocAligned`, `VidMemFree`.
5. 16-bit KERNEL local heap (`LocalAlloc`/`LocalFree`/`LocalReAlloc`/`LocalSize`),
   `lstrcpyn`, thunk helpers `MapSLFix`, `UnMapSLFixArray`,
   `K32Thk1632Prolog/Epilog`; `SetDeviceGammaRamp`, ToolHelp32.

### Sound (41 folders)

Model: VxD + 16-bit MMSYSTEM installable driver (`DriverProc`), or WDM
`.SYS`.

- The two WDM drivers link completely. They still need the WINMM `wdm`
  backend ([WDM.md](WDM.md), next step) before an application can play
  through them.
- VxD + `.DRV` drivers need a host that WINMM does not have: WINMM uses
  its own chip drivers and never loads a 16-bit MMSYSTEM driver. Hosting
  them means a 16-bit installable-driver path (`OpenDriver`/`SendDriverMessage`
  into the `.DRV`, `DriverCallback` back) and the imports it implies:
  `USER.DefDriverProc`, `MMSYSTEM.DriverCallback`, `midiOutMessage`,
  `mmioOpen/Read/Descend/Close`, the KERNEL local heap, and dialog
  functions of the configuration pages.
- Their VxDs need `SHELL` (0017h) (37 folders), `Simulate_IO`,
  `Remove_IO_Handler`, global/VM time-outs and events, boot log services,
  and the DirectSound VxD (357Eh) for DirectSound hardware buffers.

### Disk controllers (35 folders)

Model: SCSIPORT miniport (`.MPD`) under IOS, or VxD port driver (`.PDR`).
32 folders need `SCSIPORT.SYS`, which we do not have; 7 need nothing else.
Others need `APM` (0026h), `VWIN32` (002Ah), and debug/string VMM
services. win98rw reads disks with its own IDE driver in the kernel, so
this only matters for machines booting from SATA/SCSI controllers.

### Network (43 folders), USB 2.0 (1 folder)

Need `NDIS.SYS` and NETDI (network), `USBD.SYS`/`WMILIB.SYS` (USB). Out
of scope: win98rw has no network, and USB is planned as a native stack,
not through WDM.

## Most needed, all classes

VxD devices that are not there at all, by number of driver files:
`SHELL` 103, `VWIN32` 45, `VTD` 43, DirectSound VxD 40, `IFSMGR` 31,
`VKD` 20, DirectDraw VxD 17, `APM` 17, `VMCPD` 13, `PERF` 11, `NTKERN`
(as a VxD service provider) 10.

VMM services: `_LinPageLock` 89, `Remove_IO_Handler` 75, `_LinPageUnLock` 69,
`_CopyPageTable` 56, `_PageReserve` 56, `Simulate_IO` 56,
`_PageCommitPhys` 54, `Schedule_Global_Event` 52, `_SelectorMapFlat` 46,
`Cancel_Time_Out` 45, `Set_Global_Time_Out` 44.

16-bit: KERNEL `LocalAlloc`/`LocalFree` 123, `LocalReAlloc` 112,
`LocalSize` 109, USER `DefDriverProc` 101, MMSYSTEM `DriverCallback` 96.

Win32: `DDHAL32_VidMemAlloc/Free` 32, `FatalAppExitA` 28, `MapSLFix` 26,
`SetDeviceGammaRamp` 19, ToolHelp32 snapshots 18.

## INF directives

DRVINST handles `CopyFiles`, `DelFiles`, `RenFiles`, `UpdateInis`,
`AddReg`, `DelReg`; `LogConfig` and `DriverVer` need no action. Ignored
today: `Include`/`Needs` (16 and 12 INFs; they pull sections from
Windows' own INFs, which the system disk does not carry),
`UpdateAutoBat` (13), `.HW` sections (10, hardware-key registry entries),
`AlsoInstall`, `UpdateCfgSys`, `UpdateIniFields`, uninstall sections.

## Running it

```
make                      # W16HOST, our DLLs, NTOSKRNL/HAL
scripts/reactos.sh        # PortCls/KS/DRMK export lists
tools/drvsurvey.py PACK --ddk DDK_INC_DIR --names WINE_DLLS_DIR \
    --md docs/survey/driverpack-tables.md [--json OUT]
```

`PACK` is the driver library tree (or `C:\DRIVERS` from
`scripts/driverpack.sh`). `--ddk` and `--names` only add names to the
report (DDK `.INC` files, e.g. `ddk/` of github.com/jhrobotics/vmdisp9x;
Wine's 16-bit `.spec` files).
