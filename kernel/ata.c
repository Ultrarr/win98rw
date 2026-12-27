/* SPDX-License-Identifier: GPL-2.0-or-later
 * IDE/ATA hard disks in protected mode, by programmed I/O or, on a PCI
 * IDE controller the BIOS set up for it, by bus master DMA
 * (docs/cleanroom/disk.md, "ATA disks").
 *
 * The two legacy channels (1F0h/3F6h and 170h/376h), master and slave,
 * and a channel for each PC Card socket, with the ports and the interrupt
 * its card got there ("cards" below).
 * A device is found by IDENTIFY DEVICE; ATAPI devices (CD-ROM drives)
 * answer with their signature. A disk and a CD-ROM drive on one channel are
 * both ours, and take turns: one request goes at a time. The channel is
 * left alone where someone else would program it too (ata_init). A request
 * is moved on by the drive's interrupt (IRQ 14/15, the kernel's own line):
 * the kernel waits for it with interrupts on, and writes the cache back
 * in the background ("requests" below). LBA28, LBA48 for disks beyond
 * 128 GiB, CHS with the drive's current geometry for disks without LBA
 * (the BIOS has set it with INITIALIZE DEVICE PARAMETERS). A channel is
 * reset only when a drive does not answer, and then gets that geometry
 * back (reset_channel). */
#include "kernel.h"
#include "bootinfo.h"
#include "kfs.h"
#include "vmmint.h"
#include "pccard.h"

struct ata_dev ata[ATA_MAX];
u32 ata_count;
u32 ata_atapi;                      /* bit n: channel n has an ATAPI device */
struct atapi_dev atapi[ATAPI_MAX];
u32 atapi_count;

#define ST_BSY 0x80
#define ST_DRDY 0x40
#define ST_DF 0x20
#define ST_DRQ 0x08
#define ST_ERR 0x01
#define SPIN 20000000u              /* status polls before a timeout: seconds on any machine */


#define CH_CARD 2                   /* channel CH_CARD + n: the card in PC Card socket n */
#define CHANS (CH_CARD + PCCARD_SOCKETS)
static struct chan {
    u16 io, ctl;
    u8 irq;                         /* 14, 15; a card's: 0 without one */
    u8 on;                          /* the IRQ is the kernel's: requests may wait for it */
    u8 nien;                        /* as last written to the control register */
    u8 lost;                        /* interrupts that did not come */
    u8 gone;                        /* the card was pulled out */
    u32 irqs;                       /* the interrupts that moved a request on */
} chans[CHANS] = { { .io = 0x1F0, .ctl = 0x3F6, .irq = 14, .nien = 2 }, { .io = 0x170, .ctl = 0x376, .irq = 15, .nien = 2 } };

static u16 io_of(u32 ch) { return chans[ch].io; }
static u16 ctl_of(u32 ch) { return chans[ch].ctl; }
static u32 ch_of(u16 io)
{
    u32 ch = 0;
    while (ch < CHANS - 1 && chans[ch].io != io)
        ch++;
    return ch;
}

/* The card of channel ch is not there any more: its registers read FFh,
 * busy for ever, and no wait for it may go on. */
static int pulled(u32 ch)
{
    if (ch >= CH_CARD && !chans[ch].gone && pccard_out(ch - CH_CARD))
        chans[ch].gone = 1;
    return chans[ch].gone;
}

static inline void ins16(u16 p, void *d, u32 n)
{
    __asm__ volatile("cld; rep insw" : "+D"(d), "+c"(n) : "d"(p) : "memory");
}
static inline void outs16(u16 p, const void *s, u32 n)
{
    __asm__ volatile("cld; rep outsw" : "+S"(s), "+c"(n) : "d"(p) : "memory");
}

/* n sectors between the data register and memory: 32 bits at a time where
 * the controller takes that (io32_check), half the bus cycles */
static void data_in(const struct ata_dev *d, u8 *p, u32 n)
{
    if (d->io32)
        __asm__ volatile("cld; rep insl" : "+D"(p), "+c"((u32){ n * 128 }) : "d"(d->io) : "memory");
    else
        ins16(d->io, p, n * 256);
}
static void data_out(const struct ata_dev *d, const u8 *p, u32 n)
{
    if (d->io32)
        __asm__ volatile("cld; rep outsl" : "+S"(p), "+c"((u32){ n * 128 }) : "d"(d->io) : "memory");
    else
        outs16(d->io, p, n * 256);
}

static void delay400(u16 ctl)
{
    for (u32 i = 0; i < 4; i++)
        inb(ctl);                   /* the alternate status: 100 ns or more each */
}

/* BSY clear; the status then, or 0xFF on a timeout */
static u8 wait_idle(u16 io)
{
    for (u32 i = 0; i < SPIN; i++) {
        u8 s = inb(io + 7);
        if (!(s & ST_BSY))
            return s;
        if (!(i & 255) && pulled(ch_of(io)))
            break;
    }
    return 0xFF;
}

/* BSY clear and DRQ (or an error) */
static u8 wait_drq(u16 io)
{
    for (u32 i = 0; i < SPIN; i++) {
        u8 s = inb(io + 7);
        if (!(s & ST_BSY) && (s & (ST_DRQ | ST_ERR | ST_DF)))
            return s;
        if (!(i & 255) && pulled(ch_of(io)))
            break;
    }
    return 0xFF;
}

/* a status of wait_drq: the drive wants or has data; refused: an error, or none came */
static int wants_data(u8 s) { return s != 0xFF && !(s & (ST_ERR | ST_DF)) && (s & ST_DRQ); }
static int refused(u8 s) { return s == 0xFF || (s & (ST_ERR | ST_DF)); }

static void select_at(u16 io, u16 ctl, int slave, u8 head_bits)
{
    outb(io + 6, (u8)(0xA0 | (slave ? 0x10 : 0) | head_bits));
    delay400(ctl);
}

static void select(const struct ata_dev *d, u8 head_bits) { select_at(d->io, d->ctl, d->slave, head_bits); }

/* the drive selected and ready for a command: 0, or -1 if it stays busy */
static int select_idle(u16 io, u16 ctl, int slave, u8 head_bits)
{
    if (wait_idle(io) == 0xFF)
        return -1;
    select_at(io, ctl, slave, head_bits);
    return wait_idle(io) == 0xFF ? -1 : 0;
}

static COLD void model(char *dst, const u16 *id)
{
    u32 n = 0;
    for (u32 w = 27; w <= 46; w++) {
        dst[n++] = (char)(id[w] >> 8);
        dst[n++] = (char)id[w];
    }
    while (n && dst[n - 1] == ' ')
        n--;
    dst[n] = 0;
}

/* IDENTIFY DEVICE on channel ch, device sl: 1 a disk, 2 an ATAPI device, 0 nothing */
static INIT int identify(u32 ch, u32 sl, u16 *id)
{
    u16 io = io_of(ch), ctl = ctl_of(ch);
    if (inb(io + 7) == 0xFF)
        return 0;                   /* nothing drives the bus */
    outb(ctl, 0x02);                /* nIEN: polled until ata_irq_start */
    select_at(io, ctl, (int)sl, 0);
    if (wait_idle(io) == 0xFF)
        return 0;
    outb(io + 2, 0);
    outb(io + 3, 0);
    outb(io + 4, 0);
    outb(io + 5, 0);
    outb(io + 7, 0xEC);
    delay400(ctl);
    if (inb(io + 7) == 0)
        return 0;                   /* no device */
    u8 s = wait_idle(io);
    if (s == 0xFF)
        return 0;
    u8 m = inb(io + 4), h = inb(io + 5);
    if ((m == 0x14 && h == 0xEB) || (m == 0x69 && h == 0x96))
        return 2;                   /* ATAPI: it aborts IDENTIFY DEVICE */
    if (m || h)
        return 0;                   /* SATA signatures and the like: not ours */
    s = wait_drq(io);
    if (!wants_data(s))
        return 0;
    ins16(io, id, 256);
    return 1;
}

static u32 *prd;                    /* bus master DMA: the region table, a page of its own */
static u32 prd_phys;

/* The bus master registers of the PCI IDE controller that decodes the
 * legacy channels (class 01h, subclass 01h, programming interface bit 7
 * "bus master", bits 0 and 2 clear: both channels in compatibility mode).
 * A drive keeps DMA when it has a DMA mode selected, the BIOS marked it
 * set up (status bit 5 or 6) and a read by DMA gives the same sectors as
 * one by PIO; else PIO. SET W98RW_IDEDMA=ON before W98RW drops the first
 * two conditions (as the DMA box of Windows 98's disk properties),
 * W98RW_IDEDMA=OFF keeps every drive on PIO. */
static INIT void dma_init(void)
{
    const char *sw = vmm_getenv("W98RW_IDEDMA");
    int force = sw && (sw[0] | 0x20) == 'o' && (sw[1] | 0x20) == 'n';
    u32 want = 0;
    for (u32 i = 0; i < ata_count; i++) {
        if (ata[i].dma == 2 && !force)
            ata[i].dma = 0;         /* no DMA mode selected: nobody set it up */
        want |= ata[i].dma;
    }
    if (!want || setting_is_off(sw)) {
        for (u32 i = 0; i < ata_count; i++)
            ata[i].dma = 0;
        return;
    }
    u16 base = 0;
    for (u32 bus = 0; bus < 8 && !base; bus++)
        for (u32 dv = 0; dv < 32 && !base; dv++)
            for (u32 fn = 0; fn < 8 && !base; fn++) {
                u32 vid = pci_read(bus, dv, fn, 0);
                if ((vid & 0xFFFF) == 0xFFFF) {
                    if (!fn)
                        break;
                    continue;
                }
                u32 cls = pci_read(bus, dv, fn, 8);
                if ((cls >> 16) == 0x0101 && (cls & 0x8000) && !(cls & 0x0500)) {
                    u32 bar = pci_read(bus, dv, fn, 0x20);
                    u32 cmd = pci_read(bus, dv, fn, 4);
                    if ((bar & 1) && (bar & 0xFFFC) && (cmd & 1)) {
                        base = (u16)(bar & 0xFFFC);
                        if (!(cmd & 4))     /* bus mastering on: DMA only starts when asked */
                            pci_write(bus, dv, fn, 4, (cmd & 0xFFFF) | 4);
                    }
                }
                if (!fn && !(pci_read(bus, dv, 0, 0x0C) & 0x800000))
                    break;          /* not a multi-function device */
            }
    u32 f = base ? frame_alloc() : 0;
    if (f) {
        prd_phys = f;
        prd = (u32 *)P2V(f);
    }
    static u8 a[4096] INITBSS, b[4096] INITBSS;
    for (u32 i = 0; i < ata_count; i++) {
        struct ata_dev *d = &ata[i];
        if (!d->dma)
            continue;
        d->dma = 0;
        if (!prd)
            continue;
        d->bm = (u16)(base + (d->io == 0x170 ? 8 : 0));
        u8 st = inb((u16)(d->bm + 2));
        if (!force && !(st & (d->slave ? 0x40 : 0x20))) {
            kprintf("ata%u: the BIOS did not set the controller up for DMA (bus master status %x)\n", i, st);
            continue;
        }
        u32 n = d->sectors < 8 ? (u32)d->sectors : 8;
        memset(b, 0x5A, sizeof b);
        if (ata_rw(i, 0, n, a, 0))  /* d->dma is 0 here: by PIO */
            continue;
        d->dma = 1;
        if (ata_rw(i, 0, n, b, 0) || !d->dma || !mem_same(a, b, n * 512)) {
            kprintf("ata%u: a DMA read does not match: PIO\n", i);
            d->dma = 0;
        }
    }
}

/* Two PCI IDE controllers whose data register is known not to be safe for
 * 32-bit accesses: CMD640 and RZ1000 (disk.md) */
static INIT int io32_unsafe(void)
{
    for (u32 bus = 0; bus < 8; bus++)
        for (u32 dv = 0; dv < 32; dv++)
            for (u32 fn = 0; fn < 8; fn++) {
                u32 id = pci_read(bus, dv, fn, 0);
                if (id == 0x06401095 || id == 0x10001042 || id == 0x10011042)
                    return 1;
                if (!fn && ((id & 0xFFFF) == 0xFFFF || !(pci_read(bus, dv, 0, 0x0C) & 0x800000)))
                    break;
            }
    return 0;
}

/* 1 if the drive's IDENTIFY data read 32 bits at a time is id again. On a
 * 16-bit bus the upper half of a 32-bit access at 1F0h goes to 1F2h, the
 * sector count and number, so the data does not match there. */
static INIT int io32_check(struct ata_dev *d, const u16 *id)
{
    static u16 again[256];
    for (u32 k = 0; k < 2; k++) {
        select(d, 0);
        if (wait_idle(d->io) == 0xFF)
            return 0;
        outb(d->io + 7, 0xEC);
        delay400(d->ctl);
        u8 s = wait_drq(d->io);
        if (!wants_data(s))
            return 0;
        d->io32 = 1;
        data_in(d, (u8 *)again, 1);
        d->io32 = 0;
        delay400(d->ctl);
        for (u32 i = 0; i < 256 && (inb(d->io + 7) & ST_DRQ); i++)
            inw(d->io);             /* what a 16-bit bus left in the drive */
        if (!mem_same((const u8 *)again, (const u8 *)id, sizeof again))
            return 0;
    }
    return 1;
}

/* IDENTIFY PACKET DEVICE: 1 and the words in id, else 0 */
static INIT int identify_packet(u32 ch, u32 sl, u16 *id)
{
    u16 io = io_of(ch), ctl = ctl_of(ch);
    select_at(io, ctl, (int)sl, 0);
    if (wait_idle(io) == 0xFF)
        return 0;
    outb(io + 7, 0xA1);
    delay400(ctl);
    u8 s = wait_drq(io);
    if (!wants_data(s))
        return 0;
    ins16(io, id, 256);
    return (id[0] >> 14) == 2 && ((id[0] >> 8) & 0x1F) == 5;    /* ATAPI, a CD-ROM device */
}

/* What the drive says about itself: how it is addressed, its size, the
 * commands it has. 0: not a disk the kernel can use. */
static COLD int describe(struct ata_dev *d, const u16 *id)
{
    d->cyls = id[1];
    d->heads = id[3];
    d->spt = id[6];
    if ((id[53] & 1) && id[54] && id[55] && id[56]) {
        d->cyls = id[54];    /* the geometry in use (set by the BIOS) */
        d->heads = id[55];
        d->spt = id[56];
    }
    d->sectors = (u64)d->cyls * d->heads * d->spt;
    if (id[49] & 0x200) {
        d->lba = 1;
        u32 n = id[60] | (u32)id[61] << 16;
        if (n)
            d->sectors = n;
        if ((id[83] & 0x400) && (id[100] | id[101] | id[102] | id[103])) {
            u64 big = id[100] | (u64)id[101] << 16 | (u64)id[102] << 32 | (u64)id[103] << 48;
            if (big > d->sectors) {
                d->lba48 = 1;
                d->sectors = big;
            }
        }
    }
    /* word 83 counts when its top bits are 01: bit 12 FLUSH CACHE */
    d->fc = (id[83] & 0xD000) == 0x5000;
    if ((id[59] & 0x100) && (id[59] & 0xFF) > 1 && (id[59] & 0xFF) <= 128)
        d->mult = (u8)(id[59] & 0xFF);  /* as the BIOS set it: never changed */
    /* DMA: the drive has it (49 bit 8) and a DMA mode selected (63
     * multiword, 88 Ultra DMA when 53 bit 2 says it is valid) */
    if (d->lba && (id[49] & 0x100))
        d->dma = (id[63] & 0x0700) || ((id[53] & 4) && (id[88] & 0x7F00)) ? 1 : 2;
    model(d->model, id);
    memcpy(d->id, id, sizeof d->id);
    return d->sectors && (d->lba || (d->heads && d->spt && d->heads <= 16 && d->spt <= 63));
}

/* channel ch has a disk of ours and an ATAPI device */
int ata_shared(u32 ch)
{
    for (u32 i = 0; i < ata_count && (ata_atapi >> ch & 1); i++)
        if (ata[i].io == io_of(ch) && ata[i].sectors)
            return 1;
    return 0;
}

/* Channel ch stays with the BIOS and DOS after all (kfsvol.c) */
INIT void ata_leave(u32 ch)
{
    for (u32 i = 0; i < ata_count; i++)
        if (ata[i].io == io_of(ch))
            ata[i].sectors = 0, ata[i].bios = 0;
    for (u32 i = 0; i < atapi_count; i++)
        if (atapi[i].io == io_of(ch))
            atapi[i].taken = 1;
}

/* The CD-ROM drives of channel ch become ours. 1: it has another ATAPI
 * device too (a ZIP drive, say), which we have no driver for. */
static INIT int cds_init(u32 ch, u16 *id)
{
    int other = 0;
    for (u32 sl = 0; sl < 2; sl++) {
        if (identify(ch, sl, id) != 2)
            continue;
        if (atapi_count >= ATAPI_MAX || !identify_packet(ch, sl, id)) {
            other = 1;
            continue;
        }
        struct atapi_dev *c = &atapi[atapi_count++];
        memset(c, 0, sizeof *c);
        c->io = io_of(ch);
        c->ctl = ctl_of(ch);
        c->slave = (u8)sl;
        c->changed = 1;
        model(c->model, id);
        memcpy(c->id, id, sizeof c->id);
        kprintf("ata: CD-ROM %u: %x %s, \"%s\"\n", atapi_count - 1, c->io, sl ? "slave" : "master", c->model);
    }
    return other;
}

