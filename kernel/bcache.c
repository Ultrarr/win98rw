/* SPDX-License-Identifier: GPL-2.0-or-later
 * The disk cache (docs/cleanroom/disk.md, "The cache"): 512-byte sectors of
 * the ATA disks, shared by everything that reaches a disk through the
 * kernel: the FAT driver for Win32 and DOS programs, and INT 13h.
 *
 * Memory comes on demand, a page (8 sectors) at a time, up to a limit set
 * by the size of the machine; the least recently used sector that nobody
 * holds makes room after that. Writes stay in memory and go to the disk
 * together, sorted and merged into runs: about a second after the first
 * change (kfs_timer), when a program asks (commit, close of a written
 * file is not one: as in Windows 98, writing is lazy), and when the cache
 * needs room. A miss reads the sectors after it too when the caller says
 * they are useful (the rest of a cluster, of a directory, of a file).
 *
 * While much is being written the cache grows into free memory, so that a
 * program need not wait for the disk ("borrowed memory" below). */
#include "kernel.h"
#include "kfs.h"

#define HASH 2048
#define RUN 128                     /* sectors per disk request through the bounce buffer ... */
#define RUN_SMALL 32                /* ... and on a machine with little memory: 96 KiB less for the two */
static u32 run_max = RUN;

static struct bcb *bcbs;            /* the entries, index + 1 in the links */
static u32 nbcb, maxbcb, *pages;    /* maxbcb: without the borrowed ones, which come after it */
static u32 xmax;                    /* at most so many borrowed entries */
static u32 hash[HASH];
static u32 lru_head, lru_tail;      /* head: most recently used */
static u32 ndirty, dirty_since;     /* without the diskettes', which have a write-back of their own */
static u32 fdirty[FDD_MAX];
static u32 fflight_n;               /* the same of the diskettes' current write */
static u32 *flight;                 /* the held entries of the current ATA write */
static u32 flight_n;
#define PER_PAGE (4096 / sizeof(struct bcb))
#define X_SHARE 4                   /* our choice: borrow at most a quarter of the memory ... */
#define X_FRAMES 2048u              /* ... and at most 8 MiB, */
#define X_LEAVE_SHARE 8             /* ... leaving an eighth of it free ... */
#define X_LEAVE 512u                /* ... and at least 2 MiB */
#define X_WORTH 512u                /* sectors, 256 KiB: for less a big write goes past the cache */
#define X_SMALL (X_WORTH / 8)       /* so much, in pages, may be borrowed with less to spare while others run ... */
#define X_SMALL_LEAVE 64u           /* ... leaving 256 KiB: enough to write in the background */
static u8 bounce[RUN * 512] LAZY(bounce);   /* reads */
static u8 wbuf[RUN * 512] LAZY(wbuf);     /* bc_flush (it can run inside a read) */
u32 bc_hits, bc_misses, bc_kb;
#ifdef KFS_WAIT_TRACE
u32 bc_forced;
#endif
u32 bc_direct;                      /* sectors written past the cache */

static u32 hkey(u32 dev, u32 lba) { return (lba ^ (lba >> 10) ^ (dev << 7)) & (HASH - 1); }
static struct bcb *B(u32 i) { return &bcbs[i - 1]; }
static u32 I(const struct bcb *b) { return (u32)(b - bcbs) + 1; }

INIT void bc_init(void)
{
    /* 1/32 of the memory, between 128 KiB and 2 MiB: 640 KiB on the 20 MB
     * Libretto, 1 MiB at 32 MB, 2 MiB from 64 MB */
    u32 kb = mm_total_frames() * 4 / 32 & ~3u;
    if (kb < 128) kb = 128;
    if (kb > 2048) kb = 2048;
    maxbcb = kb * 2;
    if (mm_total_frames() < 12 * 256)
        run_max = RUN_SMALL;
    xmax = mm_total_frames() / X_SHARE;
    if (xmax > X_FRAMES)
        xmax = X_FRAMES;
    xmax *= 8;
    /* the entries follow each other in linear memory; those of borrowed
     * pages get frames when they are needed */
    u32 n = (maxbcb + PER_PAGE - 1) / PER_PAGE, all = (maxbcb + xmax + PER_PAGE - 1) / PER_PAGE;
    bcbs = (struct bcb *)mm_reserve(all);
    pages = heap_alloc(maxbcb / 8 * sizeof *pages, 1);
    for (u32 i = 0; bcbs && i < n; i++)
        if (!mm_page_in((uptr)bcbs + i * 4096))
            bcbs = NULL;
    if (!bcbs || !pages)
        maxbcb = xmax = 0;
    bc_kb = kb;
}

/* A borrowed entry. It is never in the LRU list: it is dirty, on its way
 * to the disk, or in the list of clean ones (xfree). */
static inline __attribute__((always_inline)) int is_x(const struct bcb *b) { return b >= bcbs + maxbcb; }

static inline __attribute__((always_inline)) void lru_unlink(struct bcb *b)
{
    if (b->prev) B(b->prev)->next = b->next; else lru_head = b->next;
    if (b->next) B(b->next)->prev = b->prev; else lru_tail = b->prev;
    b->prev = b->next = 0;
}

static inline __attribute__((always_inline)) void lru_front(struct bcb *b)
{
    b->prev = 0;
    b->next = lru_head;
    if (lru_head) B(lru_head)->prev = I(b); else lru_tail = I(b);
    lru_head = I(b);
}

/* to the end of the list: taken first */
static void lru_back(struct bcb *b)
{
    lru_unlink(b);
    b->prev = lru_tail;
    b->next = 0;
    if (lru_tail) B(lru_tail)->next = I(b); else lru_head = I(b);
    lru_tail = I(b);
}

/* b becomes the most recently used */
static inline __attribute__((always_inline)) void touch(struct bcb *b)
{
    if (lru_head != I(b) && !is_x(b)) {
        lru_unlink(b);
        lru_front(b);
    }
}

static void drop_listed(void);

/* the two entries found last: the FAT (two copies) and directories ask for
 * the same sectors many times in a row; they were made the most recently
 * used when they were found, which is near enough for the LRU list */
static struct bcb *last[2];
static u32 last_n;

static void hash_del(struct bcb *b)
{
    u32 *p = &hash[hkey(b->dev, b->lba)];
    while (*p && *p != I(b))
        p = &B(*p)->hnext;
    if (*p)
        *p = b->hnext;
    b->hnext = 0;
}

/* b is no sector's any more */
static void vacate(struct bcb *b)
{
    hash_del(b);
    b->lba = ~0u;
}

static inline __attribute__((always_inline)) struct bcb *find_hot(u32 dev, u32 lba)
{
    for (u32 k = 0; k < 2; k++)
        if (last[k] && last[k]->lba == lba && last[k]->dev == dev)
            return last[k];         /* an entry taken for another sector has another lba */
    return NULL;
}

/* find for a file's data: one sector after the other, never the same twice */
static inline __attribute__((always_inline)) struct bcb *look(u32 dev, u32 lba)
{
    for (u32 i = hash[hkey(dev, lba)]; i; ) {
        struct bcb *b = B(i);
        if (b->lba == lba && b->dev == dev)
            return b;
        i = b->hnext;
    }
    return NULL;
}

static inline __attribute__((always_inline)) void copy_sector(void *d, const void *s)
{
    u32 n = 128;
    __asm__ volatile("rep movsl" : "+D"(d), "+S"(s), "+c"(n) : : "memory");
}

static inline __attribute__((always_inline)) struct bcb *find(u32 dev, u32 lba)
{
    struct bcb *b = find_hot(dev, lba);
    if (b)
        return b;
    if ((b = look(dev, lba)))
        last[last_n++ & 1] = b;
    return b;
}

/* ------------------------------------------- borrowed memory
 * A program that writes more than the cache holds waits for the disk. While
 * the machine has memory to spare, the changes go into pages borrowed from
 * it instead, as Windows 98's cache grows, and the background write-back
 * takes them to the disk while the program goes on. They hold changes only:
 * nothing is read into them, so they do not push out what the cache keeps.
 * A second after the last change is written the pages go back (bc_give_back); at
 * once when somebody needs memory (bc_reclaim, from mm.c). Everything
 * that counts free memory counts them as free (bc_borrowed).
 *
 * xfree: the clean ones nobody writes at the moment, oldest first. They
 * still have the contents of their sector until they are taken again. */
static u32 xfree_head, xfree_tail, x_since;

static void x_add(struct bcb *b)
{
    b->next = 0;
    b->prev = xfree_tail;
    if (xfree_tail) B(xfree_tail)->next = I(b); else xfree_head = I(b);
    xfree_tail = I(b);
    b->xfree = 1;
    x_since = vtd_ms_seen();
}

static void x_unlink(struct bcb *b)
{
    if (b->prev) B(b->prev)->next = b->next; else xfree_head = b->next;
    if (b->next) B(b->next)->prev = b->prev; else xfree_tail = b->prev;
    b->prev = b->next = 0;
    b->xfree = 0;
}

static u32 borrowed(void) { return nbcb > maxbcb ? nbcb - maxbcb : 0; }

/* The write that comes is a program's, and another thread computes: a
 * write past the cache would stop that one for every part, or it would
 * take a whole quantum after some (file.c). So it does not go there, with
 * memory to borrow or without (past). With nobody waiting, past the
 * cache is the quicker way. */
static u8 others;
void bc_others(int computes) { others = computes != 0; }

/* how many entries may be borrowed now, those that are included */
static u32 x_limit(void)
{
    u32 have = borrowed(), leave = mm_total_frames() / X_LEAVE_SHARE, free = mm_spare_frames();
    if (have >= xmax)
        return have;
    if (leave < X_LEAVE)
        leave = X_LEAVE;
    u32 spare = free > leave ? (free - leave) * 8 : 0;
    if (others && have + spare < X_SMALL * 8 && free > X_SMALL_LEAVE) {
        spare = (free - X_SMALL_LEAVE) * 8;
        if (spare > X_SMALL * 8 - have)
            spare = X_SMALL * 8 - have;
    }
    return spare < xmax - have ? have + spare : xmax;
}

/* Inside one of the calls at the end (busy): a page of a file touched then
 * (fmap.c) cannot be read through the cache, which is in the middle of
 * something. The kernel brings a program's buffers in before it gives
 * them to the cache (mm_user_ok, mm_user_hold), so this is a last guard. */
static u32 busy;
int bc_busy(void) { return busy != 0; }

/* one more page: 8 entries */
static int x_grow(void)
{
    if (nbcb < maxbcb || x_limit() < borrowed() + 8)
        return 0;
    if (!(nbcb % PER_PAGE) && !mm_page_in((uptr)&bcbs[nbcb]))
        return 0;
    u32 f = frame_alloc_raw();
    if (!f) {
        if (!(nbcb % PER_PAGE))
            mm_page_out((uptr)&bcbs[nbcb]);
        return 0;
    }
    for (u32 i = 0; i < 8; i++) {
        struct bcb *b = &bcbs[nbcb++];
        memset(b, 0, sizeof *b);
        b->data = (u8 *)P2V(f) + i * 512;
        b->lba = ~0u;
        x_add(b);
    }
    sched_hint.lent |= HINT_LENT;
    return 1;
}

/* an entry of borrowed memory for a change */
static struct bcb *x_take(void)
{
    do
        for (u32 i = xfree_head; i; i = B(i)->next)
            if (!B(i)->pin && !B(i)->hold) {
                struct bcb *b = B(i);
                x_unlink(b);
                vacate(b);
                return b;
            }
    while (x_grow());
    return NULL;
}

/* The clean pages at the end go back. An entry still in the write-back's
 * list is clean and so not looked at again; the list forgets it. */
static COLD void x_trim(u32 max)
{
    u32 had = nbcb;
    while (nbcb > maxbcb && max--) {
        u32 k = 0;
        while (k < 8 && B(nbcb - k)->xfree && !B(nbcb - k)->pin && !B(nbcb - k)->hold)
            k++;
        if (k < 8)
            break;
        u32 f = V2P(B(nbcb - 7)->data);
        for (k = 0; k < 8; k++) {
            x_unlink(B(nbcb - k));
            hash_del(B(nbcb - k));
        }
        nbcb -= 8;
        frame_free(f);
        if (!(nbcb % PER_PAGE))
            mm_page_out((uptr)&bcbs[nbcb]);
    }
    if (nbcb != had) {
        if (nbcb <= maxbcb)
            sched_hint.lent &= ~HINT_LENT;
        last[0] = last[1] = NULL;
        drop_listed();
    }
}

/* b->dirty of a sector that came in with a big transfer. Such a transfer
 * passes through the cache: once written its sectors are taken first, so
 * that it reuses its own entries and does not push out the tables of the
 * volume, which it would then have to read again and again. */
#define DIRTY_BIG 2

static void mark_dirty(struct bcb *b)
{
    if (!b->dirty) {
        b->dirty = 1;
        if (b->xfree)
            x_unlink(b);
        if (disk_is_fd(b->dev))
            fdirty[b->dev - DISK_FD0]++;
        else if (!ndirty++)
            dirty_since = vtd_ms();
    }
}

/* the disk has b's contents */
static void mark_clean(struct bcb *b)
{
    int big = b->dirty == DIRTY_BIG;
    b->dirty = 0;
    if (disk_is_fd(b->dev))
        fdirty[b->dev - DISK_FD0]--;
    else
        ndirty--;
    if (is_x(b))
        x_add(b);
    else if (big)
        lru_back(b);
}

/* a free entry, or the least recently used one nobody holds (written out
 * first if it is dirty). change: for a sector that is written, which goes
 * to borrowed memory once a quarter of the cache is changes, or at once if
 * it is part of a big transfer (2). */
static struct bcb *take(int change)
{
    struct bcb *x;
    if (change && nbcb >= maxbcb && (change > 1 || ndirty >= maxbcb / 4) && (x = x_take()))
        return x;
    if (nbcb < maxbcb) {
        if (!(nbcb & 7)) {
            u32 f = frame_alloc();
            if (f)
                pages[nbcb / 8] = f;
        }
        if (pages[nbcb / 8]) {
            struct bcb *b = &bcbs[nbcb];
            b->data = (u8 *)P2V(pages[nbcb / 8]) + (nbcb & 7) * 512;
            b->lba = ~0u;
            nbcb++;
            lru_front(b);
            return b;
        }
    }
    for (int pass = 0; pass < 2; pass++) {
        int can_write = 0;
        for (u32 i = lru_tail; i; i = B(i)->prev) {
            struct bcb *b = B(i);
            if (b->pin || b->hold)
                continue;
            if (b->dirty) {
                can_write = 1;
                continue;
            }
            vacate(b);
            lru_unlink(b);
            lru_front(b);
            return b;
        }
        if (pass)
            break;
        if (!can_write) {
            if (!flight_n && !fflight_n)
                break;
            ata_quiesce();          /* the disk may be the only holder */
            fdc_quiesce();
            continue;
        }
#ifdef KFS_WAIT_TRACE
        bc_forced++;
#endif
        if (ndirty)
            bc_flush(-1);           /* everything unpinned is dirty: write it out */
        else
            for (u32 i = 0; i < FDD_MAX; i++)
                if (fdirty[i])
                    bc_flush((int)(DISK_FD0 + i));
    }
    return NULL;
}

static struct bcb *install(u32 dev, u32 lba, int change)
{
    struct bcb *b = take(change);
    if (!b)
        return NULL;
    b->dev = dev;
    b->lba = lba;
    b->dirty = 0;
    b->pin = 0;
    b->hold = 0;
    u32 h = hkey(dev, lba);
    b->hnext = hash[h];
    hash[h] = I(b);
    return b;
}

/* Most direct writes run with no cache references outstanding.
 * Avoid looking up the whole range twice in that case. */
static u32 pins;

static void pin(struct bcb *b)
{
    b->pin++;
    pins++;
}

/* Sectors lba..lba+n-1 (all missing from the cache) are read into new
 * entries; the first one is returned pinned. */
static struct bcb *fill(u32 dev, u32 lba, u32 n)
{
    if (n > run_max)
        n = run_max;
    if (disk_rw(dev, lba, n, bounce, 0)) {
        if (!disk_is_fd(dev) || n == 1 || fdc_empty(dev - DISK_FD0) || disk_rw(dev, lba, 1, bounce, 0))
            return NULL;
        n = 1;                      /* a bad sector after the one that is wanted */
    }
    struct bcb *first = NULL;
    for (u32 i = 0; i < n; i++) {
        struct bcb *b = install(dev, lba + i, 0);
        if (!b)
            break;
        memcpy(b->data, bounce + i * 512, 512);
        if (!i) {
            first = b;
            pin(b);
        }
    }
    return first;
}

/* how many of the sectors from lba on (at most n, at most max) are not cached */
static u32 missing_run(u32 dev, u32 lba, u32 n, u32 max)
{
    u32 k = 0;
    while (k < n && k < max && !find(dev, lba + k))
        k++;
    return k;
}

/* A transfer this big (an eighth of the cache or more: 256 KiB at 2 MiB)
 * goes between the program's buffer and the disk directly: kept, it would
 * only push everything else out of the cache. A program's call comes in
 * parts (KERNEL32 asks for 32 KiB at a time, so that interrupts do not
 * wait long): hint is the size of the whole, and its parts of 8 KiB or
 * more count as big too. */
static u32 hint;
void bc_hint(u32 sectors) { hint = sectors; }
static int big(u32 n) { return n >= maxbcb / 8 || (n >= 16 && hint >= maxbcb / 8); }

/* A write this big goes past the cache, unless there is memory to borrow
 * for a good part of it: then the program does not wait for the disk. Nor
 * does it if another thread computes: with nothing to borrow it goes
 * through the cache proper, half of it at a time (bc_mark), and that thread
 * runs while the write-back works. */
static int past(u32 n) { return big(n) && !others && x_limit() < X_WORTH; }
int bc_past(u32 n) { return past(n); }

/* So many sectors may wait to be written: half of the cache and all that
 * can be borrowed. A program that writes more pays for the writing. */
u32 bc_mark(void) { return maxbcb / 2 + x_limit(); }

/* more than that, with n sectors on top? Most writes are below half of
 * the cache, and need not ask how much memory is free. */
int bc_over(u32 n) { return ndirty + n > maxbcb / 2 && ndirty + n > bc_mark(); }

static u8 pumping;                  /* a background run or flush leads to the next (bc_pump) */
static u32 drain_devs;              /* the disks written to since their last FLUSH CACHE */
static u32 direct_since;            /* when a direct write left drain_devs set */

/* Give a failed drive a second before trying it again in the
 * background. Other drives and explicit flushes need not wait. */
static u32 delayed, failed_at[DISK_NONE];
static u8 failures[DISK_NONE];    /* counted for bc_commit_step, bc_parts_step */

static void defer_write(u32 dev)
{
    if (dev < DISK_NONE) {
        failed_at[dev] = vtd_ms();
        delayed |= 1u << dev;
        failures[dev]++;
    }
}

static void defer_writes(u32 devs)
{
    for (u32 d = 0; devs; d++, devs >>= 1)
        if (devs & 1)
            defer_write(d);
}

static int resting(u32 dev)
{
    if (!(delayed & (1u << dev)))
        return 0;
    if (vtd_ms_seen() - failed_at[dev] < 1000)
        return 1;
    delayed &= ~(1u << dev);
    return 0;
}

static int ready(struct bcb *b)
{
    return b->dirty && !disk_is_fd(b->dev) && !resting(b->dev);
}

/* A FLUSH CACHE failed: the drive still owes it. A later one takes up
 * what the drive could not write (T13), so it is asked for again. */
static void flush_owed(u32 dev)
{
    drain_devs |= 1u << dev;
    direct_since = vtd_ms();
    defer_write(dev);
}

/* the drive's own cache onto the medium, if it was written to since the
 * last time: 0 or -1. The kernel's port (ios.c) comes here inside the cache. */
int bc_flush_drive(u32 dev)
{
    if (!(drain_devs & (1u << dev)))
        return 0;
    drain_devs &= ~(1u << dev);
    if (!disk_flush(dev))
        return 0;
    flush_owed(dev);
    return -1;
}

/* FLUSH CACHE for the disks written to since theirs: on a flush, and a
 * second after a direct write when nothing else is waiting (kfs_timer).
 * One bit per disk that failed; the timer (force 0) leaves such a disk
 * alone for a second, and the USB disks to bc_usb_idle. The volumes IOS
 * serves come first, as they lie on the other disks. */
static COLD u32 flush_drives(int force)
{
    u32 failed = 0;
    for (u32 d = DISK_NONE; d-- > 0 && drain_devs;)
        if ((drain_devs & (1u << d)) &&
            (force || (!resting(d) && (d < DISK_USB0 || d >= DISK_IOS0))) &&
            bc_flush_drive(d))
            failed |= 1u << d;
    return failed;
}

/* kfs_timer: the FLUSH CACHE of a USB disk that is not written to any more.
 * The kernel waits for it, so not after every run or every small file a
 * program copies. Soon where the disk can be pulled out (no hand is
 * faster), else after a second: the drive has little left to write then.
 * Both times are our choice. */
void bc_usb_idle(void)
{
    if (!(drain_devs & (((1u << USBD_MAX) - 1) << DISK_USB0)))
        return;
    busy++;
    for (u32 i = 0; i < USBD_MAX; i++)
        if ((drain_devs & (1u << (DISK_USB0 + i))) && !resting(DISK_USB0 + i) &&
            usbmsd_quiet(i) >= (usbmsd_removable(i) ? 100u : 1000u))
            bc_flush_drive(DISK_USB0 + i);
    busy--;
}

void bc_flush_failed(u32 dev)
{
    pumping = 0;
    flush_owed(dev);
}

void bc_wrote(u32 dev)
{
    if (!drain_devs)
        direct_since = vtd_ms();
    drain_devs |= 1u << dev;
}

void bc_idle(void)
{
    /* A write may have ended in a nested interrupt where ata.c could
     * not report it. The last run holds entries but may leave no dirty
     * sectors and no drive flush request until it is reported. */
    if (flight_n && ata_idle())
        ata_quiesce();
    if (drain_devs && !ndirty && vtd_ms() - direct_since >= 1000 && ata_idle() && !bc_pump()) {
        busy++;
        flush_drives(0);
        busy--;
    }
}

/* During a probe (kio.c) a miss reads nothing: the run the call would
 * read is noted and the caller sees a read error, unless a slot of kio.c
 * has the run already (read in the background for this call): then it is
 * taken into the cache as the call would, from the slot. */
static int probe_miss(u32 dev, u32 lba, u32 k)
{
    if (dev >= DISK_CD0)
        return cddisk_probe(dev, lba, k);
    if (kio_has(dev, lba, k))
        return 0;
    kio_miss(dev, lba, k);
    return -1;
}

static struct bcb *bc_get_(u32 dev, u32 lba, u32 ahead)
{
    struct bcb *b = find_hot(dev, lba);
    if (b) {
        bc_hits++;
        pin(b);
        return b;
    }
    b = find(dev, lba);
    if (b) {
        bc_hits++;
        touch(b);
        pin(b);
        return b;
    }
    bc_misses++;
    u64 size = disk_sectors(dev);
    if (lba + 1 + ahead > size)
        ahead = lba < size ? (u32)(size - lba - 1) : 0;
    if (ahead > maxbcb / 4)
        ahead = maxbcb / 4;
    u32 k = missing_run(dev, lba, 1 + ahead, run_max);
    if (kio_probing && (dev < DISK_IOS0 || dev >= DISK_FD0) && probe_miss(dev, lba, k))
        return NULL;
    return fill(dev, lba, k);
}

static struct bcb *bc_new_(u32 dev, u32 lba)
{
    struct bcb *b = find(dev, lba);
    if (b)
        touch(b);
    else if (!(b = install(dev, lba, !disk_is_fd(dev))))
        return NULL;
    pin(b);
    return b;
}

void bc_put(struct bcb *b)
{
    if (b && b->pin) {
        b->pin--;
        pins--;
    }
}

void bc_dirty(struct bcb *b)
{
    mark_dirty(b);
}

static void round_again(void);
/* b is borrowed: its sector moves into the cache proper */
static struct bcb *settle(struct bcb *b)
{
    if (b->pin)
        ata_quiesce();              /* on its way to the disk */
    struct bcb *n = install(b->dev, b->lba, 0);
    if (!n)
        return NULL;
    memcpy(n->data, b->data, 512);
    vacate(b);
    if (b->dirty) {
        mark_dirty(n);
        mark_clean(b);
        round_again();              /* it may have passed n's place already */
    }
    return n;
}

/* A sector that must be there later without a read that may fail then
 * (kfs.c: the directory entry of a file being written). Apart from pin:
 * a direct write goes to a file's clusters, never over such a sector, so
 * it need not look its range up for one. */
int bc_hold(u32 dev, u32 lba)
{
    busy++;
    struct bcb *b = bc_get(dev, lba, 0);
    if (b) {
        bc_put(b);
        if (is_x(b))
            b = settle(b);
    }
    if (b)
        b->hold++;
    busy--;
    return b ? 0 : -1;
}

void bc_unhold(u32 dev, u32 lba)
{
    struct bcb *b = find(dev, lba);
    if (b && b->hold)
        b->hold--;
}

/* k sectors that were read (at src, NULL: in a slot of kio.c) are kept:
 * 0 once there is no room */
static int keep_run(u32 dev, u32 lba, u32 k, const u8 *src)
{
    for (u32 i = 0; i < k; i++) {
        struct bcb *b = install(dev, lba + i, 0);
        if (!b)
            return 0;
        memcpy(b->data, src ? src + i * 512 : kio_sector(dev, lba + i), 512);
    }
    return 1;
}

static int bc_read_(u32 dev, u32 lba, u32 n, void *dst)
{
    u8 *d = dst;
    int room = 1;
    while (n) {
        struct bcb *b = n > 1 ? look(dev, lba) : find(dev, lba);
        if (b) {
            bc_hits++;
            if (d) {
                copy_sector(d, b->data);
                d += 512;
            }
            touch(b);
            lba++, n--;
            continue;
        }
        /* a run of misses: one disk request, straight into dst, and kept
         * unless the transfer is big */
        int keep = !big(n);
        u32 k = missing_run(dev, lba, n, keep ? run_max : 256);
        if (kio_probing && (dev < DISK_IOS0 || disk_is_fd(dev))) {
            if (probe_miss(dev, lba, k))
                return -1;
            /* in a slot: kept as the call would keep it; the call reads
             * it from there */
            if (room && keep)
                room = keep_run(dev, lba, k, NULL);
            if (d) {
                kio_take(dev, lba, k, d);   /* the call itself is the probe (KIO_TRY) */
                d += k * 512;
            }
            lba += k, n -= k;
            continue;
        }
        bc_misses += k;
        if (disk_rw(dev, lba, k, d, 0))
            return -1;
        if (room && keep)
            room = keep_run(dev, lba, k, d);
        d += k * 512, lba += k, n -= k;
    }
    return 0;
}

/* A direct transfer can fail after writing part of the range. Clean
 * copies then have to go. Keep the buffered path if one is held. */
static int range_held(u32 dev, u32 lba, u32 n)
{
    if (!pins)
        return 0;
    for (u32 i = 0; i < n; i++) {
        struct bcb *b = find(dev, lba + i);
        if (b && b->pin)
            return 1;
    }
    return 0;
}

static int bc_write_(u32 dev, u32 lba, u32 n, const void *src)
{
    const u8 *s = src;
    if (past(n) && maxbcb && !disk_is_fd(dev) && !range_held(dev, lba, n)) {
        bc_direct += n;
        bc_wrote(dev);
        if (disk_rw(dev, lba, n, (void *)s, 1)) {
            bc_forget(dev, lba, n); /* keep earlier writes still owed */
            return -1;
        }
        /* Only publish the new contents once the disk accepted them. */
        for (u32 i = 0; i < n; i++) {
            struct bcb *b = find(dev, lba + i);
            if (b) {
                memcpy(b->data, s + i * 512, 512);
                if (b->dirty)
                    mark_clean(b);
            }
        }
        return 0;
    }
    int room = 1, change = disk_is_fd(dev) ? 0 : big(n) ? 2 : 1;    /* no borrowed memory: a diskette is slow */
    for (; n; n--, lba++, s += 512) {
        struct bcb *b = look(dev, lba);
        if (b) {                    /* cached: new contents in place */
            touch(b);
            copy_sector(b->data, s);
            mark_dirty(b);
            continue;
        }
        if (!room || !(b = install(dev, lba, change))) {
            room = 0;               /* one failed reclaim per transfer */
            /* A direct single sector also leaves a drive flush due. */
            bc_wrote(dev);
            if (disk_rw(dev, lba, 1, (void *)s, 1))
                return -1;
            continue;
        }
        copy_sector(b->data, s);
        mark_dirty(b);
        if (change > 1)
            b->dirty = DIRTY_BIG;
    }
    return 0;
}

void bc_forget(u32 dev, u32 lba, u32 n)
{
    for (; n; n--, lba++) {
        struct bcb *b = find(dev, lba);
        if (b && !b->pin && !b->hold && !b->dirty) {
            vacate(b);
            if (!is_x(b))           /* else it is in xfree */
                lru_back(b);
        }
    }
}

/* a USB disk went (kfs_disk_gone): its sectors leave the cache, unwritten
 * changes too (there is nowhere to write them) */
COLD u32 bc_drop(u32 dev)
{
    u32 lost = 0;
    if (dev < ATA_MAX)
        ata_quiesce();
    if (disk_is_fd(dev))
        fdc_quiesce();
    delayed &= ~(1u << dev);
    drain_devs &= ~(1u << dev);
    for (u32 i = 1; i <= nbcb; i++) {
        struct bcb *b = B(i);
        if (b->dev != dev || b->lba == ~0u)
            continue;
        if (b->dirty) {
            mark_clean(b);
            lost++;
        }
        pins -= b->pin;
        b->pin = 0;
        b->hold = 0;
        vacate(b);
        if (!is_x(b))
            lru_back(b);
    }
    return lost;
}

/* Another disk is in the drive (kfskept.c). What the cache still owes the
 * old one is kept outside of it, and with it a few sectors that the disk
 * has too, from first on, by which it is known again. */
COLD struct bc_kept *bc_keep(u32 dev, u32 first, u32 *owed)
{
    struct bc_kept *list = NULL;
    u32 known = 0;
    *owed = 0;
    if (dev < ATA_MAX)
        ata_quiesce();
    if (disk_is_fd(dev))
        fdc_quiesce();
    for (u32 i = 1; i <= nbcb; i++) {
        struct bcb *b = B(i);
        if (b->dev != dev || b->lba == ~0u || (!b->dirty && (b->lba - first >= BC_KNOWN || known >= BC_KNOWN)))
            continue;
        busy++;                     /* not out of the cache */
        struct bc_kept *k = heap_alloc(sizeof *k, 0);
        busy--;
        if (!k) {
            bc_kept_free(list);
            *owed = 0;
            return NULL;
        }
        k->lba = b->lba;
        k->dirty = b->dirty != 0;
        memcpy(k->data, b->data, 512);
        k->next = list;
        list = k;
        *owed += k->dirty;
        known += !k->dirty;
    }
    return list;
}

COLD void bc_kept_free(struct bc_kept *k)
{
    while (k) {
        struct bc_kept *next = k->next;
        heap_free(k);
        k = next;
    }
}

/* The old disk is back: what it is owed is the cache's again. How many
 * sectors could not be written. */
COLD u32 bc_unkeep(u32 dev, struct bc_kept *k)
{
    u32 lost = 0;
    for (struct bc_kept *l = k; l; l = l->next) {
        struct bcb *b = l->dirty ? install(dev, l->lba, 0) : NULL;
        if (b) {
            memcpy(b->data, l->data, 512);
            mark_dirty(b);
        } else if (l->dirty && disk_rw(dev, l->lba, 1, l->data, 1))
            lost++;
    }
    bc_kept_free(k);
    return lost;
}

/* sectors of a disk that are not written yet */
u32 bc_owed(u32 dev)
{
    if (disk_is_fd(dev))
        return bc_fd_dirty(dev);
    u32 n = 0;
    for (u32 i = 1; i <= nbcb && ndirty; i++)
        n += B(i)->dirty && B(i)->dev == dev;
    return n;
}

/* ---------------------------------------------- the diskettes' write-back
 * A diskette takes a second for 30 KB. So its changes begin to go out as
 * soon as an operation is complete (rm_sync in kfs.c), a stretch of at most
 * a track at a time (fdc.c), and nobody waits but who closes a file, who
 * commits and who writes more than FD_SHARE allows; others run meanwhile.
 * A pass goes up the disk once, from the first data sector on, and then to
 * the tables: a file's data come before the entries that name them. While
 * a program still writes to a file the tables wait for up to a second. */
#define FD_RUN 36                   /* a track */
#define FD_SHARE 4                  /* our choice: a quarter of the cache at most */
#define FD_REST 5                   /* our choice: after so many failures in a row ... */
#define FD_REST_MS 10000            /* ... it is tried this often */
static u8 fbuf[FD_RUN * 512] LAZY(fbuf);
static u32 fflight[FD_RUN], fd_dev, fd_at, fd_row[FDD_MAX], fd_first[FDD_MAX], fd_pass;
static u8 fd_all;                   /* bit per drive: the tables may go too */

u32 bc_fd_dirty(u32 dev) { return fdirty[dev - DISK_FD0] + (fflight_n && fd_dev == dev ? fflight_n : 0); }
u32 bc_fd_failures(u32 dev) { return failures[dev]; }
u32 bc_fd_mark(void) { return maxbcb / FD_SHARE; }

void bc_fd_first(u32 dev, u32 lba) { fd_first[dev - DISK_FD0] = lba; }

void bc_fd_finish(u32 dev)
{
    if (bc_fd_dirty(dev)) {
        fd_all |= (u8)(1u << (dev - DISK_FD0));
        bc_fd_pump();
    }
}

int bc_fd_pump(void)
{
    if (fflight_n || !fdc_idle())
        return fflight_n != 0;
    u32 dev = fdirty[fd_dev == DISK_FD0 + 1] ? DISK_FD0 + (fd_dev == DISK_FD0 + 1) : DISK_FD0 + (fd_dev != DISK_FD0 + 1);
    if (!fdirty[dev - DISK_FD0]) {
        fd_all = 0;
        fd_at = 0;
        fd_dev = 0;
        return 0;
    }
    if (resting(dev) ||
        (fd_row[dev - DISK_FD0] >= FD_REST && vtd_ms_seen() - failed_at[dev] < FD_REST_MS))
        return 0;
    if (dev != fd_dev) {
        fd_at = fd_first[dev - DISK_FD0];
        fd_pass = vtd_ms();
    }
    fd_dev = dev;
    /* the first dirty sector from fd_at on, else the first of all */
    u32 on = ~0u, any = ~0u;
    for (u32 i = 1; i <= nbcb; i++) {
        struct bcb *b = B(i);
        if (!b->dirty || b->dev != dev || b->lba == ~0u)
            continue;
        if (b->lba < any)
            any = b->lba;
        if (b->lba >= fd_at && b->lba < on)
            on = b->lba;
    }
    if (on == ~0u) {                /* from the beginning again */
        if (!(fd_all >> (dev - DISK_FD0) & 1) && fdirty[dev - DISK_FD0] < bc_fd_mark() / 2 && vtd_ms() - fd_pass < 1000)
            return 0;
        fd_pass = vtd_ms();
    }
    u32 lba = on != ~0u ? on : any, n = 0;
    struct bcb *b;
    while (n < FD_RUN && (b = look(dev, lba + n)) && b->dirty) {
        memcpy(fbuf + n * 512, b->data, 512);
        pin(b);
        mark_clean(b);
        fflight[n++] = I(b);
    }
    fflight_n = n;
    fd_at = lba + n;
    if (!n || fdc_start(dev - DISK_FD0, lba, n, fbuf, 1)) {
        bc_fd_done(1);              /* the BIOS has the controller: that is no failure */
        fd_at = lba;                /* the data still go before the tables */
        return 0;
    }
    return 1;
}

/* 0 written, 1 not begun, else it failed */
void bc_fd_done(int result)
{
    for (u32 k = 0; k < fflight_n; k++) {
        struct bcb *b = B(fflight[k]);
        if (result)
            mark_dirty(b);
        bc_put(b);
    }
    if (result < 0) {
        defer_write(fd_dev);
        fd_row[fd_dev - DISK_FD0]++;
    } else if (!result)
        fd_row[fd_dev - DISK_FD0] = 0;
    fflight_n = 0;
}

u32 bc_dirty_count(void) { return ndirty; }
u32 bc_dirty_age(void) { return ndirty ? vtd_ms_seen() - dirty_since : 0; }

static int before(u32 a, u32 b)
{
    return B(a)->dev != B(b)->dev ? B(a)->dev < B(b)->dev : B(a)->lba < B(b)->lba;
}

/* the end of the stretch of x in disk order that begins at i; one that goes
 * down is turned round first */
static u32 stretch(u32 *x, u32 i, u32 n)
{
    u32 e = i + 1;
    if (e < n && before(x[e], x[i])) {
        while (++e < n && before(x[e], x[e - 1]))
            ;
        for (u32 l = i, r = e - 1; l < r; l++, r--) {
            u32 t = x[l]; x[l] = x[r]; x[r] = t;
        }
    }
    while (e < n && !before(x[e], x[e - 1]))
        e++;
    return e;
}

/* n entries into disk order, with room for as many in tmp. What a program
 * wrote lies in a few ordered stretches, which are merged two at a time: a
 * heapsort took 10 ms on a 486 for 256 KB, with the interrupts waiting. */
static void sort_list(u32 *x, u32 n, u32 *tmp)
{
    while (n > 1) {
        for (u32 i = 0, m, e; i < n; i = e) {
            m = stretch(x, i, n);
            if (m == n) {
                if (!i)
                    return;
                break;              /* nothing to merge it with in this round */
            }
            e = stretch(x, m, n);
            memcpy(tmp, x + i, (m - i) * sizeof *x);
            const u32 *l = tmp, *const le = tmp + (m - i);
            u32 *to = x + i;
            while (l < le && m < e)
                *to++ = before(x[m], *l) ? x[m++] : *l++;
            memcpy(to, l, (u32)(le - l) * sizeof *x);
        }
    }
}

/* Dirty entries in disk order (bc_flush, bc_drain): at most maxbcb at a
 * time, so that sorting them does not take long in an interrupt. A round
 * looks at every entry once, with as many lists as it takes. */
static u32 *list;
static u32 cap, drain_n, drain_i;   /* bc_drain's place in list */
static u32 scan;                    /* the round has looked at the entries up to here */
static u16 rounds;                  /* how many were begun that were not left half written */
static u32 flush_now;               /* disks whose FLUSH CACHE a commit waits for: before the next run */

static int grow_list(void)
{
    if (!cap) {
        busy++;                     /* what is borrowed cannot be written out for it */
        list = heap_alloc(2 * maxbcb * sizeof *list, 0);   /* the second half is for sort_list */
        busy--;
        cap = list ? maxbcb : 0;
    }
    return cap != 0;
}

/* entries that are gone leave the list (x_trim): they were clean */
static void drop_listed(void)
{
    u32 n = drain_i;
    for (u32 k = drain_i; k < drain_n; k++)
        if (list[k] <= nbcb)
            list[n++] = list[k];
    drain_n = n;
    if (scan > nbcb)
        scan = nbcb;
}

static void dirty_list(void)
{
    int whole;
    drain_n = drain_i = 0;
    do {
        if (scan >= nbcb)
            scan = 0;
        whole = !scan;
        if (whole)
            rounds++;
        while (scan < nbcb && drain_n < cap)
            if (ready(B(++scan)))
                list[drain_n++] = scan;
    } while (!drain_n && !whole);   /* the rest of a round had nothing: the next one */
    sort_list(list, drain_n, list + cap);
    if (!drain_n && ndirty)
        dirty_since = vtd_ms();
}

/* nothing is dirty: every list and the round are done */
static void list_done(void)
{
    drain_n = drain_i = 0;
    scan = nbcb;
}

/* A round that is under way does not count for a commit, and the next
 * list begins at the first entry again. */
static void round_again(void)
{
    ata_quiesce();                  /* the run under way uses the list */
    if (drain_i < drain_n || scan < nbcb) {
        rounds--;
        scan = nbcb;
    }
    drain_n = drain_i = 0;
}

/* No memory for the sorted list. A failed transfer can still have
 * reached the disk. Only retire a sector the device accepted. */
static int write_one(struct bcb *b)
{
    if (!disk_is_fd(b->dev))
        drain_devs |= 1u << b->dev;
    if (disk_rw(b->dev, b->lba, 1, b->data, 1))
        return -1;
    mark_clean(b);
    return 0;
}

/* The run of dirty sectors that starts at x[0], of n entries in disk
 * order, into wbuf: how many */
static u32 gather(const u32 *x, u32 n)
{
    struct bcb *f = B(x[0]);
    u32 j = 0;
    do
        memcpy(wbuf + j * 512, B(x[j])->data, 512);
    while (++j < n && j < run_max && B(x[j])->dirty && B(x[j])->dev == f->dev && B(x[j])->lba == f->lba + j);
    return j;
}

/* that run of j is written: 0, or -1 and it stays dirty */
static int write_run(const u32 *x, u32 j)
{
    struct bcb *f = B(x[0]);
    if (!disk_is_fd(f->dev))
        drain_devs |= 1u << f->dev;
    if (disk_rw(f->dev, f->lba, j, wbuf, 1)) {
        kprintf("bcache: write of %u sectors at %u failed: still dirty\n", j, f->lba);
        return -1;
    }
    for (u32 k = 0; k < j; k++)
        mark_clean(B(x[k]));
    return 0;
}

/* Resume after the last attempt so that an error on one disk does
 * not block writes to another on every tick. */
static u32 drain_unsorted(u32 max, u32 max_ms)
{
    static u32 cursor;
    u32 done = 0, t0 = vtd_ms();
    for (u32 left = nbcb; left && ndirty && done < max && vtd_ms() - t0 < max_ms; left--) {
        if (cursor >= nbcb)
            cursor = 0;
        struct bcb *b = B(++cursor);
        if (!ready(b))
            continue;
        if (write_one(b)) {
            defer_write(b->dev);
            break;
        }
        done++;
    }
    if (!done && ndirty && delayed && cursor == nbcb)
        dirty_since = vtd_ms();
    if (!ndirty || cursor == nbcb)
        flush_drives(0);
    return done;
}

/* A part of the write-back, for callers that must not hold the machine
 * long (IRQ 0): runs from the sorted list, until max sectors are written
 * or max_ms have passed; the list is made again once it is used up.
 * The sectors written. */
static u32 bc_drain_(u32 max, u32 max_ms)
{
    if (!ndirty || !max_ms || !max)
        return 0;
    ata_quiesce();                  /* wbuf may still be on its way to the disk */
    if (drain_i >= drain_n) {
        if (!grow_list())
            return drain_unsorted(max, max_ms);
        dirty_list();
    }
    u32 done = 0, t0 = vtd_ms();
    while (drain_i < drain_n && done < max && vtd_ms() - t0 < max_ms) {
        struct bcb *f = B(list[drain_i]);
        if (!ready(f)) {            /* written since, or awaiting retry */
            drain_i++;
            continue;
        }
        u32 left = drain_n - drain_i, room = max - done;
        u32 *x = list + drain_i, j = gather(x, left < room ? left : room);
        drain_i += j;
        if (write_run(x, j)) {
            defer_write(f->dev);
            break;
        }
        done += j;
    }
    if (drain_i >= drain_n || !ndirty)
        flush_drives(0);
    if (!ndirty)
        list_done();
    return done;
}

/* kfs_timer: the write-back of a disk that keeps the kernel until it is
 * done (USB, IOS). A part in the interrupt, then the programs have as long
 * for themselves. None while a program has it done (parts_step). */
#define TICK_PART 32                /* our choice: 16 KiB, about 20 ms on USB 1.1 */
#define PARTS_MS 200                /* our choice: whoever began that comes back sooner, or is gone */
static u32 parts_at = 0u - PARTS_MS;
static u32 tick_rest, tick_at;      /* so many ms from tick_at on belong to the programs */

void bc_drain_tick(void)
{
    u32 t0 = vtd_ms_seen();
    if (t0 - tick_at < tick_rest || t0 - parts_at < PARTS_MS)
        return;
    t0 = vtd_ms();
    bc_drain(TICK_PART, 2);
    tick_at = vtd_ms();
    tick_rest = tick_at - t0;
}

/* ------------------------------------------- background write-back
 * Where the disk's interrupt can move a request on by itself (ata.c), the
 * write-back does not hold the kernel: a run of dirty sectors (at most
 * RUN, in disk order, from the same list as bc_drain) is copied to wbuf,
 * held until completion and handed to the disk. The kernel goes back
 * to the programs. The interrupt starts the next run, and once
 * nothing is dirty a FLUSH CACHE of each disk written. A failed run
 * goes back on the dirty list. Every other user of wbuf, and every other
 * request, waits for the run that goes (ata_quiesce), so writes and reads
 * reach the disk in the order they were made. */

/* The list and wbuf are reused only after ata_quiesce. Keep the
 * entries as well. A newer write may already have dirtied one again. */
static void release_run(int retry)
{
    for (u32 k = 0; k < flight_n; k++) {
        struct bcb *b = B(flight[k]);
        if (retry)
            mark_dirty(b);
        bc_put(b);
        if (is_x(b) && !b->dirty && !b->xfree)
            x_add(b);
    }
    flight_n = 0;
}

/* the FLUSH CACHE of one of these disks: 1 it goes, 0 none is due, -1 it
 * cannot go in the background */
static int flush_next(u32 devs)
{
    for (u32 d = 0; d < ata_count; d++)
        if ((drain_devs & devs & (1u << d)) && !resting(d)) {
            if (ata_flush_async(d))
                return -1;
            drain_devs &= ~(1u << d);
            flush_now &= ~(1u << d);
            return 1;
        }
    return 0;
}

/* The run gather() finds goes to the disk: how many, 0 if it cannot in the background */
static u32 send_run(u32 *x, u32 n)
{
    struct bcb *f = B(x[0]);
    if (f->dev >= ATA_MAX)
        return 0;                   /* a USB disk: written synchronously */
    u32 j = gather(x, n);
    /* Set up first. A failed start can call bc_write_done inline. */
    flight = x;
    flight_n = j;
    u32 since = dirty_since;
    for (u32 k = 0; k < j; k++) {
        struct bcb *b = B(x[k]);
        pin(b);
        if (b->dirty == DIRTY_BIG && !is_x(b))
            lru_back(b);
        b->dirty = 0;
    }
    ndirty -= j;
    if (ata_write_async(f->dev, f->lba, j, wbuf)) {
        release_run(1);             /* not submitted: use the synchronous path */
        dirty_since = since;
        return 0;
    }
    return j;
}

/* the next piece; 1 if one goes (or one is still going), 0 if there is
 * nothing to write or the disk cannot do it by itself (the caller then
 * writes synchronously) */
static int pump_next(void)
{
    if (!ata_idle())
        return 1;
    int k = flush_now ? flush_next(flush_now) : 0;
    if (k)
        return k > 0;
    while (ndirty) {
        if (drain_i >= drain_n) {
            if (!grow_list())
                return 0;
            dirty_list();
            if (!drain_n)
                break;              /* finish the drive flushes even with retries pending */
        }
        struct bcb *f = B(list[drain_i]);
        if (!ready(f)) {
            drain_i++;
            continue;
        }
        u32 sent = send_run(list + drain_i, drain_n - drain_i);
        if (!sent)
            return 0;
        drain_i += sent;
        if (!flight_n)
            return 0;               /* already reported, nothing in flight */
        if (!ndirty)
            list_done();
        return 1;
    }
    return flush_next(~0u) > 0;
}

/* While programs read the disk the write-back goes in batches, so that
 * the heads do not move for every run: BATCH runs a second (our choice).
 * Whoever waits for the writing (a commit, a write that needs room) calls
 * bc_pump or bc_commit_step and is not held up. */
#define BATCH 16
static u8 credit;
static u32 batch_at;                /* the last batch ended, or nobody read */
int bc_held(void)
{
    u32 now = vtd_ms_seen();
    if (now - ata_read_at > 100) {
        batch_at = now;
        return 0;
    }
    if (credit) {
        credit--;
        batch_at = now;
        return 0;
    }
    if (now - batch_at < 1000)
        return 1;
    credit = BATCH - 1;
    return 0;
}

static int bc_pump_(void)
{
    if (!credit)
        credit = 1;
    if (!ata_idle())
        return 1;
    ata_quiesce();                  /* the end of the last one is told */
    pumping = (u8)pump_next();
    return pumping;
}

/* The changes in the last pages of borrowed memory: written synchronously
 * (write_tail) or, for a caller that can be given up (bc_room), before the
 * rest of the background write-back. Not with its list: its round goes on
 * afterwards, and finds these entries clean. */
#define TAIL 16                     /* pages: one request (RUN) */
#define TAIL_LOOK 4096              /* entries: what was cleaned meanwhile and nobody came for is passed over */
#define TAIL_MS 100                 /* our choice: the caller comes back sooner, or is gone */
static u32 tail[TAIL * 8], tail_tmp[TAIL * 8];
static u32 tail_runs, tail_at;      /* so many runs are wanted, as of tail_at */

static int tail_next(void)
{
    if (!tail_runs || vtd_ms_seen() - tail_at > TAIL_MS)
        return 0;
    u32 n = 0;
    for (u32 at = nbcb, k = 0; at > maxbcb && n < TAIL * 8 && k < TAIL_LOOK; at--, k++)
        if (ready(B(at)))
            tail[n++] = at;
    tail_runs--;
    if (!n)
        return 0;
    sort_list(tail, n, tail_tmp);
    if (!send_run(tail, n))
        return 0;
    if (!ndirty)
        list_done();
    return 1;
}

void bc_write_next(void)
{
    if (tail_next())
        return;
    if (pumping)
        pumping = !bc_held() && pump_next();
}

/* the disk has (or has not) taken a background run; dev is written to */
void bc_write_done(int result, u32 dev)
{
    release_run(result != 0);
    if (result) {
        pumping = 0;
        defer_write(dev);
        kprintf("bcache: a background write to disk %u failed: still dirty\n", dev);
    }
    if (dev < 32)
        drain_devs |= 1u << dev;
}

u32 bc_capacity(void) { return maxbcb; }

/* ------------------------------------------- a commit in the background
 * bc_flush writes everything while the kernel waits. A caller that can be
 * given up (kio.c) lets the background write-back do it instead and looks
 * again whenever a request ended. What it has to remember fits a number,
 * so nothing is left behind if the caller never comes back:
 *
 *   bit 31      BC_COMMIT
 *   bit 30      the sectors are written, the FLUSH CACHE is waited for
 *   bits 28-29  the disk
 *   bits 16-23  failures[] of the disk at the start
 *   bits 0-15   rounds at the start; with bit 30 the disk's FLUSH CACHEs then
 *
 * Every sector dirty at the start is in a list of the round that begins
 * next, or was written before. Changes made meanwhile may keep the cache
 * dirty for ever, so the end of that round ends the wait, not an empty
 * cache. */
#define CB_FLUSH 0x40000000u
#define CB_FAILURES(s) ((u8)((s) >> 16))
_Static_assert(ATA_MAX == 4, "the disk's two bits");

u32 bc_commit_begin(u32 dev)
{
    if (dev >= ata_count || (delayed & (1u << dev)))
        return 0;                   /* it failed lately: tried again now, not in a second */
    return BC_COMMIT | dev << 28 | (u32)failures[dev] << 16 | rounds;
}

/* what was dirty when rounds was began is written */
static int written_since(u16 began)
{
    s16 made = (s16)(rounds - began);
    return (!ndirty && !flight_n) || made > 1 || (made == 1 && drain_i >= drain_n && scan >= nbcb && !flight_n);
}

static int commit_step(u32 *state)
{
    u32 dev = BC_COMMIT_DEV(*state), bit = 1u << dev;
    if (ata_idle())
        ata_quiesce();              /* the end of the last one is told */
    if (failures[dev] != CB_FAILURES(*state))
        return BC_FAILED;
    int going = ata_flushing(dev);
    if (!(*state & CB_FLUSH)) {
        if (written_since((u16)*state)) {
            if (!(drain_devs & bit) && !going)
                return BC_DONE;     /* and the drive flushed */
            *state = (*state & 0xFFFF0000u) | CB_FLUSH | (u16)(ata[dev].flushes - (drain_devs & bit ? 0 : 1));
            flush_now |= drain_devs & bit;
        }
    } else if ((s16)(ata[dev].flushes - going - (u16)*state) > 0)
        return BC_DONE;
    if (ata_idle()) {
        if (!credit)
            credit = 1;
        pumping = (u8)pump_next();
        if (failures[dev] != CB_FAILURES(*state))
            return BC_FAILED;       /* at once */
        if (!pumping)
            return BC_OLD_WAY;
    }
    return BC_WAIT;
}

/* A disk that cannot work in the background (USB, a disk of IOS's): a part
 * of the write-back at each step, and the caller lets the others run between
 * two. The state has the disk in bits 20-24, and as they were at the start
 * its failures in bits 16-19 and the rounds in bits 0-15. The end is the
 * drive's own flush. */
#define PART_MS 10                  /* our choice: a part goes on until so much time has passed */
_Static_assert(DISK_NONE <= 32, "the disk's five bits");

u32 bc_parts_begin(u32 dev)
{
    if (dev >= DISK_NONE || (delayed & (1u << dev)))
        return 0;
    return BC_COMMIT | BC_PARTS | dev << 20 | (failures[dev] & 15u) << 16 | rounds;
}

static int parts_step(u32 state, u32 max)
{
    u32 dev = BC_PARTS_DEV(state), t0 = vtd_ms();
    parts_at = t0;
    do {
        u32 n = written_since((u16)state) ? 0 : bc_drain_(max, PART_MS);
        if ((failures[dev] ^ state >> 16) & 15)
            return BC_FAILED;
        if (written_since((u16)state))
            return BC_DONE;
        if (!n)
            return BC_OLD_WAY;
    } while (vtd_ms() - t0 < PART_MS);
    return BC_WAIT;
}

/* n dirty entries are written now; the disks (bits) that failed */
static u32 write_list(u32 *x, u32 n, u32 *tmp)
{
    u32 failed = 0;
    sort_list(x, n, tmp);
    for (u32 i = 0, j; i < n; i += j) {
        j = gather(x + i, n - i);
        if (write_run(x + i, j))
            failed |= 1u << B(x[i])->dev;
    }
    return failed;
}

static void write_tail(u32 pages)
{
    ata_quiesce();                  /* tail may still be the run's */
    u32 n = 0;
    for (u32 at = nbcb - pages * 8; at < nbcb;)
        if (B(++at)->dirty)
            tail[n++] = at;
    defer_writes(write_list(tail, n, tail_tmp));
}

/* drives 0: without the FLUSH CACHE */
static u32 bc_flush_(int dev, int drives)
{
    ata_quiesce();                  /* a background write ends first: wbuf, and the order of writes */
    u32 asked = dev < 0 ? ~0u : 1u << dev;
    int floppy = dev >= 0 && disk_is_fd((u32)dev);
    if (floppy)
        fdc_quiesce();
    if (floppy ? !fdirty[(u32)dev - DISK_FD0] : !ndirty)
        return drives ? flush_drives(1) & asked : 0;
    round_again();                  /* the list is made again here */
    grow_list();
    u32 failed = 0;
    for (u32 at = 0; at < nbcb;) {
        u32 n = 0;
        while (at < nbcb && (n < cap || !cap)) {
            struct bcb *b = B(++at);
            if (!b->dirty || (dev >= 0 ? b->dev != (u32)dev : disk_is_fd(b->dev)))
                continue;
            if (cap)
                list[n++] = at;
            else if (write_one(b))
                failed |= 1u << b->dev;
        }
        failed |= write_list(list, n, list + cap);
    }
    if (dev < 0)
        delayed = 0;
    else if ((u32)dev < DISK_NONE)
        delayed &= ~(1u << dev);
    defer_writes(failed);
    return (drives ? failed | flush_drives(1) : failed) & asked;
}

/* frames the cache has borrowed: they count as free */
u32 bc_borrowed(void) { return borrowed() / 8; }

/* a few pages at a time: this runs in the timer interrupt */
void bc_give_back(void)
{
    if (nbcb > maxbcb && !busy && vtd_ms_seen() - x_since >= 1000)
        x_trim(32);
}

/* mm.c: an allocation needs n frames more. The clean borrowed ones go
 * back at once. For the others their contents have to be written, which is
 * done here if the disk can be used now, 64 KiB at a time (TAIL): a program
 * that touches a lot of memory lets the others run in between. 1 if some memory came free. */
COLD int bc_reclaim(u32 n)
{
    if (nbcb <= maxbcb || busy)
        return 0;
    u32 had = nbcb;
    busy++;
    x_trim(n);
    while ((had - nbcb) / 8 < n && nbcb > maxbcb && !ata_sync_busy()) {
        u32 was = nbcb, pages = borrowed() / 8 < TAIL ? borrowed() / 8 : TAIL;
        write_tail(pages);
        x_trim(pages);
        if (nbcb == was)
            break;
    }
    busy--;
    return nbcb < had;
}

/* bc_reclaim for a caller that can be given up (kio.c), before it changed
 * anything: the clean pages go back, and what is in the last of the others
 * is written in the background. 1: a request goes, look again when it has
 * ended; 0: there is nothing more to wait for, or not in this way. */
int bc_room(u32 n)
{
    if (nbcb <= maxbcb || busy)
        return 0;
    u32 had = nbcb;
    int goes = 0;
    busy++;
    if (ata_idle())
        ata_quiesce();              /* the end of the last one is told */
    x_trim(n);
    u32 got = (had - nbcb) / 8;
    if (got < n && nbcb > maxbcb) {
        u32 runs = (n - got - 1) / TAIL + 1, all = borrowed() / run_max + 1;
        tail_runs = runs < all ? runs : all;
        tail_at = vtd_ms_seen();
        goes = !ata_idle() || tail_next();
    }
    busy--;
    return goes;
}

/* noinline: a copy of it in bc_hold would take bc_get_ out of line here,
 * where every lookup of a FAT or directory sector passes */
__attribute__((noinline)) struct bcb *bc_get(u32 dev, u32 lba, u32 ahead)
{
    busy++;
    struct bcb *r = bc_get_(dev, lba, ahead);
    busy--;
    return r;
}

int bc_cached(u32 dev, u32 lba) { return find(dev, lba) != NULL; }

struct bcb *bc_new(u32 dev, u32 lba)
{
    busy++;
    struct bcb *r = bc_new_(dev, lba);
    busy--;
    return r;
}

/* the sector if it is there (pinned), NULL: nothing is read */
struct bcb *bc_find(u32 dev, u32 lba)
{
    busy++;
    struct bcb *b = find_hot(dev, lba);
    if (!b && (b = find(dev, lba)))
        touch(b);
    if (b)
        pin(b);
    busy--;
    return b;
}

/* A sector's data if the cache has it, for the panic: the disk may not have
 * it yet, or may just be writing it. The cache may be in the middle of a
 * change, so no link is followed that cannot be right. */
COLD const u8 *bc_panic_find(u32 dev, u32 lba)
{
    for (u32 i = hash[hkey(dev, lba)], n = 0; i && i <= maxbcb + xmax && n < 256; i = B(i)->hnext, n++)
        if (B(i)->lba == lba && B(i)->dev == dev)
            return B(i)->data;
    return NULL;
}

/* As bc_new, for a sector of a table that changes again and again
 * (fat_copy_sector): never in borrowed memory, where each change would
 * put off the return of all of it */
struct bcb *bc_new_table(u32 dev, u32 lba)
{
    busy++;
    struct bcb *b = install(dev, lba, 0);
    if (b)
        pin(b);
    busy--;
    return b;
}

int bc_read(u32 dev, u32 lba, u32 n, void *dst)
{
    busy++;
    int r = bc_read_(dev, lba, n, dst);
    busy--;
    return r;
}

int bc_write(u32 dev, u32 lba, u32 n, const void *src)
{
    busy++;
    int r = bc_write_(dev, lba, n, src);
    busy--;
    return r;
}

int bc_commit_step(u32 *state)
{
    busy++;
    int r = commit_step(state);
    busy--;
    return r;
}

int bc_parts_step(u32 state, u32 max)
{
    busy++;
    int r = parts_step(state, max);
    busy--;
    return r;
}

u32 bc_drain(u32 max, u32 max_ms)
{
    busy++;
    u32 r = bc_drain_(max, max_ms);
    busy--;
    return r;
}

int bc_pump(void)
{
    busy++;
    int r = bc_pump_();
    busy--;
    return r;
}

/* A commit still writes all drives. Return a mask so an error on
 * another disk need not be reported against the caller's file. */
u32 bc_flush_errors(int dev)
{
    busy++;
    u32 failed = bc_flush_(dev, 1);
    busy--;
    return failed;
}

/* the changes of dev to its drive; the FLUSH CACHE follows by itself */
int bc_write_out(u32 dev)
{
    busy++;
    u32 failed = bc_flush_((int)dev, 0);
    busy--;
    return failed ? -1 : 0;
}

int bc_flush(int dev)
{
    return bc_flush_errors(dev) ? -1 : 0;
}
