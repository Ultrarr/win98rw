/* D3DIM.DLL for win98rw: vertex buffers (Direct3D 6 and 7) and
 * ProcessVertices.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma GCC optimize("O2")      /* the DLL is built for size, but ProcessVertices goes through every vertex */
#include "d3di.h"

const IDirect3DVertexBuffer7Vtbl vb7_vt;
const IDirect3DVertexBufferVtbl vb1_vt;

struct vbuf *vb_from(void *iface)
{
    if (!iface)
        return NULL;
    const void *vt = *(const void **)iface;
    if (vt == &vb7_vt) return CONTAINING_RECORD(iface, struct vbuf, i7);
    if (vt == &vb1_vt) return CONTAINING_RECORD(iface, struct vbuf, i1);
    return NULL;
}

HRESULT vb_create(struct d3d *d3d, int ver, const D3DVERTEXBUFFERDESC *desc, DWORD flags, void **out)
{
    DWORD stride = fvf_size(desc->dwFVF);
    if (!stride || !desc->dwNumVertices || desc->dwNumVertices > 65536 || (desc->dwCaps & D3DVBCAPS_OPTIMIZED))
        return DDERR_INVALIDPARAMS;
    struct vbuf *b = mem_alloc(sizeof *b);
    if (!b)
        return DDERR_OUTOFMEMORY;
    b->data = mem_alloc(stride * desc->dwNumVertices);
    if (!b->data) {
        mem_free(b);
        return DDERR_OUTOFMEMORY;
    }
    b->i7.lpVtbl = (IDirect3DVertexBuffer7Vtbl *)&vb7_vt;
    b->i1.lpVtbl = (IDirect3DVertexBufferVtbl *)&vb1_vt;
    b->ref = 1;
    b->ver = ver;
    b->desc = *desc;
    b->desc.dwSize = sizeof b->desc;
    b->stride = stride;
    *out = ver == 7 ? (void *)&b->i7 : (void *)&b->i1;
    return D3D_OK;
}

static HRESULT WINAPI vb_QueryInterface(void *This, REFIID riid, void **out)
{
    struct vbuf *b = vb_from(This);
    *out = NULL;
    if (IsEqualGUID(riid, &IID_IUnknown) || IsEqualGUID(riid, b->ver == 7 ? &IID_IDirect3DVertexBuffer7 : &IID_IDirect3DVertexBuffer)) {
        b->ref++;
        *out = This;
        return S_OK;
    }
    return E_NOINTERFACE;
}

static ULONG WINAPI vb_AddRef(void *This) { return (ULONG)++vb_from(This)->ref; }

static ULONG WINAPI vb_Release(void *This)
{
    struct vbuf *b = vb_from(This);
    if (b->ref <= 0)
        return 0;
    ULONG r = (ULONG)--b->ref;
    if (!r) {
        mem_free(b->codes);
        mem_free(b->data);
        mem_free(b);
    }
    return r;
}

static HRESULT WINAPI vb_Lock(void *This, DWORD flags, void **data, DWORD *size)
{
    struct vbuf *b = vb_from(This);
    if (!data)
        return DDERR_INVALIDPARAMS;
    if (b->desc.dwCaps & D3DVBCAPS_OPTIMIZED)
        return D3DERR_VERTEXBUFFEROPTIMIZED;
    b->locked++;
    *data = b->data;
    if (size)
        *size = b->stride * b->desc.dwNumVertices;
    return D3D_OK;
}

static HRESULT WINAPI vb_Unlock(void *This)
{
    struct vbuf *b = vb_from(This);
    if (b->locked)                      /* not locked: nothing to do (our choice) */
        b->locked--;
    return D3D_OK;
}

/* our transformed vertex into a vertex of the buffer's format */
static inline void tlv_store(BYTE *to, DWORD fvf, const struct tlv *t)
{
    typedef DWORD __attribute__((may_alias)) word;
    const word *s = (const word *)t, one = 0x3F800000;
    word *o = (word *)to;
    o[0] = s[0]; o[1] = s[1]; o[2] = s[2]; o[3] = s[3];
    o += 4;
    if (fvf & D3DFVF_DIFFUSE)
        *o++ = t->diffuse;
    if (fvf & D3DFVF_SPECULAR)
        *o++ = t->specular;
    s = (const word *)&t->u0;
    for (int i = 0, n = fvf_tex_count(fvf); i < n; i++, s += 2) {
        int dim = fvf_tex_dim(fvf, i);
        *o++ = i < 2 ? s[0] : 0;
        if (dim > 1)
            *o++ = i < 2 ? s[1] : 0;
        if (dim > 2)
            *o++ = 0;
        if (dim > 3)
            *o++ = one;
    }
}

/* As Windows 98 SE (D3DPROBE, "process"): with D3DVOP_CLIP a vertex outside
 * the clip volume stays in clip space, moved to 0 <= x, y <= w, and the
 * buffer remembers which ones these are, also when the program writes over
 * them. Without it, or in a D3DVBCAPS_DONOTCLIP buffer, every vertex is
 * brought to the screen. */
static HRESULT process(struct vbuf *dst, DWORD op, DWORD di, DWORD n, const struct vsrc *src, DWORD si,
                       struct device *d, DWORD flags)
{
    if ((dst->desc.dwFVF & D3DFVF_POSITION_MASK) != D3DFVF_XYZRHW)
        return DDERR_INVALIDPARAMS;
    if (!d || di + n > dst->desc.dwNumVertices)
        return DDERR_INVALIDPARAMS;
    geom_update(d);
    int clip = (op & D3DVOP_CLIP) && !(dst->desc.dwCaps & D3DVBCAPS_DONOTCLIP);
    if (clip && !dst->codes && !(dst->codes = mem_alloc(dst->desc.dwNumVertices * sizeof *dst->codes)))
        return DDERR_OUTOFMEMORY;
    int fog = d->rs[D3DRENDERSTATE_FOGENABLE] && d->rs[D3DRENDERSTATE_FOGVERTEXMODE] != D3DFOG_NONE;
    int light = (op & D3DVOP_LIGHT) && (src->fvf & D3DFVF_NORMAL) && d->rs[D3DRENDERSTATE_LIGHTING];
    int white = !light && !(src->fvf & D3DFVF_DIFFUSE), black = !light && !fog && !(src->fvf & D3DFVF_SPECULAR);
    /* in parts that stay in the processor's cache */
    for (DWORD done = 0, part; done < n; done += part) {
        part = n - done < 64 ? n - done : 64;
        if (!pipe_tl_reserve(d, part))
            return DDERR_OUTOFMEMORY;
        geom_process(d, src, si + done, part, d->tl, d->clipc, light);
        BYTE *to = dst->data + (di + done) * dst->stride;
        for (DWORD i = 0; i < part; i++, to += dst->stride) {
            struct tlv *t = &d->tl[i];
            WORD code = d->clipc[i];
            if (white)
                t->diffuse = 0xFFFFFFFF;
            if (black)
                t->specular = 0;
            if (code && clip) {
                t->x = (t->x + t->rhw) / 2;
                t->y = (t->y + t->rhw) / 2;
            } else if (code) {
                geom_to_screen(d, t);
                code = 0;
            }
            if (dst->codes)
                dst->codes[di + done + i] = code;
            tlv_store(to, dst->desc.dwFVF, t);
        }
    }
    return D3D_OK;
}

static HRESULT WINAPI vb_ProcessVertices(void *This, DWORD op, DWORD di, DWORD n, void *src_iface, DWORD si,
                                         void *dev, DWORD flags)
{
    struct vbuf *b = vb_from(This), *s = vb_from(src_iface);
    if (!s || si + n > s->desc.dwNumVertices)
        return DDERR_INVALIDPARAMS;
    struct vsrc vs;
    vsrc_from_fvf(&vs, s->desc.dwFVF, s->data, s->stride);
    return process(b, op, di, n, &vs, si, dev_from(dev), flags);
}

static HRESULT WINAPI vb_ProcessVerticesStrided(IDirect3DVertexBuffer7 *This, DWORD op, DWORD di, DWORD n,
                                                D3DDRAWPRIMITIVESTRIDEDDATA *sd, DWORD fvf, IDirect3DDevice7 *dev, DWORD flags)
{
    if (!sd)
        return DDERR_INVALIDPARAMS;
    struct vsrc vs;
    vsrc_from_strided(&vs, fvf, sd);
    return process(vb_from(This), op, di, n, &vs, 0, dev_from(dev), flags);
}

/* dwSize is neither read nor written here, nor read by CreateVertexBuffer;
 * the caps are those asked for (DDRULES, buffers) */
static HRESULT WINAPI vb_GetVertexBufferDesc(void *This, D3DVERTEXBUFFERDESC *d)
{
    struct vbuf *b = vb_from(This);
    if (!d)
        return DDERR_INVALIDPARAMS;
    d->dwCaps = b->desc.dwCaps;
    d->dwFVF = b->desc.dwFVF;
    d->dwNumVertices = b->desc.dwNumVertices;
    return D3D_OK;
}

static HRESULT WINAPI vb_Optimize(void *This, void *dev, DWORD flags)
{
    vb_from(This)->desc.dwCaps |= D3DVBCAPS_OPTIMIZED;
    return D3D_OK;
}

#define VB_COMMON .QueryInterface = (void *)vb_QueryInterface, .AddRef = (void *)vb_AddRef, .Release = (void *)vb_Release, \
    .Lock = (void *)vb_Lock, .Unlock = (void *)vb_Unlock, .ProcessVertices = (void *)vb_ProcessVertices, \
    .GetVertexBufferDesc = (void *)vb_GetVertexBufferDesc, .Optimize = (void *)vb_Optimize
const IDirect3DVertexBuffer7Vtbl vb7_vt = { VB_COMMON, .ProcessVerticesStrided = vb_ProcessVerticesStrided };
const IDirect3DVertexBufferVtbl vb1_vt = { VB_COMMON };
