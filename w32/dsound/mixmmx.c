/* The mixer's MMX kernels (mixk.h), for the Pentium MMX, Pentium II/III
 * and the Crusoe; built with -mmmx in every CPU build and called only
 * when CPUID reports MMX. Two output frames per step. They compute
 * exactly what the integer kernels (mixk.c) compute:
 *   - the interpolation s + ((s' - s) * f >> 14) is s * (16384 - f) + s' * f
 *     shifted right by 14 (pmaddwd; s * 16384 drops out of the shift
 *     unchanged), with f = frac >> 2 below 16384;
 *   - the gain s * g >> 15 with g up to 32768, which does not fit a
 *     signed word, is pmaddwd of (s, s) with (g / 2, g - g / 2);
 *   - the fractions of the two frames run in two words that wrap at 1.0
 *     by themselves (paddw), as frac & 0xFFFF does;
 *   - clipping to 16 bits is packssdw.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <mmintrin.h>
#include "mixk.h"

#define AI __attribute__((always_inline)) static inline

typedef uint16_t u16u __attribute__((aligned(1), may_alias));
typedef uint32_t u32u __attribute__((aligned(1), may_alias));
typedef __m64 m64u __attribute__((aligned(1), may_alias));
typedef __m64 m64a __attribute__((may_alias));

/* the words of one or two frames: (L, R) of a frame; with the next frame
 * for the interpolation (L, L', R, R'). Mono gives L for R. 8-bit samples
 * become (b - 128) * 256 as unsigned bytes in the high half of a word
 * minus 8000h. */
AI __m64 load(const uint8_t *p, const int bits, const int ch, const int pair)
{
    const __m64 z = _mm_setzero_si64(), bias = _mm_set1_pi16((short)0x8000);
    int bytes = bits / 8 * ch * (pair ? 2 : 1);
    __m64 x;
    if (bytes == 8)
        x = *(const m64u *)p;
    else if (bytes == 4)
        x = _mm_cvtsi32_si64((int)*(const u32u *)p);
    else if (bytes == 2)
        x = _mm_cvtsi32_si64(*(const u16u *)p);
    else
        x = _mm_cvtsi32_si64(*p);
    if (bits == 8)
        x = _mm_sub_pi16(_mm_unpacklo_pi8(z, x), bias);
    if (pair && ch == 2)                /* (L, R, L', R') -> (L, L', R, R') */
        x = _mm_unpacklo_pi16(x, _mm_srli_si64(x, 32));
    else if (pair)                      /* (L, L') -> (L, L', L, L') */
        x = _mm_unpacklo_pi32(x, x);
    else if (ch == 1)                   /* (L) -> (L, L) */
        x = _mm_unpacklo_pi16(x, x);
    return x;
}

/* k (even) frames, no checks */
AI void run(const struct mixsrc *s, int32_t *acc, uint32_t k, const int bits, const int ch, const int lerp)
{
    const int fb = bits / 8 * ch;
    const uint8_t *m = s->mem + s->idx * (uint32_t)fb;
    uint32_t rel = s->frac, step = s->step;
    uint32_t gl = (uint32_t)s->gl, gr = (uint32_t)s->gr;
    const __m64 g = _mm_set_pi16((short)(gr - gr / 2), (short)(gr / 2), (short)(gl - gl / 2), (short)(gl / 2));
    const __m64 one = _mm_set1_pi16(16384);
    __m64 fv = _mm_set_pi16(0, 0, (short)(rel + step), (short)rel);
    const __m64 inc = _mm_set1_pi16((short)(step * 2));
    for (uint32_t t = 0; t < k; t += 2, acc += 4) {
        const uint8_t *pa = m + (rel >> 16) * fb, *pb = m + ((rel + step) >> 16) * fb;
        rel += step * 2;
        __m64 p;                        /* (La, Ra, Lb, Rb) */
        if (lerp) {
            __m64 f = _mm_srli_pi16(fv, 2);
            __m64 w = _mm_unpacklo_pi16(_mm_sub_pi16(one, f), f);  /* (1-fa, fa, 1-fb, fb) */
            fv = _mm_add_pi16(fv, inc);
            __m64 sa = _mm_madd_pi16(load(pa, bits, ch, 1), _mm_unpacklo_pi32(w, w));
            __m64 sb = _mm_madd_pi16(load(pb, bits, ch, 1), _mm_unpackhi_pi32(w, w));
            p = _mm_packs_pi32(_mm_srai_pi32(sa, 14), _mm_srai_pi32(sb, 14));
        } else {
            p = _mm_unpacklo_pi32(load(pa, bits, ch, 0), load(pb, bits, ch, 0));
        }
        __m64 oa = _mm_srai_pi32(_mm_madd_pi16(_mm_unpacklo_pi16(p, p), g), 15);
        __m64 ob = _mm_srai_pi32(_mm_madd_pi16(_mm_unpackhi_pi16(p, p), g), 15);
        *(m64a *)acc = _mm_add_pi32(*(m64a *)acc, oa);
        *(m64a *)(acc + 2) = _mm_add_pi32(*(m64a *)(acc + 2), ob);
    }
}

#define RUN(b, c, li)                                                                                        \
    static void run_##b##_##c##_##li(const struct mixsrc *s, int32_t *acc, uint32_t k) { run(s, acc, k, b, c, li); }
#define RUNS(b, c) RUN(b, c, 0) RUN(b, c, 1)
RUNS(8, 1) RUNS(8, 2) RUNS(16, 1) RUNS(16, 2)

typedef void (*run_fn)(const struct mixsrc *, int32_t *, uint32_t);
#define ROW(b, c) { run_##b##_##c##_0, run_##b##_##c##_1 }
static const run_fn runs[4][2] = { ROW(8, 1), ROW(8, 2), ROW(16, 1), ROW(16, 2) };

uint32_t mixk_mmx(struct mixsrc *s, int32_t *acc, uint32_t n)
{
    if (mixk_wide(s))
        return mixk_c(s, acc, n);
    s->ended = 0;
    run_fn f = runs[(s->bits == 16) * 2 + (s->ch == 2)][s->lerp];
    uint32_t done = 0;
    while (done < n) {
        uint32_t k = mixk_safe(s, n - done) & ~1u;
        if (k) {
            f(s, acc + 2 * done, k);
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

/* two frames at a time: 16 bits by packssdw, 8 bits from those by the
 * high byte plus 80h; mono is (L + R) >> 1 */
void putk_mmx(const int32_t *acc, uint8_t *dst, uint32_t n, int bits, int ch)
{
    const __m64 x80 = _mm_set1_pi8((char)0x80);
    uint32_t i = 0;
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
