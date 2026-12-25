/* SPDX-License-Identifier: GPL-2.0-or-later
 * VCDFSD (device 41h), the static half of Windows 98's CD-ROM file system:
 * it stays loaded, while CDFS.VXD comes and goes with the CD-ROM drivers.
 * It owns a block of shared data (service 1) and forwards file system
 * mounts, INT 2Fh, system control messages and calls of the DOS device
 * driver to the functions CDFS registers (service 2). Written from
 * docs/cleanroom/isofs.md, "VCDFSD: the shared data" and "VCDFSD: the
 * registered functions". */
#include <stddef.h>
#include "ifs.h"
#include "ifsfsd.h"
#include "vmmint.h"

struct ddb vcdfsd_ddb = { .req_device = 0x41, .name = "VCDFSD  " };
static u32 vcdfsd_tab[4];

/* What CDFS passes to service 2 */
struct cdfuncs {
    u32 link;
    u16 size, version;              /* 20h, 2 */
    u32 query;                      /* cdecl (0, this): 0 if it may be registered */
    u32 mount;                      /* cdecl (IOREQ): IR_FSD_MOUNT for a CD-ROM volume */
    u32 control;                    /* a DDB's control procedure */
    u32 int2f;                      /* a V86 interrupt hook */
    u32 strategy, interrupt;        /* V86 call backs of the DOS driver */
};
_Static_assert(sizeof(struct cdfuncs) == 0x20, "VCDFSD function block");

struct cddrive {
    u8 unit, mark;                  /* CDFS sets these for its drives */
    u32 header;                     /* the drive's DOS device header, segment:offset */
} __attribute__((packed));

/* Service 1's data: other VxDs keep its address and CDFS writes to it */
static struct cdinfo {
    u16 version, size, flags, hdr_size, rm_drives, mscdex_version;
    u32 header;                     /* our DOS device header, segment:offset */
    u32 funcs;                      /* struct cdfuncs, ours if nobody registered */
    struct cddrive drive[26];
    u32 stats[4];                   /* CDFS counts its reads here */
} __attribute__((packed)) info;
_Static_assert(sizeof info == 0xC0 && offsetof(struct cdinfo, funcs) == 0x10 &&
               offsetof(struct cdinfo, drive) == 0x14, "VCDFSD shared data");

#define CDI_INIT 1
#define CDF_VERSION 2
#define HDR_SIZE 0x22
#define HDR_STRATEGY 0x16
#define HDR_INTERRUPT 0x1B

static struct cdfuncs none;         /* the block while no file system is registered */

static struct cdfuncs *funcs(void)
{
    return info.funcs != (u32)&none ? (struct cdfuncs *)info.funcs : NULL;
}

/* Hand a call over with its registers, and its registers and carry back.
 * with_block: EAX is the address of the function block. */
static void forward(struct sregs *f, u32 proc, int with_block)
{
    struct cregs c = { with_block ? info.funcs : f->eax, f->ebx, f->ecx, f->edx, f->esi, f->edi, f->ebp };
    u32 fl = vmm_call(proc, &c);
    f->eax = c.eax;
    f->ebx = c.ebx;
    f->ecx = c.ecx;
    f->edx = c.edx;
    f->esi = c.esi;
    f->edi = c.edi;
    SETF(f, EFL_CF, fl & EFL_CF);
}

static void s_control(struct sregs *f)
{
    struct cdfuncs *t = funcs();
    f->eflags &= ~EFL_CF;
    if (t)
        forward(f, t->control, 0);
}

static void s_int2f(struct sregs *f)
{
    struct cdfuncs *t = funcs();
    f->eflags |= EFL_CF;            /* not taken: the next hook, then DOS */
    if (t)
        forward(f, t->int2f, 1);
}

/* The DOS driver's entries: CDFS returns to the caller itself; without
 * it the VMM does (v86cb_entry) */
static void s_strategy(struct sregs *f)
{
    struct cdfuncs *t = funcs();
    if (t)
        forward(f, t->strategy, 1);
}

static void s_interrupt(struct sregs *f)
{
    struct cdfuncs *t = funcs();
    if (t)
        forward(f, t->interrupt, 1);
}

