/* SPDX-License-Identifier: GPL-2.0-or-later
 * Reads that do not stop the machine (docs/cleanroom/disk.md, "Waiting
 * for the disk without stopping the others").
 *
 * The kernel has one stack: a call that waits for the disk inside it
 * holds every thread and every VM until the drive answers. Instead, a
 * call that may be repeated (a file read or a search of a Win32 thread at
 * a point where KERNEL32 lets others run, a DOS machine's redirector
 * call, a page touched by a program's own code) first runs as a probe:
 * the same code over the cache, but a sector that is not there is noted,
 * not read (bcache.c). Nothing has changed then, so the call can be given
 * up: the noted run is read in the background into a slot here (by the
 * drive's interrupt, ata.c), the caller's registers are put back to the
 * call, and another thread or VM runs. When the read ends the caller
 * becomes ready again, makes the same call, and this time the probe finds
 * everything: the call runs as before, and where it reads from the disk
 * the sectors come from the slot (ata_rw, atapi_read). A call that misses
 * again and again (a fragmented file, a cache too small) is done the old
 * way after KIO_TRIES rounds. With no one else to run, the kernel waits
 * for the read with the CPU halted, as it always did.
 *
 * A slot holds what the disk had when it was read: a write to any of its
 * sectors drops it, and so do a volume lock (DOS takes the disk) and
 * KIO_KEEP_MS (our choice: the caller comes back long before). A slot's
 * memory is held only while the slot is in use (kio_timer). */
#include "kernel.h"
#include "kfs.h"
#include "dpmi.h"
#include "ifs.h"

#define KIO_SLOTS 2
#define FD_SLOT KIO_SLOTS           /* one more for the diskette drives, whose reads go beside a disk's */
#define KIO_SLOT_BYTES 65536        /* at most: a cache run (128 sectors), a DOS read, 31 CD blocks */
#define KIO_TRIES 6                 /* our choice */
#define KIO_KEEP_MS 500
#define KIO_SPIN_MS 2               /* as ata.c's SPIN_MS */
#define KIO_WAIT_MS 15000           /* past the drive's own time-out (ata.c WAIT_MS) */

enum { S_FREE, S_READING, S_READY };
static struct slot {
    u8 state, taken;                /* taken: somebody has had what it holds */
    u32 dev;                        /* ata[] number, or KIO_CD + the CD drive */
    u64 lba;                        /* 512-byte sectors; CD: 2048-byte blocks */
    u32 n, at;                      /* units held; vtd_ms when the read ended */
    u8 *buf;
    u32 size;                       /* of buf */
} slots[KIO_SLOTS + 1];

struct kio_ctx kio_ctx;
volatile u32 kio_gen;               /* background requests ended (wakes the waiters) */
static u32 wanted_at;               /* when a caller began to wait for its read */
static u8 wanted;
u8 kio_probing;
static u8 woke;                     /* a request ended since kio_irq_wake looked */
static u8 quick[3];                 /* a disk's / a CD's last four reads, the last four writes: bit set if it ended within KIO_SPIN_MS */
#define Q_WRITE 2
struct kio_run kio_missing;         /* what the probe found missing (n 0: nothing) */
static struct kio_run failed, fd_failed;    /* the last read into a slot that failed (n 0: none), of a disk, of a diskette */
/* A CD-ROM drive that gave a background read no answer at all (n times in
 * a row) was reset. It is asked again, in the background too: a call that
 * asks itself would hold everyone for another 10 s. After SILENT_TRIES the
 * reads of the next SILENT_MS fail without asking (our choice). */
static struct { u32 dev, n, at; } silent;
#define SILENT_TRIES 3
#define SILENT_MS 1000

static u32 unit(u32 dev) { return dev >= KIO_CD ? 2048 : 512; }
static u32 cap(u32 dev) { return dev >= KIO_CD ? 31 : KIO_SLOT_BYTES / 512; }   /* a CD command: 31 */

/* ------------------------------------------------------------ the slots */

static int expired(const struct slot *s)
{
    return s->state == S_READY && vtd_ms_seen() - s->at > KIO_KEEP_MS;
}

static struct slot *holding(u32 dev, u64 lba, u32 n)
{
    for (u32 i = 0; i <= KIO_SLOTS; i++) {
        struct slot *s = &slots[i];
        if (s->state != S_READY || s->dev != dev || lba < s->lba || lba + n > s->lba + s->n)
            continue;
        if (expired(s)) {
            s->state = S_FREE;
            continue;
        }
        return s;
    }
    return NULL;
}

int kio_has(u32 dev, u64 lba, u32 n) { return holding(dev, lba, n) != NULL; }

const u8 *kio_sector(u32 dev, u64 lba)
{
    struct slot *s = holding(dev, lba, 1);
    if (!s)
        return NULL;
    s->taken = 1;
    return s->buf + (u32)(lba - s->lba) * unit(dev);
}

/* n units at lba from a slot into buf: 1 if a slot had them all */
int kio_take(u32 dev, u64 lba, u32 n, void *buf)
{
    struct slot *s = holding(dev, lba, n);
    if (!s)
        return 0;
    s->taken = 1;
    memcpy(buf, s->buf + (u32)(lba - s->lba) * unit(dev), n * unit(dev));
    return 1;
}

/* sectors written (or about to be): what a slot has of them is old */
void kio_forget(u32 dev, u64 lba, u32 n)
{
    for (u32 i = 0; i <= KIO_SLOTS; i++) {
        struct slot *s = &slots[i];
        if (s->state == S_READY && s->dev == dev && lba < s->lba + s->n && s->lba < lba + n)
            s->state = S_FREE;
    }
}

void kio_drop_all(void)
{
    for (u32 i = 0; i <= KIO_SLOTS; i++)
        if (slots[i].state == S_READY)
            slots[i].state = S_FREE;
}

/* kfs.c, every tick: a slot's memory goes back to the heap once the slot
 * is no longer in use, so the kernel holds none while no one waits */
void kio_timer(void)
{
    for (u32 i = 0; i <= KIO_SLOTS; i++) {
        struct slot *s = &slots[i];
        if (expired(s))
            s->state = S_FREE;
        if (s->state == S_FREE && s->buf) {
            heap_free(s->buf);
            s->buf = NULL;
        }
    }
}

static struct slot *reading(void)
{
    for (u32 i = 0; i < KIO_SLOTS; i++)
        if (slots[i].state == S_READING)
            return &slots[i];
    return NULL;
}

/* something that callers wait for happened */
void kio_wake(void)
{
    if (++kio_gen == KIO_TURN)
        kio_gen = 0;
    woke = 1;
    sched_hint.alone = 0;           /* a thread waiting for it may run: KERNEL32 must not rest */
}

/* 1: a read of the CD-ROM drive fails without asking it */
int kio_silent(u32 dev)
{
    if (silent.n >= SILENT_TRIES && silent.dev == dev && vtd_ms_seen() - silent.at > SILENT_MS)
        silent.n = 0;
    return silent.n >= SILENT_TRIES && silent.dev == dev;
}

void kio_fd_ended(int result)
{
    struct slot *s = &slots[FD_SLOT];
    s->state = result ? S_FREE : S_READY;
    fd_failed.dev = s->dev;
    fd_failed.lba = s->lba;
    fd_failed.n = result ? s->n : 0;
    s->at = vtd_ms_seen();
    kio_wake();
}

/* ata.c: a background request ended (a read into a slot: result 0 ok) */
void kio_ended(int read, int result, u32 began)
{
    u32 q = Q_WRITE;
    if (read) {
        struct slot *s = reading();
        if (s) {
            s->state = result ? S_FREE : S_READY;
            if (s->dev >= KIO_CD) {
                silent.n = result != -2 ? 0 : silent.dev == s->dev ? silent.n + 1 : 1;
                silent.dev = s->dev;
                silent.at = vtd_ms_seen();
            }
            failed.dev = s->dev;
            failed.lba = s->lba;
            failed.n = result ? s->n : 0;
            s->at = vtd_ms_seen();
            q = s->dev >= KIO_CD;
        }
        wanted = 0;
    }
    quick[q] = (u8)((quick[q] << 1 | (vtd_ms_seen() - began <= KIO_SPIN_MS)) & 0xF);
    kio_wake();
}

/* the run noted by the probe goes to the disk: 0 started, -1 if it
 * cannot go in the background */
static int start(void)
{
    int floppy = disk_is_fd(kio_missing.dev);
    struct slot *s = floppy ? &slots[FD_SLOT] : NULL;
    for (u32 i = 0; i < KIO_SLOTS && !s; i++)
        if (slots[i].state == S_FREE || expired(&slots[i]))
            s = &slots[i];
    /* else a ready one that its reader has had, else the oldest: one that
     * is still waited for would have to be read again, and two threads that
     * bring in pages could take each other's for ever */
    if (!s) {
        s = slots;
        for (u32 i = 1; i < KIO_SLOTS; i++)
            if (slots[i].taken != s->taken ? slots[i].taken : (int)(slots[i].at - s->at) < 0)
                s = &slots[i];
    }
    u32 bytes = kio_missing.n * unit(kio_missing.dev);   /* as much as the run: memory is tight on small machines */
    if (s->buf && s->size < bytes) {
        heap_free(s->buf);
        s->buf = NULL;
    }
    if (!s->buf) {
        if (!(s->buf = heap_alloc(bytes, 0)))
            return -1;
        s->size = bytes;
    }
    s->state = S_READING;
    s->taken = 0;
    s->dev = kio_missing.dev;
    s->lba = kio_missing.lba;
    s->n = kio_missing.n;
    int k = floppy ? fdc_start(s->dev - DISK_FD0, (u32)s->lba, s->n, s->buf, 0) :
            kio_missing.dev >= KIO_CD ? atapi_read_async(kio_missing.dev - KIO_CD, (u32)kio_missing.lba, kio_missing.n, s->buf)
                               : ata_read_async(kio_missing.dev, kio_missing.lba, kio_missing.n, s->buf);
    if (k) {
        s->state = S_FREE;
        return -1;
    }
    return 0;
}

/* ata.c: may the background write-back go on from the interrupt that
 * ended a run? Not while a caller waits to start its read (for at most
 * 100 ms, our choice: kfs_timer starts it again anyway) */
int kio_holds_writes(void)
{
    return wanted && vtd_ms_seen() - wanted_at < 100;
}

/* the same for the diskettes' next write (fdc.c) */
static u8 fd_waits;
static u32 fd_waits_at;
int kio_fd_holds(void) { return fd_waits && vtd_ms_seen() - fd_waits_at < 100; }

/* ------------------------------------------------------------ the probe */

/* bcache.c, isofs.c: during a probe, n units from lba are not there */
void kio_miss(u32 dev, u64 lba, u32 n)
{
    if (!kio_probing || kio_missing.n || !n)
        return;
    if (n > cap(dev))
        n = cap(dev);
    kio_missing.dev = dev;
    kio_missing.lba = lba;
    kio_missing.n = n;
}

void kio_probe_begin(void)
{
    kio_missing.n = 0;
    kio_probing = 1;
}

/* the caller is given up: back to its call, and someone else runs */
static int give_up(struct regs *r, u32 gen)
{
    static u8 told;                 /* the log says once of each kind (tests look for it) */
    struct kio_ctx c = kio_ctx;
    u32 kind;
    if (c.kind == KIO_THREAD && dpmi_io_block(r, gen, c.rewind, c.eax))
        kind = c.r ? 0 : 1;
    else if (vm_io_block(r, gen, c.rewind, c.eax, c.kind == KIO_THREAD))
        kind = 2;
    else
        return 0;
    if (!(told >> kind & 1)) {
        told |= (u8)(1u << kind);
        static const char *const what[3] = { "a page of a program", "a file call of a thread", "a VM" };
        kprintf("kio: %s waits for the disk, the others run\n", what[kind]);
    }
    return 1;
}

/* Until a background request ends (kio_gen is no longer gen): KIO_AGAIN,
 * KIO_SWITCHED (the caller was given up: r is someone else now) or KIO_GO
 * (the drive is silent). */
static int wait_end(struct regs *r, u32 gen)
{
    u32 t0 = vtd_ms();
    int spun = 0;
    for (;;) {
        if (kio_gen != gen)
            return KIO_AGAIN;
        if (give_up(r, gen))
            return KIO_SWITCHED;
        if (vtd_ms() - t0 > KIO_WAIT_MS)
            return KIO_GO;          /* the drive is gone: the call finds out */
        /* nobody else can run: as ata.c waits, a moment with the CPU on
         * first (under -icount a HLT jumps to the next timer tick), then
         * the CPU rests until an interrupt (the drive's, a timer that
         * wakes a thread, a key) */
        if (!spun) {
            spun = 1;
            if (!ata_idle() && ata_spin(KIO_SPIN_MS) && kio_gen != gen)
                return KIO_AGAIN;
            continue;
        }
        if (vtd_ms() - t0 > ATA_REST_MS && !ata_idle()) {
            ata_spin(KIO_SPIN_MS);  /* long: no HLT any more (kfs.h) */
            ata_watch();
            continue;
        }
        ata_waiting++;
        __asm__ volatile("sti; hlt; cli" ::: "memory");
        ata_waiting--;
        ata_watch();                /* a lost interrupt, a card that was pulled out */
    }
}

int kio_off(void)                   /* W98RW_DISKWAIT=OFF: as before (read once) */
{
    static u8 off = 2;
    if (off == 2) {
        off = setting_is_off(vmm_getenv("W98RW_DISKWAIT"));
        if (off)
            kprintf("kio: off (W98RW_DISKWAIT)\n");
    }
    return off;
}

/* A commit waits for the write-back (kfsw32.c), which goes on by itself: as
 * wait_end. spin: a drive that is quick at writing may be waited for with
 * the CPU on (the caller limits how long in all). */
int kio_wait_write(struct regs *r, int spin)
{
    if (kio_off() || !kio_ctx.kind)
        return KIO_GO;
    u32 gen = kio_gen;
    if (ata_idle())
        return KIO_AGAIN;           /* it ended already */
    if (spin && quick[Q_WRITE] == 0xF && ata_spin(KIO_SPIN_MS) && kio_gen != gen)
        return KIO_AGAIN;
    return wait_end(r, gen);
}

/* The same for a diskette's write (bc_fd_pump) */
int kio_wait_fd(struct regs *r)
{
    return kio_off() || !kio_ctx.kind ? KIO_GO : wait_end(r, kio_gen);
}

/* The caller did a part of its work and what is left is in its state: if
 * somebody else can run, they do (1), and the call is made again at the
 * caller's next turn. */
int kio_turn(struct regs *r)
{
    return !kio_off() && kio_ctx.kind && give_up(r, KIO_TURN);
}

/* What the probe found missing is read in the background: 1, a request goes
 * whose end (kio_gen) is worth a wait and then another probe; 0: the call
 * has to read it itself */
int kio_fetch(void)
{
    kio_probing = 0;
    if (!kio_missing.n || kio_off())
        return 0;
    if (disk_is_fd(kio_missing.dev)) {
        if (fd_failed.n && fd_failed.dev == kio_missing.dev && fd_failed.lba == kio_missing.lba) {
            fd_failed.n = 0;
            return 0;
        }
        /* else a write or another read goes, or the BIOS has the
         * controller: its end is waited for */
        fd_waits = slots[FD_SLOT].state != S_READING && !fdc_idle();
        fd_waits_at = vtd_ms_seen();
        if (slots[FD_SLOT].state != S_READING && !fd_waits && start())
            return fdc_lent();
        return 1;
    }
    if (kio_missing.dev < KIO_CD ? kio_missing.dev >= ata_count : kio_missing.dev - KIO_CD >= atapi_count)
        return 0;                   /* a USB disk: read as before */
    if (failed.n && failed.dev == kio_missing.dev && failed.lba == kio_missing.lba) {
        failed.n = 0;               /* once is enough: the call finds the error out itself, */
        if (!silent.n || silent.n >= SILENT_TRIES || silent.dev != kio_missing.dev)
            return 0;               /* else it would be given up for this read for ever */
    }
    if (kio_silent(kio_missing.dev))
        return 0;
    if (!reading()) {
        if (ata_idle() && start())
            return 0;               /* no interrupt on its channel: read as before */
        /* else a background write (or another wait's read) goes: its end
         * is waited for, then the probe runs again */
    }
    wanted = 1;
    wanted_at = vtd_ms_seen();
    return 1;
}

/* A drive that answered its last four reads at once (a CF card, an
 * emulator) is waited for a moment with the CPU on, as ata.c waits:
 * handing the CPU over and back would cost more than the read, and an
 * idle VM's HLT would wait for the next timer tick. A drive that took
 * longer even once lately (a seek, a disk that answers in bursts) is
 * not. 1: what kio_fetch waits for ended. */
int kio_fetched(u32 gen)
{
    if (disk_is_fd(kio_missing.dev))
        return kio_gen != gen;
    return kio_gen != gen || (quick[kio_missing.dev >= KIO_CD] == 0xF && ata_spin(KIO_SPIN_MS) && kio_gen != gen);
}

/* After the probe: KIO_GO (do the call), KIO_AGAIN (probe once more: the
 * read is in) or KIO_SWITCHED (r is someone else now). */
int kio_probe_end(struct regs *r, u32 tries)
{
    kio_probing = 0;
    if (!kio_missing.n || !kio_ctx.kind || tries >= KIO_TRIES)
        return KIO_GO;
    u32 gen = kio_gen;
    if (!kio_fetch())
        return KIO_GO;
    return kio_fetched(gen) ? KIO_AGAIN : wait_end(r, gen);
}

/* fsdcall.c: the caller of r waits until something ends after gen, and
 * others run (KIO_SWITCHED). With nobody else the CPU rests once:
 * KIO_AGAIN, and the driver looks for itself whether it can go on. */
int kio_wait(struct regs *r, u32 gen, u32 why)
{
    if (why == FSD_TURN)
        return kio_turn(r) ? KIO_SWITCHED : KIO_AGAIN;
    if (why == FSD_DISK)
        return wait_end(r, gen) == KIO_SWITCHED ? KIO_SWITCHED : KIO_AGAIN;
    if (kio_gen != gen)
        return KIO_AGAIN;
    if (give_up(r, gen))
        return KIO_SWITCHED;
    vm_tick_waits();
    __asm__ volatile("sti; hlt; cli" ::: "memory");
    return KIO_AGAIN;
}

int kio_give(struct regs *r, u32 gen) { return !kio_off() && kio_ctx.kind && give_up(r, gen); }

/* cpu.c: the drive's interrupt, or the timer's after it, came while a
 * program or VM ran. A thread or VM whose request just ended gets the CPU
 * at once if the running one may be switched out there (as Windows lifts a
 * thread whose I/O completed): else a program that reads in small pieces
 * would wait a whole time slice for each one. */
void kio_irq_wake(struct regs *r)
{
    if (!woke)
        return;
    int k = dpmi_io_wake(r);
    woke = k < 0;                   /* not here: tried again at the next tick */
    if (k <= 0)
        vm_io_wake(r);
}
