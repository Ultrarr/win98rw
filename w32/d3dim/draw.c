/* D3DIM.DLL for win98rw: the drawing methods: DrawPrimitive and its
 * relatives, vertex buffers, Begin/Vertex/End.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma GCC optimize("O2")      /* the DLL is built for size, but every draw call comes through here */
#include "methods.h"

static HRESULT draw_fvf(struct device *d, D3DPRIMITIVETYPE pt, DWORD fvf, const void *v, DWORD nv,
                        const WORD *idx, DWORD ni, DWORD flags)
{
    if (!v || !nv)
        return nv ? DDERR_INVALIDPARAMS : D3D_OK;
    if (idx == NULL && ni)
        return DDERR_INVALIDPARAMS;
    if (pipe_draw_short(d, pt, fvf, v, nv, idx, ni, 0))
        return D3D_OK;
    struct vsrc *s = vsrc_at(d, fvf, v);
    if (!s)
        return DDERR_INVALIDPARAMS;
    return pipe_draw(d, pt, s, nv, idx, ni, flags);
}

HRESULT WINAPI d2_DrawPrimitive(IDirect3DDevice2 *This, D3DPRIMITIVETYPE pt, D3DVERTEXTYPE vt, void *v, DWORD n, DWORD flags)
{
    DWORD fvf = fvf_of_vt(vt);
    if (!fvf)
        return DDERR_INVALIDPARAMS;
    return draw_fvf(DEV(This), pt, fvf, v, n, NULL, 0, flags);
}

HRESULT WINAPI d2_DrawIndexedPrimitive(IDirect3DDevice2 *This, D3DPRIMITIVETYPE pt, D3DVERTEXTYPE vt, void *v,
                                       DWORD nv, WORD *idx, DWORD ni, DWORD flags)
{
    DWORD fvf = fvf_of_vt(vt);
    if (!fvf)
        return DDERR_INVALIDPARAMS;
    return draw_fvf(DEV(This), pt, fvf, v, nv, idx, ni, flags);
}

HRESULT WINAPI d_DrawPrimitive(void *This, D3DPRIMITIVETYPE pt, DWORD fvf, void *v, DWORD n, DWORD flags)
{
    return draw_fvf(DEV(This), pt, fvf, v, n, NULL, 0, flags);
}

HRESULT WINAPI d_DrawIndexedPrimitive(void *This, D3DPRIMITIVETYPE pt, DWORD fvf, void *v, DWORD nv,
                                      WORD *idx, DWORD ni, DWORD flags)
{
    return draw_fvf(DEV(This), pt, fvf, v, nv, idx, ni, flags);
}

HRESULT WINAPI d_DrawPrimitiveStrided(void *This, D3DPRIMITIVETYPE pt, DWORD fvf,
                                      D3DDRAWPRIMITIVESTRIDEDDATA *sd, DWORD nv, DWORD flags)
{
    struct vsrc s;
    if (!sd || !vsrc_from_strided(&s, fvf, sd))
        return DDERR_INVALIDPARAMS;
    return pipe_draw(DEV(This), pt, &s, nv, NULL, 0, flags);
}

HRESULT WINAPI d_DrawIndexedPrimitiveStrided(void *This, D3DPRIMITIVETYPE pt, DWORD fvf,
                                             D3DDRAWPRIMITIVESTRIDEDDATA *sd, DWORD nv, WORD *idx, DWORD ni, DWORD flags)
{
    struct vsrc s;
    if (!sd || !idx || !vsrc_from_strided(&s, fvf, sd))
        return DDERR_INVALIDPARAMS;
    return pipe_draw(DEV(This), pt, &s, nv, idx, ni, flags);
}

static HRESULT draw_vb(struct device *d, D3DPRIMITIVETYPE pt, void *vbi, DWORD start, DWORD nv,
                       const WORD *idx, DWORD ni, DWORD flags)
{
    struct vbuf *b = vb_from(vbi);
    if (!b || start + nv > b->desc.dwNumVertices)
        return DDERR_INVALIDPARAMS;
    if (b->locked)
        return D3DERR_VERTEXBUFFERLOCKED;
    if (!b->codes && pipe_draw_short(d, pt, b->desc.dwFVF, b->data + start * b->stride, nv, idx, ni, 1))
        return D3D_OK;
    struct vsrc *s = vsrc_at(d, b->desc.dwFVF, b->data + start * b->stride);
    s->buffer = 1;
    s->codes = b->codes ? b->codes + start : NULL;
    return pipe_draw(d, pt, s, nv, idx, ni, flags);
}

HRESULT WINAPI d_DrawPrimitiveVB(void *This, D3DPRIMITIVETYPE pt, void *vb, DWORD start, DWORD nv, DWORD flags)
{
    return draw_vb(DEV(This), pt, vb, start, nv, NULL, 0, flags);
}

HRESULT WINAPI d3_DrawIndexedPrimitiveVB(IDirect3DDevice3 *This, D3DPRIMITIVETYPE pt, IDirect3DVertexBuffer *vb,
                                         WORD *idx, DWORD ni, DWORD flags)
{
    struct vbuf *b = vb_from(vb);
    if (!b || !idx)
        return DDERR_INVALIDPARAMS;
    return draw_vb(DEV(This), pt, vb, 0, b->desc.dwNumVertices, idx, ni, flags);
}

HRESULT WINAPI d7_DrawIndexedPrimitiveVB(IDirect3DDevice7 *This, D3DPRIMITIVETYPE pt, IDirect3DVertexBuffer7 *vb,
                                         DWORD start, DWORD nv, WORD *idx, DWORD ni, DWORD flags)
{
    if (!idx)
        return DDERR_INVALIDPARAMS;
    return draw_vb(DEV(This), pt, vb, start, nv, idx, ni, flags);
}

HRESULT WINAPI d_ComputeSphereVisibility(void *This, D3DVECTOR *c, D3DVALUE *r, DWORD n, DWORD flags, DWORD *res)
{
    struct device *d = DEV(This);
    if (!c || !r || !res)
        return DDERR_INVALIDPARAMS;
    geom_update(d);
    /* each sphere against the six planes of the clip volume, in clip space */
    const float (*m)[4] = (const float (*)[4])&d->m_clip;
    /* the radius in clip space, from the length of the first column */
    float sx = sqrtf_(m[0][0] * m[0][0] + m[1][0] * m[1][0] + m[2][0] * m[2][0]);
    float sw = sqrtf_(m[0][3] * m[0][3] + m[1][3] * m[1][3] + m[2][3] * m[2][3]);
    for (DWORD i = 0; i < n; i++) {
        float x = c[i].x, y = c[i].y, z = c[i].z;
        float cx = ROW(m, x, y, z, 0), cy = ROW(m, x, y, z, 1), cz = ROW(m, x, y, z, 2), cw = ROW(m, x, y, z, 3);
        float rr = r[i] * (sx + sw);
        DWORD f = 0, all = 0;
        float dist[6] = { cw + cx, cw - cx, cw - cy, cw + cy, cz, cw - cz };
        static const DWORD bit[6] = { D3DCLIP_LEFT, D3DCLIP_RIGHT, D3DCLIP_TOP, D3DCLIP_BOTTOM, D3DCLIP_FRONT, D3DCLIP_BACK };
        for (int k = 0; k < 6; k++) {
            if (dist[k] < rr)
                f |= bit[k];
            if (dist[k] < -rr)
                all |= bit[k] << 12;
        }
        res[i] = f | all;
    }
    return D3D_OK;
}

/* ------------------------------------------------- Begin/Vertex/End */

