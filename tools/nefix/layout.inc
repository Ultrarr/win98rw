; Shared NE file layout and 16-bit entry points. Each probe
; supplies its own relocation records and prefilled slots.
        cpu     386
        bits    16
CODE_AT equ 200h
U32_AT  equ 300h
C16_AT  equ 400h
        section hdr start=0
        db      'MZ'
        times   3Ah db 0
        dd      ne
ne:     db      'NE', 5, 10
        dw      enttab - ne, enttab_end - enttab
        dd      0
        dw      8000h                   ; DLL, no data
        dw      0                       ; automatic data segment
        dw      0, 0
        dw      libmain, 1
        dd      0
        dw      3, 1                    ; segments, modules
        dw      nonres_end - nonres
        dw      segtab - ne, resnames - ne, resnames - ne
        dw      modref - ne, impnames - ne
        dd      nonres
        dw      0, 4, 0
        db      2, 0
        dw      0, 0, 0, 030Ah
segtab: dw      CODE_AT >> 4, code_end, 0D50h, code_end
        dw      U32_AT >> 4, u32_end, 2D50h, u32_end
        dw      C16_AT >> 4, c16_end, 0D50h, c16_end
resnames:
        db      5, 'NEFIX'
        dw      0
        db      0
modref: dw      kernel_name - impnames
impnames:
        db      0
kernel_name:
        db      6, 'KERNEL'
gv_name:
        db      10, 'GETVERSION'
enttab: db      1, 2
        db      1
        dw      0
        db      1, 3
        db      1
        dw      0
        db      1, 1
        db      1
        dw      target
        db      0
enttab_end:
nonres: db      5, 'NEFIX'
        dw      0
        db      0
nonres_end:

        section code start=CODE_AT vstart=0
libmain:
        mov     ax, 1
        retf
        times   10h - ($ - $$) db 90h
target: retf
code_end:
        section codereloc follows=code align=1 vstart=0
        dw      0

        section u32 start=U32_AT vstart=0
