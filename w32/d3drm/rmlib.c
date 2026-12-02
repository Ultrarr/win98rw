/* Support code for the Wine sources of D3DRM.DLL and D3DXOF.DLL in
 * win98rw: the debug output behind wine/debug.h, the DLL entry point and
 * the small C library the Wine sources need (heap, strings, printf-style
 * formatting, sscanf, x87 maths). Built into both DLLs, which import
 * no C runtime.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "wine/debug.h"
#include "../lib/mini.h"

int w98rw_rm_trace;
static int on_w98rw;

/* on win98rw straight to the QEMU debug console (port E9h), as KERNEL32
 * passes OutputDebugStringA on only when its own trace is on; elsewhere
 * to the debugger */
void w98rw_rm_log(const char *cls, const char *func, const char *fmt, ...)
{
    char b[512];
    int n = 0;
    if (*cls)
        n = _snprintf(b, sizeof b, "d3drm %s:%s ", cls, func);
    if (n < 0)
        n = 0;
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf(b + n, sizeof b - (unsigned)n - 1, fmt, ap);
    va_end(ap);
    b[sizeof b - 1] = 0;
    if (on_w98rw)
        for (const char *p = b; *p; p++)
            __asm__ volatile("outb %0, $0xe9" :: "a"(*p));
    else
        OutputDebugStringA(b);
}

/* debugstr_* results live in a ring of buffers, as in Wine */
static char ring[8][96];
static unsigned ring_i;
static char *ring_next(void) { return ring[ring_i++ & 7]; }

const char *w98rw_rm_sprintf(const char *fmt, ...)
{
    char *b = ring_next();
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf(b, sizeof ring[0] - 1, fmt, ap);
    va_end(ap);
    b[sizeof ring[0] - 1] = 0;
    return b;
}

const char *w98rw_rm_dbgstr_guid(const GUID *id)
{
    if (!id)
        return "(null)";
    return w98rw_rm_sprintf("{%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x}", id->Data1, id->Data2,
                            id->Data3, id->Data4[0], id->Data4[1], id->Data4[2], id->Data4[3], id->Data4[4],
                            id->Data4[5], id->Data4[6], id->Data4[7]);
}

const char *w98rw_rm_dbgstr_an(const char *s, int n)
{
    if (!s)
        return "(null)";
    if (n < 0 || n > 80)
        n = 80;
    char *b = ring_next();
    int i = 0;
    b[i++] = '"';
    for (; n && *s && i < 90; n--, s++)
        b[i++] = *s >= ' ' && *s < 127 ? *s : '.';
    b[i++] = '"';
    b[i] = 0;
    return b;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID res)
{
    if (reason == DLL_PROCESS_ATTACH) {
        char v[8];
        on_w98rw = GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_Yield") != NULL;
        if (GetEnvironmentVariableA("W98RW_D3DRMTRACE", v, sizeof v) && v[0] >= '0' && v[0] <= '9')
            w98rw_rm_trace = v[0] - '0';
    }
    return TRUE;
}

/* COM servers stay loaded (our choice: they are small and private) */
HRESULT WINAPI DllCanUnloadNow(void) { return S_FALSE; }

/* ------------------------------------------------------------------
 * The part of the C library the Wine sources use. D3DRM and D3DXOF are
 * built like our other DLLs, without a C runtime (mini.c gives memcpy,
 * strlen and the formatter); the rest is here. */

void *malloc(size_t n) { return HeapAlloc(GetProcessHeap(), 0, n ? n : 1); }
void *calloc(size_t n, size_t m) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n && m ? n * m : 1); }
void free(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }
void *realloc(void *p, size_t n)
{
    if (!p)
        return malloc(n);
    if (!n) {
        free(p);
        return NULL;
    }
    return HeapReAlloc(GetProcessHeap(), 0, p, n);
}

char *strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++)) {} return r; }
int strcmp(const char *a, const char *b) { return strcmp_(a, b); }
int _stricmp(const char *a, const char *b) { return stricmp_(a, b); }
int stricmp(const char *a, const char *b) { return stricmp_(a, b); }
int _strnicmp(const char *a, const char *b, size_t n)
{
    for (; n; n--, a++, b++) {
        int x = *a >= 'A' && *a <= 'Z' ? *a + 32 : *a, y = *b >= 'A' && *b <= 'Z' ? *b + 32 : *b;
        if (x != y || !x)
            return x - y;
    }
    return 0;
}
int abs(int x) { return x < 0 ? -x : x; }
/* The formatter for sprintf and the traces: the C formats the Wine
 * sources use, floating point included (%e %f %g), the # flag, precision
 * and the h l ll I I64 sizes. */
static void fmt_put(char *b, size_t size, size_t *n, char c)
{
    if (*n + 1 < size)
        b[*n] = c;
    (*n)++;
}

/* digits of an unsigned value, backwards; returns the count */
static int fmt_digits(char *t, unsigned long long v, unsigned base, int upper)
{
    int k = 0;
    do {
        unsigned d = (unsigned)(v % base);
        t[k++] = (char)(d < 10 ? '0' + d : (upper ? 'A' : 'a') + d - 10);
        v /= base;
    } while (v);
    return k;
}

/* a double as text: 'f' fixed, 'e' exponent, 'g' the shorter */
static int fmt_float(char *o, double v, int prec, char conv)
{
    int k = 0, exp10 = 0, i, strip = (conv | 0x20) == 'g';
    char upper = conv == 'E' || conv == 'G';
    if (v != v)
        return o[0] = 'n', o[1] = 'a', o[2] = 'n', 3;
    if (v < 0)
        o[k++] = '-', v = -v;
    if (v > 1.7e308)
        return o[k] = 'i', o[k + 1] = 'n', o[k + 2] = 'f', k + 3;
    if (prec < 0)
        prec = 6;
    if (prec > 9)
        prec = 9;
    conv |= 0x20;
    if (conv != 'f' && v != 0.0) {
        double m = v;
        while (m >= 10.0) m /= 10.0, exp10++;
        while (m < 1.0) m *= 10.0, exp10--;
        if (conv == 'g') {
            if (!prec)
                prec = 1;
            if (exp10 < -4 || exp10 >= prec)
                conv = 'e', prec--;
            else
                conv = 'f', prec = prec - 1 - exp10;
        }
        if (conv == 'e')
            v = m;
    } else if (conv == 'g') {
        conv = 'f';
        prec = 0;
    }
    double scale = 1.0;
    for (i = 0; i < prec; i++)
        scale *= 10.0;
    double r = v * scale + 0.5;
    if (r > 1.8e19)
        r = 1.8e19;
    unsigned long long whole = (unsigned long long)r;
    if (conv == 'e' && whole >= (unsigned long long)(10.0 * scale))
        whole /= 10, exp10++;
    char t[32];
    int nd = fmt_digits(t, whole, 10, 0);
    while (nd <= prec)
        t[nd++] = '0';
    for (i = nd - 1; i >= prec; i--)
        o[k++] = t[i];
    if (prec) {
        o[k++] = '.';
        for (i = prec - 1; i >= 0; i--)
            o[k++] = t[i];
        /* %g drops the trailing zeros */
        while (strip && o[k - 1] == '0')
            k--;
        if (strip && o[k - 1] == '.')
            k--;
    }
    if (conv == 'e') {
        o[k++] = upper ? 'E' : 'e';
        o[k++] = exp10 < 0 ? '-' : '+';
        if (exp10 < 0)
            exp10 = -exp10;
        o[k++] = (char)('0' + exp10 / 100 % 10);
        o[k++] = (char)('0' + exp10 / 10 % 10);
        o[k++] = (char)('0' + exp10 % 10);
    }
    return k;
}

int _vsnprintf(char *b, size_t size, const char *f, va_list ap)
{
    size_t n = 0;
    for (; *f; f++) {
        if (*f != '%') {
            fmt_put(b, size, &n, *f);
            continue;
        }
        f++;
        int left = 0, zero = 0, alt = 0, plus = 0, width = 0, prec = -1, big = 0;
        for (;; f++) {
            if (*f == '-') left = 1;
            else if (*f == '0') zero = 1;
            else if (*f == '#') alt = 1;
            else if (*f == '+' || *f == ' ') plus = *f;
            else break;
        }
        if (*f == '*')
            width = va_arg(ap, int), f++;
        else
            while (*f >= '0' && *f <= '9') width = width * 10 + (*f++ - '0');
        if (*f == '.') {
            f++;
            prec = 0;
            if (*f == '*')
                prec = va_arg(ap, int), f++;
            else
                while (*f >= '0' && *f <= '9') prec = prec * 10 + (*f++ - '0');
        }
        for (;; f++) {
            if (*f == 'h' || *f == 'w' || *f == 'z') continue;
            if (*f == 'l') { if (f[1] == 'l') big = 1, f++; continue; }
            if (*f == 'I') {
                if (f[1] == '6' && f[2] == '4') big = 1, f += 2;
                else if (f[1] == '3' && f[2] == '2') f += 2;
                continue;
            }
            break;
        }
        char t[48], pre[3];
        int k = 0, np = 0, i;
        const char *str = NULL;
        switch (*f) {
        case 's':
            str = va_arg(ap, const char *);
            if (!str)
                str = "(null)";
            for (k = 0; str[k] && (prec < 0 || k < prec); k++)
                ;
            break;
        case 'c':
            t[0] = (char)va_arg(ap, int);
            k = 1;
            break;
        case 'd': case 'i': case 'u': case 'x': case 'X': case 'o': case 'p': {
            unsigned long long v;
            int neg = 0;
            if (*f == 'p')
                v = (unsigned long)va_arg(ap, void *), width = 8, zero = 1;
            else if (big)
                v = va_arg(ap, unsigned long long);
            else if (*f == 'd' || *f == 'i')
                v = (unsigned long long)(long long)va_arg(ap, int);
            else
                v = va_arg(ap, unsigned);
            if ((*f == 'd' || *f == 'i') && (long long)v < 0)
                neg = 1, v = -v;
            if (neg)
                pre[np++] = '-';
            else if (plus && (*f == 'd' || *f == 'i'))
                pre[np++] = (char)plus;
            if (alt && v && (*f == 'x' || *f == 'X'))
                pre[np++] = '0', pre[np++] = *f;
            unsigned base = *f == 'o' ? 8 : (*f == 'd' || *f == 'i' || *f == 'u') ? 10 : 16;
            char d[24];
            int nd = fmt_digits(d, v, base, *f == 'X');
            if (prec == 0 && !v)
                nd = 0;
            while (nd < prec)
                d[nd++] = '0';
            for (i = nd - 1; i >= 0; i--)
                t[k++] = d[i];
            break;
        }
        case 'e': case 'E': case 'f': case 'F': case 'g': case 'G': {
            double v = va_arg(ap, double);
            k = fmt_float(t, v, prec, *f);
            if (t[0] == '-') {
                pre[np++] = '-';
                for (i = 1; i < k; i++)
                    t[i - 1] = t[i];
                k--;
            } else if (plus)
                pre[np++] = (char)plus;
            break;
        }
        case 0:
            f--;
            continue;
        default:
            fmt_put(b, size, &n, *f);
            continue;
        }
        if (!str)
            str = t;
        int pad = width - k - np;
        if (zero && !left && *f != 's' && *f != 'c') {
            for (i = 0; i < np; i++) fmt_put(b, size, &n, pre[i]);
            for (; pad > 0; pad--) fmt_put(b, size, &n, '0');
            np = 0;
        }
        if (!left)
            for (; pad > 0; pad--) fmt_put(b, size, &n, ' ');
        for (i = 0; i < np; i++) fmt_put(b, size, &n, pre[i]);
        for (i = 0; i < k; i++) fmt_put(b, size, &n, str[i]);
        for (; pad > 0; pad--) fmt_put(b, size, &n, ' ');
    }
    if (size)
        b[n < size ? n : size - 1] = 0;
    return (int)n;
}

int sprintf(char *b, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = _vsnprintf(b, 0x7fffffff, fmt, ap);
    va_end(ap);
    return n;
}

int _snprintf(char *b, size_t n, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = _vsnprintf(b, n, fmt, ap);
    va_end(ap);
    return r;
}

