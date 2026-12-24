/* USER32.DLL for win98rw: the registry for the settings (params.c), the
 * keyboard layouts (kbd.c) and the display (display.c). ADVAPI32 is not
 * linked: it is there from reg_begin to reg_end.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"
#include "../lib/advreg.h"

static struct reg reg;

HMODULE reg_begin(void)
{
    HMODULE a = LoadLibraryA("ADVAPI32.DLL");
    if (!reg.close)
        reg_from(&reg, a);
    return a;
}
void reg_end(HMODULE a) { FreeLibrary(a); }

int reg_get(HKEY root, const char *key, const char *name, DWORD *type, void *b, DWORD cb)
{
    return reg_value(&reg, root, key, name, type, b, cb);
}
int reg_str(HKEY root, const char *key, const char *name, char *b, DWORD cap) { return reg_text(&reg, root, key, name, b, cap); }
int reg_subkey(HKEY root, const char *key, DWORD i, char *b, DWORD cap) { return reg_key(&reg, root, key, i, b, cap); }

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
