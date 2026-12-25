; Kernel entry. W98RW.COM jumps here in 32-bit protected mode, paging off,
; with EAX = BOOTINFO_MAGIC and EBX = linear address of the boot information.
; We build a boot page directory that maps 0-4 MiB both at 0 and at
; 0xC0000000, enable paging and continue in the higher half.
;
; SPDX-License-Identifier: GPL-2.0-or-later

KBASE equ 0C0000000h

        bits    32
        section .boot progbits alloc exec
        global  _start
        extern  kmain, _bss_start, _bss_end, _kernel_end, boot_pd, boot_pt0
_start:
        jmp     near start1
        align   8, db 90h
        ; offset 8: physical end of the kernel including .bss; W98RW.COM puts
        ; VxD files after it
        dd      _kernel_end - KBASE
start1:
        cli
        cld
        ; Our own stack before the first push: the loader's stack is DOS
        ; memory, which VM 1 gets back unchanged.
        mov     esp, boot_stack_top - KBASE
        push    dword 2                 ; clean EFLAGS: no NT, IOPL 0, IF off
        popfd
        mov     esi, eax                ; keep magic
        ; zero .bss (physical addresses)
        mov     edi, _bss_start - KBASE
        mov     ecx, _bss_end - KBASE
        sub     ecx, edi
        xor     eax, eax
        rep     stosb
        ; boot page table: 0-4 MiB identity, present + writable
        mov     edi, boot_pt0 - KBASE
        mov     eax, 3
        mov     ecx, 1024
.pt:    stosd
        add     eax, 4096
        loop    .pt
        mov     eax, boot_pt0 - KBASE
        or      eax, 3
        mov     [boot_pd - KBASE], eax                  ; 0x00000000
        mov     [boot_pd - KBASE + (KBASE >> 22) * 4], eax ; 0xC0000000
        mov     eax, boot_pd - KBASE
        mov     cr3, eax
        mov     eax, cr0
        or      eax, 80000000h          ; PG
        mov     cr0, eax
        mov     eax, high
        jmp     eax

        section .init.text progbits alloc exec nowrite align=16
high:
        mov     esp, boot_stack_top
        push    esi                     ; magic
        add     ebx, KBASE              ; bootinfo through the high mapping
        push    ebx
        call    kmain
.hang:  hlt
        jmp     .hang

        section .bss
        align   16
        global  boot_stack_top
boot_stack:
        resb    32768                   ; VxDs and nested V86 execution need room
boot_stack_top:
