/* mkreg: Windows 95/98 registry files (SYSTEM.DAT, USER.DAT) from REGEDIT4
 * text and back, with the registry code of the kernel (common/reg.c,
 * common/creg.c).
 *
 *   mkreg [-s SYSTEM.DAT] [-u USER.DAT] [-i] file.reg...
 *       imports the .REG files and writes the hives (HKEY_LOCAL_MACHINE
 *       to SYSTEM.DAT, HKEY_USERS to USER.DAT); with -i the hives are
 *       read first when they exist, so the files add to them
 *   mkreg -d [-s SYSTEM.DAT] [-u USER.DAT]
 *       reads the hives and prints them as REGEDIT4 text
 *   mkreg -r [-s SYSTEM.DAT] [-u USER.DAT]
 *       reads the hives and writes them again (a format test)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../common/reg.h"
#include "../../common/creg.h"

static size_t allocated;
void *cfg_alloc(uint32_t n)
{
    size_t *p = malloc(n + sizeof(size_t));
    if (!p)
        return NULL;
    *p = n;
    allocated += n;
    return p + 1;
}
void cfg_free(void *p)
{
    if (p) {
        size_t *q = (size_t *)p - 1;
        allocated -= *q;
        free(q);
    }
}

static uint8_t *slurp(const char *path, uint32_t *n)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc((size_t)sz + 1);
    if (b && fread(b, 1, (size_t)sz, f) != (size_t)sz) {
        free(b);
        b = NULL;
    }
    fclose(f);
    if (b)
        *n = (uint32_t)sz;
    return b;
}

static int load(uint32_t hkey, const char *path, int must)
{
    uint32_t n;
    uint8_t *b = slurp(path, &n);
    if (!b) {
        if (must)
            fprintf(stderr, "mkreg: cannot read %s\n", path);
        return !must;
    }
    int r = creg_load(reg_predef(hkey), b, n);
    free(b);
    if (r)
        fprintf(stderr, "mkreg: %s: %s\n", path, r == CREG_BAD ? "not a registry file" : "out of memory");
    return !r;
}

static int save(uint32_t hkey, const char *path)
{
    const struct rkey *k = reg_predef(hkey);
    uint32_t n = creg_save(k, NULL, 0);
    uint8_t *b = n ? malloc(n) : NULL;
    if (!b || creg_save(k, b, n) != n)
        return 0;
    FILE *f = fopen(path, "wb");
    int ok = f && fwrite(b, 1, n, f) == n;
    if (f && fclose(f))
        ok = 0;
    free(b);
    if (!ok)
        fprintf(stderr, "mkreg: cannot write %s\n", path);
    return ok;
}

int main(int argc, char **argv)
{
    const char *sys = NULL, *usr = NULL;
    int dump = 0, incr = 0, resave = 0, i;
    for (i = 1; i < argc && argv[i][0] == '-'; i++) {
        if (!strcmp(argv[i], "-s") && i + 1 < argc) sys = argv[++i];
        else if (!strcmp(argv[i], "-u") && i + 1 < argc) usr = argv[++i];
        else if (!strcmp(argv[i], "-d")) dump = 1;
        else if (!strcmp(argv[i], "-i")) incr = 1;
        else if (!strcmp(argv[i], "-r")) resave = 1;
        else {
            fprintf(stderr, "usage: mkreg [-s SYSTEM.DAT] [-u USER.DAT] [-i] file.reg...\n"
                            "       mkreg -d|-r [-s SYSTEM.DAT] [-u USER.DAT]\n");
            return 2;
        }
    }
    reg_root();
    int must = dump || resave;
    if ((dump || incr || resave) &&
        ((sys && !load(HKEY_LOCAL_MACHINE, sys, must)) || (usr && !load(HKEY_USERS, usr, must))))
        return 1;
    if (dump) {
        fprintf(stderr, "mkreg: %zu bytes in the tree\n", allocated);
        uint32_t n = reg_save(NULL, 0);
        char *t = malloc(n + 1);
        if (!t)
            return 1;
        reg_save(t, n + 1);
        fwrite(t, 1, n, stdout);
        free(t);
        return 0;
    }
    for (; i < argc; i++) {
        uint32_t n;
        char *t = (char *)slurp(argv[i], &n);
        if (!t) {
            fprintf(stderr, "mkreg: cannot read %s\n", argv[i]);
            return 1;
        }
        uint32_t bad = reg_load(t, n);
        free(t);
        if (bad) {
            fprintf(stderr, "mkreg: %s: %u line(s) not understood\n", argv[i], bad);
            return 1;
        }
    }
    if ((sys && !save(HKEY_LOCAL_MACHINE, sys)) || (usr && !save(HKEY_USERS, usr)))
        return 1;
    return 0;
}
