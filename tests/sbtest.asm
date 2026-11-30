; SBTEST.COM - plays two short blocks on a Sound Blaster 16 the way DOS
; games do: DSP reset and version, then an 8-bit single-cycle transfer on
; the low DMA channel and a 16-bit one on the high channel, each ending in
; an IRQ that the handler acknowledges. Under the kernel this exercises the
; virtual PIC and DMA controller, or a sound VxD (SB16.VXD) and our VPICD
; and VDMAD when one owns the card. Port, IRQ and channels come from
; BLASTER (A220 I5 D1 H5); without BLASTER the test is skipped.
; With /V the test runs in a new VM (INT 2Fh AH=D9h), like a game in a DOS
; box: a sound VxD treats VM 1 as the system VM, where Windows would run.
; Usage: SBTEST [/T] [/V]. Exit codes: 1 no DSP, 2 not a DSP 4.x, 3 no
; 8-bit IRQ, 4 no 16-bit IRQ, 5 bad BLASTER, 6 no new VM, 7 the new VM did
; not finish.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16
        org     100h

LEN     equ     512                     ; bytes per block
COMM    equ     0F0h                    ; result from the new VM, in segment 40h

start:
        cld
        call    parse_args
        mov     si, msg_banner
        call    print
        call    want_vm
        jnc     .here
        push    es                      ; ---- /V: run it in a new VM ----
        mov     ax, 40h
        mov     es, ax
        mov     byte [es:COMM], 0
        pop     es
        mov     ax, 0D900h
        int     2Fh
        cmp     al, 0FFh
        jne     .novm
        mov     ax, 0D901h
        int     2Fh
        jc      .novm
        test    ax, ax
        jz      .child
        push    es                      ; VM 1: wait up to 5 s for the result
        mov     ax, 40h
        mov     es, ax
        mov     dx, [es:6Ch]
.wait:  mov     al, [es:COMM]
        test    al, al
        jnz     .res
        mov     ax, 0D905h
        int     2Fh
        mov     ax, [es:6Ch]
        sub     ax, dx
        cmp     ax, 91
        jb      .wait
        pop     es
        mov     al, 7
        mov     si, msg_f7
        jmp     sfail
.res:   pop     es
        dec     al
        jmp     finish
.novm:  mov     al, 6
        mov     si, msg_f6
        jmp     sfail
.child: mov     byte [in_child], 1
        mov     si, msg_child
        call    print
.here:
        call    get_blaster
        jnc     .have
        mov     si, msg_skip
        call    print
        xor     al, al
        jmp     done
.have:  cmp     word [base], 0
        je      .badenv
        cmp     byte [irq], 15
        ja      .badenv
        cmp     byte [dma8], 3
        ja      .badenv
        cmp     byte [dma16], 4
        jb      .badenv
        cmp     byte [dma16], 7
        jbe     .envok
.badenv:
        mov     al, 5
        mov     si, msg_f5
        jmp     sfail
.envok:
        ; ---- DSP reset ----
        mov     dx, [base]
        add     dx, 6
        mov     al, 1
        out     dx, al
        mov     cx, 100
.dl:    in      al, dx
        loop    .dl
        xor     al, al
        out     dx, al
        call    dsp_read
        jc      .nodsp
        cmp     al, 0AAh
        je      .reset_ok
.nodsp: mov     al, 1
        mov     si, msg_f1
        jmp     sfail
.reset_ok:
        mov     al, 0E1h                ; DSP version
        call    dsp_write
        call    dsp_read
        mov     [ver], al
        call    dsp_read
        mov     [ver + 1], al
        cmp     byte [ver], 4
        je      .v4
        mov     al, 2
        mov     si, msg_f2
        jmp     sfail
.v4:    mov     al, [ver]
        add     al, '0'
        mov     [msg_ver + 12], al
        movzx   ax, byte [ver + 1]
        mov     bl, 10
        div     bl
        add     ax, '00'
        mov     [msg_ver + 14], ax
        mov     si, msg_ver
        call    print

        ; ---- IRQ handler ----
        mov     al, [irq]
        mov     bl, 08h
        cmp     al, 8
        jb      .lo
        mov     bl, 70h - 8
.lo:    add     bl, al
        mov     [vec], bl
        xor     ax, ax
        mov     es, ax
        movzx   di, bl
        shl     di, 2
        cli
        mov     eax, [es:di]
        mov     [oldvec], eax
        mov     word [es:di], isr
        mov     [es:di + 2], cs
        call    unmask
        sti

        mov     al, 0D1h                ; speaker on
        call    dsp_write
        mov     al, 41h                 ; output rate 11025 Hz
        call    dsp_write
        mov     al, 2Bh
        call    dsp_write
        mov     al, 11h
        call    dsp_write

        ; ---- 8-bit single cycle on the low channel ----
        call    dma8_setup
        mov     word [irqs8], 0
        mov     al, 0C0h                ; 8-bit output, single cycle
        call    dsp_write
        mov     al, 00h                 ; mono, unsigned
        call    dsp_write
        mov     al, (LEN - 1) & 0FFh
        call    dsp_write
        mov     al, (LEN - 1) >> 8
        call    dsp_write
        mov     bx, irqs8
        call    wait_irq
        jnc     .ok8
        call    restore
        mov     al, 3
        mov     si, msg_f3
        jmp     sfail
.ok8:   mov     si, msg_ok8
        call    print

        ; ---- 16-bit single cycle on the high channel ----
        call    dma16_setup
        mov     word [irqs16], 0
        mov     al, 0B0h                ; 16-bit output, single cycle
        call    dsp_write
        mov     al, 10h                 ; mono, signed
        call    dsp_write
        mov     al, (LEN / 2 - 1) & 0FFh
        call    dsp_write
        mov     al, (LEN / 2 - 1) >> 8
        call    dsp_write
        mov     bx, irqs16
        call    wait_irq
        jnc     .ok16
        call    restore
        mov     al, 4
        mov     si, msg_f4
        jmp     sfail
.ok16:  mov     si, msg_ok16
        call    print

        call    restore
        mov     si, msg_pass
        call    print
        xor     al, al
        jmp     done

; ---- helpers ----

sfail:  call    print
; AL = exit code; from the new VM it goes to VM 1, which exits with it
done:   cmp     byte [in_child], 0
        je      finish
        push    40h
        pop     es
        inc     al
        mov     [es:COMM], al
        mov     ax, 0D902h
        int     2Fh

; CF if the command line has /V
want_vm:
        mov     si, 81h
        movzx   cx, byte [80h]
.n:     jcxz    .no
        lodsb
        dec     cx
        cmp     al, '/'
        jne     .n
        jcxz    .no
        lodsb
        dec     cx
        or      al, 20h
        cmp     al, 'v'
        jne     .n
        stc
        ret
.no:    clc
        ret

; waits up to about a second for word [bx] to become nonzero; CF if not
wait_irq:
        push    es
        mov     ax, 40h
        mov     es, ax
        mov     dx, [es:6Ch]
.w:     cmp     word [bx], 0
        jne     .y
        mov     ax, [es:6Ch]
        sub     ax, dx
        cmp     ax, 18
        jb      .w
        pop     es
        stc
        ret
.y:     pop     es
        clc
        ret

dsp_write:
        push    cx
        push    dx
        mov     ah, al
        mov     dx, [base]
        add     dx, 0Ch
        mov     cx, 0FFFFh
.w:     in      al, dx
        test    al, 80h
        loopnz  .w
        mov     al, ah
        out     dx, al
        pop     dx
        pop     cx
        ret

; AL = byte; CF on timeout
dsp_read:
        push    cx
        push    dx
        mov     dx, [base]
        add     dx, 0Eh
        mov     cx, 0FFFFh
.w:     in      al, dx
        test    al, 80h
        jnz     .r
        loop    .w
        pop     dx
        pop     cx
        stc
        ret
.r:     sub     dx, 4
        in      al, dx
        pop     dx
        pop     cx
        clc
        ret

unmask:
        mov     cl, [irq]
        cmp     cl, 8
        jb      .m
        in      al, 21h                 ; cascade
        and     al, ~4
        out     21h, al
        sub     cl, 8
        mov     ah, 1
        shl     ah, cl
        not     ah
        in      al, 0A1h
        and     al, ah
        out     0A1h, al
        ret
.m:     mov     ah, 1
        shl     ah, cl
        not     ah
        in      al, 21h
        and     al, ah
        out     21h, al
        ret

restore:
        cli
        mov     cl, [irq]
        mov     ah, 1
        cmp     cl, 8
        jb      .m
        sub     cl, 8
        shl     ah, cl
        in      al, 0A1h
        or      al, ah
        out     0A1h, al
        jmp     .v
.m:     shl     ah, cl
        in      al, 21h
        or      al, ah
        out     21h, al
.v:     xor     ax, ax
        mov     es, ax
        movzx   di, byte [vec]
        shl     di, 2
        mov     eax, [oldvec]
        mov     [es:di], eax
        sti
        mov     al, 0D3h                ; speaker off
        jmp     dsp_write

; linear address of a LEN byte buffer that does not cross 64 KiB
; (128 KiB for the high channel) -> EAX
buffer:
        mov     ax, cs
        movzx   eax, ax
        shl     eax, 4
        movzx   ebx, word [bufp]
        add     eax, ebx
        mov     ebx, eax
        and     ebx, 0FFFFh
        add     ebx, LEN
        cmp     ebx, 10000h
        jbe     .ok
        add     eax, LEN
