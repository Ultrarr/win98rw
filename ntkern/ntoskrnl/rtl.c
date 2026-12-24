/* SPDX-License-Identifier: GPL-2.0-or-later
 * The run-time library of WDM drivers (docs/WDM.md): counted strings,
 * conversions (code page 1252 is taken as Latin-1), large integers,
 * time fields, bitmaps, GUIDs, the C library that NTOSKRNL exports,
 * interlocked lists, fast mutexes, executive resources, remove locks,
 * the floating point state, and structured exceptions as the Microsoft
 * compiler lays them out. Written from the Windows DDK documentation of
 * these functions and the published layout of Microsoft C's exception
 * frames. */
#include "ntk.h"

/* ------------------------------------------------------- C library */

typedef unsigned char u8;
typedef unsigned u32;
#define MEMFN(type) type __cdecl
#include "../../w32/lib/memfn.h"        /* memcpy, memset, memmove, strlen */

int __cdecl memcmp(const void *x, const void *y, size_t n)
{
    const unsigned char *a = x, *b = y;
    for (; n; n--, a++, b++)
        if (*a != *b)
            return *a < *b ? -1 : 1;
    return 0;
}

void *__cdecl memchr(const void *s, int c, size_t n)
{
    const unsigned char *a = s;
    for (; n; n--, a++)
        if (*a == (unsigned char)c)
            return (void *)a;
    return NULL;
}

static int lc(int c) { return (c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7) ? c + 32 : c; }
static int uc(int c) { return (c >= 'a' && c <= 'z') || (c >= 0xE0 && c <= 0xFE && c != 0xF7) ? c - 32 : c; }

int __cdecl tolower(int c) { return c >= 0 && c < 128 ? lc(c) : c; }
int __cdecl toupper(int c) { return c >= 0 && c < 128 ? uc(c) : c; }
WCHAR __cdecl towlower(WCHAR c) { return (WCHAR)(c < 256 ? lc(c) : c); }
WCHAR __cdecl towupper(WCHAR c) { return (WCHAR)(c < 256 ? uc(c) : c); }
int __cdecl isdigit(int c) { return c >= '0' && c <= '9'; }
int __cdecl isxdigit(int c) { return isdigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
int __cdecl isalpha(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
int __cdecl isalnum(int c) { return isalpha(c) || isdigit(c); }
int __cdecl isspace(int c) { return c == ' ' || (c >= 9 && c <= 13); }
int __cdecl isupper(int c) { return c >= 'A' && c <= 'Z'; }
int __cdecl islower(int c) { return c >= 'a' && c <= 'z'; }
int __cdecl isprint(int c) { return c >= 32 && c < 127; }
int __cdecl iswdigit(WCHAR c) { return c >= '0' && c <= '9'; }
int __cdecl iswspace(WCHAR c) { return c == ' ' || (c >= 9 && c <= 13); }
int __cdecl iswalpha(WCHAR c) { return isalpha(c); }

size_t __cdecl wcslen(const WCHAR *s) { size_t n = 0; while (s[n]) n++; return n; }

/* the other string functions, once for char and once for WCHAR (T; U: how its
 * characters compare) */
#define STRINGS(T, U, LEN, CPY, NCPY, CAT, NCAT, CMP, NCMP, CHR, RCHR, STR, CH)                         \
    T *__cdecl CPY(T *d, const T *s) { T *r = d; while ((*d++ = *s++)); return r; }                    \
    T *__cdecl NCPY(T *d, const T *s, size_t n)                                                        \
    {                                                                                                  \
        T *r = d;                                                                                      \
        for (; n && *s; n--) *d++ = *s++;                                                              \
        while (n--) *d++ = 0;                                                                          \
        return r;                                                                                      \
    }                                                                                                  \
    T *__cdecl CAT(T *d, const T *s) { CPY(d + LEN(d), s); return d; }                                 \
    T *__cdecl NCAT(T *d, const T *s, size_t n)                                                        \
    {                                                                                                  \
        T *e = d + LEN(d);                                                                             \
        while (n-- && *s) *e++ = *s++;                                                                 \
        *e = 0;                                                                                        \
        return d;                                                                                      \
    }                                                                                                  \
    int __cdecl NCMP(const T *a, const T *b, size_t n)                                                 \
    {                                                                                                  \
        for (; n; n--, a++, b++)                                                                       \
            if (*a != *b || !*a)                                                                       \
                return (U)*a - (U)*b;                                                                  \
        return 0;                                                                                      \
    }                                                                                                  \
    int __cdecl CMP(const T *a, const T *b) { return NCMP(a, b, (size_t)-1); }                         \
    T *__cdecl CHR(const T *s, CH c)                                                                   \
    {                                                                                                  \
        for (;; s++) {                                                                                 \
            if (*s == (T)c) return (T *)s;                                                             \
            if (!*s) return NULL;                                                                      \
        }                                                                                              \
    }                                                                                                  \
    T *__cdecl RCHR(const T *s, CH c)                                                                  \
    {                                                                                                  \
        const T *r = NULL;                                                                             \
        for (;; s++) {                                                                                 \
            if (*s == (T)c) r = s;                                                                     \
            if (!*s) return (T *)r;                                                                    \
        }                                                                                              \
    }                                                                                                  \
    T *__cdecl STR(const T *h, const T *n)                                                             \
    {                                                                                                  \
        size_t k = LEN(n);                                                                             \
        for (; *h; h++)                                                                                \
            if (!NCMP(h, n, k))                                                                        \
                return (T *)h;                                                                         \
        return k ? NULL : (T *)h;                                                                      \
    }

STRINGS(char, unsigned char, strlen, strcpy, strncpy, strcat, strncat, strcmp, strncmp, strchr, strrchr, strstr, int)
STRINGS(WCHAR, WCHAR, wcslen, wcscpy, wcsncpy, wcscat, wcsncat, wcscmp, wcsncmp, wcschr, wcsrchr, wcsstr, WCHAR)

int __cdecl _strnicmp(const char *a, const char *b, size_t n)
{
    for (; n; n--, a++, b++) {
        int x = lc((unsigned char)*a), y = lc((unsigned char)*b);
        if (x != y || !x)
            return x - y;
    }
    return 0;
}

int __cdecl _stricmp(const char *a, const char *b) { return _strnicmp(a, b, (size_t)-1); }

int __cdecl _wcsnicmp(const WCHAR *a, const WCHAR *b, size_t n)
{
    for (; n; n--, a++, b++) {
        int x = towlower(*a), y = towlower(*b);
        if (x != y || !x)
            return x - y;
    }
    return 0;
}

int __cdecl _wcsicmp(const WCHAR *a, const WCHAR *b) { return _wcsnicmp(a, b, (size_t)-1); }

char *__cdecl _strlwr(char *s) { for (char *p = s; *p; p++) *p = (char)lc((unsigned char)*p); return s; }
char *__cdecl _strupr(char *s) { for (char *p = s; *p; p++) *p = (char)uc((unsigned char)*p); return s; }
WCHAR *__cdecl _wcslwr(WCHAR *s) { for (WCHAR *p = s; *p; p++) *p = towlower(*p); return s; }
WCHAR *__cdecl _wcsupr(WCHAR *s) { for (WCHAR *p = s; *p; p++) *p = towupper(*p); return s; }

static unsigned long to_ul(const void *sv, int wide, void **end, int base)
{
    const char *a = sv;
    const WCHAR *w = sv;
#define CH(i) (wide ? (unsigned)w[i] : (unsigned)(unsigned char)a[i])
    size_t i = 0;
    while (CH(i) == ' ' || (CH(i) >= 9 && CH(i) <= 13)) i++;
    int neg = 0;
    if (CH(i) == '-' || CH(i) == '+') neg = CH(i++) == '-';
    if ((base == 0 || base == 16) && CH(i) == '0' && (CH(i + 1) | 32) == 'x') {
        i += 2;
        base = 16;
    } else if (base == 0) {
        base = CH(i) == '0' ? 8 : 10;
    }
    unsigned long v = 0;
    for (;; i++) {
        unsigned c = CH(i), d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if ((c | 32) >= 'a' && (c | 32) <= 'z') d = (c | 32) - 'a' + 10;
        else break;
        if (d >= (unsigned)base) break;
        v = v * (unsigned)base + d;
    }
    if (end)
        *end = wide ? (void *)(w + i) : (void *)(a + i);
#undef CH
    return neg ? -v : v;
}

unsigned long __cdecl strtoul(const char *s, char **end, int base) { return to_ul(s, 0, (void **)end, base); }
unsigned long __cdecl wcstoul(const WCHAR *s, WCHAR **end, int base) { return to_ul(s, 1, (void **)end, base); }
long __cdecl strtol(const char *s, char **end, int base) { return (long)strtoul(s, end, base); }
long __cdecl wcstol(const WCHAR *s, WCHAR **end, int base) { return (long)wcstoul(s, end, base); }

int __cdecl atoi(const char *s) { return (int)strtol(s, NULL, 10); }
long __cdecl atol(const char *s) { return strtol(s, NULL, 10); }
int __cdecl _wtoi(const WCHAR *s) { return (int)wcstol(s, NULL, 10); }
long __cdecl _wtol(const WCHAR *s) { return wcstol(s, NULL, 10); }

static char *ul_to_a(unsigned long v, char *buf, int radix, int neg)
{
    char t[40], *p = t + sizeof t;
    *--p = 0;
    do {
        unsigned d = v % (unsigned)radix;
        *--p = (char)(d < 10 ? '0' + d : 'a' + d - 10);
        v /= (unsigned)radix;
    } while (v);
    if (neg) *--p = '-';
    return strcpy(buf, p);
}

char *__cdecl _itoa(int v, char *buf, int radix) { return ul_to_a(radix == 10 && v < 0 ? (unsigned long)-v : (unsigned long)v, buf, radix, radix == 10 && v < 0); }
char *__cdecl _ltoa(long v, char *buf, int radix) { return _itoa((int)v, buf, radix); }
char *__cdecl _ultoa(unsigned long v, char *buf, int radix) { return ul_to_a(v, buf, radix, 0); }

size_t __cdecl mbstowcs(WCHAR *d, const char *s, size_t n);

WCHAR *__cdecl _itow(int v, WCHAR *buf, int radix)
{
    char a[40];
    mbstowcs(buf, _itoa(v, a, radix), sizeof a);
    return buf;
}

size_t __cdecl mbstowcs(WCHAR *d, const char *s, size_t n)
{
    size_t i = 0;
    if (!d)
        return strlen(s);
    for (; i < n && s[i]; i++) d[i] = (UCHAR)s[i];
    if (i < n) d[i] = 0;
    return i;
}

size_t __cdecl wcstombs(char *d, const WCHAR *s, size_t n)
{
    size_t i = 0;
    if (!d)
        return wcslen(s);
    for (; i < n && s[i]; i++) d[i] = s[i] < 256 ? (char)s[i] : '?';
    if (i < n) d[i] = 0;
    return i;
}

static unsigned long rand_state = 1;
int __cdecl rand(void) { rand_state = rand_state * 214013 + 2531011; return (int)((rand_state >> 16) & 0x7FFF); }
void __cdecl srand(unsigned s) { rand_state = s; }

void __cdecl qsort(void *base, size_t n, size_t sz, int (__cdecl *cmp)(const void *, const void *))
{
    char *b = base;
    for (size_t i = 1; i < n; i++)         /* insertion sort: small tables */
        for (size_t j = i; j > 0 && cmp(b + (j - 1) * sz, b + j * sz) > 0; j--)
            for (size_t k = 0; k < sz; k++) {
                char t = b[(j - 1) * sz + k];
                b[(j - 1) * sz + k] = b[j * sz + k];
                b[j * sz + k] = t;
            }
}

/* Microsoft C's 64-bit helpers: arguments on the stack, the callee pops */
#define HELPER2(name, op, type)                                                        \
    static type __attribute__((used)) name##_c(type a, type b) { return op; }          \
    __asm__(".globl __" #name "\n__" #name ":\n\t"                                       \
            "pushl 16(%esp)\n\tpushl 16(%esp)\n\tpushl 16(%esp)\n\tpushl 16(%esp)\n\t" \
            "call _" #name "_c\n\taddl $16, %esp\n\tret $16\n");
HELPER2(allmul, a * b, long long)
HELPER2(alldiv, a / b, long long)
HELPER2(allrem, a % b, long long)
HELPER2(aulldiv, a / b, unsigned long long)
HELPER2(aullrem, a % b, unsigned long long)
/* shifts: the value in EDX:EAX, the count in CL */
__asm__(".globl __allshl\n__allshl:\n\t"
        "cmpb $64, %cl\n\tjae 1f\n\tcmpb $32, %cl\n\tjae 2f\n\t"
        "shldl %cl, %eax, %edx\n\tshll %cl, %eax\n\tret\n"
        "2:\n\tmovl %eax, %edx\n\txorl %eax, %eax\n\tandb $31, %cl\n\tshll %cl, %edx\n\tret\n"
        "1:\n\txorl %eax, %eax\n\txorl %edx, %edx\n\tret\n");
__asm__(".globl __allshr\n__allshr:\n\t"
        "cmpb $64, %cl\n\tjae 1f\n\tcmpb $32, %cl\n\tjae 2f\n\t"
        "shrdl %cl, %edx, %eax\n\tsarl %cl, %edx\n\tret\n"
        "2:\n\tmovl %edx, %eax\n\tsarl $31, %edx\n\tandb $31, %cl\n\tsarl %cl, %eax\n\tret\n"
        "1:\n\tsarl $31, %edx\n\tmovl %edx, %eax\n\tret\n");
__asm__(".globl __aullshr\n__aullshr:\n\t"
        "cmpb $64, %cl\n\tjae 1f\n\tcmpb $32, %cl\n\tjae 2f\n\t"
        "shrdl %cl, %edx, %eax\n\tshrl %cl, %edx\n\tret\n"
        "2:\n\tmovl %edx, %eax\n\txorl %edx, %edx\n\tandb $31, %cl\n\tshrl %cl, %eax\n\tret\n"
        "1:\n\txorl %eax, %eax\n\txorl %edx, %edx\n\tret\n");

/* ---------------------------------------------------- memory */

SIZE_T NTAPI RtlCompareMemory(const VOID *x, const VOID *y, SIZE_T n)
{
    const UCHAR *a = x, *b = y;
    SIZE_T i = 0;
    while (i < n && a[i] == b[i]) i++;
    return i;
}

SIZE_T NTAPI RtlCompareMemoryUlong(PVOID p, SIZE_T n, ULONG v)
{
    const ULONG *a = p;
    SIZE_T i = 0;
    while (i < n / 4 && a[i] == v) i++;
    return i * 4;
}

VOID NTAPI RtlFillMemoryW98(PVOID d, SIZE_T n, UCHAR c) { memset(d, c, n); }
VOID NTAPI RtlZeroMemoryW98(PVOID d, SIZE_T n) { memset(d, 0, n); }
VOID NTAPI RtlMoveMemoryW98(PVOID d, const VOID *s, SIZE_T n) { memmove(d, s, n); }
VOID NTAPI RtlCopyMemoryW98(PVOID d, const VOID *s, SIZE_T n) { memmove(d, s, n); }
VOID NTAPI RtlFillMemoryUlong(PVOID d, SIZE_T n, ULONG v) { ULONG *a = d; for (SIZE_T i = 0; i < n / 4; i++) a[i] = v; }

USHORT FASTCALL RtlUshortByteSwapW98(USHORT v) { return (USHORT)(v << 8 | v >> 8); }
ULONG FASTCALL RtlUlongByteSwapW98(ULONG v) { return __builtin_bswap32(v); }
ULONGLONG FASTCALL RtlUlonglongByteSwapW98(ULONGLONG v) { return __builtin_bswap64(v); }

/* ---------------------------------------------------- strings */

VOID NTAPI RtlInitString(PSTRING s, PCSZ a)
{
    SIZE_T n = a ? strlen(a) : 0;
    if (n > 0xFFFE) n = 0xFFFE;
    s->Buffer = (PCHAR)a;
    s->Length = (USHORT)n;
    s->MaximumLength = a ? (USHORT)(n + 1) : 0;
}

VOID NTAPI RtlInitAnsiString(PANSI_STRING s, PCSZ a) { RtlInitString(s, a); }

VOID NTAPI RtlInitUnicodeString(PUNICODE_STRING s, PCWSTR w)
{
    SIZE_T n = w ? wcslen(w) * 2 : 0;
    if (n > 0xFFFC) n = 0xFFFC;
    s->Buffer = (PWSTR)w;
    s->Length = (USHORT)n;
    s->MaximumLength = w ? (USHORT)(n + 2) : 0;
}

NTSTATUS NTAPI RtlInitUnicodeStringEx(PUNICODE_STRING s, PCWSTR w)
{
    if (w && wcslen(w) * 2 > 0xFFFC)
        return STATUS_NAME_TOO_LONG;
    RtlInitUnicodeString(s, w);
    return STATUS_SUCCESS;
}

VOID NTAPI RtlCopyString(PSTRING d, const PSTRING s)
{
    if (!s) { d->Length = 0; return; }
    USHORT n = s->Length < d->MaximumLength ? s->Length : d->MaximumLength;
    memmove(d->Buffer, s->Buffer, n);
    d->Length = n;
    if (n < d->MaximumLength) d->Buffer[n] = 0;
}

VOID NTAPI RtlCopyUnicodeString(PUNICODE_STRING d, PCUNICODE_STRING s)
{
    if (!s) { d->Length = 0; return; }
    USHORT n = s->Length < d->MaximumLength ? s->Length : d->MaximumLength;
    memmove(d->Buffer, s->Buffer, n);
    d->Length = n;
    if (n + 2 <= d->MaximumLength) d->Buffer[n / 2] = 0;
}

NTSTATUS NTAPI RtlAppendUnicodeStringToString(PUNICODE_STRING d, PCUNICODE_STRING s)
{
    if (!s->Length) return STATUS_SUCCESS;
    if (d->Length + s->Length > d->MaximumLength) return STATUS_BUFFER_TOO_SMALL;
    memmove((char *)d->Buffer + d->Length, s->Buffer, s->Length);
    d->Length += s->Length;
    if (d->Length + 2 <= d->MaximumLength) d->Buffer[d->Length / 2] = 0;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI RtlAppendUnicodeToString(PUNICODE_STRING d, PCWSTR w)
{
    UNICODE_STRING s;
    RtlInitUnicodeString(&s, w);
    return RtlAppendUnicodeStringToString(d, &s);
}

NTSTATUS NTAPI RtlAppendStringToString(PSTRING d, const STRING *s)
{
    if (d->Length + s->Length > d->MaximumLength) return STATUS_BUFFER_TOO_SMALL;
    memmove(d->Buffer + d->Length, s->Buffer, s->Length);
    d->Length += s->Length;
    return STATUS_SUCCESS;
}

LONG NTAPI RtlCompareUnicodeString(PCUNICODE_STRING a, PCUNICODE_STRING b, BOOLEAN ci)
{
    USHORT n = a->Length < b->Length ? a->Length : b->Length;
    for (USHORT i = 0; i < n / 2; i++) {
        WCHAR x = a->Buffer[i], y = b->Buffer[i];
        if (ci) { x = towupper(x); y = towupper(y); }
        if (x != y) return (LONG)x - (LONG)y;
    }
    return (LONG)a->Length - (LONG)b->Length;
}

BOOLEAN NTAPI RtlEqualUnicodeString(PCUNICODE_STRING a, PCUNICODE_STRING b, BOOLEAN ci)
{
    return a->Length == b->Length && !RtlCompareUnicodeString(a, b, ci);
}

BOOLEAN NTAPI RtlPrefixUnicodeString(PCUNICODE_STRING p, PCUNICODE_STRING s, BOOLEAN ci)
{
    if (p->Length > s->Length) return FALSE;
    UNICODE_STRING t = *s;
    t.Length = p->Length;
    return !RtlCompareUnicodeString(p, &t, ci);
}

LONG NTAPI RtlCompareString(const PSTRING a, const PSTRING b, BOOLEAN ci)
{
    USHORT n = a->Length < b->Length ? a->Length : b->Length;
    for (USHORT i = 0; i < n; i++) {
        int x = (UCHAR)a->Buffer[i], y = (UCHAR)b->Buffer[i];
        if (ci) { x = uc(x); y = uc(y); }
        if (x != y) return x - y;
    }
    return (LONG)a->Length - (LONG)b->Length;
}

BOOLEAN NTAPI RtlEqualString(const PSTRING a, const PSTRING b, BOOLEAN ci)
{
    return a->Length == b->Length && !RtlCompareString(a, b, ci);
}

WCHAR NTAPI RtlUpcaseUnicodeChar(WCHAR c) { return towupper(c); }
WCHAR NTAPI RtlDowncaseUnicodeChar(WCHAR c) { return towlower(c); }
CHAR NTAPI RtlUpperChar(CHAR c) { return (CHAR)uc((UCHAR)c); }

VOID NTAPI RtlUpperString(PSTRING d, const PSTRING s)
{
    USHORT n = s->Length < d->MaximumLength ? s->Length : d->MaximumLength;
    for (USHORT i = 0; i < n; i++) d->Buffer[i] = RtlUpperChar(s->Buffer[i]);
    d->Length = n;
}

NTSTATUS ntk_us_make(UNICODE_STRING *u, const WCHAR *w1, const char *a, const WCHAR *w2, ULONG len2)
{
    ULONG n1 = w1 ? wcslen(w1) : 0, na = a ? strlen(a) : 0, len = (n1 + na) * sizeof(WCHAR) + len2;
    u->Length = u->MaximumLength = 0;
    u->Buffer = pool_alloc(len + 4);
    if (!u->Buffer) return STATUS_INSUFFICIENT_RESOURCES;
    memcpy(u->Buffer, w1, n1 * sizeof(WCHAR));
    for (ULONG i = 0; i < na; i++) u->Buffer[n1 + i] = (UCHAR)a[i];
    memcpy(u->Buffer + n1 + na, w2, len2);
    u->Buffer[(len + 1) / 2] = 0;
    u->Length = (USHORT)len;
    u->MaximumLength = (USHORT)(len + sizeof(WCHAR));
    return STATUS_SUCCESS;
}

static NTSTATUS alloc_us(PUNICODE_STRING d, ULONG bytes)
{
    if (bytes > 0xFFFE) return STATUS_INVALID_PARAMETER_2;
    d->Buffer = ExAllocatePoolWithTag(PagedPool, bytes, 'rtsU');
    if (!d->Buffer) return STATUS_NO_MEMORY;
    d->MaximumLength = (USHORT)bytes;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI RtlUpcaseUnicodeString(PUNICODE_STRING d, PCUNICODE_STRING s, BOOLEAN alloc)
{
    if (alloc) {
        NTSTATUS st = alloc_us(d, s->Length + 2u);
        if (st) return st;
    } else if (s->Length > d->MaximumLength) {
        return STATUS_BUFFER_OVERFLOW;
    }
    for (USHORT i = 0; i < s->Length / 2; i++) d->Buffer[i] = towupper(s->Buffer[i]);
    d->Length = s->Length;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI RtlDowncaseUnicodeString(PUNICODE_STRING d, PCUNICODE_STRING s, BOOLEAN alloc)
{
    NTSTATUS st = RtlUpcaseUnicodeString(d, s, alloc);
    if (!st)
        for (USHORT i = 0; i < s->Length / 2; i++) d->Buffer[i] = towlower(s->Buffer[i]);
    return st;
}

NTSTATUS NTAPI RtlAnsiStringToUnicodeString(PUNICODE_STRING d, PCANSI_STRING s, BOOLEAN alloc)
{
    ULONG bytes = s->Length * 2u + 2;
    if (alloc) {
        NTSTATUS st = alloc_us(d, bytes);
        if (st) return st;
    } else if (bytes - 2 > d->MaximumLength) {
        return STATUS_BUFFER_OVERFLOW;
    }
    for (USHORT i = 0; i < s->Length; i++) d->Buffer[i] = (UCHAR)s->Buffer[i];
    d->Length = s->Length * 2;
    if (d->Length + 2 <= d->MaximumLength) d->Buffer[s->Length] = 0;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI RtlUnicodeStringToAnsiString(PANSI_STRING d, PCUNICODE_STRING s, BOOLEAN alloc)
{
    ULONG n = s->Length / 2;
    NTSTATUS st = STATUS_SUCCESS;
    if (alloc) {
        d->Buffer = ExAllocatePoolWithTag(PagedPool, n + 1, 'rtsA');
        if (!d->Buffer) return STATUS_NO_MEMORY;
        d->MaximumLength = (USHORT)(n + 1);
    } else if (n + 1 > d->MaximumLength) {
        if (!d->MaximumLength) return STATUS_BUFFER_OVERFLOW;
        n = d->MaximumLength - 1u;
        st = STATUS_BUFFER_OVERFLOW;
    }
    for (ULONG i = 0; i < n; i++) d->Buffer[i] = s->Buffer[i] < 256 ? (CHAR)s->Buffer[i] : '?';
    d->Buffer[n] = 0;
    d->Length = (USHORT)n;
    return st;
}

NTSTATUS NTAPI RtlOemStringToUnicodeString(PUNICODE_STRING d, PCOEM_STRING s, BOOLEAN alloc) { return RtlAnsiStringToUnicodeString(d, (PANSI_STRING)s, alloc); }
NTSTATUS NTAPI RtlUnicodeStringToOemString(POEM_STRING d, PCUNICODE_STRING s, BOOLEAN alloc) { return RtlUnicodeStringToAnsiString(d, s, alloc); }

NTSTATUS NTAPI RtlUpcaseUnicodeStringToAnsiString(PANSI_STRING d, PCUNICODE_STRING s, BOOLEAN alloc)
{
    NTSTATUS st = RtlUnicodeStringToAnsiString(d, s, alloc);
    if (NT_SUCCESS(st))
        for (USHORT i = 0; i < d->Length; i++) d->Buffer[i] = RtlUpperChar(d->Buffer[i]);
    return st;
}

void ntk_us_free(UNICODE_STRING *s)
{
    pool_free(s->Buffer);
    s->Buffer = NULL;
    s->Length = s->MaximumLength = 0;
}

VOID NTAPI RtlFreeUnicodeString(PUNICODE_STRING s) { ntk_us_free(s); }
VOID NTAPI RtlFreeAnsiString(PANSI_STRING s) { ntk_us_free((UNICODE_STRING *)s); }  /* the same three fields */
VOID NTAPI RtlFreeOemString(POEM_STRING s) { RtlFreeAnsiString(s); }

ULONG NTAPI RtlxAnsiStringToUnicodeSize(PCANSI_STRING s) { return s->Length * 2u + 2; }
ULONG NTAPI RtlxUnicodeStringToAnsiSize(PCUNICODE_STRING s) { return s->Length / 2u + 1; }
ULONG NTAPI RtlxOemStringToUnicodeSize(PCOEM_STRING s) { return s->Length * 2u + 2; }
ULONG NTAPI RtlxUnicodeStringToOemSize(PCUNICODE_STRING s) { return s->Length / 2u + 1; }
ULONG NTAPI RtlAnsiStringToUnicodeSizeW98(PCANSI_STRING s) { return RtlxAnsiStringToUnicodeSize(s); }
ULONG NTAPI RtlUnicodeStringToAnsiSizeW98(PCUNICODE_STRING s) { return RtlxUnicodeStringToAnsiSize(s); }

NTSTATUS NTAPI RtlMultiByteToUnicodeN(PWCH d, ULONG max, PULONG ret, const CHAR *s, ULONG n)
{
    ULONG k = n < max / 2 ? n : max / 2;
    for (ULONG i = 0; i < k; i++) d[i] = (UCHAR)s[i];
    if (ret) *ret = k * 2;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI RtlMultiByteToUnicodeSize(PULONG ret, const CHAR *s, ULONG n) { (void)s; *ret = n * 2; return STATUS_SUCCESS; }
NTSTATUS NTAPI RtlUnicodeToMultiByteSize(PULONG ret, PCWCH s, ULONG n) { (void)s; *ret = n / 2; return STATUS_SUCCESS; }

NTSTATUS NTAPI RtlUnicodeToMultiByteN(PCHAR d, ULONG max, PULONG ret, PCWCH s, ULONG n)
{
    ULONG k = n / 2 < max ? n / 2 : max;
    for (ULONG i = 0; i < k; i++) d[i] = s[i] < 256 ? (CHAR)s[i] : '?';
    if (ret) *ret = k;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI RtlUpcaseUnicodeToMultiByteN(PCHAR d, ULONG max, PULONG ret, PCWCH s, ULONG n)
{
    NTSTATUS st = RtlUnicodeToMultiByteN(d, max, ret, s, n);
    for (ULONG i = 0; i < (ret ? *ret : 0); i++) d[i] = RtlUpperChar(d[i]);
    return st;
}

NTSTATUS NTAPI RtlUnicodeToOemN(PCHAR d, ULONG max, PULONG ret, PCWCH s, ULONG n) { return RtlUnicodeToMultiByteN(d, max, ret, s, n); }
NTSTATUS NTAPI RtlOemToUnicodeN(PWCH d, ULONG max, PULONG ret, PCCH s, ULONG n) { return RtlMultiByteToUnicodeN(d, max, ret, s, n); }

BOOLEAN NTAPI RtlCreateUnicodeString(PUNICODE_STRING d, PCWSTR s)
{
    SIZE_T n = (wcslen(s) + 1) * 2;
    if (n > 0xFFFE || alloc_us(d, (ULONG)n)) return FALSE;
    memcpy(d->Buffer, s, n);
    d->Length = (USHORT)(n - 2);
    return TRUE;
}

NTSTATUS NTAPI RtlDuplicateUnicodeString(ULONG flags, PCUNICODE_STRING s, PUNICODE_STRING d)
{
    if (!s || !s->Length) {
        d->Buffer = NULL;
        d->Length = d->MaximumLength = 0;
        if (!(flags & 2))   /* RTL_DUPLICATE_UNICODE_STRING_ALLOCATE_NULL_STRING */
            return STATUS_SUCCESS;
    }
    ULONG n = (s ? s->Length : 0) + ((flags & 1) ? 2u : 0u);
    NTSTATUS st = alloc_us(d, n ? n : 2);
    if (st) return st;
    if (s && s->Length) memcpy(d->Buffer, s->Buffer, s->Length);
    d->Length = s ? s->Length : 0;
    if (flags & 1) d->Buffer[d->Length / 2] = 0;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI RtlCharToInteger(PCSZ s, ULONG base, PULONG v)
{
    if (base && base != 2 && base != 8 && base != 10 && base != 16) return STATUS_INVALID_PARAMETER;
    const char *p = s;
    while (*p == ' ' || *p == '\t') p++;
    if (base == 0 && p[0] == '0' && (p[1] == 'b' || p[1] == 'o')) {
        base = p[1] == 'b' ? 2 : 8;
        p += 2;
    }
    if (base == 0)
        base = p[0] == '0' && (p[1] | 32) == 'x' ? 16 : 10;
    *v = strtoul(p, NULL, (int)base);
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI RtlUnicodeStringToInteger(PCUNICODE_STRING s, ULONG base, PULONG v)
{
    char a[40];
    ULONG n;
    RtlUnicodeToMultiByteN(a, sizeof a - 1, &n, s->Buffer, s->Length);
    a[n] = 0;
    return RtlCharToInteger(a, base, v);
}

NTSTATUS NTAPI RtlIntegerToChar(ULONG v, ULONG base, LONG len, PCHAR out)
{
    char a[40];
    if (!base) base = 10;
    if (base != 2 && base != 8 && base != 10 && base != 16) return STATUS_INVALID_PARAMETER;
    _ultoa(v, a, (int)base);
    _strupr(a);
    LONG n = (LONG)strlen(a);
    if (len && n > len) return STATUS_BUFFER_OVERFLOW;
    memcpy(out, a, (size_t)n + (len == 0 || n < len ? 1 : 0));
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI RtlIntegerToUnicodeString(ULONG v, ULONG base, PUNICODE_STRING s)
{
    char a[40];
    NTSTATUS st = RtlIntegerToChar(v, base, sizeof a, a);
    if (st) return st;
    ULONG n = strlen(a);
    if (n * 2 >= s->MaximumLength) return STATUS_BUFFER_OVERFLOW;
    for (ULONG i = 0; i <= n; i++) s->Buffer[i] = (UCHAR)a[i];
    s->Length = (USHORT)(n * 2);
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI RtlInt64ToUnicodeString(ULONGLONG v, ULONG base, PUNICODE_STRING s)
{
    WCHAR t[66];
    int i = 65;
    if (!base) base = 10;
    t[i] = 0;
    do {
        ULONG d = (ULONG)(v % base);
        t[--i] = (WCHAR)(d < 10 ? '0' + d : 'A' + d - 10);
        v /= base;
    } while (v);
    UNICODE_STRING u;
    RtlInitUnicodeString(&u, t + i);
    if (u.Length >= s->MaximumLength) return STATUS_BUFFER_OVERFLOW;
    RtlCopyUnicodeString(s, &u);
    return STATUS_SUCCESS;
}

/* ------------------------------------------------------------ GUIDs */

void ntk_guid_text(char d[39], const GUID *g)
{
    const UCHAR *b = g->Data4;
    ntk_fmt(d, 39, "{%08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}", g->Data1, g->Data2, g->Data3, b[0], b[1],
            b[2], b[3], b[4], b[5], b[6], b[7]);
}

NTSTATUS NTAPI RtlStringFromGUID(REFGUID g, PUNICODE_STRING s)
{
    char a[39];
    ntk_guid_text(a, g);
    return ntk_us_make(s, NULL, a, NULL, 0) ? STATUS_NO_MEMORY : STATUS_SUCCESS;
}

NTSTATUS NTAPI RtlGUIDFromString(PUNICODE_STRING s, GUID *g)
{
    static const signed char pos[16] = { 1, 3, 5, 7, 10, 12, 15, 17, 20, 22, 25, 27, 29, 31, 33, 35 };
    if (s->Length != 38 * 2 || s->Buffer[0] != '{' || s->Buffer[37] != '}') return STATUS_INVALID_PARAMETER;
    UCHAR b[16];
    for (int i = 0; i < 16; i++) {
        UCHAR v = 0;
        for (int k = 0; k < 2; k++) {
            WCHAR c = s->Buffer[pos[i] + k];
            if (c >= '0' && c <= '9') v = (UCHAR)(v * 16 + c - '0');
            else if ((c | 32) >= 'a' && (c | 32) <= 'f') v = (UCHAR)(v * 16 + (c | 32) - 'a' + 10);
            else return STATUS_INVALID_PARAMETER;
        }
        b[i] = v;
    }
    g->Data1 = (ULONG)b[0] << 24 | (ULONG)b[1] << 16 | (ULONG)b[2] << 8 | b[3];
    g->Data2 = (USHORT)(b[4] << 8 | b[5]);
    g->Data3 = (USHORT)(b[6] << 8 | b[7]);
    memcpy(g->Data4, b + 8, 8);
    return STATUS_SUCCESS;
}

/* ---------------------------------------------- large integers */

LARGE_INTEGER NTAPI RtlConvertLongToLargeIntegerW98(LONG v) { LARGE_INTEGER r; r.QuadPart = v; return r; }
LARGE_INTEGER NTAPI RtlConvertUlongToLargeIntegerW98(ULONG v) { LARGE_INTEGER r; r.QuadPart = v; return r; }
LARGE_INTEGER NTAPI RtlEnlargedIntegerMultiplyW98(LONG a, LONG b) { LARGE_INTEGER r; r.QuadPart = (LONGLONG)a * b; return r; }
LARGE_INTEGER NTAPI RtlEnlargedUnsignedMultiplyW98(ULONG a, ULONG b) { LARGE_INTEGER r; r.QuadPart = (ULONGLONG)a * b; return r; }
ULONG NTAPI RtlEnlargedUnsignedDivideW98(ULARGE_INTEGER a, ULONG b, PULONG rem)
{
    if (rem) *rem = (ULONG)(a.QuadPart % b);
    return (ULONG)(a.QuadPart / b);
}
LARGE_INTEGER NTAPI RtlExtendedIntegerMultiplyW98(LARGE_INTEGER a, LONG b) { LARGE_INTEGER r; r.QuadPart = a.QuadPart * b; return r; }
LARGE_INTEGER NTAPI RtlExtendedLargeIntegerDivideW98(LARGE_INTEGER a, ULONG b, PULONG rem)
{
    LARGE_INTEGER r;
    r.QuadPart = (LONGLONG)((ULONGLONG)a.QuadPart / b);
    if (rem) *rem = (ULONG)((ULONGLONG)a.QuadPart % b);
    return r;
}
LARGE_INTEGER NTAPI RtlLargeIntegerDivide(LARGE_INTEGER a, LARGE_INTEGER b, PLARGE_INTEGER rem)
{
    LARGE_INTEGER r;
    r.QuadPart = a.QuadPart / b.QuadPart;
    if (rem) rem->QuadPart = a.QuadPart % b.QuadPart;
    return r;
}
LARGE_INTEGER NTAPI RtlExtendedMagicDivideW98(LARGE_INTEGER a, LARGE_INTEGER magic, CCHAR shift)
{
    /* the high 64 bits of |a| * magic, shifted */
    int neg = a.QuadPart < 0;
    ULONGLONG x = neg ? (ULONGLONG)-a.QuadPart : (ULONGLONG)a.QuadPart, m = (ULONGLONG)magic.QuadPart;
    ULONGLONG xl = (ULONG)x, xh = x >> 32, ml = (ULONG)m, mh = m >> 32;
    ULONGLONG ll = xl * ml, lh = xl * mh, hl = xh * ml, hh = xh * mh;
    ULONGLONG mid = (ll >> 32) + (ULONG)lh + (ULONG)hl;
    ULONGLONG hi = hh + (lh >> 32) + (hl >> 32) + (mid >> 32);
    LARGE_INTEGER r;
    r.QuadPart = (LONGLONG)(hi >> shift);
    if (neg) r.QuadPart = -r.QuadPart;
    return r;
}

/* ------------------------------------------------------------ time */

static const UCHAR mdays[2][12] = {
    { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 },
    { 31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 },
};

static int leap(ULONG y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }

/* days since 1 January 1601 */
static ULONG days_of(ULONG y, ULONG m, ULONG d)
{
    ULONG yy = y - 1601;
    ULONG days = yy * 365 + yy / 4 - yy / 100 + yy / 400;
    for (ULONG i = 1; i < m; i++)
        days += mdays[leap(y)][i - 1];
    return days + d - 1;
}

VOID NTAPI RtlTimeToTimeFields(PLARGE_INTEGER t, PTIME_FIELDS f)
{
    ULONGLONG v = (ULONGLONG)t->QuadPart;
    f->Milliseconds = (CSHORT)((v / 10000) % 1000);
    ULONGLONG secs = v / 10000000;
    ULONG days = (ULONG)(secs / 86400), s = (ULONG)(secs % 86400);
    f->Hour = (CSHORT)(s / 3600);
    f->Minute = (CSHORT)(s / 60 % 60);
    f->Second = (CSHORT)(s % 60);
    f->Weekday = (CSHORT)((days + 1) % 7);     /* 1 January 1601 was a Monday */
    ULONG y = 1601;
    for (;;) {
        ULONG n = leap(y) ? 366 : 365;
        if (days < n) break;
        days -= n;
        y++;
    }
    ULONG m = 0;
    while (days >= mdays[leap(y)][m]) days -= mdays[leap(y)][m++];
    f->Year = (CSHORT)y;
    f->Month = (CSHORT)(m + 1);
    f->Day = (CSHORT)(days + 1);
}

BOOLEAN NTAPI RtlTimeFieldsToTime(PTIME_FIELDS f, PLARGE_INTEGER t)
{
    if (f->Year < 1601 || f->Month < 1 || f->Month > 12 || f->Day < 1 ||
        f->Day > mdays[leap((ULONG)f->Year)][f->Month - 1] || f->Hour > 23 || f->Minute > 59 || f->Second > 59 ||
        f->Milliseconds > 999)
        return FALSE;
    ULONGLONG s = (ULONGLONG)days_of((ULONG)f->Year, (ULONG)f->Month, (ULONG)f->Day) * 86400 +
                  (ULONG)f->Hour * 3600 + (ULONG)f->Minute * 60 + (ULONG)f->Second;
    t->QuadPart = (LONGLONG)(s * 10000000 + (ULONG)f->Milliseconds * 10000);
    return TRUE;
}

#define SECS_1601_1970 11644473600ULL
#define SECS_1601_1980 11960006400ULL

static BOOLEAN secs_since(PLARGE_INTEGER t, ULONGLONG base, PULONG s)
{
    ULONGLONG v = (ULONGLONG)t->QuadPart / 10000000;
    if (v < base || v - base > 0xFFFFFFFFu) return FALSE;
    *s = (ULONG)(v - base);
    return TRUE;
}

BOOLEAN NTAPI RtlTimeToSecondsSince1970(PLARGE_INTEGER t, PULONG s) { return secs_since(t, SECS_1601_1970, s); }
BOOLEAN NTAPI RtlTimeToSecondsSince1980(PLARGE_INTEGER t, PULONG s) { return secs_since(t, SECS_1601_1980, s); }
VOID NTAPI RtlSecondsSince1970ToTime(ULONG s, PLARGE_INTEGER t) { t->QuadPart = (LONGLONG)((s + SECS_1601_1970) * 10000000); }
VOID NTAPI RtlSecondsSince1980ToTime(ULONG s, PLARGE_INTEGER t) { t->QuadPart = (LONGLONG)((s + SECS_1601_1980) * 10000000); }

/* --------------------------------------------------------- bitmaps */

VOID NTAPI RtlInitializeBitMap(PRTL_BITMAP b, PULONG buf, ULONG n) { b->Buffer = buf; b->SizeOfBitMap = n; }

static int bit(PRTL_BITMAP b, ULONG i) { return (b->Buffer[i / 32] >> (i % 32)) & 1; }
static void setbit(PRTL_BITMAP b, ULONG i, int v)
{
    if (v) b->Buffer[i / 32] |= 1u << (i % 32);
    else b->Buffer[i / 32] &= ~(1u << (i % 32));
}

VOID NTAPI RtlClearAllBits(PRTL_BITMAP b) { memset(b->Buffer, 0, (b->SizeOfBitMap + 31) / 32 * 4); }
VOID NTAPI RtlSetAllBits(PRTL_BITMAP b) { memset(b->Buffer, 0xFF, (b->SizeOfBitMap + 31) / 32 * 4); }
VOID NTAPI RtlClearBits(PRTL_BITMAP b, ULONG s, ULONG n) { for (ULONG i = 0; i < n; i++) setbit(b, s + i, 0); }
VOID NTAPI RtlSetBits(PRTL_BITMAP b, ULONG s, ULONG n) { for (ULONG i = 0; i < n; i++) setbit(b, s + i, 1); }
VOID NTAPI RtlClearBit(PRTL_BITMAP b, ULONG i) { setbit(b, i, 0); }
VOID NTAPI RtlSetBit(PRTL_BITMAP b, ULONG i) { setbit(b, i, 1); }
BOOLEAN NTAPI RtlTestBit(PRTL_BITMAP b, ULONG i) { return (BOOLEAN)bit(b, i); }
BOOLEAN NTAPI RtlCheckBitW98(PRTL_BITMAP b, ULONG i) { return (BOOLEAN)bit(b, i); }

static BOOLEAN all(PRTL_BITMAP b, ULONG s, ULONG n, int v)
{
    if (s + n > b->SizeOfBitMap || s + n < s) return FALSE;
    for (ULONG i = 0; i < n; i++)
        if (bit(b, s + i) != v) return FALSE;
    return TRUE;
}

BOOLEAN NTAPI RtlAreBitsClear(PRTL_BITMAP b, ULONG s, ULONG n) { return all(b, s, n, 0); }
BOOLEAN NTAPI RtlAreBitsSet(PRTL_BITMAP b, ULONG s, ULONG n) { return all(b, s, n, 1); }

static ULONG find(PRTL_BITMAP b, ULONG n, ULONG hint, int v)
{
    ULONG size = b->SizeOfBitMap;
    if (!n || n > size) return n ? 0xFFFFFFFFu : (hint < size ? hint : 0);
    if (hint >= size) hint = 0;
    for (ULONG k = 0; k < size; k++) {
        ULONG s = (hint + k) % size;
        if (s + n <= size && all(b, s, n, v)) return s;
    }
    return 0xFFFFFFFFu;
}

ULONG NTAPI RtlFindClearBits(PRTL_BITMAP b, ULONG n, ULONG hint) { return find(b, n, hint, 0); }
ULONG NTAPI RtlFindSetBits(PRTL_BITMAP b, ULONG n, ULONG hint) { return find(b, n, hint, 1); }

ULONG NTAPI RtlFindClearBitsAndSet(PRTL_BITMAP b, ULONG n, ULONG hint)
{
    ULONG s = find(b, n, hint, 0);
    if (s != 0xFFFFFFFFu) RtlSetBits(b, s, n);
    return s;
}

ULONG NTAPI RtlFindSetBitsAndClear(PRTL_BITMAP b, ULONG n, ULONG hint)
{
    ULONG s = find(b, n, hint, 1);
    if (s != 0xFFFFFFFFu) RtlClearBits(b, s, n);
    return s;
}

ULONG NTAPI RtlNumberOfSetBits(PRTL_BITMAP b)
{
    ULONG c = 0;
    for (ULONG i = 0; i < b->SizeOfBitMap; i++) c += (ULONG)bit(b, i);
    return c;
}

ULONG NTAPI RtlNumberOfClearBits(PRTL_BITMAP b) { return b->SizeOfBitMap - RtlNumberOfSetBits(b); }

ULONG NTAPI RtlFindFirstRunClear(PRTL_BITMAP b, PULONG start)
{
    for (ULONG i = 0; i < b->SizeOfBitMap; i++)
        if (!bit(b, i)) {
            ULONG n = 0;
            while (i + n < b->SizeOfBitMap && !bit(b, i + n)) n++;
            *start = i;
            return n;
        }
    return 0;
}

CCHAR NTAPI RtlFindMostSignificantBit(ULONGLONG v) { return v ? (CCHAR)(63 - __builtin_clzll(v)) : -1; }
CCHAR NTAPI RtlFindLeastSignificantBit(ULONGLONG v) { return v ? (CCHAR)__builtin_ctzll(v) : -1; }

/* ---------------------------------------------------- the rest */

VOID NTAPI RtlAssert(PVOID what, PVOID file, ULONG line, PSTR msg)
{
    ntk_log("ntoskrnl: assertion failed: %s (%s:%u) %s\n", (char *)what, (char *)file, line, msg ? msg : "");
}

NTSTATUS NTAPI RtlGetVersion(PRTL_OSVERSIONINFOW v)
{
    v->dwMajorVersion = 4;
    v->dwMinorVersion = 10;
    v->dwBuildNumber = 2222;
    v->dwPlatformId = 1;            /* VER_PLATFORM_WIN32_WINDOWS */
    memset(v->szCSDVersion, 0, sizeof v->szCSDVersion);
    v->szCSDVersion[0] = 'A';
    return STATUS_SUCCESS;
}

ULONG NTAPI RtlRandom(PULONG seed)
{
    *seed = *seed * 0x7FFFFFED + 0x7FFFFFC3;
    return *seed % 0x7FFFFFFF;
}

ULONG NTAPI RtlRandomEx(PULONG seed) { return RtlRandom(seed); }

VOID NTAPI RtlGetCallersAddress(PVOID *a, PVOID *b) { *a = *b = NULL; }

ULONG NTAPI RtlWalkFrameChain(PVOID *c, ULONG n, ULONG f) { (void)c; (void)n; (void)f; return 0; }

NTSTATUS NTAPI ExUuidCreate(UUID *u)
{
    static ULONG seed = 0x9E3779B9;
    seed ^= (ULONG)kapi->counts();
    for (int i = 0; i < 4; i++)
        ((ULONG *)u)[i] = RtlRandom(&seed) ^ (ULONG)kapi->counts() << 7;
    u->Data3 = (USHORT)((u->Data3 & 0x0FFF) | 0x4000);
    u->Data4[0] = (UCHAR)((u->Data4[0] & 0x3F) | 0x80);
    return STATUS_SUCCESS;
}

ULONG NTAPI ExSetTimerResolution(ULONG want, BOOLEAN set)
{
    (void)set;
    return want < 10000 ? 10000 : want;     /* 1 ms is what the timer gives */
}

BOOLEAN NTAPI ExIsProcessorFeaturePresent(ULONG f)
{
    ULONG a, b, c, d;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1));
    switch (f) {
    case 3: return (d >> 23) & 1;           /* PF_MMX_INSTRUCTIONS_AVAILABLE */
    case 6: return (d >> 25) & 1;           /* PF_XMMI_INSTRUCTIONS_AVAILABLE */
    case 10: return (d >> 26) & 1;          /* PF_XMMI64 */
    case 8: return (d >> 4) & 1;            /* PF_RDTSC_INSTRUCTION_AVAILABLE */
    case 2: return (d >> 8) & 1;            /* PF_COMPARE_EXCHANGE_DOUBLE */
    default: return FALSE;
    }
}

/* ------------------------------------------------ interlocked */

/* the stdcall forms, which x86 headers map to the fastcall ones */
#undef ExInterlockedAddUlong
#undef ExInterlockedInsertHeadList
#undef ExInterlockedInsertTailList
#undef ExInterlockedRemoveHeadList
#undef ExInterlockedPopEntryList
#undef ExInterlockedPushEntryList
#undef ExInterlockedAddLargeStatistic
PLIST_ENTRY NTAPI ExInterlockedInsertHeadList(PLIST_ENTRY h, PLIST_ENTRY e, PKSPIN_LOCK l);
PLIST_ENTRY NTAPI ExInterlockedInsertTailList(PLIST_ENTRY h, PLIST_ENTRY e, PKSPIN_LOCK l);
PLIST_ENTRY NTAPI ExInterlockedRemoveHeadList(PLIST_ENTRY h, PKSPIN_LOCK l);
PSINGLE_LIST_ENTRY NTAPI ExInterlockedPopEntryList(PSINGLE_LIST_ENTRY h, PKSPIN_LOCK l);
PSINGLE_LIST_ENTRY NTAPI ExInterlockedPushEntryList(PSINGLE_LIST_ENTRY h, PSINGLE_LIST_ENTRY e, PKSPIN_LOCK l);
ULONG NTAPI ExInterlockedAddUlong(PULONG p, ULONG v, PKSPIN_LOCK l);

/* One processor, and interlocked calls do not wait: turning interrupts
 * off is enough. Our code runs with them off except while it idles, so
 * these only keep the flags as they were. */
#define ATOMIC(body)                                                          \
    do {                                                                      \
        ULONG fl_;                                                            \
        __asm__ volatile("pushfl\n\tpopl %0\n\tcli" : "=r"(fl_) :: "memory"); \
        body;                                                                 \
        __asm__ volatile("pushl %0\n\tpopfl" :: "r"(fl_) : "memory", "cc");   \
    } while (0)

LONG FASTCALL InterlockedIncrementW98(LONG volatile *p) { LONG r; ATOMIC(r = ++*p); return r; }
LONG FASTCALL InterlockedDecrementW98(LONG volatile *p) { LONG r; ATOMIC(r = --*p); return r; }
LONG FASTCALL InterlockedExchangeW98(LONG volatile *p, LONG v) { LONG r; ATOMIC(r = *p; *p = v); return r; }
LONG FASTCALL InterlockedExchangeAddW98(LONG volatile *p, LONG v) { LONG r; ATOMIC(r = *p; *p += v); return r; }
LONG FASTCALL InterlockedCompareExchangeW98(LONG volatile *p, LONG x, LONG c)
{
    LONG r;
    ATOMIC(r = *p; if (r == c) *p = x);
    return r;
}

LONGLONG FASTCALL ExfInterlockedCompareExchange64(LONGLONG volatile *p, PLONGLONG x, PLONGLONG c)
{
    LONGLONG r;
    ATOMIC(r = *p; if (r == *c) *p = *x);
    return r;
}

LONGLONG FASTCALL ExInterlockedCompareExchange64W98(LONGLONG volatile *p, PLONGLONG x, PLONGLONG c, PKSPIN_LOCK l)
{
    (void)l;
    return ExfInterlockedCompareExchange64(p, x, c);
}

LARGE_INTEGER NTAPI ExInterlockedAddLargeInteger(PLARGE_INTEGER p, LARGE_INTEGER v, PKSPIN_LOCK l)
{
    (void)l;
    LARGE_INTEGER r;
    ATOMIC(r = *p; p->QuadPart += v.QuadPart);
    return r;
}

VOID FASTCALL ExInterlockedAddLargeStatistic(PLARGE_INTEGER p, ULONG v);
VOID FASTCALL ExInterlockedAddLargeStatistic(PLARGE_INTEGER p, ULONG v) { ATOMIC(p->QuadPart += v); }

ULONG NTAPI ExInterlockedAddUlong(PULONG p, ULONG v, PKSPIN_LOCK l) { (void)l; ULONG r; ATOMIC(r = *p; *p += v); return r; }
ULONG FASTCALL ExfInterlockedAddUlong(PULONG p, ULONG v, PKSPIN_LOCK l) { return ExInterlockedAddUlong(p, v, l); }

PLIST_ENTRY NTAPI ExInterlockedInsertHeadList(PLIST_ENTRY h, PLIST_ENTRY e, PKSPIN_LOCK l)
{
    (void)l;
    PLIST_ENTRY r;
    ATOMIC(r = IsListEmpty(h) ? NULL : h->Flink; InsertHeadList(h, e));
    return r;
}

PLIST_ENTRY NTAPI ExInterlockedInsertTailList(PLIST_ENTRY h, PLIST_ENTRY e, PKSPIN_LOCK l)
{
    (void)l;
    PLIST_ENTRY r;
    ATOMIC(r = IsListEmpty(h) ? NULL : h->Blink; InsertTailList(h, e));
    return r;
}

PLIST_ENTRY NTAPI ExInterlockedRemoveHeadList(PLIST_ENTRY h, PKSPIN_LOCK l)
{
    (void)l;
    PLIST_ENTRY r;
    ATOMIC(r = IsListEmpty(h) ? NULL : RemoveHeadList(h));
    return r;
}

PSINGLE_LIST_ENTRY NTAPI ExInterlockedPopEntryList(PSINGLE_LIST_ENTRY h, PKSPIN_LOCK l)
{
    (void)l;
    PSINGLE_LIST_ENTRY r;
    ATOMIC(r = h->Next; if (r) h->Next = r->Next);
    return r;
}

PSINGLE_LIST_ENTRY NTAPI ExInterlockedPushEntryList(PSINGLE_LIST_ENTRY h, PSINGLE_LIST_ENTRY e, PKSPIN_LOCK l)
{
    (void)l;
    PSINGLE_LIST_ENTRY r;
    ATOMIC(r = h->Next; e->Next = r; h->Next = e);
    return r;
}

PLIST_ENTRY FASTCALL ExfInterlockedInsertHeadList(PLIST_ENTRY h, PLIST_ENTRY e, PKSPIN_LOCK l) { return ExInterlockedInsertHeadList(h, e, l); }
PLIST_ENTRY FASTCALL ExfInterlockedInsertTailList(PLIST_ENTRY h, PLIST_ENTRY e, PKSPIN_LOCK l) { return ExInterlockedInsertTailList(h, e, l); }
PLIST_ENTRY FASTCALL ExfInterlockedRemoveHeadList(PLIST_ENTRY h, PKSPIN_LOCK l) { return ExInterlockedRemoveHeadList(h, l); }
PSINGLE_LIST_ENTRY FASTCALL ExfInterlockedPopEntryList(PSINGLE_LIST_ENTRY h, PKSPIN_LOCK l) { return ExInterlockedPopEntryList(h, l); }
PSINGLE_LIST_ENTRY FASTCALL ExfInterlockedPushEntryList(PSINGLE_LIST_ENTRY h, PSINGLE_LIST_ENTRY e, PKSPIN_LOCK l) { return ExInterlockedPushEntryList(h, e, l); }

/* SLIST_HEADER on x86: Next, then Depth and Sequence */
PSLIST_ENTRY FASTCALL InterlockedPopEntrySListW98(PSLIST_HEADER h)
{
    PSLIST_ENTRY r;
    ATOMIC(r = h->Next.Next; if (r) { h->Next.Next = r->Next; h->Depth--; h->Sequence++; });
    return r;
}

PSLIST_ENTRY FASTCALL InterlockedPushEntrySListW98(PSLIST_HEADER h, PSLIST_ENTRY e)
{
    PSLIST_ENTRY r;
    ATOMIC(r = h->Next.Next; e->Next = r; h->Next.Next = e; h->Depth++; h->Sequence++);
    return r;
}

PSLIST_ENTRY FASTCALL InterlockedFlushSListW98(PSLIST_HEADER h)
{
    PSLIST_ENTRY r;
    ATOMIC(r = h->Next.Next; h->Next.Next = NULL; h->Depth = 0; h->Sequence++);
    return r;
}

PSLIST_ENTRY FASTCALL ExInterlockedPopEntrySListW98(PSLIST_HEADER h, PKSPIN_LOCK l) { (void)l; return InterlockedPopEntrySListW98(h); }
PSLIST_ENTRY FASTCALL ExInterlockedPushEntrySListW98(PSLIST_HEADER h, PSLIST_ENTRY e, PKSPIN_LOCK l) { (void)l; return InterlockedPushEntrySListW98(h, e); }
PSLIST_ENTRY FASTCALL ExInterlockedFlushSListW98(PSLIST_HEADER h) { return InterlockedFlushSListW98(h); }
USHORT NTAPI ExQueryDepthSListW98(PSLIST_HEADER h) { return h->Depth; }

/* -------------------------------------------- fast mutexes */

VOID FASTCALL ExAcquireFastMutexUnsafe(PFAST_MUTEX m)
{
    while (!(m->Count & 1)) {
        m->Contention++;
        KeWaitForSingleObject(&m->Event, Executive, KernelMode, FALSE, NULL);
    }
    m->Count &= ~1;
    m->Owner = (PKTHREAD)ntk_cur;
}

VOID FASTCALL ExReleaseFastMutexUnsafe(PFAST_MUTEX m)
{
    m->Owner = NULL;
    m->Count |= 1;
    if (m->Contention)
        KeSetEvent(&m->Event, IO_NO_INCREMENT, FALSE);
}

VOID FASTCALL ExAcquireFastMutex(PFAST_MUTEX m)
{
    KIRQL o = KfRaiseIrql(APC_LEVEL);
    ExAcquireFastMutexUnsafe(m);
    m->OldIrql = o;
}

VOID FASTCALL ExReleaseFastMutex(PFAST_MUTEX m)
{
    KIRQL o = (KIRQL)m->OldIrql;
    ExReleaseFastMutexUnsafe(m);
    KfLowerIrql(o);
}

BOOLEAN FASTCALL ExTryToAcquireFastMutex(PFAST_MUTEX m)
{
    if (!(m->Count & 1))
        return FALSE;
    ExAcquireFastMutex(m);
    return TRUE;
}

VOID FASTCALL KeAcquireGuardedMutex(PKGUARDED_MUTEX m) { ExAcquireFastMutex((PFAST_MUTEX)m); }
VOID FASTCALL KeReleaseGuardedMutex(PKGUARDED_MUTEX m) { ExReleaseFastMutex((PFAST_MUTEX)m); }

/* ----------------------------------------- executive resources */

/* Owners: OwnerEntry holds the exclusive owner (or the last shared one);
 * ActiveCount counts acquisitions. A waiter sleeps a millisecond at a
 * time: resources are rare in the drivers we run. */
NTSTATUS NTAPI ExInitializeResourceLite(PERESOURCE r)
{
    memset(r, 0, sizeof *r);
    InitializeListHead(&r->SystemResourcesList);
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI ExDeleteResourceLite(PERESOURCE r) { (void)r; return STATUS_SUCCESS; }
NTSTATUS NTAPI ExReinitializeResourceLite(PERESOURCE r) { return ExInitializeResourceLite(r); }

#define RES_EXCLUSIVE 0x80

static void res_sleep(void)
{
    LARGE_INTEGER t;
    t.QuadPart = -10000;
    KeDelayExecutionThread(KernelMode, FALSE, &t);
}

/* excl: RES_EXCLUSIVE or 0; an exclusive owner may take it again either way */
static BOOLEAN acquire(PERESOURCE r, BOOLEAN wait, USHORT excl)
{
    ERESOURCE_THREAD me = (ERESOURCE_THREAD)ntk_cur;
    while ((excl ? r->ActiveCount : r->Flag & RES_EXCLUSIVE) &&
           !((r->Flag & RES_EXCLUSIVE) && r->OwnerEntry.OwnerThread == me)) {
        if (!wait)
            return FALSE;
        r->ContentionCount++;
        res_sleep();
    }
    r->Flag |= excl;
    r->OwnerEntry.OwnerThread = me;
    r->ActiveCount++;
    return TRUE;
}

BOOLEAN NTAPI ExAcquireResourceExclusiveLite(PERESOURCE r, BOOLEAN wait) { return acquire(r, wait, RES_EXCLUSIVE); }
BOOLEAN NTAPI ExAcquireResourceSharedLite(PERESOURCE r, BOOLEAN wait) { return acquire(r, wait, 0); }
BOOLEAN NTAPI ExAcquireSharedStarveExclusive(PERESOURCE r, BOOLEAN wait) { return ExAcquireResourceSharedLite(r, wait); }
BOOLEAN NTAPI ExAcquireSharedWaitForExclusive(PERESOURCE r, BOOLEAN wait) { return ExAcquireResourceSharedLite(r, wait); }

VOID FASTCALL ExReleaseResourceLite(PERESOURCE r)
{
    if (r->ActiveCount > 0 && !--r->ActiveCount) {
        r->Flag &= ~RES_EXCLUSIVE;
        r->OwnerEntry.OwnerThread = 0;
    }
}

VOID NTAPI ExReleaseResourceForThreadLite(PERESOURCE r, ERESOURCE_THREAD t) { (void)t; ExReleaseResourceLite(r); }
VOID FASTCALL ExReleaseResourceW98(PERESOURCE r) { ExReleaseResourceLite(r); }

BOOLEAN NTAPI ExIsResourceAcquiredExclusiveLite(PERESOURCE r)
{
    return (r->Flag & RES_EXCLUSIVE) && r->OwnerEntry.OwnerThread == (ERESOURCE_THREAD)ntk_cur;
}

ULONG NTAPI ExIsResourceAcquiredSharedLite(PERESOURCE r) { return r->ActiveCount > 0 ? (ULONG)r->ActiveCount : 0; }
ULONG NTAPI ExGetExclusiveWaiterCount(PERESOURCE r) { (void)r; return 0; }
ULONG NTAPI ExGetSharedWaiterCount(PERESOURCE r) { (void)r; return 0; }
#undef ExGetCurrentResourceThread
ERESOURCE_THREAD NTAPI ExGetCurrentResourceThread(void) { return (ERESOURCE_THREAD)ntk_cur; }
VOID NTAPI ExConvertExclusiveToSharedLite(PERESOURCE r) { r->Flag &= ~RES_EXCLUSIVE; }

PVOID NTAPI ExEnterCriticalRegionAndAcquireResourceExclusive(PERESOURCE r)
{
    KeEnterCriticalRegion();
    ExAcquireResourceExclusiveLite(r, TRUE);
    return r;
}

VOID FASTCALL ExReleaseResourceAndLeaveCriticalRegion(PERESOURCE r)
{
    ExReleaseResourceLite(r);
    KeLeaveCriticalRegion();
}

/* ------------------------------------------------- remove locks */

VOID NTAPI IoInitializeRemoveLockEx(PIO_REMOVE_LOCK l, ULONG tag, ULONG maxmin, ULONG high, ULONG size)
{
    (void)tag; (void)maxmin; (void)high; (void)size;
    l->Common.Removed = FALSE;
    l->Common.IoCount = 1;
    KeInitializeEvent(&l->Common.RemoveEvent, SynchronizationEvent, FALSE);
}

NTSTATUS NTAPI IoAcquireRemoveLockEx(PIO_REMOVE_LOCK l, PVOID tag, PCSTR file, ULONG line, ULONG size)
{
    (void)file; (void)line;
    InterlockedIncrementW98(&l->Common.IoCount);
    if (!l->Common.Removed)
        return STATUS_SUCCESS;
    IoReleaseRemoveLockEx(l, tag, size);
    return STATUS_DELETE_PENDING;
}

VOID NTAPI IoReleaseRemoveLockEx(PIO_REMOVE_LOCK l, PVOID tag, ULONG size)
{
    (void)tag; (void)size;
    if (!InterlockedDecrementW98(&l->Common.IoCount))
        KeSetEvent(&l->Common.RemoveEvent, IO_NO_INCREMENT, FALSE);
}

VOID NTAPI IoReleaseRemoveLockAndWaitEx(PIO_REMOVE_LOCK l, PVOID tag, ULONG size)
{
    (void)tag; (void)size;
    l->Common.Removed = TRUE;
    InterlockedDecrementW98(&l->Common.IoCount);   /* the one of IoAcquireRemoveLock */
    if (InterlockedDecrementW98(&l->Common.IoCount) > 0)   /* the one of the initialization */
        KeWaitForSingleObject(&l->Common.RemoveEvent, Executive, KernelMode, FALSE, NULL);
}

/* --------------------------------------------- floating point */

/* The kernel lends the FPU lazily (CR0.TS): the FNSAVE below first makes
 * the current program's state the FPU's, then keeps it until the
 * driver gives it back. */
NTSTATUS NTAPI KeSaveFloatingPointState(PKFLOATING_SAVE s)
{
    void *area = pool_alloc(112);
    if (!area)
        return STATUS_INSUFFICIENT_RESOURCES;
    __asm__ volatile("fnsave (%0)\n\tfninit" :: "r"(area) : "memory");
    *(void **)s = area;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI KeRestoreFloatingPointState(PKFLOATING_SAVE s)
{
    void *area = *(void **)s;
    __asm__ volatile("frstor (%0)" :: "r"(area) : "memory");
    pool_free(area);
    return STATUS_SUCCESS;
}

/* ------------------------------------------ structured exceptions */

/* Microsoft C's frames (_except_handler3): the registration record at
 * EBP-10h holds the previous record, the handler, the scope table and
 * the try level; EBP-14h points at the EXCEPTION_POINTERS for filters,
 * EBP-18h holds the ESP to restore. A scope entry is the enclosing try
 * level, the filter (NULL for __finally) and the handler. */
struct ms_frame { struct ms_frame *prev; PVOID handler; struct ms_scope *scope; LONG level; };
struct ms_scope { LONG prev; PVOID filter; PVOID handler; };
typedef EXCEPTION_DISPOSITION __cdecl ms_handler(PEXCEPTION_RECORD, PVOID, PCONTEXT, PVOID);

#define EXCEPTION_UNWINDING_F 2
#define EXCEPTION_EXIT_UNWIND_F 4
#define EXLIST (*(struct ms_frame **)(ntk_pcr + PCR_EXCEPTION_LIST))
#define FRAME_EBP(f) ((ULONG)(f) + 0x10)

/* calls code inside a frame's function with that frame's EBP */
static ULONG call_in_frame(PVOID code, ULONG ebp)
{
    ULONG r;
    __asm__ volatile("pushl %%ebp\n\t"
                     "pushl %%ebx\n\t"
                     "pushl %%esi\n\t"
                     "pushl %%edi\n\t"
                     "movl %%ecx, %%ebp\n\t"
                     "call *%%eax\n\t"
                     "popl %%edi\n\t"
                     "popl %%esi\n\t"
                     "popl %%ebx\n\t"
                     "popl %%ebp"
                     : "=a"(r), "+c"(ebp) : "a"(code) : "edx", "memory", "cc");
    return r;
}

/* runs the __finally blocks of a frame down to try level stop */
void __cdecl _local_unwind2(struct ms_frame *f, LONG stop)
{
    while (f->level != -1 && f->level != stop) {
        struct ms_scope *s = &f->scope[f->level];
        f->level = s->prev;
        if (!s->filter)
            call_in_frame(s->handler, FRAME_EBP(f));
    }
}

/* unwinds the frames above target: their handlers learn of it */
VOID NTAPI RtlUnwind(PVOID target, PVOID ip, PEXCEPTION_RECORD rec, PVOID ret)
{
    (void)ip; (void)ret;
    EXCEPTION_RECORD r;
    if (!rec) {
        memset(&r, 0, sizeof r);
        r.ExceptionCode = STATUS_UNWIND;
        rec = &r;
    }
    rec->ExceptionFlags |= target ? EXCEPTION_UNWINDING_F : EXCEPTION_UNWINDING_F | EXCEPTION_EXIT_UNWIND_F;
    struct ms_frame *f = EXLIST;
    while (f != (struct ms_frame *)0xFFFFFFFF && f != target) {
        ((ms_handler *)f->handler)(rec, f, NULL, NULL);
        f = f->prev;
        EXLIST = f;
    }
}

void __cdecl _global_unwind2(PVOID frame) { RtlUnwind(frame, NULL, NULL, NULL); }

int __cdecl _abnormal_termination(void) { return 0; }

EXCEPTION_DISPOSITION __cdecl _except_handler3(PEXCEPTION_RECORD rec, struct ms_frame *f, PCONTEXT ctx, PVOID d)
{
    (void)d;
    if (rec->ExceptionFlags & (EXCEPTION_UNWINDING_F | EXCEPTION_EXIT_UNWIND_F)) {
        _local_unwind2(f, -1);
        return ExceptionContinueSearch;
    }
    EXCEPTION_POINTERS ep = { rec, ctx };
    *(PEXCEPTION_POINTERS *)(FRAME_EBP(f) - 0x14) = &ep;
    for (LONG level = f->level; level != -1; level = f->scope[level].prev) {
        struct ms_scope *s = &f->scope[level];
        if (!s->filter)
            continue;
        LONG r = (LONG)call_in_frame(s->filter, FRAME_EBP(f));
        if (r < 0)
            return ExceptionContinueExecution;
        if (r > 0) {
            /* this handler: unwind everything above, then this frame's
             * inner levels, and continue in the __except block */
            _global_unwind2(f);
            _local_unwind2(f, level);
            f->level = s->prev;
            ULONG ebp = FRAME_EBP(f), esp = *(ULONG *)(ebp - 0x18);
            __asm__ volatile("movl %0, %%ebp\n\t"
                             "movl %1, %%esp\n\t"
                             "jmp *%2"
                             :: "r"(ebp), "r"(esp), "r"(s->handler) : "memory");
            __builtin_unreachable();
        }
    }
    return ExceptionContinueSearch;
}

EXCEPTION_DISPOSITION __cdecl _except_handler2(PEXCEPTION_RECORD rec, struct ms_frame *f, PCONTEXT ctx, PVOID d)
{
    return _except_handler3(rec, f, ctx, d);
}

/* Raises an exception in driver code: the frames are asked in turn; with
 * none to handle it, the system stops, as Windows would. */
VOID NTAPI RtlRaiseException(PEXCEPTION_RECORD rec)
{
    CONTEXT ctx;
    memset(&ctx, 0, sizeof ctx);
    for (struct ms_frame *f = EXLIST; f != (struct ms_frame *)0xFFFFFFFF && f; f = f->prev) {
        if (((ms_handler *)f->handler)(rec, f, &ctx, NULL) == ExceptionContinueExecution)
            return;
    }
    kapi->panic("ntoskrnl: exception %x not handled (raised from %s)\n", rec->ExceptionCode,
                ntk_where(__builtin_return_address(0)));
}

VOID NTAPI ExRaiseStatus(NTSTATUS st)
{
    EXCEPTION_RECORD r;
    memset(&r, 0, sizeof r);
    r.ExceptionCode = (ULONG)st;
    r.ExceptionFlags = 1;           /* EXCEPTION_NONCONTINUABLE */
    RtlRaiseException(&r);
    kapi->panic("ntoskrnl: status %x raised and continued\n", st);
    for (;;)
        ;
}

VOID NTAPI ExRaiseAccessViolation(void) { ExRaiseStatus(STATUS_ACCESS_VIOLATION); }
VOID NTAPI ExRaiseDatatypeMisalignment(void) { ExRaiseStatus(STATUS_DATATYPE_MISALIGNMENT); }
VOID NTAPI DbgBreakPoint(void) { ntk_log("ntoskrnl: DbgBreakPoint\n"); }
VOID NTAPI DbgBreakPointWithStatus(ULONG s) { ntk_log("ntoskrnl: DbgBreakPoint %x\n", s); }
NTSTATUS NTAPI DbgQueryDebugFilterState(ULONG id, ULONG level) { (void)id; (void)level; return FALSE; }

/* ------------------------------------------------ callbacks */

struct _CALLBACK_OBJECT { LIST_ENTRY regs; BOOLEAN multiple; };
struct cbreg { LIST_ENTRY e; PCALLBACK_FUNCTION fn; PVOID ctx; struct _CALLBACK_OBJECT *obj; };

NTSTATUS NTAPI ExCreateCallback(PCALLBACK_OBJECT *out, POBJECT_ATTRIBUTES attr, BOOLEAN create, BOOLEAN multiple)
{
    struct _CALLBACK_OBJECT *o = attr && attr->ObjectName ? ob_find(attr->ObjectName, OBT_CALLBACK) : NULL;
    if (!o) {
        if (!create)
            return STATUS_OBJECT_NAME_NOT_FOUND;
        o = ob_create(OBT_CALLBACK, sizeof *o, NULL);
        if (!o)
            return STATUS_INSUFFICIENT_RESOURCES;
        InitializeListHead(&o->regs);
        o->multiple = multiple;
        if (attr && attr->ObjectName)
            ob_set_name(o, attr->ObjectName);
        ObfReferenceObject(o);      /* named callbacks stay */
    }
    *out = o;
    return STATUS_SUCCESS;
}

PVOID NTAPI ExRegisterCallback(PCALLBACK_OBJECT o, PCALLBACK_FUNCTION fn, PVOID ctx)
{
    struct cbreg *r = pool_alloc(sizeof *r);
    if (!r)
        return NULL;
    r->fn = fn;
    r->ctx = ctx;
    r->obj = o;
    InsertTailList(&o->regs, &r->e);
    return r;
}

VOID NTAPI ExUnregisterCallback(PVOID h)
{
    struct cbreg *r = h;
    RemoveEntryList(&r->e);
    pool_free(r);
}

VOID NTAPI ExNotifyCallback(PCALLBACK_OBJECT obj, PVOID a, PVOID b)
{
    struct _CALLBACK_OBJECT *o = obj;
    for (LIST_ENTRY *e = o->regs.Flink; e != &o->regs;) {
        struct cbreg *r = CONTAINING_RECORD(e, struct cbreg, e);
        e = e->Flink;
        r->fn(r->ctx, a, b);
    }
}
