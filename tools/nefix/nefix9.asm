; NEFIX9.DLL: probe of NE relocation type 9 (no defined layout) as a Win16
; loader applies it, with type 3 and 5 controls. Slots are 8 bytes, prefilled.
%include "layout.inc"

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
