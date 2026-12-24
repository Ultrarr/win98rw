/* Helpers shared by our USER32 and GDI32, see mini.h.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "mini.h"

/* a dword at a time (REP MOVSD/STOSD), the last 0-3 bytes one by one:
 * four times fewer steps than bytes on every CPU from the 386 on */
void *memcpy(void *d, const void *s, unsigned n)
{
    unsigned a, b, c;
    __asm__ volatile("rep movsl\n\t"
                     "movl %5, %%ecx\n\t"
                     "rep movsb"
                     : "=&D"(a), "=&S"(b), "=&c"(c)
                     : "0"(d), "1"(s), "r"(n & 3), "2"(n >> 2)
                     : "memory");
    return d;
}

void *memset(void *d, int v, unsigned n)
{
    unsigned a, c;
    __asm__ volatile("rep stosl\n\t"
                     "movl %4, %%ecx\n\t"
                     "rep stosb"
                     : "=&D"(a), "=&c"(c)
                     : "0"(d), "1"(n >> 2), "r"(n & 3), "a"((u8)v * 0x01010101u)
                     : "memory");
    return d;
}

void *memmove(void *d, const void *s, unsigned n)
{
    u8 *dp = d;
    const u8 *sp = s;
    if (dp <= sp || dp >= sp + n)
        return memcpy(d, s, n);
    /* from the end, a dword at a time: what a dword is written over has
     * been read already, also when d and s are less than four bytes apart */
    typedef unsigned __attribute__((may_alias, aligned(1))) dw;
    for (; n >= 4; n -= 4)
        *(dw *)(dp + n - 4) = *(const dw *)(sp + n - 4);
    while (n--)
        dp[n] = sp[n];
    return d;
}

int memcmp(const void *a, const void *b, unsigned n)
{
    const u8 *x = a, *y = b;
    unsigned k = n >> 2;
    if (k) {                            /* dwords first: colour tables have 256 */
        __asm__ volatile("repe cmpsl" : "+S"(x), "+D"(y), "+c"(k) : : "cc", "memory");
        x -= 4, y -= 4;                 /* the last one compared, which may differ */
        n -= ((n >> 2) - k - 1) << 2;
    }
    for (; n; n--, x++, y++)
        if (*x != *y)
            return *x - *y;
    return 0;
}

/* four characters at a time: an aligned word is never on two pages */
unsigned strlen(const char *s)
{
    typedef u32 __attribute__((may_alias)) word;
    const char *p = s;
    for (; (u32)p & 3; p++)
        if (!*p)
            return (unsigned)(p - s);
    for (;; p += 4) {
        u32 v = *(const word *)p;
        if ((v - 0x01010101u) & ~v & 0x80808080u)
            break;
    }
    while (*p)
        p++;
    return (unsigned)(p - s);
}

char *strncpy_(char *d, const char *s, unsigned n)
{
    unsigned i = 0;
    if (!n)
        return d;
    for (; s && s[i] && i + 1 < n; i++)
        d[i] = s[i];
    d[i] = 0;
    return d;
}

int strcmp_(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return (u8)*a - (u8)*b;
}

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

int snprintf_(char *b, unsigned n, const char *fmt, ...)
{
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    int r = vsnprintf_(b, n, fmt, ap);
    __builtin_va_end(ap);
    return r;
}

/* our KERNEL32's shared heap (W98RW_SharedHeap): a system DLL's objects
 * are seen by every process. Elsewhere: the process heap. */
static HANDLE heap(void)
{
    static HANDLE h;
    if (!h) {
        HANDLE (WINAPI *sh)(void) = (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_SharedHeap");
        h = sh ? sh() : NULL;
        if (!h)
            h = GetProcessHeap();
    }
    return h;
}

void *mem_alloc(unsigned n)
{
    return HeapAlloc(heap(), HEAP_ZERO_MEMORY, n ? n : 1);
}

void *mem_alloc_raw(unsigned n)
{
    return HeapAlloc(heap(), 0, n ? n : 1);
}

void mem_free(void *p)
{
    if (p)
        HeapFree(heap(), 0, p);
}

/* A table that grows on demand (dyntab.h): our KERNEL32 reserves it in
 * the shared arena (W98RW_TableGrow). Elsewhere (tests on another
 * Windows) it is this process's memory, reserved and committed the same
 * way. */
int dyntab_grow(struct dyntab *t, unsigned n)
{
    static BOOL (WINAPI *grow)(struct dyntab *, DWORD);
    static int looked;
    if (n <= t->cap)
        return 1;
    if (!looked) {
        grow = (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_TableGrow");
        looked = 1;
    }
    if (grow)
        return grow(t, n);
    if (n > t->max)
        return 0;
    if (!t->base && !(t->base = VirtualAlloc(NULL, t->max * t->esize, MEM_RESERVE, PAGE_READWRITE)))
        return 0;
    unsigned want = (n * t->esize + 0xFFF) & ~0xFFFu;
    if (want > t->committed) {
        if (!VirtualAlloc(t->base + t->committed, want - t->committed, MEM_COMMIT, PAGE_READWRITE))
            return 0;
        t->committed = want;
    }
    t->cap = t->committed / t->esize;
    if (t->cap > t->max)
        t->cap = t->max;
    return 1;
}

void dbgout(const char *fmt, ...)
{
    char b[256];
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    vsnprintf_(b, sizeof b, fmt, ap);
    __builtin_va_end(ap);
    /* W98RW_TRACE=2: through KERNEL32, which also puts the line in the
     * kernel log (emulators without the debug port) */
    static int via_k32 = -1;
    if (via_k32 < 0) {
        char t[4];
        DWORD was = GetLastError();     /* the program's */
        via_k32 = GetEnvironmentVariableA("W98RW_TRACE", t, sizeof t) == 1 && t[0] == '2';
        SetLastError(was);
    }
    if (via_k32) {
        OutputDebugStringA(b);
        return;
    }
    for (char *p = b; *p; p++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*p));
}

/* ------------------------------------------------------------ rectangles */

void rc_union(RECT *d, const RECT *a, const RECT *b)
{
    if (rc_empty(a)) { *d = *b; return; }
    if (rc_empty(b)) { *d = *a; return; }
    RECT r;
    r.left = imin(a->left, b->left);
    r.top = imin(a->top, b->top);
    r.right = imax(a->right, b->right);
    r.bottom = imax(a->bottom, b->bottom);
    *d = r;
}

void rl_set(struct rl *l, const RECT *r)
{
    l->n = 0;
    if (r && !rc_empty(r))
        l->r[l->n++] = *r;
}

void rl_and(struct rl *l, const RECT *r)
{
    int k = 0;
    for (int i = 0; i < l->n; i++)
        if (rc_and(&l->r[k], &l->r[i], r))
            k++;
    l->n = k;
}

unsigned rl_lost;

static void rl_push(struct rl *l, int l_, int t, int r, int b)
{
    if (l_ >= r || t >= b)
        return;
    if (l->n < RL_MAX) {
        rc_set(&l->r[l->n++], l_, t, r, b);
        return;
    }
    /* full: grow the last rectangle (draws too much rather than too little
     * is wrong for clipping, so merge into a bounding box only as a last
     * resort) */
    rl_lost++;
    RECT x;
    rc_set(&x, l_, t, r, b);
    rc_union(&l->r[RL_MAX - 1], &l->r[RL_MAX - 1], &x);
}

void rl_sub(struct rl *l, const RECT *c)
{
    if (rc_empty(c))
        return;
    /* most rectangles of a parent with many children miss c: those before
     * the first one that c cuts stay where they are */
    int k = 0;
    while (k < l->n && !rc_meet(&l->r[k], c))
        k++;
    if (k == l->n)
        return;
    struct rl out;
    out.n = k;
    for (int i = k; i < l->n; i++) {
        const RECT a = l->r[i];
        RECT x;
        if (!rc_meet(&a, c)) {
            rl_push(&out, a.left, a.top, a.right, a.bottom);
            continue;
        }
        rc_and(&x, &a, c);
        rl_push(&out, a.left, a.top, a.right, x.top);           /* above */
        rl_push(&out, a.left, x.bottom, a.right, a.bottom);     /* below */
        rl_push(&out, a.left, x.top, x.left, x.bottom);         /* left */
        rl_push(&out, x.right, x.top, a.right, x.bottom);       /* right */
    }
    l->n = out.n;
    memcpy(l->r + k, out.r + k, (unsigned)(out.n - k) * sizeof(RECT));
}

/* fewer rectangles for the same area: one from first on that has a whole
 * side in common with another becomes one with it */
void rl_merge(struct rl *l, int first)
{
    for (int i = first; i < l->n; i++)
        for (int j = 0; j < l->n; j++) {
            RECT *a = &l->r[i];
            const RECT *b = &l->r[j];
            if (a->left == b->left && a->right == b->right) {
                if (a->bottom == b->top)
                    a->bottom = b->bottom;
                else if (a->top == b->bottom)
                    a->top = b->top;
                else
                    continue;
            } else if (a->top == b->top && a->bottom == b->bottom) {
                if (a->right == b->left)
                    a->right = b->right;
                else if (a->left == b->right)
                    a->left = b->left;
                else
                    continue;
            } else
                continue;
            int last = --l->n;          /* j goes; those before first stay before it */
            if (j < first) {
                l->r[j] = l->r[--first];
                if (first != last)
                    l->r[first] = l->r[last];
                j = first;
            } else
                l->r[j] = l->r[last];
            if (i == last)
                i = j;
            j = -1;
        }
}

void rl_and_rl(struct rl *l, const struct rl *m)
{
    struct rl out;
    out.n = 0;
    for (int i = 0; i < l->n; i++)
        for (int j = 0; j < m->n; j++) {
            RECT x;
            if (rc_and(&x, &l->r[i], &m->r[j]))
                rl_push(&out, x.left, x.top, x.right, x.bottom);
        }
    rl_copy(l, &out);
}

void rl_add(struct rl *l, const struct rl *m)
{
    for (int j = 0; j < m->n; j++) {
        struct rl piece;
        rl_set(&piece, &m->r[j]);
        for (int i = 0; i < l->n; i++)
            if (rc_meet(&m->r[j], &l->r[i]))    /* most do not */
                rl_sub(&piece, &l->r[i]);
        for (int i = 0; i < piece.n; i++)
            rl_push(l, piece.r[i].left, piece.r[i].top, piece.r[i].right, piece.r[i].bottom);
    }
}

void rl_off(struct rl *l, int dx, int dy)
{
    for (int i = 0; i < l->n; i++)
        rc_off(&l->r[i], dx, dy);
}

void rl_box(const struct rl *l, RECT *box)
{
    rc_set(box, 0, 0, 0, 0);
    for (int i = 0; i < l->n; i++)
        rc_union(box, box, &l->r[i]);
}

int rl_hit(const struct rl *l, int x, int y)
{
    for (int i = 0; i < l->n; i++)
        if (rc_in(&l->r[i], x, y))
            return 1;
    return 0;
}
