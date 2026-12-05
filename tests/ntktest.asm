; NTKTEST.VXD - a static VxD that uses NTKERN's VxD services the way the
; driver pack's display VxDs do (docs/WDM.md, "Services for VxDs"); the
; checks are in tests/ntktest.c. The kernel sees its links to device 4Bh
; and loads NTKERN.VXD for it before Device_Init. WDMTEST.EXE asks it
; through DeviceIoControl (\\.\NTKTEST):
;   1  the checks made at Device_Init, before NTOSKRNL runs: 2 dwords,
;      passed and failed bits (NB_*)
;   2  runs the checks with TESTWDM.SYS through NTOSKRNL: 2 dwords (NF_*)
; Built with NASM -f elf32, the C part with the kernel's flags, and
; tools/mkvxd.py.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        bits    32

NTKTEST_ID              equ 7A58h
NTKERN_ID               equ 004Bh
DEVICE_INIT             equ 1
W32_DEVICEIOCONTROL     equ 23h
Out_Debug_String        equ 0C2h

        extern  ntktest_init, ntktest_dioc
        section .text

        global  NTKTEST_DDB
NTKTEST_DDB:
        dd      0                       ; DDB_Next
        dw      040Ah                   ; DDB_SDK_Version
        dw      NTKTEST_ID              ; DDB_Req_Device_Number
        db      1, 0                    ; version 1.0
        dw      0                       ; DDB_Flags
        db      'NTKTEST '              ; DDB_Name
        dd      80000000h               ; DDB_Init_Order
        dd      control                 ; DDB_Control_Proc
        dd      0, 0                    ; DDB_V86/PM_API_Proc
        dd      0, 0                    ; API CS:IPs
        dd      0                       ; DDB_Reference_Data
        dd      0, 0                    ; DDB_Service_Table_Ptr, _Size
        dd      0                       ; DDB_Win32_Service_Table
        dd      'Prev'
        dd      50h                     ; DDB_Size
        dd      'Rsv1', 'Rsv2', 'Rsv3'

; EAX = message, ESI = DIOCParams for W32_DEVICEIOCONTROL
control:
        cmp     eax, DEVICE_INIT
        je      .init
        cmp     eax, W32_DEVICEIOCONTROL
        je      .dioc
        clc
        ret
.init:  call    ntktest_init
        clc
        ret
.dioc:  push    esi
        call    ntktest_dioc            ; EAX = 0 or a Win32 error code
        add     esp, 4
        clc
        ret

; void dbg(const char *s): Out_Debug_String
        global  dbg
dbg:    push    esi
        mov     esi, [esp + 8]
        int     20h
        dd      (1 << 16) | Out_Debug_String
        pop     esi
        ret

; NTKERN's services as C functions: VxDJmp links (bit 15), so the
; service returns straight to the C caller and stdcall ones pop their
; own arguments
%macro NTKSVC 2
        global  %1
%1:     int     20h
        dd      (NTKERN_ID << 16) | 8000h | %2
%endmacro
        NTKSVC  ntk_get_version, 0
        NTKSVC  ntk_create_file, 1
        NTKSVC  ntk_close, 2
        NTKSVC  ntk_read_file, 3
        NTKSVC  ntk_write_file, 4
        NTKSVC  ntk_ioctl, 5
        NTKSVC  ntk_queue_work_item, 8
        NTKSVC  ntk_pdo_to_devnode, 9
        NTKSVC  ntk_set_cache_type, 10
        NTKSVC  ntk_cancel_io, 12
        NTKSVC  ntk_internal_ioctl, 14
