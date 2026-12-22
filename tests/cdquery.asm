; SPDX-License-Identifier: GPL-2.0-or-later
; G05: call VCDFSD's services 0 and 1, as CDFS.VXD does, at Device_Init,
; at Sys_VM_Init and every ten seconds after that. Report the control
; message (FFh for the timer), then EAX and flags for each call and the
; first five dwords of the shared data at service 1's address, to QEMU
; port E9h. See docs/cleanroom/isofs.md, "VCDFSD: the shared data".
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
.query: push    eax
        call    report
        pop     eax
        cmp     eax, 3
        jne     .done
        call    arm
.done:  clc
        ret

arm:    push    esi
        mov     eax, 10000
        mov     esi, tick
        int     20h                     ; Set_Global_Time_Out
        dd      0001003Ch
        pop     esi
        ret

tick:   mov     eax, 0FFh
        call    report
        jmp     arm

report: pushad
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
        mov     esi, [esp]
        test    esi, esi
        jz      .end
        mov     al, ':'
        out     0E9h, al
        mov     ebp, 5
.data:  lodsd
        call    hex
        dec     ebp
        jnz     .data
.end:   mov     al, 10
        out     0E9h, al
        add     esp, 20
        popad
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
