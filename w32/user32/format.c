/* USER32.DLL for win98rw: wsprintf, on narrow and on wide strings.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

enum { ROOM = 1024 - 1 };               /* the most characters of a call, as Windows; then the 0 */

/* One source for both calls, compiled for each: wide says of what out and f
 * are. %s and %c take the same kind, %S and %C the other; h (narrow) or l
 * (wide) before the letter name it. */
static inline __attribute__((always_inline)) int format(void *out, const void *f, va_list ap, int wide)
{
    const u8 *fa = f;
    const WCHAR *fw = f;
    char *oa = out;
    WCHAR *ow = out;
    int o = 0;
    unsigned c;
#define NEXT() (wide ? *fw++ : *fa++)
#define PUT(ch) (wide ? (void)(ow[o++] = (WCHAR)(ch)) : (void)(oa[o++] = (char)(ch)))
#define FILL(ch, times) for (int k_ = (times); k_-- > 0 && o < ROOM;) PUT(ch)
    while (o < ROOM && (c = NEXT()) != 0) {
        if (c != '%') {
            PUT(c);
            continue;
        }
        int left = 0, zero = 0, alt = 0, w = 0, prec = -1, size = 0;
        for (;; ) {
            c = NEXT();
            if (c == '-') left = 1;
            else if (c == '0') zero = 1;
            else if (c == '#') alt = 1;
            else break;
        }
        for (; c >= '0' && c <= '9'; c = NEXT())
            w = w * 10 + (int)c - '0';
        if (c == '.')
            for (prec = 0; (c = NEXT()) >= '0' && c <= '9';)
                prec = prec * 10 + (int)c - '0';
        if (c == 'h' || c == 'l') {
            size = (int)c;
            c = NEXT();
        }
        if (!c)
            break;
        int is_wide = size == 'l' || (size != 'h' && (c >= 'a') == wide);
        char num[40], *s = num + sizeof num;     /* narrow text; the digits of a number from its end */
        const WCHAR *ws = NULL;                  /* or wide text */
        WCHAR one;
        int n = 1, pre = 0;                      /* its length; of that the sign or 0x, before any zeros */
        unsigned v, base = 10;
        switch (c) {
        case 'c': case 'C':
            one = (WCHAR)va_arg(ap, int);
            if (is_wide)
                ws = &one;
            else
                *--s = (char)one;
            zero = 0;
            break;
        case 's': case 'S':
            if (is_wide) {
                ws = va_arg(ap, const WCHAR *);
                ws = ws ? ws : L"(null)";
                n = lstrlenW(ws);
            } else {
                s = va_arg(ap, char *);
                s = s ? s : "(null)";
                n = (int)strlen(s);
            }
            if (prec >= 0)
                n = imin(n, prec);
            zero = 0;
            break;
        case 'p':
            prec = 8;
            alt = zero = 0;
            /* fall through */
        case 'x': case 'X':
            base = 16;
            /* fall through */
        case 'd': case 'i': case 'u':
            v = va_arg(ap, unsigned);
            int neg = (c == 'd' || c == 'i') && (int)v < 0;
            if (neg)
                v = -v;
            prec = imin(prec, 32);
            for (n = 0; v || n < imax(prec, 1); n++, v /= base)
                *--s = "0123456789ABCDEF"[v % base] | (c == 'x' && v % base > 9 ? 0x20 : 0);
            if (neg)
                *--s = '-', pre = 1;
            else if (alt && base == 16)
                *--s = (char)c, *--s = '0', pre = 2;
            n += pre;
            break;
        default:
            *--s = (char)c;
            zero = 0;
            break;
        }
        int pad = w - n;
        if (left) {
            zero = 0;
        } else if (!zero) {
            FILL(' ', pad);
        }
        for (; pre && o < ROOM; pre--, n--)
            PUT(*s++);
        if (zero)
            FILL('0', pad);
        n = imin(n, ROOM - o);
        if (ws && !wide) {
            o += WideCharToMultiByte(CP_ACP, 0, ws, n, oa + o, n, NULL, NULL);
        } else if (!ws && wide) {
            o += MultiByteToWideChar(CP_ACP, 0, s, n, ow + o, n);
        } else {
            for (int k = 0; k < n; k++)
                PUT(ws ? (unsigned)ws[k] : (u8)s[k]);
        }
        if (left)
            FILL(' ', pad);
    }
    if (wide)
        ow[o] = 0;
    else
        oa[o] = 0;
    return o;
}

EXPORT_TURN int WINAPI wvsprintfA(LPSTR out, LPCSTR f, va_list ap)
{
    USER_TURN;
    return format(out, f, ap, 0);
}
EXPORT_TURN int WINAPI wvsprintfW(LPWSTR out, LPCWSTR f, va_list ap)
{
    USER_TURN;
    return format(out, f, ap, 1);
}

EXPORT_TURN int WINAPIV wsprintfA(LPSTR out, LPCSTR f, ...)
{
    USER_TURN;
    va_list ap;
    va_start(ap, f);
    int r = wvsprintfA(out, f, ap);
    va_end(ap);
    return r;
}
EXPORT_TURN int WINAPIV wsprintfW(LPWSTR out, LPCWSTR f, ...)
{
    USER_TURN;
    va_list ap;
    va_start(ap, f);
    int r = wvsprintfW(out, f, ap);
    va_end(ap);
    return r;
}
