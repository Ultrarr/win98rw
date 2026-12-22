; W16SND.DRV - a minimal Windows 98 style 16-bit wave output driver (an
; MMSYSTEM installable driver) in NE format, written by hand, for the
; automatic tests of WINMM's native driver backend (w32/winmm/drv16.c,
; docs/cleanroom/mmsystem-drivers.md): W98RW_SOUND=native with
; W98RW_DRV16=W16SND.DRV. It has no hardware: its "card" plays at the
; format's byte rate by MMSYSTEM's clock (timeGetTime), and every call
; into wodMessage finishes the headers whose time has come, so SNDTEST's
; and DSTEST's timing checks see a card of the right speed. There is
; nothing to hear.
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16

CODE_AT equ     200h
DATA_AT equ     800h
NONRES_AT equ   0A00h

MAXQ    equ     8                       ; headers queued at once

WHDR_DONE equ   1
WHDR_INQUEUE equ 10h

; ---------------------------------------------------------------- header
        section hdr start=0
        db      'MZ'
        times   3Ah db 0
        dd      ne
ne:     db      'NE', 5, 10
        dw      enttab - ne, enttab_end - enttab
        dd      0
        dw      8301h                   ; DLL, single data
        dw      2                       ; automatic data segment
        dw      400h, 0                 ; heap, stack
        dw      libmain, 1              ; CS:IP
        dd      0                       ; SS:SP
        dw      2, 1                    ; segments, modules
        dw      nonres_end - nonres
        dw      segtab - ne, resnames - ne, resnames - ne
        dw      modref - ne, impnames - ne
        dd      NONRES_AT
        dw      0, 4, 0
        db      2, 0
        dw      0, 0, 0, 030Ah

segtab: dw      CODE_AT >> 4, code_end, 0D50h, code_end
        dw      DATA_AT >> 4, data_end, 0C51h, data_end

resnames:
        db      6, 'W16SND'
        dw      0
        db      10, 'DRIVERPROC'
        dw      1
        db      10, 'WODMESSAGE'
        dw      2
        db      0

modref: dw      mmsystem_name - impnames
impnames:
        db      0
mmsystem_name:
        db      8, 'MMSYSTEM'

; entries: 1 DriverProc, 2 wodMessage
enttab: db      2, 0FFh
        db      3, 0CDh, 3Fh, 1
        dw      driverproc
        db      3, 0CDh, 3Fh, 1
        dw      wodmessage
        db      0
enttab_end:

; --------------------------------------------------------- code segment
        section code start=CODE_AT vstart=0

%macro  prologue 0
        mov     ax, ds
        nop
        inc     bp
        push    bp
        mov     bp, sp
        push    ds
        mov     ds, ax
%endmacro
%macro  epilogue 1
        pop     ds
        pop     bp
        dec     bp
        retf    %1
%endmacro

libmain:
        mov     ax, 1
        retf

; LRESULT DriverProc(DWORD dwDriverID, HDRVR hDriver, UINT msg, LPARAM l1,
; LPARAM l2): DRV_LOAD (1) to DRV_FREE (6) succeed, the rest is not ours
driverproc:
        prologue
        mov     ax, [bp + 14]           ; msg
        dec     ax
        cmp     ax, 6
        mov     ax, 0
        jae     .out
        inc     ax
.out:   xor     dx, dx
        epilogue 16

; DWORD wodMessage(UINT uDeviceID, UINT uMsg, DWORD dwUser, DWORD dwParam1,
; DWORD dwParam2): [bp + 20] device, [bp + 18] message, [bp + 14] user,
; [bp + 10] dwParam1, [bp + 6] dwParam2
wodmessage:
        prologue
        push    si
        push    di
        push    es
        mov     ax, [bp + 18]
        cmp     ax, 100                 ; DRVM_INIT, DRVM_EXIT, DRVM_ENABLE...
        jae     .ok
        cmp     ax, 3
        je      .numdevs
        cmp     ax, 4
        je      .caps
        cmp     ax, 5
        je      .open
        cmp     ax, 6
        je      .ok                     ; WODM_CLOSE
        cmp     ax, 9
        je      .write
        cmp     ax, 10
        je      .pause
        cmp     ax, 11
        je      .restart
        cmp     ax, 12
        je      .reset
        cmp     ax, 13
        je      .getpos
        mov     ax, 8                   ; MMSYSERR_NOTSUPPORTED (PREPARE too)
        jmp     .ret
.ok:    xor     ax, ax
.ret:   xor     dx, dx
        pop     es
        pop     di
        pop     si
        epilogue 16

.numdevs:
        mov     ax, 1
        jmp     .ret

; WODM_GETDEVCAPS: dwParam1 = WAVEOUTCAPS, dwParam2 = its size; or (Plug
; and Play) dwParam1 = MDEVICECAPSEX, dwParam2 = the device node
.caps:  les     di, [bp + 10]
        mov     cx, [bp + 6]
        cmp     dword [bp + 6], 100h
        jb      .capsto
        mov     cx, [es:di]             ; cbSize
        les     di, [es:di + 4]         ; pCaps
.capsto:
        cmp     cx, caps_end - caps
        jbe     .capsn
        mov     cx, caps_end - caps
.capsn: mov     si, caps
        rep     movsb
        jmp     .ok

; WODM_OPEN: dwParam1 = WAVEOPENDESC (hWave, lpFormat, ...), dwParam2 =
; flags (WAVE_FORMAT_QUERY 1), dwUser = where the instance data goes
.open:  les     bx, [bp + 10]
        les     bx, [es:bx + 2]         ; lpFormat
        cmp     word [es:bx], 1         ; WAVE_FORMAT_PCM
        jne     .badfmt
        mov     eax, [es:bx + 8]        ; nAvgBytesPerSec
        or      eax, eax
        jz      .badfmt
        test    byte [bp + 6], 1
        jnz     .ok                     ; a query
        mov     [rate], eax
        call    clear
        les     bx, [bp + 14]
        mov     dword [es:bx], 1        ; the instance (one device, one stream)
        jmp     .ok
.badfmt:
        mov     ax, 32                  ; WAVERR_BADFORMAT
        jmp     .ret

; WODM_WRITE: dwParam1 = the header (prepared by MMSYSTEM)
.write: call    update
        mov     si, [nq]
        cmp     si, MAXQ
        jb      .room
        mov     ax, 11                  ; MMSYSERR_INVALPARAM: our queue is full
        jmp     .ret
.room:  les     bx, [bp + 10]
        and     dword [es:bx + 16], ~WHDR_DONE
        or      dword [es:bx + 16], WHDR_INQUEUE
        mov     eax, [es:bx + 4]        ; dwBufferLength
        add     eax, [queued]
        mov     [queued], eax
        shl     si, 3
        mov     [q + si], bx
        mov     [q + si + 2], es
        mov     [q + si + 4], eax       ; where it ends
        inc     word [nq]
        cmp     byte [started], 0
        jne     .ok
        call    now
        cmp     byte [paused], 0
        je      .from
        mov     eax, [pausedat]         ; paused before the first header
.from:  mov     [start], eax
        mov     byte [started], 1
        jmp     .ok

.pause: call    update
        cmp     byte [paused], 0
        jne     .ok
        call    now
        mov     [pausedat], eax
        mov     byte [paused], 1
        jmp     .ok

.restart:
        cmp     byte [paused], 0
        je      .ok
        call    now
        sub     eax, [pausedat]
        add     [start], eax
        mov     byte [paused], 0
        jmp     .ok

.reset: call    clear
        jmp     .ok

; WODM_GETPOS: dwParam1 = an MMTIME; bytes are what we count in
.getpos:
        call    update
        les     bx, [bp + 10]
        mov     word [es:bx], 4         ; TIME_BYTES
        mov     eax, [played]
        mov     [es:bx + 2], eax
        jmp     .ok

; the queued headers come back done; the stream starts again from 0
clear:  mov     eax, [queued]
        mov     [played], eax
        call    finish
        xor     eax, eax
        mov     [queued], eax
        mov     [played], eax
        mov     [started], al
        mov     [paused], al
        ret

; MMSYSTEM's clock in EAX (ms)
now:    call    0:0FFFFh                ; MMSYSTEM.607 timeGetTime
fix_time equ $ - 4
        shl     edx, 16
        mov     dx, ax
        mov     eax, edx
        ret

; what the "card" has played by now; a starved card waits at the end of
; what it was given (its clock moves on with it)
update: cmp     byte [started], 0
        je      .done
        call    now
        mov     ebx, eax
        cmp     byte [paused], 0
        je      .run
        mov     eax, [pausedat]
.run:   sub     eax, [start]
        mul     dword [rate]
        mov     ecx, 1000
        div     ecx
        cmp     eax, [queued]
        jbe     .set
        mov     eax, [queued]           ; starved
        cmp     byte [paused], 0
        jne     .set
        mov     ecx, 1000
        mul     ecx
        div     dword [rate]
        sub     ebx, eax
        mov     [start], ebx
        mov     eax, [queued]
.set:   mov     [played], eax
        call    finish
.done:  ret

; headers whose end has been played are done, in order
finish: cmp     word [nq], 0
        je      .out
        mov     eax, [q + 4]
        cmp     eax, [played]
        ja      .out
        les     bx, [q]
        and     dword [es:bx + 16], ~WHDR_INQUEUE
        or      dword [es:bx + 16], WHDR_DONE
        dec     word [nq]
        push    ds
        pop     es
        mov     si, q + 8
        mov     di, q
        mov     cx, (MAXQ - 1) * 8 / 2
        rep     movsw
        jmp     finish
.out:   ret
code_end:

        section codereloc follows=code align=1 vstart=0
        dw      (reloc_end - $ - 2) / 8
        db      3, 1                    ; far pointer, import by ordinal
        dw      fix_time, 1, 607        ; MMSYSTEM.607 timeGetTime
reloc_end:

        section data start=DATA_AT vstart=0
        dw      0
        align   4
rate:   dd      0                       ; bytes per second
start:  dd      0                       ; when the first byte played (ms)
pausedat: dd    0
queued: dd      0                       ; bytes written since the open
played: dd      0
nq:     dw      0
started: db     0
paused: db      0
        align   4
q:      times MAXQ dd 0, 0              ; header, where it ends
caps:   dw      0FFh, 1, 100h           ; wMid, wPid, vDriverVersion
.name:  db      'W16SND test wave'
        times   32 - ($ - .name) db 0
        dd      0FFFh                   ; dwFormats: every PCM format
        dw      2                       ; wChannels
        dd      0                       ; dwSupport
caps_end:
data_end:

        section nonres start=NONRES_AT vstart=0
nonres: db      22, 'WAVE: W16SND test wave'
        dw      0
        db      0
nonres_end:
