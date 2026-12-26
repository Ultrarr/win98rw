/* The work on blocks of pixels in MPEG-1 video: the inverse DCT of a block
 * of coefficients, its result stored or added to the prediction, and the
 * motion compensated prediction. With MMX four coefficients or eight
 * pixels at a time, else in plain C (the 486 build).
 *
 * The two inverse DCTs do not round the same way, each keeps within the
 * limits of IEEE 1180 that the standard asks for (tests/host/mpgtest.c).
 * The caller ends MMX (_mm_empty) after the last block.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef MPG_BLOCK_H
#define MPG_BLOCK_H
#ifdef __MMX__
#include <mmintrin.h>
#endif

struct block {
    short c[64] __attribute__((aligned(8)));    /* the coefficients in raster order, all 0 between blocks */
    u32 rows;                           /* bit n: row n has a coefficient */
    int right;                          /* columns 4 to 7 have one */
    int last;                           /* the last one's place in the zigzag; 0: only the DC */
};

#ifdef __MMX__

/* The rows go through the plain sums of products, each row scaled by
 * the cosine that the columns' pass then needs no multiplication for:
 *   the k-th coefficient of row r by 32768 cos(k pi/16) cos(r' pi/16),
 * r' = 4 1 2 3 4 3 2 1 for row 0 to 7. The results have 4 more bits below
 * the point, and are 4 times too large. */
#define IDCT_ROW(c1, c2, c3, c4, c5, c6, c7) \
    { { c4, c2, c4, c6 }, { c4, -c6, c4, -c2 }, { c1, c3, c3, -c7 }, { c5, -c1, c7, -c5 }, \
      { c4, c6, -c4, -c2 }, { -c4, c2, c4, -c6 }, { c5, c7, -c1, -c5 }, { c7, c3, c3, -c1 } }
static const short idct_rows[4][8][4] __attribute__((aligned(8))) = {
    IDCT_ROW(22725, 21407, 19266, 16384, 12873, 8867, 4520),    /* rows 0, 4 */
    IDCT_ROW(31521, 29692, 26722, 22725, 17855, 12299, 6270),   /* 1, 7 */
    IDCT_ROW(29692, 27969, 25172, 21407, 16819, 11585, 5906),   /* 2, 6 */
    IDCT_ROW(26722, 25172, 22654, 19266, 15137, 10426, 5315),   /* 3, 5 */
};
#undef IDCT_ROW

static inline __attribute__((always_inline)) void idct_row(short *c, const short (*t)[4], int right, __m64 half)
{
    const __m64 *k = (const __m64 *)t;
    __m64 lo = ((const __m64 *)c)[0], hi = right ? ((const __m64 *)c)[1] : _mm_setzero_si64();
    /* x0 x2 twice, x1 x3 twice; x4 x6 and x5 x7 */
    __m64 even = _mm_unpacklo_pi16(lo, hi), odd = _mm_unpackhi_pi16(lo, hi), a, b, p, q;
    lo = _mm_unpacklo_pi16(even, odd);
    hi = _mm_unpackhi_pi16(even, odd);
    p = _mm_unpacklo_pi32(lo, lo);
    q = _mm_unpacklo_pi32(hi, hi);
    even = _mm_add_pi32(_mm_madd_pi16(p, k[0]), half);
    a = _mm_add_pi32(_mm_madd_pi16(p, k[1]), half);
    odd = _mm_madd_pi16(q, k[2]);
    b = _mm_madd_pi16(q, k[3]);
    if (right) {
        p = _mm_unpackhi_pi32(lo, lo);
        q = _mm_unpackhi_pi32(hi, hi);
        even = _mm_add_pi32(even, _mm_madd_pi16(p, k[4]));
        a = _mm_add_pi32(a, _mm_madd_pi16(p, k[5]));
        odd = _mm_add_pi32(odd, _mm_madd_pi16(q, k[6]));
        b = _mm_add_pi32(b, _mm_madd_pi16(q, k[7]));
    }
    /* 0 1 and 2 3 are the sums, 7 6 and 5 4 the differences */
    ((__m64 *)c)[0] = _mm_packs_pi32(_mm_srai_pi32(_mm_add_pi32(even, odd), 11), _mm_srai_pi32(_mm_add_pi32(a, b), 11));
    p = _mm_packs_pi32(_mm_srai_pi32(_mm_sub_pi32(a, b), 11), _mm_srai_pi32(_mm_sub_pi32(even, odd), 11));
    ((__m64 *)c)[1] = _mm_or_si64(_mm_slli_pi32(p, 16), _mm_srli_pi32(p, 16));
}

