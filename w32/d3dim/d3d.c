/* D3DIM.DLL for win98rw: the Direct3D object, IDirect3D 1, 2, 3 and 7.
 *
 * One object per DirectDraw object, found again by every QueryInterface
 * for a Direct3D interface; the interfaces share one reference count, and
 * the object holds a reference on DirectDraw (the program may release
 * DirectDraw first, as many do).
 *
 * Devices: the software rasterizer under the names programs of each
 * version know: "RGB Emulation" everywhere, "MMX Emulation" (the same
 * rasterizer; it uses MMX itself where the CPU has it) and "Ramp
 * Emulation" for versions 1 to 3. The display driver's D3D tables supply
 * a HAL device. Without those, W98RW_D3DHAL=1 offers the rasterizer as the
 * "Direct3D HAL" for games that refuse to start without one (our choice;
 * Windows 98 without a 3D card has no HAL device).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "d3di.h"

const IDirect3DVtbl d3d1_vt;
const IDirect3D2Vtbl d3d2_vt;
const IDirect3D3Vtbl d3d3_vt;
const IDirect3D7Vtbl d3d7_vt;

struct d3d *d3d_from(void *iface, int *ver)
{
    if (!iface)
        return NULL;
    const void *vt = *(const void **)iface;
    struct d3d *d = NULL;
    int v = 0;
    if (vt == &d3d1_vt) { d = CONTAINING_RECORD(iface, struct d3d, i1); v = 1; }
    else if (vt == &d3d2_vt) { d = CONTAINING_RECORD(iface, struct d3d, i2); v = 2; }
    else if (vt == &d3d3_vt) { d = CONTAINING_RECORD(iface, struct d3d, i3); v = 3; }
    else if (vt == &d3d7_vt) { d = CONTAINING_RECORD(iface, struct d3d, i7); v = 7; }
    if (ver)
        *ver = v;
    return d;
}

void *d3d_iface(struct d3d *d, int ver)
{
    switch (ver) {
    case 1: return &d->i1;
    case 2: return &d->i2;
    case 3: return &d->i3;
    default: return &d->i7;
    }
}

/* ------------------------------------------------------------- devices */

static struct d3d_driver sw_hal;

static const struct d3d_driver *soft_hal(void)
{
    if (!sw_hal.name) {
        sw_hal = sw_rgb;
        sw_hal.name = "Direct3D HAL";
        sw_hal.desc = "win98rw software rasterizer (as a HAL)";
        sw_hal.guid = &IID_IDirect3DHALDevice;
        sw_hal.caps.dwDevCaps |= D3DDEVCAPS_HWRASTERIZATION | D3DDEVCAPS_TEXTUREVIDEOMEMORY |
                                 D3DDEVCAPS_TLVERTEXVIDEOMEMORY | D3DDEVCAPS_EXECUTEVIDEOMEMORY;
        sw_hal.caps.deviceGUID = IID_IDirect3DHALDevice;
    }
    return &sw_hal;
}

/* the devices each interface version lists, in the order of Windows 98
 * SE (D3DPROBE): no MMX device before DirectX 5, and only RGB beside the
 * HAL from DirectX 6 on */
static int list_devices(int ver, const struct d3d_driver **out)
{
    int n = 0;
    if (ver <= 2)
        out[n++] = &sw_ramp;
    out[n++] = &sw_rgb;
    const struct d3d_driver *hw = hal_driver();
    if (hw)
        out[n++] = hw;
    else if (dd_soft_hal && dd_soft_hal())
        out[n++] = soft_hal();
    if (ver == 2 && cpu_mmx)
        out[n++] = &sw_mmx;
    return n;
}

const struct d3d_driver *drv_find(REFCLSID guid, int ver)
{
    const struct d3d_driver *l[4];
    int n = list_devices(ver, l);
    for (int i = 0; i < n; i++)
        if (IsEqualGUID(guid, l[i]->guid))
            return l[i];
    /* a device that is not listed, but made: MMX (on a CPU without MMX
     * too, as Windows does; it is the same rasterizer here) */
    return IsEqualGUID(guid, &IID_IDirect3DMMXDevice) ? &sw_mmx : NULL;
}

/* there is a HAL to ask for */
static int have_hal(void) { return hal_driver() || (dd_soft_hal && dd_soft_hal()); }

/* what CreateDevice says to a device that drv_find does not have (DDRULES,
 * devices): Windows 98 SE knows these but has no driver for them */
HRESULT drv_missing(REFCLSID guid, int ver)
{
    int hal = IsEqualGUID(guid, &IID_IDirect3DHALDevice), tnl = IsEqualGUID(guid, &IID_IDirect3DTnLHalDevice);
    if (ver == 7 && (hal || tnl) && !have_hal())
        return E_OUTOFMEMORY;
    return hal || IsEqualGUID(guid, &IID_IDirect3DRefDevice) || IsEqualGUID(guid, &IID_IDirect3DNullDevice) ||
           (ver != 3 && IsEqualGUID(guid, &IID_IDirect3DRampDevice)) ? E_NOINTERFACE : DDERR_INVALIDPARAMS;
}

static int is_hw(const struct d3d_driver *drv) { return (drv->caps.dwDevCaps & D3DDEVCAPS_HWRASTERIZATION) != 0; }

static void caps_to_old(const struct d3d_driver *drv, D3DDEVICEDESC *d, DWORD size)
{
    const D3DDEVICEDESC7 *c = &drv->caps;
    D3DDEVICEDESC f;
    memset(&f, 0, sizeof f);
    f.dwSize = size;
    f.dwFlags = D3DDD_COLORMODEL | D3DDD_DEVCAPS | D3DDD_TRANSFORMCAPS | D3DDD_LIGHTINGCAPS | D3DDD_BCLIPPING |
                D3DDD_LINECAPS | D3DDD_TRICAPS | D3DDD_DEVICERENDERBITDEPTH | D3DDD_DEVICEZBUFFERBITDEPTH |
                D3DDD_MAXBUFFERSIZE | D3DDD_MAXVERTEXCOUNT;
    f.dcmColorModel = drv->color_model;
    f.dwDevCaps = c->dwDevCaps;
    f.dtcTransformCaps.dwSize = sizeof f.dtcTransformCaps;
    f.dtcTransformCaps.dwCaps = D3DTRANSFORMCAPS_CLIP;
    f.bClipping = TRUE;
    f.dlcLightingCaps.dwSize = sizeof f.dlcLightingCaps;
    f.dlcLightingCaps.dwCaps = D3DLIGHTCAPS_POINT | D3DLIGHTCAPS_SPOT | D3DLIGHTCAPS_DIRECTIONAL;
    f.dlcLightingCaps.dwLightingModel = drv->color_model == D3DCOLOR_MONO ? D3DLIGHTINGMODEL_MONO : D3DLIGHTINGMODEL_RGB;
    f.dlcLightingCaps.dwNumLights = 0;          /* no limit */
    f.dpcLineCaps = c->dpcLineCaps;
    f.dpcTriCaps = c->dpcTriCaps;
    f.dwDeviceRenderBitDepth = c->dwDeviceRenderBitDepth;
    f.dwDeviceZBufferBitDepth = c->dwDeviceZBufferBitDepth;
    f.dwMaxBufferSize = 0;
    f.dwMaxVertexCount = drv->max_vertex_count;
    f.dwMinTextureWidth = c->dwMinTextureWidth;
    f.dwMinTextureHeight = c->dwMinTextureHeight;
    f.dwMaxTextureWidth = c->dwMaxTextureWidth;
    f.dwMaxTextureHeight = c->dwMaxTextureHeight;
    f.dwMaxTextureRepeat = c->dwMaxTextureRepeat;
    f.dwMaxTextureAspectRatio = c->dwMaxTextureAspectRatio;
    f.dwMaxAnisotropy = c->dwMaxAnisotropy;
    f.dvGuardBandLeft = c->dvGuardBandLeft;
    f.dvGuardBandTop = c->dvGuardBandTop;
    f.dvGuardBandRight = c->dvGuardBandRight;
    f.dvGuardBandBottom = c->dvGuardBandBottom;
    f.dvExtentsAdjust = c->dvExtentsAdjust;
    f.dwStencilCaps = c->dwStencilCaps;
    f.dwFVFCaps = c->dwFVFCaps;
    f.dwTextureOpCaps = c->dwTextureOpCaps;
    f.wMaxTextureBlendStages = c->wMaxTextureBlendStages;
    f.wMaxSimultaneousTextures = c->wMaxSimultaneousTextures;
    if (drv->display) {
        /* the driver only draws; and what only DirectX 6 and 7 name */
        f.dwFlags &= ~(DWORD)(D3DDD_TRANSFORMCAPS | D3DDD_LIGHTINGCAPS | D3DDD_BCLIPPING | D3DDD_MAXBUFFERSIZE |
                              D3DDD_MAXVERTEXCOUNT);
        f.dwDevCaps &= ~(DWORD)D3DDEVCAPS_HWRASTERIZATION;
        f.dtcTransformCaps.dwCaps = 0;
        f.bClipping = FALSE;
        f.dlcLightingCaps.dwCaps = f.dlcLightingCaps.dwLightingModel = 0;
        if (!drv->native && size < DESC_SIZE_V3) {
            f.dpcTriCaps.dwRasterCaps &= ~(DWORD)D3DPRASTERCAPS_WFOG;
            f.dpcTriCaps.dwTextureFilterCaps &= 0xFF;
        }
    } else if (!is_hw(drv) && size < DESC_SIZE_V3)
        f.dwFlags &= ~(DWORD)D3DDD_LINECAPS;
    if (size > sizeof f)
        size = sizeof f;
    memcpy(d, &f, size);
}

