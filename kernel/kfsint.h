/* SPDX-License-Identifier: GPL-2.0-or-later
 * Shared by the parts of the kernel's own disks: kfs.c (nodes, file data,
 * operations), kfsvol.c, kfsdos.c, kfslock.c, kfsw32.c. */
#pragma once
#include "kernel.h"
#include "kfs.h"
#include "bootinfo.h"
#include "../common/vendor/files.h"

#define LIN(seg, off) (((u32)(u16)(seg) << 4) + (u16)(off))
static inline uptr V(u32 a) { LAUNDER(a); return a; }   /* V86 memory of the running VM */

/* One node for each open file, whoever opened it: DOS (an SFT entry points
 * to it) or Win32 (a kernel handle does). */
#define MAX_NODES 128
#define NODE_RUNS 6                 /* runs of consecutive clusters a node remembers */
#define F_DIRTY 1                   /* the directory entry must be written */
#define F_TOUCH 2                   /* written to: the write time is set when the entry is written */
#define F_SWAP 4                    /* the swap file (swap.c): open for good, no hindrance to a volume lock */
#define F_IMAGE 8                   /* a program's image is paged from it (fmap.c): not written while it is */
#define F_MAPPED 16                 /* pages come from it (fmap.c): a change is told */
#define F_WROTE 64                  /* changed since it was opened (removable disks: written out at the last close) */
#define F_HELD 32                   /* its directory sector is held in the cache (node_hold) */
struct fnode {
    u8 used, vol, attr, flags;
    u16 refs;
    u16 date, time;                 /* last written */
    u16 cdate, ctime, adate;        /* created, last used */
    u8 cms;                         /* 10 ms units on top of ctime */
    u8 keep_used;                   /* a program set adate: a write leaves it */
    struct dpos pos;
    /* its opens by DOS and Win32 programs: with read and with write access,
     * and those that keep others from reading and from writing it */
    u16 rd, wr, nord, nowr;
    u8 created;                     /* the attributes of a file that Win32 has created again: 80h | them (node_open) */
    u32 first, size;
    u32 ck, cc;                     /* the ck-th cluster of the chain is cc (0: none known) */
    struct frange *ranges;          /* locked by programs (kfsrange.c) */
    u32 nrun;                       /* runs of the chain seen so far (node_clus) */
    struct crun { u32 k, c, n; } run[NODE_RUNS];   /* clusters k..k+n-1 are c..c+n-1 */
};

struct target {
    struct vol *v;
    u32 vi, dir;                    /* the directory the last component is in */
    struct path p;
    const u8 *name;                 /* the last component (NULL: the root) */
    int root;                       /* the directory of a SUBST drive: a root all the same */
};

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

static inline u32 sda(void) { return LIN(boot.sda_seg, boot.sda_off); }

/* kfs.c */
extern struct fnode nodes[MAX_NODES];
extern int nodes_dirty;                     /* a node may have F_DIRTY: kfs_timer looks */
extern u32 nodes_top;                       /* no node at or past it has been used */
struct fnode *node_find(u32 vi, const struct dpos *p);
void share_count(struct fnode *f, u32 mode, int by);
int share_clash(u32 a, u32 b);              /* opens with the modes a and b do not go together */
int node_hold(struct fnode *f);
int node_sync(struct fnode *f);
int node_set_time(struct fnode *f, u32 which, u32 datetime, u32 ms);
void node_get_time(const struct fnode *f, u32 which, u32 *datetime, u32 *ms);
int dos_time_ok(u32 which, u32 *datetime, u32 *ms);
void node_used(struct fnode *f);
void node_put(struct fnode *f);
u32 sync_all(void);
u32 flush_all(void);
struct regs;
int close_writes(const struct fnode *f);
int driver_commit(struct regs *r, u32 h, u32 *keep, int *k);
int commit(struct regs *r, u32 *keep, u32 devices, int *k);    /* kfsw32.c */
int room_wait(struct regs *r, u32 *keep, u32 dev, u32 n);
int commit_parts(struct regs *r, u32 *keep, u32 dev, int drive, int *k);
int node_read(struct fnode *f, u32 pos, u8 *buf, u32 n, u32 *done);
#define OPEN_SHARED 0x10000
#define OPEN_W32 0x20000
int op_open(const char *full, u32 mode, u32 action, u8 attr, const struct lname *ln, struct fnode **out, u32 *taken);
int node_open(u32 vi, const struct dpos *pos, const struct dirent *e, u32 mode, u32 action, u8 attr,
              struct fnode **out, u32 *taken);
int op_peek(const char *full, u32 pos, u32 n, u8 *buf, u32 ncopy, u32 *done);
void write_ahead(struct fnode *f, u32 pos, u32 n);
int write_cached(struct fnode *f, u32 pos, u32 n);
int node_write(struct fnode *f, u32 pos, const u8 *buf, u32 n, u32 *done);
int node_truncate(struct fnode *f, u32 size);
int vol_open_files(u32 i);                  /* a file of volume i is open */
int resolve(const char *full, struct target *t, int wild, int bad);
int path_device(const char *full);
void probe_path(const char *full, int wild, u8 attr);
void probe_next(struct vol *v, u32 dir, u32 idx, const u8 *pat, u8 attr);
void probe_read(struct fnode *f, u32 pos, u32 n);
int op_getattr(const char *full, struct dirent *e);
int op_setattr(const char *full, u8 attr);
int op_delete(const char *full);
int op_mkdir(const char *full, int make, const struct lname *ln);
int op_isdir(const char *full);
int op_rename(const char *from, const char *to, const struct lname *ln, int w32);
void op_space(struct vol *v, u32 *spc, u32 *total, u32 *freec);

/* f's directory entry must be written: with the date and time f has now
 * (stamp: a program set them), or with the time of the writing */
int read_only(const struct vol *v);
static inline void node_dirty(struct fnode *f, int stamp)
{
    f->flags = (u8)((f->flags & ~F_TOUCH) | F_DIRTY | (stamp ? 0 : F_TOUCH));
    nodes_dirty = 1;
}

/* the entry e of the open file f as it is now, its size and times */
static inline void node_entry(const struct fnode *f, struct dirent *e)
{
    e->size = f->size;
    e->date = f->date;
    e->time = f->time;
    e->cdate = f->cdate;
    e->ctime = f->ctime;
    e->ctime_ms = f->cms;
    e->adate = f->adate;
}

/* after a program wrote n bytes: once as much waits to be written as may
 * (bc_mark), the writer pays for its share of the writing, and the cache
 * never fills up with changes (which would make one long write of all) */
static inline int write_paced(u32 dev, u32 n)
{
    if (disk_is_fd(dev))            /* as many again: the writer could not wait before (room_wait) */
        return bc_fd_dirty(dev) > 2 * bc_fd_mark() && !bc_flush((int)dev);
    return bc_over(0) && bc_drain(n / 512 + 8, ~0u);
}

/* kfsvol.c */
extern u8 drv_vol[26];                      /* drive -> vols index + 1 */
u32 disk_bios(u32 dev);
struct vol *kfs_vol_as_is(u32 drive);       /* kfs_vol without a look at the medium */
int vols_none(u32 dev);                     /* the disk was taken out */
extern u32 kfs_on;                          /* the kernel serves drives */
extern u32 cds_lin;                         /* DOS's current directory structures, linear, */
extern u32 ncds;                            /* and how many there are */

void vol_look(const struct vol *v);         /* what is in its drive now? */

/* kfskept.c: disks that left while something was owed to them */
int kept_take(u32 dev);
int kept_back(u32 dev, const u8 *trk, u32 n);
int kept_same(u32 dev, const u8 *trk, u32 n);
int kept_awaited(u32 dev);
void kept_tidy(int room);
struct vol *kept_wanted(int vi, u32 dev);
u32 kept_dev(const struct vol *v);
u32 kept_owed(const struct vol *v);

/* kfsrange.c: locked byte ranges, a file's list of them. file is the open
 * of the file, who the program (kfs.h: range_win32, range_dos); the checks
 * give E_LOCK or 0 */
#define RANGE_ALL 0xFFFFFFFFu
int range_there(const struct frange *l, u32 lo, u32 n);
int range_lock(struct frange **l, u32 file, u32 who, u32 lo, u32 n, u32 how);
int range_unlock(struct frange **l, u32 file, u32 who, u32 lo, u32 n, u32 how);
void range_drop(struct frange **l, u32 file, u32 who);
void range_who_gone(u32 who);               /* kfs.c: a program's, in every file */

int range_check(const struct frange *l, u32 size, u32 file, u32 who, u32 pos, u32 n, int write);

/* May n bytes at pos be read or written? E_LOCK or 0 */
static inline int range_no(const struct fnode *f, u32 file, u32 who, u32 pos, u32 n, int write)
{
    return f->ranges ? range_check(f->ranges, f->size, file, who, pos, n, write) : 0;
}

/* kfsw32.c */
struct fnode *kfs_handle_file(u32 h, u32 *pos);     /* of KERNEL32's handle h, no reference; NULL if none */

/* mscdex.c */
int mscdex(struct regs *r);

/* kfslock.c */
void cds_flag(u32 d, int ours);             /* drive d is redirected to the kernel, or DOS's */
extern u32 remounts;                        /* volumes waiting for DOS to let go */
u32 dget(u32 lin, u32 n);                   /* n bytes of DOS's memory, the HMA included */
void kfs_sft_fill(u32 sft, const char *full, u32 drive, u16 magic, u32 index, u32 attr, u32 datetime, u32 size);   /* kfsdos.c */
u32 lol(void);                              /* DOS's list of lists, linear */
void kfs_disk_hooks(void);                  /* INT 13h, 25h and 26h: ours first */
