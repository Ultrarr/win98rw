; Calls between IOS (ios.c) and the block device drivers.
; SPDX-License-Identifier: GPL-2.0-or-later

        bits    32
        section .text
        global  ios_call1, ios_call2, ios_ent_service, ios_ent_dprintf, ios_ent_wait10, ios_ent_ireq
        global  ios_ent_criteria, ios_ent_icriteria, ios_ent_enqueue, ios_ent_dequeue
        extern  ios_service, ios_wait10, ios_ireq, ios_criteria, ios_icriteria
        extern  ios_enqueue, ios_dequeue

; u32 ios_call1(u32 proc, u32 arg)
; Driver code, as the DDK shows IOS and the layers calling each other: the
; argument (an AEP, an IOP, a request handle) pushed, removed by the
; caller. It is in EBX, ESI and EDI as well. EBX, ESI, EDI and EBP are
; kept, and so is ESP, whatever the driver does with them: the ESP to go
; back to is kept here, not in a register the driver could change (the
; calls nest, an interrupt's inside another's, so a stack of them). EAX back.
CALL_DEPTH equ 64
ios_call1:
        push    dword [esp + 8]         ; the registers get the argument too
        push    dword [esp + 12]
        push    dword [esp + 12]
        call    ios_call2
        add     esp, 12
        ret

; u32 ios_call2(u32 proc, u32 arg, u32 reg): the same with ARG pushed and
; REG in EBX, ESI and EDI
ios_call2:
        push    ebp
        push    ebx
        push    esi
        push    edi
        mov     eax, [esp + 20]
        mov     edi, [esp + 28]
        mov     esi, edi
        mov     ebx, edi
        mov     edx, [esp + 24]
        mov     ecx, [depth]
        cmp     ecx, CALL_DEPTH
        jae     .deep
        mov     [saved_esp + ecx * 4], esp
        inc     dword [depth]
        push    edx
        call    eax
        dec     dword [depth]
        mov     ecx, [depth]
        mov     esp, [saved_esp + ecx * 4]
.out:
        pop     edi
        pop     esi
        pop     ebx
        pop     ebp
        cld
        ret
.deep:
        xor     eax, eax
        jmp     .out

        section .bss
depth:  resd    1
saved_esp: resd CALL_DEPTH
        section .text

; The ILB routines: cdecl with their arguments on the stack. ECX and EDX
; are kept too, so a driver that does not expect them to change is safe.
%macro  ENTRY1 2
%1:
        push    ecx
        push    edx
        cld
        push    dword [esp + 12]
        call    %2
        add     esp, 4
        pop     edx
        pop     ecx
        ret
%endmacro

ENTRY1  ios_ent_service, ios_service
ENTRY1  ios_ent_criteria, ios_criteria
ENTRY1  ios_ent_icriteria, ios_icriteria
ENTRY1  ios_ent_dequeue, ios_dequeue

ios_ent_enqueue:
        push    ecx
        push    edx
        cld
        push    dword [esp + 16]
        push    dword [esp + 16]
        call    ios_enqueue
        add     esp, 8
        pop     edx
        pop     ecx
        ret

; ILB_dprintf_rtn: the debug terminal; there is none
ios_ent_dprintf:
        ret

ios_ent_wait10:
        pushad
        cld
        call    ios_wait10
        popad
        ret

; ILB_internal_request: EDI = IOP, EBX = DCB, EDX = calldown routine or 0
ios_ent_ireq:
        pushad
        cld
        push    dword [esp + 32]        ; the caller (for the log)
        push    edx
        push    ebx
        push    edi
        call    ios_ireq
        add     esp, 16
        popad
        ret
