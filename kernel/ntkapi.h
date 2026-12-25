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

#define NTK_API_VERSION 2

/* System_Control message (private range): EDX = struct ntk_kapi *,
 * ESI = struct ntk_devs *. NTKERN loads the WDM modules and starts the
 * devices' drivers; CF set if it could not start any. */
#define W98RW_NTK_START 0x70000000u

/* System_Control message: EDX = struct ntk_kapi *. A VxD links to
 * NTKERN's VxD services: NTKERN keeps the table for them (it may get
 * W98RW_NTK_START later). */
#define W98RW_NTK_SERVICES 0x70000001u

/* System_Control message: EDX = struct ntk_kapi *, ESI = struct ntk_gart *.
 * NTKERN loads the chipset's GART miniport (a PE image that imports
 * PCI.DLL, NTOSKRNL.EXE and HAL.DLL, as Windows 98's PCI.VXD loads it)
 * and returns its entry points; kernel/gart.c calls them. CF set if the
 * miniport did not load. */
#define W98RW_NTK_GART 0x70000002u

/* The GART miniport interface of the Windows 98 DDK (pci.h, gart.h):
 * every function is cdecl and takes the handle and the miniport's
 * reference data first. */
struct ntk_gart {
    const char *path;               /* in: the file the registry names */
    unsigned entry;                 /* out: DriverEntry */
    unsigned init, exit, reset, reserve, map, flush, unmap, free_;   /* out: PCIMP_GART* */
};

#define NTK_MAX_RES 8
struct ntk_dev {
    char id[96];                    /* PCI\VEN_v&DEV_d&SUBSYS_s&REV_r\BUS_b&DEV_d&FUNC_f */
    char hwkey[96];                 /* the device's key under HKLM\Enum (the same) */
    char swkey[64];                 /* its driver key under HKLM\System\CurrentControlSet\Services\Class */
    unsigned node;                  /* CONFIGMG device node */
    unsigned bus, dev, fn;          /* PCI address */
    unsigned nio, io_base[NTK_MAX_RES], io_len[NTK_MAX_RES];
    unsigned nmem, mem_base[NTK_MAX_RES], mem_len[NTK_MAX_RES];
    unsigned irq;                   /* 0: none */
};

#define NTK_MAX_DEVS 8
struct ntk_devs {
    unsigned n;
    struct ntk_dev dev[NTK_MAX_DEVS];
};

/* A device call from a Win32 program (vendor API 430h-43Fh, see
 * kernel/ntk.c): the caller's registers; the pointers are linear addresses
 * of the calling process, already checked. */
struct ntk_vcall {
    unsigned fn, ebx, ecx, edx, esi, edi;
    unsigned base;                  /* the caller's DS base: other pointers it passes are base + them */
    unsigned eax;                   /* out: 0 or a Win32 error code */
};

struct ntk_kapi {
    unsigned version, size;
    void (*log)(const char *fmt, ...);              /* the kernel log: %s %x %u %d %p %c */
    void (*panic)(const char *fmt, ...);
    /* the kernel heap (nonpaged, as all kernel memory here) */
    void *(*alloc)(unsigned n, int zero);
    int (*free)(void *p);
    /* n physically contiguous pages below `below` (0: anywhere) aligned
     * to align pages: linear address, *phys its physical one; 0 if none */
    unsigned (*pages)(unsigned n, unsigned below, unsigned align, unsigned *phys);
    void (*pages_free)(unsigned lin, unsigned n);
    unsigned (*map_device)(unsigned phys, unsigned len);  /* uncached; never unmapped */
    unsigned (*lin2phys)(unsigned lin);                   /* 0xFFFFFFFF if not mapped */
    /* a whole file, read through DOS (only while the system starts):
     * linear address of the pages that hold it, 0 if there is none */
    unsigned (*load_file)(const char *path, unsigned *len);
    const char *(*windir)(void);                    /* "C:\WINDOWS\" */
    const char *(*getenv)(const char *name);        /* the loader's DOS environment */
    unsigned (*ms)(void);                           /* ms since boot */
    uint64_t (*counts)(void);                       /* PIT counts since boot, 1193182 a second */
    unsigned (*pci_read)(unsigned bus, unsigned dev, unsigned fn, unsigned reg);
    void (*pci_write)(unsigned bus, unsigned dev, unsigned fn, unsigned reg, unsigned v);
    /* IRQ irq goes to isr (with interrupts off; ended at the PIC after it
     * returns): 0 if another driver has it */
    int (*irq_take)(unsigned irq, int (*isr)(unsigned irq));
    void (*irq_give)(unsigned irq);
    /* tick runs from IRQ 0 (interrupts off); the timer interrupt comes at
     * least every period_us microseconds while one is asked for (0: none) */
    void (*set_tick)(void (*tick)(void), unsigned period_us);
    void (*set_vcall)(void (*vcall)(struct ntk_vcall *c));
    int (*user_ok)(unsigned lin, unsigned len);     /* mapped memory of the calling program */
    void (*idle)(void);                             /* interrupts on until the next one */
    /* the registry (common/reg.h): keys are struct rkey * */
    void *(*reg_predef)(unsigned hkey);
    void *(*reg_open)(void *k, const char *path, int create);
    void *(*reg_subkey)(void *k, unsigned i);
    void *(*reg_value)(void *k, const char *name);  /* struct rval * */
    void *(*reg_value_at)(void *k, unsigned i);
    int (*reg_set)(void *k, const char *name, unsigned type, const void *data, unsigned len);
    int (*reg_delete_value)(void *k, const char *name);
    int (*reg_delete_key)(void *k);
    /* a ring-0 data selector for base..base+limit (the KPCR's FS) */
    unsigned short (*pcr_selector)(unsigned base, unsigned limit);
    /* the MEMORY_CACHING_TYPE of a physical range, through the variable
     * MTRRs: an NTSTATUS (STATUS_NOT_SUPPORTED without MTRRs) */
    unsigned (*cache_range)(unsigned lo, unsigned hi, unsigned len, unsigned type);
    /* PCI.DLL for GART miniports (kernel/gart.c): the bus and device/
     * function of a handle the kernel gave the miniport, 0 if it is not
     * one; pages for the miniport (PCIPAGE* flags of the DDK's pci.h) */
    int (*gart_handle)(const void *h, unsigned *bus, unsigned *devfn);
    unsigned (*gart_pages)(unsigned n, unsigned align, unsigned flags);
    void (*gart_pages_free)(unsigned lin);
    /* sets a Win32 event by its ring-0 handle (KERNEL32's OpenVxDHandle),
     * as VWIN32's _VWIN32_SetWin32Event; 0 if it is not one */
    int (*w32_event_set)(unsigned h);
};

#endif
