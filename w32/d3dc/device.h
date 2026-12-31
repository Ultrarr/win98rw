/* IDirect3DDevice8/9: the methods the two front ends share. Included by
 * dev8.c and dev9.c, which hold the rest and the vtables.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef D3DC_DEVICE_H
#define D3DC_DEVICE_H

#define DEV(i) ((struct dev *)(i))

/* ------------------------------------------------- creation and lifetime */

static struct dc_res *res_of(void *o) { return &((struct obj *)o)->r; }
static const struct dc_ops ops = { res_of, obj_bind, obj_unbind };

/* a new reference to an object the device holds, for the program */
static void *held(void *obj)
{
    if (obj)
        IUnknown_AddRef((IUnknown *)obj);
    return obj;
}

static HRESULT WINAPI QueryInterface(DeviceIface *This, REFIID riid, void **out)
{
    return QUERY(&DX(IID_IDirect3DDevice));
}

static ULONG WINAPI AddRef(DeviceIface *This) { return (ULONG)InterlockedIncrement(&DEV(This)->ref); }

static void bind_surf(struct surf *s, int on)
{
    if (!s || s->implicit)
        return;
    (on ? obj_bind : obj_unbind)(s->container ? s->container : &s->o);
}

static void set_targets(struct dev *d, struct surf *rt, struct surf *ds)
{
    bind_surf(rt, 1);
    bind_surf(ds, 1);
    bind_surf(d->rt, 0);
    bind_surf(d->ds, 0);
    d->rt = rt;
    d->ds = ds;
}

/* some calls change the device while a state block is being recorded */
static struct dc_block *record_not(struct dc_dev *dc)
{
    struct dc_block *b = dc->recording;
    dc->recording = NULL;
    return b;
}
static void record_again(struct dc_dev *dc, struct dc_block *b) { dc->recording = b; }

/* the whole of a new target */
static void full_viewport(struct dev *d, const struct surf *rt)
{
    struct dc_block *b = record_not(&d->dc);
    dc_set_viewport(&d->dc, (const DWORD[6]){ 0, 0, rt->o.r.w, rt->o.r.h, 0, 0x3F800000 });
    if (D3D_VER == 9)
        dc_set_scissor(&d->dc, (const DWORD[4]){ 0, 0, rt->o.r.w, rt->o.r.h });
    record_again(&d->dc, b);
}

static struct surf *implicit_surface(struct dev *d, struct surf **slot, be_surf *bs, DWORD fmt, DWORD usage)
{
    if (!*slot)
        *slot = surf_new(d, 1);
    if (*slot)
        surf_set(*slot, bs, d->pp.BackBufferWidth, d->pp.BackBufferHeight, fmt, usage, D3DPOOL_DEFAULT);
    return *slot;
}

/* the implicit surfaces after CreateDevice or Reset */
static HRESULT implicit_surfaces(struct dev *d)
{
    struct surf *depth = NULL;
    UINT count = d->pp.Windowed ? d->pp.BackBufferCount : 1;
    for (UINT i = 0; i < count; i++) {
        if (!implicit_surface(d, &d->back[i], be_backbuffer(d->dc.be, i), d->pp.BackBufferFormat, D3DUSAGE_RENDERTARGET))
            return E_OUTOFMEMORY;
#if D3D_VER == 9
        d->back[i]->swap = d->swap;
#endif
    }
    if (be_depth(d->dc.be)) {
        depth = implicit_surface(d, &d->depth, be_depth(d->dc.be), d->pp.AutoDepthStencilFormat,
                                 D3DUSAGE_DEPTHSTENCIL);
        if (!depth)
            return E_OUTOFMEMORY;
    }
#if D3D_VER == 9
    d->swap->back = d->back[0];
    d->swap->pp = d->pp;
    d->swap->pp.hDeviceWindow = d->dc.params.hwnd;
#endif
    set_targets(d, d->back[0], depth);
    return D3D_OK;
}

#if D3D_VER == 8
static void free_shaders(struct dev *d);
#endif

