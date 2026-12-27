; W16TEST.DRV - a small 16-bit Windows DLL in NE format, written by hand,
; for W16TEST.EXE: it exercises W16HOST.DLL's NE loader (segments,
; relocations of each kind, a fixup chain, imports by ordinal and by name,
; constants such as __A000H, prologue patching, LibMain) and the calls
; between 32-bit and 16-bit code. Its Control (ordinal 7) answers the
; DirectDraw escapes as a display driver with a HAL does
; (docs/cleanroom/ddhal.md): the 32-bit half is W16THAL.DLL. It is also
; the 16-bit half of a flat thunk (THK_THUNKDATA16, two targets) that
; W16TEST.EXE connects with ThunkConnect32, and of a 16 -> 32 flat thunk
; (THK_SLDATA16: SLSUB and SLNONE call W16TEST.EXE's targets through
; KERNEL's C16ThkSL01, SLCONN calls ThunkConnect16)
; (docs/cleanroom/win16-thunks.md).
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16

; file layout: fixed places for the segments (16-byte sectors)
CODE_AT equ     500h
DATA_AT equ     0B00h
NONRES_AT equ   0F00h
USE32_AT equ    1000h
DATA_SEG equ    72                      ; exercise high segment indices

; ---------------------------------------------------------------- header
        section hdr start=0
        db      'MZ'
        times   3Ah db 0
        dd      ne                      ; e_lfanew at 3Ch
ne:     db      'NE', 5, 10
        dw      enttab - ne, enttab_end - enttab
        dd      0
        dw      8301h                   ; DLL, single data
        dw      DATA_SEG                ; automatic data segment
        dw      400h, 0                 ; heap, stack
        dw      libmain, 1              ; CS:IP
        dd      0                       ; SS:SP
        dw      DATA_SEG, 3             ; segments, modules
        dw      nonres_end - nonres
        dw      segtab - ne, resnames - ne, resnames - ne
        dw      modref - ne, impnames - ne
        dd      NONRES_AT
        dw      0, 4, 0                 ; moveable entries, align shift, rsrc segs
        db      2, 0                    ; Windows
        dw      0, 0, 0, 030Ah

segtab: dw      CODE_AT >> 4, code_end, 0D50h, code_end
        dw      USE32_AT >> 4, use32_end, 2D50h, use32_end
        dw      0, 0, 1, 30             ; segment limits at allocation boundaries
        dw      0, 0, 1, 31
        dw      0, 0, 1, 0FFFFh
%rep DATA_SEG - 6
        dw      0, 0, 1, 16             ; uninitialized data
%endrep
        dw      DATA_AT >> 4, data_end, 0C51h, data_end

resnames:
        db      7, 'W16TEST'
        dw      0
        db      5, 'TEST1'
        dw      1
        db      7, 'GETINIT'
        dw      2
        db      7, 'CONTROL'
        dw      7
        db      15, 'THK_THUNKDATA16'
        dw      8
        db      5, 'SLSUB'
        dw      9
        db      6, 'SLNONE'
        dw      10
        db      6, 'SLCONN'
        dw      11
        db      12, 'THK_SLDATA16'
        dw      12
        db      5, 'SLOLD'
        dw      18
        db      0

modref: dw      kernel_name - impnames
        dw      user_name - impnames
        dw      dlg_name - impnames
impnames:
        db      0
kernel_name:
        db      6, 'KERNEL'
user_name:
        db      4, 'USER'
dlg_name:
        db      6, 'W16DLG'
winflags_name:
        db      11, 'GETWINFLAGS'

enttab: db      7, 0FFh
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
        db      3, 0CDh, 3Fh, 1
        dw      control
        db      1, DATA_SEG             ; fixed bundle in the data segment
        db      1
        dw      thk16
        db      3, 0FFh
        db      3, 0CDh, 3Fh, 1
        dw      slsub
        db      3, 0CDh, 3Fh, 1
        dw      slnone
        db      3, 0CDh, 3Fh, 1
        dw      slconn
        db      1, DATA_SEG
        db      1
        dw      thksl
        db      1, 2, 1                 ; ordinal 13 in the USE32 segment
        dw      version32
%assign s 3
%rep 3
        db      1, s, 1                 ; ordinals 14-16, uninitialized data
        dw      0
%assign s s+1
%endrep
        db      1, 2, 1                 ; ordinal 17 in the USE32 segment
        dw      low32
        db      1, 0FFh
        db      3, 0CDh, 3Fh, 1
        dw      slold                   ; ordinal 18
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
        mov     word [thk16 + 8], ttable        ; the thunk targets, as the
        mov     [thk16 + 10], ds                ; thunk compiler's fixups would
        mov     word [ttable], t_sub
        mov     [ttable + 2], cs
        mov     word [ttable + 4], t_strlen
        mov     [ttable + 6], cs
        mov     word [ttable + 8], t_frame
        mov     [ttable + 10], cs
        mov     word [thksl + 28h], sl_api  ; the API database, as the
        mov     [thksl + 2Ah], ds               ; thunk compiler's fixup would
        mov     word [inited], 1234h
        mov     [hinst], di
        mov     [heapsz], cx
        mov     ax, 1
        retf

; flat thunk target 0: WORD FAR PASCAL Sub(WORD a, WORD b): a - b
t_sub:  push    bp
        mov     bp, sp
        mov     ax, [bp + 8]
        sub     ax, [bp + 6]
        xor     dx, dx
        pop     bp
        retf    4

; DWORD t_frame(): for a call through QT_Thunk. EBP leads to the caller's
; frame, which holds its EBX, ESI and EDI, and DS is flat: a DWORD to the
; caller's memory at EBX, and ESI xor EDI back
t_frame:
        mov     eax, [bp - 4]
        mov     dword [eax], 12345678h
        mov     eax, [bp - 8]
        xor     eax, [bp - 12]
        mov     edx, eax
        shr     edx, 16
        retf

; flat thunk target 1: WORD FAR PASCAL StrLen(LPCSTR s), 1000h + length,
; and the string's first character made upper case
t_strlen:
        push    bp
        mov     bp, sp
        push    di
        les     di, [bp + 6]
        and     byte [es:di], 0DFh
        xor     ax, ax
.next:  cmp     byte [es:di], 0
        je      .end
        inc     ax
        inc     di
        jmp     .next
.end:   add     ax, 1000h
        xor     dx, dx
        pop     di
        pop     bp
        retf    4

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
        push    word -1                 ; LockSegment(-1) uses the caller's DS
        call    0:0FFFFh
fix_lockseg equ $ - 4
        mov     cx, ds
        dec     cx
        cmp     ax, cx
        jne     .bad
        push    ax                      ; GlobalLock on the even NE handle
        call    0:fix_glock3
fix_lockds equ $ - 4
        or      ax, ax
        jnz     .bad
        mov     cx, ds
        cmp     dx, cx
        jne     .bad
        dec     cx
        push    cx                      ; GlobalHandle on the same handle
        call    0:fix_ghandle
fix_hds equ $ - 4
        mov     cx, ds
        cmp     dx, cx
        jne     .bad
        dec     cx
        cmp     ax, cx
        jne     .bad
        push    ds                      ; UnlockSegment with the selector
        call    0:0FFFFh
fix_unlockseg equ $ - 4
        mov     cx, ds
        dec     cx
        cmp     ax, cx
        jne     .bad
        push    word -1                 ; GlobalHandle has no -1 shorthand
        call    0:fix_hds
fix_hinvalid equ $ - 4
        or      ax, dx
        jnz     .bad
        push    word 40h                ; GlobalAlloc(GMEM_ZEROINIT, 100)
        push    dword 100
        call    0:0FFFFh
fix_galloc equ $ - 4
        or      ax, ax
        jz      .bad
        test    al, 1                   ; even handle, selector one higher
        jnz     .bad
        mov     [gsel], ax
        push    ax                      ; GlobalLock
        call    0:0FFFFh
fix_glock equ $ - 4
        or      ax, ax
        jnz     .bad
        mov     cx, [gsel]
        inc     cx
        cmp     dx, cx
        jne     .bad
        mov     es, dx
        mov     bx, ax
        cmp     word [es:bx + 98], 0
        jne     .bad
        mov     word [es:bx + 98], 5678h
        push    word [gsel]             ; GlobalSize
        call    0:0FFFFh
fix_gsize equ $ - 4
        cmp     ax, 128                 ; 32-byte units
        jne     .bad
        push    es
        call    0:0FFFFh                ; GlobalHandle(selector)
fix_ghandle equ $ - 4
        cmp     ax, [gsel]
        jne     .bad
        inc     ax
        cmp     dx, ax
        jne     .bad
        call    0:0FFFFh                ; GetWinFlags, imported by name
fix_wf  equ $ - 4
        test    al, 1                   ; WF_PMODE
        jz      .bad
        mov     es, [gsel]
        cmp     word [es:98], 5678h
        jne     .bad
        push    ds
        pop     es
        push    word [gsel]
        push    dword 65537
        push    word 2042h
        call    0:0FFFFh                ; GlobalReAlloc across a tile
fix_gresize equ $ - 4
        test    ax, ax
        jz      .bad
        mov     [gsel], ax
        push    ax
        call    0:fix_gsize
fix_ghuge equ $ - 4
        cmp     dx, 1
        jne     .bad
        cmp     ax, 32
        jne     .bad
        push    word [gsel]
        call    0:fix_glock
fix_glock2 equ $ - 4
        mov     es, dx
        cmp     word [es:98], 5678h
        jne     .bad
        push    ds
        pop     es
        push    word [gsel]
        push    dword 36
        push    word 2042h
        call    0:fix_gresize           ; shrink to one tile, keep the handle
fix_gshrink equ $ - 4
        cmp     ax, [gsel]
        jne     .bad
        push    ax
        call    0:fix_ghuge
fix_gsmall equ $ - 4
        cmp     ax, 64
        jne     .bad
        or      dx, dx
        jnz     .bad
        push    word [gsel]
        call    0:0FFFFh                ; GlobalFree
fix_gfree equ $ - 4
        test    ax, ax
        jnz     .bad
        push    word 2
        push    dword 0                 ; a discarded block still has a handle
        call    0:fix_galloc
fix_gempty equ $ - 4
        test    ax, ax
        jz      .bad
        mov     [gsel], ax
        push    ax
        call    0:fix_glock2
fix_glock3 equ $ - 4
        or      ax, dx
        jnz     .bad
        push    word [gsel]
        call    0:0FFFFh                ; GlobalFlags
fix_gflags equ $ - 4
        cmp     ax, 4000h
        jne     .bad
        push    word [gsel]
        call    0:fix_gfree
fix_gfree2 equ $ - 4
        test    ax, ax
        jnz     .bad
        mov     si, sp
        push    word 55                 ; USER.602 SetCheckCursorTimer
        call    0:0FFFFh
fix_cursor equ $ - 4
        cmp     sp, si
        mov     sp, si                  ; report even a missing pop cleanly
        jne     .bad
        ; A display driver's protected-mode INT 2Fh hook returns with
        ; a 16-bit IRET, even in the 32-bit Win16 host.
        mov     ax, 352Fh
        int     21h
        mov     [old_mux], bx
        mov     [old_mux+2], es
        push    ds
        push    cs
        pop     ds
        mov     dx, .mux
        mov     ax, 252Fh
        int     21h
        pop     ds
        mov     ax, 4027h
        int     2Fh
        mov     di, ax
        mov     ax, 1600h               ; chain to the original handler
        int     2Fh
        push    ds
        lds     dx, [old_mux]
        mov     ax, 252Fh
        int     21h
        pop     ds
        cmp     sp, si
        jne     .bad
        cmp     di, 5AA5h
        jne     .bad
        mov     ax, 1
        jmp     .out
.bad:   xor     ax, ax
.out:   pop     di
        pop     si
        epilogue 0
.mux:   cmp     ax, 4027h
        je      .handled
        jmp     far [old_mux]
.handled:
        mov     ax, 5AA5h
        iret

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
; WORD FAR PASCAL Control(lpDevice, wFunction, lpInput, lpOutput): the
; DirectDraw escapes. QUERYESCSUPPORT(DCICOMMAND) and DCICOMMAND with
; DDGET32BITDRIVERNAME, DDNEWCALLBACKFNS and DDCREATEDRIVEROBJECT;
; DDVERSIONINFO is refused (-1), as the Cirrus driver does
control:
        prologue
        push    si
        push    di
        mov     ax, [bp + 14]           ; wFunction
        cmp     ax, 8                   ; QUERYESCSUPPORT
        jne     .dci
        les     bx, [bp + 10]
        xor     ax, ax
        cmp     word [es:bx], 3075
        jne     .out
        mov     ax, 1
        jmp     .out
.dci:   cmp     ax, 3075                ; DCICOMMAND
        jne     .zero
        les     bx, [bp + 10]           ; DCICMD
        cmp     word [es:bx + 12], 200h ; dwVersion: DD_VERSION
        jne     .zero
        mov     ax, [es:bx]             ; dwCommand
        cmp     ax, 11
        je      .name
        cmp     ax, 12
        je      .fns
        cmp     ax, 10
        je      .create
        mov     ax, -1
        mov     dx, ax
        jmp     .ret
.name:  les     di, [bp + 6]            ; DD32BITDRIVERDATA
        mov     si, s_hal
        call    copystr
        les     di, [bp + 6]
        add     di, 260
        mov     si, s_entry
        call    copystr
        les     di, [bp + 6]
        mov     word [es:di + 324], shared      ; dwContext: 16:16 to the shared block
        mov     [es:di + 326], ds
        mov     ax, 1
        jmp     .out
.fns:   les     bx, [es:bx + 4]         ; dwParam1: DDHALDDRAWFNS
        mov     ax, [es:bx + 4]         ; lpSetInfo
        mov     [setinfo], ax
        mov     ax, [es:bx + 6]
        mov     [setinfo + 2], ax
        mov     ax, 1
        jmp     .out
.create:
        xor     ax, ax
        cmp     word [setinfo + 2], 0
        je      .out
        mov     ax, [shared]            ; the DLL's CreateSurface and Blt
        mov     [ddcb + 12], ax
        mov     ax, [shared + 2]
        mov     [ddcb + 14], ax
        mov     ax, [shared + 4]
        mov     [surfcb + 28], ax
        mov     ax, [shared + 6]
        mov     [surfcb + 30], ax
        mov     word [ddcb + 8], control        ; DestroyDriver: 16-bit, flag clear
        mov     [ddcb + 10], cs
        mov     [halinfo + 6], ds       ; the 16:16 pointers
        mov     [halinfo + 10], ds
        mov     [halinfo + 94], ds
        mov     [halinfo + 426], ds
        mov     [halinfo + 434], ds
        push    ds                      ; DDHAL_SetInfo(&halinfo, FALSE)
        push    word halinfo
        push    word 0
        call    far [setinfo]
        les     bx, [bp + 6]
        mov     cx, [hinst]
        mov     [es:bx], cx             ; hInstance
        mov     word [es:bx + 2], 0
        jmp     .out
.zero:  xor     ax, ax
.out:   xor     dx, dx
.ret:   pop     di
        pop     si
        epilogue 14

; 16 -> 32 flat thunk entries, as the thunk compiler makes them: target
; number * 4 in CX, then the shared 32-byte stub. The stub first jumps to
; slinit, which enters C16ThkSL01 with EAX = the stub and EDX = the thunk
; data; C16ThkSL01 rewrites the stub. WORD Sub(WORD a, WORD b) is target
; 0 (connected), target 1 (one WORD) is not.
slsub:  mov     cx, 0
        jmp     slstub
slnone: mov     cx, 4
        jmp     slstub
; Target 0 through the stub as CSVERITE.DLL rewrites it: EAX = -1, EDX =
; the target table, which W16TEST writes here, and the jump at stub + 11
slold:  mov     cx, 0
        mov     eax, 0FFFFFFFFh
        mov     edx, 0
        jmp     slstub + 11
slstub: jmp     slinit
        times   32 - ($ - slstub) db 0CCh
slinit: push    strict word 0FFFFh      ; selector of segment 2
fix_sldseg equ $ - 2
        push    word thksl
        pop     edx
        push    cs
        push    word slstub
        pop     eax
        jmp     0:0FFFFh                ; KERNEL.631 C16ThkSL01
fix_c16 equ $ - 4

; WORD FAR PASCAL SlConn(void): ThunkConnect16 for THK_SLDATA16, as a
; DllEntryPoint would call it
slconn: prologue
        push    ds
        push    word s_mod16
        push    ds
        push    word s_mod32
        push    word [hinst]
        push    dword 1                 ; DLL_PROCESS_ATTACH
        push    ds
        push    word thksl
        push    ds
        push    word s_td32
        push    cs
        call    0:0FFFFh                ; KERNEL.651 ThunkConnect16
fix_tc16 equ $ - 4
        xor     dx, dx
        epilogue 0

; copy the string at DS:SI to ES:DI
copystr:
        lodsb
        stosb
        or      al, al
        jnz     copystr
        ret
code_end:

        section codereloc follows=code align=1 vstart=0
        dw      (reloc_end - $ - 2) / 8
        db      3, 1                    ; far pointer, import by ordinal
        dw      fix_ver1, 1, 3          ; KERNEL.3 GetVersion, chained
        db      3, 1
        dw      fix_cursor, 2, 602
        db      3, 1
        dw      fix_gempty, 1, 15
        db      3, 1
        dw      fix_lockds, 1, 18
        db      3, 1
        dw      fix_gsmall, 1, 20
        db      3, 1
        dw      fix_hinvalid, 1, 21
        db      3, 1
        dw      fix_lockseg, 1, 23
        db      3, 1
        dw      fix_unlockseg, 1, 24
        db      3, 1
        dw      fix_gshrink, 1, 16
        db      3, 1
        dw      fix_gfree2, 1, 17
        db      3, 1
        dw      fix_gflags, 1, 22
        db      3, 2                    ; far pointer, import by name
        dw      fix_wf, 1, winflags_name - impnames
        db      5, 1                    ; offset, import by ordinal
        dw      fix_a000a, 1, 174
        db      2, 1                    ; selector, import by ordinal
        dw      fix_a000b, 1, 174
        db      3, 1
        dw      fix_gsb, 1, 186
        db      2, 0                    ; selector, internal reference
        dw      fix_dseg, DATA_SEG, 0
        db      3, 1
        dw      fix_prof, 1, 127
        db      2, 0
        dw      fix_sldseg, DATA_SEG, 0
        db      3, 1
        dw      fix_c16, 1, 631
        db      3, 1
        dw      fix_tc16, 1, 651
reloc_end:

; --------------------------------------------------------- data segment
        section data start=DATA_AT vstart=0
        dw      0                       ; offset 0 kept unused
inited: dw      0
old_mux: dd     0
hinst:  dw      0
heapsz: dw      0
calls:  dw      0
gsel:   dw      0
hello:  db      'hello from 16 bits', 0
s_app:  db      'w16test', 0
s_key:  db      'nokey', 0
s_file: db      'W16TEST.INI', 0
s_hal:  db      'W16THAL.DLL', 0
s_entry: db     'DriverInit', 0
        align   4
thk16:  db      'LS01'                  ; ThunkDataLS16: magic, checksum,
        dd      13572468h               ; target table, first-time flag
        dd      0, 0
ttable: dd      0, 0, 0
thksl:  db      'SL01'                  ; ThunkDataSL16: magic, checksum,
        dd      2468ACE0h               ; flags1, reserved, connection (10h),
        dd      0, 0, 0, 0, 0           ; 16:16 of it, reserved,
        db      'LB01'                  ; late binding,
        dd      0, 0                    ; flags2 (no preload), reserved,
        dd      0                       ; API database (28h)
sl_api: dd      4, 0DEADh               ; per target: argument bytes, error
        dd      2, 0BEEFh               ; value when not connected
s_mod16: db     'W16TEST.DRV', 0
s_mod32: db     'W16NONE.DLL', 0        ; there is none: nothing preloaded
s_td32: db      'THK_SLDATA32', 0
        align   4
setinfo: dd     0
shared: times 12 dd 0                   ; the 32-bit DLL writes its functions here
ddcb:   dd      48, 2                   ; DDHAL_DDCALLBACKS: CreateSurface is 32-bit
        times 10 dd 0
surfcb: dd      64, 20h                 ; DDHAL_DDSURFACECALLBACKS: Blt
        times 14 dd 0
heap:   dd      1, 20000000h, 2000FFFFh, 0, 0, 0        ; VIDMEM: linear, 64 KiB
mode:   dd      320, 200, 320, 8
        dw      1, 70                   ; DDMODEINFO_PALETTIZED, 70 Hz
        dd      0, 0, 0, 0
fourcc: db      'YUY2'
halinfo:                                ; DDHALINFO
        dd      460, ddcb, surfcb, 0    ; size, callbacks (selectors set at run time)
        dd      12340000h, 0, 320, 200, 320     ; vmiData: fpPrimary, flags, size, pitch
        times 8 dd 0                    ; ddpfDisplay
        times 5 dd 0                    ; alignments
        dd      1, heap                 ; dwNumHeaps, pvmList
        dd      316, 1, 2               ; ddCaps: dwSize, dwCaps, dwCaps2
        times 16 dd 0
        dd      1                       ; dwNumFourCCCodes
        times 59 dd 0
        dd      60                      ; dwMonitorFrequency
        dd      0, 0, fourcc, 1, mode   ; GetDriverInfo, mode index, FOURCCs, modes
        dd      1, 0, 0, 0, 0, 0        ; flags (primary display), PDEVICE ... exe buffers
data_end:

        section nonres start=NONRES_AT vstart=0
nonres: db      15, 'W16 test driver'
        dw      0
        db      0
nonres_end:

; Call a Win16 import with a 16:16 return address from 32-bit code.
; Windows 98 SE applies fixup type 11 as a 16:16 pointer and type 13 as
; a 16-bit offset, leaving the words after them as they were, and
; leaves a slot of type 9 untouched.
        section use32code start=USE32_AT vstart=0
        bits    32
version32:
        cmp     word [cs:version_ptr + 2], 0
        je      .bad
        cmp     dword [cs:version_ptr + 4], 0A55AA55Ah
        jne     .bad
        cmp     word [cs:data_ptr], hello
        jne     .bad
        mov     ax, [cs:data_ptr + 2]
        cmp     ax, [cs:last_sel]
        jne     .bad
        cmp     word [cs:data_ptr + 4], 0C33Ch
        jne     .bad
        cmp     dword [cs:added_off], 10000h + hello
        jne     .bad
        cmp     dword [cs:type9_slot], 1234FFFFh
        jne     .bad
        call    word far [cs:version_ptr]
        retfw
.bad:   xor     eax, eax
        xor     edx, edx
        retfw
; Read the BIOS memory size at 0:413h through __0000H from 32-bit code
; of a 16-bit module, as ATI2DRAE.DRV reads through a selector with
; base 0: the null-pointer page is closed only to Win32 code.
low32:  push    es
        mov     es, [cs:zero_sel]
        movzx   eax, word [es:413h]
        pop     es
        xor     edx, edx
        retfw
zero_sel dw     0FFFFh
version_ptr dw  0FFFFh, 0FFFFh, 0A55Ah, 0A55Ah
data_ptr dw     0FFFFh, 0FFFFh, 0C33Ch
added_off dd    10000h
last_sel dw     0FFFFh
type9_slot dw   0FFFFh, 1234h
use32_end:
        section use32reloc follows=use32code align=1 vstart=0
        dw      6
        db      2, 1
        dw      zero_sel, 1, 183        ; KERNEL.__0000H
        db      11, 1
        dw      version_ptr, 1, 3       ; KERNEL.GetVersion
        db      11, 0
        dw      data_ptr, DATA_SEG, hello
        db      13, 4
        dw      added_off, DATA_SEG, hello
        db      2, 0
        dw      last_sel, DATA_SEG, 0
        db      9, 1
        dw      type9_slot, 1, 3        ; no defined layout: untouched
