; DOSHANG.COM - a DOS program that never ends, for DOSCYCLE and DRUNTEST:
; they end its DOS window from outside (TerminateProcess) and look whether
; the DOS machine, its memory and its file went too. It takes 256 KiB of
; XMS memory, keeps C:\DOSHANG.DAT open for itself alone (the file says
; that it runs) and then, by the letter it is started with:
;   K  waits for a key inside DOS (INT 21h AH=08h), again and again
;   S  loops outside DOS
;   G  the same as S in graphics mode 13h
;   F  the same in VESA mode 101h, which takes the full screen
;   D  loops as a 32-bit DPMI client
;   P  is its own parent, as the first shell of a machine, which DOS does
;      not end on its own
; Exit code (it could not start): 1 no XMS, 2 no file, 3 no DPMI.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16
        org     100h

start:
        cld
        mov     sp, stack_top
        mov     bx, (stack_top - $$ + 100h + 15) / 16
        mov     ah, 4Ah                 ; the rest is free for the DPMI host
        int     21h
        mov     si, 81h
.arg:   lodsb
        cmp     al, ' '
        je      .arg
        and     al, 0DFh
        mov     [mode], al

        mov     ax, 4310h
        int     2Fh
        mov     [xms], bx
        mov     [xms+2], es
        push    cs
        pop     es
        mov     ah, 09h
        mov     dx, 256
        call    far [xms]
        cmp     ax, 1
        mov     al, 1
        jne     fail

        mov     ah, 3Ch
        xor     cx, cx
        mov     dx, file
        int     21h
        mov     bx, ax
        mov     al, 2
        jc      fail
        mov     ah, 3Eh
        int     21h
        mov     ax, 3D12h               ; read and write, nobody else
        mov     dx, file
        int     21h
        mov     al, 2
        jc      fail

        mov     al, [mode]
        cmp     al, 'K'
        je      keys
        cmp     al, 'G'
        je      graphics
        cmp     al, 'F'
        je      full
        cmp     al, 'D'
        je      dpmi
        cmp     al, 'P'
        jne     spin
        mov     [16h], cs
spin:   jmp     spin

keys:   mov     ah, 08h
        int     21h
        jmp     keys

graphics:
        mov     ax, 13h
        int     10h
        jmp     spin

full:   mov     ax, 4F02h
        mov     bx, 101h
        int     10h
        jmp     spin

dpmi:   mov     ax, 1687h
        int     2Fh
        test    ax, ax
        mov     al, 3
        jnz     fail
        mov     [entry], di
        mov     [entry+2], es
        mov     bx, si                  ; its private data
        mov     ah, 48h
        int     21h
        mov     al, 3
        jc      fail
        mov     es, ax
        mov     ax, 1
        call    far [entry]
        jnc     spin                    ; protected mode now
        mov     al, 3

fail:   mov     ah, 4Ch
        int     21h

file:   db      'C:\DOSHANG.DAT', 0
        align   4
mode:   db      0
        align   4
xms:    dd      0
entry:  dd      0
        align   16
stack:  times   512 db 0
stack_top:
