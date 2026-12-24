/* The registry through ADVAPI32 loaded at run time (advreg.h).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "advreg.h"
#pragma GCC optimize("Os")

int reg_from(struct reg *r, HMODULE a)
{
    if (!a)
        return 0;
    r->open = (void *)GetProcAddress(a, "RegOpenKeyExA");
    r->create = (void *)GetProcAddress(a, "RegCreateKeyA");
    r->query = (void *)GetProcAddress(a, "RegQueryValueExA");
    r->set = (void *)GetProcAddress(a, "RegSetValueExA");
    r->key = (void *)GetProcAddress(a, "RegEnumKeyA");
    r->value = (void *)GetProcAddress(a, "RegEnumValueA");
    r->close = (void *)GetProcAddress(a, "RegCloseKey");
    return r->open && r->create && r->query && r->set && r->key && r->value && r->close;
}

int reg_find(struct reg *r) { return reg_from(r, LoadLibraryA("ADVAPI32.DLL")); }

int reg_value(const struct reg *r, HKEY root, const char *key, const char *name, DWORD *type, void *out, DWORD n)
{
    HKEY k;
    if (r->open(root, key, 0, KEY_READ, &k))
        return -1;
    LONG e = r->query(k, name, NULL, type, out, &n);
    r->close(k);
    return e ? -1 : (int)n;
}

int reg_text(const struct reg *r, HKEY root, const char *key, const char *name, char *out, DWORD n)
{
    DWORD type = 0;
    int l = reg_value(r, root, key, name, &type, out, n), ok = l >= 0 && type == REG_SZ;
    out[!ok ? 0 : (DWORD)l < n ? (DWORD)l : n - 1] = 0;
    return ok;
}

int reg_key(const struct reg *r, HKEY root, const char *key, DWORD i, char *out, DWORD n)
{
    HKEY k;
    if (r->open(root, key, 0, KEY_READ, &k))
        return 0;
    LONG e = r->key(k, i, out, n);
    r->close(k);
    return !e;
}
