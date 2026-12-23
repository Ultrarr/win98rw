; The protected-mode part of REALINIT.VXD (see real.asm). SYSTEM.INI's
; device= names it, and it is marked as dynamically loadable: Windows 98
; still loads it as a static VxD, so it must get Sys_Critical_Init,
; Device_Init and Init_Complete, each with the reference data in EDX and in
; its DDB, and never Sys_Dynamic_Device_Init. Prints the result on the
; debug console (port E9h).
; With REFUSE: REALREF.VXD, whose real-mode part refuses to be loaded; any
; message it gets is a failure.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        bits    32
%ifdef REFUSE
%define NAME    'REALREF '
%define ID      7A5Fh
        global  REALREF_DDB
REALREF_DDB:
%else
%define NAME    'REALINIT'
%define ID      7A5Eh
        global  REALINIT_DDB
REALINIT_DDB:
%endif
ddb:    dd      0                       ; DDB_Next
        dw      040Ah                   ; DDB_SDK_Version
        dw      ID                      ; DDB_Req_Device_Number
        db      1, 0                    ; version 1.0
        dw      0                       ; DDB_Flags
        db      NAME                    ; DDB_Name
        dd      80000000h               ; DDB_Init_Order
        dd      control                 ; DDB_Control_Proc
        dd      0, 0, 0, 0              ; the APIs
ref:    dd      0                       ; DDB_Reference_Data
        dd      0, 0, 0                 ; services
        dd      50726576h               ; 'Prev' as MASM stores it: Windows 98's
        dd      50h                     ; loader refuses a static VxD without it
        dd      52737631h, 52737632h, 52737633h

control:
        cmp     eax, 2
        jbe     .init
        cmp     eax, 1Bh                ; Sys_Dynamic_Device_Init
        jne     .ok
        mov     byte [dyn], 1
.ok:    clc
        ret
.init:  pushad
        bts     [seen], eax
%ifndef REFUSE
        test    eax, eax                ; Sys_Critical_Init: a block of the heap
        jnz     .heap                   ; is still clean without HeapZeroInit
        push    edx
        push    dword 0
        push    dword 100h
        int     20h
        dd      1004Fh                  ; _HeapAllocate
        add     esp, 8
        mov     edi, eax
        xor     eax, eax
        mov     ecx, 40h
        repe    scasd
        setne   [dirty]
        pop     edx
        xor     eax, eax
.heap:
%endif
        cmp     edx, [ref]
        je      .same
        mov     byte [diff], 1
.same:  cmp     eax, 2
        jne     .out
        mov     esi, m_fail
%ifndef REFUSE
        cmp     dword [seen], 7
        jne     .say
        cmp     word [dyn], 0           ; and diff
        jne     .say
        cmp     byte [dirty], 0
        jne     .say
        cmp     dword [ref], 52490000h
        jne     .say
        mov     esi, m_pass
%endif
.say:   lodsb
        test    al, al
        jz      .num
        out     0E9h, al
        jmp     .say
.num:   mov     ebx, [ref]
        mov     ecx, 8
.dig:   rol     ebx, 4
        mov     al, bl
        and     al, 15
        cmp     al, 10
        sbb     al, 69h
        das
        out     0E9h, al
        loop    .dig
        mov     al, 10
        out     0E9h, al
.out:   popad
        clc
        ret

seen    dd      0
dyn     db      0
diff    db      0
dirty   db      0
m_fail  db      NAME, ': FAIL ', 0
m_pass  db      NAME, ': PASS ', 0
