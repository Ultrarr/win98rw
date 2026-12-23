; STRTPRBD.COM - the DOS child of STRTPROB.EXE: writes the variables of its
; environment, one a line, to STRTPROB.OUT in the current folder.
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16
        org     100h

start:  mov     ah, 3Ch
        xor     cx, cx
        mov     dx, name
        int     21h
        jc      .bad
        mov     bx, ax
        mov     ds, [2Ch]
        xor     si, si
.var:   cmp     byte [si], 0
        je      .done
        mov     dx, si
.len:   lodsb
        test    al, al
        jnz     .len
        lea     cx, [si - 1]
        sub     cx, dx
        mov     ah, 40h
        int     21h
        push    ds
        push    cs
        pop     ds
        mov     dx, crlf
        mov     cx, 2
        mov     ah, 40h
        int     21h
        pop     ds
        jmp     .var
.done:  push    cs
        pop     ds
        mov     dx, last
        mov     cx, last_n
        mov     ah, 40h
        int     21h
        mov     ah, 3Eh
        int     21h
        mov     ax, 4C00h
        int     21h
.bad:   mov     ax, 4C01h
        int     21h

name:   db      'STRTPROB.OUT', 0
last:   db      'end of the DOS environment'
crlf:   db      13, 10
last_n  equ     $ - last
