/* SPDX-License-Identifier: GPL-2.0-or-later
 * Long file names for DOS programs: INT 21h AX=71xxh, as Windows 98 gives
 * them, on the drives the kernel serves (docs/cleanroom/lfn.md).
 *
 * The FAT volumes of the kernel's disks (kfs.c, fat.c) keep VFAT long
 * names; the drives of file system drivers (ifsmgr.c, isofs.c for CD-ROM
 * discs with Joliet names) are asked with long name semantics. Every
 * call names a drive (by its path, a register, a search handle or a DOS
 * file handle): one the kernel does not serve goes on to DOS, which has
 * no long names and answers AX=7100h.
 *
 * Most calls are done here, without DOS. Two need DOS's own state: the
 * open (716Ch) makes a DOS file handle, the change of directory (713Bh)
 * sets DOS's current directory. Those become DOS's 8.3 calls (AH=6Ch,
 * AH=3Bh) with the path in 8.3 names, written on the program's stack:
 * the program goes on at a stub that makes the INT 21h and then comes
 * back here (lfn_back), where its registers and stack are put back. A
 * file that gets a long name is made here first; DOS then opens it by
 * its alias.
 *
 * Callers: kfs_int21 (an INT 21h instruction of V86 code) and dpmi.c
 * (INT 31h AX=0300h for vector 21h, as DJGPP programs reach DOS). */
#include "kernel.h"
#include "bootinfo.h"
#include "vmmint.h"
#include "kfs.h"
#include "kfsint.h"
#include "ifs.h"
#include "ios.h"

#define E_NOTSUP 0x7100
#define E_NOTSAME 0x11

static u16 stub_seg, stub_off;          /* INT 21h, then lfn_back */
static void lfn_back(struct regs *r);

INIT void lfn_init(void)
{
    if (!v86_int_stub(0x21, lfn_back, &stub_seg, &stub_off))
        kprintf("lfn: no V86 stub left: long file name opens go to DOS\n");
}

/* ------------------------------------------------------------ strings */

static void scpy(char *d, const char *s, u32 size)
{
    u32 i = 0;
    for (; s[i] && i + 1 < size; i++)
        d[i] = s[i];
    d[i] = 0;
}

/* "dir" + "\" + "name" (dir "X:" or "X:\A") */
static int join(char *out, u32 size, const char *dir, const char *name)
{
    u32 a = strlen(dir), b = strlen(name);
    if (a + 1 + b + 1 > size)
        return 0;
    memcpy(out, dir, a);
    out[a] = '\\';
    memcpy(out + a + 1, name, b + 1);
    return 1;
}

/* an ASCIZ string of V86 memory; 0 if longer than size - 1 */
static int get_str(u32 lin, char *buf, u32 size)
{
    for (u32 i = 0; i < size; i++)
        if (!(buf[i] = (char)peek8(V(lin + i))))
            return 1;
    return 0;
}

static void put_str(u32 lin, const char *s, u32 max)
{
    u32 i = 0;
    for (; s[i] && i + 1 < max; i++)
        poke8(V(lin + i), (u8)s[i]);
    poke8(V(lin + i), 0);
}

static u16 fold(u16 c) { return ifs_upcase(c); }

/* OEM -> UCS-2 (n characters) */
static u32 to_u(const char *s, u32 n, u16 *u)
{
    for (u32 i = 0; i < n; i++)
        u[i] = ifs_oem_to_uni((u8)s[i]);
    return n;
}

/* UCS-2 -> OEM; *lossy when a character is not in the code page ("_") */
static void to_oem(const u16 *u, u32 n, char *out, u32 size, int *lossy)
{
    u32 o = 0;
    for (u32 i = 0; i < n && o + 1 < size; i++) {
        u8 b = ifs_uni_to_oem(u[i]);
        if (!b) {
            b = '_';
            *lossy = 1;
        }
        out[o++] = (char)b;
    }
    out[o] = 0;
}

static int ueq(const u16 *a, u32 an, const u16 *b, u32 bn)
{
    if (an != bn)
        return 0;
    for (u32 i = 0; i < an; i++)
        if (fold(a[i]) != fold(b[i]))
            return 0;
    return 1;
}

/* the 8.3 name of an FCB-form name: "NAME.EXT" */
static void name83(const u8 *n, char *out)
{
    u32 k = 0;
    for (u32 i = 0; i < 8 && n[i] != ' '; i++)
        out[k++] = (char)n[i];
    if (n[8] != ' ') {
        out[k++] = '.';
        for (u32 i = 8; i < 11 && n[i] != ' '; i++)
            out[k++] = (char)n[i];
    }
    out[k] = 0;
}

static int bad83(u8 c)
{
    return c < 0x20 || c == ' ' || c == '"' || c == '*' || c == '+' || c == ',' || c == '/' || c == ':' ||
           c == ';' || c == '<' || c == '=' || c == '>' || c == '?' || c == '[' || c == '\\' || c == ']' ||
           c == '|' || c == '.';
}

/* a name DOS can take as it is (any case: it is stored in upper case) */
static int is_83(const char *s)
{
    u32 base = 0, ext = 0, dots = 0;
    for (u32 i = 0; s[i]; i++) {
        u8 c = (u8)s[i];
        if (c == '.') {
            if (dots++ || !base)
                return 0;
            continue;
        }
        if (bad83(c))
            return 0;
        if (dots)
            ext++;
        else
            base++;
    }
    return base && base <= 8 && ext <= 3 && !(dots && !ext);
}

static u8 upper_oem(u8 c)
{
    if (c >= 'a' && c <= 'z')
        return (u8)(c - 32);
    if (c < 0x80)
        return c;
    u8 b = ifs_uni_to_oem(fold(ifs_oem_to_uni(c)));
    return b ? b : c;
}

/* The basis of an alias (the FAT specification's basis-name rule): upper
 * case, no spaces, no periods but the last, + , ; = [ ] as "_", 8
 * characters before the last period and 3 after it. FCB form. */
static void basis(const char *l, u8 *fcb)
{
    while ((*l == '.' || *l == ' ') && l[1])
        l++;                            /* ".name" is a name, not an extension */
    u32 n = strlen(l), last = n;
    for (u32 i = 0; i < n; i++)
        if (l[i] == '.')
            last = i;
    memset(fcb, ' ', 11);
    u32 k = 0;
    for (u32 i = 0; i < last && k < 8; i++) {
        u8 c = (u8)l[i];
        if (c == ' ' || c == '.')
            continue;
        c = upper_oem(c);
        if (bad83(c))
            c = '_';
        fcb[k++] = c;
    }
    if (!k)
        fcb[k++] = '_';
    k = 8;
    for (u32 i = last + 1; i < n && k < 11; i++) {
        u8 c = (u8)l[i];
        if (c == ' ')
            continue;
        c = upper_oem(c);
        if (bad83(c))
            c = '_';
        fcb[k++] = c;
    }
}

static void upper83(const char *s, u8 *fcb)
{
    memset(fcb, ' ', 11);
    u32 k = 0;
    for (u32 i = 0; s[i]; i++) {
        if (s[i] == '.')
            k = 8;
        else
            fcb[k++] = upper_oem((u8)s[i]);
    }
}

/* the FCB form of name s: 1 if DOS can take s as it is, else only the
 * basis of an alias */
static int fcb_of(const char *s, u8 *fcb)
{
    int k = is_83(s);
    (k ? upper83 : basis)(s, fcb);
    return k;
}

/* ------------------------------------------------------------- paths */

#define PMAX 262                        /* a path with the NUL, and a spare byte */

static int bad_long(u8 c, int wild)
{
    if (c < 0x20 || c == '"' || c == '/' || c == '\\' || c == ':' || c == '<' || c == '>' || c == '|')
        return 1;
    return !wild && (c == '*' || c == '?');
}

/* The program's path into "X:\A\B" ("X:" for the root): the current
 * directory in front of a relative one, "." and ".." resolved, trailing
 * spaces and periods of each name dropped (a mask such as "*." keeps one).
 * wild: the last part may hold wildcards. 0, E_PNF or E_FNF (a bad name); *drive. */
static int above;                       /* the last full_path had a ".." in the root */

static int full_path(const char *in, char *out, u32 *drive, int wild)
{
    static char buf[PMAX * 2] LAZY(lfn);
    u32 d, o = 0;
    const char *p = in;
    above = 0;
    if (p[0] && p[1] == ':') {
        u8 c = upper_oem((u8)p[0]);
        if (c < 'A' || c > 'Z')
            return E_PNF;
        d = c - 'A';
        p += 2;
    } else
        d = kfs_lfn_curdrive();
    *drive = d;
    if ((p[0] == '\\' || p[0] == '/') && (p[1] == '\\' || p[1] == '/'))
        return E_PNF;                   /* \\server\share: no network here */
    if (p[0] != '\\' && p[0] != '/') {
        u32 cds = kfs_lfn_cds(d);
        char cwd[68];
        if (cds && get_str(cds, cwd, sizeof cwd) && cwd[1] == ':' && cwd[2] == '\\') {
            u32 n = strlen(cwd + 2);
            memcpy(buf, cwd + 2, n);
            o = n;
        }
        buf[o++] = '\\';
    }
    u32 n = strlen(p);
    if (o + n + 1 > sizeof buf)
        return E_PNF;
    memcpy(buf + o, p, n + 1);
    /* the parts */
    out[0] = (char)('A' + d);
    out[1] = ':';
    u32 len = 2;
    char *s = buf;
    while (*s) {
        while (*s == '\\' || *s == '/')
            s++;
        char *e = s;
        while (*e && *e != '\\' && *e != '/')
            e++;
        int last = !*e;
        u32 cn = (u32)(e - s);
        u32 dots = 0;
        while (dots < cn && s[dots] == '.')
            dots++;
        if (!cn) {
        } else if (dots == cn && cn <= 2) {
            if (cn == 2) {              /* "..": up one, if not in the root */
                above |= len == 2;
                while (len > 2 && out[len - 1] != '\\')
                    len--;
                if (len > 2)
                    len--;
            }
        } else {
            u32 mask = 0;
            for (u32 i = 0; wild && last && i < cn; i++)
                mask |= s[i] == '*' || s[i] == '?';
            while (cn && (s[cn - 1] == ' ' || (s[cn - 1] == '.' && !(mask && s[cn - 2] != '.'))))
                cn--;
            if (!cn || cn > 255)
                return last ? E_FNF : E_PNF;
            for (u32 i = 0; i < cn; i++)
                if (bad_long((u8)s[i], wild && last))
                    return last ? E_FNF : E_PNF;
            if (len + 1 + cn + 1 > PMAX - 2)
                return E_PNF;
            out[len++] = '\\';
            memcpy(out + len, s, cn);
            len += cn;
        }
        s = e;
    }
    out[len] = 0;
    return 0;
}

/* which kind of drive: 1 the kernel's FAT, 2 an FSD's, 0 DOS's */
static int kind_of(u32 d)
{
    if (d >= 26)
        return 0;
    if (kfs_vol(d))
        return 1;
    return ifs_drive(d) ? 2 : 0;
}

/* one directory entry, from either kind */
struct ent {
    u8 n83[11];
    char sname[13];                     /* "NAME.EXT" */
    char lname[260];                    /* the long name (OEM), "" if it has none */
    u16 lu[255];                        /* the long name, UCS-2 */
    u32 lun;
    u8 lossy;
    u32 attr, size;
    u16 date, time, cdate, ctime, adate;
    u8 cms;
};

static void ent_fat(struct vol *v, const struct dirent *e, const struct dpos *pos, struct ent *x)
{
    memcpy(x->n83, e->name, 11);
    name83(e->name, x->sname);
    x->lname[0] = 0;
    x->lun = 0;
    x->lossy = 0;
    struct lname ln;
    if (pos->lfn != pos->idx && !fat_long_name(v, pos, e, &ln)) {
        int lossy = 0;
        memcpy(x->lu, ln.c, ln.n * 2u);
        x->lun = ln.n;
        to_oem(ln.c, ln.n, x->lname, sizeof x->lname, &lossy);
        x->lossy = (u8)lossy;
    }
    x->attr = e->attr;
    x->size = e->size;
    x->date = e->date;
    x->time = e->time;
    x->cdate = e->cdate;
    x->ctime = e->ctime;
    x->adate = e->adate;
    x->cms = e->ctime_ms;
}

static void ent_ifs(const struct ifs_found *f, struct ent *x)
{
    memcpy(x->n83, f->name83, 11);
    name83(f->name83, x->sname);
    scpy(x->lname, f->lname, sizeof x->lname);
    x->lun = to_u(x->lname, strlen(x->lname), x->lu);
    x->lossy = 0;                       /* the FSD made the name in the code page */
    x->attr = f->attr;
    x->size = f->size;
    x->date = (u16)(f->datetime >> 16);
    x->time = (u16)f->datetime;
    x->cdate = (u16)(f->cdatetime >> 16);
    x->ctime = (u16)f->cdatetime;
    x->adate = (u16)f->adate;
    x->cms = (u8)f->cms;
}

/* does the entry have this name (long or 8.3, any case)? */
static int ent_is(const struct ent *x, const u16 *u, u32 n)
{
    if (x->lun && ueq(x->lu, x->lun, u, n))
        return 1;
    u16 s[13];
    u32 sn = to_u(x->sname, strlen(x->sname), s);
    return ueq(s, sn, u, n);
}

static const char *ent_long(const struct ent *x) { return x->lname[0] ? x->lname : x->sname; }

/* a name in directory dir of a FAT volume */
static int fat_find(struct vol *v, u32 dir, const char *name, struct ent *x, struct dpos *pos)
{
    u16 u[255];
    u32 n = to_u(name, strlen(name), u), idx = 0;
    struct dirent e;
    for (;;) {
        int k = fat_dir_next(v, dir, &idx, fat_any, A_HID | A_SYS | A_DIR, &e, pos);
        if (k)
            return k == E_NOMORE ? E_FNF : k;
        if (e.name[0] == '.')
            continue;
        ent_fat(v, &e, pos, x);
        if (ent_is(x, u, n))
            return 0;
    }
}

/* a full long path on an FSD's drive */
static int ifs_one(const char *full, struct ent *x)
{
    u32 h = 0;
    struct ifs_found f;
    int k = ifs_find_first(full, 0x37, &h, &f);
    if (h)
        ifs_close(h);
    if (k)
        return k == E_NOMORE ? E_FNF : k;
    ent_ifs(&f, x);
    return 0;
}

/* a path, part by part */
struct walk {
    u32 drive;
    int kind;
    struct vol *v;
    u32 dir;                            /* FAT: the cluster of the last part's directory */
    char sp[PMAX];                      /* the directory, 8.3 names ("X:\A~1") */
    char lp[PMAX];                      /* the directory, long names */
    char last[256];                     /* the last part as written, "" for the root */
    int found;                          /* the last part is there: x, pos */
    struct ent x;
    struct dpos pos;
};

/* 0, or E_PNF when a directory on the way is not there. look: look the
 * last part up (else it is only split off). */
static int walk(const char *full, struct walk *w, int look)
{
    w->drive = (u32)(full[0] - 'A');
    w->kind = kind_of(w->drive);
    w->v = w->kind == 1 ? kfs_vol(w->drive) : NULL;
    if (w->v && w->v->none)
        return kfs_none_err(w->v);
    w->dir = 0;
    if (w->kind == 1 && subst_is(w->drive) && kfs_lfn_dir(full, &w->dir))
        return E_PNF;                   /* a SUBST drive's root: its directory, if that is still there */
    w->found = 0;
    w->sp[0] = w->lp[0] = full[0];
    w->sp[1] = w->lp[1] = ':';
    w->sp[2] = w->lp[2] = 0;
    w->last[0] = 0;
    const char *s = full + 2;
    if (!*s) {                          /* the root */
        w->found = 1;
        memset(&w->x, 0, sizeof w->x);
        w->x.attr = A_DIR;
        return 0;
    }
    while (*s == '\\') {
        s++;
        const char *e = s;
        while (*e && *e != '\\')
            e++;
        u32 n = (u32)(e - s);
        memcpy(w->last, s, n);
        w->last[n] = 0;
        int last = !*e;
        if (last && !look)
            return 0;
        int k;
        if (w->kind == 1)
            k = fat_find(w->v, w->dir, w->last, &w->x, &w->pos);
        else {
            char p[PMAX];
            k = join(p, sizeof p, w->lp, w->last) ? ifs_one(p, &w->x) : E_PNF;
        }
        if (last) {
            if (k && k != E_FNF && k != E_PNF)
                return k;
            w->found = !k;
            return k == E_PNF ? E_PNF : 0;
        }
        if (k || !(w->x.attr & A_DIR))
            return E_PNF;
        if (!join(w->sp, sizeof w->sp, w->sp, w->x.sname) ||
            !join(w->lp, sizeof w->lp, w->lp, ent_long(&w->x)))
            return E_PNF;
        if (w->kind == 1) {
            struct dirent e;
            if (fat_get_dirent(w->v, &w->pos, &e))
                return E_PNF;
            w->dir = dent_clus(&e, w->v);
        }
        s = e;
    }
    return 0;
}

/* the full path of the last part, called name, in directory dir ("X:\\"
 * for the root): 8.3 names, long names, or as the drive's own code takes
 * a path of a file that is there */
static int part_of(const struct walk *w, char *out, const char *dir, const char *name)
{
    return join(out, PMAX, dir, w->last[0] ? name : "");
}

static int short_of(const struct walk *w, char *out) { return part_of(w, out, w->sp, w->x.sname); }
static int long_of(const struct walk *w, char *out)
{
    return part_of(w, out, w->lp, w->found ? ent_long(&w->x) : w->last);
}

static int path_of(const struct walk *w, char *out) { return w->kind == 1 ? short_of(w, out) : long_of(w, out); }

/* the 8.3 path of a new last part; *ln its long name if it needs one
 * (then the 8.3 name is only a basis), else NULL. 0 or E_PNF */
static int new_path(const struct walk *w, char *out, const struct lname **ln)
{
    static struct lname l LAZY(lfn);
    u8 fcb[11];
    char nm[13];
    *ln = NULL;
    if (!fcb_of(w->last, fcb)) {
        l.n = (u16)to_u(w->last, strlen(w->last), l.c);
        *ln = &l;
    }
    name83(fcb, nm);
    return join(out, PMAX, w->sp, nm) ? 0 : E_PNF;
}

/* a file with a long name is made on a FAT drive, p (as new_path gave it)
 * becomes its 8.3 path: 0 or an error */
static int make_long(const struct walk *w, char *p, const struct lname *ln, u8 attr)
{
    u8 fcb[11];
    char nm[13];
    int k = kfs_lfn_create(p, attr, ln, fcb);
    if (k)
        return k;
    name83(fcb, nm);
    return join(p, PMAX, w->sp, nm) ? 0 : E_PNF;
}

/* ------------------------------------------------------ the results */

static int ok(struct regs *r)
{
    r->eflags &= ~EFL_CF;
    return 1;
}

static int fail(struct regs *r, u32 e)
{
    if (e == E_FULL || e == E_DIRFULL || e == 0x70)
        e = E_ACC;                  /* no room: as DOS's own calls say it (kfsdos.c, ret_cf) */
    r->eflags |= EFL_CF;
    SET16(r->eax, e);
    return 1;
}

static int done(struct regs *r, int k) { return k ? fail(r, (u32)k) : ok(r); }

static u64 ft_of(u16 date, u16 time, u32 cms)
{
    if (!date)
        return 0;
    return ifs_dos_to_ft((u32)date << 16 | time) + (u64)cms * 100000u;
}

static void put64(u32 lin, u64 v)
{
    poke32(V(lin), (u32)v);
    poke32(V(lin + 4), (u32)(v >> 32));
}

/* -------------------------------------------- calls through DOS */

/* The frame on the program's stack while DOS runs the 8.3 call */
#define FR_MAGIC 0x4C46
#define FR_IP 2
#define FR_CS 4
#define FR_FL 6
#define FR_DS 8
#define FR_SI 10
#define FR_DX 12
#define FR_SP 14
#define FR_POST 16
#define FR_PATH 18
#define POST_CREATED_FAT 1              /* the file was made here: CX = 2, deleted if DOS fails */
#define POST_CREATED_IFS 2

/* DOS's AH=ah with the 8.3 path in DS:SI (si) or DS:DX; dx: the DX DOS
 * gets */
static int via_dos(struct regs *r, u8 ah, int si, const char *path, u16 dx, u16 post)
{
    if (!stub_seg)
        return fail(r, E_NOTSUP);
    u32 n = strlen(path) + 1, size = (FR_PATH + n + 1) & ~1u;
    u16 sp = (u16)r->esp, nsp = (u16)(sp - size);
    if (sp < size + 64)
        return fail(r, 8);              /* no stack to spare (our choice: out of memory) */
    u32 b = LIN(r->ss, nsp);
    poke16(V(b), FR_MAGIC);
    poke16(V(b + FR_IP), (u16)r->eip);
    poke16(V(b + FR_CS), (u16)r->cs);
    poke16(V(b + FR_FL), (u16)r->eflags);
    poke16(V(b + FR_DS), (u16)r->v86_ds);
    poke16(V(b + FR_SI), (u16)r->esi);
    poke16(V(b + FR_DX), (u16)r->edx);
    poke16(V(b + FR_SP), sp);
    poke16(V(b + FR_POST), post);
    put_str(b + FR_PATH, path, n);
    SET16(r->esp, nsp);
    r->v86_ds = r->ss;
    if (si)
        SET16(r->esi, nsp + FR_PATH);
    else
        SET16(r->edx, nsp + FR_PATH);
    if (ah == 0x6C)
        SET16(r->edx, dx);
    SET16(r->eax, (u32)ah << 8);
    r->cs = stub_seg;
    r->eip = stub_off;
    return 1;
}

/* DOS returned to the stub: the program's registers and stack back */
static void lfn_back(struct regs *r)
{
    u16 sp = (u16)r->esp;
    u32 b = LIN(r->ss, sp);
    if (peek16(V(b)) != FR_MAGIC)
        panic("lfn: the frame of a DOS call is gone");
    u16 post = peek16(V(b + FR_POST));
    int cf = r->eflags & EFL_CF;
    if (post) {
        char path[PMAX];
        get_str(b + FR_PATH, path, sizeof path);
        if (!cf)
            SET16(r->ecx, 2);
        else if (post == POST_CREATED_FAT)
            kfs_lfn_delete(path);
        else
            ifs_delete(path, 0);
    }
    r->eip = peek16(V(b + FR_IP));
    r->cs = peek16(V(b + FR_CS));
    u16 f = (u16)((peek16(V(b + FR_FL)) & ~EFL_CF) | cf);
    r->eflags = (r->eflags & 0xFFFF0000u) | (f & 0x0FD5u) | EFL_IOPL3 | 2;
    r->v86_ds = peek16(V(b + FR_DS));
    SET16(r->esi, peek16(V(b + FR_SI)));
    SET16(r->edx, peek16(V(b + FR_DX)));
    SET16(r->esp, peek16(V(b + FR_SP)));
}

/* ------------------------------------------------------- searches */

#define NFIND 32
#define FIND_H0 0x4C40                  /* our choice: apart from small numbers */
static struct find {
    u8 used, kind, label, gen;          /* gen: of the volume (kfs.h) */
    u8 drive, sattr, mattr;
    struct vm *vm;
    u16 psp;
    u32 seq;
    u32 dir, idx;                       /* FAT */
    u32 ih;                             /* FSD: its search, 0 when done */
    int pending;                        /* FSD: f holds the next entry */
    struct ifs_found f;
    u16 pat[256];
    u32 patn;
} *finds[NFIND];                        /* made when first needed, then kept */
static u32 find_seq;

static void find_free(struct find *s)
{
    if (s->ih)
        ifs_close(s->ih);
    s->ih = 0;
    s->used = 0;
}

static struct find *find_new(void)
{
    struct find *o = NULL;
    for (u32 i = 0; i < NFIND; i++) {
        if (!finds[i] && !(finds[i] = heap_alloc(sizeof **finds, 1)))
            break;
        if (!finds[i]->used)
            return finds[i];
        if (!o || finds[i]->seq < o->seq)
            o = finds[i];
    }
    if (!o)
        return NULL;
    find_free(o);                       /* all taken: the oldest gives way */
    return o;
}

static struct find *find_get(u32 h)
{
    if (h < FIND_H0 || h >= FIND_H0 + NFIND || !finds[h - FIND_H0] || !finds[h - FIND_H0]->used)
        return NULL;
    return finds[h - FIND_H0];
}

/* a program ended: its searches go */
void lfn_exit(u16 psp)
{
    for (u32 i = 0; i < NFIND; i++)
        if (finds[i] && finds[i]->used && finds[i]->vm == vm_cur && finds[i]->psp == psp)
            find_free(finds[i]);
}

void lfn_vm_gone(struct vm *v)
{
    for (u32 i = 0; i < NFIND; i++)
        if (finds[i] && finds[i]->used && finds[i]->vm == v)
            find_free(finds[i]);
}

static int name_match(const struct find *s, const struct ent *x)
{
    u16 n[256];
    if (x->lun) {
        memcpy(n, x->lu, x->lun * 2u);
        n[x->lun] = 0;
        if (ifs_meta_match(s->pat, n, 2 /* UFLG_NT */))
            return 1;
    }
    u32 sn = to_u(x->sname, strlen(x->sname), n);
    n[sn] = 0;
    return ifs_meta_match(s->pat, n, 2) != 0;
}

static int attr_match(const struct find *s, u32 a)
{
    if (s->label)
        return (a & A_VOL) != 0;
    if (a & A_VOL)
        return 0;
    return !(a & (A_HID | A_SYS | A_DIR) & ~s->sattr) && (a & s->mattr) == s->mattr;
}

/* the next entry of a search, 0 or E_NOMORE */
static int find_step(struct find *s, struct ent *x)
{
    if (s->kind == 1) {
        struct vol *v = kfs_vol(s->drive);
        struct dirent e;
        struct dpos pos;
        if (!v || v->none || v->gen != s->gen)
            return E_NOMORE;            /* another disk in the drive */
        for (;;) {
            if (fat_dir_next(v, s->dir, &s->idx, fat_any, s->label ? A_VOL : A_HID | A_SYS | A_DIR, &e, &pos))
                return E_NOMORE;
            if (s->label) {
                memset(x, 0, sizeof *x);
                memcpy(x->n83, e.name, 11);
                u32 k = 11;
                while (k && e.name[k - 1] == ' ')
                    k--;
                memcpy(x->sname, e.name, k);
                x->sname[k] = 0;
                x->attr = A_VOL;
                x->date = e.date;
                x->time = e.time;
                return 0;
            }
            ent_fat(v, &e, &pos, x);
            if (e.name[0] == '.') {     /* "." and "..": as they are */
                x->lname[0] = 0;
                x->lun = 0;
                u32 k = e.name[1] == '.' ? 2 : 1;
                memcpy(x->sname, e.name, k);
                x->sname[k] = 0;
            }
            if (attr_match(s, x->attr) && name_match(s, x))
                return 0;
        }
    }
    for (;;) {
        if (!s->pending) {
            if (!s->ih || ifs_find_next(s->ih, &s->f)) {
                if (s->ih)
                    ifs_close(s->ih);
                s->ih = 0;
                return E_NOMORE;
            }
        }
        s->pending = 0;
        ent_ifs(&s->f, x);
        if (attr_match(s, x->attr) && name_match(s, x))
            return 0;
    }
}

/* the find data record at lin; the conversion flags */
static u32 find_fill(u32 lin, const struct ent *x, u32 fmt)
{
    for (u32 i = 0; i < 0x13E; i += 2)
        poke16(V(lin + i), 0);
    poke32(V(lin), x->attr);
    if (fmt == 1) {
        poke32(V(lin + 0x04), (u32)x->cdate << 16 | x->ctime);
        poke32(V(lin + 0x0C), (u32)x->adate << 16);
        poke32(V(lin + 0x14), (u32)x->date << 16 | x->time);
    } else {
        put64(lin + 0x04, ft_of(x->cdate, x->ctime, x->cms));
        put64(lin + 0x0C, ft_of(x->adate, 0, 0));
        put64(lin + 0x14, ft_of(x->date, x->time, 0));
    }
    poke32(V(lin + 0x20), x->size);
    put_str(lin + 0x2C, ent_long(x), 260);
    if (x->lname[0])
        put_str(lin + 0x130, x->sname, 14);
    return x->lossy ? 1 : 0;
}

/* ------------------------------------------------------ the functions */

/* a search in the directory of w for its last part begins: 0 or an error,
 * and s is not used */
static int find_begin(struct find *s, const struct walk *w, u32 sattr, u32 mattr)
{
    memset(s, 0, sizeof *s);
    s->kind = (u8)w->kind;
    s->drive = (u8)w->drive;
    s->sattr = (u8)sattr;
    s->mattr = (u8)mattr;
    s->label = s->sattr == A_VOL && s->mattr == A_VOL;
    s->dir = w->dir;
    s->gen = w->v ? w->v->gen : 0;
    s->patn = to_u(w->last, strlen(w->last), s->pat);
    s->pat[s->patn] = 0;
    if (w->kind == 2) {
        char p[PMAX];
        if (!join(p, sizeof p, w->lp, "*"))
            return E_PNF;
        int k = ifs_find_first(p, s->label ? A_VOL : 0x37, &s->ih, &s->f);
        if (k) {
            s->ih = 0;
            return k == E_PNF ? E_PNF : E_FNF;
        }
        s->pending = 1;
    }
    s->used = 1;
    return 0;
}

/* 714Eh */
static int find_first(struct regs *r, const char *full)
{
    static struct walk w LAZY(lfn);
    int k = walk(full, &w, 0);
    if (k)
        return fail(r, k);
    if (!w.last[0])
        return fail(r, E_PNF);
    if ((r->ecx & 0xFFFF) == A_VOL * 0x101 && subst_dir((u32)(full[0] - 'A')))
        return fail(r, E_NOMORE);
    struct find *s = find_new();
    if (!s)
        return fail(r, E_MEM);
    if ((k = find_begin(s, &w, r->ecx & 0xFF, r->ecx >> 8 & 0xFF)) != 0)
        return fail(r, k);
    s->vm = vm_cur;
    s->psp = vm_psp();
    s->seq = ++find_seq;
    static struct ent x LAZY(lfn);
    if (find_step(s, &x)) {
        find_free(s);
        return fail(r, E_FNF);
    }
    u32 fl = find_fill(LIN(r->v86_es, r->edi), &x, r->esi & 0xFFFF), n = 0;
    while (finds[n] != s)
        n++;
    SET16(r->eax, FIND_H0 + n);
    SET16(r->ecx, fl);
    return ok(r);
}

/* 7141h */
static int del(struct regs *r, const char *full)
{
    static struct walk w LAZY(lfn);
    int wild = (r->esi & 0xFFFF) == 1;
    int k = walk(full, &w, !wild);
    if (k)
        return fail(r, k);
    if (!w.last[0])
        return fail(r, E_ACC);
    char p[PMAX];
    if (!wild) {
        if (!w.found)
            return fail(r, E_FNF);
        if (w.x.attr & (A_DIR | A_VOL))
            return fail(r, E_ACC);
        if (!path_of(&w, p))
            return fail(r, E_PNF);
        k = w.kind == 1 ? kfs_lfn_delete(p) : ifs_delete(p, 1);
        return done(r, k);
    }
    static struct find s LAZY(lfn);
    if ((k = find_begin(&s, &w, r->ecx & (A_HID | A_SYS), r->ecx >> 8 & 0xFF & ~A_DIR)) != 0)
        return fail(r, k);
    u32 n = 0, denied = 0;
    static struct ent x LAZY(lfn);
    while (!find_step(&s, &x)) {
        if (x.attr & (A_DIR | A_VOL))
            continue;
        if (w.kind == 1)
            k = join(p, sizeof p, w.sp, x.sname) ? kfs_lfn_delete(p) : E_PNF;
        else
            k = join(p, sizeof p, w.lp, ent_long(&x)) ? ifs_delete(p, 1) : E_PNF;
        if (k)
            denied = k;
        else
            n++;
    }
    if (s.ih)
        ifs_close(s.ih);
    if (n)
        return ok(r);
    return fail(r, denied ? E_ACC : E_FNF);
}

/* 7139h, 713Ah */
static int dir_op(struct regs *r, const char *full, int make)
{
    static struct walk w LAZY(lfn);
    int k = walk(full, &w, 1);
    if (k)
        return fail(r, k);
    if (!w.last[0])
        return fail(r, E_ACC);
    char p[PMAX];
    if (!make) {
        if (!w.found || !(w.x.attr & A_DIR))
            return fail(r, E_PNF);
        if (!path_of(&w, p))
            return fail(r, E_PNF);
        k = w.kind == 1 ? kfs_lfn_mkdir(p, 0, NULL) : ifs_dir(p, 1, 1);
        return done(r, k);
    }
    if (w.found)
        return fail(r, E_ACC);
    if (w.kind == 2)
        k = long_of(&w, p) ? ifs_dir(p, 0, 1) : E_PNF;
    else {
        const struct lname *ln;
        if (!(k = new_path(&w, p, &ln)))
            k = kfs_lfn_mkdir(p, 1, ln);
    }
    return done(r, k);
}

/* 7143h */
static int attr_op(struct regs *r, const char *full)
{
    static struct walk w LAZY(lfn);
    int k = walk(full, &w, 1);
    if (k)
        return fail(r, k);
    if (!w.found)
        return fail(r, E_FNF);
    u32 bl = r->ebx & 0xFF;
    char p[PMAX];
    if (!path_of(&w, p))
        return fail(r, E_PNF);
    if (!w.last[0] && bl != 0 && bl != 4 && bl != 6 && bl != 8)
        return fail(r, E_ACC);
    const struct ent *x = &w.x;
    switch (bl) {
    case 0:
        SET16(r->ecx, x->attr);
        return ok(r);
    case 1:
        if ((r->ecx & 0xFFFF) & ~(u32)(A_RO | A_HID | A_SYS | A_ARC))
            return fail(r, E_ACC);
        k = w.kind == 1 ? kfs_lfn_setattr(p, (u8)r->ecx) : ifs_setattr(p, r->ecx & 0xFF);
        return done(r, k);
    case 2:
        SET16(r->eax, x->size);
        SET16(r->edx, x->size >> 16);
        return ok(r);
    case 3: case 5: case 7:
        if (w.kind != 1)
            return fail(r, E_ACC);
        k = kfs_lfn_settime(p, bl, (u16)r->edi, (u16)r->ecx, bl == 7 ? (r->esi & 0xFFFF) : 0);
        return done(r, k);
    case 4:
        SET16(r->ecx, x->time);
        SET16(r->edi, x->date);
        return ok(r);
    case 6:
        SET16(r->edi, x->adate);
        SET16(r->ecx, 0);
        return ok(r);
    case 8:
        SET16(r->ecx, x->ctime);
        SET16(r->edi, x->cdate);
        SET16(r->esi, x->cms);
        return ok(r);
    }
    return fail(r, E_BADFN);
}

/* 7156h */
static int ren(struct regs *r, const char *from)
{
    char b[PMAX], to[PMAX];
    u32 d2;
    if (!get_str(LIN(r->v86_es, r->edi), b, sizeof b))
        return fail(r, E_PNF);
    int k = full_path(b, to, &d2, 0);
    if (k)
        return fail(r, k == E_FNF ? E_ACC : k);
    static struct walk a LAZY(lfn), w LAZY(lfn);
    if ((k = walk(from, &a, 1)) != 0)
        return fail(r, k);
    if (!a.found)
        return fail(r, E_FNF);
    if (subst_drive(d2) != subst_drive(a.drive))
        return fail(r, E_NOTSAME);
    if ((k = walk(to, &w, 1)) != 0)
        return fail(r, k);
    if (!a.last[0] || !w.last[0])
        return fail(r, E_ACC);
    char pa[PMAX], pb[PMAX];
    if (a.kind == 2) {
        if (!long_of(&a, pa) || !join(pb, sizeof pb, w.lp, w.last))
            return fail(r, E_PNF);
        k = ifs_rename(pa, pb, 1);
        return done(r, k);
    }
    int same = w.found && w.dir == a.dir && w.pos.idx == a.pos.idx;
    if (w.found && !same)
        return fail(r, E_ACC);
    if (same && is_83(w.last))
        return ok(r);                   /* only the case changes: 8.3 names are upper case */
    const struct lname *ln;
    if (!short_of(&a, pa) || new_path(&w, pb, &ln))
        return fail(r, E_PNF);
    return done(r, kfs_lfn_rename(pa, pb, ln));
}

