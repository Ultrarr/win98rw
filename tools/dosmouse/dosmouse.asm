; DOSMOUSE.COM - a mouse driver (INT 33h) for DOS programs that have the
; whole machine: the full-screen DOS session that runs a program instead
; of the desktop (docs/VCPI.md), as MOUSE.COM does in the MS-DOS mode of
; Windows 98. It works in pure real mode on top of the BIOS pointing
; device services (INT 15h C2xxh), so it keeps working while a VCPI
; program (a V86 monitor of its own, like Origin's JEMM) owns the
; interrupts and the kernel sees none of them.
;
; DOS windows do not need it: there the kernel's INT 33h (kernel/vmouse.c)
; is already in place, and DOSMOUSE refuses to load over it, or over any
; other mouse driver.
;
; Usage: DOSMOUSE     load (stays resident, about 1.5 KiB; LH puts it in
;                     upper memory)
;        DOSMOUSE /U  unload, if no program hooked INT 10h or 33h after it
; Exit codes: 0 done, 1 a mouse driver is already there, 2 no PS/2 mouse
;             (the BIOS said no), 3 cannot unload, 4 not loaded.
;
; The interface is the Microsoft mouse driver's, as documented for
; programmers: functions 00h-08h, 0Ah-10h, 13h-17h, 1Ah, 1Bh, 1Dh-21h,
; 24h, 26h, 2Ah (the same set as the kernel's driver, without the wheel).
; Coordinates are virtual-screen ones (640 wide; 8 per text column in
; 80-column modes). The text cursor is the documented software cursor
; (cell AND screen mask XOR cursor mask); graphics modes get positions and
; events but no drawn cursor (games draw their own).
;
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16
        org     100h

start:  jmp     near init

        align   2
sig     db      'W98MOUSE'              ; DOSMOUSE /U finds itself by this
old33   dd      0
old10   dd      0
in_h    db      0                       ; the program's handler is running
busy    db      0                       ; a packet is being handled
jt      dw      0                       ; INT 33h: the function's address

; ---- the state (functions 15h-17h save and restore all of it) ----
        align   2
st:
s_x     dw      0
s_y     dw      0
s_rx    dw      8                       ; mickeys per 8 coordinates
s_ry    dw      16
s_fx    dw      0                       ; remainders of that division
s_fy    dw      0
s_minx  dw      0
s_maxx  dw      0
s_miny  dw      0
s_maxy  dw      0
s_mx    dw      0                       ; motion counters (function 0Bh)
s_my    dw      0
s_rawx  dw      0                       ; for the handler's SI, DI
s_rawy  dw      0
s_pn    dw      0, 0, 0                 ; presses: count, last x, last y
s_px    dw      0, 0, 0
s_py    dw      0, 0, 0
s_rn    dw      0, 0, 0                 ; releases
s_rlx   dw      0, 0, 0
s_rly   dw      0, 0, 0
s_hmask dw      0                       ; the program's event handler
s_hoff  dw      0
s_hseg  dw      0
s_ev    dw      0                       ; events waiting for it
s_smask dw      77FFh
s_cmask dw      7700h
s_thr   dw      64                      ; double speed threshold
s_sens  dw      50, 50, 50
s_page  dw      0
s_cell  dw      0                       ; where the text cursor is drawn
s_csav  dw      0
s_cdrw  dw      0
s_btn   db      0
s_shown db      -1                      ; 0 shown, below 0 hidden
s_drawn db      0
s_rset  db      0                       ; 1 x range set, 2 y range set
ST_LEN  equ     $ - st

; ------------------------------------------------------------ helpers
; all with DS = CS

; AL = the BIOS video mode; ZF set if it is a text mode
text_mode:
        push    es
        push    0
        pop     es
        mov     al, [es:449h]
        pop     es
        and     al, 7Fh
        cmp     al, 7
        je      .yes
        cmp     al, 3
        ja      .no
.yes:   cmp     al, al
        ret
.no:    or      al, al                  ; mode > 3 is not zero: ZF clear
        ret

; CX = columns (40..132), BX = virtual coordinates per column
cols_cell:
        push    es
        push    0
        pop     es
        movzx   cx, byte [es:44Ah]
        pop     es
        cmp     cx, 40
        jb      .d
        cmp     cx, 132
        jbe     .ok
.d:     mov     cx, 80
.ok:    mov     bx, 8
        cmp     cx, 80
        ja      .r
        push    ax
        push    dx
        mov     ax, 640
        xor     dx, dx
        div     cx
        mov     bx, ax
        pop     dx
        pop     ax
.r:     ret

; AX = virtual width, DX = height of the current mode
vsize:
        push    bx
        push    cx
        call    text_mode
        jne     .gfx
        call    cols_cell
        mov     ax, cx
        mul     bx                      ; width = columns * cell
        push    ax
        push    es
        push    0
        pop     es
        movzx   dx, byte [es:484h]
        pop     es
        inc     dx
        cmp     dx, 12
        jb      .r25
        cmp     dx, 60
        jbe     .rows
.r25:   mov     dx, 25
.rows:  shl     dx, 3
        pop     ax
        jmp     .done
.gfx:   mov     dx, 350
        cmp     al, 0Fh
        je      .w
        cmp     al, 10h
        je      .w
        mov     dx, 480
        cmp     al, 11h
        je      .w
        cmp     al, 12h
        je      .w
        mov     dx, 200
        cmp     al, 13h
        je      .w
        cmp     al, 0Eh
        jbe     .w
        mov     dx, 480
.w:     mov     ax, 640
.done:  pop     cx
        pop     bx
        ret

; keeps x, y inside the ranges
clamp:
        pusha
        call    vsize
        dec     ax
        dec     dx
        xor     si, si                  ; x0, x1 = 0, w-1
        mov     di, ax
        xor     bx, bx                  ; y0, y1 = 0, h-1
        mov     cx, dx
        test    byte [s_rset], 1
        jz      .ny
        mov     si, [s_minx]
        mov     di, [s_maxx]
.ny:    test    byte [s_rset], 2
        jz      .go
        mov     bx, [s_miny]
        mov     cx, [s_maxy]
.go:    mov     ax, [s_x]
        cmp     ax, si
        jge     .x1
        mov     ax, si
.x1:    cmp     ax, di
        jle     .x2
        mov     ax, di
.x2:    mov     [s_x], ax
        mov     ax, [s_y]
        cmp     ax, bx
        jge     .y1
        mov     ax, bx
.y1:    cmp     ax, cx
        jle     .y2
        mov     ax, cx
.y2:    mov     [s_y], ax
        popa
        ret

; CX, DX = the position as the program sees it (whole cells in text).
; Keeps AX: call_handler passes the event mask in it, and text_mode's AL
; (the video mode, 13h in mode 13h) would read as press events.
pos:
        push    ax
        mov     cx, [s_x]
        mov     dx, [s_y]
        call    text_mode
        jne     .r
        push    bx
        push    cx
        call    cols_cell               ; BX = cell width
        pop     ax
        cwd
        idiv    bx
        imul    bx
        mov     cx, ax
        mov     dx, [s_y]
        and     dx, 0FFF8h
        pop     bx
.r:     pop     ax
        ret

; the text cursor: put the cell back / draw it
undraw:
        cmp     byte [s_drawn], 0
        je      .r
        mov     byte [s_drawn], 0
        push    es
        push    ax
        push    di
        call    vseg
        mov     di, [s_cell]
        mov     ax, [s_cdrw]
        cmp     [es:di], ax             ; the program wrote there meanwhile
        jne     .x
        mov     ax, [s_csav]
        mov     [es:di], ax
.x:     pop     di
        pop     ax
        pop     es
.r:     ret

draw:
        cmp     byte [s_drawn], 0
        jne     .r
        cmp     byte [s_shown], 0
        jl      .r
        pusha
        push    es
        call    text_mode
        jne     .out
        call    cols_cell               ; CX columns, BX cell width
        mov     ax, [s_x]
        or      ax, ax
        js      .out
        xor     dx, dx
        div     bx
        cmp     ax, cx
        jae     .out
        mov     si, ax                  ; column
        mov     ax, [s_y]
        or      ax, ax
        js      .out
        shr     ax, 3                   ; row
        mul     cx
        add     ax, si
        shl     ax, 1
        push    0
        pop     es
        add     ax, [es:44Eh]
        cmp     ax, 7FFEh
        ja      .out
        mov     di, ax
        call    vseg
        mov     [s_cell], di
        mov     ax, [es:di]
        mov     [s_csav], ax
        and     ax, [s_smask]
        xor     ax, [s_cmask]
        mov     [s_cdrw], ax
        mov     [es:di], ax
        mov     byte [s_drawn], 1
.out:   pop     es
        popa
.r:     ret

; ES = the text screen's segment
vseg:
        push    ax
        push    0
        pop     es
        mov     ax, 0B800h
        cmp     byte [es:449h], 7
        jne     .s
        mov     ah, 0B0h
.s:     mov     es, ax
        pop     ax
        ret

; AX = events: keep the ones the program's handler wants
event:
        cmp     word [s_hseg], 0
        jne     .h
        cmp     word [s_hoff], 0
        je      .r
.h:     and     ax, [s_hmask]
        or      [s_ev], ax
.r:     ret

; the defaults of a reset
defaults:
        call    undraw
        push    es
        push    cs
        pop     es
        mov     al, [s_btn]
        push    ax
        mov     di, st
        mov     cx, ST_LEN
        xor     al, al
        cld
        rep     stosb
        pop     ax
        mov     [s_btn], al
        pop     es
        mov     byte [s_shown], -1
        call    vsize
        shr     ax, 1
        shr     dx, 1
        mov     [s_x], ax
        mov     [s_y], dx
        mov     word [s_rx], 8
        mov     word [s_ry], 16
        mov     word [s_smask], 77FFh
        mov     word [s_cmask], 7700h
        mov     ax, 50
        mov     [s_sens], ax
        mov     [s_sens + 2], ax
        mov     [s_sens + 4], ax
        mov     word [s_thr], 64
        ret

; ------------------------------------------- packets (INT 15h C207h)
; called by the BIOS's IRQ 12 handler: status, X, Y, 0 on the stack
packet:
        push    bp
        mov     bp, sp
        pushad
        push    ds
        push    es
        push    cs
        pop     ds
        cld
        cmp     byte [busy], 0
        jne     .out
        mov     byte [busy], 1
        mov     bl, [bp + 12]           ; status
        movzx   eax, byte [bp + 10]     ; X counts, 9-bit
        test    bl, 10h
        jz      .xp
        or      eax, 0FFFFFF00h
.xp:    movzx   edx, byte [bp + 8]      ; Y counts, up is positive
        test    bl, 20h
        jz      .yp
        or      edx, 0FFFFFF00h
.yp:    neg     edx
        test    bl, 0C0h
        jz      .noov
        xor     eax, eax                ; overflow: the counts are not usable
        xor     edx, edx
.noov:  mov     esi, eax                ; ESI = dx, EDI = dy (mickeys)
        mov     edi, edx
        mov     ecx, eax
        or      ecx, edx
        jz      .buttons
        ; past the double speed threshold (mickeys a second / 10 a packet)
        movzx   eax, word [s_thr]
        xor     edx, edx
        mov     ecx, 10
        div     ecx
        cmp     eax, 3
        jae     .lim
        mov     eax, 3
.lim:   imul    eax, eax
        mov     ecx, eax
        mov     eax, esi
        imul    eax, eax
        mov     edx, edi
        imul    edx, edx
        add     eax, edx
        cmp     eax, ecx
        jbe     .slow
        add     esi, esi
        add     edi, edi
.slow:  call    undraw
        ; x += (fx + dx * 8) / rx, the remainder stays in fx
        movsx   eax, word [s_fx]
        lea     eax, [eax + esi * 8]
        movzx   ecx, word [s_rx]
        or      ecx, ecx
        jnz     .rx
        mov     cl, 8
.rx:    cdq
        idiv    ecx
        mov     [s_fx], dx
        add     [s_x], ax
        movsx   eax, word [s_fy]
        lea     eax, [eax + edi * 8]
        movzx   ecx, word [s_ry]
        or      ecx, ecx
        jnz     .ry
        mov     cl, 8
.ry:    cdq
        idiv    ecx
        mov     [s_fy], dx
        add     [s_y], ax
        call    clamp
        add     [s_mx], si
        add     [s_my], di
        add     [s_rawx], si
        add     [s_rawy], di
        mov     ax, 1                   ; moved
        call    event
        call    draw
.buttons:
        mov     bl, [bp + 12]
        and     bl, 7
        mov     bh, [s_btn]
        xor     bh, bl                  ; the buttons that changed
        jz      .deliver
        call    pos                     ; CX, DX
        xor     si, si                  ; button index * 2
        mov     ah, 1                   ; its bit
        mov     di, 2                   ; its press event; release = * 2
.b:     test    bh, ah
        jz      .nb
        test    bl, ah
        jz      .rel
        inc     word [s_pn + si]
        mov     [s_px + si], cx
        mov     [s_py + si], dx
        push    ax
        mov     ax, di
        call    event
        pop     ax
        jmp     .nb
.rel:   inc     word [s_rn + si]
        mov     [s_rlx + si], cx
        mov     [s_rly + si], dx
        push    ax
        mov     ax, di
        shl     ax, 1
        call    event
        pop     ax
.nb:    add     si, 2
        shl     di, 2
        shl     ah, 1
        cmp     ah, 8
        jb      .b
        mov     [s_btn], bl
.deliver:
        mov     byte [busy], 0
        call    call_handler            ; with interrupts on
.out:   pop     es                      ; packets that come meanwhile are
                                        ; counted, their events wait
        pop     ds
        popad
        pop     bp
        retf

; calls the program's event handler with what happened
call_handler:
        mov     ax, [s_ev]
        or      ax, ax
        jz      .r
        cmp     byte [in_h], 0
        jne     .r
        mov     word [s_ev], 0
        mov     bx, [s_hoff]
        or      bx, [s_hseg]
        jz      .r
        mov     byte [in_h], 1
        movzx   bx, byte [s_btn]
        call    pos
        mov     si, [s_rawx]
        mov     di, [s_rawy]
        push    ds
        call    far [s_hoff]
        pop     ds
        cld
        mov     byte [in_h], 0
        jmp     call_handler            ; what came while it ran
.r:     ret

; -------------------------------------------------------- INT 10h hook
int10:
        or      ah, ah
        jnz     .chain
        mov     byte [cs:s_drawn], 0    ; a mode set clears the screen
.chain: jmp     far [cs:old10]

; ---------------------------------------------------------------- INT 33h
int33:
        sti
        cld
        push    ds
        push    cs
        pop     ds
        cmp     ax, 2Ah
        ja      .none
        push    bx
        mov     bx, ax
        shl     bx, 1
        mov     bx, [ftab + bx]
        mov     [jt], bx
        pop     bx
        jmp     [jt]                    ; each function ends with jmp done
.none:
done:   pop     ds
        iret

ftab:   dw      f00, f01, f02, f03, f04, f05, f06, f07
        dw      f08, done, f0a, f0b, f0c, done, done, f0f
        dw      f10, done, done, f13, f14, f15, f16, f17
        dw      done, done, f1a, f1b, done, f1d, f1e, f1f
        dw      f20, f00, done, done, f24, done, f26, done
        dw      done, done, f2a

f00:    push    di
        push    cx
        push    dx
        push    es
        call    defaults
        pop     es
        pop     dx
        pop     cx
        pop     di
        mov     ax, 0FFFFh
        mov     bx, 3
        jmp     done

f01:    cmp     byte [s_shown], 0
        jge     .d
        inc     byte [s_shown]
.d:     call    draw
        jmp     done

f02:    call    undraw
        cmp     byte [s_shown], -127
        jle     done
        dec     byte [s_shown]
        jmp     done

f03:    movzx   bx, byte [s_btn]
        call    pos
        jmp     done

f04:    call    undraw
        mov     [s_x], cx
        mov     [s_y], dx
        call    clamp
        call    draw
        jmp     done

f05:    push    si
        mov     si, s_pn
        jmp     f056
f06:    push    si
        mov     si, s_rn
f056:   cmp     bx, 3
        jb      .ok
        xor     bx, bx
.ok:    shl     bx, 1
        add     si, bx
        movzx   ax, byte [s_btn]
        mov     bx, [si]
        mov     word [si], 0
        mov     cx, [si + 6]
        mov     dx, [si + 12]
        pop     si
        jmp     done

f07:    push    ax
        call    order
        mov     [s_minx], cx
        mov     [s_maxx], dx
        or      byte [s_rset], 1
        jmp     f078
f08:    push    ax
        call    order
        mov     [s_miny], cx
        mov     [s_maxy], dx
        or      byte [s_rset], 2
f078:   call    undraw
        call    clamp
        call    draw
        pop     ax
        jmp     done
order:  cmp     cx, dx
        jle     .r
        xchg    cx, dx
.r:     ret

f0a:    call    undraw
        or      bx, bx
        jnz     .hw                     ; a hardware cursor: ours stays
        mov     [s_smask], cx
        mov     [s_cmask], dx
.hw:    call    draw
        jmp     done

f0b:    xor     cx, cx
        xor     dx, dx
        xchg    cx, [s_mx]
        xchg    dx, [s_my]
        jmp     done

f0c:    mov     [s_hmask], cx
        mov     [s_hoff], dx
        mov     [s_hseg], es
        mov     word [s_ev], 0
        jmp     done

f0f:    jcxz    .y
        mov     [s_rx], cx
.y:     or      dx, dx
        jz      done
        mov     [s_ry], dx
        jmp     done

f10:    cmp     byte [s_shown], 0       ; hide while inside CX,DX-SI,DI
        jl      done
        push    ax
        mov     ax, [s_x]
        cmp     ax, cx
        jl      .out
        cmp     ax, si
        jg      .out
        mov     ax, [s_y]
        cmp     ax, dx
        jl      .out
        cmp     ax, di
        jg      .out
        call    undraw
        dec     byte [s_shown]
.out:   pop     ax
        jmp     done

f13:    or      dx, dx
        jnz     .s
        mov     dx, 64
.s:     mov     [s_thr], dx
        jmp     done

f14:    xchg    cx, [s_hmask]
        xchg    dx, [s_hoff]
        push    ax
        mov     ax, es
        xchg    ax, [s_hseg]
        mov     es, ax
        pop     ax
        mov     word [s_ev], 0
        jmp     done

f15:    mov     bx, ST_LEN
        jmp     done

f16:    pusha                           ; save the state at ES:DX
        mov     si, st
        mov     di, dx
        mov     cx, ST_LEN
        rep     movsb
        popa
        jmp     done

f17:    pusha                           ; restore it from ES:DX
        call    undraw
        push    ds
        push    es
        push    ds
        push    es
        pop     ds
        pop     es
        mov     si, dx
        mov     di, st
        mov     cx, ST_LEN
        rep     movsb
        pop     es
        pop     ds
        mov     byte [s_drawn], 0
        cmp     word [s_rx], 0
        jne     .x
        mov     word [s_rx], 8
.x:     cmp     word [s_ry], 0
        jne     .y
        mov     word [s_ry], 16
.y:     call    clamp
        call    draw
        popa
        jmp     done

f1a:    mov     [s_sens], bx
        mov     [s_sens + 2], cx
        mov     [s_sens + 4], dx
        jmp     done
f1b:    mov     bx, [s_sens]
        mov     cx, [s_sens + 2]
        mov     dx, [s_sens + 4]
        jmp     done

f1d:    mov     [s_page], bx
        jmp     done
f1e:    mov     bx, [s_page]
        jmp     done

f1f:    call    undraw                  ; disable: hand back the old vector
        mov     byte [s_shown], -1
        les     bx, [old33]
        jmp     done

f20:    mov     ax, 0FFFFh              ; enable
        jmp     done

f24:    mov     bx, 0805h               ; version 8.05, PS/2 mouse
        mov     cx, 0400h
        jmp     done

f26:    push    ax
        call    vsize
        mov     cx, ax
        dec     cx
        dec     dx
        xor     bx, bx
        pop     ax
        jmp     done

f2a:    movsx   ax, byte [s_shown]
        xor     bx, bx
        xor     cx, cx
        mov     dx, 4
        jmp     done

RES_END equ     $

; =============================================================== install
init:
        cld
        mov     si, 81h
.arg:   lodsb
        cmp     al, ' '
        je      .arg
        cmp     al, 9
        je      .arg
        cmp     al, '/'
        jne     load
        lodsb
        or      al, 20h
        cmp     al, 'u'
        je      unload
        jmp     load

load:
        ; is there a mouse driver already (the kernel's in a DOS window)?
        xor     ax, ax
        mov     es, ax
        les     bx, [es:33h * 4]
        mov     ax, es
        or      ax, bx
        jz      .none
        cmp     byte [es:bx], 0CFh      ; IRET: a placeholder
        je      .none
        xor     ax, ax
        int     33h
        cmp     ax, 0FFFFh
        jne     .none
        mov     dx, msg_there
        mov     al, 1
        jmp     quit
.none:
        ; the BIOS pointing device: reset it, 3-byte packets, our handler
        mov     ax, 0C205h
        mov     bh, 3
        int     15h
        jc      .nops2
        mov     ax, 0C207h
        push    cs
        pop     es
        mov     bx, packet
        int     15h
        jc      .nops2
        mov     ax, 0C200h
        mov     bh, 1
        int     15h
        jnc     .ok
.nops2: mov     ax, 0C207h              ; no handler of ours stays behind
        xor     bx, bx
        mov     es, bx
        int     15h
        mov     dx, msg_nops2
        mov     al, 2
        jmp     quit
.ok:
        mov     ax, 3533h
        int     21h
        mov     [old33], bx
        mov     [old33 + 2], es
        mov     ax, 3510h
        int     21h
        mov     [old10], bx
        mov     [old10 + 2], es
        call    defaults
        mov     ax, 2533h
        mov     dx, int33
        int     21h
        mov     ax, 2510h
        mov     dx, int10
        int     21h
        mov     dx, msg_loaded
        mov     ah, 9
        int     21h
        mov     es, [2Ch]               ; the environment is not needed
        mov     ah, 49h
        int     21h
        mov     word [2Ch], 0
        mov     dx, (RES_END - start + 100h + 15) / 16
        mov     ax, 3100h
        int     21h

unload:
        mov     ax, 3533h
        int     21h
        mov     di, sig
        mov     si, di
        mov     cx, 8
        repe    cmpsb
        jne     .notours
        mov     ax, es
        cmp     bx, int33
        jne     .hooked
        push    es
        mov     ax, 3510h
        int     21h
        pop     ax
        mov     cx, es
        cmp     ax, cx
        jne     .hooked
        cmp     bx, int10
        jne     .hooked
        mov     es, ax
        ; stop the device and take our handler out of the BIOS
        push    es
        mov     ax, 0C200h
        xor     bh, bh
        int     15h
        mov     ax, 0C207h
        xor     bx, bx
        mov     es, bx
        int     15h
        pop     es
        push    ds
        lds     dx, [es:old10]
        mov     ax, 2510h
        int     21h
        lds     dx, [es:old33]
        mov     ax, 2533h
        int     21h
        pop     ds
        mov     ah, 49h                 ; ES = its PSP segment too
        int     21h
        mov     dx, msg_unloaded
        mov     al, 0
        jmp     quit
.notours:
        mov     dx, msg_notloaded
        mov     al, 4
        jmp     quit
.hooked:
        mov     dx, msg_hooked
        mov     al, 3

quit:   push    ax
        mov     ah, 9
        int     21h
        pop     ax
        mov     ah, 4Ch
        int     21h

msg_loaded    db 'DOSMOUSE: PS/2 mouse driver loaded', 13, 10, '$'
msg_there     db 'DOSMOUSE: a mouse driver is already loaded', 13, 10, '$'
msg_nops2     db 'DOSMOUSE: the BIOS reports no PS/2 mouse', 13, 10, '$'
msg_unloaded  db 'DOSMOUSE: unloaded', 13, 10, '$'
msg_notloaded db 'DOSMOUSE: not loaded', 13, 10, '$'
msg_hooked    db 'DOSMOUSE: cannot unload, another program hooked INT 10h or 33h after it', 13, 10, '$'
