/* SPDX-License-Identifier: GPL-2.0-or-later
 * Driver installation from Windows 95/98 INF files (see install.h).
 *
 * What a Windows 98 device install leaves behind, done the same way:
 *   HKLM\Enum\<enumerator>\<device>\0000   Class, Driver=<Class>\NNNN,
 *                                          HardwareID, DeviceDesc, Mfg
 *   HKLM\System\CurrentControlSet\Services\Class\<Class>\NNNN
 *                                          the driver key, "HKR" in the INF:
 *                                          DevLoader, Driver, ... from AddReg
 *   files from CopyFiles, lines from UpdateInis (SYSTEM.INI device=),
 *   the INF itself as INF\OEMn.INF.
 * The registry is the one the kernel has (common/regstore.h): under
 * win98rw the live one, so CONFIGMG finds a device node's driver through
 * these keys at the next boot, as SYSTEM.DAT. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#ifdef _WIN32
#include <direct.h>
#define MKDIR(p) _mkdir(p)
#else
#include <sys/stat.h>
#include <dirent.h>
#define MKDIR(p) mkdir(p, 0777)
#endif
#include "install.h"
#include "szdd.h"
#include "dosedit.h"
#include "../../common/reg.h"
#include "../../common/stdvga.h"
#include "../../common/dispdrv.h"
#include "../../common/ini.h"
#include "../../common/regstore.h"

void *cfg_alloc(uint32_t n) { return malloc(n ? n : 1); }
void cfg_free(void *p) { free(p); }

#define CLASS_KEY "System\\CurrentControlSet\\Services\\Class"

static int ieq(const char *a, const char *b) { return cfg_stricmp(a, b) == 0; }

static void say(struct drv_ctx *c, const char *fmt, const char *a, const char *b)
{
    if (!c->quiet) {
        printf(fmt, a, b ? b : "");
        printf("\n");
    }
}

/* ------------------------------------------------------------ files */

char *drv_read_file(const char *path, unsigned long *len)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return 0;
    unsigned long cap = 4096, n = 0;
    char *b = malloc(cap + 1);
    for (;;) {
        if (n == cap) {
            cap *= 2;
            b = realloc(b, cap + 1);
        }
        size_t got = fread(b + n, 1, cap - n, f);
        if (!got)
            break;
        n += got;
    }
    fclose(f);
    b[n] = 0;
    *len = n;
    return b;
}

int drv_write_file(const char *path, const char *data, unsigned long len)
{
    FILE *f = fopen(path, "wb");
    if (!f)
        return -1;
    int ok = fwrite(data, 1, len, f) == len;
    return fclose(f) == 0 && ok ? 0 : -1;
}

static int exists(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (f)
        fclose(f);
    return f != 0;
}

/* Path separators of the INF ('\') become this system's. */
static void fixsep(struct drv_ctx *c, char *p)
{
    for (; *p; p++)
        if (*p == '\\' || *p == '/')
            *p = c->sep;
}

/* Creates the directories of a file's path. */
static void mkdirs(struct drv_ctx *c, const char *path)
{
    char tmp[260];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 1; *p; p++)
        if (*p == c->sep && p[-1] != ':') {
            *p = 0;
            MKDIR(tmp);
            *p = c->sep;
        }
}

/* --------------------------------------------------- directory ids */

static const char *sub_of(int id)
{
    switch (id) {
    case 10: case 25: case 26: case 28: return "";
    case 11: return "SYSTEM";
    case 12: return "SYSTEM\\IOSUBSYS";
    case 13: return "COMMAND";
    case 17: return "INF";
    case 18: return "HELP";
    case 20: return "FONTS";
    case 21: return "SYSTEM\\VIEWERS";
    case 22: return "SYSTEM\\VMM32";
    case 23: return "SYSTEM\\COLOR";
    }
    return 0;
}

/* %NN% in INF text: a path without a trailing separator */
static const char *dirid(int id, void *ctx)
{
    struct drv_ctx *c = ctx;
    static int slot;
    char *b = c->dirbuf[slot++ & 7];
    size_t wl = strlen(c->windir);
    if (id == 24 || id == 30 || id == 31) {     /* root of the drive */
        if (wl >= 2 && c->windir[1] == ':')
            snprintf(b, 260, "%.2s", c->windir);
        else
            snprintf(b, 260, "%.*s", (int)(wl ? wl - 1 : 0), c->windir);
        return b;
    }
    if (id == 1) {
        if (!c->inf)
            return 0;
        size_t n = strlen(c->inf->dir);
        snprintf(b, 260, "%.*s", (int)(n ? n - 1 : 0), c->inf->dir);
        return b;
    }
    const char *s = sub_of(id);
    if (!s)
        return 0;
    if (*s)
        snprintf(b, 260, "%s%s", c->windir, s);
    else
        snprintf(b, 260, "%.*s", (int)(wl ? wl - 1 : 0), c->windir);
    fixsep(c, b);
    return b;
}

/* Loads an INF; %01% is its own directory while it is parsed. */
static struct inf *load_inf(struct drv_ctx *c, const char *inf_path)
{
    struct inf tmp, *save = c->inf;
    memset(&tmp, 0, sizeof tmp);
    const char *sl = strrchr(inf_path, '\\'), *sl2 = strrchr(inf_path, '/');
    if (sl2 > sl)
        sl = sl2;
    char dir[260] = "";
    if (sl)
        snprintf(dir, sizeof dir, "%.*s", (int)(sl - inf_path + 1), inf_path);
    tmp.dir = dir;
    c->inf = &tmp;
    struct inf *inf = inf_load(inf_path, dirid, c);
    c->inf = save;
    return inf;
}

struct inf *drv_open(struct drv_ctx *c, const char *inf_path)
{
    if (!c->sep) {
#ifdef _WIN32
        c->sep = '\\';
#else
        c->sep = '/';
#endif
    }
    c->inf = load_inf(c, inf_path);
    return c->inf;
}

/* ------------------------------------------------------------ models */

struct drv_model *drv_models(struct inf *inf, int *n)
{
    struct drv_model *m = 0;
    int cnt = 0;
    struct inf_sect *mf = inf_section(inf, "Manufacturer");
    for (int i = 0; mf && i < mf->n; i++) {
        struct inf_line *ml = &mf->l[i];
        if (!ml->nf)
            continue;
        const char *mfg = ml->key ? ml->key : ml->f[0];
        struct inf_sect *ms = inf_section(inf, ml->f[0]);
        for (int j = 0; ms && j < ms->n; j++) {
            struct inf_line *l = &ms->l[j];
            if (!l->key || l->nf < 1)
                continue;
            m = realloc(m, (size_t)(cnt + 1) * sizeof *m);
            m[cnt].mfg = mfg;
            m[cnt].desc = l->key;
            m[cnt].section = l->f[0];
            m[cnt].ids = (const char *const *)l->f + 1;
            m[cnt].nids = l->nf - 1;
            cnt++;
        }
    }
    *n = cnt;
    return m;
}

const struct drv_model *drv_find(struct drv_model *m, int n, const char *hwid)
{
    if (!hwid)
        return n == 1 ? &m[0] : 0;
    for (int i = 0; i < n; i++)
        for (int k = 0; k < m[i].nids; k++)
            if (ieq(m[i].ids[k], hwid))
                return &m[i];
    return 0;
}

/* ------------------------------------------------------------ registry */

int drv_reg_load(const char *windir) { return regstore_load(windir); }
int drv_reg_save(const char *windir) { return regstore_save(windir); }

static struct rkey *root_key(const char *r, struct rkey *hkr)
{
    if (ieq(r, "HKR")) return hkr;
    if (ieq(r, "HKLM")) return reg_predef(HKEY_LOCAL_MACHINE);
    if (ieq(r, "HKCU")) return reg_predef(HKEY_CURRENT_USER);
    if (ieq(r, "HKCR")) return reg_predef(HKEY_CLASSES_ROOT);
    if (ieq(r, "HKU")) return reg_predef(HKEY_USERS);
    return 0;
}

static unsigned long num(const char *s) { return strtoul(s, 0, 0); }

static void add_reg(struct drv_ctx *c, const char *sect, struct rkey *hkr)
{
    struct inf_sect *s = inf_section(c->inf, sect);
    if (!s) {
        say(c, "  AddReg section [%s] not found", sect, 0);
        return;
    }
    for (int i = 0; i < s->n; i++) {
        struct inf_line *l = &s->l[i];
        if (l->nf < 1)
            continue;
        struct rkey *k = root_key(l->f[0], hkr);
        if (!k) {
            say(c, "  AddReg: unknown root in \"%s\"", l->raw, 0);
            continue;
        }
        k = reg_open(k, l->nf > 1 ? l->f[1] : "", 1);
        const char *name = l->nf > 2 ? l->f[2] : 0;
        unsigned long fl = l->nf > 3 && *l->f[3] ? num(l->f[3]) : 0;
        int nv = l->nf > 4 ? l->nf - 4 : 0;
        if (!name || (!*name && !nv && !fl))
            continue;                           /* key only */
        if (fl & 4) {                           /* FLG_ADDREG_DELVAL */
            reg_delete_value(k, name);
            continue;
        }
        if ((fl & 2) && reg_value(k, name))     /* FLG_ADDREG_NOCLOBBER */
            continue;
        unsigned long type = fl & 0xFFFF0001;
        if (type == 0x10001 || type == 1 || type == 0x20001) {
            /* DWORD (NT style) or binary: bytes, or one number */
            unsigned char *b = malloc((size_t)nv * 4 + 4);
            int n = 0;
            if (type == 0x10001 && nv == 1) {
                unsigned long v = num(l->f[4]);
                for (int j = 0; j < 4; j++)
                    b[n++] = (unsigned char)(v >> (8 * j));
            } else
                for (int j = 0; j < nv; j++)
                    b[n++] = (unsigned char)strtoul(l->f[4 + j], 0, 16);
            reg_set(k, name, type == 0x10001 ? REG_DWORD : type == 0x20001 ? REG_NONE : REG_BINARY, b, (uint32_t)n);
            free(b);
        } else if (type == 0x10000) {           /* MULTI_SZ: fields joined */
            size_t n = 1;
            for (int j = 0; j < nv; j++)
                n += strlen(l->f[4 + j]) + 1;
            char *b = calloc(1, n + 1), *p = b;
            for (int j = 0; j < nv; j++) {
                strcpy(p, l->f[4 + j]);
                p += strlen(p) + 1;
            }
            reg_set(k, name, REG_MULTI_SZ, b, (uint32_t)(p - b + 1));
            free(b);
        } else
            reg_set(k, name, type == 0x20000 ? REG_EXPAND_SZ : REG_SZ,
                    nv ? l->f[4] : "", (uint32_t)strlen(nv ? l->f[4] : "") + 1);
    }
}

/* The keys an install is writing (its driver key and Enum key): a DelReg
 * line that names one of them or a key above them (OPTi's INFs delete
 * whole Class and Enum branches of older installs) leaves them alone. */
static struct rkey *g_keep[2];

static int holds_kept(struct rkey *k)
{
    for (int i = 0; i < 2; i++)
        for (struct rkey *x = g_keep[i]; x; x = x->parent)
            if (x == k)
                return 1;
    return 0;
}

static void del_reg(struct drv_ctx *c, const char *sect, struct rkey *hkr)
{
    struct inf_sect *s = inf_section(c->inf, sect);
    for (int i = 0; s && i < s->n; i++) {
        struct inf_line *l = &s->l[i];
        struct rkey *k = l->nf ? root_key(l->f[0], hkr) : 0;
        if (!k)
            continue;
        k = reg_open(k, l->nf > 1 ? l->f[1] : "", 0);
        if (!k)
            continue;
        if (l->nf > 2)
            reg_delete_value(k, l->f[2]);
        else if (k != hkr && !holds_kept(k))
            reg_delete_key(k);
    }
}

/* ------------------------------------------------------------ files */

/* Destination directory of a file section (with a trailing separator). */
static void dest_dir(struct drv_ctx *c, const char *sect, char *out, size_t cap)
{
    struct inf_sect *d = inf_section(c->inf, "DestinationDirs");
    struct inf_line *hit = 0;
    for (int i = 0; d && i < d->n; i++)
        if (d->l[i].key && ieq(d->l[i].key, sect))
            hit = &d->l[i];
    for (int i = 0; d && !hit && i < d->n; i++)
        if (d->l[i].key && ieq(d->l[i].key, "DefaultDestDir"))
            hit = &d->l[i];
    int id = hit && hit->nf ? atoi(hit->f[0]) : 11;
    const char *p = dirid(id, c);
    if (id == -1 && hit && hit->nf > 1)
        snprintf(out, cap, "%s", hit->f[1]);
    else if (hit && hit->nf > 1 && *hit->f[1])
        snprintf(out, cap, "%s%c%s", p ? p : "", c->sep, hit->f[1]);
    else
        snprintf(out, cap, "%s", p ? p : "");
    size_t n = strlen(out);
    if (n && out[n - 1] != '\\' && out[n - 1] != '/' && n + 1 < cap) {
        out[n] = c->sep;
        out[n + 1] = 0;
    }
    fixsep(c, out);
}

/* Try the original name and its COMPRESS spelling in this directory
 * before falling back to a flattened package. */
static int source_in(struct drv_ctx *c, const char *dir, const char *name, const char *packed, char *out, size_t cap)
{
    for (int pass = 0; pass < 2; pass++) {
        const char *file = pass ? packed : name;
        if ((size_t)snprintf(out, cap, "%s%s", dir, file) >= cap)
            continue;
        fixsep(c, out);
        if (exists(out))
            return 1;
#ifndef _WIN32
        /* The build host may have VBE.vxd for vbe.vxd. */
        DIR *d = opendir(*dir ? dir : ".");
        struct dirent *e;
        while (d && (e = readdir(d)))
            if (ieq(e->d_name, file)) {
                int n = snprintf(out, cap, "%s%s", dir, e->d_name);
                closedir(d);
                return n >= 0 && (size_t)n < cap;
            }
        if (d)
            closedir(d);
#endif
    }
    return 0;
}

static struct inf_line *source_line(struct inf *inf, const char *section, const char *key)
{
    struct inf_sect *s = inf_section(inf, section);
    for (int i = 0; s && i < s->n; i++)
        if (s->l[i].key && ieq(s->l[i].key, key))
            return &s->l[i];
    return NULL;
}

/* Both paths are relative, including a disk path starting with '\'. */
static const char *source_path(const char *p)
{
    if (*p == '.' && (p[1] == '\\' || p[1] == '/'))
        p++;
    while (*p == '\\' || *p == '/')
        p++;
    return p;
}

static int find_source(struct drv_ctx *c, const char *name, const char *packed, char *out, size_t cap)
{
    /* SourceDisksFiles names the uncompressed file even on a disk
     * containing only FOO.DR_. Its subdirectory is below the disk path. */
    struct inf_line *f = source_line(c->inf, "SourceDisksFiles", name);
    if (!f)
        f = source_line(c->inf, "SourceDisksFiles", packed);
    struct inf_line *d = f && f->nf ? source_line(c->inf, "SourceDisksNames", f->f[0]) : NULL;
    const char *disk = d && d->nf > 3 ? source_path(d->f[3]) : "";
    const char *sub = f && f->nf > 1 ? source_path(f->f[1]) : "";
    const char *root = c->inf->dir;
    char dir[300];
    if (*disk) {
        int n = snprintf(dir, sizeof dir, "%s%s\\%s%s", root, disk, sub, *sub ? "\\" : "");
        if (n >= 0 && (size_t)n < sizeof dir) {
            fixsep(c, dir);
            if (source_in(c, dir, name, packed, out, cap))
                return 1;
        }
    }
    if (*sub) {
        int n = snprintf(dir, sizeof dir, "%s%s\\", root, sub);
        if (n >= 0 && (size_t)n < sizeof dir) {
            fixsep(c, dir);
            if (source_in(c, dir, name, packed, out, cap))
                return 1;
        }
    }
    return source_in(c, root, name, packed, out, cap);
}

/* The name COMPRESS gives a file: the extension's last letter becomes
 * '_' (FOO.DRV -> FOO.DR_, FOO.DL -> FOO.DL_, FOO -> FOO._). */
static void packed_name(const char *name, char *out, size_t cap)
{
    const char *dot = strrchr(name, '.');
    size_t n = strlen(name);
    if (!dot)
        snprintf(out, cap, "%s._", name);
    else if (n - (size_t)(dot - name) - 1 < 3)
        snprintf(out, cap, "%s_", name);
    else
        snprintf(out, cap, "%.*s_", (int)(n - 1), name);
}

/* Microsoft's Visual C++ runtime DLLs: win98rw does not have its own,
 * they come from the installers on a system disk made with VCREDIST=1
 * (docs/VCREDIST.md). A driver file that imports one gets a note when the
 * DLL is not in the system folder yet. */
static const struct { const char *dll, *from; } vc_runtime[] = {
    { "MFC42.DLL", "VC6\\VC6RED.EXE" },
    { "MSVCP60.DLL", "VC6\\VC6RED.EXE" },
    { "MSVCIRT.DLL", "VC6\\VC6RED.EXE" },
    { "ATL.DLL", "VC6\\VC6RED.EXE" },
    { "OLEPRO32.DLL", "VC6\\VC6RED.EXE" },
    { "MSVCR80.DLL", "VC2005\\VCREDIST.EXE" },
    { "MSVCP80.DLL", "VC2005\\VCREDIST.EXE" },
    { "MFC80.DLL", "VC2005\\VCREDIST.EXE" },
    { "ATL80.DLL", "VC2005\\VCREDIST.EXE" },
};

static unsigned rd16(const unsigned char *p) { return p[0] | (unsigned)p[1] << 8; }
static unsigned long rd32(const unsigned char *p) { return rd16(p) | (unsigned long)rd16(p + 2) << 16; }

/* the file offset of an RVA of a PE image, 0 if it is in no section */
static unsigned long pe_off(const unsigned char *d, unsigned long len, unsigned long pe, unsigned long rva)
{
    unsigned n = rd16(d + pe + 6), opt = rd16(d + pe + 20);
    unsigned long sec = pe + 24 + opt;
    for (unsigned i = 0; i < n && sec + 40 * (i + 1) <= len; i++) {
        const unsigned char *h = d + sec + 40 * i;
        unsigned long va = rd32(h + 12), vs = rd32(h + 8), rs = rd32(h + 16), ro = rd32(h + 20);
        if (vs < rs)
            vs = rs;
        if (rva >= va && rva < va + vs && rva - va < rs)
            return ro + (rva - va);
    }
    return 0;
}

static int in_system(struct drv_ctx *c, const char *dll)
{
    char p[300];
    snprintf(p, sizeof p, "%sSYSTEM%c%s", c->windir, c->sep, dll);
    if (exists(p))
        return 1;
    for (char *q = p + strlen(c->windir) + 7; *q; q++)
        *q = (char)tolower((unsigned char)*q);
    if (exists(p))
        return 1;
    snprintf(p, sizeof p, "%s%s", c->windir, dll);
    return exists(p);
}

static void check_runtime(struct drv_ctx *c, const char *name, const unsigned char *d, unsigned long len)
{
    if (len < 24 + 0x68 || d[0] != 'M' || d[1] != 'Z')
        return;
    unsigned long pe = rd32(d + 0x3C);
    if (pe > len - 24 - 0x68 || memcmp(d + pe, "PE\0\0", 4) || rd16(d + pe + 24) != 0x10B)
        return;
    if (rd16(d + pe + 20) < 0x68 || rd32(d + pe + 24 + 92) < 2)
        return;                                 /* no import directory */
    unsigned long imp = pe_off(d, len, pe, rd32(d + pe + 24 + 104));
    for (int k = 0; imp && k < 64 && imp + 20 * (k + 1) <= len; k++) {
        const unsigned char *e = d + imp + 20 * k;
        unsigned long nm = rd32(e + 12);
        if (!nm)
            break;
        unsigned long no = pe_off(d, len, pe, nm);
        if (!no || no >= len)
            continue;
        char dll[32];
        size_t i = 0;
        while (i < sizeof dll - 1 && no + i < len && d[no + i])
            dll[i] = (char)d[no + i], i++;
        dll[i] = 0;
        for (unsigned r = 0; r < sizeof vc_runtime / sizeof vc_runtime[0]; r++)
            if (ieq(dll, vc_runtime[r].dll) && !(c->rt_noted & 1u << r) && !in_system(c, vc_runtime[r].dll)) {
                c->rt_noted |= 1u << r;
                char what[120];
                snprintf(what, sizeof what, "%s (Microsoft Visual C++ runtime)", vc_runtime[r].dll);
                say(c, "  %s needs %s", name, what);
                say(c, "    install C:\\VCREDIST\\%s from a system disk made with VCREDIST=1", vc_runtime[r].from, 0);
                c->runtime_missing++;
            }
    }
}

static void copy_one(struct drv_ctx *c, const char *dir, const char *dst, const char *src)
{
    char from[300], to[300];
    snprintf(to, sizeof to, "%s%s", dir, dst);
    const char *sname = src && *src ? src : dst;
    char packed[100];
    packed_name(sname, packed, sizeof packed);
    if (!find_source(c, sname, packed, from, sizeof from)) {
        if (exists(to))
            say(c, "  %s: already there", dst, 0);
        else {
            say(c, "  %s: source file not found", sname, 0);
            c->missing++;
        }
        return;
    }
    unsigned long len;
    char *data = drv_read_file(from, &len);
    if (data && szdd_is((const unsigned char *)data, len)) {   /* expanded as it is copied */
        unsigned char *x;
        unsigned long xn;
        if (szdd_expand((const unsigned char *)data, len, &x, &xn)) {
            say(c, "  %s: damaged compressed file", from, 0);
            free(data);
            c->missing++;
            return;
        }
        free(data);
        data = (char *)x;
        len = xn;
    }
    mkdirs(c, to);
    if (!data || drv_write_file(to, data, len)) {
        say(c, "  %s: cannot copy to %s", dst, to);
        c->missing++;
    } else {
        say(c, "  %s -> %s", dst, to);
        c->copied++;
        check_runtime(c, dst, (const unsigned char *)data, len);
    }
    free(data);
}

static void copy_files(struct drv_ctx *c, const char *sect)
{
    char dir[300];
    if (sect[0] == '@') {                       /* a single file */
        dest_dir(c, "DefaultDestDir", dir, sizeof dir);
        copy_one(c, dir, sect + 1, 0);
        return;
    }
    struct inf_sect *s = inf_section(c->inf, sect);
    if (!s) {
        say(c, "  CopyFiles section [%s] not found", sect, 0);
        return;
    }
    dest_dir(c, sect, dir, sizeof dir);
    for (int i = 0; i < s->n; i++) {
        struct inf_line *l = &s->l[i];
        const char *dst = l->key ? l->key : l->nf ? l->f[0] : 0;
        if (!dst || !*dst)
            continue;
        const char *src = l->key ? (l->nf ? l->f[0] : 0) : (l->nf > 1 ? l->f[1] : 0);
        copy_one(c, dir, dst, src);
    }
}

static void del_files(struct drv_ctx *c, const char *sect)
{
    char dir[300], p[300];
    struct inf_sect *s = inf_section(c->inf, sect);
    dest_dir(c, sect, dir, sizeof dir);
    for (int i = 0; s && i < s->n; i++)
        if (s->l[i].nf) {
            snprintf(p, sizeof p, "%s%s", dir, s->l[i].f[0]);
            remove(p);
        }
}

static void ren_files(struct drv_ctx *c, const char *sect)
{
    char dir[300], a[300], b[300];
    struct inf_sect *s = inf_section(c->inf, sect);
    dest_dir(c, sect, dir, sizeof dir);
    for (int i = 0; s && i < s->n; i++) {
        struct inf_line *l = &s->l[i];
        const char *nw = l->key ? l->key : l->nf ? l->f[0] : 0;
        const char *old = l->key ? (l->nf ? l->f[0] : 0) : (l->nf > 1 ? l->f[1] : 0);
        if (!nw || !old)
            continue;
        snprintf(a, sizeof a, "%s%s", dir, old);
        snprintf(b, sizeof b, "%s%s", dir, nw);
        remove(b);
        rename(a, b);
    }
}

/* ------------------------------------------------------------ INI files */

/* An INI file named in an INF: in the Windows directory unless a path is
 * given; DOS names are upper case on the host. */
static void ini_path(struct drv_ctx *c, const char *f, char *path, size_t cap)
{
    if (strchr(f, '\\') || strchr(f, '/') || strchr(f, ':'))
        snprintf(path, cap, "%s", f);
    else
        snprintf(path, cap, "%s%s", c->windir, f);
    fixsep(c, path);
    if (!exists(path)) {
        char *b = strrchr(path, c->sep);
        for (b = b ? b + 1 : path; *b; b++)
            *b = (char)toupper((unsigned char)*b);
    }
}

static void update_inis(struct drv_ctx *c, const char *sect)
{
    struct inf_sect *s = inf_section(c->inf, sect);
    for (int i = 0; s && i < s->n; i++) {
        struct inf_line *l = &s->l[i];
        if (l->nf < 2)
            continue;
        char path[300];
        const char *f = l->f[0];
        ini_path(c, f, path, sizeof path);
        unsigned long len = 0;
        char *t = drv_read_file(path, &len);
        uint32_t nl;
        char *out = ini_update(t ? t : "", (uint32_t)len, l->f[1], l->nf > 2 ? l->f[2] : 0,
                               l->nf > 3 ? l->f[3] : 0, &nl);
        if (out && drv_write_file(path, out, nl) == 0)
            say(c, "  %s [%s] updated", f, l->f[1]);
        else
            say(c, "  %s: cannot write", path, 0);
        free(out);
        free(t);
    }
}

/* UpdateIniFields: ini-file,ini-section,profile-name,old-field,new-field,flags */
static void update_ini_fields(struct drv_ctx *c, const char *sect)
{
    struct inf_sect *s = inf_section(c->inf, sect);
    for (int i = 0; s && i < s->n; i++) {
        struct inf_line *l = &s->l[i];
        if (l->nf < 4)
            continue;
        char path[300];
        ini_path(c, l->f[0], path, sizeof path);
        const char *old = l->nf > 3 && *l->f[3] ? l->f[3] : 0;
        const char *nw = l->nf > 4 && *l->f[4] ? l->f[4] : 0;
        int flags = l->nf > 5 ? (int)strtoul(l->f[5], 0, 0) : 0;
        if (!old && !nw)
            continue;
        if (dos_ini_fields(path, l->f[1], l->f[2], old, nw, flags))
            say(c, "  %s: cannot write", path, 0);
        else
            say(c, "  %s [%s] fields updated", l->f[0], l->f[1]);
    }
}

/* ------------------------------------------------------- DOS start files */

/* AUTOEXEC.BAT and CONFIG.SYS live at the drive root on win98rw.
 * On the host the image root is the parent of the Windows directory,
 * even when the host path has a drive letter. Keep a trailing separator. */
static void boot_root(struct drv_ctx *c, char *out, size_t cap)
{
    const char *w = c->windir;
    if (w[0] && w[1] == ':' && (regstore_live() || strlen(w) <= 3)) {
        snprintf(out, cap, "%.2s%c", w, c->sep);
        return;
    }
    snprintf(out, cap, "%s", w);
    fixsep(c, out);
    size_t n = strlen(out);
    while (n > 1 && out[n - 1] == c->sep)
        out[--n] = 0;
    char *b = strrchr(out, c->sep);
    if (b)
        b[1] = 0;
    else
        snprintf(out, cap, ".%c", c->sep);
}

/* A file in the boot root by its DOS name (upper or lower case on the
 * host); *out is the upper-case path when neither is there. */
static int root_file(struct drv_ctx *c, const char *name, char *out, size_t cap)
{
    char r[260];
    boot_root(c, r, sizeof r);
    for (int cs = 0; cs < 2; cs++) {
        snprintf(out, cap, "%s%s", r, name);
        if (cs)
            for (char *p = out + strlen(r); *p; p++)
                *p = (char)tolower((unsigned char)*p);
        if (exists(out))
            return 1;
    }
    snprintf(out, cap, "%s%s", r, name);
    return 0;
}

/* A section of KEY=a,b,c,d lines as dos_entry; LDID fields become
 * directories (PrefixPath, RemOldPath, the first of TmpDir). */
static int dos_entries(struct drv_ctx *c, struct inf_sect *s, struct dos_entry *e, int cap)
{
    int n = 0;
    for (int i = 0; s && i < s->n && n < cap; i++) {
        struct inf_line *l = &s->l[i];
        if (!l->key)
            continue;
        const char *f[4] = { 0, 0, 0, 0 };
        for (int k = 0; k < 4 && k < l->nf; k++)
            f[k] = l->f[k];
        int ldids = !cfg_stricmp(l->key, "PrefixPath") || !cfg_stricmp(l->key, "RemOldPath") ? 2
                  : !cfg_stricmp(l->key, "TmpDir") ? 1 : 0;
        for (int k = 0; k < ldids; k++)
            if (f[k] && *f[k] && isdigit((unsigned char)*f[k])) {
                const char *d = dirid(atoi(f[k]), c);
                f[k] = d ? d : 0;
            }
        e[n].key = l->key;
        e[n].a = f[0];
        e[n].b = f[1];
        e[n].c = f[2];
        e[n].d = f[3];
        n++;
    }
    return n;
}

static void update_autobat(struct drv_ctx *c, const char *sect)
{
    struct dos_entry e[64];
    char path[300];
    root_file(c, "AUTOEXEC.BAT", path, sizeof path);
    int n = dos_entries(c, inf_section(c->inf, sect), e, 64);
    if (dos_autobat(path, e, n))
        say(c, "  %s: cannot write", path, 0);
    else
        say(c, "  AUTOEXEC.BAT updated", 0, 0);
}

/* CONFIG.SYS: FreeDOS reads FDCONFIG.SYS first, so that one if it is
 * there */
static void update_cfgsys(struct drv_ctx *c, const char *sect)
{
    struct dos_entry e[64];
    char path[300], dosdir[260];
    if (!root_file(c, "FDCONFIG.SYS", path, sizeof path))
        root_file(c, "CONFIG.SYS", path, sizeof path);
    if (regstore_live() && c->windir[0] && c->windir[1] == ':')
        snprintf(dosdir, sizeof dosdir, "%s", c->windir);
    else
        snprintf(dosdir, sizeof dosdir, "C:\\WINDOWS\\");
    int n = dos_entries(c, inf_section(c->inf, sect), e, 64);
    if (dos_cfgsys(path, e, n, dosdir))
        say(c, "  %s: cannot write", path, 0);
    else
        say(c, "  %s updated", strrchr(path, c->sep) ? strrchr(path, c->sep) + 1 : path, 0);
}

/* ------------------------------------------------------------ install */

/* ------------------------------------------------- Include and Needs */

/* A file in a directory, by any case of its name (the host's file system
 * is case-sensitive). dir ends with a separator. */
static int find_in_dir(struct drv_ctx *c, const char *dir, const char *name, char *out, size_t cap)
{
    snprintf(out, cap, "%s%s", dir, name);
    fixsep(c, out);
    if (exists(out))
        return 1;
#ifndef _WIN32
    DIR *d = opendir(*dir ? dir : ".");
    struct dirent *e;
    while (d && (e = readdir(d)))
        if (ieq(e->d_name, name)) {
            snprintf(out, cap, "%s%s", dir, e->d_name);
            closedir(d);
            return 1;
        }
    if (d)
        closedir(d);
#endif
    return 0;
}

/* An INF that Include or AlsoInstall names: next to the INF being
 * installed (a maker's own, such as ATI's), else in the Windows INF
 * directory, where win98rw keeps its own versions of the system INFs
 * drivers name (KS.INF, WDMAUDIO.INF...; tools/drvinst/inf/). Loaded
 * once per install. */
static struct inf *include_inf(struct drv_ctx *c, const char *name)
{
    for (int i = 0; i < c->ninc; i++) {
        const char *b = c->inc[i]->path + strlen(c->inc[i]->dir);
        if (ieq(b, name))
            return c->inc[i];
    }
    if (c->ninc == (int)(sizeof c->inc / sizeof *c->inc))
        return 0;
    char p[300], infdir[300];
    snprintf(infdir, sizeof infdir, "%sINF%c", c->windir, c->sep);
    fixsep(c, infdir);
    if (!find_in_dir(c, c->inf->dir, name, p, sizeof p) && !find_in_dir(c, infdir, name, p, sizeof p)) {
        say(c, "  %s: not found (Include)", name, 0);
        return 0;
    }
    struct inf *inf = load_inf(c, p);
    if (!inf) {
        say(c, "  %s: cannot read", p, 0);
        return 0;
    }
    c->inc[c->ninc++] = inf;
    return inf;
}

static void include_cb(struct drv_ctx *c, const char *name) { include_inf(c, name); }

/* The INF a section of a directive comes from: the one being read, else
 * one it includes (msdv.inf gives ATI's INFs DVCR.UpdateIni). */
static struct inf *owner(struct drv_ctx *c, const char *sect)
{
    if (sect[0] == '@' || inf_section(c->inf, sect))
        return c->inf;
    for (int i = 0; i < c->ninc; i++)
        if (inf_section(c->inc[i], sect))
            return c->inc[i];
    return c->inf;
}

static void free_includes(struct drv_ctx *c)
{
    for (int i = 0; i < c->ninc; i++)
        inf_free(c->inc[i]);
    c->ninc = 0;
    c->ndone = 0;
}

/* Each directive's value lists sections: "CopyFiles = a, b". */
static void each(struct drv_ctx *c, struct inf_sect *is, const char *dir,
                 void (*fn)(struct drv_ctx *, const char *))
{
    for (int i = 0; i < is->n; i++)
        if (is->l[i].key && ieq(is->l[i].key, dir))
            for (int k = 0; k < is->l[i].nf; k++)
                if (*is->l[i].f[k]) {
                    struct inf *save = c->inf;
                    c->inf = owner(c, is->l[i].f[k]);
                    fn(c, is->l[i].f[k]);
                    c->inf = save;
                }
}

static struct rkey *g_hkr;
static void add_reg_cb(struct drv_ctx *c, const char *s) { add_reg(c, s, g_hkr); }
static void del_reg_cb(struct drv_ctx *c, const char *s) { del_reg(c, s, g_hkr); }

static void run_install(struct drv_ctx *c, struct inf_sect *is, int depth);

/* A section of another INF, as Needs and AlsoInstall name it, run as part
 * of this install (HKR is the same driver key); each one once. */
static void run_other(struct drv_ctx *c, struct inf *inf, const char *sect, int depth)
{
    struct inf_sect *s = inf ? inf_section(inf, sect) : 0;
    if (!s) {
        say(c, "  [%s]: not found in the included INFs", sect, 0);
        return;
    }
    for (int i = 0; i < c->ndone; i++)
        if (c->done[i].inf == inf && ieq(c->done[i].sect, sect))
            return;
    if (c->ndone < (int)(sizeof c->done / sizeof *c->done)) {
        c->done[c->ndone].inf = inf;
        c->done[c->ndone].sect = s->name;
        c->ndone++;
    }
    if (depth > 4)
        return;
    struct inf *save = c->inf;
    c->inf = inf;
    say(c, "  [%s] of %s", s->name, inf->path + strlen(inf->dir));
    run_install(c, s, depth + 1);
    c->inf = save;
}

static int g_depth;

/* Needs = section, ...: from the INFs Include named (the first that has it) */
static void needs_cb(struct drv_ctx *c, const char *sect)
{
    struct inf *hit = 0;
    for (int i = 0; i < c->ninc && !hit; i++)
        if (inf_section(c->inc[i], sect))
            hit = c->inc[i];
    run_other(c, hit, sect, g_depth);
}

/* AlsoInstall = section(file.inf), ...: Windows 98 Second Edition's way of
 * saying Include and Needs in one; without "(file)" the INF itself. */
static void also_cb(struct drv_ctx *c, const char *v)
{
    char sect[128], file[128];
    const char *o = strchr(v, '(');
    if (!o) {
        run_other(c, c->inf, v, g_depth);
        return;
    }
    snprintf(sect, sizeof sect, "%.*s", (int)(o - v), v);
    snprintf(file, sizeof file, "%s", o + 1);
    char *e = strchr(file, ')');
    if (e)
        *e = 0;
    for (char *p = sect + strlen(sect); p > sect && (p[-1] == ' ' || p[-1] == '\t');)
        *--p = 0;
    run_other(c, include_inf(c, file), sect, g_depth);
}

static void restart_cb(struct drv_ctx *c, const char *s) { (void)s; c->restart = 1; }

/* An install section's directives. Include first, then what Needs and
 * AlsoInstall name (they come before the section's own work, so its own
 * AddReg wins), then the files, the INI and DOS files and the registry. */
static void run_install(struct drv_ctx *c, struct inf_sect *is, int depth)
{
    each(c, is, "Include", include_cb);
    int save = g_depth;
    g_depth = depth;
    for (int i = 0; i < is->n; i++)     /* not through each(): no owner */
        if (is->l[i].key && (ieq(is->l[i].key, "Needs") || ieq(is->l[i].key, "AlsoInstall")))
            for (int k = 0; k < is->l[i].nf; k++)
                if (*is->l[i].f[k])
                    (ieq(is->l[i].key, "Needs") ? needs_cb : also_cb)(c, is->l[i].f[k]);
    g_depth = save;
    each(c, is, "DelFiles", del_files);
    each(c, is, "RenFiles", ren_files);
    each(c, is, "CopyFiles", copy_files);
    each(c, is, "UpdateInis", update_inis);
    each(c, is, "UpdateIniFields", update_ini_fields);
    each(c, is, "UpdateAutoBat", update_autobat);
    each(c, is, "UpdateCfgSys", update_cfgsys);
    each(c, is, "DelReg", del_reg_cb);
    each(c, is, "AddReg", add_reg_cb);
    for (int i = 0; i < is->n; i++)
        if (is->l[i].key && (ieq(is->l[i].key, "Reboot") || ieq(is->l[i].key, "Restart")))
            restart_cb(c, 0);
    for (int i = 0; i < is->n; i++)
        if (!is->l[i].key && is->l[i].nf == 1 && (ieq(is->l[i].f[0], "Reboot") || ieq(is->l[i].f[0], "Restart")))
            restart_cb(c, 0);
}

/* Enum key of a hardware id: *PNPB003 -> ROOT\*PNPB003\0000,
 * ISAPNP\CTL0031 -> ISAPNP\CTL0031\0000. */
static void enum_path(const char *hwid, char *out, size_t cap)
{
    if (strchr(hwid, '\\'))
        snprintf(out, cap, "Enum\\%s\\0000", hwid);
    else
        snprintf(out, cap, "Enum\\ROOT\\%s\\0000", hwid);
    for (char *p = out + 5; *p; p++)     /* device ids are upper case */
        *p = (char)toupper((unsigned char)*p);
}

/* Copies the INF to INF\OEMn.INF (unless it is there already) */
static void keep_inf(struct drv_ctx *c, char *name, size_t cap)
{
    char infdir[300], p[300];
    snprintf(infdir, sizeof infdir, "%sINF%c", c->windir, c->sep);
    fixsep(c, infdir);
    const char *base = c->inf->path + strlen(c->inf->dir);
    if (!cfg_strnicmp(c->inf->dir, infdir, (uint32_t)strlen(infdir)) && strlen(c->inf->dir) == strlen(infdir)) {
        snprintf(name, cap, "%s", base);
        return;
    }
    unsigned long len;
    char *data = drv_read_file(c->inf->path, &len);
    for (int n = 0; data && n < 1000; n++) {
        snprintf(p, sizeof p, "%sOEM%d.INF", infdir, n);
        unsigned long l2;
        char *other = drv_read_file(p, &l2);
        if (other) {
            int same = l2 == len && !memcmp(other, data, len);
            free(other);
            if (!same)
                continue;
        } else {
            mkdirs(c, p);
            if (drv_write_file(p, data, len))
                break;
        }
        snprintf(name, cap, "OEM%d.INF", n);
        free(data);
        return;
    }
    free(data);
    snprintf(name, cap, "%s", base);
}

/* A legacy ISA device (a ROOT hardware id) with a LogConfig: the
 * resources the kernel gives its node (docs/cleanroom/configmg.md,
 * "Legacy devices from the registry"), as text in the Enum key's
 * "Resources" value: "IO 220-22F,388-38B IRQ 7 DMA 1". The factory
 * default (<section>.FactDef) if the INF has one, else the first choice
 * of each line of its first LogConfig section, as Windows 98 does
 * without a conflict. A value already there (set by hand) is kept. */
static void legacy_resources(struct drv_ctx *c, struct rkey *ek, const char *section, const char *hwid)
{
    if (strchr(hwid, '\\') || reg_str(ek, "Resources"))
        return;
    char name[200];
    snprintf(name, sizeof name, "%s.FactDef", section);
    struct inf_sect *ls = inf_section(c->inf, name);
    if (!ls) {
        const char *lc = inf_value(c->inf, section, "LogConfig");
        ls = lc ? inf_section(c->inf, lc) : 0;
    }
    if (!ls)
        return;
    char io[160] = "", irq[16] = "", dma[16] = "", out[220];
    for (int i = 0; i < ls->n; i++) {
        struct inf_line *l = &ls->l[i];
        if (!l->key || !l->nf || !*l->f[0])
            continue;
        const char *v = l->f[0];
        char one[40];
        if (ieq(l->key, "IOConfig")) {
            unsigned long a, b, len;
            const char *at = strchr(v, '@');
            if (at) {                       /* len@min-max%align: the lowest */
                len = strtoul(v, 0, 16);
                a = strtoul(at + 1, 0, 16);
                b = a + len - 1;
            } else {                        /* start-end(mask) */
                a = strtoul(v, 0, 16);
                const char *d = strchr(v, '-');
                b = d ? strtoul(d + 1, 0, 16) : a;
            }
            snprintf(one, sizeof one, "%s%lX-%lX", *io ? "," : "", a, b);
            if (strlen(io) + strlen(one) < sizeof io)
                strcat(io, one);
        } else if (ieq(l->key, "IRQConfig") && !*irq) {
            const char *n = v[0] == 'S' || v[0] == 's' ? strchr(v, ':') : 0;
            snprintf(irq, sizeof irq, "%lu", strtoul(n ? n + 1 : v, 0, 10));
        } else if (ieq(l->key, "DMAConfig") && strlen(dma) < 8) {
            const char *n = strchr(v, ':');
            snprintf(one, sizeof one, "%s%lu", *dma ? "," : "", strtoul(n ? n + 1 : v, 0, 10));
            strcat(dma, one);
        }
    }
    snprintf(out, sizeof out, "IO %s%s%s%s%s", io, *irq ? " IRQ " : "", irq, *dma ? " DMA " : "", dma);
    if (*io) {
        reg_set_str(ek, "Resources", out);
        say(c, "  resources of %s: %s", hwid, out);
    }
}

const char *drv_install(struct drv_ctx *c, const struct drv_model *m, const char *hwid,
                        char *key, int keycap)
{
    struct inf *inf = c->inf;
    const char *cls = inf_value(inf, "Version", "Class");
    if (!cls || !*cls)
        return "the INF has no Class in [Version]";
    if (!hwid)
        hwid = m->nids ? m->ids[0] : 0;
    if (!hwid || !*hwid)
        return "the model has no hardware id";
    struct inf_sect *is = inf_section(inf, m->section);
    if (!is)
        return "install section not found";
    if (drv_reg_load(c->windir) < 0)
        say(c, "Warning: part of the registry could not be read", 0, 0);

    /* Enum key and driver key (an earlier install of the device is reused) */
    char ep[240];
    if (c->instance && *c->instance)            /* the device's own node */
        snprintf(ep, sizeof ep, "Enum\\%s", c->instance);
    else
        enum_path(hwid, ep, sizeof ep);
    struct rkey *hklm = reg_predef(HKEY_LOCAL_MACHINE);
    struct rkey *ek = reg_open(hklm, ep, 1);
    const char *drv = reg_str(ek, "Driver");
    char dk[120];
    if (drv && !cfg_strnicmp(drv, cls, (uint32_t)strlen(cls)) && drv[strlen(cls)] == '\\')
        snprintf(dk, sizeof dk, "%s", drv);
    else {
        struct rkey *ck = reg_open(reg_open(hklm, CLASS_KEY, 1), cls, 1);
        for (int n = 0; n < 10000; n++) {
            char nn[8];
            snprintf(nn, sizeof nn, "%04d", n);
            if (!reg_open(ck, nn, 0)) {
                snprintf(dk, sizeof dk, "%s\\%s", cls, nn);
                break;
            }
        }
    }
    char full[200];
    snprintf(full, sizeof full, CLASS_KEY "\\%s", dk);
    /* the kernel's standard display adapter (stdvga.h) leaves nothing
     * behind in the key the new driver takes over */
    if (drv && stdvga_is(drv) && reg_open(hklm, full, 0))
        reg_delete_key(reg_open(hklm, full, 0));
    struct rkey *hkr = reg_open(hklm, full, 1);
    if (!ek || !hkr)
        return "out of memory";
    if (key)
        snprintf(key, (size_t)keycap, "%s", dk);
    say(c, "Installing \"%s\" for %s", m->desc, hwid);

    g_hkr = hkr;
    g_keep[0] = hkr;
    g_keep[1] = ek;
    run_install(c, is, 0);
    /* <section>.HW: the device's hardware key (its Enum key) is HKR */
    char hw[200];
    snprintf(hw, sizeof hw, "%s.HW", m->section);
    struct inf_sect *hs = inf_section(inf, hw);
    if (hs) {
        g_hkr = ek;
        each(c, hs, "DelReg", del_reg_cb);
        each(c, hs, "AddReg", add_reg_cb);
        g_hkr = hkr;
    }
    free_includes(c);
    g_keep[0] = g_keep[1] = 0;
    if (c->require_files && c->missing)
        return "cannot copy all driver files";
    if (c->restart)
        say(c, "The driver asks for a restart", 0, 0);

    char infname[40];
    keep_inf(c, infname, sizeof infname);
    reg_set_str(ek, "Class", cls);
    reg_set_str(ek, "Driver", dk);
    /* what an enumerator (ISA Plug and Play, a driver with nodes of its
     * own) says the device is stays */
    if (!c->instance || !reg_str(ek, "HardwareID"))
        reg_set_str(ek, "HardwareID", hwid);
    reg_set_str(ek, "DeviceDesc", m->desc);
    reg_set_str(ek, "Mfg", m->mfg);
    legacy_resources(c, ek, m->section, hwid);
    reg_set_str(hkr, "DriverDesc", m->desc);
    const char *prov = inf_value(inf, "Version", "Provider");
    if (prov)
        reg_set_str(hkr, "ProviderName", prov);
    reg_set_str(hkr, "InfPath", infname);
    reg_set_str(hkr, "InfSection", m->section);
    reg_set_str(hkr, "MatchingDeviceId", hwid);
    /* a WDM driver whose INF leaves DevLoader to KS.Registration, when
     * KS.INF was not found (a Windows directory without win98rw's INF
     * directory): NTKERN loads it all the same (docs/WDM.md) */
    if (reg_str(hkr, "NTMPDriver") && !reg_str(hkr, "DevLoader"))
        reg_set_str(hkr, "DevLoader", "*ntkern");
    /* a new driver gets a new try (kernel/dispdrv.c) */
    if (ieq(cls, "Display")) {
        char sts[300];
        snprintf(sts, sizeof sts, "%s" DISPDRV_STS, c->windir);
        remove(sts);
    }
    if (drv_reg_save(c->windir))
        return "cannot write the registry";
    return 0;
}

/* An install section that is not for a device (DefaultInstall, as
 * "RUNDLL SETUPX.DLL,InstallHinfSection" runs it on Windows 98): files,
 * INI lines and registry entries; HKR has no meaning there. */
const char *drv_install_section(struct drv_ctx *c, const char *section)
{
    struct inf_sect *is = inf_section(c->inf, section);
    if (!is)
        return "install section not found";
    if (drv_reg_load(c->windir) < 0)
        say(c, "Warning: part of the registry could not be read", 0, 0);
    say(c, "Installing [%s] of %s", section, c->inf->path);
    g_hkr = 0;
    run_install(c, is, 0);
    free_includes(c);
    if (drv_reg_save(c->windir))
        return "cannot write the registry";
    return 0;
}

/* ------------------------------------------------------------ removal */

/* UninstallFiles, CleanFiles: the files a CopyFiles section names are
 * deleted from its destination. */
static void uninst_files(struct drv_ctx *c, const char *sect)
{
    char dir[300], p[300];
    if (sect[0] == '@') {
        dest_dir(c, "DefaultDestDir", dir, sizeof dir);
        snprintf(p, sizeof p, "%s%s", dir, sect + 1);
        remove(p);
        return;
    }
    struct inf_sect *s = inf_section(c->inf, sect);
    if (!s)
        return;
    dest_dir(c, sect, dir, sizeof dir);
    for (int i = 0; i < s->n; i++) {
        struct inf_line *l = &s->l[i];
        const char *dst = l->key ? l->key : l->nf ? l->f[0] : 0;
        if (!dst || !*dst)
            continue;
        snprintf(p, sizeof p, "%s%s", dir, dst);
        if (remove(p) == 0)
            say(c, "  %s deleted", p, 0);
    }
}

/* UninstallReg, CleanReg: what an AddReg section added is taken away:
 * its values, and its keys once nothing is left in them (our choice: a
 * key that still holds something else stays). */
static void uninst_reg(struct drv_ctx *c, const char *sect)
{
    struct inf_sect *s = inf_section(c->inf, sect);
    for (int i = 0; s && i < s->n; i++) {
        struct inf_line *l = &s->l[i];
        struct rkey *k = l->nf ? root_key(l->f[0], g_hkr) : 0;
        if (!k)
            continue;
        k = reg_open(k, l->nf > 1 ? l->f[1] : "", 0);
        if (!k)
            continue;
        if (l->nf > 2)
            reg_delete_value(k, l->f[2]);
        if (k != g_hkr && !k->vals && !k->child && l->nf > 1 && *l->f[1])
            reg_delete_key(k);
    }
}

/* UninstallUpdateInis: the lines an UpdateInis section wrote are removed */
static void uninst_inis(struct drv_ctx *c, const char *sect)
{
    struct inf_sect *s = inf_section(c->inf, sect);
    for (int i = 0; s && i < s->n; i++) {
        struct inf_line *l = &s->l[i];
        if (l->nf < 4 || !*l->f[3])
            continue;
        char path[300];
        ini_path(c, l->f[0], path, sizeof path);
        unsigned long len = 0;
        char *t = drv_read_file(path, &len);
        if (!t)
            continue;
        uint32_t nl;
        char *out = ini_update(t, (uint32_t)len, l->f[1], l->f[3], 0, &nl);
        if (out && drv_write_file(path, out, nl) == 0)
            say(c, "  %s [%s] updated", l->f[0], l->f[1]);
        free(out);
        free(t);
    }
}

const char *drv_remove(struct drv_ctx *c, const char *dev)
{
    if (!c->sep) {
#ifdef _WIN32
        c->sep = '\\';
#else
        c->sep = '/';
#endif
    }
    if (drv_reg_load(c->windir) < 0)
        say(c, "Warning: part of the registry could not be read", 0, 0);
    struct rkey *hklm = reg_predef(HKEY_LOCAL_MACHINE);
    char ep[240];
    snprintf(ep, sizeof ep, "Enum\\%s", dev);
    struct rkey *ek = reg_open(hklm, ep, 0);
    if (!ek || !reg_str(ek, "Driver")) {
        enum_path(dev, ep, sizeof ep);
        ek = reg_open(hklm, ep, 0);
    }
    const char *drv = ek ? reg_str(ek, "Driver") : 0;
    if (!drv)
        return "no driver is installed for this device";
    char full[200], infname[100] = "", section[200] = "";
    snprintf(full, sizeof full, CLASS_KEY "\\%s", drv);
    struct rkey *hkr = reg_open(hklm, full, 0);
    if (hkr && reg_str(hkr, "InfPath"))
        snprintf(infname, sizeof infname, "%s", reg_str(hkr, "InfPath"));
    if (hkr && reg_str(hkr, "InfSection"))
        snprintf(section, sizeof section, "%s", reg_str(hkr, "InfSection"));
    say(c, "Removing the driver %s", drv, 0);

    /* the INF's own uninstall directives (ATI's INFs have them) */
    char infdir[300], p[300];
    snprintf(infdir, sizeof infdir, "%sINF%c", c->windir, c->sep);
    fixsep(c, infdir);
    struct inf *save = c->inf;
    c->inf = 0;
    if (*infname && *section && find_in_dir(c, infdir, infname, p, sizeof p))
        c->inf = load_inf(c, p);
    struct inf_sect *is = c->inf ? inf_section(c->inf, section) : 0;
    if (is) {
        each(c, is, "Include", include_cb);
        g_hkr = hkr;
        each(c, is, "UninstallFiles", uninst_files);
        each(c, is, "CleanFiles", uninst_files);
        each(c, is, "UninstallReg", uninst_reg);
        each(c, is, "CleanReg", uninst_reg);
        each(c, is, "UninstallUpdateInis", uninst_inis);
        free_includes(c);
    }
    if (c->inf)
        inf_free(c->inf);
    c->inf = save;

    if (hkr)
        reg_delete_key(hkr);
    reg_delete_key(ek);
    if (drv_reg_save(c->windir))
        return "cannot write the registry";
    return 0;
}
