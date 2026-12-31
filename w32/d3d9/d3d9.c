/* D3D9.DLL for win98rw: Direct3DCreate9 and IDirect3D9 (adapters, modes,
 * formats, caps), the D3DPERF markers D3DX9 imports. One adapter, the
 * display; one device type, HAL, which is D3DIM's device (the software
 * rasterizer, or a chip driver once one plugs in).
 * W98RW_D3DTRACE=1 logs failed calls on the debug console.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define INITGUID
#include "d3d9i.h"
#include "../d3dc/adapter.h"

/* Enumeration reports only the native format, even when Present can
 * convert a different back buffer. Index in DirectDraw order on first use. */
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
    if (g && g->count <= 0) {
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

static HRESULT WINAPI d_CheckDeviceType(IDirect3D9 *This, UINT a, D3DDEVTYPE t, D3DFORMAT disp, D3DFORMAT back,
                                        WINBOOL windowed)
{
    if (back == D3DFMT_UNKNOWN && windowed)
        back = disp;
    return check_device_type(a, t, disp, back, windowed);
}

static HRESULT WINAPI d_CheckDeviceFormat(IDirect3D9 *This, UINT a, D3DDEVTYPE t, D3DFORMAT disp, DWORD usage,
                                          D3DRESOURCETYPE rt, D3DFORMAT fmt)
{
    if (a)
        return D3DERR_INVALIDCALL;
    if (bad_device_type(t) || disp == D3DFMT_UNKNOWN || rt == D3DRTYPE_VERTEXBUFFER || rt == D3DRTYPE_INDEXBUFFER)
        return D3DERR_INVALIDCALL;
    if (t != D3DDEVTYPE_HAL || !adapter_fmt(disp))
        return D3DERR_NOTAVAILABLE;
    if (usage & (D3DUSAGE_QUERY_SRGBREAD | D3DUSAGE_QUERY_SRGBWRITE | D3DUSAGE_QUERY_VERTEXTEXTURE |
                 D3DUSAGE_QUERY_LEGACYBUMPMAP | D3DUSAGE_DMAP))
        return D3DERR_NOTAVAILABLE;
    HRESULT hr = check_format(usage, rt, fmt);
    if (hr == D3D_OK && (usage & D3DUSAGE_AUTOGENMIPMAP) &&
        (rt == D3DRTYPE_TEXTURE || rt == D3DRTYPE_CUBETEXTURE) && !(fmt_find(fmt)->flags & FI_TARGET))
        return D3DOK_NOAUTOGEN;
    return hr;
}

static HRESULT WINAPI d_CheckDeviceMultiSampleType(IDirect3D9 *This, UINT a, D3DDEVTYPE t, D3DFORMAT f, WINBOOL w,
                                                   D3DMULTISAMPLE_TYPE ms, DWORD *quality)
{
    if (a || bad_device_type(t) || f == D3DFMT_UNKNOWN)
        return D3DERR_INVALIDCALL;
    if (t != D3DDEVTYPE_HAL)
        return D3DERR_NOTAVAILABLE;
    /* SE writes the quality count before checking the sample type. */
    if (quality)
        *quality = 1;
    if ((UINT)ms > D3DMULTISAMPLE_16_SAMPLES)
        return D3DERR_INVALIDCALL;
    return ms == D3DMULTISAMPLE_NONE ? D3D_OK : D3DERR_NOTAVAILABLE;
}

static HRESULT WINAPI d_CheckDeviceFormatConversion(IDirect3D9 *This, UINT a, D3DDEVTYPE t, D3DFORMAT src,
                                                    D3DFORMAT dst)
{
    if (a)
        return D3DERR_INVALIDCALL;
    if (bad_device_type(t))
        return D3DERR_INVALIDDEVICE;
    /* Presentation conversion, not the set of formats StretchRect can blit. */
    if (display_for_back(src) != display_for_back(dst))
        return D3DERR_NOTAVAILABLE;
    const struct fmt_info *s = fmt_find(src), *d = fmt_find(dst);
    if (t != D3DDEVTYPE_HAL || !s || !d || !(d->flags & FI_TARGET) || (s->flags & FI_DEPTH) || src == D3DFMT_P8)
        return D3DERR_NOTAVAILABLE;
    return D3D_OK;
}

const IDirect3D9Vtbl d3d_vt = {
    d_QueryInterface, d_AddRef, d_Release, d_RegisterSoftwareDevice, d_GetAdapterCount, d_GetAdapterIdentifier,
    d_GetAdapterModeCount, d_EnumAdapterModes, d_GetAdapterDisplayMode, d_CheckDeviceType, d_CheckDeviceFormat,
    d_CheckDeviceMultiSampleType, d_CheckDepthStencilMatch, d_CheckDeviceFormatConversion, d_GetDeviceCaps,
    d_GetAdapterMonitor, d_CreateDevice,
};

EXPORT IDirect3D9 *WINAPI Direct3DCreate9(UINT sdk)
{
    return new_d3d(sdk);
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
