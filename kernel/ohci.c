/* SPDX-License-Identifier: GPL-2.0-or-later
 * OHCI host controllers (ALi, SiS, NEC, OPTi; Apple and most non-Intel
 * chipsets), from the Open Host Controller Interface specification 1.0a.
 *
 * As with UHCI (uhci.c) nothing interrupts: the interrupt enables are all
 * off and the descriptors are read where a transfer waits and from
 * usb_tick. Control and bulk transfers run one at a time on one endpoint
 * descriptor in the control list, its address and endpoint set for each
 * transfer, the data toggle given by every transfer descriptor. Each
 * polled pipe has an endpoint descriptor of its own behind the head of
 * the interrupt tree (every one of the 32 HCCA entries points to it), so
 * it is asked every frame; its data toggle is the controller's to keep.
 *
 * Memory: a page per controller (HCCA, endpoint descriptors, the pipes'
 * transfer descriptors and buffers), one page of transfer descriptors
 * shared by all controllers, and usb.c's bounce buffer. */
#include "kernel.h"
#include "usb.h"

#define HcControl 0x04
#define HcCommandStatus 0x08
#define HcInterruptStatus 0x0C
#define HcInterruptDisable 0x14
#define HcHCCA 0x18
#define HcControlHeadED 0x20
#define HcControlCurrentED 0x24
#define HcBulkHeadED 0x28
#define HcBulkCurrentED 0x2C
#define HcFmInterval 0x34
#define HcPeriodicStart 0x40
#define HcLSThreshold 0x44
#define HcRhDescriptorA 0x48
#define HcRhDescriptorB 0x4C
#define HcRhStatus 0x50
#define HcRhPortStatus 0x54

#define CTL_PLE 0x04
#define CTL_IE 0x08
#define CTL_CLE 0x10
#define CTL_BLE 0x20
#define CTL_HCFS 0xC0
#define CTL_OPER 0x80
#define CTL_IR 0x100
#define CS_HCR 1
#define CS_CLF 2
#define CS_OCR 8

#define RH_CCS 0x01
#define RH_PES 0x02
#define RH_PRS 0x10
#define RH_PPS 0x100
#define RH_LSDA 0x200
#define RH_CSC 0x10000
#define RH_PESC 0x20000
#define RH_PRSC 0x100000

struct ed { volatile u32 ctl, tail, head, next; };
struct td { volatile u32 ctl, cbp, next, be; };

#define ED_K (1u << 14)
#define ED_S (1u << 13)
#define ED_H 1u
#define TD_R (1u << 18)
#define TD_DI_NONE (7u << 21)
#define TD_DP_SETUP (0u << 19)
#define TD_DP_OUT (1u << 19)
#define TD_DP_IN (2u << 19)
#define TD_T(t) ((2u | (t)) << 24)   /* the toggle from the descriptor */
#define TD_CC_NA (15u << 28)         /* not accessed */
#define CC(x) ((x) >> 28)

#define NPIPE 16
struct ohci {
    volatile u8 *r;
    u8 *page;                       /* HCCA at 0, async ED at 256, int head ED at 272, pipes from 512 */
    u32 page_phys;
    struct ed *async, *ihead;
    u8 slot_used[NPIPE];
};

/* shared: transfer descriptors for control and bulk, the bounce buffer */
#define NTD 256
static struct td *tds;
static u32 tds_phys;
static u8 *bounce;
static u32 bounce_phys;

static inline void barrier(void) { __asm__ volatile("" ::: "memory"); }
static u32 rd(struct ohci *o, u32 reg) { return *(volatile u32 *)(o->r + reg); }
static void wr(struct ohci *o, u32 reg, u32 v) { *(volatile u32 *)(o->r + reg) = v; }
static u32 phys_of(const void *p) { return V2P(p); }

/* pipe slot i: ED at 512 + 96 i, two TDs after it, 64-byte buffer after them */
static struct ed *slot_ed(struct ohci *o, u32 i) { return (struct ed *)(o->page + 512 + 96 * i); }
static struct td *slot_td(struct ohci *o, u32 i, u32 k) { return (struct td *)(o->page + 512 + 96 * i + 16 + 16 * k); }
static u8 *slot_buf(struct ohci *o, u32 i) { return o->page + 512 + 96 * i + 48; }

static u16 frame_no(struct ohci *o) { return *(volatile u16 *)(o->page + 0x80); }

static void next_frame(struct ohci *o)
{
    u16 f = frame_no(o);
    u32 t = vtd_ms();
    while (frame_no(o) == f && vtd_ms() - t < 3)
        io_wait();
}

/* ----------------------------------------------------------- root ports */

static u32 port_status(struct usb_hc *hc, u32 port)
{
    struct ohci *o = hc->priv;
    u32 v = rd(o, HcRhPortStatus + port * 4);
    u32 s = (v & RH_CCS ? PS_CONNECT : 0) | (v & RH_PES ? PS_ENABLE : 0) | (v & RH_LSDA ? PS_LOW : 0);
    if (v & RH_CSC) {
        s |= PS_CHANGE;
        wr(o, HcRhPortStatus + port * 4, RH_CSC);
    }
    return s;
}

static int port_reset(struct usb_hc *hc, u32 port)
{
    struct ohci *o = hc->priv;
    u32 reg = HcRhPortStatus + port * 4;
    for (u32 k = 0; k < 5; k++) {   /* the controller drives each reset for 10 ms: 50 ms in all */
        wr(o, reg, RH_PRS);
        u32 t = vtd_ms();
        while (!(rd(o, reg) & RH_PRSC) && vtd_ms() - t < 50)
            io_wait();
        wr(o, reg, RH_PRSC);
        if (!(rd(o, reg) & RH_CCS))
            return -1;
    }
    usb_delay(10);
    u32 v = rd(o, reg);
    wr(o, reg, RH_CSC | RH_PESC);
    if (!(v & RH_PES)) {
        wr(o, reg, RH_PES);         /* SetPortEnable */
        usb_delay(5);
        v = rd(o, reg);
    }
    return v & RH_PES ? (v & RH_LSDA ? 1 : 0) : -1;
}

static void port_disable(struct usb_hc *hc, u32 port)
{
    struct ohci *o = hc->priv;
    wr(o, HcRhPortStatus + port * 4, RH_CCS);   /* ClearPortEnable */
}

/* ------------------------------------------------- control and bulk */

/* bytes a retired (or halted) TD moved; start: its first byte's address */
static u32 td_bytes(const struct td *t, u32 start, u32 len)
{
    if (!len)
        return 0;
    return t->cbp ? t->cbp - start : len;
}

static int xfer(struct usb_hc *hc, struct usb_dev *d, u32 ep, const u8 *setup, u8 *buf, u32 len, u32 ms)
{
    struct ohci *o = hc->priv;
    int in = (ep & 0x80) != 0;
    u32 maxp = setup ? d->maxp0 : in ? d->mps_in[ep & 15] : d->mps_out[ep & 15];
    if (!maxp || maxp > 64)
        maxp = 64;
    u32 tbit = (ep & 15) + (in ? 16 : 0);
    struct ed *e = o->async;
    e->ctl = ED_K;
    next_frame(o);
    e->ctl = d->addr | (ep & 15) << 7 | (d->low ? ED_S : 0) | maxp << 16;
    u32 done = 0;
    int result = 0;
    while (!result) {
        /* IN: one TD of at most 8 KiB (two pages), short packets allowed
         * (bufferRounding): a short packet retires it and ends the data.
         * OUT: at most 31 packets per round with the setup and status
         * stages (QEMU's OHCI stops the controller when it moves more
         * than 33 packets on one ED in one frame) */
        u32 chunk = len - done, most = in ? 8192u : (setup ? 31u : 32u) * maxp;
        if (chunk > most)
            chunk = most;
        if (setup && chunk < len - done)
            return USB_ERR;
        u32 n = 0, toggle = setup ? 1 : (d->toggle >> tbit) & 1;
        u32 starts[12], lens[12];
        if (setup) {
            memcpy(bounce + USB_BOUNCE - 8, setup, 8);
            tds[0].ctl = TD_DP_SETUP | TD_DI_NONE | TD_T(0) | TD_CC_NA;
            tds[0].cbp = bounce_phys + USB_BOUNCE - 8;
            tds[0].be = bounce_phys + USB_BOUNCE - 1;
            starts[0] = tds[0].cbp;
            lens[0] = 8;
            n = 1;
        }
        if (!in && chunk)
            memcpy(bounce, buf + done, chunk);
        u32 first_data = n;
        u32 off = 0;
        do {                        /* data: pieces of at most a page (one page crossing at most) */
            u32 k = in ? chunk : chunk - off > 4096 ? 4096 : chunk - off;
            if (!chunk && setup)
                break;
            tds[n].ctl = (in ? TD_DP_IN | TD_R : TD_DP_OUT) | TD_DI_NONE | TD_T(toggle) | TD_CC_NA;
            tds[n].cbp = k ? bounce_phys + off : 0;
            tds[n].be = k ? bounce_phys + off + k - 1 : 0;
            starts[n] = bounce_phys + off;
            lens[n] = k;
            toggle ^= ((k + maxp - 1) / maxp + !k) & 1;
            n++;
            off += k;
        } while (off < chunk);
        u32 status_td = n;
        if (setup) {
            tds[n].ctl = (in && len ? TD_DP_OUT : TD_DP_IN) | TD_DI_NONE | TD_T(1) | TD_CC_NA;
            tds[n].cbp = 0;
            tds[n].be = 0;
            lens[n] = 0;
            starts[n] = 0;
            n++;
        }
        /* the dummy at the tail */
        tds[n].ctl = 0;
        tds[n].cbp = tds[n].be = tds[n].next = 0;
        for (u32 i = 0; i < n; i++)
            tds[i].next = tds_phys + (i + 1) * 16;
        barrier();
        e->tail = tds_phys + n * 16;
        e->head = tds_phys;         /* halt and carry clear */
        barrier();
        wr(o, HcCommandStatus, CS_CLF);
        u32 t0 = vtd_ms(), stop = 0;
        u32 tailp = tds_phys + n * 16;
        for (;;) {
            u32 h = e->head;
            if ((h & ~0xFu) == tailp)
                break;
            if (h & ED_H) {
                stop = 1;
                break;
            }
            if (vtd_ms() - t0 > ms) {
                result = USB_TIMEOUT;
                break;
            }
        }
        if (result == USB_TIMEOUT) {
            e->ctl |= ED_K;
            next_frame(o);
            next_frame(o);
        }
        u32 got = 0, i = 0;
        for (; i < n; i++) {
            u32 cc = CC(tds[i].ctl);
            if (cc == 15 || cc == 14) { /* not done */
                /* timed out part way: the controller has moved the TD's
                 * pointer past the packets the device did accept */
                if (result == USB_TIMEOUT && !setup && lens[i] && tds[i].cbp) {
                    u32 b = tds[i].cbp - starts[i];
                    got += b;
                    d->toggle ^= (b / maxp & 1) << tbit;
                }
                break;
            }
            u32 b = td_bytes(&tds[i], starts[i], lens[i]);
            if (i >= first_data && i < status_td) {
                got += b;
                if (!setup) {
                    u32 pk = b / maxp + (cc == 9 || b % maxp || !b ? 1 : 0);
                    if (cc != 0 && cc != 9)
                        pk = b / maxp;
                    d->toggle ^= (pk & 1) << tbit;
                }
                if (in && !setup && cc == 0 && b < lens[i]) {
                    stop = 2;       /* a short packet: the end of the data */
                    i++;
                    break;
                }
            }
            if (cc == 9 && in && i >= first_data && i < status_td) {   /* data underrun: a short packet */
                if (setup) {
                    /* on to the status stage alone */
                    tds[0] = tds[status_td];
                    tds[0].ctl = (tds[0].ctl & 0x0FFFFFFFu) | TD_CC_NA;
                    tds[0].next = tds_phys + 16;
                    tds[1].ctl = 0;
                    tds[1].cbp = tds[1].be = tds[1].next = 0;
                    e->tail = tds_phys + 16;
                    e->head = tds_phys;
                    barrier();
                    wr(o, HcCommandStatus, CS_CLF);
                    t0 = vtd_ms();
                    while ((e->head & ~0xFu) != tds_phys + 16 && !(e->head & ED_H) && vtd_ms() - t0 < ms)
                        ;
                    u32 c2 = CC(tds[0].ctl);
                    result = c2 == 0 ? 0 : c2 == 4 ? USB_STALL : USB_ERR;
                } else
                    result = 0;
                stop = 2;
                break;
            }
            if (cc) {
                result = cc == 4 ? USB_STALL : USB_ERR;
                if (usb_log)
                    kprintf("ohci: td %u of %u: condition %u\n", i, n, cc);
                break;
            }
        }
        if (stop == 1 && !result)
            result = USB_ERR;
        e->head = e->tail;          /* empty: halt cleared */
        e->ctl &= ~ED_K;
        if (in && got)
            memcpy(buf + done, bounce, got);
        done += got;
        if (result || stop == 2 || setup || done >= len)
            break;
    }
    e->ctl = ED_K;
    if (result == USB_TIMEOUT && done && !setup)
        return (int)done;           /* part of it went before the device stopped taking it */
    return result ? result : (int)done;
}

/* ------------------------------------------------------- polled pipes */

static void arm(struct ohci *o, u32 i, struct usb_pipe *p)
{
    struct ed *e = slot_ed(o, i);
    struct td *t = slot_td(o, i, 0), *dummy = slot_td(o, i, 1);
    t->ctl = TD_DP_IN | TD_DI_NONE | TD_R | TD_CC_NA;  /* toggle from the ED */
    t->cbp = phys_of(slot_buf(o, i));
    t->be = t->cbp + p->maxp - 1;
    t->next = phys_of(dummy);
    dummy->ctl = 0;
    dummy->next = 0;
    barrier();
    e->tail = phys_of(dummy);
    e->head = phys_of(t) | (e->head & 2);       /* the toggle carry stays, halt goes */
}

static int pipe_open(struct usb_hc *hc, struct usb_pipe *p)
{
    struct ohci *o = hc->priv;
    u32 i = 0;
    while (i < NPIPE && o->slot_used[i])
        i++;
    if (i == NPIPE)
        return -1;
    const struct usb_dev *d = &usb_devs[p->dev];
    o->slot_used[i] = 1;
    p->hcpriv = i;
    struct ed *e = slot_ed(o, i);
    e->ctl = d->addr | (p->ep & 15) << 7 | 2u << 11 | (d->low ? ED_S : 0) | (u32)p->maxp << 16;
    e->head = (d->toggle >> ((p->ep & 15) + 16) & 1) ? 2 : 0;
    arm(o, i, p);
    e->next = o->ihead->next;
    barrier();
    o->ihead->next = phys_of(e);
    return 0;
}

static void pipe_close(struct usb_hc *hc, struct usb_pipe *p)
{
    struct ohci *o = hc->priv;
    u32 i = p->hcpriv, me = phys_of(slot_ed(o, i));
    struct ed *prev = o->ihead;
    for (u32 g = 0; g <= NPIPE && prev->next && prev->next != me; g++)
        prev = (struct ed *)P2V(prev->next);
    slot_ed(o, i)->ctl |= ED_K;
    if (prev->next == me)
        prev->next = slot_ed(o, i)->next;
    next_frame(o);
    next_frame(o);
    o->slot_used[i] = 0;
}

static void poll(struct usb_hc *hc)
{
    struct ohci *o = hc->priv;
    wr(o, HcInterruptStatus, 2);    /* WDH: the done queue is not used */
    for (u32 k = 0; k < USB_MAX_PIPE; k++) {
        struct usb_pipe *p = usb_pipe_at(k);
        if (!p)
            continue;
        struct usb_dev *d = &usb_devs[p->dev];
        if (&usb_hcs[d->hc] != hc)
            continue;
        u32 i = p->hcpriv;
        struct ed *e = slot_ed(o, i);
        struct td *t = slot_td(o, i, 0);
        u32 cc = CC(t->ctl);
        if (cc == 15 || cc == 14)
            continue;               /* still waiting */
        if (cc) {
            if (p->errors < 0xFFFF)
                p->errors++;
            if (cc == 4)
                e->head &= ~2u;     /* a stall: toggle back to DATA0 */
            if (p->errors > 3 && (p->errors & 31) != 0)
                continue;
            arm(o, i, p);
            continue;
        }
        p->errors = 0;
        u32 start = phys_of(slot_buf(o, i));
        u32 n = t->cbp ? t->cbp - start : p->maxp;
        u8 data[64];
        memcpy(data, slot_buf(o, i), n > 64 ? 64 : n);
        arm(o, i, p);
        p->cb(p, data, n > 64 ? 64 : n);
    }
}

static const struct usb_hc_ops ops = { "OHCI", port_status, port_reset, port_disable, xfer, pipe_open, pipe_close, poll };

/* ------------------------------------------------------------- set up */

int ohci_attach(u32 bus, u32 dev, u32 fn)
{
    u32 bar = usb_pci_read(bus, dev, fn, 0x10);
    if ((bar & 1) || !(bar & ~0xFFFu))
        return 0;
    usb_pci_write(bus, dev, fn, 4, (usb_pci_read(bus, dev, fn, 4) & ~0x400u) | 6);   /* memory, bus master, INTx off */
    if (!tds) {
        u32 a = frame_alloc();
        if (!a || !(bounce = usb_bounce(&bounce_phys))) {
            if (a) frame_free(a);
            kprintf("ohci: no memory\n");
            return 0;
        }
        tds = P2V(a);
        tds_phys = a;
        memset(tds, 0, 4096);
    }
    struct ohci *o = heap_alloc(sizeof *o, 1);
    if (!o || !(o->page = usb_dma_page(&o->page_phys))) {
        kprintf("ohci: no memory\n");
        return 0;
    }
    u32 lin = mm_map_device(bar & ~0xFFFu, 4096);
    if (!lin)
        return 0;
    o->r = (volatile u8 *)lin;
    /* from the BIOS: an SMM driver lets go when asked (OwnershipChangeRequest) */
    if (rd(o, HcControl) & CTL_IR) {
        wr(o, HcCommandStatus, CS_OCR);
        u32 t = vtd_ms();
        while ((rd(o, HcControl) & CTL_IR) && vtd_ms() - t < 1000)
            io_wait();
        if (rd(o, HcControl) & CTL_IR) {
            kprintf("ohci: the BIOS does not give up %u:%u.%u\n", bus, dev, fn);
            return 0;
        }
    }
    wr(o, HcInterruptDisable, 0xC000007Fu);
    u32 fmi = rd(o, HcFmInterval) & 0x3FFF;
    if (fmi < 11000 || fmi > 13000)
        fmi = 11999;
    wr(o, HcControl, 0);            /* USB reset */
    usb_delay(50);
    wr(o, HcCommandStatus, CS_HCR);
    u32 t = vtd_ms();
    while ((rd(o, HcCommandStatus) & CS_HCR) && vtd_ms() - t < 10)
        io_wait();
    if (rd(o, HcCommandStatus) & CS_HCR) {
        kprintf("ohci: %u:%u.%u does not come out of reset\n", bus, dev, fn);
        return 0;
    }
    /* now in UsbSuspend: 2 ms to make it operational */
    o->async = (struct ed *)(o->page + 256);
    o->ihead = (struct ed *)(o->page + 272);
    o->async->ctl = ED_K;
    o->async->head = o->async->tail = o->async->next = 0;
    o->ihead->ctl = ED_K;
    o->ihead->head = o->ihead->tail = o->ihead->next = 0;
    for (u32 i = 0; i < 32; i++)
        ((volatile u32 *)o->page)[i] = phys_of(o->ihead);
    wr(o, HcHCCA, o->page_phys);
    wr(o, HcControlHeadED, phys_of(o->async));
    wr(o, HcControlCurrentED, 0);
    wr(o, HcBulkHeadED, 0);
    wr(o, HcBulkCurrentED, 0);
    wr(o, HcInterruptDisable, 0xC000007Fu);
    wr(o, HcInterruptStatus, 0xC000007Fu);
    wr(o, HcControl, CTL_OPER | CTL_CLE | CTL_PLE | 3);    /* operational, control and periodic lists, 4:1 */
    u32 fsmps = (fmi - 210) * 6 / 7;
    wr(o, HcFmInterval, (~rd(o, HcFmInterval) & 0x80000000u) | fsmps << 16 | fmi);
    wr(o, HcPeriodicStart, fmi * 9 / 10);
    wr(o, HcLSThreshold, 0x628);
    /* ports: power on (each port, or all together) */
    u32 da = rd(o, HcRhDescriptorA), nports = da & 0xFF;
    if (nports > 15)
        nports = 15;
    wr(o, HcRhStatus, 0x10000);     /* SetGlobalPower */
    for (u32 i = 0; i < nports; i++)
        wr(o, HcRhPortStatus + i * 4, RH_PPS);
    usb_delay((da >> 24) * 2 + 20);
    struct usb_hc *hc = &usb_hcs[usb_nhc];
    memset(hc, 0, sizeof *hc);
    hc->ops = &ops;
    hc->priv = o;
    hc->nports = nports;
    hc->bus = (u8)bus;
    hc->dev = (u8)dev;
    hc->fn = (u8)fn;
    hc->type = 1;
    usb_nhc++;
    kprintf("usb: OHCI at %u:%u.%u, revision %x, %u root ports\n", bus, dev, fn, rd(o, 0) & 0xFF, nports);
    return 1;
}
