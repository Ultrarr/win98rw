; CDPORT.COM - a DOS CD-ROM driver as W98RW.COM and the kernel see one
; (scripts/cdshare.sh, docs/cleanroom/disk.md):
;   CDPORT      stays resident and answers MSCDEX's installation check
;               (INT 2Fh AX=1500h) with one drive, E:. Loaded before W98RW a
;               channel with a disk and a CD-ROM drive stays with the BIOS.
;   CDPORT /P   under W98RW, on such a channel of the kernel's: the ports
;               1F0h-1F7h and 3F6h read FFh, and what is written there (here
;               a WRITE SECTORS for sector 0) reaches no drive.
; Prints "CDPORT: PASS" (to the QEMU debug console too), or FAIL and the
; port with exit code 1.
; SPDX-License-Identifier: GPL-2.0-or-later
        cpu     486
        bits    16
        org     100h

        jmp     start

old2f   dd      0
int2f:  cmp     ax, 1500h
        jne     .chain
        mov     bx, 1
        mov     cx, 4                   ; E:
        iret
.chain: jmp     far [cs:old2f]
resident_end:

start:  mov     si, 81h
.arg:   lodsb
        cmp     al, 13
        je      stay
        and     al, 5Fh
        cmp     al, 'P'
        jne     .arg

        mov     dx, 1F7h                ; look first: on a channel that is not
        in      al, dx                  ; closed the write below would be real
        cmp     al, 0FFh
        jne     bad
        mov     cx, 200
.round: mov     dx, 1F6h
        mov     al, 0E0h                ; the disk, LBA 0, one sector, WRITE SECTORS
        out     dx, al
        mov     dx, 1F2h
        mov     al, 1
        out     dx, al
        mov     al, 0
        inc     dx
        out     dx, al
        inc     dx
        out     dx, al
        inc     dx
        out     dx, al
        mov     dx, 1F7h
        mov     al, 30h
        out     dx, al
        mov     dx, 1F0h
        mov     bx, 256
.data:  out     dx, ax
        dec     bx
        jnz     .data
        mov     dx, 3F6h
        mov     al, 4                   ; and a reset
        out     dx, al
        in      al, dx
        cmp     al, 0FFh
        jne     bad
        mov     dx, 1F1h
.port:  in      al, dx
        cmp     al, 0FFh
        jne     bad
        inc     dx
        cmp     dx, 1F8h
        jb      .port
        loop    .round
        mov     si, pass
        call    say
        mov     ax, 4C00h
        int     21h

bad:    mov     al, dl
        mov     cx, 2
        mov     di, port
.hex:   rol     al, 4
        push    ax
        and     al, 15
        cmp     al, 10
        sbb     al, 69h
        das
        stosb
        pop     ax
        loop    .hex
        mov     si, failed
        call    say
        mov     ax, 4C01h
        int     21h

say:    lodsb
        test    al, al
        jz      .done
        out     0E9h, al
        mov     dl, al
        mov     ah, 2
        int     21h
        jmp     say
.done:  ret

stay:   mov     ax, 352Fh
        int     21h
        mov     [old2f], bx
        mov     [old2f + 2], es
        mov     dx, int2f
        mov     ax, 252Fh
        int     21h
        mov     dx, (resident_end - $$ + 100h + 15) / 16
        mov     ax, 3100h
        int     21h

pass    db      'CDPORT: PASS', 13, 10, 0
failed  db      'CDPORT: FAIL port x'
port    db      '00', 13, 10, 0
