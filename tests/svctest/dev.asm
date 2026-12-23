; DEVTEST.VXD - services of the devices next to the VMM that sound and
; display drivers of the driver packs link to: VDMAD, VTD, V86MMGR,
; PageSwap, VMCPD, VPOWERD, CONFIGMG, PERF and VDD
; (tests/svctest/devtest.c, docs/cleanroom/vxd-services.md, section 25;
; docs/cleanroom/vdd.md for the VDD).
; The same file runs on Windows 98 SE, as SVCTEST.VXD does; DEVTEST.COM
; (devdos.asm) asks for the verdict.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        bits    32

        extern  crit_init, init_complete, new_node, api, vga_seen, vga_old
        section .text

        global  DEVTEST_DDB
DEVTEST_DDB:
        dd      0                       ; DDB_Next
        dw      040Ah                   ; DDB_SDK_Version
        dw      7A5Ch                   ; DDB_Req_Device_Number
        db      1, 0                    ; version 1.0
        dw      0                       ; DDB_Flags
        db      'DEVTEST '              ; DDB_Name
        dd      0A0000000h              ; DDB_Init_Order: late
        dd      control                 ; DDB_Control_Proc
        dd      v86_api, v86_api        ; DDB_V86/PM_API_Proc
        dd      0, 0                    ; API CS:IPs
        dd      0                       ; DDB_Reference_Data
        dd      0, 0                    ; DDB_Service_Table_Ptr, _Size
        dd      0                       ; DDB_Win32_Service_Table
        dd      'verP'                  ; the DDK's 'Prev', as MASM stores it
        dd      50h                     ; DDB_Size
        dd      '1vsR', '2vsR', '3vsR'

control:
        cmp     eax, 0
        je      .crit
        cmp     eax, 2
        je      .complete
        cmp     eax, 22h                ; PNP_NEW_DEVNODE: EBX = node, EDX = load type
        je      .new
        clc
        ret
.new:   push    edx
        push    ebx
        call    new_node                ; EAX = a CONFIGRET
        add     esp, 8
        cmp     eax, 1                  ; carry when it is not 0
        cmc
        ret
.crit:  pushad
        call    crit_init
        popad
        clc
        ret
.complete:
        pushad
        call    init_complete
        popad
        clc
        ret

; EBX = VM, EBP = client registers
v86_api:
        pushad
        push    ebx
        push    ebp
        call    api
        add     esp, 8
        popad
        ret

; The VGA ports of the test: the VDD calls a taker with EAX = value,
; EBX = VM, ECX = type, EDX = port; it wants the byte read in AL.
        global  vga_own, vga_chain
vga_own:                                ; 3D0h-3D3h, which no VGA has: answers itself
        pushad
        push    esp
        call    vga_seen
        add     esp, 4
        popad
        stc                             ; means nothing here
        ret
vga_chain:                              ; the DAC's data, 3C9h: looks, then the VDD's own handler
        pushad
        push    esp
        call    vga_seen
        add     esp, 4
        popad
        jmp     [vga_old]

%include "svc.inc"

        RSVC    Get_Sys_VM_Handle, 03h
        RSVC    Get_Cur_VM_Handle, 01h
        RSVC    Get_Cur_Thread_Handle, 108h
        RSVC    Set_Global_Time_Out, 3Ch
        CALLB   timeout_cb, timeout
        CSVC    _PageAllocate, 53h
        CSVC    _PageFree, 55h
        CSVC    _PageReserve, 11Dh
        CSVC    _PageCommit, 11Eh
        CSVC    _CopyPageTable, 61h
        CSVC    _RegOpenKey, 148h
        CSVC    _RegCloseKey, 149h
        CSVC    _RegCreateKey, 14Ah
        CSVC    _RegDeleteKey, 14Bh
        CSVC    _RegQueryValueEx, 151h
        CSVC    _RegSetValueEx, 152h

        RSVC    VDMAD_Lock_DMA_Region, 09h, 4
        RSVC    VDMAD_Scatter_Lock, 0Bh, 4
        RSVC    VDMAD_Scatter_Unlock, 0Ch, 4
        RSVC    VDMAD_Get_EISA_Adr_Mode, 15h, 4
        RSVC    VDMAD_Set_EISA_Adr_Mode, 16h, 4

        RSVC    VTD_Get_Interrupt_Period, 02h, 5
        RSVC    VTD_Begin_Min_Int_Period, 03h, 5
        RSVC    VTD_End_Min_Int_Period, 04h, 5
        RSVC    VTD_Get_Real_Time, 07h, 5
        RSVC    VTD_Disable_Trapping, 05h, 5
        RSVC    VTD_Enable_Trapping, 06h, 5
        RSVC    VTD_Get_Date_And_Time, 08h, 5

        RSVC    V86MMGR_Set_Mapping_Info, 04h, 6
        RSVC    PageSwap_Test_IO_Valid, 06h, 7

        RSVC    VDD_Get_VM_Info, 10h, 0Ah
        RSVC    VDD_Takeover_VGA_Port, 13h, 0Ah

        RSVC    VMCPD_Get_Version, 00h, 11h
        RSVC    VMCPD_Get_Virt_State, 01h, 11h
        RSVC    VMCPD_Set_Virt_State, 02h, 11h
        RSVC    VMCPD_Get_CR0_State, 03h, 11h
        RSVC    VMCPD_Set_CR0_State, 04h, 11h
        RSVC    VMCPD_Get_Thread_State, 05h, 11h
        RSVC    VMCPD_Set_Thread_State, 06h, 11h

        RSVC    VPOWERD_Get_Version_r, 00h, 26h
        CSVC    _PCI_Read_Config, 01h, 43h
        CSVC    _PCI_Write_Config, 02h, 43h
        CSVC    _VPOWERD_Get_APM_BIOS_Version, 01h, 26h
        CSVC    _VPOWERD_Get_Power_Management_Level, 02h, 26h
        CSVC    _VPOWERD_Get_Power_Status, 07h, 26h
        CSVC    _VPOWERD_Register_Power_Handler, 0Ah, 26h
        CSVC    _VPOWERD_Deregister_Power_Handler, 0Bh, 26h
        CSVC    _VPOWERD_W32_Get_System_Power_Status, 0Ch, 26h

        CSVC    CM_Locate_DevNode, 02h, 33h
        CSVC    CM_Get_Child, 04h, 33h
        CSVC    CM_Get_Sibling, 05h, 33h
        CSVC    CM_Create_DevNode, 0Bh, 33h
        CSVC    CM_Query_Remove_SubTree, 0Ch, 33h
        CSVC    CM_Remove_SubTree, 0Dh, 33h
        CSVC    CM_Register_Device_Driver, 0Eh, 33h
        CSVC    CM_Query_Arbitrator_Free_Size, 12h, 33h
        CSVC    CM_Query_Arbitrator_Free_Data, 13h, 33h
        CSVC    CM_Add_Empty_Log_Conf, 18h, 33h
        CSVC    CM_Free_Log_Conf, 19h, 33h
        CSVC    CM_Get_First_Log_Conf, 1Ah, 33h
        CSVC    CM_Add_Res_Des, 1Ch, 33h
        CSVC    CM_Modify_Res_Des, 1Dh, 33h
        CSVC    CM_Free_Res_Des, 1Eh, 33h
        CSVC    CM_Get_Next_Res_Des, 1Fh, 33h
        CSVC    CM_Get_Res_Des_Data_Size, 21h, 33h
        CSVC    CM_Get_Res_Des_Data, 22h, 33h
        CSVC    CM_Create_Range_List, 24h, 33h
        CSVC    CM_Add_Range, 25h, 33h
        CSVC    CM_Delete_Range, 26h, 33h
        CSVC    CM_Test_Range_Available, 27h, 33h
        CSVC    CM_Dup_Range_List, 28h, 33h
        CSVC    CM_Free_Range_List, 29h, 33h
        CSVC    CM_Invert_Range_List, 2Ah, 33h
        CSVC    CM_Intersect_Range_List, 2Bh, 33h
        CSVC    CM_First_Range, 2Ch, 33h
        CSVC    CM_Next_Range, 2Dh, 33h
        CSVC    CM_Register_DevLoader, 32h, 33h
        CSVC    CM_Get_DevNode_Status, 36h, 33h
        CSVC    CM_Disable_DevNode, 40h, 33h
        CSVC    CM_Enable_DevNode, 41h, 33h
        CSVC    CM_Set_Bus_Info, 43h, 33h
        CSVC    CM_Get_Bus_Info, 44h, 33h
        CSVC    CM_Get_HW_Prof_Flags, 4Ah, 33h
        CSVC    CM_Set_HW_Prof_Flags, 4Bh, 33h
        CSVC    CM_Read_Registry_Log_Confs, 4Ch, 33h
        CSVC    CM_Add_ID, 55h, 33h
        CSVC    CM_Find_Range, 56h, 33h
        CSVC    CM_Merge_Range_List, 62h, 33h
        CSVC    CM_Substract_Range_List, 63h, 33h
        CSVC    CM_Set_DevNode_PowerState, 64h, 33h
        CSVC    CM_Get_DevNode_PowerState, 65h, 33h
        CSVC    CM_Set_DevNode_PowerCapabilities, 66h, 33h
        CSVC    CM_Get_DevNode_PowerCapabilities, 67h, 33h

        RSVC    PERF_Get_Version, 00h, 48h
        CSVC    PERF_Server_Register, 01h, 48h
        CSVC    PERF_Server_Deregister, 02h, 48h
        CSVC    PERF_Server_Add_Stat, 03h, 48h
        CSVC    PERF_Server_Remove_Stat, 04h, 48h
