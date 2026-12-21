; SPDX-License-Identifier: GPL-2.0-or-later
; G10c, disposable guest. See docs/cleanroom/dioc.md and
; vxd-services.md (3, 14, 15). No fallback: the host bounds each boot.
; Join all three threads, including any terminated one, before code 5.
        bits 32
        cpu 486
%macro vmm 1
        int     20h
        dd      10000h + %1
%endmacro

        section .text
        global BURSTVXD_DDB
BURSTVXD_DDB:
        dd      0
        dw      040ah, 0
        db      1, 0
        dw      0
        db      'BURSTVXD'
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
        je      .one
        cmp     eax,4
        je      .report
        cmp     eax,5
        je      .finish
        cmp     eax,6
        je      .three
        cmp     eax,7
        je      .schedule
        cmp     eax,8
        je      .two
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
        jmp     .ok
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
        mov     eax,20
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

.one:
        mov     ecx,1
        jmp     .direct
.two:
        mov     ecx,2
        jmp     .direct
.three:
        mov     ecx,3
.direct:
        pushfd
        cli
        cmp     dword [pending],0
        jne     .locked
        mov     eax,[posts]
        add     eax,ecx
        cmp     eax,3
        ja      .locked
        call    post
        popfd
        jmp     .ok

.schedule:
        pushfd
        cli
        cmp     dword [pending],0
        jne     .locked
        cmp     dword [posts],0
        jne     .locked
        cmp     dword [gates],3
        jne     .locked
        mov     eax,40
        xor     edx,edx
        mov     esi,noise_event
        vmm     3ch                     ; Set_Global_Time_Out
        test    esi,esi
        jz      .failed
        mov     dword [pending],1
        popfd
        jmp     .ok
.failed:
        popfd
        jmp     .nomem
.locked:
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
        cmp     dword [pending],0
        jne     .busy
        cmp     dword [joins],3
        jne     .busy
        cmp     dword [gates],3
        jne     .busy
        mov     eax,[returns]
        cmp     eax,[posts]
        jne     .busy
        cmp     eax,3
        je      .destroy
        ; Only caller 2 may have been terminated by the controller.
        cmp     eax,2
        jne     .busy
        cmp     dword [returned_order],13
        je      .destroy
        cmp     dword [returned_order],31
        jne     .busy
.destroy:
        mov     eax,[sem]
        vmm     26h                     ; Destroy_Semaphore
        mov     dword [sem],0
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

; The second callback cannot be due until 80 ms after the first ran.
; Keep cleanup blocked if scheduling fails. Noise must never post a token.
noise_event:
        pushad
        pushfd
        cli
        cmp     dword [pending],1
        jne     .end
        inc     dword [noise]
        mov     al,'N'
        out     0e9h,al
        mov     eax,80
        xor     edx,edx
        mov     esi,post_event
        vmm     3ch
        test    esi,esi
        jz      .end
        mov     dword [pending],2
.end:
        popfd
        popad
        ret

post_event:
        pushad
        pushfd
        cli
        cmp     dword [pending],2
        jne     .end
        cmp     dword [noise],1
        jne     .end
        cmp     dword [returns],0
        jne     .end
        inc     dword [timers]
        mov     al,'T'
        out     0e9h,al
        mov     ecx,3
        call    post
        mov     dword [pending],0
.end:
        popfd
        popad
        ret

; ECX requests, IF clear across the entire burst including the markers.
post:
        push    ecx
        inc     dword [posts]
        mov     al,'P'
        out     0e9h,al
        mov     eax,[sem]
        vmm     131h                    ; Signal_Semaphore_No_Switch
        pop     ecx
        loop    post
        ret

mark:
        out     0e9h,al
        lea     eax,[edx+'0']
        out     0e9h,al
        ret

        align 4
sem:            dd 0
pending:        dd 0                    ; 1 noise due, 2 post due
; Code 4 returns exactly seven DWORDs.
joins:          dd 0
gates:          dd 0
posts:          dd 0
returns:        dd 0
returned_order: dd 0
noise:          dd 0
timers:         dd 0
report_size equ $-joins
events:         times 3 dd 0
state_end:
