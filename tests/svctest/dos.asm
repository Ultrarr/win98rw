; SVCTEST.COM - the V86 part of SVCTEST.VXD's checks (vxd.asm): touches
; the ports, the page and the instruction the VxD has hooks for, waits
; for idle callbacks, a resumed VM and an NMI event. The VxD writes the
; results to port 0E9h. Runs on win98rw and in a Windows 98 DOS box.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     486
        bits    16
        org     100h

        mov     sp, stack_top           ; the DPMI host needs some memory
        mov     bx, (stack_top - $$ + 100h + 15) / 16
        mov     ah, 4Ah
        int     21h
        push    es
        xor     di, di
        mov     es, di
        mov     ax, 1684h
        mov     bx, 7A5Bh
        int     2Fh
        mov     [api], di
        mov     [api + 2], es
        mov     ax, es
        pop     es
        or      ax, di
        jnz     .found
        mov     dx, msg_none
        mov     ah, 9
        int     21h
        mov     si, msg_none
.e9:    lodsb
        cmp     al, '$'
        je      .none
        out     0E9h, al
        jmp     .e9
.none:  mov     ax, 4C01h
        int     21h

.found: mov     ax, 0D900h              ; on win98rw in a VM of its own, as a
        xor     bx, bx                  ; DOS box is: the system VM cannot be
        int     2Fh                     ; suspended
        cmp     bx, 5739h
        jne     .test
        mov     ax, 0D901h
        int     2Fh
        jc      .test
        mov     [child], ax
        test    ax, ax
        jz      .test
.wait:  mov     cx, 1
        call    wait_ticks
        mov     ax, 0D903h
        int     2Fh
        cmp     bx, 1
        ja      .wait
        mov     ax, 4C00h
        int     21h

.test:  xor     ax, ax
        call    far [api]               ; BX = the hooked page's segment
        mov     [page], bx
        mov     ah, 19h
        int     21h
        push    es
        mov     es, [page]
        mov     dx, 2C3h
        in      al, dx
        mov     ch, al
        mov     dx, 2C1h
        in      al, dx
        mov     bh, al
        dec     dx
        in      al, dx
        mov     bl, al
        out     dx, al                  ; and one write
        ud2
        mov     edx, [es:0]
        pop     es
        mov     ax, 1
        call    far [api]
        push    es
        mov     es, [page]
        mov     edx, [es:0]
        pop     es
        mov     ax, 2
        call    far [api]
        mov     ax, 3
        call    far [api]
        mov     cx, 4
        call    wait_ticks
        mov     ax, 4
        mov     cx, cs
        mov     dx, routine
        call    far [api]
        mov     cx, 9
        call    wait_ticks
        mov     ax, 5
        mov     bx, [calls]
        mov     cx, [flags]
        call    far [api]
        mov     cx, 4
        call    wait_ticks

        ; the last part in protected mode: a fault with a VxD's handler,
        ; then the VxD's protected-mode entry
        mov     ax, 1687h
        int     2Fh
        test    ax, ax
        jnz     .last
        mov     [host], di
        mov     [host + 2], es
        mov     bx, si
        mov     ah, 48h
        int     21h
        jc      .last
        mov     es, ax
        xor     ax, ax                  ; a 16-bit client
        call    far [host]
        jc      .last
        xor     di, di
        mov     ax, 1684h
        mov     bx, 7A5Bh
        int     2Fh
        mov     [api], di
        mov     [api + 2], es
        mov     ax, 5544h               ; tells the VxD the fault is ours
        ud2
.last:  mov     ax, 6
        call    far [api]
        cmp     word [child], 0
        jne     .end
        push    ds                      ; the VM made for the test ends, by
        pop     es                      ; INT 2Fh AX=D902h in real mode
        mov     di, rmregs
        mov     ax, 0300h
        mov     bx, 2Fh
        xor     cx, cx
        int     31h
        mov     ax, 0D902h              ; no DPMI: we are in V86 mode
        int     2Fh
.end:   mov     ax, 4C00h
        int     21h

; CX BIOS ticks, idle meanwhile
wait_ticks:
        push    es
        push    40h
        pop     es
.tick:  mov     bx, [es:6Ch]
.idle:  mov     ax, 1680h
        int     2Fh
        cmp     bx, [es:6Ch]
        je      .idle
        loop    .tick
        pop     es
        ret

routine:
        inc     word [cs:calls]
        pushf
        pop     word [cs:flags]
        iret

msg_none db     'SVCTEST: FAIL: SVCTEST.VXD is not loaded', 13, 10, '$'
api     dd      0
page    dw      0
child   dw      0FFFFh                  ; 0 in the VM made for the test
calls   dw      0
flags   dw      0FFFFh
host    dd      0
rmregs  times 7 dd 0
        dd      0D902h                  ; EAX
        times 9 dw 0
stack_top equ    $ + 800h
