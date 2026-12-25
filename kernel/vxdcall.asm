; Calls between the kernel and VxD code (both run in ring 0, flat).
; VxD code may run with interrupts on, the kernel's may not (cpu.c): they
; go off where a VxD calls in or returns, and a service gives its caller
; the flag back. An interrupt may come right after that, still in here:
; between vxdcall_text and vxdcall_end it is the VxD that is interrupted.
; SPDX-License-Identifier: GPL-2.0-or-later

        bits    32
        section .text
        global  vxd_call, vxd_call_f, regsvc_common, regsvc_common4, csvc_common, vxdcall_text, vxdcall_end, k_setjmp, k_longjmp, k_stack_switch, nt_ret_tab, k_localize_stack

vxdcall_text:
; u32 vxd_call(u32 proc, struct cregs *c)
; Calls a VxD procedure with EAX, EBX, ECX, EDX, ESI, EDI, EBP from *c and
; stores them back afterwards. Returns EFLAGS as the procedure left them.
vxd_call:
        push    ebp
        push    ebx
        push    esi
        push    edi
        mov     eax, [esp + 20]
        mov     ecx, [esp + 24]
        push    ecx
        push    eax
        mov     eax, [ecx]
        mov     ebx, [ecx + 4]
        mov     edx, [ecx + 12]
        mov     esi, [ecx + 16]
        mov     edi, [ecx + 20]
        mov     ebp, [ecx + 24]
        mov     ecx, [ecx + 8]
        call    [esp]
        pushfd
        cli
        push    ecx
        mov     ecx, [esp + 12]         ; ecx, flags, proc, c
        mov     [ecx], eax
        mov     [ecx + 4], ebx
        mov     [ecx + 12], edx
        mov     [ecx + 16], esi
        mov     [ecx + 20], edi
        mov     [ecx + 24], ebp
        pop     eax
        mov     [ecx + 8], eax
        pop     eax                     ; flags
        add     esp, 8
        pop     edi
        pop     esi
        pop     ebx
        pop     ebp
        cld
        ret

; u32 vxd_call_f(u32 proc, struct cregs *c, u32 eflags)
; The same, with EFLAGS set as given on entry (a callback that is told
; something in CF or ZF, as Call_When_VM_Returns' is).
vxd_call_f:
        push    ebp
        push    ebx
        push    esi
        push    edi
        mov     eax, [esp + 20]
        mov     ecx, [esp + 24]
        mov     edx, [esp + 28]
        push    ecx
        push    eax
        push    edx                     ; flags, proc, c
        mov     eax, [ecx]
        mov     ebx, [ecx + 4]
        mov     edx, [ecx + 12]
        mov     esi, [ecx + 16]
        mov     edi, [ecx + 20]
        mov     ebp, [ecx + 24]
        mov     ecx, [ecx + 8]
        popfd
        call    [esp]
        pushfd
        cli
        push    ecx
        mov     ecx, [esp + 12]         ; ecx, flags, proc, c
        mov     [ecx], eax
        mov     [ecx + 4], ebx
        mov     [ecx + 12], edx
        mov     [ecx + 16], esi
        mov     [ecx + 20], edi
        mov     [ecx + 24], ebp
        pop     eax
        mov     [ecx + 8], eax
        pop     eax                     ; flags
        add     esp, 8
        pop     edi
        pop     esi
        pop     ebx
        pop     ebp
        cld
        ret

; Register-based VMM services. Each service's thunk (vmm.c) is
;       push id ; push handler ; jmp regsvc_common
; and the C handler gets a struct sregs * (PUSHAD, EFLAGS, handler, id,
; return address). Registers and flags it changes there are what the
; caller gets back.
regsvc_common:
        pushfd
        cli
        pushad
        cld
        mov     eax, [esp + 36]
        push    esp
        call    eax
        add     esp, 4
        popad
        popfd
        lea     esp, [esp + 8]
        ret

; The same for services that take one dword on the stack and remove it
; (Exec_VxD_Int).
regsvc_common4:
        pushfd
        cli
        pushad
        cld
        mov     eax, [esp + 36]
        push    esp
        call    eax
        add     esp, 4
        popad
        popfd
        lea     esp, [esp + 8]
        ret     4

; Services with C's calling convention. The thunk (vmm_centry in vmm.c) is
;       push function ; jmp csvc_common
; With interrupts off the function is entered as if called directly. Else
; it gets a copy of its arguments and the flag is given back afterwards;
; the function's registers are what the caller sees.
CSVC_ARGS equ 16
csvc_common:
        pushfd
        test    byte [esp + 1], 2       ; IF
        jnz     .open
        popfd
        ret                             ; to the function
.open:  cli
        push    ebp
        mov     ebp, esp                ; EBP, flags, function, return address, arguments
%assign i CSVC_ARGS
%rep CSVC_ARGS
%assign i i - 1
        push    dword [ebp + 16 + i * 4]
%endrep
        call    [ebp + 8]
        mov     esp, ebp
        pop     ebp
        popfd
        lea     esp, [esp + 4]
        ret

; int k_setjmp(struct jbuf *j): 0 now, the value given to k_longjmp later
k_setjmp:
        mov     eax, [esp + 4]
        mov     [eax], ebx
        mov     [eax + 4], esi
        mov     [eax + 8], edi
        mov     [eax + 12], ebp
        lea     ecx, [esp + 4]
        mov     [eax + 16], ecx         ; ESP after our return
        mov     ecx, [esp]
        mov     [eax + 20], ecx         ; return address
        xor     eax, eax
        ret

; void k_longjmp(struct jbuf *j, int v)
k_longjmp:
        mov     edx, [esp + 4]
        mov     eax, [esp + 8]
        mov     ebx, [edx]
        mov     esi, [edx + 4]
        mov     edi, [edx + 8]
        mov     ebp, [edx + 12]
        mov     esp, [edx + 16]
        jmp     dword [edx + 20]

; void k_stack_switch(u32 *save, u32 esp): go on with what runs on the
; stack at esp (another call's *save), until something switches back
k_stack_switch:
        mov     eax, [esp + 4]
        mov     edx, [esp + 8]
        push    ebp
        push    ebx
        push    esi
        push    edi
        mov     [eax], esp
        mov     esp, edx
        pop     edi
        pop     esi
        pop     ebx
        pop     ebp
        ret

; Returns of the kernel functions a VxD calls by number through INT 2Eh
; (vmm_int2e): the interrupt returns to entry n, which takes the stub's
; return address and n dword arguments off the stack, as the function
; itself would (stdcall). Entries are 4 bytes apart.
        align   4
nt_ret_tab:
%assign n 0
%rep 9
        ret     n * 4
        align   4, db 0CCh
%assign n n + 1
%endrep

; _LocalizeStackSprintf(table, number | bytes << 16, ...): the message is
; left on the caller's stack. bytes = how much the caller pushed. On return
; ESP is below the text: [ESP] = what to add to ESP to drop the text and the
; arguments, [ESP + 4] = the text's length, EAX = ESP + 8 = the text. The
; other registers are kept.
        extern  localize_text, localize_buf
k_localize_stack:
        push    ebp
        mov     ebp, esp                ; [ebp + 4] return, [ebp + 8] arguments
        push    ecx
        push    edx
        push    ebx
        push    esi
        push    edi
        lea     eax, [ebp + 16]
        push    eax
        movzx   eax, word [ebp + 12]
        push    eax
        push    dword [ebp + 8]
        call    localize_text           ; the length, the text in localize_buf
        add     esp, 12
        lea     ecx, [eax + 4]
        and     ecx, ~3                 ; the text with its zero
        lea     edx, [ebp - 20]
        sub     edx, ecx
        sub     edx, 8                  ; the caller's ESP on return
        movzx   ebx, word [ebp + 14]
        lea     ebx, [ebx + ebp + 8]
        sub     ebx, edx                ; up to the end of the arguments
        lea     esp, [edx - 32]
        mov     [edx], ebx
        mov     [edx + 4], eax
        lea     edi, [edx + 8]
        mov     esi, localize_buf
        shr     ecx, 2
        cld
        rep movsd
        mov     eax, [ebp + 4]
        mov     [edx - 4], eax
        lea     eax, [edx + 8]
        lea     esp, [edx - 4]
        mov     ecx, [ebp - 4]
        push    dword [ebp - 8]         ; edx
        mov     ebx, [ebp - 12]
        mov     esi, [ebp - 16]
        mov     edi, [ebp - 20]
        mov     ebp, [ebp]
        pop     edx
        ret

        section .text
vxdcall_end:
