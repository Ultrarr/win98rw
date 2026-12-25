/* D3DIM.DLL for win98rw: the display driver's Direct3D (the "Direct3D
 * HAL" device).
 *
 * A driver draws in one of two ways:
 * - from DirectX 7 on, by DrawPrimitives2 (GUID_D3DCallbacks3), with
 *   surfaces it was told of by CreateSurfaceEx. pipe.c's command buffers
 *   go to it as they are;
 * - before, by execute buffers (RenderState, RenderPrimitive): legacy.c.
 *
 * This file reads the driver's tables, fills in the device's caps, and
 * does what both ways need: the rules for render targets, clears as fills
 * by DirectDraw, scenes, and the textures. A driver only draws with
 * textures in video memory: a managed one, or one in system memory, gets
 * a copy there (a "mirror"), brought up to date before a draw call.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "d3di.h"

#define MISC2_CREATESURFACEEX 2         /* DDK: DDHAL_MISC2CB32_CREATESURFACEEX */
#define FORMATS_MAX 32

static struct d3d_driver hw;
static D3DHAL_CALLBACKS cb;
static DDPIXELFORMAT formats[FORMATS_MAX];  /* of textures */
static DWORD nformats;

/* -------------------------------------------------------------- tables */

int hal_tables(LPDDRAWI_DIRECTDRAW_GBL *dd, D3DHAL_GLOBALDRIVERDATA *g, D3DHAL_CALLBACKS *c)
{
    const DDHALINFO *h = dd_driver3d ? dd_driver3d(dd) : NULL;
    HANDLE self = GetCurrentProcess();
    if (!h || !ReadProcessMemory(self, (void *)h->lpD3DGlobalDriverData, g, sizeof *g, NULL) ||
        !ReadProcessMemory(self, (void *)h->lpD3DHALCallbacks, c, sizeof *c, NULL))
        return 0;
    TRACE("HAL caps %x render %x Z %x formats %u callbacks %p %p %p\n", g->hwCaps.dwDevCaps,
          g->hwCaps.dwDeviceRenderBitDepth, g->hwCaps.dwDeviceZBufferBitDepth,
          g->dwNumTextureFormats, c->ContextCreate, c->RenderState, c->RenderPrimitive);
    return g->dwSize >= sizeof *g && g->hwCaps.dwSize == sizeof g->hwCaps && c->dwSize >= sizeof *c &&
           c->ContextCreate && c->ContextDestroy;
}

/* GetDriverInfo: how many bytes the driver filled in, 0 when it has none */
static DWORD ask(const DDHALINFO *h, LPDDRAWI_DIRECTDRAW_GBL dd, const GUID *what, void *data, DWORD size)
{
    memset(data, 0, size);
    if (!(h->dwFlags & DDHALINFO_GETDRIVERINFOSET) || !h->GetDriverInfo)
        return 0;
    *(DWORD *)data = size;
    DDHAL_GETDRIVERINFODATA q = {0};
    q.dwSize = sizeof q;
    q.guidInfo = *what;
    q.dwExpectedSize = size;
    q.lpvData = data;
    q.dwContext = dd->dwReserved3;
    if (h->GetDriverInfo(&q) == DDHAL_DRIVER_HANDLED && SUCCEEDED(q.ddRVal) && q.dwActualSize)
        return q.dwActualSize < size ? q.dwActualSize : size;
    memset(data, 0, size);
    return 0;
}

static void read_formats(const D3DHAL_GLOBALDRIVERDATA *g)
{
    nformats = 0;
    for (DWORD i = 0; i < g->dwNumTextureFormats && nformats < FORMATS_MAX; i++) {
        DDSURFACEDESC f;
        if (!ReadProcessMemory(GetCurrentProcess(), g->lpTextureFormats + i, &f, sizeof f, NULL))
            break;
        formats[nformats++] = f.ddpfPixelFormat;
    }
}

const struct d3d_driver *hal_driver(void)
{
    LPDDRAWI_DIRECTDRAW_GBL dd;
    D3DHAL_GLOBALDRIVERDATA g;
    if (!hal_tables(&dd, &g, &cb))
        return NULL;
    const DDHALINFO *h = dd_driver3d(&dd);
    if (!h)
        return NULL;
    D3DHAL_CALLBACKS3 cb3;
    DDHAL_DDMISCELLANEOUS2CALLBACKS misc2;
    int dp2 = ask(h, dd, &GUID_D3DCallbacks3, &cb3, sizeof cb3) && cb3.DrawPrimitives2 &&
              ask(h, dd, &GUID_Miscellaneous2Callbacks, &misc2, sizeof misc2) &&
              (misc2.dwFlags & MISC2_CREATESURFACEEX) && misc2.CreateSurfaceEx;
    if (!dp2 && !(cb.RenderState && cb.RenderPrimitive))
        return NULL;
    D3DHAL_D3DEXTENDEDCAPS ext;
    if (ask(h, dd, &GUID_D3DExtendedCaps, &ext, sizeof ext) < offsetof(D3DHAL_D3DEXTENDEDCAPS, dwMaxTextureRepeat))
        memset(&ext, 0, sizeof ext);
    read_formats(&g);

    struct d3d_driver n = {0};
    n.name = "Direct3D HAL";
    n.desc = "Direct3D hardware acceleration";
    n.guid = &IID_IDirect3DHALDevice;
    n.color_model = g.hwCaps.dcmColorModel;
    n.max_vertex_count = g.hwCaps.dwMaxVertexCount ? g.hwCaps.dwMaxVertexCount : 1024;
    n.display = 1;
    n.EvictManaged = hal_evict_managed;
    D3DDEVICEDESC7 *c = &n.caps;
    c->deviceGUID = *n.guid;
    c->dwDevCaps = g.hwCaps.dwDevCaps | D3DDEVCAPS_HWRASTERIZATION;
    if (!(h->ddCaps.dwCaps2 & DDCAPS2_NONLOCALVIDMEM))
        c->dwDevCaps &= ~(DWORD)D3DDEVCAPS_TEXTURENONLOCALVIDMEM;
    c->dpcLineCaps = g.hwCaps.dpcLineCaps;
    c->dpcTriCaps = g.hwCaps.dpcTriCaps;
    c->dwDeviceRenderBitDepth = g.hwCaps.dwDeviceRenderBitDepth;
    c->dwDeviceZBufferBitDepth = g.hwCaps.dwDeviceZBufferBitDepth;
    c->dwMinTextureWidth = ext.dwMinTextureWidth;
    c->dwMinTextureHeight = ext.dwMinTextureHeight;
    c->dwMaxTextureWidth = ext.dwMaxTextureWidth;
    c->dwMaxTextureHeight = ext.dwMaxTextureHeight;
    /* transformation and lighting are ours for every driver */
    c->dwMaxActiveLights = ~0u;
    c->wMaxUserClipPlanes = sw_rgb.caps.wMaxUserClipPlanes;
    c->wMaxVertexBlendMatrices = sw_rgb.caps.wMaxVertexBlendMatrices;
    c->dwVertexProcessingCaps = sw_rgb.caps.dwVertexProcessingCaps;
    if (!dp2) {
        c->dwDevCaps |= D3DDEVCAPS_DRAWPRIMTLVERTEX;
        c->dwDeviceRenderBitDepth &= DDBD_16 | DDBD_32;
        c->dwDeviceZBufferBitDepth &= DDBD_16;
        c->dpcTriCaps.dwRasterCaps |= D3DPRASTERCAPS_WFOG;
        /* the filters by their DirectX 6 names too */
        DWORD f = c->dpcTriCaps.dwTextureFilterCaps;
        if (f & D3DPTFILTERCAPS_NEAREST)
            f |= D3DPTFILTERCAPS_MINFPOINT | D3DPTFILTERCAPS_MAGFPOINT;
        if (f & D3DPTFILTERCAPS_LINEAR)
            f |= D3DPTFILTERCAPS_MINFLINEAR | D3DPTFILTERCAPS_MAGFLINEAR;
        if (f & (D3DPTFILTERCAPS_MIPNEAREST | D3DPTFILTERCAPS_LINEARMIPNEAREST))
            f |= D3DPTFILTERCAPS_MIPFPOINT;
        if (f & (D3DPTFILTERCAPS_MIPLINEAR | D3DPTFILTERCAPS_LINEARMIPLINEAR))
            f |= D3DPTFILTERCAPS_MIPFLINEAR;
        c->dpcTriCaps.dwTextureFilterCaps = f;
        c->dwMaxAnisotropy = 1;
        c->wMaxTextureBlendStages = c->wMaxSimultaneousTextures = 1;
        c->dwTextureOpCaps = D3DTEXOPCAPS_DISABLE | D3DTEXOPCAPS_SELECTARG1 | D3DTEXOPCAPS_MODULATE | D3DTEXOPCAPS_BLENDTEXTUREALPHA;
        hw = n;
        return &hw;
    }
    c->dwMaxTextureRepeat = ext.dwMaxTextureRepeat;
    c->dwMaxTextureAspectRatio = ext.dwMaxTextureAspectRatio;
    c->dwMaxAnisotropy = ext.dwMaxAnisotropy;
    c->dvGuardBandLeft = ext.dvGuardBandLeft;
    c->dvGuardBandTop = ext.dvGuardBandTop;
    c->dvGuardBandRight = ext.dvGuardBandRight;
    c->dvGuardBandBottom = ext.dvGuardBandBottom;
    c->dvExtentsAdjust = ext.dvExtentsAdjust;
    c->dwStencilCaps = ext.dwStencilCaps;
    c->dwFVFCaps = ext.dwFVFCaps;
    c->dwTextureOpCaps = ext.dwTextureOpCaps;
    c->wMaxTextureBlendStages = ext.wMaxTextureBlendStages;
    c->wMaxSimultaneousTextures = ext.wMaxSimultaneousTextures;
    n.native = 1;
    n.ContextCreate = cb.ContextCreate;
    n.ContextDestroy = cb.ContextDestroy;
    n.DrawPrimitives2 = cb3.DrawPrimitives2;
    n.ValidateTextureStageState = cb3.ValidateTextureStageState;
    n.CreateSurfaceEx = misc2.CreateSurfaceEx;
    hw = n;
    return &hw;
}

HRESULT hal_formats(LPD3DENUMPIXELFORMATSCALLBACK f, LPD3DENUMTEXTUREFORMATSCALLBACK old, void *ctx)
{
    for (DWORD i = 0; i < nformats; i++) {
        DDSURFACEDESC d = { .dwSize = sizeof d, .dwFlags = DDSD_CAPS | DDSD_PIXELFORMAT };
        d.ddsCaps.dwCaps = DDSCAPS_TEXTURE;
        d.ddpfPixelFormat = formats[i];
        if ((f ? f(&d.ddpfPixelFormat, ctx) : old(&d, ctx)) != D3DENUMRET_OK)
            break;
    }
    return DD_OK;
}

static int same_format(const DDPIXELFORMAT *a, const DDPIXELFORMAT *b)
{
    const DWORD kind = DDPF_RGB | DDPF_FOURCC | DDPF_ALPHAPIXELS | DDPF_PALETTEINDEXED4 | DDPF_PALETTEINDEXED8 |
                       DDPF_LUMINANCE | DDPF_ALPHA | DDPF_BUMPDUDV;
    if ((a->dwFlags ^ b->dwFlags) & kind)
        return 0;
    if (a->dwFlags & DDPF_FOURCC)
        return a->dwFourCC == b->dwFourCC;
    if (a->dwRGBBitCount != b->dwRGBBitCount)
        return 0;
    if (a->dwFlags & (DDPF_PALETTEINDEXED4 | DDPF_PALETTEINDEXED8))
        return 1;
    return a->dwRBitMask == b->dwRBitMask && a->dwGBitMask == b->dwGBitMask && a->dwBBitMask == b->dwBBitMask &&
           (!(a->dwFlags & DDPF_ALPHAPIXELS) || a->dwRGBAlphaBitMask == b->dwRGBAlphaBitMask);
}

static int texture_format_ok(LPDDRAWI_DDRAWSURFACE_LCL l)
{
    for (DWORD i = 0; i < nformats; i++)
        if (same_format(&l->lpGbl->ddpfSurface, formats + i))
            return 1;
    return 0;
}

/* ------------------------------------------------------------- targets */

/* may the driver draw to these surfaces? The errors are those of
 * Windows 98 SE (D3DPROBE, "target") */
HRESULT hal_target_ok(const struct d3d_driver *drv, LPDDRAWI_DDRAWSURFACE_LCL rt, LPDDRAWI_DDRAWSURFACE_LCL zb)
{
    if (!(rt->ddsCaps.dwCaps & DDSCAPS_VIDEOMEMORY))
        return D3DERR_SURFACENOTINVIDMEM;
    if (zb && !(zb->ddsCaps.dwCaps & DDSCAPS_VIDEOMEMORY))
        return D3DERR_ZBUFF_NEEDS_VIDEOMEMORY;
    DWORD bits = rt->lpGbl->ddpfSurface.dwRGBBitCount;
    DWORD depth = bits == 16 ? DDBD_16 : bits == 24 ? DDBD_24 : bits == 32 ? DDBD_32 : 0;
    if (!(drv->caps.dwDeviceRenderBitDepth & depth))
        return DDERR_INVALIDPIXELFORMAT;
    if (drv->native)
        return DD_OK;
    /* an execute-buffer driver only draws in the screen's format, in
     * local video memory, with 16 bits of depth */
    LPDDRAWI_DIRECTDRAW_GBL dd;
    if (!dd_driver3d(&dd) || dd->vmiData.ddpfDisplay.dwRGBBitCount != bits ||
        dd->vmiData.ddpfDisplay.dwGBitMask != rt->lpGbl->ddpfSurface.dwGBitMask)
        return DDERR_INVALIDPIXELFORMAT;
    if (!(rt->ddsCaps.dwCaps & DDSCAPS_LOCALVIDMEM) ||
        (zb && (!(zb->ddsCaps.dwCaps & DDSCAPS_LOCALVIDMEM) || zb->lpGbl->ddpfSurface.dwZBufferBitDepth != 16)))
        return DDERR_INVALIDCAPS;
    return DD_OK;
}

HRESULT hal_result(DWORD rc, HRESULT hr)
{
    return FAILED(hr) ? hr : rc == DDHAL_DRIVER_HANDLED ? DD_OK : DDERR_UNSUPPORTED;
}

HRESULT hal_scene(struct device *d, DWORD flag)
{
    /* a DirectX 7 driver learns of it from a render state in the stream */
    if (d->drv->native) {
        pipe_rs(d, RS_SCENECAPTURE, flag == D3DHAL_SCENE_CAPTURE_START);
        return flag == D3DHAL_SCENE_CAPTURE_START ? DD_OK : pipe_flush(d, NULL, 0, 0);
    }
    legacy_new_scene(d);
    if (!cb.SceneCapture)
        return DD_OK;
    D3DHAL_SCENECAPTUREDATA sc = { d->ctx, flag, DD_OK };
    DWORD rc = cb.SceneCapture(&sc);
    if (FAILED(sc.ddrval) || rc != DDHAL_DRIVER_HANDLED)
        TRACE("HAL SceneCapture %u rc %x hr %x\n", flag, rc, sc.ddrval);
    return hal_result(rc, sc.ddrval);
}

/* -------------------------------------------------------------- clears */

static HRESULT fill(IUnknown *target, RECT *r, DWORD type, DWORD value)
{
    IDirectDrawSurface7 *s;
    HRESULT hr = IUnknown_QueryInterface(target, &IID_IDirectDrawSurface7, (void **)&s);
    if (FAILED(hr))
        return hr;
    DDBLTFX fx = {0};
    fx.dwSize = sizeof fx;
    fx.dwFillColor = value;
    hr = IDirectDrawSurface7_Blt(s, r, NULL, NULL, type | DDBLT_WAIT, &fx);
    IDirectDrawSurface7_Release(s);
    return hr;
}

/* 8 bits of a colour in a field of a pixel */
static DWORD field(DWORD mask, DWORD v)
{
    if (!mask)
        return 0;
    int low = __builtin_ctz(mask), bits = __builtin_popcount(mask);
    return bits >= 8 ? v << (bits - 8) << low : v >> (8 - bits) << low;
}

HRESULT hal_clear(struct device *d, RECT *r, DWORD flags, DWORD color, float z, DWORD stencil)
{
    if (flags & D3DCLEAR_TARGET) {
        const DDPIXELFORMAT *f = &d->rt->lpGbl->ddpfSurface;
        DWORD c = field(f->dwRBitMask, color >> 16 & 255) | field(f->dwGBitMask, color >> 8 & 255) |
                  field(f->dwBBitMask, color & 255);
        if (f->dwFlags & DDPF_ALPHAPIXELS)
            c |= field(f->dwRGBAlphaBitMask, color >> 24);
        else if (f->dwRGBBitCount == 32)
            c |= color & 0xFF000000;
        HRESULT hr = fill(d->target, r, DDBLT_COLORFILL, c);
        if (FAILED(hr))
            return hr;
    }
    if (!(flags & (D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL)) || !d->zbuf)
        return DD_OK;
    const DDPIXELFORMAT *f = &d->zb->lpGbl->ddpfSurface;
    DWORD smask = f->dwFlags & DDPF_STENCILBUFFER ? f->dwStencilBitMask : 0;
    /* depth and stencil share the pixels: a fill clears both or none */
    if (smask && (flags & (D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL)) != (D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL))
        return DDERR_UNSUPPORTED;
    int zbits = (int)(f->dwZBufferBitDepth - (smask ? f->dwStencilBitDepth : 0));
    DWORD mask = f->dwZBitMask ? f->dwZBitMask : zbits >= 32 ? ~0u : (1u << zbits) - 1;
    int low = __builtin_ctz(mask);
    DWORD v = (DWORD)(ULONGLONG)((double)clampf(z, 0, 1) * (double)(mask >> low)) << low;
    if (smask)
        v |= stencil << __builtin_ctz(smask) & smask;
    return fill(d->zbuf, r, DDBLT_DEPTHFILL, v);
}

/* ------------------------------------------------------------- mirrors */

#define LEVELS 12

struct mirror {
    struct mirror *next;
    LPDDRAWI_DDRAWSURFACE_LCL src;      /* the program's texture; NULL: an orphan */
    LPDDRAWI_DDRAWSURFACE_LCL lcl;      /* the copy */
    IDirectDrawSurface7 *s;
    IDirectDraw7 *dd;                   /* no reference */
    struct d3d *d3d;
    int nlev, skip;
    DWORD stamp[LEVELS], own;           /* of the levels copied, and of the copy after that */
    DWORD used;
};
static struct mirror *mirrors;
static DWORD tick;

/* The copy holds no reference to the DirectDraw object that the program
 * could see: the one its surface took was given back (make), and is taken
 * again here. A DirectDraw object that has gone took the surface along:
 * only its shell is left to release. */
static void drop(struct mirror **p)
{
    struct mirror *m = *p;
    *p = m->next;
    m->lcl->lpDDPalette = NULL;
    if (m->lcl->lpSurfMore->lpDD_lcl)
        IDirectDraw7_AddRef(m->dd);
    IDirectDrawSurface7_Release(m->s);
    mem_free(m);
}

static void sweep(void)
{
    for (struct mirror **p = &mirrors; *p;)
        if (!(*p)->src && !(*p)->lcl->lpSurfMore->lpDD_lcl)
            drop(p);
        else
            p = &(*p)->next;
}

/* the DirectDraw object is about to free its surfaces */
void hal_ddraw_gone(struct d3d *d3d)
{
    for (struct mirror *m = mirrors; m; m = m->next)
        if (m->d3d == d3d)
            m->src = NULL;
}

static void source_gone(LPDDRAWI_DDRAWSURFACE_LCL l)
{
    for (struct mirror **p = &mirrors; *p; p = &(*p)->next)
        if ((*p)->src == l) {
            drop(p);
            return;
        }
}

/* make room: the copy of the lowest priority, among those the one unused
 * for the longest time. 0: all are in use now */
static int evict(void)
{
    struct mirror **best = NULL;
    DWORD bprio = 0;
    for (struct mirror **p = &mirrors; *p; p = &(*p)->next) {
        DWORD prio = 0, lod;
        if (!(*p)->src || (*p)->used == tick)
            continue;
        if (!dd_managed((*p)->src, &prio, &lod))
            prio = 0;
        if (!best || prio < bprio || (prio == bprio && tick - (*p)->used > tick - (*best)->used)) {
            best = p;
            bprio = prio;
        }
    }
    if (!best)
        return 0;
    TRACE("HAL drops the copy of texture %p\n", (*best)->src);
    drop(best);
    return 1;
}

void hal_evict_managed(void)
{
    DWORD prio, lod;
    tick++;
again:
    for (struct mirror **p = &mirrors; *p; p = &(*p)->next)
        if ((*p)->src && dd_managed((*p)->src, &prio, &lod)) {
            drop(p);
            goto again;
        }
}

static HRESULT make(struct d3d *d3d, LPDDRAWI_DDRAWSURFACE_LCL top, int nlev, DWORD memory, struct mirror **out)
{
    IDirectDraw7 *dd;
    if (d3d->dd_gone)
        return DDERR_SURFACELOST;
    HRESULT hr = IUnknown_QueryInterface(d3d->dd, &IID_IDirectDraw7, (void **)&dd);
    if (FAILED(hr))
        return hr;
    struct mirror *m = mem_alloc(sizeof *m);
    DDSURFACEDESC2 sd = { .dwSize = sizeof sd, .dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT };
    sd.dwWidth = top->lpGbl->wWidth;
    sd.dwHeight = top->lpGbl->wHeight;
    sd.ddpfPixelFormat = top->lpGbl->ddpfSurface;
    sd.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_VIDEOMEMORY | memory;
    if (nlev > 1) {
        sd.dwFlags |= DDSD_MIPMAPCOUNT;
        sd.dwMipMapCount = (DWORD)nlev;
        sd.ddsCaps.dwCaps |= DDSCAPS_COMPLEX | DDSCAPS_MIPMAP;
    }
    hr = m ? DD_OK : DDERR_OUTOFMEMORY;
    if (m)
        while (FAILED(hr = IDirectDraw7_CreateSurface(dd, &sd, &m->s, NULL)) && evict())
            ;
    if (FAILED(hr)) {
        TRACE("HAL copy of a %ux%u texture: %x\n", sd.dwWidth, sd.dwHeight, hr);
        IDirectDraw7_Release(dd);
        mem_free(m);
        return hr;
    }
    m->lcl = dd_lcl(m->s);
    m->dd = dd;
    m->d3d = d3d;
    IDirectDraw7_Release(dd);           /* QueryInterface's */
    IDirectDraw7_Release(dd);           /* the surface's: see drop */
    m->next = mirrors;
    mirrors = m;
    *out = m;
    return DD_OK;
}

static HRESULT copy_levels(struct mirror *m, LPDDRAWI_DDRAWSURFACE_LCL *chain)
{
    IDirectDrawSurface7 *d = m->s;
    IDirectDrawSurface7_AddRef(d);
    HRESULT hr = DD_OK;
    for (int i = 0; i < m->nlev; i++) {
        LPDDRAWI_DDRAWSURFACE_GBL g = chain[i]->lpGbl;
        DDSURFACEDESC2 sd = { .dwSize = sizeof sd };
        if (!g->fpVidMem) {
            hr = DDERR_SURFACELOST;
            break;
        }
        hr = IDirectDrawSurface7_Lock(d, NULL, &sd, DDLOCK_WAIT | DDLOCK_WRITEONLY, NULL);
        if (FAILED(hr))
            break;
        tex_copy(g->wWidth, g->wHeight, g->ddpfSurface.dwRGBBitCount, sd.lpSurface, sd.lPitch, (void *)g->fpVidMem,
                 g->lPitch);
        IDirectDrawSurface7_Unlock(d, NULL);
        if (i + 1 < m->nlev) {
            DDSCAPS2 mip = { DDSCAPS_MIPMAP | DDSCAPS_TEXTURE, 0, 0, { 0 } };
            IDirectDrawSurface7 *n;
            hr = IDirectDrawSurface7_GetAttachedSurface(d, &mip, &n);
            if (FAILED(hr))
                break;
            IDirectDrawSurface7_Release(d);
            d = n;
        }
    }
    IDirectDrawSurface7_Release(d);
    return hr;
}

/* the colour key of a texture as the driver sees it */
static int keyed(LPDDRAWI_DDRAWSURFACE_LCL l) { return (l->dwFlags & DDRAWISURF_HASCKEYSRCBLT) != 0; }

static int same_key(LPDDRAWI_DDRAWSURFACE_LCL a, LPDDRAWI_DDRAWSURFACE_LCL b)
{
    return keyed(a) == keyed(b) && (!keyed(a) || !memcmp(&a->ddckCKSrcBlt, &b->ddckCKSrcBlt, sizeof a->ddckCKSrcBlt));
}

void hal_next_draw(void)
{
    tick++;
    sweep();
}

/* The surface the driver can take for texture l: l itself when it is in
 * the video memory asked for, else its copy, made or brought up to date. */
HRESULT hal_texture(struct device *d, LPDDRAWI_DDRAWSURFACE_LCL l, DWORD memory, LPDDRAWI_DDRAWSURFACE_LCL *out)
{
    if (dd_lost(l))
        return DDERR_SURFACELOST;
    /* an execute-buffer driver says itself in TextureCreate */
    if (d->drv->native && !texture_format_ok(l))
        return DDERR_UNSUPPORTED;
    if ((l->ddsCaps.dwCaps & (DDSCAPS_VIDEOMEMORY | memory)) == (DDSCAPS_VIDEOMEMORY | memory)) {
        *out = l;
        return DD_OK;
    }
    LPDDRAWI_DDRAWSURFACE_LCL chain[LEVELS];
    DWORD prio, lod;
    int n = 0, skip = 0;
    for (LPDDRAWI_DDRAWSURFACE_LCL t = l; t && n < LEVELS; t = tex_next_level(t))
        chain[n++] = t;
    if (n > 1 && dd_managed(l, &prio, &lod) && lod)
        skip = lod < (DWORD)n ? (int)lod : n - 1;
    n -= skip;

    struct mirror **p = &mirrors, *m;
    while (*p && (*p)->src != l)
        p = &(*p)->next;
    m = *p;
    if (m && (m->nlev != n || m->skip != skip || dd_lost(m->lcl))) {
        drop(p);
        m = NULL;
    }
    int fresh = !m;
    if (!m) {
        HRESULT hr = make(d->d3d, chain[skip], n, memory, &m);
        if (FAILED(hr))
            return hr;
        m->src = l;
        m->nlev = n;
        m->skip = skip;
    }
    m->used = tick;
    int dirty = fresh || m->own != dd_stamp(m->lcl);
    for (int i = 0; i < n; i++) {
        DWORD s = dd_stamp(chain[skip + i]);
        if (m->stamp[i] != s)
            dirty = 1;
        m->stamp[i] = s;
    }
    if (!same_key(l, m->lcl)) {
        IDirectDrawSurface7_SetColorKey(m->s, DDCKEY_SRCBLT, keyed(l) ? &l->ddckCKSrcBlt : NULL);
        dirty |= m->own != dd_stamp(m->lcl);
    }
    m->lcl->lpDDPalette = l->lpDDPalette;
    if (dirty) {
        HRESULT hr = copy_levels(m, chain + skip);
        m->own = dd_stamp(m->lcl);
        if (FAILED(hr)) {
            m->own--;                   /* again the next time */
            return hr;
        }
    }
    *out = m->lcl;
    return DD_OK;
}

/* --------------------------------- surfaces of a DrawPrimitives2 driver */

/* what the driver was told of a surface, by its handle. Flipping and
 * Restore move a surface's memory: it is told again then. */
static struct told {
    LPDDRAWI_DDRAWSURFACE_LCL lcl;
    FLATPTR mem;
    LONG pitch;
    int keyed;
    DDCOLORKEY key;
} *told;
static DWORD ntold;

/* The surface's handle, 0 when the driver refused it; *news is set when
 * the driver had to be told. */
static DWORD announce(LPDDRAWI_DDRAWSURFACE_LCL l, int *news)
{
    DWORD h = tex_handle(l);
    if (!h)
        return 0;
    if (h > ntold) {
        DWORD n = ntold ? ntold : 64;
        while (n < h)
            n *= 2;
        struct told *t = mem_grow(told, ntold * sizeof *t, n * sizeof *t);
        if (!t)
            return 0;
        told = t;
        ntold = n;
    }
    struct told *t = told + h - 1;
    struct told now = { l, l->lpGbl->fpVidMem, l->lpGbl->lPitch, keyed(l), { 0, 0 } };
    if (now.keyed)
        now.key = l->ddckCKSrcBlt;
    if (!memcmp(t, &now, sizeof now))
        return h;
    DDHAL_CREATESURFACEEXDATA cs = { 0, l->lpSurfMore->lpDD_lcl, l, DD_OK };
    DWORD rc = hw.CreateSurfaceEx(&cs);
    HRESULT hr = hal_result(rc, cs.ddRVal);
    if (d3d_trace && (h < 16 || FAILED(hr)))
        TRACE("HAL CreateSurfaceEx %u: caps %x at %x pitch %d: rc %x hr %x\n", h, l->ddsCaps.dwCaps,
              l->lpGbl->fpVidMem, l->lpGbl->lPitch, rc, cs.ddRVal);
    if (FAILED(hr))
        return 0;
    *t = now;
    *news = 1;
    return h;
}

/* the surface goes away: no context may keep its handle, which the next
 * surface can get */
void hal_surface_gone(LPDDRAWI_DDRAWSURFACE_LCL l, DWORD h)
{
    source_gone(l);
    if (h && h <= ntold && told[h - 1].lcl == l) {
        memset(told + h - 1, 0, sizeof *told);
        dev_forget_handle(h);
    }
}

HRESULT hal_context(struct device *d)
{
    int news = 0;
    if (!announce(d->rt, &news) || (d->zb && !announce(d->zb, &news)))
        return DDERR_UNSUPPORTED;
    return DD_OK;
}

/* The target where it is now: a flip moves it to other memory. Before a
 * draw call and before a clear, or the clear goes to the buffer that is
 * on the screen. */
HRESULT hal_target_now(struct device *d)
{
    int news = 0;
    DWORD t = announce(d->rt, &news), z = d->zb ? announce(d->zb, &news) : 0;
    if (!t || (d->zb && !z))
        return DDERR_UNSUPPORTED;
    if (news) {
        D3DHAL_DP2SETRENDERTARGET s = { t, z };
        pipe_cmd(d, D3DDP2OP_SETRENDERTARGET, 1, &s, sizeof s);
    }
    return DD_OK;
}

/* Before a draw call: the target, and the textures of the stages in use. */
HRESULT hal_before_draw(struct device *d)
{
    int news;
    HRESULT hr = hal_target_now(d);
    if (FAILED(hr))
        return hr;
    hal_next_draw();
    int on = 1;
    for (DWORD i = 0; i < STAGES && i < d->drv->caps.wMaxTextureBlendStages; i++) {
        if (d->tss[i][D3DTSS_COLOROP] == D3DTOP_DISABLE)
            on = 0;
        LPDDRAWI_DDRAWSURFACE_LCL l = on ? tex_lcl(d->texmap[i]) : NULL;
        DWORD h = 0;
        if (l) {
            hr = hal_texture(d, l, 0, &l);
            if (FAILED(hr))
                return hr;
            news = 0;
            h = announce(l, &news);
            if (!h)
                return DDERR_UNSUPPORTED;
            if (news)
                d->dtss[i][D3DTSS_TEXTUREMAP] = ~0u;
        }
        pipe_texmap(d, i, h);
    }
    return DD_OK;
}

HRESULT hal_validate(struct device *d, DWORD *passes)
{
    DWORD none;
    if (!passes)
        passes = &none;
    *passes = 0;
    HRESULT hr = hal_before_draw(d);
    if (SUCCEEDED(hr))
        hr = pipe_flush(d, NULL, 0, 0);
    if (FAILED(hr))
        return hr;
    if (!d->drv->ValidateTextureStageState) {
        *passes = 1;
        return DD_OK;
    }
    D3DHAL_VALIDATETEXTURESTAGESTATEDATA v = { d->ctx, 0, 0, 0, DD_OK };
    DWORD rc = d->drv->ValidateTextureStageState(&v);
    hr = hal_result(rc, v.ddrval);
    if (SUCCEEDED(hr))
        *passes = v.dwNumPasses;
    return hr;
}
