/* SPDX-License-Identifier: GPL-2.0-or-later
 * The registry tree and its REGEDIT4 text form (see reg.h). */
#include "init.h"
#include "reg.h"

/* ------------------------------------------------------------ helpers */

static char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

int cfg_strnicmp(const char *a, const char *b, uint32_t n)
{
    for (; n; n--, a++, b++) {
        char x = lower(*a), y = lower(*b);
        if (x != y)
            return (unsigned char)x - (unsigned char)y;
        if (!x)
            break;
    }
    return 0;
}

int cfg_stricmp(const char *a, const char *b) { return cfg_strnicmp(a, b, ~0u); }

uint32_t cfg_strlen(const char *s)
{
    uint32_t n = 0;
    while (s[n])
        n++;
    return n;
}

void cfg_memcpy(void *d, const void *s, uint32_t n)
{
    uint8_t *dp = d;
    const uint8_t *sp = s;
    while (n--)
        *dp++ = *sp++;
}

INIT char *cfg_strndup(const char *s, uint32_t n)
{
    char *p = cfg_alloc(n + 1);
    if (p) {
        cfg_memcpy(p, s, n);
        p[n] = 0;
    }
    return p;
}

char *cfg_strdup(const char *s) { return cfg_strndup(s, cfg_strlen(s)); }

/* --------------------------------------------------------------- tree */

static struct rkey root;
static struct rkey *hklm, *hku, *hkdd;

static struct rkey *child(struct rkey *k, const char *name, uint32_t n, int create)
{
    struct rkey **pp = &k->child;
    for (; *pp; pp = &(*pp)->next)
        if (!cfg_strnicmp((*pp)->name, name, n) && !(*pp)->name[n])
            return *pp;
    if (!create || n > REG_MAX_NAME)
        return 0;
    struct rkey *c = cfg_alloc(sizeof *c + n + 1);
    if (!c)
        return 0;
    c->next = c->child = 0;
    c->vals = 0;
    c->parent = k;
    c->name = (char *)(c + 1);
    cfg_memcpy(c->name, name, n);
    c->name[n] = 0;
    *pp = c;                    /* keys keep the order they were added in */
    return c;
}

struct rkey *reg_root(void)
{
    if (!hklm) {
        root.name = (char *)"";
        hklm = child(&root, "HKEY_LOCAL_MACHINE", 18, 1);
        hku = child(&root, "HKEY_USERS", 10, 1);
        hkdd = child(&root, "HKEY_DYN_DATA", 13, 1);
    }
    return &root;
}

int reg_path_ok(const char *path)
{
    uint32_t n = 0;
    for (; path && *path; path++) {
        n = *path == '\\' ? 0 : n + 1;
        if (n > REG_MAX_NAME)
            return 0;
    }
    return 1;
}

struct rkey *reg_open(struct rkey *k, const char *path, int create)
{
    if (!k || !path)
        return k;
    while (k && *path) {
        while (*path == '\\')
            path++;
        uint32_t n = 0;
        while (path[n] && path[n] != '\\')
            n++;
        if (!n)
            break;
        k = child(k, path, n, create);
        path += n;
    }
    return k;
}

struct rkey *reg_predef(uint32_t hkey)
{
    reg_root();
    switch (hkey) {
    case HKEY_CLASSES_ROOT: return reg_open(hklm, "SOFTWARE\\Classes", 1);
    case HKEY_CURRENT_USER: return reg_open(hku, ".DEFAULT", 1);
    case HKEY_LOCAL_MACHINE: return hklm;
    case HKEY_USERS: return hku;
    case HKEY_CURRENT_CONFIG: {
        struct rkey *db = reg_open(hklm, "System\\CurrentControlSet\\Control\\IDConfigDB", 0);
        struct rval *v = reg_value(db, "CurrentConfig");
        uint32_t id = 1;
        if (v && v->type == REG_DWORD && v->len == sizeof id)
            cfg_memcpy(&id, v->data, sizeof id);
        if (!id || id > 9999)
            id = 1;
        char path[] = "Config\\0000";
        for (int i = sizeof path - 2; i >= 7; i--, id /= 10)
            path[i] = (char)('0' + id % 10);
        return reg_open(hklm, path, 1);
    }
    case HKEY_DYN_DATA: return hkdd;
    }
    return 0;
}

static const struct { const char *name; uint32_t hkey; } roots[] = {
    { "HKEY_LOCAL_MACHINE", HKEY_LOCAL_MACHINE }, { "HKLM", HKEY_LOCAL_MACHINE },
    { "HKEY_CURRENT_USER", HKEY_CURRENT_USER }, { "HKCU", HKEY_CURRENT_USER },
    { "HKEY_CLASSES_ROOT", HKEY_CLASSES_ROOT }, { "HKCR", HKEY_CLASSES_ROOT },
    { "HKEY_USERS", HKEY_USERS }, { "HKU", HKEY_USERS },
    { "HKEY_CURRENT_CONFIG", HKEY_CURRENT_CONFIG }, { "HKCC", HKEY_CURRENT_CONFIG },
    { "HKEY_DYN_DATA", HKEY_DYN_DATA },
};

INIT struct rkey *reg_open_path(const char *path, int create)
{
    uint32_t n = 0;
    while (path[n] && path[n] != '\\')
        n++;
    for (uint32_t i = 0; i < sizeof roots / sizeof roots[0]; i++)
        if (!cfg_strnicmp(roots[i].name, path, n) && !roots[i].name[n])
            return reg_open(reg_predef(roots[i].hkey), path + n, create);
    return 0;
}

struct rkey *reg_subkey(struct rkey *k, uint32_t index)
{
    struct rkey *c = k ? k->child : 0;
    while (c && index--)
        c = c->next;
    return c;
}

struct rval *reg_value(struct rkey *k, const char *name)
{
    if (!name)
        name = "";
    for (struct rval *v = k ? k->vals : 0; v; v = v->next)
        if (!cfg_stricmp(v->name, name))
            return v;
    return 0;
}

struct rval *reg_value_at(struct rkey *k, uint32_t index)
{
    struct rval *v = k ? k->vals : 0;
    while (v && index--)
        v = v->next;
    return v;
}

int reg_set(struct rkey *k, const char *name, uint32_t type, const void *data, uint32_t len)
{
    if (!k)
        return -1;
    if (!name)
        name = "";
    int sz = type == REG_SZ || type == REG_EXPAND_SZ;
    const uint8_t *d = data;
    uint32_t n = cfg_strlen(name);
    if (n > REG_MAX_NAME || len > REG_MAX_DATA + (uint32_t)sz)
        return -2;
    uint32_t add = sz && (!len || d[len - 1]) ? 1 : 0;
    if (len + add > REG_MAX_DATA + (uint32_t)sz)
        return -2;

    /* One block per value. Put the data first so DWORDs stay aligned.
     * Keep the original spelling and position on a case-insensitive
     * update. Either argument may still point into the old value. */
    struct rval **pp = &k->vals;
    while (*pp && cfg_stricmp((*pp)->name, name))
        pp = &(*pp)->next;
    struct rval *old = *pp;
    struct rval *v = cfg_alloc(sizeof *v + len + add + 1 + n + 1);
    if (!v)
        return -1;
    v->next = old ? old->next : 0;
    v->type = type;
    v->len = len + add;
    v->data = (uint8_t *)(v + 1);
    cfg_memcpy(v->data, d, len);
    v->data[len] = 0;
    v->data[v->len] = 0;
    v->name = (char *)v->data + v->len + 1;
    cfg_memcpy(v->name, old ? old->name : name, n + 1);
    *pp = v;
    cfg_free(old);
    return 0;
}

int reg_set_str(struct rkey *k, const char *name, const char *s)
{
    return reg_set(k, name, REG_SZ, s, cfg_strlen(s) + 1);
}

INIT int reg_set_dword(struct rkey *k, const char *name, uint32_t v)
{
    uint8_t b[4] = { (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24) };
    return reg_set(k, name, REG_DWORD, b, 4);
}

const char *reg_str(struct rkey *k, const char *name)
{
    struct rval *v = reg_value(k, name);
    return v && (v->type == REG_SZ || v->type == REG_EXPAND_SZ) ? (const char *)v->data : 0;
}

int reg_delete_value(struct rkey *k, const char *name)
{
    if (!name)
        name = "";
    for (struct rval **pp = k ? &k->vals : 0; pp && *pp; pp = &(*pp)->next)
        if (!cfg_stricmp((*pp)->name, name)) {
            struct rval *v = *pp;
            *pp = v->next;
            cfg_free(v);
            return 0;
        }
    return -1;
}

static void free_key(struct rkey *k)
{
    while (k->child) {
        struct rkey *c = k->child;
        k->child = c->next;
        free_key(c);
    }
    while (k->vals)
        reg_delete_value(k, k->vals->name);
    if (k != &root)
        cfg_free(k);
}

int reg_delete_key(struct rkey *k)
{
    if (!k || k == &root || k->parent == &root)
        return -1;
    for (struct rkey **pp = &k->parent->child; *pp; pp = &(*pp)->next)
        if (*pp == k) {
            *pp = k->next;
            free_key(k);
            return 0;
        }
    return -1;
}

void reg_clear(void)
{
    if (!hklm)
        return;
    free_key(&root);
    hklm = hku = hkdd = 0;
}

INIT uint32_t reg_key_path(struct rkey *k, char *buf, uint32_t cap)
{
    if (!k || k == &root) {
        if (cap)
            buf[0] = 0;
        return 0;
    }
    uint32_t n = reg_key_path(k->parent, buf, cap);
    if (k->parent != &root) {
        if (n + 1 < cap)
            buf[n] = '\\';
        n++;
    }
    for (const char *p = k->name; *p; p++, n++)
        if (n + 1 < cap)
            buf[n] = *p;
    if (cap)
        buf[n < cap ? n : cap - 1] = 0;
    return n;
}

/* ------------------------------------------------------ REGEDIT4 text */

static INIT int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    c = lower(c);
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

/* hex digits at *p */
static INIT uint32_t hex_number(char **p)
{
    uint32_t v = 0;
    for (int d; (d = hexval(**p)) >= 0; ++*p)
        v = v << 4 | (uint32_t)d;
    return v;
}

static char *skip_blanks(char *p)
{
    while (*p == ' ' || *p == '\t')
        p++;
    return p;
}

/* The string after a quote at *p, its escapes taken out in place; *p goes
 * past the closing quote, or to the end if there is none. Returns its
 * length. */
static INIT uint32_t unquote(char **p, int *closed)
{
    char *s = *p, *o = s, *q = s;
    while (*q && *q != '"') {
        if (*q == '\\' && q[1])
            q++;
        *o++ = *q++;
    }
    *closed = *q == '"';
    *p = q + *closed;
    *o = 0;
    return (uint32_t)(o - s);
}

/* One logical line (continuations joined) parsed into the tree. */
static INIT int load_line(char *l, struct rkey **cur)
{
    l = skip_blanks(l);
    if (!*l || *l == ';' || !cfg_strnicmp(l, "REGEDIT", 7))
        return 0;
    if (*l == '[') {
        char *e = l + 1;
        while (*e && *e != ']')
            e++;
        if (!*e)
            return 1;
        *e = 0;
        if (l[1] == '-') {
            reg_delete_key(reg_open_path(l + 2, 0));
            *cur = 0;
            return 0;
        }
        *cur = reg_open_path(l + 1, 1);
        return !*cur;
    }
    if (!*cur)
        return 1;
    /* name */
    char *name, *p;
    int closed;
    if (*l == '@') {
        name = (char *)"";
        p = l + 1;
    } else if (*l == '"') {
        name = p = l + 1;
        unquote(&p, &closed);
        if (!closed)
            return 1;
    } else
        return 1;
    p = skip_blanks(p);
    if (*p++ != '=')
        return 1;
    p = skip_blanks(p);
    if (*p == '-')
        return reg_delete_value(*cur, name), 0;
    if (*p == '"') {
        char *s = ++p;
        uint32_t n = unquote(&p, &closed);
        return reg_set(*cur, name, REG_SZ, s, n + 1) != 0;
    }
    if (!cfg_strnicmp(p, "dword:", 6)) {
        p += 6;
        return reg_set_dword(*cur, name, hex_number(&p)) != 0;
    }
    uint32_t type = REG_BINARY;
    if (!cfg_strnicmp(p, "hex(", 4)) {
        p += 4;
        type = hex_number(&p);
        if (*p++ != ')')
            return 1;
    } else if (!cfg_strnicmp(p, "hex", 3))
        p += 3;
    else
        return 1;
    if (*p++ != ':')
        return 1;
    /* the name may live inside l: copy it before the bytes overwrite l */
    char *nm = cfg_strdup(name);
    if (!nm)
        return 1;
    uint8_t *out = (uint8_t *)l;        /* bytes in place: the text is longer */
    uint32_t n = 0;
    while (*p) {
        int hi = hexval(p[0]), lo = hi >= 0 ? hexval(p[1]) : -1;
        if (lo < 0) {
            p++;
            continue;
        }
        out[n++] = (uint8_t)(hi << 4 | lo);
        p += 2;
    }
    int r = reg_set(*cur, nm, type, out, n) != 0;
    cfg_free(nm);
    return r;
}

INIT uint32_t reg_load(const char *text, uint32_t len)
{
    reg_root();
    struct rkey *cur = 0;
    uint32_t bad = 0, i = 0;
    while (i < len) {
        /* gather a logical line: a trailing backslash continues it (hex data) */
        uint32_t n = 0;
        char *l = 0;
        for (;;) {
            uint32_t s = i;
            while (i < len && text[i] != '\n' && text[i] != '\r')
                i++;
            uint32_t e = i;
            while (i < len && (text[i] == '\r' || text[i] == '\n')) {
                if (text[i++] == '\n')
                    break;
            }
            int cont = e > s && text[e - 1] == '\\' && n + (e - s) > 0;
            /* a string value may end in a backslash only escaped (\\"), so
             * a bare trailing backslash outside quotes continues hex data */
            if (cont) {
                uint32_t q = 0;
                for (uint32_t k = s; k < e; k++)
                    if (text[k] == '"' && (k == s || text[k - 1] != '\\'))
                        q ^= 1;
                if (q)
                    cont = 0;
            }
            uint32_t take = cont ? e - s - 1 : e - s;
            char *nl = cfg_alloc(n + take + 1);
            if (!nl) {
                cfg_free(l);
                return bad + 1;
            }
            if (l)
                cfg_memcpy(nl, l, n);
            cfg_memcpy(nl + n, text + s, take);
            n += take;
            nl[n] = 0;
            cfg_free(l);
            l = nl;
            if (!cont || i >= len)
                break;
            while (i < len && (text[i] == ' ' || text[i] == '\t'))
                i++;
        }
        bad += (uint32_t)load_line(l, &cur);
        cfg_free(l);
    }
    return bad;
}

struct out { char *buf; uint32_t cap, n; };

static void put(struct out *o, char c)
{
    if (o->n < o->cap)
        o->buf[o->n] = c;
    o->n++;
}

static void puts_(struct out *o, const char *s)
{
    while (*s)
        put(o, *s++);
}

static void put_quoted(struct out *o, const char *s, uint32_t n)
{
    put(o, '"');
    for (uint32_t i = 0; i < n && s[i]; i++) {
        if (s[i] == '"' || s[i] == '\\')
            put(o, '\\');
        put(o, s[i]);
    }
    put(o, '"');
}

static void put_hex(struct out *o, uint32_t v, int digits)
{
    while (digits--)
        put(o, "0123456789abcdef"[(v >> (digits * 4)) & 15]);
}

static int printable(const struct rval *v)
{
    if (v->type != REG_SZ || !v->len || v->data[v->len - 1])
        return 0;
    for (uint32_t i = 0; i + 1 < v->len; i++)
        if (!v->data[i] || v->data[i] == '\n' || v->data[i] == '\r')
            return 0;
    return 1;
}

static void save_key(struct out *o, struct rkey *k)
{
    char path[512];
    reg_key_path(k, path, sizeof path);
    puts_(o, "\r\n[");
    puts_(o, path);
    puts_(o, "]\r\n");
    for (struct rval *v = k->vals; v; v = v->next) {
        if (*v->name)
            put_quoted(o, v->name, ~0u);
        else
            put(o, '@');
        put(o, '=');
        if (printable(v))
            put_quoted(o, (const char *)v->data, v->len);
        else if (v->type == REG_DWORD && v->len == 4) {
            puts_(o, "dword:");
            put_hex(o, (uint32_t)v->data[0] | (uint32_t)v->data[1] << 8 |
                       (uint32_t)v->data[2] << 16 | (uint32_t)v->data[3] << 24, 8);
        } else {
            if (v->type == REG_BINARY)
                puts_(o, "hex:");
            else {
                puts_(o, "hex(");
                put_hex(o, v->type, v->type > 15 ? 8 : 1);
                puts_(o, "):");
            }
            for (uint32_t i = 0; i < v->len; i++) {
                if (i)
                    put(o, ',');
                if (i && i % 24 == 0)
                    puts_(o, "\\\r\n  ");
                put_hex(o, v->data[i], 2);
            }
        }
        puts_(o, "\r\n");
    }
    for (struct rkey *c = k->child; c; c = c->next)
        save_key(o, c);
}

uint32_t reg_save(char *buf, uint32_t cap)
{
    struct out o = { buf, cap, 0 };
    reg_root();
    puts_(&o, "REGEDIT4\r\n");
    for (struct rkey *c = hklm->child; c; c = c->next)
        save_key(&o, c);
    for (struct rkey *c = hku->child; c; c = c->next)
        save_key(&o, c);
    if (o.n < cap)
        buf[o.n] = 0;
    return o.n;
}