INIT void ata_init(void)
{
    static u16 id[256];
    for (u32 ch = 0; ch < 2; ch++) {
        u32 first = ata_count, cds = atapi_count, has_atapi = 0;
        for (u32 sl = 0; sl < 2; sl++) {
            int k = identify(ch, sl, id);
            if (k == 2) {
                has_atapi = 1;
                ata_atapi |= 1u << ch;
            }
            if (k != 1 || ata_count >= ATA_MAX)
                continue;
            struct ata_dev *d = &ata[ata_count];
            memset(d, 0, sizeof *d);
            d->io = io_of(ch);
            d->ctl = ctl_of(ch);
            d->slave = (u8)sl;
            if (describe(d, id))
                ata_count++;
        }
        if (has_atapi && ata_count > first && boot.dos_cds) {
            /* its DOS driver would program the channel in the middle of a disk's command */
            kprintf("ata: channel %x has a CD-ROM drive and DOS a CD-ROM driver: its disks stay with the BIOS\n",
                    io_of(ch));
            ata_count = first;
        } else if (has_atapi && cds_init(ch, id) && ata_count > first) {
            kprintf("ata: channel %x has an ATAPI device that is no CD-ROM drive: its disks stay with the BIOS\n",
                    io_of(ch));
            ata_count = first;
            atapi_count = cds;
        }
        /* nIEN stays on a channel of ours until ata_irq_start */
        if (ata_count == first && atapi_count == cds && inb(io_of(ch) + 7) != 0xFF)
            outb(ctl_of(ch), 0x00); /* not ours: interrupts on, as the BIOS left them */
    }
    if (ata_count && !setting_is_off(vmm_getenv("W98RW_IDE32")) && !io32_unsafe())
        for (u32 i = 0; i < ata_count; i++)
            ata[i].io32 = (u8)io32_check(&ata[i], ata[i].id);
    dma_init();
    for (u32 i = 0; i < ata_count; i++) {
        struct ata_dev *d = &ata[i];
        kprintf("ata%u: %x %s, %u sectors, %s, %s%s, \"%s\"\n", i, d->io, d->slave ? "slave" : "master",
                (u32)d->sectors, d->lba48 ? "LBA48" : d->lba ? "LBA" : "CHS",
                d->dma ? "DMA" : d->mult > 1 ? "PIO, multiple" : "PIO",
                d->io32 && !d->dma ? ", 32-bit" : "", d->model);
    }
}

/* Sets the task file for n (1..256, or 65536 with LBA48) sectors at lba
 * and issues cmd, or cmd48 on an LBA48 drive. */
static int issue(struct ata_dev *d, u64 lba, u32 n, u8 cmd, u8 cmd48)
{
    u8 head = (u8)(0x40 | ((lba >> 24) & 15));
    if (d->lba48)
        head = 0x40;
    else if (!d->lba) {
        u32 l = (u32)lba, t = l / d->spt, c = t / d->heads;
        if (c >= 65536)
            return -1;
        head = (u8)(t % d->heads);
        lba = (l % d->spt + 1) | c << 8;    /* sector, cylinder: the registers of the address */
    }
    if (select_idle(d->io, d->ctl, d->slave, head))
        return -1;
    if (d->lba48) {
        outb(d->io + 2, (u8)(n >> 8));
        outb(d->io + 3, (u8)(lba >> 24));
        outb(d->io + 4, (u8)(lba >> 32));
        outb(d->io + 5, (u8)(lba >> 40));
        cmd = cmd48;
    }
    outb(d->io + 2, (u8)n);
    outb(d->io + 3, (u8)lba);
    outb(d->io + 4, (u8)(lba >> 8));
    outb(d->io + 5, (u8)(lba >> 16));
    outb(d->io + 7, cmd);
    return 0;
}

/* ------------------------------------------------------------ bus master DMA
 * The bus master interface of PCI IDE controllers (SFF-8038i): per
 * channel a command register (+0: bit 0 start, bit 3 the controller
 * writes to memory), a status register (+2: bit 0 active, bit 1 error,
 * bit 2 interrupt, bits 5 and 6 "drive 0/1 is set up for DMA", which the
 * BIOS sets once it has programmed the controller's timings) and the
 * physical address of a table of regions (+4). A region is a dword
 * physical address, a word byte count (0 = 64 KiB) and a word whose bit
 * 15 ends the table; a region never crosses 64 KiB. */
#define PRD_MAX 64

/* buf..buf+bytes as regions; 0 if buf is odd or a page is not mapped: the
 * request then goes by PIO. Each page is touched first as the CPU would
 * (a write when the disk is read), so that a demand-zero page is mapped
 * and the page tables see the page as written. */
static int prd_fill(u8 *buf, u32 bytes, int write)
{
    uptr a = (uptr)buf;
    u32 k = 0;
    if (a & 1)
        return 0;
    while (bytes) {
        volatile u8 *t = (volatile u8 *)a;
        if (write)
            (void)*t;
        else
            *t = *t;
        u32 ph = mm_lin_to_phys(a);
        if (ph == ~0u || k >= PRD_MAX)
            return 0;
        u32 m = 4096 - (a & 4095);
        if (m > bytes)
            m = bytes;
        if (k && (prd[2 * k - 2] + (prd[2 * k - 1] & 0xFFFF)) == ph &&
            ((ph ^ prd[2 * k - 2]) & ~0xFFFFu) == 0 && (prd[2 * k - 1] & 0xFFFF) + m < 0x10000) {
            prd[2 * k - 1] += m;    /* the same 64 KiB, right after: one region */
        } else {
            prd[2 * k] = ph;
            prd[2 * k + 1] = m;
            k++;
        }
        a += m;
        bytes -= m;
    }
    prd[2 * k - 1] |= 0x80000000u;
    return 1;
}

/* ------------------------------------------------------------ requests
 * One request at a time, on either channel: a run of sectors (one or more
 * commands), a FLUSH CACHE, or an ATAPI packet. A request is a small
 * state machine moved on by the drive's interrupt (step): each interrupt
 * of a PIO read brings a block of d->mult sectors (or one), each one of a
 * PIO write takes the next block, one ends a DMA command or a FLUSH
 * CACHE, and an ATAPI drive raises one per data piece and one at the end.
 *
 * By interrupt (the default once kfs has the disks: ata_irq_start) the
 * kernel waits with interrupts on and the CPU halted (wait_req): the timer,
 * the keyboard, sound and mouse interrupts are served at once instead of
 * after the transfer, and nothing spins on the status register. A write of
 * the cache to the disk goes in the background (ata_write_async): the
 * kernel returns to the programs while the drive works, and the next run
 * is started from the interrupt that ends one.
 *
 * By polling, as before: during boot, from code that runs before the
 * PIC lets the disk's IRQ through (inside the timer interrupt, say: the
 * PIC delivers nothing of lower priority until its end), and on a channel
 * whose interrupt does not come (three lost ones turn it to polling for
 * good). A polled request keeps the drive's interrupt off (nIEN) so that
 * no stale interrupt is left behind it. */

#define PH_IDLE 0
#define PH_PIO_IN 1                 /* a block to read is coming */
#define PH_PIO_OUT 2                /* the drive takes a written block */
#define PH_DMA 3
#define PH_NODATA 4                 /* FLUSH CACHE */
#define PH_PACKET 5                 /* ATAPI: a data piece or the end */

#define WAIT_MS 10000               /* our choice: a drive silent this long has failed */
#define LOST_MS 20                  /* done by its status but no interrupt this long: lost */
#define SPIN_MS 2                   /* our choice: a wait this short spins (interrupts on), then HLT */
#define RESET_MS 5000               /* our choice: a drive busy this long after a reset has failed */
#define CDRESET_MS 1000             /* our choice: a CD-ROM drive after a DEVICE RESET: then the channel is reset */

static struct req {
    volatile u8 phase;              /* PH_*: what the next interrupt means */
    volatile s8 result;             /* 1 going, 0 done, -1 error, -2 no answer */
    u8 ch, write, by_irq, async;
    u8 reported;                    /* an asynchronous request's end was handed to the cache */
    u8 told;                        /* ... and to kio.c */
    u8 rd;                          /* an asynchronous read (into a slot of kio.c) */
    u8 again;                       /* sent once more after a reset */
    struct ata_dev *d;
    u64 lba;                        /* the current command: n sectors at lba */
    u32 n, i, blk;                  /* i of them moved; blk sectors per block */
    u32 rest;                       /* sectors after the current command */
    u8 *p;                          /* the current command's data */
    u32 began;                      /* vtd_ms */
    u32 since, ready_at;            /* vtd_ms: start or last interrupt; when the status said done */
    struct atapi_dev *c;
    u32 len, done;                  /* ATAPI: bytes wanted, bytes moved */
} rq;

u32 ata_read_at;                    /* vtd_ms: the last read of a disk began */
u16 ata_lines;                      /* the IRQs the kernel took for its channels */
volatile u8 ata_waiting;            /* a request waits with interrupts on (vm_irq_kernel) */

static void nien(u32 ch, int irq)
{
    u8 v = irq ? 0x00 : 0x02;
    if (chans[ch].nien != v) {
        outb(ctl_of(ch), v);
        chans[ch].nien = v;
    }
}

/* the PIC delivers IRQ irq now: not masked, and nothing of higher or the
 * same priority in service (the 8259 fully nested mode; an IRQ of the
 * slave is in service at the master as IRQ 2) */
static int pic_open(u32 irq)
{
    outb(0x20, 0x0B);
    u8 isr0 = inb(0x20);
    outb(0x20, 0x0A);
    if ((inb(0x21) & 4) || (isr0 & 7))
        return 0;
    if (irq < 8)
        return !(isr0 & ((2u << irq) - 1));
    outb(0xA0, 0x0B);
    u8 isr1 = inb(0xA0);
    outb(0xA0, 0x0A);
    return !(inb(0xA1) >> (irq - 8) & 1) && !(isr1 & ((2u << (irq - 8)) - 1));
}

static void finish(s8 result)
{
    rq.phase = PH_IDLE;
    rq.result = result;
}

static int start_cmd(void);

/* The drive raised its interrupt (or the poll says it would have): the
 * request moves on. 0 if the status says it is not for us yet. */
static int step(void)
{
    u32 ch = rq.ch;
    u16 io = io_of(ch);
    struct ata_dev *d = rq.d;
    u8 s, bs = 0;
    switch (rq.phase) {
    case PH_PIO_IN: {
        s = inb(io + 7);            /* the status read acknowledges the drive */
        if (s & ST_BSY)
            return 0;
        if (s & (ST_ERR | ST_DF))
            goto pio_err;
        if (!(s & ST_DRQ))
            return 0;
        u32 m = rq.n - rq.i < rq.blk ? rq.n - rq.i : rq.blk;
        data_in(d, rq.p, m);
        if (pulled(ch)) {           /* and what came may be FFh */
            finish(-2);
            return 1;
        }
        rq.p += 512 * m;
        rq.i += m;
        if (rq.i < rq.n)
            return 1;
        break;
    }
    case PH_PIO_OUT: {
        s = inb(io + 7);
        if (s & ST_BSY)
            return 0;
        if (s & (ST_ERR | ST_DF))
            goto pio_err;
        if (rq.i < rq.n) {
            if (!(s & ST_DRQ))
                return 0;
            u32 m = rq.n - rq.i < rq.blk ? rq.n - rq.i : rq.blk;
            data_out(d, rq.p, m);
            rq.p += 512 * m;
            rq.i += m;
            return 1;
        }
        break;                      /* the interrupt after the last block: written */
    }
    case PH_DMA:
        bs = inb((u16)(d->bm + 2));
        if (rq.by_irq && !(bs & 0x06))
            return 0;               /* not the controller's interrupt */
        outb(d->bm, rq.write ? 0x00 : 0x08);    /* stopped */
        outb((u16)(d->bm + 2), (u8)((bs & 0x60) | 0x06));
        s = inb(io + 7);
        if ((bs & 0x03) || (s & (ST_BSY | ST_ERR | ST_DF | ST_DRQ))) {
            kprintf("ata: DMA %s error at sector %u: status %x, bus master %x, error %x: PIO from now on\n",
                    rq.write ? "write" : "read", (u32)rq.lba, s, bs, inb(io + 1));
            if (s & ST_BSY)
                wait_idle(io);
            d->dma = 0;
            d->errors++;
            rq.rest += rq.n;        /* the same command again, by PIO */
            if (start_cmd())
                finish(-1);
            return 1;
        }
        rq.p += 512 * rq.n;
        break;
    case PH_NODATA:
        s = inb(io + 7);
        if (s & ST_BSY)
            return 0;
        if ((s & (ST_ERR | ST_DF)) && d->fc) {
            kprintf("ata: FLUSH CACHE error: status %x error %x\n", s, inb(io + 1));
            d->errors++;
            finish(-1);
        } else
            finish(0);              /* an error is fine: the drive has no such command */
        return 1;
    case PH_PACKET: {
        s = inb(io + 7);
        if (s & ST_BSY)
            return 0;
        if (s & ST_ERR) {
            finish(-1);             /* the sense data say why */
            return 1;
        }
        if (!(s & ST_DRQ)) {
            finish(0);
            return 1;
        }
        u32 n = inb(io + 4) | (u32)inb(io + 5) << 8;
        u8 *p = rq.p + rq.done;
        u32 take = n > rq.len - rq.done ? rq.len - rq.done : n;
        ins16(io, p, take / 2);
        for (u32 k = take / 2; k < (n + 1) / 2; k++)
            inw(io);                /* more than asked for: dropped */
        rq.done += take;
        return 1;
    }
    default:
        inb(io + 7);
        return 0;
    }
    /* the command is done */
    d->ops++;
    rq.lba += rq.n;
    if (rq.rest) {
        if (start_cmd())
            finish(-1);
    } else {
        finish(0);
    }
    return 1;
pio_err:
    kprintf("ata: %s error at sector %u: status %x error %x\n", rq.write ? "write" : "read",
            (u32)rq.lba + rq.i, s, inb(io + 1));
    d->errors++;
    finish(-1);
    return 1;
}

/* The next command of a run: up to 256 sectors (a track for CHS), by DMA
 * when the drive has it and the buffer allows, else by PIO in blocks. */
static int start_cmd(void)
{
    struct ata_dev *d = rq.d;
    u32 k = rq.rest > 256 ? 256 : rq.rest;
    if (!d->lba) {
        u32 left = d->spt - (u32)rq.lba % d->spt;
        if (k > left)
            k = left;
    }
    rq.rest -= k;
    rq.n = k;
    rq.i = 0;
    nien(rq.ch, rq.by_irq);
    if (d->dma && prd_fill(rq.p, k * 512, rq.write)) {
        u16 bm = d->bm;
        u8 dir = rq.write ? 0x00 : 0x08;
        outb(bm, dir);              /* stopped */
        outb((u16)(bm + 2), (u8)((inb((u16)(bm + 2)) & 0x60) | 0x06));  /* error and interrupt cleared */
        outl((u16)(bm + 4), prd_phys);
        rq.phase = PH_DMA;
        if (issue(d, rq.lba, k & (d->lba48 ? 0xFFFF : 0xFF), rq.write ? 0xCA : 0xC8, rq.write ? 0x35 : 0x25))
            goto fail;
        outb(bm, (u8)(dir | 1));
        return 0;
    }
    rq.blk = d->mult > 1 ? d->mult : 1;
    u8 c28 = rq.blk > 1 ? (rq.write ? 0xC5 : 0xC4) : (rq.write ? 0x30 : 0x20);
    u8 c48 = rq.blk > 1 ? (rq.write ? 0x39 : 0x29) : (rq.write ? 0x34 : 0x24);
    rq.phase = rq.write ? PH_PIO_OUT : PH_PIO_IN;
    if (issue(d, rq.lba, k & (d->lba48 ? 0xFFFF : 0xFF), c28, c48))
        goto fail;
    if (rq.write) {
        /* the first block goes without an interrupt, once the drive asks */
        delay400(d->ctl);
        u8 s = wait_drq(d->io);
        if (!wants_data(s)) {
            kprintf("ata: write error at sector %u: status %x error %x\n", (u32)rq.lba, s, inb(d->io + 1));
            goto fail;
        }
        u32 m = k < rq.blk ? k : rq.blk;
        data_out(d, rq.p, m);
        rq.p += 512 * m;
        rq.i = m;
    }
    return 0;
fail:
    d->errors++;
    rq.phase = PH_IDLE;
    return -1;
}

/* the status says the drive is where its interrupt would come (polling,
 * and the check for a lost interrupt) */
static int would_interrupt(void)
{
    static u8 n;
    u8 s = inb(ctl_of(rq.ch));                /* the alternate status: acknowledges nothing */
    /* another card may be in its place: its status is anything. A request by
     * IRQ looks here once per interrupt, a polled one all the time. */
    if (rq.ch >= CH_CARD && (s == 0xFF || rq.by_irq || !++n) && pulled(rq.ch)) {
        finish(-2);                 /* the request ends here */
        return 0;
    }
    switch (rq.phase) {
    case PH_PIO_IN:
        return !(s & ST_BSY) && (s & (ST_DRQ | ST_ERR | ST_DF));
    case PH_DMA: {
        u8 bs = inb((u16)(rq.d->bm + 2));
        return (bs & 0x02) || (!(s & ST_BSY) && (!(bs & 0x01) || (s & (ST_ERR | ST_DF))));
    }
    default:
        return !(s & ST_BSY);
    }
}

/* A background request ended: kio.c hears of it at once (a read into one
 * of its slots, or the disk free again for one), wherever that is. */
static void tell(void)
{
    if (rq.async && !rq.told && rq.result != 1) {
        rq.told = 1;
        if (!rq.d && rq.result == -1)   /* a CD: the sense is lost, it may be a new disc */
            rq.c->changed = 1, rq.c->blocks = 0;
        kio_ended(rq.rd, rq.result, rq.began);
    }
}

/* kio.c: spin with interrupts on for at most ms while the background
 * request goes, touching the drive as wait_req does; 1 if it ended */
int ata_spin(u32 ms)
{
    u32 start = vtd_ms();
    while (rq.result == 1 && rq.async && vtd_ms() - start < ms)
        for (u32 k = 0; k < 64 && rq.result == 1; k++) {
            __asm__ volatile("sti; nop; nop; nop; nop; nop; nop; nop; nop; cli" ::: "memory");
            inb(ctl_of(rq.ch));
        }
    return rq.result != 1 || !rq.async;
}

/* a command without data, polled (nIEN set); its error is no concern */
static void simple_cmd(struct ata_dev *d, u8 count, u8 head, u8 cmd)
{
    select(d, head);
    if (wait_idle(d->io) == 0xFF)
        return;
    outb(d->io + 2, count);
    outb(d->io + 7, cmd);
    delay400(d->ctl);
    wait_idle(d->io);
}

/* A software reset (SRST) of channel ch: the drives drop the command they
 * were at. Then the disks get back what the BIOS had set and a reset may
 * undo: the CHS geometry and the block size of READ/WRITE MULTIPLE. 0, or
 * -1 if they stay busy. Called with interrupts off. */
static int reset_channel(u32 ch)
{
    u16 ctl = ctl_of(ch);
    outb(ctl, 0x02 | 0x04);
    chans[ch].nien = 2;
    delay400(ctl);
    for (u32 i = 0; i < 100; i++)
        inb(ctl);                   /* SRST is held for 5 us at least */
    outb(ctl, 0x02);
    u32 t0 = vtd_ms();
    while (vtd_ms() - t0 < 3)
        ;                           /* the status counts 2 ms later */
    while (inb(ctl) & ST_BSY)
        if (vtd_ms() - t0 > RESET_MS || pulled(ch))
            return -1;
    for (u32 i = 0; i < ata_count; i++) {
        struct ata_dev *d = &ata[i];
        if (ch_of(d->io) != ch || !d->sectors)
            continue;
        if (d->spt && d->spt < 256 && d->heads && d->heads <= 16)
            simple_cmd(d, (u8)d->spt, (u8)(d->heads - 1), 0x91);    /* INITIALIZE DEVICE PARAMETERS */
        if (d->mult > 1)
            simple_cmd(d, d->mult, 0, 0xC6);                        /* SET MULTIPLE MODE */
    }
    return 0;
}

/* DEVICE RESET (08h, the one command an ATAPI device takes while it is
 * busy): the CD-ROM drive drops what it was at, and a disk on the same
 * channel notices nothing. 0, or -1 if the drive stays busy. */
static COLD int atapi_reset(const struct atapi_dev *c)
{
    u32 ch = ch_of(c->io), t0 = vtd_ms();
    nien(ch, 0);
    select_at(c->io, c->ctl, c->slave, 0);
    outb(c->io + 7, 0x08);
    delay400(c->ctl);
    while (inb(c->ctl) & ST_BSY)
        if (vtd_ms() - t0 > CDRESET_MS)
            return -1;
    inb(c->io + 7);
    return 0;
}

/* A drive was left in the middle of a command: the next request, perhaps
 * the other drive's, must find the channel free */
static COLD void clear_channel(u32 ch, const struct atapi_dev *c)
{
    if ((!c || atapi_reset(c)) && reset_channel(ch))
        kprintf("ata: channel %x stays busy after a reset\n", io_of(ch));
}

/* The drive did not answer. The command may still be going in it: left
 * alone, it would end later and the next request would get its data. So
 * the channel is reset. A read or write is then sent once more, from the
 * start of the command; else, and the second time, the request fails. */
static COLD void no_answer(void)
{
    u8 phase = rq.phase;
    if (pulled(rq.ch)) {
        finish(-2);
        return;
    }
    kprintf("ata: channel %x does not answer (phase %u)\n", io_of(rq.ch), phase);
    if (phase == PH_PACKET) {
        clear_channel(rq.ch, rq.c);
        finish(-2);
        return;
    }
    if (phase == PH_DMA)
        outb(rq.d->bm, 0);
    int dead = reset_channel(rq.ch);
    if (dead)
        kprintf("ata: channel %x stays busy after a reset\n", io_of(rq.ch));
    if (!dead && !rq.again && (phase == PH_PIO_IN || phase == PH_PIO_OUT || phase == PH_DMA)) {
        rq.again = 1;
        if (phase != PH_DMA)
            rq.p -= 512 * rq.i;     /* the blocks moved already */
        rq.rest += rq.n;
        rq.ready_at = 0;
        int e = start_cmd();
        rq.since = vtd_ms();
        if (!e)
            return;
    }
    finish(-2);
}

/* until the request ends: 0, or its result */
static int wait_req(void)
{
    u32 t0 = vtd_ms(), polls = 0;
    if (!rq.by_irq) {
        while (rq.result == 1) {
            if (!(++polls & 63))
                vtd_ms();           /* interrupts are off: the clock is read here instead */
            if (would_interrupt()) {
                step();
                t0 = vtd_ms();
            } else if (!(polls & 1023) && vtd_ms() - t0 > WAIT_MS) {
                no_answer();
                t0 = vtd_ms();
            }
        }
    } else {
        u32 fl;
        __asm__ volatile("pushfl; popl %0" : "=r"(fl));
        ata_waiting++;
        u32 start = vtd_ms();
        while (rq.result == 1) {
            u32 now = vtd_ms();
            if (now - start < SPIN_MS || now - rq.since > ATA_REST_MS) {
                for (u32 k = 0; k < 64 && rq.result == 1; k++) {
                    __asm__ volatile("sti; nop; nop; nop; nop; nop; nop; nop; nop; cli" ::: "memory");
                    inb(ctl_of(rq.ch)); /* the alternate status: an emulated drive may finish
                                         * its work only when the device is touched */
                }
                if (now - start < SPIN_MS)
                    continue;
            } else {
                __asm__ volatile("sti; hlt; cli" ::: "memory");
            }
            if (rq.result != 1)
                break;
            now = vtd_ms();
            if (would_interrupt()) {
                if (!rq.ready_at) {
                    rq.ready_at = now ? now : 1;
                } else if (now - rq.ready_at >= LOST_MS) {
                    struct chan *c = &chans[rq.ch];
                    if (++c->lost == 3) {
                        kprintf("ata: IRQ %u does not come: channel %x polled from now on\n", c->irq,
                                io_of(rq.ch));
                        c->on = 0;
                    }
                    rq.ready_at = 0;
                    if (step())
                        rq.since = now;
                }
            } else if (now - rq.since > WAIT_MS) {
                no_answer();
            }
        }
        ata_waiting--;
        if (fl & EFL_IF)
            sti();
    }
    tell();
    return rq.result;
}

/* The end of a background write, for the cache; called where the cache
 * may be touched (not while the kernel is inside it). */
static void reap(void)
{
    tell();
    if (rq.async && !rq.reported && rq.result != 1) {
        rq.reported = 1;
        if (rq.write)
            bc_write_done(rq.result, (u32)(rq.d - ata));
        else if (!rq.rd && rq.result && rq.d->fc)
            bc_flush_failed((u32)(rq.d - ata));
    }
}

/* the background request, if one goes, is waited for (by polling where
 * its interrupt cannot come now) */
void ata_quiesce(void)
{
    if (rq.async && rq.result == 1) {
        if (rq.by_irq && !pic_open(chans[rq.ch].irq))
            rq.by_irq = 0;          /* the drive's interrupt then just stays unread */
        wait_req();
    }
    reap();
}

int ata_idle(void)
{
    return rq.result != 1;
}

int ata_flushing(u32 dev)
{
    return rq.result == 1 && rq.phase == PH_NODATA && rq.d == &ata[dev];
}

/* Callers may wait for the background request with other programs running
 * (kio.c): nobody looks at the drive then but this, from the timer, and
 * from the kernel's own wait where no other program can run. */
void ata_watch(void)
{
    fdc_tick(bc_busy());
    if (!rq.async || rq.result != 1 || vtd_ms_seen() - rq.since < 5 * LOST_MS)
        return;
    if (would_interrupt()) {
        ata_quiesce();
        return;
    }
    if (rq.result == 1 && vtd_ms_seen() - rq.since > WAIT_MS)
        no_answer();
    reap();
}

int ata_sync_busy(void)
{
    return rq.result == 1 && !rq.async;
}

/* a request may wait for its interrupt on channel ch now */
static int by_irq(u32 ch)
{
    return chans[ch].on && pic_open(chans[ch].irq);
}

/* a new request for a disk or a CD-ROM drive on channel ch; its caller
 * gives the command and sets rq.result = 1 when it goes. async: the
 * kernel does not wait for it */
static void new_request(u32 ch, struct ata_dev *d, struct atapi_dev *c, void *buf, int write, int async)
{
    rq.ch = (u8)ch;
    rq.d = d;
    rq.c = c;
    rq.p = buf;
    rq.write = (u8)write;
    rq.async = (u8)async;
    rq.rd = (u8)(async && !write);
    rq.reported = rq.told = rq.again = 0;
    rq.n = rq.i = rq.rest = 0;
    rq.len = rq.done = 0;
    rq.by_irq = (u8)(async ? chans[ch].on : by_irq(ch));
    rq.since = rq.began = vtd_ms();
    rq.ready_at = 0;
    nien(ch, rq.by_irq);
}

static int begin(struct ata_dev *d, u64 lba, u32 n, u8 *p, int write, int async)
{
    ata_quiesce();
    new_request(ch_of(d->io), d, NULL, p, write, async);
    rq.lba = lba;
    rq.rest = n;
    rq.phase = PH_IDLE;
    rq.result = 1;
    if (!write)
        ata_read_at = rq.since;
    if (start_cmd()) {
        rq.result = -1;
        return -1;
    }
    return 0;
}

/* a request for these sectors may go in the background now */
static int may_start(u32 dev, u64 lba, u32 n)
{
    return dev < ata_count && n && lba + n <= ata[dev].sectors && ata_idle() && chans[ch_of(ata[dev].io)].on;
}

/* n sectors at lba to (from) buf; 0 or an error. CHS requests do not cross
 * a track (some old drives cannot), the others take up to 256 sectors. */
int ata_rw(u32 dev, u64 lba, u32 n, void *buf, int write)
{
    if (dev >= ata_count || lba + n > ata[dev].sectors)
        return -1;
    if (!n)
        return 0;
    if (write)
        kio_forget(dev, lba, n);
    else if (kio_take(dev, lba, n, buf))
        return 0;                   /* read in the background for this call (kio.c) */
    if (begin(&ata[dev], lba, n, buf, write, 0))
        return -1;
    return wait_req() ? -1 : 0;
}

/* A read the kernel does not wait for, into a buffer of kio.c: 0 if it
 * was started (kio_ended tells its end), -1 if not (the disk is busy, or
 * its channel is polled). */
int ata_read_async(u32 dev, u64 lba, u32 n, void *buf)
{
    if (!may_start(dev, lba, n))
        return -1;
    reap();
    if (begin(&ata[dev], lba, n, (u8 *)buf, 0, 1)) {
        rq.told = rq.reported = 1;  /* failed at once: nothing to tell */
        return -1;
    }
    return 0;
}

/* The same as a write the kernel does not wait for: 0 if it was started
 * (buf must stay as it is until bc_write_done), else 1 (nothing done: the
 * caller writes it itself). Only by interrupt, never from a polled
 * channel. */
int ata_write_async(u32 dev, u64 lba, u32 n, const void *buf)
{
    if (!may_start(dev, lba, n))
        return 1;
    reap();
    kio_forget(dev, lba, n);
    if (begin(&ata[dev], lba, n, (u8 *)buf, 1, 1))
        reap();                     /* failed at once: told as any other end */
    return 0;
}

/* FLUSH CACHE: what the drive keeps in its own write cache goes to the
 * medium: 0, or -1 if a drive that has the command reports an error or
 * does not answer. A drive that does not claim it may abort it, which is
 * fine. With async, a background request (0 if started, 1 if not). */
static int flush(u32 dev, int async)
{
    if (dev >= ata_count)
        return async;
    struct ata_dev *d = &ata[dev];
    u32 ch = ch_of(d->io);
    if (async && (!ata_idle() || !chans[ch].on))
        return 1;
    ata_quiesce();
    if (wait_idle(d->io) == 0xFF)
        return async ? 1 : d->fc ? -1 : 0;
    new_request(ch, d, NULL, NULL, 0, async);
    rq.rd = 0;
    rq.result = 1;
    select(d, 0);
    rq.phase = PH_NODATA;
    d->flushes++;
    outb(d->io + 7, d->lba48 ? 0xEA : 0xE7);
    if (async)
        return 0;
    delay400(d->ctl);
    return wait_req() && d->fc ? -1 : 0;
}

int ata_flush(u32 dev) { return flush(dev, 0); }
int ata_flush_async(u32 dev) { return flush(dev, 1); }

/* IRQ 14, 15 or a card's, taken by the kernel (vpicd.c sends the EOI); in_vm: a VM
 * or a program was interrupted, not the kernel, so the cache may start
 * the next background write. 1 if the line is ours. */
int ata_irq(u32 irq, int in_vm)
{
    u32 ch = 0;
    while (ch < CHANS && !(chans[ch].on && chans[ch].irq == irq))
        ch++;
    if (ch == CHANS)
        return 0;
    if (rq.result == 1 && rq.ch == ch && rq.by_irq) {
        if (step()) {
            chans[ch].irqs++;
            rq.since = vtd_ms();
            rq.ready_at = 0;
        }
    } else {
        inb(io_of(ch) + 7);         /* nobody waits: acknowledged and dropped */
    }
    if (rq.ch == ch)
        tell();                     /* a thread or VM waiting for this read may run */
    if (in_vm && rq.async && rq.result != 1 && !vmm_nesting()) {
        reap();
        if (!kio_holds_writes())
            bc_write_next();        /* the next run of the background write-back */
    }
    return 1;
}

/* The registers of a channel with a disk and a CD-ROM drive, for programs:
 * nothing is there. A DOS CD-ROM driver loaded later than us would else
 * write its command into the middle of a disk's. */
static u32 port_none(u16 port, int size)
{
    (void)port;
    return size == 1 ? 0xFF : size == 2 ? 0xFFFF : ~0u;
}
static void port_drop(u16 port, u32 v, int size) { (void)port, (void)size, (void)v; }

/* The disks' IRQs become the kernel's (vpicd.c: VMs see them masked) on
 * the channels the kernel drives: once kfs knows which disks are its own,
 * and as long as no VxD or VM owns the line. A channel left to the BIOS
 * gets the drive's interrupt back on, as the BIOS left it. */
INIT void ata_irq_start(void)
{
    for (u32 ch = 0; ch < 2; ch++) {
        int mine = 0;
        for (u32 i = 0; i < ata_count; i++)
            if (ch_of(ata[i].io) == ch && ata[i].sectors)
                mine = 1;
        for (u32 i = 0; i < atapi_count; i++)
            if (ch_of(atapi[i].io) == ch && !atapi[i].taken)
                mine = 1;
        if (!mine) {
            if (inb(io_of(ch) + 7) != 0xFF)
                nien(ch, 1);
            continue;
        }
        if (ata_shared(ch) && !v86_port_hooked(io_of(ch))) {
            for (u32 p = 0; p < 8; p++)
                v86_port_hook((u16)(io_of(ch) + p), port_none, port_drop);
            v86_port_hook(ctl_of(ch), port_none, port_drop);
        }
        if (chans[ch].on)
            continue;
        u32 irq = chans[ch].irq;
        if (vpicd_line_busy(irq) || (kdrv_lines() >> irq & 1)) {
            kprintf("ata: IRQ %u is taken: channel %x polled\n", irq, io_of(ch));
            continue;
        }
        vpicd_kernel_line(irq, 1);
        chans[ch].on = 1;
        ata_lines |= (u16)(1u << irq);
        kprintf("ata: channel %x by IRQ %u\n", io_of(ch), irq);
    }
}

/* Windows 98's port driver takes channel ch (ios.c): its IRQ goes back,
 * with the drive's interrupt on, as the BIOS left it. */
INIT void ata_irq_give(u32 ch)
{
    ata_quiesce();
    if (chans[ch].on) {
        chans[ch].on = 0;
        ata_lines &= (u16)~(1u << chans[ch].irq);
        vpicd_kernel_line(chans[ch].irq, 0);
    }
    nien(ch, 1);
}

/* ------------------------------------------------------------------ cards
 * CompactFlash and other ATA cards in a PC Card socket (pccard.c): the
 * card is an ATA disk with its registers in 16 ports, the control register
 * at +0Eh. It gets a number of ata[] after the fixed disks', and one that
 * leaves keeps that number until no file of it is open. Only device 0 is
 * looked for. */
static struct cardif {
    u8 dev;                         /* its number in ata[] + 1, 0 none */
    u8 asked;                       /* IDENTIFY DEVICE went out */
} cards[PCCARD_SOCKETS];

static COLD int free_number(void)
{
    for (u32 i = 0; i < ata_count; i++)
        if (ata[i].card && !ata[i].sectors && !kfs_disk_busy(i))
            return (int)i;
    return ata_count < ATA_MAX ? (int)ata_count++ : -1;
}

/* the block size of READ/WRITE MULTIPLE that the card allows (word 47) */
static COLD void set_multiple(struct ata_dev *d, const u16 *id)
{
    d->mult = 0;
    u8 m = (u8)id[47];
    if (m < 2 || m > 128 || (m & (m - 1)))
        return;
    simple_cmd(d, m, 0, 0xC6);
    if (!refused(inb(d->io + 7)))
        d->mult = m;
}

static COLD int card_attach(const struct pccard *c)
{
    struct cardif *f = &cards[c->socket];
    struct chan *h = &chans[CH_CARD + c->socket];
    static u16 id[256];
    if (!f->asked) {
        h->io = c->io;
        h->ctl = (u16)(c->io + 0x0E);
        h->gone = h->lost = 0;
        outb(h->ctl, 0x02);
        h->nien = 2;
        select_at(h->io, h->ctl, 0, 0);
        u8 s = inb(h->ctl);
        if ((s & ST_BSY) || !(s & ST_DRDY))
            return 1;               /* it starts */
        outb(h->io + 7, 0xEC);
        f->asked = 1;
        return 1;
    }
    u8 s = inb(h->ctl);
    if ((s & ST_BSY) || !(s & (ST_DRQ | ST_ERR | ST_DF)))
        return 1;
    f->asked = 0;
    if (!wants_data(inb(h->io + 7)))
        return -1;
    ins16(h->io, id, 256);
    struct ata_dev *d = f->dev ? &ata[f->dev - 1] : NULL;
    if (d) {                        /* after a sleep: serial number, model and size are the same? */
        if (mem_same((const u8 *)&id[10], (const u8 *)&d->id[10], 20) &&
            mem_same((const u8 *)&id[27], (const u8 *)&d->id[27], 40) &&
            mem_same((const u8 *)&id[60], (const u8 *)&d->id[60], 4)) {
            if (!d->lba)
                simple_cmd(d, (u8)d->spt, (u8)(d->heads - 1), 0x91);
            set_multiple(d, id);
            return 0;
        }
        return 2;
    }
    int i = free_number();
    if (i < 0) {
        kprintf("ata: no number for the card in socket %u\n", c->socket);
        return -1;
    }
    d = &ata[i];
    memset(d, 0, sizeof *d);
    d->card = 1;
    d->io = h->io;
    d->ctl = h->ctl;
    if (!describe(d, id)) {
        d->sectors = 0;
        return -1;
    }
    d->dma = 0;
    set_multiple(d, id);
    f->dev = (u8)(i + 1);
    kprintf("ata%u: %x, card in socket %u, %u sectors, %s, \"%s\"\n", i, d->io, c->socket, (u32)d->sectors,
            d->lba ? "LBA" : "CHS", d->model);
    kfs_disk_added((u32)i);
    return 0;
}

static COLD void card_irq(const struct pccard *c)
{
    struct chan *h = &chans[CH_CARD + c->socket];
    h->irq = c->irq;
    vpicd_kernel_line(c->irq, 1);
    h->on = 1;
    ata_lines |= (u16)(1u << c->irq);
    kprintf("ata: channel %x by IRQ %u\n", h->io, c->irq);
}

/* The request that goes to the card ends now; whoever waits for it runs
 * with interrupts on and looks at the result. */
static COLD void card_out(u32 socket)
{
    u32 ch = CH_CARD + socket;
    chans[ch].gone = 1;
    if (rq.result == 1 && rq.ch == ch) {
        finish(-2);
        tell();
    }
}

static COLD int card_detach(u32 socket)
{
    struct cardif *f = &cards[socket];
    struct chan *h = &chans[CH_CARD + socket];
    card_out(socket);
    if (bc_busy() || ata_sync_busy())
        return 1;                   /* the kernel is inside a request of a program */
    f->asked = 0;
    if (h->irq) {
        vpicd_kernel_line(h->irq, 0);
        ata_lines &= (u16)~(1u << h->irq);
        h->irq = h->on = 0;
    }
    if (f->dev) {
        u32 dev = f->dev - 1u;
        f->dev = 0;
        ata[dev].sectors = 0;       /* every request for it fails from here on */
        reap();
        kio_forget(dev, 0, ~0u);
        kfs_disk_gone(dev);
    }
    return 0;
}

static COLD void card_quiet(u32 socket)
{
    ata_quiesce();
    cards[socket].asked = 0;
}

const struct pccard_driver ata_card_driver = {
    .func = 4, .lines = 4, .index = 1,
    .attach = card_attach, .irq = card_irq, .out = card_out, .detach = card_detach, .quiet = card_quiet,
};

/* A command from outside (IOR_IDE_PASS_THROUGH, ios.c) to a drive, by
 * programmed I/O and polled: r is the task file as in the SMART IOCTL
 * API's IDEREGS (features, count, sector, cylinder low and high,
 * drive/head, command), n the 512-byte sectors that follow at buf. The
 * registers the drive leaves come back in r, with the error register in
 * r[0] and the status in r[6]. 0, 1 if the drive reported an error, -1
 * if it did not answer. */
static int pass(u16 io, u16 ctl, int slave, u8 *r, u32 n, void *buf, int write, const struct atapi_dev *c)
{
    u8 *p = buf, s;
    ata_quiesce();
    if (select_idle(io, ctl, slave, r[5] & 0x4F))
        return -1;
    nien(ch_of(io), 0);
    for (u32 i = 0; i < 5; i++)
        outb(io + 1 + i, r[i]);
    outb(io + 7, r[6]);
    delay400(ctl);
    for (;;) {
        s = n ? wait_drq(io) : wait_idle(io);
        if (refused(s) || !n)
            break;
        if (write)
            outs16(io, p, 256);
        else
            ins16(io, p, 256);
        delay400(ctl);
        p += 512;
        n--;
    }
    for (u32 i = 0; i < 7; i++)
        r[i] = inb(io + 1 + i);     /* the status is read last: no interrupt stays pending */
    if (s == 0xFF) {
        clear_channel(ch_of(io), c);
        return -1;
    }
    return (s & (ST_ERR | ST_DF)) != 0;
}

int ata_pass(u32 dev, u8 *r, u32 n, void *buf, int write)
{
    const struct ata_dev *d = &ata[dev];
    return dev < ata_count ? pass(d->io, d->ctl, d->slave, r, n, buf, write, NULL) : -1;
}

/* the same to CD-ROM drive i: IDENTIFY PACKET DEVICE, say */
int atapi_pass(u32 i, u8 *r, u32 n, void *buf, int write)
{
    const struct atapi_dev *c = &atapi[i];
    return i < atapi_count ? pass(c->io, c->ctl, c->slave, r, n, buf, write, c) : -1;
}

/* ------------------------------------------------------------------ ATAPI
 * SCSI commands in a PACKET (A0h), by programmed I/O: the drive asks for
 * the 12 command bytes, then hands over the data in pieces of the byte
 * count it puts in the cylinder registers, an interrupt for each and one
 * at the end. REQUEST SENSE tells what went wrong. */

/* the request begins: 0, or as packet() */
static u32 start_packet(struct atapi_dev *c, const u8 *cmd, void *buf, u32 len, int async)
{
    if (select_idle(c->io, c->ctl, c->slave, 0))
        return 0x20000;
    new_request(ch_of(c->io), NULL, c, buf, 0, async);
    rq.len = len;
    u32 lim = len < 0xF800 ? (len ? len : 2) : 0xF800;
    outb(c->io + 1, 0);             /* PIO */
    outb(c->io + 4, (u8)lim);
    outb(c->io + 5, (u8)(lim >> 8));
    outb(c->io + 7, 0xA0);
    delay400(c->ctl);
    u8 s = wait_drq(c->io);
    if (s == 0xFF || (s & ST_ERR) || !(s & ST_DRQ)) {
        rq.told = rq.reported = 1;  /* it never went: nothing to tell */
        if (s == 0xFF)
            clear_channel(rq.ch, c);
        return (s & ST_ERR) ? ~0u : 0x20000;
    }
    rq.result = 1;
    rq.phase = PH_PACKET;
    outs16(c->io, cmd, 6);
    return 0;
}

/* 0, ~0 if the drive reports an error, 0x20000 if it does not answer */
static u32 packet(struct atapi_dev *c, const u8 *cmd, void *buf, u32 len)
{
    ata_quiesce();
    u32 e = start_packet(c, cmd, buf, len, 0);
    if (e)
        return e;
    delay400(c->ctl);
    int r = wait_req();
    return !r ? 0 : r == -1 ? ~0u : 0x20000;
}

/* READ (10) of n blocks at lba, at most 31: within the byte count limit's 0F800h */
#define READ10_MAX 31
#define READ10(lba, n) { 0x28, 0, (u8)((lba) >> 24), (u8)((lba) >> 16), (u8)((lba) >> 8), (u8)(lba), 0, 0, (u8)(n) }

/* n blocks into a buffer of kio.c, not waited for: 0 if the drive took
 * the command (kio_ended tells the end; an error there just means the caller reads it the usual way), -1 if not. */
int atapi_read_async(u32 i, u32 lba, u32 n, void *buf)
{
    if (i >= atapi_count || !n || n > READ10_MAX || !ata_idle())
        return -1;
    struct atapi_dev *c = &atapi[i];
    if (!chans[ch_of(c->io)].on || !c->blocks || lba + n > c->blocks)
        return -1;
    u8 cmd[12] = READ10(lba, n);
    reap();
    return start_packet(c, cmd, buf, n * 2048, 1) ? -1 : 0;
}

static u32 command(struct atapi_dev *c, const u8 *cmd, void *buf, u32 len)
{
    u32 e = packet(c, cmd, buf, len);
    if (e != ~0u)
        return e;
    u8 rs[12] = { 0x03, 0, 0, 0, 18 }, sense[18];
    memset(sense, 0, sizeof sense);
    if (packet(c, rs, sense, sizeof sense))
        return 0x40000;             /* hardware error: no sense either */
    e = (u32)(sense[2] & 15) << 16 | (u32)sense[12] << 8 | sense[13];
    if ((e >> 16) == 6)
        c->changed = 1, c->blocks = 0;
    return e ? e : 0x40000;
}

/* the same, once more if the drive only tells of a changed disc */
static u32 command_again(struct atapi_dev *c, const u8 *cmd, void *buf, u32 len)
{
    u32 e = command(c, cmd, buf, len);
    return (e >> 16) == 6 ? command(c, cmd, buf, len) : e;
}

COLD u32 atapi_ready(u32 i)
{
    if (i >= atapi_count)
        return 0x20000;
    struct atapi_dev *c = &atapi[i];
    u8 tur[12] = { 0 };
    u32 e = command(c, tur, NULL, 0);
    /* A changed disc is asked about once more, and so is an empty drive:
     * some tell the old disc's leaving first and then the new one. */
    for (u32 t = 0; t < 2 && ((e >> 16) == 6 || (e >> 8) == 0x23A); t++)
        e = command(c, tur, NULL, 0);
    if (e) {
        c->blocks = 0;
        return e;
    }
    u8 rc[12] = { 0x25 }, cap[8];
    if (!c->blocks && !command(c, rc, cap, sizeof cap))
        c->blocks = ((u32)cap[0] << 24 | (u32)cap[1] << 16 | (u32)cap[2] << 8 | cap[3]) + 1;
    return 0;
}

/* the audio and door commands of a CD-ROM drive (MMC), for MSCDEX's device
 * requests (mscdex.c): START STOP UNIT (1Bh), PREVENT ALLOW MEDIUM REMOVAL
 * (1Eh), READ SUB-CHANNEL (42h), READ TOC (43h), PLAY AUDIO (45h), PLAY
 * AUDIO MSF (47h), PAUSE/RESUME (4Bh), STOP PLAY/SCAN (4Eh); others are
 * refused (0x50000). */
u32 atapi_audio(u32 i, const u8 *cdb, void *buf, u32 len)
{
    if (i >= atapi_count)
        return 0x20000;
    switch (cdb[0]) {
    case 0x1B: case 0x1E: case 0x42: case 0x43: case 0x45: case 0x47: case 0x4B: case 0x4E:
        break;
    default:
        return 0x50000;
    }
    return command_again(&atapi[i], cdb, len ? buf : NULL, len);
}

/* READ TOC (43h), format 0 with MSF addresses: the 4-byte header (length,
 * first and last track) and 8 bytes per track and the lead-out (AAh) */
u32 atapi_toc(u32 i, void *buf, u32 len)
{
    if (i >= atapi_count)
        return 0x20000;
    u8 cmd[12] = { 0x43, 0x02, 0, 0, 0, 0, 0, (u8)(len >> 8), (u8)len };
    memset(buf, 0, len);
    return command_again(&atapi[i], cmd, buf, len);
}

u32 atapi_read(u32 i, u32 lba, u32 n, void *buf)
{
    if (i >= atapi_count)
        return 0x20000;
    struct atapi_dev *c = &atapi[i];
    u8 *p = buf;
    for (u32 k; n; lba += k, n -= k, p += k * 2048) {
        k = n > READ10_MAX ? READ10_MAX : n;
        if (kio_take(KIO_CD + i, lba, k, p))
            continue;               /* read in the background for this call (kio.c) */
        if (kio_silent(KIO_CD + i)) {
            c->changed = 1, c->blocks = 0;
            return 0x20000;
        }
        u8 cmd[12] = READ10(lba, k);
        u32 e = command(c, cmd, p, k * 2048);
        if (e)                      /* a changed disc too: its blocks are not the ones asked for */
            return e;
    }
    return 0;
}

/* ------------------------------------------------------------------ panic
 * panic() writes the end of the kernel's log to its file (klog.c) with
 * interrupts off, whatever the disk was doing: a bus master transfer is
 * stopped, a command still going gets some time, then a software reset
 * (SRST) if the drive stays busy or still wants data. Then one sector at
 * a time by programmed I/O, the drive's interrupt off (nIEN), and FLUSH
 * CACHE at the end. Only for drives addressed by LBA: a reset would undo
 * the geometry a CHS drive was given by the BIOS. 0, or -1. */
#define PANIC_SPIN 2000000u         /* status polls: a second or so */

static u8 panic_wait(u16 io, u8 want)
{
    for (u32 i = 0; i < PANIC_SPIN; i++) {
        u8 s = inb(io + 7);
        if (!(s & ST_BSY) && (!want || (s & (want | ST_ERR | ST_DF))))
            return s;
    }
    return 0xFF;
}

COLD int ata_panic_write(u32 dev, u32 lba, u32 n, const void *buf)
{
    if (dev >= ata_count || !ata[dev].lba)
        return -1;
    struct ata_dev *d = &ata[dev];
    if (d->bm)
        outb(d->bm, 0);             /* no bus master transfer */
    outb(d->ctl, 2);                /* nIEN */
    u8 s = panic_wait(d->io, 0);
    if (s == 0xFF || (s & ST_DRQ)) {
        outb(d->ctl, 2 | 4);        /* SRST */
        delay400(d->ctl);
        delay400(d->ctl);
        outb(d->ctl, 2);
        for (u32 i = 0; i < 2000; i++)
            delay400(d->ctl);       /* the drive may be busy for a while after it */
        if (panic_wait(d->io, 0) == 0xFF)
            return -1;
    }
    const u8 *p = buf;
    for (u32 i = 0; i < n; i++, p += 512) {
        if (issue(d, lba + i, 1, 0x30, 0x34))  /* WRITE SECTORS (EXT) */
            return -1;
        delay400(d->ctl);
        s = panic_wait(d->io, ST_DRQ);
        if (!wants_data(s))
            return -1;
        outs16(d->io, p, 256);
        delay400(d->ctl);
        s = panic_wait(d->io, 0);
        if (refused(s))
            return -1;
    }
    select(d, 0);
    outb(d->io + 7, d->lba48 ? 0xEA : 0xE7);
    delay400(d->ctl);
    panic_wait(d->io, 0);
    return 0;
}
