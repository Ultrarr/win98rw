/* The back end of D3D8/D3D9: DirectDraw 7 surfaces and an
 * IDirect3DDevice7 of D3DIM.DLL. bepixel.c has what goes through the pixels
 * of surfaces, bepage.c Present.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define BE7_GUIDS
#include "be7.h"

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
    if (fmt == FMT_A8) {
        pf->dwFlags = DDPF_ALPHA;
        pf->dwAlphaBitDepth = 8;
        pf->dwRGBAlphaBitMask = f->a;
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

static IDirectDrawSurface7 *mk_surf2(IDirectDraw7 *dd, DWORD w, DWORD h, DWORD fmt, DWORD caps, DWORD caps2, int levels,
                                     void *bits, HRESULT *hr)
{
    DDSURFACEDESC2 d;
    init_desc(&d);
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    d.dwWidth = w;
    d.dwHeight = h;
    d.ddsCaps.dwCaps = caps;
    d.ddsCaps.dwCaps2 = caps2;
    if (bits) {
        d.dwFlags |= DDSD_LPSURFACE | DDSD_PITCH;
        d.lpSurface = bits;
        d.lPitch = (LONG)fmt_pitch(fmt, w);
    }
    if (levels > 1) {
        d.dwFlags |= DDSD_MIPMAPCOUNT;
        d.dwMipMapCount = (DWORD)levels;
        d.ddsCaps.dwCaps |= DDSCAPS_MIPMAP | DDSCAPS_COMPLEX;
    }
    fmt_to_pf(fmt, &d.ddpfPixelFormat);
    IDirectDrawSurface7 *s = NULL;
#if D3D_VER == 8
    /* DirectDraw 7 rejects non-power-of-two mip chains. Keep that rule
     * on its public interface and use the same allocator underneath. */
    if (levels > 1 && !caps2 && ((w & (w - 1)) || (h & (h - 1)))) {
        HRESULT (WINAPI *create)(IDirectDraw7 *, DDSURFACEDESC2 *, IDirectDrawSurface7 **) =
            (void *)GetProcAddress(GetModuleHandleA("DDRAW.DLL"), "W98RW_DDCreateTexture8");
        if (create) {
            *hr = create(dd, &d, &s);
            return SUCCEEDED(*hr) ? s : NULL;
        }
    }
#endif
    *hr = IDirectDraw7_CreateSurface(dd, &d, &s, NULL);
    return SUCCEEDED(*hr) ? s : NULL;
}

static IDirectDrawSurface7 *mk_surf(IDirectDraw7 *dd, DWORD w, DWORD h, DWORD fmt, DWORD caps, int levels, HRESULT *hr)
{
    return mk_surf2(dd, w, h, fmt, caps, 0, levels, NULL, hr);
}

HRESULT map_hr(HRESULT hr)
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
    for (int i = 0; i < 3; i++) {
        if (b->queue[i])
            IDirectDrawSurface7_Release(b->queue[i]);
        b->queue[i] = NULL;
    }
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
    HWND window = focus_of(p);
#if D3D_VER == 8
    if (!p->windowed) {
        window = p->hwnd;
        if (!b->hook) {
            /* CreateDevice hooks the focus window. Entering fullscreen
             * by Reset hooks the presentation window instead. */
            b->hook = b->d3d && b->p.windowed ? window : focus_of(p);
        }
        if (b->hook != window || focus_of(p) != window) {
            if (!b->mode_set) {
                hr = IDirectDraw7_SetCooperativeLevel(b->dd, b->hook, DDSCL_SETFOCUSWINDOW);
                if (FAILED(hr))
                    return map_hr(hr);
            }
            coop |= DDSCL_SETDEVICEWINDOW;
        }
    } else
        b->hook = NULL;
#endif
    hr = IDirectDraw7_SetCooperativeLevel(b->dd, window, coop);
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
        b->back = mk_surf(b->dd, p->w, p->h, p->window_fmt, TARGET_CAPS, 1, &hr);
        if (!b->back)
            return map_hr(hr);
        if (p->backbuffers > 1) {
            for (int i = 0; i < p->backbuffers; i++) {
                b->queue[i] = mk_surf(b->dd, p->w, p->h, p->window_fmt, TARGET_CAPS, 1, &hr);
                if (!b->queue[i])
                    return map_hr(hr);
            }
        }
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
    if (was != focus_of(p) || (D3D_VER == 8 && !b->p.windowed && b->p.hwnd != p->hwnd)) {
        RECT old;
        BOOL keep = !p->windowed && b->p.hwnd != p->hwnd && GetWindowRect(b->p.hwnd, &old);
        IDirectDraw7_SetCooperativeLevel(b->dd, was, DDSCL_NORMAL);
        if (keep)
            SetWindowPos(b->p.hwnd, NULL, old.left, old.top, old.right - old.left, old.bottom - old.top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        b->mode_set = 0;
    }
    HRESULT hr = open_surfaces(b, p);
    if (FAILED(hr))
        free_surfaces(b);
    return hr;
}

HRESULT be_coop(struct be *b)
{
    if (FAILED(IDirectDraw7_TestCooperativeLevel(b->dd)))
        return DC_DEVICELOST;
    if (!b->dev)
        return DC_DEVICENOTRESET;
    if (IDirectDrawSurface7_IsLost(b->front) == DDERR_SURFACELOST ||
        IDirectDrawSurface7_IsLost(b->page ? b->page : b->back) == DDERR_SURFACELOST)
        return DC_DEVICENOTRESET;
    return DC_OK;
}

be_surf *be_backbuffer(struct be *b, UINT i) { return i ? b->queue[i - 1] : b->back; }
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

/* Each CPU level has a DirectDraw view of its slice of the texture.
 * Copies and locks must see the same bytes without a staging copy. */
be_surf *be_cpu_level(struct be *b, DWORD w, DWORD h, DWORD fmt, void *bits, HRESULT *hr)
{
    HRESULT r;
    be_surf *s = mk_surf2(b->dd, w, h, fmt, DDSCAPS_TEXTURE | DDSCAPS_SYSTEMMEMORY, 0, 1, bits, &r);
    *hr = map_hr(r);
    return s;
}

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

be_surf *be_cube_create(struct be *b, DWORD edge, DWORD fmt, int kind, int levels, HRESULT *hr)
{
    HRESULT r;
    DWORD caps = DDSCAPS_TEXTURE | DDSCAPS_COMPLEX | DDSCAPS_SYSTEMMEMORY | (kind == BE_TEXTURE_RT ? DDSCAPS_3DDEVICE : 0);
    be_surf *s = mk_surf2(b->dd, edge, edge, fmt, caps, DDSCAPS2_CUBEMAP | DDSCAPS2_CUBEMAP_ALLFACES, levels, NULL, &r);
    *hr = s ? DC_OK : map_hr(r);
    return s;
}

static be_surf *attached(be_surf *s, DWORD caps, DWORD caps2)
{
    DDSCAPS2 want = { caps, caps2, 0, { 0 } };
    IDirectDrawSurface7 *a = NULL;
    if (FAILED(IDirectDrawSurface7_GetAttachedSurface((IDirectDrawSurface7 *)s, &want, &a)) || !a)
        return NULL;
    IDirectDrawSurface7_Release(a);     /* the first surface keeps it */
    return a;
}

be_surf *be_cube_face(be_surf *root, int face)
{
    return face ? attached(root, DDSCAPS_TEXTURE, DDSCAPS2_CUBEMAP_POSITIVEX << face) : root;
}

be_surf *be_next_mip(be_surf *s) { return attached(s, DDSCAPS_TEXTURE | DDSCAPS_MIPMAP, DDSCAPS2_MIPMAPSUBLEVEL); }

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
const struct fmt_info *surf_fmt(IDirectDrawSurface7 *s, RECT *all)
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

HRESULT be_getdc(be_surf *s, HDC *dc)
{
    return map_hr(IDirectDrawSurface7_GetDC((IDirectDrawSurface7 *)s, dc));
}

void be_releasedc(be_surf *s, HDC dc) { IDirectDrawSurface7_ReleaseDC((IDirectDrawSurface7 *)s, dc); }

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
static float in_range(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

/* Direct3D 7 refuses what these versions take: any range for a directional
 * light, any attenuation and angles for a spot. */
HRESULT be_light(struct be *b, DWORD i, const void *light)
{
    D3DLIGHT7 l = *(const D3DLIGHT7 *)light;
    if (l.dltType == D3DLIGHT_DIRECTIONAL)
        l.dvRange = 0;
    if (l.dltType == D3DLIGHT_SPOT) {
        l.dvAttenuation0 = in_range(l.dvAttenuation0, 0, 1e30f);
        l.dvAttenuation1 = in_range(l.dvAttenuation1, 0, 1e30f);
        l.dvAttenuation2 = in_range(l.dvAttenuation2, 0, 1e30f);
        l.dvPhi = in_range(l.dvPhi, 0, 3.14159265f);
        l.dvTheta = in_range(l.dvTheta, 0, l.dvPhi);
    }
    return map_hr(IDirect3DDevice7_SetLight(b->dev, i, &l));
}
HRESULT be_light_enable(struct be *b, DWORD i, int on) { return map_hr(IDirect3DDevice7_LightEnable(b->dev, i, on)); }
void be_material(struct be *b, const void *m) { IDirect3DDevice7_SetMaterial(b->dev, (D3DMATERIAL7 *)m); }
/* Direct3D 9 takes viewports that leave the target, DirectX 7 none */
void be_viewport(struct be *b, const DWORD *vp)
{
    D3DVIEWPORT7 v;
    RECT all;
    memcpy(&v, vp, sizeof v);
    if (surf_fmt(b->rt, &all)) {
        DWORD w = (DWORD)all.right, h = (DWORD)all.bottom;
        if (v.dwX >= w || v.dwY >= h || !v.dwWidth || !v.dwHeight)
            return;
        if (v.dwWidth > w - v.dwX)
            v.dwWidth = w - v.dwX;
        if (v.dwHeight > h - v.dwY)
            v.dwHeight = h - v.dwY;
    }
    IDirect3DDevice7_SetViewport(b->dev, &v);
}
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

HRESULT be_draw(struct be *b, DWORD pt, DWORD fvf, const void *v, DWORD stride, int tight, DWORD nv,
                const WORD *idx, DWORD ni)
{
    D3DPRIMITIVETYPE type = (D3DPRIMITIVETYPE)pt;
    HRESULT hr;
    if (!tight || (fvf & (F_PSIZE | F_W))) {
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
