; NTKERN.VXD: the device descriptor block and the control procedure, which
; hands the messages to ntkern_control (ntkern.c). See docs/WDM.md.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        bits    32

NTKERN_ID       equ 004Bh               ; NTKERN's device id in Windows 98 (vmm.inc)

        extern  ntkern_control, ntkern_result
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
        dd      0                       ; DDB_Service_Table_Ptr
        dd      0                       ; DDB_Service_Table_Size
        dd      0                       ; DDB_Win32_Service_Table
        dd      'Prev'                  ; DDB_Prev
        dd      50h                     ; DDB_Size
        dd      'Rsv1', 'Rsv2', 'Rsv3'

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
