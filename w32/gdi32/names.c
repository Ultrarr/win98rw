/* GDI32.DLL for win98rw: names of files and switches of the environment.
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
