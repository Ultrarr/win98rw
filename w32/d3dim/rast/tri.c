/* Software rasterizer: triangles, lines and points.
 *
 * A triangle gets one plane equation (d/dx, d/dy) per attribute it needs:
 * depth, diffuse, specular and fog, and per texture u and v (times 1/w
 * with perspective, then 1/w as well). Scanlines are walked from top to
 * bottom with pixel centres at integer coordinates and the top-left rule
 * (a pixel on a left or top edge is drawn, on a right or bottom edge not),
 * so triangles that share an edge never draw a pixel twice.
 *
 * Affine triangles whose values cannot leave their range (the common
 * case: step_setup) are stepped in fixed point: the edges in 16.16 from
 * their first scanline, each attribute as its value at x = 0 of the
 * scanline plus x times its x step, all integer adds and multiplies. A
 * Gouraud triangle with 16-bit depth on a 16-bit target (only depth and
 * diffuse colour) skips the general set-up altogether (gtri_draw) and is
 * drawn by one assembly loop over all its scanlines (span.c).
 *
 * Otherwise each scanline's starting values come from the plane equations
 * in float, become fixed point (rast.h) and are kept inside their range at
 * both ends of the span, so the pixel loops never clamp. With perspective
 * the span is cut into pieces of 16 pixels: u and v are exact at the ends
 * of each piece and linear between them (one division per 16 pixels).
 *
 * Cube maps have spans of their own (cube_span): the coordinates are a
 * direction, whose longest component names the face. They are cut where
 * the face changes, too, and u and v are exact at both ends of a piece.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "rast.h"

/* AS0, AS1: the third coordinates of cube maps */
enum { AZ, AR, AG, AB, AA, ASR, ASG, ASB, AF, AU0, AV0, AU1, AV1, AQ, AS0, AS1, NATTR };

#define PERSP_STEP 16
#define COL_LO 2048.0f                          /* colours: 8.16, kept off the ends of 0..255 */
#define COL_HI (16777215.0f - 2048.0f)
#define Z_ONE 1073741824.0f                     /* z * 2^30 */
#define Z_LO 2048.0f
#define Z_HI (Z_ONE - 2048.0f)
#define UV_MAX 32000.0f                         /* texels */

struct setup {
    span_fn fn;
    unsigned mask;                              /* attributes in use (1 << A*) */
    int persp;                                  /* texture coordinates divided by w */
    int wbuf;                                   /* depth from w */
    int pieces;                                 /* spans in pieces of PERSP_STEP (persp or wbuf) */
    int lod_need[2];                            /* the texture's level or filter depends on the LOD */
    float lod[2];                               /* affine triangles: the LOD of the whole triangle */
    float a[3][NATTR];                          /* per vertex */
    float dx[NATTR], dy[NATTR];
    int fdx[NATTR];                             /* dx in fixed point (affine attributes) */
    int fdy[NATTR];                             /* dy in fixed point (stepped attributes, fill_tri) */
    float x0, y0;                               /* the vertex the planes start from */
    float v0[NATTR];
    float bs[NATTR], dxs[NATTR], dys[NATTR];    /* the same in fixed-point units (with the bias) */
    unsigned safe;                              /* attributes that cannot leave their range */
};

static inline float fixscale(int k)
{
    return k == AZ ? Z_ONE : 65536.0f;
}

static inline float rs_float(const struct swctx *c, int state)
{
    union { DWORD u; float f; } x = { c->rs[state] };
    return x.f;
}

/* table fog for one vertex (per vertex, then interpolated: our choice) */
static float table_fog(const struct swctx *c, const struct rv *v, int use_w)
{
    return 255.0f * fog_factor(c->rs[D3DRENDERSTATE_FOGTABLEMODE], rs_float(c, D3DRENDERSTATE_FOGTABLESTART),
                               rs_float(c, D3DRENDERSTATE_FOGTABLEEND), rs_float(c, D3DRENDERSTATE_FOGTABLEDENSITY),
                               use_w ? 1.0f / v->w : v->z);
}

/* texture coordinates (texels * 65536) in fixed point, kept in range */
static inline int uv_fix(float x) { return f2i(clampf(x, -UV_MAX * 65536.0f, UV_MAX * 65536.0f)); }

/* a span without specular, fog or textures */
static void span_plain(struct span *s, struct swctx *c)
{
    s->c = c;
    s->sr = s->sg = s->sb = s->dsr = s->dsg = s->dsb = 0;
    s->f = 255 << 16;
    s->df = 0;
    for (int st = 0; st < 2; st++) {
        s->u[st] = s->v[st] = s->du[st] = s->dv[st] = 0;
        s->lv[st] = s->lv2[st] = NULL;
        s->mipf[st] = s->lin[st] = 0;
    }
}

/* the attributes of one vertex as the planes use them; uv: its texture
 * coordinates after cylindrical wrapping */
static void load(const struct swctx *c, struct setup *S, int i, const struct rv *v, const struct rv *flat, int fogw,
                 const float uv[2][2])
{
    float *a = S->a[i];
    const struct rv *cv = flat ? flat : v;
    a[AZ] = v->z;
    a[AR] = cv->col[0]; a[AG] = cv->col[1]; a[AB] = cv->col[2]; a[AA] = cv->col[3];
    a[ASR] = cv->spc[0]; a[ASG] = cv->spc[1]; a[ASB] = cv->spc[2];
    a[AF] = c->tablefog ? table_fog(c, v, fogw) : v->spc[3];
    a[AQ] = S->pieces ? v->w : 1.0f;
    if (!uv)
        return;
    float q = S->persp ? v->w : 1.0f;
    for (int st = 0; st < 2; st++) {
        const struct swtex *t = c->tex[st];
        if (!t)
            continue;
        a[AU0 + st * 2] = uv[st][0] * (float)t->lev[0].w * q;
        a[AV0 + st * 2] = uv[st][1] * (float)t->lev[0].h * q;
    }
}

/* the same for cube maps: three coordinates as they are */
static __attribute__((noinline)) void load_cubes(const struct swctx *c, struct setup *S, const struct rv *v[3])
{
    for (int i = 0; i < 3; i++) {
        float *a = S->a[i], q = S->persp ? v[i]->w : 1.0f;
        for (int st = 0; st < 2; st++)
            if (c->cube[st]) {
                a[AU0 + st * 2] = v[i]->u[st] * q;
                a[AV0 + st * 2] = v[i]->v[st] * q;
                a[AS0 + st] = v[i]->s[st] * q;
            }
    }
}

/* D3DRENDERSTATE_WRAPn: the coordinate goes the short way round the
 * cylinder, so vertices 1 and 2 move by whole turns to within half a turn
 * of vertex 0 */
static void wrap_coords(const struct swctx *c, const struct rv *v[3], float uv[3][2][2])
{
    for (int i = 0; i < 3; i++)
        for (int st = 0; st < 2; st++) {
            uv[i][st][0] = v[i]->u[st];
            uv[i][st][1] = v[i]->v[st];
        }
    for (int st = 0; st < 2; st++) {
        DWORD w = c->tex[st] ? c->wrap[st] : 0;
        for (int k = 0; k < 2; k++) {
            if (!(w & (k ? D3DWRAP_V : D3DWRAP_U)))
                continue;
            float r = uv[0][st][k];
            for (int i = 1; i < 3; i++)
                uv[i][st][k] -= (float)ifloor(uv[i][st][k] - r + 0.5f);
        }
    }
}

/* what the three vertices need: attributes, loop, perspective */
static void prepare(struct swctx *c, struct setup *S, const struct rv *v[3], const struct rv *flat)
{
    unsigned m = 1u << AR | 1u << AG | 1u << AB | 1u << AA;
    if (c->z.bytes)
        m |= 1u << AZ;
    int use_spec = 0, use_fog = c->fog;
    for (int i = 0; c->spec && i < 3; i++) {
        const struct rv *cv = flat ? flat : v[i];
        if (cv->spc[0] > 0 || cv->spc[1] > 0 || cv->spc[2] > 0)
            use_spec = 1;
    }
    if (use_spec)
        m |= 1u << ASR | 1u << ASG | 1u << ASB;
    if (use_fog)
        m |= 1u << AF;
    for (int st = 0; st < 2; st++)
        if (c->tex[st])
            m |= 3u << (AU0 + st * 2);
    m |= (unsigned)c->cubes << AS0;
    /* perspective only when the vertices differ in w and all have one */
    S->persp = 0;
    S->wbuf = 0;
    int fogw = 0, have_w = v[0]->w > 1e-20f && v[1]->w > 1e-20f && v[2]->w > 1e-20f;
    if (have_w && (v[0]->w != v[1]->w || v[0]->w != v[2]->w)) {
        fogw = 1;
        if (c->persp && (m & (15u << AU0)))
            S->persp = 1;
    }
    if (c->wbuf && have_w) {
        S->wbuf = 1;
        m &= ~(1u << AZ);
    }
    S->pieces = S->persp || S->wbuf || c->cubes;
    if (S->pieces)
        m |= 1u << AQ;
    S->mask = m;
    float uv[3][2][2];
    int textured = (m & (15u << AU0)) != 0;
    if (textured)
        wrap_coords(c, v, uv);
    for (int i = 0; i < 3; i++)
        load(c, S, i, v[i], flat, fogw, textured ? uv[i] : NULL);
    if (c->cubes)
        load_cubes(c, S, v);
    for (int st = 0; st < 2; st++) {
        const struct swtex *t = c->tex[st];
        S->lod_need[st] = t && (t->nlev > 1 && c->mip[st] ? 1 : c->maglin[st] != c->minlin[st]);
        S->lod[st] = 0;
    }
    if (use_fog && !c->tablefog && S->a[0][AF] >= 255 && S->a[1][AF] >= 255 && S->a[2][AF] >= 255) {
        use_fog = 0;                            /* no fog on these vertices */
        S->mask &= ~(1u << AF);
    }
    /* a colour that is the same everywhere, or that nobody sees, needs no planes */
    for (int k = AR; k <= AA; k++) {
        float v0 = S->a[0][k];
        if (c->one_colour)
            S->a[1][k] = S->a[2][k] = v0;
        if (v0 == S->a[1][k] && v0 == S->a[2][k] && v0 >= 0 && v0 <= 255)
            S->mask &= ~(1u << k);
    }
    S->fn = c->fast && !use_spec && !use_fog ? c->span : c->mixes ? c->mixes(c, use_spec, use_fog) : span_generic;
    if (S->fn == c->span && c->span_white) {
        /* texture times white is the texture: the shorter loop */
        int white = 1;
        for (int i = 0; i < 3; i++)
            if (S->a[i][AR] < 255 || S->a[i][AG] < 255 || S->a[i][AB] < 255)
                white = 0;
        if (white)
            S->fn = c->span_white;
    }
}

static inline int clamp_attr(int k, float *lo, float *hi)
{
    if (k == AZ) { *lo = Z_LO; *hi = Z_HI; return 1; }
    if (k <= AF) { *lo = COL_LO; *hi = COL_HI; return 1; }
    return 0;
}

/* the fixed-point value of attribute k at the start of a span (and its
 * step), kept inside the attribute's range up to the span's end */
static inline void span_attr(const struct setup *S, int k, float fx, float fy, int n, int *val, int *step)
{
    float vs = S->bs[k] + fx * S->dxs[k] + fy * S->dys[k];
    float lo, hi;
    *step = S->fdx[k];
    if (S->safe & (1u << k)) {
        *val = f2i(vs);
        return;
    }
    if (clamp_attr(k, &lo, &hi)) {
        float ve = vs + (float)(n - 1) * S->dxs[k];
        int fix = 0;
        if (vs < lo) { vs = lo; fix = 1; } else if (vs > hi) { vs = hi; fix = 1; }
        if (ve < lo) { ve = lo; fix = 1; } else if (ve > hi) { ve = hi; fix = 1; }
        if (fix)
            *step = n > 1 ? f2i((ve - vs) / (float)(n - 1)) : 0;
    } else {
        *val = uv_fix(vs);
        return;
    }
    *val = f2i(vs);
}

/* the level a texture is sampled from at a level of detail (log2 of
 * level-0 texels per pixel), its filter and, for the linear mipmap
 * filter, the next level and its weight; returns the level */
static int pick_level(const struct swctx *c, int st, float lod, struct span *s)
{
    const struct swtex *t = c->tex[st];
    lod += c->lodbias[st];
    s->lin[st] = lod > 0 ? c->minlin[st] : c->maglin[st];
    s->lv2[st] = NULL;
    s->mipf[st] = 0;
    int k = 0;
    if (c->mip[st] && t->nlev > 1) {
        int last = t->nlev - 1, base = c->base[st] > last ? last : c->base[st];
        if (c->mip[st] == 1) {
            k = ifloor(lod + 0.5f);
            if (k < base) k = base;
            if (k > last) k = last;
        } else {
            k = ifloor(lod);
            if (k < base) {
                k = base;
            } else if (k >= last) {
                k = last;
            } else {
                int f = f2i((lod - (float)k) * 256.0f);
                if (f > 0) {
                    s->lv2[st] = &t->lev[k + 1];
                    s->mipf[st] = f > 256 ? 256 : f;
                }
            }
        }
    }
    s->lv[st] = &t->lev[k];
    return k;
}

/* the LOD from the derivatives of u and v (level-0 texels) */
static inline float lod_of(float dudx, float dvdx, float dudy, float dvdy)
{
    float x = dudx * dudx + dvdx * dvdx, y = dudy * dudy + dvdy * dvdy;
    float r = x > y ? x : y;
    return r > 1e-12f ? 0.5f * log2_approx(r) : -20.0f;
}

/* a W-buffer depth (z * 2^30) for 1/w = q */
static inline DWORD wdepth(const struct swctx *c, float q)
{
    float w = q > 1e-20f ? 1.0f / q : 1e20f;
    float z = (w - c->wnear) * c->wscale;
    return (DWORD)f2i(clampf(z * Z_ONE, Z_LO, Z_HI));
}

/* a step of a piece; most have PERSP_STEP pixels: no division */
static inline int per_pixel(int d, int len) { return len == PERSP_STEP ? d / PERSP_STEP : d / len; }

/* a span from its first pixel on, but for the textures */
static inline __attribute__((always_inline)) void span_start(struct swctx *c, const struct setup *S, int y, int xs, int n,
                                                             float fx, float fy, struct span *s)
{
    span_plain(s, c);
    s->n = n;
    s->dst = c->t.bits + y * c->t.pitch + xs * c->t.bpp;
    s->zp = c->z.bits ? c->z.bits + y * c->z.pitch + xs * c->z.bytes : NULL;
    unsigned m = S->mask;
    int z = 0;
    s->dz = 0;
    if (m & (1u << AZ))
        span_attr(S, AZ, fx, fy, n, &z, &s->dz);
    s->z = (DWORD)z;
    span_attr(S, AR, fx, fy, n, &s->r, &s->dr);
    span_attr(S, AG, fx, fy, n, &s->g, &s->dg);
    span_attr(S, AB, fx, fy, n, &s->b, &s->db);
    span_attr(S, AA, fx, fy, n, &s->a, &s->da);
    if (m & (1u << ASR)) {
        span_attr(S, ASR, fx, fy, n, &s->sr, &s->dsr);
        span_attr(S, ASG, fx, fy, n, &s->sg, &s->dsg);
        span_attr(S, ASB, fx, fy, n, &s->sb, &s->dsb);
    }
    if (m & (1u << AF))
        span_attr(S, AF, fx, fy, n, &s->f, &s->df);
}

/* the rest of the span goes on after its first len pixels */
static inline __attribute__((always_inline)) void span_on(const struct swctx *c, struct span *s, int len)
{
    s->dst += len * c->t.bpp;
    if (s->zp)
        s->zp += len * c->z.bytes;
    s->z += (DWORD)(s->dz * len);
    s->r += s->dr * len; s->g += s->dg * len; s->b += s->db * len; s->a += s->da * len;
    s->sr += s->dsr * len; s->sg += s->dsg * len; s->sb += s->dsb * len; s->f += s->df * len;
}

static void draw_span(struct swctx *c, const struct setup *S, int y, int xs, int n)
{
    struct span s;
    float fx = (float)xs - S->x0, fy = (float)y - S->y0;
    unsigned m = S->mask;
    span_start(c, S, y, xs, n, fx, fy, &s);
    int ntex = 0;
    for (int st = 0; st < 2; st++)
        if (m & (1u << (AU0 + st * 2)))
            ntex = st + 1;
    if (!S->pieces) {
        for (int st = 0; st < ntex; st++) {
            if (!c->tex[st])                    /* only stage 1 has one */
                continue;
            int k = pick_level(c, st, S->lod[st], &s);
            span_attr(S, AU0 + st * 2, fx, fy, n, &s.u[st], &s.du[st]);
            span_attr(S, AV0 + st * 2, fx, fy, n, &s.v[st], &s.dv[st]);
            s.u[st] >>= k; s.v[st] >>= k; s.du[st] >>= k; s.dv[st] >>= k;
        }
        S->fn(&s);
        return;
    }
    /* perspective or W buffer: exact u, v and depth every PERSP_STEP pixels */
    float uq[4], duq[4], q = S->v0[AQ] + fx * S->dx[AQ] + fy * S->dy[AQ];
    for (int k = 0; k < 4; k++) {
        uq[k] = S->v0[AU0 + k] + fx * S->dx[AU0 + k] + fy * S->dy[AU0 + k];
        duq[k] = S->dx[AU0 + k];
    }
    float dq = S->dx[AQ];
    float tq = S->persp ? q : 1.0f;             /* what u and v are divided by */
    float iq = tq > 1e-20f ? 65536.0f / tq : 0;
    int cur[4], nk = ntex * 2;
    for (int k = 0; k < nk; k++)
        cur[k] = uv_fix(uq[k] * iq);
    for (int k = nk; k < 4; k++)
        cur[k] = 0;
    DWORD zs = S->wbuf ? wdepth(c, q) : 0;
    /* the level changes along the span only with perspective and mipmaps
     * (or different filters for magnification and minification) */
    int lk[2] = { 0, 0 }, vary = 0;
    for (int st = 0; st < ntex; st++) {
        if (S->lod_need[st] && S->persp)
            vary = 1;
        else if (c->tex[st])
            lk[st] = pick_level(c, st, S->lod[st], &s);
    }
    while (n > 0) {
        int len = n > PERSP_STEP ? PERSP_STEP : n;
        float fl = (float)len;
        /* the level of detail at the start of the piece */
        if (vary)
            for (int st = 0; st < ntex; st++) {
                if (!S->lod_need[st])
                    continue;
                float iw = 1.0f / tq;
                float u = uq[st * 2] * iw, v = uq[st * 2 + 1] * iw;
                int ku = AU0 + st * 2, kv = ku + 1;
                float lod = lod_of((S->dx[ku] - u * S->dx[AQ]) * iw, (S->dx[kv] - v * S->dx[AQ]) * iw,
                                   (S->dy[ku] - u * S->dy[AQ]) * iw, (S->dy[kv] - v * S->dy[AQ]) * iw);
                lk[st] = pick_level(c, st, lod, &s);
            }
        q += dq * fl;
        int nxt[4] = { 0, 0, 0, 0 };
        if (ntex) {
            if (S->persp)
                tq = q;
            iq = tq > 1e-20f ? 65536.0f / tq : 0;
            for (int k = 0; k < nk; k++) {
                uq[k] += duq[k] * fl;
                nxt[k] = uv_fix(uq[k] * iq);
            }
        }
        s.n = len;
        for (int st = 0; st < ntex; st++) {
            int *cu = &cur[st * 2], *nx = &nxt[st * 2], k = lk[st];
            s.u[st] = cu[0] >> k;
            s.v[st] = cu[1] >> k;
            s.du[st] = per_pixel(nx[0] - cu[0], len) >> k;
            s.dv[st] = per_pixel(nx[1] - cu[1], len) >> k;
        }
        if (S->wbuf) {
            DWORD ze = wdepth(c, q);
            s.z = zs;
            s.dz = per_pixel((int)ze - (int)zs, len);
            zs = ze;
        }
        S->fn(&s);
        n -= len;
        if (n <= 0)
            break;
        span_on(c, &s, len);
        for (int k = 0; k < 4; k++)
            cur[k] = nxt[k];
    }
}

/* ----------------------------------------------------------- cube maps */

/* Where a face takes its u and v from: a component of the direction and
 * its sign (the DirectX 7 SDK, "Cube Map Faces") */
static const struct {
    signed char u, su, v, sv;
} cube_axes[FACES] = {
    { 2, -1, 1, -1 }, { 2, 1, 1, -1 }, { 0, 1, 2, 1 }, { 0, 1, 2, -1 }, { 0, 1, 1, -1 }, { 0, -1, 1, -1 },
};

/* the face a direction meets: that of its longest component */
static inline int cube_face(const float d[3])
{
    float x = fabsf_(d[0]), y = fabsf_(d[1]), z = fabsf_(d[2]);
    int k = x >= y && x >= z ? 0 : y >= z ? 1 : 2;
    return k * 2 + (d[k] < 0);
}

/* the point of a face that a direction meets, in texels of the largest level, 16.16 */
static inline void cube_uv(const float d[3], int face, float size, int uv[2])
{
    float a = fabsf_(d[face >> 1]), i = a > 1e-20f ? size * 32768.0f / a : 0, half = size * 32768.0f;
    float top = size * 65536.0f - 1;
    uv[0] = f2i(clampf(d[(int)cube_axes[face].u] * (float)cube_axes[face].su * i + half, 0, top));
    uv[1] = f2i(clampf(d[(int)cube_axes[face].v] * (float)cube_axes[face].sv * i + half, 0, top));
}

static inline void dir_at(float o[3], const float d[3], const float dx[3], int n)
{
    for (int k = 0; k < 3; k++)
        o[k] = d[k] + dx[k] * (float)n;
}

/* the level of detail where the direction d changes by dx and dy a pixel */
static float cube_lod(const float d[3], const float dx[3], const float dy[3], int face, float size)
{
    int ax = face >> 1, u = cube_axes[face].u, v = cube_axes[face].v;
    float a = d[ax], i = fabsf_(a) > 1e-20f ? 1.0f / a : 0, k = i * size * 0.5f, pu = d[u] * i, pv = d[v] * i;
    return lod_of((dx[u] - pu * dx[ax]) * k, (dx[v] - pv * dx[ax]) * k, (dy[u] - pu * dy[ax]) * k,
                  (dy[v] - pv * dy[ax]) * k);
}

/* Whether u and v go too far from a straight line on a piece from d to e:
 * the division by the longest component bends them, in the middle by
 * |a1 - a0| / (a0 + a1) / 2 of their change. A quarter of a texel is
 * the limit. */
static inline int cube_bends(const float d[3], const float e[3], int face, const int from[2], const int to[2])
{
    float a0 = fabsf_(d[face >> 1]), a1 = fabsf_(e[face >> 1]), da = fabsf_(a1 - a0), lim = (a0 + a1) * 32768.0f;
    return fabsf_((float)(to[0] - from[0])) * da > lim || fabsf_((float)(to[1] - from[1])) * da > lim;
}

/* A span with a cube map on one stage or both. The face regions are
 * convex, so when the ends of a piece meet the same face all of it does. */
static __attribute__((noinline)) void cube_span(struct swctx *c, const struct setup *S, int y, int xs, int n)
{
    static const BYTE attr[2][3] = { { AU0, AV0, AS0 }, { AU1, AV1, AS1 } };
    struct span s;
    float fx = (float)xs - S->x0, fy = (float)y - S->y0;
    span_start(c, S, y, xs, n, fx, fy, &s);
    float d[2][3], dx[2][3], dy[2][3];          /* the coordinates, by 1/w with perspective */
    for (int st = 0; st < 2; st++)
        for (int k = 0; k < 3; k++) {
            int a = attr[st][k];
            dx[st][k] = S->dx[a];
            dy[st][k] = S->dy[a];
            d[st][k] = S->v0[a] + fx * S->dx[a] + fy * S->dy[a];
        }
    float q = S->v0[AQ] + fx * S->dx[AQ] + fy * S->dy[AQ];
    while (n > 0) {
        int len = n > PERSP_STEP ? PERSP_STEP : n, face[2] = { 0, 0 }, cuv[2][2][2];
        float end[2][3];
        for (int st = 0; st < 2; st++) {
            if (!c->cube[st])
                continue;
            face[st] = cube_face(d[st]);
            int in = 0, out = len;              /* the last pixel on this face, the first beyond */
            dir_at(end[st], d[st], dx[st], len - 1);
            if (cube_face(end[st]) == face[st])
                continue;
            while (out - in > 1) {
                int mid = (in + out) / 2;
                dir_at(end[st], d[st], dx[st], mid);
                if (cube_face(end[st]) == face[st])
                    in = mid;
                else
                    out = mid;
            }
            len = out;
        }
        for (int st = 0; st < 2; st++)
            if (c->cube[st]) {
                float size = (float)c->cube[st][0].lev[0].w;
                dir_at(end[st], d[st], dx[st], len - 1);
                cube_uv(d[st], face[st], size, cuv[st][0]);
                cube_uv(end[st], face[st], size, cuv[st][1]);
                if (len > 4 && cube_bends(d[st], end[st], face[st], cuv[st][0], cuv[st][1])) {
                    len /= 2;
                    st = -1;                    /* both stages again, over the shorter piece */
                }
            }
        float last = (float)(len - 1), qe = q + S->dx[AQ] * last;
        for (int st = 0; st < 2; st++) {
            const struct swtex *t = c->cube[st] ? &c->cube[st][face[st]] : c->tex[st];
            if (!t)
                continue;
            int *from = cuv[st][0], *to = cuv[st][1], k;
            float lod = 0;
            if (c->cube[st]) {
                if (S->lod_need[st])
                    lod = cube_lod(d[st], dx[st], dy[st], face[st], (float)t->lev[0].w);
                c->tex[st] = &c->cube[st][face[st]];
            } else {
                float iw = S->persp ? q > 1e-20f ? 1.0f / q : 0 : 1.0f, iwe = S->persp ? qe > 1e-20f ? 1.0f / qe : 0 : 1.0f;
                float u = d[st][0] * iw, v = d[st][1] * iw, dq = S->persp ? S->dx[AQ] : 0, dqy = S->persp ? S->dy[AQ] : 0;
                from[0] = uv_fix(u * 65536.0f);
                from[1] = uv_fix(v * 65536.0f);
                to[0] = uv_fix((d[st][0] + dx[st][0] * last) * iwe * 65536.0f);
                to[1] = uv_fix((d[st][1] + dx[st][1] * last) * iwe * 65536.0f);
                if (S->lod_need[st])
                    lod = lod_of((dx[st][0] - u * dq) * iw, (dx[st][1] - v * dq) * iw, (dy[st][0] - u * dqy) * iw,
                                 (dy[st][1] - v * dqy) * iw);
            }
            k = pick_level(c, st, lod, &s);
            s.u[st] = from[0] >> k;
            s.v[st] = from[1] >> k;
            s.du[st] = len > 1 ? (to[0] - from[0]) / (len - 1) >> k : 0;
            s.dv[st] = len > 1 ? (to[1] - from[1]) / (len - 1) >> k : 0;
        }
        if (S->wbuf) {
            s.z = wdepth(c, q);
            s.dz = len > 1 ? ((int)wdepth(c, qe) - (int)s.z) / (len - 1) : 0;
        }
        s.n = len;
        S->fn(&s);
        n -= len;
        span_on(c, &s, len);
        q += S->dx[AQ] * (float)len;
        for (int st = 0; st < 2; st++)
            dir_at(d[st], d[st], dx[st], len);
    }
}

/* plane equations from the three vertices (screen positions in p) */
static int planes(struct setup *S, const struct rv *p[3], int cubes)
{
    float x10 = p[1]->x - p[0]->x, y10 = p[1]->y - p[0]->y;
    float x20 = p[2]->x - p[0]->x, y20 = p[2]->y - p[0]->y;
    float area = x10 * y20 - x20 * y10;
    if (area == 0)
        return 0;
    float inv = 1.0f / area;
    S->x0 = p[0]->x;
    S->y0 = p[0]->y;
    S->safe = 0;
    /* only the attributes in use; of the others, those read anyway are
     * zero: the depth's steps (step_rows) and the texture coordinates
     * and q of a perspective span (draw_span) */
    for (unsigned mm = ~S->mask & (1u << AZ | (S->pieces ? 31u << AU0 : 0) | (cubes ? 3u << AS0 : 0)); mm; mm &= mm - 1) {
        int k = __builtin_ctz(mm);
        S->dx[k] = S->dy[k] = 0;
        S->fdx[k] = S->fdy[k] = 0;
        S->v0[k] = S->a[0][k];
    }
    for (int k = AR; k <= AA; k++) {            /* one colour (prepare) */
        if (S->mask & (1u << k))
            continue;
        S->dx[k] = S->dy[k] = S->dxs[k] = S->dys[k] = 0;
        S->fdx[k] = S->fdy[k] = 0;
        S->v0[k] = S->a[0][k];
        S->bs[k] = S->a[0][k] * 65536.0f + 32768.0f;
        S->safe |= 1u << k;
    }
    for (unsigned mm = S->mask; mm; mm &= mm - 1) {
        int k = __builtin_ctz(mm);
        float a0 = S->a[0][k], a1 = S->a[1][k], a2 = S->a[2][k];
        float d1 = a1 - a0, d2 = a2 - a0;
        float dx = (d1 * y20 - d2 * y10) * inv, dy = (d2 * x10 - d1 * x20) * inv;
        S->dx[k] = dx;
        S->dy[k] = dy;
        S->v0[k] = a0;
        float sc = fixscale(k);
        S->bs[k] = a0 * sc + (k > AZ && k <= AF ? 32768.0f : 0.0f);
        float dxs = dx * sc, dys = dy * sc;
        S->dxs[k] = dxs;
        S->dys[k] = dys;
        S->fdx[k] = f2i(clampf(dxs, -2.0e9f, 2.0e9f));
        S->fdy[k] = f2i(clampf(dys, -2.0e9f, 2.0e9f));
        /* pixel centres are inside the triangle, so the values there lie
         * between the vertices' values: with a margin for rounding, and
         * gradients that are not huge (slivers), no clamping is needed */
        if (k > AF)
            continue;
        float lo = a0 < a1 ? a0 : a1, hi = a0 < a1 ? a1 : a0;
        if (a2 < lo) lo = a2;
        if (a2 > hi) hi = a2;
        float adx = fabsf_(dx), ady = fabsf_(dy);
        if (k == AZ) {
            if (lo >= 1e-5f && hi <= 1 - 1e-5f && adx < 0.01f && ady < 0.01f)
                S->safe |= 1u << k;
        } else {
            if (lo >= 0 && hi <= 255 && adx < 64 && ady < 64)
                S->safe |= 1u << k;
        }
    }
    /* without perspective the level of detail is the same everywhere */
    if (!S->persp)
        for (int st = 0; st < 2; st++)
            if (S->lod_need[st] && !cubes) {
                int ku = AU0 + st * 2, kv = ku + 1;
                S->lod[st] = lod_of(S->dx[ku], S->dx[kv], S->dy[ku], S->dy[kv]);
            }
    return 1;
}

/* the smallest integer >= f (inline: two per scanline) */
static inline int ceil_i(float f)
{
    int i = f2i(f);
    return (float)i < f ? i + 1 : i;
}

#define STEP_ATTR ((1u << AU0) - 1)             /* depth, colours, fog */
#define STEP_UV 2000.0f                         /* texels (times 65536 well inside an int) */

/* Affine triangles whose attributes cannot leave their range: the span
 * values are stepped in fixed point from one span's first pixel to the
 * next (integer adds and multiplies; modulo 2^32, exact for the values
 * inside the triangle), and everything that is the same for the whole
 * triangle is set once. Returns 0 when the triangle needs draw_span. */
static int step_setup(struct swctx *c, struct setup *S, struct span *s, int lk[2])
{
    unsigned m = S->mask;
    if (S->pieces || (m & STEP_ATTR & ~S->safe))
        return 0;
    for (int k = AU0; k <= AV1; k++) {
        if (!(m & (1u << k)))
            continue;
        if (fabsf_(S->dx[k]) > STEP_UV || fabsf_(S->dy[k]) > STEP_UV)
            return 0;
        for (int i = 0; i < 3; i++)
            if (fabsf_(S->a[i][k]) > STEP_UV)
                return 0;
    }
    span_plain(s, c);
    s->z = 0;
    s->dz = S->fdx[AZ];
    s->dr = S->fdx[AR]; s->dg = S->fdx[AG]; s->db = S->fdx[AB]; s->da = S->fdx[AA];
    /* planes left the steps of unused attributes unset */
    if (m & (1u << ASR)) {
        s->dsr = S->fdx[ASR]; s->dsg = S->fdx[ASG]; s->dsb = S->fdx[ASB];
    }
    if (m & (1u << AF))
        s->df = S->fdx[AF];
    lk[0] = lk[1] = 0;
    for (int st = 0; st < 2; st++)
        if (m & (1u << (AU0 + st * 2))) {
            int k = lk[st] = pick_level(c, st, S->lod[st], s);
            s->du[st] = S->fdx[AU0 + st * 2] >> k;
            s->dv[st] = S->fdx[AV0 + st * 2] >> k;
        }
    return 1;
}

/* one edge of a triangle: x = x0 + (y - y0) * slope */
struct edge {
    float x0, y0, slope;
};

static inline void edge_of(struct edge *e, const struct rv *top, const struct rv *bot)
{
    e->x0 = top->x;
    e->y0 = top->y;
    e->slope = bot->y > top->y ? (bot->x - top->x) / (bot->y - top->y) : 0;
}

/* the first pixel of a scanline at or right of an edge */
static inline int edge_x(const struct edge *e, float fy)
{
    return ceil_i(e->x0 + (fy - e->y0) * e->slope);
}

/* An edge stepped in 16.16 fixed point from scanline y (the edge's first
 * scanline: its top vertex's, or the clip rectangle's top). Its start
 * depends only on the edge and y, so two triangles that share an edge
 * step it alike: no pixel is drawn twice or left out. Out of line so the
 * float arithmetic is the same at every use. 0: too far out for 16.16. */
struct fedge {
    int x, dx;
};

static __attribute__((noinline)) int fedge_init(struct fedge *f, const struct edge *e, int y)
{
    if (fabsf_(e->x0) > 30000.0f || fabsf_(e->slope) > 30000.0f)
        return 0;
    f->x = f2i((e->x0 + ((float)y - e->y0) * e->slope) * 65536.0f);
    f->dx = f2i(e->slope * 65536.0f);
    return 1;
}

/* Stepping state of a triangle (step_setup): for each attribute in use
 * its value at x = 0 on the current scanline (modulo 2^32: only the
 * values at pixels inside the triangle are meaningful, and those are
 * exact up to rounding) and its steps; the edges and row pointers. */
struct rows {
    DWORD base[NATTR];                          /* value at x = 0 of the current scanline */
    int fdx[NATTR], fdy[NATTR];
    BYTE *row, *zrow;
    LONG pitch, zpitch;
    int bpp, zb;
    int cl, cr;
    unsigned ext;                               /* attributes past diffuse alpha in use */
    int lk[2];
    span_fn fn;
};

/* scanlines y to y2 (exclusive) between edges l and r; ext: attributes
 * past diffuse alpha (specular, fog, texture coordinates) */
static inline __attribute__((always_inline)) void step_rows(struct rows *R, struct span *s, struct fedge *l,
                                                            struct fedge *r, int n, int ext)
{
    int lx = l->x, rx = r->x;
#define AT(k) ((int)(R->base[k] + (DWORD)(a * R->fdx[k])))
#define NEXT(k) (R->base[k] += (DWORD)R->fdy[k])
    for (; n > 0; n--) {
        int a = (lx + 0xFFFF) >> 16, e = (rx + 0xFFFF) >> 16;   /* ceil */
        if (a < R->cl) a = R->cl;
        if (e > R->cr) e = R->cr;
        if (e > a) {
            s->n = e - a;
            s->dst = R->row + a * R->bpp;
            s->zp = R->zrow + a * R->zb;
            s->z = (DWORD)AT(AZ);
            s->r = AT(AR);
            s->g = AT(AG);
            s->b = AT(AB);
            s->a = AT(AA);
            if (ext) {
                unsigned am = R->ext;
                if (am & (1u << ASR)) {
                    s->sr = AT(ASR);
                    s->sg = AT(ASG);
                    s->sb = AT(ASB);
                }
                if (am & (1u << AF))
                    s->f = AT(AF);
                if (am & (1u << AU0)) {
                    s->u[0] = AT(AU0) >> R->lk[0];
                    s->v[0] = AT(AV0) >> R->lk[0];
                }
                if (am & (1u << AU1)) {
                    s->u[1] = AT(AU1) >> R->lk[1];
                    s->v[1] = AT(AV1) >> R->lk[1];
                }
            }
            R->fn(s);
        }
        lx += l->dx;
        rx += r->dx;
        R->row += R->pitch;
        R->zrow += R->zpitch;
        NEXT(AZ); NEXT(AR); NEXT(AG); NEXT(AB); NEXT(AA);
        if (ext)
            for (unsigned mm = R->ext; mm; mm &= mm - 1)
                NEXT(__builtin_ctz(mm));
    }
#undef AT
#undef NEXT
    l->x = lx;
    r->x = rx;
}

static void rows_basic(struct rows *R, struct span *s, struct fedge *l, struct fedge *r, int n)
{
    step_rows(R, s, l, r, n, 0);
}

static void rows_ext(struct rows *R, struct span *s, struct fedge *l, struct fedge *r, int n)
{
    step_rows(R, s, l, r, n, 1);
}

/* the stepping state from scanline y0, with the long edge f there */
static void rows_init(struct swctx *c, const struct setup *S, struct rows *R, const struct fedge *f, int y0,
                      const int lk[2])
{
    /* a point on the long edge: inside the triangle up to rounding, so
     * the values there fit an int; the bases follow exactly from them */
    int ax = (f->x + 0xFFFF) >> 16;
    float fx = (float)ax - S->x0, fy = (float)y0 - S->y0;
    unsigned am = S->mask;
    for (int k = AZ; k <= AA; k++) {
        R->fdx[k] = S->fdx[k];
        R->fdy[k] = S->fdy[k];
        R->base[k] = k == AZ ? 0 : (DWORD)f2i(S->bs[k]);
    }
    for (unsigned mm = am; mm; mm &= mm - 1) {
        int k = __builtin_ctz(mm);
        R->fdx[k] = S->fdx[k];
        R->fdy[k] = S->fdy[k];
        R->base[k] = (DWORD)f2i(S->bs[k] + fx * S->dxs[k] + fy * S->dys[k]) - (DWORD)(ax * S->fdx[k]);
    }
    R->ext = am & ~31u;                         /* AZ..AA are bits 0 to 4 */
    R->pitch = c->t.pitch;
    R->bpp = c->t.bpp;
    R->row = c->t.bits + y0 * R->pitch;
    /* all 0 without a depth buffer */
    R->zpitch = c->z.pitch;
    R->zb = c->z.bytes;
    R->zrow = c->z.bits + y0 * R->zpitch;
    R->cl = c->clip.left;
    R->cr = c->clip.right;
    R->lk[0] = lk[0];
    R->lk[1] = lk[1];
    R->fn = S->fn;
}

/* a triangle's scanlines and edges: sorted by y, the long edge (top to
 * bottom) and the two short ones, which side the long one is on; 0 when
 * no scanline is drawn */
struct tedges {
    int y0, y1, y2, long_left;
    struct edge el, et, eb;
};

static int tri_edges(const struct swctx *c, const struct rv *v[3], struct tedges *E)
{
    const struct rv *t = v[0], *m = v[1], *b = v[2], *x;
    if (m->y < t->y) { x = t; t = m; m = x; }
    if (b->y < t->y) { x = t; t = b; b = x; }
    if (b->y < m->y) { x = m; m = b; b = x; }
    int y0 = ceil_i(t->y), y2 = ceil_i(b->y), y1 = ceil_i(m->y);
    if (y0 < c->clip.top) y0 = c->clip.top;
    if (y2 > c->clip.bottom) y2 = c->clip.bottom;
    if (y0 >= y2)
        return 0;
    float dyl = b->y - t->y;
    if (dyl <= 0)
        return 0;
    edge_of(&E->el, t, b);
    edge_of(&E->et, t, m);
    edge_of(&E->eb, m, b);
    float cross = (m->x - t->x) * dyl - (b->x - t->x) * (m->y - t->y);
    E->long_left = cross > 0;
    if (y1 < y0) y1 = y0;
    if (y1 > y2) y1 = y2;
    E->y0 = y0;
    E->y1 = y1;
    E->y2 = y2;
    return 1;
}

/* the struct gtri of a triangle: edges from y0, values at x = 0 of
 * scanline y0 from the fixed-point steps (k: z, r, g, b) */
static void gtri_fill(struct gtri *g, const struct swctx *c, const struct tedges *E, const struct fedge *fl,
                      const struct fedge *ft, const struct fedge *fb, const DWORD base[4], const int fdx[4],
                      const int fdy[4])
{
    int y0 = E->y0, y1 = E->y1, ll = E->long_left;
    const struct fedge *l1 = ll ? fl : ft, *r1 = ll ? ft : fl;
    g->lx = l1->x; g->ldx = l1->dx; g->rx = r1->x; g->rdx = r1->dx; g->n = y1 - y0;
    /* the long edge goes on from where the first half leaves it */
    struct fedge fl2 = { fl->x + (y1 - y0) * fl->dx, fl->dx };
    const struct fedge *l2 = ll ? &fl2 : fb, *r2 = ll ? fb : &fl2;
    g->lx2 = l2->x; g->ldx2 = l2->dx; g->rx2 = r2->x; g->rdx2 = r2->dx; g->n2 = E->y2 - y1;
    g->pitch = c->t.pitch;
    g->row = c->t.bits + y0 * g->pitch;
    g->zoff = (c->z.bits + y0 * c->z.pitch) - g->row;
    g->dzoff = c->z.pitch - g->pitch;
    g->cl = c->clip.left;
    g->cr = c->clip.right;
    g->bz = base[0] << 2; g->br = base[1] << 8; g->bg = base[2] << 8; g->bb = base[3] << 8;
    g->xz = (int)((DWORD)fdx[0] << 2); g->xr = (int)((DWORD)fdx[1] << 8);
    g->xg = (int)((DWORD)fdx[2] << 8); g->xb = (int)((DWORD)fdx[3] << 8);
    g->yz = (int)((DWORD)fdy[0] << 2); g->yr = (int)((DWORD)fdy[1] << 8);
    g->yg = (int)((DWORD)fdy[2] << 8); g->yb = (int)((DWORD)fdy[3] << 8);
}

static inline DWORD fbits(float f)
{
    union { float f; DWORD u; } x = { f };
    return x.u;
}
#define FB_255 0x437F0000u                      /* 255.0f */
#define FB_64 0x42800000u                       /* 64.0f */

/* A Gouraud triangle with depth and diffuse colour only, on a context
 * with a whole-triangle loop (c->gtri): the same planes, safety checks,
 * edges and values as prepare, planes, step_setup and rows_init would
 * give, without their generality. 0: the general path must draw it. */
static int gtri_draw(struct swctx *c, const struct rv *v[3], const struct rv *fl)
{
    const struct rv *c0 = fl ? fl : v[0], *c1 = fl ? fl : v[1], *c2 = fl ? fl : v[2];
    if (c->wbuf || c->tablefog)
        return 0;
    if (c->spec && (c0->spc[0] > 0 || c0->spc[1] > 0 || c0->spc[2] > 0 || c1->spc[0] > 0 || c1->spc[1] > 0 ||
                    c1->spc[2] > 0 || c2->spc[0] > 0 || c2->spc[1] > 0 || c2->spc[2] > 0))
        return 0;
    if (c->fog && !(v[0]->spc[3] >= 255 && v[1]->spc[3] >= 255 && v[2]->spc[3] >= 255))
        return 0;
    float x10 = v[1]->x - v[0]->x, y10 = v[1]->y - v[0]->y;
    float x20 = v[2]->x - v[0]->x, y20 = v[2]->y - v[0]->y;
    float area = x10 * y20 - x20 * y10;
    if (area == 0)
        return 1;
    float inv = 1.0f / area;
    float a0[4] = { v[0]->z, c0->col[0], c0->col[1], c0->col[2] };
    float a1[4] = { v[1]->z, c1->col[0], c1->col[1], c1->col[2] };
    float a2[4] = { v[2]->z, c2->col[0], c2->col[1], c2->col[2] };
    /* in range: depth within (0, 1) by a margin, colours 0..255 (the bit
     * patterns of non-negative floats order like their values) */
    static const float zlo = 1e-5f, zhi = 1 - 1e-5f, zgrad = 0.01f;
    DWORD zl = fbits(zlo), zh = fbits(zhi), zg = fbits(zgrad);
    DWORD b0 = fbits(a0[0]), b1 = fbits(a1[0]), b2 = fbits(a2[0]);
    if (b0 < zl || b0 > zh || b1 < zl || b1 > zh || b2 < zl || b2 > zh)
        return 0;
    for (int k = 1; k < 4; k++)
        if (fbits(a0[k]) > FB_255 || fbits(a1[k]) > FB_255 || fbits(a2[k]) > FB_255)
            return 0;
    float dx[4], dy[4];
    int same = 0;                               /* values that no vertex changes: a bit each */
    for (int k = 0; k < 4; k++) {
        if (fbits(a0[k]) == fbits(a1[k]) && fbits(a0[k]) == fbits(a2[k])) {
            same |= 1 << k;
            continue;
        }
        float d1 = a1[k] - a0[k], d2 = a2[k] - a0[k];
        dx[k] = (d1 * y20 - d2 * y10) * inv;
        dy[k] = (d2 * x10 - d1 * x20) * inv;
        DWORD lim = k ? FB_64 : zg;
        if ((fbits(dx[k]) & 0x7FFFFFFF) >= lim || (fbits(dy[k]) & 0x7FFFFFFF) >= lim)
            return 0;
    }
    struct tedges E;
    if (!tri_edges(c, v, &E))
        return 1;
    struct fedge fe_l, fe_t, fe_b;
    if (!fedge_init(&fe_l, &E.el, E.y0) || !fedge_init(&fe_t, &E.et, E.y0) || !fedge_init(&fe_b, &E.eb, E.y1))
        return 0;
    /* the values on the long edge at y0 (inside the triangle up to rounding) */
    int ax = (fe_l.x + 0xFFFF) >> 16;
    float fx = (float)ax - v[0]->x, fy = (float)E.y0 - v[0]->y;
    DWORD base[4];
    int fdx[4], fdy[4];
    for (int k = 0; k < 4; k++) {
        float sc = k ? 65536.0f : Z_ONE;
        float bs = a0[k] * sc + (k ? 32768.0f : 0.0f);
        if (same >> k & 1) {
            fdx[k] = fdy[k] = 0;
            base[k] = (DWORD)f2i(bs);
            continue;
        }
        float dxs = dx[k] * sc, dys = dy[k] * sc;
        fdx[k] = f2i(dxs);
        fdy[k] = f2i(dys);
        base[k] = (DWORD)f2i(bs + fx * dxs + fy * dys) - (DWORD)(ax * fdx[k]);
    }
    struct gtri g;
    gtri_fill(&g, c, &E, &fe_l, &fe_t, &fe_b, base, fdx, fdy);
    c->gtri(&g);
    return 1;
}

static void fill_tri(struct swctx *c, struct setup *S, const struct rv *v[3])
{
    if (!planes(S, v, c->cubes))
        return;
    struct tedges E;
    if (!tri_edges(c, v, &E))
        return;
    int y0 = E.y0, y1 = E.y1, y2 = E.y2, long_left = E.long_left;
    struct span s;
    int lk[2];
    struct fedge fl, ft, fb;
    if (step_setup(c, S, &s, lk) && fedge_init(&fl, &E.el, y0) && fedge_init(&ft, &E.et, y0) && fedge_init(&fb, &E.eb, y1)) {
        struct rows R;
        rows_init(c, S, &R, &fl, y0, lk);
        if (c->gtri && S->fn == c->span && !R.ext) {
            /* the whole triangle in one loop (depth and diffuse only) */
            struct gtri g;
            gtri_fill(&g, c, &E, &fl, &ft, &fb, R.base, R.fdx, R.fdy);
            c->gtri(&g);
            return;
        }
        void (*rows)(struct rows *, struct span *, struct fedge *, struct fedge *, int) = R.ext ? rows_ext : rows_basic;
        if (y0 < y1)
            rows(&R, &s, long_left ? &fl : &ft, long_left ? &ft : &fl, y1 - y0);
        if (y1 < y2)
            rows(&R, &s, long_left ? &fl : &fb, long_left ? &fb : &fl, y2 - y1);
        return;
    }
    int cl = c->clip.left, cr = c->clip.right;
    int cubes = c->cubes;
    for (int y = y0; y < y2; y++) {
        float fy = (float)y;
        const struct edge *se = y < y1 ? &E.et : &E.eb;
        int a = edge_x(long_left ? &E.el : se, fy), e = edge_x(long_left ? se : &E.el, fy);
        if (a < cl) a = cl;
        if (e > cr) e = cr;
        if (e <= a)
            continue;
        if (cubes)
            cube_span(c, S, y, a, e - a);
        else
            draw_span(c, S, y, a, e - a);
    }
}

/* ----------------------------------------------------------- triangles */

void tri_draw(struct swctx *c, const struct rv *a, const struct rv *b, const struct rv *cc, const struct rv *flat)
{
    float area = (b->x - a->x) * (cc->y - a->y) - (cc->x - a->x) * (b->y - a->y);
    /* area > 0: clockwise on the screen (y goes down) */
    if (c->cull == D3DCULL_CCW && area < 0)
        return;
    if (c->cull == D3DCULL_CW && area > 0)
        return;
    const struct rv *fl = c->gouraud ? NULL : flat;
    if (c->fill == D3DFILL_POINT || c->fill == D3DFILL_WIREFRAME) {
        struct rv w[3] = { *a, *b, *cc };
        if (fl)
            for (int i = 0; i < 3; i++) {
                memcpy(w[i].col, fl->col, sizeof w[i].col);
                memcpy(w[i].spc, fl->spc, 3 * sizeof(float));
            }
        if (c->fill == D3DFILL_POINT) {
            for (int i = 0; i < 3; i++)
                point_draw(c, &w[i]);
        } else {
            line_draw(c, &w[0], &w[1], 0);
            line_draw(c, &w[1], &w[2], 0);
            line_draw(c, &w[2], &w[0], 0);
        }
        return;
    }
    if (area == 0)
        return;
    const struct rv *v[3] = { a, b, cc };
    if (c->gtri && gtri_draw(c, v, fl))
        return;
    struct setup S;
    prepare(c, &S, v, fl);
    fill_tri(c, &S, v);
}

/* ------------------------------------------------------ lines, points */

/* one pixel at (x, y) with the attributes at parameter t of a line */
static void line_pixel(struct swctx *c, struct setup *S, int x, int y, float t)
{
    if (x < c->clip.left || x >= c->clip.right || y < c->clip.top || y >= c->clip.bottom)
        return;
    float val[NATTR];
    for (int k = 0; k < NATTR; k++)
        val[k] = S->a[0][k] + (S->a[1][k] - S->a[0][k]) * t;
    struct span s;
    memset(&s, 0, sizeof s);
    s.c = c;
    s.n = 1;
    s.dst = c->t.bits + y * c->t.pitch + x * c->t.bpp;
    s.zp = c->z.bits ? c->z.bits + y * c->z.pitch + x * c->z.bytes : NULL;
    s.z = S->wbuf ? wdepth(c, val[AQ]) : (DWORD)f2i(clampf(val[AZ] * Z_ONE, Z_LO, Z_HI));
    int *col[] = { &s.r, &s.g, &s.b, &s.a, &s.sr, &s.sg, &s.sb, &s.f };
    for (int k = AR; k <= AF; k++)
        *col[k - AR] = f2i(clampf(val[k] * 65536.0f + 32768.0f, COL_LO, COL_HI));
    if (!(S->mask & (1u << AF)))
        s.f = 255 << 16;
    float iq = S->persp && val[AQ] > 1e-20f ? 1.0f / val[AQ] : 1.0f;
    for (int st = 0; st < 2; st++) {
        if (!c->tex[st])
            continue;
        if (c->cube[st]) {
            float d[3] = { val[AU0 + st * 2], val[AV0 + st * 2], val[AS0 + st] };
            int face = cube_face(d), uv[2];
            c->tex[st] = &c->cube[st][face];
            cube_uv(d, face, (float)c->tex[st]->lev[0].w, uv);
            int k = pick_level(c, st, 0, &s);
            s.u[st] = uv[0] >> k;
            s.v[st] = uv[1] >> k;
            continue;
        }
        int k = pick_level(c, st, 0, &s);
        s.u[st] = uv_fix(val[AU0 + st * 2] * iq * 65536.0f) >> k;
        s.v[st] = uv_fix(val[AV0 + st * 2] * iq * 65536.0f) >> k;
    }
    S->fn(&s);
}

void line_draw(struct swctx *c, const struct rv *a, const struct rv *b, int last)
{
    struct setup S;
    const struct rv *v[3] = { a, b, b };
    prepare(c, &S, v, NULL);
    float dx = b->x - a->x, dy = b->y - a->y;
    float adx = fabsf_(dx), ady = fabsf_(dy);
    if (adx >= ady) {
        if (adx == 0) {
            if (last)
                line_pixel(c, &S, f2i(a->x), f2i(a->y), 0);
            return;
        }
        int x0 = f2i(a->x), x1 = f2i(b->x);
        int step = x1 >= x0 ? 1 : -1;
        int end = last ? x1 + step : x1;
        for (int x = x0; x != end; x += step) {
            float t = clampf(((float)x - a->x) / dx, 0, 1);
            line_pixel(c, &S, x, f2i(a->y + dy * t), t);
        }
    } else {
        int y0 = f2i(a->y), y1 = f2i(b->y);
        int step = y1 >= y0 ? 1 : -1;
        int end = last ? y1 + step : y1;
        for (int y = y0; y != end; y += step) {
            float t = clampf(((float)y - a->y) / dy, 0, 1);
            line_pixel(c, &S, f2i(a->x + dx * t), y, t);
        }
    }
}

void point_draw(struct swctx *c, const struct rv *a)
{
    struct setup S;
    const struct rv *v[3] = { a, a, a };
    prepare(c, &S, v, NULL);
    line_pixel(c, &S, f2i(a->x), f2i(a->y), 0);
}
