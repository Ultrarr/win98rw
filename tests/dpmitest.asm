; DPMITEST.COM - a small 32-bit DPMI client for the win98rw DPMI host:
; switches to protected mode, calls real mode (INT 31h/0300h and plain
; INT 21h reflection), creates 32-bit code and data descriptors, allocates
; and tests 1 MiB of extended memory, handles timer IRQs with its own
; protected-mode handler, uses DOS memory, and exits from protected mode.
; Usage: DPMITEST [/T]. Exit code = number of the failed check, 0 = pass.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16
        org     100h

start:
        cld
        call    parse_args
        mov     si, 81h                 ; /B: end with a broken stack (see .bad)
        movzx   cx, byte [80h]
.sw:    jcxz    .sw_done
        lodsb
        dec     cx
        cmp     al, '/'
        jne     .sw
        jcxz    .sw_done
        mov     al, [si]
        or      al, 20h
        cmp     al, 'k'                 ; /K: the same with a stack in the kernel
        jne     .notk
        mov     byte [badstack], 2
        jmp     .sw_done
.notk:  cmp     al, 'b'
        jne     .sw
        mov     byte [badstack], 1
.sw_done:
        mov     si, msg_banner
        call    print
        mov     [rmseg], cs

        mov     ah, 4Ah                 ; keep 64 KiB, give the rest back
        mov     bx, 1000h
        int     21h

        mov     ax, 1687h               ; 1: DPMI host with 32-bit support
        int     2Fh
        test    ax, ax
        jnz     .f1
        test    bl, 1
        jz      .f1
        mov     [entry], di
        mov     [entry+2], es
        mov     bx, si                  ; host private data
        mov     ah, 48h
        int     21h
        jc      .f1
        mov     es, ax
        mov     ax, 1                   ; 2: switch, as a 32-bit client
        call    far [entry]
        jc      .f2
        jmp     pm16
.f1:    mov     al, 1
        mov     si, msg_f1
        jmp     fail
.f2:    mov     al, 2
        mov     si, msg_f2
        jmp     fail

; ---- protected mode, 16-bit code segment ----
pm16:
        mov     [pm_ds], ds
        mov     si, msg_pm
        call    print                   ; INT 21h/02h reflected to real mode

        mov     dword [rm_eax], 0900h   ; 3: INT 31h/0300h: DOS print string
        mov     dword [rm_edx], msg_dollar
        mov     ax, [rmseg]
        mov     [rm_ds], ax
        mov     ax, 0300h
        mov     bx, 21h
        xor     cx, cx
        push    ds
        pop     es
        mov     edi, rmcs
        int     31h
        mov     al, 3
        mov     si, msg_f3
        jc      fail

        mov     ax, 0400h               ; 4: version 0.90
        int     31h
        cmp     ax, 005Ah
        mov     al, 4
        mov     si, msg_f4
        jne     fail

        xor     ax, ax                  ; 5: 32-bit code descriptor
        mov     cx, 2
        int     31h
        mov     si, msg_f5
        jc      .f5
        mov     [code32], ax
        add     ax, 8
        mov     [mem_sel], ax
        mov     bx, [code32]
        movzx   edx, word [rmseg]
        shl     edx, 4
        mov     ecx, edx
        shr     ecx, 16
        mov     ax, 0007h
        int     31h
        jc      .f5
        mov     ax, 0008h
        xor     cx, cx
        mov     dx, 0FFFFh
        int     31h
        jc      .f5
        mov     ax, 0009h
        mov     cx, 40FAh               ; 32-bit, ring 3 code
        int     31h
        jc      .f5
        push    word [code32]
        push    word pm32
        retf
.f5:    mov     al, 5
        jmp     fail

; ---- protected mode, 32-bit code segment ----
        bits    32
