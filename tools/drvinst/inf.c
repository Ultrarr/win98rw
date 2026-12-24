/* SPDX-License-Identifier: GPL-2.0-or-later
 * INF file parser (see inf.h). Plain C with stdio, built for Win32
 * (DRVINST.EXE on our MSVCRT.DLL) and for the host (unit tests, images). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "inf.h"

int inf_ieq(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
            return 0;
    return !*a && !*b;
}

int inf_ieqn(const char *a, const char *b, size_t n)
{
    for (; n; a++, b++, n--) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
            return 0;
        if (!*a)
            break;
    }
    return 1;
}

void inf_upper(char *s)
{
    for (; *s; s++)
        *s = (char)toupper((unsigned char)*s);
}

size_t inf_dir_len(const char *path)
{
    size_t n = strlen(path);
    while (n && path[n - 1] != '\\' && path[n - 1] != '/')
        n--;
    return !n && path[0] && path[1] == ':' ? 2 : n;
}

static char *dupn(const char *s, size_t n)
{
    char *p = malloc(n + 1);
    if (p) {
        memcpy(p, s, n);
        p[n] = 0;
    }
    return p;
}

static char *trim(char *s)
{
    while (*s == ' ' || *s == '\t')
        s++;
    size_t n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t'))
        s[--n] = 0;
    return s;
}

/* raw logical lines of a section before substitution */
struct rawsect { char *name; int n, cap; char **lines; };

static void addline(struct rawsect *r, char *l)
{
    if (r->n == r->cap) {
        r->cap = r->cap ? r->cap * 2 : 8;
        r->lines = realloc(r->lines, (size_t)r->cap * sizeof *r->lines);
    }
    r->lines[r->n++] = l;
}

/* Splits on commas outside quotes (and on the first '=' outside quotes
 * when eq is given: *eq gets the key). Returns the fields, quotes kept. */
static char **split(char *l, int *nf, char **key)
{
    char **f = 0;
    int n = 0, cap = 0, q = 0;
    char *start = l;
    if (key)
        *key = 0;
    for (char *p = l;; p++) {
        if (*p == '"')
            q ^= 1;
        else if (key && !*key && !q && *p == '=' && f == 0) {
            *p = 0;
            *key = trim(start);
            start = p + 1;
            continue;
        }
        if (!*p || (*p == ',' && !q)) {
            int end = !*p;
            *p = 0;
            if (n == cap) {
                cap = cap ? cap * 2 : 4;
                f = realloc(f, (size_t)cap * sizeof *f);
            }
            f[n++] = trim(start);
            start = p + 1;
            if (end)
                break;
        }
    }
    if (n == 1 && !*f[0] && !(key && *key)) {
        n = 0;
    }
    *nf = n;
    return f;
}

struct strtab { int n; char **k, **v; };

static const char *lookup(struct strtab *t, const char *k, size_t kn)
{
    for (int i = 0; i < t->n; i++)
        if (strlen(t->k[i]) == kn && inf_ieqn(t->k[i], k, kn))
            return t->v[i];
    return 0;
}

/* Substitutes %name%, %NN% (directory ids) and %% and removes quotes
 * ("" inside quotes is one quote). */
static char *subst(const char *s, struct strtab *t, inf_dirid_fn dirid, void *ctx)
{
    size_t cap = strlen(s) * 2 + 16, n = 0;
    char *o = malloc(cap);
    int q = 0;
    while (*s) {
        const char *add = s;            /* what goes out, the character itself */
        size_t an = 1;
        if (*s == '"') {
            if (q && s[1] == '"') {
                s += 2;
            } else {
                q ^= 1; s++;
                continue;
            }
        } else if (*s == '%') {
            const char *e = strchr(s + 1, '%');
            if (e == s + 1) {
                s += 2;
            } else if (e) {
                size_t kn = (size_t)(e - s - 1);
                int digits = 1;
                for (size_t i = 0; i < kn; i++)
                    if (!isdigit((unsigned char)s[1 + i]))
                        digits = 0;
                add = digits && dirid ? dirid(atoi(s + 1), ctx) : lookup(t, s + 1, kn);
                if (add)
                    an = strlen(add);
                else {                  /* unknown: keep the text */
                    add = s;
                    an = kn + 2;
                }
                s = e + 1;
            } else
                s++;
        } else
            s++;
        if (n + an + 1 > cap) {
            cap = (n + an + 1) * 2;
            o = realloc(o, cap);
        }
        memcpy(o + n, add, an);
        n += an;
    }
    o[n] = 0;
    return o;
}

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

struct inf *inf_load(const char *path, inf_dirid_fn dirid, void *ctx)
{
    unsigned long len;
    char *text = drv_read_file(path, &len);
    if (!text)
        return 0;
    struct rawsect *rs = 0;
    int nrs = 0;
    struct rawsect *cur = 0;
    size_t i = 0;
    while (i < len) {
        /* a logical line: comments outside quotes cut, '\' at the end joins */
        char *l = 0;
        size_t ln = 0;
        for (;;) {
            size_t s = i;
            while (i < len && text[i] != '\n' && text[i] != '\r' && text[i] != 0x1A)
                i++;
            size_t e = i;
            while (i < len && (text[i] == '\r' || text[i] == '\n' || text[i] == 0x1A))
                if (text[i++] == '\n')
                    break;
            int q = 0;
            size_t k = s;
            for (; k < e; k++) {
                if (text[k] == '"')
                    q ^= 1;
                else if (text[k] == ';' && !q)
                    break;
            }
            e = k;
            while (e > s && (text[e - 1] == ' ' || text[e - 1] == '\t'))
                e--;
            int cont = e > s && text[e - 1] == '\\' && !q;
            if (cont)
                e--;
            l = realloc(l, ln + (e - s) + 1);
            memcpy(l + ln, text + s, e - s);
            ln += e - s;
            l[ln] = 0;
            if (!cont || i >= len)
                break;
        }
        char *t = trim(l);
        if (!*t) {
            free(l);
            continue;
        }
        if (*t == '[') {
            char *e = strchr(t, ']');
            if (e) {
                *e = 0;
                char *name = trim(t + 1);
                cur = 0;
                for (int j = 0; j < nrs; j++)   /* repeated sections merge */
                    if (inf_ieq(rs[j].name, name))
                        cur = &rs[j];
                if (!cur) {
                    rs = realloc(rs, (size_t)(nrs + 1) * sizeof *rs);
                    cur = &rs[nrs++];
                    memset(cur, 0, sizeof *cur);
                    cur->name = strdup(name);
                }
            }
            free(l);
            continue;
        }
        if (cur) {
            memmove(l, t, strlen(t) + 1);
            addline(cur, l);
        } else
            free(l);
    }
    free(text);

    /* [Strings] first, quotes removed from the values */
    struct strtab st = { 0, 0, 0 };
    for (int j = 0; j < nrs; j++)
        if (inf_ieq(rs[j].name, "Strings"))
            for (int k = 0; k < rs[j].n; k++) {
                char *copy = strdup(rs[j].lines[k]), *key;
                int nf;
                char **f = split(copy, &nf, &key);
                if (key && nf >= 1) {
                    st.k = realloc(st.k, (size_t)(st.n + 1) * sizeof *st.k);
                    st.v = realloc(st.v, (size_t)(st.n + 1) * sizeof *st.v);
                    st.k[st.n] = strdup(key);
                    /* the whole right side: a string may contain commas */
                    char *eq = strchr(rs[j].lines[k], '=');
                    st.v[st.n] = subst(trim(eq + 1), 0, 0, 0);
                    st.n++;
                }
                free(f);
                free(copy);
            }

    struct inf *inf = calloc(1, sizeof *inf);
    inf->n = nrs;
    inf->s = calloc((size_t)(nrs ? nrs : 1), sizeof *inf->s);
    inf->path = strdup(path);
    inf->dir = dupn(path, inf_dir_len(path));
    for (int j = 0; j < nrs; j++) {
        struct inf_sect *s = &inf->s[j];
        s->name = rs[j].name;
        s->n = rs[j].n;
        s->l = calloc((size_t)(s->n ? s->n : 1), sizeof *s->l);
        for (int k = 0; k < s->n; k++) {
            struct inf_line *L = &s->l[k];
            char *key;
            int nf;
            L->raw = strdup(rs[j].lines[k]);
            char **f = split(rs[j].lines[k], &nf, &key);
            L->key = key ? subst(key, &st, dirid, ctx) : 0;
            L->nf = nf;
            L->f = calloc((size_t)(nf ? nf : 1), sizeof *L->f);
            for (int m = 0; m < nf; m++)
                L->f[m] = subst(f[m], &st, dirid, ctx);
            free(f);
            free(rs[j].lines[k]);
        }
        free(rs[j].lines);
    }
    free(rs);
    for (int k = 0; k < st.n; k++) {
        free(st.k[k]);
        free(st.v[k]);
    }
    free(st.k);
    free(st.v);
    return inf;
}

void inf_free(struct inf *inf)
{
    if (!inf)
        return;
    for (int j = 0; j < inf->n; j++) {
        struct inf_sect *s = &inf->s[j];
        for (int k = 0; k < s->n; k++) {
            free(s->l[k].key);
            for (int m = 0; m < s->l[k].nf; m++)
                free(s->l[k].f[m]);
            free(s->l[k].f);
            free(s->l[k].raw);
        }
        free(s->l);
        free(s->name);
    }
    free(inf->s);
    free(inf->dir);
    free(inf->path);
    free(inf);
}

struct inf_sect *inf_section(struct inf *inf, const char *name)
{
    for (int j = 0; j < inf->n; j++)
        if (inf_ieq(inf->s[j].name, name))
            return &inf->s[j];
    return 0;
}

const char *inf_value(struct inf *inf, const char *sect, const char *key)
{
    struct inf_sect *s = inf_section(inf, sect);
    for (int k = 0; s && k < s->n; k++)
        if (s->l[k].key && inf_ieq(s->l[k].key, key))
            return s->l[k].nf ? s->l[k].f[0] : "";
    return 0;
}
