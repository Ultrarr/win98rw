/* .REG files (REGEDIT4): import and export.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "regtext.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const struct { const char *name, *shortname; HKEY key; } roots[] = {
    { "HKEY_CLASSES_ROOT", "HKCR", HKEY_CLASSES_ROOT },
    { "HKEY_CURRENT_USER", "HKCU", HKEY_CURRENT_USER },
    { "HKEY_LOCAL_MACHINE", "HKLM", HKEY_LOCAL_MACHINE },
    { "HKEY_USERS", "HKU", HKEY_USERS },
    { "HKEY_CURRENT_CONFIG", "HKCC", HKEY_CURRENT_CONFIG },
    { "HKEY_DYN_DATA", "HKDD", HKEY_DYN_DATA },
};

static int up(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }

static int prefix_eq(const char *s, const char *p, unsigned *n)
{
    unsigned i = 0;
    for (; p[i]; i++)
        if (up((unsigned char)s[i]) != p[i])
            return 0;
    if (s[i] && s[i] != '\\')
        return 0;
    *n = i;
    return 1;
}

HKEY rt_root(const char *path, const char **rest)
{
    unsigned n;
    for (unsigned i = 0; i < sizeof roots / sizeof roots[0]; i++)
        if (prefix_eq(path, roots[i].name, &n) || prefix_eq(path, roots[i].shortname, &n)) {
            path += n;
            while (*path == '\\')
                path++;
            if (rest)
                *rest = path;
            return roots[i].key;
        }
    return NULL;
}

const char *rt_root_name(HKEY root)
{
    for (unsigned i = 0; i < sizeof roots / sizeof roots[0]; i++)
        if (roots[i].key == root)
            return roots[i].name;
    return "?";
}

const char *rt_root_at(unsigned i) { return i < sizeof roots / sizeof roots[0] ? roots[i].name : NULL; }

/* ------------------------------------------------------------ import */

static int hexval(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    c = up(c);
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* the buffer for one logical line (continuations joined) and value data */
#define LINE_MAX 65536u
static char line[LINE_MAX];
static BYTE data[LINE_MAX];

/* Parses "..." at *p into out (escapes \\ and \"); returns its length or
 * -1, *p after the closing quote. */
static int parse_string(const char **p, char *out, unsigned max)
{
    const char *s = *p;
    unsigned n = 0;
    if (*s++ != '"')
        return -1;
    while (*s && *s != '"') {
        char c = *s++;
        if (c == '\\' && (*s == '\\' || *s == '"'))
            c = *s++;
        if (n + 1 >= max)
            return -1;
        out[n++] = c;
    }
    if (*s != '"')
        return -1;
    out[n] = 0;
    *p = s + 1;
    return (int)n;
}

static int set_value(HKEY k, const char *name, const char *p)
{
    while (*p == ' ' || *p == '\t')
        p++;
    if (*p == '-' && !p[1])
        return RegDeleteValueA(k, name) == ERROR_SUCCESS || 1;
    if (*p == '"') {
        int n = parse_string(&p, (char *)data, LINE_MAX);
        if (n < 0)
            return 0;
        return RegSetValueExA(k, name, 0, REG_SZ, data, (DWORD)n + 1) == ERROR_SUCCESS;
    }
    if (!strncmp(p, "dword:", 6)) {
        DWORD v = 0;
        int digits = 0;
        for (p += 6; hexval((unsigned char)*p) >= 0; p++, digits++)
            v = v << 4 | (DWORD)hexval((unsigned char)*p);
        if (!digits || digits > 8)
            return 0;
        return RegSetValueExA(k, name, 0, REG_DWORD, (BYTE *)&v, 4) == ERROR_SUCCESS;
    }
    if (!strncmp(p, "hex", 3)) {
        DWORD type = REG_BINARY;
        p += 3;
        if (*p == '(') {
            type = 0;
            for (p++; hexval((unsigned char)*p) >= 0; p++)
                type = type * 16 + (DWORD)hexval((unsigned char)*p);
            if (*p++ != ')')
                return 0;
        }
        if (*p++ != ':')
            return 0;
        DWORD n = 0;
        while (*p) {
            while (*p == ' ' || *p == '\t' || *p == ',')
                p++;
            if (!*p)
                break;
            int a = hexval((unsigned char)p[0]), b = hexval((unsigned char)p[1]);
            if (a < 0 || b < 0 || n >= LINE_MAX)
                return 0;
            data[n++] = (BYTE)(a << 4 | b);
            p += 2;
        }
        return RegSetValueExA(k, name, 0, type, data, n) == ERROR_SUCCESS;
    }
    return 0;
}

/* next logical line from text; 0 at the end */
static int next_line(const char **pos, const char *end, unsigned *lineno)
{
    const char *s = *pos;
    unsigned n = 0;
    if (s >= end)
        return 0;
    for (;;) {
        (*lineno)++;
        const char *e = s;
        while (e < end && *e != '\n' && *e != '\r')
            e++;
        const char *b = s;
        if (n)                      /* a continuation: drop its indent */
            while (b < e && (*b == ' ' || *b == '\t'))
                b++;
        const char *t = e;
        while (t > b && (t[-1] == ' ' || t[-1] == '\t'))
            t--;
        /* hex data goes on after ",\" (or ":\" with nothing on the first line) */
        int cont = t - b >= 2 && t[-1] == '\\' && (t[-2] == ',' || t[-2] == ':');
        if (cont)
            t--;
        unsigned len = (unsigned)(t - b);
        if (n + len >= LINE_MAX - 1)
            len = LINE_MAX - 2 - n;
        memcpy(line + n, b, len);
        n += len;
        if (e < end && *e == '\r') e++;
        if (e < end && *e == '\n') e++;
        s = e;
        if (!cont || s >= end)
            break;
    }
    line[n] = 0;
    *pos = s;
    return 1;
}

int rt_import(const char *text, unsigned n, unsigned *errline)
{
    const char *pos = text, *end = text + n;
    unsigned lineno = 0;
    int errors = 0;
    HKEY cur = NULL;
    *errline = 0;
#define FAIL() do { errors++; if (!*errline) *errline = lineno; } while (0)
    while (next_line(&pos, end, &lineno)) {
        char *l = line;
        while (*l == ' ' || *l == '\t')
            l++;
        if (!*l || *l == ';')
            continue;
        if (!strncmp(l, "REGEDIT", 7) || !strncmp(l, "Windows Registry Editor", 23))
            continue;
        if (*l == '[') {
            if (cur)
                RegCloseKey(cur);
            cur = NULL;
            int del = l[1] == '-';
            char *name = l + 1 + del, *e = strchr(name, ']');
            if (!e) { FAIL(); continue; }
            *e = 0;
            const char *rest;
            HKEY root = rt_root(name, &rest);
            if (!root) { FAIL(); continue; }
            if (del) {
                if (*rest)
                    RegDeleteKeyA(root, rest);
                continue;
            }
            if (RegCreateKeyA(root, rest, &cur) != ERROR_SUCCESS) {
                cur = NULL;
                FAIL();
            }
            continue;
        }
        if (!cur) { FAIL(); continue; }
        const char *p = l;
        char vname[260];
        if (*p == '@') {
            vname[0] = 0;
            p++;
        } else if (parse_string(&p, vname, sizeof vname) < 0) {
            FAIL();
            continue;
        }
        while (*p == ' ' || *p == '\t')
            p++;
        if (*p++ != '=' || !set_value(cur, vname, p))
            FAIL();
    }
    if (cur)
        RegCloseKey(cur);
    return errors;
#undef FAIL
}

int rt_import_file(const char *file, unsigned *errline)
{
    FILE *f = fopen(file, "rb");
    if (!f)
        return RT_NOFILE;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *t = n >= 0 ? malloc((size_t)n + 1) : NULL;
    int e = t && fread(t, 1, (size_t)n, f) == (size_t)n ? rt_import(t, (unsigned)n, errline) : RT_NOFILE;
    free(t);
    fclose(f);
    return e;
}

/* ------------------------------------------------------------ export */

static void puts_(struct rt_out *o, const char *s) { o->write(o->ctx, s, (unsigned)strlen(s)); }

static void put_quoted(struct rt_out *o, const char *s, unsigned n)
{
    char buf[128];
    unsigned k = 0;
    buf[k++] = '"';
    for (unsigned i = 0; i < n; i++) {
        if (k > sizeof buf - 4) {
            o->write(o->ctx, buf, k);
            k = 0;
        }
        if (s[i] == '\\' || s[i] == '"')
            buf[k++] = '\\';
        buf[k++] = s[i];
    }
    buf[k++] = '"';
    o->write(o->ctx, buf, k);
}

void rt_format_value(const char *name, DWORD type, const BYTE *d, DWORD len, struct rt_out *o)
{
    static const char hx[] = "0123456789abcdef";
    unsigned col;
    if (!name || !*name) {
        puts_(o, "@=");
        col = 2;
    } else {
        put_quoted(o, name, (unsigned)strlen(name));
        puts_(o, "=");
        col = (unsigned)strlen(name) + 3;
    }
    /* a string is written as one when it has one zero, at its end */
    if (type == REG_SZ) {
        DWORD n = len && !d[len - 1] ? len - 1 : len;
        if (!memchr(d, 0, n)) {
            put_quoted(o, (const char *)d, n);
            puts_(o, "\r\n");
            return;
        }
    }
    if (type == REG_DWORD && len == 4) {
        char b[16];
        DWORD v = d[0] | d[1] << 8 | d[2] << 16 | (DWORD)d[3] << 24;
        memcpy(b, "dword:", 6);
        for (int i = 0; i < 8; i++)
            b[6 + i] = hx[(v >> (28 - 4 * i)) & 15];
        memcpy(b + 14, "\r\n", 2);
        o->write(o->ctx, b, 16);
        return;
    }
    if (type == REG_BINARY) {
        puts_(o, "hex:");
        col += 4;
    } else {
        char b[16];
        unsigned k = 0;
        memcpy(b, "hex(", 4);
        k = 4;
        if (type >= 16) b[k++] = hx[(type >> 4) & 15];
        b[k++] = hx[type & 15];
        b[k++] = ')';
        b[k++] = ':';
        o->write(o->ctx, b, k);
        col += k;
    }
    for (DWORD i = 0; i < len; i++) {
        char b[8];
        unsigned k = 0;
        b[k++] = hx[d[i] >> 4];
        b[k++] = hx[d[i] & 15];
        if (i + 1 < len)
            b[k++] = ',';
        if (i + 1 < len && col + k > 76) {
            b[k++] = '\\';
            o->write(o->ctx, b, k);
            puts_(o, "\r\n  ");
            col = 2;
            continue;
        }
        o->write(o->ctx, b, k);
        col += k;
    }
    puts_(o, "\r\n");
}

static char vname[260];

static LONG export_key(HKEY k, char *path, unsigned plen, struct rt_out *o)
{
    puts_(o, "[");
    o->write(o->ctx, path, plen);
    puts_(o, "]\r\n");
    for (DWORD i = 0;; i++) {
        DWORD nl = sizeof vname, dl = LINE_MAX, type;
        LONG r = RegEnumValueA(k, i, vname, &nl, NULL, &type, data, &dl);
        if (r == ERROR_NO_MORE_ITEMS)
            break;
        if (r != ERROR_SUCCESS)
            continue;
        rt_format_value(vname, type, data, dl, o);
    }
    puts_(o, "\r\n");
    for (DWORD i = 0;; i++) {
        char sub[260];
        if (RegEnumKeyA(k, i, sub, sizeof sub) != ERROR_SUCCESS)
            break;
        unsigned sl = (unsigned)strlen(sub);
        if (plen + 1 + sl >= 1024)
            continue;
        HKEY c;
        if (RegOpenKeyA(k, sub, &c) != ERROR_SUCCESS)
            continue;
        path[plen] = '\\';
        memcpy(path + plen + 1, sub, sl + 1);
        export_key(c, path, plen + 1 + sl, o);
        path[plen] = 0;
        RegCloseKey(c);
    }
    return ERROR_SUCCESS;
}

LONG rt_export(const char *keypath, struct rt_out *o, int header)
{
    static char path[1024];
    const char *rest;
    HKEY root = rt_root(keypath, &rest), k;
    if (!root)
        return ERROR_BADKEY;
    LONG r = RegOpenKeyA(root, rest, &k);
    if (r != ERROR_SUCCESS)
        return r;
    if (header)
        puts_(o, "REGEDIT4\r\n\r\n");
    const char *rn = rt_root_name(root);
    unsigned n = (unsigned)strlen(rn);
    memcpy(path, rn, n);
    if (*rest) {
        unsigned rl = (unsigned)strlen(rest);
        while (rl && rest[rl - 1] == '\\')
            rl--;
        if (n + 1 + rl < sizeof path) {
            path[n++] = '\\';
            memcpy(path + n, rest, rl);
            n += rl;
        }
    }
    path[n] = 0;
    r = export_key(k, path, n, o);
    RegCloseKey(k);
    return r;
}

static void to_file(void *ctx, const char *s, unsigned n) { fwrite(s, 1, n, (FILE *)ctx); }

LONG rt_export_file(const char *file, const char *key)
{
    FILE *f = fopen(file, "wb");
    if (!f)
        return RT_NOFILE;
    struct rt_out o = { to_file, f };
    LONG r = rt_export(key ? key : "HKEY_LOCAL_MACHINE", &o, 1);
    if (!r && !key)
        r = rt_export("HKEY_USERS", &o, 0);
    return fclose(f) && !r ? ERROR_WRITE_FAULT : r;
}
