; SPDX-License-Identifier: GPL-2.0-or-later
; G05: call the two VCDFSD services requested by CDFS.VXD. Report the
; control message, then EAX and flags for each call, to QEMU port E9h.
; Never dereference a returned value. See docs/cleanroom/isofs.md.
        bits    32
        section .text
        global  CDQUERY_DDB
CDQUERY_DDB:
        dd      0
        dw      0400h, 7A62h            ; SDK, test device id
        db      1, 0
        dw      0
        db      'CDQUERY '
        dd      10200000h, control      ; after VCDFSD
        times 8 dd 0
        dd      'Prev', 50h, 'Rsv1', 'Rsv2', 'Rsv3'

control:
        cmp     eax, 1                  ; Device_Init
        je      .query
        cmp     eax, 3                  ; Sys_VM_Init
        jne     .done
.query: pushad
        push    eax
        xor     ecx, ecx
        xor     edx, edx
        xor     edi, edi
        int     20h
        dd      00410000h
        pushfd
        push    eax
        int     20h
        dd      00410001h
        pushfd
        push    eax
        mov     esi, label_text
        mov     ecx, label_end - label_text
        cld
.label: lodsb
        out     0E9h, al
        loop    .label
        mov     eax, [esp + 16]
        call    hex
        mov     eax, [esp + 8]
        call    hex
        mov     eax, [esp + 12]
        call    hex
        mov     eax, [esp]
        call    hex
        mov     eax, [esp + 4]
        call    hex
        mov     al, 10
        out     0E9h, al
        add     esp, 20
        popad
.done:  clc
        ret

hex:    mov     ebx, eax
        mov     al, ' '
        out     0E9h, al
        mov     ecx, 8
.digit: rol     ebx, 4
        mov     al, bl
        and     al, 15
        cmp     al, 10
        jb      .num
        add     al, 'A' - '0' - 10
.num:   add     al, '0'
        out     0E9h, al
        loop    .digit
        ret

label_text: db 'CDQUERY'
label_end:
