/* D3DIM.DLL: transformation and lighting of four vertices at a time, for
 * processors with SSE (Pentium III on). The same work as geom.c's and
 * light.c's loops: the positions are theirs to the last bit, since the steps
 * and their order are, and colours differ by one step of 255 now and then.
 *
 * Only cpu_sse leads here. The functions called from outside align the
 * stack, which Windows 98 programs do not keep at 16 bytes. Nothing uses the
 * FPU between the first MMX instruction and _mm_empty.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifdef __i686__         /* only the Pentium II build has it */
#pragma GCC optimize("O2")
#pragma GCC target("mmx,sse,fpmath=sse")
#include "geom.h"
#include <xmmintrin.h>

#define ENTRY __attribute__((force_align_arg_pointer))
typedef __m128 four;
typedef DWORD __attribute__((may_alias)) word;

#define ALL(x) _mm_set1_ps(x)
#define ADD _mm_add_ps
#define SUB _mm_sub_ps
#define MUL4 _mm_mul_ps
#define AND _mm_and_ps
#define NOTHING _mm_setzero_ps()

static const DWORD __attribute__((aligned(16))) no_sign[4] = { 0x7FFFFFFF, 0x7FFFFFFF, 0x7FFFFFFF, 0x7FFFFFFF };
static inline four size_of(four a) { return AND(a, *(const four *)no_sign); }
static inline four choose(four mask, four a, four b) { return _mm_or_ps(AND(mask, a), _mm_andnot_ps(mask, b)); }

/* A program can have changed how its thread rounds, or let errors stop it */
static inline DWORD sse_plain(void)
{
    DWORD was = _mm_getcsr();
    if ((was ^ 0x1F80) & 0xFFC0)
        _mm_setcsr(0x1F80);
    return was;
}
static inline void sse_back(DWORD was)
{
    if ((was ^ 0x1F80) & 0xFFC0)
        _mm_setcsr(was);
}

/* x, y and z of four vertices. Each is read with its neighbour y: what
 * follows z may be the end of the program's memory. */
static inline __attribute__((always_inline)) void load3(const BYTE *a, const BYTE *b, const BYTE *c, const BYTE *e, four o[3])
{
    four xy0 = _mm_loadh_pi(_mm_loadl_pi(NOTHING, (const __m64 *)a), (const __m64 *)b);
    four xy1 = _mm_loadh_pi(_mm_loadl_pi(NOTHING, (const __m64 *)c), (const __m64 *)e);
    four yz0 = _mm_loadh_pi(_mm_loadl_pi(NOTHING, (const __m64 *)(a + 4)), (const __m64 *)(b + 4));
    four yz1 = _mm_loadh_pi(_mm_loadl_pi(NOTHING, (const __m64 *)(c + 4)), (const __m64 *)(e + 4));
    o[0] = _mm_shuffle_ps(xy0, xy1, _MM_SHUFFLE(2, 0, 2, 0));
    o[1] = _mm_shuffle_ps(xy0, xy1, _MM_SHUFFLE(3, 1, 3, 1));
    o[2] = _mm_shuffle_ps(yz0, yz1, _MM_SHUFFLE(3, 1, 3, 1));
}

/* the next four, of which only n may be left: the last one again */
#define FOUR(p, step, n)                                                                                                \
    const BYTE *p##1 = (n) > 1 ? p + (step) : p, *p##2 = (n) > 2 ? p##1 + (step) : p##1, *p##3 = (n) > 3 ? p##2 + (step) : p##2

/* ----------------------------------------------------------- positions */

/* all but the positions of one vertex, as geom.c's transform_loop */
static inline __attribute__((always_inline)) void carry_one(struct tlv *t, const BYTE *p, const struct vsrc *s, const int carry)
{
    word *o = (word *)t;
#define FROM(e) ((const word *)(p + ((e) - s->pos)))
    if (carry & CARRY_UV0) {
        const word *uv = FROM(s->tex[0]);
        o[6] = uv[0]; o[7] = uv[1];
    }
    if (carry & CARRY_UV1) {
        const word *uv = FROM(s->tex[1]);
        o[8] = uv[0]; o[9] = uv[1];
    } else if (carry)
        o[8] = o[9] = 0;
    if (carry & CARRY_DIFFUSE)
        o[4] = *FROM(s->diffuse);
    if (carry & CARRY_SPECULAR)
        o[5] = *FROM(s->specular);
    else if (carry & CARRY_DIFFUSE)
        o[5] = 0;
#undef FROM
}

static inline __attribute__((always_inline)) DWORD transform_fours(const struct device *d, const struct vsrc *s, DWORD first, DWORD n,
                            struct tlv *t, WORD *codes, const struct xform *x, const int carry)
{
    const BYTE *p = s->pos + first * s->pos_s;
    DWORD step = s->pos_s, and_ = 0xFFFF;
    four m[4][4], k[6];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            m[i][j] = ALL(x->m[i][j]);
    for (int i = 0; i < 6; i++)
        k[i] = ALL(x->k[i]);
    for (;; p += 4 * step, codes += 4, t += 4) {
        FOUR(p, step, n);
        struct tlv spare, *t1 = n > 1 ? t + 1 : &spare, *t2 = n > 2 ? t + 2 : &spare, *t3 = n > 3 ? t + 3 : &spare;
        _mm_prefetch((const char *)(p + 8 * step), _MM_HINT_NTA);
        _mm_prefetch((const char *)(p + 10 * step), _MM_HINT_NTA);
        four v[3], c[4];
        load3(p, p1, p2, p3, v);
        for (int j = 0; j < 4; j++)
            c[j] = ADD(ADD(ADD(MUL4(v[0], m[0][j]), MUL4(v[1], m[1][j])), MUL4(v[2], m[2][j])), m[3][j]);
        four X = c[0], Y = c[1], Z = c[2], W = c[3], iw = _mm_div_ps(ALL(1.0f), W);
        carry_one(t, p, s, carry);
        carry_one(t1, p1, s, carry);
        carry_one(t2, p2, s, carry);
        carry_one(t3, p3, s, carry);
        four in = AND(AND(AND(_mm_cmpgt_ps(W, NOTHING), _mm_cmple_ps(size_of(X), W)), _mm_cmple_ps(size_of(Y), W)),
                      AND(_mm_cmpge_ps(Z, NOTHING), _mm_cmple_ps(Z, W)));
        four sx = ADD(MUL4(MUL4(ADD(X, W), iw), k[0]), k[3]);
        four sy = ADD(MUL4(MUL4(ADD(Y, W), iw), k[1]), k[4]);
        four sz = ADD(MUL4(MUL4(Z, iw), k[2]), k[5]);
        DWORD inside = (DWORD)_mm_movemask_ps(in);
        if (inside != 15) {             /* the others stay in clip space */
            sx = choose(in, sx, X);
            sy = choose(in, sy, Y);
            sz = choose(in, sz, Z);
            iw = choose(in, iw, W);
        }
        four a = _mm_unpacklo_ps(sx, sy), b = _mm_unpacklo_ps(sz, iw);
        _mm_storel_pi((__m64 *)&t->x, a);
        _mm_storel_pi((__m64 *)&t->z, b);
        _mm_storeh_pi((__m64 *)&t1->x, a);
        _mm_storeh_pi((__m64 *)&t1->z, b);
        a = _mm_unpackhi_ps(sx, sy);
        b = _mm_unpackhi_ps(sz, iw);
        _mm_storel_pi((__m64 *)&t2->x, a);
        _mm_storel_pi((__m64 *)&t2->z, b);
        _mm_storeh_pi((__m64 *)&t3->x, a);
        _mm_storeh_pi((__m64 *)&t3->z, b);
        if (inside == 15) {
            and_ = 0;
            if (n > 3)
                ((word *)codes)[0] = ((word *)codes)[1] = 0;
            else
                for (DWORD i = 0; i < n; i++)
                    codes[i] = 0;
        } else {
            DWORD side[6] = { 0 };
            if (x->plain) {
                four w_ = SUB(NOTHING, W);
                side[0] = (DWORD)_mm_movemask_ps(_mm_cmplt_ps(X, w_));
                side[1] = (DWORD)_mm_movemask_ps(_mm_cmpgt_ps(X, W));
                side[2] = (DWORD)_mm_movemask_ps(_mm_cmpgt_ps(Y, W));
                side[3] = (DWORD)_mm_movemask_ps(_mm_cmplt_ps(Y, w_));
                side[4] = (DWORD)_mm_movemask_ps(_mm_cmplt_ps(Z, NOTHING));
                side[5] = (DWORD)_mm_movemask_ps(_mm_cmpgt_ps(Z, W));
            }
            for (DWORD i = 0; i < 4 && i < n; i++) {
                DWORD code = 0;
                if (!(inside >> i & 1)) {
                    for (int j = 0; j < 6; j++)
                        code |= (side[j] >> i & 1) << j;        /* C_LEFT and so on */
                    if (!code)          /* user clip planes, w = 0, no number at all */
                        code = place_edge(d, &t[i], x);
                }
                codes[i] = (WORD)code;
                and_ &= code;
            }
        }
        if (n <= 4)
            return and_;
        n -= 4;
    }
}

#define LOOP(c) case c: and_ = transform_fours(d, s, first, n, t, codes, x, c); break
ENTRY DWORD transform_sse(const struct device *d, const struct vsrc *s, DWORD first, DWORD n, struct tlv *t, WORD *codes,
                          const struct xform *x, int carry)
{
    DWORD and_, was = sse_plain();
    switch (carry) {
    LOOP(CARRY_UV0);
    LOOP(CARRY_UV0 | CARRY_UV1);
    LOOP(CARRY_UV0 | CARRY_DIFFUSE);
    LOOP(CARRY_UV0 | CARRY_DIFFUSE | CARRY_SPECULAR);
    LOOP(CARRY_UV0 | CARRY_UV1 | CARRY_DIFFUSE);
    LOOP(CARRY_UV0 | CARRY_UV1 | CARRY_DIFFUSE | CARRY_SPECULAR);
    default: and_ = transform_fours(d, s, first, n, t, codes, x, 0);
    }
    sse_back(was);
    return and_;
}
#undef LOOP

/* -------------------------------------------------------------- lights */

/* 1 / the root and 1 / a number, from the processor's guess of 12 bits and
 * a step of Newton's method */
static inline four by_root4(four a)
{
    four g = _mm_rsqrt_ps(a);
    return MUL4(MUL4(ALL(0.5f), g), SUB(ALL(3.0f), MUL4(MUL4(a, g), g)));
}
static inline four part4(four a)
{
    four g = _mm_rcp_ps(a);
    return MUL4(g, SUB(ALL(2.0f), MUL4(a, g)));
}
static inline four dot4(const four a[3], const four b[3])
{
    return ADD(ADD(MUL4(a[0], b[0]), MUL4(a[1], b[1])), MUL4(a[2], b[2]));
}
static inline void all3(four o[3], const float *v)
{
    o[0] = ALL(v[0]); o[1] = ALL(v[1]); o[2] = ALL(v[2]);
}
static inline void add_mul4(four o[3], const float *colour, four by)
{
    for (int j = 0; j < 3; j++)
        o[j] = ADD(o[j], MUL4(ALL(colour[j]), by));
}

/* Four vertices on their way through the lights, as light.c's struct lit */
struct lit4 { four p[3], n[3], e[3], nv, sum[3], spec[3], glow[3]; };

/* the material's power of numbers with these squares, where the mask says so, else 0 */
static four shine4(const struct gloss *g, four square, four mask)
{
    float __attribute__((aligned(16))) v[4], o[4];
    union { four v; int i[4]; } at;
    int lanes = _mm_movemask_ps(mask);
    four pos = SUB(MUL4(square, ALL(g->per)), ALL(g->low)), whole = ADD(pos, ALL(12582912.0f));
    at.v = whole;
    int far_ = g->steep;
    for (int i = 0; i < 4; i++) {
        at.i[i] -= 0x4B400000;
        if (!(lanes >> i & 1))
            at.i[i] = 0;
        else if ((DWORD)at.i[i] > GLOSS) {     /* a normal longer than one */
            at.i[i] = 0;
            far_ = 1;
        }
    }
    if (far_) {
        _mm_store_ps(v, square);
        for (int i = 0; i < 4; i++)
            o[i] = lanes >> i & 1 ? powf_(v[i], g->half) : 0;
        return _mm_load_ps(o);
    }
    four a = _mm_loadh_pi(_mm_loadl_pi(NOTHING, (const __m64 *)g->t[at.i[0]]), (const __m64 *)g->t[at.i[1]]);
    four b = _mm_loadh_pi(_mm_loadl_pi(NOTHING, (const __m64 *)g->t[at.i[2]]), (const __m64 *)g->t[at.i[3]]);
    four rest = SUB(pos, SUB(whole, ALL(12582912.0f)));
    return AND(mask, ADD(_mm_shuffle_ps(a, b, _MM_SHUFFLE(2, 0, 2, 0)), MUL4(_mm_shuffle_ps(a, b, _MM_SHUFFLE(3, 1, 3, 1)), rest)));
}

/* a highlight: nl the normal's angle to the light, el the viewer's */
static inline void highlight4(struct lit4 *w, const struct alight *a, const struct shading *q, four on, four nl, four el, four att)
{
    four half2 = ADD(ALL(2.0f), MUL4(ALL(2.0f), el)), nh = ADD(nl, w->nv);
    on = AND(on, AND(_mm_cmpgt_ps(half2, NOTHING), _mm_cmpgt_ps(nh, NOTHING)));
    nh = MUL4(nh, nh);
    on = AND(on, _mm_cmpgt_ps(nh, MUL4(half2, ALL(q->gloss->cut2))));
    if (_mm_movemask_ps(on))
        add_mul4(w->spec, a->shines, MUL4(shine4(q->gloss, MUL4(nh, part4(half2)), on), att));
}

static void lit_direction4(const struct alight *a, int n, struct lit4 *w, const struct shading *q)
{
    four to[3];
    all3(to, a->to);
    for (; n > 0; n -= 4, w++) {
        four nl = dot4(w->n, to), on = _mm_cmpgt_ps(nl, NOTHING);
        if (!_mm_movemask_ps(on))
            continue;
        add_mul4(w->sum, a->gives, AND(nl, on));
        if (!q->hi.on)
            continue;
        highlight4(w, a, q, on, nl, q->hi.local ? dot4(w->e, to) : ALL(a->lv), ALL(1.0f));
    }
}

/* light.c's spot_part */
static four spot_part4(const struct alight *a, four rho)
{
    four outer = ALL(a->cos_phi), in = _mm_cmpge_ps(rho, ALL(a->cos_theta));
    float wide = a->cos_theta - a->cos_phi;
    four part = MUL4(SUB(rho, outer), ALL(wide > 0 ? 1 / wide : 0));
    if (a->falloff != 1.0f) {
        float __attribute__((aligned(16))) v[4];
        _mm_store_ps(v, part);
        for (int i = 0; i < 4; i++)
            if (v[i] > 0 && v[i] < 1)
                v[i] = powf_(v[i], a->falloff);
        part = _mm_load_ps(v);
    }
    return AND(choose(in, ALL(1.0f), part), _mm_cmpgt_ps(rho, outer));
}

static void lit_place4(const struct alight *a, int n, struct lit4 *w, const struct shading *q)
{
    four at[3];
    all3(at, a->at);
    for (; n > 0; n -= 4, w++) {
        four l[3] = { SUB(at[0], w->p[0]), SUB(at[1], w->p[1]), SUB(at[2], w->p[2]) };
        four square = dot4(l, l), nl = dot4(l, w->n);
        four within = _mm_cmple_ps(square, ALL(a->near2)), on = AND(within, _mm_cmpgt_ps(nl, NOTHING));
        if (!_mm_movemask_ps(a->ambient_on ? within : on))
            continue;
        four by = AND(by_root4(square), _mm_cmpgt_ps(square, NOTHING)), att = ALL(1.0f);
        nl = MUL4(nl, by);
        if (!a->even) {
            four den = ADD(ADD(ALL(a->fade[0]), MUL4(ALL(a->fade[2]), square)), MUL4(ALL(a->fade[1]), MUL4(square, by)));
            att = choose(_mm_cmpgt_ps(den, NOTHING), part4(den), att);
        }
        if (a->type == D3DLIGHT_SPOT) {
            four to[3];
            all3(to, a->to);
            att = MUL4(att, spot_part4(a, MUL4(dot4(l, to), by)));
        }
        if (a->ambient_on)
            add_mul4(w->glow, a->glows, AND(within, att));
        add_mul4(w->sum, a->gives, AND(on, MUL4(nl, att)));
        if (!q->hi.on || !_mm_movemask_ps(on))
            continue;
        four eye[3];
        all3(eye, q->eye);
        highlight4(w, a, q, on, nl, MUL4(dot4(l, q->hi.local ? w->e : eye), by), att);
    }
}

static void lit_start4(const struct vsrc *s, DWORD first, int n, struct lit4 *w, const struct shading *q)
{
    static const float none[3];
    const BYTE *p = s->pos + first * s->pos_s, *b = s->normal ? s->normal + first * s->normal_s : (const BYTE *)none;
    DWORD pos_s = s->pos_s, normal_s = s->normal ? s->normal_s : 0;
    int where = q->points || (q->hi.on && q->hi.local);
    for (; n > 0; n -= 4, w++, p += 4 * pos_s, b += 4 * normal_s) {
        {
            FOUR(b, normal_s, n);
            load3(b, b1, b2, b3, w->n);
        }
        four by = ALL(q->shrink);
        if (q->norm) {
            four l2 = dot4(w->n, w->n);
            by = AND(by_root4(l2), _mm_cmpgt_ps(l2, NOTHING));
        }
        for (int j = 0; j < 3; j++) {
            w->n[j] = MUL4(w->n[j], by);
            w->sum[j] = w->spec[j] = w->glow[j] = NOTHING;
        }
        if (where) {
            FOUR(p, pos_s, n);
            load3(p, p1, p2, p3, w->p);
        }
        if (!q->hi.on)
            continue;
        if (q->hi.local) {
            for (int j = 0; j < 3; j++)
                w->e[j] = SUB(ALL(q->eye[j]), w->p[j]);
            four l2 = dot4(w->e, w->e);
            by = AND(by_root4(l2), _mm_cmpgt_ps(l2, NOTHING));
            for (int j = 0; j < 3; j++)
                w->e[j] = MUL4(w->e[j], by);
        } else
            all3(w->e, q->eye);
        w->nv = dot4(w->n, w->e);
    }
}

/* Two of four colours, 0 to 255 in each of red, green and blue, as they are in a vertex */
static inline __m64 pack2(four r, four g, four b)
{
    return _mm_or_si64(_mm_or_si64(_mm_slli_pi32(_mm_cvtps_pi32(r), 16), _mm_slli_pi32(_mm_cvtps_pi32(g), 8)), _mm_cvtps_pi32(b));
}
static inline __attribute__((always_inline)) void pack4(four c[3], __m64 o[2])
{
    for (int j = 0; j < 3; j++)
        c[j] = _mm_min_ps(_mm_max_ps(c[j], NOTHING), ALL(255.0f));
    o[0] = pack2(c[0], c[1], c[2]);
    o[1] = pack2(_mm_movehl_ps(c[0], c[0]), _mm_movehl_ps(c[1], c[1]), _mm_movehl_ps(c[2], c[2]));
}

/* a byte of each of four colours as a number */
static inline four byte4(__m64 lo, __m64 hi, int shift)
{
    __m64 low = _mm_set1_pi32(255);
    return _mm_movelh_ps(_mm_cvtpi32_ps(NOTHING, _mm_and_si64(_mm_srli_pi32(lo, shift), low)),
                         _mm_cvtpi32_ps(NOTHING, _mm_and_si64(_mm_srli_pi32(hi, shift), low)));
}

static void lit_colours4(const struct vsrc *s, DWORD k, int n, struct lit4 *w, struct tlv *t, const struct shading *q)
{
    const __m64 solid = _mm_set1_pi32((int)0xFF000000);
    int tint = q->tint && s->diffuse;
    DWORD diffuse_s = s->diffuse_s;
    const BYTE *p = tint ? s->diffuse + k * diffuse_s : NULL;
    four dark[3];
    all3(dark, q->dark);
    for (; n > 0; n -= 4, w++, t += 4) {
        __m64 c[2], h[2], alpha0, alpha1;
        four o[3];
        if (tint) {
            FOUR(p, diffuse_s, n);
            __m64 lo = _mm_unpacklo_pi32(_mm_cvtsi32_si64(*(const int *)p), _mm_cvtsi32_si64(*(const int *)p1));
            __m64 hi = _mm_unpacklo_pi32(_mm_cvtsi32_si64(*(const int *)p2), _mm_cvtsi32_si64(*(const int *)p3));
            p += 4 * diffuse_s;
            alpha0 = _mm_and_si64(lo, solid);
            alpha1 = _mm_and_si64(hi, solid);
            o[0] = MUL4(byte4(lo, hi, 16), w->sum[0]);
            o[1] = MUL4(byte4(lo, hi, 8), w->sum[1]);
            o[2] = MUL4(byte4(lo, hi, 0), w->sum[2]);
        } else {
            alpha0 = alpha1 = _mm_set1_pi32((int)q->alpha);
            o[0] = w->sum[0]; o[1] = w->sum[1]; o[2] = w->sum[2];
        }
        for (int j = 0; j < 3; j++) {
            o[j] = ADD(o[j], dark[j]);
            if (q->glow)
                o[j] = ADD(o[j], w->glow[j]);
        }
        pack4(o, c);
        c[0] = _mm_or_si64(c[0], alpha0);
        c[1] = _mm_or_si64(c[1], alpha1);
        h[0] = h[1] = solid;
        if (q->hi.on) {
            pack4(w->spec, h);
            h[0] = _mm_or_si64(h[0], solid);
            h[1] = _mm_or_si64(h[1], solid);
        }
        /* diffuse and specular of a vertex lie side by side */
        *(__m64 *)&t[0].diffuse = _mm_unpacklo_pi32(c[0], h[0]);
        if (n > 1)
            *(__m64 *)&t[1].diffuse = _mm_unpackhi_pi32(c[0], h[0]);
        if (n > 2)
            *(__m64 *)&t[2].diffuse = _mm_unpacklo_pi32(c[1], h[1]);
        if (n > 3)
            *(__m64 *)&t[3].diffuse = _mm_unpackhi_pi32(c[1], h[1]);
    }
    _mm_empty();
}

ENTRY void light_sse(const struct device *d, const struct vsrc *s, DWORD first, DWORD n, struct tlv *t, struct shading *q)
{
    struct lit4 w[AT_ONCE / 4];
    DWORD was = sse_plain();
    for (DWORD part; n; n -= part, first += part, t += part) {
        part = n < AT_ONCE ? n : AT_ONCE;
        lit_start4(s, first, (int)part, w, q);
        for (const struct alight *a = d->alights, *end = a + d->nactive; a < end; a++)
            (a->type == D3DLIGHT_DIRECTIONAL ? lit_direction4 : lit_place4)(a, (int)part, w, q);
        lit_colours4(s, first, (int)part, w, t, q);
    }
    sse_back(was);
}

/* a linear fog by the depth: k is light.c's, the fog of a position and
 * what is added */
ENTRY void fog_sse(const BYTE *p, DWORD step, DWORD n, struct tlv *t, const float *k)
{
    DWORD was = sse_plain();
    four by[3], more = ALL(k[3]);
    all3(by, k);
    for (;; p += 4 * step, t += 4) {
        FOUR(p, step, n);
        four v[3];
        load3(p, p1, p2, p3, v);
        four f = _mm_min_ps(_mm_max_ps(ADD(dot4(v, by), more), NOTHING), ALL(255.0f));
        __m64 a = _mm_cvtps_pi32(f), b = _mm_cvtps_pi32(_mm_movehl_ps(f, f));
        ((BYTE *)&t[0].specular)[3] = (BYTE)_mm_cvtsi64_si32(a);
        if (n > 1)
            ((BYTE *)&t[1].specular)[3] = (BYTE)_mm_cvtsi64_si32(_mm_unpackhi_pi32(a, a));
        if (n > 2)
            ((BYTE *)&t[2].specular)[3] = (BYTE)_mm_cvtsi64_si32(b);
        if (n > 3)
            ((BYTE *)&t[3].specular)[3] = (BYTE)_mm_cvtsi64_si32(_mm_unpackhi_pi32(b, b));
        if (n <= 4)
            break;
        n -= 4;
    }
    _mm_empty();
    sse_back(was);
}
#endif
