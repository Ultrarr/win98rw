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
The kernel has gained devices since the last full run: a VxD named in the
tables below may be [built in](structure/kernel.md) now (`VMCPD`, `VPOWERD`,
`PCI`, `DDRAW`, `DSOUND`).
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
| `PCI` | refuses `Sys_Dynamic_Device_Init` | nothing missing in the log; the kernel enumerates PCI itself and has had its own PCI device (43h) since |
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
| VXDLDR 0Bh, 0Ch (PE loader) | `NDIS`, `VMCPD` (both run), `WDMMDMLD` |
| VCD (0Eh), service 0 | `VCOMM` (runs) |
| devices not present: VCOMM 2Bh (when not loaded first), NDIS 28h, VFBACKUP 36h, 33FCh, network 480h, 488h, 493h, 496h, 497h | see the tables |

## VMM service coverage

On 2026-12-23 [drvsurvey.py](../tools/drvsurvey.py) counts handlers for
275 of the 446 numbers in [vmmsvc.h](../kernel/vmmsvc.h). Reproduce
the count from the repository root with
`python3 -c "from tools.drvsurvey import our_vxd_services; print(len(our_vxd_services()[1]))"`.
The [registration scan](DRIVERPACK-SURVEY.md#what-is-read) excludes
`*unimpl*` handlers. A registered service may implement only part of
the behaviour a driver needs. The load results above are separate tests.

### The other 171 numbers

No sound or display driver of the [driver packs](DRIVERPACK-SURVEY.md)
asks for any of them. Who uses them is judged from the DDK's description
of each service, the tables above and the driver pack survey, not from
runs. The kernel logs the name at the first call.

They may be needed (106):

| Group | Numbers | Who |
|---|---|---|
| Older ways in for programs | 91h `Hook_Device_V86_API`, 92h `Hook_Device_PM_API` | `MSMOUSE.VXD` hooks its PM API and runs without. DOS mouse and vendor VxDs that offer an API to a program; the DDB's API entries work. Small; the first to do when a driver asks |
| Event and priority helpers | 19h `Call_When_VM_Ints_Enabled`, 24h `Call_When_Not_Critical`, 2Ah `Call_When_Task_Switched`, 112h `Cancel_Call_When_Thread_Switched`, 12Ah `Cancel_Call_When_Not_Critical`, 12Ch `Cancel_Call_When_Task_Switched`, 160h `Time_Slice_Sys_VM_Idle`, 162h `Boost_With_Decay`, 178h `Boost_Thread_With_VM`, 184h `Time_Slice_Wake_Sys_VM`, 1BCh `_Set_Global_Time_Out_Ex` | Windows 3.1 VxDs and disk or network ones. The event services that drivers of the packs use are there |
| Nested execution and locked stacks | 89h `Set_V86_Exec_Mode`, 8Ah `Set_PM_Exec_Mode`, 8Bh `Begin_Use_Locked_PM_Stack`, 8Ch `End_Use_Locked_PM_Stack`, 154h `Exec_PM_Int`, 186h `Begin_Non_Serial_Nest_V86_Exec`, 187h `Get_Nest_Exec_Status`, 18Ch `_Call_On_My_Stack`, 193h `_Call_On_My_Not_Flat_Stack` | VxDs that call 16-bit protected-mode code by themselves. `_Call_On_My_Stack`: one network driver of the packs, the only number any file of them still asks for |
| Text and numbers | ACh `Convert_Decimal_String`, AEh `Convert_Fixed_Point_String`, B0h `Convert_Hex_String`, B2h `Convert_Boolean_String`, D1h `Test_DBCS_Lead_Byte`, 198h `_Vsprintfw` | Windows 3.1 VxDs reading SYSTEM.INI by hand; the `Get_Profile_*` services do the conversions here |
| Threads in ring 0 | F2h `_GetLastUpdatedThreadExecTime`, FBh `Schedule_Thread_Event`, FCh `Cancel_Thread_Event`, 105h `VMMCreateThread`, 106h `_GetThreadExecTime`, 107h `VMMTerminateThread`, 10Ch `Validate_Thread_Handle`, 10Eh `Test_Initial_Thread_Handle`, 114h `Adjust_Thread_Exec_Priority`, 143h `Call_Priority_Thread_Event`, 145h `Get_Crit_Status_Thread`, 163h `Set_Inversion_Pri`, 164h `Reset_Inversion_Pri`, 165h `Release_Inversion_Pri`, 168h `Set_Thread_Static_Boost`, 169h `Set_VM_Static_Boost`, 16Ah `Release_Inversion_Pri_ID`, 16Bh `Attach_Thread_To_Group`, 16Ch `Detach_Thread_From_Group`, 16Dh `Set_Group_Static_Boost`, 170h `Cleanup_Thread_State`, 1A3h `Set_Preemptable_Count`, 1B4h `VMMCreateThreadEx`, 1B6h `Set_Thread_Win32_Pri_NoYield`, 1BDh `Query_Thread_Priority` | NDIS protocols, VREDIR, VSERVER, disk tools with a worker thread. A driver of a sound or display card has not asked for one. Needs a scheduler for ring-0 threads: a piece of work of its own |
| Pages of V86 memory | 5Fh `_TestGlobalV86Mem`, 62h `_LinMapIntoV86`, 65h `_SetResetV86Pageable`, 66h `_GetV86PageableArray`, 6Bh `_GetFirstV86Page`, 6Dh `_GetAppFlatDSAlias`, 7Dh `_MMGR_Toggle_HMA`, A6h `_AddInstanceItem`, BCh `GetSet_HMA_Info`, D4h `_SetLastV86Page`, D5h `_GetLastV86Page`, DDh `Set_Physical_HMA_Alias`, DEh `_GetGlblRng0V86IntBase`, DFh `_Add_Global_V86_Data_Area`, E8h `Locate_Byte_In_ROM`, EDh `Enable_Touch_1st_Meg`, EEh `Disable_Touch_1st_Meg`, 139h `_GetInstanceInfo`, 141h `Get_Instanced_V86_Int_Vector`, 18Dh `Get_Inst_V86_Int_Vec_Base` | EMS and HMA managers (`V86MMGR`, `EMM386`), instance data of DOS TSRs. The kernel does both itself |
| Pagers and caches | 5Bh `_GetSysPageCount`, 68h `_PageOutDirtyPages`, 70h `_GetSetPageOutCount`, 120h `_PagerRegister`, 121h `_PagerQuery`, 122h `_PagerDeregister`, 123h `_ContextCreate`, 124h `_ContextDestroy`, 125h `_PageAttach`, 126h `_PageFlush`, 134h `_PageQuery`, 15Fh `MemArb_Reserve_Pages`, 175h `_PageChangePager`, 181h `_AddReclaimableItem`, 182h `_SetReclaimableItem`, 183h `_EnumReclaimableItem`, 192h `_PageOutPages`, 194h `_LinRegionLock`, 195h `_LinRegionUnLock`, 1B5h `_FlushCaches`, 1B7h `_FlushMappedCacheBlock`, 1B8h `_ReleaseMappedCacheBlock`, 1BAh `_MMPreSystemExit`, 1BBh `_MMPageFileShutDown` | `DYNAPAGE`, `PAGESWAP`, `VCACHE`, KERNEL32's memory-mapped files. Swapping, the cache and mapped files are the kernel's and our KERNEL32's own |
| Registry | 171h `_RegRemapPreDefKey`, 177h `_RegQueryMultipleValues` | `_RegQueryMultipleValues`: System Monitor's servers and network setup; `_RegRemapPreDefKey`: user profiles, not here |
| Whole VMs | 21h `End_Crit_And_Suspend`, 2Eh `Nuke_VM`, 2Fh `Crash_Cur_VM`, 31h `Set_Execution_Focus`, F9h `Test_VM_Ints_Enabled`, 13Ch `Begin_V86_Serialization`, 172h `End_V86_Serialization` | SHELL, VDD and VMPOLL when a DOS box is closed or gets the screen. Our shell does it |

Nothing here needs them (65):

| Group | Numbers | Who |
|---|---|---|
| KERNEL32 and VWIN32 of Windows | 87h `Allocate_PM_App_CB_Area`, 88h `Get_Cur_PM_App_CB`, CDh `Get_PM_Int_Type`, CEh `Set_PM_Int_Type`, 129h `_Register_Win32_Services`, 142h `Get_Set_Real_DOS_PSP`, 153h `_CallRing3`, 15Ch `Register_PEF_Provider`, 17Fh `Force_Mutexes_Free`, 180h `Restore_Forced_Mutexes`, 196h `_AttemptingSomethingDangerous`, 1ABh `_Get_CPUID_Flags` | Parts of Microsoft's own KERNEL32, VWIN32 and DOSMGR talk to the VMM with them. Ours do not. `VCOMM` runs without `_Register_Win32_Services` |
| Free physical pages | 75h `MMGR_SetNULPageAddr`, D2h `_AddFreePhysPage`, D3h `_PageResetHandlePAddr`, D6h `_MapFreePhysReg`, D7h `_UnmapFreePhysReg`, D8h `_XchgFreePhysReg`, D9h `_SetFreePhysRegCalBk` | EMM386's and `V86MMGR`'s backfill |
| Debugger and debug build | C5h `Debug_Convert_Hex_Binary`, C6h `Debug_Convert_Hex_Decimal`, C8h `Validate_Client_Ptr`, C9h `Test_Reenter`, CAh `Queue_Debug_String`, CBh `Log_Proc_Call`, CCh `Debug_Test_Cur_VM`, DAh `Get_Next_Arena`, DBh `Get_Name_Of_Ugly_TSR`, DCh `Get_Debug_Options`, E0h `GetSetDetailedVMError`, E1h `Is_Debug_Chr`, E3h `Out_Mono_Chr`, E5h `Set_Mono_Cur_Pos`, E6h `Get_Mono_Cur_Pos`, E7h `Get_Mono_Chr`, 10Fh `Debug_Test_Valid_Thread_Handle`, 110h `Debug_Test_Cur_Thread`, 190h `Log_Fault_Call_Out` | WDEB386 and the debug VMM; left out by decision |
| Loading the VMM itself | BAh `GetDOSVectors`, BDh `Set_System_Exit_Code`, C0h `Update_System_Clock`, EBh `Set_Delete_On_Exit_File`, F6h `VMMAddImportModuleName`, F7h `VMM_Add_DDB`, F8h `VMM_Remove_DDB`, 17Ah `Set_Boot_Flags`, 185h `VMM_Replace_Global_Environment`, 18Bh `EnableDisable_Boot_Log`, 191h `_AtEventTime`, 199h `Load_FS_Service`, 19Ah `Assert_FS_Service` | WIN.COM, `VXDLDR`, `VTD`, the boot menu, file system hooks at the exit. The kernel's loader and clock are its own |
| NT names | 19Bh `ObsoleteRtlUnwind`, 19Ch `ObsoleteRtlRaiseException`, 19Dh `ObsoleteRtlRaiseStatus`, 19Eh `ObsoleteKeGetCurrentIrql`, 19Fh `ObsoleteKfRaiseIrql`, 1A0h `ObsoleteKfLowerIrql`, 1A4h `ObsoleteKeInitializeDpc`, 1A5h `ObsoleteKeInsertQueueDpc`, 1A6h `ObsoleteKeRemoveQueueDpc`, 1ACh `KeCheckDivideByZeroTrap`, 1B3h `KfRaiseIrqlToDpcLevel` | `NTKERN.VXD`'s; most are named Obsolete. WDM drivers get the real ones from our `NTOSKRNL.EXE` and `HAL.DLL` |
| Reentrancy of Windows 3.0 | 7h `Begin_Reentrant_Execution`, 8h `End_Reentrant_Execution`, F0h `Remove_Exception_Handler` | VxDs of the 3.x time. `Install_Exception_Handler` does nothing here, so there is nothing to remove |

Nothing in the first table is planned on its own. A group is worth doing
when a driver that stops for want of it is at hand to try it with.

## Selectors 28h and 30h

Windows 98 runs VxDs with flat code at selector 28h and data at 30h;
our kernel uses 08h and 10h, has its TSS at 28h and its LDT descriptor at
30h. A VxD with 9x's numbers written into it would fault on ours at the
first load of one (vector 13, or 11, error code 28h or 30h).

On 23 December 2026 every VxD of the Windows 98 SE install and of the
driver pack (BASE `40ba878`, EXTRA `71694ea`), 302 different files, was
started alone with this script (`-cpu pentium3 -m 64`, `LOGS=`): 300 got
as far as their DDB, 295 finished the test boot, 7 stopped the kernel
without their hardware or their other half (`g200.vxd`, `g400.vxd`,
`g550.vxd`, `ASP4_CTL.vxd`, `Ctsyn.vxd`, `fmjoyp.vxd`, `VRTWD.386`),
none of them with these error codes. The pack drivers that run
with their hardware in 86Box ([drivers.md](testing/drivers.md#pack-drivers-in-86box))
show no such fault either. A path that only runs with some card or
program can still hide one; the log would show the error code.
