/* SPDX-License-Identifier: GPL-2.0-or-later
 * The kernel's side of the WDM layer (kernel/ntkapi.h, docs/WDM.md).
 *
 * CONFIGMG finds the PCI devices whose driver key says DevLoader=*NTKERN
 * (a WDM driver, as Windows 98 installs one) and lists them here. Only if
 * there is one, NTKERN.VXD is loaded at the end of the boot (configmg_boot)
 * and gets the table below; a system without WDM drivers never loads it
 * and pays nothing. NTKERN hooks back in through the table: the IRQs of
 * its devices, a timer tick, and the vendor API functions 430h-43Fh, by
 * which KERNEL32 reaches WDM devices for Win32 programs:
 *   430h  open the device named by the string at ESI (\\.\NAME without
 *         the prefix): EBX = handle
 *   431h  close handle EBX
 *   432h  DeviceIoControl on handle EBX: ESI = struct of in, nin, out,
 *         nout (4 dwords), ECX = code: ECX = bytes returned
 *   433h  ReadFile, 434h WriteFile on handle EBX: ESI = buffer, ECX =
 *         bytes: ECX = bytes moved
 * EAX = 0 or a Win32 error code (2 when no WDM layer is loaded). Our
 * design. NTKERN.VXD is also loaded, earlier and alone, when a VxD links to
 * NTKERN's VxD services (ntk_links below). */
#include "kernel.h"
#include "vmmint.h"
#include "ntkapi.h"
#include "../common/reg.h"

#define E_NOT_FOUND 2
#define E_PARAM 87

static struct ntk_devs devs;
static int (*isr_hook)(u32 irq);
static u16 isr_lines;
static void (*tick_hook)(void);
static void (*vcall_hook)(struct ntk_vcall *c);
u32 ntk_period;                     /* PIT counts NTKERN asks for (vtd.c), 0: none */

/* CONFIGMG: a device for NTKERN, found while the PCI bus is scanned. */
INIT void ntk_add(const struct ntk_dev *d)
{
    if (devs.n < NTK_MAX_DEVS)
        devs.dev[devs.n++] = *d;
    else
        kprintf("ntk: %s: too many WDM devices\n", d->id);
}

static u32 pages(u32 n, u32 below, u32 align, u32 *phys)
{
    u32 p = frame_alloc_aligned(n, align ? align : 1, 0, below ? below : 0xFFFFFFFFu);
    if (!p)
        return 0;
    memset(P2V(p), 0, n * 4096);
    if (phys)
        *phys = p;
    return (u32)P2V(p);
}

static void pages_free(u32 lin, u32 n) { frame_free_contig(V2P(lin), n); }

static u32 load_file(const char *path, u32 *len)
{
    u32 err, p = vmm_load_file(path, len, &err);
    return p ? (u32)P2V(p) : 0;
}

static u32 lin2phys(u32 lin) { return mm_lin2phys(lin); }

/* IRQ irq for NTKERN: a line of the kernel's, as kdrv.c's (vpicd.c) */
static int irq_take(u32 irq, int (*isr)(u32))
{
    if (irq < 3 || irq > 15 || irq == 2 || vpicd_line_busy(irq) || kdrv_lines() >> irq & 1)
        return 0;
    isr_hook = isr;
    isr_lines |= (u16)(1u << irq);
    vpicd_kernel_line(irq, 1);
    kprintf("ntk: IRQ %u taken\n", irq);
    return 1;
}

static void irq_give(u32 irq)
{
    if (irq > 15 || !(isr_lines >> irq & 1))
        return;
    isr_lines &= (u16)~(1u << irq);
    vpicd_kernel_line(irq, 0);
}

/* From kdrv_irq: 1 if NTKERN has the line (the kernel ends it at the PIC) */
int ntk_irq(u32 irq)
{
    if (!(isr_lines >> irq & 1))
        return 0;
    isr_hook(irq);
    return 1;
}

static void set_tick(void (*tick)(void), u32 period_us)
{
    tick_hook = tick;
    u32 p = period_us < 50000 ? period_us * 1193u / 1000u : 59650;   /* PIT counts */
    if (p && p < 64)
        p = 64;
    if (p != ntk_period) {
        ntk_period = p;
        vtd_recalc();
    }
}

/* From IRQ 0 (vm.c), interrupts off */
void ntk_tick(void)
{
    if (tick_hook)
        tick_hook();
}

static void set_vcall(void (*f)(struct ntk_vcall *)) { vcall_hook = f; }

/* mapped memory of the running program (below the kernel) */
static int user_ok(u32 p, u32 n) { return mm_mapped_range(p, n); }

static u16 pcr_selector(u32 base, u32 limit) { return gdt_alloc(seg_desc(base, limit, 0x92, 0x4)); }

static void idle(void) { __asm__ volatile("sti\n hlt\n cli" ::: "memory"); }

static void *k_reg_predef(u32 h) { return reg_predef(h); }
static void *k_reg_open(void *k, const char *p, int c) { return reg_open(k, p, c); }
static void *k_reg_subkey(void *k, u32 i) { return reg_subkey(k, i); }
static void *k_reg_value(void *k, const char *n) { return reg_value(k, n); }
static void *k_reg_value_at(void *k, u32 i) { return reg_value_at(k, i); }
static int k_reg_set(void *k, const char *n, u32 t, const void *d, u32 l) { return reg_set(k, n, t, d, l); }
static int k_reg_delete_value(void *k, const char *n) { return reg_delete_value(k, n); }
static int k_reg_delete_key(void *k) { return reg_delete_key(k); }

static int k_gart_handle(const void *h, unsigned *bus, unsigned *devfn) { return gart_handle(h, bus, devfn); }

static const struct ntk_kapi kapi = {
    .version = NTK_API_VERSION,
    .size = sizeof(struct ntk_kapi),
    .log = kprintf,
    .panic = panic,
    .alloc = heap_alloc,
    .free = heap_free,
    .pages = pages,
    .pages_free = pages_free,
    .map_device = mm_map_device,
    .lin2phys = lin2phys,
    .load_file = load_file,
    .windir = vmm_windir,
    .getenv = vmm_getenv,
    .ms = vtd_ms,
    .counts = vtd_counts,
    .pci_read = pci_read,
    .pci_write = pci_write,
    .irq_take = irq_take,
    .irq_give = irq_give,
    .set_tick = set_tick,
    .set_vcall = set_vcall,
    .user_ok = user_ok,
    .idle = idle,
    .reg_predef = k_reg_predef,
    .reg_open = k_reg_open,
    .reg_subkey = k_reg_subkey,
    .reg_value = k_reg_value,
    .reg_value_at = k_reg_value_at,
    .reg_set = k_reg_set,
    .reg_delete_value = k_reg_delete_value,
    .reg_delete_key = k_reg_delete_key,
    .pcr_selector = pcr_selector,
    .cache_range = kdrv_cache_range,
    .gart_handle = k_gart_handle,
    .gart_pages = gart_pages,
    .gart_pages_free = gart_pages_free,
    .w32_event_set = vwin32_event_set,
};

/* NTKERN's VxD services (docs/WDM.md, "Services for VxDs"). Display
 * drivers' VxDs link to them without any WDM device in the machine. A
 * VxD's links are "INT 20h; dd device << 16 | service" pairs in its code,
 * resolved when they first run; the file can only be read while the
 * system starts, so the loaders (vmm.c, vxdldr.c) look for links to
 * device 4Bh in each VxD they load and then load NTKERN.VXD (4 KB, not
 * NTOSKRNL) before the VxD gets its first control message. Links made
 * before it was there reach it as well (vmm_add_device). */
#define NTKERN_ID 0x4Bu
static struct ddb *ntk_ddb;
static int ntk_loading;

int ntk_links(const struct le_image *img)
{
    if (ntk_ddb || ntk_loading)
        return 0;
    for (u32 i = 0; i < img->nobj; i++) {
        if (!(img->flags[i] & 4) || img->size[i] < 6)   /* executable objects */
            continue;
        const u8 *p = (const u8 *)img->base[i];
        for (u32 j = 0; j + 6 <= img->size[i]; j++)
            if (p[j] == 0xCD && p[j + 1] == 0x20 && p[j + 4] == NTKERN_ID && p[j + 5] == 0)
                return 1;
    }
    return 0;
}

void ntk_services(void)
{
    if (ntk_ddb || ntk_loading || !vmm_boot_io())
        return;
    ntk_loading = 1;
    struct ddb *dd = NULL;
    u32 h, e = vxdldr_load("NTKERN.VXD", VXDLDR_INIT_DEVICE, &dd, &h);
    ntk_loading = 0;
    if (e) {
        kprintf("ntk: NTKERN.VXD not loaded for VxD services (VXDLDR error %u)\n", e);
        return;
    }
    u32 eax = 0;
    if (!vmm_control(dd, W98RW_NTK_SERVICES, 0, (u32)&kapi, 0, 0, &eax)) {
        kprintf("ntk: NTKERN.VXD refused its VxD services\n");
        return;
    }
    ntk_ddb = dd;
    kprintf("ntk: NTKERN loaded for VxD services\n");
}

/* gart.c, while the system starts: NTKERN loads the GART miniport g->path
 * and fills in its entry points. 1 if it did. */
INIT int ntk_gart(struct ntk_gart *g)
{
    if (!vmm_boot_io())
        return 0;
    if (!ntk_ddb) {
        struct ddb *dd = NULL;
        u32 h, e;
        ntk_loading = 1;
        e = vxdldr_load("NTKERN.VXD", VXDLDR_INIT_DEVICE, &dd, &h);
        ntk_loading = 0;
        if (e) {
            kprintf("ntk: NTKERN.VXD not loaded for the GART miniport (VXDLDR error %u)\n", e);
            return 0;
        }
        ntk_ddb = dd;
    }
    u32 eax = 0;
    return vmm_control(ntk_ddb, W98RW_NTK_GART, 0, (u32)&kapi, (u32)g, 0, &eax);
}

/* configmg_boot: load NTKERN.VXD and hand it the devices */
INIT void ntk_boot(void)
{
    if (!devs.n)
        return;
    struct ddb *dd = ntk_ddb;
    if (!dd) {
        u32 h, e = vxdldr_load("NTKERN.VXD", VXDLDR_INIT_DEVICE, &dd, &h);
        if (e) {
            kprintf("ntk: NTKERN.VXD not loaded (VXDLDR error %u)\n", e);
            return;
        }
        ntk_ddb = dd;
    }
    u32 eax = 0;
    int ok = vmm_control(dd, W98RW_NTK_START, 0, (u32)&kapi, (u32)&devs, 0, &eax);
    kprintf("ntk: NTKERN started %u device(s)%s\n", eax, ok ? "" : ", failed");
}

/* vendor API 430h-43Fh (dpmi.c) */
void ntk_vendor_call(struct regs *r)
{
    if (!vcall_hook) {
        r->eax = E_NOT_FOUND;
        return;
    }
    u32 base = dpmi_sel_base((u16)r->ds);
    struct ntk_vcall c = { r->eax, r->ebx, r->ecx, r->edx, base + r->esi, base + r->edi, base, E_PARAM };
    vcall_hook(&c);
    r->ebx = c.ebx;
    r->ecx = c.ecx;
    r->edx = c.edx;
    r->eax = c.eax;
}
