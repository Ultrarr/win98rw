# Driver pack compatibility survey

Pack: win98-driver-lib-base 40ba878 + win98-driver-lib-extra 71694ea (scripts/driverpack.list), all classes. Static: import tables and VxD dynamic links only (tools/drvsurvey.py).

## Files

Only the files a Windows 98 INF of their folder installs are judged below; the others (setup programs, tools, drivers for NT) are counted here and left out.

| Kind | Files in the pack | Installed by a Windows 98 INF | Of those, everything they import is there |
|---|---|---|---|
| VxD (LE) | 309 | 300 | 123 |
| 16-bit (NE: .DRV, .DLL) | 312 | 233 | 69 |
| Win32 (PE: .DLL, .EXE, .CPL) | 549 | 483 | 397 |
| kernel mode (PE: .SYS, .MPD) | 134 | 123 | 5 |
| Microsoft files, not examined | 49 | - | - |

## By class

| Class | Driver folders | Folders with every file complete | Files complete |
|---|---|---|---|
| GFX | 41 | 2 | 430 of 582 |
| HDC | 35 | 1 | 20 of 87 |
| MBD | 1 | 0 | 2 of 4 |
| NIC | 43 | 0 | 3 of 71 |
| SND | 41 | 2 | 139 of 395 |

## VxD devices that are not there at all

| Missing | Files that need it |
|---|---|
| DSOUND (DirectSound VxD) 357Eh | 41 |
| IFSMGR 0040h | 31 |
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
| VMM.Simulate_IO | 58 |
| SHELL.SHELL_Message | 55 |
| VMM.Open_Boot_Log | 31 |
| VMM.Write_Boot_Log | 31 |
| VMM.Close_Boot_Log | 31 |
| VKD.VKD_Local_Disable_Hot_Key | 14 |
| VMM.Simulate_VM_IO | 13 |
| VMM.Call_When_VM_Returns | 11 |
| VKD.VKD_Local_Enable_Hot_Key | 10 |
| VMM.Unhook_V86_Int_Chain | 8 |
| VMM.VMM_GetDDBList | 8 |
| SHELL._SHELL_LocalAllocEx | 8 |
| SHELL._SHELL_LocalFree | 8 |
| VMM.Set_Thread_Time_Out | 8 |
| VMM.Suspend_VM | 7 |
| VMM.Resume_VM | 7 |
| CONFIGMG._CONFIGMG_Enable_DevNode | 7 |
| VMM.Get_Time_Slice_Priority | 7 |
| VMM.Set_Time_Slice_Priority | 7 |
| VTD.VTD_Get_Date_And_Time | 7 |
| VMM._BlockOnID | 6 |
| VMM._SignalID | 6 |
| VMM._PageDiscardPages | 6 |
| VMM.Close_VM | 4 |
| VMM.Adjust_Exec_Priority | 4 |
| VMM.Install_Mult_IO_Handlers | 4 |
| VDMAD.VDMAD_Scatter_Lock | 4 |
| VMM.Get_System_Time_Address | 4 |
| SHELL._SHELL_ShellExecute | 4 |
| CONFIGMG._CONFIGMG_Query_Remove_SubTree | 4 |
| VWIN32.VWIN32_SysErrorBox | 4 |
| VMM._GetVxDName | 3 |
| CONFIGMG.67 | 3 |
| VMM.Remove_Mult_IO_Handlers | 3 |
| VMM._MapIntoV86 | 3 |
| VMM._GetNulPageHandle | 3 |
| VMM.Hook_V86_Page | 3 |
| VMM._Assign_Device_V86_Pages | 3 |
| VMM._DeAssign_Device_V86_Pages | 3 |
| VMM.Unhook_V86_Page | 3 |
| VWIN32._VWIN32_WaitSingleObject | 3 |
| CONFIGMG.64 | 3 |
| VMM.Get_NMI_Handler_Addr | 3 |
| VMM.Set_NMI_Handler_Addr | 3 |
| VMM.Hook_NMI_Event | 3 |
| VMM.Unhook_NMI_Event | 3 |
| VMM.Unhook_VMM_Fault | 3 |
| VDMAD.VDMAD_Get_EISA_Adr_Mode | 3 |
| VDMAD.VDMAD_Set_EISA_Adr_Mode | 3 |
| VMM.Get_Time_Slice_Granularity | 3 |
| VMM.Set_Time_Slice_Granularity | 3 |
| VMM.Get_Time_Slice_Info | 3 |
| V86MMGR.V86MMGR_Get_VM_Flat_Sel | 2 |
| VXDLDR._PELDR_GetModuleHandle | 2 |
| VXDLDR._PELDR_GetEntryPoint | 2 |
| VDMAD.VDMAD_Scatter_Unlock | 2 |
| CONFIGMG._CONFIGMG_Get_HW_Prof_Flags | 2 |
| CONFIGMG.66 | 2 |
| VMM._ContextSwitch | 2 |
| VMM._GetCurrentContext | 2 |
| ... 30 more | |

## 16-bit imports missing from W16HOST

| Missing | Files that need it |
|---|---|
| USER.255 (DefDriverProc) | 105 |
| MMSYSTEM.31 (DriverCallback) | 98 |
| MMSYSTEM.216 (midiOutMessage) | 42 |
| USER.101 (SendDlgItemMessage) | 35 |
| USER.135 (GetWindowLong) | 29 |
| MMSYSTEM.1210 (mmioOpen) | 26 |
| MMSYSTEM.1211 (mmioClose) | 26 |
| MMSYSTEM.1212 (mmioRead) | 26 |
| MMSYSTEM.1223 (mmioDescend) | 26 |
| USER.88 (EndDialog) | 25 |
| KERNEL.112 (GlobalUnWire) | 23 |
| MMSYSTEM.313 (midiInMessage) | 23 |
| USER.92 (SetDlgItemText) | 22 |
| USER.91 (GetDlgItem) | 22 |
| KERNEL.107 (SetErrorMode) | 21 |
| KERNEL.111 (GlobalWire) | 20 |
| USER.32 (GetWindowRect) | 19 |
| USER.171 (WinHelp) | 18 |
| USER.111 (SendMessage) | 17 |
| SETUPX.304 (DiGetClassDevs) | 16 |
| USER.430 (lstrcmp) | 15 |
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
| USER.7 (ExitWindows) | 9 |
| GDI.69 (DeleteObject) | 9 |
| KERNEL.52 (FreeProcInstance) | 9 |
| SETUPX.308 (DiCallClassInstaller) | 9 |
| USER.94 (SetDlgItemInt) | 9 |
| GDI.45 (SelectObject) | 7 |
| USER.98 (IsDlgButtonChecked) | 7 |
| USER.133 (GetWindowWord) | 7 |
| SETUPX.305 (DiDestroyDeviceInfoList) | 7 |
| USER.108 (GetMessage) | 7 |
| SETUPX.50 (SURegQueryValueEx) | 7 |
| USER.175 (LoadBitmap) | 6 |
| GDI.1 (SetBkColor) | 6 |
| USER.29 (ScreenToClient) | 6 |
| USER.6 (PostQuitMessage) | 6 |
| USER.50 (FindWindow) | 6 |
| MMSYSTEM.605 (timeBeginPeriod) | 6 |
| MMSYSTEM.202 (midiOutGetDevCaps) | 6 |
| USER.269 (GlobalDeleteAtom) | 5 |
| GDI.34 (BitBlt) | 5 |
| GDI.52 (CreateCompatibleDC) | 5 |
| GDI.68 (DeleteDC) | 5 |
| SETUPX.375 (SUCreatePropertySheetPage) | 5 |
| SETUPX.376 (SUDestroyPropertySheetPage) | 5 |
| GDI.66 (CreateSolidBrush) | 5 |
| USER.33 (GetClientRect) | 5 |
| USER.271 (GlobalGetAtomName) | 5 |
| TOOLHELP.72 | 5 |
| ... 204 more | |

## Win32 imports missing from our DLLs

| Missing | Files that need it |
|---|---|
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
| OLEAUT32.DLL!411 | 5 |
| OLE32.DLL!CreateDataAdviseHolder | 5 |
| OLE32.DLL!CreateOleAdviseHolder | 5 |
| OLEAUT32.DLL!201 | 5 |
| OLEAUT32.DLL!202 | 5 |
| GDI32.DLL!CopyEnhMetaFileA | 5 |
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
| GDI32.DLL!ModifyWorldTransform | 2 |
| GDI32.DLL!SetGraphicsMode | 2 |
| USER32.DLL!SetMessageQueue | 2 |
| OLE32.DLL!OleDuplicateData | 2 |
| OLE32.DLL!ReadFmtUserTypeStg | 2 |
| OLE32.DLL!SetConvertStg | 2 |
| OLE32.DLL!WriteFmtUserTypeStg | 2 |
| OLEAUT32.DLL!104 | 2 |
| OLEAUT32.DLL!113 | 2 |
| OLEAUT32.DLL!114 | 2 |
| OLEAUT32.DLL!94 | 2 |
| SETUPAPI.DLL!SetupDiBuildDriverInfoList | 2 |
| SETUPAPI.DLL!SetupDiClassGuidsFromNameA | 2 |
| SETUPAPI.DLL!SetupDiCreateDeviceInfoList | 2 |
| SETUPAPI.DLL!SetupDiEnumDriverInfoA | 2 |
| SETUPAPI.DLL!SetupDiGetDriverInfoDetailA | 2 |
| USER32.DLL!GetWindowInfo | 2 |
| SETUPAPI.DLL!SetupDiOpenDevRegKey | 2 |
| ADVAPI32.DLL!SetEntriesInAclA | 2 |
| KERNEL32.DLL!CreateWaitableTimerA | 2 |
| KERNEL32.DLL!SetWaitableTimer | 2 |
| ADVAPI32.DLL!ImpersonateLoggedOnUser | 2 |
| KERNEL32.DLL!CallNamedPipeA | 2 |
| KERNEL32.DLL!GetFileAttributesExA | 2 |
| ... 55 more | |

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
| base\[GFX]_3dfx_voodoo_1_(pyrogx_patched) | 14 | 12 | GDI32.DLL!GetGlyphOutlineA, GDI32.DLL!GetRasterizerCaps, KERNEL.631 |
| base\[GFX]_3dfx_voodoo_2_(pyrogx_patched) | 15 | 14 | KERNEL.631 |
| base\[GFX]_3dfx_voodoo_3 | 10 | 7 | USER32.DLL!OemKeyScan, GDI32.DLL!GetGlyphOutlineA, GDI32.DLL!GetRasterizerCaps, DDRAW (DirectDraw VxD) 004Ah (device) |
| base\[GFX]_3dlabs_permedia | 9 | 6 | DCIMAN32.DLL (module), KERNEL.631, GDI.34, GDI.45 |
| base\[GFX]_3dlabs_permedia2 | 11 | 6 | DCIMAN32.DLL (module), GDI.38, MMSYSTEM.31, USER.111 |
| base\[GFX]_ati_rage+xl+aiw+pro+lt | 47 | 28 | STREAM.SYS (module), GDI.1, KERNEL.51, KERNEL.52 |
| base\[GFX]_cirrus_logic_546x | 15 | 12 | KERNEL.107, USER.255, DCIMAN (module), GDI.360 |
| base\[GFX]_intel_740 | 14 | 11 | DDRAW (DirectDraw VxD) 004Ah (device), VMM.Call_When_VM_Returns, VMM._BlockOnID, VMM._SignalID |
| base\[GFX]_mediagx | 8 | 7 | KERNEL.631 |
| base\[GFX]_qemu | 2 | 2 |  |
| base\[GFX]_rendition_verite_1000 | 8 | 7 | VMM.Call_When_VM_Returns, VMM.Resume_VM, VMM.Suspend_VM |
| base\[GFX]_rendition_verite_2200 | 11 | 6 | KERNEL.631, MFC42.DLL (module), KERNEL32.DLL!WritePrivateProfileStringW, VMM.Call_When_VM_Returns |
| base\[GFX]_s3_savage2000 | 10 | 9 | DDRAW (DirectDraw VxD) 004Ah (device), VMD 000Ch (device) |
| base\[GFX]_s3_savage3d | 12 | 11 | DDRAW (DirectDraw VxD) 004Ah (device), VMD 000Ch (device) |
| base\[GFX]_s3_savage4 | 12 | 11 | DDRAW (DirectDraw VxD) 004Ah (device), VMD 000Ch (device) |
| base\[GFX]_s3_trio3d_2x | 11 | 9 | IFSMGR 0040h (device), DDRAW (DirectDraw VxD) 004Ah (device), VMD 000Ch (device) |
| base\[GFX]_siliconmotion_sm712 | 3 | 2 | APM 0026h (device), DDRAW (DirectDraw VxD) 004Ah (device), VMM.Call_When_VM_Returns |
| base\[GFX]_sis_559x | 5 | 4 | TOOLHELP.72 |
| base\[GFX]_sis_6326 | 5 | 3 | TOOLHELP.59, TOOLHELP.60, TOOLHELP.72, V86MMGR.V86MMGR_Get_VM_Flat_Sel |
| base\[GFX]_trident_3dimage_9x50 | 8 | 5 | KERNEL.631, GDI32.DLL!ModifyWorldTransform, GDI32.DLL!SetGraphicsMode, DDRAW (DirectDraw VxD) 004Ah (device) |
| base\[GFX]_trident_9320_9440_9660_9470_9783_9388_9753 | 6 | 4 | USER32.DLL!SetMessageQueue, KERNEL.631 |
| base\[GFX]_trident_9385_9382 | 5 | 3 | USER32.DLL!SetMessageQueue, KERNEL.631 |
| base\[GFX]_xgi_volari_x7_x9s | 5 | 4 | MFC42.DLL (module) |
| base\[HDC]_3ware_escalade_6000 | 2 | 1 | SCSIPORT.SYS (module) |
| base\[HDC]_3ware_escalade_7000 | 2 | 1 | SCSIPORT.SYS (module) |
| base\[HDC]_Initio_inic_162x | 1 | 0 | SCSIPORT.SYS (module) |
| base\[HDC]_adaptec_ash1205 | 3 | 0 | NTOSKRNL.EXE!wcscspn, SCSIPORT.SYS (module), SETUPAPI.DLL!SetupDiGetClassInstallParamsA, SETUPAPI.DLL!SetupDiGetDeviceInstanceIdA |
| base\[HDC]_adaptec_xx160 | 1 | 0 | SCSIPORT.SYS (module) |
| base\[HDC]_cmd_64x | 3 | 0 | COMMCTRL (module), USER.111, USER.135, USER.308 |
| base\[HDC]_highpoint_hpt_302_370_372 | 3 | 2 | SCSIPORT.SYS (module) |
| base\[HDC]_highpoint_hpt_374 | 3 | 1 | SCSIPORT.SYS (module), VMM._BlockOnID, VMM._SignalID |
| base\[HDC]_initio_inic_9xx | 1 | 0 | SCSIPORT.SYS (module) |
| base\[HDC]_ite_821x_atapi | 2 | 0 | SCSIPORT.SYS (module), CONFIGMG.67 |
| base\[HDC]_ite_821x_raid | 2 | 0 | CONFIGMG.67, SCSIPORT.SYS (module) |
| base\[HDC]_ite_821x_rdc_vortex86 | 2 | 0 | SCSIPORT.SYS (module), CONFIGMG.67 |
| base\[HDC]_jmicron_jmb360 | 2 | 1 | SCSIPORT.SYS (module) |
| base\[HDC]_promise_fasttrak_sata | 4 | 1 | SETUPAPI.DLL!SetupDiCallClassInstaller, APM 0026h (device), SCSIPORT.SYS (module) |
| base\[HDC]_promise_fasttrak_sata_373 | 4 | 1 | SETUPAPI.DLL!SetupDiCallClassInstaller, APM 0026h (device), SCSIPORT.SYS (module) |
| base\[HDC]_promise_sata150_tx | 5 | 3 | APM 0026h (device), SCSIPORT.SYS (module) |
| base\[HDC]_promise_sataii150 | 5 | 3 | APM 0026h (device), SCSIPORT.SYS (module) |
| base\[HDC]_promise_ultra133tx2 | 4 | 2 | APM 0026h (device), SCSIPORT.SYS (module) |
| base\[HDC]_qlogic_12160 | 1 | 0 | SCSIPORT.SYS (module) |
| base\[HDC]_qlogic_1280 | 1 | 0 | SCSIPORT.SYS (module) |
| base\[HDC]_rloew_generic_ahci | 1 | 1 |  |
| base\[HDC]_silicon_image_sil0680 | 4 | 0 | NTOSKRNL.EXE!wcscspn, SCSIPORT.SYS (module), APM 0026h (device), SETUPAPI.DLL!SetupDiGetClassInstallParamsA |
| base\[HDC]_silicon_image_sil0680_raid | 3 | 0 | NTOSKRNL.EXE!wcscspn, SCSIPORT.SYS (module), APM 0026h (device) |
| base\[HDC]_silicon_image_sil3x12 | 4 | 0 | SCSIPORT.SYS (module), NTOSKRNL.EXE!IoIsOperationSynchronous, NTOSKRNL.EXE!IoRegisterFsRegistrationChange, NTOSKRNL.EXE!ZwCreateFile |
| base\[HDC]_silicon_image_sil3x12_nonraid | 5 | 1 | SCSIPORT.SYS (module), NTOSKRNL.EXE!IoIsOperationSynchronous, NTOSKRNL.EXE!IoRegisterFsRegistrationChange, NTOSKRNL.EXE!ZwCreateFile |
| base\[HDC]_silicon_image_sil3x14 | 4 | 0 | SCSIPORT.SYS (module), NTOSKRNL.EXE!IoIsOperationSynchronous, NTOSKRNL.EXE!IoRegisterFsRegistrationChange, NTOSKRNL.EXE!ZwCreateFile |
| base\[HDC]_silicon_image_sil3x14_nonraid | 4 | 0 | SCSIPORT.SYS (module), NTOSKRNL.EXE!IoIsOperationSynchronous, NTOSKRNL.EXE!IoRegisterFsRegistrationChange, NTOSKRNL.EXE!ZwCreateFile |
| base\[HDC]_sis_18x_raid | 2 | 0 | APM 0026h (device), SCSIPORT.SYS (module) |
| base\[HDC]_sweetlow_mass_storage | 0 | 0 |  |
| base\[HDC]_sweetlow_nvme | 2 | 1 | SCSIPORT.SYS (module) |
| base\[HDC]_tekram_dc390 | 1 | 0 | SCSIPORT.SYS (module) |
| base\[HDC]_uli_m5289_sata | 2 | 1 | SCSIPORT.SYS (module) |
| base\[HDC]_via_sata_raid | 2 | 0 | APM 0026h (device), IFSMGR 0040h (device), VXDLDR._PELDR_GetEntryPoint, VXDLDR._PELDR_GetModuleHandle |
| base\[MBD]_sweetlow_usb2.0 | 4 | 2 | USBD.SYS (module), WMILIB.SYS (module) |
| base\[NIC]_3com_3c90x_3c920 | 7 | 0 | NDIS.SYS (module), NETDI (module) |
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
| base\[NIC]_davicom_9102 | 5 | 0 | NDIS.SYS (module), NETDTECT.DLL (module), NETDI (module), USER.430 |
| base\[NIC]_dlink_dfe-538tx_530txp | 1 | 0 | NDIS.SYS (module) |
| base\[NIC]_dlink_dfe-580tx | 3 | 0 | NDIS.SYS (module), NETDI (module), SETUPX.11, SETUPX.112 |
| base\[NIC]_dlink_dfe-650tx | 1 | 0 | NDIS.SYS (module) |
| base\[NIC]_dlink_dfe-670txd | 1 | 0 | NDIS.SYS (module) |
| base\[NIC]_dlink_dfe-690txd | 1 | 0 | NDIS.SYS (module) |
| base\[NIC]_dlink_dge-528t | 1 | 0 | NDIS.SYS (module) |
| base\[NIC]_dlink_dge-530t | 1 | 0 | NDIS.SYS (module), NTOSKRNL.EXE!ZwPowerInformation |
| base\[NIC]_dlink_dl2000 | 3 | 0 | NDIS.SYS (module), NETDI (module), SETUPX.11, SETUPX.112 |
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
| base\[NIC]_sis_900 | 2 | 0 | NDIS.SYS (module), KERNEL.30, KERNEL.420, KERNEL.421 |
| base\[NIC]_surecom_ne34 | 0 | 0 |  |
| base\[NIC]_uli_lan | 1 | 0 | NDIS.SYS (module) |
| base\[NIC]_via_amazon_10m | 0 | 0 |  |
| base\[NIC]_via_lan | 5 | 0 | NDIS.SYS (module), SETUPX.39, SETUPX.46, SETUPX.47 |
| base\[NIC]_via_velocity_gbit | 7 | 0 | NDIS.SYS (module), SETUPX.39, SETUPX.46, SETUPX.47 |
| base\[NIC]_winbond_w89c940 | 1 | 0 | NDIS.SYS (module) |
| base\[SND]_analog_devices_ad1812 | 2 | 0 | KERNEL.111, KERNEL.112, MMSYSTEM.1210, MMSYSTEM.1211 |
| base\[SND]_analog_devices_ad1815_ad1816 | 7 | 2 | USER.101, USER.92, USER.97, USER.98 |
| base\[SND]_analog_devices_ad1817 | 3 | 1 | COMMCTRL (module), KERNEL.107, MMSYSTEM.31, USER.101 |
| base\[SND]_avance_als1xx | 4 | 0 | KERNEL.51, KERNEL.52, MMSYSTEM.31, USER.255 |
| base\[SND]_aztech_3328_pci168 | 7 | 1 | MMSYSTEM.31, USER.255, SHELL.SHELL_Message, VMM.Simulate_IO |
| base\[SND]_cmedia_cm8330 | 8 | 2 | USER.255, SHELL.SHELL_Message, VMM.Simulate_IO, COMMCTRL (module) |
| base\[SND]_crystal_cs423x | 8 | 3 | MMSYSTEM.31, USER.255, SHELL.SHELL_Message, VMM.Simulate_IO |
| base\[SND]_ess_es1938_solo | 7 | 1 | MMSYSTEM.31, USER.255, MMSYSTEM.216, KERNEL.111 |
| base\[SND]_ess_isa_all | 20 | 0 | MMSYSTEM.31, USER.255, DSOUND (DirectSound VxD) 357Eh (device), SHELL.SHELL_Message |
| base\[SND]_fortemedia_fm801 | 13 | 8 | SETUPX.304, SETUPX.50, USER.101, USER.111 |
| base\[SND]_gus_pnp | 4 | 1 | USER.255, KERNEL.51, MMSYSTEM.602, MMSYSTEM.603 |
| base\[SND]_mediagx | 4 | 0 | MMSYSTEM.31, USER.255, MMSYSTEM.216, MMSYSTEM.313 |
| base\[SND]_mozart_601 | 5 | 0 | MMSYSTEM.31, USER.255, MMSYSTEM.216, SHELL.SHELL_Message |
| base\[SND]_opti_924 | 5 | 0 | MMSYSTEM.31, USER.255, SHELL.SHELL_Message, VMM.Simulate_IO |
| base\[SND]_opti_929 | 6 | 0 | MMSYSTEM.31, USER.255, SHELL.SHELL_Message, VMM.Simulate_IO |
| base\[SND]_opti_931 | 6 | 1 | MMSYSTEM.31, USER.255, SHELL.SHELL_Message, VMM.Simulate_IO |
| base\[SND]_rockwell_riptide_(no_modem) | 17 | 9 | KERNEL.203, USER.255, USER.430, KERNEL.30 |
| base\[SND]_sis_7018 | 5 | 2 | USER.101, USER.111, USER.7, DSOUND (DirectSound VxD) 357Eh (device) |
| base\[SND]_via_686 | 4 | 0 | MMSYSTEM.31, USER.255, MMSYSTEM.1210, MMSYSTEM.1211 |
| base\[SND]_yamaha_dsxg | 10 | 6 | MMSYSTEM.31, USER.255, CONFIGMG._CONFIGMG_Read_Registry_Log_Confs, DSOUND (DirectSound VxD) 357Eh (device) |
| base\[SND]_yamaha_opl3sax | 5 | 3 | KERNEL.111, KERNEL.112, MMSYSTEM.31, MMSYSTEM.601 |
| base\[SND]_yamaha_sw1000xg | 2 | 0 | VTD.VTD_Get_Date_And_Time, MMSYSTEM.31, USER.23, USER.255 |
| extra\[GFX]_3dfx_voodoo_5 | 10 | 8 | GDI32.DLL!GetGlyphOutlineA, GDI32.DLL!GetRasterizerCaps, DDRAW (DirectDraw VxD) 004Ah (device), PCI 0043h (device) |
| extra\[GFX]_3dfx_voodoo_banshee | 11 | 9 | GDI32.DLL!GetGlyphOutlineA, GDI32.DLL!GetRasterizerCaps, DDRAW (DirectDraw VxD) 004Ah (device), VMM.Close_VM |
| extra\[GFX]_3dfx_voodoo_rush | 13 | 11 | GDI32.DLL!GetGlyphOutlineA, GDI32.DLL!GetRasterizerCaps, KERNEL32.DLL!LocalHandle |
| extra\[GFX]_3dlabs_wildcat | 12 | 5 | SETUPAPI.DLL!SetupCloseInfFile, SETUPAPI.DLL!SetupFindFirstLineA, SETUPAPI.DLL!SetupFindNextLine, SETUPAPI.DLL!SetupOpenInfFileA |
| extra\[GFX]_ali_artx_1 | 7 | 3 | SETUPAPI.DLL!SetupPromptReboot, SHLWAPI.DLL (module), MSVCRT.DLL!_getpid, PCI.DLL (module) |
| extra\[GFX]_ati_radeon_7-8-9xxx_3.06 | 24 | 13 | GDI32.DLL!GetRandomRgn, KERNEL32.DLL!CreateWaitableTimerA, KERNEL32.DLL!SetWaitableTimer, ADVAPI32.DLL!ImpersonateLoggedOnUser |
| extra\[GFX]_ati_rage_128 | 46 | 29 | STREAM.SYS (module), SETUPX.304, COMMCTRL (module), KERNEL.413 |
| extra\[GFX]_geforce_7.76 | 34 | 29 | VWIN32._VWIN32_WaitSingleObject, PCI.DLL (module), USER.275, DDRAW (DirectDraw VxD) 004Ah (device) |
| extra\[GFX]_matrox_all | 64 | 51 | NTKERN 004Bh (device), KERNEL32.DLL!GetFileAttributesExA, SHELL32.DLL!SHLoadInProc, ADVAPI32.DLL!AccessCheck |
| extra\[GFX]_nvidia_riva128 | 11 | 9 | USER.275, DDRAW (DirectDraw VxD) 004Ah (device), VMM._ContextSwitch, VMM._GetCurrentContext |
| extra\[GFX]_powervr_kyro | 33 | 22 | ADVAPI32.DLL!InitiateSystemShutdownA, OLEAUT32.DLL!411, WININET.DLL (module), unknown 3DF6h (device) |
| extra\[GFX]_powervr_pcx1_pcx2 | 11 | 11 |  |
| extra\[GFX]_s3_unichrome_intel | 12 | 10 | DDRAW (DirectDraw VxD) 004Ah (device), ADVAPI32.DLL!SetEntriesInAclA, POWRPROF.DLL (module) |
| extra\[GFX]_s3_unichrome_k8 | 11 | 10 | DDRAW (DirectDraw VxD) 004Ah (device) |
| extra\[GFX]_sis_unified_3.57 | 8 | 6 | MFC42.DLL (module), TOOLHELP.59, TOOLHELP.60, TOOLHELP.72 |
| extra\[GFX]_trident_blade3d_9880 | 19 | 14 | MFC42.DLL (module), IFSMGR 0040h (device), VDMAD.VDMAD_Scatter_Lock, VMM.Hook_V86_Page |
| extra\[GFX]_vbemp | 2 | 1 | DDRAW (DirectDraw VxD) 004Ah (device) |
| extra\[GFX]_xgi_volari_reactor | 8 | 6 | MFC42.DLL (module), TOOLHELP.59, TOOLHELP.60, TOOLHELP.72 |
| extra\[HDC]_mediagx | 0 | 0 |  |
| extra\[HDC]_via_ata_pata | 2 | 0 | SCSIPORT.SYS (module), APM 0026h (device), IFSMGR 0040h (device), VXDLDR._PELDR_GetEntryPoint |
| extra\[SND]_andrew-hoffman_hdaudio | 1 | 1 |  |
| extra\[SND]_aureal_vortex_2 | 34 | 12 | IFSMGR 0040h (device), VMM.Simulate_VM_IO, MMSYSTEM.31, USER.255 |
| extra\[SND]_aureal_vortex_8810 | 36 | 12 | IFSMGR 0040h (device), VMM.Simulate_VM_IO, MMSYSTEM.31, USER.255 |
| extra\[SND]_aureal_vortex_8820 | 30 | 11 | IFSMGR 0040h (device), MMSYSTEM.31, USER.255, VMM.Simulate_VM_IO |
| extra\[SND]_avance_logic_ac97 | 4 | 0 | MMSYSTEM.31, MMSYSTEM.603, USER.255, MMSYSTEM.216 |
| extra\[SND]_avance_logic_als300 | 3 | 1 | COMMCTRL (module), KERNEL.112, KERNEL.51, KERNEL.52 |
| extra\[SND]_avance_logic_als4000 | 4 | 0 | MMSYSTEM.31, USER.255, MMSYSTEM.1210, MMSYSTEM.1211 |
| extra\[SND]_aztech_waverider_platinum_3d | 14 | 4 | MMSYSTEM.31, USER.255, KERNEL.30, USER.5 |
| extra\[SND]_cmedia_cm8329 | 2 | 0 | COMMCTRL (module), KERNEL.107, MMSYSTEM.31, USER.101 |
| extra\[SND]_cmedia_cm8338 | 12 | 4 | USER.255, MMSYSTEM.31, SHELL.SHELL_Message, VMM.Simulate_IO |
| extra\[SND]_cmedia_cm8378 | 11 | 5 | MMSYSTEM.31, USER.255, SHELL.SHELL_Message, VMM.Simulate_IO |
| extra\[SND]_creative_sblive | 15 | 7 | USER.255, MMSYSTEM.31, KERNEL.107, MMSYSTEM.216 |
| extra\[SND]_creative_sbpci128 | 7 | 4 | IFSMGR 0040h (device), COMMCTRL (module), KERNEL.107, KERNEL.148 |
| extra\[SND]_crystal_cs4280 | 24 | 13 | PERF 0048h (device), MMSYSTEM.31, USER.255, VMM.Simulate_IO |
| extra\[SND]_crystal_cs462x | 22 | 12 | PERF 0048h (device), MMSYSTEM.31, USER.255, VMM.Simulate_IO |
| extra\[SND]_ensoniq_ES1370 | 10 | 4 | DSOUND (DirectSound VxD) 357Eh (device), PERF 0048h (device), SHELL.SHELL_Message, VMM.Simulate_IO |
| extra\[SND]_trident_4dwave | 11 | 8 | COMMCTRL (module), COMMDLG (module), USER.111, USER.135 |
| extra\[SND]_via_vinyl_ac97 | 1 | 1 |  |
| extra\[SND]_zoltrix_av306 | 2 | 0 | COMMCTRL (module), KERNEL.107, MMSYSTEM.31, USER.101 |
