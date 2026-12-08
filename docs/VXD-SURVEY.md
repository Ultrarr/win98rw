# Windows 98 VxD survey

What happens when the kernel loads Windows 98's own VxDs, one at a time,
with `scripts/vxd-survey.sh` (each VxD alone on a copy of `test.img` in
QEMU, `W98RW /T`). The list of VMM and device services the kernel does not
have yet comes from the kernel's own log lines (`... is not implemented`,
`device N service M is not available`).

Last run: 2026-12-08, `main` after #184, QEMU 8.2 (`-cpu pentium3 -m 64`).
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
| `SYSTEM\IOSUBSYS` under the kernel's IOS | 19 | 15 register (4 stay, 11 unload at boot complete for want of a device) | 4: `CDFS.VXD` fails its init; `HSFLOP.PDR`, `RMM.PDR`, `SCSIPORT.PDR` are not loaded by our IOS |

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
| `NDIS2SUP` | fails init | `_Allocate_Global_V86_Data_Area` of 4096 bytes refused |
| `VRTWD.386` | crashes (debug trap in its init) | after the same refused `_Allocate_Global_V86_Data_Area` |
| `NWLINK`, `VDHCP.386`, `VREDIR`, `WSOCK`, `WSOCK2`, `FILESEC` | fail init | network devices (NDIS 28h, 480h and up) that are not there; networking is out of scope |
| `MSANALOG`, `MSGAME` | refuse `Sys_Dynamic_Device_Init` | joystick minidrivers, loaded through VJOYD for a device; nothing missing in the log |
| `PCI` | refuses `Sys_Dynamic_Device_Init` | nothing missing in the log; the kernel enumerates PCI itself |
| `VFD` | fails init | VFBACKUP (36h), a device of the `VMM32.VXD` bundle |
| `VFAT` | hangs | PAGESWAP (07h) and PERF (48h), devices of the bundle; IFSMgr service 51h; `_GetVMPgCount` |

## SYSTEM\IOSUBSYS (`--iosubsys`)

| Result | Drivers |
|---|---|
| register and stay | `APIX`, `DISKTSD`, `ESDI_506.PDR` (takes QEMU's CD-ROM), `SMARTVSD` |
| register, unload at boot complete (no device of theirs) | `ATAPCHNG`, `CDTSD`, `CDVSD`, `DISKVSD`, `NECATAPI`, `OLDCDHLP`, `RMMBADRM`, `RMMFLRM`, `SCSI1HLP`, `TORISAN3`, `VOLTRACK` |
| fail init | `CDFS` (after VCDFSD's service 1, see [PLAN.md](PLAN.md)) |
| not loaded | `HSFLOP.PDR`, `RMM.PDR`, `SCSIPORT.PDR`: our IOS loads `*.VXD` there and `ESDI_506.PDR` for the IDE controller node only |

`APIX` asks for device 33FCh (`not available`) and still registers.

## Missing services seen

| Service | Asked by |
|---|---|
| `_Allocate_Global_V86_Data_Area` (VMM A8h): 4096 bytes asked, the loader keeps a 1 KiB pool (`loader/w98rw.asm` `v86_pool`) | `NDIS2SUP`, `VRTWD.386` |
| `_Register_Win32_Services` (VMM 129h) | `VCOMM` (it runs anyway) |
| `Hook_Device_PM_API` (VMM 92h) | `MSMOUSE` (runs) |
| `Call_When_Idle` (VMM 3Ah) | `VPOWERD` (runs) |
| `_GetVMPgCount` (VMM 5Ch) | `VFAT` |
| VXDLDR 0Bh, 0Ch (PE loader) | `NDIS`, `VMCPD` (both run), `WDMMDMLD` |
| CONFIGMG 32h | `NDIS` (runs) |
| IFSMgr 51h | `VFAT` |
| VCD (0Eh), service 0 | `VCOMM` (runs) |
| devices not present: VCOMM 2Bh (when not loaded first), NDIS 28h, VFBACKUP 36h, PAGESWAP 07h, PERF 48h, 33FCh, network 480h, 488h, 493h, 496h, 497h | see the tables |

The kernel has 224 of the 446 VMM services of Windows 98
(`kernel/vmmsvc.h` names them; the rest log `is not implemented`).
