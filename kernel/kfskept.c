/* SPDX-License-Identifier: GPL-2.0-or-later
 * A disk that left its drive while the system still owed it something, or
 * with files open on it (docs/cleanroom/disk.md, "A disk that is wanted
 * back"). As Windows 98 SE does, what was not written is kept and the disk
 * is asked for; the files go on when it is in again.
 *
 * Its volumes keep their places in vols[], dead, so that the nodes of the
 * open files stay as they are. The sectors that were not written leave the
 * cache for memory of their own, together with a few that the disk has
 * too: the disk is only written to when its boot sector and those are the
 * same, as it may have been changed elsewhere meanwhile. */
#include "kernel.h"
#include "kfs.h"
#include "kfsint.h"

#define KEPT_MAX 4                  /* our choice: disks */
#define KEPT_ASK_MS 60000           /* our choice: looked for by itself so long */
static struct kept {
    u8 used;
    u32 dev;                        /* where it was */
    u32 owed;                       /* sectors not written */
    u32 at;                         /* vtd_ms when it left */
    struct bc_kept *sec;
} kepts[KEPT_MAX];

static int kept_open(u32 k)
{
    for (u32 i = 0; i < nvols; i++)
        if (vols[i].kept == k + 1 && vol_open_files(i))
            return 1;
    return 0;
}

static COLD void forget(u32 k)
{
    bc_kept_free(kepts[k].sec);
    kepts[k].sec = NULL;
    kepts[k].used = 0;
    for (u32 i = 0; i < nvols; i++)
        if (vols[i].kept == k + 1)
            vols[i].kept = 0;
}

/* Disks that nothing is owed to and whose files are closed are forgotten.
 * room: one more is needed, so if there is none the oldest goes, one that
 * nothing is owed to first. */
COLD void kept_tidy(int room)
{
    u32 old = KEPT_MAX, k;
    for (k = 0; k < KEPT_MAX; k++) {
        struct kept *t = &kepts[k];
        if (t->used && !t->owed && !kept_open(k))
            forget(k);
        if (!t->used)
            room = 0;
        else if (old == KEPT_MAX || (t->owed ? kepts[old].owed && (s32)(t->at - kepts[old].at) < 0 :
                                     kepts[old].owed || (s32)(t->at - kepts[old].at) < 0))
            old = k;
    }
    if (room && old < KEPT_MAX) {
        kprintf("kfs: a disk did not come back: %u sectors not written\n", kepts[old].owed);
        forget(old);
    }
}

/* Another disk is in drive dev, or the drive went. Its volumes are still
 * alive, and its entries in the cache are complete. 1: the disk is kept;
 * the caller lets its volumes die (vol_die) and drops its sectors. */
COLD int kept_take(u32 dev)
{
    u32 open = 0, first = 0, owed, k = 0;
    for (u32 i = 0; i < nvols; i++) {
        struct vol *v = &vols[i];
        if (v->dev != dev || v->dead || v->none == VOL_NOFAT || !v->bootsum)
            continue;
        if (v->locked || v->remount)
            return 0;               /* DOS has it */
        open |= (u32)vol_open_files(i);
        if (!first)
            first = disk_is_fd(dev) ? 1 : v->fat;
    }
    if (!first)
        return 0;
    /* the directory entries of the open files, in the cache for this
     * (node_hold); nothing is read here: it would come from the other disk */
    for (u32 i = 0; i < nodes_top; i++) {
        struct fnode *f = &nodes[i];
        if (!f->used || vols[f->vol].dev != dev || vols[f->vol].dead)
            continue;
        if (f->flags & F_DIRTY && bc_cached(dev, f->pos.sec))
            node_sync(f);
        f->flags &= (u8)~F_HELD;    /* the hold goes with the sector */
    }
    for (u32 i = 0; i < nvols; i++)
        if (vols[i].dev == dev && !vols[i].dead && bc_cached(dev, vols[i].fsinfo))
            fat_flush_info(&vols[i]);
    owed = bc_owed(dev);
    if (!open && !owed)
        return 0;
    kept_tidy(1);
    while (kepts[k].used)
        k++;
    struct kept *t = &kepts[k];
    t->sec = bc_keep(dev, first, &t->owed);
    if (t->owed < owed) {
        bc_kept_free(t->sec);
        t->sec = NULL;
        return 0;                   /* no memory */
    }
    t->used = 1;
    t->dev = dev;
    t->at = vtd_ms();
    for (u32 i = 0; i < nvols; i++)
        if (vols[i].dev == dev && !vols[i].dead && vols[i].none != VOL_NOFAT) {
            vols[i].kept = (u8)(k + 1);
            vols[i].was = vols[i].drive;
            kprintf("kfs: disk %04X-%04X left %c: with %u sectors not written%s\n", vols[i].serial >> 16,
                    vols[i].serial & 0xFFFF, 'A' + vols[i].drive, t->owed, open ? " and files open" : "");
        }
    return 1;
}

static u32 kind(u32 dev) { return disk_is_fd(dev) ? dev : dev >= DISK_USB0; }

/* Is the disk in drive dev the one of kepts[k]? trk: a diskette's first n
 * sectors; else they are read, past the cache. */
static int same(u32 k, u32 dev, const u8 *trk, u32 n)
{
    static u8 s[512];
    if (!kepts[k].used || kind(kepts[k].dev) != kind(dev))
        return 0;
    for (u32 i = 0; i < nvols; i++) {
        const struct vol *v = &vols[i];
        if (v->kept != k + 1)
            continue;
        if (!trk && (v->start + v->sectors > disk_sectors(dev) || disk_rw(dev, v->start, 1, s, 0)))
            return 0;
        if (fat_bootsum(trk ? trk : s) != v->bootsum)
            return 0;
    }
    for (const struct bc_kept *l = kepts[k].sec; l; l = l->next) {
        if (l->dirty || (trk && l->lba >= n))
            continue;
        if (!trk && disk_rw(dev, l->lba, 1, s, 0))
            return 0;
        if (!mem_same(l->data, trk ? trk + l->lba * 512 : s, 512))
            return 0;
    }
    return 1;
}

int kept_same(u32 dev, const u8 *trk, u32 n)
{
    for (u32 k = 0; k < KEPT_MAX; k++)
        if (same(k, dev, trk, n))
            return 1;
    return 0;
}

/* The disk that is in drive dev now, whose volumes are none's and whose
 * sectors are not in the cache yet: is it one that is wanted back? 1: its
 * volumes live again, without a drive letter (0xFF; v->was: the last one) */
COLD int kept_back(u32 dev, const u8 *trk, u32 n)
{
    u32 k = 0;
    while (k < KEPT_MAX && !same(k, dev, trk, n))
        k++;
    if (k == KEPT_MAX)
        return 0;
    fat_walk_forget();
    for (u32 i = 0; i < nvols; i++) {
        struct vol *v = &vols[i];
        if (v->kept != k + 1)
            continue;
        v->kept = v->dead = v->none = v->refused = 0;
        v->dev = dev;
        v->drive = 0xFF;
        if (disk_is_fd(dev))
            bc_fd_first(dev, v->data);
    }
    u32 lost = bc_unkeep(dev, kepts[k].sec);
    kprintf("kfs: the disk is back: %u sectors to write%s\n", kepts[k].owed, lost ? ", some could not be" : "");
    kepts[k].sec = NULL;
    kepts[k].used = 0;
    nodes_dirty = 1;                /* an entry that was not in the cache */
    return 1;
}

/* a disk of drive dev that something is owed to left less than
 * KEPT_ASK_MS ago */
int kept_awaited(u32 dev)
{
    for (u32 k = 0; k < KEPT_MAX; k++)
        if (kepts[k].used && kepts[k].dev == dev && kepts[k].owed && vtd_ms_seen() - kepts[k].at < KEPT_ASK_MS)
            return 1;
    return 0;
}

/* The volume that has to be in its drive before a program goes on, NULL if
 * none has to, or the user has said that it does not come. vi: that of a
 * file the program uses, or -1 for the drive with the disk dev. A USB disk
 * is only asked for when it is owed something, as on Windows 98 SE. */
struct vol *kept_wanted(int vi, u32 dev)
{
    for (u32 i = 0; i < nvols; i++) {
        struct vol *v = &vols[i];
        if (v->refused || (vi >= 0 && i != (u32)vi))
            continue;
        if (v->kept) {
            const struct kept *t = &kepts[v->kept - 1];
            if (vi >= 0 ? t->owed || disk_is_fd(t->dev) : t->owed && t->dev == dev)
                return v;
        } else if (!v->dead && v->rm && v->none == VOL_NOMEDIA && (vi >= 0 || v->dev == dev) && v->bootsum &&
                   ((vi >= 0 && disk_is_fd(v->dev)) || bc_owed(v->dev)))
            return v;
    }
    return NULL;
}

/* the drive's disk of the volume, also of one that is kept */
u32 kept_dev(const struct vol *v) { return v->kept ? kepts[v->kept - 1].dev : v->dev; }

/* sectors its disk is owed */
u32 kept_owed(const struct vol *v) { return v->kept ? kepts[v->kept - 1].owed : bc_owed(v->dev); }

/* W98RW_FS_DISK: the user does not have the disk of volume EBX (as
 * W98RW_E_DISK gave it). What it is owed is still kept: it is written should
 * the disk come after all. */
COLD void kept_vendor_call(struct regs *r)
{
    u32 i = r->ebx >> 8 & 0xFF;
    r->eax = i >= nvols || vols[i].gen != r->ebx >> 16;
    if (!r->eax)
        vols[i].refused = 1;
}
