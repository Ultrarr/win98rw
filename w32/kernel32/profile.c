/* KERNEL32.DLL for win98rw: INI files (GetPrivateProfileString and the
 * rest), on the parser and editor in common/ini.c.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"
#include "ini.h"

/* what common/ini.c needs from its user */
void *cfg_alloc(uint32_t n) { return HeapAlloc(GetProcessHeap(), 0, n ? n : 1); }
void cfg_free(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }
uint32_t cfg_strlen(const char *s) { return strlen(s); }
void cfg_memcpy(void *d, const void *s, uint32_t n) { memcpy(d, s, n); }
int cfg_strnicmp(const char *a, const char *b, uint32_t n)
{
    for (; n; n--, a++, b++) {
        int x = *a >= 'a' && *a <= 'z' ? *a - 32 : *a;
        int y = *b >= 'a' && *b <= 'z' ? *b - 32 : *b;
        if (x != y)
            return x - y;
        if (!x)
            break;
    }
    return 0;
}

/* %WINDIR% when set (W98RW sets nothing yet), else C:\WINDOWS */
EXPORT UINT WINAPI GetWindowsDirectoryA(LPSTR out, UINT size)
{
    char d[MAX_PATH];
    DWORD n = GetEnvironmentVariableA("WINDIR", d, sizeof d);
    if (!n || n >= sizeof d) {
        strcpy_(d, "C:\\WINDOWS");
        n = strlen(d);
    }
    if (n >= size)
        return n + 1;
    strcpy_(out, d);
    return n;
}

EXPORT UINT WINAPI GetSystemDirectoryA(LPSTR out, UINT size)
{
    char d[MAX_PATH];
    UINT n = GetWindowsDirectoryA(d, MAX_PATH - 8);
    if (!n || n >= MAX_PATH - 8)
        return 0;
    strcpy_(d + n, "\\SYSTEM");
    n += 7;
    if (n >= size)
        return n + 1;
    strcpy_(out, d);
    return n;
}

/* A name without a path is in the Windows directory, as in Windows */
static void ini_path(const char *file, char *out)
{
    const char *p = file;
    int has = 0;
    for (; *p; p++)
        if (*p == '\\' || *p == '/' || *p == ':')
            has = 1;
    out[0] = 0;
    if (!has && GetWindowsDirectoryA(out, MAX_PATH) && strlen(out) + strlen(file) + 2 < MAX_PATH) {
        u32 l = strlen(out);
        if (l && out[l - 1] != '\\')
            out[l++] = '\\';
        strcpy_(out + l, file);
    } else if (strlen(file) < MAX_PATH)
        strcpy_(out, file);
}

/* The whole file, prepared for lookups (or not); 0 if it is not there */
static char *load(const char *file, u32 *len, int prepare)
{
    char path[MAX_PATH];
    ini_path(file, path);
    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    DWORD n = GetFileSize(h, NULL), got = 0;
    char *b = cfg_alloc(n + 1);
    if (b && (!ReadFile(h, b, n, &got, NULL) || got != n)) {
        cfg_free(b);
        b = 0;
    }
    CloseHandle(h);
    if (!b)
        return 0;
    b[n] = 0;
    if (prepare)
        ini_prepare(b, n);
    *len = n;
    return b;
}

static DWORD copy_out(LPSTR out, DWORD size, const char *s, u32 n)
{
    if (!size)
        return 0;
    if (n > size - 1)
        n = size - 1;
    memcpy(out, s, n);
    out[n] = 0;
    return n;
}

/* Section or key names as "a\0b\0\0" */
static DWORD list_names(const char *b, u32 len, const char *sec, LPSTR out, DWORD size)
{
    DWORD o = 0;
    int in = 0;
    if (size < 2)
        return 0;
    for (u32 i = 0; i < len;) {
        const char *l = b + i;
        u32 n = strlen(l), s = 0, e;
        while (s < n && (l[s] == ' ' || l[s] == '\t'))
            s++;
        const char *name = 0;
        u32 nl = 0;
        if (l[s] == '[') {
            for (e = s + 1; e < n && l[e] != ']'; e++)
                ;
            in = sec && (u32)(e - s - 1) == strlen(sec) && !cfg_strnicmp(l + s + 1, sec, e - s - 1);
            if (!sec)
                name = l + s + 1, nl = e - s - 1;
        } else if (sec && in && l[s] && l[s] != ';') {
            for (e = s; e < n && l[e] != '='; e++)
                ;
            while (e > s && (l[e - 1] == ' ' || l[e - 1] == '\t'))
                e--;
            name = l + s, nl = e - s;
        }
        if (name && nl) {
            if (o + nl + 2 > size) {
                nl = size - 2 - o;
                memcpy(out + o, name, nl);
                o += nl;
                out[o++] = 0;
                out[o] = 0;
                return size - 2;
            }
            memcpy(out + o, name, nl);
            o += nl;
            out[o++] = 0;
        }
        i += n + 1;
    }
    out[o] = 0;
    return o;
}

EXPORT DWORD WINAPI GetPrivateProfileStringA(LPCSTR sec, LPCSTR key, LPCSTR def,
                                             LPSTR out, DWORD size, LPCSTR file)
{
    u32 len = 0;
    char *b = file ? load(file, &len, 1) : 0;
    DWORD r;
    if (!def)
        def = "";
    if (!sec || !key) {
        if (b)
            r = list_names(b, len, sec, out, size);
        else {
            r = 0;
            if (size > 1)
                out[0] = out[1] = 0;
        }
    } else {
        const char *v = b ? ini_get(b, len, sec, key, 0) : 0;
        if (v) {
            u32 n = strlen(v);
            /* "value" in quotes loses them, as in Windows */
            if (n >= 2 && (v[0] == '"' || v[0] == '\'') && v[n - 1] == v[0])
                v++, n -= 2;
            r = copy_out(out, size, v, n);
        } else {
            u32 n = strlen(def);
            while (n && def[n - 1] == ' ')
                n--;
            r = copy_out(out, size, def, n);
        }
    }
    cfg_free(b);
    return r;
}

EXPORT UINT WINAPI GetPrivateProfileIntA(LPCSTR sec, LPCSTR key, INT def, LPCSTR file)
{
    char v[32];
    if (!GetPrivateProfileStringA(sec, key, "", v, sizeof v, file))
        return (UINT)def;
    const char *p = v;
    int neg = *p == '-';
    if (neg || *p == '+')
        p++;
    UINT n = 0;
    if (!(*p >= '0' && *p <= '9'))
        return 0;
    while (*p >= '0' && *p <= '9')
        n = n * 10 + (UINT)(*p++ - '0');
    return neg ? (UINT)-(INT)n : n;
}

EXPORT BOOL WINAPI WritePrivateProfileStringA(LPCSTR sec, LPCSTR key, LPCSTR val, LPCSTR file)
{
    char path[MAX_PATH], old[300], nw[600];
    u32 len = 0, outlen = 0;
    if (!sec || !file)
        return TRUE;            /* flush request: we never cache */
    if (!key) {
        SETERR(ERROR_NOT_SUPPORTED);   /* deleting a whole section */
        return FALSE;
    }
    if (strlen(key) > 256 || (val && strlen(key) + strlen(val) > 590)) {
        SETERR(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    char *b = load(file, &len, 0);
    strcpy_(old, key);
    strcpy_(old + strlen(old), "=*");
    if (val) {
        strcpy_(nw, key);
        strcpy_(nw + strlen(nw), "=");
        strcpy_(nw + strlen(nw), val);
    }
    char *t = ini_update(b ? b : "", len, sec, old, val ? nw : 0, &outlen);
    cfg_free(b);
    if (!t) {
        SETERR(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    ini_path(file, path);
    HANDLE h = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD put = 0;
    BOOL ok = h != INVALID_HANDLE_VALUE && WriteFile(h, t, outlen, &put, NULL) && put == outlen;
    if (h != INVALID_HANDLE_VALUE)
        CloseHandle(h);
    cfg_free(t);
    return ok;
}

EXPORT DWORD WINAPI GetProfileStringA(LPCSTR sec, LPCSTR key, LPCSTR def, LPSTR out, DWORD size)
{
    return GetPrivateProfileStringA(sec, key, def, out, size, "WIN.INI");
}

EXPORT UINT WINAPI GetProfileIntA(LPCSTR sec, LPCSTR key, INT def)
{
    return GetPrivateProfileIntA(sec, key, def, "WIN.INI");
}

EXPORT BOOL WINAPI WriteProfileStringA(LPCSTR sec, LPCSTR key, LPCSTR val)
{
    return WritePrivateProfileStringA(sec, key, val, "WIN.INI");
}
