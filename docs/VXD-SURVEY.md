# Windows 98 VxD survey

What happens when the kernel loads Windows 98's own VxDs, one at a time,
with `scripts/vxd-survey.sh` (each VxD alone on a copy of `test.img` in
QEMU, `W98RW /T`). The list of VMM and device services the kernel does not
have yet comes from the kernel's own log lines (`... is not implemented`,
`device N service M is not available`).

Last run: 2026-12-08, `main` after #184, QEMU 8.2 (`-cpu pentium3 -m 64`);
`NDIS2SUP` and `VRTWD.386` again on 2026-12-18 (G06, QEMU 8.2), after the
global V86 data area grew to 16 KiB.
Files: the VxDs of the reference Windows 98 SE install (QuickInstall
"micro", 98lite; `docs/BENCH.md`), `WINDOWS\SYSTEM`, `WINDOWS\SYSTEM\VMM32`
and `WINDOWS\SYSTEM\IOSUBSYS`. Never commit those files.
`VMM32.VXD` itself is not tried: it is the packed bundle of the core
devices (VWIN32, VKD, VCD, PAGESWAP, PERF and the others), which the
kernel provides itself.

How to repeat:

```sh
make images
S=/path/to/WINDOWS/SYSTEM
bash scripts/vxd-survey.sh "$S"                    # minus VMM32.VXD
bash scripts/vxd-survey.sh "$S/VMM32"
bash scripts/vxd-survey.sh --iosubsys "$S/IOSUBSYS"
WITH=VCOMM.VXD bash scripts/vxd-survey.sh "$S" LPT.VXD SERIAL.VXD
```

`WITH=` loads VxDs of the same folder first (what the tested one links
to); `LOGS=DIR` keeps the kernel log of each run.

## Summary

| Set | Tried | Run | Do not run |
|---|---|---|---|
| `SYSTEM` and `SYSTEM\VMM32`, alone | 49 | 23 | 26: 7 are built into the kernel, 1 is VMM itself, 18 others (below) |
| the same, VCOMM loaded first | 49 | 26 | 23: `LPT`, `SERIAL` and `PARALINK` run with `VCOMM.VXD` |
| `SYSTEM\IOSUBSYS` under the kernel's IOS | 19 | 16 register (4 stay, 12 unload at boot complete for want of a device) | 3: `HSFLOP.PDR`, `RMM.PDR`, `SCSIPORT.PDR` are not loaded by our IOS |

Before (after #11): 26 of 65 initialised, most of the rest needed IOS.
The sets differ (that run used a full Windows 98 install), so compare the
reasons, not the totals: IOS, IFSMgr, VCACHE and NTKERN's services are in
the kernel now, and no VxD of this set fails for want of IOS.

## SYSTEM and SYSTEM\VMM32

**Run (23):** `ddraw.vxd`, `dinput.vxd`, `dsound.vxd`, `FIOLOG`, `ISAPNP`,
`joyhid.vxd`, `LOGGER`, `LPTENUM`, `MOUHID`, `MSMOUSE`, `NDIS`, `NTKERN`
(Windows 98's), `QEMMFIX`, `quartz.vxd`, `SERENUM`, `SERWAVE`, `UDF`,
`VCOMM`, `VFIXD`, `VJOYD`, `VMCPD`, `VPOWERD`, `VSERVER`.
`MOUHID` and `joyhid` load our `NTKERN.VXD` for NTKERN's VxD services, as
on the system disk.

**Built into the kernel (7):** `CONFIGMG`, `IFSMGR`, `IOS`, `MMDEVLDR`,
`VCACHE`, `VMOUSE`, `VPICD`: the kernel refuses a second copy, by design.
`VMM.VXD` is not an LE VxD the loader takes (the kernel is the VMM).

**Fail (18):**

| VxD | Result | Why (from the log) |
|---|---|---|
| `LPT`, `SERIAL`, `PARALINK` | fail alone, run with `WITH=VCOMM.VXD` | need VCOMM (device 2Bh) |
| `UNIMODEM` | fails init, also with VCOMM | modems are out of scope |
| `WDMMDMLD` | fails init | VXDLDR service 0Bh (the PE loader's) |
| `NDIS2SUP` | fails init | since G06 its 4096-byte page-aligned global V86 block is given; it then asks `_Allocate_Temp_V86_Data_Area` (24 bytes) in Sys_Dynamic_Device_Init, which dynamic VxDs do not get (it declares dynamic loading, so the kernel sends that message, also when loaded at boot) |
| `VRTWD.386` | runs its init, stops at run time | since G06 its global V86 blocks (1024 and 4096 bytes) are given and it initialises (`1 VxD(s) running`); once DOS runs it calls kernel function 0EBh by `INT 2Eh`, which is not identified ([vxd-services.md](cleanroom/vxd-services.md) section 16.1), and the kernel stops there |
| `NWLINK`, `VDHCP.386`, `VREDIR`, `WSOCK`, `WSOCK2`, `FILESEC` | fail init | network devices (NDIS 28h, 480h and up) that are not there; networking is out of scope |
| `MSANALOG`, `MSGAME` | refuse `Sys_Dynamic_Device_Init` | joystick minidrivers, loaded through VJOYD for a device; nothing missing in the log |
| `PCI` | refuses `Sys_Dynamic_Device_Init` | nothing missing in the log; the kernel enumerates PCI itself |
| `VFD` | fails init | VFBACKUP (36h), a device of the `VMM32.VXD` bundle |
| `VFAT` | hung in the original survey | [Second volumes with FAT12, FAT16 and FAT32](cleanroom/fatfsd.md#fat12-and-fat32) give programs the answers of Windows 98 SE, including full disks, on the kernel's port driver and through DISKTSD. |

### Real-mode initialisation

Since H09 (2026-12-23) the kernel runs the 16-bit object that Windows
98's loader calls before protected mode ([vxd-services.md, section
22](cleanroom/vxd-services.md#22-static-loading-and-real-mode-initialisation)).
The VxDs of this set with one that are not built into the kernel, each
alone by SYSTEM.INI's `device=`:

| VxD | Its answer | Then |
|---|---|---|
| `VFAT`, `QEMMFIX` | load | runs |
| `VMCPD` | load, reference data 3 | runs; asks VXDLDR for its service 0Ch, which is not implemented |
| `VRTWD.386` | load | as in the table above |
| `VREDIR` | load | fails Sys_Critical_Init (device 480h, a network) |
| `NDIS2SUP` | do not load (8001h), as on SE | |
| `NDIS` | do not load (8001h) | |
| `VSERVER` | not needed (8003h) | |

The other tables come from earlier runs without that step.

## SYSTEM\IOSUBSYS (`--iosubsys`)

| Result | Drivers |
|---|---|
| register and stay | `APIX`, `DISKTSD`, `ESDI_506.PDR` (takes QEMU's CD-ROM), `SMARTVSD` |
| register, unload at boot complete (no device of theirs) | `ATAPCHNG`, `CDFS` (stays with ESDI_506, CDVSD and CDTSD, see [G05](cleanroom/isofs.md#windows-98s-cdfsvxd)), `CDTSD`, `CDVSD`, `DISKVSD`, `NECATAPI`, `OLDCDHLP`, `RMMBADRM`, `RMMFLRM`, `SCSI1HLP`, `TORISAN3`, `VOLTRACK` |
| not loaded | `HSFLOP.PDR`, `RMM.PDR`, `SCSIPORT.PDR`: our IOS loads `*.VXD` there and `ESDI_506.PDR` for the IDE controller node only |

`APIX` asks for device 33FCh (`not available`) and still registers.

## Missing services seen

| Service | Asked by |
|---|---|
| `_Allocate_Temp_V86_Data_Area` (VMM A9h) during Sys_Dynamic_Device_Init (refused by design) | `NDIS2SUP` |
| kernel function 0EBh by `INT 2Eh` | `VRTWD.386` (after its init) |
| `_Register_Win32_Services` (VMM 129h) | `VCOMM` (it runs anyway) |
| `Hook_Device_PM_API` (VMM 92h) | `MSMOUSE` (runs) |
| `Call_When_Idle` (VMM 3Ah) | `VPOWERD` (runs) |
| VXDLDR 0Bh, 0Ch (PE loader) | `NDIS`, `VMCPD` (both run), `WDMMDMLD` |
| CONFIGMG 32h | `NDIS` (runs) |
| VCD (0Eh), service 0 | `VCOMM` (runs) |
| devices not present: VCOMM 2Bh (when not loaded first), NDIS 28h, VFBACKUP 36h, 33FCh, network 480h, 488h, 493h, 496h, 497h | see the tables |

## VMM service coverage

At `ce08798`, [drvsurvey.py](../tools/drvsurvey.py) counts handlers for
232 of the 446 numbers in [vmmsvc.h](../kernel/vmmsvc.h). Reproduce
the count from the repository root with
`python3 -c "from tools.drvsurvey import our_vxd_services; print(len(our_vxd_services()[1]))"`.
The [registration scan](DRIVERPACK-SURVEY.md#what-is-read) excludes
`*unimpl*` handlers. A registered service may implement only part of
the behaviour a driver needs. The load results above are separate tests.
