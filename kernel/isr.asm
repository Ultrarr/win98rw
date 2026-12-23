; Interrupt stubs: one per vector, all funnel into isr_dispatch(struct regs *).
; SPDX-License-Identifier: GPL-2.0-or-later

        bits    32
        section .text
        extern  isr_dispatch, espfix_ptr, pcspk, vflat, vflat_fault
        global  isr_table, enter_v86_frame, isr_resume

IRQ0_VEC equ 50h                        ; IRQ_BASE in kernel.h

%macro STUB 1
isr_%1:
%if %1 = IRQ0_VEC
        jmp     irq0_fast
%elif %1 = 14
        jmp     page_fault
%elif (%1 = 8) || (%1 >= 10 && %1 <= 14) || (%1 = 17)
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

; struct pcspk_fast (kernel.h, pcspk.c)
PS_ON     equ 0
PS_RING   equ 4
PS_SIZE   equ 8
PS_POS    equ 12
PS_FRAC   equ 16
PS_STEP   equ 20
PS_PLAYED equ 24
PS_SUB    equ 28
PS_K      equ 32
PS_SLOW   equ 36
PS_PASS   equ 40
PS_TABLE  equ 44
PS_TAP    equ 300
PS_TAPN   equ 304

; IRQ 0 while the PC speaker plays samples (pcspk.c): the next sample's
; count to channel 2, and only every PS_K-th tick on to the kernel's timer
; (vtd.c, vm.c). The data segment registers hold whatever was interrupted
; (nothing after V86 mode): the stack segment is the kernel's.
irq0_fast:
        push    dword 0
        push    dword IRQ0_VEC
        cmp     dword [ss:pcspk + PS_ON], 0
        je      isr_common
        push    eax
        push    edx
        cmp     dword [ss:pcspk + PS_ON], 1
        jne     .tick                   ; paused
        mov     edx, [ss:pcspk + PS_POS]
        mov     eax, [ss:pcspk + PS_RING]
        movzx   eax, byte [ss:eax + edx]
        mov     al, [ss:pcspk + PS_TABLE + eax]
        out     42h, al
        cmp     dword [ss:pcspk + PS_TAPN], 0
        jne     .tap
.step:  mov     eax, [ss:pcspk + PS_STEP]
        add     [ss:pcspk + PS_FRAC], ax
        jnc     .tick                   ; the same sample again
        inc     edx
        inc     dword [ss:pcspk + PS_PLAYED]
        cmp     edx, [ss:pcspk + PS_SIZE]
        jb      .pos
        xor     edx, edx
.pos:   mov     [ss:pcspk + PS_POS], edx
.tick:  mov     eax, [ss:pcspk + PS_SUB]
        inc     eax
        cmp     eax, [ss:pcspk + PS_K]
        jae     .slow
        mov     [ss:pcspk + PS_SUB], eax
        ; back to a protected-mode client with a 16-bit stack: through
        ; isr_dispatch for its ESP fix, but past the timer (PS_PASS)
        test    dword [esp + 24], 20000h ; EFLAGS.VM
        jnz     .done
        test    byte [esp + 20], 3      ; CS: ring 0
        jz      .done
        lar     eax, word [esp + 32]         ; SS
        jnz     .pass
        test    eax, 400000h            ; B: 32-bit stack
        jz      .pass
.done:  mov     al, 60h                 ; specific EOI, IRQ 0
        out     20h, al
        pop     edx
        pop     eax
        add     esp, 8
        iretd
.pass:  mov     al, 60h
        out     20h, al
        mov     dword [ss:pcspk + PS_PASS], 1
        pop     edx
        pop     eax
        jmp     isr_common
.tap:   dec     dword [ss:pcspk + PS_TAPN]   ; the tests' copy of the counts
        push    ecx
        mov     ecx, [ss:pcspk + PS_TAP]
        mov     [ss:ecx], al
        inc     ecx
        mov     [ss:pcspk + PS_TAP], ecx
        pop     ecx
        jmp     .step
.slow:  mov     dword [ss:pcspk + PS_SUB], 0
        inc     dword [ss:pcspk + PS_SLOW]
        pop     edx
        pop     eax
        jmp     isr_common

; A page fault in VFlatD's range by a program with a 32-bit stack is a bank
; switch (vflat.h): nothing else changes, and drawing meets thousands of
; them a second, so it does without the frame. All others go on to
; isr_common.
page_fault:
        cmp     dword [ss:vflat], 0     ; base
        je      .other
        push    eax
        push    ecx
        push    edx
        mov     eax, cr2
        mov     ecx, eax
        sub     ecx, [ss:vflat]
        cmp     ecx, [ss:vflat + 4]     ; size
        jae     .pop
        mov     ecx, [esp + 12]         ; the error code: ring 3, not present
        and     ecx, 5
        cmp     ecx, 4
        jne     .pop
        test    dword [esp + 24], 20000h ; EFLAGS.VM
        jnz     .pop
        lar     ecx, word [esp + 32]    ; SS
        jnz     .pop
        test    ecx, 400000h            ; B: 32-bit stack
        jz      .pop
        push    ds
        push    es
        mov     ecx, 10h
        mov     ds, ecx
        mov     es, ecx
        cld
        push    eax
        call    vflat_fault
        add     esp, 4
        pop     es
        pop     ds
        test    eax, eax
        jz      .pop
        pop     edx
        pop     ecx
        pop     eax
        add     esp, 4                  ; error code
        iretd
.pop:   pop     edx
        pop     ecx
        pop     eax
.other: push    dword 14
        jmp     isr_common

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
        cld                             ; the C code's string instructions go up:
                                        ; a gate leaves the interrupted DF as it was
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