/* 716Ch, 71A9h */
static int open_op(struct regs *r, const char *full)
{
    static struct walk w LAZY(lfn);
    int k = walk(full, &w, 1);
    if (k)
        return fail(r, k);
    if (!w.last[0])
        return fail(r, E_ACC);
    u32 act = r->edx & 0xFF;
    char p[PMAX];
    if (w.found) {
        if (w.x.attr & (A_DIR | A_VOL))
            return fail(r, E_ACC);
        if (!(act & 0x0F))
            return fail(r, E_EXISTS);
        if (!short_of(&w, p))
            return fail(r, E_PNF);
        SET16(r->ebx, r->ebx & 0x60FF);
        return via_dos(r, 0x6C, 1, p, (u16)act, 0);
    }
    if ((act & 0xF0) != 0x10)
        return fail(r, E_FNF);
    SET16(r->ebx, r->ebx & 0x60FF);
    const struct lname *ln;
    int bad = new_path(&w, p, &ln);
    if (!ln)                            /* DOS makes it */
        return bad ? fail(r, E_PNF) : via_dos(r, 0x6C, 1, p, (u16)act, 0);
    u8 attr = (u8)(r->ecx & (A_RO | A_HID | A_SYS | A_ARC));
    if (w.kind == 1) {
        if (bad || (k = make_long(&w, p, ln, attr)) != 0)
            return fail(r, bad ? bad : k);
        return via_dos(r, 0x6C, 1, p, 0x01, POST_CREATED_FAT);
    }
    /* an FSD's drive: made with its long name, then opened by its alias */
    u32 h, taken;
    if (!long_of(&w, p))
        return fail(r, E_PNF);
    if ((k = ifs_open(p, 2, 0x10, attr, IFS_DOSLFN, &h, &taken)) != 0)
        return fail(r, k);
    ifs_close(h);
    static struct ent x LAZY(lfn);
    if (ifs_one(p, &x) || !join(p, sizeof p, w.sp, x.sname))
        return fail(r, E_ACC);
    return via_dos(r, 0x6C, 1, p, 0x01, POST_CREATED_IFS);
}

/* 7160h */
static int truename(struct regs *r, const char *full)
{
    u32 out = LIN(r->v86_es, r->edi), cl = r->ecx & 0xFF;
    char on[SUBST_PATH];
    if (!(r->ecx & 0x8000)) {           /* a SUBST drive's directory instead of its letter */
        full = subst_path(full, on, NULL);
        if (strlen(full) >= PMAX)
            return fail(r, E_PNF);
        if (!full[3])
            on[2] = 0;                  /* "C:\" from a drive that is a root: full is on */
    }
    if (cl == 0) {
        char p[PMAX];
        scpy(p, full, sizeof p);
        if (!p[2]) {
            p[2] = '\\';
            p[3] = 0;
        }
        put_str(out, p, 261);
        return ok(r);
    }
    if (cl != 1 && cl != 2)
        return fail(r, E_BADFN);
    static struct walk w LAZY(lfn);
    int k = walk(full, &w, 1);
    if (k)
        return fail(r, k);
    if (!w.found)
        return fail(r, E_FNF);
    char p[PMAX];
    if (cl == 1 ? !short_of(&w, p) : !long_of(&w, p))
        return fail(r, E_PNF);
    put_str(out, p, 261);
    return ok(r);
}

/* 7147h */
static int getcwd(struct regs *r, u32 d)
{
    u32 cds = kfs_lfn_cds(d);
    char cwd[68], p[PMAX];
    if (!cds || !get_str(cds, cwd, sizeof cwd) || cwd[1] != ':')
        return fail(r, 0x0F);
    cwd[0] = (char)('A' + d);
    u32 n = strlen(cwd);
    if (n > 3 && cwd[n - 1] == '\\')
        cwd[n - 1] = 0;
    if (!cwd[3])
        cwd[2] = 0;
    static struct walk w LAZY(lfn);
    if (walk(cwd, &w, 1) || !w.found || !long_of(&w, p))
        scpy(p, cwd, sizeof p);
    put_str(LIN(r->v86_ds, r->esi), p[2] && p[3] ? p + 3 : "", 256);
    return ok(r);
}

/* 71A0h */
static int volinfo(struct regs *r, u32 d, int kind)
{
    const char *fs = "FAT";
    struct vol *v = kind == 1 ? kfs_vol(d) : NULL;
    if (v && v->none)
        return fail(r, kfs_none_err(v));
    if (v)
        fs = v->type == 32 ? "FAT32" : "FAT";
    else if (ios_drive_cd(d))
        fs = "CDFS";
    else
        fs = kfs_fsd_type(d) == 32 ? "FAT32" : kfs_fsd_type(d) ? "FAT" : "IFS";    /* IFS: our choice */
    u32 size = r->ecx & 0xFFFF;
    if (size > strlen(fs))
        put_str(LIN(r->v86_es, r->edi), fs, size);
    u32 fl = 0x4006, len = 260u << 16 | 255;    /* the LFN functions, Unicode on the disk, case kept */
    int e = kind == 1 ? 0 : ifs_volinfo(d, &fl, &len);
    if (e)
        return fail(r, e);
    SET16(r->ebx, fl);
    SET16(r->ecx, len);
    SET16(r->edx, len >> 16);
    return ok(r);
}

/* 71A6h */
static int byhandle(struct regs *r)
{
    u32 sft = kfs_lfn_sft(r->ebx & 0xFFFF);
    if (!sft)
        return 0;
    struct dirent e;
    u32 serial = 0, index = 0, ih = 0;
    int kind = kfs_lfn_file(sft, &e, &serial, &index, &ih);
    if (!kind)
        return 0;
    u32 b = LIN(r->v86_ds, r->edx);
    for (u32 i = 0; i < 52; i += 4)
        poke32(V(b + i), 0);
    if (kind == 1) {
        poke32(V(b), e.attr);
        put64(b + 0x04, ft_of(e.cdate, e.ctime, e.ctime_ms));
        put64(b + 0x0C, ft_of(e.adate, 0, 0));
        put64(b + 0x14, ft_of(e.date, e.time, 0));
        poke32(V(b + 0x24), e.size);
    } else {
        struct ifs_stat st;
        if (ifs_stat(ih, &st))
            return fail(r, E_HANDLE);
        poke32(V(b), st.attr);
        put64(b + 0x04, ft_of((u16)(st.cdatetime >> 16), (u16)st.cdatetime, st.cms));
        put64(b + 0x0C, ft_of((u16)st.adate, 0, 0));
        put64(b + 0x14, ifs_dos_to_ft(st.datetime));
        poke32(V(b + 0x24), st.size);
        serial = st.serial;
        index = st.index;
    }
    poke32(V(b + 0x1C), serial);
    poke32(V(b + 0x28), 1);
    poke32(V(b + 0x30), index);
    return ok(r);
}

/* AH=57h: the times of an open file, on every drive that the kernel
 * serves, and those of a device. DOS answers for its own files (only the
 * last write: 5700h, 5701h). */
static int times(struct regs *r)
{
    u32 al = r->eax & 0xFF, h = r->ebx & 0xFFFF, sft = kfs_lfn_sft(h);
    if (al > 7 || al == 2 || al == 3)
        return fail(r, E_BADFN);
    u32 dt = r->edx << 16 | (r->ecx & 0xFFFF), ms = r->esi & 0xFFFF;
    int k = sft ? kfs_dos_times(sft, al, &dt, &ms) : -1;
    if (k == -1) {                  /* DOS's, or no file: 5706h and 5707h look only for a handle's number */
        if (al < 2)
            return 0;
        return fail(r, al >= 6 ? h < 0x200 ? E_BADFN : E_HANDLE : sft ? E_BADFN : E_HANDLE);
    }
    if (k == KFS_DEV_SET)
        SET16(r->eax, 0);
    else if (k)
        return fail(r, (u32)k);
    if (!(al & 1)) {
        SET16(r->ecx, dt);
        SET16(r->edx, dt >> 16);
        if (al == 6)
            SET16(r->esi, ms);
    }
    return ok(r);
}

/* 71A7h */
static int timeconv(struct regs *r)
{
    u32 bl = r->ebx & 0xFF;
    if (bl == 0) {
        u32 a = LIN(r->v86_ds, r->esi), lo = peek32(V(a)), hi = peek32(V(a + 4));
        u32 dt = ifs_ft_to_dos(lo, hi), rem;
        u64 t = (u64)hi << 32 | lo;
        div32(t, 20000000u, &rem);      /* within the two seconds of a DOS time */
        SET16(r->ecx, dt);
        SET16(r->edx, dt >> 16);
        r->ebx = (r->ebx & 0xFFFF00FFu) | (rem / 100000u) << 8;
        return ok(r);
    }
    if (bl == 1) {
        u32 cms = (r->ebx >> 8) & 0xFF;
        put64(LIN(r->v86_es, r->edi), ft_of((u16)r->edx, (u16)r->ecx, cms < 200 ? cms : 0));
        return ok(r);
    }
    return fail(r, E_BADFN);
}

/* 71A8h */
static int shortname(struct regs *r)
{
    char l[256];
    if (!get_str(LIN(r->v86_ds, r->esi), l, sizeof l))
        return fail(r, E_FNF);
    u8 fcb[11];
    fcb_of(l, fcb);
    u32 out = LIN(r->v86_es, r->edi);
    if (((r->edx >> 8) & 0xFF) == 0) {
        for (u32 i = 0; i < 11; i++)
            poke8(V(out + i), fcb[i]);
    } else {
        char nm[13];
        name83(fcb, nm);
        put_str(out, nm, 13);
    }
    return ok(r);
}

/* ------------------------------------------------------- SUBST drives */

/* Drive d for the directory path (OEM), as DefineDosDevice (w32) and
 * 71AAh take it: with its drive or from the root of the current one, and
 * there. 0, or a DOS error. */
int lfn_subst(u32 d, const char *path, int w32)
{
    static char full[PMAX] LAZY(lfn);
    static struct walk w LAZY(lfn);
    char real[PMAX];
    u32 on;
    int k;
    if (d >= 26 || subst_is(d) || (kfs_dos_letters() >> d & 1))
        return E_DRIVE;
    const char *rest = path[0] && path[1] == ':' ? path + 2 : path;
    u32 n = strlen(rest);
    if (!w32 && rest != path && !n)
        ;                               /* "C:": the directory it is in, for DOS programs only */
    else if ((rest[0] != '\\' && rest[0] != '/') || (n > 1 && (rest[n - 1] == '\\' || rest[n - 1] == '/')))
        return E_PNF;
    if ((k = full_path(path, full, &on, 0)) != 0)
        return E_PNF;
    if (subst_is(on))
        return E_PNF;                   /* no drive of a drive, as on Windows 98 */
    for (char *p = full; *p; p++)
        *p = (char)upper_oem((u8)*p);
    if (!kind_of(on)) {                 /* DOS's: KERNEL32 looked, a DOS program is taken at its word */
        u32 cds = kfs_lfn_cds(on);
        if (!cds || !(peek16(V(cds + 0x43)) & 0xC000))
            return E_PNF;
        return subst_make(d, full, full, 1);
    }
    if (walk(full, &w, 1) || !w.found)
        return E_PNF;
    if (!(w.x.attr & A_DIR))
        return E_ACC;
    if (!short_of(&w, real))
        return E_PNF;
    if (!real[3])
        real[2] = 0;
    return subst_make(d, full, real, 0);
}

/* 71AAh, BH: 0 make drive BL (1 = A:) of the directory at DS:DX, 1 remove
 * it, 2 the directory it is to DS:DX */
static int subst_op(struct regs *r)
{
    static char b[PMAX] LAZY(lfn);
    u32 bl = r->ebx & 0xFF, d = (bl ? bl - 1 : kfs_lfn_curdrive()), p = LIN(r->v86_ds, r->edx);
    const char *show;
    int k;
    switch (r->ebx >> 8 & 0xFF) {
    case 0:
        k = get_str(p, b, sizeof b) ? lfn_subst(d, b, 0) : E_PNF;
        return done(r, k);
    case 1:
        k = subst_remove(d);
        return done(r, k);
    case 2:
        if (!(show = subst_of(d, NULL)))
            return fail(r, E_DRIVE);
        put_str(p, show, PMAX);
        return ok(r);
    }
    return fail(r, E_BADFN);
}

/* INT 21h AH=56h between a SUBST drive and another letter of the same
 * disk: DOS refuses two letters, Windows 98 renames. 1 if done. */
static int rename_across(struct regs *r)
{
    static char from[PMAX] LAZY(lfn), full[PMAX] LAZY(lfn);
    char to[4];
    u32 d, e;
    if (!get_str(LIN(r->v86_ds, r->edx), from, sizeof from))
        return 0;
    for (u32 i = 0; i < 2; i++)
        to[i] = (char)peek8(V(LIN(r->v86_es, r->edi) + i));
    e = to[0] && to[1] == ':' ? (u32)(upper_oem((u8)to[0]) - 'A') : kfs_lfn_curdrive();
    int k = full_path(from, full, &d, 0);
    if (d == e || (!subst_is(d) && !subst_is(e)) || subst_drive(d) != subst_drive(e) || !kind_of(d))
        return 0;
    r->eip = (u16)(r->eip + 2);
    return k ? fail(r, k) : ren(r, full);
}

/* INT 21h AH=60h on a SUBST drive: the path in DOS's form, the directory
 * in front. 1 if done. */
int lfn_int21_subst(struct regs *r)
{
    if ((r->eax >> 8 & 0xFF) == 0x56)
        return rename_across(r);
    static char b[PMAX] LAZY(lfn), full[PMAX] LAZY(lfn);
    char on[SUBST_PATH];
    u32 d;
    if (!get_str(LIN(r->v86_ds, r->esi), b, sizeof b))
        return 0;
    int k = full_path(b, full, &d, 1);
    if (!subst_is(d) || subst_drive(d) == d)
        return 0;
    r->eip = (u16)(r->eip + 2);
    if (k || above)
        return fail(r, k ? k : E_PNF);
    const char *p = subst_path(full, on, NULL);
    for (char *q = on; *q; q++)
        *q = (char)upper_oem((u8)*q);
    put_str(LIN(r->v86_es, r->edi), p, 128);
    return ok(r);
}

/* One call. r: the program's registers, CS:IP where it goes on, the
 * flags as it had them. 1 if done here (r as the program gets it back,
 * or set to run DOS's 8.3 call), 0 for DOS. */
static int call(struct regs *r)
{
    u32 fn = r->eax & 0xFF;
    static char b[PMAX] LAZY(lfn), full[PMAX] LAZY(lfn);
    u32 d;
    int k;
    if ((r->eax & 0xFF00) == 0x5700)
        return times(r);
    switch (fn) {
    case 0x0D:
        ifs_flush();
        kfs_flush();
        return ok(r);
    case 0xA7:
        return timeconv(r);
    case 0xA8:
        return shortname(r);
    case 0x4F: case 0xA1: {
        struct find *s = find_get(r->ebx & 0xFFFF);
        if (!s)
            return 0;
        if (fn == 0xA1) {
            find_free(s);
            return ok(r);
        }
        static struct ent x LAZY(lfn);
        s->seq = ++find_seq;
        if (find_step(s, &x))
            return fail(r, E_NOMORE);
        SET16(r->ecx, find_fill(LIN(r->v86_es, r->edi), &x, r->esi & 0xFFFF));
        return ok(r);
    }
    case 0x47:
        d = r->edx & 0xFF;
        d = d ? d - 1 : kfs_lfn_curdrive();
        return kind_of(d) ? getcwd(r, d) : 0;
    case 0xA6:
        return byhandle(r);
    case 0xAA:
        return subst_op(r);
    case 0x39: case 0x3A: case 0x3B: case 0x41: case 0x43: case 0x4E: case 0x56: case 0xA0:
        if (!get_str(LIN(r->v86_ds, r->edx), b, sizeof b))
            return 0;
        break;
    case 0x60: case 0x6C: case 0xA9:
        if (!get_str(LIN(r->v86_ds, r->esi), b, sizeof b))
            return 0;
        break;
    default:
        return 0;
    }
    int wild = fn == 0x4E || (fn == 0x41 && (r->esi & 0xFFFF) == 1);
    k = full_path(b, full, &d, wild);
    if (d >= 26 || !kind_of(d))
        return 0;
    if (k)
        return fail(r, k == E_FNF && (fn == 0x39 || fn == 0x3A || fn == 0x3B) ? E_PNF : k);
    switch (fn) {
    case 0x39: return dir_op(r, full, 1);
    case 0x3A: return dir_op(r, full, 0);
    case 0x3B: {
        static struct walk w LAZY(lfn);
        char p[PMAX];
        if ((k = walk(full, &w, 1)) != 0)
            return fail(r, k);
        if (!w.found || !(w.x.attr & A_DIR) || !short_of(&w, p))
            return fail(r, E_PNF);
        return via_dos(r, 0x3B, 0, p, 0, 0);
    }
    case 0x41: return del(r, full);
    case 0x43: return attr_op(r, full);
    case 0x4E: return find_first(r, full);
    case 0x56: return ren(r, full);
    case 0x60: return truename(r, full);
    case 0x6C: case 0xA9: return open_op(r, full);
    case 0xA0: return volinfo(r, d, kind_of(d));
    }
    return 0;
}

static int lfn_trace = -1;

static int traced(struct regs *r, int done)
{
    if (lfn_trace < 0) {
        const char *t = vmm_getenv("W98RW_LFNLOG");
        lfn_trace = t && t[0] == '1';
    }
    if (lfn_trace)
        kprintf("lfn: %x -> %s ax=%x cx=%x cf=%u\n", r->eax & 0xFF, done ? "kernel" : "DOS",
                r->eax & 0xFFFF, r->ecx & 0xFFFF, r->eflags & EFL_CF);
    return done;
}

/* INT 21h AH=71h or 57h at the INT instruction of V86 code: 1 if done here */
int lfn_int21(struct regs *r)
{
    struct regs save = *r;
    r->eip = (u16)(r->eip + 2);
    if (call(r))
        return traced(r, 1);
    *r = save;
    return 0;
}

/* the same where the INT 21h handler would start: the return frame (IP,
 * CS, flags) is on the stack (dpmi.c, INT 31h AX=0300h) */
int lfn_int21_entry(struct regs *r)
{
    struct regs save = *r;
    v86_iret(r);
    if (call(r))
        return traced(r, 1);
    *r = save;
    return 0;
}

/* A file a DOS program names, read by the kernel (winexec.c: is it a
 * Windows program?). lfn_full: the full path, with the program's current
 * drive and folder for a relative name; 0, or a DOS error. lfn_kread: n
 * bytes at pos of a file by its full path, on a drive the kernel serves
 * (its FAT or an FSD's); the bytes read, -1 if the file cannot be read
 * here (DOS's drives: floppies). */
int lfn_full(const char *path, char *out, u32 size)
{
    static char full[PMAX] LAZY(lfn);
    u32 drive;
    int k = full_path(path, full, &drive, 0);
    if (k)
        return k;
    if (strlen(full) + 2 > size)
        return E_PNF;
    scpy(out, full, size);
    if (!out[2]) {                      /* "C:": the root */
        out[2] = '\\';
        out[3] = 0;
    }
    return 0;
}

int lfn_kread(const char *full, u32 pos, void *buf, u32 n)
{
    u32 taken = 0, done = 0;
    int e = 0, kind = full[0] && full[1] == ':' ? kind_of((u32)(upper_oem((u8)full[0]) - 'A')) : 0;
    if (kind == 1) {
        void *f = kfs_r0_open(full, 0, 0x01, 0, &taken, &e);
        if (!f)
            return -1;
        e = kfs_r0_rw(f, pos, buf, n, 0, &done);
        kfs_r0_close(f);
    } else if (kind == 2) {
        u32 h;
        if (ifs_open(full, 0, 0x01, 0, IFS_R0, &h, &taken))
            return -1;
        e = ifs_rw(h, pos, buf, n, 0, &done);
        ifs_close(h);
    } else
        return -1;
    return e ? -1 : (int)done;
}

/* The kernel's own files by a long name (swap.c's C:\pagefile.swap): the
 * 8.3 path of path on a drive of the kernel's FAT; with make, made (empty,
 * with attr) when it is not there. 0, or a DOS error. */
int lfn_kernel_short(const char *path, char *out, u32 size, u8 attr, int make)
{
    static char full[PMAX] LAZY(lfn);
    static struct walk w LAZY(lfn);
    u32 drive;
    int k;
    if ((k = full_path(path, full, &drive, 0)) != 0)
        return k;
    if ((k = walk(full, &w, 1)) != 0)
        return k;
    if (w.kind != 1 || !w.last[0])
        return E_ACC;
    char p[PMAX];
    if (!w.found) {
        const struct lname *ln;
        if (!make)
            return E_FNF;
        if ((k = new_path(&w, p, &ln)) != 0 || (ln && (k = make_long(&w, p, ln, attr)) != 0))
            return k;
        if (strlen(p) >= size)      /* without a long name kfs makes it */
            return E_PNF;
        scpy(out, p, size);
        return 0;
    }
    if (w.x.attr & A_DIR)
        return E_ACC;
    return short_of(&w, p) && strlen(p) < size ? (scpy(out, p, size), 0) : E_PNF;
}
