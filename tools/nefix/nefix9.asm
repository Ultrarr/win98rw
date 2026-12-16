; NEFIX9.DLL: probe of NE relocation type 9 (no defined layout) as a Win16
; loader applies it, with type 3 and 5 controls. Slots are 8 bytes, prefilled.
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
s0:     db      0FFh,0FFh,0FFh,0FFh,0FFh,0FFh,5Ah,0A5h ; 9 import KERNEL.3
s1:     db      0FFh,0FFh,0FFh,0FFh,0FFh,0FFh,5Ah,0A5h ; 9 internal 1:0010
s2:     db      4,0,0,0,0FFh,0FFh,5Ah,0A5h              ; 9 additive import KERNEL.3
s3:     db      0FFh,0FFh,0FFh,0FFh,0FFh,0FFh,5Ah,0A5h ; 3 import KERNEL.3 control
s4:     db      0FFh,0FFh,0FFh,0FFh,0FFh,0FFh,5Ah,0A5h ; 9 import KERNEL.15
s5:     db      0FFh,0FFh,0FFh,0FFh,0FFh,0FFh,5Ah,0A5h ; 9 by name GETVERSION
s6:     db      12h,34h,56h,78h,9Ah,0BCh,5Ah,0A5h       ; 9 additive internal (init 3412)
s7:     db      0FFh,0FFh,0FFh,0FFh,0FFh,0FFh,5Ah,0A5h ; 5 import control
u32_end:
        section u32reloc follows=u32 align=1 vstart=0
        dw      8
        db      9, 1
        dw      s0, 1, 3
        db      9, 0
        dw      s1, 1, target
        db      9, 5
        dw      s2, 1, 3
        db      3, 1
        dw      s3, 1, 3
        db      9, 1
        dw      s4, 1, 15
        db      9, 2
        dw      s5, 1, gv_name - impnames
        db      9, 4
        dw      s6, 1, target
        db      5, 1
        dw      s7, 1, 3

        section c16 start=C16_AT vstart=0
t0:     db      0FFh,0FFh,0FFh,0FFh,0FFh,0FFh,5Ah,0A5h ; 9 import KERNEL.3, 16-bit seg
t1:     db      4,0,0,0,0FFh,0FFh,5Ah,0A5h              ; 9 additive import, 16-bit seg
c16_end:
        section c16reloc follows=c16 align=1 vstart=0
        dw      2
        db      9, 1
        dw      t0, 1, 3
        db      9, 5
        dw      t1, 1, 3