/* four columns; low: rows 4 to 7 are 0. The multiplications cut off, half
 * of the last bit on average; adding `one` here and there makes up for it. */
static inline __attribute__((always_inline)) void idct_cols(short *c, int low)
{
    __m64 *x = (__m64 *)c;
    const __m64 tan1 = _mm_set1_pi16(13036), tan2 = _mm_set1_pi16(27146);       /* tan(k pi/16), 65536 is 1 */
    const __m64 tan3 = _mm_set1_pi16(43790 - 65536), cos4 = _mm_set1_pi16(46341 - 65536), one = _mm_set1_pi16(1);
    __m64 p17 = x[2], m17 = _mm_mulhi_pi16(p17, tan1), p35 = x[6], m35 = _mm_add_pi16(p35, _mm_mulhi_pi16(p35, tan3));
    if (!low) {
        __m64 x7 = x[14], x5 = x[10];
        p17 = _mm_add_pi16(p17, _mm_mulhi_pi16(x7, tan1));
        m17 = _mm_sub_pi16(m17, x7);
        p35 = _mm_add_pi16(_mm_add_pi16(p35, x5), _mm_mulhi_pi16(x5, tan3));
        m35 = _mm_sub_pi16(m35, x5);
    }
    __m64 b0 = _mm_add_pi16(p17, p35), b3 = _mm_sub_pi16(m17, m35), t = _mm_sub_pi16(p17, p35), u = _mm_add_pi16(m17, m35);
    __m64 b1 = _mm_add_pi16(t, u), b2 = _mm_sub_pi16(t, u);
    if (!low)
        b0 = _mm_add_pi16(b0, one);
    b1 = _mm_add_pi16(_mm_add_pi16(b1, one), _mm_mulhi_pi16(b1, cos4));
    b2 = _mm_add_pi16(b2, _mm_mulhi_pi16(b2, cos4));
    __m64 p04 = _mm_add_pi16(x[0], _mm_set1_pi16(32)), m04 = p04, p26 = x[4], m26 = _mm_or_si64(_mm_mulhi_pi16(p26, tan2), one);
    if (!low) {
        p04 = _mm_add_pi16(p04, x[8]);
        m04 = _mm_sub_pi16(m04, x[8]);
        p26 = _mm_add_pi16(p26, _mm_or_si64(_mm_mulhi_pi16(x[12], tan2), one));
        m26 = _mm_sub_pi16(m26, x[12]);
    }
    __m64 a0 = _mm_add_pi16(p04, p26), a3 = _mm_sub_pi16(p04, p26), a1 = _mm_add_pi16(m04, m26), a2 = _mm_sub_pi16(m04, m26);
    x[0] = _mm_srai_pi16(_mm_add_pi16(a0, b0), 6);
    x[14] = _mm_srai_pi16(_mm_sub_pi16(a0, b0), 6);
    x[2] = _mm_srai_pi16(_mm_add_pi16(a1, b1), 6);
    x[12] = _mm_srai_pi16(_mm_sub_pi16(a1, b1), 6);
    x[4] = _mm_srai_pi16(_mm_add_pi16(a2, b2), 6);
    x[10] = _mm_srai_pi16(_mm_sub_pi16(a2, b2), 6);
    x[6] = _mm_srai_pi16(_mm_add_pi16(a3, b3), 6);
    x[8] = _mm_srai_pi16(_mm_sub_pi16(a3, b3), 6);
}

static void idct(struct block *b)
{
    static const u8 scale[8] = { 0, 1, 2, 3, 0, 3, 2, 1 };
    short *c = b->c;
    u32 rows = b->rows;
    /* The columns' pass rounds up what is half a pixel in its 6 bits below
     * the point, though half of those are a little less. Row 0 goes into all
     * pixels alike: cut off instead of rounded it makes up for that. */
    __m64 half = _mm_setzero_si64();
    for (int r = 0; rows >> r; r++, half = _mm_set1_pi32(1 << 10))
        if (rows >> r & 1) {
            if (b->right)
                idct_row(c + 8 * r, idct_rows[scale[r]], 1, half);
            else
                idct_row(c + 8 * r, idct_rows[scale[r]], 0, half);
        }
    if (rows < 0x10) {
        idct_cols(c, 1);
        idct_cols(c + 4, 1);
    } else {
        idct_cols(c, 0);
        idct_cols(c + 4, 0);
    }
}

/* the block's pixels into o, added to what is there or not; the block is
 * left empty */
static inline __attribute__((always_inline)) void block_out(struct block *b, u8 *o, int stride, int add)
{
    const __m64 zero = _mm_setzero_si64();
    if (!b->last) {                     /* one value for all pixels */
        int v = (b->c[0] + 4) >> 3;
        __m64 up = _mm_set1_pi16((short)v), down = _mm_packs_pu16(_mm_sub_pi16(zero, up), zero);
        up = _mm_packs_pu16(up, up);
        down = _mm_unpacklo_pi32(down, down);
        for (int y = 0; y < 8; y++, o += stride)
            *(__m64 *)o = add ? _mm_subs_pu8(_mm_adds_pu8(*(__m64 *)o, up), down) : up;
        b->c[0] = 0;
        return;
    }
    idct(b);
    __m64 *c = (__m64 *)b->c;
    for (int y = 0; y < 8; y++, o += stride, c += 2) {
        __m64 l = c[0], h = c[1];
        if (add) {
            __m64 p = *(__m64 *)o;
            l = _mm_add_pi16(l, _mm_unpacklo_pi8(p, zero));
            h = _mm_add_pi16(h, _mm_unpackhi_pi8(p, zero));
        }
        *(__m64 *)o = _mm_packs_pu16(l, h);
        c[0] = c[1] = zero;
    }
}

/* eight pixels at a time, each rounded as (a + b + 1) >> 1 */
typedef __m64 pixels;
#define PIXELS 8
static inline pixels px_all(u32 v) { return _mm_set1_pi32((int)v); }
static inline pixels px_and(pixels a, pixels b) { return _mm_and_si64(a, b); }
static inline pixels px_add(pixels a, pixels b) { return _mm_add_pi8(a, b); }
static inline pixels px_shr(pixels a, int n) { return _mm_srli_si64(a, n); }
static inline pixels px_mean(pixels a, pixels b, pixels fe)
{
    return _mm_sub_pi8(_mm_or_si64(a, b), _mm_srli_si64(_mm_and_si64(_mm_xor_si64(a, b), fe), 1));
}
#else

/* A separable integer IDCT (the Chen-Wang factorisation with 11-bit
 * cosines). */
#define W1 2841                         /* 2048 sqrt2 cos(pi/16) */
#define W2 2676                         /* 2048 sqrt2 cos(2pi/16) */
#define W3 2408
#define W5 1609
#define W6 1108
#define W7 565

/* 181/256 = sqrt2/2; wraps around (garbage, not undefined behaviour) on
 * the out-of-range coefficients only a broken stream has */
static inline int mul181(int v) { return (int)((u32)v * 181u); }

static void idct_row(int *b, const short *c)
{
    int x0, x1 = c[4] * 2048, x2 = c[6], x3 = c[2], x4 = c[1], x5 = c[7], x6 = c[5], x7 = c[3], x8;
    if (!(x1 | x2 | x3 | x4 | x5 | x6 | x7)) {
        b[0] = b[1] = b[2] = b[3] = b[4] = b[5] = b[6] = b[7] = c[0] * 8;
        return;
    }
    x0 = c[0] * 2048 + 128;
    x8 = W7 * (x4 + x5);
    x4 = x8 + (W1 - W7) * x4;
    x5 = x8 - (W1 + W7) * x5;
    x8 = W3 * (x6 + x7);
    x6 = x8 - (W3 - W5) * x6;
    x7 = x8 - (W3 + W5) * x7;
    x8 = x0 + x1;
    x0 -= x1;
    x1 = W6 * (x3 + x2);
    x2 = x1 - (W2 + W6) * x2;
    x3 = x1 + (W2 - W6) * x3;
    x1 = x4 + x6;
    x4 -= x6;
    x6 = x5 + x7;
    x5 -= x7;
    x7 = x8 + x3;
    x8 -= x3;
    x3 = x0 + x2;
    x0 -= x2;
    x2 = (mul181(x4 + x5) + 128) >> 8;
    x4 = (mul181(x4 - x5) + 128) >> 8;
    b[0] = (x7 + x1) >> 8;
    b[1] = (x3 + x2) >> 8;
    b[2] = (x0 + x4) >> 8;
    b[3] = (x8 + x6) >> 8;
    b[4] = (x8 - x6) >> 8;
    b[5] = (x0 - x4) >> 8;
    b[6] = (x3 - x2) >> 8;
    b[7] = (x7 - x1) >> 8;
}

static void idct_col(int *b)
{
    int x0, x1 = b[32] * 256, x2 = b[48], x3 = b[16], x4 = b[8], x5 = b[56], x6 = b[40], x7 = b[24], x8;
    if (!(x1 | x2 | x3 | x4 | x5 | x6 | x7)) {
        int v = (b[0] + 32) >> 6;
        for (int i = 0; i < 64; i += 8)
            b[i] = v;
        return;
    }
    x0 = b[0] * 256 + 8192;
    x8 = W7 * (x4 + x5) + 4;
    x4 = (x8 + (W1 - W7) * x4) >> 3;
    x5 = (x8 - (W1 + W7) * x5) >> 3;
    x8 = W3 * (x6 + x7) + 4;
    x6 = (x8 - (W3 - W5) * x6) >> 3;
    x7 = (x8 - (W3 + W5) * x7) >> 3;
    x8 = x0 + x1;
    x0 -= x1;
    x1 = W6 * (x3 + x2) + 4;
    x2 = (x1 - (W2 + W6) * x2) >> 3;
    x3 = (x1 + (W2 - W6) * x3) >> 3;
    x1 = x4 + x6;
    x4 -= x6;
    x6 = x5 + x7;
    x5 -= x7;
    x7 = x8 + x3;
    x8 -= x3;
    x3 = x0 + x2;
    x0 -= x2;
    x2 = (mul181(x4 + x5) + 128) >> 8;
    x4 = (mul181(x4 - x5) + 128) >> 8;
    b[0] = (x7 + x1) >> 14;
    b[8] = (x3 + x2) >> 14;
    b[16] = (x0 + x4) >> 14;
    b[24] = (x8 + x6) >> 14;
    b[32] = (x8 - x6) >> 14;
    b[40] = (x0 - x4) >> 14;
    b[48] = (x3 - x2) >> 14;
    b[56] = (x7 - x1) >> 14;
}

static inline u8 clip8(int v) { return (u8)(v & ~255 ? v < 0 ? 0 : 255 : v); }

/* the block's pixels into o, added to what is there or not; the block is
 * left empty */
static inline __attribute__((always_inline)) void block_out(struct block *b, u8 *o, int stride, int add)
{
    int w[64];
    if (!b->last) {                     /* one value for all pixels */
        int v = (b->c[0] + 4) >> 3;
        b->c[0] = 0;
        if (!add)
            v = clip8(v);
        for (int y = 0; y < 8; y++, o += stride)
            if (add)
                for (int x = 0; x < 8; x++)
                    o[x] = clip8(o[x] + v);
            else
                ((u32 *)o)[0] = ((u32 *)o)[1] = (u32)v * 0x01010101u;
        return;
    }
    for (int r = 0; r < 8; r++) {
        if (b->rows >> r & 1) {
            idct_row(w + 8 * r, b->c + 8 * r);
            memset(b->c + 8 * r, 0, 16);
        } else {
            memset(w + 8 * r, 0, 32);
        }
    }
    for (int x = 0; x < 8; x++)
        idct_col(w + x);
    for (int y = 0; y < 64; y += 8, o += stride)
        for (int x = 0; x < 8; x++)
            o[x] = clip8(add ? o[x] + w[y + x] : w[y + x]);
}

/* four pixels at a time, each rounded as (a + b + 1) >> 1 */
typedef u32 pixels __attribute__((may_alias));
#define PIXELS 4
static inline pixels px_all(u32 v) { return v; }
static inline pixels px_and(pixels a, pixels b) { return a & b; }
static inline pixels px_add(pixels a, pixels b) { return a + b; }
static inline pixels px_shr(pixels a, int n) { return a >> n; }
static inline pixels px_mean(pixels a, pixels b, pixels fe) { return (a | b) - (((a ^ b) & fe) >> 1); }
#endif

static inline void block_put(struct block *b, u8 *o, int stride) { block_out(b, o, stride, 0); }
static inline void block_add(struct block *b, u8 *o, int stride) { block_out(b, o, stride, 1); }

/* The prediction of n x n pixels from s, half a pixel further to the right
 * (hx) and down (hy), into dst; avg: the average with what is there.
 * A column of 8 or 4 pixels at a time. */
static inline __attribute__((always_inline)) void predict_as(u8 *dst, const u8 *s, int stride, int hx, int hy, int n, int avg)
{
    const pixels fe = px_all(0xFEFEFEFEu), low = px_all(0x03030303u), high = px_all(0x3F3F3F3Fu), two = px_all(0x02020202u);
    typedef pixels pixels_at __attribute__((aligned(1)));       /* at any address */
#define AT(o) (*(const pixels_at *)(s + (o)))
#define PUT(v) do { pixels p_ = (v); *(pixels *)dst = avg ? px_mean(*(pixels *)dst, p_, fe) : p_; dst += stride; s += stride; } while (0)
    for (int x = 0; x < n; x += PIXELS, dst += PIXELS - n * stride, s += PIXELS - n * stride) {
        if (hx && hy) {
            /* (a + b + c + d + 2) >> 2: the upper six bits and the lower two
             * by themselves, a row's sums used for the next one too */
            pixels a = AT(0), b = AT(1);
            pixels h = px_add(px_and(px_shr(a, 2), high), px_and(px_shr(b, 2), high)), l = px_add(px_and(a, low), px_and(b, low));
            for (int y = 0; y < n; y++) {
                a = AT(stride);
                b = AT(stride + 1);
                pixels h2 = px_add(px_and(px_shr(a, 2), high), px_and(px_shr(b, 2), high));
                pixels l2 = px_add(px_and(a, low), px_and(b, low));
                h = px_add(h, h2);
                l = px_and(px_shr(px_add(px_add(l, l2), two), 2), low);
                PUT(px_add(h, l));
                h = h2;
                l = l2;
            }
        } else {
            for (int y = 0; y < n; y++)
                PUT(hx ? px_mean(AT(0), AT(1), fe) : hy ? px_mean(AT(0), AT(stride), fe) : AT(0));
        }
    }
#undef AT
#undef PUT
}

static inline void predict(u8 *dst, const u8 *s, int stride, int hx, int hy, int n, int avg)
{
#define AS(k, hx, hy, avg) case k: predict_as(dst, s, stride, hx, hy, n, avg); break
    switch (hx | hy << 1 | avg << 2) {
        AS(0, 0, 0, 0);
        AS(1, 1, 0, 0);
        AS(2, 0, 1, 0);
        AS(3, 1, 1, 0);
        AS(4, 0, 0, 1);
        AS(5, 1, 0, 1);
        AS(6, 0, 1, 1);
        AS(7, 1, 1, 1);
    }
#undef AS
}

#endif
