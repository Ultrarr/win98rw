; Interrupt stubs: one per vector, all funnel into isr_dispatch(struct regs *).
; SPDX-License-Identifier: GPL-2.0-or-later

        bits    32
        section .text
        extern  isr_dispatch
        global  isr_table, enter_v86_frame

%macro STUB 1
isr_%1:
%if (%1 = 8) || (%1 >= 10 && %1 <= 14) || (%1 = 17)
        ; CPU pushed an error code
%else
        push    dword 0
%endif
        push    dword %1
        jmp     isr_common
%endmacro

%assign i 0
%rep 256
        STUB i
%assign i i+1
%endrep

isr_common:
        pushad
        push    ds
        push    es
        push    fs
        push    gs
        mov     ax, 10h
        mov     ds, ax
        mov     es, ax
        mov     fs, ax
        mov     gs, ax
        push    esp
        call    isr_dispatch
        add     esp, 4
        pop     gs
        pop     fs
        pop     es
        pop     ds
        popad
        add     esp, 8                  ; vector, error code
        iretd

; void enter_v86_frame(u32 *frame): frame = eip, cs, eflags, esp, ss,
; es, ds, fs, gs (the V86 IRET layout)
enter_v86_frame:
        mov     esp, [esp + 4]
        iretd

        section .rodata
        align   4
isr_table:
%assign i 0
%rep 256
        dd      isr_%[i]
%assign i i+1
%endrep
