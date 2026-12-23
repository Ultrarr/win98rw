; Ring-0 services for the C parts of SVCTEST.VXD and DEVTEST.VXD: the
; third argument is the device number, 1 (the VMM) when left out.
;
; SPDX-License-Identifier: GPL-2.0-or-later

; void name(struct regs *r): a register service. All registers but EBP
; and ESP come from *r (the order of PUSHAD, then the flags) and go back
; there.
%macro RSVC 2-3 1
        global  %1
%1:     mov     ecx, %%svc
        jmp     rsvc
%%svc:  int     20h
        dd      (%3 << 16) | %2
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
%macro CSVC 2-3 1
        global  %1
%1:     int     20h
        dd      (%3 << 16) | 8000h | %2
%endmacro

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
