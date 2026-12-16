/* SPDX-License-Identifier: GPL-2.0-or-later
 * AGP's graphics address remapping table (GART) as Windows 98 provides it
 * (specification: docs/cleanroom/gart.md).
 *
 * Windows 98 does not program a chipset's GART itself. PCI.VXD loads the
 * chipset's GART miniport, a PE image named in the registry under
 * HKLM\System\CurrentControlSet\Services\VxD\PCI\GARTMiniports\<dddd><vvvv>
 * for the host bridge's device and vendor ID (MACHINE.INF lists Intel
 * 440LX/BX/GX and 820, VIA and ALi, all served by PCIMP.PCI), and the
 * VMM's GART services (_GARTReserve, _GARTCommit, _GARTUnCommit,
 * _GARTFree, _GARTMemAttributes) reach the chipset through it. The
 * miniport interface is the one of the Windows 98 DDK (pci.h, gart.h).
 *
 * Here the kernel does PCI.VXD's part: at boot, if the host bridge has a
 * miniport and an AGP display adapter is present (or W98RW_GART=ON), NTKERN
 * loads the miniport with our PCI.DLL, NTOSKRNL.EXE and HAL.DLL
 * (kernel/ntk.c), and the services below call its entry points. Display
 * drivers' VxDs call the services; DirectDraw calls them through the vendor
 * API 464h-467h for its nonlocal heaps. Without a miniport every service
 * fails, as on Windows 98 on a machine without AGP. Our design. */
#include "kernel.h"
#include "vmmint.h"
#include "ntkapi.h"
#include "settings.h"
#include "../common/reg.h"
#include "../common/vendor/platform.h"

#define PG_UNCACHED 1u              /* the flags of the VMM's GART services */
#define PG_WRITECOMBINED 2u
#define GC_ZEROINIT 1u              /* _GARTCommit: zero the pages (our name) */
#define MP_FLUSHES_L2_CACHE 1u      /* GARTReset's feature: the miniport flushes caches */
#define PCIPAGEZEROINIT 1u          /* PCIAllocatePages flags (pci.h) */
#define PCIPAGECACHEDISABLE 2u

static const char miniports[] = "System\\CurrentControlSet\\Services\\VxD\\PCI\\GARTMiniports";

/* the handle the miniport gets for the GART's PCI device: the host bridge */
static struct gart_handle { u32 magic, bus, devfn; } bridge = { 0x54524147u /* GART */, 0, 0 };
static struct ntk_gart mp;          /* the miniport's entry points */
static u32 ref;                     /* its reference data (GARTInit) */
static u32 features;                /* GARTReset */
static u32 invalid;                 /* physical page for entries without memory */
static int ready;

/* A reservation: linear space in the VMM's range, entries in the GART. */
struct gres {
    u32 lin, n, flags, map, dev;
    int owner;                      /* address space of a Win32 caller (vendor API), -1: a VxD's */
    u8 *on;                         /* committed pages */
};
static struct gres *res;
static u32 nres, cres;

/* A cdecl call of the miniport with n arguments. The stack pointer is
 * restored whatever convention the export actually has. */
static u32 mcall(u32 fn, u32 n, const u32 *a)
{
    u32 r;
    __asm__ volatile(
        "cld\n"
        "mov %%esp, %%esi\n"
        "1: test %%ecx, %%ecx\n"
        "jz 2f\n"
        "dec %%ecx\n"
        "pushl (%%edx,%%ecx,4)\n"
        "jmp 1b\n"
        "2: call *%%eax\n"
        "mov %%esi, %%esp\n"
        : "=a"(r), "+c"(n), "+d"(a)
        : "0"(fn)
        : "esi", "memory", "cc");
    return r;
}

static inline void wbinvd(void) { __asm__ volatile("wbinvd" ::: "memory"); }

static struct gres *find(u32 lin)
{
    for (u32 i = 0; i < nres; i++)
        if (res[i].lin == lin)
            return &res[i];
    return NULL;
}

/* -------------------------------------------- PCI.DLL's part (ntk.c) */

int gart_handle(const void *h, u32 *bus, u32 *devfn)
{
    if (h != &bridge)
        return 0;
    *bus = bridge.bus;
    *devfn = bridge.devfn;
    return 1;
}

/* PCIAllocatePages: physically contiguous, zeroed; uncached through a
 * device mapping if asked. ulAlignment is taken as a page count (the
 * DDK's sample passes 0). */
static struct { u32 lin, phys, n; } mpages[8];

u32 gart_pages(u32 n, u32 align, u32 flags)
{
    u32 slot = 0;
    while (slot < 8 && mpages[slot].n)
        slot++;
    if (!n || slot == 8)
        return 0;
    u32 phys = frame_alloc_aligned(n, align > 1 && !(align & (align - 1)) ? align : 1, 0, 0xFFFFFFFFu);
    if (!phys)
        return 0;
    u32 lin = (flags & PCIPAGECACHEDISABLE) ? mm_map_device(phys, n * 4096) : (u32)P2V(phys);
    if (!lin) {
        frame_free_contig(phys, n);
        return 0;
    }
    memset((void *)lin, 0, n * 4096);
    wbinvd();
    mpages[slot].lin = lin;
    mpages[slot].phys = phys;
    mpages[slot].n = n;
    kprintf("gart: %u page(s) for the miniport at %x (%x)%s\n", n, phys, lin,
            flags & PCIPAGECACHEDISABLE ? ", uncached" : "");
    return lin;
}

void gart_pages_free(u32 lin)
{
    for (u32 i = 0; i < 8; i++)
        if (mpages[i].n && mpages[i].lin == lin) {
            frame_free_contig(mpages[i].phys, mpages[i].n);   /* an uncached mapping stays (mm_map_device) */
            mpages[i].n = 0;
        }
}

/* ------------------------------------------------------------- boot */

/* The offset of a function's AGP capability (ID 2), 0 if it has none. */
static u32 agp_cap(u32 bus, u32 dev)
{
    if (!(pci_read(bus, dev, 0, 4) >> 16 & 0x10))               /* no capability list */
        return 0;
    u32 p = pci_read(bus, dev, 0, 0x34) & 0xFC;
    for (u32 guard = 0; p && guard < 48; guard++) {
        u32 c = pci_read(bus, dev, 0, p);
        if ((c & 0xFF) == 2)
            return p;
        p = c >> 8 & 0xFC;
    }
    return 0;
}

/* An AGP display adapter: a display controller with the AGP capability.
 * *where gets bus << 16 | dev << 8 | capability offset. */
static int agp_display(u32 *where)
{
    for (u32 bus = 0; bus < 8; bus++)
        for (u32 dev = 0; dev < 32; dev++) {
            u32 id = pci_read(bus, dev, 0, 0);
            if ((id & 0xFFFF) == 0xFFFF || (pci_read(bus, dev, 0, 8) >> 24) != 0x03)
                continue;
            u32 c = agp_cap(bus, dev);
            if (c) {
                if (where)
                    *where = bus << 16 | dev << 8 | c;
                return 1;
            }
        }
    return 0;
}

/* AGP on, as Windows 98 SE leaves it before any display driver asks:
 * the host bridge (target) first, then the adapter (master), each with
 * the fastest rate both report and sideband addressing if both have it;
 * the master's request depth is the smaller of the two queue sizes.
 * Status bits: 0-2 rates, 9 SBA, 31-24 RQ. Command: 8 AGP_ENABLE. */
static void agp_enable(void)
{
    u32 m, t = agp_cap(0, 0);
    if (!t || !agp_display(&m))
        return;
    u32 mb = m >> 16, md = m >> 8 & 0xFF, mc = m & 0xFF;
    u32 ts = pci_read(0, 0, 0, t + 4), ms = pci_read(mb, md, 0, mc + 4);
    u32 rates = ts & ms & 7, rate = rates & 4 ? 4 : rates & 2 ? 2 : rates & 1;
    if (!rate)
        return;
    u32 cmd = rate | 0x100 | (ts & ms & 0x200);
    u32 rq = (ts >> 24) < (ms >> 24) ? ts >> 24 : ms >> 24;
    pci_write(0, 0, 0, t + 8, cmd);
    pci_write(mb, md, 0, mc + 8, rq << 24 | cmd);
    kprintf("gart: AGP command %x (bridge), %x (adapter %u:%u)\n", cmd, rq << 24 | cmd, mb, md);
}

static void hex4(char *d, u32 v)
{
    for (int i = 3; i >= 0; i--, v >>= 4)
        d[i] = "0123456789ABCDEF"[v & 15];
}

void gart_boot(void)
{
    const char *opt = vmm_getenv("W98RW_GART");     /* AUTO (default), ON, OFF */
    int force = opt && (((opt[0] | 0x20) == 'o' && (opt[1] | 0x20) == 'n' && !opt[2]) || (opt[0] == '1' && !opt[1]));
    if (setting_off_or_zero(opt))
        return;
    u32 id = pci_read(0, 0, 0, 0);
    if ((id & 0xFFFF) == 0xFFFF || (pci_read(0, 0, 0, 8) >> 16) != 0x0600)
        return;
    char name[9];
    hex4(name, id >> 16);
    hex4(name + 4, id & 0xFFFF);
    name[8] = 0;
    struct rkey *k = reg_open(reg_open(reg_predef(HKEY_LOCAL_MACHINE), miniports, 0), name, 0);
    const char *path = reg_str(k, "Path");
    if (!path || !*path)
        return;
    if (!force && !agp_display(0)) {
        kprintf("gart: %s has a miniport (%s) but there is no AGP display adapter\n", name, path);
        return;
    }
    struct rval *iv = reg_value(k, "Instance");
    u32 instance = 0;
    if (iv && iv->len)
        for (u32 i = 0; i < iv->len && i < 4; i++)
            instance |= (u32)iv->data[i] << (8 * i);
    char file[64];
    u32 j = 0;
    for (; path[j] && j < sizeof file - 1; j++)
        file[j] = path[j];
    file[j] = 0;
    mp.path = file;
    if (!ntk_gart(&mp) || !mp.init || !mp.reset || !mp.reserve || !mp.map || !mp.unmap || !mp.free_) {
        kprintf("gart: the miniport %s did not load\n", file);
        return;
    }
    if (mp.entry) {
        const u32 a[2] = { 0, 0 };
        mcall(mp.entry, 2, a);
    }
    const u32 ai[3] = { instance, (u32)&bridge, (u32)&ref };
    u32 e = mcall(mp.init, 3, ai);
    if (e) {
        kprintf("gart: %s: GARTInit(%u) failed: %x\n", file, instance, e);
        return;
    }
    invalid = frame_alloc();
    if (!invalid)
        return;
    memset(P2V(invalid), 0, 4096);
    const u32 ar[6] = { (u32)&bridge, ref, mm_total_frames(), invalid, invalid, (u32)&features };
    e = mcall(mp.reset, 6, ar);
    if (e) {
        kprintf("gart: %s: GARTReset failed: %x\n", file, e);
        return;
    }
    ready = 1;
    agp_enable();
    kprintf("gart: %s (%s) for host bridge %s, instance %u, features %x, aperture base %x\n",
            reg_str(k, "Name") ? reg_str(k, "Name") : "?", file, name, instance, features,
            pci_read(0, 0, 0, 0x10) & ~0xFu);
}

int gart_ready(void) { return ready; }

/* --------------------------------------------------------- services */

/* _GARTReserve(pDevObj, nPages, AlignMask, pGARTDev, flags): linear space
 * of nPages and as many GART entries; *pGARTDev gets the entries' address
 * in the aperture. Returns the linear address, 0 on failure. */
static u32 reserve(u32 devobj, u32 n, u32 align, u32 *pdev, u32 flags, int owner)
{
    if (!ready || !n || n > 0x10000)
        return 0;
    if (nres == cres) {
        u32 c = cres ? 2 * cres : 8;
        struct gres *p = res ? heap_realloc(res, c * sizeof *res, 0) : heap_alloc(c * sizeof *res, 0);
        if (!p)
            return 0;
        res = p;
        cres = c;
    }
    u8 *on = heap_alloc(n, 1);
    if (!on)
        return 0;
    u32 lin = vmmpage_reserve(n);
    if (!lin) {
        heap_free(on);
        return 0;
    }
    u32 map = 0, dev = 0;
    const u32 a[7] = { (u32)&bridge, ref, n, align, (u32)&map, (u32)&dev, flags };
    if (mcall(mp.reserve, 7, a)) {
        vmmpage_free(lin);
        heap_free(on);
        return 0;
    }
    struct gres *r = &res[nres++];
    r->lin = lin;
    r->n = n;
    r->flags = flags;
    r->map = map;
    r->dev = dev;
    r->owner = owner;
    r->on = on;
    if (pdev)
        *pdev = dev;
    if (vmm_trace)
        kprintf("gart: reserve %u pages for node %x: %x, aperture %x\n", n, devobj, lin, dev);
    return lin;
}

static void unmap(struct gres *r, u32 off, u32 n)
{
    for (u32 i = off; i < off + n;) {
        if (!r->on[i]) {
            i++;
            continue;
        }
        u32 k = i;
        while (k < off + n && r->on[k])
            r->on[k++] = 0;
        const u32 a[5] = { (u32)&bridge, ref, k - i, r->map, i * 4096 };
        mcall(mp.unmap, 5, a);
        dpmi_video_gart(r->lin + i * 4096, k - i, 0);
        vmmpage_decommit(r->lin + i * 4096, k - i);
        i = k;
    }
}

/* _GARTCommit(pGARTLin, PageOffset, nPages, pGARTDev, flags): memory for
 * reserved pages, mapped at the linear address and through the GART;
 * *pGARTDev gets the address of the first in the aperture. 1 on success.
 * The CPU's view is uncached, or write combining where the reservation
 * asked for it and the PAT can give it: AGP reads memory without looking
 * into the processor's caches. */
static u32 commit(u32 lin, u32 off, u32 n, u32 *pdev, u32 flags)
{
    (void)flags;                    /* GC_ZEROINIT or not: new pages are always zeroed */
    struct gres *r = find(lin);
    if (!r || !n || off >= r->n || n > r->n - off)
        return 0;
    for (u32 i = off; i < off + n; i++) {
        if (r->on[i])
            continue;
        u32 k = i;
        while (k < off + n && !r->on[k])
            k++;
        u32 a0 = r->lin + i * 4096;
        if (!vmmpage_commit(a0, k - i)) {
            unmap(r, off, i - off);
            return 0;
        }
        u32 cache = (r->flags & PG_WRITECOMBINED) ? kdrv_wc_bits() : 0x18;
        for (u32 p = i; p < k; p++) {
            u32 a = r->lin + p * 4096;
            mm_pte_set(a, (mm_pte_get(a) & ~0x18u) | cache | 6);
            r->on[p] = 1;
        }
        if (!(features & MP_FLUSHES_L2_CACHE))
            wbinvd();               /* the zeroing went through the cached map of memory */
        const u32 m[6] = { (u32)&bridge, ref, k - i, r->map, i * 4096, a0 };
        mcall(mp.map, 6, m);
        if (mp.flush)
            mcall(mp.flush, 6, m);
        dpmi_video_gart(a0, k - i, r->dev + i * 4096);
        i = k - 1;
    }
    if (pdev)
        *pdev = r->dev + off * 4096;
    return 1;
}

static u32 uncommit(u32 lin, u32 off, u32 n)
{
    struct gres *r = find(lin);
    if (!r || off >= r->n || n > r->n - off)
        return 0;
    unmap(r, off, n);
    return 1;
}

static u32 release(u32 lin)
{
    struct gres *r = find(lin);
    if (!r)
        return 0;
    unmap(r, 0, r->n);
    const u32 a[4] = { (u32)&bridge, ref, r->n, r->map };
    mcall(mp.free_, 4, a);
    vmmpage_free(r->lin);
    heap_free(r->on);
    *r = res[--nres];
    return 1;
}

/* The display's read-only directory view (dpmivideo.c) translates
 * committed pages to their aperture address; it asks when it is made. */
void gart_view_replay(void)
{
    for (u32 j = 0; j < nres; j++)
        for (u32 i = 0; i < res[j].n; i++)
            if (res[j].on[i])
                dpmi_video_gart(res[j].lin + i * 4096, 1, res[j].dev + i * 4096);
}

/* VMM services 1ADh-1B2h (vmmpage.c registers them) */
u32 gart_svc_register(u32 handler)
{
    (void)handler;                  /* only PCI's own handler (this file); 0: refused */
    return 0;
}

u32 gart_svc_reserve(u32 devobj, u32 n, u32 align, u32 *pdev, u32 flags)
{
    return reserve(devobj, n, align, pdev, flags, -1);
}

u32 gart_svc_commit(u32 lin, u32 off, u32 n, u32 *pdev, u32 flags) { return commit(lin, off, n, pdev, flags); }
u32 gart_svc_uncommit(u32 lin, u32 off, u32 n) { return uncommit(lin, off, n); }
u32 gart_svc_free(u32 lin) { return release(lin); }

/* _GARTMemAttributes(pGARTLin, pFlags): the reservation's PG_ flags; 1 if
 * it is one (our reading of the name) */
u32 gart_svc_attributes(u32 lin, u32 *pflags)
{
    struct gres *r = find(lin);
    if (!r)
        return 0;
    if (pflags)
        *pflags = r->flags;
    return 1;
}

/* ----------------------------------------- vendor API 464h-467h (dpmi.c)
 *   464h  reserve: EBX = pages, ECX = PG_ flags: EAX = linear address (0:
 *         failed), EDX = address in the aperture
 *   465h  commit: EBX = linear address, ECX = first page, EDX = pages:
 *         EAX = 1 or 0, EDX = address of the first in the aperture
 *   466h  uncommit: EBX, ECX, EDX as for 465h: EAX = 1 or 0
 *   467h  free: EBX = linear address: EAX = 1 or 0
 * For the display adapter's node. A reservation belongs to the calling
 * address space and goes when it does. */
static struct gres *owned(u32 lin, int as)
{
    struct gres *r = find(lin);
    return r && r->owner == as ? r : NULL;
}

void gart_vendor_call(struct regs *r, int as)
{
    char drv[16];
    u32 dev = 0;
    switch (r->eax) {
    case W98RW_GART_RESERVE:
        r->eax = reserve(configmg_display_node(drv, sizeof drv), r->ebx, 0, &dev, r->ecx, as);
        r->edx = dev;
        return;
    case W98RW_GART_COMMIT:
        r->eax = owned(r->ebx, as) ? commit(r->ebx, r->ecx, r->edx, &dev, GC_ZEROINIT) : 0;
        r->edx = dev;
        return;
    case W98RW_GART_UNCOMMIT:
        r->eax = owned(r->ebx, as) ? uncommit(r->ebx, r->ecx, r->edx) : 0;
        return;
    case W98RW_GART_FREE:
        r->eax = owned(r->ebx, as) ? release(r->ebx) : 0;
        return;
    }
    r->eax = 0;
}

/* an address space ended (-2: every Win32 caller's) */
void gart_as_gone(int as)
{
    for (u32 i = nres; i-- > 0;)
        if (res[i].owner >= 0 && (as == -2 || res[i].owner == as))
            release(res[i].lin);
}
