/* SPDX-License-Identifier: GPL-2.0-or-later
 * Diskette drives in protected mode (docs/cleanroom/disk.md, "Diskettes"):
 * the PC's own controller (NEC 765 / Intel 82077 at 3F0h-3F7h, IRQ 6, DMA
 * channel 2), so that the kernel's FAT driver serves A: and B: with long
 * names. bcache.c and kfsvol.c see a disk whose medium can be changed.
 *
 * One request at a time, moved on by the controller's interrupt and by the
 * clock (spin-up, head settling, time-outs: fdc_tick). A read may go into a
 * slot of kio.c and a write from the cache's buffer without the kernel
 * waiting for it; a request it does wait for leaves the interrupts on.
 *
 * The change line (3F7h bit 7) is looked at before every command. Once it
 * said that the disk was taken out only sector 0 can be read: nothing meant
 * for the old disk reaches another one, until kfsvol.c has found out which
 * disk is in (fdc_accept).
 *
 * The BIOS still serves INT 13h for these drives (formatting, copy
 * protection, diskette copiers). The controller is lent to it for the time
 * of a call, and to a DOS program that programs it by itself for as long as
 * it does (the ports are trapped). */
#include "kernel.h"
#include "bootinfo.h"
#include "kfs.h"
#include "settings.h"

#define DOR 0x3F2
#define MSR 0x3F4
#define FIFO 0x3F5
#define DIR 0x3F7                   /* read: bit 7 the change line; written: the data rate */
#define FD_IRQ 6
#define FD_DMA 2

/* our choices, in ms */
#define SPIN_UP 500                 /* the BIOSes' too */
#define SETTLE 15
#define MOTOR_OFF 2000              /* after the last request */
#define LOOK_MS 250                 /* no hand changes a disk faster */
#define NONE_MS 1000                /* an empty drive is asked again after this long */
#define PORTS_MS 1000               /* a program that used the ports itself: ours again after this long */
#define TRIES 6

#define TRACK_MAX 36                /* sectors: 2.88 MB */
#define BUF_PAGES ((TRACK_MAX * 512 + 4095) / 4096)

enum { M_UNKNOWN, M_NONE, M_BAD, M_IN };
static struct fdrv {
    u8 type;                        /* CMOS 10h: 1 360K, 2 1.2M, 3 720K, 4 1.44M, 5/6 2.88M; 0: no drive of ours */
    u8 line, trust;                 /* it has a change line; that was seen working */
    u8 media;                       /* M_*: what is in, as found last */
    u8 changed;                     /* the disk may be another one: only sector 0, until fdc_accept */
    u8 wp, rate, spt, heads, step2; /* step2: 40 tracks in a drive of 80 */
    u8 motor, bios_new;             /* bios_new: the BIOS has not been told of the last change */
    s16 cyl;                        /* -1: not known */
    u16 cyls;
    u32 sectors;
    u32 motor_at, used, seen;       /* vtd_ms: turned on; last request; the change line said the same disk */
    u32 none_at;
    u32 ops, errors;
} fd[FDD_MAX];
u32 fdc_drives;                     /* bit per drive of ours */

/* a request's result */
#define R_GOING 1
#define R_OK 0
#define R_ERR (-1)

enum { P_IDLE, P_WAIT, P_RESET, P_RECAL, P_SEEK, P_ID, P_BOOT, P_XFER };
static struct {
    volatile s8 result;
    u8 phase, dr, write, async, reported;
    u8 step, rate_i, tries, chosen; /* step: how far the change line was cleared */
    u32 lba, n, done, k;            /* k: sectors of the command that goes */
    u8 *buf;
    u32 since, due;                 /* the command began; P_WAIT ends */
} rq;
static u32 bad_dev, bad_lba, bad_n, bad_at;     /* the last read that failed */

enum { O_KERNEL, O_BIOS, O_PORTS };
static u8 owner = O_KERNEL;         /* who programs the controller */
static struct vm *owner_vm;
static u32 ports_at;
static u8 have_irq, need_reset = 1, silent, wanted;
static u32 buf_phys;
static u8 *dbuf;                    /* the DMA buffer: a track */

/* ------------------------------------------------------- the controller */

