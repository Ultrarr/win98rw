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
#include "../../common/monitor.h"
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

/* field n of a line, 0 if it has fewer */
static const char *field(const struct inf_line *l, int n) { return n < l->nf ? l->f[n] : 0; }
/* the same, "" if it has fewer */
static const char *fieldz(const struct inf_line *l, int n) { return n < l->nf ? l->f[n] : ""; }

/* ------------------------------------------------------------ files */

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
static void fixsep(char *p)
{
    for (; *p; p++)
        if (*p == '\\' || *p == '/')
            *p = DRV_SEP;
}

/* Creates the directories of a file's path. */
static void mkdirs(const char *path)
{
    char tmp[260];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 1; *p; p++)
        if (*p == DRV_SEP && p[-1] != ':') {
            *p = 0;
            MKDIR(tmp);
            *p = DRV_SEP;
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

/* a directory without its trailing separator */
static const char *bare(char *b, const char *dir)
{
    size_t n = strlen(dir);
    if (n && (dir[n - 1] == '\\' || dir[n - 1] == '/'))
        n--;
    snprintf(b, 260, "%.*s", (int)n, dir);
    return b;
}

/* %NN% in INF text: a path without a trailing separator */
static const char *dirid(int id, void *ctx)
{
    struct drv_ctx *c = ctx;
    static int slot;
    char *b = c->dirbuf[slot++ & 7];
    if (id == 24 || id == 30 || id == 31) {     /* root of the drive */
        if (strlen(c->windir) < 2 || c->windir[1] != ':')
            return bare(b, c->windir);
        snprintf(b, 260, "%.2s", c->windir);
        return b;
    }
    if (id == 1)
        return c->inf ? bare(b, c->inf->dir) : 0;
    const char *s = sub_of(id);
    if (!s)
        return 0;
    if (*s)
        snprintf(b, 260, "%s%s", c->windir, s);
    else
        bare(b, c->windir);
    fixsep(b);
    return b;
}

/* Loads an INF; %01% is its own directory while it is parsed. */
static struct inf *load_inf(struct drv_ctx *c, const char *inf_path)
{
    struct inf tmp, *save = c->inf;
    memset(&tmp, 0, sizeof tmp);
    char dir[260];
    snprintf(dir, sizeof dir, "%.*s", (int)inf_dir_len(inf_path), inf_path);
    tmp.dir = dir;
    c->inf = &tmp;
    struct inf *inf = inf_load(inf_path, dirid, c);
    c->inf = save;
    return inf;
}

struct inf *drv_open(struct drv_ctx *c, const char *inf_path)
{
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

static void load_registry(struct drv_ctx *c)
{
    if (drv_reg_load(c->windir) < 0)
        say(c, "Warning: part of the registry could not be read", 0, 0);
}

/* 0, or the message for a failure */
static const char *save_registry(struct drv_ctx *c)
{
    return drv_reg_save(c->windir) ? "cannot write the registry" : 0;
}

static struct rkey *root_key(const char *r, struct rkey *hkr)
{
    if (ieq(r, "HKR")) return hkr;
    if (ieq(r, "HKLM")) return reg_predef(HKEY_LOCAL_MACHINE);
    if (ieq(r, "HKCU")) return reg_predef(HKEY_CURRENT_USER);
    if (ieq(r, "HKCR")) return reg_predef(HKEY_CLASSES_ROOT);
    if (ieq(r, "HKU")) return reg_predef(HKEY_USERS);
    return 0;
}

/* the key an AddReg or DelReg line names ("HKR,subkey,..."), 0 if there is none */
static struct rkey *line_key(const struct inf_line *l, struct rkey *hkr, int create)
{
    struct rkey *k = l->nf ? root_key(l->f[0], hkr) : 0;
    return k ? reg_open(k, fieldz(l, 1), create) : 0;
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
        if (!root_key(l->f[0], hkr)) {
            say(c, "  AddReg: unknown root in \"%s\"", l->raw, 0);
            continue;
        }
        struct rkey *k = line_key(l, hkr, 1);
        const char *name = field(l, 2);
        unsigned long fl = num(fieldz(l, 3));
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
                    fieldz(l, 4), (uint32_t)strlen(fieldz(l, 4)) + 1);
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
        struct rkey *k = line_key(l, hkr, 0);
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
    static const char *const def = "DefaultDestDir";
    for (const char *name = sect; !hit && name; name = name == def ? 0 : def)
        for (int i = 0; d && i < d->n; i++)
            if (d->l[i].key && ieq(d->l[i].key, name))
                hit = &d->l[i];
    int id = hit && hit->nf ? atoi(hit->f[0]) : 11;
    const char *p = dirid(id, c);
    if (id == -1 && hit && hit->nf > 1)
        snprintf(out, cap, "%s", hit->f[1]);
    else if (hit && *fieldz(hit, 1))
        snprintf(out, cap, "%s%c%s", p ? p : "", DRV_SEP, hit->f[1]);
    else
        snprintf(out, cap, "%s", p ? p : "");
    size_t n = strlen(out);
    if (n && out[n - 1] != '\\' && out[n - 1] != '/' && n + 1 < cap) {
        out[n] = DRV_SEP;
        out[n + 1] = 0;
    }
    fixsep(out);
}

/* A file in a directory (with a trailing separator), by any case of its
 * name: the host's file system is case-sensitive, and may have VBE.vxd for
 * vbe.vxd. */
static int find_in_dir(const char *dir, const char *name, char *out, size_t cap)
{
    if ((size_t)snprintf(out, cap, "%s%s", dir, name) >= cap)
        return 0;
    fixsep(out);
    if (exists(out))
        return 1;
#ifndef _WIN32
    DIR *d = opendir(*dir ? dir : ".");
    struct dirent *e;
    while (d && (e = readdir(d)))
        if (ieq(e->d_name, name)) {
            int n = snprintf(out, cap, "%s%s", dir, e->d_name);
            closedir(d);
            return n >= 0 && (size_t)n < cap;
        }
    if (d)
        closedir(d);
#endif
    return 0;
}

/* The original name and its COMPRESS spelling in this directory, before
 * a flattened package. */
static int source_in(const char *dir, const char *name, const char *packed, char *out, size_t cap)
{
    return find_in_dir(dir, name, out, cap) || find_in_dir(dir, packed, out, cap);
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
    const char *disk = d ? source_path(fieldz(d, 3)) : "";
    const char *sub = f ? source_path(fieldz(f, 1)) : "";
    const char *root = c->inf->dir;
    for (int pass = *disk ? 0 : 1; pass < 2; pass++) {      /* the disk's directory, then without it */
        char dir[300];
        int n = snprintf(dir, sizeof dir, "%s%s%s%s%s", root, pass ? "" : disk, pass ? "" : "\\", sub, *sub ? "\\" : "");
        if (n < 0 || (size_t)n >= sizeof dir || (pass && !*sub))
            continue;
        fixsep(dir);
        if (source_in(dir, name, packed, out, cap))
            return 1;
    }
    return source_in(root, name, packed, out, cap);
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
    snprintf(p, sizeof p, "%sSYSTEM%c%s", c->windir, DRV_SEP, dll);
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
    mkdirs(to);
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

/* A line of a file section: "destination,source" (also "destination=source"),
 * 0 for one that is not given. */
static const char *line_files(const struct inf_line *l, const char **src)
{
    *src = field(l, l->key ? 0 : 1);
    return l->key ? l->key : field(l, 0);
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
        const char *src, *dst = line_files(&s->l[i], &src);
        if (dst && *dst)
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
        const char *old, *nw = line_files(&s->l[i], &old);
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
    fixsep(path);
    if (!exists(path))
        inf_upper(path + inf_dir_len(path));
}

/* Takes the entry old out of a section of the line's INI file and puts nw
 * in (0: nothing); 0 when the file is written. A missing file is made if
 * create. *path gets its name. */
static int ini_edit(struct drv_ctx *c, const struct inf_line *l, const char *old, const char *nw, int create,
                    char *path, size_t cap)
{
    ini_path(c, l->f[0], path, cap);
    unsigned long len = 0;
    uint32_t nl;
    char *t = drv_read_file(path, &len);
    if (!t && !create)
        return -1;
    char *out = ini_update(t ? t : "", (uint32_t)len, l->f[1], old, nw, &nl);
    int r = out ? drv_write_file(path, out, nl) : -1;
    if (!r)
        say(c, "  %s [%s] updated", l->f[0], l->f[1]);
    free(out);
    free(t);
    return r;
}

static void update_inis(struct drv_ctx *c, const char *sect)
{
    struct inf_sect *s = inf_section(c->inf, sect);
    for (int i = 0; s && i < s->n; i++) {
        struct inf_line *l = &s->l[i];
        char path[300];
        if (l->nf >= 2 && ini_edit(c, l, field(l, 2), field(l, 3), 1, path, sizeof path))
            say(c, "  %s: cannot write", path, 0);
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
        const char *old = *fieldz(l, 3) ? l->f[3] : 0;
        const char *nw = *fieldz(l, 4) ? l->f[4] : 0;
        int flags = (int)num(fieldz(l, 5));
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
        snprintf(out, cap, "%.2s%c", w, DRV_SEP);
        return;
    }
    snprintf(out, cap, "%s", w);
    fixsep(out);
    size_t n = strlen(out);
    while (n > 1 && out[n - 1] == DRV_SEP)
        out[--n] = 0;
    char *b = strrchr(out, DRV_SEP);
    if (b)
        b[1] = 0;
    else
        snprintf(out, cap, ".%c", DRV_SEP);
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
        const char *f[4];
        for (int k = 0; k < 4; k++)
            f[k] = field(l, k);
        int ldids = ieq(l->key, "PrefixPath") || ieq(l->key, "RemOldPath") ? 2 : ieq(l->key, "TmpDir");
        for (int k = 0; k < ldids; k++)
            if (f[k] && isdigit((unsigned char)*f[k]))
                f[k] = dirid(atoi(f[k]), c);
        e[n++] = (struct dos_entry){ l->key, f[0], f[1], f[2], f[3] };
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
        say(c, "  %s updated", path + inf_dir_len(path), 0);
}

/* ------------------------------------------------- Include and Needs */

/* the Windows directory's INF directory */
static void inf_dir(struct drv_ctx *c, char *out, size_t cap)
{
    snprintf(out, cap, "%sINF%c", c->windir, DRV_SEP);
    fixsep(out);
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
    inf_dir(c, infdir, sizeof infdir);
    if (!find_in_dir(c->inf->dir, name, p, sizeof p) && !find_in_dir(infdir, name, p, sizeof p)) {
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

static int is_restart(const char *s) { return ieq(s, "Reboot") || ieq(s, "Restart"); }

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
    for (int i = 0; i < is->n; i++)     /* "Reboot" alone or as a key */
        if (is->l[i].key ? is_restart(is->l[i].key) : is->l[i].nf == 1 && is_restart(is->l[i].f[0]))
            c->restart = 1;
}

/* Enum key of a hardware id: *PNPB003 -> ROOT\*PNPB003\0000,
 * ISAPNP\CTL0031 -> ISAPNP\CTL0031\0000. */
static void enum_path(const char *hwid, char *out, size_t cap)
{
    if (strchr(hwid, '\\'))
        snprintf(out, cap, "Enum\\%s\\0000", hwid);
    else
        snprintf(out, cap, "Enum\\ROOT\\%s\\0000", hwid);
    inf_upper(out + 5);                 /* device ids are upper case */
}

/* Copies the INF to INF\OEMn.INF (unless it is there already) */
static void keep_inf(struct drv_ctx *c, char *name, size_t cap)
{
    char infdir[300], p[300];
    inf_dir(c, infdir, sizeof infdir);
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
            mkdirs(p);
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
    load_registry(c);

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
    /* the kernel's standard display adapter (stdvga.h) and generic
     * monitor (monitor.h) leave nothing behind in the key the new driver
     * takes over */
    if (drv && (stdvga_is(drv) || monitor_is_generic(drv)) && reg_open(hklm, full, 0))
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
    int monitor = ieq(cls, "Monitor");
    if (!c->instance || !reg_str(ek, "HardwareID") || monitor)
        reg_set_str(ek, "HardwareID", hwid);
    if (monitor)                        /* the EDID's name is for a generic monitor only, as on Windows 98 SE */
        reg_delete_value(ek, "FriendlyName");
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
    return save_registry(c);
}

/* An install section that is not for a device (DefaultInstall, as
 * "RUNDLL SETUPX.DLL,InstallHinfSection" runs it on Windows 98): files,
 * INI lines and registry entries; HKR has no meaning there. */
const char *drv_install_section(struct drv_ctx *c, const char *section)
{
    struct inf_sect *is = inf_section(c->inf, section);
    if (!is)
        return "install section not found";
    load_registry(c);
    say(c, "Installing [%s] of %s", section, c->inf->path);
    g_hkr = 0;
    run_install(c, is, 0);
    free_includes(c);
    return save_registry(c);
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
        const char *src, *dst = line_files(&s->l[i], &src);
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
        struct rkey *k = line_key(l, g_hkr, 0);
        if (!k)
            continue;
        if (l->nf > 2)
            reg_delete_value(k, l->f[2]);
        if (k != g_hkr && !k->vals && !k->child && *fieldz(l, 1))
            reg_delete_key(k);
    }
}

/* UninstallUpdateInis: the lines an UpdateInis section wrote are removed */
static void uninst_inis(struct drv_ctx *c, const char *sect)
{
    struct inf_sect *s = inf_section(c->inf, sect);
    for (int i = 0; s && i < s->n; i++) {
        struct inf_line *l = &s->l[i];
        char path[300];
        if (*fieldz(l, 3))
            ini_edit(c, l, l->f[3], 0, 0, path, sizeof path);
    }
}

const char *drv_remove(struct drv_ctx *c, const char *dev)
{
    load_registry(c);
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
    inf_dir(c, infdir, sizeof infdir);
    struct inf *save = c->inf;
    c->inf = 0;
    if (*infname && *section && find_in_dir(infdir, infname, p, sizeof p))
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
    return save_registry(c);
}
