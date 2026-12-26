/* YUV to RGB for the video decoders (MSVFW32's Indeo 3, MPGFILE's MPEG-1):
 * a row of the picture at a time, from 8-bit samples of the range of BT.601
 * (Y 16-235, U and V around 128), each U, V sample covering 2 or 4 pixels.
 *
 * The usual integer formula, its products rounded one by one, so that they
 * can be tables or a 16-bit multiplication and give the same pixels:
 *   L = 298 (Y - 16) / 256
 *   R = L + 409 V / 256   G = L - 100 U / 256 - 208 V / 256   B = L + 516 U / 256
 * The parts from U and V are worked out first for a whole row
 * (yuv_chroma), and then used for all the rows of Y that share it
 * (yuv_luma). With MMX eight pixels at a time, for 16, 24 and 32 bits.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef W32_YUVRGB_H
#define W32_YUVRGB_H
#ifndef MPG_HOST                        /* (mpg.h has them already for the tests on the build machine) */
#include "mini.h"
#endif
#ifdef __MMX__
#include <mmintrin.h>
#define MMX_END() _mm_empty()
#else
#define MMX_END() ((void)0)
#endif

/* L + a part goes from -277 to 534 */
#define YUV_LOW 288
#define YUV_SUMS 832

/* the output: 555 and 565 are 16 bits */
enum yuv_out { YUV_555, YUV_565, YUV_24, YUV_32 };

struct yuv_part {               /* what U and V add, for 8 pixels */
#ifdef __MMX__
    short r[8], g[8], b[8];
#else
    const u32 *r[4], *g[4], *b[4];      /* by two pixels: into pixel[], at luma 0 */
#endif
};

struct yuvrgb {
    enum yuv_out out;
    int seven;                  /* the samples have 7 bits, half the range */
#ifndef __MMX__
    short lum[256], rv[256], gu[256], gv[256], bu[256];
    u32 pixel[3][YUV_SUMS];     /* what R, G, B (from their sum + YUV_LOW, clipped) give the pixel, to add up */
#endif
};

static inline int yuv_part_of(int k, int c) { return (k * c + 128) >> 8; }

static inline void yuv_start(struct yuvrgb *t, enum yuv_out out, int seven)
{
    t->out = out;
    t->seven = seven;
#ifndef __MMX__
    for (int i = 0; i < 256; i++) {
        int c = seven ? (i & 127) * 2 : i;
        t->lum[i] = (short)yuv_part_of(298, c - 16);
        t->rv[i] = (short)yuv_part_of(409, c - 128);
        t->gu[i] = (short)yuv_part_of(-100, c - 128);
        t->gv[i] = (short)yuv_part_of(-208, c - 128);
        t->bu[i] = (short)yuv_part_of(516, c - 128);
    }
    for (int i = 0; i < YUV_SUMS; i++) {
        u32 c = i < YUV_LOW ? 0 : i > YUV_LOW + 255 ? 255 : (u32)(i - YUV_LOW);
        t->pixel[0][i] = out == YUV_555 ? c >> 3 << 10 : out == YUV_565 ? c >> 3 << 11 : c << 16;
        t->pixel[1][i] = out == YUV_555 ? c >> 3 << 5 : out == YUV_565 ? c >> 2 << 5 : c << 8;
        t->pixel[2][i] = out == YUV_555 || out == YUV_565 ? c >> 3 : c;
    }
#endif
}

/* the parts for n pixels (made for a multiple of 8) from a row of U and V,
 * each sample for 1 << shift pixels (shift 1 or 2) */
#ifdef __MMX__
static inline void yuv_chroma(const struct yuvrgb *t, struct yuv_part *part, const u8 *u, const u8 *v, int n, int shift)
{
    typedef u32 at32 __attribute__((may_alias, aligned(1)));
    typedef u16 at16 __attribute__((may_alias, aligned(1)));
    const __m64 zero = _mm_setzero_si64(), one = _mm_set1_pi16(1), grey = _mm_set1_pi16(128 << 7);
    const __m64 up = _mm_cvtsi32_si64(t->seven ? 8 : 7);        /* makes a sample 128 times its value */
/* k c / 256, rounded: twice it, cut off, then half of that + 1 */
#define PART(c, k) _mm_srai_pi16(_mm_add_pi16(_mm_mulhi_pi16(c, _mm_set1_pi16((k) * 4)), one), 1)
/* the two halves of the eight pixels */
#define SPREAD(to, x) do { __m64 x_ = (x), l_ = _mm_unpacklo_pi16(x_, x_); \
        ((__m64 *)(to))[0] = shift == 1 ? l_ : _mm_unpacklo_pi32(l_, l_); \
        ((__m64 *)(to))[1] = shift == 1 ? _mm_unpackhi_pi16(x_, x_) : _mm_unpackhi_pi32(l_, l_); } while (0)
    for (int x = 0; x < n; x += 8, part++, u += 8 >> shift, v += 8 >> shift) {
        __m64 a = _mm_cvtsi32_si64(shift == 1 ? (int)*(const at32 *)u : *(const at16 *)u);
        __m64 b = _mm_cvtsi32_si64(shift == 1 ? (int)*(const at32 *)v : *(const at16 *)v);
        a = _mm_sub_pi16(_mm_sll_pi16(_mm_unpacklo_pi8(a, zero), up), grey);
        b = _mm_sub_pi16(_mm_sll_pi16(_mm_unpacklo_pi8(b, zero), up), grey);
        SPREAD(part->r, PART(b, 409));
        SPREAD(part->g, _mm_add_pi16(PART(a, -100), PART(b, -208)));
        SPREAD(part->b, PART(a, 516));
    }
#undef PART
#undef SPREAD
}
#else
static inline void yuv_chroma(const struct yuvrgb *t, struct yuv_part *part, const u8 *u, const u8 *v, int n, int shift)
{
    for (int x = 0; x < n; x += 8, part++)
        for (int k = 0; k < 8 >> shift; k++, u++, v++) {
            const u32 *r = &t->pixel[0][YUV_LOW + t->rv[*v]], *g = &t->pixel[1][YUV_LOW + t->gu[*u] + t->gv[*v]];
            const u32 *b = &t->pixel[2][YUV_LOW + t->bu[*u]];
            for (int at = (k << shift) / 2; at < ((k + 1) << shift) / 2; at++) {
                part->r[at] = r;
                part->g[at] = g;
                part->b[at] = b;
            }
        }
}
#endif

#ifdef __MMX__
/* 8 pixels at d; up: the shift that makes a sample 128 times its value */
static inline __attribute__((always_inline)) void yuv_eight(enum yuv_out out, u8 *d, const u8 *y, const struct yuv_part *part, __m64 up)
{
    const __m64 zero = _mm_setzero_si64(), black = _mm_set1_pi16(16 << 7), k = _mm_set1_pi16(298 * 4);
    const __m64 one = _mm_set1_pi16(1);
    const __m64 *pr = (const __m64 *)part->r, *pg = (const __m64 *)part->g, *pb = (const __m64 *)part->b;
    __m64 l, h, r, g, b, x;
    __asm__("movq %1, %0" : "=y"(h) : "m"(*(const __m64 *)y));
    l = _mm_unpacklo_pi8(h, zero);
    h = _mm_unpackhi_pi8(h, zero);
    /* 298 (Y - 16) / 256, rounded: twice it, cut off, then half of that + 1 */
    l = _mm_srai_pi16(_mm_add_pi16(_mm_mulhi_pi16(_mm_sub_pi16(_mm_sll_pi16(l, up), black), k), one), 1);
    h = _mm_srai_pi16(_mm_add_pi16(_mm_mulhi_pi16(_mm_sub_pi16(_mm_sll_pi16(h, up), black), k), one), 1);
    r = _mm_packs_pu16(_mm_add_pi16(l, pr[0]), _mm_add_pi16(h, pr[1]));
    g = _mm_packs_pu16(_mm_add_pi16(l, pg[0]), _mm_add_pi16(h, pg[1]));
    b = _mm_packs_pu16(_mm_add_pi16(l, pb[0]), _mm_add_pi16(h, pb[1]));
    __m64 *q = (__m64 *)d;
    if (out == YUV_555 || out == YUV_565) {
        const __m64 top5 = _mm_set1_pi8((char)0xF8);
        r = _mm_and_si64(r, top5);
        b = _mm_srli_pi16(_mm_and_si64(b, top5), 3);
        g = _mm_and_si64(g, out == YUV_565 ? _mm_set1_pi8((char)0xFC) : top5);
        if (out == YUV_555)
            r = _mm_srli_pi16(r, 1);
        q[0] = _mm_or_si64(_mm_unpacklo_pi8(b, r), _mm_slli_pi16(_mm_unpacklo_pi8(g, zero), out == YUV_565 ? 3 : 2));
        q[1] = _mm_or_si64(_mm_unpackhi_pi8(b, r), _mm_slli_pi16(_mm_unpackhi_pi8(g, zero), out == YUV_565 ? 3 : 2));
        return;
    }
    l = _mm_unpacklo_pi8(b, g);
    h = _mm_unpackhi_pi8(b, g);
    x = _mm_unpackhi_pi8(r, zero);
    r = _mm_unpacklo_pi8(r, zero);
    b = _mm_unpacklo_pi16(l, r);                /* pixels 0 1, 2 3, 4 5, 6 7 */
    g = _mm_unpackhi_pi16(l, r);
    l = _mm_unpacklo_pi16(h, x);
    h = _mm_unpackhi_pi16(h, x);
    if (out == YUV_32) {
        q[0] = b;
        q[1] = g;
        q[2] = l;
        q[3] = h;
        return;
    }
    const __m64 low = _mm_cvtsi32_si64(0xFFFFFF);
#define SIX(p) _mm_or_si64(_mm_and_si64(p, low), _mm_srli_si64(_mm_andnot_si64(low, p), 8))
    b = SIX(b);
    g = SIX(g);
    l = SIX(l);
    h = SIX(h);
#undef SIX
    q[0] = _mm_or_si64(b, _mm_slli_si64(g, 48));
    q[1] = _mm_or_si64(_mm_srli_si64(g, 16), _mm_slli_si64(l, 32));
    q[2] = _mm_or_si64(_mm_srli_si64(l, 32), _mm_slli_si64(h, 16));
}
#else
static inline __attribute__((always_inline)) void yuv_eight(enum yuv_out out, u8 *d, const u8 *y, const struct yuv_part *part, const short *lum)
{
    typedef u32 at32 __attribute__((may_alias, aligned(1)));    /* rows of 24 bits start at any address */
    typedef u16 at16 __attribute__((may_alias, aligned(1)));
    for (int i = 0; i < 4; i++, y += 2) {
        const u32 *r = part->r[i], *g = part->g[i], *b = part->b[i];
        int l = lum[y[0]], m = lum[y[1]];
        u32 p = r[l] + g[l] + b[l], q = r[m] + g[m] + b[m];
        if (out == YUV_555 || out == YUV_565) {
            *(at32 *)d = p | q << 16;
            d += 4;
        } else if (out == YUV_24) {
            *(at32 *)d = p | q << 24;
            *(at16 *)(d + 4) = (u16)(q >> 8);
            d += 6;
        } else {
            ((at32 *)d)[0] = p;
            ((at32 *)d)[1] = q;
            d += 8;
        }
    }
}
#endif

static inline __attribute__((always_inline)) void yuv_eights(enum yuv_out out, const struct yuvrgb *t, u8 *d, const u8 *y,
                                                             const struct yuv_part *part, int n)
{
    const int eight = out == YUV_24 ? 24 : out == YUV_32 ? 32 : 16;
#ifdef __MMX__
    const __m64 how = _mm_cvtsi32_si64(t->seven ? 8 : 7);
#else
    const short *how = t->lum;
#endif
    for (; n >= 8; n -= 8, y += 8, d += eight)
        yuv_eight(out, d, y, part++, how);
    if (n > 0) {                /* the rest by way of a whole eight */
        u8 last[8] = { 0 };
        u32 tmp[8];
        memcpy(last, y, (unsigned)n);
        yuv_eight(out, (u8 *)tmp, last, part, how);
        memcpy(d, tmp, (unsigned)(n * eight / 8));
    }
}

/* a row of n pixels at d. The caller ends MMX (_mm_empty) after the last one. */
static inline void yuv_luma(const struct yuvrgb *t, u8 *d, const u8 *y, const struct yuv_part *part, int n)
{
    switch (t->out) {
    case YUV_555: yuv_eights(YUV_555, t, d, y, part, n); break;
    case YUV_565: yuv_eights(YUV_565, t, d, y, part, n); break;
    case YUV_24: yuv_eights(YUV_24, t, d, y, part, n); break;
    default: yuv_eights(YUV_32, t, d, y, part, n); break;
    }
}

#endif
