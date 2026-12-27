; W16DISP.DRV - a minimal Windows 98 style display minidriver in NE
; format, written by hand, for the automatic tests: GDI32 enables it as
; the screen (W98RW_DISPLAY=W16DISP.DRV) and DDRAW.DLL finds its
; DirectDraw HAL through the escapes (docs/cleanroom/ddhal.md). The
; "screen" is 640x480x8 in ordinary memory (a GlobalAlloc block), with
; 512 KiB of "video memory" after it as the HAL's heap; the drawing
; functions jump straight to DIBENG, Enable and Control are its own.
; The 32-bit half of the HAL is W16THAL.DLL.
; W16RECT.DRV advertises source keys and 800 rows in two rectangular heaps. With the HAL
; released, the same allocation also fits a 16 or 32 bpp desktop.
; W16HIGH.DRV uses the same ReEnable test with a 16-bit initial screen,
; described as the drivers of real cards do: the PDEVICE comes from
; CreateDIBPDevice, whose masks alone say 5:6:5, and has more rows than
; the mode (GDIINFO). Its ReEnable also fails when GDI has not taken the
; hardware cursor off, when INT 31h reads more than DI from 16-bit code,
; and without the VTDAPI device.
; W16H555.DRV is W16HIGH.DRV with 5:5:5 pixels. Its HAL describes that
; screen, but lists the mode as 5:6:5, as CIRRUSMM.DRV does on the
; GD5429 (D3D8TEST, D3D9TEST).
; W16MODE.DRV is W16RECT.DRV that also takes the resolution VDD reports
; on ReEnable and exports ValidateMode (by name, as Windows 98 looks it
; up): 8, 16 and 32 bpp when the screen fits the 1200 KiB "video
; memory", VALMODE_NO_NODAC at 24 bpp (MODEPROBE, docs/TESTING.md).
; W16AGP.DRV is W16DISP.DRV with a 1 MiB nonlocal (AGP) heap template,
; DDCAPS2_NONLOCALVIDMEM and W16THAL.DLL's GetDriverInfo (HALTEST /N).
; W16BANK.DRV is W16DISP.DRV as CIRRUSMM.DRV is on the GD5429: its
; PDEVICE says BANKEDVRAM (VFlatD) and its HAL has Flip but no
; CreateSurface, so DirectDraw places the back buffers (HALTEST /B).
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16

CODE_AT equ     200h
%ifdef RECT_HEAP
DATA_AT equ     0C00h
NONRES_AT equ   1A00h
%else
DATA_AT equ     800h
NONRES_AT equ   1000h
%endif

%ifdef HIGH_COLOR
DEPTH   equ     16
COLORS  equ     -1
%ifdef RGB555
FLAGS   equ     1                       ; MINIDRIVER
%else
FLAGS   equ     41h                     ; MINIDRIVER, RGB565 like VBE 111h on QEMU
%endif
%elifdef BANKED
DEPTH   equ     8
COLORS  equ     256
FLAGS   equ     4003h                   ; MINIDRIVER, PALETTIZED, BANKEDVRAM
%else
DEPTH   equ     8
COLORS  equ     256
FLAGS   equ     3                       ; MINIDRIVER, PALETTIZED
%endif
PITCH   equ     640 * DEPTH / 8
SCREEN  equ     640 * 480
%ifdef RGB555
HEAP_PITCH equ  1280                    ; the HAL describes the 16-bit screen
%else
HEAP_PITCH equ  640
%endif
%ifdef RECT_HEAP
VRAM    equ     SCREEN * 4              ; the HAL still offers only 800 rows at 8 bpp
%else
VRAM    equ     SCREEN + 512 * 1024
%endif

; ---------------------------------------------------------------- header
        section hdr start=0
        db      'MZ'
        times   3Ah db 0
        dd      ne
ne:     db      'NE', 5, 10
        dw      enttab - ne, enttab_end - enttab
        dd      0
        dw      8301h                   ; DLL, single data
        dw      2                       ; automatic data segment
        dw      400h, 0                 ; heap, stack
        dw      libmain, 1              ; CS:IP
        dd      0                       ; SS:SP
        dw      2, 3                    ; segments, modules
        dw      nonres_end - nonres
        dw      segtab - ne, resnames - ne, resnames - ne
        dw      modref - ne, impnames - ne
        dd      NONRES_AT
        dw      0, 4, 0
        db      2, 0
        dw      0, 0, 0, 030Ah

segtab: dw      CODE_AT >> 4, code_end, 0D50h, code_end
        dw      DATA_AT >> 4, data_end, 0C51h, data_end

resnames:
        db      7, 'DISPLAY'
        dw      0
        db      0

modref: dw      kernel_name - impnames, dibeng_name - impnames, gdi_name - impnames
impnames:
        db      0
kernel_name:
        db      6, 'KERNEL'
dibeng_name:
        db      6, 'DIBENG'
gdi_name:
        db      3, 'GDI'

; entries: 1 BitBlt, 2 ColorInfo, 3 Control, 4 Disable, 5 Enable,
; 6-7 none, 8 Output, 9 none, 10 RealizeObject, 11-13 none, 14 ExtTextOut
enttab: db      5, 0FFh
        db      3, 0CDh, 3Fh, 1
        dw      bitblt
        db      3, 0CDh, 3Fh, 1
        dw      colorinfo
        db      3, 0CDh, 3Fh, 1
        dw      control
        db      3, 0CDh, 3Fh, 1
        dw      disable
        db      3, 0CDh, 3Fh, 1
        dw      enable
        db      2, 0
        db      1, 0FFh
        db      3, 0CDh, 3Fh, 1
        dw      output
        db      1, 0
        db      1, 0FFh
        db      3, 0CDh, 3Fh, 1
        dw      realize
        db      3, 0
        db      1, 0FFh
        db      3, 0CDh, 3Fh, 1
        dw      exttextout
%ifdef RECT_HEAP
        db      6, 0                    ; skip ordinals 15 through 20
        db      2, 0FFh
        db      3, 0CDh, 3Fh, 1         ; 21: the HAL's DestroyDriver
        dw      destroydriver
        db      3, 0CDh, 3Fh, 1         ; 22: SetPalette
        dw      setpalette
        db      8, 0                    ; skip ordinals 23 through 30
%ifdef MODES
        db      3, 0FFh
%else
        db      2, 0FFh
%endif
        db      3, 0CDh, 3Fh, 1
        dw      reenable
        db      3, 0CDh, 3Fh, 1
        dw      gamma_ramp
%ifdef HIGH_COLOR
        db      69, 0                   ; skip ordinals 33 through 101
        db      1, 0FFh
        db      3, 0CDh, 3Fh, 1         ; 102: SetCursor
        dw      setcursor
%endif
%ifdef MODES
        db      3, 0CDh, 3Fh, 1         ; 33: ValidateMode, found by name
        dw      validatemode
%endif
%endif
        db      0
enttab_end:

; --------------------------------------------------------- code segment
        section code start=CODE_AT vstart=0

%macro  prologue 0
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

libmain:
        mov     [hinst], di
        mov     ax, 1
        retf

; the drawing functions are DIBENG's
bitblt:
%ifdef RECT_HEAP
; As V2000.DRV: a pattern brush where the last one was is the last one,
; whatever its pixels are now, until RealizeObject makes one there.
; BitBlt(..., rop, lpPBrush at BP+10, lpDrawMode at BP+6)
        prologue
        pushad
        push    es
        mov     eax, [bp + 10]
        test    eax, eax
        jz      .draw
        les     si, [bp + 10]
        test    byte [es:si], 1         ; COLORSOLID
        jnz     .draw
        cmp     eax, [brush_at]
        je      .last
        call    keep_brush
.last:  mov     word [bp + 10], brush
        mov     [bp + 12], ds
.draw:  pop     es
        popad
        pop     ds
        pop     bp
        dec     bp
%endif
        jmp     0:0FFFFh
fix_bitblt equ $ - 4
%ifdef RECT_HEAP
; the brush at ES:SI, EAX, is the last one
keep_brush:
        mov     [brush_at], eax
        mov     di, brush
        mov     cx, BRUSH_BYTES / 2
.copy:  mov     ax, [es:si]
        mov     [di], ax
        add     si, 2
        add     di, 2
        loop    .copy
        ret
%endif
colorinfo:
        jmp     0:0FFFFh
fix_colorinfo equ $ - 4
output: jmp     0:0FFFFh
fix_output equ $ - 4
disable:
        jmp     0:0FFFFh
fix_disable equ $ - 4
%ifdef RECT_HEAP
; DDIGammaRamp(lpDevice, set, lpRamp). Keep the entry callable at
; both depths so ignoring the changing dpCaps1 will fail the test.
gamma_ramp:
        prologue
        push    si
        push    di
        mov     eax, [bp + 12]
        cmp     eax, [pdev]
        jne     .bad
        les     di, [bp + 6]
        mov     si, ramp
        mov     cx, 3 * 256
        cmp     word [bp + 10], 0
        je      .read
.write: mov     al, [es:di + 1]
        mov     [si], al
        inc     si
        add     di, 2
        loop    .write
        jmp     .ok
.read:  xor     ax, ax
.next:  mov     ah, [si]
        inc     si
        stosw
        loop    .next
.ok:    mov     ax, 1
        jmp     .out
.bad:   xor     ax, ax
.out:   xor     dx, dx
        pop     di
        pop     si
        epilogue 10

; SetPalette(start, count, lpRGBQUADs): what GDI gave the "hardware",
; read back with escape 7018h (DISPCHK /8)
setpalette:
        prologue
        inc     word [palcalls]
        mov     ax, [bp + 12]
        mov     [palfirst], ax
        mov     ax, [bp + 10]
        mov     [palcount], ax
        les     bx, [bp + 6]
        mov     eax, [es:bx]
        mov     [palrgb], eax
        epilogue 8

; DWORD DestroyDriver(LPDDHAL_DESTROYDRIVERDATA), 16-bit: DirectDraw is over
destroydriver:
        prologue
        mov     dword [shared + 44], 0
        mov     ax, 1
        xor     dx, dx
        epilogue 4

; W16THAL.DLL's memory is written on each mode change (ATI2DRAA.DRV); a
; fault when the DLL has gone without DestroyDriver
touch_hal:
        cmp     dword [shared + 44], 0
        je      .out
        xor     ax, ax                  ; a descriptor of 4 bytes there
        mov     cx, 1
        int     31h
        jc      .out
        mov     bx, ax
        mov     dx, [shared + 44]
        mov     cx, [shared + 46]
        mov     ax, 7
        int     31h
        xor     cx, cx
        mov     dx, 3
        mov     ax, 8
        int     31h
        push    es
        mov     es, bx
        inc     dword [es:0]
        pop     es
        mov     ax, 1
        int     31h
.out:   ret

%ifdef HIGH_COLOR
; SetCursor(lpCursorShape): NULL takes the cursor off
setcursor:
        prologue
        mov     eax, [bp + 6]
        inc     word [cursors]
        mov     [cursor], eax
        epilogue 4

