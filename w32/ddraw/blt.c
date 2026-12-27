/* DDRAW.DLL for win98rw: the HEL's blitters.
 *
 * Rectangles are copied and filled by functions chosen once, when the DLL
 * loads, for the CPU: rep movsd/stosd on the 486, 64-bit x87 moves
 * (fild/fistp qword) on the Pentium, where they halve the bus cycles to the
 * frame buffer, and MMX movq on the Pentium MMX, Pentium II/III and the
 * Crusoe. Most of what games copy is small, so the loop over the rows is
 * inside them, and the ends of a row are one unaligned move each, which may
 * overlap the aligned middle, instead of a loop over single bytes.
 * Source colour keys on system memory destinations use MMX compares
 * (pcmpeq + pand/pandn/por, 8 bytes at a time); into video memory, where
 * reading is slow, the keyed copy only writes the pixels it keeps: with
 * MMX it tests 32 source bytes at once and writes them with four movq
 * when none is the key, which is all a sprite's inside.
 * In the Pentium II build, on the Pentium III and Pentium M (CPUID SSE),
 * the copies and fills into video memory use the SSE additions that work on
 * MMX registers and need no operating system support for the XMM state:
 * prefetchnta for the source and movntq (non-temporal stores that go to the
 * bus as whole write-combined lines instead of through the cache). sfence
 * ends each run.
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
static int has_mmx, is_pentium;

typedef void rect_copy_fn(BYTE *d, int dpitch, const BYTE *s, int spitch, unsigned n, int h);
typedef void rect_fill_fn(BYTE *d, int dpitch, DWORD pat, unsigned n, int h);   /* pat: 4 bytes repeated */
static rect_copy_fn *rect_copy, *vram_copy;     /* n bytes of h > 0 rows; vram: into video memory */
static rect_fill_fn *rect_fill, *vram_fill;

/* ---------------------------------------------------------------- 486 */

#if !defined __MMX__ || defined __i686__        /* what the x87 and SSE copies leave over */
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
#endif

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

/* Rows of up to 15 bytes, too short for the start-up cost of a rep: the first
 * and the last four bytes, and the aligned doublewords between them. */
static void small_copy(BYTE *d, int dpitch, const BYTE *s, int spitch, unsigned n, int h)
{
    if (n < 4) {
        for (; h > 0; h--, d += dpitch, s += spitch) {
            BYTE first = s[0], last = s[n - 1];
            if (n == 3)
                d[1] = s[1];
            d[0] = first;
            d[n - 1] = last;
        }
        return;
    }
    if (n == 4) {
        for (; h > 0; h--, d += dpitch, s += spitch)
            *(DWORD *)d = *(const DWORD *)s;
        return;
    }
    for (; h > 0; h--, d += dpitch, s += spitch) {
        int i = 4 - (int)((unsigned)d & 3), end = (int)n - 4;
        DWORD last = *(const DWORD *)(s + end);
        *(DWORD *)d = *(const DWORD *)s;
        for (; i < end; i += 4)
            *(DWORD *)(d + i) = *(const DWORD *)(s + i);
        *(DWORD *)(d + end) = last;
    }
}

static void rect_copy_486(BYTE *d, int dpitch, const BYTE *s, int spitch, unsigned n, int h)
{
    if (n < 16) {
        if (n)
            small_copy(d, dpitch, s, spitch, n, h);
        return;
    }
    if (!(((unsigned)d | (unsigned)dpitch | n) & 3)) {
        /* whole doublewords, as most sprites and tiles are */
        int dskip = dpitch - (int)n, sskip = spitch - (int)n;
        for (; h > 0; h--, d += dskip, s += sskip) {
            unsigned q = n >> 2;
            __asm__ volatile("rep movsl" : "+D"(d), "+S"(s), "+c"(q) : : "memory");
        }
        return;
    }
    for (; h > 0; h--, d += dpitch, s += spitch) {
        unsigned a = 4 - ((unsigned)d & 3), q = (n - a - 1) >> 2;
        DWORD last = *(const DWORD *)(s + n - 4);
        BYTE *to = d + a;
        const BYTE *from = s + a;
        *(DWORD *)d = *(const DWORD *)s;
        __asm__ volatile("rep movsl" : "+D"(to), "+S"(from), "+c"(q) : : "memory");
        *(DWORD *)(d + n - 4) = last;
    }
}

/* The same for one colour. The pattern has to be in phase with every
 * doubleword of the row: d and the pitch are multiples of the pixel. */
static void rect_fill_486(BYTE *d, int dpitch, DWORD pat, unsigned n, int h)
{
    if (n < 4 || n >= 32) {
        for (; h > 0; h--, d += dpitch)
            fill_stosd(d, pat, n);
        return;
    }
    for (; h > 0; h--, d += dpitch) {
        BYTE *p = d, *end = d + n - 4;
        for (*(DWORD *)p = pat, p += 4 - ((unsigned)p & 3); p < end; p += 4)
            *(DWORD *)p = pat;
        *(DWORD *)end = pat;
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

static void rect_copy_fpu(BYTE *d, int dpitch, const BYTE *s, int spitch, unsigned n, int h)
{
    if (n < 64) {
        rect_copy_486(d, dpitch, s, spitch, n, h);
        return;
    }
    for (; h > 0; h--, d += dpitch, s += spitch)
        copy_fpu(d, s, n);
}
#endif

/* ---------------------------------------------------------------- MMX */

/* A row is its first eight bytes, aligned quadwords, and its last eight
 * bytes. The pointers stay at the end of the middle part: ecx counts up to
 * it, head and tail are the offsets of the two ends from it. */
struct mmx_row { int head, tail, middle; };

static inline struct mmx_row mmx_row(const BYTE *d, unsigned n)
{
    int a = 8 - (int)((unsigned)d & 7);
    int middle = (int)n - a > 0 ? (int)(n - (unsigned)a - 1) & ~7 : 0;
    struct mmx_row r = { -a - middle, (int)n - 8 - a - middle, -middle };
    return r;
}

static void rect_copy_mmx(BYTE *d, int dpitch, const BYTE *s, int spitch, unsigned n, int h)
{
    if (n < 8) {
        if (n)
            small_copy(d, dpitch, s, spitch, n, h);
        return;
    }
    if (n <= 16) {                      /* the two ends are the whole row */
        __asm__ volatile("1:\n\t"
                         "movq (%1), %%mm0\n\t"
                         "movq -8(%1,%3), %%mm1\n\t"
                         "add %5, %1\n\t"
                         "movq %%mm0, (%0)\n\t"
                         "movq %%mm1, -8(%0,%3)\n\t"
                         "add %4, %0\n\t"
                         "dec %2\n\t"
                         "jnz 1b\n\t"
                         "emms"
                         : "+r"(d), "+r"(s), "+r"(h)
                         : "r"(n), "rm"(dpitch), "rm"(spitch) : "memory", "cc");
        return;
    }
    struct mmx_row r = mmx_row(d, n);
    d -= r.head;
    s -= r.head;
    int i;
    __asm__ volatile("1:\n\t"
                     "movq (%1,%4), %%mm0\n\t"
                     "mov %6, %3\n\t"
                     "movq (%1,%5), %%mm1\n\t"
                     "cmp $-32, %3\n\t"
                     "movq %%mm0, (%0,%4)\n\t"
                     "jg 3f\n\t"
                     "2:\n\t"
                     "movq (%1,%3), %%mm2\n\t"
                     "movq 8(%1,%3), %%mm3\n\t"
                     "movq 16(%1,%3), %%mm4\n\t"
                     "movq 24(%1,%3), %%mm5\n\t"
                     "movq %%mm2, (%0,%3)\n\t"
                     "movq %%mm3, 8(%0,%3)\n\t"
                     "movq %%mm4, 16(%0,%3)\n\t"
                     "movq %%mm5, 24(%0,%3)\n\t"
                     "add $32, %3\n\t"
                     "cmp $-32, %3\n\t"
                     "jle 2b\n\t"
                     "3:\n\t"
                     "test %3, %3\n\t"
                     "jz 5f\n\t"
                     "4:\n\t"
                     "movq (%1,%3), %%mm2\n\t"
                     "movq %%mm2, (%0,%3)\n\t"
                     "add $8, %3\n\t"
                     "jnz 4b\n\t"
                     "5:\n\t"
                     "movq %%mm1, (%0,%5)\n\t"
                     "add %8, %1\n\t"
                     "add %7, %0\n\t"
                     "decl %2\n\t"
                     "jnz 1b\n\t"
                     "emms"
                     : "+r"(d), "+r"(s), "+m"(h), "=&r"(i)
                     : "r"(r.head), "r"(r.tail), "m"(r.middle), "m"(dpitch), "m"(spitch) : "memory", "cc");
}

static void rect_fill_mmx(BYTE *d, int dpitch, DWORD pat, unsigned n, int h)
{
    if (n < 8) {
        rect_fill_486(d, dpitch, pat, n, h);
        return;
    }
    DWORD two[2] = { pat, pat };
    struct mmx_row r = mmx_row(d, n);
    d -= r.head;
    int i;
    __asm__ volatile("movq %7, %%mm0\n\t"
                     "1:\n\t"
                     "mov %5, %2\n\t"
                     "movq %%mm0, (%0,%3)\n\t"
                     "cmp $-32, %2\n\t"
                     "jg 3f\n\t"
                     "2:\n\t"
                     "movq %%mm0, (%0,%2)\n\t"
                     "movq %%mm0, 8(%0,%2)\n\t"
                     "movq %%mm0, 16(%0,%2)\n\t"
                     "movq %%mm0, 24(%0,%2)\n\t"
                     "add $32, %2\n\t"
                     "cmp $-32, %2\n\t"
                     "jle 2b\n\t"
                     "3:\n\t"
                     "test %2, %2\n\t"
                     "jz 5f\n\t"
                     "4:\n\t"
                     "movq %%mm0, (%0,%2)\n\t"
                     "add $8, %2\n\t"
                     "jnz 4b\n\t"
                     "5:\n\t"
                     "movq %%mm0, (%0,%4)\n\t"
                     "add %6, %0\n\t"
                     "decl %1\n\t"
                     "jnz 1b\n\t"
                     "emms"
                     : "+r"(d), "+m"(h), "=&r"(i)
                     : "r"(r.head), "r"(r.tail), "m"(r.middle), "m"(dpitch), "m"(two) : "memory", "cc");
}

/* System memory: merge eight bytes at a time without leaving MMX between
 * rows; n >= 8. A row whose length is no multiple of eight ends with its
 * last eight bytes: merging a pixel twice changes nothing. */
static void key_mmx(BYTE *d, int dpitch, const BYTE *s, int spitch, unsigned n, int h, DWORD key, DWORD mask, int kind)
{
    DWORD k[4] = { key, key, mask, mask };
    int bulk = (int)(n & ~7u), start = -bulk, tail = n & 7 ? (int)(n & 7) - 8 : 0, i;
    d += bulk;
    s += bulk;
#define KEY_MMX_8(at, compare)                                                  \
                     "movq (%1," at "), %%mm0\n\t"                              \
                     "movq (%0," at "), %%mm1\n\t"                              \
                     "movq %%mm0, %%mm2\n\t"                                    \
                     compare " %%mm7, %%mm2\n\t"                                \
                     "pand %%mm2, %%mm1\n\t"                                    \
                     "pandn %%mm0, %%mm2\n\t"                                   \
                     "por %%mm2, %%mm1\n\t"                                     \
                     "movq %%mm1, (%0," at ")\n\t"
#define KEY_MMX(compare)                                                        \
    __asm__ volatile("movq %5, %%mm7\n\t"                                       \
                     "movq %9, %%mm6\n\t"                                       \
                     "1:\n\t"                                                   \
                     "mov %6, %2\n\t"                                           \
                     "2:\n\t"                                                   \
                     KEY_MMX_8("%2", compare)                                   \
                     "add $8, %2\n\t"                                           \
                     "jnz 2b\n\t"                                               \
                     "test %4, %4\n\t"                                          \
                     "jz 3f\n\t"                                                \
                     KEY_MMX_8("%4", compare)                                   \
                     "3:\n\t"                                                   \
                     "add %7, %0\n\t"                                           \
                     "add %8, %1\n\t"                                           \
                     "decl %3\n\t"                                              \
                     "jnz 1b\n\t"                                               \
                     "emms"                                                     \
                     : "+r"(d), "+r"(s), "=&r"(i), "+m"(h)                      \
                     : "r"(tail), "m"(k[0]), "m"(start), \
                       "m"(dpitch), "m"(spitch), "m"(k[2]), "m"(k)         \
                     : "memory", "cc")
    if (kind == 1)
        KEY_MMX("pcmpeqb");
    else if (kind == 2)
        KEY_MMX("pcmpeqw");
    else
        KEY_MMX("pand %%mm6, %%mm2\n\tpcmpeqd");
#undef KEY_MMX
#undef KEY_MMX_8
}

/* ---------------------------------------------------------------- SSE */

#ifdef __i686__         /* only the Pentium II build has it */
static void copy_sse(BYTE *d, const BYTE *s, unsigned n)
{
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

static void rect_copy_sse(BYTE *d, int dpitch, const BYTE *s, int spitch, unsigned n, int h)
{
    if (n < 128) {
        rect_copy_mmx(d, dpitch, s, spitch, n, h);
        return;
    }
    for (; h > 0; h--, d += dpitch, s += spitch)
        copy_sse(d, s, n);
}

static void fill_sse(BYTE *d, DWORD pat, unsigned n)
{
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

static void rect_fill_sse(BYTE *d, int dpitch, DWORD pat, unsigned n, int h)
{
    if (n < 128) {
        rect_fill_mmx(d, dpitch, pat, n, h);
        return;
    }
    for (; h > 0; h--, d += dpitch)
        fill_sse(d, pat, n);
}
#endif

/* keyed copies into video memory with MMX, a whole rectangle per call.
 * 32 source bytes are compared with the key at once (MMX) and the four
 * compare results packed into one 32-bit mask: packsswb turns a word of
 * two equal bytes 0 or -1 into that byte and anything else into neither,
 * so the mask is 0 only if no pixel is the key and -1 only if all are.
 * All kept: four 8-byte stores; all transparent: nothing; mixed: those 32
 * bytes by key_quads. The frame buffer is never read. The loop runs over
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

/* n quadwords of any mixture into video memory: the same test eight bytes
 * at a time, and only those with both kinds of pixel one by one. */
static void key_quads(int kind, BYTE *d, const BYTE *s, unsigned n, const DWORD *k)
{
#define KEY_QUADS(compare, pack)                                                \
    __asm__ volatile("1:\n\t"                                                   \
                     "movq (%1), %%mm0\n\t"                                     \
                     "movq %%mm0, %%mm1\n\t"                                    \
                     compare "\n\t"                                             \
                     pack " %%mm1, %%mm1\n\t"                                   \
                     "movd %%mm1, %3\n\t"                                       \
                     "test %3, %3\n\t"                                          \
                     "jnz 2f\n\t"                                               \
                     "movq %%mm0, (%0)\n\t"                                     \
                     "3:\n\t"                                                   \
                     "add $8, %1\n\t"                                           \
                     "add $8, %0\n\t"                                           \
                     "dec %2\n\t"                                               \
                     "jnz 1b\n\t"                                               \
                     "jmp 4f\n\t"                                               \
                     "2:\n\t"                                                   \
                     "inc %3\n\t"                                               \
                     "jz 3b\n\t"                                                \
                     "4:\n\t"                                                   \
                     "emms"                                                     \
                     : "+r"(d), "+r"(s), "+r"(n), "=&r"(m) : "r"(k) : "memory", "cc")
    while (n) {
        DWORD m;
        if (kind == 1)
            KEY_QUADS("pcmpeqb (%4), %%mm1", "packsswb");
        else if (kind == 2)
            KEY_QUADS("pcmpeqw (%4), %%mm1", "packsswb");
        else
            KEY_QUADS("pand 8(%4), %%mm1\n\tpcmpeqd (%4), %%mm1", "packssdw");
        if (!n)
            return;
        if (kind == 1) {
            BYTE key = (BYTE)k[0], v;
#define KEY_BYTE(i) if ((v = s[i]) != key) d[i] = v
            KEY_BYTE(0); KEY_BYTE(1); KEY_BYTE(2); KEY_BYTE(3);
            KEY_BYTE(4); KEY_BYTE(5); KEY_BYTE(6); KEY_BYTE(7);
#undef KEY_BYTE
        } else if (kind == 2) {
            WORD key = (WORD)k[0], v;
#define KEY_WORD(i) if ((v = ((const WORD *)s)[i]) != key) ((WORD *)d)[i] = v
            KEY_WORD(0); KEY_WORD(1); KEY_WORD(2); KEY_WORD(3);
#undef KEY_WORD
        } else
            key_c(kind, d, s, 8, k[0], k[2]);
        n--, d += 8, s += 8;
    }
#undef KEY_QUADS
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
        key_quads(kind, d, s, 4, k);        /* a block with both kinds of pixel */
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
    rect_copy = rect_copy_486;
    rect_fill = rect_fill_486;
#ifdef __i686__
    int has_sse = 0;
#endif
    char env[16];
    DWORD force = GetEnvironmentVariableA("W98RW_DDCPU", env, sizeof env);  /* 486, pentium, mmx: for tests */
    if (cpuid_ok()) {
        DWORD a = 1, b, c, d;
        __asm__ volatile("cpuid" : "+a"(a), "=b"(b), "=c"(c), "=d"(d));
        int family = (a >> 8) & 15;
        is_pentium = family >= 5 && (d & 1);
        has_mmx = (d >> 23) & 1;
#ifdef __i686__
        has_sse = d >> 25 & 1;
#endif
    }
    if (force && force < sizeof env) {
        if (!stricmp_(env, "486")) is_pentium = has_mmx = 0;
        else if (!stricmp_(env, "pentium")) has_mmx = 0;
#ifdef __i686__
        else if (!stricmp_(env, "mmx")) has_sse = 0;
#endif
    }
    if (has_mmx) {
        cpu_name = "MMX";
        rect_copy = rect_copy_mmx;
        rect_fill = rect_fill_mmx;
    }
#ifndef __MMX__
    else if (is_pentium) {
        cpu_name = "Pentium";
        rect_copy = rect_copy_fpu;
    }
#endif
    vram_copy = rect_copy;
    vram_fill = rect_fill;
#ifdef __i686__
    if (has_mmx && has_sse) {
        cpu_name = "SSE";
        vram_copy = rect_copy_sse;
        vram_fill = rect_fill_sse;
    }
#endif
}

/* ------------------------------------------------------------ the blits */

static inline BYTE *at(const struct bsurf *b, int x, int y) { return b->bits + y * b->pitch + x * b->bpp; }

void blt_fill(const struct bsurf *d, int x, int y, int w, int h, DWORD c)
{
    unsigned n = (unsigned)(w * d->bpp);
    BYTE *p = at(d, x, y);
    rect_fill_fn *fill = d->vram ? vram_fill : rect_fill;
    if (h <= 0)
        return;
    if (n == (unsigned)d->pitch && h > 1) {
        n *= (unsigned)h;                      /* adjacent rows, no padding */
        h = 1;
    }
    if (d->bpp == 3) {
        BYTE b0 = (BYTE)c, b1 = (BYTE)(c >> 8), b2 = (BYTE)(c >> 16);
        if (b0 == b1 && b1 == b2) {
            fill(p, d->pitch, b0 * 0x01010101u, n, h);
            return;
        }
        for (; h > 0; h--, p += d->pitch)
            for (BYTE *q = p, *e = p + n; q < e; q += 3)
                q[0] = b0, q[1] = b1, q[2] = b2;
        return;
    }
    DWORD pat = d->bpp == 1 ? (c & 0xFF) * 0x01010101u : d->bpp == 2 ? (c & 0xFFFF) * 0x10001u : c;
    if (d->bpp > 1 && (((unsigned)p | (unsigned)d->pitch) & ((unsigned)d->bpp - 1))) {
        for (; h > 0; h--, p += d->pitch)       /* the program's own odd memory */
            fill_stosd(p, pat, n);
        return;
    }
    fill(p, d->pitch, pat, n, h);
}

void blt_copy(const struct bsurf *d, int dx, int dy, const struct bsurf *s, int sx, int sy, int w, int h)
{
    unsigned n = (unsigned)(w * d->bpp);
    BYTE *dp = at(d, dx, dy);
    const BYTE *sp = at(s, sx, sy);
    int dpitch = d->pitch, spitch = s->pitch;
    if (h <= 0)
        return;
    if (d->bits == s->bits) {
        if (dy == sy && dx == sx && dpitch == spitch)
            return;
        if (dy == sy && dx < sx + w && sx < dx + w) {
            /* The row functions write the ends of a row out of order. */
            for (; h > 0; h--, dp += dpitch, sp += spitch)
                memmove(dp, sp, n);
            return;
        }
        if (dy > sy && dy < sy + h) {
            /* Scroll down from the bottom. Each row is disjoint, so it
             * can still use the selected CPU copy loop. */
            dp += (h - 1) * dpitch;
            sp += (h - 1) * spitch;
            dpitch = -dpitch;
            spitch = -spitch;
        }
    }
    if (n == (unsigned)dpitch && dpitch == spitch && d->bits != s->bits) {
        n *= (unsigned)h;                       /* whole rows: one run */
        h = 1;
    }
    (d->vram ? vram_copy : rect_copy)(dp, dpitch, sp, spitch, n, h);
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

    /* The source is stable here (overlap goes to blt_general). Into video
     * memory all complete blocks go first, then the right edge without
     * touching padding. */
    unsigned bulk = d->vram ? n & ~31u : n >= 8 ? n : 0;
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
        for (; bytes >= 2; bytes -= 2, src += 2, dst += 4) {
            DWORD a = src[0], b = src[1];
            a |= a << 8;
            b |= b << 8;
            a |= b << 16;
            *(DWORD *)dst = *(DWORD *)(dst + pitch) = a;
        }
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
#define STRETCH_COLUMNS 1024
#define STRETCH_LAGS 4

/* The source columns of one strip. If the picture grows, eight destination
 * bytes come from eight source bytes in the same order: each pixel stands
 * as many places further left in the source as pixels were repeated before
 * it. So the MMX loop shifts the source by one pixel at a time and takes
 * from each shift the pixels that lag so far behind. */
struct stretch_group { ULONGLONG take[STRETCH_LAGS]; int from, unused; };
struct stretch_columns {
    int at[STRETCH_COLUMNS];
    struct stretch_group group[STRETCH_COLUMNS / 4];    /* 8 bytes each, of one or two byte pixels */
    int groups, lags;                                   /* 0: none, use the table */
    int twice;                                          /* each column two times: double_row */
};

static void stretch_columns(struct stretch_columns *c, const struct stretch_axis *xs, DWORD left, int n, int b)
{
    c->groups = c->lags = 0;
    c->twice = b <= 2 && !(n & 1);
    for (int x = 0; x < n; x++) {
        c->at[x] = sample_at(xs, left + (DWORD)x);
        if (c->at[x] != c->at[0] + x / 2)
            c->twice = 0;
    }
    if (!has_mmx || b > 2 || c->twice)
        return;
    int px = 8 / b;
    for (int x = 0; x + px <= n; x += px) {
        struct stretch_group *g = &c->group[c->groups];
        int from = c->at[x], lag = 0;
        if (from + px > (int)xs->src)
            break;                      /* never read past the source rectangle */
        memset(g, 0, sizeof *g);
        g->from = from * b;
        for (int i = 0; i < px; i++) {
            int behind = i - (c->at[x + i] - from);
            if (behind < lag || behind >= STRETCH_LAGS) {
                c->groups = c->lags = 0;        /* shrinks, is mirrored, or grows by more */
                return;
            }
            lag = behind;
            g->take[lag] |= (b == 1 ? 0xFFull : 0xFFFFull) << (i * b * 8);
        }
        if (lag >= c->lags)
            c->lags = lag + 1;
        c->groups++;
    }
}

/* One group: the picture so far is in mm1, the source shifted so far in mm0. */
#define STRETCH_FROM(at)                                                        \
                     "mov 32+" at "(%2), %4\n\t"                                \
                     "movq " at "(%2), %%mm1\n\t"                               \
                     "movq (%1,%4), %%mm0\n\t"                                  \
                     "pand %%mm0, %%mm1\n\t"
#define STRETCH_LAG(shift, at)                                                  \
                     "psllq $" shift ", %%mm0\n\t"                              \
                     "movq " at "(%2), %%mm2\n\t"                               \
                     "pand %%mm0, %%mm2\n\t"                                    \
                     "por %%mm2, %%mm1\n\t"
#define STRETCH_LAST(shift, at, to)                                             \
                     "psllq $" shift ", %%mm0\n\t"                              \
                     "pand " at "(%2), %%mm0\n\t"                               \
                     "por %%mm0, %%mm1\n\t"                                     \
                     "movq %%mm1, " to "(%0)\n\t"
#define STRETCH_PAIRS(two)                                                      \
    __asm__ volatile("1:\n\t"                                                   \
                     two                                                        \
                     "add $80, %2\n\t"                                          \
                     "add $16, %0\n\t"                                          \
                     "dec %3\n\t"                                               \
                     "jnz 1b\n\t"                                               \
                     "emms"                                                     \
                     : "+r"(d), "+r"(s), "+r"(g), "+r"(pairs), "=&r"(from) : : "memory", "cc")
#define STRETCH_2(shift)                                                        \
    STRETCH_PAIRS(STRETCH_FROM("0") STRETCH_LAST(shift, "8", "0")               \
                  STRETCH_FROM("40") STRETCH_LAST(shift, "48", "8"))
#define STRETCH_3(shift)                                                        \
    STRETCH_PAIRS(STRETCH_FROM("0") STRETCH_LAG(shift, "8") STRETCH_LAST(shift, "16", "0") \
                  STRETCH_FROM("40") STRETCH_LAG(shift, "48") STRETCH_LAST(shift, "56", "8"))
#define STRETCH_4(shift)                                                        \
    STRETCH_PAIRS(STRETCH_FROM("0") STRETCH_LAG(shift, "8") STRETCH_LAG(shift, "16") \
                  STRETCH_LAST(shift, "24", "0")                                \
                  STRETCH_FROM("40") STRETCH_LAG(shift, "48") STRETCH_LAG(shift, "56") \
                  STRETCH_LAST(shift, "64", "8"))

/* The groups of the strip two at a time; how many bytes that was. */
static int stretch_groups(BYTE *d, const BYTE *s, const struct stretch_columns *c, int b)
{
    _Static_assert(sizeof(struct stretch_group) == 40, "stretch_group");
    const struct stretch_group *g = c->group;
    int pairs = c->groups / 2, done = pairs * 16, from;
    if (!pairs)
        return 0;
    if (b == 1 && c->lags <= 2)
        STRETCH_2("8");
    else if (b == 1 && c->lags == 3)
        STRETCH_3("8");
    else if (b == 1)
        STRETCH_4("8");
    else if (c->lags <= 2)
        STRETCH_2("16");
    else if (c->lags == 3)
        STRETCH_3("16");
    else
        STRETCH_4("16");
    return done;
}
#undef STRETCH_2
#undef STRETCH_3
#undef STRETCH_4
#undef STRETCH_PAIRS
#undef STRETCH_LAST
#undef STRETCH_LAG
#undef STRETCH_FROM

/* one row without keys */
static void stretch_row(BYTE *d, const BYTE *s, const struct stretch_columns *c, int n, int b)
{
    const int *at = c->at;
    int x = 0;
    if (c->twice) {
        double_row(d, 0, s + at[0] * b, n / 2 * b, b);
        return;
    }
    if (c->groups)
        x = stretch_groups(d, s, c, b) / b;
    if (b == 1) {
        if (x + 4 <= n) {
            int quads = (n - x) / 4, i;
            BYTE *to = d + x;
            const int *from = at + x;
            x += quads * 4;
            /* the MMX builds do not come here with a picture that grows */
            __asm__ volatile("1:\n\t"
                             "mov 12(%1), %3\n\t"
                             "movb (%4,%3), %%ah\n\t"
                             "mov 8(%1), %3\n\t"
                             "movb (%4,%3), %%al\n\t"
                             "mov 4(%1), %3\n\t"
                             "shl $16, %%eax\n\t"
                             "movb (%4,%3), %%ah\n\t"
                             "mov (%1), %3\n\t"
                             "movb (%4,%3), %%al\n\t"
                             "add $16, %1\n\t"
                             "mov %%eax, (%0)\n\t"
                             "add $4, %0\n\t"
                             "decl %2\n\t"
                             "jnz 1b"
                             : "+r"(to), "+r"(from), "+m"(quads), "=&r"(i) : "r"(s) : "eax", "memory", "cc");
        }
        for (; x < n; x++)
            d[x] = s[at[x]];
    } else if (b == 2) {
        const WORD *w = (const WORD *)s;
        for (; x + 2 <= n; x += 2)
            *(DWORD *)(d + x * 2) = w[at[x]] | (DWORD)w[at[x + 1]] << 16;
        if (x < n)
            ((WORD *)d)[x] = w[at[x]];
    } else if (b == 4) {
        for (; x < n; x++)
            ((DWORD *)d)[x] = ((const DWORD *)s)[at[x]];
    } else {
        for (; x < n; x++)
            put_px(d + x * 3, 3, get_px(s + at[x] * 3, 3));
    }
}

/* A source row that is needed again, and one that is drawn with a key, is
 * stretched in memory once and copied from there. */
static __attribute__((noinline)) void
stretch_piece(const struct bsurf *d, const RECT *piece, const RECT *dr,
              const struct bsurf *s, const RECT *sr, const struct stretch_axis *xs,
              const struct stretch_axis *ys, const struct color_range *src,
              const struct color_range *dst, DWORD mask)
{
    int dw = piece->right - piece->left, dh = piece->bottom - piece->top;
    int b = d->bpp, have = -1;
    DWORD left = (DWORD)piece->left - (DWORD)dr->left, top = (DWORD)piece->top - (DWORD)dr->top;
    static struct stretch_columns c;    /* under DD_LOCK, as every blit */
    static DWORD line[STRETCH_COLUMNS];
    struct bsurf lines = { (BYTE *)line, sizeof line, b, 0 };
    stretch_columns(&c, xs, left, dw, b);
    for (int y = 0, sy, next = sample_at(ys, top); y < dh; y++) {
        sy = next;
        next = y + 1 < dh ? sample_at(ys, top + (DWORD)y + 1) : -1;
        const BYTE *srow = at(s, sr->left, sr->top + sy);
        BYTE *drow = at(d, piece->left, piece->top + y);
        if (!src && !dst && sy != have && sy != next) {
            stretch_row(drow, srow, &c, dw, b);
            continue;
        }
        if (sy != have)
            stretch_row((BYTE *)line, srow, &c, dw, b);
        have = sy;
        if (!src && !dst) {
            blt_copy(d, piece->left, piece->top + y, &lines, 0, 0, dw, 1);
            continue;
        }
        if (!dst && !src->span) {
            blt_srckey(d, piece->left, piece->top + y, &lines, 0, 0, dw, 1, src->low, mask);
            continue;
        }
        for (int x = 0; x < dw; x++) {
            DWORD v = get_px((BYTE *)line + x * b, b);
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
