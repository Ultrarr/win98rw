; SPDX-License-Identifier: GPL-2.0-or-later
; G10c. One controller, three distinct synchronous callers, one shared
; semaphore. See docs/cleanroom/dioc.md and vxd-services.md (3, 14, 15).
; Use one open handle per thread. Join callers and finish code 5 before
; closing the loader handle. No driver state is allocated per open.
        bits 32
        cpu 486
%macro vmm 1
        int     20h
        dd      10000h + %1
%endmacro

        section .text
        global QUEUEVXD_DDB
QUEUEVXD_DDB:
        dd      0
        dw      040ah, 0
        db      1, 0
        dw      0
        db      'QUEUEVXD'
        dd      80000000h, control
        dd      0,0,0,0,0,0,0,0
        dd      'Prev',50h,'Rsv1','Rsv2'

control:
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
        cmp     eax,2
        je      .wait
        cmp     eax,3
        je      .signal
        cmp     eax,4
        je      .report
        cmp     eax,5
        je      .finish
        mov     eax,1                   ; ERROR_INVALID_FUNCTION
        jmp     .exit

.begin:
        cmp     dword [sem],0
        jne     .busy
        mov     edi,joins
        xor     eax,eax
        mov     ecx,(state_end-joins)/4
        rep stosd
        xor     ecx,ecx
        vmm     25h                     ; Create_Semaphore, initially empty
        jc      .nomem
        mov     [sem],eax
        mov     eax,4000
        mov     esi,timeout
        xor     edx,edx
        vmm     3ch                     ; Set_Global_Time_Out
        test    esi,esi
        jz      .rollback
        mov     [timer],esi
        jmp     .ok
.rollback:
        mov     eax,[sem]
        mov     dword [sem],0
        vmm     26h                     ; Destroy_Semaphore
.nomem:
        mov     eax,8
        jmp     .exit

.wait:
        cmp     dword [esi+14h],8
        jne     .invalid
        mov     eax,[esi+10h]
        test    eax,eax
        jz      .invalid
        mov     edi,[eax]               ; caller id 1..3
        mov     ecx,[eax+4]             ; OpenVxDHandle(entered[id])
        test    ecx,ecx
        jz      .invalid
        cmp     edi,1
        jb      .invalid
        cmp     edi,3
        ja      .invalid
        cmp     dword [events+edi*4-4],0
        jne     .busy
        mov     [events+edi*4-4],ecx
        push    edi                     ; keep id private across both calls
        mov     edx,edi
        mov     eax,50
        mov     esi,gate
        vmm     3ch
        test    esi,esi
        jnz     .armed
        pop     edi
        mov     dword [events+edi*4-4],0
        jmp     .nomem
.armed:
        pushfd
        cli
        mov     edx,[esp+4]
        imul    eax,[joined_order],10
        add     eax,edx
        mov     [joined_order],eax
        inc     dword [joins]
        mov     al,'W'
        call    mark
        popfd
        mov     eax,[sem]
        mov     ecx,5                   ; BLOCK_SVC_INTS | BLOCK_ENABLE_INTS
        vmm     27h                     ; Wait_Semaphore
        pop     edx
        pushfd
        cli
        imul    eax,[returned_order],10
        add     eax,edx
        mov     [returned_order],eax
        inc     dword [returns]
        mov     al,'R'
        call    mark
        popfd
        jmp     .ok

.signal:
        ; Issue exactly one token and require its return before the next
        ; request. Serialize the reservation with the fallback callback.
        pushfd
        cli
        cmp     dword [timeouts],0
        jne     .late
        cmp     dword [gates],3
        jne     .early
        mov     eax,[signals]
        cmp     eax,3
        jae     .early
        cmp     eax,[returns]
        jne     .early
        inc     dword [signals]
        mov     al,'P'
        out     0e9h,al
        mov     eax,[sem]
        vmm     131h                    ; Signal_Semaphore_No_Switch
        popfd
        jmp     .ok
.late:
        popfd
        mov     eax,1460                ; ERROR_TIMEOUT
        jmp     .exit
.early:
        popfd
        jmp     .busy

.report:
        mov     eax,122                 ; ERROR_INSUFFICIENT_BUFFER
        cmp     dword [esi+1ch],report_size
        jb      .exit
        mov     edx,[esi+20h]
        mov     ebx,[esi+18h]
        test    edx,edx
        jz      .invalid
        test    ebx,ebx
        jz      .invalid
        ; Snapshot only resident data with interrupts masked. The user's
        ; output may be pageable. Reports are allowed with live waiters.
        sub     esp,report_size
        mov     edi,esp
        mov     esi,joins
        mov     ecx,report_size/4
        pushfd
        cli
        rep movsd
        popfd
        mov     esi,esp
        mov     edi,ebx
        mov     ecx,report_size/4
        rep movsd
        add     esp,report_size
        mov     dword [edx],report_size
        jmp     .ok

.finish:
        ; No pending gate callback or caller may outlive the round.
        mov     eax,[joins]
        cmp     eax,[returns]
        jne     .busy
        cmp     eax,[gates]
        jne     .busy
        xor     esi,esi
        xchg    esi,[timer]
        test    esi,esi
        jz      .destroy
        vmm     3eh                     ; Cancel_Time_Out
.destroy:
        mov     eax,[sem]
        mov     dword [sem],0
        vmm     26h
        jmp     .ok

.invalid:
        mov     eax,87
        jmp     .exit
.busy:
        mov     eax,170
        jmp     .exit
.ok:
        xor     eax,eax
.exit:
        mov     [esp+28],eax
        popad
        clc
        ret
.accept:
        xor     eax,eax
        ret

; Delayed acknowledgement lets the controller start callers in order
; without inferring driver entry from the order of thread creation.
gate:
        pushad
        pushfd
        cli
        inc     dword [gates]
        mov     al,'G'
        call    mark
        popfd
        mov     eax,[events+edx*4-4]
        int     20h
        dd      002a000eh               ; _VWIN32_SetWin32Event
        popad
        ret

; Even a kernel that cannot run the other callers during the first wait
; can finish. Unclaimed tokens remain available for those later waits.
timeout:
        pushad
        pushfd
        cli
        xor     eax,eax
        xchg    eax,[timer]
        test    eax,eax
        jz      .done
        mov     ecx,3
        sub     ecx,[signals]
        jz      .done
        inc     dword [timeouts]
        mov     al,'T'
        out     0e9h,al
.release:
        push    ecx
        mov     eax,[sem]
        vmm     131h
        pop     ecx
        loop    .release
.done:
        popfd
        popad
        ret

mark:
        out     0e9h,al
        lea     eax,[edx+'0']
        out     0e9h,al
        ret

        align 4
sem:            dd 0
timer:          dd 0
; Code 4 returns exactly seven DWORDs. Only code 3 contributes to signals.
joins:          dd 0
signals:        dd 0
returns:        dd 0
timeouts:       dd 0
joined_order:   dd 0
returned_order: dd 0
gates:          dd 0
report_size equ $-joins
events:         times 3 dd 0
state_end:
