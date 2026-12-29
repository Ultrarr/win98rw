/* Software rasterizer: the pixels of a span in passes, for the states that
 * the loops of span.c and mix.c leave out: several texture stages, every
 * texture operation, stencil, 32-bit depth, border colours, sizes that are
 * not powers of two, 24-bit targets.
 *
 * At most RUN pixels go through at a time. Each pass is a short loop over
 * all of them that hands on 32-bit ARGB colours and the pixels still alive:
 *
 *   depth and stencil -> colours -> a texture and its operation for each
 *     stage -> alpha test -> specular colour, fog -> blending -> store
 *
 * When a texel or the alpha test can still drop a pixel, depth and stencil
 * are written after that. pass_pick works out once per state what a
 * pass needs and leaves out what nobody looks at: alpha that is not used, a
 * vertex colour that no stage takes, all colours of a draw that only
 * changes the stencil. The results are those of span_generic to the bit.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "filter.h"

enum { RUN = 32 };

enum { NEED_C = 1, NEED_A = 2 };                /* the colour and the alpha of a value */

/* the bits of a comparison: less 1, equal 2, greater 4 */
static inline int cmp_bits(DWORD func) { return func - 1 < 8 ? (int)func - 1 : 7; }
static inline int cmp_pass(int bits, DWORD a, DWORD b) { return bits & (a < b ? 1 : a == b ? 2 : 4); }

/* ---------------------------------------------------- depth, stencil */

/* a depth in its place in the word; top: its bits are the upper ones */
static inline __attribute__((always_inline)) DWORD zword(const struct depth *d, DWORD z, int bytes, int top)
{
    if (top)
        return (bytes == 2 ? z >> 14 : z << 2) & d->mask;
    return depth_word(d, z);
}
static inline int z_top(const struct depth *d) { return d->lo + d->nbits == d->bytes * 8; }

/* the depth test of the pixels alive; with write it stores what passes.
 * Returns how many are left. */
static inline __attribute__((always_inline)) int depth_test(const struct swctx *c, BYTE *zp, DWORD z, DWORD dz, int n, BYTE *m,
                                                            int bytes, int write)
{
    const struct depth *d = &c->z;
    const struct passes *p = &c->pass;
    int f = p->zcmp, live = 0, top = z_top(d);
    DWORD mask = d->mask, less = f == 1 ? 1u << d->lo : 0;
    if (f == 1 || f == 3) {                     /* LESS, LESSEQUAL */
        for (int i = 0; i < n; i++, zp += bytes, z += dz) {
            DWORD v = zword(d, z, bytes, top), w = bytes == 2 ? *(WORD *)zp : *(DWORD *)zp;
            if (!m[i])
                continue;
            if (v + less > (w & mask)) {
                m[i] = 0;
                continue;
            }
            live++;
            if (write && bytes == 2)
                *(WORD *)zp = (WORD)((w & ~mask) | v);
            else if (write)
                *(DWORD *)zp = (w & ~mask) | v;
        }
        return live;
    }
    for (int i = 0; i < n; i++, zp += bytes, z += dz) {
        DWORD v = zword(d, z, bytes, top), w = bytes == 2 ? *(WORD *)zp : *(DWORD *)zp;
        if (!m[i])
            continue;
        if (!cmp_pass(f, v, w & mask)) {
            m[i] = 0;
            continue;
        }
        live++;
        if (write && bytes == 2)
            *(WORD *)zp = (WORD)((w & ~mask) | v);
        else if (write)
            *(DWORD *)zp = (w & ~mask) | v;
    }
    return live;
}

static int depth_t16(const struct swctx *c, BYTE *zp, DWORD z, DWORD dz, int n, BYTE *m) { return depth_test(c, zp, z, dz, n, m, 2, 0); }
static int depth_w16(const struct swctx *c, BYTE *zp, DWORD z, DWORD dz, int n, BYTE *m) { return depth_test(c, zp, z, dz, n, m, 2, 1); }
static int depth_t32(const struct swctx *c, BYTE *zp, DWORD z, DWORD dz, int n, BYTE *m) { return depth_test(c, zp, z, dz, n, m, 4, 0); }
static int depth_w32(const struct swctx *c, BYTE *zp, DWORD z, DWORD dz, int n, BYTE *m) { return depth_test(c, zp, z, dz, n, m, 4, 1); }

/* the depth of the pixels that got through a test made before */
static void depth_store(const struct swctx *c, BYTE *zp, DWORD z, DWORD dz, int n, const BYTE *m)
{
    const struct depth *d = &c->z;
    DWORD keep = ~d->mask;
    if (d->bytes == 2) {
        for (WORD *q = (WORD *)zp; n; n--, q++, z += dz)
            if (*m++)
                *q = (WORD)((*q & keep) | depth_word(d, z));
    } else {
        for (DWORD *q = (DWORD *)zp; n; n--, q++, z += dz)
            if (*m++)
                *q = (*q & keep) | depth_word(d, z);
    }
}

/* a stencil operation on the bits in their place in the depth word */
static inline DWORD stencil_new(DWORD op, DWORD v, DWORD ref, DWORD bits, DWORD one)
{
    switch (op) {
    case D3DSTENCILOP_ZERO: return 0;
    case D3DSTENCILOP_REPLACE: return ref;
    case D3DSTENCILOP_INCRSAT: return v == bits ? v : v + one;
    case D3DSTENCILOP_DECRSAT: return v ? v - one : 0;
    case D3DSTENCILOP_INVERT: return v ^ bits;
    case D3DSTENCILOP_INCR: return (v + one) & bits;
    case D3DSTENCILOP_DECR: return (v - one) & bits;
    default: return v;
    }
}

/* stencil test, depth test and what both write */
static inline __attribute__((always_inline)) int stencil_test(const struct swctx *c, BYTE *zp, DWORD z, DWORD dz, int n, BYTE *m,
                                                              int bytes)
{
    const struct depth *d = &c->z;
    const struct passes *p = &c->pass;
    int sf = p->scmp, zf = p->zcmp, live = 0, top = z_top(d);
    DWORD zmask = d->mask, bits = d->smask, one = 1u << d->slo, ref = p->sref, tmask = p->smask, tref = ref & tmask, wm = p->swrite;
    DWORD zw = c->zwrite ? zmask : 0;
    const DWORD *ops = p->sop;                  /* stencil fails, depth fails, passes */
    for (int i = 0; i < n; i++, zp += bytes, z += dz) {
        if (!m[i])
            continue;
        DWORD v = zword(d, z, bytes, top), w = bytes == 2 ? *(WORD *)zp : *(DWORD *)zp, old = w, op;
        if (!cmp_pass(sf, tref, w & tmask)) {
            op = ops[0];
            m[i] = 0;
        } else if (!cmp_pass(zf, v, w & zmask)) {
            op = ops[1];
            m[i] = 0;
        } else {
            op = ops[2];
            live++;
            w = (w & ~zw) | (v & zw);
        }
        if (op != D3DSTENCILOP_KEEP)
            w = (w & ~wm) | (stencil_new(op, w & bits, ref, bits, one) & wm);
        if (w == old)
            continue;
        if (bytes == 2)
            *(WORD *)zp = (WORD)w;
        else
            *(DWORD *)zp = w;
    }
    return live;
}

static int stencil_16(const struct swctx *c, BYTE *zp, DWORD z, DWORD dz, int n, BYTE *m) { return stencil_test(c, zp, z, dz, n, m, 2); }
static int stencil_32(const struct swctx *c, BYTE *zp, DWORD z, DWORD dz, int n, BYTE *m) { return stencil_test(c, zp, z, dz, n, m, 4); }

/* ----------------------------------------------------------- textures */

static inline int pass_address(int i, int mask, DWORD mode)
{
    if (mode == D3DTADDRESS_CLAMP)
        return i < 0 ? 0 : i > mask ? mask : i;
    if (mode == D3DTADDRESS_MIRROR && (i & (mask + 1)))
        i = ~i;
    return i & mask;
}

/* the texels of n pixels; with a colour key 0 where it took one. m: only
 * these, NULL for all; half: u and v are those of the level above */
static inline __attribute__((always_inline)) void sample(const struct swlevel *t, const DWORD *tss, int keyed, int u, int v, int du,
                                                         int dv, int n, const BYTE *m, DWORD *o, int lin, int modes, int half)
{
    const DWORD *tx = t->argb;
    int lw = t->lw, wm = t->wmask, hm = t->hmask;
    DWORD mu = modes ? tss[D3DTSS_ADDRESSU] : D3DTADDRESS_WRAP, mv = modes ? tss[D3DTSS_ADDRESSV] : D3DTADDRESS_WRAP;
#define AT(X, Y) tx[((modes ? pass_address(Y, hm, mv) : (Y) & hm) << lw) + (modes ? pass_address(X, wm, mu) : (X) & wm)]
    for (int i = 0; i < n; i++, u += du, v += dv) {
        int pu = u >> half, pv = v >> half;
        if (m && !m[i])
            continue;
        if (!lin) {
            o[i] = AT(pu >> 16, pv >> 16);
            continue;
        }
        /* keyed: the nearest texel decides, so the key keeps sharp edges */
        if (keyed && !AT(pu >> 16, pv >> 16)) {
            o[i] = 0;
            continue;
        }
        int uu = pu - 0x8000, vv = pv - 0x8000, x0 = uu >> 16, y0 = vv >> 16, x1 = x0 + 1, y1 = y0 + 1;
        if (modes) {
            x0 = pass_address(x0, wm, mu); x1 = pass_address(x1, wm, mu);
            y0 = pass_address(y0, hm, mv); y1 = pass_address(y1, hm, mv);
        } else {
            x0 &= wm; x1 &= wm; y0 &= hm; y1 &= hm;
        }
        const DWORD *r0 = tx + (y0 << lw), *r1 = tx + (y1 << lw);
        o[i] = px_pack(px_bilin(r0[x0], r0[x1], r1[x0], r1[x1], (DWORD)uu >> 8 & 255, (DWORD)vv >> 8 & 255));
    }
#undef AT
}

/* border colours and sizes that are not powers of two */
static __attribute__((noinline)) void sample_odd(const struct swlevel *t, const DWORD *tss, int keyed, int u, int v, int du, int dv,
                                                 int n, const BYTE *m, DWORD *o, int lin, int half)
{
    for (int i = 0; i < n; i++, u += du, v += dv) {
        int c[4];
        if (m && !m[i])
            continue;
        tex_sample(t, tss, keyed, lin, u >> half, v >> half, c);
        o[i] = c[3] < 0 ? 0 : (DWORD)c[3] << 24 | (DWORD)c[0] << 16 | (DWORD)c[1] << 8 | (DWORD)c[2];
    }
}

static inline __attribute__((always_inline)) void sample_level(const struct swlevel *t, const DWORD *tss, int keyed, int u, int v,
                                                               int du, int dv, int n, const BYTE *m, DWORD *o, int lin, int kind,
                                                               int half)
{
    if (kind == TEX_ODD)
        sample_odd(t, tss, keyed, u, v, du, dv, n, m, o, lin, half);
    else if (kind == TEX_MODES && lin)
        sample(t, tss, keyed, u, v, du, dv, n, m, o, 1, 1, half);
    else if (kind == TEX_MODES)
        sample(t, tss, keyed, u, v, du, dv, n, m, o, 0, 1, half);
    else if (lin)
        sample(t, tss, keyed, u, v, du, dv, n, m, o, 1, 0, half);
    else
        sample(t, tss, keyed, u, v, du, dv, n, m, o, 0, 0, half);
}

/* the linear mipmap filter: the next level, weighted */
static __attribute__((noinline)) void next_level(const struct swlevel *t, const DWORD *tss, int keyed, int u, int v, int du, int dv,
                                                 int n, const BYTE *m, DWORD *o, int lin, int kind, int f)
{
    DWORD t2[RUN];
    sample_level(t, tss, keyed, u, v, du, dv, n, m, t2, lin, kind, 1);
    for (int i = 0; i < n; i++)
        if ((!m || m[i]) && (!keyed || (o[i] && t2[i])))
            o[i] = px_pack(px_mix(px_unpack(t2[i]), px_unpack(o[i]), f));
}

/* the texture of stage st for the pixels x to x + n; returns how many
 * are left */
static int texture(const struct swctx *c, const struct span *s, int st, int x, int n, int live, BYTE *m, DWORD *o)
{
    const DWORD *tss = c->tss[st];
    int kind = c->pass.st[st].kind, keyed = c->tex[st]->keyed, lin = s->lin[st];
    int du = s->du[st], dv = s->dv[st], u = s->u[st] + du * x, v = s->v[st] + dv * x;
    const BYTE *only = live == n ? NULL : m;
    sample_level(s->lv[st], tss, keyed, u, v, du, dv, n, only, o, lin, kind, 0);
    if (s->lv2[st])
        next_level(s->lv2[st], tss, keyed, u, v, du, dv, n, only, o, lin, kind, s->mipf[st]);
    if (keyed)
        for (int i = 0; i < n; i++)
            if (m[i] && !o[i]) {
                m[i] = 0;
                live--;
            }
    return live;
}

/* --------------------------------------------------------- operations */

/* what an operation gives; w: the texture's, vertex's, factor's or
 * current colour, whose alpha it mixes by */
static inline __attribute__((always_inline)) px op_px(int op, px a, px b, px w)
{
    switch (op) {
    case D3DTOP_MODULATE: return px_mulx(a, b);
    case D3DTOP_MODULATE2X: a = px_mulx(a, b); return px_adds(a, a);
    case D3DTOP_MODULATE4X: a = px_mulx(a, b); a = px_adds(a, a); return px_adds(a, a);
    case D3DTOP_ADD: return px_adds(a, b);
    case D3DTOP_ADDSIGNED: return px_min255(px_less128(px_add(a, b)));
    case D3DTOP_ADDSIGNED2X: a = px_less128(px_add(a, b)); return px_min255(px_add(a, a));
    case D3DTOP_SUBTRACT: return px_subs(a, b);
    case D3DTOP_ADDSMOOTH: return px_sub(px_add(a, b), px_mulx(a, b));
    case D3DTOP_BLENDDIFFUSEALPHA:              /* all that mix by an alpha */
        w = px_aaaa(w);
        return px_adds(px_mulx(a, w), px_mulx(b, px_inv(w)));
    case D3DTOP_BLENDTEXTUREALPHAPM: return px_adds(a, px_mulx(b, px_inv(px_aaaa(w))));
    case D3DTOP_MODULATEALPHA_ADDCOLOR: return px_adds(a, px_mulx(px_aaaa(a), b));
    case D3DTOP_MODULATECOLOR_ADDALPHA: return px_adds(px_mulx(a, b), px_aaaa(a));
    case D3DTOP_MODULATEINVALPHA_ADDCOLOR: return px_adds(a, px_mulx(px_inv(px_aaaa(a)), b));
    case D3DTOP_MODULATEINVCOLOR_ADDALPHA: return px_adds(px_mulx(px_inv(a), b), px_aaaa(a));
    default: return px_dot3(a, b);
    }
}

typedef void (*op_fn)(DWORD *o, const DWORD *a, const DWORD *b, const DWORD *w, int n);
#define OP(NAME, OPER, W) \
    static void NAME(DWORD *o, const DWORD *a, const DWORD *b, const DWORD *w, int n) \
    { \
        (void)w; \
        for (int i = 0; i < n; i++) { \
            px pa = px_unpack(a[i]), pb = px_unpack(b[i]); \
            o[i] = px_pack(op_px(OPER, pa, pb, W ? px_unpack(w[i]) : pa)); \
        } \
    }
OP(op_mod, D3DTOP_MODULATE, 0) OP(op_mod2, D3DTOP_MODULATE2X, 0) OP(op_mod4, D3DTOP_MODULATE4X, 0)
OP(op_add, D3DTOP_ADD, 0) OP(op_adds, D3DTOP_ADDSIGNED, 0) OP(op_adds2, D3DTOP_ADDSIGNED2X, 0)
OP(op_sub, D3DTOP_SUBTRACT, 0) OP(op_smooth, D3DTOP_ADDSMOOTH, 0) OP(op_blend, D3DTOP_BLENDDIFFUSEALPHA, 1)
OP(op_pm, D3DTOP_BLENDTEXTUREALPHAPM, 1) OP(op_maac, D3DTOP_MODULATEALPHA_ADDCOLOR, 0)
OP(op_mcaa, D3DTOP_MODULATECOLOR_ADDALPHA, 0) OP(op_miac, D3DTOP_MODULATEINVALPHA_ADDCOLOR, 0)
OP(op_mica, D3DTOP_MODULATEINVCOLOR_ADDALPHA, 0) OP(op_dot3, D3DTOP_DOTPRODUCT3, 0)

/* by D3DTOP_*; NULL: a selection (pass_pick) */
static const op_fn op_table[D3DTOP_DOTPRODUCT3 + 1] = {
    [D3DTOP_MODULATE] = op_mod, [D3DTOP_MODULATE2X] = op_mod2, [D3DTOP_MODULATE4X] = op_mod4,
    [D3DTOP_ADD] = op_add, [D3DTOP_ADDSIGNED] = op_adds, [D3DTOP_ADDSIGNED2X] = op_adds2, [D3DTOP_SUBTRACT] = op_sub,
    [D3DTOP_ADDSMOOTH] = op_smooth, [D3DTOP_BLENDDIFFUSEALPHA] = op_blend, [D3DTOP_BLENDTEXTUREALPHA] = op_blend,
    [D3DTOP_BLENDFACTORALPHA] = op_blend, [D3DTOP_BLENDTEXTUREALPHAPM] = op_pm, [D3DTOP_BLENDCURRENTALPHA] = op_blend,
    [D3DTOP_MODULATEALPHA_ADDCOLOR] = op_maac, [D3DTOP_MODULATECOLOR_ADDALPHA] = op_mcaa,
    [D3DTOP_MODULATEINVALPHA_ADDCOLOR] = op_miac, [D3DTOP_MODULATEINVCOLOR_ADDALPHA] = op_mica,
    [D3DTOP_DOTPRODUCT3] = op_dot3,
};

/* the arrays an argument can name */
struct values {
    const DWORD *cur, *dif, *spc, *tex, *factor;
};

static inline const DWORD *value(const struct values *v, DWORD a)
{
    switch (a & D3DTA_SELECTMASK) {
    case D3DTA_DIFFUSE: return v->dif;
    case D3DTA_TEXTURE: return v->tex;
    case D3DTA_TFACTOR: return v->factor;
    case D3DTA_SPECULAR: return v->spc;
    default: return v->cur;
    }
}

/* an argument with its modifiers; tmp: room for it if it has some */
static const DWORD *argument(const struct values *v, DWORD a, DWORD *tmp, int n)
{
    const DWORD *q = value(v, a);
    if (!(a & (D3DTA_COMPLEMENT | D3DTA_ALPHAREPLICATE)))
        return q;
    DWORD inv = a & D3DTA_COMPLEMENT ? 0xFFFFFFFF : 0;
    if (a & D3DTA_ALPHAREPLICATE)
        for (int i = 0; i < n; i++)
            tmp[i] = ((q[i] ^ inv) >> 24) * 0x01010101;
    else
        for (int i = 0; i < n; i++)
            tmp[i] = q[i] ^ inv;
    return tmp;
}

static const DWORD *weight(const struct values *v, DWORD op)
{
    switch (op) {
    case D3DTOP_BLENDDIFFUSEALPHA: return v->dif;
    case D3DTOP_BLENDFACTORALPHA: return v->factor;
    case D3DTOP_BLENDCURRENTALPHA: return v->cur;
    default: return v->tex;
    }
}

/* one operation: the result is in o, or it is another array as it is */
static const DWORD *operate(const struct values *v, DWORD op, DWORD a1, DWORD a2, DWORD *o, int n)
{
    DWORD t1[RUN], t2[RUN];
    if (!op_table[op])
        return argument(v, op == D3DTOP_SELECTARG2 ? a2 : a1, o, n);
    const DWORD *x = argument(v, a1, t1, n), *y = argument(v, a2, t2, n);
    op_table[op](o, x, y, weight(v, op), n);
    return o;
}

/* the colour of one array, the alpha of another; o may be either */
static void join(DWORD *o, const DWORD *col, const DWORD *alpha, int n)
{
    for (int i = 0; i < n; i++)
        o[i] = (col[i] & 0xFFFFFF) | (alpha[i] & 0xFF000000);
}

/* ------------------------------------------------------------- output */

/* a target's pixels as ARGB, the top bits of a channel repeated below */
static __attribute__((noinline)) void fetch(const struct target *t, const BYTE *d, DWORD *o, int n)
{
    int bpp = t->bpp;
    for (int i = 0; i < n; i++, d += bpp) {
        if (t->is565) {
            DWORD p = *(const WORD *)d;
            o[i] = 0xFF000000 | (p & 0xF800) << 8 | (p & 0xE000) << 3 | (p & 0x7E0) << 5 | (p & 0x600) >> 1 | (p & 0x1F) << 3 | (p & 0x1C) >> 2;
            continue;
        }
        if (t->is8) {
            o[i] = t->pal->argb[*d] | 0xFF000000;
            continue;
        }
        DWORD v = bpp == 2 ? *(const WORD *)d : bpp == 3 ? (DWORD)d[0] | (DWORD)d[1] << 8 | (DWORD)d[2] << 16 : *(const DWORD *)d;
        if (t->is32) {
            o[i] = v | 0xFF000000;
            continue;
        }
        DWORD r = (v >> t->r_sh & ((1u << t->r_bits) - 1)) << (8 - t->r_bits), g = (v >> t->g_sh & ((1u << t->g_bits) - 1)) << (8 - t->g_bits);
        DWORD b = (v >> t->b_sh & ((1u << t->b_bits) - 1)) << (8 - t->b_bits);
        o[i] = 0xFF000000 | (r | r >> t->r_bits) << 16 | (g | g >> t->g_bits) << 8 | b | b >> t->b_bits;
    }
}

static inline __attribute__((always_inline)) px blend_factor(DWORD f, px src, px dst)
{
    switch (f) {
    case D3DBLEND_ZERO: case D3DBLEND_INVDESTALPHA: case D3DBLEND_SRCALPHASAT: return px_of(0, 0, 0, 0);     /* the target's alpha is 1 */
    case D3DBLEND_SRCCOLOR: return src;
    case D3DBLEND_INVSRCCOLOR: return px_inv(src);
    case D3DBLEND_SRCALPHA: return px_aaaa(src);
    case D3DBLEND_INVSRCALPHA: return px_inv(px_aaaa(src));
    case D3DBLEND_DESTCOLOR: return dst;
    case D3DBLEND_INVDESTCOLOR: return px_inv(dst);
    default: return px_of(255, 255, 255, 255);
    }
}

/* source q and target t to o */
static void blend_alpha(DWORD *o, const DWORD *q, const DWORD *t, int n, DWORD sb, DWORD db)
{
    (void)sb; (void)db;
    for (int i = 0; i < n; i++) {
        px src = px_unpack(q[i]), dst = px_unpack(t[i]), w = px_aaaa(src);
        o[i] = px_pack(px_adds(px_mulx(src, w), px_mulx(dst, px_inv(w))));
    }
}

static void blend_add(DWORD *o, const DWORD *q, const DWORD *t, int n, DWORD sb, DWORD db)
{
    (void)sb; (void)db;
    for (int i = 0; i < n; i++)
        o[i] = px_pack(px_adds(px_unpack(q[i]), px_unpack(t[i])));
}

static void blend_any(DWORD *o, const DWORD *q, const DWORD *t, int n, DWORD sb, DWORD db)
{
    for (int i = 0; i < n; i++) {
        px src = px_unpack(q[i]), dst = px_unpack(t[i]);
        o[i] = px_pack(px_adds(px_mulx(src, blend_factor(sb, src, dst)), px_mulx(dst, blend_factor(db, src, dst))));
    }
}

/* m: the pixels to write, NULL for all */
static void store(const struct target *t, BYTE *d, const DWORD *q, int n, const BYTE *m)
{
#define EACH(TYPE, X) \
    for (TYPE *w = (TYPE *)d; n; n--, w++, q++) { \
        DWORD v = *q; \
        if (!m || *m++) \
            *w = (TYPE)(X); \
    }
    if (t->is565 && !m) {
        EACH(WORD, (v >> 8 & 0xF800) | (v >> 5 & 0x7E0) | (v >> 3 & 0x1F))
    } else if (t->is565) {
        EACH(WORD, (v >> 8 & 0xF800) | (v >> 5 & 0x7E0) | (v >> 3 & 0x1F))
    } else if (t->is32) {
        EACH(DWORD, (v & 0xFFFFFF) | t->amask)
    } else {
        int bpp = t->bpp;
        for (; n; n--, d += bpp) {
            DWORD v = *q++;
            if (m && !*m++)
                continue;
            v = pack_color(t, (int)(v >> 16 & 255), (int)(v >> 8 & 255), (int)(v & 255));
            if (bpp == 2)
                *(WORD *)d = (WORD)v;
            else if (bpp == 4)
                *(DWORD *)d = v;
            else
                d[0] = (BYTE)v;
            if (bpp == 3) {
                d[1] = (BYTE)(v >> 8);
                d[2] = (BYTE)(v >> 16);
            }
        }
    }
#undef EACH
}

/* ---------------------------------------------------------- the passes */

/* four interpolated channels of n pixels from pixel x on */
static void colours(DWORD *o, int r, int g, int b, int a, int dr, int dg, int db, int da, int x, int n)
{
    if (!(dr | dg | db | da)) {
        DWORD v = (DWORD)a << 8 & 0xFF000000;
        v |= (DWORD)r & 0xFF0000;
        v |= ((DWORD)g >> 8 & 0xFF00) | ((DWORD)b >> 16 & 0xFF);
        for (int i = 0; i < n; i++)
            o[i] = v;
        return;
    }
    struct ramp p;
    if (x) {                                    /* most spans are short */
        r += dr * x; g += dg * x; b += db * x; a += da * x;
    }
    ramp_init(&p, r, g, b, a, dr, dg, db, da);
    for (int i = 0; i < n; i++) {
        o[i] = px_pack(ramp_at(&p));
        ramp_step(&p);
    }
}

static const DWORD white[RUN] = { [0 ... RUN - 1] = 0xFFFFFFFF };

/* the texture stages; returns the colours, *live the pixels left */
static const DWORD *stages(const struct swctx *c, const struct span *s, int x, int n, int *live, BYTE *m, struct values *v,
                           DWORD *cur, DWORD tex[2][RUN])
{
    const struct passes *p = &c->pass;
    for (int st = 0; st < p->nst; st++) {
        const struct pass_stage *g = &p->st[st];
        v->tex = white;
        if (g->kind != TEX_NONE) {
            *live = texture(c, s, st, x, n, *live, m, tex[st]);
            if (!*live)
                break;
            v->tex = tex[st];
        }
        if (!g->need)
            continue;
        if (g->same || g->need == NEED_C) {
            v->cur = operate(v, g->cop, g->ca1, g->ca2, cur, n);
            continue;
        }
        const DWORD *col = v->cur, *alpha = v->cur;
        DWORD tc[RUN], ta[RUN];
        if (g->need & NEED_C)
            col = operate(v, g->cop, g->ca1, g->ca2, tc, n);
        if (g->aop != D3DTOP_DISABLE)
            alpha = operate(v, g->aop, g->aa1, g->aa2, ta, n);
        if (col == alpha) {
            v->cur = col;
            continue;
        }
        join(cur, col, alpha, n);
        v->cur = cur;
    }
    return v->cur;
}

static void run(struct swctx *c, const struct span *s, int x, int n)
{
    const struct passes *p = &c->pass;
    BYTE m[RUN] __attribute__((aligned(4))), *zp = s->zp ? s->zp + x * c->z.bytes : NULL, *d = s->dst + x * c->t.bpp;
    DWORD z = s->z + (DWORD)(s->dz * x), dz = (DWORD)s->dz;
    DWORD dif[RUN], spc[RUN], fac[RUN], tex[2][RUN], cur[RUN];
    int live = n;
    for (int i = 0; i < n; i += 4)
        *(DWORD *)(m + i) = 0x01010101;
    if (p->first) {
        live = p->first(c, zp, z, dz, n, m);
        if (!live)
            return;
    }
    const DWORD *q = dif;
    if (p->use & USE_DIF)
        colours(dif, s->r, s->g, s->b, s->a, s->dr, s->dg, s->db, s->da, x, n);
    if (p->use & USE_SPC || p->spec || p->fog)
        colours(spc, s->sr, s->sg, s->sb, s->f, s->dsr, s->dsg, s->dsb, s->df, x, n);
    if (p->use & USE_FACTOR)
        for (int i = 0; i < n; i++)
            fac[i] = p->factor;
    if (p->nst) {
        struct values v = { dif, dif, spc, white, fac };
        q = stages(c, s, x, n, &live, m, &v, cur, tex);
        if (!live)
            return;
    }
    if (c->atest) {
        int f = p->acmp;
        for (int i = 0; i < n; i++)
            if (m[i] && !cmp_pass(f, q[i] >> 24, c->aref)) {
                m[i] = 0;
                live--;
            }
        if (!live)
            return;
    }
    if (p->last) {
        live = p->last(c, zp, z, dz, n, m);
        if (!live)
            return;
    } else if (p->zlate) {
        depth_store(c, zp, z, dz, n, m);
    }
    if (!p->colour)
        return;
    if (p->spec || p->fog) {
        px rgb = px_of(0xFFFF, 0xFFFF, 0xFFFF, 0), fog = px_unpack(c->fogcolor & 0xFFFFFF);
        for (int i = 0; i < n; i++) {
            px col = px_unpack(q[i]), sp = px_unpack(spc[i]);
            if (p->spec)
                col = px_adds(col, px_and(sp, rgb));
            if (p->fog) {
                sp = px_aaaa(sp);
                col = px_mixx(col, fog, sp);
            }
            cur[i] = (px_pack(col) & 0xFFFFFF) | (q[i] & 0xFF000000);
        }
        q = cur;
    }
    if (p->blend) {
        DWORD *t = q == tex[0] ? tex[1] : tex[0];       /* the colours may be a texture's as they are */
        fetch(&c->t, d, t, n);
        p->blend(cur, q, t, n, p->sb, p->db);
        q = cur;
    }
    store(&c->t, d, q, n, live == n ? NULL : m);
}

static void span_pass(struct span *s)
{
    int n = s->n;
    for (int x = 0; x < n; x += RUN)
        run(s->c, s, x, n - x < RUN ? n - x : RUN);
    PX_END();
}

/* The vertex colour alone on a 565 or 32-bit target with a 24-bit depth
 * tested by LESS or LESSEQUAL and written: one loop, for small triangles */
static inline __attribute__((always_inline)) void plain(struct span *s, int bpp)
{
    const struct swctx *c = s->c;
    DWORD mask = c->z.mask, less = c->pass.zcmp == 1 ? 1u << c->z.lo : 0, z = s->z, amask = c->t.amask;
    DWORD *zp = (DWORD *)s->zp;
    BYTE *d = s->dst, *end = d + s->n * bpp;
    struct ramp p;
    ramp_init(&p, s->r, s->g, s->b, s->a, s->dr, s->dg, s->db, s->da);
    for (; d != end; d += bpp, zp++, z += (DWORD)s->dz) {
        DWORD v = z << 2 & mask, w = *zp;
        if (v + less <= (w & mask)) {
            *zp = (w & ~mask) | v;
            v = px_pack(ramp_at(&p));
            if (bpp == 2)
                *(WORD *)d = (WORD)((v >> 8 & 0xF800) | (v >> 5 & 0x7E0) | (v >> 3 & 0x1F));
            else
                *(DWORD *)d = (v & 0xFFFFFF) | amask;
        }
        ramp_step(&p);
    }
    PX_END();
}

static void plain_565(struct span *s) { plain(s, 2); }
static void plain_32(struct span *s) { plain(s, 4); }

/* -------------------------------------------------------------- choice */

/* the loop for a triangle; spec, fog: it has a specular colour, fog */
span_fn pass_span(struct swctx *c, int spec, int fog)
{
    c->pass.spec = spec;
    c->pass.fog = fog;
    if (c->pass.simple && !spec && !fog)
        return c->t.is32 ? plain_32 : plain_565;
    return span_pass;
}

/* an operation as the table knows it: one it has not keeps the colour */
static void known(DWORD *op, DWORD *a1)
{
    if (*op == D3DTOP_SELECTARG2 || (*op <= D3DTOP_DOTPRODUCT3 && op_table[*op]))
        return;
    if (*op != D3DTOP_SELECTARG1 && *op != D3DTOP_PREMODULATE)
        *a1 = D3DTA_CURRENT;
    *op = D3DTOP_SELECTARG1;
}

/* as an operation of the alpha channel these give their first argument */
static DWORD alpha_op(DWORD op)
{
    return op >= D3DTOP_MODULATEALPHA_ADDCOLOR && op <= D3DTOP_MODULATEINVCOLOR_ADDALPHA ? D3DTOP_SELECTARG1 : op;
}

/* what an operation reads: a mark for an array, and of the current colour
 * NEED_C or NEED_A */
static int reads(DWORD op, DWORD a1, DWORD a2, int part, int *use)
{
    int need = 0;
    DWORD a[2] = { a1, a2 };
    for (int i = 0; i < 2; i++) {
        if ((op == D3DTOP_SELECTARG1 && i) || (op == D3DTOP_SELECTARG2 && !i))
            continue;
        switch (a[i] & D3DTA_SELECTMASK) {
        case D3DTA_DIFFUSE: *use |= USE_DIF; break;
        case D3DTA_TEXTURE: *use |= USE_TEX; break;
        case D3DTA_TFACTOR: *use |= USE_FACTOR; break;
        case D3DTA_SPECULAR: *use |= USE_SPC; break;
        default:
            need |= a[i] & D3DTA_ALPHAREPLICATE ? NEED_A : part;
            if (op >= D3DTOP_MODULATEALPHA_ADDCOLOR && op <= D3DTOP_MODULATEINVCOLOR_ADDALPHA)
                need |= NEED_A;
            break;
        }
    }
    switch (op) {
    case D3DTOP_BLENDDIFFUSEALPHA: *use |= USE_DIF; break;
    case D3DTOP_BLENDFACTORALPHA: *use |= USE_FACTOR; break;
    case D3DTOP_BLENDCURRENTALPHA: need |= NEED_A; break;
    case D3DTOP_BLENDTEXTUREALPHA: case D3DTOP_BLENDTEXTUREALPHAPM: *use |= USE_TEX; break;
    case D3DTOP_DOTPRODUCT3: if (need) need |= NEED_C; break;
    default: break;
    }
    return need;
}

static int blend_reads_alpha(DWORD f) { return f == D3DBLEND_SRCALPHA || f == D3DBLEND_INVSRCALPHA; }

/* the stages: what each has to work out. need: what is wanted of the last
 * one's result. Returns whether a colour key can drop pixels. */
static int pick_stages(struct swctx *c, int need)
{
    struct passes *p = &c->pass;
    int keyed = 0;
    p->nst = 0;
    p->use = 0;
    for (int st = c->nstages < STAGES ? c->nstages - 1 : STAGES - 1; st >= 0; st--) {
        const DWORD *t = c->tss[st];
        struct pass_stage *g = &p->st[st];
        const struct swtex *tx = st < 2 ? c->tex[st] : NULL;
        g->kind = TEX_NONE;
        g->need = 0;
        g->same = 0;
        g->cop = D3DTOP_SELECTARG1;
        if (c->uses_tex[st] && !tx)
            continue;                           /* a stage without its texture passes the colour on */
        g->cop = t[D3DTSS_COLOROP]; g->ca1 = t[D3DTSS_COLORARG1]; g->ca2 = t[D3DTSS_COLORARG2];
        g->aop = t[D3DTSS_ALPHAOP]; g->aa1 = t[D3DTSS_ALPHAARG1]; g->aa2 = t[D3DTSS_ALPHAARG2];
        g->need = (BYTE)need;
        known(&g->cop, &g->ca1);
        int use = 0, before = 0;
        if (g->cop == D3DTOP_DOTPRODUCT3) {     /* gives all four channels */
            g->same = 1;
            if (need) {
                g->need |= NEED_C;
                before = reads(g->cop, g->ca1, g->ca2, NEED_C, &use);
            }
        } else {
            if (g->aop != D3DTOP_DISABLE) {
                g->aop = alpha_op(g->aop);
                known(&g->aop, &g->aa1);
            }
            if (need & NEED_C)
                before |= reads(g->cop, g->ca1, g->ca2, NEED_C, &use);
            if (need & NEED_A)
                before |= g->aop == D3DTOP_DISABLE ? NEED_A : reads(g->aop, g->aa1, g->aa2, NEED_A, &use);
            /* one operation for both */
            g->same = g->cop == g->aop && alpha_op(g->cop) == g->cop && (g->cop == D3DTOP_SELECTARG2 || g->ca1 == g->aa1) &&
                      (g->cop == D3DTOP_SELECTARG1 || g->ca2 == g->aa2) && (need & NEED_C);
        }
        if (c->uses_tex[st] && (use & USE_TEX || tx->keyed)) {
            DWORD au = t[D3DTSS_ADDRESSU], av = t[D3DTSS_ADDRESSV];
            g->kind = !tx->pow2 || au == D3DTADDRESS_BORDER || av == D3DTADDRESS_BORDER ? TEX_ODD
                    : (au == D3DTADDRESS_CLAMP || au == D3DTADDRESS_MIRROR || av == D3DTADDRESS_CLAMP || av == D3DTADDRESS_MIRROR) ? TEX_MODES
                    : TEX_WRAP;
            keyed |= tx->keyed;
        }
        if (!p->nst && (g->need || g->kind != TEX_NONE))
            p->nst = st + 1;
        p->use |= use;
        need = before;
    }
    if (need)                                   /* the first stage's current colour is the vertex's */
        p->use |= USE_DIF;
    return keyed;
}

/* works the states out for pass_span */
void pass_pick(struct swctx *c)
{
    static int (*const tests[2][3])(const struct swctx *, BYTE *, DWORD, DWORD, int, BYTE *) = {
        { depth_t16, depth_w16, stencil_16 }, { depth_t32, depth_w32, stencil_32 },
    };
    struct passes *p = &c->pass;
    const DWORD *rs = c->rs;
    DWORD sb = c->srcblend, db = c->dstblend;
    if (sb == D3DBLEND_BOTHSRCALPHA) { sb = D3DBLEND_SRCALPHA; db = D3DBLEND_INVSRCALPHA; }
    else if (sb == D3DBLEND_BOTHINVSRCALPHA) { sb = D3DBLEND_INVSRCALPHA; db = D3DBLEND_SRCALPHA; }
    p->sb = sb;
    p->db = db;
    p->blend = !c->blend ? NULL : sb == D3DBLEND_SRCALPHA && db == D3DBLEND_INVSRCALPHA ? blend_alpha
             : sb == D3DBLEND_ONE && db == D3DBLEND_ONE ? blend_add : blend_any;
    /* nothing of the source, all of the target: only depth and stencil change */
    p->colour = !(c->blend && sb == D3DBLEND_ZERO && db == D3DBLEND_ONE);
    p->factor = rs[D3DRENDERSTATE_TEXTUREFACTOR];
    p->acmp = cmp_bits(c->afunc);
    int need = p->colour ? NEED_C : 0;
    if (c->atest || (p->colour && c->blend && (blend_reads_alpha(sb) || blend_reads_alpha(db))))
        need |= NEED_A;
    int drops = pick_stages(c, need) || c->atest;
    p->first = p->last = NULL;
    p->zlate = p->simple = 0;
    c->one_colour = !(p->use & USE_DIF);
    if (!c->z.bytes)
        return;
    p->zcmp = c->ztest ? cmp_bits(rs[D3DRENDERSTATE_ZFUNC]) : 7;
    int wide = c->z.bytes == 4;
    if (c->stencil) {
        DWORD bits = c->z.smask;
        p->scmp = cmp_bits(rs[D3DRENDERSTATE_STENCILFUNC]);
        p->sref = rs[D3DRENDERSTATE_STENCILREF] << c->z.slo & bits;
        p->smask = rs[D3DRENDERSTATE_STENCILMASK] << c->z.slo & bits;
        p->swrite = rs[D3DRENDERSTATE_STENCILWRITEMASK] << c->z.slo & bits;
        p->sop[0] = rs[D3DRENDERSTATE_STENCILFAIL];
        p->sop[1] = rs[D3DRENDERSTATE_STENCILZFAIL];
        p->sop[2] = rs[D3DRENDERSTATE_STENCILPASS];
        *(drops ? &p->last : &p->first) = tests[wide][2];
    } else {
        if (p->zcmp != 7 || (c->zwrite && !drops))
            p->first = tests[wide][c->zwrite && !drops];
        p->zlate = c->zwrite && drops;
        p->simple = wide && z_top(&c->z) && c->zwrite && (p->zcmp == 1 || p->zcmp == 3) && !p->nst && !drops && !c->blend &&
                    (c->t.is565 || c->t.is32);
    }
}
