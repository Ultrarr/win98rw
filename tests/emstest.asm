; EMSTEST.COM - expanded memory (LIM EMS 4.0, INT 67h) and upper memory
; blocks of the win98rw kernel (kernel/ems.c): the EMMXXXX0 driver both
; ways programs find it, allocate/map/save/restore, the whole and partial
; page maps, map several, reallocate, names, move and exchange, then an
; upper memory block through DOS (INT 21h AX=5801h/5803h), and a second VM
; (INT 2Fh AX=D901h) that must see its own EMS (no handles of ours, its own
; mapping of the page frame) and its own copy of upper memory.
; Usage: EMSTEST [/T]. Exit code = number of the failed check, 0 = pass.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16
        org     100h

COMM    equ     0F0h                    ; 0040:00F0, shared by all VMs
MAGIC   equ     0E5A5h

%macro CHECK 2          ; condition-code-to-fail, check number (AL kept if it passes)
        j%-1    %%ok
        mov     al, %2
        mov     si, msg_f%2
        jmp     fail
%%ok:
%endmacro

%macro EMS 1
        mov     ah, %1
        int     67h
%endmacro

start:
        cld
        call    parse_args
        mov     si, msg_banner
        call    print
        mov     sp, stack_top
        mov     bx, (stack_top - $$ + 100h + 15) >> 4   ; give DOS back the rest
        mov     ah, 4Ah
        int     21h

        ; 1: the driver: "EMMXXXX0" at INT 67h's segment, and as a device
        push    es
        mov     ax, 3567h
        int     21h
        mov     di, 0Ah
        mov     si, emm_name
        mov     cx, 8
        repe    cmpsb
        pop     es
        CHECK   ne, 1
        mov     ax, 3D00h
        mov     dx, emm_name
        int     21h
        CHECK   c, 1
        mov     bx, ax
        mov     ax, 4400h
        int     21h
        pushf
        push    dx
        mov     ah, 3Eh
        int     21h
        pop     dx
        popf
        CHECK   c, 1
        test    dl, 80h
        CHECK   z, 1

        EMS     40h                     ; 2: status, version, page frame
        test    ah, ah
        CHECK   nz, 2
        EMS     46h
        cmp     ax, 0040h               ; AH = 0, AL = 4.0
        CHECK   ne, 2
        EMS     41h
        test    ah, ah
        CHECK   nz, 2
        test    bx, bx
        CHECK   z, 2
        mov     [frame], bx

        EMS     42h                     ; 3: at least 1 MiB free
        test    ah, ah
        CHECK   nz, 3
        mov     [free0], bx
        cmp     bx, 64
        CHECK   b, 3
        cmp     dx, bx
        CHECK   b, 3

        mov     bx, 8                   ; 4: allocate 8 pages
        EMS     43h
        test    ah, ah
        CHECK   nz, 4
        mov     [hnd], dx
        EMS     42h
        mov     ax, [free0]
        sub     ax, 8
        cmp     bx, ax
        CHECK   ne, 4
        EMS     4Bh
        cmp     bx, 2                   ; the system handle and ours
        CHECK   ne, 4
        xor     bx, bx                  ; 0 pages: refused by 43h
        EMS     43h
        cmp     ah, 89h
        CHECK   ne, 4

        ; 5: every page gets its number through the page frame, 4 at a time
        xor     bp, bp
.wr:    mov     ax, 4400h
        mov     bx, bp
        and     ax, 0FF00h
        mov     cx, bp
        and     cl, 3
        mov     al, cl
        mov     dx, [hnd]
        int     67h
        test    ah, ah
        CHECK   nz, 5
        mov     ax, bp
        and     al, 3
        call    page_fill
        inc     bp
        cmp     bp, 8
        jb      .wr
        xor     bp, bp                  ; read them back the same way
.rd:    mov     bx, bp
        mov     ax, bp
        and     al, 3
        mov     ah, 44h
        mov     dx, [hnd]
        int     67h
        call    page_check
        CHECK   c, 5
        inc     bp
        cmp     bp, 8
        jb      .rd
        mov     ax, 4400h               ; bad logical and physical pages
        mov     bx, 8
        mov     dx, [hnd]
        int     67h
        cmp     ah, 8Ah
        CHECK   ne, 5
        mov     ax, 4404h
        xor     bx, bx
        mov     dx, [hnd]
        int     67h
        cmp     ah, 8Bh
        CHECK   ne, 5

        ; 6: map several by segment (5001h), save/restore (47h/48h)
        mov     ax, [frame]
        mov     cx, 4
        mov     di, pairs
        mov     bx, 4
.pr:    mov     [di], bx
        mov     [di + 2], ax
        add     ax, 400h
        inc     bx
        add     di, 4
        loop    .pr
        mov     ax, 5001h
        mov     cx, 4
        mov     si, pairs
        mov     dx, [hnd]
        int     67h
        test    ah, ah
        CHECK   nz, 6
        mov     bp, 4
.r6:    mov     ax, bp
        and     al, 3
        call    page_check
        CHECK   c, 6
        inc     bp
        cmp     bp, 8
        jb      .r6
        mov     dx, [hnd]
        EMS     47h
        test    ah, ah
        CHECK   nz, 6
        mov     dx, [hnd]
        EMS     47h
        cmp     ah, 8Dh                 ; saved already
        CHECK   ne, 6
        mov     ax, 4400h               ; page 0 at physical page 0
        xor     bx, bx
        mov     dx, [hnd]
        int     67h
        mov     dx, [hnd]
        EMS     48h
        test    ah, ah
        CHECK   nz, 6
        mov     bp, 4                   ; page 4 is back
        xor     al, al
        call    page_check
        CHECK   c, 6
        mov     dx, [hnd]
        EMS     48h
        cmp     ah, 8Eh
        CHECK   ne, 6

        ; 7: the whole map (4Eh), the partial map (4Fh)
        mov     ax, 4E03h
        int     67h
        cmp     ax, mapbuf_len          ; AH = 0, AL = the size, small enough
        CHECK   a, 7
        mov     ax, 4E00h
        mov     di, mapbuf
        int     67h
        test    ah, ah
        CHECK   nz, 7
        mov     ax, 4401h               ; page 2 at physical page 1
        mov     bx, 2
        mov     dx, [hnd]
        int     67h
        mov     ax, 4E01h
        mov     si, mapbuf
        int     67h
        test    ah, ah
        CHECK   nz, 7
        mov     bp, 5
        mov     al, 1
        call    page_check
        CHECK   c, 7
        mov     ax, [frame]             ; partial: physical page 1 only
        add     ax, 400h
        mov     word [plist], 1
        mov     [plist + 2], ax
        mov     ax, 4F00h
        mov     si, plist
        mov     di, mapbuf
        int     67h
        test    ah, ah
        CHECK   nz, 7
        mov     ax, 4401h
        mov     bx, 3
        mov     dx, [hnd]
        int     67h
        mov     ax, 4F01h
        mov     si, mapbuf
        int     67h
        test    ah, ah
        CHECK   nz, 7
        mov     bp, 5
        mov     al, 1
        call    page_check
        CHECK   c, 7

        ; 8: reallocate to 12 pages and back to 8, 4Ch says so
        mov     bx, 12
        mov     dx, [hnd]
        EMS     51h
        test    ah, ah
        CHECK   nz, 8
        mov     dx, [hnd]
        EMS     4Ch
        cmp     bx, 12
        CHECK   ne, 8
        mov     bx, 8
        mov     dx, [hnd]
        EMS     51h
        test    ah, ah
        CHECK   nz, 8
        mov     bp, 7                   ; the old pages keep their data
        mov     ax, 4403h
        mov     bx, bp
        mov     dx, [hnd]
        int     67h
        mov     al, 3
        call    page_check
        CHECK   c, 8

        ; 9: a name, found again by 5401h
        mov     ax, 5301h
        mov     si, hname
        mov     dx, [hnd]
        int     67h
        test    ah, ah
        CHECK   nz, 9
        mov     ax, 5401h
        mov     si, hname
        int     67h
        test    ah, ah
        CHECK   nz, 9
        cmp     dx, [hnd]
        CHECK   ne, 9

        ; 10: move 6000 bytes from here to page 1 offset 3000h (across
        ; pages), back to buf2, compare; then exchange
        mov     di, buf
        mov     cx, 6000
        mov     al, 7
.f10:   stosb
        add     al, 13
        loop    .f10
        mov     word [mv_len], 6000
        mov     word [mv_len + 2], 0
        mov     byte [mv_stype], 0
        mov     word [mv_soff], buf
        mov     [mv_sseg], cs
        mov     byte [mv_dtype], 1
        mov     ax, [hnd]
        mov     [mv_dhnd], ax
        mov     word [mv_doff], 3000h
        mov     word [mv_dpage], 1
        mov     ax, 5700h
        mov     si, mv
        int     67h
        test    ah, ah
        CHECK   nz, 10
        call    mv_swap
        mov     word [mv_doff], buf2
        mov     ax, 5700h
        mov     si, mv
        int     67h
        test    ah, ah
        CHECK   nz, 10
        mov     si, buf
        mov     di, buf2
        mov     cx, 6000
        repe    cmpsb
        CHECK   ne, 10
        mov     ax, 5701h               ; exchange: buf2 <-> EMS
        mov     si, mv
        int     67h
        test    ah, ah
        CHECK   nz, 10
        mov     word [mv_len], 16       ; overlapping exchange is refused
        mov     ax, [hnd]
        mov     [mv_dhnd], ax
        mov     byte [mv_stype], 1
        mov     [mv_shnd], ax
        mov     word [mv_soff], 3000h
        mov     word [mv_sseg], 1
        mov     byte [mv_dtype], 1
        mov     word [mv_doff], 3008h
        mov     word [mv_dpage], 1
        mov     ax, 5701h
        mov     si, mv
        int     67h
        cmp     ah, 97h
        CHECK   ne, 10

        ; 11: the mappable pages
        mov     ax, 5801h
        int     67h
        test    ah, ah
        CHECK   nz, 11
        cmp     cx, 4
        CHECK   ne, 11
        mov     ax, 5800h
        mov     di, mapbuf
        int     67h
        mov     ax, [frame]
        cmp     [mapbuf], ax
        CHECK   ne, 11
        EMS     0DEh                    ; no VCPI
        cmp     ah, 84h
        CHECK   ne, 11

        ; 12: an upper memory block through DOS
        mov     ax, 5800h
        int     21h
        mov     [strat], ax
        mov     ax, 5802h
        int     21h
        mov     [link], al
        mov     ax, 5803h
        mov     bx, 1
        int     21h
        CHECK   c, 12
        mov     ax, 5801h
        mov     bx, 40h                 ; first fit, upper memory only
        int     21h
        mov     ah, 48h
        mov     bx, 100h                ; 4 KiB
        int     21h
        pushf
        push    ax
        mov     ax, 5801h
        mov     bx, [strat]
        int     21h
        mov     ax, 5803h
        movzx   bx, byte [link]
        int     21h
        pop     ax
        popf
        mov     [umb], ax
        CHECK   c, 12
        mov     ax, [umb]
        cmp     ax, 0A000h
        CHECK   b, 12
        push    es
        mov     es, ax
        xor     di, di
        mov     ax, MAGIC
        mov     cx, 800h
        rep     stosw
        pop     es

        ; 13: a second VM sees its own EMS and upper memory
        mov     ax, 0D903h
        int     2Fh
        mov     [nvms], bx
        mov     ax, 4400h               ; ours: page 0 at physical page 0
        xor     bx, bx
        mov     dx, [hnd]
        int     67h
        push    es
        mov     ax, 40h
        mov     es, ax
        mov     byte [es:COMM], 0
        pop     es
        mov     ax, 0D901h
        int     2Fh
        jc      .nofork
        test    ax, ax                  ; 0 in the new VM
        jz      child
.nofork:
        CHECK   c, 13
        push    es
        mov     ax, 40h
        mov     es, ax
        mov     cx, 18 * 20
.wait:  mov     al, [es:COMM]
        test    al, al
        jnz     .got
        mov     ax, 0D905h
        int     2Fh
        hlt
        loop    .wait
.got:   pop     es
        cmp     al, 1
        mov     si, msg_f13
        je      .child_ok
        mov     [msg_child + 20], al
        add     byte [msg_child + 20], '0' - 80h
        mov     si, msg_child
        mov     al, 13
        jmp     fail
.child_ok:
        mov     bp, 0                   ; our page 0 and our UMB are as they were
        xor     al, al
        call    page_check
        CHECK   c, 13
        push    es
        mov     es, [umb]
        xor     di, di
        mov     ax, MAGIC
        mov     cx, 800h
        repe    scasw
        pop     es
        CHECK   ne, 13
        mov     di, 18 * 20             ; until the VM has ended (D903h returns CX)
.gone:  mov     ax, 0D903h
        int     2Fh
        cmp     bx, [nvms]
        jbe     .ended
        hlt
        dec     di
        jnz     .gone
.ended:

        ; 14: free all: memory back, the UMB too
        push    es
        mov     es, [umb]
        mov     ah, 49h
        int     21h
        pop     es
        CHECK   c, 14
        EMS     42h
        add     bx, 8
        mov     [free0], bx
        mov     dx, [hnd]
        EMS     45h
        test    ah, ah
        CHECK   nz, 14
        mov     dx, [hnd]
        EMS     45h
        cmp     ah, 83h
        CHECK   ne, 14
        EMS     42h                     ; our 8 pages are free again
        cmp     bx, [free0]
        CHECK   b, 14

        mov     si, msg_pass
        call    print
        xor     al, al
        jmp     finish

