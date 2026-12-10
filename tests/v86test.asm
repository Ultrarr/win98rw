; V86TEST.COM - runs after W98RW.COM and checks that DOS really continues
; inside VM 1 under the win98rw kernel:
;   - the CPU is in protected mode (V86) while DOS runs,
;   - the BIOS timer tick advances (IRQ 0 is reflected into VM 1),
;   - DOS file I/O works (INT 21h is reflected into VM 1),
;   - a program that runs a privileged instruction (LGDT, as a DOS
;     extender that switches to protected mode by itself) ends with code
;     FFh and DOS goes on (a copy of itself started with /G).
; Usage: V86TEST [/T]   /T: also log to the QEMU debug console and power
;                       QEMU off on failure (see DONE.COM).
; Exit codes: 0 pass, 1 not in V86 mode, 2 timer stuck, 3 file I/O failed,
; 4 the program with LGDT did not end with code FFh.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16
        org     100h

start:
        cld
        mov     si, 81h
        movzx   cx, byte [80h]
.arg:   jcxz    .argdone
        lodsb
        dec     cx
        cmp     al, '/'
        jne     .arg
        jcxz    .argdone
        lodsb
        dec     cx
        or      al, 20h
        cmp     al, 'g'
        je      priv
        cmp     al, 't'
        jne     .arg
        mov     byte [testmode], 1
        jmp     .arg
.argdone:
        mov     si, msg_banner
        call    print

        smsw    ax
        test    al, 1
        jnz     .v86
        mov     si, msg_notv86
        call    print
        mov     al, 1
        jmp     finish
.v86:   mov     si, msg_v86
        call    print

        ; ---- timer: wait for the tick count at 0040:006C to change ----
        push    es
        mov     ax, 40h
        mov     es, ax
        sti
        mov     bx, [es:6Ch]
        mov     ecx, 4000000h
.tick:  cmp     bx, [es:6Ch]
        jne     .ticked
        dec     ecx
        jnz     .tick
        pop     es
        mov     si, msg_timer_bad
        call    print
        mov     al, 2
        jmp     finish
.ticked:
        ; and once more, to be sure it keeps going
        mov     bx, [es:6Ch]
        mov     ecx, 4000000h
.tick2: cmp     bx, [es:6Ch]
        jne     .ticked2
        dec     ecx
        jnz     .tick2
        pop     es
        mov     si, msg_timer_bad
        call    print
        mov     al, 2
        jmp     finish
.ticked2:
        pop     es
        mov     si, msg_timer
        call    print

        ; ---- file I/O through INT 21h ----
        mov     di, buf
        mov     cx, BUFLEN
        xor     al, al
.fill:  stosb
        add     al, 37
        loop    .fill
        mov     ah, 3Ch
        xor     cx, cx
        mov     dx, fname
        int     21h
        jc      .ioerr
        mov     bx, ax
        mov     ah, 40h
        mov     cx, BUFLEN
        mov     dx, buf
        int     21h
        jc      .ioerr
        cmp     ax, BUFLEN
        jne     .ioerr
        mov     ah, 3Eh
        int     21h
        mov     ax, 3D00h
        mov     dx, fname
        int     21h
        jc      .ioerr
        mov     bx, ax
        mov     ah, 3Fh
        mov     cx, BUFLEN
        mov     dx, buf2
        int     21h
        jc      .ioerr
        cmp     ax, BUFLEN
        jne     .ioerr
        mov     ah, 3Eh
        int     21h
        mov     si, buf
        mov     di, buf2
        mov     cx, BUFLEN
        repe    cmpsb
        jne     .ioerr
        mov     ah, 41h
        mov     dx, fname
        int     21h
        jc      .ioerr
        mov     si, msg_io
        call    print

        ; ---- a copy of ourselves with /G runs LGDT: it ends, we go on ----
        mov     sp, 3FFEh
        mov     ah, 4Ah                 ; keep 16 KiB
        mov     bx, 400h
        int     21h
        jc      .gerr
        push    ds
        mov     ds, [2Ch]               ; the environment: our name follows it
        xor     si, si
.env:   lodsb
        or      al, [si]
        jnz     .env
        add     si, 3                   ; the second 0 and the string count
        mov     di, selfname
.name:  lodsb
        stosb
        test    al, al
        jnz     .name
        pop     ds
        mov     [pb_tail+2], cs
        mov     [pb_fcb1+2], cs
        mov     [pb_fcb2+2], cs
        mov     ax, 4B00h
        mov     dx, selfname
        mov     bx, pblock
        int     21h
        jc      .gerr
        mov     ah, 4Dh
        int     21h
        cmp     ax, 00FFh               ; normal end, code FFh
        jne     .gerr
        mov     si, msg_priv
        call    print
        mov     si, msg_pass
        call    print
        xor     al, al
        jmp     finish
.ioerr:
        mov     si, msg_io_bad
        call    print
        mov     al, 3
        jmp     finish
.gerr:
        mov     si, msg_priv_bad
        call    print
        mov     al, 4

finish:
        cmp     byte [testmode], 0
        je      .dos
        test    al, al
        jz      .dos
        out     0F4h, al
.dos:   mov     ah, 4Ch
        int     21h

; V86TEST /G: LGDT in V86 mode raises #GP; the kernel must end us
priv:   lgdt    [gdtr]
        mov     ax, 4C00h               ; still here: wrong
        int     21h

print:
        push    ax
        push    dx
.n:     lodsb
        test    al, al
        jz      .e
        cmp     byte [testmode], 0
        je      .nd
        out     0E9h, al
.nd:    mov     dl, al
        mov     ah, 2
        int     21h
        jmp     .n
.e:     pop     dx
        pop     ax
        ret

msg_banner    db 'V86TEST', 13, 10, 0
msg_notv86    db 'FAIL: DOS is running in real mode, not in VM 1', 13, 10, 0
msg_v86       db 'CPU is in V86 mode while DOS runs', 13, 10, 0
msg_timer     db 'BIOS timer ticks (IRQ 0 reflected)', 13, 10, 0
msg_timer_bad db 'FAIL: BIOS timer does not tick', 13, 10, 0
msg_io        db 'DOS file write/read/delete ok', 13, 10, 0
msg_io_bad    db 'FAIL: DOS file I/O', 13, 10, 0
msg_priv      db 'a program with LGDT ended with code FFh', 13, 10, 0
msg_priv_bad  db 'FAIL: a program with LGDT did not end with code FFh', 13, 10, 0
msg_pass      db 'V86TEST: PASS', 13, 10, 0
gdtr          dw 7
              dd 0
pblock        dw 0                    ; our environment
pb_tail       dw gtail, 0
pb_fcb1       dw 5Ch, 0
pb_fcb2       dw 6Ch, 0
gtail         db 3, ' /G', 13
selfname      times 128 db 0
fname         db 'V86TEST.TMP', 0
testmode      db 0
BUFLEN        equ 4096
buf           equ 1000h
buf2          equ 2000h
