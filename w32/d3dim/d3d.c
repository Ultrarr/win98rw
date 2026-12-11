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
 * Emulation" for versions 1 to 3. W98RW_D3DHAL=1 also offers it as the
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

static int hal_alias(void)
{
    static int v = -1;
    if (v < 0) {
        char b[8];
        DWORD n = GetEnvironmentVariableA("W98RW_D3DHAL", b, sizeof b);
        v = n && n < sizeof b && b[0] == '1';
        if (!v) {
            HKEY k;
            if (!RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\win98rw\\Direct3D", 0, KEY_READ, &k)) {
                DWORD val = 0, sz = sizeof val, type;
                if (!RegQueryValueExA(k, "SoftwareHAL", NULL, &type, (BYTE *)&val, &sz) && type == REG_DWORD)
                    v = val != 0;
                RegCloseKey(k);
            }
        }
    }
    return v;
}

static struct d3d_driver sw_hal;

static const struct d3d_driver *hal_driver(void)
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

/* the devices each interface version lists, in order */
static int list_devices(int ver, const struct d3d_driver **out)
{
    int n = 0;
    if (ver <= 3)
        out[n++] = &sw_ramp;
    out[n++] = &sw_rgb;
    if (ver <= 3 && cpu_mmx)
        out[n++] = &sw_mmx;
    if (hal_alias())
        out[n++] = hal_driver();
    return n;
}

const struct d3d_driver *drv_find(REFCLSID guid, int ver)
{
    const struct d3d_driver *l[4];
    int n = list_devices(ver, l);
    for (int i = 0; i < n; i++)
        if (IsEqualGUID(guid, l[i]->guid))
            return l[i];
    /* the MMX device on a CPU without MMX: Windows makes it; it is the
     * same rasterizer here */
    if (ver <= 3 && IsEqualGUID(guid, &IID_IDirect3DMMXDevice))
        return &sw_mmx;
    return NULL;
}

static int is_hw(const struct d3d_driver *drv) { return (drv->caps.dwDevCaps & D3DDEVCAPS_HWRASTERIZATION) != 0; }

void caps_to_old(const struct d3d_driver *drv, D3DDEVICEDESC *d, DWORD size)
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
    if (size > sizeof f)
        size = sizeof f;
    memcpy(d, &f, size);
}

/* the "other" description of EnumDevices: for a software device the HAL
 * one is empty (no flags), and the other way round */
static void empty_desc(D3DDEVICEDESC *d, DWORD size)
{
    memset(d, 0, size);
    d->dwSize = size;
}

/* ---------------------------------------------------------- formats */

static void fmt(DDPIXELFORMAT *f, DWORD flags, DWORD bits, DWORD a, DWORD r, DWORD g, DWORD b)
{
    memset(f, 0, sizeof *f);
    f->dwSize = sizeof *f;
    f->dwFlags = flags;
    f->dwRGBBitCount = bits;
    f->dwRGBAlphaBitMask = a;
    f->dwRBitMask = r;
    f->dwGBitMask = g;
    f->dwBBitMask = b;
}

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
        DDPIXELFORMAT f;
        fmt(&f, list[i].flags, list[i].bits, list[i].a, list[i].r, list[i].g, list[i].b);
        HRESULT r;
        if (cb)
            r = cb(&f, ctx);
        else {
            DDSURFACEDESC d;
            memset(&d, 0, sizeof d);
            d.dwSize = sizeof d;
            d.dwFlags = DDSD_CAPS | DDSD_PIXELFORMAT;
            d.ddsCaps.dwCaps = DDSCAPS_TEXTURE;
            d.ddpfPixelFormat = f;
            r = cb_old(&d, ctx);
        }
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
        D3DDEVICEDESC mine, other;
        caps_to_old(l[i], &mine, size);
        empty_desc(&other, size);
        GUID g = *l[i]->guid;
        HRESULT r = is_hw(l[i]) ? cb(&g, (char *)l[i]->desc, (char *)l[i]->name, &mine, &other, ctx)
                                : cb(&g, (char *)l[i]->desc, (char *)l[i]->name, &other, &mine, ctx);
        if (r != D3DENUMRET_OK)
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
        D3DDEVICEDESC mine, other;
        caps_to_old(drv, &mine, ds);
        empty_desc(&other, ds);
        r->guid = *drv->guid;
        BYTE *p = (BYTE *)&r->ddHwDesc;
        memcpy(p, is_hw(drv) ? &mine : &other, ds);
        memcpy(p + ds, is_hw(drv) ? &other : &mine, ds);
        return D3D_OK;
    }
    return DDERR_NOTFOUND;
}

static HRESULT WINAPI d3d_CreateDevice(void *This, REFCLSID guid, void *surf, void **out, IUnknown *outer)
{
    int ver;
    struct d3d *d = d3d_from(This, &ver);
    if (!out)
        return DDERR_INVALIDPARAMS;
    *out = NULL;
    if (outer)
        return CLASS_E_NOAGGREGATION;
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
    if (!out)
        return DDERR_INVALIDPARAMS;
    *out = NULL;
    if (outer)
        return CLASS_E_NOAGGREGATION;
    return light_create(d3d_from(This, NULL), out);
}

static HRESULT WINAPI d3d_CreateMaterial(void *This, void **out, IUnknown *outer)
{
    int ver;
    struct d3d *d = d3d_from(This, &ver);
    if (!out)
        return DDERR_INVALIDPARAMS;
    *out = NULL;
    if (outer)
        return CLASS_E_NOAGGREGATION;
    return mat_create(d, ver, out);
}

static HRESULT WINAPI d3d_CreateViewport(void *This, void **out, IUnknown *outer)
{
    int ver;
    struct d3d *d = d3d_from(This, &ver);
    if (!out)
        return DDERR_INVALIDPARAMS;
    *out = NULL;
    if (outer)
        return CLASS_E_NOAGGREGATION;
    return vp_create(d, ver, out);
}

static HRESULT WINAPI d3d_CreateVertexBuffer(void *This, D3DVERTEXBUFFERDESC *desc, void **out, DWORD flags, IUnknown *outer)
{
    int ver;
    struct d3d *d = d3d_from(This, &ver);
    if (!out)
        return DDERR_INVALIDPARAMS;
    *out = NULL;
    if (outer)
        return CLASS_E_NOAGGREGATION;
    if (!desc || desc->dwSize < sizeof *desc)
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
    if (!cb)
        return DDERR_INVALIDPARAMS;
    if (!dev || !drv_find(dev, ver))
        return DDERR_INVALIDPARAMS;
    /* 16 bits; 24 bits in 32; 32 bits; with a stencil: 15 + 1, 24 + 8 */
    static const struct { BYTE bits, sbits; DWORD z, s; } fmt[5] = {
        { 16, 0, 0xFFFF, 0 }, { 32, 0, 0xFFFFFF00, 0 }, { 32, 0, 0xFFFFFFFF, 0 },
        { 16, 1, 0xFFFE, 0x0001 }, { 32, 8, 0xFFFFFF00, 0xFF },
    };
    for (int i = 0; i < 5; i++) {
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

const IDirect3DVtbl d3d1_vt = {
    .QueryInterface = (void *)d3d_QueryInterface, .AddRef = (void *)d3d_AddRef, .Release = (void *)d3d_Release,
    .Initialize = (void *)d3d_Initialize, .EnumDevices = (void *)d3d_EnumDevices,
    .CreateLight = (void *)d3d_CreateLight, .CreateMaterial = (void *)d3d_CreateMaterial,
    .CreateViewport = (void *)d3d_CreateViewport, .FindDevice = (void *)d3d_FindDevice,
};
const IDirect3D2Vtbl d3d2_vt = {
    .QueryInterface = (void *)d3d_QueryInterface, .AddRef = (void *)d3d_AddRef, .Release = (void *)d3d_Release,
    .EnumDevices = (void *)d3d_EnumDevices, .CreateLight = (void *)d3d_CreateLight,
    .CreateMaterial = (void *)d3d_CreateMaterial, .CreateViewport = (void *)d3d_CreateViewport,
    .FindDevice = (void *)d3d_FindDevice, .CreateDevice = d3d2_CreateDevice,
};
const IDirect3D3Vtbl d3d3_vt = {
    .QueryInterface = (void *)d3d_QueryInterface, .AddRef = (void *)d3d_AddRef, .Release = (void *)d3d_Release,
    .EnumDevices = (void *)d3d_EnumDevices, .CreateLight = (void *)d3d_CreateLight,
    .CreateMaterial = (void *)d3d_CreateMaterial, .CreateViewport = (void *)d3d_CreateViewport,
    .FindDevice = (void *)d3d_FindDevice, .CreateDevice = (void *)d3d_CreateDevice,
    .CreateVertexBuffer = (void *)d3d_CreateVertexBuffer, .EnumZBufferFormats = (void *)d3d_EnumZBufferFormats,
    .EvictManagedTextures = (void *)d3d_EvictManagedTextures,
};
const IDirect3D7Vtbl d3d7_vt = {
    .QueryInterface = (void *)d3d_QueryInterface, .AddRef = (void *)d3d_AddRef, .Release = (void *)d3d_Release,
    .EnumDevices = d3d7_EnumDevices, .CreateDevice = d3d7_CreateDevice,
    .CreateVertexBuffer = d3d7_CreateVertexBuffer, .EnumZBufferFormats = (void *)d3d_EnumZBufferFormats,
    .EvictManagedTextures = (void *)d3d_EvictManagedTextures,
};
