; SVCTEST.VXD - the VMM services that sound and display drivers of the
; driver packs link to, called as they call them: I/O handler tables,
; fault and NMI hooks, invalid page faults, V86 pages, time slices, idle
; callbacks, must-complete sections (tests/svctest/svctest.c,
; docs/cleanroom/vxd-services.md, section 24). The same file runs on
; Windows 98 SE: every result goes to port 0E9h as a line "SVC ...".
; Built with NASM -f elf32, the C part with the kernel's flags, and
; tools/mkvxd.py. SVCTEST.COM (dos.asm) does the V86 part.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        bits    32

        extern  crit_init, device_init, init_complete, api
        section .text

        global  SVCTEST_DDB
SVCTEST_DDB:
        dd      0                       ; DDB_Next
        dw      040Ah                   ; DDB_SDK_Version
        dw      7A5Bh                   ; DDB_Req_Device_Number
        db      1, 0                    ; version 1.0
        dw      0                       ; DDB_Flags
        db      'SVCTEST '              ; DDB_Name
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
        cmp     eax, 1
        je      .init
        cmp     eax, 2
        je      .complete
        clc
        ret
.crit:  pushad
        call    crit_init
        popad
        clc
        ret
.init:  pushad
        call    device_init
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

; void name(struct regs *r): a register service. All registers but EBP
; and ESP come from *r (the order of PUSHAD, then the flags) and go back
; there.
%macro RSVC 2
        global  %1
%1:     mov     ecx, %%svc
        jmp     rsvc
%%svc:  int     20h
        dd      (1 << 16) | %2
        ret
%endmacro
rsvc:   push    ebp
        push    ebx
        push    esi
        push    edi
        mov     eax, [esp + 20]
        push    eax                     ; r
        push    ecx                     ; the service
        mov     edi, [eax]
        mov     esi, [eax + 4]
        mov     ebx, [eax + 16]
        mov     edx, [eax + 20]
        mov     ecx, [eax + 24]
        mov     eax, [eax + 28]
        call    [esp]
        pushfd
        push    ebp
        mov     ebp, [esp + 12]
        mov     [ebp], edi
        mov     [ebp + 4], esi
        mov     [ebp + 16], ebx
        mov     [ebp + 20], edx
        mov     [ebp + 24], ecx
        mov     [ebp + 28], eax
        mov     eax, [esp + 4]
        mov     [ebp + 32], eax
        add     esp, 16
        pop     edi
        pop     esi
        pop     ebx
        pop     ebp
        ret

; A C convention service: a jump, the service returns to our caller
%macro CSVC 2
        global  %1
%1:     int     20h
        dd      (1 << 16) | 8000h | %2
