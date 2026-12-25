; LDTPROB - how many LDT descriptors a DPMI client gets, on win98rw and on
; Windows 98 (docs/testing/dos.md, "Descriptors a program can have").
;
;   nasm -f bin tests/ldtprob.asm -o LDTPROB.COM           a DOS program (16-bit client)
;   nasm -f bin -DWIN16 tests/ldtprob.asm -o LDTPROBW.EXE  a Win16 program
;
; Both print in hexadecimal, to port 0E9h and the DOS one also on the screen:
;   limit    LSL of the LDT selector the "MS-DOS" entry (INT 2Fh AX=168Ah)
;            gives, at the start, with all descriptors taken, and freed
;   single   descriptors got one at a time (INT 31h AX=0000h, CX=1) until
;            refused, the last selector and the error in AX
;   used     1 if the last one gave a segment that could be read
;   run      the most descriptors got with one call
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16

%ifdef WIN16
        section hdr start=0
        db      'MZ'
        times 3ah db 0
        dd      ne
ne:     db      'NE',5,10
        dw      entry-ne,1
        dd      0
        dw      0302h,2,0400h,1000h     ; DGROUP, heap, stack
        dw      start,1
        dw      0,2
        dw      2,0,nre-nr
        dw      segtab-ne,res-ne,res-ne,imp-ne,imp-ne
        dd      1000h
        dw      0,4,0
        db      2,0
        dw      0,0,0,030ah
segtab: dw      20h,code_end,0c40h,code_end
        dw      80h,data_end,0c41h,data_end + 4000h
res:    db      7,'LDTPROB'
        dw      0
        db      0
imp:    db      0
entry:  db      0
nr:
nre:
        section code start=200h vstart=0
start:  push    ss
        pop     ds
%else
        org     100h
start:  mov     ah, 4Ah                 ; 64 KiB for this program
        mov     bx, 1000h
        int     21h
        mov     ax, 1687h
        int     2Fh
        test    ax, ax
        jnz     fail
        mov     [api], di
        mov     [api + 2], es
        xor     ax, ax
        test    si, si
        jz      .sw
        mov     bx, si
        mov     ah, 48h
        int     21h
        jc      fail
.sw:    mov     es, ax
        xor     ax, ax                  ; a 16-bit client
        call    far [api]
        jc      fail
%endif
        push    ds
        pop     es
        call    limit

        mov     di, table
        xor     bp, bp
.more:  xor     ax, ax
        mov     cx, 1
        int     31h
        jc      .full
        stosw
        inc     bp
        cmp     bp, 8192
        jb      .more
        xor     ax, ax
.full:  mov     si, msg_single
        push    ax
        call    puts
        mov     ax, bp
        call    hex
        mov     ax, [di - 2]
        call    hex
        pop     ax
        call    hex
        call    crlf
        mov     bx, [di - 2]            ; the last one: these 16 bytes of data
        mov     ax, 0006h
        push    bx
        mov     bx, ds
        int     31h
        pop     bx
        mov     ax, 0007h
        int     31h
        mov     ax, 0008h
        xor     cx, cx
        mov     dx, magic + 1
        int     31h
        xor     ax, ax
        jc      .bad
        push    es
        mov     es, bx
        cmp     word [es:magic], 4C44h
        pop     es
        jne     .bad
        inc     ax
.bad:   mov     si, msg_used
        push    ax
        call    puts
        pop     ax
        call    hex
        call    crlf
        call    limit

.free:  sub     di, 2
        mov     bx, [di]
        mov     ax, 0001h
        int     31h
        dec     bp
        jnz     .free
        call    limit

        xor     bp, bp                  ; the most got; [high]: the least refused
        mov     word [high], 8193
.try:   mov     cx, [high]
        sub     cx, bp
        cmp     cx, 1
        jbe     .found
        shr     cx, 1
        add     cx, bp
        push    cx
        xor     ax, ax
        int     31h
        pop     cx
        jc      .no
        mov     bp, cx
        mov     bx, ax
.rel:   mov     ax, 0001h
        push    bx
        push    cx
        int     31h
        pop     cx
        pop     bx
        add     bx, 8
        loop    .rel
        jmp     .try
.no:    mov     [high], cx
        jmp     .try
.found: mov     si, msg_run
        call    puts
        mov     ax, bp
        call    hex
        call    crlf
        call    limit
        mov     si, msg_done
        jmp     bye
fail:   mov     si, msg_fail
bye:    call    puts
        mov     ax, 4C00h
        int     21h

limit:  pusha
        push    es
        mov     si, msg_limit
        call    puts
        mov     si, vendor
        mov     ax, 168Ah
        int     2Fh
        test    al, al
        jnz     .none
        mov     [api], di
        mov     [api + 2], es
        mov     ax, 0100h
        call    far [api]
        jc      .none
        movzx   ebx, ax
        call    hex
        xor     eax, eax
        lsl     eax, ebx
        call    hex
.none:  call    crlf
        pop     es
        popa
        ret

crlf:   mov     si, msg_crlf
puts:   lodsb
        test    al, al
        jz      ret1
        call    putc
        jmp     puts
hex:    mov     cx, 4
.d:     rol     ax, 4
        push    ax
        and     al, 15
        add     al, 90h
        daa
        adc     al, 40h
        daa
        call    putc
        pop     ax
        loop    .d
        mov     al, ' '
putc:   out     0E9h, al
%ifndef WIN16
        push    ax
        push    dx
        mov     dl, al
        mov     ah, 2
        int     21h
        pop     dx
        pop     ax
%endif
ret1:   ret

%ifdef WIN16
code_end:
        section data start=800h vstart=0
        times 16 db 0                   ; the instance data Windows keeps here
%endif
magic   dw      4C44h
api     dd      0
high    dw      0
vendor  db      'MS-DOS', 0
msg_limit  db   'LDTPROB limit ', 0
msg_single db   'LDTPROB single ', 0
msg_used   db   'LDTPROB used ', 0
msg_run    db   'LDTPROB run ', 0
msg_done   db   'LDTPROB: done', 13, 10, 0
msg_fail   db   'LDTPROB: no DPMI host', 0
msg_crlf   db   13, 10, 0
%ifdef WIN16
data_end equ    $ - $$
table   equ     data_end
%else
table:
%endif
