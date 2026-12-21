; SPDX-License-Identifier: GPL-2.0-or-later
; EXITVXD, one parent open and one child open, both delete-on-close.
; Child: 1 creates an empty semaphore, 2 waits once per ID (1..3).
; Parent: 3 posts one token per acknowledged wait. No fallback timer.
; Only dynamic exit destroys the semaphore. See docs/cleanroom/dioc.md
; and docs/cleanroom/vxd-services.md (3, 14, 15).
        bits 32
        cpu 486
%ifdef VD_SECOND
%define EXITVXD_DDB EXITVXB_DDB
%define DEVICE_NAME 'EXITVXB '
%else
%define DEVICE_NAME 'EXITVXD '
%endif
%macro vmm 1
        int     20h
        dd      10000h + %1
%endmacro

        section .text
        global EXITVXD_DDB
EXITVXD_DDB:
        dd      0
        dw      040ah, 0
        db      1, 0
        dw      0
        db      DEVICE_NAME
        dd      80000000h, control
        dd      0,0,0,0,0,0,0,0
        dd      'Prev',50h,'Rsv1','Rsv2'

control:
        cmp     eax,1bh                 ; SYS_DYNAMIC_DEVICE_INIT
        je      .init
        cmp     eax,1ch                 ; SYS_DYNAMIC_DEVICE_EXIT
        je      .unload
        cmp     eax,23h                 ; W32_DEVICEIOCONTROL
        jne     .accept
        mov     eax,[esi+0ch]
        test    eax,eax                 ; DIOC_OPEN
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
        cmp     eax,3
        je      .post
        mov     eax,1                   ; ERROR_INVALID_FUNCTION
        jmp     .exit
.init:
        mov     al,'I'
        out     0e9h,al
        jmp     .accept
.close:
        mov     al,'C'
        out     0e9h,al
.accept:
        xor     eax,eax
        ret

.begin:
        pushfd
        cli
        cmp     dword [sem],0
        jne     .busy
        xor     ecx,ecx
        vmm     25h                     ; Create_Semaphore
        jc      .nomem
        mov     [sem],eax
        jmp     .ok

.wait:
        ; Read the caller's buffer before masking interrupts. Never
        ; keep the buffer address for a callback in another process.
        cmp     dword [esi+14h],8
        jne     .invalid
        mov     eax,[esi+10h]
        test    eax,eax
        jz      .invalid
        mov     edi,[eax]
        cmp     edi,1
        jb      .invalid
        cmp     edi,3
        ja      .invalid
        mov     ecx,[eax+4]             ; OpenVxDHandle(gate)
        test    ecx,ecx
        jz      .invalid
        pushfd
        cli
        bts     dword [used],edi
        jc      .busy
        mov     [events+edi*4-4],ecx
        push    edi                     ; ID belongs to this call's stack
        mov     edx,edi
        mov     esi,gate
        mov     eax,20
        vmm     3ch                     ; Set_Global_Time_Out
        test    esi,esi
        jnz     .armed
        pop     edi
        mov     dword [events+edi*4-4],0
        btr     dword [used],edi
        jmp     .nomem
.armed:
        inc     dword [timers]
        inc     dword [active]
        mov     edx,[esp]
        mov     al,'W'
        call    mark
        mov     eax,[sem]
        mov     ecx,5                   ; BLOCK_SVC_INTS | BLOCK_ENABLE_INTS
        vmm     27h                     ; Wait_Semaphore
        cli
        pop     edx
        mov     al,'R'
        call    mark
        dec     dword [active]
        jmp     .ok

.post:
        pushfd
        cli
        mov     eax,[posts]
        cmp     eax,[gates]
        jae     .busy
        inc     dword [posts]
        mov     al,'P'
        out     0e9h,al
        mov     eax,[sem]
        vmm     131h                    ; Signal_Semaphore_No_Switch
.ok:
        popfd
        xor     eax,eax
        jmp     .exit
.busy:
        popfd
        mov     eax,170
        jmp     .exit
.nomem:
        popfd
        mov     eax,8
        jmp     .exit
.invalid:
        mov     eax,87
.exit:
        mov     [esp+28],eax
        popad
        clc
        ret

.unload:
        pushad
        pushfd
        cli
        mov     al,'U'                  ; request, even if refused
        out     0e9h,al
        cmp     dword [active],0
        jne     .refuse
        cmp     dword [timers],0
        jne     .refuse
        mov     eax,[sem]
        test    eax,eax
        jz      .done
        vmm     26h                     ; Destroy_Semaphore
        mov     dword [sem],0
.done:
        popfd
        popad
        clc
        ret
.refuse:
        popfd
        popad
        stc
        ret

gate:
        pushad
        pushfd
        cli
        mov     al,'G'
        call    mark
        inc     dword [gates]
        xor     eax,eax
        xchg    eax,[events+edx*4-4]
        int     20h
        dd      002a000eh               ; _VWIN32_SetWin32Event
        cli
        dec     dword [timers]
        popfd
        popad
        ret

mark:
        out     0e9h,al
        lea     eax,[edx+'0']
        out     0e9h,al
        ret

        align 4
sem:    dd      0
events: times 3 dd 0
used:   dd      0
active: dd      0
timers: dd      0
gates:  dd      0
posts:  dd      0
