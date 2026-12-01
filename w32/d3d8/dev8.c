/* D3D8.DLL: IDirect3DDevice8 on the common core.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "d3d8i.h"

#define DEV(i) ((struct dev8 *)(i))

static HRESULT hr8_(const char *f, HRESULT h)
{
    if (SUCCEEDED(h))
        return D3D_OK;
    DC_TRACE("d3d8: %s failed (%x)\n", f, (unsigned)h);
    return h;
}
#define hr8(h) hr8_(__func__, h)

/* ------------------------------------------------------------ core glue */

static struct dc_res *res_of8(void *o) { return &((struct obj8 *)o)->r; }
static void addref8(void *o) { obj_bind((struct obj8 *)o); }
static void release8(void *o) { obj_unbind((struct obj8 *)o); }
const struct dc_ops ops8 = { res_of8, addref8, release8 };

/* ---------------------------------------------------------------- IUnknown */

static HRESULT WINAPI QueryInterface(IDirect3DDevice8 *This, REFIID riid, void **out)
{
    if (!out)
        return E_POINTER;
    if (IsEqualGUID(riid, &IID_IUnknown) || IsEqualGUID(riid, &IID_IDirect3DDevice8)) {
        *out = This;
        IDirect3DDevice8_AddRef(This);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

static void set_targets(struct dev8 *d, struct surf8 *rt, struct surf8 *ds);

static ULONG WINAPI AddRef(IDirect3DDevice8 *This) { return (ULONG)InterlockedIncrement(&DEV(This)->ref); }

static void free_shaders(struct dev8 *d)
{
    for (DWORD i = 0; i < d->nvs; i++) {
        struct vs8 *v = &d->vs[i];
        if (v->vs) {
            if (--v->vs->ref <= 0) {
                vs_free(v->vs);
                if (v->vs->decl && --v->vs->decl->ref <= 0)
                    mem_free(v->vs->decl);
                mem_free(v->vs);
            }
        } else if (v->decl && --v->decl->ref <= 0) {
            mem_free(v->decl);
        }
        mem_free(v->tokens);
    }
    mem_free(d->vs);
    d->vs = NULL;
    d->nvs = 0;
}

static ULONG WINAPI Release(IDirect3DDevice8 *This)
{
    struct dev8 *d = DEV(This);
    LONG r = InterlockedDecrement(&d->ref);
    if (r)
        return (ULONG)r;
    /* what only the device still holds goes now */
    dc_release_all(&d->dc);
    set_targets(d, NULL, NULL);
    free_shaders(d);
    dc_free(&d->dc);
    if (d->back)
        mem_free(d->back);
    if (d->depth)
        mem_free(d->depth);
    mem_free(d->pal);
    IDirect3D8_Release(&d->d3d->iface);
    mem_free(d);
    return 0;
}

/* ------------------------------------------------------------- the device */

static HRESULT WINAPI TestCooperativeLevel(IDirect3DDevice8 *This) { return be_coop(DEV(This)->dc.be); }
static UINT WINAPI GetAvailableTextureMem(IDirect3DDevice8 *This) { return be_vidmem(DEV(This)->dc.be); }
static HRESULT WINAPI ResourceManagerDiscardBytes(IDirect3DDevice8 *This, DWORD n) { return D3D_OK; }

static HRESULT WINAPI GetDirect3D(IDirect3DDevice8 *This, IDirect3D8 **out)
{
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = &DEV(This)->d3d->iface;
    IDirect3D8_AddRef(*out);
    return D3D_OK;
}

static HRESULT WINAPI Dev_GetDeviceCaps(IDirect3DDevice8 *This, D3DCAPS8 *c)
{
    if (!c)
        return D3DERR_INVALIDCALL;
    return caps8(c) ? D3D_OK : D3DERR_NOTAVAILABLE;
}

static HRESULT WINAPI GetDisplayMode(IDirect3DDevice8 *This, D3DDISPLAYMODE *m)
{
    struct dev8 *d = DEV(This);
    if (!m)
        return D3DERR_INVALIDCALL;
    if (d->pp.Windowed) {
        struct be_mode bm;
        if (!be_desktop(&bm))
            return D3DERR_NOTAVAILABLE;
        m->Width = bm.w;
        m->Height = bm.h;
        m->RefreshRate = bm.refresh;
        m->Format = (D3DFORMAT)bm.fmt;
    } else {
        m->Width = d->pp.BackBufferWidth;
        m->Height = d->pp.BackBufferHeight;
        m->RefreshRate = d->pp.FullScreen_RefreshRateInHz;
        m->Format = (D3DFORMAT)d->dc.params.fmt;
    }
    return D3D_OK;
}

static HRESULT WINAPI GetCreationParameters(IDirect3DDevice8 *This, D3DDEVICE_CREATION_PARAMETERS *p)
{
    if (!p)
        return D3DERR_INVALIDCALL;
    *p = DEV(This)->cp;
    return D3D_OK;
}

/* the cursor: drawn by us on Present (D3DCURSORCAPS are 0) */
static HRESULT WINAPI SetCursorProperties(IDirect3DDevice8 *This, UINT x, UINT y, IDirect3DSurface8 *s)
{
    struct dev8 *d = DEV(This);
    if (!s)
        return D3DERR_INVALIDCALL;
    struct surf8 *c = surf8_from(s);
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

static void WINAPI SetCursorPosition(IDirect3DDevice8 *This, UINT x, UINT y, DWORD f)
{
    DEV(This)->cursor_x = (int)x;
    DEV(This)->cursor_y = (int)y;
}

static WINBOOL WINAPI ShowCursor_(IDirect3DDevice8 *This, WINBOOL show)
{
    struct dev8 *d = DEV(This);
    int o = d->cursor_on;
    d->cursor_on = show != 0;
    return o;
}

static HRESULT WINAPI CreateAdditionalSwapChain(IDirect3DDevice8 *This, D3DPRESENT_PARAMETERS *pp,
                                                IDirect3DSwapChain8 **out)
{
    return swap8_create(DEV(This), pp, out);
}

static void bind_surf(struct surf8 *s, int on)
{
    if (!s || s->implicit)
        return;
    struct obj8 *o = s->container ? s->container : &s->o;
    if (on)
        obj_bind(o);
    else
        obj_unbind(o);
}

static void set_targets(struct dev8 *d, struct surf8 *rt, struct surf8 *ds)
{
    bind_surf(rt, 1);
    bind_surf(ds, 1);
    bind_surf(d->rt, 0);
    bind_surf(d->ds, 0);
    d->rt = rt;
    d->ds = ds;
}

/* the implicit surfaces after CreateDevice or Reset */
static HRESULT implicit_surfaces(struct dev8 *d)
{
    if (!d->back)
        d->back = surf8_new(d, NULL, 0, 0, 0, 0, 0, 1);
    if (!d->back)
        return E_OUTOFMEMORY;
    d->back->o.r.surf = be_backbuffer(d->dc.be);
    d->back->o.r.w = d->pp.BackBufferWidth;
    d->back->o.r.h = d->pp.BackBufferHeight;
    d->back->o.r.fmt = d->pp.BackBufferFormat;
    d->back->o.r.usage = D3DUSAGE_RENDERTARGET;
    d->back->o.r.pool = D3DPOOL_DEFAULT;
    if (be_depth(d->dc.be)) {
        if (!d->depth)
            d->depth = surf8_new(d, NULL, 0, 0, 0, 0, 0, 1);
        if (!d->depth)
            return E_OUTOFMEMORY;
        d->depth->o.r.surf = be_depth(d->dc.be);
        d->depth->o.r.w = d->pp.BackBufferWidth;
        d->depth->o.r.h = d->pp.BackBufferHeight;
        d->depth->o.r.fmt = d->pp.AutoDepthStencilFormat;
        d->depth->o.r.usage = D3DUSAGE_DEPTHSTENCIL;
        d->depth->o.r.pool = D3DPOOL_DEFAULT;
    }
    set_targets(d, d->back, be_depth(d->dc.be) ? d->depth : NULL);
    return D3D_OK;
}

static HRESULT WINAPI Reset(IDirect3DDevice8 *This, D3DPRESENT_PARAMETERS *pp)
{
    struct dev8 *d = DEV(This);
    if (!pp)
        return D3DERR_INVALIDCALL;
    D3DPRESENT_PARAMETERS np = *pp;
    struct be_params p;
    HRESULT hr = pp_to_params(&np, d->cp.hFocusWindow, d->cp.BehaviorFlags, &p);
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
    d->cur_vs = 0;
    d->cur_ps = 0;
    return implicit_surfaces(d);
}

static HRESULT WINAPI Present(IDirect3DDevice8 *This, const RECT *src, const RECT *dst, HWND w, const RGNDATA *dirty)
{
    struct dev8 *d = DEV(This);
    if (d->cursor_on && d->cursor_set)
        be_draw_cursor(be_backbuffer(d->dc.be), d->cursor, d->cursor_w, d->cursor_h, d->cursor_x - d->cursor_hx,
                       d->cursor_y - d->cursor_hy);
    return hr8(be_present(d->dc.be, src, dst, w));
}

static HRESULT WINAPI GetBackBuffer(IDirect3DDevice8 *This, UINT i, D3DBACKBUFFER_TYPE t, IDirect3DSurface8 **out)
{
    struct dev8 *d = DEV(This);
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = NULL;
    if (i >= d->pp.BackBufferCount)
        return D3DERR_INVALIDCALL;
    *out = (IDirect3DSurface8 *)d->back;
    IDirect3DSurface8_AddRef(*out);
    return D3D_OK;
}

static HRESULT WINAPI GetRasterStatus(IDirect3DDevice8 *This, D3DRASTER_STATUS *s)
{
    DWORD line;
    int vb;
    if (!s)
        return D3DERR_INVALIDCALL;
    if (!be_scanline(DEV(This)->dc.be, &line, &vb))
        return D3DERR_INVALIDCALL;
    s->InVBlank = vb;
    s->ScanLine = line;
    return D3D_OK;
}

static void WINAPI SetGammaRamp(IDirect3DDevice8 *This, DWORD f, const D3DGAMMARAMP *r)
{
    if (r)
        be_gamma(DEV(This)->dc.be, (const WORD *)r);
}

static void WINAPI GetGammaRamp(IDirect3DDevice8 *This, D3DGAMMARAMP *r)
{
    if (r && !be_get_gamma(DEV(This)->dc.be, (WORD *)r))
        for (int i = 0; i < 256; i++)
            r->red[i] = r->green[i] = r->blue[i] = (WORD)(i * 257);
}

static HRESULT WINAPI CreateTexture(IDirect3DDevice8 *This, UINT w, UINT h, UINT l, DWORD u, D3DFORMAT f, D3DPOOL p,
                                    IDirect3DTexture8 **out)
{
    return tex8_create(DEV(This), w, h, l, u, f, p, out);
}

static HRESULT WINAPI CreateVolumeTexture(IDirect3DDevice8 *This, UINT w, UINT h, UINT dp, UINT l, DWORD u,
                                          D3DFORMAT f, D3DPOOL p, IDirect3DVolumeTexture8 **out)
{
    if (out)
        *out = NULL;
    return D3DERR_INVALIDCALL;          /* no volume textures (TextureCaps) */
}

static HRESULT WINAPI CreateCubeTexture(IDirect3DDevice8 *This, UINT e, UINT l, DWORD u, D3DFORMAT f, D3DPOOL p,
                                        IDirect3DCubeTexture8 **out)
{
    if (out)
        *out = NULL;
    return D3DERR_INVALIDCALL;          /* no cube maps (TextureCaps) */
}

static HRESULT WINAPI CreateVertexBuffer(IDirect3DDevice8 *This, UINT n, DWORD u, DWORD fvf, D3DPOOL p,
                                         IDirect3DVertexBuffer8 **out)
{
    return buf8_create(DEV(This), 0, n, u, fvf, p, (void **)out);
}

static HRESULT WINAPI CreateIndexBuffer(IDirect3DDevice8 *This, UINT n, DWORD u, D3DFORMAT f, D3DPOOL p,
                                        IDirect3DIndexBuffer8 **out)
{
    return buf8_create(DEV(This), 1, n, u, f, p, (void **)out);
}

static HRESULT WINAPI CreateRenderTarget(IDirect3DDevice8 *This, UINT w, UINT h, D3DFORMAT f, D3DMULTISAMPLE_TYPE ms,
                                         WINBOOL lock, IDirect3DSurface8 **out)
{
    if (ms != D3DMULTISAMPLE_NONE)
        return D3DERR_INVALIDCALL;
    return surf8_create(DEV(This), w, h, f, BE_TARGET, D3DUSAGE_RENDERTARGET, D3DPOOL_DEFAULT, out);
}

static HRESULT WINAPI CreateDepthStencilSurface(IDirect3DDevice8 *This, UINT w, UINT h, D3DFORMAT f,
                                                D3DMULTISAMPLE_TYPE ms, IDirect3DSurface8 **out)
{
    if (ms != D3DMULTISAMPLE_NONE || !depth_ok(f))
        return D3DERR_INVALIDCALL;
    return surf8_create(DEV(This), w, h, f, BE_DEPTH, D3DUSAGE_DEPTHSTENCIL, D3DPOOL_DEFAULT, out);
}

static HRESULT WINAPI CreateImageSurface(IDirect3DDevice8 *This, UINT w, UINT h, D3DFORMAT f, IDirect3DSurface8 **out)
{
    return surf8_create(DEV(This), w, h, f, BE_PLAIN, 0, D3DPOOL_SYSTEMMEM, out);
}

static HRESULT WINAPI CopyRects(IDirect3DDevice8 *This, IDirect3DSurface8 *src, const RECT *rects, UINT n,
                                IDirect3DSurface8 *dst, const POINT *pts)
{
    if (!src || !dst || src == dst)
        return D3DERR_INVALIDCALL;
    struct surf8 *s = surf8_from(src), *t = surf8_from(dst);
    if (s->o.r.fmt != t->o.r.fmt)
        return D3DERR_INVALIDCALL;
    if (!rects || !n) {
        RECT r = { 0, 0, (LONG)s->o.r.w, (LONG)s->o.r.h };
        RECT o = r;
        if (pts)
            rc_off(&o, pts[0].x, pts[0].y);
        return hr8(be_copy(t->o.r.surf, &o, s->o.r.surf, &r, 0));
    }
    for (UINT i = 0; i < n; i++) {
        RECT o = rects[i];
        if (pts)
            rc_set(&o, pts[i].x, pts[i].y, pts[i].x + rects[i].right - rects[i].left,
                   pts[i].y + rects[i].bottom - rects[i].top);
        HRESULT hr = be_copy(t->o.r.surf, &o, s->o.r.surf, &rects[i], 0);
        if (FAILED(hr))
            return hr;
    }
    return D3D_OK;
}

static HRESULT WINAPI UpdateTexture(IDirect3DDevice8 *This, IDirect3DBaseTexture8 *src, IDirect3DBaseTexture8 *dst)
{
    if (!src || !dst)
        return D3DERR_INVALIDCALL;
    struct tex8 *s = (struct tex8 *)src, *t = (struct tex8 *)dst;
    if (s->o.r.type != RES_TEXTURE || t->o.r.type != RES_TEXTURE || s->o.r.fmt != t->o.r.fmt ||
        s->o.r.pool != D3DPOOL_SYSTEMMEM || t->o.r.pool != D3DPOOL_DEFAULT || s->o.r.levels < t->o.r.levels)
        return D3DERR_INVALIDCALL;
    DWORD skip = 0;
    while (skip < s->o.r.levels && s->levels[skip]->o.r.w > t->o.r.w)
        skip++;
    for (DWORD i = 0; i < t->o.r.levels && i + skip < s->o.r.levels; i++) {
        HRESULT hr = be_copy(t->levels[i]->o.r.surf, NULL, s->levels[i + skip]->o.r.surf, NULL, 0);
        if (FAILED(hr))
            return hr;
    }
    return D3D_OK;
}

static HRESULT WINAPI GetFrontBuffer(IDirect3DDevice8 *This, IDirect3DSurface8 *dst)
{
    struct dev8 *d = DEV(This);
    if (!dst || surf8_from(dst)->o.r.fmt != D3DFMT_A8R8G8B8)
        return D3DERR_INVALIDCALL;
    be_surf *f = d->pp.Windowed ? be_front(d->dc.be) : be_front(d->dc.be);
    return hr8(be_copy(surf8_from(dst)->o.r.surf, NULL, f, NULL, 0));
}

static void full_viewport(struct dev8 *d, struct surf8 *rt)
{
    DWORD vp[6] = { 0, 0, rt->o.r.w, rt->o.r.h, 0, 0x3F800000 };
    dc_set_viewport(&d->dc, vp);
}

static HRESULT WINAPI SetRenderTarget(IDirect3DDevice8 *This, IDirect3DSurface8 *rt, IDirect3DSurface8 *ds)
{
    struct dev8 *d = DEV(This);
    struct surf8 *r = rt ? surf8_from(rt) : d->rt, *z = ds ? surf8_from(ds) : NULL;
    if (!(r->o.r.usage & D3DUSAGE_RENDERTARGET))
        return D3DERR_INVALIDCALL;
    if (z && (!(z->o.r.usage & D3DUSAGE_DEPTHSTENCIL) || z->o.r.w < r->o.r.w || z->o.r.h < r->o.r.h))
        return D3DERR_INVALIDCALL;
    HRESULT hr = be_target(d->dc.be, r->o.r.surf, z ? z->o.r.surf : NULL);
    if (FAILED(hr))
        return D3DERR_INVALIDCALL;
    int changed = r != d->rt;
    set_targets(d, r, z);
    if (changed)
        full_viewport(d, r);
    return D3D_OK;
}

static HRESULT WINAPI GetRenderTarget(IDirect3DDevice8 *This, IDirect3DSurface8 **out)
{
    struct dev8 *d = DEV(This);
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = (IDirect3DSurface8 *)d->rt;
    if (*out)
        IDirect3DSurface8_AddRef(*out);
    return d->rt ? D3D_OK : D3DERR_NOTFOUND_;
}

static HRESULT WINAPI GetDepthStencilSurface(IDirect3DDevice8 *This, IDirect3DSurface8 **out)
{
    struct dev8 *d = DEV(This);
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = (IDirect3DSurface8 *)d->ds;
    if (*out)
        IDirect3DSurface8_AddRef(*out);
    return d->ds ? D3D_OK : D3DERR_NOTFOUND_;
}

static HRESULT WINAPI BeginScene(IDirect3DDevice8 *This)
{
    struct dev8 *d = DEV(This);
    if (d->dc.in_scene)
        return D3DERR_INVALIDCALL;
    HRESULT hr = be_scene(d->dc.be, 1);
    if (FAILED(hr))
        return hr == DC_DEVICELOST ? D3DERR_DEVICELOST : D3DERR_INVALIDCALL;
    d->dc.in_scene = 1;
    return D3D_OK;
}

static HRESULT WINAPI EndScene(IDirect3DDevice8 *This)
{
    struct dev8 *d = DEV(This);
    if (!d->dc.in_scene)
        return D3DERR_INVALIDCALL;
    d->dc.in_scene = 0;
    be_scene(d->dc.be, 0);
    return D3D_OK;
}

static HRESULT WINAPI Clear(IDirect3DDevice8 *This, DWORD n, const D3DRECT *r, DWORD f, D3DCOLOR c, float z, DWORD s)
{
    struct dev8 *d = DEV(This);
    if ((f & (D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL)) && !d->ds)
        return D3DERR_INVALIDCALL;
    if ((f & D3DCLEAR_STENCIL) && !fmt_find(d->ds->o.r.fmt)->stencil)
        return D3DERR_INVALIDCALL;
    if (n && !r)
        return D3DERR_INVALIDCALL;
    return hr8(be_clear(d->dc.be, n, (const RECT *)r, f, c, z, s));
}

/* D3D8 transform state numbers to the core's */
static int ts8(D3DTRANSFORMSTATETYPE t)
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

static HRESULT WINAPI SetTransform(IDirect3DDevice8 *This, D3DTRANSFORMSTATETYPE t, const D3DMATRIX *m)
{
    int w = ts8(t);
    if (!m)
        return D3DERR_INVALIDCALL;
    if (w >= 0)
        dc_set_transform(&DEV(This)->dc, (DWORD)w, &m->_11);
    return D3D_OK;
}

static HRESULT WINAPI GetTransform(IDirect3DDevice8 *This, D3DTRANSFORMSTATETYPE t, D3DMATRIX *m)
{
    int w = ts8(t);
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

static HRESULT WINAPI MultiplyTransform(IDirect3DDevice8 *This, D3DTRANSFORMSTATETYPE t, const D3DMATRIX *m)
{
    int w = ts8(t);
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

static HRESULT WINAPI SetViewport(IDirect3DDevice8 *This, const D3DVIEWPORT8 *v)
{
    struct dev8 *d = DEV(This);
    if (!v || !d->rt || v->X + v->Width > d->rt->o.r.w || v->Y + v->Height > d->rt->o.r.h || !v->Width ||
        !v->Height)
        return D3DERR_INVALIDCALL;
    return hr8(dc_set_viewport(&d->dc, (const DWORD *)v));
}

static HRESULT WINAPI GetViewport(IDirect3DDevice8 *This, D3DVIEWPORT8 *v)
{
    if (!v)
        return D3DERR_INVALIDCALL;
    memcpy(v, DEV(This)->dc.st.viewport, sizeof *v);
    return D3D_OK;
}

static HRESULT WINAPI SetMaterial(IDirect3DDevice8 *This, const D3DMATERIAL8 *m)
{
    if (!m)
        return D3DERR_INVALIDCALL;
    dc_set_material(&DEV(This)->dc, (const float *)m);
    return D3D_OK;
}

static HRESULT WINAPI GetMaterial(IDirect3DDevice8 *This, D3DMATERIAL8 *m)
{
    if (!m)
        return D3DERR_INVALIDCALL;
    memcpy(m, DEV(This)->dc.st.material, sizeof *m);
    return D3D_OK;
}

static HRESULT WINAPI SetLight(IDirect3DDevice8 *This, DWORD i, const D3DLIGHT8 *l)
{
    if (!l)
        return D3DERR_INVALIDCALL;
    return hr8(dc_set_light(&DEV(This)->dc, i, (const float *)l));
}

static HRESULT WINAPI GetLight(IDirect3DDevice8 *This, DWORD i, D3DLIGHT8 *l)
{
    if (!l)
        return D3DERR_INVALIDCALL;
    return hr8(dc_get_light(&DEV(This)->dc, i, (float *)l));
}

static HRESULT WINAPI LightEnable(IDirect3DDevice8 *This, DWORD i, WINBOOL on)
{
    return hr8(dc_light_enable(&DEV(This)->dc, i, on));
}

static HRESULT WINAPI GetLightEnable(IDirect3DDevice8 *This, DWORD i, WINBOOL *on)
{
    if (!on)
        return D3DERR_INVALIDCALL;
    return hr8(dc_get_light_enable(&DEV(This)->dc, i, on));
}

static HRESULT WINAPI SetClipPlane(IDirect3DDevice8 *This, DWORD i, const float *p)
{
    if (!p || i >= 6)
        return D3DERR_INVALIDCALL;
    dc_set_clip(&DEV(This)->dc, i, p);
    return D3D_OK;
}

static HRESULT WINAPI GetClipPlane(IDirect3DDevice8 *This, DWORD i, float *p)
{
    if (!p || i >= 6)
        return D3DERR_INVALIDCALL;
    memcpy(p, DEV(This)->dc.st.clip[i], 16);
    return D3D_OK;
}

static HRESULT WINAPI SetRenderState(IDirect3DDevice8 *This, D3DRENDERSTATETYPE s, DWORD v)
{
    if ((DWORD)s >= DC_RS)
        return D3DERR_INVALIDCALL;
    dc_set_rs(&DEV(This)->dc, s, v);
    return D3D_OK;
}

static HRESULT WINAPI GetRenderState(IDirect3DDevice8 *This, D3DRENDERSTATETYPE s, DWORD *v)
{
    if ((DWORD)s >= DC_RS || !v)
        return D3DERR_INVALIDCALL;
    *v = DEV(This)->dc.st.rs[s];
    return D3D_OK;
}

/* state blocks: tokens are the block's handle */
static struct dc_block *find_block(struct dev8 *d, DWORD h, struct dc_block ***link)
{
    for (struct dc_block **b = &d->dc.blocks; *b; b = &(*b)->next)
        if ((*b)->handle == h) {
            if (link)
                *link = b;
            return *b;
        }
    return NULL;
}

static DWORD add_block(struct dev8 *d, struct dc_block *b)
{
    b->handle = d->dc.next_block++;
    b->next = d->dc.blocks;
    d->dc.blocks = b;
    return b->handle;
}

static HRESULT WINAPI BeginStateBlock(IDirect3DDevice8 *This) { return hr8(dc_begin_block(&DEV(This)->dc)); }

static HRESULT WINAPI EndStateBlock(IDirect3DDevice8 *This, DWORD *tok)
{
    struct dev8 *d = DEV(This);
    if (!tok || !d->dc.recording)
        return D3DERR_INVALIDCALL;
    *tok = add_block(d, dc_end_block(&d->dc));
    return D3D_OK;
}

static HRESULT WINAPI ApplyStateBlock(IDirect3DDevice8 *This, DWORD tok)
{
    struct dev8 *d = DEV(This);
    struct dc_block *b = find_block(d, tok, NULL);
    if (!b || d->dc.recording)
        return D3DERR_INVALIDCALL;
    dc_block_apply(&d->dc, b);
    return D3D_OK;
}

static HRESULT WINAPI CaptureStateBlock(IDirect3DDevice8 *This, DWORD tok)
{
    struct dev8 *d = DEV(This);
    struct dc_block *b = find_block(d, tok, NULL);
    if (!b || d->dc.recording)
        return D3DERR_INVALIDCALL;
    dc_block_capture(&d->dc, b);
    return D3D_OK;
}

static HRESULT WINAPI DeleteStateBlock(IDirect3DDevice8 *This, DWORD tok)
{
    struct dev8 *d = DEV(This);
    struct dc_block **link, *b = find_block(d, tok, &link);
    if (!b)
        return D3DERR_INVALIDCALL;
    *link = b->next;
    dc_block_free(&d->dc, b);
    return D3D_OK;
}

static HRESULT WINAPI CreateStateBlock(IDirect3DDevice8 *This, D3DSTATEBLOCKTYPE t, DWORD *tok)
{
    struct dev8 *d = DEV(This);
    if (!tok || t < D3DSBT_ALL || t > D3DSBT_VERTEXSTATE || d->dc.recording)
        return D3DERR_INVALIDCALL;
    struct dc_block *b = dc_block_new(&d->dc, t);
    if (!b)
        return E_OUTOFMEMORY;
    *tok = add_block(d, b);
    return D3D_OK;
}

static HRESULT WINAPI SetClipStatus(IDirect3DDevice8 *This, const D3DCLIPSTATUS8 *s)
{
    if (!s)
        return D3DERR_INVALIDCALL;
    DEV(This)->clipstatus = *s;
    return D3D_OK;
}

static HRESULT WINAPI GetClipStatus(IDirect3DDevice8 *This, D3DCLIPSTATUS8 *s)
{
    if (!s)
        return D3DERR_INVALIDCALL;
    *s = DEV(This)->clipstatus;
    return D3D_OK;
}

static HRESULT WINAPI GetTexture(IDirect3DDevice8 *This, DWORD st, IDirect3DBaseTexture8 **out)
{
    if (!out || st >= DC_STAGES)
        return D3DERR_INVALIDCALL;
    *out = DEV(This)->dc.st.tex[st];
    if (*out)
        IDirect3DBaseTexture8_AddRef(*out);
    return D3D_OK;
}

static HRESULT WINAPI SetTexture(IDirect3DDevice8 *This, DWORD st, IDirect3DBaseTexture8 *t)
{
    if (st >= DC_STAGES)
        return D3DERR_INVALIDCALL;
    return hr8(dc_set_texture(&DEV(This)->dc, st, t));
}

/* D3D8 keeps the sampler states with the stage states */
static int samp8(DWORD t)
{
    switch (t) {
    case D3DTSS_ADDRESSU: return 1;
    case D3DTSS_ADDRESSV: return 2;
    case D3DTSS_ADDRESSW: return 3;
    case D3DTSS_BORDERCOLOR: return 4;
    case D3DTSS_MAGFILTER: return 5;
    case D3DTSS_MINFILTER: return 6;
    case D3DTSS_MIPFILTER: return 7;
    case D3DTSS_MIPMAPLODBIAS: return 8;
    case D3DTSS_MAXMIPLEVEL: return 9;
    case D3DTSS_MAXANISOTROPY: return 10;
    }
    return 0;
}

static HRESULT WINAPI GetTextureStageState(IDirect3DDevice8 *This, DWORD st, D3DTEXTURESTAGESTATETYPE t, DWORD *v)
{
    struct dev8 *d = DEV(This);
    if (!v || st >= DC_STAGES || (DWORD)t >= DC_TSS)
        return D3DERR_INVALIDCALL;
    int s = samp8(t);
    *v = s ? d->dc.st.samp[st][s] : d->dc.st.tss[st][t];
    return D3D_OK;
}

static HRESULT WINAPI SetTextureStageState(IDirect3DDevice8 *This, DWORD st, D3DTEXTURESTAGESTATETYPE t, DWORD v)
{
    struct dev8 *d = DEV(This);
    if (st >= DC_STAGES || (DWORD)t >= DC_TSS)
        return D3DERR_INVALIDCALL;
    int s = samp8(t);
    if (s)
        dc_set_samp(&d->dc, st, (DWORD)s, v);
    else
        dc_set_tss(&d->dc, st, t, v);
    return D3D_OK;
}

static HRESULT WINAPI ValidateDevice(IDirect3DDevice8 *This, DWORD *n)
{
    if (!n)
        return D3DERR_INVALIDCALL;
    HRESULT hr = be_validate(DEV(This)->dc.be, n);
    return SUCCEEDED(hr) ? D3D_OK : hr;
}

static HRESULT WINAPI GetInfo(IDirect3DDevice8 *This, DWORD id, void *p, DWORD n) { return S_FALSE; }

static PALETTEENTRY *palette(struct dev8 *d, UINT n, int grow)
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

static HRESULT WINAPI Dev_SetPaletteEntries(IDirect3DDevice8 *This, UINT n, const PALETTEENTRY *e)
{
    PALETTEENTRY *p = palette(DEV(This), n, 1);
    if (!e || !p)
        return D3DERR_INVALIDCALL;
    memcpy(p, e, sizeof(PALETTEENTRY) * 256);
    return D3D_OK;
}

static HRESULT WINAPI Dev_GetPaletteEntries(IDirect3DDevice8 *This, UINT n, PALETTEENTRY *e)
{
    PALETTEENTRY *p = palette(DEV(This), n, 0);
    if (!e || !p)
        return D3DERR_INVALIDCALL;
    memcpy(e, p, sizeof(PALETTEENTRY) * 256);
    return D3D_OK;
}

static HRESULT WINAPI SetCurrentTexturePalette(IDirect3DDevice8 *This, UINT n)
{
    if (!palette(DEV(This), n, 0))
        return D3DERR_INVALIDCALL;
    DEV(This)->dc.st.palette = n;
    return D3D_OK;
}

static HRESULT WINAPI GetCurrentTexturePalette(IDirect3DDevice8 *This, UINT *n)
{
    if (!n)
        return D3DERR_INVALIDCALL;
    *n = DEV(This)->dc.st.palette;
    return D3D_OK;
}

static HRESULT draw_hr_(const char *f, HRESULT h)
{
    if (SUCCEEDED(h))
        return D3D_OK;
    DC_TRACE("d3d8: %s failed (%x)\n", f, (unsigned)h);
    return h == DC_OUTOFMEMORY ? E_OUTOFMEMORY : D3DERR_INVALIDCALL;
}
#define draw_hr(h) draw_hr_(__func__, h)

static HRESULT WINAPI DrawPrimitive(IDirect3DDevice8 *This, D3DPRIMITIVETYPE pt, UINT start, UINT n)
{
    return draw_hr(dc_draw(&DEV(This)->dc, pt, start, n));
}

static HRESULT WINAPI DrawIndexedPrimitive(IDirect3DDevice8 *This, D3DPRIMITIVETYPE pt, UINT minv, UINT nv, UINT start,
                                           UINT n)
{
    struct dev8 *d = DEV(This);
    return draw_hr(dc_draw_indexed(&d->dc, pt, d->dc.st.base_vertex, minv, nv, start, n));
}

static HRESULT WINAPI DrawPrimitiveUP(IDirect3DDevice8 *This, D3DPRIMITIVETYPE pt, UINT n, const void *v, UINT stride)
{
    struct dev8 *d = DEV(This);
    HRESULT hr = dc_draw_up(&d->dc, pt, n, v, stride);
    dc_set_stream(&d->dc, 0, NULL, 0, 0);   /* as the documentation says */
    return draw_hr(hr);
}

static HRESULT WINAPI DrawIndexedPrimitiveUP(IDirect3DDevice8 *This, D3DPRIMITIVETYPE pt, UINT minv, UINT nv, UINT n,
                                             const void *idx, D3DFORMAT f, const void *v, UINT stride)
{
    struct dev8 *d = DEV(This);
    if (f != D3DFMT_INDEX16 && f != D3DFMT_INDEX32)
        return D3DERR_INVALIDCALL;
    HRESULT hr = dc_draw_indexed_up(&d->dc, pt, minv, nv, n, idx, f == D3DFMT_INDEX32, v, stride);
    dc_set_stream(&d->dc, 0, NULL, 0, 0);
    dc_set_indices(&d->dc, NULL, 0);
    return draw_hr(hr);
}

static HRESULT WINAPI ProcessVertices(IDirect3DDevice8 *This, UINT s, UINT di, UINT n, IDirect3DVertexBuffer8 *dst,
                                      DWORD f)
{
    if (!dst)
        return D3DERR_INVALIDCALL;
    struct obj8 *o = (struct obj8 *)dst;
    return draw_hr(dc_process(&DEV(This)->dc, s, di, n, &o->r, o->r.fvf));
}

/* ----------------------------------------------------- vertex shaders */

/* the D3D8 declaration tokens (D3DVSD_*) -> elements; D3DVSDE_* registers
 * give fixed function its meaning */
static const BYTE reg_usage[17][2] = {
    { DU_POSITION, 0 }, { DU_BLENDWEIGHT, 0 }, { DU_BLENDINDICES, 0 }, { DU_NORMAL, 0 }, { DU_PSIZE, 0 },
    { DU_COLOR, 0 }, { DU_COLOR, 1 }, { DU_TEXCOORD, 0 }, { DU_TEXCOORD, 1 }, { DU_TEXCOORD, 2 },
    { DU_TEXCOORD, 3 }, { DU_TEXCOORD, 4 }, { DU_TEXCOORD, 5 }, { DU_TEXCOORD, 6 }, { DU_TEXCOORD, 7 },
    { DU_POSITION, 1 }, { DU_NORMAL, 1 },
};

static struct dc_decl *parse_decl(const DWORD *t, DWORD *ntok)
{
    struct dc_decl *d = mem_alloc(sizeof *d);
    if (!d)
        return NULL;
    d->ref = 1;
    int stream = 0;
    WORD off = 0;
    DWORD i = 0;
    for (; i < 4096; i++) {
        DWORD k = t[i];
        DWORD type = k >> 29;
        if (k == 0xFFFFFFFF || type == 7)
            break;
        switch (type) {
        case 0:                         /* NOP */
            break;
        case 1:                         /* STREAM */
            if (k & 0x10000000)
                goto bad;               /* tessellator stream */
            stream = (int)(k & 15);
            off = 0;
            break;
        case 2:                         /* STREAMDATA */
            if (k & 0x10000000) {       /* SKIP */
                off = (WORD)(off + ((k >> 16) & 15) * 4);
                break;
            }
            {
                DWORD dt = (k >> 16) & 15, reg = k & 31;
                if (dt > DT_SHORT4 || reg >= 17 || d->n >= DECL_MAX)
                    goto bad;
                struct dc_elem *e = &d->e[d->n++];
                e->stream = (BYTE)stream;
                e->type = (BYTE)dt;
                e->reg = (BYTE)reg;
                e->usage = reg_usage[reg][0];
                e->index = reg_usage[reg][1];
                e->offset = off;
                off = (WORD)(off + decl_size(dt));
            }
            break;
        case 3:                         /* TESSELLATOR */
            goto bad;
        case 4: {                       /* CONSTMEM */
            DWORD cnt = (k >> 25) & 15, addr = k & 127;
            if (d->nconst || cnt > 16 || addr + cnt > 96)
                goto bad;
            d->const_base = (int)addr;
            d->nconst = (int)cnt;
            memcpy(d->defconst, &t[i + 1], cnt * 16);
            i += cnt * 4;
            break;
        }
        case 5: {                       /* EXT: skip its data */
            i += (k >> 24) & 31;
            break;
        }
        default:
            goto bad;
        }
    }
    if (i >= 4096)
        goto bad;
    *ntok = i + 1;
    decl_finish(d);
    return d;
bad:
    mem_free(d);
    return NULL;
}

static HRESULT WINAPI CreateVertexShader(IDirect3DDevice8 *This, const DWORD *decl, const DWORD *code, DWORD *h,
                                         DWORD usage)
{
    struct dev8 *d = DEV(This);
    if (!decl || !h)
        return D3DERR_INVALIDCALL;
    DWORD ntok = 0;
    struct dc_decl *dl = parse_decl(decl, &ntok);
    if (!dl)
        return D3DERR_INVALIDCALL;
    struct dc_vs *vs = NULL;
    if (code) {
        const char *err = NULL;
        vs = mem_alloc(sizeof *vs);
        if (!vs || vs_create(vs, code, 0xFFFE0101, &err)) {
            DCTRACE("CreateVertexShader: %s\n", err ? err : "out of memory");
            mem_free(vs);
            mem_free(dl);
            return D3DERR_INVALIDCALL;
        }
        vs->ref = 1;
        vs->decl = dl;                  /* the shader owns the declaration's reference */
    }
    /* a free slot (handle 0 is never used) */
    DWORD i;
    for (i = 1; i < d->nvs; i++)
        if (!d->vs[i].vs && !d->vs[i].decl)
            break;
    if (i >= d->nvs) {
        DWORD n = d->nvs ? d->nvs * 2 : 16;
        struct vs8 *t = mem_alloc(sizeof *t * n);
        if (!t) {
            if (vs) {
                vs_free(vs);
                mem_free(vs);
            }
            mem_free(dl);
            return E_OUTOFMEMORY;
        }
        if (d->vs) {
            memcpy(t, d->vs, sizeof *t * d->nvs);
            mem_free(d->vs);
        }
        d->vs = t;
        i = d->nvs ? d->nvs : 1;
        d->nvs = n;
    }
    struct vs8 *v = &d->vs[i];
    v->vs = vs;
    v->decl = dl;
    v->tokens = mem_alloc(ntok * 4);
    if (v->tokens) {
        memcpy(v->tokens, decl, ntok * 4);
        v->ntokens = ntok;
    }
    *h = i << 1 | 1;
    return D3D_OK;
}

static struct vs8 *vs_of(struct dev8 *d, DWORD h)
{
    if (!(h & 1))
        return NULL;
    DWORD i = h >> 1;
    if (!i || i >= d->nvs || (!d->vs[i].vs && !d->vs[i].decl))
        return NULL;
    return &d->vs[i];
}

static HRESULT WINAPI SetVertexShader(IDirect3DDevice8 *This, DWORD h)
{
    struct dev8 *d = DEV(This);
    if (h & 1) {
        struct vs8 *v = vs_of(d, h);
        if (!v)
            return D3DERR_INVALIDCALL;
        if (v->vs) {
            dc_set_vs(&d->dc, v->vs);
            dc_set_decl(&d->dc, NULL);
        } else {
            dc_set_vs(&d->dc, NULL);
            dc_set_decl(&d->dc, v->decl);
        }
        dc_set_fvf(&d->dc, 0);
    } else {
        dc_set_vs(&d->dc, NULL);
        dc_set_decl(&d->dc, NULL);
        dc_set_fvf(&d->dc, h);
    }
    d->cur_vs = h;
    return D3D_OK;
}

static HRESULT WINAPI GetVertexShader(IDirect3DDevice8 *This, DWORD *h)
{
    if (!h)
        return D3DERR_INVALIDCALL;
    *h = DEV(This)->cur_vs;
    return D3D_OK;
}

static HRESULT WINAPI DeleteVertexShader(IDirect3DDevice8 *This, DWORD h)
{
    struct dev8 *d = DEV(This);
    struct vs8 *v = vs_of(d, h);
    if (!v)
        return D3DERR_INVALIDCALL;
    if (v->vs) {
        if (--v->vs->ref <= 0) {
            vs_free(v->vs);
            if (v->vs->decl && --v->vs->decl->ref <= 0)
                mem_free(v->vs->decl);
            mem_free(v->vs);
        }
    } else if (--v->decl->ref <= 0) {
        mem_free(v->decl);
    }
    mem_free(v->tokens);
    memset(v, 0, sizeof *v);
    if (d->cur_vs == h)
        d->cur_vs = 0;
    return D3D_OK;
}

static HRESULT WINAPI SetVertexShaderConstant(IDirect3DDevice8 *This, DWORD r, const void *v, DWORD n)
{
    if (!v || r + n > 96)
        return D3DERR_INVALIDCALL;
    return hr8(dc_set_vsc(&DEV(This)->dc, 0, r, v, n));
}

static HRESULT WINAPI GetVertexShaderConstant(IDirect3DDevice8 *This, DWORD r, void *v, DWORD n)
{
    if (!v || r + n > 96)
        return D3DERR_INVALIDCALL;
    return hr8(dc_get_vsc(&DEV(This)->dc, 0, r, v, n));
}

static HRESULT copy_out(const void *src, DWORD size, void *data, DWORD *n)
{
    if (!n)
        return D3DERR_INVALIDCALL;
    if (!data) {
        *n = size;
        return D3D_OK;
    }
    if (*n < size) {
        *n = size;
        return D3DERR_MOREDATA;
    }
    memcpy(data, src, size);
    *n = size;
    return D3D_OK;
}

static HRESULT WINAPI GetVertexShaderDeclaration(IDirect3DDevice8 *This, DWORD h, void *data, DWORD *n)
{
    struct vs8 *v = vs_of(DEV(This), h);
    if (!v || !v->tokens)
        return D3DERR_INVALIDCALL;
    return copy_out(v->tokens, v->ntokens * 4, data, n);
}

static HRESULT WINAPI GetVertexShaderFunction(IDirect3DDevice8 *This, DWORD h, void *data, DWORD *n)
{
    struct vs8 *v = vs_of(DEV(This), h);
    if (!v)
        return D3DERR_INVALIDCALL;
    if (!v->vs) {
        if (n)
            *n = 0;
        return D3D_OK;
    }
    return copy_out(v->vs->code, v->vs->code_len * 4, data, n);
}

static HRESULT WINAPI SetStreamSource(IDirect3DDevice8 *This, UINT n, IDirect3DVertexBuffer8 *vb, UINT stride)
{
    if (n >= 16)
        return D3DERR_INVALIDCALL;
    dc_set_stream(&DEV(This)->dc, n, vb, 0, stride);
    return D3D_OK;
}

static HRESULT WINAPI GetStreamSource(IDirect3DDevice8 *This, UINT n, IDirect3DVertexBuffer8 **vb, UINT *stride)
{
    struct dev8 *d = DEV(This);
    if (n >= 16 || !vb || !stride)
        return D3DERR_INVALIDCALL;
    *vb = d->dc.st.vb[n];
    *stride = d->dc.st.stride[n];
    if (*vb)
        IDirect3DVertexBuffer8_AddRef(*vb);
    return D3D_OK;
}

static HRESULT WINAPI SetIndices(IDirect3DDevice8 *This, IDirect3DIndexBuffer8 *ib, UINT base)
{
    dc_set_indices(&DEV(This)->dc, ib, (int)base);
    return D3D_OK;
}

static HRESULT WINAPI GetIndices(IDirect3DDevice8 *This, IDirect3DIndexBuffer8 **ib, UINT *base)
{
    struct dev8 *d = DEV(This);
    if (!ib || !base)
        return D3DERR_INVALIDCALL;
    *ib = d->dc.st.ib;
    *base = (UINT)d->dc.st.base_vertex;
    if (*ib)
        IDirect3DIndexBuffer8_AddRef(*ib);
    return D3D_OK;
}

/* no pixel shaders: PixelShaderVersion is 0, as on DX7 class hardware */
static HRESULT WINAPI CreatePixelShader(IDirect3DDevice8 *This, const DWORD *code, DWORD *h)
{
    if (h)
        *h = 0;
    return D3DERR_INVALIDCALL;
}

static HRESULT WINAPI SetPixelShader(IDirect3DDevice8 *This, DWORD h)
{
    if (h)
        return D3DERR_INVALIDCALL;
    DEV(This)->cur_ps = 0;
    return D3D_OK;
}

static HRESULT WINAPI GetPixelShader(IDirect3DDevice8 *This, DWORD *h)
{
    if (!h)
        return D3DERR_INVALIDCALL;
    *h = DEV(This)->cur_ps;
    return D3D_OK;
}

static HRESULT WINAPI DeletePixelShader(IDirect3DDevice8 *This, DWORD h) { return D3DERR_INVALIDCALL; }

static HRESULT WINAPI SetPixelShaderConstant(IDirect3DDevice8 *This, DWORD r, const void *v, DWORD n)
{
    if (!v || r + n > 8)
        return D3DERR_INVALIDCALL;
    memcpy(DEV(This)->psc[r], v, n * 16);
    return D3D_OK;
}

static HRESULT WINAPI GetPixelShaderConstant(IDirect3DDevice8 *This, DWORD r, void *v, DWORD n)
{
    if (!v || r + n > 8)
        return D3DERR_INVALIDCALL;
    memcpy(v, DEV(This)->psc[r], n * 16);
    return D3D_OK;
}

static HRESULT WINAPI GetPixelShaderFunction(IDirect3DDevice8 *This, DWORD h, void *d, DWORD *n) { return D3DERR_INVALIDCALL; }

static HRESULT WINAPI DrawRectPatch(IDirect3DDevice8 *This, UINT h, const float *s, const D3DRECTPATCH_INFO *i)
{
    return D3DERR_INVALIDCALL;
}
static HRESULT WINAPI DrawTriPatch(IDirect3DDevice8 *This, UINT h, const float *s, const D3DTRIPATCH_INFO *i)
{
    return D3DERR_INVALIDCALL;
}
static HRESULT WINAPI DeletePatch(IDirect3DDevice8 *This, UINT h) { return D3DERR_INVALIDCALL; }

const IDirect3DDevice8Vtbl dev8_vt = {
    QueryInterface, AddRef, Release, TestCooperativeLevel, GetAvailableTextureMem, ResourceManagerDiscardBytes,
    GetDirect3D, Dev_GetDeviceCaps, GetDisplayMode, GetCreationParameters, SetCursorProperties, SetCursorPosition,
    ShowCursor_, CreateAdditionalSwapChain, Reset, Present, GetBackBuffer, GetRasterStatus, SetGammaRamp,
    GetGammaRamp, CreateTexture, CreateVolumeTexture, CreateCubeTexture, CreateVertexBuffer, CreateIndexBuffer,
    CreateRenderTarget, CreateDepthStencilSurface, CreateImageSurface, CopyRects, UpdateTexture, GetFrontBuffer,
    SetRenderTarget, GetRenderTarget, GetDepthStencilSurface, BeginScene, EndScene, Clear, SetTransform,
    GetTransform, MultiplyTransform, SetViewport, GetViewport, SetMaterial, GetMaterial, SetLight, GetLight,
    LightEnable, GetLightEnable, SetClipPlane, GetClipPlane, SetRenderState, GetRenderState, BeginStateBlock,
    EndStateBlock, ApplyStateBlock, CaptureStateBlock, DeleteStateBlock, CreateStateBlock, SetClipStatus,
    GetClipStatus, GetTexture, SetTexture, GetTextureStageState, SetTextureStageState, ValidateDevice, GetInfo,
    Dev_SetPaletteEntries, Dev_GetPaletteEntries, SetCurrentTexturePalette, GetCurrentTexturePalette, DrawPrimitive,
    DrawIndexedPrimitive, DrawPrimitiveUP, DrawIndexedPrimitiveUP, ProcessVertices, CreateVertexShader,
    SetVertexShader, GetVertexShader, DeleteVertexShader, SetVertexShaderConstant, GetVertexShaderConstant,
    GetVertexShaderDeclaration, GetVertexShaderFunction, SetStreamSource, GetStreamSource, SetIndices, GetIndices,
    CreatePixelShader, SetPixelShader, GetPixelShader, DeletePixelShader, SetPixelShaderConstant,
    GetPixelShaderConstant, GetPixelShaderFunction, DrawRectPatch, DrawTriPatch, DeletePatch,
};

HRESULT dev8_create(struct d3d8 *d3d, HWND focus, DWORD flags, D3DPRESENT_PARAMETERS *pp, IDirect3DDevice8 **out)
{
    D3DPRESENT_PARAMETERS np = *pp;
    struct be_params p;
    HRESULT hr = pp_to_params(&np, focus, flags, &p);
    if (FAILED(hr))
        return hr;
    struct dev8 *d = mem_alloc(sizeof *d);
    if (!d)
        return E_OUTOFMEMORY;
    d->iface.lpVtbl = (IDirect3DDevice8Vtbl *)&dev8_vt;
    d->ref = 1;
    d->d3d = d3d;
    d->dc.swvp = 1;
    hr = dc_init(&d->dc, &p, 8, &ops8);
    if (FAILED(hr)) {
        DCTRACE("CreateDevice: back end %x\n", (unsigned)hr);
        mem_free(d);
        return hr == DC_OUTOFMEMORY ? E_OUTOFMEMORY : hr == DC_OUTOFVIDEOMEMORY ? D3DERR_OUTOFVIDEOMEMORY
                                                                               : D3DERR_NOTAVAILABLE;
    }
    d->dc.swvp = 1;
    IDirect3D8_AddRef(&d3d->iface);
    d->cp.AdapterOrdinal = 0;
    d->cp.DeviceType = D3DDEVTYPE_HAL;
    d->cp.hFocusWindow = focus;
    d->cp.BehaviorFlags = flags;
    d->pp = np;
    *pp = np;
    hr = implicit_surfaces(d);
    if (FAILED(hr)) {
        Release(&d->iface);
        return hr;
    }
    *out = &d->iface;
    return D3D_OK;
}
