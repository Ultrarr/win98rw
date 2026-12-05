/* SPDX-License-Identifier: GPL-2.0-or-later
 * The INF directives that edit text files line by line (see dosedit.h):
 *   UpdateIniFields  fields of one INI line ("drivers=a.dll b.dll")
 *   UpdateAutoBat    AUTOEXEC.BAT: CmdAdd, CmdDelete, UnSet, PrefixPath,
 *                    RemOldPath, TmpDir
 *   UpdateCfgSys     CONFIG.SYS (FDCONFIG.SYS on win98rw, FreeDOS reads it
 *                    first): DevRename, DevDelete, DevAddDev, Buffers,
 *                    Files, Stacks, LastDrive
 * Syntax from the Windows 95 Resource Kit appendix on INF files and the
 * DDK's INF reference; the order of each section's work (renames, then
 * deletes, then adds) is theirs. Where they say nothing, our choices are
 * marked "our choice" and listed in docs/DRIVERPACK.md. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "dosedit.h"

/* ------------------------------------------------------------ lines */

struct lines {
    int n, cap;
    char **l;
};

static void lines_add(struct lines *t, int at, const char *s)
{
    if (t->n == t->cap) {
        t->cap = t->cap ? t->cap * 2 : 32;
        t->l = realloc(t->l, (size_t)t->cap * sizeof *t->l);
    }
    if (at < 0 || at > t->n)
        at = t->n;
    memmove(t->l + at + 1, t->l + at, (size_t)(t->n - at) * sizeof *t->l);
    t->l[at] = strdup(s);
    t->n++;
}

static void lines_del(struct lines *t, int at)
{
    free(t->l[at]);
    memmove(t->l + at, t->l + at + 1, (size_t)(t->n - at - 1) * sizeof *t->l);
    t->n--;
}

static void lines_set(struct lines *t, int at, const char *s)
{
    free(t->l[at]);
    t->l[at] = strdup(s);
}

static void lines_free(struct lines *t)
{
    for (int i = 0; i < t->n; i++)
        free(t->l[i]);
    free(t->l);
    memset(t, 0, sizeof *t);
}

/* A file as lines (CR/LF or LF; a DOS end-of-file ^Z ends it). A missing
 * file is no lines. */
static void lines_read(struct lines *t, const char *path)
{
    memset(t, 0, sizeof *t);
    FILE *f = fopen(path, "rb");
    if (!f)
        return;
    char buf[1024];
    size_t n = 0;
    int c;
    for (;;) {
        c = fgetc(f);
        if (c == EOF || c == 0x1A || c == '\n') {
            if (n && buf[n - 1] == '\r')
                n--;
            buf[n] = 0;
            if (c != EOF && c != 0x1A)
                lines_add(t, -1, buf);
            else if (n)
                lines_add(t, -1, buf);
            n = 0;
            if (c != '\n')
                break;
        } else if (n + 1 < sizeof buf)
            buf[n++] = (char)c;
    }
    fclose(f);
}

static int lines_write(struct lines *t, const char *path)
{
    FILE *f = fopen(path, "wb");
    if (!f)
        return -1;
    for (int i = 0; i < t->n; i++)
        fprintf(f, "%s\r\n", t->l[i]);
    return fclose(f);
}

static int ieq(const char *a, const char *b)
{
    for (; *a && tolower((unsigned char)*a) == tolower((unsigned char)*b); a++, b++)
        ;
    return tolower((unsigned char)*a) == tolower((unsigned char)*b);
}

static int ieqn(const char *a, const char *b, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i]))
            return 0;
        if (!a[i])
            return 1;
    }
    return 1;
}

static const char *skipws(const char *s)
{
    while (*s == ' ' || *s == '\t')
        s++;
    return s;
}

/* ------------------------------------------------------------ UpdateIniFields */

/* '*' matches any run of characters (flags bit 0); else literal. */
static int wild(const char *p, const char *s)
{
    if (!*p)
        return !*s;
    if (*p == '*')
        return wild(p + 1, s) || (*s && wild(p, s + 1));
    return *s && tolower((unsigned char)*p) == tolower((unsigned char)*s) && wild(p + 1, s + 1);
}

static int field_eq(const char *f, const char *want, int wildcards)
{
    return wildcards ? wild(want, f) : ieq(f, want);
}

/* The new value of a line: fields split at blanks and commas, old replaced
 * by new or removed, new appended when old is not given (or, our choice,
 * when old is given but not there). Joined with the line's own separator
 * (the first one found; flags bit 1 picks ',' or ' ' for a line of one
 * field). A comment after ';' is dropped, as the documentation says. */
static char *fields_edit(const char *val, const char *old, const char *nw, int flags)
{
    char *v = strdup(val), *semi = strchr(v, ';');
    if (semi)
        *semi = 0;
    char sep = flags & 2 ? ',' : ' ';
    const char *p = skipws(v);
    p += strcspn(p, " \t,");
    if (*p) {
        const char *q = skipws(p);
        if (*q == ',')
            q = skipws(q + 1);
        if (*q)                         /* a second field: its separator */
            sep = *p == ',' || *skipws(p) == ',' ? ',' : ' ';
    }
    char *f[128];
    int n = 0;
    for (char *t = strtok(v, " \t,"); t && n < 127; t = strtok(0, " \t,"))
        f[n++] = t;
    int has_new = 0;
    for (int i = 0; i < n; i++)
        if (nw && *nw && ieq(f[i], nw))
            has_new = 1;
    for (int i = 0; i < n; i++) {
        if (old && *old && field_eq(f[i], old, flags & 1)) {
            if (nw && *nw && !has_new) {
                f[i] = (char *)nw;
                has_new = 1;
            } else {
                memmove(f + i, f + i + 1, (size_t)(n - i - 1) * sizeof *f);
                n--;
                i--;
            }
        }
    }
    if (nw && *nw && !has_new && n < 127)
        f[n++] = (char *)nw;
    size_t len = 1;
    for (int i = 0; i < n; i++)
        len += strlen(f[i]) + 1;
    char *out = calloc(1, len), *o = out;
    for (int i = 0; i < n; i++) {
        if (i)
            *o++ = sep;
        strcpy(o, f[i]);
        o += strlen(o);
    }
    free(v);
    return out;
}

int dos_ini_fields(const char *path, const char *sec, const char *key, const char *old,
                   const char *nw, int flags)
{
    struct lines t;
    lines_read(&t, path);
    int in = 0, seen = 0, end = -1, secline = -1;
    for (int i = 0; i < t.n; i++) {
        const char *s = skipws(t.l[i]);
        if (*s == '[') {
            const char *e = strchr(s, ']');
            in = e && (size_t)(e - s - 1) == strlen(sec) && ieqn(s + 1, sec, strlen(sec));
            if (in)
                secline = i;
            continue;
        }
        if (!in)
            continue;
        if (*s && *s != ';')
            end = i;
        const char *eq = strchr(s, '=');
        if (!eq)
            continue;
        size_t kl = (size_t)(eq - s);
        while (kl && (s[kl - 1] == ' ' || s[kl - 1] == '\t'))
            kl--;
        if (kl != strlen(key) || !ieqn(s, key, kl))
            continue;
        char *val = fields_edit(skipws(eq + 1), old, nw, flags);
        char *nl = malloc(kl + strlen(val) + 2);
        sprintf(nl, "%.*s=%s", (int)kl, s, val);
        lines_set(&t, i, nl);
        free(nl);
        free(val);
        seen = 1;
    }
    if (!seen && nw && *nw) {           /* our choice: a missing line is added */
        char *nl = malloc(strlen(key) + strlen(nw) + 2);
        sprintf(nl, "%s=%s", key, nw);
        if (secline < 0) {
            char *sl = malloc(strlen(sec) + 3);
            sprintf(sl, "[%s]", sec);
            lines_add(&t, -1, sl);
            free(sl);
            lines_add(&t, -1, nl);
        } else
            lines_add(&t, (end >= 0 ? end : secline) + 1, nl);
        free(nl);
    }
    int r = lines_write(&t, path);
    lines_free(&t);
    return r;
}

/* ------------------------------------------------------------ commands */

/* The program a line runs: "@C:\DOS\FOO.EXE /x" and "LH FOO" -> "FOO";
 * buf gets it, without path and extension. */
static const char *cmd_of(const char *line, char *buf, size_t cap)
{
    const char *s = skipws(line);
    if (*s == '@')
        s = skipws(s + 1);
    for (int pass = 0; pass < 2; pass++) {
        size_t n = strcspn(s, " \t/");
        if ((n == 2 && ieqn(s, "LH", 2)) || (n == 8 && ieqn(s, "LOADHIGH", 8)))
            s = skipws(s + n);
    }
    size_t n = strcspn(s, " \t/,");
    const char *b = s;
    for (const char *p = s; p < s + n; p++)
        if (*p == '\\' || *p == ':')
            b = p + 1;
    n -= (size_t)(b - s);
    const char *dot = memchr(b, '.', n);
    if (dot)
        n = (size_t)(dot - b);
    if (n >= cap)
        n = cap - 1;
    memcpy(buf, b, n);
    buf[n] = 0;
    return buf;
}

static int same_cmd(const char *line, const char *name)
{
    char a[80], b[80];
    cmd_of(line, a, sizeof a);
    cmd_of(name, b, sizeof b);
    return *a && ieq(a, b);
}

/* "SET NAME=..." of a variable, or 0 */
static int is_set(const char *line, const char *var)
{
    const char *s = skipws(line);
    if (*s == '@')
        s = skipws(s + 1);
    if (!ieqn(s, "SET", 3) || (s[3] != ' ' && s[3] != '\t'))
        return 0;
    s = skipws(s + 3);
    size_t n = strlen(var);
    return ieqn(s, var, n) && (skipws(s + n)[0] == '=');
}

/* The PATH line: "PATH a;b" or "SET PATH=a;b"; *val gets where the list
 * starts. */
static int path_line(const char *line, const char **val)
{
    const char *s = skipws(line);
    if (*s == '@')
        s = skipws(s + 1);
    if (is_set(line, "PATH")) {
        *val = skipws(strchr(s, '=') + 1);
        return 1;
    }
    if (ieqn(s, "PATH", 4) && (s[4] == ' ' || s[4] == '\t' || s[4] == '=')) {
        s = skipws(s + 4);
        if (*s == '=')
            s = skipws(s + 1);
        *val = s;
        return 1;
    }
    return 0;
}

/* The line before which new commands go: the one that starts win98rw
 * (W98RW, W32RUN) or Windows (WIN), so that a DOS driver's set-up runs
 * before them; else the end. Our choice: Windows 98 has no such line. */
static int insert_point(struct lines *t)
{
    for (int i = 0; i < t->n; i++)
        if (same_cmd(t->l[i], "W98RW") || same_cmd(t->l[i], "W32RUN") || same_cmd(t->l[i], "WIN"))
            return i;
    return t->n;
}

static void path_edit(struct lines *t, const char *dir, int add)
{
    for (int i = 0; i < t->n; i++) {
        const char *val;
        if (!path_line(t->l[i], &val))
            continue;
        size_t head = (size_t)(val - t->l[i]);
        char *list = strdup(val), *out = calloc(1, strlen(val) + strlen(dir) + 4);
        if (add)
            strcpy(out, dir);
        char d[260];
        snprintf(d, sizeof d, "%s", dir);
        size_t dn = strlen(d);
        while (dn > 3 && d[dn - 1] == '\\')
            d[--dn] = 0;
        for (char *e = strtok(list, ";"); e; e = strtok(0, ";")) {
            char x[260];                /* compared without a trailing \ */
            snprintf(x, sizeof x, "%s", e);
            size_t n = strlen(x);
            while (n > 3 && (x[n - 1] == '\\' || x[n - 1] == ' '))
                x[--n] = 0;
            if (!*x || ieq(x, d))
                continue;
            if (*out)
                strcat(out, ";");
            strcat(out, e);
        }
        char *nl = malloc(head + strlen(out) + 1);
        sprintf(nl, "%.*s%s", (int)head, t->l[i], out);
        lines_set(t, i, nl);
        free(nl);
        free(out);
        free(list);
        return;
    }
    if (add) {                          /* no PATH line yet */
        char nl[300];
        snprintf(nl, sizeof nl, "PATH %s", dir);
        lines_add(t, insert_point(t), nl);
    }
}

int dos_autobat(const char *path, const struct dos_entry *e, int n)
{
    struct lines t;
    lines_read(&t, path);
    for (int i = 0; i < n; i++)         /* deletes first, as documented */
        if (ieq(e[i].key, "CmdDelete") && e[i].a)
            for (int k = 0; k < t.n; k++)
                if (same_cmd(t.l[k], e[i].a))
                    lines_del(&t, k--);
    for (int i = 0; i < n; i++) {
        const char *k = e[i].key, *a = e[i].a;
        if (!a || !*a)
            continue;
        if (ieq(k, "UnSet")) {
            for (int j = 0; j < t.n; j++)
                if (is_set(t.l[j], a))
                    lines_del(&t, j--);
        } else if (ieq(k, "PrefixPath")) {
            path_edit(&t, a, 1);
            if (e[i].b && *e[i].b)
                path_edit(&t, e[i].b, 1);
        } else if (ieq(k, "RemOldPath")) {
            path_edit(&t, a, 0);
            if (e[i].b && *e[i].b)
                path_edit(&t, e[i].b, 0);
        } else if (ieq(k, "TmpDir")) {
            char d[300], nl[320];
            snprintf(d, sizeof d, "%s%s%s", a, e[i].b && *e[i].b ? "\\" : "", e[i].b ? e[i].b : "");
            for (int j = 0; j < t.n; j++)
                if (is_set(t.l[j], "TEMP") || is_set(t.l[j], "TMP"))
                    lines_del(&t, j--);
            int at = insert_point(&t);
            snprintf(nl, sizeof nl, "SET TEMP=%s", d);
            lines_add(&t, at, nl);
            snprintf(nl, sizeof nl, "SET TMP=%s", d);
            lines_add(&t, at + 1, nl);
        }
    }
    for (int i = 0; i < n; i++) {       /* then the adds */
        if (!ieq(e[i].key, "CmdAdd") || !e[i].a || !*e[i].a)
            continue;
        char nl[400];
        snprintf(nl, sizeof nl, "%s%s%s", e[i].a, e[i].b && *e[i].b ? " " : "", e[i].b ? e[i].b : "");
        int have = 0;
        /* our choice: a command already there with the same arguments is
         * not added twice ("SET X=1" is matched as a whole line) */
        for (int j = 0; j < t.n; j++)
            if (ieq(skipws(t.l[j]), nl))
                have = 1;
        if (!have)
            lines_add(&t, insert_point(&t), nl);
    }
    int r = lines_write(&t, path);
    lines_free(&t);
    return r;
}

/* ------------------------------------------------------------ CONFIG.SYS */

/* The driver a DEVICE=/DEVICEHIGH=/INSTALL=/INSTALLHIGH= line loads:
 * *drv gets where the driver's name starts, the keyword's length is
 * returned (0: not such a line). */
static size_t dev_line(const char *line, const char **drv)
{
    static const char *const kw[] = { "DEVICEHIGH", "DEVICE", "INSTALLHIGH", "INSTALL" };
    const char *s = skipws(line);
    for (unsigned i = 0; i < sizeof kw / sizeof *kw; i++) {
        size_t n = strlen(kw[i]);
        if (ieqn(s, kw[i], n)) {
            const char *p = skipws(s + n);
            if (*p != '=')
                continue;
            p = skipws(p + 1);
            /* DEVICEHIGH may carry /L:... first */
            while (*p == '/') {
                p += strcspn(p, " \t");
                p = skipws(p);
            }
            *drv = p;
            return n;
        }
    }
    return 0;
}

static int same_driver(const char *line, const char *name)
{
    const char *d;
    if (!dev_line(line, &d))
        return 0;
    char a[80], b[80];
    size_t n = strcspn(d, " \t");
    const char *base = d;
    for (const char *p = d; p < d + n; p++)
        if (*p == '\\' || *p == ':')
            base = p + 1;
    snprintf(a, sizeof a, "%.*s", (int)(d + n - base), base);
    const char *nb = strrchr(name, '\\');
    snprintf(b, sizeof b, "%s", nb ? nb + 1 : name);
    return ieq(a, b);
}

/* KEY=value lines (FILES=40): the number, -1 if missing; *at its line */
static long cfg_num(struct lines *t, const char *key, int *at)
{
    size_t n = strlen(key);
    for (int i = 0; i < t->n; i++) {
        const char *s = skipws(t->l[i]);
        if (ieqn(s, key, n) && skipws(s + n)[0] == '=') {
            *at = i;
            return strtol(skipws(skipws(s + n) + 1), 0, 10);
        }
    }
    *at = -1;
    return -1;
}

int dos_cfgsys(const char *path, const struct dos_entry *e, int n, const char *dosdir)
{
    struct lines t;
    lines_read(&t, path);
    /* renames, then deletes, then adds (the documented order) */
    for (int i = 0; i < n; i++) {
        if (!ieq(e[i].key, "DevRename") || !e[i].a || !e[i].b)
            continue;
        for (int k = 0; k < t.n; k++) {
            const char *d;
            if (!same_driver(t.l[k], e[i].a) || !dev_line(t.l[k], &d))
                continue;
            size_t dn = strcspn(d, " \t");
            const char *base = d;
            for (const char *p = d; p < d + dn; p++)
                if (*p == '\\' || *p == ':')
                    base = p + 1;
            char nl[400];
            snprintf(nl, sizeof nl, "%.*s%s%s", (int)(base - t.l[k]), t.l[k], e[i].b, d + dn);
            lines_set(&t, k, nl);
        }
    }
    for (int i = 0; i < n; i++)
        if (ieq(e[i].key, "DevDelete") && e[i].a)
            for (int k = 0; k < t.n; k++)
                if (same_driver(t.l[k], e[i].a))
                    lines_del(&t, k--);
    for (int i = 0; i < n; i++) {
        const char *k = e[i].key;
        if (ieq(k, "DevAddDev") && e[i].a && *e[i].a) {
            int have = 0;
            for (int j = 0; j < t.n; j++)
                if (same_driver(t.l[j], e[i].a))
                    have = 1;
            if (have)
                continue;
            /* our choice: a bare file name is the copy in the Windows
             * directory (where a driver's DOS part is put) */
            char drv[300], nl[500];
            if (strchr(e[i].a, '\\') || strchr(e[i].a, ':'))
                snprintf(drv, sizeof drv, "%s", e[i].a);
            else
                snprintf(drv, sizeof drv, "%s%s", dosdir, e[i].a);
            const char *kw = e[i].b && *e[i].b ? e[i].b : "device";
            char KW[20];
            snprintf(KW, sizeof KW, "%s", kw);
            for (char *p = KW; *p; p++)
                *p = (char)toupper((unsigned char)*p);
            snprintf(nl, sizeof nl, "%s=%s%s%s", KW, drv, e[i].d && *e[i].d ? " " : "", e[i].d ? e[i].d : "");
            int front = e[i].c && atoi(e[i].c) == 1;
            lines_add(&t, front ? 0 : -1, nl);
        } else if (ieq(k, "Files") || ieq(k, "Buffers") || ieq(k, "Stacks")) {
            if (!e[i].a)
                continue;
            int at;
            long have = cfg_num(&t, k, &at), want = strtol(e[i].a, 0, 10);
            /* our choice: a number is raised, never lowered; STACKS takes
             * "n,size" and is set as given */
            char nl[100], KW[20];
            snprintf(KW, sizeof KW, "%s", k);
            for (char *p = KW; *p; p++)
                *p = (char)toupper((unsigned char)*p);
            snprintf(nl, sizeof nl, "%s=%s%s%s", KW, e[i].a, e[i].b ? "," : "", e[i].b ? e[i].b : "");
            if (at < 0)
                lines_add(&t, -1, nl);
            else if (ieq(k, "Stacks") || want > have)
                lines_set(&t, at, nl);
        } else if (ieq(k, "LastDrive") && e[i].a && isalpha((unsigned char)e[i].a[0])) {
            int at = -1;
            size_t kn = 9;
            for (int j = 0; j < t.n; j++) {
                const char *s = skipws(t.l[j]);
                if (ieqn(s, "LASTDRIVE", kn) && skipws(s + kn)[0] == '=')
                    at = j;
            }
            char want = (char)toupper((unsigned char)e[i].a[0]), nl[20];
            snprintf(nl, sizeof nl, "LASTDRIVE=%c", want);
            if (at < 0)
                lines_add(&t, -1, nl);
            else {
                const char *v = skipws(skipws(skipws(t.l[at]) + kn) + 1);
                if (toupper((unsigned char)*v) < want)      /* raised only */
                    lines_set(&t, at, nl);
            }
        }
    }
    int r = lines_write(&t, path);
    lines_free(&t);
    return r;
}
