; FATDOS /T [R] -- shared with FATW32 on the disposable D: volume.
; SPDX-License-Identifier: GPL-2.0-or-later
        cpu     386
        bits    16
        org     100h
        cld
        call    parse_args
        cmp     byte [testmode], 0
        je      bad
        movzx   bx, byte [80h]
        mov     al, [80h + bx]
        or      al, 20h
        cmp     al, 'r'
        je      read_back
        mov     ax, 7139h
        mov     dx, folder
        stc
        int     21h
        jc      bad
        mov     ax, 716Ch
        mov     si, path
        mov     bx, 2
        xor     cx, cx
        mov     dx, 10h                ; create new
        stc
        int     21h
        jc      bad
        mov     bx, ax
        mov     ah, 40h
        mov     cx, 5
        mov     dx, data
        int     21h
        jc      bad
        cmp     ax, 5
        jne     bad
        mov     ah, 3Eh
        int     21h
        jc      bad
        mov     si, created
        jmp     pass

read_back:
        mov     ax, 714Eh
        mov     dx, path
        xor     cx, cx
        mov     si, 1
        mov     di, fd
        stc
        int     21h
        jc      bad
        mov     bx, ax
        mov     ax, 71A1h
        stc
        int     21h
        jc      bad
        mov     si, longname
        mov     di, fd + 2Ch
        mov     cx, longlen
        repe cmpsb
        jne     bad
        mov     si, alias
        mov     di, fd + 130h
        mov     cx, 13
        repe cmpsb
        jne     bad
        mov     ax, 3D00h
        mov     dx, shortpath
        int     21h
        jc      bad
        mov     bx, ax
        mov     ah, 3Fh
        mov     dx, fd
        mov     cx, datalen + 1
        int     21h
        jc      bad
        cmp     ax, datalen
        jne     bad
        mov     ah, 3Eh
        int     21h
        jc      bad
        mov     si, fd
        mov     di, data
        mov     cx, datalen
        repe cmpsb
        jne     bad
        mov     si, checked
pass:   mov     ah, 0Dh                ; flush before QEMU exits
        int     21h
        call    print
        xor     al, al
        jmp     finish
bad:    mov     si, failed
        mov     al, 1
        jmp     fail
%include "common.inc"
folder    db 'D:\Long Folder',0
path      db 'D:\Long Folder\'
longname  db 'Shared report.txt',0
longlen   equ $ - longname
shortpath db 'D:\LONGFO~1\'
alias     db 'SHARED~1.TXT',0
data      db 'DOS',13,10,'Win32',13,10
datalen   equ $ - data
created   db 'FATDOS: CREATED',13,10,0
checked   db 'FATDOS: PASS',13,10,0
failed    db 'FATDOS: FAIL',13,10,0
fd        times 320 db 0
