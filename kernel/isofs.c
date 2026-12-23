/* SPDX-License-Identifier: GPL-2.0-or-later
 * ISO 9660 (ECMA-119) with the Joliet extension: the kernel's own file
 * system driver for CD-ROMs, on IFSMgr's FSD interface (ifsfsd.h,
 * docs/cleanroom/ifsmgr.md, docs/cleanroom/isofs.md).
 *
 * IFSMgr offers it every volume no other FSD took; it mounts those with
 * 2048-byte blocks and a volume descriptor "CD001" at block 16. A Joliet
 * supplementary descriptor, when there is one, gives the names (UCS-2,
 * up to 64 characters); else the primary one does (d-characters, ";1"
 * and a lone trailing dot dropped). Names that are not 8.3 get an alias
 * "BASIS~n.EXT", n counting the earlier names in the directory with the
 * same basis (our choice); 8.3 names in mixed case ("Dune") get their
 * upper-case form ("DUNE"). The volume is read only.
 *
 * An audio disc is a volume too, as Windows 98 shows it: "Audio CD" with a
 * 44-byte file "Track01.cda" for each audio track, made here from the
 * drive's table of contents.
 *
 * Blocks are read through IOS (ios_vrp_io) on the volume's VRP; a few
 * recent ones are kept. */
#include "kernel.h"
#include "ios.h"
#include "ifsfsd.h"
#include "ifs.h"

#pragma GCC diagnostic ignored "-Waddress-of-packed-member"

#define BLK 2048
#define MAX_VOL CDDISK_MAX
#define MAX_TRACKS 99
#define CDA 0x80000000u             /* the "extent" of an audio track's file: this, and the track's index */
#define CDA_SIZE 44
/* the longest name Windows 98 reports for a CD: with Joliet, without it */
#define JOLIET_NAME 110
#define ISO_NAME 221
#define E_READ 0x1E                 /* a file's disc is out or unreadable: ERROR_READ_FAULT */
#define NCACHE 8
#define FETCH 31                    /* blocks one CD command, and a slot of kio.c, can have */
#define RUN 16                      /* blocks read at once into the bounce buffer */

struct ivol {
    struct vrp *vrp;
    u32 drive, used, joliet, blocks;
    u32 root, rootlen;              /* the root directory's extent and size */
    u16 label[33];
    u32 desc, sum[2];               /* the volume descriptor that gave the names, and its check sums */
    u32 gen;                        /* a new mount: cached blocks of the old one are stale */
    u32 ntr;                        /* an audio disc: its tracks, and the track after them */
    u32 start[MAX_TRACKS + 1];      /* where they start: blocks from 00:02:00 */
    u8 num[MAX_TRACKS], data[MAX_TRACKS];
};
static struct ivol vols[MAX_VOL];
static u32 gen_next = 1;

static struct cblk {
    u32 gen, lba, age;
    u8 *data;
} cache[NCACHE];
static u32 age_now;
static u8 *bounce;

static void sums(const u8 *b, u32 *sum)
{
    u32 c[4] = { 0 }, x = 0;
    for (u32 i = 0; i < BLK; i++) {
        c[i & 3] += b[i];
        x = (x << 5 | x >> 27) ^ b[i];
    }
    sum[0] = (c[3] & 0xFF) << 24 | (c[2] & 0xFF) << 16 | (c[1] & 0xFF) << 8 | (c[0] & 0xFF);
    sum[1] = x;
}

/* Blocks from the drive. When the disc may have changed (the VRP says so)
 * the volume's descriptor is looked at first: another disc's blocks are
 * never taken for this one's. A volume still being mounted has nothing to
 * compare with. */
static int rd(struct ivol *v, u32 lba, u32 n, void *buf)
{
    for (u32 t = 0; t < 3; t++) {
        if (v->used && (v->vrp->event_flags & VRP_ef_media_uncertain)) {
            static u8 d[BLK];
            u32 s[2];
            v->vrp->event_flags &= ~(VRP_ef_media_changed | VRP_ef_media_uncertain);
            if (ios_vrp_io(v->vrp, v->desc, 1, d, 0) && ios_vrp_io(v->vrp, v->desc, 1, d, 0))
                s[0] = ~v->sum[0];
            else
                sums(d, s);
            if (s[0] != v->sum[0] || s[1] != v->sum[1]) {
                v->vrp->event_flags |= VRP_ef_media_changed | VRP_ef_media_uncertain;
                return -1;
            }
            v->vrp->event_flags &= ~(VRP_ef_media_changed | VRP_ef_media_uncertain);
        }
        if (!ios_vrp_io(v->vrp, lba, n, buf, 0))
            return 0;               /* else once more: a new disc answers "changed" first */
    }
    return -1;
}

/* The disk cache has blocks of files that a program is about to be loaded
 * from (isofs_peek), and pages of files (isodisk_rw): n blocks from there
 * into buf (NULL: only look), 1 if it had them all. Not when the disc may have changed: rd()
 * finds that out. */
static int held(const struct ivol *v, u32 lba, u32 n, u8 *buf)
{
    return v->used && ios_vrp_current(v->vrp) && !(v->vrp->event_flags & VRP_ef_media_uncertain) &&
           isodisk_held((u32)(v - vols), lba * (BLK / 512), n * (BLK / 512), buf);
}

/* Block lba into the disk cache, with up to `more` after it: 0, or -1 (in a
 * probe of kio.c also when it has to be read first) */
static int fetch(struct ivol *v, u32 lba, u32 more)
{
    more = more < FETCH ? more : FETCH - 1;
    for (u32 i = 0; i < BLK / 512; i++)
        if (isodisk_fetch((u32)(v - vols), lba * (BLK / 512) + i, (more + 1) * (BLK / 512) - 1 - i))
            return -1;
    return 0;
}

static int peeking;                 /* isofs_peek: blocks come through the disk cache */

/* one block of the volume, through the cache; NULL if it cannot be read.
 * more: how many after it will be wanted (isofs_peek) */
static const u8 *block_of(struct ivol *v, u32 lba, u32 more)
{
    struct cblk *c = NULL;
    for (u32 i = 0; i < NCACHE; i++)
        if (cache[i].data && cache[i].gen == v->gen && cache[i].lba == lba) {
            cache[i].age = ++age_now;
            return cache[i].data;
        }
    for (u32 i = 0; i < NCACHE; i++)
        if (!c || !cache[i].data || (c->data && cache[i].age < c->age))
            c = &cache[i];
    if (peeking && fetch(v, lba, more))
        return NULL;
    if (!c->data && !(c->data = heap_alloc(BLK, 0)))
        return NULL;
    c->gen = 0;
    if (!held(v, lba, 1, c->data) && rd(v, lba, 1, c->data))
        return NULL;
    c->gen = v->gen;
    c->lba = lba;
    c->age = ++age_now;
    return c->data;
}

static const u8 *block(struct ivol *v, u32 lba) { return block_of(v, lba, 0); }

static u32 le32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }

/* ------------------------------------------------------------- names */

static u16 up(u16 c)
{
    if (c >= 'a' && c <= 'z')
        return (u16)(c - 32);
    if (c >= 0x430 && c <= 0x44F)   /* Cyrillic */
        return (u16)(c - 0x20);
    if (c >= 0x450 && c <= 0x45F)
        return (u16)(c - 0x50);
    return c;
}

/* a directory record, decoded */
struct rec {
    u32 extent, size, attr, datetime;
    u32 len;                        /* the extent's length (a directory's too) */
    u16 name[66];                   /* upper and lower case as recorded */
    u32 n;                          /* characters */
};

static u32 dos_stamp(const u8 *t)
{
    u32 y = t[0] >= 80 ? t[0] - 80u : 0, mo = t[1] ? t[1] : 1u, d = t[2] ? t[2] : 1u;
    if (y > 127)
        y = 127;
    return (y << 25 | mo << 21 | d << 16) | ((u32)t[3] << 11 | (u32)t[4] << 5 | t[5] / 2u);
}

static void decode(const struct ivol *v, const u8 *r, struct rec *e)
{
    e->extent = le32(r + 2);
    e->size = e->len = le32(r + 10);
    e->datetime = dos_stamp(r + 18);
    e->attr = 0x01 | (r[25] & 2 ? 0x10 : 0) | (r[25] & 1 ? 0x02 : 0);
    u32 len = r[32], n = 0;
    const u8 *s = r + 33;
    if (v->joliet) {
        for (u32 i = 0; i + 1 < len && n < 64; i += 2) {
            u16 c = (u16)(s[i] << 8 | s[i + 1]);
            if (c == ';')
                break;
            e->name[n++] = c;
        }
    } else {
        for (u32 i = 0; i < len && n < 64 && s[i] != ';'; i++)
            e->name[n++] = s[i];
    }
    if (n > 1 && e->name[n - 1] == '.')
        n--;                        /* "NAME." of a file without an extension */
    e->n = n;
    e->name[n] = 0;
    if (e->attr & 0x10)
        e->size = 0;                /* directories show no size, as on FAT */
}

static int valid83c(u16 c)
{
    return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '$' || c == '~' ||
           c == '!' || c == '#' || c == '%' || c == '&' || c == '@' || c == '(' || c == ')' || c == '{' ||
           c == '}' || c == '\'' || c == '`' || c == '^';
}

/* is the name 8.3 as it is (upper case, one dot, short parts)? */
static int is83(const u16 *s, u32 n)
{
    u32 dot = n;
    for (u32 i = 0; i < n; i++)
        if (s[i] == '.') {
            if (dot != n)
                return 0;
            dot = i;
        } else if (!valid83c(s[i]))
            return 0;
    return dot >= 1 && dot <= 8 && (dot == n || (n - dot - 1 >= 1 && n - dot - 1 <= 3));
}

/* the basis of a long name: up to 6 characters and the extension */
static void basis(const struct rec *e, u16 *b6, u16 *ext)
{
    u32 dot = e->n;
    for (u32 i = 0; i < e->n; i++)
        if (e->name[i] == '.')
            dot = i;
    u32 k = 0;
    for (u32 i = 0; i < dot && k < 6; i++) {
        u16 c = up(e->name[i]);
        if (c == ' ' || c == '.')
            continue;
        b6[k++] = valid83c(c) ? c : '_';
    }
    if (!k)
        b6[k++] = '_';
    b6[k] = 0;
    k = 0;
    for (u32 i = dot + 1; i < e->n && k < 3; i++) {
        u16 c = up(e->name[i]);
        if (c != ' ')
            ext[k++] = valid83c(c) ? c : '_';
    }
    ext[k] = 0;
}

static int ueq(const u16 *a, const u16 *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

/* --------------------------------------------------------- audio discs */

u32 atapi_toc(u32 i, void *buf, u32 len);   /* ata.c (kfs.h has other names of this file's) */

/* the drive's table of contents (READ TOC, Red Book addresses): 0, or -1 */
static int read_toc(struct ivol *v)
{
    static u8 b[4 + 8 * (MAX_TRACKS + 1)];
    int i = ios_drive_atapi(v->drive);
    if (i < 0 || atapi_toc((u32)i, b, sizeof b))
        return -1;
    u32 len = ((u32)b[0] << 8 | b[1]) + 2, n = 0;
    for (u32 o = 4; o + 8 <= len && o + 8 <= sizeof b && n <= MAX_TRACKS; o += 8) {
        u32 f = ((u32)b[o + 5] * 60 + b[o + 6]) * 75 + b[o + 7];
        v->start[n] = f >= 150 ? f - 150 : 0;
        if (b[o + 2] == 0xAA) {
            v->ntr = n;
            return n ? 0 : -1;
        }
        if (n == MAX_TRACKS)
            break;
        v->num[n] = b[o + 2];
        v->data[n++] = (b[o + 1] & 4) != 0;
    }
    return -1;
}

static u32 red_book(u32 frames)     /* frame, second, minute, 0 in memory */
{
    return frames / 4500 << 16 | frames / 75 % 60 << 8 | frames % 75;
}

/* An audio disc's serial number: its tracks' start addresses added up,
 * and for one or two tracks the disc's length in frames too. */
static u32 cda_serial(const struct ivol *v)
{
    u32 s = 0;
    for (u32 i = 0; i < v->ntr; i++)
        s += red_book(v->start[i] + 150);
    return v->ntr < 3 ? s + v->start[v->ntr] - v->start[0] : s;
}

/* the file of a track: RIFF "CDDA" with a chunk "fmt " */
static void cda_file(const struct ivol *v, u32 i, u8 *out)
{
    u32 at = v->start[i], n = v->start[i + 1] - at;
    u32 w[CDA_SIZE / 4] = {
        0x46464952, CDA_SIZE - 8, 0x41444443, 0x20746D66, 24,
        1 | (u32)v->num[i] << 16, cda_serial(v), at, n, red_book(at + 150), red_book(n),
    };
    memcpy(out, w, sizeof w);
}

/* ------------------------------------------------------- directories */

/* Walks a directory's records: the callback sees each one (not "." and
 * "..") with its 8.3 alias (empty if the name is 8.3) and stops the walk
 * by returning nonzero. Returns that value, or 0 at the end, -1 if a
 * block cannot be read. */
typedef int (*visit_fn)(struct rec *e, const u16 *alias, void *ctx);

static int walk_tracks(struct ivol *v, visit_fn fn, void *ctx)
{
    for (u32 i = 0; i < v->ntr; i++) {
        struct rec e = { CDA | i, CDA_SIZE, 0x01, 0, CDA_SIZE, { 0 }, 11 };
        u16 alias[13] = { 0 };
        static const char name[] = "Track00.cda";
        if (v->data[i])
            continue;
        for (u32 k = 0; name[k]; k++)
            e.name[k] = (u8)name[k];
        e.name[5] = (u16)('0' + v->num[i] / 10);
        e.name[6] = (u16)('0' + v->num[i] % 10);
        for (u32 k = 0; k < e.n; k++)
            alias[k] = up(e.name[k]);
        int r = fn(&e, alias, ctx);
        if (r)
            return r;
    }
    return 0;
}

static int walk_dir(struct ivol *v, u32 extent, u32 size, visit_fn fn, void *ctx)
{
    struct rec e;
    u16 alias[13];
    if (v->ntr)
        return walk_tracks(v, fn, ctx);
    /* aliases: the earlier names' bases in this directory */
    static struct { u16 b6[7], ext[4]; } seen[256];
    u32 nseen = 0;
    for (u32 off = 0; off < size; off += BLK) {
        const u8 *b = block_of(v, extent + off / BLK, (size - off - 1) / BLK);
        if (!b)
            return -1;
        for (u32 i = 0; i < BLK && off + i < size;) {
            u32 len = b[i];
            if (!len || i + len > BLK || len < 34)
                break;              /* the rest of the block is empty */
            const u8 *r = b + i;
            i += len;
            if (r[32] == 1 && (r[33] == 0 || r[33] == 1))
                continue;           /* "." and ".." */
            if (r[25] & 0x80)
                continue;           /* not the last record of a multi-extent file (our choice: skipped) */
            decode(v, r, &e);
            alias[0] = 0;
            u16 upn[66];
            for (u32 k = 0; k <= e.n; k++)
                upn[k] = up(e.name[k]);
            if (is83(upn, e.n) && !ueq(upn, e.name)) {
                /* 8.3 but not upper case (Joliet "Dune"): the alias is
                 * the name in upper case, with no numeric tail, as
                 * Windows 9x gives such names */
                memcpy(alias, upn, (e.n + 1) * sizeof *upn);
            } else if (!is83(upn, e.n)) {
                u16 b6[7], ext[4];
                basis(&e, b6, ext);
                u32 same = 1;
                for (u32 k = 0; k < nseen; k++)
                    if (ueq(seen[k].b6, b6) && ueq(seen[k].ext, ext))
                        same++;
                if (nseen < 256) {
                    memcpy(seen[nseen].b6, b6, sizeof b6);
                    memcpy(seen[nseen].ext, ext, sizeof ext);
                    nseen++;
                }
                u32 bl = 0;
                while (b6[bl])
                    bl++;
                u32 digits = same < 10 ? 1 : same < 100 ? 2 : 3;
                if (bl > 7 - digits)
                    bl = 7 - digits;
                u32 k = 0;
                for (; k < bl; k++)
                    alias[k] = b6[k];
                alias[k++] = '~';
                for (u32 d = digits, x = same; d--;) {
                    alias[k + d] = (u16)('0' + x % 10);
                    x /= 10;
                }
                k += digits;
                if (ext[0]) {
                    alias[k++] = '.';
                    for (u32 j = 0; ext[j]; j++)
                        alias[k++] = ext[j];
                }
                alias[k] = 0;
            }
            int r2 = fn(&e, alias, ctx);
            if (r2)
                return r2;
        }
    }
    return 0;
}

struct look { const u16 *s; u32 n; struct rec found; };

static int look_one(struct rec *e, const u16 *alias, void *ctx)
{
    struct look *l = ctx;
    u32 i = 0;
    while (i < l->n && i < e->n && up(e->name[i]) == up(l->s[i]))
        i++;
    if (i == l->n && i == e->n) {
        l->found = *e;
        return 1;
    }
    for (i = 0; i < l->n && alias[i] && alias[i] == up(l->s[i]); i++)
        ;
    if (alias[0] && i == l->n && !alias[i]) {
        l->found = *e;
        return 1;
    }
    return 0;
}

/* The record of the parsed path's first `upto` bytes of elements: 0 and
 * *e, or E_PNF/E_FNF (the last element missing), E_NOTREADY. The root is
 * a directory record of its own. */
static int lookup(struct ivol *v, const u8 *pp, u32 upto, struct rec *out)
{
    struct rec cur = { v->root, 0, 0x11, 0, v->rootlen, { 0 }, 0 };
    u32 total = *(const u16 *)pp, off = 4;
    while (off < total && off < upto) {
        u32 len = *(const u16 *)(pp + off);
        if (!(cur.attr & 0x10))
            return E_PNF;
        struct look l = { (const u16 *)(pp + off + 2), (len - 2) / 2, { 0 } };
        int r = walk_dir(v, cur.extent, cur.len, look_one, &l);
        if (r < 0)
            return E_NOTREADY;
        off += len;
        if (!r)
            return off < total && off < upto ? E_PNF : E_FNF;
        cur = l.found;
    }
    *out = cur;
    return 0;
}

/* ------------------------------------------------------ handle functions */

struct fil { struct ivol *v; u32 extent, size, datetime, attr; };
struct srch {
    struct ivol *v;
    u32 extent, size, next, attr, label_done;
    u16 pat[66];
};

static int fail(struct ioreq *ir, int e)
{
    ir->error = (s16)e;
    return e;
}

static int f_read(struct ioreq *ir)
{
    struct fil *f = (struct fil *)ir->fh;
    u32 pos = ir->pos, n = ir->length, done = 0;
    if (pos >= f->size)
        n = 0;
    else if (n > f->size - pos)
        n = f->size - pos;
    if (f->extent & CDA) {
        u8 b[CDA_SIZE];
        cda_file(f->v, f->extent & ~CDA, b);
        memcpy((void *)ir->data, b + pos, n);
        ir->length = n;
        ir->pos = pos + n;
        return 0;
    }
    if (n && !bounce && !(bounce = heap_alloc(RUN * BLK, 0)))
        return fail(ir, E_NOMEM);
    while (done < n) {
        u32 at = pos + done, s = at / BLK, o = at % BLK, k;
        u32 nb = (o + (n - done) + BLK - 1) / BLK;
        if (nb > RUN)
            nb = RUN;
        if (nb == 1) {
            const u8 *b = block(f->v, f->extent + s);
            if (!b)
                return fail(ir, E_READ);
            k = BLK - o;
            if (k > n - done)
                k = n - done;
            memcpy((u8 *)ir->data + done, b + o, k);
        } else {
            if (!held(f->v, f->extent + s, nb, bounce) && rd(f->v, f->extent + s, nb, bounce))
                return fail(ir, E_READ);
            k = nb * BLK - o;
            if (k > n - done)
                k = n - done;
            memcpy((u8 *)ir->data + done, bounce + o, k);
        }
        done += k;
    }
    ir->length = done;
    ir->pos = pos + done;
    return 0;
}

/* kio.c's probe of a read of ours (ifs_probe_rw): the first blocks
 * f_read would read from the drive that neither the block cache nor a
 * slot of kio.c has are noted (with the rest of the file after them, up
 * to one CD command: read ahead into the slot). Nothing is read. */
int isofs_reads(u32 fn) { return fn == (u32)f_read; }

static int cached(const struct ivol *v, u32 lba)
{
    for (u32 k = 0; k < NCACHE; k++)
        if (cache[k].data && cache[k].gen == v->gen && cache[k].lba == lba)
            return 1;
    return 0;
}

void isofs_probe(u32 fh, u32 pos, u32 n)
{
    struct fil *f = (struct fil *)fh;
    int i = ios_drive_atapi(f->v->drive);
    if (i < 0 || pos >= f->size || (f->extent & CDA))
        return;
    if (n > f->size - pos)
        n = f->size - pos;
    u32 end = f->extent + (f->size + BLK - 1) / BLK;
    for (u32 done = 0; done < n;) {
        u32 at = pos + done, s = at / BLK, o = at % BLK, lba = f->extent + s;
        u32 nb = (o + (n - done) + BLK - 1) / BLK;
        if (nb > RUN)
            nb = RUN;
        int have = kio_has(KIO_CD + (u32)i, lba, nb) || (nb == 1 && cached(f->v, lba)) ||
                   held(f->v, lba, nb, NULL);
        if (!have) {
            kio_miss(KIO_CD + (u32)i, lba, end - lba > nb ? end - lba : nb);
            return;
        }
        u32 k = nb * BLK - o;
        done += k < n - done ? k : n - done;
    }
}

/* The start of a load (pe_ahead in KERNEL32), as op_peek in kfs.c: n bytes
 * from pos on of the file pp come into the disk cache, the first ncopy of
 * them into buf. Nothing is opened. Repeatable (KIO_TRY): in a probe it
 * fails where a block has to be read first. */
int isofs_peek(u32 rh, const u8 *pp, u32 pos, u32 n, u8 *buf, u32 ncopy, u32 *done)
{
    struct ivol *v = (struct ivol *)rh;
    struct rec e;
    *done = 0;
    if (ios_drive_atapi(v->drive) < 0)
        return 1;                   /* another driver's: it can only be read while all wait */
    peeking = 1;
    int k = lookup(v, pp, 0xFFFF, &e);
    peeking = 0;
    if (k)
        return k;
    if ((e.attr & 0x10) || (e.extent & CDA))
        return E_ACC;
    n = pos >= e.size ? 0 : n < e.size - pos ? n : e.size - pos;
    if (!n)
        return 0;
    u32 first = e.extent + pos / BLK, last = e.extent + (pos + n - 1) / BLK;
    for (u32 b = first; b <= last; b++)
        if (fetch(v, b, last - b))
            return E_READ;
    if (ncopy && ncopy < n)
        n = ncopy;
    for (u32 c = 0, m; ncopy && c < n; c += m) {
        u32 at = pos + c, o = at % 512;
        u8 s[512];
        if (!isodisk_held((u32)(v - vols), e.extent * (BLK / 512) + at / 512, 1, s))
            return E_READ;
        m = 512 - o < n - c ? 512 - o : n - c;
        memcpy(buf + c, s + o, m);
    }
    *done = n;
    return 0;
}

/* -------------------------------------------------- pages of files (fmap.c)
 *
 * A volume is a disk of the cache (kfs.h, DISK_CD0), in sectors of 512
 * bytes. Its sectors stay right when another disc is in the drive: rd()
 * takes no blocks from that one, and v_disconnect drops them. */

u64 isodisk_sectors(u32 i)
{
    return i < MAX_VOL && vols[i].used ? (u64)vols[i].blocks * (BLK / 512) : 0;
}

int isodisk_rw(u32 i, u64 lba, u32 n, void *buf, int write)
{
    static u8 one[BLK];             /* a block of which only some sectors are wanted */
    if (write || lba + n > isodisk_sectors(i))
        return -1;
    struct ivol *v = &vols[i];
    u8 *p = buf;
    u32 s = (u32)lba;
    while (n) {
        u32 o = s % (BLK / 512), k;
        if (o || n < BLK / 512) {
            k = BLK / 512 - o < n ? BLK / 512 - o : n;
            if (rd(v, s / (BLK / 512), 1, one))
                return -1;
            memcpy(p, one + o * 512, k * 512);
        } else {
            k = n - n % (BLK / 512);
            if (rd(v, s / (BLK / 512), k / (BLK / 512), p))
                return -1;
        }
        s += k, n -= k, p += k * 512;
    }
    return 0;
}

int isodisk_probe(u32 vol, u32 lba, u32 n)
{
    struct ivol *v = &vols[vol];
    int i = ios_drive_atapi(v->drive);
    u32 b = lba / (BLK / 512), k = (lba + n + BLK / 512 - 1) / (BLK / 512) - b;
    /* a disc that may be another one is looked at first (rd) */
    if (i < 0 || !ios_vrp_current(v->vrp) || (v->vrp->event_flags & VRP_ef_media_uncertain) ||
        kio_has(KIO_CD + (u32)i, b, k))
        return 1;
    kio_miss(KIO_CD + (u32)i, b, k);
    return 0;
}

/* Where file fh's data are on its volume's disk (first sector, bytes): 0,
 * or -1 if its pages cannot come from it (an audio track's file, a drive
 * the kernel's ATAPI driver does not run) */
int isofs_place(u32 fh, u32 *i, u32 *lba, u32 *size)
{
    struct fil *f = (struct fil *)fh;
    if ((f->extent & CDA) || ios_drive_atapi(f->v->drive) < 0 || !f->size || f->extent >= f->v->blocks ||
        (f->size + BLK - 1) / BLK > f->v->blocks - f->extent)
        return -1;
    *i = (u32)(f->v - vols);
    *lba = f->extent * (BLK / 512);
    *size = f->size;
    return 0;
}

const u16 *isofs_label(u32 rh) { return ((struct ivol *)rh)->label; }

static int f_write(struct ioreq *ir) { return fail(ir, E_ACC); }

static int f_seek(struct ioreq *ir)
{
    struct fil *f = (struct fil *)ir->fh;
    if (ir->flags == FILE_END)
        ir->pos += f->size;
    return 0;
}

static int f_close(struct ioreq *ir)
{
    if (ir->flags == CLOSE_FINAL)
        heap_free((void *)ir->fh);
    return 0;
}

static int f_ok(struct ioreq *ir)
{
    (void)ir;
    return 0;
}

static int f_times(struct ioreq *ir)
{
    struct fil *f = (struct fil *)ir->fh;
    if (ir->flags == 0) {           /* GET_MODIFY_DATETIME */
        ir->aux2 = f->datetime;
        return 0;
    }
    return fail(ir, E_ACC);
}

static void ft(u32 *dst, u32 dt)
{
    u64 t = ifs_dos_to_ft(dt);
    dst[0] = (u32)t;
    dst[1] = (u32)(t >> 32);
}

static int f_enum(struct ioreq *ir)
{
    struct fil *f = (struct fil *)ir->fh;
    if (ir->flags != ENUMH_GETFILEINFO)
        return fail(ir, 1);
    struct byhandle *b = (struct byhandle *)ir->data;
    memset(b, 0, sizeof *b);
    b->attr = f->attr;
    ft(b->wtime, f->datetime);
    b->ctime[0] = b->atime[0] = b->wtime[0];
    b->ctime[1] = b->atime[1] = b->wtime[1];
    b->serial = f->v->drive;
    b->size_lo = f->size;
    b->links = 1;
    b->idx_lo = f->extent;
    return 0;
}

static const struct hndlmisc file_misc = {
    IFS_VERSION, IFS_REVISION, 8,
    { (u32)f_seek, (u32)f_close, (u32)f_ok, (u32)f_ok, (u32)f_times, 0, 0, (u32)f_enum },
};

/* the attributes searched for (low byte) and those that must be there
 * (the next byte), as FAT has them */
static int attr_ok(u32 want, u32 have)
{
    u32 mm = (want >> 8) & 0x3F;
    if (((mm & have) ^ mm) & 0x3F)
        return 0;
    if ((have & 0x08) && !(want & 0x08))
        return 0;
    return !(have & 0x16 & ~want);
}

struct fctx { struct srch *s; u32 idx; struct w32find *fd; };

static int find_one(struct rec *e, const u16 *alias, void *ctx)
{
    struct fctx *c = ctx;
    if (c->idx++ < c->s->next)
        return 0;
    c->s->next++;
    if (!attr_ok(c->s->attr, e->attr))
        return 0;
    u16 upn[66];
    for (u32 k = 0; k <= e->n; k++)
        upn[k] = up(e->name[k]);
    if (!ifs_meta_match(c->s->pat, upn, UFLG_NT | UFLG_META) &&
        !(alias[0] && ifs_meta_match(c->s->pat, alias, UFLG_NT | UFLG_META)))
        return 0;
    struct w32find *fd = c->fd;
    memset(fd, 0, sizeof *fd);
    fd->attr = e->attr;
    ft(fd->wtime, e->datetime);
    fd->ctime[0] = fd->atime[0] = fd->wtime[0];
    fd->ctime[1] = fd->atime[1] = fd->wtime[1];
    fd->size_lo = e->size;
    memcpy(fd->name, e->name, 2 * (e->n + 1));
    for (u32 k = 0; alias[k] && k < 13; k++)
        fd->alt[k] = alias[k];
    return 1;
}

static int find_next(struct ioreq *ir)
{
    struct srch *s = (struct srch *)ir->fh;
    if (!s->label_done) {
        s->label_done = 1;
        if ((s->attr & 0x08) && s->v->label[0] && attr_ok(s->attr, 0x08)) {
            struct w32find *fd = (struct w32find *)ir->data;
            memset(fd, 0, sizeof *fd);
            fd->attr = 0x09;
            memcpy(fd->name, s->v->label, sizeof s->v->label);
            return 0;
        }
    }
    struct fctx c = { s, 0, (struct w32find *)ir->data };
    int r = walk_dir(s->v, s->extent, s->size, find_one, &c);
    if (r < 0)
        return fail(ir, E_NOTREADY);
    return r ? 0 : fail(ir, E_NOMORE);
}

static int find_close(struct ioreq *ir)
{
    heap_free((void *)ir->fh);
    return 0;
}

static const struct hndlmisc find_misc = {
    IFS_VERSION, IFS_REVISION, 8,
    { 0, (u32)find_close, 0, 0, 0, 0, 0, 0 },
};

/* ------------------------------------------------------ volume functions */

static int v_open(struct ioreq *ir)
{
    struct ivol *v = (struct ivol *)ir->rh;
    struct rec e;
    int k = lookup(v, (const u8 *)ir->ppath, 0xFFFF, &e);
    if (k == E_FNF && (ir->options & 0x10))
        return fail(ir, E_ACC);     /* nothing is created on a CD */
    if (k)
        return fail(ir, k);
    if (*(const u16 *)ir->ppath <= 4 || (e.attr & 0x10))
        return fail(ir, E_ACC);     /* a directory */
    if ((ir->options & 0xF) != 1)
        return fail(ir, (ir->options & 0xF) ? E_ACC : 0x50);    /* replace: no; create new: it is there */
    if (ir->flags & 3)              /* ACCESS_READONLY only */
        return fail(ir, E_ACC);
    struct fil *f = heap_alloc(sizeof *f, 1);
    if (!f)
        return fail(ir, E_NOMEM);
    f->v = v;
    f->extent = e.extent;
    f->size = e.size;
    f->datetime = e.datetime;
    f->attr = e.attr;
    struct hndlfunc *h = (struct hndlfunc *)ir->aux1;
    h->read = (u32)f_read;
    h->write = (u32)f_write;
    h->misc = (u32)&file_misc;
    ir->fh = (u32)f;
    ir->pos = e.size;
    ir->length = e.attr;
    ir->aux2 = e.datetime;
    ir->options = 1;                /* ACTION_OPENED */
    return 0;
}

static int v_findopen(struct ioreq *ir)
{
    struct ivol *v = (struct ivol *)ir->rh;
    const u8 *pp = (const u8 *)ir->ppath;
    u32 last = *(const u16 *)(pp + 2), total = *(const u16 *)pp;
    struct rec d;
    int k = lookup(v, pp, last, &d);
    if (k == E_NOTREADY)
        return fail(ir, k);
    if (k || !(d.attr & 0x10))
        return fail(ir, E_PNF);
    struct srch *s = heap_alloc(sizeof *s, 1);
    if (!s)
        return fail(ir, E_NOMEM);
    s->v = v;
    s->extent = d.extent;
    s->size = d.len;
    s->attr = ir->length & 0xFFFF;
    s->label_done = last > 4;       /* the label is in the root only */
    if (last < total) {
        u32 n = (*(const u16 *)(pp + last) - 2) / 2;
        if (n > 65)
            n = 65;
        memcpy(s->pat, pp + last + 2, 2 * n);
    } else
        s->pat[0] = '*';
    struct hndlfunc *h = (struct hndlfunc *)ir->aux1;
    h->read = (u32)find_next;
    h->write = 0;
    h->misc = (u32)&find_misc;
    ir->fh = (u32)s;
    if (find_next(ir)) {
        int e = ir->error == E_NOTREADY ? E_NOTREADY : E_FNF;
        heap_free(s);
        return fail(ir, e);
    }
    return 0;
}

static int v_attrib(struct ioreq *ir)
{
    struct ivol *v = (struct ivol *)ir->rh;
    struct rec e;
    int k = lookup(v, (const u8 *)ir->ppath, 0xFFFF, &e);
    if (k)
        return fail(ir, k);
    if (ir->flags == GET_ATTRIBUTES) {
        ir->length = e.attr;
        return 0;
    }
    return fail(ir, E_ACC);
}

static int v_dir(struct ioreq *ir)
{
    struct ivol *v = (struct ivol *)ir->rh;
    if (ir->flags != 2)             /* CHECK_DIR; making or removing one: no */
        return fail(ir, E_ACC);
    struct rec e;
    int k = lookup(v, (const u8 *)ir->ppath, 0xFFFF, &e);
    if (k == E_NOTREADY)
        return fail(ir, k);
    return !k && (e.attr & 0x10) ? 0 : fail(ir, E_PNF);
}

static int v_diskinfo(struct ioreq *ir)
{
    struct ivol *v = (struct ivol *)ir->rh;
    ir->length = BLK;
    ir->pos = v->blocks;
    ir->options = 1;
    ir->aux2 = 0;
    return 0;
}

static int v_query(struct ioreq *ir)
{
    if (ir->options != 2)
        return fail(ir, 1);
    static const u16 name[] = { 'C', 'D', 'F', 'S', 0 };
    if (ir->data && ir->length >= sizeof name)
        memcpy((void *)ir->data, name, sizeof name);
    struct ivol *v = (struct ivol *)ir->rh;
    ir->length = 260u << 16 | (v->joliet ? JOLIET_NAME : ISO_NAME);
    ir->options = v->joliet ? 0x4004 : 0x4000;      /* long names, Unicode on the disk */
    return 0;
}

/* IFSMgr is done with the volume */
static int v_disconnect(struct ioreq *ir)
{
    struct ivol *v = (struct ivol *)ir->rh;
    isodisk_gone((u32)(v - vols));
    v->used = 0;
    return 0;
}

static int v_denied(struct ioreq *ir) { return fail(ir, E_ACC); }
static int v_nofunc(struct ioreq *ir) { return fail(ir, 1); }

static const struct volfunc volfuncs = {
    IFS_VERSION, IFS_REVISION, 15,
    { (u32)v_denied, (u32)v_dir, (u32)v_attrib, (u32)f_ok, (u32)v_diskinfo, (u32)v_open, (u32)v_denied,
      (u32)v_nofunc, (u32)v_query, (u32)v_disconnect, (u32)v_nofunc, (u32)v_nofunc, (u32)v_nofunc,
      (u32)v_findopen, (u32)v_nofunc },
};

int isofs_is(const void *vf) { return vf == &volfuncs; }

/* -------------------------------------------------------------- mounting */

static struct ivol *vol_new(void)
{
    for (u32 i = 0; i < MAX_VOL; i++)
        if (!vols[i].used)
            return &vols[i];
    return NULL;
}

/* a disc that was here before */
static int known(struct ioreq *ir, const struct ivol *v)
{
    for (u32 i = 0; i < MAX_VOL; i++)
        if (vols[i].used && vols[i].drive == v->drive && vols[i].desc == v->desc &&
            vols[i].sum[0] == v->sum[0] && vols[i].sum[1] == v->sum[1]) {
            ir->rh = (u32)vols[i].vrp;
            return fail(ir, ERROR_IFSVOL_EXISTS);
        }
    return 0;
}

/* The drive's disc as an audio disc: 0 when it is one, with the answer in
 * ir (a volume that is known already has ir_error set), or -1. */
static int cda_mount(struct ioreq *ir, struct ivol *v)
{
    int audio = 0;
    if (read_toc(v))
        return -1;
    for (u32 i = 0; i < v->ntr; i++) {
        audio |= !v->data[i];
        v->sum[1] = (v->sum[1] << 5 | v->sum[1] >> 27) ^ v->start[i + 1];
    }
    if (!audio)
        return -1;
    v->sum[0] = cda_serial(v);
    if (known(ir, v))
        return 0;
    v->blocks = v->start[v->ntr];
    static const char label[] = "Audio CD";
    for (u32 i = 0; label[i]; i++)
        v->label[i] = (u8)label[i];
    v->used = 1;
    ir->error = 0;
    ir->rh = (u32)v;
    ir->aux1 = (u32)&volfuncs;
    kprintf("isofs: %c: audio disc, %u tracks\n", 'A' + v->drive, v->ntr);
    return 0;
}

static int iso_mount(struct ioreq *ir)
{
    if (ir->flags != 0)             /* IR_FSD_MOUNT only: rd() verifies, v_disconnect frees */
        return 0;
    struct vrp *vr = (struct vrp *)ir->aux1;
    if (!vr || vr->block_size != BLK || !ios_drive_cd(ir->aux2))
        return fail(ir, 1);
    struct ivol *v = vol_new();
    if (!v)
        return fail(ir, E_NOMEM);
    memset(v, 0, sizeof *v);
    v->vrp = vr;
    v->drive = ir->aux2;
    v->gen = gen_next++;
    u32 pvd = 0, svd = 0;
    int e = 1;                      /* not ISO 9660 */
    for (u32 lba = 16; lba < 16 + 32; lba++) {
        const u8 *b = block(v, lba);
        if (!b || b[1] != 'C' || b[2] != 'D' || b[3] != '0' || b[4] != '0' || b[5] != '1') {
            e = b ? 1 : E_NOTREADY;
            pvd = 0;
            break;
        }
        if (b[0] == 255)
            break;
        if (b[0] == 1 && !pvd)
            pvd = lba;
        if (b[0] == 2 && !svd && b[88] == '%' && b[89] == '/' && (b[90] == '@' || b[90] == 'C' || b[90] == 'E'))
            svd = lba;
    }
    if (!pvd)
        return cda_mount(ir, v) ? fail(ir, e) : ir->error;
    const u8 *b = block(v, svd ? svd : pvd);
    if (!b || (u32)(b[128] | b[129] << 8) != BLK)
        return fail(ir, 1);         /* logical blocks of 2048 bytes only */
    v->desc = svd ? svd : pvd;
    sums(b, v->sum);
    if (known(ir, v))
        return ir->error;
    v->joliet = svd != 0;
    v->blocks = le32(b + 80);
    v->root = le32(b + 156 + 2);
    v->rootlen = le32(b + 156 + 10);
    u32 n = 0;
    if (v->joliet)
        for (u32 i = 0; i + 1 < 32; i += 2)
            v->label[n++] = (u16)(b[40 + i] << 8 | b[41 + i]);
    else
        for (u32 i = 0; i < 32; i++)
            v->label[n++] = b[40 + i];
    while (n && (v->label[n - 1] == ' ' || !v->label[n - 1]))
        n--;
    v->label[n] = 0;
    v->used = 1;
    ir->rh = (u32)v;
    ir->aux1 = (u32)&volfuncs;
    kprintf("isofs: %c: ISO 9660%s, %u blocks\n", 'A' + v->drive, v->joliet ? " + Joliet" : "", v->blocks);
    return 0;
}

/* For MSCDEX's device calls (kfs.c): the mounted disc in drive d (0 = A:) */
static struct ivol *drive_vol(u32 d)
{
    for (u32 i = 0; i < MAX_VOL; i++)
        if (vols[i].used && vols[i].drive == d && ios_vrp_current(vols[i].vrp))
            return &vols[i];
    return NULL;
}

/* blocks of the disc in drive d, 0 if none is mounted */
u32 isofs_blocks(u32 d)
{
    struct ivol *v = drive_vol(d);
    return v ? v->blocks : 0;
}

/* n 2048-byte blocks from lba of the disc in drive d into buf (kernel
 * memory, or a VM's through its linear address): 0, or -1 */
int isofs_read(u32 d, u32 lba, u32 n, uptr buf)
{
    struct ivol *v = drive_vol(d);
    if (!v || lba >= v->blocks || n > v->blocks - lba)
        return -1;
    for (u32 i = 0; i < n; i++) {
        const u8 *b = block(v, lba + i);
        if (!b)
            return -1;
        for (u32 k = 0; k < BLK; k++)
            poke8(buf + i * BLK + k, b[k]);
    }
    return 0;
}

/* kio.c's probe of isofs_read (MSCDEX's absolute reads) */
void isofs_probe_blocks(u32 d, u32 lba, u32 n)
{
    struct ivol *v = drive_vol(d);
    int i = ios_drive_atapi(d);
    if (!v || i < 0 || lba >= v->blocks || n > v->blocks - lba)
        return;
    for (u32 k = 0; k < n; k++)
        if (!cached(v, lba + k) && !kio_has(KIO_CD + (u32)i, lba + k, 1)) {
            kio_miss(KIO_CD + (u32)i, lba + k, v->blocks - (lba + k));
            return;
        }
}

/* The serial number Windows 98 gives a CD: the volume descriptor's bytes
 * added up in four columns, the Joliet descriptor's when there is one. 0:
 * not an ISO 9660 disc. */
u32 iso_serial(struct vrp *vr)
{
    for (u32 i = 0; i < MAX_VOL; i++)
        if (vols[i].used && vols[i].vrp == vr)
            return vols[i].sum[0];
    u32 sum[2] = { 0 };
    u8 *b = heap_alloc(BLK, 0);
    for (u32 lba = 16; b && lba < 16 + 32; lba++) {
        if (ios_vrp_io(vr, lba, 1, b, 0) || b[1] != 'C' || b[2] != 'D' || b[3] != '0' || b[4] != '0' ||
            b[5] != '1' || b[0] == 255)
            break;
        int joliet = b[0] == 2 && b[88] == '%' && b[89] == '/' && (b[90] == '@' || b[90] == 'C' || b[90] == 'E');
        if (joliet || (b[0] == 1 && !sum[0]))
            sums(b, sum);
        if (joliet)
            break;
    }
    if (b)
        heap_free(b);
    return sum[0];
}

void isofs_init(void)
{
    ifs_add_fsd((u32)iso_mount, 0x20);
}
