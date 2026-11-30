; W16TEST.DRV - a small 16-bit Windows DLL in NE format, written by hand,
; for W16TEST.EXE: it exercises W16HOST.DLL's NE loader (segments,
; relocations of each kind, a fixup chain, imports by ordinal and by name,
; constants such as __A000H, prologue patching, LibMain) and the calls
; between 32-bit and 16-bit code.
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16

; file layout: fixed places for the segments (16-byte sectors)
CODE_AT equ     200h
DATA_AT equ     600h
NONRES_AT equ   700h

; ---------------------------------------------------------------- header
        section hdr start=0
        db      'MZ'
        times   3Ah db 0
        dd      ne                      ; e_lfanew at 3Ch
ne:     db      'NE', 5, 10
        dw      enttab - ne, enttab_end - enttab
        dd      0
        dw      8301h                   ; DLL, single data
        dw      2                       ; automatic data segment
        dw      400h, 0                 ; heap, stack
        dw      libmain, 1              ; CS:IP
        dd      0                       ; SS:SP
        dw      2, 1                    ; segments, modules
        dw      nonres_end - nonres
        dw      segtab - ne, resnames - ne, resnames - ne
        dw      modref - ne, impnames - ne
        dd      NONRES_AT
        dw      0, 4, 0                 ; moveable entries, align shift, rsrc segs
        db      2, 0                    ; Windows
        dw      0, 0, 0, 030Ah

segtab: dw      CODE_AT >> 4, code_end, 0D50h, code_end
        dw      DATA_AT >> 4, data_end, 0C51h, data_end

resnames:
        db      7, 'W16TEST'
        dw      0
        db      5, 'TEST1'
        dw      1
        db      7, 'GETINIT'
        dw      2
        db      0

modref: dw      kernel_name - impnames
impnames:
        db      0
kernel_name:
        db      6, 'KERNEL'
winflags_name:
        db      11, 'GETWINFLAGS'

enttab: db      6, 0FFh
        db      3, 0CDh, 3Fh, 1
        dw      test1
        db      3, 0CDh, 3Fh, 1
        dw      getinit
        db      3, 0CDh, 3Fh, 1
        dw      kerneltest
        db      3, 0CDh, 3Fh, 1
        dw      a000test
        db      3, 0CDh, 3Fh, 1
        dw      strtest
        db      3, 0CDh, 3Fh, 1
        dw      proftest
        db      0
enttab_end:

; --------------------------------------------------------- code segment
        section code start=CODE_AT vstart=0

%macro  prologue 0                      ; exported far function
        mov     ax, ds
        nop
        inc     bp
        push    bp
        mov     bp, sp
        push    ds
        mov     ds, ax
%endmacro
%macro  epilogue 1
        pop     ds
        pop     bp
        dec     bp
        retf    %1
%endmacro

; LibMain: DS = our data, DI = instance, CX = heap size
libmain:
        mov     word [inited], 1234h
        mov     [hinst], di
        mov     [heapsz], cx
        mov     ax, 1
        retf

; DWORD FAR PASCAL Test1(WORD a, DWORD b): b + a
test1:  prologue
        mov     ax, [bp + 6]
        mov     dx, [bp + 8]
        add     ax, [bp + 10]
        adc     dx, 0
        inc     word [calls]
        epilogue 6

; WORD FAR PASCAL GetInit(void): 1234h if LibMain ran with our DS and
; this prologue was patched to load it (DS == hInstance == DI at LibMain)
getinit:
        prologue
        xor     ax, ax
        cmp     word [inited], 1234h
        jne     .no
        mov     bx, ds
        cmp     bx, [hinst]
        jne     .no
        cmp     word [heapsz], 400h
        jne     .no
        mov     ax, 1234h
.no:    epilogue 0

; WORD FAR PASCAL KernelTest(void): 1 if the KERNEL calls behaved
kerneltest:
        prologue
        push    si
        push    di
        mov     si, 1111h
        mov     di, 2222h
        call    0:fix_ver2              ; GetVersion, start of a chain
fix_ver1 equ $ - 4
        mov     cx, ax
        call    0:0FFFFh            ; GetVersion, end of the chain
fix_ver2 equ $ - 4
        cmp     ax, cx
        jne     .bad
        cmp     al, 3                   ; Windows 3.95
        jne     .bad
        cmp     si, 1111h               ; SI, DI kept across the calls
        jne     .bad
        cmp     di, 2222h
        jne     .bad
        push    word 40h                ; GlobalAlloc(GMEM_ZEROINIT, 100)
        push    dword 100
        call    0:0FFFFh
fix_galloc equ $ - 4
        or      ax, ax
        jz      .bad
        mov     [gsel], ax
        push    ax                      ; GlobalLock
        call    0:0FFFFh
fix_glock equ $ - 4
        mov     es, dx
        mov     bx, ax
        cmp     word [es:bx + 98], 0
        jne     .bad
        mov     word [es:bx + 98], 5678h
        push    word [gsel]             ; GlobalSize
        call    0:0FFFFh
fix_gsize equ $ - 4
        cmp     ax, 100
        jb      .bad
        call    0:0FFFFh                ; GetWinFlags, imported by name
fix_wf  equ $ - 4
        test    al, 1                   ; WF_PMODE
        jz      .bad
        mov     es, [gsel]
        cmp     word [es:98], 5678h
        jne     .bad
        mov     ax, 1
        jmp     .out
.bad:   xor     ax, ax
.out:   pop     di
        pop     si
        epilogue 0

; DWORD FAR PASCAL A000Test(void): the base of __A000H, 0 if the
; selector and offset fixups of the constant disagree
a000test:
        prologue
        mov     ax, 0FFFFh              ; __A000H (offset fixup)
fix_a000a equ $ - 2
        mov     bx, 0FFFFh              ; __A000H (selector fixup)
fix_a000b equ $ - 2
        cmp     ax, bx
        jne     .bad
        push    ax
        call    0:0FFFFh                ; GetSelectorBase
fix_gsb equ $ - 4
        jmp     .out
.bad:   xor     ax, ax
        xor     dx, dx
.out:   epilogue 0

; LPSTR FAR PASCAL StrTest(void): a far pointer to our string, made with
; an internal selector fixup
strtest:
        prologue
        mov     dx, 0FFFFh              ; selector of segment 2
fix_dseg equ $ - 2
        mov     ax, hello
        epilogue 0

; WORD FAR PASCAL ProfTest(WORD def): GetPrivateProfileInt with a key
; that does not exist, so it returns def
proftest:
        prologue
        push    ds
        push    word s_app
        push    ds
        push    word s_key
        push    word [bp + 6]
        push    ds
        push    word s_file
        call    0:0FFFFh
fix_prof equ $ - 4
        epilogue 2
code_end:

        section codereloc follows=code align=1 vstart=0
        dw      (reloc_end - $ - 2) / 8
        db      3, 1                    ; far pointer, import by ordinal
        dw      fix_ver1, 1, 3          ; KERNEL.3 GetVersion, chained
        db      3, 1
        dw      fix_galloc, 1, 15
        db      3, 1
        dw      fix_glock, 1, 18
        db      3, 1
        dw      fix_gsize, 1, 20
        db      3, 2                    ; far pointer, import by name
        dw      fix_wf, 1, winflags_name - impnames
        db      5, 1                    ; offset, import by ordinal
        dw      fix_a000a, 1, 174
        db      2, 1                    ; selector, import by ordinal
        dw      fix_a000b, 1, 174
        db      3, 1
        dw      fix_gsb, 1, 186
        db      2, 0                    ; selector, internal reference
        dw      fix_dseg, 2, 0
        db      3, 1
        dw      fix_prof, 1, 127
reloc_end:

; --------------------------------------------------------- data segment
        section data start=DATA_AT vstart=0
        dw      0                       ; offset 0 kept unused
inited: dw      0
hinst:  dw      0
heapsz: dw      0
calls:  dw      0
gsel:   dw      0
hello:  db      'hello from 16 bits', 0
s_app:  db      'w16test', 0
s_key:  db      'nokey', 0
s_file: db      'W16TEST.INI', 0
data_end:

        section nonres start=NONRES_AT vstart=0
nonres: db      15, 'W16 test driver'
        dw      0
        db      0
nonres_end:
