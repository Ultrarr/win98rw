/* SPDX-License-Identifier: GPL-2.0-or-later
 * printf for WDM drivers (docs/WDM.md): DbgPrint, sprintf, _snprintf,
 * swprintf, _snwprintf, _vsnprintf, _vsnwprintf, and our kernel log. The
 * Microsoft C formats: flags - + space # 0, width and precision (also *),
 * sizes h l ll w I I32 I64, conversions d i u o x X c C s S Z p n %.
 * %wZ / %Z print a UNICODE_STRING / ANSI_STRING. Wide strings are
 * narrowed as Latin-1. Our code. */
#include "ntk.h"

struct out {
    char *a;            /* narrow output, or */
    WCHAR *w;           /* wide output */
    size_t cap, n;      /* cap: characters that fit; the terminator only if there is room */
};

static void put(struct out *o, unsigned c)
{
    if (o->n < o->cap) {
        if (o->w)
            o->w[o->n] = (WCHAR)c;
        else
            o->a[o->n] = (char)c;
    }
    o->n++;
}

static void pad(struct out *o, int n, unsigned c)
{
    while (n-- > 0)
        put(o, c);
}

static size_t wlen(const WCHAR *w, size_t max)
{
    size_t n = 0;
    while (n < max && w[n]) n++;
    return n;
}

static size_t alen(const char *a, size_t max)
{
    size_t n = 0;
    while (n < max && a[n]) n++;
    return n;
}

/* the core; fmt is narrow (wide == 0) or wide */
static size_t format(struct out *o, const void *fmtv, int wide, va_list ap)
{
    const char *fa = fmtv;
    const WCHAR *fw = fmtv;
#define FC(i) (wide ? (unsigned)fw[i] : (unsigned)(unsigned char)fa[i])
    size_t i = 0;
    for (;;) {
        unsigned c = FC(i++);
        if (!c)
            break;
        if (c != '%') {
            put(o, c);
            continue;
        }
        int left = 0, plus = 0, space = 0, alt = 0, zero = 0, width = 0, prec = -1;
        for (;; i++) {
            c = FC(i);
            if (c == '-') left = 1;
            else if (c == '+') plus = 1;
            else if (c == ' ') space = 1;
            else if (c == '#') alt = 1;
            else if (c == '0') zero = 1;
            else break;
        }
        if (FC(i) == '*') {
            width = va_arg(ap, int);
            if (width < 0) { left = 1; width = -width; }
            i++;
        } else {
            while (FC(i) >= '0' && FC(i) <= '9')
                width = width * 10 + (int)(FC(i++) - '0');
        }
        if (FC(i) == '.') {
            i++;
            prec = 0;
            if (FC(i) == '*') {
                prec = va_arg(ap, int);
                i++;
            } else {
                while (FC(i) >= '0' && FC(i) <= '9')
                    prec = prec * 10 + (int)(FC(i++) - '0');
            }
        }
        int size = 0;           /* 0 int, 1 long, 2 64-bit, -1 short */
        int wch = -1;           /* -1: as the format, 0 narrow, 1 wide */
        for (;;) {
            c = FC(i);
            if (c == 'h') { size = -1; wch = 0; i++; }
            else if (c == 'l') { if (FC(i + 1) == 'l') { size = 2; i += 2; } else { size = 1; wch = 1; i++; } }
            else if (c == 'w') { wch = 1; i++; }
            else if (c == 'L' || c == 'q' || c == 'j') { size = 2; i++; }
            else if (c == 'z' || c == 't') { i++; }
            else if (c == 'I') {
                if (FC(i + 1) == '6' && FC(i + 2) == '4') { size = 2; i += 3; }
                else if (FC(i + 1) == '3' && FC(i + 2) == '2') { i += 3; }
                else i++;
            } else break;
        }
        c = FC(i++);
        if (!c)
            break;
        char buf[72];
        const char *s = NULL;
        const WCHAR *ws = NULL;
        size_t len = 0;
        char sign = 0;
        const char *prefix = "";
        switch (c) {
        case 'c': case 'C': {
            unsigned ch = (unsigned)va_arg(ap, int);
            int w = wch >= 0 ? wch : (c == 'c') ? wide : !wide;
            if (width > 1 && !left) pad(o, width - 1, ' ');
            put(o, ch & (w ? 0xFFFF : 0xFF));
            if (width > 1 && left) pad(o, width - 1, ' ');
            continue;
        }
        case 's': case 'S': {
            /* %s is the format's own width, %S the other one; h and l/w decide */
            int w = wch >= 0 ? wch : (c == 's') ? wide : !wide;
            void *p = va_arg(ap, void *);
            if (!p) { s = "(null)"; len = 6; }
            else if (w) { ws = p; len = wlen(ws, prec >= 0 ? (size_t)prec : (size_t)-1); }
            else { s = p; len = alen(s, prec >= 0 ? (size_t)prec : (size_t)-1); }
            prec = -1;
            break;
        }
        case 'Z': {
            void *p = va_arg(ap, void *);
            if (!p) { s = "(null)"; len = 6; }
            else if (wch == 1) {
                const UNICODE_STRING *u = p;
                ws = u->Buffer;
                len = u->Buffer ? u->Length / 2 : 0;
            } else {
                const ANSI_STRING *a = p;
                s = a->Buffer;
                len = a->Buffer ? a->Length : 0;
            }
            if (prec >= 0 && (size_t)prec < len) len = (size_t)prec;
            prec = -1;
            break;
        }
        case 'n': {
            void *p = va_arg(ap, void *);
            if (size == -1) *(short *)p = (short)o->n;
            else *(int *)p = (int)o->n;
            continue;
        }
        case 'p':
            size = 0;
            if (prec < 0) prec = 8;
            c = 'X';
            /* fall through */
        case 'd': case 'i': case 'u': case 'x': case 'X': case 'o': {
            unsigned long long v;
            if (c == 'd' || c == 'i') {
                long long sv = size == 2 ? va_arg(ap, long long) : (long long)va_arg(ap, int);
                if (size == -1) sv = (short)sv;
                if (sv < 0) { sign = '-'; v = (unsigned long long)-sv; }
                else { v = (unsigned long long)sv; sign = plus ? '+' : space ? ' ' : 0; }
            } else {
                v = size == 2 ? va_arg(ap, unsigned long long) : (unsigned long long)va_arg(ap, unsigned);
                if (size == -1) v = (unsigned short)v;
            }
            unsigned base = (c == 'x' || c == 'X') ? 16 : c == 'o' ? 8 : 10;
            const char *dig = c == 'x' ? "0123456789abcdef" : "0123456789ABCDEF";
            char *e = buf + sizeof buf, *b = e;
            while (v) {
                unsigned d;
                if (base == 10) {
                    /* 64-bit division by 10 without libgcc's __udivdi3 */
                    unsigned long long q = (v >> 1) + (v >> 2);
                    q += q >> 4; q += q >> 8; q += q >> 16; q += q >> 32;
                    q >>= 3;
                    d = (unsigned)(v - q * 10);
                    if (d >= 10) { q++; d -= 10; }
                    v = q;
                } else {
                    d = (unsigned)(v & (base - 1));
                    v >>= base == 16 ? 4 : 3;
                }
                *--b = dig[d];
            }
            int nd = (int)(e - b);
            if (prec >= 0) zero = 0;
            while (nd < prec) { *--b = '0'; nd++; }
            if (alt && base == 16 && e - b && c != 'X') prefix = "0x";
            else if (alt && base == 16 && e - b) prefix = "0X";
            else if (alt && base == 8 && (b == e || *b != '0')) { *--b = '0'; }
            if (b == e && prec != 0) *--b = '0';
            s = b;
            len = (size_t)(e - b);
            break;
        }
        case 'e': case 'E': case 'f': case 'g': case 'G': case 'a': case 'A':
            (void)va_arg(ap, double);       /* no floating point in the kernel */
            s = "?";
            len = 1;
            break;
        default:
            put(o, c);
            continue;
        }
        int extra = (sign ? 1 : 0) + (int)alen(prefix, 2);
        int fill = width - (int)len - extra;
        if (!left && !zero) pad(o, fill, ' ');
        if (sign) put(o, (unsigned char)sign);
        for (const char *p = prefix; *p; p++) put(o, (unsigned char)*p);
        if (!left && zero) pad(o, fill, '0');
        for (size_t k = 0; k < len; k++)
            put(o, ws ? ws[k] : (unsigned char)s[k]);
        if (left) pad(o, fill, ' ');
    }
#undef FC
    if (o->n < o->cap) {
        if (o->w) o->w[o->n] = 0;
        else if (o->a) o->a[o->n] = 0;
    }
    return o->n;
}

/* Microsoft's _vsnprintf: at most count characters; a terminator if there
 * is room; -1 if the text did not fit */
int __cdecl _vsnprintf(char *buf, size_t count, const char *fmt, va_list ap)
{
    struct out o = { buf, NULL, count, 0 };
    size_t n = format(&o, fmt, 0, ap);
    return n > count ? -1 : (int)n;
}

int __cdecl _vsnwprintf(WCHAR *buf, size_t count, const WCHAR *fmt, va_list ap)
{
    struct out o = { NULL, buf, count, 0 };
    size_t n = format(&o, fmt, 1, ap);
    return n > count ? -1 : (int)n;
}

int __cdecl _snprintf(char *buf, size_t count, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = _vsnprintf(buf, count, fmt, ap);
    va_end(ap);
    return r;
}

int __cdecl _snwprintf(WCHAR *buf, size_t count, const WCHAR *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = _vsnwprintf(buf, count, fmt, ap);
    va_end(ap);
    return r;
}

int __cdecl vsprintf(char *buf, const char *fmt, va_list ap)
{
    struct out o = { buf, NULL, (size_t)-1 / 2, 0 };
    return (int)format(&o, fmt, 0, ap);
}

int __cdecl sprintf(char *buf, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vsprintf(buf, fmt, ap);
    va_end(ap);
    return r;
}

int __cdecl swprintf(WCHAR *buf, const WCHAR *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    struct out o = { NULL, buf, (size_t)-1 / 4, 0 };
    int r = (int)format(&o, fmt, 1, ap);
    va_end(ap);
    return r;
}

int __cdecl _swprintf(WCHAR *buf, const WCHAR *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    struct out o = { NULL, buf, (size_t)-1 / 4, 0 };
    int r = (int)format(&o, fmt, 1, ap);
    va_end(ap);
    return r;
}

int __cdecl vswprintf(WCHAR *buf, const WCHAR *fmt, va_list ap)
{
    struct out o = { NULL, buf, (size_t)-1 / 4, 0 };
    return (int)format(&o, fmt, 1, ap);
}

int __cdecl _vscprintf(const char *fmt, va_list ap)
{
    struct out o = { NULL, NULL, 0, 0 };
    return (int)format(&o, fmt, 0, ap);
}

/* the kernel log: one line at a time through kapi->log */
static char line[512];
static size_t line_n;

static void log_out(const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (c && c != '\n' && line_n < sizeof line - 2) {
            line[line_n++] = c;
            continue;
        }
        if (c == '\n' || line_n >= sizeof line - 2) {
            line[line_n++] = '\n';
            line[line_n] = 0;
            kapi->log("%s", line);
            line_n = 0;
        }
    }
}

static void vlog(const char *fmt, va_list ap)
{
    char buf[512];
    struct out o = { buf, NULL, sizeof buf - 1, 0 };
    size_t n = format(&o, fmt, 0, ap);
    log_out(buf, n < sizeof buf ? n : sizeof buf - 1);
}

void ntk_log(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vlog(fmt, ap);
    va_end(ap);
}

ULONG __cdecl DbgPrint(PCSTR fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vlog(fmt, ap);
    va_end(ap);
    return STATUS_SUCCESS;
}

ULONG __cdecl DbgPrintEx(ULONG id, ULONG level, PCSTR fmt, ...)
{
    (void)id;
    if (level > 3 && level < 32 && !ntk_trace)     /* trace and info levels: only when tracing */
        return STATUS_SUCCESS;
    va_list ap;
    va_start(ap, fmt);
    vlog(fmt, ap);
    va_end(ap);
    return STATUS_SUCCESS;
}

ULONG NTAPI vDbgPrintEx(ULONG id, ULONG level, PCCH fmt, va_list ap)
{
    (void)id; (void)level;
    vlog(fmt, ap);
    return STATUS_SUCCESS;
}
