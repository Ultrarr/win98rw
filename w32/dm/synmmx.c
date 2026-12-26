/* The synthesizer's inner loops with MMX (synk.h); called only when CPUID
 * reports it. The interpolation is pmaddwd of (a, b) with (16384 - f, f),
 * and the gains lie in one register as two 32-bit numbers: shifted right
 * by 8 they are words, with nothing in the high ones, for pmaddwd.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <mmintrin.h>
#include "synk.h"

typedef uint32_t u32u __attribute__((aligned(1), may_alias));
typedef __m64 m64u __attribute__((aligned(1), may_alias));

/* x: the sample in both halves */
__attribute__((always_inline)) static inline void add(int32_t *acc, __m64 x, __m64 g)
{
    *(m64u *)acc = _mm_add_pi32(_mm_srai_pi32(_mm_madd_pi16(x, _mm_srai_pi32(g, 8)), 15), *(m64u *)acc);
}

void synk_run_mmx(struct synk *k, int32_t *acc, uint32_t n)
{
    if (k->inc > 0xFFFFFF) {            /* n steps have to fit 32 bits (the engine's blocks have 32 samples) */
        synk_run_c(k, acc, n);
        return;
    }
    uint32_t rel = k->frac;
    const uint32_t inc = k->inc;
    const int16_t *d = k->data + k->pos;
    const int fa = (int)rel, fb = (int)(rel + inc), up = (int)(inc * 2);
    /* ~frac and frac of two samples; they wrap at 1.0 by themselves, and
     * (~frac >> 2) + 1 is 16384 - (frac >> 2) */
    __m64 f = _mm_set_pi16((short)fb, (short)~fb, (short)fa, (short)~fa);
    const __m64 finc = _mm_set_pi16((short)up, (short)-up, (short)up, (short)-up), one = _mm_set1_pi32(1);
    __m64 g = _mm_set_pi32(k->gr, k->gl);
    const __m64 dg = _mm_set_pi32(k->dgr, k->dgl);
    for (const int32_t *end = acc + 2 * (n & ~1u); acc != end; acc += 4) {
        __m64 x = _mm_cvtsi32_si64((int)*(const u32u *)(d + (rel >> 16)));
        rel += inc;
        x = _mm_unpacklo_pi32(x, _mm_cvtsi32_si64((int)*(const u32u *)(d + (rel >> 16))));
        rel += inc;
        x = _mm_srai_pi32(_mm_madd_pi16(x, _mm_add_pi32(_mm_srli_pi16(f, 2), one)), 14);
        f = _mm_add_pi16(f, finc);
        add(acc, _mm_unpacklo_pi32(x, x), g);
        g = _mm_add_pi32(g, dg);
        add(acc + 2, _mm_unpackhi_pi32(x, x), g);
        g = _mm_add_pi32(g, dg);
    }
    k->pos += rel >> 16;
    k->frac = rel & 0xFFFF;
    k->gl = _mm_cvtsi64_si32(g);
    k->gr = _mm_cvtsi64_si32(_mm_srli_si64(g, 32));
    if (n & 1)
        synk_run_c(k, acc, 1);
}

void synk_clip_mmx(const int32_t *acc, int16_t *out, uint32_t n)
{
    for (; n >= 4; n -= 4, acc += 4, out += 4)
        *(m64u *)out = _mm_packs_pi32(*(const m64u *)acc, *(const m64u *)(acc + 2));
    synk_clip_c(acc, out, n);
}

void synk_end_mmx(void) { _mm_empty(); }
