/* Four colour channels at once, for the pixel loops: with MMX as the words
 * B G R A of a register, without it as two pairs (0x00RR00BB, 0x00AA00GG).
 * Both give the same results. A weight goes from 0 to 256 and every product
 * is shifted down by 8.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef FILTER_H
#define FILTER_H
#include "rast.h"

#ifdef __MMX__
#include <mmintrin.h>
typedef __m64 px;

/* weight w and 256 - w in all four words */
extern __m64 wtab[257][2];

/* a weight or colour kept in memory */
static inline px px_of(int r, int g, int b, int a) { return _mm_set_pi16((short)a, (short)r, (short)g, (short)b); }
static inline px px_unpack(DWORD c) { return _mm_unpacklo_pi8(_mm_cvtsi32_si64((int)c), _mm_setzero_si64()); }
static inline DWORD px_pack(px p) { return (DWORD)_mm_cvtsi64_si32(_mm_packs_pu16(p, p)); }
static inline int px_alpha(px p) { return _mm_cvtsi64_si32(_mm_srli_si64(p, 48)); }
static inline px px_and(px a, px b) { return _mm_and_si64(a, b); }
static inline px px_or(px a, px b) { return _mm_or_si64(a, b); }
/* sums below 65536 */
static inline px px_add(px a, px b) { return _mm_add_pi16(a, b); }
static inline px px_sub(px a, px b) { return _mm_sub_pi16(a, b); }
/* sums of colours, 255 at most */
static inline px px_adds(px a, px b) { return _mm_adds_pu8(a, b); }
static inline px px_mul(px a, px w) { return _mm_srli_pi16(_mm_mullo_pi16(a, w), 8); }
/* a colour as a weight: 255 becomes 256 */
static inline px px_weight(px p) { return _mm_add_pi16(p, _mm_srli_pi16(p, 7)); }
/* alpha in every channel */
static inline px px_aaaa(px p)
{
    p = _mm_unpackhi_pi16(p, p);
    return _mm_unpackhi_pi32(p, p);
}
/* a with weight w, b with the rest */
static inline px px_mix(px a, px b, int w)
{
    return _mm_srli_pi16(_mm_add_pi16(_mm_mullo_pi16(a, wtab[w][0]), _mm_mullo_pi16(b, wtab[w][1])), 8);
}
static inline px px_bilin(DWORD c00, DWORD c10, DWORD c01, DWORD c11, DWORD fx, DWORD fy)
{
    /* products stay under 65536: words, added without carry out */
    px top = px_mix(px_unpack(c10), px_unpack(c00), (int)fx), bot = px_mix(px_unpack(c11), px_unpack(c01), (int)fx);
    return px_mix(bot, top, (int)fy);
}

/* four interpolated channels, 16.16 each */
struct ramp {
    __m64 bg, ra, dbg, dra;
};
static inline __m64 ramp_pair(int lo, int hi) { return _mm_unpacklo_pi32(_mm_cvtsi32_si64(lo), _mm_cvtsi32_si64(hi)); }
static inline void ramp_init(struct ramp *p, int r, int g, int b, int a, int dr, int dg, int db, int da)
{
    p->bg = ramp_pair(b, g); p->ra = ramp_pair(r, a);
    p->dbg = ramp_pair(db, dg); p->dra = ramp_pair(dr, da);
}
static inline px ramp_at(const struct ramp *p) { return _mm_packs_pi32(_mm_srai_pi32(p->bg, 16), _mm_srai_pi32(p->ra, 16)); }
static inline void ramp_step(struct ramp *p)
{
    p->bg = _mm_add_pi32(p->bg, p->dbg);
    p->ra = _mm_add_pi32(p->ra, p->dra);
}
#define PX_END() _mm_empty()

#else
typedef struct { DWORD rb, ag; } px;

static inline px px_of(int r, int g, int b, int a) { return (px){ (DWORD)r << 16 | (DWORD)b, (DWORD)a << 16 | (DWORD)g }; }
static inline px px_unpack(DWORD c) { return (px){ c & 0xFF00FF, c >> 8 & 0xFF00FF }; }
static inline DWORD px_pack(px p) { return p.rb | p.ag << 8; }
static inline int px_alpha(px p) { return (int)(p.ag >> 16); }
static inline px px_and(px a, px b) { return (px){ a.rb & b.rb, a.ag & b.ag }; }
static inline px px_or(px a, px b) { return (px){ a.rb | b.rb, a.ag | b.ag }; }
static inline px px_add(px a, px b) { return (px){ a.rb + b.rb, a.ag + b.ag }; }
static inline px px_sub(px a, px b) { return (px){ a.rb - b.rb, a.ag - b.ag }; }
static inline DWORD px_sat(DWORD v)
{
    DWORD o = v >> 8 & 0x10001;
    return (v | ((o << 8) - o)) & 0xFF00FF;
}
static inline px px_adds(px a, px b) { return (px){ px_sat(a.rb + b.rb), px_sat(a.ag + b.ag) }; }
static inline DWORD px_mul2(DWORD a, DWORD w)
{
    return ((a >> 16) * (w >> 16) & 0xFF00) << 8 | (a & 0xFFFF) * (w & 0xFFFF) >> 8;
}
static inline px px_mul(px a, px w) { return (px){ px_mul2(a.rb, w.rb), px_mul2(a.ag, w.ag) }; }
static inline px px_weight(px p) { return (px){ p.rb + (p.rb >> 7 & 0x10001), p.ag + (p.ag >> 7 & 0x10001) }; }
static inline px px_aaaa(px p)
{
    DWORD a = (p.ag >> 16) * 0x10001;
    return (px){ a, a };
}
static inline px px_mix(px a, px b, int w)
{
    DWORD i = 256 - (DWORD)w;
    return (px){ (a.rb * (DWORD)w + b.rb * i) >> 8 & 0xFF00FF, (a.ag * (DWORD)w + b.ag * i) >> 8 & 0xFF00FF };
}
static inline px px_bilin(DWORD c00, DWORD c10, DWORD c01, DWORD c11, DWORD fx, DWORD fy)
{
    return px_unpack(lerp4(c00, c10, c01, c11, fx, fy));
}

struct ramp {
    int r, g, b, a, dr, dg, db, da;
};
static inline void ramp_init(struct ramp *p, int r, int g, int b, int a, int dr, int dg, int db, int da)
{
    *p = (struct ramp){ r, g, b, a, dr, dg, db, da };
}
static inline px ramp_at(const struct ramp *p)
{
    return (px){ ((DWORD)p->r & 0xFF0000) | (DWORD)p->b >> 16, ((DWORD)p->a & 0xFF0000) | (DWORD)p->g >> 16 };
}
static inline void ramp_step(struct ramp *p) { p->r += p->dr; p->g += p->dg; p->b += p->db; p->a += p->da; }
#define PX_END() ((void)0)
#endif
#endif
