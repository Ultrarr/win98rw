/* The mixer's MMX kernels (mixk.h), for the Pentium MMX, Pentium II/III
 * and the Crusoe; built with -mmmx in every CPU build and called only
 * when CPUID reports MMX. They compute exactly what the integer kernels
 * (mixk.c) compute:
 *   - the interpolation s + ((s' - s) * f >> 14) is s * (16384 - f) + s' * f
 *     shifted right by 14 (pmaddwd; s * 16384 drops out of the shift
 *     unchanged), with f = frac >> 2 below 16384;
 *   - the gain s * g >> 15 is pmaddwd of (s, x) with (g, 0);
 *   - clipping to 16 bits is packssdw.
 * The rates games use most, the card's own and half of it, have loops of
 * their own, which look at no fraction.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <mmintrin.h>
#include "mixk.h"

#define AI __attribute__((always_inline)) static inline

typedef uint16_t u16u __attribute__((aligned(1), may_alias));
typedef uint32_t u32u __attribute__((aligned(1), may_alias));
typedef __m64 m64u __attribute__((aligned(1), may_alias));
typedef __m64 m64a __attribute__((may_alias));

/* How a run goes through the buffer. UNIT: the card's rate, frame by
 * frame. HALF: half of it (11 kHz sound on a 22 kHz card), every second
 * frame lies in the middle of two. LERP: any rate. NEAR: any rate without
 * interpolation, or whole steps, which need none. */
enum { UNIT, HALF, LERP, NEAR };

/* The two gains for pmaddwd, which adds two products: a sample in the
 * even word or the odd one, and the shift that ends the multiplication.
 * 32768 does not fit a signed word: then both sides have it (mixk.h). */
struct gains { __m64 even, odd, shift; };

AI struct gains gains_of(const struct mixsrc *s)
{
    int unity = s->gl == 32768;
    int gl = unity ? 16384 : s->gl, gr = unity ? 16384 : s->gr;
    return (struct gains){ _mm_set_pi32(gr, gl), _mm_set_pi32(gr << 16, gl << 16), _mm_cvtsi32_si64(unity ? 14 : 15) };
}

/* one frame: x has left and right in the words that g names */
AI void add(int32_t *acc, __m64 x, __m64 g, __m64 shift)
{
    *(m64a *)acc = _mm_add_pi32(_mm_sra_pi32(_mm_madd_pi16(x, g), shift), *(m64a *)acc);
}

/* four words of sound: four frames of mono, or two of stereo */
AI void add_words(int32_t *acc, __m64 x, const int ch, const struct gains *g)
{
    if (ch == 1) {
        __m64 lo = _mm_unpacklo_pi32(x, x), hi = _mm_unpackhi_pi32(x, x);   /* (0, 1, 0, 1), (2, 3, 2, 3) */
        add(acc, lo, g->even, g->shift);
        add(acc + 2, lo, g->odd, g->shift);
        add(acc + 4, hi, g->even, g->shift);
        add(acc + 6, hi, g->odd, g->shift);
    } else {
        add(acc, _mm_unpacklo_pi16(x, x), g->even, g->shift);
        add(acc + 2, _mm_unpackhi_pi16(x, x), g->even, g->shift);
    }
}

/* four samples as words. 8-bit ones become (b - 128) * 256: the byte in
 * the high half, less 8000h */
AI __m64 four(const uint8_t *p, const int bits)
{
    if (bits == 16)
        return *(const m64u *)p;
    return _mm_xor_si64(_mm_unpacklo_pi8(_mm_setzero_si64(), _mm_cvtsi32_si64((int)*(const u32u *)p)),
                        _mm_set1_pi16((short)0x8000));
}

/* two samples, in the low words */
AI __m64 two(const uint8_t *p, const int bits)
{
    if (bits == 16)
        return _mm_cvtsi32_si64((int)*(const u32u *)p);
    return _mm_xor_si64(_mm_unpacklo_pi8(_mm_setzero_si64(), _mm_cvtsi32_si64(*(const u16u *)p)),
                        _mm_set1_pi16((short)0x8000));
}

/* k frames, a multiple of 8 / ch */
AI void run_unit(const struct mixsrc *s, int32_t *acc, uint32_t k, const int bits, const int ch)
{
    const struct gains g = gains_of(s);
    const uint8_t *m = s->mem + s->idx * (uint32_t)(bits / 8 * ch);
    for (const int32_t *end = acc + 2 * k; acc != end; acc += 16 / ch, m += bits) {
        add_words(acc, four(m, bits), ch, &g);
        add_words(acc + 8 / ch, four(m + bits / 2, bits), ch, &g);
    }
}

/* k frames from one that lies on a frame of the buffer, a multiple of
 * 8 / ch. The middle of a and b is rounded down, as the shift does:
 * (a & b) + ((a ^ b) >> 1) */
AI void run_half(const struct mixsrc *s, int32_t *acc, uint32_t k, const int bits, const int ch)
{
    const struct gains g = gains_of(s);
    const uint8_t *m = s->mem + s->idx * (uint32_t)(bits / 8 * ch);
    for (const int32_t *end = acc + 2 * k; acc != end; acc += 16 / ch, m += bits / 2) {
        __m64 a = four(m, bits), b = four(m + bits / 8 * ch, bits);
        __m64 mid = _mm_add_pi16(_mm_and_si64(a, b), _mm_srai_pi16(_mm_xor_si64(a, b), 1));
        if (ch == 1) {
            add_words(acc, _mm_unpacklo_pi16(a, mid), 1, &g);
            add_words(acc + 8, _mm_unpackhi_pi16(a, mid), 1, &g);
        } else {
            add_words(acc, _mm_unpacklo_pi32(a, mid), 2, &g);
            add_words(acc + 4, _mm_unpackhi_pi32(a, mid), 2, &g);
        }
    }
}

/* k frames, even, at any rate. The weights 16384 - f and f of two frames
 * come from words that hold ~frac and frac and wrap at 1.0 by themselves:
 * (~frac >> 2) + 1 is 16384 - (frac >> 2). */
AI void run_lerp(const struct mixsrc *s, int32_t *acc, uint32_t k, const int bits, const int ch)
{
    const struct gains g = gains_of(s);
    const int fb = bits / 8 * ch;
    const uint8_t *m = s->mem + s->idx * (uint32_t)fb;
    uint32_t rel = s->frac;
    const uint32_t step = s->step;
    const int fa = (int)rel, fn = (int)(rel + step), up = (int)(step * 2);
    __m64 f = _mm_set_pi16((short)fn, (short)~fn, (short)fa, (short)~fa);
    const __m64 inc = _mm_set_pi16((short)up, (short)-up, (short)up, (short)-up), one = _mm_set1_pi32(1);
    for (const int32_t *end = acc + 2 * k; acc != end; acc += 4) {
        const uint8_t *pa = m + (rel >> 16) * (uint32_t)fb;
        rel += step;
        const uint8_t *pb = m + (rel >> 16) * (uint32_t)fb;
        rel += step;
        __m64 w = _mm_add_pi16(_mm_srli_pi16(f, 2), one);
        f = _mm_add_pi16(f, inc);
        if (ch == 1) {
            __m64 x = _mm_srai_pi32(_mm_madd_pi16(_mm_unpacklo_pi32(two(pa, bits), two(pb, bits)), w), 14);
            add(acc, _mm_unpacklo_pi32(x, x), g.even, g.shift);
            add(acc + 2, _mm_unpackhi_pi32(x, x), g.even, g.shift);
        } else {
            __m64 a = four(pa, bits), b = four(pb, bits);       /* (L, R, L', R') to (L, L', R, R') */
            a = _mm_unpacklo_pi16(a, _mm_unpackhi_pi32(a, a));
            b = _mm_unpacklo_pi16(b, _mm_unpackhi_pi32(b, b));
            add(acc, _mm_srai_pi32(_mm_madd_pi16(a, _mm_unpacklo_pi32(w, w)), 14), g.even, g.shift);
            add(acc + 2, _mm_srai_pi32(_mm_madd_pi16(b, _mm_unpackhi_pi32(w, w)), 14), g.even, g.shift);
        }
    }
}

/* k frames, even, the nearest frame at any rate */
AI void run_near(const struct mixsrc *s, int32_t *acc, uint32_t k, const int bits, const int ch)
{
    const struct gains g = gains_of(s);
    const int fb = bits / 8 * ch;
    const uint8_t *m = s->mem + s->idx * (uint32_t)fb;
    uint32_t rel = s->frac;
    const uint32_t step = s->step;
    for (const int32_t *end = acc + 2 * k; acc != end; acc += 4) {
        const uint8_t *p[2];
        p[0] = m + (rel >> 16) * (uint32_t)fb;
        rel += step;
        p[1] = m + (rel >> 16) * (uint32_t)fb;
        rel += step;
        for (int i = 0; i < 2; i++) {
            __m64 x;
            if (ch == 2)
                x = two(p[i], bits);
            else
                x = _mm_cvtsi32_si64(bits == 16 ? *(const u16u *)p[i] : (*p[i] ^ 0x80) << 8);
            add(acc + 2 * i, ch == 2 ? _mm_unpacklo_pi16(x, x) : _mm_unpacklo_pi32(x, x), g.even, g.shift);
        }
    }
}

#define RUN(b, c, how)                                                                                       \
    static void how##_##b##_##c(const struct mixsrc *s, int32_t *acc, uint32_t k) { how(s, acc, k, b, c); }
#define RUNS(b, c) RUN(b, c, run_unit) RUN(b, c, run_half) RUN(b, c, run_lerp) RUN(b, c, run_near)
RUNS(8, 1) RUNS(8, 2) RUNS(16, 1) RUNS(16, 2)

typedef void (*run_fn)(const struct mixsrc *, int32_t *, uint32_t);
#define ROW(b, c) { run_unit_##b##_##c, run_half_##b##_##c, run_lerp_##b##_##c, run_near_##b##_##c }
static const run_fn runs[4][4] = { ROW(8, 1), ROW(8, 2), ROW(16, 1), ROW(16, 2) };

uint32_t mixk_mmx(struct mixsrc *s, int32_t *acc, uint32_t n)
{
    if (mixk_wide(s))
        return mixk_c(s, acc, n);
    s->ended = 0;
    const run_fn *f = runs[(s->bits == 16) * 2 + (s->ch == 2)];
    /* the way for this rate, and the frames it takes at a time; what is
     * left over goes in twos the general way, and then one by one */
    int any = s->lerp && ((s->step & 0xFFFF) || s->frac >= 4) ? LERP : NEAR, fast = any;
    uint32_t grain = 2;
    if (any == LERP && s->step == 32768 && !(s->frac & 0x7FFC)) {
        fast = HALF;
        grain = 8u / s->ch;
    } else if (any == NEAR && s->step == 65536) {
        fast = UNIT;
        grain = 8u / s->ch;
    }
    uint32_t done = 0;
    while (done < n) {
        uint32_t k = mixk_safe(s, n - done);
        if (fast == HALF && s->frac & 0x8000)
            k = 0;                      /* one, and the next lies on a frame */
        if (k >= grain) {
            k &= ~(grain - 1);
            f[fast](s, acc + 2 * done, k);
        } else if (k >= 2) {
            k = 2;
            f[any](s, acc + 2 * done, k);
        } else {
            mixk_one(s, acc + 2 * done);
            k = 1;
        }
        done += k;
        if (!mixk_after(s, k))
            break;
    }
    _mm_empty();
    return done;
}

void twice_mmx(const int32_t *half, int32_t *acc, uint32_t n, int lerp)
{
    if (!lerp) {
        twice_c(half, acc, n, 0);
        return;
    }
    __m64 a = *(const m64a *)half;
    for (const int32_t *end = acc + 2 * n; acc != end; acc += 4) {
        half += 2;
        __m64 b = *(const m64a *)half;
        *(m64a *)acc = _mm_add_pi32(*(m64a *)acc, a);
        *(m64a *)(acc + 2) = _mm_add_pi32(*(m64a *)(acc + 2), _mm_srai_pi32(_mm_add_pi32(a, b), 1));
        a = b;
    }
    _mm_empty();
}

/* two frames at a time: 16 bits by packssdw, 8 bits from those by the
 * high byte plus 80h; mono is (L + R) >> 1 */
void putk_mmx(const int32_t *acc, uint8_t *dst, uint32_t n, int bits, int ch)
{
    const __m64 x80 = _mm_set1_pi8((char)0x80);
    uint32_t i = 0;
    if (bits == 16 && ch == 2)          /* what the card nearly always has */
        for (const int32_t *end = acc + 2 * (n & ~3u); acc != end; i += 4, acc += 8, dst += 16) {
            *(m64u *)dst = _mm_packs_pi32(*(const m64a *)acc, *(const m64a *)(acc + 2));
            *(m64u *)(dst + 8) = _mm_packs_pi32(*(const m64a *)(acc + 4), *(const m64a *)(acc + 6));
        }
    for (; i + 2 <= n; i += 2, acc += 4) {
        __m64 a = *(const m64a *)acc, b = *(const m64a *)(acc + 2), w;
        if (ch == 2) {
            w = _mm_packs_pi32(a, b);   /* La Ra Lb Rb */
        } else {
            __m64 mo = _mm_srai_pi32(_mm_add_pi32(_mm_unpacklo_pi32(a, b), _mm_unpackhi_pi32(a, b)), 1);
            w = _mm_packs_pi32(mo, mo); /* Ma Mb */
        }
        if (bits == 16) {
            if (ch == 2) {
                *(m64u *)dst = w;
                dst += 8;
            } else {
                *(u32u *)dst = (uint32_t)_mm_cvtsi64_si32(w);
                dst += 4;
            }
        } else {
            __m64 b8 = _mm_xor_si64(_mm_packs_pi16(_mm_srai_pi16(w, 8), _mm_setzero_si64()), x80);
            uint32_t v = (uint32_t)_mm_cvtsi64_si32(b8);
            if (ch == 2) {
                *(u32u *)dst = v;
                dst += 4;
            } else {
                *(u16u *)dst = (uint16_t)v;
                dst += 2;
            }
        }
    }
    _mm_empty();
    if (i < n)
        putk_c(acc, dst, n - i, bits, ch);
}
