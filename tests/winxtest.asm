; WINXTEST.COM - Windows programs started from a DOS window
; (kernel/winexec.c, docs/cleanroom/winexec.md). Runs in DOSPRMPT /T's
; window:
;   1. INT 21h AX=4B00h of C:\WINXW.EXE (a Win32 program) starts it on the
;      desktop and returns at once without an error; WINXW writes its
;      arguments and its current folder to C:\WINXW.TXT
;   2. INT 2Fh AX=D912h (START /W) of "C:\WINXW.EXE exit 42": AX=D913h
;      answers, after waits with INT 2Fh AX=1680h, with error 0 and exit
;      code 42
;   3. the same for a program that is not there: an error
;
; WINXTEST /N runs at the DOS prompt without the desktop (VM 1 with no
; client), where the kernel makes the EXEC one of W32RUN.COM; DOS waits:
;   11. AUTOEXEC.BAT ran "WINXW from batch" by name just before: C:\WINXW.TXT
;       holds "from batch|C:\"
;   12-13. INT 21h AX=4B00h of C:\WINXW.EXE with arguments: no error, and
;       C:\WINXW.TXT is there when the call returns
;   14-15. the same with "exit 42": AH=4Dh gives 42
;   16-17. EXEC of C:\W16APP.EXE "hello 16" (a 16-bit Windows program,
;       through W16RUN): no error, AH=4Dh gives its 42
; Usage: WINXTEST [/T] [/N]. Exit code = number of the failed check, 0 = pass.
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
        mov     si, 81h                 ; /N: without the desktop
        movzx   cx, byte [80h]
.n:     jcxz    .nd
        lodsb
        dec     cx
        cmp     al, '/'
        jne     .n
        jcxz    .nd
        mov     al, [si]
        or      al, 20h
        cmp     al, 'n'
        jne     .n
        mov     byte [nodesk], 1
.nd:    mov     sp, stack_top
        mov     bx, end_mem + 15        ; room for EXEC
        shr     bx, 4
        mov     ah, 4Ah
        int     21h
        mov     [pb + 4], cs
        mov     [pb + 8], cs
        mov     [pb + 12], cs
        cmp     byte [nodesk], 0
        jne     nodesk_run
        mov     ah, 41h                 ; no result of an earlier run
        mov     dx, txt
        int     21h

        ; 1. EXEC of a Win32 program
        mov     ax, 4B00h
        mov     dx, exe
        mov     bx, pb
        int     21h
        CHECK   c, 1
        mov     ah, 0
        int     1Ah
        mov     [t0], dx
.poll:  mov     ax, 3D00h               ; its file, once it has written it
        mov     dx, txt
        int     21h
        jc      .later
        mov     bx, ax
        mov     ah, 3Fh
        mov     cx, 64
        mov     dx, buf
        int     21h
        pushf
        push    ax
        mov     ah, 3Eh
        int     21h
        pop     cx
        popf
        jc      .later
        cmp     cx, want_len
        jne     .later
        mov     si, buf
        mov     di, want
        repe    cmpsb
        CHECK   ne, 2
        jmp     .two
.later: mov     ax, 1680h
        int     2Fh
        mov     ah, 0
        int     1Ah
        sub     dx, [t0]
        cmp     dx, 18 * 30             ; 30 seconds
        CHECK   a, 3
        jmp     .poll

        ; 2. START /W: waits, gets the exit code
.two:   mov     si, msg_exec
        call    print
        mov     ax, 0D912h
        mov     si, cmd42
        mov     cx, 1
        int     2Fh
        CHECK   c, 4
        call    answer
        CHECK   c, 5
        test    ax, ax
        CHECK   nz, 6
        cmp     cx, 42
        CHECK   ne, 7
        mov     si, msg_wait
        call    print

        ; 3. a program that is not there
        mov     ax, 0D912h
        mov     si, cmdnone
        xor     cx, cx
        int     2Fh
        CHECK   c, 8
        call    answer
        CHECK   c, 9
        test    ax, ax
        CHECK   z, 10

        mov     si, msg_pass
        call    print
        xor     al, al
        jmp     finish

; ---- without the desktop: EXEC waits for the program ----
nodesk_run:
        mov     di, want_b              ; 11. the batch file's WINXW
        mov     cx, want_b_len
        call    txt_is
        CHECK   ne, 11
        mov     ax, 4B00h               ; 12. EXEC with arguments
        mov     dx, exe
        mov     bx, pb
        int     21h
        CHECK   c, 12
        mov     di, want                ; 13. done when EXEC returned
        mov     cx, want_len
        call    txt_is
        CHECK   ne, 13
        mov     word [pb + 2], tail42   ; 14. exit 42
        mov     ax, 4B00h
        mov     dx, exe
        mov     bx, pb
        int     21h
        CHECK   c, 14
        mov     ah, 4Dh                 ; 15. its exit code
        int     21h
        cmp     al, 42
        CHECK   ne, 15
        mov     word [pb + 2], tail16   ; 16. a Win16 program
        mov     ax, 4B00h
        mov     dx, exe16
        mov     bx, pb
        int     21h
        CHECK   c, 16
        mov     ah, 4Dh                 ; 17. its exit code
        int     21h
        cmp     al, 42
        CHECK   ne, 17
        mov     si, msg_pass_n
        call    print
        xor     al, al
        jmp     finish

