/* SHLWAPI's functions that are the same for ANSI and UTF-16 strings:
 * shlwapi.c includes this twice, with T the character, U the same without
 * a sign, LEN the length of a string and FN(name) the exported name.
 * SPDX-License-Identifier: GPL-2.0-or-later */

EXPORT BOOL WINAPI FN(PathIsUNC)(const T *p) { return p && p[0] == '\\' && p[1] == '\\'; }

EXPORT T *WINAPI FN(PathFindFileName)(const T *p)
{
    const T *f = p;
    for (; p && *p; p++)
        if ((SEP(*p) || *p == ':') && p[1] && !SEP(p[1]))
            f = p + 1;
    return (T *)f;
}

/* the last '.' of the last component, or the terminating 0 */
EXPORT T *WINAPI FN(PathFindExtension)(const T *p)
{
    const T *e = NULL;
    if (!p)
        return NULL;
    for (; *p; p++)
        if (SEP(*p) || *p == ' ')
            e = NULL;
        else if (*p == '.')
            e = p;
    return (T *)(e ? e : p);
}

EXPORT BOOL WINAPI FN(PathIsRelative)(const T *p) { return !p || !*p || !(SEP(p[0]) || p[1] == ':'); }

EXPORT T *WINAPI FN(PathAddBackslash)(T *p)
{
    unsigned n = LEN(p);
    if (n >= MAX_PATH - 1)
        return NULL;
    if (n && !SEP(p[n - 1])) {
        p[n++] = '\\';
        p[n] = 0;
    }
    return p + n;
}

/* cut the last component (and its separator, unless that is the root's) */
EXPORT BOOL WINAPI FN(PathRemoveFileSpec)(T *p)
{
    T *cut = NULL, *s = p;
    if (!p || !*p)
        return FALSE;
    if (p[1] == ':' || FN(PathIsUNC)(p))
        s = p + 2;
    for (T *q = s; *q; q++)
        if (SEP(*q))
            cut = q;
    if (!cut) {
        if (!*s)
            return FALSE;
        *s = 0;
    } else if (cut == s || (cut == p + 1 && SEP(p[0]))) {       /* "\x", "C:\x" */
        cut[1] = 0;
    } else {
        *cut = 0;
    }
    return TRUE;
}

EXPORT T *WINAPI FN(StrChr)(const T *s, WORD c)
{
    for (; s && *s; s++)
        if ((U)*s == (U)c)
            return (T *)s;
    return NULL;
}

EXPORT T *WINAPI FN(StrRChr)(const T *s, const T *end, WORD c)
{
    const T *r = NULL;
    for (; s && *s && (!end || s < end); s++)
        if ((U)*s == (U)c)
            r = s;
    return (T *)r;
}

EXPORT int WINAPI FN(StrCmpNI)(const T *a, const T *b, int n)
{
    for (; n > 0; n--, a++, b++)
        if (up((U)*a) != up((U)*b) || !*a)
            return up((U)*a) - up((U)*b);
    return 0;
}

EXPORT T *WINAPI FN(StrStrI)(const T *s, const T *f)
{
    unsigned n = f ? LEN(f) : 0;
    for (; s && *s; s++)
        if (!FN(StrCmpNI)(s, f, (int)n))
            return (T *)s;
    return NULL;
}

EXPORT T *WINAPI FN(StrDup)(const T *s)
{
    unsigned n = s ? LEN(s) + 1 : 1;
    T *d = (T *)LocalAlloc(LMEM_FIXED, n * sizeof(T));
    if (d) {
        if (s)
            memcpy(d, s, n * sizeof(T));
        else
            d[0] = 0;
    }
    return d;
}
