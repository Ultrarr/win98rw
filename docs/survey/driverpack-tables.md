# Driver pack compatibility survey

Pack: win98-driver-lib-base 40ba878 + win98-driver-lib-extra 71694ea (scripts/driverpack.list), all classes. Static: import tables and VxD dynamic links only (tools/drvsurvey.py).

## Files

Only the files a Windows 98 INF of their folder installs are judged below; the others (setup programs, tools, drivers for NT) are counted here and left out.

| Kind | Files in the pack | Installed by a Windows 98 INF | Of those, everything they import is there |
|---|---|---|---|
| VxD (LE) | 309 | 300 | 44 |
| 16-bit (NE: .DRV, .DLL) | 312 | 233 | 21 |
| Win32 (PE: .DLL, .EXE, .CPL) | 549 | 483 | 295 |
| kernel mode (PE: .SYS, .MPD) | 134 | 123 | 5 |
| Microsoft files, not examined | 49 | - | - |

## By class

| Class | Driver folders | Folders with every file complete | Files complete |
|---|---|---|---|
| GFX | 41 | 0 | 251 of 582 |
| HDC | 35 | 0 | 7 of 87 |
| MBD | 1 | 0 | 2 of 4 |
| NIC | 43 | 0 | 3 of 71 |
| SND | 41 | 2 | 102 of 395 |

## VxD devices that are not there at all

| Missing | Files that need it |
|---|---|
| SHELL 0017h | 103 |
| VWIN32 002Ah | 46 |
| VTD 0005h | 45 |
| DSOUND (DirectSound VxD) 357Eh | 41 |
| IFSMGR 0040h | 31 |
| VKD 000Dh | 20 |
| DDRAW (DirectDraw VxD) 004Ah | 17 |
| APM 0026h | 17 |
| VMCPD 0011h | 14 |
| PERF 0048h | 14 |
| NTKERN 004Bh | 10 |
| unknown 3AB7h | 7 |
| VCOMM 002Bh | 7 |
| VMD 000Ch | 4 |
| PCCARD 097Ch | 3 |
| unknown 3DF6h | 3 |
| VCD 000Eh | 3 |
| PCI 0043h | 2 |
| unknown 0078h | 2 |
| unknown 3C15h | 1 |
| DWCFGMG 0034h | 1 |
| PAGESWAP 0007h | 1 |

## VxD services of our devices that are missing

| Missing | Files that need it |
|---|---|
| VMM._LinPageLock | 101 |
| VMM._LinPageUnLock | 81 |
| VMM.Remove_IO_Handler | 77 |
| VMM._PageReserve | 59 |
| VMM._CopyPageTable | 58 |
| CONFIGMG._CONFIGMG_Call_Enumerator_Function | 58 |
| VMM.Simulate_IO | 58 |
| VMM._PageCommitPhys | 56 |
| VMM.Schedule_Global_Event | 52 |
| VMM.Set_Global_Time_Out | 49 |
| VMM.Cancel_Time_Out | 48 |
| VMM._SelectorMapFlat | 47 |
| VMM.Call_Priority_VM_Event | 42 |
| VMM._Debug_Printf_Service | 35 |
| VMM._GARTReserve | 35 |
| VMM._GARTCommit | 35 |
| VMM._GARTFree | 33 |
| VMM.Time_Slice_Sleep | 31 |
| VMM.Open_Boot_Log | 31 |
| VMM.Write_Boot_Log | 31 |
| VMM.Close_Boot_Log | 31 |
| VMM.Directed_Sys_Control | 31 |
| VMM._GARTUnCommit | 28 |
| VMM._Deallocate_Device_CB_Area | 28 |
| VMM._PageDecommit | 26 |
| VMM._GetDemandPageInfo | 23 |
| VMM.Schedule_VM_Event | 23 |
| CONFIGMG._CONFIGMG_Reenumerate_DevNode | 21 |
| VMM.Call_Restricted_Event | 18 |
| VMM._PageReAllocate | 17 |
| VMM._GARTMemAttributes | 15 |
| VMM.Set_Async_Time_Out | 15 |
| VMM._GetRegistryPath | 14 |
| VMM.Simulate_VM_IO | 13 |
| VMM._lstrcmpi | 13 |
| VMM.Cancel_Global_Event | 12 |
| VMM._Debug_Flags_Service | 12 |
| VMM._PageLock | 12 |
| CONFIGMG._CONFIGMG_Remove_SubTree | 12 |
| VMM.Set_VM_Time_Out | 12 |
| VMM._PageCommit | 11 |
| VMM._PageCommitContig | 11 |
| VMM._lmemcpy | 11 |
| VMM.Call_When_VM_Returns | 11 |
| VMM._PageCheckLinRange | 11 |
| VMM.Call_VM_Event | 10 |
| VMM._Trace_Out_Service | 10 |
| VMM.Call_Global_Event | 10 |
| CONFIGMG._CONFIGMG_Reset_Children_Marks | 10 |
| CONFIGMG._CONFIGMG_Remove_Unmarked_Children | 10 |
| VMM.Cancel_Priority_VM_Event | 9 |
| VMM._ModifyPageBits | 9 |
| CONFIGMG._CONFIGMG_Disable_DevNode | 9 |
| VMM._PageUnLock | 9 |
| VMM._PageModifyPermissions | 8 |
| VMM._PhysIntoV86 | 8 |
| VMM._PageGetAllocInfo | 8 |
| VMM.In_Debug_Chr | 8 |
| VMM.Unhook_V86_Int_Chain | 8 |
| VMM._Assert_Range | 8 |
| ... 88 more | |

