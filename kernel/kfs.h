/* SPDX-License-Identifier: GPL-2.0-or-later
 * The kernel's own disks: ATA driver, block cache, FAT file system and the
 * glue to DOS and Win32 (docs/cleanroom/disk.md). */
#ifndef KFS_H
#define KFS_H
#include "types.h"

/* ata.c */
#define ATA_MAX 4
struct ata_dev {
    u16 io, ctl;
    u8 slave, lba, lba48, bios;     /* bios: the BIOS unit (80h..), 0 if none */
    u32 cyls, heads, spt;           /* the geometry the drive uses for CHS */
    u64 sectors;
    u32 ops, errors;
    u16 bm;                         /* bus master registers of the channel, 0 if none */
    u8 mult, dma;                   /* sectors per DRQ block (READ/WRITE MULTIPLE), DMA on */
    u8 io32;                        /* the data register takes 32 bits at a time */
    u8 card;                        /* in a PC Card socket: it may go at any time (sectors is 0 then) */
    u8 fc;                          /* IDENTIFY says it has FLUSH CACHE: an error of it is a real one */
    u16 flushes;                    /* FLUSH CACHE commands begun */
    char model[41];
    u16 id[256];                    /* IDENTIFY DEVICE, as the drive answered at the start */
};
extern struct ata_dev ata[ATA_MAX];
extern u32 ata_count;
extern u32 ata_atapi;                /* bit n: channel n has an ATAPI device */
void ata_init(void);
int ata_rw(u32 dev, u64 lba, u32 n, void *buf, int write);
int ata_pass(u32 dev, u8 *regs, u32 n, void *buf, int write);   /* a program's command (SMART), ata.c */
int ata_flush(u32 dev);              /* 0, or -1: the drive reported an error */
int ata_write_async(u32 dev, u64 lba, u32 n, const void *buf);  /* 0 started, 1 not: write it yourself */
int ata_flush_async(u32 dev);       /* 0 started (bc_flush_failed tells an error), 1 not */
int ata_read_async(u32 dev, u64 lba, u32 n, void *buf);  /* 0 started (kio_ended), -1 not */
int ata_panic_write(u32 dev, u32 lba, u32 n, const void *buf);   /* panic(): by polling, whatever the disk was doing */
/* Our choice: who waits longer than this for a drive with nothing else to
 * run spins instead of halting. In an emulator that lets the clock jump
 * over a HLT (QEMU's -icount sleep=off) the drive's time-out would else
 * pass before the host has read the sectors. */
#define ATA_REST_MS 1000
int ata_idle(void);                 /* no request goes */
int ata_flushing(u32 dev);          /* its FLUSH CACHE goes */
void ata_watch(void);               /* kfs_timer: a background request whose interrupt was lost, or a dead drive */
int ata_spin(u32 ms);               /* kio.c: the background request ended within ms */
int ata_sync_busy(void);            /* a request the kernel waits for goes (not a background one) */
void ata_quiesce(void);             /* the background request (if one goes) ends first */
void ata_irq_start(void);           /* IRQ 14/15 become the kernel's (kfs_init) */
int ata_shared(u32 ch);             /* channel ch has a disk and a CD-ROM drive, both ours */
void ata_leave(u32 ch);             /* channel ch stays with the BIOS (kfsvol.c) */
void ata_irq_give(u32 ch);          /* Windows 98's port driver takes channel ch (ios.c) */
extern u32 ata_read_at;

/* ATAPI CD-ROM drives (ata.c): those on a channel without disks */
#define ATAPI_MAX 2
struct atapi_dev {
    u16 io, ctl;
    u8 slave, taken;                /* taken: Windows 98's port driver has the channel */
    u8 changed;                     /* a new disc since IOS last asked (sense UNIT ATTENTION) */
    u32 blocks;                     /* the disc's capacity, 0 if not known (no disc) */
    char model[41];
    u16 id[256];                    /* IDENTIFY PACKET DEVICE, as the drive answered at the start */
};
extern struct atapi_dev atapi[ATAPI_MAX];
extern u32 atapi_count;
/* 0, or the sense key << 16 | ASC << 8 | ASCQ (2 = not ready, 6 = the disc changed) */
u32 atapi_read(u32 i, u32 lba, u32 n, void *buf);   /* n 2048-byte blocks */
u32 atapi_audio(u32 i, const u8 *cdb, void *buf, u32 len);   /* CD audio commands (ata.c) */
u32 atapi_toc(u32 i, void *buf, u32 len);   /* READ TOC, MSF (format 0) */
u32 atapi_ready(u32 i);             /* TEST UNIT READY, and the capacity then */
int atapi_pass(u32 i, u8 *regs, u32 n, void *buf, int write);    /* a program's command, as ata_pass */
int atapi_read_async(u32 i, u32 lba, u32 n, void *buf);  /* 0 started (kio_ended), -1 not */

/* the kernel's disks: ata[] numbers 0..ATA_MAX-1 (a disk on a PC Card has
 * one after the fixed disks'), then USB mass storage
 * (usbmsd.c) from DISK_USB0 */
#define USBD_MAX 4
#define DISK_USB0 ATA_MAX
#define DISK_MAX (ATA_MAX + USBD_MAX)
/* then volumes that IOS serves to the kernel's FAT driver for IFSMgr
 * (fatfsd.c): sector 0 is the partition's first */
#define DISK_IOS0 DISK_MAX
#define IOSDISK_MAX 8
/* then the diskette drives A: and B: (fdc.c) */
#define DISK_FD0 (DISK_IOS0 + IOSDISK_MAX)
#define FDD_MAX 2
static inline int disk_is_fd(u32 dev) { return dev - DISK_FD0 < FDD_MAX; }
#define DISK_NONE (DISK_FD0 + FDD_MAX)  /* the disk of a volume whose medium was taken out: no sectors */
/* the volumes of the kernel's ISO 9660 driver (isofs.c, ifs.h), read only:
 * their files' pages (fmap.c) come through the cache, in 512-byte sectors */
#define DISK_CD0 (DISK_NONE + 1)
int cddisk_probe(u32 dev, u32 lba, u32 n);  /* bcache.c: 0 the sectors are there, -1 to be read first (kio.c) */
u64 iosdisk_sectors(u32 dev);
int iosdisk_rw(u32 dev, u64 lba, u32 n, void *buf, int write);
u64 disk_sectors(u32 dev);
int disk_rw(u32 dev, u64 lba, u32 n, void *buf, int write);
int iosdisk_flush(u32 dev);
int disk_flush(u32 dev);            /* the drive's own cache onto the medium: 0 (also without such a command) or -1 */
int usbmsd_rw(u32 i, u64 lba, u32 n, void *buf, int write);
int usbmsd_flush(u32 i);            /* SYNCHRONIZE CACHE: 0 or -1 */
u32 usbmsd_quiet(u32 i);            /* ms since the last write to it */
u64 usbmsd_sectors(u32 i);
int usbmsd_removable(u32 i);        /* its medium can be changed */
const char *usbmsd_name(u32 i);
int usbmsd_changed(u32 i);          /* no transfers until usbmsd_ready was asked */
int usbmsd_ready(u32 i);            /* 0 the same medium, 1 a new one (said once), 2 none, -1 no answer */
u32 usbmsd_seen(u32 i);             /* vtd_ms of the last command that went well */
void kfs_disk_added(u32 dev);       /* a USB disk or a card came: its FAT volumes get drive letters */
void kfs_disk_gone(u32 dev);        /* it went: its letters go, its cached sectors are dropped */
int kfs_disk_busy(u32 dev);         /* a file of a volume of a gone disk is still open */

/* fdc.c: diskette drives (i: 0 A:, 1 B:) */
extern u32 fdc_drives;              /* bit per drive the kernel serves */
void fdc_init(void);
int fdc_rw(u32 i, u32 lba, u32 n, void *buf, int write);    /* the kernel waits: 0 or -1 */
int fdc_start(u32 i, u32 lba, u32 n, void *buf, int write); /* in the background: 0 it goes (kio_fd_ended, bc_fd_done), -1 not now */
int fdc_idle(void);
void fdc_quiesce(void);
void fdc_tick(int in_cache);        /* the clock's part; in_cache: the cache may not be touched */
u32 fdc_sectors(u32 i);             /* 0 without a disk that can be read */
int fdc_protected(u32 i);
int fdc_empty(u32 i);               /* there was no disk in it when it was asked last */
int fdc_dead(void);                 /* the controller does not answer */
int fdc_check(u32 i);               /* 0 the same disk, 1 perhaps another one: read sector 0, 2 none */
void fdc_accept(u32 i);             /* sector 0 was read and it is known which one */
int fdc_lend(u32 i);                /* INT 13h: the BIOS's until fdc_back; 1: another disk than it knows */
int fdc_lent(void);                 /* a program or the BIOS has the controller */
void fdc_back(int touched);         /* touched: a disk may have been changed or written to */
void kfs_fd_wait(void);             /* kfs_timer: is the disk back that changes wait for? */
void kfs_fd_leave(void);            /* kfsvol.c: a program takes the controller: what is changed goes out */

/* bcache.c: 512-byte sectors of the disks */
struct bcb {
    u32 dev, lba;
    u8 *data;
    u16 pin;
    u8 dirty, xfree;                /* 1, or DIRTY_BIG; xfree: borrowed and clean (bcache.c) */
    u32 hnext;                      /* hash chain: index + 1 */
    u32 prev, next;                 /* LRU list: index + 1 */
    u32 hold;                       /* bc_hold */
} __attribute__((aligned(32)));        /* 32 bytes: an index is a shift, and none crosses a page */
void bc_init(void);
struct bcb *bc_get(u32 dev, u32 lba, u32 ahead);   /* pinned; NULL on a read error */
int bc_cached(u32 dev, u32 lba);
struct bcb *bc_new(u32 dev, u32 lba);              /* pinned, contents not read (to be overwritten) */
struct bcb *bc_find(u32 dev, u32 lba);             /* pinned; NULL when it is not in the cache */
const u8 *bc_panic_find(u32 dev, u32 lba);         /* for klog.c at a panic */
struct bcb *bc_new_table(u32 dev, u32 lba);        /* as bc_new for one that bc_find does not find, never in borrowed memory */
void bc_put(struct bcb *b);
void bc_dirty(struct bcb *b);
int bc_hold(u32 dev, u32 lba);                     /* stays in the cache until bc_unhold; 0 or -1 */
void bc_unhold(u32 dev, u32 lba);
void bc_hint(u32 sectors);                         /* the program's whole transfer, while a part of it runs */
void bc_others(int computes);         /* the next write is a thread's, and another one computes */
int bc_past(u32 sectors);                          /* such a part of a write goes past the cache */
u32 bc_mark(void);                                 /* more changes than this: the writer waits */
int bc_over(u32 n);                 /* n more would be more than that */
int bc_held(void);                                 /* kfs_timer: programs read, the write-back waits */
void bc_give_back(void);                           /* kfs_timer: borrowed memory nobody writes to any more */
extern u32 bc_direct;                              /* sectors that did, writing */
void bc_idle(void);                                /* kfs_timer: FLUSH CACHE after direct writes */
int bc_read(u32 dev, u32 lba, u32 n, void *dst);   /* 0 or -1 */
int bc_write(u32 dev, u32 lba, u32 n, const void *src);
u32 bc_flush_errors(int dev);                      /* -1: all devices, one bit per failed disk */
int bc_flush(int dev);                             /* -1: all devices; 0 or -1 */
/* a commit in the background: its state is a number the caller keeps */
#define BC_COMMIT 0x80000000u
#define BC_COMMIT_DEV(state) ((state) >> 28 & 3)
enum { BC_OLD_WAY = -2, BC_FAILED = -1, BC_DONE = 0, BC_WAIT = 1 };
u32 bc_commit_begin(u32 dev);                      /* 0: only bc_flush can do it */
int bc_commit_step(u32 *state);                    /* BC_WAIT: again when a request ended */
/* the same for a disk that only the kernel itself can write to (USB, IOS):
 * the writing in parts */
#define BC_PARTS 0x08000000u
#define BC_PARTS_DEV(state) ((state) >> 20 & 31)
u32 bc_parts_begin(u32 dev);                       /* 0: only bc_flush can do it */
int bc_parts_step(u32 state, u32 max);             /* BC_WAIT: again when others have run */
void bc_drain_tick(void);                          /* kfs_timer: a part, where bc_pump cannot */
u32 bc_drain(u32 max, u32 max_ms);                 /* a part of the write-back: sectors written */
u32 bc_capacity(void);                             /* sectors the cache can hold */
void bc_forget(u32 dev, u32 lba, u32 n);           /* drop clean copies (after a write past the cache) */
u32 bc_drop(u32 dev);                              /* every sector of a disk that went: how many were not written */
/* the sectors a disk is still owed, while another one is in its drive */
struct bc_kept { struct bc_kept *next; u32 lba, dirty; u8 data[512]; };
#define BC_KNOWN 8                                 /* so many it is known again by */
struct bc_kept *bc_keep(u32 dev, u32 first, u32 *owed);    /* NULL: nothing, or no memory (*owed 0) */
void bc_kept_free(struct bc_kept *k);
u32 bc_unkeep(u32 dev, struct bc_kept *k);
u32 bc_owed(u32 dev);
u32 bc_dirty_count(void);
u32 bc_dirty_age(void);                            /* ms since the oldest unwritten change */
int bc_pump(void);                                 /* kfs_timer: background write-back; 0 if it cannot */
void bc_write_next(void);                          /* ata.c: a background request ended (a VM was interrupted) */
void bc_write_done(int result, u32 dev);           /* ata.c: the end of a background write */
/* diskettes: their changes go to the disk by themselves, a track at a time */
int bc_fd_pump(void);                              /* the next part: 1 one goes, 0 nothing to write or not now */
void bc_fd_finish(u32 dev);                        /* an operation is complete: all of it goes out now */
void bc_fd_first(u32 dev, u32 lba);                /* the first data sector */
void bc_fd_done(int result);                       /* fdc.c: a part ended */
u32 bc_fd_dirty(u32 dev);                          /* sectors that are not on the disk yet */
u32 bc_fd_failures(u32 dev);                       /* counts the parts that failed */
u32 bc_fd_mark(void);                              /* so many may wait */
void bc_flush_failed(u32 dev);                     /* ata.c: a background FLUSH CACHE ended with an error */
int bc_write_out(u32 dev);                         /* a disk's changes to its drive, no FLUSH CACHE yet: 0 or -1 */
void bc_usb_idle(void);                            /* kfs_timer: FLUSH CACHE of USB disks not written to any more */
int bc_flush_drive(u32 dev);                       /* FLUSH CACHE if one is due: 0 or -1 */
void bc_wrote(u32 dev);                            /* written past the cache: a FLUSH CACHE is due */
extern u32 bc_hits, bc_misses, bc_kb;

/* fat.c */
#define FAT_MAX_VOL 12
struct vol {
    u32 dev, start, sectors;        /* partition: first sector, size */
    u8 type;                        /* 12, 16, 32 */
    u8 drive;                       /* DOS drive number, 0 = A: */
    u8 media;
    u32 spc, shift;                 /* sectors per cluster, log2 */
    u32 fat, fatsz, nfats;          /* first FAT sector (absolute), sectors per FAT */
    u32 root, rootn;                /* FAT12/16 root: first sector (absolute), entries */
    u32 rootclus;                   /* FAT32 */
    u32 data, nclus;                /* first data sector (absolute); clusters (2..nclus+1) */
    u32 fsinfo;                     /* FAT32 FSInfo sector (absolute), 0 if none */
    u32 freec, hint;                /* free clusters (~0: not counted yet), where to look */
    u32 serial;
    u8 fsinfo_dirty, mirror;
    u8 locked;                      /* volume locks held by a DOS program: DOS has it */
    u8 remount;                     /* unlocked: back to the kernel when DOS lets go */
    u8 dead;                        /* its disk went: the slot is free once no file of it is open */
    u8 rm;                          /* on a removable medium (kfs_vol looks at it) */
    u8 none;                        /* VOL_...: a drive letter without a volume for now */
    u8 gen;                         /* another number for every mount */
    u32 died;                       /* vtd_ms when it went */
    u32 bootsum;                    /* fat_bootsum of its boot sector: is it the same disk? */
    char label[11];                 /* its name as last seen, to ask for the disk by */
    u8 kept;                        /* dead, but wanted back: kfskept.c's number + 1 */
    u8 was;                         /* its drive before that */
    u8 refused;                     /* the user was asked for the disk and does not have it */
};
#define VOL_NOMEDIA 1
#define VOL_NOFAT 2
extern struct vol vols[FAT_MAX_VOL];
extern u32 nvols;
int fat_mount(u32 dev, u32 start, u32 sectors, struct vol *v);
u32 fat_free(struct vol *v);
int fat_count_free(struct vol *v, u32 max_ms);
u32 fat_bootsum(const u8 *sector);
void fat_walk_forget(void);

/* a directory entry's place */
struct dpos {
    u32 clus;                       /* directory's first cluster; 0 = FAT12/16 root */
    u32 idx;                        /* entry number in the directory */
    u32 sec;                        /* absolute sector of the entry */
    u32 off;                        /* byte offset in that sector */
    u32 lfn;                        /* entry number where its long name entries start (= idx if none) */
};
struct dirent {
    u8 name[11];
    u8 attr, nt, ctime_ms;
    u16 ctime, cdate, adate, hi;
    u16 time, date, lo;
    u32 size;
};                                  /* 32 bytes, every field at its natural alignment */
_Static_assert(sizeof(struct dirent) == 32, "directory entry");
#define A_RO 0x01
#define A_HID 0x02
#define A_SYS 0x04
#define A_VOL 0x08
#define A_DIR 0x10
#define A_ARC 0x20
#define A_LFN 0x0F

/* DOS error codes, as INT 21h returns them */
#define E_BADFN 1
#define E_FNF 2
#define E_PNF 3
#define E_MANY 4
#define E_ACC 5
#define E_HANDLE 6
#define E_MEM 8
#define E_DRIVE 0x0F
#define E_BADDATA 0x0D
#define E_CURDIR 0x10
#define E_NOMORE 0x12
#define E_WRPROT 0x13
#define E_NOTREADY 0x15
#define E_READ 0x1E
#define E_GEN 0x1F
#define E_SHARE 0x20
#define E_LOCK 0x21                   /* another program locked these bytes */
#define E_FULL 0x27
#define E_DIRFULL 0x52             /* no room for a directory entry: ERROR_CANNOT_MAKE */
#define E_EXISTS 0x50
#define E_NAME 0x7B                 /* Win32 ERROR_INVALID_NAME: never seen by DOS */

static inline u32 dent_clus(const struct dirent *d, const struct vol *v)
{
    return d->lo | (v->type == 32 ? (u32)d->hi << 16 : 0);
}

static inline void dent_set_clus(struct dirent *d, const struct vol *v, u32 clus)
{
    d->lo = (u16)clus;
    d->hi = v->type == 32 ? (u16)(clus >> 16) : 0;
}

/* the parts of a path: up to 32 components of 11 bytes (FCB form) */
#define KFS_DEPTH 32
struct path {
    u32 n;
    u8 c[KFS_DEPTH][11];
};
int fat_parse(const char *s, struct path *p, int wild);   /* s after "X:\" */
int fat_walk(struct vol *v, const struct path *p, u32 depth, u32 *clus);  /* directory of depth components */
int fat_lookup(struct vol *v, u32 dir, const u8 *name, struct dirent *e, struct dpos *pos);
extern const u8 fat_any[12];                /* a pattern every name matches */
void fat_label(struct vol *v, u8 *label);
static inline int fat_match(const u8 *pat, const u8 *name, u32 n)
{
    for (u32 i = 0; i < n; i++)
        if (pat[i] != '?' && pat[i] != name[i])
            return 0;
    return 1;
}

/* DOS's rule for which entries a search with attribute attr returns */
static inline int fat_attr_ok(u32 a, u8 want)
{
    if (want == A_VOL)
        return (a & A_VOL) != 0;
    if (a & A_VOL)
        return 0;
    return !(a & ~want & (A_HID | A_SYS | A_DIR));
}

int fat_dir_next(struct vol *v, u32 dir, u32 *idx, const u8 *pat, u8 attr, struct dirent *e, struct dpos *pos);
/* a long file name, UCS-2, as KERNEL32 hands it over (vendor API 421h,
 * 428h, 429h) */
struct lname {
    u16 n;                          /* characters, 1..255 */
    u16 c[255];
};
int fat_exact_alias(const u8 *name, const struct lname *ln);
int fat_long_name(struct vol *v, const struct dpos *pos, const struct dirent *e, struct lname *ln);
/* tail: the 8.3 name gets a numeric tail (a long name's, unless the name itself is free) */
int fat_create(struct vol *v, u32 dir, const u8 *name, const struct lname *ln, u8 attr, u32 clus,
               struct dirent *e, struct dpos *pos, int tail);
int fat_mkdir(struct vol *v, u32 dir, const u8 *name, const struct lname *ln, int tail);
int fat_recase(struct vol *v, const struct dpos *pos, const struct dirent *e, const struct lname *ln);
int fat_rename(struct vol *v, u32 sdir, const u8 *sname, u32 ddir, const u8 *dname, const struct lname *ln,
               int tail);
int fat_put_dirent(struct vol *v, const struct dpos *pos, const struct dirent *e);
int fat_get_dirent(struct vol *v, const struct dpos *pos, struct dirent *e);
int fat_unlink(struct vol *v, const struct dpos *pos, int free_chain);
int fat_rmdir(struct vol *v, u32 dir, const u8 *name);
#define FAT_NOREAD 0x0FFFFFFE       /* fat_get: the FAT could not be read (fat_is_eoc is true for it) */
u32 fat_get(struct vol *v, u32 c);
int fat_set(struct vol *v, u32 c, u32 val);
void fat_chain_ahead(struct vol *v, u32 c);              /* kio.c's probes: what freeing the chain will read */
void fat_alloc_ahead(struct vol *v, u32 prev, u32 want); /* the same for want more clusters */
int fat_free_chain(struct vol *v, u32 c);
u32 fat_alloc_run(struct vol *v, u32 prev, u32 want, u32 *got);  /* up to want clusters in a row */
int fat_is_eoc(const struct vol *v, u32 c);
u32 fat_sector(const struct vol *v, u32 clus);
void fat_stamp(u16 *date, u16 *time);
u32 dos_now(u32 ahead, u32 *hund);          /* clock.c: date << 16 | time */
u64 div32(u64 n, u32 d, u32 *rem);
int fat_wild(const u8 *pat);
int fat_flush_info(struct vol *v);

/* kfs.c */
void kfs_init(void);
void kfs_v86_reserve(void);         /* global V86 data while it can be had (MSCDEX header) */
void kfs_timer(void);
struct regs;
int kfs_int2f(struct regs *r);
int kfs_int21(struct regs *r);
void kfs_vendor_call(struct regs *r);
void kfs_client_gone(void);
void *kfs_kopen(const char *full, int create);  /* the kernel's own files (dpmi.c) */
int kfs_kio(void *h, u32 pos, void *buf, u32 n, int write);
void kfs_kclose(void *h);
void kfs_kdelete(const char *full);
struct swext { u32 fsec, lba, n; };         /* a run of the swap file: file sector, disk sector, count */
const struct swext *swext_at(const struct swext *e, u32 n, u32 fsec);  /* the run with file sector fsec (n > 0) */
int kfs_swapfile(const char *full, u32 bytes, u32 *dev, u32 *vol, struct swext *ext, u32 max, u32 *n);
int kfs_swapfile_runs(const char *full, int settled, struct swext *ext, u32 max, u32 *n);  /* after it grew */
u32 kfs_commit_begin(u32 vi);              /* bc_commit_begin for all that is changed on volume vi */
int kfs_fixedfile(const char *full, u8 attr, u32 bytes, u32 *dev, u32 *vol, struct swext *ext, u32 max, u32 *n);
int kfs_vol_ours(u32 vi);
u64 kfs_free_bytes(u32 drive);
int kfs_count_free(u32 drive, u32 max_ms);
void kfs_swapfile_ahead(const char *full, u32 bytes);  /* a probe (kio.c): what the next one reads */
u32 kfs_clock_ms(u32 *ms);                 /* the same, and the milliseconds */
u32 kfs_clock_now(void);                   /* the file system's time: seconds since 1980 */
u32 kfs_clock_reset(void);                 /* the clock from the RTC again (after sleeping): seconds since 1980 */
void kfs_flush(void);                       /* the cache onto the disks */
struct vol *kfs_vol(u32 drive);                   /* NULL if DOS has it */
int kfs_none_err(const struct vol *v);            /* why v->none: not ready, or general failure */
/* Swap and the log use raw ATA sectors, of a disk that stays. Check before even making a name. */
static inline int kfs_ata_drive(u32 drive)
{
    struct vol *v = kfs_vol(drive);
    return v && v->dev < ATA_MAX && !ata[v->dev].card;
}
u32 kfs_dos_letters(void);                  /* drive letters DOS uses or has no room for */
u32 kfs_dos_dpb(void);                      /* DOS's first drive parameter block, linear (ifsmgr.c) */
int kfs_cds_claim(u32 d);                   /* a redirected drive in DOS's table (ifsmgr.c) */
u32 kfs_fsd_sectors(u32 drive, u32 start);
u32 kfs_fsd_type(u32 drive);
void kfs_codepage(void);
u32 kfs_fsd_serial(u32 drive);
int kfs_fsd_usb(u32 dev);
u32 kfs_fsd_medium(u32 letter);
int kfs_fsd_part(u32 dev, u32 start);       /* DOS's letter of a FAT partition left to an FSD, else -1 */
void *kfs_r0_open(const char *full, u32 mode, u32 action, u32 attr, u32 *taken, int *err);
int kfs_r0_rw(void *h, u32 pos, void *buf, u32 n, int write, u32 *done);
u32 kfs_r0_size(void *h);
/* kfs.c for fmap.c: the files pages come from */
void *kfs_handle_node(u32 h);               /* the client's handle's node, with a reference; NULL if none */
void kfs_node_ref(void *n);
void kfs_node_release(void *n);
void kfs_node_flags(void *n, int image, int mapped);
u32 kfs_node_size(void *n);
int kfs_node_readable(void *n);
struct fnode;                       /* a file, kfsint.h */
int kfs_node_range(void *n, u32 pos, u32 len);  /* locked bytes among these */
void kfs_range_call(struct regs *r);
void kept_vendor_call(struct regs *r);      /* kfskept.c */
/* the program that locks ranges of files, IFSMgr's ir_pid: a DOS VM (its
 * number + 1) or a Win32 process (its address space) */
#define RANGE_W32 0x10000
u32 range_win32(void);                      /* the running Win32 process */
u32 range_dos(void);                        /* the running DOS VM */
void range_services(u32 *tab);              /* IFSMgr's services for the ranges of an FSD's files */
int kfs_node_runs(void *n, struct swext *ext, u32 max, u32 *cnt, u32 *dev);
void fmap_file_changed(void *n);            /* fmap.c: a file pages come from was written */
int bc_busy(void);                          /* bcache.c: inside a call of the cache */
/* kfs.c for fatfsd.c: the FAT code's nodes on a volume of IFSMgr's */
void kfs_fsd_again(u32 vi);
int kfs_fsd_mount(u32 dev, u32 sectors, int removable);    /* the volume's slot in vols[], -1 if not FAT */
void kfs_fsd_unmount(u32 vi);
int kfs_node_available(void);                /* before creating a new file */
void *kfs_fsd_node(u32 vi, const struct dpos *p, const struct dirent *e);   /* with a reference */
int kfs_fsd_open_at(u32 vi, const struct dpos *p);
void kfs_fsd_put(void *n);
void kfs_fsd_used(void *n);         /* a program closes it (node_used) */
/* an open of what is at p (node_open): 0 and the node. A program's is counted;
 * who: ifs.h */
int kfs_fsd_open(u32 vi, const struct dpos *p, const struct dirent *e, u32 mode, u32 action, u8 attr, int who,
                 void **n, u32 *taken);
void kfs_fsd_count(void *n, u32 mode, int by);      /* a program opened (1) or closed (-1) it */
void kfs_fsd_entry(u32 vi, const struct dpos *p, struct dirent *e);     /* e as the open file has it now */
int kfs_fsd_lock(void *n, u32 file, u32 who, u32 lo, u32 len, u32 how);
int kfs_fsd_unlock(void *n, u32 file, u32 who, u32 lo, u32 len);
void kfs_fsd_unlock_all(void *n, u32 file, u32 who);
int kfs_fsd_range(void *n, u32 file, u32 who, u32 pos, u32 len, int write);     /* a transfer: E_LOCK or 0 */
int kfs_fsd_read(void *n, u32 pos, void *buf, u32 len, u32 *done);
int kfs_fsd_write(void *n, u32 pos, const void *buf, u32 len, u32 *done);
int kfs_fsd_trunc(void *n, u32 size);
void kfs_fsd_info(void *n, struct dirent *e);    /* the size, times and attributes as they are now */
int kfs_fsd_set_time(void *n, u32 which, u32 datetime, u32 ms);  /* node_set_time */
void kfs_fsd_set_attr(u32 vi, const struct dpos *p, u8 attr);
int kfs_fsd_commit(void *n);
int kfs_fsd_flush(u32 vi);
/* kfs.c for lfn.c: full paths in 8.3 names on the kernel's FAT drives */
int kfs_lfn_getattr(const char *full, struct dirent *e);
int kfs_lfn_dir(const char *full, u32 *clus);
int kfs_lfn_setattr(const char *full, u8 attr);
int kfs_lfn_mkdir(const char *full, int make, const struct lname *ln);
int kfs_lfn_rename(const char *from, const char *to, const struct lname *ln);
int kfs_lfn_delete(const char *full);
int kfs_lfn_create(const char *full, u8 attr, const struct lname *ln, u8 *name83);
int kfs_lfn_settime(const char *full, u32 which, u16 date, u16 time, u32 ms);
u32 kfs_lfn_sft(u32 h);
int kfs_lfn_file(u32 sft, struct dirent *e, u32 *serial, u32 *index, u32 *ih);
int kfs_dos_times(u32 sft, u32 al, u32 *dt, u32 *ms);   /* INT 21h AH=57h; -1: DOS's */
#define KFS_DEV_SET (-2)                    /* 5701h for a device: AX is 0 then, as on Windows 98 */
u32 kfs_lfn_cds(u32 d);
u32 kfs_lfn_curdrive(void);
/* subst.c: SUBST drives (docs/cleanroom/subst.md) */
#define SUBST_PATH (260 + 262)              /* a full path with the directory in front */
u32 subst_drive(u32 d);
int subst_is(u32 d);
int subst_dir(u32 d);
const char *subst_path(const char *full, char *buf, int *root);
const char *subst_of(u32 d, const char **real);
int subst_make(u32 d, const char *show, const char *real, int dos);
int subst_remove(u32 d);
void drive_changed(u32 d, int gone);         /* Win32 programs are told of it */
void subst_vendor_call(struct regs *r);
int lfn_subst(u32 d, const char *path, int w32);        /* lfn.c: the directory looked up, then subst_make */
int kfs_cds_subst(u32 d, const char *dos);              /* kfs.c: DOS's table; dos: DOS serves that directory's drive */
void kfs_cds_unsubst(u32 d);
/* lfn.c: INT 21h AX=71xxh for DOS programs (docs/cleanroom/lfn.md) */
void lfn_init(void);
int lfn_int21(struct regs *r);              /* at the INT 21h instruction */
int lfn_int21_entry(struct regs *r);        /* at the handler, the IRET frame on the stack */
int lfn_int21_subst(struct regs *r);           /* AH=60h on a SUBST drive */
void lfn_exit(u16 psp);
struct vm;
void lfn_vm_gone(struct vm *v);             /* a DOS VM ended: its long name searches go */
void kfs_prog_end(u16 psp);                 /* a DOS program ended: its FSD searches go */
void kfs_vm_gone(struct vm *v);             /* a DOS VM ended: its FSD files and searches go */
int lfn_full(const char *path, char *out, u32 size);    /* a DOS program's path made full */
int lfn_kread(const char *full, u32 pos, void *buf, u32 n);   /* bytes of a file on the kernel's drives, -1 */
int lfn_kernel_short(const char *path, char *out, u32 size, u8 attr, int make);   /* a long name's 8.3 path, made if need be */                     /* a program ended: its searches go */
void kfs_r0_close(void *h);
#endif
