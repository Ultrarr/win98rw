; ARBTEST.COM - the kernel gives the sound card to one VM at a time
; (kernel/sndarb.c). A second VM (INT 2Fh AX=D901h) resets the Sound
; Blaster's DSP first and so takes the card; this VM must then not see the
; card (the reset reads FFh, not AAh); when the second VM ends, the card is
; free and this VM's reset works. Needs BLASTER (the port) and a Sound
; Blaster 16; without BLASTER it prints SKIP.
; Usage: ARBTEST [/T]. Exit code = number of the failed check, 0 = pass.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16
        org     100h

COMM    equ     0F0h                    ; 0040:00F0, shared by all VMs

%macro CHECK 2          ; condition-code-to-fail, check number (AL kept if it passes)
        j%-1    %%ok
        mov     al, %2
        mov     si, msg_f%2
        jmp     fail
%%ok:
%endmacro

start:
        cld
        call    parse_args
        mov     si, msg_banner
        call    print
        call    blaster
        jnc     .have
        mov     si, msg_skip
        call    print
        xor     al, al
        jmp     finish
.have:
        mov     ax, 0D903h              ; 1: the VM API, and how many VMs now
        int     2Fh
        mov     [nvms], bx
        push    es
        mov     ax, 40h
        mov     es, ax
        mov     word [es:COMM], 0
        pop     es
        mov     ax, 0D901h
        int     2Fh
        jc      .nofork
        test    ax, ax
        jz      child
.nofork:
        CHECK   c, 1

        mov     cx, 18 * 20             ; 2: the second VM took the card
.w1:    call    status
        test    al, al
        jnz     .got
        hlt
        loop    .w1
.got:   cmp     al, 1
        CHECK   ne, 2

        call    dsp_reset               ; 3: here the card is not there
        CHECK   nc, 3

        push    es                      ; let the second VM end
        mov     ax, 40h
        mov     es, ax
        mov     byte [es:COMM + 1], 1
        pop     es
        mov     di, 18 * 20             ; (D903h returns CX: count in DI)
.w2:    mov     ax, 0D903h
        int     2Fh
        cmp     bx, [nvms]
        jbe     .ended
        hlt
        dec     di
        jnz     .w2
        mov     al, 4
        mov     si, msg_f4
        jmp     fail
.ended:
        call    dsp_reset               ; 5: now it is free, and ours
        CHECK   c, 5

        mov     si, msg_pass
        call    print
        xor     al, al
        jmp     finish

; ------------------------------------------------------- the second VM
child:
        call    dsp_reset
        mov     al, 1
        jnc     .rep
        mov     al, 81h
.rep:   push    es
        mov     bx, 40h
        mov     es, bx
        mov     [es:COMM], al
        mov     cx, 18 * 30             ; until the first VM has looked
.w:     cmp     byte [es:COMM + 1], 0
        jne     .done
        hlt
        loop    .w
.done:  pop     es
        mov     ax, 0D902h
        int     2Fh
.hang:  hlt
        jmp     .hang

; ------------------------------------------------------- helpers
status:
        push    es
        mov     ax, 40h
        mov     es, ax
        mov     al, [es:COMM]
        pop     es
        ret

; resets the DSP at [base]: CF if it does not answer AAh
dsp_reset:
        mov     dx, [base]
        add     dx, 6
        mov     al, 1
        out     dx, al
        mov     cx, 64
.d:     in      al, dx
        loop    .d
        xor     al, al
        out     dx, al
        mov     dx, [base]
        add     dx, 0Eh
        mov     cx, 2000h
.p:     in      al, dx
        test    al, 80h
        jnz     .rd
        loop    .p
        stc
        ret
.rd:    mov     dx, [base]
        add     dx, 0Ah
        in      al, dx
        cmp     al, 0AAh
        je      .ok
        stc
        ret
.ok:    clc
        ret

; BLASTER's A field -> [base]; CF if there is none
blaster:
        mov     es, [2Ch]               ; the environment
        xor     di, di
.var:   cmp     byte [es:di], 0
        je      .none
        mov     si, v_blaster
        mov     bx, di
        mov     cx, 8
        repe    cmpsb
        je      .found
        mov     di, bx
        xor     al, al
        mov     cx, 0FFFFh
        repne   scasb
        jmp     .var
.found: mov     al, [es:di]
        test    al, al
        jz      .none
        inc     di
        or      al, 20h
        cmp     al, 'a'
        jne     .found
        xor     dx, dx
.hex:   mov     al, [es:di]
        cmp     al, '0'
        jb      .end
        cmp     al, '9'
        jbe     .num
        or      al, 20h
        cmp     al, 'a'
        jb      .end
        cmp     al, 'f'
        ja      .end
        sub     al, 'a' - 10
        jmp     .dig
.num:   sub     al, '0'
.dig:   shl     dx, 4
        or      dl, al
        inc     di
        jmp     .hex
.end:   push    cs
        pop     es
        mov     [base], dx
        test    dx, dx
        jz      .none2
        clc
        ret
.none:  push    cs
        pop     es
.none2: stc
        ret

%include "common.inc"

msg_banner db 'ARBTEST', 13, 10, 0
msg_skip   db 'ARBTEST: SKIP (no BLASTER)', 13, 10, 0
msg_f1     db 'FAIL 1: no second VM', 13, 10, 0
msg_f2     db 'FAIL 2: the second VM could not reset the DSP', 13, 10, 0
msg_f3     db 'FAIL 3: this VM saw the card while the other had it', 13, 10, 0
msg_f4     db 'FAIL 4: the second VM did not end', 13, 10, 0
msg_f5     db 'FAIL 5: the card did not come back when the VM ended', 13, 10, 0
msg_pass   db 'ARBTEST: PASS (the sound card, one VM at a time)', 13, 10, 0
v_blaster  db 'BLASTER='
           align 2
base       dw 0
nvms       dw 0