; AX = 0: something a 16-bit driver relies on is missing
check_host:
        push    si
        push    edi
        push    es
        xor     si, si
        cmp     word [cursors], 0       ; the chip's cursor was never taken off
        je      .out
        cmp     dword [cursor], 0
        jne     .out
        ; Real-mode INT 12h (memory size) with the call structure at
        ; ES:DI. TGIUL95.DRV has garbage in the high half of EDI here.
        push    ds
        pop     es
        mov     di, rmcall
        and     edi, 0FFFFh
        or      edi, 12340000h
        mov     word [rmcall + 1Ch], 0
        mov     bx, 12h
        xor     cx, cx
        mov     ax, 0300h
        int     31h
        jc      .out
        cmp     word [rmcall + 1Ch], 256        ; KiB, in AX
        jb      .out
        mov     ax, 1684h               ; the timer device's API (V2000.DRV)
        mov     bx, 442h
        xor     di, di
        mov     es, di
        int     2Fh
        mov     ax, es
        test    ax, ax
        jz      .out
        mov     [vtd_api], di
        mov     [vtd_api + 2], ax
        mov     ax, 4                   ; the time in ms, DX:AX
        call    far [vtd_api]
        or      ax, dx
        jz      .out
        inc     si
.out:   mov     ax, si
        pop     es
        pop     edi
        pop     si
        ret
%endif

reenable:
        prologue
        push    di
%ifdef HIGH_COLOR
        call    check_host
        test    ax, ax
        jz      .out
%endif
        call    touch_hal
        call    check_mux
        test    ax, ax
        jz      .out
        mov     ax, 1684h               ; PM API of the VDD
        mov     bx, 0Ah
        int     2Fh
        mov     ax, es
        test    ax, ax
        jz      .out
        mov     [vdd_api], di
        mov     [vdd_api + 2], ax
        call    check_config
        test    ax, ax
        jz      .out
        movzx   bx, byte [displayinfo + 31]
%ifdef MODES
        ; the resolution VDD reports, if the screen fits the memory
        movzx   eax, word [displayinfo + 24]
        mov     [mode_w], ax
        movzx   ecx, word [displayinfo + 26]
        mov     [mode_h], cx
        imul    eax, ecx
        movzx   ecx, bx
        shr     ecx, 3
        imul    eax, ecx
        cmp     eax, VRAM
        jbe     .fits
        xor     ax, ax
        jmp     .out
.fits:
%endif
%ifdef HIGH_COLOR
        ; An 8 bpp PDEVICE needs a DIBENGINE and a full BITMAPINFO.
        ; Refuse the switch if the original selector cannot hold both.
        cmp     bx, 8
        jne     .ready
        les     di, [bp + 10]
        mov     ax, es
        lsl     eax, ax
        jnz     .short
        movzx   ecx, di
        add     ecx, 30h + 40 + 256 * 4 - 1
        cmp     eax, ecx
        jae     .ready
.short: xor     ax, ax
        jmp     .out
.ready:
%endif
        mov     cx, 640
        mov     dx, 3                   ; MINIDRIVER, PALETTIZED
        cmp     bx, 8
        je      .set
        mov     cx, 2560
        mov     dx, 1                   ; MINIDRIVER, XRGB8888
        cmp     bx, 32
        je      .set
        xor     ax, ax
        cmp     bx, 16
        jne     .out
        mov     cx, 1280
%ifdef HIGH_COLOR
        mov     dx, FLAGS               ; same masks on returning to the desktop
%endif
.set:
%ifdef MODES
        mov     ax, bx
        shr     ax, 3
        mov     cx, [mode_w]
        imul    cx, ax                  ; the pitch
%endif
        les     di, [bp + 6]            ; lpGDIInfo
        mov     [es:di + 12], bx
%ifdef MODES
        mov     ax, [mode_w]
        mov     [es:di + 8], ax
        mov     [bmi + 4], ax
        mov     word [bmi + 6], 0
        mov     ax, [mode_h]
        mov     [es:di + 10], ax
        neg     ax
        mov     [bmi + 8], ax
        mov     word [bmi + 10], -1
%endif
        mov     word [es:di + 94], 0    ; dpCaps1
        cmp     bx, 16
        jne     .device
        mov     word [es:di + 94], 20h  ; C1_GAMMA_RAMP
.device:
        les     di, [bp + 10]           ; lpDevice
%ifdef MODES
        mov     ax, [mode_w]
        mov     [es:di + 2], ax
        mov     ax, [mode_h]
        mov     [es:di + 4], ax
%endif
        mov     [es:di + 6], cx
        mov     [es:di + 9], bl
        mov     [es:di + 14], cx
        mov     [es:di + 28], dx
        mov     [bmi + 14], bx
        mov     ax, 1
.out:   xor     dx, dx
        pop     di
        epilogue 8

%ifdef MODES
; UINT ValidateMode(DISPVALMODE FAR *): size, bpp, width, height
validatemode:
        prologue
        push    di
        les     di, [bp + 6]
        mov     bx, [es:di + 2]
        mov     ax, 3                   ; VALMODE_NO_NODAC
        cmp     bx, 24
        je      .out
        mov     ax, 4                   ; VALMODE_NO_UNKNOWN
        cmp     bx, 8
        je      .size
        cmp     bx, 16
        je      .size
        cmp     bx, 32
        jne     .out
.size:  movzx   eax, word [es:di + 4]
        movzx   ecx, word [es:di + 6]
        imul    eax, ecx
        movzx   ecx, bx
        shr     ecx, 3
        imul    eax, ecx
        cmp     eax, VRAM
        mov     ax, 2                   ; VALMODE_NO_NOMEM
        ja      .out
        xor     ax, ax                  ; VALMODE_YES
.out:   xor     dx, dx
        pop     di
        epilogue 4
%endif

; S3MM.DRV calls INT 2Fh AX=4027h around its mode change, and its own
; hook returns with a 16-bit IRET. The program that changes the mode need
; not be the one that enabled the driver (HALTEST /2). AX = 0: failed.
check_mux:
        push    si
        mov     si, sp
        mov     ax, 352Fh
        int     21h
        mov     [old_mux], bx
        mov     [old_mux + 2], es
        push    ds
        push    cs
        pop     ds
        mov     dx, .mux
        mov     ax, 252Fh
        int     21h
        pop     ds
        mov     ax, 4027h
        int     2Fh
        push    ax
        push    ds
        lds     dx, [old_mux]
        mov     ax, 252Fh
        int     21h
        pop     ds
        pop     dx
        xor     ax, ax
        cmp     dx, 5AA5h
        jne     .out
        cmp     sp, si
        jne     .out
        inc     ax
.out:   mov     sp, si
        pop     si
        ret
.mux:   cmp     ax, 4027h
        je      .ours
        jmp     far [old_mux]           ; only this driver calls meanwhile: DS is ours
.ours:  mov     ax, 5AA5h
        iret

; Windows 98 VDD_GET_DISPLAY_CONFIG, including the layout used by
; ATIR3 and ATI2DRAE. A failed check makes ReEnable fail in DISPCHK.
check_config:
        push    ds
        pop     es
        mov     di, displayinfo
        mov     word [di], -1
        xor     ebx, ebx
        mov     ecx, 74
        mov     eax, 85h
        call    far [vdd_api]
        cmp     eax, -1
        jne     .bad
        mov     ebx, 1
        mov     ecx, 33
        mov     eax, 85h
        call    far [vdd_api]
        cmp     eax, -1
        jne     .bad
        cmp     word [di], -1
        jne     .bad
        mov     word [di + 32], -1
        mov     ecx, 34
        mov     eax, 85h
        call    far [vdd_api]
        test    eax, eax
        jnz     .bad
        cmp     word [di], 34
        jne     .bad
        cmp     word [di + 32], -1      ; no partial monitor data
        jne     .bad
        mov     word [di + 50], -1
        mov     ecx, 50
        mov     eax, 85h
        call    far [vdd_api]
        test    eax, eax
        jnz     .bad
        cmp     word [di], 50
        jne     .bad
        cmp     word [di + 50], -1
        jne     .bad
        push    ss
        pop     es
        mov     di, sp
        sub     di, 76                  ; last word overlaps the far return IP
        mov     ecx, 74
        mov     eax, 85h
        call    far [vdd_api]
        test    eax, eax
        jnz     .bad
        cmp     word [es:di], 74
        jne     .bad
        movzx   eax, word [displayinfo + 24]
        cmp     [es:di + 66], eax
        jne     .bad
        movzx   eax, word [displayinfo + 26]
        cmp     [es:di + 70], eax
        jne     .bad
        mov     ax, 1
        ret
.bad:   xor     ax, ax
        ret
%endif
realize:
%ifndef BANKED
        prologue
        cmp     word [bp + 18], 5       ; OBJ_PBITMAP: a bitmap behind the screen
        je      .bitmap
        cmp     word [bp + 18], -5
        je      .free
%ifdef RECT_HEAP
        cmp     word [bp + 18], 2       ; OBJ_BRUSH
        je      .brush
%endif
        pop     ds
        pop     bp
        dec     bp
%endif
        jmp     0:0FFFFh
fix_realize equ $ - 4
%ifdef RECT_HEAP
.brush: push    dword [bp + 20]         ; the same call, then look at the brush
        push    word [bp + 18]
        push    dword [bp + 14]
        push    dword [bp + 10]
        push    dword [bp + 6]
        call    0:0FFFFh
fix_brush equ $ - 4
        pushad
        push    es
        mov     eax, [bp + 10]          ; lpOutObj, NULL: only the size
        test    eax, eax
        jz      .kept
        les     si, [bp + 10]
        test    byte [es:si], 1
        jnz     .kept
        call    keep_brush
.kept:  pop     es
        popad
        epilogue 18
%endif
%ifndef BANKED
; Rows of video memory after the last bitmap. They are free again when
; no bitmap is left. The object is a DIBENGINE like the screen's.
.bitmap:
        push    si
        push    di
        les     bx, [bp + 14]           ; lpInObj: its size
        mov     cx, [es:bx + 2]
        mov     dx, [es:bx + 4]
        les     bx, [pdev]
        xor     ax, ax
        cmp     cx, [es:bx + 2]         ; wider than the screen
        ja      .out
        movzx   eax, word [es:bx + 14]
        movzx   esi, word [es:bx + 4]
        add     si, [bmrows]
        add     si, dx                  ; the row after it
        imul    eax, esi
        cmp     eax, VRAM
        mov     ax, 0
        ja      .out
        les     di, [bp + 10]           ; lpOutObj, NULL: only the size
        mov     ax, es
        or      ax, di
        mov     ax, 30h
        jz      .out
        push    ds
        lds     si, [pdev]
        mov     bx, di
        mov     ax, cx
        mov     cx, 30h / 2
        cld
        rep     movsw
        pop     ds
        mov     [es:bx + 2], ax
        mov     [es:bx + 4], dx
%ifdef RECT_HEAP                         ; rows only as long as needed, as ATI2DRAA.DRV's
        movzx   si, byte [es:bx + 9]
        shr     si, 3
        push    dx
        imul    si, ax
        pop     dx
        add     si, 7
        and     si, ~7
        mov     [es:bx + 6], si
        mov     [es:bx + 14], si
        or      word [es:bx + 28], 8000h ; VRAM
%endif
        mov     word [es:bx + 18], 0    ; not the screen
        mov     word [es:bx + 20], 0
        push    es
        push    bx
        les     bx, [pdev]
        movzx   ecx, word [es:bx + 14]
        movzx   eax, word [es:bx + 4]
        pop     bx
        pop     es
        add     ax, [bmrows]
        imul    eax, ecx
        add     [es:bx + 22], eax       ; deBitsOffset
        add     [bmrows], dx
        inc     word [bitmaps]
        mov     ax, 30h
.out:   xor     dx, dx
        pop     di
        pop     si
        epilogue 18
.free:  dec     word [bitmaps]
        jnz     .freed
        mov     word [bmrows], 0
.freed: mov     ax, 1
        xor     dx, dx
        epilogue 18
%endif
exttextout:
        jmp     0:0FFFFh
fix_text equ $ - 4

; UINT Enable(lpDevice, wStyle, lpDeviceType, lpOutputFile, lpData)
enable: prologue
        push    si
        push    di
        ; The primary display gets three null far pointers on both calls.
        mov     eax, [bp + 6]           ; lpData
        or      eax, [bp + 10]          ; lpOutputFile
        or      eax, [bp + 14]          ; lpDeviceType
        jz      .primary
        xor     ax, ax
        jmp     .out
.primary:
        les     di, [bp + 20]           ; lpDevice
        test    word [bp + 18], 1       ; InquireInfo: a GDIINFO
        jz      .device
        mov     cx, 110 / 2
        xor     ax, ax
        push    di
        rep     stosw
        pop     di
        mov     word [es:di + 0], 400h  ; dpVersion
        mov     word [es:di + 2], 1     ; DT_RASDISPLAY
        mov     word [es:di + 4], 208   ; size in mm
        mov     word [es:di + 6], 156
        mov     word [es:di + 8], 640
        mov     word [es:di + 10], 480
        mov     word [es:di + 12], DEPTH ; bits per pixel
        mov     word [es:di + 14], 1    ; planes
        mov     word [es:di + 24], COLORS
        mov     word [es:di + 26], 30h  ; dpDEVICEsize: a DIBENGINE
%ifndef BANKED
        mov     word [es:di + 38], 8000h ; dpRaster: RC_DEVBITS
%endif
%ifdef HIGH_COLOR
        mov     word [es:di + 94], 20h  ; C1_GAMMA_RAMP
%endif
        mov     ax, 6Eh
        jmp     .out
.device:                                ; EnableDevice: the "screen"
%ifdef CRASH                            ; W16CRASH.DRV: a driver that faults here
        mov     ax, 0FFFFh              ; no such selector
        mov     es, ax
%endif
        push    word 40h                ; GlobalAlloc(GMEM_ZEROINIT, VRAM)
        push    dword VRAM
        call    0:0FFFFh
fix_galloc equ $ - 4
        or      ax, ax
        jz      .out
        mov     [fbsel], ax
        push    ax                      ; GetSelectorBase: the flat address
        call    0:0FFFFh
fix_gsb equ $ - 4
        mov     [fbbase], ax
        mov     [fbbase + 2], dx
        les     di, [bp + 20]
        mov     cx, 30h / 2
        xor     ax, ax
        push    di
        rep     stosw
        pop     di
%ifdef HIGH_COLOR
        push    es                      ; CreateDIBPDevice(lpInfo, lpDevice, lpBits, flags)
        push    di
        push    ds
        push    word tallbmi
        push    es
        push    di
        push    word [fbsel]
        push    word 0
        push    word 1                  ; MINIDRIVER: the masks give FIVE6FIVE
        call    0:0FFFFh
fix_cdp equ $ - 4
        pop     di
        pop     es
        cmp     word [es:di + 28], FLAGS
        mov     ax, 0
        jne     .out
        mov     word [es:di + 4], 500   ; more rows than the mode shows
%else
        ; As Matrox's MGA.DRV does: DIB_Enable makes the PDEVICE a DIB of
        ; one pixel, and DIB_SetPaletteTranslate returns with ES = its selector
        push    es                      ; DIB_Enable(lpDevice, 0, NULL, NULL, NULL)
        push    di
        times 7 push word 0
        call    0:0FFFFh
fix_denable equ $ - 4
        push    ds                      ; not the PDEVICE's
        pop     es
        push    dword 0                 ; DIB_SetPaletteTranslate(NULL)
        call    0:0FFFFh
fix_xlat equ $ - 4
        mov     cx, es
        xor     ax, ax
        cmp     cx, [bp + 22]
        jne     .out
        cmp     word [es:di + 0], 4449h
        jne     .out
        cmp     dword [es:di + 2], 10001h ; width and height
        jne     .out
        mov     word [es:di + 0], 5250h ; 'RP'
        mov     word [es:di + 2], 640
        mov     word [es:di + 4], 480
        mov     word [es:di + 6], PITCH
        mov     byte [es:di + 8], 1
        mov     byte [es:di + 9], DEPTH
        mov     word [es:di + 14], PITCH ; deDeltaScan
        mov     [es:di + 18], di        ; delpPDevice
        mov     [es:di + 20], es
        mov     word [es:di + 22], 0    ; deBitsOffset: DIB_Enable left its own there
        mov     word [es:di + 24], 0
        mov     ax, [fbsel]
        mov     [es:di + 26], ax        ; deBitsSelector
        mov     word [es:di + 28], FLAGS
        mov     word [es:di + 30], 400h
%endif
        mov     word [es:di + 32], bmi  ; deBitmapInfo
        mov     [es:di + 34], ds
        mov     [pdev], di
        mov     [pdev + 2], es
        mov     ax, 1
.out:   xor     dx, dx
        pop     di
        pop     si
        epilogue 18

; WORD Control(lpDevice, wFunction, lpInput, lpOutput): the DirectDraw
; escapes, as tests/w16drv.asm, with a DDHALINFO for the memory screen
control:
        prologue
        push    si
        push    di
        mov     ax, [bp + 14]
