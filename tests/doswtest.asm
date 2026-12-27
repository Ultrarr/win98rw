; DOSWTEST.COM - DOS windows in the win98rw kernel (INT 2Fh AH=D9h, 06h-0Ah).
; This program plays the GUI: it registers as the display owner, starts a
; command shell in a new VM shown "in a window" (in the background), reads
; that VM's screen and types into it, moves it to full screen and back, and
; checks that a windowed VM which sets a graphics mode the window cannot
; show (a VESA mode) waits until it is made full screen (GFXTEST checks the
; modes it can show). Usage: DOSWTEST [/T]
;
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16
        org     100h

SCR_SIZE equ    16 + 80 * 60 * 2

start:
        cld
        mov     sp, stack_top
        call    parse_args
        mov     si, msg_start
        call    print
        mov     ax, 0D900h
        int     2Fh
        cmp     bx, 5739h
        mov     si, msg_noapi
        mov     al, 1
        jne     fail

        mov     bx, (prog_end - start + 100h + 15) / 16
        mov     ah, 4Ah                 ; keep only this program
        int     21h

        mov     ax, 0D909h              ; we are the GUI now
        mov     cl, 1
        xor     edx, edx
        int     2Fh
        mov     si, msg_owner
        mov     al, 2
        jc      fail

        ; ---------------------------------------- a shell in a DOS window
        mov     byte [which], 1
        mov     ax, 0D901h
        int     2Fh
        mov     si, msg_fork
        jc      fail_fork
        test    ax, ax
        jz      child_shell
        mov     [vm_shell], ax
        mov     bx, ax
        mov     ax, 0D908h              ; it lives in a window
        xor     cl, cl
        int     2Fh
        mov     si, msg_win
        mov     al, 4
        jc      fail

        mov     si, s_prompt
        call    wait_row
        mov     si, msg_noprompt
        mov     al, 5
        jc      fail_dump
        mov     al, [scr + 3]
        test    al, 2                   ; not full screen
        mov     si, msg_flags
        mov     al, 6
        jnz     fail
        mov     si, msg_prompt
        call    print

        mov     si, s_typed
        call    type_keys
        mov     si, msg_keys
        mov     al, 7
        jc      fail
        mov     si, s_echoed
        call    wait_row
        mov     si, msg_noecho
        mov     al, 8
        jc      fail_dump
        mov     si, msg_echo
        call    print

        ; ------------------------- a key left in the keyboard controller
        ; The kernel loses the next keyboard IRQ on purpose (test hook
        ; AL=0Dh), as when a key comes while the focused VM cannot take
        ; it; then the controller gets a byte as if from the keyboard
        ; (command D2h). It raises no IRQ for later keys until that byte
        ; is read, so the kernel must still deliver it, or the keyboard
        ; is dead from then on.
        call    kbd_flush
        mov     ax, 0D90Dh
        int     2Fh
        mov     si, msg_nohook
        mov     al, 30
        jc      fail
        mov     al, 1Eh                 ; 'a' pressed
        call    kbc_key
        call    ticks
        mov     [t0], ax
.kwait: mov     ah, 1
        int     16h
        jnz     .kgot
        call    timeout
        mov     si, msg_kstuck
        mov     al, 31
        jc      fail
        jmp     .kwait
.kgot:  xor     ah, ah
        int     16h
        cmp     al, 'a'
        mov     si, msg_kstuck
        mov     al, 32
        jne     fail
        mov     al, 9Eh                 ; 'a' released
        call    kbc_key
        call    kbd_flush
        mov     si, msg_kok
        call    print

        ; ---------------------------------------- full screen and back
        call    events                  ; forget what happened so far
        mov     dword [evacc], 0
        mov     ax, 0D908h
        mov     bx, [vm_shell]
        mov     cl, 1
        int     2Fh
        mov     si, msg_full
        mov     al, 9
        jc      fail
        call    events
        test    byte [evacc], 8         ; screen taken
        mov     si, msg_evlost
        mov     al, 10
        jz      fail
        mov     ax, [vm_shell]
        cmp     [focus], ax
        mov     si, msg_focus
        mov     al, 11
        jne     fail
        call    read_screen
        test    byte [scr + 3], 2
        mov     si, msg_flags
        mov     al, 12
        jz      fail
        mov     si, s_echoed            ; same contents on the real screen
        call    find_row
        mov     si, msg_noecho
        mov     al, 13
        jc      fail

        mov     dword [evacc], 0
        mov     ax, 0D908h
        mov     bx, [vm_shell]
        xor     cl, cl
        int     2Fh
        mov     si, msg_back
        mov     al, 14
        jc      fail
        call    events
        test    byte [evacc], 1         ; screen ours again
        mov     si, msg_evscreen
        mov     al, 15
        jz      fail
        cmp     word [focus], 1
        mov     si, msg_focus
        mov     al, 16
        jne     fail
        mov     si, msg_fullok
        call    print

        ; ------------------------- a graphics mode in a window waits
        mov     dword [evacc], 0
        mov     byte [which], 2
        mov     ax, 0D901h
        int     2Fh
        mov     si, msg_fork
        jc      fail_fork
        test    ax, ax
        jz      child_gfx
        mov     [vm_gfx], ax
        mov     bx, ax
        mov     ax, 0D908h
        xor     cl, cl
        int     2Fh
        call    ticks
        mov     [t0], ax
.wantf: call    events
        test    byte [evacc], 2
        jz      .wnext
        mov     ax, [vm_gfx]
        cmp     [evreq], ax
        je      .wantok
.wnext: call    timeout
        mov     si, msg_nowant
        mov     al, 18
        jc      fail
        jmp     .wantf
.wantok:
        mov     ax, 0003h               ; what the GUI does: text mode first
        int     10h
        mov     ax, 0D908h
        mov     bx, [vm_gfx]
        mov     cl, 1
        int     2Fh
        mov     si, msg_full
        mov     al, 19
        jc      fail
        mov     dword [evacc], 0
        call    ticks
        mov     [t0], ax
.gend:  call    events
        test    byte [evacc], 4         ; it ended ...
        jz      .gnext
        cmp     word [focus], 1         ; ... and the screen came back
        je      .gok
.gnext: call    timeout
        mov     si, msg_nogend
        mov     al, 20
        jc      fail
        jmp     .gend
.gok:   test    byte [evacc], 1
        mov     si, msg_evscreen
        mov     al, 21
        jz      fail
        mov     si, msg_gfxok
        call    print

        ; ---------------------------------------- EXIT ends the window
        mov     dword [evacc], 0
        mov     si, s_exit
        call    type_keys
        mov     si, msg_keys
        mov     al, 22
        jc      fail
        call    ticks
        mov     [t0], ax
.xend:  call    events
        test    byte [evacc], 4
        jnz     .xok
        call    timeout
        mov     si, msg_noexit
        mov     al, 23
        jc      fail
        jmp     .xend
.xok:   mov     ax, 0D906h              ; the VM is gone
        mov     bx, [vm_shell]
        mov     cx, 16
        mov     di, scr
        int     2Fh
        mov     si, msg_stillthere
        mov     al, 24
        jnc     fail
        mov     ax, 0D909h
        xor     cl, cl
        int     2Fh
        mov     si, msg_owner
        mov     al, 25
        jc      fail
        mov     si, msg_pass
        call    print
        xor     al, al
        jmp     finish

; ------------------------------------------------------- the new VMs
child_shell:
        mov     [pb_tail + 2], cs
        mov     [pb_fcb1 + 2], cs
        mov     [pb_fcb2 + 2], cs
        mov     ax, 4B00h
        mov     dx, comspec
        mov     bx, pblock
        int     21h
        mov     ax, 0D902h
        int     2Fh
.hang:  hlt
        jmp     .hang

child_gfx:
        mov     ax, 4F02h               ; waits here until full screen: the
        mov     bx, 0101h               ; window shows only the modes of vvga.c
        int     10h
        push    0A000h
        pop     es
        xor     di, di
        mov     cx, 80 * 20
        mov     al, 4
        rep     stosb
        mov     ax, 0003h
        int     10h
        mov     ax, 0D902h
        int     2Fh
.hang:  hlt
        jmp     .hang

; ---------------------------------------------------------- helpers

fail_fork:
        mov     al, 3
        jmp     fail

; fail (SI, AL) after showing the shell's screen as last read on port E9h
fail_dump:
        push    ax
        push    si
        mov     di, scr
        mov     cx, 16
.hdr:   mov     al, [di]
        call    hex8
        inc     di
        loop    .hdr
        movzx   dx, byte [scr + 2]
        mov     di, scr + 16
.row:   test    dx, dx
        jz      .end
        mov     al, 10
        out     0E9h, al
        movzx   cx, byte [scr + 1]
.col:   mov     al, [di]
        cmp     al, ' '
        jae     .pr
        mov     al, '.'
.pr:    out     0E9h, al
        add     di, 2
        loop    .col
        dec     dx
        jmp     .row
.end:   mov     al, 10
        out     0E9h, al
        pop     si
        pop     ax
        jmp     fail

hex8:   push    ax
        shr     al, 4
        call    .dig
        pop     ax
        push    ax
        and     al, 15
        call    .dig
        mov     al, ' '
        out     0E9h, al
        pop     ax
        ret
.dig:   add     al, '0'
        cmp     al, '9'
        jbe     .o
        add     al, 7
.o:     out     0E9h, al
        ret

; AX = BIOS ticks (low word)
ticks:  push    es
        push    0
        pop     es
        mov     ax, [es:46Ch]
        pop     es
        ret

; AL into the keyboard controller's output buffer, as if the keyboard
; sent it (8042 command D2h)
kbc_key:
        push    ax
        call    kbc_wait
        mov     al, 0D2h
        out     64h, al
        call    kbc_wait
        pop     ax
        out     60h, al
        ret

kbc_wait:
        in      al, 64h
        test    al, 2
        jnz     kbc_wait
        ret

; empty the BIOS keyboard buffer
kbd_flush:
        mov     ah, 1
        int     16h
        jz      .done
        xor     ah, ah
        int     16h
        jmp     kbd_flush
.done:  ret

; CF=1 after about 10 s since [t0]; yields otherwise
timeout:
        mov     ax, 0D905h
        int     2Fh
        call    ticks
        sub     ax, [t0]
        cmp     ax, 182
        cmc
        ret

; owner events -> evacc (OR), evreq, focus
events: push    ax
        push    bx
        push    cx
        mov     ax, 0D90Ah
        int     2Fh
        jc      .x
        or      [evacc], ax
        test    al, 2
        jz      .nr
        mov     [evreq], bx
.nr:    mov     [focus], cx
.x:     pop     cx
        pop     bx
        pop     ax
        ret

; the shell VM's screen -> scr; CF on error
read_screen:
        mov     ax, 0D906h
        mov     bx, [vm_shell]
        mov     cx, SCR_SIZE
        mov     di, scr
        int     2Fh
        ret

; SI = text: CF=0 if a row of scr starts with it
find_row:
        push    ax
        push    bx
        push    cx
        push    dx
        push    di
        movzx   dx, byte [scr + 2]      ; rows
        movzx   bx, byte [scr + 1]      ; columns
        add     bx, bx
        mov     di, scr + 16
.row:   test    dx, dx
        jz      .no
        push    si
        push    di
.cmp:   lodsb
        test    al, al
        jz      .yes
        cmp     al, [di]
        jne     .next
        add     di, 2
        jmp     .cmp
.next:  pop     di
        pop     si
        add     di, bx
        dec     dx
        jmp     .row
.yes:   pop     di
        pop     si
        clc
        jmp     .out
.no:    stc
.out:   pop     di
        pop     dx
        pop     cx
        pop     bx
        pop     ax
        ret

; SI = text: wait (10 s) until a row of the shell's screen starts with it
wait_row:
        call    ticks
        mov     [t0], ax
.poll:  push    si
        call    read_screen
        pop     si
        jc      .rerr
        test    byte [scr + 3], 1
        jz      .wait
        call    find_row
        jnc     .ok
.wait:  push    si
        call    timeout
        pop     si
        jnc     .poll
.bad:   stc
.ok:    ret
.rerr:  mov     [scr], al               ; error code for the dump
        stc
        ret

; SI = lower-case text with spaces, CR = Enter: type it into the shell
type_keys:
        mov     di, keybuf
.char:  lodsb
        test    al, al
        jz      .send
        mov     ah, 1Ch
        cmp     al, 13
        je      .put
        mov     ah, 39h
        cmp     al, ' '
        je      .put
        mov     bx, sc_letters
        sub     al, 'a'
        xlatb
        mov     ah, al
.put:   mov     al, ah
        stosb
        or      al, 80h
        stosb
        jmp     .char
.send:  mov     [keyend], di
        mov     si, keybuf
        call    ticks
        mov     [t0], ax
.more:  mov     cx, [keyend]
        sub     cx, si
        jz      .done
        mov     ax, 0D907h
        mov     bx, [vm_shell]
        int     2Fh
        jc      .err
        add     si, cx
        push    si
        call    timeout
        pop     si
        jnc     .more
.err:   stc
        ret
.done:  clc
        ret

%include "common.inc"

msg_start    db 'DOSWTEST: DOS windows (display owner, screens, keys, full screen)', 13, 10, 0
msg_noapi    db 'DOSWTEST: FAIL: not running under the win98rw kernel', 13, 10, 0
msg_owner    db 'DOSWTEST: FAIL: display owner not (un)registered', 13, 10, 0
msg_fork     db 'DOSWTEST: FAIL: cannot create a VM', 13, 10, 0
msg_win      db 'DOSWTEST: FAIL: cannot put the VM in a window', 13, 10, 0
msg_noprompt db 'DOSWTEST: FAIL: no shell prompt in the window', 13, 10, 0
msg_flags    db 'DOSWTEST: FAIL: wrong screen flags', 13, 10, 0
msg_prompt   db 'DOSWTEST: the shell prompt shows in its window', 13, 10, 0
msg_keys     db 'DOSWTEST: FAIL: keys not taken', 13, 10, 0
msg_noecho   db 'DOSWTEST: FAIL: typed command did not run', 13, 10, 0
msg_echo     db 'DOSWTEST: keys typed into the window run a command', 13, 10, 0
msg_full     db 'DOSWTEST: FAIL: cannot go full screen', 13, 10, 0
msg_back     db 'DOSWTEST: FAIL: cannot go back into the window', 13, 10, 0
msg_evlost   db 'DOSWTEST: FAIL: no "screen taken" event', 13, 10, 0
msg_evscreen db 'DOSWTEST: FAIL: no "screen is yours" event', 13, 10, 0
msg_focus    db 'DOSWTEST: FAIL: wrong focus', 13, 10, 0
msg_nohook   db 'DOSWTEST: FAIL: no test hook to lose a keyboard IRQ (W98RW /T)', 13, 10, 0
msg_kstuck   db 'DOSWTEST: FAIL: a key left in the keyboard controller never came', 13, 10, 0
msg_kok      db 'DOSWTEST: a key left in the keyboard controller still comes', 13, 10, 0
msg_fullok   db 'DOSWTEST: full screen and back into the window', 13, 10, 0
msg_nowant   db 'DOSWTEST: FAIL: no full screen request for a graphics mode', 13, 10, 0
msg_nogend   db 'DOSWTEST: FAIL: graphics VM did not finish full screen', 13, 10, 0
msg_gfxok    db 'DOSWTEST: a graphics mode in a window waits for full screen', 13, 10, 0
msg_noexit   db 'DOSWTEST: FAIL: EXIT did not end the window', 13, 10, 0
msg_stillthere db 'DOSWTEST: FAIL: ended VM still has a screen', 13, 10, 0
msg_pass     db 'DOSWTEST: PASS', 13, 10, 0

s_prompt  db 'C:\>', 0
s_typed   db 'echo dosbox ok', 13, 0
s_echoed  db 'dosbox ok', 0
s_exit    db 'exit', 13, 0
sc_letters db 1Eh, 30h, 2Eh, 20h, 12h, 21h, 22h, 23h, 17h, 24h, 25h, 26h, 32h
           db 31h, 18h, 19h, 10h, 13h, 1Fh, 14h, 16h, 2Fh, 11h, 2Dh, 15h, 2Ch
comspec   db 'C:\COMMAND.COM', 0

which   db 0
align 2
vm_shell dw 0
vm_gfx  dw 0
t0      dw 0
evacc   dd 0
evreq   dw 0
focus   dw 0
keyend  dw 0
pblock:
pb_env  dw 0
pb_tail dw tail, 0
pb_fcb1 dw fcb, 0
pb_fcb2 dw fcb, 0
fcb     times 16 db 0
tail    db 0, 13
keybuf  times 128 db 0
scr     times SCR_SIZE db 0
        times 1024 db 0
stack_top:
prog_end:
