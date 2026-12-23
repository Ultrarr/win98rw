; FATDOS /T [R|F] -- shared with FATW32 on the disposable D: volume. F:
; a full disk from DOS, its space free again after the delete.
; SPDX-License-Identifier: GPL-2.0-or-later
        cpu     386
        bits    16
        org     100h
        cld
        call    parse_args
        cmp     byte [testmode], 0
        je      bad
        movzx   bx, byte [80h]
.blank: mov     al, [80h + bx]
        dec     bx
        cmp     al, ' '                ; COMMAND.COM leaves the one before a ">"
        je      .blank
        or      al, 20h
        cmp     al, 'r'
        je      read_back
        cmp     al, 'f'
        je      full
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

; D:\DOSFILL.BIN takes all free space. A write that does not fit writes
; nothing: a count of 0 without an error, so ever smaller ones follow.
; AH=36h and AX=7303h say none is left; then the delete.
full:   call    space
        mov     [freec], eax
        mov     ah, 3Ch
        xor     cx, cx
        mov     dx, fill
        int     21h
        jc      bad
        mov     bx, ax
.w:     mov     ah, 40h
        mov     cx, [chunk]
        mov     dx, 0                  ; any 32 KiB will do
        int     21h
        jc      bad
        movzx   eax, ax
        add     [written], eax
        cmp     ax, [chunk]
        je      .w
        test    ax, ax
        jnz     bad
        shr     word [chunk], 1
        cmp     word [chunk], 512
        jae     .w
        mov     si, wrote
        call    print
        mov     eax, [written]
        call    hex
        call    space
        mov     [left], eax
        mov     ah, 40h
        mov     cx, 1
        mov     dx, data
        int     21h
        jc      .e
        test    ax, ax
        jnz     bad
.e:     mov     ah, 3Eh
        int     21h
        jc      bad
        mov     ax, [spc]
        shl     ax, 9
        movzx   eax, ax
        mul     dword [freec]
        cmp     eax, [written]
        jne     bad
        cmp     dword [left], 0
        jne     bad
        mov     ah, 39h                ; no room for a directory
        mov     dx, newdir
        int     21h
        jnc     bad
        mov     si, smkdir
        call    code
        mov     ax, 7139h
        mov     dx, longdir
        stc
        int     21h
        jnc     bad
        mov     si, slong
        call    code
        mov     ah, 5Bh                ; but for a file's entry
        xor     cx, cx
        mov     dx, newdir
        int     21h
        jc      bad
        mov     bx, ax
        mov     ax, 4200h              ; not for a hole
        xor     cx, cx
        mov     dx, 100
        int     21h
        mov     ah, 40h
        mov     cx, 3
        mov     dx, data
        int     21h
        mov     si, shole
        call    code
        mov     ax, 4202h
        xor     cx, cx
        xor     dx, dx
        int     21h
        mov     si, slen
        call    code
        mov     ah, 3Eh
        int     21h
        mov     ah, 41h
        mov     dx, newdir
        int     21h
        jc      bad
        mov     ah, 41h
        mov     dx, fill
        int     21h
        jc      bad
        call    space
        cmp     eax, [freec]
        jne     bad
; the root of FAT12 and FAT16 takes no more than its size
        xor     bp, bp
.r:     call    rootname
        mov     ah, 5Bh
        xor     cx, cx
        mov     dx, rootf
        int     21h
        jc      .rfull
        mov     bx, ax
        mov     ah, 3Eh
        int     21h
        inc     bp
        cmp     bp, 600
        jb      .r
        xor     ax, ax
        clc
.rfull: mov     si, sroot
        call    code
        mov     ax, bp
        mov     si, sfiles
        clc
        call    code
        cmp     bp, 600
        je      .rdel
        mov     ax, 716Ch              ; nor a long name's entries
        mov     bx, 2
        xor     cx, cx
        mov     dx, 10h
        mov     si, longdir
        xor     di, di
        stc
        int     21h
        jnc     bad
        mov     si, slong
        call    code
        test    bp, bp
        jz      .rdone
.rdel:  dec     bp
        call    rootname
        mov     ah, 41h
        mov     dx, rootf
        int     21h
        jc      bad
        test    bp, bp
        jnz     .rdel
.rdone: mov     si, fullok
        jmp     pass

; EAX = free clusters of D: by AX=7303h, [spc] its sectors per cluster;
; prints both calls' answers
space:  push    bx
        mov     si, s36
        call    print
        mov     ah, 36h
        mov     dl, 4
        int     21h
        push    dx
        push    bx
        movzx   eax, ax
        call    hex
        pop     ax
        movzx   eax, ax
        call    hex
        pop     ax
        movzx   eax, ax
        call    hex
        mov     si, s73
        call    print
        mov     ax, 7303h
        mov     dx, root
        mov     di, fd
        mov     cx, 2Ch
        push    ds
        pop     es
        stc
        int     21h
        jc      bad
        mov     eax, [fd + 4]
        mov     [spc], ax
        call    hex
        mov     eax, [fd + 0Ch]
        call    hex
        mov     eax, [fd + 10h]
        call    hex
        mov     eax, [fd + 14h]
        call    hex
        mov     eax, [fd + 18h]
        call    hex
        mov     eax, [fd + 1Ch]
        call    hex
        mov     eax, [fd + 20h]
        call    hex
        mov     eax, [fd + 0Ch]
        pop     bx
        ret

; prints SI, the carry and AX
code:   pushad
        pushf
        push    ax
        call    print
        pop     ax
        popf
        setc    cl
        movzx   ecx, cl
        shl     ecx, 16
        mov     cx, ax
        mov     eax, ecx
        call    hex
        popad
        ret

rootname:
        mov     ax, bp
        mov     cx, 3
        mov     di, rootf + 7
.d:     xor     dx, dx
        mov     bx, 10
        div     bx
        add     dl, '0'
        mov     [di], dl
        dec     di
        loop    .d
        ret

hex:    pushad
        mov     cx, 8
        mov     di, digits
.d:     rol     eax, 4
        mov     bl, al
        and     bl, 15
        add     bl, '0'
        cmp     bl, '9'
        jbe     .s
        add     bl, 7
.s:     mov     [di], bl
        inc     di
        loop    .d
        mov     si, digits
        call    print
        popad
        ret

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
fullok    db 13,10,'FATDOS: FULL PASS',13,10,0
wrote     db 13,10,'FATDOS: written ',0
s36       db 13,10,'FATDOS: AH=36h ',0
s73       db 13,10,'FATDOS: AX=7303h ',0
smkdir    db 13,10,'FATDOS: mkdir ',0
slong     db 'long ',0
shole     db 13,10,'FATDOS: hole ',0
slen      db 'length ',0
sroot     db 13,10,'FATDOS: root ',0
sfiles    db 'files ',0
rootf     db 'D:\RT000.TMP',0
digits    db '00000000 ',0
root      db 'D:\',0
fill      db 'D:\DOSFILL.BIN',0
longdir   db 'D:\No room for this one',0
newdir    db 'D:\NODIR',0
freec     dd 0
left      dd 0
written   dd 0
spc       dw 0
chunk     dw 32768
fd        times 320 db 0
