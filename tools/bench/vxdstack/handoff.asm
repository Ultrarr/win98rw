; SPDX-License-Identifier: GPL-2.0-or-later
; Appended only to the lab's copy of kernel/vxdcall.asm.
; cdecl v14_handoff(struct v14_call *job, u32 aligned_top)
; No IRQ enable, SS change, TSS update, scheduler or return to ring 3.
        section .text
        bits 32
        cpu 486
        global v14_handoff
        extern v14_worker
v14_handoff:
        pushfd
        pushad
        mov     ebx, esp
        mov     esi, [esp + 40]         ; job on boot stack
        mov     edi, [esp + 44]         ; aligned top below high sentinel
        mov     [esi], esp
        mov     esp, edi
        sub     esp, 12
        push    esi
        call    v14_worker              ; cdecl preserves EBX, ESI, EDI, EBP
        mov     [esi + 4], esp
        pushfd
        pop     dword [esi + 8]
        mov     esp, ebx
        mov     [esi + 12], esp
        popad
        popfd
        ret
