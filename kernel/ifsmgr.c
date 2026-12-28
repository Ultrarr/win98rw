/* SPDX-License-Identifier: GPL-2.0-or-later
 * The installable file system manager (IFSMgr, device 40h), built into the
 * kernel (docs/cleanroom/ifsmgr.md).
 *
 * File system drivers are VxDs written to the DDK's FSD interface: they
 * register a mount entry point, and IFSMgr asks each of them in turn to
 * mount a volume that IOS found (its volume request parameters, the VRP,
 * lead to the device). The one that knows the format hands back its
 * volume handle and a table of volume functions (open, find, delete,
 * ...); an open file or a search hands back a handle and its own table
 * (read, write, seek, close, ...). Every call is an I/O request (IOREQ)
 * with the path parsed into Unicode path elements.
 *
 * Here the FAT volumes the kernel serves itself (kfs.c) stay with the
 * kernel; IFSMgr mounts the rest: partitions of other types, CD-ROM
 * drives that a port driver and CDTSD present, any drive IOS gives a
 * letter to. Their files are reached from Win32 (the vendor API, kfsw32.c),
 * from DOS (the redirector, kfsdos.c), and from VxDs (IFSMgr_Ring0_FileIO).
 * File system API hooks (IFSMgr_InstallFileSystemApiHook) see those
 * requests.
 *
 * There are no ring-0 threads: IFSMgr_Block waits for its wakeup with
 * interrupts on, polling IOS; events run from the timer tick. */
#include "kernel.h"
#include "vmmint.h"
#include "kfs.h"
#include "ios.h"
#include "ifs.h"
#include "cptab.h"
#include "ifsfsd.h"
#include "../common/vendor/files.h"
#include "../common/vendor/registry.h"
#include "../common/mask.h"

#pragma GCC diagnostic ignored "-Waddress-of-packed-member"

/* ------------------------------------------------------------- our state */

#define NSVC 124
static u32 ifs_tab[NSVC];
struct ddb ifs_ddb = { .req_device = 0x40, .name = "IFSMGR  " };
static int ifs_log;

#define MAX_PROV 16
static struct prov { u32 fn; u8 type, prio, dflt; } provs[MAX_PROV];  /* local FSDs, highest priority first */
static u32 nprov;
static u32 nother;                  /* network, mailslot and character FSDs: counted, never called */

/* A mounted volume. The one in the drive is ivol[].v; a disc taken out
 * keeps its volume while a file or a search on it is open. */
struct fsvol {
    u8 used, drive, prov;
    u8 refused;                     /* ifs_vol_refused */
    u32 handles;                    /* open files and searches */
    u32 rh;                         /* the FSD's volume handle */
    struct volfunc *vf;
    struct vrp *vrp;
    u32 serial;                     /* 0: not asked yet */
};
#define MAX_FSVOL 40
static struct fsvol fsvols[MAX_FSVOL];

static struct ivol {
    struct fsvol *v;                /* what is mounted, NULL: nothing */
    u8 removable;
    u8 claimed;                     /* it is in DOS's drive table */
    u8 fresh;                       /* a disc no DOS program was told of (MSCDEX's media changed) */
    struct vrp *none;               /* the drive's VRP while no file system has its disc */
    u32 tried;                      /* vtd_ms of the last failed mount (not a removable drive's) */
    u32 checked;                    /* vtd_ms of the last media check */
} ivol[26];

#define MAX_IH 64
static struct ih {
    u8 kind;                        /* 0 free, 1 file, 2 search, 3 a kernel (kfs) file for ring 0 */
    u8 refs, drive, lfn;
    u8 vm, who;                     /* the VM that opened it (its number + 1) and IFS_DOS, _W32 or _R0 */
    u8 locks;                       /* programs have locked ranges of it (another FSD's file) */
    u8 pages;                       /* fmap.c has it (one of refs) */
    u8 wrote;                       /* written to since its last commit */
    u32 opened;                     /* a number of this open */
    u32 fh, pos, size, mode;
    void *kf;                       /* kind 3 */
    struct fsvol *v;                /* kinds 1 and 2: the volume it is on */
    struct hndlfunc hf;
} ihs[MAX_IH];

/* ----------------------------------------------------------- code pages */

static u32 oemcp, acp;

#define HI(cp, o) case cp: return cp_hi_##cp;
#define REV(cp, o) case cp: return cp_rev_##cp;
static const unsigned short *cp_hi(u32 cp) { switch (cp) { CP_TABLES(HI) } return cp_hi_437; }
static const unsigned int *cp_rev(u32 cp) { switch (cp) { CP_TABLES(REV) } return cp_rev_437; }

static u32 reg_cp(const char *name, u32 dflt)
{
    u32 key = 0;
    u32 a[6] = { 0x80000002u, (u32)"System\\CurrentControlSet\\Control\\Nls\\CodePage", (u32)&key };
    if (config_reg_call(VMM_REG_OPEN_KEY, a))
        return dflt;
    char buf[16];
    u32 type = 0, n = sizeof buf - 1;
    u32 q[6] = { key, (u32)name, 0, (u32)&type, (u32)buf, (u32)&n };
    u32 v = 0;
    if (!config_reg_call(VMM_REG_QUERY_VALUE_EX, q) && n < sizeof buf) {
        buf[n] = 0;
        for (u32 i = 0; buf[i] >= '0' && buf[i] <= '9'; i++)
            v = v * 10 + (u32)(buf[i] - '0');
    }
    u32 c[1] = { key };
    config_reg_call(VMM_REG_CLOSE_KEY, c);
    return v == 437 || v == 850 || v == 866 || v == 1250 || v == 1251 || v == 1252 ? v : dflt;
}

static void cp_init(void)
{
    if (oemcp)
        return;
    oemcp = reg_cp("OEMCP", 437);
    acp = reg_cp("ACP", oemcp == 866 ? 1251 : 1252);
}

static u16 to_uni(u8 b, int oem)
{
    cp_init();
    return b < 0x80 ? b : cp_hi(oem ? oemcp : acp)[b - 0x80];
}

/* 0 if the code page has no such character */
static u8 from_uni(u16 c, int oem)
{
    if (c < 0x80)
        return (u8)c;
    cp_init();
    const unsigned int *r = cp_rev(oem ? oemcp : acp);
    u32 lo = 0, hi = 128;
    while (lo < hi) {
        u32 m = (lo + hi) / 2;
        u32 u = r[m] >> 8;
        if (u == c)
            return (u8)r[m];
        if (u < c)
            lo = m + 1;
        else
            hi = m;
    }
    return 0;
}

/* upper case: ASCII, Latin-1, Latin Extended-A, Greek, Cyrillic (our choice
 * of ranges: the code pages we carry) */
static u16 upc(u16 c)
{
    if (c >= 'a' && c <= 'z')
        return (u16)(c - 32);
    if (c < 0xE0)
        return c;
    if (c <= 0xFE)
        return c == 0xF7 ? c : (u16)(c - 32);
    if (c == 0xFF)
        return 0x178;
    if (c >= 0x100 && c <= 0x17F) {
        if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E))
            return (c & 1) ? c : (u16)(c - 1);
        if (c == 0x131 || c == 0x138 || c == 0x149 || c == 0x17F)
            return c;
        return (c & 1) ? (u16)(c - 1) : c;
    }
    if (c >= 0x3B1 && c <= 0x3C9 && c != 0x3C2)
        return (u16)(c - 32);
    if (c >= 0x430 && c <= 0x44F)
        return (u16)(c - 32);
    if (c >= 0x450 && c <= 0x45F)
        return (u16)(c - 80);
    return c;
}

/* --------------------------------------------------------------- paths */

#define PP_MAX 1100
struct rq {
    struct ioreq ir;
    struct fsvol *v;                /* the volume it goes to */
    u8 pp[PP_MAX], pp2[PP_MAX];
    u16 ufn[262], up[262];
    struct hndlfunc hf;
};

static int bad83(u16 c) { return c == '+' || c == ',' || c == ';' || c == '=' || c == '[' || c == ']' || c == ' '; }

/* the path parsing flags of one element (Unicode, n characters) */
static u32 elem_flags(const u16 *u, u32 n)
{
    u32 fl = 0, dots = 0, dot = n, ok = n >= 1;
    for (u32 i = 0; i < n; i++) {
        if (u[i] == '*')
            fl |= FILE_FLAG_HAS_STAR | FILE_FLAG_WILDCARDS;
        if (u[i] == '?')
            fl |= FILE_FLAG_WILDCARDS;
        if (u[i] == '.') {
            dots++;
            dot = i;
            fl |= FILE_FLAG_HAS_DOT;
        }
        if (bad83(u[i]))
            ok = 0;
    }
    if (dots > 1 || dot > 8 || dot == 0 || (dot < n && n - dot - 1 > 3) || (dot == n && n > 8))
        ok = 0;
    if (n == 1 && u[0] == '.')
        ok = 1;
    if (n == 2 && u[0] == '.' && u[1] == '.')
        ok = 1;
    if (!ok)
        fl |= FILE_FLAG_IS_LFN | FILE_FLAG_LONG_PATH;
    return fl;
}

/* "X:\a\b" (code page bytes) into a parsed path, the case-kept last name
 * and the whole path in Unicode; 0 or a DOS error. A DOS (short name)
 * call gets "*" spread out to "?" as in an FCB. */
static int parse(const char *full, u8 *pp, u16 *ufn, u16 *up, int lfn, int oem, u32 *flags)
{
    u32 n = 0;
    while (full[n] && n < 259) {
        up[n] = to_uni((u8)full[n], oem);
        n++;
    }
    up[n] = 0;
    if (full[n] || n < 2 || full[1] != ':')
        return 3;
    u32 o = 4, last = 4, fl = lfn ? FILE_FLAG_KEEP_CASE : 0, lastfl = 0;
    u32 stack[64], depth = 0;
    ufn[0] = 0;
    u32 i = 2;
    while (i < n) {
        while (i < n && (up[i] == '\\' || up[i] == '/'))
            i++;
        if (i >= n)
            break;
        u32 s = i;
        while (i < n && up[i] != '\\' && up[i] != '/')
            i++;
        u32 e = i;
        int is_last = 1;
        for (u32 j = i; j < n; j++)
            if (up[j] != '\\' && up[j] != '/')
                is_last = 0;
        if (e - s == 1 && up[s] == '.')
            continue;
        if (e - s == 2 && up[s] == '.' && up[s + 1] == '.') {
            if (!depth)
                return 3;
            o = stack[--depth];
            continue;
        }
        u16 c[262];
        u32 m = 0;
        int wild = 0;
        for (u32 j = s; j < e; j++) {
            u16 ch = up[j];
            if (ch < 0x20 || ch == '"' || ch == '<' || ch == '>' || ch == '|' || ch == ':')
                return is_last ? 2 : 3;
            if (ch == '*' || ch == '?')
                wild = 1;
            c[m++] = ch;
        }
        if (wild && !is_last)
            return 3;
        if (!wild) {
            while (m && (c[m - 1] == '.' || c[m - 1] == ' '))
                m--;
        } else {
            while (m && c[m - 1] == ' ')
                m--;
            while (m > 1 && c[m - 1] == '.' && c[m - 2] == '.')
                m--;
        }
        if (!m)
            return is_last ? 2 : 3;
        if (!lfn && wild) {         /* the 8.3 form: "*" fills its part with "?" */
            u16 f[11];
            u32 k = 0, j = 0;
            for (; j < m && c[j] != '.' && k < 8; j++)
                if (c[j] == '*')
                    while (k < 8) f[k++] = '?';
                else
                    f[k++] = c[j];
            while (k < 8) f[k++] = ' ';
            while (j < m && c[j] != '.') j++;
            if (j < m) j++;
            for (; j < m && k < 11; j++)
                if (c[j] == '*')
                    while (k < 11) f[k++] = '?';
                else
                    f[k++] = c[j];
            while (k < 11) f[k++] = ' ';
            m = 0;
            for (k = 0; k < 8 && f[k] != ' '; k++) c[m++] = f[k];
            if (f[8] != ' ') {
                c[m++] = '.';
                for (k = 8; k < 11 && f[k] != ' '; k++) c[m++] = f[k];
            }
        }
        if (o + 2 + 2 * m + 2 > PP_MAX || depth >= 64)
            return 3;
        u32 efl = elem_flags(c, m);
        fl |= efl & FILE_FLAG_LONG_PATH;
        stack[depth++] = o;
        last = o;
        *(u16 *)(pp + o) = (u16)(2 + 2 * m);
        for (u32 j = 0; j < m; j++)
            *(u16 *)(pp + o + 2 + 2 * j) = upc(c[j]);
        o += 2 + 2 * m;
        if (is_last) {
            memcpy(ufn, c, 2 * m);
            ufn[m] = 0;
            lastfl = efl;
        }
    }
    if (o == 4)
        last = 4, lastfl = 0, ufn[0] = 0;
    else if (!ufn[0]) {             /* ".." last: the element left at the end */
        u32 len = (*(u16 *)(pp + last) - 2) / 2;
        memcpy(ufn, pp + last + 2, 2 * len);
        ufn[len] = 0;
        lastfl = elem_flags(ufn, len);
    }
    *(u16 *)pp = (u16)o;
    *(u16 *)(pp + 2) = (u16)last;
    *(u16 *)(pp + o) = 0;
    *flags = fl | (lastfl & (FILE_FLAG_WILDCARDS | FILE_FLAG_HAS_STAR | FILE_FLAG_HAS_DOT | FILE_FLAG_IS_LFN));
    return 0;
}

/* --------------------------------------------------------- FSD calls */

static u32 hook_base(u32 fn, int id, int drive, int res, int cp, struct ioreq *ir);
static u32 hook_top;                /* set in ifs_services: hook_base as VxDs call it */
#define MAX_HOOK 16
static struct { u32 fn, prev; } hooks[MAX_HOOK];

static u32 ccall1(u32 fn, u32 a)
{
    u32 r = ((u32 (*)(u32))fn)(a);
    __asm__ volatile("cli; cld" ::: "memory");
    return r;
}

static u32 hook_base(u32 fn, int id, int drive, int res, int cp, struct ioreq *ir)
{
    (void)id; (void)drive; (void)res; (void)cp;
    return ccall1(fn, (u32)ir);
}

/* ir_pid, the program a request is from: a VM (its number + 1) or, for
 * what KERNEL32 opens, the Win32 process */
static u32 pid_of(int who) { return fsd_pid(who == IFS_W32); }

u8 fsd_used;                        /* a volume was mounted by a driver that is not the kernel's */
static u32 calls;                   /* an FSD is at work (it may be waiting) */

/* through the hooks; 0 or a DOS error */
static int call(u32 fn, int id, u32 drive, struct ioreq *ir)
{
    fsd_settle();
    ir->error = 0;
    if (!ir->pid)
        ir->pid = pid_of(IFS_DOS);
    if (ifs_log > 1)
        kprintf("ifs: fn %u on %c: flags %x options %x length %x pos %x data %p aux1 %p aux2 %p rh %p fh %p\n", id,
                'A' + drive, ir->flags, ir->options, ir->length, ir->pos, ir->data, ir->aux1, ir->aux2, ir->rh, ir->fh);
    calls++;
    u32 r = ((u32 (*)(u32, int, int, int, int, struct ioreq *))hook_top)(fn, id, (int)drive + 1,
            IFSFH_RES_LOCAL, BCS_WANSI, ir);
    __asm__ volatile("cli; cld" ::: "memory");
    calls--;
    if (ifs_log)
        kprintf("ifs: fn %u on %c: -> %d (error %d, length %x, pos %x)\n", id, 'A' + drive, (int)r, ir->error,
                ir->length, ir->pos);
    int e = ir->error ? ir->error : (int)r;
    if (e == STATUS_PENDING)
        e = 0;                      /* our FSDs finish before they return (see CompleteAsync) */
    return e < 0 ? 0x1F : e;
}

static struct rq *rq_new(u32 d)
{
    struct rq *q = heap_alloc(sizeof *q, 1);
    if (!q)
        return NULL;
    q->v = ivol[d].v;
    q->ir.rh = q->v ? q->v->rh : 0;
    q->ir.user = 0;
    q->ir.aux2 = (u32)q->ufn;
    q->ir.aux3 = (u32)q->up;
    q->ir.ppath = (u32)q->pp;
    return q;
}

static int vcall(u32 d, u32 vfn, int id, struct rq *q)
{
    struct volfunc *vf = q->v ? q->v->vf : NULL;
    if (!vf || vfn >= vf->size || !vf->fn[vfn])
        return 1;                   /* ERROR_INVALID_FUNCTION */
    q->v->handles++;                /* it stays while the FSD waits for the drive */
    int e = call(vf->fn[vfn], id, d, &q->ir);
    q->v->handles--;
    return e;
}

/* the FSD opened a file (kind 1) or a search (2) for the request */
static void ih_on(struct ih *h, u32 kind, struct rq *q)
{
    h->kind = (u8)kind;
    h->fh = q->ir.fh;
    h->v = q->v;
    h->v->handles++;
}

static int mcall(struct ih *h, u32 hm, int id, struct ioreq *ir)
{
    struct hndlmisc *m = (struct hndlmisc *)h->hf.misc;
    if (!m || hm >= m->size || !m->fn[hm])
        return 1;
    ir->rh = h->v->rh;
    ir->fh = h->fh;
    ir->sfn = (u16)(h - ihs);
    if (!ir->pid)
        ir->pid = pid_of(h->who);
    return call(m->fn[hm], id, h->drive, ir);
}

/* ------------------------------------------------------------- mounting */

static int drive_of(const char *full)
{
    u8 c = (u8)full[0];
    if (c >= 'a' && c <= 'z')
        c = (u8)(c - 32);
    return c >= 'A' && c <= 'Z' && full[1] == ':' ? c - 'A' : -1;
}

/* The FSD's volume is no longer the drive's and nothing of it is open */
static void vol_release(struct fsvol *o)
{
    if (!o || !o->used || o->handles || ivol[o->drive].v == o)
        return;
    struct ioreq ir;
    memset(&ir, 0, sizeof ir);
    ir.rh = o->rh;
    ir.fh = (u32)o;                 /* as at the mount, like SE */
    ir.aux2 = o->drive;
    if (o->vf && VFN_DISCONNECT < o->vf->size && o->vf->fn[VFN_DISCONNECT])
        call(o->vf->fn[VFN_DISCONNECT], IFSFN_DISCONNECT, o->drive, &ir);
    ios_replace_vrp(o->drive, 0, o->vrp, NULL);
    o->used = 0;
}

/* VRP_fsd_entry of a drive without a volume. The volume tracker calls it
 * to have the disc verified: it is never the one that was there. */
static u32 none_fsd(struct ioreq *ir)
{
    ir->error = -1;
    return ~0u;
}

/* The drive has no volume: the new VRP stands for its disc (or the lack
 * of one), and the next access looks again. */
static void vol_none(u32 d, struct vrp *vr)
{
    struct ivol *v = &ivol[d];
    struct vrp *old = v->none;
    v->none = old ? old : vr;
    v->none->fsd_entry = (u32)none_fsd;
    ios_replace_vrp(d, IRS_V_R_DEF, old ? vr : NULL, v->none);
}

/* Asks the FSDs what the disc in the drive is. A disc whose volume is
 * still known (ERROR_IFSVOL_EXISTS, with its VRP in ir_rh) gets that
 * volume back. The old volume goes when nothing of it is open. */
static int mount(u32 d, int empty)
{
    fsd_settle();                   /* it may be mounting this drive */
    struct ivol *v = &ivol[d];
    struct fsvol *old = v->v, *n = NULL;
    if (!nprov || kfs_vol(d))
        return 0;
    int kind = ios_drive(d);
    if (!kind)
        return 0;
    v->removable = kind == 2;
    if (!v->removable && v->tried && vtd_ms() - v->tried < 2000)
        return 0;
    struct vrp *vr = ios_get_vrp(d);
    if (!vr)
        return 0;
    int known = 0;
    struct fsvol *room = NULL;
    for (u32 k = 0; k < MAX_FSVOL && !room; k++)
        if (!fsvols[k].used)
            room = &fsvols[k];
    for (u32 i = 0; i < nprov && !n && room && !empty; i++) {
        struct rq *q = rq_new(d);
        if (!q)
            break;
        q->ir.flags = IR_FSD_MOUNT;
        q->ir.aux1 = (u32)vr;
        q->ir.aux2 = d;
        q->ir.fh = (u32)room;       /* our handle of the volume, if it becomes one */
        /* VFAT keeps it for DISCONNECT, which walks the chain from there
         * for ever when it is 0 */
        q->ir.rh = kfs_dos_dpb();
        q->ir.pid = pid_of(IFS_DOS);
        u32 r = ccall1(provs[i].fn, (u32)&q->ir);
        int e = q->ir.error ? q->ir.error : (int)r;
        u32 rh = q->ir.rh, vf = q->ir.aux1;
        heap_free(q);
        if (e == ERROR_IFSVOL_EXISTS) {
            for (u32 k = 0; k < MAX_FSVOL; k++)
                if (fsvols[k].used && fsvols[k].drive == d && (u32)fsvols[k].vrp == rh)
                    n = &fsvols[k];
            known = 1;
            break;
        }
        if (!e && vf) {
            n = room;
            memset(n, 0, sizeof *n);
            n->used = 1;
            n->drive = (u8)d;
            n->prov = (u8)i;
            n->rh = rh;
            n->vf = (struct volfunc *)vf;
            n->vrp = vr;
            vr->fsd_hvol = rh;
            vr->fsd_entry = provs[i].fn;
            if (!fatfsd_is(n->vf) && !isofs_is(n->vf))
                fsd_used = 1;
            kprintf("ifs: %c: mounted by the FSD at %p\n", 'A' + d, provs[i].fn);
            break;
        }
        /* an empty tray: Windows 98's IFSMgr does not ask the other FSDs */
        if (e == 0x15 && v->removable)
            break;
    }
    v->v = n;
    if (n && old != n)
        v->fresh = 1;
    if (old && old != n)
        vol_release(old);
    v->checked = vtd_ms();
    if (!n) {
        if (old)
            kprintf("ifs: %c: no volume\n", 'A' + d);
        vol_none(d, vr);
        v->tried = vtd_ms() | 1;
        return 0;
    }
    if (known)
        ios_replace_vrp(d, 0, vr, n->vrp);
    else {
        ios_replace_vrp(d, 0, NULL, vr);
        ios_mount_notify(d, vr);
    }
    if (v->none) {
        ios_replace_vrp(d, IRS_V_R_DEF, v->none, NULL);
        v->none = NULL;
    }
    v->tried = 0;
    if (!v->claimed && !(v->claimed = (u8)kfs_cds_claim(d)))
        kprintf("ifs: %c: not in DOS's drive table\n", 'A' + d);
    return 1;
}

/* Is a volume there, for a call with a path? A drive with removable
 * media is asked whether its disc changed when its volume's VRP says so,
 * or after 2 seconds without asking (our choice of the time). */
#define CHECK_MS 2000
#define DISK_MS 250                 /* a disk, which is written to, is asked more often */
static int ready(u32 d)
{
    struct ivol *v = &ivol[d];
    if (v->v && !v->removable)
        return 1;
    u32 *fl = v->v ? &v->v->vrp->event_flags : NULL;
    if (fl && !(*fl & VRP_ef_media_uncertain) && vtd_ms() - v->checked < (ios_drive_cd(d) ? CHECK_MS : DISK_MS))
        return 1;
    if (fsd_parked()) {             /* a call that may be asking the same */
        fsd_settle();
        return ready(d);
    }
    v->checked = vtd_ms();
    u32 st = v->removable ? ios_media_check(d, v->v ? v->v->vrp : NULL) : IORS_SUCCESS;
    if (fl && st == IORS_SUCCESS && !(*fl & VRP_ef_media_changed)) {
        /* only uncertain, and the drive says it is the same disc: as on SE
         * no new mount, whose reads would end an audio play */
        *fl &= ~VRP_ef_media_uncertain;
        return 1;
    }
    return mount(d, st == IORS_NO_MEDIA);
}

/* The drive's door was opened or closed: the next call asks at once */
void ifs_door(u32 d) { ivol[d].checked = vtd_ms() - CHECK_MS; }

/* Is there a disc (a volume) in drive d now? */
int ifs_disc(u32 d)
{
    d = subst_drive(d);
    return ifs_drive(d) && ready(d);
}

/* Another disc than at the last call of this */
int ifs_disc_new(u32 d)
{
    d = subst_drive(d);
    if (!ifs_disc(d) || !ivol[d].fresh)
        return 0;
    ivol[d].fresh = 0;
    return 1;
}

/* Drive d is an FSD's: mounted, or a drive for removable media */
int ifs_drive(u32 d)
{
    d = subst_drive(d);
    return d < 26 && (ivol[d].v || (ivol[d].claimed && (ivol[d].removable || mount(d, 0))));
}

u32 ifs_removable_mask(void)
{
    u32 m = 0;
    for (u32 d = 0; d < 26; d++)
        m |= (u32)(ivol[d].removable != 0) << d;
    return m & ifs_drive_mask();
}

u32 ifs_drive_mask(void)
{
    u32 m = 0;
    for (u32 d = 0; d < 26; d++)
        if (ivol[d].v || (ivol[d].removable && ivol[d].claimed))
            m |= 1u << d;
    return m;
}

static int booted, rescan;

/* every drive IOS has that the kernel does not serve itself */
static void scan(void)
{
    rescan = 0;
    if (!nprov)
        return;
    for (u32 d = 2; d < 26; d++)
        if (!ivol[d].v && !kfs_vol(d) && !mount(d, 0) && ivol[d].removable && !ivol[d].claimed)
            ivol[d].claimed = (u8)kfs_cds_claim(d);     /* an empty CD drive: mounted when asked */
}

INIT void ifs_boot(void)
{
    booted = 1;
    scan();
}

/* --------------------------------------------------------------- handles */

static u32 opens;

static struct ih *ih_new(u32 d)
{
    for (u32 i = 0; i < MAX_IH; i++)
        if (!ihs[i].kind) {
            memset(&ihs[i], 0, sizeof ihs[i]);
            ihs[i].drive = (u8)d;
            ihs[i].refs = 1;
            ihs[i].opened = ++opens;
            ihs[i].vm = (u8)fsd_pid(0);
            ihs[i].who = IFS_DOS;
            return &ihs[i];
        }
    return NULL;
}

static struct ih *ih_get(u32 h)
{
    if (h < IFS_HANDLE0 || h >= IFS_HANDLE0 + MAX_IH || !ihs[h - IFS_HANDLE0].kind)
        return NULL;
    return &ihs[h - IFS_HANDLE0];
}

/* the same, an open file (kind 1) only */
static struct ih *file_get(u32 h)
{
    struct ih *ih = ih_get(h);
    return ih && ih->kind == 1 ? ih : NULL;
}

static u32 ih_num(struct ih *h) { return IFS_HANDLE0 + (u32)(h - ihs); }

/* ------------------------------------------------------- the calls (ifs.h) */

static int start(const char *full, int lfn, struct rq **out, u32 *flags, int *dp)
{
    char on[SUBST_PATH];
    fsd_settle();                   /* its volume, handle and buffers are its own until it ends */
    full = subst_path(full, on, NULL);
    int d = drive_of(full);
    if (d < 0 || !ifs_drive((u32)d))
        return 0x0F;
    if (!ready((u32)d))
        return 0x15;
    struct rq *q = rq_new((u32)d);
    if (!q)
        return 8;
    int e = parse(full, q->pp, q->ufn, q->up, lfn, 1, flags);
    if (e) {
        heap_free(q);
        return e;
    }
    *out = q;
    *dp = d;
    return 0;
}

int ifs_who(u32 sfn) { return ihs[sfn].who; }

int ifs_open(const char *full, u32 mode, u32 action, u32 attr, int who, u32 *h, u32 *taken)
{
    struct rq *q;
    u32 fl;
    int lfn = who != IFS_DOS, d, e = start(full, lfn, &q, &fl, &d);
    if (e)
        return e;
    if (fl & FILE_FLAG_WILDCARDS || *(u16 *)q->pp == 4) {
        heap_free(q);
        return fl & FILE_FLAG_WILDCARDS ? 2 : 5;
    }
    struct ih *ih = ih_new((u32)d);
    if (!ih) {
        heap_free(q);
        return 4;
    }
    ih->who = who == IFS_DOSLFN ? IFS_DOS : (u8)who;
    q->ir.pid = pid_of(ih->who);
    q->ir.flags = (u8)mode;
    q->ir.options = (u16)action;
    q->ir.length = (attr & 0xFF) | fl;
    q->ir.aux1 = (u32)&ih->hf;
    q->ir.sfn = (u16)(ih - ihs);
    q->ir.pos = 0;
    e = vcall((u32)d, VFN_OPEN, IFSFN_OPEN, q);
    if (e) {
        heap_free(q);
        return e;
    }
    ih_on(ih, 1, q);
    ih->size = q->ir.pos;
    ih->mode = mode;
    ih->lfn = (u8)lfn;
    *h = ih_num(ih);
    if (taken)
        *taken = q->ir.options >= 1 && q->ir.options <= 3 ? q->ir.options : 1;
    heap_free(q);
    /* TRUNCATE_EXISTING leaves the archive attribute set at the close, as
     * after SetEndOfFile. An FSD need not do so when it replaces a file
     * (VFAT.VXD does not), so the end is set once more. */
    if (who == IFS_W32 && action == 2 && (mode & 3)) {
        u32 done;
        ifs_rw(*h, 0, NULL, 0, 1, &done);
    }
    return 0;
}

void ifs_vol_flush(u32 d)
{
    fsd_settle();
    struct rq *q = rq_new(d);
    if (!q)
        return;
    q->ir.ppath = 0;
    vcall(d, VFN_FLUSH, IFSFN_FLUSH, q);
    heap_free(q);
}

/* A removable disk's operation ended: what it changed goes out now, the
 * disk may leave the drive at any time. Windows 98 waits, and loses the
 * file when the disk goes first. With a driver written for Windows 98 the
 * others run meanwhile (fsdcall.c). */
static void disk_done(struct fsvol *v)
{
    u32 d = v->drive;
    if (!ivol[d].removable || ios_drive_cd(d) || ivol[d].v != v)
        return;
    if (fatfsd_is(v->vf) || !fsd_flush_soon(d))
        ifs_vol_flush(d);
}

int ifs_rw(u32 h, u32 pos, void *buf, u32 n, int write, u32 *done)
{
    struct ih *ih = file_get(h);
    *done = 0;
    if (!ih)
        return 6;
    /* The drive said another disk may be in: is it still the file's? */
    if (ivol[ih->drive].removable && !ios_drive_cd(ih->drive)) {
        if (fatfsd_is(ih->v->vf)) {
            if (!ready(ih->drive) || ivol[ih->drive].v != ih->v)
                return 21;
        } else if (ih->v->vrp->event_flags & VRP_ef_media)
            ready(ih->drive);
    }
    if (write ? !(ih->mode & 3) : (ih->mode & 3) == 1)
        return 5;
    struct ioreq ir;
    memset(&ir, 0, sizeof ir);
    ir.pid = pid_of(ih->who);
    ir.rh = ih->v->rh;
    ir.fh = ih->fh;
    ir.sfn = (u16)(ih - ihs);
    ir.data = (u32)buf;
    ir.length = n;
    ir.pos = pos;
    if (write) {
        ih->wrote = 1;
        ifs_unwritten();
    }
    int e = call(write ? ih->hf.write : ih->hf.read, write ? IFSFN_WRITE : IFSFN_READ, ih->drive, &ir);
    if (write && n && (e == E_FULL || e == 0x70))
        return 0;                   /* the disk is full: a count of 0, as kfs.c's node_write */
    if (e)
        return e;
    *done = ir.length <= n ? ir.length : n;
    if (write && (pos + *done > ih->size || !n))
        ih->size = pos + *done;
    return 0;
}

/* kio.c's probe of ifs_rw (a read): only our own ISO 9660 driver can
 * say what it would read */
void ifs_probe_rw(u32 h, u32 pos, u32 n)
{
    struct ih *ih = file_get(h);
    if (ih && isofs_reads(ih->hf.read))
        isofs_probe(ih->fh, pos, n);
}

/* n bytes from pos on of a file on a CD come into the disk cache, the first
 * ncopy into buf (KERNEL32's loader, ahead). Other FSDs are asked only by
 * the load itself: their drivers read while everybody waits. */
int ifs_peek(const char *full, u32 pos, u32 n, u8 *buf, u32 ncopy, u32 *done)
{
    struct rq *q;
    u32 fl;
    int d;
    u8 probing = kio_probing;
    *done = 0;
    kio_probing = 0;                /* a volume may be mounted now: that is no probe */
    int e = start(full, 1, &q, &fl, &d);
    kio_probing = probing;
    if (e)
        return e;
    struct fsvol *v = ivol[d].v;
    if (fl & FILE_FLAG_WILDCARDS)
        e = 2;
    else if (!v || !isofs_is(v->vf))
        e = 1;
    else
        e = isofs_peek(v->rh, q->pp, pos, n, buf, ncopy, done);
    heap_free(q);
    return e;
}

/* fmap.c: the file behind h, if it is one on a CD-ROM that the kernel's own
 * drivers read. Its volume stays, whatever disc is in the drive, until
 * ifs_vol_put (called where a page goes: the volume itself goes later). */
void *ifs_cd_file(u32 h, u32 *dev, u32 *lba, u32 *size)
{
    struct ih *ih = file_get(h);
    if (!ih || !isofs_reads(ih->hf.read) || isofs_place(ih->fh, dev, lba, size))
        return NULL;
    *dev += DISK_CD0;
    ih->v->handles++;
    return ih->v;
}

static u8 vols_left;                /* ifs_vol_put let one go */

void ifs_vol_put(void *v)
{
    if (!--((struct fsvol *)v)->handles)
        vols_left = 1;
}

int ifs_vol_out(void *v)
{
    struct fsvol *o = v;
    return !o->refused && (!ios_vrp_current(o->vrp) || (o->vrp->event_flags & VRP_ef_media_uncertain));
}

void ifs_vol_refused(void *v, int no) { ((struct fsvol *)v)->refused = (u8)no; }

void ifs_vol_name(void *v, u32 *drive, u32 *serial, char label[12])
{
    struct fsvol *o = v;
    const u16 *l = isofs_label(o->rh);
    *drive = o->drive;
    *serial = iso_serial(o->vrp);
    memset(label, 0, 12);
    for (u32 i = 0; i < 11 && l[i]; i++)
        if (!(label[i] = (char)from_uni(l[i], 0)))
            label[i] = '_';
}

int ifs_size(u32 h, u32 *size)
{
    struct ih *ih = file_get(h);
    if (!ih)
        return 6;
    struct ioreq ir;
    memset(&ir, 0, sizeof ir);
    ir.flags = FILE_END;
    ir.pos = 0;
    if (!mcall(ih, HM_SEEK, IFSFN_SEEK, &ir))
        ih->size = ir.pos;
    *size = ih->size;
    return 0;
}

u32 *ifs_pos(u32 h)
{
    struct ih *ih = file_get(h);
    return ih ? &ih->pos : NULL;
}

static u32 ft_to_dos(const u32 *ft) { return ifs_ft_to_dos(ft[0], ft[1]); }

/* the 10 ms units a DOS time loses of it */
static u32 ft_ms(const u32 *ft)
{
    u32 rem;
    div32((u64)ft[1] << 32 | ft[0], 20000000u, &rem);
    return rem / 100000;
}

int ifs_stat(u32 h, struct ifs_stat *s)
{
    struct ih *ih = file_get(h);
    if (!ih)
        return 6;
    struct byhandle bh;
    memset(&bh, 0, sizeof bh);
    struct ioreq ir;
    memset(&ir, 0, sizeof ir);
    ir.flags = ENUMH_GETFILEINFO;
    ir.data = (u32)&bh;
    ir.length = sizeof bh;
    memset(s, 0, sizeof *s);
    if (!mcall(ih, HM_ENUMHANDLE, IFSFN_ENUMHANDLE, &ir)) {
        s->attr = bh.attr;
        s->datetime = ft_to_dos(bh.wtime);
        s->cdatetime = ft_to_dos(bh.ctime);
        s->cms = ft_ms(bh.ctime);
        s->adate = ft_to_dos(bh.atime) >> 16;
        s->serial = bh.serial;
        s->index = bh.idx_lo;
    } else {
        ir.flags = GET_MODIFY_DATETIME;
        if (!mcall(ih, HM_FILETIMES, IFSFN_FILETIMES, &ir))
            s->datetime = ir.aux2;  /* dt_time low, dt_date high */
        ir.flags = GET_LAST_ACCESS_DATETIME;
        ir.aux2 = 0;
        if (!mcall(ih, HM_FILETIMES, IFSFN_FILETIMES, &ir))
            s->adate = ir.aux2 >> 16;
        ir.flags = GET_CREATION_DATETIME;
        ir.aux2 = 0;
        ir.options = 0;
        if (!mcall(ih, HM_FILETIMES, IFSFN_FILETIMES, &ir)) {
            s->cdatetime = ir.aux2;
            s->cms = ir.options;
        }
        s->index = ih->fh;
    }
    if (!s->datetime)
        s->datetime = dos_now(0, NULL);
    u32 sz;
    ifs_size(h, &sz);
    s->size = sz;
    s->drive = ih->drive;
    s->mode = ih->mode;
    return 0;
}

/* one time as the drive has it (which: FT_* - 1): not through a FILETIME,
 * which a date that does not exist would not survive */
int ifs_get_time(u32 h, u32 which, u32 *datetime, u32 *ms)
{
    struct ih *ih = file_get(h);
    if (!ih)
        return 6;
    struct ioreq ir;
    memset(&ir, 0, sizeof ir);
    ir.flags = (u8)which;           /* GET_MODIFY_DATETIME and the others */
    if (!mcall(ih, HM_FILETIMES, IFSFN_FILETIMES, &ir)) {
        *datetime = ir.aux2;
        *ms = ir.options;
        return 0;
    }
    struct ifs_stat st;
    int k = ifs_stat(h, &st);
    if (!k) {
        *datetime = which == FT_WRITTEN - 1 ? st.datetime : which == FT_USED - 1 ? st.adate << 16 : st.cdatetime;
        *ms = st.cms;
    }
    return k;
}

int ifs_set_time(u32 h, u32 which, u32 datetime, u32 ms)
{
    struct ih *ih = file_get(h);
    if (!ih)
        return 6;
    struct ioreq ir;
    memset(&ir, 0, sizeof ir);
    ir.flags = (u8)which;           /* SET_MODIFY_DATETIME and the others are FT_* */
    ir.options = (u16)ms;
    ir.aux2 = datetime;             /* dt_time low, dt_date high */
    return mcall(ih, HM_FILETIMES, IFSFN_FILETIMES, &ir);
}

void *ifs_node(u32 h)
{
    struct ih *ih = file_get(h);
    return ih ? fatfsd_node(ih->hf.read, ih->fh) : NULL;
}

int ifs_commit(u32 h)
{
    struct ih *ih = file_get(h);
    if (!ih)
        return 6;
    struct ioreq ir;
    memset(&ir, 0, sizeof ir);
    /* A provider with nothing to write (a CD-ROM's) may have no commit, or
     * one that answers "invalid function": not a failed write. */
    int k = mcall(ih, HM_COMMIT, IFSFN_COMMIT, &ir);
    if (!k)
        ih->wrote = 0;
    return k == 1 ? 0 : k;
}

/* ------------------------------------------- for fsdcall.c and its callers */

int ifs_driver(u32 h)
{
    struct ih *ih = file_get(h);
    return ih && !fatfsd_node(ih->hf.read, ih->fh) && !isofs_reads(ih->hf.read);
}

int ifs_job_driver(const struct fsd_job *j)
{
    struct volfunc *vf;
    if (!fsd_used || j->op == JOB_FLUSH)
        return fsd_used;
    if (j->op == JOB_NEXT) {
        struct ih *ih = ih_get(j->h);
        if (!ih || ih->kind != 2)
            return 0;
        vf = ih->v->vf;
    } else {
        u32 d = subst_drive(j->op == JOB_SPACE || j->op == JOB_VOLUME ? j->arg[0] : (u32)drive_of(j->a));
        if (!ifs_drive(d) || !ready(d))
            return 0;
        vf = ivol[d].v->vf;
    }
    return !fatfsd_is(vf) && !isofs_is(vf);
}

u32 ifs_opened(u32 h)
{
    struct ih *ih = file_get(h);
    return ih ? ih->opened : 0;
}

/* A driver's commit ends when its requests do, and for an IDE disk of the
 * kernel's that is when the data are in the kernel's cache: what follows
 * is that disk's commit. */
int ifs_ata(u32 h)
{
    struct ih *ih = file_get(h);
    return ih ? ios_vrp_ata(ih->v->vrp) : -1;
}

static int close_writes(const struct ih *ih)
{
    return ih->kind == 1 && ih->wrote && ivol[ih->drive].removable && !ios_drive_cd(ih->drive) &&
           !fatfsd_node(ih->hf.read, ih->fh);
}

int ifs_close_writes(u32 h)
{
    struct ih *ih = file_get(h);
    return ih && ih->refs == 1 && close_writes(ih);
}

int ifs_unwritten(void)
{
    int any = fsd_parked() || fsd_unflushed();
    for (u32 i = 0; i < MAX_IH && !any; i++)
        any = close_writes(&ihs[i]);
    if (any)
        sched_hint.removable = 1;
    return any;
}

/* ---------------------------------------------------- locked byte ranges
 * The FSD has them: a request to its lock function, and one of
 * CLOSE_FOR_PROCESS when a program that goes on or ends has no handle to
 * the open any more. */

/* pid: for whom, 0 the running program's own */
int ifs_lock(u32 h, int un, u32 pid, u32 lo, u32 n)
{
    struct ih *ih = file_get(h);
    if (!ih)
        return E_HANDLE;
    if (!n || n - 1 > ~lo)
        return E_LOCK;              /* no FSD is asked for that */
    struct ioreq ir;
    memset(&ir, 0, sizeof ir);
    ir.flags = un ? UNLOCK_REGION : LOCK_REGION;
    ir.options = LOCKF_DOS;
    ir.pid = pid;
    ir.pos = lo;
    ir.aux2 = n;                    /* ir_locklen */
    int k = mcall(ih, HM_FILELOCKS, IFSFN_FILELOCKS, &ir);
    if (!k && !un)
        ih->locks = 1;
    /* a CD's files take every lock, as on Windows 98 */
    return k == 1 && ios_drive_cd(ih->drive) ? 0 : k;
}

/* A program is about to read or write n bytes at pos in several parts:
 * may it? Our own FAT driver can say it. With another the first part would
 * be done before a later one is refused, so that a file that may have
 * ranges gets the whole transfer in one call. */
int ifs_locked(u32 h, u32 pos, u32 n, int write)
{
    struct ih *ih = file_get(h);
    void *node = ih ? fatfsd_node(ih->hf.read, ih->fh) : NULL;
    if (node)
        return kfs_fsd_range(node, ih->fh, pid_of(ih->who), pos, n, write);
    for (u32 i = 0; ih && i < MAX_IH; i++)
        if (ihs[i].kind == 1 && ihs[i].locks && ihs[i].v == ih->v)
            return W98RW_RANGE_WHOLE;
    return 0;
}

int ifs_has_locks(u32 h)
{
    struct ih *ih = file_get(h);
    return ih && ih->locks;
}

void ifs_unlock_all(u32 h, u32 who)
{
    for (u32 i = 0; i < MAX_IH; i++) {
        struct ih *ih = &ihs[i];
        if (ih->kind != 1 || !ih->locks || (h && ih_num(ih) != h))
            continue;
        struct ioreq ir;
        memset(&ir, 0, sizeof ir);
        ir.flags = CLOSE_FOR_PROCESS;
        ir.pid = who;
        mcall(ih, HM_CLOSE, IFSFN_CLOSE, &ir);
    }
}

/* ------------------------------------------------- pages of files (fmap.c) */

void *ifs_fat_file(u32 h, void **vol)
{
    struct ih *ih = file_get(h);
    void *node = ih ? fatfsd_node(ih->hf.read, ih->fh) : NULL;
    if (!node)
        return NULL;
    kfs_node_ref(node);
    ih->v->handles++;
    *vol = ih->v;
    return node;
}

int ifs_foreign(u32 h)
{
    struct ih *ih = file_get(h);
    return ih && !fatfsd_node(ih->hf.read, ih->fh);
}

/* Another FSD's file is read through its handle, which stays open. Not one
 * on a disc or a removable disk: that may be gone when a page is wanted. */
int ifs_page_file(u32 h)
{
    struct ih *ih = file_get(h);
    if (!ih || ivol[ih->drive].removable || (ih->mode & 3) == 1 || ifs_ref(h))
        return 0;
    ih->pages++;
    return 1;
}

void ifs_page_put(u32 h)
{
    ih_get(h)->pages--;
    ifs_close(h);
}

/* The page is nobody's: a range that its program has locked itself keeps it
 * from being read too, as on Windows 98 */
#define PID_PAGES 0x20000u
int ifs_page_read(u32 h, u32 pos, void *buf, u32 n)
{
    fsd_settle();
    struct ih *ih = file_get(h);
    if (!ih || calls)
        return -1;
    while (n) {
        struct ioreq ir;
        memset(&ir, 0, sizeof ir);
        ir.pid = PID_PAGES;
        ir.rh = ih->v->rh;
        ir.fh = ih->fh;
        ir.sfn = (u16)(ih - ihs);
        ir.data = (u32)buf;
        ir.length = n;
        ir.pos = pos;
        if (call(ih->hf.read, IFSFN_READ, ih->drive, &ir) || !ir.length || ir.length > n)
            return -1;
        buf = (u8 *)buf + ir.length;
        pos += ir.length;
        n -= ir.length;
    }
    return 0;
}

int ifs_ref(u32 h)
{
    struct ih *ih = ih_get(h);
    if (!ih)
        return 6;
    if (ih->refs == 255)
        return 4;
    ih->refs++;
    return 0;
}

int ifs_close(u32 h)
{
    fsd_settle();                   /* it may be a call for this very file */
    struct ih *ih = ih_get(h);
    if (!ih)
        return 6;
    if (--ih->refs)
        return 0;
    struct ioreq ir;
    memset(&ir, 0, sizeof ir);
    if (ih->kind == 3) {
        if (ih->locks)
            kfs_fsd_unlock_all(ih->kf, h, 0);
        kfs_r0_close(ih->kf);
    } else if (ih->kind == 1) {
        ir.flags = CLOSE_FINAL;
        mcall(ih, HM_CLOSE, IFSFN_CLOSE, &ir);
        if (ih->mode & 3)
            disk_done(ih->v);
    } else if (ih->kind == 2)
        mcall(ih, HM_CLOSE, IFSFN_FINDCLOSE, &ir);
    if (ih->kind != 3) {
        ih->v->handles--;
        vol_release(ih->v);
    }
    ih->kind = 0;
    if (ih->wrote)
        removable_hint();
    return 0;
}

void ifs_owner(u32 h, int who)
{
    struct ih *ih = ih_get(h);
    if (ih)
        ih->who = (u8)who;
}

/* Handles whose owner went away: closed whatever their references, as
 * Windows 98 closes a process's files and a VM's when they end
 * (docs/cleanroom/ifsmgr.md, section 6). who: IFS_W32 for KERNEL32's
 * (any VM), or -1 with vm for everything of a VM but ring 0's. */
u32 ifs_release(int who, u32 vm)
{
    u32 n = 0;
    fsd_client_gone(who >= 0 ? 0 : vm);
    for (u32 i = 0; i < MAX_IH; i++) {
        struct ih *ih = &ihs[i];
        if (!ih->kind || (who >= 0 ? ih->who != who : ih->who == IFS_R0 || ih->vm != vm))
            continue;
        n++;
        if (ih->pages) {            /* pages of it are in use: it stays for them */
            ih->refs = ih->pages;
            ih->who = IFS_R0;
            continue;
        }
        ih->refs = 1;
        ifs_close(ih_num(ih));
    }
    if (n && who >= 0)
        kprintf("ifs: %u handle%s of Win32 released\n", n, n == 1 ? "" : "s");
    else if (n)
        kprintf("ifs: %u handle%s of VM %u released\n", n, n == 1 ? "" : "s", vm);
    return n;
}

/* ------------------------------------------------------------- searches */

static void uni_to_bcs(const u16 *u, u32 max_chars, char *out, u32 size, int oem)
{
    u32 o = 0;
    for (u32 i = 0; i < max_chars && u[i] && o + 1 < size; i++) {
        u8 b = from_uni(u[i], oem);
        out[o++] = (char)(b ? b : '_');
    }
    out[o] = 0;
}

static void to_fcb(const char *s, u8 *f)
{
    memset(f, ' ', 11);
    if (s[0] == '.') {
        f[0] = '.';
        if (s[1] == '.')
            f[1] = '.';
        return;
    }
    u32 i = 0, k = 0;
    for (; s[i] && s[i] != '.' && k < 8; i++)
        f[k++] = (u8)s[i];
    while (s[i] && s[i] != '.')
        i++;
    if (s[i] == '.')
        i++;
    for (k = 8; s[i] && k < 11; i++)
        f[k++] = (u8)s[i];
    for (k = 0; k < 11; k++)
        if (f[k] >= 'a' && f[k] <= 'z')
            f[k] = (u8)(f[k] - 32);
    if (f[0] == 0xE5)
        f[0] = 0x05;
}

static int ulen(const u16 *s) { int n = 0; while (s[n]) n++; return n; }

static void fill_found(const struct w32find *fd, struct ifs_found *f)
{
    memset(f, 0, sizeof *f);
    f->attr = fd->attr & 0xFF;
    f->size = fd->size_lo;
    f->datetime = ft_to_dos(fd->wtime);
    f->cdatetime = ft_to_dos(fd->ctime);
    f->cms = ft_ms(fd->ctime);
    f->adate = ft_to_dos(fd->atime) >> 16;
    char s[260];
    uni_to_bcs(fd->name, 260, s, sizeof s, 1);
    if (fd->alt[0]) {
        char a[14];
        uni_to_bcs(fd->alt, 14, a, sizeof a, 1);
        to_fcb(a, f->name83);
        memcpy(f->lname, s, sizeof f->lname);
    } else if (f->attr & 0x08) {
        /* a volume label is 11 characters with no dot: a CD's is the
         * first 11 of its volume identifier, as MSCDEX gives it
         * ("WARCRAFT2", not "WARCRAFT" cut at 8) */
        memset(f->name83, ' ', 11);
        for (u32 k = 0; k < 11 && s[k]; k++)
            f->name83[k] = (u8)s[k];    /* its case stays ("Audio CD") */
    } else {
        int low = 0;
        for (u32 k = 0; fd->name[k]; k++)
            low |= upc(fd->name[k]) != fd->name[k];
        to_fcb(s, f->name83);
        if (low)
            memcpy(f->lname, s, sizeof f->lname);
    }
}

/* A search and its first answer, in *fd: 0 and *pih, or a DOS error */
static int find_open(const char *full, u32 attr, struct w32find *fd, struct ih **pih)
{
    struct rq *q;
    u32 fl;
    int d, e = start(full, 1, &q, &fl, &d);
    if (e)
        return e;
    struct ih *ih = ih_new((u32)d);
    e = 4;
    if (ih) {
        q->ir.length = (attr & 0xFFFF) | fl;
        q->ir.data = (u32)fd;
        q->ir.aux1 = (u32)&ih->hf;
        q->ir.sfn = (u16)(ih - ihs);
        e = vcall((u32)d, VFN_FINDOPEN, IFSFN_FINDOPEN, q);
        if (!e)
            ih_on(ih, 2, q);
    }
    heap_free(q);
    *pih = ih;
    return e;
}

/* the next answer */
static int find_more(struct ih *ih, struct w32find *fd)
{
    struct ioreq ir;
    memset(&ir, 0, sizeof ir);
    ir.rh = ih->v->rh;
    ir.fh = ih->fh;
    ir.sfn = (u16)(ih - ihs);
    ir.data = (u32)fd;
    ir.length = sizeof *fd;
    return call(ih->hf.read, IFSFN_FINDNEXT, ih->drive, &ir);
}

int ifs_find_first(const char *full, u32 attr, u32 *h, struct ifs_found *f)
{
    struct w32find *fd = heap_alloc(sizeof *fd, 1);
    struct ih *ih;
    if (!fd)
        return 8;
    int e = find_open(full, attr, fd, &ih);
    if (!e) {
        fill_found(fd, f);
        *h = ih_num(ih);
    }
    heap_free(fd);
    return e == 2 ? 0x12 : e;
}

int ifs_find_next(u32 h, struct ifs_found *f)
{
    struct ih *ih = ih_get(h);
    if (!ih || ih->kind != 2)
        return 0x12;
    struct w32find *fd = heap_alloc(sizeof *fd, 1);
    if (!fd)
        return 8;
    int e = find_more(ih, fd);
    if (!e)
        fill_found(fd, f);
    heap_free(fd);
    return e ? 0x12 : 0;
}

int ifs_getattr(const char *full, u32 *attr, u32 *size, u32 *datetime)
{
    char on[SUBST_PATH];
    full = subst_path(full, on, NULL);
    int d = drive_of(full);
    u32 i = 3;
    while (full[i] == '\\' || full[i] == '/')
        i++;
    if (d >= 0 && full[2] && !full[i]) {   /* the root */
        if (!ifs_drive((u32)d))
            return 0x0F;
        if (!ready((u32)d))
            return 0x15;
        *attr = 0x10, *size = 0, *datetime = 0;
        return 0;
    }
    for (const char *p = full; *p; p++)
        if (*p == '*' || *p == '?')
            return 2;
    u32 h;
    struct ifs_found f;
    int e = ifs_find_first(full, 0x37, &h, &f);
    if (e)
        return e == 0x12 ? 2 : e;
    ifs_close(h);
    *attr = f.attr;
    *size = f.size;
    *datetime = f.datetime;
    return 0;
}

static int simple(const char *full, int lfn, u32 vfn, int id, u8 flags, u32 attr)
{
    struct rq *q;
    u32 fl;
    int d, e = start(full, lfn, &q, &fl, &d);
    if (e)
        return e;
    q->ir.flags = flags;
    q->ir.length = attr | fl;
    q->ir.aux1 = 0;
    e = vcall((u32)d, vfn, id, q);
    if (!e && q->v)
        disk_done(q->v);
    heap_free(q);
    return e;
}

/* the directory of a SUBST drive: a root all the same */
static int subst_root(const char *full)
{
    char on[SUBST_PATH];
    int root;
    subst_path(full, on, &root);
    return root;
}

int ifs_setattr(const char *full, u32 attr)
{
    if (subst_root(full))
        return E_ACC;
    return simple(full, 1, VFN_FILEATTRIB, IFSFN_FILEATTRIB, SET_ATTRIBUTES, attr & 0x27);
}

int ifs_delete(const char *full, int lfn)
{
    return simple(full, lfn, VFN_DELETE, IFSFN_DELETE, 0, 0x06);    /* hidden and system ones too */
}

int ifs_dir(const char *full, int op, int lfn)
{
    if (op != 2 && subst_root(full))
        return E_ACC;
    int e = simple(full, lfn, VFN_DIR, IFSFN_DIR, (u8)op, 0);
    /* VFAT says 52h both for a full disk and for a root directory with no
     * entry left; programs get "disk full" and "access denied" */
    u32 spc, bps, total, fr;
    if (!op && e == E_DIRFULL)
        e = !ifs_space((full[0] | 0x20u) - 'a', &spc, &bps, &total, &fr) && !fr ? 0x70 : E_ACC;
    return e;
}

int ifs_rename(const char *from, const char *to, int lfn)
{
    char on[SUBST_PATH];
    if (subst_root(from) || subst_root(to))
        return E_ACC;
    to = subst_path(to, on, NULL);
    int d = (int)subst_drive((u32)drive_of(from));
    if (d < 0 || drive_of(to) != d)
        return 0x11;
    struct rq *q;
    u32 fl, fl2;
    int e = start(from, lfn, &q, &fl, &d);
    if (e)
        return e;
    static u16 u2[262], up2[262];
    if ((e = parse(to, q->pp2, u2, up2, lfn, 1, &fl2)) != 0) {
        heap_free(q);
        return e == 2 ? 5 : e;
    }
    q->ir.flags = 0;
    q->ir.length = 0x16 | fl;
    q->ir.pos = 0x16 | fl2;         /* ir_attr2 */
    q->ir.aux1 = (u32)q->pp2;       /* ir_ppath2 */
    q->ir.aux2 = (u32)u2;           /* ir_uFName: the new name's case (our reading) */
    e = vcall((u32)d, VFN_RENAME, IFSFN_RENAME, q);
    if (!e && q->v)
        disk_done(q->v);
    heap_free(q);
    return e;
}

int ifs_space(u32 d, u32 *spc, u32 *bps, u32 *total, u32 *freec)
{
    fsd_settle();
    d = subst_drive(d);
    if (!ifs_drive(d) || !ready(d))
        return 0x0F;                /* an empty drive too, as on Windows 98 */
    struct rq *q = rq_new(d);
    if (!q)
        return 8;
    /* FAT32's call: options 1, the DOS call's structure (INT 21h
     * AX=7303h) at ir_data. Without it VFAT joins the clusters until
     * their number fits 16 bits. */
    struct { u16 size, version; u32 spc, bps, freec, total, rest[6]; } x;
    memset(&x, 0, sizeof x);
    q->ir.ppath = 0;
    q->ir.options = 1;
    q->ir.length = sizeof x;
    q->ir.data = (u32)&x;
    int e = vcall(d, VFN_GETDISKINFO, IFSFN_GETDISKINFO, q);
    if (!e && x.size >= 0x14) {
        *spc = x.spc;
        *bps = x.bps;
        *total = x.total;
        *freec = x.freec;
        heap_free(q);
        return 0;
    }
    q->ir.options = 0;
    q->ir.length = q->ir.data = q->ir.pos = q->ir.aux2 = 0;
    e = vcall(d, VFN_GETDISKINFO, IFSFN_GETDISKINFO, q);
    if (!e) {
        *bps = q->ir.length ? q->ir.length : 512;
        *total = q->ir.pos;
        *spc = q->ir.options ? q->ir.options : 1;
        *freec = q->ir.aux2;
        if (*spc == 1 && ios_drive_cd(d)) {     /* Windows 98 shows a CD in 32 KiB clusters */
            *spc = 16;
            *total /= 16;
            *freec /= 16;
        }
    }
    heap_free(q);
    return e;
}

/* An audio disc's serial number, from the file of one of its tracks:
 * whatever FSD made it knows the disc's table of contents. */
static u32 cda_track_serial(u32 d)
{
    char pat[16] = "X:\\Track*.cda", name[16];
    u32 h, got = 0, w[7] = { 0 };
    struct ifs_found f;
    pat[0] = (char)('A' + d);
    if (ifs_find_first(pat, 0, &h, &f))
        return 0;
    ifs_close(h);
    u32 i = 0;
    for (; i < 12 && f.lname[i]; i++)
        name[3 + i] = f.lname[i];
    name[3 + i] = 0;
    memcpy(name, pat, 3);
    if (ifs_open(name, 0, 1, 0, IFS_R0, &h, &got))
        return 0;
    int e = ifs_rw(h, 0, w, sizeof w, 0, &got);
    ifs_close(h);
    return !e && got == sizeof w && w[2] == 0x41444443 /* CDDA */ ? w[6] : 0;
}

int ifs_label(u32 d, u8 *label11, u32 *serial)
{
    d = subst_drive(d);
    memset(label11, ' ', 11);
    *serial = 0;
    char pat[5] = { (char)('A' + d), ':', '\\', '*', 0 };
    u32 h;
    struct ifs_found f;
    if (!ifs_find_first(pat, 0x08 | 0x0800, &h, &f)) {     /* must match: the label bit */
        if (f.attr & 0x08) {
            const char *s = f.lname[0] ? f.lname : NULL;
            if (s)
                for (u32 i = 0; i < 11 && s[i]; i++)
                    label11[i] = (u8)s[i];
            else
                memcpy(label11, f.name83, 11);
        }
        ifs_close(h);
    }
    if (!ifs_drive(d))
        return 0x0F;
    if (!ready(d))
        return 0x15;
    struct fsvol *v = ivol[d].v;
    if (!v->serial) {
        if (ios_drive_cd(d) && !(v->serial = iso_serial(v->vrp)))
            v->serial = cda_track_serial(d);
        if (!v->serial)             /* our choice: stable per partition */
            v->serial = v->vrp->partition_offset ^ 0x57393852u;
    }
    u32 fat = kfs_fsd_serial(d);    /* a FAT volume left to an FSD: its boot sector's */
    *serial = fat ? fat : v->serial;
    return 0;
}

int ifs_volinfo(u32 d, u32 *flags, u32 *lengths)
{
    fsd_settle();
    d = subst_drive(d);
    if (!ifs_drive(d))
        return 0x0F;
    if (!ready(d))
        return 0x15;
    struct rq *q = rq_new(d);
    if (!q)
        return 8;
    u8 name[32];
    q->ir.options = 2;              /* the file system's name and flags */
    q->ir.ppath = 0;
    q->ir.data = (u32)name;
    q->ir.length = sizeof name;
    if (vcall(d, VFN_QUERY, IFSFN_QUERY, q)) {
        *flags = 0x4006;            /* long names, Unicode on the disk, case kept */
        *lengths = 260u << 16 | 255;
    } else {
        *flags = q->ir.options;
        *lengths = q->ir.length;
    }
    heap_free(q);
    return 0;
}

u32 ifs_driver_drives(void)
{
    u32 m = 0;
    for (u32 d = 0; fsd_used && d < 26; d++)
        if (ivol[d].v && !fatfsd_is(ivol[d].v->vf) && !isofs_is(ivol[d].v->vf))
            m |= 1u << d;
    return m;
}

/* those of the kernel's own drivers */
void ifs_flush_own(void)
{
    u32 others = ifs_driver_drives();
    for (u32 d = 0; d < 26; d++)
        if (ivol[d].v && !(others >> d & 1))
            ifs_vol_flush(d);
}

void ifs_flush(void)
{
    u32 others = ifs_driver_drives();
    ifs_flush_own();
    for (u32 d = 0; d < 26; d++)
        if (others >> d & 1 && !fsd_flush_soon(d))
            ifs_vol_flush(d);
}

/* ------------------------------------------------------ blocking, events */

#define MAX_WAKE 16
static u32 wakes[MAX_WAKE];
static u32 nwake;                   /* the oldest first */

static void run_events(void);

static void wake_out(u32 i)
{
    for (nwake--; i < nwake; i++)
        wakes[i] = wakes[i + 1];
}

/* A wakeup that came before its wait is kept for a driver whose request was
 * over when IOS_SendCommand returned. VFAT looks first and does not wait
 * then, so that wakeups are left over; when the next request with the same
 * packet is really under way, its wait must not end by one of those. */
void ifs_forget_wakes(void) { nwake = 0; }

static int woken(u32 key)
{
    for (u32 i = 0; i < nwake; i++)
        if (wakes[i] == key) {
            wake_out(i);
            return 1;
        }
    return 0;
}

static void block(u32 key, int events)
{
    u32 t0 = vtd_ms(), fl;
    if (ifs_log)
        kprintf("ifs: IFSMgr_Block(%p)\n", key);
    __asm__ volatile("pushfl; popl %0" : "=r"(fl));
    for (;;) {
        /* What is due first, then the interrupt: VFAT's wakeup comes from
         * a global event that its write's completion scheduled before the
         * wait. Halting for the timer tick to run it cost a tick for
         * every 200 KiB written. */
        ios_poll();
        vmmev_run_blocked();
        if (events)
            run_events();
        if (woken(key))
            break;
        if (!fsd_wait()) {
            vm_tick_waits();
            __asm__ volatile("sti\n hlt\n cli" ::: "memory");
        }
        if (vtd_ms() - t0 > 30000) {
            kprintf("ifs: IFSMgr_Block(%p): no wakeup in 30 s\n", key);
            break;
        }
    }
    if (fl & EFL_IF)
        sti();
}

static void c_block(u32 key) { block(key, 1); }
static void c_block_noev(u32 key) { block(key, 0); }
static void c_wakeup(u32 key)
{
    if (ifs_log)
        kprintf("ifs: IFSMgr_Wakeup(%p)\n", key);
    for (u32 i = 0; i < nwake; i++)
        if (wakes[i] == key)
            return;
    if (nwake == MAX_WAKE)
        wake_out(0);                /* nobody waited for the oldest */
    wakes[nwake++] = key;
    fsd_happened();
}
static void c_yield(void) { ios_poll(); }

#define MAX_EV 32
static struct { u32 pev, due; } evs[MAX_EV];
static u32 nev;
#define MAX_EVQ 8
static struct { struct ioreq ir; u8 used; } evq[MAX_EVQ];

static void c_sched_event(u32 pev, u32 ms)
{
    for (u32 i = 0; i < nev; i++)
        if (evs[i].pev == pev) {
            evs[i].due = vtd_ms() + ms;
            return;
        }
    if (nev < MAX_EV) {
        evs[nev].pev = pev;
        evs[nev++].due = vtd_ms() + ms;
    } else
        kprintf("ifs: too many events\n");
}
static void c_queue_event(u32 pev) { c_sched_event(pev, 0); }
static void c_kill_event(u32 pev)
{
    for (u32 i = 0; i < nev; i++)
        if (evs[i].pev == pev) {
            evs[i] = evs[--nev];
            return;
        }
}
static void c_free_ioreq(u32 pir)
{
    for (u32 i = 0; i < MAX_EVQ; i++)
        if ((u32)&evq[i].ir == pir)
            evq[i].used = 0;
}

static int running;
static void run_events(void)
{
    if (running || !nev)
        return;
    running = 1;
    u32 now = vtd_ms();
    for (u32 i = 0; i < nev;) {
        if ((int)(now - evs[i].due) < 0) {
            i++;
            continue;
        }
        struct event *e = (struct event *)evs[i].pev;
        evs[i] = evs[--nev];
        u32 k = 0;
        while (k < MAX_EVQ && evq[k].used)
            k++;
        if (k == MAX_EVQ)
            k = 0;                  /* our choice: the oldest packet is taken back */
        memset(&evq[k].ir, 0, sizeof evq[k].ir);
        evq[k].used = 1;
        evq[k].ir.pid = range_dos();
        vxd_events++;
        ((void (*)(u32, u32))e->func)((u32)e, (u32)&evq[k].ir);
        __asm__ volatile("cli; cld" ::: "memory");
        vxd_events--;
    }
    running = 0;
}

static void s_run_events(struct sregs *f)
{
    u32 had = nev;
    run_events();
    SETF(f, EFL_CF, !had);
}

static void c_complete_async(u32 pir) { c_wakeup(pir); }

void ifs_timer(void)
{
    run_events();
    fsd_timer();
    if (fsd_parked())
        return;
    if (vols_left) {
        vols_left = 0;
        for (u32 i = 0; i < MAX_FSVOL; i++)
            vol_release(&fsvols[i]);
    }
    if (rescan)
        scan();
}

/* ------------------------------------------------------------- services */

static void s_version(struct sregs *f)
{
    f->eax = IFSMGRVERSION;
    f->eflags &= ~EFL_CF;
}

static u32 add_prov(u32 fn, u32 prio, int dflt)
{
    if (nprov >= MAX_PROV)
        return ~0u;
    if (dflt)
        prio = 0;
    u32 k = nprov++;
    while (k && provs[k - 1].prio < prio) {
        provs[k] = provs[k - 1];
        k--;
    }
    provs[k].fn = fn;
    provs[k].prio = (u8)prio;
    provs[k].dflt = (u8)dflt;
    if (ifs_log)
        kprintf("ifs: local FSD %p registered, priority %x\n", fn, prio);
    for (u32 d = 0; d < 26; d++)
        ivol[d].tried = 0;          /* a new FSD may know the volumes the others did not */
    rescan = booted;
    return k + 1;
}

static u32 c_register_mount(u32 fn, u32 ver, u32 type)
{
    (void)ver;
    return add_prov(fn, type ? 0 : 0x40, type == 1);
}
static u32 c_register_net(u32 fn, u32 ver, u32 netid) { (void)fn; (void)ver; (void)netid; return 0x40 + nother++; }
static u32 c_register_mailslot(u32 fn, u32 ver) { (void)fn; (void)ver; return 0x40 + nother++; }
static u32 c_register_cfsd(u32 fn, u32 ver, u32 names) { (void)fn; (void)ver; (void)names; return 0x40 + nother++; }
static u32 c_register_prio(u32 type, u32 fn, u32 prio, u32 spl, u32 attr, u32 ver)
{
    (void)spl; (void)attr; (void)ver;
    if (type == 0)
        return add_prov(fn, prio, prio == 0);
    return 0x40 + nother++;
}
static u32 c_deregister(u32 type, u32 id, u32 force, u32 ver)
{
    (void)force; (void)ver;
    if (type == 0 && id && id <= nprov) {
        for (u32 d = 0; d < 26; d++)
            if (ivol[d].v && ivol[d].v->prov == id - 1)
                return ~0u;         /* still mounted */
    }
    return 0;
}

static u32 c_get_heap(u32 n) { return (u32)heap_alloc(n ? n : 1, 0); }
static void c_ret_heap(u32 p) { if (p) heap_free((void *)p); }
static u32 c_zero(void) { return 0; }

static void s_dostime(struct sregs *f)
{
    f->eax = dos_now(0, NULL);
    f->edx = vtd_ms() % 2000;
}

/* IFSMgr_Get_DOSTimeRounded: EAX points to three dwords, filled with the
 * time rounded up to the next two-second step (VFAT's time of the last
 * write), the time and the hundredths of a second past it (the creation
 * time). Found from what VFAT stored. */
static void s_dostime_rounded(struct sregs *f)
{
    u32 *out = (u32 *)f->eax;
    out[0] = dos_now(2, NULL);
    out[1] = dos_now(0, &out[2]);
}

/* the BCS character set of a call: OEM, else ANSI */
static int oem_of(u32 cs) { return cs == BCS_OEM; }

static u64 c_uni_to_bcs(u8 *dst, const u16 *src, u32 len, u32 max, u32 cs)
{
    u32 n = 0, fl = 0;
    for (u32 i = 0; i < len / 2 && src[i]; i++) {
        if (n >= max) {
            fl |= MAP_FLAG_TRUNCATE;
            break;
        }
        u8 b = cs == BCS_UNI ? (u8)src[i] : from_uni(src[i], oem_of(cs));
        if (!b) {
            b = '_';
            fl |= MAP_FLAG_LOSS;
        }
        dst[n++] = b;
    }
    if (n < max)
        dst[n] = 0;
    return (u64)fl << 32 | n;
}

static u64 c_uni_to_bcs_path(u8 *dst, const u16 *elem, u32 max, u32 cs)
{
    u32 len = *elem >= 2 ? *elem - 2u : 0;
    return c_uni_to_bcs(dst, elem + 1, len, max, cs);
}

static u64 c_bcs_to_uni(u16 *dst, const u8 *src, u32 len, u32 cs)
{
    u32 n = 0;
    for (u32 i = 0; i < len && src[i]; i++)
        dst[n++] = cs == BCS_UNI ? src[i] : to_uni(src[i], oem_of(cs));
    dst[n] = 0;
    return 2ull * n;
}

static u32 c_uni_to_upper(u16 *dst, const u16 *src, u32 len)
{
    u32 i = 0;
    for (; i < len / 2; i++)
        dst[i] = upc(src[i]);
    return 2 * i;
}

static u32 c_uni_char_to_oem(u32 c)
{
    u8 b = from_uni((u16)c, 1);
    return b ? b : '_';
}

static u32 c_bcs_to_bcs(u8 *dst, const u8 *src, u32 dcs, u32 scs, u32 max, int upper)
{
    u32 n = 0;
    for (; n < max && src[n]; n++) {
        u16 u = scs == BCS_UNI ? src[n] : to_uni(src[n], oem_of(scs));
        if (upper)
            u = upc(u);
        u8 b = dcs == BCS_UNI ? (u8)u : from_uni(u, oem_of(dcs));
        dst[n] = b ? b : '_';
    }
    if (n < max)
        dst[n] = 0;
    return n;
}
static u32 c_bcs_to_bcs0(u8 *d, const u8 *s, u32 dc, u32 sc, u32 m) { return c_bcs_to_bcs(d, s, dc, sc, m, 0); }
static u32 c_bcs_to_bcs1(u8 *d, const u8 *s, u32 dc, u32 sc, u32 m) { return c_bcs_to_bcs(d, s, dc, sc, m, 1); }

/* name matching (IFSMgr_MetaMatch): UFLG_DOS compares 11-character FCB
 * forms, the others a mask with "*" and "?" (common/mask.h) */
static u32 c_meta_match(const u16 *pat, const u16 *name, u32 sem)
{
    if (!(sem & (UFLG_NT | UFLG_NT_DOS))) {
        for (int i = 0; i < 11; i++)
            if (pat[i] != '?' && upc(pat[i]) != upc(name[i]))
                return 0;
        return 1;
    }
    return (u32)mask_match(pat, ulen(pat), name, ulen(name), upc);
}

static u32 c_parse_one(const u16 *e)
{
    u32 n = 0;
    while (e[n]) {
        if (e[n] == '\\' || e[n] == '/' || e[n] == ':')
            return ~0u;
        n++;
    }
    return n ? elem_flags(e, n) : ~0u;
}

/* FcbToShort(p83Name, pFcbName, trailDot): an 11-character FCB name
 * (8 + 3, padded with spaces) as "NAME.EXT"; with trailDot a name with
 * no extension ends in a dot. Unicode both. Observed with VFAT: it asks
 * for the volume label and each directory entry. Our choice: the length
 * of the result in bytes, the terminating zero not counted. */
static u32 c_fcb_to_short(u16 *dst, const u16 *fcb, u32 trail_dot)
{
    u32 n = 0, b = 8, e = 11;
    while (b && fcb[b - 1] == ' ')
        b--;
    while (e > 8 && fcb[e - 1] == ' ')
        e--;
    for (u32 i = 0; i < b; i++)
        dst[n++] = fcb[i];
    if (e > 8 || trail_dot)
        dst[n++] = '.';
    for (u32 i = 8; i < e; i++)
        dst[n++] = fcb[i];
    dst[n] = 0;
    return n * 2;
}

int ifs_bad83(u16 c)
{
    return c <= 0x20 || bad83(c) || c == '"' || c == '*' || c == '/' || c == ':' || c == '<' || c == '>' || c == '?' ||
           c == '\\' || c == '|';
}

/* a character an 8.3 name may hold (after upper-casing): not a control
 * character, not one of "*+,./:;<=>?[\]| or space, and one the OEM code
 * page has */
static int ok83(u16 c)
{
    return !ifs_bad83(c) && c != '.' && c != 0x7F && (c < 0x80 || from_uni(c, 1));
}

#define BASIS_TRUNC 0x01            /* a part was too long, or spaces or dots went */
#define BASIS_LOSS 0x02             /* a character became '_' */
#define BASIS_UPCASE 0x04           /* a character was upper-cased */

/* the FCB name (11 characters) an element of len bytes gives, and the
 * BASIS_* flags of what had to change; the extension is what follows the
 * last dot, leading dots and every space and dot of the base go */
static u32 fcb_basis(u16 *fcb, const u16 *src, u32 len)
{
    u32 n = len / 2, dot = n, fl = 0, k = 0;
    for (u32 i = 0; i < 11; i++)
        fcb[i] = ' ';
    for (u32 i = 0; i < n; i++)
        if (src[i] == '.')
            dot = i;
    u32 lead = 0;
    while (lead < n && src[lead] == '.')
        lead++;
    if (dot < lead)
        dot = n;                    /* ".profile": no extension */
    for (u32 i = 0; i < n; i++) {
        u16 c = src[i];
        if (i == dot) {
            k = 8;
            continue;
        }
        if (c == ' ' || (c == '.' && i < dot)) {
            fl |= BASIS_TRUNC;
            continue;
        }
        if ((i < dot && k >= 8) || (i > dot && k >= 11)) {
            fl |= BASIS_TRUNC;
            continue;
        }
        u16 u = upc(c);
        if (u != c)
            fl |= BASIS_UPCASE;
        if (!ok83(u)) {
            u = '_';
            fl |= BASIS_LOSS;
        }
        fcb[k++] = u;
    }
    return fl;
}

/* CreateBasis(pBasisName, pUniName, len): the basis of a short name for a
 * long one (len bytes), as an FCB name; the BASIS_* flags. Observed with
 * VFAT: called for each new name, then MatchBasisName against the
 * directory's names. */
static u32 c_create_basis(u16 *basis, const u16 *name, u32 len) { return fcb_basis(basis, name, len); }

/* the numeric tail of an FCB name: n of "BASE~n", 0 if it has none */
static u32 tail_of(const u16 *fcb, u32 *at)
{
    u32 e = 8;
    while (e && fcb[e - 1] == ' ')
        e--;
    u32 i = e, n = 0, m = 1;
    while (i && fcb[i - 1] >= '0' && fcb[i - 1] <= '9') {
        n += (fcb[i - 1] - '0') * m;
        m *= 10;
        i--;
    }
    if (i == e || !i || fcb[i - 1] != '~' || fcb[i] == '0')
        return 0;
    *at = i - 1;
    return n;
}

/* MatchBasisName(pBasisName, pName): whether the FCB name pName is the
 * basis with a numeric tail; the tail, else 0 (our reading: VFAT counts
 * the tails in use) */
static u32 c_match_basis(const u16 *basis, const u16 *name)
{
    u32 at = 0, t = tail_of(name, &at);
    if (!t)
        return 0;
    for (u32 i = 8; i < 11; i++)
        if (basis[i] != name[i])
            return 0;
    for (u32 i = 0; i < at; i++)
        if (basis[i] != name[i])
            return 0;
    return t;
}

/* AppendBasisTail(pBasisName, tail): "~tail" at the end of the base part,
 * which is cut to make room; 0 if the tail does not fit */
static u32 c_append_tail(u16 *basis, u32 tail)
{
    u16 d[8];
    u32 nd = 0;
    do {
        d[nd++] = (u16)('0' + tail % 10);
        tail /= 10;
    } while (tail && nd < 7);
    if (tail)
        return 0;
    u32 e = 8;
    while (e && basis[e - 1] == ' ')
        e--;
    if (e > 8 - 1 - nd)
        e = 8 - 1 - nd;
    basis[e++] = '~';
    while (nd)
        basis[e++] = d[--nd];
    while (e < 8)
        basis[e++] = ' ';
    return 1;
}

/* SE 49h: copy a Unicode element into eleven space-padded WCHARs.
 * A dot starts the extension early. Preserve case and wildcards. */
static u32 c_short_to_fcb(u16 *fcb, const u16 *name, u32 len)
{
    u32 j = 0;
    for (u32 i = 0; i < 11; i++)
        fcb[i] = ' ';
    while (j < len / 2 && j < 8 && name[j] != '.') {
        fcb[j] = name[j];
        j++;
    }
    if (j < len / 2 && name[j] == '.')
        j++;
    for (u32 i = 8; i < 11 && j < len / 2; i++)
        fcb[i] = name[j++];
    return 22;
}

/* 78h writes eleven OEM bytes, not eleven WCHARs. On SE the low
 * bit is set on success, and an invalid name starts with a null. */
static u32 c_short_to_oem_fcb(u8 *fcb, const u16 *name, u32 len)
{
    u32 k = 0, last = 0, limit = 8;
    if (!len) {
        fcb[0] = 0;
        return 0;
    }
    memset(fcb, ' ', 11);
    for (u32 i = 0; i < len / 2; i++) {
        u16 c = name[i];
        if (c == '.' && k && limit == 8) {
            limit = 11;
            k = 8;
            last = '.';
        } else if (k == limit || (!ok83(c) && c != '?')) {
            fcb[0] = 0;
            return 0;
        } else {
            last = fcb[k++] = from_uni(c, 1);
        }
    }
    return last | 1;
}

/* ShortToLossyFcb(pFcbName, pName, len, flags): a name (len bytes) as an
 * FCB name: preserve case, the part before the last dot in 8 characters and
 * the part after it in 3, characters an 8.3 name cannot hold as '_'.
 * SE returns one for a lossless conversion (e.g. DESCRIPT.ION). */
static u32 c_short_to_lossy_fcb(u16 *fcb, const u16 *src, u32 len, u32 flags)
{
    (void)flags;
    u32 n = len / 2, dot = n, lossy = 0;
    for (u32 i = 0; i < 11; i++)
        fcb[i] = ' ';
    for (u32 i = 0; i < n; i++)
        if (src[i] == '.')
            dot = i;
    for (u32 i = 0, k = 0; i < n; i++) {
        u16 c = src[i];
        if (i == dot) {
            k = 8;
            continue;
        }
        if ((i < dot && k >= 8) || (i > dot && k >= 11) || (c == '.' && i < dot)) {
            lossy = 1;
            continue;
        }
        if (!ok83(c) && c != 0x7F) {
            c = '_';
            lossy = 1;
        }
        fcb[k++] = c;
    }
    return !lossy;
}

/* IFSMgr_GetConversionTablePtrs: the address of a count and six table
 * pointers, Unicode to ANSI, Unicode to OEM, ANSI to Unicode, OEM to
 * Unicode, the upper-case deltas and the upper-case index (layouts as
 * Geoff Chappell's notes on the IFSMgr code page tables describe them;
 * docs/cleanroom/ifsmgr.md). VFAT reads them itself, for example the
 * upper-case index by character. Built from our code pages on first use. */
#define UPC_N 0x587                 /* characters the upper-case tables cover */
struct crange { u16 lower, higher, first, last; u32 look; };
_Static_assert(sizeof(struct crange) == 12, "range definition");

/* Unicode to one code page: one single-byte range per 256 characters
 * that hold one of its characters, 5Fh where it has none */
static u8 *uni_to_cp_table(int oem)
{
    u8 pages[256];
    u32 np = 0;
    for (u32 pg = 0; pg < 256; pg++) {
        int any = pg == 0;
        for (u32 b = 0x80; b < 256 && !any; b++)
            any = to_uni((u8)b, oem) >> 8 == pg;
        if (any)
            pages[np++] = (u8)pg;
    }
    /* the root first, at offset 0, so no link points at it */
    u32 hdr = np * sizeof(struct crange);
    u8 *t = heap_alloc(hdr + np * 256, 1);
    if (!t)
        return NULL;
    struct crange *r = (struct crange *)t;
    struct crange tmp[256];
    for (u32 i = 0; i < np; i++) {
        tmp[i].first = (u16)(pages[i] << 8);
        tmp[i].last = (u16)(pages[i] << 8 | 0xFF);
        u8 *a = t + hdr + i * 256;
        for (u32 c = 0; c < 256; c++) {
            u16 u = (u16)(tmp[i].first + c);
            u8 b = from_uni(u, oem);
            a[c] = b || !u ? b : 0x5F;
        }
        tmp[i].look = (hdr + i * 256) << 1 | 1;
    }
    /* a balanced tree: the middle range of each part is the root of its
     * subtree; slots in preorder, so the root is at offset 0 (where no
     * link can point) */
    u32 slot[256], next = 0;
    u32 stack_lo[16], stack_hi[16], sp = 0;
    stack_lo[sp] = 0; stack_hi[sp++] = np;
    while (sp) {
        u32 lo = stack_lo[--sp], hi = stack_hi[sp];
        if (lo >= hi)
            continue;
        u32 m = (lo + hi) / 2;
        slot[m] = next++;
        stack_lo[sp] = lo; stack_hi[sp++] = m;
        stack_lo[sp] = m + 1; stack_hi[sp++] = hi;
    }
    for (u32 k = 0; k < np; k++)
        r[slot[k]] = tmp[k];
    /* links: the middles of the two halves */
    for (u32 k = 0; k < np; k++) {
        u32 lo = 0, hi = np;
        while (1) {                 /* find k's subtree bounds */
            u32 m = (lo + hi) / 2;
            if (m == k)
                break;
            if (k < m)
                hi = m;
            else
                lo = m + 1;
        }
        u32 m = (lo + hi) / 2, l = (lo + m) / 2, h = (m + 1 + hi) / 2;
        r[slot[k]].lower = lo < m ? (u16)(slot[l] * sizeof *r) : 0;
        r[slot[k]].higher = m + 1 < hi ? (u16)(slot[h] * sizeof *r) : 0;
    }
    return t;
}

/* one code page to Unicode: every byte a single-byte character, one range */
static u8 *cp_to_uni_table(int oem)
{
    u8 *t = heap_alloc(0x20 + sizeof(struct crange) + 512, 1);
    if (!t)
        return NULL;
    memset(t, 0xFF, 0x20);
    struct crange *r = (struct crange *)(t + 0x20);
    r->first = 0;
    r->last = 0xFF;
    r->look = sizeof *r << 1;       /* from the range definitions, times two */
    u16 *a = (u16 *)(r + 1);
    for (u32 b = 0; b < 256; b++)
        a[b] = to_uni((u8)b, oem);
    return t;
}

static u32 conv_ptrs[7];

/* A byte of the upper-case index is the offset of the character's delta in
 * the table of words. The first five deltas are 0, and the offsets 0..8
 * that reach only them tell what an unchanged character may do in a name
 * (read from the tables of Windows 98 SE). VFAT needs the kinds: with all
 * of them 0 it does not see that "Mixed.Txt" and MIXED.TXT are one entry. */
static u32 char_kind(u32 c)
{
    switch (c) {
    case 0: return 0;
    case '/': case '\\': return 1;
    case '"': case ':': case '<': case '>': case '|': return 2;
    case ' ': return 3;
    case '*': return 4;
    case '?': return 5;
    case '.': return 6;
    case '+': case ',': case ';': case '=': case '[': case ']': return 7;
    }
    return c < 0x20 || (c >= 0x80 && c < 0xA0) ? 2 : 8;
}

static u32 c_conversion_tables(void)
{
    if (conv_ptrs[0])
        return (u32)conv_ptrs;
    u8 *idx = heap_alloc(UPC_N, 1);
    u16 *delta = heap_alloc(256, 1);
    if (!idx || !delta)
        goto fail;
    memset(delta, 0, 256);
    u32 nd = 5;
    for (u32 c = 0; c < UPC_N; c++) {
        u16 d = (u16)(c - upc((u16)c));
        u32 k = 5;
        while (d && k < nd && delta[k] != d)
            k++;
        if (d && k == nd) {
            if (nd == 128)
                d = 0;
            else
                delta[nd++] = d;
        }
        idx[c] = (u8)(d ? 2 * k : char_kind(c));
    }
    conv_ptrs[1] = (u32)uni_to_cp_table(0);
    conv_ptrs[2] = (u32)uni_to_cp_table(1);
    conv_ptrs[3] = (u32)cp_to_uni_table(0);
    conv_ptrs[4] = (u32)cp_to_uni_table(1);
    if (!conv_ptrs[1] || !conv_ptrs[2] || !conv_ptrs[3] || !conv_ptrs[4])
        goto fail;
    conv_ptrs[5] = (u32)delta;
    conv_ptrs[6] = (u32)idx;
    conv_ptrs[0] = 6;
    return (u32)conv_ptrs;
fail:
    for (u32 i = 1; i <= 4; i++) {
        if (conv_ptrs[i])
            heap_free((void *)conv_ptrs[i]);
        conv_ptrs[i] = 0;
    }
    if (idx)
        heap_free(idx);
    if (delta)
        heap_free(delta);
    return 0;
}

/* IFSMgr_FSDParsePath: ir_data a path ("X:\..." or "\..."), in the
 * system's ANSI code page (our choice) */
static u32 c_fsd_parse(struct ioreq *ir)
{
    char buf[262];
    const char *s = (const char *)ir->data;
    u32 o = 0;
    if (s[0] && s[1] != ':') {
        buf[o++] = 'C';
        buf[o++] = ':';
    }
    for (u32 i = 0; s[i] && o < sizeof buf - 1; i++)
        buf[o++] = s[i];
    buf[o] = 0;
    if (ir->ppath == 0xFFFFFBBBu || !ir->ppath)
        ir->ppath = (u32)heap_alloc(PP_MAX, 0);
    static u16 ufn[262], up[262];
    u32 fl = 0;
    int e = ir->ppath ? parse(buf, (u8 *)ir->ppath, ufn, up, 1, 0, &fl) : 8;
    ir->error = (s16)e;
    return fl;
}

static void s_drive_info(struct sregs *f)
{
    u32 d = f->edx & 0xFF;
    int ours = d < 26 && (ivol[d].v || ivol[d].claimed);
    f->eax = 0;
    SETF(f, EFL_CF, !ours);
}

/* IFSMgr_CDROM_Attach: the VRP CDFS sends its own requests to the drive
 * with (the device requests of DOS programs, audio). A drive with no disc
 * gives its default volume's, as on Windows 98 SE, where MSCDEX's device
 * status works on an empty drive. The volume stays until the detach. */
static u32 c_cdrom_attach(u32 d, u32 *pvrp, u32 do_mount)
{
    if (d >= 26)
        return ~0u;
    int there = do_mount ? ready(d) : ivol[d].v != NULL;
    struct vrp *vr = there ? ivol[d].v->vrp : do_mount ? ivol[d].none : NULL;
    if (!vr)
        return ~0u;
    if (there)
        ivol[d].v->handles++;
    if (pvrp)
        *pvrp = (u32)vr;
    return 0;
}

static u32 c_cdrom_detach(u32 d, u32 vrp)
{
    for (u32 k = 0; k < MAX_FSVOL; k++) {
        struct fsvol *o = &fsvols[k];
        if (o->used && o->drive == d && (u32)o->vrp == vrp && o->handles) {
            o->handles--;
            vol_release(o);
            break;
        }
    }
    return 0;
}
static u32 c_notify_arrival(u32 d) { if (d < 26) ivol[d].tried = 0; return 0; }
static u32 c_notify_removal(u32 d) 
{
    if (d < 26 && ivol[d].v && ivol[d].removable)
        ivol[d].v->vrp->event_flags |= VRP_ef_media_uncertain;
    return 0;
}

/* hooks: the new one is called first and calls on through *returned */
static u32 c_install_hook(u32 fn)
{
    for (u32 i = 0; i < MAX_HOOK; i++)
        if (!hooks[i].fn) {
            hooks[i].fn = fn;
            hooks[i].prev = hook_top;
            hook_top = fn;
            return (u32)&hooks[i].prev;
        }
    return 0;
}

static u32 c_remove_hook(u32 fn)
{
    for (u32 i = 0; i < MAX_HOOK; i++) {
        if (hooks[i].fn != fn)
            continue;
        if (hook_top == fn)
            hook_top = hooks[i].prev;
        else
            for (u32 j = 0; j < MAX_HOOK; j++)
                if (hooks[j].fn && hooks[j].prev == fn)
                    hooks[j].prev = hooks[i].prev;
        hooks[i].fn = 0;
        return 0;
    }
    return ~0u;
}

/* ------------------------------------------------- IFSMgr_Ring0_FileIO */

static int r0_path(u32 p, char *buf, u32 size)
{
    const char *s = (const char *)p;
    for (u32 i = 0; i < size; i++)
        if (!(buf[i] = s[i]))
            return 1;
    return 0;
}

static void r0_ret(struct sregs *f, int e)
{
    if (e) {
        f->eax = (u32)e;
        f->eflags |= EFL_CF;
    } else
        f->eflags &= ~EFL_CF;
}

/* the path is on a drive of the kernel's own FAT */
static int r0_own(const char *a)
{
    int d = drive_of(a);
    return d >= 0 && kfs_vol((u32)d) != NULL;
}

static int r0_attr(const char *a, u32 *at)
{
    struct dirent de;
    u32 sz, dt;
    if (!r0_own(a))
        return ifs_getattr(a, at, &sz, &dt);
    int e = kfs_lfn_getattr(a, &de);
    *at = e ? 0 : de.attr;
    return e;
}

static void s_ring0_fileio(struct sregs *f)
{
    char a[260], b[260];
    u32 fn = f->eax & 0xFFFF;
    int e = 0;
    struct ih *ih;
    switch (fn & 0xFF00) {
    case 0xD500: {                  /* open or create */
        if (!r0_path(f->esi, a, sizeof a)) {
            e = 3;
            break;
        }
        u32 mode = f->ebx & 0xFF, action = f->edx & 0xFF, attr = f->ecx & 0xFF, taken = 1, h;
        if (r0_own(a)) {
            if (!(ih = ih_new((u32)drive_of(a)))) {
                e = 4;
                break;
            }
            void *kf = kfs_r0_open(a, mode, action, attr, &taken, &e);
            if (!kf) {
                ih->kind = 0;
                break;
            }
            ih->kind = 3;
            ih->who = IFS_R0;
            ih->kf = kf;
            ih->mode = mode;
            f->eax = ih_num(ih);
            f->ecx = taken;
            break;
        }
        if ((e = ifs_open(a, mode, action, attr, IFS_R0, &h, &taken)) != 0)
            break;
        f->eax = h;
        f->ecx = taken;
        break;
    }
    case 0xD600: {                  /* read, write */
        u32 done = 0;
        int wr = fn & 1;
        if ((ih = ih_get(f->ebx)) && ih->kind == 3) {
            e = kfs_r0_rw(ih->kf, f->edx, (void *)f->esi, f->ecx, wr, &done);
        } else
            e = ifs_rw(f->ebx, f->edx, (void *)f->esi, f->ecx, wr, &done);
        if (wr && !e && !done && f->ecx)
            e = ih && ih->kind == 3 ? E_FULL : 0x70;    /* programs get a count of 0, ring 0 the error */
        f->ecx = done;
        if (!e)
            f->eax = done;
        break;
    }
    case 0xD700:                    /* close a file, end a search */
    case 0xDC00:
        e = ifs_close(f->ebx);
        break;
    case 0xD800: {
        u32 sz = 0;
        if ((ih = ih_get(f->ebx)) && ih->kind == 3)
            sz = kfs_r0_size(ih->kf);
        else
            e = ifs_size(f->ebx, &sz);
        f->eax = sz;
        break;
    }
    case 0x4E00: {                  /* LFN find first: EDX -> WIN32_FIND_DATA (Unicode) */
        if (!r0_path(f->esi, a, sizeof a)) {
            e = 3;
            break;
        }
        if ((e = find_open(a, f->ecx, (struct w32find *)f->edx, &ih)) != 0)
            break;
        ih->who = IFS_R0;
        f->eax = ih_num(ih);
        break;
    }
    case 0x4F00: {
        if (!(ih = ih_get(f->ebx)) || ih->kind != 2) {
            e = 6;
            break;
        }
        e = find_more(ih, (struct w32find *)f->edx);
        break;
    }
    case 0x4300: {
        if (!r0_path(f->esi, a, sizeof a)) {
            e = 3;
            break;
        }
        if ((fn & 0xFF) == 1) {
            e = r0_own(a) ? kfs_lfn_setattr(a, (u8)f->ecx) : ifs_setattr(a, f->ecx);
            break;
        }
        u32 at;
        if (!(e = r0_attr(a, &at)))
            f->ecx = at;
        break;
    }
    case 0x5600:
        if (!r0_path(f->esi, a, sizeof a) || !r0_path(f->edx, b, sizeof b))
            e = 3;
        else
            e = r0_own(a) ? kfs_lfn_rename(a, b, NULL) : ifs_rename(a, b, 1);
        break;
    case 0x4100: {                  /* CX: as for INT 21h AX=7141h, so hidden files are not there without it */
        u32 at;
        e = !r0_path(f->esi, a, sizeof a) ? 3 : r0_attr(a, &at) ? 0 : fsd_attr_ok(f->ecx, at & ~0x10u) ? 0 : 2;
        if (!e)
            e = r0_own(a) ? kfs_lfn_delete(a) : ifs_delete(a, 1);
        break;
    }
    case 0x3600: {
        u32 spc, bps, total, fr, d = (f->edx & 0xFF) - 1;
        if (!(e = ifs_space(d, &spc, &bps, &total, &fr))) {
            f->eax = spc;
            f->ebx = fr;
            f->ecx = bps;
            f->edx = total;
        }
        break;
    }
    case 0x5C00: {                  /* lock (AL 0), unlock (1) for process ECX */
        int un = fn & 1;
        ih = ih_get(f->ebx);
        if (!ih || ih->kind != 3)
            e = ifs_lock(f->ebx, un, f->ecx, f->edx, f->esi);
        else if (un)
            e = kfs_fsd_unlock(ih->kf, f->ebx, f->ecx, f->edx, f->esi);
        else if (!(e = kfs_fsd_lock(ih->kf, f->ebx, f->ecx, f->edx, f->esi, LOCKF_DOS)))
            ih->locks = 1;
        break;
    }
    default:
        if (ifs_log)
            kprintf("ifs: Ring0_FileIO %x not done\n", fn);
        e = 1;
    }
    r0_ret(f, e);
}

/* ----------------------------------------------------------------- init */

static void s_nc(struct sregs *f) { f->eflags &= ~EFL_CF; }
static void s_cf(struct sregs *f) { f->eflags |= EFL_CF; }

INIT void ifs_services(void)
{
    static const struct builtin_svc s[] = {
        { 0x00, s_version },
        { 0x07, s_dostime },
        { 0x32, s_ring0_fileio },
        { 0x34, s_cf },             /* IFSMgr_Get_Drive_Info: not one of ours */
        { 0x35, s_drive_info },     /* IFSMgr_Ring0GetDriveInfo */
        { 0x69, s_run_events },
        { 0x77, s_dostime_rounded },        /* IFSMgr_Get_DOSTimeRounded */
        { 0x7B, s_nc },             /* IFSMgr_Ring0IsCPSingleByte: our code pages are */
    };
    ifs_log = vmm_flag("W98RW_IFSLOG");
    {
        const char *l = vmm_getenv("W98RW_IFSLOG");
        if (l && l[0] == '2' && !l[1])
            ifs_log = 2;
    }
    hook_top = vmm_centry((u32)hook_base);
    vmm_builtin(&ifs_ddb, ifs_tab, NSVC, s, NELEM(s));
    ifs_ddb.init_order = 0x10100000;    /* after IOS */
    ifs_ddb.major = 4;
    ifs_ddb.minor = 10;
#define C(n, f) ifs_tab[n] = (u32)(f)
    C(0x01, c_register_mount);
    C(0x02, c_register_net);
    C(0x03, c_register_mailslot);
    C(0x0B, c_complete_async);
    C(0x0C, c_zero);                /* IFSMgr_RegisterHeap */
    C(0x0D, c_get_heap);
    C(0x0E, c_ret_heap);
    C(0x0F, c_zero);                /* CheckHeap */
    C(0x10, c_zero);                /* CheckHeapItem */
    C(0x11, c_zero);                /* FillHeapSpare */
    C(0x12, c_block);
    C(0x13, c_wakeup);
    C(0x14, c_yield);
    C(0x15, c_sched_event);
    C(0x16, c_queue_event);
    C(0x17, c_kill_event);
    C(0x18, c_free_ioreq);
    C(0x1D, c_zero);                /* printf */
    C(0x1F, c_zero);                /* LogEntry */
    C(0x2F, c_cdrom_attach);
    C(0x30, c_cdrom_detach);
    C(0x36, c_block_noev);
    C(0x39, ifs_dos_to_ft);
    C(0x3A, ifs_ft_to_dos);
    C(0x3D, c_meta_match);
    C(0x40, c_uni_to_bcs);
    C(0x41, c_uni_to_bcs_path);
    C(0x42, c_bcs_to_uni);
    C(0x43, c_uni_to_upper);
    C(0x44, c_uni_char_to_oem);
    C(0x45, c_create_basis);
    C(0x46, c_match_basis);
    C(0x47, c_append_tail);
    C(0x49, c_short_to_fcb);
    C(0x78, c_short_to_oem_fcb);
    C(0x48, c_fcb_to_short);
    C(0x51, c_conversion_tables);
    C(0x6E, c_short_to_lossy_fcb);
    range_services(ifs_tab);        /* 52h-59h, kfsrange.c */
    C(0x4B, c_zero);                /* Query_PhysLock: no lock */
    C(0x4C, c_zero);                /* _VolFlush */
    C(0x4D, c_notify_arrival);
    C(0x4E, c_notify_removal);
    C(0x4F, c_zero);                /* QueryVolumeRemoval: it may go */
    C(0x5E, c_fsd_parse);
    C(0x60, c_zero);                /* GetTimeZoneBias: local time is the clock's */
    C(0x61, c_zero);                /* PNPEvent */
    C(0x62, c_register_cfsd);
    C(0x67, c_install_hook);
    C(0x68, c_remove_hook);
    C(0x70, c_bcs_to_bcs0);
    C(0x73, c_parse_one);
    C(0x74, c_bcs_to_bcs1);
    C(0x75, c_deregister);
    C(0x76, c_register_prio);
    C(0x7A, c_zero);                /* UpdateTimezoneInfo */
#undef C
}

/* ------------------------------------------- for the kernel's own FSDs */

u32 ifs_add_fsd(u32 mount_fn, u32 prio) { return add_prov(mount_fn, prio, 0); }
u16 ifs_oem_to_uni(u8 b) { return to_uni(b, 1); }
INIT u32 ifs_oemcp(void) { cp_init(); return oemcp; }
u8 ifs_uni_to_oem(u16 c) { return from_uni(c, 1); }
u16 ifs_upcase(u16 c) { return upc(c); }
u32 ifs_meta_match(const u16 *pat, const u16 *name, u32 sem) { return c_meta_match(pat, name, sem); }

int fsd_ok(struct ioreq *ir) { (void)ir; return 0; }
int fsd_nofunc(struct ioreq *ir) { return fsd_fail(ir, 1); }

void fsd_time(u32 *ft, u32 datetime)
{
    u64 t = ifs_dos_to_ft(datetime);
    ft[0] = (u32)t;
    ft[1] = (u32)(t >> 32);
}

/* want: the attributes searched for (low byte) and those that must be
 * there (the next byte) */
int fsd_attr_ok(u32 want, u32 have)
{
    u32 must = (want >> 8) & 0x3F;
    if ((must & have) != must || (have & 0x08 & ~want))
        return 0;
    return !(have & 0x16 & ~want);
}

void fsd_pattern(const u8 *pp, u16 *pat, u32 max)
{
    u32 last = *(const u16 *)(pp + 2), n = 1;
    pat[0] = '*';
    if (last < *(const u16 *)pp) {
        n = (*(const u16 *)(pp + last) - 2u) / 2;
        if (n > max)
            n = max;
        memcpy(pat, pp + last + 2, 2 * n);
    }
    pat[n] = 0;
}

int fsd_match(const u16 *pat, const u16 *name, const u16 *alias)
{
    return c_meta_match(pat, name, UFLG_NT | UFLG_META) || (alias[0] && c_meta_match(pat, alias, UFLG_NT | UFLG_META));
}

static int fsd_find_close(struct ioreq *ir)
{
    heap_free((void *)ir->fh);
    return 0;
}

const struct hndlmisc fsd_find_misc = {
    IFS_VERSION, IFS_REVISION, 8,
    { 0, (u32)fsd_find_close, 0, 0, 0, 0, 0, 0 },
};
