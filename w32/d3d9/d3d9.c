/* D3D9.DLL for win98rw: Direct3DCreate9 and IDirect3D9 (adapters, modes,
 * formats, caps), the D3DPERF markers D3DX9 imports. One adapter, the
 * display; one device type, HAL, which is D3DIM's device (the software
 * rasterizer, or a chip driver once one plugs in).
 * W98RW_D3DTRACE=1 logs failed calls on the debug console.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define INITGUID
#include "d3d9i.h"
#include "../d3dc/adapter.h"

#define D3D9(i) ((struct d3d9 *)(i))

HRESULT hr9_(const char *f, HRESULT h)
{
    if (SUCCEEDED(h))
        return D3D_OK;
    DCTRACE("%s failed (%x)\n", f, (unsigned)h);
    return h;
}

static HRESULT WINAPI d_QueryInterface(IDirect3D9 *This, REFIID riid, void **out)
{
    if (!out)
        return E_POINTER;
    if (IsEqualGUID(riid, &IID_IUnknown) || IsEqualGUID(riid, &IID_IDirect3D9)) {
        *out = This;
        IDirect3D9_AddRef(This);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI d_AddRef(IDirect3D9 *This) { return (ULONG)InterlockedIncrement(&D3D9(This)->ref); }

static ULONG WINAPI d_Release(IDirect3D9 *This)
{
    LONG r = InterlockedDecrement(&D3D9(This)->ref);
    if (!r)
        mem_free(This);
    return (ULONG)r;
}

static HRESULT WINAPI d_RegisterSoftwareDevice(IDirect3D9 *This, void *init) { return D3D_OK; }
static UINT WINAPI d_GetAdapterCount(IDirect3D9 *This) { return 1; }

static HRESULT WINAPI d_GetAdapterIdentifier(IDirect3D9 *This, UINT a, DWORD flags, D3DADAPTER_IDENTIFIER9 *id)
{
    if (a || !id)
        return D3DERR_INVALIDCALL;
    memset(id, 0, sizeof *id);
    struct be_caps c;
    int hal = be_get_caps(&c) && c.hal;
    strncpy_(id->Driver, "w98rwd3d.drv", sizeof id->Driver);
    strncpy_(id->Description, hal ? "win98rw Direct3D (hardware driver)" : "win98rw Direct3D (software rasterizer)",
             sizeof id->Description);
    strncpy_(id->DeviceName, "\\\\.\\DISPLAY1", sizeof id->DeviceName);
    id->DriverVersion.u.HighPart = 0x00040009;      /* 4.09 */
    id->DriverVersion.u.LowPart = 0x00000904;
    id->DeviceIdentifier.Data1 = 0x77393872;        /* "w98r": the same on every run */
    id->DeviceIdentifier.Data2 = 0x7764;
    id->DeviceIdentifier.Data3 = (WORD)(0x3900 | hal);
    return D3D_OK;
}

/* D3D9 enumerates modes within one format. Index each format on first use
 * in the original DirectDraw order. Counts may reach 256, indices end at 255. */
struct mode_group {
    DWORD fmt;
    int count;
    BYTE index[MAX_MODES];
};
_Static_assert(MAX_MODES <= 256, "mode index must fit in a byte");

static struct mode_group *mode_group(DWORD fmt)
{
    static struct mode_group groups[] = {
        { D3DFMT_X8R8G8B8, -1, { 0 } },
        { D3DFMT_R5G6B5, -1, { 0 } },
        { D3DFMT_X1R5G5B5, -1, { 0 } },
    };
    for (UINT i = 0; i < sizeof groups / sizeof groups[0]; i++)
        if (groups[i].fmt == fmt)
            return &groups[i];
    return NULL;
}

static int display_fmt(DWORD f) { return mode_group(f) != NULL; }

static struct mode_group *modes_for_format(DWORD fmt)
{
    struct mode_group *g = mode_group(fmt);
    if (g && g->count < 0) {
        UINT n = load_modes();
        int count = 0;
        for (UINT i = 0; i < n; i++)
            if (modes[i].fmt == fmt)
                g->index[count++] = (BYTE)i;
        g->count = count;
    }
    return g;
}

static UINT WINAPI d_GetAdapterModeCount(IDirect3D9 *This, UINT a, D3DFORMAT f)
{
    struct mode_group *g = a ? NULL : modes_for_format(f);
    return g ? (UINT)g->count : 0;
}

static HRESULT WINAPI d_EnumAdapterModes(IDirect3D9 *This, UINT a, D3DFORMAT f, UINT m, D3DDISPLAYMODE *out)
{
    if (a || !out)
        return D3DERR_INVALIDCALL;
    struct mode_group *g = modes_for_format(f);
    if (!g || m >= (UINT)g->count)
        return D3DERR_INVALIDCALL;
    return copy_mode(out, &modes[g->index[m]]);
}

static HRESULT WINAPI d_GetAdapterDisplayMode(IDirect3D9 *This, UINT a, D3DDISPLAYMODE *out)
{
    return adapter_desktop(a, out);
}

static HRESULT WINAPI d_CheckDeviceType(IDirect3D9 *This, UINT a, D3DDEVTYPE t, D3DFORMAT disp, D3DFORMAT back,
                                        WINBOOL windowed)
{
    if (back == D3DFMT_UNKNOWN && windowed)
        back = disp;
    return check_device_type(a, t, disp, back, windowed);
}

int depth9_ok(DWORD fmt)
{
    const struct fmt_info *f = fmt_find(fmt);
    if (!f || !(f->flags & FI_DEPTH))
        return 0;
    struct be_caps c;
    if (f->stencil && (!be_get_caps(&c) || !c.stencil_caps))
        return 0;
    return 1;
}

static HRESULT WINAPI d_CheckDeviceFormat(IDirect3D9 *This, UINT a, D3DDEVTYPE t, D3DFORMAT disp, DWORD usage,
                                          D3DRESOURCETYPE rt, D3DFORMAT fmt)
{
    if (a)
        return D3DERR_INVALIDCALL;
    if (t != D3DDEVTYPE_HAL || !display_fmt(disp))
        return D3DERR_NOTAVAILABLE;
    if (usage & (D3DUSAGE_QUERY_SRGBREAD | D3DUSAGE_QUERY_SRGBWRITE | D3DUSAGE_QUERY_VERTEXTEXTURE |
                 D3DUSAGE_QUERY_LEGACYBUMPMAP | D3DUSAGE_DMAP))
        return D3DERR_NOTAVAILABLE;
    if (rt == D3DRTYPE_VERTEXBUFFER || rt == D3DRTYPE_INDEXBUFFER)
        return fmt == D3DFMT_VERTEXDATA || fmt == D3DFMT_INDEX16 || fmt == D3DFMT_INDEX32 ? D3D_OK
                                                                                      : D3DERR_NOTAVAILABLE;
    const struct fmt_info *f = fmt_find(fmt);
    if (!f)
        return D3DERR_NOTAVAILABLE;
    if (usage & D3DUSAGE_DEPTHSTENCIL)
        return rt == D3DRTYPE_SURFACE && depth9_ok(fmt) ? D3D_OK : D3DERR_NOTAVAILABLE;
    switch (rt) {
    case D3DRTYPE_SURFACE:
        if (usage & D3DUSAGE_RENDERTARGET)
            return f->flags & FI_TARGET ? D3D_OK : D3DERR_NOTAVAILABLE;
        return f->flags & (FI_TEXTURE | FI_TARGET) && !(f->flags & FI_DEPTH) ? D3D_OK : D3DERR_NOTAVAILABLE;
    case D3DRTYPE_TEXTURE:
        if (fmt == D3DFMT_P8 || (f->flags & FI_DEPTH))
            return D3DERR_NOTAVAILABLE;
        if ((usage & D3DUSAGE_RENDERTARGET) && !(f->flags & FI_TARGET))
            return D3DERR_NOTAVAILABLE;
        return f->flags & FI_TEXTURE ? D3D_OK : D3DERR_NOTAVAILABLE;
    default:
        return D3DERR_NOTAVAILABLE;
    }
}

static HRESULT WINAPI d_CheckDeviceMultiSampleType(IDirect3D9 *This, UINT a, D3DDEVTYPE t, D3DFORMAT f, WINBOOL w,
                                                   D3DMULTISAMPLE_TYPE ms, DWORD *quality)
{
    if (a)
        return D3DERR_INVALIDCALL;
    if (ms != D3DMULTISAMPLE_NONE)
        return D3DERR_NOTAVAILABLE;
    if (quality)
        *quality = 1;
    return D3D_OK;
}

static HRESULT WINAPI d_CheckDepthStencilMatch(IDirect3D9 *This, UINT a, D3DDEVTYPE t, D3DFORMAT disp, D3DFORMAT rt,
                                               D3DFORMAT ds)
{
    if (a)
        return D3DERR_INVALIDCALL;
    const struct fmt_info *r = fmt_find(rt);
    if (t != D3DDEVTYPE_HAL || !r || !(r->flags & FI_TARGET) || !depth9_ok(ds))
        return D3DERR_NOTAVAILABLE;
    return D3D_OK;
}

static HRESULT WINAPI d_CheckDeviceFormatConversion(IDirect3D9 *This, UINT a, D3DDEVTYPE t, D3DFORMAT src,
                                                    D3DFORMAT dst)
{
    if (a)
        return D3DERR_INVALIDCALL;
    const struct fmt_info *s = fmt_find(src), *d = fmt_find(dst);
    if (t != D3DDEVTYPE_HAL || !s || !d || !(d->flags & FI_TARGET) || (s->flags & FI_DEPTH) || src == D3DFMT_P8)
        return D3DERR_NOTAVAILABLE;
    return D3D_OK;
}

/* the caps of our one device, honest: no hardware vertex processing, no
 * pixel shaders, vertex shaders 2.0 in software */
int caps9(D3DCAPS9 *o)
{
    struct be_caps c;
    if (!be_get_caps(&c))
        return 0;
    memset(o, 0, sizeof *o);
    o->DeviceType = D3DDEVTYPE_HAL;
    o->Caps = D3DCAPS_READ_SCANLINE;
    o->Caps2 = D3DCAPS2_FULLSCREENGAMMA | D3DCAPS2_DYNAMICTEXTURES |
               D3DCAPS2_CANAUTOGENMIPMAP;
    o->Caps3 = D3DCAPS3_COPY_TO_VIDMEM | D3DCAPS3_COPY_TO_SYSTEMMEM;
    o->PresentationIntervals = D3DPRESENT_INTERVAL_ONE | D3DPRESENT_INTERVAL_IMMEDIATE;
    o->DevCaps = c.dev_caps & ~(DWORD)(D3DDEVCAPS_HWTRANSFORMANDLIGHT);
    o->PrimitiveMiscCaps = c.misc & (D3DPMISCCAPS_MASKZ | D3DPMISCCAPS_LINEPATTERNREP | D3DPMISCCAPS_CULLNONE |
                                     D3DPMISCCAPS_CULLCW | D3DPMISCCAPS_CULLCCW);
    o->RasterCaps = c.raster & (D3DPRASTERCAPS_DITHER | D3DPRASTERCAPS_ZTEST | D3DPRASTERCAPS_FOGVERTEX |
                                D3DPRASTERCAPS_FOGTABLE | D3DPRASTERCAPS_MIPMAPLODBIAS |
                                D3DPRASTERCAPS_ZBUFFERLESSHSR | D3DPRASTERCAPS_FOGRANGE | D3DPRASTERCAPS_ANISOTROPY |
                                D3DPRASTERCAPS_WBUFFER | D3DPRASTERCAPS_WFOG | D3DPRASTERCAPS_ZFOG);
    if (c.raster & 0x4000)              /* DX7 ZBIAS: DEPTHBIAS goes to it */
        o->RasterCaps |= D3DPRASTERCAPS_DEPTHBIAS;
    o->ZCmpCaps = c.zcmp;
    o->SrcBlendCaps = c.src;
    o->DestBlendCaps = c.dst;
    o->AlphaCmpCaps = c.acmp;
    o->ShadeCaps = c.shade;
    o->TextureCaps = (c.tex & (D3DPTEXTURECAPS_PERSPECTIVE | D3DPTEXTURECAPS_POW2 | D3DPTEXTURECAPS_ALPHA |
                               D3DPTEXTURECAPS_SQUAREONLY | D3DPTEXTURECAPS_TEXREPEATNOTSCALEDBYSIZE |
                               D3DPTEXTURECAPS_NONPOW2CONDITIONAL | D3DPTEXTURECAPS_PROJECTED)) |
                     D3DPTEXTURECAPS_MIPMAP;
    o->TextureFilterCaps = c.filter & 0x07030700;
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
    o->StencilCaps = c.stencil_caps & 0xFF;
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
    o->VertexShaderVersion = D3DVS_VERSION(2, 0);
    o->MaxVertexShaderConst = VS_CONSTS;
    o->PixelShaderVersion = 0;
    o->DevCaps2 = D3DDEVCAPS2_STREAMOFFSET;
    o->NumberOfAdaptersInGroup = 1;
    o->DeclTypes = D3DDTCAPS_UBYTE4 | D3DDTCAPS_UBYTE4N | D3DDTCAPS_SHORT2N | D3DDTCAPS_SHORT4N |
                   D3DDTCAPS_USHORT2N | D3DDTCAPS_USHORT4N | D3DDTCAPS_UDEC3 | D3DDTCAPS_DEC3N |
                   D3DDTCAPS_FLOAT16_2 | D3DDTCAPS_FLOAT16_4;
    o->NumSimultaneousRTs = 1;
    o->StretchRectFilterCaps = D3DPTFILTERCAPS_MINFPOINT | D3DPTFILTERCAPS_MAGFPOINT | D3DPTFILTERCAPS_MINFLINEAR |
                               D3DPTFILTERCAPS_MAGFLINEAR;
    o->VS20Caps.Caps = 0;               /* no predication */
    o->VS20Caps.DynamicFlowControlDepth = D3DVS20_MAX_DYNAMICFLOWCONTROLDEPTH;
    o->VS20Caps.NumTemps = D3DVS20_MAX_NUMTEMPS;
    o->VS20Caps.StaticFlowControlDepth = D3DVS20_MAX_STATICFLOWCONTROLDEPTH;
    o->MaxVShaderInstructionsExecuted = 65535;
    return 1;
}

static HRESULT WINAPI d_GetDeviceCaps(IDirect3D9 *This, UINT a, D3DDEVTYPE t, D3DCAPS9 *c)
{
    if (a || !c)
        return D3DERR_INVALIDCALL;
    if (t != D3DDEVTYPE_HAL)
        return D3DERR_NOTAVAILABLE;
    return caps9(c) ? D3D_OK : D3DERR_NOTAVAILABLE;
}

static HMONITOR WINAPI d_GetAdapterMonitor(IDirect3D9 *This, UINT a) { return a ? NULL : (HMONITOR)0x12340042; }

HRESULT pp9_to_params(D3DPRESENT_PARAMETERS *pp, HWND focus, DWORD flags, struct be_params *p)
{
    HRESULT hr = setup_backbuffer(pp, focus, flags, D3DSWAPEFFECT_COPY, p);
    if (FAILED(hr))
        return hr;
    p->copy = pp->SwapEffect == D3DSWAPEFFECT_COPY;
    p->novsync = pp->PresentationInterval == D3DPRESENT_INTERVAL_IMMEDIATE;
    if (pp->EnableAutoDepthStencil) {
        if (!depth9_ok(pp->AutoDepthStencilFormat))
            return D3DERR_INVALIDCALL;
        p->zfmt = pp->AutoDepthStencilFormat;
    }
    return D3D_OK;
}

static HRESULT WINAPI d_CreateDevice(IDirect3D9 *This, UINT a, D3DDEVTYPE t, HWND focus, DWORD flags,
                                     D3DPRESENT_PARAMETERS *pp, IDirect3DDevice9 **out)
{
    if (!out)
        return D3DERR_INVALIDCALL;
    *out = NULL;
    if (a || !pp)
        return D3DERR_INVALIDCALL;
    if (t != D3DDEVTYPE_HAL)
        return D3DERR_NOTAVAILABLE;
    HRESULT hr = check_vertex_processing(flags);
    if (FAILED(hr))
        return hr;
    hr = dev9_create(D3D9(This), focus, flags, pp, out);
    if (FAILED(hr))
        DCTRACE("CreateDevice %ux%u format %u flags %x failed (%x)\n", (unsigned)pp->BackBufferWidth,
                (unsigned)pp->BackBufferHeight, (unsigned)pp->BackBufferFormat, (unsigned)flags, (unsigned)hr);
    return hr;
}

const IDirect3D9Vtbl d3d9_vt = {
    d_QueryInterface, d_AddRef, d_Release, d_RegisterSoftwareDevice, d_GetAdapterCount, d_GetAdapterIdentifier,
    d_GetAdapterModeCount, d_EnumAdapterModes, d_GetAdapterDisplayMode, d_CheckDeviceType, d_CheckDeviceFormat,
    d_CheckDeviceMultiSampleType, d_CheckDepthStencilMatch, d_CheckDeviceFormatConversion, d_GetDeviceCaps,
    d_GetAdapterMonitor, d_CreateDevice,
};

EXPORT IDirect3D9 *WINAPI Direct3DCreate9(UINT sdk)
{
    struct d3d9 *d = mem_alloc(sizeof *d);
    if (!d)
        return NULL;
    d->iface.lpVtbl = (IDirect3D9Vtbl *)&d3d9_vt;
    d->ref = 1;
    DCTRACE("Direct3DCreate9(%u)\n", sdk);
    return &d->iface;
}

/* PIX markers: D3DX9 imports them; nobody listens here */
static DWORD perf_options;
static int perf_depth;
EXPORT int WINAPI D3DPERF_BeginEvent(D3DCOLOR c, const WCHAR *name) { return ++perf_depth - 1; }
EXPORT int WINAPI D3DPERF_EndEvent(void) { return perf_depth > 0 ? --perf_depth : -1; }
EXPORT DWORD WINAPI D3DPERF_GetStatus(void) { return 0; }
EXPORT WINBOOL WINAPI D3DPERF_QueryRepeatFrame(void) { return FALSE; }
EXPORT void WINAPI D3DPERF_SetMarker(D3DCOLOR c, const WCHAR *name) { }
EXPORT void WINAPI D3DPERF_SetOptions(DWORD o) { perf_options = o; }
EXPORT void WINAPI D3DPERF_SetRegion(D3DCOLOR c, const WCHAR *name) { }
EXPORT void WINAPI DebugSetMute(void) { }
EXPORT int WINAPI DebugSetLevel(void) { return 0; }

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID r)
{
    if (reason == DLL_PROCESS_ATTACH) {
        char v[8];
        if (GetEnvironmentVariableA("W98RW_D3DTRACE", v, sizeof v) && v[0] == '1')
            dc_trace = 1;
    }
    return TRUE;
}
