/* SPDX-License-Identifier: GPL-2.0-or-later
 * PC Card (PCMCIA) sockets behind an Intel 82365SL or a controller with
 * its registers, on the ISA bus at 3E0h (docs/cleanroom/pccard.md).
 *
 * A card is found by its card detect pins, powered, reset and asked what
 * it is (the Card Information Structure in its attribute memory); then it
 * gets ports and an interrupt and goes to the driver of its function
 * (pccard.h). All of it is moved on from the timer interrupt, a step at a
 * time: nothing waits for a card. The controller's own interrupt is not
 * used, the sockets are looked at four times a second. */
#include "kernel.h"
#include "kfs.h"
#include "pccard.h"

#define PCIC_INDEX 0x3E0
#define PCIC_DATA 0x3E1

/* the registers of a socket */
#define R_IDENT 0x00
#define R_STATUS 0x01
#define ST_CARD 0x0C                /* both card detect pins */
#define ST_READY 0x20
#define R_POWER 0x02
#define PW_OUT 0x80                 /* the signals reach the card */
#define PW_NORESET 0x40             /* no reset of the controller at a resume */
#define PW_5V 0x11                  /* Vcc on, Vpp the same */
#define R_CONTROL 0x03
#define CT_RUN 0x40                 /* clear: the card is held in reset */
#define CT_IO 0x20                  /* an I/O card: its interrupt, its ports */
#define R_CHANGE 0x04
#define R_CHANGE_ON 0x05
#define CH_CARD 0x08
#define R_WINDOWS 0x06
#define WIN_MEM0 0x01
#define WIN_IO0 0x40
#define WIN_ALL 0xDF
#define R_IOCTL 0x07
#define IO0_AUTO 0x02               /* window 0: the card says which ports are 16 bits wide */
#define R_IO0 0x08                  /* start, stop */
#define R_MEM0 0x10                 /* start, stop, offset */
#define MEM_WAIT 0xC000             /* stop: the longest cycle, attribute memory may be slow */
#define MEM_ATTR 0x4000             /* offset: attribute memory */

/* Times. Those of the PC Card standard are shorter; a card's contacts, its
 * supply and old cards take longer than they should (our choice). */
#define LOOK_MS 250                 /* between two looks at a socket at rest */
#define SETTLE_MS 300               /* the pins without a change before the power comes on */
#define POWER_MS 300                /* the supply is up */
#define RESET_MS 20                 /* the reset is held with it, and passed by before the card is asked */
#define READY_MS 5000               /* a card not ready after this long is not used */
#define ATTACH_MS 10000             /* the same for its driver */

enum {
    S_NONE,                         /* no such socket */
    S_EMPTY,
    S_LEFT,                         /* a card nobody here wants, or the BIOS's or DOS's: until it leaves */
    S_SETTLE,                       /* it came just now */
    S_POWER, S_RESET, S_READY,      /* on its way: what is waited for */
    S_ATTACH,                       /* its driver looks at it */
    S_ON,
    S_GOING,                        /* it is out, its driver has not let go of it yet */
};

static struct socket {
    u8 state;
    u8 index;                       /* its first register */
    u8 noirq;                       /* no line was free */
    u8 changed;                     /* the detect pins changed, and nobody looked why yet */
    u8 cfg;                         /* the configuration index, written to the COR */
    u32 at;                         /* vtd_ms: when it is looked at next */
    u32 until;                      /* S_READY, S_ATTACH: given up then */
    u32 cor;                        /* the Configuration Option Register's address in attribute memory */
    const struct pccard_driver *drv;
    struct pccard c;
} socks[PCCARD_SOCKETS];
static u32 nsocks;                  /* 0: no controller */

static const struct pccard_driver *const drivers[] = { &ata_card_driver };

static u8 rd(const struct socket *s, u32 r)
{
    outb(PCIC_INDEX, (u8)(s->index + r));
    return inb(PCIC_DATA);
}

static void wr(const struct socket *s, u32 r, u8 v)
{
    outb(PCIC_INDEX, (u8)(s->index + r));
    outb(PCIC_DATA, v);
}

static void wr16(const struct socket *s, u32 r, u32 v)
{
    wr(s, r, (u8)v);
    wr(s, r + 1, (u8)(v >> 8));
}

static int card_in(const struct socket *s) { return (rd(s, R_STATUS) & ST_CARD) == ST_CARD; }

/* ------------------------------------------------------- attribute memory
 * A page of the address range of adapter ROMs is a window into it. Any
 * page will do that nothing answers in (it reads FFh) and that the
 * chipset lets through to the ISA bus; whether it does shows when a card
 * is read there. */
#define ROMS 0xC8000u               /* .. EFFFF: between the video and the system BIOS */
#define ROM_PAGES 40
static u8 *roms;                    /* those addresses, not cached */
static u8 page;                     /* the page in use + 1 */

static u8 *window(const struct socket *s, u32 p, u32 card)
{
    u32 host = (ROMS >> 12) + p;
    wr(s, R_WINDOWS, 0);
    wr16(s, R_MEM0, host);
    wr16(s, R_MEM0 + 2, host | MEM_WAIT);
    wr16(s, R_MEM0 + 4, (((card >> 12) - host) & 0x3FFF) | MEM_ATTR);
    wr(s, R_WINDOWS, WIN_MEM0);
    io_wait();
    return roms + p * 4096 + (card & 4095);
}

static int page_free(u32 p)
{
    for (u32 o = 0; o < 4096; o += 36)
        if (*(volatile u32 *)(roms + p * 4096 + o) != ~0u)
            return 0;
    return 1;
}

/* the byte at an address of attribute memory, or a write to it; the I/O
 * window is open again after it if the card is in use */
static u8 attribute(const struct socket *s, u32 addr, int v)
{
    volatile u8 *p = window(s, page - 1u, addr);
    if (v >= 0)
        *p = (u8)v;
    u8 b = *p;
    wr(s, R_WINDOWS, s->state == S_ON ? WIN_IO0 : 0);
    return b;
}

/* ------------------------------------------------------- what the card is
 * The Card Information Structure: tuples of a code, a length and as many
 * bytes, one byte at every even address. */
#define CIS_MAX 2048                /* bytes of it in the window */
#define T_NULL 0x00
#define T_VERS_1 0x15
#define T_CONFIG 0x1A
#define T_CFTABLE 0x1B
#define T_FUNCID 0x21
#define T_END 0xFF

struct cis {
    volatile const u8 *at;
    u32 cor;
    u8 func, has_config, has_func, cfg;
    char name[48];
};

static u8 cb(const struct cis *c, u32 i) { return i < CIS_MAX ? c->at[2 * i] : 0xFF; }

/* past a value that goes on while bit 7 of its bytes is set */
static u32 extended(const struct cis *c, u32 i, u32 end)
{
    while (i < end && (cb(c, i++) & 0x80))
        ;
    return i;
}

/* the I/O space byte of a configuration table entry at i..end: the address
 * lines it decodes in bits 0-4, bit 7 when it lists ranges. -1: the entry
 * says nothing about I/O. *dflt: what the last default entry said. */
static int entry_io(const struct cis *c, u32 i, u32 end, int *dflt)
{
    u8 first = cb(c, i++);
    if (first & 0x80)
        i++;                        /* the interface */
    u8 has = cb(c, i++);
    for (u32 k = has & 3; k && i < end; k--)    /* Vcc, Vpp1, Vpp2 */
        for (u8 which = cb(c, i++); which; which &= (u8)(which - 1))
            i = extended(c, i, end);
    if ((has & 4) && i < end) {     /* wait, ready and reserved times */
        u8 t = cb(c, i++);
        if ((t & 3) != 3)
            i = extended(c, i, end);
        if ((t >> 2 & 7) != 7)
            i = extended(c, i, end);
        if ((t >> 5) != 7)
            i = extended(c, i, end);
    }
    int io = (has & 8) && i < end ? cb(c, i) : *dflt;
    if (first & 0x40)
        *dflt = io;
    return io;
}

static const struct pccard_driver *driver_of(const struct cis *c)
{
    for (u32 i = 0; i < NELEM(drivers); i++)
        if (c->has_func && drivers[i]->func == c->func)
            return drivers[i];
    return NULL;
}

/* Reads the tuples at c->at: 1 if they are a description, with an end and
 * a configuration register */
static COLD int parse(struct cis *c)
{
    u32 i = 0, end;
    for (u8 t; i < CIS_MAX && (t = cb(c, i)) != T_END; i = end) {
        end = i + 1;
        if (t == T_NULL)
            continue;
        u32 n = cb(c, i + 1);
        i += 2;
        end = i + n;
        if (n == 0xFF)
            return c->has_config;   /* the last tuple, by its link */
        if (end > CIS_MAX)
            return 0;
        if (t == T_FUNCID && n && !c->has_func) {
            c->func = cb(c, i);
            c->has_func = 1;
        } else if (t == T_CONFIG && n >= 3 && !c->has_config) {
            for (u32 k = 0; k <= (cb(c, i) & 3u) && k + 2 < n; k++)
                c->cor |= (u32)cb(c, i + 2 + k) << (8 * k);
            c->has_config = 1;
        } else if (t == T_VERS_1 && n > 2 && !c->name[0]) {
            u32 k = 0;
            for (u32 j = i + 2; j < end && k < sizeof c->name - 1 && cb(c, j) != 0xFF; j++) {
                u8 ch = cb(c, j);
                if (ch < ' ' || ch > '~')
                    ch = ' ';
                if (ch != ' ' || (k && c->name[k - 1] != ' '))
                    c->name[k++] = (char)ch;
            }
            while (k && c->name[k - 1] == ' ')
                k--;
            c->name[k] = 0;
        }
    }
    return i < CIS_MAX && c->has_config;
}

/* the configuration with 1 << lines ports wherever the socket puts them */
static COLD u8 find_config(const struct cis *c, u32 lines, u8 otherwise)
{
    int dflt = -1;
    for (u32 i = 0; i < CIS_MAX;) {
        u8 t = cb(c, i++);
        if (t == T_END)
            break;
        if (t == T_NULL)
            continue;
        u32 n = cb(c, i++);
        if (n == 0xFF)
            break;
        if (t == T_CFTABLE && n >= 2) {
            int io = entry_io(c, i, i + n, &dflt);
            if (io >= 0 && (io & 0x80) == 0 && (io & 0x1Fu) == lines && (io & 0x40) && (cb(c, i) & 0x3F))
                return cb(c, i) & 0x3F;
        }
        i += n;
    }
    return otherwise;
}

static COLD int read_card(struct socket *s, struct cis *c)
{
    if (!roms && !(roms = (u8 *)mm_map_device(ROMS, ROM_PAGES * 4096)))
        return 0;
    for (u32 k = 0; k < ROM_PAGES; k++) {
        /* D0000h up first: mostly free where the adapters' ROMs are not */
        u32 p = page ? page - 1u : (k + 8) % ROM_PAGES;
        if (!page)
            wr(s, R_WINDOWS, 0);
        if (page || page_free(p)) {
            memset(c, 0, sizeof *c);
            c->at = window(s, p, 0);
            if (parse(c)) {
                if (!page)
                    kprintf("pccard: attribute memory at %x\n", ROMS + p * 4096);
                page = (u8)(p + 1);
                return 1;
            }
            wr(s, R_WINDOWS, 0);
        }
        if (page)
            break;
    }
    return 0;
}

/* ------------------------------------------------------ ports, interrupt */

static int ports_free(u32 io, u32 n)
{
    for (u32 i = 0; i < n; i++)
        if (cm_io_in_use(io + i) || inb((u16)(io + i)) != 0xFF)
            return 0;
    return 1;
}

static COLD u16 find_ports(u32 n)
{
    static const u16 at[] = { 0x180, 0x190, 0x1A0, 0x1B0, 0x140, 0x150, 0x340, 0x350 };
    for (u32 i = 0; i < NELEM(at); i++)
        if (ports_free(at[i], n))
            return at[i];
    return 0;
}

/* a line nobody has: not a serial or parallel port's, not a PCI device's,
 * not one that configmg gave out; 5 and 7 are left to sound cards */
static COLD u8 find_irq(void)
{
    static const u8 order[] = { 11, 10, 9, 15, 3 };
    u32 taken = cm_irqs_in_use() | kdrv_lines() | ata_lines;
    for (u32 i = 0; i < NELEM(order); i++)
        if (!(taken >> order[i] & 1) && !vpicd_line_busy(order[i]))
            return order[i];
    return 0;
}

int pccard_has(u32 i, u32 *io, u32 *n, u32 *irq)
{
    if (i == PCCARD_SOCKETS && nsocks) {
        *io = PCIC_INDEX;
        *n = 2;
        *irq = 0;
        return 1;
    }
    const struct socket *s = &socks[i];
    if (i >= nsocks || !s->c.io)
        return 0;
    *io = s->c.io;
    *n = 1u << s->drv->lines;
    *irq = s->c.irq;
    return 1;
}

/* The card becomes an I/O card with the ports it was given. */
static COLD void configure(struct socket *s)
{
    wr(s, R_CONTROL, CT_RUN | CT_IO | s->c.irq);
    attribute(s, s->cor, s->cfg | 0x40);    /* bit 6: the interrupt is a level, held until it is served */
    wr16(s, R_IO0, s->c.io);
    wr16(s, R_IO0 + 2, s->c.io + (1u << s->drv->lines) - 1);
    wr(s, R_IOCTL, IO0_AUTO);
    wr(s, R_WINDOWS, WIN_IO0);
}

/* ------------------------------------------------------------ the socket */

static void power_off(struct socket *s)
{
    wr(s, R_WINDOWS, 0);
    wr(s, R_CONTROL, 0);
    wr(s, R_POWER, PW_NORESET);
}

static void next(struct socket *s, u8 state, u32 ms)
{
    s->state = state;
    s->at = vtd_ms() + ms;
}

/* nobody wants the card: without power until it leaves */
static COLD void leave_it(struct socket *s, const char *why)
{
    kprintf("pccard: socket %u: %s\n", (u32)(s - socks), why);
    power_off(s);
    s->c.io = 0;
    s->c.irq = 0;
    s->drv = NULL;
    next(s, S_LEFT, LOOK_MS);
}

/* the card is powered and ready: what is it, who takes it? */
static COLD void look(struct socket *s)
{
    struct cis c;
    if (s->drv) {                   /* after a sleep: as before */
        configure(s);
        s->until = vtd_ms() + ATTACH_MS;
        next(s, S_ATTACH, 0);
        return;
    }
    if (!read_card(s, &c)) {
        leave_it(s, "a card without a readable description, not used");
        return;
    }
    kprintf("pccard: socket %u: \"%s\", function %x\n", (u32)(s - socks), c.name, c.has_func ? c.func : 0xFFu);
    if (!(s->drv = driver_of(&c))) {
        leave_it(s, "no driver for it");
        return;
    }
    s->cor = c.cor;
    s->cfg = find_config(&c, s->drv->lines, s->drv->index);
    wr(s, R_WINDOWS, 0);
    s->noirq = 0;
    s->c.irq = 0;
    s->c.func = c.func;
    s->c.io = find_ports(1u << s->drv->lines);
    if (!s->c.io) {
        leave_it(s, "no free ports for it");
        return;
    }
    configure(s);
    kprintf("pccard: socket %u: configuration %u, ports %x\n", (u32)(s - socks), s->cfg, s->c.io);
    s->until = vtd_ms() + ATTACH_MS;
    next(s, S_ATTACH, 0);
}

/* It is out, or was out for a moment. Its driver hears of it at once; it
 * lets go of the card when it can. */
static COLD void gone(struct socket *s)
{
    u32 i = (u32)(s - socks);
    if (s->state != S_GOING) {
        kprintf("pccard: socket %u: the card is out\n", i);
        if (s->drv)
            s->drv->out(i);
        power_off(s);
        s->state = S_GOING;
    }
    if (s->drv && s->drv->detach(i)) {
        s->at = vtd_ms();           /* the next tick */
        return;
    }
    s->drv = NULL;
    s->c.io = 0;
    s->c.irq = 0;
    next(s, S_EMPTY, 0);
}

/* The pins told of a change and yet a card is in: is it still the one that
 * was set up? One that came since has not been configured. */
static int same_card(struct socket *s)
{
    if (s->state != S_ON || (attribute(s, s->cor, -1) & 0x3F) != s->cfg)
        return 0;
    s->changed = 0;
    return 1;
}

static int changed(struct socket *s)
{
    s->changed |= rd(s, R_CHANGE) & CH_CARD;    /* reading clears it */
    return s->changed;
}

/* also for a driver that waits with interrupts off, when no tick comes */
int pccard_out(u32 i)
{
    struct socket *s = &socks[i];
    if (s->state != S_NONE && card_in(s) && (!changed(s) || same_card(s)))
        return 0;
    s->at = vtd_ms();               /* the next tick takes the card out */
    return 1;
}

static void turn(struct socket *s)
{
    if (s->state == S_GOING) {
        gone(s);
        return;
    }
    int in = card_in(s), other = changed(s);
    if (s->state == S_EMPTY) {
        s->changed = 0;
        if (in)
            next(s, S_SETTLE, SETTLE_MS);
        else
            next(s, S_EMPTY, LOOK_MS);
        return;
    }
    if (s->state == S_SETTLE && (!in || other)) {
        s->changed = 0;
        next(s, in ? S_SETTLE : S_EMPTY, in ? SETTLE_MS : LOOK_MS);
        return;
    }
    if (!in || (other && !same_card(s))) {
        gone(s);
        return;
    }
    switch (s->state) {
    case S_SETTLE:
        power_off(s);
        wr(s, R_CHANGE_ON, CH_CARD);    /* the change is told (without an interrupt) */
        wr(s, R_POWER, PW_NORESET | PW_5V);
        next(s, S_POWER, POWER_MS);
        return;
    case S_POWER:                   /* the signals, with the card in reset */
        wr(s, R_POWER, PW_OUT | PW_NORESET | PW_5V);
        next(s, S_RESET, RESET_MS);
        return;
    case S_RESET:
        wr(s, R_CONTROL, CT_RUN);
        s->until = vtd_ms() + READY_MS;
        next(s, S_READY, RESET_MS);
        return;
    case S_READY:
        if (rd(s, R_STATUS) & ST_READY)
            look(s);
        else if ((s32)(vtd_ms() - s->until) >= 0)
            leave_it(s, "the card does not get ready");
        else
            s->at = vtd_ms() + 10;
        return;
    case S_ATTACH: {
        if (bc_busy() || ata_sync_busy())
            return;                 /* the kernel is inside a disk request */
        int r = s->drv->attach(&s->c);
        if (!r) {
            next(s, S_ON, LOOK_MS);
        } else if (r == 2) {
            gone(s);
        } else if (r < 0 || (s32)(vtd_ms() - s->until) >= 0) {
            if (s->drv->detach(s->c.socket))
                return;
            leave_it(s, "its driver cannot use it");
        }
        return;
    }
    }
    s->at = vtd_ms() + LOOK_MS;
}

void pccard_tick(void)
{
    if (!nsocks)
        return;
    u32 now = vtd_ms_seen();
    for (u32 i = 0; i < nsocks; i++) {
        struct socket *s = &socks[i];
        if ((s32)(now - s->at) < 0)
            continue;
        turn(s);
        /* The machine runs, so configmg knows what everybody has: a line.
         * Until then, and without one, the card is polled. */
        if (s->state == S_ON && !s->c.irq && !s->noirq && !ata_sync_busy()) {
            s->c.irq = find_irq();
            s->noirq = !s->c.irq;
            wr(s, R_CONTROL, CT_RUN | CT_IO | s->c.irq);
            if (s->c.irq)
                s->drv->irq(&s->c);
            else
                kprintf("pccard: socket %u: no free IRQ, polled\n", i);
        }
    }
}

/* until no card is on its way any more: at the start and after a sleep,
 * when nothing else runs yet (else the ticks go on with them) */
static COLD void settle(void)
{
    u32 t0 = vtd_ms();
    for (u32 i = 0; i < nsocks; i++) {
        struct socket *s = &socks[i];
        while (s->state >= S_SETTLE && s->state != S_ON && !bc_busy() && !ata_sync_busy() &&
               vtd_ms() - t0 < READY_MS + ATTACH_MS)
            if ((s32)(vtd_ms() - s->at) >= 0)
                turn(s);
    }
}

COLD void pccard_sleep(void)
{
    for (u32 i = 0; i < nsocks; i++)
        if (socks[i].state == S_ON) {
            socks[i].drv->quiet(i);
            power_off(&socks[i]);
        }
}

/* The BIOS may have cut the sockets' power and forgotten the registers. A
 * card that was in use is set up as it was, before a program can ask for
 * it; its driver finds out if it is another one. */
COLD void pccard_wake(void)
{
    for (u32 i = 0; i < nsocks; i++) {
        struct socket *s = &socks[i];
        if (s->state == S_ON && (rd(s, R_WINDOWS) & WIN_IO0) && (rd(s, R_POWER) & PW_OUT) && card_in(s) &&
            same_card(s)) {
            wr(s, R_CHANGE_ON, CH_CARD);
            continue;               /* nothing happened to it */
        }
        if (s->state == S_ON && card_in(s)) {
            rd(s, R_CHANGE);
            s->changed = 0;
            next(s, S_SETTLE, 0);
        } else if (s->state > S_SETTLE && s->state != S_GOING) {
            gone(s);
        }
    }
    settle();
}

COLD void pccard_off(void)
{
    for (u32 i = 0; i < nsocks; i++)
        if (socks[i].state != S_LEFT)
            power_off(&socks[i]);
}

/* ------------------------------------------------------------- the start */

/* A CardBus bridge has these registers as well, but its sockets take cards
 * of 3.3 V and less, which 5 V would damage, and only its own registers
 * tell their voltage. */
static INIT int cardbus(void)
{
    if (!pci_present())
        return 0;
    u32 old = inl(0xCF8);
    int yes = 0;
    for (u32 bus = 0; bus < 8 && !yes; bus++)
        for (int at = -1; (at = pci_next(bus, at)) >= 0 && !yes;)
            yes = pci_read(bus, (u32)at >> 3, (u32)at & 7, 8) >> 16 == 0x0607;
    outl(0xCF8, old);
    return yes;
}

/* a socket of an 82365 or a compatible: its identification, and a register
 * that keeps what is written to it */
static INIT int is_socket(const struct socket *s)
{
    u8 id = rd(s, R_IDENT);
    if ((id & 0xF0) != 0x80 || !(id & 0x0F))
        return 0;
    u8 old = rd(s, R_MEM0 + 8);     /* memory window 1's start */
    int ok = 1;
    for (u32 v = 0x55; v <= 0xAA && ok; v += 0x55) {
        wr(s, R_MEM0 + 8, (u8)v);
        inb(0x80);                  /* another value on the bus */
        ok = rd(s, R_MEM0 + 8) == v;
    }
    wr(s, R_MEM0 + 8, old);
    return ok;
}

INIT void pccard_init(void)
{
    const char *sw = vmm_getenv("W98RW_PCCARD");
    if (setting_is_off(sw))
        return;
    int force = sw && (sw[0] | 0x20) == 'o';
    u32 n = 0;
    for (; n < PCCARD_SOCKETS; n++) {
        struct socket *s = &socks[n];
        s->index = (u8)(n * 0x40);
        s->c.socket = (u8)n;
        if (!is_socket(s))
            break;
    }
    if (!n)
        return;
    if (!force && cardbus()) {
        kprintf("pccard: a CardBus bridge: its sockets are left alone (W98RW_PCCARD)\n");
        return;
    }
    kprintf("pccard: %u sockets, controller %x\n", n, rd(&socks[0], R_IDENT));
    nsocks = n;
    for (u32 i = 0; i < n; i++) {
        struct socket *s = &socks[i];
        rd(s, R_CHANGE);
        if (!card_in(s)) {
            power_off(s);
            next(s, S_EMPTY, 0);
        } else if (!force && (rd(s, R_WINDOWS) & WIN_ALL) && (rd(s, R_POWER) & 0x10)) {
            /* the BIOS's (a floppy drive on a card, the disk the machine
             * started from), or a DOS driver's */
            kprintf("pccard: socket %u: its card is in use already, left alone\n", i);
            next(s, S_LEFT, LOOK_MS);
        } else {
            next(s, S_SETTLE, 0);
        }
    }
    settle();
}
