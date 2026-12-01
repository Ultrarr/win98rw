/* Software rasterizer: triangles, lines and points.
 *
 * A triangle gets one plane equation (d/dx, d/dy) per attribute it needs:
 * depth, diffuse, specular and fog, and per texture u and v (times 1/w
 * with perspective, then 1/w as well). Scanlines are walked from top to
 * bottom with pixel centres at integer coordinates and the top-left rule
 * (a pixel on a left or top edge is drawn, on a right or bottom edge not),
 * so triangles that share an edge never draw a pixel twice.
 *
 * Each scanline's starting values come from the plane equations in float,
 * become fixed point (rast.h) and are kept inside their range at both ends
 * of the span, so the pixel loops never clamp. With perspective the span
 * is cut into pieces of 16 pixels: u and v are exact at the ends of each
 * piece and linear between them (one division per 16 pixels).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "rast.h"

enum { AZ, AR, AG, AB, AA, ASR, ASG, ASB, AF, AU0, AV0, AU1, AV1, AQ, NATTR };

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
    float x0, y0;                               /* the vertex the planes start from */
    float v0[NATTR];
    float bs[NATTR], dxs[NATTR], dys[NATTR];    /* the same in fixed-point units (with the bias) */
    unsigned safe;                              /* attributes that cannot leave their range */
};

static inline float fixscale(int k)
{
    return k == AZ ? Z_ONE : 65536.0f;
}

/* table fog for one vertex (per vertex, then interpolated: our choice) */
static float table_fog(const struct swctx *c, const struct rv *v, int use_w)
{
    float d = use_w ? 1.0f / v->w : v->z;
    union { DWORD u; float f; } st = { c->rs[D3DRENDERSTATE_FOGTABLESTART] }, en = { c->rs[D3DRENDERSTATE_FOGTABLEEND] },
                               de = { c->rs[D3DRENDERSTATE_FOGTABLEDENSITY] };
    float f;
    switch (c->rs[D3DRENDERSTATE_FOGTABLEMODE]) {
    case D3DFOG_EXP: f = expf_(-de.f * d); break;
    case D3DFOG_EXP2: f = expf_(-(de.f * d) * (de.f * d)); break;
    default: f = en.f != st.f ? (en.f - d) / (en.f - st.f) : 1.0f; break;
    }
    return clampf(f, 0, 1) * 255.0f;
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
    float q = S->persp ? v->w : 1.0f;
    for (int st = 0; st < 2; st++) {
        const struct swtex *t = c->tex[st];
        if (!t)
            continue;
        a[AU0 + st * 2] = uv[st][0] * (float)t->lev[0].w * q;
        a[AV0 + st * 2] = uv[st][1] * (float)t->lev[0].h * q;
    }
    a[AQ] = S->pieces ? v->w : 1.0f;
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
static int prepare(struct swctx *c, struct setup *S, const struct rv *v[3], const struct rv *flat)
{
    unsigned m = 1u << AR | 1u << AG | 1u << AB | 1u << AA;
    if (c->zbytes)
        m |= 1u << AZ;
    int use_spec = 0, use_fog = 0;
    for (int i = 0; i < 3; i++) {
        const struct rv *cv = flat ? flat : v[i];
        if (c->spec && (cv->spc[0] > 0 || cv->spc[1] > 0 || cv->spc[2] > 0))
            use_spec = 1;
    }
    if (c->fog)
        use_fog = 1;
    if (use_spec)
        m |= 1u << ASR | 1u << ASG | 1u << ASB;
    if (use_fog)
        m |= 1u << AF;
    for (int st = 0; st < 2; st++)
        if (c->tex[st])
            m |= 3u << (AU0 + st * 2);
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
    S->pieces = S->persp || S->wbuf;
    if (S->pieces)
        m |= 1u << AQ;
    S->mask = m;
    float uv[3][2][2];
    wrap_coords(c, v, uv);
    for (int i = 0; i < 3; i++)
        load(c, S, i, v[i], flat, fogw, uv[i]);
    for (int st = 0; st < 2; st++) {
        const struct swtex *t = c->tex[st];
        S->lod_need[st] = t && (t->nlev > 1 && c->mip[st] ? 1 : c->maglin[st] != c->minlin[st]);
        S->lod[st] = 0;
    }
    if (use_fog && !c->tablefog && S->a[0][AF] >= 255 && S->a[1][AF] >= 255 && S->a[2][AF] >= 255) {
        use_fog = 0;                            /* no fog on these vertices */
        S->mask &= ~(1u << AF);
    }
    S->fn = c->fast && (use_spec || use_fog) ? span_generic : c->span;
    if (S->fn == c->span && c->span_white) {
        /* texture times white is the texture: the shorter loop */
        int white = 1;
        for (int i = 0; i < 3; i++)
            if (S->a[i][AR] < 255 || S->a[i][AG] < 255 || S->a[i][AB] < 255)
                white = 0;
        if (white)
            S->fn = c->span_white;
    }
    return 1;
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
        vs = clampf(vs, -UV_MAX * 65536.0f, UV_MAX * 65536.0f);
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

static void draw_span(struct swctx *c, const struct setup *S, int y, int xs, int n)
{
    struct span s;
    s.c = c;
    s.n = n;
    s.dst = c->t.bits + y * c->t.pitch + xs * c->t.bpp;
    s.zp = c->zbits ? c->zbits + y * c->zpitch + xs * c->zbytes : NULL;
    float fx = (float)xs - S->x0, fy = (float)y - S->y0;
    unsigned m = S->mask;
    int z = 0;
    s.dz = 0;
    if (m & (1u << AZ))
        span_attr(S, AZ, fx, fy, n, &z, &s.dz);
    s.z = (DWORD)z;
    span_attr(S, AR, fx, fy, n, &s.r, &s.dr);
    span_attr(S, AG, fx, fy, n, &s.g, &s.dg);
    span_attr(S, AB, fx, fy, n, &s.b, &s.db);
    span_attr(S, AA, fx, fy, n, &s.a, &s.da);
    if (m & (1u << ASR)) {
        span_attr(S, ASR, fx, fy, n, &s.sr, &s.dsr);
        span_attr(S, ASG, fx, fy, n, &s.sg, &s.dsg);
        span_attr(S, ASB, fx, fy, n, &s.sb, &s.dsb);
    } else {
        s.sr = s.sg = s.sb = s.dsr = s.dsg = s.dsb = 0;
    }
    if (m & (1u << AF))
        span_attr(S, AF, fx, fy, n, &s.f, &s.df);
    else
        s.f = 255 << 16, s.df = 0;
    s.u[0] = s.v[0] = s.u[1] = s.v[1] = s.du[0] = s.dv[0] = s.du[1] = s.dv[1] = 0;
    s.lv[0] = s.lv[1] = s.lv2[0] = s.lv2[1] = NULL;
    s.mipf[0] = s.mipf[1] = s.lin[0] = s.lin[1] = 0;
    int ntex = 0;
    for (int st = 0; st < 2; st++)
        if (m & (1u << (AU0 + st * 2)))
            ntex = st + 1;
    if (!S->pieces) {
        for (int st = 0; st < ntex; st++) {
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
        cur[k] = f2i(clampf(uq[k] * iq, -UV_MAX * 65536.0f, UV_MAX * 65536.0f));
    for (int k = nk; k < 4; k++)
        cur[k] = 0;
    DWORD zs = S->wbuf ? wdepth(c, q) : 0;
    /* the level changes along the span only with perspective and mipmaps
     * (or different filters for magnification and minification) */
    int lk[2] = { 0, 0 }, vary = 0;
    for (int st = 0; st < ntex; st++) {
        if (S->lod_need[st] && S->persp)
            vary = 1;
        else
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
            uq[0] += duq[0] * fl;
            uq[1] += duq[1] * fl;
            nxt[0] = f2i(clampf(uq[0] * iq, -UV_MAX * 65536.0f, UV_MAX * 65536.0f));
            nxt[1] = f2i(clampf(uq[1] * iq, -UV_MAX * 65536.0f, UV_MAX * 65536.0f));
            if (ntex > 1) {
                uq[2] += duq[2] * fl;
                uq[3] += duq[3] * fl;
                nxt[2] = f2i(clampf(uq[2] * iq, -UV_MAX * 65536.0f, UV_MAX * 65536.0f));
                nxt[3] = f2i(clampf(uq[3] * iq, -UV_MAX * 65536.0f, UV_MAX * 65536.0f));
            }
        }
        s.n = len;
        if (len == PERSP_STEP) {                    /* a constant: no division */
            s.du[0] = (nxt[0] - cur[0]) / PERSP_STEP; s.dv[0] = (nxt[1] - cur[1]) / PERSP_STEP;
            s.du[1] = (nxt[2] - cur[2]) / PERSP_STEP; s.dv[1] = (nxt[3] - cur[3]) / PERSP_STEP;
        } else {
            s.du[0] = (nxt[0] - cur[0]) / len; s.dv[0] = (nxt[1] - cur[1]) / len;
            s.du[1] = (nxt[2] - cur[2]) / len; s.dv[1] = (nxt[3] - cur[3]) / len;
        }
        s.u[0] = cur[0]; s.v[0] = cur[1]; s.u[1] = cur[2]; s.v[1] = cur[3];
        if (lk[0] | lk[1])
            for (int st = 0; st < ntex; st++) {
                int k = lk[st];
                s.u[st] >>= k; s.v[st] >>= k; s.du[st] >>= k; s.dv[st] >>= k;
            }
        if (S->wbuf) {
            DWORD ze = wdepth(c, q);
            s.z = zs;
            s.dz = len == PERSP_STEP ? ((int)ze - (int)zs) / PERSP_STEP : ((int)ze - (int)zs) / len;
            zs = ze;
        }
        S->fn(&s);
        n -= len;
        if (n <= 0)
            break;
        /* the rest of the span goes on from here */
        s.dst += len * c->t.bpp;
        if (s.zp)
            s.zp += len * c->zbytes;
        s.z += (DWORD)(s.dz * len);
        s.r += s.dr * len; s.g += s.dg * len; s.b += s.db * len; s.a += s.da * len;
        s.sr += s.dsr * len; s.sg += s.dsg * len; s.sb += s.dsb * len; s.f += s.df * len;
        for (int k = 0; k < 4; k++)
            cur[k] = nxt[k];
    }
}

/* plane equations from the three vertices (screen positions in p) */
static int planes(struct setup *S, const struct rv *p[3])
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
    for (int k = 0; k < NATTR; k++) {
        if (!(S->mask & (1u << k))) {
            S->dx[k] = S->dy[k] = 0;
            S->fdx[k] = 0;
            S->v0[k] = S->a[0][k];
            continue;
        }
        float d1 = S->a[1][k] - S->a[0][k], d2 = S->a[2][k] - S->a[0][k];
        S->dx[k] = (d1 * y20 - d2 * y10) * inv;
        S->dy[k] = (d2 * x10 - d1 * x20) * inv;
        S->v0[k] = S->a[0][k];
        float sc = fixscale(k);
        S->bs[k] = S->v0[k] * sc + (k > AZ && k <= AF ? 32768.0f : 0.0f);
        S->dxs[k] = S->dx[k] * sc;
        S->dys[k] = S->dy[k] * sc;
        S->fdx[k] = f2i(clampf(S->dxs[k], -2.0e9f, 2.0e9f));
        /* pixel centres are inside the triangle, so the values there lie
         * between the vertices' values: with a margin for rounding, and
         * gradients that are not huge (slivers), no clamping is needed */
        float lo = S->a[0][k], hi = lo;
        for (int i = 1; i < 3; i++) {
            if (S->a[i][k] < lo) lo = S->a[i][k];
            if (S->a[i][k] > hi) hi = S->a[i][k];
        }
        if (k == AZ) {
            if (lo >= 1e-5f && hi <= 1 - 1e-5f && fabsf_(S->dx[k]) < 0.01f && fabsf_(S->dy[k]) < 0.01f)
                S->safe |= 1u << k;
        } else if (k <= AF) {
            if (lo >= 0 && hi <= 255 && fabsf_(S->dx[k]) < 64 && fabsf_(S->dy[k]) < 64)
                S->safe |= 1u << k;
        }
    }
    /* without perspective the level of detail is the same everywhere */
    if (!S->persp)
        for (int st = 0; st < 2; st++)
            if (S->lod_need[st]) {
                int ku = AU0 + st * 2, kv = ku + 1;
                S->lod[st] = lod_of(S->dx[ku], S->dx[kv], S->dy[ku], S->dy[kv]);
            }
    return 1;
}

static void fill_tri(struct swctx *c, struct setup *S, const struct rv *v[3])
{
    if (!planes(S, v))
        return;
    /* sort by y */
    const struct rv *t = v[0], *m = v[1], *b = v[2], *x;
    if (m->y < t->y) { x = t; t = m; m = x; }
    if (b->y < t->y) { x = t; t = b; b = x; }
    if (b->y < m->y) { x = m; m = b; b = x; }
    int y0 = iceil(t->y), y2 = iceil(b->y), y1 = iceil(m->y);
    if (y0 < c->clip.top) y0 = c->clip.top;
    if (y2 > c->clip.bottom) y2 = c->clip.bottom;
    if (y0 >= y2)
        return;
    float dyl = b->y - t->y;
    if (dyl <= 0)
        return;
    float sl = (b->x - t->x) / dyl;
    /* which side the long edge is on */
    float cross = (m->x - t->x) * dyl - (b->x - t->x) * (m->y - t->y);
    int long_left = cross > 0;
    float s_top = m->y > t->y ? (m->x - t->x) / (m->y - t->y) : 0;
    float s_bot = b->y > m->y ? (b->x - m->x) / (b->y - m->y) : 0;
    int cl = c->clip.left, cr = c->clip.right;
    for (int y = y0; y < y2; y++) {
        float fy = (float)y;
        float xl = t->x + (fy - t->y) * sl, xs;
        if (y < y1)
            xs = t->x + (fy - t->y) * s_top;
        else
            xs = m->x + (fy - m->y) * s_bot;
        float left = long_left ? xl : xs, right = long_left ? xs : xl;
        int a = iceil(left), e = iceil(right);
        if (a < cl) a = cl;
        if (e > cr) e = cr;
        if (e > a)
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
    struct setup S;
    const struct rv *v[3] = { a, b, cc };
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
    s.zp = c->zbits ? c->zbits + y * c->zpitch + x * c->zbytes : NULL;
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
        int k = pick_level(c, st, 0, &s);
        s.u[st] = f2i(clampf(val[AU0 + st * 2] * iq, -UV_MAX, UV_MAX) * 65536.0f) >> k;
        s.v[st] = f2i(clampf(val[AV0 + st * 2] * iq, -UV_MAX, UV_MAX) * 65536.0f) >> k;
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