pm32:
        mov     esi, msg_32
        call    print32

        mov     ax, 0501h               ; 6: allocate 1 MiB
        mov     bx, 10h
        xor     cx, cx
        int     31h
        jc      .f6
        mov     [mem_handle], di
        mov     [mem_handle+2], si
        mov     dx, cx                  ; linear base -> data descriptor
        mov     cx, bx
        mov     bx, [mem_sel]
        mov     ax, 0007h
        int     31h
        jc      .f6
        mov     ax, 0008h
        mov     cx, 000Fh
        mov     dx, 0FFFFh
        int     31h
        jc      .f6
        mov     ax, 0009h
        mov     cx, 40F2h               ; 32-bit, ring 3 data
        int     31h
        jc      .f6

        push    es                      ; 7: fill and verify 1 MiB
        mov     es, [mem_sel]
        xor     edi, edi
        mov     ecx, 40000h
        mov     eax, 12345678h
.fill:  stosd
        add     eax, 9E3779B9h
        loop    .fill
        xor     edi, edi
        mov     ecx, 40000h
        mov     eax, 12345678h
.chk:   cmp     [es:edi], eax
        jne     .f7
        add     edi, 4
        add     eax, 9E3779B9h
        loop    .chk
        pop     es
        mov     esi, msg_mem
        call    print32
        jmp     .t8
.f6:    mov     al, 6
        mov     esi, msg_f6
        jmp     fail32
.f7:    pop     es
        mov     al, 7
        mov     esi, msg_f7
        jmp     fail32

.t8:    cmp     byte [badstack], 0
        jne     .bad
        mov     ah, 30h                 ; 8: INT 21h reflected from 32-bit PM
        int     21h
        cmp     al, 3
        jae     .t9
        mov     al, 8
        mov     esi, msg_f8
        jmp     fail32

.t9:    mov     ax, 0204h               ; 9: own PM handler for the timer IRQ
        mov     bl, 08h
        int     31h
        mov     [old8], edx
        mov     [old8+4], cx
        mov     ax, 0205h
        mov     bl, 08h
        mov     cx, [code32]
        mov     edx, timer32
        int     31h
        sti
        mov     ecx, 10000000h
.w:     cmp     dword [ticks], 3
        jae     .got
        loop    .w
.got:   mov     ax, 0205h
        mov     bl, 08h
        mov     cx, [old8+4]
        mov     edx, [old8]
        int     31h
        cmp     dword [ticks], 3
        jae     .t10
        mov     al, 9
        mov     esi, msg_f9
        jmp     fail32

.t10:   mov     esi, msg_irq
        call    print32
        mov     ax, 0100h               ; 10: DOS memory through a selector
        mov     bx, 10h
        int     31h
        jc      .f10
        push    es
        mov     es, dx
        mov     dword [es:0], 0CAFEF00Dh
        cmp     dword [es:0], 0CAFEF00Dh
        pop     es
        jne     .f10
        mov     ax, 0101h
        int     31h
        jc      .f10

        mov     ax, 0502h               ; 11: free the 1 MiB block
        mov     di, [mem_handle]
        mov     si, [mem_handle+2]
        int     31h
        jc      .f11

        mov     esi, msg_pass
        call    print32
        mov     ax, 4C00h               ; exit straight from protected mode
        int     21h
.f10:   mov     al, 10
        mov     esi, msg_f10
        jmp     fail32
.f11:   mov     al, 11
        mov     esi, msg_f11
        jmp     fail32

; DPMITEST /B and /K: a client whose stack pointer is garbage (/B: unmapped
; memory, /K: the kernel's own) when an interrupt
; arrives for its protected-mode handler, and that hands the host a
; pointer into the kernel. The host must end the client (a fault report
; in the log) and DOS must go on; getting past either is a failure.
.bad:   mov     esi, msg_bad
        call    print32
        mov     ax, 0204h
        mov     bl, 08h
        int     31h
        mov     [old8], edx
        mov     [old8+4], cx
        mov     ax, 0205h
        mov     bl, 08h
        mov     cx, [code32]
        mov     edx, timer32
        int     31h
        cmp     byte [badstack], 2
        jne     .nomap
        mov     ax, 0007h               ; /K: the block's selector now points into
        mov     bx, [mem_sel]           ; the kernel, and the stack at its code
        mov     cx, 0C001h              ; (C0010000h + F1000h = C0101000h)
        xor     dx, dx
        int     31h
        mov     ss, [mem_sel]
        mov     esp, 000F1000h
        jmp     .go
.nomap: mov     ss, [mem_sel]           ; the 1 MiB block, as a 32-bit stack
        mov     esp, 80000000h          ; far past its end: nothing is mapped there
.go:    sti
        mov     ecx, 40000000h
.spin:  loop    .spin
        mov     al, 12
        out     0F4h, al
        jmp     $

timer32:
        push    ds
        mov     ds, [cs:pm_ds]
        inc     dword [ticks]
        pop     ds
        jmp     far [cs:old8]           ; chain to the host's default handler

; ESI = string, printed with INT 21h/02h (reflected) and to port 0E9h
print32:
        push    eax
        push    edx
.n:     lodsb
        test    al, al
        jz      .e
        cmp     byte [testmode], 0
        je      .nd
        out     0E9h, al
.nd:    mov     dl, al
        mov     ah, 2
        int     21h
        jmp     .n
.e:     pop     edx
        pop     eax
        ret

fail32: call    print32
        cmp     byte [testmode], 0
        je      .x
        out     0F4h, al
.x:     mov     ah, 4Ch
        int     21h

        bits    16
%include "common.inc"

msg_banner db 'DPMITEST', 13, 10, 0
msg_bad    db 'DPMITEST: breaking the stack, the host must end this program', 13, 10, 0
badstack   db 0
msg_pm     db 'Protected mode: entered, INT 21h reflection works', 13, 10, 0
msg_dollar db 'Real-mode call through INT 31h/0300h works', 13, 10, '$'
msg_32     db '32-bit code segment running', 13, 10, 0
msg_mem    db '1 MiB of extended memory allocated and verified', 13, 10, 0
msg_irq    db 'Timer IRQs reach the protected-mode handler', 13, 10, 0
msg_f1     db 'FAIL 1: no DPMI host with 32-bit support', 13, 10, 0
msg_f2     db 'FAIL 2: mode switch failed', 13, 10, 0
msg_f3     db 'FAIL 3: INT 31h/0300h failed', 13, 10, 0
msg_f4     db 'FAIL 4: wrong DPMI version', 13, 10, 0
msg_f5     db 'FAIL 5: descriptor management failed', 13, 10, 0
msg_f6     db 'FAIL 6: memory allocation failed', 13, 10, 0
msg_f7     db 'FAIL 7: memory verify failed', 13, 10, 0
msg_f8     db 'FAIL 8: INT 21h reflection from 32-bit code failed', 13, 10, 0
msg_f9     db 'FAIL 9: no timer IRQs in the protected-mode handler', 13, 10, 0
msg_f10    db 'FAIL 10: DOS memory allocation failed', 13, 10, 0
msg_f11    db 'FAIL 11: freeing memory failed', 13, 10, 0
msg_pass   db 'DPMITEST: PASS', 13, 10, 0
           align 4
entry      dd 0
old8       dd 0
           dw 0
ticks      dd 0
mem_handle dd 0
rmseg      dw 0
pm_ds      dw 0
code32     dw 0
mem_sel    dw 0
           align 4
rmcs:
rm_edi     dd 0
rm_esi     dd 0
rm_ebp     dd 0
           dd 0
rm_ebx     dd 0
rm_edx     dd 0
rm_ecx     dd 0
rm_eax     dd 0
rm_flags   dw 0
rm_es      dw 0
rm_ds      dw 0
rm_fs      dw 0
rm_gs      dw 0
rm_ip      dw 0
rm_cs      dw 0
rm_sp      dw 0
rm_ss      dw 0
