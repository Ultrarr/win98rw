; HDTEST.COM - checks that the hard disk still works from VM 1 once the
; win98rw kernel runs: BIOS disk calls (INT 13h) for the first hard disk
; and the boot floppy, and DOS file I/O on C:.
;   - INT 13h AH=08h on 80h reports a hard disk,
;   - INT 13h AH=02h (CHS) reads the MBR of 80h (55AAh at the end),
;   - INT 13h AH=41h/42h (LBA) read the MBR again, if the BIOS has them,
;   - INT 13h AH=02h reads the boot sector of the floppy (drive 0),
;   - DOS reads C:\HDTEST.TXT (made by scripts/mkimages.sh), writes
;     C:\HDTEST.OUT, reads it back and deletes it.
; Usage: HDTEST [/T]   /T: also log to the QEMU debug console and power
;                      QEMU off on failure.
; Exit codes: 0 pass, 1 no hard disk, 2 CHS read failed, 3 LBA read failed,
; 4 floppy read failed, 5 C:\HDTEST.TXT, 6 C:\HDTEST.OUT.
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

        ; ---- the BIOS knows a hard disk ----
        mov     ah, 08h
        mov     dl, 80h
        xor     di, di
        mov     es, di
        int     13h
        push    cs
        pop     es
        jc      .nohd
        test    dl, dl
        jnz     .hdok
.nohd:  mov     si, msg_nohd
        mov     al, 1
        jmp     fail_ah
.hdok:

        ; ---- CHS read of the MBR ----
        mov     cx, 3
.chs:   push    cx
        call    clear_buf
        mov     ax, 0201h
        mov     bx, buf
        mov     cx, 1
        mov     dx, 80h
        int     13h
        pop     cx
        jnc     .chsok
        call    reset_hd
        loop    .chs
        mov     si, msg_chs
        mov     al, 2
        jmp     fail_ah
.chsok: cmp     word [buf + 510], 0AA55h
        je      .chsgood
        mov     si, msg_chssig
        mov     al, 2
        jmp     fail
.chsgood:
        mov     si, msg_chsok
        call    print

        ; ---- LBA read (INT 13h extensions), when the BIOS has them ----
        mov     ah, 41h
        mov     bx, 55AAh
        mov     dl, 80h
        int     13h
        jc      .nolba
        cmp     bx, 0AA55h
        jne     .nolba
        test    cl, 1
        jz      .nolba
        call    clear_buf
        mov     word [dap + 6], cs
        mov     ah, 42h
        mov     dl, 80h
        mov     si, dap
        int     13h
        jnc     .lbaok
        mov     si, msg_lba
        mov     al, 3
        jmp     fail_ah
.lbaok: cmp     word [buf + 510], 0AA55h
        je      .lbagood
        mov     si, msg_lbasig
        mov     al, 3
        jmp     fail
.lbagood:
        mov     si, msg_lbaok
        call    print
        jmp     .floppy
.nolba: mov     si, msg_nolba
        call    print

        ; ---- the floppy still works next to the hard disk ----
        ; (floppy DMA must not cross a 64 KiB boundary: use the half of
        ; the 1 KiB buffer that does not)
.floppy:
        mov     ax, cs
        shl     ax, 4
        add     ax, buf
        add     ax, 512
        jnc     .flbuf
        mov     word [flbuf], buf + 512
.flbuf: mov     cx, 3
.fl:    push    cx
        call    clear_buf
        mov     ax, 0201h
        mov     bx, [flbuf]
        mov     cx, 1
        xor     dx, dx
        int     13h
        pop     cx
        jnc     .flok
        push    ax
        xor     ax, ax
        xor     dx, dx
        int     13h
        pop     ax
        loop    .fl
        mov     si, msg_fl
        mov     al, 4
        jmp     fail_ah
.flok:  mov     bx, [flbuf]
        cmp     word [bx + 510], 0AA55h
        je      .flgood
        mov     si, msg_flsig
        mov     al, 4
        jmp     fail
.flgood:
        mov     si, msg_flok
        call    print

        ; ---- DOS: read C:\HDTEST.TXT ----
        mov     ax, 3D00h
        mov     dx, name_txt
        int     21h
        jnc     .opened
        mov     si, msg_txtopen
        mov     al, 5
        jmp     fail_ax
.opened:
        mov     bx, ax
        call    clear_buf
        mov     ah, 3Fh
        mov     cx, 512
        mov     dx, buf
        int     21h
        pushf
        push    ax
        mov     ah, 3Eh
        int     21h
        pop     cx
        popf
        jc      .txtbad
        cmp     cx, expect_len
        jne     .txtbad
        mov     si, buf
        mov     di, expect
        repe    cmpsb
        je      .txtok
.txtbad:
        mov     si, msg_txtbad
        mov     al, 5
        jmp     fail
.txtok: mov     si, msg_txtok
        call    print

        ; ---- DOS: write C:\HDTEST.OUT, read it back, delete it ----
        mov     ah, 3Ch
        xor     cx, cx
        mov     dx, name_out
        int     21h
        jc      .outbad
        mov     bx, ax
        mov     ah, 40h
        mov     cx, pattern_len
        mov     dx, pattern
        int     21h
        jc      .outbad
        cmp     ax, pattern_len
        jne     .outbad
        mov     ah, 3Eh
        int     21h
        jc      .outbad
        ; flush DOS buffers, so the read below comes from the disk
        mov     ah, 0Dh
        int     21h
        mov     ax, 3D00h
        mov     dx, name_out
        int     21h
        jc      .outbad
        mov     bx, ax
        call    clear_buf
        mov     ah, 3Fh
        mov     cx, 512
        mov     dx, buf
        int     21h
        pushf
        push    ax
        mov     ah, 3Eh
        int     21h
        pop     cx
        popf
        jc      .outbad
        cmp     cx, pattern_len
        jne     .outbad
        mov     si, buf
        mov     di, pattern
        repe    cmpsb
        jne     .outbad
        mov     ah, 41h
        mov     dx, name_out
        int     21h
        jc      .outbad
        mov     si, msg_outok
        call    print

        mov     si, msg_pass
        call    print
        xor     al, al
        jmp     finish
.outbad:
        mov     si, msg_outbad
        mov     al, 6
        jmp     fail

; reset the hard disk controller after a failed read
reset_hd:
        push    ax
        push    dx
        xor     ax, ax
        mov     dx, 80h
        int     13h
        pop     dx
        pop     ax
        ret

clear_buf:
        push    cx
        push    di
        push    ax
        mov     di, buf
        mov     cx, 512
        xor     ax, ax
        rep     stosw
        pop     ax
        pop     di
        pop     cx
        ret

; fail with message SI, the BIOS status in AH and exit code AL
fail_ah:
        push    ax
        call    print
        mov     si, msg_status
        call    print
        pop     ax
        push    ax
        mov     al, ah
        call    print_hex8
        mov     si, msg_nl
        call    print
        pop     ax
        jmp     finish

; fail with message SI and the DOS error in AL (exit code 5)
fail_ax:
        push    ax
        call    print
        mov     si, msg_status
        call    print
        pop     ax
        push    ax
        call    print_hex8
        mov     si, msg_nl
        call    print
        pop     ax
        mov     al, 5
        jmp     finish

; AL -> two hex digits
print_hex8:
        push    ax
        push    si
        mov     ah, al
        shr     al, 4
        call    .digit
        mov     [hexbuf], al
        mov     al, ah
        and     al, 0Fh
        call    .digit
        mov     [hexbuf + 1], al
        mov     si, hexbuf
        call    print
        pop     si
        pop     ax
        ret
.digit: add     al, '0'
        cmp     al, '9'
        jbe     .d
        add     al, 7
.d:     ret

%include "common.inc"

dap:        db 16, 0
            dw 1
            dw buf, 0
            dq 0
name_txt    db 'C:\HDTEST.TXT', 0
name_out    db 'C:\HDTEST.OUT', 0
expect      db 'win98rw hard disk test', 13, 10
expect_len  equ $ - expect
pattern     db 'written from VM 1 through DOS and INT 13h', 13, 10
pattern_len equ $ - pattern
hexbuf      db '??', 0
flbuf       dw buf

msg_banner  db 'HDTEST: hard disk from VM 1', 13, 10, 0
msg_nohd    db 'HDTEST: FAIL no hard disk (INT 13h AH=08h)', 0
msg_chs     db 'HDTEST: FAIL CHS read of the MBR', 0
msg_chssig  db 'HDTEST: FAIL CHS read: no 55AAh', 13, 10, 0
msg_chsok   db 'HDTEST: CHS read of the MBR ok', 13, 10, 0
msg_lba     db 'HDTEST: FAIL LBA read of the MBR', 0
msg_lbasig  db 'HDTEST: FAIL LBA read: no 55AAh', 13, 10, 0
msg_lbaok   db 'HDTEST: LBA read of the MBR ok', 13, 10, 0
msg_nolba   db 'HDTEST: no INT 13h extensions', 13, 10, 0
msg_fl      db 'HDTEST: FAIL floppy read', 0
msg_flsig   db 'HDTEST: FAIL floppy read: no 55AAh', 13, 10, 0
msg_flok    db 'HDTEST: floppy read ok', 13, 10, 0
msg_txtopen db 'HDTEST: FAIL open C:\HDTEST.TXT', 0
msg_txtbad  db 'HDTEST: FAIL read C:\HDTEST.TXT', 13, 10, 0
msg_txtok   db 'HDTEST: C:\HDTEST.TXT read ok', 13, 10, 0
msg_outbad  db 'HDTEST: FAIL write/read back C:\HDTEST.OUT', 13, 10, 0
msg_outok   db 'HDTEST: C:\HDTEST.OUT written and read back', 13, 10, 0
msg_status  db ', status ', 0
msg_nl      db 13, 10, 0
msg_pass    db 'HDTEST: PASS', 13, 10, 0

buf:
