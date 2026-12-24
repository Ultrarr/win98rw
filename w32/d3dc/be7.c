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

/* the window of the cooperative level */
static HWND focus_of(const struct be_params *p) { return p->focus ? p->focus : p->hwnd; }

static void init_desc(DDSURFACEDESC2 *d)
{
    memset(d, 0, sizeof *d);
    d->dwSize = sizeof *d;
}

static void get_desc(IDirectDrawSurface7 *s, DDSURFACEDESC2 *d)
{
    init_desc(d);
    IDirectDrawSurface7_GetSurfaceDesc(s, d);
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
        pf->dwZBitMask = 0xFFFFFFFF >> (32 - f->depth) << (f->bpp - f->depth);      /* the high bits */
        pf->dwStencilBitMask = (1u << f->stencil) - 1;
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
    init_desc(&d);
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
    const D3DPRIMCAPS *t = &d->dpcTriCaps;
    c->misc = t->dwMiscCaps; c->raster = t->dwRasterCaps; c->zcmp = t->dwZCmpCaps;
    c->src = t->dwSrcBlendCaps; c->dst = t->dwDestBlendCaps; c->acmp = t->dwAlphaCmpCaps;
    c->shade = t->dwShadeCaps; c->tex = t->dwTextureCaps; c->filter = t->dwTextureFilterCaps;
    c->addr = t->dwTextureAddressCaps;
    c->max_tex_w = d->dwMaxTextureWidth; c->max_tex_h = d->dwMaxTextureHeight;
    c->max_repeat = d->dwMaxTextureRepeat; c->max_aspect = d->dwMaxTextureAspectRatio;
    c->max_aniso = d->dwMaxAnisotropy;
    c->guard_l = d->dvGuardBandLeft; c->guard_t = d->dvGuardBandTop;
    c->guard_r = d->dvGuardBandRight; c->guard_b = d->dvGuardBandBottom;
    c->extents_adjust = d->dvExtentsAdjust;
    c->stencil_caps = d->dwStencilCaps; c->texop_caps = d->dwTextureOpCaps;
    c->max_stages = d->wMaxTextureBlendStages; c->max_textures = d->wMaxSimultaneousTextures;
    c->max_lights = d->dwMaxActiveLights; c->vp_caps = d->dwVertexProcessingCaps;
    c->max_clip_planes = d->wMaxUserClipPlanes; c->max_blend_mats = d->wMaxVertexBlendMatrices;
    c->hal = guid_hal;
    return 1;
}

/* ---------------------------------------------------------------- devices */

/* what the rasterizer draws into: it reads what it drew, so not from the card */
#define TARGET_CAPS (DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | DDSCAPS_SYSTEMMEMORY)

static IDirectDrawSurface7 *mk_surf(IDirectDraw7 *dd, DWORD w, DWORD h, DWORD fmt, DWORD caps, int levels, HRESULT *hr)
{
    DDSURFACEDESC2 d;
    init_desc(&d);
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    d.dwWidth = w;
    d.dwHeight = h;
    d.ddsCaps.dwCaps = caps;
    if (levels > 1) {
        d.dwFlags |= DDSD_MIPMAPCOUNT;
        d.dwMipMapCount = (DWORD)levels;
        d.ddsCaps.dwCaps |= DDSCAPS_MIPMAP | DDSCAPS_COMPLEX;
    }
    fmt_to_pf(fmt, &d.ddpfPixelFormat);
    IDirectDrawSurface7 *s = NULL;
    *hr = IDirectDraw7_CreateSurface(dd, &d, &s, NULL);
    return SUCCEEDED(*hr) ? s : NULL;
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
    if (b->rt && b->rt_z)
        IDirectDrawSurface7_DeleteAttachedSurface(b->rt, 0, b->rt_z);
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
    hr = IDirectDraw7_SetCooperativeLevel(b->dd, focus_of(p), coop);
    if (FAILED(hr))
        return map_hr(hr);
    DDSURFACEDESC2 d;
    init_desc(&d);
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
        get_desc(b->front, &d);
        if (pf_to_fmt(&d.ddpfPixelFormat) != p->fmt)
            return DC_INVALIDCALL;      /* the back buffer must match the desktop */
        if (SUCCEEDED(IDirectDraw7_CreateClipper(b->dd, 0, &b->clip, NULL))) {
            IDirectDrawClipper_SetHWnd(b->clip, 0, p->hwnd ? p->hwnd : p->focus);
            IDirectDrawSurface7_SetClipper(b->front, b->clip);
        }
        b->back = mk_surf(b->dd, p->w, p->h, p->fmt, TARGET_CAPS, 1, &hr);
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
        get_desc(b->back, &d);
        if (f->bpp == 16 && pf_to_fmt(&d.ddpfPixelFormat) != p->fmt) {
            IDirectDrawSurface7 *own = mk_surf(b->dd, p->w, p->h, p->fmt, TARGET_CAPS, 1, &hr);
            if (!own)
                return map_hr(hr);
            b->page = b->back;
            b->page_sys = (d.ddsCaps.dwCaps & DDSCAPS_SYSTEMMEMORY) != 0;
            b->back = own;
        }
    }
    if (p->zfmt) {
        get_desc(b->back, &d);
        DWORD mem = d.ddsCaps.dwCaps & (DDSCAPS_SYSTEMMEMORY | DDSCAPS_VIDEOMEMORY);
        b->zbuf = mk_surf(b->dd, p->w, p->h, p->zfmt, DDSCAPS_ZBUFFER | mem, 1, &hr);
        if (!b->zbuf && mem == DDSCAPS_VIDEOMEMORY)
            b->zbuf = mk_surf(b->dd, p->w, p->h, p->zfmt, DDSCAPS_ZBUFFER, 1, &hr);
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
        IDirectDraw7_SetCooperativeLevel(b->dd, focus_of(&b->p), DDSCL_NORMAL);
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
    HWND was = focus_of(&b->p);
    if (was != focus_of(p))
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

static IDirectDrawGammaControl *gamma_of(struct be *b)
{
    IDirectDrawGammaControl *g = NULL;
    if (!b->front ||
        FAILED(IDirectDrawSurface7_QueryInterface(b->front, &IID_IDirectDrawGammaControl, (void **)&g)))
        return NULL;
    return g;
}

void be_gamma(struct be *b, const WORD *ramp)
{
    IDirectDrawGammaControl *g = gamma_of(b);
    if (g) {
        IDirectDrawGammaControl_SetGammaRamp(g, 0, (DDGAMMARAMP *)ramp);
        IDirectDrawGammaControl_Release(g);
    }
}

int be_get_gamma(struct be *b, WORD *ramp)
{
    IDirectDrawGammaControl *g = gamma_of(b);
    if (!g)
        return 0;
    int ok = SUCCEEDED(IDirectDrawGammaControl_GetGammaRamp(g, 0, (DDGAMMARAMP *)ramp));
    IDirectDrawGammaControl_Release(g);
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
    LONGLONG frame = f.QuadPart / hz ? f.QuadPart / hz : 1;
    DWORD pos = (DWORD)(c.QuadPart % frame * total / frame);
    *vblank = pos >= h;
    *line = *vblank ? 0 : pos;
    return 1;
}

/* --------------------------------------------------------------- surfaces */

be_surf *be_surf_create(struct be *b, DWORD w, DWORD h, DWORD fmt, int kind, int levels, HRESULT *hr)
{
    DWORD caps;
    switch (kind) {
    case BE_TARGET: caps = TARGET_CAPS; break;
    case BE_DEPTH: caps = DDSCAPS_ZBUFFER | DDSCAPS_SYSTEMMEMORY; break;
    case BE_TEXTURE: caps = DDSCAPS_TEXTURE | DDSCAPS_SYSTEMMEMORY; break;
    case BE_TEXTURE_RT: caps = DDSCAPS_TEXTURE | DDSCAPS_3DDEVICE | DDSCAPS_SYSTEMMEMORY; break;
    default: caps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY; break;
    }
    HRESULT r;
    IDirectDrawSurface7 *s = mk_surf(b->dd, w, h, fmt, caps, levels, &r);
    *hr = s ? DC_OK : map_hr(r);
    return s;
}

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
    init_desc(&d);
    HRESULT hr = IDirectDrawSurface7_Lock((IDirectDrawSurface7 *)s, (RECT *)r, &d,
                                         DDLOCK_WAIT | DDLOCK_NOSYSLOCK | (readonly ? DDLOCK_READONLY : 0), NULL);
    if (FAILED(hr))
        return map_hr(hr);
    *bits = d.lpSurface;
    *pitch = (int)d.lPitch;
    return DC_OK;
}

void be_unlock(be_surf *s) { IDirectDrawSurface7_Unlock((IDirectDrawSurface7 *)s, NULL); }

/* the format with its alpha, and the whole surface as a rectangle */
static const struct fmt_info *surf_fmt(IDirectDrawSurface7 *s, RECT *all)
{
    DDSURFACEDESC2 d;
    get_desc(s, &d);
    const DDPIXELFORMAT *pf = &d.ddpfPixelFormat;
    rc_set(all, 0, 0, (int)d.dwWidth, (int)d.dwHeight);
    DWORD f = pf_to_fmt(pf), a = pf->dwRGBAlphaBitMask;
    if (pf->dwFlags & DDPF_ZBUFFER)
        f = FMT_D16;
    else if (f == FMT_X8R8G8B8 && a)
        f = FMT_A8R8G8B8;
    else if (f == FMT_X1R5G5B5 && a == 0x8000)
        f = FMT_A1R5G5B5;
    else if (pf->dwRGBBitCount == 16 && a == 0xF000)
        f = FMT_A4R4G4B4;
    else if (pf->dwRGBBitCount == 16 && pf->dwRBitMask == 0x0F00)
        f = FMT_X4R4G4B4;
    return fmt_find(f);
}

static int shift_of(DWORD m) { int s = 0; if (!m) return 0; while (!(m & 1)) { m >>= 1; s++; } return s; }
static int bits_of(DWORD m) { int n = 0; while (m) { n += (int)(m & 1); m >>= 1; } return n; }

/* Pixels of a format to and from A8R8G8B8. A channel of fewer than 8
 * bits is widened through a table; one that is not there reads as 0,
 * alpha as 255. */
struct px {
    int bpp;
    struct { DWORD mask; int shift, bits; BYTE wide[64]; } c[4];   /* a, r, g, b */
};

static void px_init(struct px *x, const struct fmt_info *f)
{
    const DWORD mask[4] = { f->a, f->r, f->g, f->b };
    x->bpp = f->bpp;
    for (int k = 0; k < 4; k++) {
        int bits = bits_of(mask[k]);
        x->c[k].mask = mask[k];
        x->c[k].shift = shift_of(mask[k]);
        x->c[k].bits = bits;
        x->c[k].wide[0] = !bits && !k ? 255 : 0;
        DWORD max = (1u << bits) - 1;
        for (DWORD v = 1; bits < 8 && v <= max; v++)
            x->c[k].wide[v] = (BYTE)((v * 255 + max / 2) / max);
    }
}

static DWORD to_argb(const struct px *x, DWORD p)
{
    DWORD out = 0;
    for (int k = 0; k < 4; k++) {
        DWORD v = (p & x->c[k].mask) >> x->c[k].shift;
        out = out << 8 | (x->c[k].bits < 8 ? x->c[k].wide[v] : v);
    }
    return out;
}

static DWORD from_argb(const struct px *x, DWORD c)
{
    DWORD out = 0;
    for (int k = 0; k < 4; k++, c <<= 8)
        out |= (c >> 24 >> (8 - x->c[k].bits)) << x->c[k].shift;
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

/* walks n steps over a range of size cells: the cell is at + i * size / n */
struct step { int at, whole, part, rest, n; };

static void step_init(struct step *s, int at, int size, int n)
{
    *s = (struct step){ at, size / n, size % n, 0, n };
}

static void step(struct step *s)
{
    s->at += s->whole;
    s->rest += s->part;
    if (s->rest >= s->n) {
        s->rest -= s->n;
        s->at++;
    }
}

/* the average of four pixels, rounded */
static DWORD mix4(DWORD a, DWORD b, DWORD c, DWORD d)
{
    const DWORD m = 0x00FF00FF, two = 0x00020002;
    DWORD lo = ((a & m) + (b & m) + (c & m) + (d & m) + two) >> 2 & m;
    DWORD hi = ((a >> 8 & m) + (b >> 8 & m) + (c >> 8 & m) + (d >> 8 & m) + two) >> 2 & m;
    return hi << 8 | lo;
}

HRESULT be_copy(be_surf *dst, const RECT *dr, be_surf *src, const RECT *sr, int filter)
{
    RECT d, s, all_d, all_s;
    const struct fmt_info *fd = surf_fmt(dst, &all_d), *fs = surf_fmt(src, &all_s);
    d = dr ? *dr : all_d;
    s = sr ? *sr : all_s;
    if (rc_empty(&d) || rc_empty(&s) || d.left < 0 || d.top < 0 || d.right > all_d.right || d.bottom > all_d.bottom ||
        s.left < 0 || s.top < 0 || s.right > all_s.right || s.bottom > all_s.bottom)
        return DC_INVALIDCALL;
    int w = d.right - d.left, h = d.bottom - d.top, ws = s.right - s.left, hs = s.bottom - s.top;
    if (w == ws && h == hs)
        filter = 0;
    if (!filter && (fd == fs || (fd && fs && fd->bpp == fs->bpp && fd->r == fs->r && fd->g == fs->g)))
        return map_hr(IDirectDrawSurface7_Blt((IDirectDrawSurface7 *)dst, &d, (IDirectDrawSurface7 *)src, &s,
                                              DDBLT_WAIT, NULL));
    /* different formats: through ARGB, nearest */
    if (!fd || !fs || (fd->flags & FI_DEPTH) || (fs->flags & FI_DEPTH) || fd->fmt == FMT_P8 || fs->fmt == FMT_P8 ||
        src == dst)
        return DC_INVALIDCALL;
    void *db, *sb;
    int dp, sp;
    if (FAILED(be_lock(src, NULL, 1, &sb, &sp)))
        return DC_INVALIDCALL;
    if (FAILED(be_lock(dst, NULL, 0, &db, &dp))) {
        be_unlock(src);
        return DC_INVALIDCALL;
    }
    struct px to, from;
    px_init(&to, fd);
    px_init(&from, fs);
    int bd = fd->bpp / 8, bs = fs->bpp / 8;
    struct step y, x;
    step_init(&y, s.top, hs, h);
    for (int j = 0; j < h; j++, step(&y)) {
        BYTE *o = (BYTE *)db + (d.top + j) * dp + d.left * bd;
        const BYTE *i = (const BYTE *)sb + y.at * sp;
        /* filter: a 2x2 box around the sample (the mip chain's filter) */
        const BYTE *i2 = y.at + 1 < s.bottom && hs > h ? i + sp : i;
        step_init(&x, s.left, ws, w);
        for (int k = 0; k < w; k++, o += bd, step(&x)) {
            DWORD c = to_argb(&from, get_px(i + x.at * bs, from.bpp));
            if (filter) {
                int right = (x.at + 1 < s.right && ws > w ? x.at + 1 : x.at) * bs;
                c = mix4(c, to_argb(&from, get_px(i + right, from.bpp)),
                         to_argb(&from, get_px(i2 + x.at * bs, from.bpp)),
                         to_argb(&from, get_px(i2 + right, from.bpp)));
            }
            put_px(o, to.bpp, from_argb(&to, c));
        }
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
    RECT all;
    const struct fmt_info *f = surf_fmt(dst, &all);
    struct px to;
    if (!f)
        return DC_INVALIDCALL;
    px_init(&to, f);
    DDBLTFX fx;
    memset(&fx, 0, sizeof fx);
    fx.dwSize = sizeof fx;
    fx.dwFillColor = from_argb(&to, argb);
    return map_hr(IDirectDrawSurface7_Blt((IDirectDrawSurface7 *)dst, (RECT *)r, NULL, NULL,
                                          DDBLT_COLORFILL | DDBLT_WAIT, &fx));
}

void be_draw_cursor(be_surf *s, const DWORD *argb, int w, int h, int x, int y)
{
    RECT all;
    const struct fmt_info *f = surf_fmt(s, &all);
    struct px to;
    void *bits;
    int pitch;
    if (!f || (f->flags & FI_DEPTH) || f->bpp < 16 || FAILED(be_lock(s, NULL, 0, &bits, &pitch)))
        return;
    px_init(&to, f);
    for (int j = imax(0, -y); j < imin(h, all.bottom - y); j++)
        for (int i = imax(0, -x); i < imin(w, all.right - x); i++) {
            DWORD c = argb[j * w + i];
            if (c >> 24 >= 128)
                put_px((BYTE *)bits + (y + j) * pitch + (x + i) * (f->bpp / 8), f->bpp, from_argb(&to, c | 0xFF000000));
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

/* what DX7 formats do not have */
#define F_PSIZE 0x20                    /* D3DFVF_PSIZE: Direct3D 8 */
#define F_W 0x4000                      /* D3DFVF_XYZW is D3DFVF_XYZ with it: Direct3D 9, for shaders;
                                         * fixed function takes w as 1 */

static void strided_from_fvf(D3DDRAWPRIMITIVESTRIDEDDATA *s, DWORD fvf, const BYTE *v, DWORD stride)
{
    struct fvf_layout l;
    fvf_layout(fvf, &l);
    memset(s, 0, sizeof *s);
#define PART(part, offset) (s->part.lpvData = (void *)(v + (offset)), s->part.dwStride = stride)
    PART(position, 0);
    if (fvf & D3DFVF_NORMAL)
        PART(normal, l.normal);
    if (fvf & D3DFVF_DIFFUSE)
        PART(diffuse, l.diffuse);
    if (fvf & D3DFVF_SPECULAR)
        PART(specular, l.specular);
    for (int i = 0; i < l.ntex; i++)
        PART(textureCoords[i], l.tex[i]);
#undef PART
}

static HRESULT draw_hr(HRESULT hr)
{
    if (hr == DDERR_SURFACELOST)
        return DC_DEVICELOST;
    return SUCCEEDED(hr) ? DC_OK : DC_INVALIDCALL;
}

HRESULT be_draw(struct be *b, DWORD pt, DWORD fvf, const void *v, DWORD stride, DWORD nv, const WORD *idx, DWORD ni)
{
    D3DPRIMITIVETYPE type = (D3DPRIMITIVETYPE)pt;
    HRESULT hr;
    if (stride != fvf_stride(fvf) || (fvf & (F_PSIZE | F_W))) {
        D3DDRAWPRIMITIVESTRIDEDDATA s;
        strided_from_fvf(&s, fvf, v, stride);
        fvf &= ~(DWORD)(F_PSIZE | F_W);
        hr = idx ? IDirect3DDevice7_DrawIndexedPrimitiveStrided(b->dev, type, fvf, &s, nv, (WORD *)idx, ni, 0)
                 : IDirect3DDevice7_DrawPrimitiveStrided(b->dev, type, fvf, &s, nv, 0);
    } else {
        hr = idx ? IDirect3DDevice7_DrawIndexedPrimitive(b->dev, type, fvf, (void *)v, nv, (WORD *)idx, ni, 0)
                 : IDirect3DDevice7_DrawPrimitive(b->dev, type, fvf, (void *)v, nv, 0);
    }
    return draw_hr(hr);
}

HRESULT be_process(struct be *b, DWORD fvf, const void *v, DWORD stride, DWORD n, DWORD out_fvf, void *out,
                   DWORD out_stride, int lighting)
{
    D3DVERTEXBUFFERDESC d;
    IDirect3DVertexBuffer7 *src = NULL, *dst = NULL;
    HRESULT hr;
    DWORD in_fvf = fvf & ~(DWORD)(F_PSIZE | F_W), ss = fvf_stride(in_fvf);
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
        /* without w, the point size and any padding */
        struct fvf_layout l;
        fvf_layout(fvf, &l);
        DWORD size = l.tex[l.ntex], gap = fvf & F_PSIZE ? 4 : 0;
        DWORD pos = fvf & F_W ? 12 : l.normal, normal = l.diffuse - gap - l.normal, head = pos + normal;
        for (DWORD i = 0; i < n; i++, p += ss, v = (const BYTE *)v + stride) {
            memcpy(p, v, pos);
            memcpy(p + pos, (const BYTE *)v + l.normal, normal);
            memcpy(p + head, (const BYTE *)v + l.diffuse, size - l.diffuse);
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
