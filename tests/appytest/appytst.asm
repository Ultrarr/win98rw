; APPYTST.VXD - what a VxD may do at application time (the SHELL device's
; _SHELL_CallAtAppyTime and the services that go with it), and the VMM
; services Sony's VxDs use. APPYTEST.EXE loads it and asks, by
; DeviceIoControl:
;   1  start: input the window for the posted messages and one that is gone
;   2  read the results (struct results in appytst.c)
; It runs on Windows 98 SE as it is (docs/testing/drivers.md).
; Built with NASM -f elf32, the C part with the kernel's flags, and
; tools/mkvxd.py --dynamic.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        bits    32

SYS_DYNAMIC_DEVICE_INIT equ 1Bh
SYS_DYNAMIC_DEVICE_EXIT equ 1Ch
W32_DEVICEIOCONTROL     equ 23h

VMM_ID                  equ 01h
SHELL_ID                equ 17h
VWIN32_ID               equ 2Ah
CONFIGMG_ID             equ 33h

        extern  dioc, thread_timeout
        section .text

        global  APPYTST_DDB
APPYTST_DDB:
        dd      0                       ; DDB_Next
        dw      040Ah                   ; DDB_SDK_Version
        dw      7A5Dh                   ; DDB_Req_Device_Number
        db      1, 0                    ; version 1.0
        dw      0                       ; DDB_Flags
        db      'APPYTST '              ; DDB_Name
        dd      80000000h               ; DDB_Init_Order
        dd      control                 ; DDB_Control_Proc
        dd      0, 0                    ; DDB_V86/PM_API_Proc
        dd      0, 0                    ; API CS:IPs
        dd      0                       ; DDB_Reference_Data
        dd      0, 0                    ; DDB_Service_Table_Ptr, _Size
        dd      0                       ; DDB_Win32_Service_Table
        dd      50726576h               ; 'Prev' and 'RsvN' as MASM stores them:
        dd      50h                     ; DDB_Size
        dd      52737631h, 52737632h, 52737633h  ; Windows 98 wants them in a static VxD

control:
        cmp     eax, W32_DEVICEIOCONTROL
        je      .dioc
        clc                             ; init and exit: fine
        ret
.dioc:  push    ebx
        push    edi
        push    esi                     ; -> DIOCParams
        call    dioc
        pop     esi
        pop     edi
        pop     ebx
        clc
        ret

; VMM's and SHELL's C services: VxDJmp links, the service returns to our
; caller
%macro CSVC 3
        global  %1
%1:     int     20h
        dd      (%2 << 16) | 8000h | %3
%endmacro
        CSVC    shell_post_message, SHELL_ID, 06h
        CSVC    shell_execute, SHELL_ID, 07h
        CSVC    cm_broadcast, CONFIGMG_ID, 58h
        CSVC    shell_call_at_appy_time, SHELL_ID, 0Eh
        CSVC    shell_cancel_appy_time, SHELL_ID, 0Fh
        CSVC    shell_query_appy_time, SHELL_ID, 0Dh
        CSVC    shell_local_alloc_ex, SHELL_ID, 13h
        CSVC    shell_local_free, SHELL_ID, 14h
        CSVC    shell_load_library, SHELL_ID, 15h
        CSVC    shell_free_library, SHELL_ID, 16h
        CSVC    shell_get_proc_address, SHELL_ID, 17h
        CSVC    shell_call_dll, SHELL_ID, 18h

; register services: struct rr { eax, ebx, ecx, edx, esi, edi, cf }
%macro RSVC 3
        global  %1
%1:     push    ebp
        mov     ebp, [esp + 8]
        push    ebx
        push    esi
        push    edi
        mov     eax, [ebp + 0]
        mov     ebx, [ebp + 4]
        mov     ecx, [ebp + 8]
        mov     edx, [ebp + 12]
        mov     esi, [ebp + 16]
        mov     edi, [ebp + 20]
        push    ebp
        int     20h
        dd      (%2 << 16) | %3
        pop     ebp
        mov     [ebp + 0], eax
        mov     [ebp + 4], ebx
        mov     [ebp + 8], ecx
        mov     [ebp + 12], edx
        mov     [ebp + 16], esi
        mov     [ebp + 20], edi
        setc    al
        movzx   eax, al
        mov     [ebp + 24], eax
        pop     edi
        pop     esi
        pop     ebx
        pop     ebp
        ret
%endmacro
        RSVC    vwin32_set_event, VWIN32_ID, 0Eh
        RSVC    vwin32_wait, VWIN32_ID, 11h
        RSVC    vwin32_wait_multiple, VWIN32_ID, 12h
        RSVC    vwin32_error_box, VWIN32_ID, 1Ah
        RSVC    get_slice, VMM_ID, 34h
        RSVC    set_slice, VMM_ID, 35h
        RSVC    set_thread_time_out, VMM_ID, 0FDh
        RSVC    get_cur_thread, VMM_ID, 108h
        RSVC    get_ddb_list, VMM_ID, 13Fh
        RSVC    get_cur_vm, VMM_ID, 01h
        RSVC    allocate_v86_call_back, VMM_ID, 0Bh
        RSVC    simulate_int, VMM_ID, 46h
        RSVC    simulate_far_call, VMM_ID, 48h
        RSVC    begin_nest_v86_exec, VMM_ID, 82h
        RSVC    resume_exec, VMM_ID, 85h
        RSVC    end_nest_exec, VMM_ID, 86h
        RSVC    save_client_state, VMM_ID, 8Dh
        RSVC    restore_client_state, VMM_ID, 8Eh

; Allocate_V86_Call_Back's procedure: AX = the reference data, back to the
; caller; EBP = client registers
        global  v86_cb
v86_cb: mov     [ebp + 1Ch], edx
        int     20h
        dd      (VMM_ID << 16) | 4Ah  ; Simulate_Far_Ret
        ret

; Set_Thread_Time_Out's callback: ECX = ms late, EDX = reference data,
; EDI = the thread
        global  thread_timeout_cb
thread_timeout_cb:
        pushad
        push    edi
        push    edx
        call    thread_timeout
        add     esp, 8
        popad
        ret
