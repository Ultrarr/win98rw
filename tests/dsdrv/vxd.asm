; DSDRV.VXD - a DirectSound driver without a card, for DSHWTEST.EXE: its
; objects (IDsDriver, IDsDriverBuffer) are in dsdrv.c. Here are the device
; descriptor block, the control procedure and the services.
; Built with NASM -f elf32 and tools/mkvxd.py --dynamic.
; SPDX-License-Identifier: GPL-2.0-or-later

        bits    32

SYS_DYNAMIC_DEVICE_EXIT equ 1Ch
W32_DEVICEIOCONTROL     equ 23h

        section .text
        extern  dioc, gone
        global  DSDRV_DDB
DSDRV_DDB:
        dd      0
        dw      040Ah
        dw      0
        db      1, 0
        dw      0
        db      'DSDRV   '
        dd      80000000h
        dd      control
        dd      0, 0, 0, 0, 0
        dd      0, 0, 0
        dd      'Prev'
        dd      50h
        dd      'Rsv1', 'Rsv2', 'Rsv3'

control:
        cmp     eax, W32_DEVICEIOCONTROL
        je      .dioc
        cmp     eax, SYS_DYNAMIC_DEVICE_EXIT
        jne     .done
        pushad
        call    gone
        popad
.done:  clc
        ret
.dioc:  push    esi                     ; DIOCParams
        call    dioc
        add     esp, 4
        ret

; C calls: name, service, device
%macro CSVC 3
        global  %1
%1:     int     20h
        dd      (%3 << 16) | 8000h | %2
%endmacro
        CSVC    page_free, 55h, 1
        CSVC    heap_allocate, 4Fh, 1
        CSVC    heap_free, 51h, 1
        CSVC    dsound_register, 1, 357Eh
        CSVC    dsound_deregister, 2, 357Eh

; void *pages(u32 n, u32 *handle): contiguous, fixed
        global  pages
pages:  push    ebx
        push    esi
        push    edi
        push    0Fh                     ; zeroed, aligned, contiguous, fixed
        push    phys
        push    0FFFFFh
        push    0
        push    0
        push    0
        push    1                       ; PG_SYS
        push    dword [esp + 28 + 16]
        int     20h
        dd      (1 << 16) | 53h         ; _PageAllocate
        add     esp, 32
        mov     ecx, [esp + 20]
        mov     [ecx], eax
        mov     eax, edx
        pop     edi
        pop     esi
        pop     ebx
        ret

; u32 now(void): milliseconds
        global  now
now:    int     20h
        dd      (1 << 16) | 3Fh         ; Get_System_Time
        ret

        section .data
phys:   dd      0
