/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Exercise the kernel cache on memory disks with simulated completions.
 * With BORROW the machine is so small that the disks do not fit in the
 * cache, and has memory the cache may borrow for changes. */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <sys/mman.h>

#define KERNEL_H
#define TYPES_H
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int16_t s16;
typedef int32_t s32;
#define MUST_USE __attribute__((warn_unused_result))
#define PACKED __attribute__((packed))
#define COLD
#define INIT
#define LAZY(group)
#include "../../kernel/kfs.h"

#ifndef SECTORS
#define SECTORS 256
#endif
#define BORROWED 200                /* frames from here on are the borrowed ones */
static u8 medium[SECTORS * 512], frames[BORROWED + 512][4096];
static u8 other_disk[SECTORS * 512];
static u8 safe[2][SECTORS * 512];   /* what FLUSH CACHE put on the platters */
static u32 frame, request, prefix, refused, flushes;
static u32 frame_limit = 160, no_list, now = 100, cost, transfers, failed, flushed;
static const void *pending;
static u32 drive, first, count, completed, immediate;
static u32 flush_fails, async_flush, unreadable = ~0u; /* drives, flush under way, sector */
static u32 all_there;               /* the sectors below this one may not be read now */
static u32 frame_alloc(void)
{
    if (frame >= frame_limit)
        return 0;
    return ++frame;
}

#define P2V(f) frames[f]
#define V2P(p) ((u32)(((u8 *)(p) - frames[0]) / 4096))
#ifdef BORROW
#define mm_total_frames() 1024u
#else
#define mm_total_frames() 5120u
#endif
typedef uintptr_t uptr;
int ata_sync_busy(void) { return 0; }
static u8 lent[512];
static u32 spare, nlent, ata_read_at_;
#define ata_read_at ata_read_at_
static u32 mm_spare_frames(void) { return spare > nlent ? spare - nlent : 0; }
static u32 frame_alloc_raw(void)
{
    for (u32 i = 0; i < 512 && mm_spare_frames(); i++)
        if (!lent[i]) {
            lent[i] = 1;
            nlent++;
            return BORROWED + i;
        }
    return 0;
}
static void frame_free(u32 f)
{
    assert(f >= BORROWED && lent[f - BORROWED]);
    lent[f - BORROWED] = 0;
    nlent--;
    memset(frames[f], 0xEE, 4096);
}
/* an entry that went back must not be touched: its page is not there */
static uptr mm_reserve(u32 n)
{
    void *p = mmap(NULL, n * 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    assert(p != MAP_FAILED);
    return (uptr)p;
}
static int mm_page_in(uptr a)
{
    assert(!mprotect((void *)a, 4096, PROT_READ | PROT_WRITE));
    memset((void *)a, 0, 4096);
    return 1;
}
static void mm_page_out(uptr a) { assert(!mprotect((void *)a, 4096, PROT_NONE)); }
#define heap_alloc(n, clear) (no_list ? NULL : calloc(1, (n)))
#define heap_free free
static u32 vtd_ms(void) { return now; }
static u32 vtd_ms_seen(void) { return now; }
#define kio_probing 0
#define kio_has(d, l, n) ((void)(d), (void)(l), (void)(n), 0)
#define kio_miss(d, l, n) abort()
#define kio_sector(d, l) medium
#define kio_take(d, l, n, p) abort()
#define kprintf printf

u32 ata_count = 2;
struct ata_dev ata[ATA_MAX];
static u8 *sector(u32 dev, u64 lba, u32 n)
{
    assert(dev < 2 && n && lba + n <= SECTORS);
    return (dev ? other_disk : medium) + lba * 512;
}

static u32 fails[2];                /* writes and flushes the disks refused */

static void platters(u32 dev)
{
    flushed |= 1u << dev;
    memcpy(safe[dev], dev ? other_disk : medium, sizeof safe[dev]);
}

int ata_flushing(u32 dev) { return async_flush == dev + 1 && !completed; }
int ata_idle(void) { return (!pending && !async_flush) || completed; }

void ata_quiesce(void)
{
    if (async_flush) {
        u32 dev = async_flush - 1;
        async_flush = completed = 0;
        if (flush_fails & (1u << dev))
            fails[dev]++, bc_flush_failed(dev);
        else
            platters(dev);
    }
    if (pending) {
        int error = failed & (1u << drive);
        if (error)
            fails[drive]++;
        else
            memcpy(sector(drive, first, count), pending, count * 512);
        pending = NULL;
        completed = 0;
        bc_write_done(error ? -1 : 0, drive);
    }
}

int ata_flush(u32 dev)
{
    ata_quiesce();
    assert(dev < 2 && !pending);
    flushes++;
    ata[dev].flushes++;
    if (flush_fails & (1u << dev))
        return fails[dev]++, -1;
    platters(dev);
    return 0;
}

int disk_flush(u32 dev) { return ata_flush(dev); }
u32 usbmsd_quiet(u32 i) { (void)i; return ~0u; }
int usbmsd_removable(u32 i) { (void)i; return 0; }

int ata_flush_async(u32 dev)
{
    assert(dev < 2 && !pending && !async_flush);
    flushes++;
    ata[dev].flushes++;
    async_flush = dev + 1;
    return 0;
}

int ata_write_async(u32 dev, u64 lba, u32 n, const void *data)
{
    assert(!pending && dev < 2 && n && lba + n <= SECTORS);
    pending = data;
    drive = dev;
    first = (u32)lba;
    count = n;
    transfers += n;
    if (immediate)
        ata_quiesce();
    return 0;
}

/* the diskette in drive A: (fdc.c): a write goes in the background until
 * fdc_quiesce; it is refused (busy) or fails and leaves half of itself */
static u8 floppy[128 * 512];
static u32 fd_lba, fd_n, fd_busy, fd_bad, fd_writes, fd_order[64];
static const void *fd_data;
int fdc_idle(void) { return !fd_data; }
int fdc_empty(u32 i) { return i != 0; }
int fdc_protected(u32 i) { (void)i; return 0; }
int fdc_start(u32 i, u32 lba, u32 n, void *buf, int write)
{
    assert(!i && write && n && lba + n <= 128 && !fd_data);
    if (fd_busy)
        return -1;
    fd_data = buf;
    fd_lba = lba;
    fd_n = n;
    fd_order[fd_writes++ & 63] = lba;
    return 0;
}
void fdc_quiesce(void)
{
    if (!fd_data)
        return;
    memcpy(floppy + fd_lba * 512, fd_data, (fd_bad ? fd_n / 2 : fd_n) * 512);
    fd_data = NULL;
    bc_fd_done(fd_bad ? -1 : 0);
}

int cddisk_probe(u32 dev, u32 lba, u32 n) { (void)lba; (void)n; assert(dev < 2); return 0; }
u64 disk_sectors(u32 dev) { assert(dev < 2); return SECTORS; }
static u32 reads;
int disk_rw(u32 dev, u64 lba, u32 n, void *buf, int write)
{
    ata_quiesce();
    if (disk_is_fd(dev)) {
        fdc_quiesce();
        assert(lba + n <= 128 && !(write && fd_busy));
        if (write)
            memcpy(floppy + lba * 512, buf, n * 512);
        else
            memcpy(buf, floppy + lba * 512, n * 512);
        return write && fd_bad ? -1 : 0;
    }
    u8 *p = sector(dev, lba, n);
    if (write) {
        now += cost;
        transfers += n;
        if (failed & (1u << dev))
            return fails[dev]++, -1;
    } else {
        reads += n;
    }
    if (write && request) {
        assert(!refused && lba == 0 && n == request && prefix <= n);
        memcpy(p, buf, prefix * 512);
        refused++;
        return -1;
    }
    if (write)
        memcpy(p, buf, n * 512);
    else if (!dev && lba < all_there)
        assert(!"read after a probe");
    else if (!dev && unreadable - lba < n)
        return -1;
    else
        memcpy(buf, p, n * 512);
    return 0;
}

#define HINT_LENT 1u
static struct { u32 lent, removable; } sched_hint;
#include "../../kernel/bcache.c"

#ifndef BORROW
/* Preload the first 64 sectors. A failed direct overwrite must not
 * replace pending data or hide a partial transfer behind clean copies. */
static void overwrite(u32 n, int pending, int pinned, u32 cut)
{
    static u8 old[64 * 512], replacement[SECTORS * 512];
    static u8 expected[SECTORS * 512], readback[SECTORS * 512];
    bc_drop(0);
    memset(medium, 0, sizeof medium);
    memset(old, 1, sizeof old);
    memset(replacement, 2, sizeof replacement);
    assert(!bc_write(0, 0, 64, old));
    if (!pending)
        assert(!bc_flush(0));
    struct bcb *held = pinned < 0 ? NULL : bc_get(0, pinned, 0);
    assert(pinned < 0 || held);
    int overlap = pinned >= 0 && (u32)pinned < n;
    memset(expected, 0, sizeof expected);
    if (!pending)
        memcpy(expected, old, sizeof old);
    assert(!memcmp(medium, expected, sizeof expected));
    flushes = 0;
    request = n;
    refused = 0;
    prefix = cut;
    bc_hint(1024);
    int rc = bc_write(0, 0, n, replacement);
    bc_hint(0);
    request = 0;
    /* A held sector keeps the write buffered. Otherwise the request
     * reached the disk and got an error, even if all bytes arrived. */
    assert(overlap ? !rc && !refused : rc == -1 && refused == 1);
    if (!overlap)
        memcpy(expected, replacement, cut * 512);
    assert(!memcmp(medium, expected, sizeof expected));
    if (pending)
        memcpy(expected, old, sizeof old);
    if (overlap)
        memcpy(expected, replacement, n * 512);
    assert(!bc_read(0, 0, SECTORS, readback));
    assert(!memcmp(readback, expected, sizeof expected));
    if (held) {
        assert(!memcmp(held->data, expected + pinned * 512, 512));
        bc_put(held);
    }
    assert(!bc_flush(0) && !bc_dirty_count() && flushes == 1);
    assert(!memcmp(medium, expected, sizeof expected));
    bc_hint(1024);
    assert(!bc_write(0, 0, n, replacement));
    bc_hint(0);
    assert(!bc_flush(0));
    memcpy(expected, replacement, n * 512);
    assert(!bc_read(0, 0, SECTORS, readback));
    assert(!memcmp(readback, expected, sizeof expected));
    assert(!memcmp(medium, expected, sizeof expected));
}

/* Only one page available. The last reference may be the disk's.
 * Also cover an interrupt whose completion waits for the next idle tick. */
static void one_page(void)
{
    u8 data[4096];
    memset(data, 3, sizeof data);
    frame_limit = 1;
    assert(!bc_write(0, 0, 8, data));
    no_list = 1;
    transfers = 0;
    assert(!bc_drain(8, 0) && !transfers);
    assert(bc_drain(1, 2) == 1 && transfers == 1 && bc_dirty_count() == 7);
    cost = 1;
    assert(bc_drain(7, 2) == 2 && transfers == 3 && bc_dirty_count() == 5);
    cost = 0;
    failed = 1;
    assert(bc_flush_errors(-1) == 1 && bc_dirty_count() == 5);
    failed = 0;
    assert(!bc_flush(0) && !memcmp(data, medium, sizeof data));
    /* With every entry held by the caller, a direct one-sector
     * write on the other drive still needs a drive flush. */
    struct bcb *held[8];
    for (u32 i = 0; i < 8; i++) {
        held[i] = bc_get(0, i, 0);
        assert(held[i]);
    }
    flushed = 0;
    assert(!bc_write(1, 0, 1, data) && !memcmp(data, other_disk, 512));
    assert(!bc_flush(-1) && flushed == 2);
    for (u32 i = 0; i < 8; i++)
        bc_put(held[i]);
    no_list = 0;
    assert(!bc_write(0, 0, 8, data));
    assert(bc_pump() && pending && pins == 8);
    struct bcb *b = bc_new(1, 0);
    assert(b && !pending && pins == 1);
    bc_put(b);
    bc_drop(0);
    bc_drop(1);
    frame_limit = 160;
    assert(!bc_write(0, 0, 8, data));
    assert(bc_pump() && pending && pins == 8);
    failed = completed = 1;
    bc_idle();
    assert(!pins && !pending && bc_dirty_count() == 8);
    failed = 0;
    assert(!bc_flush(-1));
}

/* Failure after a partial synchronous transfer. Keep the entire
 * range pending, but preserve a more recent write when retrying. */
static void retry_run(int paced)
{
    u8 data[4096];
    memset(data, 4, sizeof data);
    assert(!bc_write(0, 0, 8, data));
    assert(!bc_write(1, 0, 8, data));
    request = 8;
    prefix = 3;
    refused = 0;
    if (paced)
        assert(!bc_drain(16, 2));
    else
        assert(bc_flush(0) == -1);
    assert(refused == 1 && bc_dirty_count() == 16);
    request = 0;
    assert(bc_drain(16, 2) == 8 && bc_dirty_count() == 8);
    assert(!memcmp(data, other_disk, sizeof data));
    memset(data, 5, 512);
    assert(!bc_write(0, 0, 1, data));
    failed = 1;
    assert(bc_flush_errors(-1) == 1 && bc_dirty_count() == 8);
    failed = 0;
    assert(!bc_flush(-1) && !memcmp(data, medium, sizeof data));
}

/* A failed write must not prevent the other drive's FLUSH CACHE.
 * The callback may arrive inside submission or after a newer write. */
static void background(int inline_error)
{
    u8 data[4096];
    memset(data, 6, sizeof data);
    assert(!bc_write(0, 0, 8, data));
    assert(!bc_write(1, 0, 8, data));
    flushed = 0;
    failed = 1;
    immediate = inline_error;
    int started = bc_pump();
    if (inline_error) {
        assert(!started && !pending && !pumping);
        immediate = 0;
    } else {
        assert(started && pending && !drive && pins == 8);
        memset(data, 7, 512);
        assert(!bc_write(0, 0, 1, data));
        ata_quiesce();
    }
    assert(!pins && bc_dirty_count() == 16);
    assert(bc_pump() && pending && drive == 1);
    ata_quiesce();
    bc_write_next();
    assert(async_flush);
    ata_quiesce();
    bc_write_next();
    if (async_flush)                /* the failed drive's, a second later */
        ata_quiesce();
    assert(!pending && !pins && (flushed & 2) && bc_dirty_count() == 8);
    for (u32 i = 0; i < sizeof data; i++)
        assert(other_disk[i] == 6);
    failed = 0;
    assert(!bc_flush(-1) && !memcmp(data, medium, sizeof data));
}

/* The drive took the sectors but reports an error for FLUSH CACHE. It is
 * told for that drive alone, and asked for until it succeeds. */
static void drive_flush(void)
{
    u8 data[512];
    memset(data, 8, sizeof data);
    assert(!bc_flush(-1));
    assert(!bc_write(0, 0, 1, data) && !bc_write(1, 0, 1, data));
    flushed = 0;
    flush_fails = 1;
    assert(bc_flush_errors(-1) == 1 && !bc_dirty_count() && flushed == 2);
    assert(bc_flush(0) == -1 && !bc_flush(1));
    /* the timer waits a second between two attempts, whether or not the
     * other drive has something to write */
    flushes = 0;
    bc_idle();
    assert(!bc_write(1, 1, 1, data));
    assert(bc_drain(8, 2) == 1 && flushes == 1);
    now += 1000;
    for (u32 i = 0; i < 5; i++) {
        bc_idle();
        ata_quiesce();
    }
    assert(flushes == 2 && !async_flush);
    flush_fails = 0;
    now += 1000;
    flushed = 0;
    bc_idle();
    ata_quiesce();
    assert(flushed == 1 && !drain_devs);
    flushes = 0;
    assert(!bc_flush(-1) && !flushes);
}

/* A held sector survives a full cache without counting as a reference
 * that sends direct writes through the cache. */
static void hold(void)
{
    static u8 data[SECTORS * 512];
    assert(!bc_flush(-1));
    bc_drop(0);
    bc_drop(1);
    assert(!bc_hold(0, 40) && !bc_hold(0, 40) && !pins);
    for (u32 round = 0; round < 6; round++) {
        assert(!bc_write(1, 0, SECTORS, data));
        for (u32 i = 0; i < SECTORS; i++)
            if (i != 40)
                bc_put(bc_get(0, i, 0));
    }
    bc_forget(0, 40, 1);
    unreadable = 40;
    struct bcb *b = bc_get(0, 40, 0);
    assert(b && b->hold == 2);
    bc_put(b);
    bc_unhold(0, 40);
    bc_forget(0, 40, 1);
    assert(find(0, 40));
    bc_unhold(0, 40);
    bc_unhold(0, 40);               /* one too many: ignored */
    bc_forget(0, 40, 1);
    assert(!find(0, 40) && bc_hold(0, 40) == -1);
    unreadable = ~0u;
    assert(!bc_hold(0, 40));
    bc_drop(0);                     /* the disk went */
    assert(!bc_hold(0, 40) && find(0, 40)->hold == 1);
    bc_unhold(0, 40);
    assert(!bc_flush(-1));
}
#endif

/* Commits in the background with writers, the timer, other flushes and
 * failures at random between their steps. One that reports success has the
 * sectors of its disk on the platters as they were at its start or newer,
 * and it ends while others go on writing. */
static u32 random_state = 1;
static u32 pick(u32 n)
{
    random_state = random_state * 1103515245u + 12345;
    return (random_state >> 16) % n;
}

/* sort_list: nothing, one entry, stretches up and down, any order */
static void sorting(void)
{
    static u32 x[SECTORS], tmp[SECTORS];
    static u8 seen[SECTORS + 1];
    u32 most = nbcb < SECTORS ? nbcb : SECTORS;
    for (u32 round = 0; round < 3000; round++) {
        u32 n = round < 4 ? round : pick(most + 1), piece = 1 + pick(n + 1), kind = pick(3);
        memset(seen, 0, sizeof seen);
        for (u32 i = 0; i < n; i++)
            x[i] = i + 1;
        for (u32 i = 0; i < n && kind; i++) {   /* pieces of it change places, or all of it does */
            u32 j = kind == 1 ? (i / piece * piece + piece - 1 - i % piece) : pick(n);
            if (j < n && (kind == 2 || j > i)) {
                u32 t = x[i]; x[i] = x[j]; x[j] = t;
            }
        }
        sort_list(x, n, tmp);
        for (u32 i = 0; i < n; i++) {
            assert(!i || !before(x[i], x[i - 1]));
            assert(x[i] && x[i] <= n && !seen[x[i]]++);
        }
    }
}

/* Check stable points between operations, including writes in flight.
 * Bound each walk so that a cycle reports a failure. */
static void cache_check(void)
{
    u32 entries = 0, active = 0, held = 0, dirty = 0;
    for (u32 h = 0; h < HASH; h++)
        for (u32 i = hash[h]; i; i = B(i)->hnext) {
            assert(i <= nbcb && ++entries <= nbcb);
            struct bcb *b = B(i);
            assert(b->lba != ~0u && hkey(b->dev, b->lba) == h);
        }
    for (u32 i = 1; i <= nbcb; i++) {
        struct bcb *b = B(i);
        held += b->pin;
        dirty += b->dirty && !disk_is_fd(b->dev);
        if (b->lba != ~0u) {
            active++;
            assert(look(b->dev, b->lba) == b);
        }
    }
    assert(active == entries && held == pins && dirty == ndirty);

    /* Every ordinary entry is on the LRU list, even when pinned.
     * Borrowed entries have a separate list. */
    u32 prev = 0, count = 0, regular = nbcb < maxbcb ? nbcb : maxbcb;
    for (u32 i = lru_head; i; i = B(i)->next) {
        assert(i <= regular && ++count <= regular && B(i)->prev == prev);
        prev = i;
    }
    assert(prev == lru_tail && count == regular);
}

static void commits(void)
{
    static u32 written[2][SECTORS];
    static struct { u32 state, dev, steps, failures, began[SECTORS]; } c[3];
    u32 version = 1, done = 0, error = 0, old = 0, parts = 0, longest = 0;
    assert(!bc_flush(-1));
    for (u32 d = 0; d < 2; d++)
        for (u32 i = 0; i < SECTORS; i++)
            written[d][i] = 0;
    memset(medium, 0, sizeof medium);
    memset(other_disk, 0, sizeof other_disk);
    memset(safe, 0, sizeof safe);
    bc_drop(0);
    bc_drop(1);
    for (u32 round = 0; round < 400000; round++) {
        if (!(round % 32))
            cache_check();
        u32 calm = round / 50000 % 2;           /* half of the time nothing fails */
        now += pick(3);
#ifdef BORROW
        if (!pick(200))
            spare = pick(3) ? 512 + pick(80) : pick(2) * pick(200);
        if (!pick(50))
            bc_others(pick(2));
        if (!pick(500))
            ata_read_at = now;
        if (!pick(300)) {                       /* somebody needs memory */
            u32 before_ = bc_borrowed(), n = 1 + pick(20);
            int got = bc_reclaim(n);
            assert(got == (bc_borrowed() < before_) && bc_borrowed() == nlent);
            assert(failed || flush_fails || before_ < n || before_ - bc_borrowed() >= n || pins);
        }
        if (!pick(100)) {                       /* somebody who can wait for it */
            u32 before_ = bc_borrowed(), n = 1 + pick(40);
            int goes = bc_room(n);
            assert(bc_borrowed() == nlent && !sched_hint.lent == !nlent);
            assert(!goes || !ata_idle());       /* something will wake the caller */
            assert(goes || !nlent || before_ - nlent >= n || failed || flush_fails || delayed || pins || immediate);
        }
        if (!pick(20)) {                        /* what was written is what is read */
            u32 d = pick(2), at = pick(SECTORS - 8);
            u32 data[8 * 128];
            if (!bc_read(d, at, 8, data))
                for (u32 i = 0; i < 8; i++)
                    assert(data[i * 128] == written[d][at + i]);
        }
        if (!pick(50)) {
            u32 d = pick(2), at = pick(SECTORS);
            if (bc_hold(d, at)) {
                assert(failed);
                continue;
            }
            struct bcb *b = find(d, at);
            assert(b && !is_x(b) && b->hold == 1 && *(u32 *)(void *)b->data == written[d][at]);
            bc_unhold(d, at);
        }
#endif
        switch (pick(12)) {
        case 0: case 1: case 2: {               /* a writer */
            u32 d = pick(2), n = 1 + pick(12), at = pick(SECTORS - n);
            u32 data[12 * 128];
            memset(data, 0, sizeof data);
            for (u32 i = 0; i < n; i++)
                written[d][at + i] = data[i * 128] = ++version;
            if (bc_write(d, at, n, data)) {     /* the cache is full and the disk fails */
                assert(failed && nbcb >= 256 && bc_capacity() < 2 * SECTORS);
                failed = 0;
                assert(!bc_write(d, at, n, data));
            }
            break;
        }
        case 3: case 4: case 5: case 6:         /* the drive's interrupt */
            if (pending || async_flush) {
                completed = 1;
                if (pick(8)) {
                    ata_quiesce();
                    bc_write_next();
                }
            }
            break;
        case 7:                                 /* the timer */
            bc_give_back();
            if (bc_dirty_age() >= 1000)
                bc_pump();
            else
                bc_idle();
            break;
        case 8:
            if (!pick(40))
                bc_flush((int)pick(3) - 1);
            else if (!pick(8))
                bc_drain(1 + pick(64), 2);
            break;
        case 9:
            failed = calm || pick(30) ? 0 : 1 + pick(3);
            flush_fails = calm || pick(30) ? 0 : 1 + pick(3);
            break;
        default: {
            u32 k = pick(3);
            if (!c[k].state) {
                c[k].dev = pick(2);
                memcpy(c[k].began, written[c[k].dev], sizeof c[k].began);
                c[k].steps = 0;
                c[k].failures = fails[c[k].dev];
                c[k].state = pick(4) ? bc_commit_begin(c[k].dev) : bc_parts_begin(c[k].dev);
                if (!c[k].state)
                    old++;
                break;
            }
            if (c[k].state & BC_PARTS) {        /* in parts, by the caller itself */
                int r = bc_parts_step(c[k].state, 1 + pick(64));
                if (r == BC_WAIT && ++c[k].steps < 400)
                    break;
                assert(r != BC_WAIT && (r == BC_FAILED) == (fails[c[k].dev] != c[k].failures));
                if (r == BC_DONE) {
                    parts++;
                    for (u32 i = 0; i < SECTORS; i++)
                        assert(*(u32 *)(void *)&(c[k].dev ? other_disk : medium)[i * 512] >= c[k].began[i]);
                }
                c[k].state = 0;
                break;
            }
            int r = bc_commit_step(&c[k].state);
            c[k].steps++;
            if (r == BC_WAIT) {
                assert(!ata_idle());            /* something will wake the caller */
                break;
            }
            if (r == BC_OLD_WAY)
                old++;
            if (r == BC_FAILED)
                error++;
            if (r == BC_DONE) {
                done++;
                for (u32 i = 0; i < SECTORS; i++)
                    assert(*(u32 *)(void *)&safe[c[k].dev][i * 512] >= c[k].began[i]);
                if (calm && round % 50000 > 5000 && c[k].steps > longest)
                    longest = c[k].steps;
            }
            assert(r != BC_FAILED || !calm || round % 50000 < 5000);
            c[k].state = 0;
        }
        }
    }
    failed = flush_fails = 0;
    completed = 0;
    now += 2000;
    assert(!bc_flush(-1) && !bc_dirty_count() && !pins);
    cache_check();
    printf("commits: %u done, %u in parts, %u failed, %u the old way, at most %u steps\n", done, parts, error, old, longest);
    assert(done > 1000 && parts > 300 && error > 50 && longest < 400);
}

/* The diskettes' write-back: the data first and the tables when the
 * operation is complete, each sector once, nothing lost when the BIOS has
 * the drive or a write fails, nothing of it in a drain of the disks. */
static void put_fd(u32 lba, u8 c)
{
    struct bcb *b = bc_new(DISK_FD0, lba);
    assert(b);
    memset(b->data, c, 512);
    bc_dirty(b);
    bc_put(b);
}
static void diskette(void)
{
    u32 disks = bc_dirty_count();
    bc_fd_first(DISK_FD0, 33);
    fd_busy = 1;
    for (u32 i = 0; i < 40; i++)
        put_fd(40 + i, (u8)(i + 1));
    put_fd(1, 0xF1);                /* the FAT, the directory */
    put_fd(19, 0xD1);
    assert(bc_dirty_count() == disks && bc_fd_dirty(DISK_FD0) == 42);
    assert(!bc_fd_pump() && bc_fd_dirty(DISK_FD0) == 42 && !bc_fd_failures(DISK_FD0));
    bc_flush(-1);
    assert(bc_fd_dirty(DISK_FD0) == 42);
    fd_busy = 0;
    fd_writes = 0;
    bc_fd_finish(DISK_FD0);
    for (u32 guard = 0; bc_fd_dirty(DISK_FD0); guard++) {
        assert(guard < 20);
        fdc_quiesce();
        bc_fd_pump();
    }
    fdc_quiesce();
    assert(fd_writes == 4 && fd_order[0] == 40 && fd_order[1] == 76 && fd_order[2] == 1 && fd_order[3] == 19);
    for (u32 i = 0; i < 40; i++)
        assert(floppy[(40 + i) * 512] == i + 1 && floppy[(40 + i) * 512 + 511] == i + 1);
    assert(floppy[512] == 0xF1 && floppy[19 * 512] == 0xD1);

    /* one that fails stays dirty and is counted; changed meanwhile, the
     * newer data get out later */
    fd_bad = 1;
    put_fd(50, 0x77);
    put_fd(51, 0x78);
    bc_fd_finish(DISK_FD0);
    assert(!fdc_idle());
    put_fd(51, 0x79);
    fdc_quiesce();
    assert(bc_fd_dirty(DISK_FD0) == 2 && bc_fd_failures(DISK_FD0) == 1);
    fd_bad = 0;
    now += 60000;
    assert(!bc_flush(DISK_FD0) && !bc_fd_dirty(DISK_FD0));
    assert(floppy[50 * 512] == 0x77 && floppy[51 * 512 + 511] == 0x79);

    /* another disk: what is left of the first one is dropped */
    fd_busy = 1;
    put_fd(60, 0x60);
    bc_drop(DISK_FD0);
    fd_busy = 0;
    assert(!bc_fd_dirty(DISK_FD0) && !bc_fd_pump() && floppy[60 * 512] == 21);
    assert(bc_dirty_count() == disks);
}

#ifdef BORROW
/* A program writes twice what the cache holds without waiting for the disk.
 * What the cache had read stays. The memory goes back a second after the
 * last write to the disk, or at once when it is needed. */
static void borrow(void)
{
    static u8 data[SECTORS * 512], back_[SECTORS * 512];
    for (u32 i = 0; i < 64; i++)
        bc_put(bc_get(0, i, 0));
    for (u32 i = 0; i < SECTORS; i++)
        memset(data + i * 512, (int)i + 1, 512);
    for (u32 way = 0; way < 4; way++) {
        spare = 512 + 100;
        transfers = 0;
        bc_hint(1024);
        for (u32 d = 0; d < 2; d++)
            for (u32 i = 64; i < SECTORS; i += 64) {
                assert(!bc_past(64));
                assert(!bc_write(d, i, 64, data + i * 512));
            }
        bc_hint(0);
        assert(!transfers && bc_dirty_count() == 2 * (SECTORS - 64) && bc_borrowed() == nlent && nlent);
        assert(bc_dirty_count() <= bc_mark());
        for (u32 i = 0; i < 64; i++)
            assert(find(0, i) && !is_x(find(0, i)));
        if (way == 0) {             /* the timer */
            now += 1000;
            while (bc_pump())
                ata_quiesce();
            assert(!bc_dirty_count() && nlent);
            bc_give_back();
            assert(nlent);
            now += 1000;
            for (u32 i = 0; i < 100; i++)
                bc_give_back();
        } else if (way == 1) {      /* an allocation, with a disk that fails at first */
            failed = 2;
            bc_reclaim(~0u);
            assert(nlent && bc_dirty_count() == 2 * (SECTORS - 64));
            failed = 0;
            assert(bc_reclaim(~0u));
        } else if (way == 3) {      /* an allocation that waits: the tail goes first, run by run */
            assert(bc_pump() && pending);   /* the round's own list goes on afterwards */
            u32 runs = 0;
            while (bc_room(~0u)) {
                assert(pending && runs++ < 64);
                ata_quiesce();
                bc_write_next();
            }
            ata_quiesce();          /* the round's, that went on */
        } else {                    /* a run under way, and changed again meanwhile */
            assert(bc_pump() && pending);
            assert(!bc_write(0, 64, 1, data + 64 * 512));
            assert(bc_reclaim(~0u) && !pending);
        }
        /* only what was in the way is written: the rest is in the cache still */
        assert(!nlent && !bc_borrowed() && !pins && (way == 3 || (bc_dirty_count() != 0) == (way != 0)));
        assert(!bc_flush(-1));
        assert(!memcmp(medium + 64 * 512, data + 64 * 512, (SECTORS - 64) * 512));
        assert(!memcmp(other_disk + 64 * 512, data + 64 * 512, (SECTORS - 64) * 512));
        assert(!bc_read(1, 64, SECTORS - 64, back_) && !memcmp(back_, data + 64 * 512, (SECTORS - 64) * 512));
        memset(medium + 64 * 512, 0, (SECTORS - 64) * 512);
        memset(other_disk + 64 * 512, 0, (SECTORS - 64) * 512);
        bc_drop(1);
    }
    /* No memory to spare: as without it. */
    spare = 512;
    bc_hint(1024);
    assert(bc_past(64) && bc_mark() == bc_capacity() / 2);
    /* But a little is taken if another thread could run meanwhile, so that
     * the write-back can work in the background. */
    bc_others(1);
    transfers = 0;
    assert(!bc_past(64) && bc_mark() == bc_capacity() / 2 + X_WORTH);
    for (u32 i = 64; i < SECTORS; i += 64)
        assert(!bc_write(1, i, 64, data + i * 512));
    assert(!transfers && nlent && nlent <= X_SMALL);
    bc_others(0);
    assert(!bc_flush(-1) && !memcmp(other_disk + 64 * 512, data + 64 * 512, (SECTORS - 64) * 512));
    assert(bc_reclaim(~0u) && !nlent && bc_past(64));
    /* With nothing to borrow such a write goes through the cache proper. */
    bc_others(1);
    spare = X_SMALL_LEAVE;
    assert(!bc_past(64) && bc_mark() == bc_capacity() / 2);
    memset(other_disk + 64 * 512, 0, 128 * 512);
    transfers = 0;
    assert(!bc_write(1, 64, 64, data + 64 * 512) && !bc_write(1, 128, 64, data + 128 * 512));
    assert(!transfers && !nlent && bc_dirty_count() == 128);
    assert(!bc_flush(-1) && !memcmp(other_disk + 64 * 512, data + 64 * 512, 128 * 512));
    /* It takes its own entries again: a table that was read stays, also
     * after more than the cache holds, written either way. */
    for (int background = 0; background < 2; background++) {
        bc_drop(0);
        bc_drop(1);
        assert(!bc_read(1, 0, 8, back_));
        for (u32 dev = 0; dev < 2; dev++)
            for (u32 i = 64; i < SECTORS; i += 64) {
                assert(!bc_write(dev, i, 64, data + i * 512));
                if (background)
                    assert(bc_pump());
                assert(!bc_flush(-1));
            }
        reads = 0;
        assert(!bc_read(1, 0, 8, back_) && !reads);
    }
    bc_drop(0);
    bc_drop(1);
    memset(medium + 64 * 512, 0, (SECTORS - 64) * 512);
    bc_others(0);
    assert(bc_past(64));
    bc_hint(0);
    /* Programs that read the disk are left alone for a second, then a
     * batch goes. */
    ata_read_at = now;
    credit = 0;
    batch_at = now;
    assert(bc_held());
    ata_read_at = now += 1000;
    for (u32 i = 0; i < BATCH; i++)
        assert(!bc_held());
    assert(bc_held());
    now += 101;
    assert(!bc_held());
}

int main(void)
{
    bc_init();
    assert(bc_capacity() == 256);
    borrow();
    commits();
    sorting();
    diskette();
    puts("cachetest: borrowed memory: PASS");
    return 0;
}
#else
int main(void)
{
    bc_init();
    assert(bc_capacity() == 1280);
    one_page();
    retry_run(0);
    retry_run(1);
    background(0);
    background(1);
    drive_flush();
    hold();
    const int lengths[] = {32, 192};
    for (unsigned k = 0; k < sizeof lengths / sizeof *lengths; k++) {
        int n = lengths[k];
        int held_at[] = {-1, 0, n - 1, n};
        u32 cuts[] = {0, 1, n / 2, n - 1, n};
        for (int dirty = 0; dirty < 2; dirty++)
            for (unsigned i = 0; i < sizeof held_at / sizeof *held_at; i++)
                for (unsigned j = 0; j < sizeof cuts / sizeof *cuts; j++)
                    overwrite(n, dirty, held_at[i], cuts[j]);
    }
    /* Two references to one entry and a distinct newly held sector. */
    assert(!pins);
    struct bcb *a = bc_get(0, 0, 3);
    struct bcb *b = bc_get(0, 0, 0);
    struct bcb *e = bc_new(0, 22);
    assert(a && a == b && e && pins == 3);
    bc_put(a);
    assert(pins == 2 && range_held(0, 0, 1));
    bc_put(e);
    assert(pins == 1 && !range_held(0, 1, 64));
    /* Dropping a disk releases all its references, including two on
     * the same sector. A held sector on another disk must survive. */
    assert(bc_get(0, 0, 0) == b);
    struct bcb *other = bc_new(1, 0);
    assert(other && pins == 3);
    bc_drop(0);
    assert(pins == 1 && !range_held(0, 0, 1) && range_held(1, 0, 1));
    bc_put(other);
    assert(!pins);
    commits();
    sorting();
    diskette();
    puts("cachetest: direct, synchronous and background writes, retry, drive flush, held sectors, diskettes: PASS");
    return 0;
}
#endif
