/* D3D9.DLL: IDirect3DDevice9 on the common core.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "d3d9i.h"

#define DEV(i) ((struct dev9 *)(i))

/* ------------------------------------------------------------ core glue */

static struct dc_res *res_of9(void *o) { return &((struct obj9 *)o)->r; }
static void addref9(void *o) { obj9_bind((struct obj9 *)o); }
static void release9(void *o) { obj9_unbind((struct obj9 *)o); }
const struct dc_ops ops9 = { res_of9, addref9, release9 };

static HRESULT draw_hr_(const char *f, HRESULT h)
{
    if (SUCCEEDED(h))
        return D3D_OK;
    DCTRACE("%s failed (%x)\n", f, (unsigned)h);
    return h == DC_OUTOFMEMORY ? E_OUTOFMEMORY : D3DERR_INVALIDCALL;
}
#define draw_hr(h) draw_hr_(__func__, h)

/* ---------------------------------------------------------------- IUnknown */

static HRESULT WINAPI QueryInterface(IDirect3DDevice9 *This, REFIID riid, void **out)
{
    if (!out)
        return E_POINTER;
    if (IsEqualGUID(riid, &IID_IUnknown) || IsEqualGUID(riid, &IID_IDirect3DDevice9)) {
        *out = This;
        IDirect3DDevice9_AddRef(This);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

static void set_targets(struct dev9 *d, struct surf9 *rt, struct surf9 *ds);

static ULONG WINAPI AddRef(IDirect3DDevice9 *This) { return (ULONG)InterlockedIncrement(&DEV(This)->ref); }

static ULONG WINAPI Release(IDirect3DDevice9 *This)
{
    struct dev9 *d = DEV(This);
    LONG r = InterlockedDecrement(&d->ref);
    if (r)
        return (ULONG)r;
    d->ref = 1;                         /* objects freed below may touch the device */
    dc_release_all(&d->dc);
    set_targets(d, NULL, NULL);
    while (d->dc.blocks) {
        struct dc_block *b = d->dc.blocks;
        d->dc.blocks = b->next;
        dc_block_free(&d->dc, b);
    }
    dc_free(&d->dc);
    mem_free(d->back);
    mem_free(d->depth);
    mem_free(d->swap);
    mem_free(d->pal);
    IDirect3D9_Release(&d->d3d->iface);
    mem_free(d);
    return 0;
}

/* ------------------------------------------------------------- the device */

static HRESULT WINAPI TestCooperativeLevel(IDirect3DDevice9 *This) { return be_coop(DEV(This)->dc.be); }
static UINT WINAPI GetAvailableTextureMem(IDirect3DDevice9 *This) { return be_vidmem(DEV(This)->dc.be); }
static HRESULT WINAPI EvictManagedResources(IDirect3DDevice9 *This) { return D3D_OK; }

static HRESULT WINAPI GetDirect3D(IDirect3DDevice9 *This, IDirect3D9 **out)
{
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = &DEV(This)->d3d->iface;
    IDirect3D9_AddRef(*out);
    return D3D_OK;
}

static HRESULT WINAPI GetDeviceCaps_(IDirect3DDevice9 *This, D3DCAPS9 *c)
{
    if (!c)
        return D3DERR_INVALIDCALL;
    return caps9(c) ? D3D_OK : D3DERR_NOTAVAILABLE;
}

static HRESULT WINAPI GetCreationParameters(IDirect3DDevice9 *This, D3DDEVICE_CREATION_PARAMETERS *p)
{
    if (!p)
        return D3DERR_INVALIDCALL;
    *p = DEV(This)->cp;
    return D3D_OK;
}

/* the cursor: drawn by us on Present (D3DCURSORCAPS are 0) */
static HRESULT WINAPI SetCursorProperties(IDirect3DDevice9 *This, UINT x, UINT y, IDirect3DSurface9 *s)
{
    struct dev9 *d = DEV(This);
    if (!s)
        return D3DERR_INVALIDCALL;
    struct surf9 *c = surf9_from(s);
    if (c->o.r.fmt != D3DFMT_A8R8G8B8 || c->o.r.w > 32 || c->o.r.h > 32)
        return D3DERR_INVALIDCALL;
    void *bits;
    int pitch;
    if (FAILED(be_lock(c->o.r.surf, NULL, 1, &bits, &pitch)))
        return D3DERR_INVALIDCALL;
    for (DWORD j = 0; j < c->o.r.h; j++)
        memcpy(&d->cursor[j * c->o.r.w], (BYTE *)bits + j * (DWORD)pitch, c->o.r.w * 4);
    be_unlock(c->o.r.surf);
    d->cursor_w = (int)c->o.r.w;
    d->cursor_h = (int)c->o.r.h;
    d->cursor_hx = (int)x;
    d->cursor_hy = (int)y;
    d->cursor_set = 1;
    return D3D_OK;
}

static void WINAPI SetCursorPosition(IDirect3DDevice9 *This, int x, int y, DWORD f)
{
    DEV(This)->cursor_x = x;
    DEV(This)->cursor_y = y;
}

static WINBOOL WINAPI ShowCursor_(IDirect3DDevice9 *This, WINBOOL show)
{
    struct dev9 *d = DEV(This);
    int o = d->cursor_on;
    d->cursor_on = show != 0;
    return o;
}

static HRESULT WINAPI CreateAdditionalSwapChain(IDirect3DDevice9 *This, D3DPRESENT_PARAMETERS *pp,
                                                IDirect3DSwapChain9 **out)
{
    if (!out)
        return D3DERR_INVALIDCALL;
    struct swap9 *s = NULL;
    HRESULT hr = swap9_create(DEV(This), pp, 0, &s);
    *out = s ? &s->iface : NULL;
    return hr;
}

static HRESULT WINAPI GetSwapChain(IDirect3DDevice9 *This, UINT i, IDirect3DSwapChain9 **out)
{
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = NULL;
    if (i)
        return D3DERR_INVALIDCALL;
    *out = &DEV(This)->swap->iface;
    IDirect3DSwapChain9_AddRef(*out);
    return D3D_OK;
}

static UINT WINAPI GetNumberOfSwapChains(IDirect3DDevice9 *This) { return 1; }

static void bind_surf(struct surf9 *s, int on)
{
    if (!s || s->implicit)
        return;
    struct obj9 *o = s->container ? s->container : &s->o;
    if (on)
        obj9_bind(o);
    else
        obj9_unbind(o);
}

static void set_targets(struct dev9 *d, struct surf9 *rt, struct surf9 *ds)
{
    bind_surf(rt, 1);
    bind_surf(ds, 1);
    bind_surf(d->rt, 0);
    bind_surf(d->ds, 0);
    d->rt = rt;
    d->ds = ds;
}

static void full_viewport(struct dev9 *d, struct surf9 *rt)
{
    DWORD vp[6] = { 0, 0, rt->o.r.w, rt->o.r.h, 0, 0x3F800000 };
    DWORD sc[4] = { 0, 0, rt->o.r.w, rt->o.r.h };
    dc_set_viewport(&d->dc, vp);
    dc_set_scissor(&d->dc, sc);
}

/* the implicit surfaces after CreateDevice or Reset */
static HRESULT implicit_surfaces(struct dev9 *d)
{
    if (!d->back)
        d->back = surf9_new(d, NULL, 0, 0, 0, 0, 0, 1);
    if (!d->back)
        return E_OUTOFMEMORY;
    d->back->swap = d->swap;
    d->back->o.r.surf = be_backbuffer(d->dc.be);
    d->back->o.r.w = d->pp.BackBufferWidth;
    d->back->o.r.h = d->pp.BackBufferHeight;
    d->back->o.r.fmt = d->pp.BackBufferFormat;
    d->back->o.r.usage = D3DUSAGE_RENDERTARGET;
    d->back->o.r.pool = D3DPOOL_DEFAULT;
    if (be_depth(d->dc.be)) {
        if (!d->depth)
            d->depth = surf9_new(d, NULL, 0, 0, 0, 0, 0, 1);
        if (!d->depth)
            return E_OUTOFMEMORY;
        d->depth->o.r.surf = be_depth(d->dc.be);
        d->depth->o.r.w = d->pp.BackBufferWidth;
        d->depth->o.r.h = d->pp.BackBufferHeight;
        d->depth->o.r.fmt = d->pp.AutoDepthStencilFormat;
        d->depth->o.r.usage = D3DUSAGE_DEPTHSTENCIL;
        d->depth->o.r.pool = D3DPOOL_DEFAULT;
    }
    d->swap->back = d->back;
    d->swap->pp = d->pp;
    set_targets(d, d->back, be_depth(d->dc.be) ? d->depth : NULL);
    full_viewport(d, d->back);
    return D3D_OK;
}

static HRESULT WINAPI Reset(IDirect3DDevice9 *This, D3DPRESENT_PARAMETERS *pp)
{
    struct dev9 *d = DEV(This);
    if (!pp)
        return D3DERR_INVALIDCALL;
    D3DPRESENT_PARAMETERS np = *pp;
    struct be_params p;
    HRESULT hr = pp9_to_params(&np, d->cp.hFocusWindow, d->cp.BehaviorFlags, &p);
    if (FAILED(hr))
        return hr;
    set_targets(d, NULL, NULL);
    dc_release_all(&d->dc);
    hr = be_reset(d->dc.be, &p);
    if (FAILED(hr))
        return D3DERR_DEVICELOST;
    d->dc.params = p;
    d->pp = np;
    *pp = np;
    d->dc.in_scene = 0;
    dc_defaults(&d->dc);
    return implicit_surfaces(d);
}

static HRESULT WINAPI Present(IDirect3DDevice9 *This, const RECT *src, const RECT *dst, HWND w, const RGNDATA *dirty)
{
    struct dev9 *d = DEV(This);
    if (d->cursor_on && d->cursor_set)
        be_draw_cursor(be_backbuffer(d->dc.be), d->cursor, d->cursor_w, d->cursor_h, d->cursor_x - d->cursor_hx,
                       d->cursor_y - d->cursor_hy);
    return hr9(be_present(d->dc.be, src, dst, w));
}

static HRESULT WINAPI GetBackBuffer(IDirect3DDevice9 *This, UINT sc, UINT i, D3DBACKBUFFER_TYPE t,
                                    IDirect3DSurface9 **out)
{
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = NULL;
    if (sc)
        return D3DERR_INVALIDCALL;
    return IDirect3DSwapChain9_GetBackBuffer(&DEV(This)->swap->iface, i, t, out);
}

static HRESULT WINAPI GetRasterStatus(IDirect3DDevice9 *This, UINT sc, D3DRASTER_STATUS *r)
{
    if (sc)
        return D3DERR_INVALIDCALL;
    return IDirect3DSwapChain9_GetRasterStatus(&DEV(This)->swap->iface, r);
}

static HRESULT WINAPI GetDisplayMode(IDirect3DDevice9 *This, UINT sc, D3DDISPLAYMODE *m)
{
    if (sc)
        return D3DERR_INVALIDCALL;
    return IDirect3DSwapChain9_GetDisplayMode(&DEV(This)->swap->iface, m);
}

static HRESULT WINAPI SetDialogBoxMode(IDirect3DDevice9 *This, WINBOOL on) { return D3D_OK; }

static void WINAPI SetGammaRamp(IDirect3DDevice9 *This, UINT sc, DWORD f, const D3DGAMMARAMP *r)
{
    if (r && !sc)
        be_gamma(DEV(This)->dc.be, (const WORD *)r);
}

static void WINAPI GetGammaRamp(IDirect3DDevice9 *This, UINT sc, D3DGAMMARAMP *r)
{
    if (r && !be_get_gamma(DEV(This)->dc.be, (WORD *)r))
        for (int i = 0; i < 256; i++)
            r->red[i] = r->green[i] = r->blue[i] = (WORD)(i * 257);
}

static HRESULT WINAPI CreateTexture(IDirect3DDevice9 *This, UINT w, UINT h, UINT l, DWORD u, D3DFORMAT f, D3DPOOL p,
                                    IDirect3DTexture9 **out, HANDLE *shared)
{
    if (shared)
        return D3DERR_INVALIDCALL;
    return hr9(tex9_create(DEV(This), w, h, l, u, f, p, out));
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
    return hr9(buf9_create(DEV(This), 0, n, u, fvf, p, (void **)out));
}

static HRESULT WINAPI CreateIndexBuffer(IDirect3DDevice9 *This, UINT n, DWORD u, D3DFORMAT f, D3DPOOL p,
                                        IDirect3DIndexBuffer9 **out, HANDLE *shared)
{
    if (shared)
        return D3DERR_INVALIDCALL;
    return hr9(buf9_create(DEV(This), 1, n, u, f, p, (void **)out));
}

static HRESULT WINAPI CreateRenderTarget(IDirect3DDevice9 *This, UINT w, UINT h, D3DFORMAT f, D3DMULTISAMPLE_TYPE ms,
                                         DWORD q, WINBOOL lock, IDirect3DSurface9 **out, HANDLE *shared)
{
    if (ms != D3DMULTISAMPLE_NONE || shared)
        return D3DERR_INVALIDCALL;
    return hr9(surf9_create(DEV(This), w, h, f, BE_TARGET, D3DUSAGE_RENDERTARGET, D3DPOOL_DEFAULT, out));
}

static HRESULT WINAPI CreateDepthStencilSurface(IDirect3DDevice9 *This, UINT w, UINT h, D3DFORMAT f,
                                                D3DMULTISAMPLE_TYPE ms, DWORD q, WINBOOL discard,
                                                IDirect3DSurface9 **out, HANDLE *shared)
{
    if (ms != D3DMULTISAMPLE_NONE || shared || !depth9_ok(f))
        return D3DERR_INVALIDCALL;
    return hr9(surf9_create(DEV(This), w, h, f, BE_DEPTH, D3DUSAGE_DEPTHSTENCIL, D3DPOOL_DEFAULT, out));
}

static HRESULT WINAPI CreateOffscreenPlainSurface(IDirect3DDevice9 *This, UINT w, UINT h, D3DFORMAT f, D3DPOOL p,
                                                  IDirect3DSurface9 **out, HANDLE *shared)
{
    if (shared || p == D3DPOOL_MANAGED)
        return D3DERR_INVALIDCALL;
    return hr9(surf9_create(DEV(This), w, h, f, BE_PLAIN, 0, p, out));
}

static HRESULT WINAPI UpdateSurface(IDirect3DDevice9 *This, IDirect3DSurface9 *src, const RECT *sr,
                                    IDirect3DSurface9 *dst, const POINT *pt)
{
    if (!src || !dst || src == dst)
        return D3DERR_INVALIDCALL;
    struct surf9 *s = surf9_from(src), *t = surf9_from(dst);
    if (s->o.r.fmt != t->o.r.fmt || s->o.r.pool != D3DPOOL_SYSTEMMEM || t->o.r.pool != D3DPOOL_DEFAULT)
        return D3DERR_INVALIDCALL;
    RECT r = { 0, 0, (LONG)s->o.r.w, (LONG)s->o.r.h };
    if (sr)
        r = *sr;
    RECT o = { 0, 0, r.right - r.left, r.bottom - r.top };
    if (pt)
        rc_off(&o, pt->x, pt->y);
    return hr9(be_copy(t->o.r.surf, &o, s->o.r.surf, &r, 0));
}

static HRESULT WINAPI UpdateTexture(IDirect3DDevice9 *This, IDirect3DBaseTexture9 *src, IDirect3DBaseTexture9 *dst)
{
    if (!src || !dst)
        return D3DERR_INVALIDCALL;
    struct tex9 *s = (struct tex9 *)src, *t = (struct tex9 *)dst;
    if (s->o.r.type != RES_TEXTURE || t->o.r.type != RES_TEXTURE || s->o.r.fmt != t->o.r.fmt ||
        s->o.r.pool != D3DPOOL_SYSTEMMEM || t->o.r.pool != D3DPOOL_DEFAULT)
        return D3DERR_INVALIDCALL;
    DWORD skip = 0;
    while (skip < s->shown && s->levels[skip]->o.r.w > t->o.r.w)
        skip++;
    DWORD n = t->shown;
    if (s->shown - skip < n)
        return D3DERR_INVALIDCALL;
    for (DWORD i = 0; i < n; i++) {
        HRESULT hr = be_copy(t->levels[i]->o.r.surf, NULL, s->levels[i + skip]->o.r.surf, NULL, 0);
        if (FAILED(hr))
            return hr9(hr);
    }
    tex9_autogen(t);
    return D3D_OK;
}

static HRESULT WINAPI GetRenderTargetData(IDirect3DDevice9 *This, IDirect3DSurface9 *rt, IDirect3DSurface9 *dst)
{
    if (!rt || !dst)
        return D3DERR_INVALIDCALL;
    struct surf9 *s = surf9_from(rt), *t = surf9_from(dst);
    if (s->o.r.fmt != t->o.r.fmt || s->o.r.w != t->o.r.w || s->o.r.h != t->o.r.h ||
        t->o.r.pool != D3DPOOL_SYSTEMMEM)
        return D3DERR_INVALIDCALL;
    return hr9(be_copy(t->o.r.surf, NULL, s->o.r.surf, NULL, 0));
}

static HRESULT WINAPI GetFrontBufferData(IDirect3DDevice9 *This, UINT sc, IDirect3DSurface9 *dst)
{
    if (sc)
        return D3DERR_INVALIDCALL;
    return IDirect3DSwapChain9_GetFrontBufferData(&DEV(This)->swap->iface, dst);
}

static HRESULT WINAPI StretchRect(IDirect3DDevice9 *This, IDirect3DSurface9 *src, const RECT *sr,
                                  IDirect3DSurface9 *dst, const RECT *dr, D3DTEXTUREFILTERTYPE f)
{
    if (!src || !dst || src == dst)
        return D3DERR_INVALIDCALL;
    struct surf9 *s = surf9_from(src), *t = surf9_from(dst);
    if (s->o.r.pool != D3DPOOL_DEFAULT || t->o.r.pool != D3DPOOL_DEFAULT || f > D3DTEXF_LINEAR)
        return D3DERR_INVALIDCALL;
    const struct fmt_info *fs = fmt_find(s->o.r.fmt), *ft = fmt_find(t->o.r.fmt);
    if (!fs || !ft || ((fs->flags | ft->flags) & FI_DEPTH))
        return D3DERR_INVALIDCALL;
    return hr9(be_copy(t->o.r.surf, dr, s->o.r.surf, sr, f == D3DTEXF_LINEAR));
}

static HRESULT WINAPI ColorFill(IDirect3DDevice9 *This, IDirect3DSurface9 *dst, const RECT *r, D3DCOLOR c)
{
    if (!dst)
        return D3DERR_INVALIDCALL;
    struct surf9 *t = surf9_from(dst);
    const struct fmt_info *f = fmt_find(t->o.r.fmt);
    if (t->o.r.pool != D3DPOOL_DEFAULT || !f || (f->flags & FI_DEPTH))
        return D3DERR_INVALIDCALL;
    return hr9(be_fill(t->o.r.surf, r, c));
}

static HRESULT WINAPI SetRenderTarget(IDirect3DDevice9 *This, DWORD i, IDirect3DSurface9 *rt)
{
    struct dev9 *d = DEV(This);
    if (i)
        return D3DERR_INVALIDCALL;      /* NumSimultaneousRTs is 1 */
    if (!rt)
        return D3DERR_INVALIDCALL;
    struct surf9 *r = surf9_from(rt);
    if (!(r->o.r.usage & D3DUSAGE_RENDERTARGET))
        return D3DERR_INVALIDCALL;
    HRESULT hr = be_target(d->dc.be, r->o.r.surf, d->ds ? d->ds->o.r.surf : NULL);
    if (FAILED(hr))
        return hr9(D3DERR_INVALIDCALL);
    set_targets(d, r, d->ds);
    full_viewport(d, r);
    return D3D_OK;
}

static HRESULT WINAPI GetRenderTarget(IDirect3DDevice9 *This, DWORD i, IDirect3DSurface9 **out)
{
    struct dev9 *d = DEV(This);
    if (!out || i)
        return D3DERR_INVALIDCALL;
    *out = (IDirect3DSurface9 *)d->rt;
    if (!d->rt)
        return D3DERR_NOTFOUND;
    IDirect3DSurface9_AddRef(*out);
    return D3D_OK;
}

static HRESULT WINAPI SetDepthStencilSurface(IDirect3DDevice9 *This, IDirect3DSurface9 *ds)
{
    struct dev9 *d = DEV(This);
    struct surf9 *z = ds ? surf9_from(ds) : NULL;
    if (z && !(z->o.r.usage & D3DUSAGE_DEPTHSTENCIL))
        return D3DERR_INVALIDCALL;
    HRESULT hr = be_target(d->dc.be, d->rt->o.r.surf, z ? z->o.r.surf : NULL);
    if (FAILED(hr))
        return hr9(D3DERR_INVALIDCALL);
    set_targets(d, d->rt, z);
    return D3D_OK;
}

static HRESULT WINAPI GetDepthStencilSurface(IDirect3DDevice9 *This, IDirect3DSurface9 **out)
{
    struct dev9 *d = DEV(This);
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = (IDirect3DSurface9 *)d->ds;
    if (!d->ds)
        return D3DERR_NOTFOUND;
    IDirect3DSurface9_AddRef(*out);
    return D3D_OK;
}

static HRESULT WINAPI BeginScene(IDirect3DDevice9 *This)
{
    struct dev9 *d = DEV(This);
    if (d->dc.in_scene)
        return D3DERR_INVALIDCALL;
    HRESULT hr = be_scene(d->dc.be, 1);
    if (FAILED(hr))
        return hr == DC_DEVICELOST ? D3DERR_DEVICELOST : D3DERR_INVALIDCALL;
    d->dc.in_scene = 1;
    return D3D_OK;
}

static HRESULT WINAPI EndScene(IDirect3DDevice9 *This)
{
    struct dev9 *d = DEV(This);
    if (!d->dc.in_scene)
        return D3DERR_INVALIDCALL;
    d->dc.in_scene = 0;
    be_scene(d->dc.be, 0);
    return D3D_OK;
}

static HRESULT WINAPI Clear(IDirect3DDevice9 *This, DWORD n, const D3DRECT *r, DWORD f, D3DCOLOR c, float z, DWORD s)
{
    struct dev9 *d = DEV(This);
    if ((f & (D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL)) && !d->ds)
        return D3DERR_INVALIDCALL;
    if ((f & D3DCLEAR_STENCIL) && !fmt_find(d->ds->o.r.fmt)->stencil)
        return D3DERR_INVALIDCALL;
    if (n && !r)
        n = 0;                          /* D3D9 clears the whole viewport then */
    return hr9(be_clear(d->dc.be, n, (const RECT *)r, f, c, z, s));
}

/* D3D9 transform state numbers to the core's */
static int ts9(D3DTRANSFORMSTATETYPE t)
{
    if (t == D3DTS_VIEW)
        return DCT_VIEW;
    if (t == D3DTS_PROJECTION)
        return DCT_PROJ;
    if (t >= D3DTS_TEXTURE0 && t <= D3DTS_TEXTURE7)
        return DCT_TEX0 + (t - D3DTS_TEXTURE0);
    if (t >= 256 && t <= 259)
        return t - 256;
    return -1;
}

static HRESULT WINAPI SetTransform(IDirect3DDevice9 *This, D3DTRANSFORMSTATETYPE t, const D3DMATRIX *m)
{
    int w = ts9(t);
    if (!m)
        return D3DERR_INVALIDCALL;
    if (w >= 0)
        dc_set_transform(&DEV(This)->dc, (DWORD)w, &m->_11);
    return D3D_OK;
}

static HRESULT WINAPI GetTransform(IDirect3DDevice9 *This, D3DTRANSFORMSTATETYPE t, D3DMATRIX *m)
{
    int w = ts9(t);
    if (!m)
        return D3DERR_INVALIDCALL;
    if (w < 0) {
        memset(m, 0, sizeof *m);
        m->_11 = m->_22 = m->_33 = m->_44 = 1;
        return D3D_OK;
    }
    memcpy(m, dc_get_transform(&DEV(This)->dc, (DWORD)w), 64);
    return D3D_OK;
}

static HRESULT WINAPI MultiplyTransform(IDirect3DDevice9 *This, D3DTRANSFORMSTATETYPE t, const D3DMATRIX *m)
{
    int w = ts9(t);
    if (!m)
        return D3DERR_INVALIDCALL;
    if (w < 0)
        return D3D_OK;
    const float *a = dc_get_transform(&DEV(This)->dc, (DWORD)w), *b = &m->_11;
    float o[16];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            o[i * 4 + j] = a[i * 4] * b[j] + a[i * 4 + 1] * b[4 + j] + a[i * 4 + 2] * b[8 + j] + a[i * 4 + 3] * b[12 + j];
    dc_set_transform(&DEV(This)->dc, (DWORD)w, o);
    return D3D_OK;
}

static HRESULT WINAPI SetViewport(IDirect3DDevice9 *This, const D3DVIEWPORT9 *v)
{
    struct dev9 *d = DEV(This);
    if (!v || !d->rt || v->X + v->Width > d->rt->o.r.w || v->Y + v->Height > d->rt->o.r.h || !v->Width ||
        !v->Height)
        return D3DERR_INVALIDCALL;
    return hr9(dc_set_viewport(&d->dc, (const DWORD *)v));
}

static HRESULT WINAPI GetViewport(IDirect3DDevice9 *This, D3DVIEWPORT9 *v)
{
    if (!v)
        return D3DERR_INVALIDCALL;
    memcpy(v, DEV(This)->dc.st.viewport, sizeof *v);
    return D3D_OK;
}

static HRESULT WINAPI SetMaterial(IDirect3DDevice9 *This, const D3DMATERIAL9 *m)
{
    if (!m)
        return D3DERR_INVALIDCALL;
    dc_set_material(&DEV(This)->dc, (const float *)m);
    return D3D_OK;
}

static HRESULT WINAPI GetMaterial(IDirect3DDevice9 *This, D3DMATERIAL9 *m)
{
    if (!m)
        return D3DERR_INVALIDCALL;
    memcpy(m, DEV(This)->dc.st.material, sizeof *m);
    return D3D_OK;
}

static HRESULT WINAPI SetLight(IDirect3DDevice9 *This, DWORD i, const D3DLIGHT9 *l)
{
    if (!l)
        return D3DERR_INVALIDCALL;
    return hr9(dc_set_light(&DEV(This)->dc, i, (const float *)l));
}

static HRESULT WINAPI GetLight(IDirect3DDevice9 *This, DWORD i, D3DLIGHT9 *l)
{
    if (!l)
        return D3DERR_INVALIDCALL;
    return hr9(dc_get_light(&DEV(This)->dc, i, (float *)l));
}

static HRESULT WINAPI LightEnable(IDirect3DDevice9 *This, DWORD i, WINBOOL on)
{
    return hr9(dc_light_enable(&DEV(This)->dc, i, on));
}

static HRESULT WINAPI GetLightEnable(IDirect3DDevice9 *This, DWORD i, WINBOOL *on)
{
    if (!on)
        return D3DERR_INVALIDCALL;
    return hr9(dc_get_light_enable(&DEV(This)->dc, i, on));
}

static HRESULT WINAPI SetClipPlane(IDirect3DDevice9 *This, DWORD i, const float *p)
{
    if (!p || i >= 6)
        return D3DERR_INVALIDCALL;
    dc_set_clip(&DEV(This)->dc, i, p);
    return D3D_OK;
}

static HRESULT WINAPI GetClipPlane(IDirect3DDevice9 *This, DWORD i, float *p)
{
    if (!p || i >= 6)
        return D3DERR_INVALIDCALL;
    memcpy(p, DEV(This)->dc.st.clip[i], 16);
    return D3D_OK;
}

static HRESULT WINAPI SetRenderState(IDirect3DDevice9 *This, D3DRENDERSTATETYPE s, DWORD v)
{
    if ((DWORD)s >= DC_RS)
        return D3DERR_INVALIDCALL;
    dc_set_rs(&DEV(This)->dc, s, v);
    return D3D_OK;
}

static HRESULT WINAPI GetRenderState(IDirect3DDevice9 *This, D3DRENDERSTATETYPE s, DWORD *v)
{
    if ((DWORD)s >= DC_RS || !v)
        return D3DERR_INVALIDCALL;
    *v = DEV(This)->dc.st.rs[s];
    return D3D_OK;
}

static HRESULT WINAPI CreateStateBlock(IDirect3DDevice9 *This, D3DSTATEBLOCKTYPE t, IDirect3DStateBlock9 **out)
{
    struct dev9 *d = DEV(This);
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

static HRESULT WINAPI BeginStateBlock(IDirect3DDevice9 *This) { return hr9(dc_begin_block(&DEV(This)->dc)); }

static HRESULT WINAPI EndStateBlock(IDirect3DDevice9 *This, IDirect3DStateBlock9 **out)
{
    struct dev9 *d = DEV(This);
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = NULL;
    if (!d->dc.recording)
        return D3DERR_INVALIDCALL;
    return sb9_create(d, dc_end_block(&d->dc), out);
}

static HRESULT WINAPI SetClipStatus(IDirect3DDevice9 *This, const D3DCLIPSTATUS9 *s)
{
    if (!s)
        return D3DERR_INVALIDCALL;
    DEV(This)->clipstatus = *s;
    return D3D_OK;
}

static HRESULT WINAPI GetClipStatus(IDirect3DDevice9 *This, D3DCLIPSTATUS9 *s)
{
    if (!s)
        return D3DERR_INVALIDCALL;
    *s = DEV(This)->clipstatus;
    return D3D_OK;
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
    *out = DEV(This)->dc.st.tex[st];
    if (*out)
        IDirect3DBaseTexture9_AddRef(*out);
    return D3D_OK;
}

static HRESULT WINAPI SetTexture(IDirect3DDevice9 *This, DWORD st, IDirect3DBaseTexture9 *t)
{
    if (extra_sampler(st))
        return D3D_OK;
    if (st >= DC_STAGES)
        return D3DERR_INVALIDCALL;
    return hr9(dc_set_texture(&DEV(This)->dc, st, t));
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

static HRESULT WINAPI ValidateDevice(IDirect3DDevice9 *This, DWORD *n)
{
    if (!n)
        return D3DERR_INVALIDCALL;
    HRESULT hr = be_validate(DEV(This)->dc.be, n);
    return SUCCEEDED(hr) ? D3D_OK : hr;
}

static PALETTEENTRY *palette(struct dev9 *d, UINT n, int grow)
{
    if (n >= 4096)
        return NULL;
    if (n >= d->npal) {
        if (!grow)
            return NULL;
        DWORD m = n + 16;
        PALETTEENTRY (*p)[256] = mem_alloc(sizeof *p * m);
        if (!p)
            return NULL;
        if (d->pal) {
            memcpy(p, d->pal, sizeof *p * d->npal);
            mem_free(d->pal);
        }
        d->pal = p;
        d->npal = m;
    }
    return d->pal[n];
}

static HRESULT WINAPI SetPaletteEntries_(IDirect3DDevice9 *This, UINT n, const PALETTEENTRY *e)
{
    PALETTEENTRY *p = palette(DEV(This), n, 1);
    if (!e || !p)
        return D3DERR_INVALIDCALL;
    memcpy(p, e, sizeof(PALETTEENTRY) * 256);
    return D3D_OK;
}

static HRESULT WINAPI GetPaletteEntries_(IDirect3DDevice9 *This, UINT n, PALETTEENTRY *e)
{
    PALETTEENTRY *p = palette(DEV(This), n, 0);
    if (!e || !p)
        return D3DERR_INVALIDCALL;
    memcpy(e, p, sizeof(PALETTEENTRY) * 256);
    return D3D_OK;
}

static HRESULT WINAPI SetCurrentTexturePalette(IDirect3DDevice9 *This, UINT n)
{
    if (!palette(DEV(This), n, 0))
        return D3DERR_INVALIDCALL;
    dc_set_palette(&DEV(This)->dc, n);
    return D3D_OK;
}

static HRESULT WINAPI GetCurrentTexturePalette(IDirect3DDevice9 *This, UINT *n)
{
    if (!n)
        return D3DERR_INVALIDCALL;
    *n = DEV(This)->dc.st.palette;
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

static HRESULT WINAPI DrawPrimitive(IDirect3DDevice9 *This, D3DPRIMITIVETYPE pt, UINT start, UINT n)
{
    return draw_hr(dc_draw(&DEV(This)->dc, pt, start, n));
}

static HRESULT WINAPI DrawIndexedPrimitive(IDirect3DDevice9 *This, D3DPRIMITIVETYPE pt, INT base, UINT minv, UINT nv,
                                           UINT start, UINT n)
{
    return draw_hr(dc_draw_indexed(&DEV(This)->dc, pt, base, minv, nv, start, n));
}

static HRESULT WINAPI DrawPrimitiveUP(IDirect3DDevice9 *This, D3DPRIMITIVETYPE pt, UINT n, const void *v, UINT stride)
{
    struct dev9 *d = DEV(This);
    HRESULT hr = dc_draw_up(&d->dc, pt, n, v, stride);
    dc_set_stream(&d->dc, 0, NULL, 0, 0);   /* as the documentation says */
    return draw_hr(hr);
}

static HRESULT WINAPI DrawIndexedPrimitiveUP(IDirect3DDevice9 *This, D3DPRIMITIVETYPE pt, UINT minv, UINT nv, UINT n,
                                             const void *idx, D3DFORMAT f, const void *v, UINT stride)
{
    struct dev9 *d = DEV(This);
    if (f != D3DFMT_INDEX16 && f != D3DFMT_INDEX32)
        return D3DERR_INVALIDCALL;
    HRESULT hr = dc_draw_indexed_up(&d->dc, pt, minv, nv, n, idx, f == D3DFMT_INDEX32, v, stride);
    dc_set_stream(&d->dc, 0, NULL, 0, 0);
    dc_set_indices(&d->dc, NULL, 0);
    return draw_hr(hr);
}

static HRESULT WINAPI ProcessVertices(IDirect3DDevice9 *This, UINT s, UINT di, UINT n, IDirect3DVertexBuffer9 *dst,
                                      IDirect3DVertexDeclaration9 *decl, DWORD f)
{
    if (!dst)
        return D3DERR_INVALIDCALL;
    struct obj9 *o = (struct obj9 *)dst;
    DWORD fvf = o->r.fvf;
    if (decl)
        fvf = decl9_core(decl)->fvf;
    if (!fvf)
        return D3DERR_INVALIDCALL;
    return draw_hr(dc_process(&DEV(This)->dc, s, di, n, &o->r, fvf));
}

static HRESULT WINAPI CreateVertexDeclaration(IDirect3DDevice9 *This, const D3DVERTEXELEMENT9 *e,
                                              IDirect3DVertexDeclaration9 **out)
{
    return hr9(decl9_create(DEV(This), e, out));
}

static HRESULT WINAPI SetVertexDeclaration(IDirect3DDevice9 *This, IDirect3DVertexDeclaration9 *decl)
{
    struct dev9 *d = DEV(This);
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
    struct dev9 *d = DEV(This);
    dc_set_decl(&d->dc, NULL);
    dc_set_fvf(&d->dc, fvf);
    return D3D_OK;
}

static HRESULT WINAPI GetFVF(IDirect3DDevice9 *This, DWORD *fvf)
{
    struct dev9 *d = DEV(This);
    if (!fvf)
        return D3DERR_INVALIDCALL;
    *fvf = d->dc.st.decl ? d->dc.st.decl->fvf : d->dc.st.fvf;
    return D3D_OK;
}

static HRESULT WINAPI CreateVertexShader(IDirect3DDevice9 *This, const DWORD *code, IDirect3DVertexShader9 **out)
{
    return hr9(vsh9_create(DEV(This), code, out));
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

static HRESULT WINAPI SetVertexShaderConstantF(IDirect3DDevice9 *This, UINT r, const float *v, UINT n)
{
    if (!v && n)
        return D3DERR_INVALIDCALL;
    return hr9(dc_set_vsc(&DEV(This)->dc, 0, r, v, n));
}

static HRESULT WINAPI GetVertexShaderConstantF(IDirect3DDevice9 *This, UINT r, float *v, UINT n)
{
    if (!v && n)
        return D3DERR_INVALIDCALL;
    return hr9(dc_get_vsc(&DEV(This)->dc, 0, r, v, n));
}

static HRESULT WINAPI SetVertexShaderConstantI(IDirect3DDevice9 *This, UINT r, const int *v, UINT n)
{
    if (!v && n)
        return D3DERR_INVALIDCALL;
    return hr9(dc_set_vsc(&DEV(This)->dc, 1, r, v, n));
}

static HRESULT WINAPI GetVertexShaderConstantI(IDirect3DDevice9 *This, UINT r, int *v, UINT n)
{
    if (!v && n)
        return D3DERR_INVALIDCALL;
    return hr9(dc_get_vsc(&DEV(This)->dc, 1, r, v, n));
}

static HRESULT WINAPI SetVertexShaderConstantB(IDirect3DDevice9 *This, UINT r, const WINBOOL *v, UINT n)
{
    if (!v && n)
        return D3DERR_INVALIDCALL;
    return hr9(dc_set_vsc(&DEV(This)->dc, 2, r, v, n));
}

static HRESULT WINAPI GetVertexShaderConstantB(IDirect3DDevice9 *This, UINT r, WINBOOL *v, UINT n)
{
    if (!v && n)
        return D3DERR_INVALIDCALL;
    return hr9(dc_get_vsc(&DEV(This)->dc, 2, r, v, n));
}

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
    struct dev9 *d = DEV(This);
    if (n >= DC_STREAMS || !vb || !off || !stride)
        return D3DERR_INVALIDCALL;
    *vb = d->dc.st.vb[n];
    *off = d->dc.st.soffset[n];
    *stride = d->dc.st.stride[n];
    if (*vb)
        IDirect3DVertexBuffer9_AddRef(*vb);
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
    *ib = DEV(This)->dc.st.ib;
    if (*ib)
        IDirect3DIndexBuffer9_AddRef(*ib);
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
static HRESULT ps_const(void *dst, const void *src, UINT r, UINT n, UINT max, UINT size)
{
    if ((!src && n) || r >= max || n > max - r)
        return D3DERR_INVALIDCALL;
    memcpy(dst, src, n * size);
    return D3D_OK;
}

static HRESULT WINAPI SetPixelShaderConstantF(IDirect3DDevice9 *This, UINT r, const float *v, UINT n)
{
    return r < 224 ? ps_const(DEV(This)->psf[r], v, r, n, 224, 16) : D3DERR_INVALIDCALL;
}
static HRESULT WINAPI GetPixelShaderConstantF(IDirect3DDevice9 *This, UINT r, float *v, UINT n)
{
    return r < 224 ? ps_const(v, DEV(This)->psf[r], r, n, 224, 16) : D3DERR_INVALIDCALL;
}
static HRESULT WINAPI SetPixelShaderConstantI(IDirect3DDevice9 *This, UINT r, const int *v, UINT n)
{
    return r < 16 ? ps_const(DEV(This)->psi[r], v, r, n, 16, 16) : D3DERR_INVALIDCALL;
}
static HRESULT WINAPI GetPixelShaderConstantI(IDirect3DDevice9 *This, UINT r, int *v, UINT n)
{
    return r < 16 ? ps_const(v, DEV(This)->psi[r], r, n, 16, 16) : D3DERR_INVALIDCALL;
}
static HRESULT WINAPI SetPixelShaderConstantB(IDirect3DDevice9 *This, UINT r, const WINBOOL *v, UINT n)
{
    return r < 16 ? ps_const(&DEV(This)->psb[r], v, r, n, 16, 4) : D3DERR_INVALIDCALL;
}
static HRESULT WINAPI GetPixelShaderConstantB(IDirect3DDevice9 *This, UINT r, WINBOOL *v, UINT n)
{
    return r < 16 ? ps_const(v, &DEV(This)->psb[r], r, n, 16, 4) : D3DERR_INVALIDCALL;
}

static HRESULT WINAPI DrawRectPatch(IDirect3DDevice9 *This, UINT h, const float *s, const D3DRECTPATCH_INFO *i)
{
    return D3DERR_INVALIDCALL;
}
static HRESULT WINAPI DrawTriPatch(IDirect3DDevice9 *This, UINT h, const float *s, const D3DTRIPATCH_INFO *i)
{
    return D3DERR_INVALIDCALL;
}
static HRESULT WINAPI DeletePatch(IDirect3DDevice9 *This, UINT h) { return D3DERR_INVALIDCALL; }

static HRESULT WINAPI CreateQuery(IDirect3DDevice9 *This, D3DQUERYTYPE t, IDirect3DQuery9 **out)
{
    if (out)
        *out = NULL;
    return query9_create(DEV(This), t, out);
}

const IDirect3DDevice9Vtbl dev9_vt = {
    .QueryInterface = QueryInterface, .AddRef = AddRef, .Release = Release,
    .TestCooperativeLevel = TestCooperativeLevel, .GetAvailableTextureMem = GetAvailableTextureMem,
    .EvictManagedResources = EvictManagedResources, .GetDirect3D = GetDirect3D, .GetDeviceCaps = GetDeviceCaps_,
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
    .SetSamplerState = SetSamplerState, .ValidateDevice = ValidateDevice, .SetPaletteEntries = SetPaletteEntries_,
    .GetPaletteEntries = GetPaletteEntries_, .SetCurrentTexturePalette = SetCurrentTexturePalette,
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

HRESULT dev9_create(struct d3d9 *d3d, HWND focus, DWORD flags, D3DPRESENT_PARAMETERS *pp, IDirect3DDevice9 **out)
{
    D3DPRESENT_PARAMETERS np = *pp;
    struct be_params p;
    HRESULT hr = pp9_to_params(&np, focus, flags, &p);
    if (FAILED(hr))
        return hr;
    struct dev9 *d = mem_alloc(sizeof *d);
    if (!d)
        return E_OUTOFMEMORY;
    d->iface.lpVtbl = (IDirect3DDevice9Vtbl *)&dev9_vt;
    d->ref = 1;
    d->d3d = d3d;
    d->swvp = 1;
    hr = dc_init(&d->dc, &p, 9, &ops9);
    if (FAILED(hr)) {
        DCTRACE("CreateDevice: back end %x\n", (unsigned)hr);
        mem_free(d);
        return hr == DC_OUTOFMEMORY ? E_OUTOFMEMORY : hr == DC_OUTOFVIDEOMEMORY ? D3DERR_OUTOFVIDEOMEMORY
                                                                               : D3DERR_NOTAVAILABLE;
    }
    d->dc.swvp = 1;
    IDirect3D9_AddRef(&d3d->iface);
    d->cp.AdapterOrdinal = 0;
    d->cp.DeviceType = D3DDEVTYPE_HAL;
    d->cp.hFocusWindow = focus;
    d->cp.BehaviorFlags = flags;
    d->pp = np;
    *pp = np;
    hr = swap9_create(d, &np, 1, &d->swap);
    if (SUCCEEDED(hr))
        hr = implicit_surfaces(d);
    if (FAILED(hr)) {
        Release(&d->iface);
        return hr;
    }
    *out = &d->iface;
    return D3D_OK;
}
