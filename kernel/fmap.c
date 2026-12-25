/* SPDX-License-Identifier: GPL-2.0-or-later
 * Pages of files: the code and data of programs and DLLs, and the views of
 * file mappings, read from their files when first touched (docs/SWAP.md,
 * "Pages of files").
 *
 * KERNEL32's loader commits an image's memory as before and then hands
 * each section's pages to the kernel with the place of its data in the
 * file (vendor API 306h). Those pages become the file's (mm.c PTE_FILE):
 * not present, with the frame still promised, and the entry names a
 * segment here (a run of pages, the file, where in it the data starts and
 * how many bytes of it there are). The first touch reads the page from
 * the file through the disk cache, the rest of it zero. A page that is not
 * written afterwards (the dirty bit clear) stays a clean copy: when the
 * swap file makes room it is not written to the file but dropped, and
 * read again from the program's file on its next touch. A page that was
 * written goes to the swap file like any other.
 *
 * Programs that are never touched in full start faster and take less
 * memory: on Windows 98 too, a program's pages come from its file (VMM's
 * pager for PE images), and its code is never written to WIN386.SWP.
 *
 * Files: those on the kernel's FAT drives (kfs.c), on FAT drives that IOS
 * serves (fatfsd.c: the same nodes, on a disk of the cache), on CD-ROMs
 * that the kernel's own drivers read (isofs.c, ata.c), and on other file
 * system drivers' fixed disks (ifsmgr.c: each page is a read of the FSD's,
 * through the program's handle, which stays open). A program on a drive
 * DOS serves is read whole by the loader as before. A file on a CD is one
 * run of its volume, which stays known while pages come from it: another
 * disc's data are never taken for its own. Its clean pages do go to the
 * swap file, since the disc may be gone when they are touched next, and
 * the drive is slower than the disk. A file whose
 * pages are a program's image (306h EDX bit 31) is not written while they
 * are used (an open for writing gets the sharing error, as on Windows 98);
 * a file mapping's file may be, and its pages follow (a page not read yet
 * reads the new data; the runs are found again).
 *
 * The reads: a fault reads its page through the cache (bc_get with the
 * sectors after it, so the next pages of a section are in the cache when
 * they are touched: one disk request for 32 KiB). Never inside a call of
 * the cache itself (bc_busy) or while the kernel waits for the disk: the
 * fault is then the program's. The kernel brings in the pages of a buffer
 * it gets from a program before the disk code sees it (mm_user_ok,
 * mm_user_hold), so that does not happen in practice. */
#include "kernel.h"
#include "kfs.h"
#include "ifs.h"
#include "../common/vendor/process.h"

#define MAX_FILES 64
#define AHEAD 63                    /* sectors read after a page's first one (32 KiB in all) */
#define CALL_BACK 32                /* and before it, at a call of a system DLL (our choice) */
#define CD_AHEAD 123                /* on a CD: one command (31 blocks), a seek there takes so long */

struct ffile {
    void *node;                     /* kfs.c's node, one reference held */
    void *vol;                      /* or a CD's volume, held */
    void *on;                       /* the volume of a node on an IOS drive, held */
    u32 h;                          /* or IFSMgr's handle, held; all of them 0: free */
    u32 size;                       /* of a CD's file; its place is ext[0] */
    u32 segs;                       /* segments that use it */
    u32 images;                     /* of them, a program's image */
    struct swext *ext;              /* runs on the disk (NULL: to be found) */
    u32 next, dev;
};

struct fseg {
    u32 refs;                       /* pages: entries of the file's and frames with a clean copy */
    uptr lin;                       /* its first page */
    u32 off, len;                   /* where its data is in the file, and how many bytes */
    u16 file;                       /* index + 1 */
    u8 image;
};

static struct ffile files[MAX_FILES];
static u32 files_top;               /* no used one from here on */
static struct fseg *segs;           /* kernel heap; id - 1 */
static u32 nsegs, segs_cap, seg_hint;
static u32 st_read, st_fail, st_segs;

static struct fseg *seg_of(u32 id)
{
    if (!id || id > nsegs || !segs[id - 1].refs)
        panic("fmap: segment %u is not in use", id);
    return &segs[id - 1];
}

static void file_drop_runs(struct ffile *f)
{
    heap_free(f->ext);
    f->ext = NULL;
    f->next = 0;
}

static int file_used(const struct ffile *f) { return f->node || f->vol || f->h; }

/* nothing uses it any more: the node or the volume goes */
static void file_free(struct ffile *f)
{
    file_drop_runs(f);
    if (f->vol)
        ifs_vol_put(f->vol);
    else if (f->h)
        ifs_page_put(f->h);
    else {
        kfs_node_flags(f->node, 0, 0);
        kfs_node_release(f->node);
        if (f->on)
            ifs_vol_put(f->on);
    }
    f->node = f->vol = f->on = NULL;
    f->h = 0;
}

static void file_release(struct ffile *f)
{
    if (!--f->segs)
        file_free(f);
}

static int file_readable(const struct ffile *f) { return !f->node || kfs_node_readable(f->node); }

static u32 file_size(const struct ffile *f)
{
    u32 size = f->size;
    if (f->h)
        ifs_size(f->h, &size);
    return f->node ? kfs_node_size(f->node) : size;
}

void fmap_unref(u32 id)
{
    struct fseg *s = seg_of(id);
    if (--s->refs)
        return;
    struct ffile *f = &files[s->file - 1];
    if (s->image && !--f->images && f->node)
        kfs_node_flags(f->node, 0, 1);
    file_release(f);
    if (id - 1 < seg_hint)
        seg_hint = id - 1;
    st_segs--;
}

/* kfs.c: a file pages come from was written or cut: its runs are found
 * again at the next read */
void fmap_file_changed(void *node)
{
    for (u32 i = 0; i < MAX_FILES; i++)
        if (files[i].node && files[i].node == node)
            file_drop_runs(&files[i]);
}

int fmap_rereadable(u32 id)
{
    struct fseg *s = seg_of(id);
    struct ffile *f = &files[s->file - 1];
    /* Not one that IOS or an FSD reads: that takes memory, which is short */
    return f->node && !f->on && kfs_node_readable(f->node);
}

static int find_runs(struct ffile *f)
{
    u32 n, dev;
    if (kfs_node_runs(f->node, NULL, 0, &n, &dev))
        return -1;
    if (!n)
        return 0;
    struct swext *e = heap_alloc(n * sizeof *e, 0);
    if (!e)
        return -1;
    if (kfs_node_runs(f->node, e, n, &n, &dev)) {
        heap_free(e);
        return -1;
    }
    f->ext = e;
    f->next = n;
    f->dev = dev;
    return 0;
}

/* The same of a file on a CD: whole blocks of 2048 bytes, the drive reads
 * no less. Where a scratch makes the long read fail, the blocks that are
 * needed are read alone, and so are the others of that run later on: a
 * drive takes seconds to give a block up. */
static int cd_sectors(struct ffile *f, u32 fsec, u32 nsec, u8 *dst)
{
    static u32 bad_dev, bad_lba, bad_n;     /* the last long read that failed */
    u32 size = f->ext[0].n, end = fsec + nsec;
    if (end > size)
        return -1;
    for (u32 b = fsec & ~3u; b < end; b += 4)
        for (u32 s = b; s < b + 4 && s < end; s++) {
            u32 left = size - s - 1, one = 3 - (s - b), ahead = CD_AHEAD - (s - b), lba = f->ext[0].lba + s;
            if (f->dev == bad_dev && lba - bad_lba < bad_n)
                ahead = one;
            struct bcb *c = bc_get(f->dev, lba, left < ahead ? left : ahead);
            if (!c && !kio_probing && ahead > one) {
                bad_dev = f->dev;
                bad_lba = lba;
                bad_n = ahead + 1;
                c = bc_get(f->dev, lba, left < one ? left : one);
            }
            if (!c)
                return -1;
            if (s >= fsec) {
                memcpy(dst, c->data, 512);
                dst += 512;
            }
            bc_put(c);
        }
    return 0;
}

/* nsec sectors of the file from file sector fsec into dst through the
 * cache; the first miss reads up to AHEAD sectors after it */
static int file_sectors(struct ffile *f, u32 fsec, u32 nsec, u8 *dst)
{
    if (!f->next)
        return -1;
    if (f->vol)
        return cd_sectors(f, fsec, nsec, dst);
    for (const struct swext *e = swext_at(f->ext, f->next, fsec); nsec && e < f->ext + f->next; e++) {
        u32 off = fsec - e->fsec, left = e->n - off;
        if (off >= e->n)
            return -1;
        while (nsec && left) {
            u32 ahead = left - 1 < AHEAD ? left - 1 : AHEAD;
            struct bcb *b = bc_get(f->dev, e->lba + off, ahead);
            if (!b)
                return -1;
            memcpy(dst, b->data, 512);
            bc_put(b);
            dst += 512, fsec++, off++, left--, nsec--;
        }
    }
    return nsec ? -1 : 0;
}

/* The part of the file that the page at lin of segment s shows: *pos and how
 * many bytes; 0 if none (past the data, or the file was cut). */
static u32 page_part(const struct fseg *s, struct ffile *f, uptr lin, u32 *pos)
{
    u32 at = (u32)(lin & ~0xFFFu) - (u32)s->lin;
    if (at >= s->len)
        return 0;
    u32 n = s->len - at < 4096 ? s->len - at : 4096, size = file_size(f);
    *pos = s->off + at;
    return *pos >= size ? 0 : n < size - *pos ? n : size - *pos;
}

/* A page of segment id (the one at lin) into dst, a frame with anything in it:
 * 0, or -1 if it cannot be read now */
int fmap_read(u32 id, uptr lin, void *dst)
{
    struct fseg *s = seg_of(id);
    struct ffile *f = &files[s->file - 1];
    if (bc_busy() || ata_sync_busy() || !file_readable(f)) {
        st_fail++;
        return -1;
    }
    u32 pos, n = page_part(s, f, lin, &pos);
    if (!n)
        memset(dst, 0, 4096);
    if (n && f->node && !s->image && kfs_node_range(f->node, pos, n)) {
        st_fail++;                  /* a view's page with locked bytes, as on Windows 98 */
        return -1;
    }
    if (n && f->h) {
        if (ifs_page_read(f->h, pos, dst, n)) {
            memset(dst, 0, 4096);
            st_fail++;
            return -1;
        }
        if (n < 4096)
            memset((u8 *)dst + n, 0, 4096 - n);
    } else if (n) {                 /* the rest reads as zero */
        if (!f->ext && find_runs(f)) {
            st_fail++;
            return -1;
        }
        u32 first = pos / 512, last = (pos + n - 1) / 512;
        u8 *d = dst;
        if (pos % 512) {
            /* not on a sector: the sectors into the frame's tail, then moved
             * (a page has room: at most 9 sectors, the data less than 4 KiB
             * after the first one's start) */
            static u8 tmp[4608] LAZY(fmap);
            if (file_sectors(f, first, last - first + 1, tmp)) {
                st_fail++;
                return -1;
            }
            memcpy(d, tmp + pos % 512, n);
        } else if (file_sectors(f, first, last - first + 1, d)) {
            memset(d, 0, 4096);
            st_fail++;
            return -1;
        }
        if (n < 4096)
            memset(d + n, 0, 4096 - n);
        if (f->vol)
            ifs_vol_refused(f->vol, 0);
    }
    st_read++;
    return 0;
}

/* a probe: 0 if file sector fsec is missing. It is read with as many as
 * ahead after it, as far as they lie together on the disk. */
static int kio_probe_sectors(struct ffile *f, u32 fsec, u32 ahead)
{
    if (!f->next)
        return 1;
    const struct swext *e = swext_at(f->ext, f->next, fsec);
    u32 off = fsec - e->fsec, left = e->n - off - 1;
    if (off < e->n)
        bc_put(bc_get(f->dev, e->lba + off, left < ahead ? left : ahead));
    return !kio_missing.n;
}

/* kio.c's probe of fmap_read: the sectors file_sectors would read, over
 * the cache in probe mode (a miss is noted, nothing is read) */
COLD void fmap_probe(u32 id, uptr lin)
{
    static u8 page[4608] LAZY(fmap);
    struct fseg *s = seg_of(id);
    struct ffile *f = &files[s->file - 1];
    if (bc_busy() || ata_sync_busy() || !file_readable(f) || f->h || f->on)
        return;                     /* the last two are read while everybody waits */
    u32 pos, n = page_part(s, f, lin, &pos), at = (u32)(lin & ~0xFFFu) - (u32)s->lin;
    if (!n || (!f->ext && find_runs(f)))
        return;
    u32 first = pos / 512, last = (pos + n - 1) / 512;
    /* A system DLL's function: it goes on in others, which lie before it as
     * often as after it, and their pages could not be waited for this way */
    u32 back = at / 512 < CALL_BACK ? at / 512 : CALL_BACK;
    if (kio_ctx.called && back && !f->vol && !kio_probe_sectors(f, first - back, back + AHEAD))
        return;
    file_sectors(f, first, last - first + 1, page);
}

/* Vendor API 326h: the pages of files among npages from lin on that are
 * not in memory are read now. The caller may give its thread up for each
 * read (then the call is made again); without that it waits in here. A
 * page that cannot be read stays: its touch finds out. */
void fmap_touch(struct regs *r, uptr lin, u32 npages)
{
    for (; npages; npages--, lin += 4096) {
        u32 *pte = mm_pte_ptr(lin);
        u32 v = pte ? *pte : 1;
        if ((v & 1) || !mm_pte_files(v))
            continue;
        KIO_GATE(r, fmap_probe(v >> 12, lin), return);
        mm_fault(lin, 1);
    }
    r->eax = 0;
}

/* a free segment id, the table grown if need be; 0 if there is none */
static u32 seg_new(void)
{
    for (u32 i = seg_hint; i < nsegs; i++)
        if (!segs[i].refs) {
            seg_hint = i + 1;
            return i + 1;
        }
    if (nsegs == 0xFFFF)
        return 0;
    if (nsegs == segs_cap) {
        u32 cap = segs_cap ? segs_cap * 2 : 64;
        if (cap > 0xFFFF)
            cap = 0xFFFF;
        struct fseg *t = segs ? heap_realloc(segs, cap * sizeof *t, 1) : heap_alloc(cap * sizeof *t, 1);
        if (!t)
            return 0;
        segs = t;
        segs_cap = cap;
    }
    segs[nsegs].refs = 0;
    seg_hint = nsegs + 1;
    return ++nsegs;
}

/* Pages [lin, lin + npages pages) of a block of the caller's (dpmi.c has
 * checked that) come from file handle h, its data at off, len bytes of it
 * (the rest of the pages zero). Pages that are not committed or were
 * touched already stay as they are. How many became the file's, or -1 */
static int map_pages(uptr lin, u32 npages, u32 h, u32 off, u32 len, int image)
{
    if (!mm_file_pages_init())
        return -1;
    struct ffile n;
    struct swext place = { 0 };
    memset(&n, 0, sizeof n);
    n.node = kfs_handle_node(h);
    if (!n.node)
        n.node = ifs_fat_file(h, &n.on);
    if (!n.node && !(n.vol = ifs_cd_file(h, &n.dev, &place.lba, &n.size)) && !(n.h = ifs_page_file(h) ? h : 0))
        return -1;
    int fi = -1;
    for (u32 i = 0; i < files_top && fi < 0; i++)
        if (n.node ? files[i].node == n.node : n.h ? files[i].h == n.h :
            files[i].vol == n.vol && files[i].ext[0].lba == place.lba)
            fi = (int)i;
    if (fi >= 0) {                  /* the file's own reference is enough */
        if (n.vol)
            ifs_vol_put(n.vol);
        else if (n.h)
            ifs_page_put(n.h);
        else {
            kfs_node_release(n.node);
            if (n.on)
                ifs_vol_put(n.on);
        }
    } else {
        for (u32 i = 0; i < MAX_FILES && fi < 0; i++)
            if (!file_used(&files[i]))
                fi = (int)i;
        if (fi >= 0 && n.vol) {
            place.n = (n.size + 511) / 512;
            if ((n.ext = heap_alloc(sizeof place, 0)) != NULL) {
                *n.ext = place;
                n.next = 1;
            } else
                fi = -1;
        }
        if (fi < 0) {
            file_free(&n);
            return -1;
        }
        files[fi] = n;
        if ((u32)fi >= files_top)
            files_top = (u32)fi + 1;
    }
    struct ffile *f = &files[fi];
    u32 id = seg_new();
    if (!id) {
        if (!f->segs)
            file_free(f);
        return -1;
    }
    struct fseg *s = &segs[id - 1];
    s->lin = lin;
    s->off = off;
    s->len = len;
    s->file = (u16)(fi + 1);
    s->image = (u8)image;
    s->refs = 0;
    u32 got = mm_pages_to_file(lin, npages, id);
    if (!got) {
        if (!f->segs)
            file_free(f);
        return 0;
    }
    s->refs = got;
    f->segs++;
    if (image)
        f->images++;
    if (f->node)
        kfs_node_flags(f->node, f->images != 0, 1);
    st_segs++;
    return (int)got;
}

/* bit i: page lin + i pages is not the file's any longer (written: in
 * memory with the dirty bit, in the swap file, or never the file's) */
static u32 written(uptr lin, u32 n)
{
    u32 m = 0;
    for (u32 i = 0; i < n && i < 32; i++) {
        u32 *pte = mm_pte_ptr(lin + i * 4096);
        if (!pte || !mm_pte_files(*pte))
            m |= 1u << i;
    }
    return m;
}

/* The vendor API (dpmi.c checks the block):
 *   306h  EBX = linear address of the pages, ECX = how many, EDX = a
 *         kernel file handle (421h), bit 31 set for a program's image (the
 *         file is not written while its pages are used), ESI = where their
 *         data starts in the file, EDI = bytes of data (the rest of the
 *         pages reads as zero). Committed pages not touched yet become
 *         the file's: EAX = 0 and ECX = how many; EAX = 8 if none can.
 *         The handle may be closed afterwards.
 *   307h  EBX, ECX (at most 32): EDX bit i set when page i was written
 *         (it is not the file's: what a view's flush writes back)
 *   308h  counters: EBX pages read from files, ECX segments in use, EDX
 *         reads that could not be made */
void fmap_vendor(struct regs *r, u32 lin, u32 npages)
{
    switch (r->eax) {
    case W98RW_FMAP_MAP: {
        int k = map_pages(lin, npages, r->edx & 0x7FFFFFFFu, r->esi, r->edi, (r->edx >> 31) != 0);
        r->eax = k < 0 ? 8 : 0;
        r->ecx = k < 0 ? 0 : (u32)k;
        return;
    }
    case W98RW_FMAP_DIRTY:
        r->edx = written(lin, npages);
        r->eax = 0;
        return;
    case W98RW_FMAP_STATS: {
        r->ebx = st_read;
        r->ecx = st_segs;
        r->edx = st_fail;
        r->eax = 0;
        return;
    }
    }
    r->eax = 87;
}

/* A page fault at lin that stays a fault: why, for KERNEL32's exception */
u32 fmap_page_error(uptr lin)
{
    u32 *pte = mm_pte_ptr(lin);
    if (!pte || (*pte & 1) || (!mm_pte_swapped(*pte) && !mm_pte_files(*pte)))
        return 0;
    if (mm_pte_swapped(*pte))
        return W98RW_EXC_IN_PAGE;
    struct ffile *f = &files[seg_of(*pte >> 12)->file - 1];
    return W98RW_EXC_IN_PAGE | (f->vol && ifs_vol_out(f->vol) ? W98RW_EXC_DISC : 0);
}

/* Vendor API 329h: the disc that the page at EBX comes from, for the
 * question to the user: EBX = the drive (0 = A:), ECX = the serial number,
 * EDX, ESI, EDI = the label (11 characters and a 0). EDX = 1: the user said
 * no, so the page faults end as errors until the disc is back. EAX = 87 if
 * the page is not a CD's. */
void fmap_disc(struct regs *r, uptr lin)
{
    u32 *pte = mm_pte_ptr(lin), label[3];
    struct ffile *f = pte && !(*pte & 1) && mm_pte_files(*pte) ? &files[seg_of(*pte >> 12)->file - 1] : NULL;
    if (!f || !f->vol) {
        r->eax = 87;
        return;
    }
    r->eax = 0;
    if (r->edx == 1) {
        ifs_vol_refused(f->vol, 1);
        return;
    }
    ifs_vol_name(f->vol, &r->ebx, &r->ecx, (char *)label);
    r->edx = label[0];
    r->esi = label[1];
    r->edi = label[2];
}

u32 fmap_pages_read(void) { return st_read; }
