; VXDTEST.COM - checks the VxD layer through TESTVXD.VXD (loaded by
; W98RW TESTVXD.VXD): the V86 API entry from INT 2Fh AX=1684h, its init
; messages, a Hook_V86_Int_Chain hook, an Install_IO_Handler port, reads
; through the VM's High_Linear view and the per-VM control block area.
; Usage: VXDTEST [/T]. Exit codes:
;   1 no V86 API entry for TESTVXD      2 an unknown device got an entry
;   3 wrong answer or init stages       4 VM id / created / destroyed wrong
;   5 INT 66h hook did not take AX=5678h  6 hook did not pass other calls on
;   7 I/O handler on port 1E0h wrong    8 High_Linear sum wrong
;   9 control block area wrong          10 nested execution / DOS from a VxD
;  11 V86 callback                    12 RTC IRQ through VPICD
;  13 V86 breakpoint
;  14 the Sound Blaster node from BLASTER (A220 I5 D1 H5): CONFIGMG did not
;     give it to TESTVXD (PNP_NEW_DEVNODE, MMDEVLDR, CONFIG_START), or its
;     resources, name or IRQ descriptor are wrong. Without BLASTER, or with
;     a BLASTER set after W98RW started (not in test mode), it is skipped
;  15 VMM services: VXDLDR, semaphores (also a wait that an IRQ 8 ends),
;     global V86 data (flags, kept resident after initialisation),
;     V86MMGR, page services, PCI reads, a kernel function by INT 2Eh, the
;     temporary V86 data area or local I/O
;     trapping of port 1E0h
;
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16
        org     100h

TESTVXD_ID equ 7A57h

start:
        cld
        call    parse_args
        mov     si, msg_banner
        call    print

        mov     ax, 1684h               ; unknown device: ES:DI = 0:0
        mov     bx, 7A56h
        mov     di, 1234h
        push    ds
        pop     es
        int     2Fh
        mov     ax, es
        or      ax, di
        jz      .unk_ok
        mov     al, 2
        mov     si, msg_f2
        jmp     fail
.unk_ok:
        mov     ax, 1684h
        mov     bx, TESTVXD_ID
        xor     di, di
        mov     es, di
        int     2Fh
        mov     [api], di
        mov     [api + 2], es
        mov     ax, es
        or      ax, di
        jnz     .have
        mov     al, 1
        mov     si, msg_f1
        jmp     fail
.have:  push    ds
        pop     es

        xor     ax, ax                  ; state
        call    far [api]
        jc      .bad3
        cmp     ax, 5739h
        jne     .bad3
        cmp     bx, 0Fh                 ; Sys_Critical_Init .. Sys_VM_Init
        jne     .bad3
        cmp     ch, 4                   ; VMM 4.x
        jne     .bad3
        cmp     dx, 1                   ; VM 1
        jne     .bad4
        mov     [created], si
        mov     [destroyed], di
        jmp     .state_ok
.bad3:  mov     al, 3
        mov     si, msg_f3
        jmp     fail
.bad4:  mov     al, 4
        mov     si, msg_f4
        jmp     fail
.state_ok:
        mov     si, msg_state
        call    print
        mov     ax, [created]
        call    print_dec
        mov     si, msg_destroyed
        call    print
        mov     ax, [destroyed]
        call    print_dec
        mov     si, msg_crlf
        call    print
        mov     ax, [created]           ; VMTEST ran before us and ended its VM
        test    ax, ax
        jz      .bad4
        cmp     ax, [destroyed]
        jne     .bad4

        ; INT 66h: the VxD hook answers AX=5678h, our IVT handler the rest
        xor     ax, ax
        mov     es, ax
        mov     eax, [es:66h * 4]
        mov     [old66], eax
        mov     word [es:66h * 4], int66
        mov     [es:66h * 4 + 2], cs
        mov     ax, 5678h
        int     66h
        mov     bx, ax
        mov     ax, 1111h
        int     66h
        mov     cx, ax
        mov     eax, [old66]
        mov     [es:66h * 4], eax
        push    ds
        pop     es
        cmp     bx, 8765h
        je      .h1
        mov     al, 5
        mov     si, msg_f5
        jmp     fail
.h1:    cmp     cx, 0BADh
        je      .h2
        mov     al, 6
        mov     si, msg_f6
        jmp     fail
.h2:
        ; port 1E0h: byte and word, read = written XOR 0A5h
        mov     dx, 1E0h
        mov     al, 3Ch
        out     dx, al
        in      al, dx
        cmp     al, 3Ch ^ 0A5h
        jne     .bad7
        mov     ax, 1234h
        out     dx, ax
        in      ax, dx
        cmp     ax, 1234h ^ 0A5h
        je      .io_ok
.bad7:  mov     al, 7
        mov     si, msg_f7
        jmp     fail
.io_ok:
        ; sum of bytes at DS:SI, read by the VxD through High_Linear
        mov     ax, 1
        mov     si, sumdata
        mov     cx, sumdata_len
        call    far [api]
        cmp     ax, SUM
        je      .sum_ok
        mov     al, 8
        mov     si, msg_f8
        jmp     fail
.sum_ok:
        mov     ax, 2
        mov     bx, 4A4Bh
        call    far [api]
        mov     ax, 3
        call    far [api]
        cmp     ax, 4A4Bh
        je      .cb_ok
        mov     al, 9
        mov     si, msg_f9
        jmp     fail
.cb_ok:
        mov     ax, 4                   ; what TESTVXD got from VM 1 during init
        call    far [api]
        cmp     bx, [100h]              ; our own first two bytes
        jne     .bad10
        int     12h
        cmp     cx, ax
        jne     .bad10
        test    dl, dl
        jnz     .n_ok
.bad10: mov     al, 10
        mov     si, msg_f10
        jmp     fail
.n_ok:  mov     ax, 5
        call    far [api]
        mov     [cb], cx
        mov     [cb + 2], dx
        or      cx, dx
        jz      .bad11
        xor     ax, ax
        call    far [cb]
        cmp     ax, 1234h
        je      .cb2_ok
.bad11: mov     al, 11
        mov     si, msg_f11
        jmp     fail
.cb2_ok:
        mov     si, msg_nested
        call    print
        call    rtc_test
        jnc     .rtc_ok
        mov     al, 12
        mov     si, msg_f12
        jmp     fail
.rtc_ok:
        mov     si, msg_rtc
        call    print
        mov     ax, 9                   ; breakpoint on bp_site
        mov     bx, cs
        mov     cx, .bp_site
        call    far [api]
        jc      .bad13
        xor     ax, ax
.bp_site:
        nop
        cmp     ax, 4242h
        je      .bp_ok
.bad13: mov     al, 13
        mov     si, msg_f13
        jmp     fail
.bp_ok:
        call    svc_test
        jnc     .svc_ok
        mov     al, 15
        mov     si, msg_f15
        jmp     fail
.svc_ok:
        mov     si, msg_svc
        call    print
        call    pnp_test
        jnc     .pnp_ok
        mov     al, 14
        mov     si, msg_f14
        jmp     fail
.pnp_ok:
        mov     si, msg_pass
        call    print
        xor     al, al
        jmp     finish

int66:  mov     ax, 0BADh
        iret

; What TESTVXD saw of the newer VMM services at init, then local trapping:
; with port 1E0h untrapped in this VM a read goes to the hardware (nothing
; there), not to TESTVXD's handler. CF = 1 on failure.
svc_test:
        cmp     word [sem_wait], 'OK'
        jne     .bad
        mov     ax, 0Bh
        call    far [api]
        cmp     bx, 0FFh
        je      .trap
        push    bx
        mov     si, msg_svc_bits
        call    print
        pop     ax
        call    print_dec
        mov     si, msg_crlf
        call    print
        jmp     .bad
.trap:
        mov     dx, 1E0h
        mov     al, 3Ch
        out     dx, al                  ; trapped: TESTVXD keeps 3Ch
        mov     ax, 0Ch
        call    far [api]
        mov     dx, 1E0h
        in      al, dx
        cmp     al, 3Ch ^ 0A5h
        je      .back
        mov     ax, 0Dh
        call    far [api]
        mov     dx, 1E0h
        in      al, dx
        cmp     al, 3Ch ^ 0A5h
        jne     .bad
        clc
        ret
.back:  mov     ax, 0Dh                 ; trap it again before failing
        call    far [api]
.bad:   stc
        ret

; The Sound Blaster node: TESTVXD got it and found the resources that
; BLASTER describes. CF = 1 on failure; skipped (CF = 0) without BLASTER.
pnp_test:
        call    get_blaster
        jc      .skip
        mov     ax, 0Ah
        call    far [api]
        test    bx, bx
        jnz     .have
        cmp     byte [testmode], 0      ; BLASTER set after W98RW started
        je      .skip
.have:  cmp     bx, 3Fh
        jne     .bad
        cmp     cx, [base]
        jne     .bad
        cmp     dl, [irq]
        jne     .bad
        cmp     dh, [dma8]
        jne     .bad
        mov     ax, si
        cmp     al, [dma16]
        jne     .bad
        mov     si, msg_pnp
        call    print
        clc
        ret
.bad:   stc
        ret
.skip:  mov     si, msg_pnp_skip
        call    print
        clc
        ret

; TESTVXD owns IRQ 8. Let the RTC interrupt at 1024 Hz until our INT 70h
; handler has run 16 times (or 2 seconds pass), then check that TESTVXD saw
; as many hardware interrupts, virtual ones and EOIs. CF = 1 on failure.
rtc_test:
        mov     ax, 7
        call    far [api]
        jc      .ret
        push    es
        xor     ax, ax
        mov     es, ax
        cli
        mov     eax, [es:70h * 4]
        mov     [old70], eax
        mov     word [es:70h * 4], int70
        mov     [es:70h * 4 + 2], cs
        in      al, 0A1h
        mov     [old_a1], al
        and     al, 0FEh
        out     0A1h, al
        in      al, 21h
        mov     [old_21], al
        and     al, 0FBh
        out     21h, al
        mov     al, 0Bh                 ; periodic interrupt on
        out     70h, al
        in      al, 71h
        mov     [old_rtcb], al
        or      al, 40h
        mov     ah, al
        mov     al, 0Bh
        out     70h, al
        mov     al, ah
        out     71h, al
        sti
        mov     ebx, [es:46Ch]
.wait:  cmp     word [ticks70], 16
        jae     .done
        mov     eax, [es:46Ch]
        sub     eax, ebx
        cmp     eax, 36
        jb      .wait
.done:  mov     ax, 0Eh                 ; a VxD waits for an IRQ in ring 0
        call    far [api]
        mov     [sem_wait], ax
        cli
        mov     al, 0Bh
        out     70h, al
        mov     al, [old_rtcb]
        out     71h, al
        mov     al, 0Ch
        out     70h, al
        in      al, 71h
        mov     al, [old_a1]
        out     0A1h, al
        mov     al, [old_21]
        out     21h, al
        mov     eax, [old70]
        mov     [es:70h * 4], eax
        sti
        pop     es
        mov     ax, 8
        call    far [api]
        jc      .ret
        cmp     word [ticks70], 16
        jb      .bad
        mov     ax, 6
        call    far [api]
        cmp     bx, 16
        jb      .bad
        cmp     cx, [ticks70]
        jb      .bad
        cmp     dx, [ticks70]
        jb      .bad
        clc
        ret
.bad:   stc
.ret:   ret

int70:  inc     word [cs:ticks70]
        push    ax
        mov     al, 20h
        out     0A0h, al
        out     20h, al
        pop     ax
        iret

; AX printed in decimal
print_dec:
        push    si
        mov     si, numbuf + 6
        mov     byte [si], 0
        mov     bx, 10
.d:     xor     dx, dx
        div     bx
        add     dl, '0'
        dec     si
        mov     [si], dl
        test    ax, ax
        jnz     .d
        call    print
        pop     si
        ret

%include "common.inc"
%include "blaster.inc"

msg_banner db 'VXDTEST: VxD services through TESTVXD', 13, 10, 0
msg_state  db 'VXDTEST: TESTVXD saw all init messages; VMs created ', 0
msg_destroyed db ', destroyed ', 0
msg_crlf   db 13, 10, 0
msg_pass   db 'VXDTEST: PASS', 13, 10, 0
msg_f1     db 'VXDTEST: FAIL 1: no V86 API entry for TESTVXD (loaded?)', 13, 10, 0
msg_f2     db 'VXDTEST: FAIL 2: an unknown device id got an entry point', 13, 10, 0
msg_f3     db 'VXDTEST: FAIL 3: wrong state from TESTVXD', 13, 10, 0
msg_f4     db 'VXDTEST: FAIL 4: wrong VM id or Create_VM/Destroy_VM count', 13, 10, 0
msg_f5     db 'VXDTEST: FAIL 5: Hook_V86_Int_Chain hook did not answer', 13, 10, 0
msg_f6     db 'VXDTEST: FAIL 6: hook did not pass the INT on', 13, 10, 0
msg_f7     db 'VXDTEST: FAIL 7: I/O handler on port 1E0h', 13, 10, 0
msg_f8     db 'VXDTEST: FAIL 8: High_Linear read', 13, 10, 0
msg_f9     db 'VXDTEST: FAIL 9: control block area', 13, 10, 0
msg_f10    db 'VXDTEST: FAIL 10: nested execution or DOS call from the VxD', 13, 10, 0
msg_f11    db 'VXDTEST: FAIL 11: V86 callback', 13, 10, 0
msg_f12    db 'VXDTEST: FAIL 12: IRQ 8 through VPICD', 13, 10, 0
msg_f13    db 'VXDTEST: FAIL 13: V86 breakpoint', 13, 10, 0
msg_f14    db 'VXDTEST: FAIL 14: Sound Blaster node (CONFIGMG, MMDEVLDR, resources)', 13, 10, 0
msg_f15    db 'VXDTEST: FAIL 15: VXDLDR, semaphores, V86MMGR, page services, PCI reads, temporary V86 data or local trapping', 13, 10, 0
msg_svc_bits db 'VXDTEST: TESTVXD service checks passed (of 255): ', 0
msg_svc    db 'VXDTEST: VXDLDR, semaphores, V86MMGR and local trapping work', 13, 10, 0
msg_pnp    db 'VXDTEST: the Sound Blaster node was started by TESTVXD with the BLASTER resources', 13, 10, 0
msg_pnp_skip db 'VXDTEST: no Sound Blaster node (no BLASTER at start), Plug and Play check skipped', 13, 10, 0
msg_rtc    db 'VXDTEST: IRQ 8 reaches the VM through VPICD', 13, 10, 0
msg_nested db 'VXDTEST: nested V86 execution, DOS from a VxD and V86 callbacks work', 13, 10, 0

sumdata    db 1, 2, 3, 250, 100, 7, 8, 9
sumdata_len equ $ - sumdata
SUM        equ 1 + 2 + 3 + 250 + 100 + 7 + 8 + 9

align 2
api        dd 0
cb         dd 0
old66      dd 0
old70      dd 0
ticks70    dw 0
sem_wait   dw 0
old_a1     db 0
old_21     db 0
old_rtcb   db 0
created    dw 0
destroyed  dw 0
numbuf     times 8 db 0
