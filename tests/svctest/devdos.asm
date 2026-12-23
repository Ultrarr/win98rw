; DEVTEST.COM - lets DEVTEST.VXD (dev.asm) run the checks that need a VM
; with a floating point state and gives the verdict on port 0E9h. Then it
; uses the VGA ports the VxD has taken over, on win98rw from a second VM
; too, which has no screen (as in a window); on Windows 98 SE run it in a
; window and full screen.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     486
        bits    16
        org     100h

DONE    equ     0F0h                    ; in segment 40h, which all VMs share

        call    entry
        jz      .out
        fninit
        fldpi                           ; a register the VxD looks for
        fwait
        xor     ax, ax
        call    far [api]
        mov     cx, 55                  ; three seconds for the Configuration
        call    wait_ticks              ; Manager to work
        call    vga
        call    other_vm
        fstp    dword [value]           ; the VxD put 2.0 there
        fwait
        mov     bx, [value + 2]
        mov     ax, 1
        call    far [api]
.out:   mov     ax, 4C00h
        int     21h

; the VxD's entry point into [api]; ZF: not loaded
entry:  push    es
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
        ret

; CX BIOS ticks, the rest of the time to others
wait_ticks:
        push    es
        mov     ax, 40h
        mov     es, ax
.wait:  mov     ax, [es:6Ch]
.tick:  push    ax
        mov     ax, 1680h
        int     2Fh
        pop     ax
        cmp     ax, [es:6Ch]
        je      .tick
        loop    .wait
        pop     es
        ret

; the same from a VM of win98rw without the screen (INT 2Fh AH=D9h)
other_vm:
        mov     ax, 0D900h
        int     2Fh
        cmp     al, 0FFh
        jne     .no
        cmp     bx, 5739h
        jne     .no
        push    es
        push    word 40h
        pop     es
        mov     byte [es:DONE], 0
        mov     ax, 0D901h
        int     2Fh
        jc      .ret
        test    ax, ax
        jz      .child
        mov     dx, 100                 ; at most about ten seconds
.wait:  mov     cx, 2
        call    wait_ticks
        cmp     byte [es:DONE], 0
        jne     .ret
        dec     dx
        jnz     .wait
.ret:   pop     es
.no:    ret
.child: call    entry
        call    vga
        mov     byte [es:DONE], 1
        mov     ax, 0D902h
        int     2Fh
.hang:  hlt
        jmp     .hang

; every kind of port instruction on ports taken over
vga:    mov     ax, 2
        call    far [api]
        mov     dx, 3D0h
        mov     eax, 11223344h
        out     dx, eax
        out     dx, ax
        mov     al, 77h
        out     dx, al
        mov     cx, 0
        call    step
        mov     dx, 3D0h
        mov     eax, 99887766h
        in      al, dx
        mov     cx, 1
        call    step
        mov     eax, 99887766h
        in      ax, dx
        mov     cx, 2
        call    step
        mov     eax, 99887766h
        in      eax, dx
        mov     cx, 3
        call    step
        push    es
        push    ds
        pop     es
        cld
        mov     si, bytes
        mov     cx, 2
        rep     outsw
        mov     di, value
        mov     cx, 2
        rep     insw
        pop     es
        mov     eax, [value]
        mov     cx, 4
        call    step
        mov     dx, 3C8h                ; a colour that text mode does not use
        mov     al, 40h
        out     dx, al
        inc     dx
        mov     si, bytes
        mov     cx, 3
        rep     outsb
        mov     cx, 5
        call    step
        mov     ax, 3                   ; a mode set is seen in every state
        int     10h
        mov     cx, 6
        call    step
        mov     ax, 4
        call    far [api]
        ret

; EAX = the value read, CX = the step
step:   pushad
        mov     ebx, eax
        mov     dx, cx
        mov     ax, 3
        call    far [api]
        popad
        ret

bytes   db      1, 2, 3, 4
        align   4
value   dd      0
api     dw      0, 0
