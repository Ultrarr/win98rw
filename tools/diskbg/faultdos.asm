; SPDX-License-Identifier: GPL-2.0-or-later
; H02b. The DOS side of FAULTCHK, on D: of scripts/diskfault.sh: INT 21h
; AH=68h after a failed FLUSH CACHE and a failed write, and a volume lock
; (440Dh/084Ah) while a change cannot be written.
    org 0x100
    cpu 486

%macro expect 2                     ; 1 if CF must be set, the name
    setc al
    mov si, %%n
    mov ah, %1
    call report
    jmp short %%on
%%n db %2, 0
%%on:
%endmacro

    mov ah, 0x3C
    xor cx, cx
    mov dx, name
    int 0x21
    jc near broken
    mov [file], ax

    mov dx, cmd1
    call fault
    call write
    call commit
    expect 1, 'commit, failed drive flush'
    call commit
    expect 0, 'commit again'

    mov dx, cmd2
    call fault
    call write
    call commit
    expect 1, 'commit, failed transfer'
    call commit
    expect 0, 'commit again'

    mov dx, cmd3
    call fault
    call write
    mov ah, 0x3E
    mov bx, [file]
    int 0x21
    call lock_d
    expect 1, 'lock, failed transfer'
    call lock_d
    expect 0, 'lock again'
    mov ax, 0x440D
    mov bx, 4
    mov cx, 0x086A
    int 0x21
    expect 0, 'unlock'

    mov si, pass
    cmp byte [bad], 0
    je finish
broken:
    mov si, failed
finish:
    call say
    mov ax, 0x4C00
    int 0x21

lock_d:
    mov ax, 0x440D
    mov bx, 0x0104                  ; level 1, D:
    mov cx, 0x084A
    xor dx, dx
    int 0x21
    ret

write:
    mov ah, 0x40
    mov bx, [file]
    mov cx, 1000
    mov dx, 0x100
    int 0x21
    ret

commit:
    mov ah, 0x68
    mov bx, [file]
    int 0x21
    ret

; the command sector at dx into FAULT.CMD, then half a second
fault:
    push dx
    mov ah, 0x3C
    xor cx, cx
    mov dx, cmdname
    int 0x21
    mov bx, ax
    pop dx
    mov ah, 0x40
    mov cx, 512
    int 0x21
    mov ah, 0x68
    int 0x21
    mov ah, 0x3E
    int 0x21
    xor ax, ax
    mov es, ax
    mov bx, [es:0x46C]
.wait:
    mov ax, [es:0x46C]
    sub ax, bx
    cmp ax, 10
    jb .wait
    push cs
    pop es
    ret

; al: CF, ah: CF wanted, si: the name
report:
    push ax
    push si
    mov si, head
    call say
    pop si
    call say
    pop ax
    mov si, ok
    cmp al, ah
    je say
    mov byte [bad], 1
    mov si, wrong
say:
    lodsb
    test al, al
    jz .end
    out 0xE9, al
    jmp say
.end:
    ret

head db 'FAULTDOS ', 0
ok db ' ok', 13, 10, 0
wrong db ' WRONG', 13, 10, 0
pass db 'FAULTDOS PASS', 13, 10, 0
failed db 'FAULTDOS FAIL', 13, 10, 0
name db 'D:\DOS.DAT', 0
cmdname db 'D:\FAULT.CMD', 0
bad db 0
file dw 0
cmd1 db 'W98FAULT 101 flush 1', 0
    times 512 - ($ - cmd1) db 0
cmd2 db 'W98FAULT 102 write 1', 0
    times 512 - ($ - cmd2) db 0
cmd3 db 'W98FAULT 103 write 1', 0
    times 512 - ($ - cmd3) db 0
