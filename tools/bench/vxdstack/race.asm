; SPDX-License-Identifier: GPL-2.0-or-later
; RACEVXD, disposable guest only. Posts that arrive before a wait and
; while the caller is being queued, waits nested three deep, and
; interrupts that have nothing to do with the wait.
; See docs/cleanroom/dioc.md and vxd-services.md (3, 8, 14, 15).
; COM1 (IRQ 4) posts to the caller's semaphore, COM2 (IRQ 3) only to a
; second one. Both UARTs must be idle. There is no fallback post: the
; host bounds each boot.
;
; Codes: 1 begin, returns the semaphore handle. 2 wait. 3 post. 4 report.
; 5 finish. 6 sixteen COM2 interrupts inside the call. 7 leaves one COM2
; and 8 one COM1 interrupt pending on return to the caller. 9 nested
; waits. 10 the same with a post from the deepest callback.
; Code 2 input: caller ID (1..2), operation.
;  0 wait only                    1 post in this call, then wait
;  2 COM1 pending, IF clear       3 a scheduled global event posts
;  4 COM2 pending, IF clear       5 COM1 raised with IF set
;  6 nested waits first           7, 8 as 0, the lab kernel raises COM1
;                                      before or after it links the caller
        bits 32
        cpu 486
%macro vmm 1
        int     20h
        dd      10000h + %1
%endmacro
%macro pic 1
        int     20h
        dd      30000h + %1
%endmacro
%macro mark 1
        push    eax
        mov     al,%1
        call    out_mark
        pop     eax
%endmacro
; One UART: port, handler, MCR to restore, VPICD handle, armed
U_PORT  equ 0
U_MCR   equ 4
U_IRQ   equ 8
U_ARMED equ 12
U_DESC  equ 16

        section .text
        global RACEVXD_DDB
RACEVXD_DDB:
        dd      0
        dw      040ah, 0
        db      1, 0
        dw      0
        db      'RACEVXD '
        dd      80000000h, control
        dd      0,0,0,0,0,0,0,0
        dd      'Prev',50h,'Rsv1','Rsv2'

control:
        cmp     eax,1ch                 ; SYS_DYNAMIC_DEVICE_EXIT
        je      .unload
        cmp     eax,23h                 ; W32_DEVICEIOCONTROL
        jne     .accept
        mov     eax,[esi+0ch]
        test    eax,eax                 ; open
        jz      .accept
        cmp     eax,-1                  ; close
        je      .accept
        pushad
        cld
        cmp     eax,1
        je      .begin
        cmp     dword [sem],0
        je      .invalid
        cmp     eax,10
        ja      .invalid
        jmp     [.table+eax*4-8]
.table: dd      .wait, .post, .report, .finish, .strays, .stray, .poster, .nest, .nest_post
.accept:
        xor     eax,eax
        ret
.unload:                                ; refuse with a live session
        cmp     dword [sem],0
        je      .accept
        stc
        ret

.begin:
        cmp     dword [sem],0
        jne     .busy
        cmp     dword [esi+1ch],4
        jb      .invalid
        mov     edi,state
        xor     eax,eax
        mov     ecx,(state_end-state)/4
        rep     stosd
        mov     edi,sems
.create:
        xor     ecx,ecx
        vmm     25h                     ; Create_Semaphore, initially empty
        jc      .undo
        stosd
        cmp     edi,sems_end
        jb      .create
        mov     ebp,com1
        call    acquire
        jc      .undo
        mov     ebp,com2
        call    acquire
        jnc     .begun
        mov     ebp,com1
        call    release
.undo:  call    destroy
        mov     eax,50                  ; ERROR_NOT_SUPPORTED
        jmp     .exit
.begun:
        mov     edi,[esi+18h]
        mov     eax,[sem]
        mov     [edi],eax
        mov     edi,[esi+20h]
        mov     dword [edi],4
        jmp     .ok

.wait:
        cmp     dword [esi+14h],8
        jne     .invalid
        mov     edi,[esi+10h]
        mov     edx,[edi]
        mov     edi,[edi+4]
        lea     eax,[edx-1]
        cmp     eax,1
        ja      .invalid
        cmp     edi,8
        ja      .invalid
        push    edx                     ; private to this caller
        pushfd
        cli
        cmp     edi,6
        jne     .entered
        call    nest
        cli
        mov     edx,[esp+4]
.entered:
        inc     dword [joins]
        mark    'W'
        call    id_mark
        jmp     [.ops+edi*4]
.ops:   dd      .block, .op_post, .op_com1, .op_event, .op_com2, .op_open, .block, .op_arm, .op_arm
.op_post:
        call    post
        jmp     .block
.op_com1:
        mov     ebp,com1
        call    raise
        jmp     .block
.op_event:
        mov     esi,post_event
        vmm     0eh                     ; Schedule_Global_Event
        jmp     .block
.op_com2:
        mov     ebp,com2
        call    raise
        jmp     .block
.op_open:
        mov     ebp,com1
        call    raise
        sti
        jmp     .block
.op_arm:
        mov     dword [com1+U_ARMED],1
.block:
        mov     eax,[sem]
        mov     ecx,5                   ; BLOCK_SVC_INTS | BLOCK_ENABLE_INTS
        vmm     27h                     ; Wait_Semaphore
        cli
        popfd
        pop     edx
        pushfd
        cli
        imul    eax,[order],10
        add     eax,edx
        mov     [order],eax
        inc     dword [returns]
        mark    'R'
        call    id_mark
        popfd
        jmp     .ok

.post:
        pushfd
        cli
        call    post
        popfd
        jmp     .ok

.report:
        cmp     dword [esi+1ch],report_size
        jb      .invalid
        mov     edi,[esi+18h]
        mov     edx,[esi+20h]
        mov     esi,state
        mov     ecx,report_size/4
        rep     movsd                   ; sampled while the callers are quiet
        mov     dword [edx],report_size
        jmp     .ok

.strays:
        mov     ebp,com2
        mov     edi,16
.stray_next:
        pushfd
        cli
        call    raise
        sti
        mov     ecx,1000000
.stray_poll:
        cmp     dword [ebp+U_ARMED],0
        je      .stray_seen
        loop    .stray_poll
.stray_seen:
        popfd
        cmp     dword [ebp+U_ARMED],0
        jne     .busy
        dec     edi
        jnz     .stray_next
        jmp     .ok
.stray:
        mov     ebp,com2
        jmp     .leave
.poster:
        mov     ebp,com1
.leave:
        pushfd                          ; IF is clear here on win98rw, set on SE
        cli
        call    raise
        popfd
        jmp     .ok

.nest_post:
        mov     dword [deep_post],1
.nest:
        pushfd
        cli
        call    nest
        popfd
        jmp     .ok

.finish:
        ; Every caller has returned and every post was used. The second
        ; semaphore holds one token per COM2 interrupt: take them all.
        mov     eax,[joins]
        cmp     eax,[returns]
        jne     .busy
        cmp     eax,[posts]
        jne     .busy
        mov     edi,[strays]
.take:  test    edi,edi
        jz      .taken
        mov     eax,[other]
        mov     ecx,5
        vmm     27h
        dec     edi
        jmp     .take
.taken: pushfd
        cli
        mov     ebp,com1
        call    release
        mov     ebp,com2
        call    release
        call    destroy
        popfd
.ok:    xor     eax,eax
.exit:  mov     [esp+28],eax
        popad
        clc
        ret
.invalid:
        mov     eax,87
        jmp     .exit
.busy:  mov     eax,170
        jmp     .exit

destroy:
        mov     edi,sems
.next:  xor     eax,eax
        xchg    eax,[edi]
        test    eax,eax
        jz      .none
        vmm     26h                     ; Destroy_Semaphore
.none:  add     edi,4
        cmp     edi,sems_end
        jb      .next
        ret

; IF clear. Preserves all but EAX, ECX and flags.
post:
        inc     dword [posts]
        mark    'P'
        mov     eax,[sem]
        vmm     131h                    ; Signal_Semaphore_No_Switch
        ret

post_event:
        pushad
        pushfd
        cli
        mark    'E'
        call    post
        popfd
        popad
        ret

; Three waits, each inside the event callback of the one before. The
; last callback posts to the outermost first, so its token is there long
; before that wait can return. EDI, EDX and EBP survive.
nest:
        push    edi
        push    edx
        push    ebp
        mov     dword [level],0
        call    nest_level
        pop     ebp
        pop     edx
        pop     edi
        ret
nest_level:
        mov     edi,[level]
        inc     dword [level]
        mark    'N'
        lea     edx,[edi+1]
        call    id_mark
        push    edi
        mov     esi,nest_event
        vmm     0eh                     ; Schedule_Global_Event
        mov     eax,[nested+edi*4]
        mov     ecx,5
        vmm     27h
        cli
        pop     edi
        mark    'n'
        lea     edx,[edi+1]
        call    id_mark
        ret
nest_event:
        pushad
        pushfd
        cli
        cmp     dword [level],3
        jae     .deepest
        call    nest_level
        jmp     .done
.deepest:
        mark    'D'
        mov     ebp,com2
        call    raise                   ; pending when the waits look again
        xor     eax,eax
        xchg    eax,[deep_post]
        test    eax,eax
        jz      .release
        call    post
.release:
        xor     edi,edi
.next:  mov     eax,[nested+edi*4]
        vmm     131h
        inc     edi
        cmp     edi,3
        jb      .next
.done:  popfd
        popad
        ret

; EBP = UART. IF clear. The transmitter is empty, so enabling its
; interrupt requests one at once. The PIC holds it until IF is set.
raise:
        mov     dword [ebp+U_ARMED],1
        push    eax
        push    edx
        mov     edx,[ebp+U_PORT]
        inc     edx
        mov     al,2
        out     dx,al
        pop     edx
        pop     eax
        ret

com1_int:
        pushad
        mov     ebp,com1
        call    acknowledge
        jc      .eoi
        mark    'H'
        call    post
.eoi:   mov     eax,[com1+U_IRQ]
        pic     4                       ; Phys_EOI
        popad
        clc
        ret
com2_int:
        pushad
        mov     ebp,com2
        call    acknowledge
        jc      .eoi
        inc     dword [strays]
        mov     eax,[other]
        vmm     131h
.eoi:   mov     eax,[com2+U_IRQ]
        pic     4
        popad
        clc
        ret
; Carry set unless this is the request that raise made.
acknowledge:
        mov     edx,[ebp+U_PORT]
        add     edx,2
        in      al,dx                   ; IIR
        and     al,0fh
        cmp     al,2
        jne     .no
        dec     edx
        xor     al,al
        out     dx,al                   ; IER = 0
        xor     eax,eax
        xchg    eax,[ebp+U_ARMED]
        cmp     eax,1
        jne     .no
        clc
        ret
.no:    stc
        ret

; EBP = UART. Take only an idle, masked line, as LIFEVXD does.
acquire:
        pushad
        pushfd
        cli
        movzx   eax,word [ebp+U_DESC]
        pic     0bh                     ; Get_IRQ_Complete_Status
        jc      .no
        cmp     cl,14h                  ; masked physically and in the VM
        jne     .no
        mov     edx,[ebp+U_PORT]
        inc     edx
        in      al,dx                   ; IER
        test    al,al
        jnz     .no
        add     edx,2
        in      al,dx                   ; LCR, DLAB
        test    al,80h
        jnz     .no
        add     edx,2
        in      al,dx                   ; LSR
        cmp     al,60h
        jne     .no
        dec     edx
        in      al,dx                   ; MCR
        test    al,10h
        jnz     .no
        mov     [ebp+U_MCR],al
        lea     edi,[ebp+U_DESC]
        pic     1                       ; Virtualize_IRQ
        jc      .no
        mov     [ebp+U_IRQ],eax
        pic     9                       ; Physically_Unmask
        mov     edx,[ebp+U_PORT]
        add     edx,4
        mov     al,[ebp+U_MCR]
        or      al,8                    ; OUT2 drives the interrupt line
        out     dx,al
        popfd
        popad
        clc
        ret
.no:    popfd
        popad
        stc
        ret
release:
        pushad
        mov     eax,[ebp+U_IRQ]
        pic     8                       ; Physically_Mask
        mov     edx,[ebp+U_PORT]
        inc     edx
        xor     al,al
        out     dx,al
        add     edx,3
        mov     al,[ebp+U_MCR]
        out     dx,al
        mov     eax,[ebp+U_IRQ]
        pic     11h                     ; Force_Default_Behavior
        popad
        ret

id_mark:
        push    eax
        lea     eax,[edx+'0']
        call    out_mark
        pop     eax
        ret
out_mark:
        out     0e9h,al
        ret

        align 4
com1:   dd      3f8h, 0, 0, 0
        dw      4, 0
        dd      com1_int, 0,0,0,0, 500, 0
com2:   dd      2f8h, 0, 0, 0
        dw      3, 0
        dd      com2_int, 0,0,0,0, 500, 0
sems:
sem:    dd      0                       ; what the callers wait for
other:  dd      0                       ; what COM2 signals
nested: times 3 dd 0
sems_end:
; Code 4 returns these five dwords.
state:
joins:  dd      0
posts:  dd      0
returns: dd     0
order:  dd      0
strays: dd      0
report_size equ $-state
level:  dd      0
deep_post: dd   0
state_end:
