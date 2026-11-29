; W98RW.COM - stage 0 of the win98rw VMM loader.
;
; Runs from DOS in real mode, the way WIN.COM starts VMM32 in Windows 9x.
; This first stage only proves the platform path that every later stage
; depends on:
;   1. detect the CPU class (386/486/CPUID) and vendor,
;   2. refuse to run under a V86 monitor (EMM386/JemmEx) for now,
;   3. read the extended memory size from the BIOS,
;   4. enable A20 and verify it,
;   5. enter 32-bit flat protected mode, test memory above 1 MiB,
;   6. return to real mode and exit to DOS cleanly.
;
; Usage: W98RW [/T]
;   /T  test mode: also log to the QEMU debug console (port 0E9h) and
;       power off QEMU through isa-debug-exit (port 0F4h) when done.
;       Never use /T on real hardware.
;
; Exit codes: 0 ok, 1 CPU older than 386, 2 already in V86 mode,
;             3 A20 could not be enabled, 4 extended memory test failed.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     686             ; CPUID/RDTSC are only executed after detection
        bits    16
        org     100h

SEL_CODE32 equ 08h
SEL_DATA32 equ 10h
SEL_CODE16 equ 18h
SEL_DATA16 equ 20h

start:
        cld
        ; ---- command line: look for /T or /t ----
        mov     si, 81h
        movzx   cx, byte [80h]
.arg:   jcxz    .argdone
        lodsb
        dec     cx
        cmp     al, '/'
        jne     .arg
        jcxz    .argdone
        lodsb
        dec     cx
        or      al, 20h
        cmp     al, 't'
        jne     .arg
        mov     byte [testmode], 1
        jmp     .arg
.argdone:
        mov     si, msg_banner
        call    print

        ; ---- 8086/286 check (must run with 16-bit instructions only) ----
        pushf
        pop     ax
        and     ax, 0FFFh               ; clear bits 12-15
        push    ax
        popf
        pushf
        pop     ax
        and     ax, 0F000h
        cmp     ax, 0F000h              ; 8086/8088 sets them all
        je      .no386
        pushf
        pop     ax
        or      ax, 0F000h              ; try to set bits 12-15
        push    ax
        popf
        pushf
        pop     ax
        test    ax, 0F000h              ; 286 in real mode clears them
        jnz     cpu_is_386
.no386:
        mov     si, msg_need386
        call    print
        mov     al, 1
        jmp     finish

cpu_is_386:
        ; ---- 386 vs 486: can we toggle EFLAGS.AC (bit 18)? ----
        pushfd
        pop     eax
        mov     ecx, eax
        xor     eax, 1 << 18
        push    eax
        popfd
        pushfd
        pop     eax
        push    ecx
        popfd
        xor     eax, ecx
        test    eax, 1 << 18
        jnz     .is486
        mov     si, msg_cpu386
        call    print
        jmp     cpu_done
.is486:
        ; ---- CPUID available if EFLAGS.ID (bit 21) toggles ----
        pushfd
        pop     eax
        mov     ecx, eax
        xor     eax, 1 << 21
        push    eax
        popfd
        pushfd
        pop     eax
        push    ecx
        popfd
        xor     eax, ecx
        test    eax, 1 << 21
        jnz     .cpuid
        mov     si, msg_cpu486
        call    print
        jmp     cpu_done
.cpuid:
        mov     byte [has_cpuid], 1
        xor     eax, eax
        cpuid
        mov     [vendor], ebx
        mov     [vendor+4], edx
        mov     [vendor+8], ecx
        mov     eax, 1
        cpuid
        mov     [cpu_sig], eax
        mov     [cpu_features], edx
        mov     si, msg_cpuid
        call    print
        mov     si, vendor
        call    print
        mov     si, msg_family
        call    print
        mov     eax, [cpu_sig]
        shr     eax, 8
        and     eax, 0Fh
        call    print_dec
        mov     si, msg_model
        call    print
        mov     eax, [cpu_sig]
        shr     eax, 4
        and     eax, 0Fh
        call    print_dec
        mov     si, msg_features
        call    print
        mov     eax, [cpu_features]
        call    print_hex32
        mov     si, msg_crlf
        call    print
cpu_done:

        ; ---- refuse to run under a V86 monitor ----
        smsw    ax
        test    al, 1
        jz      .realmode
        mov     si, msg_v86
        call    print
        mov     al, 2
        jmp     finish
.realmode:

        ; ---- extended memory size ----
        mov     ax, 0E801h
        int     15h
        jc      .mem88
        test    ax, ax                  ; some BIOSes return the values in CX/DX
        jnz     .e801
        mov     ax, cx
        mov     bx, dx
.e801:  movzx   eax, ax                 ; KiB between 1 and 16 MiB
        movzx   ebx, bx                 ; 64 KiB blocks above 16 MiB
        shl     ebx, 6
        add     eax, ebx
        jmp     .memok
.mem88: mov     ah, 88h
        int     15h
        movzx   eax, ax
.memok: mov     [ext_kb], eax
        mov     si, msg_extmem
        call    print
        mov     eax, [ext_kb]
        call    print_dec
        mov     si, msg_kib
        call    print

        ; ---- A20 ----
        call    a20_check
        jnz     .a20on
        mov     ax, 2401h               ; BIOS method
        int     15h
        call    a20_check
        jnz     .a20on
        in      al, 92h                 ; fast A20 (port 92h)
        test    al, 2
        jnz     .a20kbc
        or      al, 2
        and     al, 0FEh                ; never touch the reset bit
        out     92h, al
        call    a20_check
        jnz     .a20on
.a20kbc:
        call    kbc_wait                ; keyboard controller method
        mov     al, 0D1h
        out     64h, al
        call    kbc_wait
        mov     al, 0DFh
        out     60h, al
        call    kbc_wait
        call    a20_check
        jnz     .a20on
        mov     si, msg_a20fail
        call    print
        mov     al, 3
        jmp     finish
.a20on:
        mov     si, msg_a20
        call    print

        ; ---- patch descriptors with our linear base ----
        xor     eax, eax
        mov     ax, cs
        mov     [rm_seg], ax
        shl     eax, 4
        mov     [lin_base], eax
        mov     ebx, eax
        add     ebx, gdt
        mov     [gdtr+2], ebx
        mov     ebx, eax
        add     ebx, pm32_entry
        mov     [pm32_ptr], ebx
        mov     [lin_base_imm], eax
        mov     bx, cs
        mov     [rm_seg_imm], bx
        mov     [gdt + SEL_CODE16 + 2], ax      ; base 15..0
        mov     [gdt + SEL_DATA16 + 2], ax
        shr     eax, 16
        mov     [gdt + SEL_CODE16 + 4], al      ; base 23..16
        mov     [gdt + SEL_DATA16 + 4], al

        ; ---- enter protected mode ----
        mov     [rm_sp], sp
        cli
        in      al, 70h
        or      al, 80h                 ; NMI off
        out     70h, al
        lgdt    [gdtr]
        lidt    [idt_pm]                ; empty IDT: any fault resets, never hangs
        mov     eax, cr0
        or      al, 1
        mov     cr0, eax
        jmp     dword far [pm32_ptr]

        bits    32
pm32_entry:
        mov     ax, SEL_DATA32
        mov     ds, ax
        mov     es, ax
        mov     ss, ax
        ; EBP = linear base of the .COM image (immediate patched in real mode)
        mov     ebp, 0
lin_base_imm equ $ - 4
        mov     esp, ebp
        add     esp, stack_top

        ; mark the screen (row 0, right side) so a tester can see we got here
        mov     edi, 0B8000h + 2 * 70
        lea     esi, [ebp + vga_tag]
        mov     ah, 1Fh
.vga:   lodsb
        test    al, al
        jz      .vgadone
        stosw
        jmp     .vga
.vgadone:

        ; test memory at 1 MiB and at the top of reported extended memory
        mov     byte [ebp + memtest_ok], 1
        mov     edi, 100000h
        call    pm_memtest
        mov     eax, [ebp + ext_kb]
        cmp     eax, 64
        jb      .memdone
        shl     eax, 10
        add     eax, 100000h - 4096
        mov     edi, eax
        call    pm_memtest
.memdone:
        ; back to 16-bit protected mode in our own segment
        jmp     SEL_CODE16:pm16_entry

; EDI = linear address; tests one dword, restores it.
pm_memtest:
        mov     ebx, [edi]
        mov     dword [edi], 5AA5C33Ch
        cmp     dword [edi], 5AA5C33Ch
        jne     .bad
        mov     dword [edi], 0A55A3CC3h
        cmp     dword [edi], 0A55A3CC3h
        jne     .bad
        mov     [edi], ebx
        ret
.bad:   mov     [edi], ebx
        mov     byte [ebp + memtest_ok], 0
        ret

        bits    16
pm16_entry:
        mov     ax, SEL_DATA16
        mov     ds, ax
        mov     es, ax
        mov     fs, ax
        mov     gs, ax
        mov     ss, ax
        mov     eax, cr0
        and     al, 0FEh
        mov     cr0, eax
        jmp     0:rm_back
rm_seg_imm equ $ - 2

rm_back:
        mov     ax, cs
        mov     ds, ax
        mov     es, ax
        mov     fs, ax
        mov     gs, ax
        mov     ss, ax
        mov     sp, [rm_sp]
        lidt    [idt_rm]
        in      al, 70h
        and     al, 7Fh                 ; NMI on
        out     70h, al
        sti

        mov     si, msg_pm
        call    print
        cmp     byte [memtest_ok], 1
        je      .memgood
        mov     si, msg_memfail
        call    print
        mov     al, 4
        jmp     finish
.memgood:
        mov     si, msg_memok
        call    print
        mov     si, msg_done
        call    print
        xor     al, al

; AL = exit code
finish:
        cmp     byte [testmode], 0
        je      .dos
        ; QEMU isa-debug-exit: host exit status = (value << 1) | 1
        out     0F4h, al
.dos:   mov     ah, 4Ch
        int     21h

; ZF clear (NZ) if A20 is enabled.
a20_check:
        push    ds
        push    es
        xor     ax, ax
        mov     ds, ax
        not     ax
        mov     es, ax                  ; ES = FFFFh
        mov     al, [ds:0500h]
        mov     ah, [es:0510h]
        mov     byte [ds:0500h], 00h
        mov     byte [es:0510h], 0FFh
        cmp     byte [ds:0500h], 0FFh   ; aliased if it changed
        mov     [es:0510h], ah
        mov     [ds:0500h], al
        pop     es
        pop     ds
        ret                             ; ZF=1 means aliased (A20 off)

kbc_wait:
        mov     cx, 0FFFFh
.w:     in      al, 64h
        test    al, 2
        loopnz  .w
        ret

; DS:SI = zero-terminated string. Goes to DOS stdout and, in test mode,
; to the QEMU debug console.
print:
        push    ax
        push    dx
.next:  lodsb
        test    al, al
        jz      .end
        cmp     byte [testmode], 0
        je      .nodbg
        out     0E9h, al
.nodbg: mov     dl, al
        mov     ah, 2
        int     21h
        jmp     .next
.end:   pop     dx
        pop     ax
        ret

; EAX = unsigned value, printed in decimal.
print_dec:
        push    si
        mov     si, numbuf + 11
        mov     byte [si], 0
        mov     ecx, 10
.d:     xor     edx, edx
        div     ecx
        add     dl, '0'
        dec     si
        mov     [si], dl
        test    eax, eax
        jnz     .d
        call    print
        pop     si
        ret

; EAX printed as 8 hex digits.
print_hex32:
        push    si
        mov     si, numbuf
        mov     cx, 8
.h:     rol     eax, 4
        mov     dl, al
        and     dl, 0Fh
        add     dl, '0'
        cmp     dl, '9'
        jbe     .hd
        add     dl, 7
.hd:    mov     [si], dl
        inc     si
        loop    .h
        mov     byte [si], 0
        mov     si, numbuf
        call    print
        pop     si
        ret

; ---------------------------------------------------------------- data
msg_banner   db 'win98rw stage 0 loader', 13, 10, 0
msg_need386  db 'CPU: 8086/286, a 386 or newer is required', 13, 10, 0
msg_cpu386   db 'CPU: 386 class', 13, 10, 0
msg_cpu486   db 'CPU: 486 class, no CPUID', 13, 10, 0
msg_cpuid    db 'CPU: ', 0
msg_family   db ' family ', 0
msg_model    db ' model ', 0
msg_features db ' features ', 0
msg_crlf     db 13, 10, 0
msg_v86      db 'Running under a V86 monitor (EMM386/JemmEx). Boot without it.', 13, 10, 0
msg_extmem   db 'Extended memory: ', 0
msg_kib      db ' KiB', 13, 10, 0
msg_a20      db 'A20: enabled', 13, 10, 0
msg_a20fail  db 'A20: could not be enabled', 13, 10, 0
msg_pm       db 'Protected mode: entered and left', 13, 10, 0
msg_memok    db 'Memory above 1 MiB: ok', 13, 10, 0
msg_memfail  db 'Memory above 1 MiB: FAILED', 13, 10, 0
msg_done     db 'RESULT: PASS', 13, 10, 0
vga_tag      db 'W98RW PM', 0

testmode     db 0
has_cpuid    db 0
memtest_ok   db 0
             align 4
vendor       times 12 db 0
             db 0
             align 4
cpu_sig      dd 0
cpu_features dd 0
ext_kb       dd 0
lin_base     dd 0
rm_sp        dw 0
rm_seg       dw 0
numbuf       times 12 db 0

             align 8
gdt:         dq 0
             dq 00CF9A000000FFFFh       ; 08h code32, flat 4 GiB
             dq 00CF92000000FFFFh       ; 10h data32, flat 4 GiB
             dq 00009A000000FFFFh       ; 18h code16, base patched, 64 KiB
             dq 000092000000FFFFh       ; 20h data16, base patched, 64 KiB
gdt_end:
gdtr:        dw gdt_end - gdt - 1
             dd 0
idt_pm:      dw 0
             dd 0
idt_rm:      dw 03FFh
             dd 0
pm32_ptr:    dd 0
             dw SEL_CODE32

             align 16
stack_bottom: times 512 db 0
stack_top:
