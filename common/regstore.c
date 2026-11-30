/* SPDX-License-Identifier: GPL-2.0-or-later
 * The registry for the tools: the kernel's live registry or the hive
 * files (see regstore.h). Needs the C library (stdio). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "regstore.h"
#include "reg.h"
#include "creg.h"

static int live;
int regstore_live(void) { return live; }

static unsigned char *slurp(const char *path, uint32_t *n)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *b = sz >= 0 ? malloc((size_t)sz + 1) : NULL;
    if (b && fread(b, 1, (size_t)sz, f) != (size_t)sz) {
        free(b);
        b = NULL;
    }
    fclose(f);
    if (b) {
        b[sz] = 0;
        *n = (uint32_t)sz;
    }
    return b;
}

static void path_of(char *out, size_t cap, const char *windir, const char *name)
{
    snprintf(out, cap, "%s%s", windir, name);
}

static const char *const hive_name[2] = { "SYSTEM", "USER" };
static const uint32_t hive_root[2] = { HKEY_LOCAL_MACHINE, HKEY_USERS };

/* ------------------------------------------------- the live registry */

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

typedef LONG (WINAPI *get_hive_t)(DWORD hive, BYTE *buf, DWORD *len);

static get_hive_t get_hive(void)
{
    HMODULE m = LoadLibraryA("ADVAPI32.DLL");
    return m ? (get_hive_t)(void *)GetProcAddress(m, "W98RW_GetHive") : NULL;
}

static int live_load(void)
{
    get_hive_t gh = get_hive();
    if (!gh)
        return 0;
    for (int h = 0; h < 2; h++) {
        DWORD n = 0;
        if (gh((DWORD)h, NULL, &n) || !n)
            return 0;
        BYTE *b = malloc(n);
        if (!b || gh((DWORD)h, b, &n)) {
            free(b);
            return 0;
        }
        int r = creg_load(reg_predef(hive_root[h]), b, n);
        free(b);
        if (r)
            return 0;
    }
    return 1;
}

static int same(const struct rval *v, DWORD type, const BYTE *d, DWORD n)
{
    return v->type == type && v->len == n && !memcmp(v->data, d, n);
}

static BYTE vbuf[65536];
static char vname[260];

/* Makes the live key like k: values, then subkeys; only differences are
 * written. Returns the number of failed calls. */
static int sync_key(HKEY h, const struct rkey *k)
{
    int bad = 0;
    for (const struct rval *v = k->vals; v; v = v->next) {
        DWORD type, n = sizeof vbuf;
        if (RegQueryValueExA(h, v->name, NULL, &type, vbuf, &n) == ERROR_SUCCESS && same(v, type, vbuf, n))
            continue;
        if (RegSetValueExA(h, v->name, 0, v->type, v->data, v->len) != ERROR_SUCCESS)
            bad++;
    }
    for (DWORD i = 0;;) {
        DWORD nl = sizeof vname;
        if (RegEnumValueA(h, i, vname, &nl, NULL, NULL, NULL, NULL) != ERROR_SUCCESS)
            break;
        if (!reg_value((struct rkey *)k, vname) && RegDeleteValueA(h, vname) == ERROR_SUCCESS)
            continue;               /* the next value is now at i */
        i++;
    }
    for (const struct rkey *c = k->child; c; c = c->next) {
        HKEY ch;
        if (RegCreateKeyA(h, c->name, &ch) != ERROR_SUCCESS) {
            bad++;
            continue;
        }
        bad += sync_key(ch, c);
        RegCloseKey(ch);
    }
    for (DWORD i = 0;;) {
        char sub[260];
        if (RegEnumKeyA(h, i, sub, sizeof sub) != ERROR_SUCCESS)
            break;
        if (!reg_open((struct rkey *)k, sub, 0) && RegDeleteKeyA(h, sub) == ERROR_SUCCESS)
            continue;
        i++;
    }
    return bad;
}

static int live_save(void)
{
    int bad = 0;
    for (int h = 0; h < 2; h++)
        bad += sync_key((HKEY)(uintptr_t)hive_root[h], reg_predef(hive_root[h]));
    if (RegFlushKey(HKEY_LOCAL_MACHINE) != ERROR_SUCCESS)
        bad++;
    return bad ? -1 : 0;
}
#else
static int live_load(void) { return 0; }
static int live_save(void) { return -1; }
#endif

/* ---------------------------------------------------------- the files */

int regstore_load(const char *windir)
{
    char p[300];
    uint32_t n;
    int found = 0, bad = 0;
    reg_clear();
    reg_root();
    live = live_load();
    if (live)
        return 1;
    reg_clear();
    reg_root();
    /* SYSTEM.REG first: an import, the hives' values win */
    path_of(p, sizeof p, windir, "SYSTEM.REG");
    unsigned char *t = slurp(p, &n);
    if (t) {
        found = 1;
        if (reg_load((const char *)t, n))
            bad = 1;
        free(t);
    }
    for (int h = 0; h < 2; h++) {
        char name[16];
        snprintf(name, sizeof name, "%s.DAT", hive_name[h]);
        path_of(p, sizeof p, windir, name);
        if (!(t = slurp(p, &n)))
            continue;
        found = 1;
        if (creg_load(reg_predef(hive_root[h]), t, n))
            bad = 1;
        free(t);
    }
    return bad ? -1 : found;
}

/* writes name.$$$, keeps the old name.DAT as name.DA0, renames */
static int save_hive(const char *windir, int h)
{
    char tmp[300], dat[300], old[300], name[16];
    const struct rkey *k = reg_predef(hive_root[h]);
    uint32_t n = creg_save(k, NULL, 0);
    unsigned char *b = n ? malloc(n) : NULL;
    if (!b || creg_save(k, b, n) != n) {
        free(b);
        return -1;
    }
    snprintf(name, sizeof name, "%s.$$$", hive_name[h]);
    path_of(tmp, sizeof tmp, windir, name);
    snprintf(name, sizeof name, "%s.DAT", hive_name[h]);
    path_of(dat, sizeof dat, windir, name);
    snprintf(name, sizeof name, "%s.DA0", hive_name[h]);
    path_of(old, sizeof old, windir, name);
    FILE *f = fopen(tmp, "wb");
    int ok = f && fwrite(b, 1, n, f) == n;
    if (f && fclose(f))
        ok = 0;
    free(b);
    if (!ok) {
        remove(tmp);
        return -1;
    }
    remove(old);
    if (rename(dat, old))
        remove(dat);
    return rename(tmp, dat) ? -1 : 0;
}

int regstore_save(const char *windir)
{
    if (live)
        return live_save();
    if (save_hive(windir, 0) || save_hive(windir, 1))
        return -1;
    char p[300];
    path_of(p, sizeof p, windir, "SYSTEM.REG");
    remove(p);                      /* imported into the hives */
    return 0;
}
