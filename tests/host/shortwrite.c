/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A short write can leave a longer chain than the directory entry. Check
 * both on the memory disk after closing the last handle and dropping cache. */
#define SECTORS 800
#define main cachetest_main
#include "cachetest.c"
#undef main

static u16 rd16(const u8 *p) { return p[0] | (u16)p[1] << 8; }
static u32 rd32(const u8 *p) { return rd16(p) | (u32)rd16(p + 2) << 16; }
void fat_stamp(u16 *date, u16 *time) { *date = 2; *time = 3; }
#define fmap_file_changed(f) abort()
/* These tests write an existing node. Creating or renaming one is a bug. */
#define fat_exact_alias(name, ln) (abort(), 0)
/* no program locks bytes here */
#define RANGE_ALL 0xFFFFFFFFu
#define range_drop(f, file, who) ((void)0)
static struct { u32 n; } kio_missing;  /* no background reads here: a probe reads at once */
static int ifs_unwritten(void) { return 0; }        /* no file system drivers here */
void removable_hint(void);
#include "../../common/vendor/files.h"
#include "../../kernel/fat.c"
#include "shortwrite.inc"

enum { CLUSTERS = 63, CLUSTER_BYTES = 2048, WRITE_BYTES = 32768 };
static u8 input[WRITE_BYTES], expected[WRITE_BYTES + CLUSTER_BYTES];

static void check_disk(u32 size)
{
    const u8 *fat = medium + 512;
    struct dirent entry;
    memcpy(&entry, medium + 3 * 512, sizeof entry);
    assert(entry.size == size && !entry.hi);
    assert(!memcmp(fat, fat + 512, 512));
    u32 need = (size + CLUSTER_BYTES - 1) / CLUSTER_BYTES;
    u32 allocated = 0;
    for (u32 c = 2; c < CLUSTERS + 2; c++)
        allocated += rd16(fat + 2 * c) != 0;
    assert(allocated == need);
    u32 c = entry.lo;
    for (u32 pos = 0; pos < size; pos += CLUSTER_BYTES) {
        assert(c >= 2 && c < CLUSTERS + 2);
        u32 n = size - pos < CLUSTER_BYTES ? size - pos : CLUSTER_BYTES;
        const u8 *data = medium + 4 * 512 + (c - 2) * CLUSTER_BYTES;
        assert(!memcmp(data, expected + pos, n));
        c = rd16(fat + 2 * c);
    }
    assert(size ? c >= 0xfff8 : c == 0);
}

static void check(u32 old, u32 pos, u32 accepted)
{
    memset(medium, 0, sizeof medium);
    vols[0] = (struct vol){ .type = 16, .spc = 4, .shift = 2, .fat = 1, .fatsz = 1,
        .nfats = 2, .mirror = 1, .root = 3, .data = 4, .nclus = CLUSTERS,
        .hint = 2, .freec = CLUSTERS };
    struct fnode *f = &nodes[0];
    *f = (struct fnode){ .used = 1, .refs = 1, .pos = { .sec = 3 } };
    nodes_top = 1;
    u32 done;
    memset(expected, 0x55, old);
    assert(!node_write(f, 0, expected, old, &done) && done == old);
    assert(!node_sync(f) && !bc_flush(0) && !(f->flags & F_DIRTY));
    nodes_dirty = 0;

    /* An unaligned first sector is buffered. Fail the following direct
     * transfer before it changes any bytes on the disk. */
    int fault = accepted != WRITE_BYTES;
    transfers = 0;
    failed = fault;
    bc_hint(192);
    int err = node_write(f, pos, input, WRITE_BYTES, &done);
    bc_hint(0);
    failed = 0;
    assert(transfers && err == (fault ? E_GEN : 0) && done == accepted);
    if (accepted)
        assert(nodes_dirty && (f->flags & F_DIRTY));
    u32 size = pos + accepted > old ? pos + accepted : old;
    assert(f->size == size);
    memcpy(expected + pos, input, accepted);
    node_put(f);
    assert(!bc_flush(0) && !pins);
    bc_drop(0);
    check_disk(size);
}

/* A fresh volume with one closed, written out file of size bytes, whose
 * node is still in use. */
static struct fnode *file(u32 size)
{
    memset(medium, 0, sizeof medium);
    vols[0] = (struct vol){ .type = 16, .spc = 4, .shift = 2, .fat = 1, .fatsz = 1,
        .nfats = 2, .mirror = 1, .root = 3, .data = 4, .nclus = CLUSTERS,
        .hint = 2, .freec = CLUSTERS };
    struct fnode *f = &nodes[0];
    *f = (struct fnode){ .used = 1, .refs = 1, .pos = { .sec = 3 } };
    nodes_top = 1;
    u32 done;
    memset(expected, 0x55, sizeof expected);
    assert(!node_write(f, 0, expected, size, &done) && done == size);
    assert(!node_sync(f) && !bc_flush(0) && !(f->flags & (F_DIRTY | F_HELD)));
    bc_drop(0);
    return f;
}

static void close_and_check(struct fnode *f, u32 size)
{
    node_put(f);
    assert(!bc_flush(0) && !pins);
    bc_drop(0);
    check_disk(size);
}

/* The directory sector cannot be read any more. Either the program hears
 * of it with nothing changed, or the change reaches the entry. */
static void directory(void)
{
    u32 done;
    struct fnode *f = file(100);
    unreadable = 3;
    assert(node_write(f, 100, input, 10, &done) == E_GEN && !done && f->size == 100);
    assert(node_truncate(f, 0) == E_GEN && f->size == 100 && f->first);
    assert(!(f->flags & (F_DIRTY | F_HELD)));
    close_and_check(f, 100);
    unreadable = ~0u;

    f = file(100);
    assert(!node_write(f, 100, input, 10, &done) && done == 10);
    unreadable = 3;
    bc_forget(0, 3, 1);             /* clean as yet: only the hold keeps it */
    memcpy(expected + 100, input, 10);
    close_and_check(f, 110);
    unreadable = ~0u;
}

/* The FAT cannot be read: not the end of a chain, nor of the disk. */
static void table(void)
{
    u32 done;
    struct fnode *f = file(3 * CLUSTER_BYTES);
    f->ck = f->cc = f->nrun = 0;
    unreadable = 1;
    assert(node_write(f, 3 * CLUSTER_BYTES, input, 512, &done) == E_GEN && !done);
    assert(node_truncate(f, CLUSTER_BYTES) == E_GEN && f->size == 3 * CLUSTER_BYTES);
    unreadable = ~0u;
    close_and_check(f, 3 * CLUSTER_BYTES);

    /* only the second copy: it is not read, both get the same sector */
    f = file(3 * CLUSTER_BYTES);
    unreadable = 2;
    struct bcb *b = bc_get(0, 1, 0);    /* alone: a read ahead would meet the bad one */
    assert(b);
    bc_put(b);
    assert(!node_truncate(f, CLUSTER_BYTES));
    close_and_check(f, CLUSTER_BYTES);
    unreadable = ~0u;

    /* and once it can be read again */
    f = file(3 * CLUSTER_BYTES);
    assert(!node_truncate(f, CLUSTER_BYTES));
    close_and_check(f, CLUSTER_BYTES);
    f = file(3 * CLUSTER_BYTES);
    assert(!node_truncate(f, 0));
    close_and_check(f, 0);

    /* A chain that cannot be freed is lost space. No entry leads to it. */
    f = file(3 * CLUSTER_BYTES);
    unreadable = 1;
    assert(!node_truncate(f, 0) && !f->first);
    unreadable = ~0u;
    node_put(f);
    assert(!bc_flush(0));
    struct dirent e;
    memcpy(&e, medium + 3 * 512, sizeof e);
    assert(!e.size && !e.lo && rd16(medium + 512 + 2 * 2) == 3);
    bc_drop(0);
}

/* FAT12 entries 341 and 682 straddle a sector boundary, with opposite
 * halves of a byte belonging to the neighbour. Fail each sector in turn. */
static void split_entry(u32 c, u32 bad)
{
    struct vol v = { .type = 12, .fat = 1, .nclus = 1000, .freec = ~0u };
    u32 first = v.fat + (c + c / 2) / 512;
    u8 *pair = medium + (first + 1) * 512 - 1;
    pair[0] = 0x56;
    pair[1] = 0x12;

    /* For a failure on the second sector, hold the first separately.
     * Otherwise read-ahead could fail the first request as well. */
    struct bcb *b = bad ? bc_get(0, first, 0) : NULL;
    assert(!bad || (b && b->pin == 1));
    unreadable = first + bad;
    assert(fat_get(&v, c) == FAT_NOREAD);
    assert(pins == bad && (!b || b->pin == 1));
    assert(fat_set(&v, c, 0x234) == -1);
    assert(pins == bad && (!b || b->pin == 1) && !bc_dirty_count());
    unreadable = ~0u;
    assert(fat_get(&v, c) == (c & 1 ? 0x125 : 0x256));
    assert(!fat_set(&v, c, 0x234) && fat_get(&v, c) == 0x234);
    assert(pins == bad && (!b || b->pin == 1));
    bc_put(b);
    assert(!pins && !bc_flush(0) && !bc_drop(0));
    assert(rd16(pair) == (c & 1 ? 0x2346 : 0x1234));
}

/* Random writes, truncations and deletions of a few files that grow by
 * turns, so that their chains are in pieces and cross the FAT's sectors:
 * after each round the files, both copies of the FAT, the free count and
 * the runs the nodes remember must agree. */
enum { FILES = 3, SMALL = 700, MOST = 200 * 512 };
static u8 model[FILES][MOST], noise[MOST];
static u32 rnd(u32 n)
{
    static u32 x = 1;
    x = x * 1103515245 + 12345;
    return (x >> 8) % n;
}

static u32 link_of(const struct vol *v, u32 c)
{
    const u8 *e = medium + v->fat * 512 + c * (v->type / 8);
    u32 n = v->type == 16 ? rd16(e) : rd32(e) & 0x0FFFFFFF;
    return v->type == 16 && n >= 0xFFF8 ? 0x0FFFFFFF : n;
}

/* What kio.c's probe looks at before a write of n bytes at pos (n 0: before
 * the file's chain is freed): it changes nothing, and the operation then
 * reads no sector of the FAT or the directory. */
static void probe_op(struct vol *v, struct fnode *f, u32 pos, u32 n)
{
    static u8 was[sizeof medium];
    u32 freec = v->freec, hint = v->hint, first = f->first, size = f->size;
    memcpy(was, medium, sizeof medium);
    if (n)
        write_ahead(f, pos, n);
    else {
        bc_put(bc_get(v->dev, f->pos.sec, 0));
        fat_chain_ahead(v, f->first);
    }
    assert(!memcmp(was, medium, sizeof medium));
    assert(v->freec == freec && v->hint == hint && f->first == first && f->size == size);
    all_there = v->data;
}

static void random_files(int type)
{
    u32 fatsz = (SMALL + 2) * (type / 8) / 512 + 1, done, sum = 0, quick = 0;
    memset(medium, 0, sizeof medium);
    vols[0] = (struct vol){ .type = (u8)type, .spc = 1, .shift = 0, .fat = 1, .fatsz = fatsz,
        .nfats = 2, .mirror = 1, .root = 1 + 2 * fatsz, .data = 2 + 2 * fatsz, .nclus = SMALL,
        .hint = 2, .freec = SMALL };
    struct vol *v = &vols[0];
    if (type == 32)                 /* the top four bits of an entry are not ours */
        for (u32 i = 0; i < 2; i++)
            for (u32 c = 2; c < SMALL + 2; c++)
                medium[(1 + i * fatsz) * 512 + c * 4 + 3] = 0xA0;
    memset(model, 0, sizeof model);
    for (u32 i = 0; i < FILES; i++)
        nodes[i] = (struct fnode){ .used = 1, .refs = 1, .pos = { .sec = v->root, .off = (u16)(i * 32) } };
    nodes_top = FILES;
    for (u32 round = 0; round < 3000; round++) {
        u32 i = rnd(FILES), kind = rnd(16);
        struct fnode *f = &nodes[i];
        if (kind < 2) {
            u32 size = kind ? rnd(f->size + 1) : 0;
            if (!size)
                probe_op(v, f, 0, 0);
            assert(!node_truncate(f, size) && f->size == size);
            all_there = 0;
            memset(model[i] + size, 0, MOST - size);
        } else {
            u32 pos = kind < 11 ? f->size : rnd(f->size + 1), n = 1 + rnd(kind & 1 ? 9000 : 1500);
            if (kind & 4)
                pos &= ~511u, n = (n + 511) & ~511u;
            if (pos + n > MOST)
                continue;
            for (u32 k = 0; k < n; k++)
                noise[k] = (u8)rnd(256);
            if (round & 1)
                probe_op(v, f, pos, n);
            else
                quick += write_cached(f, pos, n) != 0;
            assert(!node_write(f, pos, noise, n, &done) && done == n);
            all_there = 0;
            memcpy(model[i] + pos, noise, n);
        }
        if (round % 8)
            continue;
        for (u32 k = 0; k < FILES; k++)
            assert(!node_sync(&nodes[k]));
        assert(!bc_flush(0) && !pins);
        if (!(round % 64))
            bc_drop(0);
        assert(!memcmp(medium + 512, medium + (1 + fatsz) * 512, fatsz * 512));
        u32 used = 0, linked = 0;
        for (u32 c = 2; c < SMALL + 2; c++) {
            used += link_of(v, c) != 0;
            assert(type == 16 || medium[512 + c * 4 + 3] >> 4 == 0xA);
        }
        for (u32 k = 0; k < FILES; k++) {
            f = &nodes[k];
            u32 c = f->first, at = 0;
            for (; at * 512 < f->size; at++, linked++) {
                assert(c >= 2 && c < SMALL + 2);
                u32 n = f->size - at * 512 < 512 ? f->size - at * 512 : 512;
                assert(!memcmp(medium + (v->data + c - 2) * 512, model[k] + at * 512, n));
                for (u32 j = 0; j < f->nrun; j++)
                    if (at - f->run[j].k < f->run[j].n)
                        assert(c == f->run[j].c + at - f->run[j].k), sum++;
                c = link_of(v, c);
            }
            assert(at ? c == 0x0FFFFFFF : !c);
            for (u32 j = 0; j < f->nrun; j++)
                assert(f->run[j].k + f->run[j].n <= at);
        }
        assert(used == linked && v->freec == SMALL - used);
    }
    assert(sum && quick);
    for (u32 i = 0; i < FILES; i++)
        node_put(&nodes[i]);
    assert(!bc_flush(0) && !pins);
    bc_drop(0);
}

/* fat_dir_next passes over the names that cannot match four letters at a
 * time: what it finds, and where a long name begins, is what looking at each
 * entry finds. Few letters, so that parts of names agree. */
static u8 letter(void) { return (u8)"AB 1"[pick(4)]; }
static void names(void)
{
    for (u32 round = 0; round < 4000; round++) {
        memset(medium, 0, sizeof medium);
        vols[0] = (struct vol){ .type = 16, .spc = 4, .shift = 2, .fat = 1, .fatsz = 1,
            .nfats = 2, .mirror = 1, .root = 3, .rootn = 64, .data = 7, .nclus = CLUSTERS,
            .hint = 2, .freec = CLUSTERS };
        u8 *dir = medium + 3 * 512;
        const u32 used = pick(65);
        for (u32 i = 0; i < used; i++) {
            u8 *d = dir + i * 32;
            const u32 kind = pick(8);
            for (u32 k = 0; k < 11; k++)
                d[k] = k < 8 && k != 4 && k != 0 ? 'A' : letter();
            d[11] = kind == 0 ? A_LFN : kind == 1 ? A_DIR : kind == 2 ? A_VOL : kind == 3 ? A_HID : 0x20;
            if (kind == 0)
                d[0] = (u8)(pick(2) ? 0x41 : 0x01);
            else if (kind == 4 || !d[0])
                d[0] = 0xE5;
        }
        u8 want[11];
        for (u32 k = 0; k < 11; k++)
            want[k] = k < 8 && k != 4 && k != 0 ? 'A' : letter();
        if (!pick(3))
            want[pick(11)] = '?';
        const u8 attr = pick(2) ? A_HID | A_SYS | A_DIR : 0;
        u32 idx = 0, i = 0;
        for (;;) {
            struct dirent e;
            struct dpos at;
            const int k = fat_dir_next(&vols[0], 0, &idx, want, attr, &e, &at);
            u32 lfn = ~0u;
            for (; i < 64 && dir[i * 32]; i++) {
                const u8 *d = dir + i * 32;
                int same = 1;
                if (d[0] != 0xE5 && (d[11] & 0x3F) == A_LFN) {
                    if (lfn == ~0u || d[0] & 0x40)
                        lfn = i;
                    continue;
                }
                for (u32 c = 0; c < 11; c++)
                    same &= want[c] == '?' || want[c] == d[c];
                if (d[0] != 0xE5 && same && fat_attr_ok(d[11], attr))
                    break;
                lfn = ~0u;
            }
            if (i == 64 || !dir[i * 32]) {
                assert(k == E_NOMORE && idx == i);
                break;
            }
            assert(!k && idx == i + 1 && !memcmp(&e, dir + i * 32, 32));
            assert(at.idx == i && at.off == i % 16 * 32 && at.sec == 3 + i / 16 && at.lfn == (lfn == ~0u ? i : lfn));
            i++;
        }
        assert(!pins);
        bc_drop(0);
    }
}

int main(void)
{
    bc_init();
    for (u32 i = 0; i < sizeof input; i++)
        input[i] = (u8)(i * 23 + (i >> 9));
    check(1, 1, WRITE_BYTES);                 /* successful append */
    check(1, 1, 511);                         /* publish the accepted prefix */
    check(0, 0, 0);                           /* free the whole new chain */
    check(CLUSTER_BYTES, CLUSTER_BYTES, 0);   /* keep the old final cluster */
    check(WRITE_BYTES, 1, 511);               /* failed one-byte extension */
    check(sizeof expected, 1, 511);           /* overwrite, preserve suffix */
    directory();
    table();
    for (u32 bad = 0; bad < 2; bad++) {
        split_entry(341, bad);
        split_entry(682, bad);
    }
    puts("shortwrite: split FAT12 entries, read failures and retry: PASS");
    random_files(16);
    random_files(32);
    names();
    puts("shortwrite: names in a directory: PASS");
    puts("shortwrite: random files on FAT16 and FAT32: PASS");
    puts("shortwrite: append, failed extension, overwrite, unreadable directory and FAT: PASS");
    return 0;
}
