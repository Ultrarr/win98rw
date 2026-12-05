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
#include "../../common/reg.h"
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

struct inf *drv_open(struct drv_ctx *c, const char *inf_path)
{
    if (!c->sep) {
#ifdef _WIN32
        c->sep = '\\';
#else
        c->sep = '/';
#endif
    }
    c->inf = 0;
    /* %01% needs the INF's directory: parse once to learn it is enough,
     * the directory comes from the path itself */
    struct inf tmp;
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
    c->inf = inf;
    return inf;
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
        else if (k != hkr)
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

/* Finds a source file next to the INF ([SourceDisksFiles] may give a
 * subdirectory); the host is case-sensitive, so other cases are tried. */
static int find_source(struct drv_ctx *c, const char *name, char *out, size_t cap)
{
    const char *sub = "";
    struct inf_sect *sf = inf_section(c->inf, "SourceDisksFiles");
    for (int i = 0; sf && i < sf->n; i++)
        if (sf->l[i].key && ieq(sf->l[i].key, name) && sf->l[i].nf > 1)
            sub = sf->l[i].f[1];
    for (int pass = 0; pass < 2; pass++)
        for (int cs = 0; cs < 3; cs++) {
            char nm[100];
            snprintf(nm, sizeof nm, "%s", name);
            for (char *p = nm; *p; p++)
                *p = (char)(cs == 1 ? toupper((unsigned char)*p) : cs == 2 ? tolower((unsigned char)*p) : *p);
            if (pass == 0 && *sub)
                snprintf(out, cap, "%s%s\\%s", c->inf->dir, sub, nm);
            else
                snprintf(out, cap, "%s%s", c->inf->dir, nm);
            fixsep(c, out);
            if (exists(out))
                return 1;
        }
#ifndef _WIN32
    /* the host is case-sensitive: VBE.vxd for vbe.vxd */
    DIR *d = opendir(c->inf->dir[0] ? c->inf->dir : ".");
    struct dirent *e;
    while (d && (e = readdir(d)))
        if (ieq(e->d_name, name)) {
            snprintf(out, cap, "%s%s", c->inf->dir, e->d_name);
            closedir(d);
            return 1;
        }
    if (d)
        closedir(d);
#endif
    return 0;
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

static void copy_one(struct drv_ctx *c, const char *dir, const char *dst, const char *src)
{
    char from[300], to[300];
    snprintf(to, sizeof to, "%s%s", dir, dst);
    const char *sname = src && *src ? src : dst;
    char packed[100];
    packed_name(sname, packed, sizeof packed);
    if (!find_source(c, sname, from, sizeof from) && !find_source(c, packed, from, sizeof from)) {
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

static void update_inis(struct drv_ctx *c, const char *sect)
{
    struct inf_sect *s = inf_section(c->inf, sect);
    for (int i = 0; s && i < s->n; i++) {
        struct inf_line *l = &s->l[i];
        if (l->nf < 2)
            continue;
        char path[300];
        const char *f = l->f[0];
        if (strchr(f, '\\') || strchr(f, '/') || strchr(f, ':'))
            snprintf(path, sizeof path, "%s", f);
        else
            snprintf(path, sizeof path, "%s%s", c->windir, f);
        fixsep(c, path);
        if (!exists(path)) {    /* DOS names are upper case on the host */
            char *b = strrchr(path, c->sep);
            for (b = b ? b + 1 : path; *b; b++)
                *b = (char)toupper((unsigned char)*b);
        }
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

/* ------------------------------------------------------------ install */

/* Each directive's value lists sections: "CopyFiles = a, b". */
static void each(struct drv_ctx *c, struct inf_sect *is, const char *dir,
                 void (*fn)(struct drv_ctx *, const char *))
{
    for (int i = 0; i < is->n; i++)
        if (is->l[i].key && ieq(is->l[i].key, dir))
            for (int k = 0; k < is->l[i].nf; k++)
                if (*is->l[i].f[k])
                    fn(c, is->l[i].f[k]);
}

static struct rkey *g_hkr;
static void add_reg_cb(struct drv_ctx *c, const char *s) { add_reg(c, s, g_hkr); }
static void del_reg_cb(struct drv_ctx *c, const char *s) { del_reg(c, s, g_hkr); }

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
    char ep[200];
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
    struct rkey *hkr = reg_open(hklm, full, 1);
    if (!ek || !hkr)
        return "out of memory";
    if (key)
        snprintf(key, (size_t)keycap, "%s", dk);
    say(c, "Installing \"%s\" for %s", m->desc, hwid);

    each(c, is, "DelFiles", del_files);
    each(c, is, "RenFiles", ren_files);
    each(c, is, "CopyFiles", copy_files);
    each(c, is, "UpdateInis", update_inis);
    g_hkr = hkr;
    each(c, is, "DelReg", del_reg_cb);
    each(c, is, "AddReg", add_reg_cb);

    char infname[40];
    keep_inf(c, infname, sizeof infname);
    reg_set_str(ek, "Class", cls);
    reg_set_str(ek, "Driver", dk);
    reg_set_str(ek, "HardwareID", hwid);
    reg_set_str(ek, "DeviceDesc", m->desc);
    reg_set_str(ek, "Mfg", m->mfg);
    reg_set_str(hkr, "DriverDesc", m->desc);
    const char *prov = inf_value(inf, "Version", "Provider");
    if (prov)
        reg_set_str(hkr, "ProviderName", prov);
    reg_set_str(hkr, "InfPath", infname);
    reg_set_str(hkr, "InfSection", m->section);
    reg_set_str(hkr, "MatchingDeviceId", hwid);
    /* a WDM driver whose INF leaves DevLoader to the INFs it names in
     * AlsoInstall or Needs (KS.Registration in ks.inf, Windows 98's own):
     * NTKERN loads it (docs/WDM.md) */
    if (reg_str(hkr, "NTMPDriver") && !reg_str(hkr, "DevLoader"))
        reg_set_str(hkr, "DevLoader", "*ntkern");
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
    each(c, is, "DelFiles", del_files);
    each(c, is, "RenFiles", ren_files);
    each(c, is, "CopyFiles", copy_files);
    each(c, is, "UpdateInis", update_inis);
    g_hkr = 0;
    each(c, is, "DelReg", del_reg_cb);
    each(c, is, "AddReg", add_reg_cb);
    if (drv_reg_save(c->windir))
        return "cannot write the registry";
    return 0;
}
