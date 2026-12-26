/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The PC Card socket code (kernel/pccard.c) against a model of an 82365SL
 * and of cards in it: cards that are in at the start, that come, bounce,
 * go, are swapped, do not get ready, have odd descriptions; the machine's
 * sleep; a BIOS's card; adapter ROMs where the window would go. */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#define KERNEL_H
#define TYPES_H
#define CMINT_H
#define KFS_H
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int32_t s32;
#define INIT
#define COLD
#define NELEM(a) (sizeof(a) / sizeof *(a))

static u32 now, taken_irqs, ports_used;
static int kernel_inside, has_cardbus;
static const char *setting;
static u16 ata_lines;
static u32 vtd_ms(void) { return now++; }           /* a loop that waits gets on */
static u32 vtd_ms_seen(void) { return now; }
static void kprintf(const char *f, ...) { (void)f; }
static void io_wait(void) { }
static int bc_busy(void) { return kernel_inside; }
static int ata_sync_busy(void) { return 0; }
static u32 kdrv_lines(void) { return 0; }
static int vpicd_line_busy(u32 irq) { return irq == 10; }
static u32 cm_irqs_in_use(void) { return taken_irqs; }
static int cm_io_in_use(u32 port) { return port == ports_used; }
static const char *vmm_getenv(const char *n) { assert(!strcmp(n, "W98RW_PCCARD")); return setting; }
static int setting_is_off(const char *v) { return v && !strcmp(v, "OFF"); }
static int pci_present(void) { return has_cardbus; }
static int pci_next(u32 bus, int at) { return bus == 0 && at < 0 ? 8 : -1; }
static u32 pci_read(u32 bus, u32 dev, u32 fn, u32 reg) { assert(!bus && dev == 1 && !fn && reg == 8); return 0x06070001; }
static u32 inl(u16 p) { assert(p == 0xCF8); return 0; }
static void outl(u16 p, u32 v) { assert(p == 0xCF8); (void)v; }

/* ------------------------------------------------------------- the model */

struct card { const u8 *cis; u32 n, cor_at; u8 cor, never_ready; };
static struct { u8 reg[64]; struct card *in; u8 live; u32 live_at; } sk[2];
static u8 idx, sockets = 2;
static u8 rom[40 * 4096], *mapped;  /* what is there without a window: FFh, ROMs */
static u8 blocked[40];              /* the chipset does not pass this page on */
static struct { int s; u32 p, card; } win = { -1, 0, 0 };

static void window_back(void)       /* what the CPU wrote reaches the card */
{
    if (win.s < 0)
        return;
    struct card *c = sk[win.s].in;
    if (c && !blocked[win.p] && c->cor_at >> 12 == win.card >> 12)
        c->cor = mapped[win.p * 4096 + (c->cor_at & 4095)];
    memcpy(mapped + win.p * 4096, rom + win.p * 4096, 4096);
    win.s = -1;
}

static void window_open(int s)
{
    const u8 *r = sk[s].reg;
    u32 page = (r[0x10] | (r[0x11] & 15u) << 8), last = (r[0x12] | (r[0x13] & 15u) << 8);
    u32 off = r[0x14] | (r[0x15] & 0x3Fu) << 8;
    assert(page == last && page >= 0xC8 && page < 0xF0 && (r[0x15] & 0xC0) == 0x40);
    for (u32 i = 0; i < 4096; i++)  /* only where nothing else answers */
        assert(rom[(page - 0xC8) * 4096 + i] == 0xFF);
    struct card *c = sk[s].in;
    win.s = s;
    win.p = page - 0xC8;
    win.card = (page + off) << 12 & 0x3FFFFFF;
    if (!c || !sk[s].live || blocked[win.p])
        return;
    u8 *m = mapped + win.p * 4096;
    for (u32 i = 0; i < 4096; i++) {
        u32 a = win.card + i;
        m[i] = a == c->cor_at ? c->cor : !(a & 1) && a / 2 < c->n ? c->cis[a / 2] : 0xFF;
    }
}

static void outb(u16 p, u8 v)
{
    if (p == 0x3E0) {
        idx = v;
        return;
    }
    assert(p == 0x3E1);
    int s = idx >> 6, r = idx & 63;
    if (s >= sockets)
        return;
    if (r == 6)
        window_back();
    if (r < 2 || r == 4)
        return;
    sk[s].reg[r] = v;
    if (r == 6 && (v & 1))
        window_open(s);
    int live = sk[s].in && (sk[s].reg[2] & 0x90) == 0x90 && (sk[s].reg[3] & 0x40);
    if (live != sk[s].live) {
        sk[s].live = (u8)live;
        sk[s].live_at = now;
        if (sk[s].in)
            sk[s].in->cor = 0;
    }
}

static u8 inb(u16 p)
{
    if (p == 0x80)
        return 0;
    if (p != 0x3E1)
        return 0xFF;
    int s = idx >> 6, r = idx & 63;
    if (s >= sockets)
        return 0xFF;
    struct card *c = sk[s].in;
    if (r == 0)
        return 0x83;
    if (r == 1)
        return (u8)((c ? 0x0F : 0) | (sk[s].reg[2] & 0x10 ? 0x40 : 0) |
                    (c && sk[s].live && !c->never_ready && now - sk[s].live_at > 30 ? 0x20 : 0));
    u8 v = sk[s].reg[r];
    if (r == 4) {
        v &= sk[s].reg[5];          /* a change that is not enabled is not told */
        sk[s].reg[4] = 0;
    }
    return v;
}

static u32 mm_map_device(u32 phys, u32 len)
{
    assert(phys == 0xC8000 && len == sizeof rom && !mapped);
    /* the kernel's addresses are 32 bits */
    extern void *mmap(void *, size_t, int, int, int, long);
    mapped = mmap((void *)0x20000000, len, 3, 0x22 | 0x100000, -1, 0);
    assert(mapped == (void *)0x20000000);
    memcpy(mapped, rom, sizeof rom);
    return (u32)(uintptr_t)mapped;
}

static void put(int s, struct card *c)
{
    window_back();
    sk[s].in = c;
    sk[s].reg[4] |= 8;
    if (c)
        c->cor = 0;
    sk[s].live = 0;
    if (c && (sk[s].reg[2] & 0x90) == 0x90 && (sk[s].reg[3] & 0x40)) {
        sk[s].live = 1;             /* into a socket that still has its power */
        sk[s].live_at = now;
    }
}

#include "../../kernel/pccard.c"

/* ------------------------------------------------------------ its driver */

static struct { u8 has, starting, refuses, other, busy; u32 attached, outs, detached, quiets; u8 irq; u16 io; } drv[2];

static int d_attach(const struct pccard *c)
{
    u32 s = c->socket;
    assert(sk[s].in && (sk[s].in->cor & 0x40));
    const u8 *r = sk[s].reg;
    assert((r[6] & 0xDF) == 0x40 && (r[3] & 0x60) == 0x60);
    assert((r[8] | r[9] << 8) == c->io && (r[10] | r[11] << 8) == c->io + 15);
    if (drv[s].starting) {
        drv[s].starting--;
        return 1;
    }
    if (drv[s].refuses)
        return -1;
    if (drv[s].has && drv[s].other)
        return 2;
    drv[s].has = 1;
    drv[s].other = 0;
    drv[s].attached++;
    drv[s].io = c->io;
    return 0;
}
static void d_irq(const struct pccard *c)
{
    assert((sk[c->socket].reg[3] & 15) == c->irq);
    drv[c->socket].irq = c->irq;
}
static void d_out(u32 s) { drv[s].outs++; }
static int d_detach(u32 s)
{
    if (drv[s].busy) {
        drv[s].busy--;
        return 1;
    }
    drv[s].detached++;
    drv[s].has = drv[s].irq = 0;
    return 0;
}
static void d_quiet(u32 s) { drv[s].quiets++; }
const struct pccard_driver ata_card_driver = { 4, 4, 1, d_attach, d_irq, d_out, d_detach, d_quiet };

/* -------------------------------------------------------------- the cards */

static const u8 plain[] = {         /* as a CompactFlash card describes itself */
    0x01, 3, 0xD9, 0x01, 0xFF, 0x15, 11, 4, 1, 'T', 'e', 's', 't', 0, 'C', 'F', 0, 0xFF,
    0x21, 2, 4, 1, 0x1A, 5, 0x01, 3, 0x00, 0x02, 0x0F,
    0x1B, 5, 0x80, 0xC0, 0x20, 0x08, 0x00,                                  /* 0: memory */
    0x1B, 7, 0xC1, 0x41, 0x18, 0x64, 0x30, 0xFC, 0xDE,                      /* 1: 16 ports */
    0x1B, 14, 0x82, 0x41, 0x18, 0xEA, 0x61, 0xF0, 1, 7, 0xF6, 3, 1, 0x30, 0xFC, 0xDE,
    0x14, 0, 0xFF };
/* padding, a power description with two voltages of several bytes, times,
 * and the ports only in a later entry; the register beyond 4 KiB */
static const u8 odd[] = {
    0, 0, 0x01, 3, 0, 0, 0xFF, 0x1A, 5, 0x01, 7, 0x00, 0x18, 0x03, 0x21, 1, 4,
    0x1B, 3, 0x02, 0x08, 0xEA,                                              /* 2: ports with ranges */
    0x1B, 14, 0x47, 0x0E, 0x03, 0xB5, 0x9E, 0x35, 0x05, 0x01, 0x55, 0xE8, 0x92, 0x11, 0x12, 0x64,  /* 7 */
    0xFF };
static const u8 silent[] = { 0x1A, 5, 0x01, 1, 0x00, 0x02, 0x0F, 0x21, 1, 4, 0xFF };    /* no table: configuration 1 */
static const u8 modem[] = { 0x21, 2, 2, 0, 0x1A, 5, 0x01, 1, 0x00, 0x02, 0x0F, 0xFF };
static const u8 junk[] = { 0x21, 250, 1, 2, 3, 0x33, 0xF0, 0x44 };
#define CARD(c, at) { c, sizeof c, at, 0, 0 }
static struct card cf = CARD(plain, 0x200), cf2 = CARD(plain, 0x200), old = CARD(odd, 0x1800),
    bare = CARD(silent, 0x200), fax = CARD(modem, 0x200), bad = CARD(junk, 0x200), dead = { plain, sizeof plain, 0x200, 0, 1 };

static void pass(u32 ms)
{
    for (u32 end = now + ms; (s32)(now - end) < 0; now++)
        pccard_tick();
}

static void start(struct card *a, struct card *b)
{
    memset(sk, 0, sizeof sk);
    memset(socks, 0, sizeof socks);
    memset(drv, 0, sizeof drv);
    sk[0].in = a;
    sk[1].in = b;
    nsocks = 0;
    win.s = -1;
    if (mapped)
        memcpy(mapped, rom, sizeof rom);
    pccard_init();
}

int main(void)
{
    u32 io, n, irq;
    memset(rom, 0xFF, sizeof rom);
    memset(rom, 0x55, 5000);        /* a ROM at C8000, */
    memset(rom + 8 * 4096, 0, 100); /* something at D0000 */
    blocked[9] = 1;                 /* and D1000 does not reach the socket */
    now = ~0u - 20000;              /* the clock wraps on the way */

    sockets = 0;                    /* no controller */
    start(NULL, NULL);
    assert(!nsocks && !pccard_has(PCCARD_SOCKETS, &io, &n, &irq));
    sockets = 2;
    setting = "OFF";
    start(&cf, NULL);
    assert(!nsocks);
    setting = "AUTO";
    has_cardbus = 1;
    start(&cf, NULL);
    assert(!nsocks);
    setting = "ON";                 /* asked for: that bridge too */
    start(NULL, NULL);
    assert(nsocks == 2);
    setting = NULL;
    has_cardbus = 0;

    /* in at the start: ready when the kernel goes on; its IRQ comes later */
    ports_used = 0x18F;
    taken_irqs = 1u << 11;
    drv[0].starting = 0;
    start(&cf, NULL);
    assert(nsocks == 2 && page == 11 && drv[0].attached == 1 && drv[0].io == 0x190 && cf.cor == 0x41 && !drv[0].irq);
    pass(300);
    assert(drv[0].irq == 9);        /* 11 is taken, 10 busy */
    assert(pccard_has(0, &io, &n, &irq) && io == 0x190 && n == 16 && irq == 9 && !pccard_has(1, &io, &n, &irq));
    assert(pccard_has(PCCARD_SOCKETS, &io, &n, &irq) && io == 0x3E0 && n == 2 && !irq);
    pass(3000);
    assert(drv[0].attached == 1 && !drv[0].outs && !pccard_out(0) && pccard_out(1));

    /* the contacts' change is told but it is the same card, configured */
    sk[0].reg[4] |= 8;
    pass(1000);
    assert(drv[0].attached == 1 && !drv[0].outs);

    /* out, while the kernel is inside a request: told at once, let go of later */
    drv[0].busy = 40;
    put(0, NULL);
    pass(260);
    assert(drv[0].outs == 1 && !drv[0].detached && !(sk[0].reg[2] & 0x90));
    pass(100);
    assert(drv[0].detached == 1 && !pccard_has(0, &io, &n, &irq));

    /* in again, the contacts bounce for a while; the disk needs time */
    drv[0].starting = 200;
    for (u32 i = 0; i < 10; i++) {
        put(0, i & 1 ? NULL : &cf);
        pass(90);
    }
    put(0, &old);
    pass(1500);
    assert(drv[0].attached == 2 && drv[0].io == 0x190 && old.cor == 0x47);

    /* another card so quickly that no look saw the socket empty; a driver
     * that waits for the old one is told, however often it asks */
    sk[0].reg[4] |= 8;
    assert(!pccard_out(0) && !pccard_out(0));
    put(0, &cf2);
    assert(pccard_out(0) && pccard_out(0));
    pass(1500);
    assert(drv[0].outs == 2 && drv[0].detached == 2 && drv[0].attached == 3 && cf2.cor == 0x41);

    /* a second card gets ports that... the first one's are known to configmg */
    ports_used = 0x190;
    put(1, &bare);
    pass(1500);
    assert(drv[1].attached == 1 && bare.cor == 0x41 && drv[1].io == 0x180);

    /* asleep: the power is cut, the registers are lost; the same card */
    pccard_sleep();
    assert(drv[0].quiets == 1 && drv[1].quiets == 1 && !(sk[0].reg[2] & 0x10));
    memset(sk[0].reg, 0, 64);
    memset(sk[1].reg, 0, 64);
    sk[0].live = sk[1].live = 0;
    drv[1].other = 1;               /* and another one in socket 1 */
    pccard_wake();
    assert(drv[0].attached == 4 && drv[0].detached == 2 && cf2.cor == 0x41);
    assert((sk[0].reg[3] & 15) == 9);
    pass(1500);
    assert(drv[1].detached == 1 && drv[1].attached == 2 && drv[1].irq);
    pccard_wake();                  /* nothing happened to them */
    assert(drv[0].attached == 4 && drv[1].attached == 2);
    pccard_sleep();
    put(0, NULL);                   /* taken out meanwhile */
    pccard_wake();
    pass(300);
    assert(drv[0].detached == 3 && drv[1].attached == 3);

    /* cards that are not used stay without power until they leave */
    struct card *no[] = { &fax, &bad, &dead };
    for (u32 i = 0; i < 3; i++) {
        put(0, no[i]);
        pass(7000);
        assert(drv[0].attached == 4 && !(sk[0].reg[2] & 0x90) && socks[0].state == S_LEFT);
        put(0, NULL);
        pass(600);
        assert(socks[0].state == S_EMPTY);
    }
    drv[0].refuses = 1;
    put(0, &cf);
    pass(2000);
    assert(socks[0].state == S_LEFT && drv[0].attached == 4);
    drv[0].refuses = 0;
    put(0, &cf2);                   /* and a swapped one is looked at */
    pass(2000);
    assert(drv[0].attached == 5);

    /* one that the kernel is inside a request for a long time for */
    kernel_inside = 1;
    put(0, NULL);
    pass(300);
    put(0, &cf);
    pass(3000);
    assert(drv[0].attached == 5);
    kernel_inside = 0;
    pass(10);
    assert(drv[0].attached == 6);
    pccard_off();
    assert(!sk[0].reg[2 + 1] && !(sk[0].reg[2] & 0x90) && !sk[0].reg[6]);

    /* a card the BIOS uses is left alone until it goes */
    memset(sk, 0, sizeof sk);
    memset(socks, 0, sizeof socks);
    memset(drv, 0, sizeof drv);
    sk[0].in = &cf;
    sk[0].reg[2] = 0x90, sk[0].reg[3] = 0x66, sk[0].reg[6] = 0x40;
    pccard_init();
    pass(2000);
    assert(!drv[0].attached && sk[0].reg[2] == 0x90 && sk[0].reg[3] == 0x66 && sk[0].reg[6] == 0x40);
    pccard_off();
    assert(sk[0].reg[2] == 0x90);
    put(0, NULL);
    pass(600);
    put(0, &cf);
    pass(2000);
    assert(drv[0].attached == 1);
    puts("PC Card sockets: ok");
    return 0;
}