## 16-bit imports missing from W16HOST

| Missing | Files that need it |
|---|---|
| KERNEL.5 (LocalAlloc) | 127 |
| KERNEL.7 (LocalFree) | 127 |
| KERNEL.6 (LocalReAlloc) | 116 |
| KERNEL.10 (LocalSize) | 113 |
| USER.255 (DefDriverProc) | 105 |
| MMSYSTEM.31 (DriverCallback) | 98 |
| KERNEL.353 (lstrcpyn) | 58 |
| DIBENG.12 (DIB_ScanLR) | 45 |
| DIBENG.15 (DIB_GetCharWidth) | 45 |
| DIBENG.30 (DIB_BitmapBits) | 44 |
| DIBENG.401 (DIB_DibBltExt) | 43 |
| MMSYSTEM.216 (midiOutMessage) | 42 |
| USER.101 (SendDlgItemMessage) | 35 |
| USER.135 (GetWindowLong) | 29 |
| MMSYSTEM.1210 (mmioOpen) | 26 |
| MMSYSTEM.1211 (mmioClose) | 26 |
| MMSYSTEM.1212 (mmioRead) | 26 |
| MMSYSTEM.1223 (mmioDescend) | 26 |
| USER.88 (EndDialog) | 25 |
| KERNEL.74 (OpenFile) | 24 |
| KERNEL.112 (GlobalUnWire) | 23 |
| MMSYSTEM.313 (midiInMessage) | 23 |
| USER.92 (SetDlgItemText) | 22 |
| USER.91 (GetDlgItem) | 22 |
| KERNEL.107 (SetErrorMode) | 21 |
| KERNEL.84 (_llseek) | 21 |
| KERNEL.111 (GlobalWire) | 20 |
| KERNEL.82 (_lread) | 19 |
| USER.32 (GetWindowRect) | 19 |
| KERNEL.86 (_lwrite) | 18 |
| USER.171 (WinHelp) | 18 |
| USER.111 (SendMessage) | 17 |
| KERNEL.8 (LocalLock) | 17 |
| DIBENG.11 (DIB_StrBlt) | 16 |
| SETUPX.304 (DiGetClassDevs) | 16 |
| USER.430 (lstrcmp) | 15 |
| KERNEL.9 (LocalUnlock) | 14 |
| USER.179 (GetSystemMetrics) | 14 |
| KERNEL.631 (C16ThkSL01) | 13 |
| USER.97 (CheckDlgButton) | 12 |
| USER.37 (SetWindowText) | 12 |
| USER.87 (DialogBox) | 12 |
| KERNEL.30 (WaitEvent) | 12 |
| USER.5 (InitApp) | 12 |
| KERNEL.51 (MakeProcInstance) | 11 |
| USER.239 (DialogBoxParam) | 11 |
| MMSYSTEM.602 (timeSetEvent) | 11 |
| MMSYSTEM.603 (timeKillEvent) | 11 |
| KERNEL.334 (IsBadReadPtr) | 9 |
| USER.7 (ExitWindows) | 9 |
| GDI.69 (DeleteObject) | 9 |
| KERNEL.52 (FreeProcInstance) | 9 |
| SETUPX.308 (DiCallClassInstaller) | 9 |
| USER.94 (SetDlgItemInt) | 9 |
| KERNEL.83 (_lcreat) | 9 |
| KERNEL.133 (GetExePtr) | 8 |
| KERNEL.518 (_CallProcEx32W) | 8 |
| GDI.45 (SelectObject) | 7 |
| USER.98 (IsDlgButtonChecked) | 7 |
| USER.133 (GetWindowWord) | 7 |
| ... 237 more | |

## Win32 imports missing from our DLLs

