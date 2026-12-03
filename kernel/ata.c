/* SPDX-License-Identifier: GPL-2.0-or-later
 * IDE/ATA hard disks in protected mode, by programmed I/O
 * (docs/cleanroom/disk.md, "The ATA driver").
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

struct ata_dev ata[ATA_MAX];
u32 ata_count;
u32 ata_atapi;                      /* bit n: channel n has an ATAPI device (left alone) */

#define ST_BSY 0x80
#define ST_DRDY 0x40
#define ST_DF 0x20
#define ST_DRQ 0x08
#define ST_ERR 0x01
#define SPIN 20000000u              /* status polls before a timeout: seconds on any machine */

static u16 io_of(u32 ch) { return ch ? 0x170 : 0x1F0; }
static u16 ctl_of(u32 ch) { return ch ? 0x376 : 0x3F6; }

static inline u16 inw(u16 p) { u16 v; __asm__ volatile("inw %1,%0" : "=a"(v) : "Nd"(p)); return v; }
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

void ata_init(void)
{
    static u16 id[256];
    for (u32 ch = 0; ch < 2; ch++) {
        u32 first = ata_count, atapi = 0;
        for (u32 sl = 0; sl < 2; sl++) {
            int k = identify(ch, sl, id);
            if (k == 2) {
                atapi = 1;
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
            model(d->model, id);
            if (!d->sectors || (!d->lba && (!d->heads || !d->spt || d->heads > 16 || d->spt > 63)))
                continue;
            ata_count++;
        }
        if (atapi && ata_count > first) {
            kprintf("ata: channel %x has an ATAPI device: its disks stay with the BIOS\n", io_of(ch));
            ata_count = first;
        }
        if (ata_count == first && inb(io_of(ch) + 7) != 0xFF)
            outb(ctl_of(ch), 0x00); /* not ours: interrupts on, as the BIOS left them */
    }
    for (u32 i = 0; i < ata_count; i++) {
        struct ata_dev *d = &ata[i];
        kprintf("ata%u: %x %s, %u sectors, %s, \"%s\"\n", i, d->io, d->slave ? "slave" : "master",
                (u32)d->sectors, d->lba48 ? "LBA48" : d->lba ? "LBA" : "CHS", d->model);
    }
}

/* Sets the task file for n (1..256, or 65536 with LBA48) sectors at lba
 * and issues cmd (the 28-bit command; +4 is the 48-bit one). */
static int issue(struct ata_dev *d, u64 lba, u32 n, u8 cmd)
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
        outb(d->io + 7, (u8)(cmd + 4));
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

/* n sectors at lba to (from) buf; 0 or an error. CHS requests do not cross
 * a track (some old drives cannot), the others take up to 256 sectors. */
int ata_rw(u32 dev, u64 lba, u32 n, void *buf, int write)
{
    if (dev >= ata_count || lba + n > ata[dev].sectors)
        return -1;
    struct ata_dev *d = &ata[dev];
    u8 *p = buf;
    while (n) {
        u32 k = n > 256 ? 256 : n;
        if (!d->lba) {
            u32 left = d->spt - (u32)lba % d->spt;
            if (k > left)
                k = left;
        }
        if (issue(d, lba, k & (d->lba48 ? 0xFFFF : 0xFF), write ? 0x30 : 0x20)) {
            d->errors++;
            return -1;
        }
        for (u32 i = 0; i < k; i++) {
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
                outs16(d->io, p, 256);
            else
                ins16(d->io, p, 256);
            p += 512;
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
