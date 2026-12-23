/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Exercise the kernel cache on memory disks with simulated completions. */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#define KERNEL_H
#define TYPES_H
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int16_t s16;
typedef int32_t s32;
#define PACKED __attribute__((packed))
#include "../../kernel/kfs.h"

#define SECTORS 256
static u8 medium[SECTORS * 512], frames[161][4096];
static u8 other_disk[SECTORS * 512];
static u8 safe[2][SECTORS * 512];   /* what FLUSH CACHE put on the platters */
static u32 frame, request, prefix, refused, flushes;
static u32 frame_limit = 160, no_list, now = 100, cost, transfers, failed, flushed;
static const void *pending;
static u32 drive, first, count, completed, immediate;
static u32 flush_fails, async_flush, unreadable = ~0u; /* drives, flush under way, sector */
static u32 frame_alloc(void)
{
    if (frame >= frame_limit)
        return 0;
    return ++frame;
}

#define P2V(f) frames[f]
#define mm_total_frames() 5120u
#define heap_alloc(n, clear) (no_list ? NULL : calloc(1, (n)))
#define heap_free free
#define vtd_ms() now
#define vtd_ms_seen() now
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
            bc_flush_failed(dev);
        else
            platters(dev);
    }
    if (pending) {
        int error = failed & (1u << drive);
        if (!error)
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
        return -1;
    platters(dev);
    return 0;
}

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

int cddisk_probe(u32 dev, u32 lba, u32 n) { (void)lba; (void)n; assert(dev < 2); return 0; }
u64 disk_sectors(u32 dev) { assert(dev < 2); return SECTORS; }
int disk_rw(u32 dev, u64 lba, u32 n, void *buf, int write)
{
    ata_quiesce();
    u8 *p = sector(dev, lba, n);
    if (write) {
        now += cost;
        transfers += n;
        if (failed & (1u << dev))
            return -1;
    }
    if (write && request) {
        assert(!refused && lba == 0 && n == request && prefix <= n);
        memcpy(p, buf, prefix * 512);
        refused++;
        return -1;
    }
    if (write)
        memcpy(p, buf, n * 512);
    else if (!dev && unreadable - lba < n)
        return -1;
    else
        memcpy(buf, p, n * 512);
    return 0;
}

#include "../../kernel/bcache.c"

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

static void commits(void)
{
    static u32 written[2][SECTORS];
    static struct { u32 state, dev, steps, failures, began[SECTORS]; } c[3];
    u32 version = 1, done = 0, error = 0, old = 0, longest = 0;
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
        u32 calm = round / 50000 % 2;           /* half of the time nothing fails */
        now += pick(3);
        switch (pick(12)) {
        case 0: case 1: case 2: {               /* a writer */
            u32 d = pick(2), n = 1 + pick(12), at = pick(SECTORS - n);
            u32 data[12 * 128];
            memset(data, 0, sizeof data);
            for (u32 i = 0; i < n; i++)
                written[d][at + i] = data[i * 128] = ++version;
            assert(!bc_write(d, at, n, data));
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
                c[k].state = bc_commit_begin(c[k].dev);
                if (!c[k].state)
                    old++;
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
    printf("commits: %u done, %u failed, %u the old way, at most %u steps\n", done, error, old, longest);
    assert(done > 1000 && error > 50 && longest < 400);
}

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
    puts("cachetest: direct, synchronous and background writes, retry, drive flush, held sectors: PASS");
    return 0;
}
