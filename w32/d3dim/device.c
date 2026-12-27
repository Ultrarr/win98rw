/* D3DIM.DLL for win98rw: devices, IDirect3DDevice 1, 2, 3 and 7: their
 * creation, caps, scenes and targets, and the tables of their methods.
 *
 * One device object serves the version it was made for. The methods are in
 * state.c (states, textures, lights), block.c (state blocks), draw.c
 * (drawing), old.c (what only the old interfaces have) and texture.c (Load).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "methods.h"

const IDirect3DDeviceVtbl dev1_vt;
const IDirect3DDevice2Vtbl dev2_vt;
const IDirect3DDevice3Vtbl dev3_vt;
const IDirect3DDevice7Vtbl dev7_vt;

/* the device of an interface that a program passes, or NULL */
struct device *dev_from(void *iface)
{
    if (!iface)
        return NULL;
    const void *vt = *(const void **)iface;
    return vt == &dev7_vt || vt == &dev3_vt || vt == &dev2_vt || vt == &dev1_vt ? ((struct device **)iface)[1] : NULL;
}

static void *dev_iface(struct device *d)
{
    switch (d->ver) {
    case 1: return &d->i1;
    case 2: return &d->i2;
    case 3: return &d->i3;
    default: return &d->i7;
    }
}

/* all of the render target */
static void whole_target(struct device *d)
{
    D3DVIEWPORT7 vp = { 0, 0, d->rt->lpGbl->wWidth, d->rt->lpGbl->wHeight, 0, 1 };
    dev_set_viewport7(d, &vp);
}

/* --------------------------------------------------------------- clear */

HRESULT dev_clear(struct device *d, DWORD n, const D3DRECT *r, DWORD flags, DWORD color, float z, DWORD stencil)
{
    if (!flags || (flags & ~(D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL)))
        return DDERR_INVALIDPARAMS;
    if ((flags & (D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL)) && !d->zb)
        return D3DERR_ZBUFFER_NOTPRESENT;
    if ((flags & D3DCLEAR_STENCIL) && !(d->zb->lpGbl->ddpfSurface.dwFlags & DDPF_STENCILBUFFER))
        return D3DERR_STENCILBUFFER_NOTPRESENT;
    if (targets_lost(d))
        return DDERR_SURFACELOST;
    return pipe_clear(d, n, r, flags, color, z, stencil);
}

static HRESULT WINAPI d7_Clear(IDirect3DDevice7 *This, DWORD n, D3DRECT *r, DWORD flags, D3DCOLOR color, D3DVALUE z, DWORD stencil)
{
    if (n && !r)
        return DDERR_INVALIDPARAMS;
    return dev_clear(DEV(This), n, r, flags, color, z, stencil);
}

/* ------------------------------------------------------------ creation */

static int target_ok(LPDDRAWI_DDRAWSURFACE_LCL l, int ver)
{
    DDPIXELFORMAT *f = &l->lpGbl->ddpfSurface;
    if (f->dwFlags & DDPF_PALETTEINDEXED8) {
        if (f->dwRGBBitCount != 8)          /* 8-bit palettized: Ramp and the software devices */
            return 0;
    } else if (!(f->dwFlags & DDPF_RGB) ||
               (f->dwRGBBitCount != 16 && f->dwRGBBitCount != 24 && f->dwRGBBitCount != 32))
        return 0;
    if (ver == 7 && !(l->ddsCaps.dwCaps & DDSCAPS_3DDEVICE))
        return 0;
    return 1;
}

static void find_zbuffer(struct device *d)
{
    d->zb = NULL;
    d->same = 0;
    d->zbuf = NULL;
    IDirectDrawSurface7 *s7, *z = NULL;
    if (FAILED(IUnknown_QueryInterface(d->target, &IID_IDirectDrawSurface7, (void **)&s7)))
        return;
    DDSCAPS2 caps = { DDSCAPS_ZBUFFER, 0, 0, { 0 } };
    if (SUCCEEDED(IDirectDrawSurface7_GetAttachedSurface(s7, &caps, &z))) {
        d->zb = dd_lcl(z);
        d->zbuf = (IUnknown *)z;
        IDirectDrawSurface7_Release(z);     /* the attachment keeps it */
    }
    IDirectDrawSurface7_Release(s7);
}

static HRESULT context_create(struct device *d)
{
    if (d->drv->display) {
        HRESULT hr = hal_target_ok(d->drv, d->rt, d->zb);
        if (FAILED(hr))
            return hr;
        if (!d->drv->native)
            return legacy_create(d);
        hr = hal_context(d);
        if (FAILED(hr))
            return hr;
    } else {
        tex_handle(d->rt);
        if (d->zb)
            tex_handle(d->zb);
    }
    D3DHAL_CONTEXTCREATEDATA cc;
    memset(&cc, 0, sizeof cc);
    cc.lpDDLcl = d->rt->lpSurfMore->lpDD_lcl;
    cc.lpDDSLcl = d->rt;
    cc.lpDDSZLcl = d->zb;
    /* a DirectX 7 driver gets the render states here, and in dwhContext
     * the version of the interface: 3 for DirectX 7, 0 for DirectX 3 */
    if (d->drv->native) {
        cc.dwPID = (DWORD)d->drs;
        cc.dwhContext = d->ver == 7 ? 3 : (ULONG_PTR)d->ver - 1;
    } else
        cc.dwPID = GetCurrentProcessId();
    DWORD rc = d->drv->ContextCreate(&cc);
    HRESULT hr = hal_result(rc, cc.ddrval);
    if (d->drv->native)
        TRACE("HAL ContextCreate %x context %x\n", hr, cc.dwhContext);
    d->ctx = cc.dwhContext;
    return hr;
}

static void context_destroy(struct device *d)
{
    if (d->legacy) {
        legacy_destroy(d);
        d->legacy = NULL;
        return;
    }
    D3DHAL_CONTEXTDESTROYDATA cd = { d->ctx, DD_OK };
    d->drv->ContextDestroy(&cd);
}

static struct device *devices;

/* no device works on the surfaces but the display driver's */
int dev_all_native(void)
{
    const struct device *d = devices;
    while (d && d->drv->native)
        d = d->next;
    return !d;
}

/* A new device tells a display driver its first render states, but not
 * these: they are only sent when a program changes them, as on Windows. */
static int rs_at_start(DWORD rs)
{
    switch (rs) {
    case RS_SCENECAPTURE:
    case D3DRENDERSTATE_ANTIALIAS:
    case D3DRENDERSTATE_MONOENABLE:
    case D3DRENDERSTATE_ROP2:
    case D3DRENDERSTATE_PLANEMASK:
    case D3DRENDERSTATE_SUBPIXEL:
    case D3DRENDERSTATE_SUBPIXELX:
    case D3DRENDERSTATE_STIPPLEENABLE:
    case D3DRENDERSTATE_EDGEANTIALIAS:
        return 0;
    }
    return rs < D3DRENDERSTATE_STIPPLEPATTERN00 || rs > D3DRENDERSTATE_STIPPLEPATTERN31;
}

HRESULT dev_create(struct d3d *d3d, int ver, IUnknown *d3d_iface, REFCLSID guid, IUnknown *surf, void **out)
{
    const struct d3d_driver *drv = drv_find(guid, ver);
    if (!drv)
        return drv_missing(guid, ver);
    LPDDRAWI_DDRAWSURFACE_LCL rt = dd_lcl(surf);
    if (!rt)
        return DDERR_INVALIDPARAMS;
    if (!target_ok(rt, ver))
        return (rt->ddsCaps.dwCaps & DDSCAPS_3DDEVICE) || ver != 7 ? DDERR_INVALIDPIXELFORMAT : DDERR_INVALIDCAPS;
    struct device *d = mem_alloc(sizeof *d);
    if (!d)
        return DDERR_OUTOFMEMORY;
    d->i1.lpVtbl = (IDirect3DDeviceVtbl *)&dev1_vt;
    d->i2.lpVtbl = (IDirect3DDevice2Vtbl *)&dev2_vt;
    d->i3.lpVtbl = (IDirect3DDevice3Vtbl *)&dev3_vt;
    d->i7.lpVtbl = (IDirect3DDevice7Vtbl *)&dev7_vt;
    d->of1 = d->of2 = d->of3 = d->of7 = d;
    d->ref = 1;
    d->ver = ver;
    d->d3d = d3d;
    d->drv = drv;
    d->d3d_iface = d3d_iface;
    IUnknown_AddRef(d3d_iface);
    d->target = surf;
    IUnknown_AddRef(surf);
    d->rt = rt;
    find_zbuffer(d);
    HRESULT hr = context_create(d);
    if (FAILED(hr)) {
        IUnknown_Release(surf);
        IUnknown_Release(d3d_iface);
        mem_free(d);
        return hr;
    }
    fpu_for_device(d);
    pipe_init(d);
    dev_default_states(d);
    mat_identity(&d->world);
    mat_identity(&d->view);
    mat_identity(&d->proj);
    for (int i = 0; i < 3; i++)
        mat_identity(&d->world_n[i]);
    for (int i = 0; i < 8; i++)
        mat_identity(&d->texm[i]);
    d->mat.power = 0;
    if (d->drv->native) {
        d->zrange[1] = 1;               /* what the driver starts with */
        D3DHAL_DP2WINFO w = { 1, 1 };
        pipe_cmd(d, D3DDP2OP_WINFO, 1, &w, sizeof w);
    }
    /* everything to the driver once */
    static const BYTE last[] = { D3DRENDERSTATE_TEXTUREMAG, D3DRENDERSTATE_TEXTUREMIN, D3DRENDERSTATE_TEXTUREMAPBLEND };
    for (DWORD i = 1; i < RS_MAX; i++)
        if (i != D3DRENDERSTATE_TEXTUREHANDLE && i != D3DRENDERSTATE_TEXTUREMAPBLEND &&
            !(d->drv->native && (i == D3DRENDERSTATE_TEXTUREMAG || i == D3DRENDERSTATE_TEXTUREMIN))) {
            d->drs[i] = d->drv->native && !rs_at_start(i) ? d->rs[i] : ~d->rs[i];
            pipe_rs(d, i, d->rs[i]);
        }
    for (DWORD s = 0; s < STAGES; s++)
        for (DWORD t = 1; t < TSS_MAX; t++)
            pipe_tss(d, s, t, d->tss[s][t]);
    for (int i = 0; i < 3 && d->drv->native && ver < 7; i++)
        pipe_rs(d, last[i], d->rs[last[i]]);
    whole_target(d);
    d->dirty = ~0;
    TRACE("device %p version %d (%s) on %ux%u %u bits%s\n", d, ver, drv->name, rt->lpGbl->wWidth,
          rt->lpGbl->wHeight, rt->lpGbl->ddpfSurface.dwRGBBitCount, d->zb ? " with a z-buffer" : "");
    d->next = devices;
    devices = d;
    *out = dev_iface(d);
    return D3D_OK;
}

/* A state block has no reference to its textures, as on Windows 98. One
 * that goes away leaves no texture in the block. Nor has the device one to
 * its target after SetRenderTarget refused another: when that goes, there
 * is nothing to draw on. */
void dev_surface_gone(LPDDRAWI_DDRAWSURFACE_LCL lcl)
{
    static DDRAWI_DDRAWSURFACE_GBL gbl;
    static DDRAWI_DDRAWSURFACE_MORE more;
    static DDRAWI_DDRAWSURFACE_LCL none = { .lpGbl = &gbl, .lpSurfMore = &more };
    for (struct device *d = devices; d; d = d->next) {
        blocks_forget_texture(d, lcl);
        if (d->asked && d->rt == lcl) {
            d->rt = &none;
            d->target = d->zbuf = NULL;
            d->zb = NULL;
        }
    }
}

void dev_forget_handle(DWORD h)
{
    for (struct device *d = devices; d; d = d->next) {
        if (!d->drv->native)
            continue;
        for (DWORD i = 0; i < STAGES; i++)
            if (d->dtss[i][D3DTSS_TEXTUREMAP] == h)
                pipe_texmap(d, i, 0);
        if (d->drs[D3DRENDERSTATE_TEXTUREHANDLE] == h)
            pipe_rs(d, D3DRENDERSTATE_TEXTUREHANDLE, 0);
        pipe_flush(d, NULL, 0, 0);
    }
}

/* The driver and its contexts outlive a process that leaves its devices
 * behind. */
void dev_all_contexts_gone(void)
{
    pipe_wait(NULL);
    for (; devices; devices = devices->next)
        if (devices->drv->display)
            context_destroy(devices);
}

static void dev_destroy(struct device *d)
{
    TRACE("device %p goes\n", d);
    if (d->batch_drawn && !targets_lost(d))
        pipe_flush(d, NULL, 0, 0);
    for (struct device **p = &devices; *p; p = &(*p)->next)
        if (*p == d) {
            *p = d->next;
            break;
        }
    for (int i = 0; i < STAGES; i++)
        if (d->tex[i])
            IUnknown_Release(d->tex[i]);
    if (d->cur_vp) {
        struct viewport *v = d->cur_vp;
        d->cur_vp = NULL;
        IDirect3DViewport3_Release(&v->iface);
    }
    while (d->viewports) {
        struct viewport *v = d->viewports;
        d->viewports = v->next_in_dev;
        v->dev = NULL;
        IDirect3DViewport3_Release(&v->iface);
    }
    blocks_free(d);
    context_destroy(d);
    pipe_free(d);
    mem_free(d->lights);
    mem_free(d->matrices);
    mem_free(d->beg_v);
    mem_free(d->beg_i);
    IUnknown_Release(d->asked ? d->asked : d->target);
    IUnknown_Release(d->d3d_iface);
    mem_free(d);
}

/* ------------------------------------------------------------ IUnknown */

static HRESULT WINAPI d_QueryInterface(void *This, REFIID riid, void **out)
{
    struct device *d = DEV(This);
    if (!out)
        return E_POINTER;
    *out = NULL;
    static const GUID *const ids[] = { NULL, &IID_IDirect3DDevice, &IID_IDirect3DDevice2, &IID_IDirect3DDevice3,
                                       NULL, NULL, NULL, &IID_IDirect3DDevice7 };
    /* the device's own interface, whichever of its interfaces was asked
     * (LEGO Rock Raiders asks the IDirect3DDevice2 that Direct3D Retained
     * Mode gives for IDirect3DDevice3) */
    if (IsEqualGUID(riid, &IID_IUnknown) || IsEqualGUID(riid, ids[d->ver])) {
        d->ref++;
        *out = dev_iface(d);
        return S_OK;
    }
    /* a device of a newer interface also answers for the older ones (but
     * not DX7): a version 3 device is a version 2 and 1 device too, as
     * Direct3D Retained Mode expects */
    if (d->ver != 7 && ((d->ver >= 2 && IsEqualGUID(riid, &IID_IDirect3DDevice2)) ||
                        IsEqualGUID(riid, &IID_IDirect3DDevice))) {
        d->ref++;
        *out = IsEqualGUID(riid, &IID_IDirect3DDevice2) ? (void *)&d->i2 : (void *)&d->i1;
        return S_OK;
    }
    /* Direct3D 1: the device is part of its surface */
    if (d->ver == 1)
        return IUnknown_QueryInterface(d->target, riid, out);
    return E_NOINTERFACE;
}

static ULONG WINAPI d_AddRef(void *This) { return (ULONG)++DEV(This)->ref; }

static ULONG WINAPI d_Release(void *This)
{
    struct device *d = DEV(This);
    if (d->ref <= 0)
        return 0;
    ULONG r = (ULONG)--d->ref;
    if (!r)
        dev_destroy(d);
    return r;
}

/* ---------------------------------------------------------------- caps */

static HRESULT WINAPI d_GetCaps(void *This, D3DDEVICEDESC *hal, D3DDEVICEDESC *hel)
{
    struct device *d = DEV(This);
    if (!hal || !hel)
        return DDERR_INVALIDPARAMS;
    DWORD hs = hal->dwSize, es = hel->dwSize;
    if ((hs != DESC_SIZE_V1 && hs != DESC_SIZE_V2 && hs != DESC_SIZE_V3) ||
        (es != DESC_SIZE_V1 && es != DESC_SIZE_V2 && es != DESC_SIZE_V3))
        return DDERR_INVALIDPARAMS;
    caps_pair(d->drv, hal, hs, hel, es);
    return D3D_OK;
}

static HRESULT WINAPI d7_GetCaps(IDirect3DDevice7 *This, D3DDEVICEDESC7 *desc)
{
    if (!desc)
        return DDERR_INVALIDPARAMS;
    *desc = DEV(This)->drv->caps;
    return D3D_OK;
}

static HRESULT texture_formats(struct device *d, LPD3DENUMPIXELFORMATSCALLBACK cb, LPD3DENUMTEXTUREFORMATSCALLBACK old, void *ctx)
{
    if (!cb && !old)
        return DDERR_INVALIDPARAMS;
    return d->drv->display ? hal_formats(cb, old, ctx) : enum_texture_formats(cb, old, ctx);
}

static HRESULT WINAPI d_EnumTextureFormatsOld(void *This, LPD3DENUMTEXTUREFORMATSCALLBACK cb, void *ctx)
{
    return texture_formats(DEV(This), NULL, cb, ctx);
}

static HRESULT WINAPI d_EnumTextureFormats(void *This, LPD3DENUMPIXELFORMATSCALLBACK cb, void *ctx)
{
    return texture_formats(DEV(This), cb, NULL, ctx);
}

static HRESULT WINAPI d_GetStats(void *This, D3DSTATS *s)
{
    if (!s || s->dwSize != sizeof *s)
        return DDERR_INVALIDPARAMS;
    *s = DEV(This)->stats;
    s->dwSize = sizeof *s;
    return D3D_OK;
}

static HRESULT WINAPI d_GetDirect3D(void *This, IUnknown **out)
{
    struct device *d = DEV(This);
    if (!out)
        return DDERR_INVALIDPARAMS;
    /* the Direct3D interface of the version called: a version 3 device
     * asked through its IDirect3DDevice gives IDirect3D */
    const void *vt = *(const void **)This;
    int ver = vt == &dev1_vt ? 1 : vt == &dev2_vt ? 2 : vt == &dev3_vt ? 3 : 7;
    *out = d3d_iface(d->d3d, ver);
    IUnknown_AddRef(*out);
    return D3D_OK;
}

static HRESULT WINAPI d7_GetInfo(IDirect3DDevice7 *This, DWORD id, void *info, DWORD size)
{
    return S_FALSE;         /* the retail runtime has no statistics */
}

/* --------------------------------------------------------------- scene */

static HRESULT WINAPI d_BeginScene(void *This)
{
    struct device *d = DEV(This);
    if (d->in_scene)
        return D3DERR_SCENE_IN_SCENE;
    if (!d->target || dd_lost(d->rt))
        return DDERR_SURFACELOST;
    if (d->drv->display) {
        HRESULT hr = hal_scene(d, D3DHAL_SCENE_CAPTURE_START);
        if (FAILED(hr))
            return hr;
    }
    d->in_scene = 1;
    d->scene_failed = 0;
    return D3D_OK;
}

static HRESULT WINAPI d_EndScene(void *This)
{
    struct device *d = DEV(This);
    if (!d->in_scene)
        return D3DERR_SCENE_NOT_IN_SCENE;
    d->in_scene = d->same = 0;
    /* a DirectX 7 driver gets the end of the scene with the last draws */
    HRESULT hr = d->drv->native ? D3D_OK : pipe_flush(d, NULL, 0, 0);
    if (d->drv->display) {
        HRESULT end = hal_scene(d, D3DHAL_SCENE_CAPTURE_END);
        return FAILED(hr) ? hr : end;
    }
    return SUCCEEDED(hr) && d->scene_failed ? D3DERR_SCENE_END_FAILED : hr;
}

/* -------------------------------------------------------- render target */

static HRESULT set_target(struct device *d, IUnknown *surf)
{
    LPDDRAWI_DDRAWSURFACE_LCL l = dd_lcl(surf);
    if (!l)
        return DDERR_INVALIDPARAMS;
    if (!target_ok(l, d->ver)) {
        if (d->ver == 7 && !(l->ddsCaps.dwCaps & DDSCAPS_3DDEVICE))
            return DDERR_INVALIDCAPS;   /* the target stays */
        /* Windows exchanges the references all the same and GetRenderTarget
         * answers the surface (a program releases it as often as Wine's
         * test does); drawing stays on the last good target, while it lives */
        IUnknown_AddRef(surf);
        IUnknown_Release(d->asked ? d->asked : d->target);
        d->asked = surf;
        if (d->target)
            tex_handle(d->rt);          /* so that dev_surface_gone hears of it */
        return DDERR_INVALIDPIXELFORMAT;
    }
    if (d->drv->display) {
        HRESULT hr = hal_target_ok(d->drv, l, NULL);
        if (FAILED(hr))
            return hr;
    }
    pipe_flush(d, NULL, 0, 0);
    int over = viewport_over(d);
    /* an execute-buffer driver draws to the target of its context */
    int again = d->legacy && l != d->rt;
    if (again && d->in_scene)
        hal_scene(d, D3DHAL_SCENE_CAPTURE_END);
    if (again)
        context_destroy(d);
    IUnknown_AddRef(surf);
    IUnknown *old = d->asked ? d->asked : d->target;
    d->asked = NULL;
    d->target = surf;
    d->rt = l;
    IUnknown_Release(old);
    find_zbuffer(d);
    if (again) {
        HRESULT hr = context_create(d);
        if (FAILED(hr))
            return hr;
        if (d->in_scene)
            hal_scene(d, D3DHAL_SCENE_CAPTURE_START);
    } else if (d->drv->native) {
        HRESULT hr = hal_context(d);
        if (FAILED(hr))
            return hr;
    }
    if (!d->legacy) {
        D3DHAL_DP2SETRENDERTARGET t = { tex_handle(d->rt), d->zb ? tex_handle(d->zb) : 0 };
        pipe_cmd(d, D3DDP2OP_SETRENDERTARGET, 1, &t, sizeof t);
        d->sent_rt = t.hRenderTarget;
        d->sent_zb = t.hZBuffer;
    }
    /* the viewport stays, as on SE: a program that wants another says so */
    if (d->ver == 7 || over || viewport_over(d)) {
        D3DVIEWPORT7 vp = d->vp;
        dev_set_viewport7(d, &vp);
    }
    return pipe_flush(d, NULL, 0, 0);
}

static HRESULT WINAPI d_SetRenderTarget(void *This, IUnknown *surf, DWORD flags)
{
    if (!surf)
        return DDERR_INVALIDPARAMS;
    return set_target(DEV(This), surf);
}

static HRESULT WINAPI d_GetRenderTarget(void *This, IUnknown **out)
{
    struct device *d = DEV(This);
    if (!out)
        return DDERR_INVALIDPARAMS;
    *out = d->asked ? d->asked : d->target;
    IUnknown_AddRef(*out);
    return D3D_OK;
}

/* --------------------------------------------------------------- tables */

#define COMMON .QueryInterface = (void *)d_QueryInterface, .AddRef = (void *)d_AddRef, .Release = (void *)d_Release, \
    .BeginScene = (void *)d_BeginScene, .EndScene = (void *)d_EndScene, .GetDirect3D = (void *)d_GetDirect3D
#define IN_1_2_3 .GetCaps = (void *)d_GetCaps, .GetStats = (void *)d_GetStats, .AddViewport = (void *)d_AddViewport, \
    .DeleteViewport = (void *)d_DeleteViewport, .NextViewport = (void *)d_NextViewport
#define IN_1_2 .SwapTextureHandles = (void *)d_SwapTextureHandles, .EnumTextureFormats = (void *)d_EnumTextureFormatsOld
#define IN_2_3 .SetCurrentViewport = (void *)d_SetCurrentViewport, .GetCurrentViewport = (void *)d_GetCurrentViewport, \
    .Vertex = (void *)d_Vertex, .Index = (void *)d_Index, .End = (void *)d_End, \
    .GetLightState = (void *)d_GetLightState, .SetLightState = (void *)d_SetLightState
#define IN_2_3_7 .SetRenderTarget = (void *)d_SetRenderTarget, .GetRenderTarget = (void *)d_GetRenderTarget, \
    .SetRenderState = (void *)d_SetRenderState, .GetRenderState = (void *)d_GetRenderState, \
    .SetTransform = (void *)d_SetTransform, .GetTransform = (void *)d_GetTransform, \
    .MultiplyTransform = (void *)d_MultiplyTransform, .SetClipStatus = (void *)d_SetClipStatus, \
    .GetClipStatus = (void *)d_GetClipStatus
#define IN_3_7 .EnumTextureFormats = (void *)d_EnumTextureFormats, .DrawPrimitive = (void *)d_DrawPrimitive, \
    .DrawIndexedPrimitive = (void *)d_DrawIndexedPrimitive, .DrawPrimitiveStrided = (void *)d_DrawPrimitiveStrided, \
    .DrawIndexedPrimitiveStrided = (void *)d_DrawIndexedPrimitiveStrided, .DrawPrimitiveVB = (void *)d_DrawPrimitiveVB, \
    .ComputeSphereVisibility = (void *)d_ComputeSphereVisibility, .GetTexture = (void *)d_GetTexture, \
    .SetTexture = (void *)d_SetTexture, .GetTextureStageState = (void *)d_GetTextureStageState, \
    .ValidateDevice = (void *)d_ValidateDevice

const IDirect3DDeviceVtbl dev1_vt = {
    COMMON, IN_1_2_3, IN_1_2,
    .Initialize = d1_Initialize, .CreateExecuteBuffer = d1_CreateExecuteBuffer, .Execute = d1_Execute, .Pick = d1_Pick,
    .GetPickRecords = d1_GetPickRecords, .CreateMatrix = d1_CreateMatrix, .SetMatrix = d1_SetMatrix,
    .GetMatrix = d1_GetMatrix, .DeleteMatrix = d1_DeleteMatrix,
};

const IDirect3DDevice2Vtbl dev2_vt = {
    COMMON, IN_1_2_3, IN_1_2, IN_2_3, IN_2_3_7,
    .Begin = d2_Begin, .BeginIndexed = d2_BeginIndexed, .DrawPrimitive = d2_DrawPrimitive,
    .DrawIndexedPrimitive = d2_DrawIndexedPrimitive,
};

const IDirect3DDevice3Vtbl dev3_vt = {
    COMMON, IN_1_2_3, IN_2_3, IN_2_3_7, IN_3_7,
    .Begin = d3_Begin, .BeginIndexed = d3_BeginIndexed, .DrawIndexedPrimitiveVB = d3_DrawIndexedPrimitiveVB,
    .SetTextureStageState = (void *)d3_SetTextureStageState,
};

const IDirect3DDevice7Vtbl dev7_vt = {
    COMMON, IN_2_3_7, IN_3_7,
    .GetCaps = d7_GetCaps, .Clear = d7_Clear, .SetViewport = d7_SetViewport, .GetViewport = d7_GetViewport,
    .SetMaterial = d7_SetMaterial, .GetMaterial = d7_GetMaterial, .SetLight = d7_SetLight, .GetLight = d7_GetLight,
    .BeginStateBlock = d7_BeginStateBlock, .EndStateBlock = d7_EndStateBlock, .PreLoad = d7_PreLoad,
    .DrawIndexedPrimitiveVB = d7_DrawIndexedPrimitiveVB, .ApplyStateBlock = d7_ApplyStateBlock,
    .CaptureStateBlock = d7_CaptureStateBlock, .DeleteStateBlock = d7_DeleteStateBlock,
    .CreateStateBlock = d7_CreateStateBlock, .Load = d7_Load, .LightEnable = d7_LightEnable,
    .GetLightEnable = d7_GetLightEnable, .SetClipPlane = d7_SetClipPlane, .GetClipPlane = d7_GetClipPlane,
    .GetInfo = d7_GetInfo, .SetTextureStageState = (void *)d7_SetTextureStageState,
};
