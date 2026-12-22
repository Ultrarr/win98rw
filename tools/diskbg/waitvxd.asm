; SPDX-License-Identifier: GPL-2.0-or-later
; G10a. A single caller waits, a timer or another thread supplies one
; token. Never unload with an armed event. See docs/cleanroom/dioc.md
; and docs/cleanroom/vxd-services.md sections 3, 14 and 15.
        bits 32
        cpu 486
%macro vmm 1
        int 20h
        dd 10000h + %1
%endmacro
        section .text
        global WAITVXD_DDB
WAITVXD_DDB:
        dd 0
        dw 040ah, 0
        db 1, 0
        dw 0
        db 'WAITVXD '
        dd 80000000h, control
        dd 0,0,0,0,0,0,0,0
        dd 'Prev',50h,'Rsv1','Rsv2'
control:
        cmp eax,23h                     ; W32_DEVICEIOCONTROL
        jne .ok
        mov eax,[esi+0ch]
        test eax,eax
        jz .ok
        cmp eax,-1
        je .ok
        cmp eax,4
        je .report
        cmp eax,3
        je .signal
        cmp eax,1
        je .wait
        cmp eax,2
        je .wait
        mov eax,1
        clc
        ret
.report:
        mov eax,122                     ; ERROR_INSUFFICIENT_BUFFER
        cmp dword [esi+1ch],report_size
        jb .exit
        pushad
        mov edi,[esi+18h]
        mov edx,[esi+20h]
        mov dword [edx],report_size
        mov esi,source
        mov ecx,report_size/4
        cld
        rep movsd
        popad
        jmp .ok
.wait:
        cmp eax,2
        jne .create
        mov eax,87                      ; ERROR_INVALID_PARAMETER
        cmp dword [esi+14h],4
        jne .exit
.create:
        pushad
        xor eax,eax
        mov [source],eax
        mov [signals],eax
        mov [returns],eax
        mov [gates],eax
        mov [peers],eax
        xor ecx,ecx
        vmm 25h                         ; Create_Semaphore
        jc .bad
        mov [sem],eax
        mov dword [armed],1
        mov eax,100
        cmp dword [esi+0ch],1
        je .arm
        ; Do not let the peer race ahead of this DeviceIoControl.
        mov edx,[esi+10h]
        mov edx,[edx]                   ; ring-0 event handle
        mov eax,50
        mov esi,gate
        vmm 3ch
        test esi,esi
        jz .destroy
        mov [gate_timer],esi
        mov eax,500                     ; bound a missing peer signal
.arm:
        mov esi,timeout
        xor edx,edx
        vmm 3ch                         ; Set_Global_Time_Out
        test esi,esi
        jz .destroy
        mov [timer],esi
        mov al,'W'
        out 0e9h,al
        mov eax,[sem]
        mov ecx,5
        vmm 27h                         ; Wait_Semaphore
        inc dword [returns]
        mov al,'R'
        out 0e9h,al
        call cleanup
        popad
.ok:
        xor eax,eax
.exit:
        clc
        ret
.destroy:
        call cleanup
.bad:
        popad
        mov eax,8
        clc
        ret
.signal:
        pushad
        inc dword [peers]
        mov al,'P'
        out 0e9h,al
        call signal
        popad
        jmp .ok
gate:
        pushad
        mov dword [gate_timer],0
        inc dword [gates]
        mov al,'G'
        out 0e9h,al
        mov eax,edx
        int 20h
        dd 002a000eh                    ; _VWIN32_SetWin32Event
        popad
        ret
timeout:
        pushad
        mov dword [timer],0
        mov al,'T'
        call signal
        popad
        ret
signal:
        xor edx,edx
        xchg edx,[armed]
        test edx,edx
        jz .return
        movzx eax,al
        mov [source],eax
        inc dword [signals]
        cmp al,'T'
        jne .send
        out 0e9h,al
.send:
        mov eax,[sem]
        vmm 131h                        ; Signal_Semaphore_No_Switch
.return:
        ret
cleanup:
        mov dword [armed],0
        xor esi,esi
        xchg esi,[gate_timer]
        test esi,esi
        jz .fallback
        vmm 3eh                         ; Cancel_Time_Out
.fallback:
        xor esi,esi
        xchg esi,[timer]
        test esi,esi
        jz .destroy
        vmm 3eh
.destroy:
        mov eax,[sem]
        mov dword [sem],0
        vmm 26h
        ret
        align 4
armed:      dd 0
sem:        dd 0
timer:      dd 0
gate_timer: dd 0
source:     dd 0
signals:    dd 0
returns:    dd 0
gates:      dd 0
peers:      dd 0
report_size equ $-source
