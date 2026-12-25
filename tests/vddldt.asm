; VDDLDT.EXE - Win16 test for a mini-VDD returning the LDT through
; display registration. Run with the Rage Pro setup in docs/TESTING.md.
; Assemble with NASM -f bin. SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16
DESCS   equ     3000                    ; more than either system's LDT begins with

        section hdr start=0
        db      'MZ'
        times 3ah db 0
        dd      ne
ne:     db      'NE',5,10
        dw      entry-ne,1
        dd      0
        dw      0302h,2,0400h,1000h     ; DGROUP, heap, stack
        dw      start,1
        dw      0,2
        dw      2,0,nre-nr
        dw      segtab-ne,res-ne,res-ne,imp-ne,imp-ne
        dd      1000h
        dw      0,4,0
        db      2,0
        dw      0,0,0,030ah
segtab: dw      20h,code_end,0c40h,code_end
        dw      80h,data_end,0c41h,data_end
res:    db      6,'VDDLDT'
        dw      0
        db      0
imp:    db      0
entry:  db      0

        section code start=200h vstart=0
start:  push    ss
        pop     ds
        mov     dx,path
        xor     cx,cx
        mov     ah,3ch
        int     21h
        jc      error
        mov     [file],ax
        xor     di,di
        mov     es,di
        mov     ax,1684h
        mov     bx,0ah                  ; VDD protected-mode API
        int     2fh
        mov     [api],di
        mov     [api+2],es
        mov     ax,es
        test    ax,ax
        jz      fail
        xor     ax,ax                   ; allocate one descriptor first so
        mov     cx,1                    ; the result must include it
        int     31h
        jc      fail
        mov     [sel],ax
        mov     eax,83h
        mov     ebx,1
        mov     ecx,5
        xor     edx,edx
        mov     dx,cs
        xor     esi,esi
        xor     edi,edi
        push    ds
        pop     es
        push    bp
        push    ds
        call    far [api]
        pop     ds
        pop     bp
        jc      release
        test    edi,edi
        jz      release
        mov     bx,[sel]
        movzx   esi,bx
        and     si,0fff8h
        lea     eax,[esi+7]
        cmp     eax,edx
        ja      release
        mov     ecx,edi                 ; base = returned LDT address
        shr     ecx,16
        mov     dx,di
        mov     ax,7
        int     31h
        jc      release
        lea     dx,[si+7]               ; change our own limit twice
        call    check
        jc      release
        lea     dx,[si+5]
        call    check
        jc      release
        ; More descriptors than the LDT had: they show through the address
        ; the driver got before, up to the limit the next call gives.
        mov     dx,0ffffh
        call    limit
        jc      release
        mov     [view],edi
        xor     ax,ax
        mov     cx,DESCS
        int     31h
        jc      release
        mov     [run],ax
        add     ax,(DESCS-1)*8
        mov     [last],ax
        mov     bx,ax
        mov     dx,1234h
        call    limit
        jc      free
        and     bx,0fff8h
        push    es
        mov     es,[sel]
        cmp     word [es:bx],1234h
        pop     es
        jne     free
        mov     eax,83h
        mov     ebx,1
        mov     ecx,5
        xor     edx,edx
        mov     dx,cs
        xor     esi,esi
        xor     edi,edi
        push    ds
        pop     es
        push    bp
        push    ds
        call    far [api]
        pop     ds
        pop     bp
        jc      free
        cmp     edi,[view]
        jne     free
        movzx   eax,word [last]
        or      al,7
        cmp     eax,edx
        ja      free
        mov     byte [status],0
free:   mov     bx,[run]
        mov     cx,DESCS
.next:  mov     ax,1
        push    cx
        int     31h
        pop     cx
        jc      fail
        add     bx,8
        loop    .next
release:
        mov     bx,[sel]
        mov     ax,1
        int     31h
        jc      fail
        cmp     byte [status],0
        jne     fail
        mov     dx,passed
        jmp     short save
fail:   mov     byte [status],1
        mov     dx,failed
save:   mov     bx,[file]
        mov     cx,failed-passed
        mov     ah,40h
        int     21h
        mov     ah,3eh
        int     21h
        mov     al,[status]
        mov     ah,4ch
        int     21h
error:  mov     ax,4c01h
        int     21h

; Compare the low limit word in our descriptor with the new DPMI limit.
; Reload ES after each change. The test only reads the returned view.
check:  call    limit
        jc      .done
        push    es
        mov     es,bx
        cmp     [es:si],dx
        pop     es
        je      .ok
        stc
.done:  ret
.ok:    clc
        ret
limit:  mov     ax,8                    ; selector BX: limit DX
        xor     cx,cx
        int     31h
        ret
code_end:

        section data start=800h vstart=0
        times 32 db 0
path:   db      'C:\VDDLDT.LOG',0
passed: db      'VDDLDT: PASS',13,10
failed: db      'VDDLDT: FAIL',13,10
status: db      1
file:   dw      0
sel:    dw      0
api:    dd      0
view:   dd      0
run:    dw      0
last:   dw      0
data_end:
        section names start=1000h
nr:     db      6,'VDDLDT'
        dw      0
        db      0
nre:
