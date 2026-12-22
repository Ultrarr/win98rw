; SPDX-License-Identifier: GPL-2.0-or-later
; TAILVXD, any number of opens in several processes, all delete-on-close.
; 1 marks a controller (lab kernel only), 2 waits, 3 posts one token,
; 4 arms a post and returns. Three semaphores live from dynamic init to
; dynamic exit. See docs/cleanroom/dioc.md and vxd-services.md (3, 14, 15).
        bits 32
        cpu 486
%macro vmm 1
        int     20h
        dd      10000h + %1
%endmacro
SEMS    equ 3
IDS     equ 4

        section .text
        global TAILVXD_DDB
TAILVXD_DDB:
        dd      0
        dw      040ah, 0
        db      1, 0
        dw      0
        db      'TAILVXD '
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
        mov     ebp,esi
        cmp     eax,1
        je      .ok
        mov     esi,[ebp+10h]           ; input buffer
        test    esi,esi
        jz      .invalid
        cmp     eax,2
        je      .wait
        cmp     dword [ebp+14h],8       ; semaphore, delay
        jne     .invalid
        mov     edx,[esi]
        cmp     edx,SEMS
        jae     .invalid
        cmp     eax,3
        je      .post
        cmp     eax,4
        je      .arm
.invalid:
        mov     eax,87
        jmp     .exit

.close:
        mov     al,'C'
        out     0e9h,al
.accept:
        xor     eax,eax
        ret

.init:
        pushad
        mov     al,'I'
        out     0e9h,al
        xor     edi,edi
.create:
        xor     ecx,ecx
        vmm     25h                     ; Create_Semaphore
        jc      .init_failed
        mov     [sems+edi*4],eax
        inc     edi
        cmp     edi,SEMS
        jb      .create
        popad
        clc
        ret
.init_failed:
        popad
        stc
        ret

        ; Input: id (1..4), OpenVxDHandle(gate), semaphore, delay in ms
        ; until a timer posts to it (0: none).
.wait:
        cmp     dword [ebp+14h],16
        jne     .invalid
        mov     edi,[esi]
        lea     eax,[edi-1]
        cmp     eax,IDS
        jae     .invalid
        cmp     dword [esi+8],SEMS
        jae     .invalid
        push    esi                     ; the caller's buffer, read again below
        push    edi
        push    dword [esi+8]
        cli
        mov     eax,[esi+4]
        mov     [events+edi*4-4],eax
        mov     edx,edi
        mov     al,'W'
        call    mark
        mov     eax,[esi+12]
        mov     edx,[esi+8]
        test    eax,eax
        jz      .gate
        call    arm
.gate:
        mov     edx,edi
        mov     esi,gate
        mov     eax,20
        call    timer
        inc     dword [active]
        pop     edx
        mov     eax,[sems+edx*4]
        mov     ecx,5                   ; BLOCK_SVC_INTS | BLOCK_ENABLE_INTS
        vmm     27h                     ; Wait_Semaphore
        cli
        dec     dword [active]
        pop     edx
        pop     esi
        mov     al,'R'
        cmp     [esi],edx               ; still this call's own buffer?
        je      .returned
        mov     al,'?'
.returned:
        call    mark
        sti
        jmp     .ok

.post:
        mov     al,'P'
        call    mark
        mov     eax,[sems+edx*4]
        vmm     131h                    ; Signal_Semaphore_No_Switch
        jmp     .ok

.arm:
        mov     eax,[esi+4]
        call    arm
.ok:
        xor     eax,eax
.exit:
        mov     [esp+28],eax
        popad
        clc
        ret

.unload:
        mov     al,'U'                  ; request, even if refused
        out     0e9h,al
        mov     eax,[active]
        or      eax,[timers]
        jnz     .refuse
        pushad
        xor     edi,edi
.destroy:
        mov     eax,[sems+edi*4]
        vmm     26h                     ; Destroy_Semaphore
        inc     edi
        cmp     edi,SEMS
        jb      .destroy
        popad
        clc
        ret
.refuse:
        stc
        ret

; EAX = ms, EDX = semaphore: a global time-out posts to it
arm:
        mov     esi,expire
; EAX = ms, EDX = reference, ESI = callback
timer:
        inc     dword [timers]
        vmm     3ch                     ; Set_Global_Time_Out
        test    esi,esi
        jnz     .armed
        dec     dword [timers]
        mov     al,'!'                  ; the checker rejects this
        out     0e9h,al
.armed:
        ret

expire:
        pushad
        mov     al,'T'
        call    mark
        dec     dword [timers]
        mov     eax,[sems+edx*4]
        vmm     131h                    ; Signal_Semaphore_No_Switch
        popad
        ret

gate:
        pushad
        mov     al,'G'
        call    mark
        dec     dword [timers]
        xor     eax,eax
        xchg    eax,[events+edx*4-4]
        int     20h
        dd      002a000eh               ; _VWIN32_SetWin32Event
        popad
        ret

mark:
        out     0e9h,al
        lea     eax,[edx+'0']
        out     0e9h,al
        ret

        align 4
sems:   times SEMS dd 0
events: times IDS dd 0
active: dd      0
timers: dd      0
