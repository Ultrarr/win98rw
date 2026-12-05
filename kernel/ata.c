/* SPDX-License-Identifier: GPL-2.0-or-later
 * IDE/ATA hard disks in protected mode, by programmed I/O or, on a PCI
 * IDE controller the BIOS set up for it, by bus master DMA
 * (docs/cleanroom/disk.md, "ATA disks").
 *
 * The two legacy channels (1F0h/3F6h and 170h/376h), master and slave.
 * A device is found by IDENTIFY DEVICE; ATAPI devices (CD-ROM drives)
 * answer with their signature and are left alone, and so is their whole
 * channel: a DOS CD-ROM driver programs that channel itself, and two
 * drivers must not take turns on one channel's registers. The drive's
 * interrupt stays off (nIEN): the kernel polls, a request runs from start
 * to end inside one kernel entry, so nothing else touches the channel in
 * between. LBA28, LBA48 for disks beyond 128 GiB, CHS with the drive's
 * current geometry for disks without LBA (the BIOS has set it with
 * INITIALIZE DEVICE PARAMETERS; we never reset a drive, which would undo
 * that). */
#include "kernel.h"
#include "kfs.h"
#include "vmmint.h"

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


static u16 io_of(u32 ch) { return ch ? 0x170 : 0x1F0; }
static u16 ctl_of(u32 ch) { return ch ? 0x376 : 0x3F6; }

static inline void ins16(u16 p, void *d, u32 n)
{
    __asm__ volatile("cld; rep insw" : "+D"(d), "+c"(n) : "d"(p) : "memory");
}
static inline void outs16(u16 p, const void *s, u32 n)
{
    __asm__ volatile("cld; rep outsw" : "+S"(s), "+c"(n) : "d"(p) : "memory");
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
    }
    return 0xFF;
}

static void select(const struct ata_dev *d, u8 head_bits)
{
    outb(d->io + 6, (u8)(0xA0 | (d->slave ? 0x10 : 0) | head_bits));
    delay400(d->ctl);
}

static void model(char *dst, const u16 *id)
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
static int identify(u32 ch, u32 sl, u16 *id)
{
    u16 io = io_of(ch), ctl = ctl_of(ch);
    if (inb(io + 7) == 0xFF)
        return 0;                   /* nothing drives the bus */
    outb(ctl, 0x02);                /* nIEN: we poll */
    outb(io + 6, (u8)(0xA0 | (sl ? 0x10 : 0)));
    delay400(ctl);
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
    if (s == 0xFF || (s & (ST_ERR | ST_DF)) || !(s & ST_DRQ))
        return 0;
    ins16(io, id, 256);
    return 1;
}

static int pio_rw(struct ata_dev *d, u64 lba, u32 n, u8 *p, int write);
static u32 *prd;                    /* bus master DMA: the region table, a page of its own */
static u32 prd_phys;

static int same(const u8 *a, const u8 *b, u32 n)
{
    while (n--)
        if (*a++ != *b++)
            return 0;
    return 1;
}

static u32 pci_read(u32 bus, u32 dev, u32 fn, u32 reg)
{
    u32 v, a = 0x80000000u | bus << 16 | dev << 11 | fn << 8 | (reg & 0xFC);
    __asm__ volatile("outl %0, %w1" :: "a"(a), "Nd"((u16)0xCF8));
    __asm__ volatile("inl %w1, %0" : "=a"(v) : "Nd"((u16)0xCFC));
    return v;
}

static void pci_write(u32 bus, u32 dev, u32 fn, u32 reg, u32 v)
{
    u32 a = 0x80000000u | bus << 16 | dev << 11 | fn << 8 | (reg & 0xFC);
    __asm__ volatile("outl %0, %w1" :: "a"(a), "Nd"((u16)0xCF8));
    __asm__ volatile("outl %0, %w1" :: "a"(v), "Nd"((u16)0xCFC));
}

/* The bus master registers of the PCI IDE controller that decodes the
 * legacy channels (class 01h, subclass 01h, programming interface bit 7
 * "bus master", bits 0 and 2 clear: both channels in compatibility mode).
 * A drive keeps DMA when it has a DMA mode selected, the BIOS marked it
 * set up (status bit 5 or 6) and a read by DMA gives the same sectors as
 * one by PIO; else PIO. SET W98RW_IDEDMA=ON before W98RW drops the first
 * two conditions (as the DMA box of Windows 98's disk properties),
 * W98RW_IDEDMA=OFF keeps every drive on PIO. */
static void dma_init(void)
{
    const char *sw = vmm_getenv("W98RW_IDEDMA");
    int force = sw && (sw[0] | 0x20) == 'o' && (sw[1] | 0x20) == 'n';
    u32 want = 0;
    for (u32 i = 0; i < ata_count; i++) {
        if (ata[i].dma == 2 && !force)
            ata[i].dma = 0;         /* no DMA mode selected: nobody set it up */
        want |= ata[i].dma;
    }
    if (!want || (sw && (sw[0] | 0x20) == 'o' && (sw[1] | 0x20) == 'f')) {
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
    static u8 a[4096] __attribute__((aligned(4096))), b[4096] __attribute__((aligned(4096)));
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
        if (pio_rw(d, 0, n, a, 0))
            continue;
        d->dma = 1;
        if (ata_rw(i, 0, n, b, 0) || !d->dma || !same(a, b, n * 512)) {
            kprintf("ata%u: a DMA read does not match: PIO\n", i);
            d->dma = 0;
        }
    }
}

/* IDENTIFY PACKET DEVICE: 1 and the words in id, else 0 */
static int identify_packet(u32 ch, u32 sl, u16 *id)
{
    u16 io = io_of(ch), ctl = ctl_of(ch);
    outb(io + 6, (u8)(0xA0 | (sl ? 0x10 : 0)));
    delay400(ctl);
    if (wait_idle(io) == 0xFF)
        return 0;
    outb(io + 7, 0xA1);
    delay400(ctl);
    u8 s = wait_drq(io);
    if (s == 0xFF || (s & (ST_ERR | ST_DF)) || !(s & ST_DRQ))
        return 0;
    ins16(io, id, 256);
    return (id[0] >> 14) == 2 && ((id[0] >> 8) & 0x1F) == 5;    /* ATAPI, a CD-ROM device */
}

void ata_init(void)
{
    static u16 id[256];
    for (u32 ch = 0; ch < 2; ch++) {
        u32 first = ata_count, has_atapi = 0;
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
            if ((id[59] & 0x100) && (id[59] & 0xFF) > 1 && (id[59] & 0xFF) <= 128)
                d->mult = (u8)(id[59] & 0xFF);  /* as the BIOS set it: never changed */
            /* DMA: the drive has it (49 bit 8) and a DMA mode selected (63
             * multiword, 88 Ultra DMA when 53 bit 2 says it is valid) */
            if (d->lba && (id[49] & 0x100))
                d->dma = (id[63] & 0x0700) || ((id[53] & 4) && (id[88] & 0x7F00)) ? 1 : 2;
            model(d->model, id);
            if (!d->sectors || (!d->lba && (!d->heads || !d->spt || d->heads > 16 || d->spt > 63)))
                continue;
            ata_count++;
        }
        if (has_atapi && ata_count > first) {
            kprintf("ata: channel %x has an ATAPI device: its disks stay with the BIOS\n", io_of(ch));
            ata_count = first;
        } else if (has_atapi) {
            /* a channel of CD-ROM drives only: ours (ATAPI below) */
            for (u32 sl = 0; sl < 2 && atapi_count < ATAPI_MAX; sl++)
                if (identify(ch, sl, id) == 2 && identify_packet(ch, sl, id)) {
                    struct atapi_dev *c = &atapi[atapi_count++];
                    memset(c, 0, sizeof *c);
                    c->io = io_of(ch);
                    c->ctl = ctl_of(ch);
                    c->slave = (u8)sl;
                    c->changed = 1;
                    model(c->model, id);
                    kprintf("ata: CD-ROM %u: %x %s, \"%s\"\n", atapi_count - 1, c->io,
                            sl ? "slave" : "master", c->model);
                }
            if (atapi_count)
                continue;           /* nIEN stays: the kernel polls this channel too */
        }
        if (ata_count == first && inb(io_of(ch) + 7) != 0xFF)
            outb(ctl_of(ch), 0x00); /* not ours: interrupts on, as the BIOS left them */
    }
    dma_init();
    for (u32 i = 0; i < ata_count; i++) {
        struct ata_dev *d = &ata[i];
        kprintf("ata%u: %x %s, %u sectors, %s, %s, \"%s\"\n", i, d->io, d->slave ? "slave" : "master",
                (u32)d->sectors, d->lba48 ? "LBA48" : d->lba ? "LBA" : "CHS",
                d->dma ? "DMA" : d->mult > 1 ? "PIO, multiple" : "PIO", d->model);
    }
}

/* Sets the task file for n (1..256, or 65536 with LBA48) sectors at lba
 * and issues cmd, or cmd48 on an LBA48 drive. */
static int issue(struct ata_dev *d, u64 lba, u32 n, u8 cmd, u8 cmd48)
{
    if (wait_idle(d->io) == 0xFF)
        return -1;
    if (d->lba48) {
        select(d, 0x40);
        if (wait_idle(d->io) == 0xFF)
            return -1;
        outb(d->io + 2, (u8)(n >> 8));
        outb(d->io + 3, (u8)(lba >> 24));
        outb(d->io + 4, (u8)(lba >> 32));
        outb(d->io + 5, (u8)(lba >> 40));
        outb(d->io + 2, (u8)n);
        outb(d->io + 3, (u8)lba);
        outb(d->io + 4, (u8)(lba >> 8));
        outb(d->io + 5, (u8)(lba >> 16));
        outb(d->io + 7, cmd48);
    } else if (d->lba) {
        select(d, (u8)(0x40 | ((lba >> 24) & 15)));
        if (wait_idle(d->io) == 0xFF)
            return -1;
        outb(d->io + 2, (u8)n);
        outb(d->io + 3, (u8)lba);
        outb(d->io + 4, (u8)(lba >> 8));
        outb(d->io + 5, (u8)(lba >> 16));
        outb(d->io + 7, cmd);
    } else {
        u32 l = (u32)lba, s = l % d->spt + 1, t = l / d->spt, h = t % d->heads, c = t / d->heads;
        if (c >= 65536)
            return -1;
        select(d, (u8)h);
        if (wait_idle(d->io) == 0xFF)
            return -1;
        outb(d->io + 2, (u8)n);
        outb(d->io + 3, (u8)s);
        outb(d->io + 4, (u8)c);
        outb(d->io + 5, (u8)(c >> 8));
        outb(d->io + 7, cmd);
    }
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

/* one DMA command of n (1..256) sectors; 0, or -1 with the drive left idle
 * (the caller then turns DMA off and goes by PIO) */
static int dma_cmd(struct ata_dev *d, u64 lba, u32 n, int write)
{
    u16 bm = d->bm;
    u8 dir = write ? 0x00 : 0x08;
    outb(bm, dir);                  /* stopped */
    outb((u16)(bm + 2), (u8)((inb((u16)(bm + 2)) & 0x60) | 0x06));  /* error and interrupt cleared */
    outl((u16)(bm + 4), prd_phys);
    if (issue(d, lba, n & (d->lba48 ? 0xFFFF : 0xFF), write ? 0xCA : 0xC8, write ? 0x35 : 0x25))
        return -1;
    outb(bm, (u8)(dir | 1));
    u8 bs = 0, s = 0;
    u32 i;
    for (i = 0; i < SPIN; i++) {
        if (!(i & 63))
            vtd_ms();               /* interrupts are off: the clock is read here instead */
        bs = inb((u16)(bm + 2));
        s = inb(d->ctl);            /* the alternate status */
        if (bs & 0x02)
            break;
        if (!(s & ST_BSY) && (!(bs & 0x01) || (s & (ST_ERR | ST_DF))))
            break;
    }
    outb(bm, dir);
    outb((u16)(bm + 2), (u8)((bs & 0x60) | 0x06));
    s = inb(d->io + 7);             /* the status read acknowledges the drive */
    if (i == SPIN || (bs & 0x03) || (s & (ST_BSY | ST_ERR | ST_DF | ST_DRQ))) {
        kprintf("ata: DMA %s error at sector %u: status %x, bus master %x, error %x: PIO from now on\n",
                write ? "write" : "read", (u32)lba, s, bs, inb(d->io + 1));
        if (s & ST_BSY)
            wait_idle(d->io);
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------ requests */

/* n sectors by PIO, in blocks of d->mult sectors per DRQ when the BIOS set
 * READ/WRITE MULTIPLE up (fewer waits for the drive) */
static int pio_rw(struct ata_dev *d, u64 lba, u32 n, u8 *p, int write)
{
    while (n) {
        u32 k = n > 256 ? 256 : n;
        if (!d->lba) {
            u32 left = d->spt - (u32)lba % d->spt;
            if (k > left)
                k = left;
        }
        u32 blk = d->mult > 1 ? d->mult : 1;
        u8 c28 = blk > 1 ? (write ? 0xC5 : 0xC4) : (write ? 0x30 : 0x20);
        u8 c48 = blk > 1 ? (write ? 0x39 : 0x29) : (write ? 0x34 : 0x24);
        if (issue(d, lba, k & (d->lba48 ? 0xFFFF : 0xFF), c28, c48)) {
            d->errors++;
            return -1;
        }
        for (u32 i = 0; i < k; i += blk) {
            u32 m = k - i < blk ? k - i : blk;
            vtd_ms();               /* interrupts are off: the clock is read here instead */
            delay400(d->ctl);
            u8 s = wait_drq(d->io);
            if (s == 0xFF || (s & (ST_ERR | ST_DF)) || !(s & ST_DRQ)) {
                kprintf("ata: %s error at sector %u: status %x error %x\n", write ? "write" : "read",
                        (u32)lba + i, s, inb(d->io + 1));
                d->errors++;
                return -1;
            }
            if (write)
                outs16(d->io, p, 256 * m);
            else
                ins16(d->io, p, 256 * m);
            p += 512 * m;
        }
        if (write) {
            u8 s = wait_idle(d->io);
            if (s == 0xFF || (s & (ST_ERR | ST_DF))) {
                d->errors++;
                return -1;
            }
        }
        inb(d->io + 7);             /* the status read acknowledges the drive */
        lba += k;
        n -= k;
        d->ops++;
    }
    return 0;
}

/* n sectors at lba to (from) buf; 0 or an error. CHS requests do not cross
 * a track (some old drives cannot), the others take up to 256 sectors. */
int ata_rw(u32 dev, u64 lba, u32 n, void *buf, int write)
{
    if (dev >= ata_count || lba + n > ata[dev].sectors)
        return -1;
    struct ata_dev *d = &ata[dev];
    u8 *p = buf;
    while (n && d->dma) {
        u32 k = n > 256 ? 256 : n;
        if (!prd_fill(p, k * 512, write))
            break;                  /* this request by PIO */
        if (dma_cmd(d, lba, k, write)) {
            d->dma = 0;
            d->errors++;
            break;
        }
        lba += k;
        n -= k;
        p += k * 512;
        d->ops++;
    }
    return n ? pio_rw(d, lba, n, p, write) : 0;
}

/* FLUSH CACHE: what the drive keeps in its own write cache goes to the
 * medium. Drives without the command abort it, which is fine. */
void ata_flush(u32 dev)
{
    if (dev >= ata_count)
        return;
    struct ata_dev *d = &ata[dev];
    if (wait_idle(d->io) == 0xFF)
        return;
    select(d, 0);
    outb(d->io + 7, d->lba48 ? 0xEA : 0xE7);
    delay400(d->ctl);
    wait_idle(d->io);
}

/* ------------------------------------------------------------------ ATAPI
 * SCSI commands in a PACKET (A0h), by programmed I/O and polling: the
 * drive asks for the 12 command bytes, then hands over the data in
 * pieces of the byte count it puts in the cylinder registers. REQUEST
 * SENSE tells what went wrong. */

static u32 packet(struct atapi_dev *c, const u8 *cmd, void *buf, u32 len)
{
    struct ata_dev d = { .io = c->io, .ctl = c->ctl, .slave = c->slave };
    if (wait_idle(c->io) == 0xFF)
        return 0x20000;
    select(&d, 0);
    if (wait_idle(c->io) == 0xFF)
        return 0x20000;
    u32 lim = len < 0xF800 ? (len ? len : 2) : 0xF800;
    outb(c->io + 1, 0);             /* PIO */
    outb(c->io + 4, (u8)lim);
    outb(c->io + 5, (u8)(lim >> 8));
    outb(c->io + 7, 0xA0);
    delay400(c->ctl);
    u8 s = wait_drq(c->io);
    if (s == 0xFF || (s & ST_ERR) || !(s & ST_DRQ))
        return (s & ST_ERR) ? ~0u : 0x20000;
    outs16(c->io, cmd, 6);
    delay400(c->ctl);
    u32 done = 0;
    for (;;) {
        s = wait_idle(c->io);
        if (s == 0xFF)
            return 0x20000;
        if (s & ST_ERR)
            return ~0u;             /* the sense data say why */
        if (!(s & ST_DRQ))
            break;
        u32 n = inb(c->io + 4) | (u32)inb(c->io + 5) << 8;
        u8 *p = (u8 *)buf + done;
        u32 take = n > len - done ? len - done : n;
        ins16(c->io, p, take / 2);
        for (u32 k = take / 2; k < (n + 1) / 2; k++)
            inw(c->io);             /* more than asked for: dropped */
        done += take;
        delay400(c->ctl);
    }
    return 0;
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
        c->changed = 1;
    return e ? e : 0x40000;
}

u32 atapi_ready(u32 i)
{
    if (i >= atapi_count)
        return 0x20000;
    struct atapi_dev *c = &atapi[i];
    u8 tur[12] = { 0 };
    u32 e = command(c, tur, NULL, 0);
    if ((e >> 16) == 6)
        e = command(c, tur, NULL, 0);   /* the disc changed: asked once more */
    if (e) {
        c->blocks = 0;
        return e;
    }
    u8 rc[12] = { 0x25 }, cap[8];
    if (!c->blocks && !command(c, rc, cap, sizeof cap))
        c->blocks = ((u32)cap[0] << 24 | (u32)cap[1] << 16 | (u32)cap[2] << 8 | cap[3]) + 1;
    return 0;
}

u32 atapi_read(u32 i, u32 lba, u32 n, void *buf)
{
    if (i >= atapi_count)
        return 0x20000;
    struct atapi_dev *c = &atapi[i];
    u8 *p = buf;
    while (n) {
        u32 k = n > 31 ? 31 : n;    /* within the byte count limit's 0F800h */
        u8 cmd[12] = { 0x28, 0, (u8)(lba >> 24), (u8)(lba >> 16), (u8)(lba >> 8), (u8)lba, 0, 0, (u8)k };
        u32 e = command(c, cmd, p, k * 2048);
        if ((e >> 16) == 6)
            e = command(c, cmd, p, k * 2048);
        if (e)
            return e;
        lba += k;
        n -= k;
        p += k * 2048;
    }
    return 0;
}