void caps_pair(const struct d3d_driver *drv, D3DDEVICEDESC *hal, DWORD hal_size, D3DDEVICEDESC *hel, DWORD hel_size)
{
    int hw = is_hw(drv);
    D3DDEVICEDESC *other = hw ? hel : hal;
    DWORD other_size = hw ? hel_size : hal_size;
    caps_to_old(drv, hw ? hal : hel, hw ? hal_size : hel_size);
    memset(other, 0, other_size);
    other->dwSize = other_size;
    if (drv->display) {
        /* what the runtime does for the driver (Windows 98 SE's answer) */
        D3DDEVICEDESC f = {0};
        f.dwSize = other_size;
        f.dwFlags = D3DDD_COLORMODEL | D3DDD_DEVCAPS | D3DDD_TRANSFORMCAPS | D3DDD_LIGHTINGCAPS | D3DDD_BCLIPPING;
        f.dwDevCaps = D3DDEVCAPS_FLOATTLVERTEX;
        f.dtcTransformCaps = (D3DTRANSFORMCAPS){ sizeof f.dtcTransformCaps, D3DTRANSFORMCAPS_CLIP };
        f.bClipping = TRUE;
        f.dlcLightingCaps = (D3DLIGHTINGCAPS){ sizeof f.dlcLightingCaps,
            D3DLIGHTCAPS_POINT | D3DLIGHTCAPS_SPOT | D3DLIGHTCAPS_DIRECTIONAL | D3DLIGHTCAPS_PARALLELPOINT,
            D3DLIGHTINGMODEL_RGB, 0 };
        f.dpcLineCaps.dwSize = f.dpcTriCaps.dwSize = sizeof f.dpcTriCaps;
        f.dwMaxVertexCount = drv->max_vertex_count;
        memcpy(other, &f, other_size < sizeof f ? other_size : sizeof f);
    }
}

/* ---------------------------------------------------------- formats */

HRESULT enum_texture_formats(LPD3DENUMPIXELFORMATSCALLBACK cb, LPD3DENUMTEXTUREFORMATSCALLBACK cb_old, void *ctx)
{
    static const struct { DWORD flags, bits, a, r, g, b; } list[] = {
        { DDPF_RGB, 16, 0, 0xF800, 0x07E0, 0x001F },
        { DDPF_RGB | DDPF_ALPHAPIXELS, 16, 0x8000, 0x7C00, 0x03E0, 0x001F },
        { DDPF_RGB, 16, 0, 0x7C00, 0x03E0, 0x001F },
        { DDPF_RGB | DDPF_ALPHAPIXELS, 16, 0xF000, 0x0F00, 0x00F0, 0x000F },
        { DDPF_RGB | DDPF_ALPHAPIXELS, 32, 0xFF000000, 0xFF0000, 0xFF00, 0xFF },
        { DDPF_RGB, 32, 0, 0xFF0000, 0xFF00, 0xFF },
        { DDPF_RGB | DDPF_PALETTEINDEXED8, 8, 0, 0, 0, 0 },
    };
    for (unsigned i = 0; i < sizeof list / sizeof *list; i++) {
        DDSURFACEDESC d;
        memset(&d, 0, sizeof d);
        d.dwSize = sizeof d;
        d.dwFlags = DDSD_CAPS | DDSD_PIXELFORMAT;
        d.ddsCaps.dwCaps = DDSCAPS_TEXTURE;
        DDPIXELFORMAT *f = &d.ddpfPixelFormat;
        f->dwSize = sizeof *f;
        f->dwFlags = list[i].flags;
        f->dwRGBBitCount = list[i].bits;
        f->dwRGBAlphaBitMask = list[i].a;
        f->dwRBitMask = list[i].r;
        f->dwGBitMask = list[i].g;
        f->dwBBitMask = list[i].b;
        HRESULT r = cb ? cb(f, ctx) : cb_old(&d, ctx);
        if (r != D3DENUMRET_OK)
            break;
    }
    return D3D_OK;
}

/* ------------------------------------------------------------ IUnknown */

static HRESULT WINAPI d3d_QueryInterface(void *This, REFIID riid, void **out)
{
    int ver;
    struct d3d *d = d3d_from(This, &ver);
    if (!out)
        return E_POINTER;
    *out = NULL;
    int want = 0;
    if (IsEqualGUID(riid, &IID_IUnknown)) want = ver;
    else if (IsEqualGUID(riid, &IID_IDirect3D)) want = 1;
    else if (IsEqualGUID(riid, &IID_IDirect3D2)) want = 2;
    else if (IsEqualGUID(riid, &IID_IDirect3D3)) want = 3;
    else if (IsEqualGUID(riid, &IID_IDirect3D7)) want = 7;
    else if (!d->dd_gone)
        return IUnknown_QueryInterface(d->dd, riid, out);    /* back to DirectDraw */
    if (!want || (want == 7) != (ver == 7))
        return E_NOINTERFACE;
    *out = d3d_iface(d, want);
    IUnknown_AddRef((IUnknown *)*out);
    return S_OK;
}

/* The Direct3D object is part of its DirectDraw object, as on Windows:
 * every reference to it is one to the DirectDraw object too, and the
 * counts they answer are DirectDraw's (Wine's refcount test). It lives
 * as long as its DirectDraw object, or its own last reference after that. */
static ULONG WINAPI d3d_AddRef(void *This)
{
    struct d3d *d = d3d_from(This, NULL);
    d->ref++;
    return d->dd_gone ? (ULONG)d->ref : IUnknown_AddRef(d->dd);
}

static ULONG WINAPI d3d_Release(void *This)
{
    struct d3d *d = d3d_from(This, NULL);
    if (d->ref <= 0)
        return 0;
    ULONG r = (ULONG)--d->ref;
    IUnknown *dd = d->dd;
    int gone = d->dd_gone;
    if (!r && gone) {
        TRACE("Direct3D object %p goes\n", d);
        mem_free(d);
    }   /* else it stays with DirectDraw, which asks for it again (h_ddraw_gone frees it) */
    return gone ? r : IUnknown_Release(dd);
}

static HRESULT WINAPI d3d_Initialize(void *This, REFIID riid) { return DDERR_ALREADYINITIALIZED; }

/* ------------------------------------------------------------ devices */

static HRESULT WINAPI d3d_EnumDevices(void *This, LPD3DENUMDEVICESCALLBACK cb, void *ctx)
{
    int ver;
    d3d_from(This, &ver);
    if (!cb)
        return DDERR_INVALIDPARAMS;
    DWORD size = ver == 1 ? DESC_SIZE_V1 : ver == 2 ? DESC_SIZE_V2 : DESC_SIZE_V3;
    const struct d3d_driver *l[4];
    int n = list_devices(ver, l);
    for (int i = 0; i < n; i++) {
        D3DDEVICEDESC hal, hel;
        caps_pair(l[i], &hal, size, &hel, size);
        GUID g = *l[i]->guid;
        if (cb(&g, (char *)l[i]->desc, (char *)l[i]->name, &hal, &hel, ctx) != D3DENUMRET_OK)
            break;
    }
    return D3D_OK;
}

static HRESULT WINAPI d3d7_EnumDevices(IDirect3D7 *This, LPD3DENUMDEVICESCALLBACK7 cb, void *ctx)
{
    if (!cb)
        return DDERR_INVALIDPARAMS;
    const struct d3d_driver *l[4];
    int n = list_devices(7, l);
    for (int i = 0; i < n; i++) {
        D3DDEVICEDESC7 d = l[i]->caps;
        if (cb((char *)l[i]->desc, (char *)l[i]->name, &d, ctx) != D3DENUMRET_OK)
            break;
    }
    return D3D_OK;
}

static HRESULT WINAPI d3d_FindDevice(void *This, D3DFINDDEVICESEARCH *s, D3DFINDDEVICERESULT *r)
{
    int ver;
    d3d_from(This, &ver);
    if (!s || !r || s->dwSize != sizeof *s)
        return DDERR_INVALIDPARAMS;
    DWORD rs = r->dwSize;
    if (rs != sizeof *r && rs != offsetof(D3DFINDDEVICERESULT, ddHwDesc) + 2 * DESC_SIZE_V1 &&
        rs != offsetof(D3DFINDDEVICERESULT, ddHwDesc) + 2 * DESC_SIZE_V2)
        return DDERR_INVALIDPARAMS;
    DWORD ds = (rs - offsetof(D3DFINDDEVICERESULT, ddHwDesc)) / 2;
    const struct d3d_driver *l[4];
    int n = list_devices(ver, l);
    for (int i = 0; i < n; i++) {
        const struct d3d_driver *drv = l[i];
        if ((s->dwFlags & D3DFDS_GUID) && !IsEqualGUID(&s->guid, drv->guid))
            continue;
        if ((s->dwFlags & D3DFDS_HARDWARE) && !s->bHardware != !is_hw(drv))
            continue;
        if ((s->dwFlags & D3DFDS_COLORMODEL) && s->dcmColorModel != drv->color_model)
            continue;
        if (s->dwFlags & D3DFDS_TRIANGLES) {
            const D3DPRIMCAPS *c = &drv->caps.dpcTriCaps, *w = &s->dpcPrimCaps;
            if ((w->dwTextureCaps & c->dwTextureCaps) != w->dwTextureCaps ||
                (w->dwShadeCaps & c->dwShadeCaps) != w->dwShadeCaps ||
                (w->dwRasterCaps & c->dwRasterCaps) != w->dwRasterCaps)
                continue;
        }
        /* the two descriptions follow each other, each ds bytes */
        r->guid = *drv->guid;
        BYTE *p = (BYTE *)&r->ddHwDesc;
        caps_pair(drv, (D3DDEVICEDESC *)p, ds, (D3DDEVICEDESC *)(p + ds), ds);
        return D3D_OK;
    }
    return DDERR_NOTFOUND;
}

/* The start of every Create method: gives d and ver. */
#define CREATE_METHOD()                         \
    int ver;                                    \
    struct d3d *d = d3d_from(This, &ver);       \
    if (!out)                                   \
        return DDERR_INVALIDPARAMS;             \
    *out = NULL;                                \
    if (outer)                                  \
        return CLASS_E_NOAGGREGATION

static HRESULT WINAPI d3d_CreateDevice(void *This, REFCLSID guid, void *surf, void **out, IUnknown *outer)
{
    CREATE_METHOD();
    if (!surf || !guid)
        return DDERR_INVALIDPARAMS;
    return dev_create(d, ver, (IUnknown *)This, guid, surf, out);
}

static HRESULT WINAPI d3d2_CreateDevice(IDirect3D2 *This, REFCLSID guid, IDirectDrawSurface *surf, IDirect3DDevice2 **out)
{
    return d3d_CreateDevice(This, guid, surf, (void **)out, NULL);
}

static HRESULT WINAPI d3d7_CreateDevice(IDirect3D7 *This, REFCLSID guid, IDirectDrawSurface7 *surf, IDirect3DDevice7 **out)
{
    return d3d_CreateDevice(This, guid, surf, (void **)out, NULL);
}

/* ------------------------------------------------------------ objects */

static HRESULT WINAPI d3d_CreateLight(void *This, IDirect3DLight **out, IUnknown *outer)
{
    CREATE_METHOD();
    return light_create(d, out);
}

static HRESULT WINAPI d3d_CreateMaterial(void *This, void **out, IUnknown *outer)
{
    CREATE_METHOD();
    return mat_create(d, ver, out);
}

static HRESULT WINAPI d3d_CreateViewport(void *This, void **out, IUnknown *outer)
{
    CREATE_METHOD();
    return vp_create(d, ver, out);
}

static HRESULT WINAPI d3d_CreateVertexBuffer(void *This, D3DVERTEXBUFFERDESC *desc, void **out, DWORD flags, IUnknown *outer)
{
    CREATE_METHOD();
    if (!desc)
        return DDERR_INVALIDPARAMS;
    return vb_create(d, ver, desc, flags, out);
}

static HRESULT WINAPI d3d7_CreateVertexBuffer(IDirect3D7 *This, D3DVERTEXBUFFERDESC *desc, IDirect3DVertexBuffer7 **out, DWORD flags)
{
    return d3d_CreateVertexBuffer(This, desc, (void **)out, flags, NULL);
}

static HRESULT WINAPI d3d_EnumZBufferFormats(void *This, REFCLSID dev, LPD3DENUMPIXELFORMATSCALLBACK cb, void *ctx)
{
    int ver;
    d3d_from(This, &ver);
    if (!cb || !dev)
        return DDERR_INVALIDPARAMS;
    int ramp = IsEqualGUID(dev, &IID_IDirect3DRampDevice);
    const struct d3d_driver *drv = ramp && ver == 3 ? &sw_ramp : drv_find(dev, ver);
    if (!drv) {
        if (ramp || IsEqualGUID(dev, &IID_IDirect3DRefDevice) || IsEqualGUID(dev, &IID_IDirect3DNullDevice))
            return D3D_OK;              /* none */
        return !have_hal() && (IsEqualGUID(dev, &IID_IDirect3DHALDevice) ||
                               (ver == 7 && IsEqualGUID(dev, &IID_IDirect3DTnLHalDevice)))
               ? DDERR_NOZBUFFERHW : DDERR_INVALIDPARAMS;
    }
    if (drv->display && hal_depth_formats(cb, ctx))
        return D3D_OK;
    /* 16 bits, and 24 bits with a stencil of 8: what SE lists. The
     * rasterizer has 15 + 1, 24 and 32 bits too, for those who just make
     * such a buffer. */
    static const struct { BYTE bits, sbits; DWORD z, s; } fmt[2] = {
        { 16, 0, 0xFFFF, 0 }, { 32, 8, 0xFFFFFF00, 0xFF },
    };
    for (int i = 0; i < 2; i++) {
        if (drv->display ? i || !(drv->caps.dwDeviceZBufferBitDepth & DDBD_16) : i && ramp)
            continue;
        DDPIXELFORMAT f;
        memset(&f, 0, sizeof f);
        f.dwSize = sizeof f;
        f.dwFlags = DDPF_ZBUFFER | (fmt[i].sbits ? DDPF_STENCILBUFFER : 0);
        f.dwZBufferBitDepth = fmt[i].bits;
        f.dwStencilBitDepth = fmt[i].sbits;
        f.dwZBitMask = fmt[i].z;
        f.dwStencilBitMask = fmt[i].s;
        if (cb(&f, ctx) != D3DENUMRET_OK)
            break;
    }
    return D3D_OK;
}

static HRESULT WINAPI d3d_EvictManagedTextures(void *This)
{
    const struct d3d_driver *l[4];
    int n = list_devices(7, l);
    for (int i = 0; i < n; i++)
        if (l[i]->EvictManaged)
            l[i]->EvictManaged();
    return D3D_OK;
}

/* --------------------------------------------------------------- tables */

#define COMMON .QueryInterface = (void *)d3d_QueryInterface, .AddRef = (void *)d3d_AddRef, .Release = (void *)d3d_Release
#define IN_1_2_3 .EnumDevices = (void *)d3d_EnumDevices, .CreateLight = (void *)d3d_CreateLight, \
    .CreateMaterial = (void *)d3d_CreateMaterial, .CreateViewport = (void *)d3d_CreateViewport, \
    .FindDevice = (void *)d3d_FindDevice
#define IN_3_7 .EnumZBufferFormats = (void *)d3d_EnumZBufferFormats, .EvictManagedTextures = (void *)d3d_EvictManagedTextures

const IDirect3DVtbl d3d1_vt = { COMMON, IN_1_2_3, .Initialize = (void *)d3d_Initialize };
const IDirect3D2Vtbl d3d2_vt = { COMMON, IN_1_2_3, .CreateDevice = d3d2_CreateDevice };
const IDirect3D3Vtbl d3d3_vt = {
    COMMON, IN_1_2_3, IN_3_7, .CreateDevice = (void *)d3d_CreateDevice, .CreateVertexBuffer = (void *)d3d_CreateVertexBuffer,
};
const IDirect3D7Vtbl d3d7_vt = {
    COMMON, IN_3_7, .EnumDevices = d3d7_EnumDevices, .CreateDevice = d3d7_CreateDevice,
    .CreateVertexBuffer = d3d7_CreateVertexBuffer,
};
