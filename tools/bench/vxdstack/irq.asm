; SPDX-License-Identifier: GPL-2.0-or-later
; Appended only to the diagnostic copy of vxdcall.asm. IF is clear on
; entry and return. cdecl v14_irq_wait(sample, nonzero attempt limit).
        section .text
        bits 32
        cpu 486
        global v14_irq_wait, v14_irq_cli
v14_irq_wait:
        mov     edx, [esp + 4]
        mov     ecx, [esp + 8]
        mov     [edx + 4], esp          ; before STI, including our return PC
v14_irq_try:
        sti
        nop                             ; STI shadow covers this instruction
v14_irq_cli:
        cli                             ; the only accepted return PC
        cmp     dword [edx], 0          ; completed IRQ 0 handlers
        jne     .done
        dec     ecx
        jnz     v14_irq_try             ; finite even with no timer interrupts
.done:
        mov     eax, esp
        ret
