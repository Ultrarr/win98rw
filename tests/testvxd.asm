; TESTVXD.VXD - a small static VxD that exercises the kernel's VMM services
; (see VXDTEST.COM). Built with NASM -f elf32 and tools/mkvxd.py. It is also
; the registry's driver for the Sound Blaster node that CONFIGMG makes from
; BLASTER (tests/drivers/TESTDRV.INF): it registers for the node through
; MMDEVLDR and checks the node's resources when CONFIG_START comes.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        bits    32

TESTVXD_ID      equ 7A57h

; VMM service numbers (Windows 98 VMM.VXD)
Get_VMM_Version         equ 00h
Get_Cur_VM_Handle       equ 01h
Get_Sys_VM_Handle       equ 03h
Test_Sys_VM_Handle      equ 04h
Call_When_VM_Returns    equ 0Dh
Hook_V86_Int_Chain      equ 41h
_HeapAllocate           equ 4Fh
_HeapFree               equ 51h
_Allocate_Device_CB_Area equ 0A7h
Install_IO_Handler      equ 96h
Get_Profile_Decimal_Int equ 0ABh
Out_Debug_String        equ 0C2h
Install_V86_Break_Point equ 09h
Remove_V86_Break_Point  equ 0Ah
Allocate_V86_Call_Back  equ 0Bh
Allocate_PM_Call_Back   equ 0Ch
Hook_Device_Service     equ 90h
_AllocateThreadDataSlot equ 0FFh
Simulate_Far_Call       equ 48h
Simulate_Far_Ret        equ 4Ah
Begin_Nest_V86_Exec     equ 82h
Exec_Int                equ 84h
Resume_Exec             equ 85h
End_Nest_Exec           equ 86h
Save_Client_State       equ 8Dh
Restore_Client_State    equ 8Eh
Exec_VxD_Int            equ 8Fh
List_Create             equ 9Bh
List_Allocate           equ 9Dh
List_Attach_Tail        equ 9Fh
List_Get_First          equ 0A3h
List_Get_Next           equ 0A4h
List_Remove_First       equ 0A5h
_CreateMutex            equ 101h
_EnterMutex             equ 12Eh
_LeaveMutex             equ 12Fh
_RegOpenKey             equ 148h
_RegCloseKey            equ 149h
_RegQueryValueEx        equ 151h
HKEY_LOCAL_MACHINE      equ 80000002h
Create_Semaphore        equ 25h
Destroy_Semaphore       equ 26h
Wait_Semaphore          equ 27h
Signal_Semaphore        equ 28h
Signal_Semaphore_No_Switch equ 131h
Enable_Local_Trapping   equ 98h
Disable_Local_Trapping  equ 9Ah
_Allocate_Global_V86_Data_Area equ 0A8h
_Allocate_Temp_V86_Data_Area equ 0A9h
_Free_Temp_V86_Data_Area equ 0AAh
_GetPhysPageInfo        equ 15Dh
_PageReserve            equ 11Dh
_PageCommit             equ 11Eh
_PageDecommit           equ 11Fh
_PageCommitPhys         equ 128h
_PageAllocate           equ 53h
_PageReAllocate         equ 54h
_PageFree               equ 55h
_PageLock               equ 56h
_PageUnLock             equ 57h
_PageGetSizeAddr        equ 58h
_CopyPageTable          equ 61h
_MapPhysToLinear        equ 6Ch
_Allocate_LDT_Selector  equ 78h
_Free_LDT_Selector      equ 79h
_GetDescriptor          equ 7Bh
Set_Global_Time_Out     equ 3Ch
Schedule_Global_Event   equ 0Eh
PR_SYSTEM               equ 80080000h
PC_WRITEABLE            equ 00020000h
PC_USER                 equ 00040000h
PC_INCR                 equ 40000000h
PAGELOCKEDIFDP          equ 100h

; VXDLDR (27h), V86MMGR (6), CONFIGMG (33h), MMDEVLDR (44Ah)
VXDLDR_ID               equ 27h
VXDLDR_GetVersion       equ 0
VXDLDR_LoadDevice       equ 1
VXDLDR_GetDeviceList    equ 5
V86MMGR_ID              equ 6
V86MMGR_Get_Version     equ 0
V86MMGR_Get_Xlat_Buff_State equ 0Ah
CONFIGMG_ID             equ 33h
CM_Get_Device_ID        equ 07h
CM_Get_First_Log_Conf   equ 1Ah
CM_Get_Next_Res_Des     equ 1Fh
CM_Get_Res_Des_Data     equ 22h
CM_Get_Alloc_Log_Conf   equ 3Bh
CM_Get_DevNode_Key_Size equ 3Ch
CM_Get_DevNode_Key       equ 3Dh
CM_Call_Enumerator_Function equ 54h
VDD_ID                  equ 0Ah
VDD_Get_Mini_Dispatch_Table equ 0Eh
VDD_Get_DISPLAYINFO     equ 14h
VDD_EnableDevice        equ 17h
Get_DDB                 equ 146h
MMDEVLDR_ID             equ 44Ah
MMDEVLDR_Register_Device_Driver equ 0
PNP_NEW_DEVNODE         equ 22h
DLVXD_LOAD_DRIVER       equ 2
CONFIG_START            equ 1
ALLOC_LOG_CONF          equ 2
ResType_IRQ             equ 4
CR_SUCCESS              equ 0
CR_DEFAULT              equ 1
CR_FAILURE              equ 13h
REF_DATA                equ 'TVXD'
; CMCONFIG (packed, 216 bytes): offsets of the fields we read
CMC_NumMemWindows       equ 0
CMC_MemBase             equ 2
CMC_MemLength           equ 38
CMC_NumIOPorts          equ 92
CMC_IOPortBase          equ 94
CMC_IOPortLength        equ 134
CMC_NumIRQs             equ 174
CMC_IRQRegisters        equ 176
CMC_NumDMAs             equ 190
CMC_DMALst              equ 192

; VPICD (device 3) and VDMAD (device 4) services
VPICD_ID                equ 3
VPICD_Get_Version       equ 00h
VPICD_Virtualize_IRQ    equ 01h
VPICD_Set_Int_Request   equ 02h
VPICD_Clear_Int_Request equ 03h
VPICD_Phys_EOI          equ 04h
VPICD_Convert_IRQ_To_Int equ 0Dh
VPICD_Force_Default_Behavior equ 11h
VDMAD_ID                equ 4
VDMAD_Get_Version       equ 00h
VDMAD_Lock_DMA_Region   equ 09h

%macro VMMCall 1
        int     20h
        dd      (1 << 16) | %1
%endmacro
%macro VMMJmp 1
        int     20h
        dd      (1 << 16) | 8000h | %1
%endmacro
%macro VxDCall 2
        int     20h
        dd      (%1 << 16) | %2
%endmacro

; Client_Reg_Struc offsets
Client_EDI      equ 00h
Client_ESI      equ 04h
Client_EBX      equ 10h
Client_EDX      equ 14h
Client_ECX      equ 18h
CB_Client_Pointer equ 8
Client_EAX      equ 1Ch
Client_EIP      equ 24h
Client_EFlags   equ 2Ch
Client_DS       equ 3Ch
CB_High_Linear  equ 04h
CB_VMID         equ 0Ch

        section .text
%ifdef SBUPDATE
        global  SBUPDATE_DDB
SBUPDATE_DDB:
%else
        global  TESTVXD_DDB
%endif
TESTVXD_DDB:
        dd      0                       ; DDB_Next
        dw      040Ah                   ; DDB_SDK_Version
        dw      TESTVXD_ID              ; DDB_Req_Device_Number
%ifdef SBUPDATE
        db      1, 1
        dw      0
        db      'SBUPDATE'
%else
        db      1, 0                    ; version 1.0
        dw      0                       ; DDB_Flags
        db      'TESTVXD '              ; DDB_Name
%endif
        dd      80000000h               ; DDB_Init_Order (undefined)
        dd      control                 ; DDB_Control_Proc
        dd      v86_api                 ; DDB_V86_API_Proc
        dd      0                       ; DDB_PM_API_Proc
        dd      0, 0                    ; API CS:IPs
        dd      0                       ; DDB_Reference_Data
        dd      services                ; DDB_Service_Table_Ptr
        dd      1                       ; DDB_Service_Table_Size
        dd      0                       ; DDB_Win32_Service_Table
        dd      'Prev'
        dd      50h                     ; DDB_Size
        dd      'Rsv1', 'Rsv2', 'Rsv3'

services:
        dd      get_version

; service 0: EAX = our version
get_version:
%ifdef SBUPDATE
        mov     eax, 0101h
%else
        mov     eax, 0100h
%endif
        ret

; EAX = message, EBX = VM handle, EBP = client registers
control:
        cmp     eax, 0
        je      sys_critical_init
        cmp     eax, 1
        je      device_init
        cmp     eax, 2
        je      init_complete
        cmp     eax, 3
        je      sys_vm_init
        cmp     eax, 7
        je      create_vm
        cmp     eax, 0Ch
        je      destroy_vm
        cmp     eax, PNP_NEW_DEVNODE
        je      new_devnode
        clc
        ret

sys_critical_init:
        push    ebx
        VMMCall Get_VMM_Version
        pop     ebx
        cmp     ah, 4
        jne     fail
        mov     [vmm_version], eax
        VMMCall Test_Sys_VM_Handle
        jnz     fail
        or      byte [stages], 1
        clc
        ret

device_init:
        mov     eax, 66h
        mov     esi, int66_hook
        VMMCall Hook_V86_Int_Chain
        jc      fail
        mov     edx, 1E0h
        mov     esi, io_hook
        VMMCall Install_IO_Handler
        jc      fail
        mov     edx, 1E0h               ; a second handler on the port must fail
        VMMCall Install_IO_Handler
        jnc     fail
        push    dword 1                 ; HEAPZEROINIT
        push    dword 300
        VMMCall _HeapAllocate
        add     esp, 8
        test    eax, eax
        jz      fail
        cmp     dword [eax + 296], 0
        jne     fail
        mov     dword [eax + 296], -1
        push    dword 0
        push    eax
        VMMCall _HeapFree
        add     esp, 8
        test    eax, eax
        jz      fail
        push    dword 0
        push    dword 16
        VMMCall _Allocate_Device_CB_Area
        add     esp, 8
        test    eax, eax
        jz      fail
        mov     [cb_offset], eax
        mov     eax, 1234               ; SYSTEM.INI [386Enh] TestKey=4321
        xor     esi, esi
        mov     edi, key
        VMMCall Get_Profile_Decimal_Int
        jc      fail
        cmp     eax, 4321
        jne     fail
        mov     eax, 1234               ; missing: CF and ZF set, EAX kept
        xor     esi, esi
        mov     edi, no_key
        VMMCall Get_Profile_Decimal_Int
        jnc     fail
        jnz     fail
        cmp     eax, 1234
        jne     fail
        call    reg_tests
        jc      fail
        call    nested_tests
        jc      fail
        call    svc_tests               ; results for V86 API AX=0Bh
        call    mini_vdd_bank
        or      byte [stages], 2
        clc
        ret

; As a display mini-VDD: GET_VDD_BANK, so that the main VDD keeps a 64 KiB
; VGA 4-plane area after the screen of a driver that calls
; VDD_DRIVER_REGISTER (W16BANK.DRV, HALTEST /B; docs/cleanroom/vdd.md)
mini_vdd_bank:
        VxDCall VDD_ID, VDD_Get_Mini_Dispatch_Table
        cmp     ecx, 2
        jb      .out
        mov     dword [edi + 4], get_vdd_bank
.out:   ret

; ECX = Client_ECX = the visible screen's bytes. Out: the area on the next
; 64 KiB bank boundary: ECX = its start, EAX = its bank (AH = page 0),
; EDX = its size
get_vdd_bank:
        add     ecx, 0FFFFh
        and     ecx, 0FFFF0000h
        mov     eax, ecx
        shr     eax, 16
        mov     edx, 10000h
        clc
        ret

; The registry (SYSTEM.REG written by DRVINST from TESTDRV.INF):
; HKLM\Software\win98rw\Test, Value = "Hello from TESTDRV.INF".
reg_tests:
        push    esi
        push    edi
        push    hkey
        push    reg_path
        push    HKEY_LOCAL_MACHINE
        VMMCall _RegOpenKey
        add     esp, 12
        test    eax, eax
        jnz     .bad
        mov     dword [reg_len], reg_buf_end - reg_buf
        push    reg_len
        push    reg_buf
        push    reg_type
        push    0
        push    reg_name
        push    dword [hkey]
        VMMCall _RegQueryValueEx
        add     esp, 24
        push    eax
        push    dword [hkey]
        VMMCall _RegCloseKey
        add     esp, 4
        pop     eax
        test    eax, eax
        jnz     .bad
        cmp     dword [reg_type], 1     ; REG_SZ
        jne     .bad
        cmp     dword [reg_len], reg_want_len
        jne     .bad
        mov     esi, reg_buf
        mov     edi, reg_want
        mov     ecx, reg_want_len
        cld
        repe    cmpsb
        jne     .bad
        pop     edi
        pop     esi
        clc
        ret
.bad:   pop     edi
        pop     esi
        stc
        ret

; Nested V86 execution, DOS calls with flat pointers, a V86 callback.
nested_tests:
        mov     edi, client_save
        VMMCall Save_Client_State
        VMMCall Begin_Nest_V86_Exec
        mov     eax, 12h                ; BIOS memory size, run in VM 1
        VMMCall Exec_Int
        movzx   eax, word [ebp + Client_EAX]
        mov     [conv_kb], eax
        VMMCall End_Nest_Exec
        mov     esi, client_save
        VMMCall Restore_Client_State

        mov     eax, 3000h              ; DOS version
        push    dword 21h
        VMMCall Exec_VxD_Int
        mov     [dos_major], al
        mov     eax, 3D00h              ; open C:\VXDTEST.COM, read 2 bytes
        mov     edx, file_name
        push    dword 21h
        VMMCall Exec_VxD_Int
        jc      .bad
        mov     ebx, eax
        mov     [handle], eax
        mov     eax, 3F00h
        mov     ecx, 2
        mov     edx, file_bytes
        push    dword 21h
        VMMCall Exec_VxD_Int
        jc      .bad
        cmp     ax, 2
        jne     .bad
        mov     ebx, [handle]
        mov     eax, 3E00h
        push    dword 21h
        VMMCall Exec_VxD_Int

        mov     esi, v86_callback
        mov     edx, 1234h
        VMMCall Allocate_V86_Call_Back
        jc      .bad
        mov     [callback], eax
        ; The callback calls this VxD inside the nested execution. After it
        ; CB_Client_Pointer names the client's registers again (DISKTSD.VXD
        ; reads it, where any event could have come during an Exec_Int).
        mov     edi, client_save
        VMMCall Save_Client_State
        VMMCall Begin_Nest_V86_Exec
        movzx   edx, word [callback]
        movzx   ecx, word [callback + 2]
        VMMCall Simulate_Far_Call
        VMMCall Resume_Exec
        movzx   eax, word [ebp + Client_EAX]
        VMMCall Get_Cur_VM_Handle
        cmp     [ebx + CB_Client_Pointer], ebp
        je      .named
        xor     eax, eax
.named: push    eax
        VMMCall End_Nest_Exec
        mov     esi, client_save
        VMMCall Restore_Client_State
        pop     eax
        cmp     eax, 1234h              ; what the callback stored
        jne     .bad
        clc
        ret
.bad:   stc
        ret

; V86 callback: AX = the reference data, then return to the caller
v86_callback:
        mov     [ebp + Client_EAX], dx
        VMMCall Simulate_Far_Ret
        ret

init_complete:
        call    call_self               ; twice: dynalink, then the patched call
        cmp     eax, 0100h
        jne     fail
        call    call_self
        cmp     eax, 0100h
        jne     fail
        VMMCall Get_Cur_VM_Handle
        mov     ecx, ebx
        xor     ebx, ebx
        call    jmp_cur_vm
        cmp     ebx, ecx
        jne     fail
        xor     ebx, ebx
        call    jmp_cur_vm
        cmp     ebx, ecx
        jne     fail
        mov     eax, 0                  ; lists: two nodes in order
        mov     ecx, 4
        VMMCall List_Create
        jc      fail
        VMMCall List_Allocate
        mov     dword [eax], 'A'
        VMMCall List_Attach_Tail
        VMMCall List_Allocate
        mov     dword [eax], 'B'
        VMMCall List_Attach_Tail
        VMMCall List_Get_First
        jz      fail
        cmp     dword [eax], 'A'
        jne     fail
        VMMCall List_Get_Next
        jz      fail
        cmp     dword [eax], 'B'
        jne     fail
        VMMCall List_Get_Next
        jnz     fail
        VMMCall List_Remove_First
        cmp     dword [eax], 'A'
        jne     fail
        push    dword 0
        push    dword 0
        VMMCall _CreateMutex
        add     esp, 8
        test    eax, eax
        jz      fail
        push    eax
        push    dword 0
        push    eax
        VMMCall _EnterMutex
        add     esp, 8
        VMMCall _LeaveMutex
        add     esp, 4
        call    pic_dma_init
        jc      fail
        call    hook_tests
        jc      fail
        mov     esi, msg_ready
        VMMCall Out_Debug_String
        or      byte [stages], 4
        clc
        ret

