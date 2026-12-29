/* Software rasterizer: the pixel loop for what the short loops of span.c
 * leave out: specular colour, fog, mirrored and clamped textures, the linear
 * mipmap filter, every blend factor, depth and alpha comparison. The four
 * channels go through together (filter.h).
 *
 * There is one body, mix_run. Its flags are constants in the loops for the
 * most common states (with and without a texture, specular colour and fog, on
 * a 565 target with depth) and are looked at for each pixel in the others,
 * where the processor predicts them. What is left for
 * pass.c: several texture stages, texture operations other than
 * the ones of stage_form, stencil, 32-bit depth, border colours, sizes that
 * are not powers of two and targets of 24 bits.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "filter.h"

enum {
    M_TEX = 1, M_LIN = 2,               /* a texture, bilinear */
    M_ADDR = 4,                         /* mirrored or clamped */
    M_LV2 = 8,                          /* the linear mipmap filter */
    M_ATEST = 0x10,
    M_SPEC = 0x20, M_FOG = 0x40,
    M_ALPHA = 0x80,                     /* blending: source alpha and the rest */
    M_ADD = 0x100,                      /* one and one */
    M_BLEND = 0x200,                    /* any factors */
    M_Z = 0x400, M_ZWRITE = 0x800,      /* depth: LESS and LESSEQUAL */
    M_ZODD = 0x1000,                    /* another comparison */
    M_565 = 0x2000, M_555 = 0x4000, M_8 = 0x8000,       /* the target; none: 32 bits */
};

/* a blend factor: a colour (or a constant), or what it leaves of 1 */
enum { BF_CONST, BF_SRC, BF_SRCA, BF_DST };

/* what mix_run needs from the states, worked out once (mix_pick) */
struct mix {
    px tex_or;                          /* the colour is ((texel | tex_or) * ((vertex & dif_and) + dif_add)) >> 8 */
    px dif_and, dif_add;
    px rgb, alpha;                      /* masks */
    px fog;
    px one;                             /* 256 in every channel */
    px sconst, dconst;
    int skind, sinv, dkind, dinv;
    int alo, arange;                    /* alpha test: alo to alo + arange pass */
    DWORD zfunc;
    int zless;
};
_Static_assert(sizeof(struct mix) <= sizeof ((struct swctx *)0)->mix, "swctx.mix");

static inline int mix_address(int i, int mask, DWORD mode)
{
    if (mode == D3DTADDRESS_CLAMP)
        return i < 0 ? 0 : i > mask ? mask : i;
    if (mode == D3DTADDRESS_MIRROR && (i & (mask + 1)))
        i = ~i;
    return i & mask;
}

/* a texel of a level; 0: taken by the colour key */
static inline __attribute__((always_inline)) DWORD mix_point(const struct swctx *c, const struct swlevel *t, int u, int v,
                                                             int f)
{
    if (f & M_ADDR)
        return t->argb[(mix_address(v >> 16, t->hmask, c->tss[0][D3DTSS_ADDRESSV]) << t->lw) +
                       mix_address(u >> 16, t->wmask, c->tss[0][D3DTSS_ADDRESSU])];
    return t->argb[((v >> 16 & t->hmask) << t->lw) + (u >> 16 & t->wmask)];
}

static inline __attribute__((always_inline)) px mix_bilin(const struct swctx *c, const struct swlevel *t, int u, int v,
                                                          int f)
{
    int uu = u - 0x8000, vv = v - 0x8000, x0 = uu >> 16, y0 = vv >> 16, x1 = x0 + 1, y1 = y0 + 1;
    if (f & M_ADDR) {
        DWORD mu = c->tss[0][D3DTSS_ADDRESSU], mv = c->tss[0][D3DTSS_ADDRESSV];
        x0 = mix_address(x0, t->wmask, mu); x1 = mix_address(x1, t->wmask, mu);
        y0 = mix_address(y0, t->hmask, mv); y1 = mix_address(y1, t->hmask, mv);
    } else {
        x0 &= t->wmask; x1 &= t->wmask;
        y0 &= t->hmask; y1 &= t->hmask;
    }
    const DWORD *r0 = t->argb + (y0 << t->lw), *r1 = t->argb + (y1 << t->lw);
    return px_bilin(r0[x0], r0[x1], r1[x0], r1[x1], (DWORD)uu >> 8 & 255, (DWORD)vv >> 8 & 255);
}

