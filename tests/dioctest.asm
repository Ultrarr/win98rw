; DIOCTEST.VXD - a dynamic VxD with the DeviceIoControl interface, for
; DIOCTEST.EXE (tests/dioctest.c, docs/cleanroom/dioc.md). It answers the
; W32_DEVICEIOCONTROL control message:
;   DIOC_OPEN (0)          counts the opens, says yes (EAX = 0)
;   DIOC_CLOSEHANDLE (-1)  counts the closes
;   1  copies the input to the output backwards, bytes returned = its size
;   2  returns the counters: inits, opens, closes, exits, then the VM
;      handle, hDevice and the DIOCParams' lpoOverlapped (7 dwords)
;   else EAX = 1 (ERROR_INVALID_FUNCTION)
; The counters live in the VxD, so they start again at every load.
; Built with NASM -f elf32 and tools/mkvxd.py --dynamic.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        bits    32

SYS_DYNAMIC_DEVICE_INIT equ 1Bh
SYS_DYNAMIC_DEVICE_EXIT equ 1Ch
W32_DEVICEIOCONTROL     equ 23h

; DIOCParams (byte offsets)
DP_VMHandle             equ 04h
DP_dwIoControlCode      equ 0Ch
DP_lpvInBuffer          equ 10h
DP_cbInBuffer           equ 14h
DP_lpvOutBuffer         equ 18h
DP_cbOutBuffer          equ 1Ch
DP_lpcbBytesReturned    equ 20h
DP_lpoOverlapped        equ 24h
DP_hDevice              equ 28h

        section .text
        global  DIOCTEST_DDB
DIOCTEST_DDB:
        dd      0                       ; DDB_Next
        dw      040Ah                   ; DDB_SDK_Version
        dw      0                       ; DDB_Req_Device_Number: none
        db      1, 0                    ; version 1.0
        dw      0                       ; DDB_Flags
        db      'DIOCTEST'              ; DDB_Name
        dd      80000000h               ; DDB_Init_Order
        dd      control                 ; DDB_Control_Proc
        dd      0, 0                    ; V86 and PM API
        dd      0, 0                    ; API CS:IPs
        dd      0                       ; DDB_Reference_Data
        dd      0, 0, 0                 ; no services
        dd      'Prev'
        dd      50h                     ; DDB_Size
        dd      'Rsv1', 'Rsv2', 'Rsv3'

; EAX = message, ESI = DIOCParams for W32_DEVICEIOCONTROL
control:
        cmp     eax, W32_DEVICEIOCONTROL
        je      dioc
        cmp     eax, SYS_DYNAMIC_DEVICE_INIT
        jne     .exit
        inc     dword [counts + 0]
        clc
        ret
.exit:
        cmp     eax, SYS_DYNAMIC_DEVICE_EXIT
        jne     .other
        inc     dword [counts + 12]
.other:
        clc
        ret

dioc:
        push    ebx
        push    ecx
        push    edx
        push    edi
        mov     eax, [esi + DP_dwIoControlCode]
        cmp     eax, 0
        je      .open
        cmp     eax, -1
        je      .close
        cmp     eax, 1
        je      .reverse
        cmp     eax, 2
        je      .counters
        mov     eax, 1                  ; ERROR_INVALID_FUNCTION
        jmp     .out
.open:
        inc     dword [counts + 4]
        xor     eax, eax
        jmp     .out
.close:
        inc     dword [counts + 8]
        xor     eax, eax
        jmp     .out
.reverse:
        mov     ecx, [esi + DP_cbInBuffer]
        mov     eax, 122                ; ERROR_INSUFFICIENT_BUFFER
        cmp     ecx, [esi + DP_cbOutBuffer]
        ja      .out
        mov     ebx, [esi + DP_lpvInBuffer]
        mov     edi, [esi + DP_lpvOutBuffer]
        add     edi, ecx
        mov     edx, ecx
.rloop:
        jecxz   .rdone
        mov     al, [ebx]
        dec     edi
        mov     [edi], al
        inc     ebx
        dec     ecx
        jmp     .rloop
.rdone:
        mov     ebx, [esi + DP_lpcbBytesReturned]
        mov     [ebx], edx
        xor     eax, eax
        jmp     .out
.counters:
        mov     eax, 122
        cmp     dword [esi + DP_cbOutBuffer], 28
        jb      .out
        mov     edi, [esi + DP_lpvOutBuffer]
        mov     eax, [counts + 0]
        mov     [edi + 0], eax
        mov     eax, [counts + 4]
        mov     [edi + 4], eax
        mov     eax, [counts + 8]
        mov     [edi + 8], eax
        mov     eax, [counts + 12]
        mov     [edi + 12], eax
        mov     eax, [esi + DP_VMHandle]
        mov     [edi + 16], eax
        mov     eax, [esi + DP_hDevice]
        mov     [edi + 20], eax
        mov     eax, [esi + DP_lpoOverlapped]
        mov     [edi + 24], eax
        mov     ebx, [esi + DP_lpcbBytesReturned]
        mov     dword [ebx], 28
        xor     eax, eax
.out:
        pop     edi
        pop     edx
        pop     ecx
        pop     ebx
        clc
        ret

        section .data
counts: dd      0, 0, 0, 0
