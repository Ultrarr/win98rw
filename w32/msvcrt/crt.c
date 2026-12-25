/* MSVCRT.DLL for win98rw: startup, memory, strings, ctype, stdlib, time
 * and math. Exports carry the names of the Microsoft C runtime, so that
 * programs built with MinGW or Visual C++ against MSVCRT.DLL run on it.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "crt.h"

int crt_errno;
EXPORT int *CDECL _errno(void) { return &crt_errno; }

void crt_seterr_win(u32 e)
{
    switch (e) {
    case 2: case 3: crt_errno = ENOENT; break;
    case 4: crt_errno = EMFILE; break;
    case 5: crt_errno = EACCES; break;
    case 6: crt_errno = EBADF; break;
    case 8: case 14: crt_errno = ENOMEM; break;
    case 80: case 183: crt_errno = EEXIST; break;
    case 112: crt_errno = ENOSPC; break;
    default: crt_errno = EINVAL; break;
    }
}

int crt_win_err(void)
{
    crt_seterr_win(GetLastError());
    return -1;
}

/* ------------------------------------------------------------ memory */

static HANDLE heap(void)
{
    static HANDLE h;
    if (!h)
        h = GetProcessHeap();
    return h;
}

/* called by the program: KERNEL32 finds memory for n bytes first, others may
 * run meanwhile (as room_ahead of w32/lib/ahead.h) */
#define ROOM(n) ((u32)__builtin_return_address(0) < 0xB8000000u ? room(n) : (void)0)
static void room(size_t n)
{
    static const u32 never;
    static const volatile u32 *lent;
    static void (__stdcall *more)(u32);
    if (!lent) {
        HANDLE k = GetModuleHandleA("KERNEL32.DLL");
        const volatile u32 *(__stdcall *addr)(void) = (void *)GetProcAddress(k, "W98RW_LentAddr");
        more = (void *)GetProcAddress(k, "W98RW_RoomAhead");
        lent = addr && more ? addr() : &never;
    }
    if (more && (n >= 0x10000 || *lent))
        more(n);
}

EXPORT void *CDECL malloc(size_t n)
{
    ROOM(n);
    void *p = HeapAlloc(heap(), 0, n ? n : 1);
    if (!p)
        crt_errno = ENOMEM;
    return p;
}

EXPORT void CDECL free(void *p) { if (p) HeapFree(heap(), 0, p); }

EXPORT void *CDECL calloc(size_t n, size_t s)
{
    u64 t = (u64)n * s;
    if (t > 0x7FFFFFFF) {
        crt_errno = ENOMEM;
        return NULL;
    }
    ROOM((size_t)t);
    return HeapAlloc(heap(), 8 /* HEAP_ZERO_MEMORY */, t ? (u32)t : 1);
}

EXPORT void *CDECL realloc(void *p, size_t n)
{
    ROOM(n);
    if (!p)
        return malloc(n);
    if (!n) {
        free(p);
        return NULL;
    }
    return HeapReAlloc(heap(), 0, p, n);
}

EXPORT size_t CDECL _msize(void *p) { return HeapSize(heap(), 0, p); }
EXPORT void *CDECL _expand(void *p, size_t n) { return HeapReAlloc(heap(), 0x10, p, n); }
EXPORT int CDECL _heapchk(void) { return -2; /* _HEAPOK */ }
EXPORT int CDECL _heapmin(void) { return 0; }

/* ------------------------------------------------------------ strings */

#define MEMFN(type) EXPORT type CDECL
#include "../lib/memfn.h"

EXPORT int CDECL memcmp(const void *a, const void *b, size_t n)
{
    int d = mem_diff(a, b, n);
    return d < 0 ? -1 : d > 0;
}

EXPORT void *CDECL memchr(const void *s, int c, size_t n)
{
    const u8 *p = s;
    for (; n; n--, p++)
        if (*p == (u8)c)
            return (void *)p;
    return NULL;
}

EXPORT char *CDECL strcpy(char *d, const char *s)
{
    char *r = d;
    while ((*d++ = *s++))
        ;
    return r;
}

EXPORT char *CDECL strncpy(char *d, const char *s, size_t n)
{
    size_t i = 0;
    for (; i < n && s[i]; i++)
        d[i] = s[i];
    for (; i < n; i++)
        d[i] = 0;
    return d;
}

EXPORT char *CDECL strcat(char *d, const char *s) { strcpy(d + strlen(d), s); return d; }

EXPORT char *CDECL strncat(char *d, const char *s, size_t n)
{
    char *e = d + strlen(d);
    while (n-- && *s)
        *e++ = *s++;
    *e = 0;
    return d;
}

EXPORT int CDECL strcmp(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return (u8)*a < (u8)*b ? -1 : (u8)*a > (u8)*b;
}

EXPORT int CDECL strncmp(const char *a, const char *b, size_t n)
{
    for (; n; n--, a++, b++) {
        if (*a != *b)
            return (u8)*a < (u8)*b ? -1 : 1;
        if (!*a)
            break;
    }
    return 0;
}

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int upper(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }

EXPORT int CDECL _stricmp(const char *a, const char *b)
{
    while (*a && lower((u8)*a) == lower((u8)*b))
        a++, b++;
    return lower((u8)*a) - lower((u8)*b);
}

EXPORT int CDECL _strnicmp(const char *a, const char *b, size_t n)
{
    for (; n; n--, a++, b++) {
        int x = lower((u8)*a), y = lower((u8)*b);
        if (x != y)
            return x - y;
        if (!x)
            break;
    }
    return 0;
}

EXPORT int CDECL _memicmp(const void *a, const void *b, size_t n)
{
    for (const u8 *x = a, *y = b; n; n--, x++, y++)
        if (lower(*x) != lower(*y))
            return lower(*x) - lower(*y);
    return 0;
}

EXPORT char *CDECL strchr(const char *s, int c)
{
    for (;; s++) {
        if (*s == (char)c)
            return (char *)s;
        if (!*s)
            return NULL;
    }
}

EXPORT char *CDECL strrchr(const char *s, int c)
{
    const char *r = NULL;
    for (;; s++) {
        if (*s == (char)c)
            r = s;
        if (!*s)
            return (char *)r;
    }
}

EXPORT char *CDECL strstr(const char *h, const char *n)
{
    size_t l = strlen(n);
    if (!l)
        return (char *)h;
    for (; *h; h++)
        if (*h == *n && !strncmp(h, n, l))
            return (char *)h;
    return NULL;
}

EXPORT size_t CDECL strspn(const char *s, const char *a)
{
    size_t n = 0;
    while (s[n] && strchr(a, s[n]))
        n++;
    return n;
}

EXPORT size_t CDECL strcspn(const char *s, const char *a)
{
    size_t n = 0;
    while (s[n] && !strchr(a, s[n]))
        n++;
    return n;
}

EXPORT char *CDECL strpbrk(const char *s, const char *a)
{
    s += strcspn(s, a);
    return *s ? (char *)s : NULL;
}

EXPORT char *CDECL strtok(char *s, const char *d)
{
    static char *next;
    if (!s)
        s = next;
    if (!s)
        return NULL;
    s += strspn(s, d);
    if (!*s) {
        next = NULL;
        return NULL;
    }
    char *e = s + strcspn(s, d);
    if (*e)
        *e++ = 0;
    else
        e = NULL;
    next = e;
    return s;
}

EXPORT char *CDECL _strdup(const char *s)
{
    size_t n = strlen(s) + 1;
    char *d = malloc(n);
    if (d)
        memcpy(d, s, n);
    return d;
}

EXPORT char *CDECL _strlwr(char *s) { for (char *p = s; *p; p++) *p = (char)lower((u8)*p); return s; }
EXPORT char *CDECL _strupr(char *s) { for (char *p = s; *p; p++) *p = (char)upper((u8)*p); return s; }

EXPORT char *CDECL _strrev(char *s)
{
    size_t n = strlen(s);
    for (size_t i = 0; i < n / 2; i++) {
        char t = s[i];
        s[i] = s[n - 1 - i];
        s[n - 1 - i] = t;
    }
    return s;
}

EXPORT char *CDECL _strset(char *s, int c) { for (char *p = s; *p; p++) *p = (char)c; return s; }

static const char *const errs[] = {
    "No error", "Operation not permitted", "No such file or directory", "No such process",
    "Interrupted function call", "Input/output error", "No such device or address",
    "Arg list too long", "Exec format error", "Bad file descriptor", "No child processes",
    "Resource temporarily unavailable", "Not enough space", "Permission denied", "Bad address",
    "Unknown error", "Resource device", "File exists", "Improper link", "No such device",
    "Not a directory", "Is a directory", "Invalid argument", "Too many open files in system",
    "Too many open files", "Inappropriate I/O control operation", "Unknown error", "File too large",
    "No space left on device", "Invalid seek", "Read-only file system", "Too many links",
    "Broken pipe", "Domain error", "Result too large",
};

EXPORT char *CDECL strerror(int e)
{
    return (char *)(e >= 0 && e < (int)(sizeof errs / sizeof errs[0]) ? errs[e] : "Unknown error");
}

EXPORT size_t CDECL wcslen(const u16 *s) { size_t n = 0; while (s[n]) n++; return n; }
EXPORT u16 *CDECL wcscpy(u16 *d, const u16 *s) { u16 *r = d; while ((*d++ = *s++)) ; return r; }
EXPORT int CDECL wcscmp(const u16 *a, const u16 *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a < *b ? -1 : *a > *b;
}

/* ------------------------------------------------------------- ctype */

static u16 ctab[257];                   /* [0] is EOF */
EXPORT u16 *_pctype = ctab + 1;
EXPORT u16 *_pwctype = ctab + 1;
EXPORT int __mb_cur_max = 1;
EXPORT u16 **CDECL __p__pctype(void) { return &_pctype; }
EXPORT u16 **CDECL __p__pwctype(void) { return &_pwctype; }
EXPORT int *CDECL __p___mb_cur_max(void) { return &__mb_cur_max; }
EXPORT int CDECL ___mb_cur_max_func(void) { return 1; }
/* "C" locale: no code page, as msvcrt reports before setlocale */
EXPORT unsigned __lc_codepage = 0, __lc_collate_cp = 0;
EXPORT unsigned __lc_handle[6];
EXPORT unsigned CDECL ___lc_codepage_func(void) { return __lc_codepage; }
EXPORT unsigned CDECL ___lc_collate_cp_func(void) { return __lc_collate_cp; }
EXPORT unsigned *CDECL ___lc_handle_func(void) { return __lc_handle; }
EXPORT u16 *CDECL __pctype_func(void) { return _pctype; }

static void ctype_init(void)
{
    for (int c = 0; c < 256; c++) {
        u16 f = 0;
        if (c >= 'A' && c <= 'Z') f |= C_UP | C_AL;
        if (c >= 'a' && c <= 'z') f |= C_LO | C_AL;
        if (c >= '0' && c <= '9') f |= C_DG;
        if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f')) f |= C_HX;
        if (c == ' ' || (c >= 9 && c <= 13)) f |= C_SP;
        if (c == ' ') f |= C_BL;
        if (c < 32 || c == 127) f |= C_CT;
        if (c > 32 && c < 127 && !(f & (C_AL | C_DG))) f |= C_PU;
        ctab[c + 1] = f;
    }
}

static int ct(int c, int m) { return c >= -1 && c < 256 ? (ctab[c + 1] & m) : 0; }
EXPORT int CDECL _isctype(int c, int m) { return ct(c, m); }
EXPORT int CDECL isalpha(int c) { return ct(c, C_AL); }
EXPORT int CDECL isupper(int c) { return ct(c, C_UP); }
EXPORT int CDECL islower(int c) { return ct(c, C_LO); }
EXPORT int CDECL isdigit(int c) { return ct(c, C_DG); }
EXPORT int CDECL isxdigit(int c) { return ct(c, C_HX); }
EXPORT int CDECL isspace(int c) { return ct(c, C_SP); }
EXPORT int CDECL ispunct(int c) { return ct(c, C_PU); }
EXPORT int CDECL isalnum(int c) { return ct(c, C_AL | C_DG); }
EXPORT int CDECL isprint(int c) { return ct(c, C_AL | C_DG | C_PU | C_BL); }
EXPORT int CDECL isgraph(int c) { return ct(c, C_AL | C_DG | C_PU); }
EXPORT int CDECL iscntrl(int c) { return ct(c, C_CT); }
EXPORT int CDECL __isascii(int c) { return (unsigned)c < 128; }
EXPORT int CDECL toupper(int c) { return upper(c); }
EXPORT int CDECL tolower(int c) { return lower(c); }
EXPORT int CDECL _toupper(int c) { return c - 32; }
EXPORT int CDECL _tolower(int c) { return c + 32; }
/* Wide characters: the classes of ASCII and Latin-1 from the table above,
 * letters and case also for Cyrillic (U+0400-U+045F). */
static int wcyr(unsigned c) { return c >= 0x400 && c <= 0x45F; }
EXPORT int CDECL iswctype(u16 c, u16 m)
{
    if (c < 256)
        return ct(c, m);
    if (wcyr(c))
        return m & (C_AL | (c < 0x430 ? C_UP : C_LO));
    return 0;
}
EXPORT int CDECL iswalpha(u16 c) { return iswctype(c, C_AL); }
EXPORT int CDECL iswdigit(u16 c) { return iswctype(c, C_DG); }
EXPORT int CDECL iswspace(u16 c) { return iswctype(c, C_SP); }
EXPORT int CDECL iswupper(u16 c) { return iswctype(c, C_UP); }
EXPORT int CDECL iswlower(u16 c) { return iswctype(c, C_LO); }
EXPORT int CDECL iswxdigit(u16 c) { return iswctype(c, C_HX); }
EXPORT int CDECL iswalnum(u16 c) { return iswctype(c, C_AL | C_DG); }
EXPORT int CDECL iswpunct(u16 c) { return iswctype(c, C_PU); }
EXPORT u16 CDECL towlower(u16 c)
{
    if (c < 128) return (u16)lower(c);
    if ((c >= 0xC0 && c <= 0xDE && c != 0xD7) || (c >= 0x410 && c <= 0x42F)) return c + 32;
    if (c >= 0x400 && c <= 0x40F) return c + 80;
    return c;
}
EXPORT u16 CDECL towupper(u16 c)
{
    if (c < 128) return (u16)upper(c);
    if ((c >= 0xE0 && c <= 0xFE && c != 0xF7) || (c >= 0x430 && c <= 0x44F)) return c - 32;
    if (c >= 0x450 && c <= 0x45F) return c - 80;
    return c;
}

/* Single-byte code pages only (CP1251, CP866): no lead bytes. MinGW's
 * WinMain startup calls it while it splits the command line. */
EXPORT int CDECL _ismbblead(unsigned c) { (void)c; return 0; }

/* ------------------------------------------------------------- stdlib */

EXPORT long CDECL strtol(const char *s, char **end, int base);
EXPORT unsigned long CDECL strtoul(const char *s, char **end, int base);

static u64 parse_u(const char **ps, int base, int *any)
{
    const char *s = *ps;
    if ((base == 0 || base == 16) && s[0] == '0' && (s[1] | 0x20) == 'x' &&
        ct((u8)s[2], C_HX)) {
        s += 2;
        base = 16;
    } else if (base == 0) {
        base = s[0] == '0' ? 8 : 10;
    }
    u64 v = 0;
    *any = 0;
    for (;; s++) {
        int c = (u8)*s, d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if ((c | 0x20) >= 'a' && (c | 0x20) <= 'z') d = (c | 0x20) - 'a' + 10;
        else break;
        if (d >= base)
            break;
        v = v * (u32)base + (u32)d;
        *any = 1;
    }
    *ps = s;
    return v;
}

static s64 parse_s(const char *s, char **end, int base, int *neg_out)
{
    const char *p = s;
    while (isspace((u8)*p))
        p++;
    int neg = 0;
    if (*p == '-' || *p == '+')
        neg = *p++ == '-';
    int any;
    u64 v = parse_u(&p, base, &any);
    if (end)
        *end = (char *)(any ? p : s);
    *neg_out = neg;
    return (s64)v;
}

EXPORT long CDECL strtol(const char *s, char **end, int base)
{
    int neg;
    s64 v = parse_s(s, end, base, &neg);
    if (!neg && (u64)v > 0x7FFFFFFF) { crt_errno = ERANGE; return 0x7FFFFFFF; }
    if (neg && (u64)v > 0x80000000u) { crt_errno = ERANGE; return (long)0x80000000u; }
    return neg ? -(long)v : (long)v;
}

EXPORT unsigned long CDECL strtoul(const char *s, char **end, int base)
{
    int neg;
    s64 v = parse_s(s, end, base, &neg);
    if ((u64)v > 0xFFFFFFFFu) { crt_errno = ERANGE; return 0xFFFFFFFFu; }
    return neg ? -(unsigned long)v : (unsigned long)v;
}

EXPORT s64 CDECL _strtoi64(const char *s, char **end, int base)
{
    int neg;
    s64 v = parse_s(s, end, base, &neg);
    return neg ? -v : v;
}

EXPORT u64 CDECL _strtoui64(const char *s, char **end, int base)
{
    int neg;
    s64 v = parse_s(s, end, base, &neg);
    return neg ? -(u64)v : (u64)v;
}

/* the wide forms parse the ASCII part of the string (digits, signs and
 * spaces are all ASCII) with the narrow ones */
int crt_narrow_num(const wc *s, char *b, int n)
{
    int i = 0;
    for (; i < n - 1 && s[i] && s[i] < 128; i++)
        b[i] = (char)s[i];
    b[i] = 0;
    return i;
}

#define WIDE_NUM(type, name, params, call)                                  \
EXPORT type CDECL name params                                               \
{                                                                           \
    char b[128], *e;                                                        \
    crt_narrow_num(s, b, sizeof b);                                         \
    type v = call;                                                          \
    if (end)                                                                \
        *end = (wc *)s + (e - b);                                           \
    return v;                                                               \
}
WIDE_NUM(long, wcstol, (const wc *s, wc **end, int base), strtol(b, &e, base))
WIDE_NUM(unsigned long, wcstoul, (const wc *s, wc **end, int base), strtoul(b, &e, base))
WIDE_NUM(double, wcstod, (const wc *s, wc **end), strtod(b, &e))

EXPORT int CDECL atoi(const char *s) { return (int)strtol(s, NULL, 10); }
EXPORT long CDECL atol(const char *s) { return strtol(s, NULL, 10); }
EXPORT s64 CDECL _atoi64(const char *s) { return _strtoi64(s, NULL, 10); }

static long double pow10l_(int e)
{
    long double r = 1, b = 10;
    int neg = e < 0;
    unsigned n = neg ? -e : e;
    while (n) {
        if (n & 1)
            r *= b;
        b *= b;
        n >>= 1;
    }
    return neg ? 1 / r : r;
}

EXPORT double CDECL strtod(const char *s, char **end)
{
    const char *p = s;
    while (isspace((u8)*p))
        p++;
    int neg = 0;
    if (*p == '-' || *p == '+')
        neg = *p++ == '-';
    long double v = 0;
    int digits = 0, exp = 0;
    while (*p >= '0' && *p <= '9') {
        v = v * 10 + (*p++ - '0');
        digits++;
    }
    if (*p == '.') {
        p++;
        while (*p >= '0' && *p <= '9') {
            v = v * 10 + (*p++ - '0');
            exp--;
            digits++;
        }
    }
    if (!digits) {
        if (end)
            *end = (char *)s;
        return 0;
    }
    if ((*p | 0x20) == 'e') {
        const char *q = p + 1;
        int en = 0;
        if (*q == '-' || *q == '+')
            en = *q++ == '-';
        if (*q >= '0' && *q <= '9') {
            int e = 0;
            while (*q >= '0' && *q <= '9')
                e = e * 10 + (*q++ - '0');
            exp += en ? -e : e;
            p = q;
        }
    }
    if (end)
        *end = (char *)p;
    v *= pow10l_(exp);
    return neg ? -(double)v : (double)v;
}

EXPORT double CDECL atof(const char *s) { return strtod(s, NULL); }

static char *utoa_(u64 v, char *buf, int radix, int neg)
{
    char t[72];
    int n = 0;
    do {
        int d = (int)(v % (u32)radix);
        t[n++] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
        v /= (u32)radix;
    } while (v);
    char *p = buf;
    if (neg)
        *p++ = '-';
    while (n)
        *p++ = t[--n];
    *p = 0;
    return buf;
}

EXPORT char *CDECL _itoa(int v, char *b, int r) { return utoa_(r == 10 && v < 0 ? -(s64)v : (u32)v, b, r, r == 10 && v < 0); }
EXPORT char *CDECL _ltoa(long v, char *b, int r) { return _itoa((int)v, b, r); }
EXPORT char *CDECL _ultoa(unsigned long v, char *b, int r) { return utoa_(v, b, r, 0); }
EXPORT char *CDECL _i64toa(s64 v, char *b, int r) { return utoa_(r == 10 && v < 0 ? -(u64)v : (u64)v, b, r, r == 10 && v < 0); }
EXPORT char *CDECL _ui64toa(u64 v, char *b, int r) { return utoa_(v, b, r, 0); }

EXPORT int CDECL abs(int v) { return v < 0 ? -v : v; }
EXPORT long CDECL labs(long v) { return v < 0 ? -v : v; }
typedef struct { int quot, rem; } div_t;
EXPORT div_t CDECL div(int a, int b) { div_t r = { a / b, a % b }; return r; }
EXPORT div_t CDECL ldiv(long a, long b) { div_t r = { (int)(a / b), (int)(a % b) }; return r; }

static u32 rnd = 1;
EXPORT void CDECL srand(unsigned s) { rnd = s; }
EXPORT int CDECL rand(void) { rnd = rnd * 214013 + 2531011; return (int)(rnd >> 16 & 0x7FFF); }

static void swap_(u8 *a, u8 *b, size_t n) { while (n--) { u8 t = *a; *a++ = *b; *b++ = t; } }

EXPORT void CDECL qsort(void *base, size_t n, size_t sz, int (CDECL *cmp)(const void *, const void *))
{
    u8 *b = base;
    while (n > 1) {                     /* quicksort, recursing on the smaller side */
        size_t mid = n / 2, i = 0, j;
        swap_(b + mid * sz, b + (n - 1) * sz, sz);
        u8 *piv = b + (n - 1) * sz;
        for (j = 0; j < n - 1; j++)
            if (cmp(b + j * sz, piv) < 0) {
                if (i != j)
                    swap_(b + i * sz, b + j * sz, sz);
                i++;
            }
        swap_(b + i * sz, piv, sz);
        if (i < n - 1 - i) {
            qsort(b, i, sz, cmp);
            b += (i + 1) * sz;
            n -= i + 1;
        } else {
            qsort(b + (i + 1) * sz, n - i - 1, sz, cmp);
            n = i;
        }
    }
}

EXPORT void *CDECL bsearch(const void *key, const void *base, size_t n, size_t sz,
                           int (CDECL *cmp)(const void *, const void *))
{
    size_t lo = 0, hi = n;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        const u8 *e = (const u8 *)base + mid * sz;
        int c = cmp(key, e);
        if (!c)
            return (void *)e;
        if (c < 0) hi = mid; else lo = mid + 1;
    }
    return NULL;
}

/* environment: a malloc'ed copy of KERNEL32's block as char *[] */
EXPORT char **_environ;
EXPORT char **__initenv;
EXPORT char ***CDECL __p__environ(void) { return &_environ; }
EXPORT char ***CDECL __p___initenv(void) { return &__initenv; }

static void env_init(void)
{
    char *e = GetEnvironmentStrings();
    int n = 0;
    for (char *p = e; *p; p += strlen(p) + 1)
        n++;
    _environ = malloc((size_t)(n + 1) * sizeof(char *));
    int i = 0;
    for (char *p = e; *p; p += strlen(p) + 1)
        _environ[i++] = _strdup(p);
    _environ[i] = NULL;
    __initenv = _environ;
}

EXPORT char *CDECL getenv(const char *name)
{
    size_t l = strlen(name);
    for (char **e = _environ; e && *e; e++)
        if (!_strnicmp(*e, name, l) && (*e)[l] == '=')
            return *e + l + 1;
    return NULL;
}

EXPORT int CDECL _putenv(const char *s)
{
    const char *eq = strchr(s, '=');
    if (!eq)
        return -1;
    size_t l = (size_t)(eq - s), n = 0;
    for (; _environ[n]; n++)
        if (!_strnicmp(_environ[n], s, l) && _environ[n][l] == '=') {
            _environ[n] = _strdup(s);
            return 0;
        }
    char **ne = realloc(_environ, (n + 2) * sizeof(char *));
    if (!ne)
        return -1;
    ne[n] = _strdup(s);
    ne[n + 1] = NULL;
    _environ = ne;
    return 0;
}

/* ----------------------------------------------------- startup, exit */

EXPORT int __argc;
EXPORT char **__argv;
EXPORT char *_acmdln;
EXPORT char *_pgmptr;
EXPORT int _fmode, _commode;
EXPORT unsigned _osver = 0x07CE, _winver = 0x040A, _winmajor = 4, _winminor = 10;
EXPORT int *CDECL __p___argc(void) { return &__argc; }
EXPORT char ***CDECL __p___argv(void) { return &__argv; }
EXPORT char **CDECL __p__acmdln(void) { return &_acmdln; }
EXPORT char **CDECL __p__pgmptr(void) { return &_pgmptr; }
EXPORT int *CDECL __p__fmode(void) { return &_fmode; }
EXPORT int *CDECL __p__commode(void) { return &_commode; }
EXPORT void CDECL __set_app_type(int t) { (void)t; }
EXPORT void CDECL __setusermatherr(void *f) { (void)f; }

/* argv the Microsoft way: quotes group, backslashes before a quote escape */
static void args_init(void)
{
    const char *c = GetCommandLineA();
    _acmdln = (char *)c;
    size_t len = strlen(c);
    char *buf = malloc(len + 1);
    char **av = malloc((len / 2 + 2) * sizeof(char *));
    int ac = 0;
    char *o = buf;
    while (*c) {
        while (*c == ' ' || *c == '\t')
            c++;
        if (!*c)
            break;
        av[ac++] = o;
        int q = 0;
        while (*c && (q || (*c != ' ' && *c != '\t'))) {
            int bs = 0;
            while (*c == '\\') {
                bs++;
                c++;
            }
            if (*c == '"') {
                for (int i = 0; i < bs / 2; i++)
                    *o++ = '\\';
                if (bs & 1)
                    *o++ = '"';
                else
                    q = !q;
                c++;
            } else {
                for (int i = 0; i < bs; i++)
                    *o++ = '\\';
                if (*c && (q || (*c != ' ' && *c != '\t')))
                    *o++ = *c++;
            }
        }
        *o++ = 0;
    }
    av[ac] = NULL;
    __argc = ac;
    __argv = av;
    static char path[260];
    GetModuleFileNameA(NULL, path, sizeof path);
    _pgmptr = path;
}

static int inited;
static void crt_init(void)
{
    if (inited)
        return;
    inited = 1;
    ctype_init();
    env_init();
    args_init();
    crt_stdio_init();
    crt_more98_init();
    crt_cxx98_init();
}

EXPORT int CDECL __getmainargs(int *argc, char ***argv, char ***envp, int glob, void *si)
{
    (void)glob; (void)si;
    crt_init();
    *argc = __argc;
    *argv = __argv;
    *envp = _environ;
    return 0;
}

typedef void (CDECL *vfn)(void);
typedef int (CDECL *ifn)(void);

EXPORT void CDECL _initterm(vfn *a, vfn *b)
{
    for (; a < b; a++)
        if (*a)
            (*a)();
}

EXPORT int CDECL _initterm_e(ifn *a, ifn *b)
{
    for (; a < b; a++)
        if (*a) {
            int r = (*a)();
            if (r)
                return r;
        }
    return 0;
}

#define MAX_ATEXIT 64
static vfn atexit_fns[MAX_ATEXIT];
static int natexit;

EXPORT vfn CDECL _onexit(vfn f)
{
    if (natexit >= MAX_ATEXIT)
        return NULL;
    atexit_fns[natexit++] = f;
    return f;
}

EXPORT int CDECL atexit(vfn f) { return _onexit(f) ? 0 : -1; }

/* a DLL's own exit list (its CRT made it with malloc and runs it when the
 * DLL is detached): f is appended to [*begin, *end), not to the
 * program's list, which runs after the DLL may be gone */
EXPORT vfn CDECL __dllonexit(vfn f, vfn **begin, vfn **end)
{
    if (!begin || !end)
        return NULL;
    size_t n = *begin && *end > *begin ? (size_t)(*end - *begin) : 0;
    vfn *t = realloc(*begin, (n + 1) * sizeof *t);
    if (!t)
        return NULL;
    t[n] = f;
    *begin = t;
    *end = t + n + 1;
    return f;
}

