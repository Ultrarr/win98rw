/* SPDX-License-Identifier: GPL-2.0-or-later
 * ISA Plug and Play: finds the cards by isolation, reads what each of
 * their logical devices needs and gives every device a node
 * ISAPNP\<card id>_DEVnnnn\<serial number>, as Windows 98's ISAPNP.VXD
 * does. cmnode.c finds the driver, chooses the resources and starts it;
 * isapnp_program writes them into the card.
 *
 * Specification: docs/cleanroom/isapnp.md (after "Plug and Play ISA
 * Specification", version 1.0a). */
#include "cmint.h"

#define ADDRESS 0x279
#define WRITE_DATA 0xA79

/* card registers */
#define SET_RD_DATA 0x00
#define ISOLATION 0x01
#define CONFIG_CONTROL 0x02
#define WAIT_FOR_KEY 0x02               /* CONFIG_CONTROL: all cards */
#define RESET_CSN 0x04
#define WAKE 0x03
#define RESOURCE_DATA 0x04
#define STATUS 0x05
#define SET_CSN 0x06
#define LOGICAL_DEVICE 0x07
/* registers of the selected logical device */
#define ACTIVATE 0x30
#define MEM_BASE(i) (0x40 + 8 * (i))    /* 24-bit memory, four of them */
#define IO_BASE(i) (0x60 + 2 * (i))     /* eight */
#define IRQ_SELECT(i) (0x70 + 2 * (i))  /* two; the type follows */
#define DMA_SELECT(i) (0x74 + (i))      /* two */
#define NO_DMA 4

#define NMEM 4
#define NIO 8
#define NIRQ 2
#define NDMA 2

#define MAX_CARDS 8
#define MAX_WANT 96                     /* resources of a device, in all its choices together */
#define MAX_FUNC 32

static u16 rd_port;

/* About n microseconds: a write to port 80h takes one on the ISA bus. */
static void wait_us(u32 n)
{
    while (n--)
        __asm__ volatile("outb %%al, $0x80" ::: "memory");
}

static void reg_w(u8 reg, u8 v)
{
    outb(ADDRESS, reg);
    outb(WRITE_DATA, v);
}

static u8 reg_r(u8 reg)
{
    outb(ADDRESS, reg);
    return inb(rd_port);
}

/* The initiation key: from here on the cards listen. */
static void send_key(void)
{
    outb(ADDRESS, 0);
    outb(ADDRESS, 0);
    u8 k = 0x6A;
    for (u32 i = 0; i < 32; i++) {
        outb(ADDRESS, k);
        k = (u8)(k >> 1 | ((k ^ k >> 1) & 1) << 7);
    }
}

static void cards_wait(void) { reg_w(CONFIG_CONTROL, WAIT_FOR_KEY); }

/* One card out of those without a number: its 9-byte identifier. The
 * cards drive 55h, AAh for a 1 and drop out when they hear another's. 1:
 * a card with a good checksum, 0: none here. */
static int isolate(u8 id[9])
{
    u8 sum = 0x6A;
    memset(id, 0, 9);
    outb(ADDRESS, ISOLATION);
    wait_us(1000);
    for (u32 bit = 0; bit < 72; bit++) {
        u8 a = inb(rd_port);
        wait_us(250);
        u8 b = inb(rd_port);
        wait_us(250);
        u32 one = a == 0x55 && b == 0xAA;
        id[bit / 8] |= (u8)(one << (bit % 8));
        if (bit < 64)
            sum = (u8)(sum >> 1 | (((sum ^ sum >> 1) & 1) ^ one) << 7);
        /* a vendor's first letter is never 0: no card, or no free port */
        if (bit == 7 && !id[0])
            return 0;
    }
    return sum == id[8];
}

/* Numbers the cards from 1; returns how many. Read ports are tried until
 * one works: something else may answer there. */
static u32 find_cards(u8 ids[MAX_CARDS][9])
{
    u32 n = 0;
    send_key();
    reg_w(CONFIG_CONTROL, RESET_CSN);   /* numbers from the BIOS or DOS; what they have stays */
    wait_us(2000);
    for (u32 i = 0; i < 0x20; i++) {
        rd_port = i ? (u16)(0x203 + 0x10 * i) : 0x277;      /* Windows 98's first, then the others */
        if ((rd_port > 0x280 && rd_port < 0x390) || cm_io_in_use(rd_port))
            continue;                   /* network cards are reset by a read there */
        while (n < MAX_CARDS) {
            reg_w(WAKE, 0);             /* those without a number: isolation */
            if (!n) {
                reg_w(SET_RD_DATA, (u8)(rd_port >> 2));
                wait_us(100);
            }
            if (!isolate(ids[n]))
                break;
            reg_w(SET_CSN, (u8)++n);
            wait_us(250);
        }
        if (n)
            break;
    }
    return n;
}

/* ------------------------------------------------------- resource data */

static u32 left;                        /* bytes the card may still have */

/* the next byte of the card's resource data; 0 past the end */
static u8 next(void)
{
    if (!left)
        return 0;
    left--;
    for (u32 i = 0; i < 1000; i++) {
        if (reg_r(STATUS) & 1)
            return reg_r(RESOURCE_DATA);
        wait_us(10);
    }
    left = 0;                           /* it does not answer any more */
    return 0;
}

/* One resource a device asks for. */
struct want {
    u8 type;                            /* ResType_* */
    u8 func;                            /* the choice it is in, 0: in every one */
    u8 info;                            /* the tag's information byte */
    u16 mask;                           /* IRQ, DMA */
    u32 min, max, align, len;           /* memory and I/O */
};

struct ldev {
    struct want w[MAX_WANT];
    u32 n, nfunc;
    u8 prio[MAX_FUNC + 1];              /* 0 good, 1 acceptable, 2 suboptimal */
    u8 version[2];                      /* the card's: specification (BCD), its own */
    char name[48];
    char compat[100];
};

/* a compressed EISA id: "CTL0031" */
static void id_text(const u8 *b, char *o)
{
    static const char hx[] = "0123456789ABCDEF";
    o[0] = (char)('@' + (b[0] >> 2 & 31));
    o[1] = (char)('@' + ((b[0] & 3) << 3 | b[1] >> 5));
    o[2] = (char)('@' + (b[1] & 31));
    for (u32 i = 0; i < 4; i++)
        o[3 + i] = hx[b[2 + i / 2] >> (i & 1 ? 0 : 4) & 15];
    o[7] = 0;
}

static struct want *want(struct ldev *v, u8 type, u8 func, u8 info)
{
    static struct want none;
    struct want *w = v->n < MAX_WANT ? &v->w[v->n++] : &none;
    memset(w, 0, sizeof *w);
    w->type = type;
    w->func = func;
    w->info = info;
    return w;
}

#define W16(o) (b[o] | (u32)b[(o) + 1] << 8)
#define W32(o) (W16(o) | W16((o) + 2) << 16)

/* The descriptors of the logical device being read. Returns the tag that
 * ended it: the next device's (its five bytes in b), or 0 at the end. */
static u32 read_device(struct ldev *v, u8 b[64])
{
    u8 func = 0;
    for (;;) {
        u8 tag = next();
        u32 len = tag & 7, name = tag >> 3;
        if (tag & 0x80) {
            name = tag;
            len = next();
            len |= (u32)next() << 8;
        }
        memset(b, 0, 64);
        for (u32 i = 0; i < len && left; i++) {
            u8 x = next();
            if (i < 63)
                b[i] = x;
        }
        if (!left)
            return 0;
        struct want *w;
        switch (name) {
        case 0x01:
            v->version[0] = b[0];
            v->version[1] = b[1];
            break;
        case 0x02:                      /* logical device id */
            return name;
        case 0x03:                      /* compatible id */
            if (strlen(v->compat) + 10 < sizeof v->compat) {
                char *o = v->compat + strlen(v->compat);
                if (o != v->compat)
                    *o++ = ',';
                *o++ = '*';
                id_text(b, o);
            }
            break;
        case 0x04:
            w = want(v, ResType_IRQ, func, len > 2 ? b[2] : 1);
            w->mask = (u16)W16(0);
            if (w->mask & 4)            /* IRQ 2 is the AT's IRQ 9 */
                w->mask = (u16)((w->mask & ~4u) | 0x200);
            break;
        case 0x05:
            want(v, ResType_DMA, func, b[1])->mask = b[0];
            break;
        case 0x06:                      /* a choice begins */
            if (v->nfunc < MAX_FUNC) {
                func = (u8)++v->nfunc;
                v->prio[func] = len ? b[0] : 1;
            }
            break;
        case 0x07:                      /* what follows is in every choice again */
            func = 0;
            break;
        case 0x08:
            w = want(v, ResType_IO, func, b[0]);
            w->min = W16(1);
            w->max = W16(3);
            w->align = b[5];
            w->len = b[6];
            break;
        case 0x09:                      /* one place, 10 address bits */
            w = want(v, ResType_IO, func, 0);
            w->min = w->max = W16(0) & 0x3FF;
            w->align = 1;
            w->len = b[2];
            break;
        case 0x0F:
            return 0;
        case 0x81:                      /* 24-bit memory, in units of 256 bytes */
            w = want(v, ResType_Mem, func, b[0]);
            w->min = W16(1) << 8;
            w->max = W16(3) << 8;
            w->align = W16(5) ? W16(5) : 0x10000;
            w->len = W16(7) << 8;
            break;
        case 0x82:
            if (!v->name[0])
                memcpy(v->name, b, sizeof v->name - 1);
            break;
        }
    }
}

/* ------------------------------------------------- the device's registers */

static void wake(u32 csn, u32 ldn)
{
    send_key();
    reg_w(WAKE, (u8)csn);
    reg_w(LOGICAL_DEVICE, (u8)ldn);
}

/* Writes the node's resources into its logical device and turns it on, or
 * turns it off. The registers are taken in the order of the descriptors. */
void isapnp_program(struct devnode *d, int on)
{
    struct logconf *l = on ? cm_alloc_conf(d) : NULL;
    u32 mem = 0, io = 0, irq = 0, dma = 0;
    wake(d->csn, d->ldn);
    reg_w(ACTIVATE, 0);
    for (struct resdes *r = l ? l->rd : NULL; r; r = r->next) {
        const u8 *p = r->data;
        if (r->type == ResType_IO && io < NIO) {
            reg_w((u8)IO_BASE(io), p[5]);
            reg_w((u8)(IO_BASE(io++) + 1), p[4]);
        } else if (r->type == ResType_IRQ && irq < NIRQ) {
            reg_w((u8)IRQ_SELECT(irq++), p[2]);
        } else if (r->type == ResType_DMA && dma < NDMA) {
            reg_w((u8)DMA_SELECT(dma++), p[1]);
        } else if (r->type == ResType_Mem && mem < NMEM) {
            reg_w((u8)MEM_BASE(mem), p[6]);
            reg_w((u8)(MEM_BASE(mem++) + 1), p[5]);
        }
    }
    if (l) {
        while (irq < NIRQ)
            reg_w((u8)IRQ_SELECT(irq++), 0);
        while (dma < NDMA)
            reg_w((u8)DMA_SELECT(dma++), NO_DMA);
        while (io < NIO) {
            reg_w((u8)IO_BASE(io), 0);
            reg_w((u8)(IO_BASE(io++) + 1), 0);
        }
        reg_w(ACTIVATE, 1);
    }
    cards_wait();
    d->active = l != NULL;
}

/* ------------------------------------------------------ configurations */

/* What the BIOS put into the register of the nth resource of its type. */
static u32 current(const struct want *w, u32 n)
{
    switch (w->type) {
    case ResType_IO: return n < NIO ? (u32)reg_r((u8)IO_BASE(n)) << 8 | reg_r((u8)(IO_BASE(n) + 1)) : 0;
    case ResType_IRQ: return n < NIRQ ? reg_r((u8)IRQ_SELECT(n)) & 15u : 0;
    case ResType_DMA: return n < NDMA ? reg_r((u8)DMA_SELECT(n)) & 7u : NO_DMA;
    default: return n < NMEM ? (u32)reg_r((u8)MEM_BASE(n)) << 16 | (u32)reg_r((u8)(MEM_BASE(n) + 1)) << 8 : 0;
    }
}

/* Is that one of the values the device can have here? */
static int fits(const struct want *w, u32 v)
{
    if (w->type == ResType_IRQ || w->type == ResType_DMA)
        return w->mask >> v & 1;
    return v >= w->min && v <= w->max;
}

/* A descriptor with its possible values and, unless it is ~0, the one it
 * has now. */
static void add_want(struct logconf *l, const struct want *w, u32 now)
{
    if (!l)
        return;
    int set = now != ~0u;
    if (w->type == ResType_IRQ) {
        u16 d[4] = { (u16)(w->info & 0x0C ? 2 : 0), set ? (u16)now : 0, set ? (u16)(1u << now) : w->mask, 0 };
        cm_rd_add(l, w->type, d, sizeof d);
    } else if (w->type == ResType_DMA) {
        u8 d[4] = { (u8)(w->info & 3 ? 1 : 0), set ? (u8)now : 0, set ? (u8)(1u << now) : (u8)w->mask, 0 };
        cm_rd_add(l, w->type, d, sizeof d);
    } else if (w->type == ResType_IO) {
        u16 align = (u16)~((w->align ? w->align : 1) - 1);
        u32 a = set ? now : w->min, b = (set ? now : w->max) + w->len - 1;
        struct __attribute__((packed)) {
            u16 count, type, base, end, flags;
            u8 alias, decode;
            u16 align, nports, min, max, rflags;
            u8 ralias, rdecode;
        } d = { 1, 12, set ? (u16)now : 0, set ? (u16)b : 0, 0, 0, 0, align, (u16)w->len, (u16)a, (u16)b, 0, 0, 0 };
        d.alias = d.ralias = w->info & 1 ? 0 : 4;       /* 16 address bits or 10 */
        d.decode = d.rdecode = 3;
        cm_rd_add(l, w->type, &d, sizeof d);
    } else {
        u32 a = set ? now : w->min, b = (set ? now : w->max) + w->len - 1;
        struct __attribute__((packed)) {
            u16 count, type;
            u32 base, end;
            u16 flags, res;
            u32 align, nbytes, min, max;
            u16 rflags, rres;
        } d = { 1, 20, set ? now : 0, set ? b : 0, 0, 0, ~(w->align - 1), w->len, a, b, 0, 0 };
        cm_rd_add(l, w->type, &d, sizeof d);
    }
}

/* The resources of choice f, in the order of the descriptors. */
static void add_choice(struct logconf *l, const struct ldev *v, u32 f, int now)
{
    u32 n[5] = { 0 };
    for (u32 i = 0; l && i < v->n; i++) {
        const struct want *w = &v->w[i];
        if (w->func && w->func != f)
            continue;
        u32 c = current(w, n[w->type]++);
        if (!now)
            add_want(l, w, ~0u);
        else if (fits(w, c))
            add_want(l, w, c);
    }
}

/* the choice that has what the BIOS set; ~0 when none does */
static u32 current_choice(const struct ldev *v)
{
    for (u32 f = v->nfunc ? 1 : 0; f <= v->nfunc; f++) {
        u32 n[5] = { 0 }, i = 0;
        for (; i < v->n; i++) {
            const struct want *w = &v->w[i];
            if ((!w->func || w->func == f) && !fits(w, current(w, n[w->type]++)))
                break;
        }
        if (i == v->n)
            return f;
    }
    return ~0u;
}

/* ------------------------------------------------------------- the nodes */

/* CM_Add_Empty_Log_Conf's priorities: the lower, the sooner */
#define LCPRI_DESIRED 0x2000
#define LCPRI_NORMAL 0x3000
#define LCPRI_SUBOPTIMAL 0x5000

static char *put(char *o, const char *s)
{
    while (*s)
        *o++ = *s++;
    *o = 0;
    return o;
}

static char *put_num(char *o, u32 v, u32 base, u32 digits)
{
    o[digits] = 0;
    for (u32 i = digits; i--; v /= base)
        o[i] = "0123456789ABCDEF"[v % base];
    return o + digits;
}

/* A device whose card was in another machine, or another card of the same
 * kind: the driver installed for one serial number serves them all. */
static void same_card(const char *type, struct rkey *to)
{
    struct rkey *tk = reg_open(reg_predef(HKEY_LOCAL_MACHINE), type, 0), *k;
    for (u32 i = 0; to && !reg_str(to, "Driver") && (k = reg_subkey(tk, i)); i++) {
        struct rval *v;
        if (k == to || !reg_str(k, "Driver"))
            continue;
        for (u32 j = 0; (v = reg_value_at(k, j)); j++)
            reg_set(to, v->name, v->type, v->data, v->len);
        kprintf("isapnp: driver %s, as for another card of this kind\n", reg_str(to, "Driver"));
    }
}

/* The node of logical device ldn of card csn. id: the device's own id.
 * The card is awake and ldn selected. */
static void add_node(const u8 card[9], u32 csn, u32 ldn, const u8 *id, const struct ldev *v, const char *card_name)
{
    static const u8 caps[4] = { 0x14 };
    static const u16 prio[] = { LCPRI_DESIRED, LCPRI_NORMAL, LCPRI_SUBOPTIMAL };
    char type[48], n[60], hw[60], ver[12], *o;
    u32 serial = card[4] | (u32)card[5] << 8 | (u32)card[6] << 16 | (u32)card[7] << 24;

    o = put(type, "Enum\\ISAPNP\\");
    id_text(card, o);
    o = put_num(put(o + 7, "_DEV"), ldn, 10, 4);
    o = put(n, type + 5);
    put_num(put(o, "\\"), serial, 16, 8);
    struct devnode *d = cm_node_new(n);
    if (!d)
        return;
    d->csn = (u8)csn;
    d->ldn = (u8)ldn;
    d->st = DN_HAS_MARK | DN_APM_ENUMERATOR;
    d->active = reg_r(ACTIVATE) & 1;
    /* Get_Bus_Info: the bus type and where the device is on it */
    struct { u8 csn, ldn; u16 rd_port; } bus = { (u8)csn, (u8)ldn, rd_port };
    cm_set_bus_info((u32)d, BusType_ISAPNP, sizeof bus, &bus, 0);
    for (u32 f = v->nfunc ? 1 : 0; f <= v->nfunc; f++)
        add_choice(cm_lc_add(d, BASIC_LOG_CONF, f ? prio[v->prio[f] < 2 ? v->prio[f] : 2] : LCPRI_DESIRED), v, f, 0);
    u32 now = d->active ? current_choice(v) : ~0u;
    if (now != ~0u)
        add_choice(cm_lc_add(d, BOOT_LOG_CONF, 1), v, now, 1);

    struct rkey *k = config_dev_key(n, 0, NULL, 1);
    if (k) {
        o = put(hw, "*");
        id_text(id, o);
        o = put(o + 7, ",");
        put(o, type + 5);
        reg_set_str(k, "HardwareID", hw);
        if (v->compat[0])
            reg_set_str(k, "CompatibleIDs", v->compat);
        o = put_num(ver, v->version[0] >> 4, 10, 1);
        o = put_num(put(o, "."), v->version[0] & 15, 10, 1);
        put_num(put(o, "."), v->version[1], 16, 2);
        reg_set_str(k, "HWRevision", ver);
        reg_set(k, "UniqueID", REG_DWORD, &serial, 4);
        reg_set(k, "Capabilities", REG_BINARY, caps, 4);
        same_card(type, k);
        if (!reg_str(k, "DeviceDesc"))  /* DRVINST puts the driver's text here */
            reg_set_str(k, "DeviceDesc", v->name[0] ? v->name : card_name[0] ? card_name : "Unknown Device");
    }
    cm_dyn_key(d);
    kprintf("isapnp: %s (node %x) %s%s: %s, %u choice(s)%s\n", n, (u32)d, hw, v->compat[0] ? " and compatible" : "",
            reg_str(k, "DeviceDesc"), v->nfunc ? v->nfunc : 1,
            !d->active ? ", off" : now == ~0u ? ", on with other resources" : ", on");
    cm_later(d, CM_PEND_NEW);
}

/* The port the cards are read through, as Windows 98 has it: a node, so
 * that nobody else is given it. */
static void port_node(void)
{
    struct devnode *d = cm_node_new("ISAPNP\\READDATAPORT\\0");
    struct want w = { .type = ResType_IO, .info = 1, .align = 4, .len = 4 };
    if (!d)
        return;
    add_want(cm_lc_add(d, ALLOC_LOG_CONF, 1), &w, rd_port & ~3u);
    struct rkey *k = config_dev_key(d->id, 0, NULL, 1);
    if (k) {
        reg_set_str(k, "HardwareID", "ISAPNP\\READDATAPORT");
        reg_set_str(k, "Class", "System");
        reg_set_str(k, "Mfg", "(Standard system devices)");
        reg_set_str(k, "DeviceDesc", "IO read data port for ISA Plug and Play enumerator");
    }
    cm_dyn_key(d);
}

void isapnp_scan(void)
{
    static u8 ids[MAX_CARDS][9];
    static struct ldev v;
    const char *off = vmm_getenv("W98RW_ISAPNP");
    if (off && (off[0] | 0x20) == 'o' && (off[1] | 0x20) == 'f')
        return;
    u32 n = find_cards(ids);
    if (n)
        port_node();
    for (u32 c = 0; c < n; c++) {
        u8 b[64], id[8];
        char name[sizeof v.name], text[8];
        reg_w(WAKE, (u8)(c + 1));
        wait_us(250);
        left = 9 + 4096;
        for (u32 i = 0; i < 9; i++)     /* the identifier comes first again */
            next();
        memset(&v, 0, sizeof v);
        u32 tag = read_device(&v, b);
        u8 version[2] = { v.version[0], v.version[1] };
        memcpy(name, v.name, sizeof name);
        id_text(ids[c], text);
        kprintf("isapnp: card %u: %s %s, read port %x\n", c + 1, text, name, rd_port);
        for (u32 ldn = 0; tag && ldn < 16; ldn++) {
            memcpy(id, b, sizeof id);
            memset(&v, 0, sizeof v);
            memcpy(v.version, version, sizeof version);
            tag = read_device(&v, b);
            reg_w(LOGICAL_DEVICE, (u8)ldn);
            add_node(ids[c], c + 1, ldn, id, &v, name);
        }
    }
    cards_wait();
}
