/* The back end of D3D8/D3D9: DirectDraw 7 surfaces and an
 * IDirect3DDevice7 of D3DIM.DLL. The only file of the core that sees the
 * DirectX 7 headers (see d3dc.h).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#include "d3dc.h"
#include <initguid.h>
#include <ddraw.h>
#include <d3d.h>

struct be {
    IDirectDraw7 *dd;
    IDirect3D7 *d3d;
    IDirect3DDevice7 *dev;
    IDirectDrawSurface7 *front, *back, *zbuf;
    IDirectDrawSurface7 *page;          /* the chain's back buffer when back is ours, in another 16-bit format */
    int page_sys;                       /* page is not on the card: a flip copies it */
    IDirectDrawClipper *clip;
    IDirectDrawSurface7 *rt, *rt_z;     /* the current target and the depth buffer we attached to it */
    struct be_params p;
    int mode_set;
};

static GUID dev_guid;
static int have_guid, guid_hal;
static D3DDEVICEDESC7 dev_desc;

static HRESULT WINAPI enum_dev(LPSTR desc, LPSTR name, LPD3DDEVICEDESC7 d, LPVOID ctx)
{
    int hal = IsEqualGUID(&d->deviceGUID, &IID_IDirect3DHALDevice) ||
              IsEqualGUID(&d->deviceGUID, &IID_IDirect3DTnLHalDevice);
    int rgb = IsEqualGUID(&d->deviceGUID, &IID_IDirect3DRGBDevice);
    if (IsEqualGUID(&d->deviceGUID, &IID_IDirect3DTnLHalDevice) && have_guid && guid_hal)
        return D3DENUMRET_OK;           /* keep the plain HAL: we do the vertex work */
    if ((hal && !(have_guid && guid_hal)) || (rgb && !have_guid)) {
        dev_guid = d->deviceGUID;
        dev_desc = *d;
        have_guid = 1;
        guid_hal = hal;
    }
    return D3DENUMRET_OK;
}

static int find_device(IDirectDraw7 *dd)
{
    if (have_guid)
        return 1;
    IDirect3D7 *d3d = NULL;
    if (FAILED(IDirectDraw7_QueryInterface(dd, &IID_IDirect3D7, (void **)&d3d)) || !d3d)
        return 0;
    IDirect3D7_EnumDevices(d3d, enum_dev, NULL);
    IDirect3D7_Release(d3d);
    return have_guid;
}

static IDirectDraw7 *new_dd(void)
{
    IDirectDraw7 *dd = NULL;
    if (FAILED(DirectDrawCreateEx(NULL, (void **)&dd, &IID_IDirectDraw7, NULL)))
        return NULL;
    return dd;
}

/* ---------------------------------------------------------------- formats */

static void fmt_to_pf(DWORD fmt, DDPIXELFORMAT *pf)
{
    const struct fmt_info *f = fmt_find(fmt);
    memset(pf, 0, sizeof *pf);
    pf->dwSize = sizeof *pf;
    if (!f)
        return;
    if (f->flags & FI_DEPTH) {
        pf->dwFlags = DDPF_ZBUFFER | (f->stencil ? DDPF_STENCILBUFFER : 0);
        pf->dwZBufferBitDepth = f->bpp;
        pf->dwStencilBitDepth = f->stencil;
        pf->dwZBitMask = f->depth == 32 ? 0xFFFFFFFF : f->depth == 24 ? 0xFFFFFF00 : f->depth == 15 ? 0xFFFE : 0xFFFF;
        if (f->bpp == 32 && f->depth == 24)
            pf->dwZBitMask = 0xFFFFFF00;
        pf->dwStencilBitMask = f->stencil == 8 ? 0xFF : f->stencil == 4 ? 0x0F : f->stencil == 1 ? 1 : 0;
        return;
    }
    if (fmt == FMT_P8) {
        pf->dwFlags = DDPF_RGB | DDPF_PALETTEINDEXED8;
        pf->dwRGBBitCount = 8;
        return;
    }
    pf->dwFlags = DDPF_RGB | (f->a ? DDPF_ALPHAPIXELS : 0);
    pf->dwRGBBitCount = f->bpp;
    pf->dwRBitMask = f->r;
    pf->dwGBitMask = f->g;
    pf->dwBBitMask = f->b;
    pf->dwRGBAlphaBitMask = f->a;
}

static DWORD pf_to_fmt(const DDPIXELFORMAT *pf)
{
    if (pf->dwFlags & DDPF_PALETTEINDEXED8)
        return FMT_P8;
    if (!(pf->dwFlags & DDPF_RGB))
        return FMT_UNKNOWN;
    switch (pf->dwRGBBitCount) {
    case 16: return pf->dwGBitMask == 0x7E0 ? FMT_R5G6B5 : FMT_X1R5G5B5;
    case 24: return FMT_R8G8B8;
    case 32: return FMT_X8R8G8B8;
    }
    return FMT_UNKNOWN;
}

struct modes_ctx { struct be_mode *out; int max, n; };

static HRESULT WINAPI enum_mode(LPDDSURFACEDESC2 d, LPVOID c)
{
    struct modes_ctx *m = c;
    DWORD fmt = pf_to_fmt(&d->ddpfPixelFormat);
    if (fmt == FMT_UNKNOWN || fmt == FMT_P8)
        return DDENUMRET_OK;
    for (int i = 0; i < m->n; i++)
        if (m->out[i].w == d->dwWidth && m->out[i].h == d->dwHeight && m->out[i].fmt == fmt)
            return DDENUMRET_OK;
    struct be_mode *mode = &m->out[m->n++];
    mode->w = d->dwWidth;
    mode->h = d->dwHeight;
    mode->fmt = fmt;
    mode->refresh = d->dwRefreshRate;
    return m->n == m->max ? DDENUMRET_CANCEL : DDENUMRET_OK;
}

int be_modes(struct be_mode *out, int max)
{
    if (max <= 0)
        return 0;
    IDirectDraw7 *dd = new_dd();
    if (!dd)
        return 0;
    struct modes_ctx m = { out, max, 0 };
    IDirectDraw7_EnumDisplayModes(dd, 0, NULL, &m, enum_mode);
    IDirectDraw7_Release(dd);
    return m.n;
}

int be_desktop(struct be_mode *m)
{
    IDirectDraw7 *dd = new_dd();
    if (!dd)
        return 0;
    DDSURFACEDESC2 d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    int ok = SUCCEEDED(IDirectDraw7_GetDisplayMode(dd, &d));
    IDirectDraw7_Release(dd);
    if (!ok)
        return 0;
    m->w = d.dwWidth;
    m->h = d.dwHeight;
    m->fmt = pf_to_fmt(&d.ddpfPixelFormat);
    m->refresh = d.dwRefreshRate;
    return 1;
}

int be_get_caps(struct be_caps *c)
{
    if (!have_guid) {
        IDirectDraw7 *dd = new_dd();
        if (!dd)
            return 0;
        find_device(dd);
        IDirectDraw7_Release(dd);
    }
    if (!have_guid)
        return 0;
    const D3DDEVICEDESC7 *d = &dev_desc;
    memset(c, 0, sizeof *c);
    c->dev_caps = d->dwDevCaps;
    const D3DPRIMCAPS *l = &d->dpcLineCaps, *t = &d->dpcTriCaps;
    c->line_misc = l->dwMiscCaps; c->line_raster = l->dwRasterCaps; c->line_zcmp = l->dwZCmpCaps;
    c->line_src = l->dwSrcBlendCaps; c->line_dst = l->dwDestBlendCaps; c->line_acmp = l->dwAlphaCmpCaps;
    c->line_shade = l->dwShadeCaps; c->line_tex = l->dwTextureCaps; c->line_filter = l->dwTextureFilterCaps;
    c->line_blend = l->dwTextureBlendCaps; c->line_addr = l->dwTextureAddressCaps;
    c->misc = t->dwMiscCaps; c->raster = t->dwRasterCaps; c->zcmp = t->dwZCmpCaps;
    c->src = t->dwSrcBlendCaps; c->dst = t->dwDestBlendCaps; c->acmp = t->dwAlphaCmpCaps;
    c->shade = t->dwShadeCaps; c->tex = t->dwTextureCaps; c->filter = t->dwTextureFilterCaps;
    c->blend = t->dwTextureBlendCaps; c->addr = t->dwTextureAddressCaps;
    c->render_depth = d->dwDeviceRenderBitDepth; c->z_depth = d->dwDeviceZBufferBitDepth;
    c->min_tex_w = d->dwMinTextureWidth; c->min_tex_h = d->dwMinTextureHeight;
    c->max_tex_w = d->dwMaxTextureWidth; c->max_tex_h = d->dwMaxTextureHeight;
    c->max_repeat = d->dwMaxTextureRepeat; c->max_aspect = d->dwMaxTextureAspectRatio;
    c->max_aniso = d->dwMaxAnisotropy;
    c->guard_l = d->dvGuardBandLeft; c->guard_t = d->dvGuardBandTop;
    c->guard_r = d->dvGuardBandRight; c->guard_b = d->dvGuardBandBottom;
    c->extents_adjust = d->dvExtentsAdjust;
    c->stencil_caps = d->dwStencilCaps; c->fvf_caps = d->dwFVFCaps; c->texop_caps = d->dwTextureOpCaps;
    c->max_stages = d->wMaxTextureBlendStages; c->max_textures = d->wMaxSimultaneousTextures;
    c->max_lights = d->dwMaxActiveLights; c->vp_caps = d->dwVertexProcessingCaps;
    c->max_clip_planes = d->wMaxUserClipPlanes; c->max_blend_mats = d->wMaxVertexBlendMatrices;
    c->hal = guid_hal;
    return 1;
}

/* ---------------------------------------------------------------- devices */

static IDirectDrawSurface7 *mk_surf(IDirectDraw7 *dd, DWORD w, DWORD h, DWORD fmt, DWORD caps, DWORD caps2,
                                    int levels, HRESULT *hr)
{
    DDSURFACEDESC2 d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    d.dwWidth = w;
    d.dwHeight = h;
    d.ddsCaps.dwCaps = caps;
    d.ddsCaps.dwCaps2 = caps2;
    if (levels > 1) {
        d.dwFlags |= DDSD_MIPMAPCOUNT;
        d.dwMipMapCount = (DWORD)levels;
        d.ddsCaps.dwCaps |= DDSCAPS_MIPMAP | DDSCAPS_COMPLEX;
    }
    fmt_to_pf(fmt, &d.ddpfPixelFormat);
    IDirectDrawSurface7 *s = NULL;
    HRESULT r = IDirectDraw7_CreateSurface(dd, &d, &s, NULL);
    if (hr)
        *hr = r;
    return SUCCEEDED(r) ? s : NULL;
}

static HRESULT map_hr(HRESULT hr)
{
    if (SUCCEEDED(hr))
        return DC_OK;
    if (hr == DDERR_OUTOFVIDEOMEMORY)
        return DC_OUTOFVIDEOMEMORY;
    if (hr == DDERR_OUTOFMEMORY)
        return DC_OUTOFMEMORY;
    if (hr == DDERR_SURFACELOST)
        return DC_DEVICELOST;
    if (hr == DDERR_WASSTILLDRAWING)
        return DC_WASSTILLDRAWING;
    if (hr == DDERR_UNSUPPORTED || hr == DDERR_INVALIDMODE || hr == DDERR_INVALIDPIXELFORMAT ||
        hr == DDERR_NOZBUFFERHW || hr == DDERR_UNSUPPORTEDMODE)
        return DC_NOTAVAILABLE;
    return DC_INVALIDCALL;
}

static void free_surfaces(struct be *b)
{
    if (b->dev) {
        IDirect3DDevice7_Release(b->dev);
        b->dev = NULL;
    }
    if (b->rt && b->rt_z) {
        IDirectDrawSurface7_DeleteAttachedSurface(b->rt, 0, b->rt_z);
    }
    if (b->rt)
        IDirectDrawSurface7_Release(b->rt);
    if (b->rt_z)
        IDirectDrawSurface7_Release(b->rt_z);
    b->rt = b->rt_z = NULL;
    if (b->zbuf)
        IDirectDrawSurface7_Release(b->zbuf);
    if (b->back && (b->p.windowed || b->page))
        IDirectDrawSurface7_Release(b->back);
    if (b->front)
        IDirectDrawSurface7_Release(b->front);
    if (b->clip)
        IDirectDrawClipper_Release(b->clip);
    b->zbuf = b->back = b->page = b->front = NULL;
    b->clip = NULL;
}

static HRESULT open_surfaces(struct be *b, const struct be_params *p)
{
    HRESULT hr;
    const struct fmt_info *f = fmt_find(p->fmt);
    if (!f || !(f->flags & FI_DISPLAY))
        return DC_INVALIDCALL;
    DWORD coop = p->windowed ? DDSCL_NORMAL : DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN | DDSCL_ALLOWREBOOT;
    if (p->multithread)
        coop |= DDSCL_MULTITHREADED;
    coop |= p->fpu_preserve ? DDSCL_FPUPRESERVE : DDSCL_FPUSETUP;
    HWND focus = p->focus ? p->focus : p->hwnd;
    hr = IDirectDraw7_SetCooperativeLevel(b->dd, focus, coop);
    if (FAILED(hr))
        return map_hr(hr);
    DDSURFACEDESC2 d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    if (p->windowed) {
        if (b->mode_set) {
            IDirectDraw7_RestoreDisplayMode(b->dd);
            b->mode_set = 0;
        }
        d.dwFlags = DDSD_CAPS;
        d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
        hr = IDirectDraw7_CreateSurface(b->dd, &d, &b->front, NULL);
        if (FAILED(hr))
            return map_hr(hr);
        memset(&d, 0, sizeof d);
        d.dwSize = sizeof d;
        IDirectDrawSurface7_GetSurfaceDesc(b->front, &d);
        if (pf_to_fmt(&d.ddpfPixelFormat) != p->fmt)
            return DC_INVALIDCALL;      /* the back buffer must match the desktop */
        if (SUCCEEDED(IDirectDraw7_CreateClipper(b->dd, 0, &b->clip, NULL))) {
            IDirectDrawClipper_SetHWnd(b->clip, 0, p->hwnd ? p->hwnd : focus);
            IDirectDrawSurface7_SetClipper(b->front, b->clip);
        }
        /* our renderer reads what it drew: not from the card */
        b->back = mk_surf(b->dd, p->w, p->h, p->fmt,
                          DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | DDSCAPS_SYSTEMMEMORY, 0, 1, &hr);
        if (!b->back)
            return map_hr(hr);
    } else {
        hr = IDirectDraw7_SetDisplayMode(b->dd, p->w, p->h, f->bpp, p->refresh, 0);
        if (FAILED(hr))
            return map_hr(hr);
        b->mode_set = 1;
        d.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
        d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX | DDSCAPS_3DDEVICE;
        d.dwBackBufferCount = (DWORD)(p->backbuffers > 0 ? p->backbuffers : 1);
        hr = IDirectDraw7_CreateSurface(b->dd, &d, &b->front, NULL);
        if (FAILED(hr))
            return map_hr(hr);
        DDSCAPS2 caps = { DDSCAPS_BACKBUFFER, 0, 0, { 0 } };
        hr = IDirectDrawSurface7_GetAttachedSurface(b->front, &caps, &b->back);
        if (FAILED(hr))
            return map_hr(hr);
        IDirectDrawSurface7_Release(b->back);   /* lives with the chain */
        /* SetDisplayMode takes a depth, not a format, and a driver's mode
         * list can name the other 16-bit format than its screen has
         * (CIRRUSMM.DRV on the GD5429 lists 5-6-5 and shows 5-5-5). The
         * application then draws into a buffer of its format, and Present
         * converts it. */
        memset(&d, 0, sizeof d);
        d.dwSize = sizeof d;
        IDirectDrawSurface7_GetSurfaceDesc(b->back, &d);
        if (f->bpp == 16 && pf_to_fmt(&d.ddpfPixelFormat) != p->fmt) {
            IDirectDrawSurface7 *own = mk_surf(b->dd, p->w, p->h, p->fmt,
                                               DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | DDSCAPS_SYSTEMMEMORY, 0, 1, &hr);
            if (!own)
                return map_hr(hr);
            b->page = b->back;
            b->page_sys = (d.ddsCaps.dwCaps & DDSCAPS_SYSTEMMEMORY) != 0;
            b->back = own;
        }
    }
    if (p->zfmt) {
        DDSURFACEDESC2 bd;
        memset(&bd, 0, sizeof bd);
        bd.dwSize = sizeof bd;
        IDirectDrawSurface7_GetSurfaceDesc(b->back, &bd);
        DWORD mem = bd.ddsCaps.dwCaps & (DDSCAPS_SYSTEMMEMORY | DDSCAPS_VIDEOMEMORY);
        b->zbuf = mk_surf(b->dd, p->w, p->h, p->zfmt, DDSCAPS_ZBUFFER | mem, 0, 1, &hr);
        if (!b->zbuf && mem == DDSCAPS_VIDEOMEMORY)
            b->zbuf = mk_surf(b->dd, p->w, p->h, p->zfmt, DDSCAPS_ZBUFFER, 0, 1, &hr);
        if (!b->zbuf)
            return map_hr(hr);
        hr = IDirectDrawSurface7_AddAttachedSurface(b->back, b->zbuf);
        if (FAILED(hr))
            return map_hr(hr);
        b->rt_z = b->zbuf;
        IDirectDrawSurface7_AddRef(b->rt_z);
    }
    b->rt = b->back;
    IDirectDrawSurface7_AddRef(b->rt);
    if (!b->d3d && FAILED(IDirectDraw7_QueryInterface(b->dd, &IID_IDirect3D7, (void **)&b->d3d)))
        return DC_NOTAVAILABLE;
    hr = IDirect3D7_CreateDevice(b->d3d, &dev_guid, b->back, &b->dev);
    if (FAILED(hr))
        return map_hr(hr);
    b->p = *p;
    return DC_OK;
}

HRESULT be_open(struct be **out, const struct be_params *p)
{
    *out = NULL;
    struct be *b = mem_alloc(sizeof *b);
    if (!b)
        return DC_OUTOFMEMORY;
    b->dd = new_dd();
    if (!b->dd || !find_device(b->dd)) {
        be_close(b);
        return DC_NOTAVAILABLE;
    }
    b->p = *p;
    HRESULT hr = open_surfaces(b, p);
    if (FAILED(hr)) {
        be_close(b);
        return hr;
    }
    *out = b;
    return DC_OK;
}

void be_close(struct be *b)
{
    if (!b)
        return;
    free_surfaces(b);
    if (b->d3d)
        IDirect3D7_Release(b->d3d);
    if (b->dd) {
        if (b->mode_set)
            IDirectDraw7_RestoreDisplayMode(b->dd);
        IDirectDraw7_SetCooperativeLevel(b->dd, b->p.focus ? b->p.focus : b->p.hwnd, DDSCL_NORMAL);
        IDirectDraw7_Release(b->dd);
    }
    mem_free(b);
}

HRESULT be_reset(struct be *b, const struct be_params *p)
{
    free_surfaces(b);
    /* An exclusive DirectDraw object refuses another window
     * (DDERR_HWNDALREADYSET), so a reset onto a new window goes
     * through the normal level first */
    HWND was = b->p.focus ? b->p.focus : b->p.hwnd, now = p->focus ? p->focus : p->hwnd;
    if (was != now)
        IDirectDraw7_SetCooperativeLevel(b->dd, was, DDSCL_NORMAL);
    HRESULT hr = open_surfaces(b, p);
    if (FAILED(hr))
        free_surfaces(b);
    return hr;
}

HRESULT be_coop(struct be *b)
{
    if (!b->dev)
        return DC_DEVICENOTRESET;
    if (FAILED(IDirectDraw7_TestCooperativeLevel(b->dd)))
        return DC_DEVICELOST;
    if (IDirectDrawSurface7_IsLost(b->front) == DDERR_SURFACELOST ||
        IDirectDrawSurface7_IsLost(b->page ? b->page : b->back) == DDERR_SURFACELOST)
        return DC_DEVICENOTRESET;
    return DC_OK;
}

be_surf *be_backbuffer(struct be *b) { return b->back; }
be_surf *be_depth(struct be *b) { return b->zbuf; }
be_surf *be_front(struct be *b) { return b->front; }

DWORD be_vidmem(struct be *b)
{
    DDSCAPS2 c = { DDSCAPS_TEXTURE, 0, 0, { 0 } };
    DWORD total = 0, fr = 0;
    if (FAILED(IDirectDraw7_GetAvailableVidMem(b->dd, &c, &total, &fr)))
        return 0;
    /* system memory textures work too: report what a small card has */
    return fr > 4u << 20 ? fr : 4u << 20;
}

void be_gamma(struct be *b, const WORD *ramp)
{
    IDirectDrawGammaControl *g = NULL;
    if (b->front && SUCCEEDED(IDirectDrawSurface7_QueryInterface(b->front, &IID_IDirectDrawGammaControl, (void **)&g))) {
        IDirectDrawGammaControl_SetGammaRamp(g, 0, (DDGAMMARAMP *)ramp);
        IDirectDrawGammaControl_Release(g);
    }
}

int be_get_gamma(struct be *b, WORD *ramp)
{
    IDirectDrawGammaControl *g = NULL;
    int ok = 0;
    if (b->front && SUCCEEDED(IDirectDrawSurface7_QueryInterface(b->front, &IID_IDirectDrawGammaControl, (void **)&g))) {
        ok = SUCCEEDED(IDirectDrawGammaControl_GetGammaRamp(g, 0, (DDGAMMARAMP *)ramp));
        IDirectDrawGammaControl_Release(g);
    }
    return ok;
}

int be_scanline(struct be *b, DWORD *line, int *vblank)
{
    HRESULT hr = IDirectDraw7_GetScanLine(b->dd, line);
    *vblank = hr == DDERR_VERTICALBLANKINPROGRESS;
    if (*vblank)
        *line = 0;
    if (SUCCEEDED(hr) || *vblank)
        return 1;
    /* the display cannot tell: follow the refresh rate on the clock, with
     * the vertical blank as 1/20 of the frame (as a VGA mode has it) */
    LARGE_INTEGER c, f;
    if (!QueryPerformanceFrequency(&f) || !QueryPerformanceCounter(&c) || !f.QuadPart)
        return 0;
    DWORD hz = b->p.refresh ? b->p.refresh : 60, h = b->p.h ? b->p.h : 480;
    DWORD total = h + h / 20 + 1;
    DWORD pos = (DWORD)((c.QuadPart % (f.QuadPart / hz ? f.QuadPart / hz : 1)) * total / (f.QuadPart / hz ? f.QuadPart / hz : 1));
    *vblank = pos >= h;
    *line = *vblank ? 0 : pos;
    return 1;
}

/* --------------------------------------------------------------- surfaces */

be_surf *be_surf_create(struct be *b, DWORD w, DWORD h, DWORD fmt, int kind, int levels, HRESULT *hr)
{
    DWORD caps;
    switch (kind) {
    case BE_TARGET: caps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | DDSCAPS_SYSTEMMEMORY; break;
    case BE_DEPTH: caps = DDSCAPS_ZBUFFER | DDSCAPS_SYSTEMMEMORY; break;
    case BE_TEXTURE: caps = DDSCAPS_TEXTURE | DDSCAPS_SYSTEMMEMORY; break;
    case BE_TEXTURE_RT: caps = DDSCAPS_TEXTURE | DDSCAPS_3DDEVICE | DDSCAPS_SYSTEMMEMORY; break;
    default: caps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY; break;
    }
    HRESULT r;
    IDirectDrawSurface7 *s = mk_surf(b->dd, w, h, fmt, caps, 0, levels, &r);
    if (hr)
        *hr = s ? DC_OK : map_hr(r);
    return s;
}

void be_surf_addref(be_surf *s) { IDirectDrawSurface7_AddRef((IDirectDrawSurface7 *)s); }
void be_surf_release(be_surf *s) { if (s) IDirectDrawSurface7_Release((IDirectDrawSurface7 *)s); }

be_surf *be_next_mip(be_surf *s)
{
    DDSCAPS2 caps = { DDSCAPS_TEXTURE | DDSCAPS_MIPMAP, 0, 0, { 0 } };
    IDirectDrawSurface7 *next = NULL;
    if (FAILED(IDirectDrawSurface7_GetAttachedSurface((IDirectDrawSurface7 *)s, &caps, &next)) || !next)
        return NULL;
    IDirectDrawSurface7_Release(next);  /* the chain keeps it */
    return next;
}

HRESULT be_lock(be_surf *s, const RECT *r, int readonly, void **bits, int *pitch)
{
    DDSURFACEDESC2 d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    HRESULT hr = IDirectDrawSurface7_Lock((IDirectDrawSurface7 *)s, (RECT *)r, &d,
                                         DDLOCK_WAIT | DDLOCK_NOSYSLOCK | (readonly ? DDLOCK_READONLY : 0), NULL);
    if (FAILED(hr))
        return map_hr(hr);
    *bits = d.lpSurface;
    *pitch = (int)d.lPitch;
    return DC_OK;
}

void be_unlock(be_surf *s) { IDirectDrawSurface7_Unlock((IDirectDrawSurface7 *)s, NULL); }

static DWORD surf_fmt(IDirectDrawSurface7 *s, DWORD *w, DWORD *h)
{
    DDSURFACEDESC2 d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    IDirectDrawSurface7_GetSurfaceDesc(s, &d);
    if (w)
        *w = d.dwWidth;
    if (h)
        *h = d.dwHeight;
    if (d.ddpfPixelFormat.dwFlags & DDPF_ZBUFFER)
        return FMT_D16;
    DWORD f = pf_to_fmt(&d.ddpfPixelFormat);
    if (f == FMT_X8R8G8B8 && d.ddpfPixelFormat.dwRGBAlphaBitMask)
        return FMT_A8R8G8B8;
    if (f == FMT_X1R5G5B5 && d.ddpfPixelFormat.dwRGBAlphaBitMask == 0x8000)
        return FMT_A1R5G5B5;
    if (d.ddpfPixelFormat.dwRGBBitCount == 16 && d.ddpfPixelFormat.dwRGBAlphaBitMask == 0xF000)
        return FMT_A4R4G4B4;
    if (d.ddpfPixelFormat.dwRGBBitCount == 16 && d.ddpfPixelFormat.dwRBitMask == 0x0F00)
        return FMT_X4R4G4B4;
    return f;
}

static int shift_of(DWORD m) { int s = 0; if (!m) return 0; while (!(m & 1)) { m >>= 1; s++; } return s; }
static int bits_of(DWORD m) { int n = 0; while (m) { n += (int)(m & 1); m >>= 1; } return n; }

static DWORD expand(DWORD v, int bn)
{
    if (bn >= 8)
        return v >> (bn - 8);
    if (!bn)
        return 0;
    return (v * 255 + ((1u << bn) - 1) / 2) / ((1u << bn) - 1);
}

static DWORD to_argb(const struct fmt_info *f, DWORD p)
{
    DWORD out = 0;
    DWORD m[4] = { f->a, f->r, f->g, f->b };
    for (int c = 0; c < 4; c++) {
        DWORD v = m[c] ? expand((p & m[c]) >> shift_of(m[c]), bits_of(m[c])) : c == 0 ? 255 : 0;
        out |= (v & 255) << (24 - 8 * c);
    }
    return out;
}

static DWORD from_argb(const struct fmt_info *f, DWORD c)
{
    DWORD out = 0;
    DWORD m[4] = { f->a, f->r, f->g, f->b };
    for (int k = 0; k < 4; k++) {
        if (!m[k])
            continue;
        DWORD v = (c >> (24 - 8 * k)) & 255;
        int bn = bits_of(m[k]);
        v = bn >= 8 ? v << (bn - 8) : v >> (8 - bn);
        out |= (v << shift_of(m[k])) & m[k];
    }
    return out;
}

static DWORD get_px(const BYTE *p, int bpp)
{
    switch (bpp) {
    case 8: return *p;
    case 16: return *(const WORD *)p;
    case 24: return p[0] | (DWORD)p[1] << 8 | (DWORD)p[2] << 16;
    default: return *(const DWORD *)p;
    }
}

static void put_px(BYTE *p, int bpp, DWORD v)
{
    switch (bpp) {
    case 8: *p = (BYTE)v; break;
    case 16: *(WORD *)p = (WORD)v; break;
    case 24: p[0] = (BYTE)v; p[1] = (BYTE)(v >> 8); p[2] = (BYTE)(v >> 16); break;
    default: *(DWORD *)p = v; break;
    }
}

HRESULT be_copy(be_surf *dst, const RECT *dr, be_surf *src, const RECT *sr, int filter)
{
    DWORD dw, dh, sw, sh;
    DWORD df = surf_fmt(dst, &dw, &dh), sf = surf_fmt(src, &sw, &sh);
    RECT d = { 0, 0, (LONG)dw, (LONG)dh }, s = { 0, 0, (LONG)sw, (LONG)sh };
    if (dr)
        d = *dr;
    if (sr)
        s = *sr;
    if (rc_empty(&d) || rc_empty(&s) || d.left < 0 || d.top < 0 || d.right > (LONG)dw || d.bottom > (LONG)dh ||
        s.left < 0 || s.top < 0 || s.right > (LONG)sw || s.bottom > (LONG)sh)
        return DC_INVALIDCALL;
    int same_size = d.right - d.left == s.right - s.left && d.bottom - d.top == s.bottom - s.top;
    if (filter && same_size)
        filter = 0;
    if (!filter && (df == sf || (fmt_find(df) && fmt_find(sf) && fmt_find(df)->bpp == fmt_find(sf)->bpp &&
                                 fmt_find(df)->r == fmt_find(sf)->r && fmt_find(df)->g == fmt_find(sf)->g))) {
        HRESULT hr = IDirectDrawSurface7_Blt((IDirectDrawSurface7 *)dst, &d, (IDirectDrawSurface7 *)src, &s,
                                            DDBLT_WAIT, NULL);
        return map_hr(hr);
    }
    /* different formats: through ARGB, nearest */
    const struct fmt_info *fd = fmt_find(df), *fs = fmt_find(sf);
    if (!fd || !fs || (fd->flags & FI_DEPTH) || (fs->flags & FI_DEPTH) || df == FMT_P8 || sf == FMT_P8)
        return DC_INVALIDCALL;
    void *db, *sb;
    int dp, sp;
    if (src == dst)
        return DC_INVALIDCALL;
    if (FAILED(be_lock(src, NULL, 1, &sb, &sp)))
        return DC_INVALIDCALL;
    if (FAILED(be_lock(dst, NULL, 0, &db, &dp))) {
        be_unlock(src);
        return DC_INVALIDCALL;
    }
    int w = d.right - d.left, h = d.bottom - d.top, ws = s.right - s.left, hs = s.bottom - s.top;
    int bd = fd->bpp / 8, bs = fs->bpp / 8;
    for (int y = 0; y < h; y++) {
        int yy = s.top + y * hs / h;
        BYTE *o = (BYTE *)db + (d.top + y) * dp + d.left * bd;
        const BYTE *i = (const BYTE *)sb + yy * sp;
        if (filter) {
            /* a 2x2 box around the sample (the mip chain's filter) */
            const BYTE *i2 = yy + 1 < s.bottom && hs > h ? i + sp : i;
            for (int x = 0; x < w; x++, o += bd) {
                int xx = s.left + x * ws / w, x2 = xx + 1 < s.right && ws > w ? xx + 1 : xx;
                DWORD c[4] = { to_argb(fs, get_px(i + xx * bs, fs->bpp)), to_argb(fs, get_px(i + x2 * bs, fs->bpp)),
                               to_argb(fs, get_px(i2 + xx * bs, fs->bpp)), to_argb(fs, get_px(i2 + x2 * bs, fs->bpp)) };
                DWORD r = 0;
                for (int k = 0; k < 32; k += 8)
                    r |= ((((c[0] >> k) & 255) + ((c[1] >> k) & 255) + ((c[2] >> k) & 255) + ((c[3] >> k) & 255) + 2) >> 2) << k;
                put_px(o, fd->bpp, from_argb(fd, r));
            }
            continue;
        }
        for (int x = 0; x < w; x++, o += bd)
            put_px(o, fd->bpp, from_argb(fd, to_argb(fs, get_px(i + (s.left + x * ws / w) * bs, fs->bpp))));
    }
    be_unlock(dst);
    be_unlock(src);
    return DC_OK;
}

HRESULT be_getdc(be_surf *s, HDC *dc)
{
    return map_hr(IDirectDrawSurface7_GetDC((IDirectDrawSurface7 *)s, dc));
}

void be_releasedc(be_surf *s, HDC dc) { IDirectDrawSurface7_ReleaseDC((IDirectDrawSurface7 *)s, dc); }

HRESULT be_fill(be_surf *dst, const RECT *r, DWORD argb)
{
    DWORD f = surf_fmt(dst, NULL, NULL);
    const struct fmt_info *fi = fmt_find(f);
    if (!fi)
        return DC_INVALIDCALL;
    DDBLTFX fx;
    memset(&fx, 0, sizeof fx);
    fx.dwSize = sizeof fx;
    fx.dwFillColor = from_argb(fi, argb);
    return map_hr(IDirectDrawSurface7_Blt((IDirectDrawSurface7 *)dst, (RECT *)r, NULL, NULL,
                                          DDBLT_COLORFILL | DDBLT_WAIT, &fx));
}

void be_draw_cursor(be_surf *s, const DWORD *argb, int w, int h, int x, int y)
{
    DWORD sw, sh;
    const struct fmt_info *f = fmt_find(surf_fmt(s, &sw, &sh));
    void *bits;
    int pitch;
    if (!f || (f->flags & FI_DEPTH) || f->bpp < 16 || FAILED(be_lock(s, NULL, 0, &bits, &pitch)))
        return;
    for (int j = 0; j < h; j++) {
        int yy = y + j;
        if (yy < 0 || yy >= (int)sh)
            continue;
        for (int i = 0; i < w; i++) {
            int xx = x + i;
            DWORD c = argb[j * w + i];
            if (xx < 0 || xx >= (int)sw || (c >> 24) < 128)
                continue;
            put_px((BYTE *)bits + yy * pitch + xx * (f->bpp / 8), f->bpp, from_argb(f, c | 0xFF000000));
        }
    }
    be_unlock(s);
}

/* ------------------------------------------------------------------ state */

void be_rs(struct be *b, DWORD s, DWORD v) { IDirect3DDevice7_SetRenderState(b->dev, (D3DRENDERSTATETYPE)s, v); }
void be_tss(struct be *b, DWORD st, DWORD t, DWORD v)
{
    IDirect3DDevice7_SetTextureStageState(b->dev, st, (D3DTEXTURESTAGESTATETYPE)t, v);
}
void be_transform(struct be *b, DWORD t, const float *m)
{
    IDirect3DDevice7_SetTransform(b->dev, (D3DTRANSFORMSTATETYPE)t, (D3DMATRIX *)m);
}
HRESULT be_light(struct be *b, DWORD i, const void *l)
{
    return map_hr(IDirect3DDevice7_SetLight(b->dev, i, (D3DLIGHT7 *)l));
}
HRESULT be_light_enable(struct be *b, DWORD i, int on) { return map_hr(IDirect3DDevice7_LightEnable(b->dev, i, on)); }
void be_material(struct be *b, const void *m) { IDirect3DDevice7_SetMaterial(b->dev, (D3DMATERIAL7 *)m); }
void be_viewport(struct be *b, const DWORD *vp) { IDirect3DDevice7_SetViewport(b->dev, (D3DVIEWPORT7 *)vp); }
void be_clip_plane(struct be *b, DWORD i, const float *p) { IDirect3DDevice7_SetClipPlane(b->dev, i, (float *)p); }
HRESULT be_texture(struct be *b, DWORD stage, be_surf *t)
{
    return map_hr(IDirect3DDevice7_SetTexture(b->dev, stage, (IDirectDrawSurface7 *)t));
}

HRESULT be_target(struct be *b, be_surf *rt, be_surf *zb)
{
    IDirectDrawSurface7 *r = rt, *z = zb;
    if (r == b->rt && z == b->rt_z)
        return DC_OK;
    if (b->rt && b->rt_z)
        IDirectDrawSurface7_DeleteAttachedSurface(b->rt, 0, b->rt_z);
    if (b->rt_z)
        IDirectDrawSurface7_Release(b->rt_z);
    b->rt_z = NULL;
    HRESULT hr = DD_OK;
    if (z) {
        hr = IDirectDrawSurface7_AddAttachedSurface(r, z);
        if (SUCCEEDED(hr)) {
            b->rt_z = z;
            IDirectDrawSurface7_AddRef(z);
        }
    }
    if (r != b->rt) {
        hr = IDirect3DDevice7_SetRenderTarget(b->dev, r, 0);
        if (FAILED(hr))
            return map_hr(hr);
        IDirectDrawSurface7_AddRef(r);
        if (b->rt)
            IDirectDrawSurface7_Release(b->rt);
        b->rt = r;
    } else if (z) {
        /* the same target with another depth buffer: make the device see it */
        IDirect3DDevice7_SetRenderTarget(b->dev, r, 0);
    }
    return map_hr(hr);
}

HRESULT be_clear(struct be *b, DWORD n, const RECT *r, DWORD flags, DWORD color, float z, DWORD stencil)
{
    if (!b->rt_z)
        flags &= ~(DWORD)(D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL);
    if (!flags)
        return DC_OK;
    return map_hr(IDirect3DDevice7_Clear(b->dev, n, (D3DRECT *)r, flags, color, z, stencil));
}

HRESULT be_scene(struct be *b, int begin)
{
    return map_hr(begin ? IDirect3DDevice7_BeginScene(b->dev) : IDirect3DDevice7_EndScene(b->dev));
}

HRESULT be_validate(struct be *b, DWORD *passes)
{
    HRESULT hr = IDirect3DDevice7_ValidateDevice(b->dev, passes);
    if (SUCCEEDED(hr))
        return DC_OK;
    return hr;
}

/* ---------------------------------------------------------------- drawing */

DWORD fvf_stride(DWORD fvf)
{
    DWORD n = 0;
    switch (fvf & D3DFVF_POSITION_MASK) {
    case D3DFVF_XYZ: n = 12; break;
    case D3DFVF_XYZRHW: n = 16; break;
    case D3DFVF_XYZB1: n = 16; break;
    case D3DFVF_XYZB2: n = 20; break;
    case D3DFVF_XYZB3: n = 24; break;
    case D3DFVF_XYZB4: n = 28; break;
    case D3DFVF_XYZB5: n = 32; break;
    }
    if (fvf & D3DFVF_NORMAL) n += 12;
    if (fvf & 0x20) n += 4;              /* D3DFVF_PSIZE (D3D8) */
    if (fvf & D3DFVF_DIFFUSE) n += 4;
    if (fvf & D3DFVF_SPECULAR) n += 4;
    int nt = (int)((fvf & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT);
    for (int i = 0; i < nt; i++) {
        switch ((fvf >> (16 + 2 * i)) & 3) {
        case D3DFVF_TEXTUREFORMAT1: n += 4; break;
        case D3DFVF_TEXTUREFORMAT2: n += 8; break;
        case D3DFVF_TEXTUREFORMAT3: n += 12; break;
        case D3DFVF_TEXTUREFORMAT4: n += 16; break;
        }
    }
    return n;
}

static void strided_from_fvf(struct be_strided *s, DWORD fvf, const BYTE *v, DWORD stride)
{
    memset(s, 0, sizeof *s);
    DWORD o = 0;
    s->pos = v;
    s->pos_s = stride;
    switch (fvf & D3DFVF_POSITION_MASK) {
    case D3DFVF_XYZ: o = 12; break;
    case D3DFVF_XYZRHW: case D3DFVF_XYZB1: o = 16; break;
    case D3DFVF_XYZB2: o = 20; break;
    case D3DFVF_XYZB3: o = 24; break;
    case D3DFVF_XYZB4: o = 28; break;
    case D3DFVF_XYZB5: o = 32; break;
    }
    if (fvf & D3DFVF_NORMAL) { s->normal = v + o; s->normal_s = stride; o += 12; }
    if (fvf & 0x20) o += 4;
    if (fvf & D3DFVF_DIFFUSE) { s->diffuse = v + o; s->diffuse_s = stride; o += 4; }
    if (fvf & D3DFVF_SPECULAR) { s->specular = v + o; s->specular_s = stride; o += 4; }
    int nt = (int)((fvf & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT);
    for (int i = 0; i < nt && i < 8; i++) {
        s->tex[i] = v + o;
        s->tex_s[i] = stride;
        switch ((fvf >> (16 + 2 * i)) & 3) {
        case D3DFVF_TEXTUREFORMAT1: o += 4; break;
        case D3DFVF_TEXTUREFORMAT2: o += 8; break;
        case D3DFVF_TEXTUREFORMAT3: o += 12; break;
        case D3DFVF_TEXTUREFORMAT4: o += 16; break;
        }
    }
}

static HRESULT draw_hr(HRESULT hr)
{
    if (hr == DDERR_SURFACELOST)
        return DC_DEVICELOST;
    return SUCCEEDED(hr) ? DC_OK : DC_INVALIDCALL;
}

HRESULT be_draw_strided(struct be *b, DWORD pt, DWORD fvf, const struct be_strided *s, DWORD nv,
                        const WORD *idx, DWORD ni)
{
    D3DDRAWPRIMITIVESTRIDEDDATA sd;
    memset(&sd, 0, sizeof sd);
    sd.position.lpvData = (void *)s->pos; sd.position.dwStride = s->pos_s;
    sd.normal.lpvData = (void *)s->normal; sd.normal.dwStride = s->normal_s;
    sd.diffuse.lpvData = (void *)s->diffuse; sd.diffuse.dwStride = s->diffuse_s;
    sd.specular.lpvData = (void *)s->specular; sd.specular.dwStride = s->specular_s;
    for (int i = 0; i < 8; i++) {
        sd.textureCoords[i].lpvData = (void *)s->tex[i];
        sd.textureCoords[i].dwStride = s->tex_s[i];
    }
    fvf &= ~(DWORD)0x20;                 /* point size: not in DX7 */
    HRESULT hr = idx ? IDirect3DDevice7_DrawIndexedPrimitiveStrided(b->dev, (D3DPRIMITIVETYPE)pt, fvf, &sd, nv,
                                                                    (WORD *)idx, ni, 0)
                     : IDirect3DDevice7_DrawPrimitiveStrided(b->dev, (D3DPRIMITIVETYPE)pt, fvf, &sd, nv, 0);
    return draw_hr(hr);
}

HRESULT be_draw(struct be *b, DWORD pt, DWORD fvf, const void *v, DWORD stride, DWORD nv, const WORD *idx, DWORD ni)
{
    if (stride != fvf_stride(fvf) || (fvf & 0x20)) {
        struct be_strided s;
        strided_from_fvf(&s, fvf, v, stride);
        return be_draw_strided(b, pt, fvf, &s, nv, idx, ni);
    }
    HRESULT hr = idx ? IDirect3DDevice7_DrawIndexedPrimitive(b->dev, (D3DPRIMITIVETYPE)pt, fvf, (void *)v, nv,
                                                             (WORD *)idx, ni, 0)
                     : IDirect3DDevice7_DrawPrimitive(b->dev, (D3DPRIMITIVETYPE)pt, fvf, (void *)v, nv, 0);
    return draw_hr(hr);
}

HRESULT be_process(struct be *b, DWORD fvf, const void *v, DWORD stride, DWORD n, DWORD out_fvf, void *out,
                   DWORD out_stride, int lighting)
{
    D3DVERTEXBUFFERDESC d;
    IDirect3DVertexBuffer7 *src = NULL, *dst = NULL;
    HRESULT hr;
    DWORD in_fvf = fvf & ~(DWORD)0x20, ss = fvf_stride(in_fvf);
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwCaps = D3DVBCAPS_SYSTEMMEMORY;
    d.dwFVF = in_fvf;
    d.dwNumVertices = n;
    if (FAILED(hr = IDirect3D7_CreateVertexBuffer(b->d3d, &d, &src, 0)))
        return DC_INVALIDCALL;
    d.dwFVF = out_fvf;
    if (FAILED(hr = IDirect3D7_CreateVertexBuffer(b->d3d, &d, &dst, 0))) {
        IDirect3DVertexBuffer7_Release(src);
        return DC_INVALIDCALL;
    }
    BYTE *p;
    hr = IDirect3DVertexBuffer7_Lock(src, DDLOCK_WAIT, (void **)&p, NULL);
    if (SUCCEEDED(hr)) {
        if (ss == stride && !(fvf & 0x20)) {
            memcpy(p, v, n * ss);
        } else {
            /* drop the point size and any padding */
            struct be_strided st;
            strided_from_fvf(&st, fvf, v, stride);
            DWORD psz = (DWORD)(st.normal ? 12 : 0), pos = fvf_stride(in_fvf & D3DFVF_POSITION_MASK);
            int nt = (int)((fvf & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT);
            for (DWORD i = 0; i < n; i++) {
                BYTE *o = p + i * ss;
                memcpy(o, st.pos + i * stride, pos);
                o += pos;
                if (st.normal) { memcpy(o, st.normal + i * stride, psz); o += psz; }
                if (st.diffuse) { memcpy(o, st.diffuse + i * stride, 4); o += 4; }
                if (st.specular) { memcpy(o, st.specular + i * stride, 4); o += 4; }
                for (int t = 0; t < nt && t < 8; t++) {
                    DWORD f = (fvf >> (16 + 2 * t)) & 3;
                    DWORD sz = f == D3DFVF_TEXTUREFORMAT1 ? 4 : f == D3DFVF_TEXTUREFORMAT3 ? 12 : f == D3DFVF_TEXTUREFORMAT4 ? 16 : 8;
                    memcpy(o, st.tex[t] + i * stride, sz);
                    o += sz;
                }
            }
        }
        IDirect3DVertexBuffer7_Unlock(src);
        hr = IDirect3DVertexBuffer7_ProcessVertices(dst, D3DVOP_TRANSFORM | D3DVOP_CLIP | (lighting ? D3DVOP_LIGHT : 0),
                                                    0, n, src, 0, b->dev, 0);
        if (SUCCEEDED(hr) && SUCCEEDED(IDirect3DVertexBuffer7_Lock(dst, DDLOCK_WAIT | DDLOCK_READONLY, (void **)&p, NULL))) {
            DWORD ds = fvf_stride(out_fvf);
            for (DWORD i = 0; i < n; i++)
                memcpy((BYTE *)out + i * out_stride, p + i * ds, ds < out_stride ? ds : out_stride);
            IDirect3DVertexBuffer7_Unlock(dst);
        }
    }
    IDirect3DVertexBuffer7_Release(dst);
    IDirect3DVertexBuffer7_Release(src);
    return SUCCEEDED(hr) ? DC_OK : DC_INVALIDCALL;
}

/* --------------------------------------------------------------- Present */

static HRESULT to_window(struct be *b, IDirectDrawSurface7 *s, const RECT *src, const RECT *dst, HWND w)
{
    RECT cr, d;
    if (!w)
        w = b->p.hwnd ? b->p.hwnd : b->p.focus;
    if (!GetClientRect(w, &cr))
        return DC_INVALIDCALL;
    d = dst ? *dst : cr;
    POINT o = { 0, 0 };
    ClientToScreen(w, &o);
    rc_off(&d, o.x, o.y);
    if (b->clip)
        IDirectDrawClipper_SetHWnd(b->clip, 0, w);
    HRESULT hr = IDirectDrawSurface7_Blt(b->front, &d, s, (RECT *)src, DDBLT_WAIT, NULL);
    return hr == DDERR_SURFACELOST ? DC_DEVICELOST : DC_OK;
}

#ifdef __MMX__
#include <mmintrin.h>
typedef __m64 m64u __attribute__((aligned(1), may_alias));
#endif

/* n pixels from one 16-bit format to the other. The 486 build takes two
 * at a time, the others four. To 5-5-5 green loses its low bit, to 5-6-5 its low
 * bit repeats the high one. Bit 15 of X1R5G5B5 may be set. */
static void to_555(WORD *d, const WORD *s, DWORD n)
{
#ifdef __MMX__
    const __m64 high = _mm_set1_pi16(0x7FE0), blue = _mm_set1_pi16(0x001F);
    for (; n >= 8; n -= 8, s += 8, d += 8) {
        __m64 a = *(const m64u *)s, b = *(const m64u *)(s + 4);
        *(m64u *)d = _mm_or_si64(_mm_and_si64(_mm_srli_pi16(a, 1), high), _mm_and_si64(a, blue));
        *(m64u *)(d + 4) = _mm_or_si64(_mm_and_si64(_mm_srli_pi16(b, 1), high), _mm_and_si64(b, blue));
    }
#else
    for (; n >= 8; n -= 8, s += 8, d += 8) {
        const DWORD *from = (const DWORD *)s;
        DWORD *to = (DWORD *)d;
#define PAIR(i) to[i] = (from[i] >> 1 & 0x7FE07FE0) | (from[i] & 0x001F001F)
        PAIR(0); PAIR(1); PAIR(2); PAIR(3);
#undef PAIR
    }
#endif
    for (; n; n--, s++)
        *d++ = (WORD)((*s >> 1 & 0x7FE0) | (*s & 0x1F));
}

static void to_565(WORD *d, const WORD *s, DWORD n)
{
#ifdef __MMX__
    const __m64 high = _mm_set1_pi16(0x7FE0), low = _mm_set1_pi16(0x7FFF), green = _mm_set1_pi16(0x0020);
    for (; n >= 8; n -= 8, s += 8, d += 8) {
        /* the high fields twice: one bit to the left */
        __m64 a = *(const m64u *)s, b = *(const m64u *)(s + 4);
        *(m64u *)d = _mm_or_si64(_mm_add_pi16(_mm_and_si64(a, low), _mm_and_si64(a, high)),
                                 _mm_and_si64(_mm_srli_pi16(a, 4), green));
        *(m64u *)(d + 4) = _mm_or_si64(_mm_add_pi16(_mm_and_si64(b, low), _mm_and_si64(b, high)),
                                       _mm_and_si64(_mm_srli_pi16(b, 4), green));
    }
#else
    for (; n >= 8; n -= 8, s += 8, d += 8) {
        const DWORD *from = (const DWORD *)s;
        DWORD *to = (DWORD *)d;
#define PAIR(i) to[i] = ((from[i] & 0x7FFF7FFF) + (from[i] & 0x7FE07FE0)) | (from[i] >> 4 & 0x00200020)
        PAIR(0); PAIR(1); PAIR(2); PAIR(3);
#undef PAIR
    }
#endif
    for (; n; n--, s++)
        *d++ = (WORD)(((*s & 0x7FFF) + (*s & 0x7FE0)) | (*s >> 4 & 0x20));
}

/* b->back in the other 16-bit format into the chain's surface to */
static HRESULT convert_page(struct be *b, IDirectDrawSurface7 *to)
{
    BYTE *s, *d;
    int sp, dp;
    HRESULT hr = be_lock(to, NULL, 0, (void **)&d, &dp);
    if (FAILED(hr))
        return hr;
    hr = be_lock(b->back, NULL, 1, (void **)&s, &sp);
    if (FAILED(hr)) {
        be_unlock(to);
        return hr;
    }
    void (*row)(WORD *, const WORD *, DWORD) = b->p.fmt == FMT_R5G6B5 ? to_555 : to_565;
    for (DWORD y = 0; y < b->p.h; y++, s += sp, d += dp)
        row((WORD *)d, (const WORD *)s, b->p.w);
#ifdef __MMX__
    _mm_empty();
#endif
    be_unlock(b->back);
    be_unlock(to);
    return DC_OK;
}

HRESULT be_present(struct be *b, const RECT *src, const RECT *dst, HWND over)
{
    if (!b->dev)
        return DC_DEVICELOST;
    if (b->p.windowed)
        return to_window(b, b->back, src, dst, over);
    HRESULT hr;
    if (b->page && !src && !dst && (b->p.copy || b->page_sys)) {
        /* the whole frame would be copied to the screen: convert it there */
        if (!b->p.copy && !b->p.novsync)
            IDirectDraw7_WaitForVerticalBlank(b->dd, DDWAITVB_BLOCKBEGIN, NULL);
        return convert_page(b, b->front);
    }
    if (b->page && FAILED(hr = convert_page(b, b->page)))
        return hr;
    if (b->p.copy || src || dst)
        hr = IDirectDrawSurface7_Blt(b->front, (RECT *)dst, b->page ? b->page : b->back, (RECT *)src, DDBLT_WAIT, NULL);
    else
        hr = IDirectDrawSurface7_Flip(b->front, NULL, DDFLIP_WAIT | (b->p.novsync ? DDFLIP_NOVSYNC : 0));
    if (hr == DDERR_SURFACELOST)
        return DC_DEVICELOST;
    return DC_OK;
}

HRESULT be_present_surface(struct be *b, be_surf *s, const RECT *src, const RECT *dst, HWND w)
{
    if (!b->p.windowed)
        return DC_INVALIDCALL;
    return to_window(b, s, src, dst, w);
}
