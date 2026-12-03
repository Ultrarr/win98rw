/* The built-in SETUPX module: the Windows 95 setup engine's 16-bit entry
 * points that 16-bit INF installers call (W95INF16.DLL, the 16-bit half of
 * the "advanced INF" installer that IExpress packages use): INF files,
 * logical disk ids, GenInstall's copy / registry / INI work and the
 * virtual copy queue around it, all done with Win32 calls.
 * Specification: docs/cleanroom/setupx.md.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "w16.h"

#define A(f, o) arg_w(f, o)
#define D(f, o) arg_d(f, o)
#define P(f, o) ((char *)w16_lin(arg_d(f, o)))

/* return codes (RETERR) */
#define OK 0
#define ERR_IP_INVALID_FILENAME 101
#define ERR_IP_ALLOC_ERR 102
#define ERR_IP_OUT_OF_HANDLES 104
#define ERR_IP_INF_NOT_FOUND 105
#define ERR_IP_INVALID_HINF 107
#define ERR_IP_SECT_NOT_FOUND 109
#define ERR_IP_LINE_NOT_FOUND 112
#define ERR_VCP_IOFAIL 301
#define ERR_VCP_QUEUEFULL 304
#define ERR_VCP_BUSY 310
#define ERR_VCP_LDDINVALID 318
#define ERR_VCP_LDDUNINIT 320
#define ERR_VCP_NOTOPEN 323

/* GenInstall flags */
#define GI_FILES 0x01
#define GI_INI 0x02
#define GI_REG 0x04
#define GI_INI2REG 0x08
#define GI_CFGAUTO 0x10
#define GI_LOGCONFIG 0x20

/* VcpClose flags */
#define VCPFL_COPY 0x02
#define VCPFL_DELETE 0x08
#define VCPFL_RENAME 0x10

static int ieq(const char *a, const char *b) { return !stricmp_(a, b); }

static void trace(const char *fmt, const char *a, const char *b)
{
    if (w16_trace)
        w16_log(fmt, a ? a : "", b ? b : "");
}

/* ------------------------------------------------------------ INF files */

struct iline { char *key; char *val; };     /* raw text, key 0 if none */
struct isect { char *name; int first, n; };

struct inf {
    int used;
    char path[260];
    char dir[260];              /* with a trailing backslash */
    char *text;
    struct iline *l;
    int nl;
    struct isect *s;
    int ns;
};

#define MAXINF 16
static struct inf infs[MAXINF];

static char *trim(char *s)
{
    while (*s == ' ' || *s == '\t')
        s++;
    u32 n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r'))
        s[--n] = 0;
    return s;
}

/* the logical lines: comments (';' outside quotes) cut, a '\' at the end
 * joins the next line; returns the number of lines, fills line starts */
static int split_lines(char *t, char **out, int max)
{
    int n = 0;
    char *p = t;
    while (*p) {
        char *start = p, *w = p;
        int q = 0, cont;
        do {
            cont = 0;
            while (*p && *p != '\n') {
                if (*p == '"')
                    q ^= 1;
                if (*p == ';' && !q) {
                    while (*p && *p != '\n')
                        p++;
                    break;
                }
                *w++ = *p++;
            }
            while (w > start && (w[-1] == '\r' || w[-1] == ' ' || w[-1] == '\t'))
                w--;
            if (w > start && w[-1] == '\\' && *p) {
                w--;
                cont = 1;
            }
            if (*p == '\n')
                p++;
        } while (cont && *p);
        *w = 0;
        start = trim(start);
        if (*start && n < max)
            out[n++] = start;
    }
    return n;
}

static int inf_load(struct inf *in, const char *path)
{
    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    if (h == INVALID_HANDLE_VALUE)
        return ERR_IP_INF_NOT_FOUND;
    DWORD size = GetFileSize(h, 0), got = 0;
    char *t = size < 0x100000 ? mem_alloc(size + 1) : 0;
    if (!t || !ReadFile(h, t, size, &got, 0) || got != size) {
        CloseHandle(h);
        mem_free(t);
        return ERR_IP_ALLOC_ERR;
    }
    CloseHandle(h);
    t[size] = 0;
    for (DWORD i = 0; i < size; i++)        /* a DOS end of file */
        if (t[i] == 0x1A)
            t[i] = 0;
    int max = 1;
    for (char *p = t; *p; p++)
        max += *p == '\n';
    char **lines = mem_alloc((u32)max * sizeof *lines);
    in->l = mem_alloc((u32)max * sizeof *in->l);
    in->s = mem_alloc((u32)max * sizeof *in->s);
    if (!lines || !in->l || !in->s) {
        mem_free(lines);
        mem_free(in->l);
        mem_free(in->s);
        mem_free(t);
        return ERR_IP_ALLOC_ERR;
    }
    int n = split_lines(t, lines, max);
    in->nl = in->ns = 0;
    for (int i = 0; i < n; i++) {
        char *s = lines[i];
        if (*s == '[') {
            char *e = s + 1;
            while (*e && *e != ']')
                e++;
            *e = 0;
            struct isect *se = &in->s[in->ns++];
            se->name = trim(s + 1);
            se->first = in->nl;
            se->n = 0;
            continue;
        }
        if (!in->ns)
            continue;
        struct iline *l = &in->l[in->nl++];
        l->key = 0;
        l->val = s;
        int q = 0;
        for (char *p = s; *p; p++) {
            if (*p == '"')
                q ^= 1;
            else if (*p == '=' && !q) {
                *p = 0;
                l->key = trim(s);
                l->val = trim(p + 1);
                break;
            }
        }
        in->s[in->ns - 1].n++;
    }
    mem_free(lines);
    in->text = t;
    strncpy_(in->path, path, sizeof in->path);
    strncpy_(in->dir, path, sizeof in->dir);
    char *b = in->dir + strlen(in->dir);
    while (b > in->dir && b[-1] != '\\' && b[-1] != ':')
        b--;
    *b = 0;
    if (!in->dir[0]) {
        GetCurrentDirectoryA(sizeof in->dir - 1, in->dir);
        u32 dl = strlen(in->dir);
        if (dl && in->dir[dl - 1] != '\\')
            in->dir[dl] = '\\', in->dir[dl + 1] = 0;
    }
    return OK;
}