; C:\WINXW.TXT holds CX bytes at DI (ZF=1), then it is deleted
txt_is: push    cx
        push    di
        mov     byte [buf], 0
        mov     ax, 3D00h
        mov     dx, txt
        int     21h
        mov     cx, 0
        jc      .cmp
        mov     bx, ax
        mov     ah, 3Fh
        mov     cx, 64
        mov     dx, buf
        int     21h
        mov     cx, 0
        jc      .cl
        mov     cx, ax
.cl:    push    cx
        mov     ah, 3Eh
        int     21h
        pop     cx
.cmp:   pop     di
        pop     ax
        push    cx
        push    ax
        mov     ah, 41h
        mov     dx, txt
        int     21h
        pop     cx                      ; wanted length
        pop     ax                      ; read length
        cmp     ax, cx
        jne     .r
        mov     si, buf
        repe    cmpsb
.r:     ret

; INT 2Fh AX=D913h until the window has answered: CF=1 on another error
answer: mov     ax, 0D913h
        int     2Fh
        jnc     .r
        cmp     ax, 8
        stc
        jne     .r
        mov     ax, 1680h
        int     2Fh
        jmp     answer
.r:     ret

%include "common.inc"

exe     db      "C:\WINXW.EXE", 0
txt     db      "C:\WINXW.TXT", 0
tail    db      12, " hello world", 13
want    db      "hello world|C:\"
want_len equ    $ - want
want_b  db      "from batch|C:\"
want_b_len equ  $ - want_b
tail42  db      8, " exit 42", 13
exe16   db      "C:\W16APP.EXE", 0
tail16  db      9, " hello 16", 13
nodesk  db      0
cmd42   db      "C:\WINXW.EXE exit 42", 0
cmdnone db      "C:\NOSUCH\NOSUCH.EXE", 0
pb      dw      0                       ; the environment: ours
        dw      tail, 0
        dw      fcb, 0
        dw      fcb, 0
fcb     times 16 db 0
t0      dw      0

msg_exec db     "WINXTEST: EXEC of a Win32 program started it on the desktop", 13, 10, 0
msg_wait db     "WINXTEST: START /W waited for a Win32 program and got its exit code", 13, 10, 0
msg_pass db     "WINXTEST: PASS", 13, 10, 0
msg_pass_n db   "WINXTEST: PASS (without the desktop)", 13, 10, 0
msg_f11 db      "WINXTEST: FAIL 11 WINXW typed in AUTOEXEC.BAT did not run (C:\WINXW.TXT)", 13, 10, 0
msg_f12 db      "WINXTEST: FAIL 12 EXEC of C:\WINXW.EXE failed without the desktop", 13, 10, 0
msg_f13 db      "WINXTEST: FAIL 13 C:\WINXW.TXT was not written when EXEC returned", 13, 10, 0
msg_f14 db      "WINXTEST: FAIL 14 EXEC of C:\WINXW.EXE exit 42 failed", 13, 10, 0
msg_f16 db      "WINXTEST: FAIL 16 EXEC of C:\W16APP.EXE failed without the desktop", 13, 10, 0
msg_f17 db      "WINXTEST: FAIL 17 C:\W16APP.EXE did not end with exit code 42", 13, 10, 0
msg_f15 db      "WINXTEST: FAIL 15 AH=4Dh did not give exit code 42", 13, 10, 0
msg_f1  db      "WINXTEST: FAIL 1 EXEC of C:\WINXW.EXE failed", 13, 10, 0
msg_f2  db      "WINXTEST: FAIL 2 C:\WINXW.TXT does not hold the arguments and folder", 13, 10, 0
msg_f3  db      "WINXTEST: FAIL 3 C:\WINXW.EXE did not run (no C:\WINXW.TXT)", 13, 10, 0
msg_f4  db      "WINXTEST: FAIL 4 INT 2Fh AX=D912h refused", 13, 10, 0
msg_f5  db      "WINXTEST: FAIL 5 INT 2Fh AX=D913h failed", 13, 10, 0
msg_f6  db      "WINXTEST: FAIL 6 START /W of C:\WINXW.EXE reported an error", 13, 10, 0
msg_f7  db      "WINXTEST: FAIL 7 exit code is not 42", 13, 10, 0
msg_f8  db      "WINXTEST: FAIL 8 INT 2Fh AX=D912h refused (no such program)", 13, 10, 0
msg_f9  db      "WINXTEST: FAIL 9 INT 2Fh AX=D913h failed (no such program)", 13, 10, 0
msg_f10 db      "WINXTEST: FAIL 10 a program that is not there started", 13, 10, 0

buf     times 64 db 0
        times 512 db 0
stack_top:
end_mem:
