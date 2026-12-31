/* D3D9.DLL: surfaces, textures, vertex and index buffers, swap chains.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "d3d9i.h"
#include "../d3dc/resource.h"

static D3DRESOURCETYPE WINAPI s_GetType(IDirect3DSurface9 *This) { return D3DRTYPE_SURFACE; }

static HRESULT WINAPI s_GetDC(IDirect3DSurface9 *This, HDC *dc)
{
    struct surf *s = surf_from(This);
    if (!dc)
        return D3DERR_INVALIDCALL;
    const struct fmt_info *f = fmt_find(s->o.r.fmt);
    if (s->o.r.lock_count || s->dc || !f || (f->flags & FI_DEPTH) || f->bpp < 16 ||
        (s->o.r.fmt != D3DFMT_R5G6B5 && s->o.r.fmt != D3DFMT_X1R5G5B5 && s->o.r.fmt != D3DFMT_R8G8B8 &&
         s->o.r.fmt != D3DFMT_X8R8G8B8))
        return D3DERR_INVALIDCALL;
    if (FAILED(be_getdc(s->o.r.surf, dc)))
        return D3DERR_INVALIDCALL;
    s->dc = *dc;
    return D3D_OK;
}

static HRESULT WINAPI s_ReleaseDC(IDirect3DSurface9 *This, HDC dc)
{
    struct surf *s = surf_from(This);
    if (!s->dc || dc != s->dc)
        return D3DERR_INVALIDCALL;
    be_releasedc(s->o.r.surf, dc);
    s->dc = NULL;
    return D3D_OK;
}

const IDirect3DSurface9Vtbl surf_vt = {
    s_QueryInterface, s_AddRef, s_Release, RESOURCE_METHODS, s_GetType, s_GetContainer, s_GetDesc, s_LockRect,
    s_UnlockRect, s_GetDC, s_ReleaseDC,
};

static HRESULT WINAPI t_SetAutoGenFilterType(IDirect3DTexture9 *This, D3DTEXTUREFILTERTYPE f)
{
    struct tex *t = TEX(This);
    if (f == D3DTEXF_NONE || f > D3DTEXF_ANISOTROPIC)
        return D3DERR_INVALIDCALL;
    if (!(t->o.r.usage & D3DUSAGE_AUTOGENMIPMAP))
        return D3DERR_INVALIDCALL;
    t->autogen = f;
    tex_autogen(t);
    return D3D_OK;
}

static D3DTEXTUREFILTERTYPE WINAPI t_GetAutoGenFilterType(IDirect3DTexture9 *This)
{
    struct tex *t = TEX(This);
    return t->o.r.usage & D3DUSAGE_AUTOGENMIPMAP ? (D3DTEXTUREFILTERTYPE)t->autogen : D3DTEXF_NONE;
}

/* AUTOGENMIPMAP: the hidden levels from level 0, each from the one above */
void tex_autogen(struct tex *t)
{
    if (!(t->o.r.usage & D3DUSAGE_AUTOGENMIPMAP))
        return;
    for (DWORD i = 1; i < t->o.r.levels * t->faces; i++)
        if (i % t->o.r.levels)
            be_copy(t->levels[i].o.r.surf, NULL, t->levels[i - 1].o.r.surf, NULL, t->autogen != D3DTEXF_POINT);
}

static void WINAPI t_GenerateMipSubLevels(IDirect3DTexture9 *This) { tex_autogen(TEX(This)); }

const IDirect3DTexture9Vtbl tex_vt = {
    t_QueryInterface, (void *)child_AddRef, (void *)obj_Release, RESOURCE_METHODS, t_GetType, t_SetLOD, t_GetLOD,
    t_GetLevelCount, t_SetAutoGenFilterType, t_GetAutoGenFilterType, t_GenerateMipSubLevels, t_GetLevelDesc,
    t_GetSurfaceLevel, t_LockRect, t_UnlockRect, t_AddDirtyRect,
};

const IDirect3DCubeTexture9Vtbl cube_vt = {
    ct_QueryInterface, (void *)child_AddRef, (void *)obj_Release, RESOURCE_METHODS, ct_GetType, (void *)t_SetLOD,
    (void *)t_GetLOD, (void *)t_GetLevelCount, (void *)t_SetAutoGenFilterType, (void *)t_GetAutoGenFilterType,
    (void *)t_GenerateMipSubLevels, ct_GetLevelDesc, ct_GetCubeMapSurface, ct_LockRect, ct_UnlockRect, ct_AddDirtyRect,
};

const IDirect3DVolumeTexture9Vtbl voltex_vt = {
    vt_QueryInterface, (void *)child_AddRef, (void *)obj_Release, RESOURCE_METHODS, vt_GetType, (void *)t_SetLOD,
    (void *)t_GetLOD, (void *)t_GetLevelCount, (void *)t_SetAutoGenFilterType, (void *)t_GetAutoGenFilterType,
    (void *)t_GenerateMipSubLevels, vt_GetLevelDesc, vt_GetVolumeLevel, vt_LockBox, vt_UnlockBox, vt_AddDirtyBox,
};

const IDirect3DVolume9Vtbl vol_vt = {
    v_QueryInterface, v_AddRef, v_Release, (void *)child_GetDevice, (void *)o_SetPrivateData,
    (void *)o_GetPrivateData, (void *)o_FreePrivateData, v_GetContainer, v_GetDesc, v_LockBox, v_UnlockBox,
};

static HRESULT WINAPI sc_Present(IDirect3DSwapChain9 *This, const RECT *src, const RECT *dst, HWND w,
                                 const RGNDATA *dirty, DWORD flags)
{
    struct swap *s = SWAP(This);
    if (s->implicit)
        return IDirect3DDevice9_Present(&s->c.dev->iface, src, dst, w, dirty);
    return swap_present(s, src, dst, w);
}

static HRESULT WINAPI sc_GetFrontBufferData(IDirect3DSwapChain9 *This, IDirect3DSurface9 *dst)
{
    struct swap *s = SWAP(This);
    if (!dst || surf_from(dst)->o.r.fmt != D3DFMT_A8R8G8B8)
        return D3DERR_INVALIDCALL;
    be_surf *f = s->implicit ? be_front(s->c.dev->dc.be) : s->back->o.r.surf;
    return dc_hr(be_copy(surf_from(dst)->o.r.surf, NULL, f, NULL, 0));
}

static HRESULT WINAPI sc_GetBackBuffer(IDirect3DSwapChain9 *This, UINT i, D3DBACKBUFFER_TYPE t, IDirect3DSurface9 **out)
{
    struct swap *s = SWAP(This);
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = NULL;
    if (i >= s->pp.BackBufferCount)
        return D3DERR_INVALIDCALL;
    *out = (IDirect3DSurface9 *)(s->implicit && s->pp.Windowed ? s->c.dev->back[i] : s->back);
    IDirect3DSurface9_AddRef(*out);
    return D3D_OK;
}

static HRESULT WINAPI sc_GetRasterStatus(IDirect3DSwapChain9 *This, D3DRASTER_STATUS *r)
{
    return raster_status(SWAP(This)->c.dev, r);
}

static HRESULT WINAPI sc_GetDisplayMode(IDirect3DSwapChain9 *This, D3DDISPLAYMODE *m)
{
    return display_mode(SWAP(This)->c.dev, &SWAP(This)->pp, m);
}

static HRESULT WINAPI sc_GetPresentParameters(IDirect3DSwapChain9 *This, D3DPRESENT_PARAMETERS *pp)
{
    if (!pp)
        return D3DERR_INVALIDCALL;
    *pp = SWAP(This)->pp;
    return D3D_OK;
}

const IDirect3DSwapChain9Vtbl swap_vt = {
    sc_QueryInterface, (void *)child_AddRef, sc_Release, sc_Present, sc_GetFrontBufferData, sc_GetBackBuffer,
    sc_GetRasterStatus, sc_GetDisplayMode, (void *)child_GetDevice, sc_GetPresentParameters,
};