/* sscanf for what d3dxof's parser asks: literal characters, %Nlx, %ld,
 * %f (no skipping of white space: the parser hands over a clean token) */
int sscanf(const char *s, const char *fmt, ...)
{
    va_list ap;
    int n = 0;
    va_start(ap, fmt);
    while (*fmt) {
        if (*fmt != '%') {
            if (*s++ != *fmt++)
                break;
            continue;
        }
        fmt++;
        unsigned w = 0;
        while (*fmt >= '0' && *fmt <= '9')
            w = w * 10 + (unsigned)(*fmt++ - '0');
        if (!w)
            w = ~0u;
        while (*fmt == 'l' || *fmt == 'h')
            fmt++;
        char c = *fmt++;
        const char *start = s;
        if (c == 'x' || c == 'X') {
            unsigned long v = 0;
            for (; w && *s; w--, s++) {
                int d = *s >= '0' && *s <= '9' ? *s - '0' : (*s | 32) >= 'a' && (*s | 32) <= 'f' ? (*s | 32) - 'a' + 10 : -1;
                if (d < 0)
                    break;
                v = v << 4 | (unsigned)d;
            }
            if (s == start)
                break;
            *va_arg(ap, unsigned long *) = v;
        } else if (c == 'd' || c == 'u') {
            long v = 0;
            int neg = *s == '-';
            if (*s == '-' || *s == '+')
                s++;
            while (*s >= '0' && *s <= '9')
                v = v * 10 + (*s++ - '0');
            if (s == start)
                break;
            *va_arg(ap, long *) = neg ? -v : v;
        } else if (c == 'f') {
            double v = 0, scale = 1;
            int neg = *s == '-', digits = 0;
            if (*s == '-' || *s == '+')
                s++;
            for (; *s >= '0' && *s <= '9'; s++, digits++)
                v = v * 10 + (*s - '0');
            if (*s == '.')
                for (s++; *s >= '0' && *s <= '9'; s++, digits++)
                    v += (*s - '0') * (scale *= 0.1);
            if (!digits)
                break;
            if ((*s | 32) == 'e') {
                int eneg = s[1] == '-', e = 0;
                s += s[1] == '-' || s[1] == '+' ? 2 : 1;
                while (*s >= '0' && *s <= '9')
                    e = e * 10 + (*s++ - '0');
                for (; e > 0; e--)
                    v = eneg ? v * 0.1 : v * 10;
            }
            *va_arg(ap, float *) = (float)(neg ? -v : v);
        } else
            break;
        n++;
    }
    va_end(ap);
    return n;
}

static unsigned long rand_seed = 1;
int rand(void)
{
    rand_seed = rand_seed * 214013 + 2531011;
    return (int)(rand_seed >> 16 & 0x7fff);
}

/* x87 math (the kernel saves the x87 state; no SSE) */
double sqrt(double x) { double r; __asm__("fsqrt" : "=t"(r) : "0"(x)); return r; }
double sin(double x) { double r; __asm__("fsin" : "=t"(r) : "0"(x)); return r; }
double cos(double x) { double r; __asm__("fcos" : "=t"(r) : "0"(x)); return r; }
float sqrtf(float x) { return (float)sqrt(x); }
float sinf(float x) { return (float)sin(x); }
float cosf(float x) { return (float)cos(x); }
void sincos(double x, double *s, double *c) { *s = sin(x); *c = cos(x); }
void sincosf(float x, float *s, float *c) { *s = (float)sin(x); *c = (float)cos(x); }
double atan2(double y, double x) { double r; __asm__("fpatan" : "=t"(r) : "0"(x), "u"(y) : "st(1)"); return r; }
double acos(double x) { return atan2(sqrt(1.0 - x * x), x); }
float acosf(float x) { return (float)acos(x); }
double fabs(double x) { return __builtin_fabs(x); }
double floor(double x)
{
    if (!(x > -2147483648.0 && x < 2147483647.0))
        return x;
    double r = (int)x;
    return r > x ? r - 1 : r;
}
float floorf(float x) { return (float)floor(x); }
double ceil(double x) { return -floor(-x); }