static ULONG WINAPI Release(DeviceIface *This)
{
    struct dev *d = DEV(This);
    LONG r = InterlockedDecrement(&d->ref);
    if (r)
        return (ULONG)r;
    d->ref = 1;                         /* objects freed below may touch the device */
    dc_release_all(&d->dc);
    set_targets(d, NULL, NULL);
#if D3D_VER == 8
    free_shaders(d);
#else
    mem_free(d->swap);
#endif
    dc_free(&d->dc);
    for (int i = 0; i < 4; i++) {
        struct surf *s = i == 3 ? d->depth : d->back[i];
        if (s)
            priv_clear(&s->o.priv);
        mem_free(s);
    }
    d->d3d->iface.lpVtbl->Release(&d->d3d->iface);
    mem_free(d);
    return 0;
}

/* Direct3D computes in single precision and leaves the FPU so, unless the
 * program asked to keep its own setting */
static void set_fpu(DWORD flags)
{
    WORD cw = 0x7F;
    if (!(flags & D3DCREATE_FPU_PRESERVE))
        __asm__ volatile("fldcw %0" : : "m"(cw));
}

HRESULT dev_create(struct d3d *d3d, HWND focus, DWORD flags, D3DPRESENT_PARAMETERS *pp, DeviceIface **out)
{
    D3DPRESENT_PARAMETERS np = *pp;
    struct be_params p;
    HRESULT hr = pp_to_params(&np, focus, flags, &p);
    if (FAILED(hr))
        return hr;
    struct dev *d = mem_alloc(sizeof *d);
    if (!d)
        return E_OUTOFMEMORY;
    d->iface.lpVtbl = (DX_VTBL(IDirect3DDevice) *)&dev_vt;
    d->ref = 1;
    d->d3d = d3d;
    hr = dc_init(&d->dc, &p, D3D_VER, &ops);
    if (FAILED(hr)) {
        DCTRACE("CreateDevice: back end %x\n", (unsigned)hr);
        mem_free(d);
        return dc_create_result(hr);
    }
    d->dc.swvp = 1;
    d3d->iface.lpVtbl->AddRef(&d3d->iface);
    d->cp.AdapterOrdinal = 0;
    d->cp.DeviceType = D3DDEVTYPE_HAL;
    d->cp.hFocusWindow = focus;
    d->cp.BehaviorFlags = flags;
    set_fpu(flags);
    d->pp = np;
    pp_written(pp, &np);
#if D3D_VER == 9
    d->swvp = 1;
    hr = swap_create(d, &np, 1, &d->swap);
    if (SUCCEEDED(hr))
#endif
        hr = implicit_surfaces(d);
    if (FAILED(hr)) {
        Release(&d->iface);
        return hr;
    }
    *out = &d->iface;
    return D3D_OK;
}

static HRESULT WINAPI Reset(DeviceIface *This, D3DPRESENT_PARAMETERS *pp)
{
    struct dev *d = DEV(This);
    if (!pp)
        return D3DERR_INVALIDCALL;
    D3DPRESENT_PARAMETERS np = *pp;
    struct be_params p;
    HRESULT hr = pp_to_params(&np, d->cp.hFocusWindow, d->cp.BehaviorFlags, &p);
    if (SUCCEEDED(hr) && !np.Windowed && !mode_exists(&np))
        hr = D3DERR_INVALIDCALL;
    d->lost = 1;
    if (FAILED(hr))
        return hr;
    set_targets(d, d->back[0], d->depth);
    dc_release_all(&d->dc);
    ULONG refs = 0;
    for (int i = 0; i < 3; i++)
        if (d->back[i])
            refs += d->back[i]->o.c.ref;
    if (d->defaults || refs || (d->depth && d->depth->o.c.ref)) {
        DCTRACE("Reset: %u objects in the default pool, %u references to the back buffer\n", (unsigned)d->defaults,
                (unsigned)refs);
        be_target(d->dc.be, d->back[0]->o.r.surf, d->depth ? d->depth->o.r.surf : NULL);
        return D3D_VER == 8 ? D3DERR_DEVICELOST : D3DERR_INVALIDCALL;
    }
    hr = be_reset(d->dc.be, &p);
    if (FAILED(hr))
        return D3DERR_DEVICELOST;
    d->dc.params = p;
    d->lost = 0;
    set_fpu(d->cp.BehaviorFlags);
    d->pp = np;
    pp_written(pp, &np);
    d->dc.in_scene = 0;
    dc_defaults(&d->dc);
    return implicit_surfaces(d);
}

