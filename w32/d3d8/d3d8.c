/* D3D8.DLL for win98rw: Direct3DCreate8 and IDirect3D8 (adapters, modes,
 * formats, caps). One adapter, the display; one device type, HAL, which
 * is D3DIM's device (the software rasterizer, or a chip driver once one
 * plugs in). W98RW_D3DTRACE=1 logs on the debug console.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define INITGUID
#include "d3d8i.h"

#define D3D8(i) ((struct d3d8 *)(i))

static HRESULT WINAPI d_QueryInterface(IDirect3D8 *This, REFIID riid, void **out)
{
    if (!out)
        return E_POINTER;
    if (IsEqualGUID(riid, &IID_IUnknown) || IsEqualGUID(riid, &IID_IDirect3D8)) {
        *out = This;
        IDirect3D8_AddRef(This);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI d_AddRef(IDirect3D8 *This) { return (ULONG)InterlockedIncrement(&D3D8(This)->ref); }

static ULONG WINAPI d_Release(IDirect3D8 *This)
{
    LONG r = InterlockedDecrement(&D3D8(This)->ref);
    if (!r)
        mem_free(This);
    return (ULONG)r;
}

static HRESULT WINAPI d_RegisterSoftwareDevice(IDirect3D8 *This, void *init) { return D3D_OK; }
static UINT WINAPI d_GetAdapterCount(IDirect3D8 *This) { return 1; }

static HRESULT WINAPI d_GetAdapterIdentifier(IDirect3D8 *This, UINT a, DWORD flags, D3DADAPTER_IDENTIFIER8 *id)
{
    if (a || !id)
        return D3DERR_INVALIDCALL;
    memset(id, 0, sizeof *id);
    struct be_caps c;
    int hal = be_get_caps(&c) && c.hal;
    strncpy_(id->Driver, "w98rwd3d.drv", sizeof id->Driver);
    strncpy_(id->Description, hal ? "win98rw Direct3D (hardware driver)" : "win98rw Direct3D (software rasterizer)",
             sizeof id->Description);
    id->DriverVersion.u.HighPart = 0x00040009;      /* 4.09 */
    id->DriverVersion.u.LowPart = 0x00000904;
    /* a GUID made from the description, the same on every run */
    id->DeviceIdentifier.Data1 = 0x77393872;        /* "w98r" */
    id->DeviceIdentifier.Data2 = 0x7764;
    id->DeviceIdentifier.Data3 = (WORD)(0x3800 | hal);
    id->WHQLLevel = 0;
    return D3D_OK;
}

static struct be_mode modes[256];
static int nmodes = -1;

static void load_modes(void)
{
    if (nmodes < 0)
        nmodes = be_modes(modes, 256);
}

static UINT WINAPI d_GetAdapterModeCount(IDirect3D8 *This, UINT a)
{
    if (a)
        return 0;
    load_modes();
    return (UINT)nmodes;
}

static HRESULT WINAPI d_EnumAdapterModes(IDirect3D8 *This, UINT a, UINT m, D3DDISPLAYMODE *out)
{
    load_modes();
    if (a || !out || m >= (UINT)nmodes)
        return D3DERR_INVALIDCALL;
    out->Width = modes[m].w;
    out->Height = modes[m].h;
    out->RefreshRate = modes[m].refresh;
    out->Format = (D3DFORMAT)modes[m].fmt;
    return D3D_OK;
}

static HRESULT WINAPI d_GetAdapterDisplayMode(IDirect3D8 *This, UINT a, D3DDISPLAYMODE *out)
{
    struct be_mode m;
    if (a || !out)
        return D3DERR_INVALIDCALL;
    if (!be_desktop(&m))
        return D3DERR_NOTAVAILABLE;
    out->Width = m.w;
    out->Height = m.h;
    out->RefreshRate = m.refresh;
    out->Format = m.fmt ? (D3DFORMAT)m.fmt : D3DFMT_P8;
    return D3D_OK;
}

static int display_fmt(DWORD f)
{
    const struct fmt_info *i = fmt_find(f);
    return i && (i->flags & FI_DISPLAY);
}

