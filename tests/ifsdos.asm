; IFSDOS.COM - DOS files on a drive that a file system driver serves
; through IFSMgr (IFSTEST.VXD on build/ifs.img): the kernel answers DOS's
; redirector calls for it (kernel/kfs.c, kernel/ifsmgr.c).
;   - README.TXT opens on one of D: to H: and reads back as written,
;   - FindFirst/FindNext of X:\*.* with directories lists README.TXT,
;     LONGFI~1.TXT and SUB (a directory): three entries,
;   - X:\SUB\INNER.TXT opens and reads, CHDIR to X:\SUB works.
; Usage: IFSDOS [/T]   /T: also log to the QEMU debug console and power
;                      QEMU off on failure.
; Exit codes: 0 pass, 1 no drive, 2 README.TXT, 3 the listing,
; 4 SUB\INNER.TXT, 5 CHDIR.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16
        org     100h

start:
        cld
        call    parse_args
        mov     si, msg_banner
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
        jc      .bad_readme
        cmp     cx, readme_len
        jne     .bad_readme
        mov     si, buf
        mov     di, readme
        repe cmpsb
        je      .list
.bad_readme:
        mov     si, msg_readme
        mov     al, 2
        jmp     fail

        ; ---- the listing ----
.list:  mov     al, [path]
        mov     [pat], al
        mov     [inner], al
        mov     [subdir], al
        mov     ah, 1Ah
        mov     dx, dta
        int     21h
        mov     ah, 4Eh
        mov     cx, 10h
        mov     dx, pat
        int     21h
        jc      .bad_list
        xor     bp, bp                  ; entries
        xor     di, di                  ; bits: 1 README.TXT, 2 LONGFI~1.TXT, 4 SUB
.entry: inc     bp
        mov     si, dta + 30
        mov     bx, name_readme
        call    same
        jne     .e2
        or      di, 1
.e2:    mov     bx, name_long
        call    same
        jne     .e3
        or      di, 2
.e3:    mov     bx, name_sub
        call    same
        jne     .next
        test    byte [dta + 21], 10h
        jz      .next
        or      di, 4
.next:  mov     ah, 4Fh
        int     21h
        jnc     .entry
        cmp     bp, 3
        jne     .bad_list
        cmp     di, 7
        je      .inner
.bad_list:
        mov     si, msg_list
        mov     al, 3
        jmp     fail

        ; ---- a file in a directory ----
.inner: mov     dx, inner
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
        je      .cd
.bad_inner:
        mov     si, msg_inner
        mov     al, 4
        jmp     fail

.cd:    mov     ah, 3Bh
        mov     dx, subdir
        int     21h
        jnc     .pass
        mov     si, msg_cd
        mov     al, 5
        jmp     fail

.pass:  mov     si, msg_pass
        call    print
        xor     al, al
        jmp     finish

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

%include "common.inc"

msg_banner  db 'IFSDOS: DOS files on an FSD', 13, 10, 0
msg_nodrive db 'IFSDOS: FAIL 1 no drive with README.TXT', 13, 10, 0
msg_readme  db 'IFSDOS: FAIL 2 README.TXT', 13, 10, 0
msg_list    db 'IFSDOS: FAIL 3 the listing of the root', 13, 10, 0
msg_inner   db 'IFSDOS: FAIL 4 SUB\INNER.TXT', 13, 10, 0
msg_cd      db 'IFSDOS: FAIL 5 CHDIR SUB', 13, 10, 0
msg_pass    db 'IFSDOS: PASS', 13, 10, 0
path        db 'D:\README.TXT', 0
pat         db 'D:\*.*', 0
inner       db 'D:\SUB\INNER.TXT', 0
subdir      db 'D:\SUB', 0
name_readme db 'README.TXT', 0
name_long   db 'LONGFI~1.TXT', 0
name_sub    db 'SUB', 0
readme      db 'Hello from the IFSTEST file system driver.', 13, 10
readme_len  equ $ - readme
inner_len   equ 24
dta         times 43 db 0
buf         times 256 db 0
