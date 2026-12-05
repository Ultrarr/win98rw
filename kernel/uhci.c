/* SPDX-License-Identifier: GPL-2.0-or-later
 * UHCI host controllers (Intel PIIX/ICH, VIA), from the Universal Host
 * Controller Interface design guide, revision 1.1.
 *
 * Schedule: every entry of the frame list points to one queue head, the
 * "head"; behind it, one queue head for each polled IN pipe, then the
 * "async" queue head where control and bulk transfers run, one at a time,
 * their transfer descriptors linked depth first (so a bulk transfer moves
 * as many packets in a frame as there is time for). The controller's
 * interrupt stays off (USBINTR 0, legacy PIRQ routing off): usb_tick and
 * the waiting loops read the descriptors.
 *
 * Memory: per controller a page for the frame list and a page for the
 * queue heads and the pipes' descriptors and buffers; one more set shared
 * by all controllers (transfers are synchronous): two pages of transfer
 * descriptors, and usb.c's 16 KiB bounce buffer, so the data of a transfer is
 * physically contiguous whatever buffer the caller has. */
#include "kernel.h"
#include "usb.h"

#define USBCMD 0x00
#define USBSTS 0x02
#define USBINTR 0x04
#define FRNUM 0x06
#define FRBASEADD 0x08
#define SOFMOD 0x0C
#define PORTSC 0x10

#define CMD_RS 0x01
#define CMD_HCRESET 0x02
#define CMD_GRESET 0x04
#define CMD_CF 0x40
#define CMD_MAXP 0x80

#define P_CCS 0x0001
#define P_CSC 0x0002
#define P_PE 0x0004
#define P_PEC 0x0008
#define P_LSDA 0x0100
#define P_PR 0x0200
#define P_WC (P_CSC | P_PEC)

#define LP_T 1                      /* link pointer: terminate */
#define LP_Q 2                      /* to a queue head */
#define LP_VF 4                     /* depth first */

#define TD_ACTIVE (1u << 23)
#define TD_STALL (1u << 22)
#define TD_DBE (1u << 21)
#define TD_BABBLE (1u << 20)
#define TD_NAK (1u << 19)
#define TD_CRCTO (1u << 18)
#define TD_BITSTUFF (1u << 17)
#define TD_ERRS (TD_STALL | TD_DBE | TD_BABBLE | TD_CRCTO | TD_BITSTUFF)
#define TD_IOC (1u << 24)
#define TD_LS (1u << 26)
#define TD_CERR3 (3u << 27)
#define TD_SPD (1u << 29)

#define PID_IN 0x69
#define PID_OUT 0xE1
#define PID_SETUP 0x2D

struct td { volatile u32 link, cs, token, buf; };
struct qh { volatile u32 head, elem; u32 pad[2]; };

#define NTD 512                     /* shared transfer descriptors (two pages) */
#define BOUNCE USB_BOUNCE

/* the shared set */
static struct td *tds;
static u32 tds_phys;
static u8 *bounce;
static u32 bounce_phys;

#define NPIPE 16
struct uhci {
    u16 io;
    u32 *frames;
    struct qh *head, *async;
    u32 head_phys, async_phys;
    /* the page of queue heads: head, async, then per pipe: qh, td, 64-byte buffer */
    u8 *page;
    u32 page_phys;
    u8 slot_used[NPIPE];
};

static inline u16 inw(u16 p) { u16 v; __asm__ volatile("inw %1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline void outw(u16 p, u16 v) { __asm__ volatile("outw %0,%1" :: "a"(v), "Nd"(p)); }
static inline void outl(u16 p, u32 v) { __asm__ volatile("outl %0,%1" :: "a"(v), "Nd"(p)); }
static inline void barrier(void) { __asm__ volatile("" ::: "memory"); }

static u32 phys_of(const void *p) { return V2P(p); }

/* a pipe slot: queue head at 64 + 128 * i, its descriptor 16 bytes on, its buffer at + 64 */
static struct qh *slot_qh(struct uhci *u, u32 i) { return (struct qh *)(u->page + 64 + 128 * i); }
static struct td *slot_td(struct uhci *u, u32 i) { return (struct td *)(u->page + 64 + 128 * i + 16); }
static u8 *slot_buf(struct uhci *u, u32 i) { return u->page + 64 + 128 * i + 64; }

/* wait for the controller to start a new frame: it has let go of what was unlinked */
static void next_frame(struct uhci *u)
{
    u16 f = inw(u->io + FRNUM) & 0x7FF;
    u32 t = vtd_ms();
    while ((inw(u->io + FRNUM) & 0x7FF) == f && vtd_ms() - t < 3)
        io_wait();
}

/* ----------------------------------------------------------- root ports */

static u32 port_status(struct usb_hc *hc, u32 port)
{
    struct uhci *u = hc->priv;
    u16 r = (u16)(u->io + PORTSC + port * 2), v = inw(r);
    u32 s = (v & P_CCS ? PS_CONNECT : 0) | (v & P_PE ? PS_ENABLE : 0) | (v & P_LSDA ? PS_LOW : 0);
    if (v & P_CSC) {
        s |= PS_CHANGE;
        outw(r, (u16)((v & ~P_WC) | P_CSC));
    }
    return s;
}

static int port_reset(struct usb_hc *hc, u32 port)
{
    struct uhci *u = hc->priv;
    u16 r = (u16)(u->io + PORTSC + port * 2);
    outw(r, (u16)((inw(r) & ~P_WC) | P_PR));
    usb_delay(50);                  /* root port reset: 50 ms */
    outw(r, (u16)(inw(r) & ~(P_WC | P_PR)));
    usb_delay(1);
    for (u32 i = 0; i < 10; i++) {
        u16 v = inw(r);
        if (!(v & P_CCS))
            return -1;
        if (v & (P_CSC | P_PEC)) {
            outw(r, (u16)(v & ~P_PR));  /* clears the change bits */
            continue;
        }
        if (v & P_PE) {
            usb_delay(10);          /* reset recovery */
            return (inw(r) & P_LSDA) ? 1 : 0;
        }
        outw(r, (u16)((v & ~P_WC) | P_PE));
        usb_delay(10);
    }
    return -1;
}

static void port_disable(struct usb_hc *hc, u32 port)
{
    struct uhci *u = hc->priv;
    u16 r = (u16)(u->io + PORTSC + port * 2);
    outw(r, (u16)(inw(r) & ~(P_WC | P_PE)));
}

/* ------------------------------------------------- control and bulk */

static u32 token(const struct usb_dev *d, u32 pid, u32 ep, u32 toggle, u32 len)
{
    return ((len ? len - 1 : 0x7FFu) << 21) | toggle << 19 | (ep & 15) << 15 | (u32)d->addr << 8 | pid;
}

static int xfer(struct usb_hc *hc, struct usb_dev *d, u32 ep, const u8 *setup, u8 *buf, u32 len, u32 ms)
{
    struct uhci *u = hc->priv;
    int in = (ep & 0x80) != 0;
    u32 maxp = setup ? d->maxp0 : in ? d->mps_in[ep & 15] : d->mps_out[ep & 15];
    if (setup && (ep & 15))
        return USB_ERR;
    if (!maxp || maxp > 64)
        maxp = 64;
    u32 done = 0;
    int result = 0;
    while (result == 0) {
        u32 chunk = len - done;
        u32 room = (NTD - 2) * maxp;
        if (chunk > BOUNCE)
            chunk = BOUNCE;
        if (chunk > room)
            chunk = room;
        if (setup && chunk < len - done)
            return USB_ERR;         /* a control transfer goes in one piece */
        u32 tbit = (ep & 15) + (in ? 16 : 0);
        u32 toggle = setup ? 1 : (d->toggle >> tbit) & 1;
        u32 cs0 = TD_ACTIVE | TD_CERR3 | (d->low ? TD_LS : 0);
        u32 n = 0;
        if (setup) {
            memcpy(bounce + BOUNCE - 8, setup, 8);
            tds[0].cs = cs0;
            tds[0].token = token(d, PID_SETUP, 0, 0, 8);
            tds[0].buf = bounce_phys + BOUNCE - 8;
            n = 1;
        }
        if (!in && chunk)
            memcpy(bounce, buf + done, chunk);
        u32 first_data = n;
        for (u32 off = 0; off < chunk || (!setup && off == 0 && !chunk); off += maxp) {
            u32 k = chunk - off < maxp ? chunk - off : maxp;
            tds[n].cs = cs0 | (in ? TD_SPD : 0);
            tds[n].token = token(d, in ? PID_IN : PID_OUT, ep, toggle, k);
            tds[n].buf = bounce_phys + off;
            toggle ^= 1;
            n++;
            if (!chunk)
                break;
        }
        u32 status_td = n;
        if (setup) {
            tds[n].cs = cs0;
            tds[n].token = token(d, in && len ? PID_OUT : PID_IN, 0, 1, 0);
            tds[n].buf = 0;
            n++;
        }
        for (u32 i = 0; i < n; i++)
            tds[i].link = i + 1 < n ? (tds_phys + (i + 1) * 16) | LP_VF : LP_T;
        barrier();
        u->async->elem = tds_phys;
        barrier();
        u32 got = 0, i = 0, t0 = vtd_ms();
        int ok = 0;
        while (i < n) {
            u32 cs = tds[i].cs;
            if (cs & TD_ACTIVE) {
                if (inw(u->io + USBSTS) & 0x18) {   /* host system or process error */
                    result = USB_ERR;
                    break;
                }
                if (vtd_ms() - t0 > ms) {
                    result = USB_TIMEOUT;
                    break;
                }
                continue;
            }
            if (cs & TD_ERRS) {
                result = cs & TD_STALL ? USB_STALL : USB_ERR;
                if (usb_log)
                    kprintf("uhci: td %u of %u status %x token %x\n", i, n, cs, tds[i].token);
                break;
            }
            if (i >= first_data && i < status_td) {
                u32 act = (cs + 1) & 0x7FF, want = ((tds[i].token >> 21) + 1) & 0x7FF;
                got += act;
                if (in && act < want) {             /* short packet: the end of the data */
                    d->toggle ^= (u32)!setup << tbit;   /* this packet's toggle was used */
                    if (setup) {
                        u->async->elem = tds_phys + status_td * 16;
                        i = status_td;
                        continue;
                    }
                    ok = 2;
                    break;
                }
                if (!setup)
                    d->toggle ^= 1u << tbit;
            }
            i++;
        }
        if (i >= n)
            ok = ok ? ok : 1;
        u->async->elem = LP_T;
        barrier();
        if (!ok) {
            next_frame(u);
            for (u32 k = 0; k < n; k++)
                tds[k].cs &= ~TD_ACTIVE;
            next_frame(u);
            if (!result)
                result = USB_ERR;
            if (result != USB_TIMEOUT || setup)
                break;              /* a timed-out bulk transfer keeps what did go through */
        }
        if (in && got)
            memcpy(buf + done, bounce, got);
        done += got;
        if (result)
            break;
        if (setup || ok == 2 || done >= len)
            break;
    }
    if (result == USB_TIMEOUT && done && !setup)
        return (int)done;           /* part of it went before the device stopped taking it */
    return result ? result : (int)done;
}

/* ------------------------------------------------------- polled pipes */

static void arm(struct uhci *u, u32 i, const struct usb_dev *d, struct usb_pipe *p)
{
    struct td *t = slot_td(u, i);
    u32 tbit = (p->ep & 15) + 16;
    t->link = LP_T;
    t->buf = phys_of(slot_buf(u, i));
    t->token = token(d, PID_IN, p->ep, (d->toggle >> tbit) & 1, p->maxp);
    barrier();
    t->cs = TD_ACTIVE | TD_CERR3 | (d->low ? TD_LS : 0);
    barrier();
    slot_qh(u, i)->elem = phys_of(t);
}

static int pipe_open(struct usb_hc *hc, struct usb_pipe *p)
{
    struct uhci *u = hc->priv;
    u32 i = 0;
    while (i < NPIPE && u->slot_used[i])
        i++;
    if (i == NPIPE)
        return -1;
    u->slot_used[i] = 1;
    p->hcpriv = i;
    struct qh *q = slot_qh(u, i);
    q->elem = LP_T;
    arm(u, i, &usb_devs[p->dev], p);
    /* in after the head */
    q->head = u->head->head;
    barrier();
    u->head->head = phys_of(q) | LP_Q;
    return 0;
}

static void pipe_close(struct usb_hc *hc, struct usb_pipe *p)
{
    struct uhci *u = hc->priv;
    u32 i = p->hcpriv, me = phys_of(slot_qh(u, i)) | LP_Q;
    struct qh *prev = u->head;
    for (u32 guard = 0; guard <= NPIPE && (prev->head & ~0xFu) != (me & ~0xFu); guard++)
        prev = (struct qh *)P2V(prev->head & ~0xFu);
    if ((prev->head & ~0xFu) == (me & ~0xFu))
        prev->head = slot_qh(u, i)->head;
    slot_qh(u, i)->elem = LP_T;
    next_frame(u);
    u->slot_used[i] = 0;
}

static void poll(struct usb_hc *hc)
{
    struct uhci *u = hc->priv;
    for (u32 k = 0; k < USB_MAX_PIPE; k++) {
        struct usb_pipe *p = usb_pipe_at(k);
        if (!p)
            continue;
        struct usb_dev *d = &usb_devs[p->dev];
        if (&usb_hcs[d->hc] != hc)
            continue;
        u32 i = p->hcpriv;
        struct td *t = slot_td(u, i);
        u32 cs = t->cs;
        if (cs & TD_ACTIVE)
            continue;
        u32 tbit = (p->ep & 15) + 16;
        if (cs & TD_ERRS) {
            if (p->errors < 0xFFFF)
                p->errors++;
            if (cs & TD_STALL)
                d->toggle &= ~(1u << tbit);
            /* a device that stopped answering: try again at the scan (250 ms) */
            if (p->errors > 3 && (p->errors & 31) != 0)
                continue;
            arm(u, i, d, p);
            continue;
        }
        p->errors = 0;
        u32 n = (cs + 1) & 0x7FF;
        d->toggle ^= 1u << tbit;
        u8 data[64];
        memcpy(data, slot_buf(u, i), n > 64 ? 64 : n);
        arm(u, i, d, p);
        p->cb(p, data, n > 64 ? 64 : n);
    }
}

static const struct usb_hc_ops ops = { "UHCI", port_status, port_reset, port_disable, xfer, pipe_open, pipe_close, poll };

/* ------------------------------------------------------------- set up */

int uhci_attach(u32 bus, u32 dev, u32 fn)
{
    u32 bar = usb_pci_read(bus, dev, fn, 0x20);
    if (!(bar & 1) || !(bar & ~3u))
        return 0;
    u16 io = (u16)(bar & 0xFFE0);
    /* the BIOS's legacy keyboard emulation (SMI) and the PIRQ off, its status cleared */
    u32 leg = usb_pci_read(bus, dev, fn, 0xC0);
    usb_pci_write(bus, dev, fn, 0xC0, (leg & 0xFFFF0000u) | 0x8F00);
    usb_pci_write(bus, dev, fn, 4, (usb_pci_read(bus, dev, fn, 4) & ~0x400u) | 5);   /* I/O, bus master, INTx off */
    if (!tds) {
        u32 a = frame_alloc_contig(2);
        if (!a || !(bounce = usb_bounce(&bounce_phys))) {
            if (a) frame_free_contig(a, 2);
            kprintf("uhci: no memory\n");
            return 0;
        }
        tds = P2V(a);
        tds_phys = a;
        memset(tds, 0, 8192);
    }
    struct uhci *u = heap_alloc(sizeof *u, 1);
    u32 fl;
    if (!u || !(u->frames = usb_dma_page(&fl)) || !(u->page = usb_dma_page(&u->page_phys))) {
        kprintf("uhci: no memory\n");
        return 0;
    }
    u->io = io;
    outw(io + USBINTR, 0);
    outw(io + USBCMD, CMD_GRESET);
    usb_delay(11);
    outw(io + USBCMD, 0);
    usb_delay(1);
    outw(io + USBCMD, CMD_HCRESET);
    u32 t = vtd_ms();
    while ((inw(io + USBCMD) & CMD_HCRESET) && vtd_ms() - t < 50)
        io_wait();
    if (inw(io + USBCMD) & CMD_HCRESET) {
        kprintf("uhci: %x does not come out of reset\n", io);
        return 0;
    }
    u->head = (struct qh *)u->page;
    u->async = (struct qh *)(u->page + 32);
    u->head_phys = u->page_phys;
    u->async_phys = u->page_phys + 32;
    u->async->head = LP_T;
    u->async->elem = LP_T;
    u->head->head = u->async_phys | LP_Q;
    u->head->elem = LP_T;
    for (u32 i = 0; i < 1024; i++)
        u->frames[i] = u->head_phys | LP_Q;
    outw(io + USBINTR, 0);
    outw(io + FRNUM, 0);
    outl(io + FRBASEADD, fl);
    outb(io + SOFMOD, 0x40);
    outw(io + USBSTS, 0x3F);
    outw(io + USBCMD, CMD_RS | CMD_CF | CMD_MAXP);
    u32 nports = 0;
    while (nports < 8) {
        u16 v = inw((u16)(io + PORTSC + nports * 2));
        if (v == 0xFFFF || !(v & 0x80))
            break;
        nports++;
    }
    if (nports < 2)
        nports = 2;
    struct usb_hc *hc = &usb_hcs[usb_nhc];
    memset(hc, 0, sizeof *hc);
    hc->ops = &ops;
    hc->priv = u;
    hc->nports = nports;
    hc->bus = (u8)bus;
    hc->dev = (u8)dev;
    hc->fn = (u8)fn;
    hc->type = 0;
    usb_nhc++;
    kprintf("usb: UHCI at %u:%u.%u, ports %x, %u root ports\n", bus, dev, fn, io, nports);
    return 1;
}
