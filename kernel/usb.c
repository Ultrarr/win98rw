/* SPDX-License-Identifier: GPL-2.0-or-later
 * The USB core (docs/USB.md): finds the host controllers on the PCI bus,
 * numbers the devices (USB 2.0 chapter 9), drives hubs (chapter 11) and
 * hands interfaces to the class drivers.
 *
 * Everything is polled: there is no USB interrupt. Control and bulk
 * transfers are waited for where they are asked (ring 0 runs with
 * interrupts off, so nothing else can start one meanwhile); the polled IN
 * pipes (mice, keyboards, hub changes, serial input) are looked at from
 * the timer interrupt, usb_tick, which asks for an 8 ms timer while a
 * mouse, keyboard or serial adapter is attached. The root ports are looked
 * at four times a second, hubs when their change pipe says so.
 *
 * Without a USB controller (the 486 laptops) nothing is allocated and
 * usb_tick returns at once. SET W98RW_USB=OFF leaves the controllers to
 * the BIOS (its legacy keyboard and disk emulation keep working). */
#include "kernel.h"
#include "vmmint.h"
#include "usb.h"

struct usb_dev usb_devs[USB_MAX_DEV];
struct usb_hc usb_hcs[USB_MAX_HC];
u32 usb_nhc;
u32 usb_log;
u32 usb_period;
static struct usb_pipe pipes[USB_MAX_PIPE];
static u32 fast_users;
static u32 last_scan;

static const struct usb_driver *const drivers[] = {
    &usb_hub_driver, &usb_hid_driver, &usb_msd_driver, &usb_acm_driver, &usb_ftdi_driver,
    &usb_ch34x_driver,
};

/* ------------------------------------------------------------ helpers */

u32 usb_pci_read(u32 bus, u32 dev, u32 fn, u32 reg)
{
    u32 v;
    __asm__ volatile("outl %0, %w1" :: "a"(0x80000000u | bus << 16 | dev << 11 | fn << 8 | (reg & 0xFC)),
                     "Nd"((u16)0xCF8));
    __asm__ volatile("inl %w1, %0" : "=a"(v) : "Nd"((u16)0xCFC));
    return v;
}

void usb_pci_write(u32 bus, u32 dev, u32 fn, u32 reg, u32 v)
{
    __asm__ volatile("outl %0, %w1" :: "a"(0x80000000u | bus << 16 | dev << 11 | fn << 8 | (reg & 0xFC)),
                     "Nd"((u16)0xCF8));
    __asm__ volatile("outl %0, %w1" :: "a"(v), "Nd"((u16)0xCFC));
}

void usb_delay(u32 ms)
{
    u32 t = vtd_ms();
    while (vtd_ms() - t < ms)
        io_wait();
}

void *usb_dma_page(u32 *phys)
{
    u32 f = frame_alloc();
    if (!f)
        return NULL;
    memset(P2V(f), 0, 4096);
    *phys = f;
    return P2V(f);
}

u8 *usb_bounce(u32 *phys)
{
    static u8 *b;
    static u32 bp;
    if (!b) {
        bp = frame_alloc_contig(USB_BOUNCE / 4096);
        if (!bp)
            return NULL;
        b = P2V(bp);
    }
    *phys = bp;
    return b;
}

u32 usb_dev_index(const struct usb_dev *d) { return (u32)(d - usb_devs); }

static struct usb_hc *hc_of(const struct usb_dev *d) { return &usb_hcs[d->hc]; }

void usb_want_fast_tick(int on)
{
    if (on)
        fast_users++;
    else if (fast_users)
        fast_users--;
    u32 p = fast_users ? 9545 : 0;  /* 8 ms */
    if (p != usb_period) {
        usb_period = p;
        vtd_recalc();
    }
}

/* ---------------------------------------------------------- transfers */

int usb_control(struct usb_dev *d, u8 rt, u8 req, u16 val, u16 idx, u16 len, void *buf)
{
    if (d->gone)
        return USB_ERR;
    u8 setup[8] = { rt, req, (u8)val, (u8)(val >> 8), (u8)idx, (u8)(idx >> 8), (u8)len, (u8)(len >> 8) };
    struct usb_hc *hc = hc_of(d);
    int n = hc->ops->xfer(hc, d, rt & RT_IN ? 0x80 : 0, setup, buf, len, 1000);
    if (usb_log || (n < 0 && n != USB_STALL))
        kprintf("usb: dev %u control %x %x %x %x %u: %d\n", d->addr, rt, req, val, idx, len, n);
    return n;
}

int usb_bulk(struct usb_dev *d, u8 ep, void *buf, u32 len, u32 ms)
{
    if (d->gone)
        return USB_ERR;
    struct usb_hc *hc = hc_of(d);
    int n = hc->ops->xfer(hc, d, ep, NULL, buf, len, ms);
    if (usb_log)
        kprintf("usb: dev %u bulk %x %u: %d\n", d->addr, ep, len, n);
    return n;
}

int usb_clear_halt(struct usb_dev *d, u8 ep)
{
    int r = usb_control(d, RT_EP, REQ_CLEAR_FEATURE, 0, ep, 0, NULL);
    d->toggle &= ~(1u << ((ep & 15) + (ep & 0x80 ? 16 : 0)));
    return r;
}

struct usb_pipe *usb_pipe_open(struct usb_dev *d, u8 ep, u8 maxp,
                               void (*cb)(struct usb_pipe *, const u8 *, u32), void *ctx)
{
    for (u32 i = 0; i < USB_MAX_PIPE; i++) {
        struct usb_pipe *p = &pipes[i];
        if (p->used)
            continue;
        memset(p, 0, sizeof *p);
        p->used = 1;
        p->ep = ep;
        p->maxp = maxp > 64 ? 64 : maxp;
        p->dev = (u8)usb_dev_index(d);
        p->cb = cb;
        p->ctx = ctx;
        struct usb_hc *hc = hc_of(d);
        if (hc->ops->pipe_open(hc, p)) {
            p->used = 0;
            return NULL;
        }
        return p;
    }
    kprintf("usb: no room for another polled endpoint\n");
    return NULL;
}

void usb_pipe_close(struct usb_pipe *p)
{
    if (!p || !p->used)
        return;
    struct usb_hc *hc = &usb_hcs[usb_devs[p->dev].hc];
    hc->ops->pipe_close(hc, p);
    p->used = 0;
}

struct usb_pipe *usb_pipe_at(u32 i) { return i < USB_MAX_PIPE && pipes[i].used ? &pipes[i] : NULL; }

const u8 *usb_next_desc(const u8 *p, const u8 *end, u8 type)
{
    for (p += p[0]; p + 2 <= end && p[0] >= 2 && p + p[0] <= end; p += p[0]) {
        if (p[1] == DT_INTERFACE)
            return NULL;
        if (p[1] == type)
            return p;
    }
    return NULL;
}

/* -------------------------------------------------- devices come and go */

static void detach(struct usb_dev *d);
static int enumerate(u32 hcn, u32 parent, u32 port, int low, u32 depth);

static void bind(struct usb_dev *d)
{
    const u8 *p = d->cfg, *end = d->cfg + d->cfglen;
    int any = 0;
    for (p += p[0]; p + 2 <= end && p[0] >= 2 && p + p[0] <= end; p += p[0]) {
        if (p[1] != DT_INTERFACE || p[0] < 9 || p[3] != 0 || d->nif >= USB_MAX_IF)
            continue;               /* alternate settings are not used */
        for (u32 k = 0; k < sizeof drivers / sizeof *drivers; k++) {
            void *priv = NULL;
            if (drivers[k]->probe(d, p, end, &priv)) {
                d->ifs[d->nif].drv = drivers[k];
                d->ifs[d->nif].priv = priv;
                d->ifs[d->nif].num = p[2];
                d->nif++;
                any = 1;
                kprintf("usb: %u: interface %u: %s\n", d->addr, p[2], drivers[k]->name);
                break;
            }
        }
    }
    if (!any)
        kprintf("usb: %u: no driver for %04x:%04x\n", d->addr, d->vid, d->pid);
}

