; MBR.BIN - the master boot record of the system disk (build/system.img)
;
; The BIOS loads it to 0000:7C00 with the boot drive in DL. It moves itself
; to 0000:0600, finds the active partition, reads that partition's first
; sector (the FreeDOS FAT16 boot sector) to 0000:7C00 and jumps to it with
; DL = the drive and DS:SI = the partition entry, as DOS's MBR does.
;
; The partition is found by its LBA start; the CHS fields of the table are
; not used, because a CF or SD card in an IDE adapter gets whatever
; geometry the laptop's BIOS makes up for it, which the image cannot know.
; The sector is read with the INT 13h extensions when the BIOS has them,
; otherwise by CHS from the geometry INT 13h AH=08h reports. Before the
; jump the boot sector's BPB gets the same geometry (sectors per track,
; heads) and the partition's start (hidden sectors): the FreeDOS boot
; sector reads by CHS from the BPB on a BIOS without the extensions.
;
; With -DSETUP it is the boot record of the setup medium (SETUPMBR.BIN,
; scripts/mksetup.sh). A BIOS that starts it from a CD shows the disk image
; on the disc as drive 80h. Some of them (Award's for the ASUS TX97) answer
; the extended read without the image's data. So this record reads the boot
; sector by CHS, then again with the extensions, and when the two differ, a
; small INT 13h handler at the top of conventional memory refuses the
; extensions for 80h: the boot sector, FreeDOS and SETUP then read by CHS.
; The handler is not there on other BIOSes, because one with a virus check
; (Trend ChipAwayVirus) takes it for a boot virus.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     386
        bits    16
        org     0600h

BOOT    equ     7C00h
TEMP    equ     1000h                   ; -DSETUP: a second copy of the sector
PTABLE  equ     0600h + 1BEh

start:
        cli
        xor     ax, ax
        mov     ss, ax
        mov     sp, BOOT
        mov     ds, ax
        mov     es, ax
        sti
        cld
        mov     si, BOOT
        mov     di, 0600h
        mov     cx, 256
        rep     movsw
        jmp     0:main

main:
        mov     [drive], dl
        mov     si, PTABLE
        mov     cx, 4
.find:  cmp     byte [si], 80h
        je      .found
        add     si, 16
        loop    .find
        mov     si, msg_noact
        jmp     fail
.found:
        mov     [part], si
        mov     eax, [si + 8]
        mov     [dap_lba], eax

        ; the BIOS's geometry for this drive (kept for the BPB and CHS)
        mov     ah, 08h
        mov     dl, [drive]
        xor     di, di
        int     13h
        jc      .nogeo
        and     cx, 3Fh
        jz      .nogeo
        mov     [spt], cx
        movzx   dx, dh
        inc     dx
        mov     [heads], dx
.nogeo:
        mov     bp, 4                   ; tries
.retry:
%ifdef CHSONLY                          ; the test of a BIOS without them
        jmp     .chs                    ; (scripts/test-qemu.sh)
%endif
%ifndef SETUP
        ; INT 13h extensions
        mov     ah, 41h
        mov     bx, 55AAh
        mov     dl, [drive]
        int     13h
        jc      .chs
        cmp     bx, 0AA55h
        jne     .chs
        test    cl, 1
        jz      .chs
        mov     si, dap
        mov     ah, 42h
        mov     dl, [drive]
        int     13h
        jnc     .read
        jmp     .again
%endif
.chs:
        mov     bx, [spt]
        test    bx, bx
        jz      .rderr
        mov     eax, [dap_lba]
        xor     edx, edx
        movzx   ebx, bx
        div     ebx                     ; eax = track, dx = sector - 1
        mov     cl, dl
        inc     cl
        xor     edx, edx
        movzx   ebx, word [heads]
        div     ebx                     ; eax = cylinder, dx = head
        cmp     eax, 1023
        ja      .rderr
        mov     dh, dl
        mov     ch, al
        shl     ah, 6
        or      cl, ah
        mov     dl, [drive]
        mov     bx, BOOT
        mov     ax, 0201h
        int     13h
        jnc     .read
.again:
        xor     ah, ah                  ; reset and try again
        mov     dl, [drive]
        int     13h
        dec     bp
        jnz     .retry
.rderr:
        mov     si, msg_read
        jmp     fail

.read:
        cmp     word [BOOT + 510], 0AA55h
        jne     .nosys
%ifdef SETUP
        call    check_ext
%endif
        mov     ax, [spt]               ; the BPB gets the BIOS's geometry
        test    ax, ax
        jz      .hidden
        mov     [BOOT + 18h], ax
        mov     ax, [heads]
        mov     [BOOT + 1Ah], ax
.hidden:
        mov     eax, [dap_lba]
        mov     [BOOT + 1Ch], eax
        mov     si, [part]
        mov     dl, [drive]
        jmp     0:BOOT
.nosys:
        mov     si, msg_nosys

fail:   lodsb
        test    al, al
        jz      .halt
        mov     ah, 0Eh
        mov     bx, 7
        int     10h
        jmp     fail
.halt:  sti
        hlt
        jmp     .halt

%ifdef SETUP
; the same sector with the extensions; without them (carry, or no BX = AA55h)
; nothing would use them
check_ext:
        mov     ah, 41h
        mov     bx, 55AAh
        mov     dl, [drive]
        int     13h
        jc      .ok
        cmp     bx, 0AA55h
        jne     .ok
        mov     word [dap + 4], TEMP
        mov     si, dap
        mov     ah, 42h
        mov     dl, [drive]
        int     13h
        jc      .hook
        mov     si, TEMP
        mov     di, BOOT
        mov     cx, 256
        repe    cmpsw
        je      .ok
.hook:  dec     word [413h]             ; 1 KiB off the top
        mov     ax, [413h]
        shl     ax, 6
        mov     es, ax
        mov     si, hook
        xor     di, di
        mov     cx, hook_end - hook
        mov     eax, [13h * 4]
        mov     [hook_old], eax
        rep     movsb
        mov     [13h * 4], cx
        mov     [13h * 4 + 2], es
        mov     es, cx
.ok:    ret

hook:   cmp     dl, 80h
        jne     .pass
        cmp     ah, 41h
        jb      .pass
        cmp     ah, 48h
        ja      .pass
        mov     ah, 1                   ; no such function: carry
        push    bp
        mov     bp, sp
        or      byte [bp + 6], 1
        pop     bp
        iret
.pass:  db      0EAh                    ; jmp far
hook_old dd     0
hook_end:
%endif

%ifdef SETUP                            ; (short of room)
msg_noact db    'No partition', 0
msg_read  db    'Read error', 0
%else
msg_noact db    'No active partition', 0
msg_read  db    'Disk read error', 0
%endif
msg_nosys db    'No boot sector', 0

        align   4
dap:    db      10h, 0
        dw      1                       ; sectors
        dw      BOOT, 0                 ; buffer
dap_lba dd      0, 0
spt     dw      0
heads   dw      0
part    dw      0
drive   db      0

        times   1B8h - ($ - $$) db 0
        dd      'w98r'                  ; disk signature
        dw      0
        times   510 - ($ - $$) db 0     ; the partition table goes here
        dw      0AA55h
