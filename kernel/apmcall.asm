; A call into the APM BIOS's 32-bit protected-mode interface (kernel/apm.c,
; docs/cleanroom/apm.md).
;
; u32 apm_bios_call(struct apm_regs *r): EAX, EBX, ECX, EDX, ESI, EDI from
; *r into the BIOS and back into *r; returns EFLAGS after the call (CF set:
; an error, its code in AH). The caller turns interrupts off. FS and GS are
; zero during the call; DS, ES and the kernel's other registers are kept
; whatever the BIOS does with them.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        bits    32
        section .text

        global  apm_bios_call
        extern  apm_entry               ; dd offset, dw selector

apm_bios_call:
        push    ebp
        push    ebx
        push    esi
        push    edi
        push    ds
        push    es
        push    fs
        push    gs
        mov     ebp, [esp + 36]         ; r (8 pushes and the return address)
        push    ebp
        mov     eax, [ebp]
        mov     ebx, [ebp + 4]
        mov     ecx, [ebp + 8]
        mov     edx, [ebp + 12]
        mov     esi, [ebp + 16]
        mov     edi, [ebp + 20]
        xor     ebp, ebp
        mov     fs, bp
        mov     gs, bp
        call    far [apm_entry]
        pushfd
        mov     ebp, [esp + 4]          ; r again; EBP-based: through SS, which
        mov     [ebp], eax              ; the BIOS keeps (DS may not be ours)
        mov     [ebp + 4], ebx
        mov     [ebp + 8], ecx
        mov     [ebp + 12], edx
        mov     [ebp + 16], esi
        mov     [ebp + 20], edi
        pop     eax                     ; the flags
        add     esp, 4
        pop     gs
        pop     fs
        pop     es
        pop     ds
        pop     edi
        pop     esi
        pop     ebx
        pop     ebp
        ret
