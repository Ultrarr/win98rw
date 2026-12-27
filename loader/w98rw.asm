; W98RW.COM - win98rw loader.
;
; Runs from DOS in real mode, the way WIN.COM starts VMM32 in Windows 9x:
;   1. detect the CPU class (386/486/CPUID) and vendor,
;   2. refuse to run under a V86 monitor (EMM386/JemmEx) or XMS driver,
;   3. read the extended memory size from the BIOS and enable A20,
;   4. load W98RW.SYS (the kernel) from its own directory to 1 MiB,
;   5. enter 32-bit protected mode and jump to the kernel.
; The kernel then returns to v86_entry in virtual 8086 mode; from there on
; DOS keeps running as VM 1 under the kernel.
;
; Usage: W98RW [/T] [file.VXD ...]
;   /T  test mode: the kernel logs to the QEMU debug console (port 0E9h),
;       and on failure the loader powers QEMU off through isa-debug-exit
;       (port 0F4h). Never use /T on real hardware.
;   Up to 8 VxD files (static virtual device drivers) are loaded after the
;   kernel, which initialises them before DOS continues.
;
; Exit codes: 0 ok (also: the kernel already runs, loaded by INSTALL=
;             in CONFIG.SYS), 1 CPU older than 386, 2 under another V86 monitor,
;             3 A20 could not be enabled, 5 XMS driver loaded,
;             6 kernel missing or unreadable, 7 not in V86 after the kernel,
;             8 a VxD file is missing or there are too many,
;             9 the CPU is older than the one this build is compiled for.
;
; MIN_CPU (nasm -DMIN_CPU=n, Makefile CPU=...) is the processor the kernel
; and the system DLLs of this build are compiled for (docs/BUILD.md):
;   4  CPU=486   a 486 (EFLAGS.AC)
;   5  CPU=pmmx  CPUID with MMX
;   6  CPU=p2    CPUID with MMX, CMOV and an FPU (so FCMOV and FCOMI too)
; The check uses the CPUID feature bits, not the family: the Crusoe
; reports family 5 but has CMOV.
;
; SPDX-License-Identifier: GPL-2.0-or-later

        cpu     686             ; CPUID/RDTSC are only executed after detection
%ifndef MIN_CPU
%define MIN_CPU 4
%endif
%if MIN_CPU == 6
NEED_FEATURES equ (1 << 23) | (1 << 15) | 1     ; MMX, CMOV, FPU
%elif MIN_CPU == 5
NEED_FEATURES equ 1 << 23                       ; MMX
%elif MIN_CPU != 4
%error MIN_CPU must be 4, 5 or 6
%endif
        bits    16
        org     100h
        jmp     near start
; Resident part: the kernel writes its V86 call stubs here (XMS entry point,
; INT 2Fh hook). W98RW stays resident with just these bytes, as WIN.COM does.
        align   16
v86_stubs:   times 328 db 0
V86_STUBS_LEN equ $ - v86_stubs
; V86MMGR's API translation buffer (DOS calls on behalf of VxDs)
        align   16
xlat_buf:    times 2048 db 0
XLAT_BUF_LEN equ $ - xlat_buf
; EMS: INT 67h's segment starts here, with the device header EMMXXXX0 that
; programs look for at offset 0Ah (the kernel writes it, kernel/ems.c)
        align   16
emm_dev:     times 64 db 0
; Global V86 data areas of VxDs (_Allocate_Global_V86_Data_Area) and of the
; kernel. Last: only the part used by the end of initialisation stays
; resident (the kernel writes that length to bi_gv86_len, v86_entry).
        align   16
v86_pool:    times 16384 db 0
V86_POOL_LEN equ $ - v86_pool
resident_end:

SEL_CODE32 equ 08h
SEL_DATA32 equ 10h
KERNEL_PHYS    equ 100000h
BOOTINFO_MAGIC equ 57393852h
MAX_VXD        equ 8
VXD_PATH       equ 64
VXD_ENTRY      equ 24               ; struct bootvxd

start:
        cld
        call    autoexec_env
        push    cs
        pop     es
        ; ---- command line: /T, /H, and VxD file names ----
        mov     si, 81h
        movzx   cx, byte [80h]
.arg:   jcxz    .argdone
        lodsb
        dec     cx
        cmp     al, ' '
        jbe     .arg
        cmp     al, '/'
        jne     .name
        jcxz    .argdone
        lodsb
        dec     cx
        or      al, 20h
        cmp     al, 'h'                 ; /H: test with a memory hole at 15 MiB
        jne     .nohole
        mov     byte [hole_test], 1
        jmp     .arg
.nohole:
        cmp     al, 't'
        jne     .arg
        mov     byte [testmode], 1
        jmp     .arg
.name:  movzx   bx, byte [nvxd]         ; a VxD file name up to the next blank
        cmp     bx, MAX_VXD
        jb      .room
        mov     byte [vxd_over], 1
        jmp     .skipn
.room:  inc     byte [nvxd]
        imul    di, bx, VXD_PATH
        add     di, vxd_paths
        mov     dx, VXD_PATH - 1
.cpn:   stosb
        dec     dx
        jz      .skipn
        jcxz    .ndone
        lodsb
        dec     cx
        cmp     al, ' '
        ja      .cpn
        jmp     .ndone
.skipn: jcxz    .ndone
        lodsb
        dec     cx
        cmp     al, ' '
        ja      .skipn
.ndone: mov     byte [di], 0
        jmp     .arg
.argdone:
        mov     si, msg_banner
        call    print

        ; ---- 8086/286 check (must run with 16-bit instructions only) ----
        pushf
        pop     ax
        and     ax, 0FFFh               ; clear bits 12-15
        push    ax
        popf
        pushf
        pop     ax
        and     ax, 0F000h
        cmp     ax, 0F000h              ; 8086/8088 sets them all
        je      .no386
        pushf
        pop     ax
        or      ax, 0F000h              ; try to set bits 12-15
        push    ax
        popf
        pushf
        pop     ax
        test    ax, 0F000h              ; 286 in real mode clears them
        jnz     cpu_is_386
.no386:
        mov     si, msg_need386
        mov     al, 1
        jmp     fail

cpu_is_386:
        ; ---- 386 vs 486: can we toggle EFLAGS.AC (bit 18)? ----
        mov     edx, 1 << 18
        call    flag_toggles
        jnz     .is486
        mov     si, msg_cpu386
        call    print
        jmp     cpu_old                 ; every build needs at least a 486
.is486:
        ; ---- CPUID available if EFLAGS.ID (bit 21) toggles ----
        mov     edx, 1 << 21
        call    flag_toggles
        jnz     .cpuid
        mov     si, msg_cpu486
        call    print
        jmp     cpu_done
.cpuid:
        mov     byte [has_cpuid], 1
        xor     eax, eax
        cpuid
        mov     [vendor], ebx
        mov     [vendor+4], edx
        mov     [vendor+8], ecx
        mov     eax, 1
        cpuid
        mov     [cpu_sig], eax
        mov     [cpu_features], edx
        mov     si, msg_cpuid
        call    print
        mov     si, vendor
        call    print
        mov     si, msg_family
        call    print
        mov     eax, [cpu_sig]
        shr     eax, 8
        and     eax, 0Fh
        call    print_dec
        mov     si, msg_model
        call    print
        mov     eax, [cpu_sig]
        shr     eax, 4
        and     eax, 0Fh
        call    print_dec
        mov     si, msg_features
        call    print
        mov     eax, [cpu_features]
        call    print_hex32
        mov     si, msg_crlf
        call    print
cpu_done:
%if MIN_CPU > 4
        cmp     byte [has_cpuid], 0
        je      cpu_old
        mov     eax, [cpu_features]
        and     eax, NEED_FEATURES
        cmp     eax, NEED_FEATURES
        je      cpu_ok
%else
        jmp     cpu_ok
%endif
cpu_old:
        mov     si, msg_oldcpu
        mov     al, 9
        jmp     fail
cpu_ok:

        ; ---- refuse to run under a V86 monitor ----
        smsw    ax
        test    al, 1
        jz      .realmode
        mov     ax, 0D900h              ; our kernel, loaded by CONFIG.SYS
        int     2Fh                     ; (INSTALL=): nothing to do, ok
        cmp     bx, 5739h
        jne     .monitor
        mov     ax, 4C00h               ; not finish: /T must not stop QEMU
        int     21h
.monitor:
        mov     si, msg_v86
        mov     al, 2
        jmp     fail
.realmode:

        ; ---- extended memory size ----
        mov     ax, 0E801h
        int     15h
        jc      .mem88
        test    ax, ax                  ; some BIOSes return the values in CX/DX
        jnz     .e801
        mov     ax, cx
        mov     bx, dx
.e801:  movzx   eax, ax                 ; KiB between 1 and 16 MiB
        movzx   ebx, bx                 ; 64 KiB blocks above 16 MiB
        test    ebx, ebx
        jz      .memok                  ; nothing above: one piece
        cmp     byte [hole_test], 0
        je      .real
        cmp     eax, 3800h
        jbe     .real
        mov     eax, 3800h              ; /H: as if 15 to 16 MiB were not memory
.real:  cmp     eax, 3C00h
        jae     .whole
        ; less than 15 MiB below 16 MiB and more above: a hole (the BIOS
        ; setting "memory hole at 15M" for ISA cards). The kernel gets the
        ; end of memory and where the first piece stops.
        mov     [bi_low_kb], eax
        mov     eax, 3C00h
.whole: shl     ebx, 6
        add     eax, ebx
        jmp     .memok
.mem88: mov     ah, 88h
        int     15h
        movzx   eax, ax
.memok: mov     [ext_kb], eax
        mov     si, msg_extmem
        call    print
        mov     eax, [ext_kb]
        call    print_dec
        mov     si, msg_kib
        call    print

        ; ---- A20 ----
        call    a20_enable
        jnz     .a20on
        mov     si, msg_a20fail
        mov     al, 3
        jmp     fail
.a20on:
        mov     si, msg_a20
        call    print


        ; ---- refuse to run on top of an XMS driver for now ----
        ; (the kernel takes extended memory directly; XMS support comes later)
        mov     ax, 4300h
        int     2Fh
        cmp     al, 80h
        jne     .noxms
        mov     si, msg_xms
        mov     al, 5
        jmp     fail
.noxms:

        ; ---- build the kernel file name from our own path ----
        call    kernel_path
        ; ---- load W98RW.SYS to 1 MiB with INT 15h/87h ----
        mov     ax, cs
        add     ax, 1000h               ; 64 KiB above us: 32 KiB read buffer
        mov     [bufseg], ax
        mov     dx, kpath
        mov     eax, KERNEL_PHYS
        call    load_file
        jnc     .opened
        mov     si, msg_nokernel
        mov     al, 6
        jmp     fail
.opened:
        test    eax, eax
        jnz     .loaded
        mov     si, msg_kreaderr
        mov     al, 6
        jmp     fail
.loaded:
        mov     [kloaded], eax
        mov     si, msg_kloaded
        call    print
        mov     eax, [kloaded]
        call    print_dec
        mov     si, msg_bytes
        call    print

        ; ---- VxD files go after the kernel's .bss (its end is at offset 8) ----
        mov     eax, [kloaded]
        add     eax, KERNEL_PHYS
        cmp     eax, [first8]
        jae     .kend
        mov     eax, [first8]
.kend:  call    set_next
        cmp     byte [vxd_over], 0
        je      .vxds
        mov     si, msg_vxdmany
        mov     al, 8
        jmp     fail
.vxds:  xor     bx, bx
.vxd:   cmp     bl, [nvxd]
        jae     .vxddone
        push    bx
        imul    si, bx, VXD_PATH
        add     si, vxd_paths
        imul    di, bx, VXD_ENTRY
        add     di, bi_vxd
        mov     dx, si
        mov     eax, [next_phys]
        mov     [di], eax               ; phys
        push    si
        push    di
        call    load_file
        pop     di
        pop     si
        jc      .vxdfail
        mov     [di + 4], eax           ; size
        add     eax, [next_phys]
        call    set_next
        mov     bx, si                  ; base name, at most 12 characters
.base:  lodsb
        test    al, al
        jz      .based
        cmp     al, '\'
        je      .sep
        cmp     al, ':'
        jne     .base
.sep:   mov     bx, si
        jmp     .base
.based: mov     si, bx
        add     di, 8
        mov     cx, 12
.cpb:   lodsb
        test    al, al
        jz      .cpbd
        stosb
        loop    .cpb
.cpbd:  mov     si, msg_vxd
        call    print
        mov     si, bx
        call    print
        mov     si, msg_crlf
        call    print
        pop     bx
        inc     bx
        mov     [bi_vxd_count], bx
        jmp     .vxd
.vxdfail:
        pop     bx
        mov     dx, si
        mov     si, msg_vxdfail
        call    print
        mov     si, dx
        call    print
        mov     si, msg_crlf
        mov     al, 8
        jmp     fail
.vxddone:
        ; ---- registry hives next to W98RW.SYS, when there are any ----
        mov     si, regname_sys
        mov     di, bi_reg_phys
        call    load_hive
        mov     si, regname_usr
        mov     di, bi_reg_phys + 4
        call    load_hive
        mov     eax, [next_phys]
        mov     [bi_load_end], eax

        ; ---- conventional memory size ----
        int     12h
        mov     [bi_conv_kb], ax

        ; ---- boot information for the kernel ----
        mov     eax, [ext_kb]
        mov     [bi_ext_kb], eax
        mov     eax, [kloaded]
        mov     [bi_ksize], eax
        mov     al, [testmode]
        mov     [bi_testmode], al
        mov     al, [has_cpuid]
        mov     [bi_has_cpuid], al
        mov     eax, [cpu_sig]
        mov     [bi_cpu_sig], eax
        mov     eax, [cpu_features]
        mov     [bi_cpu_features], eax
        push    ds                      ; DOS swappable data area: current PSP
        mov     ax, 5D06h
        int     21h
        mov     ax, ds
        pop     ds
        jc      .nosda
        mov     [bi_sda_seg], ax
        mov     [bi_sda_off], si
        mov     [bi_sda_always], dx
        mov     [bi_sda_indos], cx
.nosda:
        push    es                      ; List of Lists: MCB chain, CDS
        mov     ah, 52h
        int     21h
        mov     [bi_lol_seg], es
        mov     [bi_lol_off], bx
        pop     es
        call    disk_info
        call    font_info
        call    apm_info
        mov     word [bi_stub_off], v86_stubs
        mov     word [bi_stub_len], V86_STUBS_LEN
        mov     ax, cs
        mov     [bi_stub_seg], ax
        mov     [bi_gv86_seg], ax
        mov     [bi_kpath_seg], ax
        mov     [bi_xlat_seg], ax
        add     ax, (emm_dev - $$ + 100h) >> 4
        mov     [bi_emm_seg], ax
        mov     ax, [bufseg]
        mov     [bi_temp_seg], ax
        mov     ax, cs
        mov     [bi_rm_cs], ax
        mov     [bi_rm_ds], ax
        mov     [bi_rm_ss], ax
        mov     word [bi_rm_ip], v86_entry
        mov     [bi_rm_sp], sp

        xor     eax, eax
        mov     ax, cs
        shl     eax, 4
        mov     ebx, eax
        add     ebx, gdt
        mov     [gdtr+2], ebx
        mov     ebx, eax
        add     ebx, pm32_entry
        mov     [pm32_ptr], ebx
        add     eax, bootinfo
        mov     [bootinfo_lin], eax

        ; ---- enter protected mode and jump to the kernel ----
        ; A20 again: the BIOS calls since the first check (INT 15h/87h for
        ; every chunk of the kernel and the VxDs, INT 13h) may have turned it
        ; off. VirtualBox's BIOS does, and the kernel then finds its page
        ; tables above 1 MiB aliased to low memory: a triple fault right
        ; after paging is on.
        call    a20_enable
        jnz     .a20pm
        mov     si, msg_a20fail
        mov     al, 3
        jmp     fail
.a20pm:
        mov     si, msg_jump
        call    print
        mov     ebx, [bootinfo_lin]
        cli
        in      al, 70h
        or      al, 80h                 ; NMI off until the kernel has an IDT
        out     70h, al
        lgdt    [gdtr]
        lidt    [idt_pm]
        mov     eax, cr0
        or      al, 1
        mov     cr0, eax
        jmp     dword far [pm32_ptr]

        bits    32
pm32_entry:
        mov     ax, SEL_DATA32
        mov     ds, ax
        mov     es, ax
        mov     fs, ax
        mov     gs, ax
        mov     ss, ax
        ; SS is flat now: turn SP into the linear address of our own stack
        ; (CS * 16 + SP = EBX - bootinfo + SP). With ESP = SP alone, a push
        ; would land at 0000:FFxx, in the middle of whatever DOS keeps
        ; there (FreeDOS's code, with a hard disk attached).
        movzx   esp, sp
        add     esp, ebx
        sub     esp, bootinfo
        mov     eax, BOOTINFO_MAGIC     ; EBX = linear address of bootinfo
        jmp     SEL_CODE32:KERNEL_PHYS

        bits    16
; The APM BIOS (INT 15h AH=53h, docs/cleanroom/apm.md): when it has a
; 32-bit protected-mode interface, any interface DOS left connected (an
; APM driver such as FDAPM) is disconnected and the 32-bit one connected;
; the kernel calls it from then on (kernel/apm.c). Nothing found: version 0.
apm_info:
        mov     ax, 5300h
        xor     bx, bx
        int     15h
        jc      .none
        cmp     bx, 504Dh               ; "PM"
        jne     .none
        test    cl, 2                   ; 32-bit protected mode supported
        jz      .none
        cmp     ax, 0100h
        jb      .none
        mov     [bi_apm_ver], ax
        mov     [bi_apm_flags], cx
        mov     ax, 5304h               ; disconnect (an error: none was connected)
        xor     bx, bx
        int     15h
        mov     ax, 5303h
        xor     bx, bx
        xor     esi, esi
        xor     edi, edi
        int     15h
        jc      .none
        mov     [bi_apm_cs32], ax
        mov     [bi_apm_entry], ebx
        mov     [bi_apm_cs16], cx
        mov     [bi_apm_ds], dx
        ret
.none:  mov     word [bi_apm_ver], 0
        ret

; What the kernel's own disk driver needs from DOS and the BIOS
; (kernel/kfs.c, docs/cleanroom/disk.md): DOS writes out and forgets its
; disk buffers (from now on the kernel reads and writes the hard disks);
; the code page's upper case table; the volume serial number of drives
; C: to Z:; the geometry and a checksum of sector 0 of each BIOS hard disk,
; so the kernel can tell which ATA drive is which BIOS unit; whether DOS
; has a CD-ROM driver of its own (MSCDEX's installation check).
disk_info:
        mov     ax, 1500h
        xor     bx, bx
        int     2Fh
        mov     [bi_dos_cds], bx
        mov     ah, 0Dh
        int     21h
        push    es
        push    cs
        pop     es
        mov     ax, 6502h
        mov     bx, -1
        mov     dx, -1
        mov     cx, 5
        mov     di, numbuf
        int     21h
        jc      .noup
        cmp     byte [numbuf], 2
        jne     .noup
        mov     ax, [numbuf + 1]
        add     ax, 2                   ; past the table's length word
        mov     [bi_upcase_off], ax
        mov     ax, [numbuf + 3]
        mov     [bi_upcase_seg], ax
.noup:  mov     es, [bufseg]
        mov     bl, 3                   ; C:
.ser:   push    bx
        push    ds
        mov     bh, 0
        mov     ax, 6900h
        mov     ds, [bufseg]
        xor     dx, dx
        int     21h
        pop     ds
        pop     bx
        jc      .sernext
        mov     eax, [es:2]
        movzx   si, bl
        shl     si, 2
        mov     [bi_serial - 4 + si], eax   ; BL: 1 = A:
.sernext:
        inc     bl
        cmp     bl, 27
        jb      .ser
        mov     ax, 4B01h               ; is A: the diskette image of a boot CD? (El Torito:
        mov     dl, 0                   ; the specification packet, DS:SI)
        mov     si, numbuf
        mov     byte [si], 13h
        mov     word [si + 1], 0FFh     ; stays so in a BIOS that does not know the call
        push    es
        int     13h
        pop     es
        jc      .noimg
        mov     al, [numbuf + 1]        ; the kind of image: 1 to 3 a diskette
        and     al, 0Fh
        dec     al
        cmp     al, 3
        adc     byte [bi_fd_image], 0
.noimg: mov     dl, 80h
.bd:    cmp     dword [bi_nbios], 4
        jae     .bddone
        push    dx
        push    es
        mov     ah, 08h
        xor     di, di
        int     13h
        pop     es
        pop     ax                      ; AL = the unit
        jc      .bddone
        test    dl, dl
        jz      .bddone
        cmp     al, 80h
        jne     .bdcount
        add     dl, 80h
        mov     [bd_end], dl            ; units 80h .. 80h + number of disks - 1
.bdcount:
        mov     si, [bi_nbios]
        imul    si, si, 12
        add     si, bi_bdisk
        mov     [si], al
        mov     bl, cl
        and     bl, 3Fh
        mov     [si + 5], bl            ; sectors per track
        inc     dh
        mov     [si + 4], dh            ; heads
        mov     bl, cl
        shr     bl, 6
        mov     bh, bl
        mov     bl, ch
        inc     bx
        mov     [si + 2], bx            ; cylinders
        push    ax
        push    si
        mov     dl, al
        mov     ax, 0201h               ; sector 0 into our buffer
        mov     cx, 1
        mov     dh, 0
        xor     bx, bx
        int     13h
        pop     si
        pop     dx
        jc      .bdnext
        xor     eax, eax
        xor     bx, bx
.ck:    rol     eax, 1
        add     eax, [es:bx]
        add     bx, 4
        cmp     bx, 512
        jb      .ck
        mov     [si + 8], eax
        mov     byte [si + 1], 1
.bdnext:
        inc     dword [bi_nbios]
        inc     dl
        cmp     dl, [bd_end]
        jb      .bd
.bddone:
        pop     es
        ret

; The video BIOS's character fonts (INT 10h AX=1130h): the kernel draws
; characters with them for DOS windows in graphics modes (kernel/vvga.c).
font_info:
        push    es
        push    bp
        mov     si, font_kinds
        mov     di, bi_font8
.next:  mov     bh, [si]
        push    si
        push    di
        mov     ax, 1130h
        xor     bp, bp
        push    ds
        pop     es
        int     10h
        mov     ax, es
        pop     di
        pop     si
        mov     cx, ds
        cmp     ax, cx
        jne     .got
        test    bp, bp
        jz      .skip                   ; not answered
.got:   mov     [di], bp
        mov     [di + 2], ax
.skip:  add     di, 4
        inc     si
        cmp     si, font_kinds + 4
        jb      .next
        pop     bp
        pop     es
        ret
font_kinds      db 3, 4, 2, 6           ; 8x8 0-127, 8x8 128-255, 8x14, 8x16

; The kernel returns here in virtual 8086 mode: CS = DS = SS = our segment.
v86_entry:
        sti
        mov     si, msg_v86ok
        call    print
        smsw    ax
        test    al, 1
        jnz     .pe
        mov     si, msg_notv86
        call    print
        cmp     byte [aexmade], 0
        je      .exit7
        mov     word [2Ch], 0
.exit7: mov     ax, 4C07h
        int     21h
.pe:    mov     si, msg_done
        call    print
        cmp     byte [aexmade], 0       ; that environment is not kept
        je      .keepenv
        mov     word [2Ch], 0
.keepenv:
        mov     dx, [bi_gv86_len]       ; what the kernel kept of the pool
        add     dx, v86_pool - $$ + 100h + 15
        shr     dx, 4
        mov     ax, 3100h               ; stay resident (stubs); DOS keeps running in VM 1
        int     21h

; INSTALL= in FDCONFIG.SYS starts us before the shell, with an empty
; environment. The kernel reads BLASTER and W98RW_* there at its start
; (vmm_getenv), and AUTOEXEC.BAT is where they are set (SET lines that
; drivers' INFs add too): its plain SET lines become our environment, in
; memory 128 KiB above us, for the kernel's start only (it is given up
; before we stay resident).
ENV_SEG equ 2000h                       ; paragraphs above CS: the file
ENV_OFF equ 8000h                       ; text, then the environment
autoexec_env:
        mov     ax, [2Ch]               ; FreeDOS gives an empty block or none
        test    ax, ax
        jz      .none
        mov     es, ax
        cmp     byte [es:0], 0
        jne     .ret
.none:
        mov     ax, 3305h               ; the boot drive (1 = A:)
        int     21h
        add     dl, 'A' - 1
        mov     [aexname], dl
        mov     ax, 3D00h
        mov     dx, aexname
        int     21h
        jc      .ret
        mov     bx, ax
        mov     ax, cs
        add     ax, ENV_SEG
        push    ds
        mov     ds, ax
        xor     dx, dx
        mov     cx, ENV_OFF - 1
        mov     ah, 3Fh
        int     21h
        jnc     .read
        xor     ax, ax
.read:  mov     si, ax
        mov     byte [si], 0            ; the text ends with a zero
        mov     ah, 3Eh
        int     21h
        push    ds
        pop     es
        xor     si, si
        mov     di, ENV_OFF
.line:  lodsb                           ; blanks and @ before the command
        cmp     al, ' '
        je      .line
        cmp     al, 9
        je      .line
        cmp     al, '@'
        je      .line
        dec     si
        mov     ax, [si]
        or      ax, 2020h
        cmp     ax, 'se'
        jne     .skip
        mov     al, [si + 2]
        or      al, 20h
        cmp     al, 't'
        jne     .skip
        cmp     byte [si + 3], ' '
        jne     .skip
        add     si, 4
.blank: lodsb
        cmp     al, ' '
        je      .blank
        dec     si
        mov     bx, di                  ; this entry, if it is taken back
.name:  cmp     di, 0FF00h
        jae     .back
        lodsb
        cmp     al, '='
        je      .eq
        cmp     al, 13
        jbe     .back                   ; 0, line ends, controls: no '='
        cmp     al, '%'
        je      .back                   ; no %VARIABLE% expansion
        cmp     al, 'a'
        jb      .up
        cmp     al, 'z'
        ja      .up
        sub     al, 20h
.up:    stosb
        jmp     .name
.eq:    cmp     di, bx
        je      .back                   ; no name
        stosb
.val:   cmp     di, 0FF00h
        jae     .back
        lodsb
        cmp     al, '%'
        je      .back
        cmp     al, 13
        jbe     .vend
        stosb
        jmp     .val
.vend:  dec     si
        cmp     byte [di - 1], '='
        je      .back                   ; SET X= clears X
        mov     al, 0
        stosb
        jmp     .skip
.back:  mov     di, bx
.skip:  lodsb                           ; to the next line
        test    al, al
        jz      .done
        cmp     al, 10
        jne     .skip
        jmp     .line
.done:  xor     ax, ax                  ; end of the list, no strings
        stosb                           ; after it, an empty program path
        stosw
        stosb
        pop     ds
        mov     ax, cs
        add     ax, ENV_SEG + (ENV_OFF >> 4)
        mov     [2Ch], ax
        mov     byte [aexmade], 1
.ret:   ret

; Builds kpath = directory of this program + "W98RW.SYS" (C:\WINDOWS\
; on the boot drive when the environment does not name it).
kernel_path:
        cmp     word [2Ch], 0           ; no environment: no own path
        jne     .haveenv
.default:
        mov     ah, 33h
        mov     al, 05h                 ; the boot drive (1 = A:)
        int     21h
        add     dl, 'A' - 1
        mov     [kdefault], dl
        mov     si, kdefault
        mov     di, kpath
        push    ds
        pop     es
        jmp     copy_path
.haveenv:
        push    ds
        mov     es, [2Ch]               ; environment segment
        xor     di, di
        xor     al, al
.env:   cmp     byte [es:di], 0         ; find the double zero
        je      .envend
        mov     cx, 0FFFFh
        repne   scasb
        jmp     .env
.envend:
        add     di, 3                   ; skip 0 and the string count word
        mov     si, di
        push    es
        pop     ds
        pop     es                      ; ES = our segment
        push    es
        mov     di, kpath
        call    copy_path
        pop     ds                      ; DS = our segment
        cmp     bx, kpath               ; no path in the environment
        je      .default
        mov     di, bx
        mov     si, kname
        jmp     copy_path

; Copies the string at DS:SI to ES:DI. BX = where its last part begins
; there, after the last separator.
copy_path:
        mov     bx, di
.next:  lodsb
        stosb
        cmp     al, '\'
        je      .sep
        cmp     al, ':'
        jne     .nsep
.sep:   mov     bx, di
.nsep:  test    al, al
        jnz     .next
        ret

; EAX = the end of what was loaded: the next file goes to the page after it.
set_next:
        add     eax, 0FFFh
        and     eax, ~0FFFh
        mov     [next_phys], eax
        ret

; SI = file name, DI = its bi_reg_phys slot (the size goes 8 bytes on).
; Loads the file from the kernel's directory to next_phys; a missing file
; leaves size 0.
load_hive:
        push    di
        push    si
        mov     si, kpath               ; rpath = kernel directory + name
        mov     di, rpath
        call    copy_path
        pop     si
        mov     di, bx
        call    copy_path
        pop     di
        mov     eax, [next_phys]
        mov     [di], eax
        push    di
        mov     dx, rpath
        call    load_file
        pop     di
        jc      .none
        mov     [di + 8], eax           ; size
        add     eax, [next_phys]
        call    set_next
        mov     si, msg_reg
        call    print
        mov     si, rpath
        call    print
        mov     si, msg_crlf
        call    print
        ret
.none:  mov     dword [di], 0
        ret

; DX = file name, EAX = physical destination. Returns CF=0 and EAX = bytes
; read, or CF=1 if the file cannot be opened or read. The first file's
; dword at offset 8 is kept in first8 (the kernel's end).
load_file:
        mov     [ldest], eax
        mov     dword [lsize], 0
        mov     ax, 3D00h               ; open, read only
        int     21h
        jc      .ret
        mov     [fhandle], ax
.rd:    push    ds
        mov     bx, [fhandle]
        mov     cx, 8000h
        mov     ds, [bufseg]
        xor     dx, dx
        mov     ah, 3Fh
        int     21h
        pop     ds
        jc      .err
        test    ax, ax
        jz      .eof
        mov     [chunk], ax
        cmp     dword [lsize], 0
        jne     .move
        cmp     byte [have8], 0
        jne     .move
        mov     byte [have8], 1
        push    es
        mov     es, [bufseg]
        mov     eax, [es:8]
        mov     [first8], eax
        pop     es
.move:  ; source linear = bufseg * 16, destination = ldest + lsize
        movzx   eax, word [bufseg]
        shl     eax, 4
        mov     [mv_src + 2], ax
        shr     eax, 16
        mov     [mv_src + 4], al
        mov     [mv_src + 7], ah
        mov     eax, [lsize]
        add     eax, [ldest]
        mov     [mv_dst + 2], ax
        shr     eax, 16
        mov     [mv_dst + 4], al
        mov     [mv_dst + 7], ah
        mov     cx, [chunk]
        inc     cx
        shr     cx, 1                   ; words
        mov     si, mv_gdt
        mov     ah, 87h
        int     15h
        jc      .err
        movzx   eax, word [chunk]
        add     [lsize], eax
        cmp     word [chunk], 8000h
        je      .rd
.eof:   clc
        jmp     .close
.err:   stc
.close: pushf
        mov     bx, [fhandle]
        mov     ah, 3Eh
        int     21h
        mov     eax, [lsize]
        popf
.ret:   ret

; SI = why it cannot go on, AL = exit code
fail:
        call    print
finish:
        cmp     byte [testmode], 0
        je      .dos
        ; QEMU isa-debug-exit: host exit status = (value << 1) | 1
        out     0F4h, al
.dos:   cmp     byte [aexmade], 0       ; not a DOS block: DOS must not
        je      .exit                   ; free it
        mov     word [2Ch], 0
.exit:  mov     ah, 4Ch
        int     21h

; EDX = an EFLAGS bit (386 and later). ZF clear (NZ) if it can be changed.
; Interrupts are off meanwhile: a BIOS handler that switches modes (SeaBIOS
; with a USB disk) may return with AC clear.
flag_toggles:
        pushfd
        pop     eax
        mov     ecx, eax
        xor     eax, edx
        and     eax, ~(1 << 9)          ; IF, back with the old flags
        push    eax
        popfd
        pushfd
        pop     eax
        push    ecx
        popfd
        xor     eax, ecx
        test    eax, edx
        ret

; Enables A20 if it is off: the BIOS (INT 15h/2401h), port 92h, then the
; keyboard controller. ZF clear (NZ) if A20 is on afterwards.
a20_enable:
        call    a20_check
        jnz     .a20on
        mov     ax, 2401h               ; BIOS method
        int     15h
        call    a20_check
        jnz     .a20on
        in      al, 92h                 ; fast A20 (port 92h)
        test    al, 2
        jnz     .a20kbc
        or      al, 2
        and     al, 0FEh                ; never touch the reset bit
        out     92h, al
        call    a20_check
        jnz     .a20on
.a20kbc:
        call    kbc_wait                ; keyboard controller method
        mov     al, 0D1h
        out     64h, al
        call    kbc_wait
        mov     al, 0DFh
        out     60h, al
        call    kbc_wait
        call    a20_check
        jnz     .a20on
        ret                             ; ZF=1: still off
.a20on:
        ret

; ZF clear (NZ) if A20 is enabled.
a20_check:
        push    ds
        push    es
        xor     ax, ax
        mov     ds, ax
        not     ax
        mov     es, ax                  ; ES = FFFFh
        mov     al, [ds:0500h]
        mov     ah, [es:0510h]
        mov     byte [ds:0500h], 00h
        mov     byte [es:0510h], 0FFh
        cmp     byte [ds:0500h], 0FFh   ; aliased if it changed
        mov     [es:0510h], ah
        mov     [ds:0500h], al
        pop     es
        pop     ds
        ret                             ; ZF=1 means aliased (A20 off)

kbc_wait:
        mov     cx, 0FFFFh
.w:     in      al, 64h
        test    al, 2
        loopnz  .w
        ret

; DS:SI = zero-terminated string. Goes to DOS stdout and, in test mode,
; to the QEMU debug console.
print:
        push    ax
        push    dx
.next:  lodsb
        test    al, al
        jz      .end
        cmp     byte [testmode], 0
        je      .nodbg
        out     0E9h, al
.nodbg: mov     dl, al
        mov     ah, 2
        int     21h
        jmp     .next
.end:   pop     dx
        pop     ax
        ret

; EAX = unsigned value, printed in decimal.
print_dec:
        push    si
        mov     si, numbuf + 11
        mov     byte [si], 0
        mov     ecx, 10
.d:     xor     edx, edx
        div     ecx
        add     dl, '0'
        dec     si
        mov     [si], dl
        test    eax, eax
        jnz     .d
        call    print
        pop     si
        ret

; EAX printed as 8 hex digits.
print_hex32:
        push    si
        mov     si, numbuf
        mov     cx, 8
.h:     rol     eax, 4
        mov     dl, al
        and     dl, 0Fh
        add     dl, '0'
        cmp     dl, '9'
        jbe     .hd
        add     dl, 7
.hd:    mov     [si], dl
        inc     si
        loop    .h
        mov     byte [si], 0
        mov     si, numbuf
        call    print
        pop     si
        ret


; ---------------------------------------------------------------- data
%if MIN_CPU == 6
msg_banner   db 'win98rw loader, Pentium II/III and Crusoe build', 13, 10, 0
msg_oldcpu   db 'This build of win98rw needs a CPU with MMX and CMOV (Pentium II/III, Crusoe).', 13, 10
             db 'Use the Pentium MMX or the 486 build on this computer.', 13, 10, 0
%elif MIN_CPU == 5
msg_banner   db 'win98rw loader, Pentium MMX build', 13, 10, 0
msg_oldcpu   db 'This build of win98rw needs a CPU with MMX (Pentium MMX, K6 or newer).', 13, 10
             db 'Use the 486 build on this computer.', 13, 10, 0
%else
msg_banner   db 'win98rw loader, 486 build', 13, 10, 0
msg_oldcpu   db 'win98rw needs a 486 or newer CPU.', 13, 10, 0
%endif
msg_need386  db 'CPU: 8086/286, a 386 or newer is required', 13, 10, 0
msg_cpu386   db 'CPU: 386 class', 13, 10, 0
msg_cpu486   db 'CPU: 486 class, no CPUID', 13, 10, 0
msg_cpuid    db 'CPU: ', 0
msg_family   db ' family ', 0
msg_model    db ' model ', 0
msg_features db ' features ', 0
msg_crlf     db 13, 10, 0
msg_v86      db 'Running under a V86 monitor (EMM386/JemmEx). Boot without it.', 13, 10, 0
msg_xms      db 'An XMS driver (HIMEM) is loaded. Boot without it for now.', 13, 10, 0
msg_extmem   db 'Extended memory: ', 0
msg_kib      db ' KiB', 13, 10, 0
msg_a20      db 'A20: enabled', 13, 10, 0
msg_a20fail  db 'A20: could not be enabled', 13, 10, 0
aexname      db 'C:\AUTOEXEC.BAT', 0
aexmade      db 0
kdefault     db 'C:\WINDOWS\W98RW.SYS', 0
msg_nokernel db 'Kernel W98RW.SYS not found next to W98RW.COM', 13, 10, 0
msg_kreaderr db 'Kernel W98RW.SYS could not be read', 13, 10, 0
msg_kloaded  db 'Kernel: loaded ', 0
msg_bytes    db ' bytes at 1 MiB', 13, 10, 0
msg_jump     db 'Kernel: starting', 13, 10, 0
msg_v86ok    db 'V86: DOS is now running in VM 1 under the win98rw kernel', 13, 10, 0
msg_notv86   db 'V86: returned, but not in virtual 8086 mode', 13, 10, 0
msg_done     db 'RESULT: PASS', 13, 10, 0
msg_vxd      db 'VxD: loaded ', 0
msg_vxdfail  db 'VxD file not found or unreadable: ', 0
msg_vxdmany  db 'Too many VxD files (at most 8)', 13, 10, 0
kname        db 'W98RW.SYS', 0
regname_sys  db 'SYSTEM.DAT', 0
regname_usr  db 'USER.DAT', 0
msg_reg      db 'Registry: loaded ', 0

testmode     db 0
hole_test    db 0
has_cpuid    db 0
             align 4
vendor       times 12 db 0
             db 0
             align 4
cpu_sig      dd 0
cpu_features dd 0
ext_kb       dd 0
kloaded      dd 0
ldest        dd 0
lsize        dd 0
first8       dd 0
next_phys    dd 0
have8        db 0
nvxd         db 0
vxd_over     db 0
bootinfo_lin dd 0
fhandle      dw 0
bufseg       dw 0
chunk        dw 0
numbuf       times 20 db 0
bd_end       db 81h
kpath        times 128 db 0
rpath        times 128 db 0
vxd_paths    times MAX_VXD * VXD_PATH db 0

; Boot information handed to the kernel (layout: kernel/bootinfo.h).
             align 4
bootinfo:
bi_magic        dd BOOTINFO_MAGIC
bi_ext_kb       dd 0
bi_conv_kb      dd 0
bi_kphys        dd KERNEL_PHYS
bi_ksize        dd 0
bi_rm_cs        dw 0
bi_rm_ip        dw 0
bi_rm_ss        dw 0
bi_rm_sp        dw 0
bi_rm_ds        dw 0
bi_testmode     db 0
bi_has_cpuid    db 0
bi_cpu_sig      dd 0
bi_cpu_features dd 0
bi_stub_seg     dw 0
bi_stub_off     dw 0
bi_stub_len     dw 0
bi_sda_seg      dw 0
bi_sda_off      dw 0
bi_sda_always   dw 0
bi_sda_indos    dw 0
bi_lol_seg      dw 0
bi_lol_off      dw 0
bi_load_end     dd 0
bi_vxd_count    dd 0
bi_vxd          times MAX_VXD * VXD_ENTRY db 0
bi_gv86_seg     dw 0
bi_gv86_off     dw v86_pool
bi_gv86_len     dw V86_POOL_LEN
bi_temp_seg     dw 0
bi_kpath_seg    dw 0
bi_kpath_off    dw kpath
bi_xlat_seg     dw 0
bi_xlat_off     dw xlat_buf
bi_xlat_len     dw XLAT_BUF_LEN
bi_reg_phys     dd 0, 0                 ; SYSTEM.DAT, USER.DAT
bi_reg_size     dd 0, 0
bi_low_kb       dd 0                    ; KiB of memory from 1 MiB up to a hole (0: no hole)
bi_upcase_seg   dw 0                    ; DOS upper case table, 80h..FFh (0: none)
bi_upcase_off   dw 0
bi_nbios        dd 0                    ; BIOS hard disks below
bi_bdisk        times 4 * 12 db 0       ; unit, sector 0 read, cylinders, heads, sectors, -, checksum
bi_serial       times 26 dd 0           ; volume serial numbers of A: .. Z: (0: unknown)
bi_font8        dd 0                    ; the video BIOS's fonts (INT 10h AX=1130h): 8x8 0-127,
bi_font8hi      dd 0                    ; 8x8 128-255, 8x14, 8x16, as seg:off (0: unknown)
bi_font14       dd 0
bi_font16       dd 0
bi_emm_seg      dw 0                    ; EMS device header (resident, 64 bytes at offset 0)
bi_apm_ver      dw 0                    ; APM BIOS version (5300h AX, BCD), 0: no 32-bit APM interface
bi_apm_flags    dw 0                    ; its flags (5300h CX)
bi_apm_cs32     dw 0                    ; 5303h: real-mode segments of the 32-bit code,
bi_apm_cs16     dw 0                    ; the 16-bit code and the data
bi_apm_ds       dw 0
bi_apm_entry    dd 0                    ; offset of the 32-bit entry point
bi_dos_cds      dw 0                    ; CD-ROM drives of DOS's own MSCDEX
bi_fd_image     db 0, 0                 ; 1: INT 13h's drive 0 is the image of a boot CD

; INT 15h/87h block move descriptor table
             align 8
mv_gdt:      dq 0, 0
mv_src:      dw 0FFFFh, 0
             db 0, 93h, 0, 0
mv_dst:      dw 0FFFFh, 0
             db 0, 93h, 0, 0
             dq 0, 0

             align 8
gdt:         dq 0
             dq 00CF9A000000FFFFh       ; 08h code32, flat 4 GiB
             dq 00CF92000000FFFFh       ; 10h data32, flat 4 GiB
gdt_end:
gdtr:        dw gdt_end - gdt - 1
             dd 0
idt_pm:      dw 0
             dd 0
pm32_ptr:    dd 0
             dw SEL_CODE32
