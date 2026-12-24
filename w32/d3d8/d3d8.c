/* D3D8.DLL for win98rw: Direct3DCreate8 and IDirect3D8 (adapters, modes,
 * formats, caps). One adapter, the display; one device type, HAL, which
 * is D3DIM's device (the software rasterizer, or a chip driver once one
 * plugs in). W98RW_D3DTRACE=1 logs on the debug console.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define INITGUID
#include "d3d8i.h"
#include "../d3dc/adapter.h"

static UINT WINAPI d_GetAdapterModeCount(IDirect3D8 *This, UINT a)
{
    return a ? 0 : load_modes();
}

static HRESULT WINAPI d_EnumAdapterModes(IDirect3D8 *This, UINT a, UINT m, D3DDISPLAYMODE *out)
{
    if (a || !out || m >= load_modes())
        return D3DERR_INVALIDCALL;
    return copy_mode(out, &modes[m]);
}

static int display_fmt(DWORD f)
{
    const struct fmt_info *i = fmt_find(f);
    return i && (i->flags & FI_DISPLAY);
}

static HRESULT WINAPI d_CheckDeviceType(IDirect3D8 *This, UINT a, D3DDEVTYPE t, D3DFORMAT disp, D3DFORMAT back,
                                        WINBOOL windowed)
{
    return check_device_type(a, t, disp, back, windowed);
}

static HRESULT WINAPI d_CheckDeviceFormat(IDirect3D8 *This, UINT a, D3DDEVTYPE t, D3DFORMAT disp, DWORD usage,
                                          D3DRESOURCETYPE rt, D3DFORMAT fmt)
{
    if (a)
        return D3DERR_INVALIDCALL;
    if (t != D3DDEVTYPE_HAL || !adapter_fmt(disp))
        return D3DERR_NOTAVAILABLE;
    return check_format(usage, rt, fmt);
}

static HRESULT WINAPI d_CheckDeviceMultiSampleType(IDirect3D8 *This, UINT a, D3DDEVTYPE t, D3DFORMAT f, WINBOOL w,
                                                   D3DMULTISAMPLE_TYPE ms)
{
    if (a)
        return D3DERR_INVALIDCALL;
    return ms == D3DMULTISAMPLE_NONE ? D3D_OK : D3DERR_NOTAVAILABLE;
}

const IDirect3D8Vtbl d3d_vt = {
    d_QueryInterface, d_AddRef, d_Release, d_RegisterSoftwareDevice, d_GetAdapterCount, d_GetAdapterIdentifier,
    d_GetAdapterModeCount, d_EnumAdapterModes, d_GetAdapterDisplayMode, d_CheckDeviceType, d_CheckDeviceFormat,
    d_CheckDeviceMultiSampleType, d_CheckDepthStencilMatch, d_GetDeviceCaps, d_GetAdapterMonitor, d_CreateDevice,
};

EXPORT IDirect3D8 *WINAPI Direct3DCreate8(UINT sdk)
{
    return new_d3d(sdk);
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
