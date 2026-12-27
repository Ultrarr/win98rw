; LFNDOS.COM - long file names for DOS programs (INT 21h AX=71xxh) on the
; kernel's disks (kernel/lfn.c, docs/cleanroom/lfn.md):
;   on C: (the kernel's FAT): volume information, make a directory with a
;   long name, create a file in it with a long name, find it by a pattern
;   (long and 8.3 name), the 8.3 and long forms of its path, open it by
;   its alias with DOS's AH=3Dh, change into the directory and read the
;   current directory back, open by a relative name in another case,
;   information by handle, attributes, rename, delete with wildcards,
;   remove the directory;
;   on the CD-ROM (Joliet, kernel/isofs.c): find "Long File Name.txt" and
;   read it by its long name;
;   on A: (a diskette): volume information (FDDOS has the rest);
;   the 8.3 name of a long name (71A8h).
; Usage: LFNDOS [/T]   /T: also log to the QEMU debug console and power
;                      QEMU off on failure.
; Exit code: 0 pass, else the number of the step that failed.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16
        org     100h

; step n: the number for a failure from here on
%macro step 1
        mov     byte [stepno], %1
%endmacro

start:
        cld
        call    parse_args
        mov     si, msg_banner
        call    print

        ; ---- 1: volume information of C: ----
        step    1
        mov     ax, 71A0h
        mov     dx, root_c
        mov     di, buf
        mov     cx, 32
        stc
        int     21h
        jc      bad
        test    bx, 4000h
        jz      bad
        cmp     cx, 255
        jne     bad
        cmp     dx, 260
        jne     bad
        cmp     word [buf], 'FA'
        jne     bad
        cmp     byte [buf + 2], 'T'
        jne     bad

        ; ---- 2: a directory with a long name ----
        step    2
        mov     ax, 7139h
        mov     dx, dir_long
        stc
        int     21h
        jc      bad

        ; ---- 3: a file with a long name in it, written ----
        step    3
        mov     ax, 716Ch
        mov     bx, 2                   ; read/write
        xor     cx, cx
        mov     dx, 12h                 ; create, or truncate
        mov     si, file_long
        stc
        int     21h
        jc      bad
        cmp     cx, 2                   ; created
        jne     bad
        mov     bx, ax
        mov     ah, 40h
        mov     cx, text_len
        mov     dx, text
        int     21h
        jc      bad
        cmp     ax, text_len
        jne     bad
        mov     ah, 3Eh
        int     21h
        jc      bad

        ; ---- 4: find it: long name, alias, then no more ----
        step    4
        mov     ax, 714Eh
        mov     dx, pat_txt
        xor     cx, cx
        mov     si, 1                   ; DOS date and time
        mov     di, fd
        stc
        int     21h
        jc      bad
        mov     [handle], ax
        mov     si, fd + 2Ch
        mov     bx, name_long
        call    same
        jne     bad
        mov     si, fd + 130h
        mov     bx, name_short
        call    same
        jne     bad
        cmp     word [fd + 20h], text_len
        jne     bad
        mov     ax, 714Fh
        mov     bx, [handle]
        mov     si, 1
        mov     di, fd
        stc
        int     21h
        jnc     bad
        cmp     ax, 12h
        jne     bad
        mov     ax, 71A1h
        mov     bx, [handle]
        stc
        int     21h
        jc      bad

        ; "*." is a name without an extension: the directory itself, not the file
        mov     ax, 714Eh
        mov     dx, pat_noext
        mov     cx, 10h
        mov     si, 1
        mov     di, fd
        stc
        int     21h
        jc      bad
        mov     [handle], ax
.dots:  cmp     byte [fd + 2Ch], '.'
        jne     bad
        mov     ax, 714Fh
        mov     bx, [handle]
        mov     si, 1
        mov     di, fd
        stc
        int     21h
        jnc     .dots
        mov     ax, 71A1h
        mov     bx, [handle]
        stc
        int     21h
        jc      bad

        ; ---- 5: the 8.3 and the long form of the path ----
        step    5
        mov     ax, 7160h
        mov     cx, 1
        mov     si, file_lower
        mov     di, buf
        stc
        int     21h
        jc      bad
        mov     si, buf
        mov     bx, path_short
        call    same
        jne     bad
        mov     ax, 7160h
        mov     cx, 2
        mov     si, path_short
        mov     di, buf
        stc
        int     21h
        jc      bad
        mov     si, buf
        mov     bx, file_long
        call    same
        jne     bad

        ; ---- 6: DOS's own open by the alias ----
        step    6
        mov     ax, 3D00h
        mov     dx, path_short
        int     21h
        jc      bad
        mov     bx, ax
        call    read_check
        jc      bad

        ; ---- 7: change into it, the current directory, relative open ----
        step    7
        mov     ax, 713Bh
        mov     dx, dir_long
        stc
        int     21h
        jc      bad
        mov     ax, 7147h
        mov     dl, 3                   ; C:
        mov     si, buf
        stc
        int     21h
        jc      bad
        mov     si, buf
        mov     bx, dir_name
        call    same
        jne     bad
        mov     ah, 47h                 ; DOS sees the alias
        mov     dl, 3
        mov     si, buf
        int     21h
        jc      bad
        mov     si, buf
        mov     bx, dir_short
        call    same
        jne     bad
        mov     ax, 716Ch
        xor     bx, bx
        xor     cx, cx
        mov     dx, 1                   ; open only
        mov     si, rel_upper
        stc
        int     21h
        jc      bad
        cmp     cx, 1
        jne     bad
        mov     [handle], ax

        ; ---- 8: information by handle ----
        step    8
        mov     ax, 71A6h
        mov     bx, [handle]
        mov     dx, fd
        stc
        int     21h
        jc      bad
        cmp     dword [fd + 24h], text_len
        jne     bad
        cmp     dword [fd + 28h], 1
        jne     bad
        mov     bx, [handle]
        call    read_check
        jc      bad
        mov     ax, 713Bh
        mov     dx, root_c
        stc
        int     21h
        jc      bad

        ; ---- 9: attributes, times ----
        step    9
        mov     ax, 7143h
        xor     bl, bl
        mov     dx, file_long
        stc
        int     21h
        jc      bad
        test    cl, 20h                 ; archive
        jz      bad
        mov     ax, 7143h
        mov     bl, 4
        mov     dx, file_long
        stc
        int     21h
        jc      bad
        test    di, di                  ; a date
        jz      bad

        ; ---- 10: rename to another long name ----
        step    10
        mov     ax, 7156h
        mov     dx, file_long
        mov     di, file_new
        stc
        int     21h
        jc      bad
        mov     ax, 7143h
        xor     bl, bl
        mov     dx, file_new
        stc
        int     21h
        jc      bad
        mov     ax, 7143h
        xor     bl, bl
        mov     dx, file_long
        clc
        int     21h
        jnc     bad

        ; ---- 11: delete with wildcards, remove the directory ----
        step    11
        mov     ax, 7141h
        mov     dx, pat_data
        xor     cx, cx
        mov     si, 1
        stc
        int     21h
        jc      bad
        mov     ax, 7141h
        mov     dx, pat_data
        xor     cx, cx
        mov     si, 1
        clc
        int     21h
        jnc     bad
        mov     ax, 713Ah
        mov     dx, dir_long
        stc
        int     21h
        jc      bad
        mov     ax, 7143h
        xor     bl, bl
        mov     dx, dir_long
        clc
        int     21h
        jnc     bad

        ; ---- 12: the CD-ROM: its drive, a Joliet name, read by it ----
        step    12
        mov     byte [root_x], 'D'
.cd:    mov     ax, 71A0h
        mov     dx, root_x
        mov     di, buf
        mov     cx, 32
        stc
        int     21h
        jc      .cdnext
        cmp     dword [buf], 'CDFS'
        je      .cdfound
.cdnext:
        inc     byte [root_x]
        cmp     byte [root_x], 'I'
        jb      .cd
        jmp     bad
.cdfound:
        mov     al, [root_x]
        mov     [cd_pat], al
        mov     [cd_file], al
        mov     ax, 714Eh
        mov     dx, cd_pat
        mov     cx, 10h
        xor     si, si                  ; FILETIMEs
        mov     di, fd
        stc
        int     21h
        jc      bad
        mov     [handle], ax
        xor     bp, bp                  ; found
.cdent: mov     si, fd + 2Ch
        mov     bx, cd_name
        call    same
        jne     .cdn
        inc     bp
        mov     si, fd + 130h
        mov     bx, cd_alias
        call    same
        jne     bad
.cdn:   mov     ax, 714Fh
        mov     bx, [handle]
        xor     si, si
        mov     di, fd
        stc
        int     21h
        jnc     .cdent
        mov     ax, 71A1h
        mov     bx, [handle]
        int     21h
        cmp     bp, 1
        jne     bad
        mov     ax, 716Ch
        xor     bx, bx
        xor     cx, cx
        mov     dx, 1
        mov     si, cd_file
        stc
        int     21h
        jc      bad
        mov     bx, ax
        mov     ah, 3Fh
        mov     cx, 200
        mov     dx, buf
        int     21h
        pushf
        push    ax
        mov     ah, 3Eh
        int     21h
        pop     cx
        popf
        jc      bad
        cmp     cx, cd_text_len
        jne     bad
        mov     si, buf
        mov     di, cd_text
        repe cmpsb
        jne     bad

        ; ---- 13: a diskette has long names too ----
        step    13
        mov     ax, 71A0h
        mov     dx, root_a
        mov     di, buf
        mov     cx, 32
        stc
        int     21h
        jc      bad
        test    bx, 4000h
        jz      bad
        cmp     word [buf], 'FA'
        jne     bad

        ; ---- 14: the 8.3 name of a long name ----
        step    14
        mov     ax, 71A8h
        mov     si, name_new
        mov     di, buf
        mov     dx, 100h                ; "NAME.EXT"
        stc
        int     21h
        jc      bad
        mov     si, buf
        mov     bx, name_new83
        call    same
        jne     bad

        mov     si, msg_pass
        call    print
        xor     al, al
        jmp     finish

bad:    mov     si, msg_fail
        call    print
        mov     al, [stepno]
        aam
        add     ax, 3030h
        xchg    al, ah
        mov     [num], ax
        mov     si, num
        call    print
        mov     si, msg_eol
        call    print
        mov     al, [stepno]
        jmp     finish

; BX = an open handle: reads the file, closes it; CF if it is not the text
read_check:
        mov     ah, 3Fh
        mov     cx, 200
        mov     dx, buf
        int     21h
        pushf
        push    ax
        mov     ah, 3Eh
        int     21h
        pop     cx
        popf
        jc      .no
        cmp     cx, text_len
        jne     .no
        mov     si, buf
        mov     di, text
        repe cmpsb
        jne     .no
        clc
        ret
.no:    stc
        ret

; DS:SI = a name (ASCIIZ), BX = the wanted one: ZF if the same
same:   push    si
.c:     mov     al, [si]
        cmp     al, [bx]
        jne     .r
        inc     si
        inc     bx
        test    al, al
        jnz     .c
.r:     pop     si
        ret

%include "common.inc"

msg_banner  db 'LFNDOS: long file names for DOS programs', 13, 10, 0
msg_fail    db 'LFNDOS: FAIL step ', 0
msg_eol     db 13, 10, 0
msg_pass    db 'LFNDOS: PASS', 13, 10, 0
num         db '00', 0
stepno      db 0
root_c      db 'C:\', 0
root_a      db 'A:\', 0
root_x      db 'D:\', 0
dir_long    db 'C:\LFN Test Dir', 0
dir_name    db 'LFN Test Dir', 0
dir_short   db 'LFNTES~1', 0
file_long   db 'C:\LFN Test Dir\A long file name.txt', 0
file_lower  db 'c:\lfn test dir\.\..\LFN TEST DIR\a long file name.txt', 0
path_short  db 'C:\LFNTES~1\ALONGF~1.TXT', 0
rel_upper   db 'C:A LONG FILE NAME.TXT', 0    ; C:'s current directory
file_new    db 'C:\LFN Test Dir\Renamed file.data', 0
pat_txt     db 'C:\LFN Test Dir\*.txt', 0
pat_noext   db 'C:\LFN Test Dir\*.', 0
pat_data    db 'C:\LFN Test Dir\*.data', 0
name_long   db 'A long file name.txt', 0
name_short  db 'ALONGF~1.TXT', 0
name_new    db 'Renamed file.data', 0
name_new83  db 'RENAMEDF.DAT', 0
cd_pat      db 'D:\*', 0
cd_file     db 'D:\Long File Name.txt', 0
cd_name     db 'Long File Name.txt', 0
cd_alias    db 'LONGFI~1.TXT', 0
cd_text     db 'A long name on a CD.', 13, 10
cd_text_len equ $ - cd_text
text        db 'Long name text', 13, 10
text_len    equ $ - text
handle      dw 0
fd          times 13Eh db 0
buf         times 300 db 0
