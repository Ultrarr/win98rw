/* SHLWAPI.DLL for win98rw: the shell's light-weight helpers.
 *
 * Programs built with MFC 6 and later (Worms Armageddon's WA.EXE, driver
 * pack setup programs) import it for path and string helpers. This is the
 * part of the documented API they use: paths (PathIsUNC, PathFindFileName,
 * PathFindExtension, PathRemoveFileSpec, PathAppend, PathCombine, ...),
 * strings (StrChr, StrStrI, StrCmpNI, StrToInt, ...), registry shortcuts
 * (SHGetValue, SHSetValue, SHDeleteKey, ...), wnsprintf and DllGetVersion.
 * ANSI paths are treated as single-byte (the code pages win98rw ships are
 * single-byte); the W forms cover the calls that take UTF-16 most often.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "../lib/mini.h"

#define SEP(c) ((c) == '\\' || (c) == '/')

static char up(char c) { return c >= 'a' && c <= 'z' ? (char)(c - 32) : c; }
static WCHAR upw(WCHAR c) { return c >= 'a' && c <= 'z' ? (WCHAR)(c - 32) : c; }
static unsigned wlen(const WCHAR *s) { unsigned n = 0; while (s[n]) n++; return n; }

/* ---------------------------------------------------------------- paths */

EXPORT BOOL WINAPI PathIsUNCA(LPCSTR p) { return p && p[0] == '\\' && p[1] == '\\'; }
EXPORT BOOL WINAPI PathIsUNCW(LPCWSTR p) { return p && p[0] == '\\' && p[1] == '\\'; }

EXPORT BOOL WINAPI PathIsUNCServerA(LPCSTR p)
{
    if (!PathIsUNCA(p))
        return FALSE;
    for (p += 2; *p; p++)
        if (*p == '\\')
            return FALSE;
    return TRUE;
}

EXPORT LPSTR WINAPI PathFindFileNameA(LPCSTR p)
{
    LPCSTR f = p;
    for (; p && *p; p++)
        if ((SEP(*p) || *p == ':') && p[1] && !SEP(p[1]))
            f = p + 1;
    return (LPSTR)f;
}

EXPORT LPWSTR WINAPI PathFindFileNameW(LPCWSTR p)
{
    LPCWSTR f = p;
    for (; p && *p; p++)
        if ((SEP(*p) || *p == ':') && p[1] && !SEP(p[1]))
            f = p + 1;
    return (LPWSTR)f;
}

/* the last '.' of the last component, or the terminating 0 */
EXPORT LPSTR WINAPI PathFindExtensionA(LPCSTR p)
{
    LPCSTR e = NULL;
    if (!p)
        return NULL;
    for (; *p; p++)
        if (SEP(*p) || *p == ' ')
            e = NULL;
        else if (*p == '.')
            e = p;
    return (LPSTR)(e ? e : p);
}

EXPORT LPWSTR WINAPI PathFindExtensionW(LPCWSTR p)
{
    LPCWSTR e = NULL;
    if (!p)
        return NULL;
    for (; *p; p++)
        if (SEP(*p) || *p == ' ')
            e = NULL;
        else if (*p == '.')
            e = p;
    return (LPWSTR)(e ? e : p);
}

EXPORT BOOL WINAPI PathIsRootA(LPCSTR p)
{
    if (!p || !*p)
        return FALSE;
    if (SEP(p[0]) && !p[1])
        return TRUE;
    if (p[1] == ':' && SEP(p[2]) && !p[3])
        return TRUE;
    if (PathIsUNCA(p)) {                /* \\server or \\server\share */
        int seps = 0;
        for (p += 2; *p; p++)
            if (*p == '\\' && (++seps > 1 || !p[1]))
                return !p[1] && seps == 1;
        return TRUE;
    }
    return FALSE;
}

EXPORT BOOL WINAPI PathIsRelativeA(LPCSTR p)
{
    return !p || !*p || !(SEP(p[0]) || p[1] == ':');
}

EXPORT BOOL WINAPI PathIsRelativeW(LPCWSTR p)
{
    return !p || !*p || !(SEP(p[0]) || p[1] == ':');
}

EXPORT LPSTR WINAPI PathAddBackslashA(LPSTR p)
{
    unsigned n = strlen(p);
    if (n >= MAX_PATH - 1)
        return NULL;
    if (n && !SEP(p[n - 1])) {
        p[n++] = '\\';
        p[n] = 0;
    }
    return p + n;
}

EXPORT LPWSTR WINAPI PathAddBackslashW(LPWSTR p)
{
    unsigned n = wlen(p);
    if (n >= MAX_PATH - 1)
        return NULL;
    if (n && !SEP(p[n - 1])) {
        p[n++] = '\\';
        p[n] = 0;
    }
    return p + n;
}

EXPORT LPSTR WINAPI PathRemoveBackslashA(LPSTR p)
{
    unsigned n = p ? strlen(p) : 0;
    if (!n)
        return p;
    if (SEP(p[n - 1]) && !PathIsRootA(p))
        p[--n] = 0;
    return p + (n ? n - 1 : 0);
}

/* cut the last component (and its separator, unless that is the root's) */
EXPORT BOOL WINAPI PathRemoveFileSpecA(LPSTR p)
{
    char *cut = NULL, *s = p;
    if (!p || !*p)
        return FALSE;
    if (p[0] && p[1] == ':')
        s = p + 2;
    else if (PathIsUNCA(p))
        s = p + 2;
    for (char *q = s; *q; q++)
        if (SEP(*q))
            cut = q;
    if (!cut) {
        if (*s) {
            *s = 0;
            return TRUE;
        }
        return FALSE;
    }
    if (cut == s || (cut == p + 1 && SEP(p[0])))        /* "\x", "C:\x" */
        cut[1] = 0;
    else
        *cut = 0;
    return TRUE;
}

EXPORT BOOL WINAPI PathRemoveFileSpecW(LPWSTR p)
{
    WCHAR *cut = NULL, *s = p;
    if (!p || !*p)
        return FALSE;
    if (p[1] == ':' || (p[0] == '\\' && p[1] == '\\'))
        s = p + 2;
    for (WCHAR *q = s; *q; q++)
        if (SEP(*q))
            cut = q;
    if (!cut) {
        if (*s) {
            *s = 0;
            return TRUE;
        }
        return FALSE;
    }
    if (cut == s)
        cut[1] = 0;
    else
        *cut = 0;
    return TRUE;
}

EXPORT void WINAPI PathStripPathA(LPSTR p)
{
    LPSTR f = PathFindFileNameA(p);
    if (f != p)
        memmove(p, f, strlen(f) + 1);
}

EXPORT BOOL WINAPI PathStripToRootA(LPSTR p)
{
    if (!p || !*p)
        return FALSE;
    while (!PathIsRootA(p))
        if (!PathRemoveFileSpecA(p))
            return FALSE;
    return TRUE;
}

EXPORT void WINAPI PathRemoveExtensionA(LPSTR p)
{
    LPSTR e = PathFindExtensionA(p);
    if (e)
        *e = 0;
}

EXPORT BOOL WINAPI PathRenameExtensionA(LPSTR p, LPCSTR ext)
{
    LPSTR e = PathFindExtensionA(p);
    if (!e || (unsigned)(e - p) + strlen(ext) >= MAX_PATH)
        return FALSE;
    strncpy_(e, ext, MAX_PATH - (unsigned)(e - p));
    return TRUE;
}

EXPORT BOOL WINAPI PathAddExtensionA(LPSTR p, LPCSTR ext)
{
    LPSTR e = PathFindExtensionA(p);
    if (!e || *e)
        return FALSE;
    return PathRenameExtensionA(p, ext && *ext ? ext : ".exe");
}

/* d = dir + file; "..", "." and an absolute file are handled the simple way */
EXPORT LPSTR WINAPI PathCombineA(LPSTR d, LPCSTR dir, LPCSTR file)
{
    char t[MAX_PATH];
    if (!d || (!dir && !file))
        return NULL;
    if (!file || !*file) {
        strncpy_(t, dir, sizeof t);
    } else if (!dir || !*dir || !PathIsRelativeA(file)) {
        if (SEP(file[0]) && !PathIsUNCA(file) && dir && dir[0] && dir[1] == ':') {
            t[0] = dir[0]; t[1] = ':';
            strncpy_(t + 2, file, sizeof t - 2);
        } else
            strncpy_(t, file, sizeof t);
    } else {
        strncpy_(t, dir, sizeof t);
        if (!PathAddBackslashA(t))
            return NULL;
        unsigned n = strlen(t);
        if (n + strlen(file) >= sizeof t)
            return NULL;
        strncpy_(t + n, file, sizeof t - n);
    }
    /* fold "\.\" and "\x\..\" */
    char *s = t;
    for (char *p = t; *p;) {
        if (SEP(p[0]) && p[1] == '.' && (SEP(p[2]) || !p[2])) {
            memmove(p, p + 2, strlen(p + 2) + 1);
            continue;
        }
        if (SEP(p[0]) && p[1] == '.' && p[2] == '.' && (SEP(p[3]) || !p[3])) {
            char *q = p;
            while (q > s && !SEP(q[-1]))
                q--;
            if (q > s) {
                memmove(q - 1, p + 3, strlen(p + 3) + 1);
                p = q - 1;
                continue;
            }
        }
        p++;
    }
    if (t[0] && t[1] == ':' && !t[2]) {
        t[2] = '\\';
        t[3] = 0;
    }
    strncpy_(d, t, MAX_PATH);
    return d;
}

EXPORT BOOL WINAPI PathAppendA(LPSTR p, LPCSTR more)
{
    while (more && SEP(*more))
        more++;
    return PathCombineA(p, p, more) != NULL;
}

EXPORT BOOL WINAPI PathFileExistsA(LPCSTR p)
{
    return p && GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES;
}

EXPORT BOOL WINAPI PathFileExistsW(LPCWSTR p)
{
    return p && GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
}

EXPORT BOOL WINAPI PathIsDirectoryA(LPCSTR p)
{
    DWORD a = p ? GetFileAttributesA(p) : INVALID_FILE_ATTRIBUTES;
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

EXPORT BOOL WINAPI PathIsURLA(LPCSTR p)
{
    if (!p)
        return FALSE;
    LPCSTR c = p;
    while ((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || *c == '+' || *c == '-' || *c == '.')
        c++;
    return c - p > 1 && *c == ':';
}

EXPORT LPSTR WINAPI PathGetArgsA(LPCSTR p)
{
    int q = 0;
    if (!p)
        return NULL;
    for (; *p; p++) {
        if (*p == '"')
            q = !q;
        else if (*p == ' ' && !q)
            return (LPSTR)p + 1;
    }
    return (LPSTR)p;
}

EXPORT void WINAPI PathRemoveArgsA(LPSTR p)
{
    LPSTR a = PathGetArgsA(p);
    if (a && *a)
        a[-1] = 0;
}

EXPORT void WINAPI PathQuoteSpacesA(LPSTR p)
{
    unsigned n = p ? strlen(p) : 0;
    int sp = 0;
    for (unsigned i = 0; i < n; i++)
        sp |= p[i] == ' ';
    if (sp && n + 3 <= MAX_PATH) {
        memmove(p + 1, p, n);
        p[0] = '"';
        p[n + 1] = '"';
        p[n + 2] = 0;
    }
}

EXPORT void WINAPI PathUnquoteSpacesA(LPSTR p)
{
    unsigned n = p ? strlen(p) : 0;
    if (n >= 2 && p[0] == '"' && p[n - 1] == '"') {
        memmove(p, p + 1, n - 2);
        p[n - 2] = 0;
    }
}

EXPORT LPSTR WINAPI PathSkipRootA(LPCSTR p)
{
    if (!p || !*p)
        return NULL;
    if (PathIsUNCA(p)) {
        int seps = 0;
        for (p += 2; *p; p++)
            if (*p == '\\' && ++seps == 2)
                return (LPSTR)p + 1;
        return NULL;
    }
    if (p[1] == ':' && SEP(p[2]))
        return (LPSTR)p + 3;
    if (SEP(p[0]))
        return (LPSTR)p + 1;
    return NULL;
}

EXPORT int WINAPI PathGetDriveNumberA(LPCSTR p)
{
    if (p && p[0] && p[1] == ':') {
        char c = up(p[0]);
        if (c >= 'A' && c <= 'Z')
            return c - 'A';
    }
    return -1;
}

EXPORT BOOL WINAPI PathMatchSpecA(LPCSTR name, LPCSTR spec);

static int match(LPCSTR n, LPCSTR s)
{
    for (; *s && *s != ';'; s++, n++) {
        if (*s == '*') {
            for (s++; *s == '*'; s++)
                ;
            if (!*s || *s == ';')
                return 1;
            for (; *n; n++)
                if (match(n, s))
                    return 1;
            return 0;
        }
        if (!*n || (*s != '?' && up(*s) != up(*n)))
            return 0;
    }
    return !*n;
}

EXPORT BOOL WINAPI PathMatchSpecA(LPCSTR name, LPCSTR spec)
{
    if (!name || !spec)
        return FALSE;
    if (!strcmp_(spec, "*.*"))
        return TRUE;
    for (;;) {
        while (*spec == ' ')
            spec++;
        if (match(name, spec))
            return TRUE;
        while (*spec && *spec != ';')
            spec++;
        if (!*spec++)
            return FALSE;
    }
}

EXPORT BOOL WINAPI PathCompactPathExA(LPSTR out, LPCSTR p, UINT max, DWORD flags)
{
    unsigned n = strlen(p);
    if (!out || !max)
        return FALSE;
    if (n < max) {
        strncpy_(out, p, max);
        return TRUE;
    }
    LPCSTR f = PathFindFileNameA(p);    /* "...\file" or the file's tail */
    unsigned fl = strlen(f);
    if (fl + 4 < max) {
        unsigned head = max - 1 - fl - 4;
        memcpy(out, p, head);
        memcpy(out + head, "...\\", 4);
        strncpy_(out + head + 4, f, max - head - 4);
    } else {
        strncpy_(out, f, max);
        if (max > 4)
            memcpy(out + max - 4, "...", 4);
    }
    return TRUE;
}

/* -------------------------------------------------------------- strings */

EXPORT LPSTR WINAPI StrChrA(LPCSTR s, WORD c)
{
    for (; s && *s; s++)
        if ((u8)*s == (c & 0xFF))
            return (LPSTR)s;
    return NULL;
}

EXPORT LPSTR WINAPI StrChrIA(LPCSTR s, WORD c)
{
    for (; s && *s; s++)
        if (up(*s) == up((char)c))
            return (LPSTR)s;
    return NULL;
}

EXPORT LPWSTR WINAPI StrChrW(LPCWSTR s, WCHAR c)
{
    for (; s && *s; s++)
        if (*s == c)
            return (LPWSTR)s;
    return NULL;
}

EXPORT LPSTR WINAPI StrRChrA(LPCSTR s, LPCSTR end, WORD c)
{
    LPCSTR r = NULL;
    for (; s && *s && (!end || s < end); s++)
        if ((u8)*s == (c & 0xFF))
            r = s;
    return (LPSTR)r;
}

EXPORT LPWSTR WINAPI StrRChrW(LPCWSTR s, LPCWSTR end, WCHAR c)
{
    LPCWSTR r = NULL;
    for (; s && *s && (!end || s < end); s++)
        if (*s == c)
            r = s;
    return (LPWSTR)r;
}

EXPORT int WINAPI StrCmpNA(LPCSTR a, LPCSTR b, int n)
{
    for (; n > 0; n--, a++, b++)
        if (*a != *b || !*a)
            return (u8)*a - (u8)*b;
    return 0;
}

EXPORT int WINAPI StrCmpNIA(LPCSTR a, LPCSTR b, int n)
{
    for (; n > 0; n--, a++, b++)
        if (up(*a) != up(*b) || !*a)
            return (u8)up(*a) - (u8)up(*b);
    return 0;
}

EXPORT int WINAPI StrCmpNIW(LPCWSTR a, LPCWSTR b, int n)
{
    for (; n > 0; n--, a++, b++)
        if (upw(*a) != upw(*b) || !*a)
            return upw(*a) - upw(*b);
    return 0;
}

EXPORT int WINAPI StrCmpIW(LPCWSTR a, LPCWSTR b) { return StrCmpNIW(a, b, 0x7FFFFFFF); }

EXPORT int WINAPI StrCmpW(LPCWSTR a, LPCWSTR b)
{
    for (; *a == *b && *a; a++, b++)
        ;
    return *a - *b;
}

EXPORT LPSTR WINAPI StrStrA(LPCSTR s, LPCSTR f)
{
    unsigned n = f ? strlen(f) : 0;
    for (; s && *s; s++)
        if (!StrCmpNA(s, f, (int)n))
            return (LPSTR)s;
    return NULL;
}

EXPORT LPSTR WINAPI StrStrIA(LPCSTR s, LPCSTR f)
{
    unsigned n = f ? strlen(f) : 0;
    for (; s && *s; s++)
        if (!StrCmpNIA(s, f, (int)n))
            return (LPSTR)s;
    return NULL;
}

EXPORT LPWSTR WINAPI StrStrIW(LPCWSTR s, LPCWSTR f)
{
    unsigned n = f ? wlen(f) : 0;
    for (; s && *s; s++)
        if (!StrCmpNIW(s, f, (int)n))
            return (LPWSTR)s;
    return NULL;
}

EXPORT LPWSTR WINAPI StrCpyNW(LPWSTR d, LPCWSTR s, int n)
{
    int i = 0;
    if (n <= 0)
        return d;
    for (; i < n - 1 && s[i]; i++)
        d[i] = s[i];
    d[i] = 0;
    return d;
}

EXPORT LPWSTR WINAPI StrCpyW(LPWSTR d, LPCWSTR s) { return StrCpyNW(d, s, 0x7FFFFFFF); }

EXPORT LPWSTR WINAPI StrCatW(LPWSTR d, LPCWSTR s)
{
    StrCpyW(d + wlen(d), s);
    return d;
}

EXPORT LPSTR WINAPI StrDupA(LPCSTR s)
{
    unsigned n = s ? strlen(s) + 1 : 1;
    LPSTR d = (LPSTR)LocalAlloc(LMEM_FIXED, n);
    if (d) {
        if (s)
            memcpy(d, s, n);
        else
            d[0] = 0;
    }
    return d;
}

EXPORT LPWSTR WINAPI StrDupW(LPCWSTR s)
{
    unsigned n = s ? wlen(s) + 1 : 1;
    LPWSTR d = (LPWSTR)LocalAlloc(LMEM_FIXED, n * 2);
    if (d) {
        if (s)
            memcpy(d, s, n * 2);
        else
            d[0] = 0;
    }
    return d;
}

/* decimal, or hex after "0x" with STIF_SUPPORT_HEX (1) */
EXPORT BOOL WINAPI StrToIntExA(LPCSTR s, DWORD flags, int *out)
{
    int neg = 0, v = 0, any = 0;
    if (!s || !out)
        return FALSE;
    while (*s == ' ' || *s == '\t')
        s++;
    if (*s == '-' || *s == '+')
        neg = *s++ == '-';
    if ((flags & 1) && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        for (s += 2;; s++, any = 1) {
            char c = up(*s);
            if (c >= '0' && c <= '9')
                v = v * 16 + c - '0';
            else if (c >= 'A' && c <= 'F')
                v = v * 16 + c - 'A' + 10;
            else
                break;
        }
    } else
        for (; *s >= '0' && *s <= '9'; s++, any = 1)
            v = v * 10 + *s - '0';
    *out = neg ? -v : v;
    return any;
}

EXPORT int WINAPI StrToIntA(LPCSTR s)
{
    int v = 0;
    StrToIntExA(s, 0, &v);
    return v;
}

EXPORT int WINAPI StrToIntW(LPCWSTR s)
{
    int neg = 0, v = 0;
    if (!s)
        return 0;
    if (*s == '-' || *s == '+')
        neg = *s++ == '-';
    for (; *s >= '0' && *s <= '9'; s++)
        v = v * 10 + *s - '0';
    return neg ? -v : v;
}

EXPORT BOOL WINAPI StrTrimA(LPSTR s, LPCSTR set)
{
    unsigned n, a = 0;
    if (!s || !set)
        return FALSE;
    while (s[a] && StrChrA(set, (u8)s[a]))
        a++;
    int cut = a != 0;
    n = strlen(s + a);
    memmove(s, s + a, n + 1);
    while (n && StrChrA(set, (u8)s[n - 1])) {
        s[--n] = 0;
        cut = 1;
    }
    return cut;
}

EXPORT LPSTR WINAPI StrFormatByteSizeA(DWORD n, LPSTR buf, UINT size)
{
    if (n < 1024)
        snprintf_(buf, size, "%u bytes", n);
    else if (n < 1024 * 1024)
        snprintf_(buf, size, "%u.%u KB", n / 1024, n % 1024 * 10 / 1024);
    else if (n < 1024u * 1024 * 1024)
        snprintf_(buf, size, "%u.%u MB", n >> 20, (n & 0xFFFFF) * 10 >> 20);
    else
        snprintf_(buf, size, "%u.%u GB", n >> 30, (n & 0x3FFFFFFF) / 107374183);
    return buf;
}

EXPORT int WINAPIV wnsprintfA(LPSTR b, int n, LPCSTR fmt, ...)
{
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    int r = n > 0 ? vsnprintf_(b, (unsigned)n, fmt, ap) : 0;
    __builtin_va_end(ap);
    return r;
}

EXPORT int WINAPI wvnsprintfA(LPSTR b, int n, LPCSTR fmt, va_list ap)
{
    return n > 0 ? vsnprintf_(b, (unsigned)n, fmt, ap) : 0;
}

/* ------------------------------------------------------------- registry */

EXPORT DWORD WINAPI SHGetValueA(HKEY root, LPCSTR sub, LPCSTR val, DWORD *type, void *data, DWORD *size)
{
    HKEY k;
    DWORD r = RegOpenKeyExA(root, sub, 0, KEY_QUERY_VALUE, &k);
    if (r)
        return r;
    r = RegQueryValueExA(k, val, NULL, type, (BYTE *)data, size);
    RegCloseKey(k);
    return r;
}

EXPORT DWORD WINAPI SHSetValueA(HKEY root, LPCSTR sub, LPCSTR val, DWORD type, LPCVOID data, DWORD size)
{
    HKEY k;
    DWORD r = RegCreateKeyExA(root, sub, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL);
    if (r)
        return r;
    r = RegSetValueExA(k, val, 0, type, (const BYTE *)data, size);
    RegCloseKey(k);
    return r;
}

EXPORT DWORD WINAPI SHDeleteValueA(HKEY root, LPCSTR sub, LPCSTR val)
{
    HKEY k;
    DWORD r = RegOpenKeyExA(root, sub, 0, KEY_SET_VALUE, &k);
    if (r)
        return r;
    r = RegDeleteValueA(k, val);
    RegCloseKey(k);
    return r;
}

/* the key and everything under it */
EXPORT DWORD WINAPI SHDeleteKeyA(HKEY root, LPCSTR sub)
{
    HKEY k;
    char name[MAX_PATH];
    DWORD r = RegOpenKeyExA(root, sub, 0, KEY_ALL_ACCESS, &k);
    if (r)
        return r;
    while (RegEnumKeyA(k, 0, name, sizeof name) == ERROR_SUCCESS)
        if (SHDeleteKeyA(k, name))
            break;
    RegCloseKey(k);
    return RegDeleteKeyA(root, sub);
}

EXPORT DWORD WINAPI SHDeleteEmptyKeyA(HKEY root, LPCSTR sub)
{
    HKEY k;
    char name[MAX_PATH];
    DWORD r = RegOpenKeyExA(root, sub, 0, KEY_READ, &k);
    if (r)
        return r;
    r = RegEnumKeyA(k, 0, name, sizeof name) == ERROR_SUCCESS;
    RegCloseKey(k);
    return r ? ERROR_KEY_HAS_CHILDREN : RegDeleteKeyA(root, sub);
}

EXPORT DWORD WINAPI SHQueryValueExA(HKEY k, LPCSTR val, DWORD *res, DWORD *type, void *data, DWORD *size)
{
    return RegQueryValueExA(k, val, res, type, (BYTE *)data, size);
}

EXPORT DWORD WINAPI SHQueryInfoKeyA(HKEY k, DWORD *subkeys, DWORD *maxsub, DWORD *values, DWORD *maxval)
{
    return RegQueryInfoKeyA(k, NULL, NULL, NULL, subkeys, maxsub, NULL, values, maxval, NULL, NULL, NULL);
}

EXPORT LONG WINAPI SHEnumKeyExA(HKEY k, DWORD i, LPSTR name, DWORD *n)
{
    return RegEnumKeyExA(k, i, name, n, NULL, NULL, NULL, NULL);
}

EXPORT LONG WINAPI SHEnumValueA(HKEY k, DWORD i, LPSTR name, DWORD *n, DWORD *type, void *data, DWORD *size)
{
    return RegEnumValueA(k, i, name, n, NULL, type, (BYTE *)data, size);
}

/* ---------------------------------------------------------------- other */

typedef struct { DWORD cbSize, dwMajorVersion, dwMinorVersion, dwBuildNumber, dwPlatformID; } DLLVERINFO;

/* the version Windows 98 Second Edition's Internet Explorer 5 brought */
EXPORT HRESULT WINAPI DllGetVersion(DLLVERINFO *v)
{
    if (!v || v->cbSize < sizeof *v)
        return E_INVALIDARG;
    v->dwMajorVersion = 5;
    v->dwMinorVersion = 0;
    v->dwBuildNumber = 2614;
    v->dwPlatformID = 1;                /* DLLVER_PLATFORM_WINDOWS */
    return S_OK;
}

EXPORT HRESULT WINAPI SHAutoComplete(HWND h, DWORD flags) { return S_OK; }

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
