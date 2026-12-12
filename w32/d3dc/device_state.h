/* Shared IDirect3DDevice8/9 methods, compiled with each front end's
 * actual SDK types. The vtables and version-specific methods stay in
 * dev8.c and dev9.c.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef D3DC_DEVICE_STATE_H
#define D3DC_DEVICE_STATE_H

static HRESULT WINAPI BeginScene(DeviceIface *This)
{
    DeviceImpl *d = DEV(This);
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
    DeviceImpl *d = DEV(This);
    if (!d->dc.in_scene)
        return D3DERR_INVALIDCALL;
    d->dc.in_scene = 0;
    be_scene(d->dc.be, 0);
    return D3D_OK;
}

static HRESULT WINAPI Clear(DeviceIface *This, DWORD n, const D3DRECT *r, DWORD f, D3DCOLOR c, float z, DWORD s)
{
    DeviceImpl *d = DEV(This);
    if ((f & (D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL)) && !d->ds)
        return D3DERR_INVALIDCALL;
    if ((f & D3DCLEAR_STENCIL) && !fmt_find(d->ds->o.r.fmt)->stencil)
        return D3DERR_INVALIDCALL;
    if (n && !r) {
        if (d->dc.ver == 8)
            return D3DERR_INVALIDCALL;
        n = 0;                       /* D3D9 clears the whole viewport */
    }
    return dc_hr(be_clear(d->dc.be, n, (const RECT *)r, f, c, z, s));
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
    const float *a = dc_get_transform(&DEV(This)->dc, (DWORD)w), *b = &m->_11;
    float o[16];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            o[i * 4 + j] = a[i * 4] * b[j] + a[i * 4 + 1] * b[4 + j] + a[i * 4 + 2] * b[8 + j] + a[i * 4 + 3] * b[12 + j];
    dc_set_transform(&DEV(This)->dc, (DWORD)w, o);
    return D3D_OK;
}

static HRESULT WINAPI SetViewport(DeviceIface *This, const DeviceViewport *v)
{
    DeviceImpl *d = DEV(This);
    if (!v || !d->rt || !v->Width || !v->Height)
        return D3DERR_INVALIDCALL;
    const struct dc_res *rt = &d->rt->o.r;
    if (v->X > rt->w || v->Width > rt->w - v->X || v->Y > rt->h || v->Height > rt->h - v->Y)
        return D3DERR_INVALIDCALL;
    return dc_hr(dc_set_viewport(&d->dc, (const DWORD *)v));
}

static HRESULT WINAPI GetViewport(DeviceIface *This, DeviceViewport *v)
{
    if (!v)
        return D3DERR_INVALIDCALL;
    memcpy(v, DEV(This)->dc.st.viewport, sizeof *v);
    return D3D_OK;
}

static HRESULT WINAPI SetMaterial(DeviceIface *This, const DeviceMaterial *m)
{
    if (!m)
        return D3DERR_INVALIDCALL;
    dc_set_material(&DEV(This)->dc, (const float *)m);
    return D3D_OK;
}

static HRESULT WINAPI GetMaterial(DeviceIface *This, DeviceMaterial *m)
{
    if (!m)
        return D3DERR_INVALIDCALL;
    memcpy(m, DEV(This)->dc.st.material, sizeof *m);
    return D3D_OK;
}

static HRESULT WINAPI SetLight(DeviceIface *This, DWORD i, const DeviceLight *l)
{
    if (!l)
        return D3DERR_INVALIDCALL;
    return dc_hr(dc_set_light(&DEV(This)->dc, i, (const float *)l));
}

static HRESULT WINAPI GetLight(DeviceIface *This, DWORD i, DeviceLight *l)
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
    if (!p || i >= 6)
        return D3DERR_INVALIDCALL;
    dc_set_clip(&DEV(This)->dc, i, p);
    return D3D_OK;
}

static HRESULT WINAPI GetClipPlane(DeviceIface *This, DWORD i, float *p)
{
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

static HRESULT WINAPI SetClipStatus(DeviceIface *This, const DeviceClipStatus *s)
{
    if (!s)
        return D3DERR_INVALIDCALL;
    DEV(This)->clipstatus = *s;
    return D3D_OK;
}

static HRESULT WINAPI GetClipStatus(DeviceIface *This, DeviceClipStatus *s)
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
    HRESULT hr = be_validate(DEV(This)->dc.be, n);
    return SUCCEEDED(hr) ? D3D_OK : hr;
}

static HRESULT WINAPI Dev_SetPaletteEntries(DeviceIface *This, UINT n, const PALETTEENTRY *entries)
{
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
    DeviceImpl *d = DEV(This);
    HRESULT hr = dc_draw_up(&d->dc, pt, n, v, stride);
    dc_set_stream(&d->dc, 0, NULL, 0, 0);   /* as the documentation says */
    return dc_draw_result(__func__, hr);
}

static HRESULT WINAPI DrawIndexedPrimitiveUP(DeviceIface *This, D3DPRIMITIVETYPE pt, UINT minv, UINT nv, UINT n,
                                             const void *idx, D3DFORMAT f, const void *v, UINT stride)
{
    DeviceImpl *d = DEV(This);
    if (f != D3DFMT_INDEX16 && f != D3DFMT_INDEX32)
        return D3DERR_INVALIDCALL;
    HRESULT hr = dc_draw_indexed_up(&d->dc, pt, minv, nv, n, idx, f == D3DFMT_INDEX32, v, stride);
    dc_set_stream(&d->dc, 0, NULL, 0, 0);
    dc_set_indices(&d->dc, NULL, 0);
    return dc_draw_result(__func__, hr);
}

#endif
