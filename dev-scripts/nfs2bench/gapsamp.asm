; Optional NFS II SE benchmark timer for a single Windows 98 VM.
; VMM time-outs and W32_DEVICEIOCONTROL are documented in
; docs/cleanroom/vxd-services.md and docs/cleanroom/dioc.md.
; Keep only a timestamp and module category for each client sample.
; SPDX-License-Identifier: GPL-2.0-or-later

        bits 32
        section .text
        global GAPSAMP_DDB

%define NMOD 7
%define MAX_SAMPLES 1024
%define BLOCK (8 + MAX_SAMPLES * 8)

GAPSAMP_DDB:
        dd 0
        dw 040ah, 0
        db 1, 0
        dw 0
        db 'GAPSAMP '
        dd 80000000h, control
        times 8 dd 0
        dd 'Prev', 50h, 'Rsv1', 'Rsv2', 'Rsv3'

control:
        cmp eax, 1ch                 ; Sys_Dynamic_Device_Exit
        je stop
        cmp eax, 23h                 ; W32_DEVICEIOCONTROL
        jne ok
        mov eax, [esi + 0ch]
        cmp eax, -1
        je stop
        test eax, eax
        jz ok
        cmp eax, 1
        je start
        cmp eax, 2
        je collect
bad:    mov eax, 87
        clc
        ret
ok:     xor eax, eax
        ret

stop:
        pushad
        mov esi, [timer]
        test esi, esi
        jz .done
        int 20h
        dd 0001003eh                 ; Cancel_Time_Out
        mov dword [timer], 0
.done:  popad
        jmp ok

; Input is the benchmark's client CS followed by NMOD (base, size)
; pairs. The address ranges are used for numeric comparisons only.
start:
        cmp dword [timer], 0
        jne bad
        cmp dword [esi + 14h], 4 + NMOD * 8
        jne bad
        cmp dword [esi + 10h], 0
        je bad
        pushad
        cld
        mov eax, [esi + 4]
        mov [vm], eax
        mov esi, [esi + 10h]
        mov edi, client_cs
        mov ecx, 1 + NMOD * 2
        rep movsd
        mov dword [samples], 0
        mov dword [samples + 4], 0
        mov dword [active], samples
        call arm
        popad
        cmp dword [timer], 0
        je bad
        jmp ok

; The guest is uniprocessor. Switch buffers before copying so that
; a timer firing during the copy writes into the next interval.
collect:
        cmp dword [timer], 0
        je bad
        cmp dword [esi + 1ch], BLOCK
        jb bad
        cmp dword [esi + 18h], 0
        je bad
        cmp dword [esi + 20h], 0
        je bad
        pushad
        cld
        mov eax, samples
        cmp [active], eax
        jne .swap
        add eax, BLOCK
.swap:  mov dword [eax], 0
        mov dword [eax + 4], 0
        xchg [active], eax
        mov edi, [esi + 18h]
        mov edx, [esi + 20h]
        mov esi, eax
        mov ecx, [esi]
        lea ecx, [ecx * 2 + 2]
        lea eax, [ecx * 4]
        mov [edx], eax
        rep movsd
        popad
        jmp ok

; VMM provides EBX = VM handle and EBP = client register frame.
; Bin 0 covers other VMs, segmented callers and unknown modules.
sample:
        pushad
        mov edi, [active]
        mov ecx, [edi]
        cmp ecx, MAX_SAMPLES
        jae .full
        inc dword [edi]
        lea edi, [edi + ecx * 8 + 8]
        rdtsc
        mov [edi], eax
        xor ecx, ecx
        cmp ebx, [vm]
        jne .save
        test ebp, ebp
        jz .save
        test dword [ebp + 2ch], 20000h    ; Client_EFlags, VM
        jnz .save
        mov ax, [ebp + 28h]               ; Client_CS
        cmp ax, [client_cs]
        jne .save
        mov edx, [ebp + 24h]              ; Client_EIP
.find:  mov eax, edx
        sub eax, [ranges + ecx * 8]
        cmp eax, [ranges + ecx * 8 + 4]
        jb .found
        inc ecx
        cmp ecx, NMOD
        jb .find
        xor ecx, ecx
        jmp .save
.found: inc ecx
.save:  mov [edi + 4], ecx
        jmp .next
.full:  inc dword [edi + 4]
.next:  call arm
        popad
        ret

arm:
        mov eax, 2                   ; requested ms, limited by guest tick
        xor edx, edx
        mov esi, sample
        int 20h
        dd 0001003ch                 ; Set_Global_Time_Out (VM + client frame)
        mov [timer], esi
        ret

        section .bss
        alignb 4
timer:  resd 1
vm:     resd 1
active: resd 1
client_cs: resd 1
ranges: resd NMOD * 2
samples: resb 2 * BLOCK
