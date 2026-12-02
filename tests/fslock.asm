; FSLOCK.COM - FSTEST's DOS half: a program that takes drive C: for
; itself, as disk checkers do, with the volume lock of Windows 98 (INT 21h
; AX=440Dh CX=084Ah). While it holds the lock DOS's own FAT code has the
; drive (the kernel handed it over): it writes C:\FSTMP\DOS.TXT, deletes
; C:\FSTMP\GONE.TXT (a file FSTEST wrote through the kernel) and unlocks;
; the kernel then takes the volume back and FSTEST reads what DOS wrote.
; Usage: FSLOCK    (run by FSTEST; prints nothing on success)
; Exit codes: 0 done, 1 the lock was refused, 2 create, 3 write, 4 delete,
; 5 unlock failed.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16
        org     100h

start:
        cld
        mov     ax, 440Dh               ; lock logical volume C:, level 0
        mov     bx, 0003h
        mov     cx, 084Ah
        xor     dx, dx
        int     21h
        mov     al, 1
        jc      .out

        mov     ah, 3Ch                 ; create C:\FSTMP\DOS.TXT
        xor     cx, cx
        mov     dx, name_dos
        int     21h
        mov     bl, 2
        jc      .unlock_err
        mov     [handle], ax
        mov     cx, 200                 ; 200 lines of 29 bytes: three clusters of 2 KiB
.line:  push    cx
        mov     ah, 40h
        mov     bx, [handle]
        mov     cx, line_len
        mov     dx, line
        int     21h
        pop     cx
        jc      .werr
        cmp     ax, line_len
        jne     .werr
        loop    .line
        mov     ah, 3Eh
        mov     bx, [handle]
        int     21h

        mov     ah, 41h                 ; delete what the kernel wrote
        mov     dx, name_gone
        int     21h
        mov     bl, 4
        jc      .unlock_err

        mov     ax, 440Dh               ; unlock
        mov     bx, 0003h
        mov     cx, 086Ah
        int     21h
        mov     al, 5
        jc      .out
        xor     al, al
.out:   mov     ah, 4Ch
        int     21h

.werr:  mov     bl, 3
.unlock_err:
        push    bx
        mov     ax, 440Dh
        mov     bx, 0003h
        mov     cx, 086Ah
        int     21h
        pop     ax                      ; AL: the code BL had
        jmp     .out

name_dos  db 'C:\FSTMP\DOS.TXT', 0
name_gone db 'C:\FSTMP\GONE.TXT', 0
line      db 'written by DOS under a lock', 13, 10, 0
line_len  equ $ - line - 1
handle    dw 0
