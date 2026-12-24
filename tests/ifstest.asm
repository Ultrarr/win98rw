; IFSTEST.VXD - a file system driver (FSD) for IFSMgr, written to the
; DDK's FSD interface: it registers its mount entry point, mounts the
; volume of a partition of type 7Fh in our own small format, and serves
; its files to Win32, DOS and ring 0 (tests/ifstest.c). At Sys_VM_Init it
; checks IFSMgr_Ring0_FileIO on its drive and on C:, and VCACHE. Load it
; as a static VxD: W98RW /T IFSTEST.VXD.
; Built with NASM -f elf32, the C part with the kernel's flags, and
; tools/mkvxd.py.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        bits    32

IFSTEST_ID              equ 7A59h
IFSMGR_ID               equ 0040h
IOS_ID                  equ 0010h
VCACHE_ID               equ 048Bh
DEVICE_INIT             equ 1
SYS_VM_INIT             equ 3
Out_Debug_String        equ 0C2h

        extern  ifst_init, ifst_vm_init
        section .text

        global  IFSTEST_DDB
IFSTEST_DDB:
        dd      0                       ; DDB_Next
        dw      040Ah                   ; DDB_SDK_Version
        dw      IFSTEST_ID              ; DDB_Req_Device_Number
        db      1, 0                    ; version 1.0
        dw      0                       ; DDB_Flags
        db      'IFSTEST '              ; DDB_Name
        dd      10200000h               ; DDB_Init_Order: after IFSMgr (FSD_Init_Order)
        dd      control                 ; DDB_Control_Proc
        dd      0, 0                    ; DDB_V86/PM_API_Proc
        dd      0, 0                    ; API CS:IPs
        dd      0                       ; DDB_Reference_Data
        dd      0, 0                    ; DDB_Service_Table_Ptr, _Size
        dd      0                       ; DDB_Win32_Service_Table
        dd      'Prev'
        dd      50h                     ; DDB_Size
        dd      'Rsv1', 'Rsv2', 'Rsv3'

control:
        cmp     eax, DEVICE_INIT
        je      .init
        cmp     eax, SYS_VM_INIT
        je      .vm
        clc
        ret
.init:  call    ifst_init               ; EAX = 0: loaded
        cmp     eax, 1
        cmc
        ret
.vm:    call    ifst_vm_init
        clc
        ret

; void dbg(const char *s)
        global  dbg
dbg:    push    esi
        mov     esi, [esp + 8]
        int     20h
        dd      (1 << 16) | Out_Debug_String
        pop     esi
        ret

; IFSMgr's C services: VxDJmp links, the service returns to our caller
%macro CSVC 3
        global  %1
%1:     int     20h
        dd      (%2 << 16) | 8000h | %3
%endmacro
        CSVC    ifs_register_mount, IFSMGR_ID, 01h
        CSVC    ifs_get_heap, IFSMGR_ID, 0Dh
        CSVC    ifs_ret_heap, IFSMGR_ID, 0Eh
        CSVC    ifs_dos_to_win32, IFSMGR_ID, 39h
        CSVC    ifs_meta_match, IFSMGR_ID, 3Dh
        CSVC    ifs_uni_to_upper, IFSMGR_ID, 43h
        CSVC    make_basis, IFSMGR_ID, 45h
        CSVC    match_basis, IFSMGR_ID, 46h
        CSVC    append_tail, IFSMGR_ID, 47h
        CSVC    fcb_short, IFSMGR_ID, 48h
        CSVC    short_fcb, IFSMGR_ID, 49h
        CSVC    conv_tables, IFSMGR_ID, 51h
        CSVC    lossy_fcb, IFSMGR_ID, 6Eh
        CSVC    oem_fcb, IFSMGR_ID, 78h
        CSVC    ifs_conflict, IFSMGR_ID, 52h
        CSVC    ifs_lock, IFSMGR_ID, 53h
        CSVC    ifs_unlock, IFSMGR_ID, 54h
        CSVC    ifs_remove_locks, IFSMGR_ID, 55h
        CSVC    ifs_check_locks, IFSMGR_ID, 56h
        CSVC    ifs_count_locks, IFSMGR_ID, 57h
        CSVC    ifs_reassign_locks, IFSMGR_ID, 58h
        CSVC    ifs_unassign_locks, IFSMGR_ID, 59h
        CSVC    vm_pages, 1, 5Ch

; register services: struct rr { eax, ebx, ecx, edx, esi, edi, cf }
%macro RSVC 3
        global  %1
%1:     push    ebp
        mov     ebp, [esp + 8]
        push    ebx
        push    esi
        push    edi
        mov     eax, [ebp + 0]
        mov     ebx, [ebp + 4]
        mov     ecx, [ebp + 8]
        mov     edx, [ebp + 12]
        mov     esi, [ebp + 16]
        mov     edi, [ebp + 20]
        push    ebp
        int     20h
        dd      (%2 << 16) | %3
        pop     ebp
        mov     [ebp + 0], eax
        mov     [ebp + 4], ebx
        mov     [ebp + 8], ecx
        mov     [ebp + 12], edx
        mov     [ebp + 16], esi
        mov     [ebp + 20], edi
        setc    al
        movzx   eax, al
        mov     [ebp + 24], eax
        pop     edi
        pop     esi
        pop     ebx
        pop     ebp
        ret
%endmacro
        RSVC    sys_vm, 1, 3
        RSVC    pageswap_version, 7, 0
        RSVC    perf_version, 48h, 0
        RSVC    ifs_get_version, IFSMGR_ID, 00h
        RSVC    ifs_ring0_io, IFSMGR_ID, 32h
        RSVC    ifs_dos_time, IFSMGR_ID, 07h
        RSVC    ios_send_command, IOS_ID, 04h
        RSVC    vc_get_version, VCACHE_ID, 00h
        RSVC    vc_register, VCACHE_ID, 01h
        RSVC    vc_find_block, VCACHE_ID, 04h
        RSVC    vc_free_block, VCACHE_ID, 05h
        RSVC    vc_unhold, VCACHE_ID, 08h

; VCACHE's discard handler: nothing of ours needs writing out
        global  vc_discard
vc_discard:
        ret
