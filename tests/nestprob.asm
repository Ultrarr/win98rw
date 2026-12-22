; NESTPROB.COM - what a nested DPMI client does to the interrupts of the
; client that started it (docs/DOSRUN.md, "A program started by a DPMI
; client"). Runs on win98rw and in a Windows 98 DOS box, to compare them.
;
; The outer copy enters protected mode, hooks the timer (INT 8), the
; keyboard (INT 9), IRQ 5 (INT 0Dh), INT 60h and exception 0 there, and
; starts a second copy through INT 31h AX=0300h. That one enters protected
; mode too and goes through the phases below. After each one it prints how
; often the handlers of both copies ran:
;
;   A  the inner copy is in real mode, not a DPMI client yet
;   B  it is a client, in protected mode, without handlers of its own
;   C  it has a timer and a keyboard handler that chain to the vector
;      0204h gave
;   D  the same while it waits in real mode (0301h)
;   E  its timer handler does not chain (it sends the EOI)
;   F  its vectors are set back
;   G  the outer copy, after the inner one has ended
;
; Usage: NESTPROB [/T] [/X | /L] [oi]. o and i, 3 or 1: the outer and the
; inner copy as a 32-bit or a 16-bit client (33). /X: also a divide error in
; the inner copy, which has no handler for it. /L: the inner copy ends with
; its handlers still set. /T: writes to port 0E9h too. The inner copy is
; started with C and its digit.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16
        org     100h

WAIT_TICKS equ 9
NCNT    equ 7                           ; counters, dwords

start:  cld
        mov     si, 81h
        movzx   cx, byte [80h]
        mov     di, bits_o
.arg:   jcxz    .args
        lodsb
        dec     cx
        cmp     al, '1'
        je      .digit
        cmp     al, '3'
        je      .digit
        or      al, 20h
        cmp     al, 't'
        jne     .n1
        mov     byte [testmode], 1
.n1:    cmp     al, 'x'
        jne     .n2
        mov     byte [opt_x], 1
        mov     byte [tail_x], 'X'
.n2:    cmp     al, 'l'
        jne     .n3
        mov     byte [opt_l], 1
        mov     byte [tail_x], 'L'
.n3:    cmp     al, 'c'
        jne     .arg
        mov     byte [inner], 1
        mov     di, bits_o              ; the inner copy's own size
        jmp     .arg
.digit: mov     [di], al
        mov     di, bits_i
        jmp     .arg
.args:  cmp     byte [testmode], 0
        je      .nt
        mov     byte [tail_t], 'T'
.nt:    mov     al, [bits_i]
        mov     [tail_b], al

        push    es                      ; this program's path
        mov     es, [2Ch]
        xor     di, di
.env:   cmp     word [es:di], 0
        je      .env_end
        inc     di
        jmp     .env
.env_end:
        add     di, 4
        mov     si, selfpath
.path:  mov     al, [es:di]
        mov     [si], al
        inc     di
        inc     si
        test    al, al
        jnz     .path
        pop     es
        mov     [rmseg], cs

        mov     ah, 4Ah                 ; 64 KiB for this copy
        mov     bx, 1000h
        int     21h

        cmp     byte [inner], 0
        jne     inner_rm
        mov     si, msg_outer
        call    puts
        mov     al, [bits_o]
        call    putc
        mov     al, [bits_i]
        call    putc
        call    crlf
        ; the outer copy's segment for the inner one: the BIOS data area's
        ; 16 bytes for communication between programs
        push    ds
        push    40h
        pop     ds
        mov     word [0F0h], 4E50h
        mov     [0F2h], cs
        pop     ds
        push    ds                      ; real-mode INT 60h: counts and returns
        xor     ax, ax
        mov     ds, ax
        mov     eax, [60h * 4]
        mov     [cs:old_rm60], eax
        mov     word [60h * 4], rm60
        mov     [60h * 4 + 2], cs
        pop     ds
        call    enter_pm
        jc      no_pm
        jmp     outer_pm

inner_rm:
        push    ds
        push    40h
        pop     ds
        cmp     word [0F0h], 4E50h
        mov     ax, [0F2h]
        pop     ds
        jne     no_outer
        mov     [outer_seg], ax
        mov     gs, ax
        push    0
        pop     fs
        mov     al, 'A'
        mov     cx, wait_here
        call    phase
        call    enter_pm
        jc      no_pm
        jmp     inner_pm

no_pm:  mov     si, msg_nopm
        jmp     bye
no_outer:
        mov     si, msg_noouter
bye:    call    puts
        mov     ax, 4C63h
        int     21h

; switch to protected mode as [bits_o] says; CF: refused
enter_pm:
        mov     ax, 1687h
        int     2Fh
        test    ax, ax
        jnz     .no
        mov     [entry], di
        mov     [entry + 2], es
        mov     bx, si
        mov     ah, 48h
        test    bx, bx
        jz      .sw
        int     21h
        jc      .no
        mov     es, ax
.sw:    xor     ax, ax
        cmp     byte [bits_o], '3'
        jne     .go
        inc     ax
.go:    call    far [entry]
        jc      .no
        mov     [pm_ds], ds
        mov     ax, ds
        mov     es, ax
        mov     [pm_cs], cs
        mov     ax, 0002h               ; FS: address 0
        xor     bx, bx
        int     31h
        jc      .no
        mov     fs, ax
        clc
        ret
.no:    stc
        ret

; ---------------------------------------------------------- the outer copy
outer_pm:
        mov     ax, ds
        mov     gs, ax
        mov     [pm_gs], ax
        call    hook_all
        in      al, 21h                 ; IRQ 5 comes
        and     al, 0DFh
        out     21h, al
        sti
        mov     al, 'o'
        mov     cx, wait_here
        call    phase
        call    show_vecs

        call    clear_rmcs              ; start the inner copy
        mov     ax, [rmseg]
        mov     [rm_ds], ax
        mov     [rm_es], ax
        mov     [execpb + 4], ax
        mov     [execpb + 8], ax
        mov     [execpb + 12], ax
        mov     dword [rm_eax], 4B00h
        mov     dword [rm_edx], selfpath
        mov     dword [rm_ebx], execpb
        mov     ax, 0300h
        mov     bx, 21h
        call    rm_call
        mov     si, msg_exec
        call    puts
        mov     ax, [rm_flags]
        and     ax, 1
        call    hex16
        call    clear_rmcs
        mov     dword [rm_eax], 4D00h
        mov     ax, 0300h
        mov     bx, 21h
        call    rm_call
        mov     ax, [rm_eax]
        call    hex16
        mov     si, msg_exc
        call    puts
        mov     ax, [cnt_exc]
        call    hex16
        call    crlf
        sti
        mov     al, 'G'
        mov     cx, wait_here
        call    phase
        call    show_vecs

        cli
        call    unhook_all
        mov     bl, 60h
        mov     cx, [old_rm60 + 2]
        mov     dx, [old_rm60]
        mov     ax, 0201h
        int     31h
        sti
        mov     si, msg_done
        call    puts
        mov     ax, 4C00h
        int     21h

; ---------------------------------------------------------- the inner copy
inner_pm:
        mov     ax, 0002h
        mov     bx, [outer_seg]
        int     31h
        mov     gs, ax
        mov     [pm_gs], ax
        sti
        call    show_vecs
        mov     al, 'B'
        mov     cx, wait_here
        call    phase

        mov     bl, 8
        mov     si, isrs + 0 * ISR_SIZE
        call    hook
        mov     si, isrs + 1 * ISR_SIZE
        call    hook
        mov     al, 'C'
        mov     cx, wait_here
        call    phase
        mov     al, 'D'
        mov     cx, wait_rm
        call    phase
        mov     byte [nochain], 1
        mov     al, 'E'
        mov     cx, wait_here
        call    phase
        mov     byte [nochain], 0
        cmp     byte [opt_l], 0
        jne     .end
        mov     si, isrs + 0 * ISR_SIZE
        call    unhook
        mov     si, isrs + 1 * ISR_SIZE
        call    unhook
        mov     al, 'F'
        mov     cx, wait_here
        call    phase
        cmp     byte [opt_x], 0
        je      .end
        mov     si, msg_div
        call    puts
        xor     edx, edx
        mov     eax, 1
        xor     ebx, ebx
        db      66h
        div     bx                      ; 3 bytes, the outer copy's handler skips them
        mov     si, msg_divok
        call    puts
.end:   mov     ax, 4C2Ah
        int     21h

; ------------------------------------------------------------- the phases
; AL = its letter, CX = the wait procedure
phase:  push    cx
        call    putc
        mov     si, cnt                 ; both copies' counters now
        mov     di, snap
        call    copy_cnt
        push    ds
        push    gs
        pop     ds
        mov     si, cnt
        call    copy_cnt
        pop     ds
        pop     cx
        mov     dx, 22Ch                ; the Sound Blaster's IRQ 5
        mov     al, 0F2h
        out     dx, al
        int     60h
        call    cx
        mov     si, msg_own
        call    puts
        mov     si, cnt
        mov     di, snap
        call    put_cnt
        cmp     byte [inner], 0
        je      .e
        mov     si, msg_out
        call    puts
        push    ds
        mov     si, cnt
        mov     cx, NCNT
.o:     mov     ax, [gs:si]
        sub     ax, [di]
        call    hex16
        add     si, 4
        add     di, 4
        loop    .o
        pop     ds
.e:     jmp     crlf

copy_cnt:                               ; NCNT dwords DS:SI -> ES:DI
        mov     cx, NCNT
        rep     movsd
        ret
put_cnt:
        mov     cx, NCNT
.l:     mov     ax, [si]
        sub     ax, [di]
        call    hex16
        add     si, 4
        add     di, 4
        loop    .l
        ret

; until the BIOS's tick count and our own unchained ticks have moved by
; WAIT_TICKS, or a time that is long enough without them
wait_here:
        call    now
        mov     dx, ax
        mov     ecx, 60000000
.l:     call    now
        sub     ax, dx
        cmp     ax, WAIT_TICKS
        jae     .e
        dec     ecx
        jnz     .l
        mov     al, '!'                 ; no ticks
        call    putc
.e:     ret
now:    mov     ax, [fs:46Ch]
        add     ax, [unchained]
        ret

wait_rm:
        call    clear_rmcs
        mov     word [rm_ip], rm_wait
        mov     ax, [rmseg]
        mov     [rm_cs], ax
        mov     ax, 0301h
        ; fall through: INT 31h AX with the structure
rm_call:
        push    es
        push    ds
        pop     es
        xor     bh, bh
        xor     cx, cx
        mov     edi, rmcs
        int     31h
        pop     es
        jnc     .ok
        mov     al, '?'
        call    putc
.ok:    ret

rm_wait:                                ; real mode: the same wait
        sti
        push    0
        pop     fs
        mov     dx, [fs:46Ch]
        mov     ecx, 60000000
.l:     mov     ax, [fs:46Ch]
        sub     ax, dx
        cmp     ax, WAIT_TICKS
        jae     .e
        dec     ecx
        jnz     .l
.e:     retf

clear_rmcs:
        mov     di, rmcs
        mov     cx, 50
        xor     al, al
        rep     stosb
        ret

; ---------------------------------------------------------------- vectors
; a handler's record: vector, 16-bit entry, 32-bit entry, the old vector
; as offset dword + selector and as offset word + selector
ISR_SIZE equ 16
hook_all:
        mov     si, isrs
        mov     cx, 4
.l:     push    cx
        call    hook
        pop     cx
        add     si, ISR_SIZE
        loop    .l
        mov     ax, 0202h               ; and exception 0
        mov     bl, 0
        int     31h
        mov     [oldexc], edx
        mov     [oldexc + 4], cx
        mov     cx, [pm_cs]
        movzx   edx, word [excs]
        cmp     byte [bits_o], '3'
        jne     .s
        mov     dx, [excs + 2]
.s:     mov     ax, 0203h
        mov     bl, 0
        int     31h
        ret
unhook_all:
        mov     si, isrs
        mov     cx, 4
.l:     push    cx
        call    unhook
        pop     cx
        add     si, ISR_SIZE
        loop    .l
        mov     ax, 0203h
        mov     bl, 0
        mov     edx, [oldexc]
        mov     cx, [oldexc + 4]
        int     31h
        ret

hook:   mov     bl, [si]                ; SI = the record
        xor     edx, edx
        mov     ax, 0204h
        int     31h
        mov     [si + 6], edx
        mov     [si + 10], cx
        mov     [si + 12], dx
        mov     [si + 14], cx
        mov     cx, [pm_cs]
        movzx   edx, word [si + 2]
        cmp     byte [bits_o], '3'
        jne     .s
        mov     dx, [si + 4]
.s:     mov     ax, 0205h
        int     31h
        ret
unhook: mov     bl, [si]
        mov     edx, [si + 6]
        mov     cx, [si + 10]
        mov     ax, 0205h
        int     31h
        ret

; the vectors 8, 9, 0Dh, 60h and the exception 0 handler, and our CS
show_vecs:
        mov     si, msg_vecs
        call    puts
        mov     ax, cs
        call    hex16
        mov     si, isrs
        mov     cx, 4
.l:     push    cx
        mov     bl, [si]
        xor     edx, edx
        mov     ax, 0204h
        int     31h
        call    put_vec
        add     si, ISR_SIZE
        pop     cx
        loop    .l
        mov     ax, 0202h
        mov     bl, 0
        xor     edx, edx
        int     31h
        call    put_vec
        mov     ax, [outer_seg]         ; may we use the outer copy's selector?
        test    ax, ax
        jz      .e
        shl     ax, 4                   ; the low word of its base
        mov     di, ax
        mov     bx, [gs:pm_cs]
        mov     ax, 0006h
        int     31h
        mov     si, msg_noldt
        jc      .s
        cmp     dx, di
        jne     .s
        mov     si, msg_ldt
.s:     call    puts
.e:     jmp     crlf
put_vec:                                ; CX:DX
        mov     al, ' '
        call    putc
        mov     ax, cx
        call    hexw
        mov     al, ':'
        call    putc
        mov     ax, dx
        jmp     hexw

; --------------------------------------------------------------- handlers
%macro  COUNT 1
        push    ds
        mov     ds, [cs:pm_ds]
        inc     dword [%1]
        pop     ds
%endmacro
%macro  CHAIN 3                         ; name, counter, record number
%1_16:  COUNT   %2
        jmp     far [cs:isrs + %3 * ISR_SIZE + 12]
%1_32:  COUNT   %2
        jmp     dword far [cs:isrs + %3 * ISR_SIZE + 6]
%endmacro

t8_16:  cmp     byte [cs:nochain], 0
        jne     .own
        COUNT   cnt8
        jmp     far [cs:isrs + 12]
.own:   call    own_tick
        iret
t8_32:  cmp     byte [cs:nochain], 0
        jne     .own
        COUNT   cnt8
        jmp     dword far [cs:isrs + 6]
.own:   call    own_tick
        iretd
own_tick:
        COUNT   cnt8
        COUNT   unchained
        push    ax
        mov     al, 20h
        out     20h, al
        pop     ax
        ret

        CHAIN   k9, cnt9, 1

s5_16:  call    sb_irq
        iret
s5_32:  call    sb_irq
        iretd
sb_irq: COUNT   cnt5
        push    ax
        push    dx
        mov     dx, 22Eh                ; the DSP's acknowledge
        in      al, dx
        mov     al, 20h
        out     20h, al
        pop     dx
        pop     ax
        ret

i60_16: COUNT   cnt60
        iret
i60_32: COUNT   cnt60
        iretd

; exception 0: past the inner copy's DIV
ex0_16: COUNT   cnt_exc
        push    bp
        mov     bp, sp
        add     word [bp + 2 + 6], 3
        pop     bp
        retf
ex0_32: COUNT   cnt_exc
        push    ebp
        push    eax
        mov     ebp, esp
        mov     ax, ss
        lar     eax, eax
        test    eax, 400000h
        jnz     .big
        movzx   ebp, bp
.big:   add     dword [ebp + 8 + 12], 3
        pop     eax
        pop     ebp
        retfd

rm60:   inc     dword [cs:cntrm60]
        iret

; ---------------------------------------------------------------- output
hex16:  push    ax
        mov     al, ' '
        call    putc
        pop     ax
hexw:   push    cx
        mov     cx, 4
.l:     rol     ax, 4
        push    ax
        and     al, 0Fh
        cmp     al, 10
        sbb     al, 69h
        das
        call    putc
        pop     ax
        loop    .l
        pop     cx
        ret
crlf:   mov     al, 13
        call    putc
        mov     al, 10
putc:   push    ax
        push    dx
        cmp     byte [testmode], 0
        je      .d
        out     0E9h, al
.d:     mov     dl, al
        mov     ah, 2
        int     21h
        pop     dx
        pop     ax
        ret
puts:   push    ax
.n:     lodsb
        test    al, al
        jz      .e
        call    putc
        jmp     .n
.e:     pop     ax
        ret

msg_outer   db 'NESTPROB ', 0
msg_nopm    db 'NESTPROB: no protected mode', 13, 10, 0
msg_noouter db 'NESTPROB: no outer copy', 13, 10, 0
msg_own     db ' own', 0
msg_out     db ' | outer', 0
msg_vecs    db '  cs, INT 8 9 D 60, exception 0:', 0
msg_ldt     db ' (one LDT)', 0
msg_noldt   db ' (another LDT)', 0
msg_exec    db 'inner copy ended: CF, exit', 0
msg_exc     db ', outer exception handler calls', 0
msg_div     db '  dividing by zero', 13, 10, 0
msg_divok   db '  and on', 13, 10, 0
msg_done    db 'NESTPROB: done', 13, 10, 0

testmode    db 0
inner       db 0
opt_x       db 0
opt_l       db 0
nochain     db 0
bits_o      db '3'
bits_i      db '3'
exec_tail   db 7, ' C'                  ; C3 X/T: size, switches
tail_b      db '3 '
tail_x      db ' '
            db '/'
tail_t      db ' ', 13
execpb      dw 0, exec_tail, 0, exec_fcb, 0, exec_fcb, 0
exec_fcb    times 16 db 0
selfpath    times 128 db 0
rmseg       dw 0
outer_seg   dw 0
pm_ds       dw 0
pm_cs       dw 0
pm_gs       dw 0
entry       dd 0
old_rm60    dd 0
oldexc      dd 0
            dw 0
excs        dw ex0_16, ex0_32

isrs:       dw 8, t8_16, t8_32
            times 5 dw 0
            dw 9, k9_16, k9_32
            times 5 dw 0
            dw 0Dh, s5_16, s5_32
            times 5 dw 0
            dw 60h, i60_16, i60_32
            times 5 dw 0

            align 4
unchained   dd 0
cnt:                                    ; NCNT of them, as printed
cnt8        dd 0
cnt9        dd 0
cnt5        dd 0
cnt60       dd 0
cntrm60     dd 0
cnt_exc     dd 0
            dd 0
snap        times 2 * NCNT dd 0

rmcs:
rm_edi      dd 0
            dd 0, 0, 0
rm_ebx      dd 0
rm_edx      dd 0
rm_ecx      dd 0
rm_eax      dd 0
rm_flags    dw 0
rm_es       dw 0
rm_ds       dw 0
            dw 0, 0
rm_ip       dw 0
rm_cs       dw 0
            dw 0, 0
