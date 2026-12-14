; SERDOS.COM - a DOS program that drives COM1 itself (docs/SERIAL.md):
; its first touch of the UART's registers gives the port to it, the
; kernel stops using it. Reads the line status (not FFh: a UART is
; there), then writes a line through the transmitter by polling, which
; scripts/test-qemu.sh looks for on the far end.
; Usage: SERDOS [/T]. Exit codes: 1 no UART at 3F8h, 2 the transmitter
; never empties.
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
        mov     dx, 3FDh                ; line status: the first touch
        in      al, dx
        cmp     al, 0FFh
        mov     si, msg_f1
        mov     al, 1
        je      fail
        mov     si, line
.c:     lodsb
        test    al, al
        jz      .ok
        mov     ah, al
        mov     cx, 0FFFFh
.w:     mov     dx, 3FDh
        in      al, dx
        test    al, 20h                 ; transmitter holding register empty
        jnz     .put
        loop    .w
        mov     si, msg_f2
        mov     al, 2
        jmp     fail
.put:   mov     dx, 3F8h
        mov     al, ah
        out     dx, al
        jmp     .c
.ok:    mov     si, msg_pass
        call    print
        xor     al, al
        jmp     finish

%include "common.inc"

msg_banner db 'SERDOS', 13, 10, 0
msg_f1     db 'FAIL 1: no UART at 3F8h', 13, 10, 0
msg_f2     db 'FAIL 2: the transmitter does not empty', 13, 10, 0
msg_pass   db 'SERDOS: PASS', 13, 10, 0
line       db 'SERDOS: straight out of COM1', 13, 10, 0
