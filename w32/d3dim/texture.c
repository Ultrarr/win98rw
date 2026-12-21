/* D3DIM.DLL for win98rw: textures.
 *
 * A texture is a DirectDraw surface. Drivers know it by its DX7 surface
 * handle (lpSurfMore->dwSurfaceHandle), given out here the first time the
 * surface is used for 3D and announced to the driver with CreateSurfaceEx;
 * DestroySurface tells the driver when the surface goes. The old
 * interfaces' D3DTEXTUREHANDLE is the same number (our choice: any
 * non-zero value is valid for them).
 *
 * IDirect3DTexture and IDirect3DTexture2 are interfaces of the surface:
 * their reference counts are the surface's.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "d3di.h"

/* A vacant slot has a NULL surface and links to the next vacant handle.
 * Handles are one-based, so zero ends the list. */
static struct handle_slot {
    LPDDRAWI_DDRAWSURFACE_LCL lcl;
    DWORD next;
} *handles;
static DWORD nhandles, maxhandles, free_handle;

LPDDRAWI_DDRAWSURFACE_LCL tex_lcl(DWORD h)
{
    return h && h <= nhandles ? handles[h - 1].lcl : NULL;
}

HRESULT tex_notify(LPDDRAWI_DDRAWSURFACE_LCL lcl)
{
    DDHAL_CREATESURFACEEXDATA cs = { 0, NULL, lcl, DD_OK };
    sw_rgb.CreateSurfaceEx(&cs);
    return cs.ddRVal;
}

static void release_handle(LPDDRAWI_DDRAWSURFACE_LCL lcl, DWORD h)
{
    lcl->lpSurfMore->dwSurfaceHandle = 0;
    handles[h - 1].lcl = NULL;
    handles[h - 1].next = free_handle;
    free_handle = h;
}

DWORD tex_handle(LPDDRAWI_DDRAWSURFACE_LCL lcl)
{
    if (!lcl)
        return 0;
    if (lcl->lpSurfMore->dwSurfaceHandle)
        return lcl->lpSurfMore->dwSurfaceHandle;
    DWORD h = free_handle;
    if (h)
        free_handle = handles[h - 1].next;
    else {
        if (nhandles == maxhandles) {
            DWORD m = maxhandles ? maxhandles * 2 : 64;
            struct handle_slot *n = mem_alloc(m * sizeof *n);
            if (!n)
                return 0;
            if (handles) {
                memcpy(n, handles, nhandles * sizeof *n);
                mem_free(handles);
            }
            handles = n;
            maxhandles = m;
        }
        h = ++nhandles;
    }
    handles[h - 1].lcl = lcl;
    lcl->lpSurfMore->dwSurfaceHandle = h;
    if (FAILED(tex_notify(lcl))) {
        release_handle(lcl, h);
        return 0;
    }
    return h;
}

HRESULT tex_swap_handles(LPDDRAWI_DDRAWSURFACE_LCL a, LPDDRAWI_DDRAWSURFACE_LCL b)
{
    DWORD ha = tex_handle(a), hb = tex_handle(b);
    if (!ha || !hb)
        return DDERR_OUTOFMEMORY;
    if (ha == hb)
        return D3D_OK;
    /* Both driver slots already exist. Rebind them in place so neither
     * the order of the arguments nor other vacant slots affect the pair. */
    handles[ha - 1].lcl = b;
    handles[hb - 1].lcl = a;
    a->lpSurfMore->dwSurfaceHandle = hb;
    b->lpSurfMore->dwSurfaceHandle = ha;
    tex_notify(a);
    tex_notify(b);
    return D3D_OK;
}

void tex_surface_gone(LPDDRAWI_DDRAWSURFACE_LCL lcl)
{
    DWORD h = lcl->lpSurfMore->dwSurfaceHandle;
    if (tex_lcl(h) != lcl)
        return;
    legacy_surface_gone(lcl);
    DDHAL_DESTROYSURFACEDATA d = { NULL, lcl, DD_OK, NULL };
    sw_rgb.DestroySurface(&d);
    release_handle(lcl, h);
}

/* ----------------------------------------------------- the interfaces */

const IDirect3DTextureVtbl tex1_vt;
const IDirect3DTexture2Vtbl tex2_vt;

static struct texture *tex_from(void *iface)
{
    if (!iface)
        return NULL;
    const void *vt = *(const void **)iface;
    if (vt == &tex1_vt) return CONTAINING_RECORD(iface, struct texture, i1);
    if (vt == &tex2_vt) return CONTAINING_RECORD(iface, struct texture, i2);
    return NULL;
}

LPDDRAWI_DDRAWSURFACE_LCL tex_lcl_of(void *iface)
{
    struct texture *t = tex_from(iface);
    return t ? t->lcl : NULL;
}

HRESULT tex_qi(IUnknown *surf, void **slot, REFIID riid, void **out)
{
    struct texture *t = *slot;
    if (!t) {
        LPDDRAWI_DDRAWSURFACE_LCL lcl = dd_lcl(surf);
        if (!lcl)
            return E_NOINTERFACE;
        t = mem_alloc(sizeof *t);
        if (!t)
            return E_OUTOFMEMORY;
        t->i1.lpVtbl = (IDirect3DTextureVtbl *)&tex1_vt;
        t->i2.lpVtbl = (IDirect3DTexture2Vtbl *)&tex2_vt;
        t->surf = surf;
        t->lcl = lcl;
        *slot = t;
    }
    IUnknown_AddRef(t->surf);
    *out = IsEqualGUID(riid, &IID_IDirect3DTexture) ? (void *)&t->i1 : (void *)&t->i2;
    return S_OK;
}

static HRESULT WINAPI t_QueryInterface(void *This, REFIID riid, void **out)
{
    return IUnknown_QueryInterface(tex_from(This)->surf, riid, out);
}

static ULONG WINAPI t_AddRef(void *This) { return IUnknown_AddRef(tex_from(This)->surf); }
static ULONG WINAPI t_Release(void *This) { return IUnknown_Release(tex_from(This)->surf); }

static HRESULT WINAPI t1_Initialize(IDirect3DTexture *This, IDirect3DDevice *dev, IDirectDrawSurface *s)
{
    return DDERR_ALREADYINITIALIZED;
}

static HRESULT WINAPI t_GetHandle(void *This, void *dev, D3DTEXTUREHANDLE *h)
{
    struct texture *t = tex_from(This);
    if (!h || !dev)
        return DDERR_INVALIDPARAMS;
    *h = tex_handle(t->lcl);
    return *h ? D3D_OK : DDERR_OUTOFMEMORY;
}

static HRESULT WINAPI t_PaletteChanged(void *This, DWORD start, DWORD count) { return D3D_OK; }

/* copy another texture into this one: every mipmap level, the palette and
 * the colour key (DirectX 5 programs load system memory textures into
 * video memory ones this way) */
static HRESULT WINAPI t_Load(void *This, void *src_iface)
{
    struct texture *t = tex_from(This), *s = tex_from(src_iface);
    if (!s)
        return DDERR_INVALIDPARAMS;
    if (s == t)
        return D3D_OK;
    IDirectDrawSurface *d1, *s1;
    if (FAILED(IUnknown_QueryInterface(t->surf, &IID_IDirectDrawSurface, (void **)&d1)))
        return DDERR_INVALIDPARAMS;
    if (FAILED(IUnknown_QueryInterface(s->surf, &IID_IDirectDrawSurface, (void **)&s1))) {
        IDirectDrawSurface_Release(d1);
        return DDERR_INVALIDPARAMS;
    }
    HRESULT hr = D3D_OK;
    IDirectDrawPalette *pal = NULL;
    if (SUCCEEDED(IDirectDrawSurface_GetPalette(s1, &pal))) {
        IDirectDrawPalette *dp = NULL;
        if (SUCCEEDED(IDirectDrawSurface_GetPalette(d1, &dp))) {
            PALETTEENTRY e[256];
            IDirectDrawPalette_GetEntries(pal, 0, 0, 256, e);
            IDirectDrawPalette_SetEntries(dp, 0, 0, 256, e);
            IDirectDrawPalette_Release(dp);
        } else
            IDirectDrawSurface_SetPalette(d1, pal);
        IDirectDrawPalette_Release(pal);
    }
    DDCOLORKEY ck;
    if (SUCCEEDED(IDirectDrawSurface_GetColorKey(s1, DDCKEY_SRCBLT, &ck)))
        IDirectDrawSurface_SetColorKey(d1, DDCKEY_SRCBLT, &ck);
    IDirectDrawSurface *dl = d1, *sl = s1;
    IDirectDrawSurface_AddRef(dl);
    IDirectDrawSurface_AddRef(sl);
    for (;;) {
        DDSURFACEDESC a, b;
        a.dwSize = b.dwSize = sizeof a;
        IDirectDrawSurface_GetSurfaceDesc(dl, &a);
        IDirectDrawSurface_GetSurfaceDesc(sl, &b);
        if (a.dwWidth != b.dwWidth || a.dwHeight != b.dwHeight ||
            a.ddpfPixelFormat.dwRGBBitCount != b.ddpfPixelFormat.dwRGBBitCount) {
            hr = DDERR_INVALIDPARAMS;
            break;
        }
        DDSURFACEDESC la, lb;
        la.dwSize = lb.dwSize = sizeof la;
        if (FAILED(hr = IDirectDrawSurface_Lock(sl, NULL, &lb, DDLOCK_WAIT | DDLOCK_READONLY, NULL)))
            break;
        if (FAILED(hr = IDirectDrawSurface_Lock(dl, NULL, &la, DDLOCK_WAIT | DDLOCK_WRITEONLY, NULL))) {
            IDirectDrawSurface_Unlock(sl, NULL);
            break;
        }
        DWORD row = (a.dwWidth * a.ddpfPixelFormat.dwRGBBitCount + 7) / 8;
        for (DWORD y = 0; y < a.dwHeight; y++)
            memcpy((BYTE *)la.lpSurface + y * la.lPitch, (BYTE *)lb.lpSurface + y * lb.lPitch, row);
        IDirectDrawSurface_Unlock(dl, NULL);
        IDirectDrawSurface_Unlock(sl, NULL);
        DDSCAPS mip = { DDSCAPS_MIPMAP | DDSCAPS_TEXTURE };
        IDirectDrawSurface *nd, *ns;
        if (FAILED(IDirectDrawSurface_GetAttachedSurface(dl, &mip, &nd)))
            break;
        if (FAILED(IDirectDrawSurface_GetAttachedSurface(sl, &mip, &ns))) {
            IDirectDrawSurface_Release(nd);
            break;
        }
        IDirectDrawSurface_Release(dl);
        IDirectDrawSurface_Release(sl);
        dl = nd;
        sl = ns;
    }
    IDirectDrawSurface_Release(dl);
    IDirectDrawSurface_Release(sl);
    IDirectDrawSurface_Release(d1);
    IDirectDrawSurface_Release(s1);
    return hr;
}

static HRESULT WINAPI t1_Unload(IDirect3DTexture *This) { return D3D_OK; }

const IDirect3DTextureVtbl tex1_vt = {
    .QueryInterface = (void *)t_QueryInterface, .AddRef = (void *)t_AddRef, .Release = (void *)t_Release,
    .Initialize = t1_Initialize, .GetHandle = (void *)t_GetHandle, .PaletteChanged = (void *)t_PaletteChanged,
    .Load = (void *)t_Load, .Unload = t1_Unload,
};
const IDirect3DTexture2Vtbl tex2_vt = {
    .QueryInterface = (void *)t_QueryInterface, .AddRef = (void *)t_AddRef, .Release = (void *)t_Release,
    .GetHandle = (void *)t_GetHandle, .PaletteChanged = (void *)t_PaletteChanged, .Load = (void *)t_Load,
};
