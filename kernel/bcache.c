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
 * they are useful (the rest of a cluster, of a directory, of a file). */
#include "kernel.h"
#include "kfs.h"

#define HASH 1024
#define RUN 128                     /* sectors per disk request through the bounce buffer */

static struct bcb *bcbs;            /* the entries, index + 1 in the links */
static u32 nbcb, maxbcb, *pages;
static u32 hash[HASH];
static u32 lru_head, lru_tail;      /* head: most recently used */
static u32 ndirty, dirty_since;
static u32 flight_i, flight_n;     /* held entries of the current ATA write */
static u8 bounce[RUN * 512] __attribute__((aligned(16)));   /* reads */
static u8 wbuf[RUN * 512] __attribute__((aligned(16)));     /* bc_flush (it can run inside a read) */
u32 bc_hits, bc_misses, bc_kb;
#ifdef KFS_WAIT_TRACE
u32 bc_forced;
#endif
u32 bc_direct;                      /* sectors written past the cache */

static u32 hkey(u32 dev, u32 lba) { return (lba ^ (lba >> 10) ^ (dev << 7)) & (HASH - 1); }
static struct bcb *B(u32 i) { return &bcbs[i - 1]; }
static u32 I(const struct bcb *b) { return (u32)(b - bcbs) + 1; }

void bc_init(void)
{
    /* 1/32 of the memory, between 128 KiB and 2 MiB: 640 KiB on the 20 MB
     * Libretto, 1 MiB at 32 MB, 2 MiB from 64 MB */
    u32 kb = mm_total_frames() * 4 / 32;
    if (kb < 128) kb = 128;
    if (kb > 2048) kb = 2048;
    maxbcb = kb * 2;
    bcbs = heap_alloc(maxbcb * sizeof *bcbs, 1);
    pages = heap_alloc(maxbcb / 8 * sizeof *pages, 1);
    if (!bcbs || !pages)
        maxbcb = 0;
    bc_kb = kb;
}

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

/* b becomes the most recently used */
static inline __attribute__((always_inline)) void touch(struct bcb *b)
{
    if (lru_head != I(b)) {
        lru_unlink(b);
        lru_front(b);
    }
}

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

static inline __attribute__((always_inline)) struct bcb *find_hot(u32 dev, u32 lba)
{
    for (u32 k = 0; k < 2; k++)
        if (last[k] && last[k]->lba == lba && last[k]->dev == dev)
            return last[k];         /* an entry taken for another sector has another lba */
    return NULL;
}

static inline __attribute__((always_inline)) struct bcb *find(u32 dev, u32 lba)
{
    struct bcb *b = find_hot(dev, lba);
    if (b)
        return b;
    for (u32 i = hash[hkey(dev, lba)]; i; i = B(i)->hnext)
        if (B(i)->lba == lba && B(i)->dev == dev) {
            last[last_n++ & 1] = B(i);
            return B(i);
        }
    return NULL;
}

static void mark_dirty(struct bcb *b)
{
    if (!b->dirty) {
        b->dirty = 1;
        if (!ndirty++)
            dirty_since = vtd_ms();
    }
}

/* a free entry, or the least recently used one nobody holds (written out
 * first if it is dirty) */
static struct bcb *take(void)
{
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
            hash_del(b);
            lru_unlink(b);
            lru_front(b);
            b->lba = ~0u;
            return b;
        }
        if (pass)
            break;
        if (!can_write) {
            if (!flight_n)
                break;
            ata_quiesce();          /* the disk may be the only holder */
            continue;
        }
#ifdef KFS_WAIT_TRACE
        bc_forced++;
#endif
        bc_flush(-1);               /* everything unpinned is dirty: write it out */
    }
    return NULL;
}

static struct bcb *install(u32 dev, u32 lba)
{
    struct bcb *b = take();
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
    if (n > RUN)
        n = RUN;
    if (disk_rw(dev, lba, n, bounce, 0))
        return NULL;
    struct bcb *first = NULL;
    for (u32 i = 0; i < n; i++) {
        struct bcb *b = install(dev, lba + i);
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
int bc_big(u32 n) { return big(n); }

static u8 pumping;                  /* a background run or flush leads to the next (bc_pump) */
static u32 drain_devs;              /* the disks written to since their last FLUSH CACHE */
static u32 direct_since;            /* when a direct write left drain_devs set */

/* Give a failed drive a second before trying it again in the
 * background. Other drives and explicit flushes need not wait. */
static u32 delayed, failed_at[DISK_IOS0 + IOSDISK_MAX];
static u8 failures[ATA_MAX];        /* counted for bc_commit_step */

static void defer_write(u32 dev)
{
    if (dev < DISK_IOS0 + IOSDISK_MAX) {
        failed_at[dev] = vtd_ms();
        delayed |= 1u << dev;
    }
    if (dev < ATA_MAX)
        failures[dev]++;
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
    return b->dirty && !resting(b->dev);
}

/* A FLUSH CACHE failed: the drive still owes it. A later one takes up
 * what the drive could not write (T13), so it is asked for again. */
static void flush_owed(u32 dev)
{
    drain_devs |= 1u << dev;
    direct_since = vtd_ms();
    defer_write(dev);
}

/* FLUSH CACHE for the disks written to since theirs: on a flush, and a
 * second after a direct write when nothing else is waiting (kfs_timer).
 * One bit per disk that failed; the timer (force 0) leaves such a disk
 * alone for a second. */
static u32 flush_drives(int force)
{
    u32 failed = 0;
    for (u32 d = 0; d < ata_count; d++)
        if ((drain_devs & (1u << d)) && (force || !resting(d))) {
            drain_devs &= ~(1u << d);
            if (ata_flush(d)) {
                flush_owed(d);
                failed |= 1u << d;
            }
        }
    drain_devs &= (1u << ata_count) - 1;    /* the others have no such command here */
    return failed;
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
    if (drain_devs && !ndirty && vtd_ms() - direct_since >= 1000 && ata_idle() && !bc_pump())
        flush_drives(0);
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
    u32 k = missing_run(dev, lba, 1 + ahead, RUN);
    if (kio_probing && (dev < DISK_IOS0 || dev >= DISK_CD0) && probe_miss(dev, lba, k))
        return NULL;
    return fill(dev, lba, k);
}

static struct bcb *bc_new_(u32 dev, u32 lba)
{
    struct bcb *b = find(dev, lba);
    if (b)
        touch(b);
    else if (!(b = install(dev, lba)))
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

/* A sector that must be there later without a read that may fail then
 * (kfs.c: the directory entry of a file being written). Apart from pin:
 * a direct write goes to a file's clusters, never over such a sector, so
 * it need not look its range up for one. */
int bc_hold(u32 dev, u32 lba)
{
    struct bcb *b = bc_get(dev, lba, 0);
    if (!b)
        return -1;
    b->hold++;
    bc_put(b);
    return 0;
}

void bc_unhold(u32 dev, u32 lba)
{
    struct bcb *b = find(dev, lba);
    if (b && b->hold)
        b->hold--;
}

static int bc_read_(u32 dev, u32 lba, u32 n, void *dst)
{
    u8 *d = dst;
    int room = 1;
    while (n) {
        struct bcb *b = find(dev, lba);
        if (b) {
            bc_hits++;
            if (d) {
                memcpy(d, b->data, 512);
                d += 512;
            }
            touch(b);
            lba++, n--;
            continue;
        }
        /* a run of misses: one disk request, straight into dst, and kept
         * unless the transfer is big */
        int keep = !big(n);
        u32 k = missing_run(dev, lba, n, keep ? RUN : 256);
        if (kio_probing && dev < DISK_IOS0) {
            if (probe_miss(dev, lba, k))
                return -1;
            /* in a slot: kept as the call would keep it; the call reads
             * it from there */
            for (u32 i = 0; room && keep && i < k; i++) {
                struct bcb *e = install(dev, lba + i);
                if (e)
                    memcpy(e->data, kio_sector(dev, lba + i), 512);
                else
                    room = 0;
            }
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
        for (u32 i = 0; room && keep && i < k; i++) {
            struct bcb *e = install(dev, lba + i);
            if (e)
                memcpy(e->data, d + i * 512, 512);
            else
                room = 0;
        }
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
    if (big(n) && maxbcb && !range_held(dev, lba, n)) {
        bc_direct += n;
        if (!drain_devs)
            direct_since = vtd_ms();
        drain_devs |= 1u << dev;
        if (disk_rw(dev, lba, n, (void *)s, 1)) {
            bc_forget(dev, lba, n); /* keep earlier writes still owed */
            return -1;
        }
        /* Only publish the new contents once the disk accepted them. */
        for (u32 i = 0; i < n; i++) {
            struct bcb *b = find(dev, lba + i);
            if (b) {
                memcpy(b->data, s + i * 512, 512);
                if (b->dirty) {
                    b->dirty = 0;
                    ndirty--;
                }
            }
        }
        return 0;
    }
    int room = 1;
    for (; n; n--, lba++, s += 512) {
        struct bcb *b = find(dev, lba);
        if (b) {                    /* cached: new contents in place */
            touch(b);
            memcpy(b->data, s, 512);
            mark_dirty(b);
            continue;
        }
        if (!room || !(b = install(dev, lba))) {
            room = 0;               /* one failed reclaim per transfer */
            /* A direct single sector also leaves a drive flush due. */
            if (!drain_devs)
                direct_since = vtd_ms();
            drain_devs |= 1u << dev;
            if (disk_rw(dev, lba, 1, (void *)s, 1))
                return -1;
            continue;
        }
        memcpy(b->data, s, 512);
        mark_dirty(b);
    }
    return 0;
}

void bc_forget(u32 dev, u32 lba, u32 n)
{
    for (; n; n--, lba++) {
        struct bcb *b = find(dev, lba);
        if (b && !b->pin && !b->hold && !b->dirty) {
            hash_del(b);
            lru_unlink(b);
            b->lba = ~0u;
            /* to the end of the list: taken first */
            b->prev = lru_tail;
            b->next = 0;
            if (lru_tail) B(lru_tail)->next = I(b); else lru_head = I(b);
            lru_tail = I(b);
        }
    }
}

/* a USB disk went (kfs_disk_gone): its sectors leave the cache, unwritten
 * changes too (there is nowhere to write them) */
u32 bc_drop(u32 dev)
{
    u32 lost = 0;
    if (dev < ATA_MAX)
        ata_quiesce();
    delayed &= ~(1u << dev);
    drain_devs &= ~(1u << dev);
    for (u32 i = 1; i <= nbcb; i++) {
        struct bcb *b = B(i);
        if (b->dev != dev || b->lba == ~0u)
            continue;
        if (b->dirty) {
            b->dirty = 0;
            ndirty--;
            lost++;
        }
        pins -= b->pin;
        b->pin = 0;
        b->hold = 0;
        hash_del(b);
        lru_unlink(b);
        b->lba = ~0u;
        b->prev = lru_tail;
        b->next = 0;
        if (lru_tail) B(lru_tail)->next = I(b); else lru_head = I(b);
        lru_tail = I(b);
    }
    return lost;
}

u32 bc_dirty_count(void) { return ndirty; }
u32 bc_dirty_age(void) { return ndirty ? vtd_ms_seen() - dirty_since : 0; }

/* the dirty entries in disk order (heapsort of their indexes) */
static int before(u32 a, u32 b)
{
    return B(a)->dev != B(b)->dev ? B(a)->dev < B(b)->dev : B(a)->lba < B(b)->lba;
}

static void sift(u32 *x, u32 i, u32 n)
{
    for (;;) {
        u32 c = 2 * i + 1;
        if (c >= n)
            return;
        if (c + 1 < n && before(x[c], x[c + 1]))
            c++;
        if (!before(x[i], x[c]))
            return;
        u32 t = x[i]; x[i] = x[c]; x[c] = t;
        i = c;
    }
}

static u32 *list;                   /* dirty entries in disk order (bc_flush, bc_drain) */
static u32 cap, drain_n, drain_i;   /* bc_drain's place in list */
static u16 lists;                   /* how many dirty_list made that were not left half written */
static u32 flush_now;               /* disks whose FLUSH CACHE a commit waits for: before the next run */

static int grow_list(void)
{
    if (cap < nbcb) {
        heap_free(list);
        cap = maxbcb;
        list = heap_alloc(cap * sizeof *list, 0);
        if (!list)
            cap = 0;
    }
    return cap >= nbcb;
}

static void sort_list(u32 n)
{
    for (u32 i = n / 2; i-- > 0;)
        sift(list, i, n);
    for (u32 e = n; e > 1; e--) {
        u32 t = list[0]; list[0] = list[e - 1]; list[e - 1] = t;
        sift(list, 0, e - 1);
    }
}

static void dirty_list(void)
{
    drain_n = drain_i = 0;
    lists++;
    for (u32 i = 1; i <= nbcb; i++)
        if (ready(B(i)))
            list[drain_n++] = i;
    sort_list(drain_n);
    if (!drain_n && ndirty)
        dirty_since = vtd_ms();
}

/* No memory for the sorted list. A failed transfer can still have
 * reached the disk. Only retire a sector the device accepted. */
static int write_one(struct bcb *b)
{
    drain_devs |= 1u << b->dev;
    if (disk_rw(b->dev, b->lba, 1, b->data, 1))
        return -1;
    b->dirty = 0;
    ndirty--;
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
        u32 j = drain_i + 1, room = max - done < RUN ? max - done : RUN;
        while (j < drain_n && j - drain_i < room && B(list[j])->dirty && B(list[j])->dev == f->dev &&
               B(list[j])->lba == f->lba + (j - drain_i))
            j++;
        for (u32 k = drain_i; k < j; k++)
            memcpy(wbuf + (k - drain_i) * 512, B(list[k])->data, 512);
        drain_devs |= 1u << f->dev;
        if (disk_rw(f->dev, f->lba, j - drain_i, wbuf, 1)) {
            kprintf("bcache: write of %u sectors at %u failed: still dirty\n", j - drain_i, f->lba);
            drain_i = j;
            defer_write(f->dev);
            break;
        }
        for (u32 k = drain_i; k < j; k++)
            B(list[k])->dirty = 0;
        ndirty -= j - drain_i;
        done += j - drain_i;
        drain_i = j;
    }
    if (drain_i >= drain_n || !ndirty)
        flush_drives(0);
    if (!ndirty)
        drain_n = drain_i = 0;
    return done;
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
        struct bcb *b = B(list[flight_i + k]);
        if (retry)
            mark_dirty(b);
        bc_put(b);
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
        if (f->dev >= ATA_MAX)
            return 0;               /* a USB disk: written synchronously */
        u32 j = drain_i + 1;
        while (j < drain_n && j - drain_i < RUN && B(list[j])->dirty && B(list[j])->dev == f->dev &&
               B(list[j])->lba == f->lba + (j - drain_i))
            j++;
        for (u32 k = drain_i; k < j; k++)
            memcpy(wbuf + (k - drain_i) * 512, B(list[k])->data, 512);
        /* Set up first. A failed start can call bc_write_done inline. */
        flight_i = drain_i;
        flight_n = j - drain_i;
        u32 since = dirty_since;
        for (u32 k = drain_i; k < j; k++) {
            pin(B(list[k]));
            B(list[k])->dirty = 0;
        }
        ndirty -= flight_n;
        if (ata_write_async(f->dev, f->lba, flight_n, wbuf)) {
            release_run(1);         /* not submitted: use the synchronous path */
            dirty_since = since;
            return 0;
        }
        drain_i = j;
        if (!flight_n)
            return 0;               /* already reported, nothing in flight */
        if (!ndirty)
            drain_n = drain_i = 0;
        return 1;
    }
    return flush_next(~0u) > 0;
}

static int bc_pump_(void)
{
    if (!ata_idle())
        return 1;
    ata_quiesce();                  /* the end of the last one is told */
    pumping = (u8)pump_next();
    return pumping;
}

void bc_write_next(void)
{
    if (pumping)
        pumping = (u8)pump_next();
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
 *   bits 0-15   lists at the start; with bit 30 the disk's FLUSH CACHEs then
 *
 * Every sector dirty at the start is in the list that is made next, or was
 * written before. Changes made meanwhile may keep the cache dirty for ever,
 * so the end of that list ends the wait, not an empty cache. */
#define CB_FLUSH 0x40000000u
#define CB_FAILURES(s) ((u8)((s) >> 16))
_Static_assert(ATA_MAX == 4, "the disk's two bits");

u32 bc_commit_begin(u32 dev)
{
    if (dev >= ata_count || (delayed & (1u << dev)))
        return 0;                   /* it failed lately: tried again now, not in a second */
    return BC_COMMIT | dev << 28 | (u32)failures[dev] << 16 | lists;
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
        s16 made = (s16)(lists - (u16)*state);
        if ((!ndirty && !flight_n) || made > 1 || (made == 1 && drain_i >= drain_n && !flight_n)) {
            if (!(drain_devs & bit) && !going)
                return BC_DONE;     /* and the drive flushed */
            *state = (*state & 0xFFFF0000u) | CB_FLUSH | (u16)(ata[dev].flushes - (drain_devs & bit ? 0 : 1));
            flush_now |= drain_devs & bit;
        }
    } else if ((s16)(ata[dev].flushes - going - (u16)*state) > 0)
        return BC_DONE;
    if (ata_idle()) {
        pumping = (u8)pump_next();
        if (failures[dev] != CB_FAILURES(*state))
            return BC_FAILED;       /* at once */
        if (!pumping)
            return BC_OLD_WAY;
    }
    return BC_WAIT;
}

static u32 bc_flush_(int dev)
{
    ata_quiesce();                  /* a background write ends first: wbuf, and the order of writes */
    /* a volume IOS serves (fatfsd.c) lies on one of the ATA disks */
    u32 asked = dev < 0 ? ~0u : (u32)dev >= DISK_IOS0 ? 1u << dev | ((1u << ATA_MAX) - 1) : 1u << dev;
    if (!ndirty)
        return flush_drives(1) & asked;
    if (drain_i < drain_n)
        lists--;                    /* a commit must not count it as written */
    drain_n = drain_i = 0;          /* the list is made again here */
    grow_list();
    u32 n = 0, failed = 0;
    for (u32 i = 1; i <= nbcb; i++)
        if (B(i)->dirty && (dev < 0 || B(i)->dev == (u32)dev)) {
            if (n < cap)
                list[n++] = i;
            else if (write_one(B(i)))
                failed |= 1u << B(i)->dev;
        }
    sort_list(n);
    for (u32 i = 0; i < n;) {
        u32 j = i + 1;
        while (j < n && j - i < RUN && B(list[j])->dev == B(list[i])->dev &&
               B(list[j])->lba == B(list[i])->lba + (j - i))
            j++;
        for (u32 k = i; k < j; k++)
            memcpy(wbuf + (k - i) * 512, B(list[k])->data, 512);
        struct bcb *f = B(list[i]);
        drain_devs |= 1u << f->dev;
        if (disk_rw(f->dev, f->lba, j - i, wbuf, 1)) {
            kprintf("bcache: write of %u sectors at %u failed: still dirty\n", j - i, f->lba);
            failed |= 1u << f->dev;
            i = j;
            continue;
        }
        for (u32 k = i; k < j; k++)
            B(list[k])->dirty = 0;
        ndirty -= j - i;
        i = j;
    }
    if (dev < 0)
        delayed = 0;
    else if ((u32)dev < DISK_IOS0 + IOSDISK_MAX)
        delayed &= ~(1u << dev);
    if (failed)
        for (u32 i = 0; i < DISK_IOS0 + IOSDISK_MAX; i++)
            if (failed & (1u << i))
                defer_write(i);
    return (failed | flush_drives(1)) & asked;
}

/* Inside one of the calls above (busy): a page of a file touched then
 * (fmap.c) cannot be read through the cache, which is in the middle of
 * something. The kernel brings a program's buffers in before it gives
 * them to the cache (mm_user_ok, mm_user_hold), so this is a last guard. */
static u32 busy;
int bc_busy(void) { return busy != 0; }

/* noinline: a copy of it in bc_hold would take bc_get_ out of line here,
 * where every lookup of a FAT or directory sector passes */
__attribute__((noinline)) struct bcb *bc_get(u32 dev, u32 lba, u32 ahead)
{
    busy++;
    struct bcb * r = bc_get_(dev, lba, ahead);
    busy--;
    return r;
}

struct bcb *bc_new(u32 dev, u32 lba)
{
    busy++;
    struct bcb * r = bc_new_(dev, lba);
    busy--;
    return r;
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
    u32 failed = bc_flush_(dev);
    busy--;
    return failed;
}

int bc_flush(int dev)
{
    return bc_flush_errors(dev) ? -1 : 0;
}
