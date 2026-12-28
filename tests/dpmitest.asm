; DPMITEST.COM - a small 32-bit DPMI client for the win98rw DPMI host:
; switches to protected mode, calls real mode (INT 31h/0300h and plain
; INT 21h reflection), creates 32-bit code and data descriptors, allocates
; and tests 1 MiB of extended memory, handles timer IRQs with its own
; protected-mode handler, uses DOS memory, and exits from protected mode.
; In a DOS window it also checks that the program got at least 470 KiB of
; conventional memory (check 17), and starts a copy of itself that becomes
; a DPMI client too while this one waits in real mode (check 18, a nested
; client: /N makes the copy exit with code 42 once in protected mode; this
; one's timer handler has to run meanwhile, check 28), and
; that a freed block comes back at its address (check 19) and that its
; DPMI memory has a limit (check 23). Everywhere it also checks that a
; timer IRQ chained to the host keeps registers and flags (20), exception
; handlers (21) and the coprocessor status (22), and with TESTVXD.VXD that
; its Call_When_VM_Returns hears of an interrupt simulated with 0300h (29).
; Usage: DPMITEST [/T] [/D]. /D: in VM 1 that the desktop handed over (DRUNTEST),
; also checks 14 and 15. Exit code = number of the failed check, 0 = pass.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16
N_DESCS equ     6000
        org     100h

start:
        cld
        call    parse_args
        mov     si, 81h                 ; /B: end with a broken stack (see .bad)
        movzx   cx, byte [80h]
.sw:    jcxz    .sw_done
        lodsb
        dec     cx
        cmp     al, '/'
        jne     .sw
        jcxz    .sw_done
        mov     al, [si]
        or      al, 20h
        cmp     al, 'k'                 ; /K: the same with a stack in the kernel
        jne     .notk
        mov     byte [badstack], 2
        jmp     .sw_done
.notk:  cmp     al, 'n'                 ; /N: the nested copy of check 18
        jne     .notn
        mov     byte [nested], 1
        jmp     .sw
.notn:  cmp     al, 'd'                 ; /D: VM 1 that the desktop handed over
        jne     .notd
        mov     byte [handed], 1
        jmp     .sw
.notd:  cmp     al, 'r'                 ; /R: an IRET to nowhere (see .bad)
        jne     .notr
        mov     byte [badstack], 3
        jmp     .sw_done
.notr:  cmp     al, 'b'
        jne     .sw
        mov     byte [badstack], 1
.sw_done:
        push    es                      ; this program's path, after the
        mov     es, [2Ch]               ; environment's strings and a count
        xor     di, di
.env:   cmp     word [es:di], 0
        je      .env_end
        inc     di
        cmp     di, 8000h
        jb      .env
.env_end:
        add     di, 4
        mov     si, selfpath
        mov     cx, 127
.path:  mov     al, [es:di]
        mov     [si], al
        inc     di
        inc     si
        test    al, al
        loopnz  .path
        pop     es
        mov     si, msg_banner
        call    print
        mov     [rmseg], cs

        mov     ax, cs                  ; conventional memory DOS gave us,
        dec     ax                      ; in KiB, before giving it back
        mov     es, ax
        mov     ax, [es:3]
        shr     ax, 6
        mov     [conv_kb], ax
        mov     di, conv_txt + 3        ; as text for the window's line
        mov     bx, 10
.kb:    xor     dx, dx
        div     bx
        add     dl, '0'
        mov     [di], dl
        dec     di
        test    ax, ax
        jnz     .kb
        push    cs
        pop     es

        mov     ah, 4Ah                 ; keep 64 KiB, give the rest back
        mov     bx, 1000h
        int     21h

        mov     ax, 1687h               ; 1: DPMI host with 32-bit support
        int     2Fh
        test    ax, ax
        jnz     .f1
        test    bl, 1
        jz      .f1
        mov     [entry], di
        mov     [entry+2], es
        mov     bx, si                  ; host private data
        mov     ah, 48h
        int     21h
        jc      .f1
        mov     es, ax
        mov     ax, 1                   ; 2: switch, as a 32-bit client
        call    far [entry]
        jc      .f2
        jmp     pm16
.f1:    mov     al, 1
        mov     si, msg_f1
        jmp     fail
.f2:    mov     al, 2
        mov     si, msg_f2
        jmp     fail

; ---- protected mode, 16-bit code segment ----
pm16:
        mov     [pm_ds], ds
        mov     [pm_cs], cs
        mov     si, msg_pm
        call    print                   ; INT 21h/02h reflected to real mode
        cmp     byte [nested], 0
        je      .outer
        ; the nested copy: the timer goes on to the outer copy's handler
        ; for 4 ticks in protected mode here; then it ends with a handler
        ; of its own still set
        sti
        mov     ax, 40h
        mov     es, ax
        mov     dx, [es:6Ch]
        mov     ecx, 40000000h
.nw:    mov     ax, [es:6Ch]
        sub     ax, dx
        cmp     ax, 4
        jae     .ngot
        dec     ecx
        jnz     .nw
        mov     ax, 4C2Bh               ; no ticks
        int     21h
.ngot:  cli
        mov     ax, 0205h
        mov     bl, 08h
        mov     cx, cs
        mov     edx, timer32
        int     31h
        mov     ax, 4C2Ah
        int     21h
.outer:

        mov     dword [rm_eax], 0900h   ; 3: INT 31h/0300h: DOS print string
        mov     dword [rm_edx], msg_dollar
        mov     ax, [rmseg]
        mov     [rm_ds], ax
        mov     ax, 0300h
        mov     bx, 21h
        xor     cx, cx
        push    ds
        pop     es
        mov     edi, rmcs
        int     31h
        mov     al, 3
        mov     si, msg_f3
        jc      fail

        mov     ax, 0400h               ; 4: version 0.90
        int     31h
        cmp     ax, 005Ah
        mov     al, 4
        mov     si, msg_f4
        jne     fail

        xor     ax, ax                  ; 5: 32-bit code descriptor
        mov     cx, 2
        int     31h
        mov     si, msg_f5
        jc      .f5
        mov     [code32], ax
        add     ax, 8
        mov     [mem_sel], ax
        mov     bx, [code32]
        movzx   edx, word [rmseg]
        shl     edx, 4
        mov     ecx, edx
        shr     ecx, 16
        mov     ax, 0007h
        int     31h
        jc      .f5
        mov     ax, 0008h
        xor     cx, cx
        mov     dx, 0FFFFh
        int     31h
        jc      .f5
        mov     ax, 0009h
        mov     cx, 40FAh               ; 32-bit, ring 3 code
        int     31h
        jc      .f5
        push    word [code32]
        push    word pm32
        retf
.f5:    mov     al, 5
        jmp     fail

; ---- protected mode, 32-bit code segment ----
        bits    32
pm32:
        mov     esi, msg_32
        call    print32

        mov     ax, 0501h               ; 6: allocate 1 MiB
        mov     bx, 10h
        xor     cx, cx
        int     31h
        jc      .f6
        mov     [mem_handle], di
        mov     [mem_handle+2], si
        mov     dx, cx                  ; linear base -> data descriptor
        mov     cx, bx
        mov     bx, [mem_sel]
        mov     ax, 0007h
        int     31h
        jc      .f6
        mov     ax, 0008h
        mov     cx, 000Fh
        mov     dx, 0FFFFh
        int     31h
        jc      .f6
        mov     ax, 0009h
        mov     cx, 40F2h               ; 32-bit, ring 3 data
        int     31h
        jc      .f6

        push    es                      ; 7: fill and verify 1 MiB
        mov     es, [mem_sel]
        xor     edi, edi
        mov     ecx, 40000h
        mov     eax, 12345678h
.fill:  stosd
        add     eax, 9E3779B9h
        loop    .fill
        xor     edi, edi
        mov     ecx, 40000h
        mov     eax, 12345678h
.chk:   cmp     [es:edi], eax
        jne     .f7
        add     edi, 4
        add     eax, 9E3779B9h
        loop    .chk
        pop     es
        mov     esi, msg_mem
        call    print32
        jmp     .t8
.f6:    mov     al, 6
        mov     esi, msg_f6
        jmp     fail32
.f7:    pop     es
        mov     al, 7
        mov     esi, msg_f7
        jmp     fail32

.t8:    cmp     byte [badstack], 0
        jne     .bad
        mov     ah, 30h                 ; 8: INT 21h reflected from 32-bit PM
        int     21h
        cmp     al, 3
        jae     .t9
        mov     al, 8
        mov     esi, msg_f8
        jmp     fail32

.t9:    mov     ax, 0204h               ; 9: own PM handler for the timer IRQ
        mov     bl, 08h
        int     31h
        mov     [old8], edx
        mov     [old8+4], cx
        mov     ax, 0205h
        mov     bl, 08h
        mov     cx, [code32]
        mov     edx, timer32
        int     31h
        sti
        mov     ecx, 10000000h
.w:     cmp     dword [ticks], 3
        jae     .got
        loop    .w
.got:   mov     ax, 0205h
        mov     bl, 08h
        mov     cx, [old8+4]
        mov     edx, [old8]
        int     31h
        cmp     dword [ticks], 3
        jae     .use16
.bad9:  mov     al, 9
        mov     esi, msg_f9
        jmp     fail32

        ; A 32-bit client may have a USE16 timer hook. The default
        ; handler at the end of the chain still consumes a 32-bit frame.
.use16: mov     dword [ticks], 0
        mov     ax, 0205h
        mov     bl, 08h
        mov     cx, [pm_cs]
        mov     edx, timer16
        int     31h
        jc      .bad9
        sti
        mov     ecx, 10000000h
.wait16:
        cmp     dword [ticks], 0
        jne     .got16
        loop    .wait16
.got16: mov     ax, 0205h
        mov     bl, 08h
        mov     cx, [old8+4]
        mov     edx, [old8]
        int     31h
        cmp     dword [ticks], 0
        je      .bad9
        mov     esi, msg_irq16
        call    print32
.t10:   mov     esi, msg_irq
        call    print32
        mov     ax, 0100h               ; 10: DOS memory through a selector
        mov     bx, 10h
        int     31h
        jc      .f10
        push    es
        mov     es, dx
        mov     dword [es:0], 0CAFEF00Dh
        cmp     dword [es:0], 0CAFEF00Dh
        pop     es
        jne     .f10
        mov     ax, 0101h
        int     31h
        jc      .f10

        mov     ax, 0502h               ; 11: free the 1 MiB block
        mov     di, [mem_handle]
        mov     si, [mem_handle+2]
        int     31h
        jc      .f11

        cli                             ; 12: the interrupt flag (a DOS VM's
        mov     ax, 0902h               ; client: virtual, CLI/STI trap)
        int     31h
        mov     bh, al
        sti
        mov     ax, 0902h
        int     31h
        cmp     bh, 0
        jne     .f12
        cmp     al, 1
        jne     .f12
        mov     ax, 0900h               ; disable: was on
        int     31h
        cmp     al, 1
        jne     .f12
        mov     ax, 0902h
        int     31h
        cmp     al, 0
        jne     .f12
        mov     ax, 0901h
        int     31h
        cmp     al, 0
        jne     .f12
        ; POPF sets it again after PUSHF and CLI, as sound libraries do it
        ; (at IOPL 0 POPF does not trap), also with a loop, a second pair
        ; and an INT 31h in between
        pushfd
        pop     ebx
        cli
        mov     ecx, 3000
.p12:   loop    .p12
        pushfd
        cli
        popfd
        mov     ax, 0902h
        int     31h
        push    ebx
        popfd
        mov     bh, al
        mov     ax, 0902h
        int     31h
        cmp     bh, 0
        jne     .f12
        cmp     al, 1
        jne     .f12

        mov     dx, 21h                 ; 13: port I/O, plain and string (a
        in      al, dx                  ; DOS VM's client: its virtual PIC)
        mov     bl, al
        push    es
        push    ds
        pop     es
        mov     edi, iobuf
        mov     ecx, 4
        cld
        rep     insb
        mov     esi, iobuf
        mov     ecx, 4
        rep     outsb
        pop     es
        in      al, 21h
        cmp     al, bl
        jne     .f13
        mov     ecx, 4
        mov     esi, iobuf
.c13:   lodsb
        cmp     al, bl
        jne     .f13
        loop    .c13
        mov     esi, msg_io
        call    print32

        ; 20: a timer IRQ whose protected-mode handler chains to the
        ; host's default one (to real mode, the BIOS) leaves the
        ; interrupted code's registers and flags as they were
        mov     ax, 0204h
        mov     bl, 08h
        int     31h
        mov     [old8], edx
        mov     [old8+4], cx
        mov     ax, 0205h
        mov     bl, 08h
        mov     cx, [code32]
        mov     edx, timer32
        int     31h
        mov     dword [ticks], 0
        mov     dword [spins], 400000000
        sti
        mov     byte [ok20], 0          ; why it failed: 1..4, 0 if it did not
.l20:   mov     ebp, 5A5AA5A5h
        mov     ebx, 3C3CC3C3h
        stc
        times 24 nop
        jnc     .c20                    ; 1: CF lost
        cmp     ebp, 5A5AA5A5h
        jne     .r20
        cmp     ebx, 3C3CC3C3h
        jne     .r20
        clc
        times 24 nop
        jc      .s20                    ; 2: CF appeared
        cmp     ebp, 5A5AA5A5h
        jne     .r20
        cmp     ebx, 3C3CC3C3h
        jne     .r20
        dec     dword [spins]
        jz      .t20                    ; 4: too few ticks
        cmp     dword [ticks], 6
        jb      .l20
        jmp     .y20
.c20:   mov     byte [ok20], 1
        jmp     .y20
.s20:   mov     byte [ok20], 2
        jmp     .y20
.r20:   mov     byte [ok20], 3          ; 3: EBP or EBX changed
        jmp     .y20
.t20:   mov     byte [ok20], 4
.y20:   mov     ax, 0205h
        mov     bl, 08h
        mov     cx, [old8+4]
        mov     edx, [old8]
        int     31h
        cmp     byte [ok20], 0
        jne     .f20
        mov     esi, msg_irqregs
        call    print32

        ; 21: exception handlers (0202h/0203h): a divide error goes to
        ; ours, which skips the DIV in the frame and returns with RETF;
        ; then one that chains to the host's handler, which passes it on
        ; to our protected-mode INT 0 handler
        mov     ax, 0202h
        mov     bl, 0
        int     31h
        jc      .f21
        mov     [oldexc0], edx
        mov     [oldexc0+4], cx
        mov     ax, 0203h
        mov     bl, 0
        mov     cx, [code32]
        mov     edx, exc0
        int     31h
        jc      .f21
        mov     dword [exc_count], 0
        mov     eax, 1
        xor     edx, edx
        xor     ebx, ebx
        div     ebx                     ; 2 bytes, skipped by exc0
        cmp     dword [exc_count], 1
        jne     .f21
        mov     ax, 0203h               ; chain to the host's handler
        mov     bl, 0
        mov     cx, [code32]
        mov     edx, exc0_chain
        int     31h
        jc      .f21
        mov     ax, 0204h
        mov     bl, 0
        int     31h
        mov     [oldint0], edx
        mov     [oldint0+4], cx
        mov     ax, 0205h
        mov     bl, 0
        mov     cx, [code32]
        mov     edx, int0
        int     31h
        mov     eax, 1
        xor     edx, edx
        xor     ebx, ebx
        div     ebx                     ; 2 bytes, skipped by int0
        mov     ax, 0205h
        mov     bl, 0
        mov     cx, [oldint0+4]
        mov     edx, [oldint0]
        int     31h
        mov     ax, 0203h
        mov     bl, 0
        mov     cx, [oldexc0+4]
        mov     edx, [oldexc0]
        int     31h
        jc      .f21
        cmp     dword [exc_count], 102
        jne     .f21
        mov     esi, msg_exc
        call    print32

        mov     ax, 0E00h               ; 22: the coprocessor (QEMU has one)
        int     31h
        jc      .f22
        test    al, 4
        jz      .f22
        cmp     al, 30h
        jb      .f22

        mov     ax, 000Dh               ; 24: a specific descriptor (one of
        mov     bx, 7Fh                 ; the first 16): free, then taken
        int     31h
        jc      .f24
        lsl     eax, ebx
        jnz     .f24
        mov     ax, 000Dh
        mov     bx, 7Fh
        int     31h
        jnc     .f24
        mov     ax, 0001h
        mov     bx, 7Fh
        push    es
        mov     es, bx
        int     31h
        mov     cx, es
        pop     es
        jc      .f24
        test    cx, cx                  ; the released selector was in ES
        jnz     .f24
        lsl     eax, ebx                ; the old descriptor must be gone
        jz      .f24
        lar     eax, ebx
        jz      .f24

        xor     ax, ax                  ; 30: more descriptors than the LDT
        mov     cx, 8192                ; begins with, but no more than fit
        int     31h
        jnc     .f30
        mov     dword [ldt_turns], 2    ; twice: freed ones are free again
.ldt:   xor     ax, ax
        mov     cx, N_DESCS
        int     31h
        jc      .f30
        movzx   ebx, ax
        push    ebx
        lea     ebx, [ebx + (N_DESCS - 1) * 8]  ; the last one: our data
        push    ebx
        mov     ebx, ds
        mov     ax, 0006h
        int     31h
        pop     ebx
        mov     ax, 0007h
        int     31h
        mov     ax, 0008h
        xor     ecx, ecx
        mov     edx, 0FFFFh
        int     31h
        push    es
        mov     es, bx
        mov     eax, [es:ldt_turns]
        pop     es
        cmp     eax, [ldt_turns]
        pop     ebx
        jne     .f30
        mov     ecx, N_DESCS
.ldtfr: mov     ax, 0001h
        int     31h
        jc      .f30
        add     ebx, 8
        loop    .ldtfr
        dec     dword [ldt_turns]
        jnz     .ldt
        mov     esi, msg_ldt
        call    print32

        call    clear_rmcs              ; 25: 0301h copies CX words of the
        mov     ax, [rmseg]             ; stack for the real-mode procedure
        mov     [rm_cs], ax
        mov     word [rm_ip], rm_words
        push    es
        push    ds
        pop     es
        push    word 1234h              ; the second word
        push    word 4321h              ; the first, at SS:SP
        mov     edi, rmcs
        mov     ax, 0301h
        xor     bx, bx
        mov     cx, 2
        int     31h
        lea     esp, [esp + 4]
        pop     es
        jc      .f25
        cmp     word [rm_eax], 4321h
        jne     .f25
        cmp     word [rm_edx], 1234h
        jne     .f25

        mov     ax, 0B00h               ; 26: a write watchpoint (0B00h-0B03h)
        movzx   ebx, word [rmseg]
        shl     ebx, 4
        add     ebx, wpvar
        mov     cx, bx
        shr     ebx, 16
        mov     dx, 0102h               ; 2 bytes, write
        int     31h
        jc      .f26
        mov     [wp_handle], bx
        mov     ax, 0B02h
        int     31h
        jc      .f26
        test    ax, 1
        jnz     .f26
        mov     ax, [wpvar]             ; a read: not triggered
        mov     ax, 0B02h
        mov     bx, [wp_handle]
        int     31h
        test    ax, 1
        jnz     .f26
        mov     word [wpvar], 5         ; a write: triggered, goes on
        mov     ax, 0B02h
        mov     bx, [wp_handle]
        int     31h
        jc      .f26
        test    ax, 1
        jnz     .wphit
        call    has_de                  ; a CPU without the debugging extensions
        jc      .f26                    ; may be 86Box, whose debug registers do
        mov     esi, msg_nowp           ; nothing by default: said, not failed
        mov     [wp_msg], esi           ; (test-qemu.sh does not accept it)
.wphit: mov     ax, 0B03h
        mov     bx, [wp_handle]
        int     31h
        mov     ax, 0B02h
        mov     bx, [wp_handle]
        int     31h
        test    ax, 1
        jnz     .f26
        mov     ax, 0B01h
        mov     bx, [wp_handle]
        int     31h
        jc      .f26
        mov     ax, 0B02h               ; cleared: no such watchpoint
        mov     bx, [wp_handle]
        int     31h
        jnc     .f26
        cmp     word [wpvar], 5
        jne     .f26
        mov     esi, [wp_msg]
        call    print32

        mov     ax, 1683h               ; in a DOS VM (not the system VM):
        int     2Fh
        cmp     bx, 1
        jne     .dosvm
        cmp     byte [handed], 0        ; VM 1 that the desktop handed to us
        je      .pass                   ; (/D, DRUNTEST): checks 14 and 15,
        jmp     .c14                    ; real-mode IRQs and callbacks go up
.dosvm:
        ; 16: in a DOS window, INT 10h passed on as a call of its vector
        ; (0302h, as DOS/4GW does) still reaches the window: mode 13h is
        ; shown there. Done before the messages DOSPRMPT looks for, as
        ; mode 3 clears the screen.
        mov     ax, 0D903h
        int     2Fh
        mov     [my_vm], ax
        call    read_hdr
        jc      .f16
        test    byte [hdr+3], 8         ; not a DOS window: nothing to check
        jz      .no16
        mov     eax, 13h
        call    vbios
        jc      .f16
        call    read_hdr
        jc      .f16
        mov     bl, [hdr+3]
        push    ebx
        mov     eax, 3
        call    vbios
        pop     ebx
        jc      .f16
        test    bl, 20h                 ; the window shows the graphics mode
        jz      .f16
        call    read_hdr
        jc      .f16
        test    byte [hdr+3], 1         ; and text again after mode 3
        jz      .f16
        mov     esi, msg_vbios
        call    print32
        mov     esi, msg_conv           ; 17: memory for DOS programs
        call    print32
        cmp     word [conv_kb], 470
        jb      .f17

.no16:
        mov     esi, msg_vm
        call    print32

        ; 31: a DOS program's DPMI client as on Windows 98: DS of a 32-bit
        ; client has the B bit (DOS/4GW goes by it); an exception handler
        ; runs on a stack of the host's below 64 KiB (DOS/4GW's is 16-bit
        ; code)
        movzx   eax, word [pm_ds]
        lar     eax, eax
        test    eax, 400000h
        jz      .f31
        mov     ax, 0202h
        mov     bl, 13
        int     31h
        mov     [old31], edx
        mov     [old31+4], cx
        mov     ax, 0203h
        mov     bl, 13
        mov     cx, [code32]
        mov     edx, exc31
        int     31h
        jc      .f31
        push    es
        mov     [esp31], esp
        mov     dword [back31], .b31
        mov     ax, 0FFFCh              ; no such descriptor
        mov     es, ax
.b31:   pop     es
        cmp     dword [n31], 1
        jne     .f31
        mov     ax, ss
        cmp     [ss31], ax
        je      .f31
        cmp     dword [sp31], 10000h
        jae     .f31
        mov     ax, 0203h
        mov     bl, 13
        mov     cx, [old31+4]
        mov     edx, [old31]
        int     31h
        jc      .f31
        mov     esi, msg_exc31
        call    print32

        ; 27: INT 2Fh AX=1681h/1682h (a critical section) and AX=168Eh
        ; (the program's title, which its window reads with AX=D914h)
        mov     ax, 1681h
        int     2Fh
        mov     ax, 1682h
        int     2Fh
        push    es
        push    ds
        pop     es
        mov     ax, 168Eh
        xor     dx, dx
        mov     edi, title27
        int     2Fh
        cmp     ax, 1
        jne     .f27p
        mov     ax, 168Eh
        mov     dx, 2
        mov     cx, 32
        mov     edi, tbuf27
        int     2Fh
        cmp     ax, 1
        jne     .f27p
        mov     esi, title27
        mov     edi, tbuf27
        mov     ecx, title27_len
        repe    cmpsb
        jne     .f27p
        mov     ax, 0D914h
        mov     bx, [my_vm]
        mov     ecx, 64
        mov     edi, tbuf27
        int     2Fh
        jc      .f27p
        mov     esi, title27
        mov     edi, tbuf27
        mov     ecx, title27_len
        repe    cmpsb
        jne     .f27p
        pop     es
        mov     esi, msg_title
        call    print32

        ; 23: a DOS VM's DPMI memory has a limit (half the RAM: 16 MiB with
        ; 32 MiB, 32 MiB with 64 MiB): 1 MiB blocks until the host refuses, then the
        ; machine still has memory, as System Shock wants. The limit is also
        ; at most the free memory less 4 MiB. On the 20 MB 486 that moves with
        ; what runs beside it: GUITEST, which opens a DOS window at its end, has
        ; 7 to 9 MiB left by then, more tests in it leave less. So 2 is the floor
        xor     ebp, ebp
.a23:   mov     ax, 0501h
        mov     bx, 10h
        xor     cx, cx
        int     31h
        jc      .e23
        mov     [blocks23 + ebp * 4], di
        mov     [blocks23 + ebp * 4 + 2], si
        inc     ebp
        cmp     ebp, 64
        jb      .a23
.e23:   mov     [n23], ebp
        push    es
        push    ds
        pop     es
        mov     edi, meminfo
        mov     ax, 0500h
        int     31h
        pop     es
.r23:   test    ebp, ebp                ; give them back
        jz      .c23
        dec     ebp
        mov     di, [blocks23 + ebp * 4]
        mov     si, [blocks23 + ebp * 4 + 2]
        mov     ax, 0502h
        int     31h
        jmp     .r23
.c23:   cmp     dword [n23], 64
        jae     .f23
        cmp     dword [n23], 2
        jb      .f23
        cmp     dword [meminfo], 100000h
        jb      .f23
        mov     esi, msg_limit
        call    print32

.c14:   mov     dword [ticks], 0        ; 14: a timer IRQ while the client is
        mov     ax, 0204h               ; in real mode reaches its protected-
        mov     bl, 08h                 ; mode handler (and chains to the BIOS)
        int     31h
        mov     [old8], edx
        mov     [old8+4], cx
        mov     ax, 0205h
        mov     bl, 08h
        mov     cx, [code32]
        mov     edx, timer32
        int     31h
        call    clear_rmcs
        mov     word [rm_ip], rm_wait
        mov     ax, [rmseg]
        mov     [rm_cs], ax
        mov     ax, 0301h
        xor     bh, bh
        xor     cx, cx
        push    es
        push    ds
        pop     es
        mov     edi, rmcs
        int     31h
        pop     es
        pushf
        mov     ax, 0205h
        mov     bl, 08h
        mov     cx, [old8+4]
        mov     edx, [old8]
        int     31h
        popf
        jc      .f14
        cmp     dword [ticks], 3
        jb      .f14
        mov     esi, msg_rmirq
        call    print32

        mov     ax, 0303h               ; 15: a real-mode callback: real-mode
        push    ds                      ; code far-calls it, the protected-
        push    es                      ; mode procedure runs and returns
        mov     esi, callback32
        mov     edi, rmcs2
        push    ds
        pop     es
        mov     ds, [code32]
        int     31h
        pop     es
        pop     ds
        jc      .f15
        mov     [cb_addr], dx
        mov     [cb_addr+2], cx
        call    clear_rmcs
        mov     [rm_ip], dx
        mov     [rm_cs], cx
        mov     dword [rm_eax], 1234h
        mov     ax, 0301h
        xor     bh, bh
        xor     cx, cx
        push    es
        push    ds
        pop     es
        mov     edi, rmcs
        int     31h
        pop     es
        jc      .f15
        cmp     dword [cb_count], 1
        jne     .f15
        cmp     word [rm_eax], 4321h    ; the callback's AX came back
        jne     .f15
        mov     ax, 0304h
        mov     dx, [cb_addr]
        mov     cx, [cb_addr+2]
        int     31h
        jc      .f15
        mov     esi, msg_cb
        call    print32
        cmp     byte [handed], 0
        jne     .pass

        ; 18: a copy of this program, started from protected mode through
        ; 0300h, enters protected mode while this client waits in real
        ; mode (a nested client: Fallout's DOS installer, under DOS/4GW,
        ; starts SOUND.EXE, under DOS/4GW too). This client goes on
        ; after it with its own descriptors. Its timer handler runs
        ; while the copy is in protected mode, and is still set after it
        ; (NESTPROB compares the details with Windows 98).
        mov     ax, 0204h
        mov     bl, 08h
        int     31h
        mov     [old8], edx
        mov     [old8+4], cx
        mov     ax, 0205h
        mov     bl, 08h
        mov     cx, [code32]
        mov     edx, timer32
        int     31h
        mov     dword [ticks], 0
        call    clear_rmcs
        mov     ax, [rmseg]
        mov     [rm_ds], ax
        mov     [rm_es], ax
        mov     [execpb+4], ax
        mov     [execpb+8], ax
        mov     [execpb+12], ax
        mov     dword [rm_eax], 4B00h
        mov     dword [rm_edx], selfpath
        mov     dword [rm_ebx], execpb
        call    rm_int21
        setc    bh
        mov     ecx, [ticks]
        mov     [ticks18], ecx
        push    ebx
        mov     ax, 0204h               ; still ours?
        mov     bl, 08h
        int     31h
        cmp     edx, timer32
        jne     .v18
        cmp     cx, [code32]
.v18:   pop     ebx
        setne   bl
        push    ebx
        mov     ax, 0205h
        mov     bl, 08h
        mov     cx, [old8+4]
        mov     edx, [old8]
        int     31h
        pop     ebx
        test    bx, bx
        jnz     .f18
        test    byte [rm_flags], 1
        jnz     .f18
        call    clear_rmcs
        mov     dword [rm_eax], 4D00h   ; its exit code
        call    rm_int21
        jc      .f18
        cmp     byte [rm_eax], 42
        jne     .f18
        cmp     dword [ticks18], 3
        jb      .f28
        mov     ax, 0006h               ; our descriptors are ours again
        mov     bx, [code32]
        int     31h
        jc      .f18
        shl     ecx, 16
        mov     cx, dx
        movzx   eax, word [rmseg]
        shl     eax, 4
        cmp     ecx, eax
        jne     .f18
        mov     esi, msg_nest
        call    print32
        mov     esi, msg_nestirq
        call    print32

        ; 19: a block freed and allocated again with the same size comes
        ; back at the same address, as from Windows 98's host (Fallout's
        ; HMI sound driver goes on using a freed music buffer)
        call    alloc64k                ; A, and B above it
        jc      .f19
        mov     [blk_lin], ebx
        push    dword [mem_handle]
        call    alloc64k
        pop     dword [blk_a]
        jc      .f19
        push    dword [mem_handle]      ; B's handle
        mov     eax, [blk_a]
        mov     [mem_handle], eax
        call    free_blk                ; A goes
        jc      .f19b
        call    alloc64k                ; and comes back where it was
        jc      .f19b
        push    ebx
        call    free_blk
        pop     ebx
        pop     dword [mem_handle]
        jc      .f19
        push    ebx
        call    free_blk                ; B
        pop     ebx
        jc      .f19
        cmp     ebx, [blk_lin]
        jne     .f19
        mov     esi, msg_reuse
        call    print32

.pass:  ; 29: TESTVXD.VXD hooks INT 66h; for AX=5679h it adds 1 to BX when
        ; the interrupt returns, after our handler has doubled BX
        mov     ax, 1684h
        mov     bx, 7A57h
        mov     cx, 2Fh
        call    rm_int
        jc      .f29
        cmp     word [rm_es], 0
        je      .p29                    ; not there
        mov     ax, 0200h
        mov     bl, 66h
        int     31h
        push    ecx
        push    edx
        mov     cx, [rmseg]
        mov     dx, rm66
        mov     ax, 0201h
        mov     bl, 66h
        int     31h
        mov     ax, 5679h
        mov     bx, 33
        mov     cx, 66h
        call    rm_int
        pop     edx
        pop     ecx
        mov     ax, 0201h
        mov     bl, 66h
        int     31h
        cmp     word [rm_ebx], 67
        jne     .f29
        mov     esi, msg_ret
        call    print32
.p29:   mov     esi, msg_pass
        call    print32
        mov     ax, 4C00h               ; exit straight from protected mode
        int     21h
.f10:   mov     al, 10
        mov     esi, msg_f10
        jmp     fail32
.f11:   mov     al, 11
        mov     esi, msg_f11
        jmp     fail32
.f12:   sti
        mov     al, 12
        mov     esi, msg_f12
        jmp     fail32
.f13:   mov     al, 13
        mov     esi, msg_f13
        jmp     fail32
.f14:   mov     al, 14
        mov     esi, msg_f14
        jmp     fail32
.f15:   mov     al, 15
        mov     esi, msg_f15
        jmp     fail32
.f16:   mov     al, 16
        mov     esi, msg_f16
        jmp     fail32
.f17:   mov     al, 17
        mov     esi, msg_f17
        jmp     fail32
.f18:   mov     al, 18
        mov     esi, msg_f18
        jmp     fail32
.f28:   mov     al, 28
        mov     esi, msg_f28
        jmp     fail32
.f19b:  pop     dword [mem_handle]
.f19:   mov     al, 19
        mov     esi, msg_f19
        jmp     fail32
.f20:   mov     al, 20
        mov     esi, msg_f20
        jmp     fail32
.f21:   mov     al, 21
        mov     esi, msg_f21
        jmp     fail32
.f22:   mov     al, 22
        mov     esi, msg_f22
        jmp     fail32
.f23:   mov     eax, [n23]              ; what it got, for the log
        mov     edi, d23a + 5
        call    dec32
        mov     eax, [meminfo]
        shr     eax, 10
        mov     edi, d23b + 7
        call    dec32
        mov     esi, msg_d23
        call    print32
        mov     al, 23
        mov     esi, msg_f23
        jmp     fail32
.f24:   mov     al, 24
        mov     esi, msg_f24
        jmp     fail32
.f25:   mov     al, 25
        mov     esi, msg_f25
        jmp     fail32
.f26:   mov     al, 26
        mov     esi, msg_f26
        jmp     fail32
.f31:   mov     al, 31
        mov     esi, msg_f31
        jmp     fail32
.f30:   mov     al, 30
        mov     esi, msg_f30
        jmp     fail32
.f29:   mov     al, 29
        mov     esi, msg_f29
        jmp     fail32
.f27p:  pop     es
        mov     al, 27
        mov     esi, msg_f27
        jmp     fail32


; DPMITEST /B and /K: a client whose stack pointer is garbage (/B: unmapped
; memory, /K: the kernel's own) when an interrupt
; arrives for its protected-mode handler, and that hands the host a
; pointer into the kernel. The host must end the client (a fault report
; in the log) and DOS must go on; getting past either is a failure.
; /R: the host's default INT 1Ch gets a frame whose CS is no selector.
.bad:   mov     esi, msg_bad
        call    print32
        cmp     byte [badstack], 3
        jne     .stk
        mov     ax, 0204h
        mov     bl, 1Ch
        int     31h
        mov     [old8], edx
        mov     [old8+4], cx
        pushfd
        push    dword 0FFFCh
        push    dword 1234h
        jmp     far [old8]
.stk:
        mov     ax, 0204h
        mov     bl, 08h
        int     31h
        mov     [old8], edx
        mov     [old8+4], cx
        mov     ax, 0205h
        mov     bl, 08h
        mov     cx, [code32]
        mov     edx, timer32
        int     31h
        cmp     byte [badstack], 2
        jne     .nomap
        mov     ax, 0007h               ; /K: the block's selector now points into
        mov     bx, [mem_sel]           ; the kernel, and the stack at its code
        mov     cx, 0C001h              ; (C0010000h + F1000h = C0101000h)
        xor     dx, dx
        int     31h
        mov     ss, [mem_sel]
        mov     esp, 000F1000h
        jmp     .go
.nomap: mov     ss, [mem_sel]           ; the 1 MiB block, as a 32-bit stack
        mov     esp, 80000000h          ; far past its end: nothing is mapped there
.go:    sti
        mov     ecx, 40000000h
.spin:  loop    .spin
        mov     al, 12
        out     0F4h, al
        jmp     $

; the header of this VM's screen (INT 2Fh AX=D906h) into hdr; CF on error
read_hdr:
        push    es
        push    ds
        pop     es
        mov     ax, 0D906h
        mov     bx, [my_vm]
        mov     ecx, 16
        mov     edi, hdr
        int     2Fh
        pop     es
        ret

; INT 10h AX=EAX the way DOS/4GW passes it on: 0302h to the vector
vbios:
        push    eax
        call    clear_rmcs
        pop     eax
        mov     [rm_eax], eax
        mov     ax, 0200h
        mov     bl, 10h
        int     31h
        mov     [rm_ip], dx
        mov     [rm_cs], cx
        mov     ax, 0302h
        xor     bh, bh
        xor     cx, cx
        push    es
        push    ds
        pop     es
        mov     edi, rmcs
        int     31h
        pop     es
        ret

; 64 KiB through 0501h: EBX = its linear address, the handle in
; mem_handle; CF on error
alloc64k:
        mov     ax, 0501h
        mov     bx, 1
        xor     cx, cx
        int     31h
        jc      .x
        mov     [mem_handle], di
        mov     [mem_handle+2], si
        shl     ebx, 16
        mov     bx, cx
        clc                             ; SHL left a bit of EBX in CF
.x:     ret

; the block of mem_handle back (0502h); CF on error
free_blk:
        mov     ax, 0502h
        mov     di, [mem_handle]
        mov     si, [mem_handle+2]
        int     31h
        ret

        bits    16
rm66:   add     bx, bx
        iret
        bits    32

; real-mode INT CL with AX and BX (0300h); the results in rmcs
rm_int: push    es
        push    eax
        call    clear_rmcs
        pop     eax
        mov     [rm_eax], ax
        mov     [rm_ebx], bx
        push    ds
        pop     es
        mov     edi, rmcs
        mov     bl, cl
        mov     bh, 0
        xor     cx, cx
        mov     ax, 0300h
        int     31h
        pop     es
        ret

; INT 21h with the registers in rmcs (0300h)
rm_int21:
        push    es
        push    ds
        pop     es
        mov     edi, rmcs
        mov     ax, 0300h
        mov     bx, 21h
        xor     cx, cx
        int     31h
        pop     es
        ret

clear_rmcs:
        push    edi
        push    ecx
        push    es
        push    ds
        pop     es
        mov     edi, rmcs
        mov     ecx, 50
        xor     al, al
        cld
        rep     stosb
        pop     es
        pop     ecx
        pop     edi
        ret

; check 25's real-mode procedure (0301h, CX=2): AX, DX = the words the
; host copied above the return address
        bits    16
rm_words:
        push    bp
        mov     bp, sp
        mov     ax, [bp + 6]
        mov     dx, [bp + 8]
        pop     bp
        retf
        bits    32

; the real-mode callback: DS:ESI = the real-mode stack, ES:EDI = the
; real-mode registers; returns as a RETF there would
callback32:
        push    eax
        push    ds
        mov     ds, [cs:pm_ds]
        inc     dword [cb_count]
        pop     ds
        mov     word [es:edi+1Ch], 4321h    ; AX for real mode
        mov     ax, [esi]
        mov     [es:edi+2Ah], ax            ; IP
        mov     ax, [esi+2]
        mov     [es:edi+2Ch], ax            ; CS
        add     word [es:edi+2Eh], 4        ; SP
        pop     eax
        iretd

; exception 0, DPMI frame: return CS:EIP, error code, EIP, CS, EFLAGS, ESP, SS
exc0:   push    ds
        mov     ds, [cs:pm_ds]
        inc     dword [exc_count]
        pop     ds
        add     dword [esp+12], 2       ; past the DIV
        retf

; exception 13 of check 31: on to [back31] with the stack pointer [esp31]
exc31:  push    ds
        push    eax
        mov     ds, [cs:pm_ds]
        inc     dword [n31]
        mov     [ss31], ss
        mov     [sp31], esp
        mov     eax, [back31]
        mov     [esp+8+12], eax
        movzx   eax, word [code32]
        mov     [esp+8+16], eax
        mov     eax, [esp31]
        mov     [esp+8+24], eax
        pop     eax
        pop     ds
        retf

; exception 0 passed on to the host's handler, which sends it to int0
exc0_chain:
        push    ds
        mov     ds, [cs:pm_ds]
        add     dword [exc_count], 100
        pop     ds
        jmp     far [cs:oldexc0]

; INT 0 in protected mode: an interrupt frame at the DIV
int0:   push    ds
        mov     ds, [cs:pm_ds]
        inc     dword [exc_count]
        pop     ds
        add     dword [esp], 2
        iretd

        bits    16
timer16:
        push    ds
        mov     ds, [cs:pm_ds]
        inc     dword [ticks]
        pop     ds
        jmp     dword far [cs:old8]
        bits    32

timer32:
        push    ds
        mov     ds, [cs:pm_ds]
        inc     dword [ticks]
        pop     ds
        jmp     far [cs:old8]           ; chain to the host's default handler

; ESI = string, printed with INT 21h/02h (reflected) and to port 0E9h
; eax as decimal digits ending at edi
dec32:  push    ecx
        push    edx
        mov     ecx, 10
.l:     xor     edx, edx
        div     ecx
        add     dl, '0'
        mov     [edi], dl
        dec     edi
        test    eax, eax
        jnz     .l
        pop     edx
        pop     ecx
        ret

; CF=1: CPUID reports the debugging extensions (DE, EDX bit 2)
has_de: pushad
        pushfd
        pop     eax
        mov     ecx, eax
        xor     eax, 200000h            ; EFLAGS.ID: is there a CPUID?
        push    eax
        popfd
        pushfd
        pop     eax
        xor     eax, ecx
        test    eax, 200000h
        jz      .no                     ; (test clears CF)
        cpu     586
        xor     eax, eax
        cpuid
        test    eax, eax
        jz      .no
        mov     eax, 1
        cpuid
        cpu     386
        bt      edx, 2
.no:    popad
        ret

print32:
        push    eax
        push    edx
.n:     lodsb
        test    al, al
        jz      .e
        cmp     byte [testmode], 0
        je      .nd
        out     0E9h, al
.nd:    mov     dl, al
        mov     ah, 2
        int     21h
        jmp     .n
.e:     pop     edx
        pop     eax
        ret

fail32: call    print32
        cmp     byte [testmode], 0
        je      .x
        out     0F4h, al
.x:     mov     ah, 4Ch
        int     21h

        bits    16
; real mode, through 0301h: waits for 4 BIOS timer ticks with interrupts on
rm_wait:
        sti
        push    es
        push    ax
        push    cx
        push    dx
        mov     ax, 40h
        mov     es, ax
        mov     cx, 4
        mov     dx, [es:6Ch]
.l:     cmp     dx, [es:6Ch]
        je      .l
        mov     dx, [es:6Ch]
        loop    .l
        pop     dx
        pop     cx
        pop     ax
        pop     es
        retf

%include "common.inc"

msg_banner db 'DPMITEST', 13, 10, 0
msg_bad    db 'DPMITEST: breaking the stack, the host must end this program', 13, 10, 0
badstack   db 0
msg_pm     db 'Protected mode: entered, INT 21h reflection works', 13, 10, 0
msg_dollar db 'Real-mode call through INT 31h/0300h works', 13, 10, '$'
msg_32     db '32-bit code segment running', 13, 10, 0
msg_mem    db '1 MiB of extended memory allocated and verified', 13, 10, 0
msg_irq16  db 'DPMITEST: USE16 timer in a 32-bit client', 13, 10, 0
msg_irq    db 'Timer IRQs reach the protected-mode handler', 13, 10, 0
msg_f1     db 'FAIL 1: no DPMI host with 32-bit support', 13, 10, 0
msg_f2     db 'FAIL 2: mode switch failed', 13, 10, 0
msg_f3     db 'FAIL 3: INT 31h/0300h failed', 13, 10, 0
msg_f4     db 'FAIL 4: wrong DPMI version', 13, 10, 0
msg_f5     db 'FAIL 5: descriptor management failed', 13, 10, 0
msg_f6     db 'FAIL 6: memory allocation failed', 13, 10, 0
msg_f7     db 'FAIL 7: memory verify failed', 13, 10, 0
msg_f8     db 'FAIL 8: INT 21h reflection from 32-bit code failed', 13, 10, 0
msg_f9     db 'FAIL 9: no timer IRQs in the protected-mode handler', 13, 10, 0
msg_f10    db 'FAIL 10: DOS memory allocation failed', 13, 10, 0
msg_f11    db 'FAIL 11: freeing memory failed', 13, 10, 0
msg_io     db 'Port I/O and string I/O work', 13, 10, 0
msg_vm     db 'In a DOS VM with a host of its own', 13, 10, 0
msg_rmirq  db 'Timer IRQs in real mode reach the protected-mode handler', 13, 10, 0
msg_cb     db 'A real-mode callback ran', 13, 10, 0
msg_f12    db 'FAIL 12: the interrupt flag (CLI/STI, 0900h-0902h)', 13, 10, 0
msg_f13    db 'FAIL 13: port I/O', 13, 10, 0
msg_f14    db 'FAIL 14: no timer IRQs from real mode in the protected-mode handler', 13, 10, 0
msg_f15    db 'FAIL 15: real-mode callback (0303h)', 13, 10, 0
msg_conv   db 'DPMITEST: conventional memory in the DOS window: '
conv_txt   db '     KiB', 13, 10, 0
conv_kb    dw 0
msg_f17    db 'FAIL 17: less than 470 KiB of conventional memory in the DOS window', 13, 10, 0
msg_vbios  db 'INT 10h through 0302h sets a mode the DOS window shows', 13, 10, 0
msg_f16    db 'FAIL 16: INT 10h through 0302h in a DOS window', 13, 10, 0
msg_nest   db 'DPMITEST: a nested client ran', 13, 10, 0
msg_nestirq db 'DPMITEST: the outer client', 39, 's timer handler ran meanwhile', 13, 10, 0
msg_f28    db 'FAIL 28: no timer IRQs for the outer client while a nested one runs', 13, 10, 0
msg_f18    db 'FAIL 18: a nested client (a DPMI program started by a client)', 13, 10, 0
msg_reuse  db 'DPMITEST: a freed block comes back at its address', 13, 10, 0
msg_f19    db 'FAIL 19: a block allocated again after 0502h is somewhere else', 13, 10, 0
blk_lin    dd 0
blk_a      dd 0
msg_irqregs db 'A chained timer IRQ keeps the registers and flags', 13, 10, 0
msg_f20    db 'FAIL 20: a chained timer IRQ changed registers or flags', 13, 10, 0
msg_exc    db 'Exception handlers (0203h) and the host', 39, 's (to INT 0) work', 13, 10, 0
msg_f21    db 'FAIL 21: exception handlers (0202h/0203h)', 13, 10, 0
msg_f22    db 'FAIL 22: coprocessor status (0E00h)', 13, 10, 0
msg_limit  db 'DPMITEST: the DOS VM', 39, 's DPMI memory has a limit, the machine has more', 13, 10, 0
msg_d23    db 'DPMITEST 23: 1 MiB blocks '
d23a       db '      , largest free block KiB '
d23b       db '        ', 13, 10, 0
msg_f23    db 'FAIL 23: DPMI memory limit of a DOS VM (0501h until refused, then 0500h)', 13, 10, 0
msg_f24    db 'FAIL 24: a specific LDT descriptor (000Dh)', 13, 10, 0
msg_f25    db 'FAIL 25: 0301h with words of the stack copied', 13, 10, 0
msg_wp     db 'DPMITEST: a watchpoint (0B00h) triggered on a write', 13, 10, 0
msg_nowp   db 'DPMITEST: no watchpoint hit (CPU without DE; 86Box: see docs/TESTING.md)', 13, 10, 0
wp_msg     dd msg_wp
msg_f26    db 'FAIL 26: debug watchpoints (0B00h-0B03h)', 13, 10, 0
msg_title  db 'DPMITEST: INT 2Fh AX=168Eh sets the title its window reads', 13, 10, 0
msg_f27    db 'FAIL 27: INT 2Fh AX=1681h/1682h/168Eh in a DOS VM', 13, 10, 0
msg_ret    db 'DPMITEST: a VxD hears when an interrupt of 0300h returns', 13, 10, 0
msg_ldt    db 'DPMITEST: thousands of LDT descriptors', 13, 10, 0
msg_f30    db 'FAIL 30: 6000 LDT descriptors at once (0000h)', 13, 10, 0
ldt_turns  dd 0
msg_exc31  db 'DPMITEST: an exception handler has a stack of its own', 13, 10, 0
msg_f31    db 'FAIL 31: a DOS VM', 39, 's exception handler and its stack', 13, 10, 0
msg_f29    db 'FAIL 29: Call_When_VM_Returns for an interrupt of 0300h', 13, 10, 0
title27    db 'DPMITEST title', 0
title27_len equ $ - title27
tbuf27     times 64 db 0
           align 2
wpvar      dw 0
wp_handle  dw 0
msg_pass   db 'DPMITEST: PASS', 13, 10, 0
nested     db 0
handed     db 0                 ; /D
exec_tail  db 3, ' /N', 13
execpb     dw 0, exec_tail, 0, exec_fcb, 0, exec_fcb, 0
exec_fcb   times 16 db 0
selfpath   times 128 db 0
           align 4
entry      dd 0
old8       dd 0
           dw 0
ticks      dd 0
ticks18    dd 0
spins      dd 0
ok20       db 0
           align 4
exc_count  dd 0
oldexc0    dd 0
           dw 0
           align 4
oldint0    dd 0
           dw 0
           align 4
n23        dd 0
meminfo    times 48 db 0
blocks23   times 64 dd 0
cb_count   dd 0
cb_addr    dd 0
iobuf      dd 0
mem_handle dd 0
rmseg      dw 0
my_vm      dw 0
hdr        times 16 db 0
pm_ds      dw 0
pm_cs      dw 0
           align 4
old31      dd 0, 0
esp31      dd 0
back31     dd 0
n31        dd 0
sp31       dd 0
ss31       dw 0
code32     dw 0
mem_sel    dw 0
           align 4
rmcs:
rm_edi     dd 0
rm_esi     dd 0
rm_ebp     dd 0
           dd 0
rm_ebx     dd 0
rm_edx     dd 0
rm_ecx     dd 0
rm_eax     dd 0
rm_flags   dw 0
rm_es      dw 0
rm_ds      dw 0
rm_fs      dw 0
rm_gs      dw 0
rm_ip      dw 0
rm_cs      dw 0
rm_sp      dw 0
rm_ss      dw 0
           align 4
rmcs2      times 50 db 0
