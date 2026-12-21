; SPDX-License-Identifier: GPL-2.0-or-later
; Appended to the queue lab's vxdcall.asm. IF and DF are clear and the
; caller has saved a boot-stack continuation for this dispatch.
        section .text
        bits 32
        cpu 486
        global vq_start
        extern vq_worker

; NORETURN void vq_start(void *job, u32 top)
; Read both cdecl arguments before leaving the boot stack. The job and
; the suspended worker must survive reuse of that stack by later traps.
vq_start:
        mov     eax, [esp + 4]
        mov     esp, [esp + 8]
        and     esp, -16
        sub     esp, 12
        push    eax
        call    vq_worker              ; ESP was 16-byte aligned at CALL
        ; Only k_longjmp to a live dispatch may leave the private stack.
.unexpected_return:
        cli
        hlt
        jmp     .unexpected_return

; Nested synchronous waits must return to the exact parent service,
; including its original stack. EBX is callee-saved under i386 cdecl.
        global vq_wait_stack
        extern vq_wait_body
vq_wait_stack:
        push    ebx
        mov     ebx,esp
        mov     esp,[ebx+12]
        and     esp,-16
        sub     esp,12
        push    dword [ebx+8]
        call    vq_wait_body
        mov     esp,ebx
        pop     ebx
        ret