static int enumerate(u32 hcn, u32 parent, u32 port, int low, u32 depth)
{
    u32 slot = 0;
    while (slot < USB_MAX_DEV && usb_devs[slot].used)
        slot++;
    if (slot == USB_MAX_DEV) {
        kprintf("usb: too many devices\n");
        return -1;
    }
    struct usb_dev *d = &usb_devs[slot];
    memset(d, 0, sizeof *d);
    d->used = 1;
    d->hc = (u8)hcn;
    d->parent = (u8)parent;
    d->port = (u8)port;
    d->low = (u8)low;
    d->depth = (u8)depth;
    d->maxp0 = 8;
    u8 dd[18];
    int n = -1;
    for (u32 t = 0; t < 3 && n < 8; t++) {
        n = usb_control(d, RT_IN, REQ_GET_DESCRIPTOR, DT_DEVICE << 8, 0, 8, dd);
        if (n < 8)
            usb_delay(20);
    }
    if (n < 8)
        goto fail;
    d->maxp0 = dd[7] == 16 || dd[7] == 32 || dd[7] == 64 ? dd[7] : 8;
    if (usb_control(d, 0, REQ_SET_ADDRESS, (u16)(slot + 1), 0, 0, NULL) < 0)
        goto fail;
    usb_delay(3);                   /* SetAddress recovery: 2 ms */
    d->addr = (u8)(slot + 1);
    d->toggle = 0;
    if (usb_control(d, RT_IN, REQ_GET_DESCRIPTOR, DT_DEVICE << 8, 0, 18, dd) < 18)
        goto fail;
    d->vid = (u16)(dd[8] | dd[9] << 8);
    d->pid = (u16)(dd[10] | dd[11] << 8);
    d->cls = dd[4];
    d->sub = dd[5];
    d->proto = dd[6];
    u8 c9[9];
    if (usb_control(d, RT_IN, REQ_GET_DESCRIPTOR, DT_CONFIG << 8, 0, 9, c9) < 9)
        goto fail;
    u32 total = c9[2] | c9[3] << 8;
    if (total < 9)
        goto fail;
    if (total > 1024)
        total = 1024;
    d->cfg = heap_alloc(total, 1);
    if (!d->cfg)
        goto fail;
    int got = usb_control(d, RT_IN, REQ_GET_DESCRIPTOR, DT_CONFIG << 8, 0, (u16)total, d->cfg);
    if (got < 9)
        goto fail;
    d->cfglen = (u32)got;
    for (const u8 *p = d->cfg; p + 2 <= d->cfg + got && p[0] >= 2; p += p[0])
        if (p[1] == DT_ENDPOINT && p[0] >= 7 && p + 7 <= d->cfg + got)
            (p[2] & 0x80 ? d->mps_in : d->mps_out)[p[2] & 15] = p[4] > 64 ? 64 : p[4];
    if (usb_control(d, 0, REQ_SET_CONFIGURATION, d->cfg[5], 0, 0, NULL) < 0)
        goto fail;
    kprintf("usb: %u: %04x:%04x class %x/%x/%x, %s speed, %s port %u\n", d->addr, d->vid, d->pid, d->cls, d->sub,
            d->proto, low ? "low" : "full", parent ? "hub" : "root", port);
    bind(d);
    return (int)slot;
fail:
    kprintf("usb: the device on %s port %u does not answer\n", parent ? "hub" : "root", port);
    if (d->cfg)
        heap_free(d->cfg);
    d->used = 0;
    return -1;
}

static void detach(struct usb_dev *d)
{
    if (!d->used)
        return;
    u32 me = usb_dev_index(d) + 1;
    for (u32 i = 0; i < USB_MAX_DEV; i++)
        if (usb_devs[i].used && usb_devs[i].parent == me)
            detach(&usb_devs[i]);
    d->gone = 1;
    for (u32 i = 0; i < d->nif; i++)
        if (d->ifs[i].drv->gone)
            d->ifs[i].drv->gone(d, d->ifs[i].priv);
    for (u32 i = 0; i < USB_MAX_PIPE; i++)
        if (pipes[i].used && pipes[i].dev == me - 1)
            usb_pipe_close(&pipes[i]);
    kprintf("usb: %u: %04x:%04x removed\n", d->addr, d->vid, d->pid);
    if (d->cfg)
        heap_free(d->cfg);
    memset(d, 0, sizeof *d);
}

