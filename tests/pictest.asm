; PICTEST.COM - moves the master PIC to vector 50h, as some games and DOS
; extenders do, and checks that timer IRQs then arrive at INT 50h; then
; moves it back and checks the BIOS tick again. The timer's handler must
; also see IRQ 0 in service at the PIC (OCW3 0Bh).
; Usage: PICTEST [/T]. Exit codes: 1 no IRQ at new base, 2 none after restore,
; 3 IRQ 0 not in service in its handler.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16
        org     100h

start:
        cld
        call    parse_args
        mov     si, msg_banner
        call    print

        xor     ax, ax
        mov     es, ax
        mov     eax, [es:08h*4]         ; real BIOS timer handler
        mov     [old08], eax
        mov     eax, [es:50h*4]
        mov     [old50], eax
        cli
        mov     word [es:50h*4], int50
        mov     [es:50h*4+2], cs
        mov     bl, 50h
        call    pic_base
        sti
        mov     ecx, 8000000h
.w:     cmp     word [count], 3
        jae     .got
        dec     ecx
        jnz     .w
.got:   cli
        mov     bl, 08h
        call    pic_base
        mov     eax, [old50]
        mov     [es:50h*4], eax
        sti
        cmp     word [count], 3
        jae     .ok1
        mov     al, 1
        mov     si, msg_f1
        jmp     fail
.ok1:   cmp     byte [no_isr], 0
        je      .ok3
        mov     al, 3
        mov     si, msg_f3
        jmp     fail
.ok3:   mov     si, msg_moved
        call    print

        mov     ax, 40h                 ; BIOS tick after restoring the base
        mov     es, ax
        mov     bx, [es:6Ch]
        mov     ecx, 8000000h
.t:     cmp     bx, [es:6Ch]
        jne     .ok2
        dec     ecx
        jnz     .t
        mov     al, 2
        mov     si, msg_f2
        jmp     fail
.ok2:   mov     si, msg_pass
        call    print
        xor     al, al
        jmp     finish

; reinitialise the master PIC with vector base BL, keeping its mask
pic_base:
        in      al, 21h
        mov     ah, al
        mov     al, 11h                 ; ICW1: edge, cascade, ICW4
        out     20h, al
        mov     al, bl                  ; ICW2: base
        out     21h, al
        mov     al, 04h                 ; ICW3: slave on IRQ 2
        out     21h, al
        mov     al, 01h                 ; ICW4: 8086 mode
        out     21h, al
        mov     al, ah
        out     21h, al
        ret

int50:  inc     word [cs:count]
        push    ax
        mov     al, 0Bh                 ; the next read is the in-service register
        out     20h, al
        in      al, 20h
        test    al, 1
        jnz     .in
        mov     byte [cs:no_isr], 1
.in:    mov     al, 0Ah                 ; back to the request register
        out     20h, al
        pop     ax
        jmp     far [cs:old08]          ; the BIOS handler does the EOI

%include "common.inc"

msg_banner db 'PICTEST', 13, 10, 0
msg_moved  db 'Timer IRQ arrives at the vector DOS chose (50h)', 13, 10, 0
msg_f1     db 'FAIL 1: no timer IRQ at INT 50h after moving the PIC', 13, 10, 0
msg_f2     db 'FAIL 2: BIOS timer stopped after moving the PIC back', 13, 10, 0
msg_f3     db 'FAIL 3: IRQ 0 is not in service at the PIC in its handler', 13, 10, 0
msg_pass   db 'PICTEST: PASS', 13, 10, 0
           align 4
old08      dd 0
old50      dd 0
count      dw 0
no_isr     db 0
