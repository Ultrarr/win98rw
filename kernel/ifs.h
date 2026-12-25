/* SPDX-License-Identifier: GPL-2.0-or-later
 * The installable file system manager (IFSMgr, device 40h) and the cache
 * (VCACHE, device 48Bh), built into the kernel (docs/cleanroom/ifsmgr.md).
 *
 * File system drivers (FSDs) such as Windows 98's CDFS.VXD or UDF.VXD, or
 * any VxD written to the DDK's FSD interface, register with IFSMgr, mount
 * the volumes IOS finds, and serve their files. The kernel reaches them
 * through the calls below: KERNEL32's vendor API and the DOS redirector
 * (kfs.c) for drives that an FSD mounted. Paths are full ("X:\..."), in
 * the DOS code page; results are DOS error codes. */
#ifndef IFS_H
#define IFS_H
#include "types.h"

void ifs_services(void);            /* IFSMgr's service table (vmm_init) */
void ifs_boot(void);                /* after the static VxDs' init: mount the volumes */
void ifs_timer(void);               /* scheduled FSD events, removable media */
/* fsdcall.c: reads, writes and commits of other people's file system
 * drivers on a stack of their own */
enum { FSD_READ, FSD_WRITE, FSD_COMMIT, FSD_FLUSH, FSD_REST, FSD_JOB };    /* _REST: requests nobody waits for */
enum { FSD_TURN, FSD_WAIT, FSD_DISK };
struct regs;
int fsd_call(struct regs *r, u32 op, u32 h, u32 pos, void *buf, u32 n, u32 *got, int *k, int *ran);
int fsd_has(u32 op, u32 h);         /* the caller made this call before and has not taken its result */
u32 fsd_pid(int win32);              /* the caller's range_win32 or range_dos */
int fsd_gate(struct regs *r);       /* a call may be made now; 1: r is someone else */
extern u8 fsd_used;                 /* else the calls here have nothing to do */
void fsd_flush_begin(int win32);    /* around a call that may change a removable disk */
int fsd_flushed(struct regs *r, int *k);
int fsd_flush_end(struct regs *r, const struct regs *in, int k);
int fsd_flush_soon(u32 d);          /* drive d's volume is flushed while others run; 0: not so */
int fsd_unflushed(void);
void ifs_vol_flush(u32 d);
void fsd_settle(void);              /* the parked call to its end */
int fsd_parked(void);
int fsd_busy(void);                 /* a call runs or is parked */
int fsd_may_park(void);             /* we are in such a call, where it may wait */
int fsd_wait(void);                 /* from a place where a driver waits: 0, the CPU may rest */
int fsd_crowded(void);
void fsd_park(u32 why, u32 gen);
void fsd_happened(void);            /* what a driver may wait for */
struct vm *fsd_vm(void);            /* the VM a parked call that goes on is for; NULL: the running one */
void fsd_thread_gone(u32 ct);
void fsd_client_gone(u32 id);
void fsd_timer(void);
int ifs_driver(u32 h);              /* h is a file of such a driver */
u32 ifs_opened(u32 h);              /* which open file h is, 0: none */
int ifs_ata(u32 h);                 /* the kernel's IDE disk that h's file is on, or -1 */
int ifs_close_writes(u32 h);        /* closing h writes to a removable disk */
void ifs_forget_wakes(void);        /* a request begins that IFSMgr_Block will wait for */
int ifs_unwritten(void);            /* some file is such, or a call is parked: sched_hint.removable is set */
void removable_hint(void);          /* kfs.c: and cleared when nothing is */
void vcache_services(void);
void vcdfsd_services(void);          /* VCDFSD, the static half of CDFS.VXD (vcdfsd.c) */
int fatfsd_is(const void *vf);      /* a volume's functions are that driver's */
void fatfsd_init(void);              /* the kernel's FAT driver for volumes through IOS (fatfsd.c) */
struct vrp;
void isofs_init(void);               /* the kernel's ISO 9660 FSD (isofs.c) */
u32 isofs_blocks(u32 d);             /* blocks of the disc in drive d, 0: none */
int isofs_read(u32 d, u32 lba, u32 n, uptr buf);  /* n blocks into buf: 0 or -1 */
u32 iso_serial(struct vrp *v);       /* the serial number of the ISO 9660 disc behind a VRP */
int isofs_is(const void *vf);        /* the FSD of a volume is ours */
void *fatfsd_node(u32 fn, u32 fh);   /* fatfsd.c: a file's node, fn the FSD's read function */
int isofs_reads(u32 fn);             /* fn is the FSD's read function (kio.c's probes) */
int isofs_peek(u32 rh, const u8 *pp, u32 pos, u32 n, u8 *buf, u32 ncopy, u32 *done);   /* a load's reads, ahead */
void isofs_probe(u32 fh, u32 pos, u32 n);   /* what a read of file fh would read (kio.c) */
void isofs_probe_blocks(u32 d, u32 lba, u32 n);    /* ... and isofs_read */

int ifs_drive(u32 d);               /* an FSD has drive d (0 = A:): mounted now if need be */
int ifs_disc(u32 d);                /* a removable drive with a volume in it */
int ifs_disc_new(u32 d);            /* ... another one than at the last call */
void ifs_door(u32 d);               /* its door moved: look for the disc at the next call */
u32 ifs_removable_mask(void);
u32 ifs_drive_mask(void);           /* drives an FSD has, or may have (removable) */

struct ifs_found {
    u32 attr, size, datetime, cdatetime, adate, cms;    /* cms: 10 ms units on top of cdatetime */
    u8 name83[11];                  /* FCB form */
    u8 pad;
    char lname[260];                /* the long name, DOS code page; "" if it is the 8.3 one */
};
struct ifs_stat { u32 attr, size, datetime, drive, serial, index, mode, cdatetime, adate, cms; };

/* who holds a handle: DOS's redirector, KERNEL32 or a VxD */
#define IFS_DOS 0
#define IFS_W32 1
#define IFS_R0 2
#define IFS_DOSLFN 3                /* ifs_open: DOS's, by a long name */
/* lfn: long name semantics (Win32, ring 0); 0 for DOS's 8.3 calls */
int ifs_open(const char *full, u32 mode, u32 action, u32 attr, int who, u32 *h, u32 *taken);
int ifs_foreign(u32 h);             /* a file of an FSD that is not the kernel's own FAT driver */
int ifs_who(u32 sfn);               /* whose is the open file ir_sfn */
/* locked byte ranges (kfsrange.c) */
int ifs_lock(u32 h, int un, u32 pid, u32 lo, u32 n);         /* LockFile, UnlockFile */
int ifs_locked(u32 h, u32 pos, u32 n, int write);   /* a transfer that comes in parts: E_LOCK, 0, W98RW_RANGE_WHOLE */
int ifs_has_locks(u32 h);           /* h is an open file with ranges */
void ifs_unlock_all(u32 h, u32 who);        /* program who's; h 0: of every file */
int ifs_rw(u32 h, u32 pos, void *buf, u32 n, int write, u32 *done);   /* n 0, write: end of file at pos */
int ifs_peek(const char *full, u32 pos, u32 n, u8 *buf, u32 ncopy, u32 *done);
void ifs_probe_rw(u32 h, u32 pos, u32 n);   /* kio.c's probe of a read */
int ifs_size(u32 h, u32 *size);
int ifs_stat(u32 h, struct ifs_stat *s);
int ifs_get_time(u32 h, u32 which, u32 *datetime, u32 *ms);
int ifs_set_time(u32 h, u32 which, u32 datetime, u32 ms);   /* FT_* (files.h), date << 16 | time, 10 ms units */
int ifs_commit(u32 h);
void *ifs_node(u32 h);              /* the file (kfs.c) behind a handle of our FAT FSD, else NULL */
int ifs_ref(u32 h);                 /* one more reference (DuplicateHandle) */
int ifs_close(u32 h);               /* a file or a search; the last reference closes it */
void ifs_owner(u32 h, int who);     /* of a search, which is DOS's else */
/* fmap.c: pages of a file on a CD-ROM. The volumes of isofs.c as disks of the
 * cache (kfs.h, DISK_CD0 + i). */
#define CDDISK_MAX 8
u64 isodisk_sectors(u32 i);
int isodisk_rw(u32 i, u64 lba, u32 n, void *buf, int write);
int isodisk_probe(u32 i, u32 lba, u32 n);   /* kio.c's probe: 1 if a slot has them, else noted */
int isodisk_held(u32 i, u32 s, u32 n, u8 *buf);     /* kfsvol.c: 1 if the cache has these sectors; into buf, or NULL */
int isodisk_fetch(u32 i, u32 s, u32 more);  /* kfsvol.c: sector s into the cache, with up to more after it: 0 or -1 */
void isodisk_gone(u32 i);           /* kfsvol.c: the cache forgets it */
int isofs_place(u32 fh, u32 *i, u32 *lba, u32 *size);       /* where file fh's data are: 0 or -1 */
void *ifs_cd_file(u32 h, u32 *dev, u32 *lba, u32 *size);    /* where handle h's file is: its volume, held; or NULL */
void *ifs_fat_file(u32 h, void **vol);      /* fmap.c: h's node on a volume of fatfsd.c, both held; or NULL */
int ifs_page_file(u32 h);           /* fmap.c: pages of h's file come through its FSD: 1, h is held, or 0 */
void ifs_page_put(u32 h);
int ifs_page_read(u32 h, u32 pos, void *buf, u32 n);        /* 0 or -1 */
void ifs_vol_put(void *v);
int ifs_vol_out(void *v);           /* its disc is not in the drive (a read has just failed) */
void ifs_vol_refused(void *v, int no);  /* the user cancelled: not asked for again until it is back */
void ifs_vol_name(void *v, u32 *drive, u32 *serial, char label[12]);
const u16 *isofs_label(u32 rh);     /* a volume's label */
u32 ifs_release(int who, u32 vm);   /* closes KERNEL32's (who IFS_W32) or VM vm's (who -1, vm its number + 1) */
u32 *ifs_pos(u32 h);                /* Win32's file position, NULL if not a file */
int ifs_getattr(const char *full, u32 *attr, u32 *size, u32 *datetime);
int ifs_setattr(const char *full, u32 attr);
int ifs_delete(const char *full, int lfn);
int ifs_dir(const char *full, int op, int lfn);     /* 0 make, 1 remove, 2 is it a directory */
int ifs_rename(const char *from, const char *to, int lfn);
int ifs_find_first(const char *full, u32 attr, u32 *h, struct ifs_found *f);
int ifs_find_next(u32 h, struct ifs_found *f);
/* A call that reads directories, with all that it is given and all that it
 * gives back (fsdcall.c): made on the second stack when a driver of someone
 * else serves it and its caller may wait. Fill in what the call has,
 * the rest by fsd_job_init. */
enum { JOB_OPEN,            /* a: arg = access, action, attributes -> h, out[0] = taken */
       JOB_GETATTR,         /* a -> f: attr, size, datetime */
       JOB_SETATTR,         /* a: arg[0] */
       JOB_DELETE, JOB_DIR, /* a; a, arg[0] = ifs_dir's op */
       JOB_RENAME,          /* a to b */
       JOB_FIRST, JOB_NEXT, /* a, arg[0] = attributes -> h, f; h -> f */
       JOB_SPACE,           /* arg[0] = drive -> out: ifs_space's */
       JOB_VOLUME,          /* arg[0] = drive -> out = serial, flags, lengths; f.name83 = label */
       JOB_FLUSH };         /* arg[0] = drives (bits) whose volume is written out */
struct fsd_job {
    u32 op, who, h, arg[3];
    u8 match, pat[11];      /* JOB_FIRST, JOB_NEXT: only entries of this FCB pattern, with DOS's attributes */
    u8 want;
    int k;                  /* the result, 0 or a DOS error */
    u32 out[4];
    char a[260], b[260];
    struct ifs_found f;
};
void fsd_job_init(struct fsd_job *j, u32 op, u32 who);
int fsd_job(struct regs *r, struct fsd_job *j);     /* 1: r is someone else now, and the call is made again */
int ifs_job_driver(const struct fsd_job *j);        /* its volume is there and not one of the kernel's drivers' */
int ifs_space(u32 d, u32 *spc, u32 *bps, u32 *total, u32 *freec);
int ifs_label(u32 d, u8 *label11, u32 *serial);
/* the file system's flags (FS_*) and its longest name (low word) and path
 * (high word), as GetVolumeInformation gives them */
int ifs_volinfo(u32 d, u32 *flags, u32 *lengths);
void ifs_flush(void);
void ifs_flush_own(void);
u32 ifs_driver_drives(void);        /* drives (bits) with a volume of someone else's driver */
/* the OEM code page and FILETIMEs, for the long name API of DOS (lfn.c) */
u16 ifs_oem_to_uni(u8 b);
u32 ifs_oemcp(void);
u8 ifs_uni_to_oem(u16 c);           /* 0 if the code page lacks it */
u16 ifs_upcase(u16 c);
u64 ifs_dos_to_ft(u32 datetime);    /* clock.c: date << 16 | time -> FILETIME */
u32 ifs_ft_to_dos(u32 lo, u32 hi);  /* -> date << 16 | time */
int ifs_bad83(u16 c);               /* in no 8.3 name (long names take + , ; = [ ]) */
u32 ifs_fcb_uni(const u8 *fcb, u16 *out);   /* "NAME.EXT" of an 8.3 entry, its length */
u32 ifs_meta_match(const u16 *pat, const u16 *name, u32 sem);
#define IFS_HANDLE0 0x8000          /* ifs handles are IFS_HANDLE0 + n, apart from the kernel's 1..256 */
#endif
