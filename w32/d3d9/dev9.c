/* D3D9.DLL: IDirect3DDevice9 on the common core.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma GCC optimize("O2")      /* the DLL is built for size, but programs call these all the time */
#include "d3d9i.h"

#include "../d3dc/device.h"

static HRESULT WINAPI EvictManagedResources(IDirect3DDevice9 *This) { return D3D_OK; }

/* the cursor: drawn by us on Present (D3DCURSORCAPS are 0) */
static HRESULT WINAPI SetCursorProperties(IDirect3DDevice9 *This, UINT x, UINT y, IDirect3DSurface9 *s)
{
    return dc_set_cursor(&DEV(This)->dc, x, y, s ? &surf_from(s)->o.r : NULL);
}

static void WINAPI SetCursorPosition(IDirect3DDevice9 *This, int x, int y, DWORD f)
{
    dc_move_cursor(&DEV(This)->dc, (int)x, (int)y);
}

static HRESULT WINAPI CreateAdditionalSwapChain(IDirect3DDevice9 *This, D3DPRESENT_PARAMETERS *pp,
                                                IDirect3DSwapChain9 **out)
{
    return swap_create(DEV(This), pp, 0, (struct swap **)out);
}

static HRESULT WINAPI GetSwapChain(IDirect3DDevice9 *This, UINT i, IDirect3DSwapChain9 **out)
{
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = NULL;
    if (i)
        return D3DERR_INVALIDCALL;
    *out = held(DEV(This)->swap);
    return D3D_OK;
}

#define DEV_CHAIN(i) ((IDirect3DSwapChain9 *)DEV(i)->swap)

static UINT WINAPI GetNumberOfSwapChains(IDirect3DDevice9 *This) { return 1; }

static HRESULT WINAPI GetBackBuffer(IDirect3DDevice9 *This, UINT sc, UINT i, D3DBACKBUFFER_TYPE t,
                                    IDirect3DSurface9 **out)
{
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = NULL;
    if (sc)
        return D3DERR_INVALIDCALL;
    return IDirect3DSwapChain9_GetBackBuffer(DEV_CHAIN(This), i, t, out);
}

static HRESULT WINAPI GetRasterStatus(IDirect3DDevice9 *This, UINT sc, D3DRASTER_STATUS *r)
{
    return sc ? D3DERR_INVALIDCALL : raster_status(DEV(This), r);
}

static HRESULT WINAPI GetDisplayMode(IDirect3DDevice9 *This, UINT sc, D3DDISPLAYMODE *m)
{
    return sc ? D3DERR_INVALIDCALL : display_mode(DEV(This), &DEV(This)->swap->pp, m);
}

static HRESULT WINAPI SetDialogBoxMode(IDirect3DDevice9 *This, WINBOOL on) { return D3D_OK; }

static void WINAPI SetGammaRamp(IDirect3DDevice9 *This, UINT sc, DWORD f, const D3DGAMMARAMP *r)
{
    if (r && !sc)
        be_gamma(DEV(This)->dc.be, (const WORD *)r);
}

static void WINAPI GetGammaRamp(IDirect3DDevice9 *This, UINT sc, D3DGAMMARAMP *r) { gamma_ramp(DEV(This), r); }

static HRESULT WINAPI CreateTexture(IDirect3DDevice9 *This, UINT w, UINT h, UINT l, DWORD u, D3DFORMAT f, D3DPOOL p,
                                    IDirect3DTexture9 **out, HANDLE *shared)
{
    if (shared)
        return D3DERR_INVALIDCALL;
    return dc_hr(tex_create(DEV(This), w, h, l, u, f, p, out));
}

static HRESULT WINAPI CreateVolumeTexture(IDirect3DDevice9 *This, UINT w, UINT h, UINT dp, UINT l, DWORD u,
                                          D3DFORMAT f, D3DPOOL p, IDirect3DVolumeTexture9 **out, HANDLE *shared)
{
    if (out)
        *out = NULL;
    return D3DERR_INVALIDCALL;          /* no volume textures (TextureCaps) */
}

static HRESULT WINAPI CreateCubeTexture(IDirect3DDevice9 *This, UINT e, UINT l, DWORD u, D3DFORMAT f, D3DPOOL p,
                                        IDirect3DCubeTexture9 **out, HANDLE *shared)
{
    if (out)
        *out = NULL;
    return D3DERR_INVALIDCALL;          /* no cube maps (TextureCaps) */
}

static HRESULT WINAPI CreateVertexBuffer(IDirect3DDevice9 *This, UINT n, DWORD u, DWORD fvf, D3DPOOL p,
                                         IDirect3DVertexBuffer9 **out, HANDLE *shared)
{
    if (shared)
        return D3DERR_INVALIDCALL;
    return dc_hr(buf_create(DEV(This), 0, n, u, fvf, p, (void **)out));
}

static HRESULT WINAPI CreateIndexBuffer(IDirect3DDevice9 *This, UINT n, DWORD u, D3DFORMAT f, D3DPOOL p,
                                        IDirect3DIndexBuffer9 **out, HANDLE *shared)
{
    if (shared)
        return D3DERR_INVALIDCALL;
    return dc_hr(buf_create(DEV(This), 1, n, u, f, p, (void **)out));
}

static HRESULT WINAPI CreateRenderTarget(IDirect3DDevice9 *This, UINT w, UINT h, D3DFORMAT f, D3DMULTISAMPLE_TYPE ms,
                                         DWORD q, WINBOOL lock, IDirect3DSurface9 **out, HANDLE *shared)
{
    if (ms != D3DMULTISAMPLE_NONE || shared)
        return D3DERR_INVALIDCALL;
    return dc_hr(surf_create(DEV(This), w, h, f, BE_TARGET, D3DUSAGE_RENDERTARGET, D3DPOOL_DEFAULT, out));
}

static HRESULT WINAPI CreateDepthStencilSurface(IDirect3DDevice9 *This, UINT w, UINT h, D3DFORMAT f,
                                                D3DMULTISAMPLE_TYPE ms, DWORD q, WINBOOL discard,
                                                IDirect3DSurface9 **out, HANDLE *shared)
{
    if (ms != D3DMULTISAMPLE_NONE || shared || !depth_ok(f))
        return D3DERR_INVALIDCALL;
    return dc_hr(surf_create(DEV(This), w, h, f, BE_DEPTH, D3DUSAGE_DEPTHSTENCIL, D3DPOOL_DEFAULT, out));
}

static HRESULT WINAPI CreateOffscreenPlainSurface(IDirect3DDevice9 *This, UINT w, UINT h, D3DFORMAT f, D3DPOOL p,
                                                  IDirect3DSurface9 **out, HANDLE *shared)
{
    if (shared || p == D3DPOOL_MANAGED)
        return D3DERR_INVALIDCALL;
    return dc_hr(surf_create(DEV(This), w, h, f, BE_PLAIN, 0, p, out));
}

static HRESULT WINAPI UpdateSurface(IDirect3DDevice9 *This, IDirect3DSurface9 *src, const RECT *sr,
                                    IDirect3DSurface9 *dst, const POINT *pt)
{
    if (!src || !dst || src == dst)
        return D3DERR_INVALIDCALL;
    struct surf *s = surf_from(src), *t = surf_from(dst);
    if (s->o.r.fmt != t->o.r.fmt || s->o.r.pool != D3DPOOL_SYSTEMMEM || t->o.r.pool != D3DPOOL_DEFAULT)
        return D3DERR_INVALIDCALL;
    RECT r = { 0, 0, (LONG)s->o.r.w, (LONG)s->o.r.h };
    if (sr)
        r = *sr;
    RECT o = { 0, 0, r.right - r.left, r.bottom - r.top };
    if (pt)
        rc_off(&o, pt->x, pt->y);
    return dc_hr(be_copy(t->o.r.surf, &o, s->o.r.surf, &r, 0));
}

