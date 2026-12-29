/* SPDX-License-Identifier: GPL-2.0-or-later
 * FAT12, FAT16 and FAT32 in the kernel (docs/cleanroom/disk.md, "The FAT
 * driver"), from Microsoft's published FAT specification (FAT: General
 * Overview of On-Disk Format, version 1.03): the boot sector's BPB, the
 * file allocation table, 32-byte directory entries, the FAT type decided by
 * the number of clusters alone.
 *
 * Names are the 8.3 names DOS uses, in the 11-byte form of a directory
 * entry, upper case in the DOS code page. Long-name entries (attribute
 * 0Fh) are skipped when listing and removed with the short entry they
 * belong to when a file is deleted or renamed. Long-name calls store
 * a VFAT entry sequence. All accesses use the disk cache (bcache.c). */
#include "kernel.h"
#include "kfs.h"

struct vol vols[FAT_MAX_VOL];
u32 nvols;
u8 kfs_upcase[128];                 /* 80h..FFh of the DOS code page (kfs.c) */

static void wr32(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }

/* the copies of the FAT that are written */
static u32 fat_copies(const struct vol *v) { return v->mirror ? v->nfats : 1; }

/* FAT16/32: entries in a sector */
static u32 fat_per(const struct vol *v) { return v->type == 16 ? 256 : 128; }

/* directory dir's first cluster (0: the root), 0 for the root of FAT12/16 */
static u32 dir_first(const struct vol *v, u32 dir) { return dir ? dir : v->rootclus; }

/* tells one disk's volume from another's (the serial number is in it) */
u32 fat_bootsum(const u8 *sector)
{
    u32 sum = 1;
    for (u32 i = 12; i < 512; i += 4)   /* not the OEM name: Windows writes its volume tracking number there */
        sum = (sum << 1 | sum >> 31) + rd32(sector + i);
    return sum ? sum : 1;
}

COLD int fat_mount(u32 dev, u32 start, u32 sectors, struct vol *v)
{
    fat_walk_forget();
    struct bcb *b = bc_get(dev, start, 0);
    if (!b)
        return -1;
    const u8 *s = b->data;
    u32 bps = rd16(s + 11), spc = s[13], res = rd16(s + 14), nf = s[16], rootn = rd16(s + 17);
    u32 tot = rd16(s + 19), fsz = rd16(s + 22);
    if (!tot)
        tot = rd32(s + 32);
    int f32 = !fsz;
    if (f32)
        fsz = rd32(s + 36);
    int ok = bps == 512 && spc && !(spc & (spc - 1)) && res && nf && nf <= 2 && fsz &&
             tot && tot <= sectors && (s[510] == 0x55 && s[511] == 0xAA);
    if (!ok)
        goto bad;
    memset(v, 0, sizeof *v);
    v->dev = dev;
    v->start = start;
    v->sectors = tot;
    v->spc = spc;
    while ((1u << v->shift) < spc)
        v->shift++;
    v->nfats = nf;
    v->fatsz = fsz;
    v->fat = start + res;
    v->media = s[21];
    u32 rootsec = (rootn * 32 + 511) / 512;
    v->root = v->fat + nf * fsz;
    v->rootn = rootn;
    v->data = v->root + rootsec;
    if (v->data >= start + tot)
        goto bad;
    v->nclus = (start + tot - v->data) >> v->shift;
    v->bootsum = fat_bootsum(s);
    v->type = v->nclus < 4085 ? 12 : v->nclus < 65525 ? 16 : 32;
    v->mirror = 1;
    v->freec = ~0u;
    v->hint = 2;
    if (f32 != (v->type == 32) || (f32 && rootn))
        goto bad;
    if (f32) {
        v->rootclus = rd32(s + 44);
        u16 ext = rd16(s + 40);
        if (ext & 0x80) {           /* only the active FAT (bits 0-3) is kept */
            v->mirror = 0;
            v->fat += (ext & 15) * fsz;
        }
        u32 fi = rd16(s + 48);
        if (fi && fi != 0xFFFF && fi < res)
            v->fsinfo = start + fi;
        v->serial = s[66] == 0x29 ? rd32(s + 67) : 0;
    } else
        v->serial = s[38] == 0x29 ? rd32(s + 39) : 0;
    if (s[f32 ? 66 : 38] == 0x29)
        memcpy(v->label, s + (f32 ? 71 : 43), 11);
    bc_put(b);
    u32 maxfat = v->type == 12 ? (v->nclus + 2) * 3 / 2 : (v->nclus + 2) * (v->type / 8);
    if (maxfat > fsz * 512)
        return -1;                  /* the FAT cannot hold every cluster */
    if (v->fsinfo) {
        struct bcb *i = bc_get(dev, v->fsinfo, 0);
        if (i && rd32(i->data) == 0x41615252 && rd32(i->data + 484) == 0x61417272) {
            u32 fc = rd32(i->data + 488), nx = rd32(i->data + 492);
            if (fc <= v->nclus)
                v->freec = fc;
            if (nx >= 2 && nx < v->nclus + 2)
                v->hint = nx;
        } else
            v->fsinfo = 0;
        bc_put(i);
    }
    return 0;
bad:
    bc_put(b);
    return -1;
}

/* ------------------------------------------------------------- the FAT */

int fat_is_eoc(const struct vol *v, u32 c)
{
    return c < 2 || c >= v->nclus + 2;
}

u32 fat_sector(const struct vol *v, u32 clus)
{
    return v->data + ((clus - 2) << v->shift);
}

static u32 fat_off(const struct vol *v, u32 c)
{
    return v->type == 12 ? c + c / 2 : c * (v->type / 8);
}

u32 fat_get(struct vol *v, u32 c)
{
    if (fat_is_eoc(v, c))
        return 0x0FFFFFFF;
    u32 off = fat_off(v, c), sec = v->fat + off / 512;
    off %= 512;
    struct bcb *b = bc_get(v->dev, sec, 7);
    if (!b)
        return FAT_NOREAD;
    u32 val;
    if (v->type == 12) {
        u32 lo = b->data[off], hi;
        if (off == 511) {
            struct bcb *n = bc_get(v->dev, sec + 1, 7);
            if (!n) {
                bc_put(b);
                return FAT_NOREAD;
            }
            hi = n->data[0];
            bc_put(n);
        } else
            hi = b->data[off + 1];
        val = lo | hi << 8;
        val = (c & 1) ? val >> 4 : val & 0xFFF;
        if (val >= 0xFF7)
            val = 0x0FFFFFFF;
    } else if (v->type == 16) {
        val = rd16(b->data + off);
        if (val >= 0xFFF7)
            val = 0x0FFFFFFF;
    } else {
        val = rd32(b->data + off) & 0x0FFFFFFF;
        if (val >= 0x0FFFFFF7)
            val = 0x0FFFFFFF;
    }
    bc_put(b);
    return val;
}

/* Sector s of copy i of the FAT, about to be changed. A copy past the first
 * is not read for that: it gets what the first one holds, as DOS writes the
 * same sector to every copy. A read would cost a seek for each sector, and
 * the others would wait for it. */
static __attribute__((noinline)) struct bcb *copy_new(struct vol *v, u32 lba, u32 s)
{
    struct bcb *b, *a = bc_get(v->dev, v->fat + s, 7);
    if (!a)
        return NULL;
    if (!(b = bc_find(v->dev, lba)) && (b = bc_new_table(v->dev, lba))) {   /* found: read ahead just now */
        memcpy(b->data, a->data, 512);
        bc_dirty(b);
    }
    bc_put(a);
    return b;
}

static inline struct bcb *fat_copy_sector(struct vol *v, u32 i, u32 s)
{
    if (!i)
        return bc_get(v->dev, v->fat + s, 7);
    u32 lba = v->fat + i * v->fatsz + s;
    struct bcb *b = bc_find(v->dev, lba);
    return b ? b : copy_new(v, lba, s);
}

/* copy i of the FAT; *old (FAT16/32) gets
 * what the entry held */
static int fat_set1(struct vol *v, u32 i, u32 c, u32 val, u32 *old)
{
    u32 off = fat_off(v, c), s = off / 512;
    off %= 512;
    struct bcb *b = fat_copy_sector(v, i, s);
    if (!b)
        return -1;
    if (v->type == 12) {
        val &= 0xFFF;
        struct bcb *n = NULL;
        u8 *hi;
        if (off == 511) {
            n = fat_copy_sector(v, i, s + 1);
            if (!n) {
                bc_put(b);
                return -1;
            }
            hi = &n->data[0];
        } else
            hi = &b->data[off + 1];
        u8 *lo = &b->data[off];
        if (c & 1) {
            *lo = (u8)((*lo & 0x0F) | (val << 4));
            *hi = (u8)(val >> 4);
        } else {
            *lo = (u8)val;
            *hi = (u8)((*hi & 0xF0) | (val >> 8));
        }
        if (n) {
            bc_dirty(n);
            bc_put(n);
        }
    } else if (v->type == 16) {
        if (old)
            *old = rd16(b->data + off);
        b->data[off] = (u8)val;
        b->data[off + 1] = (u8)(val >> 8);
    } else {
        u32 was = rd32(b->data + off);
        if (old)
            *old = was & 0x0FFFFFFF;
        wr32(b->data + off, (was & 0xF0000000u) | (val & 0x0FFFFFFF));
    }
    bc_dirty(b);
    bc_put(b);
    return 0;
}

int fat_set(struct vol *v, u32 c, u32 val)
{
    if (fat_is_eoc(v, c))
        return -1;
    if (val == 0x0FFFFFFF)
        val = v->type == 12 ? 0xFFF : v->type == 16 ? 0xFFFF : 0x0FFFFFFF;
    /* the old value (for the free count) comes from the first copy as it
     * is written, except on FAT12, where entries share bytes */
    u32 old = v->type == 12 ? fat_get(v, c) : 0;
    fat_walk_forget();
    /* the first copy last: if another one fails, the chain that counts is
     * as it was */
    for (u32 i = fat_copies(v); i-- > 0;)
        if (fat_set1(v, i, c, val, i || v->type == 12 ? NULL : &old))
            return -1;
    if (v->freec != ~0u) {
        if (!old && val) v->freec--;
        else if (old && !val) v->freec++;
        v->fsinfo_dirty = 1;
    }
    return 0;
}

/* How far fat_free has counted: a call given up for the disk (kio.c) goes
 * on from there. Any change of a FAT starts it again (fat_walk_forget). */
static struct { struct vol *v; u32 c, n; } freecnt;
#define COUNT_AHEAD 63                  /* sectors of the FAT read after a missing one (32 KiB in all) */

/* The free clusters, counted once if the volume does not say. During a
 * probe a sector that is not in the cache ends the call: the answer
 * means nothing then. */
u32 fat_free(struct vol *v) { return fat_count_free(v, ~0u) ? 0 : v->freec; }

/* The same for at most about max_ms: 1 if there is more to count. */
int fat_count_free(struct vol *v, u32 max_ms)
{
    if (v->freec != ~0u)
        return 0;
    u32 n = 0, c = 2, end = v->nclus + 2, t0 = vtd_ms();
    if (freecnt.v == v)
        c = freecnt.c, n = freecnt.n;
    while (c < end) {
        u32 off = fat_off(v, c), s = off / 512, left = v->fatsz - 1 - s;
        struct bcb *b = bc_get(v->dev, v->fat + s, left < COUNT_AHEAD ? left : COUNT_AHEAD);
        int more = !b && kio_probing;
        if (!more && v->type == 12) {
            for (bc_put(b); c < end && fat_off(v, c) / 512 == s; c++) {
                u32 val = fat_get(v, c);    /* it may go on in the next sector */
                more = val == FAT_NOREAD && kio_probing;
                if (more)
                    break;
                n += !val;
            }
        } else if (!more) {         /* a sector that cannot be read has no free ones */
            u32 k = (512 - off % 512) / (v->type / 8);
            if (k > end - c)
                k = end - c;
            c += k;
            if (b && v->type == 16)
                for (const u16 *e = (const u16 *)(b->data + off % 512); k--; e++)
                    n += !*e;
            else if (b)
                for (const u32 *e = (const u32 *)(b->data + off % 512); k--; e++)
                    n += !(*e & 0x0FFFFFFF);
            bc_put(b);
        }
        if (more || (c < end && max_ms != ~0u && vtd_ms() - t0 >= max_ms)) {
            freecnt.v = v;
            freecnt.c = c;
            freecnt.n = n;
            return 1;
        }
    }
    freecnt.v = NULL;
    v->freec = n;
    return 0;
}

static int free_chain_fast(struct vol *v, u32 c);

static int lost_chain(u32 c)
{
    kprintf("fat: the chain at cluster %u could not be freed\n", c);
    return -1;
}

/* Callers unlink the chain first: one freed in part must not be reached
 * from a file, as its clusters may go to another. What stays allocated
 * is space lost until a disk check. */
int fat_free_chain(struct vol *v, u32 c)
{
    if (v->type != 12)
        return free_chain_fast(v, c) ? lost_chain(c) : 0;
    u32 guard = v->nclus + 1;
    while (!fat_is_eoc(v, c) && guard--) {
        u32 n = fat_get(v, c);
        if (n == FAT_NOREAD || fat_set(v, c, 0))
            return lost_chain(c);
        if (c < v->hint)
            v->hint = c;
        c = n;
    }
    return 0;
}

/* a cluster linked after prev (0: a new chain); 0 if the volume is full */
static u32 fat_alloc(struct vol *v, u32 prev)
{
    if (v->freec == 0)
        return 0;
    u32 n = v->nclus, c = v->hint;
    if (prev && prev + 1 < v->nclus + 2)
        c = prev + 1;               /* right after the file's last cluster, if free */
    for (u32 i = 0; i < n; i++, c++) {
        if (c >= v->nclus + 2)
            c = 2;
        if (fat_get(v, c))
            continue;
        if (fat_set(v, c, 0x0FFFFFFF))
            return 0;
        if (prev && fat_set(v, prev, c)) {
            fat_set(v, c, 0);
            return 0;
        }
        v->hint = c + 1;
        v->fsinfo_dirty = 1;
        return c;
    }
    v->freec = 0;
    return 0;
}

/* FAT16/32: a sector of one FAT copy, kept while consecutive entries are
 * in it, so a run of clusters costs one cache lookup per sector. Who
 * changes an entry sets mod; the sector is marked changed once, when the
 * cursor leaves it (it is pinned until then). */
struct fcur { struct bcb *b; u32 sec, copy; int mod; };

static void fcur_put(struct fcur *k)
{
    if (k->mod)
        bc_dirty(k->b);
    bc_put(k->b);
    k->b = NULL;
    k->mod = 0;
}

static inline __attribute__((always_inline)) u8 *fcur_at(struct vol *v, struct fcur *k, u32 copy, u32 c)
{
    u32 off = v->type == 16 ? c * 2 : c * 4, sec = off / 512;
    if (!k->b || k->sec != sec || k->copy != copy) {
        fcur_put(k);
        k->b = fat_copy_sector(v, copy, sec);
        k->sec = sec;
        k->copy = copy;
        if (!k->b)
            return NULL;
    }
    return k->b->data + off % 512;
}

static u32 fcur_get(struct vol *v, struct fcur *k, u32 c)
{
    u8 *e = fcur_at(v, k, 0, c);
    if (!e)
        return 0x0FFFFFFF;
    return v->type == 16 ? rd16(e) : rd32(e) & 0x0FFFFFFF;
}

/* how many entries from c on lie in the sector that holds c's, at most max */
static u32 fcur_span(const struct vol *v, u32 c, u32 max)
{
    u32 per = fat_per(v), n = per - (c & (per - 1));
    return n < max ? n : max;
}

/* how many clusters from c on are free, at most max */
static u32 free_from(struct vol *v, struct fcur *k, u32 c, u32 max)
{
    u32 n = 0;
    while (n < max) {
        u8 *p = fcur_at(v, k, 0, c + n);
        if (!p)
            break;                  /* cannot be read: not free */
        u32 i = 0, m = fcur_span(v, c + n, max - n);
        if (v->type == 16)
            for (const u16 *e = (const u16 *)p; i < m && !e[i]; i++)
                ;
        else
            for (const u32 *e = (const u32 *)p; i < m && !(e[i] & 0x0FFFFFFF); i++)
                ;
        n += i;
        if (i < m)
            break;
    }
    return n;
}

/* clusters c..c+n-1 become a chain in every copy (the last one its end) */
static int chain_run(struct vol *v, u32 c, u32 n)
{
    for (u32 i = 0; i < fat_copies(v); i++) {
        struct fcur k = { NULL, 0, 0, 0 };
        for (u32 j = 0; j < n;) {
            u8 *p = fcur_at(v, &k, i, c + j);
            if (!p)
                return -1;
            u32 m = fcur_span(v, c + j, n - j), last = j + m == n, next = c + j + 1;
            j += m;
            m -= last;
            if (v->type == 16) {
                u16 *e = (u16 *)p;
                for (; m; m--)
                    *e++ = (u16)next++;
                if (last)
                    *e = 0xFFFF;
            } else {
                u32 *e = (u32 *)p;
                for (; m; m--, e++)
                    *e = (*e & 0xF0000000u) | next++;
                if (last)
                    *e |= 0x0FFFFFFF;
            }
            k.mod = 1;
        }
        fcur_put(&k);
    }
    return 0;
}

/* The same for the clusters c..c+n-1 and the link to them from prev, the
 * cluster in front of c, where all of it is in one sector of the FAT: a
 * file that grows, mostly. One look at the sector per copy, the first copy
 * last, so if one fails the chain that counts is as it was. 1 done, 0 not
 * so: chain_run and fat_set do it, over whatever is there by then. */
static int chain_on(struct vol *v, u32 prev, u32 c, u32 n)
{
    u32 per = fat_per(v), at = prev % per;
    if (!prev || prev + 1 != c || at + n >= per)
        return 0;
    for (u32 i = fat_copies(v); i-- > 0;) {
        struct bcb *b = fat_copy_sector(v, i, prev / per);
        if (!b)
            return 0;
        if (v->type == 16) {
            u16 *e = (u16 *)b->data + at;
            for (u32 j = 0; j < n; j++)
                *e++ = (u16)(c + j);
            *e = 0xFFFF;
        } else {
            u32 *e = (u32 *)b->data + at;
            for (u32 j = 0; j < n; j++, e++)
                *e = (*e & 0xF0000000u) | (c + j);
            *e |= 0x0FFFFFFF;
        }
        bc_dirty(b);
        bc_put(b);
    }
    return 1;
}

/* Up to want free clusters that follow each other on the disk, linked
 * after prev (0: a new chain): the first of them, *got how many; 0 if the
 * disk is full. A file that grows by more than a cluster at a time gets
 * them in one pass over the FAT instead of one cluster at a time. */
u32 fat_alloc_run(struct vol *v, u32 prev, u32 want, u32 *got)
{
    *got = 0;
    if (v->type == 12 || want <= 1) {
        u32 c = fat_alloc(v, prev);
        *got = c ? 1 : 0;
        return c;
    }
    if (v->freec == 0)
        return 0;
    u32 end = v->nclus + 2, c = v->hint, n = 1;
    if (prev && prev + 1 < end)
        c = prev + 1;
    struct fcur k = { NULL, 0, 0, 0 };
    u32 i;
    for (i = 0; i < v->nclus; i++, c++) {
        if (c >= end)
            c = 2;
        if (!fcur_get(v, &k, c))
            break;
    }
    if (i == v->nclus) {
        fcur_put(&k);
        v->freec = 0;
        return 0;
    }
    n += free_from(v, &k, c + 1, want - 1 < end - c - 1 ? want - 1 : end - c - 1);
    fcur_put(&k);
    fat_walk_forget();
    if (!chain_on(v, prev, c, n) && (chain_run(v, c, n) || (prev && fat_set(v, prev, c)))) {
        fat_free_chain(v, c);
        return 0;
    }
    if (v->freec != ~0u)
        v->freec = v->freec > n ? v->freec - n : 0;
    v->hint = c + n;
    v->fsinfo_dirty = 1;
    *got = n;
    return c;
}

/* fat_free_chain on FAT16/32: the copies past the first are cleared
 * while the first still holds the links, then the first; a cursor per
 * copy, so a long chain costs one cache lookup per FAT sector */
static int free_chain_fast(struct vol *v, u32 first)
{
    u32 nf = fat_copies(v), freed = 0;
    fat_walk_forget();
    for (u32 i = nf; i-- > 0;) {
        struct fcur rk = { NULL, 0, 0, 0 }, wk = { NULL, 0, 0, 0 };
        u32 c = first, guard = v->nclus + 1;
        freed = 0;
        while (!fat_is_eoc(v, c) && guard--) {
            u32 n = fcur_get(v, &rk, c);
            u8 *e = i ? fcur_at(v, &wk, i, c) : rk.b ? rk.b->data + fat_off(v, c) % 512 : NULL;
            if (!e) {
                fcur_put(&rk);
                fcur_put(&wk);
                return -1;
            }
            if (v->type == 16) {
                e[0] = e[1] = 0;
            } else
                wr32(e, rd32(e) & 0xF0000000u);
            (i ? &wk : &rk)->mod = 1;
            if (c < v->hint)
                v->hint = c;
            freed++;
            c = n >= 0x0FFFFFF7 || (v->type == 16 && n >= 0xFFF7) ? 0x0FFFFFFF : n;
        }
        fcur_put(&rk);
        fcur_put(&wk);
    }
    if (v->freec != ~0u && freed) {
        v->freec += freed;
        v->fsinfo_dirty = 1;
    }
    return 0;
}

/* For kio.c's probes, which change nothing: the FAT that an operation will
 * read is looked at, a missing sector is noted. A chain that is to be freed,
 * from c on. */
void fat_chain_ahead(struct vol *v, u32 c)
{
    u32 guard = v->nclus + 1;
    if (v->type == 12) {
        while (!fat_is_eoc(v, c) && guard-- && !kio_missing.n)
            c = fat_get(v, c);
        return;
    }
    u32 shift = v->type == 16 ? 8 : 7, in = (1u << shift) - 1, end = v->nclus + 2;
    while (!fat_is_eoc(v, c) && guard && !kio_missing.n) {
        u32 s = c >> shift;
        struct bcb *b = bc_get(v->dev, v->fat + s, 7);
        if (!b)
            return;
        do                          /* few instructions a cluster: every file deleted is walked */
            c = shift == 8 ? ((const u16 *)b->data)[c & in] : ((const u32 *)b->data)[c & in] & 0x0FFFFFFF;
        while (c >> shift == s && c < end && --guard);
        bc_put(b);
        guard -= guard != 0;
    }
}

/* want clusters that are to be added after cluster prev (0: a new chain) */
void fat_alloc_ahead(struct vol *v, u32 prev, u32 want)
{
    u32 end = v->nclus + 2, c = prev && prev + 1 < end ? prev + 1 : v->hint;
    if (prev)
        fat_get(v, prev);
    if (!v->freec)
        return;
    if (v->type == 12) {
        for (u32 i = 0; i < v->nclus && want && !kio_missing.n; i++, c++) {
            if (c >= end)
                c = 2;
            want -= !fat_get(v, c);
        }
        return;
    }
    struct fcur k = { NULL, 0, 0, 0 };
    for (u32 i = 0; i < v->nclus && want && !kio_missing.n; c++, i++) {
        if (c >= end)
            c = 2;
        if (!fcur_get(v, &k, c)) {
            u32 n = free_from(v, &k, c, want < end - c ? want : end - c);
            if (!n)
                break;
            want -= n;
            c += n - 1;
            i += n - 1;
        }
    }
    fcur_put(&k);
}

int fat_flush_info(struct vol *v)
{
    if (!v->fsinfo || !v->fsinfo_dirty)
        return 0;
    struct bcb *b = bc_get(v->dev, v->fsinfo, 0);
    if (!b)
        return -1;
    if (v->freec != ~0u)
        wr32(b->data + 488, v->freec);
    wr32(b->data + 492, v->hint);
    bc_dirty(b);
    bc_put(b);
    v->fsinfo_dirty = 0;
    return 0;
}

/* --------------------------------------------------------- directories */


/* the k-th cluster of a chain from c; the last walk is remembered */
static struct { struct vol *v; u32 first, k, c; } walk;
static u32 chain_unread;            /* times a chain ended only because its FAT could not be read */

static u32 chain_nth(struct vol *v, u32 first, u32 k)
{
    u32 c = first, i = 0;
    if (walk.v == v && walk.first == first && walk.k <= k) {
        c = walk.c;
        i = walk.k;
    }
    for (; i < k && !fat_is_eoc(v, c); i++)
        c = fat_get(v, c);
    if (fat_is_eoc(v, c)) {
        chain_unread += c == FAT_NOREAD;
        return 0;
    }
    walk.v = v;
    walk.first = first;
    walk.k = k;
    walk.c = c;
    return c;
}

/* Where the last names that fat_lookup was asked for are, or that they are
 * not: a program's start looks for the same DLLs in the same directories
 * again and again, and a directory may be long. Whatever adds a name, takes
 * one away or changes a FAT makes all of it old (names_now). */
#define NAMES 64
static struct fname {
    u32 now;
    const struct vol *v;
    u32 dir;
    u32 name[3];                    /* the 11 characters, the 8th twice */
    struct dpos pos;                /* sec 0: no such name */
} known[NAMES];
static u32 names_now = 1;

static void names_forget(void) { names_now++; }

void fat_walk_forget(void)
{
    walk.v = NULL;
    freecnt.v = NULL;
    names_forget();
}

/* where entry idx of directory dir is: 0, 1 past its end, -1 on error */
static int dir_pos(struct vol *v, u32 dir, u32 idx, struct dpos *p)
{
    p->clus = dir;
    p->idx = idx;
    p->lfn = idx;
    p->off = (idx % 16) * 32;
    if (!dir && v->type != 32) {
        if (idx >= v->rootn)
            return 1;
        p->sec = v->root + idx / 16;
        return 0;
    }
    u32 first = dir_first(v, dir);
    if (idx >= 65536)
        return 1;                   /* a directory has at most 65536 entries */
    u32 c = chain_nth(v, first, idx / 16 >> v->shift);
    if (!c)
        return 1;
    p->sec = fat_sector(v, c) + (idx / 16 & (v->spc - 1));
    return 0;
}

static u32 sectors_left(const struct vol *v, const struct dpos *p)
{
    if (!p->clus && v->type != 32)
        return v->root + (v->rootn + 15) / 16 - p->sec - 1;
    return v->spc - 1 - (p->idx / 16 & (v->spc - 1));
}

int fat_get_dirent(struct vol *v, const struct dpos *pos, struct dirent *e)
{
    struct bcb *b = bc_get(v->dev, pos->sec, 0);
    if (!b)
        return E_GEN;
    memcpy(e, b->data + pos->off, 32);
    bc_put(b);
    if (e->name[0] == 0x05)
        e->name[0] = 0xE5;
    return 0;
}

int fat_put_dirent(struct vol *v, const struct dpos *pos, const struct dirent *e)
{
    struct bcb *b = bc_get(v->dev, pos->sec, 0);
    if (!b)
        return E_GEN;
    memcpy(b->data + pos->off, e, 32);
    if (b->data[pos->off] == 0xE5)
        b->data[pos->off] = 0x05;
    bc_dirty(b);
    bc_put(b);
    return 0;
}

int fat_wild(const u8 *pat)
{
    for (u32 i = 0; i < 11; i++)
        if (pat[i] == '?')
            return 1;
    return 0;
}

/* The next entry from *idx on that matches pat (11 bytes, '?' wild) and
 * the search attributes; *idx is then past it. E_NOMORE at the end. */
int fat_dir_next(struct vol *v, u32 dir, u32 *idx, const u8 *pat, u8 attr, struct dirent *e, struct dpos *pos)
{
    struct bcb *b = NULL;
    u32 lfn = ~0u;
    struct dpos p;
    const u32 mid = *(const u32 *)(pat + 4);    /* a name without '?' in the middle: this must be there */
    const int plain = pat[4] != '?' && pat[5] != '?' && pat[6] != '?' && pat[7] != '?';
    for (u32 i = *idx;; i++) {
        if (i == *idx || !(i % 16)) {
            /* a new sector: where it is (the chain is walked once) */
            int k = dir_pos(v, dir, i, &p);
            if (k) {
                bc_put(b);
                *idx = i;
                return k < 0 ? E_GEN : E_NOMORE;
            }
        } else {
            p.idx = p.lfn = i;
            p.off += 32;
        }
        if (!b || b->lba != p.sec) {
            bc_put(b);
            b = bc_get(v->dev, p.sec, sectors_left(v, &p));
            if (!b) {
                *idx = i;
                return E_GEN;
            }
        }
        const u8 *d = b->data + p.off;
        if (plain) {                /* past the other names of this sector */
            const u8 *const from = d, *const last = b->data + 15 * 32;
            while (*(const u32 *)(d + 4) != mid && d < last && d[0] && (d[11] & 0x3F) != A_LFN)
                d += 32;
            if (d != from) {
                i += (u32)(d - from) / 32;
                p.idx = p.lfn = i;
                p.off += (u32)(d - from);
                lfn = ~0u;
            }
        }
        if (!d[0]) {
            bc_put(b);
            *idx = i;               /* stays at the end */
            return E_NOMORE;
        }
        if (d[0] == 0xE5) {
            lfn = ~0u;
            continue;
        }
        if ((d[11] & 0x3F) == A_LFN) {
            if (lfn == ~0u || (d[0] & 0x40))
                lfn = i;            /* a run starts with its last part */
            continue;
        }
        u32 start = lfn == ~0u ? i : lfn;
        lfn = ~0u;
        /* the name is compared where it lies: most entries are not it */
        if (pat[0] != '?' && pat[0] != (d[0] == 0x05 ? 0xE5 : d[0]))
            continue;
        if (!fat_attr_ok(d[11], attr) || !fat_match(pat + 1, d + 1, 10))
            continue;
        memcpy(e, d, 32);
        if (e->name[0] == 0x05)
            e->name[0] = 0xE5;
        bc_put(b);
        *pos = p;
        pos->lfn = start;
        *idx = i + 1;
        return 0;
    }
}

/* an entry by its exact name (any attribute but the volume label) */
int fat_lookup(struct vol *v, u32 dir, const u8 *name, struct dirent *e, struct dpos *pos)
{
    const u8 any = A_HID | A_SYS | A_DIR;
    const u32 w0 = rd32(name), w1 = rd32(name + 4), w2 = rd32(name + 7);
    u32 h = w0 ^ w1 ^ w2 ^ dir;
    h ^= h >> 16;
    h ^= h >> 8;
    struct fname *f = &known[h % NAMES];
    if (f->now == names_now && f->dir == dir && f->v == v && f->name[0] == w0 && f->name[1] == w1 && f->name[2] == w2) {
        if (!f->pos.sec)
            return E_FNF;
        struct bcb *b = bc_find(v->dev, f->pos.sec);
        if (b) {
            memcpy(e, b->data + f->pos.off, 32);
            bc_put(b);
            if (e->name[0] == 0x05)
                e->name[0] = 0xE5;
            if (fat_attr_ok(e->attr, any) && fat_match(name, e->name, 11)) {
                *pos = f->pos;
                return 0;
            }
        }
    }
    u32 idx = 0, unread = chain_unread;
    int k = fat_dir_next(v, dir, &idx, name, any, e, pos);
    if (k == E_NOMORE)
        k = E_FNF;
    if (!k || (k == E_FNF && unread == chain_unread)) {
        *f = (struct fname){ names_now, v, dir, { w0, w1, w2 }, { 0 } };
        if (!k)
            f->pos = *pos;
    }
    return k;
}

/* the directory reached through the first depth components of p:
 * E_PNF if one is missing or not a directory */
int fat_walk(struct vol *v, const struct path *p, u32 depth, u32 *clus)
{
    u32 c = 0;
    for (u32 i = 0; i < depth; i++) {
        struct dirent e;
        struct dpos pos;
        int k = fat_lookup(v, c, p->c[i], &e, &pos);
        if (k)
            return k == E_FNF ? E_PNF : k;
        if (!(e.attr & A_DIR))
            return E_PNF;
        c = dent_clus(&e, v);
        if (c == v->rootclus && v->type == 32)
            c = 0;
    }
    *clus = c;
    return 0;
}

static int zero_cluster(struct vol *v, u32 c)
{
    u32 s = fat_sector(v, c);
    for (u32 i = 0; i < v->spc; i++) {
        struct bcb *b = bc_new(v->dev, s + i);
        if (!b)
            return -1;
        memset(b->data, 0, 512);
        bc_dirty(b);
        bc_put(b);
    }
    return 0;
}

/* n free entries in a row in dir, which grows by a cluster at a time if
 * it has to; pos: the first of them */
static int free_run(struct vol *v, u32 dir, u32 n, struct dpos *pos)
{
    struct bcb *b = NULL;
    u32 start = 0, run = 0;
    for (u32 i = 0;;) {
        struct dpos p;
        int k = dir_pos(v, dir, i, &p);
        if (k < 0) {
            bc_put(b);
            return E_GEN;
        }
        if (k) {
            bc_put(b);
            b = NULL;
            if (!dir && v->type != 32)
                return E_DIRFULL;   /* the root of FAT12/16 is full */
            u32 first = dir_first(v, dir), last = first, guard = v->nclus;
            for (u32 nx; guard-- && !fat_is_eoc(v, nx = fat_get(v, last)); last = nx)
                ;
            if (fat_get(v, last) == FAT_NOREAD)
                return E_GEN;       /* not the end: linking here would cut the rest off */
            u32 c = fat_alloc(v, last);
            if (!c)
                return E_DIRFULL;
            fat_walk_forget();
            if (zero_cluster(v, c))
                return E_GEN;
            continue;               /* entry i is there now */
        }
        if (!b || b->lba != p.sec) {
            bc_put(b);
            b = bc_get(v->dev, p.sec, sectors_left(v, &p));
            if (!b)
                return E_GEN;
        }
        u8 c0 = b->data[p.off];
        if (!c0 || c0 == 0xE5) {
            if (!run++)
                start = i;
            if (run == n) {
                bc_put(b);
                return dir_pos(v, dir, start, pos) ? E_GEN : 0;
            }
        } else
            run = 0;
        i++;
    }
}

static int free_slot(struct vol *v, u32 dir, struct dpos *pos) { return free_run(v, dir, 1, pos); }

/* ------------------------------------------------------- long names
 * VFAT long names (Microsoft's FAT specification, "FAT Long Directory
 * Entries"): 13 UCS-2 characters per entry in front of the 8.3 entry,
 * the last part first (its number with bit 40h), each with the checksum
 * of the 8.3 name. The caller gives the basis of the 8.3 name (its
 * "Basis-Name Generation"); the numeric tail ~n that makes it unique in
 * the directory is added here. */

/* where the characters are in an entry */
static const u8 lfn_at[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };

static u8 sum83(const u8 *n)
{
    u8 s = 0;
    for (u32 i = 0; i < 11; i++)
        s = (u8)(((s & 1) << 7) + (s >> 1) + n[i]);
    return s;
}

/* basis "LONGNAMETXT" -> the first free of "LONGNA~1TXT", "LONGNA~2TXT", ... */
static COLD int short_tail(struct vol *v, u32 dir, u8 *nm)
{
    u32 bl = 8;
    while (bl && nm[bl - 1] == ' ')
        bl--;
    for (u32 t = 1; t < 1000000; t++) {
        u8 dg[8], c[11];
        u32 dl = 0;
        for (u32 x = t; x; x /= 10)
            dg[dl++] = (u8)('0' + x % 10);
        u32 keep = bl < 7 - dl ? bl : 7 - dl;
        memset(c, ' ', 8);
        memcpy(c, nm, keep);
        c[keep] = '~';
        for (u32 i = 0; i < dl; i++)
            c[keep + 1 + i] = dg[dl - 1 - i];
        memcpy(c + 8, nm + 8, 3);
        struct dirent e;
        struct dpos p;
        int k = fat_lookup(v, dir, c, &e, &p);
        if (k == E_FNF) {
            memcpy(nm, c, 11);
            return 0;
        }
        if (k)
            return k;
    }
    return E_ACC;
}

/* The long name of the entry at pos (e its 8.3 entry): the long name
 * entries from pos->lfn to the entry, last part first, numbered down to
 * 1, each with the checksum of e's name. 0 and *ln, or E_FNF when there
 * is none or the run is broken (the entry then has only its 8.3 name). */
int fat_long_name(struct vol *v, const struct dpos *pos, const struct dirent *e, struct lname *ln)
{
    u32 n = pos->idx - pos->lfn;
    if (!n || n > 20)
        return E_FNF;
    u8 nm[11];
    memcpy(nm, e->name, 11);
    if (nm[0] == 0xE5)
        nm[0] = 0x05;               /* the checksum is of the name as on the disk */
    u8 sum = sum83(nm);
    u32 len = n * 13;
    for (u32 j = 0; j < n; j++) {
        struct dpos p;
        if (dir_pos(v, pos->clus, pos->lfn + j, &p))
            return E_FNF;
        struct bcb *b = bc_get(v->dev, p.sec, 0);
        if (!b)
            return E_GEN;
        const u8 *d = b->data + p.off;
        u32 ord = n - j;
        int ok = (d[11] & 0x3F) == A_LFN && d[13] == sum && (d[0] & 0x3F) == ord && !(d[0] & 0x80) &&
                 (!j) == !!(d[0] & 0x40);
        for (u32 i = 0; ok && i < 13; i++) {
            u32 ci = (ord - 1) * 13 + i;
            u16 ch = rd16(d + lfn_at[i]);
            if (ci < 255)
                ln->c[ci] = ch;
            if (!ch && ci < len)
                len = ci;
        }
        bc_put(b);
        if (!ok)
            return E_FNF;
    }
    if (!len || len > 255)
        return E_FNF;
    ln->n = (u16)len;
    return 0;
}

/* the entry e (its name chosen by short_tail) with the long name ln in
 * front of it, at a free run of dir; *pos: where e is */
static COLD int put_long(struct vol *v, u32 dir, const struct lname *ln, const struct dirent *e, struct dpos *pos)
{
    u32 n = (ln->n + 12) / 13;
    struct dpos p;
    int k = free_run(v, dir, n + 1, &p);
    if (k)
        return k;
    u32 first = p.idx;
    u8 sum = sum83(e->name);
    for (u32 j = 0; j < n; j++) {
        u32 ord = n - j;
        u8 d[32];
        memset(d, 0, sizeof d);
        d[0] = (u8)(ord | (j ? 0 : 0x40));
        d[11] = A_LFN;
        d[13] = sum;
        for (u32 i = 0; i < 13; i++) {
            u32 ci = (ord - 1) * 13 + i;
            u16 ch = ci < ln->n ? ln->c[ci] : ci == ln->n ? 0 : 0xFFFF;
            d[lfn_at[i]] = (u8)ch;
            d[lfn_at[i] + 1] = (u8)(ch >> 8);
        }
        if (dir_pos(v, dir, first + j, &p))
            return E_GEN;
        struct bcb *b = bc_get(v->dev, p.sec, 0);
        if (!b)
            return E_GEN;
        memcpy(b->data + p.off, d, 32);
        bc_dirty(b);
        bc_put(b);
    }
    if (dir_pos(v, dir, first + n, pos))
        return E_GEN;
    names_forget();
    pos->lfn = first;
    return fat_put_dirent(v, pos, e);
}

/* a new entry's time: now, for all three */
static void stamp_new(struct dirent *e)
{
    fat_stamp(&e->date, &e->time);
    e->cdate = e->adate = e->date;
    e->ctime = e->time;
}

/* ln: a long name (name is then the basis of the 8.3 name), or NULL.
 * tail 0: the caller found the 8.3 name itself free (a long name that
 * differs from it only in case), and it is kept without a numeric tail. */
int fat_create(struct vol *v, u32 dir, const u8 *name, const struct lname *ln, u8 attr, u32 clus,
               struct dirent *e, struct dpos *pos, int tail)
{
    memset(e, 0, sizeof *e);
    memcpy(e->name, name, 11);
    int k = ln && tail ? short_tail(v, dir, e->name) : ln ? 0 : free_slot(v, dir, pos);
    if (k)
        return k;
    e->attr = attr;
    stamp_new(e);
    dent_set_clus(e, v, clus);
    names_forget();
    return ln ? put_long(v, dir, ln, e, pos) : fat_put_dirent(v, pos, e);
}

/* marks the entry and the long-name entries before it free */
COLD int fat_unlink(struct vol *v, const struct dpos *pos, int free_chain)
{
    names_forget();
    for (u32 i = pos->lfn; i <= pos->idx; i++) {
        struct dpos p;
        if (dir_pos(v, pos->clus, i, &p))
            return E_GEN;
        struct bcb *b = bc_get(v->dev, p.sec, 0);
        if (!b)
            return E_GEN;
        struct dirent e;
        memcpy(&e, b->data + p.off, 32);
        b->data[p.off] = 0xE5;
        bc_dirty(b);
        bc_put(b);
        u32 c = dent_clus(&e, v);
        if (i == pos->idx && free_chain && c)
            fat_free_chain(v, c);   /* the file is gone, whether or not its space is free */
    }
    return 0;
}

const u8 fat_any[12] = "???????????";

/* the volume's label, blank if it has none */
void fat_label(struct vol *v, u8 *label)
{
    struct dirent e;
    struct dpos pos;
    u32 idx = 0;
    if (fat_dir_next(v, 0, &idx, fat_any, A_VOL, &e, &pos))
        memset(label, ' ', 11);
    else
        memcpy(label, e.name, 11);
    memcpy(v->label, label, 11);
}

static int fat_dir_empty(struct vol *v, u32 clus)
{
    u32 idx = 0;
    struct dirent e;
    struct dpos p;
    for (;;) {
        int k = fat_dir_next(v, clus, &idx, fat_any, A_HID | A_SYS | A_DIR, &e, &p);
        if (k == E_NOMORE)
            return 1;
        if (k)
            return 0;
        if (e.name[0] != '.')
            return 0;
    }
}

/* tail 0: as fat_create */
COLD int fat_mkdir(struct vol *v, u32 dir, const u8 *name, const struct lname *ln, int tail)
{
    struct dirent e;
    struct dpos pos;
    int k = ln && tail ? E_FNF : fat_lookup(v, dir, name, &e, &pos);
    if (!k)
        return E_ACC;
    if (k != E_FNF)
        return k;
    u32 c = fat_alloc(v, 0);
    if (!c)
        return E_FULL;
    if (zero_cluster(v, c)) {
        fat_free_chain(v, c);
        return E_GEN;
    }
    struct dirent d;
    memset(&d, 0, sizeof d);
    memset(d.name, ' ', 11);
    d.name[0] = '.';
    d.attr = A_DIR;
    stamp_new(&d);
    dent_set_clus(&d, v, c);
    struct dpos p0 = { .clus = c, .idx = 0, .sec = fat_sector(v, c), .off = 0, .lfn = 0 };
    fat_put_dirent(v, &p0, &d);
    d.name[1] = '.';
    dent_set_clus(&d, v, dir);
    p0.idx = p0.lfn = 1;
    p0.off = 32;
    fat_put_dirent(v, &p0, &d);
    k = fat_create(v, dir, name, ln, A_DIR, c, &e, &pos, tail);
    if (k)
        fat_free_chain(v, c);
    return k == E_DIRFULL ? E_ACC : k;  /* as Windows 98; for a file it is 52h */
}

COLD int fat_rmdir(struct vol *v, u32 dir, const u8 *name)
{
    struct dirent e;
    struct dpos pos;
    int k = fat_lookup(v, dir, name, &e, &pos);
    if (k)
        return k == E_FNF ? E_PNF : k;
    if (!(e.attr & A_DIR) || e.name[0] == '.')
        return E_PNF;
    u32 c = dent_clus(&e, v);
    if (!c || !fat_dir_empty(v, c))
        return E_ACC;
    fat_walk_forget();
    return fat_unlink(v, &pos, 1);
}

/* Keep the alias and all metadata on a change of case. Reserve the
 * replacement before retiring the old entry, even on a full FAT16 root.
 * Neither unlink frees the data chain shared by the two entries. */
int fat_recase(struct vol *v, const struct dpos *pos, const struct dirent *e, const struct lname *ln)
{
    if (!ln) {
        if (pos->lfn == pos->idx)
            return 0;
        struct dpos old = *pos;
        old.idx--;
        return fat_unlink(v, &old, 0);
    }
    struct dpos newpos;
    int k = put_long(v, pos->clus, ln, e, &newpos);
    if (k)
        return k;
    k = fat_unlink(v, pos, 0);
    if (k)
        fat_unlink(v, &newpos, 0);
    return k;
}

/* the ".." entry of directory c: 1, and where it is */
static int dir_up(struct vol *v, u32 c, struct dpos *p, struct dirent *e)
{
    return !dir_pos(v, c, 1, p) && !fat_get_dirent(v, p, e) && e->name[0] == '.' && e->name[1] == '.';
}

/* tail 0: as fat_create */
COLD int fat_rename(struct vol *v, u32 sdir, const u8 *sname, u32 ddir, const u8 *dname, const struct lname *ln,
               int tail)
{
    struct dirent e, x;
    struct dpos pos, xp;
    int k = fat_lookup(v, sdir, sname, &e, &pos);
    if (k)
        return k;
    if (e.name[0] == '.')
        return E_ACC;
    u8 nn[11];
    memcpy(nn, dname, 11);
    if (ln && tail)
        k = short_tail(v, ddir, nn);    /* the caller knows the long name is free */
    else {
        k = fat_lookup(v, ddir, dname, &x, &xp);
        if (!k)
            return E_ACC;           /* the new name is taken */
        k = k == E_FNF ? 0 : k;
    }
    if (k)
        return k;
    dname = nn;
    u32 c = dent_clus(&e, v);
    if ((e.attr & A_DIR) && sdir != ddir) {
        /* not into itself or a directory below it */
        u32 d = ddir, guard = 256;
        while (d && guard--) {
            if (d == c)
                return E_ACC;
            struct dpos pp;
            struct dirent up;
            if (!dir_up(v, d, &pp, &up))
                break;
            d = dent_clus(&up, v);
        }
    }
    if (sdir == ddir && !ln) {
        /* in place; its long name no longer fits it and goes */
        if (pos.lfn != pos.idx) {
            struct dpos l = pos;
            l.idx = pos.idx - 1;
            if (fat_unlink(v, &l, 0))
                return E_GEN;
        }
        memcpy(e.name, dname, 11);
        names_forget();
        return fat_put_dirent(v, &pos, &e);
    }
    struct dirent n = e;
    memcpy(n.name, dname, 11);
    if (ln)
        k = put_long(v, ddir, ln, &n, &xp);
    else if (!(k = free_slot(v, ddir, &xp))) {
        names_forget();
        k = fat_put_dirent(v, &xp, &n);
    }
    if (k)
        return k;
    /* the source may have moved if the slot made the directory grow: look again */
    if (fat_lookup(v, sdir, sname, &e, &pos) || fat_unlink(v, &pos, 0))
        return E_GEN;
    if ((e.attr & A_DIR) && c) {
        struct dpos pp;
        struct dirent up;
        if (dir_up(v, c, &pp, &up)) {
            dent_set_clus(&up, v, ddir);
            fat_put_dirent(v, &pp, &up);
        }
    }
    fat_walk_forget();
    return 0;
}

/* ------------------------------------------------------------- paths */

static u8 up(u8 c)
{
    if (c >= 'a' && c <= 'z')
        return (u8)(c - 32);
    if (c >= 0x80 && kfs_upcase[c - 0x80])
        return kfs_upcase[c - 0x80];
    return c;
}

/* An ASCII character in a name: its upper case. 0: one that ends the part
 * ('.', '\\', '/', the end), a wildcard, or one that DOS does not take
 * there: below 20h and " * + , / : ; < = > ? [ \\ ] | */
static const u8 name_char[128] = {
    [' '] = ' ', ['!'] = '!', ['#'] = '#', '$', '%', '&', '\'', '(', ')', ['-'] = '-',
    ['0'] = '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', ['@'] = '@',
    'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M',
    'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', ['^'] = '^', '_', '`',
    'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M',
    'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', '{', ['}'] = '}', '~', 127,
};
/* the characters of a name (c up to 8) or of its extension (up to 11) from
 * q into c[j...]: the first one that is not of it */
static const u8 *take_name(const u8 *q, u8 *c, u32 *j, u32 end, int wild)
{
    u32 n = *j;
    for (;; q++) {
        u8 o = *q < 0x80 ? name_char[*q] : up(*q);
        if (o) {
            if (n < end)
                c[n++] = o;
        } else if (wild && *q == '?') {
            if (n < end)
                c[n++] = '?';
        } else if (wild && *q == '*') {
            while (n < end)
                c[n++] = '?';
        } else
            break;
    }
    *j = n;
    return q;
}

/* "DIR\SUB\NAME.EXT" (no drive, no leading backslash) into components;
 * "." and ".." are resolved, names longer than 8.3 are cut as DOS cuts
 * them, doubled backslashes count as one (as DOS and Windows take
 * "C:\\DIR\\NAME"). 0, E_PNF (a bad directory part) or E_NAME (a bad
 * last part). */
int fat_parse(const char *s, struct path *p, int wild)
{
    p->n = 0;
    const u8 *q = (const u8 *)s;
    while (*q) {
        if (*q == '\\' || *q == '/') {
            q++;                    /* "\\": an empty component */
            continue;
        }
        u32 dots = q[0] != '.' ? 0 : q[1] != '.' ? 1 : 2;
        const u8 *e = q + dots;
        if (dots && (!*e || *e == '\\' || *e == '/')) {
            if (dots == 2 && !p->n--) {
                p->n = 0;
                return E_PNF;
            }
        } else {
            if (p->n >= KFS_DEPTH)
                return E_PNF;
            int w = 0;
            if (wild) {             /* wildcards only in the last part */
                for (e = q; *e && *e != '\\' && *e != '/'; e++)
                    ;
                w = !*e;
            }
            u8 *c = p->c[p->n];
            u32 j = 0;
            memset(c, ' ', 11);
            e = take_name(q, c, &j, 8, w);
            int ok = j != 0;
            if (ok && *e == '.') {
                j = 8;
                e = take_name(e + 1, c, &j, 11, w);
            }
            if (!ok || (*e && *e != '\\' && *e != '/')) {     /* no name, or a bad character */
                while (*e && *e != '\\' && *e != '/')
                    e++;
                return *e ? E_PNF : E_NAME;
            }
            p->n++;
        }
        q = *e ? e + 1 : e;
    }
    return 0;
}
