; Shared helpers for the DOS test programs.
; SPDX-License-Identifier: GPL-2.0-or-later

; parse /T into [testmode]
parse_args:
        mov     si, 81h
        movzx   cx, byte [80h]
.arg:   jcxz    .done
        lodsb
        dec     cx
        cmp     al, '/'
        jne     .arg
        jcxz    .done
        lodsb
        dec     cx
        or      al, 20h
        cmp     al, 't'
        jne     .arg
        mov     byte [testmode], 1
        jmp     .arg
.done:  ret

; AL = exit code. In test mode a failure powers QEMU off (isa-debug-exit).
finish:
        cmp     byte [testmode], 0
        je      .dos
        test    al, al
        jz      .dos
        out     0F4h, al
.dos:   mov     ah, 4Ch
        int     21h

; DS:SI = zero-terminated string -> DOS stdout (+ port 0E9h in test mode)
print:
        push    ax
        push    dx
.n:     lodsb
        test    al, al
        jz      .e
        cmp     byte [testmode], 0
        je      .nd
        out     0E9h, al
.nd:    mov     dl, al
        mov     ah, 2
        int     21h
        jmp     .n
.e:     pop     dx
        pop     ax
        ret

; fail with message SI and code AL
fail:
        call    print
        jmp     finish

testmode db 0
