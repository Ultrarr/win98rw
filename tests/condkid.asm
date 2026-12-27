; CONDKID.COM - the DOS program CONDOS.EXE (condos.c) starts from a console
; program. Its command tail is a list of steps:
;   o e   writes a line to standard output, to standard error
;   b     writes a line with the BIOS
;   h     writes a line with INT 21h AH=02h, 06h and 09h
;   g     writes 50000 bytes in one call
;   t     moves the file pointer of standard output to 2, writes there and
;         goes to the end again
;   i     copies standard input to standard output up to its end
;   l     reads a line (AH=0Ah) and writes it
;   c     reads a character (AH=08h) and writes it
;   s     writes 1 if standard input has a character waiting (AH=0Bh), else 0
;   n     writes the variable CONDOS
;   v     what handles 0, 1 and 2 are (AX=4400h), a line on standard output
;   w     waits 27 ticks (1.5 s) in a loop that gives no time away
;   k     waits for a key inside DOS
;   xNN   ends with exit code NN (hexadecimal)
;   p     becomes a DPMI client: writes a line, copies standard input as i
;         does and ends
; SPDX-License-Identifier: GPL-2.0-or-later
        cpu     386
        bits    16
        org     100h

start:  cld
        mov     si, 81h
next:   lodsb
        cmp     al, 13
        je      done
        cmp     al, 'o'
        je      out1
        cmp     al, 'e'
        je      err1
        cmp     al, 'b'
        je      bios
        cmp     al, 'i'
        je      copy
        cmp     al, 'v'
        je      view
        cmp     al, 'w'
        je      wait1
        cmp     al, 'k'
        je      key
        cmp     al, 'h'
        je      chars
        cmp     al, 'g'
        je      big
        cmp     al, 't'
        je      seek
        cmp     al, 'l'
        je      line
        cmp     al, 'c'
        je      char1
        cmp     al, 's'
        je      stat
        cmp     al, 'n'
        je      env
        cmp     al, 'p'
        je      near pm
        cmp     al, 'x'
        jne     next
        call    hexd
        mov     ah, al
        shl     ah, 4
        push    ax
        call    hexd
        pop     cx
        or      al, ch
        mov     [code], al
        jmp     next
done:   mov     ah, 4Ch
        mov     al, [code]
        int     21h

out1:   mov     bx, 1
        mov     dx, m_out
        mov     cx, m_out_n
        jmp     write
err1:   mov     bx, 2
        mov     dx, m_err
        mov     cx, m_err_n
write:  mov     ah, 40h
        int     21h
        jmp     next
bios:   push    si
        mov     si, m_bios
.l:     lodsb
        test    al, al
        jz      .e
        mov     ah, 0Eh
        mov     bx, 7
        int     10h
        jmp     .l
.e:     pop     si
        jmp     next
copy:   mov     bx, 0
        mov     ah, 3Fh
        mov     dx, buf
        mov     cx, 512
        int     21h
        jc      next
        test    ax, ax
        jz      next
        mov     cx, ax
        mov     bx, 1
        mov     ah, 40h
        mov     dx, buf
        int     21h
        jmp     copy
view:   push    si
        xor     bp, bp
        mov     di, m_view_h
.h:     mov     ax, 4400h
        mov     bx, bp
        int     21h
        jnc     .ok
        mov     dx, 0FFFFh
.ok:    mov     bx, dx
        call    put4
        inc     di
        inc     bp
        cmp     bp, 3
        jb      .h
        pop     si
        mov     bx, 1
        mov     dx, m_view
        mov     cx, m_view_n
        jmp     write
wait1:  push    ds
        push    40h
        pop     ds
        mov     dx, [6Ch]
.l:     mov     ax, [6Ch]
        sub     ax, dx
        cmp     ax, 27
        jb      .l
        pop     ds
        jmp     next
key:    mov     ah, 8
        int     21h
        jmp     next

chars:  mov     ah, 2
        mov     dl, 'A'
        int     21h
        mov     ah, 6
        mov     dl, 'B'
        int     21h
        mov     ah, 9
        mov     dx, m_chars
        int     21h
        jmp     next
big:    mov     di, buf
        mov     cx, 50000
        mov     al, '.'
        rep     stosb
        mov     bx, 1
        mov     dx, buf
        mov     cx, 50000
        jmp     write
seek:   mov     bx, 1
        mov     ax, 4200h
        xor     cx, cx
        mov     dx, 2
        int     21h
        mov     ah, 40h
        mov     dx, m_seek
        mov     cx, 2
        int     21h
        mov     ax, 4202h
        xor     cx, cx
        xor     dx, dx
        int     21h
        jmp     next
line:   mov     ah, 0Ah
        mov     dx, m_line
        int     21h
        mov     bl, [m_line + 1]
        xor     bh, bh
        mov     word [m_line + 2 + bx], 0A0Dh
        lea     cx, [bx + 2]
        mov     bx, 1
        mov     dx, m_line + 2
        jmp     write
char1:  mov     ah, 8
        int     21h
        mov     dl, al
        mov     ah, 2
        int     21h
        jmp     next
stat:   mov     ah, 0Bh
        int     21h
        mov     dl, al
        and     dl, 1
        add     dl, '0'
        mov     ah, 2
        int     21h
        jmp     next
env:    push    ds
        push    si
        mov     ds, [2Ch]
        xor     si, si
.var:   cmp     dword [si], 'COND'
        jne     .skip
        cmp     word [si + 4], 'OS'
        je      .found
.skip:  lodsb
        test    al, al
        jnz     .skip
        cmp     [si], al
        jne     .var
        jmp     .none
.found: mov     dx, si
        mov     cx, -1
.len:   inc     cx
        lodsb
        test    al, al
        jnz     .len
        mov     bx, 1
        mov     ah, 40h
        int     21h
.none:  pop     si
        pop     ds
        jmp     next

pm:     mov     ah, 4Ah                 ; the host's memory comes from DOS
        mov     bx, 1000h
        mov     sp, 0FFFEh
        int     21h
        mov     ax, 1687h
        int     2Fh
        test    ax, ax
        jnz     fail
        mov     [host], di
        mov     [host + 2], es
        mov     bx, si
        test    bx, bx
        jz      .go
        mov     ah, 48h
        int     21h
        jc      fail
        mov     es, ax
.go:    xor     ax, ax                  ; a 16-bit client
        call    far [host]
        jc      fail
        mov     bx, 1
        mov     dx, m_pm
        mov     cx, m_pm_n
        mov     ah, 40h
        int     21h
.copy:  xor     bx, bx
        mov     dx, buf
        mov     cx, 512
        mov     ah, 3Fh
        int     21h
        jc      done
        test    ax, ax
        jz      done
        mov     cx, ax
        mov     bx, 1
        mov     ah, 40h
        int     21h
        jmp     .copy
fail:   mov     ax, 4CFEh
        int     21h

hexd:   lodsb
        sub     al, '0'
        cmp     al, 9
        jbe     .r
        sub     al, 7
        and     al, 15
.r:     ret
put4:   mov     cx, 4
.l:     rol     bx, 4
        mov     al, bl
        and     al, 15
        add     al, 90h
        daa
        adc     al, 40h
        daa
        stosb
        loop    .l
        ret

code    db      0
m_chars db      'C', 13, 10, '$'
m_seek  db      'XY'
m_line  db      64, 0
        times 66 db 0
host    dw      0, 0
m_pm    db      'pm out', 13, 10
m_pm_n  equ     $ - m_pm
m_out   db      'kid out', 13, 10
m_out_n equ     $ - m_out
m_err   db      'kid err', 13, 10
m_err_n equ     $ - m_err
m_bios  db      'kid bios', 13, 10, 0
m_view  db      'handles='
m_view_h db     '0000,0000,0000', 13, 10
m_view_n equ    $ - m_view
buf:
