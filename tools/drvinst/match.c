/* SPDX-License-Identifier: GPL-2.0-or-later
 * Driver pack index and matching (see match.h, docs/DRIVERPACK.md).
 *
 * DRVINDEX.TXT: a first line "; win98rw driver index 1", then one line
 * per id of every model of every INF, fields separated by tabs:
 *   id  pos  date  version  class  inf  section  description
 * pos is the id's place in the model line: 0 the model's hardware id,
 * 1.. its compatible ids. date is DriverVer's as yyyymmdd (0 none),
 * version a.b.c.d. inf is the path below the pack, with '\'. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "match.h"
#include "dirlist.h"
#include "inf.h"
#include "install.h"
#include "../../common/reg.h"
#include "../../common/regstore.h"
#include "../../common/stdvga.h"

#define INDEX_NAME "DRVINDEX.TXT"
#define INDEX_HEAD "; win98rw driver index 1"

static char psep(void)
{
#ifdef _WIN32
    return '\\';
#else
    return '/';
#endif
}

static void join(char *out, size_t cap, const char *dir, const char *name)
{
    size_t n = strlen(dir);
    if (n && (dir[n - 1] == '\\' || dir[n - 1] == '/'))
        snprintf(out, cap, "%s%s", dir, name);
    else
        snprintf(out, cap, "%s%c%s", dir, psep(), name);
}

static int ends_with_inf(const char *n)
{
    size_t l = strlen(n);
    return l > 4 && !cfg_stricmp(n + l - 4, ".inf");
}

/* ------------------------------------------------------------ DriverVer */

/* "mm/dd/yyyy[,a.b.c.d]" (the second field may be its own field) */
static void driver_ver(struct inf *inf, unsigned long *date, unsigned short ver[4])
{
    *date = 0;
    memset(ver, 0, 4 * sizeof ver[0]);
    struct inf_sect *s = inf_section(inf, "Version");
    for (int i = 0; s && i < s->n; i++) {
        struct inf_line *l = &s->l[i];
        if (!l->key || cfg_stricmp(l->key, "DriverVer") || !l->nf)
            continue;
        unsigned m = 0, d = 0, y = 0;
        if (sscanf(l->f[0], "%u/%u/%u", &m, &d, &y) == 3 && m >= 1 && m <= 12 && d >= 1 && d <= 31) {
            if (y < 100)
                y += y < 80 ? 2000 : 1900;
            *date = y * 10000ul + m * 100 + d;
        }
        const char *v = l->nf > 1 ? l->f[1] : strchr(l->f[0], ',');
        if (v && *v == ',')
            v++;
        unsigned a[4] = { 0, 0, 0, 0 };
        if (v)
            sscanf(v, " %u.%u.%u.%u", &a[0], &a[1], &a[2], &a[3]);
        for (int k = 0; k < 4; k++)
            ver[k] = (unsigned short)(a[k] > 0xFFFF ? 0xFFFF : a[k]);
    }
}

/* ------------------------------------------------------------ index */

struct ix {
    FILE *out;
    size_t root;                /* length of the pack's path, with the separator */
    int infs, lines, quiet, depth;
};

/* tabs and line ends would break the line */
static void clean(char *d, size_t cap, const char *s)
{
    size_t k = 0;
    for (; s && *s && k + 1 < cap; s++)
        d[k++] = (*s == '\t' || *s == '\r' || *s == '\n') ? ' ' : *s;
    d[k] = 0;
}

static void index_inf(struct ix *x, const char *path)
{
    struct inf *inf = inf_load(path, NULL, NULL);
    if (!inf)
        return;
    const char *sig = inf_value(inf, "Version", "Signature");
    if (sig && !cfg_stricmp(sig, "$Windows NT$")) {    /* NT only: not for Windows 98 */
        inf_free(inf);
        return;
    }
    int n;
    struct drv_model *m = drv_models(inf, &n);
    unsigned long date;
    unsigned short v[4];
    driver_ver(inf, &date, v);
    char cls[40], rel[200], desc[120], sec[80], id[100];
    clean(cls, sizeof cls, inf_value(inf, "Version", "Class"));
    clean(rel, sizeof rel, path + x->root);
    for (char *p = rel; *p; p++)
        if (*p == '/')
            *p = '\\';
    for (int i = 0; i < n; i++) {
        clean(desc, sizeof desc, m[i].desc);
        clean(sec, sizeof sec, m[i].section);
        for (int k = 0; k < m[i].nids; k++) {
            clean(id, sizeof id, m[i].ids[k]);
            if (!id[0])
                continue;
            for (char *p = id; *p; p++)
                *p = (char)toupper((unsigned char)*p);
            fprintf(x->out, "%s\t%d\t%lu\t%u.%u.%u.%u\t%s\t%s\t%s\t%s\r\n", id, k, date,
                    v[0], v[1], v[2], v[3], cls[0] ? cls : "Unknown", rel, sec, desc);
            x->lines++;
        }
    }
    free(m);
    inf_free(inf);
    x->infs++;
}

static void walk(struct ix *x, const char *dir, int depth);

static void walk_one(void *ctx, const char *path, const char *name, int isdir)
{
    struct ix *x = ctx;
    if (isdir)
        walk(x, path, x->depth + 1);
    else if (ends_with_inf(name))
        index_inf(x, path);
}

static void walk(struct ix *x, const char *dir, int depth)
{
    if (depth > 6)
        return;
    int keep = x->depth;
    x->depth = depth;
    dir_list(dir, walk_one, x);
    x->depth = keep;
}

int drvpack_index(const char *pack, int quiet)
{
    char p[300];
    join(p, sizeof p, pack, INDEX_NAME);
    struct ix x;
    memset(&x, 0, sizeof x);
    x.quiet = quiet;
    x.out = fopen(p, "wb");
    if (!x.out)
        return -1;
    fprintf(x.out, INDEX_HEAD "\r\n");
    size_t n = strlen(pack);
    x.root = n + (n && pack[n - 1] != '\\' && pack[n - 1] != '/');
    walk(&x, pack, 0);
    if (fclose(x.out))
        return -1;
    if (!quiet)
        printf("%s: %d INF file(s), %d id(s)\n", p, x.infs, x.lines);
    return x.infs;
}

/* ------------------------------------------------------------ devices */

static void add_id(struct hw_dev *d, const char *id)
{
    if (d->nids >= HW_MAXIDS)
        return;
    for (int i = 0; i < d->nids; i++)
        if (!cfg_stricmp(d->ids[i], id))
            return;
    snprintf(d->ids[d->nids++], sizeof d->ids[0], "%s", id);
}

/* PCI base classes (PnP BIOS device types use the same numbers) */
static const char *class_name(unsigned long cls)
{
    static const char *const names[] = {
        "old device", "storage controller", "network controller", "display adapter",
        "multimedia device", "memory controller", "bridge", "communication controller",
        "system device", "input device", "docking station", "processor", "serial bus controller",
    };
    unsigned base = (unsigned)(cls >> 16) & 0xFF;
    return base < sizeof names / sizeof names[0] ? names[base] : "device";
}

/* The ids of a PCI function as Windows 98's PCI enumerator gives them:
 * hardware ids from the most to the least precise, then the class code
 * ids as compatible ids. */
void hw_pci_ids(struct hw_dev *d, unsigned ven, unsigned dev, unsigned long sub, unsigned rev,
                unsigned long cls, int bus, int slot, int fn, const char *path)
{
    char b[80];
    memset(d, 0, sizeof *d);
    snprintf(b, sizeof b, "PCI\\VEN_%04X&DEV_%04X&SUBSYS_%08lX&REV_%02X", ven, dev, sub, rev);
    add_id(d, b);
    snprintf(b, sizeof b, "PCI\\VEN_%04X&DEV_%04X&SUBSYS_%08lX", ven, dev, sub);
    add_id(d, b);
    snprintf(b, sizeof b, "PCI\\VEN_%04X&DEV_%04X&REV_%02X", ven, dev, rev);
    add_id(d, b);
    snprintf(b, sizeof b, "PCI\\VEN_%04X&DEV_%04X", ven, dev);
    add_id(d, b);
    d->nhw = d->nids;
    snprintf(b, sizeof b, "PCI\\VEN_%04X&CC_%06lX", ven, cls & 0xFFFFFF);
    add_id(d, b);
    snprintf(b, sizeof b, "PCI\\VEN_%04X&CC_%04lX", ven, (cls >> 8) & 0xFFFF);
    add_id(d, b);
    snprintf(b, sizeof b, "PCI\\CC_%06lX", cls & 0xFFFFFF);
    add_id(d, b);
    snprintf(b, sizeof b, "PCI\\CC_%04lX", (cls >> 8) & 0xFFFF);
    add_id(d, b);
    if (path && *path)          /* behind a PCI-to-PCI bridge (hwscan.c) */
        snprintf(d->instance, sizeof d->instance, "PCI\\VEN_%04X&DEV_%04X&SUBSYS_%08lX&REV_%02X\\%s",
                 ven, dev, sub, rev, path);
    else
        snprintf(d->instance, sizeof d->instance,
                 "PCI\\VEN_%04X&DEV_%04X&SUBSYS_%08lX&REV_%02X\\BUS_%02X&DEV_%02X&FUNC_%02X",
                 ven, dev, sub, rev, bus & 0xFF, slot & 0xFF, fn & 0xFF);
    snprintf(d->what, sizeof d->what, "PCI %04X:%04X %s", ven, dev, class_name(cls));
}

/* A compressed EISA id (bytes in memory order) as text: three letters of
 * five bits each, then four hex digits. */
static void eisa_text(unsigned long v, char *o)
{
    unsigned b0 = v & 0xFF, b1 = v >> 8 & 0xFF, b2 = v >> 16 & 0xFF, b3 = v >> 24 & 0xFF;
    static const char hx[] = "0123456789ABCDEF";
    o[0] = '*';
    o[1] = (char)('@' + (b0 >> 2 & 0x1F));
    o[2] = (char)('@' + ((b0 & 3) << 3 | b1 >> 5));
    o[3] = (char)('@' + (b1 & 0x1F));
    o[4] = hx[b2 >> 4];
    o[5] = hx[b2 & 15];
    o[6] = hx[b3 >> 4];
    o[7] = hx[b3 & 15];
    o[8] = 0;
}

void hw_pnp_ids(struct hw_dev *d, const unsigned long *eisa, int n, int handle, unsigned long type)
{
    char b[12];
    memset(d, 0, sizeof *d);
    for (int i = 0; i < n; i++) {
        eisa_text(eisa[i], b);
        add_id(d, b);
        if (!i)
            d->nhw = 1;
    }
    eisa_text(eisa[0], b);
    snprintf(d->instance, sizeof d->instance, "BIOS\\%s\\%02X", b, handle & 0xFF);
    snprintf(d->what, sizeof d->what, "PnP BIOS %s %s", b, class_name(type));
}

/* the ids of a comma list */
static void add_list(struct hw_dev *d, const char *s)
{
    while (s && *s) {
        size_t n = strcspn(s, ",");
        char b[sizeof d->ids[0]];
        while (n && *s == ' ')
            s++, n--;
        snprintf(b, sizeof b, "%.*s", (int)n, s);
        if (n && n < sizeof b)
            add_id(d, b);
        s += n;
        if (*s)
            s++;
    }
}

void hw_node_ids(struct hw_dev *d, const char *key, const char *hw, const char *compat, const char *desc)
{
    memset(d, 0, sizeof *d);
    snprintf(d->instance, sizeof d->instance, "%s", key);
    add_list(d, hw);
    if (!d->nids) {
        char b[sizeof d->instance];
        snprintf(b, sizeof b, "%s", key);
        char *s = strrchr(b, '\\');     /* without the instance */
        if (s && s != strchr(b, '\\'))
            *s = 0;
        add_list(d, b);
    }
    d->nhw = d->nids;
    add_list(d, compat);
    snprintf(d->what, sizeof d->what, "%s", desc && *desc ? desc : d->nids ? d->ids[0] : key);
}

int hw_from_text(struct hw_dev *d, const char *t)
{
    if (!cfg_strnicmp(t, "PCI:", 4)) {
        unsigned ven = 0, dev = 0, rev = 0;
        unsigned long sub = 0, cls = 0;
        int k = sscanf(t + 4, "%x:%x:%lx:%x:%lx", &ven, &dev, &sub, &rev, &cls);
        if (k < 2)
            return -1;
        hw_pci_ids(d, ven, dev, sub, rev, cls, 0, 0, 0, NULL);
        snprintf(d->what, sizeof d->what, "PCI %04X:%04X (given)", ven, dev);
        return 0;
    }
    const char *id = *t == '*' ? t + 1 : t;
    if (strlen(id) != 7)
        return -1;
    memset(d, 0, sizeof *d);
    char b[16];
    snprintf(b, sizeof b, "*%s", id);
    for (char *p = b; *p; p++)
        *p = (char)toupper((unsigned char)*p);
    add_id(d, b);
    d->nhw = 1;
    snprintf(d->instance, sizeof d->instance, "BIOS\\%s\\00", b);
    snprintf(d->what, sizeof d->what, "%s (given)", b);
    return 0;
}

void hw_read_drivers(struct hw_dev *d, int n)
{
    struct rkey *e = reg_open(reg_predef(HKEY_LOCAL_MACHINE), "Enum", 0);
    for (int i = 0; i < n; i++) {
        const char *s = e ? reg_str(reg_open(e, d[i].instance, 0), "Driver") : 0;
        if (!s && e && d[i].nhw) {
            /* DRVINST before the pack: the key of the id with \0000 */
            char k[120];
            snprintf(k, sizeof k, "%s\\0000", d[i].ids[d[i].nhw - 1]);
            if (strchr(d[i].ids[0], '\\'))
                s = reg_str(reg_open(e, k, 0), "Driver");
        }
        /* the kernel's standard adapter of a display card is no driver
         * here: a driver of the pack can take its place (stdvga.h) */
        snprintf(d[i].driver, sizeof d[i].driver, "%s", s && !stdvga_is(s) ? s : "");
    }
}

/* ------------------------------------------------------------ match */

/* Device ids in a small hash table: the index has thousands of lines and
 * a 486 reads them all, so each line costs one hash and one compare. */
#define HSIZE 1024
struct href { short dev, pos; };
struct htab { struct href e[HSIZE]; const char *id[HSIZE]; };

static unsigned hash(const char *s)
{
    unsigned h = 5381;
    for (; *s; s++)
        h = h * 33 + (unsigned)toupper((unsigned char)*s);
    return h;
}

static void hput(struct htab *t, const char *id, int dev, int pos)
{
    unsigned i = hash(id) & (HSIZE - 1);
    for (int n = 0; n < HSIZE && t->id[i]; n++)
        i = (i + 1) & (HSIZE - 1);
    if (t->id[i])
        return;
    t->id[i] = id;
    t->e[i].dev = (short)dev;
    t->e[i].pos = (short)pos;
}

/* Ranks: lower is better. The four kinds, best first, as Windows 98 has
 * them: a device hardware id matches a model hardware id; a device
 * hardware id a model compatible id; a device compatible id a model
 * hardware id; compatible to compatible. Within a kind the earlier id in
 * the device's list, then in the model's, comes first. */
static unsigned rank_of(const struct hw_dev *d, int dpos, int mpos)
{
    unsigned kind = (dpos >= d->nhw ? 2u : 0u) + (mpos > 0 ? 1u : 0u);
    return kind << 12 | (unsigned)(dpos & 0x3F) << 6 | (unsigned)(mpos > 63 ? 63 : mpos);
}

static int better(const struct hw_match *a, const struct hw_match *b)
{
    if (a->rank != b->rank)
        return a->rank < b->rank;
    if (a->date != b->date)
        return a->date > b->date;
    for (int k = 0; k < 4; k++)
        if (a->ver[k] != b->ver[k])
            return a->ver[k] > b->ver[k];
    return a->order < b->order;
}

static void consider(struct hw_dev *d, const struct hw_match *m)
{
    /* the same INF and section once, with its best rank */
    for (int i = 0; i < d->ncand; i++)
        if (!cfg_stricmp(d->cand[i].inf, m->inf) && !cfg_stricmp(d->cand[i].section, m->section)) {
            if (!better(m, &d->cand[i]))
                return;
            memmove(&d->cand[i], &d->cand[i + 1], (size_t)(d->ncand - i - 1) * sizeof *m);
            d->ncand--;
            break;
        }
    int at = d->ncand;
    while (at > 0 && better(m, &d->cand[at - 1]))
        at--;
    if (at >= HW_MAXCAND)
        return;
    if (d->ncand == HW_MAXCAND)
        d->ncand--;
    memmove(&d->cand[at + 1], &d->cand[at], (size_t)(d->ncand - at) * sizeof *m);
    d->cand[at] = *m;
    d->ncand++;
}

static char *field(char **p)
{
    char *s = *p, *t = s ? strchr(s, '\t') : 0;
    if (t) {
        *t = 0;
        *p = t + 1;
    } else
        *p = 0;
    return s ? s : (char *)"";
}

int drvpack_match(const char *pack, struct hw_dev *d, int n)
{
    char p[300];
    join(p, sizeof p, pack, INDEX_NAME);
    FILE *f = fopen(p, "rb");
    if (!f) {
        if (drvpack_index(pack, 1) < 0 || !(f = fopen(p, "rb")))
            return -1;
    }
    struct htab *t = calloc(1, sizeof *t);
    if (!t) {
        fclose(f);
        return -1;
    }
    for (int i = 0; i < n; i++) {
        d[i].ncand = 0;
        for (int k = 0; k < d[i].nids; k++)
            hput(t, d[i].ids[k], i, k);
    }
    char line[700];
    int lines = 0;
    if (!fgets(line, sizeof line, f) || strncmp(line, INDEX_HEAD, strlen(INDEX_HEAD))) {
        fclose(f);
        free(t);
        return -1;
    }
    while (fgets(line, sizeof line, f)) {
        lines++;
        char *s = line, *e = s + strlen(s);
        while (e > s && (e[-1] == '\n' || e[-1] == '\r'))
            *--e = 0;
        char *id = field(&s);
        unsigned i = hash(id) & (HSIZE - 1);
        for (int probe = 0; probe < HSIZE && t->id[i]; probe++, i = (i + 1) & (HSIZE - 1)) {
            if (cfg_stricmp(t->id[i], id))
                continue;
            /* parse the rest only for a hit */
            char *r = s;
            struct hw_match m;
            memset(&m, 0, sizeof m);
            int mpos = atoi(field(&r));
            m.date = strtoul(field(&r), 0, 10);
            unsigned a[4] = { 0, 0, 0, 0 };
            sscanf(field(&r), "%u.%u.%u.%u", &a[0], &a[1], &a[2], &a[3]);
            for (int k = 0; k < 4; k++)
                m.ver[k] = (unsigned short)a[k];
            snprintf(m.cls, sizeof m.cls, "%s", field(&r));
            snprintf(m.inf, sizeof m.inf, "%s", field(&r));
            snprintf(m.section, sizeof m.section, "%s", field(&r));
            snprintf(m.desc, sizeof m.desc, "%s", field(&r));
            snprintf(m.id, sizeof m.id, "%s", id);
            m.order = (unsigned)lines;
            /* every device that has this id (two cards of one kind) */
            for (int dv = 0; dv < n; dv++)
                for (int k = 0; k < d[dv].nids; k++)
                    if (!cfg_stricmp(d[dv].ids[k], id)) {
                        m.rank = rank_of(&d[dv], k, mpos);
                        consider(&d[dv], &m);
                    }
            break;
        }
    }
    fclose(f);
    free(t);
    return lines;
}

/* ------------------------------------------------------------ install */

/* A driver was installed for a device. The node of a function that another
 * driver made is started now. A sound card's or a multi-function card's
 * driver may make nodes for more functions when it starts, at the next
 * boot: the pack is asked for their drivers then, before the desktop. */
static void started(struct drv_ctx *c, const char *pack, const struct hw_dev *d, const char *cls)
{
#if defined(_WIN32) && defined(__i386__)
    if (!c->windir || !c->windir[0] || c->windir[1] != ':' || !regstore_live())
        return;
    if (!cfg_stricmp(cls, "MEDIA") || !cfg_stricmp(cls, "MultiFunction")) {
        char line[600];
        snprintf(line, sizeof line, "\"%sDRVINST.EXE\" /F /A /C /Q \"%s\"", c->windir, pack);
        struct rkey *k = reg_open(reg_predef(HKEY_LOCAL_MACHINE),
                                  "Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce", 1);
        if (k && !reg_set_str(k, "DriverPack", line))
            drv_reg_save(c->windir);
    }
    hw_start_node(d->instance);
#else
    (void)c; (void)pack; (void)d; (void)cls;
#endif
}

const char *drvpack_install(struct drv_ctx *c, const char *pack, struct hw_dev *d, int k,
                            char *key, int keycap)
{
    if (k < 0 || k >= d->ncand)
        return "no driver in the pack";
    const struct hw_match *m = &d->cand[k];
    char path[400];
    size_t n = strlen(pack);
    snprintf(path, sizeof path, "%s%s%s", pack, n && pack[n - 1] != '\\' && pack[n - 1] != '/' ? "\\" : "", m->inf);
    for (char *p = path; *p; p++)
        if (*p == '\\' || *p == '/')
            *p = c->sep ? c->sep : psep();
    struct inf *inf = drv_open(c, path);
    if (!inf)
        return "cannot read the INF";
    int nm = 0;
    struct drv_model *mods = drv_models(inf, &nm);
    const struct drv_model *mod = 0;
    for (int i = 0; i < nm && !mod; i++)
        if (!cfg_stricmp(mods[i].section, m->section) && !cfg_stricmp(mods[i].desc, m->desc))
            mod = &mods[i];
    const char *err = "the model is not in the INF";
    if (mod) {
        const char *keep = c->instance;
        c->instance = d->instance;
        c->copied = c->missing = 0;
        err = drv_install(c, mod, m->id, key, keycap);
        c->instance = keep;
        if (!err) {
            snprintf(d->driver, sizeof d->driver, "%s", key);
            started(c, pack, d, m->cls);
        }
    }
    free(mods);
    inf_free(inf);
    c->inf = 0;
    return err;
}