static HRESULT WINAPI UpdateTexture(IDirect3DDevice9 *This, IDirect3DBaseTexture9 *src, IDirect3DBaseTexture9 *dst)
{
    if (!src || !dst)
        return D3DERR_INVALIDCALL;
    struct tex *s = (struct tex *)src, *t = (struct tex *)dst;
    if (s->o.r.type != RES_TEXTURE || t->o.r.type != RES_TEXTURE || s->o.r.fmt != t->o.r.fmt ||
        s->o.r.pool != D3DPOOL_SYSTEMMEM || t->o.r.pool != D3DPOOL_DEFAULT)
        return D3DERR_INVALIDCALL;
    DWORD skip = 0;
    while (skip < s->shown && s->levels[skip].o.r.w > t->o.r.w)
        skip++;
    DWORD n = t->shown;
    if (s->shown - skip < n)
        return D3DERR_INVALIDCALL;
    for (DWORD i = 0; i < n; i++) {
        HRESULT hr = be_copy(t->levels[i].o.r.surf, NULL, s->levels[i + skip].o.r.surf, NULL, 0);
        if (FAILED(hr))
            return dc_hr(hr);
    }
    tex_autogen(t);
    return D3D_OK;
}

static HRESULT WINAPI GetRenderTargetData(IDirect3DDevice9 *This, IDirect3DSurface9 *rt, IDirect3DSurface9 *dst)
{
    if (!rt || !dst)
        return D3DERR_INVALIDCALL;
    struct surf *s = surf_from(rt), *t = surf_from(dst);
    if (s->o.r.fmt != t->o.r.fmt || s->o.r.w != t->o.r.w || s->o.r.h != t->o.r.h ||
        t->o.r.pool != D3DPOOL_SYSTEMMEM)
        return D3DERR_INVALIDCALL;
    return dc_hr(be_copy(t->o.r.surf, NULL, s->o.r.surf, NULL, 0));
}

static HRESULT WINAPI GetFrontBufferData(IDirect3DDevice9 *This, UINT sc, IDirect3DSurface9 *dst)
{
    if (sc)
        return D3DERR_INVALIDCALL;
    return IDirect3DSwapChain9_GetFrontBufferData(DEV_CHAIN(This), dst);
}

static HRESULT WINAPI StretchRect(IDirect3DDevice9 *This, IDirect3DSurface9 *src, const RECT *sr,
                                  IDirect3DSurface9 *dst, const RECT *dr, D3DTEXTUREFILTERTYPE f)
{
    if (!src || !dst || src == dst)
        return D3DERR_INVALIDCALL;
    struct surf *s = surf_from(src), *t = surf_from(dst);
    if (s->o.r.pool != D3DPOOL_DEFAULT || t->o.r.pool != D3DPOOL_DEFAULT || f > D3DTEXF_LINEAR)
        return D3DERR_INVALIDCALL;
    const struct fmt_info *fs = fmt_find(s->o.r.fmt), *ft = fmt_find(t->o.r.fmt);
    if (!fs || !ft || ((fs->flags | ft->flags) & FI_DEPTH))
        return D3DERR_INVALIDCALL;
    return dc_hr(be_copy(t->o.r.surf, dr, s->o.r.surf, sr, f == D3DTEXF_LINEAR));
}

static HRESULT WINAPI ColorFill(IDirect3DDevice9 *This, IDirect3DSurface9 *dst, const RECT *r, D3DCOLOR c)
{
    if (!dst)
        return D3DERR_INVALIDCALL;
    struct surf *t = surf_from(dst);
    const struct fmt_info *f = fmt_find(t->o.r.fmt);
    if (t->o.r.pool != D3DPOOL_DEFAULT || !f || (f->flags & FI_DEPTH))
        return D3DERR_INVALIDCALL;
    return dc_hr(be_fill(t->o.r.surf, r, c));
}

static HRESULT WINAPI SetRenderTarget(IDirect3DDevice9 *This, DWORD i, IDirect3DSurface9 *rt)
{
    struct dev *d = DEV(This);
    if (i)
        return D3DERR_INVALIDCALL;      /* NumSimultaneousRTs is 1 */
    if (!rt)
        return D3DERR_INVALIDCALL;
    struct surf *r = surf_from(rt);
    if (!(r->o.r.usage & D3DUSAGE_RENDERTARGET))
        return D3DERR_INVALIDCALL;
    HRESULT hr = be_target(d->dc.be, r->o.r.surf, d->ds ? d->ds->o.r.surf : NULL);
    if (FAILED(hr))
        return dc_hr(D3DERR_INVALIDCALL);
    set_targets(d, r, d->ds);
    full_viewport(d, r);
    return D3D_OK;
}

static HRESULT WINAPI GetRenderTarget(IDirect3DDevice9 *This, DWORD i, IDirect3DSurface9 **out)
{
    return i ? D3DERR_INVALIDCALL : give_surface(DEV(This)->rt, out);
}

static HRESULT WINAPI SetDepthStencilSurface(IDirect3DDevice9 *This, IDirect3DSurface9 *ds)
{
    struct dev *d = DEV(This);
    struct surf *z = ds ? surf_from(ds) : NULL;
    if (z && !(z->o.r.usage & D3DUSAGE_DEPTHSTENCIL))
        return D3DERR_INVALIDCALL;
    HRESULT hr = be_target(d->dc.be, d->rt->o.r.surf, z ? z->o.r.surf : NULL);
    if (FAILED(hr))
        return dc_hr(D3DERR_INVALIDCALL);
    set_targets(d, d->rt, z);
    return D3D_OK;
}

static HRESULT WINAPI CreateStateBlock(IDirect3DDevice9 *This, D3DSTATEBLOCKTYPE t, IDirect3DStateBlock9 **out)
{
    struct dev *d = DEV(This);
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = NULL;
    if (t < D3DSBT_ALL || t > D3DSBT_VERTEXSTATE || d->dc.recording)
        return D3DERR_INVALIDCALL;
    struct dc_block *b = dc_block_new(&d->dc, t);
    if (!b)
        return E_OUTOFMEMORY;
    return sb9_create(d, b, out);
}

static HRESULT WINAPI BeginStateBlock(IDirect3DDevice9 *This) { return dc_hr(dc_begin_block(&DEV(This)->dc)); }

static HRESULT WINAPI EndStateBlock(IDirect3DDevice9 *This, IDirect3DStateBlock9 **out)
{
    struct dev *d = DEV(This);
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = NULL;
    if (!d->dc.recording)
        return D3DERR_INVALIDCALL;
    return sb9_create(d, dc_end_block(&d->dc), out);
}

/* samplers 8-15 and the vertex texture samplers exist for pixel and vertex
 * shader 3.0 only: taken and forgotten */
static int extra_sampler(DWORD s) { return (s >= DC_STAGES && s < 16) || (s >= D3DDMAPSAMPLER && s <= D3DVERTEXTEXTURESAMPLER3); }

static HRESULT WINAPI GetTexture(IDirect3DDevice9 *This, DWORD st, IDirect3DBaseTexture9 **out)
{
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = NULL;
    if (extra_sampler(st))
        return D3D_OK;
    if (st >= DC_STAGES)
        return D3DERR_INVALIDCALL;
    *out = held(DEV(This)->dc.st.tex[st]);
    return D3D_OK;
}

static HRESULT WINAPI SetTexture(IDirect3DDevice9 *This, DWORD st, IDirect3DBaseTexture9 *t)
{
    if (extra_sampler(st))
        return D3D_OK;
    if (st >= DC_STAGES)
        return D3DERR_INVALIDCALL;
    return dc_hr(dc_set_texture(&DEV(This)->dc, st, t));
}

static HRESULT WINAPI GetTextureStageState(IDirect3DDevice9 *This, DWORD st, D3DTEXTURESTAGESTATETYPE t, DWORD *v)
{
    if (!v || st >= DC_STAGES || (DWORD)t >= DC_TSS)
        return D3DERR_INVALIDCALL;
    *v = DEV(This)->dc.st.tss[st][t];
    return D3D_OK;
}

static HRESULT WINAPI SetTextureStageState(IDirect3DDevice9 *This, DWORD st, D3DTEXTURESTAGESTATETYPE t, DWORD v)
{
    if (st >= DC_STAGES || (DWORD)t >= DC_TSS)
        return D3DERR_INVALIDCALL;
    dc_set_tss(&DEV(This)->dc, st, t, v);
    return D3D_OK;
}

static HRESULT WINAPI GetSamplerState(IDirect3DDevice9 *This, DWORD s, D3DSAMPLERSTATETYPE t, DWORD *v)
{
    if (!v || (DWORD)t >= DC_SAMP)
        return D3DERR_INVALIDCALL;
    if (extra_sampler(s)) {
        *v = 0;
        return D3D_OK;
    }
    if (s >= DC_STAGES)
        return D3DERR_INVALIDCALL;
    *v = DEV(This)->dc.st.samp[s][t];
    return D3D_OK;
}

static HRESULT WINAPI SetSamplerState(IDirect3DDevice9 *This, DWORD s, D3DSAMPLERSTATETYPE t, DWORD v)
{
    if ((DWORD)t >= DC_SAMP)
        return D3DERR_INVALIDCALL;
    if (extra_sampler(s))
        return D3D_OK;
    if (s >= DC_STAGES)
        return D3DERR_INVALIDCALL;
    dc_set_samp(&DEV(This)->dc, s, t, v);
    return D3D_OK;
}

/* the scissor rectangle is kept (state blocks, Get) but not applied:
 * D3DPRASTERCAPS_SCISSORTEST is not in the caps */
static HRESULT WINAPI SetScissorRect(IDirect3DDevice9 *This, const RECT *r)
{
    if (!r)
        return D3DERR_INVALIDCALL;
    dc_set_scissor(&DEV(This)->dc, (const DWORD *)r);
    return D3D_OK;
}

static HRESULT WINAPI GetScissorRect(IDirect3DDevice9 *This, RECT *r)
{
    if (!r)
        return D3DERR_INVALIDCALL;
    memcpy(r, DEV(This)->dc.st.scissor, sizeof *r);
    return D3D_OK;
}

static HRESULT WINAPI SetSoftwareVertexProcessing(IDirect3DDevice9 *This, WINBOOL on)
{
    DEV(This)->swvp = on != 0;
    return D3D_OK;
}

/* every device processes vertices in software here */
static WINBOOL WINAPI GetSoftwareVertexProcessing(IDirect3DDevice9 *This) { return DEV(This)->swvp; }

static HRESULT WINAPI SetNPatchMode(IDirect3DDevice9 *This, float n)
{
    DEV(This)->npatch = n;
    return D3D_OK;
}

static float WINAPI GetNPatchMode(IDirect3DDevice9 *This) { return DEV(This)->npatch; }

static HRESULT WINAPI DrawIndexedPrimitive(IDirect3DDevice9 *This, D3DPRIMITIVETYPE pt, INT base, UINT minv, UINT nv,
                                           UINT start, UINT n)
{
    return dc_draw_result(__func__, dc_draw_indexed(&DEV(This)->dc, pt, base, minv, nv, start, n));
}

static HRESULT WINAPI ProcessVertices(IDirect3DDevice9 *This, UINT s, UINT di, UINT n, IDirect3DVertexBuffer9 *dst,
                                      IDirect3DVertexDeclaration9 *decl, DWORD f)
{
    if (!dst)
        return D3DERR_INVALIDCALL;
    struct obj *o = (struct obj *)dst;
    DWORD fvf = o->r.fvf;
    if (decl)
        fvf = decl9_core(decl)->fvf;
    if (!fvf)
        return D3DERR_INVALIDCALL;
    return dc_draw_result(__func__, dc_process(&DEV(This)->dc, s, di, n, &o->r, fvf));
}

static HRESULT WINAPI CreateVertexDeclaration(IDirect3DDevice9 *This, const D3DVERTEXELEMENT9 *e,
                                              IDirect3DVertexDeclaration9 **out)
{
    return dc_hr(decl9_create(DEV(This), e, out));
}

static HRESULT WINAPI SetVertexDeclaration(IDirect3DDevice9 *This, IDirect3DVertexDeclaration9 *decl)
{
    struct dev *d = DEV(This);
    dc_set_decl(&d->dc, decl9_core(decl));
    dc_set_fvf(&d->dc, 0);
    return D3D_OK;
}

static HRESULT WINAPI GetVertexDeclaration(IDirect3DDevice9 *This, IDirect3DVertexDeclaration9 **out)
{
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = decl9_of(DEV(This)->dc.st.decl);
    return D3D_OK;
}

static HRESULT WINAPI SetFVF(IDirect3DDevice9 *This, DWORD fvf)
{
    struct dev *d = DEV(This);
    dc_set_decl(&d->dc, NULL);
    dc_set_fvf(&d->dc, fvf);
    return D3D_OK;
}

static HRESULT WINAPI GetFVF(IDirect3DDevice9 *This, DWORD *fvf)
{
    struct dev *d = DEV(This);
    if (!fvf)
        return D3DERR_INVALIDCALL;
    *fvf = d->dc.st.decl ? d->dc.st.decl->fvf : d->dc.st.fvf;
    return D3D_OK;
}

static HRESULT WINAPI CreateVertexShader(IDirect3DDevice9 *This, const DWORD *code, IDirect3DVertexShader9 **out)
{
    return dc_hr(vsh9_create(DEV(This), code, out));
}

static HRESULT WINAPI SetVertexShader(IDirect3DDevice9 *This, IDirect3DVertexShader9 *vs)
{
    dc_set_vs(&DEV(This)->dc, vsh9_core(vs));
    return D3D_OK;
}

static HRESULT WINAPI GetVertexShader(IDirect3DDevice9 *This, IDirect3DVertexShader9 **out)
{
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = vsh9_of(DEV(This)->dc.st.vs);
    return D3D_OK;
}

#define VS_CONSTANTS(suffix, type, kind) \
    static HRESULT WINAPI SetVertexShaderConstant##suffix(IDirect3DDevice9 *This, UINT r, const type *v, UINT n) \
    { \
        return !v && n ? D3DERR_INVALIDCALL : dc_hr(dc_set_vsc(&DEV(This)->dc, kind, r, v, n)); \
    } \
    static HRESULT WINAPI GetVertexShaderConstant##suffix(IDirect3DDevice9 *This, UINT r, type *v, UINT n) \
    { \
        return !v && n ? D3DERR_INVALIDCALL : dc_hr(dc_get_vsc(&DEV(This)->dc, kind, r, v, n)); \
    }
VS_CONSTANTS(F, float, 0)
VS_CONSTANTS(I, int, 1)
VS_CONSTANTS(B, WINBOOL, 2)

static HRESULT WINAPI SetStreamSource(IDirect3DDevice9 *This, UINT n, IDirect3DVertexBuffer9 *vb, UINT off, UINT stride)
{
    if (n >= DC_STREAMS || (off & 3))
        return D3DERR_INVALIDCALL;
    dc_set_stream(&DEV(This)->dc, n, vb, off, stride);
    return D3D_OK;
}

static HRESULT WINAPI GetStreamSource(IDirect3DDevice9 *This, UINT n, IDirect3DVertexBuffer9 **vb, UINT *off,
                                      UINT *stride)
{
    struct dev *d = DEV(This);
    if (n >= DC_STREAMS || !vb || !off || !stride)
        return D3DERR_INVALIDCALL;
    *vb = held(d->dc.st.vb[n]);
    *off = d->dc.st.soffset[n];
    *stride = d->dc.st.stride[n];
    return D3D_OK;
}

/* instancing is a vertex shader 3.0 feature: the divider is kept */
static HRESULT WINAPI SetStreamSourceFreq(IDirect3DDevice9 *This, UINT n, UINT div)
{
    if (n >= DC_STREAMS || ((div & D3DSTREAMSOURCE_INSTANCEDATA) && (div & D3DSTREAMSOURCE_INDEXEDDATA)))
        return D3DERR_INVALIDCALL;
    DEV(This)->dc.st.sfreq[n] = div;
    return D3D_OK;
}

static HRESULT WINAPI GetStreamSourceFreq(IDirect3DDevice9 *This, UINT n, UINT *div)
{
    if (n >= DC_STREAMS || !div)
        return D3DERR_INVALIDCALL;
    *div = DEV(This)->dc.st.sfreq[n];
    return D3D_OK;
}

static HRESULT WINAPI SetIndices(IDirect3DDevice9 *This, IDirect3DIndexBuffer9 *ib)
{
    dc_set_indices(&DEV(This)->dc, ib, 0);
    return D3D_OK;
}

static HRESULT WINAPI GetIndices(IDirect3DDevice9 *This, IDirect3DIndexBuffer9 **ib)
{
    if (!ib)
        return D3DERR_INVALIDCALL;
    *ib = held(DEV(This)->dc.st.ib);
    return D3D_OK;
}

/* no pixel shaders: PixelShaderVersion is 0, as on DX7 class hardware */
static HRESULT WINAPI CreatePixelShader(IDirect3DDevice9 *This, const DWORD *code, IDirect3DPixelShader9 **out)
{
    if (out)
        *out = NULL;
    DCTRACE("CreatePixelShader: no pixel shaders\n");
    return D3DERR_INVALIDCALL;
}

static HRESULT WINAPI SetPixelShader(IDirect3DDevice9 *This, IDirect3DPixelShader9 *ps)
{
    return ps ? D3DERR_INVALIDCALL : D3D_OK;
}

static HRESULT WINAPI GetPixelShader(IDirect3DDevice9 *This, IDirect3DPixelShader9 **out)
{
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = NULL;
    return D3D_OK;
}

/* pixel shader constants are kept for Get, as programs set them anyway */
#define PS_CONSTANTS(suffix, type, file) \
    static HRESULT WINAPI SetPixelShaderConstant##suffix(IDirect3DDevice9 *This, UINT r, const type *v, UINT n) \
    { \
        return ps_const(DEV(This)->file, sizeof DEV(This)->file, sizeof *DEV(This)->file, r, n, v, NULL); \
    } \
    static HRESULT WINAPI GetPixelShaderConstant##suffix(IDirect3DDevice9 *This, UINT r, type *v, UINT n) \
    { \
        return ps_const(DEV(This)->file, sizeof DEV(This)->file, sizeof *DEV(This)->file, r, n, NULL, v); \
    }

/* n registers from r between the file and the program */
static HRESULT ps_const(void *file, UINT size, UINT reg, UINT r, UINT n, const void *in, void *out)
{
    UINT max = size / reg;
    if (r >= max || n > max - r)
        return D3DERR_INVALIDCALL;
    BYTE *at = (BYTE *)file + r * reg;
    if (in)
        memcpy(at, in, n * reg);
    else if (out)
        memcpy(out, at, n * reg);
    else if (n)
        return D3DERR_INVALIDCALL;
    return D3D_OK;
}

PS_CONSTANTS(F, float, psf)
PS_CONSTANTS(I, int, psi)
PS_CONSTANTS(B, WINBOOL, psb)

static HRESULT WINAPI CreateQuery(IDirect3DDevice9 *This, D3DQUERYTYPE t, IDirect3DQuery9 **out)
{
    if (out)
        *out = NULL;
    return query9_create(DEV(This), t, out);
}

const IDirect3DDevice9Vtbl dev_vt = {
    .QueryInterface = QueryInterface, .AddRef = AddRef, .Release = Release,
    .TestCooperativeLevel = TestCooperativeLevel, .GetAvailableTextureMem = GetAvailableTextureMem,
    .EvictManagedResources = EvictManagedResources, .GetDirect3D = GetDirect3D, .GetDeviceCaps = Dev_GetDeviceCaps,
    .GetDisplayMode = GetDisplayMode, .GetCreationParameters = GetCreationParameters,
    .SetCursorProperties = SetCursorProperties, .SetCursorPosition = SetCursorPosition, .ShowCursor = ShowCursor_,
    .CreateAdditionalSwapChain = CreateAdditionalSwapChain, .GetSwapChain = GetSwapChain,
    .GetNumberOfSwapChains = GetNumberOfSwapChains, .Reset = Reset, .Present = Present,
    .GetBackBuffer = GetBackBuffer, .GetRasterStatus = GetRasterStatus, .SetDialogBoxMode = SetDialogBoxMode,
    .SetGammaRamp = SetGammaRamp, .GetGammaRamp = GetGammaRamp, .CreateTexture = CreateTexture,
    .CreateVolumeTexture = CreateVolumeTexture, .CreateCubeTexture = CreateCubeTexture,
    .CreateVertexBuffer = CreateVertexBuffer, .CreateIndexBuffer = CreateIndexBuffer,
    .CreateRenderTarget = CreateRenderTarget, .CreateDepthStencilSurface = CreateDepthStencilSurface,
    .UpdateSurface = UpdateSurface, .UpdateTexture = UpdateTexture, .GetRenderTargetData = GetRenderTargetData,
    .GetFrontBufferData = GetFrontBufferData, .StretchRect = StretchRect, .ColorFill = ColorFill,
    .CreateOffscreenPlainSurface = CreateOffscreenPlainSurface, .SetRenderTarget = SetRenderTarget,
    .GetRenderTarget = GetRenderTarget, .SetDepthStencilSurface = SetDepthStencilSurface,
    .GetDepthStencilSurface = GetDepthStencilSurface, .BeginScene = BeginScene, .EndScene = EndScene,
    .Clear = Clear, .SetTransform = SetTransform, .GetTransform = GetTransform,
    .MultiplyTransform = MultiplyTransform, .SetViewport = SetViewport, .GetViewport = GetViewport,
    .SetMaterial = SetMaterial, .GetMaterial = GetMaterial, .SetLight = SetLight, .GetLight = GetLight,
    .LightEnable = LightEnable, .GetLightEnable = GetLightEnable, .SetClipPlane = SetClipPlane,
    .GetClipPlane = GetClipPlane, .SetRenderState = SetRenderState, .GetRenderState = GetRenderState,
    .CreateStateBlock = CreateStateBlock, .BeginStateBlock = BeginStateBlock, .EndStateBlock = EndStateBlock,
    .SetClipStatus = SetClipStatus, .GetClipStatus = GetClipStatus, .GetTexture = GetTexture,
    .SetTexture = SetTexture, .GetTextureStageState = GetTextureStageState,
    .SetTextureStageState = SetTextureStageState, .GetSamplerState = GetSamplerState,
    .SetSamplerState = SetSamplerState, .ValidateDevice = ValidateDevice, .SetPaletteEntries = Dev_SetPaletteEntries,
    .GetPaletteEntries = Dev_GetPaletteEntries, .SetCurrentTexturePalette = SetCurrentTexturePalette,
    .GetCurrentTexturePalette = GetCurrentTexturePalette, .SetScissorRect = SetScissorRect,
    .GetScissorRect = GetScissorRect, .SetSoftwareVertexProcessing = SetSoftwareVertexProcessing,
    .GetSoftwareVertexProcessing = GetSoftwareVertexProcessing, .SetNPatchMode = SetNPatchMode,
    .GetNPatchMode = GetNPatchMode, .DrawPrimitive = DrawPrimitive, .DrawIndexedPrimitive = DrawIndexedPrimitive,
    .DrawPrimitiveUP = DrawPrimitiveUP, .DrawIndexedPrimitiveUP = DrawIndexedPrimitiveUP,
    .ProcessVertices = ProcessVertices, .CreateVertexDeclaration = CreateVertexDeclaration,
    .SetVertexDeclaration = SetVertexDeclaration, .GetVertexDeclaration = GetVertexDeclaration, .SetFVF = SetFVF,
    .GetFVF = GetFVF, .CreateVertexShader = CreateVertexShader, .SetVertexShader = SetVertexShader,
    .GetVertexShader = GetVertexShader, .SetVertexShaderConstantF = SetVertexShaderConstantF,
    .GetVertexShaderConstantF = GetVertexShaderConstantF, .SetVertexShaderConstantI = SetVertexShaderConstantI,
    .GetVertexShaderConstantI = GetVertexShaderConstantI, .SetVertexShaderConstantB = SetVertexShaderConstantB,
    .GetVertexShaderConstantB = GetVertexShaderConstantB, .SetStreamSource = SetStreamSource,
    .GetStreamSource = GetStreamSource, .SetStreamSourceFreq = SetStreamSourceFreq,
    .GetStreamSourceFreq = GetStreamSourceFreq, .SetIndices = SetIndices, .GetIndices = GetIndices,
    .CreatePixelShader = CreatePixelShader, .SetPixelShader = SetPixelShader, .GetPixelShader = GetPixelShader,
    .SetPixelShaderConstantF = SetPixelShaderConstantF, .GetPixelShaderConstantF = GetPixelShaderConstantF,
    .SetPixelShaderConstantI = SetPixelShaderConstantI, .GetPixelShaderConstantI = GetPixelShaderConstantI,
    .SetPixelShaderConstantB = SetPixelShaderConstantB, .GetPixelShaderConstantB = GetPixelShaderConstantB,
    .DrawRectPatch = DrawRectPatch, .DrawTriPatch = DrawTriPatch, .DeletePatch = DeletePatch,
    .CreateQuery = CreateQuery,
};
