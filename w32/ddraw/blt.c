/* DDRAW.DLL for win98rw: the HEL's blitters.
 *
 * Rows are copied and filled by functions chosen once, when the DLL loads,
 * for the CPU: rep movsd/stosd on the 486, 64-bit x87 moves (fild/fistp
 * qword) on the Pentium, where they halve the bus cycles to the frame
 * buffer, and MMX movq on the Pentium MMX, Pentium II/III and the Crusoe.
 * Source colour keys on system memory destinations use MMX compares
 * (pcmpeq + pand/pandn/por, 8 bytes at a time); into video memory, where
 * reading is slow, the keyed copy only writes the pixels it keeps: with
 * MMX it tests 32 source bytes at once and writes them with four movq
 * when none is the key, which is all a sprite's inside.
 * On the Pentium III and Pentium M (CPUID SSE) the copies and fills into
 * video memory use the SSE additions that work on MMX registers and need
 * no operating system support for the XMM state: prefetchnta for the
 * source and movntq (non-temporal stores that go to the bus as whole
 * write-combined lines instead of through the cache). sfence ends each run.
 * No code is generated at run time (the Crusoe retranslates it at a high
 * cost; docs/directx/plan.md).
 * The Pentium MMX and Pentium II builds (Makefile CPU=pmmx|p2) only start
 * on a CPU with MMX, so they leave out the x87 copy; W98RW_DDCPU=pentium
 * then picks the 486 loops.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
/* the blitters are the hot path: full optimisation here, the rest of
 * DDRAW.DLL is built for size (-Os, Makefile) */
#pragma GCC optimize("O2")
#include "dd.h"

const char *cpu_name = "486";
static int has_mmx, is_pentium, has_sse;

static void (*row_copy)(BYTE *d, const BYTE *s, unsigned n);
static void (*row_fill)(BYTE *d, DWORD pat, unsigned n);       /* pat: 4 bytes repeated */
/* the same into video memory */
static void (*vram_copy)(BYTE *d, const BYTE *s, unsigned n);
static void (*vram_fill)(BYTE *d, DWORD pat, unsigned n);

/* ---------------------------------------------------------------- 486 */

static void copy_movsd(BYTE *d, const BYTE *s, unsigned n)
{
    unsigned a = (0u - (unsigned)d) & 3;
    if (a > n)
        a = n;
    n -= a;
    unsigned q = n >> 2, r = n & 3;
    __asm__ volatile("rep movsb\n\t"
                     "mov %3, %%ecx\n\t"
                     "rep movsl\n\t"
                     "mov %4, %%ecx\n\t"
                     "rep movsb"
                     : "+D"(d), "+S"(s), "+c"(a)
                     : "rm"(q), "rm"(r) : "memory");
}

/* Fills up to an aligned d; pat goes on where that ends. */
static inline void fill_align(BYTE **d, DWORD *pat, unsigned *n, unsigned mask)
{
    while (*n && ((unsigned)*d & mask)) {
        *(*d)++ = (BYTE)*pat;
        *pat = *pat >> 8 | *pat << 24;
        --*n;
    }
}

static void fill_stosd(BYTE *d, DWORD pat, unsigned n)
{
    fill_align(&d, &pat, &n, 3);
    unsigned q = n >> 2;
    __asm__ volatile("rep stosl" : "+D"(d), "+c"(q) : "a"(pat) : "memory");
    n &= 3;
    while (n--) {
        *d++ = (BYTE)pat;
        pat >>= 8;
    }
}

/* any byte of x zero (the classic bit trick) */
static inline DWORD has_zero(DWORD x) { return (x - 0x01010101u) & ~x & 0x80808080u; }

static void key8_c(BYTE *d, const BYTE *s, unsigned n, DWORD key4)
{
    BYTE key = (BYTE)key4;
    while (n && ((unsigned)s & 3)) {
        if (*s != key) *d = *s;
        d++, s++, n--;
    }
    for (; n >= 4; n -= 4, d += 4, s += 4) {
        DWORD v = *(const DWORD *)s;
        if (!has_zero(v ^ key4)) {
            *(DWORD *)d = v;            /* no transparent pixel */
        } else if (v != key4) {
            if (s[0] != key) d[0] = s[0];
            if (s[1] != key) d[1] = s[1];
            if (s[2] != key) d[2] = s[2];
            if (s[3] != key) d[3] = s[3];
        }
    }
    while (n--) {
        if (*s != key) *d = *s;
        d++, s++;
    }
}

static void key16_c(BYTE *d0, const BYTE *s0, unsigned n, DWORD key2)
{
    WORD *d = (WORD *)d0;
    const WORD *s = (const WORD *)s0;
    WORD key = (WORD)key2;
    unsigned px = n / 2;
    if (px && ((unsigned)s & 2)) {
        if (*s != key) *d = *s;
        d++, s++, px--;
    }
    for (; px >= 2; px -= 2, d += 2, s += 2) {
        DWORD v = *(const DWORD *)s;
        if ((WORD)v != key && (WORD)(v >> 16) != key)
            *(DWORD *)d = v;
        else if (v != key2) {
            if ((WORD)v != key) d[0] = (WORD)v;
            if ((WORD)(v >> 16) != key) d[1] = (WORD)(v >> 16);
        }
    }
    if (px && *s != key)
        *d = *s;
}

static void key32_c(BYTE *d0, const BYTE *s0, unsigned n, DWORD key, DWORD mask)
{
    DWORD *d = (DWORD *)d0;
    const DWORD *s = (const DWORD *)s0;
    for (unsigned px = n / 4; px; px--, d++, s++)
        if ((*s & mask) != key)
            *d = *s;
}

#ifndef __MMX__     /* the 486 build: also for the Pentium without MMX */
/* ------------------------------------------------------------ Pentium */

/* 64-bit moves through the x87: fild/fistp of a qword is exact */
static void copy_fpu(BYTE *d, const BYTE *s, unsigned n)
{
    if (n < 64) {
        copy_movsd(d, s, n);
        return;
    }
    unsigned a = (0u - (unsigned)d) & 7;
    copy_movsd(d, s, a);
    d += a; s += a; n -= a;
    unsigned blocks = n >> 5;
    __asm__ volatile("1:\n\t"
                     "fildq (%1)\n\t"
                     "fildq 8(%1)\n\t"
                     "fildq 16(%1)\n\t"
                     "fildq 24(%1)\n\t"
                     "fistpq 24(%0)\n\t"
                     "fistpq 16(%0)\n\t"
                     "fistpq 8(%0)\n\t"
                     "fistpq (%0)\n\t"
                     "add $32, %1\n\t"
                     "add $32, %0\n\t"
                     "dec %2\n\t"
                     "jnz 1b"
                     : "+r"(d), "+r"(s), "+r"(blocks) : : "memory", "cc");
    copy_movsd(d, s, n & 31);
}
#endif

/* ---------------------------------------------------------------- MMX */

static void copy_mmx(BYTE *d, const BYTE *s, unsigned n)
{
    if (n < 64) {
        copy_movsd(d, s, n);
        return;
    }
    unsigned a = (0u - (unsigned)d) & 7;
    copy_movsd(d, s, a);
    d += a; s += a; n -= a;
    unsigned blocks = n >> 5;
    __asm__ volatile("1:\n\t"
                     "movq (%1), %%mm0\n\t"
                     "movq 8(%1), %%mm1\n\t"
                     "movq 16(%1), %%mm2\n\t"
                     "movq 24(%1), %%mm3\n\t"
                     "movq %%mm0, (%0)\n\t"
                     "movq %%mm1, 8(%0)\n\t"
                     "movq %%mm2, 16(%0)\n\t"
                     "movq %%mm3, 24(%0)\n\t"
                     "add $32, %1\n\t"
                     "add $32, %0\n\t"
                     "dec %2\n\t"
                     "jnz 1b\n\t"
                     "emms"
                     : "+r"(d), "+r"(s), "+r"(blocks) : : "memory", "cc");
    copy_movsd(d, s, n & 31);
}

static void fill_mmx(BYTE *d, DWORD pat, unsigned n)
{
    if (n < 64) {
        fill_stosd(d, pat, n);
        return;
    }
    fill_align(&d, &pat, &n, 7);
    DWORD two[2] = { pat, pat };
    unsigned blocks = n >> 5;
    __asm__ volatile("movq (%3), %%mm0\n\t"
                     "1:\n\t"
                     "movq %%mm0, (%0)\n\t"
                     "movq %%mm0, 8(%0)\n\t"
                     "movq %%mm0, 16(%0)\n\t"
                     "movq %%mm0, 24(%0)\n\t"
                     "add $32, %0\n\t"
                     "dec %1\n\t"
                     "jnz 1b\n\t"
                     "emms"
                     : "+r"(d), "+r"(blocks) : "m"(two), "r"(two) : "memory", "cc");
    fill_stosd(d, pat, n & 31);
}

/* System memory: merge eight bytes at a time without leaving MMX
 * between rows. The caller handles any short tail in a separate pass. */
static void key_mmx(BYTE *d, int dpitch, const BYTE *s, int spitch, unsigned n, int h, DWORD key, DWORD mask, int kind)
{
    DWORD k[4] = { key, key, mask, mask };
    int dskip = dpitch - (int)n, sskip = spitch - (int)n;
    unsigned blocks = n >> 3, left;
#define KEY_MMX(compare)                                                        \
    __asm__ volatile("movq %4, %%mm7\n\t"                                       \
                     "movq %5, %%mm6\n\t"                                       \
                     "1:\n\t"                                                   \
                     "mov %6, %2\n\t"                                           \
                     "2:\n\t"                                                   \
                     "movq (%1), %%mm0\n\t"                                     \
                     "movq (%0), %%mm1\n\t"                                     \
                     "movq %%mm0, %%mm2\n\t"                                    \
                     compare " %%mm7, %%mm2\n\t"                                \
                     "pand %%mm2, %%mm1\n\t"                                    \
                     "pandn %%mm0, %%mm2\n\t"                                   \
                     "por %%mm2, %%mm1\n\t"                                     \
                     "movq %%mm1, (%0)\n\t"                                     \
                     "add $8, %1\n\t"                                           \
                     "add $8, %0\n\t"                                           \
                     "dec %2\n\t"                                               \
                     "jnz 2b\n\t"                                               \
                     "add %7, %0\n\t"                                           \
                     "add %8, %1\n\t"                                           \
                     "dec %3\n\t"                                               \
                     "jnz 1b\n\t"                                               \
                     "emms"                                                     \
                     : "+&r"(d), "+&r"(s), "=&r"(left), "+&r"(h)                \
                     : "m"(k[0]), "m"(k[2]), "m"(blocks), "m"(dskip), "m"(sskip), "m"(k) \
                     : "memory", "cc")
    if (kind == 1)
        KEY_MMX("pcmpeqb");
    else if (kind == 2)
        KEY_MMX("pcmpeqw");
    else
        KEY_MMX("pand %%mm6, %%mm2\n\tpcmpeqd");
#undef KEY_MMX
}

/* ---------------------------------------------------------------- SSE */

static void copy_sse(BYTE *d, const BYTE *s, unsigned n)
{
    if (n < 128) {
        copy_mmx(d, s, n);
        return;
    }
    unsigned a = (0u - (unsigned)d) & 7;
    copy_movsd(d, s, a);
    d += a; s += a; n -= a;
    unsigned blocks = n >> 6;
    __asm__ volatile("1:\n\t"
                     "prefetchnta 256(%1)\n\t"
                     "movq (%1), %%mm0\n\t"
                     "movq 8(%1), %%mm1\n\t"
                     "movq 16(%1), %%mm2\n\t"
                     "movq 24(%1), %%mm3\n\t"
                     "movq 32(%1), %%mm4\n\t"
                     "movq 40(%1), %%mm5\n\t"
                     "movq 48(%1), %%mm6\n\t"
                     "movq 56(%1), %%mm7\n\t"
                     "movntq %%mm0, (%0)\n\t"
                     "movntq %%mm1, 8(%0)\n\t"
                     "movntq %%mm2, 16(%0)\n\t"
                     "movntq %%mm3, 24(%0)\n\t"
                     "movntq %%mm4, 32(%0)\n\t"
                     "movntq %%mm5, 40(%0)\n\t"
                     "movntq %%mm6, 48(%0)\n\t"
                     "movntq %%mm7, 56(%0)\n\t"
                     "add $64, %1\n\t"
                     "add $64, %0\n\t"
                     "dec %2\n\t"
                     "jnz 1b\n\t"
                     "sfence\n\t"
                     "emms"
                     : "+r"(d), "+r"(s), "+r"(blocks) : : "memory", "cc");
    copy_movsd(d, s, n & 63);
}

static void fill_sse(BYTE *d, DWORD pat, unsigned n)
{
    if (n < 128) {
        fill_mmx(d, pat, n);
        return;
    }
    fill_align(&d, &pat, &n, 7);
    DWORD two[2] = { pat, pat };
    unsigned blocks = n >> 5;
    __asm__ volatile("movq (%3), %%mm0\n\t"
                     "1:\n\t"
                     "movntq %%mm0, (%0)\n\t"
                     "movntq %%mm0, 8(%0)\n\t"
                     "movntq %%mm0, 16(%0)\n\t"
                     "movntq %%mm0, 24(%0)\n\t"
                     "add $32, %0\n\t"
                     "dec %1\n\t"
                     "jnz 1b\n\t"
                     "sfence\n\t"
                     "emms"
                     : "+r"(d), "+r"(blocks) : "m"(two), "r"(two) : "memory", "cc");
    fill_stosd(d, pat, n & 31);
}

/* keyed copies into video memory with MMX, a whole rectangle per call.
 * 32 source bytes are compared with the key at once (MMX) and the four
 * compare results packed into one 32-bit mask: packsswb turns a word of
 * two equal bytes 0 or -1 into that byte and anything else into neither,
 * so the mask is 0 only if no pixel is the key and -1 only if all are.
 * All kept: four 8-byte stores; all transparent: nothing; mixed: those 32
 * bytes by the C loop. The frame buffer is never read. The loop runs over
 * the rows too, so a small sprite costs one call. */
