/* SPDX-License-Identifier: GPL-2.0-or-later
 * Win32 files: the vendor API 420h-42Fh KERNEL32 calls. */
#include "kernel.h"
#include "kfs.h"
#include "kfsint.h"
#include "ifs.h"
#include "ios.h"
#include "../common/vendor/files.h"
#include "../common/mask.h"

/* ----------------------------------------------------- Win32: vendor API */

/* KERNEL32's way in (dpmi.c), EAX = 420h..42Fh; EAX = 0 or a DOS error.
 *  420h  -> EBX drives the kernel serves (bit 0 = A:)
 *  421h  ESI path, EBX mode (DOS open mode), ECX action (as INT 21h
 *        AX=6C00h DX), EDX attributes -> EBX handle, ECX 1 opened,
 *        2 created, 3 truncated
 *  422h  EBX handle: close -> ECX 1 if others have it still and it has
 *        locked ranges (481h, kfsrange.c: KERNEL32 says whose go)
 *  423h  EBX handle, ESI buffer, ECX bytes: read -> ECX bytes read
 *  424h  the same, write; ECX = 0 cuts or extends the file at the position
 *        -> ECX committed bytes even on error. For nonempty writes
 *        EDX is the total size hint, cleared if the cache drained.
 *  425h  EBX handle, ECX distance, EDX origin (0 start, 1 here, 2 end)
 *        -> ECX the new position
 *  426h  EBX handle, ESI -> struct kinfo; EDX = the open mode, bit 8 set on
 *        a CD-ROM drive
 *  427h  EBX handle, ECX date << 16 | time, EDX which time (FT_WRITTEN,
 *        FT_USED, FT_MADE), ESI its 10 ms units (FT_MADE)
 *  428h  ESI path, EBX 0 attributes (-> ECX, EDX size, EDI date << 16 |
 *        time), 1 set attributes ECX, 2 delete, 3 make directory,
 *        4 remove directory, 5 is it a directory, 6 ECX bytes (at most
 *        64 KiB) from EDX on into the disk cache; with EDI, ECX is at
 *        most 4096: they are copied there, and what is cached is 4 KiB
 *        -> ECX bytes, EDX 1 if some were not in the cache (no handle
 *        is made; not on an FSD's drive)
 *  429h  ESI old path, EDI new path: rename or move
 *  42Ah  ESI path with wildcards, ECX attributes, EDI -> struct kfind:
 *        the first match. On the kernel's own drives the last part is
 *        compared as kfind's mask has it, if it is not empty: with the
 *        long names and the 8.3 ones. kfind's magic is 0 at the first call:
 *        after a wait for the disk the call goes on where it was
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
#define VOL_FLAGS 0x4006u           /* 42Eh: case kept, Unicode names, long names */
#define VOL_NAMES (260u << 16 | 255)
static struct kh { u8 used, mode; u16 node; u32 pos; u16 gen; u8 keep_used; } kh[MAX_KH];   /* used: references; gen: of this open;
                                     * keep_used: the last use was set through it, its close leaves that */
struct kinfo { u32 attr, size, datetime, drive, serial, index, cdatetime, adate, cms; };
struct kfind {
    u32 magic, drive, dir, idx;
    u8 pat[11], attr;
    u8 fattr, gen, cms, pad;        /* gen: of the volume (another disk in the drive: the search ends);
                                     * cms: 10 ms units on top of cdatetime */
    u32 size, datetime, cdatetime, adate;
    u8 name[11], lossy;             /* lossy: lname has "_" for what the code page lacks (our drives only) */
    char lname[260];                /* the long name (DOS code page), "" if none */
    u16 mask[256];                  /* KERNEL32's: the last part of a path with wildcards, else "" */
};
#define KFIND_MAGIC 0x444E4946

/* W98RW_FS_SET_TIME tells a time */
static int time_wanted(const struct regs *r)
{
    return r->edx == FT_DOS || r->edx == (FT_DOS | 4) || r->edx == (FT_DOS | 6);
}

/* its arguments when it sets one: 0, or the error */
static int set_time_args(struct regs *r)
{
    u32 which = r->edx & ~FT_DOS;
    if (which != FT_WRITTEN && which != FT_USED && which != FT_MADE)
        return E_BADFN;
    return r->edx & FT_DOS ? dos_time_ok(which, &r->ecx, &r->esi) : r->esi < 200 ? 0 : E_BADFN;
}

/* does an entry match the first n characters of mask, by its 8.3 name or
 * its long one? */
static int mask_ok(struct vol *v, const u16 *mask, int n, const struct dirent *e, const struct dpos *pos)
{
    static struct lname ln;
    u16 s[14];
    if (mask_match(mask, n, s, (int)ifs_fcb_uni(e->name, s), ifs_upcase))
        return 1;
    return pos->lfn != pos->idx && !fat_long_name(v, pos, e, &ln) && mask_match(mask, n, ln.c, ln.n, ifs_upcase);
}

/* FindFirst (full: the pattern, attr; made again after a miss it goes on
 * with kf) or FindNext (kf: the search so far): 0 found (e, pos, *vp),
 * E_NOMORE at the end, else an error. Its own probe (KIO_TRY): kf's place
 * moves on only past entries that were read and are not in the mask. */
static int find_step(const char *full, u8 attr, struct kfind *kf, struct vol **vp, struct dirent *e,
                     struct dpos *pos)
{
    if (full && kf->magic != KFIND_MAGIC) {
        struct target t;
        int k = resolve(full, &t, 1, E_FNF);
        if (kio_probing && kio_missing.n)
            return E_GEN;
        if (k)
            return k;
        kf->magic = KFIND_MAGIC;
        kf->drive = t.v->drive;
        kf->gen = t.v->gen;
        kf->dir = attr == A_VOL ? 0 : t.dir;
        kf->idx = 0;
        memcpy(kf->pat, t.name ? t.name : fat_any, 11);
        kf->attr = attr;
    }
    struct vol *v = kfs_vol(kf->drive);
    if (kf->magic != KFIND_MAGIC || !v || v->none || kf->gen != v->gen)
        return E_NOMORE;
    u32 idx = kf->idx;
    int k, n = 0;
    while (n < 256 && kf->mask[n])
        n++;
    int all = !n || mask_all(kf->mask, n);
    for (;;) {
        k = fat_dir_next(v, kf->dir, &idx, kf->pat, kf->attr, e, pos);
        if (k || all || mask_ok(v, kf->mask, n, e, pos))
            break;
        if (kio_probing && kio_missing.n)
            return E_GEN;           /* the long name is not there yet */
        kf->idx = idx;
    }
    if (kio_point())
        return E_GEN;               /* a miss: nothing changed */
    kf->idx = idx;
    *vp = v;
    return k ? E_NOMORE : 0;
}
#define KFIND_IFS 0x444E4649        /* "IFND": dir is the ifs search handle */

#define PART_SHORT 32               /* our choice: 16 KiB take a USB 1.1 stick about 20 ms */
#define PART_LONG 128
#define SHORT_MS 4                  /* our choice: too short a wait for the disk to hand the CPU over */

/* Everything a disk that cannot work in the background (USB, IFSMgr's) has
 * to get is written in parts, and others run between them. *keep is the
 * state of bc_parts_step, 0 at the first call. drive: its own flush comes
 * last. 1: r is someone else now. Else *k: 0 or an error. */
static int commit_fd(struct regs *r, u32 *keep, u32 dev, int *k);
int commit_parts(struct regs *r, u32 *keep, u32 dev, int drive, int *k)
{
    if (disk_is_fd(dev))
        return commit_fd(r, keep, dev, k);
    u32 state = *keep;
    int step = BC_OLD_WAY;
    if (!state && !(sync_all() & 1u << dev))
        state = bc_parts_begin(dev);
    u32 max = PART_SHORT;
    while (state && (step = bc_parts_step(state, max)) == BC_WAIT) {
        *keep = state;
        if (kio_turn(r))
            return 1;
        max = PART_LONG;            /* nobody else can run now */
    }
    *keep = 0;
    if (step == BC_OLD_WAY)
        step = bc_flush_errors(-1) & 1u << dev ? BC_FAILED : BC_DONE;
    else if (step == BC_DONE && drive && bc_flush_drive(dev))
        step = BC_FAILED;
    *k = step == BC_DONE ? 0 : E_GEN;
    return 0;
}

/* The same for a diskette: the write-back does it by itself (bc_fd_pump),
 * a track at a time, and the call waits until nothing of the disk is left
 * to be written, or a part of it fails. */
static int commit_fd(struct regs *r, u32 *keep, u32 dev, int *k)
{
    u32 state = *keep;
    int bad = 0;
    if (!state) {
        bad = (sync_all() >> dev & 1) != 0;
        state = BC_COMMIT | BC_PARTS | dev << 20 | (bc_fd_failures(dev) & 15u) << 16;
    }
    while (!bad && bc_fd_dirty(dev)) {
        if ((bc_fd_failures(dev) ^ state >> 16) & 15) {
            bad = 1;
            break;
        }
        bc_fd_finish(dev);
        *keep = state;
        int w = kio_wait_fd(r);
        if (w == KIO_SWITCHED)
            return 1;
        if (w == KIO_GO) {
            bad = bc_flush((int)dev);
            break;
        }
    }
    *keep = 0;
    *k = !bad ? 0 : vols_none(dev) ? E_NOTREADY : E_GEN;
    return 0;
}

/* 42Dh, and a DOS program's commit. A caller that may wait (kio.c) lets the
 * write-back work in the background while others run, and its call is made
 * again whenever a request ended, with the state of bc_commit_step in *keep:
 * ECX of a Win32 thread, the VM's own of a DOS program. 1: r is someone
 * else now. Else *k is the result: an error if anything failed on
 * one of the disks devices since the first call, whoever's it was. */
int commit(struct regs *r, u32 *keep, u32 devices, int *k)
{
    u32 failed = 0, t0 = vtd_ms(), state = *keep, dev = (u32)__builtin_ctz(devices);
    if (state ? state & BC_PARTS : dev >= ATA_MAX && kio_ctx.kind && !(devices & (devices - 1)))
        return commit_parts(r, keep, state ? BC_PARTS_DEV(state) : dev, 1, k);
    if (!state) {
        failed = sync_all() & devices;
        if (kio_ctx.kind && !failed && !(devices & (devices - 1)))
            state = bc_commit_begin(dev);
    }
    int step = BC_OLD_WAY;
    while (state && (step = bc_commit_step(&state)) == BC_WAIT) {
        *keep = state;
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
    *keep = 0;
    *k = step == BC_DONE ? 0 : E_GEN;
    return 0;
}

/* The commit of a file of another driver than the kernel's own, and then of
 * the kernel's IDE disk under it, whose cache has what the driver wrote.
 * As commit. */
int driver_commit(struct regs *r, u32 h, u32 *keep, int *k)
{
    int dev;
    if (kio_ctx.kind && *keep & BC_COMMIT)
        dev = (int)BC_COMMIT_DEV(*keep);        /* made again: the handle may be closed by now */
    else {
        u32 got;
        *keep = 0;
        if (fsd_call(r, FSD_COMMIT, h, 0, NULL, 0, &got, k, NULL))
            return 1;
        if (*k || (dev = ifs_ata(h)) < 0)
            return 0;
    }
    if (commit(r, keep, 1u << dev, k))
        return 1;
    if (*k)
        *k = 0x1D;
    return 0;
}

/* 42Dh on a handle of IFSMgr's: a file of our FAT FSD is written in parts
 * first, then the FSD gets its commit. As commit. */
static int ifs_commit_parts(struct regs *r, u32 h, int *k)
{
    int again = fsd_has(FSD_COMMIT, h);
    if (again || ifs_driver(h) || (kio_ctx.kind == KIO_THREAD && (r->ecx & (BC_COMMIT | BC_PARTS)) == BC_COMMIT)) {
        if (r->edx == W98RW_COMMIT_CLOSE) {
            u32 got;
            if (again || ifs_close_writes(h) ? fsd_call(r, FSD_COMMIT, h, 0, NULL, 0, &got, k, NULL) : fsd_gate(r))
                return 1;
            *k = 0;                 /* the close tries again */
            return 0;
        }
        return driver_commit(r, h, &r->ecx, k);
    }
    void *node = ifs_node(h);
    int closing = r->edx == W98RW_COMMIT_CLOSE, dev = !node ? -1 : closing ? close_writes(node) : (int)vols[((struct fnode *)node)->vol].dev;
    if (kio_ctx.kind != KIO_THREAD)
        dev = -1;
    else if (r->ecx & BC_PARTS && r->ecx & BC_COMMIT)
        dev = (int)BC_PARTS_DEV(r->ecx);    /* made again: the handle may be closed by now */
    else
        r->ecx = 0;
    *k = 0;
    if (dev >= 0 && commit_parts(r, &r->ecx, (u32)dev, 0, k))
        return 1;
    r->ecx = 0;
    if (closing)
        *k = 0;                     /* the close tries again */
    else if (dev < 0 || node)
        *k = *k ? 0x1D : ifs_commit(h);
    else if (!*k && bc_flush_drive((u32)dev))
        *k = 0x1D;
    return 0;
}

/* 424h, and a DOS program's write, before anything of a write of n bytes to
 * the disk dev is done: a caller that may wait waits until the cache has
 * room for it below the mark of write_paced, and some more so that a program
 * that reads and writes in turn does not move the heads for every part,
 * while the write-back works in the background and others run. The call is
 * made again then, as after its other waits, with *keep = ROOM_WAIT, the
 * number of this open (another file may have the handle by now) and the
 * rounds so far: EDI of a Win32 thread, the VM's own of a DOS program (there
 * without the number).
 * 1: r is someone else now. After ROOM_TRIES (others keep the cache full)
 * or without a background write-back write_paced writes, as ever. */
#define ROOM_WAIT 0x80000000u
#define ROOM_TRIES 32               /* our choice */
#define ROOM_MORE 1024              /* our choice: 512 KiB */
#define ROOM_GEN(h) ((u32)((h)->gen & 0x7FFF) << 16)
#define ROOM_RAN 0x8000u            /* someone else ran while this call waited */
#define ROOM_ROUNDS(keep) ((keep) & ROOM_WAIT ? (keep) & 0x7FFF : 0)
static int room_fd(struct regs *r, u32 *keep, u32 dev, u32 need)
{
    u32 failed = bc_fd_failures(dev);
    while (bc_fd_dirty(dev) && bc_fd_dirty(dev) + need > bc_fd_mark() && bc_fd_failures(dev) == failed &&
           (*keep & 0x7FFF) < 0x7FFF) {
        bc_fd_pump();
        *keep = (*keep + 1) | ROOM_WAIT | ROOM_RAN;
        int w = kio_wait_fd(r);
        if (w == KIO_SWITCHED)
            return 1;
        if (w == KIO_GO)
            break;                  /* fd_paced writes */
    }
    return 0;
}

int room_wait(struct regs *r, u32 *keep, u32 dev, u32 n)
{
    u32 need = n / 512 + 8;
    if (disk_is_fd(dev))
        return room_fd(r, keep, dev, need);
    if (!bc_over(need) || !kio_ctx.kind || !bc_dirty_count() || bc_past(n / 512) || dev >= ATA_MAX)
        return 0;
    u32 mark = bc_mark(), t0 = vtd_ms();
    u32 ran = *keep & ROOM_RAN;
    mark -= mark / 8 < ROOM_MORE ? mark / 8 : ROOM_MORE;
    while (bc_dirty_count() && bc_dirty_count() + need > mark && ROOM_ROUNDS(*keep) < ROOM_TRIES) {
        if (!bc_pump())
            break;
        *keep = (*keep + 1) | ROOM_WAIT | ROOM_RAN;   /* for the call made again after a switch */
        int w = kio_wait_write(r, vtd_ms() - t0 < SHORT_MS);
        if (w == KIO_SWITCHED)
            return 1;
        *keep = (*keep & ~ROOM_RAN) | ran;
        if (w == KIO_GO)
            break;
    }
    return 0;
}

static int ustr(u32 p, char *buf, u32 size)
{
    for (u32 i = 0; i < size; i++) {
        if (!((p + i) & 0xFFF) || !i)
            if (!mm_user_ok(p + i, 1, 0))
                return 0;
        if (!(buf[i] = *(const char *)(p + i)))
            return 1;
    }
    return 0;
}

/* a long name from KERNEL32 (struct lname at p), NULL if p is 0;
 * *bad: E_NAME if it cannot be read or is not a name, else 0 */
static const struct lname *ulname(u32 base, u32 p, int *bad)
{
    static struct lname ln;
    *bad = 0;
    if (!p)
        return NULL;
    *bad = E_NAME;
    if (!mm_user_ok(base + p, sizeof ln, 0))
        return NULL;
    memcpy(&ln, (const void *)(uptr)(base + p), sizeof ln);
    if (!ln.n || ln.n > 255)
        return NULL;
    for (u32 i = 0; i < ln.n; i++) {
        if (ln.c[i] < 0x20)
            return NULL;
        for (const char *no = "\\/:*?\"<>|"; *no; no++)
            if (ln.c[i] == *no)
                return NULL;
    }
    *bad = 0;
    return &ln;
}

/* the last reference to h went */
static void kh_gone(struct kh *h)
{
    range_drop(&nodes[h->node].ranges, (u32)(h - kh) + 1, RANGE_ALL);
    share_count(&nodes[h->node], h->mode, -1);
    if (!h->keep_used)
        node_used(&nodes[h->node]);
    node_put(&nodes[h->node]);
}

static struct kh *handle(u32 h)
{
    if (!h || h > MAX_KH || !kh[h - 1].used)
        return NULL;
    return &kh[h - 1];
}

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

struct fnode *kfs_handle_file(u32 h, u32 *pos)
{
    struct kh *k = handle(h);
    if (!k)
        return NULL;
    *pos = k->pos;
    return &nodes[k->node];
}

static void ifs_kfind(struct kfind *kf, const struct ifs_found *f)
{
    kf->fattr = (u8)f->attr;
    kf->size = f->size;
    kf->datetime = f->datetime;
    kf->cdatetime = f->cdatetime;
    kf->cms = (u8)f->cms;
    kf->adate = f->adate;
    memcpy(kf->name, f->name83, 11);
    memcpy(kf->lname, f->lname, sizeof kf->lname);
    kf->lname[sizeof kf->lname - 1] = 0;
}

static int ifs_full(const char *a) { return a[0] >= 'A' && a[0] <= 'Z' && a[1] == ':' && ifs_drive(a[0] - 'A'); }

/* 425h from *pos in a file of size bytes: *pos moved, or an error */
static int seek(struct regs *r, u32 *pos, u32 size)
{
    s32 d = (s32)r->ecx;
    u32 from = r->edx == 0 ? 0 : r->edx == 1 ? *pos : size;
    if (r->edx > 2)
        return 1;
    if (d < 0 && (u32)-d > from)
        return 0x83;                /* ERROR_NEGATIVE_SEEK */
    r->ecx = *pos = from + (u32)d;
    return 0;
}

/* the vendor API on an FSD's drives and handles: 1 if done */
static int ifs_vendor_op(struct regs *r, u32 base)
{
    struct fsd_job j;               /* with long names (the kernel's own drives take 8.3 paths) */
    u32 h = r->ebx;
    int k = 0;
    int byh = h >= IFS_HANDLE0 && h < IFS_HANDLE0 + 0x1000;
    switch (r->eax) {
    case W98RW_FS_OPEN: case W98RW_FS_PATH: case W98RW_FS_FIND_FIRST:
        fsd_job_init(&j, 0, IFS_W32);
        if (!ustr(base + r->esi, j.a, sizeof j.a) || !ifs_full(j.a))
            return 0;
        break;
    case W98RW_FS_RENAME:
        fsd_job_init(&j, JOB_RENAME, IFS_W32);
        if (!ustr(base + r->esi, j.a, sizeof j.a) || !ifs_full(j.a))
            return 0;
        if (!ustr(base + r->edi, j.b, sizeof j.b)) {
            r->eax = E_PNF;
            return 1;
        }
        break;
    case W98RW_FS_FIND_NEXT: {
        u32 p = base + r->edi;
        if (!mm_user_ok(p, sizeof(struct kfind), 1) || ((struct kfind *)p)->magic != KFIND_IFS)
            return 0;
        break;
    }
    case W98RW_FS_SPACE: case W98RW_FS_VOLUME:
        if (r->ebx >= 26 || kfs_vol(r->ebx) || !ifs_drive(r->ebx))
            return 0;
        break;
    case W98RW_FS_COMMIT:
        if (!byh) {
            if (!r->ebx && r->edx == W98RW_COMMIT_CLOSE) {      /* what calls left (FLUSH_BEHIND) */
                if (fsd_gate(r))
                    return 1;
                r->eax = 0;
                return 1;
            }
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
    /* a file system driver at work on another's call comes first; what may
     * wait for the driver looks for itself */
    switch (r->eax) {
    case W98RW_FS_CLOSE: case W98RW_FS_SEEK: case W98RW_FS_INFO: case W98RW_FS_SET_TIME: case W98RW_FS_ADDREF:
        if (fsd_gate(r))
            return 1;
    }
    switch (r->eax) {
    case W98RW_FS_OPEN:
        if (path_device(j.a)) {
            k = KFS_DOS;
            break;
        }
        j.op = JOB_OPEN;
        j.arg[0] = r->ebx;
        j.arg[1] = r->ecx;
        j.arg[2] = r->edx & 0xFF;
        if (fsd_job(r, &j))
            return 1;
        if (!(k = j.k)) {
            r->ebx = j.h;
            r->ecx = j.out[0];
        }
        break;
    case W98RW_FS_CLOSE:
        k = ifs_close(h);
        r->ecx = (u32)ifs_has_locks(h);
        break;
    case W98RW_FS_READ: case W98RW_FS_WRITE: {
        u32 n = r->ecx, p = base + r->esi, done = 0, *pos = ifs_pos(h);
        int wr = r->eax == W98RW_FS_WRITE, ran;
        if (!pos) {
            if (wr)
                r->ecx = 0;
            k = E_HANDLE;
            break;
        }
        if (!mm_user_ok(p, n, !wr)) {
            r->ecx = 0;
            k = W98RW_E_BUFFER;
            break;
        }
        if (ifs_driver(h)) {
            if (fsd_call(r, wr ? FSD_WRITE : FSD_READ, h, *pos, (void *)p, n, &done, &k, &ran))
                return 1;
            r->ecx = done;
            if (ran)
                r->edx = 1;         /* the others ran while it waited (KERNEL32) */
            break;
        }
        if (wr)
            r->ecx = 0;
        else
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
        if (r->edx == 2)
            ifs_size(h, &size);
        k = seek(r, pos, size);
        break;
    }
    case W98RW_FS_INFO: {
        u32 p = base + r->esi;
        struct ifs_stat st;
        if (!mm_user_ok(p, sizeof(struct kinfo), 1)) {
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
        ki->cdatetime = st.cdatetime;
        ki->adate = st.adate;
        ki->cms = st.cms;
        r->edx = (st.mode & 0xFF) | (ios_drive_cd(st.drive) ? W98RW_INFO_CD : ifs_foreign(h) ? W98RW_INFO_FSD : 0);
        break;
    }
    case W98RW_FS_SET_TIME:
        if (time_wanted(r))
            k = ifs_get_time(h, r->edx & 0xFF, &r->ecx, &r->edx);
        else if (!(k = set_time_args(r)))
            k = ifs_set_time(h, r->edx & 0xFF, r->ecx, r->esi);
        break;
    case W98RW_FS_PATH:
        if (r->ebx <= 1 && path_device(j.a)) {
            k = KFS_DOS;
            break;
        }
        switch (r->ebx) {
        case 0: case 1: case 2: case 3: case 4: case 5: {
            static const u8 ops[] = { JOB_GETATTR, JOB_SETATTR, JOB_DELETE, JOB_DIR, JOB_DIR, JOB_DIR };
            j.op = ops[r->ebx];
            j.arg[0] = r->ebx == 1 ? r->ecx : r->ebx >= 3 ? r->ebx - 3 : 0;
            if (fsd_job(r, &j))
                return 1;
            k = j.k;
            if (!r->ebx && !k) {
                r->ecx = j.f.attr;
                r->edx = j.f.size;
                r->edi = j.f.datetime;
            } else if (r->ebx == 5 && k == E_FNF)
                k = E_PNF;
            break;
        }
        case 6: {
            if (fsd_gate(r))
                return 1;
            u32 n = r->ecx, p = r->edi ? base + r->edi : 0, done, miss;
            if (n > (p ? 4096 : 0x10000) || (p && !mm_user_ok(p, n, 1))) {
                k = E_ACC;
                break;
            }
            KIO_TRY(r, (miss = bc_misses, k = ifs_peek(j.a, r->edx, p ? 4096 : n, (u8 *)p, p ? n : 0, &done)), return 1);
            r->ecx = done;
            r->edx = 2 | (bc_misses != miss);   /* 2: a CD */
            break;
        }
        default: k = 1;
        }
        break;
    case W98RW_FS_RENAME:
        if (fsd_job(r, &j))
            return 1;
        k = j.k;
        break;
    case W98RW_FS_FIND_FIRST: case W98RW_FS_FIND_NEXT: {
        u32 p = base + r->edi;
        if (!mm_user_ok(p, sizeof(struct kfind), 1)) {
            k = E_ACC;
            break;
        }
        struct kfind *kf = (struct kfind *)p;
        if (r->eax == W98RW_FS_FIND_FIRST) {
            j.op = JOB_FIRST;
            j.arg[0] = r->ecx & 0xFF;
            if (fsd_job(r, &j))
                return 1;
            memset(kf, 0, sizeof *kf);
            kf->magic = KFIND_IFS;
            kf->drive = (u32)(j.a[0] - 'A');
            k = j.k == E_NOMORE ? E_FNF : j.k;
            kf->dir = k ? 0 : j.h;
        } else if (!kf->dir)
            k = E_NOMORE;
        else {
            fsd_job_init(&j, JOB_NEXT, IFS_W32);
            j.h = kf->dir;
            if (fsd_job(r, &j))
                return 1;
            if (j.k) {
                ifs_close(kf->dir);
                kf->dir = 0;
                k = E_NOMORE;
            }
        }
        if (!k)
            ifs_kfind(kf, &j.f);
        break;
    }
    case W98RW_FS_SPACE:
        fsd_job_init(&j, JOB_SPACE, IFS_W32);
        j.arg[0] = r->ebx;
        if (fsd_job(r, &j))
            return 1;
        if (!(k = j.k)) {
            r->ebx = j.out[0];
            r->ecx = j.out[1];
            r->edx = j.out[3];
            r->esi = j.out[2];
        }
        break;
    case W98RW_FS_COMMIT:
        if (ifs_commit_parts(r, h, &k))
            return 1;
        break;
    case W98RW_FS_VOLUME: {
        u32 p = base + r->esi;
        if (!mm_user_ok(p, 11, 1)) {
            k = E_ACC;
            break;
        }
        fsd_job_init(&j, JOB_VOLUME, IFS_W32);
        j.arg[0] = r->ebx;
        j.out[1] = VOL_FLAGS;
        j.out[2] = VOL_NAMES;
        if (fsd_job(r, &j))
            return 1;
        memcpy((void *)p, j.f.name83, 11);
        if (!(k = j.k)) {
            r->ecx = j.out[0];
            r->edx = j.out[1] << 16 | kfs_fsd_type(r->ebx);     /* type 0: not FAT */
            r->esi = j.out[2];
        }
        break;
    }
    case W98RW_FS_ADDREF: k = ifs_ref(h); break;
    }
    r->eax = (u32)k;
    return 1;
}

static int ifs_vendor(struct regs *r, u32 base)
{
    u32 op = r->eax;
    int k;
    if (!fsd_used || op == W98RW_FS_READ || op == W98RW_FS_WRITE)
        return ifs_vendor_op(r, base);
    if (fsd_flushed(r, &k))
        return k;
    struct regs in = *r;
    fsd_flush_begin(1);
    k = ifs_vendor_op(r, base);
    return fsd_flush_end(r, &in, k);
}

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

/* KERNEL32 resolves existing long names to aliases. For a new long
 * name it supplies a short basis plus a separate lname. A literal
 * component longer than 8.3 here therefore missed lookup. DOS would
 * truncate it, possibly opening or deleting a different file. Keep
 * that behaviour for DOS callers and for search masks only. */
static int vendor_names(const char *buf, int find)
{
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

static int vendor_path(u32 p, char *buf, u32 size)
{
    int k = ustr(p, buf, size) ? vendor_names(buf, 0) : E_PNF;
    /* a long name stayed long: there is no such file, or no disk to look on */
    if (k && buf[0] && buf[1] == ':') {
        const struct vol *v = kfs_vol((u32)((buf[0] | 0x20) - 'a'));
        if (v && v->none)
            return kfs_none_err(v);
    }
    return k;
}

/* a search's path. Its last part, which may be long, gives way to "*.*"
 * when the kfind has it as a mask. */
static int find_path(u32 p, char *buf, u32 size, int masked)
{
    static char full[260];
    if (!ustr(p, full, sizeof full))
        return E_PNF;
    u32 n = 0, last = 0;
    for (; full[n]; n++)
        if (full[n] == '\\' || full[n] == '/')
            last = n + 1;
    if (masked && last) {
        memcpy(full + last, "*.*", 4);
        n = last + 3;
    }
    if (n >= size)
        return E_PNF;
    memcpy(buf, full, n + 1);
    return vendor_names(buf, 1);
}

/* The call cannot go on without the disk of v, or the user says no:
 * KERNEL32 asks (W98RW_E_DISK) */
static void ask_for(struct regs *r, const struct vol *v)
{
    u32 l[3] = { 0 };
    memcpy(l, v->label, sizeof v->label);
    r->eax = W98RW_E_DISK;
    r->ebx = (v->kept ? v->was : v->drive) | (u32)(v - vols) << 8 | (u32)v->gen << 16;
    r->ecx = v->serial;
    r->edx = l[0];
    r->esi = l[1];
    r->edi = l[2];
    kprintf("kfs: a program waits for disk %04X-%04X in %c:\n", v->serial >> 16, v->serial & 0xFFFF,
            'A' + (r->ebx & 0xFF));
}

/* A Win32 call that may wait, on a removable disk's file h or on a path:
 * is a disk wanted back first (kfskept.c)? What the one that is in is owed
 * is written before the question. 1: r has the answer, or is someone else
 * now. */
static int disk_first(struct regs *r, u32 base, const struct kh *h)
{
    int vi = -1;
    u32 d = r->ebx, dev;
    switch (r->eax) {
    case W98RW_FS_COMMIT:
        if (r->ecx & BC_COMMIT || !r->ebx)
            return 0;               /* made again: the handle may be closed by now */
        /* fall through */
    case W98RW_FS_READ: case W98RW_FS_WRITE:
        if (!h)
            return 0;
        vi = nodes[h->node].vol;
        break;
    case W98RW_FS_OPEN: case W98RW_FS_PATH: case W98RW_FS_RENAME: case W98RW_FS_FIND_FIRST: {
        char c[3];
        if (!mm_user_ok(base + r->esi, 2, 0))
            return 0;
        memcpy(c, (const void *)(uptr)(base + r->esi), 2);
        if (c[1] != ':')
            return 0;
        d = (u32)((c[0] | 0x20) - 'a');
        break;
    }
    case W98RW_FS_SPACE: case W98RW_FS_VOLUME:
        break;
    default:
        return 0;
    }
    const struct vol *v = vi >= 0 ? &vols[vi] : kfs_vol_as_is(d);
    if (!v || !v->rm)
        return 0;
    KIO_TRY(r, vol_look(v), return 1);
    if (vi < 0 && !(v = kfs_vol_as_is(d)))
        return 0;
    dev = kept_dev(v);
    if (!(v = kept_wanted(vi, dev)) || (r->eax == W98RW_FS_COMMIT && !kept_owed(v)))
        return 0;
    u32 failed = disk_is_fd(dev) ? bc_fd_failures(dev) : 0;
    while (disk_is_fd(dev) && !vols_none(dev) && bc_fd_dirty(dev) && bc_fd_failures(dev) == failed) {
        bc_fd_finish(dev);
        int w = kio_wait_fd(r);
        if (w == KIO_SWITCHED)
            return 1;
        if (w == KIO_GO)
            break;
    }
    ask_for(r, v);
    return 1;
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
    const struct lname *ln;
    struct kh *h = handle(r->ebx);
    int k = 0;
    if (ifs_vendor(r, base))
        return;
    if (kio_ctx.kind == KIO_THREAD && disk_first(r, base, h))
        return;
    switch (r->eax) {               /* the calls for a handle */
    case W98RW_FS_CLOSE: case W98RW_FS_SEEK: case W98RW_FS_INFO: case W98RW_FS_SET_TIME: case W98RW_FS_ADDREF:
        if (!h) {
            r->eax = E_HANDLE;
            return;
        }
    }
    switch (r->eax) {
    case W98RW_FS_DRIVES: {
        u32 m = ifs_drive_mask(), rm = ifs_removable_mask();
        for (u32 d = 0; d < 26; d++) {
            struct vol *v = kfs_on ? kfs_vol_as_is(d) : NULL;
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
        if ((k = vendor_path(base + r->esi, a, sizeof a)) != 0)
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
        ln = ulname(base, r->edi, &k);
        if (ln && (r->ecx & 0xF0) != 0x10)
            k = E_NAME;
        if (k)
            break;
        KIO_TRY(r, k = op_open(a, (r->ebx & 0xFFFF) | OPEN_SHARED | OPEN_W32, r->ecx, (u8)r->edx, ln, &f, &taken), return);
        if (k)
            break;
        share_count(f, r->ebx, 1);
        kh[i].used = 1;
        kh[i].mode = (u8)r->ebx;
        kh[i].node = (u16)(f - nodes);
        kh[i].pos = 0;
        kh[i].gen++;
        kh[i].keep_used = 0;
        r->ebx = i + 1;
        r->ecx = taken;
        break;
    }
    case W98RW_FS_CLOSE:
        r->ecx = 0;
        if (!--h->used)
            kh_gone(h);
        else
            r->ecx = nodes[h->node].ranges != NULL;
        break;
    case W98RW_FS_READ: case W98RW_FS_WRITE: {
        u32 n = r->ecx, p = base + r->esi, done = 0;
        int wr = r->eax == W98RW_FS_WRITE;
        if (wr)
            r->ecx = 0;             /* rejected before node_write */
        if (!h || (wr && (r->edi & ROOM_WAIT) && (r->edi & 0x7FFF0000) != ROOM_GEN(h))) {
            k = E_HANDLE;
            break;
        }
        if ((wr && !(h->mode & 3)) || (!wr && (h->mode & 3) == 1)) {
            k = E_ACC;
            break;
        }
        if ((k = range_no(&nodes[h->node], r->ebx, range_win32(), h->pos, n, wr)) != 0) {
            r->ecx = 0;
            break;
        }
        r->ecx = n;                 /* should the call be made again */
        if (wr && kio_ctx.kind == KIO_THREAD && !(r->edi & ROOM_WAIT))
            r->edi = ROOM_WAIT | ROOM_GEN(h);   /* then for this open only */
        if (mm_user_wait(r, p, n))
            return;
        if (wr)
            r->ecx = 0;
        if (!mm_user_ok(p, n, !wr)) {
            r->ecx = 0;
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
            if (kio_ctx.kind == KIO_THREAD && room_wait(r, &r->edi, vols[f->vol].dev, n)) {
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
            if (write_paced(vols[f->vol].dev, done) || (past != bc_direct && vtd_ms() - t0 >= SHORT_MS))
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
    case W98RW_FS_SEEK:
        k = seek(r, &h->pos, nodes[h->node].size);
        break;
    case W98RW_FS_INFO: {
        u32 p = base + r->esi;
        if (!mm_user_ok(p, sizeof(struct kinfo), 1)) {
            k = E_ACC;
            break;
        }
        struct fnode *f = &nodes[h->node];
        struct kinfo *ki = (struct kinfo *)p;
        ki->attr = f->attr;
        ki->size = f->size;
        ki->datetime = (u32)f->date << 16 | f->time;
        ki->drive = vols[f->vol].kept ? vols[f->vol].was : vols[f->vol].drive;
        ki->serial = vols[f->vol].serial;
        ki->index = f->pos.sec << 4 | f->pos.off / 32;
        ki->cdatetime = (u32)f->cdate << 16 | f->ctime;
        ki->adate = f->adate;
        ki->cms = f->cms;
        r->edx = h->mode;
        break;
    }
    case W98RW_FS_SET_TIME:
        if (time_wanted(r)) {
            node_get_time(&nodes[h->node], r->edx & 0xFF, &r->ecx, &r->edx);
            break;
        }
        if (!(k = set_time_args(r)))
            k = !(h->mode & 3) && !(r->edx & FT_DOS) ? E_ACC :
                node_set_time(&nodes[h->node], r->edx & 0xFF, r->ecx, r->esi);
        if (!k && (r->edx & 0xFF) == FT_USED)
            h->keep_used = 1;
        break;
    case W98RW_FS_PATH: {
        if ((k = vendor_path(base + r->esi, a, sizeof a)) != 0)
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
            ln = ulname(base, r->edi, &k);
            if (!k)
                k = op_mkdir(a, 1, ln);
            break;
        }
        case 4: k = op_mkdir(a, 0, NULL); break;
        case 5: KIO_TRY(r, k = op_isdir(a), return); break;
        case 6: {
            u32 n = r->ecx, p = r->edi ? base + r->edi : 0, done, miss;
            if (n > (p ? 4096 : 0x10000) || (p && !mm_user_ok(p, n, 1))) {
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
        if ((k = vendor_path(base + r->esi, a, sizeof a)) != 0 ||
            (k = vendor_path(base + r->edi, b, sizeof b)) != 0)
            break;
        ln = ulname(base, r->edx, &k);
        if (!k)
            k = op_rename(a, b, ln, 1);
        break;
    case W98RW_FS_FIND_FIRST: case W98RW_FS_FIND_NEXT: {
        u32 p = base + r->edi;
        if (!mm_user_ok(p, sizeof(struct kfind), 1)) {
            k = E_ACC;
            break;
        }
        struct kfind *kf = (struct kfind *)p;
        if (r->eax == W98RW_FS_FIND_FIRST && (k = find_path(base + r->esi, a, sizeof a, kf->mask[0] != 0)) != 0)
            break;
        struct dirent e;
        struct dpos pos;
        struct vol *v = NULL;
        KIO_TRY(r, k = find_step(r->eax == W98RW_FS_FIND_FIRST ? a : NULL, (u8)r->ecx, kf, &v, &e, &pos), return);
        if (k)
            break;
        struct fnode *f = node_find((u32)(v - vols), &pos);
        if (f)
            node_entry(f, &e);
        kf->fattr = e.attr;
        kf->size = e.size;
        kf->datetime = (u32)e.date << 16 | e.time;
        kf->cdatetime = (u32)e.cdate << 16 | e.ctime;
        kf->cms = e.ctime_ms;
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
        u32 devices = ~0u, dead = 0;
        int closing = r->edx == W98RW_COMMIT_CLOSE;
        if (kio_ctx.kind == KIO_THREAD && (r->ecx & BC_COMMIT)) {
            /* made again: the handle may be closed by now */
            devices = 1u << (r->ecx & BC_PARTS ? BC_PARTS_DEV(r->ecx) : BC_COMMIT_DEV(r->ecx));
        } else if (r->ebx) {
            r->ecx = 0;
            if (!h) {
                k = E_HANDLE;
                break;
            }
            if (closing && close_writes(&nodes[h->node]) < 0)
                break;
            devices = 1u << vols[nodes[h->node].vol].dev;
            dead = vols[nodes[h->node].vol].dead;
        } else
            r->ecx = 0;
        if (closing ? commit_parts(r, &r->ecx, (u32)__builtin_ctz(devices), 0, &k) : commit(r, &r->ecx, devices, &k))
            return;
        if (dead)
            k = E_GEN;
        /* taken out before all was written, or a third disk is in now */
        if (k && kio_ctx.kind == KIO_THREAD && h) {
            struct vol *v = &vols[nodes[h->node].vol];
            vol_look(v);
            if ((v = kept_wanted((int)(v - vols), 0)) && kept_owed(v)) {
                ask_for(r, v);
                return;
            }
        }
        break;
    }
    case W98RW_FS_VOLUME: {
        struct vol *v = kfs_vol(r->ebx);
        u32 p = base + r->esi;
        if (!v || v->none) {
            k = v ? kfs_none_err(v) : E_DRIVE;
            break;
        }
        if (!mm_user_ok(p, 11, 1)) {
            k = E_ACC;
            break;
        }
        fat_label(v, (u8 *)p);
        r->ecx = v->serial;
        r->edx = VOL_FLAGS << 16 | v->type;
        r->esi = VOL_NAMES;
        break;
    }
    case W98RW_FS_ADDREF:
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
