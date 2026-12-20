; MOUSTEST.COM - the mouse of a DOS window (INT 33h, kernel/vmouse.c).
; DOSPRMPT /T types MOUSTEST /T in its window and plays the user: once this
; program says READY, it switches to full screen, sends F, then returns
; to the window after FULL and sends R. Both paths set mode 3 without clearing. It moves
; the pointer to column 10, row 5, clicks the left button there and turns
; the wheel one notch toward the user. This program checks the driver's
; answers, the text cursor drawn in the screen, the event handler's calls,
; the press and release counts, the motion counters and the wheel.
; Usage: MOUSTEST [/T]
;
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16
        org     100h

CELL    equ     (12 * 80 + 40) * 2      ; the centre of the 80x25 screen

start:
        cld
        call    parse_args
        mov     si, msg_start
        call    print

        xor     ax, ax                  ; a driver behind INT 33h
        mov     es, ax
        les     bx, [es:33h * 4]
        mov     ax, es
        or      ax, bx
        mov     si, msg_novec
        mov     al, 1
        jz      fail
        cmp     byte [es:bx], 0CFh
        je      fail
        push    cs
        pop     es

        xor     ax, ax                  ; reset
        int     33h
        cmp     ax, 0FFFFh
        mov     si, msg_reset
        mov     al, 2
        jne     fail
        cmp     bx, 2
        jne     fail
        mov     ax, 11h                 ; the wheel API
        int     33h
        cmp     ax, 574Dh
        mov     si, msg_wheelapi
        mov     al, 3
        jne     fail
        mov     ax, 24h                 ; version and type
        int     33h
        cmp     ch, 4
        mov     si, msg_version
        mov     al, 4
        jne     fail

        ; In a window the desktop pointer leaves the text alone.
        push    0B800h
        pop     es
        mov     word [es:CELL], 1E58h   ; 'X' yellow on blue
        mov     ax, 1
        int     33h
        cmp     word [es:CELL], 1E58h
        mov     si, msg_draw
        mov     al, 5
        jne     fail
        mov     ax, 2
        int     33h
        cmp     word [es:CELL], 1E58h
        mov     si, msg_undraw
        mov     al, 6
        jne     fail
        push    cs
        pop     es

        mov     ax, 0Ch                 ; the handler: every event
        mov     cx, 0FFh
        mov     dx, handler
        int     33h
        mov     ax, 1                   ; cursor on: DOSPRMPT waits for that
        int     33h
        mov     si, msg_ready
        call    print
        cmp     byte [testmode], 0
        je      .click
        xor     ah, ah                  ; DOSPRMPT sends F only in full screen
        int     16h
        cmp     ah, 21h
        mov     si, msg_key
        mov     al, 15
        jne     fail
        call    read_cell               ; full screen: (cell AND 77FFh) XOR 7700h
        cmp     ax, 6158h
        mov     si, msg_mask
        mov     al, 19
        jne     fail
        call    keep_text
        mov     si, msg_full
        mov     al, 16
        jne     fail
        mov     ax, 1
        int     33h
        mov     si, msg_back
        call    print
        xor     ah, ah                  ; wait for the window, before the first mouse move
        int     16h
        cmp     ah, 13h
        mov     si, msg_r
        mov     al, 20
        jne     fail
        call    read_cell
        cmp     ax, 1E58h
        mov     si, msg_unmask
        mov     al, 21
        jne     fail
        mov     si, msg_returned
        call    print

        ; wait for the click and the wheel (10 s on the VM's own clock)
.click:
        xor     ax, ax
        mov     fs, ax
        mov     ebx, [fs:46Ch]
.wait:  mov     ax, [events]
        and     ax, 86h                 ; left press, left release, wheel
        cmp     ax, 86h
        je      .got
        mov     eax, [fs:46Ch]
        sub     eax, ebx
        cmp     eax, 182
        mov     si, msg_timeout
        mov     al, 7
        ja      fail
        mov     ax, 1680h               ; idle
        int     2Fh
        jmp     .wait

.got:   cmp     word [h_x], 80          ; the handler's position: cell 10, 5
        mov     si, msg_hpos
        mov     al, 8
        jne     fail
        cmp     word [h_y], 40
        jne     fail
        mov     ax, 5                   ; left presses
        xor     bx, bx
        int     33h
        cmp     bx, 1
        mov     si, msg_press
        mov     al, 9
        jne     fail
        cmp     cx, 80
        jne     fail
        cmp     dx, 40
        jne     fail
        mov     ax, 6                   ; left releases
        xor     bx, bx
        int     33h
        cmp     bx, 1
        mov     si, msg_release
        mov     al, 10
        jne     fail
        mov     ax, 3                   ; where it is now, buttons up, the wheel
        int     33h
        cmp     cx, 80
        mov     si, msg_pos
        mov     al, 11
        jne     fail
        cmp     dx, 40
        jne     fail
        cmp     bx, 0100h               ; BH = 1 notch toward the user
        mov     si, msg_wheel
        mov     al, 12
        jne     fail
        mov     ax, 0Bh                 ; motion: left and up from the centre
        int     33h
        test    cx, cx
        mov     si, msg_motion
        mov     al, 13
        jns     fail
        test    dx, dx
        jns     fail
        mov     ax, 4                   ; set the position
        mov     cx, 160
        mov     dx, 96
        int     33h
        mov     ax, 3
        int     33h
        cmp     cx, 160
        mov     si, msg_setpos
        mov     al, 14
        jne     fail
        cmp     dx, 96
        jne     fail

        cmp     byte [testmode], 0
        je      .reset
        call    keep_text               ; click received back in the window
        mov     si, msg_window
        mov     al, 17
        jne     fail
.reset:
        xor     ax, ax                  ; reset: the handler goes
        int     33h
        mov     si, msg_pass
        call    print
        xor     al, al
        jmp     finish

read_cell:
        push    es
        push    0B800h
        pop     es
        mov     ax, [es:CELL]
        pop     es
        ret

; Hide the mouse, reselect mode 3 with bit 7 set and restore the BIOS
; cursor so subsequent DOS output leaves the command history intact.
; ZF says whether the character and attribute under the old cursor survived.
keep_text:
        mov     ax, 2
        int     33h
        push    es
        push    0B800h
        pop     es
        cmp     word [es:CELL], 1E58h
        mov     si, msg_restore
        mov     al, 18
        jne     fail
        mov     ah, 3
        xor     bh, bh
        int     10h
        push    dx
        mov     ax, 0083h
        int     10h
        pop     dx
        xor     bh, bh
        mov     ah, 2
        int     10h
        cmp     word [es:CELL], 1E58h
        pop     es
        ret

; the event handler: AX events, BX buttons, CX, DX the position
handler:
        or      [cs:events], ax
        test    ax, 2                   ; left press
        jz      .r
        mov     [cs:h_x], cx
        mov     [cs:h_y], dx
.r:     retf

%include "common.inc"

events  dw      0
h_x     dw      0FFFFh
h_y     dw      0FFFFh

msg_start   db  "MOUSTEST: INT 33h in a DOS window", 13, 10, 0
msg_novec   db  "MOUSTEST: FAIL 1: no INT 33h driver", 13, 10, 0
msg_reset   db  "MOUSTEST: FAIL 2: reset did not answer FFFFh, 2 buttons", 13, 10, 0
msg_wheelapi db "MOUSTEST: FAIL 3: no wheel API (11h)", 13, 10, 0
msg_version db  "MOUSTEST: FAIL 4: version (24h) is not a PS/2 mouse", 13, 10, 0
msg_draw    db  "MOUSTEST: FAIL 5: showing the pointer changed X in the window", 13, 10, 0
msg_undraw  db  "MOUSTEST: FAIL 6: hiding did not restore the cell", 13, 10, 0
msg_ready   db  "MOUSTEST: READY", 13, 10, 0
msg_timeout db  "MOUSTEST: FAIL 7: no click and wheel came in 10 s", 13, 10, 0
msg_hpos    db  "MOUSTEST: FAIL 8: the handler's position is not 80, 40", 13, 10, 0
msg_press   db  "MOUSTEST: FAIL 9: press count or position", 13, 10, 0
msg_release db  "MOUSTEST: FAIL 10: release count", 13, 10, 0
msg_pos     db  "MOUSTEST: FAIL 11: position is not 80, 40", 13, 10, 0
msg_wheel   db  "MOUSTEST: FAIL 12: buttons/wheel not 0100h", 13, 10, 0
msg_motion  db  "MOUSTEST: FAIL 13: motion counters", 13, 10, 0
msg_setpos  db  "MOUSTEST: FAIL 14: set position", 13, 10, 0
msg_key     db  "MOUSTEST: FAIL 15: expected F in full screen", 13, 10, 0
msg_full    db  "MOUSTEST: FAIL 16: INT 10h 0083h lost X in full screen", 13, 10, 0
msg_back    db  "MOUSTEST: FULL", 13, 10, 0
msg_window  db  "MOUSTEST: FAIL 17: INT 10h 0083h lost X in window", 13, 10, 0
msg_restore db  "MOUSTEST: FAIL 18: X missing before INT 10h 0083h", 13, 10, 0
msg_mask    db  "MOUSTEST: FAIL 19: expected 6158h in full screen", 13, 10, 0
msg_r       db  "MOUSTEST: FAIL 20: expected R back in the window", 13, 10, 0
msg_unmask  db  "MOUSTEST: FAIL 21: expected 1E58h back in the window", 13, 10, 0
msg_returned db "MOUSTEST: BACK 1E58 6158 1E58", 13, 10, 0
msg_pass    db  "MOUSTEST: PASS", 13, 10, 0
