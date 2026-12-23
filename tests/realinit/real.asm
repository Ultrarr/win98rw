; The real-mode initialisation part of REALINIT.VXD and REALREF.VXD
; (docs/cleanroom/vxd-services.md, section 22): checks the registers it is
; called with and the loader's profile services on the section [REALINIT]
; of SYSTEM.INI, and hands the results over as reference data:
; 5249h in the high word, one bit for each failed check in the low one.
; With REFUSE it asks not to be loaded. Runs on Windows 98 SE as it is.
; NASM -f bin; tools/mkvxd.py --real makes it the VxD's 16-bit object.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        bits    16
        org     0

%macro  LDR 3                           ; function, section, key
        push    cs
        pop     es
        mov     ax, %1
        mov     si, %2
        mov     di, %3
        call    far [ldr]
%endmacro
%macro  FAILED 1                        ; check number
        or      word [fails], 1 << %1
%endmacro

        db      'not the start'         ; the LE header's entry point says where
start:  cmp     ax, 040Ah               ; 0: VMM version, CS = DS = ES,
        jne     .bad0                   ; no reference data yet
        test    edx, edx
        jnz     .bad0
        mov     ax, cs
        mov     bx, ds
        cmp     ax, bx
        jne     .bad0
        mov     bx, es
        cmp     ax, bx
        je      .env
.bad0:  mov     ax, cs
        mov     ds, ax
        FAILED  0
.env:   mov     [ldr], ecx
        test    si, si                  ; 1: SI = the DOS environment's segment
        jnz     .str
        FAILED  1

.str:   LDR     0, s_name, k_line      ; 2: a string, and the next line of
        jc      .bad2                   ; the same key, until there is none
        cmp     dword [es:edx], 'one'
        jne     .bad2
        mov     ax, 1
        mov     si, s_name
        mov     di, k_line
        call    far [ldr]
        jc      .bad2
        cmp     dword [es:edx], 'two'
        jne     .bad2
        mov     ax, 1
        mov     si, s_name
        mov     di, k_line
        call    far [ldr]
        jc      .none
.bad2:  FAILED  2
.none:  mov     edx, 11112222h          ; 3: no such key: CF, the default stays
        LDR     0, s_name, k_none
        jnc     .bad3
        cmp     edx, 11112222h
        je      .dev
.bad3:  FAILED  3
.dev:   xor     edx, edx                ; 4: section 0 is [386Enh]
        LDR     0, 0, k_device
        jnc     .bool
        FAILED  4
.bool:  mov     ecx, 5                  ; 5: Booleans
        LDR     3, s_name, k_on
        jc      .bad5
        inc     ecx
        jnz     .bad5
        LDR     3, s_name, k_off
        jc      .bad5
        test    ecx, ecx
        jnz     .bad5
        mov     ecx, 5
        LDR     3, s_name, k_word
        jnc     .bad5
        cmp     ecx, 5
        je      .num
.bad5:  FAILED  5
.num:   LDR     4, s_name, k_dec       ; 6: numbers
        jc      .bad6
        cmp     ecx, 1234
        jne     .bad6
        LDR     5, s_name, k_hex
        jc      .bad6
        cmp     ecx, 1Fh
        jne     .bad6
        LDR     4, s_name, k_word
        jc      .bad6
        test    ecx, ecx
        jnz     .bad6
        LDR     4, s_name, k_none
        jc      .copy
.bad6:  FAILED  6
.copy:  mov     ax, 6                   ; 7: a block for the protected-mode part
        mov     cx, block_len
        mov     dx, 2                   ; locked
        mov     si, block
        call    far [ldr]
        jc      .bad7
        cmp     eax, 0C0000000h
        ja      .done
.bad7:  FAILED  7
.done:  mov     dx, 5249h
        shl     edx, 16
        mov     dx, [fails]
        xor     bx, bx                  ; no pages to exclude,
        mov     si, instance            ; one item of instance data
%ifdef REFUSE
        mov     ax, 8001h               ; Abort_Device_Load, without a message
%else
        xor     ax, ax                  ; Device_Load_Ok
%endif
        ret

s_name  db      'REALINIT', 0
k_line  db      'Line', 0
k_none  db      'None', 0
k_device db     'device', 0
k_on    db      'On', 0
k_off   db      'Off', 0
k_word  db      'Word', 0
k_dec   db      'Dec', 0
k_hex   db      'Hex', 0
block   db      'a block of data'
block_len equ   $ - block
        align   4
ldr     dd      0
fails   dw      0
instance dw     0F0h                    ; 0040:00F0, 4 bytes (the area for programs)
        dw      40h
        dw      4
        dd      0
