/* SPDX-License-Identifier: GPL-2.0-or-later
 * Locked byte ranges of open files (LockFile, INT 21h AH=5Ch), as Windows
 * 98 SE has them (docs/cleanroom/disk.md, "Locked byte ranges").
 *
 * A file's node has a list of them, so programs of every kind meet there.
 * A range belongs to an open of the file and a program: file is the open
 * (a kernel handle, IFSMgr's, or the linear address of DOS's SFT entry),
 * who the program (a Win32 process's address space, or a DOS VM). A process
 * that got the handle from another one is another program: it is kept out. */
#include "kernel.h"
#include "kfs.h"
#include "kfsint.h"
#include "ifs.h"
#include "dpmi.h"
#include "../common/vendor/files.h"

struct frange { struct frange *next; u32 lo, hi, file, who; };     /* lo..hi, hi included */

u32 range_win32(void) { return H->cur_as; }
u32 range_dos(void) { return RANGE_DOS | (vm_cur ? (u32)(vm_cur - vms) : 0); }

int range_there(const struct fnode *f, u32 lo, u32 n)
{
    for (const struct frange *r = n ? f->ranges : NULL; r; r = r->next)
        if (r->lo <= lo + (n - 1) && r->hi >= lo)
            return 1;
    return 0;
}

/* anyone else's range among n bytes from lo on */
static int meets(const struct fnode *f, u32 file, u32 who, u32 lo, u32 n)
{
    if (!n)
        return 0;
    u32 hi = n - 1 > ~lo ? ~0u : lo + (n - 1);
    for (const struct frange *r = f->ranges; r; r = r->next)
        if (r->lo <= hi && r->hi >= lo && (r->file != file || r->who != who))
            return 1;
    return 0;
}

/* What a read asks for past the end of the file does not count; a write of
 * nothing moves the end to pos: what goes or is added */
int range_check(const struct fnode *f, u32 file, u32 who, u32 pos, u32 n, int write)
{
    u32 size = f->size, lo = pos;
    if (!write)
        n = pos >= size ? 0 : n < size - pos ? n : size - pos;
    else if (!n) {
        lo = pos < size ? pos : size;
        n = pos < size ? size - pos : pos - size;
    }
    return meets(f, file, who, lo, n) ? E_LOCK : 0;
}

int range_lock(struct fnode *f, u32 file, u32 who, u32 lo, u32 n)
{
    if (!n || n - 1 > ~lo || range_there(f, lo, n))
        return E_LOCK;              /* one's own ranges are in the way too */
    struct frange *r = heap_alloc(sizeof *r, 0);
    if (!r)
        return E_MEM;
    *r = (struct frange){ f->ranges, lo, lo + (n - 1), file, who };
    f->ranges = r;
    return 0;
}

/* exactly a range that was locked */
int range_unlock(struct fnode *f, u32 file, u32 who, u32 lo, u32 n)
{
    for (struct frange **p = &f->ranges; *p; p = &(*p)->next) {
        struct frange *r = *p;
        if (r->lo == lo && n && r->hi == lo + (n - 1) && r->file == file && r->who == who) {
            *p = r->next;
            heap_free(r);
            return 0;
        }
    }
    return E_LOCK;
}

/* the open is closed (by program who, or for good: RANGE_ALL) */
void range_drop(struct fnode *f, u32 file, u32 who)
{
    for (struct frange **p = &f->ranges; *p;) {
        struct frange *r = *p;
        if ((file == RANGE_ALL || r->file == file) && (who == RANGE_ALL || r->who == who)) {
            *p = r->next;
            heap_free(r);
        } else
            p = &r->next;
    }
}

/* An IFSMgr handle h; f NULL: another FSD's file, which has no ranges */
int kfs_range_no(struct fnode *f, u32 h, int win32, u32 pos, u32 n, int write)
{
    return f ? range_no(f, h, win32 ? range_win32() : range_dos(), pos, n, write) : 0;
}

void kfs_range_closed(struct fnode *f, u32 h)
{
    if (f)
        range_drop(f, h, RANGE_ALL);
}

/* a page of a view: any range on it keeps it from being read, the ones of
 * the program that made the view too */
int kfs_node_range(void *n, u32 pos, u32 len) { return range_there(n, pos, len); }

/* Vendor API 481h, KERNEL32's ranges: EBX handle, ECX what to do, ESI the
 * first byte, EDI how many */
void kfs_range_call(struct regs *r)
{
    u32 pos, who = range_win32();
    if (r->ecx == W98RW_RANGE_GONE) {
        range_who_gone(r->esi);
        r->eax = 0;
        return;
    }
    int fsd = r->ebx >= IFS_HANDLE0;
    struct fnode *f = fsd ? ifs_node(r->ebx) : kfs_handle_file(r->ebx, &pos);
    if (fsd && !f) {
        /* no ranges there: a CD takes every lock, as on Windows 98 */
        r->eax = ifs_pos(r->ebx) ? 0 : E_HANDLE;
        return;
    }
    if (!f) {
        r->eax = E_HANDLE;
        return;
    }
    if (fsd)
        pos = *ifs_pos(r->ebx);
    int k = 0;
    switch (r->ecx) {
    case W98RW_RANGE_LOCK: k = range_lock(f, r->ebx, who, r->esi, r->edi); break;
    case W98RW_RANGE_UNLOCK: k = range_unlock(f, r->ebx, who, r->esi, r->edi); break;
    case W98RW_RANGE_READ: k = range_no(f, r->ebx, who, pos, r->edi, 0); break;
    case W98RW_RANGE_WRITE: k = range_no(f, r->ebx, who, pos, r->edi, 1); break;
    case W98RW_RANGE_LEAVE: range_drop(f, r->ebx, r->esi); break;
    default: k = 1;
    }
    r->eax = (u32)k;
}
