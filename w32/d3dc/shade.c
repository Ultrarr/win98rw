/* D3D8/D3D9 core: drawing with a vertex shader. vsexec.c runs it for a few
 * vertices at a time, and they are projected at once into what the back end
 * draws. The vertices in clip space are only kept where a primitive has to
 * be clipped; then the primitives are gone through one by one.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma GCC optimize("O2")      /* the DLL is built for size */
#include "vs.h"

typedef int __attribute__((may_alias)) int_a;           /* a float as its bits */
typedef DWORD __attribute__((may_alias)) dword_a;

#define TLV_MAX 65535
#define CLIPPED_MAX 24          /* vertices of a clipped primitive */

/* ------------------------------------------------------------- vertices out */

/* a colour component as a byte: adding 2^23 leaves the rounded number in
 * the low bits. Below 0 and over 1 can be seen in the float's bits. */
static inline DWORD to_byte(const float *f)
{
    int bits = *(const int_a *)f;
    if (bits <= 0)
        return 0;
    if (bits >= 0x3F800000)
        return 255;
    float r = *f * 255.0f + 8388608.0f;
    return *(const dword_a *)&r & 255;
}

DWORD to_color(const float *c)
{
    return to_byte(c) << 16 | to_byte(c + 1) << 8 | to_byte(c + 2) | to_byte(c + 3) << 24;
}

struct tl_out {
    DWORD fvf, stride, written;
    int ntex;
    float vx, vy, vw, vh, vz0, vz1;
};

static void tl_setup(struct dc_dev *d, struct tl_out *t)
{
    const DWORD *vp = d->st.viewport;
    t->vw = (float)vp[2] * 0.5f;
    t->vh = (float)vp[3] * 0.5f;
    t->vx = (float)vp[0];
    t->vy = (float)vp[1];
    t->vz0 = as_f(vp[4]);
    t->vz1 = as_f(vp[5]) - t->vz0;
    t->written = d->st.vs->out_written;
    t->ntex = 0;
    for (int i = 0; i < 8; i++)
        if (t->written & (1u << (O_T0 + i)))
            t->ntex = i + 1;
    t->fvf = 0x004 | 0x040 | 0x080 | ((DWORD)t->ntex << 8);
    t->stride = 24 + 8 * (DWORD)t->ntex;
}

/* n vertices to transformed and lit ones. Those of the shader are next to
 * each other (vstep 4) and their registers VS_LANES vectors apart, those of
 * a clipped primitive the other way round. */
static void project(const struct tl_out *t, const float *from, int vstep, int rstep, int n, BYTE *out)
{
    const DWORD stride = t->stride;
    const float *p = from + O_POS * rstep;
    BYTE *to = out;
    for (int i = 0; i < n; i++, p += vstep, to += stride) {
        float *f = (float *)to;
        float rhw = p[3] != 0 ? 1.0f / p[3] : 1.0f;
        f[3] = rhw;
        /* from the left and the top: the last digits differ from those from
         * the centre, and a point can be a pixel off what SE draws */
        f[0] = (1.0f + p[0] * rhw) * t->vw + t->vx;
        f[1] = (1.0f - p[1] * rhw) * t->vh + t->vy;
        f[2] = p[2] * rhw * t->vz1 + t->vz0;
    }
    p = from + O_D0 * rstep;
    to = out + 16;
    if (t->written & (1u << O_D0))
        for (int i = 0; i < n; i++, p += vstep, to += stride)
            *(DWORD *)to = to_color(p);
    else
        for (int i = 0; i < n; i++, to += stride)
            *(DWORD *)to = 0xFFFFFFFF;
    /* the fog goes where the back end takes it from, in the second colour */
    p = from + O_D1 * rstep;
    to = out + 20;
    if (t->written & (1u << O_D1))
        for (int i = 0; i < n; i++, p += vstep, to += stride)
            *(DWORD *)to = to_byte(p) << 16 | to_byte(p + 1) << 8 | to_byte(p + 2) | 0xFF000000;
    else
        for (int i = 0; i < n; i++, to += stride)
            *(DWORD *)to = 0xFF000000;
    if (t->written & (1u << O_FOG)) {
        p = from + O_FOG * rstep;
        to = out + 23;
        for (int i = 0; i < n; i++, p += vstep, to += stride)
            *to = (BYTE)to_byte(p);
    }
    for (int k = 0; k < t->ntex; k++) {
        const dword_a *u = (const dword_a *)(from + (O_T0 + k) * rstep);
        to = out + 24 + 8 * k;
        for (int i = 0; i < n; i++, u += vstep, to += stride) {
            ((DWORD *)to)[0] = u[0];
            ((DWORD *)to)[1] = u[1];
        }
    }
}

/* ----------------------------------------------------------------- clipping */

/* The planes n vertices in clip space are outside of: left, right, bottom,
 * top, near, far, then the program's own. Every bit is the sign of a
 * distance. Returns all of them, *common gets those that every vertex has. */
static DWORD clip_codes(const float *p, int n, DWORD planes, const float (*clip)[4], WORD *codes, DWORD *common)
{
    DWORD any = 0, all = *common;
    for (int i = 0; i < n; i++, p += 4) {
        const float w = p[3];
        const float d[5] = { w + p[0], w - p[0], w + p[1], w - p[1], w - p[2] };
        const int_a *s = (const int_a *)d;
        const DWORD z = ((const dword_a *)p)[2];
        DWORD c = 0;
        if ((s[0] | s[1] | s[2] | s[3] | s[4] | (int)z) < 0)
            c = (DWORD)s[0] >> 31 | (DWORD)s[1] >> 31 << 1 | (DWORD)s[2] >> 31 << 2 | (DWORD)s[3] >> 31 << 3 |
                (DWORD)(z > 0x80000000) << 4 | (DWORD)s[4] >> 31 << 5;
        for (DWORD k = 0, m = planes; m; k++, m >>= 1)
            if ((m & 1) && clip[k][0] * p[0] + clip[k][1] * p[1] + clip[k][2] * p[2] + clip[k][3] * w < 0)
                c |= 64u << k;
        codes[i] = (WORD)c;
        any |= c;
        all &= c;
    }
    *common = all;
    return any;
}

typedef float cvert[VS_OUTS][4];        /* a vertex being clipped */

static float plane_dist(int k, const float *p, const float (*clip)[4])
{
    switch (k) {
    case 0: return p[0] + p[3];
    case 1: return p[3] - p[0];
    case 2: return p[1] + p[3];
    case 3: return p[3] - p[1];
    case 4: return p[2];
    case 5: return p[3] - p[2];
    }
    const float *c = clip[k - 6];
    return c[0] * p[0] + c[1] * p[1] + c[2] * p[2] + c[3] * p[3];
}

/* Clip a polygon (n <= 3) against the planes in codes, in one of the two
 * buffers it goes to and fro between. Returns the vertices left, *in is
 * where they are. */
static int clip_poly(cvert **in, cvert *other, int n, DWORD codes, const float (*clip)[4], int nout)
{
    cvert *cur = *in, *nxt = other;
    for (int k = 0; k < 12 && n; k++) {
        if (!(codes & (1u << k)))
            continue;
        int m = 0;
        for (int i = 0; i < n && m < CLIPPED_MAX - 2; i++) {
            const cvert *a = &cur[i], *b = &cur[i + 1 < n ? i + 1 : 0];
            float da = plane_dist(k, (*a)[O_POS], clip), db = plane_dist(k, (*b)[O_POS], clip);
            if (da >= 0)
                memcpy(nxt[m++], *a, (unsigned)nout * 16);
            if ((da >= 0) != (db >= 0)) {
                const float t = da / (da - db), *u = (*a)[0], *v = (*b)[0];
                float *o = nxt[m++][0];
                for (int r = 0; r < nout * 4; r++)
                    o[r] = u[r] + (v[r] - u[r]) * t;
            }
        }
        cvert *was = cur;
        cur = nxt;
        nxt = was;
        n = m;
    }
    *in = cur;
    return n;
}

/* -------------------------------------------------------- running the shader */

struct shade {
    struct dc_dev *d;
    const struct dc_vs *vs;
    struct vs_run *R;
    int nin;
    struct { const struct dc_elem *e; const BYTE *p; DWORD step; float (*to)[4]; } in[DECL_MAX];
    struct tl_out t;
    int nout;                           /* registers a clipped vertex needs */
    DWORD nv, ntl, nidx;
    BYTE *have;                         /* by VS_LANES vertices: they are in d->raw */
    DWORD pt;
    HRESULT hr;
};

/* the input register an element goes to, VS_INPUTS for none */
static DWORD input_reg(const struct dc_vs *vs, const struct dc_elem *e)
{
    if (vs->decl)                       /* D3D8: the declaration names the registers */
        return e->reg;
    DWORD r = 0;
    while (r < VS_INPUTS && (vs->in_usage[r] != e->usage || vs->in_index[r] != e->index))
        r++;
    return r;
}

/* The constants a shader or its declaration defines are there while it
 * runs: they change places with the program's, and back. The last one of a
 * number counts, so back it goes the other way round. */
#define SWAP(x, y) do { __typeof__(x) t_ = (x); (x) = (y); (y) = t_; } while (0)
static void swap_declared(const struct dc_vs *vs, struct vs_consts *c)
{
    for (int i = 0; vs->decl && i < vs->decl->nconst; i++)
        for (int k = 0; k < 4; k++)
            SWAP(c->f[vs->decl->const_base + i][k], vs->decl->defconst[i][k]);
}

static void swap_def(struct vs_def *f, struct vs_consts *c)
{
    for (int k = 0; k < 4 && f->kind < 2; k++)
        if (f->kind == 0)
            SWAP(c->f[f->reg][k], f->v.f[k]);
        else
            SWAP(c->i[f->reg][k], f->v.i[k]);
    if (f->kind == 2)
        SWAP(c->b[f->reg], f->v.i[0]);
}

static void swap_constants(struct dc_dev *d, int back)
{
    const struct dc_vs *vs = d->st.vs;
    struct vs_consts *c = &d->st.vsc;
    if (back)
        swap_declared(vs, c);
    for (int i = 0; i < vs->ndef; i++)
        swap_def(&vs->defs[back ? vs->ndef - 1 - i : i], c);
    if (!back)
        swap_declared(vs, c);
}

/* what an input register has of the components that no vertex brings:
 * read_input leaves them alone */
#define DT_NONE 0xFE
static void first_values(struct vs_run *R, DWORD reg, int type)
{
    static const float missing[2][4] = { { 0, 0, 0, 1 } };      /* of an element; without one zeros */
    if (R->in_type[reg] == type)
        return;
    R->in_type[reg] = (BYTE)type;
    for (int i = 0; i < VS_LANES; i++)
        vs_copy(R->r[R_IN + reg][i], missing[type == DT_NONE + 1]);
}

static HRESULT start(struct shade *h, struct dc_dev *d, const struct dc_decl *dl, const struct src *s, DWORD first,
                     DWORD nv)
{
    DWORD fed = 0;
    h->d = d;
    h->vs = d->st.vs;
    h->nv = nv;
    h->nidx = h->nin = 0;
    h->hr = DC_OK;
    if (!d->run && !(d->run = mem_alloc(sizeof *d->run)))
        return DC_OUTOFMEMORY;
    h->R = d->run;
    vs_start(h->vs, h->R, &d->st.vsc);
    for (int i = 0; i < dl->n; i++) {
        const struct dc_elem *e = &dl->e[i];
        DWORD reg = input_reg(h->vs, e);
        if (reg >= VS_INPUTS || !(h->vs->in_read & (1u << reg)))
            continue;
        DWORD step = s->stride[e->stream];
        h->in[h->nin].e = e;
        h->in[h->nin].p = s->base[e->stream] + first * step + e->offset;
        h->in[h->nin].step = step;
        h->in[h->nin++].to = h->R->r[R_IN + reg];
        fed |= 1u << reg;
        first_values(h->R, reg, e->type + 1);
    }
    for (DWORD r = 0, none = h->vs->in_read & ~fed; none; r++, none >>= 1)
        if (none & 1)
            first_values(h->R, r, DT_NONE + 1);
    tl_setup(d, &h->t);
    h->nout = O_T0 + h->t.ntex;
    return DC_OK;
}

static float unit[256];         /* the values of a colour's bytes */

static void read_input(const struct dc_elem *e, const BYTE *p, DWORD step, float (*to)[4], int n)
{
    dword_a *o = (dword_a *)to;
    switch (e->type) {
    case DT_FLOAT1: case DT_FLOAT2: case DT_FLOAT3: case DT_FLOAT4:
        for (int k = 0; k <= e->type; k++)
            for (int i = 0; i < n; i++)
                o[i * 4 + k] = ((const DWORD *)(p + (DWORD)i * step))[k];
        return;
    case DT_D3DCOLOR:
        if (!unit[255])
            for (int i = 0; i < 256; i++)
                unit[i] = (float)i / 255.0f;
        for (int i = 0; i < n; i++, p += step, o += 4) {
            o[0] = *(const dword_a *)&unit[p[2]];
            o[1] = *(const dword_a *)&unit[p[1]];
            o[2] = *(const dword_a *)&unit[p[0]];
            o[3] = *(const dword_a *)&unit[p[3]];
        }
        return;
    }
    for (int i = 0; i < n; i++, p += step)
        decl_read(e, p, to[i]);
}

/* the shader for the n vertices from v on, at most VS_LANES */
static void run(struct shade *h, DWORD v, int n)
{
    if (h->vs->alone && n > 1) {
        /* one at a time, its results moved to their place; from the last on, the first one's stay */
        for (int i = n - 1; i >= 0; i--) {
            run(h, v + (DWORD)i, 1);
            for (int r = R_OUT; r < R_OWN && i; r++)
                vs_copy(h->R->r[r][i], h->R->r[r][0]);
        }
        return;
    }
    for (int i = 0; i < h->nin; i++)
        read_input(h->in[i].e, h->in[i].p + v * h->in[i].step, h->in[i].step, h->in[i].to, n);
    vs_exec(h->vs, h->R, n);
}

/* ------------------------------------------------------ primitives one by one */

/* the clip space vertices of the part of the draw that was just run */
static float *raw_part(struct shade *h, DWORD part) { return h->d->raw + part * VS_LANES * 4 * (DWORD)h->nout; }

static int keep(struct shade *h, DWORD part)
{
    if (!grow((void **)&h->d->raw, &h->d->raw_max, (h->nv + VS_LANES) * (DWORD)h->nout, 16, 0))
        return 0;
    memcpy(raw_part(h, part), h->R->r[R_OUT], (unsigned)h->nout * sizeof(vs_reg));
    h->have[part] = 1;
    return 1;
}

static int get_vertex(struct shade *h, DWORD v, cvert *out)
{
    DWORD part = v / VS_LANES;
    if (!h->have[part]) {
        DWORD at = part * VS_LANES;
        run(h, at, (int)(h->nv - at < VS_LANES ? h->nv - at : VS_LANES));
        if (!keep(h, part))
            return 0;
    }
    const float *from = raw_part(h, part) + v % VS_LANES * 4;
    for (int r = 0; r < h->nout; r++)
        vs_copy((*out)[r], from + r * VS_LANES * 4);
    return 1;
}

static void flush(struct shade *h)
{
    struct dc_dev *d = h->d;
    if (h->nidx) {
        HRESULT hr = be_draw(d->be, h->pt, h->t.fvf, d->tl, h->t.stride, 1, h->ntl, d->tlidx, h->nidx);
        if (FAILED(hr))
            h->hr = hr;
    }
    h->ntl = h->nv;
    h->nidx = 0;
}

static int room(struct shade *h, DWORD verts, DWORD idx)
{
    struct dc_dev *d = h->d;
    if (h->ntl + verts > TLV_MAX)
        flush(h);
    if (grow((void **)&d->tl, &d->tl_max, (h->ntl + verts) * h->t.stride, 1, h->ntl * h->t.stride) &&
        grow((void **)&d->tlidx, &d->tlidx_max, h->nidx + idx, 2, h->nidx))
        return 1;
    h->hr = DC_OUTOFMEMORY;
    return 0;
}

static void emit_prim(struct shade *h, const DWORD *v, int nv)
{
    struct dc_dev *d = h->d;
    DWORD all = ~0u, any = 0;
    for (int i = 0; i < nv; i++) {
        all &= d->codes[v[i]];
        any |= d->codes[v[i]];
    }
    if (all || (any && nv == 1))
        return;                         /* all outside one plane */
    if (!any) {
        if (!room(h, 0, (DWORD)nv))
            return;
        for (int i = 0; i < nv; i++)
            d->tlidx[h->nidx++] = (WORD)v[i];
        return;
    }
    cvert buf[2][CLIPPED_MAX], *poly = buf[0];
    for (int i = 0; i < nv; i++)
        if (!get_vertex(h, v[i], &poly[i])) {
            h->hr = DC_OUTOFMEMORY;
            return;
        }
    if (d->st.rs[RS_SHADEMODE] == 1)    /* flat: the first vertex has the colours, wherever it goes */
        for (int i = 1; i < nv; i++)
            memcpy(poly[i][O_D0], poly[0][O_D0], 32);
    int n = clip_poly(&poly, buf[1], nv, any, (const float (*)[4])d->st.clip, h->nout);
    if (n < nv)
        return;
    DWORD np = nv == 2 ? 1 : (DWORD)n - 2;
    BYTE few[CLIPPED_MAX * (24 + 64)];
    WORD fan[3 * CLIPPED_MAX], *idx = fan;
    BYTE *to = few;
    /* behind the draw's own vertices, if there is a place */
    int apart = h->nv + (DWORD)n > TLV_MAX;
    if (apart) {
        flush(h);
    } else {
        if (!room(h, (DWORD)n, np * (DWORD)nv))
            return;
        to = d->tl + h->ntl * h->t.stride;
        idx = d->tlidx + h->nidx;
    }
    project(&h->t, poly[0][0], VS_OUTS * 4, 4, n, to);
    DWORD first = apart ? 0 : h->ntl, k = 0;
    for (DWORD i = 1; i <= np; i++) {
        idx[k++] = (WORD)first;
        if (nv == 3)
            idx[k++] = (WORD)(first + i);
        idx[k++] = (WORD)(first + (nv == 3 ? i + 1 : (DWORD)n - 1));
    }
    if (apart) {
        HRESULT hr = be_draw(d->be, h->pt, h->t.fvf, few, h->t.stride, 1, (DWORD)n, fan, k);
        if (FAILED(hr))
            h->hr = hr;
        return;
    }
    h->ntl += (DWORD)n;
    h->nidx += k;
}

static void one_by_one(struct shade *h, DWORD pt, const WORD *idx, DWORD count)
{
    static const BYTE kind[7] = { 0, 1, 2, 2, 4, 4, 4 };
    h->pt = kind[pt];
    int per = imin((int)h->pt, 3);      /* vertices of a primitive */
    DWORD step = pt == 2 ? 2 : pt == 4 ? 3 : 1;
    h->ntl = h->nv;
    for (DWORD i = 0; i + (DWORD)per <= count; i += step) {
        /* the vertex whose colours a flat primitive has stays the first */
        DWORD v[3] = { i, i + 1, i + 2 };
        if (pt == 5 && (i & 1)) {       /* every other triangle of a strip is turned */
            v[1] = i + 2;
            v[2] = i + 1;
        } else if (pt == 6) {
            v[0] = i + 1;
            v[1] = i + 2;
            v[2] = 0;
        }
        for (int k = 0; idx && k < per; k++)
            v[k] = idx[v[k]];
        emit_prim(h, v, per);
    }
    flush(h);
}

/* the points in view one after the other, without indices */
static HRESULT points(struct shade *h, const WORD *idx, DWORD count)
{
    struct dc_dev *d = h->d;
    const DWORD stride = h->t.stride;
    DWORD n = 0;
    if (!grow((void **)&d->tl, &d->tl_max, (h->nv + count) * stride, 1, h->nv * stride))
        return DC_OUTOFMEMORY;
    BYTE *seen = d->tl + h->nv * stride;
    for (DWORD i = 0; i < count; i++) {
        DWORD v = idx ? idx[i] : i;
        if (!d->codes[v])
            memcpy(seen + n++ * stride, d->tl + v * stride, stride);
    }
    return n ? be_draw(d->be, 1, h->t.fvf, seen, stride, 1, n, NULL, 0) : DC_OK;
}

/* ---------------------------------------------------------------- the calls */

static HRESULT shade(struct shade *h, DWORD pt, const WORD *idx, DWORD ni)
{
    struct dc_dev *d = h->d;
    const DWORD nv = h->nv, parts = (nv + VS_LANES - 1) / VS_LANES, stride = h->t.stride;
    if (!grow((void **)&d->tl, &d->tl_max, nv * stride, 1, 0) ||
        !grow((void **)&d->codes, &d->codes_max, nv + parts, 2, 0))
        return DC_OUTOFMEMORY;
    h->have = (BYTE *)(d->codes + nv);
    memset(h->have, 0, parts);
    const int clipping = d->st.rs[RS_CLIPPING] != 0;
    const DWORD planes = d->st.rs[RS_CLIPPLANEENABLE] & 0x3F;
    DWORD all = clipping ? ~0u : 0, any = 0;
    for (DWORD part = 0, v = 0; v < nv; part++, v += VS_LANES) {
        int n = (int)(nv - v < VS_LANES ? nv - v : VS_LANES);
        const float *from = h->R->r[R_OUT][0];
        DWORD out = 0;
        run(h, v, n);
        if (clipping)
            out = clip_codes(from, n, planes, (const float (*)[4])d->st.clip, d->codes + v, &all);
        project(&h->t, from, 4, VS_LANES * 4, n, d->tl + v * stride);
        if (!out)
            continue;
        any |= out;
        if (!keep(h, part))
            return DC_OUTOFMEMORY;
        /* no primitive uses those outside, but the back end looks at them */
        for (int i = 0; i < n; i++)
            if (d->codes[v + (DWORD)i])
                vs_copy(d->tl + (v + (DWORD)i) * stride, (const float[4]){ h->t.vx + h->t.vw, h->t.vy + h->t.vh, h->t.vz0, 1 });
    }
    if (all)
        return DC_OK;                   /* nothing to see */
    if (!any)
        return be_draw(d->be, pt, h->t.fvf, d->tl, stride, 1, nv, idx, ni);
    if (pt == 1)
        return points(h, idx, idx ? ni : nv);
    one_by_one(h, pt, idx, idx ? ni : nv);
    return h->hr;
}

HRESULT draw_shader(struct dc_dev *d, const struct dc_decl *dl, const struct src *s, DWORD pt, DWORD first,
                    DWORD nv, const WORD *idx, DWORD ni)
{
    struct shade h;
    HRESULT hr = start(&h, d, dl, s, first, nv);
    if (FAILED(hr))
        return hr;
    swap_constants(d, 0);
    hr = shade(&h, pt, idx, ni);
    swap_constants(d, 1);
    return hr;
}

HRESULT process_shader(struct dc_dev *d, const struct dc_decl *dl, const struct src *s, DWORD first, DWORD nv,
                       DWORD fvf, BYTE *out)
{
    struct shade h;
    struct dc_decl od;
    HRESULT hr = start(&h, d, dl, s, first, nv);
    if (FAILED(hr))
        return hr;
    od.ref = 0;
    decl_from_fvf(&od, fvf);
    swap_constants(d, 0);
    for (DWORD v = 0; v < nv; v += VS_LANES) {
        int n = (int)(nv - v < VS_LANES ? nv - v : VS_LANES);
        BYTE tl[VS_LANES * (24 + 64)];
        run(&h, v, n);
        project(&h.t, h.R->r[R_OUT][0], 4, VS_LANES * 4, n, tl);
        for (int i = 0; i < n; i++, out += od.size) {
            const BYTE *from = tl + (DWORD)i * h.t.stride;
            vs_copy(out, from);
            for (int k = 1; k < od.n; k++) {
                const struct dc_elem *e = &od.e[k];
                if (e->usage == DU_COLOR)
                    memcpy(out + e->offset, from + 16 + 4 * e->index, 4);
                else if (e->usage == DU_TEXCOORD)
                    memcpy(out + e->offset, h.R->r[R_OUT + O_T0 + e->index][i], (unsigned)decl_size(e->type));
                else if (e->usage == DU_PSIZE)
                    memcpy(out + e->offset, h.R->r[R_OUT + O_PTS][i], 4);
            }
        }
    }
    swap_constants(d, 1);
    return DC_OK;
}
