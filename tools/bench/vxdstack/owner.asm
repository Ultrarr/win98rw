; SPDX-License-Identifier: GPL-2.0-or-later
; OWNRVXD, and OWNRVXB with VO_SECOND: does a driver call find its own
; state again after Wait_Semaphore, and what remains when it faults?
; Codes: 1 creates an empty semaphore, 2 waits once, 3 posts one token,
; 5 posts two, 4 lets a VMM service write to a caller-supplied address.
; Code 2 input, 12 dwords: ID (1..3), OpenVxDHandle(gate), operation,
; target, eight data dwords. Operation 1 passes the target to
; _GetVxDName before the wait and 2 after it. Output, 16 dwords: ID,
; mismatch mask, input address, CR3, EFLAGS after the wait, EFLAGS
; before it, VM, 0, then the data in reverse order.
; See docs/cleanroom/dioc.md and docs/cleanroom/vxd-services.md.
        bits 32
        cpu 486
%ifdef VO_SECOND
%define OWNRVXD_DDB OWNRVXB_DDB
%define DEVICE_NAME 'OWNRVXB '
%define TAG 'b'
%else
%define DEVICE_NAME 'OWNRVXD '
%define TAG 'a'
%endif
%macro vmm 1
        int     20h
        dd      10000h + %1
%endmacro
%macro differs 1                        ; after CMP: note bit %1 in EAX
        je      %%same
        or      eax,%1
%%same:
%endmacro
M_REGS  equ 1                           ; EBX EDX ESI EDI EBP
M_ESP   equ 2
M_DF    equ 4
M_SEG   equ 8                           ; DS ES FS GS SS
M_CR3   equ 10h
M_VM    equ 20h
M_THREAD equ 40h
M_PARAM equ 80h                         ; the twelve DIOCParams dwords
M_INPUT equ 100h                        ; the caller's data, read again
M_STACK equ 200h                        ; words pushed below the locals

        section .text
        global OWNRVXD_DDB
OWNRVXD_DDB:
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
        je      .accept
        cmp     eax,1ch                 ; SYS_DYNAMIC_DEVICE_EXIT
        je      .unload
        cmp     eax,23h                 ; W32_DEVICEIOCONTROL
        jne     .accept
        mov     eax,[esi+0ch]
        test    eax,eax                 ; DIOC_OPEN
        jz      .accept
        cmp     eax,-1                  ; DIOC_CLOSEHANDLE
        je      .accept
        pushad
        cmp     eax,1
        je      .begin
        cmp     eax,4
        je      .name
        cmp     dword [sem],0
        je      .invalid
        cmp     eax,2
        je      .wait
        cmp     eax,3
        je      .post
        cmp     eax,5
        je      .post
        mov     eax,1                   ; ERROR_INVALID_FUNCTION
        jmp     .exit
.accept:
        xor     eax,eax
        ret

.begin:
        cmp     dword [sem],0
        jne     .invalid
        xor     ecx,ecx
        vmm     25h                     ; Create_Semaphore
        jc      .invalid
        mov     [sem],eax
        jmp     .ok

.name:
        cmp     dword [esi+14h],4
        jne     .invalid
        mov     eax,[esi+10h]
        push    dword [eax]
        call    name_at
        add     esp,4
        jmp     .ok

.post:
        pushfd
        cli
.token: push    eax
        mov     al,'P'
        call    mark
        mov     eax,[sem]
        vmm     131h                    ; Signal_Semaphore_No_Switch
        pop     eax
        sub     eax,2                   ; code 5 posts twice, 3 once
        cmp     eax,3
        je      .token
        popfd
.ok:    xor     eax,eax
        jmp     .exit
.invalid:
        mov     eax,87                  ; ERROR_INVALID_PARAMETER
.exit:
        mov     [esp+28],eax
        popad
        clc
        ret

LOCALS  equ 80
L_PARAM equ 0
L_VM    equ 4
L_THREAD equ 8
L_CR3   equ 12
L_IN    equ 16
L_SUM   equ 20
L_SEG   equ 24                          ; two dwords, SS in the next
L_SS    equ 32
L_FLAGS equ 36
L_MASK  equ 40
L_AFTER equ 44
L_DATA  equ 48                          ; copy of the eight input dwords
.wait:
        cmp     dword [esi+14h],48
        jne     .invalid
        cmp     dword [esi+1ch],64
        jb      .invalid
        mov     edi,[esi+10h]
        mov     eax,[edi]
        dec     eax
        cmp     eax,2
        ja      .invalid
        cmp     dword [edi+8],1
        jne     .arm
        push    dword [edi+12]          ; a fault before any wait
        call    name_at
        add     esp,4
        jmp     .ok
.arm:
        pushfd
        cli
        sub     esp,LOCALS
        mov     [esp+L_PARAM],esi
        mov     [esp+L_IN],edi
        push    esi
        lea     esi,[edi+16]
        lea     edi,[esp+4+L_DATA]
        mov     ecx,8
        cld
        rep     movsd
        pop     esi
        call    params_sum
        mov     [esp+L_SUM],eax
        mov     eax,cr3
        mov     [esp+L_CR3],eax
        mov     [esp+L_SEG],ds
        mov     [esp+L_SEG+2],es
        mov     [esp+L_SEG+4],fs
        mov     [esp+L_SEG+6],gs
        mov     dword [esp+L_SS],0
        mov     [esp+L_SS],ss
        vmm     1                       ; Get_Cur_VM_Handle
        mov     [esp+L_VM],ebx
        vmm     108h                    ; Get_Cur_Thread_Handle
        mov     [esp+L_THREAD],edi

        mov     edi,[esp+L_IN]
        mov     edx,[edi]
        mov     ecx,[edi+4]
        mov     [events+edx*4-4],ecx
        mov     esi,gate
        mov     eax,20
        vmm     3ch                     ; Set_Global_Time_Out
        test    esi,esi
        jnz     .armed
        add     esp,LOCALS
        popfd
        mov     eax,8
        jmp     .exit
.armed:
        inc     dword [timers]
        inc     dword [active]
        mov     al,'W'
        call    mark_id
        mov     edi,[esp+L_IN]
        mov     edi,[edi]
        call    deep                    ; the wait, one frame further down
        mov     [esp+L_MASK],eax
        mov     [esp+L_AFTER],ecx
        mov     [esp+L_FLAGS],edx

        ; Everything below is read again after the switch.
        vmm     1
        vmm     108h                    ; EDI, EBX hold the current pair
        mov     eax,[esp+L_MASK]
        cmp     ebx,[esp+L_VM]
        differs M_VM
        cmp     edi,[esp+L_THREAD]
        differs M_THREAD
        mov     ecx,cr3
        cmp     ecx,[esp+L_CR3]
        differs M_CR3
        push    gs
        push    fs
        push    es
        push    ds
        mov     cx,[esp+12]
        shl     ecx,16
        mov     cx,[esp+8]
        mov     dx,[esp+4]
        shl     edx,16
        mov     dx,[esp]
        add     esp,16
        cmp     edx,[esp+L_SEG]
        differs M_SEG
        cmp     ecx,[esp+L_SEG+4]
        differs M_SEG
        xor     ecx,ecx
        mov     cx,ss
        cmp     ecx,[esp+L_SS]
        differs M_SEG
        mov     [esp+L_MASK],eax
        mov     esi,[esp+L_PARAM]
        call    params_sum
        mov     ecx,eax
        mov     eax,[esp+L_MASK]
        cmp     ecx,[esp+L_SUM]
        differs M_PARAM
        ; Eight dwords at the original input address, in this process.
        lea     edi,[esp+L_DATA]
        mov     esi,[esp+L_IN]
        add     esi,16
        mov     ecx,8
        repe    cmpsd
        differs M_INPUT
        mov     [esp+L_MASK],eax

        mov     edi,[esp+L_IN]
        mov     edx,[edi]
        mov     al,'R'
        call    mark_id
        dec     dword [active]          ; nothing of ours is held from here
        cmp     dword [edi+8],2
        jne     .reply
        push    dword [edi+12]          ; a fault after the wait
        call    name_at
        add     esp,4
.reply:
        mov     esi,[esp+L_PARAM]
        mov     edx,[edi]
        mov     ebx,[esi+18h]           ; may have been freed by a peer
        mov     [ebx],edx
        mov     eax,[esp+L_MASK]
        mov     [ebx+4],eax
        mov     [ebx+8],edi
        mov     eax,[esp+L_CR3]
        mov     [ebx+12],eax
        mov     eax,[esp+L_AFTER]
        mov     [ebx+16],eax
        mov     eax,[esp+L_FLAGS]
        mov     [ebx+20],eax
        mov     eax,[esp+L_VM]
        mov     [ebx+24],eax
        mov     dword [ebx+28],0
        xor     ecx,ecx
.copy:  mov     eax,[esp+L_DATA+ecx*4]
        mov     edx,ecx
        neg     edx
        mov     [ebx+60+edx*4],eax
        inc     ecx
        cmp     ecx,8
        jb      .copy
        mov     ebx,[esi+20h]
        mov     dword [ebx],64
        add     esp,LOCALS
        popfd
        jmp     .ok

.unload:
        cmp     dword [active],0
        jne     .refuse
        cmp     dword [timers],0
        jne     .refuse
        pushad
        mov     eax,[sem]
        test    eax,eax
        jz      .free
        vmm     26h                     ; Destroy_Semaphore
        mov     dword [sem],0
.free:  popad
        clc
        ret
.refuse:
        stc
        ret

; EDI = ID. Returns the mask in EAX, EFLAGS after the wait in ECX and
; before it in EDX. Fills this frame and every register it may use
; with values that belong to this ID alone.
deep:
        mov     eax,edi
        shl     eax,24
        or      eax,5a0000h
        mov     ecx,8
.fill:  mov     al,cl
        push    eax
        loop    .fill
        mov     ebx,eax
        not     ebx
        lea     edx,[eax+1100h]
        lea     esi,[eax+2200h]
        lea     edi,[eax+3300h]
        pushfd
        push    ebp
        push    edi
        push    esi
        push    edx
        push    ebx
        push    esp                     ; its own address + 4
        mov     eax,[sem]
        mov     ecx,5                   ; BLOCK_SVC_INTS | BLOCK_ENABLE_INTS
        vmm     27h                     ; Wait_Semaphore
        pushfd
        cli
        pop     ecx
        xor     eax,eax
        cmp     ebx,[esp+4]
        differs M_REGS
        cmp     edx,[esp+8]
        differs M_REGS
        cmp     esi,[esp+12]
        differs M_REGS
        cmp     edi,[esp+16]
        differs M_REGS
        cmp     ebp,[esp+20]
        differs M_REGS
        lea     ebx,[esp+4]
        cmp     ebx,[esp]
        differs M_ESP
        mov     edx,[esp+24]
        mov     ebx,edx
        xor     ebx,ecx
        test    ebx,400h
        jz      .df
        or      eax,M_DF
        cld
.df:    lea     ebx,[esp+28]            ; the eight words: ...01 lowest
        mov     esi,[esp+4]
        not     esi
        push    ecx
        mov     ecx,8
.words: cmp     [ebx],esi
        differs M_STACK
        add     ebx,4
        inc     esi
        loop    .words
        pop     ecx
        add     esp,28+32
        ret

; ESI = DIOCParams. EAX = a sum that depends on each dword's place.
params_sum:
        push    ecx
        xor     eax,eax
        mov     ecx,12
.next:  rol     eax,3
        add     eax,[esi+ecx*4-4]
        loop    .next
        pop     ecx
        ret

; [ESP+4] = where VMM writes the name of this module and offset
name_at:
        push    dword [esp+4]
        push    control
        vmm     17eh                    ; _GetVxDName(address, buffer)
        add     esp,8
        ret

gate:
        pushad
        pushfd
        cli
        mov     al,'G'
        call    mark_id
        xor     eax,eax
        xchg    eax,[events+edx*4-4]
        int     20h
        dd      002a000eh               ; _VWIN32_SetWin32Event
        cli
        dec     dword [timers]
        popfd
        popad
        ret

; AL = event, on port 0E9h after the driver's letter. EDX = ID.
mark_id:
        call    mark
        push    eax
        lea     eax,[edx+'0']
        out     0e9h,al
        pop     eax
        ret
mark:
        push    eax
        mov     al,TAG
        out     0e9h,al
        pop     eax
        out     0e9h,al
        ret

        align 4
sem:    dd      0
events: times 3 dd 0
active: dd      0
timers: dd      0
