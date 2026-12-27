/* W98GL.DLL: the pixels of a span.
 *
 * tri.c (or a line, a point, a pixel rectangle) gives a horizontal run of
 * pixels with its depth, colour, fog and texture coordinates, all stepped
 * in fixed point. It is drawn at most RUN pixels at a time, in passes over
 * those pixels that hand on 32-bit ARGB colours and a mask of the pixels
 * still alive:
 *
 *   stipple, depth -> colour -> texture -> environment -> fog
 *     -> alpha test -> stencil and depth writes -> blending -> dither, store
 *
 * A pass that the state does not need is left out, and one with MMX does
 * all four channels at once, so every state is reasonably fast and there
 * are no loops for each of their many combinations.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gl.h"
#ifdef __MMX__
#include <mmintrin.h>
typedef __m64 v64;
#endif

enum { RUN = 64 };

/* ------------------------------------------------------------- helpers */

int gl_compare(GLenum f, DWORD a, DWORD b)
{
    switch (f) {
    case GL_NEVER: return 0;
    case GL_LESS: return a < b;
    case GL_EQUAL: return a == b;
    case GL_LEQUAL: return a <= b;
    case GL_GREATER: return a > b;
    case GL_NOTEQUAL: return a != b;
    case GL_GEQUAL: return a >= b;
    default: return 1;
    }
}

DWORD stencil_apply(GLenum op, DWORD v, DWORD ref)
{
    switch (op) {
    case GL_ZERO: return 0;
    case GL_REPLACE: return ref & 255;
    case GL_INCR: return v < 255 ? v + 1 : 255;
    case GL_DECR: return v ? v - 1 : 0;
    case GL_INVERT: return ~v & 255;
    default: return v;
    }
}

DWORD logic_op(GLenum op, DWORD s, DWORD d)
{
    switch (op) {
    case GL_CLEAR: return 0;
    case GL_AND: return s & d;
    case GL_AND_REVERSE: return s & ~d;
    case GL_AND_INVERTED: return ~s & d;
    case GL_NOOP: return d;
    case GL_XOR: return s ^ d;
    case GL_OR: return s | d;
    case GL_NOR: return ~(s | d);
    case GL_EQUIV: return ~(s ^ d);
    case GL_INVERT: return ~d;
    case GL_OR_REVERSE: return s | ~d;
    case GL_COPY_INVERTED: return ~s;
    case GL_OR_INVERTED: return ~s | d;
    case GL_NAND: return ~(s & d);
    case GL_SET: return 0xFFFFFFFF;
    default: return s;
    }
}

/* a colour as the buffers store it, dithered for the place */
DWORD pack_pixel(const struct gl *c, DWORD v, int x, int y)
{
    if (c->d->px == 4)
        return v & 0xFFFFFF;
    const struct pipe *p = &c->p;
    const WORD *d = p->dith[y & 3][x & 3];
    DWORD b = ((v & 255) * p->mul[0] + d[0]) & p->cut[0], g = ((v >> 8 & 255) * p->mul[1] + d[1]) & p->cut[1],
          r = ((v >> 16 & 255) * p->mul[2] + d[2]) & p->cut[2];
    return c->d->is565 ? b >> 11 | g >> 5 | r : b >> 11 | g >> 6 | r >> 1;
}

/* a colour's pixels for all places */
static __attribute__((noinline)) void make_rows(struct gl *c, DWORD v)
{
    struct pipe *p = &c->p;
    p->one_color = v;
    DWORD b = (v & 255) * p->mul[0], g = (v >> 8 & 255) * p->mul[1], r = (v >> 16 & 255) * p->mul[2];
#ifdef __MMX__
    const v64 bb = _mm_set1_pi16((short)b), gg = _mm_set1_pi16((short)g), rr = _mm_set1_pi16((short)r), cut = _mm_set1_pi16((short)0xF800);
    const v64 sg = _mm_cvtsi32_si64(c->d->is565 ? 10 : 11), sr = _mm_cvtsi32_si64(c->d->is565 ? 0 : 1);
    v64 *k = (v64 *)p->one;
    for (const WORD *d = p->rows[0][0]; d != p->rows[1][0]; d += 8, k += 2) {
        v64 d5 = *(const v64 *)d, d6 = *(const v64 *)(d + 32);
        k[0] = k[1] = _mm_or_si64(_mm_srli_pi16(_mm_add_pi16(bb, d5), 11),
                                  _mm_or_si64(_mm_slli_pi16(_mm_srl_pi16(_mm_add_pi16(gg, d6), sg), 5),
                                              _mm_srl_pi16(_mm_and_si64(_mm_add_pi16(rr, d5), cut), sr)));
    }
    _mm_empty();
#else
    const DWORD cut = p->cut[1], down = c->d->is565 ? 0 : 1;
    for (int i = 0; i < 32; i++) {
        DWORD d5 = p->rows[0][i >> 3][i & 7], d6 = p->rows[1][i >> 3][i & 7];
        p->one[i >> 3][i & 7] = (WORD)((b + d5) >> 11 | ((g + d6) & cut) >> 5 >> down | ((r + d5) & 0xF800) >> down);
    }
#endif
}

/* a row of it, twice: any four from the first four on are right */
static inline const WORD *one_row(struct gl *c, DWORD v, int y)
{
    if (c->p.one_color != v)
        make_rows(c, v);
    return c->p.one[y & 3];
}

/* 5 and 6 bits to 8, in place for ARGB */
static DWORD wide_r[64], wide_g[64], wide_b[32];

void span_init(void)
{
    for (DWORD i = 0; i < 32; i++) {
        DWORD v = (i * 255 + 15) / 31;
        wide_r[i] = 0xFF000000 | v << 16;
        wide_b[i] = v;
    }
    for (DWORD i = 0; i < 64; i++)
        wide_g[i] = (i * 255 + 31) / 63 << 8;
}

void unpack_row(const struct drawable *d, const BYTE *p, int n, DWORD *o)
{
    if (d->px == 4) {
        for (int i = 0; i < n; i++)
            o[i] = ((const DWORD *)p)[i] | 0xFF000000;
        return;
    }
    const WORD *w = (const WORD *)p;
    if (d->is565)
        for (int i = 0; i < n; i++)
            o[i] = wide_r[w[i] >> 11] | wide_g[w[i] >> 5 & 63] | wide_b[w[i] & 31];
    else
        for (int i = 0; i < n; i++)
            o[i] = wide_r[w[i] >> 10 & 31] | wide_b[w[i] >> 5 & 31] << 8 | wide_b[w[i] & 31];
}

/* where a span is, from its address: spans mostly come row by row */
static void find_place(struct gl *c, const struct span *s)
{
    struct pipe *p = &c->p;
    int pitch = c->sw.t.pitch;
    unsigned off = (unsigned)(s->dst - p->row);
    if (off >= (unsigned)pitch) {
        off -= (unsigned)pitch;
        if (off < (unsigned)pitch) {
            p->y++;
            p->row += pitch;
        } else {
            off = (unsigned)(s->dst - c->sw.t.bits);
            p->y = (int)(off / (unsigned)pitch);
            p->row = c->sw.t.bits + p->y * pitch;
            off = (unsigned)(s->dst - p->row);
        }
    }
    p->x = (int)off / c->sw.t.bpp;
}

void span_place(struct gl *c, struct span *s, int x, int y)
{
    s->dst = c->sw.t.bits + y * c->sw.t.pitch + x * c->sw.t.bpp;
    s->zp = c->sw.z.bytes ? c->sw.z.bits + y * c->sw.z.pitch + x * c->sw.z.bytes : NULL;
}

/* --------------------------------------------------------------- depth */

/* The mask starts as all ones or the stipple's; these clear what fails.
 * They return how many are left. A depth is 16 bits, or 24 above 8 of
 * stencil. */
#define DEPTH_LOOP(NAME, T, FROM, KEEP, FAILS)                                                  \
static int NAME(T *zp, DWORD z, DWORD dz, int n, BYTE *m, int write)                            \
{                                                                                               \
    int left = 0;                                                                               \
    if (write)                                                                                  \
        for (int i = 0; i < n; i++, z += dz) {                                                  \
            DWORD v = FROM, o = zp[i]; (void)o; (void)v;                                               \
            if (m[i] && !(FAILS)) {                                                             \
                zp[i] = (T)(v | (o & KEEP));                                                    \
                left++;                                                                         \
            } else {                                                                            \
                m[i] = 0;                                                                       \
            }                                                                                   \
        }                                                                                       \
    else                                                                                        \
        for (int i = 0; i < n; i++, z += dz) {                                                  \
            DWORD v = FROM, o = zp[i]; (void)o; (void)v;                                               \
            if (m[i] && !(FAILS))                                                               \
                left++;                                                                         \
            else                                                                                \
                m[i] = 0;                                                                       \
        }                                                                                       \
    return left;                                                                                \
}
#define Z16 z >> 14
#define Z24 (z << 2 & 0xFFFFFF00)
DEPTH_LOOP(z16_less, WORD, Z16, 0, v >= o)
DEPTH_LOOP(z16_lequal, WORD, Z16, 0, v > o)
DEPTH_LOOP(z32_less, DWORD, Z24, 255, v >= (o & ~255u))
DEPTH_LOOP(z32_lequal, DWORD, Z24, 255, v > (o | 255))
DEPTH_LOOP(z16_always, WORD, Z16, 0, 0)
DEPTH_LOOP(z32_always, DWORD, Z24, 255, 0)

static int depth_other(const struct swctx *w, GLenum f, BYTE *zp, DWORD z, DWORD dz, int n, BYTE *m, int write)
{
    int left = 0;
    for (int i = 0; i < n; i++, z += dz) {
        if (!m[i])
            continue;
        int ok;
        if (w->z.bytes == 2) {
            WORD *q = (WORD *)zp + i;
            ok = gl_compare(f, Z16, *q);
            if (ok && write)
                *q = (WORD)(Z16);
        } else {
            DWORD *q = (DWORD *)zp + i;
            ok = gl_compare(f, Z24, *q & ~255u);
            if (ok && write)
                *q = Z24 | (*q & 255);
        }
        m[i] = (BYTE)ok;
        left += ok;
    }
    return left;
}

static int depth_run(struct gl *c, const struct span *s, int n, BYTE *m, int write)
{
    int wide = c->sw.z.bytes == 4;
    DWORD z = s->z, dz = (DWORD)s->dz;
    switch (c->p.zfunc) {
    case GL_LESS: return wide ? z32_less((DWORD *)s->zp, z, dz, n, m, write) : z16_less((WORD *)s->zp, z, dz, n, m, write);
    case GL_LEQUAL: return wide ? z32_lequal((DWORD *)s->zp, z, dz, n, m, write) : z16_lequal((WORD *)s->zp, z, dz, n, m, write);
    case GL_ALWAYS: return wide ? z32_always((DWORD *)s->zp, z, dz, n, m, write) : z16_always((WORD *)s->zp, z, dz, n, m, write);
    }
    return depth_other(&c->sw, c->p.zfunc, s->zp, z, dz, n, m, write);
}

/* the stencil test and what follows from it and the depth test */
static int stencil_run(struct gl *c, const struct span *s, int n, BYTE *m)
{
    DWORD *zp = (DWORD *)s->zp, z = s->z, ref = (DWORD)c->s.stencil.ref, mask = c->s.stencil.mask & 255, w = c->s.stencil.write & 255;
    int left = 0;
    for (int i = 0; i < n; i++, z += (DWORD)s->dz) {
        if (!m[i])
            continue;
        DWORD o = zp[i], v = o & 255, zv = Z24;
        GLenum op;
        int ok = 0;
        if (!gl_compare(c->s.stencil.func, ref & mask, v & mask)) {
            op = c->s.stencil.fail;
        } else if (c->p.depth && !gl_compare(c->p.zfunc, zv, o & ~255u)) {
            op = c->s.stencil.zfail;
        } else {
            op = c->s.stencil.zpass;
            ok = 1;
        }
        v = (v & ~w) | (stencil_apply(op, v, ref) & w);
        zp[i] = (ok && c->p.zwrite ? zv : o & ~255u) | v;
        m[i] = (BYTE)ok;
        left += ok;
    }
    return left;
}

/* ------------------------------------------------------------- colours */

#ifdef __MMX__
/* two pairs of 16.16 values, b g and r a */
#define COLOR_START(s)                                                                          \
    v64 bg = _mm_set_pi32((s)->g, (s)->b), ra = _mm_set_pi32((s)->a, (s)->r);                   \
    const v64 dbg = _mm_set_pi32((s)->dg, (s)->db), dra = _mm_set_pi32((s)->da, (s)->dr)
#define COLOR_WORDS() _mm_packs_pi32(_mm_srli_pi32(bg, 16), _mm_srli_pi32(ra, 16))
#define COLOR_STEP() (bg = _mm_add_pi32(bg, dbg), ra = _mm_add_pi32(ra, dra))

static void colors_run(const struct span *s, int n, DWORD *o)
{
    COLOR_START(s);
    for (DWORD *e = o + n; o != e; o++) {
        v64 v = COLOR_WORDS();
        *o = (DWORD)_mm_cvtsi64_si32(_mm_packs_pu16(v, v));
        COLOR_STEP();
    }
}
static inline v64 words(DWORD v) { return _mm_unpacklo_pi8(_mm_cvtsi32_si64((int)v), _mm_setzero_si64()); }
static inline DWORD bytes(v64 v) { return (DWORD)_mm_cvtsi64_si32(_mm_packs_pu16(v, v)); }
#else
static void colors_run(const struct span *s, int n, DWORD *o)
{
    int r = s->r, g = s->g, b = s->b, a = s->a;
    for (int i = 0; i < n; i++) {
        o[i] = (DWORD)(a >> 16) << 24 | (DWORD)(r >> 16) << 16 | (DWORD)(g & 0xFF0000) >> 8 | (DWORD)b >> 16;
        r += s->dr; g += s->dg; b += s->db; a += s->da;
    }
}
#endif

static int one_color(const struct span *s) { return !(s->dr | s->dg | s->db | s->da); }
static DWORD first_color(const struct span *s)
{
    return (DWORD)(s->a >> 16) << 24 | (DWORD)(s->r >> 16) << 16 | (DWORD)(s->g & 0xFF0000) >> 8 | (DWORD)s->b >> 16;
}

/* ------------------------------------------------------------- texture */

static void nearest_run(const struct swlevel *t, int u, int v, int du, int dv, int n, DWORD *o)
{
    const DWORD *tx = t->argb;
    DWORD wm = (DWORD)t->wmask, hm = (DWORD)t->hmask << t->lw;
    int up = 16 - t->lw;                        /* v's row in place */
    if (up < 0 || !dv) {
        const DWORD *row = tx + ((DWORD)(v >> 16) & (DWORD)t->hmask) * (DWORD)t->w;
        if (dv)
            for (int i = 0; i < n; i++, u += du, v += dv)
                o[i] = tx[(((DWORD)v >> 16 & (DWORD)t->hmask) << t->lw) + ((DWORD)u >> 16 & wm)];
        else
            for (int i = 0; i < n; i++, u += du)
                o[i] = row[(DWORD)u >> 16 & wm];
        return;
    }
    for (DWORD *e = o + n; o != e; o++) {
        *o = tx[((DWORD)v >> up & hm) + ((DWORD)u >> 16 & wm)];
        u += du;
        v += dv;
    }
}

#ifdef __MMX__
static v64 weight[256][2];
static void weights(void)
{
    for (int f = 0; f < 256; f++) {
        weight[f][0] = _mm_set1_pi16((short)f);
        weight[f][1] = _mm_set1_pi16((short)(256 - f));
    }
    _mm_empty();
}
static inline DWORD mix4(DWORD a, DWORD b, DWORD c, DWORD d, DWORD fx, DWORD fy)
{
    v64 wx = weight[fx][0], ix = weight[fx][1];
    v64 top = _mm_add_pi16(_mm_mullo_pi16(words(a), ix), _mm_mullo_pi16(words(b), wx));
    v64 bot = _mm_add_pi16(_mm_mullo_pi16(words(c), ix), _mm_mullo_pi16(words(d), wx));
    top = _mm_mullo_pi16(_mm_srli_pi16(top, 8), weight[fy][1]);
    bot = _mm_mullo_pi16(_mm_srli_pi16(bot, 8), weight[fy][0]);
    return bytes(_mm_srli_pi16(_mm_add_pi16(top, bot), 8));
}
#else
static void weights(void) {}
static inline DWORD mix4(DWORD a, DWORD b, DWORD c, DWORD d, DWORD fx, DWORD fy) { return lerp4(a, b, c, d, fx, fy); }
#endif

static void linear_run(const struct swlevel *t, int u, int v, int du, int dv, int n, DWORD *o)
{
    const DWORD *tx = t->argb;
    DWORD wm = (DWORD)t->wmask, hm = (DWORD)t->hmask;
    int lw = t->lw;
    u -= 0x8000;
    v -= 0x8000;
    for (DWORD *e = o + n; o != e; o++, u += du, v += dv) {
        DWORD x = (DWORD)u >> 16 & wm, x1 = (x + 1) & wm, y = (DWORD)v >> 16;
        const DWORD *r0 = tx + ((y & hm) << lw), *r1 = tx + (((y + 1) & hm) << lw);
        *o = mix4(r0[x], r0[x1], r1[x], r1[x1], (DWORD)u >> 8 & 255, (DWORD)v >> 8 & 255);
    }
}

/* GL_CLAMP: coordinates stay in 0..1, and with the linear filter the
 * outer half of the outer texels mixes with the border's colour */
enum { CLAMP_U = 1, CLAMP_V = 2 };
static void clamp_run(const struct swlevel *t, int mode, int lin, DWORD border, int u, int v, int du, int dv, int n, DWORD *o)
{
    int w = t->w, h = t->h;
    for (int i = 0; i < n; i++, u += du, v += dv) {
        int uu = u, vv = v;
        if (mode & CLAMP_U)
            uu = uu < 0 ? 0 : uu > w << 16 ? w << 16 : uu;
        if (mode & CLAMP_V)
            vv = vv < 0 ? 0 : vv > h << 16 ? h << 16 : vv;
        if (!lin) {
            int x = uu >> 16, y = vv >> 16;
            x = mode & CLAMP_U ? imin(x, w - 1) : x & t->wmask;
            y = mode & CLAMP_V ? imin(y, h - 1) : y & t->hmask;
            o[i] = t->argb[y * w + x];
            continue;
        }
        uu -= 0x8000;
        vv -= 0x8000;
        int x[2] = { uu >> 16, (uu >> 16) + 1 }, y[2] = { vv >> 16, (vv >> 16) + 1 };
        DWORD k[4];
        for (int j = 0; j < 4; j++) {
            int a = x[j & 1], b = y[j >> 1];
            if (!(mode & CLAMP_U))
                a &= t->wmask;
            if (!(mode & CLAMP_V))
                b &= t->hmask;
            k[j] = a < 0 || a >= w || b < 0 || b >= h ? border : t->argb[b * w + a];
        }
        o[i] = mix4(k[0], k[1], k[2], k[3], (DWORD)uu >> 8 & 255, (DWORD)vv >> 8 & 255);
    }
}

/* whether a coordinate leaves the texels' middles somewhere in the run */
static int leaves(int u, int du, int n, int size, int lin)
{
    int e = u + du * (n - 1), lo = lin ? 0x8000 : 0, hi = (size << 16) - (lin ? 0x8000 : 1);
    return u < lo || u > hi || e < lo || e > hi;
}

static void level_run(struct gl *c, const struct swlevel *t, int lin, int u, int v, int du, int dv, int n, DWORD *o)
{
    int m = c->p.clamp;
    if (m && !(m & CLAMP_U && leaves(u, du, n, t->w, lin)) && !(m & CLAMP_V && leaves(v, dv, n, t->h, lin)))
        m = 0;
    if (m)
        clamp_run(t, m, lin, c->p.border, u, v, du, dv, n, o);
    else
        (lin ? linear_run : nearest_run)(t, u, v, du, dv, n, o);
}

static void texture_run(struct gl *c, const struct span *s, int n, DWORD *o)
{
    level_run(c, s->lv[0], s->lin[0], s->u[0], s->v[0], s->du[0], s->dv[0], n, o);
    if (!s->lv2[0])
        return;
    DWORD b[RUN], f = (DWORD)s->mipf[0];
    if (f > 255)
        f = 255;
    level_run(c, s->lv2[0], s->lin[0], s->u[0] >> 1, s->v[0] >> 1, s->du[0] >> 1, s->dv[0] >> 1, n, b);
    for (int i = 0; i < n; i++)
        o[i] = mix4(o[i], b[i], 0, 0, f, 0);
}

/* --------------------------------------- products, C or MMX the same way */

#ifdef __MMX__
/* a * (b + 1) / 256, each channel */
static inline DWORD mul_argb(DWORD a, DWORD b)
{
    return bytes(_mm_srli_pi16(_mm_mullo_pi16(words(a), _mm_add_pi16(words(b), _mm_set1_pi16(1))), 8));
}
static inline DWORD add_argb(DWORD a, DWORD b)
{
    return (DWORD)_mm_cvtsi64_si32(_mm_adds_pu8(_mm_cvtsi32_si64((int)a), _mm_cvtsi32_si64((int)b)));
}
/* a where f (0..255) is 255, b where it is 0 */
static inline DWORD mix_argb(DWORD a, DWORD b, DWORD f)
{
    return bytes(_mm_srli_pi16(_mm_add_pi16(_mm_mullo_pi16(words(a), weight[f][0]), _mm_mullo_pi16(words(b), weight[f][1])), 8));
}
#define DONE() _mm_empty()
#else
static inline DWORD mul_argb(DWORD a, DWORD b)
{
    return ((a >> 24) * ((b >> 24) + 1) >> 8) << 24 | ((a >> 16 & 255) * ((b >> 16 & 255) + 1) >> 8) << 16 |
           ((a >> 8 & 255) * ((b >> 8 & 255) + 1) >> 8) << 8 | (a & 255) * ((b & 255) + 1) >> 8;
}
static inline DWORD add_argb(DWORD a, DWORD b)
{
    DWORD r = (a & 0xFF00FF) + (b & 0xFF00FF), g = (a >> 8 & 0xFF00FF) + (b >> 8 & 0xFF00FF);
    r |= 0x1000100 - (r >> 8 & 0x10001);
    g |= 0x1000100 - (g >> 8 & 0x10001);
    return (r & 0xFF00FF) | (g & 0xFF00FF) << 8;
}
static inline DWORD mix_argb(DWORD a, DWORD b, DWORD f)
{
    const DWORD m = 0xFF00FF;
    return (((a & m) * f + (b & m) * (256 - f)) >> 8 & m) | (((a >> 8 & m) * f + (b >> 8 & m) * (256 - f)) & ~m);
}
#define DONE() ((void)0)
#endif

/* 0..255 with 255 as a whole: mix_argb's weights end at 256 */
static inline DWORD full(DWORD a) { return a; }

static void modulate_run(DWORD *o, const DWORD *k, DWORD one, int n)
{
#ifdef __MMX__
    const v64 i1 = _mm_set1_pi16(1), z = _mm_setzero_si64();
    if (!k) {
        v64 f = _mm_add_pi16(words(one), i1);
        for (int i = 0; i < n; i++) {
            v64 v = _mm_srli_pi16(_mm_mullo_pi16(_mm_unpacklo_pi8(_mm_cvtsi32_si64((int)o[i]), z), f), 8);
            o[i] = (DWORD)_mm_cvtsi64_si32(_mm_packs_pu16(v, v));
        }
        return;
    }
    for (int i = 0; i < n; i++) {
        v64 v = _mm_mullo_pi16(_mm_unpacklo_pi8(_mm_cvtsi32_si64((int)o[i]), z),
                               _mm_add_pi16(_mm_unpacklo_pi8(_mm_cvtsi32_si64((int)k[i]), z), i1));
        v = _mm_srli_pi16(v, 8);
        o[i] = (DWORD)_mm_cvtsi64_si32(_mm_packs_pu16(v, v));
    }
#else
    for (int i = 0; i < n; i++)
        o[i] = mul_argb(o[i], k ? k[i] : one);
#endif
}

/* the texture's colours in o become the fragments' */
static void environment_run(const struct pipe *p, DWORD *o, const DWORD *k, DWORD one, int n)
{
    switch (p->env) {
    case ENV_MODULATE:
        if (k || one != 0xFFFFFFFF)
            modulate_run(o, k, one, n);
        break;
    case ENV_SELECT:
        if (p->envmask != 0xFFFFFFFF)
            for (int i = 0; i < n; i++)
                o[i] = (o[i] & p->envmask) | ((k ? k[i] : one) & ~p->envmask);
        break;
    case ENV_DECAL:
        for (int i = 0; i < n; i++) {
            DWORD f = k ? k[i] : one, a = o[i] >> 24;
            o[i] = (a == 255 ? o[i] & 0xFFFFFF : mix_argb(o[i], f, a) & 0xFFFFFF) | (f & 0xFF000000);
        }
        break;
    case ENV_BLEND:                             /* envmask: channels that mix; the others multiply */
        for (int i = 0; i < n; i++) {
            DWORD f = k ? k[i] : one, m = p->envmask;
            DWORD x = add_argb(mul_argb(f, ~o[i]), mul_argb(p->envcolor, o[i]));
            o[i] = (x & m) | (mul_argb(f, o[i]) & ~m);
        }
        break;
    }
}

static void fog_run(const struct pipe *p, const struct span *s, DWORD *o, int n)
{
    int f = s->f;
    for (int i = 0; i < n; i++, f += s->df) {
        DWORD w = (DWORD)f >> 16;
        if (w < 255)
            o[i] = (mix_argb(o[i], p->fog, w) & 0xFFFFFF) | (o[i] & 0xFF000000);
    }
}

static int alpha_run(const struct pipe *p, const DWORD *o, int n, BYTE *m)
{
    int left = 0;
    DWORD ref = (DWORD)p->aref;
    if (p->afunc == GL_GREATER || p->afunc == GL_GEQUAL) {
        ref += p->afunc == GL_GREATER;
        for (int i = 0; i < n; i++)
            left += m[i] = (BYTE)(m[i] & (o[i] >> 24 >= ref));
        return left;
    }
    for (int i = 0; i < n; i++)
        left += m[i] = (BYTE)(m[i] && gl_compare(p->afunc, o[i] >> 24, ref));
    return left;
}

/* ------------------------------------------------------------ blending */

/* a factor as a colour; the buffer has no alpha: it is 255 */
static DWORD factor(GLenum f, DWORD s, DWORD d)
{
    switch (f) {
    case GL_ZERO: case GL_ONE_MINUS_DST_ALPHA: return 0;
    case GL_SRC_COLOR: return s;
    case GL_ONE_MINUS_SRC_COLOR: return ~s;
    case GL_SRC_ALPHA: return (s >> 24) * 0x01010101;
    case GL_ONE_MINUS_SRC_ALPHA: return (~s >> 24) * 0x01010101;
    case GL_DST_COLOR: return d;
    case GL_ONE_MINUS_DST_COLOR: return ~d;
    case GL_SRC_ALPHA_SATURATE: return 0xFF000000;      /* min(As, 1 - Ad) */
    default: return 0xFFFFFFFF;
    }
}

static void blend_run(GLenum sf, GLenum df, DWORD *o, const DWORD *d, int n)
{
    if (sf == GL_SRC_ALPHA && df == GL_ONE_MINUS_SRC_ALPHA) {
        for (int i = 0; i < n; i++) {
            DWORD a = o[i] >> 24;
            if (a != 255)
                o[i] = a ? mix_argb(o[i], d[i], full(a)) : d[i];
        }
    } else if (sf == GL_ONE && df == GL_ONE) {
        for (int i = 0; i < n; i++)
            o[i] = add_argb(o[i], d[i]);
    } else if (sf == GL_SRC_ALPHA && df == GL_ONE) {
        for (int i = 0; i < n; i++)
            o[i] = add_argb(mul_argb(o[i], (o[i] >> 24) * 0x01010101), d[i]);
    } else if ((sf == GL_ZERO && df == GL_SRC_COLOR) || (sf == GL_DST_COLOR && df == GL_ZERO)) {
        modulate_run(o, d, 0, n);
    } else {
        for (int i = 0; i < n; i++) {
            DWORD s = o[i], a = factor(sf, s, d[i]), b = factor(df, s, d[i]);
            o[i] = add_argb(mul_argb(s, a), mul_argb(d[i], b));
        }
    }
}

/* --------------------------------------------------------------- store */

/* any mask, logic operation and set of bits */
static void store_slow(struct gl *c, BYTE *dst, const DWORD *o, int x, int n, const BYTE *m)
{
    const struct pipe *p = &c->p;
    DWORD keep = ~p->pixmask;
    for (int i = 0; i < n; i++) {
        if (!m[i])
            continue;
        DWORD v = pack_pixel(c, o[i], x + i, p->y);
        if (c->d->px == 4) {
            DWORD *q = (DWORD *)dst + i;
            if (p->logic)
                v = logic_op((GLenum)p->logic, v, *q);
            *q = ((v & ~keep) | (*q & keep)) & 0xFFFFFF;
        } else {
            WORD *q = (WORD *)dst + i;
            if (p->logic)
                v = logic_op((GLenum)p->logic, v, *q);
            *q = (WORD)((v & ~keep) | (*q & keep));
        }
    }
}

/* Colours to dithered 16-bit pixels, four at a time. They are o's (ARGB),
 * o's times a colour, or a colour alone; the colour goes up by dr and so
 * on from r (16.16). fail: words that are 0 where a pixel is written. */
struct shade { int r, g, b, dr, dg, db; };

#ifdef __MMX__
#define PUT4(q, i, n, v, fail)                                                                  \
    do {                                                                                        \
        v64 v_ = (v);                                                                           \
        if ((i) + 4 <= (n)) {                                                                   \
            v64 *d_ = (v64 *)((q) + (i));                                                       \
            if (fail) {                                                                         \
                v64 f_ = *(const v64 *)((fail) + (i));                                          \
                v_ = _mm_or_si64(_mm_andnot_si64(f_, v_), _mm_and_si64(f_, *d_));               \
            }                                                                                   \
            *d_ = v_;                                                                           \
        } else {                                                                                \
            WORD t_[4];                                                                         \
            *(v64 *)t_ = v_;                                                                    \
            for (int j_ = (i); j_ < (n); j_++)                                                  \
                if (!(fail) || !(fail)[j_])                                                     \
                    (q)[j_] = t_[j_ - (i)];                                                     \
        }                                                                                       \
    } while (0)

/* four values from v in steps of dv, as 8.8 */
static inline v64 lanes(int v, int dv)
{
    return _mm_set_pi16((short)((v + 3 * dv) >> 8), (short)((v + 2 * dv) >> 8), (short)((v + dv) >> 8), (short)(v >> 8));
}

static inline __attribute__((always_inline)) void pack_loop(struct gl *c, WORD *q, const DWORD *o, const struct shade *h, int x, int n,
                                                            const WORD *fail, int step)
{
    const struct pipe *p = &c->p;
    const v64 d5 = *(const v64 *)(p->rows[0][p->y & 3] + (x & 3)), d6 = *(const v64 *)(p->rows[1][p->y & 3] + (x & 3));
    const v64 m5 = _mm_set1_pi16(249), m6 = _mm_set1_pi16((short)p->mul[1]), byte = _mm_set1_pi32(255), high = _mm_set1_pi16((short)0xF800);
    const v64 sg = _mm_cvtsi32_si64(c->d->is565 ? 10 : 11), sr = _mm_cvtsi32_si64(c->d->is565 ? 0 : 1), one = _mm_set1_pi16(1);
    v64 cb = one, cg = one, cr = one, kb = one, kg = one, kr = one;
    if (h && step) {
        cb = lanes(h->b, h->db); cg = lanes(h->g, h->dg); cr = lanes(h->r, h->dr);
        kb = _mm_set1_pi16((short)(h->db * 4 >> 8)); kg = _mm_set1_pi16((short)(h->dg * 4 >> 8)); kr = _mm_set1_pi16((short)(h->dr * 4 >> 8));
    } else if (h) {
        kb = _mm_set1_pi16((short)((h->b >> 16) + 1)); kg = _mm_set1_pi16((short)((h->g >> 16) + 1)); kr = _mm_set1_pi16((short)((h->r >> 16) + 1));
    }
    for (int i = 0; i < n; i += 4) {
        v64 r, g, b;
        if (o) {
            v64 u = *(const v64 *)(o + i), w = *(const v64 *)(o + i + 2);
            b = _mm_packs_pi32(_mm_and_si64(u, byte), _mm_and_si64(w, byte));
            u = _mm_srli_pi32(u, 8); w = _mm_srli_pi32(w, 8);
            g = _mm_packs_pi32(_mm_and_si64(u, byte), _mm_and_si64(w, byte));
            u = _mm_srli_pi32(u, 8); w = _mm_srli_pi32(w, 8);
            r = _mm_packs_pi32(_mm_and_si64(u, byte), _mm_and_si64(w, byte));
            if (h && step) {
                b = _mm_srli_pi16(_mm_mullo_pi16(b, _mm_add_pi16(_mm_srli_pi16(cb, 8), one)), 8);
                g = _mm_srli_pi16(_mm_mullo_pi16(g, _mm_add_pi16(_mm_srli_pi16(cg, 8), one)), 8);
                r = _mm_srli_pi16(_mm_mullo_pi16(r, _mm_add_pi16(_mm_srli_pi16(cr, 8), one)), 8);
            } else if (h) {
                b = _mm_srli_pi16(_mm_mullo_pi16(b, kb), 8);
                g = _mm_srli_pi16(_mm_mullo_pi16(g, kg), 8);
                r = _mm_srli_pi16(_mm_mullo_pi16(r, kr), 8);
            }
        } else {
            b = _mm_srli_pi16(cb, 8); g = _mm_srli_pi16(cg, 8); r = _mm_srli_pi16(cr, 8);
        }
        if (h && step) {
            cb = _mm_add_pi16(cb, kb); cg = _mm_add_pi16(cg, kg); cr = _mm_add_pi16(cr, kr);
        }
        b = _mm_srli_pi16(_mm_add_pi16(_mm_mullo_pi16(b, m5), d5), 11);
        g = _mm_slli_pi16(_mm_srl_pi16(_mm_add_pi16(_mm_mullo_pi16(g, m6), d6), sg), 5);
        r = _mm_srl_pi16(_mm_and_si64(_mm_add_pi16(_mm_mullo_pi16(r, m5), d5), high), sr);
        PUT4(q, i, n, _mm_or_si64(b, _mm_or_si64(g, r)), fail);
    }
}
static __attribute__((noinline)) void pack_plain(struct gl *c, WORD *q, const DWORD *o, int x, int n, const WORD *fail) { pack_loop(c, q, o, NULL, x, n, fail, 0); }
static __attribute__((noinline)) void pack_times(struct gl *c, WORD *q, const DWORD *o, const struct shade *h, int x, int n, const WORD *fail) { pack_loop(c, q, o, h, x, n, fail, 0); }
static __attribute__((noinline)) void pack_steps(struct gl *c, WORD *q, const DWORD *o, const struct shade *h, int x, int n, const WORD *fail) { pack_loop(c, q, o, h, x, n, fail, 1); }
static __attribute__((noinline)) void pack_shade(struct gl *c, WORD *q, const struct shade *h, int x, int n, const WORD *fail) { pack_loop(c, q, NULL, h, x, n, fail, 1); }
#else
static DWORD shade_at(const struct shade *h, int i)
{
    return (DWORD)((h->r + i * h->dr) >> 16) << 16 | (DWORD)((h->g + i * h->dg) & 0xFF0000) >> 8 | (DWORD)(h->b + i * h->db) >> 16;
}
static void pack_steps(struct gl *c, WORD *q, const DWORD *o, const struct shade *h, int x, int n, const WORD *fail)
{
    for (int i = 0; i < n; i++)
        if (!fail || !fail[i])
            q[i] = (WORD)pack_pixel(c, !h ? o[i] : o ? mul_argb(o[i], shade_at(h, i)) : shade_at(h, i), x + i, c->p.y);
}
static void pack_plain(struct gl *c, WORD *q, const DWORD *o, int x, int n, const WORD *fail) { pack_steps(c, q, o, NULL, x, n, fail); }
static void pack_times(struct gl *c, WORD *q, const DWORD *o, const struct shade *h, int x, int n, const WORD *fail) { pack_steps(c, q, o, h, x, n, fail); }
static void pack_shade(struct gl *c, WORD *q, const struct shade *h, int x, int n, const WORD *fail) { pack_steps(c, q, NULL, h, x, n, fail); }
#endif

static void store16(struct gl *c, WORD *q, const DWORD *o, int x, int n, const BYTE *m)
{
    WORD fail[RUN];
    if (m)
        for (int i = 0; i < n; i++)
            fail[i] = (WORD)(m[i] - 1);
    pack_plain(c, q, o, x, n, m ? fail : NULL);
}

static void store32(DWORD *q, const DWORD *o, int n, const BYTE *m)
{
    for (int i = 0; i < n; i++)
        if (!m || m[i])
            q[i] = o[i] & 0xFFFFFF;
}

/* one colour: the four pixels k repeat */
static inline void fill16(WORD *q, const WORD *k, int x, int n, const BYTE *m)
{
    if (m) {
        for (int i = 0; i < n; i++)
            if (m[i])
                q[i] = k[(x + i) & 3];
        return;
    }
    if (n >= 12) {
        for (; (DWORD)q & 7; n--, x++)
            *q++ = k[x & 3];
        WORD t[4] = { k[x & 3], k[(x + 1) & 3], k[(x + 2) & 3], k[(x + 3) & 3] };
        const DWORD *d = (const DWORD *)t;
#ifdef __MMX__
        int k32 = n >> 5, k4 = n >> 2 & 7;
        n &= 3;
        __asm__ volatile("movq %3, %%mm0\n\ttestl %1, %1\n\tjz 2f\n"
                         "1:\tmovq %%mm0, (%0)\n\tmovq %%mm0, 8(%0)\n\tmovq %%mm0, 16(%0)\n\tmovq %%mm0, 24(%0)\n\t"
                         "movq %%mm0, 32(%0)\n\tmovq %%mm0, 40(%0)\n\tmovq %%mm0, 48(%0)\n\tmovq %%mm0, 56(%0)\n\t"
                         "addl $64, %0\n\tdecl %1\n\tjnz 1b\n"
                         "2:\ttestl %2, %2\n\tjz 4f\n"
                         "3:\tmovq %%mm0, (%0)\n\taddl $8, %0\n\tdecl %2\n\tjnz 3b\n"
                         "4:\temms"
                         : "+r"(q), "+r"(k32), "+r"(k4) : "m"(*(const v64 *)d) : "memory", "mm0");
#else
        for (; n >= 4; n -= 4, q += 4) {
            ((DWORD *)q)[0] = d[0];
            ((DWORD *)q)[1] = d[1];
        }
#endif
    }
    for (WORD *e = q + n; q != e; x++)
        *q++ = k[x & 3];
}

void fill_one(struct gl *c, WORD *q, DWORD argb, int x, int y, int n) { fill16(q, one_row(c, argb, y), x, n, NULL); }

static void store_one(struct gl *c, BYTE *dst, DWORD v, int x, int n, const BYTE *m)
{
    if (c->d->px == 4) {
        DWORD *q = (DWORD *)dst;
        v &= 0xFFFFFF;
        if (m) {
            for (int i = 0; i < n; i++)
                if (m[i])
                    q[i] = v;
        } else {
            __asm__ volatile("rep stosl" : "+D"(q), "+c"(n) : "a"(v) : "memory");
        }
        return;
    }
    fill16((WORD *)dst, one_row(c, v, c->p.y), x, n, m);
}

/* -------------------------------------------------------------- a span */

/* Most pixels need little: a depth test with GL_LESS or GL_LEQUAL or none, a
 * texture or none, one that takes the texture's colour or multiplies it,
 * and for a texture a blending that does not look at alpha. z has 32 bits,
 * of which the upper 16 or 24 count. */
struct line {
    BYTE *dst;
    BYTE *zp;                                   /* NULL: no depth test */
    int n, x, y;
    DWORD z;
    int dz;
    struct shade c;
};

/* the depth test: fail becomes 0 where a pixel passes. 0: none does */
static int depth_words(const struct pipe *p, const struct line *l, DWORD z, WORD *zp, int n, WORD *fail)
{
    DWORD dz = (DWORD)l->dz;
#ifdef __MMX__
    const v64 sign = _mm_set1_pi16((short)0x8000), step = _mm_set1_pi32((int)(dz * 4));
    v64 a = _mm_xor_si64(_mm_set_pi32((int)(z + dz), (int)z), _mm_set1_pi32((int)0x80000000)), any = _mm_setzero_si64();
    v64 b = _mm_add_pi32(a, _mm_set1_pi32((int)(dz * 2)));
    WORD t[4];
    for (int i = 0; i < n; i += 4) {
        v64 *q = (v64 *)(zp + i);
        if (i + 4 > n) {                        /* the last few */
            *(v64 *)t = _mm_setzero_si64();
            for (int j = i; j < n; j++)
                t[j - i] = zp[j];
            q = (v64 *)t;
        }
        v64 v = _mm_packs_pi32(_mm_srai_pi32(a, 16), _mm_srai_pi32(b, 16)), old = _mm_xor_si64(*q, sign);
        v64 f = p->zfunc == GL_LESS ? _mm_xor_si64(_mm_cmpgt_pi16(old, v), _mm_set1_pi32(-1)) : _mm_cmpgt_pi16(v, old);
        *(v64 *)(fail + i) = f;
        any = _mm_or_si64(any, _mm_andnot_si64(f, sign));
        if (p->zwrite) {
            *q = _mm_xor_si64(_mm_or_si64(_mm_andnot_si64(f, v), _mm_and_si64(f, old)), sign);
            if (i + 4 > n)
                for (int j = i; j < n; j++)
                    zp[j] = t[j - i];
        }
        a = _mm_add_pi32(a, step);
        b = _mm_add_pi32(b, step);
    }
    return _mm_cvtsi64_si32(_mm_or_si64(any, _mm_srli_si64(any, 32)));
#else
    DWORD less = p->zfunc == GL_LESS;
    int left = 0;
    for (int i = 0; i < n; i++, z += dz) {
        int ok = (z >> 16) + less <= zp[i];
        fail[i] = (WORD)(ok - 1);
        left |= ok;
        if (ok && p->zwrite)
            zp[i] = (WORD)(z >> 16);
    }
    return left;
#endif
}

/* the same with 24 bits of depth above 8 of stencil */
static int depth_wide(const struct pipe *p, const struct line *l, DWORD z, DWORD *zp, int n, WORD *fail)
{
    DWORD dz = (DWORD)l->dz, less = p->zfunc == GL_LESS;
    int left = 0, i = 0;
#ifdef __MMX__
    const v64 sign = _mm_set1_pi32((int)0x80000000), step = _mm_set1_pi32((int)(dz * 2)), top = _mm_set1_pi32(~255);
    v64 a = _mm_set_pi32((int)(z + dz), (int)z), any = _mm_setzero_si64();
    for (; i + 2 <= n; i += 2, a = _mm_add_pi32(a, step)) {
        v64 *q = (v64 *)(zp + i), all = *q, old = _mm_xor_si64(_mm_and_si64(all, top), sign), v = _mm_xor_si64(_mm_and_si64(a, top), sign);
        v64 ok = _mm_cmpgt_pi32(old, v);
        if (!less)
            ok = _mm_or_si64(ok, _mm_cmpeq_pi32(old, v));
        any = _mm_or_si64(any, ok);
        *(int *)(fail + i) = ~_mm_cvtsi64_si32(_mm_packs_pi32(ok, ok));
        if (p->zwrite) {
            ok = _mm_and_si64(ok, top);
            *q = _mm_or_si64(_mm_and_si64(ok, a), _mm_andnot_si64(ok, all));
        }
    }
    left = _mm_cvtsi64_si32(_mm_or_si64(any, _mm_srli_si64(any, 32)));
    z += dz * (DWORD)i;
#endif
    for (; i < n; i++, z += dz) {
        int ok = (z >> 8) + less <= zp[i] >> 8;
        fail[i] = (WORD)(ok - 1);
        left |= ok;
        if (ok && p->zwrite)
            zp[i] = (z & ~255u) | (zp[i] & 255);
    }
    return left;
}

static int depth_line(const struct gl *c, const struct line *l, int i, int n, WORD *fail)
{
    DWORD z = l->z + (DWORD)(i * l->dz);
    return c->sw.z.bytes == 2 ? depth_words(&c->p, l, z, (WORD *)l->zp + i, n, fail) : depth_wide(&c->p, l, z, (DWORD *)l->zp + i, n, fail);
}

/* tex: where its u, v and level are, or NULL */
static void line_run(struct gl *c, const struct line *l, const struct span *tex)
{
    const struct pipe *p = &c->p;
    DWORD o[RUN + 4];
    WORD f[RUN + 4], *fail = l->zp ? f : NULL;
    int steps = (l->c.dr | l->c.dg | l->c.db) != 0;
    int times = tex && p->env == ENV_MODULATE && (steps || l->c.r < 255 << 16 || l->c.g < 255 << 16 || l->c.b < 255 << 16);
    for (int i = 0, k; i < l->n; i += k) {
        k = imin(l->n - i, RUN);
        if (l->zp && !depth_line(c, l, i, k, f))
            continue;
        struct shade h = l->c;
        if (steps && i) {
            h.r += h.dr * i; h.g += h.dg * i; h.b += h.db * i;
        }
        if (tex) {
            if (i) {
                struct span t = *tex;
                t.u[0] += t.du[0] * i;
                t.v[0] += t.dv[0] * i;
                texture_run(c, &t, k, o);
            } else {
                texture_run(c, tex, k, o);
            }
        }
        if (c->d->px == 2 && !p->blend) {
            WORD *q = (WORD *)l->dst + i;
            if (!tex)
                pack_shade(c, q, &h, l->x + i, k, fail);
            else if (!times)
                pack_plain(c, q, o, l->x + i, k, fail);
            else if (steps)
                pack_steps(c, q, o, &h, l->x + i, k, fail);
            else
                pack_times(c, q, o, &h, l->x + i, k, fail);
            continue;
        }
        DWORD *q = (DWORD *)l->dst + i, col[RUN], one = 0xFF000000 | (DWORD)(h.r >> 16) << 16 | (DWORD)(h.g & 0xFF0000) >> 8 | (DWORD)h.b >> 16;
        if (steps && (times || !tex)) {
            struct span t = { .r = h.r, .g = h.g, .b = h.b, .dr = h.dr, .dg = h.dg, .db = h.db };
            colors_run(&t, k, tex ? col : o);
        }
        if (times)
            modulate_run(o, steps ? col : NULL, one, k);
        if (p->blend) {
            DWORD dst[RUN];
            unpack_row(c->d, l->dst + i * c->d->px, k, dst);
            blend_run(c->s.cbuf.sblend, c->s.cbuf.dblend, o, dst, k);
            if (c->d->px == 2) {
                pack_plain(c, (WORD *)l->dst + i, o, l->x + i, k, fail);
                continue;
            }
        }
        int j = 0;
#ifdef __MMX__
        const v64 low = _mm_set1_pi32(0xFFFFFF), v = _mm_set1_pi32((int)one);
        for (; j + 2 <= k; j += 2) {
            v64 n = _mm_and_si64(tex || steps ? *(const v64 *)(o + j) : v, low);
            if (fail) {
                v64 m = _mm_cvtsi32_si64(*(const int *)(fail + j));
                m = _mm_unpacklo_pi16(m, m);
                n = _mm_or_si64(_mm_andnot_si64(m, n), _mm_and_si64(m, *(const v64 *)(q + j)));
            }
            *(v64 *)(q + j) = n;
        }
#endif
        for (; j < k; j++)
            if (!fail || !fail[j])
                q[j] = (tex || steps ? o[j] : one) & 0xFFFFFF;
    }
    DONE();
}

/* one colour with a depth test */
static void line_flat(struct gl *c, const struct line *l)
{
    if (c->d->px == 4) {
        line_run(c, l, NULL);
        return;
    }
    const WORD *k = one_row(c, 0xFF000000 | (DWORD)(l->c.r >> 16) << 16 | (DWORD)(l->c.g & 0xFF0000) >> 8 | (DWORD)l->c.b >> 16, l->y) + (l->x & 3);
    WORD f[RUN + 4];
    const WORD *fail = f;
    for (int i = 0, n; i < l->n; i += n) {
        n = imin(l->n - i, RUN);
        WORD *q = (WORD *)l->dst + i;
        if (!depth_line(c, l, i, n, f))
            continue;
#ifdef __MMX__
        const v64 v = *(const v64 *)k;
        for (int j = 0; j < n; j += 4)
            PUT4(q, j, n, v, fail);
#else
        for (int j = 0; j < n; j++)
            if (!fail[j])
                q[j] = k[j & 3];
#endif
    }
    DONE();
}

/* The same for whole triangles, set up by tri.c. First the simplest: one
 * colour without depth. */
#define LINES(g, y, row, l, n)                                                                          \
    for (const int *e = &(g)->lx, *last = e + 10; e != last; e += 5)    /* lx ldx rx rdx n of each half */ \
        for (int lx = e[0] + 0xFFFF, rx = e[2] + 0xFFFF, end = y + e[4], l, n;                          \
             y < end && (l = imax(lx >> 16, (g)->cl), n = imin(rx >> 16, (g)->cr) - l, 1);              \
             y++, lx += e[1], rx += e[3], row += (g)->pitch)                                            \
            if (n > 0)

static __attribute__((noinline)) void whole_flat16(struct gl *c, const struct gtri *g)
{
    BYTE *row = g->row;
    int y = (int)((unsigned)(row - c->sw.t.bits) / (unsigned)g->pitch);
    const WORD *rows = one_row(c, 0xFF000000 | (g->br >> 24) << 16 | (g->bg >> 24) << 8 | g->bb >> 24, 0);
    LINES(g, y, row, l, r) {
        const WORD *k = rows + (y & 3) * 8;
        WORD *q = (WORD *)row + l;
        if (r >= 12) {
            fill16(q, k, l, r, NULL);
            continue;
        }
        k += l & 3;
        if (r & 1)
            q[r - 1] = k[(r - 1) & 3];
        for (r >>= 1; r; r--, q += 2) {
            *(DWORD *)q = *(const DWORD *)k;
            k = (const WORD *)((DWORD)k ^ 4);           /* the two after them */
        }
    }
}

static __attribute__((noinline)) void whole_flat32(const struct gtri *g)
{
    BYTE *row = g->row;
    int y = 0;
    const DWORD v = (g->br >> 24) << 16 | (g->bg >> 24) << 8 | g->bb >> 24;
#ifdef __MMX__
    const v64 two = _mm_set1_pi32((int)v);
#endif
    LINES(g, y, row, l, n) {
        DWORD *q = (DWORD *)row + l;
#ifdef __MMX__
        if ((DWORD)q & 4)
            *q++ = v, n--;
        for (; n >= 8; n -= 8, q += 8)
            ((v64 *)q)[0] = ((v64 *)q)[1] = ((v64 *)q)[2] = ((v64 *)q)[3] = two;
        for (; n >= 2; n -= 2, q += 2)
            *(v64 *)q = two;
        if (n)
            *q = v;
#else
        do
            *q++ = v;
        while (--n);
#endif
    }
    DONE();
}

static void whole(const struct gtri *g)
{
    struct gl *c = cur();
    int size = c->d->px, depth = c->p.depth, smooth = (g->xr | g->xg | g->xb | g->yr | g->yg | g->yb) != 0;
    if (!smooth && !depth) {
        if (size == 2)
            whole_flat16(c, g);
        else
            whole_flat32(g);
        return;
    }
    BYTE *row = g->row;
    LONG zoff = g->zoff;
    struct line l;
    DWORD z = g->bz, r = g->br, gr = g->bg, b = g->bb;
    l.y = (int)((unsigned)(row - c->sw.t.bits) / (unsigned)g->pitch);
    l.zp = NULL;
    l.dz = g->xz;
    l.c.dr = g->xr >> 8; l.c.dg = g->xg >> 8; l.c.db = g->xb >> 8;
    const int *e = &g->lx;                      /* lx ldx rx rdx n of each half */
    for (int half = 0; half < 2; half++, e += 5) {
        int lx = e[0], rx = e[2];
        for (int end = l.y + e[4]; l.y < end; l.y++) {
            int a = (lx + 0xFFFF) >> 16, t = (rx + 0xFFFF) >> 16;
            if (a < g->cl) a = g->cl;
            if (t > g->cr) t = g->cr;
            if (t > a) {
                l.n = t - a;
                l.x = a;
                l.dst = row + a * size;
                if (depth) {
                    l.zp = row + zoff + a * c->sw.z.bytes;
                    l.z = z + (DWORD)(a * g->xz);
                }
                l.c.r = (int)((r + (DWORD)(a * g->xr)) >> 8);
                l.c.g = (int)((gr + (DWORD)(a * g->xg)) >> 8);
                l.c.b = (int)((b + (DWORD)(a * g->xb)) >> 8);
                c->p.y = l.y;                   /* find_place goes on from here */
                c->p.row = row;
                if (smooth)
                    line_run(c, &l, NULL);
                else
                    line_flat(c, &l);
            }
            lx += e[1];
            rx += e[3];
            row += g->pitch;
            zoff += g->dzoff;
            z += (DWORD)g->yz; r += (DWORD)g->yr; gr += (DWORD)g->yg; b += (DWORD)g->yb;
        }
    }
}

static void advance(struct gl *c, struct span *s, int n)
{
    s->dst += n * c->sw.t.bpp;
    if (s->zp)
        s->zp += n * c->sw.z.bytes;
    s->z += (DWORD)(s->dz * n);
    s->r += s->dr * n; s->g += s->dg * n; s->b += s->db * n; s->a += s->da * n;
    s->f += s->df * n;
    s->u[0] += s->du[0] * n;
    s->v[0] += s->dv[0] * n;
}

/* returns how many are set */
static int stipple_mask(struct gl *c, int x, int n, BYTE *m)
{
    DWORD row = c->s.stipple[(c->d->h - 1 - c->p.y) & 31];
    int k = 0;
    for (int i = 0; i < n; i++)
        k += m[i] = (BYTE)(row >> (31 - ((x + i) & 31)) & 1);
    return k;
}

static void run(struct gl *c, const struct span *s, int x, int n, const DWORD *colors)
{
    struct pipe *p = &c->p;
    BYTE m[RUN];
    DWORD o[RUN], k[RUN], dst[RUN];
    int left = n, late = p->atest || p->stencil, masked = 0;
    if (p->stipple) {
        left = stipple_mask(c, x, n, m);
        if (!left)
            return;
        masked = 1;
    } else if (p->depth || late || !p->plain) {
        memset(m, 1, (size_t)n);
    }
    if (p->depth && !p->stencil) {
        left = depth_run(c, s, n, m, p->zwrite && !late);
        if (!left)
            return;
        masked = 1;
    }
    if (!p->color && !late)
        return;
    /* the colours: one, or an array */
    DWORD one = 0;
    int single = 0;
    if (!colors) {
        if (one_color(s)) {
            one = first_color(s);
            single = 1;
        } else {
            colors_run(s, n, p->env ? k : o);
        }
    } else {
        memcpy(p->env ? k : o, colors, (size_t)n * 4);
    }
    if (p->env) {
        texture_run(c, s, n, o);
        environment_run(p, o, single ? NULL : k, one, n);
        single = 0;
    } else if (single && (c->sw.fog || p->blend || late || !p->plain)) {
        for (int i = 0; i < n; i++)
            o[i] = one;
        single = 0;
    }
    if (c->sw.fog && (s->f < 255 << 16 || s->df))
        fog_run(p, s, o, n);
    if (p->atest) {
        left = alpha_run(p, o, n, m);
        masked = 1;
        if (!left)
            return;
    }
    if (p->stencil) {
        left = stencil_run(c, s, n, m);
        masked = 1;
    } else if (p->atest && p->depth && p->zwrite) {
        /* those that passed the first time pass again */
        DWORD z = s->z;
        for (int i = 0; i < n; i++, z += (DWORD)s->dz)
            if (m[i]) {
                if (c->sw.z.bytes == 2)
                    ((WORD *)s->zp)[i] = (WORD)(Z16);
                else
                    ((DWORD *)s->zp)[i] = Z24 | (((DWORD *)s->zp)[i] & 255);
            }
    }
    if (!left || !p->color)
        return;
    if (p->blend) {
        unpack_row(c->d, s->dst, n, dst);
        blend_run(c->s.cbuf.sblend, c->s.cbuf.dblend, o, dst, n);
    }
    const BYTE *mm = masked && left < n ? m : NULL;
    if (!p->plain)
        store_slow(c, s->dst, o, x, n, m);
    else if (single)
        store_one(c, s->dst, one, x, n, mm);
    else if (c->d->px == 4)
        store32((DWORD *)s->dst, o, n, mm);
    else
        store16(c, (WORD *)s->dst, o, x, n, mm);
}

/* colour index mode: an index is a number that nothing but a line of
 * text and the stencil changes, so there is one loop */
static void run_index(struct gl *c, struct span *s, int x, int n, const DWORD *colors)
{
    struct pipe *p = &c->p;
    BYTE m[RUN];
    int r = s->r, f = s->f;
    if (p->stipple)
        stipple_mask(c, x, n, m);
    else
        memset(m, 1, (size_t)n);
    if (p->stencil)
        stencil_run(c, s, n, m);
    else if (p->depth)
        depth_run(c, s, n, m, p->zwrite);
    for (int i = 0; i < n; i++, r += s->dr, f += s->df) {
        if (!m[i] || !p->color)
            continue;
        DWORD v = colors ? colors[i] : (DWORD)(r >> 16);
        if (c->sw.fog)
            v += (DWORD)((255 - (f >> 16)) * f2i(c->s.fog.index) / 255);
        BYTE *q = s->dst + i;
        if (p->logic)
            v = logic_op((GLenum)p->logic, v, *q);
        *q = (BYTE)((v & p->pixmask) | (*q & ~p->pixmask));
    }
}

void copy_argb(struct gl *c, int x, int y, int n, const DWORD *colors)
{
    struct pipe p = c->p, *q = &c->p;
    int fog = c->sw.fog, z = c->sw.z.bytes;
    q->env = q->depth = q->stencil = q->stipple = q->atest = q->blend = c->sw.fog = c->sw.z.bytes = 0;
    struct span s;
    memset(&s, 0, sizeof s);
    s.c = &c->sw;
    s.n = n;
    span_place(c, &s, x, y);
    span_run(c, &s, colors);
    *q = p;
    c->sw.fog = fog;
    c->sw.z.bytes = z;
}

void span_run(struct gl *c, struct span *s, const DWORD *colors)
{
    find_place(c, s);
    int x = c->p.x;
    if (s->n <= RUN && !c->d->ci) {
        run(c, s, x, s->n, colors);
        DONE();
        return;
    }
    struct span l = *s;
    if (c->d->ci) {
        for (int n = l.n, k; n > 0; n -= k, x += k) {
            k = imin(n, RUN);
            run_index(c, &l, x, k, colors);
            advance(c, &l, k);
            if (colors)
                colors += k;
        }
        return;
    }
    for (int n = l.n, k; n > 0; n -= k, x += k) {
        k = imin(n, RUN);
        run(c, &l, x, k, colors);
        advance(c, &l, k);
        if (colors)
            colors += k;
    }
    DONE();
}

/* for tri.c */
void span_generic(struct span *s) { span_run((struct gl *)s->c, s, NULL); }

static void span_simple(struct span *s)
{
    struct gl *c = (struct gl *)s->c;
    find_place(c, s);
    struct line l = {
        .dst = s->dst, .zp = c->p.depth ? s->zp : NULL, .n = s->n, .x = c->p.x, .y = c->p.y, .z = s->z << 2,
        .dz = (int)((DWORD)s->dz << 2), .c = { s->r, s->g, s->b, s->dr, s->dg, s->db },
    };
    if (c->p.env)
        line_run(c, &l, s);
    else if (s->dr | s->dg | s->db)
        line_run(c, &l, NULL);
    else if (l.zp || c->d->px == 4)
        line_flat(c, &l);
    else
        fill16((WORD *)s->dst, one_row(c, 0xFF000000 | first_color(s), l.y), l.x, l.n, NULL);
}

/* a blending without alpha */
static int plain_blend(const struct gl *c)
{
    GLenum s = c->s.cbuf.sblend, d = c->s.cbuf.dblend;
    return (s == GL_ZERO && (d == GL_SRC_COLOR || d == GL_ONE_MINUS_SRC_COLOR)) || (s == GL_DST_COLOR && d == GL_ZERO) || (s == GL_ONE && d == GL_ONE);
}

span_fn span_pick(struct swctx *w, int *fast)
{
    struct gl *c = (struct gl *)w;
    const struct pipe *p = &c->p;
    static int made;
    if (!made) {
        weights();
        made = 1;
    }
    *fast = 0;
    w->gtri = NULL;
    int texture = p->env == ENV_MODULATE || (p->env == ENV_SELECT && (p->envmask & 0xFFFFFF) == 0xFFFFFF);
    if (c->d->ci || (p->env && !texture) || (p->blend && !(p->env && plain_blend(c))) || p->atest || p->stencil || p->stipple || w->fog || !p->plain || !p->color ||
        (p->depth && p->zfunc != GL_LESS && p->zfunc != GL_LEQUAL))
        return span_generic;
    *fast = 1;
    w->gtri = p->env ? NULL : whole;
    return span_simple;
}
