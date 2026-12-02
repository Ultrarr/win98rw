/* SPDX-License-Identifier: GPL-2.0-or-later
 * The kernel's interface for the WDM layer (ntkern/, docs/WDM.md).
 *
 * NTKERN.VXD is a dynamic VxD that the kernel loads only when the registry
 * names a WDM driver for a device that is present (CONFIGMG, at boot). It
 * gets this table of kernel functions with the W98RW_NTK_START control
 * message and hands it on to NTOSKRNL.EXE and HAL.DLL, which it loads. The
 * same header is compiled into the kernel (i686-elf), NTKERN.VXD and the
 * PE modules (mingw): only 32-bit integers and pointers cross it, every
 * function is cdecl and none returns a structure. Our design. */
#ifndef NTKAPI_H
#define NTKAPI_H
#include <stdint.h>

#define NTK_API_VERSION 1

/* System_Control message (private range): EDX = struct ntk_kapi *,
 * ESI = struct ntk_devs *. NTKERN loads the WDM modules and starts the
 * devices' drivers; CF set if it could not start any. */
#define W98RW_NTK_START 0x70000000u

#define NTK_MAX_RES 8
struct ntk_dev {
    char id[96];                    /* PCI\VEN_v&DEV_d&SUBSYS_s&REV_r\BUS_b&DEV_d&FUNC_f */
    char hwkey[96];                 /* the device's key under HKLM\Enum (the same) */
    char swkey[64];                 /* its driver key under HKLM\System\CurrentControlSet\Services\Class */
    uint32_t node;                  /* CONFIGMG device node */
    uint32_t bus, dev, fn;          /* PCI address */
    uint32_t nio, io_base[NTK_MAX_RES], io_len[NTK_MAX_RES];
    uint32_t nmem, mem_base[NTK_MAX_RES], mem_len[NTK_MAX_RES];
    uint32_t irq;                   /* 0: none */
};

#define NTK_MAX_DEVS 8
struct ntk_devs {
    uint32_t n;
    struct ntk_dev dev[NTK_MAX_DEVS];
};

/* A device call from a Win32 program (vendor API 430h-43Fh, see
 * kernel/ntk.c): the caller's registers; the pointers are linear addresses
 * of the calling process, already checked. */
struct ntk_vcall {
    uint32_t fn, ebx, ecx, edx, esi, edi;
    uint32_t base;                  /* the caller's DS base: other pointers it passes are base + them */
    uint32_t eax;                   /* out: 0 or a Win32 error code */
};

struct ntk_kapi {
    uint32_t version, size;
    void (*log)(const char *fmt, ...);              /* the kernel log: %s %x %u %d %p %c */
    void (*panic)(const char *fmt, ...);
    /* the kernel heap (nonpaged, as all kernel memory here) */
    void *(*alloc)(uint32_t n, int zero);
    int (*free)(void *p);
    /* n physically contiguous pages below `below` (0: anywhere) aligned
     * to align pages: linear address, *phys its physical one; 0 if none */
    uint32_t (*pages)(uint32_t n, uint32_t below, uint32_t align, uint32_t *phys);
    void (*pages_free)(uint32_t lin, uint32_t n);
    uint32_t (*map_device)(uint32_t phys, uint32_t len);  /* uncached; never unmapped */
    uint32_t (*lin2phys)(uint32_t lin);                   /* 0xFFFFFFFF if not mapped */
    /* a whole file, read through DOS (only while the system starts):
     * linear address of the pages that hold it, 0 if there is none */
    uint32_t (*load_file)(const char *path, uint32_t *len);
    const char *(*windir)(void);                    /* "C:\WINDOWS\" */
    const char *(*getenv)(const char *name);        /* the loader's DOS environment */
    uint32_t (*ms)(void);                           /* ms since boot */
    uint64_t (*counts)(void);                       /* PIT counts since boot, 1193182 a second */
    uint32_t (*pci_read)(uint32_t bus, uint32_t dev, uint32_t fn, uint32_t reg);
    void (*pci_write)(uint32_t bus, uint32_t dev, uint32_t fn, uint32_t reg, uint32_t v);
    /* IRQ irq goes to isr (with interrupts off; ended at the PIC after it
     * returns): 0 if another driver has it */
    int (*irq_take)(uint32_t irq, int (*isr)(uint32_t irq));
    void (*irq_give)(uint32_t irq);
    /* tick runs from IRQ 0 (interrupts off); the timer interrupt comes at
     * least every period_us microseconds while one is asked for (0: none) */
    void (*set_tick)(void (*tick)(void), uint32_t period_us);
    void (*set_vcall)(void (*vcall)(struct ntk_vcall *c));
    int (*user_ok)(uint32_t lin, uint32_t len);     /* mapped memory of the calling program */
    void (*idle)(void);                             /* interrupts on until the next one */
    /* the registry (common/reg.h): keys are struct rkey * */
    void *(*reg_predef)(uint32_t hkey);
    void *(*reg_open)(void *k, const char *path, int create);
    void *(*reg_subkey)(void *k, uint32_t i);
    void *(*reg_value)(void *k, const char *name);  /* struct rval * */
    void *(*reg_value_at)(void *k, uint32_t i);
    int (*reg_set)(void *k, const char *name, uint32_t type, const void *data, uint32_t len);
    int (*reg_delete_value)(void *k, const char *name);
    int (*reg_delete_key)(void *k);
    /* a ring-0 data selector for base..base+limit (the KPCR's FS) */
    uint16_t (*pcr_selector)(uint32_t base, uint32_t limit);
};

#endif