static struct inf *inf_of(u16 h)
{
    return h >= 1 && h <= MAXINF && infs[h - 1].used ? &infs[h - 1] : 0;
}

static struct isect *section(struct inf *in, const char *name)
{
    for (int i = 0; in && name && i < in->ns; i++)
        if (ieq(in->s[i].name, name))
            return &in->s[i];
    return 0;
}

static struct iline *line_of(struct inf *in, const char *sect, const char *key)
{
    struct isect *s = section(in, sect);
    for (int i = 0; s && i < s->n; i++) {
        struct iline *l = &in->l[s->first + i];
        if (l->key && ieq(l->key, key))
            return l;
    }
    return 0;
}

/* ------------------------------------------------------ logical disks */

/* LDIDs: the predefined ones are worked out from the Windows directory;
 * a caller sets others (or overrides) with CtlSetLddPath */
#define MAXLDD 64
static struct { u16 id; char path[260]; } ldd[MAXLDD];

static int ldd_find(u16 id)
{
    for (int i = 0; i < MAXLDD; i++)
        if (ldd[i].id == id)
            return i;
    return -1;
}

static int ldd_set(u16 id, const char *path)
{
    int i = ldd_find(id);
    if (i < 0)
        i = ldd_find(0);
    if (i < 0 || !path)
        return ERR_VCP_LDDINVALID;
    ldd[i].id = id;
    strncpy_(ldd[i].path, path, sizeof ldd[i].path);
    u32 n = strlen(ldd[i].path);        /* no trailing backslash but on a root */
    if (n > 3 && ldd[i].path[n - 1] == '\\')
        ldd[i].path[n - 1] = 0;
    return OK;
}

static const char *ldd_sub(u16 id)
{
    switch (id) {
    case 10: case 25: case 26: case 28: return "";
    case 11: return "SYSTEM";
    case 12: return "SYSTEM\\IOSUBSYS";
    case 13: return "COMMAND";
    case 14: return "SYSTEM";
    case 15: return "SYSTEM";
    case 17: return "INF";
    case 18: return "HELP";
    case 20: return "FONTS";
    case 21: return "SYSTEM\\VIEWERS";
    case 22: return "SYSTEM\\VMM32";
    case 23: return "SYSTEM\\COLOR";
    case 2: return "TEMP";
    }
    return 0;
}

/* the path of an LDID, 0 if it has none */
static const char *ldd_path(u16 id)
{
    int i = ldd_find(id);
    if (i >= 0)
        return ldd[i].path;
    char win[260], p[260];
    UINT n = GetWindowsDirectoryA(win, sizeof win);
    if (!n || n >= sizeof win)
        return 0;
    if (n > 3 && win[n - 1] == '\\')
        win[--n] = 0;
    if (id == 24 || id == 30 || id == 31) {     /* the root of the boot drive */
        snprintf_(p, sizeof p, "%.2s\\", win);
    } else {
        const char *s = ldd_sub(id);
        if (!s)
            return 0;
        if (*s)
            snprintf_(p, sizeof p, "%s\\%s", win, s);
        else
            snprintf_(p, sizeof p, "%s", win);
    }
    if (ldd_set(id, p))
        return 0;
    return ldd[ldd_find(id)].path;
}

/* -------------------------------------------------------- substitution */

static u32 num(const char *s)
{
    u32 v = 0, base = 10;
    int neg = 0;
    while (*s == ' ')
        s++;
    if (*s == '-')
        neg = 1, s++;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
        base = 16, s += 2;
    for (;; s++) {
        u32 d;
        if (*s >= '0' && *s <= '9') d = (u32)(*s - '0');
        else if (base == 16 && *s >= 'a' && *s <= 'f') d = (u32)(*s - 'a' + 10);
        else if (base == 16 && *s >= 'A' && *s <= 'F') d = (u32)(*s - 'A' + 10);
        else break;
        v = v * base + d;
    }
    return neg ? (u32)-(s32)v : v;
}

static int all_digits(const char *s, u32 n)
{
    if (!n)
        return 0;
    for (u32 i = 0; i < n; i++)
        if (s[i] < '0' || s[i] > '9')
            return 0;
    return 1;
}

static void unquote(char *d, const char *s, u32 cap);

/* %name%: the [Strings] entry, else a number: the LDID's path (with no
 * backslash of its own when one follows); %% is a %; anything else stays */
static void subst(struct inf *in, const char *s, char *d, u32 cap)
{
    u32 o = 0;
    while (*s && o + 1 < cap) {
        if (*s != '%') {
            d[o++] = *s++;
            continue;
        }
        const char *e = s + 1;
        while (*e && *e != '%')
            e++;
        if (!*e) {
            d[o++] = *s++;
            continue;
        }
        u32 n = (u32)(e - s - 1);
        if (!n) {
            d[o++] = '%';
            s = e + 1;
            continue;
        }
        char name[64], val[260];
        const char *rep = 0;
        if (n < sizeof name) {
            memcpy(name, s + 1, n);
            name[n] = 0;
            struct iline *l = line_of(in, "Strings", name);
            if (l) {
                unquote(val, l->val, sizeof val);
                rep = val;
            } else if (all_digits(name, n)) {
                rep = ldd_path((u16)num(name));
                if (rep) {
                    strncpy_(val, rep, sizeof val);
                    u32 vl = strlen(val);
                    if (vl && val[vl - 1] == '\\' && e[1] == '\\')
                        val[vl - 1] = 0;
                    rep = val;
                }
            }
        }
        if (!rep) {                 /* left as written */
            for (const char *c = s; c <= e && o + 1 < cap; c++)
                d[o++] = *c;
        } else
            for (; *rep && o + 1 < cap; rep++)
                d[o++] = *rep;
        s = e + 1;
    }
    d[o] = 0;
}

/* quotes removed ("" inside quotes is one ") */
static void unquote(char *d, const char *s, u32 cap)
{
    u32 o = 0;
    int q = 0;
    for (; *s && o + 1 < cap; s++) {
        if (*s == '"') {
            if (q && s[1] == '"') {
                d[o++] = '"';
                s++;
            } else
                q ^= 1;
            continue;
        }
        d[o++] = *s;
    }
    d[o] = 0;
}

/* field i (from 0) of a value: commas outside quotes separate them;
 * unquoted, then substituted (a string's text stays as it is), trimmed;
 * 0 when there is no such field */
static int field(struct inf *in, const char *val, int i, char *out, u32 cap)
{
    const char *p = val;
    for (int k = 0; k < i; k++) {
        int q = 0;
        while (*p && (*p != ',' || q)) {
            if (*p == '"')
                q ^= 1;
            p++;
        }
        if (!*p) {
            out[0] = 0;
            return 0;
        }
        p++;
    }
    char raw[520], sub[520];
    u32 n = 0;
    int q = 0;
    while (*p && (*p != ',' || q) && n + 1 < sizeof raw) {
        if (*p == '"')
            q ^= 1;
        raw[n++] = *p++;
    }
    raw[n] = 0;
    unquote(sub, trim(raw), sizeof sub);
    subst(in, sub, out, cap);
    char *t = trim(out);
    if (t != out)
        memmove(out, t, strlen(t) + 1);
    return 1;
}

static int nfields(const char *val)
{
    int n = 1, q = 0;
    for (; *val; val++) {
        if (*val == '"')
            q ^= 1;
        else if (*val == ',' && !q)
            n++;
    }
    return n;
}

/* ------------------------------------------------------ the copy queue */

/* VcpOpen .. VcpClose: GenInstall's file work waits in the queue and is
 * done by VcpClose; with no queue open it is done at once */
enum { Q_COPY, Q_DEL, Q_REN };
struct qent { u8 op; u16 flags; char from[260], to[260]; };
#define MAXQ 256
static struct qent *queue;
static int nq, vcp_open;

static int is_dir_sep(char c) { return c == '\\' || c == '/'; }

static void join(char *d, u32 cap, const char *dir, const char *name)
{
    u32 n = strlen(dir);
    snprintf_(d, cap, n && !is_dir_sep(dir[n - 1]) ? "%s\\%s" : "%s%s", dir, name);
}

static int file_exists(const char *p) { return GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES; }

/* a file's version (VS_FIXEDFILEINFO), 0 when it has none */
static int file_version(const char *path, u32 *ms, u32 *ls)
{
    static BOOL (WINAPI *info)(LPCSTR, DWORD, DWORD, LPVOID);
    static DWORD (WINAPI *size)(LPCSTR, LPDWORD);
    static BOOL (WINAPI *query)(LPCVOID, LPCSTR, LPVOID *, PUINT);
    if (!info) {
        HMODULE h = LoadLibraryA("VERSION.DLL");
        if (!h)
            return 0;
        info = (void *)GetProcAddress(h, "GetFileVersionInfoA");
        size = (void *)GetProcAddress(h, "GetFileVersionInfoSizeA");
        query = (void *)GetProcAddress(h, "VerQueryValueA");
        if (!info || !size || !query) {
            info = 0;
            return 0;
        }
    }
    DWORD hnd, n = size(path, &hnd);
    void *b = n ? mem_alloc(n) : 0;
    int ok = 0;
    if (b && info(path, 0, n, b)) {
        u32 *ffi;
        UINT len;
        if (query(b, "\\", (void **)&ffi, &len) && len >= 52 && ffi[0] == 0xFEEF04BD) {
            *ms = ffi[2];
            *ls = ffi[3];
            ok = 1;
        }
    }
    mem_free(b);
    return ok;
}

/* a's version against b's: -1 older, 0 the same, 1 newer, 2 one of
 * them has none */
static int newer(const char *a, const char *b)
{
    u32 ams, als, bms, bls;
    if (!file_version(a, &ams, &als) || !file_version(b, &bms, &bls))
        return 2;
    if (ams != bms)
        return ams > bms ? 1 : -1;
    if (als != bls)
        return als > bls ? 1 : -1;
    return 0;
}

static void mkdirs(const char *path)
{
    char t[260];
    strncpy_(t, path, sizeof t);
    for (char *p = t + 3; *p; p++)
        if (is_dir_sep(*p)) {
            *p = 0;
            CreateDirectoryA(t, 0);
            *p = '\\';
        }
}

/* the copy flags of an INF line (setupapi.h's COPYFLG_ values, which
 * Windows 95 INFs share): 10h never overwrite, 20h / 40h do not replace
 * a newer file, 400h only replace one that is there */
static int do_copy(const struct qent *q)
{
    int there = file_exists(q->to);
    if (there && (q->flags & 0x10)) {
        trace("SETUPX: %s is there, kept%s", q->to, 0);
        return OK;
    }
    if (!there && (q->flags & 0x400))
        return OK;
    if (there && !(q->flags & 0x04)) {
        int c = newer(q->from, q->to);
        if (c < 0 || (c == 0 && (q->flags & 0x40))) {
            trace("SETUPX: %s is not older, kept%s", q->to, 0);
            return OK;
        }
    }
    mkdirs(q->to);
    if (there)
        SetFileAttributesA(q->to, FILE_ATTRIBUTE_NORMAL);
    if (!CopyFileA(q->from, q->to, FALSE)) {
        w16_log("SETUPX: cannot copy %s to %s (%u)", q->from, q->to, (u32)GetLastError());
        return ERR_VCP_IOFAIL;
    }
    trace("SETUPX: copied %s to %s", q->from, q->to);
    return OK;
}

static int do_q(const struct qent *q)
{
    switch (q->op) {
    case Q_COPY:
        return do_copy(q);
    case Q_DEL:
        SetFileAttributesA(q->to, FILE_ATTRIBUTE_NORMAL);
        DeleteFileA(q->to);
        trace("SETUPX: deleted %s%s", q->to, 0);
        return OK;
    case Q_REN:
        DeleteFileA(q->to);
        if (!MoveFileA(q->from, q->to))
            return ERR_VCP_IOFAIL;
        trace("SETUPX: renamed %s to %s", q->from, q->to);
        return OK;
    }
    return OK;
}

static int enqueue(int op, u16 flags, const char *from, const char *to)
{
    struct qent e;
    memset(&e, 0, sizeof e);
    e.op = (u8)op;
    e.flags = flags;
    strncpy_(e.from, from ? from : "", sizeof e.from);
    strncpy_(e.to, to, sizeof e.to);
    if (!vcp_open)
        return do_q(&e);
    if (!queue)
        queue = mem_alloc(MAXQ * sizeof *queue);
    if (!queue || nq >= MAXQ)
        return ERR_VCP_QUEUEFULL;
    queue[nq++] = e;
    return OK;
}

/* ------------------------------------------------------------ GenInstall */

/* the destination directory of a file section: [DestinationDirs]
 * section = ldid[, subdirectory], else DefaultDestDir, else LDID_WIN */
static void dest_dir(struct inf *in, const char *sect, char *out, u32 cap)
{
    struct iline *l = line_of(in, "DestinationDirs", sect);
    if (!l)
        l = line_of(in, "DestinationDirs", "DefaultDestDir");
    char f[260], sub[260];
    u16 id = 10;
    sub[0] = 0;
    if (l && field(in, l->val, 0, f, sizeof f) && *f)
        id = (u16)num(f);
    if (l)
        field(in, l->val, 1, sub, sizeof sub);
    const char *p = ldd_path(id);
    if (!p) {
        w16_log("SETUPX: LDID %u has no path", id);
        p = ldd_path(10);
    }
    if (*sub)
        join(out, cap, p ? p : "", sub);
    else
        strncpy_(out, p ? p : "", cap);
}

/* where a source file is: LDID_SRCPATH if the caller set it, else next to
 * the INF; [SourceDisksFiles] may give a subdirectory */
static void source_of(struct inf *in, const char *name, char *out, u32 cap)
{
    const char *dir = ldd_find(1) >= 0 ? ldd_path(1) : in->dir;
    struct iline *l = line_of(in, "SourceDisksFiles", name);
    char sub[260], d[260];
    if (l && field(in, l->val, 1, sub, sizeof sub) && *sub) {
        join(d, sizeof d, dir, sub);
        join(out, cap, d, name);
    } else
        join(out, cap, dir, name);
}

static int copy_section(struct inf *in, const char *sect)
{
    char dir[260], dst[260], src[260], from[260], to[260], fl[32];
    int rc = OK;
    if (sect[0] == '@') {
        dest_dir(in, "DefaultDestDir", dir, sizeof dir);
        source_of(in, sect + 1, from, sizeof from);
        join(to, sizeof to, dir, sect + 1);
        return enqueue(Q_COPY, 0, from, to);
    }
    struct isect *s = section(in, sect);
    if (!s) {
        w16_log("SETUPX: CopyFiles section [%s] not found", sect);
        return OK;
    }
    dest_dir(in, sect, dir, sizeof dir);
    for (int i = 0; i < s->n; i++) {
        struct iline *l = &in->l[s->first + i];
        if (l->key) {               /* "dst = src" is not an INF copy line */
            snprintf_(dst, sizeof dst, "%s", l->key);
            field(in, l->val, 0, src, sizeof src);
            fl[0] = 0;
        } else {
            field(in, l->val, 0, dst, sizeof dst);
            field(in, l->val, 1, src, sizeof src);
            field(in, l->val, 3, fl, sizeof fl);
        }
        if (!*dst)
            continue;
        source_of(in, *src ? src : dst, from, sizeof from);
        join(to, sizeof to, dir, dst);
        int r = enqueue(Q_COPY, (u16)num(fl), from, to);
        if (r && !rc)
            rc = r;
    }
    return rc;
}

static int del_section(struct inf *in, const char *sect)
{
    char dir[260], name[260], to[260];
    struct isect *s = section(in, sect);
    if (!s)
        return OK;
    dest_dir(in, sect, dir, sizeof dir);
    for (int i = 0; i < s->n; i++) {
        struct iline *l = &in->l[s->first + i];
        field(in, l->val, 0, name, sizeof name);
        if (!*name)
            continue;
        join(to, sizeof to, dir, name);
        enqueue(Q_DEL, 0, 0, to);
    }
    return OK;
}

/* RenFiles lines: new name, old name */
static int ren_section(struct inf *in, const char *sect)
{
    char dir[260], nw[260], old[260], a[260], b[260];
    struct isect *s = section(in, sect);
    if (!s)
        return OK;
    dest_dir(in, sect, dir, sizeof dir);
    for (int i = 0; i < s->n; i++) {
        struct iline *l = &in->l[s->first + i];
        field(in, l->val, 0, nw, sizeof nw);
        field(in, l->val, 1, old, sizeof old);
        if (!*nw || !*old)
            continue;
        join(a, sizeof a, dir, old);
        join(b, sizeof b, dir, nw);
        enqueue(Q_REN, 0, a, b);
    }
    return OK;
}

static HKEY root_key(const char *r)
{
    if (ieq(r, "HKLM") || ieq(r, "HKEY_LOCAL_MACHINE")) return HKEY_LOCAL_MACHINE;
    if (ieq(r, "HKCU") || ieq(r, "HKEY_CURRENT_USER")) return HKEY_CURRENT_USER;
    if (ieq(r, "HKCR") || ieq(r, "HKEY_CLASSES_ROOT")) return HKEY_CLASSES_ROOT;
    if (ieq(r, "HKU") || ieq(r, "HKEY_USERS")) return HKEY_USERS;
    return 0;
}

static u8 hexbyte(const char *s)
{
    u32 v = 0;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
        s += 2;
    for (; *s; s++) {
        int d = *s >= '0' && *s <= '9' ? *s - '0' : (*s | 0x20) >= 'a' && (*s | 0x20) <= 'f' ? (*s | 0x20) - 'a' + 10 : -1;
        if (d < 0)
            break;
        v = v * 16 + (u32)d;
    }
    return (u8)v;
}

/* AddReg lines: root, subkey, value name, flags, value...; flags 1
 * binary (hexadecimal bytes), 2 keep a value that is there, 4 delete the
 * value; 10000h REG_MULTI_SZ, 20000h REG_EXPAND_SZ, 10001h REG_DWORD */
static void addreg_section(struct inf *in, const char *sect)
{
    struct isect *s = section(in, sect);
    if (!s) {
        w16_log("SETUPX: AddReg section [%s] not found", sect);
        return;
    }
    char r[16], sub[260], name[260], fl[32], v[520];
    for (int i = 0; i < s->n; i++) {
        struct iline *l = &in->l[s->first + i];
        int nf = nfields(l->val);
        field(in, l->val, 0, r, sizeof r);
        HKEY root = root_key(r), k;
        if (!root) {
            w16_log("SETUPX: AddReg root \"%s\" not handled", r);
            continue;
        }
        field(in, l->val, 1, sub, sizeof sub);
        if (RegCreateKeyExA(root, sub, 0, 0, 0, KEY_ALL_ACCESS, 0, &k, 0)) {
            w16_log("SETUPX: cannot create key %s", sub);
            continue;
        }
        int has_name = field(in, l->val, 2, name, sizeof name);
        field(in, l->val, 3, fl, sizeof fl);
        u32 f = num(fl);
        if (has_name && (nf > 3 || *name)) {
            if (f & 4)
                RegDeleteValueA(k, name);
            else if ((f & 2) && !RegQueryValueExA(k, name, 0, 0, 0, 0))
                ;
            else if (f == 0x10001 || (f & 0xFFFF0001) == 1 || (f & 0xFFFF0001) == 0x20001) {
                u8 b[256];
                u32 n = 0;
                if (f == 0x10001 && nf == 5) {
                    field(in, l->val, 4, v, sizeof v);
                    u32 d = num(v);
                    memcpy(b, &d, 4);
                    n = 4;
                } else
                    for (int j = 4; j < nf && n < sizeof b; j++) {
                        field(in, l->val, j, v, sizeof v);
                        b[n++] = hexbyte(v);
                    }
                RegSetValueExA(k, name, 0, f == 0x10001 ? REG_DWORD : (f & 0xFFFF0001) == 0x20001 ? REG_NONE : REG_BINARY,
                               b, n);
            } else if ((f & 0xFFFF0000) == 0x10000) {
                char m[1024];
                u32 o = 0;
                for (int j = 4; j < nf; j++) {
                    field(in, l->val, j, v, sizeof v);
                    u32 vl = strlen(v);
                    if (o + vl + 2 > sizeof m)
                        break;
                    memcpy(m + o, v, vl + 1);
                    o += vl + 1;
                }
                m[o++] = 0;
                RegSetValueExA(k, name, 0, REG_MULTI_SZ, (const BYTE *)m, o);
            } else {
                field(in, l->val, 4, v, sizeof v);
                RegSetValueExA(k, name, 0, (f & 0xFFFF0000) == 0x20000 ? REG_EXPAND_SZ : REG_SZ, (const BYTE *)v,
                               strlen(v) + 1);
                trace("SETUPX: AddReg %s = %s", name, v);
            }
        }
        RegCloseKey(k);
    }
}

/* Windows 9x deletes a key with its subkeys */
static void delete_tree(HKEY root, const char *sub)
{
    HKEY k;
    if (!RegOpenKeyExA(root, sub, 0, KEY_ALL_ACCESS, &k)) {
        char n[260];
        while (!RegEnumKeyA(k, 0, n, sizeof n))
            delete_tree(k, n);
        RegCloseKey(k);
    }
    RegDeleteKeyA(root, sub);
}

/* DelReg lines: root, subkey[, value name] */
static void delreg_section(struct inf *in, const char *sect)
{
    struct isect *s = section(in, sect);
    char r[16], sub[260], name[260];
    for (int i = 0; s && i < s->n; i++) {
        struct iline *l = &in->l[s->first + i];
        field(in, l->val, 0, r, sizeof r);
        HKEY root = root_key(r), k;
        if (!root)
            continue;
        field(in, l->val, 1, sub, sizeof sub);
        if (field(in, l->val, 2, name, sizeof name)) {
            if (!RegOpenKeyExA(root, sub, 0, KEY_ALL_ACCESS, &k)) {
                RegDeleteValueA(k, name);
                RegCloseKey(k);
            }
        } else if (*sub)
            delete_tree(root, sub);
    }
}

/* UpdateInis lines: file, section, old line, new line: "key=value" lines;
 * the old one is removed (a value of * matches any), the new one set */
static void inis_section(struct inf *in, const char *sect)
{
    struct isect *s = section(in, sect);
    char file[260], path[260], sec[260], old[260], nw[260], cur[260];
    for (int i = 0; s && i < s->n; i++) {
        struct iline *l = &in->l[s->first + i];
        field(in, l->val, 0, file, sizeof file);
        field(in, l->val, 1, sec, sizeof sec);
        field(in, l->val, 2, old, sizeof old);
        field(in, l->val, 3, nw, sizeof nw);
        if (!*file || !*sec)
            continue;
        int abs = 0;
        for (char *p = file; *p; p++)
            abs |= *p == '\\' || *p == ':';
        if (abs)
            strncpy_(path, file, sizeof path);
        else
            join(path, sizeof path, ldd_path(10) ? ldd_path(10) : "C:\\WINDOWS", file);
        char *eq = old;
        if (*old) {
            while (*eq && *eq != '=')
                eq++;
            if (*eq) {
                *eq++ = 0;
                char *key = trim(old), *val = trim(eq);
                GetPrivateProfileStringA(sec, key, "", cur, sizeof cur, path);
                if (cur[0] && (!strcmp_(val, "*") || ieq(val, cur)))
                    WritePrivateProfileStringA(sec, key, 0, path);
            }
        }
        if (*nw) {
            eq = nw;
            while (*eq && *eq != '=')
                eq++;
            if (*eq) {
                *eq++ = 0;
                WritePrivateProfileStringA(sec, trim(nw), trim(eq), path);
                trace("SETUPX: %s [%s] updated", path, sec);
            } else
                w16_log("SETUPX: UpdateInis line \"%s\" without a key not handled", nw);
        }
    }
}

/* each section that the install section's directive lists */
static int each(struct inf *in, struct isect *is, const char *dir, int (*fn)(struct inf *, const char *),
                void (*vfn)(struct inf *, const char *))
{
    char name[260];
    int rc = OK;
    for (int i = 0; i < is->n; i++) {
        struct iline *l = &in->l[is->first + i];
        if (!l->key || !ieq(l->key, dir))
            continue;
        int nf = nfields(l->val);
        for (int k = 0; k < nf; k++)
            if (field(in, l->val, k, name, sizeof name) && *name) {
                if (fn) {
                    int r = fn(in, name);
                    if (r && !rc)
                        rc = r;
                } else
                    vfn(in, name);
            }
    }
    return rc;
}

static int has(struct isect *is, struct inf *in, const char *dir)
{
    for (int i = 0; i < is->n; i++)
        if (in->l[is->first + i].key && ieq(in->l[is->first + i].key, dir))
            return 1;
    return 0;
}

static int gen_install(struct inf *in, const char *sect, u16 flags)
{
    struct isect *is = section(in, sect);
    if (!is)
        return ERR_IP_SECT_NOT_FOUND;
    int rc = OK;
    if (flags & GI_FILES) {
        rc = each(in, is, "CopyFiles", copy_section, 0);
        each(in, is, "RenFiles", ren_section, 0);
        each(in, is, "DelFiles", del_section, 0);
    }
    if (flags & GI_INI)
        each(in, is, "UpdateInis", 0, inis_section);
    if (flags & GI_REG) {
        each(in, is, "DelReg", 0, delreg_section);
        each(in, is, "AddReg", 0, addreg_section);
    }
    static const struct { u16 flag; const char *dir; } skipped[] = {
        { GI_INI, "UpdateIniFields" }, { GI_INI2REG, "Ini2Reg" }, { GI_CFGAUTO, "UpdateCfgSys" },
        { GI_CFGAUTO, "UpdateAutoBat" }, { GI_LOGCONFIG, "LogConfig" },
    };
    for (u32 i = 0; i < sizeof skipped / sizeof skipped[0]; i++)
        if ((flags & skipped[i].flag) && has(is, in, skipped[i].dir))
            w16_log("SETUPX: [%s] %s is not handled", sect, skipped[i].dir);
    return rc;
}

/* ----------------------------------------------------------- entries */

/* IpOpen(file, LPHINF): RETERR */
static u32 IpOpen16(struct w16frame *f)
{
    const char *name = P(f, 4);
    u16 *ph = (u16 *)P(f, 0);
    if (!name || !*name || !ph)
        return ERR_IP_INVALID_FILENAME;
    int i = 0;
    while (i < MAXINF && infs[i].used)
        i++;
    if (i == MAXINF)
        return ERR_IP_OUT_OF_HANDLES;
    char path[260];
    strncpy_(path, name, sizeof path);
    if (!file_exists(path)) {          /* a bare name: the INF directory */
        int bare = 1;
        for (const char *p = name; *p; p++)
            bare &= *p != '\\' && *p != ':';
        if (bare && ldd_path(17))
            join(path, sizeof path, ldd_path(17), name);
    }
    memset(&infs[i], 0, sizeof infs[i]);
    int rc = inf_load(&infs[i], path);
    trace("SETUPX: IpOpen %s%s", path, rc ? " failed" : "");
    if (rc)
        return (u32)rc;
    infs[i].used = 1;
    *ph = (u16)(i + 1);
    return OK;
}

static u32 IpClose16(struct w16frame *f)
{
    struct inf *in = inf_of(A(f, 0));
    if (!in)
        return ERR_IP_INVALID_HINF;
    mem_free(in->text);
    mem_free(in->l);
    mem_free(in->s);
    memset(in, 0, sizeof *in);
    return OK;
}

/* IpGetProfileString(hinf, section, key, buffer, size): the line's
 * fields, substituted and unquoted, joined by commas */
static u32 IpGetProfileString16(struct w16frame *f)
{
    struct inf *in = inf_of(A(f, 14));
    const char *sect = P(f, 10), *key = P(f, 6);
    char *buf = P(f, 2);
    u16 size = A(f, 0);
    if (!in)
        return ERR_IP_INVALID_HINF;
    if (!section(in, sect))
        return ERR_IP_SECT_NOT_FOUND;
    struct iline *l = key ? line_of(in, sect, key) : 0;
    if (!l)
        return ERR_IP_LINE_NOT_FOUND;
    char out[1024], v[520];
    u32 o = 0;
    int nf = nfields(l->val);
    for (int i = 0; i < nf; i++) {
        field(in, l->val, i, v, sizeof v);
        if (i && o + 1 < sizeof out)
            out[o++] = ',';
        for (char *p = v; *p && o + 1 < sizeof out; p++)
            out[o++] = *p;
    }
    out[o] = 0;
    trace("SETUPX: IpGetProfileString %s = %s", key, out);
    if (buf && size)
        strncpy_(buf, out, size);
    return OK;
}

static u32 CtlGetLddPath16(struct w16frame *f)      /* (ldid, path) */
{
    char *out = P(f, 0);
    const char *p = ldd_path(A(f, 4));
    if (!p)
        return ERR_VCP_LDDUNINIT;
    if (out)
        strncpy_(out, p, 260);
    return OK;
}

static u32 CtlSetLddPath16(struct w16frame *f)      /* (ldid, path) */
{
    const char *p = P(f, 0);
    trace("SETUPX: CtlSetLddPath %s%s", p, "");
    return (u32)ldd_set(A(f, 4), p);
}

/* suErrorToIds(value, class): the string resource for an error; we have
 * none (0) */
static u32 suErrorToIds16(struct w16frame *f)
{
    if (w16_trace)
        w16_log("SETUPX: suErrorToIds %u %u", A(f, 2), A(f, 0));
    return 0;
}

/* GenInstall(hinf, section, flags) */
static u32 GenInstall16(struct w16frame *f)
{
    struct inf *in = inf_of(A(f, 6));
    const char *sect = P(f, 2);
    if (!in)
        return ERR_IP_INVALID_HINF;
    if (w16_trace)
        w16_log("SETUPX: GenInstall [%s] %x", sect ? sect : "", A(f, 0));
    int rc = gen_install(in, sect, A(f, 0));
    if (rc)
        w16_log("SETUPX: GenInstall [%s]: %u", sect ? sect : "", rc);
    return (u32)rc;
}

/* GenFormStrWithoutPlaceHolders(destination, source, hinf) */
static u32 GenFormStr16(struct w16frame *f)
{
    struct inf *in = inf_of(A(f, 0));
    char *d = P(f, 6);
    const char *s = P(f, 2);
    if (!d || !s)
        return 0;
    char out[1024];
    if (in)
        subst(in, s, out, sizeof out);
    else
        strncpy_(out, s, sizeof out);
    memcpy(d, out, strlen(out) + 1);
    return 0;
}

/* VcpOpen(callback, lParam) */
static u32 VcpOpen16(struct w16frame *f)
{
    (void)f;
    if (vcp_open)
        return ERR_VCP_BUSY;
    vcp_open = 1;
    nq = 0;
    trace("SETUPX: VcpOpen%s%s", 0, 0);
    return OK;
}

/* VcpClose(flags, backup directory): the queued work that flags asks for
 * (copies, deletions, renames) is done, the rest dropped */
static u32 VcpClose16(struct w16frame *f)
{
    u16 fl = A(f, 4);
    if (!vcp_open)
        return ERR_VCP_NOTOPEN;
    vcp_open = 0;
    int rc = OK;
    for (int i = 0; i < nq; i++) {
        const struct qent *q = &queue[i];
        if ((q->op == Q_COPY && !(fl & VCPFL_COPY)) || (q->op == Q_DEL && !(fl & VCPFL_DELETE)) ||
            (q->op == Q_REN && !(fl & VCPFL_RENAME)))
            continue;
        int r = do_q(q);
        if (r && !rc)
            rc = r;
    }
    if (w16_trace)
        w16_log("SETUPX: VcpClose %x: %d queued, %u", fl, nq, rc);
    nq = 0;
    return (u32)rc;
}

/* vcpUICallbackProc(object, message, wParam, lParam, lParamRef): the
 * default user interface of the copy queue; we show none (VCPN_OK) */
static u32 vcpUICallbackProc16(struct w16frame *f)
{
    (void)f;
    return 0;
}

static const struct w16entry setupx_e[] = {
    { 2, 8, "IpOpen", IpOpen16, 0 },
    { 4, 2, "IpClose", IpClose16, 0 },
    { 38, 6, "CtlGetLddPath", CtlGetLddPath16, 0 },
    { 61, 4, "suErrorToIds", suErrorToIds16, 0 },
    { 101, 8, "GenInstall", GenInstall16, 0 },
    { 103, 10, "GenFormStrWithoutPlaceHolders", GenFormStr16, 0 },
    { 200, 8, "VcpOpen", VcpOpen16, 0 },
    { 201, 6, "VcpClose", VcpClose16, 0 },
    { 210, 16, "IpGetProfileString", IpGetProfileString16, 0 },
    { 213, 16, "vcpUICallbackProc", vcpUICallbackProc16, 0 },
    { 508, 6, "CtlSetLddPath", CtlSetLddPath16, 0 },
};
const struct w16builtin w16_setupx = { "SETUPX", setupx_e, sizeof setupx_e / sizeof setupx_e[0] };
