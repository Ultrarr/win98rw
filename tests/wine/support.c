/* support.c - linked into each Wine test program (scripts/winetest.sh):
 * the debug-string helpers Wine's runtime has, and the functions newer
 * than Windows 98 that the tests import, resolved when they are called so
 * that the programs also load on Windows 98 (a function the system lacks
 * answers as the documentation says for an unsupported call).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <objbase.h>
#include <stdio.h>
#include <string.h>
#include <ctype.h>

struct __wine_debug_channel;

/* wine_dbg_sprintf and friends keep their strings here for a while */
static char ring[16384];
static unsigned ring_pos;

const char *__cdecl __wine_dbg_strdup(const char *s)
{
    size_t n = strlen(s) + 1;
    if (n > 2048)
        n = 2048;
    if (ring_pos + n > sizeof ring)
        ring_pos = 0;
    char *d = ring + ring_pos;
    memcpy(d, s, n);
    d[n - 1] = 0;
    ring_pos += n;
    return d;
}
unsigned char __cdecl __wine_dbg_get_channel_flags(struct __wine_debug_channel *c) { (void)c; return 0; }
int __cdecl __wine_dbg_output(const char *s) { return fputs(s, stdout); }
int __cdecl __wine_dbg_header(int cls, struct __wine_debug_channel *c, const char *f)
{
    (void)cls; (void)c; (void)f;
    return 0;
}
int WINAPI __wine_dbg_write(const char *s, unsigned n) { return fwrite(s, 1, n, stdout); }

/* an import of the program, defined here: the program calls through it */
#define LATE(ret, conv, name, decorated, args, params, fallback)              \
    static ret conv late_##name args                                         \
    {                                                                        \
        static ret (conv *fn) args;                                          \
        static int looked;                                                   \
        if (!looked) {                                                       \
            fn = (void *)GetProcAddress(GetModuleHandleA(DLL_##name), #name); \
            looked = 1;                                                      \
        }                                                                    \
        if (fn)                                                              \
            return fn params;                                                \
        fallback;                                                            \
    }                                                                        \
    void *imp_##name __asm__(decorated) = (void *)late_##name;

#define DLL_IsWow64Process "kernel32.dll"
LATE(BOOL, WINAPI, IsWow64Process, "__imp__IsWow64Process@8", (HANDLE p, BOOL *w), (p, w),
     { SetLastError(ERROR_CALL_NOT_IMPLEMENTED); return FALSE; })
#define DLL_CoGetApartmentType "ole32.dll"
LATE(HRESULT, WINAPI, CoGetApartmentType, "__imp__CoGetApartmentType@8", (APTTYPE *t, APTTYPEQUALIFIER *q),
     (t, q), { return E_NOTIMPL; })

/* MSVCRT of Windows 98 has no _strtoi64 and _strtoui64 (MinGW's strtoll
 * and sscanf call them, also as strtoll and strtoull) */
static unsigned long long strtou64(const char *s, char **end, int base, int *neg)
{
    unsigned long long v = 0;
    const char *p = s;
    while (isspace((unsigned char)*p))
        p++;
    *neg = 0;
    if (*p == '-' || *p == '+')
        *neg = *p++ == '-';
    if ((base == 0 || base == 16) && p[0] == '0' && (p[1] | 32) == 'x') {
        p += 2;
        base = 16;
    } else if (base == 0)
        base = *p == '0' ? 8 : 10;
    const char *digits = p;
    for (;; p++) {
        int d = isdigit((unsigned char)*p) ? *p - '0' : isalpha((unsigned char)*p) ? (*p | 32) - 'a' + 10 : 99;
        if (d >= base)
            break;
        v = v * base + d;
    }
    if (end)
        *end = (char *)(p == digits ? s : p);
    return v;
}
long long __cdecl my_strtoi64(const char *s, char **end, int base) __asm__("__strtoi64");
long long __cdecl my_strtoi64(const char *s, char **end, int base)
{
    int neg;
    unsigned long long v = strtou64(s, end, base, &neg);
    return neg ? -(long long)v : (long long)v;
}
unsigned long long __cdecl my_strtoui64(const char *s, char **end, int base) __asm__("__strtoui64");
unsigned long long __cdecl my_strtoui64(const char *s, char **end, int base)
{
    int neg;
    unsigned long long v = strtou64(s, end, base, &neg);
    return neg ? -v : v;
}
long long __cdecl strtoll(const char *restrict s, char **restrict end, int base) { return my_strtoi64(s, end, base); }
unsigned long long __cdecl strtoull(const char *restrict s, char **restrict end, int base) { return my_strtoui64(s, end, base); }
void *imp_strtoi64 __asm__("__imp___strtoi64") = (void *)my_strtoi64;
void *imp_strtoui64 __asm__("__imp___strtoui64") = (void *)my_strtoui64;