| Missing | Files that need it |
|---|---|
| DDRAW.DLL!DDHAL32_VidMemAlloc | 33 |
| DDRAW.DLL!DDHAL32_VidMemFree | 33 |
| KERNEL32.DLL!FatalAppExitA | 28 |
| KERNEL32.DLL!MapSLFix | 26 |
| GDI32.DLL!SetDeviceGammaRamp | 19 |
| KERNEL32.DLL!CreateToolhelp32Snapshot | 19 |
| KERNEL32.DLL!Process32First | 16 |
| KERNEL32.DLL!Process32Next | 16 |
| USER32.DLL!ExcludeUpdateRgn | 15 |
| KERNEL32.DLL!K32Thk1632Epilog | 12 |
| KERNEL32.DLL!K32Thk1632Prolog | 12 |
| KERNEL32.DLL!UnMapSLFixArray | 10 |
| GDI32.DLL!GetDeviceGammaRamp | 10 |
| USER32.DLL!BroadcastSystemMessage | 9 |
| KERNEL32.DLL!LoadLibraryW | 9 |
| KERNEL32.DLL!GetThreadSelectorEntry | 8 |
| KERNEL32.DLL!Module32First | 7 |
| KERNEL32.DLL!Module32Next | 7 |
| SETUPAPI.DLL!SetupDiGetDeviceInstanceIdA | 7 |
| SETUPAPI.DLL!SetupDiCallClassInstaller | 7 |
| OLE32.DLL!CoRegisterMessageFilter | 7 |
| OLE32.DLL!CreateILockBytesOnHGlobal | 7 |
| OLEAUT32.DLL!185 | 7 |
| GDI32.DLL!GetGlyphOutlineA | 6 |
| GDI32.DLL!GetRasterizerCaps | 6 |
| SETUPAPI.DLL!SetupDiGetClassInstallParamsA | 6 |
| SETUPAPI.DLL!SetupDiLoadClassIcon | 6 |
| SETUPAPI.DLL!SetupDiSetClassInstallParamsA | 6 |
| DDRAW.DLL!HeapVidMemAllocAligned | 6 |
| DDRAW.DLL!VidMemFree | 6 |
| OLEAUT32.DLL!411 | 5 |
| OLE32.DLL!CreateDataAdviseHolder | 5 |
| OLE32.DLL!CreateOleAdviseHolder | 5 |
| OLEAUT32.DLL!201 | 5 |
| OLEAUT32.DLL!202 | 5 |
| GDI32.DLL!CopyEnhMetaFileA | 5 |
| KERNEL32.DLL!OpenVxDHandle | 4 |
| OLE32.DLL!OleRegGetUserType | 4 |
| SETUPAPI.DLL!SetupCloseInfFile | 4 |
| SETUPAPI.DLL!SetupOpenInfFileA | 4 |
| SETUPAPI.DLL!SetupFindFirstLineA | 4 |
| SETUPAPI.DLL!SetupFindNextLine | 4 |
| GDI32.DLL!GetRandomRgn | 4 |
| ADVAPI32.DLL!InitiateSystemShutdownA | 4 |
| ADVAPI32.DLL!LockServiceDatabase | 3 |
| ADVAPI32.DLL!UnlockServiceDatabase | 3 |
| KERNEL32.DLL!GetPrivateProfileStringW | 3 |
| USER32.DLL!CharUpperW | 3 |
| USER32.DLL!wsprintfW | 3 |
| ADVAPI32.DLL!AccessCheck | 3 |
| ADVAPI32.DLL!ImpersonateSelf | 3 |
| SETUPAPI.DLL!SetupGetLineTextA | 3 |
| SETUPAPI.DLL!SetupGetStringFieldA | 3 |
| MSVCRT.DLL!_beginthread | 3 |
| OLEAUT32.DLL!184 | 3 |
| USER32.DLL!GetClipboardFormatNameA | 3 |
| GDI32.DLL!SwapBuffers | 2 |
| KERNEL32.DLL!RtlZeroMemory | 2 |
| KERNEL32.DLL!RtlMoveMemory | 2 |
| GDI32.DLL!ModifyWorldTransform | 2 |
| ... 79 more | |

## Kernel-mode imports missing (NTOSKRNL, HAL, PortCls, KS, DRMK)

| Missing | Files that need it |
|---|---|
| NTOSKRNL.EXE!wcscspn | 6 |
| NTOSKRNL.EXE!IoIsOperationSynchronous | 4 |
| NTOSKRNL.EXE!IoRegisterFsRegistrationChange | 4 |
| NTOSKRNL.EXE!ZwCreateFile | 4 |
| NTOSKRNL.EXE!ZwDeviceIoControlFile | 4 |
| NTOSKRNL.EXE!ZwMapViewOfSection | 3 |
| NTOSKRNL.EXE!ZwOpenSection | 3 |
| NTOSKRNL.EXE!ZwUnmapViewOfSection | 3 |
| NTOSKRNL.EXE!_purecall | 1 |
| NTOSKRNL.EXE!ZwPowerInformation | 1 |

## Modules that are not there

| Missing | Files that need it |
|---|---|
| NDIS.SYS | 53 |
| SCSIPORT.SYS | 35 |
| COMMCTRL | 26 |
| STREAM.SYS | 18 |
| MFC42.DLL | 10 |
| OLEPRO32.DLL | 10 |
| NETDI | 7 |
| OLEDLG.DLL | 7 |
| OLE2NLS | 5 |
| WININET.DLL | 5 |
| DCIMAN32.DLL | 4 |
| DXAPI.SYS | 4 |
| USBD.SYS | 4 |
| SHELL | 4 |
| VER | 4 |
| OPENGL32.DLL | 2 |
| COMMDLG | 2 |
| SHLWAPI.DLL | 2 |
| PCI.DLL | 2 |
| DCIMAN | 1 |
| KEYBOARD | 1 |
| WMILIB.SYS | 1 |
| NETDTECT.DLL | 1 |
| LZEXPAND | 1 |
| LZ32.DLL | 1 |
| MSIMG32.DLL | 1 |
| GLU32.DLL | 1 |
| POWRPROF.DLL | 1 |
| FXSRV.DLL | 1 |

## INF install-section directives

| Directive | INFs | DRVINST |
|---|---|---|
| ADDREG | 223 | handled |
| COPYFILES | 183 | handled |
| DELREG | 76 | handled |
| UPDATEINIS | 59 | handled |
| DELFILES | 41 | handled |
| LOGCONFIG | 35 | not needed |
| DRIVERVER | 24 | not needed |
| INCLUDE | 16 | ignored |
| UPDATEAUTOBAT | 13 | ignored |
| NEEDS | 12 | ignored |
| [SERVICES section] | 12 | ignored |
| [HW section] | 10 | ignored |
| BUSTYPE | 6 | ignored |
| CHARACTERISTICS | 5 | ignored |
| ALSOINSTALL | 5 | ignored |
| UNINSTALLFILES | 4 | ignored |
| CLEANFILES | 4 | ignored |
| UNINSTALLREG | 4 | ignored |
| CLEANREG | 4 | ignored |
| UPDATECFGSYS | 4 | ignored |
| DEVICEID | 4 | ignored |
| UPDATEINIFIELDS | 4 | ignored |
| UNINSTALLUPDATEINIS | 3 | ignored |
| MAXINSTANCE | 1 | ignored |
| UPDATEINIT | 1 | ignored |

## By driver folder

| Folder | Files | Complete | Most needed missing |
|---|---|---|---|
| base\[GFX]_3dfx_voodoo_1_(pyrogx_patched) | 14 | 9 | GDI32.DLL!GetGlyphOutlineA, GDI32.DLL!GetRasterizerCaps, KERNEL32.DLL!GetThreadSelectorEntry, VKD 000Dh (device) |
| base\[GFX]_3dfx_voodoo_2_(pyrogx_patched) | 15 | 11 | KERNEL.631, DDRAW.DLL!DDHAL32_VidMemAlloc, DDRAW.DLL!DDHAL32_VidMemFree, KERNEL32.DLL!K32Thk1632Epilog |
| base\[GFX]_3dfx_voodoo_3 | 10 | 5 | CONFIGMG._CONFIGMG_Call_Enumerator_Function, DIBENG.11, DIBENG.12, DIBENG.15 |
| base\[GFX]_3dlabs_permedia | 9 | 3 | DCIMAN32.DLL (module), CONFIGMG._CONFIGMG_Call_Enumerator_Function, SHELL 0017h (device), VMM._Debug_Flags_Service |
| base\[GFX]_3dlabs_permedia2 | 11 | 4 | DCIMAN32.DLL (module), CONFIGMG._CONFIGMG_Call_Enumerator_Function, GDI.38, KERNEL.10 |
| base\[GFX]_ati_rage+xl+aiw+pro+lt | 47 | 19 | STREAM.SYS (module), KERNEL.353, DDRAW.DLL!DDHAL32_VidMemAlloc, DDRAW.DLL!DDHAL32_VidMemFree |
| base\[GFX]_cirrus_logic_546x | 15 | 7 | KERNEL.10, KERNEL.107, KERNEL.5, KERNEL.6 |
| base\[GFX]_intel_740 | 14 | 7 | CONFIGMG._CONFIGMG_Call_Enumerator_Function, CONFIGMG._CONFIGMG_Call_At_Appy_Time, DDRAW (DirectDraw VxD) 004Ah (device), SHELL 0017h (device) |
| base\[GFX]_mediagx | 8 | 6 | DIBENG.11, DIBENG.12, DIBENG.15, DIBENG.30 |
| base\[GFX]_qemu | 2 | 0 | DIBENG.11, DIBENG.12, DIBENG.15, DIBENG.30 |
| base\[GFX]_rendition_verite_1000 | 8 | 6 | VMM.Call_When_VM_Returns, VMM.Resume_VM, VMM.Suspend_VM, VMM._CopyPageTable |
| base\[GFX]_rendition_verite_2200 | 11 | 3 | KERNEL32.DLL!MapSLFix, VMM._CopyPageTable, VMM._LinPageLock, VMM._LinPageUnLock |
| base\[GFX]_s3_savage2000 | 10 | 5 | DDRAW.DLL!DDHAL32_VidMemAlloc, DDRAW.DLL!DDHAL32_VidMemFree, GDI32.DLL!GetDeviceGammaRamp, GDI32.DLL!SetDeviceGammaRamp |
| base\[GFX]_s3_savage3d | 12 | 5 | DDRAW.DLL!DDHAL32_VidMemAlloc, DDRAW.DLL!DDHAL32_VidMemFree, DDRAW (DirectDraw VxD) 004Ah (device), SHELL 0017h (device) |
| base\[GFX]_s3_savage4 | 12 | 7 | DDRAW.DLL!DDHAL32_VidMemAlloc, DDRAW.DLL!DDHAL32_VidMemFree, CONFIGMG._CONFIGMG_Call_Enumerator_Function, DDRAW (DirectDraw VxD) 004Ah (device) |
| base\[GFX]_s3_trio3d_2x | 11 | 6 | VMM._CopyPageTable, IFSMGR 0040h (device), VMM.Clear_Mono_Screen, VMM.Map_Lin_To_VM_Addr |
| base\[GFX]_siliconmotion_sm712 | 3 | 0 | DDRAW.DLL!DDHAL32_VidMemAlloc, DDRAW.DLL!DDHAL32_VidMemFree, KERNEL32.DLL!CreateToolhelp32Snapshot, KERNEL32.DLL!MapSLFix |
| base\[GFX]_sis_559x | 5 | 1 | KERNEL.353, TOOLHELP.72, KERNEL32.DLL!MapSLFix, DIBENG.11 |
| base\[GFX]_sis_6326 | 5 | 1 | KERNEL.353, TOOLHELP.59, TOOLHELP.60, TOOLHELP.72 |
| base\[GFX]_trident_3dimage_9x50 | 8 | 3 | KERNEL32.DLL!K32Thk1632Epilog, KERNEL32.DLL!K32Thk1632Prolog, KERNEL32.DLL!MapSLFix, KERNEL32.DLL!UnMapSLFixArray |
| base\[GFX]_trident_9320_9440_9660_9470_9783_9388_9753 | 6 | 1 | USER32.DLL!BroadcastSystemMessage, USER32.DLL!SetMessageQueue, DIBENG.12, DIBENG.15 |
| base\[GFX]_trident_9385_9382 | 5 | 1 | USER32.DLL!BroadcastSystemMessage, USER32.DLL!SetMessageQueue, KERNEL32.DLL!K32Thk1632Epilog, KERNEL32.DLL!K32Thk1632Prolog |
| base\[GFX]_xgi_volari_x7_x9s | 5 | 2 | MFC42.DLL (module), DIBENG.12, DIBENG.15, DIBENG.30 |
| base\[HDC]_3ware_escalade_6000 | 2 | 0 | SCSIPORT.SYS (module), VMM.Cancel_Time_Out, VMM.Set_Global_Time_Out, VMM._CopyPageTable |
| base\[HDC]_3ware_escalade_7000 | 2 | 0 | SCSIPORT.SYS (module), VMM.Cancel_Time_Out, VMM.Set_Global_Time_Out, VMM._CopyPageTable |
| base\[HDC]_Initio_inic_162x | 1 | 0 | SCSIPORT.SYS (module) |
| base\[HDC]_adaptec_ash1205 | 3 | 0 | NTOSKRNL.EXE!wcscspn, SCSIPORT.SYS (module), KERNEL32.DLL!LoadLibraryW, SETUPAPI.DLL!SetupDiGetClassInstallParamsA |
| base\[HDC]_adaptec_xx160 | 1 | 0 | SCSIPORT.SYS (module) |
| base\[HDC]_cmd_64x | 3 | 0 | COMMCTRL (module), KERNEL.5, KERNEL.7, USER.111 |
| base\[HDC]_highpoint_hpt_302_370_372 | 3 | 1 | SCSIPORT.SYS (module), VMM._LinPageLock, VMM._LinPageUnLock |
| base\[HDC]_highpoint_hpt_374 | 3 | 1 | SCSIPORT.SYS (module), SHELL 0017h (device), VMM._BlockOnID, VMM._LinPageLock |
| base\[HDC]_initio_inic_9xx | 1 | 0 | SCSIPORT.SYS (module) |
| base\[HDC]_ite_821x_atapi | 2 | 0 | SCSIPORT.SYS (module), CONFIGMG.67 |
| base\[HDC]_ite_821x_raid | 2 | 0 | CONFIGMG.67, SCSIPORT.SYS (module) |
| base\[HDC]_ite_821x_rdc_vortex86 | 2 | 0 | SCSIPORT.SYS (module), CONFIGMG.67 |
| base\[HDC]_jmicron_jmb360 | 2 | 0 | SCSIPORT.SYS (module), CONFIGMG._CONFIGMG_Call_Enumerator_Function |
| base\[HDC]_promise_fasttrak_sata | 4 | 0 | VMM._Debug_Flags_Service, VMM._Debug_Out_Service, VMM._Trace_Out_Service, SETUPAPI.DLL!SetupDiCallClassInstaller |
| base\[HDC]_promise_fasttrak_sata_373 | 4 | 0 | VMM._Debug_Flags_Service, VMM._Debug_Out_Service, VMM._Trace_Out_Service, SETUPAPI.DLL!SetupDiCallClassInstaller |
| base\[HDC]_promise_sata150_tx | 5 | 1 | VMM._lstrcmpi, APM 0026h (device), VMM._lmemcpy, VMM._Debug_Flags_Service |
| base\[HDC]_promise_sataii150 | 5 | 1 | VMM._lstrcmpi, APM 0026h (device), VMM._lmemcpy, VMM._Debug_Flags_Service |
| base\[HDC]_promise_ultra133tx2 | 4 | 1 | VMM._lstrcmpi, APM 0026h (device), VMM._lmemcpy, SCSIPORT.SYS (module) |
| base\[HDC]_qlogic_12160 | 1 | 0 | SCSIPORT.SYS (module) |
| base\[HDC]_qlogic_1280 | 1 | 0 | SCSIPORT.SYS (module) |
| base\[HDC]_rloew_generic_ahci | 1 | 0 | SHELL 0017h (device), VMM.Cancel_Time_Out, VMM.Get_Crit_Status_No_Block, VMM.Set_Async_Time_Out |
| base\[HDC]_silicon_image_sil0680 | 4 | 0 | NTOSKRNL.EXE!wcscspn, SCSIPORT.SYS (module), APM 0026h (device), VWIN32 002Ah (device) |
| base\[HDC]_silicon_image_sil0680_raid | 3 | 0 | NTOSKRNL.EXE!wcscspn, SCSIPORT.SYS (module), APM 0026h (device), VWIN32 002Ah (device) |
| base\[HDC]_silicon_image_sil3x12 | 4 | 0 | SCSIPORT.SYS (module), NTOSKRNL.EXE!IoIsOperationSynchronous, NTOSKRNL.EXE!IoRegisterFsRegistrationChange, NTOSKRNL.EXE!ZwCreateFile |
| base\[HDC]_silicon_image_sil3x12_nonraid | 5 | 1 | SCSIPORT.SYS (module), NTOSKRNL.EXE!IoIsOperationSynchronous, NTOSKRNL.EXE!IoRegisterFsRegistrationChange, NTOSKRNL.EXE!ZwCreateFile |
| base\[HDC]_silicon_image_sil3x14 | 4 | 0 | SCSIPORT.SYS (module), NTOSKRNL.EXE!IoIsOperationSynchronous, NTOSKRNL.EXE!IoRegisterFsRegistrationChange, NTOSKRNL.EXE!ZwCreateFile |
| base\[HDC]_silicon_image_sil3x14_nonraid | 4 | 0 | SCSIPORT.SYS (module), NTOSKRNL.EXE!IoIsOperationSynchronous, NTOSKRNL.EXE!IoRegisterFsRegistrationChange, NTOSKRNL.EXE!ZwCreateFile |
| base\[HDC]_sis_18x_raid | 2 | 0 | APM 0026h (device), VMM._lstrcmpi, SCSIPORT.SYS (module) |
| base\[HDC]_sweetlow_mass_storage | 0 | 0 |  |
| base\[HDC]_sweetlow_nvme | 2 | 1 | SCSIPORT.SYS (module) |
| base\[HDC]_tekram_dc390 | 1 | 0 | SCSIPORT.SYS (module) |
| base\[HDC]_uli_m5289_sata | 2 | 0 | VMM._lstrcmpi, SCSIPORT.SYS (module) |
| base\[HDC]_via_sata_raid | 2 | 0 | APM 0026h (device), IFSMGR 0040h (device), SHELL 0017h (device), VMM._GetDemandPageInfo |
| base\[MBD]_sweetlow_usb2.0 | 4 | 2 | USBD.SYS (module), WMILIB.SYS (module) |
| base\[NIC]_3com_3c90x_3c920 | 7 | 0 | NDIS.SYS (module), KERNEL.74, KERNEL._CALLPROCEX32W, NETDI (module) |
| base\[NIC]_3com_3c940 | 4 | 1 | NDIS.SYS (module) |
| base\[NIC]_accton_en2242 | 1 | 0 | NDIS.SYS (module) |
| base\[NIC]_admtek_981 | 1 | 0 | NDIS.SYS (module) |
| base\[NIC]_admtek_983_985_9511_9513 | 1 | 0 | NDIS.SYS (module) |
| base\[NIC]_asix_ax88140 | 1 | 0 | NDIS.SYS (module) |
| base\[NIC]_asix_ax88172 | 0 | 0 |  |
| base\[NIC]_asix_ax88178 | 1 | 0 | NDIS.SYS (module), USBD.SYS (module) |
| base\[NIC]_broadcom_4401 | 1 | 0 | NDIS.SYS (module) |
| base\[NIC]_broadcom_57xx | 1 | 0 | NDIS.SYS (module) |
| base\[NIC]_compex_rl2000 | 1 | 0 | NDIS.SYS (module) |
| base\[NIC]_davicom_9102 | 5 | 0 | NDIS.SYS (module), NETDTECT.DLL (module), KERNEL.74, NETDI (module) |
| base\[NIC]_dlink_dfe-538tx_530txp | 1 | 0 | NDIS.SYS (module) |
| base\[NIC]_dlink_dfe-580tx | 3 | 0 | NDIS.SYS (module), KERNEL.74, KERNEL.82, KERNEL.86 |
| base\[NIC]_dlink_dfe-650tx | 1 | 0 | NDIS.SYS (module) |
| base\[NIC]_dlink_dfe-670txd | 1 | 0 | NDIS.SYS (module) |
| base\[NIC]_dlink_dfe-690txd | 1 | 0 | NDIS.SYS (module) |
| base\[NIC]_dlink_dge-528t | 1 | 0 | NDIS.SYS (module) |
| base\[NIC]_dlink_dge-530t | 1 | 0 | NDIS.SYS (module), NTOSKRNL.EXE!ZwPowerInformation |
| base\[NIC]_dlink_dl2000 | 3 | 0 | NDIS.SYS (module), KERNEL.74, KERNEL.82, KERNEL.86 |
| base\[NIC]_icplus_ip100 | 1 | 0 | NDIS.SYS (module) |
| base\[NIC]_icplus_ip1000 | 1 | 0 | NDIS.SYS (module) |
| base\[NIC]_intel_e100 | 5 | 1 | NDIS.SYS (module), NETDI (module), SETUPX.304, SETUPX.305 |
| base\[NIC]_intel_pro1000 | 2 | 1 | NDIS.SYS (module) |
| base\[NIC]_liteon_82c16x | 1 | 0 | NDIS.SYS (module) |
| base\[NIC]_macronix_mx987xx | 0 | 0 |  |
| base\[NIC]_marvell_yukon | 1 | 0 | NDIS.SYS (module) |
| base\[NIC]_myson_mtd-8xx | 0 | 0 |  |
| base\[NIC]_natsemi_dp83815x | 1 | 0 | NDIS.SYS (module) |
| base\[NIC]_nvidia_nforce | 2 | 0 | NDIS.SYS (module), ADVAPI32.DLL!AccessCheck, ADVAPI32.DLL!ImpersonateSelf, MSVCRT.DLL!_mbsnbcpy |
| base\[NIC]_rdc_6040 | 1 | 0 | NDIS.SYS (module) |
| base\[NIC]_realtek_8129 | 0 | 0 |  |
| base\[NIC]_realtek_8150 | 1 | 0 | NDIS.SYS (module), USBD.SYS (module) |
| base\[NIC]_realtek_8168 | 1 | 0 | NDIS.SYS (module) |
| base\[NIC]_realtek_8169 | 1 | 0 | NDIS.SYS (module) |
| base\[NIC]_sis_19x | 1 | 0 | NDIS.SYS (module) |
| base\[NIC]_sis_900 | 2 | 0 | NDIS.SYS (module), KERNEL.10, KERNEL.30, KERNEL.353 |
| base\[NIC]_surecom_ne34 | 0 | 0 |  |
| base\[NIC]_uli_lan | 1 | 0 | NDIS.SYS (module) |
| base\[NIC]_via_amazon_10m | 0 | 0 |  |
| base\[NIC]_via_lan | 5 | 0 | NDIS.SYS (module), SETUPX.39, SETUPX.46, SETUPX.47 |
| base\[NIC]_via_velocity_gbit | 7 | 0 | NDIS.SYS (module), SETUPX.39, SETUPX.46, SETUPX.47 |
| base\[NIC]_winbond_w89c940 | 1 | 0 | NDIS.SYS (module) |
| base\[SND]_analog_devices_ad1812 | 2 | 0 | KERNEL.111, KERNEL.112, KERNEL.5, KERNEL.7 |
| base\[SND]_analog_devices_ad1815_ad1816 | 7 | 1 | KERNEL.10, KERNEL.5, KERNEL.6, KERNEL.7 |
| base\[SND]_analog_devices_ad1817 | 3 | 1 | COMMCTRL (module), KERNEL.10, KERNEL.107, KERNEL.353 |
| base\[SND]_avance_als1xx | 4 | 0 | KERNEL.10, KERNEL.5, KERNEL.51, KERNEL.52 |
| base\[SND]_aztech_3328_pci168 | 7 | 1 | KERNEL.10, KERNEL.5, KERNEL.6, KERNEL.7 |
| base\[SND]_cmedia_cm8330 | 8 | 1 | SHELL 0017h (device), USER.255, VMM.Remove_IO_Handler, VMM.Simulate_IO |
| base\[SND]_crystal_cs423x | 8 | 2 | KERNEL.10, KERNEL.5, KERNEL.6, KERNEL.7 |
| base\[SND]_ess_es1938_solo | 7 | 0 | KERNEL.10, KERNEL.353, KERNEL.5, KERNEL.6 |
| base\[SND]_ess_isa_all | 20 | 0 | KERNEL.10, KERNEL.353, KERNEL.5, KERNEL.6 |
| base\[SND]_fortemedia_fm801 | 13 | 5 | KERNEL.5, KERNEL.7, KERNEL.82, KERNEL.83 |
| base\[SND]_gus_pnp | 4 | 1 | USER.255, KERNEL.51, MMSYSTEM.602, MMSYSTEM.603 |
| base\[SND]_mediagx | 4 | 0 | KERNEL.10, KERNEL.5, KERNEL.6, KERNEL.7 |
| base\[SND]_mozart_601 | 5 | 0 | KERNEL.10, KERNEL.5, KERNEL.6, KERNEL.7 |
| base\[SND]_opti_924 | 5 | 0 | KERNEL.10, KERNEL.5, KERNEL.6, KERNEL.7 |
| base\[SND]_opti_929 | 6 | 0 | KERNEL.10, KERNEL.5, KERNEL.6, KERNEL.7 |
| base\[SND]_opti_931 | 6 | 1 | KERNEL.10, KERNEL.5, KERNEL.6, KERNEL.7 |
| base\[SND]_rockwell_riptide_(no_modem) | 17 | 6 | KERNEL.10, KERNEL.5, KERNEL.6, KERNEL.7 |
| base\[SND]_sis_7018 | 5 | 2 | KERNEL.10, KERNEL.353, KERNEL.5, KERNEL.6 |
| base\[SND]_via_686 | 4 | 0 | KERNEL.10, KERNEL.5, KERNEL.6, KERNEL.7 |
| base\[SND]_yamaha_dsxg | 10 | 5 | VMM.Cancel_Time_Out, VMM.Directed_Sys_Control, VMM.Set_Global_Time_Out, CONFIGMG._CONFIGMG_Call_Enumerator_Function |
| base\[SND]_yamaha_opl3sax | 5 | 2 | VMM.Set_Global_Time_Out, KERNEL.111, KERNEL.112, KERNEL.5 |
| base\[SND]_yamaha_sw1000xg | 2 | 0 | SHELL 0017h (device), VMM.Call_Priority_VM_Event, VMM.Cancel_Time_Out, VMM.Schedule_Global_Event |
| extra\[GFX]_3dfx_voodoo_5 | 10 | 5 | CONFIGMG._CONFIGMG_Call_Enumerator_Function, DIBENG.11, DIBENG.12, DIBENG.15 |
| extra\[GFX]_3dfx_voodoo_banshee | 11 | 6 | CONFIGMG._CONFIGMG_Call_Enumerator_Function, DIBENG.11, DIBENG.12, DIBENG.15 |
| extra\[GFX]_3dfx_voodoo_rush | 13 | 8 | GDI32.DLL!GetGlyphOutlineA, GDI32.DLL!GetRasterizerCaps, KERNEL32.DLL!GetThreadSelectorEntry, KERNEL32.DLL!FatalAppExitA |
| extra\[GFX]_3dlabs_wildcat | 12 | 3 | SETUPAPI.DLL!SetupCloseInfFile, SETUPAPI.DLL!SetupFindFirstLineA, SETUPAPI.DLL!SetupFindNextLine, SETUPAPI.DLL!SetupOpenInfFileA |
| extra\[GFX]_ali_artx_1 | 7 | 1 | KERNEL32.DLL!CreateToolhelp32Snapshot, KERNEL32.DLL!Process32First, KERNEL32.DLL!Process32Next, GDI32.DLL!SetDeviceGammaRamp |
| extra\[GFX]_ati_radeon_7-8-9xxx_3.06 | 24 | 4 | KERNEL32.DLL!FatalAppExitA, GDI32.DLL!GetRandomRgn, KERNEL32.DLL!CreateWaitableTimerA, KERNEL32.DLL!SetWaitableTimer |
| extra\[GFX]_ati_rage_128 | 46 | 21 | STREAM.SYS (module), KERNEL.353, SETUPX.304, CONFIGMG._CONFIGMG_Call_Enumerator_Function |
| extra\[GFX]_geforce_7.76 | 34 | 23 | VMM.Time_Slice_Sleep, VWIN32 002Ah (device), GDI32.DLL!SetDeviceGammaRamp, CONFIGMG._CONFIGMG_Call_Enumerator_Function |
| extra\[GFX]_matrox_all | 64 | 25 | VMM.Schedule_Global_Event, VMM._CopyPageTable, VMM._GARTCommit, VMM._GARTFree |
| extra\[GFX]_nvidia_riva128 | 11 | 2 | GDI32.DLL!SetDeviceGammaRamp, KERNEL.10, KERNEL.5, KERNEL.6 |
| extra\[GFX]_powervr_kyro | 33 | 5 | KERNEL32.DLL!FatalAppExitA, ADVAPI32.DLL!InitiateSystemShutdownA, OLEAUT32.DLL!411, WININET.DLL (module) |
| extra\[GFX]_powervr_pcx1_pcx2 | 11 | 10 | VMM.Cancel_Time_Out, VMM.Schedule_Global_Event, VMM.Set_Global_Time_Out, VMM._CopyPageTable |
| extra\[GFX]_s3_unichrome_intel | 12 | 4 | KERNEL32.DLL!LoadLibraryW, USER32.DLL!BroadcastSystemMessage, DDRAW (DirectDraw VxD) 004Ah (device), VMM._CopyPageTable |
| extra\[GFX]_s3_unichrome_k8 | 11 | 6 | USER32.DLL!BroadcastSystemMessage, DDRAW (DirectDraw VxD) 004Ah (device), VMM._CopyPageTable, VMM._Debug_Printf_Service |
| extra\[GFX]_sis_unified_3.57 | 8 | 3 | MFC42.DLL (module), KERNEL.353, TOOLHELP.59, TOOLHELP.60 |
| extra\[GFX]_trident_blade3d_9880 | 19 | 10 | USER32.DLL!BroadcastSystemMessage, VMM.Set_Global_Time_Out, VMM._LinPageLock, VMM._LinPageUnLock |
| extra\[GFX]_vbemp | 2 | 0 | DDRAW (DirectDraw VxD) 004Ah (device), VMM._CopyPageTable, VMM._SelectorMapFlat, DIBENG.12 |
| extra\[GFX]_xgi_volari_reactor | 8 | 3 | MFC42.DLL (module), KERNEL.353, TOOLHELP.59, TOOLHELP.60 |
| extra\[HDC]_mediagx | 0 | 0 |  |
| extra\[HDC]_via_ata_pata | 2 | 0 | SCSIPORT.SYS (module), APM 0026h (device), IFSMGR 0040h (device), SHELL 0017h (device) |
| extra\[SND]_andrew-hoffman_hdaudio | 1 | 1 |  |
| extra\[SND]_aureal_vortex_2 | 34 | 9 | VMM._Debug_Printf_Service, VMM._LinPageLock, VMM._PageCommitPhys, VMM._PageReserve |
| extra\[SND]_aureal_vortex_8810 | 36 | 11 | VMM._LinPageLock, VMM._PageCommitPhys, VMM._PageReserve, IFSMGR 0040h (device) |
| extra\[SND]_aureal_vortex_8820 | 30 | 8 | VMM._Debug_Printf_Service, VMM._LinPageLock, VMM._PageCommitPhys, VMM._PageReserve |
| extra\[SND]_avance_logic_ac97 | 4 | 0 | KERNEL.10, KERNEL.5, KERNEL.6, KERNEL.7 |
| extra\[SND]_avance_logic_als300 | 3 | 1 | COMMCTRL (module), KERNEL.10, KERNEL.112, KERNEL.353 |
| extra\[SND]_avance_logic_als4000 | 4 | 0 | KERNEL.10, KERNEL.5, KERNEL.6, KERNEL.7 |
| extra\[SND]_aztech_waverider_platinum_3d | 14 | 3 | KERNEL.10, KERNEL.5, KERNEL.6, KERNEL.7 |
| extra\[SND]_cmedia_cm8329 | 2 | 0 | COMMCTRL (module), KERNEL.10, KERNEL.107, KERNEL.353 |
| extra\[SND]_cmedia_cm8338 | 12 | 3 | USER.255, KERNEL.10, KERNEL.5, KERNEL.6 |
| extra\[SND]_cmedia_cm8378 | 11 | 5 | KERNEL.10, KERNEL.5, KERNEL.6, KERNEL.7 |
| extra\[SND]_creative_sblive | 15 | 5 | KERNEL.5, KERNEL.7, USER.255, KERNEL.10 |
| extra\[SND]_creative_sbpci128 | 7 | 4 | VMM.Directed_Sys_Control, IFSMGR 0040h (device), VMM.Schedule_Global_Event, COMMCTRL (module) |
| extra\[SND]_crystal_cs4280 | 24 | 8 | VMM._LinPageLock, VMM._LinPageUnLock, VMM.Directed_Sys_Control, VMM.Cancel_Time_Out |
| extra\[SND]_crystal_cs462x | 22 | 6 | VMM._LinPageLock, VMM._LinPageUnLock, VMM.Directed_Sys_Control, VMM.Set_Global_Time_Out |
| extra\[SND]_ensoniq_ES1370 | 10 | 4 | CONFIGMG._CONFIGMG_Call_Enumerator_Function, CONFIGMG._CONFIGMG_Remove_Unmarked_Children, CONFIGMG._CONFIGMG_Reset_Children_Marks, DSOUND (DirectSound VxD) 357Eh (device) |
| extra\[SND]_trident_4dwave | 11 | 5 | VMM._LinPageLock, VMM._LinPageUnLock, CONFIGMG._CONFIGMG_Call_Enumerator_Function, COMMCTRL (module) |
| extra\[SND]_via_vinyl_ac97 | 1 | 1 |  |
| extra\[SND]_zoltrix_av306 | 2 | 0 | COMMCTRL (module), KERNEL.10, KERNEL.107, KERNEL.353 |
