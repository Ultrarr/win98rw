/* D3D8/D3D9 core: the draw calls: where their vertices and indices are, and the
 * fixed function path through the back end's IDirect3DDevice7. shade.c has the
 * vertex shader path.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma GCC optimize("O2")      /* the DLL is built for size, but every draw call comes through here */
#include "core.h"

static DWORD prim_vertices(DWORD pt, DWORD n)
{
    switch (pt) {
    case 1: return n;                   /* points */
    case 2: return n * 2;               /* line list */
    case 3: return n ? n + 1 : 0;       /* line strip */
    case 4: return n * 3;               /* triangle list */
    case 5: case 6: return n ? n + 2 : 0;
    }
    return 0;
}

int grow(void **p, DWORD *max, DWORD n, DWORD size, DWORD used)
{
    if (n <= *max)
        return 1;
    DWORD m = n + n / 2 + 64;
    void *q = mem_alloc_raw(m * size);
    if (!q)
        return 0;
    memcpy(q, *p, used * size);
    mem_free(*p);
    *p = q;
    *max = m;
    return 1;
}

/* the declaration of the vertices the next draw reads, NULL without one */
static const struct dc_decl *cur_decl(struct dc_dev *d)
{
    if (d->st.vs && d->st.vs->decl)
        return d->st.vs->decl;          /* D3D8: the shader's own declaration */
    if (d->st.decl)
        return d->st.decl;
    if (!d->st.fvf)
        return NULL;
    if (d->fvf_decl.fvf != d->st.fvf && !decl_from_fvf(&d->fvf_decl, d->st.fvf))
        return NULL;
    return &d->fvf_decl;
}

/* where n vertices from first on are. 0: not all inside their buffers */
static int gather(struct dc_dev *d, const struct dc_decl *dl, struct src *s, const void *up, DWORD up_stride,
                  DWORD first, DWORD n)
{
    if (up) {
        for (int i = 0; i < dl->n; i++)
            if (dl->e[i].stream)
                return 0;
        s->base[0] = up;
        s->stride[0] = up_stride;
        return 1;
    }
    /* the last byte any element of the last vertex needs, by stream */
    DWORD end[DC_STREAMS], seen = 0;
    if (dl->fvf) {
        seen = 1;
        end[0] = dl->size;
    } else {
        for (int i = 0; i < dl->n; i++) {
            const struct dc_elem *e = &dl->e[i];
            DWORD k = e->stream, to = e->offset + (DWORD)decl_size(e->type);
            if (k >= DC_STREAMS)
                return 0;
            if (!(seen & (1u << k)) || to > end[k])
                end[k] = to;
            seen |= 1u << k;
        }
    }
    for (int k = 0; seen; k++, seen >>= 1) {
        if (!(seen & 1))
            continue;
        const struct dc_res *r = d->st.vb[k] ? d->ops->res_of(d->st.vb[k]) : NULL;
        if (!r || !r->mem)
            return 0;
        DWORD off = d->st.soffset[k], stride = d->st.stride[k];
        if (n && (first + n - 1) * stride + end[k] > (r->size > off ? r->size - off : 0))
            return 0;
        s->base[k] = r->mem + off;
        s->stride[k] = stride;
    }
    return 1;
}

static const struct dc_elem *elem_of(const struct dc_decl *dl, const struct dc_elem *like)
{
    for (int i = 0; i < dl->n; i++)
        if (dl->e[i].usage == like->usage && dl->e[i].index == like->index)
            return &dl->e[i];
    return NULL;
}

/* the declaration's vertices in its fixed function FVF, packed */
static const BYTE *convert(struct dc_dev *d, const struct dc_decl *dl, const struct src *s, DWORD first, DWORD n,
                           DWORD *stride)
{
    DWORD fvf = dl->fvf_mask, sz = fvf_stride(fvf);
    *stride = sz;
    if (!grow((void **)&d->conv, &d->conv_max, n * sz, 1, 0))
        return NULL;
    memset(d->conv, 0, n * sz);
    struct dc_decl t;
    t.ref = 0;
    decl_from_fvf(&t, fvf);
    for (int j = 0; j < t.n; j++) {
        const struct dc_elem *te = &t.e[j], *se = elem_of(dl, te);
        if (!se)
            continue;
        DWORD step = s->stride[se->stream];
        const BYTE *from = s->base[se->stream] + first * step + se->offset;
        BYTE *to = d->conv + te->offset;
        DWORD size = (DWORD)decl_size(te->type);
        for (DWORD v = 0; v < n; v++, from += step, to += sz) {
            float f[4];
            if (se->type == te->type) {
                memcpy(to, from, size);
                continue;
            }
            decl_read(se, from, f);
            if (te->type == DT_D3DCOLOR) {
                DWORD c = to_color(f);
                memcpy(to, &c, 4);
            } else if (te->type == DT_UBYTE4) {
                for (int k = 0; k < 4; k++)
                    to[k] = (BYTE)(int)f[k];
            } else {
                memcpy(to, f, size);
            }
        }
    }
    return d->conv;
}

/* 16-bit indices relative to the first vertex of the range; those outside of
 * it become its first. The program's own do when there is nothing to change. */
static const WORD *rebase(struct dc_dev *d, const void *idx, int idx32, DWORD ni, DWORD minv, DWORD nv)
{
    if (!idx32 && !minv && nv <= 0x8000) {
        /* two at a time: from the last vertex with the high bit set, that
         * bit is left when the index is no larger; larger than 7FFFh it
         * shows by itself */
        const DWORD *from = idx, last = ((nv - 1) | 0x8000) * 0x10001;
        DWORD in = ~0u, odd = ni & 1 ? ((const WORD *)idx)[ni - 1] : 0;
        for (DWORD i = 0; i < ni / 2; i++)
            in &= (last - from[i]) & ~from[i];
        in &= (last - odd) & ~odd;
        if ((in & 0x80008000) == 0x80008000)
            return idx;
    }
    if (!grow((void **)&d->idx, &d->idx_max, ni + 1, 2, 0))
        return NULL;
    WORD *to = d->idx;
    if (idx32) {
        const DWORD *from = idx;
        for (DWORD i = 0; i < ni; i++) {
            DWORD v = from[i] - minv;
            to[i] = (WORD)(v < nv ? v : 0);
        }
    } else {
        const WORD *from = idx;
        for (DWORD i = 0; i < ni; i++) {
            DWORD v = from[i] - minv;
            to[i] = (WORD)(v < nv ? v : 0);
        }
    }
    return to;
}

static HRESULT draw_range(struct dc_dev *d, DWORD pt, DWORD first, DWORD nv, const WORD *idx, DWORD ni,
                          const void *up, DWORD up_stride)
{
    const struct dc_decl *dl = cur_decl(d);
    struct src s;
    if (!dl || !dl->n || !gather(d, dl, &s, up, up_stride, first, nv))
        return DC_INVALIDCALL;
    sync(d, CH_ALL);
    if (d->st.vs)
        return draw_shader(d, dl, &s, pt, first, nv, idx, ni);
    /* fixed function: everything goes to the DX7 device */
    if (dl->fvf)
        return be_draw(d->be, pt, dl->fvf, s.base[0] + first * s.stride[0], s.stride[0], s.stride[0] == dl->size,
                       nv, idx, ni);
    if (!(dl->fvf_mask & 0x400E))
        return DC_INVALIDCALL;          /* no position */
    DWORD stride;
    const BYTE *v = convert(d, dl, &s, first, nv, &stride);
    return v ? be_draw(d->be, pt, dl->fvf_mask, v, stride, 1, nv, idx, ni) : DC_OUTOFMEMORY;
}

/* non-indexed draws of more than 65535 vertices go in pieces */
static HRESULT draw_plain(struct dc_dev *d, DWORD pt, DWORD start, DWORD count, const void *up, DWORD up_stride)
{
    if (pt < 1 || pt > 6)
        return DC_INVALIDCALL;
    if (!count)
        return DC_OK;
    DWORD nv = prim_vertices(pt, count);
    if (nv <= 65535 || pt == 6)
        return nv > 65535 ? DC_INVALIDCALL : draw_range(d, pt, start, nv, NULL, 0, up, up_stride);
    /* lists in whole primitives, strips with overlap (an even number, to keep the winding) */
    DWORD chunk = 60000;
    DWORD overlap = pt == 3 ? 1 : pt == 5 ? 2 : 0;
    DWORD pos = 0;
    HRESULT hr = DC_OK;
    while (pos + overlap < nv && SUCCEEDED(hr)) {
        DWORD n = nv - pos < chunk ? nv - pos : chunk;
        hr = draw_range(d, pt, start + pos, n, NULL, 0, up, up_stride);
        pos += n - overlap;
    }
    return hr;
}

HRESULT dc_draw(struct dc_dev *d, DWORD pt, DWORD start, DWORD count)
{
    if (!d->in_scene)
        return DC_INVALIDCALL;
    return draw_plain(d, pt, start, count, NULL, 0);
}

HRESULT dc_draw_up(struct dc_dev *d, DWORD pt, DWORD count, const void *v, DWORD stride)
{
    if (!d->in_scene || !v || !stride)
        return DC_INVALIDCALL;
    return draw_plain(d, pt, 0, count, v, stride);
}

static HRESULT draw_idx(struct dc_dev *d, DWORD pt, int base, DWORD minv, DWORD nv, DWORD count, const void *idx,
                        int idx32, const void *up, DWORD up_stride)
{
    if (pt < 1 || pt > 6)
        return DC_INVALIDCALL;
    if (!count || !nv)
        return DC_OK;
    if (nv > 65535)
        return DC_INVALIDCALL;
    DWORD ni = prim_vertices(pt, count);
    const WORD *ix = rebase(d, idx, idx32, ni, minv, nv);
    if (!ix)
        return DC_OUTOFMEMORY;
    long first = (long)base + (long)minv;
    if (first < 0)
        return DC_INVALIDCALL;
    return draw_range(d, pt, (DWORD)first, nv, ix, ni, up, up_stride);
}

HRESULT dc_draw_indexed(struct dc_dev *d, DWORD pt, int base, DWORD minv, DWORD nv, DWORD start, DWORD count)
{
    if (!d->in_scene)
        return DC_INVALIDCALL;
    if (d->ver == 8 && (!d->st.ib || !d->st.vb[0]))
        return DC_OK;                   /* as on Windows: nothing to draw, and no error */
    if (!d->st.ib)
        return DC_INVALIDCALL;
    struct dc_res *r = d->ops->res_of(d->st.ib);
    if (!r || !r->mem)
        return DC_INVALIDCALL;
    int idx32 = r->fmt == FMT_INDEX32;
    DWORD isz = idx32 ? 4 : 2;
    if ((start + prim_vertices(pt, count)) * isz > r->size)
        return DC_INVALIDCALL;
    return draw_idx(d, pt, base, minv, nv, count, r->mem + start * isz, idx32, NULL, 0);
}

HRESULT dc_draw_indexed_up(struct dc_dev *d, DWORD pt, DWORD minv, DWORD nv, DWORD count, const void *idx,
                           int idx32, const void *v, DWORD stride)
{
    if (d->in_scene && !count)
        return DC_OK;
    if (!d->in_scene || !idx || !v || !stride)
        return DC_INVALIDCALL;
    return draw_idx(d, pt, 0, minv, nv, count, idx, idx32, v, stride);
}

/* ProcessVertices: through the shader (projected, not clipped) or the DX7
 * pipeline, into a vertex buffer with XYZRHW vertices */
HRESULT dc_process(struct dc_dev *d, DWORD src_start, DWORD dst_index, DWORD n, struct dc_res *dst, DWORD dst_fvf)
{
    const struct dc_decl *dl = cur_decl(d);
    if (!dl || !dst || !dst->mem || !n)
        return n ? DC_INVALIDCALL : DC_OK;
    if (!dst_fvf)
        dst_fvf = dst->fvf;
    DWORD ds = fvf_stride(dst_fvf);
    if ((dst_fvf & 0x400E) != 0x004 || !ds || (dst_index + n) * ds > dst->size || n > 65535)
        return DC_INVALIDCALL;
    struct src s;
    if (!gather(d, dl, &s, NULL, 0, src_start, n))
        return DC_INVALIDCALL;
    BYTE *out = dst->mem + dst_index * ds;
    if (d->st.vs)
        return process_shader(d, dl, &s, src_start, n, dst_fvf, out);
    sync(d, CH_ALL);
    const BYTE *v;
    DWORD stride;
    if (dl->fvf) {
        stride = s.stride[0];
        v = s.base[0] + src_start * stride;
    } else if ((v = convert(d, dl, &s, src_start, n, &stride)) == NULL) {
        return DC_OUTOFMEMORY;
    }
    return be_process(d->be, dl->fvf ? dl->fvf : dl->fvf_mask, v, stride, n, dst_fvf, out, ds,
                      d->st.rs[RS_LIGHTING] != 0);
}
