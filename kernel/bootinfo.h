/* SPDX-License-Identifier: GPL-2.0-or-later
 * Boot information passed by W98RW.COM (layout must match loader/w98rw.asm). */
#ifndef BOOTINFO_H
#define BOOTINFO_H
#include "types.h"
#define BOOTINFO_MAGIC 0x57393852u
#define BOOT_MAX_VXD 8
struct bootinfo {
    u32 magic;
    u32 ext_kb;         /* where memory ends, KiB above 1 MiB */
    u32 conv_kb;        /* conventional memory, KiB (INT 12h) */
    u32 kernel_phys;
    u32 kernel_size;
    u16 rm_cs, rm_ip;   /* where DOS continues, in V86 mode */
    u16 rm_ss, rm_sp;
    u16 rm_ds;
    u8 testmode;
    u8 has_cpuid;
    u32 cpu_sig;
    u32 cpu_features;
    u16 stub_seg, stub_off, stub_len;   /* resident area for V86 call stubs */
    u16 sda_seg, sda_off;               /* DOS swappable data area (0 if none) */
    u16 sda_always;                     /* bytes of it swapped per task */
    u16 sda_indos;                      /* bytes to swap while inside DOS */
    u16 lol_seg, lol_off;               /* DOS List of Lists (INT 21h 52h) */
    u32 load_end;                       /* end of what the loader put above 1 MiB */
    u32 vxd_count;
    struct bootvxd {
        u32 phys, size;                 /* file image, page aligned */
        char name[13];
        u8 pad[3];
    } vxd[BOOT_MAX_VXD];
    u16 gv86_seg, gv86_off, gv86_len;   /* resident pool for VxD global V86 data */
    u16 temp_seg;                       /* 32 KiB of loader memory, free after init */
    u16 kpath_seg, kpath_off;           /* full path of W98RW.SYS (loader memory) */
    u16 xlat_seg, xlat_off, xlat_len;   /* resident V86MMGR translation buffer */
    u32 reg_phys[2], reg_size[2];       /* SYSTEM.DAT, USER.DAT (size 0: none) */
    u32 low_kb;                         /* not 0: memory stops this many KiB above 1 MiB
                                         * and goes on at 16 MiB (INT 15h E801h) */
    u16 upcase_seg, upcase_off;         /* DOS upper case table for 80h..FFh (0: none) */
    u32 nbios;                          /* BIOS hard disks in bdisk */
    struct biosdisk {
        u8 unit, read;                  /* read: sector 0 could be read, sum is its checksum */
        u16 cyls;
        u8 heads, spt;                  /* INT 13h AH=08h */
        u16 pad;
        u32 sum;                        /* sum = rol(sum, 1) + each dword of sector 0 */
    } PACKED bdisk[4];
    u32 serial[26];                     /* volume serial numbers of A:..Z: (INT 21h 6900h), 0 unknown */
    u32 font8, font8hi, font14, font16; /* the video BIOS's fonts (INT 10h AX=1130h), seg:off, 0 unknown */
    u16 emm_seg;                        /* 64 resident bytes for EMS's device header (ems.c) */
    u16 apm_ver;                        /* APM BIOS version (BCD), 0: no 32-bit interface (apm.c) */
    u16 apm_flags;                      /* INT 15h AX=5300h CX */
    u16 apm_cs32, apm_cs16, apm_ds;     /* AX=5303h: real-mode segments of the 32-bit interface */
    u32 apm_entry;                      /* and the offset of its entry point */
    u16 dos_cds;                        /* CD-ROM drives a DOS driver serves (INT 2Fh AX=1500h) */
    u8 fd_image, pad2;                  /* the BIOS's drive A: is an image (El Torito, INT 13h AX=4B01h) */
} PACKED;
extern struct bootinfo boot;
extern struct bootinfo *boot_src;  /* the loader's own copy, until VM 1 runs */
#endif