static HRESULT WINAPI Present(DeviceIface *This, const RECT *src, const RECT *dst, HWND w, const RGNDATA *dirty)
{
    struct dev *d = DEV(This);
    HRESULT hr = dc_present(&d->dc, src, dst, w);
    if (SUCCEEDED(hr) && d->pp.Windowed && d->pp.BackBufferCount > 1)
        for (UINT i = 0; i < d->pp.BackBufferCount; i++)
            d->back[i]->o.r.surf = be_backbuffer(d->dc.be, i);
    return dc_hr(hr);
}

/* ----------------------------------------------------- the device itself */

static HRESULT WINAPI TestCooperativeLevel(DeviceIface *This)
{
    HRESULT hr = be_coop(DEV(This)->dc.be);
    return SUCCEEDED(hr) && DEV(This)->lost ? D3DERR_DEVICENOTRESET : hr;
}

static UINT WINAPI GetAvailableTextureMem(DeviceIface *This) { return be_vidmem(DEV(This)->dc.be); }
static HRESULT WINAPI GetDirect3D(DeviceIface *This, D3DIface **out)
{
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = &DEV(This)->d3d->iface;
    (*out)->lpVtbl->AddRef(*out);
    return D3D_OK;
}

static HRESULT WINAPI Dev_GetDeviceCaps(DeviceIface *This, DX(D3DCAPS) *c)
{
    if (!c)
        return D3DERR_INVALIDCALL;
    return get_caps(c) ? D3D_OK : D3DERR_NOTAVAILABLE;
}

static HRESULT WINAPI GetCreationParameters(DeviceIface *This, D3DDEVICE_CREATION_PARAMETERS *p)
{
    if (!p)
        return D3DERR_INVALIDCALL;
    *p = DEV(This)->cp;
    return D3D_OK;
}

/* ours, and the system's, whose WM_MOUSEMOVE the program gets */
static void move_cursor(struct dev *d, int x, int y)
{
    POINT p;
    dc_move_cursor(&d->dc, x, y);
    if (GetCursorPos(&p) && (p.x != x || p.y != y))
        SetCursorPos(x, y);
}

static WINBOOL WINAPI ShowCursor_(DeviceIface *This, WINBOOL show)
{
    return dc_show_cursor(&DEV(This)->dc, show);
}

HRESULT display_mode(struct dev *d, const D3DPRESENT_PARAMETERS *pp, D3DDISPLAYMODE *m)
{
    if (!m)
        return D3DERR_INVALIDCALL;
    struct be_mode bm = { pp->BackBufferWidth, pp->BackBufferHeight, d->dc.params.fmt, pp->FullScreen_RefreshRateInHz };
    if (pp->Windowed && !be_desktop(&bm))
        return D3DERR_NOTAVAILABLE;
    m->Width = bm.w;
    m->Height = bm.h;
    m->RefreshRate = bm.refresh;
    m->Format = (D3DFORMAT)bm.fmt;
    return D3D_OK;
}

HRESULT raster_status(struct dev *d, D3DRASTER_STATUS *s)
{
    DWORD line;
    int vb;
    if (!s || !be_scanline(d->dc.be, &line, &vb))
        return D3DERR_INVALIDCALL;
    s->InVBlank = vb;
    s->ScanLine = line;
    return D3D_OK;
}

static void gamma_ramp(struct dev *d, D3DGAMMARAMP *r)
{
    if (r && !be_get_gamma(d->dc.be, (WORD *)r))
        for (int i = 0; i < 256; i++)
            r->red[i] = r->green[i] = r->blue[i] = (WORD)(i * 257);
}

static HRESULT give_surface(struct surf *s, SurfaceIface **out)
{
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = held(s);
    return s ? D3D_OK : DC_NOTFOUND;
}

static HRESULT WINAPI GetDepthStencilSurface(DeviceIface *This, SurfaceIface **out)
{
    return give_surface(DEV(This)->ds, out);
}

static HRESULT WINAPI DrawRectPatch(DeviceIface *This, UINT h, const float *s, const D3DRECTPATCH_INFO *i)
{
    return D3DERR_INVALIDCALL;
}
static HRESULT WINAPI DrawTriPatch(DeviceIface *This, UINT h, const float *s, const D3DTRIPATCH_INFO *i)
{
    return D3DERR_INVALIDCALL;
}
static HRESULT WINAPI DeletePatch(DeviceIface *This, UINT h) { return D3DERR_INVALIDCALL; }

/* ------------------------------------------------------- scene and state */

static HRESULT WINAPI BeginScene(DeviceIface *This)
{
    struct dev *d = DEV(This);
    if (d->dc.in_scene)
        return D3DERR_INVALIDCALL;
    HRESULT hr = be_scene(d->dc.be, 1);
    if (FAILED(hr))
        return hr == DC_DEVICELOST ? D3DERR_DEVICELOST : D3DERR_INVALIDCALL;
    d->dc.in_scene = 1;
    return D3D_OK;
}

static HRESULT WINAPI EndScene(DeviceIface *This)
{
    struct dev *d = DEV(This);
    if (!d->dc.in_scene)
        return D3DERR_INVALIDCALL;
    d->dc.in_scene = 0;
    be_scene(d->dc.be, 0);
    return D3D_OK;
}

static HRESULT WINAPI Clear(DeviceIface *This, DWORD n, const D3DRECT *r, DWORD f, D3DCOLOR c, float z, DWORD s)
{
    struct dev *d = DEV(This);
    if ((f & (D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL)) && !d->ds)
        return D3DERR_INVALIDCALL;
    if ((f & D3DCLEAR_STENCIL) && !fmt_find(d->ds->o.r.fmt)->stencil)
        return D3DERR_INVALIDCALL;
    if (n && !r) {
        if (d->dc.ver == 8)
            return D3DERR_INVALIDCALL;
        n = 0;                       /* D3D9 clears the whole viewport */
    }
    return dc_hr(dc_clear(&d->dc, n, (const RECT *)r, f, c, z, s));
}

/* D3D transform state numbers to the core's */
static int transform_index(D3DTRANSFORMSTATETYPE t)
{
    if (t == D3DTS_VIEW)
        return DCT_VIEW;
    if (t == D3DTS_PROJECTION)
        return DCT_PROJ;
    if (t >= D3DTS_TEXTURE0 && t <= D3DTS_TEXTURE7)
        return DCT_TEX0 + (t - D3DTS_TEXTURE0);
    if (t >= 256 && t <= 259)
        return t - 256;
    if (t >= 260 && t <= 511)
        return DCT_WORLDS + t - 256;
    return -1;
}

static HRESULT WINAPI SetTransform(DeviceIface *This, D3DTRANSFORMSTATETYPE t, const D3DMATRIX *m)
{
    int w = transform_index(t);
    if (!m)
        return D3DERR_INVALIDCALL;
    if (w >= 0)
        dc_set_transform(&DEV(This)->dc, (DWORD)w, &m->_11);
    return D3D_OK;
}

static HRESULT WINAPI GetTransform(DeviceIface *This, D3DTRANSFORMSTATETYPE t, D3DMATRIX *m)
{
    int w = transform_index(t);
    if (!m)
        return D3DERR_INVALIDCALL;
    if (w < 0) {
        memset(m, 0, sizeof *m);
        m->_11 = m->_22 = m->_33 = m->_44 = 1;
        return D3D_OK;
    }
    memcpy(m, dc_get_transform(&DEV(This)->dc, (DWORD)w), sizeof *m);
    return D3D_OK;
}

static HRESULT WINAPI MultiplyTransform(DeviceIface *This, D3DTRANSFORMSTATETYPE t, const D3DMATRIX *m)
{
    int w = transform_index(t);
    if (!m)
        return D3DERR_INVALIDCALL;
    if (w < 0)
        return D3D_OK;
    const float *a = dc_get_transform(&DEV(This)->dc, (DWORD)w), *n = &m->_11;
    float o[16];
    struct dc_block *b = record_not(&DEV(This)->dc);
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            o[i * 4 + j] = a[i * 4] * n[j] + a[i * 4 + 1] * n[4 + j] + a[i * 4 + 2] * n[8 + j] + a[i * 4 + 3] * n[12 + j];
    dc_set_transform(&DEV(This)->dc, (DWORD)w, o);
    record_again(&DEV(This)->dc, b);
    return D3D_OK;
}

static HRESULT WINAPI SetViewport(DeviceIface *This, const DX(D3DVIEWPORT) *v)
{
    struct dev *d = DEV(This);
    if (!v || !d->rt)
        return D3DERR_INVALIDCALL;
    if (D3D_VER == 9)                   /* takes any; the back end gets what is inside the target */
        return dc_hr(dc_set_viewport(&d->dc, (const DWORD *)v));
    if (!v->Width || !v->Height)
        return D3DERR_INVALIDCALL;
    const struct dc_res *rt = &d->rt->o.r;
    if (v->X > rt->w || v->Width > rt->w - v->X || v->Y > rt->h || v->Height > rt->h - v->Y)
        return D3DERR_INVALIDCALL;
    return dc_hr(dc_set_viewport(&d->dc, (const DWORD *)v));
}

static HRESULT WINAPI GetViewport(DeviceIface *This, DX(D3DVIEWPORT) *v)
{
    if (!v)
        return D3DERR_INVALIDCALL;
    memcpy(v, DEV(This)->dc.st.viewport, sizeof *v);
    return D3D_OK;
}

static HRESULT WINAPI SetMaterial(DeviceIface *This, const DX(D3DMATERIAL) *m)
{
    if (!m)
        return D3DERR_INVALIDCALL;
    dc_set_material(&DEV(This)->dc, (const float *)m);
    return D3D_OK;
}

static HRESULT WINAPI GetMaterial(DeviceIface *This, DX(D3DMATERIAL) *m)
{
    if (!m)
        return D3DERR_INVALIDCALL;
    memcpy(m, DEV(This)->dc.st.material, sizeof *m);
    return D3D_OK;
}

static HRESULT WINAPI SetLight(DeviceIface *This, DWORD i, const DX(D3DLIGHT) *l)
{
    if (!l)
        return D3DERR_INVALIDCALL;
    return dc_hr(dc_set_light(&DEV(This)->dc, i, (const float *)l));
}

static HRESULT WINAPI GetLight(DeviceIface *This, DWORD i, DX(D3DLIGHT) *l)
{
    if (!l)
        return D3DERR_INVALIDCALL;
    return dc_hr(dc_get_light(&DEV(This)->dc, i, (float *)l));
}

static HRESULT WINAPI LightEnable(DeviceIface *This, DWORD i, WINBOOL on)
{
    return dc_hr(dc_light_enable(&DEV(This)->dc, i, on));
}

static HRESULT WINAPI GetLightEnable(DeviceIface *This, DWORD i, WINBOOL *on)
{
    if (!on)
        return D3DERR_INVALIDCALL;
    return dc_hr(dc_get_light_enable(&DEV(This)->dc, i, on));
}

static HRESULT WINAPI SetClipPlane(DeviceIface *This, DWORD i, const float *p)
{
    if (D3D_VER == 9 && i >= 6)
        i = 5;                          /* Windows gives the last one */
    if (!p || i >= 6)
        return D3DERR_INVALIDCALL;
    dc_set_clip(&DEV(This)->dc, i, p);
    return D3D_OK;
}

static HRESULT WINAPI GetClipPlane(DeviceIface *This, DWORD i, float *p)
{
    if (D3D_VER == 9 && i >= 6)
        i = 5;
    if (!p || i >= 6)
        return D3DERR_INVALIDCALL;
    memcpy(p, DEV(This)->dc.st.clip[i], sizeof DEV(This)->dc.st.clip[i]);
    return D3D_OK;
}

static HRESULT WINAPI SetRenderState(DeviceIface *This, D3DRENDERSTATETYPE s, DWORD v)
{
    if ((DWORD)s >= DC_RS)
        return D3DERR_INVALIDCALL;
    dc_set_rs(&DEV(This)->dc, s, v);
    return D3D_OK;
}

static HRESULT WINAPI GetRenderState(DeviceIface *This, D3DRENDERSTATETYPE s, DWORD *v)
{
    if ((DWORD)s >= DC_RS || !v)
        return D3DERR_INVALIDCALL;
    *v = DEV(This)->dc.st.rs[s];
    return D3D_OK;
}

static HRESULT WINAPI SetClipStatus(DeviceIface *This, const DX(D3DCLIPSTATUS) *s)
{
    if (!s)
        return D3DERR_INVALIDCALL;
    DEV(This)->clipstatus = *s;
    return D3D_OK;
}

static HRESULT WINAPI GetClipStatus(DeviceIface *This, DX(D3DCLIPSTATUS) *s)
{
    if (!s)
        return D3DERR_INVALIDCALL;
    *s = DEV(This)->clipstatus;
    return D3D_OK;
}

static HRESULT WINAPI ValidateDevice(DeviceIface *This, DWORD *n)
{
    if (!n)
        return D3DERR_INVALIDCALL;
    HRESULT hr = dc_validate(&DEV(This)->dc, n);
    return SUCCEEDED(hr) ? D3D_OK : hr;
}

static HRESULT WINAPI Dev_SetPaletteEntries(DeviceIface *This, UINT n, const PALETTEENTRY *entries)
{
#if D3D_VER == 8
    /* Without ALPHAPALETTE the SE runtime accepts only opaque entries. */
    if (entries)
        for (UINT i = 0; i < 256; i++)
            if (entries[i].peFlags != 0xff)
                return D3DERR_INVALIDCALL;
#endif
    return dc_set_palette_entries(&DEV(This)->dc, n, entries);
}

static HRESULT WINAPI Dev_GetPaletteEntries(DeviceIface *This, UINT n, PALETTEENTRY *entries)
{
    return dc_get_palette_entries(&DEV(This)->dc, n, entries);
}

static HRESULT WINAPI SetCurrentTexturePalette(DeviceIface *This, UINT n)
{
    return dc_set_palette(&DEV(This)->dc, n);
}

static HRESULT WINAPI GetCurrentTexturePalette(DeviceIface *This, UINT *n)
{
    if (!n)
        return D3DERR_INVALIDCALL;
    *n = DEV(This)->dc.st.palette;
    return D3D_OK;
}

static HRESULT WINAPI DrawPrimitive(DeviceIface *This, D3DPRIMITIVETYPE pt, UINT start, UINT n)
{
    return dc_draw_result(__func__, dc_draw(&DEV(This)->dc, pt, start, n));
}

static HRESULT WINAPI DrawPrimitiveUP(DeviceIface *This, D3DPRIMITIVETYPE pt, UINT n, const void *v, UINT stride)
{
    struct dev *d = DEV(This);
    HRESULT hr = dc_draw_up(&d->dc, pt, n, v, stride);
    struct dc_block *b = record_not(&d->dc);
    dc_set_stream(&d->dc, 0, NULL, 0, 0);   /* as the documentation says */
    record_again(&d->dc, b);
    return dc_draw_result(__func__, hr);
}

static HRESULT WINAPI DrawIndexedPrimitiveUP(DeviceIface *This, D3DPRIMITIVETYPE pt, UINT minv, UINT nv, UINT n,
                                             const void *idx, D3DFORMAT f, const void *v, UINT stride)
{
    struct dev *d = DEV(This);
    if (f != D3DFMT_INDEX16 && f != D3DFMT_INDEX32)
        return D3DERR_INVALIDCALL;
    HRESULT hr = dc_draw_indexed_up(&d->dc, pt, minv, nv, n, idx, f == D3DFMT_INDEX32, v, stride);
    struct dc_block *b = record_not(&d->dc);
    dc_set_stream(&d->dc, 0, NULL, 0, 0);
    dc_set_indices(&d->dc, NULL, 0);
    record_again(&d->dc, b);
    return dc_draw_result(__func__, hr);
}

#endif
