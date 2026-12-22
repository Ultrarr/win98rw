; IOSTEST.VXD - a value-added IOS driver (a VSD) for the kernel's IOS
; (kernel/ios.c). test.img has it in C:\SYSTEM\IOSUBSYS, where IOS loads
; it at boot and initialises it at its layer. It registers, inserts
; itself into the calldown list of the first hard disk's DCB with an
; expansion area, and when AEP_BOOT_COMPLETE comes it sends requests to
; that disk through IOS: a synchronous and an asynchronous read of sector
; 0, a write of the same data and a read back, and one through
; ILB_internal_request, then checks ILB_enqueue_iop and ILB_dequeue_iop
; (FIFO and sorted) on a DCB of its own. Every request must pass its
; calldown routine and its callback, with its expansion area intact. It says "IOSTEST: PASS"
; (or the number of the check that failed) through Out_Debug_String.
; Built with NASM -f elf32 and tools/mkvxd.py --dynamic.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        bits    32

Out_Debug_String        equ 0C2h
IOS_ID                  equ 10h
IOS_SendCommand         equ 04h
IOS_Register            equ 07h
SYS_DYNAMIC_DEVICE_INIT equ 1Bh

; layouts of the DDK's IOS structures (byte offsets)
AEP_func                equ 0
AEP_result              equ 2
AEP_ddb                 equ 4
AEP_dcb                 equ 0Ch
AEP_BOOT_COMPLETE       equ 2
AEP_CONFIG_DCB          equ 3
DCB_expansion_length    equ 04h
DCB_ptr_cd              equ 08h
DCB_device_flags        equ 20h
DCB_device_type         equ 40h
DCB_bdd                 equ 0C3h
DCB_DEV_PHYSICAL        equ 8000h
CD_next                 equ 0Ch
CD_expan_off            equ 10h
CD_size                 equ 14h
IOP_calldown_ptr        equ 10h
IOP_callback_ptr        equ 14h
IOP_callback_table      equ 2Ch
IOP_ior                 equ 64h
IOP_size                equ 0BCh
IOR_func                equ 04h
IOR_status              equ 06h
IOR_flags               equ 08h
IOR_callback            equ 0Ch
IOR_start_addr          equ 10h
IOR_xfer_count          equ 18h
IOR_buffer_ptr          equ 1Ch
IOR_req_req_handle      equ 40h
IOR_num_sgds            equ 4Ch
IOR_READ                equ 0
IOR_WRITE               equ 1
IORF_SYNC_CMD_DONE      equ 80h
IORF_SYNC_COMMAND       equ 100h
IORF_VERSION_002        equ 400h
ISP_CREATE_IOP          equ 2
ISP_INSERT_CALLDOWN     equ 5
ISP_GET_DCB             equ 7
ISP_GET_FIRST_NEXT_DCB  equ 8
ILB_service_rtn         equ 0
ILB_internal_request    equ 0Ch
ILB_enqueue_iop         equ 20h
ILB_dequeue_iop         equ 24h
DCB_q_algo              equ 0B9h
DCB_q_sort              equ 1
DCB_bdd_cur_pos         equ 10Bh
LAYER                   equ 17                  ; DRP_VSD_9
EXPAN                   equ 16

%macro VMMCall 1
        int     20h
        dd      (1 << 16) | %1
%endmacro
%macro VxDCall 2
        int     20h
        dd      (%1 << 16) | %2
%endmacro

        section .text
        global  IOSTEST_DDB
IOSTEST_DDB:
        dd      0                       ; DDB_Next
        dw      040Ah                   ; DDB_SDK_Version
        dw      0                       ; DDB_Req_Device_Number: none
        db      1, 0                    ; version 1.0
        dw      0                       ; DDB_Flags
        db      'IOSTEST '              ; DDB_Name
        dd      80000000h               ; DDB_Init_Order
        dd      control                 ; DDB_Control_Proc
        dd      0, 0                    ; V86 and PM API
        dd      0, 0                    ; API CS:IPs
        dd      drp                     ; DDB_Reference_Data: the DRP
        dd      0, 0, 0                 ; no services
        dd      'Prev'
        dd      50h                     ; DDB_Size
        dd      'Rsv1', 'Rsv2', 'Rsv3'

; EAX = message
control:
        cmp     eax, SYS_DYNAMIC_DEVICE_INIT
        je      .init
        clc
        ret
.init:
        push    drp
        VxDCall IOS_ID, IOS_Register
        add     esp, 4
        cmp     word [drp_result], 1    ; DRP_REMAIN_RESIDENT
        jne     .no
        clc
        ret
.no:
        stc
        ret

; ---------------------------------------------- asynchronous events
aer:
        push    ebp
        mov     ebp, esp
        push    ebx
        push    esi
        push    edi
        mov     ebx, [ebp + 8]
        mov     word [ebx + AEP_result], 0
        movzx   eax, word [ebx + AEP_func]
        cmp     eax, AEP_CONFIG_DCB
        je      .config
        cmp     eax, AEP_BOOT_COMPLETE
        jne     .out
        call    run_tests
        jmp     .out
.config:
        mov     esi, [ebx + AEP_dcb]
        cmp     edi, esi                ; CDVSD also takes the DCB in EDI
        jne     .bad_config
        cmp     dword [disk], 0         ; the first disk only
        jne     .out
        cmp     byte [esi + DCB_device_type], 0
        jne     .out
        test    dword [esi + DCB_device_flags], DCB_DEV_PHYSICAL
        jz      .out
        mov     [disk], esi
        ; Keep the port entry as a driver can do at configuration.
        ; Inserting above it must leave the port at that address.
        call    port_entry
        mov     edi, eax
        mov     word [isp_cd + 0], ISP_INSERT_CALLDOWN
        mov     [isp_cd + 4], esi
        mov     dword [isp_cd + 8], request
        mov     eax, [ebx + AEP_ddb]
        mov     [isp_cd + 0Ch], eax
        mov     word [isp_cd + 10h], EXPAN
        mov     dword [isp_cd + 12h], 0
        mov     byte [isp_cd + 16h], LAYER
        push    isp_cd
        call    [ilb + ILB_service_rtn]
        add     esp, 4
        cmp     word [isp_cd + 2], 0
        jne     .bad_config
        call    port_entry
        cmp     eax, edi
        je      .out
.bad_config:
        mov     dword [disk], -1        ; check 1 fails
.out:
        pop     edi
        pop     esi
        pop     ebx
        pop     ebp
        ret

; ESI = DCB. EAX = last calldown entry.
port_entry:
        mov     eax, [esi + DCB_ptr_cd]
.next:  cmp     dword [eax + CD_next], 0
        je      .last
        mov     eax, [eax + CD_next]
        jmp     .next
.last:  ret

; ------------------------------------- our calldown routine and callback
; [esp+4] = IOP: mark our expansion area, push our callback, call down
request:
        push    ebp
        mov     ebp, esp
        push    ebx
        push    edi
        mov     edi, [ebp + 8]
        inc     dword [n_req]
        mov     eax, [edi + IOP_calldown_ptr]
        movsx   ecx, word [eax + CD_expan_off]     ; negative: the areas lie before the IOP
        mov     [expan], ecx
        mov     dword [edi + ecx], 'IOST'
        mov     dword [edi + ecx + EXPAN - 4], 'TSOI'
        mov     eax, [edi + IOP_callback_ptr]
        mov     dword [eax], callback
        mov     dword [eax + 4], 0
        add     dword [edi + IOP_callback_ptr], 8
        add     dword [edi + IOP_calldown_ptr], CD_size
        mov     eax, [edi + IOP_calldown_ptr]
        push    edi
        call    [eax]
        add     esp, 4
        pop     edi
        pop     ebx
        pop     ebp
        ret

; [esp+4] = IOP, on its way back up
callback:
        push    ebp
        mov     ebp, esp
        push    edi
        mov     edi, [ebp + 8]
        inc     dword [n_cb]
        mov     ecx, [expan]
        cmp     dword [edi + ecx], 'IOST'
        jne     .bad
        cmp     dword [edi + ecx + EXPAN - 4], 'TSOI'
        jne     .bad
        inc     dword [n_cb_ok]
.bad:
        sub     dword [edi + IOP_callback_ptr], 8
        mov     eax, [edi + IOP_callback_ptr]
        push    edi
        call    [eax]
        add     esp, 4
        pop     edi
        pop     ebp
        ret

; IOR_callback of the asynchronous read: [esp+4] = IOR_req_req_handle
async_done:
        mov     eax, [iop]
        add     eax, IOP_ior
        cmp     ebx, eax
        jne     .bad
        cmp     esi, eax
        jne     .bad
        cmp     edi, eax
        jne     .bad
        mov     eax, [esp + 4]
        mov     [async_handle], eax
.bad:
        inc     dword [n_async]
        ret

; the bottom of the callback stack of the ILB_internal_request read
ireq_done:
        inc     dword [n_ireq]
        ret

; ------------------------------------------------------------- tests

; ESI = IOR, fields set; sends it to the disk
send:
        push    esi
        push    edi
        mov     edi, [disk]
        add     edi, DCB_bdd
        VxDCall IOS_ID, IOS_SendCommand
        pop     edi
        pop     esi
        ret

; EAX = function, EDX = flags, EBX = buffer: a one-sector request for sector 0
setup:
        mov     esi, [iop]
        add     esi, IOP_ior
        mov     [esi + IOR_func], ax
        mov     word [esi + IOR_status], 0FFh
        mov     [esi + IOR_flags], edx
        mov     dword [esi + IOR_callback], 0
        mov     dword [esi + IOR_start_addr], 0
        mov     dword [esi + IOR_start_addr + 4], 0
        mov     dword [esi + IOR_xfer_count], 1
        mov     [esi + IOR_buffer_ptr], ebx
        ret

run_tests:
        mov     byte [failed], '1'      ; 1: the disk's DCB, our calldown in it
        mov     esi, [disk]
        test    esi, esi
        jz      fail
        cmp     esi, -1
        je      fail
        mov     byte [failed], '2'      ; 2: ISP_GET_FIRST_NEXT_DCB finds it
        mov     word [isp_fn + 0], ISP_GET_FIRST_NEXT_DCB
        mov     dword [isp_fn + 4], 0
        mov     byte [isp_fn + 0Ch], 0  ; disks
        push    isp_fn
        call    [ilb + ILB_service_rtn]
        add     esp, 4
        cmp     word [isp_fn + 2], 0
        jne     fail
        mov     eax, [isp_fn + 8]
        cmp     eax, [disk]
        jne     fail
        mov     byte [failed], '3'      ; 3: ISP_CREATE_IOP for the DCB's packets
        mov     eax, [disk]             ; the packet: the expansion areas, then the IOP
        mov     ecx, [eax + DCB_expansion_length]
        lea     eax, [ecx + IOP_size]
        mov     word [isp_iop + 0], ISP_CREATE_IOP
        mov     [isp_iop + 4], ax
        ; An IOR offset of 64h leaves no room before the header for
        ; IOS's scatter/gather list. A full-size packet still needs it.
        mov     eax, IOP_ior
        call    bad_delta
        jne     fail
        movzx   eax, word [isp_iop + 4]
        call    bad_delta               ; the IOR itself must fit too
        jne     fail
        mov     eax, [disk]
        mov     eax, [eax + DCB_expansion_length]
        add     eax, IOP_ior
        call    create_iop
        cmp     word [isp_iop + 2], 0
        jne     fail
        mov     eax, [isp_iop + 0Ah]
        test    eax, eax
        jz      fail
        mov     ecx, [disk]
        add     eax, [ecx + DCB_expansion_length]
        mov     [iop], eax

        mov     byte [failed], '4'      ; 4: synchronous read of sector 0
        mov     dword [n_req], 0        ; other drivers' requests passed us too
        mov     dword [n_cb], 0
        mov     dword [n_cb_ok], 0
        mov     eax, IOR_READ
        mov     edx, IORF_VERSION_002 | IORF_SYNC_COMMAND
        mov     ebx, buf1
        call    setup
        call    send
        cmp     word [esi + IOR_status], 0
        jne     fail
        test    dword [esi + IOR_flags], IORF_SYNC_CMD_DONE
        jz      fail
        cmp     word [buf1 + 510], 0AA55h
        jne     fail
        cmp     dword [n_req], 1
        jne     fail
        cmp     dword [n_cb_ok], 1
        jne     fail

        mov     byte [failed], '5'      ; 5: asynchronous read, IOR_callback
        mov     eax, IOR_READ
        mov     edx, IORF_VERSION_002 | 2 ; IORF_SCATTER_GATHER
        mov     ebx, client_sg
        call    setup
        mov     dword [esi + IOR_callback], async_done
        mov     dword [esi + IOR_req_req_handle], 'HNDL'
        call    send
        mov     ecx, 1000000
