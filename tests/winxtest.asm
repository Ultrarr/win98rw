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
; Usage: WINXTEST [/T]. Exit code = number of the failed check, 0 = pass.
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
        mov     sp, stack_top
        mov     bx, end_mem + 15        ; room for EXEC
        shr     bx, 4
        mov     ah, 4Ah
        int     21h
        mov     ah, 41h                 ; no result of an earlier run
        mov     dx, txt
        int     21h

        ; 1. EXEC of a Win32 program
        mov     [pb + 4], cs
        mov     [pb + 8], cs
        mov     [pb + 12], cs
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