sys_vm_init:
        ; Keep a VxD selector across the DPMITEST runs before VXDTEST.
        push    dword 0
        push    dword 1
        push    dword 1234h
        push    dword 0F200h
        push    ebx
        VMMCall _Allocate_LDT_Selector
        add     esp, 20
        mov     [saved_sel], eax
        test    eax, eax
        jnz     .ok
        and     byte [svc_bits], ~40h
.ok:
        or      byte [stages], 8
        clc
        ret

create_vm:
        inc     dword [created]
        mov     eax, [cb_offset]        ; each VM's control block has our area
        mov     dword [ebx + eax], 0
        clc
        ret

destroy_vm:
        inc     dword [destroyed]
        clc
        ret

fail:   stc
        ret

; _LocalizeStackSprintf leaves the message on this stack; CF set if not
loc_test:
        push    ebp
        mov     ebp, esp
        mov     ecx, 'ecx '
        mov     edx, 'edx '
        push    dword loc_arg
        push    dword 0C0002h           ; 12 bytes of arguments, message 2
        push    dword loc_table
        VMMCall 159h
        lea     ebx, [esp + 8]
        cmp     eax, ebx
        jne     .bad
        cmp     dword [esp + 4], 10
        jne     .bad
        cmp     dword [eax], 'driv'
        jne     .bad
        cmp     dword [eax + 4], 'e D:'
        jne     .bad
        cmp     dword [eax + 7], ': x'  ; and the zero
        jne     .bad
        cmp     ecx, 'ecx '
        jne     .bad
        cmp     edx, 'edx '
        jne     .bad
        add     esp, [esp]              ; the text and the arguments
        cmp     esp, ebp
        jne     .bad
        pop     ebp
        clc
        ret
.bad:   mov     esp, ebp
        pop     ebp
        stc
        ret

; ---- services added from docs/cleanroom/vxd-services.md; each bit of
; svc_bits is one group that worked (VXDTEST wants all eight)
svc_tests:
        push    esi
        push    edi
        VxDCall VXDLDR_ID, VXDLDR_GetVersion
        jc      .ldr
        cmp     ah, 4
        jne     .ldr
        call    loc_test
        jc      .ldr
        or      byte [svc_bits], 1
.ldr:   mov     eax, 1                  ; VXDLDR_INIT_DEVICE
        mov     edx, no_file
        VxDCall VXDLDR_ID, VXDLDR_LoadDevice
        jnc     .sem
        cmp     eax, 3                  ; VXDLDR_ERR_FILE_OPEN_ERROR
        jne     .sem
        mov     eax, 1                  ; a static VxD is not for VXDLDR
        mov     edx, file_self
        VxDCall VXDLDR_ID, VXDLDR_LoadDevice
        jnc     .sem
        cmp     eax, 6                  ; VXDLDR_ERR_BAD_DEVICE_FILE
        jne     .sem
        VxDCall VXDLDR_ID, VXDLDR_GetDeviceList
        test    eax, eax                ; nothing loaded at run time yet
        jnz     .sem
        or      byte [svc_bits], 4
.sem:   call    sem_tests
        jc      .mmgr
        or      byte [svc_bits], 2
.mmgr:  VxDCall V86MMGR_ID, V86MMGR_Get_Version
        jc      .phys
        cmp     ah, 4
        jne     .phys
        VMMCall Get_Sys_VM_Handle
        mov     eax, ebx                ; 74h into a page, as on SE (EAPCI.VXD needs it)
        and     eax, 0FFFh
        cmp     eax, 74h
        jne     .phys
        VxDCall V86MMGR_ID, V86MMGR_Get_Xlat_Buff_State
        jc      .phys
        test    edx, edx
        jz      .phys
        cmp     ecx, edx                ; all free
        jne     .phys
        test    eax, 0FFFF0000h
        jnz     .phys
        or      byte [svc_bits], 8
.phys:  push    dword 0                 ; page 0 is RAM
        push    dword 1
        push    dword 0
        VMMCall _GetPhysPageInfo
        add     esp, 12
        cmp     eax, 2                  ; PHYSINFO_ALL
        jne     .temp
        push    dword 0                 ; the VGA window is not
        push    dword 1
        push    dword 0A0h
        VMMCall _GetPhysPageInfo
        add     esp, 12
        test    eax, eax                ; PHYSINFO_NONE
        jnz     .temp
        push    dword 0                 ; BIOS ROM and the first page above 1 MiB
        push    dword 2
        push    dword 0FFh
        VMMCall _GetPhysPageInfo
        add     esp, 12
        cmp     eax, 1                  ; PHYSINFO_SOME
        jne     .temp
        or      byte [svc_bits], 10h
.temp:  push    dword 0
        push    dword 256
        VMMCall _Allocate_Temp_V86_Data_Area
        add     esp, 8
        test    eax, eax
        jz      .done
        test    eax, 0FFF0000Fh         ; paragraph aligned, below 1 MiB
        jnz     .done
        mov     edi, eax
        xor     eax, eax
        mov     ecx, 64
        repe    scasd                   ; zero filled
        jne     .done
        push    dword 0                 ; only one at a time
        push    dword 16
        VMMCall _Allocate_Temp_V86_Data_Area
        add     esp, 8
        test    eax, eax
        jnz     .done
        VMMCall _Free_Temp_V86_Data_Area
        test    eax, eax
        jz      .done
        VMMCall _Free_Temp_V86_Data_Area
        test    eax, eax                ; nothing left to free
        jnz     .done
        or      byte [svc_bits], 20h
.done:  call    page_tests
        jc      .events
        call    device_map_tests
        jc      .events
        call    pci_tests
        jc      .events
        call    nt_tests
        jc      .events
        call    vmm_ddb_tests
        jc      .events
        call    gv86_tests
        jc      .events
        or      byte [svc_bits], 40h
.events:
        mov     edx, REF_DATA           ; a global event, then a time-out
        mov     esi, global_event       ; that wants it to have run
        VMMCall Schedule_Global_Event
        test    esi, esi
        jz      .out
        mov     eax, 20
        mov     edx, REF_DATA
        mov     esi, time_out
        VMMCall Set_Global_Time_Out
.out:   pop     edi
        pop     esi
        ret

global_event:
        cmp     edx, REF_DATA
        jne     .r
        mov     byte [event_ran], 1
.r:     ret

; bit 80h of svc_bits: the time-out came after the event, at least 20 ms
; after it was set, with the reference data
time_out:
        cmp     edx, REF_DATA
        jne     .r
        cmp     byte [event_ran], 1
        jne     .r
        or      byte [svc_bits], 80h
.r:     ret

; A Windows NT kernel function by number through INT 2Eh, as ATI's
; mini-VDDs call it: KeQueryPerformanceCounter (0ECh, bit 31 set as they
; set it) through a stub. It returns the PIT count in EDX:EAX and stores
; the frequency, 1193182, if it gets a pointer. The stub's caller gets
; control back with the argument removed (stdcall) and EBX, ESI, EDI and
; EBP as they were. CF set on failure.
nt_tests:
        push    ebx
        push    esi
        push    edi
        push    ebp
        mov     dword [nt_freq], 0DEADBEEFh
        mov     dword [nt_freq + 4], 0DEADBEEFh
        mov     ebx, 11111111h
        mov     esi, 22222222h
        mov     edi, 33333333h
        mov     ebp, 44444444h
        mov     [nt_esp], esp
        push    dword nt_freq
        call    nt_qpc
        cmp     esp, [nt_esp]
        jne     .bad
        cmp     ebx, 11111111h
        jne     .bad
        cmp     esi, 22222222h
        jne     .bad
        cmp     edi, 33333333h
        jne     .bad
        cmp     ebp, 44444444h
        jne     .bad
        cmp     dword [nt_freq], 1193182
        jne     .bad
        cmp     dword [nt_freq + 4], 0
        jne     .bad
        mov     esi, eax                ; the first count
        mov     edi, edx
        push    dword 0                 ; no frequency wanted
        call    nt_qpc
        cmp     esp, [nt_esp]
        jne     .bad
        sub     eax, esi                ; the count does not go back
        sbb     edx, edi
        jc      .bad
        pop     ebp
        pop     edi
        pop     esi
        pop     ebx
        clc
        ret
