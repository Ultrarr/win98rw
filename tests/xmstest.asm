; XMSTEST.COM - checks the XMS 3.0 driver built into the win98rw kernel:
; detection through INT 2Fh, version, allocate/move/lock/free, and the HMA
; with virtual A20 switching.
; Usage: XMSTEST [/T]. Exit code = number of the failed check, 0 = pass.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16
        org     100h

%macro CHECK 2          ; condition-code-to-fail, check number
        mov     al, %2
        mov     si, msg_f%2
        j%1     fail
%endmacro

start:
        cld
        call    parse_args
        mov     si, msg_banner
        call    print

        mov     ax, 4300h               ; 1: driver present
        int     2Fh
        cmp     al, 80h
        CHECK   ne, 1
        mov     ax, 4310h               ; entry point
        int     2Fh
        mov     [xms], bx
        mov     [xms+2], es
        push    cs
        pop     es

        xor     ah, ah                  ; 2: version 3.x with HMA
        call    far [xms]
        cmp     ah, 3
        CHECK   ne, 2
        cmp     dx, 1
        CHECK   ne, 2

        mov     ah, 08h                 ; 3: at least 1 MiB free
        call    far [xms]
        mov     [free0], dx
        cmp     ax, 1024
        CHECK   b, 3

        mov     ah, 09h                 ; 4: allocate 1 MiB
        mov     dx, 1024
        call    far [xms]
        cmp     ax, 1
        CHECK   ne, 4
        mov     [hnd], dx

        mov     di, buf                 ; 5: move there and back
        mov     cx, 4096
        mov     al, 11h
.fill:  stosb
        add     al, 53
        loop    .fill
        mov     word [mv_dhandle], dx
        mov     word [mv_shandle], 0
        mov     word [mv_soff], buf
        mov     word [mv_soff+2], cs
        mov     dword [mv_doff], 1024*1024 - 4096
        mov     ah, 0Bh
        mov     si, mvs
        call    far [xms]
        cmp     ax, 1
        CHECK   ne, 5
        mov     ax, [hnd]
        mov     [mv_shandle], ax
        mov     dword [mv_soff], 1024*1024 - 4096
        mov     word [mv_dhandle], 0
        mov     word [mv_doff], buf2
        mov     word [mv_doff+2], cs
        mov     ah, 0Bh
        mov     si, mvs
        call    far [xms]
        cmp     ax, 1
        CHECK   ne, 5
        mov     si, buf
        mov     di, buf2
        mov     cx, 4096
        repe    cmpsb
        CHECK   ne, 5

        mov     ah, 0Ch                 ; 6: lock gives a physical address
        mov     dx, [hnd]
        call    far [xms]
        cmp     ax, 1
        CHECK   ne, 6
        cmp     dx, 10h                 ; above 1 MiB
        CHECK   b, 6
        mov     ah, 0Dh
        mov     dx, [hnd]
        call    far [xms]
        cmp     ax, 1
        CHECK   ne, 6

        mov     ah, 0Ah                 ; 7: free returns the memory
        mov     dx, [hnd]
        call    far [xms]
        cmp     ax, 1
        CHECK   ne, 7
        mov     ah, 08h
        call    far [xms]
        cmp     dx, [free0]
        CHECK   ne, 7

        ; 8: A20 is on from the start, as under Windows 98; off ->
        ; FFFF:0020 aliases 0000:0010; on -> it does not
        mov     ah, 07h
        call    far [xms]
        cmp     ax, 1
        CHECK   ne, 8
        mov     ah, 04h                 ; global disable
        call    far [xms]
        mov     ah, 07h
        call    far [xms]
        test    ax, ax
        CHECK   nz, 8
        push    ds
        xor     ax, ax
        mov     ds, ax
        mov     bl, [10h]
        mov     ax, 0FFFFh
        mov     es, ax
        mov     byte [ds:10h], 5Ah
        cmp     byte [es:20h], 5Ah
        pop     ds
        CHECK   ne, 8
        mov     ah, 05h                 ; local enable
        call    far [xms]
        mov     ah, 07h
        call    far [xms]
        cmp     ax, 1
        CHECK   ne, 8
        push    ds
        xor     ax, ax
        mov     ds, ax
        mov     byte [es:20h], 0A5h
        cmp     byte [ds:10h], 5Ah      ; low memory untouched
        mov     [ds:10h], bl
        pop     ds
        CHECK   ne, 8
        mov     ah, 06h                 ; local disable
        call    far [xms]
        mov     ah, 03h                 ; global enable
        call    far [xms]
        push    cs
        pop     es

        mov     ah, 01h                 ; 9: HMA request/release
        mov     dx, 0FFFFh
        call    far [xms]
        cmp     ax, 1
        CHECK   ne, 9
        mov     ah, 02h
        call    far [xms]
        cmp     ax, 1
        CHECK   ne, 9

        mov     ah, 09h                 ; 10: growing a block past free memory fails
        mov     dx, 64
        call    far [xms]
        cmp     ax, 1
        CHECK   ne, 10
        mov     [hnd], dx
        mov     ah, 88h                 ; all free memory (08h stops at 32767 KiB)
        call    far [xms]
        mov     ebx, edx
        add     ebx, 1024
        mov     ah, 8Fh
        mov     dx, [hnd]
        call    far [xms]
        test    ax, ax
        CHECK   nz, 10
        cmp     bl, 0A0h
        CHECK   ne, 10
        mov     ah, 0Fh                 ; the block is as it was and can still grow
        mov     bx, 128
        mov     dx, [hnd]
        call    far [xms]
        cmp     ax, 1
        CHECK   ne, 10
        mov     ah, 0Ah
        mov     dx, [hnd]
        call    far [xms]
        cmp     ax, 1
        CHECK   ne, 10
        mov     ah, 08h
        call    far [xms]
        cmp     dx, [free0]
        CHECK   ne, 10

        mov     si, msg_pass
        call    print
        xor     al, al
        jmp     finish

%include "common.inc"

msg_banner db 'XMSTEST', 13, 10, 0
msg_f1     db 'FAIL 1: no XMS driver on INT 2Fh', 13, 10, 0
msg_f2     db 'FAIL 2: wrong XMS version', 13, 10, 0
msg_f3     db 'FAIL 3: less than 1 MiB free', 13, 10, 0
msg_f4     db 'FAIL 4: allocation failed', 13, 10, 0
msg_f5     db 'FAIL 5: move/compare failed', 13, 10, 0
msg_f6     db 'FAIL 6: lock/unlock failed', 13, 10, 0
msg_f7     db 'FAIL 7: free failed or leaked', 13, 10, 0
msg_f8     db 'FAIL 8: A20/HMA switching wrong', 13, 10, 0
msg_f9     db 'FAIL 9: HMA request/release failed', 13, 10, 0
msg_f10    db 'FAIL 10: resize past free memory', 13, 10, 0
msg_pass   db 'XMSTEST: PASS', 13, 10, 0
           align 4
xms        dd 0
free0      dw 0
hnd        dw 0
mvs:
mv_len     dd 4096
mv_shandle dw 0
mv_soff    dd 0
mv_dhandle dw 0
mv_doff    dd 0
buf        equ 1000h
buf2       equ 2000h
