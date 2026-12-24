; Calls between IOS (ios.c) and the block device drivers.
; SPDX-License-Identifier: GPL-2.0-or-later

        bits    32
        section .text
        global  ios_invoke, ios_ent_service, ios_ent_dprintf, ios_ent_wait10, ios_ent_ireq
        global  ios_ent_criteria, ios_ent_icriteria, ios_ent_enqueue, ios_ent_dequeue
        global  iosent_text, iosent_end     ; as vxdcall_text and vxdcall_end
        extern  ios_service, ios_wait10, ios_ireq, ios_criteria, ios_icriteria
        extern  ios_enqueue, ios_dequeue

iosent_text:
; u32 ios_invoke(u32 proc, u32 arg, u32 reg, u32 edi)
; Driver code, as the DDK shows IOS and the layers calling each other: the
; argument (an AEP, an IOP, a request handle) pushed, removed by the
; caller. REG in EBX and ESI, the last parameter in EDI. These and EBP are
; kept, and so is ESP, whatever the driver does with them: the ESP to go
; back to is kept here, not in a register the driver could change (the
; calls nest, an interrupt's inside another's, so a stack of them). EAX back.
CALL_DEPTH equ 64
ios_invoke:
        push    ebp
        push    ebx
        push    esi
        push    edi
        mov     eax, [esp + 20]
        mov     edx, [esp + 24]
        mov     esi, [esp + 28]
        mov     ebx, esi
        mov     edi, [esp + 32]
        mov     ecx, [depth]
        cmp     ecx, CALL_DEPTH
        jae     .deep
        mov     [saved_esp + ecx * 4], esp
        inc     dword [depth]
        push    edx
        call    eax
        cli                             ; the driver may have them on (vxdcall.asm)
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
; are kept too, so a driver that does not expect them to change is safe,
; and so is the interrupt flag, off meanwhile.
%macro  ENTRY1 2
%1:
        pushfd
        cli
        push    ecx
        push    edx
        cld
        push    dword [esp + 16]
        call    %2
        add     esp, 4
        pop     edx
        pop     ecx
        popfd
        ret
%endmacro

ENTRY1  ios_ent_criteria, ios_criteria
ENTRY1  ios_ent_icriteria, ios_icriteria
ENTRY1  ios_ent_dequeue, ios_dequeue

ios_ent_enqueue:
        pushfd
        cli
        push    ecx
        push    edx
        cld
        push    dword [esp + 20]
        push    dword [esp + 20]
        call    ios_enqueue
        add     esp, 8
        pop     edx
        pop     ecx
        popfd
        ret

; ILB_service_rtn: every register is kept, EAX too; the answer is in the
; packet. VOLTRACK keeps the function of its next request in EAX here.
ios_ent_service:
        pushfd
        cli
        pushad
        cld
        push    dword [esp + 40]
        call    ios_service
        add     esp, 4
        popad
        popfd
        ret

; ILB_dprintf_rtn: the debug terminal; there is none
ios_ent_dprintf:
        ret

ios_ent_wait10:
        pushfd
        cli
        pushad
        cld
        call    ios_wait10
        popad
        popfd
        ret

; ILB_internal_request: EDI = IOP, EBX = DCB, EDX = calldown routine or 0
ios_ent_ireq:
        pushfd
        cli
        pushad
        cld
        push    dword [esp + 36]        ; the caller (for the log)
        push    edx
        push    ebx
        push    edi
        call    ios_ireq
        add     esp, 16
        popad
        popfd
        ret

        section .text
iosent_end:
