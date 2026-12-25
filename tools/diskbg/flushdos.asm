; SPDX-License-Identifier: GPL-2.0-or-later
; The DOS side of "FLUSHGAP dos": four times 256 KiB written and committed
; (INT 21h AH=68h), then 20 times 512 bytes and a commit, then 1 MiB and
; a disk reset (AH=0Dh), on the current drive. A file FGDn.MRK tells FLUSHGAP that part n is over and that the
; next one begins half a second later. FGDOS.DAT stays for the check after a
; restart: the byte at i is low(i) * 7 + low(i >> 8) of each 32 KiB.
; With "dirs" after the name ("FLUSHGAP dirs"): two directories searched
; (AH=4Eh, 4Fh), then eight files of two others opened, with the same marks.
    org 0x100
    cpu 486

    cmp byte [0x82], 'd'
    je dirs
    mov ax, cs                      ; the buffer's segment, past the program
    add ax, 0x1000
    mov es, ax
    xor di, di
    cld
fill:
    mov ax, di
    mov cl, 7
    mul cl                          ; AL * 7
    mov dx, di
    add al, dh
    stosb
    cmp di, 0x8000
    jb fill

    call mark
    mov dx, big
    call create
    mov bp, 4
.part:
    mov si, 8
.write:
    mov cx, 0x8000
    call write
    dec si
    jnz .write
    call commit
    dec bp
    jnz .part
    call close

    call mark
    mov dx, small
    call create
    mov bp, 20
.again:
    mov cx, 512
    call write
    call commit
    dec bp
    jnz .again
    call close

    call mark
    mov dx, reset
    call create
    mov bp, 32
.more:
    mov cx, 0x8000
    call write
    dec bp
    jnz .more
    mov ah, 0x0D
    int 0x21
    call close

    call mark
    mov ax, 0x4C00
    int 0x21

dirs:
    call mark
    mov dx, tree
    call search
    inc byte [tree + 2]
    mov dx, tree
    call search
    call mark
    mov bp, 8
.open:
    mov ax, 0x3D00
    mov dx, first
    int 0x21
    jc failed
    mov bx, ax
    call close
    xor byte [first + 2], 'A' ^ 'B' ; the other directory
    add byte [first + 11], 1        ; and another file
    dec bp
    jnz .open
    call mark
    mov ax, 0x4C00
    int 0x21

search:                             ; DS:DX, at least 48 files
    xor si, si
    mov ah, 0x4E
    mov cx, 0x37
.next:
    int 0x21
    jc .over
    inc si
    mov ah, 0x4F
    jmp .next
.over:
    cmp si, 48
    jb failed
    ret

failed:
    mov ax, 0x4C01
    int 0x21

create:
    mov ah, 0x3C
    xor cx, cx
    int 0x21
    jc failed
    mov bx, ax
    ret

write:                              ; CX bytes
    push ds
    push es
    pop ds
    xor dx, dx
    mov ah, 0x40
    int 0x21
    pop ds
    jc failed
    cmp ax, cx
    jne failed
    ret

commit:
    mov ah, 0x68
    int 0x21
    jc failed
    ret

close:
    mov ah, 0x3E
    int 0x21
    jc failed
    ret

mark:                               ; FGDn.MRK, then ten ticks
    mov dx, name
    call create
    call close
    inc byte [name + 3]
    push es
    xor ax, ax
    mov es, ax
    mov bx, [es:0x46C]
.wait:
    mov ax, 0x1680                  ; the others run
    int 0x2F
    mov ax, [es:0x46C]
    sub ax, bx
    cmp ax, 10
    jb .wait
    pop es
    ret

name db 'FGD0.MRK', 0
big db 'FGDOS.DAT', 0
small db 'FGDOSS.DAT', 0
reset db 'FGDOSR.DAT', 0
tree db '\T8\*.*', 0
first db '\TA\AFIL0040.TXT', 0
