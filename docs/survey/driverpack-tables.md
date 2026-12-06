# Driver pack compatibility survey

Pack: win98-driver-lib-base 40ba878 + win98-driver-lib-extra 71694ea (scripts/driverpack.list), all classes. Static: import tables and VxD dynamic links only (tools/drvsurvey.py).

## Files

Only the files a Windows 98 INF of their folder installs are judged below; the others (setup programs, tools, drivers for NT) are counted here and left out.

| Kind | Files in the pack | Installed by a Windows 98 INF | Of those, everything they import is there |
|---|---|---|---|
| VxD (LE) | 309 | 300 | 160 |
| 16-bit (NE: .DRV, .DLL) | 312 | 233 | 201 |
| Win32 (PE: .DLL, .EXE, .CPL) | 549 | 483 | 415 |
| kernel mode (PE: .SYS, .MPD) | 134 | 123 | 5 |
| Microsoft files, not examined | 49 | - | - |

## By class

| Class | Driver folders | Folders with every file complete | Files complete |
|---|---|---|---|
| GFX | 41 | 18 | 497 of 582 |
| HDC | 35 | 1 | 22 of 87 |
| MBD | 1 | 0 | 2 of 4 |
| NIC | 43 | 0 | 4 of 71 |
| SND | 41 | 2 | 256 of 395 |

## VxD devices that are not there at all

| Missing | Files that need it |
|---|---|
| DSOUND (DirectSound VxD) 357Eh | 41 |
| IFSMGR 0040h | 31 |
| APM 0026h | 17 |
| VMCPD 0011h | 14 |
| PERF 0048h | 14 |
| unknown 3AB7h | 7 |
| VCOMM 002Bh | 7 |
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
| SHELL.SHELL_Message | 55 |
| VMM.Open_Boot_Log | 31 |
| VMM.Write_Boot_Log | 31 |
| VMM.Close_Boot_Log | 31 |
| VKD.VKD_Local_Disable_Hot_Key | 14 |
| VKD.VKD_Local_Enable_Hot_Key | 10 |
| VMM.VMM_GetDDBList | 8 |
| SHELL._SHELL_LocalAllocEx | 8 |
| SHELL._SHELL_LocalFree | 8 |
| VMM.Set_Thread_Time_Out | 8 |
| CONFIGMG._CONFIGMG_Enable_DevNode | 7 |
| VMM.Get_Time_Slice_Priority | 7 |
| VMM.Set_Time_Slice_Priority | 7 |
| VTD.VTD_Get_Date_And_Time | 7 |
| VMM._PageDiscardPages | 6 |
| VMM.Install_Mult_IO_Handlers | 4 |
| VDMAD.VDMAD_Scatter_Lock | 4 |
| SHELL._SHELL_ShellExecute | 4 |
| CONFIGMG._CONFIGMG_Query_Remove_SubTree | 4 |
| VWIN32.VWIN32_SysErrorBox | 4 |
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
| VXDLDR._PELDR_GetModuleHandle | 2 |
| VXDLDR._PELDR_GetEntryPoint | 2 |
| VDMAD.VDMAD_Scatter_Unlock | 2 |
| CONFIGMG._CONFIGMG_Get_HW_Prof_Flags | 2 |
| CONFIGMG.66 | 2 |
| CONFIGMG._CONFIGMG_Add_ID | 2 |
| VMM._Call_On_My_Stack | 1 |
| CONFIGMG.74 | 1 |
| CONFIGMG._CONFIGMG_Modify_Res_Des | 1 |
| VMM.OpenFile | 1 |
| VTD.VTD_Disable_Trapping | 1 |
| VTD.VTD_Enable_Trapping | 1 |
| VMM.Unhook_V86_Fault | 1 |
| VMM.Unhook_PM_Fault | 1 |
| V86MMGR.V86MMGR_Set_Mapping_Info | 1 |
| CONFIGMG._CONFIGMG_Register_DevLoader | 1 |
| CONFIGMG._CONFIGMG_Set_HW_Prof_Flags | 1 |
| VMM.Wake_Up_VM | 1 |
| VMM.Call_When_Idle | 1 |
| VMM.Debug_Test_Valid_Handle | 1 |
| ... 13 more | |

