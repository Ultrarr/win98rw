; DIOCTEST.VXD - a dynamic VxD with the DeviceIoControl interface, for
; DIOCTEST.EXE (tests/dioctest.c, docs/cleanroom/dioc.md). It answers the
; W32_DEVICEIOCONTROL control message:
;   DIOC_OPEN (0)          counts the opens, says yes (EAX = 0)
;   DIOC_CLOSEHANDLE (-1)  counts the closes
;   1  copies the input to the output backwards, bytes returned = its size
;   2  returns the counters: inits, opens, closes, exits, then the VM
;      handle, hDevice and the DIOCParams' lpoOverlapped (7 dwords)
;   3  input: a ring-0 event handle (OpenVxDHandle); sets it with
;      _VWIN32_SetWin32Event and returns 4 dwords: its EAX, SHELL's and
;      VTD's versions, 1 if two VTD_Get_Real_Time reads did not go back
;   4  input: the same; resets it (_VWIN32_ResetWin32Event), returns EAX
;   5  the DirectDraw device (4Ah): Get_Version's EAX (0 with carry), then
;      the NTSTATUS of its service 1 (set the caching of a physical range)
;      for an uncached range and for one above 4 GB (3 dwords)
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

%macro VxDCall 2
        int     20h
        dd      (%1 << 16) | %2
%endmacro
SHELL_ID                equ 17h
VWIN32_ID               equ 2Ah
VTD_ID                  equ 05h
DDRAW_ID                equ 4Ah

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
        cmp     eax, 3
        je      .event
        cmp     eax, 4
        je      .reset
        cmp     eax, 5
        je      .ddraw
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
.event:
        mov     eax, 122
        cmp     dword [esi + DP_cbInBuffer], 4
        jb      .out
        cmp     dword [esi + DP_cbOutBuffer], 16
        jb      .out
        mov     edi, [esi + DP_lpvOutBuffer]
        VxDCall SHELL_ID, 0             ; SHELL_Get_Version
        mov     [edi + 4], eax
        VxDCall VTD_ID, 0               ; VTD_Get_Version
        mov     [edi + 8], eax
        push    esi
        VxDCall VTD_ID, 7               ; VTD_Get_Real_Time
        mov     ebx, eax
        mov     ecx, edx
        VxDCall VTD_ID, 7
        sub     eax, ebx
        sbb     edx, ecx                ; later - earlier >= 0
        setns   al
        movzx   eax, al
        mov     [edi + 12], eax
        pop     esi
        mov     ebx, [esi + DP_lpvInBuffer]
        mov     eax, [ebx]
        VxDCall VWIN32_ID, 0Eh          ; _VWIN32_SetWin32Event
        mov     [edi + 0], eax
        mov     ebx, [esi + DP_lpcbBytesReturned]
        mov     dword [ebx], 16
        xor     eax, eax
        jmp     .out
.reset:
        mov     eax, 122
        cmp     dword [esi + DP_cbInBuffer], 4
        jb      .out
        cmp     dword [esi + DP_cbOutBuffer], 4
        jb      .out
        mov     ebx, [esi + DP_lpvInBuffer]
        mov     eax, [ebx]
        VxDCall VWIN32_ID, 10h          ; _VWIN32_ResetWin32Event
        mov     edi, [esi + DP_lpvOutBuffer]
        mov     [edi], eax
        mov     ebx, [esi + DP_lpcbBytesReturned]
        mov     dword [ebx], 4
        xor     eax, eax
        jmp     .out
.ddraw:
        mov     eax, 122
        cmp     dword [esi + DP_cbOutBuffer], 12
        jb      .out
        mov     edi, [esi + DP_lpvOutBuffer]
        VxDCall DDRAW_ID, 0             ; Get_Version
        jnc     .ddv
        xor     eax, eax
.ddv:   mov     [edi + 0], eax
        push    esi
        push    dword 0                 ; MmNonCached
        push    dword 100000h           ; 1 MiB
        push    dword 0
        push    dword 0E0000000h        ; at 3.5 GiB
        VxDCall DDRAW_ID, 1
        add     esp, 16
        mov     [edi + 4], eax
        push    dword 2                 ; MmWriteCombined
        push    dword 100000h
        push    dword 1                 ; above 4 GiB
        push    dword 0
        VxDCall DDRAW_ID, 1
        add     esp, 16
        mov     [edi + 8], eax
        pop     esi
        mov     ebx, [esi + DP_lpcbBytesReturned]
        mov     dword [ebx], 12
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
