/* D3DIM.DLL for win98rw: the drawing path. A draw call adds its primitive
 * to the DrawPrimitives2 commands (cmd.c) and has them sent with the
 * vertices; for a display driver from before DrawPrimitives2 the same path
 * ends in legacy.c.
 *
 * - transformed vertices (D3DFVF_XYZRHW) go to the driver as they are, in
 *   the program's memory (D3DHALDP2_USERMEMVERTICES), with the program's
 *   primitive; indexed strips and fans become indexed triangle lists (but
 *   not for a display driver);
 * - untransformed vertices go through the geometry pipeline (geom.c) into
 *   our transformed vertices; triangles crossing the clip volume are
 *   clipped, the rest are sent as INDEXEDTRIANGLELIST2 (lines as
 *   INDEXEDLINELIST, points as POINTS).
 *
 * The software driver gets every draw call at once: it gains nothing from
 * batching, and the program may lock the target any time. For a display
 * driver draw calls gather in one command buffer, as with Windows 98 SE
 * (docs/cleanroom/d3dhal.md, "Batches"): each call of the driver may wait
 * for the card. What sends them: the end of the scene, vertices of
 * another format, a full buffer, and DirectDraw touching a surface that
 * they use (pipe_surface_use).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma GCC optimize("O2")      /* as geom.c: the copies of vertices for the driver */
#include "pipe.h"
#ifdef __MMX__
#include <mmintrin.h>
#endif

static DWORD prim_count(D3DPRIMITIVETYPE pt, DWORD nv)
{
    switch (pt) {
    case D3DPT_POINTLIST: return nv;
    case D3DPT_LINELIST: return nv / 2;
    case D3DPT_LINESTRIP: return nv > 1 ? nv - 1 : 0;
    case D3DPT_TRIANGLELIST: return nv / 3;
    case D3DPT_TRIANGLESTRIP:
    case D3DPT_TRIANGLEFAN: return nv > 2 ? nv - 2 : 0;
    default: return 0;
    }
}

/* ------------------------------------------------------------ buffers */

int pipe_tl_reserve(struct device *d, DWORD n)
{
    if (n <= d->tl_max && (!d->cubes || d->tw))
        return 1;
    DWORD m = n + 1024;
    struct tlv *t = mem_grow(d->tl, d->tl_max * sizeof *t, m * sizeof *t);
    if (!t)
        return 0;
    d->tl = t;
    WORD *c = mem_grow(d->clipc, d->tl_max * sizeof *c, m * sizeof *c);
    if (!c)
        return 0;
    d->clipc = c;
    if (d->cubes || d->tw) {
        float (*w)[2] = mem_grow(d->tw, d->tw ? d->tl_max * sizeof *w : 0, m * sizeof *w);
        if (!w)
            return 0;
        d->tw = w;
    }
    d->tl_max = m;
    return 1;
}

WORD *pipe_indices(struct device *d, DWORD n)
{
    if (n > d->ridx_max) {
        WORD *w = mem_grow(d->ridx, d->ridx_max * sizeof *w, (n + 1024) * sizeof *w);
        if (!w)
            return NULL;
        d->ridx = w;
        d->ridx_max = n + 1024;
    }
    return d->ridx;
}

static int grow_idx(struct device *d, DWORD n)
{
    if (n <= d->idx_max)
        return 1;
    DWORD m = n + 1024;
    WORD *w = mem_grow(d->idx, d->idx_max * 2, m * 2);
    if (!w)
        return 0;
    d->idx = w;
    d->idx_max = m;
    return 1;
}

/* Room for a draw call's vertices behind those that wait. The draw's
 * commands count from d->vstart, and their base is d->batch. NULL: they
 * go to the driver from where they are; nothing waits then. */
static BYTE *batch_room(struct device *d, DWORD fvf, DWORD size, DWORD nv)
{
    if (!d->drv->batches)
        return NULL;
    if (!d->batch_drawn)
        d->batch_n = 0;
    if (!d->batch)
        d->batch = mem_alloc(BATCH_MAX);
    if (d->batch_drawn && (fvf != d->batch_fvf || (d->batch_n + nv) * size > BATCH_MAX)) {
        pipe_flush(d, NULL, 0, 0);
        d->batch_n = 0;
    }
    d->vstart = 0;
    if (!d->batch || nv * size > BATCH_MAX)
        return NULL;
    d->batch_fvf = fvf;
    d->vstart = d->batch_n;
    d->batch_n += nv;
    return d->batch + d->vstart * size;
}

/* a draw call's commands are complete */
static HRESULT draw_done(struct device *d, const void *base, DWORD fvf, DWORD nv)
{
    if (!d->batch || base != d->batch || !d->in_scene)
        return pipe_flush(d, base, fvf, nv);
    d->batch_drawn = 1;
    if (d->legacy)
        pipe_wait(d);
    else
        hal_draw_mark(d);
    return D3D_OK;
}

typedef DWORD __attribute__((may_alias, aligned(2))) two;      /* indices */
#ifdef __MMX__
typedef __m64 __attribute__((may_alias, aligned(2))) four;
#endif

static __attribute__((noinline)) void renumber(WORD *to, const WORD *from, DWORD n, DWORD first)
{
    const WORD *end = from + n;
#ifdef __MMX__
    if (n >= 12) {
        const __m64 all = _mm_set1_pi16((short)first);
        for (const WORD *e = end - 3; from < e; from += 4, to += 4)
            *(four *)to = _mm_sub_pi16(*(const four *)from, all);
        _mm_empty();
    }
#endif
    for (DWORD both = first * 0x10001; from + 1 < end; from += 2, to += 2)
        *(two *)to = *(const two *)from - both;         /* none is less than first: nothing is borrowed */
    if (from < end)
        *to = (WORD)(*from - first);
}

/* the lowest and the highest of the indices */
static __attribute__((noinline)) void index_range(const WORD *p, DWORD n, DWORD *low, DWORD *high)
{
    DWORD lo = 65535, hi = 0;
    const WORD *end = p + n;
#ifdef __MMX__
    if (n >= 12) {
        /* without pminuw and pmaxuw: what a - b leaves, or 0 */
        __m64 l = *(const four *)p, h = l;
        p += 4;
        for (const WORD *e = end - 3; p < e; p += 4) {
            __m64 v = *(const four *)p;
            l = _mm_sub_pi16(l, _mm_subs_pu16(l, v));
            h = _mm_add_pi16(v, _mm_subs_pu16(h, v));
        }
        union { __m64 m; WORD w[4]; } a = { l }, b = { h };
        _mm_empty();
        for (int i = 0; i < 4; i++) {
            if (a.w[i] < lo) lo = a.w[i];
            if (b.w[i] > hi) hi = b.w[i];
        }
    }
#endif
    for (; p + 1 < end; p += 2) {
        DWORD v = *(const two *)p, w = v >> 16;
        v &= 0xFFFF;
        if (v < lo) lo = v;
        if (v > hi) hi = v;
        if (w < lo) lo = w;
        if (w > hi) hi = w;
    }
    if (p < end) {
        if (*p < lo) lo = *p;
        if (*p > hi) hi = *p;
    }
    *low = lo;
    *high = hi;
}

/* Every part of a draw call must carry the same vertices. The implicit
 * flush in cmd_space is for state changes and what waited before them. */
