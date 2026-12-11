/* KERNEL32.DLL for win98rw: FormatMessageA.
 *
 * The message comes from a string (FORMAT_MESSAGE_FROM_STRING), from a
 * module's message table (RT_MESSAGETABLE, FORMAT_MESSAGE_FROM_HMODULE)
 * or, for system codes, is "Error N" (there is no system message table).
 * Inserts %1 to %99 take an argument each, as a string or with a printf
 * format between exclamation marks (%1!4.2u!, %2!*s!, %3!S!: flags,
 * width and precision, '*' taking them from the arguments); %0 ends the
 * message, %n is a line break, %r a carriage return, %t a tab, %x any
 * other character x. Line breaks in the text become CR LF. The low byte
 * of the flags is the line width: lines are broken at the last space
 * before it, and FORMAT_MESSAGE_MAX_WIDTH_MASK keeps everything on one
 * line (text line breaks become spaces, only %n breaks). With a va_list
 * the arguments are counted the way Windows counts them, a '*' taking the
 * next argument after the last one used.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"

static int chr_in(const char *set, char c)
{
    for (; *set; set++)
        if (*set == c)
            return c != 0;
    return 0;
}

/* the text being made: grows on the process heap */
struct obuf {
    char *b;
    u32 n, cap;
    int fail;
};

static void ob_put(struct obuf *o, const char *s, u32 n)
{
    if (o->fail)
        return;
    if (o->n + n + 1 > o->cap) {
        u32 cap = (o->n + n + 1) * 2 + 64;
        char *nb = o->b ? HeapReAlloc(GetProcessHeap(), 0, o->b, cap) : HeapAlloc(GetProcessHeap(), 0, cap);
        if (!nb) {
            o->fail = 1;
            return;
        }
        o->b = nb;
        o->cap = cap;
    }
    memcpy(o->b + o->n, s, n);
    o->n += n;
}

static void ob_char(struct obuf *o, char c) { ob_put(o, &c, 1); }

/* the arguments: an array, or a va_list read once, in order */
struct fargs {
    const DWORD_PTR *array;
    va_list *list;
    int last;                   /* arguments used (array) or read (va_list) */
    DWORD_PTR got[100];
};

static DWORD_PTR arg_get(struct fargs *a, int nr)
{
    if (nr == -1)
        nr = a->last + 1;
    if (nr < 1 || nr > 100)
        return 0;
    while (a->last < nr) {
        a->got[a->last] = va_arg(*a->list, DWORD_PTR);
        a->last++;
    }
    return a->got[nr - 1];
}

/* one printf conversion: flags, width, precision, then a number or a
 * string (wide strings through the ANSI code page) */
static void fmt_one(struct obuf *o, const char *flags, int width, int prec, char type, int wide,
                    DWORD_PTR v)
{
    char tmp[600];
    const char *s = tmp;
    u32 len = 0;
    int left = 0, zero = 0, plus = 0, space = 0, alt = 0;
    for (; *flags; flags++)
        switch (*flags) {
        case '-': left = 1; break;
        case '0': zero = 1; break;
        case '+': plus = 1; break;
        case ' ': space = 1; break;
        case '#': alt = 1; break;
        }
    char pre[3] = { 0 };
    if (type == 's' || type == 'S' || type == 'c' || type == 'C') {
        if (type == 'c' || type == 'C') {
            if (wide) {
                WCHAR w = (WCHAR)v;
                int k = WideCharToMultiByte(CP_ACP, 0, &w, 1, tmp, 2, NULL, NULL);
                len = k > 0 ? (u32)k : 0;
            } else {
                tmp[0] = (char)v;
                len = 1;
            }
        } else if (!v) {
            s = "(null)";
            len = 6;
        } else if (wide) {
            int k = WideCharToMultiByte(CP_ACP, 0, (const WCHAR *)v, -1, tmp, sizeof tmp, NULL, NULL);
            len = k > 0 ? (u32)k - 1 : 0;
        } else {
            s = (const char *)v;
            len = (u32)lstrlenA(s);
        }
        if (prec >= 0 && (u32)prec < len)
            len = (u32)prec;
        zero = 0;
    } else {
        /* d i u x X o p */
        u32 x = (u32)v, base = 10;
        int neg = 0;
        if (type == 'd' || type == 'i') {
            if ((int)x < 0) {
                neg = 1;
                x = (u32)(-(int)x);
            }
            pre[0] = neg ? '-' : plus ? '+' : space ? ' ' : 0;
        } else if (type == 'x' || type == 'X' || type == 'p') {
            base = 16;
            if (alt && x)
                pre[0] = '0', pre[1] = type == 'X' ? 'X' : 'x';
        } else if (type == 'o') {
            base = 8;
        }
        if (type == 'p' && prec < 0)
            prec = 8;
        char digits[16];
        int k = 0;
        while (x) {
            u32 d = x % base;
            digits[k++] = (char)(d < 10 ? '0' + d : (type == 'X' || type == 'p' ? 'A' : 'a') + d - 10);
            x /= base;
        }
        if (type == 'o' && alt)
            digits[k++] = '0';
        if (!k && prec != 0)
            digits[k++] = '0';
        int p = prec > k ? prec : k;
        for (int i = 0; i < p - k; i++)
            tmp[len++] = '0';
        while (k)
            tmp[len++] = digits[--k];
        if (prec >= 0)
            zero = 0;
    }
    u32 plen = (u32)lstrlenA(pre);
    int pad = width > (int)(len + plen) ? width - (int)(len + plen) : 0;
    if (!left && !zero)
        while (pad-- > 0)
            ob_char(o, ' ');
    ob_put(o, pre, plen);
    if (!left && zero)
        while (pad-- > 0)
            ob_char(o, '0');
    ob_put(o, s, len);
    if (left)
        while (pad-- > 0)
            ob_char(o, ' ');
}

/* "%nr" or "%nr!format!": p is after the number; returns where the text
 * goes on, NULL for a format that does not parse */
static const char *insert(struct obuf *o, const char *p, int nr, struct fargs *a)
{
    char flags[8] = { 0 };
    int nf = 0, width = -1, prec = -1, stars = 0, wide = 0, half = 0;
    char type = 's';
    const char *q = p;
    if (*q == '!') {
        const char *end = q + 1;
        while (*end && *end != '!')
            end++;
        if (!*end)
            return NULL;
        q++;
        while (*q && *q != '!' && chr_in("-+ #0", *q))
            if (nf < 7)
                flags[nf++] = *q++;
            else
                q++;
        if (*q == '*') {
            stars++;
            width = -2;
            q++;
        } else
            for (width = 0; *q >= '0' && *q <= '9'; q++)
                width = width * 10 + (*q - '0');
        if (*q == '.') {
            q++;
            if (*q == '*') {
                stars++;
                prec = -2;
                q++;
            } else
                for (prec = 0; *q >= '0' && *q <= '9'; q++)
                    prec = prec * 10 + (*q - '0');
        }
        for (;; q++) {
            if (*q == 'l' || *q == 'w')
                wide = 1;
            else if (*q == 'h')
                half = 1;
            else if (*q == 'I' && q[1] == '6' && q[2] == '4')
                q += 2;
            else if (*q != 'I' && *q != 'L')
                break;
        }
        type = *q;
        if (!chr_in("sScCdiuxXop", type) || q + 1 != end)
            return NULL;
        /* in an ANSI message S and C are wide, s and c are wide with l/w */
        if (type == 'S' || type == 'C')
            wide = !half;
        q = end + 1;
    }
    DWORD_PTR v, w = 0, pr = 0;
    if (a->list) {
        arg_get(a, nr - 1);         /* the ones before are read first */
        int at = nr;
        if (stars) {
            w = arg_get(a, at);
            at = -1;
            if (stars == 2)
                pr = arg_get(a, -1);
            a->last--;              /* Windows drops an argument here */
        }
        v = arg_get(a, at);
    } else {
        /* the insert's own argument comes first, then the ones after the
         * last used: in that order they are width, precision and value */
        DWORD_PTR seq[3];
        seq[0] = a->array[nr - 1];
        if (a->last < nr)
            a->last = nr;
        for (int i = 1; i <= stars; i++)
            seq[i] = a->array[a->last++];
        w = seq[0];
        pr = stars == 2 ? seq[1] : 0;
        v = seq[stars];
    }
    if (width == -2) width = (int)w;
    if (prec == -2) prec = (int)(stars == 2 ? pr : w);
    fmt_one(o, flags, width < 0 ? 0 : width, prec, type, wide, v);
    return q;
}

/* the message: text with its escapes and inserts, broken into lines of
 * width w (0: as written, 255: one line) */
static int format(struct obuf *o, const char *f, DWORD w, int ignore, struct fargs *a)
{
    u32 line = 0;                   /* where the current line starts */
    long space = -1;                /* the last space on it */
    for (; *f; f++) {
        switch (*f) {
        case '\r':
            if (f[1] == '\n')
                f++;
            /* fall through */
        case '\n':
            if (!w) {
                ob_put(o, "\r\n", 2);
                line = o->n;
                space = -1;
                break;
            }
            /* fall through */
        case ' ':
            space = (long)o->n;
            ob_char(o, ' ');
            break;
        case '%':
            f++;
            switch (*f) {
            case 0:
                return 0;
            case '0':
                return 1;
            case 't':
                if (!w) {
                    ob_char(o, '\t');
                    break;
                }
                /* fall through */
            case 'n':
                ob_put(o, "\r\n", 2);
                line = o->n;
                space = -1;
                break;
            case 'r':
                ob_char(o, '\r');
                line = o->n;
                space = -1;
                break;
            default:
                if (*f >= '1' && *f <= '9' && !ignore) {
                    int nr = *f++ - '0';
                    if (*f >= '0' && *f <= '9')
                        nr = nr * 10 + (*f++ - '0');
                    if (!a->list && !a->array)
                        return 0;
                    const char *next = insert(o, f, nr, a);
                    if (!next)
                        return 0;
                    f = next - 1;
                } else if (ignore) {
                    ob_put(o, f - 1, 2);
                } else {
                    ob_char(o, *f);
                }
            }
            break;
        default:
            ob_char(o, *f);
        }
        if (o->fail)
            return 0;
        if (w && w != FORMAT_MESSAGE_MAX_WIDTH_MASK && o->n - line >= w) {
            /* break the line at its last space (or here) */
            u32 at = space >= 0 ? (u32)space : o->n, next = space >= 0 ? (u32)space + 1 : o->n;
            while (space >= 0 && at > line && (o->b[at - 1] == ' ' || o->b[at - 1] == '\t'))
                at--;
            char rest[512];
            u32 rn = o->n - next < sizeof rest ? o->n - next : sizeof rest;
            memcpy(rest, o->b + next, rn);
            o->n = at;
            ob_put(o, "\r\n", 2);
            line = o->n;
            ob_put(o, rest, rn);
            space = -1;
        }
    }
    return 1;
}

/* the message with this id in the module's message table (NULL: none);
 * *wide when its entries are Unicode */
static const void *table_message(HMODULE m, DWORD id, int *wide)
{
    HRSRC r = FindResourceA(m, MAKEINTRESOURCEA(1), MAKEINTRESOURCEA(11));   /* RT_MESSAGETABLE */
    HGLOBAL g = r ? LoadResource(m, r) : NULL;
    const u8 *t = g ? LockResource(g) : NULL;
    if (!t)
        return NULL;
    u32 blocks = *(const u32 *)t;
    for (u32 i = 0; i < blocks; i++) {
        const u32 *b = (const u32 *)(t + 4 + i * 12);
        if (id < b[0] || id > b[1])
            continue;
        const u8 *e = t + b[2];
        for (u32 k = b[0]; k < id; k++)
            e += *(const u16 *)e;
        *wide = (*(const u16 *)(e + 2) & 1) != 0;
        return e + 4;
    }
    return NULL;
}

EXPORT DWORD WINAPI FormatMessageA(DWORD flags, LPCVOID src, DWORD id, DWORD lang, LPSTR buf, DWORD n,
                                   va_list *args)
{
    (void)lang;
    char sys[40], *own = NULL;
    const char *f = NULL;
    DWORD width = flags & FORMAT_MESSAGE_MAX_WIDTH_MASK;
    if (flags & FORMAT_MESSAGE_ALLOCATE_BUFFER) {
        if (!buf) {
            SETERR(ERROR_NOT_ENOUGH_MEMORY);
            return 0;
        }
        *(char **)buf = NULL;
    }
    if (!(flags & (FORMAT_MESSAGE_FROM_STRING | FORMAT_MESSAGE_FROM_HMODULE | FORMAT_MESSAGE_FROM_SYSTEM))) {
        SETERR(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (flags & FORMAT_MESSAGE_FROM_STRING) {
        f = src;
        if (!f) {
            SETERR(ERROR_INVALID_PARAMETER);
            return 0;
        }
    } else {
        int wide = 0;
        const void *m = NULL;
        if (flags & FORMAT_MESSAGE_FROM_HMODULE)
            m = table_message(src ? (HMODULE)src : GetModuleHandleA(NULL), id, &wide);
        if (m && wide) {
            int k = WideCharToMultiByte(CP_ACP, 0, m, -1, NULL, 0, NULL, NULL);
            own = k > 0 ? HeapAlloc(GetProcessHeap(), 0, (u32)k) : NULL;
            if (!own) {
                SETERR(ERROR_NOT_ENOUGH_MEMORY);
                return 0;
            }
            WideCharToMultiByte(CP_ACP, 0, m, -1, own, k, NULL, NULL);
            f = own;
        } else if (m) {
            f = m;
        } else if (flags & FORMAT_MESSAGE_FROM_SYSTEM) {
            u32 k = 6, v = id;
            char d[12];
            int nd = 0;
            memcpy(sys, "Error ", 6);
            do d[nd++] = (char)('0' + v % 10); while ((v /= 10));
            while (nd)
                sys[k++] = d[--nd];
            memcpy(sys + k, "\r\n", 3);
            f = sys;
        } else {
            SETERR((flags & FORMAT_MESSAGE_FROM_HMODULE) ? ERROR_MR_MID_NOT_FOUND : ERROR_INVALID_PARAMETER);
            return 0;
        }
    }
    struct obuf o = { 0 };
    struct fargs a;
    a.last = 0;
    a.array = (flags & FORMAT_MESSAGE_ARGUMENT_ARRAY) ? (const DWORD_PTR *)args : NULL;
    a.list = (flags & FORMAT_MESSAGE_ARGUMENT_ARRAY) ? NULL : args;
    int ok = format(&o, f, width, (flags & FORMAT_MESSAGE_IGNORE_INSERTS) != 0, &a);
    if (own)
        HeapFree(GetProcessHeap(), 0, own);
    if (!ok || o.fail) {
        if (o.b)
            HeapFree(GetProcessHeap(), 0, o.b);
        SETERR(o.fail ? ERROR_NOT_ENOUGH_MEMORY : ERROR_INVALID_PARAMETER);
        return 0;
    }
    DWORD len = o.n;
    if (len >= 32767) {             /* the longest message there can be */
        HeapFree(GetProcessHeap(), 0, o.b);
        SETERR(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (!len) {                     /* nothing to give: the buffer stays */
        if (o.b)
            HeapFree(GetProcessHeap(), 0, o.b);
        return 0;
    }
    if (flags & FORMAT_MESSAGE_ALLOCATE_BUFFER) {
        char *out = LocalAlloc(LMEM_FIXED, len + 1 > n ? len + 1 : n);
        if (!out) {
            HeapFree(GetProcessHeap(), 0, o.b);
            SETERR(ERROR_NOT_ENOUGH_MEMORY);
            return 0;
        }
        memcpy(out, o.b, len);
        out[len] = 0;
        *(char **)buf = out;
    } else {
        if (len + 1 > n || !buf) {
            HeapFree(GetProcessHeap(), 0, o.b);
            SETERR(ERROR_INSUFFICIENT_BUFFER);
            return 0;
        }
        memcpy(buf, o.b, len);
        buf[len] = 0;
    }
    HeapFree(GetProcessHeap(), 0, o.b);
    return len;
}
