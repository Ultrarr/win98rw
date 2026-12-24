/* GDI32.DLL for win98rw: names of files, strings of the registry and
 * switches of the environment.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"
#pragma GCC optimize("Os")        /* at the start: small rather than fast */

int env_is(const char *name, char c)
{
    char v[16];
    DWORD n = GetEnvironmentVariableA(name, v, sizeof v);
    return n && n < sizeof v && v[0] == c;
}

int path_join(char *out, unsigned n, const char *dir, const char *file)
{
    unsigned d = strlen(dir), f = strlen(file), sep = d && dir[d - 1] != '\\';
    if (d + sep + f + 1 > n)
        return 0;
    memcpy(out, dir, d);
    out[d] = '\\';
    memcpy(out + d + sep, file, f + 1);
    return 1;
}

int path_own(char *dir)
{
    if (!GetModuleFileNameA(GetModuleHandleA("GDI32.DLL"), dir, MAX_PATH))
        return 0;
    char *name = (char *)path_base(dir);
    *name = 0;
    return name != dir;
}

int path_ends(const char *path, const char *ext)
{
    unsigned l = strlen(path), e = strlen(ext);
    return l > e && !stricmp_(path + l - e, ext);
}

HANDLE file_open(const char *path)
{
    return CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
}

/* ADVAPI32 is there in every GUI process, for the keyboard layouts */
int reg_find(struct reg *r)
{
    HMODULE a = LoadLibraryA("ADVAPI32.DLL");
    if (!a)
        return 0;
    r->open = (void *)GetProcAddress(a, "RegOpenKeyExA");
    r->query = (void *)GetProcAddress(a, "RegQueryValueExA");
    r->set = (void *)GetProcAddress(a, "RegSetValueExA");
    r->key = (void *)GetProcAddress(a, "RegEnumKeyA");
    r->value = (void *)GetProcAddress(a, "RegEnumValueA");
    r->close = (void *)GetProcAddress(a, "RegCloseKey");
    return r->open && r->query && r->set && r->key && r->value && r->close;
}

int reg_text(const struct reg *r, HKEY root, const char *key, const char *name, char *out, DWORD n)
{
    HKEY k;
    DWORD type = 0, cb = n - 1;
    out[0] = 0;
    if (r->open(root, key, 0, KEY_READ, &k))
        return 0;
    LONG err = r->query(k, name, NULL, &type, (BYTE *)out, &cb);
    r->close(k);
    int ok = !err && type == REG_SZ && cb < n;
    out[ok ? cb : 0] = 0;
    return ok;
}
