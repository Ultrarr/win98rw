/* SPDX-License-Identifier: GPL-2.0-or-later
 * VCACHE: the block cache of the installable file systems
 * (docs/cleanroom/ifsmgr.md, part 2). A built-in VxD with Windows 98's
 * device ID (48Bh) and services: file system drivers (CDFS, UDF, VFAT,
 * our test FSD) keep their 4 KiB blocks here under keys of their own,
 * with a discard handler that VCACHE calls before it gives an unheld
 * block to someone else. The kernel's own FAT driver keeps its sectors
 * in its own cache (bcache.c); this one is only for the FSDs.
 *
 * The services and the block handle's public fields are those of the
 * Windows 95/98 DDK (vcache.h, vcache.inc). Buffers are page frames taken
 * when they are first needed, up to a limit (our choice: 64 blocks,
 * SET W98RW_VCACHE=n KiB for another size). */
#include "kernel.h"
#include "vmmint.h"

u32 vxd_call(u32 proc, struct cregs *c);    /* vxdcall.asm */

#define VC_VERSION 0x100
#define VC_OPTIONS 0x03             /* VCache_OPTION_REGEX_SERVICES | _NEWLRU_SERVICES */
#define VC_DEREG 0
#define VC_DISCARD 1
#define VCFB_Create 0x01
#define VCFB_Hold 0x02
#define VCFB_MakeMRU 0x04
#define VCFB_LowPri 0x08
#define VCFB_MustCreate 0x10
#define VCFB_RemoveFromLRU 0x20
#define VCFB_Peek 0x40
#define NSVC 28

/* a block handle: the DDK's public fields first (B_FSKey1 at 08h, B_BufPtr
 * at 10h, seven FSD dwords at 14h, B_Dirty at 32h), then ours */
struct vcb {
    u32 res0, res1;
    u32 key1, key2;
    u32 buf;
    u32 fsd[7];
    u16 res2;
    u8 dirty, pad;
    u8 id;                          /* owner, 0: free */
    u8 inlru;
    u16 holds;
    struct vcb *prev, *next;        /* LRU list: head is the least recently used */
    struct vcb *hnext;              /* hash chain */
};
_Static_assert(__builtin_offsetof(struct vcb, key1) == 0x08, "B_FSKey1");
_Static_assert(__builtin_offsetof(struct vcb, buf) == 0x10, "B_BufPtr");
_Static_assert(__builtin_offsetof(struct vcb, fsd) == 0x14, "B_FSDData");
_Static_assert(__builtin_offsetof(struct vcb, dirty) == 0x32, "B_Dirty");

#define MAX_BLOCKS 1024
#define MAX_FSD 16
#define HASH 64
static struct vcb *blocks;          /* MAX_BLOCKS handles, buffers when first used */
static u32 nblocks, maxblocks;      /* handles with a buffer; the limit */
static struct vcb *lru_head, *lru_tail;
static struct vcb *hash[HASH];
static struct { u32 discard, min, max; u8 used; } fsds[MAX_FSD + 1];
static u32 nfsd;
static u32 vc_tab[NSVC];
struct ddb vcache_ddb = { .req_device = 0x48B, .name = "VCACHE  " };

static u32 hkey(u32 id, u32 k1, u32 k2) { return (id * 31 + k1 * 7 + k2 * 13 + (k1 >> 12)) % HASH; }

static void lru_out(struct vcb *b)
{
    if (!b->inlru)
        return;
    if (b->prev) b->prev->next = b->next; else lru_head = b->next;
    if (b->next) b->next->prev = b->prev; else lru_tail = b->prev;
    b->prev = b->next = NULL;
    b->inlru = 0;
}

static void lru_mru(struct vcb *b)
{
    lru_out(b);
    b->prev = lru_tail;
    b->next = NULL;
    if (lru_tail) lru_tail->next = b; else lru_head = b;
    lru_tail = b;
    b->inlru = 1;
}

static void lru_lru(struct vcb *b)
{
    lru_out(b);
    b->next = lru_head;
    b->prev = NULL;
    if (lru_head) lru_head->prev = b; else lru_tail = b;
    lru_head = b;
    b->inlru = 1;
}

/* the middle of the list (VCache_MakeMedian, a new block's default) */
static void lru_median(struct vcb *b)
{
    lru_out(b);
    u32 n = 0;
    for (struct vcb *x = lru_head; x; x = x->next)
        n++;
    struct vcb *at = lru_head;
    for (u32 i = 0; at && i < n / 2; i++)
        at = at->next;
    if (!at) {
        lru_mru(b);
        return;
    }
    b->next = at;
    b->prev = at->prev;
    if (at->prev) at->prev->next = b; else lru_head = b;
    at->prev = b;
    b->inlru = 1;
}

static void hash_out(struct vcb *b)
{
    struct vcb **p = &hash[hkey(b->id, b->key1, b->key2)];
    while (*p && *p != b)
        p = &(*p)->hnext;
    if (*p)
        *p = b->hnext;
    b->hnext = NULL;
}

static struct vcb *valid(u32 h)
{
    if (!blocks || h < (u32)blocks || h >= (u32)(blocks + maxblocks) || (h - (u32)blocks) % sizeof(struct vcb))
        return NULL;
    struct vcb *b = (struct vcb *)h;
    return b->buf ? b : NULL;
}

static void discard(struct vcb *b, u32 why)
{
    if (!b->id || b->id > MAX_FSD || !fsds[b->id].discard)
        return;
    struct cregs c = { .eax = why, .esi = (u32)b };
    vxd_call(fsds[b->id].discard, &c);
}

/* Drops a block from its owner: free for anyone. The key and the FSD's data
 * are cleared, as on Windows 98 SE: when a volume goes, VFAT frees its
 * blocks and then follows its own list of them until an empty link, for
 * ever if the links are still there. */
static void release(struct vcb *b)
{
    hash_out(b);
    lru_out(b);
    b->id = 0;
    b->holds = 0;
    b->dirty = 0;
    b->key1 = b->key2 = 0;
    memset(b->fsd, 0, sizeof b->fsd);
}

static u32 owned(u32 id)
{
    u32 n = 0;
    for (u32 i = 0; i < nblocks; i++)
        n += blocks[i].id == id;
    return n;
}

/* a block for a new key: a free one, a new page, or the least recently
 * used unheld block (its owner's discard handler runs first). A dirty one
 * is not given away: VFAT's handler only forgets the block, and its data
 * were lost. */
static struct vcb *take(u32 id)
{
    for (u32 i = 0; i < nblocks; i++)
        if (!blocks[i].id)
            return &blocks[i];
    if (nblocks < maxblocks && owned(id) < fsds[id].max) {
        u32 f = frame_alloc();
        if (f) {
            struct vcb *b = &blocks[nblocks++];
            memset(b, 0, sizeof *b);
            b->buf = (u32)P2V(f);
            return b;
        }
    }
    for (struct vcb *b = lru_head; b; b = b->next)
        if (!b->holds && !b->dirty) {
            discard(b, VC_DISCARD);
            if (b->holds || !b->inlru)
                continue;           /* the handler held it or freed it */
            release(b);
            return b;
        }
    return NULL;
}

static void s_get_version(struct sregs *f)
{
    f->eax = VC_VERSION;
    f->ebx = VC_OPTIONS;
    f->eflags &= ~EFL_CF;
}

static void s_register(struct sregs *f)
{
    if (nfsd >= MAX_FSD || !f->esi || f->esi == ~0u) {
        f->eflags |= EFL_CF;
        return;
    }
    u32 id = ++nfsd, min = f->ecx, pct = 100;
    if (f->ecx == ~0u) {
        min = f->edx;
        pct = f->edi && f->edi <= 100 ? f->edi : 100;
    }
    fsds[id].used = 1;
    fsds[id].discard = f->esi;
    fsds[id].min = min;
    fsds[id].max = maxblocks * pct / 100 > min ? maxblocks * pct / 100 : min;
    f->eax = (f->eax & ~0xFFu) | id;
    f->eflags &= ~EFL_CF;
    kprintf("vcache: FSD %u registered (discard handler %p, at least %u blocks)\n", id, f->esi, min);
}

static u32 ah(struct sregs *f) { return (f->eax >> 8) & 0xFF; }

static void s_get_size(struct sregs *f)
{
    u32 id = ah(f);
    f->eax = id && id <= nfsd ? fsds[id].max : nblocks;
    f->edx = maxblocks;
}

static void s_check_avail(struct sregs *f)
{
    u32 n = maxblocks - nblocks;
    for (u32 i = 0; i < nblocks; i++)
        n += !blocks[i].holds;
    SETF(f, EFL_CF, n < f->ecx);
    f->eax = n;
}

static void s_find_block(struct sregs *f)
{
    u32 opt = f->eax & 0xFF, id = ah(f), k1 = f->ebx, k2 = f->edi;
    if (!id || id > nfsd || !blocks) {
        f->esi = 0;
        f->eflags |= EFL_CF;
        return;
    }
    struct vcb *b = hash[hkey(id, k1, k2)];
    while (b && !(b->id == id && b->key1 == k1 && b->key2 == k2))
        b = b->hnext;
    int found = b != NULL;
    if (!b && (opt & VCFB_Create) && (b = take(id)) != NULL) {
        b->id = (u8)id;
        b->key1 = k1;
        b->key2 = k2;
        memset(b->fsd, 0, sizeof b->fsd);
        b->dirty = 0;
        b->holds = 0;
        u32 h = hkey(id, k1, k2);
        b->hnext = hash[h];
        hash[h] = b;
        if (opt & VCFB_MakeMRU)
            lru_mru(b);
        else if (opt & VCFB_LowPri)
            lru_lru(b);
        else
            lru_median(b);
    } else if (b && !(opt & VCFB_Peek) && (opt & VCFB_MakeMRU)) {
        lru_mru(b);
    }
    if (b && !(opt & VCFB_Peek)) {
        if (opt & VCFB_Hold)
            b->holds++;
        if (opt & VCFB_RemoveFromLRU)
            lru_out(b);
    }
    f->esi = (u32)b;
    if (b)
        f->eax = b->buf;
    SETF(f, EFL_CF, !found);
}

static void s_free_block(struct sregs *f)
{
    struct vcb *b = valid(f->esi);
    if (b)
        release(b);
}

static void s_make_mru(struct sregs *f) { struct vcb *b = valid(f->esi); if (b && b->id) lru_mru(b); }
static void s_make_lru(struct sregs *f) { struct vcb *b = valid(f->esi); if (b && b->id) lru_lru(b); }
static void s_make_median(struct sregs *f) { struct vcb *b = valid(f->esi); if (b && b->id) lru_median(b); }
static void s_remove_lru(struct sregs *f) { struct vcb *b = valid(f->esi); if (b) lru_out(b); }

static void s_hold(struct sregs *f)
{
    struct vcb *b = valid(f->esi);
    if (b)
        b->holds++;
}

static void s_unhold(struct sregs *f)
{
    struct vcb *b = valid(f->esi);
    if (b && b->holds)
        b->holds--;
    SETF(f, EFL_ZF, !b || !b->holds);
}

static void s_test_hold(struct sregs *f)
{
    struct vcb *b = valid(f->esi);
    f->eax = b ? b->holds : 0;
    SETF(f, EFL_ZF, !f->eax);
}

/* EDX called for each of the FSD's blocks: ESI the handle, ZF set if it
 * is not held, EBX, ECX, EBP carried from call to call */
static void s_enum(struct sregs *f)
{
    u32 id = ah(f), fn = f->edx;
    struct cregs c = { .eax = f->eax, .ebx = f->ebx, .ecx = f->ecx, .edx = f->edx, .edi = f->edi, .ebp = f->ebp };
    for (u32 i = 0; i < nblocks; i++) {
        if (blocks[i].id != id || !id)
            continue;
        c.esi = (u32)&blocks[i];
        u32 fl = (blocks[i].holds ? 0 : EFL_ZF) | 0x2;
        u32 vxd_call_f(u32 proc, struct cregs *c, u32 eflags);
        vxd_call_f(fn, &c, fl);
    }
    f->ebx = c.ebx;
    f->ecx = c.ecx;
    f->edi = c.edi;
}

static void s_get_stats(struct sregs *f)
{
    f->ebx = 0;
    f->ecx = 0;
    f->edx = blocks && nblocks ? blocks[0].buf : 0;
    f->edi = 0;
}

static void s_deregister(struct sregs *f)
{
    u32 id = ah(f);
    if (!id || id > nfsd)
        return;
    for (u32 i = 0; i < nblocks; i++)
        if (blocks[i].id == id) {
            discard(&blocks[i], VC_DEREG);
            release(&blocks[i]);
        }
    fsds[id].used = 0;
    fsds[id].discard = 0;
}

static void s_swap_buffers(struct sregs *f)
{
    struct vcb *a = valid(f->esi), *b = valid(f->edi);
    if (!a || !b || a->id != b->id || !a->holds || !b->holds) {
        f->eflags |= EFL_CF;
        return;
    }
    u32 t = a->buf;
    a->buf = b->buf;
    b->buf = t;
    f->eflags &= ~EFL_CF;
}

static void s_nc(struct sregs *f) { f->eflags &= ~EFL_CF; }
static void s_zr(struct sregs *f) { f->eflags |= EFL_ZF; }
static void s_nop(struct sregs *f) { (void)f; }
static void s_zero(struct sregs *f) { f->eax = 0; }

/* ------------------------------------------- lookup caches (in memory) */

/* Our choice: the lookup caches live in memory only (no registry copy),
 * up to 8 caches of up to 64 entries, keys up to 64 bytes and data up to
 * 256 bytes. */
#define LC_MAX 8
#define LC_ENT 64
struct lent { u32 used, age, klen, dlen; u8 key[64], data[256]; };
static struct lcache { char name[32]; u32 used, max, clock; struct lent *e; } lcs[LC_MAX];

static int lc_name(const char *a, const char *b)
{
    for (u32 i = 0; i < 31; i++) {
        char x = a[i] >= 'a' && a[i] <= 'z' ? a[i] - 32 : a[i];
        char y = b[i] >= 'a' && b[i] <= 'z' ? b[i] - 32 : b[i];
        if (x != y)
            return 0;
        if (!x)
            return 1;
    }
    return 1;
}

static u32 c_create_lookup(const char *name, u32 max, u32 flags, u32 *ph)
{
    (void)flags;
    if (!name || !ph)
        return 87;                  /* ERROR_INVALID_PARAMETER */
    for (u32 i = 0; i < LC_MAX; i++)
        if (lcs[i].used && lc_name(lcs[i].name, name)) {
            *ph = i + 1;
            return 0;
        }
    for (u32 i = 0; i < LC_MAX; i++)
        if (!lcs[i].used) {
            u32 n = max && max < LC_ENT ? max : LC_ENT;
            lcs[i].e = heap_alloc(n * sizeof(struct lent), 1);
            if (!lcs[i].e)
                return 8;           /* ERROR_NOT_ENOUGH_MEMORY */
            u32 k = 0;
            for (; k < 31 && name[k]; k++)
                lcs[i].name[k] = name[k];
            lcs[i].name[k] = 0;
            lcs[i].used = 1;
            lcs[i].max = n;
            *ph = i + 1;
            return 0;
        }
    return 8;
}

static struct lcache *lc(u32 h) { return h && h <= LC_MAX && lcs[h - 1].used ? &lcs[h - 1] : NULL; }

static u32 c_close_lookup(u32 h) { return lc(h) ? 0 : 6; }

static u32 c_delete_lookup(const char *name)
{
    for (u32 i = 0; i < LC_MAX; i++)
        if (lcs[i].used && name && lc_name(lcs[i].name, name)) {
            heap_free(lcs[i].e);
            memset(&lcs[i], 0, sizeof lcs[i]);
        }
    return 0;
}

static int same(const u8 *a, const u8 *b, u32 n)
{
    while (n--)
        if (*a++ != *b++)
            return 0;
    return 1;
}

static struct lent *lc_find(struct lcache *c, u32 klen, const void *key)
{
    for (u32 i = 0; i < c->max; i++) {
        struct lent *e = &c->e[i];
        if (e->used && e->klen == klen && same(e->key, key, klen))
            return e;
    }
    return NULL;
}

static u32 c_lookup(u32 h, u32 klen, const void *key, u32 *dlen, void *data)
{
    struct lcache *c = lc(h);
    if (!c || !key || !dlen)
        return 87;
    struct lent *e = klen <= 64 ? lc_find(c, klen, key) : NULL;
    if (!e)
        return 2;                   /* ERROR_FILE_NOT_FOUND */
    e->age = ++c->clock;
    if (*dlen < e->dlen) {
        *dlen = e->dlen;
        return 234;                 /* ERROR_MORE_DATA */
    }
    memcpy(data, e->data, e->dlen);
    *dlen = e->dlen;
    return 0;
}

static u32 c_update_lookup(u32 h, u32 klen, const void *key, u32 dlen, const void *data)
{
    struct lcache *c = lc(h);
    if (!c || !key || klen > 64 || dlen > 256)
        return 87;
    struct lent *e = lc_find(c, klen, key);
    if (!e) {
        e = &c->e[0];
        for (u32 i = 0; i < c->max; i++) {
            if (!c->e[i].used) {
                e = &c->e[i];
                break;
            }
            if (c->e[i].age < e->age)
                e = &c->e[i];
        }
        e->used = 1;
        e->klen = klen;
        memcpy(e->key, key, klen);
    }
    e->dlen = dlen;
    memcpy(e->data, data, dlen);
    e->age = ++c->clock;
    return 0;
}

void vcache_services(void)
{
    static const struct builtin_svc s[] = {
        { 0, s_get_version }, { 1, s_register }, { 2, s_get_size }, { 3, s_check_avail },
        { 4, s_find_block }, { 5, s_free_block }, { 6, s_make_mru }, { 7, s_hold }, { 8, s_unhold },
        { 9, s_enum }, { 10, s_nop }, { 11, s_zr }, { 12, s_nop }, { 13, s_test_hold },
        { 14, s_get_stats }, { 15, s_deregister }, { 16, s_nc }, { 17, s_swap_buffers },
        { 18, s_zero }, { 19, s_nop }, { 25, s_make_lru }, { 26, s_remove_lru }, { 27, s_make_median },
    };
    vmm_builtin(&vcache_ddb, vc_tab, NSVC, s, sizeof s / sizeof s[0]);
    vc_tab[20] = (u32)c_create_lookup;
    vc_tab[21] = (u32)c_close_lookup;
    vc_tab[22] = (u32)c_delete_lookup;
    vc_tab[23] = (u32)c_lookup;
    vc_tab[24] = (u32)c_update_lookup;
    vcache_ddb.init_order = 0x10000;
    maxblocks = 64;
    const char *sz = vmm_getenv("W98RW_VCACHE");
    if (sz) {
        u32 kb = 0;
        while (*sz >= '0' && *sz <= '9')
            kb = kb * 10 + (u32)(*sz++ - '0');
        maxblocks = kb / 4 < 8 ? 8 : kb / 4 > MAX_BLOCKS ? MAX_BLOCKS : kb / 4;
        kprintf("vcache: %u KiB from the settings\n", maxblocks * 4);
    }
    blocks = heap_alloc(maxblocks * sizeof(struct vcb), 1);
    if (!blocks)
        maxblocks = 0;
}
