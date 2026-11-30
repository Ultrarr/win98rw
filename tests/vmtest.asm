; VMTEST.COM - two DOS VMs at the same time. Creates a second VM through
; INT 2Fh AH=D9h; then both VMs write and read back a file through DOS at
; the same time (DOS calls are serialised between VMs), the new VM runs its
; timer four times faster than the first one (each VM has its own PIT and
; interrupt vectors) and changes into a directory of its own (each VM has
; its own current directory). The new VM reports through 0040:00F0, the
; BIOS inter-application area, which all VMs share.
; Usage: VMTEST [/T]. Exit codes: 1 no VM API, 2 cannot create a VM,
; 3 file I/O in VM 1, 4 the new VM failed (its step in the message),
; 5 the new VM did not finish, 6 timer not per VM, 7 current directory not
; per VM, 8 focus switch refused.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16
        org     100h

COMM    equ     0F0h                    ; in segment 40h
ST_CD   equ     1
ST_DONE equ     2

start:
        cld
        call    parse_args
        mov     si, msg_banner
        call    print

        mov     ax, 0D900h
        int     2Fh
        cmp     al, 0FFh
        jne     .noapi
        cmp     bx, 5739h
        je      .api
.noapi: mov     al, 1
        mov     si, msg_f1
        jmp     fail
.api:   push    es
        mov     ax, 40h
        mov     es, ax
        xor     ax, ax
        mov     di, COMM
        mov     cx, 8
        rep     stosw
        pop     es

        mov     ax, 0D901h
        int     2Fh
        jnc     .made
        mov     al, 2
        mov     si, msg_f2
        jmp     fail
.made:  test    ax, ax
        jz      child
        mov     [child_id], ax

; ------------------------------------------------------------------ VM 1
parent:
        mov     si, msg_made
        call    print
        mov     ax, 3508h
        int     21h
        mov     [old8], bx
        mov     [old8 + 2], es
        mov     dx, p_int8
        mov     ax, 2508h
        int     21h
        call    ticks
        mov     [t0], ax

        mov     bl, ST_CD               ; the new VM is in its directory
        call    wait_status
        jc      .nofinish
        mov     ah, 47h
        xor     dl, dl
        mov     si, cwdbuf
        int     21h
        cmp     byte [cwdbuf], 0
        je      .cwd_ok
        mov     al, 7
        mov     si, msg_f7
        jmp     fail_unhook
.cwd_ok:
        mov     ax, 0D904h              ; show the new VM's screen, then ours
        mov     bx, [child_id]
        int     2Fh
        jc      .nofocus
        mov     ax, 0D904h
        mov     bx, 1
        int     2Fh
        jnc     .focus_ok
.nofocus:
        mov     al, 8
        mov     si, msg_f8
        jmp     fail_unhook
.focus_ok:
        mov     dx, name_p
        mov     bl, 'P'
        call    file_test
        jnc     .pio_ok
        mov     al, 3
        mov     si, msg_f3
        jmp     fail_unhook
.pio_ok:
        mov     si, msg_pio
        call    print

        mov     bl, ST_DONE
        call    wait_status
        jc      .nofinish
.gone:  call    ticks                   ; until the VM has ended
        sub     ax, [t0]
        cmp     ax, 18 * 30
        ja      .nofinish
        mov     ax, 0D903h
        int     2Fh
        cmp     bx, 1
        je      .ended
        hlt
        jmp     .gone
.nofinish:
        mov     al, 5
        mov     si, msg_f5
        jmp     fail_unhook
.ended: call    ticks
        sub     ax, [t0]
        mov     [pdelta], ax
        call    unhook
        mov     si, msg_ended
        call    print

        mov     dx, name_c              ; what the new VM wrote
        mov     bl, 'C'
        call    file_check
        jnc     .cio_ok
        mov     al, 4
        mov     si, msg_f4c
        jmp     fail
.cio_ok:
        push    es
        mov     ax, 40h
        mov     es, ax
        mov     ax, [es:COMM + 2]       ; the new VM's own timer IRQs
        mov     bx, [es:COMM + 4]       ; BIOS ticks meanwhile
        pop     es
        cmp     bx, 20
        jb      .badtimer
        shr     ax, 1
        cmp     ax, bx                  ; at least twice the BIOS rate
        jb      .badtimer
        mov     ax, [pcount]            ; VM 1 kept the normal rate
        test    ax, ax
        jz      .badtimer
        mov     bx, [pdelta]
        add     bx, 2
        cmp     ax, bx
        jbe     .timer_ok
.badtimer:
        mov     al, 6
        mov     si, msg_f6
        jmp     fail
.timer_ok:
        mov     si, msg_timer
        call    print
        mov     ah, 41h
        mov     dx, name_p
        int     21h
        mov     ah, 41h
        mov     dx, name_c
        int     21h
        mov     ah, 3Ah
        mov     dx, name_dir
        int     21h
        mov     si, msg_pass
        call    print
        xor     al, al
        jmp     finish

; BL = status to wait for (or an error from the new VM); CF on timeout
wait_status:
        call    ticks
        mov     [tw], ax
.w:     push    es
        mov     ax, 40h
        mov     es, ax
        mov     al, [es:COMM]
        pop     es
        test    al, 80h
        jnz     .childfail
        cmp     al, bl
        jae     .ok
        call    ticks
        sub     ax, [tw]
        cmp     ax, 18 * 30
        ja      .to
        hlt                             ; lets the other VM run
        jmp     .w
.ok:    clc
        ret
.to:    stc
        ret
.childfail:
        and     al, 7Fh
        add     al, '0'
        mov     [msg_f4n], al
        call    unhook
        mov     al, 4
        mov     si, msg_f4
        jmp     fail

unhook:
        push    ds
        mov     dx, [old8]
        mov     ds, [old8 + 2]
        mov     ax, 2508h
        int     21h
        pop     ds
        ret

fail_unhook:
        push    ax
        push    si
        call    unhook
        pop     si
        pop     ax
        jmp     fail

p_int8: inc     word [cs:pcount]
        jmp     far [cs:old8]

; ---------------------------------------------------------- the new VM
child:
        mov     ax, 0D903h
        int     2Fh
        cmp     ax, 1
        jbe     .bad1
        cmp     bx, 2
        je      .info_ok
.bad1:  mov     al, 1
        jmp     child_fail
.info_ok:
        mov     ax, 3508h
        int     21h
        mov     [old8], bx
        mov     [old8 + 2], es
        mov     dx, c_int8
        mov     ax, 2508h
        int     21h
        cli
        mov     al, 36h                 ; PIT channel 0 at 4x the BIOS rate
        out     43h, al
        xor     al, al
        out     40h, al
        mov     al, 40h
        out     40h, al
        sti
        call    ticks
        mov     [t0], ax

        mov     ah, 39h
        mov     dx, name_dir
        int     21h
        mov     ah, 3Bh
        mov     dx, name_dir
        int     21h
        jnc     .in_dir
        mov     al, 2
        jmp     child_fail
.in_dir:
        mov     al, ST_CD
        call    set_status
        mov     dx, name_cc             ; relative: lands in VMTDIR
        mov     bl, 'C'
        call    file_test
        jnc     .io_ok
        mov     al, 3
        jmp     child_fail
.io_ok:
.spin:  call    ticks                   ; run a while, collecting timer IRQs
        sub     ax, [t0]
        cmp     ax, 40
        jb      .spin
        mov     [pdelta], ax
        cli
        mov     al, 36h
        out     43h, al
        xor     al, al
        out     40h, al
        out     40h, al
        sti
        call    unhook
        push    es
        mov     ax, 40h
        mov     es, ax
        mov     ax, [ccount]
        mov     [es:COMM + 2], ax
        mov     ax, [pdelta]
        mov     [es:COMM + 4], ax
        pop     es
        mov     al, ST_DONE
        call    set_status
        mov     ax, 0D902h              ; end this VM
        int     2Fh
        mov     al, 9
        jmp     child_fail

child_fail:
        or      al, 80h
        call    set_status
        mov     ax, 0D902h
        int     2Fh
.hang:  hlt
        jmp     .hang

set_status:
        push    es
        push    ax
        mov     ax, 40h
        mov     es, ax
        pop     ax
        mov     [es:COMM], al
        pop     es
        ret

c_int8: push    ax
        inc     word [cs:ccount]
        inc     byte [cs:cdiv]
        test    byte [cs:cdiv], 3
        jnz     .own
        pop     ax
        jmp     far [cs:old8]           ; every 4th tick goes to the BIOS
.own:   mov     al, 20h
        out     20h, al
        pop     ax
        iret

; ----------------------------------------------------------- helpers
ticks:
        push    es
        mov     ax, 40h
        mov     es, ax
        mov     ax, [es:6Ch]
        pop     es
        ret

; DX = file name, BL = pattern. Writes 32 records of 512 bytes, then checks
; them. CF on error.
file_test:
        mov     [fname], dx
        mov     [pat], bl
        mov     ah, 3Ch
        xor     cx, cx
        int     21h
        jc      .e
        mov     [fh], ax
        xor     bp, bp
.wr:    call    fill
        mov     ah, 40h
        mov     bx, [fh]
        mov     cx, 512
        mov     dx, buf
        int     21h
        jc      .e
        cmp     ax, 512
        jne     .e
        inc     bp
        cmp     bp, 32
        jb      .wr
        mov     ah, 3Eh
        mov     bx, [fh]
        int     21h
        jc      .e
        mov     dx, [fname]
        mov     bl, [pat]
        jmp     file_check
.e:     stc
        ret

; DX = file name, BL = pattern: checks the 32 records. CF on error.
file_check:
        mov     [pat], bl
        mov     ax, 3D00h
        int     21h
        jc      .e
        mov     [fh], ax
        xor     bp, bp
.rd:    mov     ah, 3Fh
        mov     bx, [fh]
        mov     cx, 512
        mov     dx, buf
        int     21h
        jc      .e
        cmp     ax, 512
        jne     .e
        mov     al, [pat]
        add     ax, bp
        mov     si, buf
        mov     cx, 512
.cmp:   cmp     [si], al
        jne     .e
        inc     si
        loop    .cmp
        inc     bp
        cmp     bp, 32
        jb      .rd
        mov     ah, 3Eh
        mov     bx, [fh]
        int     21h
        clc
        ret
.e:     stc
        ret

fill:
        push    es
        push    ds
        pop     es
        mov     al, [pat]
        add     ax, bp
        mov     di, buf
        mov     cx, 512
        rep     stosb
        pop     es
        ret

%include "common.inc"

msg_banner db 'VMTEST', 13, 10, 0
msg_made   db 'Second VM created, both VMs use DOS now', 13, 10, 0
msg_pio    db 'VM 1 file written and read back', 13, 10, 0
msg_ended  db 'Second VM finished and ended', 13, 10, 0
msg_timer  db 'Each VM has its own timer rate and current directory', 13, 10, 0
msg_pass   db 'VMTEST: PASS', 13, 10, 0
msg_f1     db 'VMTEST: FAIL (no VM API)', 13, 10, 0
msg_f2     db 'VMTEST: FAIL (cannot create a VM)', 13, 10, 0
msg_f3     db 'VMTEST: FAIL (file I/O in VM 1)', 13, 10, 0
msg_f4     db 'VMTEST: FAIL (second VM, step '
msg_f4n    db '?)', 13, 10, 0
msg_f4c    db 'VMTEST: FAIL (file of the second VM)', 13, 10, 0
msg_f5     db 'VMTEST: FAIL (second VM did not finish)', 13, 10, 0
msg_f6     db 'VMTEST: FAIL (timer not per VM)', 13, 10, 0
msg_f7     db 'VMTEST: FAIL (current directory not per VM)', 13, 10, 0
msg_f8     db 'VMTEST: FAIL (focus switch)', 13, 10, 0
name_p     db 'PARENT.TMP', 0
name_c     db 'VMTDIR\CHILD.TMP', 0
name_cc    db 'CHILD.TMP', 0
name_dir   db 'VMTDIR', 0

align 2
old8     dd 0
child_id dw 0
pcount   dw 0
ccount   dw 0
cdiv     db 0
         db 0
t0       dw 0
tw       dw 0
pdelta   dw 0
fname    dw 0
fh       dw 0
pat      db 0
cwdbuf      times 64 db 0
buf      times 512 db 0
