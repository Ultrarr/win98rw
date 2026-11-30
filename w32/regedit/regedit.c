/* REGEDIT.EXE for win98rw: the registry editor.
 *
 *   REGEDIT                      the editor window (regwin.c); in text mode
 *                                when there is no display (W98RW_VIDEO=off)
 *   REGEDIT /C                   the editor in text mode: browse and change keys
 *   REGEDIT [/S] file.reg ...    import (/S: no message), as Windows 98
 *   REGEDIT /E file.reg [key]    export a key, or the whole registry
 *   REGEDIT /T                   the window's self-test (REGEDIT: PASS)
 *
 * Everything goes through ADVAPI32, so it edits the running registry; the
 * changed hives are written to SYSTEM.DAT / USER.DAT when REGEDIT ends.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "regtext.h"
#include "regwin.h"

static void out_file(void *ctx, const char *s, unsigned n) { fwrite(s, 1, n, (FILE *)ctx); }

static char *read_all(const char *path, unsigned *n)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = sz >= 0 ? malloc((size_t)sz + 1) : NULL;
    if (b && fread(b, 1, (size_t)sz, f) != (size_t)sz) {
        free(b);
        b = NULL;
    }
    fclose(f);
    if (b) {
        b[sz] = 0;
        *n = (unsigned)sz;
    }
    return b;
}

static int import(const char *path, int quiet)
{
    unsigned n, line;
    char *t = read_all(path, &n);
    if (!t) {
        printf("Cannot open %s\n", path);
        return 1;
    }
    int e = rt_import(t, n, &line);
    free(t);
    if (e)
        printf("%s: %d error(s), the first in line %u\n", path, e, line);
    else if (!quiet)
        printf("The information in %s has been entered into the registry.\n", path);
    return e ? 1 : 0;
}

static int export(const char *path, const char *key)
{
    FILE *f = fopen(path, "wb");
    if (!f) {
        printf("Cannot create %s\n", path);
        return 1;
    }
    struct rt_out o = { out_file, f };
    LONG r;
    if (key)
        r = rt_export(key, &o, 1);
    else if (!(r = rt_export("HKEY_LOCAL_MACHINE", &o, 1)))
        r = rt_export("HKEY_USERS", &o, 0);
    if (fclose(f) || r) {
        printf("Cannot export %s (error %ld)\n", key ? key : "the registry", (long)r);
        return 1;
    }
    return 0;
}

/* ------------------------------------------------------ interactive */

static char cur[1024] = "HKEY_LOCAL_MACHINE";

static void out_stdout(void *ctx, const char *s, unsigned n)
{
    (void)ctx;
    for (unsigned i = 0; i < n; i++)
        if (s[i] != '\r')
            putchar(s[i]);
}

/* next word of line (quotes group, "" stays a word); NULL at the end */
static char *word(char **p)
{
    char *s = *p;
    while (*s == ' ' || *s == '\t')
        s++;
    if (!*s)
        return NULL;
    char *w = s, *d = s;
    if (*s == '"') {
        for (s++; *s && *s != '"'; )
            *d++ = *s++;
        if (*s)
            s++;
    } else {
        while (*s && *s != ' ' && *s != '\t')
            *d++ = *s++;
        if (*s)
            s++;
    }
    *d = 0;
    *p = s;
    return w;
}

static HKEY open_cur(void)
{
    const char *rest;
    HKEY root = rt_root(cur, &rest), k;
    if (!root || RegOpenKeyA(root, rest, &k) != ERROR_SUCCESS)
        return NULL;
    return k;
}

static void list(void)
{
    HKEY k = open_cur();
    if (!k) {
        printf("Cannot open %s\n", cur);
        return;
    }
    char name[260];
    for (DWORD i = 0; RegEnumKeyA(k, i, name, sizeof name) == ERROR_SUCCESS; i++)
        printf("  [%s]\n", name);
    static BYTE data[65536];
    for (DWORD i = 0;; i++) {
        DWORD nl = sizeof name, dl = sizeof data, type;
        if (RegEnumValueA(k, i, name, &nl, NULL, &type, data, &dl) != ERROR_SUCCESS)
            break;
        struct rt_out o = { out_stdout, NULL };
        printf("  ");
        rt_format_value(name, type, data, dl, &o);
    }
    RegCloseKey(k);
}

static void cd(const char *to)
{
    char n[1024];
    if (!strcmp(to, "\\")) {
        char *s = strchr(cur, '\\');
        if (s)
            *s = 0;
        return;
    }
    if (!strcmp(to, "..")) {
        char *s = strrchr(cur, '\\');
        if (s)
            *s = 0;
        return;
    }
    if (rt_root(to, NULL))
        snprintf(n, sizeof n, "%s", to);
    else
        snprintf(n, sizeof n, "%s\\%s", cur, to);
    const char *rest;
    HKEY root = rt_root(n, &rest), k;
    if (!root || RegOpenKeyA(root, rest, &k) != ERROR_SUCCESS) {
        printf("No key %s\n", n);
        return;
    }
    RegCloseKey(k);
    snprintf(cur, sizeof cur, "%s%s%s", rt_root_name(root), *rest ? "\\" : "", rest);
    size_t l = strlen(cur);
    while (l && cur[l - 1] == '\\')
        cur[--l] = 0;
}

static void set(char *name, char *val)
{
    HKEY k = open_cur();
    if (!k) {
        printf("Cannot open %s\n", cur);
        return;
    }
    if (!strcmp(name, "@"))
        name = "";
    LONG r;
    if (!strncmp(val, "dword:", 6)) {
        DWORD v = (DWORD)strtoul(val + 6, NULL, 16);
        r = RegSetValueExA(k, name, 0, REG_DWORD, (BYTE *)&v, 4);
    } else if (!strncmp(val, "hex:", 4)) {
        BYTE b[1024];
        DWORD n = 0;
        for (char *p = val + 4; *p && n < sizeof b;) {
            char *e;
            unsigned long x = strtoul(p, &e, 16);
            if (e == p)
                break;
            b[n++] = (BYTE)x;
            p = *e == ',' ? e + 1 : e;
        }
        r = RegSetValueExA(k, name, 0, REG_BINARY, b, n);
    } else {
        r = RegSetValueExA(k, name, 0, REG_SZ, (BYTE *)val, (DWORD)strlen(val) + 1);
    }
    if (r)
        printf("Cannot set the value (error %ld)\n", (long)r);
    RegCloseKey(k);
}

static void help(void)
{
    printf("dir                    list the subkeys and values of the current key\n"
           "cd KEY | .. | \\        go to a subkey, up, or to the root\n"
           "                       (a full name like HKEY_CURRENT_USER\\Software works too)\n"
           "md KEY                 create a subkey\n"
           "rd KEY                 delete a subkey with everything under it\n"
           "set NAME VALUE         set a value: text, dword:1a2b or hex:01,02; @ is the default\n"
           "del NAME               delete a value\n"
           "import FILE.REG        merge a .REG file\n"
           "export FILE.REG [KEY]  write a key (default: the current one) as a .REG file\n"
           "save                   write the changed registry to SYSTEM.DAT and USER.DAT now\n"
           "exit                   save and quit\n"
           "Names with spaces go in quotes.\n");
}

static int interactive(void)
{
    char line[1100];
    printf("win98rw Registry Editor. Type HELP for the commands.\n");
    for (;;) {
        printf("%s> ", cur);
        fflush(stdout);
        if (!fgets(line, sizeof line, stdin))
            break;
        line[strcspn(line, "\r\n")] = 0;
        char *p = line, *cmd = word(&p);
        if (!cmd)
            continue;
        for (char *c = cmd; *c; c++)
            if (*c >= 'A' && *c <= 'Z')
                *c = (char)(*c + 32);
        char *a = word(&p), *b = word(&p);
        if (!strcmp(cmd, "exit") || !strcmp(cmd, "quit"))
            break;
        else if (!strcmp(cmd, "help") || !strcmp(cmd, "?"))
            help();
        else if (!strcmp(cmd, "dir") || !strcmp(cmd, "ls"))
            list();
        else if (!strcmp(cmd, "cd") && a)
            cd(a);
        else if (!strcmp(cmd, "cd"))
            printf("%s\n", cur);
        else if ((!strcmp(cmd, "md") || !strcmp(cmd, "rd")) && a) {
            HKEY k = open_cur(), c;
            LONG r = !k ? ERROR_BADKEY : cmd[0] == 'm' ? RegCreateKeyA(k, a, &c) : RegDeleteKeyA(k, a);
            if (!r && cmd[0] == 'm')
                RegCloseKey(c);
            if (k)
                RegCloseKey(k);
            if (r)
                printf("Cannot %s %s (error %ld)\n", cmd[0] == 'm' ? "create" : "delete", a, (long)r);
        } else if (!strcmp(cmd, "set") && a && b)
            set(a, b);
        else if (!strcmp(cmd, "del") && a) {
            HKEY k = open_cur();
            LONG r = k ? RegDeleteValueA(k, strcmp(a, "@") ? a : "") : ERROR_BADKEY;
            if (k)
                RegCloseKey(k);
            if (r)
                printf("No value %s\n", a);
        } else if (!strcmp(cmd, "import") && a)
            import(a, 0);
        else if (!strcmp(cmd, "export") && a) {
            char full[1024];
            if (b && !rt_root(b, NULL))
                snprintf(full, sizeof full, "%s\\%s", cur, b);
            else
                snprintf(full, sizeof full, "%s", b ? b : cur);
            if (!export(a, full))
                printf("%s written\n", a);
        } else if (!strcmp(cmd, "save")) {
            LONG r = RegFlushKey(HKEY_LOCAL_MACHINE);
            printf(r ? "Cannot save the registry (error %ld)\n" : "Saved\n", (long)r);
        } else
            printf("Unknown command or missing argument. Type HELP for the commands.\n");
    }
    return 0;
}

int main(int argc, char **argv)
{
    int quiet = 0, rc = 0, i = 1;
    if (argc < 2) {
        char v[8];
        DWORD n = GetEnvironmentVariableA("W98RW_VIDEO", v, sizeof v);
        int r = n && n < sizeof v && !_stricmp(v, "off") ? -1 : regwin_main(0);
        return r < 0 ? interactive() : r;
    }
    if (!_stricmp(argv[1], "/c") || !strcmp(argv[1], "-c"))
        return interactive();
    if (!_stricmp(argv[1], "/t") || !strcmp(argv[1], "-t"))
        return regwin_main(1) ? 1 : 0;
    if (!strcmp(argv[1], "/e") || !strcmp(argv[1], "/E") || !strcmp(argv[1], "-e")) {
        if (argc < 3) {
            printf("REGEDIT /E file.reg [key]\n");
            return 1;
        }
        return export(argv[2], argc > 3 ? argv[3] : NULL);
    }
    for (; i < argc; i++) {
        if (!strcmp(argv[i], "/s") || !strcmp(argv[i], "/S") || !strcmp(argv[i], "-s")) {
            quiet = 1;
            continue;
        }
        if (!strcmp(argv[i], "/?") || !strcmp(argv[i], "-h")) {
            printf("REGEDIT [/S] file.reg ...   import\n"
                   "REGEDIT /E file.reg [key]   export\n"
                   "REGEDIT                     the editor window\n"
                   "REGEDIT /C                  the editor in text mode\n");
            return 0;
        }
        rc |= import(argv[i], quiet);
    }
    return rc;
}
