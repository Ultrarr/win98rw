/* USER32.DLL for win98rw: the registry for the settings (params.c), the
 * keyboard layouts (kbd.c) and the display (display.c). ADVAPI32 is not
 * linked: it is there from reg_begin to reg_end.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

static struct {
    LONG (WINAPI *open)(HKEY, LPCSTR, DWORD, REGSAM, PHKEY);
    LONG (WINAPI *create)(HKEY, LPCSTR, PHKEY);
    LONG (WINAPI *query)(HKEY, LPCSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
    LONG (WINAPI *set)(HKEY, LPCSTR, DWORD, DWORD, const BYTE *, DWORD);
    LONG (WINAPI *subkey)(HKEY, DWORD, LPSTR, DWORD);
    LONG (WINAPI *close)(HKEY);
} reg;

HMODULE reg_begin(void)
{
    HMODULE a = LoadLibraryA("ADVAPI32.DLL");
    if (a && !reg.close) {
        reg.open = (void *)GetProcAddress(a, "RegOpenKeyExA");
        reg.create = (void *)GetProcAddress(a, "RegCreateKeyA");
        reg.query = (void *)GetProcAddress(a, "RegQueryValueExA");
        reg.set = (void *)GetProcAddress(a, "RegSetValueExA");
        reg.subkey = (void *)GetProcAddress(a, "RegEnumKeyA");
        reg.close = (void *)GetProcAddress(a, "RegCloseKey");
    }
    return a;
}
void reg_end(HMODULE a) { FreeLibrary(a); }

int reg_get(HKEY root, const char *key, const char *name, DWORD *type, void *b, DWORD cb)
{
    HKEY k;
    if (reg.open(root, key, 0, KEY_READ, &k))
        return -1;
    LONG e = reg.query(k, name, NULL, type, b, &cb);
    reg.close(k);
    return e ? -1 : (int)cb;
}

int reg_str(HKEY root, const char *key, const char *name, char *b, DWORD cap)
{
    DWORD type;
    int n = reg_get(root, key, name, &type, b, cap - 1);
    if (n < 0 || type != REG_SZ)
        return 0;
    b[n] = 0;
    return 1;
}

int reg_subkey(HKEY root, const char *key, DWORD i, char *b, DWORD cap)
{
    HKEY k;
    if (reg.open(root, key, 0, KEY_READ, &k))
        return 0;
    LONG e = reg.subkey(k, i, b, cap);
    reg.close(k);
    return !e;
}

int reg_put(HKEY root, const char *key, const char *name, DWORD type, const void *b, DWORD cb)
{
    HKEY k;
    int ok = 0;
    HMODULE a = reg_begin();
    if (!a)
        return 0;
    if (!reg.create(root, key, &k)) {
        ok = !reg.set(k, name, 0, type, b, cb);
        reg.close(k);
    }
    reg_end(a);
    return ok;
}

int reg_put_str(HKEY root, const char *key, const char *name, const char *s)
{
    return reg_put(root, key, name, REG_SZ, s, (DWORD)strlen(s) + 1);
}
