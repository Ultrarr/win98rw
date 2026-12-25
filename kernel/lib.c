/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "kernel.h"

/* A dword at a time, as on every CPU from the 386 on that is the fastest
 * simple loop (REP STOSD/MOVSD); the last 0-3 bytes one by one. */
USED void *memset(void *d, int c, u32 n)
{
    u32 v = (u8)c * 0x01010101u, a, b;
    __asm__ volatile("rep stosl\n\t"
                     "movl %4, %%ecx\n\t"
                     "rep stosb"
                     : "=&D"(a), "=&c"(b)
                     : "0"(d), "1"(n >> 2), "r"(n & 3), "a"(v)
                     : "memory");
    return d;
}

USED void *memcpy(void *d, const void *s, u32 n)
{
    u32 a, b, c;
    __asm__ volatile("rep movsl\n\t"
                     "movl %5, %%ecx\n\t"
                     "rep movsb"
                     : "=&D"(a), "=&S"(b), "=&c"(c)
                     : "0"(d), "1"(s), "r"(n & 3), "2"(n >> 2)
                     : "memory");
    return d;
}

int mem_same(const void *a, const void *b, u32 n)
{
    for (const u8 *p = a, *q = b; n--; p++, q++)
        if (*p != *q)
            return 0;
    return 1;
}

u32 strlen(const char *s)
{
    u32 n = 0;
    while (s[n])
        n++;
    return n;
}

u32 str_add(char *o, u32 n, u32 cap, const char *s)
{
    while (*s && n + 1 < cap)
        o[n++] = *s++;
    o[n] = 0;
    return n;
}

const char *file_base(const char *p)
{
    const char *b = p;
    for (; *p; p++)
        if (*p == '\\' || *p == '/' || *p == ':')
            b = p + 1;
    return b;
}

u32 hex_digit(char c)
{
    if (c >= '0' && c <= '9')
        return (u32)(c - '0');
    c |= 0x20;
    return c >= 'a' && c <= 'f' ? (u32)(c - 'a') + 10 : 99;
}

struct out { char *buf; u32 size, len; };

static void put(struct out *o, char c)
{
    if (o->len + 1 < o->size)
        o->buf[o->len] = c;
    o->len++;
}

static void putnum(struct out *o, u32 v, u32 base, int width, char pad, int neg)
{
    char tmp[12];
    int n = 0;
    do {
        u32 d = v % base;
        tmp[n++] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
        v /= base;
    } while (v);
    if (neg)
        tmp[n++] = '-';
    while (n < width--)
        put(o, pad);
    while (n)
        put(o, tmp[--n]);
}

int snprintf(char *buf, u32 size, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return n;
}

int vsnprintf(char *buf, u32 size, const char *fmt, va_list ap)
{
    struct out o = { buf, size, 0 };
    for (; *fmt; fmt++) {
        if (*fmt != '%') {
            put(&o, *fmt);
            continue;
        }
        fmt++;
        char pad = ' ';
        int width = 0;
        if (*fmt == '0')
            pad = '0', fmt++;
        while (*fmt >= '0' && *fmt <= '9')
            width = width * 10 + (*fmt++ - '0');
        int prec = -1;
        if (*fmt == '.') {
            prec = 0;
            for (fmt++; *fmt >= '0' && *fmt <= '9'; fmt++)
                prec = prec * 10 + (*fmt - '0');
        }
        while (*fmt == 'l' || *fmt == 'h')
            fmt++;
        switch (*fmt) {
        case 'X': {
            u32 at = o.len;
            putnum(&o, va_arg(ap, u32), 16, width, pad, 0);
            for (; at < o.len && at < o.size; at++)
                if (o.buf[at] >= 'a' && o.buf[at] <= 'f')
                    o.buf[at] = (char)(o.buf[at] - 32);
            break;
        }
        case 'i':
        case 'd': {
            s32 v = va_arg(ap, s32);
            putnum(&o, v < 0 ? (u32)-v : (u32)v, 10, width, pad, v < 0);
            break;
        }
        case 'u': putnum(&o, va_arg(ap, u32), 10, width, pad, 0); break;
        case 'x': putnum(&o, va_arg(ap, u32), 16, width, pad, 0); break;
        case 'p': putnum(&o, va_arg(ap, u32), 16, 8, '0', 0); break;
        case 'c': put(&o, (char)va_arg(ap, int)); break;
        case 's': {
            const char *s = va_arg(ap, const char *);
            if (!s)
                s = "(null)";
            while (*s && prec--)
                put(&o, *s++);
            break;
        }
        case '%': put(&o, '%'); break;
        default: put(&o, '?'); break;
        }
    }
    if (size)
        buf[o.len < size ? o.len : size - 1] = 0;
    return (int)o.len;
}