; ------------------------------------------------------- the second VM
; Reports at 0040:00F0: 1 = all well, 80h + n = check n failed.
child:
        mov     bl, 1
        EMS     4Bh                     ; only the system handle
        cmp     bx, 1
        jne     .f
        mov     bl, 2                   ; the UMB is a copy of ours
        push    es
        mov     es, [umb]
        xor     di, di
        mov     ax, MAGIC
        mov     cx, 800h
        repe    scasw
        pop     es
        jne     .f
        push    es                      ; ... that we may change
        mov     es, [umb]
        xor     di, di
        xor     ax, ax
        mov     cx, 800h
        rep     stosw
        pop     es
        mov     bl, 3                   ; a page of our own at physical page 0
        push    bx
        mov     bx, 1
        EMS     43h
        mov     [hnd], dx
        pop     bx
        test    ah, ah
        jnz     .f
        mov     ax, 4400h
        push    bx
        xor     bx, bx
        int     67h
        pop     bx
        test    ah, ah
        jnz     .f
        push    es
        mov     es, [frame]
        xor     di, di
        mov     ax, 0C1C1h
        mov     cx, 2000h
        rep     stosw
        pop     es
        mov     dx, [hnd]
        EMS     45h
        mov     al, 1
        jmp     .rep
.f:     mov     al, bl
        or      al, 80h
.rep:   push    es
        push    ax
        mov     ax, 40h
        mov     es, ax
        pop     ax
        mov     [es:COMM], al
        pop     es
        mov     ax, 0D902h              ; end this VM
        int     2Fh
.hang:  hlt
        jmp     .hang

; ------------------------------------------------------- helpers
; BP = logical page, AL = physical page: fill it with words (BP << 8 | i)
page_fill:
        push    es
        movzx   ax, al
        shl     ax, 10
        add     ax, [frame]
        mov     es, ax
        xor     di, di
        mov     cx, 2000h
        mov     ax, bp
        xchg    al, ah
.l:     stosw
        inc     al
        loop    .l
        pop     es
        ret

; BP = logical page, AL = physical page: CF if it does not hold page BP
page_check:
        push    es
        movzx   ax, al
        shl     ax, 10
        add     ax, [frame]
        mov     es, ax
        xor     di, di
        mov     cx, 2000h
        mov     ax, bp
        xchg    al, ah
.l:     cmp     [es:di], ax
        jne     .bad
        add     di, 2
        inc     al
        loop    .l
        pop     es
        clc
        ret
.bad:   pop     es
        stc
        ret

; the move's source and destination change places
mv_swap:
        mov     si, mv + 4
        mov     di, mv + 11
        mov     cx, 7
.l:     mov     al, [si]
        xchg    al, [di]
        mov     [si], al
        inc     si
        inc     di
        loop    .l
        mov     [mv_dseg], cs           ; the destination is conventional
        ret

%include "common.inc"

msg_banner db 'EMSTEST', 13, 10, 0
msg_f1     db 'FAIL 1: no EMMXXXX0 driver', 13, 10, 0
msg_f2     db 'FAIL 2: status, version or page frame', 13, 10, 0
msg_f3     db 'FAIL 3: less than 1 MiB of EMS free', 13, 10, 0
msg_f4     db 'FAIL 4: allocation', 13, 10, 0
msg_f5     db 'FAIL 5: mapping pages', 13, 10, 0
msg_f6     db 'FAIL 6: map several, save or restore', 13, 10, 0
msg_f7     db 'FAIL 7: the whole or the partial page map', 13, 10, 0
msg_f8     db 'FAIL 8: reallocation', 13, 10, 0
msg_f9     db 'FAIL 9: handle names', 13, 10, 0
msg_f10    db 'FAIL 10: move or exchange', 13, 10, 0
msg_f11    db 'FAIL 11: mappable pages or VCPI', 13, 10, 0
msg_f12    db 'FAIL 12: no upper memory block from DOS', 13, 10, 0
msg_f13    db 'FAIL 13: the second VM saw our EMS or UMB', 13, 10, 0
msg_child  db 'FAIL 13: child step ?', 13, 10, 0
msg_f14    db 'FAIL 14: freeing', 13, 10, 0
msg_pass   db 'EMSTEST: PASS (EMS and upper memory per VM)', 13, 10, 0
emm_name   db 'EMMXXXX0', 0
hname      db 'EMSTEST', 0
           align 2
frame      dw 0
free0      dw 0
hnd        dw 0
umb        dw 0
strat      dw 0
link       db 0
           align 2
nvms       dw 0
           align 2
pairs      times 8 dw 0
plist      times 8 dw 0
mv:
mv_len     dd 0
mv_stype   db 0
mv_shnd    dw 0
mv_soff    dw 0
mv_sseg    dw 0
mv_dtype   db 0
mv_dhnd    dw 0
mv_doff    dw 0
mv_dpage   dw 0
mv_dseg    equ mv_dpage
mapbuf_len equ 64
mapbuf     times mapbuf_len db 0
           align 16
buf        times 6000 db 0
buf2       times 6000 db 0
           times 512 db 0
stack_top:
