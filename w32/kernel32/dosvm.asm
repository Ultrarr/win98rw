; SPDX-License-Identifier: GPL-2.0-or-later
; The real-mode stub W98RW_DosVmCreate (dosvm.c) runs through INT 31h
; AX=0301h: it creates the DOS VM and, in the new VM, runs the program.
; The Makefile assembles it into $(B)/dosvmstub.h.
;
; It sits in a 270h-byte block at the end of W32RUN's transfer buffer,
; with the program's path, command tail, FCB and EXEC parameter block at
; the offsets below (filled in by dosvm.c for the block's place after the
; move: 100h + offset). In the parent it only creates the VM. In the new
; VM, which is a copy of W32RUN's memory, W32RUN itself is not needed:
; the block moves to 100h (over W32RUN's code), takes its own stack there,
; frees W32RUN's blocks above its PSP (the DPMI host's) and shrinks W32RUN's 64 KiB
; to these 1.5 KiB (and the environment after the block, when dosvm.c put
; the caller's there) before it starts the program. That leaves the program
; about 68 KiB more conventional memory.
;
; With HOSTED a Win32 process has the program's standard handles and
; wants its exit code (kernel/dosstd.c): the stub waits until the kernel
; knows the handles, gives it an entry of DOS's file table for each that
; is not the VM's own, and passes the code on before it ends the VM.

        bits    16
        cpu     386
        org     0

PATH    equ     140h
TAIL    equ     1C0h
FCB     equ     240h
PB      equ     250h
KEEPW   equ     260h                    ; paragraphs kept: PSP, block, environment, stack
ENVP    equ     262h                    ; the environment's paragraph in the segment, 0 none
SIZE    equ     264h                    ; bytes of the block with the environment
HOSTED  equ     266h                    ; not 0: a Win32 process runs the program
MOVED   equ     100h                    ; the block's offset in the new VM

        mov     ax, 0D901h
        int     2Fh
        jc      .ret
        test    ax, ax
        jnz     .ret                    ; the parent: AX = the new VM
        call    .here
.here:  pop     si
        sub     si, .here               ; where the block is now
        push    cs
        pop     ds
        push    cs
        pop     es
        mov     di, MOVED
        mov     cx, [si + SIZE]
        cld
        rep     movsb
        push    cs
        push    word MOVED + child
        retf
.ret:   retf

child:  cli
        mov     ax, cs
        mov     ss, ax                  ; off the DPMI host's stack
        mov     sp, [cs:MOVED + KEEPW]
        shl     sp, 4
        sti
        mov     ax, 2524h               ; W32RUN's handler is going away
        mov     dx, MOVED + crit
        int     21h
        mov     ah, 62h
        int     21h
        mov     bp, bx                  ; W32RUN's PSP
        mov     di, [cs:MOVED + envseg]
        xor     si, si
        mov     ah, 52h
        int     21h
        mov     ax, [es:bx-2]           ; the first memory block
.mcb:   mov     es, ax
        mov     dl, [es:0]
        mov     cx, [es:3]
        inc     ax
        cmp     [es:1], bp
        jne     .next
        cmp     ax, bp                  ; only blocks above the PSP: below
        jbe     .next                   ; it memory is shared with the
                                        ; parent (the environment, a JFT)
        push    ax                      ; freed after the walk: DOS may
        inc     si                      ; join free blocks
.next:  add     ax, cx
        cmp     dl, 'M'
        je      .mcb
.free:  test    si, si
        jz      .shrink
        pop     es
        mov     ah, 49h
        int     21h
        dec     si
        jmp     .free
.shrink:
        mov     es, bp
        mov     bx, [cs:MOVED + KEEPW]
        mov     ah, 4Ah
        int     21h
        mov     ax, [cs:MOVED + ENVP]   ; the caller's environment, as Windows
        test    ax, ax                  ; gives a DOS program its parent's
        jz      .env
        mov     bx, cs
        add     ax, bx
        mov     di, ax
        mov     [cs:MOVED + PB], ax
.env:
        ; W32RUN's PSP gets its environment segment back (the DPMI host
        ; put a selector there): COMMAND.COM reads its parent's
        mov     [es:2Ch], di
        push    cs
        pop     ds
        push    cs
        pop     es
        cmp     word [MOVED + HOSTED], 0
        je      .run
.host:  mov     ax, 0D919h
        int     2Fh
        jnc     .std
        mov     ax, 1680h               ; not yet: the others run
        int     2Fh
        jmp     .host
.std:   mov     si, bx                  ; a bit per handle of the process's
        xor     di, di
.next_h:
        shr     si, 1
        jnc     .own
        mov     ax, 3D02h
        mov     dx, MOVED + nul
        int     21h
        jc      .own
        mov     bx, ax
        mov     cx, di
        mov     ax, 0D91Ah
        int     2Fh
.own:   inc     di
        cmp     di, 3
        jb      .next_h
.run:   mov     ax, 4B00h
        mov     dx, MOVED + PATH
        mov     bx, MOVED + PB
        int     21h
        push    cs
        pop     ds
        cmp     word [MOVED + HOSTED], 0
        je      .end
        mov     ax, 1                   ; did not start: code 1
        jc      .code
        mov     ah, 4Dh
        int     21h
        xor     ah, ah
.code:  mov     bx, ax
.tell:  mov     ax, 0D91Bh
        int     2Fh
        jnc     .end
        mov     ax, 1680h
        int     2Fh
        jmp     .tell
.end:   mov     ax, 0D902h              ; the program ended: so does the VM
        int     2Fh
.hang:  hlt
        jmp     .hang

; INT 24h: fail the call when DOS allows it, else ignore
crit:   mov     al, 3
        test    ah, 8
        jnz     .r
        test    ah, 20h
        jz      .r
        mov     al, 0
.r:     iret

nul:    db      'NUL', 0
        align   2
envseg: dw      0                       ; filled in by dosvm.c
end:
%if end - $$ > PATH
%error the stub runs into its data
%endif
%if end - envseg != 2
%error dosvm.c patches the last word
%endif
