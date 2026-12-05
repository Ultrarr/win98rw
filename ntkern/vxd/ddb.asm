; NTKERN.VXD: the device descriptor block and the control procedure, which
; hands the messages to ntkern_control (ntkern.c). See docs/WDM.md.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        bits    32

NTKERN_ID       equ 004Bh               ; NTKERN's device id in Windows 98 (vmm.inc)

        extern  ntkern_control, ntkern_result
        extern  ntk_create_file, ntk_close, ntk_read_file, ntk_write_file
        extern  ntk_ioctl, ntk_get_worker_thread, ntk_load_driver, ntk_queue_work_item
        extern  ntk_pdo_to_devnode, ntk_set_cache_type, ntk_win9x_load_driver, ntk_cancel_io
        extern  ntk_vpicd_handle, ntk_internal_ioctl
        section .text

        global  NTKERN_DDB
NTKERN_DDB:
        dd      0                       ; DDB_Next
        dw      040Ah                   ; DDB_SDK_Version
        dw      NTKERN_ID               ; DDB_Req_Device_Number
        db      1, 0                    ; DDB_Dev_*_Version
        dw      0                       ; DDB_Flags
        db      'NTKERN  '              ; DDB_Name
        dd      80000000h               ; DDB_Init_Order
        dd      control                 ; DDB_Control_Proc
        dd      0                       ; DDB_V86_API_Proc
        dd      0                       ; DDB_PM_API_Proc
        dd      0, 0                    ; DDB_V86/PM_API_CSIP
        dd      0                       ; DDB_Reference_Data
        dd      services                ; DDB_Service_Table_Ptr
        dd      NSERVICES               ; DDB_Service_Table_Size
        dd      0                       ; DDB_Win32_Service_Table
        dd      'Prev'                  ; DDB_Prev
        dd      50h                     ; DDB_Size
        dd      'Rsv1', 'Rsv2', 'Rsv3'

; NTKERN's VxD services, in the order of the Windows 98 DDK's ntkern.inc
; (docs/WDM.md, "Services for VxDs"). Get_Version is register based; the
; others are C functions in ntkern.c: stdcall where the DDK declares a
; stdcall service with its argument count, cdecl for the rest.
services:
        dd      get_version             ; 0  _NTKERN_Get_Version
        dd      ntk_create_file         ; 1  _NtKernCreateFile
        dd      ntk_close               ; 2  _NtKernClose
        dd      ntk_read_file           ; 3  _NtKernReadFile
        dd      ntk_write_file          ; 4  _NtKernWriteFile
        dd      ntk_ioctl               ; 5  _NtKernDeviceIoControl
        dd      ntk_get_worker_thread   ; 6  _NtKernGetWorkerThread
        dd      ntk_load_driver         ; 7  _NtKernLoadDriver
        dd      ntk_queue_work_item     ; 8  _NtKernQueueWorkItem
        dd      ntk_pdo_to_devnode      ; 9  _NtKernPhysicalDeviceObjectToDevNode
        dd      ntk_set_cache_type      ; 10 _NtKernSetPhysicalCacheTypeRange
        dd      ntk_win9x_load_driver   ; 11 _NtKernWin9XLoadDriver
        dd      ntk_cancel_io           ; 12 _NtKernCancelIoFile
        dd      ntk_vpicd_handle        ; 13 _NtKernGetVPICDHandleFromInterruptObj
        dd      ntk_internal_ioctl      ; 14 _NtKernInternalDeviceIoControl
NSERVICES       equ ($ - services) / 4

; EAX = the version (4.10, NTKERN_Ver_Maj/Min of ntkern.inc), CF clear
get_version:
        mov     eax, 0410h
        clc
        ret

; EAX = message, EBX = VM handle, EDX, ESI, EDI = its arguments.
; ntkern_control(msg, ebx, edx, esi, edi) returns 0 for CF clear; EAX
; comes back as ntkern_result.
control:
        push    ebp
        push    edi
        push    esi
        push    edx
        push    ebx
        push    eax
        call    ntkern_control
        add     esp, 20
        pop     ebp
        test    eax, eax
        mov     eax, [ntkern_result]
        jnz     .fail
        clc
        ret
.fail:  stc
        ret
