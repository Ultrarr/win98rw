/* SPDX-License-Identifier: GPL-2.0-or-later
 * FAT through IOS: the kernel's own FAT driver (fat.c and the file nodes
 * of kfs.c, the code of the kernel's own drives) as a file system driver
 * of IFSMgr, for the FAT volumes that IOS gives to IFSMgr instead of the
 * kernel's file system (docs/cleanroom/fatfsd.md).
 *
 * IFSMgr offers it every volume an FSD of a higher priority did not
 * take. It mounts the 512-byte FAT volumes kfs set aside. The
 * volume's sectors go through IOS on its VRP (IOR_READ, IOR_WRITE with
 * IORF_LOGICAL_START_SECTOR) and are kept in the kernel's disk cache
 * under a disk number of their own (DISK_IOS0 on); IFSMgr's calls become
 * the same FAT operations the kernel's own drives use. Long names are
 * read and written as Windows 98 does (VFAT entries); a name that is 8.3
 * but for its case keeps its 8.3 name without a numeric tail and gets a
 * long name for the case. */
#include "kernel.h"
#include "kfs.h"
#include "ios.h"
#include "ifs.h"
#include "ifsfsd.h"

#pragma GCC diagnostic ignored "-Waddress-of-packed-member"

#define RUN 64                      /* sectors per IOS request: 32 KiB, within the VRP's 17 descriptors */

static struct fvol {
    struct vrp *vrp;
    u32 used, drive, vi, sectors;
    int rm;                         /* on a removable disk: several volumes per drive, each with its VRP */
} fv[IOSDISK_MAX];

static u32 dev_of(const struct fvol *f) { return DISK_IOS0 + (u32)(f - fv); }
static struct vol *V(const struct fvol *f) { return &vols[f->vi]; }

/* ------------------------------------------------- sectors through IOS */

u64 iosdisk_sectors(u32 dev)
{
    u32 k = dev - DISK_IOS0;
    return k < IOSDISK_MAX && fv[k].vrp ? fv[k].sectors : 0;
}

int iosdisk_rw(u32 dev, u64 lba, u32 n, void *buf, int write)
{
    u32 k = dev - DISK_IOS0;
    if (k >= IOSDISK_MAX || !fv[k].vrp || lba > fv[k].sectors || n > fv[k].sectors - lba)
        return -1;
    u8 *p = buf;
    while (n) {
        u32 c = n < RUN ? n : RUN;
        if (ios_vrp_io(fv[k].vrp, (u32)lba, c, p, write))
            return -1;
        lba += c, p += c * 512, n -= c;
    }
    return 0;
}

/* The drive's own cache onto the medium: a request to the port driver,
 * the kernel's or Windows 98's. One that does not know the request has
 * nothing to be asked for. */
int iosdisk_flush(u32 dev)
{
    u32 k = dev - DISK_IOS0;
    if (k >= IOSDISK_MAX || !fv[k].vrp)
        return 0;
    int st = ios_vrp_flush(fv[k].vrp);
    return st != IORS_SUCCESS && st != IORS_INVALID_COMMAND ? -1 : 0;
}

/* ------------------------------------------------------------- names */

static u16 up16(u16 c) { return ifs_upcase(c); }

struct elem { const u16 *s; u32 n; };

static void elem_at(const u8 *pp, u32 off, struct elem *e)
{
    e->s = (const u16 *)(pp + off + 2);
    e->n = (*(const u16 *)(pp + off) - 2u) / 2;
}

/* the last element's offset in a parsed path, 0 for the root */
static u32 last_off(const u8 *pp)
{
    u32 last = *(const u16 *)(pp + 2);
    return last < *(const u16 *)pp ? last : 0;
}

static u8 oem_up(u16 c)
{
    c = up16(c);
    return c < 0x80 ? (u8)c : ifs_uni_to_oem(c);
}

/* Is the name 8.3 as it stands (one period, short parts, characters of
 * the code page)? Then 1, its FCB form in upper case, and *cased set if
 * the name is not all upper case (a long name keeps its case). */
static int to_fcb(const u16 *s, u32 n, u8 *fcb, int *cased)
{
    u32 dot = n;
    *cased = 0;
    for (u32 i = 0; i < n; i++)
        if (s[i] == '.') {
            if (dot != n)
                return 0;
            dot = i;
        }
    if (!dot || dot > 8 || (dot < n && (n - dot - 1 < 1 || n - dot - 1 > 3)))
        return 0;
    memset(fcb, ' ', 11);
    for (u32 i = 0, k = 0; i < n; i++) {
        if (i == dot) {
            k = 8;
            continue;
        }
        u8 b = oem_up(s[i]);
        if (!b || ifs_bad83(s[i]))
            return 0;
        if (up16(s[i]) != s[i])
            *cased = 1;
        fcb[k++] = b;
    }
    return 1;
}

/* A Win32 create on a kernel drive can supply an exact short name
 * plus a VFAT slot for case. Only the exact alias may bypass ~n. */
int fat_exact_alias(const u8 *name, const struct lname *ln)
{
    u8 fcb[11];
    int cased;
    if (!to_fcb(ln->c, ln->n, fcb, &cased))
        return 0;
    for (u32 i = 0; i < 11; i++)
        if (name[i] != fcb[i])
            return 0;
    return 1;
}

/* the basis of an 8.3 name for a long name (the FAT specification's
 * basis-name rule): upper case, no spaces, no leading periods, no
 * periods but the last, characters with no 8.3 form or not in the code
 * page as "_", 8 before the last period and 3 after it */
static void make_basis(const u16 *s, u32 n, u8 *fcb)
{
    while (n > 1 && (*s == '.' || *s == ' '))
        s++, n--;                   /* ".name" is a name, not an extension */
    u32 last = n;
    for (u32 i = 0; i < n; i++)
        if (s[i] == '.')
            last = i;
    memset(fcb, ' ', 11);
    u32 k = 0;
    for (u32 i = 0; i < last && k < 8; i++) {
        if (s[i] == ' ' || s[i] == '.')
            continue;
        u8 b = oem_up(s[i]);
        fcb[k++] = !b || ifs_bad83(s[i]) ? '_' : b;
    }
    if (!k)
        fcb[k++] = '_';
    k = 8;
    for (u32 i = last + 1; i < n && k < 11; i++) {
        if (s[i] == ' ')
            continue;
        u8 b = oem_up(s[i]);
        fcb[k++] = !b || ifs_bad83(s[i]) ? '_' : b;
    }
}

/* an 8.3 entry's name as Unicode "NAME.EXT"; its length */
u32 ifs_fcb_uni(const u8 *fcb, u16 *out)
{
    u32 n = 0;
    for (u32 i = 0; i < 8 && fcb[i] != ' '; i++)
        out[n++] = ifs_oem_to_uni(fcb[i]);
    if (fcb[8] != ' ') {
        out[n++] = '.';
        for (u32 i = 8; i < 11 && fcb[i] != ' '; i++)
            out[n++] = ifs_oem_to_uni(fcb[i]);
    }
    out[n] = 0;
    return n;
}

static int same_ci(const u16 *a, u32 an, const u16 *b, u32 bn)
{
    if (an != bn)
        return 0;
    for (u32 i = 0; i < an; i++)
        if (up16(a[i]) != up16(b[i]))
            return 0;
    return 1;
}

static const u8 any[12] = "???????????";

/* an element in directory dir: by its 8.3 name, else by a long name */
static int find_elem(struct vol *v, u32 dir, const struct elem *el, struct dirent *e, struct dpos *pos)
{
    u8 fcb[11];
    int cased, k;
    if (to_fcb(el->s, el->n, fcb, &cased) && (k = fat_lookup(v, dir, fcb, e, pos)) != E_FNF)
        return k;
    u32 idx = 0;
    static struct lname ln LAZY(fatfsd);
    while (!(k = fat_dir_next(v, dir, &idx, any, A_HID | A_SYS | A_DIR, e, pos)))
        if (pos->lfn != pos->idx && !fat_long_name(v, pos, e, &ln) && same_ci(ln.c, ln.n, el->s, el->n))
            return 0;
    return k == E_NOMORE ? E_FNF : k;
}

static u32 dir_clus(struct vol *v, const struct dirent *e)
{
    u32 c = dent_clus(e, v);
    return v->type == 32 && c == v->rootclus ? 0 : c;
}

struct hit {
    u32 parent;                     /* the directory the last element is (or would be) in */
    int root;                       /* the path is the root */
    struct dirent e;
    struct dpos pos;
};

/* the entry of the path's first `upto` bytes of elements: 0, E_PNF (a
 * directory on the way is missing), E_FNF (the last one is) */
static int lookup(struct vol *v, const u8 *pp, u32 upto, struct hit *h)
{
    u32 total = *(const u16 *)pp, off = 4, dir = 0;
    h->root = 1;
    h->parent = 0;
    while (off < total && off < upto) {
        if (!h->root && !(h->e.attr & A_DIR))
            return E_PNF;
        struct elem el;
        elem_at(pp, off, &el);
        h->parent = dir;
        int k = find_elem(v, dir, &el, &h->e, &h->pos);
        off += *(const u16 *)(pp + off);
        if (k == E_FNF)
            return off < total && off < upto ? E_PNF : E_FNF;
        if (k)
            return k;
        h->root = 0;
        dir = dir_clus(v, &h->e);
    }
    return 0;
}

/* The new name of the path's last element in directory dir: its 8.3
 * form, the long name if it needs one, and whether the 8.3 name is kept
 * as it is (no numeric tail). keep: the caller's case (ir_uFName) when
 * it is the same element; lfn: a long-name call. 0 or E_ACC. */
static int new_name(struct vol *v, u32 dir, const u8 *pp, const u16 *keep, int lfn, u8 *fcb,
                    struct lname *ln, const struct lname **lp, int *tail)
{
    struct elem el;
    u32 off = last_off(pp);
    if (!off)
        return E_ACC;
    elem_at(pp, off, &el);
    u32 kn = 0;
    while (keep && kn < 256 && keep[kn])
        kn++;
    const u16 *s = keep && same_ci(keep, kn, el.s, el.n) ? keep : el.s;
    if (el.n > 255)
        return E_ACC;
    int cased;
    *lp = NULL;
    *tail = 0;
    if (to_fcb(s, el.n, fcb, &cased) && (!cased || !lfn))
        return 0;                   /* a plain 8.3 name */
    if (!lfn) {
        make_basis(s, el.n, fcb);   /* a short-name call: the name cut as DOS cuts it */
        return 0;
    }
    ln->n = (u16)el.n;
    memcpy(ln->c, s, 2 * el.n);
    *lp = ln;
    if (to_fcb(s, el.n, fcb, &cased)) {
        struct dirent e;
        struct dpos p;
        int k = fat_lookup(v, dir, fcb, &e, &p);
        if (k == E_FNF)
            return 0;               /* 8.3 but for its case: that 8.3 name, no tail */
        if (k)
            return k;
    }
    make_basis(s, el.n, fcb);
    *tail = 1;
    return 0;
}

/* ------------------------------------------------------ handle functions */

struct fil { struct fvol *f; void *node; struct dpos pos; u32 mode; int counted, keep_used; };
struct srch {
    struct fvol *f;
    u32 dir, idx, attr, label_done;
    u16 pat[262];
};

/* Somebody else's locked bytes in a transfer: E_LOCK, else 0. VxDs are not
 * kept out, as on the kernel's own drives. */
static int locked(const struct ioreq *ir, const struct fil *f, int write)
{
    return f->counted ? kfs_fsd_range(f->node, ir->fh, ir->pid, ir->pos, ir->length, write) : 0;
}

static int f_read(struct ioreq *ir)
{
    struct fil *f = (struct fil *)ir->fh;
    u32 done = 0;
    int k = locked(ir, f, 0);
    if (!k)
        k = kfs_fsd_read(f->node, ir->pos, (void *)ir->data, ir->length, &done);
    if (k)
        return fsd_fail(ir, k == E_GEN ? 0x1E : k);
    ir->length = done;
    ir->pos += done;
    return 0;
}

/* the node behind handle fh of the FSD whose read function is fn, if it is this one */
void *fatfsd_node(u32 fn, u32 fh) { return fn == (u32)f_read ? ((struct fil *)fh)->node : NULL; }

static int f_write(struct ioreq *ir)
{
    struct fil *f = (struct fil *)ir->fh;
    u32 done = 0;
    int k = locked(ir, f, 1);
    if (k)
        return fsd_fail(ir, k);
    if (!ir->length) {              /* the end of the file at pos */
        k = kfs_fsd_trunc(f->node, ir->pos);
    } else
        k = kfs_fsd_write(f->node, ir->pos, (const void *)ir->data, ir->length, &done);
    if (k && !done)
        return fsd_fail(ir, k == E_FULL ? 0x70 : k == E_GEN ? 0x1D : k);
    ir->length = done;              /* a short write: what fitted (the disk is full) */
    ir->pos += done;
    return 0;
}

static int f_seek(struct ioreq *ir)
{
    struct fil *f = (struct fil *)ir->fh;
    if (ir->flags == FILE_END)
        ir->pos += kfs_node_size(f->node);
    return 0;
}

static int f_close(struct ioreq *ir)
{
    struct fil *f = (struct fil *)ir->fh;
    if (ir->flags == CLOSE_FOR_PROCESS)
        kfs_fsd_unlock_all(f->node, ir->fh, ir->pid);
    if (ir->flags == CLOSE_FINAL) {
        kfs_fsd_unlock_all(f->node, ir->fh, 0);
        if (f->counted) {
            kfs_fsd_count(f->node, f->mode, -1);
            if (!f->keep_used)
                kfs_fsd_used(f->node);
        }
        kfs_fsd_put(f->node);
        heap_free(f);
    }
    return 0;
}

static int f_commit(struct ioreq *ir)
{
    struct fil *f = (struct fil *)ir->fh;
    return kfs_fsd_commit(f->node) ? fsd_fail(ir, 0x1D) : 0;
}

static int f_lock(struct ioreq *ir)
{
    struct fil *f = (struct fil *)ir->fh;
    int k = ir->flags == UNLOCK_REGION ? kfs_fsd_unlock(f->node, ir->fh, ir->pid, ir->pos, ir->aux2)
                                       : kfs_fsd_lock(f->node, ir->fh, ir->pid, ir->pos, ir->aux2, ir->options);
    return k ? fsd_fail(ir, k) : 0;
}

static int f_times(struct ioreq *ir)
{
    struct fil *f = (struct fil *)ir->fh;
    struct dirent e;
    kfs_fsd_info(f->node, &e);
    switch (ir->flags) {
    case GET_MODIFY_DATETIME: ir->aux2 = (u32)e.date << 16 | e.time; break;
    case GET_LAST_ACCESS_DATETIME: ir->aux2 = (u32)e.adate << 16; break;
    case GET_CREATION_DATETIME:
        ir->aux2 = (u32)e.cdate << 16 | e.ctime;
        ir->options = e.ctime_ms;
        break;
    case SET_MODIFY_DATETIME: case SET_LAST_ACCESS_DATETIME: case SET_CREATION_DATETIME:
        if (kfs_fsd_set_time(f->node, ir->flags, ir->aux2, ir->options))
            return fsd_fail(ir, 0x1D);
        f->keep_used |= ir->flags == SET_LAST_ACCESS_DATETIME;
    }
    return 0;
}

/* an entry's three times as FILETIMEs; one it does not have is 0 */
static void fill_times(const struct dirent *e, u32 *made, u32 *used, u32 *written)
{
    fsd_time(written, (u32)e->date << 16 | e->time);
    fsd_time(made, (u32)e->cdate << 16 | e->ctime);
    fsd_time(used, (u32)e->adate << 16);
    if (e->ctime_ms < 200 && (made[0] | made[1])) {
        u32 lo = made[0] + e->ctime_ms * 100000u;
        made[1] += lo < made[0];
        made[0] = lo;
    }
}

/* a file's index (BY_HANDLE_FILE_INFORMATION): where its entry lies */
static u32 index_of(const struct dpos *p) { return p->sec << 4 | p->off >> 5; }

static int f_enum(struct ioreq *ir)
{
    struct fil *f = (struct fil *)ir->fh;
    if (ir->flags != ENUMH_GETFILEINFO)
        return fsd_fail(ir, 1);
    struct dirent e;
    kfs_fsd_info(f->node, &e);
    struct byhandle *b = (struct byhandle *)ir->data;
    memset(b, 0, sizeof *b);
    b->attr = e.attr;
    fill_times(&e, b->ctime, b->atime, b->wtime);
    b->serial = V(f->f)->serial;
    b->size_lo = e.size;
    b->links = 1;
    b->idx_lo = index_of(&f->pos);
    return 0;
}

static const struct hndlmisc file_misc = {
    IFS_VERSION, IFS_REVISION, 8,
    { (u32)f_seek, (u32)f_close, (u32)f_commit, (u32)f_lock, (u32)f_times, 0, 0, (u32)f_enum },
};

static void fill_find(struct w32find *fd, struct vol *v, struct dirent *e, const struct dpos *pos)
{
    kfs_fsd_entry((u32)(v - vols), pos, e);     /* the size and time it has now */
    static struct lname ln LAZY(fatfsd);
    memset(fd, 0, sizeof *fd);
    fd->attr = e->attr;
    fill_times(e, fd->ctime, fd->atime, fd->wtime);
    fd->size_lo = e->attr & A_DIR ? 0 : e->size;
    if (pos->lfn != pos->idx && !fat_long_name(v, pos, e, &ln)) {
        memcpy(fd->name, ln.c, 2 * ln.n);
        fd->name[ln.n] = 0;
        ifs_fcb_uni(e->name, fd->alt);
    } else
        ifs_fcb_uni(e->name, fd->name);
}

/* does the entry's answer match a search's pattern? */
static int matches(const u16 *pat, const struct w32find *fd)
{
    u16 un[262], ua[14];
    u32 i = 0;
    for (; fd->name[i] && i < 260; i++)
        un[i] = up16(fd->name[i]);
    un[i] = 0;
    for (i = 0; fd->alt[i] && i < 13; i++)
        ua[i] = up16(fd->alt[i]);
    ua[i] = 0;
    return fsd_match(pat, un, ua);
}

static int find_next(struct ioreq *ir)
{
    struct srch *s = (struct srch *)ir->fh;
    struct vol *v = V(s->f);
    struct w32find *fd = (struct w32find *)ir->data;
    struct dirent e;
    struct dpos pos;
    int k;
    if (!s->label_done) {
        s->label_done = 1;
        u32 idx = 0;
        if ((s->attr & 0x08) && fsd_attr_ok(s->attr, 0x08) && !fat_dir_next(v, 0, &idx, any, A_VOL, &e, &pos)) {
            memset(fd, 0, sizeof *fd);
            fd->attr = 0x08;
            u32 n = 0;
            for (u32 i = 0; i < 11; i++)
                fd->name[n++] = ifs_oem_to_uni(e.name[i]);
            while (n && fd->name[n - 1] == ' ')
                n--;
            fd->name[n] = 0;
            return 0;
        }
    }
    while (!(k = fat_dir_next(v, s->dir, &s->idx, any, A_HID | A_SYS | A_DIR, &e, &pos))) {
        if (!fsd_attr_ok(s->attr, e.attr))
            continue;
        fill_find(fd, v, &e, &pos);
        if (matches(s->pat, fd))
            return 0;
    }
    return fsd_fail(ir, k == E_NOMORE ? E_NOMORE : E_NOTREADY);
}

/* ------------------------------------------------------ volume functions */

static int keep_case(const struct ioreq *ir) { return (ir->length & FILE_FLAG_KEEP_CASE) != 0; }

static int v_open(struct ioreq *ir)
{
    struct fvol *f = (struct fvol *)ir->rh;
    struct vol *v = V(f);
    const u8 *pp = (const u8 *)ir->ppath;
    u32 act = ir->options & 0xFF, taken = 1;
    int who = ifs_who(ir->sfn);
    if (*(const u16 *)pp <= 4)
        return fsd_fail(ir, E_ACC);
    struct hit h;
    struct fil *fl = NULL;
    int k = lookup(v, pp, 0xFFFF, &h);
    if (k == E_FNF) {
        if (!(act & 0x10))
            return fsd_fail(ir, E_FNF);
        u8 fcb[11];
        static struct lname ln LAZY(fatfsd);
        const struct lname *lp;
        int tail;
        if ((k = new_name(v, h.parent, pp, (const u16 *)ir->aux2, keep_case(ir), fcb, &ln, &lp, &tail)) != 0)
            return fsd_fail(ir, k);
        if (!lp && fat_lookup(v, h.parent, fcb, &h.e, &h.pos) != E_FNF)
            return fsd_fail(ir, E_ACC);     /* a short-name call's cut name is taken */
        /* A failed open must not leave a new name behind. */
        if (!kfs_node_available())
            return fsd_fail(ir, E_MANY);
        fl = heap_alloc(sizeof *fl, 1);
        if (!fl)
            return fsd_fail(ir, E_MEM);
        k = fat_create(v, h.parent, fcb, lp, (u8)((ir->length & (A_RO | A_HID | A_SYS)) | A_ARC), 0,
                       &h.e, &h.pos, tail);
        if (k) {
            heap_free(fl);
            return fsd_fail(ir, k == E_FULL ? 0x70 : k);
        }
        /* the new file: an open by whoever may, of what cannot be refused */
        if (!(fl->node = kfs_fsd_node(f->vi, &h.pos, &h.e))) {
            heap_free(fl);
            return fsd_fail(ir, E_MANY);
        }
        taken = 2;                  /* ACTION_CREATED */
        if (who != IFS_R0)
            kfs_fsd_count(fl->node, ir->flags, 1);
    } else if (k)
        return fsd_fail(ir, k);
    else {
        if (!(fl = heap_alloc(sizeof *fl, 1)))
            return fsd_fail(ir, E_MEM);
        /* ir_options answers as *taken does: 1 opened, 3 replaced */
        k = kfs_fsd_open(f->vi, &h.pos, &h.e, ir->flags, act, (u8)ir->length, who, &fl->node, &taken);
        if (k) {
            heap_free(fl);
            return fsd_fail(ir, k);
        }
    }
    fl->f = f;
    fl->pos = h.pos;
    fl->mode = ir->flags;
    fl->counted = who != IFS_R0;
    struct dirent now;
    kfs_fsd_info(fl->node, &now);
    struct hndlfunc *hf = (struct hndlfunc *)ir->aux1;
    hf->read = (u32)f_read;
    hf->write = (u32)f_write;
    hf->misc = (u32)&file_misc;
    ir->fh = (u32)fl;
    ir->pos = now.size;
    ir->length = now.attr;
    ir->aux2 = (u32)now.date << 16 | now.time;
    ir->options = (u16)taken;
    return 0;
}

static int v_findopen(struct ioreq *ir)
{
    struct fvol *f = (struct fvol *)ir->rh;
    struct vol *v = V(f);
    const u8 *pp = (const u8 *)ir->ppath;
    u32 last = *(const u16 *)(pp + 2);
    struct hit h;
    int k = lookup(v, pp, last, &h);
    if (k == E_NOTREADY || k == E_GEN)
        return fsd_fail(ir, E_NOTREADY);
    if (k || (!h.root && !(h.e.attr & A_DIR)))
        return fsd_fail(ir, E_PNF);
    struct srch *s = heap_alloc(sizeof *s, 1);
    if (!s)
        return fsd_fail(ir, E_MEM);
    s->f = f;
    s->dir = h.root ? 0 : dir_clus(v, &h.e);
    s->attr = ir->length & 0xFFFF;
    s->label_done = !h.root;        /* the label is in the root only */
    fsd_pattern(pp, s->pat, 260);
    struct hndlfunc *hf = (struct hndlfunc *)ir->aux1;
    hf->read = (u32)find_next;
    hf->write = 0;
    hf->misc = (u32)&fsd_find_misc;
    ir->fh = (u32)s;
    if (find_next(ir)) {
        int e = ir->error == E_NOTREADY ? E_NOTREADY : E_FNF;
        heap_free(s);
        ir->error = 0;
        return fsd_fail(ir, e);
    }
    return 0;
}

static int v_attrib(struct ioreq *ir)
{
    struct fvol *f = (struct fvol *)ir->rh;
    struct vol *v = V(f);
    struct hit h;
    int k = lookup(v, (const u8 *)ir->ppath, 0xFFFF, &h);
    if (k)
        return fsd_fail(ir, k);
    if (ir->flags == GET_ATTRIBUTES) {
        ir->length = h.root ? A_DIR : h.e.attr;
        return 0;
    }
    if (ir->flags == SET_ATTRIBUTES) {
        if (h.root)
            return fsd_fail(ir, E_ACC);
        h.e.attr = (u8)((h.e.attr & (A_DIR | A_VOL)) | (ir->length & 0x27));
        kfs_fsd_set_attr(f->vi, &h.pos, h.e.attr);
        return fat_put_dirent(v, &h.pos, &h.e) ? fsd_fail(ir, 0x1D) : 0;
    }
    return fsd_fail(ir, 1);
}

static int v_dir(struct ioreq *ir)
{
    struct fvol *f = (struct fvol *)ir->rh;
    struct vol *v = V(f);
    const u8 *pp = (const u8 *)ir->ppath;
    struct hit h;
    int k = lookup(v, pp, 0xFFFF, &h);
    if (ir->flags == 2) {           /* CHECK_DIR */
        if (k == E_NOTREADY || k == E_GEN)
            return fsd_fail(ir, E_NOTREADY);
        return !k && (h.root || (h.e.attr & A_DIR)) ? 0 : fsd_fail(ir, E_PNF);
    }
    if (ir->flags == 0) {           /* CREATE_DIR */
        if (!k)
            return fsd_fail(ir, E_ACC);
        if (k != E_FNF)
            return fsd_fail(ir, k);
        u8 fcb[11];
        static struct lname ln LAZY(fatfsd);
        const struct lname *lp;
        int tail;
        if ((k = new_name(v, h.parent, pp, (const u16 *)ir->aux2, keep_case(ir), fcb, &ln, &lp, &tail)) != 0)
            return fsd_fail(ir, k);
        k = fat_mkdir(v, h.parent, fcb, lp, tail);
        return k ? fsd_fail(ir, k == E_FULL ? 0x70 : k) : 0;
    }
    if (ir->flags == 1) {           /* DELETE_DIR */
        if (k)
            return fsd_fail(ir, k == E_FNF ? E_PNF : k);
        if (h.root || !(h.e.attr & A_DIR))
            return fsd_fail(ir, E_PNF);
        k = fat_rmdir(v, h.parent, h.e.name);
        return k ? fsd_fail(ir, k) : 0;
    }
    return fsd_fail(ir, 1);
}

static int v_delete(struct ioreq *ir)
{
    struct fvol *f = (struct fvol *)ir->rh;
    struct vol *v = V(f);
    const u8 *pp = (const u8 *)ir->ppath;
    struct hit h;
    int k;
    if (ir->length & FILE_FLAG_WILDCARDS) {
        /* every file the last element matches (DEL *.TXT) */
        u32 last = *(const u16 *)(pp + 2), total = *(const u16 *)pp;
        if ((k = lookup(v, pp, last, &h)) != 0 || (!h.root && !(h.e.attr & A_DIR)) || last >= total)
            return fsd_fail(ir, k && k != E_FNF ? k : E_PNF);
        u16 pat[262];
        fsd_pattern(pp, pat, 260);
        u32 dir = h.root ? 0 : dir_clus(v, &h.e), idx = 0, gone = 0, denied = 0;
        static struct w32find fd LAZY(fatfsd);
        while (!(k = fat_dir_next(v, dir, &idx, any, ir->length & (A_HID | A_SYS), &h.e, &h.pos))) {
            fill_find(&fd, v, &h.e, &h.pos);
            if (!matches(pat, &fd))
                continue;
            if ((h.e.attr & A_RO) || kfs_fsd_open_at(f->vi, &h.pos)) {
                denied = 1;
                continue;
            }
            if ((k = fat_unlink(v, &h.pos, 1)) != 0)
                return fsd_fail(ir, k);
            gone++;
        }
        if (k != E_NOMORE)
            return fsd_fail(ir, k);
        return gone ? 0 : fsd_fail(ir, denied ? E_ACC : E_FNF);
    }
    if ((k = lookup(v, pp, 0xFFFF, &h)) != 0)
        return fsd_fail(ir, k);
    if (h.root || (h.e.attr & (A_DIR | A_VOL | A_RO)))
        return fsd_fail(ir, E_ACC);
    if (kfs_fsd_open_at(f->vi, &h.pos))
        return fsd_fail(ir, E_ACC);     /* open: as SE's VFAT */
    return (k = fat_unlink(v, &h.pos, 1)) != 0 ? fsd_fail(ir, k) : 0;
}

static int v_rename(struct ioreq *ir)
{
    struct fvol *f = (struct fvol *)ir->rh;
    struct vol *v = V(f);
    const u8 *pp = (const u8 *)ir->ppath, *p2 = (const u8 *)ir->aux1;
    if ((ir->length | ir->pos) & FILE_FLAG_WILDCARDS)
        return fsd_fail(ir, E_FNF);     /* one file at a time (our choice) */
    struct hit s, d;
    int k = lookup(v, pp, 0xFFFF, &s);
    if (k)
        return fsd_fail(ir, k);
    if (s.root || (s.e.attr & A_VOL) || s.e.name[0] == '.')
        return fsd_fail(ir, E_ACC);
    if (kfs_fsd_open_at(f->vi, &s.pos))
        return fsd_fail(ir, E_ACC);
    k = lookup(v, p2, 0xFFFF, &d);
    if (k && k != E_FNF)
        return fsd_fail(ir, k);
    int same = !k;
    if (same && (d.root || d.pos.sec != s.pos.sec || d.pos.off != s.pos.off))
        return fsd_fail(ir, E_ACC);     /* the new name is taken */
    u8 fcb[11];
    static struct lname ln LAZY(fatfsd);
    const struct lname *lp;
    int tail;
    int lfn = (ir->pos & FILE_FLAG_KEEP_CASE) != 0 || keep_case(ir);
    if ((k = new_name(v, d.parent, p2, (const u16 *)ir->aux2, lfn, fcb, &ln, &lp, &tail)) != 0)
        return fsd_fail(ir, k);
    if (same)
        k = fat_recase(v, &s.pos, &s.e, lp);
    else
        k = fat_rename(v, s.parent, s.e.name, d.parent, fcb, lp, tail);
    return k ? fsd_fail(ir, k == E_DIRFULL ? E_ACC : k) : 0;
}

static int v_diskinfo(struct ioreq *ir)
{
    struct fvol *f = (struct fvol *)ir->rh;
    struct vol *v = V(f);
    ir->length = 512;
    ir->pos = v->nclus;
    ir->options = (u16)v->spc;
    ir->aux2 = fat_free(v);
    return 0;
}

static int v_flush(struct ioreq *ir)
{
    struct fvol *f = (struct fvol *)ir->rh;
    return kfs_fsd_flush(f->vi) ? fsd_fail(ir, 0x1D) : 0;
}

/* IFSMgr gives the volume up: another disk is in the drive and nothing
 * of this one is open */
static int v_disconnect(struct ioreq *ir)
{
    struct fvol *f = (struct fvol *)ir->rh;
    if (f->used) {
        kfs_fsd_unmount(f->vi);
        f->used = 0;
        f->vrp = NULL;
    }
    return 0;
}


static const struct volfunc volfuncs = {
    IFS_VERSION, IFS_REVISION, 15,
    { (u32)v_delete, (u32)v_dir, (u32)v_attrib, (u32)v_flush, (u32)v_diskinfo, (u32)v_open, (u32)v_rename,
      (u32)fsd_nofunc, (u32)fsd_nofunc, (u32)v_disconnect, (u32)fsd_nofunc, (u32)fsd_nofunc, (u32)fsd_nofunc,
      (u32)v_findopen, (u32)fsd_nofunc },
};

int fatfsd_is(const void *vf) { return vf == &volfuncs; }

/* -------------------------------------------------------------- mounting */


static int fat_mount_fsd(struct ioreq *ir)
{
    if (ir->flags != IR_FSD_MOUNT)
        return 0;                   /* the rest needs nothing of ours */
    struct vrp *vr = (struct vrp *)ir->aux1;
    if (!vr || vr->block_size != 512)
        return fsd_fail(ir, 1);
    u32 tot = kfs_fsd_sectors(ir->aux2, vr->partition_offset);
    if (!tot)
        return fsd_fail(ir, 1);
    struct fvol *f = NULL;
    int rm = ios_drive(ir->aux2) == 2;
    for (u32 i = 0; i < IOSDISK_MAX; i++)
        if (!rm && fv[i].used && fv[i].drive == ir->aux2) {
            /* A fixed disk has the medium it had: the volume goes on, with
             * the changes that could not be written yet. This answer also
             * keeps the FSDs after this one from taking the drive. */
            kfs_fsd_again(fv[i].vi);
            ir->rh = (u32)fv[i].vrp;
            return fsd_fail(ir, ERROR_IFSVOL_EXISTS);
        }
    for (u32 i = 0; i < IOSDISK_MAX && !f; i++)
        if (!fv[i].vrp)
            f = &fv[i];
    if (!f)
        return fsd_fail(ir, E_MEM);
    f->vrp = vr;
    f->sectors = tot;
    bc_drop(dev_of(f));             /* what an earlier mount kept is not trusted */
    int vi = kfs_fsd_mount(dev_of(f), tot, rm);
    if (vi < 0) {
        f->vrp = NULL;
        return fsd_fail(ir, 1);
    }
    for (u32 i = 0; i < IOSDISK_MAX && rm; i++)
        if (fv[i].used && fv[i].rm && fv[i].drive == ir->aux2 && V(&fv[i])->bootsum == vols[vi].bootsum) {
            /* the disk that was here before */
            kfs_fsd_unmount((u32)vi);
            f->vrp = NULL;
            kfs_fsd_again(fv[i].vi);
            ir->rh = (u32)fv[i].vrp;
            return fsd_fail(ir, ERROR_IFSVOL_EXISTS);
        }
    f->rm = rm;
    f->vi = (u32)vi;
    f->used = 1;
    f->drive = ir->aux2;
    ir->rh = (u32)f;
    ir->aux1 = (u32)&volfuncs;
    struct vol *v = V(f);
    kprintf("fatfsd: %c: FAT%u through IOS, %u clusters of %u sectors\n", 'A' + f->drive, v->type, v->nclus, v->spc);
    return 0;
}

/* Below an FSD's own priority (IFSMgr_RegisterMount: 40h), so that
 * Windows 98's VFAT takes the volume when it is loaded; above the
 * kernel's ISO 9660 driver (our choice) */
INIT void fatfsd_init(void)
{
    ifs_add_fsd((u32)fat_mount_fsd, 0x30);
}
