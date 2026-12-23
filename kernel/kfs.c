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
 *    (kfs_int2f, reached through the INT 2Fh hook of xms.c). No VM is
 *    switched and no BIOS call made.
 *  - Win32 programs: KERNEL32 calls the vendor API 420h-42Fh with full
 *    paths and its own handles (kfs_vendor_call), without DOS at all.
 *  - INT 13h for the BIOS units of these disks, INT 25h for their drives:
 *    served from the same cache, so a program that reads sectors sees what
 *    the file system wrote. Writing sectors of a mounted volume is refused
 *    (as Windows 98 refuses it without a volume lock); writing other
 *    sectors goes through the cache.
 *  - A DOS program that locks a volume (INT 21h AX=440Dh CX=084Ah/084Bh,
 *    as disk tools do under Windows 98) gets it to itself: the kernel
 *    writes everything out and DOS's own FAT code has the drive until the
 *    last unlock (see "volume locks" below).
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
#include "bootinfo.h"
#include "vmmint.h"
#include "kfs.h"
#include "usb.h"
#include "ifs.h"
#include "ios.h"
#include "../common/vendor/files.h"

extern u8 kfs_upcase[128];
static u8 drv_vol[26];              /* drive -> vols index + 1 */
/* the BIOS unit of a USB disk the BIOS had at boot, else 0; kept after the
 * disk went, so that INT 13h for it fails here and not in the BIOS's own
 * USB code (whose controller usb.c took) */
static u8 usb_bios[USBD_MAX];
static u32 disk_bios(u32 dev) { return dev < ATA_MAX ? ata[dev].bios : usb_bios[dev - DISK_USB0]; }
static u32 kfs_on;
static u16 old13_seg, old13_off, old25_seg, old25_off, old26_seg, old26_off;
static u32 cds_lin;                 /* DOS current directory structures */
static u32 ncds;

#define LIN(seg, off) (((u32)(u16)(seg) << 4) + (u16)(off))
static uptr V(u32 a) { LAUNDER(a); return a; }   /* V86 memory of the running VM */

static void media_look(u32 dev);

/* The volume behind a drive letter. The medium of a removable disk is
 * looked at first, so that the caller works with the disk that is in. */
struct vol *kfs_vol(u32 drive)
{
    drive = subst_drive(drive);
    if (drive < 26 && drv_vol[drive] && vols[drv_vol[drive] - 1].rm)
        media_look(vols[drv_vol[drive] - 1].dev);
    return drive < 26 && drv_vol[drive] && !vols[drv_vol[drive] - 1].locked ? &vols[drv_vol[drive] - 1] : NULL;
}

/* ---------------------------------------------------------------- clock */

static u32 clock_base;              /* seconds since 1980-01-01 at clock_ms */
static u32 clock_ms;

static u32 bcd(u8 v, int binary) { return binary ? v : (v >> 4) * 10 + (v & 15); }
static u8 cmos(u8 r) { outb(0x70, (u8)(0x80 | r)); return inb(0x71); }

static u32 days_from_civil(u32 y, u32 m, u32 d)    /* days since 1980-01-01 */
{
    u32 n = 0;
    static const u8 md[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    for (u32 i = 1980; i < y; i++)
        n += (i % 4 == 0 && (i % 100 != 0 || i % 400 == 0)) ? 366 : 365;
    for (u32 i = 1; i < m; i++)
        n += md[i - 1] + (i == 2 && y % 4 == 0 && (y % 100 != 0 || y % 400 == 0));
    return n + d - 1;
}

static void clock_init(void)
{
    for (u32 i = 0; i < 100000 && (cmos(0x0A) & 0x80); i++)
        ;
    u8 b = cmos(0x0B);
    int bin = b & 4;
    u32 s = bcd(cmos(0), bin), mi = bcd(cmos(2), bin), hr = cmos(4);
    int pm = !(b & 2) && (hr & 0x80);
    hr = bcd(hr & 0x7F, bin);
    if (!(b & 2)) {
        hr %= 12;
        if (pm)
            hr += 12;
    }
    u32 d = bcd(cmos(7), bin), mo = bcd(cmos(8), bin), y = bcd(cmos(9), bin), c = bcd(cmos(0x32), bin);
    y += (c >= 19 && c <= 21) ? c * 100 : (y < 80 ? 2000 : 1900);
    outb(0x70, 0x0D);               /* NMI back on, index on a harmless register */
    if (y < 1980 || y > 2107 || !mo || mo > 12 || !d || d > 31 || hr > 23 || mi > 59 || s > 59) {
        y = 2026, mo = 1, d = 1, hr = mi = s = 0;
    }
    clock_base = days_from_civil(y, mo, d) * 86400 + hr * 3600 + mi * 60 + s;
    clock_ms = vtd_ms();
}

/* The machine slept (apm.c): the time from the RTC again; seconds since
 * 1980-01-01 */
u32 kfs_clock_reset(void)
{
    clock_init();
    return clock_base;
}

/* the same with the milliseconds of the second */
u32 kfs_clock_ms(u32 *ms)
{
    u32 d = vtd_ms() - clock_ms;
    *ms = d % 1000;
    return clock_base + d / 1000;
}

/* the time as the file system has it now: seconds since 1980-01-01 */
u32 kfs_clock_now(void)
{
    return clock_base + (vtd_ms() - clock_ms) / 1000;
}

void fat_stamp(u16 *date, u16 *time) { fat_stamp_at(0, date, time); }

/* the time `ahead` seconds from now; the hundredths of a second in the
 * two-second step */
u32 fat_stamp_at(u32 ahead, u16 *date, u16 *time)
{
    u32 ms = vtd_ms() - clock_ms, t = clock_base + ms / 1000, hund = (t & 1) * 100 + ms % 1000 / 10;
    t += ahead;
    u32 days = t / 86400, sec = t % 86400;
    u32 y = 1980;
    for (;;) {
        u32 n = (y % 4 == 0 && (y % 100 != 0 || y % 400 == 0)) ? 366 : 365;
        if (days < n)
            break;
        days -= n;
        y++;
    }
    static const u8 md[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    u32 m = 1;
    for (; m < 12; m++) {
        u32 n = md[m - 1] + (m == 2 && y % 4 == 0 && (y % 100 != 0 || y % 400 == 0));
        if (days < n)
            break;
        days -= n;
    }
    *date = (u16)((y - 1980) << 9 | m << 5 | (days + 1));
    *time = (u16)((sec / 3600) << 11 | (sec / 60 % 60) << 5 | (sec % 60) / 2);
    return hund;
}

/* ---------------------------------------------------------- file nodes */

/* One node for each open file, whoever opened it: DOS (an SFT entry points
 * to it) or Win32 (a kernel handle does). */
#define MAX_NODES 128
#define NODE_RUNS 6                 /* runs of consecutive clusters a node remembers */
#define F_DIRTY 1                   /* the directory entry must be written */
#define F_STAMP 2                   /* date and time set by the program */
#define F_SWAP 4                    /* the swap file (swap.c): open for good, no hindrance to a volume lock */
#define F_IMAGE 8                   /* a program's image is paged from it (fmap.c): not written while it is */
#define F_MAPPED 16                 /* pages come from it (fmap.c): a change is told */
#define F_WROTE 64                  /* changed since it was opened (removable disks: written out at the last close) */
#define F_HELD 32                   /* its directory sector is held in the cache (node_hold) */
struct fnode {
    u8 used, vol, attr, flags;
    u16 refs;
    u16 date, time;
    struct dpos pos;
    /* its opens by DOS and Win32 programs: with read and with write access,
     * and those that keep others from reading and from writing it */
    u16 rd, wr, nord, nowr;
    u8 created;                     /* the attributes of a file that Win32 has created again: 80h | them (op_open) */
    u32 first, size;
    u32 ck, cc;                     /* the ck-th cluster of the chain is cc (0: none known) */
    u32 nrun;                       /* runs of the chain seen so far (node_clus) */
    struct crun { u32 k, c, n; } run[NODE_RUNS];   /* clusters k..k+n-1 are c..c+n-1 */
};
static struct fnode nodes[MAX_NODES];
static int nodes_dirty;             /* a node may have F_DIRTY: kfs_timer looks */
static u32 nodes_top;               /* no node at or past it has been used */

static struct fnode *node_find(u32 vi, const struct dpos *p)
{
    for (u32 i = 0; i < nodes_top; i++)
        if (nodes[i].used && nodes[i].vol == vi && nodes[i].pos.sec == p->sec && nodes[i].pos.off == p->off)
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
            f->attr = e->attr;
            f->first = dent_clus(e, &vols[vi]);
            f->size = e->size;
            f->date = e->date;
            f->time = e->time;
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
static void share_count(struct fnode *f, u32 mode, int by)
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

/* Before a change: the sector of the directory entry stays in the cache
 * until the change is in it. The program hears of a sector that cannot
 * be read while nothing has changed, not (or never) at its last close. */
static int node_hold(struct fnode *f)
{
    if (vols[f->vol].dead)
        return E_GEN;
    f->flags |= F_WROTE;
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
static int node_sync(struct fnode *f)
{
    if (vols[f->vol].dead)
        return 0;                   /* media_change told what was lost */
    if (!(f->flags & F_DIRTY)) {
        node_unhold(f);
        return 0;
    }
    struct vol *v = &vols[f->vol];
    struct dirent e;
    if (fat_get_dirent(v, &f->pos, &e))
        return E_GEN;
    e.size = f->size;
    e.lo = (u16)f->first;
    e.hi = v->type == 32 ? (u16)(f->first >> 16) : 0;
    e.attr = f->created ? f->created & 0x7F : f->attr;
    if (f->flags & F_STAMP) {
        e.date = f->date;
        e.time = f->time;
    } else {
        fat_stamp(&e.date, &e.time);
        f->date = e.date;
        f->time = e.time;
    }
    e.adate = e.date;
    int status = fat_put_dirent(v, &f->pos, &e);
    if (!status) {
        f->flags &= (u8)~F_DIRTY;
        node_unhold(f);
    }
    return status;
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
    return bc_write_out(v->dev) || k ? E_GEN : 0;
}

static void node_put(struct fnode *f)
{
    if (!f || !f->used)
        return;
    if (--f->refs)
        return;
    if (node_sync(f))
        kprintf("kfs: a closed file's directory entry could not be written\n");
    if ((f->flags & F_WROTE) && rm_sync(f->vol))
        kprintf("kfs: a closed file could not be written to the removable disk\n");
    f->used = 0;
}

/* Record which disks still owe metadata, even if the data sectors
 * themselves can be written. A later commit can retry an open file. */
static u32 sync_all(void)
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

#define RUN_TICK 64                 /* at most this many sectors per tick */

#ifdef KFS_WAIT_TRACE
/* H02, QEMU only. Group consecutive Win32 calls to the same kernel
 * handle. Count work while in the kernel, not time between calls.
 * Use E9 directly: adding traffic to W98RW.LOG would change the test. */
extern u32 bc_forced;
static struct {
    u32 op, handle, calls, bytes, ms, peak, pos, hit, miss, forced, direct;
    u32 paced, pace_ms, drained, may_wait;
} wt;

static void wait_report(void)
{
    if (!wt.calls)
        return;
    char line[320];
    snprintf(line, sizeof line,
             "KFSWAIT %s h=%u calls=%u bytes=%u ms=%u max_ms=%u max_pos=%u hits=%u misses=%u "
             "forced=%u direct=%u paced=%u pace_ms=%u drained=%u capacity=%u may_wait=%u\n",
             wt.op == W98RW_FS_WRITE ? "write" : wt.op == W98RW_FS_READ ? "read" : "commit",
             wt.handle, wt.calls, wt.bytes, wt.ms, wt.peak, wt.pos, wt.hit, wt.miss,
             wt.forced, wt.direct, wt.paced, wt.pace_ms, wt.drained, bc_capacity(), wt.may_wait);
    for (const char *s = line; *s; s++)
        outb(0xE9, (u8)*s);
    memset(&wt, 0, sizeof wt);
}
#endif

static u32 flush_all(void)
{
    u32 failed = sync_all();
    return failed | bc_flush_errors(-1);
}

/* IRQ 0: a second after the first change the cache goes out: in the
 * background where the disk works by interrupt (bc_pump), else a little at
 * each tick (about 2 ms of writing), so that the clock, the sound and the
 * programs do not wait for the whole of it */
void kfs_timer(void)
{
    if (!kfs_on)
        return;
    kio_timer();
    ata_watch();
    bc_give_back();
    bc_usb_idle();
    swap_timer();
    if (bc_dirty_age() >= 1000) {
        sync_all();
        if (!bc_held() && !bc_pump())   /* in the background, by the disk's interrupt */
            bc_drain(RUN_TICK, 2);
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

/* after a program wrote n bytes: once as much waits to be written as may (bc_mark),
 * the writer pays for its share of the writing, and the cache never fills
 * up with changes (which would make one long write of all of them) */
static int write_paced(u32 n)
{
    if (!bc_over(0))
        return 0;
    return bc_drain(n / 512 + 8, ~0u) != 0;
}

/* ------------------------------------------------------------ file data */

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
    for (u32 j = 0; j < f->nrun; j++) {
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

static int node_read(struct fnode *f, u32 pos, u8 *buf, u32 n, u32 *done)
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
                return E_GEN;
            if (buf)                /* NULL: kio.c's probe */
                memcpy(buf + *done, b->data + so, m);
            bc_put(b);
            *done += m;
            continue;
        }
        u32 ns = avail / 512;
        if (bc_read(v->dev, lba, ns, buf ? buf + *done : NULL))
            return E_GEN;
        *done += ns * 512;
    }
    return 0;
}

/* 428h EBX 6: n bytes of a file by its name from pos on brought into the
 * cache, and the first ncopy of them into buf. The caller holds no handle, so a thread that waits for
 * the disk here (KIO_TRY) or ends meanwhile leaves nothing open. */
static int op_open(const char *full, u32 mode, u32 action, u8 attr, const struct lname *ln,
                   struct fnode **out, u32 *taken);
static int op_peek(const char *full, u32 pos, u32 n, u8 *buf, u32 ncopy, u32 *done)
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

static u8 zeros[4096];

/* kio.c's probe of node_write_ (n not 0): the sectors it reads before and
 * between its changes, the FAT and those written only in part. Nothing is
 * changed, so a caller may be given up for them. */
static void write_ahead(struct fnode *f, u32 pos, u32 n)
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
static int write_cached(struct fnode *f, u32 pos, u32 n)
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
static int node_write(struct fnode *f, u32 pos, const u8 *buf, u32 n, u32 *done)
{
    *done = 0;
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
    f->flags = (u8)((f->flags | F_DIRTY) & ~F_STAMP); nodes_dirty = 1;
    return 0;

failed:
    /* Earlier pieces have already advanced the caller's count and the
     * in-memory length. Publish those even if the next transfer fails. */
    if (*done) {
        node_changed(f);
        f->flags = (u8)((f->flags | F_DIRTY) & ~F_STAMP);
        nodes_dirty = 1;
    }
    /* The first node_grow may have allocated the whole request. Only
     * trim an extension. Keep everything up to the greater of the old
     * end and the accepted prefix, including an existing partial cluster. */
    if (pos + n > f->size)
        node_trim(f);
    return E_GEN;
}

/* the file ends at size: clusters past it go, or zeros fill up to it */
static int node_truncate(struct fnode *f, u32 size)
{
    struct vol *v = &vols[f->vol];
    if (f->flags & F_IMAGE)
        return E_SHARE;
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
    f->flags = (u8)((f->flags | F_DIRTY) & ~F_STAMP); nodes_dirty = 1;
    return 0;
}

/* ------------------------------------------ the FAT code for an FSD
 * fatfsd.c serves FAT volumes that IOS gives to IFSMgr with the same FAT
 * code and file nodes as the kernel's own drives: the volume is a slot of
 * vols[] with no drive letter of the kernel's, on a disk number that
 * reaches the volume through IOS (DISK_IOS0 on, fatfsd.c). */

static int vol_open_files(u32 i);

int kfs_fsd_mount(u32 dev, u32 sectors, int removable)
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
void kfs_fsd_unmount(u32 vi)
{
    if (vi >= nvols)
        return;
    for (u32 k = 0; k < nodes_top; k++)
        if (nodes[k].used && nodes[k].vol == vi) {
            node_sync(&nodes[k]);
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

int kfs_fsd_done(u32 vi) { return rm_sync(vi); }
int kfs_fsd_read(void *n, u32 pos, void *buf, u32 len, u32 *done) { return node_read(n, pos, buf, len, done); }

int kfs_fsd_write(void *n, u32 pos, const void *buf, u32 len, u32 *done)
{
    int k = node_write(n, pos, buf, len, done);
    write_paced(*done);
    return k;
}

int kfs_fsd_trunc(void *n, u32 size) { return node_truncate(n, size); }

void kfs_fsd_info(void *n, u32 *size, u8 *attr, u32 *datetime, u32 *first)
{
    struct fnode *f = n;
    *size = f->size;
    *attr = f->attr;
    *datetime = (u32)f->date << 16 | f->time;
    *first = f->first;
}

int kfs_fsd_set_time(void *n, u32 datetime)
{
    struct fnode *f = n;
    if (node_hold(f))
        return E_GEN;
    f->date = (u16)(datetime >> 16);
    f->time = (u16)datetime;
    f->flags |= F_DIRTY | F_STAMP;
    nodes_dirty = 1;
    return 0;
}

/* an attribute change by name while the file is open: the node's copy too */
void kfs_fsd_set_attr(u32 vi, const struct dpos *p, u8 attr)
{
    struct fnode *f = node_find(vi, p);
    if (f)
        f->attr = attr;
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

struct target {
    struct vol *v;
    u32 vi, dir;                    /* the directory the last component is in */
    struct path p;
    const u8 *name;                 /* the last component (NULL: the root) */
    int root;                       /* the directory of a SUBST drive: a root all the same */
};

/* "X:\A\B" (DOS's form of a full path) into the volume, the directory of
 * the last component and that component */
static int resolve(const char *full, struct target *t, int wild)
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
        return k;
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
    while (guard--) {
        u16 attr = peek16(V(h + 4));
        if (attr & 0x8000) {
            u32 i = 0;
            while (i < 8 && peek8(V(h + 10 + i)) == (name[i] == 0x05 ? 0xE5 : name[i]))
                i++;
            if (i == 8)
                return 1;
        }
        u16 off = peek16(V(h)), seg = peek16(V(h + 2));
        if (off == 0xFFFF)
            break;
        h = LIN(seg, off);
    }
    return 0;
}

static int path_device(const char *full)
{
    struct path p;
    return full[0] && full[1] == ':' && !fat_parse(full[2] ? full + 3 : "", &p, 0) && p.n &&
           is_device(p.c[p.n - 1]);
}

/* ------------------------------------------------- probes (kio.c)
 * The reads a call would make, made over the cache in kio.c's probe mode:
 * a sector that is not there is noted, nothing is read or changed. */

static void probe_path(const char *full, int wild, u8 attr)
{
    struct target t;
    if (resolve(full, &t, wild))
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

static void probe_next(struct vol *v, u32 dir, u32 idx, const u8 *pat, u8 attr)
{
    struct dirent e;
    struct dpos pos;
    if (v && !v->none && idx != 0xFFFF)
        fat_dir_next(v, dir, &idx, pat, attr, &e, &pos);
}

static void probe_read(struct fnode *f, u32 pos, u32 n)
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

/* open or create (DOS's extended open): action low nibble 0 fail, 1 open,
 * 2 truncate when it exists; high nibble 0 fail, 1 create when it does
 * not. *taken: 1 opened, 2 created, 3 truncated. In mode also: OPEN_SHARED,
 * a program's open: the rules of sharing hold (the caller counts it,
 * share_count); OPEN_W32, from KERNEL32: a file that exists shows the new
 * attributes only while it is open, then it has the old ones again, as in
 * Windows 98 SE. */
#define OPEN_SHARED 0x10000
#define OPEN_W32 0x20000
static int op_open(const char *full, u32 mode, u32 action, u8 attr, const struct lname *ln,
                   struct fnode **out, u32 *taken)
{
    struct target t;
    int k = resolve(full, &t, 0);
    if (k)
        return k == E_NAME ? E_FNF : k;
    if (!t.name)
        return E_ACC;
    struct dirent e;
    struct dpos pos;
    /* An alias basis may already belong to a different file. A short
     * name with a case-preserving slot still uses normal open rules. */
    int tail = ln && !fat_exact_alias(t.name, ln);
    k = tail ? E_FNF : fat_lookup(t.v, t.dir, t.name, &e, &pos);
    if (!k && kio_probing && (action & 0x0F) == 2 && !(e.attr & (A_DIR | A_VOL)))
        entry_ahead(t.v, t.vi, &pos, &e);   /* what cutting it to nothing reads */
    if (kio_point())
        return E_GEN;               /* a miss (KIO_TRY): nothing changed */
    if (k && k != E_FNF)
        return k;
    if (!k) {
        if (e.attr & (A_DIR | A_VOL))
            return E_ACC;
        u32 ex = action & 0x0F;
        if (!ex)
            return E_EXISTS;
        if ((mode & 7) && (e.attr & A_RO))
            return E_ACC;
        if (ex == 2 && (e.attr & A_RO))
            return E_ACC;
        struct fnode *f = node_get(t.vi, &pos, &e);
        if (!f)
            return E_MANY;
        if ((f->flags & F_IMAGE) && ((mode & 7) || ex == 2)) {
            node_put(f);            /* a running program's file: not for writing */
            return E_SHARE;
        }
        if ((mode & OPEN_SHARED) && !share_ok(f, mode)) {
            node_put(f);
            return E_SHARE;
        }
        if (ex == 2) {
            u8 was = f->created ? f->created : (u8)(f->attr | 0x80);
            if ((k = node_truncate(f, 0)) != 0) {
                node_put(f);
                return k;
            }
            if (!(mode & OPEN_W32) || (action & 0xF0))
                f->attr = (u8)((attr & (A_RO | A_HID | A_SYS)) | A_ARC);
            f->created = mode & OPEN_W32 && action & 0xF0 ? was : 0;
            *taken = 3;
        } else
            *taken = 1;
        *out = f;
        return 0;
    }
    if ((action & 0xF0) != 0x10)
        return E_FNF;
    if (is_device(t.name))
        return E_ACC;
    /* Check capacity before creating either directory entry. */
    if (!kfs_node_available())
        return E_MANY;
    k = fat_create_alias(t.v, t.dir, t.name, ln, (u8)((attr & (A_RO | A_HID | A_SYS)) | A_ARC),
                         0, &e, &pos, tail);
    if (k)
        return k;
    struct fnode *f = node_get(t.vi, &pos, &e);
    if (!f)
        return E_MANY;
    f->flags |= F_WROTE;
    *out = f;
    *taken = 2;
    return 0;
}

static int op_getattr(const char *full, struct dirent *e)
{
    struct target t;
    int k = resolve(full, &t, 0);
    if (k)
        return k == E_NAME ? E_FNF : k;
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
        e->size = f->size;
        e->date = f->date;
        e->time = f->time;
        e->attr = f->attr;
    }
    return 0;
}

static int op_setattr(const char *full, u8 attr)
{
    struct target t;
    int k = resolve(full, &t, 0);
    if (k)
        return k == E_NAME ? E_FNF : k;
    if (!t.name || t.root || (attr & (A_VOL | 0xC0)))
        return E_ACC;
    struct dirent e;
    struct dpos pos;
    if ((k = fat_lookup(t.v, t.dir, t.name, &e, &pos)) != 0)
        return k;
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
static int op_delete(const char *full)
{
    struct target t;
    int k = resolve(full, &t, 1);
    if (k)
        return k == E_NAME ? E_FNF : k;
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

static int op_mkdir(const char *full, int make, const struct lname *ln)
{
    struct target t;
    int k = resolve(full, &t, 0);
    if (k)
        return k == E_NAME ? E_PNF : k;
    if (!t.name || t.root)
        return E_ACC;
    if (is_device(t.name))
        return E_ACC;
    k = make ? fat_mkdir(t.v, t.dir, t.name, ln) : fat_rmdir(t.v, t.dir, t.name);
    return k ? k : rm_sync(t.vi);
}

static int op_isdir(const char *full)
{
    struct target t;
    int k = resolve(full, &t, 0);
    if (k)
        return k == E_NAME ? E_PNF : k;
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
static int op_rename(const char *from, const char *to, const struct lname *ln, int w32)
{
    struct target a, b;
    int k = resolve(from, &a, 0);
    if (k)
        return k == E_NAME ? E_FNF : k;
    if ((k = resolve(to, &b, 0)) != 0)
        return k == E_NAME ? E_ACC : k;
    if (a.v != b.v)
        return 0x11;                /* not the same device */
    if (!a.name || !b.name || a.root || b.root || is_device(b.name))
        return E_ACC;
    struct dirent e;
    struct dpos pos;
    if ((k = fat_lookup(a.v, a.dir, a.name, &e, &pos)) != 0)
        return k;
    if (node_find(a.vi, &pos))
        return E_ACC;               /* open: refused, as SHARE refuses it */
    int same = w32 && a.dir == b.dir;
    for (u32 i = 0; i < 11; i++)
        same &= a.name[i] == b.name[i];
    if (same)
        k = fat_recase(a.v, &pos, &e, ln);
    else
        k = fat_rename(a.v, a.dir, a.name, b.dir, b.name, ln);
    return k == E_DIRFULL ? E_ACC : k ? k : rm_sync(a.vi);
}

/* free space: clusters of spc sectors */
static void op_space(struct vol *v, u32 *spc, u32 *total, u32 *freec)
{
    *spc = v->spc;
    *total = v->nclus;
    *freec = fat_free(v);
}

/* ------------------------------------------------ DOS: the redirector */

#define SDA_DTA 0x0C
#define SDA_FN1 0x9E
#define SDA_FN2 0x11E
#define SDA_SDB 0x19E
#define SDA_DIRENT 0x1B3
#define SDA_SATTR 0x24D
#define SDA_EXT_ACTION 0x2DD
#define SDA_EXT_ATTR 0x2DF
#define SDA_EXT_MODE 0x2E1
#define SFT_MAGIC 0x464B            /* "KF" at SFT+09h: the node index is at +07h */
#define SDB_MAGIC 0x4B46

static u32 sda(void) { return LIN(boot.sda_seg, boot.sda_off); }

static void get_name(u32 lin, char *buf, u32 size)
{
    u32 i = 0;
    for (; i < size - 1; i++)
        if (!(buf[i] = (char)peek8(V(lin + i))))
            break;
    buf[i] = 0;
}

static int ours_path(u32 lin)
{
    u8 d = peek8(V(lin));
    return peek8(V(lin + 1)) == ':' && d >= 'A' && d <= 'Z' && kfs_vol(d - 'A');
}

static struct fnode *sft_node(u32 sft)
{
    if (!(peek16(V(sft + 5)) & 0x8000) || peek16(V(sft + 9)) != SFT_MAGIC)
        return NULL;
    u32 i = peek16(V(sft + 7));
    if (!i || i > MAX_NODES || !nodes[i - 1].used)
        return NULL;
    return &nodes[i - 1];
}

static void sft_fill(u32 sft, struct fnode *f, const u8 *name, u32 mode)
{
    struct vol *v = &vols[f->vol];
    poke8(V(sft + 4), f->attr);
    poke16(V(sft + 5), (u16)(0x8040 | v->drive));
    poke16(V(sft + 7), (u16)(f - nodes + 1));
    poke16(V(sft + 9), SFT_MAGIC);
    poke16(V(sft + 0x0B), (u16)f->first);
    poke16(V(sft + 0x0D), f->time);
    poke16(V(sft + 0x0F), f->date);
    poke32(V(sft + 0x11), f->size);
    poke32(V(sft + 0x15), 0);
    poke32(V(sft + 0x1B), f->pos.sec);
    poke16(V(sft + 0x19), (u16)mode);  /* the cluster read last, which nobody asks for: how it was opened */
    poke8(V(sft + 0x1F), (u8)(f->pos.off / 32));
    for (u32 i = 0; i < 11; i++)
        poke8(V(sft + 0x20 + i), name[i]);
}

/* the 8.3 name of a full path's last part, for the SFT */
static void last_name(const char *full, u8 *name)
{
    struct path p;
    memset(name, ' ', 11);
    if (!fat_parse(full[2] ? full + 3 : "", &p, 0) && p.n)
        memcpy(name, p.c[p.n - 1], 11);
}

static void put_dirent(u32 lin, const struct dirent *e)
{
    const u8 *s = (const u8 *)e;
    for (u32 i = 0; i < 32; i++)
        poke8(V(lin + i), s[i]);
}

/* find: the SDB keeps drive | 80h, the pattern, the attributes, the next
 * entry, the directory's cluster and our mark */
static int find_next(u32 sdb, u32 out)
{
    u32 d = peek8(V(sdb)) & 0x1F;
    struct vol *v = kfs_vol(d);
    if (!v || v->none || peek16(V(sdb + 19)) != SDB_MAGIC)
        return E_NOMORE;
    u8 pat[11];
    for (u32 i = 0; i < 11; i++)
        pat[i] = peek8(V(sdb + 1 + i));
    u8 attr = peek8(V(sdb + 12));
    u32 idx = peek16(V(sdb + 13)), dir = peek32(V(sdb + 15));
    if (idx == 0xFFFF)
        return E_NOMORE;
    struct dirent e;
    struct dpos pos;
    int k = fat_dir_next(v, dir, &idx, pat, attr, &e, &pos);
    if (k) {
        poke16(V(sdb + 13), 0xFFFF);
        return E_NOMORE;
    }
    struct fnode *f = node_find((u32)(v - vols), &pos);
    if (f) {
        e.size = f->size;
        e.date = f->date;
        e.time = f->time;
    }
    poke16(V(sdb + 13), idx > 0xFFFE ? 0xFFFF : (u16)idx);
    put_dirent(out, &e);
    return 0;
}

static void probe_dnext(u32 sdb)
{
    u8 pat[11];
    if (peek16(V(sdb + 19)) != SDB_MAGIC)
        return;
    for (u32 i = 0; i < 11; i++)
        pat[i] = peek8(V(sdb + 1 + i));
    probe_next(kfs_vol(peek8(V(sdb)) & 0x1F), peek32(V(sdb + 15)), peek16(V(sdb + 13)), pat, peek8(V(sdb + 12)));
}

static int find_first(const char *full, u8 attr, u32 sdb, u32 out)
{
    struct target t;
    int k = resolve(full, &t, 1);
    if (k)
        return k == E_NAME ? E_NOMORE : k;
    u8 all[11];
    memset(all, '?', 11);
    const u8 *pat = t.name ? t.name : all;
    if (attr == A_VOL) {
        if (subst_dir(((u8)full[0] | 0x20) - 'a'))
            return E_NOMORE;        /* as on Windows 98 */
        t.dir = 0;                  /* the label is in the root */
    }
    poke8(V(sdb), (u8)(0x80 | t.v->drive));
    for (u32 i = 0; i < 11; i++)
        poke8(V(sdb + 1 + i), pat[i]);
    poke8(V(sdb + 12), attr);
    poke16(V(sdb + 13), 0);
    poke32(V(sdb + 15), t.dir);
    poke16(V(sdb + 19), SDB_MAGIC);
    return find_next(sdb, out);
}

/* the INT frame of the INT 2Fh hook: CF into its flags, then IRET */
static void ret_cf(struct regs *r, int err)
{
    u32 st = LIN(r->ss, r->esp);
    u16 f = peek16(V(st + 4));
    if (err) {
        f |= 1;
        /* no room, on the disk or in a directory: "access denied" to a
         * DOS program */
        if (err == E_FULL || err == E_DIRFULL || err == 0x70)
            err = E_ACC;
        r->eax = (r->eax & 0xFFFF0000u) | (u16)err;
    } else
        f &= (u16)~1;
    poke16(V(st + 4), f);
    v86_iret(r);
}


/* ------------------------------ DOS: the redirector for an FSD's drives */

#define SFT_IFS 0x4649              /* "IF" at SFT+09h: the ifs handle - IFS_HANDLE0 + 1 at +07h */
#define SDB_IFS 0x4649              /* at SDB+13h; +0Dh the search slot, +0Fh its number */

static int ifs_path(u32 lin)
{
    u8 d = peek8(V(lin));
    return peek8(V(lin + 1)) == ':' && d >= 'A' && d <= 'Z' && ifs_drive(d - 'A');
}

static u32 sft_ifs(u32 sft)
{
    if (!(peek16(V(sft + 5)) & 0x8000) || peek16(V(sft + 9)) != SFT_IFS)
        return 0;
    return IFS_HANDLE0 + peek16(V(sft + 7)) - 1;
}

/* DOS searches: the FSD's searches, a few at a time (DOS never says it
 * is done with one): the oldest gives way, and a program's end with it */
#define IFS_DFIND 8
static struct { u32 h, seq, used; struct vm *vm; u16 psp; } dfind[IFS_DFIND];
static u32 dfind_seq;

static void dfind_end(struct vm *v, int all, u16 psp)
{
    for (u32 k = 0; k < IFS_DFIND; k++)
        if (dfind[k].h && dfind[k].vm == v && (all || dfind[k].psp == psp)) {
            ifs_close(dfind[k].h);
            dfind[k].h = 0;
        }
}

/* a DOS program ended: its FSD searches go (its files DOS closes itself) */
void kfs_prog_end(u16 psp) { dfind_end(vm_cur, 0, psp); }

/* a DOS VM ended: what it had open on FSD drives goes, its searches, the
 * files of its SFT and what KERNEL32 or a DOS extender opened there */
void kfs_vm_gone(struct vm *v)
{
    dfind_end(v, 1, 0);
    lfn_vm_gone(v);
    ifs_release(-1, (u32)(v - vms) + 1);
}

static int fcb_match(const u8 *pat, const u8 *name)
{
    for (u32 i = 0; i < 11; i++)
        if (pat[i] != '?' && pat[i] != name[i])
            return 0;
    return 1;
}

static int dos_attr_ok(u8 want, u32 have)
{
    if (want == A_VOL)
        return (have & A_VOL) != 0;
    if (have & A_VOL)
        return 0;
    return !(have & (A_HID | A_SYS | A_DIR) & ~want);
}

static int ifs_dnext(u32 sdb, u32 out, struct ifs_found *f, int first)
{
    u32 slot = peek16(V(sdb + 13)), seq = peek32(V(sdb + 15));
    if (slot >= IFS_DFIND || dfind[slot].seq != seq || !dfind[slot].h)
        return E_NOMORE;
    u8 pat[11], want = peek8(V(sdb + 12));
    for (u32 i = 0; i < 11; i++)
        pat[i] = peek8(V(sdb + 1 + i));
    for (int n = 0;; n++) {
        if ((n || !first) && ifs_find_next(dfind[slot].h, f)) {
            ifs_close(dfind[slot].h);
            dfind[slot].h = 0;
            return E_NOMORE;
        }
        if (fcb_match(pat, f->name83) && dos_attr_ok(want, f->attr))
            break;
    }
    struct dirent e;
    memset(&e, 0, sizeof e);
    memcpy(e.name, f->name83, 11);
    e.attr = (u8)f->attr;
    e.time = (u16)f->datetime;
    e.date = (u16)(f->datetime >> 16);
    e.size = f->size;
    put_dirent(out, &e);
    return 0;
}

static int ifs_dfirst(const char *full, u8 attr, u32 sdb, u32 out)
{
    char dir[132];
    u32 n = (u32)strlen(full), cut = 3;
    for (u32 i = 0; i < n; i++)
        if (full[i] == '\\')
            cut = i + 1;
    if (n >= sizeof dir - 2 || cut < 3)
        return E_PNF;
    memcpy(dir, full, cut);
    dir[cut] = '*';
    dir[cut + 1] = 0;
    u8 pat[11];
    struct path p;
    if (fat_parse(full[cut] ? full + cut : "????????.???", &p, 1) || p.n != 1)
        return E_PNF;
    memcpy(pat, p.c[0], 11);
    u32 k = 0;
    for (u32 i = 1; i < IFS_DFIND; i++)
        if (!dfind[i].h || dfind[i].used < dfind[k].used)
            k = i;
    if (dfind[k].h) {
        ifs_close(dfind[k].h);
        dfind[k].h = 0;
    }
    struct ifs_found f;
    int e = ifs_find_first(dir, attr == A_VOL ? A_VOL : 0x37, 0, &dfind[k].h, &f);
    if (e) {
        dfind[k].h = 0;
        return e == E_FNF ? E_NOMORE : e;
    }
    dfind[k].seq = ++dfind_seq;
    dfind[k].used = dfind_seq;
    dfind[k].vm = vm_cur;
    dfind[k].psp = vm_psp();
    poke8(V(sdb), (u8)(0x80 | (full[0] - 'A')));
    for (u32 i = 0; i < 11; i++)
        poke8(V(sdb + 1 + i), pat[i]);
    poke8(V(sdb + 12), attr);
    poke16(V(sdb + 13), (u16)k);
    poke32(V(sdb + 15), dfind[k].seq);
    poke16(V(sdb + 19), SDB_IFS);
    return ifs_dnext(sdb, out, &f, 1);
}

static void ifs_sft_fill(u32 sft, u32 h, const char *full)
{
    struct ifs_stat st;
    ifs_stat(h, &st);
    u8 name[11];
    last_name(full, name);
    poke8(V(sft + 4), (u8)st.attr);
    poke16(V(sft + 5), (u16)(0x8040 | (full[0] - 'A')));
    poke16(V(sft + 7), (u16)(h - IFS_HANDLE0 + 1));
    poke16(V(sft + 9), SFT_IFS);
    poke16(V(sft + 0x0B), 0);
    poke16(V(sft + 0x0D), (u16)st.datetime);
    poke16(V(sft + 0x0F), (u16)(st.datetime >> 16));
    poke32(V(sft + 0x11), st.size);
    poke32(V(sft + 0x15), 0);
    poke16(V(sft + 0x19), 0);
    poke32(V(sft + 0x1B), 0);
    poke8(V(sft + 0x1F), 0);
    for (u32 i = 0; i < 11; i++)
        poke8(V(sft + 0x20 + i), name[i]);
}

static void space16(u32 spc, u32 bps, u32 total, u32 fr, struct regs *r)
{
    while (total > 0xFFF6 && spc < 0x80) {
        spc *= 2, total /= 2, fr /= 2;
    }
    if (total > 0xFFF6) total = 0xFFF6;
    if (fr > total) fr = total;
    SET16(r->eax, spc);
    SET16(r->ebx, total);
    SET16(r->ecx, bps);
    SET16(r->edx, fr);
}

static int ifs_redir(struct regs *r)
{
    u8 fn = (u8)r->eax;
    u32 s = sda(), fn1 = s + SDA_FN1, esdi = LIN(r->v86_es, r->edi);
    u32 argp = LIN(r->ss, r->esp) + 6;
    char full[128], full2[128];
    u32 h = 0;
    int k = 0;
    switch (fn) {
    case 0x01: case 0x03: case 0x05: case 0x0E: case 0x0F: case 0x11: case 0x13:
    case 0x16: case 0x17: case 0x1B: case 0x2E:
        if (!ifs_path(fn1))
            return 0;
        get_name(fn1, full, sizeof full);
        break;
    case 0x06: case 0x07: case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x21:
        if (!(h = sft_ifs(esdi)))
            return 0;
        break;
    case 0x0C: case 0xA3:
        if (!ifs_path(esdi))
            return 0;
        break;
    case 0x1C:
        if (!(peek8(V(esdi)) & 0x80) || peek16(V(esdi + 19)) != SDB_IFS)
            return 0;
        break;
    case 0x20:
        ifs_flush();
        return 0;
    default:
        return 0;
    }
    switch (fn) {
    case 0x01: k = ifs_dir(full, 1, 0); break;
    case 0x03: k = ifs_dir(full, 0, 0); break;
    case 0x05: k = ifs_dir(full, 2, 0); if (k == E_FNF) k = E_PNF; break;
    case 0x0E: k = ifs_setattr(full, peek16(V(argp)) & 0xFF); break;
    case 0x0F: {
        u32 at, sz, dt;
        if (!(k = ifs_getattr(full, 0, &at, &sz, &dt))) {
            SET16(r->eax, at);
            SET16(r->ebx, sz >> 16);
            SET16(r->edi, sz);
            SET16(r->ecx, dt);
            SET16(r->edx, dt >> 16);
        }
        break;
    }
    case 0x11:
        get_name(s + SDA_FN2, full2, sizeof full2);
        k = ifs_path(s + SDA_FN2) ? ifs_rename(full, full2, 0) : 0x11;
        break;
    case 0x13: k = ifs_delete(full, 0); break;
    case 0x16: case 0x17: case 0x2E: {
        u32 mode, action, taken = 0, attr = 0;
        if (fn == 0x16) {
            mode = peek16(V(argp)) & 0xFF;
            action = 0x01;
        } else if (fn == 0x17) {
            u16 a = peek16(V(argp));
            attr = (u8)a;
            mode = 2;
            action = (a & 0x100) ? 0x10 : 0x12;
        } else {
            mode = peek16(V(s + SDA_EXT_MODE));
            action = peek16(V(s + SDA_EXT_ACTION));
            attr = (u8)peek16(V(s + SDA_EXT_ATTR));
        }
        if (path_device(full))
            return 0;
        k = ifs_open(full, mode & 0x7F, action, attr, 0, &h, &taken);
        /* MSCDEX opens a CD's file for writing too, and writes fail (DOS
         * installers open their CD files read/write) */
        if (k == 5 && (mode & 3) && action == 0x01 && full[0] >= 'A' && full[0] <= 'Z' &&
            ios_drive_cd((u32)(full[0] - 'A')))
            k = ifs_open(full, mode & 0x7C, action, attr, 0, &h, &taken);
        if (!k) {
            ifs_sft_fill(esdi, h, full);
            if (fn == 0x2E)
                SET16(r->ecx, taken);
        }
        break;
    }
    case 0x1B: {
        struct ifs_found f;
        (void)f;
        k = ifs_dfirst(full, peek8(V(s + SDA_SATTR)), s + SDA_SDB, s + SDA_DIRENT);
        break;
    }
    case 0x1C: {
        struct ifs_found f;
        k = ifs_dnext(esdi, s + SDA_DIRENT, &f, 0);
        break;
    }
    case 0x06: {
        u16 n = peek16(V(esdi));
        if (n)
            poke16(V(esdi), --n);
        if (peek16(V(esdi + 5)) & 0x4000) {
            ifs_set_time(h, (u32)peek16(V(esdi + 0x0F)) << 16 | peek16(V(esdi + 0x0D)));
            poke16(V(esdi + 5), (u16)(peek16(V(esdi + 5)) & ~0x4000));
        }
        if (!n) {
            poke16(V(esdi + 9), 0);
            ifs_close(h);
        } else
            ifs_commit(h);
        break;
    }
    case 0x07: k = ifs_commit(h); break;
    case 0x08: case 0x09: {
        u32 pos = peek32(V(esdi + 0x15)), n = r->ecx & 0xFFFF, done = 0, sz = 0;
        u32 dta = LIN(peek16(V(s + SDA_DTA + 2)), peek16(V(s + SDA_DTA)));
        if (fn == 0x08)
            KIO_GATE(r, ifs_probe_rw(h, pos, n), return 1);
        k = ifs_rw(h, pos, (void *)V(dta), n, fn == 0x09, &done);
        if (!k) {
            poke32(V(esdi + 0x15), pos + done);
            SET16(r->ecx, done);
            if (fn == 0x09)
                poke16(V(esdi + 5), (u16)(peek16(V(esdi + 5)) & ~0x40));
        }
        ifs_size(h, &sz);
        poke32(V(esdi + 0x11), sz);
        break;
    }
    case 0x0A: case 0x0B: break;
    case 0x0C: case 0xA3: {
        u32 spc, bps, total, fr;
        if ((k = ifs_space(peek8(V(esdi)) - 'A', &spc, &bps, &total, &fr)) != 0)
            break;
        if (fn == 0x0C)
            space16(spc, bps, total, fr, r);
        else {
            u32 ts = total * spc, fs = fr * spc;
            SET16(r->eax, ts >> 16);
            SET16(r->ebx, ts);
            SET16(r->ecx, fs >> 16);
            SET16(r->edx, fs);
            SET16(r->esi, bps);
        }
        break;
    }
    case 0x21: {
        u32 sz = 0;
        ifs_size(h, &sz);
        s32 off = (s32)((r->ecx & 0xFFFF) << 16 | (r->edx & 0xFFFF));
        u32 np = sz + (u32)off;
        poke32(V(esdi + 0x15), np);
        poke32(V(esdi + 0x11), sz);
        SET16(r->eax, np);
        SET16(r->edx, np >> 16);
        break;
    }
    }
    /* A drive's error (13h to 1Fh: no disc, another disc, a bad one) is
     * what the program sees after INT 24h's "fail": no file for a search,
     * access denied for the rest (Windows 98 SE, CDSWAPD) */
    if (k >= 0x13 && k <= 0x1F)
        k = fn == 0x1B || fn == 0x1C ? 0x12 : 5;
    ret_cf(r, k);
    return 1;
}

/* MSCDEX's device calls (docs/cleanroom/isofs.md, "MSCDEX for DOS"):
 * a device driver header that stands for our drives (1501h gives its
 * address, IOCTL input 0 too), and the requests of 1510h answered here,
 * on the disc IFSMgr mounted. A program may also call the driver itself
 * (Mortal Kombat 3 does): the strategy entry keeps the request's address,
 * the interrupt entry hands it to INT 2Fh AX=1510h with CX=FFFFh, which
 * finds the drive from the request's subunit (mscdex). */
static uptr cd_hdr;                 /* 0: not made yet, 1: no room */

#define CD_HDR_SIZE 0x3B
#define CD_REQ 0x37                 /* where the strategy entry keeps ES:BX */

static u32 cd_header(void)
{
    if (!cd_hdr) {
        uptr a = vmm_global_v86(CD_HDR_SIZE);  /* paragraph aligned: entries are offsets from its segment */
        if (a) {
            static const u8 h[CD_HDR_SIZE] = {
                0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0xC8, 0x14, 0, 0x1F, 0,
                'W', '9', '8', 'R', 'W', 'C', 'D', ' ', 0, 0,
                0x2E, 0x89, 0x1E, CD_REQ, 0,        /* 14: mov cs:[req], bx */
                0x2E, 0x8C, 0x06, CD_REQ + 2, 0,    /*     mov cs:[req+2], es */
                0xCB,                               /*     retf */
                0x9C, 0x50, 0x53, 0x51, 0x06,       /* 1F: pushf, push ax bx cx es */
                0x2E, 0xC4, 0x1E, CD_REQ, 0,        /*     les bx, cs:[req] */
                0xB8, 0x10, 0x15,                   /*     mov ax, 1510h */
                0xB9, 0xFF, 0xFF,                   /*     mov cx, FFFFh: by subunit */
                0xCD, 0x2F,                         /*     int 2Fh */
                0x07, 0x59, 0x5B, 0x58, 0x9D,       /*     pop es cx bx ax, popf */
                0xCB,                               /*     retf */
                0, 0, 0, 0,                         /* 37: the request */
            };
            for (u32 i = 0; i < CD_HDR_SIZE; i++)
                poke8(a + i, h[i]);
        }
        cd_hdr = a ? a : 1;
    }
    return cd_hdr == 1 ? 0 : (u32)(cd_hdr >> 4) << 16;
}

/* Global V86 data can only be had while the system initialises: the
 * header is made then, whether a program asks for it later or not. */
void kfs_v86_reserve(void) { cd_header(); }

/* a Red Book address (frame, second, minute, 0) of block lba */
static u32 msf(u32 lba)
{
    lba += 150;
    return (lba / 4500) << 16 | (lba / 75 % 60) << 8 | lba % 75;
}

/* The disc's table of contents from the drive (READ TOC), for the audio
 * disc and track IOCTLs: games look at the tracks of their disc (Mortal
 * Kombat 3 checks all 47 before it starts). 0 if the drive cannot say
 * (not the kernel's driver, an error): then one data track is answered. */
static u8 toc[4 + 100 * 8];

static u32 cd_toc(u32 d)
{
    int i = ios_drive_atapi(d);
    if (i < 0 || atapi_toc((u32)i, toc, sizeof toc))
        return 0;
    u32 n = ((u32)toc[0] << 8 | toc[1]) + 2;
    if (n < 12 || toc[2] < 1 || toc[3] < toc[2] || toc[3] > 99)
        return 0;
    n = (n - 4) / 8;
    return n > 100 ? 100 : n;
}

/* entry k of the TOC as MSCDEX gives an address: frame, second, minute, 0 */
static u32 toc_msf(u32 k)
{
    const u8 *e = &toc[4 + k * 8];
    return (u32)e[5] << 16 | (u32)e[6] << 8 | e[7];
}

/* CD audio through the drive (MMC PLAY AUDIO MSF, PAUSE/RESUME, STOP,
 * READ SUB-CHANNEL): the drive plays to its analogue output, as under
 * MSCDEX. One play at a time for all VMs, as there is one drive head. */
static struct {
    u8 playing, paused;
    u32 start, end;                 /* blocks (LBA) of the last play: [start, end) */
} cda;

static u32 lba_of(u32 rb)           /* Red Book frame, second, minute -> block */
{
    u32 f = ((rb >> 16 & 0xFF) * 60 + (rb >> 8 & 0xFF)) * 75 + (rb & 0xFF);
    return f >= 150 ? f - 150 : 0;
}

static u32 cd_cmd(u32 d, const u8 *cdb, void *buf, u32 len)
{
    int i = ios_drive_atapi(d);
    return i < 0 ? 0x20000 : atapi_audio((u32)i, cdb, buf, len);
}

/* READ SUB-CHANNEL, current position (MSF): the drive's audio status
 * (11h playing, 12h paused, 13h done, 14h error, 15h none) */
static u8 subq[16];
static int cd_subq(u32 d)
{
    u8 c[12] = { 0x42, 0x02, 0x40, 0x01, 0, 0, 0, 0, sizeof subq };
    memset(subq, 0, sizeof subq);
    if (cd_cmd(d, c, subq, sizeof subq))
        return -1;
    if (cda.playing && subq[1] != 0x11 && subq[1] != 0x12)
        cda.playing = cda.paused = 0;          /* the play has ended */
    return subq[1];
}

static u8 to_bcd(u32 v) { return (u8)(v / 10 << 4 | v % 10); }

/* a request header at hb for CD-ROM drive d: its status word */
static u16 cd_request(u32 d, u32 hb);
static u16 cd_request_busy(u32 d, u32 hb)
{
    u16 st = cd_request(d, hb);
    if (cda.playing && !cda.paused && cd_subq(d) == 0x11)
        st |= 0x0200;               /* busy: audio is playing */
    return st;
}

static u16 cd_request(u32 d, u32 hb)
{
    u8 cmd = peek8(V(hb + 2));
    u32 xa = LIN(peek16(V(hb + 0x10)), peek16(V(hb + 0x0E)));
    u32 blocks = isofs_blocks(d);
    int disc = ifs_disc(d) || blocks;
    switch (cmd) {
    case 3: {                       /* IOCTL input: the control block's first byte says what */
        u8 code = peek8(V(xa));
        if (!disc && (code == 8 || code == 10 || code == 11 || code == 15))
            return 0x8100 | 0x0C;       /* no disc: general failure */
        switch (code) {
        case 0:                     /* the device header's address */
            poke32(V(xa + 1), cd_header());
            break;
        case 1:                     /* where the head is */
            poke32(V(xa + 2), 0);
            break;
        case 4:                     /* audio channels: 0-3 at full volume */
            for (u32 i = 0; i < 4; i++) {
                poke8(V(xa + 1 + i * 2), (u8)i);
                poke8(V(xa + 2 + i * 2), 0xFF);
            }
            break;
        case 5:                     /* the drive's own bytes: none */
            poke8(V(xa + 1), 0);
            break;
        case 6:                     /* what the drive can do, as Windows 98 has it: door
                                     * locked, cooked reads, data and audio, prefetching,
                                     * channel control, HSG and Red Book; with no disc
                                     * also bits 0-2, 10 and 11; bit 14: playing */
            poke32(V(xa + 1), !disc ? 0x0F97u : 0x0390u | (cda.playing && !cda.paused && cd_subq(d) == 0x11 ? 0x4000u : 0));
            break;
        case 7:                     /* sector size: cooked 2048, raw 2352 */
            poke16(V(xa + 2), peek8(V(xa + 1)) ? 2352 : 2048);
            break;
        case 8: {                   /* the volume's size: where the lead-out starts, from 00:00:00 */
            u32 n = cd_toc(d), end = blocks + 150;
            for (u32 k = 0; k < n; k++)
                if (toc[4 + k * 8 + 2] == 0xAA)
                    end = lba_of(toc_msf(k)) + 150;
            poke32(V(xa + 1), end);
            break;
        }
        case 9:                     /* media changed: FFh yes, told once; 1 no */
            poke8(V(xa + 1), ifs_disc_new(d) ? 0xFF : 1);
            break;
        case 10: {                  /* audio disc: first and last track, the lead-out */
            u32 n = cd_toc(d);
            for (u32 k = 0; k < n; k++)
                if (toc[4 + k * 8 + 2] == 0xAA) {
                    poke8(V(xa + 1), toc[2]);
                    poke8(V(xa + 2), toc[3]);
                    poke32(V(xa + 3), toc_msf(k));
                    goto toc_done;
                }
            poke8(V(xa + 1), 1);    /* the drive did not say: track 1 (data) */
            poke8(V(xa + 2), 1);
            poke32(V(xa + 3), msf(blocks));
        toc_done:
            break;
        }
        case 11: {                  /* a track: its start and control/ADR (41h data) */
            u32 t = peek8(V(xa + 1)), n = cd_toc(d);
            for (u32 k = 0; k < n; k++)
                if (toc[4 + k * 8 + 2] == t && t != 0xAA) {
                    u8 ca = toc[4 + k * 8 + 1];     /* ADR high nibble, control low */
                    poke32(V(xa + 2), toc_msf(k));
                    poke8(V(xa + 6), (u8)(ca << 4 | ca >> 4));
                    goto track_done;
                }
            if (n || t != 1)
                return 0x8100 | 0x02;       /* no such track */
            poke32(V(xa + 2), msf(0));
            poke8(V(xa + 6), 0x41);
        track_done:
            break;
        }
        case 12:                    /* Q channel: control/ADR, track and index (BCD),
                                     * the time in the track and on the disc */
            for (u32 i = 1; i < 11; i++)
                poke8(V(xa + i), 0);
            if (cd_subq(d) < 0) {
                poke8(V(xa + 1), 0x41);
                poke8(V(xa + 2), 1);
                poke8(V(xa + 3), 1);
                break;
            }
            poke8(V(xa + 1), (u8)(subq[5] << 4 | subq[5] >> 4));
            poke8(V(xa + 2), to_bcd(subq[6]));
            poke8(V(xa + 3), to_bcd(subq[7]));
            poke8(V(xa + 4), subq[13]);     /* relative: minute, second, frame */
            poke8(V(xa + 5), subq[14]);
            poke8(V(xa + 6), subq[15]);
            poke8(V(xa + 8), subq[9]);      /* absolute */
            poke8(V(xa + 9), subq[10]);
            poke8(V(xa + 10), subq[11]);
            break;
        case 15:                    /* audio status: 0 playing, 1 paused, 2 stopped; where
                                     * the last play or resume starts and its last block */
            cd_subq(d);
            poke16(V(xa + 1), !cda.playing ? 2 : cda.paused ? 1 : 0);
            poke32(V(xa + 3), msf(cda.start));
            poke32(V(xa + 7), msf(cda.end ? cda.end - 1 : 0));
            break;
        default:
            return 0x8100 | 0x03;   /* unknown command */
        }
        return 0x0100;
    }
    case 12: {                      /* IOCTL output: eject, (un)lock, close the tray; others (reset, ...): done */
        u8 code = peek8(V(xa));
        u8 door[12] = { 0x1B, 0, 0, 0, code ? 3 : 2 }, lock[12] = { 0x1E, 0, 0, 0, 0 };
        if (code == 1)
            lock[4] = peek8(V(xa + 1)) & 1;
        if (code == 0 || code == 1)
            cd_cmd(d, lock, NULL, 0);
        if (code == 0 || code == 5)
            cda.playing = cda.paused = 0;
        if (code == 0 || code == 5) {
            u32 e = cd_cmd(d, door, NULL, 0);
            ifs_door(d);
            if (e)
                return 0x8100 | 0x0C;
        }
        return 0x0100;
    }
    case 13: case 14:               /* open, close */
    case 131:                       /* seek */
        return 0x0100;
    case 132: {                     /* play audio from a block, so many blocks */
        u32 at = peek32(V(hb + 0x0E)), n = peek32(V(hb + 0x12));
        if (peek8(V(hb + 0x0D)) == 1)
            at = lba_of(at);
        if (!n)
            return 0x0100;
        u32 a = msf(at), b = msf(at + n - 1);   /* SE's drives get the last block to play */
        u8 c[12] = { 0x47, 0, 0, (u8)(a >> 16), (u8)(a >> 8), (u8)a, (u8)(b >> 16), (u8)(b >> 8), (u8)b };
        if (cd_cmd(d, c, NULL, 0))
            return 0x8100 | 0x0C;   /* general failure: no audio there, or no drive */
        cda.playing = 1;
        cda.paused = 0;
        cda.start = at;
        cda.end = at + n;
        return 0x0300;              /* done, busy: playing */
    }
    case 133: {                     /* stop audio: a play pauses, a paused one is reset */
        if (cda.playing && !cda.paused && cd_subq(d) == 0x11) {
            u8 c[12] = { 0x4B, 0, 0, 0, 0, 0, 0, 0, 0 };
            cda.start = lba_of((u32)subq[9] << 16 | (u32)subq[10] << 8 | subq[11]);
            cd_cmd(d, c, NULL, 0);
            cda.paused = 1;         /* the resume starts here */
            return 0x0100;
        }
        u8 c[12] = { 0x4E };
        if (cda.playing)
            cd_cmd(d, c, NULL, 0);
        cda.playing = cda.paused = 0;
        return 0x0100;
    }
    case 136: {                     /* resume a paused play */
        if (!cda.playing || !cda.paused)
            return 0x8100 | 0x02;
        u8 c[12] = { 0x4B, 0, 0, 0, 0, 0, 0, 0, 1 };
        if (cd_cmd(d, c, NULL, 0))
            return 0x8100 | 0x0C;
        cda.paused = 0;
        return 0x0300;
    }
    case 128: case 130: {           /* read long (130: prefetch) */
        u32 n = peek16(V(hb + 0x12)), at = peek32(V(hb + 0x14));
        if (peek8(V(hb + 0x0D)) == 1)        /* Red Book: minute, second, frame */
            at = ((at >> 16 & 0xFF) * 60 + (at >> 8 & 0xFF)) * 75 + (at & 0xFF) - 150;
        if (peek8(V(hb + 0x18)))
            return 0x8100 | 0x03;   /* raw reads: no */
        if (cmd == 130 || !n)
            return 0x0100;
        if (!blocks)
            return 0x8100 | 0x02;   /* not ready */
        return isofs_read(d, at, n, V(xa)) ? (0x8100 | 0x08) : 0x0100;  /* sector not found */
    }
    }
    return 0x8100 | 0x03;
}

/* MSCDEX's INT 2Fh calls for the CD-ROM drives IOS knows, as Windows 98
 * answers them in its virtual machines (docs/cleanroom/isofs.md): the
 * install check (1500h), the drive device list (1501h), the volume
 * descriptors (1505h), absolute reads (1508h), "is it a CD-ROM drive"
 * (150Bh), the version (150Ch), the drive letters (150Dh) and device
 * requests (1510h). Others go on to DOS. */
static int mscdex(struct regs *r)
{
    u32 n = 0, first = 0, fn = r->eax & 0xFF;
    for (u32 d = 0; d < 26; d++)
        if (ios_drive_cd(d) && ifs_drive_mask() >> d & 1) {
            if (!n++)
                first = d;
        }
    if (!n)
        return 0;
    switch (fn) {
    case 0x00:
        r->ebx = (r->ebx & ~0xFFFFu) | n;
        r->ecx = (r->ecx & ~0xFFFFu) | first;
        return 1;
    case 0x0B: {
        u32 d = r->ecx & 0xFFFF;
        r->eax = (r->eax & ~0xFFFFu) | (d < 26 && ios_drive_cd(d) && (ifs_drive_mask() >> d & 1) ? 0x5AD8 : 0);
        r->ebx = (r->ebx & ~0xFFFFu) | 0xADAD;
        return 1;
    }
    case 0x0C:
        r->ebx = (r->ebx & ~0xFFFFu) | 0x0215;      /* 2.21 */
        return 1;
    case 0x0D: {
        u32 at = LIN(r->v86_es, r->ebx);
        for (u32 d = 0; d < 26; d++)
            if (ios_drive_cd(d) && ifs_drive_mask() >> d & 1)
                poke8(V(at++), (u8)d);
        return 1;
    }
    case 0x01: {                    /* subunit and device header of each drive */
        u32 at = LIN(r->v86_es, r->ebx), h = cd_header(), i = 0;
        for (u32 d = 0; d < 26; d++)
            if (ios_drive_cd(d) && ifs_drive_mask() >> d & 1) {
                poke8(V(at), (u8)i++);
                poke32(V(at + 1), h);
                at += 5;
            }
        return 1;
    }
    }
    /* calls for one drive (CX): error 15 if it is not one of ours. The
     * driver's own interrupt entry (cd_header) passes FFFFh: the drive
     * is the request's subunit, counted as in 1501h. */
    u32 d = r->ecx & 0xFFFF;
    if (fn == 0x10 && d == 0xFFFF) {
        u32 sub = peek8(V(LIN(r->v86_es, r->ebx) + 1)), i = 0;
        for (u32 k = 0; k < 26; k++)
            if (ios_drive_cd(k) && ifs_drive_mask() >> k & 1 && i++ == sub) {
                d = k;
                break;
            }
        if (d == 0xFFFF) {
            poke16(V(LIN(r->v86_es, r->ebx) + 3), 0x8100 | 0x01);  /* unknown unit */
            return 1;
        }
    }
    int ours = d < 26 && ios_drive_cd(d) && (ifs_drive_mask() >> d & 1);
    switch (fn) {
    case 0x05: case 0x08: case 0x10:
        break;
    default:
        return 0;
    }
    if (!ours) {
        if (fn == 0x10)
            return 0;
        SET16(r->eax, 15);
        r->eflags |= EFL_CF;
        return 1;
    }
    r->eflags &= ~EFL_CF;
    switch (fn) {
    case 0x05: {                    /* volume descriptor DX into ES:BX: AX 1, or FFh at the end */
        u32 i = r->edx & 0xFFFF;
        if (isofs_read(d, 16 + i, 1, V(LIN(r->v86_es, r->ebx)))) {
            SET16(r->eax, 21);      /* not ready */
            r->eflags |= EFL_CF;
            return 1;
        }
        u8 t = peek8(V(LIN(r->v86_es, r->ebx)));
        SET16(r->eax, t == 0xFF ? 0xFF : t == 1 ? 1 : 0);
        return 1;
    }
    case 0x08: {                    /* DX sectors from SI:DI into ES:BX */
        u32 at = (r->esi & 0xFFFF) << 16 | (r->edi & 0xFFFF);
        KIO_GATE(r, isofs_probe_blocks(d, at, r->edx & 0xFFFF), return 2);
        if (isofs_read(d, at, r->edx & 0xFFFF, V(LIN(r->v86_es, r->ebx)))) {
            SET16(r->eax, 21);
            r->eflags |= EFL_CF;
        }
        return 1;
    }
    case 0x10: {                    /* a device request at ES:BX */
        u32 hb = LIN(r->v86_es, r->ebx);
        if (peek8(V(hb + 2)) == 128 && !peek8(V(hb + 0x18))) {     /* read long (cd_request) */
            u32 n = peek16(V(hb + 0x12)), at = peek32(V(hb + 0x14));
            if (peek8(V(hb + 0x0D)) == 1)
                at = ((at >> 16 & 0xFF) * 60 + (at >> 8 & 0xFF)) * 75 + (at & 0xFF) - 150;
            KIO_GATE(r, isofs_probe_blocks(d, at, n), return 2);
        }
        poke16(V(hb + 3), cd_request_busy(d, hb));
        return 1;
    }
    }
    return 0;
}

static int kfs_int2f_(struct regs *r);

/* INT 2Fh from V86 (the redirector, MSCDEX): a call that waits for the
 * disk gives the VM up and is made again (kio.c); the hook's stub is
 * where it traps, so the VM simply runs it again */
int kfs_int2f(struct regs *r)
{
    if (!(r->eflags & EFL_VM) || kio_ctx.kind)
        return kfs_int2f_(r);
    kio_ctx.kind = KIO_VMK;
    kio_ctx.rewind = 0;
    kio_ctx.eax = r->eax;
    int k = kfs_int2f_(r);
    kio_ctx.kind = KIO_NONE;
    return k;
}

static int kfs_int2f_(struct regs *r)
{
    if (((r->eax >> 8) & 0xFF) == 0x15 && (r->eflags & EFL_VM)) {
        int m = mscdex(r);
        if (!m)
            return 0;
        if (m == 2)
            return 1;               /* given up for a read (kio.c): another VM runs */
        u32 st = LIN(r->ss, r->esp);    /* the carry flag of the answer */
        poke16(V(st + 4), (u16)((peek16(V(st + 4)) & ~1u) | (r->eflags & EFL_CF)));
        v86_iret(r);                /* answered: back to the caller of INT 2Fh */
        return 1;
    }
    if (((r->eax >> 8) & 0xFF) != 0x11 || !boot.sda_seg)
        return 0;
    if (ifs_redir(r))
        return 1;
    if (!kfs_on)
        return 0;
    u8 fn = (u8)r->eax;
    u32 s = sda(), fn1 = s + SDA_FN1, esdi = LIN(r->v86_es, r->edi);
    u32 argp = LIN(r->ss, r->esp) + 6;          /* the word DOS pushed before the INT */
    char full[128], full2[128];
    struct fnode *f;
    int k = 0;
    switch (fn) {
    case 0x01: case 0x03: case 0x05: case 0x0E: case 0x0F: case 0x11: case 0x13:
    case 0x16: case 0x17: case 0x1B: case 0x2E:
        if (!ours_path(fn1))
            return 0;
        get_name(fn1, full, sizeof full);
        break;
    case 0x06: case 0x07: case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x21:
        if (!(f = sft_node(esdi)))
            return 0;
        break;
    case 0x0C: case 0xA3:
        if (!ours_path(esdi))
            return 0;
        break;
    case 0x1C:
        if (!(peek8(V(esdi)) & 0x80) || !kfs_vol(peek8(V(esdi)) & 0x1F) || peek16(V(esdi + 19)) != SDB_MAGIC)
            return 0;
        break;
    case 0x20:                      /* DOS writes out its buffers (INT 21h AH=0Dh): so do we */
        flush_all();
        return 0;
    default:
        return 0;
    }
    switch (fn) {                   /* the calls that read: probed first (kio.c) */
    case 0x05: case 0x0F: case 0x16: case 0x17: case 0x2E:
        KIO_GATE(r, probe_path(full, 0, 0), return 1);
        break;
    case 0x1B:
        KIO_GATE(r, probe_path(full, 1, peek8(V(s + SDA_SATTR))), return 1);
        break;
    case 0x1C:
        KIO_GATE(r, probe_dnext(esdi), return 1);
        break;
    case 0x08: {
        u32 dta = LIN(peek16(V(s + SDA_DTA + 2)), peek16(V(s + SDA_DTA)));
        if (!vvga_planar((uptr)dta, r->ecx & 0xFFFF))
            KIO_GATE(r, probe_read(f, peek32(V(esdi + 0x15)), r->ecx & 0xFFFF), return 1);
        break;
    }
    }
    switch (fn) {
    case 0x01:                      /* remove directory */
        k = op_mkdir(full, 0, NULL);
        break;
    case 0x03:                      /* make directory */
        k = op_mkdir(full, 1, NULL);
        break;
    case 0x05:                      /* change directory: does it exist? */
        k = op_isdir(full);
        break;
    case 0x0E:                      /* set attributes (the word on the stack) */
        k = op_setattr(full, (u8)peek16(V(argp)));
        break;
    case 0x0F: {                    /* get attributes */
        struct dirent e;
        if (!(k = op_getattr(full, &e))) {
            SET16(r->eax, e.attr);
            SET16(r->ebx, e.size >> 16);
            SET16(r->edi, e.size);
            SET16(r->ecx, e.time);
            SET16(r->edx, e.date);
        }
        break;
    }
    case 0x11:                      /* rename FN1 to FN2 */
        get_name(s + SDA_FN2, full2, sizeof full2);
        k = ours_path(s + SDA_FN2) ? op_rename(full, full2, NULL, 0) : 0x11;
        break;
    case 0x13:
        k = op_delete(full);
        break;
    case 0x16: case 0x17: case 0x2E: {     /* open, create, extended open */
        u32 mode, action, taken = 0;
        u8 attr = 0;
        if (fn == 0x16) {
            mode = peek16(V(argp)) & 0xFF;
            action = 0x01;
        } else if (fn == 0x17) {
            u16 a = peek16(V(argp));
            attr = (u8)a;
            mode = 2;
            action = (a & 0x100) ? 0x10 : 0x12;    /* 100h: create new only */
        } else {
            mode = peek16(V(s + SDA_EXT_MODE));
            action = peek16(V(s + SDA_EXT_ACTION));
            attr = (u8)peek16(V(s + SDA_EXT_ATTR));
        }
        if (path_device(full))
            return 0;               /* a device name: DOS's own */
        k = op_open(full, mode | OPEN_SHARED, action, attr, NULL, &f, &taken);
        if (!k) {
            share_count(f, mode, 1);
            u8 name[11];
            last_name(full, name);
            sft_fill(esdi, f, name, mode & 0xFF);
            if (fn == 0x2E)
                SET16(r->ecx, taken);
        }
        break;
    }
    case 0x1B: {                    /* find first: SDB and entry in the SDA */
        k = find_first(full, peek8(V(s + SDA_SATTR)), s + SDA_SDB, s + SDA_DIRENT);
        break;
    }
    case 0x1C:                      /* find next: ES:DI is the SDB */
        k = find_next(esdi, s + SDA_DIRENT);
        break;
    case 0x06: {                    /* close */
        u16 n = peek16(V(esdi));
        if (n)
            poke16(V(esdi), --n);
        if (peek16(V(esdi + 5)) & 0x4000) {     /* time set by INT 21h AX=5701h */
            f->date = peek16(V(esdi + 0x0F));
            f->time = peek16(V(esdi + 0x0D));
            node_hold(f);           /* if it cannot be, node_sync below reads it once more */
            f->flags |= F_DIRTY | F_STAMP; nodes_dirty = 1;
            poke16(V(esdi + 5), (u16)(peek16(V(esdi + 5)) & ~0x4000));
        }
        if (!n) {
            poke16(V(esdi + 9), 0);
            share_count(f, peek16(V(esdi + 0x19)), -1);
            node_put(f);
        } else
            node_sync(f);
        break;
    }
    case 0x07:                      /* commit */
        if ((flush_all() & 1u << vols[f->vol].dev) || vols[f->vol].dead)
            k = E_GEN;
        break;
    case 0x08: case 0x09: {         /* read, write CX bytes at the DTA */
        u32 pos = peek32(V(esdi + 0x15)), n = r->ecx & 0xFFFF, done = 0;
        u32 dta = LIN(peek16(V(s + SDA_DTA + 2)), peek16(V(s + SDA_DTA)));
        u8 *buf = (u8 *)V(dta);
        if (fn == 0x08 && vvga_planar((uptr)dta, n)) {
            u8 tmp[512];            /* into planar video memory (Dangerous Dave 2's levels) */
            for (k = 0; !k && done < n;) {
                u32 m = n - done > sizeof tmp ? sizeof tmp : n - done, got = 0;
                k = node_read(f, pos + done, tmp, m, &got);
                vvga_kwrite((uptr)dta + done, tmp, got);
                done += got;
                if (got < m)
                    break;
            }
        } else if (fn == 0x08)
            k = node_read(f, pos, buf, n, &done);
        else if (n) {
            k = node_write(f, pos, buf, n, &done);
            write_paced(done);
        } else
            k = node_truncate(f, pos);
        if (!k) {
            poke32(V(esdi + 0x15), pos + done);
            SET16(r->ecx, done);
            if (fn == 0x09)
                poke16(V(esdi + 5), (u16)(peek16(V(esdi + 5)) & ~0x40));
        }
        poke32(V(esdi + 0x11), f->size);
        break;
    }
    case 0x0A: case 0x0B:           /* lock, unlock: nothing to share with (as without SHARE) */
        break;
    case 0x0C: {                    /* free space (16-bit counts) */
        struct vol *v = kfs_vol(peek8(V(esdi)) - 'A');
        u32 spc, total, fr;
        if (v->none) {
            k = kfs_none_err(v);
            break;
        }
        op_space(v, &spc, &total, &fr);
        while (total > 0xFFF6 && spc < 0x80) {
            spc *= 2, total /= 2, fr /= 2;
        }
        if (total > 0xFFF6) total = 0xFFF6;
        if (fr > total) fr = total;
        SET16(r->eax, spc);
        SET16(r->ebx, total);
        SET16(r->ecx, 512);
        SET16(r->edx, fr);
        break;
    }
    case 0xA3: {                    /* free space in sectors (FreeDOS's extension) */
        struct vol *v = kfs_vol(peek8(V(esdi)) - 'A');
        u32 spc, total, fr;
        if (v->none) {
            k = kfs_none_err(v);
            break;
        }
        op_space(v, &spc, &total, &fr);
        u32 ts = total * spc, fs = fr * spc;
        SET16(r->eax, ts >> 16);
        SET16(r->ebx, ts);
        SET16(r->ecx, fs >> 16);
        SET16(r->edx, fs);
        SET16(r->esi, 512);
        break;
    }
    case 0x21: {                    /* seek from the end: CX:DX */
        s32 off = (s32)((r->ecx & 0xFFFF) << 16 | (r->edx & 0xFFFF));
        u32 np = f->size + (u32)off;
        poke32(V(esdi + 0x15), np);
        poke32(V(esdi + 0x11), f->size);
        SET16(r->eax, np);
        SET16(r->edx, np >> 16);
        break;
    }
    }
    ret_cf(r, k);
    return 1;
}

/* -------------------------------------- INT 21h from V86: drive queries */

/* Queries DOS answers differently for a redirected drive, for ours: IOCTL
 * 4408h (removable?), 4409h (remote?), 440Dh/0866h and 6900h (serial
 * number), 32h (drive parameters). r is the trapped INT 21h; 1 if done. */
/* ------------------------------------------------- volume locks: DOS takes over */

/* A DOS program that needs a volume to itself (a disk checker, a
 * defragmenter) locks it, as under Windows 98: INT 21h AX=440Dh, CX=084Ah
 * (logical volume, BL drive) or 084Bh (physical disk, BL = 80h + unit),
 * 48xxh the same; 086Ah/086Bh unlock. The first lock is refused while a
 * file of the volume is open. Otherwise everything is written out and
 * the drive goes back to DOS: its CDS stops naming us, its DPB is marked
 * for a fresh look (DOS then reads the boot sector and forgets its
 * buffers of the drive), and sector writes to it pass. DOS reaches the
 * disk through INT 13h, which this cache serves, so the two stay one copy.
 * At the last unlock the kernel takes the volume back once no VM is inside
 * DOS and DOS has no file of the drive open: DOS's changed buffers of the
 * drive go into the cache, all its buffers of the drive are dropped, and
 * the volume is mounted again from its boot sector. */
static u32 remounts;                /* volumes waiting for DOS to let go */

/* DOS's memory, the HMA included whatever the A20 state is */
static u8 *dbyte(u32 lin)
{
    u8 *p = lin >= 0x100000 ? xms_hma_ptr(lin) : NULL;
    return p ? p : (u8 *)V(lin & 0xFFFFF);
}

static u32 dget(u32 lin, u32 n)
{
    u32 x = 0;
    for (u32 i = 0; i < n; i++)
        x |= (u32)*dbyte(lin + i) << (8 * i);
    return x;
}

static void dput8(u32 lin, u8 x) { *dbyte(lin) = x; }

static u32 lol(void) { return LIN(boot.lol_seg, boot.lol_off); }

/* The first drive parameter block of DOS's chain (the list of lists begins
 * with its address), linear; 0 without DOS */
u32 kfs_dos_dpb(void)
{
    if (!boot.lol_seg)
        return 0;
    u32 p = peek32(V(lol()));
    return LIN(p >> 16, p);
}

static void cds_flag(u32 d, int ours)
{
    if (cds_lin && d < ncds)
        vm_inst_mod16(cds_lin + d * 0x58 + 0x43, ours ? 0 : 0x8000, ours ? 0x8000 : 0);
}

/* DOS has a file of drive d open (a local SFT entry in use) */
static int dos_files_open(u32 d)
{
    u32 l = lol(), t = LIN(dget(l + 6, 2), dget(l + 4, 2)), guard = 64;
    while (guard-- && (t & 0xFFFF) != 0xFFFF && t) {
        u32 n = dget(t + 4, 2);
        for (u32 i = 0; i < n && i < 255; i++) {
            u32 e = t + 6 + i * 0x3B, cnt = dget(e, 2), fl = dget(e + 5, 2);
            if (cnt && !(fl & 0x8080) && (fl & 0x3F) == d)
                return 1;
        }
        u32 off = dget(t, 2), seg = dget(t + 2, 2);
        if (off == 0xFFFF)
            break;
        t = LIN(seg, off);
    }
    return 0;
}

/* DOS's buffers of drive d (the chain at 47h of the list of lists, near
 * links in one segment): changed ones into the cache, then all dropped */
static void dos_buffers_out(struct vol *v, u32 d)
{
    static u8 sec[512];
    u32 l = lol(), seg = dget(l + 0x49, 2), first = dget(l + 0x47, 2), off = first, guard = 1024;
    if (!seg && !off)
        return;
    do {
        u32 b = LIN(seg, off);
        if (dget(b + 4, 1) == d) {
            u32 fl = dget(b + 5, 1);
            if ((fl & 0x60) == 0x60) {
                u32 blk = dget(b + 6, 4), copies = 1, step = 0;
                if (fl & 0x02) {
                    copies = dget(b + 10, 1);
                    step = dget(b + 11, 2);
                    if (!step)
                        step = v->fatsz;
                    if (!copies || copies > 2)
                        copies = 1;
                }
                for (u32 i = 0; i < 512; i++)
                    sec[i] = *dbyte(b + 20 + i);
                for (u32 c = 0; c < copies; c++)
                    if (blk + c * step < v->sectors)
                        bc_write(v->dev, v->start + blk + c * step, 1, sec);
            }
            dput8(b + 5, 0);
        }
        off = dget(b, 2);
    } while (off != first && --guard);
}

static void try_remount(void)
{
    if (vm_any_in_dos())
        return;
    for (u32 i = 0; i < nvols; i++) {
        struct vol *v = &vols[i];
        if (!v->remount || dos_files_open(v->drive))
            continue;
        dos_buffers_out(v, v->drive);
        bc_flush(-1);
        kio_drop_all();
        struct vol keep = *v;
        if (fat_mount(keep.dev, keep.start, keep.sectors, v)) {
            *v = keep;              /* not a FAT volume now: DOS keeps it */
            v->remount = 0;
            remounts--;
            kprintf("kfs: %c: changed under DOS, left with DOS\n", 'A' + keep.drive);
            continue;
        }
        v->drive = keep.drive;
        cds_flag(v->drive, 1);
        remounts--;
    }
}

static void vol_lock(struct vol *v)
{
    if (v->locked) {
        if (v->locked < 255)
            v->locked++;
        return;
    }
    if (v->remount) {               /* not taken back yet: DOS has it as it was */
        v->remount = 0;
        remounts--;
        v->locked = 1;
        return;
    }
    flush_all();
    kio_drop_all();                 /* DOS writes the disk past the kernel now */
    v->locked = 1;
    cds_flag(v->drive, 0);
    if (cds_lin && v->drive < ncds) {
        u32 c = cds_lin + v->drive * 0x58;
        u32 dpb = LIN(peek16(V(c + 0x47)), peek16(V(c + 0x45)));
        if (dpb)
            dput8(dpb + 0x18, 0xFF);    /* the media changed: build the DPB again */
    }
}

static void vol_unlock(struct vol *v)
{
    if (!v->locked || --v->locked)
        return;
    v->remount = 1;
    remounts++;
    try_remount();
}

static int vol_busy(const struct vol *v)
{
    if (v->locked || v->remount)
        return 0;
    for (u32 i = 0; i < MAX_NODES; i++)
        if (nodes[i].used && nodes[i].vol == (u32)(v - vols) && !(nodes[i].flags & F_SWAP) &&
            nodes[i].refs > ((nodes[i].flags & F_MAPPED) ? 1 : 0))
            return 1;               /* open: only pages of running programs (fmap.c) do not count */
    return 0;
}

/* 440Dh CX=084A/084B/086A/086B (and 48xxh) for our volumes; 0 if not ours */
static int lock_call(struct regs *r)
{
    u32 cx = r->ecx & 0xBFFF, bl = r->ebx & 0xFF;
    if (cx != 0x084A && cx != 0x084B && cx != 0x086A && cx != 0x086B)
        return 0;
    int lock = (cx & 0xF0) == 0x40, phys = cx & 1, n = 0, busy = 0;
    u32 drive = bl ? bl - 1 : peek8(V(sda() + 0x16));
    struct vol *hit[FAT_MAX_VOL];
    u32 devs = 0;                   /* the disks the kernel would hand over */
    for (u32 i = 0; i < nvols; i++) {
        struct vol *v = &vols[i];
        if (v->drive == 0xFF || !drv_vol[v->drive])
            continue;
        if (phys ? disk_bios(v->dev) != bl : v->drive != drive)
            continue;
        busy |= vol_busy(v);
        if (!v->locked && !v->remount)
            devs |= 1u << v->dev;
        hit[n++] = v;
    }
    if (!n)
        return 0;
    r->eip = (u16)(r->eip + 2);
    /* What cannot be written now must not go out later, over what DOS
     * writes past the kernel: no lock then. */
    if (lock && !busy && (flush_all() & devs))
        busy = 1;
    if (lock && busy) {             /* all or nothing */
        r->eflags |= EFL_CF;
        SET16(r->eax, E_ACC);
        return 1;
    }
    for (int i = 0; i < n; i++) {
        if (lock)
            vol_lock(hit[i]);
        else
            vol_unlock(hit[i]);
    }
    r->eflags &= ~EFL_CF;
    SET16(r->eax, 0);
    return 1;
}

/* INT 21h AX=7303h, the free space of FAT32's DOS interface, in real
 * clusters. DOS takes a redirected drive's space in sectors (INT 2Fh
 * AX=11A3h) and would call each sector a cluster. */
static int space32(struct regs *r)
{
    u32 s = LIN(r->v86_ds, r->edx), out = LIN(r->v86_es, r->edi), size = r->ecx & 0xFFFF;
    u32 d = peek8(V(sda() + 0x16)), spc, bps = 512, total, fr;
    if (peek8(V(s)) && peek8(V(s + 1)) == ':')
        d = (peek8(V(s)) | 0x20u) - 'a';
    struct vol *v = d < 26 ? kfs_vol(d) : NULL;
    if (v && v->none)
        return 0;                   /* DOS asks the redirector, which has the error */
    if (size < 0x2C || (!v && !ifs_drive(d)))
        return 0;
    if (v)
        op_space(v, &spc, &total, &fr);
    else if (ifs_space(d, &spc, &bps, &total, &fr))
        return 0;
    u32 w[11] = { 0x2C, spc, bps, fr, total, fr * spc, total * spc, fr, total, 0, 0 };
    for (u32 i = 0; i < 11; i++)
        poke32(V(out + i * 4), w[i]);
    r->eip = (u16)(r->eip + 2);
    r->eflags &= ~EFL_CF;
    return 1;
}

int kfs_int21(struct regs *r)
{
    if ((r->eax & 0xFF00) == 0x7100 && boot.sda_seg)
        return lfn_int21(r);
    if (!kfs_on)
        return 0;
    if (((r->eax & 0xFF00) == 0x6000 || (r->eax & 0xFF00) == 0x5600) && lfn_int21_subst(r))
        return 1;
    if (remounts)
        try_remount();
    u32 ax = r->eax & 0xFFFF;
    if (ax == 0x440D && lock_call(r))
        return 1;
    if (ax == 0x7303)
        return space32(r);
    u32 bl = r->ebx & 0xFF;
    u32 drive;
    if (ax == 0x4408 || ax == 0x4409 || ax == 0x440D || ax == 0x6900 || ax == 0x6901) {
        if (ax == 0x440D && (r->ecx & 0xFFFF) != 0x0866)
            return 0;
        if (!bl)
            drive = peek8(V(sda() + 0x16));
        else
            drive = bl - 1;
    } else if ((ax == 0x440E || ax == 0x440F) && subst_is(bl ? bl - 1 : peek8(V(sda() + 0x16)))) {
        r->eip = (u16)(r->eip + 2);     /* one letter to the device */
        r->eflags &= ~EFL_CF;
        r->eax &= ~0xFFu;
        return 1;
    } else if ((ax >> 8) == 0x32) {
        u32 dl = r->edx & 0xFF;
        drive = dl ? dl - 1 : peek8(V(sda() + 0x16));
    } else
        return 0;
    struct vol *v = kfs_vol(drive);
    if (!v)
        return 0;
    r->eip = (u16)(r->eip + 2);
    r->eflags &= ~EFL_CF;
    if (ax == 0x4408) {
        SET16(r->eax, v->rm ? 0 : 1);   /* 0: the medium can be changed, 1: fixed */
    } else if (ax == 0x4409) {
        /* a local block device (generic IOCTL, 32-bit sectors); bit 15: SUBST */
        SET16(r->edx, subst_is(drive) ? 0x8840 : 0x0802);
    } else if ((ax >> 8) == 0x32) {
        if (!cds_lin || drive >= ncds || subst_is(drive) || v->dev >= DISK_USB0) {    /* no DPB: a USB disk, SUBST */
            r->eax = (r->eax & ~0xFFu) | 0xFF;
            return 1;
        }
        u32 c = cds_lin + v->drive * 0x58;
        r->v86_ds = peek16(V(c + 0x47));
        SET16(r->ebx, peek16(V(c + 0x45)));
        r->eax &= ~0xFFu;
    } else if (ax == 0x6901) {
        r->eflags |= EFL_CF;        /* the serial number stays */
        SET16(r->eax, 5);
    } else if (v->none) {
        r->eflags |= EFL_CF;
        SET16(r->eax, kfs_none_err(v));
    } else {
        /* serial number, label and type at DS:DX (6900h, 440Dh/0866h) */
        u32 b = LIN(r->v86_ds, r->edx);
        struct dirent e;
        u32 idx = 0;
        struct dpos pos;
        u8 vl[11];
        memset(vl, ' ', 11);
        static const u8 any[12] = "???????????";
        if (!fat_dir_next(v, 0, &idx, any, A_VOL, &e, &pos))
            memcpy(vl, e.name, 11);
        poke16(V(b), 0);
        poke32(V(b + 2), v->serial);
        for (u32 i = 0; i < 11; i++)
            poke8(V(b + 6 + i), vl[i]);
        const char *t = v->type == 12 ? "FAT12   " : v->type == 16 ? "FAT16   " : "FAT32   ";
        for (u32 i = 0; i < 8; i++)
            poke8(V(b + 17 + i), (u8)t[i]);
    }
    return 1;
}

/* ------------------------------------------------- INT 13h, INT 25h, 26h */

static int owned_unit(u32 unit)
{
    for (u32 i = 0; i < DISK_MAX; i++)
        if ((i < ata_count || i >= DISK_USB0) && disk_bios(i) == unit)
            return (int)i;
    return -1;
}

static const struct biosdisk *bios_geom(u32 unit)
{
    for (u32 i = 0; i < boot.nbios && i < 4; i++)
        if (boot.bdisk[i].unit == unit)
            return &boot.bdisk[i];
    return NULL;
}

/* writing these sectors would go behind a mounted file system's back */
static int in_volume(u32 dev, u32 lba, u32 n)
{
    for (u32 i = 0; i < nvols; i++)
        if (vols[i].dev == dev && vols[i].drive != 0xFF && !vols[i].locked &&
            lba < vols[i].start + vols[i].sectors &&
            lba + n > vols[i].start)
            return 1;
    return 0;
}

static int sector_io(u32 dev, u32 lba, u32 n, u32 lin, int write)
{
    if (!n || lba + n > disk_sectors(dev))
        return 0x04;                /* sector not found */
    if (write && in_volume(dev, lba, n))
        return 0x03;                /* write protected */
    int k = write ? bc_write(dev, lba, n, (void *)V(lin)) : bc_read(dev, lba, n, (void *)V(lin));
    return k ? 0x20 : 0;            /* controller failure */
}

static void iret_cf(struct regs *r, int cf)
{
    u32 st = LIN(r->ss, r->esp);
    u16 f = peek16(V(st + 4));
    poke16(V(st + 4), (u16)(cf ? f | 1 : f & ~1));
    v86_iret(r);
}

static void int13_ret(struct regs *r, u32 ah)
{
    r->eax = (r->eax & ~0xFF00u) | (ah & 0xFF) << 8;
    poke8(V(0x474), (u8)ah);        /* the BIOS's last status */
    iret_cf(r, ah != 0);
}

static void int13_hook(struct regs *r)
{
    u32 unit = r->edx & 0xFF, fn = (r->eax >> 8) & 0xFF;
    int dev = kfs_on ? owned_unit(unit) : -1;
    const struct biosdisk *g = bios_geom(unit);
    if (dev < 0 || !g) {
        r->cs = old13_seg;          /* not ours: the BIOS, the INT frame stays */
        r->eip = old13_off;
        return;
    }
    u32 cyl = (r->ecx >> 8 & 0xFF) | (r->ecx & 0xC0) << 2, sec = r->ecx & 0x3F, head = (r->edx >> 8) & 0xFF;
    u32 count = r->eax & 0xFF;
    switch (fn) {
    case 0x00: case 0x0C: case 0x0D: case 0x10: case 0x11: case 0x04:
        if (fn == 0x04)
            r->eax &= ~0xFFu, r->eax |= count;
        int13_ret(r, 0);
        return;
    case 0x01:
        int13_ret(r, 0);
        return;
    case 0x02: case 0x03: {
        if (!sec || sec > g->spt || head >= g->heads || cyl >= g->cyls) {
            int13_ret(r, 0x04);
            return;
        }
        u32 lba = (cyl * g->heads + head) * g->spt + sec - 1;
        u32 e = sector_io((u32)dev, lba, count, LIN(r->v86_es, r->ebx), fn == 3);
        r->eax = (r->eax & ~0xFFu) | (e ? 0 : count);
        int13_ret(r, e);
        return;
    }
    case 0x08: {
        u32 c = g->cyls - 1;
        SET16(r->ecx, (c & 0xFF) << 8 | (c >> 2 & 0xC0) | g->spt);
        SET16(r->edx, (u32)(g->heads - 1) << 8 | peek8(V(0x475)));
        r->eax &= ~0xFFu;
        int13_ret(r, 0);
        return;
    }
    case 0x15: {
        u32 n = (u32)g->cyls * g->heads * g->spt;
        SET16(r->ecx, n >> 16);
        SET16(r->edx, n);
        r->eax = (r->eax & ~0xFF00u) | 0x0300;
        iret_cf(r, 0);
        return;
    }
    case 0x41:
        if ((r->ebx & 0xFFFF) != 0x55AA)
            break;
        SET16(r->ebx, 0xAA55);
        SET16(r->ecx, 1);           /* the extended read/write calls */
        r->eax = (r->eax & ~0xFF00u) | 0x0100;
        iret_cf(r, 0);
        return;
    case 0x42: case 0x43: {
        u32 pk = LIN(r->v86_ds, r->esi);
        u32 n = peek16(V(pk + 2)), buf = LIN(peek16(V(pk + 6)), peek16(V(pk + 4)));
        u32 lo = peek32(V(pk + 8)), hi = peek32(V(pk + 12));
        u32 e = hi ? 0x04 : sector_io((u32)dev, lo, n, buf, fn == 0x43);
        if (e)
            poke16(V(pk + 2), 0);
        int13_ret(r, e);
        return;
    }
    case 0x48: {
        u32 b = LIN(r->v86_ds, r->esi);
        if (peek16(V(b)) < 0x1A)
            break;
        poke16(V(b), 0x1A);
        poke16(V(b + 2), 2);        /* the geometry is valid */
        poke32(V(b + 4), g->cyls);
        poke32(V(b + 8), g->heads);
        poke32(V(b + 12), g->spt);
        poke32(V(b + 16), (u32)disk_sectors((u32)dev));
        poke32(V(b + 20), (u32)(disk_sectors((u32)dev) >> 32));
        poke16(V(b + 24), 512);
        int13_ret(r, 0);
        return;
    }
    }
    int13_ret(r, 0x01);             /* bad command */
}

/* INT 25h/26h return with the flags still on the stack (RETF) */
static void abs_ret(struct regs *r, u32 ax, int err)
{
    u32 st = LIN(r->ss, r->esp);
    r->eip = peek16(V(st));
    r->cs = peek16(V(st + 2));
    r->esp = (r->esp & 0xFFFF0000u) | (u16)(r->esp + 4);
    SET16(r->eax, ax);
    if (err)
        r->eflags |= EFL_CF;
    else
        r->eflags &= ~EFL_CF;
}

static void abs_io(struct regs *r, int write)
{
    u32 drive = r->eax & 0xFF;
    struct vol *v = kfs_on ? kfs_vol(drive) : NULL;
    if (!v) {
        r->cs = write ? old26_seg : old25_seg;
        r->eip = write ? old26_off : old25_off;
        return;
    }
    u32 lba, n, buf;
    if ((r->ecx & 0xFFFF) == 0xFFFF) {
        u32 pk = LIN(r->v86_ds, r->ebx);
        lba = peek32(V(pk));
        n = peek16(V(pk + 4));
        buf = LIN(peek16(V(pk + 8)), peek16(V(pk + 6)));
    } else {
        lba = r->edx & 0xFFFF;
        n = r->ecx & 0xFFFF;
        buf = LIN(r->v86_ds, r->ebx);
    }
    if (write) {
        abs_ret(r, 0x0300, 1);      /* write protected */
        return;
    }
    if (v->none == VOL_NOMEDIA) {
        abs_ret(r, 0x8002, 1);      /* not ready */
        return;
    }
    if (lba >= v->sectors || n > v->sectors - lba || bc_read(v->dev, v->start + lba, n, (void *)V(buf)))
        abs_ret(r, 0x0408, 1);      /* sector not found */
    else
        abs_ret(r, 0, 0);
}

static void int25_hook(struct regs *r) { abs_io(r, 0); }
static void int26_hook(struct regs *r) { abs_io(r, 1); }

/* ----------------------------------------------------- Win32: vendor API */

/* KERNEL32's way in (dpmi.c), EAX = 420h..42Fh; EAX = 0 or a DOS error.
 *  420h  -> EBX drives the kernel serves (bit 0 = A:)
 *  421h  ESI path, EBX mode (DOS open mode), ECX action (as INT 21h
 *        AX=6C00h DX), EDX attributes -> EBX handle, ECX 1 opened,
 *        2 created, 3 truncated
 *  422h  EBX handle: close
 *  423h  EBX handle, ESI buffer, ECX bytes: read -> ECX bytes read
 *  424h  the same, write; ECX = 0 cuts or extends the file at the position
 *        -> ECX committed bytes even on error. For nonempty writes
 *        EDX is the total size hint, cleared if the cache drained.
 *  425h  EBX handle, ECX distance, EDX origin (0 start, 1 here, 2 end)
 *        -> ECX the new position
 *  426h  EBX handle, ESI -> struct kinfo; EDX = the open mode (a file on
 *        a drive of our own, else EDX stays)
 *  427h  EBX handle, ECX date << 16 | time: the time stamp
 *  428h  ESI path, EBX 0 attributes (-> ECX, EDX size, EDI date << 16 |
 *        time), 1 set attributes ECX, 2 delete, 3 make directory,
 *        4 remove directory, 5 is it a directory, 6 ECX bytes (at most
 *        64 KiB) from EDX on into the disk cache; with EDI, ECX is at
 *        most 4096: they are copied there, and what is cached is 4 KiB
 *        -> ECX bytes, EDX 1 if some were not in the cache (no handle
 *        is made; not on an FSD's drive)
 *  429h  ESI old path, EDI new path: rename or move
 *  42Ah  ESI path with wildcards, ECX attributes, EDI -> struct kfind:
 *        the first match
 *  42Bh  EDI -> struct kfind: the next
 *  42Ch  EBX drive -> EBX sectors per cluster, ECX bytes per sector,
 *        EDX free clusters, ESI clusters
 *  42Dh  EBX handle or 0: written to the disk (everything with 0);
 *        ECX = 0 (the kernel keeps its place there when the caller waits)
 *  42Eh  EBX drive, ESI -> 11 bytes: the label -> ECX serial number,
 *        EDX FAT type (12, 16, 32; 0: an FSD's volume) and in its high
 *        word the file system's flags, ESI the longest name and in its
 *        high word the longest path
 *  42Fh  EBX handle: one more reference to it (DuplicateHandle; the
 *        position is shared, as with INT 21h AH=45h)
 * Paths are full ("X:\..."), in the DOS code page. KFS_DOS (100h) for a
 * path that names a DOS device (421h, 428h): DOS's to answer. A drive the
 * kernel does not serve (any longer: a DOS program locked it) is E_DRIVE;
 * the caller then asks DOS. */
#define KFS_DOS 0x100
#define MAX_KH 256
static struct kh { u8 used, mode; u16 node; u32 pos; u16 gen; } kh[MAX_KH];   /* used: references; gen: of this open */
struct kinfo { u32 attr, size, datetime, drive, serial, index; };
struct kfind {
    u32 magic, drive, dir, idx;
    u8 pat[11], attr;
    u8 fattr, gen, pad[2];          /* gen: of the volume (another disk in the drive: the search ends) */
    u32 size, datetime, cdatetime, adate;
    u8 name[11], lossy;             /* lossy: lname has "_" for what the code page lacks (our drives only) */
    char lname[260];                /* the long name (DOS code page), "" if none */
};
#define KFIND_MAGIC 0x444E4946

/* FindFirst (full: the pattern, attr: kf starts again) or FindNext (kf:
 * the search so far): 0 found (e, pos, *vp), E_NOMORE at the end, else an
 * error. Its own probe (KIO_TRY): kf's place moves on only once the
 * directory was read (a new search's fields are written again anyway). */
static int find_step(const char *full, u8 attr, struct kfind *kf, struct vol **vp, struct dirent *e,
                     struct dpos *pos)
{
    if (full) {
        struct target t;
        int k = resolve(full, &t, 1);
        if (k)
            return k == E_NAME ? E_FNF : k;
        kf->magic = KFIND_MAGIC;
        kf->drive = t.v->drive;
        kf->gen = t.v->gen;
        kf->dir = attr == A_VOL ? 0 : t.dir;
        kf->idx = 0;
        if (t.name)
            memcpy(kf->pat, t.name, 11);
        else
            memset(kf->pat, '?', 11);
        kf->attr = attr;
    }
    struct vol *v = kfs_vol(kf->drive);
    if (kf->magic != KFIND_MAGIC || !v || v->none || kf->gen != v->gen)
        return E_NOMORE;
    u32 idx = kf->idx;
    int k = fat_dir_next(v, kf->dir, &idx, kf->pat, kf->attr, e, pos);
    if (kio_point())
        return E_GEN;               /* a miss: nothing changed */
    kf->idx = idx;
    *vp = v;
    return k ? E_NOMORE : 0;
}
#define KFIND_IFS 0x444E4649        /* "IFND": dir is the ifs search handle */

#define SHORT_MS 4                  /* our choice: too short a wait for the disk to hand the CPU over */

/* 42Dh. A caller that may wait (kio.c) lets the write-back work in the
 * background while others run, and its call is made again whenever a
 * request ended, with the state of bc_commit_step in ECX. 1: r is someone
 * else now. Else *k is the result: an error if anything failed on
 * one of the disks devices since the first call, whoever's it was. */
static int commit(struct regs *r, u32 state, u32 devices, int *k)
{
    u32 failed = 0, t0 = vtd_ms();
    if (!state) {
        failed = sync_all() & devices;
        if (kio_ctx.kind == KIO_THREAD && !failed && !(devices & (devices - 1)))
            state = bc_commit_begin((u32)__builtin_ctz(devices));
    }
    int step = BC_OLD_WAY;
    while (state && (step = bc_commit_step(&state)) == BC_WAIT) {
        r->ecx = state;
        int w = kio_wait_write(r, vtd_ms() - t0 < SHORT_MS);
        if (w == KIO_SWITCHED)
            return 1;
        if (w == KIO_GO) {
            step = BC_OLD_WAY;
            break;
        }
    }
    if (step == BC_OLD_WAY)
        step = (failed | bc_flush_errors(-1)) & devices ? BC_FAILED : BC_DONE;
    r->ecx = 0;
    *k = step == BC_DONE ? 0 : E_GEN;
    return 0;
}

/* 424h, before anything of a write of n bytes is done: a caller that may
 * wait waits until the cache has room for it below the mark of
 * write_paced, and some more so that a program that reads and writes in
 * turn does not move the heads for every part, while the write-back works in the background and others
 * run. The call is made again then, as after its other waits, with EDI = ROOM_WAIT, the number of this
 * open (another file may have the handle by now) and the rounds so far.
 * 1: r is someone else now. After ROOM_TRIES (others keep the cache full)
 * or without a background write-back write_paced writes, as ever. */
#define ROOM_WAIT 0x80000000u
#define ROOM_TRIES 32               /* our choice */
#define ROOM_MORE 1024              /* our choice: 512 KiB */
#define ROOM_GEN(h) ((u32)((h)->gen & 0x7FFF) << 16)
#define ROOM_RAN 0x8000u            /* someone else ran while this call waited */
#define ROOM_ROUNDS(edi) ((edi) & ROOM_WAIT ? (edi) & 0x7FFF : 0)
static int room_wait(struct regs *r, const struct kh *h, u32 n)
{
    u32 need = n / 512 + 8;
    if (!bc_over(need) || kio_ctx.kind != KIO_THREAD || !bc_dirty_count() || bc_past(n / 512) ||
        vols[nodes[h->node].vol].dev >= ATA_MAX)
        return 0;
    u32 mark = bc_mark(), t0 = vtd_ms();
    u32 ran = r->edi & ROOM_RAN;
    mark -= mark / 8 < ROOM_MORE ? mark / 8 : ROOM_MORE;
    while (bc_dirty_count() && bc_dirty_count() + need > mark && ROOM_ROUNDS(r->edi) < ROOM_TRIES) {
        if (!bc_pump())
            break;
        r->edi = (r->edi + 1) | ROOM_RAN;   /* for the call made again after a switch */
        int w = kio_wait_write(r, vtd_ms() - t0 < SHORT_MS);
        if (w == KIO_SWITCHED)
            return 1;
        r->edi = (r->edi & ~ROOM_RAN) | ran;
        if (w == KIO_GO)
            break;
    }
    return 0;
}

static int ucheck(u32 p, u32 n, int write) { return mm_user_ok(p, n, write); }

static int ustr(u32 p, char *buf, u32 size)
{
    for (u32 i = 0; i < size; i++) {
        if (!((p + i) & 0xFFF) || !i)
            if (!ucheck(p + i, 1, 0))
                return 0;
        if (!(buf[i] = *(const char *)(p + i)))
            return 1;
    }
    return 0;
}

/* a long name from KERNEL32 (struct lname at p), NULL if p is 0;
 * *bad when it cannot be read or is not a name */
static const struct lname *ulname(u32 base, u32 p, int *bad)
{
    static struct lname ln;
    *bad = 0;
    if (!p)
        return NULL;
    if (!ucheck(base + p, sizeof ln, 0)) {
        *bad = 1;
        return NULL;
    }
    memcpy(&ln, (const void *)(uptr)(base + p), sizeof ln);
    if (!ln.n || ln.n > 255) {
        *bad = 1;
        return NULL;
    }
    for (u32 i = 0; i < ln.n; i++)
        if (ln.c[i] < 0x20 || ln.c[i] == '\\' || ln.c[i] == '/' || ln.c[i] == ':' || ln.c[i] == '*' ||
            ln.c[i] == '?' || ln.c[i] == '"' || ln.c[i] == '<' || ln.c[i] == '>' || ln.c[i] == '|') {
            *bad = 1;
            return NULL;
        }
    return &ln;
}

/* the last reference to h went */
static void kh_gone(struct kh *h)
{
    share_count(&nodes[h->node], h->mode, -1);
    node_put(&nodes[h->node]);
}

static struct kh *handle(u32 h)
{
    if (!h || h > MAX_KH || !kh[h - 1].used)
        return NULL;
    return &kh[h - 1];
}

static void ifs_kfind(struct kfind *kf, const struct ifs_found *f)
{
    kf->fattr = (u8)f->attr;
    kf->size = f->size;
    kf->datetime = f->datetime;
    kf->cdatetime = f->cdatetime;
    kf->adate = f->adate;
    memcpy(kf->name, f->name83, 11);
    memcpy(kf->lname, f->lname, sizeof kf->lname);
    kf->lname[sizeof kf->lname - 1] = 0;
}

static int ifs_full(const char *a) { return a[0] >= 'A' && a[0] <= 'Z' && a[1] == ':' && ifs_drive(a[0] - 'A'); }

/* the vendor API on an FSD's drives and handles: 1 if done */
static int ifs_vendor(struct regs *r, u32 base)
{
    char a[260], b[260];            /* long names here (the kernel's own drives take 8.3 paths) */
    u32 h = r->ebx;
    int k = 0;
    int byh = h >= IFS_HANDLE0 && h < IFS_HANDLE0 + 0x1000;
    switch (r->eax) {
    case W98RW_FS_OPEN: case W98RW_FS_PATH: case W98RW_FS_FIND_FIRST:
        if (!ustr(base + r->esi, a, sizeof a) || !ifs_full(a))
            return 0;
        break;
    case W98RW_FS_RENAME:
        if (!ustr(base + r->esi, a, sizeof a) || !ifs_full(a))
            return 0;
        if (!ustr(base + r->edi, b, sizeof b)) {
            r->eax = E_PNF;
            return 1;
        }
        break;
    case W98RW_FS_FIND_NEXT: {
        u32 p = base + r->edi;
        if (!ucheck(p, sizeof(struct kfind), 1) || ((struct kfind *)p)->magic != KFIND_IFS)
            return 0;
        break;
    }
    case W98RW_FS_SPACE: case W98RW_FS_VOLUME:
        if (r->ebx >= 26 || kfs_vol(r->ebx) || !ifs_drive(r->ebx))
            return 0;
        break;
    case W98RW_FS_COMMIT:
        if (!byh) {
            if (!r->ebx)
                ifs_flush();
            return 0;
        }
        break;
    case W98RW_FS_CLOSE: case W98RW_FS_READ: case W98RW_FS_WRITE: case W98RW_FS_SEEK:
    case W98RW_FS_INFO: case W98RW_FS_SET_TIME: case W98RW_FS_ADDREF:
        if (!byh)
            return 0;
        break;
    default:
        return 0;
    }
    switch (r->eax) {
    case W98RW_FS_OPEN:
        if (path_device(a)) {
            k = KFS_DOS;
            break;
        }
        k = ifs_open(a, r->ebx, r->ecx, r->edx & 0xFF, 1, &h, &r->ecx);
        if (!k) {
            ifs_owner(h, IFS_W32);
            r->ebx = h;
        }
        break;
    case W98RW_FS_CLOSE: k = ifs_close(h); break;
    case W98RW_FS_READ: case W98RW_FS_WRITE: {
        u32 n = r->ecx, p = base + r->esi, done = 0, *pos = ifs_pos(h);
        int wr = r->eax == W98RW_FS_WRITE;
        if (wr)
            r->ecx = 0;
        if (!pos) {
            k = E_HANDLE;
            break;
        }
        if (!ucheck(p, n, !wr)) {
            k = W98RW_E_BUFFER;
            break;
        }
        if (!wr)
            KIO_GATE(r, ifs_probe_rw(h, *pos, n), return 1);
        k = ifs_rw(h, *pos, (void *)p, n, wr, &done);
        *pos += done;
        r->ecx = done;
        break;
    }
    case W98RW_FS_SEEK: {
        u32 *pos = ifs_pos(h), size = 0;
        if (!pos) {
            k = E_HANDLE;
            break;
        }
        if (r->edx > 2) {
            k = 1;
            break;
        }
        if (r->edx == 2)
            ifs_size(h, &size);
        s32 d = (s32)r->ecx;
        u32 from = r->edx == 0 ? 0 : r->edx == 1 ? *pos : size;
        if (d < 0 && (u32)-d > from) {
            k = 0x83;
            break;
        }
        *pos = from + (u32)d;
        r->ecx = *pos;
        break;
    }
    case W98RW_FS_INFO: {
        u32 p = base + r->esi;
        struct ifs_stat st;
        if (!ucheck(p, sizeof(struct kinfo), 1)) {
            k = E_ACC;
            break;
        }
        if ((k = ifs_stat(h, &st)) != 0)
            break;
        struct kinfo *ki = (struct kinfo *)p;
        ki->attr = st.attr;
        ki->size = st.size;
        ki->datetime = st.datetime;
        ki->drive = st.drive;
        ki->serial = st.serial;
        ki->index = st.index;
        break;
    }
    case W98RW_FS_SET_TIME: k = ifs_set_time(h, r->ecx); break;
    case W98RW_FS_PATH:
        if (r->ebx <= 1 && path_device(a)) {
            k = KFS_DOS;
            break;
        }
        switch (r->ebx) {
        case 0: {
            u32 at, sz, dt;
            if (!(k = ifs_getattr(a, 1, &at, &sz, &dt))) {
                r->ecx = at;
                r->edx = sz;
                r->edi = dt;
            }
            break;
        }
        case 1: k = ifs_setattr(a, r->ecx); break;
        case 2: k = ifs_delete(a, 1); break;
        case 3: k = ifs_dir(a, 0, 1); break;
        case 4: k = ifs_dir(a, 1, 1); break;
        case 5: k = ifs_dir(a, 2, 1); if (k == E_FNF) k = E_PNF; break;
        case 6: {
            u32 n = r->ecx, p = r->edi ? base + r->edi : 0, done, miss;
            if (n > (p ? 4096 : 0x10000) || (p && !ucheck(p, n, 1))) {
                k = E_ACC;
                break;
            }
            KIO_TRY(r, (miss = bc_misses, k = ifs_peek(a, r->edx, p ? 4096 : n, (u8 *)p, p ? n : 0, &done)), return 1);
            r->ecx = done;
            r->edx = 2 | (bc_misses != miss);   /* 2: a CD */
            break;
        }
        default: k = 1;
        }
        break;
    case W98RW_FS_RENAME: k = ifs_rename(a, b, 1); break;
    case W98RW_FS_FIND_FIRST: case W98RW_FS_FIND_NEXT: {
        u32 p = base + r->edi;
        if (!ucheck(p, sizeof(struct kfind), 1)) {
            k = E_ACC;
            break;
        }
        struct kfind *kf = (struct kfind *)p;
        struct ifs_found f;
        if (r->eax == W98RW_FS_FIND_FIRST) {
            memset(kf, 0, sizeof *kf);
            kf->magic = KFIND_IFS;
            kf->drive = (u32)(a[0] - 'A');
            k = ifs_find_first(a, r->ecx & 0xFF, 1, &kf->dir, &f);
            if (k) {
                kf->dir = 0;
                if (k == E_NOMORE)
                    k = E_FNF;
            } else
                ifs_owner(kf->dir, IFS_W32);
        } else if (!kf->dir)
            k = E_NOMORE;
        else if ((k = ifs_find_next(kf->dir, &f)) != 0) {
            ifs_close(kf->dir);
            kf->dir = 0;
            k = E_NOMORE;
        }
        if (!k)
            ifs_kfind(kf, &f);
        break;
    }
    case W98RW_FS_SPACE: {
        u32 spc, bps, total, fr;
        if (!(k = ifs_space(r->ebx, &spc, &bps, &total, &fr))) {
            r->ebx = spc;
            r->ecx = bps;
            r->edx = fr;
            r->esi = total;
        }
        break;
    }
    case W98RW_FS_COMMIT: k = ifs_commit(h); break;
    case W98RW_FS_VOLUME: {
        u32 p = base + r->esi, serial;
        if (!ucheck(p, 11, 1)) {
            k = E_ACC;
            break;
        }
        if (!(k = ifs_label(r->ebx, (u8 *)p, &serial))) {
            u32 flags = 0x4006, len = 260u << 16 | 255;
            ifs_volinfo(r->ebx, &flags, &len);
            r->ecx = serial;
            r->edx = flags << 16 | kfs_fsd_type(r->ebx);    /* type 0: not FAT */
            r->esi = len;
        }
        break;
    }
    case W98RW_FS_ADDREF: k = ifs_ref(h); break;
    }
    r->eax = (u32)k;
    return 1;
}

/* KERNEL32 resolves existing long names to aliases. For a new long
 * name it supplies a short basis plus a separate lname. A literal
 * component longer than 8.3 here therefore missed lookup. DOS would
 * truncate it, possibly opening or deleting a different file. Keep
 * that behaviour for DOS callers and for search masks only. */
static int vendor_path(u32 p, char *buf, u32 size, int find)
{
    if (!ustr(p, buf, size))
        return E_PNF;
    const char *s = buf;
    if (s[0] && s[1] == ':')
        s += 2;
    while (*s) {
        const char *start = s, *dot = NULL;
        int wild = 0;
        while (*s && *s != '\\' && *s != '/') {
            if (*s == '.' && !dot)
                dot = s;
            if (*s == '*' || *s == '?')
                wild = 1;
            s++;
        }
        if (!(find && wild && !*s) && ((dot ? dot : s) - start > 8 || (dot && s - dot > 4)))
            return *s ? E_PNF : E_FNF;
        if (*s)
            s++;
    }
    return 0;
}

#ifdef KFS_WAIT_TRACE
static void vendor_io(struct regs *r);

void kfs_vendor_call(struct regs *r)
{
    u32 op = r->eax, id = r->ebx;
    struct kh *h = handle(id);
    if ((op != W98RW_FS_READ && op != W98RW_FS_WRITE && op != W98RW_FS_COMMIT) || !h) {
        if (op == W98RW_FS_CLOSE && id == wt.handle)
            wait_report();
        vendor_io(r);
        return;
    }
    if (op != wt.op || id != wt.handle)
        wait_report();
    wt.op = op;
    wt.handle = id;
    wt.may_wait += kio_ctx.kind == KIO_THREAD;
    u32 pos = h->pos, hit = bc_hits, miss = bc_misses, forced = bc_forced, direct = bc_direct;
    u32 t = vtd_ms();
    vendor_io(r);
    u32 dt = vtd_ms() - t;
    /* KIO_TRY can return with another thread's registers. The kernel
     * handle only advances on a completed transfer. */
    wt.bytes += h->pos - pos;
    wt.hit += bc_hits - hit;
    wt.miss += bc_misses - miss;
    wt.forced += bc_forced - forced;
    wt.direct += bc_direct - direct;
    wt.ms += dt;
    if (!wt.calls || dt > wt.peak) {
        wt.peak = dt;
        wt.pos = pos;
    }
    wt.calls++;
    if (op == W98RW_FS_COMMIT)
        wait_report();
}

static void vendor_io(struct regs *r)
#else
void kfs_vendor_call(struct regs *r)
#endif
{
    u32 base = dpmi_sel_base((u16)r->ds);
    char a[128], b[128];
    struct kh *h;
    int k = 0;
    if (ifs_vendor(r, base))
        return;
    switch (r->eax) {
    case W98RW_FS_DRIVES: {
        u32 m = ifs_drive_mask(), rm = ifs_removable_mask();
        for (u32 d = 0; d < 26; d++) {
            struct vol *v = kfs_on ? kfs_vol(d) : NULL;
            u32 on = subst_drive(d);
            if (v) {
                m |= 1u << d;
                rm |= (u32)v->rm << d;
            } else if (on != d) {
                m |= (m >> on & 1) << d;
                rm |= (rm >> on & 1) << d;
            }
        }
        r->ebx = m;
        r->ecx = rm;                /* the medium can be changed */
        break;
    }
    case W98RW_FS_OPEN: {
        if ((k = vendor_path(base + r->esi, a, sizeof a, 0)) != 0)
            break;
        if (path_device(a)) {
            k = KFS_DOS;
            break;
        }
        u32 i = 0;
        while (i < MAX_KH && kh[i].used)
            i++;
        if (i == MAX_KH) {
            k = E_MANY;
            break;
        }
        struct fnode *f;
        u32 taken = 0;
        int bad;
        const struct lname *ln = ulname(base, r->edi, &bad);
        if (bad || (ln && (r->ecx & 0xF0) != 0x10)) {
            k = E_NAME;
            break;
        }
        KIO_TRY(r, k = op_open(a, (r->ebx & 0xFFFF) | OPEN_SHARED | OPEN_W32, r->ecx, (u8)r->edx, ln, &f, &taken), return);
        if (k)
            break;
        share_count(f, r->ebx, 1);
        kh[i].used = 1;
        kh[i].mode = (u8)r->ebx;
        kh[i].node = (u16)(f - nodes);
        kh[i].pos = 0;
        kh[i].gen++;
        r->ebx = i + 1;
        r->ecx = taken;
        break;
    }
    case W98RW_FS_CLOSE:
        if (!(h = handle(r->ebx))) {
            k = E_HANDLE;
            break;
        }
        if (!--h->used)
            kh_gone(h);
        break;
    case W98RW_FS_READ: case W98RW_FS_WRITE: {
        u32 n = r->ecx, p = base + r->esi, done = 0;
        int wr = r->eax == W98RW_FS_WRITE;
        if (wr)
            r->ecx = 0;             /* rejected before node_write */
        if (!(h = handle(r->ebx)) || (wr && (r->edi & ROOM_WAIT) && (r->edi & 0x7FFF0000) != ROOM_GEN(h))) {
            k = E_HANDLE;
            break;
        }
        if ((wr && !(h->mode & 3)) || (!wr && (h->mode & 3) == 1)) {
            k = E_ACC;
            break;
        }
        r->ecx = n;                 /* should the call be made again */
        if (wr && kio_ctx.kind == KIO_THREAD && !(r->edi & ROOM_WAIT))
            r->edi = ROOM_WAIT | ROOM_GEN(h);   /* then for this open only */
        if (mm_user_wait(r, p, n))
            return;
        if (wr)
            r->ecx = 0;
        if (!ucheck(p, n, !wr)) {
            k = W98RW_E_BUFFER;     /* never a kernel fault */
            break;
        }
        struct fnode *f = &nodes[h->node];
        bc_hint(r->edx > n ? r->edx / 512 : 0);    /* this call is part of a bigger one */
        if (!wr)
            KIO_TRY(r, (done = 0, k = node_read(f, h->pos, (u8 *)p, n, &done)), { bc_hint(0); return; });
        else if (n) {
            r->ecx = n;
            if (kio_ctx.kind == KIO_THREAD && vols[f->vol].dev < ATA_MAX && !write_cached(f, h->pos, n))
                KIO_GATE(r, write_ahead(f, h->pos, n), { bc_hint(0); return; });
            bc_others(n >= 8192 && kio_ctx.kind == KIO_THREAD && dpmi_peer_computes());
            if (room_wait(r, h, n)) {
                bc_others(0);
                bc_hint(0);
                return;
            }
            r->ecx = 0;
            /* the clock only for a write that may go past the cache */
            u32 past = bc_direct, t0 = bc_past(n / 512) ? vtd_ms() : 0;
            k = node_write(f, h->pos, (const u8 *)p, n, &done);
            bc_others(0);
#ifdef KFS_WAIT_TRACE
            u32 dirty = bc_dirty_count(), t = vtd_ms();
#endif
            /* 0: a write that waited for the disk with the others stopped,
             * KERNEL32 lets them run; 1: they ran while it waited */
            if (write_paced(done) || (past != bc_direct && vtd_ms() - t0 >= SHORT_MS))
                r->edx = 0;
            else if (ROOM_ROUNDS(r->edi))
                r->edx = (r->edi & ROOM_RAN) != 0;
#ifdef KFS_WAIT_TRACE
            if (dirty > bc_mark()) {
                wt.paced++;
                wt.pace_ms += vtd_ms() - t;
                wt.drained += dirty - bc_dirty_count();
            }
#endif
        } else
            k = node_truncate(f, h->pos);
        bc_hint(0);
        h->pos += done;
        r->ecx = done;
        break;
    }
    case W98RW_FS_SEEK: {
        if (!(h = handle(r->ebx))) {
            k = E_HANDLE;
            break;
        }
        s32 d = (s32)r->ecx;
        u32 from = r->edx == 0 ? 0 : r->edx == 1 ? h->pos : nodes[h->node].size;
        if (r->edx > 2) {
            k = 1;
            break;
        }
        if (d < 0 && (u32)-d > from) {
            k = 0x83;               /* ERROR_NEGATIVE_SEEK */
            break;
        }
        h->pos = from + (u32)d;
        r->ecx = h->pos;
        break;
    }
    case W98RW_FS_INFO: {
        if (!(h = handle(r->ebx))) {
            k = E_HANDLE;
            break;
        }
        u32 p = base + r->esi;
        if (!ucheck(p, sizeof(struct kinfo), 1)) {
            k = E_ACC;
            break;
        }
        struct fnode *f = &nodes[h->node];
        struct kinfo *ki = (struct kinfo *)p;
        ki->attr = f->attr;
        ki->size = f->size;
        ki->datetime = (u32)f->date << 16 | f->time;
        ki->drive = vols[f->vol].drive;
        ki->serial = vols[f->vol].serial;
        ki->index = f->pos.sec << 4 | f->pos.off / 32;
        r->edx = h->mode;
        break;
    }
    case W98RW_FS_SET_TIME: {
        if (!(h = handle(r->ebx))) {
            k = E_HANDLE;
            break;
        }
        struct fnode *f = &nodes[h->node];
        if ((k = node_hold(f)) != 0)
            break;
        f->date = (u16)(r->ecx >> 16);
        f->time = (u16)r->ecx;
        f->flags |= F_DIRTY | F_STAMP; nodes_dirty = 1;
        break;
    }
    case W98RW_FS_PATH: {
        if ((k = vendor_path(base + r->esi, a, sizeof a, 0)) != 0)
            break;
        if ((r->ebx <= 1 || r->ebx == 6) && path_device(a)) {
            k = KFS_DOS;
            break;
        }
        switch (r->ebx) {
        case 0: {
            struct dirent e;
            KIO_TRY(r, k = op_getattr(a, &e), return);
            if (!k) {
                r->ecx = e.attr;
                r->edx = e.size;
                r->edi = (u32)e.date << 16 | e.time;
            }
            break;
        }
        case 1: k = op_setattr(a, (u8)r->ecx); break;
        case 2: KIO_TRY(r, k = op_delete(a), return); break;
        case 3: {
            int bad;
            const struct lname *ln = ulname(base, r->edi, &bad);
            k = bad ? E_NAME : op_mkdir(a, 1, ln);
            break;
        }
        case 4: k = op_mkdir(a, 0, NULL); break;
        case 5: KIO_TRY(r, k = op_isdir(a), return); break;
        case 6: {
            u32 n = r->ecx, p = r->edi ? base + r->edi : 0, done, miss;
            if (n > (p ? 4096 : 0x10000) || (p && !ucheck(p, n, 1))) {
                k = E_ACC;
                break;
            }
            KIO_TRY(r, (miss = bc_misses, k = op_peek(a, r->edx, p ? 4096 : n, (u8 *)p, p ? n : 0, &done)), return);
            r->ecx = done;
            r->edx = bc_misses != miss;
            break;
        }
        default: k = 1;
        }
        break;
    }
    case W98RW_FS_RENAME:
        if ((k = vendor_path(base + r->esi, a, sizeof a, 0)) != 0 ||
            (k = vendor_path(base + r->edi, b, sizeof b, 0)) != 0)
            break;
        {
            int bad;
            const struct lname *ln = ulname(base, r->edx, &bad);
            k = bad ? E_NAME : op_rename(a, b, ln, 1);
        }
        break;
    case W98RW_FS_FIND_FIRST: case W98RW_FS_FIND_NEXT: {
        u32 p = base + r->edi;
        if (!ucheck(p, sizeof(struct kfind), 1)) {
            k = E_ACC;
            break;
        }
        struct kfind *kf = (struct kfind *)p;
        if (r->eax == W98RW_FS_FIND_FIRST && (k = vendor_path(base + r->esi, a, sizeof a, 1)) != 0)
            break;
        struct dirent e;
        struct dpos pos;
        struct vol *v = NULL;
        KIO_TRY(r, k = find_step(r->eax == W98RW_FS_FIND_FIRST ? a : NULL, (u8)r->ecx, kf, &v, &e, &pos), return);
        if (k)
            break;
        struct fnode *f = node_find((u32)(v - vols), &pos);
        if (f) {
            e.size = f->size;
            e.date = f->date;
            e.time = f->time;
        }
        kf->fattr = e.attr;
        kf->size = e.size;
        kf->datetime = (u32)e.date << 16 | e.time;
        kf->cdatetime = (u32)e.cdate << 16 | e.ctime;
        kf->adate = e.adate;
        memcpy(kf->name, e.name, 11);
        static struct lname ln;
        u32 n = fat_long_name(v, &pos, &e, &ln) ? 0 : ln.n;
        kf->lossy = 0;
        for (u32 i = 0; i < n; i++) {
            u8 c = ln.c[i] < 0x80 ? (u8)ln.c[i] : ifs_uni_to_oem(ln.c[i]);
            kf->lossy |= !c;
            kf->lname[i] = (char)(c ? c : '_');
        }
        kf->lname[n] = 0;
        break;
    }
    case W98RW_FS_SPACE: {
        struct vol *v = kfs_vol(r->ebx);
        if (!v || v->none) {
            k = v ? kfs_none_err(v) : E_DRIVE;
            break;
        }
        u32 spc, total, fr;
        KIO_TRY(r, op_space(v, &spc, &total, &fr), return);
        r->ebx = spc;
        r->ecx = 512;
        r->edx = fr;
        r->esi = total;
        break;
    }
    case W98RW_FS_COMMIT: {
        /* Keep the global flush but report only errors on this disk.
         * Handle zero requests a commit of all disks. */
        u32 devices = ~0u, dead = 0, state = 0;
        if (kio_ctx.kind == KIO_THREAD && (r->ecx & BC_COMMIT)) {
            state = r->ecx;         /* made again: the handle may be closed by now */
            devices = 1u << BC_COMMIT_DEV(state);
        } else if (r->ebx) {
            if (!(h = handle(r->ebx))) {
                k = E_HANDLE;
                break;
            }
            devices = 1u << vols[nodes[h->node].vol].dev;
            dead = vols[nodes[h->node].vol].dead;
        }
        if (commit(r, state, devices, &k))
            return;
        if (dead)
            k = E_GEN;
        break;
    }
    case W98RW_FS_VOLUME: {
        struct vol *v = kfs_vol(r->ebx);
        u32 p = base + r->esi;
        if (!v || v->none) {
            k = v ? kfs_none_err(v) : E_DRIVE;
            break;
        }
        if (!ucheck(p, 11, 1)) {
            k = E_ACC;
            break;
        }
        struct dirent e;
        struct dpos pos;
        u32 idx = 0;
        static const u8 any[12] = "???????????";
        if (!fat_dir_next(v, 0, &idx, any, A_VOL, &e, &pos))
            memcpy((void *)p, e.name, 11);
        else
            memset((void *)p, ' ', 11);
        r->ecx = v->serial;
        r->edx = 0x4006u << 16 | v->type;
        r->esi = 260u << 16 | 255;
        break;
    }
    case W98RW_FS_ADDREF:
        if (!(h = handle(r->ebx))) {
            k = E_HANDLE;
            break;
        }
        if (h->used == 255)
            k = E_MANY;
        else
            h->used++;
        break;
    default:
        k = 1;
    }
    r->eax = (u32)k;
}

/* the DPMI client (KERNEL32) ended: its handles go */
void kfs_client_gone(void)
{
    for (u32 i = 0; i < MAX_KH; i++)
        if (kh[i].used) {
            kh[i].used = 0;
            kh_gone(&kh[i]);
        }
    ifs_release(IFS_W32, 0);        /* and its files and searches on FSD drives */
    if (kfs_on)
        flush_all();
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

/* the node behind handle h of the client (vendor API 421h), with a
 * reference for the caller; NULL if h is not one */
void *kfs_handle_node(u32 h)
{
    struct kh *k = handle(h);
    if (!k)
        return NULL;
    nodes[k->node].refs++;
    return &nodes[k->node];
}

void kfs_node_release(void *n) { node_put(n); }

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

/* The file's runs on the disk (file sector, disk sector, count), at most
 * max of them into ext (NULL: only counted); *n how many there are, *dev
 * the disk. 0, or E_GEN for a broken chain. */
int kfs_node_runs(void *n, struct swext *ext, u32 max, u32 *cnt, u32 *dev)
{
    struct fnode *f = n;
    struct vol *v = &vols[f->vol];
    u32 sh = v->shift, nc = (f->size + (1u << cshift(v)) - 1) >> cshift(v), c = f->first, k = 0, end = 0;
    *dev = v->dev;
    *cnt = 0;
    for (u32 i = 0; i < nc; i++) {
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
int kfs_fixedfile(const char *full, u8 attr, u32 bytes, u32 *dev, u32 *vol, struct swext *ext, u32 max, u32 *n)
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
        f->flags = (u8)((f->flags | F_DIRTY) & ~F_STAMP); nodes_dirty = 1;
    }
    if (n)                          /* a part's changes go in the background */
        flush_all();
    if (k) {
        node_put(f);
        return k;
    }
    if (!n)
        goto kept;                  /* a part: the caller comes back for the rest */
    *n = 0;
    u32 c = f->first, fsec = 0, spc = 1u << v->shift;
    for (u32 i = 0; i < ncl && c >= 2 && !fat_is_eoc(v, c); i++, c = fat_get(v, c)) {
        u32 lba = fat_sector(v, c);
        bc_forget(v->dev, lba, spc);
        if (*n && ext[*n - 1].lba + ext[*n - 1].n == lba) {
            ext[*n - 1].n += spc;
        } else {
            if (*n == max) {
                node_put(f);
                return E_GEN;       /* too many pieces */
            }
            ext[*n].fsec = fsec;
            ext[*n].lba = lba;
            ext[*n].n = spc;
            (*n)++;
        }
        fsec += spc;
    }
    if ((u64)fsec * 512 < bytes) {
        node_put(f);
        return E_GEN;
    }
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

/* A probe (kio.c) of kfs_swapfile: the directory and the FAT, as far as
 * the clusters the file has and those it gets are in it */
void kfs_swapfile_ahead(const char *full, u32 bytes)
{
    static struct { u32 first, c, k; } at;  /* a probe goes on where the last one stopped */
    struct target t;
    struct dirent e;
    struct dpos pos;
    if (resolve(full, &t, 0) || !t.name)
        return;
    struct vol *v = t.v;
    int there = !fat_lookup(v, t.dir, t.name, &e, &pos);
    u32 cs = cshift(v), ncl = (bytes + (1u << cs) - 1) >> cs;
    if (kio_missing.n)
        return;
    struct fnode *f = there ? node_find(t.vi, &pos) : NULL;
    if (f && f->size < bytes) {
        write_ahead(f, bytes - 1, 1);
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
    if (kfs_on)
        flush_all();
}

/* ------------------------------------------------------------------ boot */

static u32 sector0_sum(u32 dev, u32 *ok)
{
    struct bcb *b = bc_get(dev, 0, 0);
    *ok = b != NULL;
    if (!b)
        return 0;
    u32 sum = 0;
    for (u32 i = 0; i < 128; i++) {
        sum = sum << 1 | sum >> 31;
        sum += ((const u32 *)b->data)[i];
    }
    bc_put(b);
    return sum;
}

static int is_fat_type(u8 t)
{
    return t == 0x01 || t == 0x04 || t == 0x06 || t == 0x0E || t == 0x0B || t == 0x0C;
}

static int vol_open_files(u32 i)
{
    for (u32 k = 0; k < MAX_NODES; k++)
        if (nodes[k].used && nodes[k].vol == i)
            return 1;
    return 0;
}

/* A free slot of vols[]: never used, or of a volume whose USB disk went
 * and none of whose files is open. One that went just now is the last
 * choice: a call may still have the pointer. */
static struct vol *vol_slot(void)
{
    struct vol *late = NULL;
    for (u32 i = 0; i < nvols; i++)
        if (vols[i].dead && !vol_open_files(i)) {
            if (vtd_ms() - vols[i].died > 1000)
                return &vols[i];
            late = &vols[i];
        }
    return nvols < FAT_MAX_VOL ? &vols[nvols] : late;
}

static void vol_add(struct vol *v)
{
    static u8 gen;
    v->drive = 0xFF;
    v->dead = 0;
    v->rm = v->dev >= DISK_USB0 && v->dev < DISK_IOS0 && usbmsd_removable(v->dev - DISK_USB0);
    v->gen = ++gen;
    if (v == &vols[nvols])
        nvols++;
}

static void add_volume(u32 dev, u32 start, u32 n)
{
    struct vol *v = vol_slot(), keep;
    if (!v)
        return;
    keep = *v;
    if (fat_mount(dev, start, n, v)) {
        *v = keep;
        return;
    }
    vol_add(v);
}

/* a removable drive that has no FAT volume to show keeps its letter */
static void add_none(u32 dev)
{
    struct vol *v = vol_slot();
    if (!v)
        return;
    fat_walk_forget();
    memset(v, 0, sizeof *v);
    v->dev = dev;
    v->none = disk_sectors(dev) ? VOL_NOFAT : VOL_NOMEDIA;
    v->freec = 0;
    vol_add(v);
}

static void scan_partitions(u32 dev)
{
    static u8 mbr[512], s[512];
    if (bc_read(dev, 0, 1, mbr) || mbr[510] != 0x55 || mbr[511] != 0xAA)
        return;
    u32 found = 0;
    for (u32 i = 0; i < 4; i++) {
        const u8 *e = mbr + 446 + i * 16;
        u8 t = e[4];
        u32 st = e[8] | e[9] << 8 | (u32)e[10] << 16 | (u32)e[11] << 24;
        u32 n = e[12] | e[13] << 8 | (u32)e[14] << 16 | (u32)e[15] << 24;
        if (!t || !n || (u64)st + n > disk_sectors(dev))
            continue;
        found++;
        if (is_fat_type(t))
            add_volume(dev, st, n);
        else if (t == 0x05 || t == 0x0F || t == 0x85) {
            u32 ext = st, ebr = st, guard = 32;
            while (guard-- && !bc_read(dev, ebr, 1, s) && s[510] == 0x55 && s[511] == 0xAA) {
                const u8 *l = s + 446, *nx = s + 462;
                u32 ls = l[8] | l[9] << 8 | (u32)l[10] << 16 | (u32)l[11] << 24;
                u32 ln = l[12] | l[13] << 8 | (u32)l[14] << 16 | (u32)l[15] << 24;
                if (is_fat_type(l[4]) && ln && (u64)ebr + ls + ln <= disk_sectors(dev))
                    add_volume(dev, ebr + ls, ln);
                u32 ns = nx[8] | nx[9] << 8 | (u32)nx[10] << 16 | (u32)nx[11] << 24;
                if (!(nx[4] == 0x05 || nx[4] == 0x0F || nx[4] == 0x85) || !ns)
                    break;
                ebr = ext + ns;
            }
        }
    }
    if (!found)
        add_volume(dev, 0, (u32)(disk_sectors(dev) > 0xFFFFFFFFu ? 0xFFFFFFFFu : disk_sectors(dev)));  /* no partition table */
}

static void upcase_init(void)
{
    for (u32 i = 0; i < 128; i++)
        kfs_upcase[i] = (u8)(0x80 + i);
    if (boot.upcase_seg)
        for (u32 i = 0; i < 128; i++)
            kfs_upcase[i] = peek8(V(LIN(boot.upcase_seg, boot.upcase_off) + i));
}

/* The registry is read: upper case by its OEM code page, as KERNEL32 and
 * the file system drivers have it. FreeDOS's own table is for code page
 * 437 only and made Latin letters of Cyrillic ones in a file's name; DOS
 * gets the right one too. */
void kfs_codepage(void)
{
    u32 cp = ifs_oemcp();
    for (u32 i = 0; i < 128; i++) {
        u8 b = ifs_uni_to_oem(ifs_upcase(ifs_oem_to_uni((u8)(0x80 + i))));
        if (b)
            kfs_upcase[i] = b;
        else if (cp != 437)
            kfs_upcase[i] = (u8)(0x80 + i);
        if (cp != 437 && boot.upcase_seg)
            poke8(V(LIN(boot.upcase_seg, boot.upcase_off) + i), kfs_upcase[i]);
    }
}

/* ------------------------------------------------------------- USB disks */

static u32 usb_boot_disks;          /* found by usb_init, before the drives are known */

u64 disk_sectors(u32 dev)
{
    if (dev < ATA_MAX)
        return dev < ata_count ? ata[dev].sectors : 0;
    if (dev >= DISK_CD0)
        return isodisk_sectors(dev - DISK_CD0);
    if (dev >= DISK_IOS0)
        return iosdisk_sectors(dev);
    return usbmsd_sectors(dev - DISK_USB0);
}

void isodisk_gone(u32 i) { bc_drop(DISK_CD0 + i); }

int isodisk_held(u32 i, u32 s, u32 n, u8 *buf)
{
    for (u32 k = 0; k < n; k++) {
        struct bcb *b = bc_find(DISK_CD0 + i, s + k);
        if (!b)
            return 0;
        if (buf)
            memcpy(buf + k * 512, b->data, 512);
        bc_put(b);
    }
    return 1;
}

int isodisk_fetch(u32 i, u32 s, u32 more)
{
    struct bcb *b = bc_get(DISK_CD0 + i, s, more);
    bc_put(b);
    return b ? 0 : -1;
}

int cddisk_probe(u32 dev, u32 lba, u32 n) { return isodisk_probe(dev - DISK_CD0, lba, n) ? 0 : -1; }

int disk_rw(u32 dev, u64 lba, u32 n, void *buf, int write)
{
    /* a program's buffer (a big transfer past the cache): its pages are
     * brought in from the swap file now and stay, so that the driver (a
     * PIO copy in an interrupt, a DMA address) never meets one that is
     * out */
    if ((uptr)buf < KBASE && !mm_user_hold((uptr)buf, n * 512, !write))
        return -1;
    if (dev < ATA_MAX)
        return ata_rw(dev, lba, n, buf, write);
    if (dev >= DISK_CD0)
        return isodisk_rw(dev - DISK_CD0, lba, n, buf, write);
    if (dev >= DISK_IOS0)
        return iosdisk_rw(dev, lba, n, buf, write);
    return usbmsd_rw(dev - DISK_USB0, lba, n, buf, write);
}

int disk_flush(u32 dev)
{
    if (dev < ATA_MAX)
        return ata_flush(dev);
    if (dev >= DISK_NONE)
        return 0;
    return dev >= DISK_IOS0 ? iosdisk_flush(dev) : usbmsd_flush(dev - DISK_USB0);
}

static int kfs_booted;              /* later disks are the kernel's file system's */
static int fsd_leave(const struct vol *v, u32 letter);

/* the letter d in DOS's drive table, the current directory its root */
static void cds_new(u32 d)
{
    u8 c[0x58];
    memset(c, 0, sizeof c);
    c[0] = (u8)('A' + d);
    c[1] = ':';
    c[2] = '\\';
    c[0x43] = 0x00;
    c[0x44] = 0xC0;                 /* valid (physical) and redirected: DOS asks the kernel */
    c[0x49] = c[0x4A] = 0xFF;       /* no start cluster */
    c[0x4F] = 2;                    /* the backslash after "X:" */
    vm_inst_put(cds_lin + d * 0x58, c, sizeof c);
}

/* A volume of a USB disk gets the first drive letter DOS has room for
 * (LASTDRIVE) and does not use, from C: on: a redirected drive, as the
 * kernel's other drives are, in every VM's current directory structure. */
static void usb_letter_at(struct vol *v, u32 d);
static void usb_letter(struct vol *v)
{
    if (!cds_lin)
        return;
    u32 d = 2;
    for (; d < ncds && d < 26; d++)
        if (!(peek16(V(cds_lin + d * 0x58 + 0x43)) & 0xC000) && !drv_vol[d])
            break;
    if (d < ncds && d < 26 && !kfs_booted && v->rm && fsd_leave(v, d)) {
        cds_new(d);
        kprintf("kfs: %c: USB disk %u is left to a file system driver (W98RW_FATFSD)\n", 'A' + d, v->dev);
        v->dead = 1;
        return;
    }
    if (d >= ncds || d >= 26) {
        kprintf("kfs: FAT%u on USB disk %u: no free drive letter (LASTDRIVE)\n", v->type, v->dev);
        return;
    }
    usb_letter_at(v, d);
}

static void usb_letter_at(struct vol *v, u32 d)
{
    cds_new(d);
    v->drive = (u8)d;
    drv_vol[d] = (u8)(v - vols + 1);
    if (v->none)
        kprintf("kfs: %c: is USB disk %u, %s\n", 'A' + d, v->dev,
                v->none == VOL_NOMEDIA ? "with no medium in it" : "with no FAT volume on it");
    else
        kprintf("kfs: %c: is FAT%u on USB disk %u, %u clusters of %u bytes\n", 'A' + d, v->type, v->dev, v->nclus,
            v->spc * 512);
}

/* Drive letters DOS has in use or no room for (past LASTDRIVE): IOS
 * gives the others out (ios.c) */
u32 kfs_dos_letters(void)
{
    if (!cds_lin)
        return 0;
    u32 m = 0;
    for (u32 d = 0; d < 26; d++)
        if (d >= ncds || (peek16(V(cds_lin + d * 0x58 + 0x43)) & 0xC000) || drv_vol[d])
            m |= 1u << d;
    return m;
}

/* An installable file system's drive (ifsmgr.c) in DOS's drive table: a
 * redirected drive, as a USB disk's is; 0 if DOS has no room for it */
int kfs_cds_claim(u32 d)
{
    if (!cds_lin || d >= ncds || d >= 26 || drv_vol[d] || subst_is(d))
        return 0;
    u16 fl = peek16(V(cds_lin + d * 0x58 + 0x43));
    if ((fl & 0xC000) && !(fl & 0x8000))
        return 0;                   /* DOS's own drive */
    cds_new(d);
    return 1;
}

/* the volume leaves its drive: files open on it fail from here on */
static void vol_die(struct vol *v)
{
    if (v->drive != 0xFF && v->drive < 26)
        drv_vol[v->drive] = 0;
    v->drive = 0xFF;
    v->dead = 1;
    v->died = vtd_ms();
    v->locked = 0;
    if (v->remount) {
        v->remount = 0;
        remounts--;
    }
}

/* the letter d is nobody's now */
static void cds_clear(u32 d)
{
    u8 z[0x58];
    memset(z, 0, sizeof z);
    if (cds_lin && d < ncds)
        vm_inst_put(cds_lin + d * 0x58, z, sizeof z);
}

/* A SUBST drive in DOS's table (subst.c): a redirected drive as the others.
 * dos (the directory, "A:\DIR" or "A:") when DOS serves its drive: then a
 * copy of that drive's entry that starts at the directory. 0 if the letter
 * is taken or there is no room for it. */
int kfs_cds_subst(u32 d, const char *dos)
{
    if (!cds_lin || d >= ncds || d >= 26 || drv_vol[d] || (peek16(V(cds_lin + d * 0x58 + 0x43)) & 0xC000))
        return 0;
    cds_new(d);
    if (!dos)
        return 1;
    u8 c[0x58];
    u32 from = cds_lin + (u32)(dos[0] - 'A') * 0x58, n = 0;
    for (u32 i = 0; i < sizeof c; i++)
        c[i] = i < 0x43 ? 0 : peek8(V(from + i));
    for (; dos[n]; n++)
        c[n] = (u8)dos[n];
    c[0x4F] = (u8)n;                /* DOS's paths on it start here */
    c[0x50] = 0;
    if (n == 2)
        c[2] = '\\';
    c[0x44] |= 0x10;                /* SUBST */
    c[0x49] = c[0x4A] = 0xFF;       /* its start cluster: DOS looks it up */
    vm_inst_put(cds_lin + d * 0x58, c, sizeof c);
    return 1;
}

void kfs_cds_unsubst(u32 d)
{
    cds_new(d);
    vm_inst_mod16(cds_lin + d * 0x58 + 0x43, 0xFFFF, 0);    /* the path stays, as on Windows 98 */
}

/* is the disk that is in the one these volumes were mounted from? By the
 * boot sectors, as read now past the cache: they hold the serial number */
static int media_same(u32 dev)
{
    static u8 s[512];
    u32 n = 0;
    for (u32 i = 0; i < nvols; i++) {
        if (vols[i].dev != dev || vols[i].dead)
            continue;
        if (vols[i].none == VOL_NOFAT || !vols[i].bootsum || disk_rw(dev, vols[i].start, 1, s, 0) ||
            fat_bootsum(s) != vols[i].bootsum)
            return 0;
        n++;
    }
    return n != 0;
}

/* Another disk is in the drive: its volumes take the old one's letters.
 * What was still to be written to the old one is lost, never written to
 * this one. */
static void media_change(u32 dev)
{
    u8 let[FAT_MAX_VOL];
    u32 nl = 0, k = 0, open = 0, before[FAT_MAX_VOL] = { 0 };
    for (u32 i = 0; i < nvols; i++) {
        struct vol *v = &vols[i];
        if (v->dev == dev && !v->dead) {
            if (v->drive < 26)
                let[nl++] = v->drive;
            vol_die(v);
        }
        before[i] = !v->dead;
    }
    for (u32 i = 0; i < nodes_top; i++)
        if (nodes[i].used && vols[nodes[i].vol].dev == dev) {
            open++;
            nodes[i].flags &= (u8)~(F_HELD | F_DIRTY | F_WROTE);
        }
    u32 lost = bc_drop(dev);
    for (u32 i = 0; i < nvols; i++)
        if (vols[i].dev == dev)
            vols[i].dev = DISK_NONE;    /* its number is the new disk's */
    kprintf("kfs: another disk in USB disk %u: %u files were open, %u sectors not written\n", dev, open, lost);
    if (disk_sectors(dev))
        scan_partitions(dev);
    for (u32 pass = 0; pass < 2 && !k; pass++) {
        if (pass)
            add_none(dev);
        for (u32 i = 0; i < nvols; i++)
            if (!before[i] && !vols[i].dead && vols[i].dev == dev && vols[i].drive == 0xFF) {
                if (k < nl)
                    usb_letter_at(&vols[i], let[k]);
                else
                    usb_letter(&vols[i]);
                k++;
            }
    }
    for (; k < nl; k++)
        cds_clear(let[k]);
}

#define MEDIA_MS 250                /* asked after this long without a command: no hand is faster */

static void media_look(u32 dev)
{
    static u32 none_at;
    u32 i = dev - DISK_USB0;
    if (kio_probing || bc_busy() || !kfs_on)
        return;                     /* the call itself comes after its probe */
    u32 last = usbmsd_changed(i) ? none_at + 50 : usbmsd_seen(i) + MEDIA_MS;
    if ((s32)(vtd_ms() - last) < 0)
        return;
    int m = usbmsd_ready(i);
    none_at = m == 2 ? vtd_ms() : vtd_ms() - 50;
    if (m == 2) {                   /* taken out: its files wait for it, unless another one comes */
        for (u32 k = 0; k < nvols; k++)
            if (vols[k].dev == dev && !vols[k].dead)
                vols[k].none = VOL_NOMEDIA;
        return;
    }
    if (m != 1)
        return;
    u32 open = 0;
    if (media_same(dev)) {
        for (u32 k = 0; k < nvols; k++)
            if (vols[k].dev == dev && !vols[k].dead) {
                vols[k].none = 0;
                open |= (u32)vol_open_files(k);
            }
        sync_all();
        if (!bc_flush((int)dev) && !open) {
            media_change(dev);      /* the same disk, perhaps written to elsewhere */
            return;
        }
        kprintf("kfs: the disk is back in USB disk %u\n", dev);
        return;
    }
    media_change(dev);
}

void kfs_disk_added(u32 dev)
{
    if (!kfs_on) {
        usb_boot_disks |= 1u << (dev - DISK_USB0);
        return;
    }
    usb_bios[dev - DISK_USB0] = 0;  /* a new disk in the slot: no BIOS unit */
    bc_drop(dev);                   /* nothing the last disk's open files left in the cache */
    u32 before[FAT_MAX_VOL] = { 0 };
    for (u32 i = 0; i < nvols; i++)
        before[i] = vols[i].dead ? 0 : 1;
    scan_partitions(dev);
    for (u32 pass = 0; pass < 2; pass++) {
        u32 k = 0;
        for (u32 i = 0; i < nvols; i++)
            if (!before[i] && !vols[i].dead && vols[i].dev == dev && vols[i].drive == 0xFF) {
                usb_letter(&vols[i]);
                k++;
            }
        if (k || !usbmsd_removable(dev - DISK_USB0))
            break;
        add_none(dev);
    }
}

void kfs_disk_gone(u32 dev)
{
    usb_boot_disks &= ~(1u << (dev - DISK_USB0));
    for (u32 i = 0; i < nvols; i++) {
        struct vol *v = &vols[i];
        if (v->dev != dev || v->dead)
            continue;
        if (v->drive < 26) {
            cds_clear(v->drive);
            kprintf("kfs: %c: is gone\n", 'A' + v->drive);
        }
        vol_die(v);
    }
    for (u32 k = 0; k < nodes_top; k++)
        if (nodes[k].used && vols[nodes[k].vol].dev == dev)
            nodes[k].flags &= (u8)~F_HELD;  /* the hold goes with the sector */
    bc_drop(dev);
}

int kfs_disk_busy(u32 dev)
{
    for (u32 i = 0; i < nvols; i++)
        if (vols[i].dev == dev && vols[i].dead && vol_open_files(i))
            return 1;
    return 0;
}

/* FAT volumes left to a file system driver (W98RW_FATFSD=letters): IOS
 * makes their partitions logical DCBs with DOS's letter (ios.c) */
#define FSD_LEFT_MAX 8
static struct { u8 dev, letter, type; u32 start, sectors, serial; } fsd_left[FSD_LEFT_MAX];
static u32 nfsd, fsd_letters;

static int fsd_leave(const struct vol *v, u32 letter)
{
    if (!(fsd_letters >> letter & 1) || nfsd >= FSD_LEFT_MAX)
        return 0;
    fsd_left[nfsd].dev = (u8)v->dev;
    fsd_left[nfsd].letter = (u8)letter;
    fsd_left[nfsd].type = (u8)v->type;
    fsd_left[nfsd].serial = v->serial;
    fsd_left[nfsd].sectors = v->sectors;
    fsd_left[nfsd++].start = v->start;
    return 1;
}

/* the letter of USB disk dev's volume left to a driver, else -1 */
int kfs_fsd_usb(u32 dev)
{
    for (u32 i = 0; i < nfsd; i++)
        if (fsd_left[i].dev == dev && dev >= DISK_USB0)
            return fsd_left[i].letter;
    return -1;
}

/* A removable disk left to a driver, about to be mounted: where the FAT
 * volume of the medium that is in starts, what it is. Without one: 0,
 * a type of 0 and all the sectors there are. */
u32 kfs_fsd_medium(u32 letter)
{
    u32 i = 0;
    while (i < nfsd && fsd_left[i].letter != letter)
        i++;
    if (i == nfsd)
        return 0;
    static u8 mbr[512];
    struct vol t;
    u32 dev = fsd_left[i].dev, n = (u32)disk_sectors(dev), at = 0, len = n;
    fsd_left[i].type = 0;
    fsd_left[i].serial = fsd_left[i].start = 0;
    fsd_left[i].sectors = n;
    if (!n || disk_rw(dev, 0, 1, mbr, 0) || mbr[510] != 0x55 || mbr[511] != 0xAA)
        return 0;
    for (u32 k = 0; k < 4; k++) {
        const u8 *e = mbr + 446 + k * 16;
        u32 st = e[8] | e[9] << 8 | (u32)e[10] << 16 | (u32)e[11] << 24;
        u32 c = e[12] | e[13] << 8 | (u32)e[14] << 16 | (u32)e[15] << 24;
        if (!(e[0] & 0x7F) && is_fat_type(e[4]) && st && c && (u64)st + c <= n) {
            at = st;
            len = c;
            break;
        }
    }
    bc_drop(dev);                   /* the driver reads and writes past the cache */
    if (!fat_mount(dev, at, len, &t)) {
        fsd_left[i].type = (u8)t.type;
        fsd_left[i].serial = t.serial;
        fsd_left[i].start = at;
        fsd_left[i].sectors = t.sectors;
    }
    bc_drop(dev);
    return fsd_left[i].start;
}

int kfs_fsd_part(u32 dev, u32 start)
{
    for (u32 i = 0; i < nfsd; i++)
        if (fsd_left[i].dev == dev && fsd_left[i].start == start)
            return fsd_left[i].letter;
    return -1;
}

/* Only mount volumes explicitly set aside by kfs. The original mount
 * checked the BPB length against the enclosing partition. */
u32 kfs_fsd_sectors(u32 drive, u32 start)
{
    for (u32 i = 0; i < nfsd; i++)
        if (fsd_left[i].letter == drive && fsd_left[i].start == start)
            return fsd_left[i].sectors;
    return 0;
}

/* what the volume left to a file system driver is: 12, 16, 32 and its
 * serial number; 0 for another drive */
static u32 fsd_left_of(u32 drive)
{
    u32 i = 0;
    while (i < nfsd && fsd_left[i].letter != drive)
        i++;
    return i;
}

u32 kfs_fsd_type(u32 drive)
{
    u32 i = fsd_left_of(drive);
    return i < nfsd ? fsd_left[i].type : 0;
}

u32 kfs_fsd_serial(u32 drive)
{
    u32 i = fsd_left_of(drive);
    return i < nfsd ? fsd_left[i].serial : 0;
}

static u32 letters_of(const char *s)
{
    u32 m = 0;
    for (; s && *s; s++) {
        u8 c = (u8)(*s | 0x20);
        if (c >= 'd' && c <= 'z')   /* not A:, B: or the boot drive C: */
            m |= 1u << (c - 'a');
    }
    return m;
}

void kfs_init(void)
{
    fsd_letters = letters_of(vmm_getenv("W98RW_FATFSD"));
    const char *sw = vmm_getenv("W98RW_DISK");
    if ((sw && (sw[0] | 0x20) == 'b') || !boot.sda_seg || !boot.lol_seg) {
        kprintf("kfs: the disks stay with DOS and the BIOS\n");
        return;
    }
    /* Taking the controller disables BIOS USB disk access. Do this only
     * when we can take over the disks too, before matching BIOS drives. */
    usb_init();
    upcase_init();
    lfn_init();
    winx_init();
    clock_init();
    ata_init();
    if (!ata_count && !usb_nhc)
        return;
    bc_init();
    /* which ATA drive is which BIOS unit: by sector 0; the same for the
     * USB disks (a BIOS that boots from USB gives a flash drive a unit,
     * and DOS a drive letter, which stop working when usb.c takes the
     * controller: the kernel serves them from here on) */
    u32 sums[DISK_MAX], oks[DISK_MAX], unmatched_bios = 0;
    for (u32 i = 0; i < DISK_MAX; i++) {
        oks[i] = 0;
        if (i < ata_count || (i >= DISK_USB0 && (usb_boot_disks >> (i - DISK_USB0) & 1)))
            sums[i] = sector0_sum(i, &oks[i]);
    }
    for (u32 j = 0; j < boot.nbios && j < 4; j++) {
        const struct biosdisk *g = &boot.bdisk[j];
        int hit = -1, n = 0;
        for (u32 i = 0; i < DISK_MAX; i++)
            if (g->read && oks[i] && sums[i] == g->sum && !disk_bios(i)) {
                hit = (int)i;
                n++;
            }
        if (n == 1 && hit < ATA_MAX)
            ata[hit].bios = g->unit;
        else if (n == 1) {
            usb_bios[hit - DISK_USB0] = g->unit;
            kprintf("kfs: USB disk %u is BIOS disk %x\n", hit, g->unit);
        } else
            unmatched_bios++;
    }
    for (u32 i = 0; i < ata_count; i++) {
        if (ata[i].bios)
            kprintf("kfs: ata%u is BIOS disk %x\n", i, ata[i].bios);
        else if (unmatched_bios) {
            /* a BIOS disk we cannot place may be this one: its channel
             * stays with the BIOS */
            kprintf("kfs: ata%u is not a BIOS disk we can place: its channel stays with the BIOS\n", i);
            u16 io = ata[i].io;
            for (u32 j = 0; j < ata_count; j++)
                if (ata[j].io == io)
                    ata[j].sectors = 0;
        }
    }
    ata_irq_start();                /* the channels left to us: by interrupt from here on */
    for (u32 i = 0; i < ata_count; i++)
        if (ata[i].sectors)
            scan_partitions(i);
    for (u32 i = 0; i < USBD_MAX; i++)
        if (usb_boot_disks & (1u << i)) {
            u32 n = nvols;
            scan_partitions(DISK_USB0 + i);
            if (n == nvols && usbmsd_removable(i) && !usb_bios[i])
                add_none(DISK_USB0 + i);
        }
    /* the DOS drive of each volume: by its serial number */
    u32 lol = LIN(boot.lol_seg, boot.lol_off);
    u16 co = peek16(V(lol + 0x16)), cs = peek16(V(lol + 0x18));
    ncds = peek8(V(lol + 0x21));
    if (!cs || !ncds || ncds > 26)
        return;
    cds_lin = LIN(cs, co);
    for (u32 i = 0; i < nvols; i++) {
        struct vol *v = &vols[i];
        if (!v->serial)
            continue;
        int hit = -1, n = 0;
        for (u32 d = 2; d < 26 && d < ncds; d++)
            if (boot.serial[d] == v->serial) {
                hit = (int)d;
                n++;
            }
        for (u32 j = 0; j < nvols; j++)
            if (j != i && vols[j].serial == v->serial)
                n = 2;              /* two volumes, one serial: DOS keeps both */
        if (n != 1) {
            if (v->dev < DISK_USB0)
                kprintf("kfs: FAT%u on ata%u at sector %u: no one DOS drive with its serial %x, DOS keeps it\n",
                        v->type, v->dev, v->start, v->serial);
            continue;
        }
        u32 c = cds_lin + (u32)hit * 0x58;
        u16 fl = peek16(V(c + 0x43));
        if ((fl & 0xF000) != 0x4000)
            continue;               /* not a plain local drive (network, SUBST, JOIN) */
        u32 dpb = LIN(peek16(V(c + 0x47)), peek16(V(c + 0x45)));
        if (dpb && (peek16(V(dpb + 2)) != 512 || peek8(V(dpb + 4)) + 1u != v->spc))
            continue;               /* DOS sees other clusters: not the same volume */
        if ((v->dev < DISK_USB0 || v->rm) && fsd_leave(v, (u32)hit)) {
            /* W98RW_FATFSD: the volume is a file system driver's (stock
             * VFAT through IOS and IFSMgr); DOS asks the kernel, which
             * hands its requests to IFSMgr once the driver mounted it */
            poke16(V(c + 0x43), (u16)(fl | 0x8000));
            kprintf("kfs: %c: FAT%u on %s%u at sector %u is left to a file system driver (W98RW_FATFSD)\n",
                    'A' + hit, v->type, v->dev >= DISK_USB0 ? "USB disk " : "ata", v->dev, v->start);
            v->dead = 1;
            v->drive = 0xFF;
            continue;
        }
        v->drive = (u8)hit;
        drv_vol[hit] = (u8)(i + 1);
        poke16(V(c + 0x43), (u16)(fl | 0x8000));    /* redirected: DOS asks us (INT 2Fh AH=11h) */
        kprintf("kfs: %c: is FAT%u on %s%u at sector %u, %u clusters of %u bytes\n", 'A' + hit, v->type,
                v->dev >= DISK_USB0 ? "USB disk " : "ata",
                v->dev, v->start, v->nclus, v->spc * 512);
    }
    kfs_on = 1;
    for (u32 i = 0; i < nvols; i++)
        if (vols[i].dev >= DISK_USB0 && vols[i].drive == 0xFF && !vols[i].dead)
            usb_letter(&vols[i]);      /* not a DOS drive yet: a letter of its own */
    kfs_booted = 1;
    u16 s, o;
    v86_callback_alloc(int13_hook, &s, &o);
    old13_off = peek16(V(0x13 * 4));
    old13_seg = peek16(V(0x13 * 4 + 2));
    poke16(V(0x13 * 4), o);
    poke16(V(0x13 * 4 + 2), s);
    v86_callback_alloc(int25_hook, &s, &o);
    old25_off = peek16(V(0x25 * 4));
    old25_seg = peek16(V(0x25 * 4 + 2));
    poke16(V(0x25 * 4), o);
    poke16(V(0x25 * 4 + 2), s);
    v86_callback_alloc(int26_hook, &s, &o);
    old26_off = peek16(V(0x26 * 4));
    old26_seg = peek16(V(0x26 * 4 + 2));
    poke16(V(0x26 * 4), o);
    poke16(V(0x26 * 4 + 2), s);
    kprintf("kfs: disk cache up to %u KiB\n", bc_kb);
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
    int k = resolve(root, &t, 0);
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
int kfs_lfn_settime(const char *full, u32 which, u16 date, u16 time, u32 ms)
{
    struct target t;
    int k = resolve(full, &t, 0);
    if (k)
        return k == E_NAME ? E_FNF : k;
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
            f->flags |= F_STAMP;
        }
    } else if (which == 5)
        e.adate = date;
    else {
        e.cdate = date;
        e.ctime = time;
        e.ctime_ms = (u8)ms;
    }
    k = fat_put_dirent(t.v, &pos, &e);
    return k ? k : rm_sync(t.vi);
}

/* DOS file handle h of the current program: its SFT entry (linear), 0 if
 * it is not open */
u32 kfs_lfn_sft(u32 h)
{
    if (!boot.sda_seg || h > 0xFF)
        return 0;
    u32 psp = (u32)peek16(V(sda() + 0x10)) << 4;
    if (!psp || h >= peek16(V(psp + 0x32)))
        return 0;
    u32 jft = LIN(peek16(V(psp + 0x36)), peek16(V(psp + 0x34)));
    u32 idx = peek8(V(jft + h));
    if (idx == 0xFF)
        return 0;
    u32 l = lol(), t = LIN(dget(l + 6, 2), dget(l + 4, 2)), guard = 64;
    while (guard-- && t && (t & 0xFFFF) != 0xFFFF) {
        u32 n = dget(t + 4, 2);
        if (idx < n)
            return t + 6 + idx * 0x3B;
        idx -= n;
        u32 off = dget(t, 2), seg = dget(t + 2, 2);
        if (off == 0xFFFF)
            break;
        t = LIN(seg, off);
    }
    return 0;
}

/* the file behind an SFT entry: 1 the kernel's (FAT), 2 an FSD's (*ih its
 * ifs handle), 0 DOS's */
int kfs_lfn_file(u32 sft, struct dirent *e, u32 *serial, u32 *index, u32 *ih)
{
    struct fnode *f = sft_node(sft);
    if (f) {
        struct vol *v = &vols[f->vol];
        if (fat_get_dirent(v, &f->pos, e))
            memset(e, 0, sizeof *e);
        e->attr = f->attr;
        e->size = f->size;
        e->date = f->date;
        e->time = f->time;
        *serial = v->serial;
        *index = f->pos.clus << 16 ^ f->pos.idx;
        return 1;
    }
    u32 h = sft_ifs(sft);
    if (h) {
        *ih = h;
        return 2;
    }
    return 0;
}

/* DOS's current directory of drive d ("X:\DIR"), linear; 0 if none */
u32 kfs_lfn_cds(u32 d) { return cds_lin && d < ncds ? cds_lin + d * 0x58 : 0; }
u32 kfs_lfn_curdrive(void) { return boot.sda_seg ? peek8(V(sda() + 0x16)) : 2; }