static HRESULT draw_indexed(struct device *d, D3DPRIMITIVETYPE pt, const WORD *ix, DWORD np,
                            const void *base, DWORD fvf, DWORD nv)
{
    if (!d->cmd_max)
        return DDERR_OUTOFMEMORY;
    if (pt == D3DPT_POINTLIST) {
        /* Each POINTS record describes a run of consecutive vertices. */
        D3DHAL_DP2COMMAND *c = NULL;
        for (DWORD i = 0; i < np; ) {
            DWORD j = i + 1;
            while (j < np && ix[j] == ix[j - 1] + 1 && j - i < 0xFFFF)
                j++;
            D3DHAL_DP2POINTS p = { (WORD)(j - i), (WORD)(ix[i] + d->vstart) };
            if (d->cmd_max - d->cmd_len < sizeof *c + sizeof p) {
                HRESULT hr = pipe_flush(d, base, fvf, nv);
                if (FAILED(hr))
                    return hr;
                c = NULL;
            }
            if (!c || c->wPrimitiveCount == 0xFFFF) {
                if (!(c = begin_cmd(d, D3DDP2OP_POINTS, 0, 0)))
                    return DDERR_OUTOFMEMORY;
            }
            *(D3DHAL_DP2POINTS *)(d->cmd + d->cmd_len) = p;
            d->cmd_len += sizeof p;
            c->wPrimitiveCount++;
            i = j;
        }
        return draw_done(d, base, fvf, nv);
    }

    /* a strip or a fan as one, as Windows 98 SE sends it */
    if (d->drv->native && (pt == D3DPT_TRIANGLESTRIP || pt == D3DPT_TRIANGLEFAN)) {
        DWORD len = sizeof(D3DHAL_DP2STARTVERTEX) + (np + 2) * sizeof(WORD);
        if (np && sizeof(D3DHAL_DP2COMMAND) + len <= CMD_MAX) {
            if (d->cmd_max - d->cmd_len < sizeof(D3DHAL_DP2COMMAND) + len) {
                HRESULT hr = pipe_flush(d, base, fvf, nv);
                if (FAILED(hr))
                    return hr;
            }
            D3DHAL_DP2COMMAND *c = begin_cmd(d, pt == D3DPT_TRIANGLESTRIP ? D3DDP2OP_INDEXEDTRIANGLESTRIP
                                                                          : D3DDP2OP_INDEXEDTRIANGLEFAN, (WORD)np, len);
            if (!c)
                return DDERR_OUTOFMEMORY;
            D3DHAL_DP2STARTVERTEX *s = (D3DHAL_DP2STARTVERTEX *)(c + 1);
            s->wVStart = (WORD)d->vstart;
            renumber((WORD *)(s + 1), ix, np + 2, 0);
            return draw_done(d, base, fvf, nv);
        }
    }

    int lines = pt == D3DPT_LINELIST || pt == D3DPT_LINESTRIP;
    BYTE op = lines ? D3DDP2OP_INDEXEDLINELIST : D3DDP2OP_INDEXEDTRIANGLELIST2;
    DWORD prefix = lines ? 0 : sizeof(D3DHAL_DP2STARTVERTEX);
    DWORD stride = lines ? 2 : 3;
    DWORD header = sizeof(D3DHAL_DP2COMMAND) + prefix;
    const DWORD room = CMD_MAX - sizeof(D3DHAL_DP2COMMAND);
    DWORD limit = lines ? room / (2 * sizeof(WORD)) : (room - sizeof(D3DHAL_DP2STARTVERTEX)) / (3 * sizeof(WORD));
    for (DWORD first = 0; first < np; ) {
        DWORD n = np - first < limit ? np - first : limit;
        DWORD bytes = n * stride * sizeof(WORD);
        if (d->cmd_max - d->cmd_len < header + bytes) {
            HRESULT hr = pipe_flush(d, base, fvf, nv);
            if (FAILED(hr))
                return hr;
        }
        D3DHAL_DP2COMMAND *cmd = begin_cmd(d, op, (WORD)n, prefix + bytes);
        if (!cmd)
            return DDERR_OUTOFMEMORY;
        if (!lines)
            ((D3DHAL_DP2STARTVERTEX *)(cmd + 1))->wVStart = (WORD)d->vstart;
        WORD *out = (WORD *)((BYTE *)(cmd + 1) + prefix);
        if (pt == D3DPT_LINELIST || pt == D3DPT_TRIANGLELIST)
            renumber(out, ix + first * stride, n * stride, 0);
        else {
            for (DWORD i = first; i < first + n; i++) {
                DWORD v[3];
                if (lines)
                    line_of(pt, ix, i, v);
                else
                    tri_of(pt, ix, i, v);
                *out++ = (WORD)v[0];
                *out++ = (WORD)v[1];
                if (!lines)
                    *out++ = (WORD)v[2];
            }
        }
        /* this command has no start vertex */
        for (WORD *o = (WORD *)((BYTE *)(cmd + 1) + prefix), *e = o + n * stride; lines && d->vstart && o < e; o++)
            *o = (WORD)(*o + d->vstart);
        first += n;
    }
    return draw_done(d, base, fvf, nv);
}

/* ----------------------------------------------------- before a draw call */

static inline int bits(float f) { return ((union { float f; int i; }){ f }).i; }

/* the W buffer's range from the projection matrix (as the SDK describes
 * it: w where z/w is 0 and where it is 1), for the driver */
static void send_winfo(struct device *d)
{
    const D3DMATRIX *p = &d->proj;
    if (bits(p->_33) == bits(d->winfo_of[0]) && bits(p->_34) == bits(d->winfo_of[1]) &&
        bits(p->_43) == bits(d->winfo_of[2]) && bits(p->_44) == bits(d->winfo_of[3]))
        return;                         /* most draw calls: no division then */
    d->winfo_of[0] = p->_33;
    d->winfo_of[1] = p->_34;
    d->winfo_of[2] = p->_43;
    d->winfo_of[3] = p->_44;
    float wn = 0, wf = 1;
    if (p->_33 != 0 && p->_33 != p->_34) {
        float zn = -p->_43 / p->_33, zf = (p->_44 - p->_43) / (p->_33 - p->_34);
        wn = zn * p->_34 + p->_44;
        wf = zf * p->_34 + p->_44;
    }
    if (!(wf > wn)) {
        wn = 0;
        wf = 1;
    }
    if (wn == d->winfo[0] && wf == d->winfo[1])
        return;
    d->winfo[0] = wn;
    d->winfo[1] = wf;
    D3DHAL_DP2WINFO w = { wn, wf };
    pipe_cmd(d, D3DDP2OP_WINFO, 1, &w, sizeof w);
}

/* how many texture stages are in use; the driver has no texture on the others */
static void stages_count(struct device *d)
{
    DWORD on = 0, all = d->drv->caps.wMaxTextureBlendStages;
    if (all > STAGES)
        all = STAGES;
    while (on < all && d->tss[on][D3DTSS_COLOROP] != D3DTOP_DISABLE)
        on++;
    for (DWORD i = on; i < all; i++)
        pipe_texmap(d, i, 0);
    d->stages_on = on;
}

static HRESULT before_draw(struct device *d)
{
    if (batching && batching != d)
        pipe_flush(batching, NULL, 0, 0);
    if (d->rs[D3DRENDERSTATE_ZENABLE] == D3DZB_USEW)
        send_winfo(d);
    if (d->drv->native) {
        if (d->stages_on == ~0u)
            stages_count(d);
        return hal_same_draw(d) ? D3D_OK : hal_before_draw(d);
    }
    return d->legacy ? legacy_before_draw(d) : D3D_OK;
}

/* ------------------------------------------------------------- drawing */

/* TEXCOORDINDEX for the driver: the program's own for its transformed
 * vertices and where we only pass its sets on; for ours, stage n's coordinates are set n (geom.c made them) */
static void route_tci(struct device *d, int ours)
{
    ours = ours && !d->sets_given;
    if (d->tci_ours == ours)
        return;
    d->tci_ours = ours;
    for (DWORD st = 0; st < 2; st++)
        pipe_tss(d, st, D3DTSS_TEXCOORDINDEX, ours ? st : d->tss[st][D3DTSS_TEXCOORDINDEX]);
}

/* vertices for the driver, with the program's primitive */
static HRESULT draw_whole(struct device *d, D3DPRIMITIVETYPE pt, const WORD *idx, DWORD np,
                          const void *base, DWORD fvf, DWORD nv)
{
    if (d->legacy) {
        HRESULT hr = legacy_draw(d, pt, idx, np, base, nv, d->vstart);
        return FAILED(hr) ? hr : draw_done(d, base, fvf, nv);
    }
    if (idx)
        return draw_indexed(d, pt, idx, np, base, fvf, nv);
    if (pt == D3DPT_POINTLIST) {
        D3DHAL_DP2POINTS p = { (WORD)nv, (WORD)d->vstart };
        pipe_cmd(d, D3DDP2OP_POINTS, 1, &p, sizeof p);
    } else {
        BYTE op;
        switch (pt) {
        case D3DPT_LINELIST:      op = D3DDP2OP_LINELIST; break;
        case D3DPT_LINESTRIP:     op = D3DDP2OP_LINESTRIP; break;
        case D3DPT_TRIANGLELIST:  op = D3DDP2OP_TRIANGLELIST; break;
        case D3DPT_TRIANGLESTRIP: op = D3DDP2OP_TRIANGLESTRIP; break;
        case D3DPT_TRIANGLEFAN:   op = D3DDP2OP_TRIANGLEFAN; break;
        default: return DDERR_INVALIDPARAMS;
        }
        WORD start = (WORD)d->vstart;
        pipe_cmd(d, op, (WORD)np, &start, sizeof start);
    }
    return draw_done(d, base, fvf, nv);
}

static int near_far(const struct device *d) { return d->drv->display && !d->drv->far_is_far && d->zb; }
/* a float's bits: two that are not negative compare as whole numbers */
static inline int at_far(float z) { return bits(z) > 0x3F7FFF00 && bits(z) <= 0x3F800000; }

/* a program's transformed vertices for the batch, those at the far plane
 * drawn a little nearer (bound_far) */
#define COPY_NEAR(bytes, rest)                                  \
    for (; v < end; v += (bytes) / 4, o += (bytes) / 4) {       \
        DWORD x = v[0], y = v[1], z = v[2], w = v[3];           \
        if (z - from_z <= 0xFF)                                 \
            z = 0x3F7FFF00;                                     \
        o[0] = x; o[1] = y; o[2] = z; o[3] = w;                 \
        rest                                                    \
    }
static __attribute__((noinline)) void copy_near(void *to, const void *from, DWORD nv, DWORD size, int mend)
{
    typedef DWORD __attribute__((may_alias)) part;
    part *o = to;
    const part *v = from, *end = v + nv * (size / 4);
    DWORD from_z = mend ? 0x3F7FFF01 : 0xFFFFFF00;
    if (size == 32)
        COPY_NEAR(32, x = v[4]; y = v[5]; z = v[6]; w = v[7]; o[4] = x; o[5] = y; o[6] = z; o[7] = w;)
    else if (size == 28)
        COPY_NEAR(28, x = v[4]; y = v[5]; z = v[6]; o[4] = x; o[5] = y; o[6] = z;)
    else if (size == 36)
        COPY_NEAR(36, x = v[4]; y = v[5]; z = v[6]; w = v[7]; o[4] = x; o[5] = y; o[6] = z; o[7] = w; o[8] = v[8];)
    else if (size == 40)
        COPY_NEAR(40, x = v[4]; y = v[5]; z = v[6]; w = v[7]; o[4] = x; o[5] = y; o[6] = z; o[7] = w;
                      x = v[8]; y = v[9]; o[8] = x; o[9] = y;)
    else
        COPY_NEAR(size, for (DWORD i = 4; i < size / 4; i++) o[i] = v[i];)
}
#undef COPY_NEAR

static HRESULT draw_tl(struct device *d, D3DPRIMITIVETYPE pt, const struct vsrc *s, DWORD nv,
                       const WORD *idx, DWORD ni)
{
    route_tci(d, 0);
    DWORD np = prim_count(pt, idx ? ni : nv);
    if (!np)
        return D3D_OK;
    const void *base = s->pos;
    if (d->drv->display && base != d->batch && base != d->vout) {
        BYTE *p = nv <= BATCH_DRAW ? batch_room(d, s->fvf, s->pos_s, nv) : NULL;
        if (p) {
            copy_near(p, base, nv, s->pos_s, near_far(d));
            base = d->batch;
        } else {
            if (d->batch_drawn)
                pipe_flush(d, NULL, 0, 0);
            d->vstart = 0;
        }
    }
    return draw_whole(d, pt, idx, np, base, s->fvf, nv);
}

#define POLY_MAX 20

/* the polygon of a triangle cut by the clip volume, a fan; for flat
 * shading all its vertices get the colour of the triangle's first one */
static int clip_polygon(struct device *d, const DWORD v[3], struct tlv *poly)
{
    struct tlv *in[3] = { &d->tl[v[0]], &d->tl[v[1]], &d->tl[v[2]] };
    WORD codes[3] = { d->clipc[v[0]], d->clipc[v[1]], d->clipc[v[2]] };
    int n = geom_clip_tri(d, in, codes, poly, POLY_MAX);
    if (d->rs[D3DRENDERSTATE_SHADEMODE] == D3DSHADE_FLAT)
        for (int i = 0; i < n; i++) {
            poly[i].diffuse = in[0]->diffuse;
            poly[i].specular = in[0]->specular;
        }
    return n;
}

/* What clipping makes of the third coordinates, too: it goes by the
 * positions alone, so with them in place of the first ones it does the
 * same again. */
static void clip_cubes(struct device *d, const DWORD *v, int nv, DWORD base, int n)
{
    struct tlv in[3], out[POLY_MAX], *p[3];
    WORD codes[3];
    for (int i = 0; i < nv; i++) {
        in[i] = d->tl[v[i]];
        in[i].u0 = d->tw[v[i]][0];
        in[i].v0 = d->tw[v[i]][1];
        p[i] = &in[i];
        codes[i] = d->clipc[v[i]];
    }
    if (nv == 3)
        geom_clip_tri(d, p, codes, out, POLY_MAX);
    else
        geom_clip_line(d, p[0], p[1], codes[0], codes[1], out, &n);
    for (int i = 0; i < n; i++) {
        d->tw[base + (DWORD)i][0] = out[i].u0;
        d->tw[base + (DWORD)i][1] = out[i].v0;
    }
}

/* the same as triangles of new vertices at the end of d->tl */
static DWORD clip_tri(struct device *d, DWORD v[3], DWORD *ntl, WORD *out)
{
    struct tlv poly[POLY_MAX];
    int n = clip_polygon(d, v, poly);
    if (n < 3 || *ntl + (DWORD)n > 65535 || !pipe_tl_reserve(d, *ntl + (DWORD)n))
        return 0;
    DWORD base = *ntl;
    if (d->cubes)
        clip_cubes(d, v, 3, base, n);
    for (int i = 0; i < n; i++) {
        d->tl[base + i] = poly[i];
        d->clipc[base + i] = 0;
    }
    *ntl += (DWORD)n;
    for (int i = 1; i + 1 < n; i++) {
        out[(i - 1) * 3] = (WORD)(base + i);
        out[(i - 1) * 3 + 1] = (WORD)(base + i + 1);
        out[(i - 1) * 3 + 2] = (WORD)base;
    }
    return (DWORD)n - 2;
}

/* Rage Pro takes z = 1 for nearer than 0.9. For its drivers the far
 * plane is the last step of a 16-bit depth buffer, in our copy of the
 * vertices, after clipping (GAMES.md, "Porsche menu depth"). A driver
 * that lists its depth formats is for a newer card and gets z as it is,
 * as Windows 98 SE sends it to all. */
#define FAR_Z (65535.0f / 65536.0f)

/* What the driver's copy of d->tl has, as with Windows 98 SE: for a driver
 * from before DrawPrimitives2 a D3DTLVERTEX; for others no more coordinate sets than the driver's caps name (Banshee: one), and those
 * of the program. The caps also say whether the driver takes vertices
 * without the colours that a draw has no use for (Savage4 draws them
 * with other roundings). */
static void vertices_have(struct device *d, int diffuse, int specular, int sets)
{
    int max = (int)(d->drv->caps.dwFVFCaps & D3DFVFCAPS_TEXCOORDCOUNTMASK);
    if (sets > 2)
        sets = 2;
    if (sets > max)
        sets = max;
    d->vout_fvf = d->legacy ? D3DFVF_TLVERTEX : D3DFVF_XYZRHW | (diffuse ? D3DFVF_DIFFUSE : 0) | (specular ? D3DFVF_SPECULAR : 0) |
                  (DWORD)sets << D3DFVF_TEXCOUNT_SHIFT;
    d->vout_size = fvf_size(d->vout_fvf);
}

static BYTE *vertex_out(const struct device *d, const struct tlv *t, BYTE *p)
{
    typedef DWORD __attribute__((may_alias)) bits;      /* the numbers as they are, not through the FPU */
    DWORD sets = (d->vout_fvf & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT;
    const bits *s = (const bits *)t;
    bits *o = (bits *)p;
    o[0] = s[0];
    o[1] = s[1];
    o[2] = s[2];
    o[3] = s[3];
    if (at_far(t->z) && near_far(d))
        ((float *)p)[2] = FAR_Z;
    o += 4;
    if (d->vout_fvf & D3DFVF_DIFFUSE)
        *o++ = t->diffuse;
    if (d->vout_fvf & D3DFVF_SPECULAR)
        *o++ = t->specular;
    for (s = (const bits *)&t->u0; sets; sets--, s += 2, o += 2) {
        o[0] = s[0];
        o[1] = s[1];
    }
    return (BYTE *)o;
}

/* vertex_out for all of d->tl: the two layouts with both colours that most
 * draws have in one loop each */
static void vertices_copy(const struct device *d, DWORD nv, BYTE *p)
{
    typedef DWORD __attribute__((may_alias)) bits_;
    const struct tlv *t = d->tl, *e = t + nv;
    DWORD both = D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_SPECULAR, two = d->vout_fvf == (both | D3DFVF_TEX2);
    if (!two && d->vout_fvf != (both | D3DFVF_TEX1)) {
        while (t < e)
            p = vertex_out(d, t++, p);
        return;
    }
    int far_ = near_far(d);
    for (; t < e; t++) {
        const bits_ *s = (const bits_ *)t;
        bits_ *o = (bits_ *)p;
        DWORD z = s[2];
        if ((int)z > 0x3F7FFF00 && (int)z <= 0x3F800000 && far_)
            z = 0x3F7FFF00;             /* FAR_Z */
        o[0] = s[0]; o[1] = s[1]; o[2] = z; o[3] = s[3];
        o[4] = s[4]; o[5] = s[5]; o[6] = s[6]; o[7] = s[7];
        p += 32;
        if (two) {
            o[8] = s[8]; o[9] = s[9];
            p += 8;
        }
    }
}

/* d->tl for a display driver. A copy, as the triangles
 * still to be clipped need the vertices as they are. Gives the base of
 * the draw's commands (batch_room). */
static const void *vertices_out(struct device *d, DWORD nv)
{
    if (d->kept.base && nv <= d->kept.n && d->kept.fvf == d->vout_fvf) {
        d->vstart = d->kept.at;
        return d->kept.base;
    }
    DWORD size = nv * d->vout_size;
    BYTE *b = batch_room(d, d->vout_fvf, d->vout_size, nv);
    d->kept.fvf = d->vout_fvf;
    if (b) {
        vertices_copy(d, nv, b);
        d->kept.at = d->vstart;
        return d->kept.base = d->batch;
    }
    d->kept.base = NULL;
    d->kept.at = d->vstart = 0;
    if (d->batch_drawn)
        pipe_flush(d, NULL, 0, 0);
    if (size > d->vout_max) {
        BYTE *p = mem_grow(d->vout, 0, size + 32768);
        if (!p)
            return NULL;
        d->vout = p;
        d->vout_max = size + 32768;
    }
    vertices_copy(d, nv, d->vout);
    return d->kept.base = d->vout;
}

/* d->tl with three numbers in each coordinate set, in d->vout */
#define CUBE_FVF (TLV_FVF | D3DFVF_TEXCOORDSIZE3(0) | D3DFVF_TEXCOORDSIZE3(1))
struct cube_vertex { DWORD head[6]; float t0[3], t1[3]; };
static const void *cube_vertices(struct device *d, DWORD nv)
{
    DWORD size = nv * sizeof(struct cube_vertex);
    if (size > d->vout_max) {
        BYTE *p = mem_grow(d->vout, 0, size + 32768);
        if (!p)
            return NULL;
        d->vout = p;
        d->vout_max = size + 32768;
    }
    struct cube_vertex *o = (struct cube_vertex *)d->vout;
    for (DWORD i = 0; i < nv; i++, o++) {
        const struct tlv *t = &d->tl[i];
        memcpy(o->head, t, sizeof o->head);
        o->t0[0] = t->u0; o->t0[1] = t->v0; o->t0[2] = d->tw[i][0];
        o->t1[0] = t->u1; o->t1[1] = t->v1; o->t1[2] = d->tw[i][1];
    }
    return d->vout;
}

static HRESULT draw_ours(struct device *d, D3DPRIMITIVETYPE pt, const WORD *idx, DWORD np, DWORD nv)
{
    if (d->drv->display) {
        const void *v = vertices_out(d, nv);
        return v ? draw_whole(d, pt, idx, np, v, d->vout_fvf, nv) : DDERR_OUTOFMEMORY;
    }
    if (d->cubes) {
        const void *v = cube_vertices(d, nv);
        return v ? draw_indexed(d, pt, idx, np, v, CUBE_FVF, nv) : DDERR_OUTOFMEMORY;
    }
    return draw_indexed(d, pt, idx, np, d->tl, TLV_FVF, nv);
}

/* A polygon in the command stream itself, as Windows 98 SE sends each
 * clipped triangle. The vertices begin at a multiple of four bytes. */
static HRESULT fan_in_stream(struct device *d, const struct tlv *poly, int n, const void *base, DWORD nv)
{
    DWORD fvf = d->vout_fvf, size = d->vout_size, len = sizeof(D3DHAL_DP2TRIANGLEFAN_IMM) + 3 + (DWORD)n * size;
    if (d->cmd_max - d->cmd_len < sizeof(D3DHAL_DP2COMMAND) + len) {
        HRESULT hr = pipe_flush(d, base, fvf, nv);
        if (FAILED(hr))
            return hr;
    }
    DWORD pad = -(d->cmd_len + sizeof(D3DHAL_DP2COMMAND) + sizeof(D3DHAL_DP2TRIANGLEFAN_IMM)) & 3;
    BYTE *p = (BYTE *)begin_cmd(d, D3DDP2OP_TRIANGLEFAN_IMM, (WORD)(n - 2), len - 3 + pad);
    if (!p)
        return DDERR_OUTOFMEMORY;
    p += sizeof(D3DHAL_DP2COMMAND);
    memset(p, 0xFF, sizeof(D3DHAL_DP2TRIANGLEFAN_IMM));     /* dwEdgeFlags */
    p += sizeof(D3DHAL_DP2TRIANGLEFAN_IMM);
    memset(p, 0, pad);
    p += pad;
    for (int i = 0; i < n; i++)
        p = vertex_out(d, &poly[i], p);
    return D3D_OK;
}

/* the triangles between two clipped ones */
static HRESULT list_in_stream(struct device *d, DWORD nidx, const void *base, DWORD fvf, DWORD nv)
{
    if (!nidx)
        return D3D_OK;
    DWORD bytes = nidx * sizeof(WORD), len = sizeof(D3DHAL_DP2STARTVERTEX) + bytes;
    if (d->cmd_max - d->cmd_len < sizeof(D3DHAL_DP2COMMAND) + len) {
        HRESULT hr = pipe_flush(d, base, fvf, nv);
        if (FAILED(hr))
            return hr;
    }
    D3DHAL_DP2COMMAND *c = begin_cmd(d, D3DDP2OP_INDEXEDTRIANGLELIST2, (WORD)(nidx / 3), len);
    if (!c)
        return DDERR_OUTOFMEMORY;
    D3DHAL_DP2STARTVERTEX *s = (D3DHAL_DP2STARTVERTEX *)(c + 1);
    s->wVStart = (WORD)d->vstart;
    memcpy(s + 1, d->idx, bytes);
    return D3D_OK;
}

/* Triangles of d->tl, some of them clipped, for a DrawPrimitives2 display
 * driver: in their order, the clipped ones as fans. */
static HRESULT draw_clipped(struct device *d, D3DPRIMITIVETYPE pt, DWORD np, DWORD nv, const WORD *idx)
{
    const DWORD run = 3 * 4096;         /* indices in one command */
    DWORD fvf = d->vout_fvf, k = 0;
    const void *base = vertices_out(d, nv);
    if (!base || !grow_idx(d, run))
        return DDERR_OUTOFMEMORY;
    HRESULT hr = D3D_OK;
    for (DWORD t = 0; t < np && SUCCEEDED(hr); t++) {
        DWORD v[3];
        tri_of(pt, idx, t, v);
        WORD c0 = d->clipc[v[0]], c1 = d->clipc[v[1]], c2 = d->clipc[v[2]];
        if (c0 & c1 & c2)
            continue;
        if (c0 | c1 | c2) {
            struct tlv poly[POLY_MAX];
            int n = clip_polygon(d, v, poly);
            if (n < 3)
                continue;
            hr = list_in_stream(d, k, base, fvf, nv);
            k = 0;
            if (SUCCEEDED(hr))
                hr = fan_in_stream(d, poly, n, base, nv);
            continue;
        }
        d->idx[k++] = (WORD)v[0];
        d->idx[k++] = (WORD)v[1];
        d->idx[k++] = (WORD)v[2];
        if (k == run) {
            hr = list_in_stream(d, k, base, fvf, nv);
            k = 0;
        }
    }
    if (SUCCEEDED(hr))
        hr = list_in_stream(d, k, base, fvf, nv);
    return FAILED(hr) ? hr : draw_done(d, base, fvf, nv);
}

/* ours: geom.c made the texture coordinates, one set for each stage */
static HRESULT draw_tlv(struct device *d, D3DPRIMITIVETYPE pt, DWORD nv, const WORD *idx, DWORD ni, int ours)
{
    route_tci(d, ours);
    DWORD np = prim_count(pt, idx ? ni : nv);
    DWORD ntl = nv;
    if (d->drv->display) {
        typedef DWORD __attribute__((may_alias)) pair;
        const pair *c = (const pair *)d->clipc;
        DWORD any = d->kept.n ? (DWORD)d->kept.outside : nv & 1 ? d->clipc[nv - 1] : 0;
        for (const pair *e = c + nv / 2; !d->kept.n && c < e; c++)
            any |= *c;
        if (!any)
            return np ? draw_ours(d, pt, idx, np, nv) : D3D_OK;
        if (d->drv->native && pt >= D3DPT_TRIANGLELIST)
            return draw_clipped(d, pt, np, nv, idx);
    }
    if (pt == D3DPT_POINTLIST) {
        if (!grow_idx(d, np))
            return DDERR_OUTOFMEMORY;
        DWORD k = 0;
        for (DWORD i = 0; i < np; i++) {
            DWORD v = idx ? idx[i] : i;
            if (!d->clipc[v])
                d->idx[k++] = (WORD)v;
        }
        return draw_ours(d, D3DPT_POINTLIST, d->idx, k, ntl);
    } else if (pt == D3DPT_LINELIST || pt == D3DPT_LINESTRIP) {
        if (!grow_idx(d, np * 2) || !pipe_tl_reserve(d, nv + np * 2))
            return DDERR_OUTOFMEMORY;
        DWORD k = 0;
        for (DWORD l = 0; l < np; l++) {
            DWORD v[2];
            line_of(pt, idx, l, v);
            WORD ca = d->clipc[v[0]], cb = d->clipc[v[1]];
            if (ca & cb)
                continue;
            if (ca | cb) {
                struct tlv o[2];
                int n = 0;
                geom_clip_line(d, &d->tl[v[0]], &d->tl[v[1]], ca, cb, o, &n);
                if (n != 2 || ntl + 2 > 65535)
                    continue;
                if (d->cubes)
                    clip_cubes(d, v, 2, ntl, 2);
                d->tl[ntl] = o[0];
                d->tl[ntl + 1] = o[1];
                v[0] = ntl;
                v[1] = ntl + 1;
                ntl += 2;
            }
            d->idx[k++] = (WORD)v[0];
            d->idx[k++] = (WORD)v[1];
        }
        return draw_ours(d, D3DPT_LINELIST, d->idx, k / 2, ntl);
    } else {
        if (!grow_idx(d, np * 3 + 32))
            return DDERR_OUTOFMEMORY;
        DWORD k = 0;
        for (DWORD t = 0; t < np; t++) {
            DWORD v[3];
            tri_of(pt, idx, t, v);
            WORD c0 = d->clipc[v[0]], c1 = d->clipc[v[1]], c2 = d->clipc[v[2]];
            if (c0 & c1 & c2)
                continue;
            if (c0 | c1 | c2) {
                /* room for up to 18 triangles of the clipped polygon */
                if (!grow_idx(d, k + 64))
                    break;
                k += clip_tri(d, v, &ntl, d->idx + k) * 3;
                continue;
            }
            if (!grow_idx(d, k + 3))
                break;
            d->idx[k++] = (WORD)v[0];
            d->idx[k++] = (WORD)v[1];
            d->idx[k++] = (WORD)v[2];
        }
        return draw_ours(d, D3DPT_TRIANGLELIST, d->idx, k / 3, ntl);
    }
}

/* Is there a FourCC texture on a stage in use? The software device lists
 * no such format. Windows 98 SE takes it in SetTexture and in the draw
 * call, draws nothing and fails in EndScene. */
int pipe_texture_unreadable(struct device *d)
{
    for (int s = 0; s < STAGES && d->tss[s][D3DTSS_COLOROP] != D3DTOP_DISABLE; s++) {
        LPDDRAWI_DDRAWSURFACE_LCL l = !d->tex[s] ? NULL : d->ver == 7 ? dd_lcl(d->tex[s]) : tex_lcl_of(d->tex[s]);
        if (l && (l->lpGbl->ddpfSurface.dwFlags & DDPF_FOURCC))
            return 1;
    }
    return 0;
}

int targets_lost(struct device *d)
{
    if (d->sound.rt == d->rt && d->sound.zb == d->zb && d->sound.changes == dd_changes->moved)
        return 0;
    if (!d->target || dd_lost(d->rt) || (d->zb && dd_lost(d->zb)))
        return 1;
    d->sound.rt = d->rt;
    d->sound.zb = d->zb;
    d->sound.changes = dd_changes->moved;
    return 0;
}

/* a display driver takes as many coordinate sets as its caps say, of two
 * numbers each */
static int fvf_for_driver(struct device *d, DWORD fvf)
{
    if (d->legacy)
        return fvf == D3DFVF_TLVERTEX;
    int n = fvf_tex_count(fvf);
    return n <= (int)(d->drv->caps.dwFVFCaps & D3DFVFCAPS_TEXCOORDCOUNTMASK) && !(fvf >> 16) &&
           !(fvf & D3DFVF_RESERVED1);
}

/* a program's transformed vertices in our layout */
static void copy_tl(struct device *d, const struct vsrc *s, DWORD nv)
{
    for (DWORD i = 0; i < nv; i++) {
        struct tlv *t = &d->tl[i];
        memcpy(t, s->pos + i * s->pos_s, 16);
        t->diffuse = s->diffuse ? *(const DWORD *)(s->diffuse + i * s->diffuse_s) : 0xFFFFFFFF;
        t->specular = s->specular ? *(const DWORD *)(s->specular + i * s->specular_s) : 0xFF000000;
        plain_uv(t, s, i);
    }
    for (DWORD i = 0; d->cubes && i < nv; i++)
        for (int k = 0; k < 2; k++)
            d->tw[i][k] = k < s->ntex && s->tex_dim[k] > 2 ? ((const float *)(s->tex[k] + i * s->tex_s[k]))[2] : 0;
}

/* Mostly every vertex is inside: that shows without the FPU. *r: what they
 * are clipped at, *depth: at the near and far planes too. */
static int all_inside(const struct device *d, const void *pos, DWORD nv, DWORD size, struct rectf *r, int *depth)
{
    if (!geom_guard(d, r)) {
        RECT on = viewport_drawn(d);
        *r = (struct rectf){ (float)on.left, (float)on.top, (float)on.right, (float)on.bottom };
    }
    *depth = d->zb && d->rs[D3DRENDERSTATE_ZENABLE];
    int x0 = r->left > 0 ? bits(r->left) : 0, y0 = r->top > 0 ? bits(r->top) : 0, x1 = bits(r->right), y1 = bits(r->bottom);
    int z1 = *depth ? 0x3F7FFFFF : 0x7F800000;
    for (const BYTE *p = pos, *end = p + nv * size; p < end; p += size) {
        const int __attribute__((may_alias)) *b = (const int __attribute__((may_alias)) *)p;
        if (b[0] < x0 || b[0] > x1 || b[1] < y0 || b[1] > y1 || b[2] < 0 || b[2] > z1 || b[3] <= 0 || b[3] > 0x7F800000)
            return 0;
    }
    return 1;
}

/* Clip a program's transformed vertices for a display driver, as Windows
 * 98 SE does: at the viewport or the driver's guard band, and in depth
 * only with a depth buffer.
 * There z = 1 is outside, so that a flat polygon in the far plane is not
 * drawn (D3DPROBE, "far"). < 0: nothing is left, 0: nothing to clip. */
static int clip_tl(struct device *d, const struct vsrc *s, DWORD nv, const WORD *idx, DWORD ni)
{
    struct tlv v;
    WORD all = 0xFFFF, any = 0;
    struct rectf r;
    int depth;
    if (all_inside(d, s->pos, nv, s->pos_s, &r, &depth))
        return 0;
    for (DWORD i = 0; i < nv; i++) {
        memcpy(&v, s->pos + i * s->pos_s, 16);
        WORD c = geom_screen_code(&v, &r, depth);
        d->clipc[i] = c;
        if (idx)
            continue;
        if (!(v.rhw > 0))
            return 0;                   /* no way back to clip space */
        all &= c;
        any |= c;
    }
    /* the vertices between the indexed ones may hold anything */
    for (DWORD i = 0; idx && i < ni; i++) {
        memcpy(&v, s->pos + idx[i] * s->pos_s, 16);
        if (!(v.rhw > 0))
            return 0;
        all &= d->clipc[idx[i]];
        any |= d->clipc[idx[i]];
    }
    return all ? -1 : any != 0;
}

/* Leave out the vertices before the first indexed one and after the last.
 * Half-Life draws two triangles at a time from a buffer of 32768 vertices,
 * the unused ones not even filled in. 0: an index is past the end, or there
 * is no memory; then nothing changes. */
static int vertices_in_use(struct device *d, struct vsrc *s, DWORD *nv, const WORD **idx, DWORD ni)
{
    DWORD lo, hi;
    index_range(*idx, ni, &lo, &hi);
    if (!ni || hi >= *nv)
        return 0;
    if (lo) {
        WORD *w = pipe_indices(d, ni);
        if (!w)
            return 0;
        renumber(w, *idx, ni, lo);
        *idx = w;
        s->pos += lo * s->pos_s;
        if (s->codes) s->codes += lo;
        if (s->normal) s->normal += lo * s->normal_s;
        if (s->diffuse) s->diffuse += lo * s->diffuse_s;
        if (s->specular) s->specular += lo * s->specular_s;
        for (int i = 0; i < s->ntex; i++)
            if (s->tex[i]) s->tex[i] += lo * s->tex_s[i];
    }
    *nv = hi - lo + 1;
    return 1;
}

/* Vertices that ProcessVertices left in clip space (objects.c, process).
 * Returns 0 where the draw uses none of them. */
static int copy_coded(struct device *d, const struct vsrc *s, DWORD nv, const WORD *idx, DWORD ni)
{
    WORD any = 0;
    for (DWORD i = 0; i < (idx ? ni : nv); i++)
        any |= s->codes[idx ? idx[i] : i];
    if (!any)
        return 0;
    geom_update(d);
    copy_tl(d, s, nv);
    for (DWORD i = 0; i < nv; i++) {
        struct tlv *t = &d->tl[i];
        if ((d->clipc[i] = s->codes[i])) {
            t->x = 2 * t->x - t->rhw;
            t->y = 2 * t->y - t->rhw;
        }
    }
    return 1;
}

/* While this stands still, and no state or target is new (same), all that
 * the driver was told and marked for the last short draw call holds. */
static inline DWORD all_changes(void) { return dd_changes->textures + dd_changes->surfaces + hal_round; }   /* none ever goes down */

/* The states for a short draw call. 0: pipe_draw has to look. */
static __attribute__((noinline)) int short_states(struct device *d, DWORD fvf)
{
    d->same = 0;
    if ((batching && batching != d) || !d->batch || !d->in_scene)
        return 0;
    int by_w = d->rs[D3DRENDERSTATE_ZENABLE] == D3DZB_USEW;     /* Unreal, where the card can */
    if (by_w && d->legacy)
        return 0;
    if (fvf != d->short_fvf) {
        if ((fvf & D3DFVF_POSITION_MASK) != D3DFVF_XYZRHW || !d->drv->batches || !fvf_for_driver(d, fvf))
            return 0;
        d->short_fvf = fvf;
        d->short_size = fvf_size(fvf);
    }
    if (d->legacy)
        return 1;
    if (by_w)
        send_winfo(d);
    route_tci(d, 0);
    if (d->stages_on == ~0u)
        stages_count(d);
    return hal_same_draw(d);
}

/* Many small draw calls with a program's transformed vertices, from a
 * vertex buffer or not, by indices or in their order (idx NULL), with little or nothing between them but another texture: the
 * vertices in use and the primitive go behind those that wait. 0: nothing drawn, pipe_draw has to. */
int pipe_draw_short(struct device *d, D3DPRIMITIVETYPE pt, DWORD fvf, const BYTE *v, DWORD n, const WORD *idx, DWORD ni,
                    int buffer)
{
    BYTE op;
    switch (pt) {
    case D3DPT_TRIANGLELIST:  op = idx ? D3DDP2OP_INDEXEDTRIANGLELIST2 : D3DDP2OP_TRIANGLELIST; break;
    case D3DPT_TRIANGLESTRIP: op = idx ? D3DDP2OP_INDEXEDTRIANGLESTRIP : D3DDP2OP_TRIANGLESTRIP; break;
    case D3DPT_TRIANGLEFAN:   op = idx ? D3DDP2OP_INDEXEDTRIANGLEFAN : D3DDP2OP_TRIANGLEFAN; break;
    default: return 0;
    }
    if (!idx)
        ni = n;
    if (ni < 3 || ni > 16384)
        return 0;
    if ((!d->same || fvf != d->short_fvf || d->same_changes != all_changes()) && !short_states(d, fvf))
        return 0;
    DWORD np = ni - 2;
    if (pt == D3DPT_TRIANGLELIST) {
        np = ni / 3;
        ni = np * 3;
    }
    DWORD lo, hi, size = d->short_size;
    if (idx) {
        index_range(idx, ni, &lo, &hi);
    } else {
        lo = 0;
        hi = ni - 1;
    }
    DWORD nv = hi - lo + 1;
    if ((hi >= n && buffer) || nv > BATCH_DRAW)
        return 0;
    struct rectf r;
    int depth;
    if (!buffer && d->rs[D3DRENDERSTATE_CLIPPING] && !all_inside(d, v + lo * size, nv, size, &r, &depth))
        return 0;
    if (d->legacy) {
        if (targets_lost(d) || FAILED(legacy_before_draw(d)))
            return 0;                   /* pipe_draw has the answer */
        copy_near(batch_room(d, fvf, size, nv), v + lo * size, nv, size, near_far(d));
        d->stats.dwVerticesProcessed += n;
        return SUCCEEDED(legacy_draw(d, pt, idx, np, d->batch, nv, d->vstart - lo)) &&
               SUCCEEDED(draw_done(d, d->batch, fvf, nv));
    }
    DWORD len = sizeof(D3DHAL_DP2COMMAND) + sizeof(D3DHAL_DP2STARTVERTEX) + (idx ? ni * sizeof(WORD) : 0);
    if (d->batch_drawn && (d->batch_fvf != fvf || (d->batch_n + nv) * size > BATCH_MAX || d->cmd_len + len > d->cmd_max))
        pipe_flush(d, NULL, 0, 0);
    if (d->cmd_len + len > d->cmd_max)
        return 0;
    DWORD at = d->batch_drawn ? d->batch_n : 0;
    d->batch_fvf = fvf;
    d->batch_drawn = 1;
    d->stats.dwVerticesProcessed += n;
    if (!d->same) {                     /* (or the flush above cleared it) */
        hal_draw_mark(d);
        d->same = 1;
        d->same_changes = all_changes();
    }
    struct { D3DHAL_DP2COMMAND c; D3DHAL_DP2STARTVERTEX s; } __attribute__((packed)) *c = (void *)(d->cmd + d->cmd_len);
    c->c.bCommand = op;
    c->c.bReserved = 0;
    c->c.wPrimitiveCount = (WORD)np;
    c->s.wVStart = (WORD)at;
    d->last_cmd = d->cmd_len;
    d->cmd_len += len;
    d->batch_n = at + nv;
    if (idx)
        renumber((WORD *)(c + 1), idx, ni, lo);
    copy_near(d->batch + at * size, v + lo * size, nv, size, near_far(d));
    return 1;
}

HRESULT pipe_draw(struct device *d, D3DPRIMITIVETYPE pt, struct vsrc *s, DWORD nv,
                  const WORD *idx, DWORD ni, DWORD flags)
{
    if (pt < D3DPT_POINTLIST || pt > D3DPT_TRIANGLEFAN)
        return DDERR_INVALIDPARAMS;
    if (nv > 65535)
        return DDERR_INVALIDPARAMS;
    if (targets_lost(d))
        return DDERR_SURFACELOST;
    d->same = 0;
    if (!d->drv->display && pipe_texture_unreadable(d)) {
        d->scene_failed = 1;
        return D3D_OK;
    }
    HRESULT hr = before_draw(d);
    if (FAILED(hr))
        return hr;
    d->stats.dwVerticesProcessed += nv;
    /* Windows 98 SE draws a program's transformed vertices by the indices
     * and does not look at how many it said there are */
    if (idx && !s->buffer && (s->fvf & D3DFVF_POSITION_MASK) == D3DFVF_XYZRHW)
        nv = 65536;
    int in_range = !idx || vertices_in_use(d, s, &nv, &idx, ni);
    if (!in_range && d->legacy)
        return ni ? DDERR_INVALIDPARAMS : D3D_OK;
    if ((s->fvf & D3DFVF_POSITION_MASK) == D3DFVF_XYZRHW) {
        if (s->codes) {
            if (!in_range)
                return ni ? DDERR_INVALIDPARAMS : D3D_OK;
            if (!pipe_tl_reserve(d, nv))
                return DDERR_OUTOFMEMORY;
            if (copy_coded(d, s, nv, idx, ni)) {
                vertices_have(d, s->diffuse != NULL, s->specular != NULL, s->ntex);
                return draw_tlv(d, pt, nv, idx, ni, 0);
            }
        }
        if (d->drv->display && !s->buffer && d->rs[D3DRENDERSTATE_CLIPPING] && nv) {
            if (!pipe_tl_reserve(d, nv))
                return DDERR_OUTOFMEMORY;
            if (!in_range)
                return ni ? DDERR_INVALIDPARAMS : D3D_OK;
            int clip = clip_tl(d, s, nv, idx, ni);
            if (clip < 0)
                return D3D_OK;
            if (clip) {
                geom_update(d);
                copy_tl(d, s, nv);
                vertices_have(d, s->diffuse != NULL, s->specular != NULL, s->ntex);
                d->tl_screen = 1;
                hr = draw_tlv(d, pt, nv, idx, ni, 0);
                d->tl_screen = 0;
                return hr;
            }
        }
        /* what goes to the batch is mended there (copy_near) */
        int far_ = 0, plain = s->pos_s == fvf_size(s->fvf) && (!d->drv->display || fvf_for_driver(d, s->fvf));
        int look = near_far(d) && !(plain && d->drv->batches && d->batch && nv <= BATCH_DRAW);
        for (DWORD i = 0; look && i < nv && !far_; i++)
            far_ = at_far(((const float *)(s->pos + i * s->pos_s))[2]);
        if (far_ || !plain) {
            /* strided, padded, or more than the driver takes: copy into our layout */
            if (!pipe_tl_reserve(d, nv))
                return DDERR_OUTOFMEMORY;
            copy_tl(d, s, nv);
            struct vsrc t;
            if (d->drv->display) {
                vertices_have(d, s->diffuse != NULL, s->specular != NULL, s->ntex);
                const void *v = vertices_out(d, nv);
                if (!v)
                    return DDERR_OUTOFMEMORY;
                vsrc_from_fvf(&t, d->vout_fvf, v, 0);
            } else if (d->cubes) {
                const void *v = cube_vertices(d, nv);
                if (!v)
                    return DDERR_OUTOFMEMORY;
                vsrc_from_fvf(&t, CUBE_FVF, v, 0);
            } else {
                vsrc_from_fvf(&t, TLV_FVF, d->tl, 0);
            }
            return draw_tl(d, pt, &t, nv, idx, ni);
        }
        return draw_tl(d, pt, s, nv, idx, ni);
    }
    /* untransformed */
    if (!in_range)
        return ni ? DDERR_INVALIDPARAMS : D3D_OK;
    if (!pipe_tl_reserve(d, nv))
        return DDERR_OUTOFMEMORY;
    geom_update(d);
    int light;
    if (d->ver == 7)
        light = d->rs[D3DRENDERSTATE_LIGHTING] != 0;
    else
        light = (s->fvf & D3DFVF_NORMAL) && !(flags & D3DDP_DONOTLIGHT);
    if (geom_draw(d, s, nv, light, flags & D3DDP_DONOTCLIP) && !(flags & D3DDP_DONOTCLIP))
        return D3D_OK;                              /* all outside one plane */
    if (d->cubes)
        geom_cubes(d, s, nv);
    if (flags & D3DDP_DONOTCLIP || !d->rs[D3DRENDERSTATE_CLIPPING])
        memset(d->clipc, 0, nv * sizeof *d->clipc);
    int all_ = (d->drv->caps.dwFVFCaps & D3DFVFCAPS_DONOTSTRIPELEMENTS) != 0;
    int sets = d->sets_given ? s->ntex : d->tss[1][D3DTSS_COLOROP] == D3DTOP_DISABLE ? 1 : 2;
    vertices_have(d, all_ || light || s->diffuse,
                  all_ || s->specular || d->rs[D3DRENDERSTATE_FOGENABLE] || (light && d->rs[D3DRENDERSTATE_SPECULARENABLE]),
                  all_ && !sets ? 1 : sets);
    return draw_tlv(d, pt, nv, idx, ni, 1);
}

HRESULT pipe_draw_processed(struct device *d, D3DPRIMITIVETYPE pt, DWORD nv, const WORD *idx, DWORD ni)
{
    if (targets_lost(d))
        return DDERR_SURFACELOST;
    HRESULT hr = before_draw(d);
    if (FAILED(hr))
        return hr;
    vertices_have(d, 1, 1, 1);          /* a D3DTLVERTEX, for one stage */
    return draw_tlv(d, pt, nv, idx, ni, 1);
}

/* Triangles of an execute buffer (D3DTRIANGLE, size bytes each) none of
 * whose vertices lies outside, for a display driver: as they are, with
 * their edge flags, like Windows 98 SE. 0: nothing is drawn,
 * pipe_draw_processed has to. */
int pipe_draw_triangles(struct device *d, DWORD nv, const BYTE *t, DWORD size, DWORD n)
{
    DWORD len = n * sizeof(D3DHAL_DP2INDEXEDTRIANGLELIST);
    if (!(d->drv->native || d->legacy) || d->kept.outside || !n || n > (CMD_MAX - 1024) / sizeof(D3DHAL_DP2INDEXEDTRIANGLELIST))
        return 0;
    for (const WORD *v = (const WORD *)t, *end = (const WORD *)(t + n * size); v < end; v = (const WORD *)((const BYTE *)v + size))
        if (v[0] >= nv || v[1] >= nv || v[2] >= nv)
            return 0;
    if (targets_lost(d) || FAILED(before_draw(d)))
        return 0;
    vertices_have(d, 1, 1, 1);
    route_tci(d, 1);
    const void *base = vertices_out(d, nv);
    if (base && d->legacy) {
        if (!legacy_triangles(d, t, size, n, base, nv, d->vstart))
            return 0;
        draw_done(d, base, d->vout_fvf, nv);
        return 1;
    }
    if (!base || (d->cmd_max - d->cmd_len < sizeof(D3DHAL_DP2COMMAND) + len && FAILED(pipe_flush(d, base, d->vout_fvf, nv))))
        return 0;
    D3DHAL_DP2COMMAND *c = begin_cmd(d, D3DDP2OP_INDEXEDTRIANGLELIST, (WORD)n, len);
    if (!c)
        return 0;
    WORD *o = (WORD *)(c + 1), first = (WORD)d->vstart;
    for (; n; n--, t += size, o += 4) {
        const WORD *v = (const WORD *)t;
        o[0] = (WORD)(v[0] + first);
        o[1] = (WORD)(v[1] + first);
        o[2] = (WORD)(v[2] + first);
        o[3] = v[3];
    }
    return SUCCEEDED(draw_done(d, base, d->vout_fvf, nv));
}