## 16-bit imports missing from W16HOST

| Missing | Files that need it |
|---|---|
| USER.252 (OpenDriver) | 4 |
| KERNEL.413 (FindFirstFile) | 3 |
| MMSYSTEM.802 (mixerOpen) | 3 |
| MMSYSTEM.803 (mixerClose) | 3 |
| MMSYSTEM.401 (waveOutGetNumDevs) | 3 |
| USER.251 (SendDriverMessage) | 3 |
| MMSYSTEM.404 (waveOutOpen) | 3 |
| MMSYSTEM.405 (waveOutClose) | 3 |
| MMSYSTEM.406 (waveOutPrepareHeader) | 3 |
| MMSYSTEM.408 (waveOutWrite) | 3 |
| MMSYSTEM.409 (waveOutPause) | 3 |
| MMSYSTEM.411 (waveOutReset) | 3 |
| MMSYSTEM.412 (waveOutGetPosition) | 3 |
| MMSYSTEM.421 (waveOutMessage) | 3 |
| SETUPX.319 (DiOpenDevRegKey) | 2 |
| USER.235 (DefHookProc) | 2 |
| SETUPX.11 (IpFindNextLine) | 2 |
| SETUPX.112 (SUGetSetSetupFlags) | 2 |
| SETUPX.6 (IpGetStringField) | 2 |
| SETUPX.7 (IpFindFirstLine) | 2 |
| MMSYSTEM.808 (mixerGetControlDetails) | 2 |
| MMSYSTEM.809 (mixerSetControlDetails) | 2 |
| USER.275 (RepaintScreen) | 2 |
| MMSYSTEM.407 (waveOutUnprepareHeader) | 2 |
| MMSYSTEM.804 (mixerMessage) | 2 |
| GDI.377 (StartDoc) | 1 |
| KERNEL.55 (Catch) | 1 |
| KERNEL.56 (Throw) | 1 |
| SETUPX.344 (DiDeleteDevRegKey) | 1 |
| USER.121 (SetWindowsHook) | 1 |
| USER.185 (GrayString) | 1 |
| USER.196 (TabbedTextOut) | 1 |
| USER.234 (UnhookWindowsHook) | 1 |
| USER.260 (DeferWindowPos) | 1 |
| MMSYSTEM.701 (mciSendCommand) | 1 |
| MMSYSTEM.706 (mciGetErrorString) | 1 |
| SETUPX.377 (SUPropertySheet) | 1 |
| MMSYSTEM.707 (mciSetDriverData) | 1 |
| MMSYSTEM.708 (mciGetDriverData) | 1 |
| MMSYSTEM.711 (mciDriverNotify) | 1 |
| USER.253 (CloseDriver) | 1 |
| USER.254 (GetDriverModuleHandle) | 1 |
| MMSYSTEM.402 (waveOutGetDevCaps) | 1 |
| MMSYSTEM.501 (waveInGetNumDevs) | 1 |
| MMSYSTEM.502 (waveInGetDevCaps) | 1 |
| MMSYSTEM.354 (auxOutMessage) | 1 |
| MMSYSTEM.800 (mixerGetNumDevs) | 1 |
| MMSYSTEM.801 (mixerGetDevCaps) | 1 |
| MMSYSTEM.410 (waveOutRestart) | 1 |
| MMSYSTEM.514 (waveInMessage) | 1 |
| COMMCTRL.159 | 1 |

## Win32 imports missing from our DLLs

| Missing | Files that need it |
|---|---|
| SETUPAPI.DLL!SetupDiGetDeviceInstanceIdA | 7 |
| SETUPAPI.DLL!SetupDiCallClassInstaller | 7 |
| OLE32.DLL!CoRegisterMessageFilter | 7 |
| OLE32.DLL!CreateILockBytesOnHGlobal | 7 |
| OLEAUT32.DLL!185 | 7 |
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
| SHELL32.DLL!SHLoadInProc | 2 |
| COMCTL32.DLL!ImageList_Read | 2 |
| COMCTL32.DLL!ImageList_Write | 2 |
| KERNEL32.DLL!GetLogicalDriveStringsA | 2 |
| ... 51 more | |

## Kernel-mode imports missing (NTOSKRNL, HAL, PortCls, KS, DRMK)

| Missing | Files that need it |
|---|---|
| NTOSKRNL.EXE!wcscspn | 6 |
| NTOSKRNL.EXE!IoIsOperationSynchronous | 4 |
| NTOSKRNL.EXE!IoRegisterFsRegistrationChange | 4 |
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
| STREAM.SYS | 18 |
| NETDI | 7 |
| OLEDLG.DLL | 7 |
| WININET.DLL | 5 |
| DCIMAN32.DLL | 4 |
| DXAPI.SYS | 4 |
| USBD.SYS | 4 |
| OPENGL32.DLL | 2 |
| SHLWAPI.DLL | 2 |
| PCI.DLL | 2 |
| DCIMAN | 1 |
| WMILIB.SYS | 1 |
| NETDTECT.DLL | 1 |
| LZ32.DLL | 1 |
| MSIMG32.DLL | 1 |
| GLU32.DLL | 1 |
| POWRPROF.DLL | 1 |
| FXSRV.DLL | 1 |

## Microsoft Visual C++ runtime (VCREDIST=1)

Counted as there: these DLLs come from the installers that `make system VCREDIST=1` puts on the system disk (docs/VCREDIST.md); DRVINST says so when one is missing.

| DLL | Files that need it |
|---|---|
| MFC42.DLL | 10 |
| OLEPRO32.DLL | 10 |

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
| INCLUDE | 16 | handled |
| UPDATEAUTOBAT | 13 | handled |
| NEEDS | 12 | handled |
| [SERVICES section] | 12 | not needed |
| [HW section] | 10 | handled |
| BUSTYPE | 6 | not needed |
| CHARACTERISTICS | 5 | not needed |
| ALSOINSTALL | 5 | handled |
| UNINSTALLFILES | 4 | handled |
| CLEANFILES | 4 | handled |
| UNINSTALLREG | 4 | handled |
| CLEANREG | 4 | handled |
| UPDATECFGSYS | 4 | handled |
| DEVICEID | 4 | not needed |
| UPDATEINIFIELDS | 4 | handled |
| UNINSTALLUPDATEINIS | 3 | handled |
| MAXINSTANCE | 1 | ignored |
| UPDATEINIT | 1 | ignored |

## By driver folder

