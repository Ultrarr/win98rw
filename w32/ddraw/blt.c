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
static void (*row_key8)(BYTE *d, const BYTE *s, unsigned n, DWORD key4);
static void (*row_key16)(BYTE *d, const BYTE *s, unsigned n, DWORD key2);
static void (*row_key32)(BYTE *d, const BYTE *s, unsigned n, DWORD key, DWORD mask);
/* the same into video memory */
static void (*vram_copy)(BYTE *d, const BYTE *s, unsigned n);
static void (*vram_fill)(BYTE *d, DWORD pat, unsigned n);
/* a whole keyed rectangle (MMX; without it key8_c, key16_c, key32_c) */
static void (*vram_keyr)(BYTE *d, int dpitch, const BYTE *s, int spitch, unsigned n, int h, DWORD key, DWORD mask, int kind);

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

static void fill_stosd(BYTE *d, DWORD pat, unsigned n)
{
    while (n && ((unsigned)d & 3)) {
        *d++ = (BYTE)pat;
        pat = pat >> 8 | pat << 24;
        n--;
    }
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
    while ((unsigned)d & 7) {
        *d++ = (BYTE)pat;
        pat = pat >> 8 | pat << 24;
        n--;
    }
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

/* dst = key ? dst : src, 8 bytes at a time; cmp: pcmpeqb/w/d */
#define KEY_MMX(name, cmp, unit, tail)                                          \
static void name(BYTE *d, const BYTE *s, unsigned n, DWORD key4)               \
{                                                                               \
    unsigned q = n >> 3;                                                        \
    if (q) {                                                                    \
        DWORD k[2] = { key4, key4 };                                            \
        __asm__ volatile("movq (%3), %%mm7\n\t"                                 \
                         "1:\n\t"                                               \
                         "movq (%1), %%mm0\n\t"                                 \
                         "movq (%0), %%mm1\n\t"                                 \
                         "movq %%mm0, %%mm2\n\t"                                \
                         cmp " %%mm7, %%mm2\n\t"                                \
                         "pand %%mm2, %%mm1\n\t"                                \
                         "pandn %%mm0, %%mm2\n\t"                               \
                         "por %%mm2, %%mm1\n\t"                                 \
                         "movq %%mm1, (%0)\n\t"                                 \
                         "add $8, %1\n\t"                                       \
                         "add $8, %0\n\t"                                       \
                         "dec %2\n\t"                                           \
                         "jnz 1b\n\t"                                           \
                         "emms"                                                 \
                         : "+r"(d), "+r"(s), "+r"(q) : "r"(k), "m"(k) : "memory", "cc"); \
    }                                                                           \
    if (n & 7)                                                                  \
        tail(d, s, n & 7, key4);                                                \
}
KEY_MMX(key8_mmx, "pcmpeqb", 1, key8_c)
KEY_MMX(key16_mmx, "pcmpeqw", 2, key16_c)

static void key32_mmx(BYTE *d, const BYTE *s, unsigned n, DWORD key, DWORD mask)
{
    unsigned q = n >> 3;
    if (q) {
        DWORD k[4] = { key, key, mask, mask };
        __asm__ volatile("movq (%3), %%mm7\n\t"
                         "movq 8(%3), %%mm6\n\t"
                         "1:\n\t"
                         "movq (%1), %%mm0\n\t"
                         "movq (%0), %%mm1\n\t"
                         "movq %%mm0, %%mm2\n\t"
                         "pand %%mm6, %%mm2\n\t"
                         "pcmpeqd %%mm7, %%mm2\n\t"
                         "pand %%mm2, %%mm1\n\t"
                         "pandn %%mm0, %%mm2\n\t"
                         "por %%mm2, %%mm1\n\t"
                         "movq %%mm1, (%0)\n\t"
                         "add $8, %1\n\t"
                         "add $8, %0\n\t"
                         "dec %2\n\t"
                         "jnz 1b\n\t"
                         "emms"
                         : "+r"(d), "+r"(s), "+r"(q) : "r"(k), "m"(k) : "memory", "cc");
    }
    if (n & 7)
        key32_c(d, s, n & 7, key, mask);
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
    while ((unsigned)d & 7) {
        *d++ = (BYTE)pat;
        pat = pat >> 8 | pat << 24;
        n--;
    }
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
    unsigned q0 = n >> 5, r = n & 31;
    if (!q0 || r) {                     /* row by row, the rest by C */
        for (; h > 0; h--, d += dpitch, s += spitch) {
            if (q0)
                key_mmxv(d, dpitch, s, spitch, q0 << 5, 1, key, mask, kind);
            key_c(kind, d + (q0 << 5), s + (q0 << 5), r, key, mask);
        }
        return;
    }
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
    row_key8 = key8_c;
    row_key16 = key16_c;
    row_key32 = key32_c;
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
        row_key8 = key8_mmx;
        row_key16 = key16_mmx;
        row_key32 = key32_mmx;
    }
#ifndef __MMX__
    else if (is_pentium) {
        cpu_name = "Pentium";
        row_copy = copy_fpu;
    }
#endif
    vram_copy = row_copy;
    vram_fill = row_fill;
    vram_keyr = has_mmx ? key_mmxv : NULL;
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
    void (*k8)(BYTE *, const BYTE *, unsigned, DWORD) = d->vram ? key8_c : row_key8;
    void (*k16)(BYTE *, const BYTE *, unsigned, DWORD) = d->vram ? key16_c : row_key16;
    void (*k32)(BYTE *, const BYTE *, unsigned, DWORD, DWORD) = d->vram ? key32_c : row_key32;
    key &= mask;
    if (n == (unsigned)d->pitch && d->pitch == s->pitch && h > 1) {
        w *= h;
        n *= (unsigned)h;
        h = 1;
    }
    if (d->vram && vram_keyr && h > 0) {
        if (d->bpp == 1) {
            vram_keyr(dp, d->pitch, sp, s->pitch, n, h, (key & 0xFF) * 0x01010101u, mask, 1);
            return;
        }
        if (d->bpp == 2 && (mask & 0xFFFF) == 0xFFFF) {
            vram_keyr(dp, d->pitch, sp, s->pitch, n, h, (key & 0xFFFF) * 0x10001u, mask, 2);
            return;
        }
        if (d->bpp == 4) {
            vram_keyr(dp, d->pitch, sp, s->pitch, n, h, key, mask, 4);
            return;
        }
    }
    for (; h > 0; h--, dp += d->pitch, sp += s->pitch) {
        switch (d->bpp) {
        case 1: k8(dp, sp, n, (key & 0xFF) * 0x01010101u); break;
        case 2:
            if ((mask & 0xFFFF) == 0xFFFF) {
                k16(dp, sp, n, (key & 0xFFFF) * 0x10001u);
                break;
            }
            __attribute__((fallthrough));   /* masked 16 bpp keys are rare */
        case 3:
            for (int x = 0; x < w; x++) {
                DWORD v = get_px(sp + x * d->bpp, d->bpp);
                if ((v & mask) != key)
                    put_px(dp + x * d->bpp, d->bpp, v);
            }
            break;
        default: k32(dp, sp, n, key, mask); break;
        }
    }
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

/* The first sample is half a step into the original destination.
 * Clipping changes where we start, never the step or the mirror axis. */
static void stretch_piece(const struct bsurf *d, const RECT *piece, const RECT *dr,
                          const struct bsurf *s, const RECT *sr, DWORD xstep, DWORD ystep,
                          DWORD fx, const struct color_range *src, const struct color_range *dst, DWORD mask)
{
    int dw = piece->right - piece->left, dh = piece->bottom - piece->top;
    int sw = sr->right - sr->left, sh = sr->bottom - sr->top;
    int b = d->bpp;
    int mirror_x = (fx & DDBLTFX_MIRRORLEFTRIGHT) != 0, mirror_y = (fx & DDBLTFX_MIRRORUPDOWN) != 0;
    DWORD start = xstep / 2 + ((DWORD)piece->left - (DWORD)dr->left) * xstep;
    DWORD fy = ystep / 2 + ((DWORD)piece->top - (DWORD)dr->top) * ystep;
    for (int y = 0; y < dh; y++, fy += ystep) {
        int sy = (int)(fy >> 16);
        if (mirror_y) sy = sh - 1 - sy;
        const BYTE *srow = at(s, sr->left, sr->top + sy);
        BYTE *drow = at(d, piece->left, piece->top + y);
        DWORD fxp = start;
        if (!src && !dst && !mirror_x && b == 1) {
            for (int x = 0; x < dw; x++, fxp += xstep)
                drow[x] = srow[fxp >> 16];
            continue;
        }
        if (!src && !dst && !mirror_x && b == 2) {
            for (int x = 0; x < dw; x++, fxp += xstep)
                ((WORD *)drow)[x] = ((const WORD *)srow)[fxp >> 16];
            continue;
        }
        if (!src && !dst && !mirror_x && b == 4) {
            for (int x = 0; x < dw; x++, fxp += xstep)
                ((DWORD *)drow)[x] = ((const DWORD *)srow)[fxp >> 16];
            continue;
        }
        for (int x = 0; x < dw; x++, fxp += xstep) {
            int sx = (int)(fxp >> 16);
            if (mirror_x) sx = sw - 1 - sx;
            DWORD v = get_px(srow + sx * b, b);
            if (src && (v & mask) - src->low <= src->span)
                continue;
            if (dst && (get_px(drow + x * b, b) & mask) - dst->low > dst->span)
                continue;
            put_px(drow + x * b, b, v);
        }
    }
}

HRESULT blt_general(const struct bsurf *d, const RECT *dr, const struct bsurf *s, const RECT *sr,
                    DWORD fx, struct blt_keys keys, DWORD mask, struct clip_iter *clips)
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
        DWORD xstep = ((DWORD)sw << 16) / dw, ystep = ((DWORD)sh << 16) / dh;
        struct color_range sk = color_range(keys.src, mask), dk = color_range(keys.dst, mask);
        do {
            stretch_piece(d, &piece, dr, &src, &from, xstep, ystep, fx,
                          keys.src ? &sk : NULL, keys.dst ? &dk : NULL, mask);
        } while (clips && clip_next(clips, &piece));
    }
    if (tmp)
        HeapFree(GetProcessHeap(), 0, tmp);
    return DD_OK;
}
