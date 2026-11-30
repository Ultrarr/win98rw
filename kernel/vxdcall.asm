; Calls between the kernel and VxD code (both run in ring 0, flat).
; SPDX-License-Identifier: GPL-2.0-or-later

        bits    32
        section .text
        global  vxd_call, regsvc_common

; u32 vxd_call(u32 proc, struct cregs *c)
; Calls a VxD procedure with EAX, EBX, ECX, EDX, ESI, EDI, EBP from *c and
; stores them back afterwards. Returns EFLAGS as the procedure left them.
vxd_call:
        push    ebp
        push    ebx
        push    esi
        push    edi
        mov     eax, [esp + 20]
        mov     ecx, [esp + 24]
        push    ecx
        push    eax
        mov     eax, [ecx]
        mov     ebx, [ecx + 4]
        mov     edx, [ecx + 12]
        mov     esi, [ecx + 16]
        mov     edi, [ecx + 20]
        mov     ebp, [ecx + 24]
        mov     ecx, [ecx + 8]
        call    [esp]
        pushfd
        push    ecx
        mov     ecx, [esp + 12]         ; ecx, flags, proc, c
        mov     [ecx], eax
        mov     [ecx + 4], ebx
        mov     [ecx + 12], edx
        mov     [ecx + 16], esi
        mov     [ecx + 20], edi
        mov     [ecx + 24], ebp
        pop     eax
        mov     [ecx + 8], eax
        pop     eax                     ; flags
        add     esp, 8
        pop     edi
        pop     esi
        pop     ebx
        pop     ebp
        cld
        ret

; Register-based VMM services. Each service's thunk (vmm.c) is
;       push id ; push handler ; jmp regsvc_common
; and the C handler gets a struct sregs * (PUSHAD, EFLAGS, handler, id,
; return address). Registers and flags it changes there are what the
; caller gets back.
regsvc_common:
        pushfd
        pushad
        cld
        mov     eax, [esp + 36]
        push    esp
        call    eax
        add     esp, 4
        popad
        popfd
        lea     esp, [esp + 8]
        ret
