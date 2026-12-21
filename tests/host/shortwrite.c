/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A short write can leave a longer chain than the directory entry. Check
 * both on the memory disk after closing the last handle and dropping cache. */
#define main cachetest_main
#include "cachetest.c"
#undef main

static u16 rd16(const u8 *p) { return p[0] | (u16)p[1] << 8; }
static u32 rd32(const u8 *p) { return rd16(p) | (u32)rd16(p + 2) << 16; }
void fat_stamp(u16 *date, u16 *time) { *date = 2; *time = 3; }
#define fmap_file_changed(f) abort()
/* These tests write an existing node. Creating or renaming one is a bug. */
#define fat_exact_alias(name, ln) (abort(), 0)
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
    puts("shortwrite: append, failed extension and overwrite: PASS");
    return 0;
}
