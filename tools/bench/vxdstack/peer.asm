; SPDX-License-Identifier: GPL-2.0-or-later
; Appended to the peer lab's vxdcall.asm. Both entries run with IF clear
; and flat kernel segments. C owns the TSS, thread, FPU and client frames.
        section .text
        bits 32
        cpu 486
        global v14_peer_enter, v14_peer_resume
        extern isr_resume

; void v14_peer_enter(struct v14_peer_sp *sp, struct regs *peer)
; Leave the owner's VxD call chain intact until v14_peer_resume.
; saved + 0: PUSHAD, +32: EFLAGS, +36: return PC, +40: sp, +44: peer.
v14_peer_enter:
        pushfd
        pushad
        mov     eax, [esp + 40]
        mov     [eax], esp              ; sp->saved
        mov     dword [eax + 4], 0     ; sp->back
        push    dword [esp + 44]
        call    isr_resume              ; switches ESP to peer, then IRETD

; NORETURN void v14_peer_resume(struct v14_peer_sp *sp)
; C has validated the saved stack and restored the owner's kernel state.
; Abandon the peer trap and return to the original caller of v14_peer_enter.
v14_peer_resume:
        mov     eax, [esp + 4]
        mov     esp, [eax]
        mov     [eax + 4], esp
        popad
        popfd
        ret
