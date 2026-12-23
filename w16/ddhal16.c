/* The 16-bit side of DirectDraw that a Windows 98 display driver talks
 * to: the three functions DirectDraw hands the driver with the
 * DDNEWCALLBACKFNS escape (DDHAL_SetInfo, DDHAL_VidMemAlloc,
 * DDHAL_VidMemFree, as DDRAW16.DLL provides them on Windows 98), as a
 * private built-in module "W16DDHAL". SetInfo takes the driver's
 * DDHALINFO (16:16 pointers to its callback tables, heaps, modes and
 * FOURCC codes) and keeps a flat copy that DDRAW.DLL reads with
 * W16_DDHalInfo. Specification: docs/cleanroom/ddhal.md.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "w16.h"

#define A(f, o) arg_w(f, o)
#define D(f, o) arg_d(f, o)

/* DDHALINFO (ddrawi.h), 32-bit offsets; a 16-bit driver's copy has the
 * same layout with 16:16 pointers */
#define HI_SIZE 0
#define HI_CALLBACKS 4
#define HI_SURFCALLBACKS 8
#define HI_PALCALLBACKS 12
#define HI_VMI 16
#define HI_VMI_NUMHEAPS (HI_VMI + 72)
#define HI_VMI_HEAPS (HI_VMI + 76)
#define HI_FOURCC 424
#define HI_CAPS 96
#define HI_NUMFOURCC (HI_CAPS + 76)            /* ddCaps.dwNumFourCCCodes */
#define HI_NUMMODES 428
#define HI_MODES 432
#define HI_EXEBUF 456
#define HI_MAX 460

#define MAXHEAPS 16
#define VIDMEM_SIZE 24
#define MAXMODES 128
#define MODE_SIZE 36
#define MAXFOURCC 32

/* what DDRAW.DLL gets back: everything flat */
struct w16_ddhal {
    u32 calls;                      /* SetInfo calls so far */
    u32 reset;                      /* the last call's reset flag */
    u8 info[HI_MAX];                /* DDHALINFO with flat pointers into this block */
    u8 cb[64], surf[96], pal[32], exebuf[64];
    u8 heaps[MAXHEAPS * VIDMEM_SIZE];
    u8 modes[MAXMODES * MODE_SIZE];
    u32 fourcc[MAXFOURCC];
    segptr info16;                  /* the driver's own DDHALINFO */
};
static struct w16_ddhal hal;
static u32 (WINAPI *vm_alloc)(u32 dd, int heap, u32 w, u32 h);
static void (WINAPI *vm_free)(u32 dd, int heap, u32 mem);

/* a table the driver points at: its own dwSize says how much to copy */
static u32 copy_table(u8 *info, int off, u8 *to, u32 max)
{
    segptr p = *(u32 *)(info + off);
    const u8 *t = p ? w16_lin(p) : 0;
    if (!t) {
        *(u32 *)(info + off) = 0;
        return 0;
    }
    u32 n = *(const u32 *)t;
    if (n < 4 || n > max)
        n = max;
    memcpy(to, t, n);
    *(u32 *)to = n;
    *(u32 *)(info + off) = (u32)to;
    return n;
}

/* DDHAL_SetInfo(LPDDHALINFO lpDDHalInfo, BOOL reset) */
static u32 set_info(struct w16frame *f)
{
    segptr p = D(f, 2);
    const u8 *in = p ? w16_lin(p) : 0;
    if (!in)
        return 0;
    u32 size = *(const u32 *)in;
    if (size < HI_MODES + 4)
        return 0;
    if (size > HI_MAX)
        size = HI_MAX;
    memset(&hal.info, 0, sizeof hal.info);
    memcpy(hal.info, in, size);
    hal.info16 = p;
    copy_table(hal.info, HI_CALLBACKS, hal.cb, sizeof hal.cb);
    copy_table(hal.info, HI_SURFCALLBACKS, hal.surf, sizeof hal.surf);
    copy_table(hal.info, HI_PALCALLBACKS, hal.pal, sizeof hal.pal);
    if (size >= HI_MAX)
        copy_table(hal.info, HI_EXEBUF, hal.exebuf, sizeof hal.exebuf);
    u32 nh = *(u32 *)(hal.info + HI_VMI_NUMHEAPS);
    const u8 *heaps = *(u32 *)(hal.info + HI_VMI_HEAPS) ? w16_lin(*(u32 *)(hal.info + HI_VMI_HEAPS)) : 0;
    if (!heaps || nh > MAXHEAPS)
        nh = heaps ? MAXHEAPS : 0;
    memcpy(hal.heaps, heaps ? heaps : hal.heaps, nh * VIDMEM_SIZE);
    *(u32 *)(hal.info + HI_VMI_NUMHEAPS) = nh;
    *(u32 *)(hal.info + HI_VMI_HEAPS) = nh ? (u32)hal.heaps : 0;
    u32 nm = *(u32 *)(hal.info + HI_NUMMODES);
    const u8 *modes = *(u32 *)(hal.info + HI_MODES) ? w16_lin(*(u32 *)(hal.info + HI_MODES)) : 0;
    if (!modes || nm > MAXMODES)
        nm = modes ? MAXMODES : 0;
    if (nm)
        memcpy(hal.modes, modes, nm * MODE_SIZE);
    *(u32 *)(hal.info + HI_NUMMODES) = nm;
    *(u32 *)(hal.info + HI_MODES) = nm ? (u32)hal.modes : 0;
    u32 nf = *(u32 *)(hal.info + HI_NUMFOURCC);
    const u32 *fcc = *(u32 *)(hal.info + HI_FOURCC) ? w16_lin(*(u32 *)(hal.info + HI_FOURCC)) : 0;
    if (!fcc || nf > MAXFOURCC)
        nf = fcc ? MAXFOURCC : 0;
    /* ATIR3 can return a selector whose FOURCC array is no longer
     * mapped in the next process. Copy under KERNEL32's fault probe.
     * Keep the rest of this SetInfo, but publish no stale formats. */
    if (nf && !ReadProcessMemory(GetCurrentProcess(), fcc, hal.fourcc, nf * sizeof *fcc, NULL))
        nf = 0;
    *(u32 *)(hal.info + HI_NUMFOURCC) = nf;
    *(u32 *)(hal.info + HI_FOURCC) = nf ? (u32)hal.fourcc : 0;
    hal.reset = A(f, 0);
    hal.calls++;
    if (w16_trace)
        w16_log("DDHAL_SetInfo(%x, reset %u): size %u, %u heaps, %u modes, %u FOURCCs, flags %x",
                p, hal.reset, size, nh, nm, nf, *(u32 *)(hal.info + 436));
    return 1;
}

/* DDHAL_VidMemAlloc(lpDD, heap, dwWidth, dwHeight): FLATPTR, 0 if none */
static u32 vidmem_alloc(struct w16frame *f)
{
    u32 r = vm_alloc ? vm_alloc(D(f, 10), (s16)A(f, 8), D(f, 4), D(f, 0)) : 0;
    f->eax = r;
    return r;
}

/* DDHAL_VidMemFree(lpDD, heap, fpMem) */
static u32 vidmem_free(struct w16frame *f)
{
    if (vm_free)
        vm_free(D(f, 6), (s16)A(f, 4), D(f, 0));
    return 0;
}

static const struct w16entry ddhal_e[] = {
    { 1, 6, "DDHAL_SetInfo", set_info, 0 },
    { 2, 14, "DDHAL_VidMemAlloc", vidmem_alloc, 0 },
    { 3, 10, "DDHAL_VidMemFree", vidmem_free, 0 },
};
const struct w16builtin w16_ddhal = { "W16DDHAL", ddhal_e, sizeof ddhal_e / sizeof ddhal_e[0] };

/* the driver's DDHALINFO after its last SetInfo (0 before) */
EXPORT struct w16_ddhal *WINAPI W16_DDHalInfo(void) { return hal.calls ? &hal : 0; }

/* The last program with DirectDraw has ended: the driver's own DestroyDriver,
 * if it is the 16-bit kind, after which the driver has its video memory
 * for itself again. For GDI32 (drvbmp.c), which knows when. The structure
 * is DDHAL_DESTROYDRIVERDATA: the device, the result, the function itself. */
EXPORT int WINAPI W16_DDDestroyDriver(void)
{
    static u32 done;
    static struct {
        segptr dd;
        u32 result;
        segptr fn;
        u8 gbl[1024];                   /* DDRAWI_DIRECTDRAW_GBL: DDRAW.DLL's own is gone */
    } d;
    u32 fn = *(u32 *)(hal.cb + 8);
    if (done == hal.calls || (hal.cb[4] & 1) || !fn || !w16_lin(fn))
        return 0;
    done = hal.calls;
    memset(&d, 0, sizeof d);
    u16 sel = w16_sel_new((u32)&d, sizeof d - 1, 0);
    if (!sel)
        return 0;
    segptr p = SEGPTR(sel, 0);
    d.dd = p + (u32)__builtin_offsetof(__typeof__(d), gbl);
    d.fn = fn;
    u16 a[2] = { sel, 0 };
    u32 r = w16_call(fn, 0, a, 2);
    w16_sel_free(sel);
    w16_log("the driver's DestroyDriver: %x, result %x", r, d.result);
    return 1;
}

/* DDRAW.DLL's heap manager, for the driver's DDHAL_VidMemAlloc/Free */
EXPORT void WINAPI W16_DDSetVidMemFns(void *alloc, void *free_)
{
    vm_alloc = (u32 (WINAPI *)(u32, int, u32, u32))alloc;
    vm_free = (void (WINAPI *)(u32, int, u32))free_;
}