.bad:   mov     esp, [nt_esp]
        pop     ebp
        pop     edi
        pop     esi
        pop     ebx
        stc
        ret

; Global V86 data during initialisation (G06): GVDAInquire takes nothing,
; GVDAPageAlign | GVDAZeroInit gives a zeroed page below 1 MiB, GVDADWordAlign
; a dword aligned block, the free size shrinks by what was taken, and no
; block while a temporary one is held. gv86_page keeps a signature that
; the V86 API (AX=0Bh) finds again once DOS runs.
GVDA_DWORD   equ 002h
GVDA_PAGE    equ 008h
GVDA_ZERO    equ 200h
GVDA_INQUIRE equ 800h
gv86_tests:
        push    edi
        push    dword GVDA_INQUIRE      ; the largest block, nothing taken
        push    dword 0
        VMMCall _Allocate_Global_V86_Data_Area
        add     esp, 8
        cmp     eax, 2 * 4096
        jb      .bad
        mov     [gv86_free], eax
        push    dword GVDA_INQUIRE
        push    dword 0
        VMMCall _Allocate_Global_V86_Data_Area
        add     esp, 8
        cmp     eax, [gv86_free]
        jne     .bad
        push    dword GVDA_PAGE | GVDA_ZERO
        push    dword 4096
        VMMCall _Allocate_Global_V86_Data_Area
        add     esp, 8
        test    eax, 0FFF00FFFh         ; page aligned, below 1 MiB
        jnz     .bad
        test    eax, eax
        jz      .bad
        mov     [gv86_page], eax
        mov     edi, eax
        xor     eax, eax
        mov     ecx, 1024
        repe    scasd                   ; zero filled
        jne     .bad
        mov     edi, [gv86_page]
        mov     dword [edi], 'G06!'
        mov     dword [edi + 4092], 'G06!'
        push    dword GVDA_DWORD
        push    dword 6
        VMMCall _Allocate_Global_V86_Data_Area
        add     esp, 8
        test    eax, eax
        jz      .bad
        test    eax, 0FFF00003h
        jnz     .bad
        push    dword GVDA_INQUIRE
        push    dword 0
        VMMCall _Allocate_Global_V86_Data_Area
        add     esp, 8
        add     eax, 4096 + 6
        cmp     eax, [gv86_free]
        ja      .bad
        push    dword 0                 ; with a temporary block: none
        push    dword 16
        VMMCall _Allocate_Temp_V86_Data_Area
        add     esp, 8
        test    eax, eax
        jz      .bad
        push    dword 0
        push    dword 16
        VMMCall _Allocate_Global_V86_Data_Area
        add     esp, 8
        mov     edi, eax
        VMMCall _Free_Temp_V86_Data_Area
        test    edi, edi
        jnz     .bad
        pop     edi
        clc
        ret
.bad:   mov     dword [gv86_page], 0
        pop     edi
        stc
        ret

; After initialisation (V86 API AX=0Bh): no new block; the page still
; holds its signature after the DOS programs before VXDTEST (VMTEST among
; them): the loader's resident part kept it, DOS did not get it back
gv86_late:
        push    dword 0
        push    dword 16
        VMMCall _Allocate_Global_V86_Data_Area
        add     esp, 8
        test    eax, eax
        jnz     .bad
        mov     eax, [gv86_page]
        test    eax, eax
        jz      .bad
        cmp     dword [eax], 'G06!'
        jne     .bad
        cmp     dword [eax + 4092], 'G06!'
        jne     .bad
        clc
        ret
.bad:   stc
        ret

nt_qpc: mov     eax, 800000ECh
        int     2Eh
        ud2                             ; never reached: the call returns to nt_qpc's caller

; Test VDD_Get_DISPLAYINFO independently of the Win16 PM entry, then
; read the PCI class across a dword boundary if there is a display node.
pci_tests:
        VMMCall Get_Sys_VM_Handle
        mov     dword [display_info], -1
        mov     eax, display_info
        mov     edi, other_info         ; the service uses EAX, leaves this alone
        mov     ecx, 33
        VxDCall VDD_ID, VDD_Get_DISPLAYINFO
        jnc     .bad
        cmp     eax, -1
        jne     .bad
        cmp     dword [display_info], -1
        jne     .bad
        mov     word [display_info + 50], -1
        mov     eax, display_info
        mov     edi, other_info
        mov     ecx, 50
        VxDCall VDD_ID, VDD_Get_DISPLAYINFO
        jc      .bad
        test    eax, eax
        jnz     .bad
        cmp     word [display_info], 50
        jne     .bad
        cmp     word [display_info + 50], -1
        jne     .bad
        cmp     word [other_info], 0
        jne     .bad
        mov     word [display_info + 74], -1
        mov     eax, display_info
        xor     edi, edi                ; as in the ATI mini-VDD
        mov     ecx, 74
        VxDCall VDD_ID, VDD_Get_DISPLAYINFO
        jc      .bad
        test    eax, eax
        jnz     .bad
        cmp     word [display_info], 74
        jne     .bad
        movzx   eax, word [display_info + 24]
        cmp     [display_info + 66], eax
        jne     .bad
        movzx   eax, word [display_info + 26]
        cmp     [display_info + 70], eax
        jne     .bad
        cmp     word [display_info + 74], -1
        jne     .bad
        cmp     byte [display_info + 8], 0
        je      .bad
        cmp     byte [display_info + 23], 0
        jne     .bad
        ; no monitor devnode: both monitor flags and no refresh bounds. With
        ; one, but no RefreshRate from a driver: not valid, disabled by the
        ; user (180h, or 380h without sync ranges) and no bounds either
        mov     ax, [display_info + 2]
        cmp     dword [display_info + 44], 0
        jne     .mon
        cmp     ax, 0C0h
        jne     .bad
        jmp     .rates
.mon:   test    ax, 80h
        jz      .mode                   ; valid: a driver with RefreshRate -1
        test    ax, 40h
        jnz     .bad
.rates: cmp     word [display_info + 34], 0
        jne     .bad
.mode:
        cmp     dword [display_info + 4], 0
        je      .ok
        ; VDD_EnableDevice(display node, FFh) returns the mask
        push    dword 0FFh
        push    dword [display_info + 4]
        VxDCall VDD_ID, VDD_EnableDevice
        add     esp, 8
        cmp     eax, 0FFh
        jne     .bad
        mov     dword [pci_data + 4], -1
        push    dword 0
        push    dword 5
        push    dword pci_data
        push    dword 7
        push    dword 0                 ; PCI_ENUM_FUNC_GET_DEVICE_INFO
        push    dword [display_info + 4]
        VxDCall CONFIGMG_ID, CM_Call_Enumerator_Function
        add     esp, 24
        test    eax, eax
        jnz     .bad
        cmp     dword [pci_data + 4], 0FFFFFF03h  ; class 03, guard intact
        jne     .bad
        call    pci_write_tests
        jc      .bad
        ; When BAR0 holds an assigned memory range, the first memory
        ; window in CMCONFIG must start there and have a nonzero size.
        push    dword 0
        push    dword 4
        push    dword pci_data
        push    dword 10h               ; BAR0
        push    dword 0
        push    dword [display_info + 4]
        VxDCall CONFIGMG_ID, CM_Call_Enumerator_Function
        add     esp, 24
        test    eax, eax
        jnz     .bad
        test    byte [pci_data], 1      ; I/O BAR
        jnz     .boundary
        and     dword [pci_data], -16
        jz      .boundary
        push    dword 0
        push    dword [display_info + 4]
        push    cmconfig
        VxDCall CONFIGMG_ID, CM_Get_Alloc_Log_Conf
        add     esp, 12
        test    eax, eax
        jnz     .bad
        cmp     word [cmconfig + CMC_NumMemWindows], 0
        je      .bad
        mov     eax, [pci_data]
        cmp     eax, [cmconfig + CMC_MemBase]
        jne     .bad
        cmp     dword [cmconfig + CMC_MemLength], 0
        je      .bad
.boundary:
        push    dword 0
        push    dword 2
        push    dword pci_data
        push    dword 255               ; crosses the end of PCI config space
        push    dword 0
        push    dword [display_info + 4]
        VxDCall CONFIGMG_ID, CM_Call_Enumerator_Function
        add     esp, 24
        test    eax, eax
        jz      .bad
.ok:    clc
        ret
.bad:   stc
        ret

; The display's command register has I/O, memory and bus master on.
; So has every other PCI function: Windows 98 SE turns bus mastering on
; in all of them, the host bridge (bus 0, device 0) included.
; PCI_ENUM_FUNC_SET_DEVICE_INFO writes the cache line size byte alone:
; write 08h, read the dword back, then restore the old byte.
pci_write_tests:
        mov     dx, 0CF8h
        in      eax, dx
        push    eax
        mov     eax, 80000004h          ; bus 0, device 0, function 0, command
        out     dx, eax
        mov     dl, 0FCh
        in      ax, dx
        mov     dl, 0F8h
        mov     cx, ax
        pop     eax
        out     dx, eax
        cmp     cx, 0FFFFh              ; no host bridge there
        je      .host_done
        test    cl, 4
        jz      .bad
.host_done:
        push    dword 0
        push    dword 2
        push    dword pci_data
        push    dword 4                 ; command
        push    dword 0
        push    dword [display_info + 4]
        VxDCall CONFIGMG_ID, CM_Call_Enumerator_Function
        add     esp, 24
        test    eax, eax
        jnz     .bad
        mov     al, [pci_data]
        and     al, 7
        cmp     al, 7
        jne     .bad
        push    dword 0
        push    dword 4
        push    dword pci_data
        push    dword 0Ch
        push    dword 0
        push    dword [display_info + 4]
        VxDCall CONFIGMG_ID, CM_Call_Enumerator_Function
        add     esp, 24
        test    eax, eax
        jnz     .bad
        mov     eax, [pci_data]
        mov     [pci_data + 4], eax     ; the old dword
        mov     byte [pci_data], 8
        push    dword 0
        push    dword 1
        push    dword pci_data
        push    dword 0Ch
        push    dword 1                 ; PCI_ENUM_FUNC_SET_DEVICE_INFO
        push    dword [display_info + 4]
        VxDCall CONFIGMG_ID, CM_Call_Enumerator_Function
        add     esp, 24
        test    eax, eax
        jnz     .bad
        push    dword 0
        push    dword 4
        push    dword pci_data
        push    dword 0Ch
        push    dword 0
        push    dword [display_info + 4]
        VxDCall CONFIGMG_ID, CM_Call_Enumerator_Function
        add     esp, 24
        test    eax, eax
        jnz     .bad
        mov     eax, [pci_data + 4]
        mov     al, 8
        cmp     [pci_data], eax         ; only byte 0Ch changed
        jne     .bad
        mov     al, [pci_data + 4]
        mov     [pci_data], al
        push    dword 0
        push    dword 1
        push    dword pci_data
        push    dword 0Ch
        push    dword 1
        push    dword [display_info + 4]
        VxDCall CONFIGMG_ID, CM_Call_Enumerator_Function
        add     esp, 24
        test    eax, eax
        jnz     .bad
        clc
        ret
.bad:   stc
        ret

; Get_DDB for device 1 returns the VMM's DDB, whose service table covers
; the GART services (1ADh-1B2h). _GetVxDName names the entry of
; _GARTReserve after the VMM module, as Windows 98 SE does: ATI's
; mini-VDDs report AGP to their display driver only then.
vmm_ddb_tests:
        push    edi
        mov     eax, 1
        xor     edi, edi
        VMMCall Get_DDB
        pop     edi
        test    ecx, ecx
        jz      .bad
        cmp     dword [ecx + 0Ch], 'VMM '
        jne     .bad
        cmp     word [ecx + 6], 1
        jne     .bad
        cmp     dword [ecx + 34h], 1B3h
        jb      .bad
        mov     eax, [ecx + 30h]
        mov     eax, [eax + 4 * 1AEh]
        test    eax, eax
        jz      .bad
        mov     dword [id_buf], 0
        push    dword id_buf
        push    eax
        VMMCall 17Eh                    ; _GetVxDName
        add     esp, 8
        cmp     eax, id_buf
        jne     .bad
        cmp     dword [id_buf], 'VMM('
        jne     .bad
        clc
        ret
.bad:   stc
        ret

; Ask for device addresses only. Never touch the mapped memory.
device_map_tests:
        push    ebx
        call    .pair
        test    eax, eax
        jz      .bad
        mov     ebx, eax
        call    .pair
        cmp     eax, ebx
        jne     .bad
        push    dword 0
        push    dword 0C00h             ; unaligned, ends at the same boundary
        push    dword 0E2001400h
        VMMCall _MapPhysToLinear
        add     esp, 12
        add     ebx, 1400h
        cmp     eax, ebx
        jne     .bad
        push    dword 0
        push    dword 0                 ; no bytes: still an address
        push    dword 0E2001000h
        VMMCall _MapPhysToLinear
        add     esp, 12
        sub     ebx, 400h
        cmp     eax, ebx
        jne     .bad
        push    dword 0
        push    dword 0C01h             ; needs one byte of a third page
        push    dword 0E2001400h
        VMMCall _MapPhysToLinear
        add     esp, 12
        test    eax, eax
        jz      .bad
        add     eax, 0C00h
        test    eax, 0FFFh
        jnz     .bad
        shr     eax, 12
        push    dword 0
        push    dword pte_buf
        push    dword 1
        push    eax
        VMMCall _CopyPageTable
        add     esp, 16
        test    eax, eax
        jz      .bad
        mov     eax, [pte_buf]
        and     eax, 0FFFFF001h
        cmp     eax, 0E2002001h
        jne     .bad
        pop     ebx
        clc
        ret
.bad:   pop     ebx
        stc
        ret
.pair:  push    dword 0
        push    dword 2000h
        push    dword 0E2000000h
        VMMCall _MapPhysToLinear
        add     esp, 12
        ret

