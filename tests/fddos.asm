; FDDOS.COM - a diskette in A: from DOS: files with long names (INT 21h
; AX=71xxh) next to programs that use the drive through the BIOS and by
; sectors (docs/cleanroom/disk.md, "Diskettes"). On Windows 98 SE too.
;    1  INT 13h AH=08h, 15h: a 1.44 MB diskette drive
;    2  a file with a long name, two tracks long, written
;    3  its entry in the root directory by INT 25h: nothing waits in a cache
;    4  the same sector by INT 13h, twice (06h, "changed", may come once)
;    5  the file is found by its long name, and reads back
;    6  an 8.3 file, renamed in the directory by INT 13h AH=03h: DOS opens
;       it by the new name, so nothing of before is left in a cache
;    7  the same by INT 26h
;    8  the drive's parameters (AX=440Dh CX=0860h), removable (AX=4408h)
;    9  the last track, which is free, formatted by INT 13h AH=05h
;   10  the long name still reads back; it and the other file are deleted
; Usage: FDDOS [/T]   /T: also log to the QEMU debug console and power QEMU
;                     off on failure. Leaves the diskette's files as they were.
; Exit code: 0 pass, else the number of the step that failed.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16
        org     100h

%macro step 1
        mov     byte [stepno], %1
%endmacro

ROOT    equ     19                      ; the root directory's first sector: 0/1/2
LEN     equ     18432                   ; two tracks and some more
start:
        cld
        call    parse_args
        mov     si, msg_banner
        call    print

        step    1
        mov     ah, 8
        mov     dl, 0
        int     13h
        jc      bad
        cmp     cx, 4F12h
        jne     bad
        push    ds
        pop     es
        mov     ah, 15h
        mov     dl, 0
        int     13h
        jc      bad
        dec     ah                      ; 2, or 1 of a BIOS that does not use the line
        cmp     ah, 1
        ja      bad

        step    2
        push    ds
        pop     es
        mov     di, big
        xor     ax, ax
.fill:  stosw
        add     ax, 7919
        cmp     di, big + LEN
        jb      .fill
        mov     ax, 716Ch
        mov     bx, 2
        xor     cx, cx
        mov     dx, 12h
        mov     si, long_name
        stc
        int     21h
        jc      bad
        mov     bx, ax
        mov     ah, 40h
        mov     cx, LEN
        mov     dx, big
        int     21h
        jc      bad
        cmp     ax, LEN
        jne     bad
        mov     ah, 3Eh
        int     21h
        jc      bad

        step    3
        call    read25
        mov     si, long_alias
        call    entry
        jc      bad
        cmp     word [di + 28], LEN     ; its size
        jne     bad

        step    4
        call    copy
        mov     ah, 2
        call    bios
        jc      bad
        mov     ah, 2
        call    bios
        jc      bad
        mov     si, sector
        mov     di, saved
        mov     cx, 256
        repe cmpsw
        jne     bad

        step    5
        call    read_back
        jc      bad

        step    6
        mov     ah, 3Ch                 ; A:\FDTESTA.TXT with 11 bytes
        xor     cx, cx
        mov     dx, name_a
        int     21h
        jc      bad
        mov     bx, ax
        mov     ah, 40h
        mov     cx, 11
        mov     dx, name_a
        int     21h
        jc      bad
        mov     ah, 3Eh
        int     21h
        jc      bad
        mov     ah, 2
        call    bios
        jc      bad
        mov     si, short_a
        call    entry
        jc      bad
        mov     byte [di + 6], 'B'
        mov     ah, 3
        call    bios
        jc      bad
        mov     dx, name_b
        call    opens
        jc      bad
        mov     dx, name_a
        call    opens
        jnc     bad

        step    7
        call    read25
        mov     si, short_b
        call    entry
        jc      bad
        mov     byte [di + 6], 'A'
        push    bp
        mov     al, 0
        mov     cx, 1
        mov     dx, ROOT
        mov     bx, sector
        int     26h
        pop     dx                      ; the flags stay on the stack
        pop     bp
        jc      bad
        mov     dx, name_a
        call    opens
        jc      bad

        step    8
        mov     ax, 440Dh
        mov     bl, 1
        mov     cx, 0860h
        mov     dx, params
        int     21h
        jc      bad
        cmp     byte [params + 1], 7    ; 1.44 MB
        jne     bad
        mov     ax, 4408h
        mov     bl, 1
        int     21h
        jc      bad
        test    ax, ax
        jnz     bad

        step    9
        mov     di, marks               ; the 18 sectors of track 79, side 1
        mov     cl, 1
.mark:  mov     ax, 014Fh
        stosw
        mov     al, cl
        mov     ah, 2
        stosw
        inc     cl
        cmp     cl, 18
        jbe     .mark
        mov     ah, 18h                 ; 80 tracks of 18 sectors
        mov     cx, 4F12h
        mov     dl, 0
        int     13h
        push    ds
        pop     es
        mov     si, 3
.fmt:   mov     ax, 0512h
        mov     bx, marks
        mov     cx, 4F01h
        mov     dx, 0100h
        int     13h
        jnc     .done
        dec     si
        jnz     .fmt
        jmp     bad
.done:

        step    10
        call    read_back
        jc      bad
        mov     ax, 7141h
        mov     dx, long_name
        xor     si, si
        xor     cx, cx
        stc
        int     21h
        jc      bad
        mov     ah, 41h
        mov     dx, name_a
        int     21h
        jc      bad
        mov     ax, 7143h
        mov     bl, 0
        mov     dx, long_name
        stc
        int     21h
        jnc     bad
        cmp     ax, 2
        jne     bad

        mov     si, msg_pass
        call    print
        xor     al, al
        jmp     finish

bad:
        push    ax
        mov     al, [stepno]
        aam
        add     ax, 3030h
        xchg    al, ah
        mov     [num], ax
        pop     ax
        mov     di, num + 4
        mov     cx, 4
.hex:   rol     ax, 4
        push    ax
        and     al, 15
        cmp     al, 10
        sbb     al, 69h
        das
        stosb
        pop     ax
        loop    .hex
        mov     si, msg_fail
        call    print
        mov     si, num
        call    print
        mov     al, [stepno]
        jmp     finish

; the first sector of the root directory to `sector` by INT 25h
read25: push    bp
        mov     al, 0
        mov     cx, 1
        mov     dx, ROOT
        mov     bx, sector
        int     25h
        pop     dx
        pop     bp
        jc      bad
        ret

; the same by INT 13h AH=02h or 03h: again when the disk was "changed"
bios:   mov     al, 1
        mov     cx, 2
        mov     dx, 100h
        mov     bx, sector
        push    ax
        int     13h
        pop     bx
        jnc     .r
        cmp     ah, 6
        stc
        jne     .r
        mov     ax, bx
        mov     bx, sector
        int     13h
.r:     ret

copy:   mov     si, sector
        mov     di, saved
        mov     cx, 256
        rep movsw
        ret

; DI = the entry in `sector` with the 11 characters at SI, else CF
entry:  mov     di, sector
.n:     push    si
        push    di
        mov     cx, 11
        repe cmpsb
        pop     di
        pop     si
        je      .y
        add     di, 32
        cmp     di, sector + 512
        jb      .n
        stc
        ret
.y:     clc
        ret

; DS:DX = a file that opens and has 11 bytes, else CF
opens:  mov     ax, 3D00h
        int     21h
        jc      .r
        mov     bx, ax
        mov     ax, 4202h
        xor     cx, cx
        xor     dx, dx
        int     21h
        push    ax
        mov     ah, 3Eh
        int     21h
        pop     ax
        cmp     ax, 11
        je      .r
        stc
.r:     ret

; the long name is found and the file has what was written, else CF
read_back:
        mov     ax, 714Eh
        mov     cx, 0
        mov     si, 1
        mov     dx, pattern
        mov     di, find
        stc
        int     21h
        jc      .no
        mov     bx, ax
        mov     ax, 71A1h
        int     21h
        mov     si, find + 2Ch
        mov     di, long_name + 3
.c:     lodsb
        scasb
        jne     .no
        test    al, al
        jnz     .c
        mov     ax, 716Ch
        xor     bx, bx
        xor     cx, cx
        mov     dx, 1
        mov     si, long_name
        stc
        int     21h
        jc      .no
        mov     bx, ax
        mov     ah, 3Fh
        mov     cx, LEN + 10
        mov     dx, back
        int     21h
        jc      .no
        push    ax
        mov     ah, 3Eh
        int     21h
        pop     ax
        cmp     ax, LEN
        jne     .no
        mov     si, big
        mov     di, back
        mov     cx, LEN / 2
        repe cmpsw
        jne     .no
        clc
        ret
.no:    stc
        ret

%include "common.inc"

msg_banner  db 'FDDOS: a diskette from DOS', 13, 10, 0
msg_fail    db 'FDDOS: FAIL step ', 0
msg_pass    db 'FDDOS: PASS', 13, 10, 0
num         db '00, 0000h', 13, 10, 0
stepno      db 0
long_name   db 'A:\A long name written by DOS.data', 0
pattern     db 'A:\*written by*', 0
long_alias  db 'ALONGN~1DAT'
name_a      db 'A:\FDTESTA.TXT', 0
name_b      db 'A:\FDTESTB.TXT', 0
short_a     db 'FDTESTA TXT'
short_b     db 'FDTESTB TXT'
params      db 0
            times 63 db 0

        section .bss
marks       resb 80
find        resb 320
sector      resb 512
saved       resb 512
big         resb LEN
back        resb LEN + 16
