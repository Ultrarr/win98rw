; VCPI mode switches (kernel/vcpi.c, docs/VCPI.md).
;
; vcpi_tramp is copied into two pages that both address spaces map at
; VCPI_TRAMP (110000h): the kernel's (VM 1's page table) and the client's
; (the page table copy DE01h gives it). Page 0: the server's entry for the
; client's far calls (offset 0), the switch into the client (offset 200h,
; entered by the kernel with its flat selectors) and the data the kernel
; and the code share (offset 800h, struct vcpi_tdata in vcpi.c). Page 1:
; the pool of free pages for DE03h-DE05h called from protected mode.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        bits    32

TRAMP   equ     110000h
TO_CLIENT equ   200h
D       equ     800h                    ; struct vcpi_tdata
POOL    equ     1000h                   ; count, then the pages
POOL_MAX equ    1023

; struct vcpi_tdata (vcpi.c)
K_CR3   equ     D + 0
K_GDTR  equ     D + 4
K_IDTR  equ     D + 12
K_ENTRY equ     D + 20                  ; offset, selector
C_CR3   equ     D + 28
C_GDTR  equ     D + 32
C_IDTR  equ     D + 40
C_LDT   equ     D + 48
C_TR    equ     D + 50
C_EIP   equ     D + 52                  ; EIP, CS
R_EBX   equ     D + 60
R_ECX   equ     D + 64
R_EDX   equ     D + 68
R_ESI   equ     D + 72
R_EDI   equ     D + 76
R_EBP   equ     D + 80
FRAME   equ     D + 84                  ; EIP CS EFLAGS ESP SS ES DS FS GS

        section .data
        global  vcpi_tramp, vcpi_tramp_end
        align   16
vcpi_tramp:

; ---- the server's entry: CALL FAR from the client's protected mode ----
; CS = the code descriptor DE01h gave (base TRAMP), CS+8 its data one.
from_client:
        pushfd
        cli
        push    ds
        push    eax
        mov     eax, cs
        add     eax, 8
        mov     ds, ax
        pop     eax
        cmp     ax, 0DE0Ch
        je      .switch
        cmp     ax, 0DE03h
        je      .count
        cmp     ax, 0DE04h
        je      .alloc
        cmp     ax, 0DE05h
        je      .free
        mov     ah, 8Fh                 ; not from protected mode
        jmp     .ret
.count: mov     edx, [POOL]
        xor     ah, ah
        jmp     .ret
.alloc: mov     edx, [POOL]
        test    edx, edx
        jz      .none
        dec     edx
        mov     [POOL], edx
        mov     edx, [POOL + 4 + edx * 4]
        xor     ah, ah
        jmp     .ret
.none:  mov     ah, 88h
        jmp     .ret
.free:  push    ecx
        mov     ecx, [POOL]
        cmp     ecx, POOL_MAX
        jae     .full
        and     edx, 0FFFFF000h
        mov     [POOL + 4 + ecx * 4], edx
        inc     ecx
        mov     [POOL], ecx
        pop     ecx
        xor     ah, ah
        jmp     .ret
.full:  pop     ecx
        mov     ah, 8Ah
.ret:   pop     ds
        popfd
        retf

; DE0Ch: to V86 mode. The client's stack: our EFLAGS and DS, its far
; return address, then the V86 frame (EIP CS EFLAGS ESP SS ES DS FS GS).
.switch:
        mov     [R_EBX], ebx
        mov     [R_ECX], ecx
        mov     [R_EDX], edx
        mov     [R_ESI], esi
        mov     [R_EDI], edi
        mov     [R_EBP], ebp
%assign i 0
%rep 9
        mov     eax, [ss:esp + 16 + i * 4]
        mov     [FRAME + i * 4], eax
%assign i i + 1
%endrep
        mov     eax, [K_CR3]
        mov     cr3, eax                ; this page stays where it is
        lgdt    [K_GDTR]
        lidt    [K_IDTR]
        jmp     far [K_ENTRY]           ; vcpi_from_client

; ---- into the client: the kernel jumps here (flat CS 08h, interrupts
; off) with C_* filled in ----
        times   TO_CLIENT - ($ - vcpi_tramp) db 0CCh
to_client:
        mov     eax, [TRAMP + C_CR3]
        mov     cr3, eax
        lgdt    [TRAMP + C_GDTR]
        lidt    [TRAMP + C_IDTR]
        movzx   eax, word [TRAMP + C_TR]
        and     eax, 0FFF8h
        jz      .notr
        add     eax, [TRAMP + C_GDTR + 2]
        and     byte [eax + 5], 0FDh    ; not busy, so that LTR takes it
        ltr     word [TRAMP + C_TR]
.notr:  lldt    word [TRAMP + C_LDT]
        mov     ebx, [TRAMP + R_EBX]
        mov     ecx, [TRAMP + R_ECX]
        mov     edx, [TRAMP + R_EDX]
        mov     edi, [TRAMP + R_EDI]
        mov     ebp, [TRAMP + R_EBP]
        jmp     far [TRAMP + C_EIP]

        times   D - ($ - vcpi_tramp) db 0CCh
vcpi_tramp_end:

; ---- back in the kernel (CS 08h, our GDT and IDT, the kernel's CR3) ----
        section .text
        global  vcpi_from_client
        extern  vcpi_back, vcpi_kstack
vcpi_from_client:
        mov     ax, 10h
        mov     ds, ax
        mov     es, ax
        mov     fs, ax
        mov     gs, ax
        mov     ss, ax
        mov     esp, [vcpi_kstack]
        push    2                       ; the client may leave DF, NT, AC set
        popfd
        call    vcpi_back               ; leaves for V86 mode
.hang:  hlt
        jmp     .hang
