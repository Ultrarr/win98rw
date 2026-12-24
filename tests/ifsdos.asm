; IFSDOS.COM - DOS files on a drive that a file system driver serves
; through IFSMgr (IFSTEST.VXD on build/ifs.img): the kernel answers DOS's
; redirector calls for it (kernel/kfsdos.c, kernel/ifsmgr.c).
;   - README.TXT opens on one of D: to H: and reads back as written,
;   - FindFirst/FindNext of X:\*.* with directories lists README.TXT,
;     LONGFI~1.TXT and SUB (a directory): three entries,
;   - X:\SUB\INNER.TXT opens and reads, CHDIR to X:\SUB works.
;   - R0.TXT, which IFSTEST.VXD wrote from ring 0, reads back and goes,
;   - DOS.TXT is created, written over two sectors, read back and cut to
;     500 bytes (left for IFSW32); deleting it while open fails; it is
;     renamed and back; a directory with a file in it refuses to go;
;     a full file takes a short write; errors for files and paths that
;     are not there,
;   - release: IFSSTAT.TXT (the FSD's open files and searches) reads
;     F=00 S=00 at the start, after the writes, after a program that ends
;     with a file and a search open (IFSDOS /C), and after a DOS VM that
;     ends with a file, a search and a long name search open (forked
;     with INT 2Fh AX=D901h).
; Usage: IFSDOS [/T] [/C | /Z]   /T: also log to the QEMU debug console and
;        power QEMU off on failure. /C: the child that ends with things
;        open. /Z: only check that nothing is open (after IFSW32, whose
;        process ends with a file and a search open).
; Exit codes: 0 pass, 1 no drive, 2 README.TXT, 3 the listing,
; 4 SUB\INNER.TXT, 5 CHDIR, 6 IFSSTAT.TXT at the start, 7 R0.TXT,
; 8 DOS.TXT, 9 errors, 10 directories, 11 rename, 12 a full file,
; 13 IFSSTAT.TXT after the writes, 14 EXEC, 15 IFSSTAT.TXT after the
; program, 16 the VM, 17 IFSSTAT.TXT after the VM, 18 IFSSTAT.TXT (/Z).
;
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16
        org     100h

start:
        cld
        mov     sp, stack_top
        mov     bx, (stack_top - start + 100h + 15) / 16   ; only what we use: room for EXEC
        mov     ah, 4Ah
        int     21h
        call    parse_args
        call    parse_mode
        cmp     byte [mode], 'C'
        je      .quiet
        mov     si, msg_banner
        call    print
.quiet:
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
        mov     al, [path]
        mov     [stat], al
        mov     [r0txt], al
        mov     [dostxt], al
        mov     [tmptxt], al
        mov     [nosuch], al
        mov     [nodir], al
        mov     [newdir], al
        mov     [infile], al
        mov     [fulltxt], al
        cmp     byte [mode], 'C'
        je      child
        cmp     byte [mode], 'Z'
        jne     .readme
        mov     ah, 3Eh
        int     21h
        mov     al, 18
        call    stat_zero
        mov     si, msg_final
        call    print
        xor     al, al
        jmp     finish
.readme:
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
        je      .r0
.bad_readme:
        mov     si, msg_readme
        mov     al, 2
        jmp     fail

        ; ---- nothing open; R0.TXT from ring 0 ----
.r0:    mov     al, 6
        call    stat_zero
        mov     dx, r0txt
        mov     ax, 3D00h
        int     21h
        jc      .bad_r0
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
        jc      .bad_r0
        cmp     cx, 100
        jne     .bad_r0
        mov     si, buf
        mov     dl, 3
.r0c:   lodsb
        cmp     al, dl
        jne     .bad_r0
        add     dl, 7
        loop    .r0c
        mov     ah, 41h
        mov     dx, r0txt
        int     21h
        jnc     .list
.bad_r0:
        mov     si, msg_r0
        mov     al, 7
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
        jnc     writes
        mov     si, msg_cd
        mov     al, 5
        jmp     fail

; ------------------------------------------------------------ writes
writes:
        mov     di, big                 ; byte i: i * 5 + 1
        mov     cx, BIG
        mov     al, 1
.fill:  stosb
        add     al, 5
        loop    .fill
        mov     ah, 3Ch                 ; DOS.TXT
        xor     cx, cx
        mov     dx, dostxt
        int     21h
        jc      .bad
        mov     bx, ax
        mov     ah, 40h
        mov     cx, 1000
        mov     dx, big
        int     21h
        jc      .badc
        cmp     ax, 1000
        jne     .badc
        mov     ax, 4200h
        xor     cx, cx
        xor     dx, dx
        int     21h
        mov     ah, 3Fh
        mov     cx, 1100
        mov     dx, back
        int     21h
        jc      .badc
        cmp     ax, 1000
        jne     .badc
        mov     si, big
        mov     di, back
        mov     cx, 1000
        repe cmpsb
        jne     .badc
        mov     ax, 4200h               ; cut to 500
        xor     cx, cx
        mov     dx, 500
        int     21h
        mov     ah, 40h
        xor     cx, cx
        int     21h
        jc      .badc
        mov     ax, 4202h
        xor     cx, cx
        xor     dx, dx
        int     21h
        cmp     ax, 500
        jne     .badc
        mov     ah, 41h                 ; open: it stays
        mov     dx, dostxt
        int     21h
        jnc     .badc
        mov     ah, 3Eh
        int     21h
        jc      .bad
        mov     ax, 3D00h
        mov     dx, dostxt
        int     21h
        jc      .bad
        mov     bx, ax
        mov     ax, 4202h
        xor     cx, cx
        xor     dx, dx
        int     21h
        push    ax
        mov     ah, 3Eh
        int     21h
        pop     ax
        cmp     ax, 500
        je      errors
        jmp     .bad
.badc:  mov     ah, 3Eh
        int     21h
.bad:   mov     si, msg_dostxt
        mov     al, 8
        jmp     fail

errors:
        mov     ax, 3D00h
        mov     dx, nosuch
        int     21h
        jnc     .bad
        cmp     ax, 2
        jne     .bad
        mov     ax, 3D00h
        mov     dx, nodir
        int     21h
        jnc     .bad
        cmp     ax, 3
        jne     .bad
        mov     ax, 6C00h               ; extended open, create new: it is there
        mov     bx, 2
        xor     cx, cx
        mov     dx, 10h
        mov     si, dostxt
        int     21h
        jc      dirs
        mov     bx, ax
        mov     ah, 3Eh
        int     21h
.bad:   mov     si, msg_errors
        mov     al, 9
        jmp     fail

dirs:   mov     ah, 39h
        mov     dx, newdir
        int     21h
        jc      .bad
        mov     ah, 3Ch
        xor     cx, cx
        mov     dx, infile
        int     21h
        jc      .bad
        mov     bx, ax
        mov     ah, 3Eh
        int     21h
        mov     ah, 3Ah                 ; not empty: it stays
        mov     dx, newdir
        int     21h
        jnc     .bad
        mov     ah, 41h
        mov     dx, infile
        int     21h
        jc      .bad
        mov     ah, 3Ah
        mov     dx, newdir
        int     21h
        jc      .bad
        mov     ah, 3Bh                 ; gone
        mov     dx, newdir
        int     21h
        jnc     .bad
        jmp     rename
.bad:   mov     si, msg_dirs
        mov     al, 10
        jmp     fail

rename: mov     ah, 56h
        mov     dx, dostxt
        mov     di, tmptxt
        int     21h
        jc      .bad
        mov     ax, 3D00h
        mov     dx, dostxt
        int     21h
        jc      .gone
        mov     bx, ax
        mov     ah, 3Eh
        int     21h
        jmp     .bad
.gone:  mov     ah, 56h
        mov     dx, tmptxt
        mov     di, dostxt
        int     21h
        jnc     full
.bad:   mov     si, msg_rename
        mov     al, 11
        jmp     fail

full:   mov     ah, 3Ch
        xor     cx, cx
        mov     dx, fulltxt
        int     21h
        jc      .bad
        mov     bx, ax
        mov     ah, 40h
        mov     cx, BIG
        mov     dx, big
        int     21h
        jc      .badc
        cmp     ax, 8192                ; the 16 sectors a new file has
        jne     .badc
        mov     ah, 40h
        mov     cx, 10
        mov     dx, big
        int     21h
        jc      .none                   ; ERROR_DISK_FULL, or nothing written
        test    ax, ax
        jnz     .badc
.none:  mov     ah, 3Eh
        int     21h
        mov     ah, 41h
        mov     dx, fulltxt
        int     21h
        jnc     release
        jmp     .bad
.badc:  mov     ah, 3Eh
        int     21h
.bad:   mov     si, msg_full
        mov     al, 12
        jmp     fail

; ----------------------------------------------------------- release
release:
        mov     al, 13
        call    stat_zero
        ; a program that ends with a file and a search open
        mov     es, [2Ch]               ; our own name, after the environment
        xor     di, di
.env:   cmp     word [es:di], 0
        je      .envend
        inc     di
        jmp     .env
.envend:
        add     di, 4                   ; the two zeros, the string count
        mov     si, di
        mov     di, self
.copy:  mov     al, [es:si]
        mov     [di], al
        inc     si
        inc     di
        test    al, al
        jnz     .copy
        push    cs
        pop     es
        mov     [epb_tail + 2], cs
        mov     [epb_fcb1 + 2], cs
        mov     [epb_fcb2 + 2], cs
        mov     ax, 4B00h
        mov     dx, self
        mov     bx, epb
        int     21h
        mov     bx, cs                  ; DOS 2 kept no registers: ours back
        cli
        mov     ss, bx
        mov     sp, stack_top
        sti
        mov     ds, bx
        mov     es, bx
        jnc     .ran
        mov     si, msg_exec
        mov     al, 14
        jmp     fail
.ran:   mov     ah, 4Dh
        int     21h
        test    al, al
        jz      .ok
        mov     si, msg_exec
        mov     al, 14
        jmp     fail
.ok:    mov     al, 15
        call    stat_zero
        jmp     vm_end

; a DOS VM that ends with a file, a search and a long name search open
vm_end: mov     ax, 0D900h
        int     2Fh
        cmp     bx, 5739h
        jne     .bad
        mov     ax, 0D901h
        int     2Fh
        jc      .bad
        test    ax, ax
        jz      vm_child
        call    ticks
        mov     [t0], ax
.wait:  mov     ax, 0D903h
        int     2Fh
        cmp     bx, 1                   ; only this VM again
        je      .ended
        call    ticks
        sub     ax, [t0]
        cmp     ax, 18 * 20
        ja      .bad
        hlt
        jmp     .wait
.ended: mov     al, 17
        call    stat_zero
        jmp     pass
.bad:   mov     si, msg_vm
        mov     al, 16
        jmp     fail

vm_child:
        call    leave_open
        mov     ax, 714Eh               ; a long name search, not closed
        mov     cx, 37h
        mov     si, 1
        mov     dx, pat
        mov     di, w32fd
        int     21h
        mov     ax, 0D902h              ; the VM ends
        int     2Fh
        jmp     $

; /C: a program that ends with README.TXT and a search open
child:  mov     ah, 3Eh
        int     21h
        call    leave_open
        mov     ax, 4C00h
        int     21h

leave_open:
        mov     ax, 3D00h
        mov     dx, path
        int     21h
        mov     ah, 1Ah
        mov     dx, dta
        int     21h
        mov     ah, 4Eh
        mov     cx, 10h
        mov     dx, pat
        int     21h
        ret

; IFSSTAT.TXT reads F=00 S=00: else fail with code AL
stat_zero:
        mov     [code], al
        mov     ax, 3D00h
        mov     dx, stat
        int     21h
        jc      .bad
        mov     bx, ax
        mov     ah, 3Fh
        mov     cx, 20
        mov     dx, back
        int     21h
        pushf
        push    ax
        mov     ah, 3Eh
        int     21h
        pop     cx
        popf
        jc      .bad
        cmp     cx, stat_ok_len
        jne     .bad
        mov     si, back
        mov     di, stat_ok
        repe cmpsb
        jne     .bad
        ret
.bad:   mov     byte [back + 9], 0
        mov     si, msg_stat
        call    print
        mov     si, back
        call    print
        mov     si, msg_crlf
        mov     al, [code]
        jmp     fail

ticks:  push    es
        mov     ax, 40h
        mov     es, ax
        mov     ax, [es:6Ch]
        pop     es
        ret

; /C or /Z into [mode]
parse_mode:
        mov     si, 81h
        movzx   cx, byte [80h]
.arg:   jcxz    .done
        lodsb
        dec     cx
        cmp     al, '/'
        jne     .arg
        jcxz    .done
        lodsb
        dec     cx
        and     al, 0DFh
        cmp     al, 'C'
        je      .set
        cmp     al, 'Z'
        jne     .arg
.set:   mov     [mode], al
        jmp     .arg
.done:  ret

pass:   mov     si, msg_pass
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
msg_final   db 'IFSDOS: ALL RELEASED', 13, 10, 0
msg_stat    db 'IFSDOS: FAIL IFSSTAT.TXT reads ', 0
msg_crlf    db 13, 10, 0
msg_r0      db 'IFSDOS: FAIL 7 R0.TXT', 13, 10, 0
msg_dostxt  db 'IFSDOS: FAIL 8 DOS.TXT', 13, 10, 0
msg_errors  db 'IFSDOS: FAIL 9 errors', 13, 10, 0
msg_dirs    db 'IFSDOS: FAIL 10 directories', 13, 10, 0
msg_rename  db 'IFSDOS: FAIL 11 rename', 13, 10, 0
msg_full    db 'IFSDOS: FAIL 12 a full file', 13, 10, 0
msg_exec    db 'IFSDOS: FAIL 14 IFSDOS /C', 13, 10, 0
msg_vm      db 'IFSDOS: FAIL 16 the second VM', 13, 10, 0
stat        db 'D:\IFSSTAT.TXT', 0
stat_ok     db 'F=00 S=00', 13, 10
stat_ok_len equ $ - stat_ok
r0txt       db 'D:\R0.TXT', 0
dostxt      db 'D:\DOS.TXT', 0
tmptxt      db 'D:\TMP.TXT', 0
nosuch      db 'D:\NOSUCH.TXT', 0
nodir       db 'D:\NODIR\A.TXT', 0
newdir      db 'D:\NEWDIR', 0
infile      db 'D:\NEWDIR\IN.TXT', 0
fulltxt     db 'D:\FULL.TXT', 0
mode        db 0
code        db 0
t0          dw 0
tail        db 3, ' /C', 13
epb         dw 0                        ; the environment: a copy of ours
epb_tail    dw tail, 0
epb_fcb1    dw fcb, 0
epb_fcb2    dw fcb, 0
fcb         times 16 db 0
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

BIG         equ 8192 + 512
        absolute $
self        resb 128
w32fd       resb 320
back        resb 1200
big         resb BIG
            resb 512
stack_top:
