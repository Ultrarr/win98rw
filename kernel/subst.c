/* SPDX-License-Identifier: GPL-2.0-or-later
 * SUBST drives: a drive letter that stands for a directory
 * (docs/cleanroom/subst.md).
 *
 * Like Windows 98's, they belong to the system and not to one DOS machine:
 * made by DefineDosDevice or by a DOS program (INT 21h AX=71AAh, lfn.c),
 * every program sees them. DOS has such a drive in its table as an ordinary
 * redirected one with a current directory of its own, so its calls come
 * here under the drive's own letter. The file calls of kfs.c and ifsmgr.c
 * put the directory in front of a path where they take it apart
 * (subst_path), and kfs_vol and ifs_drive answer for the drive the
 * directory is on (subst_drive).
 *
 * A directory on a drive that DOS serves (a floppy drive of the BIOS) is
 * not ours to look in: there the drive's entry is what DOS's own SUBST
 * makes, and DOS puts the directory in front of the path. */
#include "kernel.h"
#include "bootinfo.h"
#include "vmmint.h"
#include "kfs.h"
#include "../common/vendor/files.h"

struct subst {
    char show[SUBST_MAX];               /* the directory as programs are told it: "C:\DIR" */
    char real[SUBST_REAL];              /* the same in 8.3 names, "C:" for a root */
    int dos;                            /* DOS puts it in front of the paths */
};
static struct subst *subs[26];

/* Drives made and gone since they were last asked for (USER32 tells the
 * programs, WM_DEVICECHANGE): bits 0-25 the drive's, bit 31 set: gone */
#define EVENTS 16
static u32 ev[EVENTS], ev_n;

static u32 slen(const char *s)
{
    u32 n = 0;
    while (s[n])
        n++;
    return n;
}

static void drop(void)                  /* the oldest change */
{
    ev_n--;
    for (u32 i = 0; i < ev_n; i++)
        ev[i] = ev[i + 1];
}

static void changed(u32 d, int gone)
{
    if (ev_n == EVENTS) {               /* nobody asks: the oldest go */
        drop();
    }
    ev[ev_n++] = 1u << d | (gone ? SUBST_GONE : 0);
    sched_hint.msgsrv_start |= HINT_DRIVES;
}

/* the drive a drive's files are on: another one for a SUBST drive */
u32 subst_drive(u32 d)
{
    return d < 26 && subs[d] && !subs[d]->dos ? (u32)(subs[d]->real[0] - 'A') : d;
}

int subst_is(u32 d) { return d < 26 && subs[d]; }

/* a drive that is a directory of ours: no volume label is found in it */
int subst_dir(u32 d) { return d < 26 && subs[d] && !subs[d]->dos && subs[d]->real[2]; }

/* rest goes up out of its root with ".." */
static int climbs(const char *rest)
{
    int depth = 0;
    while (*rest) {
        u32 n = 0;
        while (rest[n] && rest[n] != '\\' && rest[n] != '/')
            n++;
        if (n == 2 && rest[0] == '.' && rest[1] == '.') {
            if (--depth < 0)
                return 1;
        } else if (n && !(n == 1 && rest[0] == '.'))
            depth++;
        rest += n + (rest[n] != 0);
    }
    return 0;
}

/* A full path ("X:\A") with the directory in front when its drive is a
 * SUBST drive (in buf, SUBST_REAL + 262 bytes), else full itself. *root is set
 * when it names the root of the SUBST drive, which has a name on the disk
 * and still is a root: it cannot be removed or renamed. */
const char *subst_path(const char *full, char *buf, int *root)
{
    u32 d = (u32)((u8)full[0] | 0x20) - 'a';
    if (root)
        *root = 0;
    if (d >= 26 || !subs[d] || subs[d]->dos || full[1] != ':')
        return full;
    const char *rest = full + 2, *real = subs[d]->real;
    while (*rest == '\\' || *rest == '/')
        rest++;
    if (climbs(rest))
        return "?:\\";                  /* not found: the drive's root has nothing above it */
    u32 n = slen(real), m = slen(rest);
    memcpy(buf, real, n);
    if (root)
        *root = !m && n > 2;
    if (m > 260)
        m = 260;                        /* no caller's path is that long */
    if (m || n == 2)
        buf[n++] = '\\';
    memcpy(buf + n, rest, m);
    buf[n + m] = 0;
    return buf;
}

/* what drive d stands for, NULL if it is not a SUBST drive; *real the same
 * in 8.3 names ("C:" for a root) */
const char *subst_of(u32 d, const char **real)
{
    if (d >= 26 || !subs[d])
        return NULL;
    if (real)
        *real = subs[d]->real;
    return subs[d]->show;
}

/* Make drive d of the directory (checked by the caller: lfn_subst). dos:
 * DOS serves its drive. 0, or a DOS error. */
int subst_make(u32 d, const char *show, const char *real, int dos)
{
    u32 n = slen(show), m = slen(real);
    if (d >= 26 || subs[d] || n >= SUBST_MAX || m >= SUBST_REAL)
        return m >= SUBST_REAL || n >= SUBST_MAX ? E_PNF : E_DRIVE;
    struct subst *s = heap_alloc(sizeof *s, 1);
    if (!s)
        return 8;
    if (!kfs_cds_subst(d, dos ? real : NULL)) {
        heap_free(s);
        return E_DRIVE;                 /* past LASTDRIVE, or another drive's letter */
    }
    memcpy(s->show, show, n + 1);
    memcpy(s->real, real, m + 1);
    s->dos = dos;
    subs[d] = s;
    changed(d, 0);
    return 0;
}

int subst_remove(u32 d)
{
    if (d >= 26 || !subs[d])
        return E_DRIVE;
    kfs_cds_unsubst(d);
    heap_free(subs[d]);
    subs[d] = NULL;
    changed(d, 1);
    return 0;
}

/* Vendor call 480h (KERNEL32), EBX the drive, ECX what to do:
 *   0 make it, ESI -> the directory (DOS code page): EAX = a DOS error
 *   1 remove it
 *   2 ask: ESI -> SUBST_MAX + SUBST_REAL bytes: the directory, and at
 *     SUBST_MAX the same in 8.3 names; error 2 if it is none
 *   3 the oldest change not told yet -> EBX (0: no more) */
void subst_vendor_call(struct regs *r)
{
    u32 p = dpmi_sel_base((u16)r->ds) + r->esi, d = r->ebx;
    char a[260];
    switch (r->ecx) {
    case 0: {
        u32 i = 0;
        for (; i < sizeof a; i++)
            if (((!i || !((p + i) & 0xFFF)) && !mm_user_ok(p + i, 1, 0)) || !(a[i] = *(const char *)(p + i)))
                break;
        r->eax = i == sizeof a || a[i] ? E_PNF : (u32)lfn_subst(d, a, 1);
        return;
    }
    case 1:
        r->eax = (u32)subst_remove(d);
        return;
    case 2: {
        const char *real, *show = subst_of(d, &real);
        if (!show || !mm_user_ok(p, SUBST_MAX + SUBST_REAL, 1)) {
            r->eax = 2;
            return;
        }
        memcpy((void *)p, show, slen(show) + 1);
        memcpy((void *)(p + SUBST_MAX), real, slen(real) + 1);
        r->eax = 0;
        return;
    }
    case 3:
        r->ebx = 0;
        if (ev_n) {
            r->ebx = ev[0];
            drop();
        }
        if (!ev_n)
            sched_hint.msgsrv_start &= ~HINT_DRIVES;
        r->eax = 0;
        return;
    }
    r->eax = 1;
}
