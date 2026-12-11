; CLIPTEST.COM - the clipboard of DOS programs, INT 2Fh AX=1700h-1709h
; (kernel/vmclip.c, docs/cleanroom/dosclip.md). Runs in DOSPRMPT /T's
; window, which first puts "win-to-dos" on the desktop's clipboard:
;   1. AX=1700h answers a version (not 1700h)
;   2. the desktop's text arrives as CF_OEMTEXT (1704h size, 1705h data),
;      after waits with INT 2Fh AX=1680h
;   3. open, empty, set "dos-to-win" as CF_OEMTEXT, read it back as
;      CF_TEXT (the other text format), compact, close; DOSPRMPT then finds
;      it on the desktop's clipboard
; Usage: CLIPTEST [/T]. Exit code = number of the failed check, 0 = pass.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16
        org     100h

%macro CHECK 2          ; condition-code-to-fail, check number
        j%-1    %%ok
        mov     al, %2
        mov     si, msg_f%2
        jmp     fail
%%ok:
%endmacro

start:  cld
        call    parse_args

        mov     ax, 1700h
        int     2Fh
        cmp     ax, 1700h
        CHECK   e, 1

        mov     ah, 0
        int     1Ah
        mov     [t0], dx
.wait:  mov     ax, 1704h               ; the desktop's text, once the window sent it
        mov     dx, 7
        int     2Fh
        test    dx, dx
        jnz     .later
        cmp     ax, win_len
        jne     .later
        mov     ax, 1705h
        mov     dx, 7
        mov     bx, buf
        int     2Fh
        test    ax, ax
        CHECK   z, 2
        mov     si, buf
        mov     di, win
        mov     cx, win_len
        repe    cmpsb
        je      .got
.later: mov     ax, 1680h
        int     2Fh
        mov     ah, 0
        int     1Ah
        sub     dx, [t0]
        cmp     dx, 18 * 20             ; 20 seconds
        CHECK   a, 3
        jmp     .wait

.got:   mov     si, msg_in
        call    print
        mov     ax, 1701h
        int     2Fh
        test    ax, ax
        CHECK   z, 4
        mov     ax, 1702h
        int     2Fh
        test    ax, ax
        CHECK   z, 5
        mov     ax, 1703h
        mov     dx, 7
        mov     bx, dos
        xor     si, si
        mov     cx, dos_len
        int     2Fh
        test    ax, ax
        CHECK   z, 6
        mov     ax, 1704h               ; CF_TEXT: answered from CF_OEMTEXT
        mov     dx, 1
        int     2Fh
        test    dx, dx
        CHECK   nz, 7
        cmp     ax, dos_len
        CHECK   ne, 7
        mov     ax, 1705h
        mov     dx, 1
        mov     bx, buf
        int     2Fh
        test    ax, ax
        CHECK   z, 8
        mov     si, buf
        mov     di, dos
        mov     cx, dos_len
        repe    cmpsb
        CHECK   ne, 8
        mov     ax, 1709h               ; room for 1000 bytes more
        xor     si, si
        mov     cx, 1000
        int     2Fh
        test    dx, dx
        jnz     .room
        cmp     ax, 1000
        CHECK   b, 9
.room:  mov     ax, 1708h
        int     2Fh
        test    ax, ax
        CHECK   z, 10

        mov     si, msg_pass
        call    print
        xor     al, al
        jmp     finish

%include "common.inc"

win     db      "win-to-dos", 0
win_len equ     $ - win
dos     db      "dos-to-win", 0
dos_len equ     $ - dos
t0      dw      0

msg_in  db      "CLIPTEST: the desktop's text arrived", 13, 10, 0
msg_pass db     "CLIPTEST: PASS", 13, 10, 0
msg_f1  db      "CLIPTEST: FAIL 1 INT 2Fh AX=1700h: no clipboard", 13, 10, 0
msg_f2  db      "CLIPTEST: FAIL 2 AX=1705h failed", 13, 10, 0
msg_f3  db      "CLIPTEST: FAIL 3 the desktop's text did not arrive", 13, 10, 0
msg_f4  db      "CLIPTEST: FAIL 4 AX=1701h (open) failed", 13, 10, 0
msg_f5  db      "CLIPTEST: FAIL 5 AX=1702h (empty) failed", 13, 10, 0
msg_f6  db      "CLIPTEST: FAIL 6 AX=1703h (set) failed", 13, 10, 0
msg_f7  db      "CLIPTEST: FAIL 7 AX=1704h: CF_TEXT size not answered from CF_OEMTEXT", 13, 10, 0
msg_f8  db      "CLIPTEST: FAIL 8 AX=1705h: CF_TEXT data wrong", 13, 10, 0
msg_f9  db      "CLIPTEST: FAIL 9 AX=1709h: no room", 13, 10, 0
msg_f10 db      "CLIPTEST: FAIL 10 AX=1708h (close) failed", 13, 10, 0

buf     times 64 db 0
