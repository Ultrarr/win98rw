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
 * Blocks are read through IOS (ios_vrp_io) on the volume's VRP; a few
 * recent ones are kept. */
#include "kernel.h"
#include "ios.h"
#include "ifsfsd.h"

#pragma GCC diagnostic ignored "-Waddress-of-packed-member"

#define BLK 2048
#define MAX_VOL 4
#define NCACHE 8
#define RUN 16                      /* blocks read at once into the bounce buffer */

struct ivol {
    struct vrp *vrp;
    u32 drive, used, joliet, blocks;
    u32 root, rootlen;              /* the root directory's extent and size */
    u16 label[33];
    u32 gen;                        /* a new mount: cached blocks of the old one are stale */
};
static struct ivol vols[MAX_VOL];
static u32 gen_next = 1;

static struct cblk {
    u32 gen, lba, age;
    u8 *data;
} cache[NCACHE];
static u32 age_now;
static u8 *bounce;

/* one block of the volume, through the cache; NULL if it cannot be read */
static const u8 *block(struct ivol *v, u32 lba)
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
    if (!c->data && !(c->data = heap_alloc(BLK, 0)))
        return NULL;
    c->gen = 0;
    if (ios_vrp_io(v->vrp, lba, 1, c->data, 0) && ios_vrp_io(v->vrp, lba, 1, c->data, 0))
        return NULL;                /* once more: a new disc answers "changed" first */
    c->gen = v->gen;
    c->lba = lba;
    c->age = ++age_now;
    return c->data;
}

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

/* ------------------------------------------------------- directories */

/* Walks a directory's records: the callback sees each one (not "." and
 * "..") with its 8.3 alias (empty if the name is 8.3) and stops the walk
 * by returning nonzero. Returns that value, or 0 at the end, -1 if a
 * block cannot be read. */
typedef int (*visit_fn)(struct rec *e, const u16 *alias, void *ctx);

static int walk_dir(struct ivol *v, u32 extent, u32 size, visit_fn fn, void *ctx)
{
    struct rec e;
    u16 alias[13];
    /* aliases: the earlier names' bases in this directory */
    static struct { u16 b6[7], ext[4]; } seen[256];
    u32 nseen = 0;
    for (u32 off = 0; off < size; off += BLK) {
        const u8 *b = block(v, extent + off / BLK);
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
                return fail(ir, E_NOTREADY);
            k = BLK - o;
            if (k > n - done)
                k = n - done;
            memcpy((u8 *)ir->data + done, b + o, k);
        } else {
            if (ios_vrp_io(f->v->vrp, f->extent + s, nb, bounce, 0))
                return fail(ir, E_NOTREADY);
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
    if (i < 0 || pos >= f->size)
        return;
    if (n > f->size - pos)
        n = f->size - pos;
    u32 end = f->extent + (f->size + BLK - 1) / BLK;
    for (u32 done = 0; done < n;) {
        u32 at = pos + done, s = at / BLK, o = at % BLK, lba = f->extent + s;
        u32 nb = (o + (n - done) + BLK - 1) / BLK;
        if (nb > RUN)
            nb = RUN;
        int have = kio_has(KIO_CD + (u32)i, lba, nb) || (nb == 1 && cached(f->v, lba));
        if (!have) {
            kio_miss(KIO_CD + (u32)i, lba, end - lba > nb ? end - lba : nb);
            return;
        }
        u32 k = nb * BLK - o;
        done += k < n - done ? k : n - done;
    }
}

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
            fd->attr = 0x08;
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

static int v_denied(struct ioreq *ir) { return fail(ir, E_ACC); }
static int v_nofunc(struct ioreq *ir) { return fail(ir, 1); }

static const struct volfunc volfuncs = {
    IFS_VERSION, IFS_REVISION, 15,
    { (u32)v_denied, (u32)v_dir, (u32)v_attrib, (u32)f_ok, (u32)v_diskinfo, (u32)v_open, (u32)v_denied,
      (u32)v_nofunc, (u32)v_nofunc, (u32)v_nofunc, (u32)v_nofunc, (u32)v_nofunc, (u32)v_nofunc,
      (u32)v_findopen, (u32)v_nofunc },
};

/* -------------------------------------------------------------- mounting */

static int iso_mount(struct ioreq *ir)
{
    if (ir->flags != 0)             /* IR_FSD_MOUNT only; unmounting needs nothing */
        return 0;
    struct vrp *vr = (struct vrp *)ir->aux1;
    /* our choice: the kernel's own CD-ROM drives only; Windows 98's CD
     * drivers below IOS are not served yet (docs/cleanroom/isofs.md) */
    if (!vr || vr->block_size != BLK || !ios_vrp_ours(vr))
        return fail(ir, 1);
    struct ivol *v = NULL;
    for (u32 i = 0; i < MAX_VOL; i++)
        if (vols[i].used && vols[i].drive == ir->aux2)
            v = &vols[i];           /* the drive's last disc: replaced */
    for (u32 i = 0; i < MAX_VOL && !v; i++)
        if (!vols[i].used)
            v = &vols[i];
    if (!v)
        return fail(ir, E_NOMEM);
    memset(v, 0, sizeof *v);
    v->vrp = vr;
    v->drive = ir->aux2;
    v->gen = gen_next++;
    u32 pvd = 0, svd = 0;
    for (u32 lba = 16; lba < 16 + 32; lba++) {
        const u8 *b = block(v, lba);
        if (!b)
            return fail(ir, E_NOTREADY);
        if (b[1] != 'C' || b[2] != 'D' || b[3] != '0' || b[4] != '0' || b[5] != '1')
            return fail(ir, 1);     /* not ISO 9660 */
        if (b[0] == 255)
            break;
        if (b[0] == 1 && !pvd)
            pvd = lba;
        if (b[0] == 2 && !svd && b[88] == '%' && b[89] == '/' && (b[90] == '@' || b[90] == 'C' || b[90] == 'E'))
            svd = lba;
    }
    if (!pvd)
        return fail(ir, 1);
    const u8 *b = block(v, svd ? svd : pvd);
    if (!b || (u32)(b[128] | b[129] << 8) != BLK)
        return fail(ir, 1);         /* logical blocks of 2048 bytes only */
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
        if (vols[i].used && vols[i].drive == d)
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

void isofs_init(void)
{
    ifs_add_fsd((u32)iso_mount, 0x20);
}
