/* D3DIM.DLL for win98rw: execute buffers (Direct3D 1, DirectX 3).
 *
 * An execute buffer holds vertices (D3DVERTEX, D3DLVERTEX or D3DTLVERTEX,
 * 32 bytes each) and a list of instructions (D3DINSTRUCTION followed by
 * wCount records of bSize bytes). Execute runs them: PROCESSVERTICES puts
 * vertices through the geometry pipeline into a transformed vertex array,
 * TRIANGLE/LINE/POINT draw from that array, the STATE* and MATRIX*
 * instructions change the device, BRANCHFORWARD tests the clip status.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "d3di.h"

const IDirect3DExecuteBufferVtbl exe_vt;
#define EB(i) CONTAINING_RECORD(i, struct exebuf, iface)

HRESULT exe_create(struct device *d, D3DEXECUTEBUFFERDESC *desc, IDirect3DExecuteBuffer **out)
{
    if (desc->dwSize != sizeof *desc || !(desc->dwFlags & D3DDEB_BUFSIZE) || !desc->dwBufferSize)
        return DDERR_INVALIDPARAMS;
    struct exebuf *e = mem_alloc(sizeof *e);
    if (!e)
        return DDERR_OUTOFMEMORY;
    e->desc = *desc;
    if (desc->dwFlags & D3DDEB_LPDATA && desc->lpData)
        e->mem = desc->lpData;                  /* the program's memory */
    else {
        e->mem = mem_alloc(desc->dwBufferSize);
        if (!e->mem) {
            mem_free(e);
            return DDERR_OUTOFMEMORY;
        }
        e->desc.lpData = NULL;
    }
    e->desc.dwFlags |= D3DDEB_CAPS;
    e->desc.dwCaps = D3DDEBCAPS_SYSTEMMEMORY;
    e->iface.lpVtbl = (IDirect3DExecuteBufferVtbl *)&exe_vt;
    e->ref = 1;
    e->dev = d;
    e->data.dwSize = sizeof e->data;
    *out = &e->iface;
    return D3D_OK;
}

static HRESULT WINAPI e_QueryInterface(IDirect3DExecuteBuffer *This, REFIID riid, void **out)
{
    *out = NULL;
    if (!IsEqualGUID(riid, &IID_IUnknown) && !IsEqualGUID(riid, &IID_IDirect3DExecuteBuffer))
        return E_NOINTERFACE;
    EB(This)->ref++;
    *out = This;
    return S_OK;
}

static ULONG WINAPI e_AddRef(IDirect3DExecuteBuffer *This) { return (ULONG)++EB(This)->ref; }

static ULONG WINAPI e_Release(IDirect3DExecuteBuffer *This)
{
    struct exebuf *e = EB(This);
    if (e->ref <= 0)
        return 0;
    ULONG r = (ULONG)--e->ref;
    if (!r) {
        if (!e->desc.lpData)
            mem_free(e->mem);
        mem_free(e);
    }
    return r;
}

static HRESULT WINAPI e_Initialize(IDirect3DExecuteBuffer *This, IDirect3DDevice *d, D3DEXECUTEBUFFERDESC *desc)
{
    return D3D_OK;
}

static HRESULT WINAPI e_Lock(IDirect3DExecuteBuffer *This, D3DEXECUTEBUFFERDESC *desc)
{
    struct exebuf *e = EB(This);
    if (!desc || desc->dwSize != sizeof *desc)
        return DDERR_INVALIDPARAMS;
    if (e->locked)
        return D3DERR_EXECUTE_LOCKED;
    e->locked = 1;
    DWORD size = desc->dwSize;
    *desc = e->desc;
    desc->dwSize = size;
    desc->dwFlags |= D3DDEB_LPDATA;
    desc->lpData = e->mem;
    return D3D_OK;
}

static HRESULT WINAPI e_Unlock(IDirect3DExecuteBuffer *This)
{
    struct exebuf *e = EB(This);
    if (!e->locked)
        return D3DERR_EXECUTE_NOT_LOCKED;
    e->locked = 0;
    return D3D_OK;
}

static HRESULT WINAPI e_SetExecuteData(IDirect3DExecuteBuffer *This, D3DEXECUTEDATA *d)
{
    struct exebuf *e = EB(This);
    if (!d || d->dwSize != sizeof *d)
        return DDERR_INVALIDPARAMS;
    if (d->dwVertexOffset + d->dwVertexCount * 32 > e->desc.dwBufferSize ||
        d->dwInstructionOffset + d->dwInstructionLength > e->desc.dwBufferSize)
        return DDERR_INVALIDPARAMS;
    e->data = *d;
    return D3D_OK;
}

static HRESULT WINAPI e_GetExecuteData(IDirect3DExecuteBuffer *This, D3DEXECUTEDATA *d)
{
    struct exebuf *e = EB(This);
    if (!d || d->dwSize != sizeof *d)
        return DDERR_INVALIDPARAMS;
    if (e->locked)
        return D3DERR_EXECUTE_LOCKED;
    *d = e->data;
    return D3D_OK;
}

static HRESULT WINAPI e_Validate(IDirect3DExecuteBuffer *This, DWORD *off, LPD3DVALIDATECALLBACK cb, void *ctx, DWORD r)
{
    return DDERR_UNSUPPORTED;
}

static HRESULT WINAPI e_Optimize(IDirect3DExecuteBuffer *This, DWORD x) { return DDERR_UNSUPPORTED; }

const IDirect3DExecuteBufferVtbl exe_vt = {
    e_QueryInterface, e_AddRef, e_Release, e_Initialize, e_Lock, e_Unlock, e_SetExecuteData,
    e_GetExecuteData, e_Validate, e_Optimize,
};

/* ------------------------------------------------------------- Execute */

static void process(struct device *d, const BYTE *verts, DWORD nverts, const D3DPROCESSVERTICES *pv,
                    DWORD *ntl, D3DSTATUS *st)
{
    DWORD op = pv->dwFlags & D3DPROCESSVERTICES_OPMASK;
    DWORD n = pv->dwCount;
    if (pv->wStart + n > nverts)
        n = pv->wStart < nverts ? nverts - pv->wStart : 0;
    if (!n || !pipe_tl_reserve(d, pv->wDest + n))
        return;
    if (pv->wDest + n > *ntl)
        *ntl = pv->wDest + n;
    const BYTE *src = verts + pv->wStart * 32;
    struct tlv *out = d->tl + pv->wDest;
    WORD *codes = d->clipc + pv->wDest;
    if (op == D3DPROCESSVERTICES_COPY) {
        for (DWORD i = 0; i < n; i++) {
            const D3DTLVERTEX *t = (const D3DTLVERTEX *)(src + i * 32);
            out[i].x = t->sx; out[i].y = t->sy; out[i].z = t->sz; out[i].rhw = t->rhw;
            out[i].diffuse = t->color; out[i].specular = t->specular;
            out[i].u0 = t->tu; out[i].v0 = t->tv; out[i].u1 = out[i].v1 = 0;
            codes[i] = 0;
        }
        return;
    }
    struct vsrc s;
    vsrc_from_fvf(&s, op == D3DPROCESSVERTICES_TRANSFORMLIGHT ? D3DFVF_VERTEX : D3DFVF_LVERTEX, src, 32);
    geom_update(d);
    geom_process(d, &s, 0, n, out, codes, op == D3DPROCESSVERTICES_TRANSFORMLIGHT);
    DWORD or_ = 0;
    for (DWORD i = 0; i < n; i++)
        or_ |= codes[i];
    st->dwStatus |= or_;
}

static void tex_load(DWORD dh, DWORD sh)
{
    LPDDRAWI_DDRAWSURFACE_LCL a = tex_lcl(dh), b = tex_lcl(sh);
    if (!a || !b || a == b)
        return;
    LPDDRAWI_DDRAWSURFACE_GBL ga = a->lpGbl, gb = b->lpGbl;
    if (ga->wWidth != gb->wWidth || ga->wHeight != gb->wHeight ||
        ga->ddpfSurface.dwRGBBitCount != gb->ddpfSurface.dwRGBBitCount || !ga->fpVidMem || !gb->fpVidMem)
        return;
    DWORD row = (ga->wWidth * ga->ddpfSurface.dwRGBBitCount + 7) / 8;
    for (DWORD y = 0; y < ga->wHeight; y++)
        memcpy((BYTE *)ga->fpVidMem + y * ga->lPitch, (BYTE *)gb->fpVidMem + y * gb->lPitch, row);
    /* the driver sees new pixels through DDRAW's stamp only after Unlock;
     * a texture load is a copy of ours, so its cache is told directly */
    DDHAL_CREATESURFACEEXDATA cs = { 0, NULL, a, DD_OK };
    sw_rgb.CreateSurfaceEx(&cs);
}

HRESULT exe_execute(struct device *d, IDirect3DExecuteBuffer *ebi, struct viewport *vp, DWORD flags)
{
    struct exebuf *e = EB(ebi);
    if (e->locked)
        return D3DERR_EXECUTE_LOCKED;
    if (vp->dev != d)
        return D3DERR_VIEWPORTHASNODEVICE;
    if (dd_lost(d->rt))
        return DDERR_SURFACELOST;
    if (d->cur_vp != vp) {
        /* the viewport becomes the current one, with its reference (DeleteViewport drops it) */
        IDirect3DViewport3_AddRef(&vp->iface);
        if (d->cur_vp)
            IDirect3DViewport3_Release(&d->cur_vp->iface);
        dev_viewport_changed(d, vp);
        dev_lights_from_viewport(d);
    }
    const BYTE *verts = e->mem + e->data.dwVertexOffset;
    DWORD nverts = e->data.dwVertexCount;
    const BYTE *p = e->mem + e->data.dwInstructionOffset, *end = p + e->data.dwInstructionLength;
    D3DSTATUS st = e->data.dsStatus;
    DWORD ntl = 0;
    int clip = flags != D3DEXECUTE_UNCLIPPED;
    HRESULT hr = D3D_OK;
    while (p + sizeof(D3DINSTRUCTION) <= end) {
        const D3DINSTRUCTION *in = (const D3DINSTRUCTION *)p;
        const BYTE *a = p + sizeof *in;
        DWORD n = in->wCount, sz = in->bSize;
        const BYTE *next = a + n * sz;
        if (next > end)
            break;
        switch (in->bOpcode) {
        case D3DOP_PROCESSVERTICES:
            for (DWORD i = 0; i < n; i++)
                process(d, verts, nverts, (const D3DPROCESSVERTICES *)(a + i * sz), &ntl, &st);
            break;
        case D3DOP_TRIANGLE: {
            WORD *ix = mem_alloc(n * 6 + 2);
            if (!ix)
                break;
            DWORD k = 0;
            for (DWORD i = 0; i < n; i++) {
                const D3DTRIANGLE *t = (const D3DTRIANGLE *)(a + i * sz);
                if (t->v1 >= ntl || t->v2 >= ntl || t->v3 >= ntl)
                    continue;
                ix[k++] = t->v1; ix[k++] = t->v2; ix[k++] = t->v3;
            }
            if (!clip)
                memset(d->clipc, 0, ntl * sizeof *d->clipc);
            if (k)
                hr = pipe_draw_processed(d, D3DPT_TRIANGLELIST, ntl, ix, k);
            d->stats.dwTrianglesDrawn += k / 3;
            mem_free(ix);
            break;
        }
        case D3DOP_LINE: {
            WORD *ix = mem_alloc(n * 4 + 2);
            if (!ix)
                break;
            DWORD k = 0;
            for (DWORD i = 0; i < n; i++) {
                const D3DLINE *l = (const D3DLINE *)(a + i * sz);
                if (l->v1 >= ntl || l->v2 >= ntl)
                    continue;
                ix[k++] = l->v1; ix[k++] = l->v2;
            }
            if (k)
                hr = pipe_draw_processed(d, D3DPT_LINELIST, ntl, ix, k);
            d->stats.dwLinesDrawn += k / 2;
            mem_free(ix);
            break;
        }
        case D3DOP_POINT:
        case D3DOP_SPAN:
            for (DWORD i = 0; i < n; i++) {
                const D3DPOINT *pt = (const D3DPOINT *)(a + i * sz);
                if (pt->wFirst >= ntl)
                    continue;
                DWORD cnt = pt->wCount;
                if (pt->wFirst + cnt > ntl)
                    cnt = ntl - pt->wFirst;
                WORD *ix = mem_alloc(cnt * 2 + 2);
                if (!ix)
                    break;
                for (DWORD j = 0; j < cnt; j++)
                    ix[j] = (WORD)(pt->wFirst + j);
                hr = pipe_draw_processed(d, D3DPT_POINTLIST, ntl, ix, cnt);
                d->stats.dwPointsDrawn += cnt;
                mem_free(ix);
            }
            break;
        case D3DOP_MATRIXLOAD:
            for (DWORD i = 0; i < n; i++) {
                const D3DMATRIXLOAD *m = (const D3DMATRIXLOAD *)(a + i * sz);
                D3DMATRIX *dm = dev_matrix(d, m->hDestMatrix), *sm = dev_matrix(d, m->hSrcMatrix);
                if (dm && sm)
                    *dm = *sm;
            }
            d->dirty |= DIRTY_XFORM | DIRTY_LIGHTS;
            break;
        case D3DOP_MATRIXMULTIPLY:
            for (DWORD i = 0; i < n; i++) {
                const D3DMATRIXMULTIPLY *m = (const D3DMATRIXMULTIPLY *)(a + i * sz);
                D3DMATRIX *dm = dev_matrix(d, m->hDestMatrix), *s1 = dev_matrix(d, m->hSrcMatrix1),
                          *s2 = dev_matrix(d, m->hSrcMatrix2);
                if (dm && s1 && s2)
                    mat_mul(dm, s1, s2);
            }
            d->dirty |= DIRTY_XFORM | DIRTY_LIGHTS;
            break;
        case D3DOP_STATETRANSFORM:
            for (DWORD i = 0; i < n; i++) {
                const D3DSTATE *s = (const D3DSTATE *)(a + i * sz);
                D3DMATRIX *m = dev_matrix(d, s->dwArg[0]);
                if (!m)
                    continue;
                switch (s->dtstTransformStateType) {
                case D3DTRANSFORMSTATE_WORLD: d->world = *m; break;
                case D3DTRANSFORMSTATE_VIEW: d->view = *m; break;
                case D3DTRANSFORMSTATE_PROJECTION: d->proj = *m; break;
                default: break;
                }
            }
            d->dirty |= DIRTY_XFORM | DIRTY_LIGHTS;
            break;
        case D3DOP_STATELIGHT:
            for (DWORD i = 0; i < n; i++) {
                const D3DSTATE *s = (const D3DSTATE *)(a + i * sz);
                dev_set_lightstate(d, s->dlstLightStateType, s->dwArg[0]);
            }
            break;
        case D3DOP_STATERENDER:
            for (DWORD i = 0; i < n; i++) {
                const D3DSTATE *s = (const D3DSTATE *)(a + i * sz);
                dev_set_rs(d, s->drstRenderStateType, s->dwArg[0]);
            }
            break;
        case D3DOP_TEXTURELOAD:
            for (DWORD i = 0; i < n; i++) {
                const D3DTEXTURELOAD *t = (const D3DTEXTURELOAD *)(a + i * sz);
                tex_load(t->hDestTexture, t->hSrcTexture);
            }
            break;
        case D3DOP_SETSTATUS:
            for (DWORD i = 0; i < n; i++) {
                const D3DSTATUS *s = (const D3DSTATUS *)(a + i * sz);
                if (s->dwFlags & D3DSETSTATUS_STATUS)
                    st.dwStatus = s->dwStatus;
                if (s->dwFlags & D3DSETSTATUS_EXTENTS)
                    st.drExtent = s->drExtent;
            }
            break;
        case D3DOP_BRANCHFORWARD:
            for (DWORD i = 0; i < n; i++) {
                const D3DBRANCH *b = (const D3DBRANCH *)(a + i * sz);
                int taken = ((st.dwStatus & b->dwMask) == b->dwValue) != (b->bNegate != 0);
                if (taken) {
                    if (!b->dwOffset)
                        goto done;          /* a branch of 0 ends the buffer */
                    next = p + b->dwOffset;
                    break;
                }
            }
            break;
        case D3DOP_EXIT:
            goto done;
        default:
            TRACE("execute buffer: unknown instruction %u\n", in->bOpcode);
            break;
        }
        if (FAILED(hr))
            break;
        p = next;
    }
done:
    e->data.dsStatus = st;
    return hr;
}