static inline px mix_factor(int kind, int inv, px k, px one, px src, px dst)
{
    if (kind == BF_CONST)
        return k;
    px w = px_weight(kind == BF_SRC ? src : kind == BF_SRCA ? px_aaaa(src) : dst);
    return inv ? px_sub(one, w) : w;
}

static inline int zcmp16(DWORD f, DWORD a, DWORD b)
{
    switch (f) {
    case D3DCMP_NEVER: return 0;
    case D3DCMP_EQUAL: return a == b;
    case D3DCMP_GREATER: return a > b;
    case D3DCMP_NOTEQUAL: return a != b;
    case D3DCMP_GREATEREQUAL: return a >= b;
    default: return 1;
    }
}

static inline __attribute__((always_inline)) void mix_run(struct span *s, int f)
{
    struct swctx *c = s->c;
    const struct mix *m = (const struct mix *)c->mix;
    const struct swlevel *t = s->lv[0], *t2 = s->lv2[0];
    struct ramp dif, spc;
    int bpp = f & (M_565 | M_555) ? 2 : f & M_8 ? 1 : 4, n = s->n;
    BYTE *d = s->dst;
    WORD *zp = (WORD *)s->zp;
    DWORD z = s->z, dz = (DWORD)s->dz;
    int u = s->u[0], v = s->v[0], du = s->du[0], dv = s->dv[0];
    int keyed = f & M_TEX && c->tex[0]->keyed;
    ramp_init(&dif, s->r, s->g, s->b, s->a, s->dr, s->dg, s->db, s->da);
    ramp_init(&spc, s->sr, s->sg, s->sb, s->f, s->dsr, s->dsg, s->dsb, s->df);
    for (; n; n--, d += bpp) {
        DWORD zz = z >> 14, tc = 0;
        if (f & M_Z && zz + (DWORD)m->zless > *zp)
            goto skip;
        if (f & M_ZODD && !zcmp16(m->zfunc, zz, *zp))
            goto skip;
        px col;
        if (f & M_TEX && !(f & M_LIN)) {
            tc = mix_point(c, t, u, v, f);
            if (!tc)
                goto skip;
            col = px_unpack(tc);
        } else if (f & M_TEX) {
            /* keyed: the nearest texel decides, so the key keeps sharp edges */
            if (keyed && !mix_point(c, t, u, v, f))
                goto skip;
            col = mix_bilin(c, t, u, v, f);
        } else {
            col = ramp_at(&dif);
        }
        if (f & M_LV2 && t2 && !(keyed && !mix_point(c, t2, u >> 1, v >> 1, f))) {
            px b = f & M_LIN ? mix_bilin(c, t2, u >> 1, v >> 1, f) : px_unpack(mix_point(c, t2, u >> 1, v >> 1, f));
            col = px_mix(b, col, s->mipf[0]);
        }
        if (f & M_TEX)
            col = px_mul(px_or(col, m->tex_or), px_add(px_and(ramp_at(&dif), m->dif_and), m->dif_add));
        if (f & M_ATEST && (DWORD)(px_alpha(col) - m->alo) > (DWORD)m->arange)
            goto skip;
        if (f & (M_SPEC | M_FOG)) {
            px sp = ramp_at(&spc);
            if (f & M_SPEC)
                col = px_adds(col, px_and(sp, m->rgb));
            if (f & M_FOG) {
                int w = px_alpha(sp);
                w += w >> 7;
                if (f & (M_ALPHA | M_BLEND))    /* the alpha is still needed */
                    col = px_or(px_and(px_mix(col, m->fog, w), m->rgb), px_and(col, m->alpha));
                else
                    col = px_mix(col, m->fog, w);
            }
        }
        if (f & (M_ALPHA | M_ADD | M_BLEND)) {
            DWORD p;
            if (f & M_565) {
                p = *(WORD *)d;
                p = (p & 0xF800) << 8 | (p & 0x7E0) << 5 | (p & 0x1F) << 3;
            } else if (f & M_555) {
                p = *(WORD *)d;
                p = (p & 0x7C00) << 9 | (p & 0x3E0) << 6 | (p & 0x1F) << 3;
            } else {
                p = f & M_8 ? c->t.pal->argb[*d] : *(DWORD *)d;
            }
            px dst = px_unpack(p);
            if (f & M_ALPHA)
                col = px_mix(col, dst, px_alpha(px_weight(col)));
            else if (f & M_ADD)
                col = px_adds(col, dst);
            else
                col = px_adds(px_mul(col, mix_factor(m->skind, m->sinv, m->sconst, m->one, col, dst)),
                              px_mul(dst, mix_factor(m->dkind, m->dinv, m->dconst, m->one, col, dst)));
        }
        tc = px_pack(col);
        if (f & M_565)
            *(WORD *)d = (WORD)((tc >> 8 & 0xF800) | (tc >> 5 & 0x7E0) | (tc >> 3 & 0x1F));
        else if (f & M_555)
            *(WORD *)d = (WORD)((tc >> 9 & 0x7C00) | (tc >> 6 & 0x3E0) | (tc >> 3 & 0x1F));
        else if (f & M_8)
            *d = pal8_index(c->t.pal, (int)(tc >> 16 & 255), (int)(tc >> 8 & 255), (int)(tc & 255));
        else
            *(DWORD *)d = tc & 0xFFFFFF;
        if (f & M_ZWRITE)
            *zp = (WORD)zz;
    skip:
        z += dz;
        zp++;
        ramp_step(&dif);
        if (f & (M_SPEC | M_FOG))
            ramp_step(&spc);
        u += du;
        v += dv;
    }
    PX_END();
}

static void mix_any(struct span *s) { mix_run(s, s->c->mixf | (s->lin[0] ? M_LIN : 0)); }

#define M_HOT (M_565 | M_Z | M_ZWRITE)
#define MIX(P, F) \
    static void P##_0(struct span *s) { mix_run(s, M_HOT | (F)); } \
    static void P##_s(struct span *s) { mix_run(s, M_HOT | (F) | M_SPEC); } \
    static void P##_f(struct span *s) { mix_run(s, M_HOT | (F) | M_FOG); } \
    static void P##_sf(struct span *s) { mix_run(s, M_HOT | (F) | M_SPEC | M_FOG); }
MIX(mix_n, 0) MIX(mix_t, M_TEX) MIX(mix_l, M_TEX | M_LIN)
/* [no texture, a texture, bilinear][specular colour + 2 * fog] */
static const span_fn hot[3][4] = {
    { mix_n_0, mix_n_s, mix_n_f, mix_n_sf }, { mix_t_0, mix_t_s, mix_t_f, mix_t_sf }, { mix_l_0, mix_l_s, mix_l_f, mix_l_sf },
};

int mix_hot(const struct swctx *c)
{
    int f = c->mixf & ~(M_SPEC | M_FOG | M_TEX);
    return f == M_HOT && (!(c->mixf & M_TEX) || c->maglin[0] == c->minlin[0]);
}

/* the loop for a triangle; spec, fog: it has a specular colour, fog */
span_fn mix_span(struct swctx *c, int spec, int fog)
{
    int f = c->mixf & ~(M_SPEC | M_FOG);
    c->mixf = f | (spec ? M_SPEC : 0) | (fog ? M_FOG : 0);
    return mix_hot(c) ? hot[f & M_TEX ? 1 + c->maglin[0] : 0][spec + fog * 2] : mix_any;
}

static int factor_of(DWORD f, int *kind, int *inv, px *k)
{
    int one = f == D3DBLEND_ONE || f == D3DBLEND_DESTALPHA ? 256 : 0;   /* no target alpha: it counts as 1 */
    *k = px_of(one, one, one, one);
    *inv = f == D3DBLEND_INVSRCCOLOR || f == D3DBLEND_INVSRCALPHA || f == D3DBLEND_INVDESTCOLOR;
    switch (f) {
    case D3DBLEND_ZERO: case D3DBLEND_ONE: case D3DBLEND_DESTALPHA: case D3DBLEND_INVDESTALPHA: *kind = BF_CONST; break;
    case D3DBLEND_SRCCOLOR: case D3DBLEND_INVSRCCOLOR: *kind = BF_SRC; break;
    case D3DBLEND_SRCALPHA: case D3DBLEND_INVSRCALPHA: *kind = BF_SRCA; break;
    case D3DBLEND_DESTCOLOR: case D3DBLEND_INVDESTCOLOR: *kind = BF_DST; break;
    default: return 0;
    }
    return 1;
}

/* alpha values that pass the alpha test: lo to hi; 0 if they are not one run */
static int alpha_run(DWORD func, int ref, int *lo, int *hi)
{
    *lo = 0;
    *hi = 255;
    switch (func) {
    case D3DCMP_NEVER: *lo = 256; *hi = 256; break;
    case D3DCMP_LESS: *hi = ref - 1; break;
    case D3DCMP_LESSEQUAL: *hi = ref; break;
    case D3DCMP_EQUAL: *lo = *hi = ref; break;
    case D3DCMP_GREATER: *lo = ref + 1; break;
    case D3DCMP_GREATEREQUAL: *lo = ref; break;
    case D3DCMP_NOTEQUAL:
        if (ref && ref != 255)
            return 0;
        if (ref) *hi = 254; else *lo = 1;
        break;
    default: break;
    }
    if (*lo > *hi)                              /* nothing passes */
        *lo = *hi = 256;
    return 1;
}

/* works the states out for mix_run; 0 if they need pass.c.
 * col, alpha: where stage 0 takes them from (enum source) */
int mix_pick(struct swctx *c, int col, int alpha)
{
    struct mix *m = (struct mix *)c->mix;
    const DWORD *rs = c->rs, *t = c->tss[0];
    int f = c->t.is565 ? M_565 : c->t.is555 ? M_555 : c->t.is8 ? M_8 : 0;
    if (!(f || c->t.is32) || c->stencil)
        return 0;
    if (c->z.bytes) {
        if (c->z.bytes != 2 || c->z.mask != 0xFFFF)
            return 0;
        m->zfunc = rs[D3DRENDERSTATE_ZFUNC];
        m->zless = m->zfunc == D3DCMP_LESS;
        if (c->ztest)
            f |= m->zless || m->zfunc == D3DCMP_LESSEQUAL ? M_Z : M_ZODD;
        if (c->zwrite)
            f |= M_ZWRITE;
    }
    if (c->tex[0] && (col != SRC_DIF || alpha != SRC_DIF)) {
        f |= M_TEX;
        DWORD au = t[D3DTSS_ADDRESSU], av = t[D3DTSS_ADDRESSV];
        if (!c->tex[0]->pow2 || au == D3DTADDRESS_BORDER || av == D3DTADDRESS_BORDER)
            return 0;
        if (au != D3DTADDRESS_WRAP || av != D3DTADDRESS_WRAP)
            f |= M_ADDR;
        if (c->mip[0] == 2 && c->tex[0]->nlev > 1)
            f |= M_LV2;
    } else {
        col = alpha = SRC_DIF;
    }
    int tc = col == SRC_DIF ? 255 : 0, ta = alpha == SRC_DIF ? 255 : 0;
    int dc = col == SRC_TEX ? 0 : 255, da = alpha == SRC_TEX ? 0 : 255;
    m->tex_or = px_of(tc, tc, tc, ta);
    m->dif_and = px_of(dc, dc, dc, da);
    dc = dc ? 1 : 256;
    m->dif_add = px_of(dc, dc, dc, da ? 1 : 256);
    m->rgb = px_of(0xFFFF, 0xFFFF, 0xFFFF, 0);
    m->alpha = px_of(0, 0, 0, 0xFFFF);
    m->fog = px_unpack(c->fogcolor & 0xFFFFFF);
    m->one = px_of(256, 256, 256, 256);
    if (c->atest) {
        int hi;
        if (!alpha_run(c->afunc, (int)c->aref, &m->alo, &hi)) {
            PX_END();
            return 0;
        }
        m->arange = hi - m->alo;
        f |= M_ATEST;
    }
    if (c->blend) {
        DWORD sb = c->srcblend, db = c->dstblend;
        if (sb == D3DBLEND_BOTHSRCALPHA) { sb = D3DBLEND_SRCALPHA; db = D3DBLEND_INVSRCALPHA; }
        else if (sb == D3DBLEND_BOTHINVSRCALPHA) { sb = D3DBLEND_INVSRCALPHA; db = D3DBLEND_SRCALPHA; }
        if (sb == D3DBLEND_SRCALPHA && db == D3DBLEND_INVSRCALPHA) {
            f |= M_ALPHA;
        } else if (sb == D3DBLEND_ONE && db == D3DBLEND_ONE) {
            f |= M_ADD;
        } else if (factor_of(sb, &m->skind, &m->sinv, &m->sconst) && factor_of(db, &m->dkind, &m->dinv, &m->dconst)) {
            f |= M_BLEND;
        } else {
            PX_END();
            return 0;
        }
    }
    PX_END();
    c->one_colour = col == SRC_TEX && alpha == SRC_TEX;
    c->mixf = f;
    return 1;
}
