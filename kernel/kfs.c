/* SPDX-License-Identifier: GPL-2.0-or-later
 * The kernel's own disks (docs/cleanroom/disk.md).
 *
 * At boot the kernel finds the IDE/ATA hard disks (ata.c), tells which BIOS
 * unit each one is (the loader read sector 0 of each BIOS disk), reads the
 * partition tables and mounts the FAT volumes (fat.c) whose serial number
 * matches a DOS drive letter. From then on the kernel serves those drives
 * itself, through one disk cache (bcache.c):
 *
 *  - DOS programs, in every VM: the drives become redirected drives of
 *    DOS, as a network redirector makes them (the CDS gets the network
 *    bit, kept with the physical one, as an installable file system). DOS
 *    keeps its handles, PSPs, FCBs and program loading, and calls INT 2Fh
 *    AH=11h for every operation on a file of those drives, which ends here
 *    (kfs_int2f, kfsdos.c, reached through the INT 2Fh hook of xms.c). No VM is
 *    switched and no BIOS call made.
 *  - Win32 programs: KERNEL32 calls the vendor API 420h-42Fh with full
 *    paths and its own handles (kfs_vendor_call, kfsw32.c), without DOS at all.
 *  - INT 13h for the BIOS units of these disks, INT 25h for their drives:
 *    served from the same cache, so a program that reads sectors sees what
 *    the file system wrote. Writing sectors of a mounted volume is refused
 *    (as Windows 98 refuses it without a volume lock); writing other
 *    sectors goes through the cache.
 *  - A DOS program that locks a volume (INT 21h AX=440Dh CX=084Ah/084Bh,
 *    as disk tools do under Windows 98) gets it to itself: the kernel
 *    writes everything out and DOS's own FAT code has the drive until the
 *    last unlock (kfslock.c, which also has the sector interrupts).
 *
 * This file has what they share: the open files (nodes), their data and the
 * operations on paths. kfsvol.c finds the volumes and their letters.
 *
 * DOS wrote out and dropped its own buffers before the kernel started
 * (the loader, INT 21h AH=0Dh), and never reads those drives again, so
 * the two never hold different copies of a sector. The same file opened
 * by DOS and Win32 programs is one file node here: one size, one cluster
 * chain. Changes reach the disk about a second after they are made (a
 * little at each timer tick), on a commit, and when the cache needs room;
 * a program that writes a lot writes its share as it goes.
 *
 * SET W98RW_DISK=BIOS before W98RW leaves the disks with DOS and the BIOS
 * as before. */
#include "kernel.h"
#include "kfs.h"
#include "kfsint.h"
#include "ifs.h"

/* ---------------------------------------------------------- file nodes */
struct fnode nodes[MAX_NODES] LAZY(nodes);
int nodes_dirty;                    /* a node may have F_DIRTY: kfs_timer looks */
u32 nodes_top;                      /* no node at or past it has been used */

struct fnode *node_find(u32 vi, const struct dpos *p)
{
    for (u32 i = 0; i < nodes_top; i++)
        if (nodes[i].pos.sec == p->sec && nodes[i].pos.off == p->off && nodes[i].used && nodes[i].vol == vi)
            return &nodes[i];
    return NULL;
}

/* Check before creating a directory entry. Existing files can share
 * their node even when the table is full. */
int kfs_node_available(void)
{
    if (nodes_top < MAX_NODES)
        return 1;
    for (u32 i = 0; i < MAX_NODES; i++)
        if (!nodes[i].used)
            return 1;
    return 0;
}

static struct fnode *node_get(u32 vi, const struct dpos *p, const struct dirent *e)
{
    struct fnode *f = node_find(vi, p);
    if (f) {
        f->refs++;
        return f;
    }
    for (u32 i = 0; i < MAX_NODES; i++)
        if (!nodes[i].used) {
            f = &nodes[i];
            memset(f, 0, sizeof *f);
            f->used = 1;
            if (i >= nodes_top)
                nodes_top = i + 1;
            f->refs = 1;
            f->vol = (u8)vi;
            f->pos = *p;
            if (vols[vi].rm)
                memcpy(f->alias, e->name, sizeof f->alias);
            f->attr = e->attr;
            f->first = dent_clus(e, &vols[vi]);
            f->size = e->size;
            f->date = e->date;
            f->time = e->time;
            f->cdate = e->cdate;
            f->ctime = e->ctime;
            f->cms = e->ctime_ms;
            f->adate = e->adate;
            return f;
        }
    return NULL;
}

/* ---- sharing, as Windows 98 SE does it (docs/cleanroom/disk.md). mode is
 * DOS's open mode: bits 0-2 the access, 4-6 what the others may not do;
 * compatibility mode (0) lets them do everything, as from _lopen. */
static u32 share_rights(u32 mode)       /* 1 reads, 2 writes, 4 others may not read, 8 not write */
{
    static const u8 deny[8] = { 0, 12, 8, 4, 0, 0, 0, 0 };
    return ((mode & 3) == 1 ? 2 : (mode & 3) == 2 ? 3 : 1) | deny[mode >> 4 & 7];
}

/* a program opens the file so (by 1) or has closed it (-1) */
void share_count(struct fnode *f, u32 mode, int by)
{
    u32 s = share_rights(mode);
    f->rd = (u16)(f->rd + (s & 1 ? by : 0));
    f->wr = (u16)(f->wr + (s & 2 ? by : 0));
    f->nord = (u16)(f->nord + (s & 4 ? by : 0));
    f->nowr = (u16)(f->nowr + (s & 8 ? by : 0));
}

/* A program that runs, or a loaded DLL, counts as read, others not to
 * write. */
static int share_ok(const struct fnode *f, u32 mode)
{
    u32 s = share_rights(mode), image = f->flags & F_IMAGE;
    return !((s & 1 && f->nord) || (s & 2 && (f->nowr || image)) || (s & 4 && (f->rd || image)) || (s & 8 && f->wr));
}

int share_clash(u32 a, u32 b)
{
    a = share_rights(a);
    b = share_rights(b);
    return ((a & b >> 2) | (b & a >> 2)) & 3;
}

/* A disk whose write protection is on. A file there can be opened for
 * writing, and only a write says so, as in Windows 98 SE. */
int read_only(const struct vol *v) { return disk_is_fd(v->dev) && fdc_protected(v->dev - DISK_FD0); }

/* f is changed; KERNEL32 hears of it when the close will have to write */
static void wrote(struct fnode *f)
{
    f->flags |= F_WROTE;
    if (vols[f->vol].rm)
        sched_hint.removable = 1;
}

/* Before a change: the sector of the directory entry stays in the cache
 * until the change is in it. The program hears of a sector that cannot
 * be read while nothing has changed, not (or never) at its last close. */
int node_hold(struct fnode *f)
{
    if (vols[f->vol].dead)
        return E_GEN;
    wrote(f);
    if (f->flags & F_HELD)
        return 0;
    if (bc_hold(vols[f->vol].dev, f->pos.sec))
        return E_GEN;
    f->flags |= F_HELD;
    return 0;
}

/* nothing is owed to the entry: its sector may go */
static void node_unhold(struct fnode *f)
{
    if ((f->flags & (F_HELD | F_DIRTY)) != F_HELD)
        return;
    bc_unhold(vols[f->vol].dev, f->pos.sec);
    f->flags &= (u8)~F_HELD;
}

/* the node's size, attributes, clusters and time into its directory entry */
int node_sync(struct fnode *f)
{
    if (vols[f->vol].dead)
        return 0;                   /* never update another disk through a detached node */
    if (!(f->flags & F_DIRTY)) {
        node_unhold(f);
        return 0;
    }
    struct vol *v = &vols[f->vol];
    struct dirent e;
    if (fat_get_dirent(v, &f->pos, &e))
        return E_GEN;
    dent_set_clus(&e, v, f->first);
    e.attr = f->created ? f->created & 0x7F : f->attr;
    if (f->flags & F_TOUCH) {
        fat_stamp(&f->date, &f->time);
        if (!f->keep_used)
            f->adate = f->date;
    }
    node_entry(f, &e);
    int status = fat_put_dirent(v, &f->pos, &e);
    if (!status) {
        f->flags &= (u8)~(F_DIRTY | F_TOUCH);
        node_unhold(f);
    }
    return status;
}

/* a program sets one of the times (FT_*); ms: 10 ms units on top of the
 * creation time */
int node_set_time(struct fnode *f, u32 which, u32 datetime, u32 ms)
{
    if (read_only(&vols[f->vol]))
        return 0;                   /* no error, as in Windows 98 SE */
    if (node_hold(f))
        return E_GEN;
    if (which == FT_WRITTEN) {
        f->date = (u16)(datetime >> 16);
        f->time = (u16)datetime;
        node_dirty(f, 1);
        return 0;
    }
    if (which == FT_USED) {
        f->adate = (u16)(datetime >> 16);
        f->keep_used = 1;
    } else {
        f->cdate = (u16)(datetime >> 16);
        f->ctime = (u16)datetime;
        f->cms = (u8)ms;
    }
    f->flags |= F_DIRTY;
    nodes_dirty = 1;
    return 0;
}

/* one of the times (which: FT_* - 1, as AL of INT 21h AH=57h) */
void node_get_time(const struct fnode *f, u32 which, u32 *datetime, u32 *ms)
{
    *datetime = which == FT_WRITTEN - 1 ? (u32)f->date << 16 | f->time :
                which == FT_USED - 1 ? (u32)f->adate << 16 : (u32)f->cdate << 16 | f->ctime;
    *ms = f->cms;
}

/* A time that INT 21h AH=57h sets (which: FT_*), made what the entry keeps:
 * 0, or DOS's error. As in Windows 98 SE the last write is taken as it
 * comes, the others have to be possible (a month has 31 days) or 0. */
int dos_time_ok(u32 which, u32 *datetime, u32 *ms)
{
    u32 t = *datetime & 0xFFFF, d = *datetime >> 16, month = d >> 5 & 15;
    if (which == FT_WRITTEN)
        return 0;
    if (which == FT_USED)
        *datetime &= 0xFFFF0000u, t = 0;
    if (!*datetime) {
        *ms = 0;
        return 0;
    }
    if (!month || month > 12 || !(d & 31) || t >> 11 > 23 || (t >> 5 & 63) > 59 || (t & 31) > 29 ||
        (which == FT_MADE && *ms > 199))
        return E_BADDATA;
    return 0;
}

/* A program closes the file: it was last used today, as in Windows 98 SE.
 * The entry is written for that once a day, and on a removable disk only if
 * the file was changed too (our choice). */
void node_used(struct fnode *f)
{
    u16 date, time;
    if (vols[f->vol].rm && !(f->flags & F_WROTE))
        return;
    fat_stamp(&date, &time);
    if (f->adate == date || node_hold(f))
        return;
    f->adate = date;
    f->keep_used = 0;
    f->flags |= F_DIRTY;
    nodes_dirty = 1;
}

/* A removable disk may leave the drive at any time: what a finished
 * operation changed goes out at once, and out of the drive's own cache a
 * moment later (bc_usb_idle), so that many small files do not each wait. */
static int rm_sync(u32 vi)
{
    struct vol *v = &vols[vi];
    if (!v->rm || v->dead || v->none)
        return 0;
    int k = fat_flush_info(v);
    /* A successful rename, mkdir or delete must survive immediate eject
     * too. Start with the data track, then wait for the remaining tables. */
    if (disk_is_fd(v->dev)) {
        if (!bc_fd_dirty(v->dev))
            return k ? E_GEN : 0;
        bc_fd_finish(v->dev);
    }
    return bc_write_out(v->dev) || k ? E_GEN : 0;
}

/* the disk that the close of a handle to f writes to, or -1 (node_put) */
int close_writes(const struct fnode *f)
{
    const struct vol *v = &vols[f->vol];
    return f->refs == 1 && (f->flags & F_WROTE) && v->rm && !v->dead && !v->none ? (int)v->dev : -1;
}

void node_put(struct fnode *f)
{
    if (!f || !f->used)
        return;
    if (--f->refs)
        return;
    if (node_sync(f))
        kprintf("kfs: a closed file's directory entry could not be written\n");
    if ((f->flags & F_WROTE) && rm_sync(f->vol))
        kprintf("kfs: a closed file could not be written to the removable disk\n");
    range_drop(&f->ranges, RANGE_ALL, RANGE_ALL);
    f->used = 0;
    if ((f->flags & F_WROTE) && vols[f->vol].rm)
        removable_hint();
}

/* KERNEL32 hears whether a close can have to write, or wait (CLOSE_AHEAD) */
void removable_hint(void)
{
    int any = ifs_unwritten();
    for (u32 i = 0; i < MAX_NODES && !any; i++)
        any = nodes[i].used && (nodes[i].flags & F_WROTE) && vols[nodes[i].vol].rm;
    sched_hint.removable = (u32)any;
}

/* a file of volume i is open */
int vol_open_files(u32 i)
{
    for (u32 k = 0; k < MAX_NODES; k++)
        if (nodes[k].used && nodes[k].vol == i)
            return 1;
    return 0;
}

/* Record which disks still owe metadata, even if the data sectors
 * themselves can be written. A later commit can retry an open file. */
u32 sync_all(void)
{
    u32 failed = 0;
    for (u32 i = 0; i < MAX_NODES; i++)
        if (nodes[i].used && node_sync(&nodes[i]))
            failed |= 1u << vols[nodes[i].vol].dev;
    for (u32 i = 0; i < nvols; i++)
        if (fat_flush_info(&vols[i]))
            failed |= 1u << vols[i].dev;
    return failed;
}

u32 flush_all(void)
{
    u32 failed = sync_all();
    return failed | bc_flush_errors(-1);
}

/* IRQ 0: a second after the first change the cache goes out: in the
 * background where the disk works by interrupt (bc_pump), else a little at
 * a tick, and then nothing for as long as that took, so that the clock, the sound and the
 * programs do not wait for the whole of it */
void kfs_timer(void)
{
    if (!kfs_on)
        return;
    kio_timer();
    ata_watch();
    if (fdc_drives)
        kfs_fd_wait();
    bc_give_back();
    bc_usb_idle();
    swap_timer();
    if (bc_dirty_age() >= 1000) {
        sync_all();
        if (!bc_held() && !bc_pump())   /* in the background, by the disk's interrupt */
            bc_drain_tick();
    } else if (!bc_dirty_count()) {
        bc_idle();
        if (!nodes_dirty)
            return;
        u32 i = 0;
        while (i < MAX_NODES && !(nodes[i].used && (nodes[i].flags & F_DIRTY)))
            i++;
        if (i < MAX_NODES)
            sync_all();             /* the entry changes, the cache then waits its second */
        else
            nodes_dirty = 0;        /* looked again only after the next change */
    }
}

/* ------------------------------------------------------------ file data */

/* Data that cannot be read: Windows 98 SE has a "read fault" for a bad
 * sector of a diskette, and 31 when the disk is another one or gone */
static int unread(const struct vol *v) { return disk_is_fd(v->dev) && !v->none && !kio_probing ? E_READ : E_GEN; }

static u32 cshift(const struct vol *v) { return 9 + v->shift; }

/* clusters k..k+n-1 of f's chain are c..c+n-1: remembered, so that a
 * seek back (a game reading its data file here and there) does not walk
 * the FAT from the first cluster again. Clusters are only added to the
 * end of a chain, so a run stays true until the chain is cut
 * (node_truncate forgets them all). */
static void run_note(struct fnode *f, u32 k, u32 c, u32 n)
{
    u32 w = NODE_RUNS;
    for (u32 i = 0; i < f->nrun; i++) {
        struct crun *r = &f->run[i];
        if (k >= r->k && k <= r->k + r->n && c - k == r->c - r->k) {
            if (k + n > r->k + r->n)
                r->n = k + n - r->k;            /* the same run, longer */
            return;
        }
        if (w == NODE_RUNS || r->n < f->run[w].n)
            w = i;
    }
    if (n < 2)
        return;                                 /* not worth a place of its own */
    if (f->nrun < NODE_RUNS)
        w = f->nrun++;
    else if (f->run[w].n >= n)
        return;                                 /* the ones known are longer */
    f->run[w].k = k;
    f->run[w].c = c;
    f->run[w].n = n;
}

/* the run that holds the k-th cluster, NULL if none known */
static struct crun *run_find(struct fnode *f, u32 k)
{
    for (u32 i = 0; i < f->nrun; i++)
        if (k - f->run[i].k < f->run[i].n)
            return &f->run[i];
    return NULL;
}

/* the nearest cluster known up to k, the *at-th of the chain */
static u32 known_before(const struct fnode *f, u32 k, u32 *at)
{
    u32 c = f->first, i = 0;
    if (f->cc && f->ck <= k) {
        c = f->cc;
        i = f->ck;
    }
    for (u32 j = 0; j < f->nrun && i + 1 < k; j++) {    /* the one before k: read in order */
        u32 e = f->run[j].k + f->run[j].n - 1;
        if (e <= k && e > i) {
            i = e;
            c = f->run[j].c + f->run[j].n - 1;
        }
    }
    *at = i;
    return c;
}

/* the k-th cluster of f's chain, 0 if the chain is shorter */
static u32 node_clus(struct fnode *f, u32 k)
{
    struct vol *v = &vols[f->vol];
    if (!f->first)
        return 0;
    struct crun *r = run_find(f, k);
    if (r) {
        f->ck = k;
        f->cc = r->c + (k - r->k);
        return f->cc;
    }
    u32 i, c = known_before(f, k, &i);
    u32 rk = i, rc = c;
    for (; i < k; i++) {
        u32 n = fat_get(v, c);
        if (fat_is_eoc(v, n)) {
            run_note(f, rk, rc, i - rk + 1);
            return 0;
        }
        if (n != c + 1) {
            run_note(f, rk, rc, i - rk + 1);
            rk = i + 1;
            rc = n;
        }
        c = n;
    }
    run_note(f, rk, rc, k - rk + 1);
    f->ck = k;
    f->cc = c;
    return c;
}

int node_read(struct fnode *f, u32 pos, u8 *buf, u32 n, u32 *done)
{
    struct vol *v = &vols[f->vol];
    u32 cs = cshift(v), csize = 1u << cs;
    *done = 0;
    if (v->dead)
        return E_GEN;
    if (pos >= f->size)
        return 0;
    if (n > f->size - pos)
        n = f->size - pos;
    while (*done < n) {
        u32 p = pos + *done, k = p >> cs, c = node_clus(f, k);
        if (!c)
            return E_GEN;
        u32 in = p & (csize - 1), avail = csize - in, cc = c;
        struct crun *r = run_find(f, k);
        if (r && avail < n - *done) {       /* the clusters known to follow on the disk */
            u32 more = r->n - (k - r->k) - 1, want = (n - *done - avail + csize - 1) >> cs;
            if (more > want)
                more = want;
            avail += more << cs;
            cc += more;
            k += more;
            f->ck = k;
            f->cc = cc;
        }
        while (avail < n - *done) {         /* the clusters that follow on the disk */
            u32 nx = fat_get(v, cc);
            if (nx != cc + 1)
                break;
            cc = nx;
            avail += csize;
            f->ck = ++k;
            f->cc = cc;
        }
        if (avail > n - *done)
            avail = n - *done;
        u32 lba = fat_sector(v, c) + in / 512, so = in % 512;
        if (so || avail < 512) {
            u32 m = 512 - so < avail ? 512 - so : avail;
            struct bcb *b = bc_get(v->dev, lba, (csize - in) / 512);
            if (!b)
                return unread(v);
            if (buf)                /* NULL: kio.c's probe */
                memcpy(buf + *done, b->data + so, m);
            bc_put(b);
            *done += m;
            continue;
        }
        u32 ns = avail / 512;
        if (bc_read(v->dev, lba, ns, buf ? buf + *done : NULL))
            return unread(v);
        *done += ns * 512;
    }
    return 0;
}

/* 428h EBX 6: n bytes of a file by its name from pos on brought into the
 * cache, and the first ncopy of them into buf. The caller holds no handle, so a thread that waits for
 * the disk here (KIO_TRY) or ends meanwhile leaves nothing open. */
int op_open(const char *full, u32 mode, u32 action, u8 attr, const struct lname *ln,
                   struct fnode **out, u32 *taken);
int op_peek(const char *full, u32 pos, u32 n, u8 *buf, u32 ncopy, u32 *done)
{
    struct fnode *f;
    u32 taken;
    u8 probing = kio_probing;
    *done = 0;
    int k = op_open(full, 0x40, 1, 0, NULL, &f, &taken);
    if (k)
        return k;
    kio_probing = probing;          /* op_open ended the probe: nothing changes here either */
    struct vol *v = &vols[f->vol];
    u32 cs = cshift(v);
    if (pos >= f->size)
        n = 0;
    else if (n > f->size - pos)
        n = f->size - pos;
    u32 at = pos & ~511u, end = pos + n;
    while (n && at < end && !k) {
        u32 c = node_clus(f, at >> cs), left = (1u << cs) - (at & ((1u << cs) - 1)), cc = c;
        if (!c) {
            k = E_GEN;
            break;
        }
        while (left < end - at && fat_get(v, cc) == cc + 1)     /* one request for the clusters in a row */
            cc++, left += 1u << cs;
        if (left > end - at)
            left = end - at;
        u32 lba = fat_sector(v, c) + (at & ((1u << cs) - 1)) / 512;
        for (u32 i = 0, ns = (left + 511) / 512; i < ns; i++) {
            struct bcb *b = bc_get(v->dev, lba + i, ns - 1 - i);
            if (!b) {
                k = E_GEN;
                break;
            }
            bc_put(b);
        }
        at += left;
    }
    if (!k)
        k = ncopy ? node_read(f, pos, buf, ncopy, done) : (*done = n, 0);
    node_put(f);
    return k;
}

/* f has at least k+1 clusters (new ones are linked on); 0, E_FULL, or
 * E_GEN if the FAT cannot be read: that is not the end of the chain */
static int node_grow(struct fnode *f, u32 k)
{
    struct vol *v = &vols[f->vol];
    u32 got;
    if (!f->first) {
        u32 c = fat_alloc_run(v, 0, k + 1, &got);
        if (!c)
            return E_FULL;
        f->first = c;
        run_note(f, 0, c, got);
        f->ck = got - 1;
        f->cc = c + got - 1;
        f->flags |= F_DIRTY; nodes_dirty = 1;
    }
    u32 i = f->ck, c = f->cc;
    if (!c || k - i > 8)            /* mostly just before k: then without a look at the runs */
        c = known_before(f, k, &i);
    for (; i < k; i++) {
        u32 n = fat_get(v, c);
        if (n == FAT_NOREAD)
            return E_GEN;
        if (fat_is_eoc(v, n)) {
            /* the rest in one go, as many in a row as there are */
            n = fat_alloc_run(v, c, k - i, &got);
            if (!n)
                return E_FULL;
            run_note(f, i + 1, n, got);
            n += got - 1;
            i += got - 1;
        }
        c = n;
        f->ck = i + 1;
        f->cc = c;
    }
    return 0;
}

/* The clusters past the end of the file go. A program must not see
 * them as its file's, nor a disk check as a chain that is too long. */
static void node_trim(struct fnode *f)
{
    struct vol *v = &vols[f->vol];
    if (!f->first || (f->flags & F_SWAP))
        return;
    if (!f->size) {
        u32 c = f->first;
        f->first = 0;
        f->flags |= F_DIRTY; nodes_dirty = 1;
        fat_free_chain(v, c);
    } else {
        u32 last = node_clus(f, (f->size - 1) >> cshift(v));
        if (last) {
            u32 tail = fat_get(v, last);
            if (!fat_is_eoc(v, tail) && !fat_set(v, last, 0x0FFFFFFF))
                fat_free_chain(v, tail);
        }
    }
    f->ck = f->cc = f->nrun = 0;
}

static void node_changed(struct fnode *f)
{
    f->attr |= A_ARC;
    if (f->created)
        f->created |= A_ARC;
}

static u8 zeros[4096] LAZY(zeros);

/* kio.c's probe of node_write_ (n not 0): the sectors it reads before and
 * between its changes, the FAT and those written only in part. Nothing is
 * changed, so a caller may be given up for them. */
void write_ahead(struct fnode *f, u32 pos, u32 n)
{
    struct vol *v = &vols[f->vol];
    u32 cs = cshift(v), end = pos + n - 1;
    if (v->dead || end < pos)
        return;
    if (!(f->flags & F_HELD))
        bc_put(bc_get(v->dev, f->pos.sec, 0));
    u32 last = end >> cs, have = f->size ? (f->size - 1) >> cs : 0;
    if (!f->first)
        fat_alloc_ahead(v, 0, last + 1);
    else if (!run_find(f, last)) {
        u32 at = last < have ? last : have, c = node_clus(f, at);
        if (c && last > at)
            fat_alloc_ahead(v, c, last - at);
    }
    /* the links between the clusters that are there; inside a known run they are not read */
    for (u32 k = pos >> cs; f->first && k <= last && k <= have && !kio_missing.n;) {
        struct crun *r = run_find(f, k);
        if (r) {
            k = r->k + r->n;
            if (k <= last)
                fat_get(v, r->c + r->n - 1);
        } else if (!node_clus(f, k++))
            break;
    }
    for (int i = 0; i < 2 && !kio_missing.n; i++) {
        u32 p = i ? end : pos, c;
        /* not a whole sector of its own: read, unless it is past the file's end */
        if ((i ? (p + 1) % 512 : p % 512) && (p & ~511u) < f->size && (c = node_clus(f, p >> cs)))
            bc_put(bc_get(v->dev, fat_sector(v, c) + (p & ((1u << cs) - 1)) / 512, 0));
    }
    if (f->first)                   /* the write goes on from its first cluster, not from the chain's */
        node_clus(f, pos >> cs < have ? pos >> cs : have);
}

/* The common cases, without the probe: a write of whole sectors on after the
 * file's end, where the FAT's sector is in the cache, or into a run known */
int write_cached(struct fnode *f, u32 pos, u32 n)
{
    struct vol *v = &vols[f->vol];
    if ((pos | n) % 512 || !(f->flags & F_HELD || bc_cached(v->dev, f->pos.sec)))
        return 0;
    u32 cs = cshift(v), last = (pos + n - 1) >> cs, c = v->hint;
    if (pos != f->size || v->type == 12) {
        struct crun *r = run_find(f, pos >> cs);
        return r && last - r->k < r->n;
    }
    if (f->first && (f->cc + 1 != c || f->ck != (pos - 1) >> cs))
        return 0;
    u32 shift = v->type == 16 ? 8 : 7, end = f->first ? c + last - f->ck : c + last + 1;    /* past the new ones */
    return end < v->nclus + 2 && c >> shift == end >> shift && bc_cached(v->dev, v->fat + (c >> shift));
}

static int node_write_(struct fnode *f, u32 pos, const u8 *buf, u32 n, u32 *done);
int node_write(struct fnode *f, u32 pos, const u8 *buf, u32 n, u32 *done)
{
    *done = 0;
    if (n && read_only(&vols[f->vol]))
        return E_WRPROT;
    if (n && node_hold(f))
        return E_GEN;
    int k = node_write_(f, pos, buf, n, done);
    node_unhold(f);                 /* if nothing changed */
    return k;
}

/* All of it or nothing: a write that the disk has no room for leaves the
 * file as it was, with a count of 0 and no error (KERNEL32 makes it
 * ERROR_DISK_FULL, a DOS program looks at the count), as Windows 98 */
static int node_write_(struct fnode *f, u32 pos, const u8 *buf, u32 n, u32 *done)
{
    struct vol *v = &vols[f->vol];
    u32 cs = cshift(v), csize = 1u << cs;
    *done = 0;
    if (!n)
        return 0;
    if (f->flags & F_IMAGE)
        return E_SHARE;             /* a running program's file, as Windows 98 refuses it */
    if (f->flags & F_MAPPED)
        fmap_file_changed(f);
    if ((u64)pos + n > 0xFFFFFFFFu)
        n = 0xFFFFFFFFu - pos;
    {
        /* the clusters of the whole write at once; where the chain was
         * known stays known (node_clus goes on from there) */
        u32 ck = f->ck, cc = f->cc, had = f->first;
        u32 last = (pos + n - 1) >> cs;
        if (!run_find(f, last) && node_grow(f, last) == E_FULL) {
            node_trim(f);
            return 0;
        }
        if (!had) {
            ck = 0;
            cc = f->first;
        }
        f->ck = ck;
        f->cc = cc;
    }
    if (pos > f->size) {
        /* the gap after the end reads as zeros */
        u32 z = f->size;
        while (z < pos) {
            u32 m = pos - z > sizeof zeros ? sizeof zeros : pos - z, w;
            int k = node_write(f, z, zeros, m, &w);
            z += w;
            if (k || w < m)
                return k ? k : E_FULL;
        }
    }
    u32 old = f->size;
    while (*done < n) {
        u32 p = pos + *done, k = p >> cs;
        int g = run_find(f, k) ? 0 : node_grow(f, k);
        if (g == E_GEN)
            goto failed;
        if (g)
            break;                  /* the disk is full: a short count */
        u32 c = node_clus(f, k);
        if (!c)
            goto failed;
        u32 in = p & (csize - 1), avail = csize - in, cc = c;
        while (avail < n - *done) {
            struct crun *r = run_find(f, k);
            if (r && k + 1 < r->k + r->n) {     /* as far as the run known goes, without the FAT */
                u32 m = r->k + r->n - 1 - k, want = (n - *done - avail + csize - 1) >> cs;
                if (m > want)
                    m = want;
                avail += m << cs;
                f->ck = k += m;
                f->cc = cc += m;
                continue;
            }
            u32 nx = fat_get(v, cc);
            if (fat_is_eoc(v, nx)) {
                if (node_grow(f, k + 1))
                    break;
                nx = node_clus(f, k + 1);
            }
            if (nx != cc + 1)
                break;
            cc = nx;
            avail += csize;
            k++;
            f->ck = k;
            f->cc = cc;
        }
        if (avail > n - *done)
            avail = n - *done;
        u32 lba = fat_sector(v, c) + in / 512, so = in % 512;
        if (so || avail < 512) {
            u32 m = 512 - so < avail ? 512 - so : avail;
            /* a sector wholly past the old end needs no reading */
            u32 sstart = p - so;
            struct bcb *b = sstart >= old ? bc_new(v->dev, lba) : bc_get(v->dev, lba, 0);
            if (!b)
                goto failed;
            if (sstart >= old)
                memset(b->data, 0, 512);
            memcpy(b->data + so, buf + *done, m);
            bc_dirty(b);
            bc_put(b);
            *done += m;
        } else {
            u32 ns = avail / 512;
            if (bc_write(v->dev, lba, ns, buf + *done))
                goto failed;
            *done += ns * 512;
        }
        if (pos + *done > f->size)
            f->size = pos + *done;
    }
    node_changed(f);
    node_dirty(f, 0);
    return 0;

failed:
    /* Earlier pieces have already advanced the caller's count and the
     * in-memory length. Publish those even if the next transfer fails. */
    if (*done) {
        node_changed(f);
        node_dirty(f, 0);
    }
    /* The first node_grow may have allocated the whole request. Only
     * trim an extension. Keep everything up to the greater of the old
     * end and the accepted prefix, including an existing partial cluster. */
    if (pos + n > f->size)
        node_trim(f);
    return E_GEN;
}

/* the file ends at size: clusters past it go, or zeros fill up to it */
int node_truncate(struct fnode *f, u32 size)
{
    struct vol *v = &vols[f->vol];
    if (f->flags & F_IMAGE)
        return E_SHARE;
    if (read_only(v))
        return E_WRPROT;
    if (f->flags & F_MAPPED)
        fmap_file_changed(f);
    if (size > f->size) {
        u32 w;
        int k = node_write(f, size - 1, zeros, 1, &w);
        return k || w ? k : E_FULL;
    }
    if (node_hold(f))
        return E_GEN;
    u32 cs = cshift(v), rest = 0;   /* rest: the chain cut off */
    if (!size) {
        rest = f->first;
        f->first = 0;
    } else if (f->first) {
        u32 last = node_clus(f, (size - 1) >> cs);
        if (last) {
            rest = fat_get(v, last);
            if (rest == FAT_NOREAD || (!fat_is_eoc(v, rest) && fat_set(v, last, 0x0FFFFFFF))) {
                node_unhold(f);
                return E_GEN;       /* the file is as it was */
            }
        }
    }
    if (!fat_is_eoc(v, rest))
        fat_free_chain(v, rest);
    f->size = size;
    f->ck = f->cc = 0;
    f->nrun = 0;
    node_changed(f);
    node_dirty(f, 0);
    return 0;
}

/* ------------------------------------------ the FAT code for an FSD
 * fatfsd.c serves FAT volumes that IOS gives to IFSMgr with the same FAT
 * code and file nodes as the kernel's own drives: the volume is a slot of
 * vols[] with no drive letter of the kernel's, on a disk number that
 * reaches the volume through IOS (DISK_IOS0 on, fatfsd.c). */

COLD int kfs_fsd_mount(u32 dev, u32 sectors, int removable)
{
    if (!kfs_on)
        return -1;
    u32 i = 0;
    while (i < nvols && !(vols[i].dead && !vol_open_files(i)))
        i++;
    if (i >= FAT_MAX_VOL)
        return -1;
    struct vol *v = &vols[i], keep = *v;
    if (fat_mount(dev, 0, sectors, v)) {
        *v = keep;
        return -1;
    }
    v->drive = 0xFF;
    v->dead = 0;
    v->rm = removable != 0;         /* what an operation changed goes out at its end */
    if (i == nvols)
        nvols++;
    return (int)i;
}

/* the volume goes (a new mount of its drive): its nodes and changes
 * are written, the nodes dropped (IFSMgr forgot their handles) */
COLD void kfs_fsd_unmount(u32 vi)
{
    if (vi >= nvols)
        return;
    for (u32 k = 0; k < nodes_top; k++)
        if (nodes[k].used && nodes[k].vol == vi) {
            node_sync(&nodes[k]);
            range_drop(&nodes[k].ranges, RANGE_ALL, RANGE_ALL);
            nodes[k].used = 0;
        }
    fat_flush_info(&vols[vi]);
    if (bc_flush((int)vols[vi].dev))
        kprintf("kfs: changes to a volume mounted again could not be written\n");
    bc_drop(vols[vi].dev);
    vols[vi].dead = 1;
}

void *kfs_fsd_node(u32 vi, const struct dpos *p, const struct dirent *e) { return node_get(vi, p, e); }
int kfs_fsd_open_at(u32 vi, const struct dpos *p) { return node_find(vi, p) != NULL; }
void kfs_fsd_put(void *n) { node_put(n); }
void kfs_fsd_used(void *n) { node_used(n); }

int kfs_fsd_open(u32 vi, const struct dpos *p, const struct dirent *e, u32 mode, u32 action, u8 attr, int who,
                 void **n, u32 *taken)
{
    struct fnode *f;
    u32 how = who == IFS_R0 ? 0 : who == IFS_W32 ? OPEN_SHARED | OPEN_W32 : OPEN_SHARED;
    int k = node_open(vi, p, e, mode | how, action, attr, &f, taken);
    if (k)
        return k;
    if (how)
        share_count(f, mode, 1);
    *n = f;
    return 0;
}

void kfs_fsd_count(void *n, u32 mode, int by) { share_count(n, mode, by); }

void kfs_fsd_entry(u32 vi, const struct dpos *p, struct dirent *e)
{
    const struct fnode *f = node_find(vi, p);
    if (f) {
        node_entry(f, e);
        e->attr = f->attr;
    }
}

/* The same disk is in the drive again. While no file of it is open it is
 * read afresh: another machine may have written to it. */
void kfs_fsd_again(u32 vi)
{
    struct vol *v = &vols[vi], keep = *v;
    if (vol_open_files(vi) || bc_flush((int)v->dev))
        return;
    bc_drop(v->dev);
    if (fat_mount(keep.dev, keep.start, keep.sectors, v)) {
        *v = keep;
        return;
    }
    v->drive = keep.drive;
    v->rm = keep.rm;
}

int kfs_fsd_read(void *n, u32 pos, void *buf, u32 len, u32 *done) { return node_read(n, pos, buf, len, done); }

int kfs_fsd_write(void *n, u32 pos, const void *buf, u32 len, u32 *done)
{
    int k = node_write(n, pos, buf, len, done);
    struct vol *v = &vols[((struct fnode *)n)->vol];
    if (!k && *done && v->rm && kfs_fsd_commit(n)) {
        *done = 0;                  /* fatfsd reports a nonzero count as a short success */
        return E_GEN;
    }
    write_paced(v->dev, *done);
    return k;
}

int kfs_fsd_trunc(void *n, u32 size)
{
    int k = node_truncate(n, size);
    return !k && vols[((struct fnode *)n)->vol].rm ? kfs_fsd_commit(n) : k;
}

void kfs_fsd_info(void *n, struct dirent *e)
{
    const struct fnode *f = n;
    memset(e, 0, sizeof *e);
    node_entry(f, e);
    e->attr = f->attr;
}

COLD int kfs_fsd_set_time(void *n, u32 which, u32 datetime, u32 ms) { return node_set_time(n, which, datetime, ms); }

/* an attribute change by name while the file is open: the node's copy too */
void kfs_fsd_set_attr(u32 vi, const struct dpos *p, u8 attr)
{
    struct fnode *f = node_find(vi, p);
    if (f) {
        f->attr = attr;
        f->created = 0;
    }
}

/* the file's entry and the volume's sectors onto the disk */
int kfs_fsd_commit(void *n)
{
    struct fnode *f = n;
    int k = node_sync(f);
    if (fat_flush_info(&vols[f->vol]))
        k = E_GEN;
    return bc_flush((int)vols[f->vol].dev) ? E_GEN : k;
}

int kfs_fsd_flush(u32 vi)
{
    int error = 0;
    for (u32 k = 0; k < nodes_top; k++)
        if (nodes[k].used && nodes[k].vol == vi && node_sync(&nodes[k]))
            error = E_GEN;
    if (fat_flush_info(&vols[vi]))
        error = E_GEN;
    return bc_flush((int)vols[vi].dev) ? E_GEN : error;
}

/* ---------------------------------------------------------------- paths */

/* a removable drive without a volume: nothing in it, or no FAT on it */
int kfs_none_err(const struct vol *v) { return v->none == VOL_NOMEDIA ? E_NOTREADY : E_GEN; }

/* "X:\A\B" (DOS's form of a full path) into the volume, the directory of
 * the last component and that component; bad: the error if a name is not
 * an 8.3 one */
int resolve(const char *full, struct target *t, int wild, int bad)
{
    char on[SUBST_PATH];
    full = subst_path(full, on, &t->root);
    u8 d = (u8)full[0];
    if (d >= 'a' && d <= 'z')
        d -= 32;
    if (d < 'A' || d > 'Z' || full[1] != ':' || (full[2] != '\\' && full[2] != '/' && full[2]))
        return E_PNF;
    t->v = kfs_vol(d - 'A');
    if (!t->v)
        return E_DRIVE;
    if (t->v->none)
        return kfs_none_err(t->v);
    t->vi = (u32)(t->v - vols);
    int k = fat_parse(full[2] ? full + 3 : "", &t->p, wild);
    if (k)
        return k == E_NAME ? bad : k;
    if (!t->p.n) {
        t->name = NULL;
        t->dir = 0;
        return 0;
    }
    t->name = t->p.c[t->p.n - 1];
    return fat_walk(t->v, &t->p, t->p.n - 1, &t->dir);
}

/* DOS character devices (CON, NUL, AUX, ...) are names in every directory:
 * those go to DOS (the caller sees "not ours") */
static int is_device(const u8 *name)
{
    if (!boot.lol_seg)
        return 0;
    u32 lol = LIN(boot.lol_seg, boot.lol_off), h = lol + 0x22, guard = 64;
    u8 want[8];
    memcpy(want, name, 8);
    if (want[0] == 0x05)
        want[0] = 0xE5;
    while (guard--) {
        u16 attr = peek16(V(h + 4));
        if ((attr & 0x8000) && peek32(V(h + 10)) == rd32(want) && peek32(V(h + 14)) == rd32(want + 4))
            return 1;
        u16 off = peek16(V(h)), seg = peek16(V(h + 2));
        if (off == 0xFFFF)
            break;
        h = LIN(seg, off);
    }
    return 0;
}

int path_device(const char *full)
{
    struct path p;
    return full[0] && full[1] == ':' && !fat_parse(full[2] ? full + 3 : "", &p, 0) && p.n &&
           is_device(p.c[p.n - 1]);
}

/* ------------------------------------------------- probes (kio.c)
 * The reads a call would make, made over the cache in kio.c's probe mode:
 * a sector that is not there is noted, nothing is read or changed. */

void probe_path(const char *full, int wild, u8 attr)
{
    struct target t;
    if (resolve(full, &t, wild, E_NAME))
        return;
    struct dirent e;
    struct dpos pos;
    u32 idx = 0;
    static const u8 all[11] = { '?', '?', '?', '?', '?', '?', '?', '?', '?', '?', '?' };
    if (wild)
        fat_dir_next(t.v, attr == A_VOL ? 0 : t.dir, &idx, t.name ? t.name : all, attr, &e, &pos);
    else if (t.name)
        fat_lookup(t.v, t.dir, t.name, &e, &pos);
}

void probe_next(struct vol *v, u32 dir, u32 idx, const u8 *pat, u8 attr)
{
    struct dirent e;
    struct dpos pos;
    if (v && !v->none && idx != 0xFFFF)
        fat_dir_next(v, dir, &idx, pat, attr, &e, &pos);
}

void probe_read(struct fnode *f, u32 pos, u32 n)
{
    u32 done;
    node_read(f, pos, NULL, n, &done);
}

/* ------------------------------------------------------------- the operations */

/* a probe: the chain of the file e at pos, which is about to be freed */
static void entry_ahead(struct vol *v, u32 vi, const struct dpos *pos, const struct dirent *e)
{
    struct fnode *f = node_find(vi, pos);
    fat_chain_ahead(v, f ? f->first : dent_clus(e, v));
}

/* a long name whose 8.3 form is made up: it gets a numeric tail (fat.c) */
static int wants_tail(const u8 *name, const struct lname *ln) { return ln && !fat_exact_alias(name, ln); }

/* The entry e at pos of volume vi is there: op_open of it */
int node_open(u32 vi, const struct dpos *pos, const struct dirent *e, u32 mode, u32 action, u8 attr,
              struct fnode **out, u32 *taken)
{
    if (e->attr & (A_DIR | A_VOL))
        return E_ACC;
    u32 ex = action & 0x0F;
    if (!ex)
        return E_EXISTS;
    if (((mode & 7) || ex == 2) && (e->attr & A_RO))
        return E_ACC;
    struct fnode *f = node_get(vi, pos, e);
    if (!f)
        return E_MANY;
    if (((f->flags & F_IMAGE) && ((mode & 7) || ex == 2)) ||    /* a running program's file: not for writing */
        ((mode & OPEN_SHARED) && !share_ok(f, mode))) {
        node_put(f);
        return E_SHARE;
    }
    *taken = 1;
    if (ex == 2) {
        u8 was = f->created ? f->created : (u8)(f->attr | 0x80);
        int k = node_truncate(f, 0);
        if (k) {
            node_put(f);
            return k;
        }
        if (!(mode & OPEN_W32) || (action & 0xF0))
            f->attr = (u8)((attr & (A_RO | A_HID | A_SYS)) | A_ARC);
        f->created = mode & OPEN_W32 && action & 0xF0 ? was : 0;
        *taken = 3;
    }
    *out = f;
    return 0;
}

/* open or create (DOS's extended open): action low nibble 0 fail, 1 open,
 * 2 truncate when it exists; high nibble 0 fail, 1 create when it does
 * not. *taken: 1 opened, 2 created, 3 truncated. In mode also: OPEN_SHARED,
 * a program's open: the rules of sharing hold (the caller counts it,
 * share_count); OPEN_W32, from KERNEL32: a file that exists shows the new
 * attributes only while it is open, then it has the old ones again, as in
 * Windows 98 SE. */
int op_open(const char *full, u32 mode, u32 action, u8 attr, const struct lname *ln,
            struct fnode **out, u32 *taken)
{
    struct target t;
    int k = resolve(full, &t, 0, E_FNF);
    if (k)
        return k;
    if (!t.name)
        return E_ACC;
    struct dirent e;
    struct dpos pos;
    /* An alias basis may already belong to a different file. A short
     * name with a case-preserving slot still uses normal open rules. */
    int tail = wants_tail(t.name, ln);
    k = tail ? E_FNF : fat_lookup(t.v, t.dir, t.name, &e, &pos);
    if (read_only(t.v) && (k ? k == E_FNF && (action & 0xF0) : (action & 0x0F) == 2))
        return kio_point() ? E_GEN : E_WRPROT;
    if (!k && kio_probing && (action & 0x0F) == 2 && !(e.attr & (A_DIR | A_VOL)))
        entry_ahead(t.v, t.vi, &pos, &e);   /* what cutting it to nothing reads */
    if (kio_point())
        return E_GEN;               /* a miss (KIO_TRY): nothing changed */
    if (k && k != E_FNF)
        return k;
    if (!k)
        return node_open(t.vi, &pos, &e, mode, action, attr, out, taken);
    if ((action & 0xF0) != 0x10)
        return E_FNF;
    if (is_device(t.name))
        return E_ACC;
    /* Check capacity before creating either directory entry. */
    if (!kfs_node_available())
        return E_MANY;
    k = fat_create(t.v, t.dir, t.name, ln, (u8)((attr & (A_RO | A_HID | A_SYS)) | A_ARC), 0, &e, &pos, tail);
    if (k)
        return k;
    struct fnode *f = node_get(t.vi, &pos, &e);
    if (!f)
        return E_MANY;
    wrote(f);
    *out = f;
    *taken = 2;
    return 0;
}

int op_getattr(const char *full, struct dirent *e)
{
    struct target t;
    int k = resolve(full, &t, 0, E_FNF);
    if (k)
        return k;
    if (!t.name) {
        memset(e, 0, sizeof *e);
        e->attr = A_DIR;
        return 0;
    }
    struct dpos pos;
    k = fat_lookup(t.v, t.dir, t.name, e, &pos);
    if (k)
        return k == E_FNF && t.root ? E_PNF : k;
    struct fnode *f = node_find(t.vi, &pos);
    if (f) {
        node_entry(f, e);
        e->attr = f->attr;
    }
    return 0;
}

int op_setattr(const char *full, u8 attr)
{
    struct target t;
    int k = resolve(full, &t, 0, E_FNF);
    if (k)
        return k;
    if (!t.name || t.root || (attr & (A_VOL | 0xC0)))
        return E_ACC;
    struct dirent e;
    struct dpos pos;
    if ((k = fat_lookup(t.v, t.dir, t.name, &e, &pos)) != 0)
        return k;
    if (read_only(t.v))
        return E_WRPROT;
    if ((attr & A_DIR) && !(e.attr & A_DIR))
        return E_ACC;
    e.attr = (u8)((e.attr & A_DIR) | (attr & (A_RO | A_HID | A_SYS | A_ARC)));
    struct fnode *f = node_find(t.vi, &pos);
    if (f) {
        f->attr = e.attr;
        f->created = 0;
    }
    k = fat_put_dirent(t.v, &pos, &e);
    return k ? k : rm_sync(t.vi);
}

/* delete: wildcards allowed (FCB delete); open and read-only files are refused */
COLD int op_delete(const char *full)
{
    struct target t;
    int k = resolve(full, &t, 1, E_FNF);
    if (k)
        return k;
    if (!t.name || t.root)
        return E_ACC;
    u32 idx = 0, n = 0, denied = 0;
    struct dirent e;
    struct dpos pos;
    while (!(k = fat_dir_next(t.v, t.dir, &idx, t.name, A_HID | A_SYS, &e, &pos))) {
        if (kio_probing) {          /* the first file's (mostly the only one's) reads, before anything goes */
            entry_ahead(t.v, t.vi, &pos, &e);
            if (kio_point())
                return E_GEN;
        }
        if (e.attr & A_RO || node_find(t.vi, &pos)) {
            denied = 1;
            continue;
        }
        if (read_only(t.v))
            return E_WRPROT;
        if ((k = fat_unlink(t.v, &pos, 1)) != 0)
            return k;
        n++;
        if (!fat_wild(t.name))
            break;
    }
    if (n && rm_sync(t.vi))
        return E_GEN;
    if (k && k != E_NOMORE)
        return k;
    return n ? 0 : denied ? E_ACC : E_FNF;
}

int op_mkdir(const char *full, int make, const struct lname *ln)
{
    struct target t;
    int k = resolve(full, &t, 0, E_PNF);
    if (k)
        return k;
    if (!t.name || t.root)
        return E_ACC;
    if (is_device(t.name))
        return E_ACC;
    if (read_only(t.v))
        return E_WRPROT;
    k = make ? fat_mkdir(t.v, t.dir, t.name, ln, wants_tail(t.name, ln)) : fat_rmdir(t.v, t.dir, t.name);
    return k ? k : rm_sync(t.vi);
}

int op_isdir(const char *full)
{
    struct target t;
    int k = resolve(full, &t, 0, E_PNF);
    if (k)
        return k;
    if (!t.name)
        return 0;
    struct dirent e;
    struct dpos pos;
    k = fat_lookup(t.v, t.dir, t.name, &e, &pos);
    if (k)
        return k == E_FNF ? E_PNF : k;
    return (e.attr & A_DIR) ? 0 : E_PNF;
}

/* w32: a call of KERNEL32's, where a file's own name in another case is
 * a new name */
COLD int op_rename(const char *from, const char *to, const struct lname *ln, int w32)
{
    struct target a, b;
    int k = resolve(from, &a, 0, E_FNF);
    if (k)
        return k;
    if ((k = resolve(to, &b, 0, E_ACC)) != 0)
        return k;
    if (a.v != b.v)
        return 0x11;                /* not the same device */
    if (!a.name || !b.name || a.root || b.root || is_device(b.name))
        return E_ACC;
    struct dirent e;
    struct dpos pos;
    if ((k = fat_lookup(a.v, a.dir, a.name, &e, &pos)) != 0)
        return k;
    if (read_only(a.v))
        return E_WRPROT;
    if (node_find(a.vi, &pos))
        return E_ACC;               /* open: refused, as SHARE refuses it */
    int same = w32 && a.dir == b.dir;
    for (u32 i = 0; i < 11; i++)
        same &= a.name[i] == b.name[i];
    if (same)
        k = fat_recase(a.v, &pos, &e, ln);
    else
        k = fat_rename(a.v, a.dir, a.name, b.dir, b.name, ln, wants_tail(b.name, ln));
    return k == E_DIRFULL ? E_ACC : k ? k : rm_sync(a.vi);
}

/* free space: clusters of spc sectors */
void op_space(struct vol *v, u32 *spc, u32 *total, u32 *freec)
{
    *spc = v->spc;
    *total = v->nclus;
    *freec = fat_free(v);
}

/* ---------------------------------------------- the kernel's own files */

/* The desktop image while a DOS program has the machine (dpmi.c): a file
 * on one of our drives, made and read by the kernel itself. NULL if the
 * drive is not ours or the file cannot be made. */
void *kfs_kopen(const char *full, int create)
{
    struct fnode *f;
    u32 taken = 0;
    if (!kfs_on || path_device(full) ||
        op_open(full, 2, create ? 0x12 : 0x01, A_HID | A_SYS, NULL, &f, &taken))
        return NULL;
    return f;
}

/* n bytes at pos: 0 if all of them were moved */
int kfs_kio(void *h, u32 pos, void *buf, u32 n, int write)
{
    u32 done = 0;
    struct fnode *f = h;
    int k = write ? node_write(f, pos, buf, n, &done) : node_read(f, pos, buf, n, &done);
    return k || done != n ? -1 : 0;
}

/* written out and closed; its sectors are the first the cache gives
 * up (the image is read once: it must not push out what the desktop
 * uses) */
void kfs_kclose(void *h)
{
    struct fnode *f = h;
    struct vol *v = &vols[f->vol];
    u32 n = (f->size + (1u << cshift(v)) - 1) >> cshift(v);
    flush_all();
    for (u32 k = 0; k < n; k++) {
        u32 c = node_clus(f, k);
        if (!c)
            break;
        bc_forget(v->dev, v->data + ((c - 2) << v->shift), 1u << v->shift);
    }
    node_put(f);
    flush_all();
}

/* IFSMgr_Ring0_FileIO on the kernel's drives (ifsmgr.c) */
void *kfs_r0_open(const char *full, u32 mode, u32 action, u32 attr, u32 *taken, int *err)
{
    struct fnode *f;
    *err = !kfs_on ? E_DRIVE : path_device(full) ? E_ACC :
           op_open(full, mode, action, (u8)attr, NULL, &f, taken);
    return *err ? NULL : f;
}

int kfs_r0_rw(void *h, u32 pos, void *buf, u32 n, int write, u32 *done)
{
    struct fnode *f = h;
    *done = 0;
    if (write && !n)
        return node_truncate(f, pos);
    return write ? node_write(f, pos, buf, n, done) : node_read(f, pos, buf, n, done);
}

u32 kfs_r0_size(void *h) { return ((struct fnode *)h)->size; }

/* ------------------------------------------------- pages from files (fmap.c)
 *
 * fmap.c keeps a reference to the node of each file pages come from, and
 * reads them through the cache by the file's runs on the disk. */

void kfs_node_ref(void *n) { ((struct fnode *)n)->refs++; }
void kfs_node_release(void *n) { node_put(n); }

void range_who_gone(u32 who)
{
    for (u32 k = 0; k < nodes_top; k++)
        if (nodes[k].used)
            range_drop(&nodes[k].ranges, RANGE_ALL, who);
}

/* image: not to be written while pages come from it; mapped: changes are
 * told to fmap.c (fmap_file_changed) */
void kfs_node_flags(void *n, int image, int mapped)
{
    struct fnode *f = n;
    f->flags = (u8)((f->flags & ~(F_IMAGE | F_MAPPED)) | (image ? F_IMAGE : 0) | (mapped ? F_MAPPED : 0));
}

u32 kfs_node_size(void *n) { return ((struct fnode *)n)->size; }

/* its pages may be read now: its disk is there. A DOS program that locked
 * the volume reaches the disk through INT 13h, which goes through the
 * same cache (int13_hook): what the pages read is what it wrote. Like the
 * swap file, the files must not be moved by a defragmenter meanwhile. */
int kfs_node_readable(void *n)
{
    u32 vi = ((struct fnode *)n)->vol;
    return kfs_on && vi < nvols && !vols[vi].dead;
}

/* the last of the n runs that starts at or before file sector fsec */
const struct swext *swext_at(const struct swext *e, u32 n, u32 fsec)
{
    u32 lo = 0;
    while (n - lo > 1) {
        u32 mid = (lo + n) / 2;
        if (e[mid].fsec <= fsec)
            lo = mid;
        else
            n = mid;
    }
    return e + lo;
}

/* The file's runs on the disk (file sector, disk sector, count), at most
 * max of them into ext (NULL: only counted); *n how many there are, *dev
 * the disk. known: so many are in ext from before, and the file has only
 * grown since. 0, or E_GEN for a broken chain. */
static int runs_on(struct fnode *f, struct swext *ext, u32 known, u32 max, u32 *cnt, u32 *dev)
{
    struct vol *v = &vols[f->vol];
    u32 sh = v->shift, nc = (f->size + (1u << cshift(v)) - 1) >> cshift(v), c = f->first, k = known, end = 0, i = 0;
    *dev = v->dev;
    *cnt = known;
    if (known) {                    /* on from the last cluster of the last one */
        end = ext[k - 1].lba + ext[k - 1].n;
        i = (ext[k - 1].fsec + ext[k - 1].n) >> sh;
        if (i >= nc)
            return 0;
        c = fat_get(v, ((end - fat_sector(v, 2)) >> sh) + 1);
    }
    for (; i < nc; i++) {
        if (c < 2 || fat_is_eoc(v, c))
            return E_GEN;
        u32 lba = fat_sector(v, c);
        if (k && lba == end) {
            if (ext && k <= max)
                ext[k - 1].n += 1u << sh;
        } else {
            if (ext && k < max) {
                ext[k].fsec = i << sh;
                ext[k].lba = lba;
                ext[k].n = 1u << sh;
            }
            k++;
        }
        end = lba + (1u << sh);
        if (i + 1 < nc)
            c = fat_get(v, c);
    }
    *cnt = k;
    return 0;
}

int kfs_node_runs(void *n, struct swext *ext, u32 max, u32 *cnt, u32 *dev)
{
    return runs_on(n, ext, 0, max, cnt, dev);
}

void kfs_r0_close(void *h) { node_put(h); }

/* The swap file (swap.c): opened, made if need be (hidden, system), and
 * bytes long, its clusters allocated but not written (what they held
 * stays: nobody reads it before swap.c writes it). Its sectors go to ext
 * as runs of the disk (file sector, disk sector, count; n at most max), in
 * file order; none of them is left in the cache. The file stays open for
 * good. 0, or a DOS error. */
int kfs_swapfile(const char *full, u32 bytes, u32 *dev, u32 *vol, struct swext *ext, u32 max, u32 *n)
{
    return kfs_fixedfile(full, A_HID | A_SYS, bytes, dev, vol, ext, max, n);
}

/* the same for a file of the attributes attr (the kernel's log, klog.c:
 * read-only, so that no program writes to it or cuts it short) */
COLD int kfs_fixedfile(const char *full, u8 attr, u32 bytes, u32 *dev, u32 *vol, struct swext *ext, u32 max, u32 *n)
{
    struct fnode *f;
    u32 taken = 0;
    if (!kfs_on || path_device(full) || !kfs_ata_drive((u32)((full[0] | 0x20) - 'a')))
        return E_ACC;
    int k = op_open(full, 2, 0x11, attr, NULL, &f, &taken);
    if (k)
        return k;
    int again = (f->flags & F_SWAP) != 0;  /* open already: swap.c grows it */
    struct vol *v = &vols[f->vol];
    u32 cs = cshift(v), ncl = (bytes + (1u << cs) - 1) >> cs;
    if (f->size > bytes)
        k = node_truncate(f, bytes);
    else if (f->size < bytes && !(k = node_hold(f)) && !(k = node_grow(f, ncl - 1))) {
        f->size = bytes;
        f->attr |= A_ARC;
        node_dirty(f, 0);
    }
    if (n)                          /* a part's changes go in the background */
        flush_all();
    if (k) {
        node_put(f);
        return k;
    }
    if (!n)
        goto kept;                  /* a part: the caller comes back for the rest */
    if (kfs_node_runs(f, ext, max, n, dev) || *n > max) {
        node_put(f);
        return E_GEN;               /* a broken chain, or too many pieces */
    }
    for (u32 i = 0; i < *n; i++)
        bc_forget(v->dev, ext[i].lba, ext[i].n);
    /* a disk checker or a defragmenter may still lock the volume: as
     * under Windows 98, they leave a hidden system file where it is, and
     * the kernel pages nothing out while DOS has the volume */
kept:
    f->flags |= F_SWAP;
    if (again)
        node_put(f);                /* its first reference is enough */
    *dev = v->dev;
    *vol = f->vol;
    return 0;
}

/* The swap file has grown (kfs_swapfile without n): the runs past the *n in
 * ext, which stay; *n more than max: the rest has no room there. settled:
 * the caller has waited until its FAT and what the cache had changed
 * of its new clusters, for a file that is gone, are on the disk
 * (kfs_commit_begin). Else that is done here. May be its own probe (KIO_TRY). */
COLD int kfs_swapfile_runs(const char *full, int settled, struct swext *ext, u32 max, u32 *n)
{
    struct fnode *f;
    u32 taken = 0, dev, had = *n, cnt = had;
    u8 probing = kio_probing;
    int k = op_open(full, 2, 1, 0, NULL, &f, &taken);
    if (k)
        return k;
    kio_probing = probing;          /* op_open ended the probe: nothing has changed yet */
    k = runs_on(f, ext, had, max, &cnt, &dev);
    if (!kio_point() && !k) {
        if (!settled)
            flush_all();
        for (u32 i = had ? had - 1 : 0; i < cnt && i < max; i++)
            bc_forget(dev, ext[i].lba, ext[i].n);
        *n = cnt;
    }
    node_put(f);
    return k;
}

/* What is changed is on its way to the disk of volume vi: the state for
 * bc_commit_step, or 0 (the caller has to do it the old way) */
u32 kfs_commit_begin(u32 vi)
{
    u32 dev = vols[vi].dev;
    return sync_all() & 1u << dev ? 0 : bc_commit_begin(dev);
}

/* A probe (kio.c) of kfs_swapfile: the directory and the FAT, as far as
 * the clusters the file has and those it gets are in it */
COLD void kfs_swapfile_ahead(const char *full, u32 bytes)
{
    static struct { u32 first, c, k; } at;  /* a probe goes on where the last one stopped */
    struct target t;
    struct dirent e;
    struct dpos pos;
    if (resolve(full, &t, 0, E_NAME) || !t.name)
        return;
    struct vol *v = t.v;
    int there = !fat_lookup(v, t.dir, t.name, &e, &pos);
    u32 cs = cshift(v), ncl = (bytes + (1u << cs) - 1) >> cs;
    if (kio_missing.n)
        return;
    struct fnode *f = there ? node_find(t.vi, &pos) : NULL;
    if (f && f->size < bytes) {
        write_ahead(f, bytes - 512, 512);
        return;
    }
    u32 c = there ? dent_clus(&e, v) : 0;
    if (c < 2) {
        fat_alloc_ahead(v, 0, ncl);
        return;
    }
    if (at.first != c || at.k >= ncl) {
        at.first = at.c = c;
        at.k = 0;
    }
    while (at.k < ncl) {
        c = fat_get(v, at.c);
        if (kio_missing.n)
            return;
        at.k++;
        if (c < 2 || fat_is_eoc(v, c)) {
            fat_alloc_ahead(v, at.c, ncl - at.k);
            break;
        }
        at.c = c;
    }
    if (!kio_missing.n)
        at.first = 0;
}

/* the volume is the kernel's now (not locked by a DOS program) */
int kfs_vol_ours(u32 vi) { return vi < nvols && !vols[vi].locked && !vols[vi].dead; }

/* they are counted, for at most about max_ms: 1 if there is more to count */
int kfs_count_free(u32 drive, u32 max_ms)
{
    struct vol *v = kfs_on ? kfs_vol(drive) : NULL;
    return v && !v->none && fat_count_free(v, max_ms);
}

/* free bytes of the volume of drive (A: = 0), 0 if it is not the kernel's */
u64 kfs_free_bytes(u32 drive)
{
    struct vol *v = kfs_on ? kfs_vol(drive) : NULL;
    return v && !v->none ? (u64)fat_free(v) << cshift(v) : 0;
}

void kfs_kdelete(const char *full)
{
    if (kfs_on && !op_delete(full))
        flush_all();
}

/* everything written so far onto the disks */
void kfs_flush(void)
{
    if (kfs_on) {
        flush_all();
        kfs_fd_leave();
    }
}

/* ------------------------------------ for the DOS long name API (lfn.c)
 * Full paths in 8.3 names ("X:\DIR\NAME.EXT"), on the kernel's FAT drives. */

int kfs_lfn_getattr(const char *full, struct dirent *e) { return op_getattr(full, e); }
/* the directory a SUBST drive's root is (full: any path on the drive) */
int kfs_lfn_dir(const char *full, u32 *clus)
{
    const char root[4] = { full[0], ':', '\\', 0 };
    struct target t;
    struct dirent e;
    struct dpos pos;
    int k = resolve(root, &t, 0, E_NAME);
    *clus = 0;
    if (k || !t.name)
        return k;
    if ((k = fat_lookup(t.v, t.dir, t.name, &e, &pos)) != 0)
        return k;
    if (!(e.attr & A_DIR))
        return E_PNF;
    *clus = dent_clus(&e, t.v);
    return 0;
}

int kfs_lfn_setattr(const char *full, u8 attr) { return op_setattr(full, attr); }
int kfs_lfn_mkdir(const char *full, int make, const struct lname *ln) { return op_mkdir(full, make, ln); }
int kfs_lfn_rename(const char *from, const char *to, const struct lname *ln) { return op_rename(from, to, ln, 0); }

/* one file, no wildcards (full is an exact 8.3 path) */
int kfs_lfn_delete(const char *full)
{
    for (const char *p = full; *p; p++)
        if (*p == '?' || *p == '*')
            return E_FNF;
    return op_delete(full);
}

/* a new empty file: full ends in the 8.3 name, or in the basis of the
 * alias when ln is a long name; *name83 gets the 8.3 name it got */
int kfs_lfn_create(const char *full, u8 attr, const struct lname *ln, u8 *name83)
{
    struct fnode *f;
    u32 taken;
    int k = op_open(full, 2, 0x10, attr, ln, &f, &taken);
    if (k)
        return k;
    struct dirent e;
    k = fat_get_dirent(&vols[f->vol], &f->pos, &e);
    if (!k)
        memcpy(name83, e.name, 11);
    node_put(f);
    return k;
}

/* which: 3 last write (date, time), 5 last access (date), 7 creation
 * (date, time, ms in 10 ms units) */
COLD int kfs_lfn_settime(const char *full, u32 which, u16 date, u16 time, u32 ms)
{
    struct target t;
    int k = resolve(full, &t, 0, E_FNF);
    if (k)
        return k;
    if (!t.name)
        return E_ACC;
    struct dirent e;
    struct dpos pos;
    if ((k = fat_lookup(t.v, t.dir, t.name, &e, &pos)) != 0)
        return k;
    struct fnode *f = node_find(t.vi, &pos);
    if (which == 3) {
        e.date = date;
        e.time = time;
        if (f) {
            f->date = date;
            f->time = time;
            f->flags &= (u8)~F_TOUCH;
        }
    } else if (which == 5) {
        e.adate = date;
        if (f) {
            f->adate = date;
            f->keep_used = 1;
        }
    } else {
        e.cdate = date;
        e.ctime = time;
        e.ctime_ms = (u8)ms;
        if (f) {
            f->cdate = date;
            f->ctime = time;
            f->cms = (u8)ms;
        }
    }
    k = fat_put_dirent(t.v, &pos, &e);
    return k ? k : rm_sync(t.vi);
}