static u8 dor_now(void)
{
    u8 v = 0x0C;                    /* not reset, DMA and interrupt on */
    for (u32 i = 0; i < FDD_MAX; i++)
        v |= (u8)(fd[i].motor << (4 + i));
    return (u8)(v | rq.dr);
}

static int put(u8 v)
{
    for (u32 i = 0; i < 20000; i++) {
        u8 s = inb(MSR);
        if ((s & 0xC0) == 0x80) {
            outb(FIFO, v);
            return 0;
        }
        if ((s & 0xC0) == 0xC0)
            break;                  /* it wants to tell something: out of step */
    }
    need_reset = 1;
    return -1;
}

static int get(void)
{
    for (u32 i = 0; i < 20000; i++) {
        u8 s = inb(MSR);
        if ((s & 0xC0) == 0xC0)
            return inb(FIFO);
        if ((s & 0xD0) == 0x80)
            break;                  /* idle: nothing comes */
    }
    return -1;
}

static int cmd(const u8 *c, u32 n)
{
    for (u32 i = 0; i < n; i++)
        if (put(c[i]))
            return -1;
    return 0;
}

/* the result bytes: how many came */
static u32 results(u8 *r, u32 n)
{
    u32 i = 0;
    for (int v; i < n && (v = get()) >= 0; i++)
        r[i] = (u8)v;
    return i;
}

/* SENSE INTERRUPT STATUS: ST0 and the cylinder; -1 if there was none */
static int sense(u8 *pcn)
{
    u8 r[2] = { 0x80, 0 };
    if (put(0x08) || !results(r, 1) || r[0] == 0x80 || !results(r + 1, 1))
        return -1;
    *pcn = r[1];
    return r[0];
}

/* the step rate, 3 ms, for a 360K drive 6 ms: its unit goes with the data
 * rate (1, 1.7, 2 and half a ms) */
static void specify(const struct fdrv *d)
{
    static const u8 ms3[4] = { 3, 2, 2, 6 };
    u8 c[3] = { 0x03, (u8)((16 - ms3[d->rate] * (d->type == 1 ? 2 : 1)) << 4 | 0x0F), 0x02 };
    cmd(c, 3);
}

static void set_rate(struct fdrv *d, u8 rate)
{
    d->rate = rate;
    outb(DIR, rate);
    specify(d);
}

static void begin_wait(u8 phase)
{
    rq.phase = phase;
    rq.since = vtd_ms();
}

static void wait_until(u32 at)
{
    rq.phase = P_WAIT;
    rq.due = at;
    vtd_arm();
}

static void finish(s8 result)
{
    struct fdrv *d = &fd[rq.dr];
    rq.phase = P_IDLE;
    rq.result = result;
    d->used = vtd_ms();
    if (!result) {
        d->ops++;
        d->seen = d->used;
    }
    if (!rq.write && result && rq.lba) {
        bad_dev = rq.dr;
        bad_lba = rq.lba;
        bad_n = rq.n;
        bad_at = d->used;
    } else
        bad_n = 0;
}

static void motor_on(struct fdrv *d)
{
    if (!d->motor) {
        d->motor = 1;
        d->motor_at = vtd_ms();
    }
    outb(DOR, dor_now());
}

/* The controller is reset; its interrupt then tells it is ready */
static void reset(void)
{
    for (u32 i = 0; i < FDD_MAX; i++)
        fd[i].cyl = -1;
    begin_wait(P_RESET);
    outb(DOR, (u8)(dor_now() & ~4u));
    for (u32 i = 0; i < 20; i++)
        io_wait();                  /* some microseconds; not a read of the
                                       controller, which can end the reset */
    outb(DOR, dor_now());
}

static void seek(u32 cyl)
{
    u8 c[3] = { 0x0F, rq.dr, (u8)cyl };
    begin_wait(P_SEEK);
    cmd(c, 3);
}

static void recalibrate(void)
{
    u8 c[2] = { 0x07, rq.dr };
    begin_wait(P_RECAL);
    cmd(c, 2);
}

/* a sector command for k sectors from sector s (0-based) of a track */
static void transfer(struct fdrv *d, u8 phase, u32 cyl, u32 head, u32 s, u32 k, int write)
{
    u8 gap = d->spt > 18 && d->rate != 3 ? 0x0C : d->step2 ? 0x23 : d->rate == 2 ? 0x2A : 0x1B;
    u8 c[9] = { write ? 0x45 : 0x66, (u8)(head << 2 | rq.dr), (u8)cyl, (u8)head, (u8)(s + 1), 2, d->spt, gap, 0xFF };
    vdmad_kernel(FD_DMA, buf_phys, k * 512, write);
    begin_wait(phase);
    cmd(c, 9);
}

/* ------------------------------------------------------------ a request */

/* the data rates a drive's disks can have, the likeliest first */
static const u8 rates[7][3] = {
    { 0, 0, 0 }, { 2, 2, 2 }, { 0, 1, 1 }, { 2, 2, 2 }, { 0, 2, 2 }, { 3, 0, 2 }, { 3, 0, 2 }
};

/* what the boot sector says; without a parameter block (disks of DOS 1,
 * other systems') what a disk of this rate has */
static void geometry(struct fdrv *d, const u8 *s)
{
    u32 bps = s[11] | s[12] << 8, tot = s[19] | s[20] << 8, spt = s[24] | s[25] << 8, heads = s[26] | s[27] << 8;
    int five = d->type <= 2;
    d->heads = 2;
    d->spt = d->rate == 3 ? 36 : d->rate == 0 ? (five ? 15 : 18) : 9;
    d->cyls = five && d->rate ? 40 : 80;
    if (bps == 512 && spt >= 8 && spt <= TRACK_MAX && (heads == 1 || heads == 2) && tot >= spt * heads &&
        tot <= 84 * spt * heads) {
        d->spt = (u8)spt;
        d->heads = (u8)heads;
        d->cyls = (u16)((tot + spt * heads - 1) / (spt * heads));
        d->sectors = tot;
    } else
        d->sectors = (u32)d->cyls * d->spt * d->heads;
    d->step2 = d->type == 2 && d->cyls <= 42;
}

static void no_disk(struct fdrv *d)
{
    d->media = M_NONE;
    d->none_at = vtd_ms();
    d->sectors = 0;
    finish(R_ERR);
}

/* The next thing the request needs is begun, or it ends */
static void go_on(void)
{
    struct fdrv *d = &fd[rq.dr];
    if (need_reset) {
        if (silent >= 3) {
            finish(R_ERR);
            return;
        }
        need_reset = 0;
        reset();
        return;
    }
    motor_on(d);
    if (d->line && inb(DIR) & 0x80) {
        /* Taken out, or never looked at: the line stays set until the heads
         * step with a disk in. Track 0 needs no step: out to 1 first. */
        d->changed = d->bios_new = 1;
        d->media = M_UNKNOWN;
        if (rq.step < 2) {
            if (d->cyl < 0)
                recalibrate();
            else {
                rq.step++;
                seek(d->cyl ? 0 : 1);
            }
            return;
        }
        if (d->trust) {
            no_disk(d);
            return;
        }
        rq.step = 3;                /* a drive without the line, perhaps: can it be read? */
    } else {
        if (d->line)
            d->trust = 1;
        if (rq.step == 3)
            rq.step = 0;
    }
    if (d->changed && (rq.write || rq.lba)) {
        finish(R_ERR);              /* not of (for) this disk */
        return;
    }
    if (d->media == M_BAD) {
        finish(R_ERR);
        return;
    }
    u32 now = vtd_ms();
    if (now - d->motor_at < SPIN_UP) {
        wait_until(d->motor_at + SPIN_UP);
        return;
    }
    if (d->cyl < 0) {
        recalibrate();
        return;
    }
    if (d->media != M_IN) {         /* a new disk: its rate, then its boot sector */
        if (d->cyl) {
            seek(0);
            return;
        }
        if (rq.rate_i >= 6) {
            if (rq.step == 3) {
                no_disk(d);
                return;
            }
            d->media = M_BAD;
            d->sectors = 0;
            finish(R_ERR);
            return;
        }
        if (!rq.chosen) {
            set_rate(d, rates[d->type][rq.rate_i % 3]);
            u8 c[2] = { 0x4A, rq.dr };
            begin_wait(P_ID);
            cmd(c, 2);
            return;
        }
        d->spt = 8;
        d->step2 = 0;
        transfer(d, P_BOOT, 0, 0, 0, 1, 0);
        return;
    }
    if (rq.done >= rq.n) {
        finish(R_OK);
        return;
    }
    u32 at = rq.lba + rq.done, s = at % d->spt, t = at / d->spt, head = t % d->heads, cyl = t / d->heads;
    if (at + (rq.n - rq.done) > d->sectors) {
        finish(R_ERR);
        return;
    }
    if (d->cyl != (int)(cyl << d->step2)) {
        seek(cyl << d->step2);
        return;
    }
    rq.k = rq.n - rq.done < d->spt - s ? rq.n - rq.done : d->spt - s;
    if (rq.write)
        memcpy(dbuf, rq.buf + rq.done * 512, rq.k * 512);
    transfer(d, P_XFER, cyl, head, s, rq.k, rq.write);
}

/* the command did not work: again, with more effort each time */
static void fail_step(void)
{
    struct fdrv *d = &fd[rq.dr];
    d->errors++;
    if (++rq.tries >= TRIES) {
        kprintf("fdc: %s error on drive %u at sector %u\n", rq.write ? "write" : "read", rq.dr, rq.lba + rq.done);
        finish(R_ERR);
        return;
    }
    if (rq.tries == 4)
        need_reset = 1;
    if (!(rq.tries & 1))
        d->cyl = -1;
    go_on();
}

/* the controller raised its interrupt: the command that went is done */
static void step(void)
{
    struct fdrv *d = &fd[rq.dr];
    u8 r[7], pcn;
    int st;
    switch (rq.phase) {
    case P_RESET:
        for (u32 i = 0; i < 4; i++)
            sense(&pcn);
        silent = 0;
        set_rate(d, d->rate);
        go_on();
        return;
    case P_RECAL: case P_SEEK:
        if ((st = sense(&pcn)) < 0 || (st & 3) != rq.dr)
            return;                 /* not of this */
        if ((st & 0xF8) != 0x20) {
            d->cyl = -1;
            fail_step();
            return;
        }
        d->cyl = pcn;
        wait_until(vtd_ms() + SETTLE);
        return;
    case P_ID: case P_BOOT: case P_XFER:
        break;
    default:
        sense(&pcn);
        return;
    }
    if (results(r, 7) < 7) {
        need_reset = 1;
        fail_step();
        return;
    }
    int good = !(r[0] & 0xC0);
    if (rq.phase == P_ID) {
        if (good) {
            rq.chosen = 1;
            if (rq.step == 3) {     /* it reads, and the line says there is no disk: it has none */
                kprintf("fdc: drive %u has no change line\n", rq.dr);
                d->line = 0;
                rq.step = 0;
            }
        } else
            rq.rate_i++;
        go_on();
    } else if (rq.phase == P_BOOT) {
        if (!good) {
            rq.chosen = 0;
            rq.rate_i++;
            go_on();
            return;
        }
        geometry(d, dbuf);
        u8 c[2] = { 0x04, rq.dr };
        d->wp = !cmd(c, 2) && results(r, 1) && r[0] & 0x40;
        d->media = M_IN;
        kprintf("fdc: drive %u: %u tracks, %u heads, %u sectors%s\n", rq.dr, d->cyls, d->heads, d->spt,
                d->wp ? ", write protected" : "");
        go_on();
    } else if (!good) {
        if (rq.write && r[1] & 2) {
            d->wp = 1;
            finish(R_ERR);
        } else
            fail_step();
    } else {
        if (!rq.write)
            memcpy(rq.buf + rq.done * 512, dbuf, rq.k * 512);
        rq.done += rq.k;
        rq.tries = 0;
        go_on();
    }
}

/* The clock's part: a wait is over, or the controller did not answer */
static void by_clock(void)
{
    u32 now = vtd_ms();
    if (rq.result != R_GOING)
        return;
    if (rq.phase == P_WAIT) {
        if ((s32)(now - rq.due) >= 0)
            go_on();
        return;
    }
    u32 most = rq.phase == P_RESET ? 300 : rq.phase == P_ID ? 1200 : 3000;
    if (now - rq.since <= most)
        return;
    if (rq.phase == P_ID)           /* no index hole passes by: no disk turns */
        rq.rate_i = 6;
    need_reset = 1;
    if (rq.phase == P_RESET && ++silent == 3)
        kprintf("fdc: the controller does not answer\n");
    fail_step();
}

/* The end of a request nobody waited for; called where the cache may be
 * touched. A read's end is told at once (tell). */
static void reap(void)
{
    if (rq.async && rq.write && !rq.reported && rq.result != R_GOING) {
        rq.reported = 1;
        bc_fd_done(rq.result);
        kio_wake();
    }
}

static void tell(void)
{
    if (rq.async && !rq.write && !rq.reported && rq.result != R_GOING) {
        rq.reported = 1;
        kio_fd_ended(rq.result);
    }
}

/* ------------------------------------------------- whose controller it is */

/* The line without the kernel: a VM's (the BIOS's INT 0Eh). Its mask bit
 * is as the BIOS left it (vpicd.c). */
static void take_irq(int on)
{
    if (have_irq != on) {
        have_irq = (u8)on;
        vpicd_kernel_borrow(FD_IRQ, on);
    }
}

/* 1: the controller is the kernel's now */
static int ours(void)
{
    if (owner == O_KERNEL) {
        take_irq(1);
        return 1;
    }
    if (owner == O_BIOS ? owner_vm && vm_alive(owner_vm) : vtd_ms() - ports_at < PORTS_MS) {
        wanted = 1;
        return 0;
    }
    fdc_back(1);
    take_irq(1);
    return 1;
}

static void quiesce(void);

/* The controller goes to the BIOS (or a program) of the running VM: the
 * motors are off then, and the BIOS starts and finds the tracks anew. */
static void give(u8 to)
{
    quiesce();
    rq.dr = 0;
    for (u32 i = 0; i < FDD_MAX; i++)
        fd[i].motor = 0;
    outb(DOR, 0x0C);
    take_irq(0);
    if (to == O_BIOS) {
        poke8(0x43E, (u8)(peek8(0x43E) & ~0x83u));  /* recalibrate, no interrupt yet */
        poke8(0x43F, (u8)(peek8(0x43F) & 0xF0));    /* no motor on */
    }
    owner = to;
    owner_vm = vm_cur;
}

/* it is the kernel's again; touched: a disk may have been changed or
 * written to meanwhile */
void fdc_back(int touched)
{
    owner = O_KERNEL;
    owner_vm = NULL;
    need_reset = 1;
    for (u32 i = 0; i < FDD_MAX; i++) {
        fd[i].cyl = -1;
        fd[i].motor = 0;
        if (touched && fd[i].type) {
            fd[i].changed = 1;
            fd[i].media = M_UNKNOWN;
        }
    }
    if (wanted) {
        wanted = 0;
        kio_wake();
    }
}

/* INT 13h for drive u: the BIOS may program the controller until fdc_back.
 * 1: another disk is in than the BIOS knows of */
int fdc_lend(u32 u)
{
    give(O_BIOS);
    int news = fd[u].bios_new;
    fd[u].bios_new = 0;
    if (news)
        poke8(0x490 + u, (u8)(peek8(0x490 + u) & ~0x10u));  /* the disk's rate is not known */
    return news;
}

int fdc_lent(void) { return owner != O_KERNEL; }

/* A program at the ports. The BIOS's timer interrupt turns the motors off
 * a while after its last call: that is no use of the controller. */
static void ports_used(void)
{
    if (owner == O_KERNEL) {
        kfs_fd_leave();
        give(O_PORTS);
        kprintf("fdc: a program uses the controller itself\n");
    }
    ports_at = vtd_ms_seen();
}

static u32 port_in(u16 port, int size)
{
    (void)size;
    if (owner != O_BIOS && port != 0x3F0 && port != 0x3F1)
        ports_used();
    return inb(port);
}

static void port_out(u16 port, u32 v, int size)
{
    (void)size;
    if (owner != O_BIOS) {
        if (port == DOR && owner == O_KERNEL && (v & 0xF4) == 0x04)
            return;
        ports_used();
    }
    outb(port, (u8)v);
}

/* ---------------------------------------------------------- the requests */

static void begin(u32 i, u32 lba, u32 n, void *buf, int write, int async)
{
    memset(&rq, 0, sizeof rq);
    rq.dr = (u8)i;
    rq.lba = lba;
    rq.n = n;
    rq.buf = buf;
    rq.write = (u8)write;
    rq.async = (u8)async;
    rq.result = R_GOING;
    go_on();
}

int fdc_idle(void) { return rq.result != R_GOING; }

/* the interrupt has come but cannot be delivered here (inside IRQ 0's
 * handler, say): the 8259 has the request */
static int pending(void)
{
    outb(0x20, 0x0A);
    return inb(0x20) >> FD_IRQ & 1;
}

static int open_line(void)
{
    outb(0x20, 0x0B);
    u8 isr = inb(0x20);
    outb(0x20, 0x0A);
    return !(isr & 0x7F) && !(inb(0x21) >> FD_IRQ & 1);
}

/* until the request ends, with interrupts on where they can come */
static void wait_req(void)
{
    u32 fl = irq_off();
    int by_irq = open_line();
    ata_waiting++;
    while (rq.result == R_GOING) {
        if (by_irq)
            __asm__ volatile("sti; hlt; cli" ::: "memory");
        else if (rq.phase != P_WAIT && pending())
            step();
        else
            vtd_ms();               /* interrupts are off: the clock is read here instead */
        by_clock();
    }
    ata_waiting--;
    irq_restore(fl);
}

static void quiesce(void)
{
    if (rq.result == R_GOING)
        wait_req();
    tell();
    reap();
}
void fdc_quiesce(void) { quiesce(); }

int fdc_rw(u32 i, u32 lba, u32 n, void *buf, int write)
{
    u32 dev = DISK_FD0 + i;
    if (!n)
        return 0;
    if (write)
        kio_forget(dev, lba, n);
    else if (kio_take(dev, lba, n, buf))
        return 0;
    if (!write && bad_n && bad_dev == i && lba <= bad_lba && lba + n >= bad_lba + bad_n &&
        vtd_ms() - bad_at < 2000) {
        bad_n = 0;                  /* read a moment ago in the background, for this call: the same answer */
        return -1;
    }
    quiesce();
    if (!ours())
        return -1;
    begin(i, lba, n, buf, write, 0);
    wait_req();
    return rq.result ? -1 : 0;
}

/* 0: it goes, its end is told to kio.c or bcache.c; -1 not now */
int fdc_start(u32 i, u32 lba, u32 n, void *buf, int write)
{
    if (!fdc_idle())
        return -1;
    tell();
    reap();
    if (!ours())
        return -1;
    if (write)
        kio_forget(DISK_FD0 + i, lba, n);
    begin(i, lba, n, buf, write, 1);
    return 0;                       /* if it failed at once: told by the next tick */
}

int fdc_empty(u32 i) { return fd[i].media == M_NONE; }
u32 fdc_sectors(u32 i) { return fd[i].media == M_IN ? fd[i].sectors : 0; }
int fdc_protected(u32 i) { return fd[i].media == M_IN && fd[i].wp; }
int fdc_dead(void) { return silent >= 3; }

/* Is the disk of the last time still in? 0 yes, 1 it has to be looked at
 * (sector 0 read), 2 there is none */
int fdc_check(u32 i)
{
    struct fdrv *d = &fd[i];
    u32 now = vtd_ms();
    if (d->changed)
        return d->media == M_NONE && now - d->none_at < NONE_MS ? 2 : 1;
    if (now - d->seen < LOOK_MS || !fdc_idle() || owner != O_KERNEL)
        return 0;
    if (!d->line) {
        if (now - d->used < MOTOR_OFF)
            return 0;               /* still turning */
        d->changed = 1;
        d->media = M_UNKNOWN;
        return 1;
    }
    rq.dr = (u8)i;
    motor_on(d);
    d->used = now;
    for (u32 k = 0; k < 10; k++)
        inb(MSR);
    if (inb(DIR) & 0x80) {
        d->changed = d->bios_new = 1;
        d->media = M_UNKNOWN;
        return 1;
    }
    d->seen = now;
    return 0;
}

/* kfsvol.c has read sector 0 and knows which disk it is */
void fdc_accept(u32 i) { fd[i].changed = 0; }

/* ------------------------------------------------------------- interrupts */

/* IRQ 6 while the kernel has the controller (vpicd.c sends the EOI) */
int fdc_irq(u32 irq, int in_vm)
{
    if (irq != FD_IRQ || !have_irq)
        return 0;
    if (rq.result == R_GOING && rq.phase != P_WAIT)
        step();
    else {
        u8 pcn;
        sense(&pcn);
    }
    tell();
    if (in_vm && !vmm_nesting() && rq.result != R_GOING) {
        reap();
        if (!kio_fd_holds())
            bc_fd_pump();           /* the next part of the write-back */
    }
    return 1;
}

/* kfs_timer, and the kernel's own waits (kio.c). in_cache: the cache may
 * not be touched now */
void fdc_tick(int in_cache)
{
    if (!fdc_drives)
        return;
    by_clock();
    tell();
    if (!in_cache && rq.result != R_GOING) {
        reap();
        if (!ata_waiting && !kio_fd_holds())
            bc_fd_pump();
    }
    if (rq.result == R_GOING)
        return;
    if (wanted && owner == O_PORTS && vtd_ms() - ports_at >= PORTS_MS)
        fdc_back(1);
    if (owner != O_KERNEL)
        return;
    for (u32 i = 0; i < FDD_MAX; i++)
        if (fd[i].motor && vtd_ms_seen() - fd[i].used > MOTOR_OFF) {
            fd[i].motor = 0;
            outb(DOR, dor_now());
        }
}

/* vtd.c: when the clock is wanted next */
int fdc_due(u32 *due)
{
    if (rq.result != R_GOING || rq.phase != P_WAIT)
        return 0;
    *due = rq.due;
    return 1;
}

/* ------------------------------------------------------------------ start */

static INIT u8 cmos(u8 r)
{
    outb(0x70, (u8)(0x80 | r));
    u8 v = inb(0x71);
    outb(0x70, 0x0D);
    return v;
}

/* The drives of the CMOS that a controller at the usual place answers for.
 * They stay with the BIOS where that emulates one (a USB drive, the image
 * of a boot CD), when a VxD has the interrupt and by W98RW_FLOPPY=OFF. */
INIT void fdc_init(void)
{
    static const u16 ports[] = { 0x3F0, 0x3F1, 0x3F2, 0x3F3, 0x3F4, 0x3F5, 0x3F7 };
    u8 equip = peek8(0x410), t = cmos(0x10), msr = inb(MSR);
    if (!(equip & 1) || !t)
        return;
    if (setting_is_off(vmm_getenv("W98RW_FLOPPY"))) {
        kprintf("fdc: the diskette drives stay with the BIOS (W98RW_FLOPPY)\n");
        return;
    }
    if (boot.fd_image || msr == 0xFF || !(msr & 0x80) || vpicd_line_busy(FD_IRQ) || v86_port_hooked(DOR)) {
        kprintf("fdc: the diskette drives stay with the BIOS%s\n", boot.fd_image ? ": it has the image of a boot CD" : "");
        return;
    }
    if (!(buf_phys = frame_alloc_aligned(BUF_PAGES, 16, 0, 0x1000000)))
        return;
    dbuf = (u8 *)P2V(buf_phys);
    for (u32 i = 0; i < FDD_MAX; i++) {
        struct fdrv *d = &fd[i];
        u8 k = i ? t & 15 : t >> 4;
        if (!k || k > 6 || (i && !(equip >> 6 & 3)))
            continue;
        d->type = k;
        d->line = k != 1;
        d->changed = 1;
        d->cyl = -1;
        d->rate = rates[k][0];
        fdc_drives |= 1u << i;
    }
    if (!fdc_drives) {
        frame_free_contig(buf_phys, BUF_PAGES);
        return;
    }
    for (u32 i = 0; i < sizeof ports / sizeof *ports; i++)
        v86_port_hook(ports[i], port_in, port_out);
    ata_lines |= 1u << FD_IRQ;      /* cpu.c: who waits for the drive goes on at once; pccard.c: taken */
    kprintf("fdc: diskette drive%s (type %u, %u)\n", fdc_drives == 3 ? "s A: and B:" : fdc_drives == 1 ? " A:" : " B:",
            fd[0].type, fd[1].type);
}
