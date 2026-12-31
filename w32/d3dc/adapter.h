/* IDirect3D8/9 (adapters, modes, formats, caps): the methods the two
 * front ends share. Included by d3d8.c and d3d9.c, which hold the rest
 * and the vtables. One adapter, the display; one device type, HAL, which
 * is D3DIM's device (the software rasterizer, or a chip driver once one
 * plugs in).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef D3DC_ADAPTER_H
#define D3DC_ADAPTER_H

static int display_fmt(DWORD f);    /* each version accepts different display formats */

#define D3D(i) ((struct d3d *)(i))

static HRESULT WINAPI d_QueryInterface(D3DIface *This, REFIID riid, void **out)
{
    return QUERY(&DX(IID_IDirect3D));
}

static ULONG WINAPI d_AddRef(D3DIface *This) { return (ULONG)InterlockedIncrement(&D3D(This)->ref); }

static ULONG WINAPI d_Release(D3DIface *This)
{
    LONG r = InterlockedDecrement(&D3D(This)->ref);
    if (!r)
        mem_free(This);
    return (ULONG)r;
}

static D3DIface *new_d3d(UINT sdk)
{
    struct d3d *d = mem_alloc(sizeof *d);
    if (!d)
        return NULL;
    d->iface.lpVtbl = (DX_VTBL(IDirect3D) *)&d3d_vt;
    d->ref = 1;
    DCTRACE("Direct3DCreate(%u)\n", sdk);
    return &d->iface;
}

static HRESULT WINAPI d_RegisterSoftwareDevice(D3DIface *This, void *init) { return D3D_OK; }
static UINT WINAPI d_GetAdapterCount(D3DIface *This) { return 1; }
static HMONITOR WINAPI d_GetAdapterMonitor(D3DIface *This, UINT a) { return a ? NULL : (HMONITOR)0x12340042; }

static HRESULT WINAPI d_GetAdapterIdentifier(D3DIface *This, UINT a, DWORD flags, DX(D3DADAPTER_IDENTIFIER) *id)
{
    if (a || !id)
        return D3DERR_INVALIDCALL;
    memset(id, 0, sizeof *id);
    struct be_caps c;
    int hal = be_get_caps(&c) && c.hal;
    strncpy_(id->Driver, "w98rwd3d.drv", sizeof id->Driver);
    strncpy_(id->Description, hal ? "win98rw Direct3D (hardware driver)" : "win98rw Direct3D (software rasterizer)",
             sizeof id->Description);
#if D3D_VER == 9
    strncpy_(id->DeviceName, "\\\\.\\DISPLAY1", sizeof id->DeviceName);
#endif
    id->DriverVersion.u.HighPart = 0x00040009;      /* 4.09 */
    id->DriverVersion.u.LowPart = 0x00000904;
    /* a GUID made from the description, the same on every run */
    id->DeviceIdentifier.Data1 = 0x77393872;        /* "w98r" */
    id->DeviceIdentifier.Data2 = 0x7764;
    id->DeviceIdentifier.Data3 = (WORD)(0x3000 | D3D_VER << 8 | hal);
    return D3D_OK;
}

/* ------------------------------------------------------ modes and formats */

#define MAX_MODES 256
static struct be_mode modes[MAX_MODES];

static UINT load_modes(void)
{
    static int count;
    if (!count) {
        int n = be_modes(modes, MAX_MODES);
        /* SE omits 24-bit modes even when the desktop driver lists them. */
        for (int i = 0; i < n; i++)
            if (display_fmt(modes[i].fmt))
                modes[count++] = modes[i];
    }
    return (UINT)count;
}

/* A mode's 16-bit format says little: SetDisplayMode takes a depth, and
 * the back end converts to the format the screen has. So a mode of either
 * serves both, as Microsoft documents for EnumAdapterModes. */
static int mode_serves(const struct be_mode *m, DWORD f)
{
    return m->fmt == f || ((f == D3DFMT_R5G6B5 || f == D3DFMT_X1R5G5B5) &&
                           (m->fmt == D3DFMT_R5G6B5 || m->fmt == D3DFMT_X1R5G5B5));
}

/* a full-screen device of this display format can be created */
static int full_screen_fmt(DWORD f)
{
    if (!display_fmt(f))
        return 0;
    for (UINT i = 0, n = load_modes(); i < n; i++)
        if (mode_serves(&modes[i], f))
            return 1;
    return 0;
}

static DWORD display_for_back(DWORD back)
{
    if (back == D3DFMT_A8R8G8B8)
        return D3DFMT_X8R8G8B8;
    if (back == D3DFMT_A1R5G5B5)
        return D3DFMT_X1R5G5B5;
    return back;
}

/* the mode a full-screen device asks for exists */
int mode_exists(const D3DPRESENT_PARAMETERS *pp)
{
    DWORD f = display_for_back(pp->BackBufferFormat);
    for (UINT i = 0, n = load_modes(); i < n; i++)
        if (modes[i].w == pp->BackBufferWidth && modes[i].h == pp->BackBufferHeight && mode_serves(&modes[i], f))
            return 1;
    return 0;
}

/* a device of this display format can be created, full screen or in a window */
static int adapter_fmt(DWORD f)
{
    struct be_mode m;
    return full_screen_fmt(f) || (display_fmt(f) && be_desktop(&m) && m.fmt == f);
}

static HRESULT copy_mode(D3DDISPLAYMODE *out, const struct be_mode *m)
{
    out->Width = m->w;
    out->Height = m->h;
    out->RefreshRate = m->refresh;
    out->Format = m->fmt ? (D3DFORMAT)m->fmt : D3DFMT_P8;
    return D3D_OK;
}

static HRESULT WINAPI d_GetAdapterDisplayMode(D3DIface *This, UINT a, D3DDISPLAYMODE *out)
{
    struct be_mode m;
    if (a || !out)
        return D3DERR_INVALIDCALL;
    if (!be_desktop(&m))
        return D3DERR_NOTAVAILABLE;
    return copy_mode(out, &m);
}

static int back_ok(DWORD disp, DWORD back)
{
    return back == disp || display_for_back(back) == disp;
}

/* The retail Win9x D3D9 runtime recognises HAL, REF and SW.
 * Unsupported devices and invalid device numbers have different errors. */
static int bad_device_type(D3DDEVTYPE t)
{
    return D3D_VER == 9 && t != D3DDEVTYPE_HAL && t != D3DDEVTYPE_REF && t != D3DDEVTYPE_SW;
}

static HRESULT check_device_type(UINT a, D3DDEVTYPE t, D3DFORMAT disp, D3DFORMAT back, WINBOOL windowed)
{
    if (a || bad_device_type(t))
        return D3DERR_INVALIDCALL;
    struct be_caps c;
    if (t != D3DDEVTYPE_HAL || !be_get_caps(&c) || !display_fmt(disp) || !back_ok(disp, back))
        return D3DERR_NOTAVAILABLE;
    /* This asks about a possible desktop. Only CreateDevice requires
     * the current desktop to have that format. */
    if (!(windowed ? adapter_fmt(disp) : full_screen_fmt(disp)))
        return D3DERR_NOTAVAILABLE;
    return D3D_OK;
}

int depth_ok(DWORD fmt)
{
    const struct fmt_info *f = fmt_find(fmt);
    struct be_caps c;
    if (!f || !(f->flags & FI_DEPTH))
        return 0;
    return !f->stencil || (be_get_caps(&c) && c.stencil_caps);
}

/* Our rasterizer has them. A video card's come later: they need its own
 * memory (docs/directx/d3d8.md). */
int cubes_drawn(void)
{
    struct be_caps c;
    return be_get_caps(&c) && !c.hal;
}

/* CheckDeviceFormat for a surface or a texture */
static HRESULT check_format(DWORD usage, D3DRESOURCETYPE rt, D3DFORMAT fmt)
{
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
    case D3DRTYPE_CUBETEXTURE:
        if (!cubes_drawn())
            return D3DERR_NOTAVAILABLE;
        /* fall through */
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

static HRESULT WINAPI d_CheckDepthStencilMatch(D3DIface *This, UINT a, D3DDEVTYPE t, D3DFORMAT disp, D3DFORMAT rt,
                                               D3DFORMAT ds)
{
    if (a || bad_device_type(t))
        return D3DERR_INVALIDCALL;
    const struct fmt_info *r = fmt_find(rt);
    if (t != D3DDEVTYPE_HAL || !adapter_fmt(disp) || !r || !(r->flags & FI_TARGET) || !depth_ok(ds))
        return D3DERR_NOTAVAILABLE;
    return D3D_OK;
}

/* the caps of our one device, honest: no hardware vertex processing, no
 * pixel shaders, vertex shaders 1.1 (Direct3D 8) or 2.0 in software */
int get_caps(DX(D3DCAPS) *o)
{
    struct be_caps c;
    if (!be_get_caps(&c))
        return 0;
    memset(o, 0, sizeof *o);
    o->DeviceType = D3DDEVTYPE_HAL;
    o->Caps = D3DCAPS_READ_SCANLINE;
    o->Caps2 = D3DCAPS2_FULLSCREENGAMMA | D3DCAPS2_DYNAMICTEXTURES;
    o->PresentationIntervals = D3DPRESENT_INTERVAL_ONE | D3DPRESENT_INTERVAL_IMMEDIATE;
    o->DevCaps = c.dev_caps & ~(DWORD)(D3DDEVCAPS_HWTRANSFORMANDLIGHT);
    o->PrimitiveMiscCaps = c.misc & (D3DPMISCCAPS_MASKZ | D3DPMISCCAPS_LINEPATTERNREP | D3DPMISCCAPS_CULLNONE |
                                     D3DPMISCCAPS_CULLCW | D3DPMISCCAPS_CULLCCW);
    o->RasterCaps = c.raster & (D3DPRASTERCAPS_DITHER | D3DPRASTERCAPS_ZTEST | D3DPRASTERCAPS_FOGVERTEX |
                                D3DPRASTERCAPS_FOGTABLE | D3DPRASTERCAPS_MIPMAPLODBIAS |
                                D3DPRASTERCAPS_ZBUFFERLESSHSR | D3DPRASTERCAPS_FOGRANGE | D3DPRASTERCAPS_ANISOTROPY |
                                D3DPRASTERCAPS_WBUFFER | D3DPRASTERCAPS_WFOG | D3DPRASTERCAPS_ZFOG);
    o->ZCmpCaps = c.zcmp;
    o->SrcBlendCaps = c.src;
    o->DestBlendCaps = c.dst;
    o->AlphaCmpCaps = c.acmp;
    o->ShadeCaps = c.shade;
    o->TextureCaps = (c.tex & (D3DPTEXTURECAPS_PERSPECTIVE | D3DPTEXTURECAPS_POW2 | D3DPTEXTURECAPS_ALPHA |
                               D3DPTEXTURECAPS_SQUAREONLY | D3DPTEXTURECAPS_TEXREPEATNOTSCALEDBYSIZE |
                               D3DPTEXTURECAPS_NONPOW2CONDITIONAL | D3DPTEXTURECAPS_PROJECTED)) |
                     D3DPTEXTURECAPS_MIPMAP;
    if (!c.hal)                         /* DirectDraw takes no other sizes */
        o->TextureCaps |= D3DPTEXTURECAPS_CUBEMAP | D3DPTEXTURECAPS_CUBEMAP_POW2 | D3DPTEXTURECAPS_MIPCUBEMAP;
#if D3D_VER == 8
    /* As on SE the volume storage restriction is independent of 2D. */
    o->TextureCaps |= D3DPTEXTURECAPS_VOLUMEMAP_POW2;
#endif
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
#if D3D_VER == 8
    o->Caps2 |= D3DCAPS2_CANRENDERWINDOWED;
    o->RasterCaps |= c.raster & (D3DPRASTERCAPS_PAT | D3DPRASTERCAPS_ANTIALIASEDGES | D3DPRASTERCAPS_ZBIAS);
    o->TextureFilterCaps = c.filter & 0x07FF0700;
    if (!c.hal)
        o->CubeTextureFilterCaps = o->TextureFilterCaps;
    o->StencilCaps = c.stencil_caps;
    o->VertexShaderVersion = D3DVS_VERSION(1, 1);
    o->MaxVertexShaderConst = 96;
#else
    o->Caps2 |= D3DCAPS2_CANAUTOGENMIPMAP;
    o->Caps3 = D3DCAPS3_COPY_TO_VIDMEM | D3DCAPS3_COPY_TO_SYSTEMMEM;
    if (c.raster & 0x4000)              /* DX7 ZBIAS: DEPTHBIAS goes to it */
        o->RasterCaps |= D3DPRASTERCAPS_DEPTHBIAS;
    o->TextureFilterCaps = c.filter & 0x07030700;
    if (!c.hal)
        o->CubeTextureFilterCaps = o->TextureFilterCaps;
    o->StencilCaps = c.stencil_caps & 0xFF;
    o->VertexShaderVersion = D3DVS_VERSION(2, 0);
    o->MaxVertexShaderConst = VS_CONSTS;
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
#endif
    return 1;
}

static HRESULT WINAPI d_GetDeviceCaps(D3DIface *This, UINT a, D3DDEVTYPE t, DX(D3DCAPS) *c)
{
    if (a || !c)
        return D3DERR_INVALIDCALL;
    if (bad_device_type(t))
        return D3DERR_INVALIDDEVICE;
    if (t != D3DDEVTYPE_HAL)
        return D3DERR_NOTAVAILABLE;
    return get_caps(c) ? D3D_OK : D3DERR_NOTAVAILABLE;
}

/* ----------------------------------------------------------- CreateDevice */

static HRESULT check_vertex_processing(DWORD flags)
{
    DWORD vp = flags & (D3DCREATE_SOFTWARE_VERTEXPROCESSING | D3DCREATE_HARDWARE_VERTEXPROCESSING |
                        D3DCREATE_MIXED_VERTEXPROCESSING);
    if (vp != D3DCREATE_SOFTWARE_VERTEXPROCESSING && vp != D3DCREATE_HARDWARE_VERTEXPROCESSING &&
        vp != D3DCREATE_MIXED_VERTEXPROCESSING)
        return D3DERR_INVALIDCALL;
    if (vp != D3DCREATE_SOFTWARE_VERTEXPROCESSING) {
        struct be_caps c;
        if (!be_get_caps(&c) || !(c.dev_caps & D3DDEVCAPS_HWTRANSFORMANDLIGHT)) {
            DCTRACE("CreateDevice: no hardware vertex processing (flags %x)\n", (unsigned)flags);
            return D3DERR_INVALIDCALL;
        }
    }
    return D3D_OK;
}

#if D3D_VER == 8
#define LAST_SWAPEFFECT D3DSWAPEFFECT_COPY_VSYNC
#define PP_INTERVAL FullScreen_PresentationInterval
#else
#define LAST_SWAPEFFECT D3DSWAPEFFECT_COPY
#define PP_INTERVAL PresentationInterval
#endif

HRESULT pp_to_params(D3DPRESENT_PARAMETERS *pp, HWND focus, DWORD flags, struct be_params *p)
{
    memset(p, 0, sizeof *p);
    p->focus = focus;
    p->hwnd = pp->hDeviceWindow ? pp->hDeviceWindow : focus;
    p->windowed = pp->Windowed != 0;
    if (!p->hwnd)
        return D3DERR_INVALIDCALL;
    if (pp->BackBufferCount > 3 || pp->MultiSampleType != D3DMULTISAMPLE_NONE ||
        pp->SwapEffect < D3DSWAPEFFECT_DISCARD || pp->SwapEffect > LAST_SWAPEFFECT ||
        (pp->SwapEffect >= D3DSWAPEFFECT_COPY && pp->BackBufferCount > 1))
        return D3DERR_INVALIDCALL;
    DWORD iv = pp->PP_INTERVAL;
    if (!pp->Windowed && iv != D3DPRESENT_INTERVAL_IMMEDIATE && (iv > D3DPRESENT_INTERVAL_FOUR || (iv & (iv - 1))))
        return D3DERR_INVALIDCALL;
    if (p->windowed) {
        struct be_mode m;
        if (!be_desktop(&m))
            return D3DERR_NOTAVAILABLE;
        RECT r = { 0 };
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
        p->window_fmt = pp->BackBufferFormat == D3DFMT_A8R8G8B8 ? D3DFMT_A8R8G8B8 : m.fmt;
    } else {
        if (!pp->BackBufferWidth || !pp->BackBufferHeight)
            return D3DERR_INVALIDCALL;
        DWORD disp = display_for_back(pp->BackBufferFormat);
        if (D3D_VER == 8 && disp == D3DFMT_R8G8B8)
            return D3DERR_NOTAVAILABLE;
        if (!display_fmt(disp))
            return D3DERR_INVALIDCALL;
        p->fmt = disp;
        p->window_fmt = 0;
        p->refresh = pp->FullScreen_RefreshRateInHz;
    }
    if (!pp->BackBufferCount)
        pp->BackBufferCount = 1;
    p->w = pp->BackBufferWidth;
    p->h = pp->BackBufferHeight;
    p->backbuffers = (int)pp->BackBufferCount;
    p->lockable = (pp->Flags & D3DPRESENTFLAG_LOCKABLE_BACKBUFFER) != 0;
    p->multithread = (flags & D3DCREATE_MULTITHREADED) != 0;
    p->fpu_preserve = (flags & D3DCREATE_FPU_PRESERVE) != 0;
    p->copy = pp->SwapEffect >= D3DSWAPEFFECT_COPY;
    p->novsync = pp->PP_INTERVAL == D3DPRESENT_INTERVAL_IMMEDIATE;
    if (pp->EnableAutoDepthStencil) {
        if (!depth_ok(pp->AutoDepthStencilFormat))
            return D3DERR_INVALIDCALL;
        p->zfmt = pp->AutoDepthStencilFormat;
    }
    return D3D_OK;
}

static HRESULT WINAPI d_CreateDevice(D3DIface *This, UINT a, D3DDEVTYPE t, HWND focus, DWORD flags,
                                     D3DPRESENT_PARAMETERS *pp, DeviceIface **out)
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
    hr = dev_create(D3D(This), focus, flags, pp, out);
    if (FAILED(hr))
        DCTRACE("CreateDevice %ux%u format %u flags %x failed (%x)\n", (unsigned)pp->BackBufferWidth,
                (unsigned)pp->BackBufferHeight, (unsigned)pp->BackBufferFormat, (unsigned)flags, (unsigned)hr);
    return hr;
}

#endif
