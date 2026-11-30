; BLASTER from the environment (A220 I5 D1 H5 ...), shared by the tests.
; SPDX-License-Identifier: GPL-2.0-or-later

; BLASTER from the environment -> base, irq, dma8, dma16; CF if missing
get_blaster:
        push    es
        mov     es, [2Ch]
        xor     di, di
.var:   cmp     byte [es:di], 0
        je      .none
        mov     si, s_blaster
        mov     bx, di
.cmp:   lodsb
        test    al, al
        jz      .found
        cmp     al, [es:bx]             ; DOS keeps names upper case
        jne     .next
        inc     bx
        jmp     .cmp
.next:  mov     al, 0
        mov     cx, 0FFFFh
        repne   scasb
        jmp     .var
.none:  pop     es
        stc
        ret
.found: mov     si, bx                  ; after "BLASTER="
.item:  mov     al, [es:si]
        test    al, al
        jz      .done
        inc     si
        and     al, 0DFh
        mov     ch, al
        mov     bx, 16
        cmp     ch, 'A'
        je      .num
        mov     bx, 10
.num:   xor     dx, dx
.dig:   mov     al, [es:si]
        sub     al, '0'
        cmp     al, 9
        jbe     .d
        cmp     bx, 16
        jne     .end
        mov     al, [es:si]
        and     al, 0DFh
        sub     al, 'A'
        cmp     al, 5
        ja      .end
        add     al, 10
.d:     movzx   ax, al
        imul    dx, bx
        add     dx, ax
        inc     si
        jmp     .dig
.end:   cmp     ch, 'A'
        jne     .ni
        mov     [base], dx
.ni:    cmp     ch, 'I'
        jne     .nd
        mov     [irq], dl
.nd:    cmp     ch, 'D'
        jne     .nh
        mov     [dma8], dl
.nh:    cmp     ch, 'H'
        jne     .sk
        mov     [dma16], dl
.sk:    mov     al, [es:si]
        test    al, al
        jz      .done
        inc     si
        cmp     al, ' '
        jne     .sk
        jmp     .item
.done:  pop     es
        clc
        ret

s_blaster  db 'BLASTER=', 0
base       dw 0
irq        db 0FFh
dma8       db 0FFh
dma16      db 0FFh