static void run_atexit(void)
{
    while (natexit > 0)
        atexit_fns[--natexit]();
}

EXPORT void CDECL _cexit(void) { run_atexit(); crt_flush_all(); }
EXPORT void CDECL _c_exit(void) { crt_flush_all(); }

EXPORT void CDECL exit(int code)
{
    run_atexit();
    crt_flush_all();
    ExitProcess((u32)code);
}

EXPORT void CDECL _exit(int code) { crt_flush_all(); ExitProcess((u32)code); }

static void err_out(const char *s)
{
    u32 w;
    WriteFile(GetStdHandle((u32)-12), s, strlen(s), &w, NULL);
}

EXPORT void CDECL abort(void)
{
    crt_flush_all();
    err_out("\r\nabnormal program termination\r\n");
    ExitProcess(3);
}

EXPORT void CDECL _amsg_exit(int n)
{
    char b[48] = "\r\nruntime error R6000\r\n";
    b[17] = (char)('0' + n / 100 % 10);
    b[18] = (char)('0' + n / 10 % 10);
    b[19] = (char)('0' + n % 10);
    err_out(b);
    ExitProcess(255);
}

EXPORT void CDECL _assert(const char *e, const char *f, unsigned line)
{
    char b[24];
    err_out("Assertion failed: ");
    err_out(e);
    err_out(", file ");
    err_out(f);
    err_out(", line ");
    err_out(_ultoa(line, b, 10));
    err_out("\r\n");
    abort();
}

typedef void (CDECL *sig_t_)(int);
static sig_t_ sigs[32];
EXPORT sig_t_ CDECL signal(int s, sig_t_ h)
{
    if (s < 0 || s >= 32)
        return (sig_t_)-1;
    sig_t_ o = sigs[s];
    sigs[s] = h;
    return o;
}

EXPORT int CDECL raise(int s)
{
    if (s < 0 || s >= 32)
        return -1;
    sig_t_ h = sigs[s];
    if (h == (sig_t_)1)                 /* SIG_IGN */
        return 0;
    if (!h) {
        if (s == 22)                    /* SIGABRT */
            abort();
        exit(3);
    }
    sigs[s] = NULL;
    h(s);
    return 0;
}

EXPORT void CDECL _lock(int n) { (void)n; }
EXPORT void CDECL _unlock(int n) { (void)n; }

/* the C locale only */
struct lconv_ {
    char *decimal_point, *thousands_sep, *grouping, *int_curr_symbol, *currency_symbol,
         *mon_decimal_point, *mon_thousands_sep, *mon_grouping, *positive_sign, *negative_sign;
    char int_frac_digits, frac_digits, p_cs_precedes, p_sep_by_space, n_cs_precedes,
         n_sep_by_space, p_sign_posn, n_sign_posn;
};
static struct lconv_ lc = { ".", "", "", "", "", "", "", "", "", "", 127, 127, 127, 127, 127, 127, 127, 127 };
EXPORT struct lconv_ *CDECL localeconv(void) { return &lc; }
EXPORT char *CDECL setlocale(int cat, const char *l)
{
    (void)cat;
    if (!l || !*l || !strcmp(l, "C"))
        return "C";
    return NULL;
}

/* -------------------------------------------------------------- time */

static int leap(int y) { return (y % 4 == 0 && y % 100) || y % 400 == 0; }
static const u16 mdays[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };

static time_t_ mk(const struct tm_ *t)
{
    int y = t->year + 1900;
    long days = 0;
    for (int i = 1970; i < y; i++)
        days += 365 + leap(i);
    for (int m = 0; m < t->mon; m++)
        days += mdays[m] + (m == 1 && leap(y));
    days += t->mday - 1;
    return ((days * 24 + t->hour) * 60 + t->min) * 60 + t->sec;
}

EXPORT time_t_ CDECL time(time_t_ *out)
{
    struct systime st;
    GetLocalTime(&st);
    struct tm_ t = { st.s, st.mi, st.h, st.d, st.mo - 1, st.y - 1900, 0, 0, 0 };
    time_t_ v = mk(&t);
    if (out)
        *out = v;
    return v;
}

EXPORT time_t_ CDECL mktime(struct tm_ *t) { return mk(t); }

EXPORT struct tm_ *CDECL gmtime(const time_t_ *tp)
{
    static struct tm_ t;
    long v = *tp, days = v / 86400, rem = v % 86400;
    if (rem < 0) { rem += 86400; days--; }
    t.hour = (int)(rem / 3600);
    t.min = (int)(rem % 3600 / 60);
    t.sec = (int)(rem % 60);
    t.wday = (int)((days + 4) % 7);
    int y = 1970;
    while (days >= 365 + leap(y)) { days -= 365 + leap(y); y++; }
    t.year = y - 1900;
    t.yday = (int)days;
    int m = 0;
    while (days >= mdays[m] + (m == 1 && leap(y))) { days -= mdays[m] + (m == 1 && leap(y)); m++; }
    t.mon = m;
    t.mday = (int)days + 1;
    t.isdst = 0;
    return &t;
}

EXPORT struct tm_ *CDECL localtime(const time_t_ *tp) { return gmtime(tp); }   /* DOS keeps local time */
EXPORT double CDECL difftime(time_t_ a, time_t_ b) { return (double)(a - b); }
EXPORT long CDECL clock(void) { static u32 t0; if (!t0) t0 = GetTickCount(); return (long)(GetTickCount() - t0); }

static char *two(char *p, int v) { *p++ = (char)('0' + v / 10 % 10); *p++ = (char)('0' + v % 10); return p; }

EXPORT char *CDECL asctime(const struct tm_ *t)
{
    static char b[26];
    char *p = b;
    memcpy(p, crt_days[t->wday % 7 * 2], 3); p += 3; *p++ = ' ';
    memcpy(p, crt_months[t->mon % 12 * 2], 3); p += 3; *p++ = ' ';
    p = two(p, t->mday); *p++ = ' ';
    p = two(p, t->hour); *p++ = ':';
    p = two(p, t->min); *p++ = ':';
    p = two(p, t->sec); *p++ = ' ';
    int y = t->year + 1900;
    p = two(p, y / 100); p = two(p, y % 100);
    *p++ = '\n'; *p = 0;
    return b;
}

EXPORT char *CDECL ctime(const time_t_ *t) { return asctime(localtime(t)); }

/* v in w digits; bare: without its leading zeros */
static char *digits(char *p, int v, int w, int bare)
{
    char d[4];
    for (int i = w; i-- > 0; v /= 10)
        d[i] = (char)('0' + v % 10);
    int i = 0;
    while (bare && i < w - 1 && d[i] == '0')
        i++;
    while (i < w)
        *p++ = d[i++];
    return p;
}

/* The C locale's strftime as Windows 98 SE's: "%#" drops leading zeros and
 * makes %c and %x long, an unknown letter gives nothing, and 0 is the
 * answer when the text and its end do not fit */
EXPORT size_t CDECL strftime(char *s, size_t max, const char *f, const struct tm_ *t)
{
    static u8 zone;
    size_t n = 0;
    if (!max)
        return 0;
    for (; *f; f++) {
        char tmp[64], *p = tmp;             /* the longest: "Wednesday, September 30, 1998 12:00:00" */
        const char *add = tmp;
        int bare = 0;
        if (*f != '%') {
            *p++ = *f;
        } else {
            if (*++f == '#') {
                bare = 1;
                f++;
            }
            switch (*f) {
            case 'a': add = crt_days[t->wday % 7 * 2]; break;
            case 'A': add = crt_days[t->wday % 7 * 2 + 1]; break;
            case 'b': add = crt_months[t->mon % 12 * 2]; break;
            case 'B': add = crt_months[t->mon % 12 * 2 + 1]; break;
            case 'c': p += strftime(tmp, sizeof tmp, bare ? "%A, %B %d, %Y %X" : "%m/%d/%y %X", t); break;
            case 'd': p = digits(p, t->mday, 2, bare); break;
            case 'H': p = digits(p, t->hour, 2, bare); break;
            case 'I': p = digits(p, (t->hour + 11) % 12 + 1, 2, bare); break;
            case 'j': p = digits(p, t->yday + 1, 3, bare); break;
            case 'm': p = digits(p, t->mon + 1, 2, bare); break;
            case 'M': p = digits(p, t->min, 2, bare); break;
            case 'p': add = t->hour < 12 ? "AM" : "PM"; break;
            case 'S': p = digits(p, t->sec, 2, bare); break;
            case 'U': p = digits(p, (t->yday + 7 - t->wday) / 7, 2, bare); break;              /* weeks from Sunday */
            case 'w': p = digits(p, t->wday, 1, bare); break;
            case 'W': p = digits(p, (t->yday + 7 - (t->wday + 6) % 7) / 7, 2, bare); break;    /* from Monday */
            case 'x': p += strftime(tmp, sizeof tmp, bare ? "%A, %B %d, %Y" : "%m/%d/%y", t); break;
            case 'X': p += strftime(tmp, sizeof tmp, "%H:%M:%S", t); break;
            case 'y': p = digits(p, t->year % 100, 2, bare); break;
            case 'Y': p = digits(p, t->year + 1900, 4, 0); break;
            case 'z': case 'Z':
                if (!zone) {
                    zone = 1;
                    _tzset();
                }
                add = _tzname[t->isdst != 0];
                break;
            case '%': *p++ = '%'; break;
            case 0: f--; break;                 /* "%" at the end */
            }
        }
        size_t len = add == tmp ? (size_t)(p - tmp) : strlen(add);
        if (n + len >= max) {
            s[n] = 0;
            return 0;
        }
        memcpy(s + n, add, len);
        n += len;
    }
    s[n] = 0;
    return n;
}

/* -------------------------------------------------------------- math */

#define X87_1(name, op) EXPORT double CDECL name(double x) { double r; __asm__(op : "=t"(r) : "0"(x)); return r; }
X87_1(sqrt, "fsqrt")
X87_1(fabs, "fabs")
X87_1(sin, "fsin")
X87_1(cos, "fcos")

EXPORT double CDECL tan(double x) { double r, one; __asm__("fptan" : "=t"(one), "=u"(r) : "0"(x)); (void)one; return r; }
EXPORT double CDECL atan2(double y, double x) { double r; __asm__("fpatan" : "=t"(r) : "0"(x), "u"(y) : "st(1)"); return r; }
EXPORT double CDECL atan(double x) { return atan2(x, 1.0); }
EXPORT double CDECL asin(double x) { return atan2(x, sqrt(1.0 - x * x)); }
EXPORT double CDECL acos(double x) { return atan2(sqrt(1.0 - x * x), x); }

static double round_mode(double x, u16 mode)
{
    u16 cw, ncw;
    double r;
    __asm__ volatile("fnstcw %0" : "=m"(cw));
    ncw = (u16)((cw & ~0x0C00) | mode);
    __asm__ volatile("fldcw %0" :: "m"(ncw));
    __asm__ volatile("frndint" : "=t"(r) : "0"(x));
    __asm__ volatile("fldcw %0" :: "m"(cw));
    return r;
}
EXPORT double CDECL floor(double x) { return round_mode(x, 0x0400); }
EXPORT double CDECL ceil(double x) { return round_mode(x, 0x0800); }

EXPORT double CDECL log(double x) { double r; __asm__("fldln2\n fxch\n fyl2x" : "=t"(r) : "0"(x)); return r; }
EXPORT double CDECL log10(double x) { double r; __asm__("fldlg2\n fxch\n fyl2x" : "=t"(r) : "0"(x)); return r; }

/* 2^y for any y: split into integer and fraction */
static double exp2_(double y)
{
    double i = round_mode(y, 0x0C00), f = y - i, r;
    __asm__("f2xm1" : "=t"(r) : "0"(f));
    r += 1.0;
    __asm__("fscale" : "=t"(r) : "0"(r), "u"(i));
    return r;
}

EXPORT double CDECL exp(double x) { return exp2_(x * 1.4426950408889634); }

EXPORT double CDECL pow(double x, double y)
{
    if (y == 0)
        return 1;
    if (x == 0)
        return 0;
    double yi = round_mode(y, 0x0C00);
    if (x < 0) {
        if (yi != y) {
            crt_errno = 33;             /* EDOM */
            return 0.0 / 0.0;
        }
        double r = exp2_(y * (log(-x) * 1.4426950408889634));
        long long n = (long long)yi;
        return (n & 1) ? -r : r;
    }
    return exp2_(y * (log(x) * 1.4426950408889634));
}

EXPORT double CDECL fmod(double x, double y)
{
    double r;
    __asm__("1: fprem\n fnstsw %%ax\n sahf\n jp 1b" : "=t"(r) : "0"(x), "u"(y) : "ax", "cc");
    return r;
}

EXPORT double CDECL modf(double x, double *ip)
{
    double i = round_mode(x, 0x0C00);
    *ip = i;
    return x - i;
}

EXPORT double CDECL ldexp(double x, int e) { double r, d = e; __asm__("fscale" : "=t"(r) : "0"(x), "u"(d)); return r; }

EXPORT double CDECL frexp(double x, int *e)
{
    if (x == 0) { *e = 0; return 0; }
    union { double d; u64 u; } v = { x };
    int ex = (int)((v.u >> 52) & 0x7FF);
    if (!ex) {                          /* denormal */
        v.d *= 18014398509481984.0;     /* 2^54 */
        ex = (int)((v.u >> 52) & 0x7FF) - 54;
    }
    *e = ex - 1022;
    v.u = (v.u & ~(0x7FFull << 52)) | (1022ull << 52);
    return v.d;
}

EXPORT double CDECL sinh(double x) { double e = exp(x); return (e - 1 / e) / 2; }
EXPORT double CDECL cosh(double x) { double e = exp(x); return (e + 1 / e) / 2; }
EXPORT double CDECL tanh(double x)
{
    if (x > 20 || x < -20)              /* where e^2x would run over */
        return x > 0 ? 1 : -1;
    double e = exp(2 * x);
    return (e - 1) / (e + 1);
}
EXPORT double CDECL _hypot(double x, double y) { return sqrt(x * x + y * y); }
EXPORT double CDECL _copysign(double x, double y) { return (y < 0) != (x < 0) ? -x : x; }
EXPORT int CDECL _isnan(double x) { return x != x; }
EXPORT int CDECL _finite(double x) { return x == x && x - x == 0; }

/* Visual C++ math helpers: the argument(s) are on the x87 stack */
__asm__(".globl __CIsqrt\n__CIsqrt: fsqrt\n ret\n"
        ".globl __CIsin\n__CIsin: fsin\n ret\n"
        ".globl __CIcos\n__CIcos: fcos\n ret\n"
        ".globl __CItan\n__CItan: fptan\n fstp %st(0)\n ret\n"
        ".globl __CIatan\n__CIatan: fld1\n fpatan\n ret\n"
        ".globl __CIatan2\n__CIatan2: fpatan\n ret\n"
        ".globl __CIlog\n__CIlog: fldln2\n fxch\n fyl2x\n ret\n"
        ".globl __CIlog10\n__CIlog10: fldlg2\n fxch\n fyl2x\n ret\n"
        /* _ftol: ST(0) -> EDX:EAX, truncated */
        ".globl __ftol\n__ftol:\n"
        " pushl %ebp\n movl %esp, %ebp\n subl $12, %esp\n"
        " fnstcw -2(%ebp)\n movw -2(%ebp), %ax\n orw $0x0C00, %ax\n movw %ax, -4(%ebp)\n"
        " fldcw -4(%ebp)\n fistpll -12(%ebp)\n fldcw -2(%ebp)\n"
        " movl -12(%ebp), %eax\n movl -8(%ebp), %edx\n leave\n ret\n"
        ".section .drectve\n"
        " .ascii \" -export:_CIsqrt=_CIsqrt -export:_CIsin=_CIsin -export:_CIcos=_CIcos\"\n"
        " .ascii \" -export:_CItan=_CItan -export:_CIatan=_CIatan -export:_CIatan2=_CIatan2\"\n"
        " .ascii \" -export:_CIlog=_CIlog -export:_CIlog10=_CIlog10 -export:_ftol=_ftol\"\n"
        ".text\n");

/* The other ones store the values and call the function: ST(1) is the first
 * argument of two */
#define CI1(fn)                                                             \
    __asm__(".globl __CI" #fn "\n__CI" #fn ":\n subl $8, %esp\n fstpl (%esp)\n" \
            " call _" #fn "\n addl $8, %esp\n ret\n"                        \
            ".section .drectve\n .ascii \" -export:_CI" #fn "\"\n.text\n")
#define CI2(fn)                                                             \
    __asm__(".globl __CI" #fn "\n__CI" #fn ":\n subl $16, %esp\n fstpl 8(%esp)\n fstpl (%esp)\n" \
            " call _" #fn "\n addl $16, %esp\n ret\n"                       \
            ".section .drectve\n .ascii \" -export:_CI" #fn "\"\n.text\n")
CI1(exp); CI1(asin); CI1(acos); CI1(sinh); CI1(cosh); CI1(tanh);
CI2(pow); CI2(fmod);

/* DLL entry: the runtime is set up here, so DLLs that use it work too */
int __stdcall DllMain(HANDLE h, u32 reason, void *res)
{
    (void)h; (void)res;
    if (reason == 1)
        crt_init();
    else if (reason == 0)
        crt_flush_all();
    return 1;
}