%endmacro

        RSVC    Install_IO_Handler, 96h
        RSVC    Remove_IO_Handler, 116h
        RSVC    Install_Mult_IO_Handlers, 95h
        RSVC    Remove_Mult_IO_Handlers, 117h
        RSVC    Get_Fault_Hook_Addrs, 7Eh
        RSVC    Hook_V86_Fault, 7Fh
        RSVC    Hook_PM_Fault, 80h
        RSVC    Hook_VMM_Fault, 81h
        RSVC    Unhook_V86_Fault, 119h
        RSVC    Unhook_PM_Fault, 11Ah
        RSVC    Unhook_VMM_Fault, 11Bh
        RSVC    Get_NMI_Handler_Addr, 16h
        RSVC    Set_NMI_Handler_Addr, 17h
        RSVC    Hook_NMI_Event, 18h
        RSVC    Unhook_NMI_Event, 140h
        RSVC    Hook_Invalid_Page_Fault, 0E9h
        RSVC    Unhook_Invalid_Page_Fault, 0EAh
        RSVC    Get_Time_Slice_Priority, 32h
        RSVC    Set_Time_Slice_Priority, 33h
        RSVC    Get_Time_Slice_Info, 36h
        RSVC    Adjust_Execution_Time, 37h
        RSVC    Release_Time_Slice, 38h
        RSVC    Wake_Up_VM, 39h
        RSVC    Call_When_Idle, 3Ah
        RSVC    Cancel_Call_When_Idle, 12Bh
        RSVC    Hook_V86_Page, 71h
        RSVC    Unhook_V86_Page, 13Dh
        RSVC    Get_Cur_VM_Handle, 01h
        RSVC    Get_Sys_VM_Handle, 03h
        RSVC    Get_Cur_Thread_Handle, 108h
        RSVC    Suspend_VM, 2Bh
        RSVC    Resume_VM, 2Ch
        RSVC    Set_Global_Time_Out, 3Ch
        RSVC    OpenFile, 0B8h
        RSVC    Build_Int_Stack_Frame, 4Ch
        RSVC    Begin_Nest_V86_Exec, 82h
        RSVC    Resume_Exec, 85h
        RSVC    End_Nest_Exec, 86h
        CSVC    _EnterMustComplete, 135h
        CSVC    _LeaveMustComplete, 136h
        CSVC    _GetThreadTerminationStatus, 138h
        CSVC    _MapIntoV86, 5Dh
        CSVC    _ModifyPageBits, 60h
        CSVC    _PageDiscardPages, 69h
        CSVC    _GetNulPageHandle, 6Ah
        CSVC    _Assign_Device_V86_Pages, 72h
        CSVC    _DeAssign_Device_V86_Pages, 73h
        CSVC    _Get_Device_V86_Pages_Array, 74h
        CSVC    _PageAllocate, 53h
        CSVC    _PageFree, 55h
        CSVC    _PageReserve, 11Dh
        CSVC    _PageCommit, 11Eh
        CSVC    _CopyPageTable, 61h

; Callbacks: C functions u32 f(struct regs *). A nonzero result sets CF.
%macro CALLB 2
        extern  %2
        global  %1
%1:     pushad
        push    esp
        call    %2
        add     esp, 4
        neg     eax
        popad
        ret
%endmacro
        CALLB   io_a, c_io_a
        CALLB   io_b, c_io_b
        CALLB   ipf_one, c_ipf_one
        CALLB   ipf_two, c_ipf_two
        CALLB   nmi_event, c_nmi_event
        CALLB   idle_one, c_idle_one
        CALLB   idle_two, c_idle_two
        CALLB   page_hook, c_page_hook
        CALLB   resume_later, c_resume_later

; Fault handlers with the header of BeginProc's HOOK_PROC: a jump over a
; jump through the hook variable. A nonzero result chains.
%macro HOOKP 2
        extern  %2
        global  %1, %1_prev
        align   4
        jmp     short %1
        jmp     [%1_prev]
%1:     pushad
        push    esp
        call    %2
        add     esp, 4
        test    eax, eax
        popad
        jnz     %%next
        ret
%%next: jmp     [%1_prev]
        section .data
%1_prev dd      0
        section .text
%endmacro
        HOOKP   ud_one, c_ud_one
        HOOKP   ud_two, c_ud_two
        HOOKP   v86_ud, c_v86_ud
        HOOKP   v86_gp, c_v86_gp
        HOOKP   pm_ud, c_pm_ud

; not a hook procedure: no header
        global  plain
        times 12 db 0
plain:  ret

; The NMI handler jumps to the one before it, always
        global  nmi_handler, nmi_old
        extern  nmi_seen
nmi_handler:
        inc     dword [nmi_seen]
        jmp     [nmi_old]
        section .data
nmi_old dd      0
        section .text

; u32 try_ud(void): an invalid instruction in ring 0, which a handler skips
        global  try_ud, ud_addr
try_ud: xor     eax, eax
ud_addr:
        ud2
        ret

; void close_file(u32 handle): INT 21h/3Eh, what OpenFile opened
        global  close_file
close_file:
        push    ebx
        mov     ebx, [esp + 8]
        mov     eax, 3E00h
        push    dword 21h
        int     20h
        dd      (1 << 16) | 8Fh         ; Exec_VxD_Int takes its argument off
        pop     ebx
        ret

        global  raise_nmi
raise_nmi:
        int     2
        ret
