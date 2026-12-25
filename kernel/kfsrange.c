/* SPDX-License-Identifier: GPL-2.0-or-later
 * Locked byte ranges of open files (LockFile, INT 21h AH=5Ch), as Windows
 * 98 SE has them (docs/cleanroom/disk.md, "Locked byte ranges").
 *
 * A file has a list of them, so programs of every kind meet there: the
 * kernel's node of a FAT file, or a file system driver's own record, whose
 * list IFSMgr's services keep (IFSMgr_LockFile and the others, below).
 * A range belongs to an open of the file and a program: file is the open
 * (a kernel handle, the linear address of DOS's SFT entry, or what the FSD
 * gives: a pointer to its record of the open), who the program (a Win32
 * process or a DOS VM: ir_pid). A process that got the handle from another
 * one is another program: it is kept out. */
#include "kernel.h"
#include "kfs.h"
#include "kfsint.h"
#include "ifs.h"
#include "ifsfsd.h"
#include "dpmi.h"
#include "../common/vendor/files.h"

struct frange {                     /* lo..hi, hi included; how: LOCKF_* */
    struct frange *next;
    u32 lo, hi, file, who, how;
};

u32 range_win32(void) { return RANGE_W32 + H->cur_as; }
u32 range_dos(void) { return vm_cur ? (u32)(vm_cur - vms) + 1 : 1; }

static u32 last_of(u32 lo, u32 n) { return n - 1 > ~lo ? ~0u : lo + (n - 1); }

static int touches(const struct frange *r, u32 lo, u32 hi)
{
    return r->lo <= hi && r->hi >= lo;
}

int range_there(const struct frange *r, u32 lo, u32 n)
{
    for (; r && n; r = r->next)
        if (touches(r, lo, last_of(lo, n)))
            return 1;
    return 0;
}

static int owned(const struct frange *r, u32 file, u32 who) { return r->file == file && r->who == who; }

/* Does a range forbid open file of program who to read or write lo..hi? A
 * read lock (NetWare's) lets everybody read; its owner may write. */
static int meets(const struct frange *r, u32 file, u32 who, u32 lo, u32 hi, int write)
{
    for (; r; r = r->next)
        if (touches(r, lo, hi) && !owned(r, file, who) && (write || !(r->how & LOCKF_RD)))
            return 1;
    return 0;
}

/* What a read asks for past the end of the file (it has size bytes) does
 * not count; a write of nothing moves the end to pos: what goes or is
 * added */
int range_check(const struct frange *l, u32 size, u32 file, u32 who, u32 pos, u32 n, int write)
{
    u32 lo = pos;
    if (!write)
        n = pos >= size ? 0 : n < size - pos ? n : size - pos;
    else if (!n) {
        lo = pos < size ? pos : size;
        n = pos < size ? size - pos : pos - size;
    }
    return n && meets(l, file, who, lo, last_of(lo, n), write) ? E_LOCK : 0;
}

/* how: DOS's lock meets no other, one's own neither. NetWare's (LOCKF_NW)
 * may overlap one's own of its kind, and read locks (LOCKF_RD) anybody's
 * read locks; just the same bytes again change one's own lock. */
int range_lock(struct frange **l, u32 file, u32 who, u32 lo, u32 n, u32 how)
{
    if (!n || n - 1 > ~lo)
        return E_LOCK;
    u32 hi = lo + (n - 1);
    struct frange *mine = NULL;
    how &= LOCKF_NW | LOCKF_RD;
    for (struct frange *r = *l; r; r = r->next) {
        if (!touches(r, lo, hi))
            continue;
        if (!(how & r->how & LOCKF_NW) || (!owned(r, file, who) && !(how & r->how & LOCKF_RD)))
            return E_LOCK;
        if (r->lo == lo && r->hi == hi && owned(r, file, who))
            mine = r;
    }
    if (mine) {
        mine->how = how | (mine->how & LOCKF_INACTIVE);
        return 0;
    }
    struct frange *r = heap_alloc(sizeof *r, 0);
    if (!r)
        return E_MEM;
    *r = (struct frange){ *l, lo, hi, file, who, how };
    *l = r;
    return 0;
}

/* exactly a range that was locked, and NetWare's as the kind it is now */
int range_unlock(struct frange **l, u32 file, u32 who, u32 lo, u32 n, u32 how)
{
    for (struct frange **p = l; *p; p = &(*p)->next) {
        struct frange *r = *p;
        u32 kind = (r->how | how) & LOCKF_NW ? LOCKF_NW | LOCKF_RD : 0;
        if (n && r->lo == lo && r->hi == lo + (n - 1) && owned(r, file, who) && !((r->how ^ how) & kind)) {
            *p = r->next;
            heap_free(r);
            return 0;
        }
    }
    return E_LOCK;
}

/* the open is closed (by program who, or for good: RANGE_ALL) */
void range_drop(struct frange **l, u32 file, u32 who)
{
    for (struct frange **p = l; *p;) {
        struct frange *r = *p;
        if ((file == RANGE_ALL || r->file == file) && (who == RANGE_ALL || r->who == who)) {
            *p = r->next;
            heap_free(r);
        } else
            p = &r->next;
    }
}

/* ------------------------------------------------- the kernel's FAT FSD */

int kfs_fsd_range(void *n, u32 file, u32 who, u32 pos, u32 len, int write)
{
    return range_no(n, file, who, pos, len, write);
}

int kfs_fsd_lock(void *n, u32 file, u32 who, u32 lo, u32 len, u32 how)
{
    return range_lock(&((struct fnode *)n)->ranges, file, who, lo, len, how);
}

int kfs_fsd_unlock(void *n, u32 file, u32 who, u32 lo, u32 len)
{
    return range_unlock(&((struct fnode *)n)->ranges, file, who, lo, len, LOCKF_DOS);
}

/* who 0: whoever locked them */
void kfs_fsd_unlock_all(void *n, u32 file, u32 who)
{
    range_drop(&((struct fnode *)n)->ranges, file, who ? who : RANGE_ALL);
}

/* a page of a view: any range on it keeps it from being read, the ones of
 * the program that made the view too */
int kfs_node_range(void *n, u32 pos, u32 len) { return range_there(((struct fnode *)n)->ranges, pos, len); }

/* ------------------------------------- IFSMgr's services for other FSDs
 *
 * IFSMgr_CheckAccessConflict to IFSMgr_UnassignLockList (52h-59h), C calls,
 * as the DDK describes them (docs/cleanroom/ifsmgr.md): the FSD keeps the
 * head of a file's list and asks before each transfer. */

/* 53h (54h has the same arguments): inst is the FSD's record of the open */
static u32 c_lock(struct frange **l, u32 lo, u32 n, u32 owner, u32 inst, u32 how)
{
    return (u32)range_lock(l, inst, owner, lo, n, how);
}

static u32 c_unlock(struct frange **l, u32 lo, u32 n, u32 owner, u32 inst, u32 how)
{
    return (u32)range_unlock(l, inst, owner, lo, n, how);
}

/* 55h: owner 0 is every program, inst 0 every open */
static u32 c_remove(struct frange **l, u32 owner, u32 inst)
{
    range_drop(l, inst ? inst : RANGE_ALL, owner ? owner : RANGE_ALL);
    return 0;
}

/* 56h: a transfer of nothing meets no range; an FSD that cuts a file asks
 * for the bytes that go */
static u32 c_check(const struct frange *l, u32 lo, u32 n, u32 owner, u32 inst, u32 op)
{
    return n && meets(l, inst, owner, lo, last_of(lo, n), !(op & LOCKF_RD)) ? E_LOCK : 0;
}

static u32 c_count(const struct frange *l, u32 inst)
{
    u32 k = 0;
    for (; l; l = l->next)
        k += l->file == inst;
    return k;
}

/* 59h marks the ranges of a file that a volume lock closes; they go on
 * keeping others out. 58h: the file is open again, and the marked ranges of
 * an open are the new record's */
static u32 c_reassign(struct frange *l, u32 was, u32 now)
{
    for (; l; l = l->next)
        if ((l->how & LOCKF_INACTIVE) && l->file == was) {
            l->file = now;
            l->how &= ~LOCKF_INACTIVE;
        }
    return 0;
}

static u32 c_unassign(struct frange *l)
{
    for (; l; l = l->next)
        l->how |= LOCKF_INACTIVE;
    return 0;
}

struct PK fmode { u32 uid, cookie0, cookie1; u16 mode, attr; };

/* 52h: may the file be opened as *want says? next fills in one of its opens
 * after the other and gives 0 after the last. Two opens in compatibility
 * mode never clash; against another mode such an open denies the others
 * writing, and has read access as well if it has write access. With hard
 * it clashes with every other mode. */
static u32 fsd_mode(u32 m) { return m & 0x70 ? m : m & 3 ? 0x22 : 0x20; }

static u32 c_conflict(u32 hard, const struct fmode *want, int (*next)(struct fmode *, u32), u32 cookie)
{
    struct fmode has;
    u32 clash = 0;
    for (;;) {
        memset(&has, 0, sizeof has);
        if (clash || !next(&has, cookie))
            break;
        int a = !(want->mode & 0x70), b = !(has.mode & 0x70);
        clash = a && b ? 0 : (hard && a != b) || share_clash(fsd_mode(want->mode), fsd_mode(has.mode));
    }
    __asm__ volatile("cli; cld" ::: "memory");
    return clash ? E_SHARE : 0;
}

INIT void range_services(u32 *tab)
{
    tab[0x52] = (u32)c_conflict;
    tab[0x53] = (u32)c_lock;
    tab[0x54] = (u32)c_unlock;
    tab[0x55] = (u32)c_remove;
    tab[0x56] = (u32)c_check;
    tab[0x57] = (u32)c_count;
    tab[0x58] = (u32)c_reassign;
    tab[0x59] = (u32)c_unassign;
}

/* Vendor API 481h, KERNEL32's ranges: EBX handle, ECX what to do, ESI the
 * first byte, EDI how many */
void kfs_range_call(struct regs *r)
{
    u32 h = r->ebx, pos, who = range_win32();
    int fsd = h >= IFS_HANDLE0, k = 0;
    if (r->ecx == W98RW_RANGE_GONE) {
        range_who_gone(RANGE_W32 + r->esi);
        ifs_unlock_all(0, RANGE_W32 + r->esi);
        r->eax = 0;
        return;
    }
    struct fnode *f = fsd ? NULL : kfs_handle_file(h, &pos);
    if (fsd ? !ifs_pos(h) : !f) {
        r->eax = E_HANDLE;
        return;
    }
    switch (r->ecx) {
    case W98RW_RANGE_LOCK: case W98RW_RANGE_UNLOCK: {
        int un = r->ecx == W98RW_RANGE_UNLOCK;
        k = fsd ? ifs_lock(h, un, 0, r->esi, r->edi) :
            un ? range_unlock(&f->ranges, h, who, r->esi, r->edi, LOCKF_DOS) :
            range_lock(&f->ranges, h, who, r->esi, r->edi, LOCKF_DOS);
        break;
    }
    case W98RW_RANGE_READ: case W98RW_RANGE_WRITE: {
        int wr = r->ecx == W98RW_RANGE_WRITE;
        k = fsd ? ifs_locked(h, *ifs_pos(h), r->edi, wr) : range_no(f, h, who, pos, r->edi, wr);
        break;
    }
    case W98RW_RANGE_LEAVE:
        if (fsd)
            ifs_unlock_all(h, RANGE_W32 + r->esi);
        else
            range_drop(&f->ranges, h, RANGE_W32 + r->esi);
        break;
    default: k = 1;
    }
    r->eax = (u32)k;
}
