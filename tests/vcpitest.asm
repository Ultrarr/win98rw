; VCPITEST.COM - the kernel's VCPI server (kernel/vcpi.c, docs/VCPI.md) as
; a DOS extender uses it: presence, the PIC's vectors, the highest page,
; pages allocated and freed, physical addresses, the protected-mode
; interface (DE01h: a page table and three descriptors), then switches into
; protected mode of our own (our GDT, IDT, TSS and page directory) and back
; (DE0Ch), with a page from the server's protected-mode entry on the way,
; many times while the timer ticks. Last, a second VM (INT 2Fh AX=D901h):
; VCPI is not there for it, nor for us while it runs.
; VCPITEST /W, in a DOS window (DOSPRMPT /T): VCPI is not there; the
; kernel holds the program at its question until the window answers no.
; Usage: VCPITEST [/T] [/W]. Exit code = number of the failed check, 0 = pass.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16
        org     100h

COMM    equ     0F0h                    ; 0040:00F0, shared by all VMs
ROUNDS  equ     200
EBX_PM  equ     5A5A1234h               ; what protected mode leaves in EBX

%macro CHECK 2          ; condition-code-to-fail, check number
        j%-1    %%ok
        mov     al, %2
        mov     si, msg_f%2
        jmp     fail
%%ok:
%endmacro

%macro VCPI 1
        mov     ax, 0DE00h + %1
        int     67h
%endmacro

start:
        cld
        call    parse_args
        mov     si, msg_banner
        call    print
        mov     sp, stack_top
        mov     bx, end_mem + 15
        shr     bx, 4
        mov     ah, 4Ah
        int     21h
        mov     ax, cs                  ; our linear base
        movzx   eax, ax
        shl     eax, 4
        mov     [base], eax
        mov     [v86_seg], cs
        call    parse_w
        cmp     byte [window], 0
        je      .full
        VCPI    0                       ; held until the window says no
        cmp     ah, 84h
        CHECK   ne, 10
        mov     si, msg_win
        call    print
        xor     al, al
        jmp     finish
.full:

        ; 1: presence, version 1.0
        VCPI    0
        test    ah, ah
        CHECK   nz, 1
        cmp     bx, 0100h
        CHECK   ne, 1

        ; 2: the PIC's vectors (VM 1 has them where the BIOS put them)
        VCPI    0Ah
        test    ah, ah
        CHECK   nz, 2
        cmp     bx, 8
        CHECK   ne, 2
        cmp     cx, 70h
        CHECK   ne, 2

        ; 3: the highest page, free pages, CR0 (PE and PG on)
        VCPI    2
        test    ah, ah
        CHECK   nz, 3
        cmp     edx, 100000h
        CHECK   b, 3
        VCPI    3
        test    ah, ah
        CHECK   nz, 3
        test    edx, edx
        CHECK   z, 3
        mov     [free0], edx
        VCPI    7
        test    ah, ah
        CHECK   nz, 3
        and     ebx, 80000001h
        cmp     ebx, 80000001h
        CHECK   ne, 3

        ; 4: a page allocated (one less free) and freed (once only)
        VCPI    4
        test    ah, ah
        CHECK   nz, 4
        test    edx, 0FFFh
        CHECK   nz, 4
        mov     [page], edx
        VCPI    3
        inc     edx
        cmp     edx, [free0]
        CHECK   ne, 4
        mov     edx, [page]
        VCPI    5
        test    ah, ah
        CHECK   nz, 4
        mov     edx, [page]
        VCPI    5
        test    ah, ah
        CHECK   z, 4

        ; 5: physical addresses of pages in the first megabyte
        mov     eax, [base]             ; our page directory and page table
        add     eax, buf + 0FFFh
        and     eax, ~0FFFh
        mov     [pd_lin], eax
        mov     ecx, eax
        shr     ecx, 12
        VCPI    6
        test    ah, ah
        CHECK   nz, 5
        test    edx, 0FFFh
        CHECK   nz, 5
        mov     [pd_phys], edx
        mov     ecx, [pd_lin]
        shr     ecx, 12
        inc     ecx
        VCPI    6
        test    ah, ah
        CHECK   nz, 5
        or      dl, 7
        mov     [pt_phys], edx
        mov     cx, 110h                ; past the first megabyte and the HMA
        VCPI    6
        cmp     ah, 8Bh
        CHECK   ne, 5

        ; 6: the protected-mode interface: page table 0, three descriptors
        mov     eax, [pd_lin]
        sub     eax, [base]
        mov     [pd_off], ax
        mov     di, ax                  ; the page directory: page table 0 only
        xor     eax, eax
        mov     cx, 2048
        rep     stosw
        mov     di, [pd_off]
        mov     eax, [pt_phys]
        mov     [di], eax
        add     di, 1000h               ; the page table, all absent first
        push    di
        xor     eax, eax
        mov     cx, 2048
        rep     stosw
        pop     di
        mov     si, gdt_vcpi
        VCPI    1
        test    ah, ah
        CHECK   nz, 6
        mov     [entry], ebx
        mov     ax, [pd_off]
        add     ax, 1000h + 112h * 4    ; the first megabyte, the HMA, 2 pages
        cmp     di, ax
        CHECK   b, 6
        movzx   esi, word [pd_off]      ; it maps us where we are
        mov     ecx, [pd_lin]
        shr     ecx, 12
        mov     eax, [esi + 1000h + ecx * 4]
        and     eax, ~0FFFh
        cmp     eax, [pd_phys]
        CHECK   ne, 6
        cmp     byte [gdt_vcpi + 5], 9Ah ; a code descriptor, two data ones
        CHECK   ne, 6
        cmp     byte [gdt_vcpi + 13], 92h
        CHECK   ne, 6

        ; 7: into our protected mode and back, ROUNDS times
        call    tables
        mov     word [rounds], ROUNDS
.round: mov     [v86_sp], sp
        mov     byte [pm_did], 0
        mov     esi, [base]
        add     esi, switch
        cli
        VCPI    0Ch                     ; comes back at .back (or fails)
        sti
        mov     al, 7
        mov     si, msg_f7
        jmp     fail
.back:  sti
        mov     byte [msg_f8 + 8], 'R'
        cmp     ebx, EBX_PM
        CHECK   ne, 8
        mov     byte [msg_f8 + 8], '0'
        mov     ax, cs                  ; the V86 frame we gave
        mov     bx, ds
        cmp     ax, bx
        CHECK   ne, 7
        cmp     sp, [v86_sp]
        CHECK   ne, 7
        mov     al, [pm_did]            ; CR3 ours, a page from the server
        add     [msg_f8 + 8], al
        cmp     al, 3
        CHECK   ne, 8
        hlt                             ; let the timer tick between rounds
        dec     word [rounds]
        jnz     .round

        ; 9: a second VM: no VCPI there, nor here while it runs
        mov     ax, 0D903h
        int     2Fh
        mov     [nvms], bx
        push    es
        mov     ax, 40h
        mov     es, ax
        mov     byte [es:COMM], 0
        pop     es
        mov     ax, 0D901h
        int     2Fh
        CHECK   c, 9
        test    ax, ax                  ; 0 in the new VM
        jz      child
        push    es
        mov     ax, 40h
        mov     es, ax
        mov     cx, 18 * 20
.wait:  mov     al, [es:COMM]
        test    al, al
        jnz     .got
        mov     ax, 0D905h
        int     2Fh
        hlt
        loop    .wait
.got:   pop     es
        cmp     al, 1
        CHECK   ne, 9
        VCPI    0                       ; the child waits: none for us now
        push    es
        push    ax
        mov     ax, 40h
        mov     es, ax
        mov     byte [es:COMM], 0FFh    ; the child may end
        pop     ax
        pop     es
        cmp     ah, 84h
        CHECK   ne, 9
        mov     di, 18 * 20             ; until the VM has ended
.gone:  mov     ax, 0D903h
        int     2Fh
        cmp     bx, [nvms]
        jbe     .ended
        hlt
        dec     di
        jnz     .gone
.ended: VCPI    0                       ; and back for us
        test    ah, ah
        CHECK   nz, 9

        mov     si, msg_pass
        call    print
        xor     al, al
        jmp     finish

; the second VM reports at 0040:00F0: 1 = no VCPI here, 2 = there was;
; it stays until VM 1 has asked too (0FFh there)
child:
        VCPI    0
        mov     al, 1
        cmp     ah, 84h
        je      .rep
        mov     al, 2
.rep:   push    40h
        pop     es
        mov     [es:COMM], al
        mov     cx, 18 * 20             ; until VM 1 has asked too
.wait:  cmp     byte [es:COMM], 0FFh
        je      .end
        mov     ax, 0D905h
        int     2Fh
        hlt
        loop    .wait
.end:   mov     ax, 0D902h              ; end this VM
        int     2Fh
.hang:  hlt
        jmp     .hang

; /W in the command line -> [window]
parse_w:
        mov     si, 81h
        movzx   cx, byte [80h]
.n:     jcxz    .e
        lodsb
        dec     cx
        cmp     al, '/'
        jne     .n
        jcxz    .e
        lodsb
        dec     cx
        or      al, 20h
        cmp     al, 'w'
        jne     .n
        mov     byte [window], 1
        jmp     .n
.e:     ret

; ------------------------------------------------------- protected mode
; our GDT (code and data based at us, 16-bit; the server's three; a TSS),
; IDT (empty: interrupts stay off) and the switch structure
tables:
        mov     eax, [base]
        mov     [gdt_code + 2], ax
        mov     [gdt_data + 2], ax
        shr     eax, 16
        mov     [gdt_code + 4], al
        mov     [gdt_data + 4], al
        mov     [gdt_code + 7], ah
        mov     [gdt_data + 7], ah
        mov     eax, [base]
        add     eax, tss
        mov     [gdt_tss + 2], ax
        shr     eax, 16
        mov     [gdt_tss + 4], al
        mov     [gdt_tss + 7], ah
        mov     eax, [base]
        add     eax, gdt
        mov     [gdtr + 2], eax
        mov     eax, [base]
        add     eax, gdtr
        mov     [sw_gdtr], eax
        mov     eax, [base]
        add     eax, idtr
        mov     [sw_idtr], eax
        mov     eax, [pd_phys]
        mov     [sw_cr3], eax
        mov     eax, [entry]
        mov     [vcpi_fp], eax
        ret

; here with interrupts off, CPL 0, CS = SEL_CODE, nothing else loaded
pm_entry:
        mov     ax, SEL_DATA
        mov     ds, ax
        mov     es, ax
        mov     ss, ax
        movzx   esp, word [v86_sp]
        mov     eax, cr3
        and     eax, ~0FFFh
        cmp     eax, [pd_phys]
        jne     .nocr3
        or      byte [pm_did], 1
.nocr3: mov     ax, 0DE04h              ; a page from the server's entry
        o32 call far [vcpi_fp]
        test    ah, ah
        jnz     .nopage
        mov     ax, 0DE05h              ; and back
        o32 call far [vcpi_fp]
        test    ah, ah
        jnz     .nopage
        or      byte [pm_did], 2
.nopage:
        movzx   eax, word [v86_sp]      ; back to V86 mode at .back
        movzx   ebx, word [v86_seg]
        push    ebx                     ; GS
        push    ebx                     ; FS
        push    ebx                     ; DS
        push    ebx                     ; ES
        push    ebx                     ; SS
        push    eax                     ; ESP
        push    dword 2                 ; EFLAGS
        push    ebx                     ; CS
        push    dword start.back        ; EIP
        mov     ebx, EBX_PM
        mov     ax, 0DE0Ch
        o32 call far [vcpi_fp]
.hang:  jmp     .hang                   ; never here

%include "common.inc"

msg_banner db 'VCPITEST: VCPI 1.0 for a program that has the machine', 13, 10, 0
msg_f1     db 'FAIL 1: no VCPI 1.0', 13, 10, 0
msg_f2     db 'FAIL 2: PIC vectors', 13, 10, 0
msg_f3     db 'FAIL 3: highest page, free pages or CR0', 13, 10, 0
msg_f4     db 'FAIL 4: allocating or freeing a page', 13, 10, 0
msg_f5     db 'FAIL 5: physical address of a page', 13, 10, 0
msg_f6     db 'FAIL 6: protected-mode interface', 13, 10, 0
msg_f7     db 'FAIL 7: switch to protected mode and back', 13, 10, 0
msg_f8     db 'FAIL 8 (0): protected mode: CR3, a page or registers', 13, 10, 0
msg_f9     db 'FAIL 9: VCPI with a second VM', 13, 10, 0
msg_f10    db 'FAIL 10: VCPI in a DOS window', 13, 10, 0
msg_win    db 'VCPITEST: no VCPI in a DOS window: PASS', 13, 10, 0
msg_pass   db 'VCPITEST: PASS (protected mode and back 200 times)', 13, 10, 0

           align 8
SEL_CODE   equ 08h
SEL_DATA   equ 10h
SEL_TSS    equ 30h
gdt:       dq 0
gdt_code:  dw 0FFFFh, 0, 9A00h, 0
gdt_data:  dw 0FFFFh, 0, 9200h, 0
gdt_vcpi:  times 3 dq 0                 ; 18h, 20h, 28h: DE01h fills them in
gdt_tss:   dw 103, 0, 8900h, 0
gdt_end:
gdtr:      dw gdt_end - gdt - 1
           dd 0
idtr:      dw 0
           dd 0
           align 4
switch:                                 ; DE0Ch's structure
sw_cr3     dd 0
sw_gdtr    dd 0
sw_idtr    dd 0
           dw 0                         ; LDTR
           dw SEL_TSS
           dd pm_entry
           dw SEL_CODE
vcpi_fp:   dd 0                         ; the server's entry
           dw 18h
           align 4
base       dd 0
free0      dd 0
page       dd 0
pd_lin     dd 0
pd_phys    dd 0
pt_phys    dd 0
entry      dd 0
pd_off     dw 0
v86_sp     dw 0
v86_seg    dw 0
rounds     dw 0
nvms       dw 0
pm_did     db 0
window     db 0
           align 4
tss:       times 104 db 0

        absolute $
        resb    512
stack_top:
buf:    resb    3 * 4096                ; a page directory and a page table, aligned
end_mem:
