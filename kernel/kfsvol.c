/* SPDX-License-Identifier: GPL-2.0-or-later
 * The volumes of the kernel's own disks: partitions, DOS's drive letters
 * and its drive table, USB disks that come and go, the volumes left to a
 * file system driver, the start (kfs_init). */
#include "kernel.h"
#include "kfs.h"
#include "kfsint.h"
#include "ifs.h"
#include "usb.h"
#include "pccard.h"

extern u8 kfs_upcase[128];
u8 drv_vol[26];                     /* drive -> vols index + 1 */
/* the BIOS unit of a USB disk the BIOS had at boot, else 0; kept after the
 * disk went, so that INT 13h for it fails here and not in the BIOS's own
 * USB code (whose controller usb.c took) */
static u8 usb_bios[USBD_MAX];
static const char *disk_kind(u32 dev) { return disk_is_fd(dev) ? "diskette drive " : dev >= DISK_USB0 ? "USB disk " : ata[dev].card ? "card ata" : "ata"; }
static u32 disk_no(u32 dev) { return disk_is_fd(dev) ? dev - DISK_FD0 : dev; }
u32 disk_bios(u32 dev) { return disk_is_fd(dev) ? dev - DISK_FD0 : dev < ATA_MAX ? ata[dev].bios : usb_bios[dev - DISK_USB0]; }
u32 kfs_on;
u32 cds_lin;                        /* DOS current directory structures */
u32 ncds;

static void media_look(u32 dev);
static void fd_look(u32 dev);

/* The volume behind a drive letter. The medium of a removable disk is
 * looked at first, so that the caller works with the disk that is in. */
struct vol *kfs_vol(u32 drive)
{
    drive = subst_drive(drive);
    if (drive < 26 && drv_vol[drive] && vols[drv_vol[drive] - 1].rm)
        media_look(vols[drv_vol[drive] - 1].dev);
    return kfs_vol_as_is(drive);
}

struct vol *kfs_vol_as_is(u32 drive)
{
    drive = subst_drive(drive);
    return drive < 26 && drv_vol[drive] && !vols[drv_vol[drive] - 1].locked ? &vols[drv_vol[drive] - 1] : NULL;
}

int vols_none(u32 dev)
{
    for (u32 i = 0; i < nvols; i++)
        if (vols[i].dev == dev && !vols[i].dead)
            return vols[i].none == VOL_NOMEDIA;
    return 0;
}

/* ------------------------------------------------------------------ boot */

static INIT u32 sector0_sum(u32 dev, u32 *ok)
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

/* A free slot of vols[]: never used, or of a volume whose disk went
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
    v->rm = disk_is_fd(v->dev) || (v->dev >= DISK_USB0 && v->dev < DISK_IOS0 && usbmsd_removable(v->dev - DISK_USB0));
    v->away = 0;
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

static COLD void scan_partitions(u32 dev)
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

static INIT void upcase_init(void)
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
INIT void kfs_codepage(void)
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
    if (disk_is_fd(dev))
        return fdc_sectors(dev - DISK_FD0);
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
    if (disk_is_fd(dev))
        return fdc_rw(dev - DISK_FD0, (u32)lba, n, buf, write);
    if (dev >= DISK_IOS0)
        return iosdisk_rw(dev, lba, n, buf, write);
    return usbmsd_rw(dev - DISK_USB0, lba, n, buf, write);
}

int disk_flush(u32 dev)
{
    if (dev < ATA_MAX)
        return ata_flush(dev);
    if (dev >= DISK_FD0)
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
    if (d < 2)                      /* a diskette drive: DOS's parameter block of it stays, for a volume lock */
        for (u32 i = 0x45; i < 0x49; i++)
            c[i] = peek8(V(cds_lin + d * 0x58 + i));
    c[0] = (u8)('A' + d);
    c[1] = ':';
    c[2] = '\\';
    c[0x43] = 0x00;
    c[0x44] = 0xC0;                 /* valid (physical) and redirected: DOS asks the kernel */
    c[0x49] = c[0x4A] = 0xFF;       /* no start cluster */
    c[0x4F] = 2;                    /* the backslash after "X:" */
    vm_inst_put(cds_lin + d * 0x58, c, sizeof c);
}

/* A volume of a USB disk or a card gets the first drive letter DOS has room for
 * (LASTDRIVE) and does not use, from C: on: a redirected drive, as the
 * kernel's other drives are, in every VM's current directory structure. */
static void own_letter_at(struct vol *v, u32 d);
static void own_letter(struct vol *v)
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
        kprintf("kfs: FAT%u on %s%u: no free drive letter (LASTDRIVE)\n", v->type, disk_kind(v->dev), disk_no(v->dev));
        return;
    }
    own_letter_at(v, d);
    if (kfs_booted)
        drive_changed(d, 0);
}

static void own_letter_at(struct vol *v, u32 d)
{
    cds_new(d);
    v->drive = (u8)d;
    drv_vol[d] = (u8)(v - vols + 1);
    if (v->none)
        kprintf("kfs: %c: is %s%u, %s\n", 'A' + d, disk_kind(v->dev), disk_no(v->dev),
                v->none == VOL_NOMEDIA ? "with no medium in it" : "with no FAT volume on it");
    else
        kprintf("kfs: %c: is FAT%u on %s%u, %u clusters of %u bytes\n", 'A' + d, v->type, disk_kind(v->dev), disk_no(v->dev),
                v->nclus, v->spc * 512);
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

/* a diskette has no partitions */
static void fd_mount(u32 dev)
{
    u32 n = nvols;
    if (!disk_sectors(dev))
        return;
    add_volume(dev, 0, (u32)disk_sectors(dev));
    for (u32 i = 0; i < nvols; i++)
        if (vols[i].dev == dev && !vols[i].dead && (i >= n || vols[i].drive == 0xFF))
            bc_fd_first(dev, vols[i].data);
}

/* The boot sector identifies a candidate, not necessarily the same disk.
 * A directory slot may have been reused, even on the original disk. Only
 * resume files whose entries still agree. Rebuild cluster runs on demand. */
static COLD void resume_files(struct vol *v)
{
    for (u32 i = 0; i < nodes_top; i++) {
        struct fnode *f = &nodes[i];
        if (!f->used)
            continue;
        const struct vol *old = &vols[f->vol];
        if (!old->dead || old->away != v->dev + 1 || old->start != v->start || old->serial != v->serial ||
            !old->bootsum || old->bootsum != v->bootsum || f->pos.sec < v->start ||
            f->pos.sec - v->start >= v->sectors)
            continue;
        struct dirent e;
        if (fat_get_dirent(v, &f->pos, &e) || !e.name[0] || e.attr != f->attr ||
            !mem_same(e.name, f->alias, sizeof f->alias) || dent_clus(&e, v) != f->first ||
            e.size != f->size || e.cdate != f->cdate || e.ctime != f->ctime || e.ctime_ms != f->cms ||
            e.date != f->date || e.time != f->time || node_find((u32)(v - vols), &f->pos))
            continue;
        f->ck = f->cc = f->nrun = 0;
        f->vol = (u8)(v - vols);
    }
}

/* Another disk takes the drive letters. Retain the identity of clean
 * open files until the original disk returns or the caller closes them. */
static COLD void media_change(u32 dev)
{
    u8 let[FAT_MAX_VOL];
    u32 nl = 0, k = 0, open = 0, before[FAT_MAX_VOL] = { 0 };
    for (u32 i = 0; i < nvols; i++) {
        struct vol *v = &vols[i];
        if (v->dev == dev && !v->dead) {
            if (v->drive < 26)
                let[nl++] = v->drive;
            vol_die(v);
            v->away = (u8)(dev + 1);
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
        if (vols[i].dev == dev) {
            if (lost)
                vols[i].away = 0;
            vols[i].dev = DISK_NONE;    /* its number is the new disk's */
        }
    kprintf("kfs: another disk in %s%u: %u files were open, %u sectors not written\n", disk_kind(dev), disk_no(dev), open, lost);
    if (disk_is_fd(dev))
        fd_mount(dev);
    else if (disk_sectors(dev))
        scan_partitions(dev);
    for (u32 pass = 0; pass < 2 && !k; pass++) {
        if (pass)
            add_none(dev);
        for (u32 i = 0; i < nvols; i++)
            if (!before[i] && !vols[i].dead && vols[i].dev == dev && vols[i].drive == 0xFF) {
                if (!vols[i].none)
                    resume_files(&vols[i]);
                if (k < nl)
                    own_letter_at(&vols[i], let[k]);
                else
                    own_letter(&vols[i]);
                k++;
            }
    }
    for (; k < nl; k++)
        cds_clear(let[k]);
}

/* the disk went out of the drive: its files wait for it, unless another
 * one comes */
static void media_out(u32 dev)
{
    for (u32 k = 0; k < nvols; k++)
        if (vols[k].dev == dev && !vols[k].dead)
            vols[k].none = VOL_NOMEDIA;
}

/* A diskette whose boot sector is the one of the disk before may still be
 * another: disks formatted by the dozen have the same. So what the cache
 * knows of the first track, FAT and root directory, has to be there too.
 * trk: the first n sectors as they are on the disk now. */
static int fd_same(u32 dev, const u8 *trk, u32 n)
{
    struct vol *v = NULL;
    for (u32 i = 0; i < nvols; i++)
        if (vols[i].dev == dev && !vols[i].dead)
            v = &vols[i];
    if (!v || v->none == VOL_NOFAT || !v->bootsum || fat_bootsum(trk) != v->bootsum)
        return 0;
    for (u32 s = 1; s < n; s++) {
        struct bcb *b = bc_find(dev, s);
        int same = !b || b->dirty || mem_same(b->data, trk + s * 512, 512);
        bc_put(b);
        if (!same)
            return 0;
    }
    return 1;
}

/* The same disk, perhaps written to elsewhere, and no file of it is open:
 * read afresh. The programs' current directories stay. */
static void fd_again(u32 dev)
{
    struct vol *v = vols;
    while (v->dev != dev || v->dead)
        v++;
    struct vol keep = *v;
    bc_drop(dev);
    if (fat_mount(dev, 0, (u32)disk_sectors(dev), v)) {
        *v = keep;
        media_change(dev);
        return;
    }
    v->drive = keep.drive;
    v->rm = 1;
    v->gen = keep.gen;
}

/* the controller does not answer: DOS and the BIOS have the drive again */
static COLD void fd_give_up(void)
{
    for (u32 i = 0; i < nvols; i++)
        if (disk_is_fd(vols[i].dev) && !vols[i].dead && vols[i].drive < 2) {
            kprintf("kfs: %c: goes back to DOS\n", 'A' + vols[i].drive);
            cds_flag(vols[i].drive, 0);
            vol_die(&vols[i]);
        }
}

/* media_look for a diskette drive. In a probe (kio.c) the first track is
 * read in the background, and the volume changes once it is there: the
 * probe goes on with the disk that is in. */
#define FD_LOOK 8                   /* sectors: every format has as many in a track */
static void fd_look(u32 dev)
{
    static u8 trk[FD_LOOK * 512];
    u32 i = dev - DISK_FD0;
    if (bc_busy() || !kfs_on)
        return;
    int m = fdc_check(i);
    if (!m)
        return;
    u8 probing = kio_probing;
    if (m == 1) {
        if (probing && !kio_has(dev, 0, FD_LOOK)) {
            kio_miss(dev, 0, FD_LOOK);
            return;
        }
        kio_probing = 0;
        int k = disk_rw(dev, 0, FD_LOOK, trk, 0);
        if (fdc_dead()) {
            fd_give_up();
            goto done;
        }
        m = k && fdc_empty(i) ? 2 : k && fdc_lent() ? 3 : k ? 4 : 1;
    }
    if (m == 2)
        media_out(dev);
    else if (m == 1 && fd_same(dev, trk, FD_LOOK)) {
        u32 open = 0;
        fdc_accept(i);
        for (u32 k = 0; k < nvols; k++)
            if (vols[k].dev == dev && !vols[k].dead) {
                vols[k].none = 0;
                open |= (u32)vol_open_files(k);
            }
        sync_all();
        if (open || bc_fd_dirty(dev))
            bc_fd_finish(dev);
        else
            fd_again(dev);
    } else if (m != 3) {
        fdc_accept(i);
        media_change(dev);
    }
done:
    kio_probing = probing;
}

/* kfs_timer: changes could not be written because the disk was taken out.
 * Is it in again? Asked in the background for a minute, after that only
 * when a program uses the drive. Another disk stays unlooked at. */
#define FD_ASK_MS 3000              /* our choice */
void kfs_fd_wait(void)
{
    static u32 at, first[FDD_MAX];
    if (kio_probing || bc_busy() || !fdc_idle() || vtd_ms_seen() - at < 100)
        return;
    at = vtd_ms_seen();
    for (u32 i = 0; i < FDD_MAX; i++) {
        u32 dev = DISK_FD0 + i;
        static u32 asked;
        if (!bc_fd_dirty(dev) || !fdc_check(i)) {
            first[i] = 0;
            continue;
        }
        if (!first[i])
            first[i] = at | 1;
        struct kio_run keep = kio_missing;
        const u8 *trk;
        if (kio_has(dev, 0, FD_LOOK) && (trk = kio_sector(dev, 0)) && fd_same(dev, trk, FD_LOOK))
            fd_look(dev);
        else if (at - first[i] < 60000 && at - asked >= FD_ASK_MS) {
            asked = at;
            kio_probe_begin();
            kio_miss(dev, 0, FD_LOOK);
            kio_fetch();
        }
        kio_missing = keep;
    }
}

/* A program or the BIOS gets the controller: what is changed goes out
 * first, so that it finds the disk as DOS would have left it */
void kfs_fd_leave(void)
{
    if (!kfs_on)
        return;
    sync_all();
    for (u32 i = 0; i < FDD_MAX; i++)
        if (bc_fd_dirty(DISK_FD0 + i))
            bc_flush((int)(DISK_FD0 + i));
}

#define MEDIA_MS 250                /* asked after this long without a command: no hand is faster */

static void media_look(u32 dev)
{
    if (disk_is_fd(dev)) {
        fd_look(dev);
        return;
    }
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
        media_out(dev);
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

/* A read or write through an old handle may be the first use after a
 * swap. media_look can detach f or attach it to a freshly mounted volume. */
COLD int file_media(const struct fnode *f)
{
    const struct vol *v = &vols[f->vol];
    if (v->away || !v->dead)
        media_look(v->away ? (u32)v->away - 1 : v->dev);
    v = &vols[f->vol];
    return v->dead || v->none ? E_NOTREADY : 0;
}

void kfs_disk_added(u32 dev)
{
    if (!kfs_on) {
        usb_boot_disks |= 1u << (dev - DISK_USB0);
        return;
    }
    if (dev >= DISK_USB0)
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
                own_letter(&vols[i]);
                k++;
            }
        if (k || dev < DISK_USB0 || !usbmsd_removable(dev - DISK_USB0))
            break;
        add_none(dev);
    }
}

void kfs_disk_gone(u32 dev)
{
    if (dev >= DISK_USB0)
        usb_boot_disks &= ~(1u << (dev - DISK_USB0));
    for (u32 i = 0; i < nvols; i++) {
        struct vol *v = &vols[i];
        if (v->away == dev + 1)
            v->away = 0;            /* the drive itself went away */
        if (v->dev != dev || v->dead)
            continue;
        if (v->drive < 26) {
            cds_clear(v->drive);
            drive_changed(v->drive, 1);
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
INIT int kfs_fsd_usb(u32 dev)
{
    for (u32 i = 0; i < nfsd; i++)
        if (fsd_left[i].dev == dev && dev >= DISK_USB0)
            return fsd_left[i].letter;
    return -1;
}

/* A removable disk left to a driver, about to be mounted: where the FAT
 * volume of the medium that is in starts, what it is. Without one: 0,
 * a type of 0 and all the sectors there are. */
COLD u32 kfs_fsd_medium(u32 letter)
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

INIT int kfs_fsd_part(u32 dev, u32 start)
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

static INIT u32 letters_of(const char *s)
{
    u32 m = 0;
    for (; s && *s; s++) {
        u8 c = (u8)(*s | 0x20);
        if (c >= 'd' && c <= 'z')   /* not A:, B: or the boot drive C: */
            m |= 1u << (c - 'a');
    }
    return m;
}

/* A: and B: are the kernel's: what is in them is looked at when a program
 * asks for it */
static INIT void fd_letters(void)
{
    for (u32 i = 0; i < FDD_MAX; i++) {
        u32 c = cds_lin + i * 0x58;
        if (!(fdc_drives >> i & 1) || (peek16(V(c + 0x43)) & 0xF000) != 0x4000)
            continue;
        struct vol *v = vol_slot();
        if (!v)
            return;
        add_none(DISK_FD0 + i);
        v->drive = (u8)i;
        drv_vol[i] = (u8)(v - vols + 1);
        poke16(V(c + 0x43), (u16)(peek16(V(c + 0x43)) | 0x8000));
    }
}

INIT void kfs_init(void)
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
    kfs_clock_reset();
    ata_init();
    if (!ata_count && !usb_nhc)
        return;
    fdc_init();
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
            ata_leave(ata[i].io != 0x1F0);
        }
    }
    /* The BIOS disk may be a CD the machine started from (El Torito): the
     * BIOS then reads the CD-ROM drive, on the channel it shares with a disk */
    for (u32 ch = 0; ch < 2 && unmatched_bios; ch++)
        if (ata_shared(ch)) {
            kprintf("kfs: a BIOS disk is none of ours: channel %u, with a CD-ROM drive, stays with the BIOS\n", ch);
            ata_leave(ch);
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
    u16 co = peek16(V(lol() + 0x16)), cs = peek16(V(lol() + 0x18));
    ncds = peek8(V(lol() + 0x21));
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
                    'A' + hit, v->type, disk_kind(v->dev), disk_no(v->dev), v->start);
            v->dead = 1;
            v->drive = 0xFF;
            continue;
        }
        v->drive = (u8)hit;
        drv_vol[hit] = (u8)(i + 1);
        poke16(V(c + 0x43), (u16)(fl | 0x8000));    /* redirected: DOS asks us (INT 2Fh AH=11h) */
        kprintf("kfs: %c: is FAT%u on %s%u at sector %u, %u clusters of %u bytes\n", 'A' + hit, v->type,
                disk_kind(v->dev), disk_no(v->dev), v->start, v->nclus, v->spc * 512);
    }
    kfs_on = 1;
    for (u32 i = 0; i < nvols; i++)
        if (vols[i].dev >= DISK_USB0 && vols[i].drive == 0xFF && !vols[i].dead)
            own_letter(&vols[i]);      /* not a DOS drive yet: a letter of its own */
    fd_letters();
    kfs_booted = 1;
    pccard_init();                  /* cards that are in get their letters before the CD-ROM drives */
    kfs_disk_hooks();
    kprintf("kfs: disk cache up to %u KiB\n", bc_kb);
}