static void root_port(u32 hcn, u32 port, int boot)
{
    struct usb_hc *hc = &usb_hcs[hcn];
    u32 s = hc->ops->port_status(hc, port);
    if (!boot && !(s & PS_CHANGE))
        return;
    if (hc->port_dev[port]) {
        detach(&usb_devs[hc->port_dev[port] - 1]);
        hc->port_dev[port] = 0;
    }
    if (!(s & PS_CONNECT))
        return;
    usb_delay(100);                 /* connect debounce */
    int low = hc->ops->port_reset(hc, port);
    if (low < 0) {
        kprintf("usb: %s port %u: reset failed\n", hc->ops->name, port);
        return;
    }
    int k = enumerate(hcn, 0, port, low, 0);
    if (k < 0)
        hc->ops->port_disable(hc, port);
    else
        hc->port_dev[port] = (u8)(k + 1);
}

/* ---------------------------------------------------------------- hubs */

#define HUB_MAXPORT 15
struct hub {
    struct usb_dev *d;
    struct usb_pipe *pipe;
    u32 nports, pending;            /* ports whose change bit came (bit n: port n) */
    u8 child[HUB_MAXPORT + 1];      /* port -> device index + 1 */
    u8 good;                        /* power on to power good, ms */
};
static struct hub *hubs[USB_MAX_DEV];

static void hub_change(struct usb_pipe *p, const u8 *data, u32 n)
{
    struct hub *h = p->ctx;
    for (u32 i = 0; i < n && i < 4; i++)
        h->pending |= (u32)data[i] << (8 * i);
}

static int hub_port_status(struct hub *h, u32 port, u16 *st, u16 *ch)
{
    u8 b[4];
    if (usb_control(h->d, RT_IN | RT_CLASS | RT_OTHER, REQ_GET_STATUS, 0, (u16)port, 4, b) < 4)
        return -1;
    *st = (u16)(b[0] | b[1] << 8);
    *ch = (u16)(b[2] | b[3] << 8);
    return 0;
}

static void hub_feature(struct hub *h, int set, u32 f, u32 port)
{
    usb_control(h->d, RT_CLASS | RT_OTHER, set ? REQ_SET_FEATURE : REQ_CLEAR_FEATURE, (u16)f, (u16)port, 0, NULL);
}

static void hub_port(struct hub *h, u32 port)
{
    u16 st, ch;
    if (hub_port_status(h, port, &st, &ch))
        return;
    for (u32 f = 0; f < 5; f++)     /* C_PORT_CONNECTION .. C_PORT_RESET */
        if (ch & (1u << f))
            hub_feature(h, 0, 16 + f, port);
    if (!(ch & 1) && (st & 1) == !!h->child[port])
        return;                     /* nothing came or went */
    if (h->child[port]) {
        detach(&usb_devs[h->child[port] - 1]);
        h->child[port] = 0;
    }
    if (!(st & 1))
        return;
    usb_delay(100);                 /* connect debounce */
    hub_feature(h, 1, 4, port);     /* PORT_RESET */
    u32 t = vtd_ms();
    do {
        usb_delay(10);
        if (hub_port_status(h, port, &st, &ch))
            return;
    } while (!(ch & 0x10) && vtd_ms() - t < 500);
    hub_feature(h, 0, 20, port);    /* C_PORT_RESET */
    if (!(st & 2)) {
        kprintf("usb: hub %u port %u: not enabled after reset\n", h->d->addr, port);
        return;
    }
    usb_delay(10);                  /* reset recovery */
    int k = enumerate(h->d->hc, usb_dev_index(h->d) + 1, port, (st & 0x200) != 0, h->d->depth + 1u);
    if (k < 0)
        hub_feature(h, 0, 1, port); /* PORT_ENABLE off */
    else
        h->child[port] = (u8)(k + 1);
}

static int hub_probe(struct usb_dev *d, const u8 *ifd, const u8 *end, void **priv)
{
    if (ifd[5] != 9)
        return 0;
    if (d->depth >= 5) {
        kprintf("usb: hubs nested too deep\n");
        return 0;
    }
    u8 hd[16];
    if (usb_control(d, RT_IN | RT_CLASS, REQ_GET_DESCRIPTOR, DT_HUB << 8, 0, sizeof hd, hd) < 7)
        return 0;
    struct hub *h = heap_alloc(sizeof *h, 1);
    if (!h)
        return 0;
    h->d = d;
    h->nports = hd[2] > HUB_MAXPORT ? HUB_MAXPORT : hd[2];
    h->good = hd[5];
    for (u32 p = 1; p <= h->nports; p++)
        hub_feature(h, 1, 8, p);    /* PORT_POWER */
    usb_delay(h->good * 2u + 20);
    const u8 *ep = usb_next_desc(ifd, end, DT_ENDPOINT);
    if (ep && (ep[2] & 0x80))
        h->pipe = usb_pipe_open(d, ep[2], ep[4], hub_change, h);
    hubs[usb_dev_index(d)] = h;
    *priv = h;
    kprintf("usb: %u: hub with %u ports\n", d->addr, h->nports);
    for (u32 p = 1; p <= h->nports; p++)
        hub_port(h, p);
    return 1;
}

static void hub_gone(struct usb_dev *d, void *priv)
{
    struct hub *h = priv;
    hubs[usb_dev_index(d)] = NULL;
    usb_pipe_close(h->pipe);
    heap_free(h);
}

const struct usb_driver usb_hub_driver = { "hub", hub_probe, hub_gone };

/* ------------------------------------------------- controllers and boot */

/* EHCI (USB 2.0): the BIOS gives it up, then every port goes to the
 * companion UHCI/OHCI controllers (CONFIGFLAG 0), where this stack drives
 * all devices at full or low speed */
void usb_release_ehci(u32 bus, u32 dev, u32 fn)
{
    u32 bar = usb_pci_read(bus, dev, fn, 0x10);
    if (bar & 1 || !(bar & ~0xFFu))
        return;
    usb_pci_write(bus, dev, fn, 4, usb_pci_read(bus, dev, fn, 4) | 6);
    u32 lin = mm_map_device(bar & ~0xFFu, 4096);
    if (!lin)
        return;
    volatile u8 *cap = (volatile u8 *)lin;
    u32 eecp = *(volatile u32 *)(cap + 8) >> 8 & 0xFF;
    for (u32 guard = 0; eecp >= 0x40 && guard < 8; guard++) {
        u32 v = usb_pci_read(bus, dev, fn, eecp);
        if ((v & 0xFF) == 1) {      /* USB legacy support: the OS takes it */
            usb_pci_write(bus, dev, fn, eecp, v | 1u << 24);
            u32 t = vtd_ms();
            while ((usb_pci_read(bus, dev, fn, eecp) & 1u << 16) && vtd_ms() - t < 1000)
                io_wait();
            usb_pci_write(bus, dev, fn, eecp + 4, 0xE0000000u);    /* SMIs off, their status cleared */
        }
        eecp = v >> 8 & 0xFF;
    }
    volatile u32 *op = (volatile u32 *)(lin + cap[0]);
    op[0] &= ~1u;                   /* USBCMD: stop */
    u32 t = vtd_ms();
    while (!(op[1] & 0x1000) && vtd_ms() - t < 20)
        io_wait();
    op[2] = 0;                      /* no interrupts */
    op[16] = 0;                     /* CONFIGFLAG: the ports to the companions */
    kprintf("usb: EHCI at %u:%u.%u: its ports go to the USB 1.1 controllers\n", bus, dev, fn);
}

void usb_init(void)
{
    const char *sw = vmm_getenv("W98RW_USB");
    if (sw && (sw[0] | 0x20) == 'o' && (sw[1] | 0x20) == 'f') {
        kprintf("usb: left with the BIOS (W98RW_USB=OFF)\n");
        return;
    }
    const char *lg = vmm_getenv("W98RW_USBLOG");
    usb_log = lg && lg[0] == '1';
    if ((usb_pci_read(0, 0, 0, 0) & 0xFFFF) == 0xFFFF)
        return;
    for (u32 pass = 0; pass < 2; pass++) {
        u32 found = 0;
        for (u32 bus = 0; bus < 4; bus++)
            for (u32 dev = 0; dev < 32; dev++) {
                u32 nf = (usb_pci_read(bus, dev, 0, 0x0C) >> 16 & 0x80) ? 8 : 1;
                if ((usb_pci_read(bus, dev, 0, 0) & 0xFFFF) == 0xFFFF)
                    continue;
                for (u32 fn = 0; fn < nf; fn++) {
                    u32 id = usb_pci_read(bus, dev, fn, 0);
                    if ((id & 0xFFFF) == 0xFFFF)
                        continue;
                    u32 cls = usb_pci_read(bus, dev, fn, 8) >> 8;
                    if (cls >> 8 != 0x0C03)
                        continue;
                    u32 pi = cls & 0xFF;
                    if (pass == 0 && pi == 0x20) {
                        usb_release_ehci(bus, dev, fn);
                        found = 1;
                    } else if (pass == 1 && usb_nhc < USB_MAX_HC) {
                        if (pi == 0x00)
                            uhci_attach(bus, dev, fn);
                        else if (pi == 0x10)
                            ohci_attach(bus, dev, fn);
                    }
                }
            }
        if (pass == 0 && found)
            usb_delay(50);          /* the ports change hands */
    }
    for (u32 h = 0; h < usb_nhc; h++)
        for (u32 p = 0; p < usb_hcs[h].nports; p++)
            root_port(h, p, 1);
    last_scan = vtd_ms();
}

void usb_tick(void)
{
    if (!usb_nhc)
        return;
    for (u32 h = 0; h < usb_nhc; h++)
        usb_hcs[h].ops->poll(&usb_hcs[h]);
    usbhid_tick();
    usbser_tick();
    u32 now = vtd_ms();
    if (now - last_scan < 250)
        return;
    last_scan = now;
    for (u32 h = 0; h < usb_nhc; h++)
        for (u32 p = 0; p < usb_hcs[h].nports; p++)
            root_port(h, p, 0);
    for (u32 i = 0; i < USB_MAX_DEV; i++) {
        struct hub *hb = hubs[i];
        if (!hb || !hb->pending)
            continue;
        u32 pend = hb->pending;
        hb->pending = 0;
        for (u32 p = 1; p <= hb->nports; p++)
            if (pend & (1u << p) && hubs[i] == hb)
                hub_port(hb, p);
    }
}

/* ---------------------------------------------------------- vendor API
 *
 *   450h  EAX = 0, EBX = controllers, ECX = devices, EDX = USB mice,
 *         ESI, EDI = reports taken from USB mice, from USB keyboards
 *   451h  the devices: ESI = buffer, ECX = room in entries of 16 bytes:
 *         u16 vid, pid; u8 class, subclass, protocol, address; u8 hub
 *         address (0: root port), port, 1 if low speed, controller;
 *         u8 drivers (1 hub, 2 HID, 4 mass storage, 8 serial), 3 zero
 *         bytes -> ECX = entries
 *   452h-457h  serial adapters (usbser.c) */
void usb_vendor_call(struct regs *r)
{
    if (r->eax >= 0x452) {
        usbser_vendor_call(r);
        return;
    }
    if (r->eax == 0x450) {
        u32 n = 0;
        for (u32 i = 0; i < USB_MAX_DEV; i++)
            n += usb_devs[i].used;
        r->ebx = usb_nhc;
        r->ecx = n;
        r->edx = (u32)usbhid_mice();
        r->esi = usbhid_mouse_reports;
        r->edi = usbhid_kbd_reports;
        r->eax = 0;
        return;
    }
    if (r->eax == 0x451) {
        uptr buf = dpmi_sel_base((u16)r->ds) + r->esi;
        u32 room = r->ecx, n = 0;
        if (room > USB_MAX_DEV)
            room = USB_MAX_DEV;
        if (buf >= KBASE || room * 16 > KBASE - buf) {
            r->eax = 87;
            return;
        }
        for (u32 a = buf & ~0xFFFu; a < buf + room * 16; a += 4096)
            if (!mm_user_access(a, 1)) {
                r->eax = 87;
                return;
            }
        for (u32 i = 0; i < USB_MAX_DEV && n < room; i++) {
            struct usb_dev *d = &usb_devs[i];
            if (!d->used)
                continue;
            u8 e[16] = { (u8)d->vid, (u8)(d->vid >> 8), (u8)d->pid, (u8)(d->pid >> 8), d->cls, d->sub, d->proto, d->addr,
                         d->parent ? usb_devs[d->parent - 1].addr : 0, d->port, d->low, d->hc, 0, 0, 0, 0 };
            for (u32 k = 0; k < d->nif; k++) {
                const struct usb_driver *v = d->ifs[k].drv;
                e[12] |= v == &usb_hub_driver ? 1 : v == &usb_hid_driver ? 2 : v == &usb_msd_driver ? 4 : 8;
            }
            memcpy((void *)(buf + n * 16), e, 16);
            n++;
        }
        r->ecx = n;
        r->eax = 0;
        return;
    }
    r->eax = 87;
}