.ok:    ret

dma8_setup:
        call    buffer
        mov     ebx, eax
        mov     cl, [dma8]
        mov     al, cl
        or      al, 4
        out     0Ah, al                 ; mask
        out     0Ch, al                 ; flip-flop
        mov     al, 48h                 ; single, memory to device
        or      al, cl
        out     0Bh, al
        movzx   dx, cl
        shl     dx, 1                   ; address port 0, 2, 4, 6
        mov     al, bl
        out     dx, al
        mov     al, bh
        out     dx, al
        inc     dx                      ; count port
        mov     al, (LEN - 1) & 0FFh
        out     dx, al
        mov     al, (LEN - 1) >> 8
        out     dx, al
        movzx   si, cl
        movzx   dx, byte [page8 + si]
        mov     eax, ebx
        shr     eax, 16
        out     dx, al
        mov     al, cl
        out     0Ah, al                 ; unmask
        ret

dma16_setup:
        call    buffer
        mov     ebx, eax
        mov     cl, [dma16]
        sub     cl, 4
        mov     al, cl
        or      al, 4
        out     0D4h, al
        out     0D8h, al
        mov     al, 48h
        or      al, cl
        out     0D6h, al
        movzx   dx, cl
        shl     dx, 2
        add     dx, 0C0h                ; address C0, C4, C8, CC
        mov     eax, ebx
        shr     eax, 1                  ; word address
        out     dx, al
        mov     al, ah
        out     dx, al
        add     dx, 2                   ; count
        mov     al, (LEN / 2 - 1) & 0FFh
        out     dx, al
        mov     al, (LEN / 2 - 1) >> 8
        out     dx, al
        movzx   si, cl
        movzx   dx, byte [page16 + si]
        mov     eax, ebx
        shr     eax, 16
        and     al, 0FEh
        out     dx, al
        mov     al, cl
        out     0D4h, al
        ret

isr:
        push    ax
        push    dx
        push    ds
        push    cs
        pop     ds
        mov     dx, [base]
        add     dx, 4
        mov     al, 82h                 ; interrupt status
        out     dx, al
        inc     dx
        in      al, dx
        mov     ah, al
        test    ah, 1
        jz      .n8
        mov     dx, [base]
        add     dx, 0Eh
        in      al, dx
        inc     word [irqs8]
.n8:    test    ah, 2
        jz      .n16
        mov     dx, [base]
        add     dx, 0Fh
        in      al, dx
        inc     word [irqs16]
.n16:   mov     al, 20h
        cmp     byte [irq], 8
        jb      .e
        out     0A0h, al
.e:     out     20h, al
        pop     ds
        pop     dx
        pop     ax
        iret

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

%include "common.inc"

s_blaster  db 'BLASTER=', 0
msg_banner db 'SBTEST: Sound Blaster 16 playback with IRQ and DMA', 13, 10, 0
msg_skip   db 'SBTEST: SKIP (no BLASTER)', 13, 10, 0
msg_ver    db 'SBTEST: DSP 0.00', 13, 10, 0
msg_ok8    db 'SBTEST: 8-bit block played, IRQ seen', 13, 10, 0
msg_ok16   db 'SBTEST: 16-bit block played, IRQ seen', 13, 10, 0
msg_pass   db 'SBTEST: PASS', 13, 10, 0
msg_f1     db 'SBTEST: FAIL no DSP at the BLASTER port', 13, 10, 0
msg_f2     db 'SBTEST: FAIL not a DSP 4.xx', 13, 10, 0
msg_f3     db 'SBTEST: FAIL no IRQ after the 8-bit block', 13, 10, 0
msg_f4     db 'SBTEST: FAIL no IRQ after the 16-bit block', 13, 10, 0
msg_f6     db 'SBTEST: FAIL cannot create a VM', 13, 10, 0
msg_f7     db 'SBTEST: FAIL the new VM did not finish', 13, 10, 0
msg_child  db 'SBTEST: running in a new VM', 13, 10, 0
msg_f5     db 'SBTEST: FAIL bad BLASTER (need A, I, D and H)', 13, 10, 0
page8      db 87h, 83h, 81h, 82h
page16     db 8Fh, 8Bh, 89h, 8Ah
base       dw 0
irq        db 0FFh
dma8       db 0FFh
dma16      db 0FFh
vec        db 0
in_child   db 0
ver        db 0, 0
oldvec     dd 0
irqs8      dw 0
irqs16     dw 0
bufp       dw sbuf
           align 16
sbuf       times 2 * LEN db 80h
