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
#pragma GCC optimize("O2")      /* as device.c: a program changes the texture before most draw calls */
#include "methods.h"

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

/* the next mipmap level attached to l (DDSCAPS_MIPMAP, smaller), or NULL */
LPDDRAWI_DDRAWSURFACE_LCL tex_next_level(LPDDRAWI_DDRAWSURFACE_LCL l)
{
    if (!(l->ddsCaps.dwCaps & DDSCAPS_MIPMAP))
        return NULL;
    for (LPATTACHLIST a = l->lpAttachList; a; a = a->lpLink) {
        LPDDRAWI_DDRAWSURFACE_LCL m = a->lpAttached;
        if (m && (m->ddsCaps.dwCaps & DDSCAPS_MIPMAP) && m->lpGbl->wWidth <= l->lpGbl->wWidth &&
            m->lpGbl->wHeight <= l->lpGbl->wHeight &&
            (m->lpGbl->wWidth < l->lpGbl->wWidth || m->lpGbl->wHeight < l->lpGbl->wHeight))
            return m;
    }
    return NULL;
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
            struct handle_slot *n = mem_grow(handles, nhandles * sizeof *n, m * sizeof *n);
            if (!n)
                return 0;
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
    pipe_surface_use(NULL);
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
    hal_handles_moved();
    tex_notify(a);
    tex_notify(b);
    return D3D_OK;
}

/* A flip has exchanged the memory of two render targets. The driver knows
 * a surface by its handle, and that goes with the memory, as on Windows 98
 * SE: it need not be told of the same two pages again at every flip.
 * Rage Pro's then waits for the page that was just shown. */
void tex_flipped(LPDDRAWI_DDRAWSURFACE_LCL a, LPDDRAWI_DDRAWSURFACE_LCL b)
{
    DWORD ha = a->lpSurfMore->dwSurfaceHandle, hb = b->lpSurfMore->dwSurfaceHandle;
    if (ha == hb || (a->ddsCaps.dwCaps & DDSCAPS_TEXTURE) || !dev_all_native() || (ha && tex_lcl(ha) != a) ||
        (hb && tex_lcl(hb) != b))
        return;
    if (ha)
        handles[ha - 1].lcl = b;
    if (hb)
        handles[hb - 1].lcl = a;
    a->lpSurfMore->dwSurfaceHandle = hb;
    b->lpSurfMore->dwSurfaceHandle = ha;
    hal_flipped(a, hb);
    hal_flipped(b, ha);
}

void tex_surface_gone(LPDDRAWI_DDRAWSURFACE_LCL lcl)
{
    DWORD h = lcl->lpSurfMore->dwSurfaceHandle;
    if (tex_lcl(h) != lcl)
        return;
    pipe_surface_use(lcl);
    legacy_surface_gone(lcl);
    hal_surface_gone(lcl, h);
    dev_surface_gone(lcl);
    DDHAL_DESTROYSURFACEDATA d = { NULL, lcl, DD_OK, NULL };
    sw_rgb.DestroySurface(&d);
    release_handle(lcl, h);
}

/* ----------------------------------------------------- the interfaces */

const IDirect3DTextureVtbl tex1_vt;
const IDirect3DTexture2Vtbl tex2_vt;

static inline __attribute__((always_inline)) struct texture *tex_from(void *iface)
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

/* the next level of a texture, or of a face of a cube map: the other faces
 * hang on the first one too */
static HRESULT level_below(IDirectDrawSurface7 *s, IDirectDrawSurface7 **out)
{
    DDSCAPS2 mip = { DDSCAPS_MIPMAP | DDSCAPS_TEXTURE, 0, 0, { 0 } }, own;
    if (SUCCEEDED(IDirectDrawSurface7_GetCaps(s, &own)))
        mip.dwCaps2 = own.dwCaps2 & DDSCAPS2_CUBEMAP_ALLFACES;
    return IDirectDrawSurface7_GetAttachedSurface(s, &mip, out);
}

int mips_down(IDirectDrawSurface7 **d, IDirectDrawSurface7 **s)
{
    IDirectDrawSurface7 *nd, *ns;
    if (FAILED(level_below(*d, &nd)))
        return 0;
    if (FAILED(level_below(*s, &ns))) {
        IDirectDrawSurface7_Release(nd);
        return 0;
    }
    IDirectDrawSurface7_Release(*d);
    IDirectDrawSurface7_Release(*s);
    *d = nd;
    *s = ns;
    return 1;
}

void tex_copy(DWORD w, DWORD h, DWORD bits, void *d, LONG dpitch, const void *s, LONG spitch)
{
    for (DWORD y = 0; y < h; y++)
        memcpy((BYTE *)d + (LONG)y * dpitch, (const BYTE *)s + (LONG)y * spitch, (w * bits + 7) / 8);
}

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
    IDirectDrawSurface7 *d1, *s1;
    if (FAILED(IUnknown_QueryInterface(t->surf, &IID_IDirectDrawSurface7, (void **)&d1)))
        return DDERR_INVALIDPARAMS;
    if (FAILED(IUnknown_QueryInterface(s->surf, &IID_IDirectDrawSurface7, (void **)&s1))) {
        IDirectDrawSurface7_Release(d1);
        return DDERR_INVALIDPARAMS;
    }
    HRESULT hr = D3D_OK;
    IDirectDrawPalette *pal = NULL;
    const DWORD bits = s->lcl->lpGbl->ddpfSurface.dwRGBBitCount;
    if (bits == t->lcl->lpGbl->ddpfSurface.dwRGBBitCount && SUCCEEDED(IDirectDrawSurface7_GetPalette(s1, &pal))) {
        IDirectDrawPalette *dp = NULL;
        if (SUCCEEDED(IDirectDrawSurface7_GetPalette(d1, &dp))) {
            PALETTEENTRY e[256];
            const DWORD n = 1u << (bits & 15);
            if (SUCCEEDED(IDirectDrawPalette_GetEntries(pal, 0, 0, n, e)))
                IDirectDrawPalette_SetEntries(dp, 0, 0, n, e);
            IDirectDrawPalette_Release(dp);
        } else
            hr = DDERR_NOPALETTEATTACHED;       /* and nothing is copied (DDRULES, loads) */
        IDirectDrawPalette_Release(pal);
    }
    DDCOLORKEY ck;
    if (SUCCEEDED(IDirectDrawSurface7_GetColorKey(s1, DDCKEY_SRCBLT, &ck)))
        IDirectDrawSurface7_SetColorKey(d1, DDCKEY_SRCBLT, &ck);
    while (SUCCEEDED(hr)) {
        DDSURFACEDESC2 a, b;
        a.dwSize = b.dwSize = sizeof a;
        IDirectDrawSurface7_GetSurfaceDesc(d1, &a);
        IDirectDrawSurface7_GetSurfaceDesc(s1, &b);
        const int fourcc = (a.ddpfPixelFormat.dwFlags | b.ddpfPixelFormat.dwFlags) & DDPF_FOURCC;
        if (a.ddpfPixelFormat.dwRGBBitCount != b.ddpfPixelFormat.dwRGBBitCount && !fourcc) {
            hr = DDERR_UNSUPPORTED;
            break;
        }
        if (fourcc || a.dwWidth != b.dwWidth || a.dwHeight != b.dwHeight) {
            /* DirectDraw knows the layouts, converts DXTn and stretches */
            if (FAILED(hr = IDirectDrawSurface7_Blt(d1, NULL, s1, NULL, DDBLT_WAIT, NULL)) || !mips_down(&d1, &s1))
                break;
            continue;
        }
        DDSURFACEDESC2 la, lb;
        la.dwSize = lb.dwSize = sizeof la;
        if (FAILED(hr = IDirectDrawSurface7_Lock(s1, NULL, &lb, DDLOCK_WAIT | DDLOCK_READONLY, NULL)))
            break;
        if (FAILED(hr = IDirectDrawSurface7_Lock(d1, NULL, &la, DDLOCK_WAIT | DDLOCK_WRITEONLY, NULL))) {
            IDirectDrawSurface7_Unlock(s1, NULL);
            break;
        }
        tex_copy(a.dwWidth, a.dwHeight, a.ddpfPixelFormat.dwRGBBitCount, la.lpSurface, la.lPitch, lb.lpSurface, lb.lPitch);
        IDirectDrawSurface7_Unlock(d1, NULL);
        IDirectDrawSurface7_Unlock(s1, NULL);
        if (!mips_down(&d1, &s1))
            break;
    }
    IDirectDrawSurface7_Release(d1);
    IDirectDrawSurface7_Release(s1);
    return hr;
}

static HRESULT WINAPI t1_Unload(IDirect3DTexture *This) { return D3D_OK; }

#define TEX_COMMON .QueryInterface = (void *)t_QueryInterface, .AddRef = (void *)t_AddRef, .Release = (void *)t_Release, \
    .GetHandle = (void *)t_GetHandle, .PaletteChanged = (void *)t_PaletteChanged, .Load = (void *)t_Load
const IDirect3DTextureVtbl tex1_vt = { TEX_COMMON, .Initialize = t1_Initialize, .Unload = t1_Unload };
const IDirect3DTexture2Vtbl tex2_vt = { TEX_COMMON };

/* ----------------------------------------------- PreLoad and Load of Direct3D 7 */

/* a managed texture: have the driver make it ready now (a texture blit
   with no destination, as the DDK describes it) */
HRESULT WINAPI d7_PreLoad(IDirect3DDevice7 *This, IDirectDrawSurface7 *s)
{
    struct device *d = DEV(This);
    LPDDRAWI_DDRAWSURFACE_LCL l = s ? dd_lcl(s) : NULL;
    if (!l)
        return DDERR_INVALIDPARAMS;
    DWORD prio, lod;
    if (!dd_managed(l, &prio, &lod))
        return D3D_OK;
    if (d->drv->display) {
        hal_next_draw();
        return hal_texture(d, l, d->legacy ? DDSCAPS_LOCALVIDMEM : 0, &l);
    }
    D3DHAL_DP2TEXBLT b;
    memset(&b, 0, sizeof b);
    b.dwDDSrcSurface = tex_handle(l);
    b.rSrc.right = l->lpGbl->wWidth;
    b.rSrc.bottom = l->lpGbl->wHeight;
    pipe_cmd(d, D3DDP2OP_TEXBLT, 1, &b, sizeof b);
    return pipe_flush(d, NULL, 0, 0);
}

HRESULT WINAPI d7_Load(IDirect3DDevice7 *This, IDirectDrawSurface7 *dst, POINT *dp, IDirectDrawSurface7 *src,
                       RECT *sr, DWORD flags)
{
    if (!dst || !src)
        return DDERR_INVALIDPARAMS;
    DDSURFACEDESC2 sd;
    sd.dwSize = sizeof sd;
    IDirectDrawSurface7_GetSurfaceDesc(src, &sd);
    RECT r = { 0, 0, (LONG)sd.dwWidth, (LONG)sd.dwHeight };
    if (sr)
        r = *sr;
    POINT p = { 0, 0 };
    if (dp)
        p = *dp;
    if (hal_load(DEV(This), dd_lcl(dst), p, dd_lcl(src), &r))
        return D3D_OK;
    /* the top level, then the mipmap levels that both have, halving */
    IDirectDrawSurface7 *d = dst, *s = src;
    IDirectDrawSurface7_AddRef(d);
    IDirectDrawSurface7_AddRef(s);
    HRESULT hr = D3D_OK;
    for (;;) {
        RECT dr = { p.x, p.y, p.x + (r.right - r.left), p.y + (r.bottom - r.top) };
        if (dr.right > dr.left && dr.bottom > dr.top)
            hr = IDirectDrawSurface7_Blt(d, &dr, s, &r, DDBLT_WAIT, NULL);
        if (FAILED(hr) || !mips_down(&d, &s))
            break;
        r.left /= 2; r.top /= 2; r.right = (r.right + 1) / 2; r.bottom = (r.bottom + 1) / 2;
        p.x /= 2; p.y /= 2;
    }
    IDirectDrawSurface7_Release(d);
    IDirectDrawSurface7_Release(s);
    return hr;
}