static HRESULT begin(struct device *d, D3DPRIMITIVETYPE pt, DWORD fvf, int indexed, void *v, DWORD nv)
{
    if (d->beg_active)
        return D3DERR_INBEGIN;
    DWORD vs = fvf_size(fvf);
    if (!vs)
        return DDERR_INVALIDPARAMS;
    if (indexed) {
        if (nv > 0xFFFFFFFFu / vs)
            return DDERR_OUTOFMEMORY;
        DWORD size = vs * nv;
        if (size > d->beg_maxv) {
            mem_free(d->beg_v);
            d->beg_v = mem_alloc(size);
            d->beg_maxv = d->beg_v ? size : 0;
        }
        if (!d->beg_v && size)
            return DDERR_OUTOFMEMORY;
        memcpy(d->beg_v, v, size);
    }
    /* only now: after a failure there is nothing to End */
    d->beg_active = 1;
    d->beg_indexed = indexed;
    d->beg_pt = pt;
    d->beg_fvf = fvf;
    d->beg_nv = indexed ? nv : 0;
    d->beg_ni = 0;
    return D3D_OK;
}

HRESULT WINAPI d2_Begin(IDirect3DDevice2 *This, D3DPRIMITIVETYPE pt, D3DVERTEXTYPE vt, DWORD flags)
{
    return begin(DEV(This), pt, fvf_of_vt(vt), 0, NULL, 0);
}

HRESULT WINAPI d3_Begin(IDirect3DDevice3 *This, D3DPRIMITIVETYPE pt, DWORD fvf, DWORD flags)
{
    return begin(DEV(This), pt, fvf, 0, NULL, 0);
}

HRESULT WINAPI d2_BeginIndexed(IDirect3DDevice2 *This, D3DPRIMITIVETYPE pt, D3DVERTEXTYPE vt, void *v, DWORD nv, DWORD flags)
{
    if (!v)
        return DDERR_INVALIDPARAMS;
    return begin(DEV(This), pt, fvf_of_vt(vt), 1, v, nv);
}

HRESULT WINAPI d3_BeginIndexed(IDirect3DDevice3 *This, D3DPRIMITIVETYPE pt, DWORD fvf, void *v, DWORD nv, DWORD flags)
{
    if (!v)
        return DDERR_INVALIDPARAMS;
    return begin(DEV(This), pt, fvf, 1, v, nv);
}

HRESULT WINAPI d_Vertex(void *This, void *v)
{
    struct device *d = DEV(This);
    if (!d->beg_active || d->beg_indexed)
        return D3DERR_NOTINBEGIN;
    DWORD vs = fvf_size(d->beg_fvf);
    if ((d->beg_nv + 1) * vs > d->beg_maxv) {
        DWORD m = d->beg_maxv ? d->beg_maxv * 2 : vs * 64;
        BYTE *n = mem_grow(d->beg_v, d->beg_nv * vs, m);
        if (!n)
            return DDERR_OUTOFMEMORY;
        d->beg_v = n;
        d->beg_maxv = m;
    }
    memcpy(d->beg_v + d->beg_nv * vs, v, vs);
    d->beg_nv++;
    return D3D_OK;
}

HRESULT WINAPI d_Index(void *This, WORD i)
{
    struct device *d = DEV(This);
    if (!d->beg_active || !d->beg_indexed)
        return D3DERR_NOTINBEGIN;
    if (d->beg_ni + 1 > d->beg_maxi) {
        DWORD m = d->beg_maxi ? d->beg_maxi * 2 : 256;
        WORD *n = mem_grow(d->beg_i, d->beg_ni * 2, m * 2);
        if (!n)
            return DDERR_OUTOFMEMORY;
        d->beg_i = n;
        d->beg_maxi = m;
    }
    d->beg_i[d->beg_ni++] = i;
    return D3D_OK;
}

HRESULT WINAPI d_End(void *This, DWORD flags)
{
    struct device *d = DEV(This);
    if (!d->beg_active)
        return D3DERR_NOTINBEGIN;
    d->beg_active = 0;
    if (!d->beg_nv)
        return D3D_OK;
    return draw_fvf(d, d->beg_pt, d->beg_fvf, d->beg_v, d->beg_nv, d->beg_indexed ? d->beg_i : NULL,
                    d->beg_indexed ? d->beg_ni : 0, flags);
}
