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
;   5  the DirectDraw device (4Ah): Get_Version's EAX and carry, then
;      the NTSTATUS of its service 1 (set the caching of a physical range)
;      for an uncached range and for one above 4 GB, the processor's
;      physical write-combining capability, and the argument bytes left
;      on the stack after service 1 (0: the service pops its 16 bytes,
;      as Windows 98 SE's DDRAW.VXD does) (6 dwords)
;   6  VMM and VMD services display VxDs use (12 dwords): VMD version,
;      mouse owner = system VM (1), VMD_Get_Mouse_Data's AX, memory
;      context (1), _GetVxDName of this code (1), this VxD in
;      VMM_GetVxDLocationList (1), Get_VM_Flat_Sel reads what flat
;      addressing reads (1), the system VM cannot be suspended or closed
;      (1), Simulate_IO reads port 21h as IN does (1), Unhook_V86_Int_Chain
;      (1), VTD_Delay waits (1), Call_When_VM_Returns' callback ran once
;      with CF clear when the reflected INT returned (1)
;   7  services sound VxDs link to (6 dwords): Open_Boot_Log's EAX (0),
;      a Write_Boot_Log line went through and Close_Boot_Log (1),
;      SHELL_Message (MB_YESNO, with a callback) left CF clear (1) and
;      gave a handle (1), then how many callbacks have run so far and
;      the answer of the last one when its EDX was our reference data
;      (else -1); VKD_Define_Hot_Key and VKD_Local_Disable/Enable_Hot_Key
;      add a seventh dword: 1 when Define left CF clear
;   8  the DirectSound device (357Eh), as a sound VxD with a DirectSound
;      HAL uses it (6 dwords): Get_Version's EAX, the HRESULTs of
;      DSOUND_RegisterDeviceDriver for a stand-in driver object, 1 when
;      ESP is back where it was after the C calls, the HRESULT for a null
;      object, then DSOUND_DeregisterDeviceDriver for our object, twice
;   10 a page of this VxD's (_PageAllocate PG_SYS) and a flat ring-3 data
;      selector from _Allocate_LDT_Selector, as ATI's Radeon mini-VDD
;      gives its ATI2CQAG.DLL (2 dwords: the page's linear address, the
;      selector); after that the page may be a DeviceIoControl buffer
;   11 wait for a global time-out to signal a semaphore, return the
;      number of signals since this load (one dword)
;   13 one call of the DirectDraw device's service 1 and the variable
;      MTRRs after it. Input: address, length, type and 0 (4 dwords; 1 in
;      the last asks NTKERN's service 10 instead), or nothing for the
;      MTRRs alone. Output (20 dwords): the NTSTATUS, the
;      argument bytes left on the stack (-1: the device has no such
;      service, as DDRAW on Windows 98 SE without MTRRs), MTRRCAP and MTRRdefType (0 on a
;      processor without MTRRs), then the low dwords of eight base and
;      mask pairs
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
NTKERN_ID               equ 4Bh
VMD_ID                  equ 0Ch
V86MMGR_ID              equ 06h
VMM_ID                  equ 01h
VKD_ID                  equ 0Dh
DSOUND_ID               equ 357Eh
VXDLDR_ID               equ 27h
VPICD_ID                equ 3
TESTVEC                 equ 0F1h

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
        cmp     dword [fpage], 0        ; code 10's page and selector
        je      .other
        VxDCall VMM_ID, 3
        push    0
        push    dword [fsel]
        push    ebx
        VxDCall VMM_ID, 79h             ; _Free_LDT_Selector
        add     esp, 12
        push    0
        push    dword [fhand]
        VxDCall VMM_ID, 55h             ; _PageFree
        add     esp, 8
        mov     dword [fpage], 0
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
        cmp     eax, 6
        je      vmmsvc
        cmp     eax, 7
        je      sndsvc
        cmp     eax, 8
        je      dssvc
        cmp     eax, 9
        je      picsvc
        cmp     eax, 10
        je      flatsvc
        cmp     eax, 11
        je      waitsvc
        cmp     eax, 12
        je      .regs
        cmp     eax, 13
        je      wcsvc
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
.regs:                                  ; the registers at entry: DDB, code, handle
        mov     eax, 122                ; ERROR_INSUFFICIENT_BUFFER, the count untouched
        cmp     dword [esi + DP_cbOutBuffer], 12
        jb      .out
        mov     edi, [esi + DP_lpvOutBuffer]
        mov     eax, [esp + 12]
        sub     eax, DIOCTEST_DDB
        mov     [edi], eax
        mov     eax, [esp + 8]
        mov     [edi + 4], eax
        mov     eax, [esp + 4]
        mov     [edi + 8], eax
        mov     ebx, [esi + DP_lpcbBytesReturned]
        mov     dword [ebx], 12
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
        cmp     dword [esi + DP_cbOutBuffer], 24
        jb      .out
        mov     edi, [esi + DP_lpvOutBuffer]
        VxDCall DDRAW_ID, 0             ; Get_Version
        mov     [edi], eax
        sbb     eax, eax
        neg     eax
        mov     [edi + 4], eax
        push    esi
        mov     dword [edi + 8], -1     ; no service 1 (SE without MTRRs)
        mov     dword [edi + 12], -1
        mov     dword [edi + 20], 0
        mov     eax, DDRAW_ID
        call    services
        cmp     eax, 1
        jbe     .ddcap
        ; ESP is kept aside around each call, so the result holds both
        ; when the service pops its arguments and when the caller must
        mov     [ddesp], esp
        push    dword 0                 ; MmNonCached
        push    dword 100000h           ; 1 MiB
        push    dword 0
        push    dword 0E0000000h        ; at 3.5 GiB
        VxDCall DDRAW_ID, 1
        mov     ecx, [ddesp]
        sub     ecx, esp                ; argument bytes still on the stack
        mov     esp, [ddesp]
        mov     [edi + 8], eax
        mov     [edi + 20], ecx
        push    dword 2                 ; MmWriteCombined
        push    dword 100000h
        push    dword 1                 ; above 4 GiB
        push    dword 0
        VxDCall DDRAW_ID, 1
        mov     esp, [ddesp]
        mov     [edi + 12], eax
.ddcap: ; Independently determine whether a variable WC range is possible.
        mov     dword [edi + 16], 0
        call    mtrrcap
        test    eax, 400h               ; WC type
        jz      .dddone
        test    al, al                  ; variable ranges
        setnz   byte [edi + 16]
.dddone:
        pop     esi
        mov     ebx, [esi + DP_lpcbBytesReturned]
        mov     dword [ebx], 24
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

; EAX = MTRRCAP, 0 on a processor without MTRRs; EBX, ECX, EDX change
mtrrcap:
        pushfd
        pop     eax
        mov     ecx, eax
        xor     eax, 1 << 21            ; can the ID flag change on this 486?
        push    eax
        popfd
        pushfd
        pop     eax
        push    ecx
        popfd
        xor     eax, ecx
        test    eax, 1 << 21
        jz      .none
        xor     eax, eax
        cpuid
        test    eax, eax
        jz      .none
        mov     eax, 1
        cpuid
        test    edx, 1 << 12            ; MTRR
        jz      .none
        mov     ecx, 0FEh               ; MTRRCAP
        rdmsr
        ret
.none:  xor     eax, eax
        ret

; EAX = how many services device EAX has, 0 without the device
services:
        push    ecx
        push    edi
        xor     edi, edi
        VxDCall VMM_ID, 146h            ; Get_DDB: ECX = the DDB or 0
        xor     eax, eax
        jecxz   .no
        mov     eax, [ecx + 34h]        ; DDB_Service_Table_Size
.no:    pop     edi
        pop     ecx
        ret

; code 13 (ESI = DIOCParams; ends at dioc.out)
wcsvc:
        mov     eax, 122
        cmp     dword [esi + DP_cbOutBuffer], 80
        jb      dioc.out
        push    esi
        mov     edi, [esi + DP_lpvOutBuffer]
        xor     eax, eax
        mov     ecx, 20
        push    edi
        rep stosd
        pop     edi
        cmp     dword [esi + DP_cbInBuffer], 16
        jb      .mtrrs
        dec     dword [edi + 4]
        mov     ebx, [esi + DP_lpvInBuffer]
        cmp     dword [ebx + 12], 0
        jne     .ntkern
        mov     eax, DDRAW_ID
        call    services
        cmp     eax, 1
        jbe     .mtrrs
        mov     [ddesp], esp
        push    dword [ebx + 8]         ; the type
        push    dword [ebx + 4]         ; the length
        push    dword 0
        push    dword [ebx + 0]         ; the address
        VxDCall DDRAW_ID, 1
        jmp     .called
.ntkern:
        mov     eax, NTKERN_ID
        call    services
        cmp     eax, 10
        jbe     .mtrrs
        mov     [ddesp], esp
        push    dword [ebx + 8]
        push    dword [ebx + 4]
        push    dword 0
        push    dword [ebx + 0]
        VxDCall NTKERN_ID, 10           ; _NtKernSetPhysicalCacheTypeRange
.called:
        mov     ecx, [ddesp]
        sub     ecx, esp
        mov     esp, [ddesp]
        mov     [edi + 0], eax
        mov     [edi + 4], ecx
.mtrrs: call    mtrrcap
        mov     [edi + 8], eax
        test    eax, eax
        jz      .done
        movzx   ebx, al                 ; the variable ranges, at most 8
        cmp     ebx, 8
        jbe     .def
        mov     ebx, 8
.def:   mov     ecx, 2FFh               ; MTRRdefType
        rdmsr
        mov     [edi + 12], eax
        add     ebx, ebx
        mov     esi, 0
.next:  cmp     esi, ebx
        jae     .done
        lea     ecx, [esi + 200h]       ; MTRRphysBase0, Mask0, Base1, ...
        rdmsr
        mov     [edi + esi*4 + 16], eax
        inc     esi
        jmp     .next
.done:
        pop     esi
        mov     ebx, [esi + DP_lpcbBytesReturned]
        mov     dword [ebx], 80
        xor     eax, eax
        jmp     dioc.out

; code 6 (ESI = DIOCParams; ends at dioc.out)
vmmsvc:
        mov     eax, 122
        cmp     dword [esi + DP_cbOutBuffer], 48
        jb      dioc.out
        push    esi
        push    ebp
        mov     edi, [esi + DP_lpvOutBuffer]
        xor     eax, eax
        mov     ecx, 12
        push    edi
        rep stosd
        pop     edi
        ; VMD
        VxDCall VMD_ID, 0               ; VMD_Get_Version
        mov     [edi + 0], eax
        VxDCall VMM_ID, 3               ; Get_Sys_VM_Handle
        mov     edx, ebx
        VxDCall VMD_ID, 2               ; VMD_Get_Mouse_Owner
        cmp     ebx, edx
        sete    byte [edi + 4]
        VxDCall VMD_ID, 7               ; VMD_Get_Mouse_Data
        movzx   eax, ax
        mov     [edi + 8], eax
        ; memory contexts
        VxDCall VMM_ID, 157h            ; _GetCurrentContext
        test    eax, eax
        jz      .ctx
        mov     ebx, eax
        push    eax
        VxDCall VMM_ID, 132h            ; _ContextSwitch
        add     esp, 4
        cmp     eax, ebx
        sete    byte [edi + 12]
.ctx:   ; _GetVxDName of our own code: "DIOCTEST(01)+..."
        push    namebuf
        push    vmmsvc
        VxDCall VMM_ID, 17Eh
        add     esp, 8
        cmp     eax, namebuf
        jne     .loc
        cmp     dword [namebuf], 'DIOC'
        jne     .loc
        cmp     dword [namebuf + 4], 'TEST'
        jne     .loc
        cmp     dword [namebuf + 8], '(01)'
        jne     .loc
        mov     byte [edi + 16], 1
.loc:   ; VMM_GetVxDLocationList: our DDB with an object holding our code
        VxDCall VMM_ID, 13Eh
        jc      .flat
.lnext: jecxz   .flat
        movzx   edx, byte [eax + 4]
        cmp     dword [eax], DIOCTEST_DDB
        jne     .lskip
        test    edx, edx
        jz      .lskip
        mov     ebx, vmmsvc
        sub     ebx, [eax + 5]          ; first object's address
        cmp     ebx, [eax + 9]          ; its size
        jae     .lskip
        mov     byte [edi + 20], 1
        jmp     .flat
.lskip: lea     edx, [edx * 8 + edx]
        lea     eax, [eax + edx + 5]
        dec     ecx
        jmp     .lnext
.flat:  ; Get_VM_Flat_Sel of the system VM reads the BIOS data area
        VxDCall VMM_ID, 3
        VxDCall V86MMGR_ID, 0Ch
        jc      .susp
        push    es
        mov     es, ax
        mov     edx, [es:410h]
        pop     es
        VxDCall VMM_ID, 3
        cmp     edx, [410h]
        sete    byte [edi + 24]
.susp:  ; the system VM can be neither suspended nor closed
        VxDCall VMM_ID, 3
        VxDCall VMM_ID, 2Bh             ; Suspend_VM
        jnc     .sim
        VxDCall VMM_ID, 3
        xor     eax, eax
        xor     ecx, ecx
        VxDCall VMM_ID, 0ECh            ; Close_VM
        jnc     .sim
        mov     byte [edi + 28], 1
.sim:   ; Simulate_IO, Byte_Input of port 21h: nobody traps it, so IN
        in      al, 21h
        movzx   edx, al
        push    edx
        VxDCall VMM_ID, 3
        mov     edx, 21h
        xor     ecx, ecx                ; Byte_Input
        mov     eax, 0FFFFFF00h
        VxDCall VMM_ID, 94h
        pop     edx
        cmp     eax, 0FFFFFF00h
        jb      .unh
        cmp     al, dl
        sete    byte [edi + 32]
.unh:   ; Hook, then Unhook_V86_Int_Chain twice: once it is there
        mov     eax, TESTVEC
        mov     esi, v86hook
        VxDCall VMM_ID, 41h
        mov     eax, TESTVEC
        mov     esi, v86hook
        VxDCall VMM_ID, 118h
        jc      .dly
        mov     eax, TESTVEC
        mov     esi, v86hook
        VxDCall VMM_ID, 118h
        jnc     .dly
        mov     byte [edi + 36], 1
.dly:   ; VTD_Delay 2 ms: at least 2386 PIT counts pass, ECX comes back
        VxDCall VTD_ID, 7
        push    eax
        mov     ecx, 2000
        VxDCall VTD_ID, 0Ah
        pop     ebx
        cmp     ecx, 2000
        jne     .ret
        push    ebx
        VxDCall VTD_ID, 7
        pop     ebx
        sub     eax, ebx
        cmp     eax, 2386
        setae   byte [edi + 40]
.ret:   ; Call_When_VM_Returns from a V86 interrupt hook, the interrupt
        ; going to the INT 1Ch handler (which ends with IRET)
        mov     eax, 1Ch
        VxDCall VMM_ID, 42h             ; Get_V86_Int_Vector: CX:EDX
        mov     [oldcs], cx
        mov     [oldip], dx
        push    ecx
        push    edx
        mov     eax, TESTVEC
        VxDCall VMM_ID, 42h
        mov     [savcs], cx
        mov     [savip], dx
        pop     edx
        pop     ecx
        mov     eax, TESTVEC
        VxDCall VMM_ID, 43h             ; Set_V86_Int_Vector
        mov     eax, TESTVEC
        mov     esi, v86hook
        VxDCall VMM_ID, 41h
        mov     dword [rcount], 0
        mov     dword [rflags], -1
        mov     eax, TESTVEC
        VxDCall VMM_ID, 84h             ; Exec_Int
        mov     eax, TESTVEC
        mov     esi, v86hook
        VxDCall VMM_ID, 118h
        movzx   ecx, word [savcs]
        movzx   edx, word [savip]
        mov     eax, TESTVEC
        VxDCall VMM_ID, 43h
        cmp     dword [rcount], 1
        jne     .done
        test    dword [rflags], 41h     ; CF, ZF clear: a plain return
        jnz     .done
        mov     byte [edi + 44], 1
.done:
        pop     ebp
        pop     esi
        mov     ebx, [esi + DP_lpcbBytesReturned]
        mov     dword [ebx], 48
        xor     eax, eax
        jmp     dioc.out

; code 7 (ESI = DIOCParams; ends at dioc.out)
sndsvc:
        mov     eax, 122
        cmp     dword [esi + DP_cbOutBuffer], 28
        jb      dioc.out
        push    esi
        mov     edi, [esi + DP_lpvOutBuffer]
        VxDCall VMM_ID, 188h            ; Open_Boot_Log
        mov     [edi + 0], eax
        mov     edx, logline
        mov     ecx, logline_len
        VxDCall VMM_ID, 189h            ; Write_Boot_Log
        VxDCall VMM_ID, 18Ah            ; Close_Boot_Log
        mov     dword [edi + 4], 1
        VxDCall VMM_ID, 3               ; EBX = the system VM
        mov     eax, 4                  ; MB_YESNO
        mov     ecx, msgtext
        mov     edi, msgcap
        mov     esi, msgdone
        mov     edx, 5A5Ah
        VxDCall SHELL_ID, 4             ; SHELL_Message
        pop     esi
        push    esi
        mov     edi, [esi + DP_lpvOutBuffer]
        setnc   byte [edi + 8]
        test    eax, eax
        setnz   byte [edi + 12]
        mov     eax, [mcount]
        mov     [edi + 16], eax
        mov     eax, [manswer]
        mov     [edi + 20], eax
        ; a hot key: scan code 1Fh, any shift state, no callback
        mov     dword [edi + 24], 0
        mov     eax, 1Fh
        xor     ebx, ebx
        xor     ecx, ecx
        xor     esi, esi
        xor     edx, edx
        VxDCall VKD_ID, 1               ; VKD_Define_Hot_Key
        jc      .snddone
        mov     byte [edi + 24], 1
        push    eax
        VxDCall VMM_ID, 3
        pop     eax
        push    eax
        VxDCall VKD_ID, 4               ; VKD_Local_Disable_Hot_Key
        pop     eax
        push    eax
        VxDCall VKD_ID, 3               ; VKD_Local_Enable_Hot_Key
        pop     eax
        VxDCall VKD_ID, 2               ; VKD_Remove_Hot_Key
.snddone:
        pop     esi
        mov     ebx, [esi + DP_lpcbBytesReturned]
        mov     dword [ebx], 28
        xor     eax, eax
        jmp     dioc.out

; code 8 (ESI = DIOCParams; ends at dioc.out)
dssvc:
        mov     eax, 122
        cmp     dword [esi + DP_cbOutBuffer], 32
        jb      dioc.out
        mov     edi, [esi + DP_lpvOutBuffer]
        VxDCall DSOUND_ID, 0            ; Get_Version
        mov     [edi + 0], eax
        mov     ebx, esp
        push    1
        push    fakedrv
        VxDCall DSOUND_ID, 1            ; DSOUND_RegisterDeviceDriver
        add     esp, 8
        mov     [edi + 4], eax
        cmp     esp, ebx
        sete    byte [edi + 8]
        and     dword [edi + 8], 0FFh
        push    0
        push    0
        VxDCall DSOUND_ID, 1            ; a null object
        add     esp, 8
        mov     [edi + 12], eax
        push    1
        push    fakedrv
        VxDCall DSOUND_ID, 2            ; DSOUND_DeregisterDeviceDriver
        add     esp, 8
        mov     [edi + 16], eax
        push    1
        push    fakedrv
        VxDCall DSOUND_ID, 2            ; no longer registered
        add     esp, 8
        mov     [edi + 20], eax
        mov     eax, 1                  ; VXDLDR_INIT_DEVICE
        mov     edx, dsname
        VxDCall VXDLDR_ID, 1            ; VXDLDR_LoadDevice: the built-in device
        setc    byte [edi + 28]
        and     dword [edi + 28], 0FFh
        mov     [edi + 24], eax
        mov     ebx, [esi + DP_lpcbBytesReturned]
        mov     dword [ebx], 32
        xor     eax, eax
        jmp     dioc.out

; code 9 (ESI = DIOCParams; ends at dioc.out): IRQ 3 virtualized with a
; mask-change procedure, as a sound VxD does; the Win32 side writes the
; PIC's mask port itself between the steps (ring 3, as a .DRV does).
; in[0] = 0: virtualize and mask it physically; 1: VPICD's status of it
; for the system VM, then auto masking; 3: request it in the system VM;
; 4: [4] = EOI_Proc calls; 5: unmask it physically; 2: the status again, then back to default
; behaviour. out: [0] CF of the step, [4] status (ECX),
; [8] mask-change calls, [12] the last call's ECX
picsvc:
        mov     eax, 122
        cmp     dword [esi + DP_cbOutBuffer], 16
        jb      dioc.out
        cmp     dword [esi + DP_cbInBuffer], 4
        jb      dioc.out
        mov     edi, [esi + DP_lpvOutBuffer]
        mov     ebx, [esi + DP_lpvInBuffer]
        mov     ebx, [ebx]
        mov     dword [edi + 4], 0
        cmp     ebx, 3
        je      .request
        cmp     ebx, 4
        je      .eois
        cmp     ebx, 5
        je      .open
        cmp     ebx, 0
        jne     .status
        mov     dword [mcalls], 0
        push    edi
        mov     edi, irqdesc
        VxDCall VPICD_ID, 1             ; VPICD_Virtualize_IRQ
        pop     edi
        setc    byte [edi + 0]
        and     dword [edi + 0], 0FFh
        jc      .picout
        mov     [irqh], eax
        VxDCall VPICD_ID, 8             ; VPICD_Physically_Mask
        jmp     .picout
.request:
        VxDCall VMM_ID, 3               ; EBX = the system VM
        mov     eax, [irqh]
        VxDCall VPICD_ID, 2             ; VPICD_Set_Int_Request
        jmp     .picout
.open:
        mov     eax, [irqh]
        VxDCall VPICD_ID, 9             ; VPICD_Physically_Unmask
        jmp     .picout
.eois:
        mov     eax, [eois]
        mov     [edi + 4], eax
        jmp     .picout
.status:
        push    ebx
        VxDCall VMM_ID, 3               ; EBX = the system VM
        mov     eax, [irqh]
        VxDCall VPICD_ID, 5             ; VPICD_Get_Complete_Status
        setc    byte [edi + 0]
        and     dword [edi + 0], 0FFh
        mov     [edi + 4], ecx
        pop     ebx
        mov     eax, [irqh]
        cmp     ebx, 1
        jne     .unvirt
        VxDCall VPICD_ID, 0Ah           ; VPICD_Set_Auto_Masking
        jmp     .picout
.unvirt:
        VxDCall VPICD_ID, 11h           ; VPICD_Force_Default_Behavior
.picout:
        mov     eax, [mcalls]
        mov     [edi + 8], eax
        mov     eax, [mlast]
        mov     [edi + 12], eax
        mov     ebx, [esi + DP_lpcbBytesReturned]
        mov     dword [ebx], 16
        xor     eax, eax
        jmp     dioc.out

; code 10 (ESI = DIOCParams; ends at dioc.out)
flatsvc:
        mov     eax, 122
        cmp     dword [esi + DP_cbOutBuffer], 8
        jb      dioc.out
        mov     edi, [esi + DP_lpvOutBuffer]
        cmp     dword [fpage], 0
        jne     .have
        push    esi
        push    edi
        push    0                       ; flags
        push    0                       ; PhysAddr
        push    0                       ; maxPhys
        push    0                       ; minPhys
        push    0                       ; AlignMask
        push    0                       ; VM
        push    1                       ; PG_SYS
        push    1                       ; nPages
        VxDCall VMM_ID, 53h             ; _PageAllocate
        add     esp, 32
        mov     [fhand], eax
        mov     [fpage], edx
        VxDCall VMM_ID, 3               ; EBX = the system VM
        push    0                       ; flags
        push    1                       ; count
        push    0000FFFFh               ; low dword: base 0, limit FFFFFh
        push    00CFF200h               ; high dword: 4 KB units, DPL 3, data, writable
        push    ebx
        VxDCall VMM_ID, 78h             ; _Allocate_LDT_Selector
        add     esp, 20
        mov     [fsel], eax
        pop     edi
        pop     esi
.have:
        mov     eax, [fpage]
        mov     [edi], eax
        movzx   eax, word [fsel]
        mov     [edi + 4], eax
        mov     ebx, [esi + DP_lpcbBytesReturned]
        mov     dword [ebx], 8
        xor     eax, eax
        jmp     dioc.out

; Code 11 (G10a). Only an event needs to run while the thread waits.
; The peer-thread case lives on the separate WAITVXD test disk.
%ifdef DIOC_STACK_TRACE
; G10b diagnostic copy, for the two serial calls in DIOCTEST.EXE only.
; Record the original stack addresses without a call, push or flag change.
        cpu     486
%endif
waitsvc:
%ifdef DIOC_STACK_TRACE
        mov     [obs_enter], esp
        mov     [obs_params], esi
        mov     [obs_client], ebp
        mov     eax, [esi + DP_lpcbBytesReturned]
        mov     [obs_count], eax
        mov     dword [obs_event], 0
%endif
        mov     eax, 122
        cmp     dword [esi + DP_cbOutBuffer], 4
        jb      dioc.out
        push    esi
        xor     ecx, ecx
        VxDCall VMM_ID, 25h             ; Create_Semaphore
        jc      .error
        push    eax
        mov     edx, eax                ; callback reference = semaphore
        mov     esi, .signal
        mov     eax, 50
        VxDCall VMM_ID, 3Ch             ; Set_Global_Time_Out
        test    esi, esi
        jz      .destroy
        push    esi
        push    dword [signals]
        mov     eax, [esp + 8]
        mov     ecx, 5                  ; BLOCK_SVC_INTS | BLOCK_ENABLE_INTS
%ifdef DIOC_STACK_TRACE
        mov     [obs_wait], esp
%endif
        VxDCall VMM_ID, 27h             ; Wait_Semaphore
%ifdef DIOC_STACK_TRACE
        mov     [obs_woke], esp
%endif
        pop     eax
        pop     esi
        cmp     eax, [signals]
        jne     .done
        VxDCall VMM_ID, 3Eh             ; early return: cancel the callback
.destroy:
        pop     eax
        VxDCall VMM_ID, 26h             ; Destroy_Semaphore
.error:
        pop     esi
        mov     eax, 31                 ; ERROR_GEN_FAILURE
        jmp     dioc.out
.done:
        pop     eax
        VxDCall VMM_ID, 26h
        pop     esi
%ifdef DIOC_STACK_TRACE
        mov     [obs_leave], esp
        mov     [obs_params_out], esi
        mov     [obs_client_out], ebp
%endif
        mov     edi, [esi + DP_lpvOutBuffer]
        mov     eax, [signals]
        mov     [edi], eax
        mov     ebx, [esi + DP_lpcbBytesReturned]
        mov     dword [ebx], 4
%ifdef DIOC_STACK_TRACE
        mov     [obs_count_out], ebx
        mov     [obs_signals], eax

        ; Output after all samples and the result stores. The regular
        ; epilogue restores EBX, ECX, EDX and EDI, and sets EAX and CF.
        mov     al, 'S'
        out     0E9h, al
        mov     al, '1'
        out     0E9h, al
        out     0E9h, al
        mov     edi, obs_signals
        mov     edx, (obs_end - obs_signals) / 4
.word:
        mov     al, ' '
        out     0E9h, al
        mov     ebx, [edi]
        mov     ecx, 8
.digit:
        rol     ebx, 4
        mov     al, bl
        and     al, 0Fh
        cmp     al, 10
        jb      .decimal
        add     al, 'A' - '0' - 10
.decimal:
        add     al, '0'
        out     0E9h, al
        loop    .digit
        add     edi, 4
        dec     edx
        jnz     .word
        mov     al, 13
        out     0E9h, al
        mov     al, 10
        out     0E9h, al
%endif
        xor     eax, eax
        jmp     dioc.out
.signal:
%ifdef DIOC_STACK_TRACE
        mov     [obs_event], esp
        mov     [obs_event_client], ebp
%endif
        pushad
        inc     dword [signals]
        mov     eax, edx
%ifdef DIOC_STACK_TRACE
        mov     [obs_signal], esp
%endif
        VxDCall VMM_ID, 131h            ; Signal_Semaphore_No_Switch
%ifdef DIOC_STACK_TRACE
        mov     [obs_signalled], esp
%endif
        popad
        ret

; the mask-change procedure: EAX = the IRQ, EBX = the VM, ECX = 0 when
; the VM unmasks it
maskchg:
        inc     dword [mcalls]
        mov     [mlast], ecx
        ret

; the EOI procedure: the system VM's handler is done; the request ends
eoiproc:
        inc     dword [eois]
        VxDCall VPICD_ID, 3             ; VPICD_Clear_Int_Request (EAX, EBX)
        ret

; the hardware interrupt procedure: never comes (nothing on IRQ 3)
hwint:
        stc
        ret

dsname: db "C:\WINDOWS\SYSTEM\DSOUND.VXD", 0

; SHELL_Message's callback: EAX = the answer, EDX = the reference data
msgdone:
        inc     dword [mcount]
        mov     dword [manswer], -1
        cmp     edx, 5A5Ah
        jne     .bad
        mov     [manswer], eax
.bad:   ret

; the V86 hook: ask to be told when the VM returns, let the VM have it
v86hook:
        push    eax
        push    edx
        push    esi
        xor     eax, eax                ; no time-out
        mov     edx, 1234h
        mov     esi, vmreturned
        VxDCall VMM_ID, 0Dh             ; Call_When_VM_Returns
        pop     esi
        pop     edx
        pop     eax
        stc                             ; not handled: reflect it
        ret

vmreturned:
        pushfd
        pop     dword [rflags]
        cmp     edx, 1234h
        jne     .bad
        inc     dword [rcount]
.bad:   ret

        section .data
counts: dd      0, 0, 0, 0
signals: dd     0
ddesp:  dd      0
rcount: dd      0
rflags: dd      0
oldcs:  dw      0
oldip:  dw      0
savcs:  dw      0
savip:  dw      0
namebuf: times 64 db 0
mcount: dd      0
fakedrv: dd     0                       ; stands in for an IDsDriver; never called
manswer: dd     0
mcalls: dd      0
mlast:  dd      0
eois:   dd      0
irqh:   dd      0
fpage:  dd      0
fhand:  dd      0
fsel:   dd      0
; VPICD_IRQ_Descriptor: IRQ 3, no options, Hw_Int, Virt_Int, EOI,
; Mask_Change, IRET procedures, IRET time-out
irqdesc: dw     3, 0
        dd      hwint, 0, eoiproc, maskchg, 0, 500
        dd      0
logline: db     'DIOCTEST boot log line', 13, 10
logline_len equ $ - logline
msgtext: db     'DIOCTEST SHELL_Message', 0
msgcap: db      'DIOCTEST', 0
%ifdef DIOC_STACK_TRACE

        align   4
obs_signals:        dd 0
obs_enter:          dd 0
obs_wait:           dd 0
obs_event:          dd 0
obs_signal:         dd 0
obs_signalled:      dd 0
obs_woke:           dd 0
obs_leave:          dd 0
obs_params:         dd 0
obs_count:          dd 0
obs_client:         dd 0
obs_params_out:     dd 0
obs_count_out:      dd 0
obs_client_out:     dd 0
obs_event_client:   dd 0
obs_end:
%endif
