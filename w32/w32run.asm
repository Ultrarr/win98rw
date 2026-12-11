; W32RUN.COM - starts a Win32 program under win98rw:  W32RUN PROG.EXE [args]
;
; Becomes a 32-bit DPMI client, maps KERNEL32.DLL (ours, from the directory
; W32RUN.COM was started from) at its image base, 0BFF70000h as in Windows
; 98, and calls its entry point with flat selectors and a struct w32boot
; (w32/kernel32/k32.h). KERNEL32 loads the program and its DLLs and runs
; it; its exit code comes back in EAX and becomes the DOS exit code.
; Exit codes of its own: 250 no DPMI host, 251 KERNEL32.DLL not found or
; bad, 252 out of memory, 253 no program given.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16
        org     100h

BUF     equ     1000h                   ; 32 KiB file and transfer buffer
BUFLEN  equ     8000h
MAXSECT equ     16
NULLGUARD equ   3FFh                    ; the last offset the data selector refuses (the interrupt table; our choice)

start:
        cld
        mov     sp, 0FFFEh
        mov     ah, 4Ah                 ; keep 64 KiB
        mov     bx, 1000h
        int     21h
        mov     [rmseg], cs
        mov     ax, 2524h               ; critical errors: fail the call
        mov     dx, crit                ; instead of the shell's prompt
        int     21h                     ; on the text screen
        mov     ax, [2Ch]
        mov     [envseg], ax

        ; ---- command tail: program name and arguments ----
        mov     si, 81h
        movzx   cx, byte [80h]
.sk:    jcxz    .noprog
        cmp     byte [si], ' '
        ja      .tail
        inc     si
        dec     cx
        jmp     .sk
.noprog:
        mov     dx, msg_usage
        mov     al, 253
        jmp     rm_fail
.tail:  mov     di, cmdline
        rep     movsb
        mov     byte [di], 0

        ; ---- KERNEL32.DLL next to W32RUN.COM: path from the environment ----
        push    ds
        mov     ds, [envseg]
        xor     si, si
.env:   cmp     word [si], 0
        je      .envend
        inc     si
        jmp     .env
.envend:
        add     si, 4                   ; 0 0, word count
        mov     di, k32path
        mov     bx, di                  ; after the last '\' or ':'
.cp:    lodsb
        mov     [es:di], al
        inc     di
        cmp     al, '\'
        je      .sep
        cmp     al, ':'
        jne     .nsep
.sep:   mov     bx, di
.nsep:  test    al, al
        jnz     .cp
        pop     ds
        mov     di, bx
        mov     si, k32name
.cp2:   lodsb
        stosb
        test    al, al
        jnz     .cp2

        ; ---- DPMI, 32-bit client ----
        mov     ax, 1687h
        int     2Fh
        test    ax, ax
        jnz     .nodpmi
        test    bl, 1
        jz      .nodpmi
        mov     [entry], di
        mov     [entry+2], es
        mov     bx, si
        mov     ah, 48h
        int     21h
        jc      .nodpmi
        mov     es, ax
        mov     ax, 1
        call    far [entry]
        jnc     pm
.nodpmi:
        mov     dx, msg_nodpmi
        mov     al, 250
rm_fail:
        push    ax
        mov     ah, 9
        int     21h
        pop     ax
        mov     ah, 4Ch
        int     21h

; ---------------------------------------------------- protected mode
pm:
        mov     [pmds], ds
        mov     [pmcs], cs
        push    ds
        pop     es
        ; flat code and data: base 0, 4 GiB, 32-bit, ring 3
        xor     ax, ax
        mov     cx, 2
        int     31h
        jc      oom
        mov     [flatcs], ax
        add     ax, 8
        mov     [flatds], ax
        mov     bx, [flatcs]
        mov     cx, 0C0FAh
        call    flatdesc
        jc      oom
        ; the data selector (DS, ES, SS) is expand-down: offsets from
        ; 0 to NULLGUARD fault, as Windows 98's flat data selector stops
        ; programs below its 4 MiB line, so that a write through a null
        ; pointer is the program's access violation instead of a new
        ; interrupt table for VM 1 (docs/PLAN.md, "Known problems")
        mov     bx, [flatds]
        mov     cx, 0C0F6h
        call    flatdesc
        jc      oom
        mov     ax, 0008h
        xor     cx, cx
        mov     dx, NULLGUARD
        int     31h
        jc      oom

        ; ---- KERNEL32.DLL: headers ----
        mov     ax, 3D00h
        mov     dx, k32path
        call    rmdos
        jc      badk32
        mov     [fh], ax
        mov     bx, ax
        mov     ah, 3Fh
        mov     cx, 1000h
        mov     dx, BUF
        call    rmdos
        jc      badk32
        cmp     ax, 200h
        jb      badk32
        cmp     word [BUF], 'MZ'
        jne     badk32
        mov     si, [BUF + 3Ch]
        cmp     si, 0E00h
        ja      badk32
        add     si, BUF
        cmp     dword [si], 'PE'
        jne     badk32
        mov     [pehdr], si
        mov     eax, [si + 28h]
        mov     [k32entry], eax
        mov     ax, 0504h               ; the image at its base
        mov     ebx, [si + 34h]
        mov     [imgbase], ebx
        mov     ecx, [si + 50h]
        mov     dx, 1
        int     31h
        jc      oom
        ; headers to the image (they are in the first page)
        push    es
        mov     es, [flatds]
        mov     edi, [imgbase]
        mov     esi, BUF
        mov     ecx, 1000h
        a32 rep movsb
        pop     es

        ; ---- sections ----
        mov     si, [pehdr]
        mov     cx, [si + 6]
        cmp     cx, MAXSECT
        ja      badk32
        mov     [nsect], cx
        movzx   ax, byte [si + 14h]
        add     si, 18h
        add     si, ax                  ; section table: keep a copy, the
        mov     di, sects               ; buffer is reused for the reads
        mov     [sect], di
        imul    cx, cx, 40
        rep     movsb
.sec:   cmp     word [nsect], 0
        je      .secdone
        mov     si, [sect]
        mov     eax, [si + 10h]         ; SizeOfRawData
        mov     [left], eax
        mov     eax, [si + 0Ch]
        add     eax, [imgbase]
        mov     [dest], eax
        mov     eax, [si + 14h]         ; PointerToRawData
        test    eax, eax
        jz      .next
        mov     dx, ax
        shr     eax, 16
        mov     cx, ax
        mov     ax, 4200h
        mov     bx, [fh]
        call    rmdos
        jc      badk32
.chunk: mov     ecx, [left]
        test    ecx, ecx
        jz      .next
        cmp     ecx, BUFLEN
        jbe     .rd
        mov     ecx, BUFLEN
.rd:    mov     ah, 3Fh
        mov     bx, [fh]
        mov     dx, BUF
        call    rmdos
        jc      badk32
        test    ax, ax
        jz      badk32
        movzx   ecx, ax
        sub     [left], ecx
        push    es
        mov     es, [flatds]
        mov     edi, [dest]
        add     [dest], ecx
        mov     esi, BUF
        a32 rep movsb
        pop     es
        jmp     .chunk
.next:  add     word [sect], 40
        dec     word [nsect]
        jmp     .sec
.secdone:
        mov     ah, 3Eh
        mov     bx, [fh]
        call    rmdos

        ; ---- boot stack, 64 KiB below KERNEL32 (the program's own
        ; image base, usually 400000h, must stay free) ----
        mov     ax, 0504h
        mov     ebx, [imgbase]
        sub     ebx, 70000h
        mov     ecx, 10000h
        mov     dx, 1
        int     31h
        jc      oom
        add     ebx, 10000h - 16
        mov     [stack], ebx

        ; ---- struct w32boot ----
        movzx   eax, word [rmseg]
        shl     eax, 4
        mov     [b_cmdline], eax
        add     dword [b_cmdline], cmdline
        mov     [b_k32path], eax
        add     dword [b_k32path], k32path
        mov     [b_xbuf], eax
        add     dword [b_xbuf], BUF
        add     eax, boot
        mov     [bootlin], eax
        mov     ax, [rmseg]
        mov     [b_rmseg], ax
        mov     ax, [envseg]
        mov     [b_envseg], ax
        mov     ax, [rmseg]             ; a .COM: PSP = CS
        mov     [b_psp], ax
        mov     ax, [flatcs]
        mov     [b_flatcs], ax
        mov     ax, [flatds]
        mov     [b_flatds], ax
        mov     eax, [imgbase]
        add     [k32entry], eax
        mov     ax, [flatcs]
        mov     [k32entry + 4], ax

        ; ---- into KERNEL32: o32 far call with a flat stack ----
        mov     [savesp], sp
        mov     eax, [bootlin]
        mov     ebx, [stack]
        mov     dx, [flatds]
        mov     ss, dx
        mov     esp, ebx
        push    eax
        mov     ds, dx
        mov     es, dx
        mov     fs, dx
        mov     gs, dx
        mov     bx, [cs:pmds_cs]        ; via a CS-relative copy (see below)
        call    far dword [cs:k32entry_cs]
        ; back: EAX = exit code
        mov     bx, [cs:pmds_cs]
        mov     ds, bx
        mov     es, bx
        mov     ss, bx
        mov     sp, [savesp]
        mov     ah, 4Ch
        int     21h

oom:    mov     si, msg_oom
        mov     al, 252
        jmp     pm_fail
badk32: mov     si, msg_badk32
        call    pstr
        mov     si, k32path
        call    pstr
        mov     si, msg_crlf
        mov     al, 251
pm_fail:
        call    pstr
        mov     ah, 4Ch
        int     21h

; INT 24h: a Win32 program sees a DOS critical error (no disk in the
; drive) as a failed call. Fail when DOS allows it, else ignore.
crit:   mov     al, 3
        test    ah, 8
        jnz     .r
        test    ah, 20h
        jz      .r
        mov     al, 0
.r:     iret

pstr:   push    ax
.p:     lodsb
        test    al, al
        jz      .e
        out     0E9h, al                ; QEMU debug console too
        mov     dl, al
        mov     ah, 2
        int     21h
        jmp     .p
.e:     pop     ax
        ret

; BX = selector, CX = access rights: base 0, limit 4 GiB
flatdesc:
        mov     ax, 0007h
        push    cx
        xor     cx, cx
        xor     dx, dx
        int     31h
        pop     cx
        jc      .r
        mov     ax, 0009h
        int     31h
        jc      .r
        mov     ax, 0008h
        mov     cx, 0FFFFh
        mov     dx, 0FFFFh
        int     31h
.r:     ret

; DOS call through INT 31h/0300h with DS = ES = our segment.
; In: AX, BX, CX, DX. Out: AX, CF; DX, CX as DOS left them.
rmdos:
        push    di
        mov     [rm_eax], ax
        mov     [rm_ebx], bx
        mov     [rm_ecx], cx
        mov     [rm_edx], dx
        mov     ax, [rmseg]
        mov     [rm_ds], ax
        mov     [rm_es], ax
        mov     word [rm_flags], 0
        mov     dword [rm_sssp], 0
        push    es
        push    ds
        pop     es
        mov     edi, rmcs
        mov     ax, 0300h
        mov     bx, 21h
        xor     cx, cx
        int     31h
        pop     es
        pop     di
        jc      .r
        mov     dx, [rm_edx]
        mov     cx, [rm_ecx]
        mov     ax, [rm_flags]
        shr     ax, 1                   ; CF
        mov     ax, [rm_eax]
.r:     ret

msg_usage   db 'Usage: W32RUN program.exe [arguments]', 13, 10, '$'
msg_nodpmi  db 'W32RUN: no 32-bit DPMI host (start W98RW first)', 13, 10, '$'
msg_oom     db 'W32RUN: out of memory', 13, 10, 0
msg_badk32  db 'W32RUN: cannot load ', 0
msg_crlf    db 13, 10, 0
k32name     db 'KERNEL32.DLL', 0

        align   4
; copies the code reads through CS once DS is flat
pmds_cs     equ pmds
k32entry_cs equ k32entry
k32entry    dd 0
            dw 0
pmds        dw 0
pmcs        dw 0
flatcs      dw 0
flatds      dw 0
rmseg       dw 0
envseg      dw 0
entry       dd 0
fh          dw 0
pehdr       dw 0
nsect       dw 0
sect        dw 0
savesp      dw 0
imgbase     dd 0
dest        dd 0
left        dd 0
stack       dd 0
bootlin     dd 0

; struct w32boot (k32.h)
boot:
b_size      dd boot_end - boot
b_cmdline   dd 0                        ; linear: program and arguments
b_k32path   dd 0                        ; linear: path of KERNEL32.DLL
b_xbuf      dd 0                        ; linear: DOS transfer buffer
b_xbuflen   dd BUFLEN
b_rmseg     dw 0                        ; real-mode segment of the buffer
b_envseg    dw 0
b_psp       dw 0
b_flatcs    dw 0
b_flatds    dw 0
            dw 0
boot_end:

rmcs:
rm_edi      dd 0
rm_esi      dd 0
rm_ebp      dd 0
            dd 0
rm_ebx      dd 0
rm_edx      dd 0
rm_ecx      dd 0
rm_eax      dd 0
rm_flags    dw 0
rm_es       dw 0
rm_ds       dw 0
rm_fs       dw 0
rm_gs       dw 0
rm_ip       dw 0
rm_cs       dw 0
rm_sssp     dd 0

sects       times MAXSECT * 40 db 0
cmdline     times 130 db 0
k32path     times 130 db 0
end_of_com:
%if end_of_com - start + 100h > BUF
%error "W32RUN.COM overlaps its buffer"
%endif