static u32 cd_mount(u32 ir)
{
    struct cdfuncs *t = funcs();
    if (!t) {
        ((struct ioreq *)ir)->error = 1;
        return 1;
    }
    u32 r = ((u32 (*)(u32))t->mount)(ir);
    __asm__ volatile("cli; cld" ::: "memory");
    return r;
}

/* The device header DOS programs get from INT 2Fh AX=1501h, in global V86
 * memory, which there is only while the system initialises: made when the
 * first file system asks for the shared data */
static void make_header(void)
{
    static int made;
    static const u8 h[HDR_STRATEGY] = {
        0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0xC8, HDR_STRATEGY, 0, HDR_INTERRUPT, 0,
        'W', '9', '8', 'R', 'W', 'C', 'D', ' ', 0, 0, 0, 0,
    };
    u32 strat, intr;
    if (made++)
        return;
    if (!vmm_v86_callback(vmm_thunk(0x410012, s_strategy), 0, &strat) ||
        !vmm_v86_callback(vmm_thunk(0x410013, s_interrupt), 1, &intr))
        return;
    uptr a = vmm_global_v86(HDR_SIZE);      /* paragraph aligned */
    if (!a)
        return;
    for (u32 i = 0; i < HDR_SIZE; i++)
        poke8(a + i, i < sizeof h ? h[i] : 0);
    poke8(a + HDR_STRATEGY, 0xEA);          /* jmp far to the call back */
    poke32(a + HDR_STRATEGY + 1, strat);
    poke8(a + HDR_INTERRUPT, 0xEA);
    poke32(a + HDR_INTERRUPT + 1, intr);
    info.header = (u32)(a >> 4) << 16;
}

/* ------------------------------------------------------------- services */

static void s_vcdfsd_version(struct sregs *f)
{
    f->eax = 0x0400;
    f->eflags &= ~EFL_CF;
}

static void s_vcdfsd_info(struct sregs *f)
{
    make_header();
    f->eax = (u32)&info;
    f->eflags &= ~EFL_CF;
}

/* Service 2, cdecl: register a file system's functions; 0 if done */
static u32 c_vcdfsd_register(struct cdfuncs *t)
{
    static int hooked;
    if (!t || t->size < sizeof *t || t->version != CDF_VERSION || funcs())
        return 1;
    u32 r = ((u32 (*)(u32, struct cdfuncs *))t->query)(0, t);
    __asm__ volatile("cli; cld" ::: "memory");
    if (r)
        return r;
    if (!hooked) {
        if (!vmm_hook_v86_int(0x2F, vmm_thunk(0x410011, s_int2f)))
            return 1;
        vcdfsd_ddb.control = vmm_thunk(0x410010, s_control);
        if (!vmm_add_device(&vcdfsd_ddb, NULL))     /* now it gets the control messages */
            kprintf("vcdfsd: no room for its control messages\n");
        ifs_add_fsd((u32)cd_mount, 0x30);           /* before isofs.c */
        hooked = 1;
    }
    info.funcs = (u32)t;
    kprintf("vcdfsd: file system registered, functions at %p\n", t);
    return 0;
}

/* Service 3, cdecl: CDFS calls it as it unloads. CDFS leaves only while the
 * drivers load, before any volume is mounted. */
static u32 c_vcdfsd_deregister(struct cdfuncs *t)
{
    if (!t || t != funcs())
        return 1;
    info.funcs = (u32)&none;
    kprintf("vcdfsd: file system deregistered\n");
    return 0;
}

INIT void vcdfsd_services(void)
{
    static const struct builtin_svc s[] = { { 0, s_vcdfsd_version }, { 1, s_vcdfsd_info } };
    vmm_builtin(&vcdfsd_ddb, vcdfsd_tab, 4, s, 2);
    vcdfsd_tab[2] = (u32)c_vcdfsd_register;
    vcdfsd_tab[3] = (u32)c_vcdfsd_deregister;
    vcdfsd_ddb.init_order = 0x16F00000;
    vcdfsd_ddb.major = 4;
    vcdfsd_ddb.minor = 10;
    none.link = (u32)&none;
    none.size = sizeof none;
    none.version = CDF_VERSION;
    info.version = 4;
    info.size = sizeof info;
    info.flags = CDI_INIT;
    info.hdr_size = HDR_SIZE;
    info.mscdex_version = 0x025F;       /* 2.95 */
    info.funcs = (u32)&none;
}