/* back buffer formats a display format can take */
static int back_ok(DWORD disp, DWORD back)
{
    if (back == disp)
        return 1;
    return (disp == D3DFMT_X8R8G8B8 && back == D3DFMT_A8R8G8B8) ||
           (disp == D3DFMT_X1R5G5B5 && back == D3DFMT_A1R5G5B5);
}

static HRESULT WINAPI d_CheckDeviceType(IDirect3D8 *This, UINT a, D3DDEVTYPE t, D3DFORMAT disp, D3DFORMAT back,
                                        WINBOOL windowed)
{
    if (a)
        return D3DERR_INVALIDCALL;
    if (t != D3DDEVTYPE_HAL)
        return D3DERR_NOTAVAILABLE;
    struct be_caps c;
    if (!be_get_caps(&c) || !display_fmt(disp) || !back_ok(disp, back))
        return D3DERR_NOTAVAILABLE;
    if (windowed) {
        struct be_mode m;
        if (!be_desktop(&m) || m.fmt != (DWORD)disp)
            return D3DERR_NOTAVAILABLE;
    }
    return D3D_OK;
}

int depth_ok(DWORD fmt)
{
    const struct fmt_info *f = fmt_find(fmt);
    if (!f || !(f->flags & FI_DEPTH))
        return 0;
    struct be_caps c;
    if (f->stencil && (!be_get_caps(&c) || !c.stencil_caps))
        return 0;
    return fmt != D3DFMT_D15S1 || f->stencil == 1;
}

static HRESULT WINAPI d_CheckDeviceFormat(IDirect3D8 *This, UINT a, D3DDEVTYPE t, D3DFORMAT disp, DWORD usage,
                                          D3DRESOURCETYPE rt, D3DFORMAT fmt)
{
    if (a)
        return D3DERR_INVALIDCALL;
    if (t != D3DDEVTYPE_HAL || !display_fmt(disp))
        return D3DERR_NOTAVAILABLE;
    const struct fmt_info *f = fmt_find(fmt);
    if (!f)
        return D3DERR_NOTAVAILABLE;
    if (usage & D3DUSAGE_DEPTHSTENCIL)
        return rt == D3DRTYPE_SURFACE && depth_ok(fmt) ? D3D_OK : D3DERR_NOTAVAILABLE;
    switch (rt) {
    case D3DRTYPE_SURFACE:
        if (usage & D3DUSAGE_RENDERTARGET)
            return f->flags & FI_TARGET ? D3D_OK : D3DERR_NOTAVAILABLE;
        return f->flags & (FI_TEXTURE | FI_TARGET) ? D3D_OK : D3DERR_NOTAVAILABLE;
    case D3DRTYPE_TEXTURE:
        if (fmt == D3DFMT_P8)
            return D3DERR_NOTAVAILABLE;
        if ((usage & D3DUSAGE_RENDERTARGET) && !(f->flags & FI_TARGET))
            return D3DERR_NOTAVAILABLE;
        return f->flags & FI_TEXTURE ? D3D_OK : D3DERR_NOTAVAILABLE;
    default:
        return D3DERR_NOTAVAILABLE;
    }
}

static HRESULT WINAPI d_CheckDeviceMultiSampleType(IDirect3D8 *This, UINT a, D3DDEVTYPE t, D3DFORMAT f, WINBOOL w,
                                                   D3DMULTISAMPLE_TYPE ms)
{
    if (a)
        return D3DERR_INVALIDCALL;
    return ms == D3DMULTISAMPLE_NONE ? D3D_OK : D3DERR_NOTAVAILABLE;
}

static HRESULT WINAPI d_CheckDepthStencilMatch(IDirect3D8 *This, UINT a, D3DDEVTYPE t, D3DFORMAT disp, D3DFORMAT rt,
                                               D3DFORMAT ds)
{
    if (a)
        return D3DERR_INVALIDCALL;
    const struct fmt_info *r = fmt_find(rt);
    if (t != D3DDEVTYPE_HAL || !r || !(r->flags & FI_TARGET) || !depth_ok(ds))
        return D3DERR_NOTAVAILABLE;
    return D3D_OK;
}

/* the caps of our one device, honest: no hardware vertex processing, no
 * pixel shaders, vertex shaders 1.1 in software */
int caps8(D3DCAPS8 *o)
{
    struct be_caps c;
    if (!be_get_caps(&c))
        return 0;
    memset(o, 0, sizeof *o);
    o->DeviceType = D3DDEVTYPE_HAL;
    o->Caps = D3DCAPS_READ_SCANLINE;
    o->Caps2 = D3DCAPS2_FULLSCREENGAMMA | D3DCAPS2_CANRENDERWINDOWED | D3DCAPS2_DYNAMICTEXTURES;
    o->PresentationIntervals = D3DPRESENT_INTERVAL_ONE | D3DPRESENT_INTERVAL_IMMEDIATE;
    o->DevCaps = c.dev_caps & ~(DWORD)(D3DDEVCAPS_HWTRANSFORMANDLIGHT);
    o->PrimitiveMiscCaps = c.misc & (D3DPMISCCAPS_MASKZ | D3DPMISCCAPS_LINEPATTERNREP | D3DPMISCCAPS_CULLNONE |
                                     D3DPMISCCAPS_CULLCW | D3DPMISCCAPS_CULLCCW);
    o->RasterCaps = c.raster & (D3DPRASTERCAPS_DITHER | D3DPRASTERCAPS_PAT | D3DPRASTERCAPS_ZTEST |
                                D3DPRASTERCAPS_FOGVERTEX | D3DPRASTERCAPS_FOGTABLE | D3DPRASTERCAPS_ANTIALIASEDGES |
                                D3DPRASTERCAPS_MIPMAPLODBIAS | D3DPRASTERCAPS_ZBIAS | D3DPRASTERCAPS_ZBUFFERLESSHSR |
                                D3DPRASTERCAPS_FOGRANGE | D3DPRASTERCAPS_ANISOTROPY | D3DPRASTERCAPS_WBUFFER |
                                D3DPRASTERCAPS_WFOG | D3DPRASTERCAPS_ZFOG);
    o->ZCmpCaps = c.zcmp;
    o->SrcBlendCaps = c.src;
    o->DestBlendCaps = c.dst;
    o->AlphaCmpCaps = c.acmp;
    o->ShadeCaps = c.shade;
    o->TextureCaps = (c.tex & (D3DPTEXTURECAPS_PERSPECTIVE | D3DPTEXTURECAPS_POW2 | D3DPTEXTURECAPS_ALPHA |
                               D3DPTEXTURECAPS_SQUAREONLY | D3DPTEXTURECAPS_TEXREPEATNOTSCALEDBYSIZE |
                               D3DPTEXTURECAPS_NONPOW2CONDITIONAL | D3DPTEXTURECAPS_PROJECTED)) |
                     D3DPTEXTURECAPS_MIPMAP;
    o->TextureFilterCaps = c.filter & 0x07FF0700;
    o->TextureAddressCaps = c.addr & 0x3F;
    o->LineCaps = D3DLINECAPS_TEXTURE | D3DLINECAPS_ZTEST | D3DLINECAPS_BLEND | D3DLINECAPS_ALPHACMP |
                  D3DLINECAPS_FOG;
    o->MaxTextureWidth = c.max_tex_w;
    o->MaxTextureHeight = c.max_tex_h;
    o->MaxTextureRepeat = c.max_repeat;
    o->MaxTextureAspectRatio = c.max_aspect;
    o->MaxAnisotropy = c.max_aniso ? c.max_aniso : 1;
    o->MaxVertexW = 1e10f;
    o->GuardBandLeft = c.guard_l;
    o->GuardBandTop = c.guard_t;
    o->GuardBandRight = c.guard_r;
    o->GuardBandBottom = c.guard_b;
    o->ExtentsAdjust = c.extents_adjust;
    o->StencilCaps = c.stencil_caps;
    o->FVFCaps = (c.max_textures ? c.max_textures : 1) | D3DFVFCAPS_DONOTSTRIPELEMENTS;
    o->TextureOpCaps = c.texop_caps;
    o->MaxTextureBlendStages = c.max_stages;
    o->MaxSimultaneousTextures = c.max_textures;
    o->VertexProcessingCaps = c.vp_caps & (D3DVTXPCAPS_TEXGEN | D3DVTXPCAPS_MATERIALSOURCE7 |
                                           D3DVTXPCAPS_DIRECTIONALLIGHTS | D3DVTXPCAPS_POSITIONALLIGHTS |
                                           D3DVTXPCAPS_LOCALVIEWER);
    o->MaxActiveLights = c.max_lights ? c.max_lights : 8;
    o->MaxUserClipPlanes = c.max_clip_planes;
    o->MaxVertexBlendMatrices = c.max_blend_mats;
    o->MaxPointSize = 1.0f;
    o->MaxPrimitiveCount = 0xFFFF;
    o->MaxVertexIndex = 0xFFFF;
    o->MaxStreams = 16;
    o->MaxStreamStride = 255;
    o->VertexShaderVersion = D3DVS_VERSION(1, 1);
    o->MaxVertexShaderConst = 96;
    o->PixelShaderVersion = 0;
    return 1;
}

static HRESULT WINAPI d_GetDeviceCaps(IDirect3D8 *This, UINT a, D3DDEVTYPE t, D3DCAPS8 *c)
{
    if (a || !c)
        return D3DERR_INVALIDCALL;
    if (t != D3DDEVTYPE_HAL)
        return D3DERR_NOTAVAILABLE;
    return caps8(c) ? D3D_OK : D3DERR_NOTAVAILABLE;
}

static HMONITOR WINAPI d_GetAdapterMonitor(IDirect3D8 *This, UINT a)
{
    return a ? NULL : (HMONITOR)0x12340042;
}

HRESULT pp_to_params(D3DPRESENT_PARAMETERS *pp, HWND focus, DWORD flags, struct be_params *p)
{
    memset(p, 0, sizeof *p);
    p->focus = focus;
    p->hwnd = pp->hDeviceWindow ? pp->hDeviceWindow : focus;
    p->windowed = pp->Windowed != 0;
    if (!p->hwnd)
        return D3DERR_INVALIDCALL;
    if (pp->BackBufferCount > 3 || pp->MultiSampleType != D3DMULTISAMPLE_NONE ||
        pp->SwapEffect < D3DSWAPEFFECT_DISCARD || pp->SwapEffect > D3DSWAPEFFECT_COPY_VSYNC)
        return D3DERR_INVALIDCALL;
    if (p->windowed) {
        struct be_mode m;
        if (!be_desktop(&m))
            return D3DERR_NOTAVAILABLE;
        RECT r;
        GetClientRect(p->hwnd, &r);
        if (!pp->BackBufferWidth)
            pp->BackBufferWidth = r.right > 0 ? (UINT)r.right : 1;
        if (!pp->BackBufferHeight)
            pp->BackBufferHeight = r.bottom > 0 ? (UINT)r.bottom : 1;
        if (pp->BackBufferFormat == D3DFMT_UNKNOWN)
            pp->BackBufferFormat = (D3DFORMAT)m.fmt;
        if (!m.fmt || !back_ok(m.fmt, pp->BackBufferFormat))
            return D3DERR_NOTAVAILABLE;     /* an 8-bit desktop cannot take a windowed device */
        p->fmt = m.fmt;
    } else {
        if (!pp->BackBufferWidth || !pp->BackBufferHeight)
            return D3DERR_INVALIDCALL;
        DWORD disp = pp->BackBufferFormat == D3DFMT_A8R8G8B8 ? D3DFMT_X8R8G8B8
                   : pp->BackBufferFormat == D3DFMT_A1R5G5B5 ? D3DFMT_X1R5G5B5 : (DWORD)pp->BackBufferFormat;
        if (!display_fmt(disp))
            return D3DERR_INVALIDCALL;
        p->fmt = disp;
        p->refresh = pp->FullScreen_RefreshRateInHz;
    }
    if (!pp->BackBufferCount)
        pp->BackBufferCount = 1;
    p->w = pp->BackBufferWidth;
    p->h = pp->BackBufferHeight;
    p->backbuffers = (int)pp->BackBufferCount;
    p->copy = pp->SwapEffect == D3DSWAPEFFECT_COPY || pp->SwapEffect == D3DSWAPEFFECT_COPY_VSYNC;
    p->novsync = pp->FullScreen_PresentationInterval == D3DPRESENT_INTERVAL_IMMEDIATE;
    if (pp->EnableAutoDepthStencil) {
        if (!depth_ok(pp->AutoDepthStencilFormat))
            return D3DERR_INVALIDCALL;
        p->zfmt = pp->AutoDepthStencilFormat;
    }
    p->lockable = (pp->Flags & D3DPRESENTFLAG_LOCKABLE_BACKBUFFER) != 0;
    p->multithread = (flags & D3DCREATE_MULTITHREADED) != 0;
    p->fpu_preserve = (flags & D3DCREATE_FPU_PRESERVE) != 0;
    return D3D_OK;
}

static HRESULT WINAPI d_CreateDevice(IDirect3D8 *This, UINT a, D3DDEVTYPE t, HWND focus, DWORD flags,
                                     D3DPRESENT_PARAMETERS *pp, IDirect3DDevice8 **out)
{
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = NULL;
    if (a || !pp)
        return D3DERR_INVALIDCALL;
    if (t != D3DDEVTYPE_HAL)
        return D3DERR_NOTAVAILABLE;
    DWORD vp = flags & (D3DCREATE_SOFTWARE_VERTEXPROCESSING | D3DCREATE_HARDWARE_VERTEXPROCESSING |
                        D3DCREATE_MIXED_VERTEXPROCESSING);
    if (vp != D3DCREATE_SOFTWARE_VERTEXPROCESSING && vp != D3DCREATE_HARDWARE_VERTEXPROCESSING &&
        vp != D3DCREATE_MIXED_VERTEXPROCESSING)
        return D3DERR_INVALIDCALL;
    if (vp != D3DCREATE_SOFTWARE_VERTEXPROCESSING) {
        struct be_caps c;
        if (!be_get_caps(&c) || !(c.dev_caps & D3DDEVCAPS_HWTRANSFORMANDLIGHT))
            return D3DERR_INVALIDCALL;  /* no T&L on this device, as on Windows 98 */
    }
    HRESULT hr = dev8_create(D3D8(This), focus, flags, pp, out);
    if (FAILED(hr))
        DC_TRACE("d3d8: CreateDevice %ux%u format %u flags %x failed (%x)\n", (unsigned)pp->BackBufferWidth,
                 (unsigned)pp->BackBufferHeight, (unsigned)pp->BackBufferFormat, (unsigned)flags, (unsigned)hr);
    return hr;
}

const IDirect3D8Vtbl d3d8_vt = {
    d_QueryInterface, d_AddRef, d_Release, d_RegisterSoftwareDevice, d_GetAdapterCount, d_GetAdapterIdentifier,
    d_GetAdapterModeCount, d_EnumAdapterModes, d_GetAdapterDisplayMode, d_CheckDeviceType, d_CheckDeviceFormat,
    d_CheckDeviceMultiSampleType, d_CheckDepthStencilMatch, d_GetDeviceCaps, d_GetAdapterMonitor, d_CreateDevice,
};

EXPORT IDirect3D8 *WINAPI Direct3DCreate8(UINT sdk)
{
    struct d3d8 *d = mem_alloc(sizeof *d);
    if (!d)
        return NULL;
    d->iface.lpVtbl = (IDirect3D8Vtbl *)&d3d8_vt;
    d->ref = 1;
    DCTRACE("Direct3DCreate8(%u)\n", sdk);
    return &d->iface;
}

EXPORT HRESULT WINAPI ValidateVertexShader(const DWORD *code, const DWORD *decl, const D3DCAPS8 *caps, BOOL ret,
                                           char **err)
{
    struct dc_vs vs;
    memset(&vs, 0, sizeof vs);
    if (err)
        *err = NULL;
    if (!code || vs_create(&vs, code, 0xFFFE0101, NULL))
        return E_FAIL;
    vs_free(&vs);
    return S_OK;
}

EXPORT HRESULT WINAPI ValidatePixelShader(const DWORD *code, const D3DCAPS8 *caps, BOOL ret, char **err)
{
    if (err)
        *err = NULL;
    return E_FAIL;
}

EXPORT void WINAPI DebugSetMute(void) { }

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID r)
{
    if (reason == DLL_PROCESS_ATTACH) {
        char v[8];
        if (GetEnvironmentVariableA("W98RW_D3DTRACE", v, sizeof v) && v[0] == '1')
            dc_trace = 1;
    }
    return TRUE;
}
