/* MSVCRT.DLL for win98rw: the wide-character (Unicode) calls Windows
 * 98's MSVCRT.DLL has: wide strings, number conversions, wprintf and
 * wscanf, wide stream I/O, and the _w versions of the file, directory,
 * environment, time and process calls. Windows 98 keeps names in the
 * ANSI code page, so these convert their arguments to it and call the
 * narrow ones, as Windows 98's own run-time library does. Also the heap
 * walk calls and a few old entries (_except_handler2, _longjmpex).
 * Written from the Visual C++ run-time library reference.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "crt.h"

typedef u16 wc;
typedef long time_t_;
#define WEOF 0xFFFF
#define WMAX 1024                       /* a path or argument, converted */

K32 int MultiByteToWideChar(u32, u32, const char *, int, u16 *, int);
K32 int WideCharToMultiByte(u32, u32, const u16 *, int, char *, int, const char *, int *);

/* the narrow calls these use */
size_t CDECL wcslen(const wc *);
wc *CDECL wcscpy(wc *, const wc *);
int CDECL wcscmp(const wc *, const wc *);
int CDECL wcsncmp(const wc *, const wc *, size_t);
wc *CDECL wcschr(const wc *, wc);
int CDECL iswctype(wc, wc);
wc CDECL towlower(wc);
wc CDECL towupper(wc);
wc CDECL fgetwc(void *);
wc CDECL fputwc(wc, void *);
void *crt_iob(int);
int crt_wvformat(wc *, size_t, const wc *, va_list);
int crt_vscan(int (*)(void *), void (*)(void *, int), void *, int, const char *, va_list);
wc CDECL ungetwc(wc, void *);
int CDECL fputs(const char *, void *);
int CDECL fflush(void *);
double CDECL strtod(const char *, char **);
long CDECL strtol(const char *, char **, int);
s64 CDECL _atoi64(const char *);
char *CDECL _itoa(int, char *, int);
char *CDECL _ltoa(long, char *, int);
char *CDECL _ultoa(unsigned long, char *, int);
char *CDECL _i64toa(s64, char *, int);
char *CDECL _ui64toa(u64, char *, int);
int CDECL _access(const char *, int);
int CDECL _chdir(const char *);
int CDECL _chmod(const char *, int);
int CDECL _creat(const char *, int);
int CDECL _open(const char *, int, ...);
int CDECL _sopen(const char *, int, int, ...);
void *CDECL fopen(const char *, const char *);
void *CDECL freopen(const char *, const char *, void *);
void *CDECL _fsopen(const char *, const char *, int);
void *CDECL _fdopen(int, const char *);
void *CDECL _popen(const char *, const char *);
char *CDECL _fullpath(char *, const char *, size_t);
char *CDECL _getcwd(char *, int);
char *CDECL _getdcwd(int, char *, int);
int CDECL _mkdir(const char *);
int CDECL _rmdir(const char *);
char *CDECL _mktemp(char *);
void CDECL perror(const char *);
int CDECL _putenv(const char *);
int CDECL remove(const char *);
int CDECL rename(const char *, const char *);
int CDECL _unlink(const char *);
void CDECL _searchenv(const char *, const char *, char *);
char *CDECL setlocale(int, const char *);
void CDECL _makepath(char *, const char *, const char *, const char *, const char *);
void CDECL _splitpath(const char *, char *, char *, char *, char *);
int CDECL _stat(const char *, void *);
int CDECL _stati64(const char *, void *);
int CDECL _utime(const char *, void *);
char *CDECL _strdate(char *);
char *CDECL _strtime(char *);
int CDECL crt_system(const char *);
char *CDECL _tempnam(const char *, const char *);
char *CDECL tmpnam(char *);
char *CDECL asctime(const void *);
char *CDECL ctime(const time_t_ *);
size_t CDECL strftime(char *, size_t, const char *, const void *);
long CDECL _findfirst(const char *, void *);
int CDECL _findnext(long, void *);
long CDECL _findfirsti64(const char *, void *);
int CDECL _findnexti64(long, void *);
long CDECL _spawnve(int, const char *, const char *const *, const char *const *);
long CDECL _spawnvpe(int, const char *, const char *const *, const char *const *);
int CDECL __getmainargs(int *, char ***, char ***, int, void *);
extern char **_environ;
extern char *_acmdln, *_pgmptr;
extern int __argc;

/* ------------------------------------------------------- conversion */

/* to the ANSI code page; NULL stays NULL */
static char *na(const wc *s, char *b, int n)
{
    if (!s)
        return NULL;
    int r = WideCharToMultiByte(0, 0, s, -1, b, n, NULL, NULL);
    if (!r)
        b[n - 1] = 0, r = n;
    return b;
}

static wc *wi(const char *s, wc *b, int n)
{
    if (!s)
        return NULL;
    if (!MultiByteToWideChar(0, 0, s, -1, b, n))
        b[n - 1] = 0;
    return b;
}

/* a new wide copy (malloc) */
static wc *wdup(const char *s)
{
    if (!s)
        return NULL;
    int n = MultiByteToWideChar(0, 0, s, -1, NULL, 0);
    wc *w = malloc((size_t)(n ? n : 1) * 2);
    if (w) {
        w[0] = 0;
        MultiByteToWideChar(0, 0, s, -1, w, n);
    }
    return w;
}

static char *ndup(const wc *s)
{
    if (!s)
        return NULL;
    int n = WideCharToMultiByte(0, 0, s, -1, NULL, 0, NULL, NULL);
    char *c = malloc((size_t)(n ? n : 1));
    if (c) {
        c[0] = 0;
        WideCharToMultiByte(0, 0, s, -1, c, n, NULL, NULL);
    }
    return c;
}

/* ---------------------------------------------------------- strings */

EXPORT wc *CDECL _wcsdup(const wc *s)
{
    if (!s)
        return NULL;
    size_t n = (wcslen(s) + 1) * 2;
    wc *d = malloc(n);
    if (d)
        memcpy(d, s, n);
    return d;
}

EXPORT int CDECL _wcsnicmp(const wc *a, const wc *b, size_t n)
{
    for (; n; n--, a++, b++) {
        wc x = towlower(*a), y = towlower(*b);
        if (x != y)
            return x < y ? -1 : 1;
        if (!x)
            break;
    }
    return 0;
}
EXPORT int CDECL _wcsicmp(const wc *a, const wc *b) { return _wcsnicmp(a, b, 0xFFFFFFFFu); }
/* the C locale: collation is the code order */
EXPORT int CDECL wcscoll(const wc *a, const wc *b) { return wcscmp(a, b); }
EXPORT int CDECL _wcsncoll(const wc *a, const wc *b, size_t n) { return wcsncmp(a, b, n); }
EXPORT int CDECL _wcsicoll(const wc *a, const wc *b) { return _wcsicmp(a, b); }
EXPORT int CDECL _wcsnicoll(const wc *a, const wc *b, size_t n) { return _wcsnicmp(a, b, n); }
EXPORT size_t CDECL wcsxfrm(wc *d, const wc *s, size_t n)
{
    size_t l = wcslen(s);
    if (l < n)
        wcscpy(d, s);
    return l;
}

EXPORT wc *CDECL _wcslwr(wc *s) { for (wc *p = s; *p; p++) *p = towlower(*p); return s; }
EXPORT wc *CDECL _wcsupr(wc *s) { for (wc *p = s; *p; p++) *p = towupper(*p); return s; }
EXPORT wc *CDECL _wcsset(wc *s, wc c) { for (wc *p = s; *p; p++) *p = c; return s; }
EXPORT wc *CDECL _wcsnset(wc *s, wc c, size_t n) { for (wc *p = s; *p && n; p++, n--) *p = c; return s; }
EXPORT wc *CDECL _wcsrev(wc *s)
{
    size_t n = wcslen(s);
    for (size_t i = 0; i < n / 2; i++) {
        wc t = s[i];
        s[i] = s[n - 1 - i];
        s[n - 1 - i] = t;
    }
    return s;
}

EXPORT wc *CDECL wcsncat(wc *d, const wc *s, size_t n)
{
    wc *e = d + wcslen(d);
    while (n-- && *s)
        *e++ = *s++;
    *e = 0;
    return d;
}

EXPORT wc *CDECL wcsrchr(const wc *s, wc c)
{
    const wc *r = NULL;
    do
        if (*s == c)
            r = s;
    while (*s++);
    return (wc *)r;
}

EXPORT size_t CDECL wcsspn(const wc *s, const wc *set)
{
    size_t n = 0;
    while (s[n] && wcschr(set, s[n]))
        n++;
    return n;
}
EXPORT size_t CDECL wcscspn(const wc *s, const wc *set)
{
    size_t n = 0;
    while (s[n] && !wcschr(set, s[n]))
        n++;
    return n;
}
EXPORT wc *CDECL wcspbrk(const wc *s, const wc *set)
{
    s += wcscspn(s, set);
    return *s ? (wc *)s : NULL;
}

EXPORT wc *CDECL wcsstr(const wc *s, const wc *f)
{
    size_t n = wcslen(f);
    for (; *s; s++)
        if (!wcsncmp(s, f, n))
            return (wc *)s;
    return n ? NULL : (wc *)s;
}

EXPORT wc *CDECL wcstok(wc *s, const wc *delim)
{
    static wc *next;
    if (!s)
        s = next;
    if (!s)
        return NULL;
    s += wcsspn(s, delim);
    if (!*s) {
        next = NULL;
        return NULL;
    }
    wc *e = s + wcscspn(s, delim);
    if (*e)
        *e++ = 0;
    next = e;
    return s;
}

/* character classes beyond crt.c's */
#define C_UP 0x1
#define C_LO 0x2
#define C_DG 0x4
#define C_SP 0x8
#define C_PU 0x10
#define C_CT 0x20
#define C_BL 0x40
#define C_AL 0x100
EXPORT int CDECL is_wctype(wc c, wc m) { return iswctype(c, m); }
EXPORT int CDECL iswascii(wc c) { return c < 0x80; }
EXPORT int CDECL iswcntrl(wc c) { return iswctype(c, C_CT); }
EXPORT int CDECL iswgraph(wc c) { return iswctype(c, C_PU | C_AL | C_DG); }
EXPORT int CDECL iswprint(wc c) { return iswctype(c, C_BL | C_PU | C_AL | C_DG); }

/* _swab(src, dst, n): swap the bytes of each pair */
EXPORT void CDECL _swab(const char *s, char *d, int n)
{
    for (int i = 0; i + 1 < n; i += 2) {
        char a = s[i], b = s[i + 1];
        d[i] = b;
        d[i + 1] = a;
    }
}

/* ------------------------------------------------- number conversion */

/* the digits, signs and exponent of a number in s, narrow */
static int numpart(const wc *s, char *b, int n)
{
    int k = 0;
    while (s[k] && s[k] < 0x80 && k < n - 1) {
        b[k] = (char)s[k];
        k++;
    }
    b[k] = 0;
    return k;
}

EXPORT double CDECL wcstod(const wc *s, wc **end)
{
    char b[128], *e;
    numpart(s, b, sizeof b);
    double v = strtod(b, &e);
    if (end)
        *end = (wc *)s + (e - b);
    return v;
}
EXPORT long CDECL _wtol(const wc *s) { char b[64]; numpart(s, b, sizeof b); return strtol(b, NULL, 10); }
EXPORT int CDECL _wtoi(const wc *s) { return (int)_wtol(s); }
EXPORT s64 CDECL _wtoi64(const wc *s) { char b[64]; numpart(s, b, sizeof b); return _atoi64(b); }

static wc *widen_num(const char *b, wc *d)
{
    int i = 0;
    do
        d[i] = (u8)b[i];
    while (b[i++]);
    return d;
}
EXPORT wc *CDECL _itow(int v, wc *d, int r) { char b[40]; return widen_num(_itoa(v, b, r), d); }
EXPORT wc *CDECL _ltow(long v, wc *d, int r) { char b[40]; return widen_num(_ltoa(v, b, r), d); }
EXPORT wc *CDECL _ultow(unsigned long v, wc *d, int r) { char b[40]; return widen_num(_ultoa(v, b, r), d); }
EXPORT wc *CDECL _i64tow(s64 v, wc *d, int r) { char b[72]; return widen_num(_i64toa(v, b, r), d); }
EXPORT wc *CDECL _ui64tow(u64 v, wc *d, int r) { char b[72]; return widen_num(_ui64toa(v, b, r), d); }

/* ------------------------------------------------ wprintf and wscanf */

EXPORT int CDECL _vsnwprintf(wc *out, size_t n, const wc *f, va_list ap)
{
    int r = crt_wvformat(out, n, f, ap);
    return (size_t)r >= n ? -1 : r;
}

/* formats into a buffer that grows, then writes it converted */
EXPORT int CDECL vfwprintf(void *f, const wc *fmt, va_list ap)
{
    wc small[512], *b = small;
    size_t n = 512;
    for (;;) {
        va_list cp;
        __builtin_va_copy(cp, ap);
        int r = crt_wvformat(b, n, fmt, cp);
        va_end(cp);
        if ((size_t)r < n) {
            for (int i = 0; i < r; i++)
                if (fputwc(b[i], f) == WEOF) {
                    r = -1;
                    break;
                }
            if (b != small)
                free(b);
            return r;
        }
        if (b != small)
            free(b);
        n = (size_t)r + 1;
        b = malloc(n * 2);
        if (!b)
            return -1;
    }
}
EXPORT int CDECL fwprintf(void *f, const wc *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vfwprintf(f, fmt, ap);
    va_end(ap);
    return r;
}
EXPORT int CDECL vwprintf(const wc *fmt, va_list ap) { return vfwprintf(crt_iob(1), fmt, ap); }
EXPORT int CDECL wprintf(const wc *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vfwprintf(crt_iob(1), fmt, ap);
    va_end(ap);
    return r;
}

static int wsget(void *ctx) { const wc **p = ctx; return **p ? *(*p)++ : -1; }
static void wsunget(void *ctx, int c) { const wc **p = ctx; (void)c; (*p)--; }
static int wfget(void *ctx) { wc c = fgetwc(ctx); return c == WEOF ? -1 : c; }
static void wfunget(void *ctx, int c) { ungetwc((wc)c, ctx); }

/* the format, narrow (conversions are ASCII) */
static int wscan(int (*get)(void *), void (*unget)(void *, int), void *ctx, const wc *fmt, va_list ap)
{
    char *f = ndup(fmt);
    if (!f)
        return -1;
    int r = crt_vscan(get, unget, ctx, 1, f, ap);
    free(f);
    return r;
}
EXPORT int CDECL swscanf(const wc *s, const wc *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = wscan(wsget, wsunget, &s, fmt, ap);
    va_end(ap);
    return r;
}
EXPORT int CDECL fwscanf(void *f, const wc *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = wscan(wfget, wfunget, f, fmt, ap);
    va_end(ap);
    return r;
}
EXPORT int CDECL wscanf(const wc *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = wscan(wfget, wfunget, crt_iob(0), fmt, ap);
    va_end(ap);
    return r;
}

/* ------------------------------------------------------ wide streams */

EXPORT wc CDECL putwc(wc c, void *f) { return fputwc(c, f); }
EXPORT wc CDECL putwchar(wc c) { return fputwc(c, crt_iob(1)); }
EXPORT wc CDECL _fputwchar(wc c) { return fputwc(c, crt_iob(1)); }
EXPORT wc CDECL getwchar(void) { return fgetwc(crt_iob(0)); }
EXPORT wc CDECL _fgetwchar(void) { return fgetwc(crt_iob(0)); }

EXPORT wc *CDECL fgetws(wc *b, int n, void *f)
{
    int k = 0;
    while (k < n - 1) {
        wc c = fgetwc(f);
        if (c == WEOF)
            break;
        b[k++] = c;
        if (c == '\n')
            break;
    }
    if (!k)
        return NULL;
    b[k] = 0;
    return b;
}
EXPORT int CDECL fputws(const wc *s, void *f)
{
    for (; *s; s++)
        if (fputwc(*s, f) == WEOF)
            return -1;
    return 0;
}
EXPORT wc *CDECL _getws(wc *b)
{
    int k = 0;
    wc c;
    while ((c = fgetwc(crt_iob(0))) != WEOF && c != '\n')
        b[k++] = c;
    if (c == WEOF && !k)
        return NULL;
    b[k] = 0;
    return b;
}
EXPORT int CDECL _putws(const wc *s)
{
    if (fputws(s, crt_iob(1)) || fputwc('\n', crt_iob(1)) == WEOF)
        return -1;
    return 0;
}

/* ------------------------------------- files, directories and paths */

#define N1(s) char n1_[WMAX]; char *a1 = na(s, n1_, WMAX)
#define N2(s) char n2_[WMAX]; char *a2 = na(s, n2_, WMAX)

EXPORT int CDECL _waccess(const wc *p, int m) { N1(p); return _access(a1, m); }
EXPORT int CDECL _wchdir(const wc *p) { N1(p); return _chdir(a1); }
EXPORT int CDECL _wchmod(const wc *p, int m) { N1(p); return _chmod(a1, m); }
EXPORT int CDECL _wcreat(const wc *p, int m) { N1(p); return _creat(a1, m); }
EXPORT int CDECL _wmkdir(const wc *p) { N1(p); return _mkdir(a1); }
EXPORT int CDECL _wrmdir(const wc *p) { N1(p); return _rmdir(a1); }
EXPORT int CDECL _wremove(const wc *p) { N1(p); return remove(a1); }
EXPORT int CDECL _wunlink(const wc *p) { N1(p); return _unlink(a1); }
EXPORT int CDECL _wrename(const wc *a, const wc *b) { N1(a); N2(b); return rename(a1, a2); }
EXPORT int CDECL _wstat(const wc *p, void *st) { N1(p); return _stat(a1, st); }
EXPORT int CDECL _wstati64(const wc *p, void *st) { N1(p); return _stati64(a1, st); }
EXPORT int CDECL _wutime(const wc *p, void *t) { N1(p); return _utime(a1, t); }
EXPORT int CDECL _wsystem(const wc *c) { N1(c); return crt_system(a1); }
EXPORT void CDECL _wperror(const wc *s) { N1(s); perror(a1); }

EXPORT int CDECL _wopen(const wc *p, int of, ...)
{
    va_list ap;
    va_start(ap, of);
    int pm = va_arg(ap, int);
    va_end(ap);
    N1(p);
    return _open(a1, of, pm);
}
EXPORT int CDECL _wsopen(const wc *p, int of, int sh, ...)
{
    va_list ap;
    va_start(ap, sh);
    int pm = va_arg(ap, int);
    va_end(ap);
    N1(p);
    return _sopen(a1, of, sh, pm);
}

EXPORT void *CDECL _wfopen(const wc *p, const wc *m) { N1(p); N2(m); return fopen(a1, a2); }
EXPORT void *CDECL _wfreopen(const wc *p, const wc *m, void *f) { N1(p); N2(m); return freopen(a1, a2, f); }
EXPORT void *CDECL _wfsopen(const wc *p, const wc *m, int sh) { N1(p); N2(m); return _fsopen(a1, a2, sh); }
EXPORT void *CDECL _wfdopen(int fd, const wc *m) { N2(m); return _fdopen(fd, a2); }
EXPORT void *CDECL _wpopen(const wc *c, const wc *m) { N1(c); N2(m); return _popen(a1, a2); }

/* the calls that return a path: in the caller's buffer or a new one */
static wc *back(const char *r, wc *b, size_t n)
{
    if (!r)
        return NULL;
    if (!b)
        return wdup(r);
    wi(r, b, (int)n);
    return b;
}
EXPORT wc *CDECL _wfullpath(wc *b, const wc *p, size_t n)
{
    char r[WMAX];
    N1(p);
    return back(_fullpath(r, a1, sizeof r), b, n ? n : 260);
}
EXPORT wc *CDECL _wgetcwd(wc *b, int n)
{
    char r[WMAX];
    return back(_getcwd(r, sizeof r), b, (size_t)(n > 0 ? n : 260));
}
EXPORT wc *CDECL _wgetdcwd(int d, wc *b, int n)
{
    char r[WMAX];
    return back(_getdcwd(d, r, sizeof r), b, (size_t)(n > 0 ? n : 260));
}
EXPORT wc *CDECL _wmktemp(wc *t)
{
    N1(t);
    if (!_mktemp(a1))
        return NULL;
    wi(a1, t, (int)wcslen(t) + 1);
    return t;
}
EXPORT wc *CDECL _wtempnam(const wc *dir, const wc *pre)
{
    N1(dir); N2(pre);
    char *r = _tempnam(a1, a2);
    wc *w = wdup(r);
    free(r);
    return w;
}
EXPORT wc *CDECL _wtmpnam(wc *b)
{
    static wc own[260];
    char r[260];
    if (!tmpnam(r))
        return NULL;
    return wi(r, b ? b : own, 260);
}
EXPORT void CDECL _wsearchenv(const wc *f, const wc *var, wc *out)
{
    char r[WMAX];
    N1(f); N2(var);
    _searchenv(a1, a2, r);
    wi(r, out, 260);
}
EXPORT void CDECL _wmakepath(wc *out, const wc *d, const wc *dir, const wc *f, const wc *e)
{
    char b1[8], b2[WMAX], b3[WMAX], b4[WMAX], r[WMAX];
    _makepath(r, na(d, b1, sizeof b1), na(dir, b2, WMAX), na(f, b3, WMAX), na(e, b4, WMAX));
    wi(r, out, 260);
}
EXPORT void CDECL _wsplitpath(const wc *p, wc *d, wc *dir, wc *f, wc *e)
{
    char b1[8], b2[WMAX], b3[WMAX], b4[WMAX];
    N1(p);
    _splitpath(a1, b1, b2, b3, b4);
    if (d) wi(b1, d, 3);
    if (dir) wi(b2, dir, 256);
    if (f) wi(b3, f, 256);
    if (e) wi(b4, e, 256);
}

/* finding files: the narrow record, its name widened */
struct fd32 { u32 attrib; time_t_ create, access, write; u32 size; char name[260]; };
struct wfd32 { u32 attrib; time_t_ create, access, write; u32 size; wc name[260]; };
struct fd64 { u32 attrib; time_t_ create, access, write, pad; s64 size; char name[260]; };
struct wfd64 { u32 attrib; time_t_ create, access, write, pad; s64 size; wc name[260]; };
static void wfd(const struct fd32 *n, struct wfd32 *w)
{
    memcpy(w, n, 20);
    wi(n->name, w->name, 260);
}
static void wfdi(const struct fd64 *n, struct wfd64 *w)
{
    memcpy(w, n, 28);
    wi(n->name, w->name, 260);
}
EXPORT long CDECL _wfindfirst(const wc *s, struct wfd32 *w)
{
    struct fd32 n;
    N1(s);
    long h = _findfirst(a1, &n);
    if (h != -1)
        wfd(&n, w);
    return h;
}
EXPORT int CDECL _wfindnext(long h, struct wfd32 *w)
{
    struct fd32 n;
    int r = _findnext(h, &n);
    if (!r)
        wfd(&n, w);
    return r;
}
EXPORT long CDECL _wfindfirsti64(const wc *s, struct wfd64 *w)
{
    struct fd64 n;
    N1(s);
    long h = _findfirsti64(a1, &n);
    if (h != -1)
        wfdi(&n, w);
    return h;
}
EXPORT int CDECL _wfindnexti64(long h, struct wfd64 *w)
{
    struct fd64 n;
    int r = _findnexti64(h, &n);
    if (!r)
        wfdi(&n, w);
    return r;
}

/* -------------------------------------------------- time and locale */

EXPORT wc *CDECL _wstrdate(wc *b) { char r[16]; return wi(_strdate(r), b, 9); }
EXPORT wc *CDECL _wstrtime(wc *b) { char r[16]; return wi(_strtime(r), b, 9); }
EXPORT wc *CDECL _wasctime(const void *t)
{
    static wc b[32];
    char *r = asctime(t);
    return r ? wi(r, b, 32) : NULL;
}
EXPORT wc *CDECL _wctime(const time_t_ *t)
{
    static wc b[32];
    char *r = ctime(t);
    return r ? wi(r, b, 32) : NULL;
}
EXPORT size_t CDECL wcsftime(wc *s, size_t max, const wc *f, const void *t)
{
    char nf[WMAX], r[WMAX];
    na(f, nf, WMAX);
    size_t n = strftime(r, sizeof r, nf, t);
    if (!n && !max)
        return 0;
    int w = MultiByteToWideChar(0, 0, r, (int)n + 1, NULL, 0);
    if (!w || (size_t)w > max)
        return 0;
    MultiByteToWideChar(0, 0, r, (int)n + 1, s, w);
    return (size_t)w - 1;
}
EXPORT wc *CDECL _wsetlocale(int cat, const wc *l)
{
    static wc b[64];
    char n[64];
    char *r = setlocale(cat, na(l, n, sizeof n));
    return r ? wi(r, b, 64) : NULL;
}

/* __crtGetLocaleInfoW(lcid, type, buffer, size): the ANSI answer widened */
K32 int GetLocaleInfoA(u32, u32, char *, int);
EXPORT int CDECL __crtGetLocaleInfoW(u32 lcid, u32 type, wc *b, int n)
{
    char r[256];
    int k = GetLocaleInfoA(lcid, type, r, sizeof r);
    if (!k)
        return 0;
    return MultiByteToWideChar(0, 0, r, k, b, n);
}
/* the numeric and monetary data stay the C locale's */
EXPORT int CDECL __lconv_init(void) { return 0; }

/* ------------------------------------------- environment, arguments */

EXPORT wc **_wenviron;
EXPORT wc **__winitenv;
EXPORT wc **__wargv;
EXPORT wc *_wcmdln;
EXPORT wc *_wpgmptr;
static void wide_ready(void);
EXPORT wc ***CDECL __p__wenviron(void) { wide_ready(); return &_wenviron; }
EXPORT wc ***CDECL __p___winitenv(void) { wide_ready(); return &__winitenv; }
EXPORT wc ***CDECL __p___wargv(void) { return &__wargv; }
EXPORT wc **CDECL __p__wcmdln(void) { wide_ready(); return &_wcmdln; }
EXPORT wc **CDECL __p__wpgmptr(void) { wide_ready(); return &_wpgmptr; }

static wc **wlist(char **v)
{
    int n = 0;
    while (v && v[n])
        n++;
    wc **w = malloc((size_t)(n + 1) * sizeof *w);
    if (!w)
        return NULL;
    for (int i = 0; i < n; i++)
        w[i] = wdup(v[i]);
    w[n] = NULL;
    return w;
}
static void wlist_free(wc **w)
{
    if (!w)
        return;
    for (int i = 0; w[i]; i++)
        free(w[i]);
    free(w);
}

/* the wide environment follows the narrow one (_putenv keeps that) */
static void wenv_sync(void)
{
    wc **old = _wenviron;
    _wenviron = wlist(_environ);
    if (old != __winitenv)
        wlist_free(old);
}

EXPORT wc *CDECL _wgetenv(const wc *name)
{
    wide_ready();
    if (!name)
        return NULL;
    size_t n = wcslen(name);
    for (int i = 0; _wenviron && _wenviron[i]; i++)
        if (!_wcsnicmp(_wenviron[i], name, n) && _wenviron[i][n] == '=')
            return _wenviron[i] + n + 1;
    return NULL;
}
EXPORT int CDECL _wputenv(const wc *s)
{
    wide_ready();
    char *a = ndup(s);
    if (!a)
        return -1;
    int r = _putenv(a);
    free(a);
    if (!r)
        wenv_sync();
    return r;
}

typedef struct { int newmode; } startupinfo_t;
EXPORT int CDECL __wgetmainargs(int *argc, wc ***argv, wc ***envp, int glob, startupinfo_t *si)
{
    int ac;
    char **av, **ev;
    __getmainargs(&ac, &av, &ev, glob, si);
    wide_ready();
    if (!__wargv)
        __wargv = wlist(av);
    *argc = ac;
    *argv = __wargv;
    *envp = _wenviron;
    return 0;
}

/* the wide environment and names are made on first use, as Windows 98's
 * run-time library does for a program whose main is not wmain: until
 * then _wenviron is NULL */
static void wide_ready(void)
{
    static int done;
    if (done)
        return;
    done = 1;
    __winitenv = _wenviron = wlist(_environ);
    _wcmdln = wdup(_acmdln);
    _wpgmptr = wdup(_pgmptr);
}

/* ------------------------------------------------- spawn and exec */

/* the arguments and environment, narrow, for the narrow call */
static long wspawn(int mode, const wc *name, const wc *const *av, const wc *const *ev, int path)
{
    int na_ = 0, ne = 0;
    while (av && av[na_])
        na_++;
    while (ev && ev[ne])
        ne++;
    char **a = malloc((size_t)(na_ + 1) * sizeof *a), **e = ev ? malloc((size_t)(ne + 1) * sizeof *e) : NULL;
    char *n = ndup(name);
    long r = -1;
    if (a && n && (!ev || e)) {
        for (int i = 0; i < na_; i++)
            a[i] = ndup(av[i]);
        a[na_] = NULL;
        for (int i = 0; e && i < ne; i++)
            e[i] = ndup(ev[i]);
        if (e)
            e[ne] = NULL;
        r = path ? _spawnvpe(mode, n, (const char *const *)a, (const char *const *)e)
                 : _spawnve(mode, n, (const char *const *)a, (const char *const *)e);
        for (int i = 0; i < na_; i++)
            free(a[i]);
        for (int i = 0; e && i < ne; i++)
            free(e[i]);
    } else
        crt_errno = ENOMEM;
    free(a);
    free(e);
    free(n);
    return r;
}

/* the list forms gather their arguments (the environment after NULL) */
#define WLIST(last, envp)                                                   \
    const wc *v[64];                                                        \
    int k = 0;                                                              \
    va_list ap;                                                             \
    va_start(ap, last);                                                     \
    for (const wc *x = a0; x && k < 63; x = va_arg(ap, const wc *))         \
        v[k++] = x;                                                         \
    v[k] = NULL;                                                            \
    const wc *const *envp = NULL;                                           \
    (void)envp;
#define WENV(envp) envp = va_arg(ap, const wc *const *);

EXPORT long CDECL _wspawnv(int m, const wc *n, const wc *const *av) { return wspawn(m, n, av, NULL, 0); }
EXPORT long CDECL _wspawnve(int m, const wc *n, const wc *const *av, const wc *const *e) { return wspawn(m, n, av, e, 0); }
EXPORT long CDECL _wspawnvp(int m, const wc *n, const wc *const *av) { return wspawn(m, n, av, NULL, 1); }
EXPORT long CDECL _wspawnvpe(int m, const wc *n, const wc *const *av, const wc *const *e) { return wspawn(m, n, av, e, 1); }
EXPORT long CDECL _wexecv(const wc *n, const wc *const *av) { return wspawn(2, n, av, NULL, 0); }
EXPORT long CDECL _wexecve(const wc *n, const wc *const *av, const wc *const *e) { return wspawn(2, n, av, e, 0); }
EXPORT long CDECL _wexecvp(const wc *n, const wc *const *av) { return wspawn(2, n, av, NULL, 1); }
EXPORT long CDECL _wexecvpe(const wc *n, const wc *const *av, const wc *const *e) { return wspawn(2, n, av, e, 1); }

EXPORT long CDECL _wspawnl(int m, const wc *n, const wc *a0, ...)
{ WLIST(a0, e) va_end(ap); return wspawn(m, n, v, NULL, 0); }
EXPORT long CDECL _wspawnlp(int m, const wc *n, const wc *a0, ...)
{ WLIST(a0, e) va_end(ap); return wspawn(m, n, v, NULL, 1); }
EXPORT long CDECL _wspawnle(int m, const wc *n, const wc *a0, ...)
{ WLIST(a0, e) WENV(e) va_end(ap); return wspawn(m, n, v, e, 0); }
EXPORT long CDECL _wspawnlpe(int m, const wc *n, const wc *a0, ...)
{ WLIST(a0, e) WENV(e) va_end(ap); return wspawn(m, n, v, e, 1); }
EXPORT long CDECL _wexecl(const wc *n, const wc *a0, ...)
{ WLIST(a0, e) va_end(ap); return wspawn(2, n, v, NULL, 0); }
EXPORT long CDECL _wexeclp(const wc *n, const wc *a0, ...)
{ WLIST(a0, e) va_end(ap); return wspawn(2, n, v, NULL, 1); }
EXPORT long CDECL _wexecle(const wc *n, const wc *a0, ...)
{ WLIST(a0, e) WENV(e) va_end(ap); return wspawn(2, n, v, e, 0); }
EXPORT long CDECL _wexeclpe(const wc *n, const wc *a0, ...)
{ WLIST(a0, e) WENV(e) va_end(ap); return wspawn(2, n, v, e, 1); }

/* ------------------------------------------------------------ heap */

/* the run-time heap is the process heap: nothing to add, set or count
 * (Windows 98 answers these the same way for a system heap) */
#define HEAPOK (-2)
#define HEAPEND (-5)
EXPORT int CDECL _heapadd(void *p, size_t n) { crt_errno = 40 /* ENOSYS */; return -1; }
EXPORT int CDECL _heapset(unsigned fill) { return HEAPOK; }
EXPORT int CDECL _heapused(size_t *used, size_t *commit) { crt_errno = 40; return -1; }
/* _heapwalk(entry): no entries are reported (the system heap is not
 * walkable through the run-time library here) */
EXPORT int CDECL _heapwalk(void *entry) { return HEAPEND; }
/* the small-block heap threshold: kept, the process heap serves all sizes */
static size_t sbh = 0;
EXPORT size_t CDECL _get_sbh_threshold(void) { return sbh; }
EXPORT int CDECL _set_sbh_threshold(size_t n)
{
    if (n > 1016)
        return 0;
    sbh = n;
    return 1;
}
