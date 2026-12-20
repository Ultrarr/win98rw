; SPDX-License-Identifier: GPL-2.0-or-later
; Append to the private vxdcall.asm. The wrapper masks interrupts for
; allocation, the ESP exchanges and release. ios_invoke preserves EBP
; even if the driver changes EBP or pops its argument (iosent.asm).
        section .text
        bits 32
        cpu 486
        global vq_ios_stack
        extern ios_invoke
vq_ios_stack:
        pushfd
        pushad
        mov     ebp,esp
        mov     esp,[ebp+48]            ; top
        and     esp,-16
        mov     edx,[ebp+44]            ; same three arguments as ios_call1
        push    edx
        push    edx
        push    edx
        push    dword [ebp+40]          ; proc
        push    dword [ebp+52]          ; caller's flags, including IF
        popfd
        call    ios_invoke
        cli
        mov     esp,ebp
        popad
        popfd
        ret
