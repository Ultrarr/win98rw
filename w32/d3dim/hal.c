/* D3DIM.DLL for win98rw: the display driver's Direct3D (the "Direct3D
 * HAL" device).
 *
 * A driver draws in one of three ways:
 * - from DirectX 7 on, by DrawPrimitives2 (GUID_D3DCallbacks3), with
 *   surfaces it was told of by CreateSurfaceEx. pipe.c's command buffers
 *   go to it as they are;
 * - with DirectX 5, by DrawPrimitives (GUID_D3DCallbacks2);
 * - before, by execute buffers (RenderState, RenderPrimitive). Both are
 *   in legacy.c.
 *
 * This file reads the driver's tables, fills in the device's caps, and
 * does what both ways need: the rules for render targets, clears as fills
 * by DirectDraw, scenes, and the textures. A driver only draws with
 * textures in video memory: a managed one, or one in system memory, gets
 * a copy there (a "mirror"), brought up to date before a draw call.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma GCC optimize("O2")      /* as pipe.c: the checks before every draw call */
#include "d3di.h"

#define MISC2_CREATESURFACEEX 2         /* DDK: DDHAL_MISC2CB32_CREATESURFACEEX */
#define FORMATS_MAX 32

static struct d3d_driver hw;
static D3DHAL_CALLBACKS cb;
static DDPIXELFORMAT formats[FORMATS_MAX];  /* of textures */
static DWORD nformats;
#define DEPTHS_MAX 16
static DDPIXELFORMAT depths[DEPTHS_MAX];    /* of depth buffers, if the driver lists them */
static DWORD ndepths;
static LPDDHALSURFCB_SETCOLORKEY key_told;
static LPD3DHAL_DRAWPRIMITIVESCB dp1;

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

LPD3DHAL_DRAWPRIMITIVESCB hal_draw_primitives(void) { return dp1; }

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

/* What a driver calls for a command that it does not know (DDK,
 * D3dParseUnknownCommand): those that it may leave out are skipped. The
 * Rage 128's driver knows no WINFO. */
static HRESULT CALLBACK parse_unknown(void *command, void **next)
{
    const D3DHAL_DP2COMMAND *c = command;
    DWORD each;
    switch (c->bCommand) {
    case D3DDP2OP_VIEWPORTINFO: each = sizeof(D3DHAL_DP2VIEWPORTINFO); break;
    case D3DDP2OP_WINFO:        each = sizeof(D3DHAL_DP2WINFO); break;
    case D3DDP2OP_ZRANGE:       each = sizeof(D3DHAL_DP2ZRANGE); break;
    case D3DDP2OP_SETPRIORITY:  each = sizeof(D3DHAL_DP2SETPRIORITY); break;
    case D3DDP2OP_SETTEXLOD:    each = sizeof(D3DHAL_DP2SETTEXLOD); break;
    default:                    return D3DERR_COMMAND_UNPARSED;
    }
    *next = (BYTE *)(c + 1) + c->wStateCount * each;
    return DD_OK;
}

static void tell_parser(const DDHALINFO *h, LPDDRAWI_DIRECTDRAW_GBL dd)
{
    if (!(h->dwFlags & DDHALINFO_GETDRIVERINFOSET) || !h->GetDriverInfo)
        return;
    DDHAL_GETDRIVERINFODATA q = {0};
    q.dwSize = sizeof q;
    q.guidInfo = GUID_D3DParseUnknownCommandCallback;
    q.lpvData = parse_unknown;          /* the function itself */
    q.dwContext = dd->dwReserved3;
    h->GetDriverInfo(&q);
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
    D3DHAL_CALLBACKS2 cb2;
    dp1 = !dp2 && ask(h, dd, &GUID_D3DCallbacks2, &cb2, sizeof cb2) ? cb2.DrawPrimitives : NULL;
    if (!dp2 && !dp1 && !(cb.RenderState && cb.RenderPrimitive))
        return NULL;
    D3DHAL_D3DEXTENDEDCAPS ext;
    if (ask(h, dd, &GUID_D3DExtendedCaps, &ext, sizeof ext) < offsetof(D3DHAL_D3DEXTENDEDCAPS, dwMaxTextureRepeat))
        memset(&ext, 0, sizeof ext);
    read_formats(&g);
    struct { DWORD n; DDPIXELFORMAT f[DEPTHS_MAX]; } z;
    ndepths = ask(h, dd, &GUID_ZPixelFormats, &z, sizeof z) && z.n <= DEPTHS_MAX ? z.n : 0;
    memcpy(depths, z.f, ndepths * sizeof *depths);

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
        if (c->dpcTriCaps.dwTextureBlendCaps & D3DPTBLENDCAPS_ADD)
            c->dwTextureOpCaps |= D3DTEXOPCAPS_ADD;
        n.batches = !dp1;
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
    tell_parser(h, dd);
    const DDHAL_DDSURFACECALLBACKS *sc = h->lpDDSurfaceCallbacks;
    key_told = sc && (sc->dwFlags & 0x40) ? sc->SetColorKey : NULL;     /* DDHAL_SURFCB32_SETCOLORKEY */
    c->dwDevCaps |= D3DDEVCAPS_DRAWPRIMITIVES2;
    n.native = n.batches = 1;
    n.far_is_far = ndepths != 0;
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

int hal_depth_formats(LPD3DENUMPIXELFORMATSCALLBACK f, void *ctx)
{
    for (DWORD i = 0; i < ndepths; i++) {
        DDPIXELFORMAT d = depths[i];
        if (f(&d, ctx) != D3DENUMRET_OK)
            break;
    }
    return ndepths != 0;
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
    /* a driver from before DrawPrimitives2 only draws in local video
     * memory, with 16 bits of depth */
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
    struct mirror *next, *same;         /* same: the next one in its slot of the table */
    LPDDRAWI_DDRAWSURFACE_LCL src;      /* the program's texture; NULL: an orphan */
    LPDDRAWI_DDRAWSURFACE_LCL lcl;      /* the copy */
    IDirectDrawSurface7 *s;
    IDirectDraw7 *dd;                   /* no reference */
    struct d3d *d3d;
    int nlev, skip;
    DWORD stamp[LEVELS], own;           /* of the levels copied, and of the copy after that */
    DWORD seen;                         /* dd_changes->textures when it was last up to date */
    DWORD used;
};
static struct mirror *mirrors;
static DWORD tick;                      /* counts the draw calls */
static int orphans;                     /* hal_ddraw_gone left some for sweep */
DWORD hal_round;                        /* counts what makes a struct found out of date, but for dd_changes */

/* what a draw call gets for a program's texture, by its handle, while
 * found_changes and round stand still: a scene draws the same ones again
 * and again */
static struct found { DWORD changes, round, h; struct mirror *copy; } *found;
static DWORD nfound;

/* New pixels matter only to a copy. The driver draws from the program's
 * own texture in video memory whatever is in it: games put new light maps
 * there between two draw calls, a hundred times a frame (Unreal). */
static inline DWORD found_changes(const struct mirror *copy)
{
    return copy ? dd_changes->textures : dd_changes->moved;
}

static inline int still(const struct found *f)
{
    return f->h && f->changes == found_changes(f->copy) && f->round == hal_round;
}

static void forget(DWORD h)
{
    if (h && h <= nfound)
        found[h - 1].h = 0;
}

/* What is done to the copies is no change of the program's textures */
static void own_work(int on)
{
    if (on) {
        dd_lock();
        dd_changes->ours++;
    } else {
        dd_changes->ours--;
        dd_unlock();
    }
}

/* The copies by their texture: every draw call looks for those of its
 * textures, and a scene can have hundreds. */
#define SLOTS 256
static struct mirror *table[SLOTS];

static struct mirror **slot(LPDDRAWI_DDRAWSURFACE_LCL l) { return &table[(DWORD)l * 0x9E3779B1u >> 24]; }

static struct mirror *find(LPDDRAWI_DDRAWSURFACE_LCL l)
{
    struct mirror *m = *slot(l);
    while (m && m->src != l)
        m = m->same;
    return m;
}

static void set_source(struct mirror *m, LPDDRAWI_DDRAWSURFACE_LCL l)
{
    if (m->src) {
        forget(m->src->lpSurfMore->dwSurfaceHandle);
        struct mirror **p = slot(m->src);
        while (*p != m)
            p = &(*p)->same;
        *p = m->same;
    }
    m->src = l;
    if (l) {
        m->same = *slot(l);
        *slot(l) = m;
    }
}

/* The copy holds no reference to the DirectDraw object that the program
 * could see: the one its surface took was given back (make), and is taken
 * again here. A DirectDraw object that has gone took the surface along:
 * only its shell is left to release. */
static void drop(struct mirror *m)
{
    own_work(1);
    struct mirror **p = &mirrors;
    while (*p != m)
        p = &(*p)->next;
    *p = m->next;
    set_source(m, NULL);
    m->lcl->lpDDPalette = NULL;
    if (m->lcl->lpSurfMore->lpDD_lcl)
        IDirectDraw7_AddRef(m->dd);
    IDirectDrawSurface7_Release(m->s);
    own_work(0);
    mem_free(m);
}

static void sweep(void)
{
    if (!orphans)
        return;
    orphans = 0;
    for (struct mirror *m = mirrors, *next; m; m = next) {
        next = m->next;
        if (!m->src && !m->lcl->lpSurfMore->lpDD_lcl)
            drop(m);
        else
            orphans |= !m->src;
    }
}

/* the DirectDraw object is about to free its surfaces */
void hal_ddraw_gone(struct d3d *d3d)
{
    for (struct mirror *m = mirrors; m; m = m->next)
        if (m->d3d == d3d) {
            set_source(m, NULL);
            orphans = 1;
        }
}

static void source_gone(LPDDRAWI_DDRAWSURFACE_LCL l)
{
    struct mirror *m = find(l);
    if (m)
        drop(m);
}

/* make room: the copy of the lowest priority, among those the one unused
 * for the longest time. 0: all are in use now */
static int evict(void)
{
    struct mirror *best = NULL;
    DWORD bprio = 0;
    for (struct mirror *m = mirrors; m; m = m->next) {
        DWORD prio = 0, lod;
        if (!m->src || m->used == tick)
            continue;
        if (!dd_managed(m->src, &prio, &lod))
            prio = 0;
        if (!best || prio < bprio || (prio == bprio && tick - m->used > tick - best->used)) {
            best = m;
            bprio = prio;
        }
    }
    if (!best)
        return 0;
    TRACE("HAL drops the copy of texture %p\n", best->src);
    drop(best);
    return 1;
}

void hal_evict_managed(void)
{
    DWORD prio, lod;
    tick++;
    for (struct mirror *m = mirrors, *next; m; m = next) {
        next = m->next;
        if (m->src && dd_managed(m->src, &prio, &lod))
            drop(m);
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

/* a handle means another surface from now on */
void hal_handles_moved(void) { hal_round++; }

DWORD hal_textures_now(void) { return dd_changes->textures + hal_round; }      /* neither ever goes down */

void hal_next_draw(void)
{
    tick++;
    sweep();
}

static DWORD announce(LPDDRAWI_DDRAWSURFACE_LCL l, int *news);
static void mark(DWORD h);
static int announce_palette(struct device *d, LPDDRAWI_DDRAWSURFACE_LCL l, DWORD h);

/* Queues the driver's own copy of the rectangle r of a texture, with all its
 * levels, to p in another */
static int queue_texblt(struct device *d, LPDDRAWI_DDRAWSURFACE_LCL to, POINT p, LPDDRAWI_DDRAWSURFACE_LCL from,
                        const RECT *r)
{
    int news;
    DWORD src = announce(from, &news), dst = announce(to, &news);
    if (!src || !dst || !announce_palette(d, to, dst) || !announce_palette(d, from, src))
        return 0;
    D3DHAL_DP2TEXBLT b = { dst, src, p, { r->left, r->top, r->right, r->bottom }, 0 };
    pipe_cmd(d, D3DDP2OP_TEXBLT, 1, &b, sizeof b);
    mark(src);
    mark(dst);
    pipe_wait(d);
    return 1;
}

/* The driver itself copies a texture with all its levels, as on
 * Windows 98 SE: it knows then that the copy has changed. (The Banshee's
 * went on drawing the texture that was in this memory before.) */
static int texblt(struct device *d, LPDDRAWI_DDRAWSURFACE_LCL to, LPDDRAWI_DDRAWSURFACE_LCL from)
{
    RECT all = { 0, 0, from->lpGbl->wWidth, from->lpGbl->wHeight };
    return queue_texblt(d, to, (POINT){ 0, 0 }, from, &all);
}

/* Load: the copy waits with the draws before and after it. 0: these two
 * textures need DirectDraw's Blt. */
int hal_load(struct device *d, LPDDRAWI_DDRAWSURFACE_LCL to, POINT p, LPDDRAWI_DDRAWSURFACE_LCL from, const RECT *r)
{
    LPDDRAWI_DDRAWSURFACE_LCL a = to, b = from;
    DWORD prio, lod;
    if (!d->drv->native || !(to->ddsCaps.dwCaps & DDSCAPS_TEXTURE) || !(from->ddsCaps.dwCaps & DDSCAPS_TEXTURE) ||
        !(to->ddsCaps.dwCaps & DDSCAPS_VIDEOMEMORY) || !(from->ddsCaps.dwCaps & DDSCAPS_SYSTEMMEMORY) ||
        dd_managed(to, &prio, &lod) || dd_managed(from, &prio, &lod) || to->lpAttachListFrom || from->lpAttachListFrom ||
        memcmp(&to->lpGbl->ddpfSurface, &from->lpGbl->ddpfSurface, sizeof(DDPIXELFORMAT)))
        return 0;
    const DWORD w = from->lpGbl->wWidth, h = from->lpGbl->wHeight;
    if (to->lpGbl->wWidth != w || to->lpGbl->wHeight != h || r->left < 0 || r->top < 0 || r->left >= r->right ||
        r->top >= r->bottom || r->right > (LONG)w || r->bottom > (LONG)h || p.x < 0 || p.y < 0 ||
        p.x + r->right - r->left > (LONG)w || p.y + r->bottom - r->top > (LONG)h)
        return 0;
    for (; a && b; a = tex_next_level(a), b = tex_next_level(b))
        if (dd_lost(a) || dd_lost(b))
            return 0;
    return !a && !b && queue_texblt(d, to, p, from, r);
}

/* A program's texture that has no copy yet, or changed */
static HRESULT update_copy(struct device *d, LPDDRAWI_DDRAWSURFACE_LCL l, DWORD memory, struct mirror *m,
                           LPDDRAWI_DDRAWSURFACE_LCL *out)
{
    LPDDRAWI_DDRAWSURFACE_LCL chain[LEVELS];
    DWORD prio, lod;
    int n = 0, skip = 0;
    LPDDRAWI_DIRECTDRAW_GBL dd;
    for (LPDDRAWI_DDRAWSURFACE_LCL t = l; t && n < LEVELS; t = tex_next_level(t))
        chain[n++] = t;
    if (n > 1 && dd_managed(l, &prio, &lod) && lod)
        skip = lod < (DWORD)n ? (int)lod : n - 1;
    n -= skip;
    /* a chip without mipmaps gets the largest one (SE draws nothing then) */
    const DDHALINFO *h = dd_driver3d(&dd);
    if (h && !(h->ddCaps.ddsCaps.dwCaps & DDSCAPS_MIPMAP))
        n = 1;

    if (m && (m->nlev != n || m->skip != skip || dd_lost(m->lcl))) {
        drop(m);
        m = NULL;
    }
    int fresh = !m;
    if (!m) {
        HRESULT hr = make(d->d3d, chain[skip], n, memory, &m);
        if (FAILED(hr))
            return hr;
        set_source(m, l);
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
        HRESULT hr = DD_OK;
        if (!(d->drv->native && !skip && (l->ddsCaps.dwCaps & DDSCAPS_SYSTEMMEMORY) && texblt(d, m->lcl, l)))
            hr = copy_levels(m, chain + skip);
        m->own = dd_stamp(m->lcl);
        if (FAILED(hr)) {
            m->own--;                   /* again the next time */
            m->seen = dd_changes->textures - 1;
            return hr;
        }
    }
    m->seen = dd_changes->textures;
    *out = m->lcl;
    return DD_OK;
}

/* The surface the driver can take for texture l: l itself when it is in
 * the video memory asked for, else its copy, made or brought up to date. */
HRESULT hal_texture(struct device *d, LPDDRAWI_DDRAWSURFACE_LCL l, DWORD memory, LPDDRAWI_DDRAWSURFACE_LCL *out)
{
    if (dd_lost(l))
        return DDERR_SURFACELOST;
    if ((l->ddsCaps.dwCaps & (DDSCAPS_VIDEOMEMORY | memory)) == (DDSCAPS_VIDEOMEMORY | memory)) {
        *out = l;
        return DD_OK;
    }
    struct mirror *m = find(l);
    if (m && m->seen == dd_changes->textures && !dd_lost(m->lcl)) {      /* most draw calls of a scene */
        m->used = tick;
        *out = m->lcl;
        return DD_OK;
    }
    own_work(1);
    HRESULT hr = update_copy(d, l, memory, m, out);
    own_work(0);
    return hr;
}

/* --------------------------------- surfaces of a DrawPrimitives2 driver */

/* what the driver was told of a surface, by its handle. Restore moves a
 * surface's memory: it is told again then. A flip moves the handle too. */
static struct told {
    LPDDRAWI_DDRAWSURFACE_LCL lcl;
    FLATPTR mem;
    LONG pitch;
    int keyed;
    DDCOLORKEY key;                     /* zeros without one */
    DWORD used;                         /* the last batch that uses it: not told */
} *told;
static DWORD ntold;
static DWORD batch = 1;                 /* counts the batches of commands (pipe.c) */
/* and of its palette, in the same place: NULL if it has none */
static struct told_palette { DWORD flags, n; PALETTEENTRY e[256]; } **told_pal;

/* Savage4's driver takes a texture's key only from SetColorKey, and only
 * for a surface that it knows by CreateSurfaceEx. */
static void tell_key(LPDDRAWI_DDRAWSURFACE_LCL l)
{
    struct {                            /* the DDK's DDHAL_SETCOLORKEYDATA, not in our headers */
        LPDDRAWI_DIRECTDRAW_GBL lpDD;
        LPDDRAWI_DDRAWSURFACE_LCL lpDDSurface;
        DWORD dwFlags;
        DDCOLORKEY ckNew;
        HRESULT ddRVal;
        LPDDHALSURFCB_SETCOLORKEY SetColorKey;
    } d = { l->lpSurfMore->lpDD_lcl->lpGbl, l, DDCKEY_SRCBLT, l->ddckCKSrcBlt, DD_OK, key_told };
    if (key_told)
        key_told((LPDDHAL_SETCOLORKEYDATA)&d);
}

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
        struct told_palette **q = mem_grow(told_pal, ntold * sizeof *q, n * sizeof *q);
        if (!q)
            return 0;
        told_pal = q;
        ntold = n;
    }
    struct told *t = told + h - 1;
    struct told now = { l, l->lpGbl->fpVidMem, l->lpGbl->lPitch, keyed(l), { 0, 0 }, 0 };
    if (now.keyed)
        now.key = l->ddckCKSrcBlt;
    if (t->lcl == now.lcl && t->mem == now.mem && t->pitch == now.pitch && t->keyed == now.keyed &&
        t->key.dwColorSpaceLowValue == now.key.dwColorSpaceLowValue &&
        t->key.dwColorSpaceHighValue == now.key.dwColorSpaceHighValue)
        return h;
    pipe_surface_use(l);                /* the draws that wait mean the surface as it was */
    /* the driver finds the levels of a mipmap through the first one, and
     * each has a handle of its own */
    for (LPDDRAWI_DDRAWSURFACE_LCL m = tex_next_level(l); m; m = tex_next_level(m))
        if (!tex_handle(m))
            return 0;
    DDHAL_CREATESURFACEEXDATA cs = { 0, l->lpSurfMore->lpDD_lcl, l, DD_OK };
    DWORD rc = hw.CreateSurfaceEx(&cs);
    HRESULT hr = hal_result(rc, cs.ddRVal);
    if (d3d_trace && (h < 16 || FAILED(hr)))
        TRACE("HAL CreateSurfaceEx %u: caps %x at %x pitch %d: rc %x hr %x\n", h, l->ddsCaps.dwCaps,
              l->lpGbl->fpVidMem, l->lpGbl->lPitch, rc, cs.ddRVal);
    if (FAILED(hr))
        return 0;
    if (now.keyed)
        tell_key(l);
    *t = now;
    *news = 1;
    return h;
}

static void mark(DWORD h)
{
    if (h && h <= ntold)
        told[h - 1].used = batch;
}

void hal_mark(struct device *d)
{
    d->marked = batch;
    mark(d->rt->lpSurfMore->dwSurfaceHandle);
    if (d->zb)
        mark(d->zb->lpSurfMore->dwSurfaceHandle);
    mark(d->drs[D3DRENDERSTATE_TEXTUREHANDLE]);
    for (DWORD i = 0; i < STAGES && i < d->drv->caps.wMaxTextureBlendStages; i++)
        mark(d->dtss[i][D3DTSS_TEXTUREMAP]);
    pipe_wait(d);
}

int hal_in_batch(struct device *d, LPDDRAWI_DDRAWSURFACE_LCL l)
{
    /* a level of a mipmap: the top one has the handle */
    for (int i = 0; i < LEVELS && (l->ddsCaps.dwCaps & DDSCAPS_MIPMAP) && l->lpAttachListFrom &&
                    l->lpAttachListFrom->lpAttached; i++)
        l = l->lpAttachListFrom->lpAttached;
    if (d->legacy)
        return legacy_uses(d, l);
    DWORD h = l->lpSurfMore->dwSurfaceHandle;
    if (h && h <= ntold && told[h - 1].lcl == l)
        return told[h - 1].used == batch;
    return 0;
}

void hal_batch_sent(void) { batch++; }

/* The palette of a texture, with the colours, when either is new. The
 * driver keeps it by a number of ours: the surface's own. */
static int announce_palette(struct device *d, LPDDRAWI_DDRAWSURFACE_LCL l, DWORD h)
{
    LPDDRAWI_DDRAWPALETTE_GBL g = l->lpDDPalette ? l->lpDDPalette->lpLcl->lpGbl : NULL;
    if (!g || !(l->lpGbl->ddpfSurface.dwFlags & (DDPF_PALETTEINDEXED8 | DDPF_PALETTEINDEXED4)))
        return 1;
    struct told_palette *t = told_pal[h - 1], now;
    now.flags = (g->dwFlags & (DDRAWIPAL_256 | DDRAWIPAL_16 | DDRAWIPAL_ALLOW256 | DDRAWIPAL_ALPHA)) |
                DDRAWIPAL_INHEL | DDRAWIPAL_DIRTY;      /* as Windows 98 SE has them */
    now.n = g->dwFlags & DDRAWIPAL_16 ? 16 : 256;
    memcpy(now.e, g->lpColorTable, now.n * sizeof *now.e);
    DWORD size = offsetof(struct told_palette, e) + now.n * sizeof *now.e;
    if (t && !memcmp(t, &now, size))
        return 1;
    if (!t && !(t = told_pal[h - 1] = mem_alloc(sizeof *t)))
        return 0;
    memcpy(t, &now, size);
    D3DHAL_DP2SETPALETTE s = { h, now.flags, h };
    pipe_cmd(d, D3DDP2OP_SETPALETTE, 1, &s, sizeof s);
    struct { D3DHAL_DP2UPDATEPALETTE u; PALETTEENTRY e[256]; } u;
    u.u = (D3DHAL_DP2UPDATEPALETTE){ h, 0, (WORD)now.n };
    memcpy(u.e, now.e, now.n * sizeof *now.e);
    pipe_cmd(d, D3DDP2OP_UPDATEPALETTE, 1, &u, sizeof u.u + now.n * sizeof *now.e);
    return 1;
}

/* the handle and the memory it stands for are l's now */
void hal_flipped(LPDDRAWI_DDRAWSURFACE_LCL l, DWORD h)
{
    if (h && h <= ntold && told[h - 1].lcl)
        told[h - 1].lcl = l;
}

/* the surface goes away: no context may keep its handle, which the next
 * surface can get */
void hal_surface_gone(LPDDRAWI_DDRAWSURFACE_LCL l, DWORD h)
{
    source_gone(l);
    forget(h);
    if (h && h <= ntold && told[h - 1].lcl == l) {
        memset(told + h - 1, 0, sizeof *told);
        mem_free(told_pal[h - 1]);
        told_pal[h - 1] = NULL;
        dev_forget_handle(h);
    }
}

HRESULT hal_context(struct device *d)
{
    int news = 0;
    d->sent_rt = d->sent_zb = 0;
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
    if (d->told.rt == d->rt && d->told.zb == d->zb && d->told.changes == dd_changes->surfaces + hal_round)
        return DD_OK;
    DWORD t = announce(d->rt, &news), z = d->zb ? announce(d->zb, &news) : 0;
    if (!t || (d->zb && !z))
        return DDERR_UNSUPPORTED;
    if (news || d->sent_rt != t || d->sent_zb != z) {
        D3DHAL_DP2SETRENDERTARGET s = { t, z };
        pipe_cmd(d, D3DDP2OP_SETRENDERTARGET, 1, &s, sizeof s);
        d->sent_rt = t;
        d->sent_zb = z;
    }
    d->told.rt = d->rt;
    d->told.zb = d->zb;
    d->told.changes = dd_changes->surfaces + hal_round;      /* neither ever goes down */
    return DD_OK;
}

static void keep(DWORD map, DWORD h, struct mirror *copy)
{
    if (map > nfound) {
        DWORD n = nfound ? nfound : 64;
        while (n < map)
            n *= 2;
        struct found *t = mem_grow(found, nfound * sizeof *t, n * sizeof *t);
        if (!t)
            return;
        found = t;
        nfound = n;
    }
    found[map - 1] = (struct found){ found_changes(copy), hal_round, h, copy };
}

/* The same for most draw calls of a scene: the target is what it was,
 * and the textures were drawn before. 0: hal_before_draw must look. */
int hal_same_draw(struct device *d)
{
    if (d->told.rt != d->rt || d->told.zb != d->zb || d->told.changes != dd_changes->surfaces + hal_round || orphans)
        return 0;
    tick++;
    for (DWORD i = 0; i < d->stages_on; i++) {
        DWORD map = d->texmap[i], h = 0;
        if (map) {
            struct found *f = found + map - 1;
            if (map > nfound || !still(f))
                return 0;
            h = f->h;
            if (f->copy)
                f->copy->used = tick;
        }
        if (!i && d->by_handle)
            pipe_rs(d, D3DRENDERSTATE_TEXTUREHANDLE, h);
        else if (h != d->dtss[i][D3DTSS_TEXTUREMAP])
            pipe_texmap(d, i, h);
    }
    return 1;
}

/* hal_mark for a draw call: mostly only the textures are not marked yet */
void hal_draw_mark(struct device *d)
{
    if (d->marked != batch || d->stages_on == ~0u) {
        hal_mark(d);
        return;
    }
    for (DWORD i = 0; i < d->stages_on; i++)
        mark(!i && d->by_handle ? d->drs[D3DRENDERSTATE_TEXTUREHANDLE] : d->dtss[i][D3DTSS_TEXTUREMAP]);
    pipe_wait(d);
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
        DWORD map = on ? d->texmap[i] : 0, h = 0;
        struct found *f = map && map <= nfound ? found + map - 1 : NULL;
        LPDDRAWI_DDRAWSURFACE_LCL l;
        if (f && still(f)) {
            h = f->h;
            if (f->copy)
                f->copy->used = tick;
        } else if (map && (l = tex_lcl(map))) {
            LPDDRAWI_DDRAWSURFACE_LCL own = l;
            hr = hal_texture(d, l, 0, &l);
            if (FAILED(hr))
                return hr;
            news = 0;
            h = announce(l, &news);
            if (!h || !announce_palette(d, l, h))
                return DDERR_UNSUPPORTED;
            if (news)
                d->dtss[i][D3DTSS_TEXTUREMAP] = d->drs[D3DRENDERSTATE_TEXTUREHANDLE] = ~0u;
            keep(map, h, l == own ? NULL : find(own));
        }
        if (!i && d->by_handle)
            pipe_rs(d, D3DRENDERSTATE_TEXTUREHANDLE, h);
        else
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
