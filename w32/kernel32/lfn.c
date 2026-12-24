/* KERNEL32.DLL for win98rw: long file names on FAT disks, for reading.
 *
 * DOS knows only the 8.3 names. A disk written by Windows (or by mtools)
 * also has long names: VFAT keeps them in extra directory entries
 * (attribute 0Fh) in front of the 8.3 entry, 13 UCS-2 characters each,
 * numbered from the end (the last one has bit 40h), each with the
 * checksum of the 8.3 name it belongs to. This is the published FAT
 * format (Microsoft's FAT specification, "FAT Long Directory Entries").
 *
 * A path with a component that is not a valid 8.3 name is turned into
 * the path of 8.3 names DOS can open: every directory on the way is read
 * from the disk (INT 21h AX=7305h, absolute sector reads), and each
 * component is looked up by its long name or its 8.3 name. A path whose
 * components are all 8.3 names is not touched and costs nothing. A last
 * component that is not found (a file about to be created) or holds
 * wildcards is left as written: DOS then cuts it to 8.3, as before.
 *
 * Creating a file or directory under a long name, or renaming to one
 * (lfn_new): the kernel writes the long name entries and picks the 8.3
 * name from the basis made here (the specification's "Basis-Name
 * Generation") with a numeric tail (~1, ~2, ...) that is free in the
 * directory. Long names in FindFirstFile results: lfn_find_fill.
 *
 * Not done (our choice): GetFullPathName and GetShortPathName with long
 * names, creating long names on drives DOS serves (floppies).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"

#define SEC_AT 0x6000u          /* in the transfer buffer: one sector */
#define PKT_AT 0x5FF0u          /* the 7305h packet */
#define CWD_TMP 0x5E00u         /* DOS's current directory */

struct vol {
    u8 state;                   /* 0 not read, 1 ok, 2 not usable */
    u8 fat;                     /* 12, 16, 32 */
    u32 spc, fat_start, root_start, root_secs, data_start, root_clus, nclus;
};
static struct vol vols[26];

static int rd(int drive, u32 lba)
{
    u8 *p = xb + PKT_AT;
    *(u32 *)p = lba;
    *(u16 *)(p + 4) = 1;
    *(u16 *)(p + 6) = xb_off(xb + SEC_AT);
    *(u16 *)(p + 8) = boot.rmseg;
    struct rm r = { 0 };
    r.eax = 0x7305;
    r.ecx = 0xFFFF;
    r.edx = (u32)drive + 1;
    r.esi = 0;
    r.ebx = xb_off(p);
    if (!dos(&r))
        return 1;
    /* a drive the kernel serves is a redirected drive to DOS, which does
     * not read its sectors: INT 25h does, from the kernel's cache (kfslock.c) */
    if (!(kio_drives(0) >> drive & 1))
        return 0;
    struct rm a = { 0 };
    a.eax = (u32)drive;
    a.ecx = 0xFFFF;
    a.ebx = xb_off(p);
    a.ds = boot.rmseg;
    return !rm_int(0x25, &a) && !(a.flags & 1);
}

static struct vol *vol_get(int d)
{
    struct vol *v = &vols[d];
    if (v->state)
        return v->state == 1 ? v : NULL;
    v->state = 2;
    if (!rd(d, 0))
        return NULL;
    const u8 *b = xb + SEC_AT;
    u32 bps = *(u16 *)(b + 0x0B), rsv = *(u16 *)(b + 0x0E), nfats = b[0x10];
    u32 rootent = *(u16 *)(b + 0x11), tot = *(u16 *)(b + 0x13), fatsz = *(u16 *)(b + 0x16);
    v->spc = b[0x0D];
    if (!tot)
        tot = *(u32 *)(b + 0x20);
    if (!fatsz)
        fatsz = *(u32 *)(b + 0x24);
    if (bps != 512 || !v->spc || !nfats || !fatsz)
        return NULL;
    v->fat_start = rsv;
    v->root_start = rsv + nfats * fatsz;
    v->root_secs = (rootent * 32 + 511) / 512;
    v->data_start = v->root_start + v->root_secs;
    if (tot <= v->data_start)
        return NULL;
    v->nclus = (tot - v->data_start) / v->spc;
    v->fat = v->nclus < 4085 ? 12 : v->nclus < 65525 ? 16 : 32;
    v->root_clus = v->fat == 32 ? *(u32 *)(b + 0x2C) : 0;
    v->state = 1;
    return v;
}

static u8 fat_byte(int d, const struct vol *v, u32 off, int *ok)
{
    if (!rd(d, v->fat_start + off / 512)) {
        *ok = 0;
        return 0;
    }
    return xb[SEC_AT + off % 512];
}

/* the cluster after c, or 0 at the end of the chain */
static u32 next_clus(int d, const struct vol *v, u32 c)
{
    int ok = 1;
    u32 n;
    if (v->fat == 12) {
        u32 off = c + c / 2;
        n = fat_byte(d, v, off, &ok) | (u32)fat_byte(d, v, off + 1, &ok) << 8;
        n = (c & 1) ? n >> 4 : n & 0xFFF;
        if (n >= 0xFF8) n = 0;
    } else if (v->fat == 16) {
        if (!rd(d, v->fat_start + c * 2 / 512))
            return 0;
        n = *(u16 *)(xb + SEC_AT + c * 2 % 512);
        if (n >= 0xFFF8) n = 0;
    } else {
        if (!rd(d, v->fat_start + c * 4 / 512))
            return 0;
        n = *(u32 *)(xb + SEC_AT + c * 4 % 512) & 0x0FFFFFFF;
        if (n >= 0x0FFFFFF8) n = 0;
    }
    return ok && n >= 2 && n < v->nclus + 2 ? n : 0;
}

static u16 fold(u16 c)
{
    if ((c >= 'a' && c <= 'z') || (c >= 0x430 && c <= 0x44F) || (c >= 0xE0 && c <= 0xFE && c != 0xF7))
        return (u16)(c - 0x20);
    if (c >= 0x450 && c <= 0x45F)
        return (u16)(c - 0x50);
    return c;
}

struct look {
    u16 want[256];              /* the component, UCS-2 */
    u32 wlen;
    char want83[13];            /* the component in OEM, for 8.3 names */
    u16 lfn[260];
    u8 lfn_sum, lfn_ok;
    char found[13];             /* result: the 8.3 name (OEM) */
    u32 clus;
    u8 attr;
};

static u8 sum83(const u8 *n)
{
    u8 s = 0;
    for (int i = 0; i < 11; i++)
        s = (u8)(((s & 1) << 7) + (s >> 1) + n[i]);
    return s;
}

static void name83(const u8 *e, char *out)
{
    int k = 0;
    for (int i = 0; i < 8 && e[i] != ' '; i++)
        out[k++] = (char)(i == 0 && e[0] == 0x05 ? 0xE5 : e[i]);
    if (e[8] != ' ') {
        out[k++] = '.';
        for (int i = 8; i < 11 && e[i] != ' '; i++)
            out[k++] = (char)e[i];
    }
    out[k] = 0;
}

/* one 32-byte entry; 1 found, -1 end of directory, 0 go on */
static int entry(struct look *l, const u8 *e)
{
    if (!e[0])
        return -1;
    if (e[0] == 0xE5) {
        l->lfn_ok = 0;
        return 0;
    }
    if (e[11] == 0x0F) {
        u32 ord = e[0] & 0x1F;
        if (e[0] & 0x40) {
            for (u32 i = 0; i < 260; i++)
                l->lfn[i] = 0;
            l->lfn_sum = e[13];
            l->lfn_ok = 1;
        }
        if (!ord || ord > 20 || e[13] != l->lfn_sum) {
            l->lfn_ok = 0;
            return 0;
        }
        static const u8 at[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
        for (u32 i = 0; i < 13; i++)
            l->lfn[(ord - 1) * 13 + i] = *(const u16 *)(e + at[i]);
        return 0;
    }
    int lfn = l->lfn_ok && l->lfn_sum == sum83(e);
    l->lfn_ok = 0;
    if (e[11] & 0x08)                   /* the volume label */
        return 0;
    char n[13];
    name83(e, n);
    int match = 0;
    if (lfn) {
        u32 i = 0;
        while (i < l->wlen && l->lfn[i] && l->lfn[i] != 0xFFFF && fold(l->lfn[i]) == fold(l->want[i]))
            i++;
        match = i == l->wlen && (i == 259 || !l->lfn[i] || l->lfn[i] == 0xFFFF);
    }
    if (!match && l->want83[0])
        match = !stricmp_(n, l->want83);
    if (!match)
        return 0;
    strcpy_(l->found, n);
    l->clus = *(u16 *)(e + 26) | (u32)*(u16 *)(e + 20) << 16;
    l->attr = e[11];
    return 1;
}

static int scan_secs(int d, struct look *l, u32 first, u32 n)
{
    for (u32 s = 0; s < n; s++) {
        if (!rd(d, first + s))
            return -1;
        for (u32 i = 0; i < 512; i += 32) {
            int r = entry(l, xb + SEC_AT + i);
            if (r)
                return r;
        }
    }
    return 0;
}

/* look up l->want in the directory at cluster dir (0: the root) */
static int dir_find(int d, const struct vol *v, u32 dir, struct look *l)
{
    l->lfn_ok = 0;
    if (!dir && v->fat != 32)
        return scan_secs(d, l, v->root_start, v->root_secs) == 1;
    if (!dir)
        dir = v->root_clus;
    for (u32 guard = 0; dir && guard < 65536; guard++) {
        int r = scan_secs(d, l, v->data_start + (dir - 2) * v->spc, v->spc);
        if (r)
            return r == 1;
        dir = next_clus(d, v, dir);
    }
    return 0;
}

static u8 up83(u8 ch);

/* is this component a name DOS takes as it is? */
static int is_83(const char *c, u32 n)
{
    if ((n == 1 && c[0] == '.') || (n == 2 && c[0] == '.' && c[1] == '.'))
        return 1;
    u32 base = 0, ext = 0, dots = 0;
    for (u32 i = 0; i < n; i++) {
        u8 ch = (u8)c[i];
        if (ch == '.') {
            if (dots++ || !base)
                return 0;
            continue;
        }
        if (ch == ' ' || ch == '+' || ch == ',' || ch == ';' || ch == '=' || ch == '[' || ch == ']')
            return 0;
        if (ch >= 0x80 && !up83(ch))
            return 0;
        if (dots) ext++; else base++;
    }
    return base && base <= 8 && ext <= 3 && !(dots && !ext);
}

/* the ANSI character in upper case, 0 if the DOS code page has no such
 * character: Windows then puts "_" in the alias (code page 437 has e with
 * a grave accent, but not E) */
static u8 up83(u8 ch)
{
    if (ch < 0x80)
        return ch >= 'a' && ch <= 'z' ? (u8)(ch - 32) : ch;
    u16 w, back;
    char o, a;
    if (MultiByteToWideChar(CP_ACP, 0, (LPCSTR)&ch, 1, (LPWSTR)&w, 1) != 1)
        return ch;
    w = fold(w);
    if (WideCharToMultiByte(CP_OEMCP, WC_NO_BEST_FIT_CHARS, (LPCWSTR)&w, 1, &o, 1, NULL, NULL) != 1 ||
        MultiByteToWideChar(CP_OEMCP, 0, &o, 1, (LPWSTR)&back, 1) != 1 || back != w)
        return 0;
    return WideCharToMultiByte(CP_ACP, 0, (LPCWSTR)&w, 1, &a, 1, NULL, NULL) == 1 ? (u8)a : 0;
}

static int is_sep(char c) { return c == '\\' || c == '/'; }

/* the absolute form of a path (ANSI): "X:\dir\...\name"; 0 if it cannot be made */
static int abs_path(const char *in, char *full, u32 size, int *drive_out)
{
    struct rm r = { 0 };
    int drive;
    const char *rest = in;
    if (in[0] && in[1] == ':') {
        drive = (in[0] | 0x20) - 'a';
        rest = in + 2;
    } else {
        r.eax = 0x1900;
        dos(&r);
        drive = (int)(r.eax & 0xFF);
    }
    if (drive < 0 || drive >= 26)
        return 0;
    u32 k = 0;
    full[k++] = (char)('A' + drive);
    full[k++] = ':';
    if (!is_sep(rest[0])) {
        memset(&r, 0, sizeof r);
        r.eax = 0x4700;
        r.edx = (u32)drive + 1;
        r.esi = xb_off(xb + CWD_TMP);
        char *cwd = (char *)xb + CWD_TMP;
        if (no_floppy_b(full))
            *cwd = 0;
        else if (dos(&r))
            return 0;
        nls_name_from_dos(cwd);
        u32 n = strlen(cwd);
        if (k + n + strlen(rest) + 4 >= size)
            return 0;
        if (n) {
            full[k++] = '\\';
            memcpy(full + k, cwd, n);
            k += n;
        }
    }
    if (k + strlen(rest) + 2 >= size)
        return 0;
    full[k++] = '\\';
    strcpy_(full + k, rest);
    *drive_out = drive;
    return 1;
}

/* Walks the absolute path full: res gets it in 8.3 names. A last
 * component that is not there (or has wildcards) is copied as written.
 * *dir_out: the cluster of the last component if it is a directory
 * (0 the root), else ~0. Returns 0 if a directory on the way is missing
 * or the disk cannot be read. */
static int walk(int drive, const char *full, char *res, u32 size, u32 *dir_out)
{
    static char show[MAX_PATH], real[MAX_PATH];
    u32 base = 0;                   /* where the drive starts: a SUBST drive's directory */
    if (drive_subst((u32)drive, show, real)) {
        drive = (real[0] | 0x20) - 'a';
        if (real[2] && (!walk(drive, real, res, size, &base) || base == ~0u))
            return 0;
    }
    struct vol *v = vol_get(drive);
    if (!v)
        return 0;
    static struct look l;
    u32 stack[64], depth = 0, o = 3, marks[64];
    res[0] = full[0]; res[1] = ':'; res[2] = '\\'; res[3] = 0;
    u32 dir = base, last_dir = base;
    const char *p = full + 3;
    while (*p) {
        while (is_sep(*p))
            p++;
        const char *s = p;
        while (*p && !is_sep(*p))
            p++;
        u32 n = (u32)(p - s);
        while (is_sep(*p))
            p++;
        if (!n || (n == 1 && s[0] == '.'))
            continue;
        if (n == 2 && s[0] == '.' && s[1] == '.') {
            if (depth) {
                depth--;
                dir = depth ? stack[depth - 1] : base;
                o = marks[depth];
                res[o] = 0;
            }
            last_dir = dir;
            continue;
        }
        int last = !*p, wild = 0;
        for (u32 i = 0; i < n; i++)
            wild |= s[i] == '*' || s[i] == '?';
        while (!wild && n > 1 && (s[n - 1] == ' ' || s[n - 1] == '.'))
            n--;                    /* trailing blanks and dots do not count */
        char comp[260];
        if (n >= 255)
            return 0;
        /* trailing dots and blanks are not part of a name */
        for (u32 m = wild ? 0 : n; m; m--)
            if (s[m - 1] != '.' && s[m - 1] != ' ') {
                n = m;
                break;
            }
        memcpy(comp, s, n);
        comp[n] = 0;
        int found = 0;
        if (!wild) {
            l.wlen = (u32)MultiByteToWideChar(CP_ACP, 0, comp, (int)n, l.want, 255);
            l.want83[0] = 0;
            if (is_83(comp, n)) {
                strcpy_(l.want83, comp);
                nls_name_to_dos(l.want83);
            }
            found = l.wlen && dir_find(drive, v, dir, &l);
        }
        if (!found && !last)
            return 0;
        const char *add = comp;
        if (found) {
            nls_name_from_dos(l.found);
            add = l.found;
        }
        u32 an = strlen(add);
        if (o + an + 2 >= size || depth >= 64)
            return 0;
        marks[depth] = o;
        if (o > 3)
            res[o++] = '\\';
        memcpy(res + o, add, an + 1);
        o += an;
        last_dir = ~0u;
        if (found && (l.attr & 0x10)) {
            dir = l.clus;
            if (v->fat == 32 && dir == v->root_clus)
                dir = 0;
            last_dir = dir;
            if (!last)
                stack[depth++] = dir;
        } else if (found && !last)
            return 0;
    }
    if (dir_out)
        *dir_out = last_dir;
    return 1;
}

/* in (ANSI) -> out, the same path in 8.3 names (ANSI); 0 if nothing to do
 * or it cannot be done, then the caller uses in as it is */
int lfn_short(const char *in, char *out, u32 size)
{
    int all83 = 1;
    for (const char *p = in[0] && in[1] == ':' ? in + 2 : in; *p && all83;) {
        while (is_sep(*p))
            p++;
        const char *s = p;
        while (*p && !is_sep(*p))
            p++;
        if (p > s)
            all83 = is_83(s, (u32)(p - s));
    }
    if (all83)
        return 0;
    static char full[400], res[400];
    int drive;
    if (!abs_path(in, full, sizeof full, &drive) || !walk(drive, full, res, sizeof res, NULL))
        return 0;
    u32 n = strlen(res);
    if (n + 1 > size)
        return 0;
    memcpy(out, res, n + 1);
    return 1;
}

/* The basis of an 8.3 name for a long name (ANSI): upper case, no spaces,
 * no leading periods, characters 8.3 names cannot have as "_", up to 8
 * characters before the last period and 3 after it. */
static void basis(const char *l, u32 n, char *out)
{
    while (n > 1 && (*l == '.' || *l == ' '))
        l++, n--;                       /* ".name" is a name, not an extension */
    u32 last = n;
    for (u32 i = 0; i < n; i++)
        if (l[i] == '.')
            last = i;
    u32 o = 0, k = 0;
    for (u32 i = 0; i < last && k < 8; i++) {
        u8 c = (u8)l[i];
        if (c == ' ' || c == '.')
            continue;
        c = up83(c);
        if (!c || c == '+' || c == ',' || c == ';' || c == '=' || c == '[' || c == ']')
            c = '_';
        out[o++] = (char)c;
        k++;
    }
    if (!o)
        out[o++] = '_';
    if (last < n) {
        u32 e = 0, dot = o;
        out[o++] = '.';
        for (u32 i = last + 1; i < n && e < 3; i++) {
            u8 c = (u8)l[i];
            if (c == ' ')
                continue;
            c = up83(c);
            if (!c || c == '+' || c == ',' || c == ';' || c == '=' || c == '[' || c == ']')
                c = '_';
            out[o++] = (char)c;
            e++;
        }
        if (!e)
            o = dot;
    }
    out[o] = 0;
}

/* The separators a path ends with after a name: 0 for "a", "C:\\" and
 * "\\", 1 for "a\\". Windows 98 takes one where a directory is named
 * (create, remove, rename) and none where a file is opened or searched
 * for: the path is then not found. */
u32 name_tail(const char *name)
{
    u32 l = strlen(name), n = 0;
    while (n < l && is_sep(name[l - 1 - n]))
        n++;
    return n == l || name[l - 1 - n] == ':' ? 0 : n;
}

/* For create and rename, pass the requested spelling with the DOS
 * path. An 8.3 name that needs case preservation is its own alias.
 * For a longer name, resolve the parents and supply an alias basis
 * only if the last component is new. One trailing separator goes. */
int lfn_new(const char *in, char *out, u32 size, struct k32_lname *ln)
{
    char cut[MAX_PATH];
    if (name_tail(in) == 1 && strlen(in) <= sizeof cut) {
        lstrcpynA(cut, in, (int)strlen(in));
        in = cut;
    }
    const char *s = in, *e;
    for (const char *p = in; *p; p++)
        if (is_sep(*p) || *p == ':')
            s = p + 1;
    e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '.'))
        e--;                        /* trailing blanks and dots go, as in Windows */
    u32 n = (u32)(e - s);
    if (!n || n > 255)
        return 0;
    for (u32 i = 0; i < n; i++)
        if (s[i] == '*' || s[i] == '?' || s[i] == '"' || s[i] == '<' || s[i] == '>' || s[i] == '|')
            return 0;
    if (is_83(s, n)) {
        int w = MultiByteToWideChar(CP_ACP, 0, s, (int)n, ln->c, 255);
        for (int i = 0; i < w; i++) {
            if (fold(ln->c[i]) != ln->c[i] && strlen(in) < size) {
                ln->n = (u16)w;
                strcpy_(out, in);
                return 1;
            }
        }
        return 0;
    }
    static char full[400], res[400];
    int drive;
    if (!abs_path(in, full, sizeof full, &drive) || !walk(drive, full, res, sizeof res, NULL))
        return 0;
    /* walk put the 8.3 name it found last, or the component as written */
    const char *r = res;
    for (const char *p = res; *p; p++)
        if (is_sep(*p))
            r = p + 1;
    if (is_83(r, strlen(r)))
        return 0;                   /* it is there */
    int w = MultiByteToWideChar(CP_ACP, 0, s, (int)n, ln->c, 255);
    if (w <= 0)
        return 0;
    ln->n = (u16)w;
    char b[13];
    basis(s, n, b);
    u32 k = (u32)(r - res);
    if (k + strlen(b) + 1 > size)
        return 0;
    memcpy(out, res, k);
    strcpy_(out + k, b);
    return 1;
}

/* The last name of a path as a long name, for a rename that only changes
 * the case of the file's own name; 0 if the 8.3 name alone says it. A
 * directory may be named with a separator after it ("Long Dir\\"). */
int lfn_last(const char *in, struct k32_lname *ln)
{
    const char *s = in, *e = in + strlen(in) - name_tail(in);
    for (const char *p = in; p < e; p++)
        if (is_sep(*p) || *p == ':')
            s = p + 1;
    while (e > s && (e[-1] == ' ' || e[-1] == '.'))
        e--;
    int w = e > s ? MultiByteToWideChar(CP_ACP, 0, s, (int)(e - s), ln->c, 255) : 0, plain = is_83(s, (u32)(e - s));
    if (w <= 0)
        return 0;
    ln->n = (u16)w;
    for (int i = 0; i < w && plain; i++)
        plain = fold(ln->c[i]) == ln->c[i];
    return !plain;
}

/* ------------------------------------------- long names for FindFirstFile */

/* The long names of one directory, read once and kept until a DOS call
 * changes a file somewhere (lfn_changed). */
static struct {
    char key[260];              /* the directory, absolute, as the program wrote it */
    u32 gen;
    u32 n, used;
    struct { char s[13]; u16 at; } e[160];
    char pool[8192];
} dc;
static u32 gen = 1;

void lfn_changed(void)
{
    gen++;
    k32_files_changed(NULL);
}

void lfn_changed_at(const char *path, const char *path2)
{
    gen++;
    k32_files_changed(path);
    if (path2)
        k32_files_changed(path2);
}

/* the directory part of a FindFirstFile pattern, absolute (ANSI) */
void lfn_find_dir(const char *pat, char *key, u32 size)
{
    key[0] = 0;
    char tmp[300];
    const char *sl = NULL;
    for (const char *p = pat; *p; p++)
        if (is_sep(*p) || (p == pat + 1 && *p == ':'))
            sl = p;
    u32 n = sl ? (u32)(sl - pat) + 1 : 0;
    if (n + 2 >= sizeof tmp)
        return;
    memcpy(tmp, pat, n);
    tmp[n] = '.';
    tmp[n + 1] = 0;
    int drive;
    char full[400];
    if (!abs_path(tmp, full, sizeof full, &drive) || strlen(full) >= size)
        return;
    strcpy_(key, full);
}

static struct look scan;

static void dc_load(const char *key)
{
    strcpy_(dc.key, key);
    dc.gen = gen;
    dc.n = dc.used = 0;
    char res[400];
    u32 dir;
    int drive = (key[0] | 0x20) - 'a';
    if (!walk(drive, key, res, sizeof res, &dir) || dir == ~0u)
        return;
    char show[MAX_PATH], real[MAX_PATH];
    if (drive_subst((u32)drive, show, real))
        drive = (real[0] | 0x20) - 'a';
    struct vol *v = vol_get(drive);
    /* every entry of the directory: entry() with nothing to match keeps
     * the long name of each 8.3 entry in scan.lfn */
    u32 first, count, clus = dir ? dir : v->root_clus;
    int fixed = !dir && v->fat != 32;
    scan.lfn_ok = 0;
    for (u32 guard = 0; guard < 65536; guard++) {
        if (fixed) {
            first = v->root_start;
            count = v->root_secs;
        } else {
            if (!clus)
                break;
            first = v->data_start + (clus - 2) * v->spc;
            count = v->spc;
        }
        for (u32 s = 0; s < count; s++) {
            if (!rd(drive, first + s))
                return;
            for (u32 i = 0; i < 512; i += 32) {
                const u8 *e = xb + SEC_AT + i;
                if (!e[0])
                    return;
                if (e[0] == 0xE5 || e[11] == 0x0F) {
                    if (e[11] == 0x0F && e[0] != 0xE5)
                        entry(&scan, e);
                    else
                        scan.lfn_ok = 0;
                    continue;
                }
                int ok = scan.lfn_ok && scan.lfn_sum == sum83(e) && !(e[11] & 0x08);
                scan.lfn_ok = 0;
                if (!ok || dc.n >= sizeof dc.e / sizeof dc.e[0])
                    continue;
                u32 len = 0;
                while (len < 259 && scan.lfn[len] && scan.lfn[len] != 0xFFFF)
                    len++;
                int room = (int)(sizeof dc.pool - dc.used);
                int k = WideCharToMultiByte(CP_ACP, 0, scan.lfn, (int)len, dc.pool + dc.used, room - 1, NULL, NULL);
                if (k <= 0)
                    continue;
                dc.pool[dc.used + (u32)k] = 0;
                name83(e, dc.e[dc.n].s);
                nls_name_from_dos(dc.e[dc.n].s);
                dc.e[dc.n].at = (u16)dc.used;
                dc.used += (u32)k + 1;
                dc.n++;
            }
        }
        if (fixed)
            break;
        clus = next_clus(drive, v, clus);
    }
}

/* fd has the 8.3 name from DOS: put the long one in cFileName. A file
 * with an 8.3 name only has no alternate name. */
void lfn_find_fill(const char *key, WIN32_FIND_DATAA *fd)
{
    fd->cAlternateFileName[0] = 0;
    if (!key[0] || (fd->cFileName[0] == '.' && (!fd->cFileName[1] || fd->cFileName[1] == '.')))
        return;
    if (dc.gen != gen || stricmp_(dc.key, key))
        dc_load(key);
    for (u32 i = 0; i < dc.n; i++)
        if (!stricmp_(dc.e[i].s, fd->cFileName)) {
            lstrcpynA(fd->cAlternateFileName, fd->cFileName, sizeof fd->cAlternateFileName);
            lstrcpynA(fd->cFileName, dc.pool + dc.e[i].at, MAX_PATH);
            return;
        }
}
