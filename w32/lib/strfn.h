/* Names compared without case and the small printf, for mini.c and
 * KERNEL32's k32.c, which include this.
 * SPDX-License-Identifier: GPL-2.0-or-later */

static int up(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }

int stricmp_(const char *a, const char *b)
{
    while (*a && up((u8)*a) == up((u8)*b))
        a++, b++;
    return up((u8)*a) - up((u8)*b);
}

/* %s %c %d %i %u %x %X %p, '-' and '0' flags, width, 'l' and 'h' ignored */
int vsnprintf_(char *buf, unsigned size, const char *f, __builtin_va_list ap)
{
    unsigned n = 0;
/* c moves on in the argument also when the buffer is full */
#define PUT(c) do { char c_ = (c); if (n + 1 < size) buf[n] = c_; n++; } while (0)
    for (; *f; f++) {
        if (*f != '%') { PUT(*f); continue; }
        f++;
        char pad = ' ';
        int left = 0;
        unsigned w = 0;
        for (;; f++) {
            if (*f == '-') left = 1;
            else if (*f == '0') pad = '0';
            else break;
        }
        while (*f >= '0' && *f <= '9') w = w * 10 + (unsigned)(*f++ - '0');
        while (*f == 'l' || *f == 'h') f++;
        char tmp[16];
        unsigned t = 0;
        switch (*f) {
        case 's': {
            const char *s = __builtin_va_arg(ap, const char *);
            if (!s) s = "(null)";
            unsigned l = strlen(s);
            if (!left) while (w > l) { PUT(' '); w--; }
            while (*s) PUT(*s++);
            if (left) while (w > l) { PUT(' '); w--; }
            continue;
        }
        case 'c': PUT((char)__builtin_va_arg(ap, int)); continue;
        case 'd': case 'i': case 'u': case 'x': case 'X': case 'p': {
            unsigned v = __builtin_va_arg(ap, unsigned);
            int neg = 0;
            unsigned base = (*f == 'x' || *f == 'X' || *f == 'p') ? 16 : 10;
            if (*f == 'p') { w = 8; pad = '0'; }
            if ((*f == 'd' || *f == 'i') && (int)v < 0) { neg = 1; v = -v; }
            do { unsigned dg = v % base; tmp[t++] = (char)(dg < 10 ? '0' + dg : (*f == 'X' ? 'A' : 'a') + dg - 10); v /= base; } while (v);
            if (neg && pad == '0') { PUT('-'); if (w) w--; }
            else if (neg) tmp[t++] = '-';
            if (!left) while (w > t) { PUT(pad); w--; }
            unsigned k = t;
            while (t) PUT(tmp[--t]);
            if (left) while (w > k) { PUT(' '); w--; }
            continue;
        }
        case 0: f--; continue;
        default: PUT(*f); continue;
        }
    }
    if (size)
        buf[n < size ? n : size - 1] = 0;
    return (int)n;
#undef PUT
}
