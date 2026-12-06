; NEWVM.COM - runs a command, or a second command shell, in a new DOS VM
; under the win98rw kernel (like a DOS box of Windows 9x).
; Usage: NEWVM [command]. Without a command the new VM gets a shell and the
; screen; EXIT in it ends the VM. Ctrl+Alt+F1 .. F8 switch the screen and
; keyboard between VM 1 .. 8 (text mode only).
; Exit codes: 1 not running under win98rw, 2 the VM could not be created.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16
        org     100h

ENV_MAX equ     2048

start:
        cld
        mov     sp, stack_top
        mov     ax, 0D900h
        int     2Fh
        cmp     bx, 5739h
        je      .api
        mov     dx, msg_noapi
        mov     al, 1
        jmp     quit

.api:   ; command tail -> "/C command" (empty: interactive shell)
        mov     si, 81h
        movzx   cx, byte [80h]
.skip:  jcxz    .notail
        cmp     byte [si], ' '
        jne     .tail
        inc     si
        dec     cx
        jmp     .skip
.tail:  mov     di, tail + 1
        mov     word [di], '/C'
        mov     byte [di + 2], ' '
        add     di, 3
        rep     movsb
        mov     byte [di], 13
        lea     ax, [di - tail - 1]
        mov     [tail], al
        mov     byte [interactive], 0
        jmp     .env
.notail:
        mov     word [tail], 0D00h      ; length 0, CR

.env:   ; keep a copy of the environment and COMSPEC, then give the block back
        push    ds
        mov     ds, [2Ch]
        xor     si, si
        mov     di, envbuf
        mov     cx, ENV_MAX - 2
.ecopy: lodsb
        stosb
        test    al, al
        jnz     .enext
        cmp     byte [si], 0
        je      .eend
.enext: loop    .ecopy
.eend:  mov     byte [es:di], 0
        pop     ds
        sub     di, envbuf - 1
        mov     [envlen], di

        mov     si, envbuf              ; COMSPEC=...
.find:  cmp     byte [si], 0
        je      .cdone
        mov     di, s_comspec
        mov     bx, si
        mov     cx, 8
        repe    cmpsb
        je      .found
        mov     si, bx
.zero:  lodsb
        test    al, al
        jnz     .zero
        jmp     .find
.found: mov     di, comspec
.ccopy: lodsb
        stosb
        test    al, al
        jnz     .ccopy
.cdone:
        mov     es, [2Ch]
        mov     ah, 49h
        int     21h
        mov     word [2Ch], 0
        push    cs
        pop     es
        mov     bx, (prog_end - start + 100h + 15) / 16
        mov     ah, 4Ah                 ; keep only this program
        int     21h

        mov     ax, 0D901h
        int     2Fh
        jnc     .made
        mov     dx, msg_fail
        mov     al, 2
        jmp     quit
.made:  test    ax, ax
        jz      child
        mov     [vmid], ax
        cmp     byte [interactive], 0
        je      .say
        mov     bx, ax
        mov     ax, 0D904h              ; show the new VM
        int     2Fh
.say:   mov     al, byte [vmid]
        add     al, '0'
        mov     [msg_vmn], al
        mov     ah, 9
        mov     dx, msg_made
        int     21h
.done:  mov     ax, 4C00h
        int     21h

; DX = message, AL = exit code
quit:   push    ax
        mov     ah, 9
        int     21h
        pop     ax
        mov     ah, 4Ch
        int     21h

; ------------------------------------------------------ in the new VM
child:
        mov     bx, [envlen]
        add     bx, 15
        shr     bx, 4
        mov     ah, 48h
        int     21h
        jc      .noenv
        mov     es, ax
        mov     [pb_env], ax
        mov     si, envbuf
        xor     di, di
        mov     cx, [envlen]
        rep     movsb
.noenv: push    cs
        pop     es
        mov     [pb_tail + 2], cs
        mov     [pb_fcb1 + 2], cs
        mov     [pb_fcb2 + 2], cs
        mov     ax, 4B00h
        mov     dx, comspec
        mov     bx, pblock
        int     21h
        mov     ax, 0D902h              ; the shell or command ended: so does the VM
        int     2Fh
.hang:  hlt
        jmp     .hang

msg_noapi db 'NEWVM: not running under the win98rw kernel', 13, 10, '$'
msg_fail  db 'NEWVM: cannot create a VM', 13, 10, '$'
msg_made  db 'NEWVM: VM '
msg_vmn   db '?'
          db ' started (Ctrl+Alt+F1..F8 switch screens)', 13, 10, '$'
s_comspec db 'COMSPEC='
comspec   db 'C:\COMMAND.COM', 0
          times 80 db 0
interactive db 1

align 2
envlen  dw 0
vmid    dw 0
pblock:
pb_env  dw 0
pb_tail dw tail, 0
pb_fcb1 dw fcb, 0
pb_fcb2 dw fcb, 0
fcb     times 16 db 0
tail    db 0, 13
        times 128 db 0
envbuf  times ENV_MAX db 0
        times 512 db 0
stack_top:
prog_end:
