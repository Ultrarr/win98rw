; DONE.COM - last line of the test AUTOEXEC: powers QEMU off with success.
; SPDX-License-Identifier: GPL-2.0-or-later
        bits    16
        org     100h
        mov     ah, 0Dh                 ; disk reset: write the caches out, as a shutdown does
        int     21h
        mov     si, msg
.n:     lodsb
        test    al, al
        jz      .e
        out     0E9h, al
        jmp     .n
.e:     xor     al, al
        out     0F4h, al                ; isa-debug-exit: status 1 = success
        mov     ax, 4C00h
        int     21h
msg     db 'ALL TESTS DONE', 13, 10, 0
