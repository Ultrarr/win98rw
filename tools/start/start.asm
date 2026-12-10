; START.COM - starts a Windows program, or opens a document, from a DOS
; window of the win98rw desktop, as Windows 98's START command does:
;
;   START [/M | /MAX | /R] [/W] program-or-document [arguments]
;
;   /M    the program's window starts minimized
;   /MAX  ... maximized
;   /R    ... as it normally is (the default)
;   /W    waits until the program ends; the exit code is START's own
;         (ERRORLEVEL)
;
; The program is found as the desktop's Run box finds it, so a name
; without its folder or extension will do. A DOS program starts in a DOS
; window of its own. The DOS window that shows this VM starts it for us:
; INT 2Fh AX=D912h asks, AX=D913h gets the answer, INT 2Fh AX=1680h waits
; for it (kernel/winexec.c, docs/cleanroom/winexec.md).
;
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16
        org     100h

WX_WAIT equ     1
SHOW_MIN equ    10h
SHOW_MAX equ    20h
SHOW_NORM equ   30h

start:  cld
        mov     ax, 0D900h              ; win98rw's VM API there?
        int     2Fh
        cmp     ax, 0D9FFh
        jne     no_window
        cmp     bx, 5739h
        jne     no_window

        mov     si, 81h
        movzx   cx, byte [80h]
        mov     bx, si
        add     bx, cx
        mov     byte [bx], 0            ; the tail ends at its length
.opt:   call    blanks
        cmp     byte [si], '/'
        jne     .prog
        inc     si
        mov     di, si                  ; the option's word
.word:  mov     al, [si]
        cmp     al, ' '
        jbe     .wend
        cmp     al, '/'
        je      .wend
        inc     si
        jmp     .word
.wend:  mov     cx, si
        sub     cx, di
        mov     al, [di]
        or      al, 20h
        cmp     cx, 1
        jne     .long
        cmp     al, 'w'
        jne     .notw
        or      byte [flags], WX_WAIT
        jmp     .opt
.notw:  cmp     al, 'm'
        jne     .notm
        mov     ah, SHOW_MIN
        jmp     .show
.notm:  cmp     al, 'r'
        jne     usage
        mov     ah, SHOW_NORM
        jmp     .show
.long:  cmp     cx, 3                   ; MAX
        jne     usage
        cmp     al, 'm'
        jne     usage
        mov     al, [di + 1]
        or      al, 20h
        cmp     al, 'a'
        jne     usage
        mov     al, [di + 2]
        or      al, 20h
        cmp     al, 'x'
        jne     usage
        mov     ah, SHOW_MAX
.show:  and     byte [flags], ~0F0h
        or      [flags], ah
        jmp     .opt

.prog:  cmp     byte [si], ' '
        jb      usage                   ; nothing to start
        mov     [line], si
        movzx   cx, byte [flags]
        mov     ax, 0D912h
        int     2Fh
        jnc     .wait
        cmp     ax, 6
        je      no_window
        jmp     cannot
.wait:  mov     ax, 0D913h
        int     2Fh
        jnc     .done
        cmp     ax, 8
        jne     cannot
        mov     ax, 1680h               ; the window has not answered: wait
        int     2Fh
        jmp     .wait
.done:  test    ax, ax
        jnz     cannot
        xor     al, al
        test    byte [flags], WX_WAIT
        jz      .exit
        mov     al, cl                  ; the program's exit code
.exit:  mov     ah, 4Ch
        int     21h

; AX = DOS error
cannot: push    ax
        mov     dx, msg_cannot
        call    puts
        mov     dx, [line]
        call    puts
        pop     ax
        cmp     ax, 2
        je      .nf
        cmp     ax, 3
        je      .nf
        mov     dx, msg_err
        call    puts
        call    putnum
        mov     dx, msg_eol
        call    puts
        mov     ax, 4C01h
        int     21h
.nf:    mov     dx, msg_nf
        call    puts
        mov     ax, 4C01h
        int     21h

no_window:
        mov     dx, msg_nowin
        call    puts
        mov     ax, 4C01h
        int     21h

usage:  mov     dx, msg_usage
        call    puts
        mov     ax, 4C01h
        int     21h

blanks: cmp     byte [si], ' '
        je      .b
        cmp     byte [si], 9
        jne     .r
.b:     inc     si
        jmp     blanks
.r:     ret

; DS:DX = zero-terminated string
puts:   push    si
        mov     si, dx
.n:     lodsb
        test    al, al
        jz      .e
        mov     dl, al
        mov     ah, 2
        int     21h
        jmp     .n
.e:     pop     si
        ret

; AX = number, in decimal
putnum: mov     bx, 10
        xor     cx, cx
.d:     xor     dx, dx
        div     bx
        push    dx
        inc     cx
        test    ax, ax
        jnz     .d
.p:     pop     dx
        add     dl, '0'
        mov     ah, 2
        int     21h
        loop    .p
        ret

flags   db      0
line    dw      0
msg_cannot db   "Cannot start ", 0
msg_nf  db      ": the file (or one of its components) was not found.", 13, 10, 0
msg_err db      " (error ", 0
msg_eol db      ").", 13, 10, 0
msg_nowin db    "START needs a DOS window of the win98rw desktop.", 13, 10, 0
msg_usage db    "Starts a Windows program or opens a document.", 13, 10, 13, 10
        db      "START [/M | /MAX | /R] [/W] program-or-document [arguments]", 13, 10, 13, 10
        db      "  /M    minimized", 13, 10
        db      "  /MAX  maximized", 13, 10
        db      "  /R    restored (the default)", 13, 10
        db      "  /W    wait until the program ends", 13, 10, 0
