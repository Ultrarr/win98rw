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
    return i && (i->flags & FI_DISPLAY) && f != D3DFMT_R8G8B8;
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
    if (disp == D3DFMT_UNKNOWN || rt == D3DRTYPE_VERTEXBUFFER || rt == D3DRTYPE_INDEXBUFFER)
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

/* D3DX asks these before it creates a shader. The text goes to the
 * program, which frees it with HeapFree; without `ret` it is empty. */
static HRESULT validated(const char *problem, BOOL ret, char **err)
{
    if (err) {
        const char *s = ret && problem ? problem : "";
        *err = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)lstrlenA(s) + 1);
        if (*err)
            lstrcpyA(*err, s);
    }
    return problem ? E_FAIL : S_OK;
}

/* the input registers that a declaration's D3DVSD_REG tokens load */
static DWORD declared(const DWORD *t)
{
    DWORD regs = 0;
    for (int i = 0; i < 4096 && t[i] != 0xFFFFFFFF; i++)
        switch (t[i] >> 29) {
        case 2:                         /* data of a stream, or a gap in it */
            if (!(t[i] & 0x10000000))
                regs |= 1u << (t[i] & 31);
            break;
        case 4:                         /* constants */
            i += (int)((t[i] >> 25) & 15) * 4;
            break;
        case 5:                         /* an extension */
            i += (int)((t[i] >> 24) & 31);
            break;
        }
    return regs;
}

EXPORT HRESULT WINAPI ValidateVertexShader(const DWORD *code, const DWORD *decl, const D3DCAPS8 *caps, BOOL ret,
                                           char **err)
{
    struct dc_vs vs;
    const char *why = NULL;
    memset(&vs, 0, sizeof vs);
    if (!code)
        return validated("no vertex shader code", ret, err);
    if (caps && caps->VertexShaderVersion < code[0])
        return validated("the device's vertex shader version is lower", ret, err);
    if (vs_create(&vs, code, 0xFFFE0101, &why))
        return validated(why ? why : "invalid vertex shader", ret, err);
    if (decl && (vs.in_read & ~declared(decl)))
        why = "the shader reads a register that the declaration does not load";
    else if (caps && vs.consts > (int)caps->MaxVertexShaderConst)
        why = "the shader uses more constants than the device has";
    vs_free(&vs);
    return validated(why, ret, err);
}

/* We have no pixel shaders to check the instructions with: the version decides. */
EXPORT HRESULT WINAPI ValidatePixelShader(const DWORD *code, const D3DCAPS8 *caps, BOOL ret, char **err)
{
    if (!code)
        return E_FAIL;                  /* and no text */
    if (code[0] < D3DPS_VERSION(1, 0) || code[0] > D3DPS_VERSION(1, 4))
        return validated("unknown pixel shader version", ret, err);
    if (caps && caps->PixelShaderVersion < code[0])
        return validated("the device's pixel shader version is lower", ret, err);
    return validated(NULL, ret, err);
}

EXPORT void WINAPI DebugSetMute(void) { }
