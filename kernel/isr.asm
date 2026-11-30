; Interrupt stubs: one per vector, all funnel into isr_dispatch(struct regs *).
; SPDX-License-Identifier: GPL-2.0-or-later

        bits    32
        section .text
        extern  isr_dispatch, espfix_ptr
        global  isr_table, enter_v86_frame, isr_resume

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

; Frame (struct regs): segments, vector, PUSHAD registers, error code,
; IRET frame. From EDI up it is the VMM's Client_Reg_Struc.
isr_common:
        xchg    eax, [esp]              ; EAX = vector, slot = caller's EAX
        push    ecx
        push    edx
        push    ebx
        lea     ecx, [esp + 12]         ; ESP as PUSHAD would save it
        push    ecx
        push    ebp
        push    esi
        push    edi
        push    eax                     ; vector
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
        test    eax, eax
        jnz     isr_espfix
isr_exit:
        pop     gs
        pop     fs
        pop     es
        pop     ds
        add     esp, 4                  ; vector
        popad
        add     esp, 4                  ; error code
        iretd

; Returning to a ring-3 client whose stack segment is 16-bit: IRETD would
; leave the high word of the kernel ESP in the client's ESP. isr_dispatch
; copied the IRET frame to espfix_frame and set a stack segment whose base
; makes ESP's high word equal to the client's own (like Linux espfix).
isr_espfix:
        pop     gs
        pop     fs
        pop     es
        pop     ds
        add     esp, 4
        popad
        lss     esp, [cs:espfix_ptr]
        iretd

; void isr_resume(struct regs *r): leave through the frame at r, as if an
; interrupt returned (used for nested V86 execution, see vmm.c)
isr_resume:
        mov     esp, [esp + 4]
        jmp     isr_exit

; void enter_v86_frame(u32 *frame): frame = eip, cs, eflags, esp, ss,
; es, ds, fs, gs (the V86 IRET layout)
enter_v86_frame:
        mov     esp, [esp + 4]
        xor     eax, eax                ; DOS must not inherit kernel values
        xor     ebx, ebx
        xor     ecx, ecx
        xor     edx, edx
        xor     esi, esi
        xor     edi, edi
        xor     ebp, ebp
        iretd

        section .rodata
        align   4
isr_table:
%assign i 0
%rep 256
        dd      isr_%[i]
%assign i i+1
%endrep
