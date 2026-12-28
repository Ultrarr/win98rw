; NEFIX.DLL: probe of NE relocation types 11 and 13 (16:32 pointer, 32-bit
; offset) as a Win16 loader applies them. Slots are 8 bytes, prefilled.
%include "layout.inc"

s0:     db      0FFh,0FFh,0FFh,0FFh,0FFh,0FFh,5Ah,0A5h ; 11 import KERNEL.3
s1:     db      0FFh,0FFh,0FFh,0FFh,0FFh,0FFh,5Ah,0A5h ; 11 internal 1:0010
s2:     db      0FFh,0FFh,0FFh,0FFh,0FFh,0FFh,5Ah,0A5h ; 13 import KERNEL.3
s3:     db      0FFh,0FFh,0FFh,0FFh,0FFh,0FFh,5Ah,0A5h ; 3 import KERNEL.3
s4:     db      4,0,0,0,0FFh,0FFh,5Ah,0A5h              ; 11 additive import KERNEL.3
s5:     db      0FFh,0FFh,0FFh,0FFh,0FFh,0FFh,5Ah,0A5h ; 11 import KERNEL.GETVERSION by name
s6:     db      0FFh,0FFh,0FFh,0FFh,0FFh,0FFh,5Ah,0A5h ; 13 internal 1:0010
s7:     db      0FFh,0FFh,0FFh,0FFh,0FFh,0FFh,5Ah,0A5h ; 11 import KERNEL.15 GlobalAlloc
u32_end:
        section u32reloc follows=u32 align=1 vstart=0
        dw      8
        db      11, 1
        dw      s0, 1, 3
        db      11, 0
        dw      s1, 1, target
        db      13, 1
        dw      s2, 1, 3
        db      3, 1
        dw      s3, 1, 3
        db      11, 5
        dw      s4, 1, 3
        db      11, 2
        dw      s5, 1, gv_name - impnames
        db      13, 0
        dw      s6, 1, target
        db      11, 1
        dw      s7, 1, 15

        section c16 start=C16_AT vstart=0
t0:     db      0FFh,0FFh,0FFh,0FFh,0FFh,0FFh,5Ah,0A5h ; 11 import KERNEL.3, 16-bit seg
t1:     db      0FFh,0FFh,0FFh,0FFh,0FFh,0FFh,5Ah,0A5h ; 13 import KERNEL.3, 16-bit seg
c16_end:
        section c16reloc follows=c16 align=1 vstart=0
        dw      2
        db      11, 1
        dw      t0, 1, 3
        db      13, 1
        dw      t1, 1, 3