; _PageReserve two pages, _PageCommit them (zeroed, writable), put the
; text screen's frame at the first with _PageCommitPhys, read its entry
; with _CopyPageTable, _PageDecommit and _PageFree. CF on failure.
page_tests:
        push    ebx
        ; maxPhys 100000h pages is all of 4 GiB: ATI's Radeon mini-VDD
        ; asks so with PAGEUSEALIGN | PAGEFIXED (an overflow refused it)
        push    dword 0Ah
        push    dword pte_buf
        push    dword 100000h
        times 3 push dword 0
        push    dword 1                 ; PG_SYS
        push    dword 1
        VMMCall _PageAllocate
        add     esp, 32
        test    eax, eax
        jz      .bad
        push    dword 0
        push    eax
        VMMCall _PageFree
        add     esp, 8
        test    eax, eax
        jz      .bad
        ; PG_VM blocks are usable immediately. A display mini-VDD can
        ; then replace a single page without losing its neighbour.
        VMMCall Get_Cur_VM_Handle
        push    dword PAGELOCKEDIFDP
        times 4 push dword 0
        push    ebx
        push    dword 0                 ; PG_VM
        push    dword 2
        VMMCall _PageAllocate
        add     esp, 32
        test    eax, eax
        jz      .bad
        cmp     eax, edx
        jne     .bad
        mov     ebx, eax
        mov     dword [ebx], 'KEEP'
        mov     dword [ebx + 4096], 'PAGE'
        push    dword PC_WRITEABLE | PC_USER
        push    dword 0B8h              ; borrow the text screen, read only
        push    dword 1
        shr     eax, 12
        inc     eax
        push    eax
        VMMCall _PageCommitPhys
        add     esp, 16
        test    eax, eax
        jz      .bad
        mov     eax, [0B8000h]
        cmp     [ebx + 4096], eax
        jne     .bad
        cmp     dword [ebx], 'KEEP'
        jne     .bad
        push    dword 0
        push    dword pte_buf
        push    dword 1
        mov     eax, ebx
        shr     eax, 12
        inc     eax
        push    eax
        VMMCall _CopyPageTable
        add     esp, 16
        mov     eax, [pte_buf]
        and     eax, 0FFFFF007h
        cmp     eax, 0B8007h
        jne     .bad
        push    dword 0                 ; spans the end of the block
        push    dword 0B8h
        push    dword 2
        mov     eax, ebx
        shr     eax, 12
        inc     eax
        push    eax
        VMMCall _PageCommitPhys
        add     esp, 16
        test    eax, eax
        jnz     .bad
        push    dword 0                 ; do not copy device pages as RAM
        push    dword 3
        push    ebx
        VMMCall _PageReAllocate
        add     esp, 12
        or      eax, edx
        jnz     .bad
        push    dword 0
        push    ebx
        VMMCall _PageGetSizeAddr
        add     esp, 8
        cmp     eax, 2
        jne     .bad
        cmp     edx, ebx
        jne     .bad
        push    dword 0
        push    ebx
        VMMCall _PageFree
        add     esp, 8
        test    eax, eax
        jz      .bad
        push    dword 0
        push    ebx
        VMMCall _PageGetSizeAddr
        add     esp, 8
        or      eax, edx
        jnz     .bad

        ; PG_SYS block. Our VMM supports clients writing through
        ; the handle as well as through the returned linear address.
        push    dword 89h
        times 5 push dword 0
        push    dword 1
        push    dword 1
        VMMCall _PageAllocate
        add     esp, 32
        test    eax, eax
        jz      .bad
        cmp     eax, edx
        jne     .bad
        mov     ebx, eax
        mov     dword [ebx], 'PAGE'
        mov     dword [ebx + 4], 'DATA'
        push    dword 1                 ; PAGEZEROINIT
        push    dword 2
        push    ebx
        VMMCall _PageReAllocate
        add     esp, 12
        test    eax, eax
        jz      .bad
        mov     ebx, eax
        push    dword 0
        push    ebx
        VMMCall _PageGetSizeAddr
        add     esp, 8
        cmp     eax, 2
        jne     .bad
        cmp     edx, ebx
        jne     .bad
        cmp     dword [edx], 'PAGE'
        jne     .bad
        cmp     dword [edx + 4], 'DATA'
        jne     .bad
        push    dword 40000000h         ; PAGEMAPGLOBAL
        push    dword 1                 ; second page
        push    dword 1
        push    ebx
        VMMCall _PageLock
        add     esp, 16
        lea     edx, [ebx + 4096]
        cmp     eax, edx
        jne     .bad
        cmp     dword [eax], 0
        jne     .bad
        push    dword 0
        push    dword 1
        push    dword 1
        push    ebx
        VMMCall _PageUnLock
        add     esp, 16
        push    dword 0
        push    ebx
        VMMCall _PageFree
        add     esp, 8
        test    eax, eax
        jz      .bad
        push    dword 0
        push    ebx
        VMMCall _PageGetSizeAddr
        add     esp, 8
        or      eax, edx
        jnz     .bad

        push    dword 0
        push    dword 2
        push    dword PR_SYSTEM
        VMMCall _PageReserve
        add     esp, 12
        cmp     eax, -1
        je      .bad
        mov     ebx, eax
        push    dword PC_WRITEABLE
        push    dword 0
        push    dword 1                 ; PD_ZEROINIT
        push    dword 2
        shr     eax, 12
        push    eax
        VMMCall _PageCommit
        add     esp, 20
        test    eax, eax
        jz      .bad
        cmp     dword [ebx + 4096], 0
        jne     .bad
        mov     dword [ebx + 4096], 'PAGE'
        cmp     dword [ebx + 4096], 'PAGE'
        jne     .bad
        push    dword PC_WRITEABLE | PC_INCR
        push    dword 0B8h
        push    dword 1
        mov     eax, ebx
        shr     eax, 12
        push    eax
        VMMCall _PageCommitPhys
        add     esp, 16
        test    eax, eax
        jz      .bad
        mov     eax, [0B8000h]
        cmp     [ebx], eax
        jne     .bad
        push    dword 0
        push    dword pte_buf
        push    dword 1
        mov     eax, ebx
        shr     eax, 12
        push    eax
        VMMCall _CopyPageTable
        add     esp, 16
        test    eax, eax
        jz      .bad
        mov     eax, [pte_buf]
        and     eax, 0FFFFF001h
        cmp     eax, 0B8001h
        jne     .bad
        push    dword 0
        push    dword 2
        mov     eax, ebx
        shr     eax, 12
        push    eax
        VMMCall _PageDecommit
        add     esp, 12
        test    eax, eax
        jz      .bad
        push    dword 0
        push    ebx
        VMMCall _PageFree
        add     esp, 8
        test    eax, eax
        jz      .bad
        pop     ebx
        clc
        ret
.bad:   pop     ebx
        stc
        ret

; Semaphores that never block: a lock with one token, and a completion
; signalled before it is waited for. CF on failure.
sem_tests:
        mov     ecx, 1
        VMMCall Create_Semaphore
        jc      .bad
        test    eax, eax
        jz      .bad
        mov     [sem], eax
        xor     ecx, ecx
        VMMCall Wait_Semaphore          ; takes the token
        mov     eax, [sem]
        VMMCall Signal_Semaphore_No_Switch
        mov     eax, [sem]
        xor     ecx, ecx
        VMMCall Wait_Semaphore
        mov     eax, [sem]
        VMMCall Signal_Semaphore
        mov     eax, [sem]
        VMMCall Destroy_Semaphore
        xor     ecx, ecx
        VMMCall Create_Semaphore
        jc      .bad
        mov     [sem], eax
        VMMCall Signal_Semaphore        ; completion first ...
        mov     eax, [sem]
        mov     ecx, 1                  ; BLOCK_SVC_INTS
        VMMCall Wait_Semaphore          ; ... so the wait returns at once
        mov     eax, [sem]
        VMMCall Destroy_Semaphore
        clc
        ret
.bad:   stc
        ret

; PNP_NEW_DEVNODE: EBX = devnode, EDX = load type. Recognise the display
; node from VDD. Only the sound node needs an MMDEVLDR config handler.
new_devnode:
        cmp     edx, DLVXD_LOAD_DRIVER
        jne     .no
        test    ebx, ebx
        jz      .no
        cmp     ebx, [display_info + 4]
        je      .display
        mov     [devnode], ebx
        or      byte [pnp_bits], 1
        mov     eax, ebx
        mov     ebx, config_handler
        mov     ecx, REF_DATA
        VxDCall MMDEVLDR_ID, MMDEVLDR_Register_Device_Driver
        or      byte [pnp_bits], 2
        jmp     .ok
.display:
        ; VDDTEST.INF installs DEFAULT\drv for this node. Check that
        ; even the reply from before PNP_NEW_DEVNODE named the .DRV.
        cmp     dword [display_info + 8], 'w16d'
        jne     .no
        cmp     dword [display_info + 12], 'isp.'
        jne     .no
        cmp     dword [display_info + 16], 'drv'
        jne     .no
        mov     esi, msg_display
        VMMCall Out_Debug_String
%ifdef VDDFAIL                          ; VDDFAIL.VXD: a mini-VDD that crashes here
        mov     edi, 0FFFFFFF0h
        mov     eax, [edi]
%endif
.ok:    mov     eax, CR_SUCCESS
        clc
        ret
.no:    mov     eax, CR_FAILURE
        stc
        ret

; CONFIGRET config_handler(func, subfunc, devnode, refdata, flags), cdecl
config_handler:
        push    ebp
        mov     ebp, esp
        push    ebx
        push    esi
        push    edi
        mov     eax, CR_DEFAULT
        cmp     dword [ebp + 8], CONFIG_START
        jne     .ret
        mov     eax, CR_FAILURE
        mov     ecx, [ebp + 16]
        cmp     ecx, [devnode]
        jne     .ret
        cmp     dword [ebp + 20], REF_DATA
        jne     .ret
        or      byte [pnp_bits], 4
        call    check_config
        mov     eax, CR_SUCCESS
.ret:   pop     edi
        pop     esi
        pop     ebx
        pop     ebp
        ret

; The node's allocated resources (CM_Get_Alloc_Log_Conf), its name and its
; IRQ resource descriptor. Sets pnp_bits 8, 10h and 20h.
check_config:
        push    dword 0                 ; CM_GET_ALLOC_LOG_CONF_ALLOC
        push    dword [devnode]
        push    cmconfig
        VxDCall CONFIGMG_ID, CM_Get_Alloc_Log_Conf
        add     esp, 12
        test    eax, eax
        jnz     .name
        cmp     word [cmconfig + CMC_NumIOPorts], 1
        jb      .name
        cmp     word [cmconfig + CMC_IOPortLength], 16
        jne     .name
        cmp     word [cmconfig + CMC_NumIRQs], 1
        jb      .name
        cmp     word [cmconfig + CMC_NumDMAs], 2
        jb      .name
        mov     ax, [cmconfig + CMC_IOPortBase]
        mov     [res_io], ax
        mov     al, [cmconfig + CMC_IRQRegisters]
        mov     [res_irq], al
        mov     ax, [cmconfig + CMC_DMALst]
        mov     [res_dma], ax
        or      byte [pnp_bits], 8
.name:  push    dword 0
        push    dword id_buf_end - id_buf
        push    id_buf
        push    dword [devnode]
        VxDCall CONFIGMG_ID, CM_Get_Device_ID
        add     esp, 16
        test    eax, eax
        jnz     .irq
        mov     esi, id_buf
        mov     edi, sb_id
        mov     ecx, sb_id_len
        cld
        repe    cmpsb
        jne     .irq
        ; An exact fit keeps the final character, no NUL or guard write.
        mov     word [id_buf + sb_id_len - 2], 0A5A5h
        push    dword 0
        push    dword sb_id_len - 1
        push    id_buf
        push    dword [devnode]
        VxDCall CONFIGMG_ID, CM_Get_Device_ID
        add     esp, 16
        test    eax, eax
        jnz     .irq
        cmp     word [id_buf + sb_id_len - 2], 0A530h
        jne     .irq
        ; Hardware path Enum\<id>\<subkey> longer than 160 bytes.
        push    dword 0
        push    long_subkey
        push    dword [devnode]
        push    key_size
        VxDCall CONFIGMG_ID, CM_Get_DevNode_Key_Size
        add     esp, 16
        test    eax, eax
        jnz     .irq
        cmp     dword [key_size], long_key_len
        jne     .irq
        mov     word [key_buf + long_key_len - 2], 0A5A5h
        push    dword 0
        push    dword long_key_len - 1
        push    key_buf
        push    long_subkey
        push    dword [devnode]
        VxDCall CONFIGMG_ID, CM_Get_DevNode_Key
        add     esp, 20
        cmp     eax, 1Ah                ; CR_BUFFER_SMALL, full prefix
        jne     .irq
        cmp     word [key_buf + long_key_len - 2], 0A558h
        jne     .irq
        or      byte [pnp_bits], 10h
.irq:   push    dword ALLOC_LOG_CONF
        push    dword [devnode]
        push    log_conf
        VxDCall CONFIGMG_ID, CM_Get_First_Log_Conf
        add     esp, 12
        test    eax, eax
        jnz     .ret
        push    dword 0
        push    dword 0
        push    dword ResType_IRQ
        push    dword [log_conf]
        push    res_des
        VxDCall CONFIGMG_ID, CM_Get_Next_Res_Des
        add     esp, 20
        test    eax, eax
        jnz     .ret
        push    dword 0
        push    dword 8
        push    irq_des
        push    dword [res_des]
        VxDCall CONFIGMG_ID, CM_Get_Res_Des_Data
        add     esp, 16
        test    eax, eax
        jnz     .ret
        movzx   ecx, word [irq_des + 2] ; IRQD_Alloc_Num
        cmp     cl, [res_irq]
        jne     .ret
        bt      word [irq_des + 4], cx  ; IRQD_Req_Mask
        jnc     .ret
        or      byte [pnp_bits], 20h
.ret:   ret

; Hook_Device_Service on our own service 0 (the hook adds 1 to what the
; original returns), a PM callback and a thread data slot.
hook_tests:
        mov     eax, (TESTVXD_ID << 16) | 0
        mov     esi, svc0_hook
        VMMCall Hook_Device_Service
        jc      .bad
        mov     [svc0_prev], esi
        call    call_self
        cmp     eax, 0101h
        jne     .bad
        mov     esi, pm_cb
        xor     edx, edx
        VMMCall Allocate_PM_Call_Back
        jc      .bad
        test    eax, eax
        jz      .bad
        VMMCall _AllocateThreadDataSlot
        test    eax, eax
        jz      .bad
        clc
        ret
.bad:   stc
        ret
svc0_hook:
        call    [svc0_prev]
        inc     eax
        ret
pm_cb:  ret

; V86 breakpoint (V86 API AX=9, BX:CX = address): AX=4242h, skip the byte.
bp_hit: mov     word [ebp + Client_EAX], 4242h
        inc     word [ebp + Client_EIP]
        VMMCall Remove_V86_Break_Point
        ret

; VPICD: virtualize IRQ 8 (the RTC); VXDTEST makes it tick. VDMAD: the
; physical address of a heap block.
pic_dma_init:
        VxDCall VPICD_ID, VPICD_Get_Version
        cmp     ecx, 15
        jne     .bad
        mov     eax, 8
        VMMCall Get_Cur_VM_Handle
        VxDCall VPICD_ID, VPICD_Convert_IRQ_To_Int
        cmp     eax, 70h
        jne     .bad
        VxDCall VDMAD_ID, VDMAD_Get_Version
        jc      .bad
        push    dword 0
        push    dword 64
        VMMCall _HeapAllocate
        add     esp, 8
        test    eax, eax
        jz      .bad
        mov     esi, eax
        mov     ecx, 64
        xor     edx, edx
        VxDCall VDMAD_ID, VDMAD_Lock_DMA_Region
        jc      .bad
        add     edx, 0C0000000h         ; our heap is the kernel's view of memory
        cmp     edx, esi
        jne     .bad
        clc
        ret
.bad:   stc
        ret

; V86 API AX=7: take IRQ 8 (a second Virtualize_IRQ must be refused);
; AX=8: give it back. CF = 1 on failure.
irq8_take:
        mov     edi, irq8_desc
        VxDCall VPICD_ID, VPICD_Virtualize_IRQ
        jc      .bad
        mov     [irq8], eax
        mov     edi, irq8_desc
        VxDCall VPICD_ID, VPICD_Virtualize_IRQ
        jnc     .bad
        clc
        ret
.bad:   stc
        ret
irq8_give:
        mov     eax, [irq8]
        VxDCall VPICD_ID, VPICD_Force_Default_Behavior
        ret

; IRQ 8: EAX = IRQ handle, EBX = current VM. The RTC belongs to the system
; VM (VXDTEST runs there), whichever VM it interrupted.
irq8_hw:
        inc     dword [hw_ints]
        push    eax
        mov     al, 0Ch                 ; read RTC register C: ends its request
        out     70h, al
        in      al, 71h
        pop     eax
        VxDCall VPICD_ID, VPICD_Phys_EOI
        push    ebx
        VMMCall Get_Sys_VM_Handle
        VxDCall VPICD_ID, VPICD_Set_Int_Request
        pop     ebx
        push    eax
        xor     eax, eax                ; only the first IRQ may supply a token
        xchg    eax, [irq_sem]          ; a VxD waits for the next one (AX=0Eh)
        test    eax, eax
        jz      .nosem
        VMMCall Signal_Semaphore_No_Switch
.nosem: pop     eax
        clc
        ret
irq8_virt:
        inc     dword [virt_ints]
        ret
irq8_eoi:
        inc     dword [eois]
        VxDCall VPICD_ID, VPICD_Clear_Int_Request
        ret

call_self:
        VxDCall TESTVXD_ID, 0
        ret

jmp_cur_vm:
        VMMJmp  Get_Cur_VM_Handle

; Hook_V86_Int_Chain for INT 66h: takes AX=5678h (answers 8765h), passes
; everything else on (CF set), AX=5679h with one more in BX when the handler
; returns (DPMITEST).
int66_hook:
        cmp     word [ebp + Client_EAX], 5679h
        je      .later
        cmp     word [ebp + Client_EAX], 5678h
        jne     .pass
        mov     word [ebp + Client_EAX], 8765h
        clc
        ret
.later: xor     eax, eax                ; no time-out
        mov     esi, int66_done
        VMMCall Call_When_VM_Returns
.pass:  stc
        ret
int66_done:
        inc     word [ebp + Client_EBX]
        ret

; I/O handler for port 1E0h: EAX = data, ECX = type, EDX = port. Reads
; give back the last value written XOR 0A5h.
io_hook:
        test    ecx, 4                  ; OUTPUT
        jz      .in
        mov     [io_value], eax
        ret
.in:    mov     eax, [io_value]
        xor     eax, 0A5h
        ret

; V86 API (INT 2Fh AX=1684h, BX=7A57h): EBX = VM, EBP = client registers.
;   AX=0: AX=5739h, BX=init stages seen (bits 0-3), CX=VMM version,
;         DX=VM id, SI=VMs created, DI=VMs destroyed
;   AX=6: BX/CX/DX = IRQ 8 hardware interrupts / virtual ones / virtual EOIs
;   AX=7: virtualize IRQ 8 (VPICD); AX=8: give it back
;   AX=9: V86 breakpoint at BX:CX (sets AX=4242h and skips one byte)
;   AX=1: AX=sum of the CX bytes at DS:SI (read through High_Linear)
;   AX=2: store BX in this VM's control block area; AX=3: AX=that value
;   AX=4: BX=first 2 bytes of VXDTEST.COM (read with Exec_VxD_Int), CX=INT 12h
;         memory size (Exec_Int), DL=DOS major version; AX=5: DX:CX=V86 callback
;   AX=0Ah: the Sound Blaster node: BX=pnp_bits (1 PNP_NEW_DEVNODE, 2 registered
;         through MMDEVLDR, 4 CONFIG_START, 8 resources read, 10h node name
;         right, 20h IRQ descriptor right), CX=I/O base, DL=IRQ, DH=DMA,
;         SI=16-bit DMA, as CONFIGMG gave them
;   AX=0Bh: BX=svc_bits (see svc_tests)
;   AX=0Ch/0Dh: Disable/Enable_Local_Trapping of port 1E0h in this VM
;   AX=0Eh: wait on a semaphore that the next IRQ 8 signals: AX='OK' 
v86_api:
        and     dword [ebp + Client_EFlags], ~1
        movzx   eax, word [ebp + Client_EAX]
        cmp     eax, 0
        je      .state
        cmp     eax, 1
        je      .sum
        mov     edx, [cb_offset]
        cmp     eax, 2
        je      .store
        cmp     eax, 3
        je      .load
        cmp     eax, 4
        je      .nested
        cmp     eax, 5
        je      .cb
        cmp     eax, 6
        je      .irq
        cmp     eax, 7
        je      .take
        cmp     eax, 8
        je      .give
        cmp     eax, 9
        je      .bp
        cmp     eax, 0Ah
        je      .pnp
        cmp     eax, 0Bh
        je      .svc
        cmp     eax, 0Ch
        je      .untrap
        cmp     eax, 0Dh
        je      .retrap
        cmp     eax, 0Eh
        je      .irqwait
        or      dword [ebp + Client_EFlags], 1
        ret
.pnp:   movzx   eax, byte [pnp_bits]
        mov     [ebp + Client_EBX], ax
        mov     ax, [res_io]
        mov     [ebp + Client_ECX], ax
        mov     al, [res_irq]
        mov     ah, [res_dma]
        mov     [ebp + Client_EDX], ax
        movzx   ax, byte [res_dma + 1]
        mov     [ebp + Client_ESI], ax
        ret
.svc:   cmp     dword [saved_sel], 0
        je      .bits
        push    dword 0
        push    ebx
        push    dword [saved_sel]
        VMMCall _GetDescriptor
        add     esp, 12
        cmp     eax, 1234h
        jne     .lost
        and     edx, ~100h              ; ignore the accessed bit
        cmp     edx, 0F200h
        jne     .lost
        push    dword 0
        push    dword [saved_sel]
        push    ebx
        VMMCall _Free_LDT_Selector
        add     esp, 12
        test    eax, eax
        jnz     .clear
.lost:  and     byte [svc_bits], ~40h
.clear: mov     dword [saved_sel], 0
.bits:  call    gv86_late
        jnc     .gv86ok
        and     byte [svc_bits], ~40h
.gv86ok:
        movzx   eax, byte [svc_bits]
        mov     [ebp + Client_EBX], ax
        ret
.untrap:
        mov     edx, 1E0h
        VMMCall Disable_Local_Trapping
        ret
.retrap:
        mov     edx, 1E0h
        VMMCall Enable_Local_Trapping
        ret
.irqwait:                               ; blocks in ring 0 until IRQ 8 signals
        xor     ecx, ecx
        VMMCall Create_Semaphore
        jc      .cf
        push    eax
        mov     [irq_sem], eax
        mov     ecx, 5                  ; BLOCK_SVC_INTS | BLOCK_ENABLE_INTS
        VMMCall Wait_Semaphore
        xor     eax, eax
        xchg    eax, [irq_sem]
        test    eax, eax                ; an unrelated wake left the handle here
        pop     eax
        jnz     .early
        VMMCall Destroy_Semaphore
        mov     word [ebp + Client_EAX], 'OK'
        ret
.early: VMMCall Destroy_Semaphore
        stc
        jmp     .cf
.state: mov     word [ebp + Client_EAX], 5739h
        movzx   eax, byte [stages]
        mov     [ebp + Client_EBX], ax
        mov     eax, [vmm_version]
        mov     [ebp + Client_ECX], ax
        mov     eax, [ebx + CB_VMID]
        mov     [ebp + Client_EDX], ax
        mov     eax, [created]
        mov     [ebp + Client_ESI], ax
        mov     eax, [destroyed]
        mov     [ebp + Client_EDI], ax
        ret
.sum:   mov     edi, [ebx + CB_High_Linear]
        movzx   eax, word [ebp + Client_DS]
        shl     eax, 4
        movzx   edx, word [ebp + Client_ESI]
        add     eax, edx
        add     edi, eax
        movzx   ecx, word [ebp + Client_ECX]
        xor     eax, eax
        jecxz   .sumd
.sl:    movzx   edx, byte [edi]
        add     eax, edx
        inc     edi
        loop    .sl
.sumd:  mov     [ebp + Client_EAX], ax
        ret
.store: mov     ax, [ebp + Client_EBX]
        mov     [ebx + edx], ax
        ret
.load:  mov     ax, [ebx + edx]
        mov     [ebp + Client_EAX], ax
        ret
.nested:
        mov     ax, [file_bytes]
        mov     [ebp + Client_EBX], ax
        mov     ax, [conv_kb]
        mov     [ebp + Client_ECX], ax
        movzx   ax, byte [dos_major]
        mov     [ebp + Client_EDX], ax
        ret
.irq:   mov     eax, [hw_ints]
        mov     [ebp + Client_EBX], ax
        mov     eax, [virt_ints]
        mov     [ebp + Client_ECX], ax
        mov     eax, [eois]
        mov     [ebp + Client_EDX], ax
        ret
.bp:    movzx   eax, word [ebp + Client_EBX]
        shl     eax, 16
        mov     ax, [ebp + Client_ECX]
        mov     esi, bp_hit
        xor     edx, edx
        VMMCall Install_V86_Break_Point
        jmp     .cf
.take:  call    irq8_take
        jmp     .cf
.give:  call    irq8_give
.cf:    jnc     .cfok
        or      dword [ebp + Client_EFlags], 1
.cfok:  ret
.cb:    mov     eax, [callback]
        mov     [ebp + Client_ECX], ax
        shr     eax, 16
        mov     [ebp + Client_EDX], ax
        ret

        section .data
msg_ready  db 'TESTVXD: init complete, dynalinks ok', 13, 10, 0
msg_display db 'TESTVXD: display devnode received', 13, 10, 0
key        db 'TestKey', 0
no_key     db 'NoSuchKey', 0
reg_path   db 'Software\win98rw\Test', 0
reg_name   db 'Value', 0
reg_want   db 'Hello from TESTDRV.INF', 0
reg_want_len equ $ - reg_want
file_name  db 'C:\VXDTEST.COM', 0
file_self  db 'C:\TESTVXD.VXD', 0
no_file    db 'C:\NOSUCH.VXD', 0
sb_id      db 'ROOT\*PNPB003\0000', 0
sb_id_len  equ $ - sb_id
long_subkey times 140 db 'X'
long_key_len equ 5 + (sb_id_len - 1) + 1 + ($ - long_subkey)
           db 0
            align 4
loc_table  dd 2, loc_texts, 100h        ; as msgmacro.inc makes it
           dw 0, loc_two - loc_texts
loc_texts  db 'one', 0
loc_two    db 'drive %s x', 0
loc_arg    db 'D:', 0
           align 4
irq8_desc  dw 8, 0                      ; VPICD_IRQ_Descriptor
           dd irq8_hw, irq8_virt, irq8_eoi, 0, 0, 500, 0

        section .bss
vmm_version resd 1
cb_offset   resd 1
created     resd 1
destroyed   resd 1
io_value    resd 1
conv_kb     resd 1
handle      resd 1
callback    resd 1
irq8        resd 1
svc0_prev   resd 1
saved_sel   resd 1
nt_freq     resd 2
nt_esp      resd 1
gv86_free   resd 1
gv86_page   resd 1
hw_ints     resd 1
virt_ints   resd 1
eois        resd 1
file_bytes  resw 1
dos_major   resb 1
stages      resb 1
pnp_bits    resb 1
svc_bits    resb 1
event_ran   resb 1
pte_buf     resd 1
res_irq     resb 1
res_io      resw 1
res_dma     resw 1
            alignb 4
sem         resd 1
irq_sem     resd 1
devnode     resd 1
log_conf    resd 1
res_des     resd 1
irq_des     resb 8
cmconfig    resb 216
display_info resb 76
other_info  resb 74
            alignb 4
pci_data    resb 8
id_buf      resb 64
id_buf_end:
            alignb 4
key_size    resd 1
key_buf     resb long_key_len
            alignb 4
hkey        resd 1
reg_type    resd 1
reg_len     resd 1
reg_buf     resb 64
reg_buf_end:
            alignb 4
client_save resb 60h
