; DEVTEST.COM - lets DEVTEST.VXD (dev.asm) run the checks that need a VM
; with a floating point state and gives the verdict on port 0E9h.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     486
        bits    16
        org     100h

        push    es
        xor     di, di
        mov     es, di
        mov     ax, 1684h
        mov     bx, 7A5Ch
        int     2Fh
        mov     [api], di
        mov     [api + 2], es
        mov     ax, es
        pop     es
        or      ax, di
        jz      .out
        fninit
        fldpi                           ; a register the VxD looks for
        fwait
        xor     ax, ax
        call    far [api]
        push    es
        mov     ax, 40h                 ; three seconds for the Configuration
        mov     es, ax                  ; Manager to work
        mov     cx, 55
.wait:  mov     ax, [es:6Ch]
.tick:  push    ax
        mov     ax, 1680h
        int     2Fh
        pop     ax
        cmp     ax, [es:6Ch]
        je      .tick
        loop    .wait
        pop     es
        fstp    dword [value]           ; the VxD put 2.0 there
        fwait
        mov     bx, [value + 2]
        mov     ax, 1
        call    far [api]
.out:   mov     ax, 4C00h
        int     21h

        align   4
value   dd      0
api     dw      0, 0
