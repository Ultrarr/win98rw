; GFXTEST.COM - graphics in a DOS window (kernel/vvga.c).
; DOSPRMPT /T types GFXTEST /T in its window and plays the user. This
; program selects text page 1 and back, polls the keyboard, then draws in
; steps with a marker and a wait for a key. DOSPRMPT reads the picture
; the window shows (W98RW_DosVmGraphics) and checks it:
;   mode 4    CGA memory written directly and with the BIOS
;   mode 13h  linear memory, the DAC through the ports and the BIOS, BIOS
;             pixels and teletype; the mouse: DOSPRMPT clicks at picture
;             pixel 160, 50 and this program checks INT 33h's 320, 50
;             and the default pointer on the full screen
;   mode 12h  the VGA's write modes 0 (set/reset, XOR), 1 (latch copy)
;             and 2, read mode 1 (colour compare) and plane reads, a file
;             read by DOS straight into video memory (one plane, then all four;
;             from a CD too when the drive has cd.iso), the BIOS; DOSPRMPT takes
;             it full screen and back (Alt+Enter) and checks the picture
;             survived, then copies a block of it
;   mode X    chain-4 turned off: planar 256 colours; the string
;             instructions with REP, page crossings and overlaps, shifts
;   mode 0Fh  planes 0 and 2, the CRTC at 3B4h
;   mode 0Dh  a split screen (line compare) and pixel panning
;   mode X    drawn from protected mode (DPMI): full screen first, and
;             after DOSPRMPT's Alt+Enter in the window
; Then text mode 3 again: the vertical retrace bit of 3DAh follows the
; clock, MOV EAX,CR0 works in V86 mode, the VBE window function keeps
; interrupts on, the VGA registers read back, and GFXTEST: PASS.
; Usage: GFXTEST [/T] [/R for the full-screen rotate checks alone]
;
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16
        org     100h

start:
        cld
        call    parse_args
        mov     si, 81h
        movzx   cx, byte [80h]
.arg:   jcxz    .normal
        lodsb
        or      al, 20h
        cmp     al, 'r'
        jne     .next
        cmp     byte [si - 2], '/'
        je      reference
.next:  loop    .arg
.normal:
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

        ; a program that empties the key buffer hears "no key" in the end,
        ; though the desktop always has work (Flashback does this first)
.flush: mov     ah, 1
        int     16h
        jz      .flushed
        xor     ax, ax
        int     16h
        jmp     .flush
.flushed:

        ; ------------------------------------------------ mode 4
        mov     ax, 0004h
        int     10h
        call    check_cell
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
        call    check_cell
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

        call    check_pointer
        mov     ax, 0003h
        int     10h
        mov     si, msg_pointer
        call    print
        call    getkey                  ; back in the window

        ; Also check the 14-row font before switching to 16 rows.
        mov     ax, 0010h
        int     10h
        call    check_cell

        ; ------------------------------------------------ mode 12h
        mov     ax, 0012h
        int     10h
        call    check_cell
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
        call    rotates
        jne     gfail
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
        call    mode_x
        call    clear_x
        call    strings
        jne     gfail
        call    clear_x
        call    rotates
        jne     gfail
        mov     dx, 3C4h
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

        ; ------------------------------------------------ mode 0Fh
        mov     ax, 000Fh
        int     10h
        push    40h
        pop     es
        cmp     word [es:63h], 3B4h
        mov     al, 23
        jne     gfail
        push    0A000h
        pop     es
        mov     dx, 3C4h
        mov     ax, 0102h               ; plane 0 alone, plane 2, both
        out     dx, ax
        mov     byte [es:0], 0FFh
        mov     ax, 0402h
        out     dx, ax
        mov     byte [es:1], 0FFh
        mov     ax, 0502h
        out     dx, ax
        mov     byte [es:2], 0FFh
        mov     byte [es:349 * 80 + 79], 0FFh   ; marker (639, 349)
        mov     si, msg_ready0f
        call    e9
        call    getkey

        ; ------------------------------------------------ split and panning
        mov     ax, 000Dh
        int     10h
        call    check_cell
        mov     dx, 3CEh
        mov     ax, 0205h               ; write mode 2
        out     dx, ax
        xor     di, di                  ; row n: 8 pixels of colour 15, then n & 7
        xor     bl, bl
.srow:  mov     byte [es:di], 15
        inc     di
        mov     al, bl
        and     al, 7
        mov     cx, 39
        rep     stosb
        inc     bl
        cmp     bl, 220
        jb      .srow
        mov     dx, 3D4h
        mov     ax, ((60 * 40) & 0FF00h) | 0Ch  ; the picture starts at row 60
        out     dx, ax
        mov     ax, (((60 * 40) & 0FFh) << 8) | 0Dh
        out     dx, ax
        mov     al, 7                   ; line compare 299: row 0 from line 150 on
        mov     ah, 0EFh                ; (each line is shown twice; bit 8 set)
        mov     bh, 10h
        call    rmw
        mov     al, 9
        mov     ah, 0BFh
        mov     bh, 0
        call    rmw
        mov     ax, ((299 & 0FFh) << 8) | 18h
        out     dx, ax
        mov     dx, 3DAh
        in      al, dx
        mov     dx, 3C0h
        mov     al, 30h                 ; no panning below the split
        out     dx, al
        mov     al, 21h
        out     dx, al
        mov     al, 33h                 ; 3 pixels to the left
        out     dx, al
        mov     al, 3
        out     dx, al
        mov     byte [es:49 * 40 + 39], 14      ; marker (319, 199)
        mov     si, msg_readysp
        call    e9
        call    getkey

        ; ------------------------------------------------ protected mode
        call    pmdraw
        jne     gfail

        mov     ax, 0003h
        int     10h

        ; The SE window remembers the pan value without shifting the text.
        mov     cl, 4
        call    text_pan
        mov     cl, 7
        call    text_pan
        mov     cl, 8                   ; normal nine-dot text
        call    text_pan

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

text_pan:
        mov     dx, 3DAh
        in      al, dx
        mov     dx, 3C0h
        mov     al, 33h
        out     dx, al
        mov     al, cl
        out     dx, al
        inc     dx
        in      al, dx
        cmp     al, cl
        mov     al, 31
        jne     gfail
        ret

; Windows 98 SE, full screen. The default pointer covers 96 pixels
; at the centre and one at the bottom right. Hiding restores the screen.
check_pointer:
        push    0A000h
        pop     es
        xor     di, di
        mov     ax, 0303h
        mov     cx, 32000
        rep     stosw
        mov     ax, 4
        mov     cx, 321
        mov     dx, 100
        int     33h
        mov     ax, 1
        int     33h
        mov     ax, 3
        int     33h
        cmp     cx, 320
        jne     .bad
        cmp     dx, 100
        jne     .bad
        call    .count
        cmp     ax, 96
        jne     .bad
        cmp     byte [es:100 * 320 + 160], 0
        jne     .bad
        cmp     byte [es:101 * 320 + 161], 15
        jne     .bad
        mov     ax, 4                   ; move while visible
        mov     cx, 639
        mov     dx, 199
        int     33h
        call    .count
        cmp     ax, 1
        jne     .bad
        cmp     byte [es:63999], 0
        jne     .bad
        mov     ax, 2
        int     33h
        call    .count
        test    ax, ax
        jnz     .bad
        ret
.bad:   mov     al, 30
        jmp     gfail
.count: xor     di, di
        xor     ax, ax
        mov     cx, 64000
.loop:  cmp     byte [es:di], 3
        je      .next
        inc     ax
.next:  inc     di
        loop    .loop
        ret

; INT 10h AH=08h in a graphics window on Windows 98 SE. Check the
; pixels at a nonzero cursor, including a glyph from the high font.
check_cell:
        pusha
        push    es
        push    40h
        pop     es
        xor     bx, bx
        mov     dx, 0203h
        mov     ah, 02h
        int     10h
        mov     ax, 08FFh
        int     10h
        test    ax, ax
        jnz     .bad
        cmp     byte [es:49h], 13h
        jne     .high
        mov     ax, 0941h               ; bit 7 is colour, not XOR
        mov     bl, 0E3h
        mov     cx, 1
        int     10h
        mov     ah, 08h
        int     10h
        cmp     ax, 0E341h
        jne     .bad
.high:  mov     ax, 0980h
        mov     bl, 1
        mov     cx, 1
        int     10h
        mov     ah, 08h
        int     10h
        cmp     ax, 0180h
        jne     .bad
        mov     ax, 0941h
        mov     bl, 3
        int     10h
        mov     ah, 08h
        int     10h
        cmp     ax, 0341h
        jne     .bad
        mov     dx, [es:85h]            ; change one pixel outside the A
        add     dx, dx
        mov     cx, 24
        mov     ax, 0C01h
        int     10h
        mov     ah, 08h
        int     10h
        test    ax, ax
        jnz     .bad
        mov     ah, 03h
        int     10h
        cmp     dx, 0203h
        jne     .bad
        mov     ax, 0920h               ; clear the cell and reset the cursor
        mov     cx, 1
        int     10h
        xor     dx, dx
        mov     ah, 02h
        int     10h
        pop     es
        popa
        ret
.bad:   mov     al, 29
        jmp     gfail

; CRTC register AL of the CRTC at DX: AND AH, OR BH
rmw:    out     dx, al
        inc     dx
        in      al, dx
        and     al, ah
        or      al, bh
        out     dx, al
        dec     dx
        ret

; Compare register and planar memory forms, including the flags the
; instruction leaves alone. OF is defined only for a single bit.
%macro rotate 5
%rep 2
        mov     ebx, 894140C1h
        mov     dword [es:di], ebx
        mov     cl, %4
        cmp     ax, ax
%if carry
        stc
%endif
        %1      %3, %5
        pushf
        cmp     ax, ax
%if carry
        stc
%endif
        %1      %2 [es:di], %5
        pushf
        pop     dx
        pop     ax
        xor     ax, dx
%if %4 == 1
        test    ax, 08D5h               ; OF SF ZF AF PF CF
%else
        test    ax, 00D5h
%endif
        jnz     .bad
        cmp     [es:di], ebx            ; also check the neighbouring bytes
        jne     .bad
%assign carry 1 - carry
%endrep
%endmacro

; ES maps A000h. With all four planes enabled and no set/reset, each
; byte gives eight pixels in mode 12h, four in mode X. Leave two markers.
rotates:
        mov     di, 120 * 80
%macro direction 1
%assign carry 0
        rotate  %1, byte, bl, 1, 1
        rotate  %1, word, bx, 1, cl
        rotate  %1, dword, ebx, 1, 1
        rotate  %1, byte, bl, 9, cl
        rotate  %1, word, bx, 17, 17
        rotate  %1, dword, ebx, 31, cl
        rotate  %1, byte, bl, 32, 32
        rotate  %1, word, bx, 5, 5
        rotate  %1, dword, ebx, 0, cl
%endmacro
        direction rcl
        direction rcr
        mov     dword [es:di], 41C0h
        stc
        rcl     byte [es:di], 1
        clc
        rcr     byte [es:di + 1], 1
        cmp     word [es:di], 2081h
        jne     .bad
        xor     ax, ax
        ret
.bad:   mov     al, 28
        test    al, al
        ret

; /R runs the very same checks on the card before W98RW starts.
reference:
        mov     ax, 0012h
        int     10h
        push    0A000h
        pop     es
        call    rotates
        jne     gfail
        call    mode_x
        call    rotates
        jne     gfail
        mov     ax, 0003h
        int     10h
        mov     si, msg_rot
        call    print
        xor     al, al
        jmp     finish

mode_x:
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
        push    0A000h
        pop     es
        ret

; the first 64 KiB of all four planes empty (ES = A000h)
clear_x:
        mov     dx, 3C4h
        mov     ax, 0F02h
        out     dx, ax
        xor     di, di
        xor     ax, ax
        mov     cx, 8000h
        rep     stosw
        ret

; String instructions with REP and shifts on planar memory (ES = A000h, mode
; X, all planes on): what the kernel does a page at a time (string_run) must
; look like the CPU's work on the card. ZF or the test's number in AL.
strings:
        mov     eax, 44332211h
        mov     di, 0FF3h               ; REP STOSD over a page's end, unaligned
        mov     cx, 300
        rep     stosd
        push    es
        push    ds
        pop     es
        mov     di, fbuf
        mov     cx, 300
        rep     stosd
        pop     es
        mov     ax, 0304h               ; the same bytes in plane 3
        call    gc
        mov     si, fbuf
        mov     di, 0FF3h
        mov     cx, 1200
        repe    cmpsb
        jne     .f24
        mov     al, 0                   ; and none after them
        scasb
        jne     .f24
        mov     ax, 0004h
        call    gc
        mov     di, 0FF3h               ; REPNE SCASB finds the third
        mov     al, 33h
        mov     cx, 100
        repne   scasb
        jne     .f24
        cmp     di, 0FF3h + 3
        jne     .f24
        mov     si, start               ; RAM to one plane, words, and back
        mov     di, 1FF1h
        mov     cx, 700
        mov     ax, 0202h
        call    sq
        rep     movsw
        mov     ax, 0104h
        call    gc
        push    ds
        push    es
        pop     ds
        pop     es
        mov     si, 1FF1h
        mov     di, fbuf
        mov     cx, 1400
        rep     movsb
        push    ds
        push    es
        pop     ds
        pop     es
        mov     ax, 0F02h               ; the last read left its bytes in the latches
        call    sq
        mov     ax, 0105h
        call    gc
        mov     byte [es:3000h], 0
        mov     ax, 0005h
        call    gc
        mov     al, [es:3000h]
        cmp     al, [start + 1399]
        jne     .f24
        mov     si, start
        mov     di, fbuf
        push    es
        push    ds
        pop     es
        mov     cx, 1400
        repe    cmpsb
        pop     es
        jne     .f24
        mov     ax, 0004h
        call    gc
        cmp     byte [es:1FF1h], 0      ; plane 0 was not written
        jne     .f24
        mov     byte [es:4FF0h], 5Ah    ; a latch copy one byte up fills
        mov     ax, 0105h
        call    gc
        push    ds
        push    es
        pop     ds
        mov     si, 4FF0h
        mov     di, 4FF1h
        mov     cx, 64
        rep     movsb
        mov     si, 1100h               ; copies down and, backwards, up
        mov     di, 10F0h
        mov     cx, 64
        rep     movsb
        std
        mov     si, 113Fh
        mov     di, 1144h
        mov     cx, 64
        rep     movsb
        cld
        pop     ds
        mov     ax, 0005h
        call    gc
        mov     di, 4FF0h
        mov     al, 5Ah
        mov     cx, 65
        repe    scasb
        jne     .f24
        cmp     byte [es:di], 0
        jne     .f24
        cmp     dword [es:10F0h], 11443322h     ; 1100h is the 10Dh-th byte of the pattern
        jne     .f24
        cmp     dword [es:1105h], 11443322h     ; what moved up came from 1100h
        jne     .f24
        mov     byte [es:6000h], 0C1h   ; shifts
        shl     byte [es:6000h], 1
        jnc     .f25
        cmp     byte [es:6000h], 82h
        jne     .f25
        ror     word [es:6000h], 4
        cmp     word [es:6000h], 2008h
        jne     .f25
        sar     byte [es:6000h], 3
        cmp     byte [es:6000h], 1
        jne     .f25
        xor     ax, ax
        ret
.f24:   mov     al, 24
        ret
.f25:   mov     al, 25
        test    al, al
        ret

gc:     mov     dx, 3CEh
        out     dx, ax
        ret
sq:     mov     dx, 3C4h
        out     dx, ax
        ret

; Mode X drawn by a 16-bit DPMI client. Its first access takes the VM full
; screen; the second half is drawn after the way back into the window, by
; the kernel's emulator. ZF or the test's number in AL.
pmdraw:
        call    mode_x
        call    clear_x
        push    es
        mov     ax, 1687h
        int     2Fh
        mov     [entry], di
        mov     [entry + 2], es
        pop     es
        test    ax, ax
        jnz     .none
        cmp     si, 800h
        ja      .none
        mov     [real_cs], cs
        mov     ax, cs                  ; the host's data: above this 64 KiB
        add     ax, 1000h
        mov     es, ax
        xor     ax, ax                  ; a 16-bit client
        call    far [entry]
        jnc     .pm
.none:  mov     al, 26
        test    al, al
        ret
.pm:    mov     ax, 0002h               ; a selector for A000h
        mov     bx, 0A000h
        int     31h
        jc      .pmfail
        mov     es, ax
        mov     ax, 0F02h
        call    sq
        xor     di, di                  ; rows 0-9: the full screen
        mov     al, 41h
        mov     cx, 10 * 80
        rep     stosb
        mov     bp, 28
        call    rotates
        jne     .back
        mov     byte [es:199 * 80], 0A1h        ; marker (0-3, 199)
        mov     si, msg_readyp1
        call    e9
        xor     ax, ax
        int     16h
        call    rotates
        jne     .back
        mov     di, 20 * 80             ; rows 20-29: the window
        mov     al, 42h
        mov     cx, 10 * 80
        rep     stosb
        add     byte [es:20 * 80], 3    ; (0-3, 20) = 45h
        mov     ebx, 21 * 80 - 8        ; 32-bit addressing: (0-3, 21) = 46h
        mov     byte [es:ebx + 8], 46h
        mov     ax, 0402h
        call    sq
        mov     si, .bytes              ; plane 2: pixels 2, 6, 10, 14 of row 22
        mov     di, 22 * 80
        movsd
        mov     bp, 27
        mov     si, .bytes
        mov     di, 22 * 80
        mov     ax, 0204h
        call    gc
        mov     cx, 4
        repe    cmpsb
        jne     .back
        cmp     byte [es:0], 41h        ; drawn full screen, came along
        jne     .back
        xor     bp, bp
        mov     ax, 0102h
        call    sq
        mov     byte [es:199 * 80], 0A2h        ; marker (0, 199)
        mov     si, msg_readyp2
        call    e9
        xor     ax, ax
        int     16h
.back:  mov     ax, 0306h               ; and back to real mode
        int     31h
        jc      .pmfail
        mov     [raw], di
        mov     [raw + 2], si
        mov     ax, [real_cs]
        mov     cx, ax
        mov     dx, ax
        mov     bx, sp
        mov     si, ax
        mov     di, .rm
        jmp     far [raw]
.rm:    mov     ax, bp
        test    ax, ax
        ret
.pmfail:
        mov     ax, 4C1Ah
        int     21h
.bytes  db      50h, 51h, 52h, 53h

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
.cmp:   mov     al, [es:di]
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

fails   dw      0, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14, f15, f16, f17, f18, f19, f20, f21, f22, f23, f24, f25, f26, f27, f28, f29, f30, f31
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
f23     db      "GFXTEST: FAIL 23: the CRTC of mode 0Fh is not at 3B4h", 13, 10, 0
f24     db      "GFXTEST: FAIL 24: string instructions on planar video memory", 13, 10, 0
f25     db      "GFXTEST: FAIL 25: shifts on planar video memory", 13, 10, 0
f26     db      "GFXTEST: FAIL 26: no DPMI", 13, 10, 0
f27     db      "GFXTEST: FAIL 27: planar video memory read from protected mode", 13, 10, 0
winfunc     dd  0
entry       dd  0
raw         dd  0
real_cs     dw  0
vbuf        times 256 db 0
hd_name     db  "C:\HDTEST.TXT", 0
own_name    db  "GFXTEST.COM", 0
cd_name     db  "D:\CDTEST.TXT", 0
fcount      dw  0
count       dw  0
handle      dw  0

f28     db      "GFXTEST: FAIL 28: rotate through carry on planar memory", 13, 10, 0
f29     db      "GFXTEST: FAIL 29: BIOS read character in graphics", 13, 10, 0
f30     db      "GFXTEST: FAIL 30: full-screen mode 13h mouse", 13, 10, 0
f31     db      "GFXTEST: FAIL 31: text panning readback", 13, 10, 0
msg_pointer db  "GFXTEST: mouse PASS", 13, 10, 0
msg_rot db      "GFXTEST: full screen RCL and RCR: PASS", 13, 10, 0
msg_start   db  "GFXTEST: graphics in a DOS window", 13, 10, 0
msg_cd      db  "GFXTEST: a CD's file and sector read into four planes", 13, 10, 0
msg_ready4  db  "GFXTEST: mode 4 READY", 13, 10, 0
msg_ready13 db  "GFXTEST: mode 13h READY", 13, 10, 0
msg_ready12 db  "GFXTEST: mode 12h READY", 13, 10, 0
msg_readyx  db  "GFXTEST: mode X READY", 13, 10, 0
msg_ready0f db  "GFXTEST: mode 0Fh READY", 13, 10, 0
msg_readysp db  "GFXTEST: split screen READY", 13, 10, 0
msg_readyp1 db  "GFXTEST: protected mode, full screen READY", 13, 10, 0
msg_readyp2 db  "GFXTEST: protected mode, window READY", 13, 10, 0
msg_pass    db  "GFXTEST: PASS", 13, 10, 0

        section .bss
fbuf    resb    2048