#define KEY_MMXV_EQ(x, t, cmp) "movq %%" x ", %%" t "\n\t" cmp " %%mm7, %%" t "\n\t"
#define KEY_MMXV_EQM(x, t, cmp) "movq %%" x ", %%" t "\n\tpand 8(%5), %%" t "\n\t" cmp " %%mm7, %%" t "\n\t"
#define KEY_MMXV(name, eq, cmp, pack)                                           \
static void name(BYTE **dp, const BYTE **sp, unsigned *qp, unsigned *hp, unsigned q0, \
                 int dskip, int sskip, const DWORD *k)                          \
{                                                                               \
    DWORD m;                                                                    \
    __asm__ volatile("movq (%5), %%mm7\n\t"                                     \
                     "1:\n\t"                                                   \
                     "movq (%1), %%mm0\n\t"                                     \
                     "movq 8(%1), %%mm1\n\t"                                    \
                     "movq 16(%1), %%mm2\n\t"                                   \
                     "movq 24(%1), %%mm3\n\t"                                   \
                     eq("mm0", "mm4", cmp)                                                       \
                     eq("mm1", "mm6", cmp)                                                       \
                     pack " %%mm6, %%mm4\n\t"                                   \
                     eq("mm2", "mm6", cmp)                                                       \
                     eq("mm3", "mm5", cmp)                                                       \
                     pack " %%mm5, %%mm6\n\t"                                   \
                     "packsswb %%mm6, %%mm4\n\t"                                \
                     "packsswb %%mm4, %%mm4\n\t"                                \
                     "movd %%mm4, %4\n\t"                                       \
                     "test %4, %4\n\t"                                          \
                     "jnz 2f\n\t"                                               \
                     "movq %%mm0, (%0)\n\t"                                     \
                     "movq %%mm1, 8(%0)\n\t"                                    \
                     "movq %%mm2, 16(%0)\n\t"                                   \
                     "movq %%mm3, 24(%0)\n\t"                                   \
                     "3:\n\t"                                                   \
                     "add $32, %1\n\t"                                          \
                     "add $32, %0\n\t"                                          \
                     "dec %2\n\t"                                               \
                     "jnz 1b\n\t"                                               \
                     "add %7, %0\n\t"                                           \
                     "add %8, %1\n\t"                                           \
                     "mov %6, %2\n\t"                                           \
                     "decl %3\n\t"                                              \
                     "jnz 1b\n\t"                                               \
                     "jmp 4f\n\t"                                               \
                     "2:\n\t"                                                   \
                     "inc %4\n\t"                                               \
                     "jz 3b\n\t"                                                \
                     "4:\n\t"                                                   \
                     "emms"                                                     \
                     : "+r"(*dp), "+r"(*sp), "+r"(*qp), "+m"(*hp), "=&r"(m)     \
                     : "r"(k), "m"(q0), "m"(dskip), "m"(sskip), "m"(*(const DWORD (*)[4])k) \
                     : "memory", "cc");                                         \
}
KEY_MMXV(keyr8_mmx, KEY_MMXV_EQ, "pcmpeqb", "packsswb")
KEY_MMXV(keyr16_mmx, KEY_MMXV_EQ, "pcmpeqw", "packsswb")
KEY_MMXV(keyr32_mmx, KEY_MMXV_EQM, "pcmpeqd", "packssdw")

static void key_c(int kind, BYTE *d, const BYTE *s, unsigned n, DWORD key, DWORD mask)
{
    if (kind == 1) key8_c(d, s, n, key);
    else if (kind == 2) key16_c(d, s, n, key);
    else key32_c(d, s, n, key, mask);
}

static void key_mmxv(BYTE *d, int dpitch, const BYTE *s, int spitch, unsigned n, int h, DWORD key, DWORD mask, int kind)
{
    DWORD k[4] = { key, key, mask, mask };
    void (*rows)(BYTE **, const BYTE **, unsigned *, unsigned *, unsigned, int, int, const DWORD *) =
        kind == 1 ? keyr8_mmx : kind == 2 ? keyr16_mmx : keyr32_mmx;
    unsigned q0 = n >> 5;
    int dskip = dpitch - (int)n, sskip = spitch - (int)n;
    unsigned q = q0, rows_left = (unsigned)h;
    for (;;) {
        rows(&d, &s, &q, &rows_left, q0, dskip, sskip, k);
        if (!rows_left)
            break;
        key_c(kind, d, s, 32, key, mask);   /* a block with both kinds of pixel */
        d += 32, s += 32;
        if (!--q) {
            d += dskip, s += sskip;
            q = q0;
            if (!--rows_left)
                break;
        }
    }
}

/* ------------------------------------------------------- CPU and setup */

static int cpuid_ok(void)
{
    DWORD a, b;
    __asm__ volatile("pushfl\n\t"
                     "pop %0\n\t"
                     "mov %0, %1\n\t"
                     "xor $0x200000, %0\n\t"
                     "push %0\n\t"
                     "popfl\n\t"
                     "pushfl\n\t"
                     "pop %0\n\t"
                     "push %1\n\t"
                     "popfl"
                     : "=&r"(a), "=&r"(b) : : "cc");
    return ((a ^ b) & 0x200000) != 0;
}

void blt_init(void)
{
    row_copy = copy_movsd;
    row_fill = fill_stosd;
    char env[16];
    DWORD force = GetEnvironmentVariableA("W98RW_DDCPU", env, sizeof env);  /* 486, pentium, mmx: for tests */
    if (cpuid_ok()) {
        DWORD a = 1, b, c, d;
        __asm__ volatile("cpuid" : "+a"(a), "=b"(b), "=c"(c), "=d"(d));
        int family = (a >> 8) & 15;
        is_pentium = family >= 5 && (d & 1);
        has_mmx = (d >> 23) & 1;
        has_sse = has_mmx && ((d >> 25) & 1);
    }
    if (force && force < sizeof env) {
        if (!stricmp_(env, "486")) is_pentium = has_mmx = has_sse = 0;
        else if (!stricmp_(env, "pentium")) has_mmx = has_sse = 0;
        else if (!stricmp_(env, "mmx")) has_sse = 0;
    }
    if (has_mmx) {
        cpu_name = "MMX";
        row_copy = copy_mmx;
        row_fill = fill_mmx;
    }
#ifndef __MMX__
    else if (is_pentium) {
        cpu_name = "Pentium";
        row_copy = copy_fpu;
    }
#endif
    vram_copy = row_copy;
    vram_fill = row_fill;
    if (has_sse) {
        cpu_name = "SSE";
        vram_copy = copy_sse;
        vram_fill = fill_sse;
    }
}

/* ------------------------------------------------------------ the blits */

static inline BYTE *at(const struct bsurf *b, int x, int y) { return b->bits + y * b->pitch + x * b->bpp; }

void blt_fill(const struct bsurf *d, int x, int y, int w, int h, DWORD c)
{
    unsigned n = (unsigned)(w * d->bpp);
    BYTE *p = at(d, x, y);
    void (*fill)(BYTE *, DWORD, unsigned) = d->vram ? vram_fill : row_fill;
    if (n == (unsigned)d->pitch && h > 1) {
        n *= (unsigned)h;                      /* adjacent rows, no padding */
        h = 1;
    }
    if (d->bpp == 3) {
        BYTE b0 = (BYTE)c, b1 = (BYTE)(c >> 8), b2 = (BYTE)(c >> 16);
        if (b0 == b1 && b1 == b2) {
            for (; h > 0; h--, p += d->pitch)
                fill(p, b0 * 0x01010101u, n);
            return;
        }
        for (; h > 0; h--, p += d->pitch)
            for (BYTE *q = p, *e = p + n; q < e; q += 3)
                q[0] = b0, q[1] = b1, q[2] = b2;
        return;
    }
    DWORD pat = d->bpp == 1 ? (c & 0xFF) * 0x01010101u : d->bpp == 2 ? (c & 0xFFFF) * 0x10001u : c;
    for (; h > 0; h--, p += d->pitch)
        fill(p, pat, n);
}

void blt_copy(const struct bsurf *d, int dx, int dy, const struct bsurf *s, int sx, int sy, int w, int h)
{
    unsigned n = (unsigned)(w * d->bpp);
    BYTE *dp = at(d, dx, dy);
    const BYTE *sp = at(s, sx, sy);
    void (*copy)(BYTE *, const BYTE *, unsigned) = d->vram ? vram_copy : row_copy;
    if (d->bits == s->bits) {
        if (dy == sy && dx == sx && d->pitch == s->pitch)
            return;
        if (dy > sy && dy < sy + h) {
            /* Scroll down from the bottom. Each row is disjoint, so it
             * can still use the selected CPU copy loop. */
            dp += (h - 1) * d->pitch;
            sp += (h - 1) * s->pitch;
            for (; h > 0; h--, dp -= d->pitch, sp -= s->pitch)
                copy(dp, sp, n);
            return;
        }
        if (dy == sy && dx > sx && dx < sx + w) {
            for (; h > 0; h--, dp += d->pitch, sp += s->pitch)
                memmove(dp, sp, n);
            return;
        }
    }
    if (n == (unsigned)d->pitch && d->pitch == s->pitch) {
        copy(dp, sp, n * (unsigned)h);          /* whole rows: one run */
        return;
    }
    for (; h > 0; h--, dp += d->pitch, sp += s->pitch)
        copy(dp, sp, n);
}

static inline DWORD get_px(const BYTE *p, int bpp)
{
    switch (bpp) {
    case 1: return *p;
    case 2: return *(const WORD *)p;
    case 3: return p[0] | p[1] << 8 | p[2] << 16;
    default: return *(const DWORD *)p;
    }
}

static inline void put_px(BYTE *p, int bpp, DWORD v)
{
    switch (bpp) {
    case 1: *p = (BYTE)v; break;
    case 2: *(WORD *)p = (WORD)v; break;
    case 3: p[0] = (BYTE)v; p[1] = (BYTE)(v >> 8); p[2] = (BYTE)(v >> 16); break;
    default: *(DWORD *)p = v; break;
    }
}

/* keyed copies: into system memory the MMX read-merge-write, into video
 * memory (d->vram) loops that only write the pixels they keep (reading
 * the frame buffer is slow) */
void blt_srckey(const struct bsurf *d, int dx, int dy, const struct bsurf *s, int sx, int sy, int w, int h, DWORD key, DWORD mask)
{
    BYTE *dp = at(d, dx, dy);
    const BYTE *sp = at(s, sx, sy);
    unsigned n = (unsigned)(w * d->bpp);
    key &= mask;
    if (n == (unsigned)d->pitch && d->pitch == s->pitch && h > 1) {
        w *= h;
        n *= (unsigned)h;
        h = 1;
    }
    int b = d->bpp;
    if (b == 3 || (b == 2 && mask != 0xFFFF)) {
        for (; h > 0; h--, dp += d->pitch, sp += s->pitch)
            for (int x = 0; x < w; x++) {
                DWORD v = get_px(sp + x * b, b);
                if ((v & mask) != key)
                    put_px(dp + x * b, b, v);
            }
        return;
    }
    if (b == 1) key *= 0x01010101u;
    if (b == 2) key *= 0x10001u;

    /* The source is stable here (overlap goes to blt_general). Run all
     * complete blocks first, then the right edge without touching padding. */
    unsigned bulk = d->vram ? n & ~31u : n & ~7u;
    if (has_mmx && bulk && h > 0) {
        if (d->vram)
            key_mmxv(dp, d->pitch, sp, s->pitch, bulk, h, key, mask, b);
        else
            key_mmx(dp, d->pitch, sp, s->pitch, bulk, h, key, mask, b);
        if (bulk == n)
            return;
        dp += bulk;
        sp += bulk;
        n -= bulk;
    }
    for (; h > 0; h--, dp += d->pitch, sp += s->pitch)
        key_c(b, dp, sp, n, key, mask);
}

void blt_dstkey(const struct bsurf *d, int dx, int dy, const struct bsurf *s, int sx, int sy, int w, int h, DWORD key, DWORD mask)
{
    BYTE *dp = at(d, dx, dy);
    const BYTE *sp = at(s, sx, sy);
    int b = d->bpp;
    key &= mask;
    for (; h > 0; h--, dp += d->pitch, sp += s->pitch)
        for (int x = 0; x < w; x++)
            if ((get_px(dp + x * b, b) & mask) == key)
                put_px(dp + x * b, b, get_px(sp + x * b, b));
}

/* Double four 16-bit pixels or eight palette indices at a time. Each
 * source row supplies two destination rows without reading video memory
 * back. The caller handles a short tail with the scalar loop. */
#define DOUBLE_ROW(unpack_lo, unpack_hi)                                  \
    __asm__ volatile("1:\n\t"                                             \
                     "movq (%1), %%mm0\n\t"                              \
                     "movq %%mm0, %%mm1\n\t"                             \
                     unpack_lo " %%mm0, %%mm0\n\t"                       \
                     unpack_hi " %%mm1, %%mm1\n\t"                       \
                     "movq %%mm0, (%0)\n\t"                              \
                     "movq %%mm1, 8(%0)\n\t"                             \
                     "movq %%mm0, (%0,%3)\n\t"                           \
                     "movq %%mm1, 8(%0,%3)\n\t"                          \
                     "add $8, %1\n\t"                                     \
                     "add $16, %0\n\t"                                    \
                     "dec %2\n\t"                                         \
                     "jnz 1b\n\t"                                        \
                     "emms"                                               \
                     : "+&r"(dst), "+&r"(src), "+&r"(blocks)              \
                     : "r"(pitch) : "memory", "cc")

static void double_row(BYTE *dst, LONG pitch, const BYTE *src, int bytes, int bpp)
{
    if (has_mmx && bytes >= 8) {
        int blocks = bytes / 8;
        if (bpp == 1)
            DOUBLE_ROW("punpcklbw", "punpckhbw");
        else
            DOUBLE_ROW("punpcklwd", "punpckhwd");
        bytes &= 7;
    }
    if (bpp == 1) {
        for (int i = 0; i < bytes; i++) {
            WORD pair = (WORD)(src[i] * 0x101u);
            ((WORD *)dst)[i] = ((WORD *)(dst + pitch))[i] = pair;
        }
    } else {
        for (int i = 0; i < bytes / 2; i++) {
            DWORD pair = ((const WORD *)src)[i] * 0x10001u;
            ((DWORD *)dst)[i] = ((DWORD *)(dst + pitch))[i] = pair;
        }
    }
}
#undef DOUBLE_ROW

/* Compare packed colours, ignoring any unused high byte. A reversed
 * override keeps the historical single-key behaviour. */
struct color_range { DWORD low, span; };

static struct color_range color_range(const DDCOLORKEY *k, DWORD mask)
{
    DWORD lo = k ? k->dwColorSpaceLowValue & mask : 0;
    DWORD hi = k ? k->dwColorSpaceHighValue & mask : 0;
    struct color_range r = { lo, hi > lo ? hi - lo : 0 };
    return r;
}

/* Windows 98 SE's HEL uses different rounding for rows, columns,
 * keyed pixels and mirrors. For each axis sample (i*src + bias)/dst,
 * where i is relative to the visible rectangle being stretched.
 * See docs/cleanroom/ati-base.md, Software stretch sampling. */
struct stretch_axis {
    DWORD src, dst, bias;
    int reverse, first, repeat;
};

enum sampling { SAMPLE_PLAIN, SAMPLE_KEYED, SAMPLE_EDGE };

static struct stretch_axis stretch_axis(DWORD src, DWORD dst, int vertical, int double_width,
                                        enum sampling rule, DWORD mirror)
{
    struct stretch_axis a = { src, dst, 0, 0, 0, 0 };
    if (rule == SAMPLE_EDGE) {
        a.reverse = (mirror & (vertical ? DDBLTFX_MIRRORUPDOWN : DDBLTFX_MIRRORLEFTRIGHT)) != 0;
    } else if (src > dst) {
        if (rule == SAMPLE_KEYED)
            a.bias = (src / dst / 2) * dst + dst / 2;
        else if (vertical && double_width)
            a.bias = dst / 2;
        else if (vertical)
            a.bias = src - dst / 2 - 1;
        else {
            a.bias = src - dst / 2;
            a.first = 1;                /* first column rounds ties down */
        }
    } else if (vertical)
        a.bias = src / 2;
    else if (rule == SAMPLE_KEYED)
        a.bias = (src - 1) / 2;
    else if (src > 1)
        a.bias = src / 2 - 1;
    return a;
}

static int sample_at(const struct stretch_axis *a, DWORD i)
{
    if (a->reverse)
        i = a->dst - 1 - i;
    if (a->repeat && i)
        i--;
    DWORD bias = a->bias - (a->first && !i);
    /* A clipper can select a short run in a very large destination. */
    if (a->dst > 65535 || a->src > 65535)
        return (int)(((ULONGLONG)i * a->src + bias) / a->dst);
    return (int)((i * a->src + bias) / a->dst);
}

/* SE rounds both clip edges with the same truncated 16.16 step.
 * The source is at most 16384 pixels and offsets are inside the
 * destination, so even step * end fits in a DWORD. A narrow strip
 * whose edges coincide still reads one pixel inside the source. */
static void clip_axis(LONG *lo, LONG *hi, DWORD dst, DWORD start, DWORD end, int reverse)
{
    DWORD size = *hi - *lo;
    DWORD step = (size << 16) / dst;
    DWORD first = (start * step + 0x8000) >> 16;
    DWORD last = (end * step + 0x8000) >> 16;
    if (first == last) {
        if (first == size)
            first--;
        else
            last++;
    }
    LONG origin = *lo;
    *lo = origin + (reverse ? size - last : first);
    *hi = origin + (reverse ? size - first : last);
}

/* Reuse the column indices for all rows. Split wide pieces so the
 * scratch space is bounded and no division is needed in the pixel loop. */
#define STRETCH_COLUMNS 256
static void stretch_piece(const struct bsurf *d, const RECT *piece, const RECT *dr,
                          const struct bsurf *s, const RECT *sr, const struct stretch_axis *xs,
                          const struct stretch_axis *ys, const struct color_range *src,
                          const struct color_range *dst, DWORD mask)
{
    int dw = piece->right - piece->left, dh = piece->bottom - piece->top;
    int b = d->bpp;
    int col[STRETCH_COLUMNS];
    DWORD left = (DWORD)piece->left - (DWORD)dr->left, top = (DWORD)piece->top - (DWORD)dr->top;
    for (int x = 0; x < dw; x++)
        col[x] = sample_at(xs, left + x);
    for (int y = 0; y < dh; y++) {
        int sy = sample_at(ys, top + y);
        const BYTE *srow = at(s, sr->left, sr->top + sy);
        BYTE *drow = at(d, piece->left, piece->top + y);
        if (!src && !dst && b == 1) {
            for (int x = 0; x < dw; x++)
                drow[x] = srow[col[x]];
            continue;
        }
        if (!src && !dst && b == 2) {
            for (int x = 0; x < dw; x++)
                ((WORD *)drow)[x] = ((const WORD *)srow)[col[x]];
            continue;
        }
        if (!src && !dst && b == 4) {
            for (int x = 0; x < dw; x++)
                ((DWORD *)drow)[x] = ((const DWORD *)srow)[col[x]];
            continue;
        }
        for (int x = 0; x < dw; x++) {
            DWORD v = get_px(srow + col[x] * b, b);
            if (src && (v & mask) - src->low <= src->span)
                continue;
            if (dst && (get_px(drow + x * b, b) & mask) - dst->low > dst->span)
                continue;
            put_px(drow + x * b, b, v);
        }
    }
}

HRESULT blt_general(const struct bsurf *d, const RECT *dr, const struct bsurf *s, const RECT *sr,
                    DWORD flags, DWORD fx, struct blt_keys keys, DWORD mask, struct clip_iter *clips)
{
    RECT piece = *dr;
    if (clips && !clip_next(clips, &piece))
        return DD_OK;
    DWORD dw = (DWORD)dr->right - (DWORD)dr->left, dh = (DWORD)dr->bottom - (DWORD)dr->top;
    int sw = sr->right - sr->left, sh = sr->bottom - sr->top;
    if (!dw || !dh || sw <= 0 || sh <= 0)
        return DD_OK;

    /* An earlier piece may overwrite a later piece's source. Take a
     * single snapshot for the whole blit, only if the areas overlap. */
    BYTE *tmp = NULL;
    struct bsurf src = *s;
    RECT from = *sr, overlap;
    if (d->bits == s->bits && (d->pitch != s->pitch || rc_and(&overlap, dr, sr))) {
        int pitch = sw * s->bpp;
        tmp = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)pitch * sh);
        if (!tmp)
            return DDERR_OUTOFMEMORY;
        for (int y = 0; y < sh; y++)
            memcpy(tmp + y * pitch, at(s, sr->left, sr->top + y), (unsigned)pitch);
        src.bits = tmp;
        src.pitch = pitch;
        src.vram = 0;
        rc_set(&from, 0, 0, sw, sh);
    }
    if (!clips && !fx && !keys.src && !keys.dst && (d->bpp == 1 || d->bpp == 2) &&
        dw == 2u * sw && dh == 2u * sh) {
        for (int y = 0; y < sh; y++)
            double_row(at(d, dr->left, dr->top + 2 * y), d->pitch,
                       at(&src, from.left, from.top + y), sw * d->bpp, d->bpp);
    } else {
        int keyed = keys.src || keys.dst;
        int alpha = flags & (DDBLT_ALPHASRC | DDBLT_ALPHADEST |
                             DDBLT_ALPHASRCCONSTOVERRIDE | DDBLT_ALPHADESTCONSTOVERRIDE);
        /* Even an empty DDFX selects leading edges on SE. Alpha flags
         * select plain sampling unless a key is also present. */
        enum sampling rule = ((flags & DDBLT_DDFX) || (alpha && keyed)) ? SAMPLE_EDGE :
                             (keyed || (s->vram && !alpha)) ? SAMPLE_KEYED : SAMPLE_PLAIN;
        struct color_range sk = color_range(keys.src, mask), dk = color_range(keys.dst, mask);
        do {
            /* Project each clip rectangle once, before splitting it into
             * strips. Keep full precision for very large destinations. */
            RECT sample = from, target = *dr;
            if (clips && dw <= 65535 && dh <= 65535) {
                clip_axis(&sample.left, &sample.right, dw, (DWORD)piece.left - dr->left,
                          (DWORD)piece.right - dr->left, fx & DDBLTFX_MIRRORLEFTRIGHT);
                clip_axis(&sample.top, &sample.bottom, dh, (DWORD)piece.top - dr->top,
                          (DWORD)piece.bottom - dr->top, fx & DDBLTFX_MIRRORUPDOWN);
                target = piece;
            }
            DWORD width = (DWORD)target.right - target.left, height = (DWORD)target.bottom - target.top;
            DWORD cols = sample.right - sample.left, rows = sample.bottom - sample.top;
            /* Plain doubled widths keep their own row rule. */
            int twice = width == 2 * cols;
            enum sampling rows_rule = twice && !keyed && rule == SAMPLE_KEYED ? SAMPLE_PLAIN : rule;
            struct stretch_axis xs = stretch_axis(cols, width, 0, 0, rule, fx);
            struct stretch_axis ys = stretch_axis(rows, height, 1, twice, rows_rule, fx);
            /* Plain 16-bit stretches at odd X repeat the first sample. */
            if (rule == SAMPLE_PLAIN && !s->vram && !d->vram && d->bpp == 2 &&
                width != cols && width != 2 * cols && (target.left & 1))
                xs.repeat = 1;
            RECT strip = piece;
            while (strip.left < piece.right) {
                strip.right = piece.right - strip.left > STRETCH_COLUMNS ?
                              strip.left + STRETCH_COLUMNS : piece.right;
                stretch_piece(d, &strip, &target, &src, &sample, &xs, &ys,
                              keys.src ? &sk : NULL, keys.dst ? &dk : NULL, mask);
                strip.left = strip.right;
            }
        } while (clips && clip_next(clips, &piece));
    }
    if (tmp)
        HeapFree(GetProcessHeap(), 0, tmp);
    return DD_OK;
}
