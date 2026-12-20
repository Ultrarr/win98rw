; SPDX-License-Identifier: GPL-2.0-or-later
; LIFEVXD, isolated 486 guest only. See docs/cleanroom/dioc.md,
; vxd-services.md sections 3, 8, 10, 14 and 15, kernel/com.c and
; kernel/vpicd.c. One open handle, one wait, at most one signal.
; The IRQ probes require otherwise unused QEMU COM1 and COM2 UARTs.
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
        mov     al,%1
        out     0e9h,al
%endmacro
        section .text
        global LIFEVXD_DDB
LIFEVXD_DDB:
        dd      0
        dw      040ah, 0
        db      1, 0
        dw      0
        db      'LIFEVXD '
        dd      80000000h, control
        dd      0,0,0,0,0,0,0,0
        dd      'Prev',50h,'Rsv1','Rsv2'

control:
%ifdef LIFE_RESIDENCY
        cmp     eax,1bh                 ; SYS_DYNAMIC_DEVICE_INIT
        jne     .other
        mark    'I'
        jmp     .accept
.other:
%endif
        cmp     eax,1ch                 ; SYS_DYNAMIC_DEVICE_EXIT
        je      .unload
        cmp     eax,23h                 ; W32_DEVICEIOCONTROL
        jne     .accept
        mov     eax,[esi+0ch]
        test    eax,eax
        jz      .accept
        cmp     eax,-1
        je      .close
        pushad
        cmp     eax,1
        je      .begin
        cmp     dword [sem],0
        je      .invalid
        cmp     eax,2
        je      .wait
        cmp     eax,5
        je      .finish
        cmp     byte [waiting],1
        jne     .busy
        cmp     byte [gated],1
        jne     .busy
        cmp     byte [sent],0
        jne     .busy
        cmp     dword [timer],0
        jne     .busy
%ifdef LIFE_CROSS
        cmp     eax,9
        je      .nest
%endif
        cmp     eax,3
        je      .signal
        cmp     eax,6
        je      .com1
        cmp     eax,7
        je      .com2
        cmp     eax,8
        je      .delay
        jmp     .invalid
.close:
        mark    'C'
.accept:
        xor     eax,eax
        ret
.unload:
        pushad
        mark    'U'
        ; A close may race the wait. Never agree to unload live code.
        call    cleanup
        popad
        ret

.begin:
%ifdef LIFE_RESIDENCY
        ; Count new sessions in this image, even across a refused exit.
        inc     byte [sessions]
        mov     al,[sessions]
        add     al,'0'
        out     0e9h,al
%endif
        ; A refused unload can leave a completed round resident.
        call    cleanup
        jc      .busy
        xor     ecx,ecx
        vmm     25h                     ; Create_Semaphore
        jc      .nomem
        mov     [sem],eax
        mov     byte [gated],0
        mov     byte [sent],0
        jmp     .ok

.wait:
        cmp     byte [waiting],0
        jne     .busy
        cmp     byte [gated],0
        jne     .busy
        cmp     dword [esi+14h],8
        jne     .invalid
        mov     eax,[esi+10h]
        test    eax,eax
        jz      .invalid
        cmp     dword [eax],1
        jne     .invalid
        mov     edx,[eax+4]             ; OpenVxDHandle(entered)
        test    edx,edx
        jz      .invalid
        mov     eax,20
        mov     esi,gate
        vmm     3ch                     ; Set_Global_Time_Out
        test    esi,esi
        jz      .nomem
        mov     byte [waiting],1
        mark    'W'
        mov     eax,[sem]
        mov     ecx,5                   ; BLOCK_SVC_INTS | BLOCK_ENABLE_INTS
        vmm     27h                     ; Wait_Semaphore
        mark    'R'
        mov     byte [waiting],0
        jmp     .ok

%ifdef LIFE_CROSS
.nest:
        ; Call_Global_Event can re-enter the driver before returning.
        xor     ecx,ecx
        vmm     25h
        jc      .nomem
        mov     [inner_sem],eax
        mov     byte [visits],0
        mov     [outer_sp],esp
        mov     esi,nested_event
        mov     edx,58455654h
        mark    'N'
        vmm     10h
        ; If the event was deferred, let the inner wait run it. The
        ; first handle's waiter must stay parked throughout this call.
        mov     eax,[inner_sem]
        mov     ecx,5
        vmm     27h
        mov     eax,[inner_sem]
        vmm     26h
        cmp     esp,[outer_sp]
        jne     .invalid
        cmp     byte [visits],1
        jne     .invalid
        mark    'n'
        jmp     .ok
%endif
.signal:
        pushfd                          ; 28h can return with IF set
        mov     byte [sent],1
        mark    'B'
        mov     eax,[sem]
        vmm     28h                     ; Signal_Semaphore
        mark    'A'
        popfd
        jmp     .ok
.delay:
        pushfd
        cli
        xor     edx,edx
        mov     esi,delayed
        mov     eax,400
        vmm     3ch
        mov     [timer],esi
        popfd
        test    esi,esi
        jz      .nomem
        jmp     .ok

.com1:
        mov     word [port],3f8h
        mov     word [irqdesc],4
        jmp     .probe
.com2:
        mov     word [port],2f8h
        mov     word [irqdesc],3
.probe:
        pushfd
        cli
        call    try_irq
        popfd
        jmp     .exit
.finish:
        call    cleanup
        jc      .busy
.ok:
        xor     eax,eax
.exit:
        mov     [esp+28],eax
        popad
        clc
        ret
.invalid:
        mov     eax,87
        jmp     .exit
.nomem:
        mov     eax,8
        jmp     .exit
.busy:
        mov     eax,170
        jmp     .exit

%ifdef LIFE_CROSS
nested_event:
        pushad
        mark    'V'
        cmp     edx,58455654h
        jne     .bad
        mov     edi,esp
        mov     esi,ebx
        vmm     1                       ; Get_Cur_VM_Handle
        cmp     edi,esp
        jne     .bad
        cmp     esi,ebx
        jne     .bad
        inc     byte [visits]
        mark    'v'
        mov     eax,[inner_sem]
        vmm     131h
        popad
        ret
.bad:
        mark    '?'
        popad
        ret
        align   4
outer_sp: dd    0
inner_sem: dd   0
visits: db      0
%endif
gate:
        pushad
        mov     byte [gated],1
        mark    'G'
        mov     eax,edx
        int     20h
        dd      002a000eh               ; _VWIN32_SetWin32Event
        popad
        ret

delayed:
        pushad
        mov     byte [sent],1
        mark    'T'
        mov     eax,[sem]
        vmm     131h                    ; Signal_Semaphore_No_Switch
        mov     dword [timer],0
        popad
        ret

; Refuse an already virtualized, unmasked, active or pending line. Only
; use a transmitting-idle UART with DLAB clear and all IRQ sources off.
; Leave the baud rate, FIFO, receiver and transmit data alone.
try_irq:
        movzx   eax,word [irqdesc]
        pic     0bh                     ; Get_IRQ_Complete_Status
        jc      .skip
        cmp     cl,14h                  ; masked physically and in the VM
        jne     .skip
        mov     dx,[port]
        add     dx,3
        in      al,dx                   ; LCR
        test    al,80h
        jnz     .skip
        sub     dx,2
        in      al,dx                   ; IER
        test    al,al
        jnz     .skip
        add     dx,3
        in      al,dx                   ; MCR
        test    al,10h                  ; loopback
        jnz     .skip
        mov     [mcr],al
        inc     dx
        in      al,dx                   ; LSR
        cmp     al,60h
        jne     .skip
        mov     edi,irqdesc             ; exclusive, no sharing
        pic     1                       ; Virtualize_IRQ
        jc      .skip
        mov     [irqh],eax
        pic     9                       ; Physically_Unmask
        mov     dx,[port]
        add     dx,4
        mov     al,[mcr]
        or      al,8                    ; OUT2 enables the IRQ pin
        out     dx,al
        sub     dx,3
        mov     byte [armed],1
        mov     al,2                    ; THRE, transmitter already empty
        out     dx,al
        mov     ecx,65536
        sti
.poll:
        cmp     byte [sent],0
        jne     .done
        loop    .poll
.done:
        cli
        cmp     byte [sent],1
        je      .ok
        call    release_irq
.skip:
        mov     eax,50                  ; ERROR_NOT_SUPPORTED, use code 3
        ret
.ok:
        xor     eax,eax
        ret

; VPICD delivers the hardware callback with IF clear. Only a real THRE
; request can post. Quiesce the UART before the physical EOI.
hwint:
        pushad
        mov     dx,[port]
        add     dx,2
        in      al,dx                   ; IIR, acknowledges THRE
        and     al,0fh
        cmp     al,2
        jne     .eoi
        dec     dx
        xor     al,al
        out     dx,al                   ; restore IER = 0
        xchg    al,[armed]
        test    al,al
        jz      .eoi
        mov     byte [sent],1
        mark    'H'
        mov     eax,[sem]
        vmm     131h
.eoi:
        mov     eax,[irqh]
        pic     4                       ; Phys_EOI
        popad
        clc
        ret

release_irq:
        mov     eax,[irqh]
        test    eax,eax
        jz      .ok
        mov     byte [armed],0
        pic     8                       ; Physically_Mask
        mov     dx,[port]
        inc     dx
        xor     al,al
        out     dx,al                   ; IER was zero before acquisition
        add     dx,3
        mov     al,[mcr]
        out     dx,al
        mov     eax,[irqh]
        pic     11h                     ; Force_Default_Behavior
        jc      .failed
        mov     dword [irqh],0
.ok:
        clc
.failed:
        ret

cleanup:
        pushfd
        cli
        cmp     byte [waiting],0        ; also protects the gate callback
        jne     .busy
        cmp     dword [timer],0
        jne     .busy
        call    release_irq
        jc      .busy
        mov     eax,[sem]
        test    eax,eax
        jz      .done
        vmm     26h                     ; Destroy_Semaphore
        mov     dword [sem],0
.done:
        popfd
        clc
        ret
.busy:
        popfd
        stc
        ret

        align 4
irqdesc: dw     0,0
         dd     hwint,0,0,0,0,500,0
sem:     dd     0
irqh:    dd     0
timer:   dd     0
port:    dw     0
mcr:     db     0
armed:   db     0
gated:   db     0
waiting: db     0
sent:    db     0
%ifdef LIFE_RESIDENCY
sessions: db    0
%endif