.wait:
        cmp     dword [n_async], 0
        jne     .came
        loop    .wait
        jmp     fail
.came:
        cmp     dword [async_handle], 'HNDL'
        jne     fail
        cmp     word [esi + IOR_status], 0
        jne     fail
        cmp     word [buf2 + 510], 0AA55h
        jne     fail
        cmp     dword [n_cb_ok], 2
        jne     fail

        mov     byte [failed], '6'      ; 6: write the same sector back, read again
        mov     eax, IOR_WRITE
        mov     edx, IORF_VERSION_002 | IORF_SYNC_COMMAND
        mov     ebx, buf1
        call    setup
        call    send
        cmp     word [esi + IOR_status], 0
        jne     fail
        mov     edi, buf2
        mov     ecx, 128
        xor     eax, eax
        rep stosd
        mov     eax, IOR_READ
        mov     edx, IORF_VERSION_002 | IORF_SYNC_COMMAND
        mov     ebx, buf2
        call    setup
        call    send
        cmp     word [esi + IOR_status], 0
        jne     fail
        mov     esi, buf1
        mov     edi, buf2
        mov     ecx, 128
        repe cmpsd
        jne     fail
        cmp     dword [n_cb_ok], 4
        jne     fail

        mov     byte [failed], '7'      ; 7: ILB_internal_request from the top
        mov     eax, IOR_READ
        mov     edx, IORF_VERSION_002
        mov     ebx, buf2
        call    setup
        mov     byte [esi + IOR_num_sgds], 0
        mov     edi, [iop]
        mov     dword [edi + IOP_callback_table], ireq_done
        mov     dword [edi + IOP_callback_table + 4], 0
        lea     eax, [edi + IOP_callback_table + 8]
        mov     [edi + IOP_callback_ptr], eax
        mov     ebx, [disk]
        xor     edx, edx
        call    [ilb + ILB_internal_request]
        cmp     dword [n_ireq], 1
        jne     fail
        mov     esi, [iop]
        cmp     word [esi + IOP_ior + IOR_status], 0
        jne     fail
        cmp     dword [n_req], 5
        jne     fail
        cmp     dword [n_cb_ok], 5
        jne     fail

        ; 8: ILB_enqueue_iop / ILB_dequeue_iop on a DCB of our own. FIFO
        ; first, then the sorted queue (an elevator): 30, 10, 20 come out
        ; as 10, 20, 30; after 10 is taken, 5 lies behind the head and 15
        ; ahead of it, so the order is 10, 15, 20, 30, 5.
        mov     byte [failed], '8'
        mov     esi, q_fifo
        call    q_run
        jne     fail
        mov     byte [qdcb + DCB_q_algo], DCB_q_sort
        mov     dword [qdcb + DCB_bdd_cur_pos], 0       ; the head at 0
        mov     esi, q_sorted
        call    q_run
        jne     fail

        ; 9: a client with no layer or AER only needs IOS services.
        ; Ask for D: through both linkage blocks. It may be absent.
        mov     byte [failed], '9'
        push    client_drp
        VxDCall IOS_ID, IOS_Register
        add     esp, 4
        cmp     word [client_result], 1
        jne     fail
        mov     eax, [ilb + ILB_service_rtn]
        cmp     [client_ilb + ILB_service_rtn], eax
        jne     fail
        mov     eax, 12345678h          ; every register is kept, EAX too
        mov     ecx, 23456789h
        mov     edx, 3456789Ah
        push    client_get
        call    [client_ilb + ILB_service_rtn]
        add     esp, 4
        cmp     eax, 12345678h
        jne     fail
        cmp     ecx, 23456789h
        jne     fail
        cmp     edx, 3456789Ah
        jne     fail
        push    driver_get
        call    [ilb + ILB_service_rtn]
        add     esp, 4
        mov     ax, [driver_get + 2]
        cmp     ax, [client_get + 2]
        jne     fail
        mov     eax, [driver_get + 4]
        cmp     eax, [client_get + 4]
        jne     fail

        mov     esi, pass_msg
        VMMCall Out_Debug_String
        ret
fail:
        mov     esi, fail_msg
        VMMCall Out_Debug_String
        ret

; EAX = delta to the IOR. A refused packet must not return a pointer.
bad_delta:
        mov     dword [isp_iop + 0Ah], -1
        call    create_iop
        cmp     word [isp_iop + 2], 0
        je      .bad
        cmp     dword [isp_iop + 0Ah], 0
        ret
.bad:   or      esp, esp                ; ZF clear
        ret
create_iop:
        mov     [isp_iop + 6], eax
        push    isp_iop
        call    [ilb + ILB_service_rtn]
        add     esp, 4
        ret

; Run one queue script (ESI): bytes, n > 0 enqueues fake IOP n (start
; sector n), 0 dequeues and compares with the next byte, FFh ends. ZF
; set when every dequeue matched and the queue is empty at the end.
q_run:
        lodsb
        cmp     al, 0FFh
        je      .end
        test    al, al
        jz      .deq
        movzx   eax, al
        mov     edi, eax
        imul    edi, IOP_size
        add     edi, qiops
        mov     [edi + IOP_ior + IOR_start_addr], eax
        push    esi
        push    qdcb
        push    edi
        call    [ilb + ILB_enqueue_iop]
        add     esp, 8
        pop     esi
        jmp     q_run
.deq:
        push    esi
        push    qdcb
        call    [ilb + ILB_dequeue_iop]
        add     esp, 4
        pop     esi
        test    eax, eax
        jz      .bad
        mov     edx, [eax + IOP_ior + IOR_start_addr]
        lodsb                           ; the expected start sector
        movzx   eax, al
        cmp     edx, eax
        jne     .bad
        jmp     q_run
.end:
        push    qdcb
        call    [ilb + ILB_dequeue_iop]
        add     esp, 4
        test    eax, eax
        ret
.bad:
        or      esp, esp                ; ZF clear
        ret

        section .data
q_fifo: db      30, 10, 20, 0, 30, 0, 10, 0, 20, 0FFh
q_sorted: db    30, 10, 20, 0, 10, 5, 15, 0, 15, 0, 20, 0, 30, 0, 5, 0FFh
drp:    db      'XXXXXXXX'              ; DRP_eyecatch_str
        dd      1 << LAYER              ; DRP_LGN
        dd      aer                     ; DRP_aer
        dd      ilb                     ; DRP_ilb
        db      'IOSTEST         '      ; DRP_ascii_name
        db      0                       ; DRP_revision
        dd      0                       ; DRP_feature_code
        dw      0                       ; DRP_if_requirements
        db      0                       ; DRP_bus_type
drp_result:
        dw      0                       ; DRP_reg_result
        dd      0                       ; DRP_reference_data
        db      0, 0
        dd      0
client_drp:
        db      'XXXXXXXX'
        dd      0, 0, client_ilb       ; no load groups or event routine
        times   (drp_result - drp) - ($ - client_drp) db 0
client_result:
        dw      0
        times   38h - ($ - client_drp) db 0
client_ilb: times 34h db 0
client_get: dw  ISP_GET_DCB, 0FFFFh
        dd      -1, 3
driver_get: dw  ISP_GET_DCB, 0
        dd      0, 3
ilb:    times 34h db 0
isp_cd: times 18h db 0
isp_fn: times 10h db 0
isp_iop: times 10h db 0
disk:   dd      0
iop:    dd      0
expan:  dd      0
n_req:  dd      0
n_cb:   dd      0
n_cb_ok: dd     0
n_async: dd     0
n_ireq: dd      0
async_handle: dd 0
pass_msg: db    'IOSTEST: PASS', 13, 10, 0
fail_msg: db    'IOSTEST: FAIL at check '
failed: db      '0', 13, 10, 0
        align   4
buf1:   times 512 db 0
buf2:   times 512 db 0
client_sg: dd   1, buf2                  ; BlockDev count in blocks, then address
qdcb:   times 130h db 0
qiops:  times 31 * IOP_size db 0
