; SPDX-License-Identifier: GPL-2.0-or-later
; G10c private 486 test, one controller and one handle shared by 40
; waiters. See docs/cleanroom/dioc.md and vxd-services.md (3, 14, 15).
; No fallback tokens. Keep the driver loaded on failure and let the
; host watchdog stop the disposable guest.
        bits 32
        cpu 486
N       equ 40
%macro vmm 1
        int     20h
        dd      10000h + %1
%endmacro

        section .text
        global SCALEVXD_DDB
SCALEVXD_DDB:
        dd      0
        dw      040ah, 0
        db      1, 0
        dw      0
        db      'SCALEVXD'
        dd      80000000h, control
        dd      0,0,0,0,0,0,0,0
        dd      'Prev',50h,'Rsv1','Rsv2'

control:
        cmp     eax,23h                 ; W32_DEVICEIOCONTROL
        jne     .accept
        mov     eax,[esi+0ch]
        test    eax,eax
        jz      .accept
        cmp     eax,-1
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
        je      .post
        cmp     eax,4
        je      .report
        cmp     eax,5
        je      .finish
        jmp     .invalid

.begin:
        cmp     dword [sem],0
        jne     .busy
        mov     edi,attempts
        mov     ecx,report_size/4
        xor     eax,eax
        rep stosd
        xor     ecx,ecx
        vmm     25h                     ; Create_Semaphore
        jc      .nomem
        mov     [sem],eax
        jmp     .ok

.wait:
        ; Count even malformed requests. The injected failure must never
        ; reach this point, set a gate or change the next expected id.
        inc     dword [attempts]
        cmp     dword [esi+14h],8
        jne     .invalid
        mov     eax,[esi+10h]
        test    eax,eax
        jz      .invalid
        mov     edx,[eax+4]             ; OpenVxDHandle(auto-reset event)
        test    edx,edx
        jz      .invalid
        mov     ecx,[joins]
        cmp     ecx,N
        jae     .busy
        cmp     ecx,[gates]
        jne     .busy
        inc     ecx
        cmp     ecx,[eax]               ; serialized entry, ids 1..40
        jne     .invalid
        push    ecx                     ; private id across the wait
        mov     eax,8
        mov     esi,gate
        vmm     3ch                     ; Set_Global_Time_Out
        test    esi,esi
        jnz     .armed
        pop     ecx
        jmp     .nomem
.armed:
        inc     dword [joins]
        mov     eax,[sem]
        mov     ecx,5                   ; BLOCK_SVC_INTS | BLOCK_ENABLE_INTS
        vmm     27h                     ; Wait_Semaphore
        pop     dword [last_id]
        inc     dword [returns]
        jmp     .ok

.post:
        cmp     dword [gates],N
        jne     .busy
        mov     eax,[signals]
        cmp     eax,N
        jae     .busy
        cmp     eax,[returns]           ; at most one outstanding token
        jne     .busy
        inc     dword [signals]
        mov     eax,[sem]
        vmm     131h                    ; Signal_Semaphore_No_Switch
        jmp     .ok

.report:
        ; Read only after a gate or a completed thread, before the next
        ; entry or post. No outstanding callback changes this snapshot.
        mov     eax,122
        cmp     dword [esi+1ch],report_size
        jb      .exit
        mov     edi,[esi+18h]
        mov     edx,[esi+20h]
        test    edi,edi
        jz      .invalid
        test    edx,edx
        jz      .invalid
        mov     esi,attempts
        mov     ecx,report_size/4
        rep movsd
        mov     dword [edx],report_size
        jmp     .ok

.finish:
        cmp     dword [joins],N
        jne     .busy
        cmp     dword [gates],N
        jne     .busy
        cmp     dword [signals],N
        jne     .busy
        cmp     dword [returns],N
        jne     .busy
        mov     eax,[sem]
        vmm     26h                     ; Destroy_Semaphore
        mov     dword [sem],0
        jmp     .ok
.nomem:
        mov     eax,8
        jmp     .exit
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

gate:
        pushad
        inc     dword [gates]
        mov     eax,edx
        int     20h
        dd      002a000eh               ; _VWIN32_SetWin32Event
        popad
        ret

        align 4
sem:       dd 0
attempts:  dd 0
joins:     dd 0
gates:     dd 0
signals:   dd 0
returns:   dd 0
last_id:   dd 0
report_size equ $-attempts
