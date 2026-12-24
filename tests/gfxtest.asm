; GFXTEST.COM - graphics in a DOS window (kernel/vvga.c).
; DOSPRMPT /T types GFXTEST /T in its window and plays the user. This
; program selects text page 1 and back, then draws in four modes, one after the other; after each it puts a
; marker pixel and waits for a key. Meanwhile DOSPRMPT reads the picture
; the window shows (W98RW_DosVmGraphics) and checks it:
;   mode 4    CGA memory written directly and with the BIOS
;   mode 13h  linear memory, the DAC through the ports and the BIOS, BIOS
;             pixels and teletype; the mouse: DOSPRMPT clicks at picture
;             pixel 160, 50 and this program checks INT 33h's 320, 50
;   mode 12h  the VGA's write modes 0 (set/reset, XOR), 1 (latch copy)
;             and 2, read mode 1 (colour compare) and plane reads, a file
;             read by DOS straight into video memory (one plane, then all four;
;             from a CD too when the drive has cd.iso), the BIOS; DOSPRMPT takes
;             it full screen and back (Alt+Enter) and checks the picture
;             survived, then copies a block of it
;   mode X    chain-4 turned off: planar 256 colours
; Then text mode 3 again: the vertical retrace bit of 3DAh follows the
; clock, MOV EAX,CR0 works in V86 mode, the VBE window function keeps
; interrupts on, the VGA registers read back, and GFXTEST: PASS.
; Usage: GFXTEST [/T]
;
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16
        org     100h

start:
        cld
        call    parse_args
        mov     si, msg_start
        call    print

        ; ------------------------------------------------ text page 1
        ; the kernel answers INT 10h AH=05h for the window: the BIOS would
        ; also move the real card's display start under the desktop
        mov     ax, 0501h
        int     10h
        push    0040h
        pop     es
        cmp     byte [es:62h], 1
        mov     al, 20
        jne     gfail
        cmp     word [es:4Eh], 1000h
        jne     gfail
        mov     ah, 0Fh
        int     10h
        cmp     bh, 1
        mov     al, 20
        jne     gfail
        mov     ax, 0500h
        int     10h
        cmp     word [es:4Eh], 0
        mov     al, 20
        jne     gfail

        ; ------------------------------------------------ mode 4
        mov     ax, 0004h
        int     10h
        mov     ah, 0Fh
        int     10h
        cmp     al, 4
        mov     al, 1
        jne     gfail
        push    0B800h
        pop     es
        mov     byte [es:0], 0E4h       ; pixels 3, 2, 1, 0
        mov     ax, 0C03h               ; (10, 10) colour 3
        mov     cx, 10
        mov     dx, 10
        int     10h
        mov     ah, 0Dh
        int     10h
        cmp     al, 3
        mov     al, 2
        jne     gfail
        mov     ax, 0C02h               ; marker: (319, 199) colour 2
        mov     cx, 319
        mov     dx, 199
        int     10h
        mov     si, msg_ready4
        call    e9
        call    getkey

        ; ------------------------------------------------ mode 13h
        mov     ax, 0013h
        int     10h
        xor     ax, ax                  ; the mouse
        int     33h
        cmp     ax, 0FFFFh
        mov     al, 3
        jne     gfail
        push    0A000h
        pop     es
        xor     di, di
        mov     al, 1
        mov     cx, 64000
        rep     stosb
        mov     di, 10 * 320            ; row 10: x = colour, 0..255
        xor     al, al
        mov     cx, 256
.row:   stosb
        inc     al
        loop    .row
        mov     dx, 3C8h                ; DAC 1 = red through the ports
        mov     al, 1
        out     dx, al
        inc     dx
        mov     al, 63
        out     dx, al
        xor     al, al
        out     dx, al
        out     dx, al
        mov     ax, 1010h               ; DAC 2 = green through the BIOS
        mov     bx, 2
        mov     dh, 0
        mov     cx, 3F00h
        int     10h
        mov     ax, 1015h               ; read it back
        mov     bx, 2
        int     10h
        cmp     cx, 3F00h
        mov     al, 4
        jne     gfail
        mov     ax, 0C37h               ; (100, 100) colour 37h
        mov     cx, 100
        mov     dx, 100
        int     10h
        mov     ah, 0Dh
        int     10h
        cmp     al, 37h
        mov     al, 5
        jne     gfail
        mov     ah, 2                   ; 'A' at the top left, colour 15
        xor     bx, bx
        xor     dx, dx
        int     10h
        mov     ax, 0E41h
        mov     bx, 000Fh
        int     10h
        mov     ah, 3
        xor     bx, bx
        int     10h
        cmp     dx, 0001h               ; the cursor moved on
        mov     al, 6
        jne     gfail
        mov     byte [es:199 * 320], 0AAh   ; marker
        mov     si, msg_ready13
        call    e9
        call    getkey
        mov     ax, 3                   ; DOSPRMPT clicked at pixel 160, 50
        int     33h
        cmp     cx, 320
        mov     al, 7
        jne     gfail
        cmp     dx, 50
        jne     gfail
        mov     ax, 5                   ; the left button was pressed once
        xor     bx, bx
        int     33h
        cmp     bx, 1
        mov     al, 8
        jne     gfail
        xor     ax, ax                  ; reset: no handler, cursor hidden
        int     33h

        ; ------------------------------------------------ mode 12h
        mov     ax, 0012h
        int     10h
        push    0A000h
        pop     es
        mov     dx, 3CEh
        mov     ax, 0F01h               ; set/reset on all planes
        out     dx, ax
        mov     ax, 0400h               ; colour 4
        out     dx, ax
        xor     di, di                  ; rows 0-99
        mov     cx, 100 * 80
        rep     stosb
        mov     ax, 0001h
        out     dx, ax
        mov     ax, 1803h               ; XOR: row 50 becomes colour 4 ^ 15 = 11
        out     dx, ax
        mov     di, 50 * 80
        mov     cx, 80
.xor:   mov     al, [es:di]
        mov     byte [es:di], 0FFh
        inc     di
        loop    .xor
        mov     ax, 0003h
        out     dx, ax
        mov     ax, 0F008h              ; write mode 2, bit mask F0h: row 200
        out     dx, ax
        mov     ax, 0205h
        out     dx, ax
        mov     di, 200 * 80
        mov     cx, 80
.wm2:   mov     al, [es:di]
        mov     byte [es:di], 9
        inc     di
        loop    .wm2
        mov     ax, 0FF08h
        out     dx, ax
        mov     ax, 0105h               ; write mode 1: rows 0-9 to 300-309
        out     dx, ax
        push    ds
        push    es
        pop     ds
        xor     si, si
        mov     di, 300 * 80
        mov     cx, 10 * 80
        rep     movsb
        pop     ds
        mov     ax, 0805h               ; read mode 1: colour 4 on row 10, not on 150
        out     dx, ax
        mov     ax, 0402h
        out     dx, ax
        mov     ax, 0F07h
        out     dx, ax
        mov     al, [es:10 * 80]
        cmp     al, 0FFh
        mov     al, 9
        jne     gfail
        mov     al, [es:150 * 80]
        test    al, al
        mov     al, 10
        jne     gfail
        mov     ax, 0005h
        out     dx, ax
        mov     ax, 0204h               ; read map 2 (red) on row 10
        out     dx, ax
        mov     al, [es:10 * 80 + 5]
        cmp     al, 0FFh
        mov     al, 11
        jne     gfail
        mov     ax, 0004h
        out     dx, ax
        ; a file read straight into video memory: DOS (the kernel's file
        ; system) stores the bytes, not this program's instructions
        mov     dx, 3C4h
        mov     ax, 0802h               ; plane 3 alone
        out     dx, ax
        mov     ax, 3D00h
        mov     dx, hd_name             ; on the kernel's own disk, if there
        int     21h
        jnc     .opened
        mov     ax, 3D00h
        mov     dx, own_name
        int     21h
        jc      .nofile
.opened:
        mov     bx, ax
        mov     dx, fbuf                ; its first bytes, read the usual way
        mov     cx, 16
        mov     ah, 3Fh
        int     21h
        mov     [fcount], ax
        mov     ax, 4200h
        xor     cx, cx
        xor     dx, dx
        int     21h
        push    ds
        push    es
        pop     ds
        mov     dx, 400 * 80            ; and again to row 400
        mov     cx, 16
        mov     ah, 3Fh
        int     21h
        pop     ds
        push    ax
        mov     ah, 3Eh
        int     21h
        pop     ax
        cmp     ax, [fcount]
        mov     al, 13
        jne     gfail
        mov     dx, 3CEh
        mov     ax, 0304h               ; read plane 3: the file's first bytes
        out     dx, ax
        mov     si, fbuf
        mov     di, 400 * 80
        mov     cx, [fcount]
        jcxz    .fdone
.fcmp:  mov     al, [es:di]
        cmp     al, [si]
        mov     al, 13
        jne     gfail
        mov     byte [es:di], 0         ; and the row is empty again
        inc     si
        inc     di
        loop    .fcmp
.fdone: mov     ax, 0004h               ; plane 0 was not written
        out     dx, ax
        mov     al, [es:400 * 80]
        test    al, al
        mov     al, 13
        jne     gfail
        ; the same read with all four planes on, over planes that differ
        ; (Dangerous Dave 2 loads its levels into video memory this way)
        mov     ax, 3D00h
        mov     dx, hd_name
        int     21h
        jnc     .opened2
        mov     ax, 3D00h
        mov     dx, own_name
        int     21h
        jnc     .opened2
        mov     al, 19                  ; (not before the jump: AX is the handle)
        jmp     gfail
.opened2:
        mov     [handle], ax
        mov     cx, [fcount]
        mov     bp, rd_file
        call    planes4
        mov     al, 19
        jne     gfail
        mov     bx, [handle]
        mov     ah, 3Eh
        int     21h
        ; and from a CD, if there is one: a file (the redirector) and a
        ; sector (MSCDEX)
.cd:    mov     ax, 3D00h
        mov     dx, cd_name
        int     21h
        jnc     .cdopen
        inc     byte [cd_name]
        cmp     byte [cd_name], 'I'
        jb      .cd
        jmp     .nofile
.cdopen:
        mov     [handle], ax
        mov     bx, ax
        mov     dx, fbuf
        mov     cx, 2048
        mov     ah, 3Fh
        int     21h
        mov     cx, ax
        mov     bp, rd_file
        call    planes4
        mov     al, 21
        jne     gfail
        mov     bx, [handle]
        mov     ah, 3Eh
        int     21h
        push    es
        push    ds
        pop     es
        mov     bx, fbuf
        call    rd_sector
        pop     es
        mov     al, 22
        jc      gfail
        mov     bp, rd_sector
        mov     cx, 2048
        call    planes4
        mov     al, 22
        jne     gfail
        mov     si, msg_cd
        call    e9
.nofile:
        mov     dx, 3C4h
        mov     ax, 0F02h
        out     dx, ax
        mov     ah, 2                   ; 'B' in yellow at the top left
        xor     bx, bx
        xor     dx, dx
        int     10h
        mov     ax, 0E42h
        mov     bx, 000Eh
        int     10h
        mov     ax, 0C0Fh               ; (639, 479) white
        mov     cx, 639
        mov     dx, 479
        int     10h
        mov     ah, 0Dh
        int     10h
        cmp     al, 15
        mov     al, 12
        jne     gfail
        mov     ax, 0C0Dh               ; marker: (0, 479) colour 13
        xor     cx, cx
        mov     dx, 479
        int     10h
        mov     si, msg_ready12
        call    e9
        call    getkey

        ; ------------------------------------------------ mode X
        mov     ax, 0013h
        int     10h
        mov     dx, 3C4h
        mov     ax, 0604h               ; chain-4 off
        out     dx, ax
        mov     dx, 3D4h
        mov     ax, 0014h               ; no doubleword mode
        out     dx, ax
        mov     ax, 0E317h              ; byte mode
        out     dx, ax
        mov     dx, 3C4h
        mov     ax, 0F02h               ; clear all four planes
        out     dx, ax
        push    0A000h
        pop     es
        xor     di, di
        xor     ax, ax
        mov     cx, 8000h
        rep     stosw
        mov     ax, 0202h               ; plane 1: pixel (5, 3)
        out     dx, ax
        mov     byte [es:3 * 80 + 1], 2Ch
        mov     ax, 0402h               ; plane 2: pixel (6, 3)
        out     dx, ax
        mov     byte [es:3 * 80 + 1], 2Dh
        mov     ax, 0102h               ; plane 0: marker (0, 199)
        out     dx, ax
        mov     byte [es:199 * 80], 0ABh
        mov     si, msg_readyx
        call    e9
        call    getkey

        mov     ax, 0003h
        int     10h

        ; ------------------------------------------------ 3DAh and CR0
        ; The vertical retrace bit follows the clock (kernel/vm.c): a
        ; quick run of reads sees it change a few times, not on every
        ; read, and a retrace comes within three BIOS ticks.
        mov     dx, 3DAh
        xor     bx, bx
        mov     cx, 2000
        in      al, dx
        and     al, 8
        mov     ah, al
.rd:    in      al, dx
        and     al, 8
        cmp     al, ah
        je      .same
        inc     bx
        mov     ah, al
.same:  loop    .rd
        cmp     bx, 100
        mov     al, 14
        jae     gfail
        push    40h
        pop     es
        mov     si, [es:6Ch]
.wait:  in      al, dx
        test    al, 8
        jnz     .seen
        mov     ax, [es:6Ch]
        sub     ax, si
        cmp     ax, 3
        jb      .wait
        mov     al, 15
        jmp     gfail
.seen:
        ; MOV EAX,CR0 in V86 mode (kernel/v86.c): PE is set
        mov     eax, cr0
        test    al, 1
        mov     al, 16
        jz      gfail

        ; the VBE window function (4F01h's WinFuncPtr) leaves IF as it
        ; was (kernel/vm.c, vbe_int10): bank 0 of window A
        push    ds
        pop     es
        mov     ax, 4F01h
        mov     cx, 0101h
        mov     di, vbuf
        int     10h
        cmp     ax, 004Fh
        jne     .novbe
        mov     eax, [vbuf + 0Ch]
        test    eax, eax
        jz      .novbe
        mov     [winfunc], eax
        xor     bx, bx
        xor     dx, dx
        sti
        call    far [winfunc]
        pushf
        pop     ax
        test    ah, 2
        mov     al, 17
        jz      gfail
.novbe:

        ; the text mode's VGA registers read back what was written (an
        ; EGA's cannot: MK3's installer tells the two apart so)
        mov     dx, 3CEh
        mov     al, 08h                 ; bit mask
        out     dx, al
        inc     dx
        mov     al, 5Ah
        out     dx, al
        dec     dx
        in      al, dx
        mov     ah, al
        inc     dx
        in      al, dx
        mov     bl, al
        mov     al, 0FFh
        out     dx, al
        cmp     ah, 08h
        mov     al, 18
        jne     gfail
        cmp     bl, 5Ah
        jne     gfail

        mov     si, msg_pass
        call    print
        xor     al, al
        jmp     finish

; a failure in a graphics mode: text mode first, so the message shows
gfail:
        push    ax
        mov     ax, 0003h
        int     10h
        pop     ax
        mov     ah, 0
        mov     si, ax
        shl     si, 1
        mov     si, [fails + si]
        jmp     fail

; CX bytes read by BP to ES:BX with all planes on, where plane 0 already
; holds them (they are in fbuf) and plane 1 FFh: every byte must still
; reach plane 1. ZF: they did. The rows are empty again.
planes4:
        mov     [count], cx
        mov     dx, 3C4h
        mov     ax, 0102h
        out     dx, ax
        mov     si, fbuf
        mov     di, 410 * 80
        rep     movsb
        mov     ax, 0202h
        out     dx, ax
        mov     di, 410 * 80
        mov     cx, [count]
        mov     al, 0FFh
        rep     stosb
        mov     ax, 0F02h
        out     dx, ax
        mov     bx, 410 * 80
        mov     cx, [count]
        call    bp
        mov     dx, 3CEh
        mov     ax, 0104h               ; read plane 1
        out     dx, ax
        mov     si, fbuf
        mov     di, 410 * 80
        mov     cx, [count]
        jcxz    .same
.cmp:   mov     al, [es:di]             ; (CMPSB there takes the VM full screen)
        cmp     al, [si]
        jne     .diff
        inc     si
        inc     di
        loop    .cmp
.same:  cmp     al, al
.diff:  pushf
        mov     ax, 0004h
        out     dx, ax
        mov     di, 410 * 80
        mov     cx, [count]
        xor     al, al
        rep     stosb
        popf
        ret

; the start of the file [handle], CX bytes, to ES:BX
rd_file:
        push    cx
        push    bx
        mov     bx, [handle]
        mov     ax, 4200h
        xor     cx, cx
        xor     dx, dx
        int     21h
        pop     dx
        pop     cx
        push    ds
        push    es
        mov     bx, [handle]
        pop     ds
        mov     ah, 3Fh
        int     21h
        pop     ds
        ret

; the CD's volume descriptor, sector 16, to ES:BX (MSCDEX); CF on an error
rd_sector:
        mov     ax, 1508h
        movzx   cx, byte [cd_name]
        sub     cx, 'A'
        xor     si, si
        mov     di, 16
        mov     dx, 1
        int     2Fh
        ret

; a key (DOSPRMPT types one when it has checked the picture)
getkey:
        xor     ax, ax
        int     16h
        ret

; DS:SI -> port E9h only (the screen is graphics)
e9:     push    ax
.n:     lodsb
        test    al, al
        jz      .e
        out     0E9h, al
        jmp     .n
.e:     pop     ax
        ret

%include "common.inc"

fails   dw      0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14, f15, f16, f17, f18, f19, f20, f21, f22
f1      db      "GFXTEST: FAIL 1: mode 4 not set", 13, 10, 0
f2      db      "GFXTEST: FAIL 2: mode 4 pixel read", 13, 10, 0
f3      db      "GFXTEST: FAIL 3: no mouse in mode 13h", 13, 10, 0
f4      db      "GFXTEST: FAIL 4: DAC read back", 13, 10, 0
f5      db      "GFXTEST: FAIL 5: mode 13h pixel read", 13, 10, 0
f6      db      "GFXTEST: FAIL 6: teletype cursor", 13, 10, 0
f7      db      "GFXTEST: FAIL 7: mouse position is not 320, 50", 13, 10, 0
f8      db      "GFXTEST: FAIL 8: left press count", 13, 10, 0
f9      db      "GFXTEST: FAIL 9: colour compare did not match", 13, 10, 0
f10     db      "GFXTEST: FAIL 10: colour compare matched", 13, 10, 0
f11     db      "GFXTEST: FAIL 11: read map", 13, 10, 0
f12     db      "GFXTEST: FAIL 12: mode 12h pixel read", 13, 10, 0
f13     db      "GFXTEST: FAIL 13: file read into planar video memory", 13, 10, 0
f14     db      "GFXTEST: FAIL 14: 3DAh retrace bit changes on every read", 13, 10, 0
f15     db      "GFXTEST: FAIL 15: no vertical retrace in 3 ticks", 13, 10, 0
f16     db      "GFXTEST: FAIL 16: MOV EAX,CR0 gave no PE", 13, 10, 0
f17     db      "GFXTEST: FAIL 17: the VBE window function turned interrupts off", 13, 10, 0
f18     db      "GFXTEST: FAIL 18: VGA registers do not read back in text mode", 13, 10, 0
f19     db      "GFXTEST: FAIL 19: file read into four planes", 13, 10, 0
f20     db      "GFXTEST: FAIL 20: text display page 1", 13, 10, 0
f21     db      "GFXTEST: FAIL 21: file on a CD read into four planes", 13, 10, 0
f22     db      "GFXTEST: FAIL 22: CD sector read into four planes", 13, 10, 0
winfunc     dd  0
vbuf        times 256 db 0
hd_name     db  "C:\HDTEST.TXT", 0
own_name    db  "GFXTEST.COM", 0
cd_name     db  "D:\CDTEST.TXT", 0
fcount      dw  0
count       dw  0
handle      dw  0

msg_start   db  "GFXTEST: graphics in a DOS window", 13, 10, 0
msg_cd      db  "GFXTEST: a CD's file and sector read into four planes", 13, 10, 0
msg_ready4  db  "GFXTEST: mode 4 READY", 13, 10, 0
msg_ready13 db  "GFXTEST: mode 13h READY", 13, 10, 0
msg_ready12 db  "GFXTEST: mode 12h READY", 13, 10, 0
msg_readyx  db  "GFXTEST: mode X READY", 13, 10, 0
msg_pass    db  "GFXTEST: PASS", 13, 10, 0

        section .bss
fbuf    resb    2048