%ifdef RECT_HEAP
        cmp     ax, 7018h              ; SetPalette calls: count, first, n, first RGBQUAD
        jne     .zesc
        les     bx, [bp + 6]
        mov     ax, [palcalls]
        mov     [es:bx], ax
        mov     ax, [palfirst]
        mov     [es:bx + 2], ax
        mov     ax, [palcount]
        mov     [es:bx + 4], ax
        mov     eax, [palrgb]
        mov     [es:bx + 6], eax
        mov     ax, 1
        jmp     .out
.zesc:  cmp     ax, 7017h              ; our private escape, count zero
        jne     .query
        les     bx, [bp + 10]
        mov     ax, [es:bx]
        inc     ax
        les     bx, [bp + 6]
        mov     [es:bx], ax
        mov     ax, 1
        jmp     .out
.query:
%endif
        cmp     ax, 8                   ; QUERYESCSUPPORT
        jne     .dci
        les     bx, [bp + 10]
        xor     ax, ax
        cmp     word [es:bx], 3075
        je      .yes
        cmp     word [es:bx], 4353
        jne     .out
.yes:   mov     ax, 1
        jmp     .out
.dci:   cmp     ax, 4353                ; OPENGL_GETINFO: GLTEST's driver
        jne     .dci2
        les     di, [bp + 6]
        mov     dword [es:di], 2        ; of the structure
        mov     dword [es:di + 4], 7    ; for DrvValidateVersion
        add     di, 8
        mov     si, s_opengl
        call    copystr
        mov     ax, 1
        jmp     .out
.dci2:  cmp     ax, 3075
        jne     .zero
        les     bx, [bp + 10]
        cmp     word [es:bx + 12], 200h
        jne     .zero
        mov     ax, [es:bx]
        cmp     ax, 11
        je      .name
        cmp     ax, 12
        je      .fns
        cmp     ax, 10
        je      .create
        mov     ax, -1
        mov     dx, ax
        jmp     .ret
.name:  les     di, [bp + 6]
        mov     si, s_hal
        call    copystr
        les     di, [bp + 6]
        add     di, 260
        mov     si, s_entry
        call    copystr
        les     di, [bp + 6]
        mov     word [es:di + 324], shared
        mov     [es:di + 326], ds
        mov     ax, 1
        jmp     .out
.fns:   les     bx, [es:bx + 4]
        mov     ax, [es:bx + 4]
        mov     [setinfo], ax
        mov     ax, [es:bx + 6]
        mov     [setinfo + 2], ax
        mov     ax, 1
        jmp     .out
.create:
        xor     ax, ax
        cmp     word [setinfo + 2], 0
        je      .out
        cmp     word [fbsel], 0
        je      .out
%ifdef RECT_HEAP
        ; A Win16 Escape during DDCREATEDRIVEROBJECT. Both pointers
        ; must work even with count zero. The outer DCICMD must survive.
        push    ds
        push    word display_name
        push    dword 0
        push    dword 0
        push    dword 0
        call    0:0FFFFh                ; CreateDC("DISPLAY", NULL, NULL, NULL)
fix_dc equ $ - 4
        test    ax, ax
        jz      .out
        mov     word [reply], 0
        push    ax                      ; for DeleteDC
        push    ax
        push    word 7017h
        push    word 0
        push    ds
        push    word request
        push    ds
        push    word reply
        call    0:0FFFFh                ; Escape
fix_escape equ $ - 4
        mov     si, ax
        call    0:0FFFFh                ; DeleteDC
fix_deletedc equ $ - 4
        cmp     si, 1
        jne     .zero
        cmp     word [reply], 1235h
        jne     .zero
        les     bx, [bp + 10]
        cmp     word [es:bx], 10
        jne     .zero
%endif
        ; the 32-bit functions W16THAL.DLL wrote into the shared block:
        ; CreateSurface, Blt, Lock, WaitForVerticalBlank, GetBltStatus,
        ; CanCreateSurface, DestroySurface, UpdateOverlay, SetOverlayPosition, Flip
        mov     si, shared
%ifdef RECT_HEAP
        mov     word [ddcb + 8], destroydriver ; 16-bit, its flag bit stays clear
        mov     [ddcb + 10], cs
%endif
        mov     di, ddcb + 12           ; CreateSurface
        call    copy4
        mov     di, surfcb + 28         ; Blt
        call    copy4
        mov     di, surfcb + 20         ; Lock
        call    copy4
        mov     di, ddcb + 24           ; WaitForVerticalBlank
        call    copy4
        mov     di, surfcb + 40         ; GetBltStatus
        call    copy4
        mov     di, ddcb + 28           ; CanCreateSurface
        call    copy4
        mov     di, surfcb + 8          ; DestroySurface
        call    copy4
%ifndef RECT_HEAP
        mov     di, surfcb + 48         ; UpdateOverlay
        call    copy4
        mov     di, surfcb + 52         ; SetOverlayPosition
        call    copy4
        mov     di, surfcb + 12         ; Flip
        call    copy4
        mov     [halinfo + 426], ds
%endif
%ifdef AGP
        mov     si, shared + 40         ; GetDriverInfo
        mov     di, halinfo + 416
        call    copy4
%endif
%ifdef RGB555
        mov     [halinfo + 434], ds     ; lpModeInfo
%endif
%ifdef BANKED
        mov     [halinfo + 434], ds     ; lpModeInfo
        call    vdd_register
%endif
        mov     ax, [fbbase]            ; fpPrimary and the heap after the screen
        mov     dx, [fbbase + 2]
        mov     [halinfo + 16], ax
        mov     [halinfo + 18], dx
%ifdef BANKED
        add     ax, [offscr]            ; after what VDD_DRIVER_REGISTER keeps
        adc     dx, [offscr + 2]
%else
        add     ax, SCREEN * HEAP_PITCH / 640 & 0FFFFh
        adc     dx, SCREEN * HEAP_PITCH / 640 >> 16
%endif
%ifdef RECT_HEAP
        mov     [heap2 + 4], ax
        mov     [heap2 + 6], dx
        add     ax, HEAP_PITCH * RECT_LOW
        adc     dx, 0
%endif
        mov     [heap + 4], ax
        mov     [heap + 6], dx
%ifndef RECT_HEAP
        mov     ax, [fbbase]
        mov     dx, [fbbase + 2]
        add     ax, (VRAM - 1) & 0FFFFh
        adc     dx, (VRAM - 1) >> 16
        mov     [heap + 8], ax
        mov     [heap + 10], dx
%endif
        mov     ax, [pdev]
        mov     [halinfo + 440], ax
        mov     ax, [pdev + 2]
        mov     [halinfo + 442], ax
        mov     ax, [hinst]
        mov     [halinfo + 444], ax
        mov     [halinfo + 6], ds
        mov     [halinfo + 10], ds
        mov     [halinfo + 94], ds
        push    ds                      ; DDHAL_SetInfo(&halinfo, FALSE)
        push    word halinfo
        push    word 0
        call    far [setinfo]
        les     bx, [bp + 6]
        mov     cx, [hinst]
        mov     [es:bx], cx
        mov     word [es:bx + 2], 0
        jmp     .out
.zero:  xor     ax, ax
.out:   xor     dx, dx
.ret:   pop     di
        pop     si
        epilogue 14

%ifdef BANKED
; VDD_DRIVER_REGISTER (80h) as CIRRUSMM.DRV calls it after its mode set:
; ECX = the visible screen's bytes, EDX = 0 (4-plane VGA in a window),
; ES:DI = the routine that restores the mode. EAX = where the driver's
; own off-screen memory may start: the heap goes there.
vdd_register:
        pushad
        push    es
        mov     ax, 1684h
        mov     bx, 0Ah
        int     2Fh
        mov     ax, es
        test    ax, ax
        jz      .out
        mov     [bank_vdd], di
        mov     [bank_vdd + 2], ax
        push    cs
        pop     es
        mov     di, reset_hires
        mov     ecx, SCREEN
        xor     edx, edx
        mov     eax, 80h
        call    far [bank_vdd]
        cmp     eax, SCREEN
        jb      .out
        cmp     eax, VRAM
        jae     .out
        mov     [offscr], eax
        mov     ecx, VRAM
        sub     ecx, eax
        mov     [vidmem_tf], ecx
        mov     [vidmem_tf + 4], ecx
.out:   pop     es
        popad
        ret

reset_hires:
        retf
%endif

copystr:
        lodsb
        stosb
        or      al, al
        jnz     copystr
        ret

; a DWORD from DS:SI to DS:DI, SI moves on
copy4:  lodsw
        mov     [di], ax
        lodsw
        mov     [di + 2], ax
        ret
code_end:

        section codereloc follows=code align=1 vstart=0
        dw      (reloc_end - $ - 2) / 8
        db      3, 1                    ; far pointers, import by ordinal
        dw      fix_bitblt, 2, 1        ; DIBENG.1 DIB_BitBlt
        db      3, 1
        dw      fix_colorinfo, 2, 2
        db      3, 1
        dw      fix_output, 2, 8
        db      3, 1
        dw      fix_disable, 2, 4
        db      3, 1
        dw      fix_realize, 2, 10
        db      3, 1
        dw      fix_text, 2, 14
        db      3, 1
        dw      fix_galloc, 1, 15       ; KERNEL.15 GlobalAlloc
        db      3, 1
        dw      fix_gsb, 1, 186         ; KERNEL.186 GetSelectorBase
%ifdef HIGH_COLOR
        db      3, 1
        dw      fix_cdp, 2, 300         ; DIBENG.300 CreateDIBPDevice
%else
        db      3, 1
        dw      fix_denable, 2, 5       ; DIBENG.5 DIB_Enable
        db      3, 1
        dw      fix_xlat, 2, 24         ; DIBENG.24 DIB_SetPaletteTranslate
%endif
%ifdef RECT_HEAP
        db      3, 1
        dw      fix_brush, 2, 10
        db      3, 1
        dw      fix_dc, 3, 53
        db      3, 1
        dw      fix_escape, 3, 38
        db      3, 1
        dw      fix_deletedc, 3, 68
%endif
reloc_end:

; --------------------------------------------------------- data segment
        section data start=DATA_AT vstart=0
        dw      0
hinst:  dw      0
fbsel:  dw      0
        align   4
fbbase: dd      0
bmrows  dw      0                       ; rows and bitmaps in use after the screen
bitmaps dw      0
pdev:   dd      0
setinfo: dd     0
shared: times 12 dd 0
s_hal:  db      'W16THAL.DLL', 0
s_opengl: db    'W98RWGL', 0
%ifdef RECT_HEAP
s_entry: db     'InitZero', 0
%else
s_entry: db     'DriverInit', 0
%endif
        align   4
%ifdef BANKED
ddcb:   dd      48, 30h                 ; CanCreateSurface, WaitForVerticalBlank
%else
ddcb:   dd      48, 32h                 ; CreateSurface, CanCreateSurface, WaitForVerticalBlank
%endif
        times 10 dd 0
%ifdef RECT_HEAP
surfcb: dd      64, 129h                ; DestroySurface, Lock, Blt, GetBltStatus
%else
fourcc: db      'UYVY', 'TEST', 'UYVY', 'YV12', 'YUY2', 'YVU9'
surfcb: dd      64, 0D2Bh               ; also UpdateOverlay, SetOverlayPosition and Flip
%endif
        times 14 dd 0
%ifdef RECT_HEAP
display_name: db 'DISPLAY', 0
request: dw     1234h
reply:  dw      0
vdd_api: dd     0
displayinfo: times 74 db 0
old_mux: dd     0
mode_w: dw      640
mode_h: dw      480
        align   4
; as S3MM.DRV: the memory after a reserved area, then the few rows before
; it. Offscreen plain is allowed on the second pass.
RECT_LOW equ    14
%ifdef RGB555
RECT_ROWS equ   480                     ; a 16-bit screen leaves these at its own pitch
%else
RECT_ROWS equ   800
%endif
heap:   dd      2, 0, HEAP_PITCH, 40h, 0, RECT_ROWS - RECT_LOW
heap2:  dd      2, 0, HEAP_PITCH, 40h, 0, RECT_LOW
%else
%ifdef BANKED
offscr: dd      SCREEN                  ; the heap's offset from fpPrimary
bank_vdd: dd    0
%endif
heap:   dd      1, 0, 0, 0, 0, 0        ; VIDMEM: linear, set at run time
%ifdef AGP
        dd      19h, 0, 0FFFFFh, 0, 0, 0        ; nonlocal, write combining: 1 MiB anywhere
%endif
%endif
halinfo:
        dd      460, ddcb, surfcb, 0
        dd      0, 0, 640, 480, HEAP_PITCH      ; vmiData: fpPrimary set at run time
%ifdef RGB555
        dd      20h, 40h, 0, 16, 7C00h, 3E0h, 1Fh, 0    ; ddpfDisplay: RGB
%else
        dd      20h, 60h, 0, 8, 0, 0, 0, 0      ; ddpfDisplay: RGB, palettized 8
%endif
        dd      8, 8, 8, 8, 8           ; alignments
%ifdef AGP
        dd      2, heap
%elifdef RECT_HEAP
        dd      2, heap
%else
        dd      1, heap
%endif
%ifdef RECT_HEAP
        dd      316, 04C00040h, 0, 201h ; DDCAPS_ALPHA, DDCAPS_COLORKEY, single source and destination
        times 4 dd 0
        dd      800h                    ; dwAlphaBltConstBitDepths: DDBD_8
        times 6 dd 0
%else
%ifdef AGP
        dd      316, 14402840h, 200h, 2010h     ; and DDCAPS2_NONLOCALVIDMEM
%else
        dd      316, 14402840h, 0, 2010h ; Blt and fills, FourCC overlays with single source and destination keys
%endif
        times 10 dd 0
        dd      400h                    ; dwZBufferBitDepths: DDBD_16
%endif
vidmem_tf:
        dd      VRAM - SCREEN * HEAP_PITCH / 640, VRAM - SCREEN * HEAP_PITCH / 640      ; dwVidMemTotal, dwVidMemFree
%ifdef RECT_HEAP
        times 62 dd 0
        dd      60
%ifdef RGB555
        dd      0, 0, 0, 1, mode555
%else
        dd      0, 0, 0, 0, 0           ; GetDriverInfo, mode index, FOURCCs, modes
%endif
%else
        dd      1, 0, 6                 ; max visible, current, FourCC count
        times 13 dd 0                   ; alignment fields and ROPs
%ifdef AGP
        dd      20021010h               ; also DDSCAPS_NONLOCALVIDMEM
%else
        dd      21010h                  ; DDSCAPS_ZBUFFER, DDSCAPS_TEXTURE and DDSCAPS_FLIP
%endif
        times 45 dd 0
        dd      60
        dd      0, 0, fourcc
%ifdef BANKED
        dd      2, bank_modes
%else
        dd      0, 0
%endif
%endif
%ifdef AGP
        dd      5, 0, 0, 0, 0, 0        ; primary display, GetDriverInfo set; PDEVICE, hInstance at run time
%else
        dd      1, 0, 0, 0, 0, 0        ; primary display; PDEVICE, hInstance set at run time
%endif
%ifdef RGB555
mode555:
        dd      640, 480, 1280, 16
        dw      0, 0
        dd      0F800h, 7E0h, 1Fh, 0
%endif
%ifdef BANKED
bank_modes:
        dd      640, 480, 640, 8
        dw      1, 0
        dd      0, 0, 0, 0
        dd      320, 240, 960, 24
        dw      0, 0
        dd      -1, -1, -1, 0           ; CIRRUSMM's 24 bpp masks
%endif
bmi:    dd      40, 640, -480
        dw      1, DEPTH
        dd      0, 0, 0, 0, 256, 0
%assign i 0
%rep 256
        db      i, i, i, 0              ; a grey ramp
%assign i i + 1
%endrep
%ifdef RECT_HEAP
        align   4
BRUSH_BYTES equ 334                     ; a DIB_Brush of the DDK
brush_at: dd    0                       ; the pattern brush last drawn with
brush:  times BRUSH_BYTES db 0
%ifdef HIGH_COLOR
        align   4
tallbmi: dd     40, 640, -480
        dw      1, DEPTH
        dd      3, 0, 0, 0, 0, 0        ; BI_BITFIELDS
%ifdef RGB555
        dd      7C00h, 3E0h, 1Fh
%else
        dd      0F800h, 7E0h, 1Fh
%endif
cursor: dd      -1
vtd_api: dd     0
rmcall: times 32h db 0                  ; INT 31h AX=0300h: AX at 1Ch, SS:SP 0
cursors: dw     0
%endif
palcalls: dw    0
palfirst: dw    0
palcount: dw    0
palrgb: dd      0
ramp:
%assign i 0
%rep 3 * 256
        db      i & 255
%assign i i + 1
%endrep
%endif
data_end:

        section nonres start=NONRES_AT vstart=0
nonres: db      13, 'DISPLAY: test'
        dw      0
%ifdef MODES
        db      12, 'VALIDATEMODE'
        dw      33
%endif
        db      0
nonres_end:
