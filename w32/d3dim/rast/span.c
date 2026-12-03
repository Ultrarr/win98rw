/* Software rasterizer: the pixel loops.
 *
 * span_generic does everything the device reports (texture stages,
 * colour key, alpha test, specular, fog, every blend factor and depth
 * function) one pixel at a time. The common cases have loops of their
 * own, generated from one macro with the state as constants so the
 * compiler drops what a case does not need: a 16-bit (565, 555) or 32-bit
 * target; no depth buffer or a 16-bit one tested with LESS/LESSEQUAL,
 * written or not; no texture, a texture modulated with the vertex colour
 * or a texture alone (wrapped power-of-two textures, point sampled); no
 * blending, alpha blending or adding. The textured loops come in a
 * point-sampled and a bilinear version; with MMX (the Pentium MMX and
 * Pentium II builds) the bilinear filter works on all four channels of a
 * texel at once, with the same arithmetic and results as the C version.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "rast.h"
#ifdef __MMX__
#include <mmintrin.h>
#endif

/* ------------------------------------------------------------- helpers */

static inline int clamp255(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

DWORD z_value(const struct swctx *c, DWORD z30)
{
    if (c->zdepth <= 30)
        return (z30 >> (30 - c->zdepth)) << c->zlo;
    return (z30 << (c->zdepth - 30)) & c->zmask;
}

static inline int zcmp(DWORD f, DWORD a, DWORD b)
{
    switch (f) {
    case D3DCMP_NEVER: return 0;
    case D3DCMP_LESS: return a < b;
    case D3DCMP_EQUAL: return a == b;
    case D3DCMP_LESSEQUAL: return a <= b;
    case D3DCMP_GREATER: return a > b;
    case D3DCMP_NOTEQUAL: return a != b;
    case D3DCMP_GREATEREQUAL: return a >= b;
    default: return 1;
    }
}

DWORD pack_color(const struct target *t, DWORD argb)
{
    DWORD r = (argb >> 16) & 255, g = (argb >> 8) & 255, b = argb & 255;
    if (t->is8)
        return pal8_index(t->pal, (int)r, (int)g, (int)b);
    return (r >> (8 - t->r_bits)) << t->r_sh | (g >> (8 - t->g_bits)) << t->g_sh | (b >> (8 - t->b_bits)) << t->b_sh |
           t->amask;
}

static inline void unpack_dst(const struct target *t, const BYTE *p, int o[4])
{
    if (t->is8) {
        DWORD c = t->pal->argb[*p];
        o[0] = (int)((c >> 16) & 255); o[1] = (int)((c >> 8) & 255); o[2] = (int)(c & 255); o[3] = 255;
        return;
    }
    DWORD v = t->bpp == 2 ? *(const WORD *)p : t->bpp == 3 ? (DWORD)p[0] | (DWORD)p[1] << 8 | (DWORD)p[2] << 16
                                                            : *(const DWORD *)p;
    int r = (int)((v >> t->r_sh) & ((1u << t->r_bits) - 1)) << (8 - t->r_bits);
    int g = (int)((v >> t->g_sh) & ((1u << t->g_bits) - 1)) << (8 - t->g_bits);
    int b = (int)((v >> t->b_sh) & ((1u << t->b_bits) - 1)) << (8 - t->b_bits);
    /* widen: repeat the top bits */
    o[0] = r | r >> t->r_bits;
    o[1] = g | g >> t->g_bits;
    o[2] = b | b >> t->b_bits;
    o[3] = 255;
}

void pixel_write(struct swctx *c, BYTE *p, const int col[4])
{
    const struct target *t = &c->t;
    if (t->is8) {
        *p = pal8_index(t->pal, col[0], col[1], col[2]);
        return;
    }
    DWORD v = (DWORD)(col[0] >> (8 - t->r_bits)) << t->r_sh | (DWORD)(col[1] >> (8 - t->g_bits)) << t->g_sh |
              (DWORD)(col[2] >> (8 - t->b_bits)) << t->b_sh | t->amask;
    switch (t->bpp) {
    case 2: *(WORD *)p = (WORD)v; break;
    case 3: p[0] = (BYTE)v; p[1] = (BYTE)(v >> 8); p[2] = (BYTE)(v >> 16); break;
    default: *(DWORD *)p = v; break;
    }
}

/* ------------------------------------------------------ texture stages */

static inline void arg(DWORD a, int o[4], const int cur[4], const int dif[4], const int spc[4], const int tex[4],
                       DWORD tf)
{
    const int *s;
    int t[4];
    switch (a & D3DTA_SELECTMASK) {
    case D3DTA_DIFFUSE: s = dif; break;
    case D3DTA_TEXTURE: s = tex; break;
    case D3DTA_TFACTOR:
        t[0] = (int)((tf >> 16) & 255); t[1] = (int)((tf >> 8) & 255); t[2] = (int)(tf & 255); t[3] = (int)(tf >> 24);
        s = t;
        break;
    case D3DTA_SPECULAR: s = spc; break;
    default: s = cur; break;
    }
    o[0] = s[0]; o[1] = s[1]; o[2] = s[2]; o[3] = s[3];
    if (a & D3DTA_COMPLEMENT)
        for (int i = 0; i < 4; i++)
            o[i] = 255 - o[i];
    if (a & D3DTA_ALPHAREPLICATE)
        o[0] = o[1] = o[2] = o[3];
}

#define MUL(a, b) (((a) * (b) + 127) / 255)

/* one channel group (rgb: i = 0..2, alpha: i = 3) of an operation */
static void op(DWORD o, const int a1[4], const int a2[4], int res[4], int lo, int hi, const int cur[4],
               const int dif[4], const int tex[4], DWORD tf)
{
    for (int i = lo; i < hi; i++) {
        int x = a1[i], y = a2[i], r;
        switch (o) {
        case D3DTOP_SELECTARG1: case D3DTOP_PREMODULATE: r = x; break;
        case D3DTOP_SELECTARG2: r = y; break;
        case D3DTOP_MODULATE: r = MUL(x, y); break;
        case D3DTOP_MODULATE2X: r = MUL(x, y) * 2; break;
        case D3DTOP_MODULATE4X: r = MUL(x, y) * 4; break;
        case D3DTOP_ADD: r = x + y; break;
        case D3DTOP_ADDSIGNED: r = x + y - 128; break;
        case D3DTOP_ADDSIGNED2X: r = (x + y - 128) * 2; break;
        case D3DTOP_SUBTRACT: r = x - y; break;
        case D3DTOP_ADDSMOOTH: r = x + y - MUL(x, y); break;
        case D3DTOP_BLENDDIFFUSEALPHA: r = MUL(x, dif[3]) + MUL(y, 255 - dif[3]); break;
        case D3DTOP_BLENDTEXTUREALPHA: r = MUL(x, tex[3]) + MUL(y, 255 - tex[3]); break;
        case D3DTOP_BLENDFACTORALPHA: { int fa = (int)(tf >> 24); r = MUL(x, fa) + MUL(y, 255 - fa); break; }
        case D3DTOP_BLENDTEXTUREALPHAPM: r = x + MUL(y, 255 - tex[3]); break;
        case D3DTOP_BLENDCURRENTALPHA: r = MUL(x, cur[3]) + MUL(y, 255 - cur[3]); break;
        case D3DTOP_MODULATEALPHA_ADDCOLOR: r = i < 3 ? x + MUL(a1[3], y) : x; break;
        case D3DTOP_MODULATECOLOR_ADDALPHA: r = i < 3 ? MUL(x, y) + a1[3] : x; break;
        case D3DTOP_MODULATEINVALPHA_ADDCOLOR: r = i < 3 ? MUL(255 - a1[3], y) + x : x; break;
        case D3DTOP_MODULATEINVCOLOR_ADDALPHA: r = i < 3 ? MUL(255 - x, y) + a1[3] : x; break;
        case D3DTOP_DOTPRODUCT3: {
            int dp = ((a1[0] - 128) * (a2[0] - 128) + (a1[1] - 128) * (a2[1] - 128) + (a1[2] - 128) * (a2[2] - 128)) / 32;
            r = dp;
            break;
        }
        default: r = cur[i]; break;     /* bump mapping and the rest: pass through */
        }
        res[i] = clamp255(r);
    }
}

/* the texture-stage cascade; returns 0 when a keyed texel discards the pixel */
static int stages(struct swctx *c, const struct span *s, const int dif[4], const int spc[4], int cur[4])
{
    cur[0] = dif[0]; cur[1] = dif[1]; cur[2] = dif[2]; cur[3] = dif[3];
    DWORD tf = c->rs[D3DRENDERSTATE_TEXTUREFACTOR];
    for (int st = 0; st < c->nstages; st++) {
        const DWORD *t = c->tss[st];
        int tex[4] = { 255, 255, 255, 255 };
        int has_tex = st < 2 && c->tex[st];
        int uses_tex = (t[D3DTSS_COLORARG1] & D3DTA_SELECTMASK) == D3DTA_TEXTURE ||
                       (t[D3DTSS_COLORARG2] & D3DTA_SELECTMASK) == D3DTA_TEXTURE ||
                       (t[D3DTSS_ALPHAARG1] & D3DTA_SELECTMASK) == D3DTA_TEXTURE ||
                       (t[D3DTSS_ALPHAARG2] & D3DTA_SELECTMASK) == D3DTA_TEXTURE ||
                       t[D3DTSS_COLOROP] == D3DTOP_BLENDTEXTUREALPHA || t[D3DTSS_COLOROP] == D3DTOP_BLENDTEXTUREALPHAPM;
        if (uses_tex) {
            if (!has_tex)
                continue;                       /* a stage without its texture passes the colour on (our choice) */
            const struct swtex *tx = c->tex[st];
            tex_sample(s->lv[st], t, tx->keyed, s->lin[st], s->u[st], s->v[st], tex);
            if (s->lv2[st] && tex[3] >= 0) {
                /* linear mipmap filter: the next level, weighted */
                int t2[4], f = s->mipf[st];
                tex_sample(s->lv2[st], t, tx->keyed, s->lin[st], s->u[st] >> 1, s->v[st] >> 1, t2);
                if (t2[3] >= 0)
                    for (int i = 0; i < 4; i++)
                        tex[i] += ((t2[i] - tex[i]) * f) >> 8;
            }
            if (tex[3] < 0) {
                if (c->ck)
                    return 0;
                tex[0] = tex[1] = tex[2] = tex[3] = 0;
            }
        }
        int a1[4], a2[4], res[4];
        DWORD cop = t[D3DTSS_COLOROP], aop = t[D3DTSS_ALPHAOP];
        arg(t[D3DTSS_COLORARG1], a1, cur, dif, spc, tex, tf);
        arg(t[D3DTSS_COLORARG2], a2, cur, dif, spc, tex, tf);
        op(cop, a1, a2, res, 0, 3, cur, dif, tex, tf);
        if (cop == D3DTOP_DOTPRODUCT3) {
            res[3] = res[0];
        } else if (aop == D3DTOP_DISABLE) {
            res[3] = cur[3];
        } else {
            arg(t[D3DTSS_ALPHAARG1], a1, cur, dif, spc, tex, tf);
            arg(t[D3DTSS_ALPHAARG2], a2, cur, dif, spc, tex, tf);
            op(aop, a1, a2, res, 3, 4, cur, dif, tex, tf);
        }
        cur[0] = res[0]; cur[1] = res[1]; cur[2] = res[2]; cur[3] = res[3];
    }
    return 1;
}

static inline int blend_factor(DWORD f, int i, const int src[4], const int dst[4])
{
    switch (f) {
    case D3DBLEND_ZERO: return 0;
    case D3DBLEND_ONE: return 255;
    case D3DBLEND_SRCCOLOR: return src[i];
    case D3DBLEND_INVSRCCOLOR: return 255 - src[i];
    case D3DBLEND_SRCALPHA: return src[3];
    case D3DBLEND_INVSRCALPHA: return 255 - src[3];
    case D3DBLEND_DESTALPHA: return dst[3];
    case D3DBLEND_INVDESTALPHA: return 255 - dst[3];
    case D3DBLEND_DESTCOLOR: return dst[i];
    case D3DBLEND_INVDESTCOLOR: return 255 - dst[i];
    case D3DBLEND_SRCALPHASAT: {
        int a = src[3], b = 255 - dst[3];
        return i == 3 ? 255 : a < b ? a : b;
    }
    default: return 255;
    }
}

/* ------------------------------------------------------- generic loop */

/* a stencil operation on the value v (bits: the stencil's mask) */
static inline DWORD stencil_op(DWORD op, DWORD v, DWORD ref, DWORD bits)
{
    switch (op) {
    case D3DSTENCILOP_ZERO: return 0;
    case D3DSTENCILOP_REPLACE: return ref & bits;
    case D3DSTENCILOP_INCRSAT: return v < bits ? v + 1 : bits;
    case D3DSTENCILOP_DECRSAT: return v ? v - 1 : 0;
    case D3DSTENCILOP_INVERT: return ~v & bits;
    case D3DSTENCILOP_INCR: return (v + 1) & bits;
    case D3DSTENCILOP_DECR: return (v - 1) & bits;
    default: return v;
    }
}

void span_generic(struct span *in)
{
    struct span l = *in, *s = &l;       /* the caller steps the span itself */
    struct swctx *c = s->c;
    int bpp = c->t.bpp, zb = c->zbytes;
    BYTE *d = s->dst, *zp = s->zp;
    DWORD zf = c->rs[D3DRENDERSTATE_ZFUNC];
    DWORD fc = c->fogcolor;
    int fr = (int)((fc >> 16) & 255), fg = (int)((fc >> 8) & 255), fb = (int)(fc & 255);
    DWORD sb = c->srcblend, db = c->dstblend;
    if (sb == D3DBLEND_BOTHSRCALPHA) { sb = D3DBLEND_SRCALPHA; db = D3DBLEND_INVSRCALPHA; }
    else if (sb == D3DBLEND_BOTHINVSRCALPHA) { sb = D3DBLEND_INVSRCALPHA; db = D3DBLEND_SRCALPHA; }
    /* stencil: the test and the operations work on the value shifted down */
    int st_on = c->stencil;
    DWORD sbits = c->smask >> c->slo;
    DWORD sref = c->rs[D3DRENDERSTATE_STENCILREF] & sbits, smsk = c->rs[D3DRENDERSTATE_STENCILMASK] & sbits;
    DWORD swm = (c->rs[D3DRENDERSTATE_STENCILWRITEMASK] & sbits) << c->slo;
    DWORD sfunc = c->rs[D3DRENDERSTATE_STENCILFUNC];
    for (int i = 0; i < s->n; i++, d += bpp, zp += zb) {
        DWORD zv = 0, word = 0;
        int zpass = 1;
        if (zb) {
            zv = z_value(c, s->z);
            word = zb == 2 ? *(WORD *)zp : *(DWORD *)zp;
            if (c->ztest)
                zpass = zcmp(zf, zv, word & c->zmask);
            /* without the stencil the depth test comes first: cheaper */
            if (!zpass && !st_on)
                goto next;
        }
        int dif[4] = { clamp255(s->r >> 16), clamp255(s->g >> 16), clamp255(s->b >> 16), clamp255(s->a >> 16) };
        int spc[4] = { clamp255(s->sr >> 16), clamp255(s->sg >> 16), clamp255(s->sb >> 16), clamp255(s->f >> 16) };
        int col[4];
        if (!stages(c, s, dif, spc, col))
            goto next;
        if (c->atest && !zcmp(c->afunc, (DWORD)col[3], c->aref))
            goto next;
        if (st_on) {
            /* stencil test, then the depth test; each outcome has its operation */
            DWORD sv = (word & c->smask) >> c->slo, op;
            int spass = zcmp(sfunc, sref & smsk, sv & smsk);
            op = !spass ? c->rs[D3DRENDERSTATE_STENCILFAIL] : !zpass ? c->rs[D3DRENDERSTATE_STENCILZFAIL]
                                                                    : c->rs[D3DRENDERSTATE_STENCILPASS];
            DWORD nv = stencil_op(op, sv, sref, sbits) << c->slo;
            word = (word & ~swm) | (nv & swm);
            if (!spass || !zpass) {
                if (zb == 2) *(WORD *)zp = (WORD)word; else *(DWORD *)zp = word;
                goto next;
            }
        }
        if (c->spec) {
            col[0] = clamp255(col[0] + spc[0]);
            col[1] = clamp255(col[1] + spc[1]);
            col[2] = clamp255(col[2] + spc[2]);
        }
        if (c->fog) {
            int f = spc[3];
            col[0] = (col[0] * f + fr * (255 - f) + 127) / 255;
            col[1] = (col[1] * f + fg * (255 - f) + 127) / 255;
            col[2] = (col[2] * f + fb * (255 - f) + 127) / 255;
        }
        if (c->blend) {
            int dst[4];
            unpack_dst(&c->t, d, dst);
            for (int k = 0; k < 3; k++)
                col[k] = clamp255(MUL(col[k], blend_factor(sb, k, col, dst)) + MUL(dst[k], blend_factor(db, k, col, dst)));
        }
        pixel_write(c, d, col);
        if (zb && (c->zwrite || st_on)) {
            if (c->zwrite)
                word = (word & ~c->zmask) | zv;
            if (zb == 2)
                *(WORD *)zp = (WORD)word;
            else
                *(DWORD *)zp = word;
        }
    next:
        s->z += (DWORD)s->dz;
        s->r += s->dr; s->g += s->dg; s->b += s->db; s->a += s->da;
        s->sr += s->dsr; s->sg += s->dsg; s->sb += s->dsb; s->f += s->df;
        s->u[0] += s->du[0]; s->v[0] += s->dv[0];
        s->u[1] += s->du[1]; s->v[1] += s->dv[1];
    }
}

/* ---------------------------------------------------- specialised loops */

enum { TG_565, TG_555, TG_32, TG_8 };
enum { Z_NONE, Z_TW, Z_T };             /* 16-bit depth: none, test and write, test only */
enum { TX_NONE, TX_MOD, TX_SEL, TX_S16 };   /* S16: the texture alone, copied in the target's format */
enum { BL_NONE, BL_ALPHA, BL_ADD, BL_TEST };    /* TEST: no blending, alpha test */

/* fast-path parameters that are not worth a loop of their own (swctx):
 * fp_zless 1 for LESS; fp_amode: alpha from 0 the texture, 1 the vertex,
 * 2 both; fp_amin: the alpha test as a minimum.
 *
 * A texel is 0 only when the colour key took it (tex.c), so the loops
 * test for the key without looking at the state. Texture times colour is
 * (t * (c + 1)) >> 8: exact for white, so a white triangle can use the
 * texture-only loop (tri.c) and look the same. */

/* the bilinear filter of the fast loops: a wrapped power-of-two level;
 * the same arithmetic as tex_sample (9-bit weights, rounding down) */
#ifdef __MMX__
/* weight w and 256 - w in all four words */
static __m64 wtab[256][2];

static void wtab_init(void)
{
    for (int f = 0; f < 256; f++) {
        wtab[f][0] = _mm_set1_pi16((short)f);
        wtab[f][1] = _mm_set1_pi16((short)(256 - f));
    }
    _mm_empty();
}

static inline DWORD bilin(const DWORD *tx, int lw, int wm, int hm, int u, int v)
{
    int uu = u - 0x8000, vv = v - 0x8000;
    DWORD x0 = ((DWORD)uu >> 16) & (DWORD)wm, x1 = (x0 + 1) & (DWORD)wm;
    DWORD y = (DWORD)vv >> 16;
    DWORD r0 = (y & (DWORD)hm) << lw, r1 = ((y + 1) & (DWORD)hm) << lw;
    const __m64 *fx = wtab[(uu >> 8) & 255], *fy = wtab[(vv >> 8) & 255];
    __m64 z = _mm_setzero_si64();
    __m64 wx = fx[0], iwx = fx[1], wy = fy[0], iwy = fy[1];
    __m64 a = _mm_unpacklo_pi8(_mm_cvtsi32_si64((int)tx[r0 + x0]), z);
    __m64 b = _mm_unpacklo_pi8(_mm_cvtsi32_si64((int)tx[r0 + x1]), z);
    __m64 c = _mm_unpacklo_pi8(_mm_cvtsi32_si64((int)tx[r1 + x0]), z);
    __m64 d = _mm_unpacklo_pi8(_mm_cvtsi32_si64((int)tx[r1 + x1]), z);
    /* products stay under 65536: words, added without carry out */
    __m64 top = _mm_srli_pi16(_mm_add_pi16(_mm_mullo_pi16(a, iwx), _mm_mullo_pi16(b, wx)), 8);
    __m64 bot = _mm_srli_pi16(_mm_add_pi16(_mm_mullo_pi16(c, iwx), _mm_mullo_pi16(d, wx)), 8);
    __m64 r = _mm_srli_pi16(_mm_add_pi16(_mm_mullo_pi16(top, iwy), _mm_mullo_pi16(bot, wy)), 8);
    return (DWORD)_mm_cvtsi64_si32(_mm_packs_pu16(r, z));
}
#define BILIN_END() _mm_empty()
#else
static void wtab_init(void) {}
static inline DWORD bilin(const DWORD *tx, int lw, int wm, int hm, int u, int v)
{
    int uu = u - 0x8000, vv = v - 0x8000;
    DWORD x0 = ((DWORD)uu >> 16) & (DWORD)wm, x1 = (x0 + 1) & (DWORD)wm;
    DWORD y = (DWORD)vv >> 16;
    DWORD r0 = (y & (DWORD)hm) << lw, r1 = ((y + 1) & (DWORD)hm) << lw;
    DWORD fx = ((DWORD)uu >> 8) & 255, fy = ((DWORD)vv >> 8) & 255, ifx = 256 - fx, ify = 256 - fy;
    DWORD c00 = tx[r0 + x0], c10 = tx[r0 + x1], c01 = tx[r1 + x0], c11 = tx[r1 + x1];
    /* two channels at a time: 0x00RR00BB and 0x00AA00GG */
    DWORD rbt = ((c00 & 0xFF00FF) * ifx + (c10 & 0xFF00FF) * fx) >> 8 & 0xFF00FF;
    DWORD rbb = ((c01 & 0xFF00FF) * ifx + (c11 & 0xFF00FF) * fx) >> 8 & 0xFF00FF;
    DWORD agt = (((c00 >> 8) & 0xFF00FF) * ifx + ((c10 >> 8) & 0xFF00FF) * fx) >> 8 & 0xFF00FF;
    DWORD agb = (((c01 >> 8) & 0xFF00FF) * ifx + ((c11 >> 8) & 0xFF00FF) * fx) >> 8 & 0xFF00FF;
    DWORD rb = (rbt * ify + rbb * fy) >> 8 & 0xFF00FF, ag = (agt * ify + agb * fy) >> 8 & 0xFF00FF;
    return rb | ag << 8;
}
#define BILIN_END() ((void)0)
#endif

#define FAST(NAME, TG, ZM, TX, BL, LN)                                                          \
static void NAME(struct span *s)                                                                \
{                                                                                               \
    enum { AL = BL == BL_ALPHA || BL == BL_TEST, CL = TX != TX_SEL && TX != TX_S16 };           \
    struct swctx *c = s->c;                                                                     \
    const struct swlevel *t = s->lv[0];                                                         \
    const DWORD *tx = TX ? t->argb : 0;                                                         \
    const WORD *t16 = TX == TX_S16 ? c->tex16 + (t->argb - c->tex[0]->mem) : 0; (void)t16;       \
    int lw = TX ? t->lw : 0, wm = TX ? t->wmask : 0, hm = TX ? t->hmask : 0;                   \
    enum { BPP = TG == TG_32 ? 4 : TG == TG_8 ? 1 : 2 };                                        \
    struct pal8 *pal = c->t.pal; (void)pal;                                                     \
    BYTE *d = s->dst, *zp = s->zp, *end = d + s->n * BPP;                                       \
    DWORD z = s->z; int dz = s->dz;                                                             \
    int r = s->r, g = s->g, b = s->b, a = s->a, dr = s->dr, dg = s->dg, db = s->db, da = s->da; \
    int u = s->u[0], v = s->v[0], du = s->du[0], dv = s->dv[0];                                 \
    int amode = AL ? c->fp_amode : 0, amin = AL ? c->fp_amin : 0, zl = ZM ? c->fp_zless : 0;    \
    int ck = LN ? c->tex[0]->keyed : 0; (void)ck;                                               \
    (void)tx; (void)lw; (void)wm; (void)hm; (void)u; (void)v; (void)du; (void)dv;               \
    (void)amode; (void)amin; (void)zl; (void)zp; (void)z; (void)dz; (void)a; (void)da;          \
    (void)r; (void)g; (void)b; (void)dr; (void)dg; (void)db;                                    \
    for (; d != end; d += BPP) {                                                                \
        DWORD zz = 0; (void)zz;                                                                 \
        if (ZM) {                                                                               \
            zz = z >> 14;                                                                       \
            if (zz + (DWORD)zl > *(WORD *)zp)                                                   \
                goto skip;                                                                      \
        }                                                                                       \
        if (TX == TX_S16) {                                                                     \
            *(WORD *)d = t16[((((DWORD)v >> 16) & hm) << lw) + (((DWORD)u >> 16) & wm)];          \
            if (ZM == Z_TW)                                                                     \
                *(WORD *)zp = (WORD)zz;                                                         \
            goto skip;                                                                          \
        }                                                                                       \
        int cr, cg, cb, ca = 255; (void)ca;                                                     \
        if (TX) {                                                                               \
            DWORD tc;                                                                           \
            if (LN) {                                                                           \
                /* keyed: the nearest texel decides, so the key keeps sharp edges */            \
                if (ck && !tx[((((DWORD)v >> 16) & hm) << lw) + (((DWORD)u >> 16) & wm)])       \
                    goto skip;                                                                  \
                tc = bilin(tx, lw, wm, hm, u, v);                                               \
            } else {                                                                            \
                tc = tx[((((DWORD)v >> 16) & hm) << lw) + (((DWORD)u >> 16) & wm)];             \
                if (!tc)                                                                        \
                    goto skip;                                                                  \
            }                                                                                   \
            if (TX == TX_MOD) {                                                                 \
                cr = (int)(((tc >> 16) & 255) * (DWORD)((r >> 16) + 1)) >> 8;                   \
                cg = (int)(((tc >> 8) & 255) * (DWORD)((g >> 16) + 1)) >> 8;                    \
                cb = (int)((tc & 255) * (DWORD)((b >> 16) + 1)) >> 8;                           \
            } else {                                                                            \
                cr = (int)((tc >> 16) & 255); cg = (int)((tc >> 8) & 255); cb = (int)(tc & 255); \
            }                                                                                   \
            if (AL) {                                                                           \
                int ta = (int)(tc >> 24);                                                       \
                ca = amode == 0 ? ta : amode == 1 ? a >> 16 : (ta * ((a >> 16) + 1)) >> 8;      \
            }                                                                                   \
        } else {                                                                                \
            cr = r >> 16; cg = g >> 16; cb = b >> 16;                                           \
            if (AL) ca = a >> 16;                                                               \
        }                                                                                       \
        if (BL == BL_TEST || (BL == BL_ALPHA && amin)) {                                        \
            if (ca < amin)                                                                      \
                goto skip;                                                                      \
        }                                                                                       \
        if (BL == BL_ALPHA || BL == BL_ADD) {                                                   \
            int pr, pg, pb;                                                                     \
            if (TG == TG_32 || TG == TG_8) {                                                    \
                DWORD p = TG == TG_8 ? pal->argb[*d] : *(DWORD *)d;                             \
                pr = (int)((p >> 16) & 255); pg = (int)((p >> 8) & 255); pb = (int)(p & 255);   \
            } else if (TG == TG_565) {                                                          \
                DWORD p = *(WORD *)d;                                                           \
                pr = (int)((p >> 8) & 0xF8); pg = (int)((p >> 3) & 0xFC); pb = (int)((p << 3) & 0xF8); \
            } else {                                                                            \
                DWORD p = *(WORD *)d;                                                           \
                pr = (int)((p >> 7) & 0xF8); pg = (int)((p >> 2) & 0xF8); pb = (int)((p << 3) & 0xF8); \
            }                                                                                   \
            if (BL == BL_ALPHA) {                                                               \
                cr = pr + (((cr - pr) * ca) >> 8);                                              \
                cg = pg + (((cg - pg) * ca) >> 8);                                              \
                cb = pb + (((cb - pb) * ca) >> 8);                                              \
            } else {                                                                            \
                cr += pr; cg += pg; cb += pb;                                                   \
                if (cr > 255) cr = 255;                                                         \
                if (cg > 255) cg = 255;                                                         \
                if (cb > 255) cb = 255;                                                         \
            }                                                                                   \
        }                                                                                       \
        if (TG == TG_8)                                                                         \
            *d = pal8_index(pal, cr, cg, cb);                                                   \
        else if (TG == TG_32)                                                                   \
            *(DWORD *)d = (DWORD)cr << 16 | (DWORD)cg << 8 | (DWORD)cb;                         \
        else if (TG == TG_565)                                                                  \
            *(WORD *)d = (WORD)((cr >> 3) << 11 | (cg >> 2) << 5 | cb >> 3);                    \
        else                                                                                    \
            *(WORD *)d = (WORD)((cr >> 3) << 10 | (cg >> 3) << 5 | cb >> 3);                    \
        if (ZM == Z_TW)                                                                         \
            *(WORD *)zp = (WORD)zz;                                                             \
    skip:                                                                                       \
        if (ZM) { zp += 2; z += (DWORD)dz; }                                                    \
        if (CL) { r += dr; g += dg; b += db; }                                                  \
        if (AL && (TX != TX_SEL ? 1 : amode)) a += da;                                          \
        if (TX) { u += du; v += dv; }                                                           \
    }                                                                                           \
    if (LN)                                                                                     \
        BILIN_END();                                                                            \
}

#define FAST_BL(P, TG, ZM, TX, LN) \
    FAST(P##_n, TG, ZM, TX, BL_NONE, LN) FAST(P##_a, TG, ZM, TX, BL_ALPHA, LN) FAST(P##_d, TG, ZM, TX, BL_ADD, LN) \
    FAST(P##_t, TG, ZM, TX, BL_TEST, LN)
#define FAST_TX(P, TG, ZM) FAST_BL(P##_0, TG, ZM, TX_NONE, 0) FAST_BL(P##_m, TG, ZM, TX_MOD, 0) \
    FAST_BL(P##_s, TG, ZM, TX_SEL, 0)
#define FAST_TXL(P, TG, ZM) FAST_TX(P, TG, ZM) FAST_BL(P##_lm, TG, ZM, TX_MOD, 1) FAST_BL(P##_ls, TG, ZM, TX_SEL, 1)
#define FAST_Z(P, TG) FAST_TX(P##_zn, TG, Z_NONE) FAST_TX(P##_zw, TG, Z_TW) FAST_TX(P##_zt, TG, Z_T)
#define FAST_ZL(P, TG) FAST_TXL(P##_zn, TG, Z_NONE) FAST_TXL(P##_zw, TG, Z_TW) FAST_TXL(P##_zt, TG, Z_T)
FAST_ZL(f565, TG_565)
FAST_Z(f555, TG_555)                    /* 555 and 8 bits: bilinear goes to the generic loop (size) */
FAST_ZL(f32, TG_32)
FAST_Z(f8, TG_8)

#define L_BL(P) { P##_n, P##_a, P##_d, P##_t }
#define L_TX(P) { L_BL(P##_0), L_BL(P##_m), L_BL(P##_s) }
#define L_Z(P) { L_TX(P##_zn), L_TX(P##_zw), L_TX(P##_zt) }
static const span_fn fast_table[4][3][3][4] = { L_Z(f565), L_Z(f555), L_Z(f32), L_Z(f8) };
/* the texture alone in the target's format: 565 or 555, no blending */
FAST(c565_zn, TG_565, Z_NONE, TX_S16, BL_NONE, 0) FAST(c565_zw, TG_565, Z_TW, TX_S16, BL_NONE, 0)
FAST(c565_zt, TG_565, Z_T, TX_S16, BL_NONE, 0) FAST(c555_zn, TG_555, Z_NONE, TX_S16, BL_NONE, 0)
FAST(c555_zw, TG_555, Z_TW, TX_S16, BL_NONE, 0) FAST(c555_zt, TG_555, Z_T, TX_S16, BL_NONE, 0)
static const span_fn s16_table[2][3] = { { c565_zn, c565_zw, c565_zt }, { c555_zn, c555_zw, c555_zt } };
/* bilinear: [565, 32][depth][TX_MOD - 1, TX_SEL - 1][blend] */
#define LL_TX(P) { L_BL(P##_lm), L_BL(P##_ls) }
#define LL_Z(P) { LL_TX(P##_zn), LL_TX(P##_zw), LL_TX(P##_zt) }
static const span_fn lin_table[2][3][2][4] = { LL_Z(f565), LL_Z(f32) };

/* Gouraud shading without texture or blending, the most common loop of
 * lit scenes, in assembly: r, g and b are kept as 8.24 in three
 * registers, so the top bits of each go straight into the pixel with
 * SHLD (r5 g6 b5 for 565), and the depth and colour steps are memory
 * operands. 17 instructions a pixel (15 on a 16-bit target with depth)
 * against about 37 for the C loop, same results. Any 386 or newer; no MMX.
 *
 *   gspan_<target>_<depth>(struct span *): target 565, 555 or 32;
 *   depth n (none), tw (test and write), t (test), with ..l for LESS
 *   (the others are LESSEQUAL) */
#if defined(__i386__)
_Static_assert(offsetof(struct span, dst) == 4 && offsetof(struct span, zp) == 8 && offsetof(struct span, n) == 12 &&
               offsetof(struct span, z) == 16 && offsetof(struct span, dz) == 20 && offsetof(struct span, r) == 24 &&
               offsetof(struct span, g) == 28 && offsetof(struct span, b) == 32 && offsetof(struct span, dr) == 40 &&
               offsetof(struct span, dg) == 44 && offsetof(struct span, db) == 48, "gspan: struct span layout");
#define GSPAN_ASM(NAME, RB, GB, BB, MASK, BPP, ZM, LESS)                                         \
    __asm__(".text\n\t.p2align 4\n\t.globl _" #NAME "\n_" #NAME ":\n\t"                          \
            "pushl %ebp\n\tpushl %edi\n\tpushl %esi\n\tpushl %ebx\n\tsubl $20, %esp\n\t"        \
            "movl 40(%esp), %eax\n\t"           /* the span */                                  \
            "movl 4(%eax), %edi\n\t"            /* dst */                                       \
            "movl 8(%eax), %ebp\n\t"            /* zp */                                        \
            "movl 12(%eax), %ecx\n\t"                                                           \
            "imull $" #BPP ", %ecx\n\t"                                                         \
            "addl %edi, %ecx\n\tmovl %ecx, 0(%esp)\n\t"         /* end */                       \
            "movl 20(%eax), %ecx\n\tmovl %ecx, 4(%esp)\n\t"     /* dz */                        \
            "movl 40(%eax), %ecx\n\tshll $8, %ecx\n\tmovl %ecx, 8(%esp)\n\t"    /* dr, 8.24 */  \
            "movl 44(%eax), %ecx\n\tshll $8, %ecx\n\tmovl %ecx, 12(%esp)\n\t"                   \
            "movl 48(%eax), %ecx\n\tshll $8, %ecx\n\tmovl %ecx, 16(%esp)\n\t"                   \
            "movl 16(%eax), %esi\n\t"                                                           \
            "movl 24(%eax), %ebx\n\tshll $8, %ebx\n\t"                                          \
            "movl 28(%eax), %ecx\n\tshll $8, %ecx\n\t"                                          \
            "movl 32(%eax), %edx\n\tshll $8, %edx\n\t"                                          \
            "cmpl 0(%esp), %edi\n\tje 3f\n"                                                     \
            "1:\n\t"                                                                            \
            ZM_TEST_##ZM(LESS)                                                                  \
            "shldl $" #RB ", %ebx, %eax\n\tshldl $" #GB ", %ecx, %eax\n\tshldl $" #BB ", %edx, %eax\n\t" \
            MASK                                                                                \
            STORE_##BPP                                                                         \
            "2:\n\t"                                                                            \
            ZM_STEP_##ZM                                                                        \
            "addl 8(%esp), %ebx\n\taddl 12(%esp), %ecx\n\taddl 16(%esp), %edx\n\t"               \
            "addl $" #BPP ", %edi\n\tcmpl 0(%esp), %edi\n\tjne 1b\n"                             \
            "3:\n\taddl $20, %esp\n\tpopl %ebx\n\tpopl %esi\n\tpopl %edi\n\tpopl %ebp\n\tret\n");  \
    void NAME(struct span *s);
/* z16 = z >> 14; the pixel is skipped when z16 > stored (LESSEQUAL) or >= (LESS) */
#define STORE_2 "movw %ax, (%edi)\n"
#define STORE_4 "movl %eax, (%edi)\n"
#define ZM_TEST_n(L) ""
#define ZM_TEST_t(L) "movl %esi, %eax\n\tshrl $14, %eax\n\tcmpw (%ebp), %ax\n\t" L " 2f\n\t"
#define ZM_TEST_tw(L) ZM_TEST_t(L) "movw %ax, (%ebp)\n\t"
#define ZM_STEP_n ""
#define ZM_STEP_t "addl 4(%esp), %esi\n\taddl $2, %ebp\n\t"
#define ZM_STEP_tw ZM_STEP_t
/* 16-bit target and 16-bit depth: the depth buffer is addressed from the
 * pixel's address (the two step alike), and z is kept as 16.16 in memory
 * so its integer half is read directly: 15 instructions a pixel */
#define GSPAN16Z_ASM(NAME, RB, GB, BB, MASK, WRITE, LESS)                                       \
    __asm__(".text\n\t.p2align 4\n\t.globl _" #NAME "\n_" #NAME ":\n\t"                          \
            "pushl %ebp\n\tpushl %edi\n\tpushl %esi\n\tpushl %ebx\n\tsubl $20, %esp\n\t"        \
            "movl 40(%esp), %eax\n\t"           /* the span */                                  \
            "movl 4(%eax), %edi\n\t"            /* dst */                                       \
            "movl 8(%eax), %ebp\n\tsubl %edi, %ebp\n\t"   /* zp - dst */                         \
            "movl 12(%eax), %ecx\n\tleal (%edi,%ecx,2), %ecx\n\tmovl %ecx, 0(%esp)\n\t"  /* end */ \
            "movl 16(%eax), %ecx\n\tshll $2, %ecx\n\tmovl %ecx, 4(%esp)\n\t"  /* z, 16.16 */     \
            "movl 20(%eax), %esi\n\tshll $2, %esi\n\t"                         /* dz */         \
            "movl 40(%eax), %ecx\n\tshll $8, %ecx\n\tmovl %ecx, 8(%esp)\n\t"    /* dr, 8.24 */  \
            "movl 44(%eax), %ecx\n\tshll $8, %ecx\n\tmovl %ecx, 12(%esp)\n\t"                   \
            "movl 48(%eax), %ecx\n\tshll $8, %ecx\n\tmovl %ecx, 16(%esp)\n\t"                   \
            "movl 24(%eax), %ebx\n\tshll $8, %ebx\n\t"                                          \
            "movl 28(%eax), %ecx\n\tshll $8, %ecx\n\t"                                          \
            "movl 32(%eax), %edx\n\tshll $8, %edx\n\t"                                          \
            "cmpl 0(%esp), %edi\n\tje 3f\n"                                                     \
            "1:\n\t"                                                                            \
            "movw 6(%esp), %ax\n\tcmpw (%edi,%ebp), %ax\n\t" LESS " 2f\n\t"                    \
            WRITE                                                                               \
            "shldl $" #RB ", %ebx, %eax\n\tshldl $" #GB ", %ecx, %eax\n\tshldl $" #BB ", %edx, %eax\n\t" \
            MASK                                                                                \
            "movw %ax, (%edi)\n"                                                                \
            "2:\n\t"                                                                            \
            "addl %esi, 4(%esp)\n\t"                                                            \
            "addl 8(%esp), %ebx\n\taddl 12(%esp), %ecx\n\taddl 16(%esp), %edx\n\t"               \
            "addl $2, %edi\n\tcmpl 0(%esp), %edi\n\tjne 1b\n"                                    \
            "3:\n\taddl $20, %esp\n\tpopl %ebx\n\tpopl %esi\n\tpopl %edi\n\tpopl %ebp\n\tret\n");  \
    void NAME(struct span *s);
#define ZW16 "movw %ax, (%edi,%ebp)\n\t"
#define GSPAN_Z16(T, RB, GB, BB, MASK)                                                          \
    GSPAN_ASM(gspan_##T##_n, RB, GB, BB, MASK, 2, n, "ja")                                      \
    GSPAN16Z_ASM(gspan_##T##_tw, RB, GB, BB, MASK, ZW16, "ja")                                  \
    GSPAN16Z_ASM(gspan_##T##_t, RB, GB, BB, MASK, "", "ja")                                     \
    GSPAN16Z_ASM(gspan_##T##_twl, RB, GB, BB, MASK, ZW16, "jae")                                \
    GSPAN16Z_ASM(gspan_##T##_tl, RB, GB, BB, MASK, "", "jae")
#define GSPAN_Z(T, RB, GB, BB, MASK, BPP)                                                       \
    GSPAN_ASM(gspan_##T##_n, RB, GB, BB, MASK, BPP, n, "ja")                                    \
    GSPAN_ASM(gspan_##T##_tw, RB, GB, BB, MASK, BPP, tw, "ja")                                  \
    GSPAN_ASM(gspan_##T##_t, RB, GB, BB, MASK, BPP, t, "ja")                                    \
    GSPAN_ASM(gspan_##T##_twl, RB, GB, BB, MASK, BPP, tw, "jae")                                \
    GSPAN_ASM(gspan_##T##_tl, RB, GB, BB, MASK, BPP, t, "jae")
GSPAN_Z16(565, 5, 6, 5, "")
GSPAN_Z16(555, 5, 5, 5, "andl $0x7FFF, %eax\n\t")
GSPAN_Z(32, 8, 8, 8, "andl $0xFFFFFF, %eax\n\t", 4)
/* The same pixel loop with the scanlines around it, for a whole Gouraud
 * triangle (struct gtri): no call and no span set-up per scanline. The
 * struct is copied onto the stack so everything is addressed from ESP and
 * ESI holds the depth step. */
_Static_assert(sizeof(struct gtri) == 120 && offsetof(struct gtri, row) == 40 && offsetof(struct gtri, cl) == 56 &&
               offsetof(struct gtri, bz) == 64 && offsetof(struct gtri, xz) == 80 && offsetof(struct gtri, yz) == 96 &&
               offsetof(struct gtri, z) == 112 && offsetof(struct gtri, end) == 116, "gtri: layout");
#define GTRI_ASM(NAME, RB, GB, BB, MASK, WRITE, LESS)                                           \
    __asm__(".text\n\t.p2align 4\n\t.globl _" #NAME "\n_" #NAME ":\n\t"                          \
            "pushl %ebp\n\tpushl %edi\n\tpushl %esi\n\tpushl %ebx\n\t"                          \
            "movl 20(%esp), %esi\n\tsubl $120, %esp\n\tmovl %esp, %edi\n\t"                     \
            "movl $30, %ecx\n\trep movsl\n\t"   /* the struct, now at 0(%esp) */                \
            "movl 80(%esp), %esi\n\t"           /* dz */                                        \
            "cmpl $0, 16(%esp)\n\tjle 6f\n"                                                     \
            "4:\n\t"                            /* a scanline */                                \
            "movl 0(%esp), %eax\n\taddl $0xFFFF, %eax\n\tsarl $16, %eax\n\t"                     \
            "cmpl 56(%esp), %eax\n\tjge 7f\n\tmovl 56(%esp), %eax\n7:\n\t"                        \
            "movl 8(%esp), %edi\n\taddl $0xFFFF, %edi\n\tsarl $16, %edi\n\t"                     \
            "cmpl 60(%esp), %edi\n\tjle 7f\n\tmovl 60(%esp), %edi\n7:\n\t"                        \
            "subl %eax, %edi\n\tjle 5f\n\t"                                                     \
            "movl 84(%esp), %ebx\n\timull %eax, %ebx\n\taddl 68(%esp), %ebx\n\t"                \
            "movl 88(%esp), %ecx\n\timull %eax, %ecx\n\taddl 72(%esp), %ecx\n\t"                \
            "movl 92(%esp), %edx\n\timull %eax, %edx\n\taddl 76(%esp), %edx\n\t"                \
            "movl %esi, %ebp\n\timull %eax, %ebp\n\taddl 64(%esp), %ebp\n\tmovl %ebp, 112(%esp)\n\t" \
            "movl 40(%esp), %ebp\n\tleal (%ebp,%eax,2), %eax\n\t"           /* dst */           \
            "leal (%eax,%edi,2), %edi\n\tmovl %edi, 116(%esp)\n\t"         /* end */           \
            "movl %eax, %edi\n\tmovl 48(%esp), %ebp\n"                                          \
            "1:\n\t"                                                                            \
            "movw 114(%esp), %ax\n\tcmpw (%edi,%ebp), %ax\n\t" LESS " 2f\n\t"                  \
            WRITE                                                                               \
            "shldl $" #RB ", %ebx, %eax\n\tshldl $" #GB ", %ecx, %eax\n\tshldl $" #BB ", %edx, %eax\n\t" \
            MASK                                                                                \
            "movw %ax, (%edi)\n"                                                                \
            "2:\n\t"                                                                            \
            "addl %esi, 112(%esp)\n\t"                                                          \
            "addl 84(%esp), %ebx\n\taddl 88(%esp), %ecx\n\taddl 92(%esp), %edx\n\t"              \
            "addl $2, %edi\n\tcmpl 116(%esp), %edi\n\tjne 1b\n"                                  \
            "5:\n\t"                            /* the next scanline */                         \
            "movl 4(%esp), %eax\n\taddl %eax, 0(%esp)\n\tmovl 12(%esp), %eax\n\taddl %eax, 8(%esp)\n\t" \
            "movl 44(%esp), %eax\n\taddl %eax, 40(%esp)\n\tmovl 52(%esp), %eax\n\taddl %eax, 48(%esp)\n\t" \
            "movl 96(%esp), %eax\n\taddl %eax, 64(%esp)\n\tmovl 100(%esp), %eax\n\taddl %eax, 68(%esp)\n\t" \
            "movl 104(%esp), %eax\n\taddl %eax, 72(%esp)\n\tmovl 108(%esp), %eax\n\taddl %eax, 76(%esp)\n\t" \
            "decl 16(%esp)\n\tjnz 4b\n"                                                          \
            "6:\n\t"                            /* the second half */                           \
            "movl 36(%esp), %eax\n\ttestl %eax, %eax\n\tjle 3f\n\t"                              \
            "movl %eax, 16(%esp)\n\tmovl $0, 36(%esp)\n\t"                                      \
            "movl 20(%esp), %eax\n\tmovl %eax, 0(%esp)\n\tmovl 24(%esp), %eax\n\tmovl %eax, 4(%esp)\n\t" \
            "movl 28(%esp), %eax\n\tmovl %eax, 8(%esp)\n\tmovl 32(%esp), %eax\n\tmovl %eax, 12(%esp)\n\t" \
            "jmp 4b\n"                                                                          \
            "3:\n\taddl $120, %esp\n\tpopl %ebx\n\tpopl %esi\n\tpopl %edi\n\tpopl %ebp\n\tret\n"); \
    void NAME(const struct gtri *g);
GTRI_ASM(gtri_565_tw, 5, 6, 5, "", ZW16, "ja")
GTRI_ASM(gtri_565_t, 5, 6, 5, "", "", "ja")
GTRI_ASM(gtri_565_twl, 5, 6, 5, "", ZW16, "jae")
GTRI_ASM(gtri_565_tl, 5, 6, 5, "", "", "jae")
GTRI_ASM(gtri_555_tw, 5, 5, 5, "andl $0x7FFF, %eax\n\t", ZW16, "ja")
GTRI_ASM(gtri_555_t, 5, 5, 5, "andl $0x7FFF, %eax\n\t", "", "ja")
GTRI_ASM(gtri_555_twl, 5, 5, 5, "andl $0x7FFF, %eax\n\t", ZW16, "jae")
GTRI_ASM(gtri_555_tl, 5, 5, 5, "andl $0x7FFF, %eax\n\t", "", "jae")
/* [565, 555][test and write, test][LESS] */
static const gtri_fn gtri_table[2][2][2] = {
    { { gtri_565_tw, gtri_565_twl }, { gtri_565_t, gtri_565_tl } },
    { { gtri_555_tw, gtri_555_twl }, { gtri_555_t, gtri_555_tl } },
};
/* [565, 555, 32][depth: none, test and write, test][LESS] */
static const span_fn gspan_table[3][3][2] = {
    { { gspan_565_n, gspan_565_n }, { gspan_565_tw, gspan_565_twl }, { gspan_565_t, gspan_565_tl } },
    { { gspan_555_n, gspan_555_n }, { gspan_555_tw, gspan_555_twl }, { gspan_555_t, gspan_555_tl } },
    { { gspan_32_n, gspan_32_n }, { gspan_32_tw, gspan_32_twl }, { gspan_32_t, gspan_32_tl } },
};
#endif

/* -------------------------------------------------------------- choice */

/* what stage 0 does if it reduces to one of the fast forms; -1 if not */
static int stage_form(struct swctx *c, int *amode, int *lin)
{
    const DWORD *t = c->tss[0];
    DWORD cop = t[D3DTSS_COLOROP], aop = t[D3DTSS_ALPHAOP];
    DWORD c1 = t[D3DTSS_COLORARG1], c2 = t[D3DTSS_COLORARG2], al1 = t[D3DTSS_ALPHAARG1], al2 = t[D3DTSS_ALPHAARG2];
    int tex = c->tex[0] != NULL;
#define IS_DIF(x) ((x) == D3DTA_DIFFUSE || (x) == D3DTA_CURRENT)
    if (c->nstages == 0)
        return TX_NONE;
    if (c->nstages > 1)
        return -1;
    /* the alpha source */
    int am;
    if (aop == D3DTOP_DISABLE) am = 1;
    else if (aop == D3DTOP_SELECTARG1) am = al1 == D3DTA_TEXTURE ? 0 : IS_DIF(al1) ? 1 : -1;
    else if (aop == D3DTOP_SELECTARG2) am = al2 == D3DTA_TEXTURE ? 0 : IS_DIF(al2) ? 1 : -1;
    else if (aop == D3DTOP_MODULATE) am = (al1 == D3DTA_TEXTURE && IS_DIF(al2)) || (al2 == D3DTA_TEXTURE && IS_DIF(al1)) ? 2 : -1;
    else am = -1;
    if (am < 0)
        return -1;
    if (!tex) {
        /* a stage that needs its missing texture passes the colour on */
        int uses = (c1 & D3DTA_SELECTMASK) == D3DTA_TEXTURE || (c2 & D3DTA_SELECTMASK) == D3DTA_TEXTURE ||
                   (al1 & D3DTA_SELECTMASK) == D3DTA_TEXTURE || (al2 & D3DTA_SELECTMASK) == D3DTA_TEXTURE;
        if (uses)
            return TX_NONE;
        if ((cop == D3DTOP_SELECTARG1 && IS_DIF(c1)) || (cop == D3DTOP_SELECTARG2 && IS_DIF(c2)))
            return am == 1 ? TX_NONE : -1;
        return -1;
    }
    /* bilinear loops when both filters are linear; one of each is the generic loop's */
    if (!c->tex[0]->pow2 || t[D3DTSS_ADDRESSU] != D3DTADDRESS_WRAP || t[D3DTSS_ADDRESSV] != D3DTADDRESS_WRAP ||
        c->maglin[0] != c->minlin[0] || c->mip[0] == 2)
        return -1;
    *lin = c->maglin[0];
    *amode = am;
    if (cop == D3DTOP_MODULATE && ((c1 == D3DTA_TEXTURE && IS_DIF(c2)) || (c2 == D3DTA_TEXTURE && IS_DIF(c1))))
        return TX_MOD;
    if ((cop == D3DTOP_SELECTARG1 && c1 == D3DTA_TEXTURE) || (cop == D3DTOP_SELECTARG2 && c2 == D3DTA_TEXTURE))
        return TX_SEL;
    if ((cop == D3DTOP_SELECTARG1 && IS_DIF(c1)) || (cop == D3DTOP_SELECTARG2 && IS_DIF(c2)))
        return am == 1 ? TX_NONE : -1;
    return -1;
#undef IS_DIF
}

/* the loop for the context's states, without specular and fog (the
 * triangle code uses the generic loop when a triangle needs them) */
void span_init(void) { wtab_init(); }

span_fn span_pick(struct swctx *c, int *fast)
{
    *fast = 0;
    c->span_white = NULL;
    c->gtri = NULL;
    int tg;
    if (c->t.is32) tg = TG_32;
    else if (c->t.is565) tg = TG_565;
    else if (c->t.is555) tg = TG_555;
    else if (c->t.is8) tg = TG_8;
    else return span_generic;
    if (c->stencil)
        return span_generic;
    int zm;
    if (!c->zbytes) zm = Z_NONE;
    else if (c->zbytes == 2 && c->zmask == 0xFFFF && c->ztest &&
             (c->rs[D3DRENDERSTATE_ZFUNC] == D3DCMP_LESSEQUAL || c->rs[D3DRENDERSTATE_ZFUNC] == D3DCMP_LESS))
        zm = c->zwrite ? Z_TW : Z_T;
    else return span_generic;
    int amode = 1, lin = 0;
    int tx = stage_form(c, &amode, &lin);
    if (tx < 0)
        return span_generic;
    if (tx == TX_NONE)
        amode = 1;
    int amin = 0;
    if (c->atest) {
        DWORD ref = c->aref & 255;
        if (c->afunc == D3DCMP_GREATEREQUAL) amin = (int)ref;
        else if (c->afunc == D3DCMP_GREATER) amin = (int)ref + 1;
        else if (c->afunc == D3DCMP_NOTEQUAL && !ref) amin = 1;
        else if (c->afunc == D3DCMP_ALWAYS) amin = 0;
        else return span_generic;
        if (amin > 255)
            return span_generic;
    }
    int bl;
    DWORD sb = c->srcblend, db = c->dstblend;
    if (!c->blend) bl = BL_NONE;
    else if ((sb == D3DBLEND_SRCALPHA && db == D3DBLEND_INVSRCALPHA) || sb == D3DBLEND_BOTHSRCALPHA) bl = BL_ALPHA;
    else if (sb == D3DBLEND_ONE && db == D3DBLEND_ONE) bl = BL_ADD;
    else if (sb == D3DBLEND_ONE && db == D3DBLEND_ZERO) bl = BL_NONE;
    else return span_generic;
    if (amin) {
        if (bl == BL_NONE) bl = BL_TEST;
        else if (bl != BL_ALPHA) return span_generic;
    }
    c->fp_zless = c->rs[D3DRENDERSTATE_ZFUNC] == D3DCMP_LESS;
    c->fp_amode = amode;
    c->fp_amin = amin;
    *fast = 1;
#if defined(__i386__)
    if (tx == TX_NONE && bl == BL_NONE && tg != TG_8) {
        if ((tg == TG_565 || tg == TG_555) && zm != Z_NONE)
            c->gtri = gtri_table[tg == TG_555][zm == Z_T][c->fp_zless];
        return gspan_table[tg == TG_565 ? 0 : tg == TG_555 ? 1 : 2][zm][c->fp_zless];
    }
#endif
    if (lin && tx != TX_NONE) {
        if (tg != TG_565 && tg != TG_32)
            return span_generic;
        if (tx == TX_MOD)
            c->span_white = lin_table[tg == TG_32][zm][TX_SEL - 1][bl];
        return lin_table[tg == TG_32][zm][tx - 1][bl];
    }
    /* an opaque texture alone on a 16-bit target: copied in its format */
    span_fn s16 = NULL;
    if ((tg == TG_565 || tg == TG_555) && bl == BL_NONE && (tx == TX_SEL || tx == TX_MOD) && !c->tex[0]->keyed &&
        (c->tex16 = tex_get16(c->tex[0], tg == TG_555)) != NULL)
        s16 = s16_table[tg == TG_555][zm];
    if (tx == TX_MOD)
        c->span_white = s16 ? s16 : fast_table[tg][zm][TX_SEL][bl];
    if (tx == TX_SEL && s16)
        return s16;
    return fast_table[tg][zm][tx][bl];
}
