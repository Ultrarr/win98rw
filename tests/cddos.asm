; CDDOS.COM - DOS files on a CD-ROM through IOS and the kernel's ISO 9660
; file system (kernel/ios.c, kernel/isofs.c, build/cd.iso from scripts/mkiso.py):
;   - CDTEST.TXT opens on one of D: to H: and reads back as written,
;   - FindFirst/FindNext of X:\*.* with directories lists four entries:
;     BIG.BIN, CDTEST.TXT, an alias LONGF*~*.TXT (the kernel's ISO 9660
;     says LONGFI~1.TXT, Windows 98's CDFS.VXD LONGF~10.TXT) and a
;     directory (the alias of a Cyrillic name: _____~1, _____~5),
;   - the *.TXT in that directory opens and reads, a file cannot be created,
;   - MSCDEX's INT 2Fh 1500h and 150Bh answer and return to the caller.
; Usage: CDDOS [/T] [/E]
;   /T also logs to the QEMU debug console and powers QEMU off on failure.
;   /E expects an empty drive. MSCDEX must list it and report not ready.
; Exit codes: 0 pass, 1 no drive, 2 CDTEST.TXT, 3 the listing,
; 4 the file in the directory, 5 a file was created, 6 MSCDEX,
; 7 audio requests, 8 the empty drive.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16
        org     100h

start:
        cld
        call    parse_args
        mov     si, 81h
        movzx   cx, byte [80h]
.arg:   cmp     cx, 2
        jb      .disc
        lodsb
        dec     cx
        cmp     al, '/'
        jne     .arg
        mov     al, [si]
        or      al, 20h
        cmp     al, 'e'
        je      empty_drive
        jmp     .arg
.disc:  mov     si, msg_banner
        call    print
        ; ---- the drive ----
        mov     byte [path], 'D'
.drive: mov     dx, path
        mov     ax, 3D00h
        int     21h
        jnc     .found
        inc     byte [path]
        cmp     byte [path], 'I'
        jb      .drive
        mov     si, msg_nodrive
        mov     al, 1
        jmp     fail
.found: mov     bx, ax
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
        jc      .bad_text
        cmp     cx, text_len
        jne     .bad_text
        mov     si, buf
        mov     di, text
        repe cmpsb
        je      .list
.bad_text:
        mov     si, msg_text
        mov     al, 2
        jmp     fail

        ; ---- the listing ----
.list:  mov     al, [path]
        mov     [pat], al
        mov     [inner], al
        mov     [newf], al
        mov     ah, 1Ah
        mov     dx, dta
        int     21h
        mov     ah, 4Eh
        mov     cx, 10h
        mov     dx, pat
        int     21h
        jc      .bad_list
        xor     bp, bp                  ; entries
        xor     di, di                  ; bits: 1 BIG.BIN, 2 CDTEST.TXT, 4 LONGFI~1.TXT, 8 _____~1
.entry: inc     bp
        mov     si, dta + 30
        mov     bx, name_big
        call    same
        jne     .e2
        or      di, 1
.e2:    mov     bx, name_text
        call    same
        jne     .e3
        or      di, 2
.e3:    cmp     dword [si], 'LONG'
        jne     .e4
        cmp     byte [si + 4], 'F'
        jne     .e4
        or      di, 4
.e4:    test    byte [dta + 21], 10h
        jz      .next
        or      di, 8
        mov     bx, inner + 3           ; X:\directory\*.TXT
        call    copy
        mov     [inner_end], bx
        mov     si, inner_pat
        call    copy
.next:  mov     ah, 4Fh
        int     21h
        jnc     .entry
        cmp     bp, 4
        jne     .bad_list
        cmp     di, 15
        je      .inner
.bad_list:
        mov     si, msg_list
        mov     al, 3
        jmp     fail

        ; ---- a file in the directory ----
.inner: mov     ah, 4Eh
        xor     cx, cx
        mov     dx, inner
        int     21h
        jc      .bad_inner
        mov     bx, [inner_end]
        inc     bx
        mov     si, dta + 30
        call    copy
        mov     dx, inner
        mov     ax, 3D00h
        int     21h
        jc      .bad_inner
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
        jc      .bad_inner
        cmp     cx, inner_len
        jne     .bad_inner
        cmp     dword [buf], 'Insi'
        je      .create
.bad_inner:
        mov     si, msg_inner
        mov     al, 4
        jmp     fail

        ; ---- read only ----
.create:
        mov     ah, 3Ch
        xor     cx, cx
        mov     dx, newf
        int     21h
        jc      .mscdex
        mov     bx, ax
        mov     ah, 3Eh
        int     21h
        mov     si, msg_create
        mov     al, 5
        jmp     fail

        ; ---- MSCDEX's install check answers (and returns: CDPATCH of
        ; Dune II's CD hung here) with the CD's drive ----
.mscdex:
        mov     ax, 1500h
        xor     bx, bx
        int     2Fh
        test    bx, bx
        jz      .bad_mscdex
        mov     al, [path]
        sub     al, 'A'
        cmp     cl, al
        ja      .bad_mscdex
        mov     ax, 150Bh
        xor     ch, ch
        mov     cl, [path]
        sub     cl, 'A'
        int     2Fh
        cmp     bx, 0ADADh
        jne     .bad_mscdex
        test    ax, ax
        jnz     .audio
.bad_mscdex:
        mov     si, msg_mscdex
        mov     al, 6
        jmp     fail

        ; ---- CD audio by device requests (1510h): the test disc has only
        ; its data track, so a play fails; stop is done and the audio
        ; status says nothing plays ----
.audio:
        mov     byte [req + 2], 132         ; play audio, HSG, 75 blocks from 0
        mov     byte [req + 0Dh], 0
        mov     dword [req + 0Eh], 0
        mov     dword [req + 12h], 75
        call    devreq
        test    word [req + 3], 8000h
        jz      .bad_audio
        mov     byte [req + 2], 133         ; stop audio
        call    devreq
        cmp     word [req + 3], 0100h
        jne     .bad_audio
        mov     byte [req + 2], 3           ; IOCTL input 15: audio status
        mov     word [req + 0Eh], ctl
        mov     [req + 10h], ds
        mov     word [req + 12h], 11
        mov     byte [ctl], 15
        mov     word [ctl + 1], 0FFFFh
        call    devreq
        cmp     word [req + 3], 0100h
        jne     .bad_audio
        cmp     word [ctl + 1], 2           ; stopped, the last play "to 00:02:00" (as on SE)
        jne     .bad_audio
        cmp     dword [ctl + 7], 0200h
        je      .pass
.bad_audio:
        mov     si, msg_audio
        mov     al, 7
        jmp     fail

.pass:  mov     si, msg_pass
        call    print
        xor     al, al
        jmp     finish

; An empty drive still has a letter. Reading its first volume descriptor
; (INT 2Fh AX=1505h) must fail with DOS error 21, device not ready.
empty_drive:
        mov     ax, 1500h
        xor     bx, bx
        int     2Fh
        test    bx, bx
        jz      .bad
        mov     ax, 1505h               ; CX = first CD-ROM drive
        xor     dx, dx
        push    ds
        pop     es
        mov     bx, sector
        int     2Fh
        jnc     .bad
        cmp     ax, 21
        jne     .bad
        mov     si, msg_empty
        call    print
        xor     al, al
        jmp     finish
.bad:   mov     si, msg_bad_empty
        mov     al, 8
        jmp     fail

; the request at req to the CD's drive through MSCDEX
devreq: mov     byte [req], 1Ah
        mov     word [req + 3], 0
        mov     ax, 1510h
        xor     ch, ch
        mov     cl, [path]
        sub     cl, 'A'
        push    ds
        pop     es
        mov     bx, req
        int     2Fh
        ret

; DS:SI = the found name (ASCIIZ), BX = the wanted one: ZF if the same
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

; copy the ASCIIZ at DS:SI to DS:BX; BX = its end
copy:   lodsb
        mov     [bx], al
        inc     bx
        test    al, al
        jnz     copy
        dec     bx
        ret

%include "common.inc"

msg_banner  db 'CDDOS: DOS files on a CD-ROM', 13, 10, 0
msg_nodrive db 'CDDOS: FAIL 1 no drive with CDTEST.TXT', 13, 10, 0
msg_text    db 'CDDOS: FAIL 2 CDTEST.TXT', 13, 10, 0
msg_list    db 'CDDOS: FAIL 3 the listing of the root', 13, 10, 0
msg_inner   db 'CDDOS: FAIL 4 the file in the directory', 13, 10, 0
msg_create  db 'CDDOS: FAIL 5 a file was created on the CD', 13, 10, 0
msg_mscdex  db 'CDDOS: FAIL 6 MSCDEX install check (INT 2Fh 1500h, 150Bh)', 13, 10, 0
msg_audio   db 'CDDOS: FAIL 7 CD audio requests (1510h: play, stop, audio status)', 13, 10, 0
msg_pass    db 'CDDOS: PASS', 13, 10, 0
msg_empty   db 'CDDOS: EMPTY PASS', 13, 10, 0
msg_bad_empty db 'CDDOS: FAIL 8 expected an empty CD-ROM drive', 13, 10, 0
path        db 'D:\CDTEST.TXT', 0
pat         db 'D:\*.*', 0
inner       db 'D:\'
            times 32 db 0
inner_end   dw 0
inner_pat   db '\*.TXT', 0
newf        db 'D:\NEW.TXT', 0
name_big    db 'BIG.BIN', 0
name_text   db 'CDTEST.TXT', 0
text        db 'Hello from the CD.', 13, 10
text_len    equ $ - text
inner_len   equ 24
dta         times 43 db 0
buf         times 256 db 0
req         times 32 db 0
ctl         times 16 db 0

        section .bss
sector      resb 2048