| Folder | Files | Complete | Most needed missing |
|---|---|---|---|
| base\[GFX]_3dfx_voodoo_1_(pyrogx_patched) | 14 | 14 |  |
| base\[GFX]_3dfx_voodoo_2_(pyrogx_patched) | 15 | 15 |  |
| base\[GFX]_3dfx_voodoo_3 | 10 | 8 | USER32.DLL!OemKeyScan, PCI 0043h (device) |
| base\[GFX]_3dlabs_permedia | 9 | 8 | DCIMAN32.DLL (module) |
| base\[GFX]_3dlabs_permedia2 | 11 | 8 | DCIMAN32.DLL (module) |
| base\[GFX]_ati_rage+xl+aiw+pro+lt | 47 | 33 | STREAM.SYS (module), DXAPI.SYS (module), USER32.DLL!ArrangeIconicWindows, KERNEL.413 |
| base\[GFX]_cirrus_logic_546x | 15 | 13 | DCIMAN (module), unknown 3C15h (device) |
| base\[GFX]_intel_740 | 14 | 14 |  |
| base\[GFX]_mediagx | 8 | 8 |  |
| base\[GFX]_qemu | 2 | 2 |  |
| base\[GFX]_rendition_verite_1000 | 8 | 8 |  |
| base\[GFX]_rendition_verite_2200 | 11 | 10 | KERNEL32.DLL!WritePrivateProfileStringW |
| base\[GFX]_s3_savage2000 | 10 | 10 |  |
| base\[GFX]_s3_savage3d | 12 | 12 |  |
| base\[GFX]_s3_savage4 | 12 | 12 |  |
| base\[GFX]_s3_trio3d_2x | 11 | 10 | IFSMGR 0040h (device) |
| base\[GFX]_siliconmotion_sm712 | 3 | 2 | APM 0026h (device) |
| base\[GFX]_sis_559x | 5 | 5 |  |
| base\[GFX]_sis_6326 | 5 | 5 |  |
| base\[GFX]_trident_3dimage_9x50 | 8 | 6 | GDI32.DLL!ModifyWorldTransform, GDI32.DLL!SetGraphicsMode, unknown 0078h (device) |
| base\[GFX]_trident_9320_9440_9660_9470_9783_9388_9753 | 6 | 5 | USER32.DLL!SetMessageQueue |
| base\[GFX]_trident_9385_9382 | 5 | 4 | USER32.DLL!SetMessageQueue |
| base\[GFX]_xgi_volari_x7_x9s | 5 | 5 |  |
| base\[HDC]_3ware_escalade_6000 | 2 | 1 | SCSIPORT.SYS (module) |
| base\[HDC]_3ware_escalade_7000 | 2 | 1 | SCSIPORT.SYS (module) |
| base\[HDC]_Initio_inic_162x | 1 | 0 | SCSIPORT.SYS (module) |
| base\[HDC]_adaptec_ash1205 | 3 | 0 | NTOSKRNL.EXE!wcscspn, SCSIPORT.SYS (module), SETUPAPI.DLL!SetupDiGetClassInstallParamsA, SETUPAPI.DLL!SetupDiGetDeviceInstanceIdA |
| base\[HDC]_adaptec_xx160 | 1 | 0 | SCSIPORT.SYS (module) |
| base\[HDC]_cmd_64x | 3 | 1 | APM 0026h (device), SCSIPORT.SYS (module) |
| base\[HDC]_highpoint_hpt_302_370_372 | 3 | 2 | SCSIPORT.SYS (module) |
| base\[HDC]_highpoint_hpt_374 | 3 | 2 | SCSIPORT.SYS (module) |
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
| base\[HDC]_silicon_image_sil3x12 | 4 | 0 | SCSIPORT.SYS (module), NTOSKRNL.EXE!IoIsOperationSynchronous, NTOSKRNL.EXE!IoRegisterFsRegistrationChange, APM 0026h (device) |
| base\[HDC]_silicon_image_sil3x12_nonraid | 5 | 1 | SCSIPORT.SYS (module), NTOSKRNL.EXE!IoIsOperationSynchronous, NTOSKRNL.EXE!IoRegisterFsRegistrationChange, APM 0026h (device) |
| base\[HDC]_silicon_image_sil3x14 | 4 | 0 | SCSIPORT.SYS (module), NTOSKRNL.EXE!IoIsOperationSynchronous, NTOSKRNL.EXE!IoRegisterFsRegistrationChange, APM 0026h (device) |
| base\[HDC]_silicon_image_sil3x14_nonraid | 4 | 0 | SCSIPORT.SYS (module), NTOSKRNL.EXE!IoIsOperationSynchronous, NTOSKRNL.EXE!IoRegisterFsRegistrationChange, APM 0026h (device) |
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
| base\[NIC]_davicom_9102 | 5 | 0 | NDIS.SYS (module), NETDTECT.DLL (module), NETDI (module) |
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
| base\[NIC]_intel_e100 | 5 | 1 | NDIS.SYS (module), NETDI (module), CONFIGMG.74, VMM.Close_Boot_Log |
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
| base\[NIC]_sis_900 | 2 | 1 | NDIS.SYS (module) |
| base\[NIC]_surecom_ne34 | 0 | 0 |  |
| base\[NIC]_uli_lan | 1 | 0 | NDIS.SYS (module) |
| base\[NIC]_via_amazon_10m | 0 | 0 |  |
| base\[NIC]_via_lan | 5 | 0 | NDIS.SYS (module), NETDI (module), SETUPX.319, SETUPAPI.DLL!SetupDiCallClassInstaller |
| base\[NIC]_via_velocity_gbit | 7 | 0 | NDIS.SYS (module), SETUPX.319, SETUPAPI.DLL!SetupDiCallClassInstaller, SETUPAPI.DLL!SetupDiOpenDevRegKey |
| base\[NIC]_winbond_w89c940 | 1 | 0 | NDIS.SYS (module) |
| base\[SND]_analog_devices_ad1812 | 2 | 0 | USER.235, CONFIGMG._CONFIGMG_Modify_Res_Des |
| base\[SND]_analog_devices_ad1815_ad1816 | 7 | 5 | SHELL.SHELL_Message, VMM.Close_Boot_Log, VMM.Open_Boot_Log, VMM.Write_Boot_Log |
| base\[SND]_analog_devices_ad1817 | 3 | 2 | DSOUND (DirectSound VxD) 357Eh (device), SHELL.SHELL_Message, VMM.Close_Boot_Log, VMM.Open_Boot_Log |
| base\[SND]_avance_als1xx | 4 | 3 | DSOUND (DirectSound VxD) 357Eh (device), SHELL.SHELL_Message, VKD.VKD_Local_Disable_Hot_Key, VMM.Close_Boot_Log |
| base\[SND]_aztech_3328_pci168 | 7 | 4 | SHELL.SHELL_Message, DSOUND (DirectSound VxD) 357Eh (device), VDMAD.VDMAD_Scatter_Lock, VDMAD.VDMAD_Scatter_Unlock |
| base\[SND]_cmedia_cm8330 | 8 | 5 | SHELL.SHELL_Message, DSOUND (DirectSound VxD) 357Eh (device), VMM.Close_Boot_Log, VMM.Open_Boot_Log |
| base\[SND]_crystal_cs423x | 8 | 4 | SHELL.SHELL_Message, MMSYSTEM.802, MMSYSTEM.803, MMSYSTEM.808 |
| base\[SND]_ess_es1938_solo | 7 | 5 | DSOUND (DirectSound VxD) 357Eh (device), SHELL.SHELL_Message, VMM.Close_Boot_Log, VMM.Open_Boot_Log |
| base\[SND]_ess_isa_all | 20 | 12 | DSOUND (DirectSound VxD) 357Eh (device), SHELL.SHELL_Message, VMM.Close_Boot_Log, VMM.Open_Boot_Log |
| base\[SND]_fortemedia_fm801 | 13 | 10 | MMSYSTEM.701, MMSYSTEM.706, SETUPX.377, DSOUND (DirectSound VxD) 357Eh (device) |
| base\[SND]_gus_pnp | 4 | 1 | MMSYSTEM.707, MMSYSTEM.708, MMSYSTEM.711, USER.252 |
| base\[SND]_mediagx | 4 | 3 | DSOUND (DirectSound VxD) 357Eh (device), SHELL.SHELL_Message, VMM.Close_Boot_Log, VMM.Open_Boot_Log |
| base\[SND]_mozart_601 | 5 | 3 | SHELL.SHELL_Message, DSOUND (DirectSound VxD) 357Eh (device), VKD.VKD_Local_Disable_Hot_Key, VKD.VKD_Local_Enable_Hot_Key |
| base\[SND]_opti_924 | 5 | 3 | SHELL.SHELL_Message, CONFIGMG._CONFIGMG_Get_HW_Prof_Flags, VKD.VKD_Local_Disable_Hot_Key, VKD.VKD_Local_Enable_Hot_Key |
| base\[SND]_opti_929 | 6 | 3 | SHELL.SHELL_Message, CONFIGMG._CONFIGMG_Register_DevLoader, CONFIGMG._CONFIGMG_Set_HW_Prof_Flags |
| base\[SND]_opti_931 | 6 | 3 | SHELL.SHELL_Message, USER.251, USER.252, CONFIGMG._CONFIGMG_Get_HW_Prof_Flags |
| base\[SND]_rockwell_riptide_(no_modem) | 17 | 15 | CONFIGMG._CONFIGMG_Delete_Range, CONFIGMG._CONFIGMG_Enable_DevNode, CONFIGMG._CONFIGMG_Free_Range_List, CONFIGMG._CONFIGMG_Query_Arbitrator_Free_Data |
| base\[SND]_sis_7018 | 5 | 4 | DSOUND (DirectSound VxD) 357Eh (device), SHELL.SHELL_Message, VKD.VKD_Local_Disable_Hot_Key, VMM.Close_Boot_Log |
| base\[SND]_via_686 | 4 | 3 | DSOUND (DirectSound VxD) 357Eh (device), PCCARD 097Ch (device), SHELL.SHELL_Message, VKD.VKD_Local_Disable_Hot_Key |
| base\[SND]_yamaha_dsxg | 10 | 9 | CONFIGMG._CONFIGMG_Read_Registry_Log_Confs, DSOUND (DirectSound VxD) 357Eh (device), unknown 3AB7h (device) |
| base\[SND]_yamaha_opl3sax | 5 | 4 | DSOUND (DirectSound VxD) 357Eh (device), DWCFGMG 0034h (device), SHELL.SHELL_Message, VMM.Install_Mult_IO_Handlers |
| base\[SND]_yamaha_sw1000xg | 2 | 1 | VTD.VTD_Get_Date_And_Time |
| extra\[GFX]_3dfx_voodoo_5 | 10 | 9 | PCI 0043h (device) |
| extra\[GFX]_3dfx_voodoo_banshee | 11 | 11 |  |
| extra\[GFX]_3dfx_voodoo_rush | 13 | 12 | KERNEL32.DLL!LocalHandle |
| extra\[GFX]_3dlabs_wildcat | 12 | 6 | SETUPAPI.DLL!SetupCloseInfFile, SETUPAPI.DLL!SetupFindFirstLineA, SETUPAPI.DLL!SetupFindNextLine, SETUPAPI.DLL!SetupOpenInfFileA |
| extra\[GFX]_ali_artx_1 | 7 | 3 | SETUPAPI.DLL!SetupPromptReboot, SHLWAPI.DLL (module), MSVCRT.DLL!_getpid, PCI.DLL (module) |
| extra\[GFX]_ati_radeon_7-8-9xxx_3.06 | 24 | 17 | KERNEL32.DLL!CreateWaitableTimerA, KERNEL32.DLL!SetWaitableTimer, ADVAPI32.DLL!ImpersonateLoggedOnUser, KERNEL32.DLL!CallNamedPipeA |
| extra\[GFX]_ati_rage_128 | 46 | 34 | STREAM.SYS (module), KERNEL.413, DXAPI.SYS (module), NTOSKRNL.EXE!ZwMapViewOfSection |
| extra\[GFX]_geforce_7.76 | 34 | 30 | VWIN32._VWIN32_WaitSingleObject, PCI.DLL (module), USER.275 |
| extra\[GFX]_matrox_all | 64 | 58 | KERNEL32.DLL!GetFileAttributesExA, SHELL32.DLL!SHLoadInProc, ADVAPI32.DLL!AccessCheck, ADVAPI32.DLL!ImpersonateSelf |
| extra\[GFX]_nvidia_riva128 | 11 | 10 | USER.275 |
| extra\[GFX]_powervr_kyro | 33 | 23 | ADVAPI32.DLL!InitiateSystemShutdownA, OLEAUT32.DLL!411, WININET.DLL (module), unknown 3DF6h (device) |
| extra\[GFX]_powervr_pcx1_pcx2 | 11 | 11 |  |
| extra\[GFX]_s3_unichrome_intel | 12 | 11 | ADVAPI32.DLL!SetEntriesInAclA, POWRPROF.DLL (module) |
| extra\[GFX]_s3_unichrome_k8 | 11 | 11 |  |
| extra\[GFX]_sis_unified_3.57 | 8 | 8 |  |
| extra\[GFX]_trident_blade3d_9880 | 19 | 16 | IFSMGR 0040h (device), VDMAD.VDMAD_Scatter_Lock, VMM.Hook_V86_Page, VMM.Unhook_V86_Page |
| extra\[GFX]_vbemp | 2 | 2 |  |
| extra\[GFX]_xgi_volari_reactor | 8 | 8 |  |
| extra\[HDC]_mediagx | 0 | 0 |  |
| extra\[HDC]_via_ata_pata | 2 | 0 | SCSIPORT.SYS (module), APM 0026h (device), IFSMGR 0040h (device), VXDLDR._PELDR_GetEntryPoint |
| extra\[SND]_andrew-hoffman_hdaudio | 1 | 1 |  |
| extra\[SND]_aureal_vortex_2 | 34 | 18 | IFSMGR 0040h (device), VMM.VMM_GetDDBList, SHELL._SHELL_LocalAllocEx, SHELL._SHELL_LocalFree |
| extra\[SND]_aureal_vortex_8810 | 36 | 18 | IFSMGR 0040h (device), VCOMM 002Bh (device), VMM.VMM_GetDDBList, SHELL._SHELL_LocalAllocEx |
| extra\[SND]_aureal_vortex_8820 | 30 | 17 | IFSMGR 0040h (device), SHELL._SHELL_LocalAllocEx, SHELL._SHELL_LocalFree, VMCPD 0011h (device) |
| extra\[SND]_avance_logic_ac97 | 4 | 2 | MMSYSTEM.401, MMSYSTEM.404, MMSYSTEM.405, MMSYSTEM.406 |
| extra\[SND]_avance_logic_als300 | 3 | 2 | DSOUND (DirectSound VxD) 357Eh (device), SHELL.SHELL_Message, VKD.VKD_Local_Disable_Hot_Key, VMM.Close_Boot_Log |
| extra\[SND]_avance_logic_als4000 | 4 | 2 | DSOUND (DirectSound VxD) 357Eh (device), SHELL.SHELL_Message, VKD.VKD_Local_Disable_Hot_Key, VMM.Close_Boot_Log |
| extra\[SND]_aztech_waverider_platinum_3d | 14 | 11 | SHELL.SHELL_Message, DSOUND (DirectSound VxD) 357Eh (device), VMM.Close_Boot_Log, VMM.Open_Boot_Log |
| extra\[SND]_cmedia_cm8329 | 2 | 1 | PCCARD 097Ch (device), SHELL.SHELL_Message, VKD.VKD_Local_Disable_Hot_Key, VKD.VKD_Local_Enable_Hot_Key |
| extra\[SND]_cmedia_cm8338 | 12 | 7 | SHELL.SHELL_Message, DSOUND (DirectSound VxD) 357Eh (device), VKD.VKD_Local_Disable_Hot_Key, VKD.VKD_Local_Enable_Hot_Key |
| extra\[SND]_cmedia_cm8378 | 11 | 7 | SHELL.SHELL_Message, DSOUND (DirectSound VxD) 357Eh (device), SHELL._SHELL_ShellExecute, VKD.VKD_Local_Disable_Hot_Key |
| extra\[SND]_creative_sblive | 15 | 11 | MMSYSTEM.421, MMSYSTEM.514, MMSYSTEM.804, PERF 0048h (device) |
| extra\[SND]_creative_sbpci128 | 7 | 5 | IFSMGR 0040h (device), DSOUND (DirectSound VxD) 357Eh (device), PERF 0048h (device), SHELL.SHELL_Message |
| extra\[SND]_crystal_cs4280 | 24 | 18 | PERF 0048h (device), IFSMGR 0040h (device), DSOUND (DirectSound VxD) 357Eh (device), VMCPD 0011h (device) |
| extra\[SND]_crystal_cs462x | 22 | 17 | PERF 0048h (device), DSOUND (DirectSound VxD) 357Eh (device), VMCPD 0011h (device), CONFIGMG._CONFIGMG_Add_ID |
| extra\[SND]_ensoniq_ES1370 | 10 | 6 | DSOUND (DirectSound VxD) 357Eh (device), PERF 0048h (device), SHELL.SHELL_Message, VWIN32.VWIN32_SysErrorBox |
| extra\[SND]_trident_4dwave | 11 | 9 | DSOUND (DirectSound VxD) 357Eh (device), SHELL.SHELL_Message, VMCPD 0011h (device), VMM.Close_Boot_Log |
| extra\[SND]_via_vinyl_ac97 | 1 | 1 |  |
| extra\[SND]_zoltrix_av306 | 2 | 1 | PCCARD 097Ch (device), SHELL.SHELL_Message, VKD.VKD_Local_Disable_Hot_Key, VKD.VKD_Local_Enable_Hot_Key |
