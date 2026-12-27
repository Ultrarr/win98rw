/* W98GL.DLL: from the state to what the rasterizer needs (raster_derive),
 * triangles handed to it, and lines and points of our own.
 *
 * A vertex in the window has its pixel centres at whole numbers and rows
 * downward. A line covers the pixels between its ends' pixels along its
 * longer direction, the last one left out; ties go the way of the line.
 * This and the points' places are as Windows 98 SE draws them.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gl.h"

#define Z_ONE 1073741824.0f
#define Z_LO 2048.0f

static const BYTE bayer[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };

/* a colour of eight bits to five or six: c * mul + dither, cut */
static void derive_dither(struct pipe *p, int on, int is565)
{
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++) {
            WORD five = (WORD)(on ? bayer[y][x] * 128 + 64 : 1024), six = (WORD)(five >> 1);
            WORD *d = p->dith[y][x];
            d[0] = d[2] = five;
            d[1] = is565 ? six : five;
            d[3] = 0;
            p->rows[0][y][x] = p->rows[0][y][x + 4] = five;
            p->rows[1][y][x] = p->rows[1][y][x + 4] = d[1];
        }
    p->mul[0] = p->mul[2] = 249;                /* 31 / 255 of 2048, rounded; the most is 65479 */
    p->mul[1] = is565 ? 253 : 249;
    p->cut[0] = p->cut[2] = 0xF800;
    p->cut[1] = is565 ? 0xFC00 : 0xF800;
    p->cut[3] = p->mul[3] = 0;
    p->one_color = 0;
    p->sh[1] = is565 ? 21 : 22;
    p->sh[2] = is565 ? 32 : 33;
}

static DWORD argb_of(const float *v)
{
    return (DWORD)f2i(v[3] * 255) << 24 | (DWORD)f2i(v[0] * 255) << 16 | (DWORD)f2i(v[1] * 255) << 8 | (DWORD)f2i(v[2] * 255);
}

static DWORD color_bits(const struct gl *c)
{
    const BYTE *m = c->s.cbuf.mask;
    if (c->d->ci)
        return c->s.cbuf.imask & 255;
    if (c->d->px == 4)
        return (m[0] ? 0xFF0000 : 0) | (m[1] ? 0xFF00 : 0) | (m[2] ? 0xFF : 0);
    if (c->d->is565)
        return (m[0] ? 0xF800 : 0) | (m[1] ? 0x7E0 : 0) | (m[2] ? 0x1F : 0);
    return (m[0] ? 0x7C00 : 0) | (m[1] ? 0x3E0 : 0) | (m[2] ? 0x1F : 0);
}

static void derive_texture(struct gl *c)
{
    struct pipe *p = &c->p;
    struct swctx *w = &c->sw;
    p->env = ENV_NONE;
    w->tex[0] = NULL;
    c->tx = c->d->ci ? NULL : tex_use(c);
    if (!c->tx)
        return;
    const struct texparam *q = &c->tx->p;
    GLenum base = c->tx->lev[0].base, env = c->s.tex.env, mn = q->min;
    w->tex[0] = &c->tx->sw;
    w->maglin[0] = q->mag == GL_LINEAR;
    w->minlin[0] = mn == GL_LINEAR || mn == GL_LINEAR_MIPMAP_NEAREST || mn == GL_LINEAR_MIPMAP_LINEAR;
    w->mip[0] = mn == GL_NEAREST || mn == GL_LINEAR ? 0 : mn == GL_NEAREST_MIPMAP_LINEAR || mn == GL_LINEAR_MIPMAP_LINEAR ? 2 : 1;
    p->clamp = (q->wraps == GL_CLAMP ? 1 : 0) | (q->wrapt == GL_CLAMP ? 2 : 0);
    p->border = argb_of(q->border);
    p->envcolor = argb_of(c->s.tex.env_color);
    if (env == GL_DECAL && base == GL_RGBA) {
        p->env = ENV_DECAL;
    } else if (env == GL_BLEND) {
        p->env = ENV_BLEND;
        p->envmask = base == GL_ALPHA ? 0 : base == GL_INTENSITY ? 0xFFFFFFFF : 0xFFFFFF;
    } else if (env == GL_MODULATE) {
        p->env = ENV_MODULATE;
    } else {
        p->env = ENV_SELECT;
        p->envmask = base == GL_ALPHA ? 0xFF000000 : base == GL_RGB || base == GL_LUMINANCE ? 0xFFFFFF : 0xFFFFFFFF;
    }
}

int raster_derive(struct gl *c)
{
    struct swctx *w = &c->sw;
    struct pipe *p = &c->p;
    struct state *s = &c->s;
    struct drawable *d = c->d;
    c->dirty &= ~D_RASTER;
    c->visible = 0;
    if (!d->w || !d->h)
        return 0;
    /* depth and stencil: before the surfaces, which may move */
    p->stencil = on(c, E_STENCIL_TEST) && need_stencil(c);
    p->depth = on(c, E_DEPTH_TEST) && need_depth(c);
    p->zfunc = (int)s->depth.func;
    p->zwrite = p->depth && s->depth.write;
    if (s->depth.func == GL_ALWAYS && !p->zwrite)
        p->depth = 0;
    w->z.bytes = p->depth || p->stencil ? d->zbytes : 0;
    w->z.bits = w->z.bytes ? d->z : NULL;
    w->z.pitch = w->z.bytes ? d->zpitch : 0;

    struct surface *f = draw_surface(c), *any = f ? f : d->back.bits ? &d->back : &d->front;
    if (!any->bits)
        return 0;
    w->t.bits = p->row = any->bits;
    w->t.pitch = any->pitch;
    w->t.bpp = d->px;
    p->y = 0;
    p->pixmask = f ? color_bits(c) : 0;
    p->color = p->pixmask != 0;
    p->logic = on(c, d->ci ? E_INDEX_LOGIC_OP : E_COLOR_LOGIC_OP) && s->cbuf.logic != GL_COPY ? (int)s->cbuf.logic : 0;
    p->plain = !p->logic && p->pixmask == (d->ci ? 0xFF : d->px == 4 ? 0xFFFFFF : d->is565 ? 0xFFFF : 0x7FFF);
    p->blend = !d->ci && !p->logic && on(c, E_BLEND) && !(s->cbuf.sblend == GL_ONE && s->cbuf.dblend == GL_ZERO);
    p->atest = !d->ci && on(c, E_ALPHA_TEST) && s->cbuf.afunc != GL_ALWAYS;
    p->afunc = (int)s->cbuf.afunc;
    p->aref = f2i(s->cbuf.aref * 255);
    p->stipple = 0;
    p->fog = argb_of(s->fog.color);
    derive_dither(p, on(c, E_DITHER), d->is565);
    derive_texture(c);

    RECT r = { 0, 0, d->w, d->h };
    if (on(c, E_SCISSOR_TEST)) {
        int t = d->h - s->scissor.y - s->scissor.h;
        r.left = imax(0, s->scissor.x);
        r.top = imax(0, t);
        r.right = imin(d->w, s->scissor.x + s->scissor.w);
        r.bottom = imin(d->h, t + s->scissor.h);
    }
    w->clip = r;
    w->gouraud = s->light.shade == GL_SMOOTH;
    w->persp = 1;
    w->fog = on(c, E_FOG);
    w->cull = D3DCULL_NONE;
    w->fill = D3DFILL_SOLID;
    w->span = span_pick(w, &w->fast);
    if (r.left >= r.right || r.top >= r.bottom || (!p->color && !p->zwrite && !p->stencil))
        return 0;
    return c->visible = 1;
}

/* the window's own pixels changed: they go to the screen later */
void touched(struct gl *c, int l, int t, int r, int b)
{
    RECT *d = &c->d->dirty;
    const RECT *k = &c->sw.clip;
    l = imax(l, k->left);
    t = imax(t, k->top);
    r = imin(r, k->right);
    b = imin(b, k->bottom);
    if (l >= r || t >= b)
        return;
    if (d->left >= d->right) {
        *d = (RECT){ l, t, r, b };
        return;
    }
    d->left = imin(d->left, l);
    d->top = imin(d->top, t);
    d->right = imax(d->right, r);
    d->bottom = imax(d->bottom, b);
}

static inline int to_front(const struct gl *c) { return c->sw.t.bits == c->d->front.bits; }

/* ----------------------------------------------------------- triangles */

/* Texture coordinates far from 0 would leave the fixed point's range:
 * whole repeats come off. */
static int far_out(const struct rv *v) { return fabsf_(v->u[0]) > 8 || fabsf_(v->v[0]) > 8; }

static void nearer(const struct gl *c, struct rv *v)
{
    if (!(c->p.clamp & 1)) {
        float m = v[0].u[0] < v[1].u[0] ? v[0].u[0] : v[1].u[0];
        m = (float)ifloor(m < v[2].u[0] ? m : v[2].u[0]);
        for (int i = 0; i < 3; i++)
            v[i].u[0] -= m;
    }
    if (!(c->p.clamp & 2)) {
        float m = v[0].v[0] < v[1].v[0] ? v[0].v[0] : v[1].v[0];
        m = (float)ifloor(m < v[2].v[0] ? m : v[2].v[0]);
        for (int i = 0; i < 3; i++)
            v[i].v[0] -= m;
    }
}

void draw_tri(struct gl *c, const struct rv *a, const struct rv *b, const struct rv *d, const struct rv *flat)
{
    struct rv t[3];
    if (to_front(c)) {
        float l = a->x, r = a->x, u = a->y, e = a->y;
        l = l < b->x ? l : b->x; r = r > b->x ? r : b->x; u = u < b->y ? u : b->y; e = e > b->y ? e : b->y;
        l = l < d->x ? l : d->x; r = r > d->x ? r : d->x; u = u < d->y ? u : d->y; e = e > d->y ? e : d->y;
        touched(c, f2i(l) - 1, f2i(u) - 1, f2i(r) + 2, f2i(e) + 2);
    }
    if (c->tx && (far_out(a) || far_out(b) || far_out(d))) {
        t[0] = *a;
        t[1] = *b;
        t[2] = *d;
        nearer(c, t);
        a = &t[0];
        b = &t[1];
        d = &t[2];
    }
    if (on(c, E_POLYGON_STIPPLE)) {
        span_fn keep = c->sw.span;
        c->p.stipple = 1;
        gtri_fn whole = c->sw.gtri;
        c->sw.span = span_generic;
        c->sw.gtri = NULL;
        tri_draw(&c->sw, a, b, d, flat);
        c->sw.span = keep;
        c->sw.gtri = whole;
        c->p.stipple = 0;
        return;
    }
    tri_draw(&c->sw, a, b, d, flat);
}

/* ---------------------------------------------------- lines and points */

static inline int color_fix(float v) { return f2i(clampf(v * 65536 + 32768, 2048, 16777215 - 2048)); }
static inline int depth_fix(float z) { return f2i(clampf(z * Z_ONE, Z_LO, Z_ONE - Z_LO)); }

/* the span's constant attributes from a vertex */
static void span_at(struct gl *c, struct span *s, const struct rv *v)
{
    memset(s, 0, sizeof *s);
    s->c = &c->sw;
    s->n = 1;
    s->z = (DWORD)depth_fix(v->z);
    s->r = color_fix(v->col[0]);
    s->g = color_fix(v->col[1]);
    s->b = color_fix(v->col[2]);
    s->a = color_fix(v->col[3]);
    s->f = color_fix(v->spc[3]);
    if (c->tx) {
        const struct swlevel *l = &c->tx->sw.lev[0];
        float u = v->u[0], w = v->v[0];
        if (!(c->p.clamp & 1))
            u -= (float)ifloor(u);
        if (!(c->p.clamp & 2))
            w -= (float)ifloor(w);
        s->lv[0] = l;
        s->lin[0] = c->sw.maglin[0];
        s->u[0] = f2i(clampf(u * (float)l->w, -16000, 16000) * 65536);
        s->v[0] = f2i(clampf(w * (float)l->h, -16000, 16000) * 65536);
    }
}

/* n pixels from x, y on, cut at the clip rectangle */
static void put(struct gl *c, const struct span *from, int x, int y, int n)
{
    const RECT *k = &c->sw.clip;
    if (y < k->top || y >= k->bottom)
        return;
    int skip = x < k->left ? k->left - x : 0;
    struct span s = *from;
    n = imin(n, k->right - x) - skip;
    if (n <= 0)
        return;
    if (skip) {
        s.z += (DWORD)(s.dz * skip);
        s.r += s.dr * skip; s.g += s.dg * skip; s.b += s.db * skip; s.a += s.da * skip; s.f += s.df * skip;
    }
    s.n = n;
    span_place(c, &s, x + skip, y);
    span_run(c, &s, NULL);
}

static void between(struct rv *o, const struct rv *a, const struct rv *b, float t)
{
    o->z = a->z + (b->z - a->z) * t;
    for (int i = 0; i < 4; i++)
        o->col[i] = a->col[i] + (b->col[i] - a->col[i]) * t;
    o->spc[3] = a->spc[3] + (b->spc[3] - a->spc[3]) * t;
    float w = a->w + (b->w - a->w) * t, k = w != 0 ? b->w * t / w : t;
    o->u[0] = a->u[0] + (b->u[0] - a->u[0]) * k;
    o->v[0] = a->v[0] + (b->v[0] - a->v[0]) * k;
}

/* ties go up on the screen for y, to the right for x */
static inline int round_x(float f) { return ifloor(f + 0.5f); }
static inline int round_y(float f) { return -ifloor(0.5f - f); }

static int stippled_out(struct gl *c)
{
    int bit = c->stip_count++ / c->s.line.factor & 15;
    return !(c->s.line.pattern >> bit & 1);
}

/* a pixel of a smooth line or point: the part that is covered is its alpha */
static void put_part(struct gl *c, const struct rv *v, int x, int y, float part)
{
    struct span s;
    struct rv t = *v;
    if (part <= 0)
        return;
    if (!c->d->ci)
        t.col[3] *= part > 1 ? 1 : part;
    else if (part < 0.5f)
        return;
    span_at(c, &s, &t);
    put(c, &s, x, y, 1);
}

static void smooth_line(struct gl *c, const struct rv *v, int across, int i, float m, float width)
{
    float lo = m - width / 2, hi = m + width / 2;
    for (int j = round_x(lo); (float)j - 0.5f < hi; j++) {
        float a = (float)j - 0.5f, b = a + 1;
        float part = (b < hi ? b : hi) - (a > lo ? a : lo);
        put_part(c, v, across ? i : j, across ? j : i, part);
    }
}

void draw_line(struct gl *c, const struct rv *from, const struct rv *to)
{
    struct rv ends[2] = { *from, *to };
    const struct rv *a = &ends[0], *b = &ends[1];
    ends[0].x -= EDGE;
    ends[1].x -= EDGE;
    float dx = b->x - a->x, dy = b->y - a->y, width = c->s.line.width;
    int across = fabsf_(dx) >= fabsf_(dy);              /* x is the longer direction */
    float s = across ? a->x : a->y, e = across ? b->x : b->y, len = e - s;
    if (len == 0)
        return;
    int dir = len > 0 ? 1 : -1;
    int i0 = dir > 0 ? ifloor(s + 0.5f) : -ifloor(0.5f - s), i1 = dir > 0 ? ifloor(e + 0.5f) : -ifloor(0.5f - e);
    int n = (i1 - i0) * dir, wide = imax(1, f2i(width));
    if (n <= 0)
        return;
    if (to_front(c)) {
        int k = wide + 2;
        touched(c, f2i(a->x < b->x ? a->x : b->x) - k, f2i(a->y < b->y ? a->y : b->y) - k, f2i(a->x > b->x ? a->x : b->x) + k,
                f2i(a->y > b->y ? a->y : b->y) + k);
    }
    float slope = across ? dy / dx : dx / dy, m0 = across ? a->y : a->x, inv = 1 / len;
    float half = (float)(wide - 1) * 0.5f;
    int stipple = on(c, E_LINE_STIPPLE), smooth = on(c, E_LINE_SMOOTH);
    struct span sp;
    struct rv v;
    if (stipple || smooth || c->tx || !across) {
        /* pixel by pixel along the line */
        for (int i = i0; i != i1; i += dir) {
            if (stipple && stippled_out(c))
                continue;
            float m = m0 + ((float)i - s) * slope;
            between(&v, a, b, clampf(((float)i - s) * inv, 0, 1));
            if (smooth) {
                smooth_line(c, &v, across, i, m, width);
                continue;
            }
            span_at(c, &sp, &v);
            if (!across)
                put(c, &sp, round_x(m - half), i, wide);
            else
                for (int k = 0, y = round_y(m + half); k < wide; k++)
                    put(c, &sp, i, y - k, 1);
        }
        return;
    }
    /* pieces of one row, from left to right */
    if (dir < 0) {
        const struct rv *t = a;
        a = b;
        b = t;
        int k = i0;
        i0 = i1 + 1;
        i1 = k + 1;
        s = e;
        m0 = a->y;
        inv = -inv;
    }
    between(&v, a, b, clampf(((float)i0 - s) * inv, 0, 1));
    span_at(c, &sp, &v);
    if (n > 1) {
        struct rv w;
        struct span last;
        between(&w, a, b, clampf(((float)(i1 - 1) - s) * inv, 0, 1));
        span_at(c, &last, &w);
        sp.dz = ((int)last.z - (int)sp.z) / (n - 1);
        sp.dr = (last.r - sp.r) / (n - 1); sp.dg = (last.g - sp.g) / (n - 1); sp.db = (last.b - sp.b) / (n - 1);
        sp.da = (last.a - sp.a) / (n - 1); sp.df = (last.f - sp.f) / (n - 1);
    }
    for (int i = i0; i < i1;) {
        int y = round_y(m0 + ((float)i - s) * slope + half), k = 1;
        while (i + k < i1 && round_y(m0 + ((float)(i + k) - s) * slope + half) == y)
            k++;
        for (int j = 0; j < wide; j++)
            put(c, &sp, i, y - j, k);
        sp.z += (DWORD)(sp.dz * k);
        sp.r += sp.dr * k; sp.g += sp.dg * k; sp.b += sp.db * k; sp.a += sp.da * k; sp.f += sp.df * k;
        i += k;
    }
}

void draw_point(struct gl *c, const struct rv *a)
{
    float size = c->s.point.size;
    int n = imax(1, f2i(size));
    if (n > 64)
        n = 64;
    if (to_front(c))
        touched(c, f2i(a->x) - n, f2i(a->y) - n, f2i(a->x) + n + 1, f2i(a->y) + n + 1);
    if (on(c, E_POINT_SMOOTH)) {
        /* the part of 4 x 4 places in a pixel that the disc covers */
        float r = clampf(size, 0.5f, 64) / 2, r2 = r * r;
        for (int y = ifloor(a->y - r); (float)y <= a->y + r + 0.5f; y++)
            for (int x = ifloor(a->x - r); (float)x <= a->x + r + 0.5f; x++) {
                int k = 0;
                for (int i = 0; i < 16; i++) {
                    float dx = (float)x + (float)(i & 3) * 0.25f - 0.375f - a->x, dy = (float)y + (float)(i >> 2) * 0.25f - 0.375f - a->y;
                    k += dx * dx + dy * dy <= r2;
                }
                put_part(c, a, x, y, (float)k * (1 / 16.0f));
            }
        return;
    }
    struct span s;
    span_at(c, &s, a);
    float h = (float)(n - 1) * 0.5f;
    for (int i = 0, x = round_x(a->x - h), y = round_y(a->y + h); i < n; i++)
        put(c, &s, x, y - i, n);
}

void draw_run(struct gl *c, int x, int y, int n, const struct rv *a)
{
    struct span s;
    span_at(c, &s, a);
    if (to_front(c))
        touched(c, x, y, x + n, y + 1);
    put(c, &s, x, y, n);
}

void draw_colors(struct gl *c, int x, int y, int n, const struct rv *a, const DWORD *colors)
{
    struct span s;
    span_at(c, &s, a);
    s.n = n;
    span_place(c, &s, x, y);
    span_run(c, &s, colors);
    if (to_front(c))
        touched(c, x, y, x + n, y + 1);
}
