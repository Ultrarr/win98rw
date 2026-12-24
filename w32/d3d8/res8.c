/* D3D8.DLL: surfaces, textures, vertex and index buffers, swap chains.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "d3d8i.h"
#include "../d3dc/resource.h"

const IDirect3DSurface8Vtbl surf_vt = {
    s_QueryInterface, s_AddRef, s_Release, (void *)child_GetDevice, (void *)o_SetPrivateData,
    (void *)o_GetPrivateData, (void *)o_FreePrivateData, s_GetContainer, s_GetDesc, s_LockRect, s_UnlockRect,
};

const IDirect3DTexture8Vtbl tex_vt = {
    t_QueryInterface, (void *)child_AddRef, (void *)obj_Release, RESOURCE_METHODS, t_GetType, t_SetLOD, t_GetLOD,
    t_GetLevelCount, t_GetLevelDesc, t_GetSurfaceLevel, t_LockRect, t_UnlockRect, t_AddDirtyRect,
};

static HRESULT WINAPI sc_Present(IDirect3DSwapChain8 *This, const RECT *src, const RECT *dst, HWND w,
                                 const RGNDATA *dirty)
{
    return swap_present(SWAP(This), src, dst, w);
}

static HRESULT WINAPI sc_GetBackBuffer(IDirect3DSwapChain8 *This, UINT i, D3DBACKBUFFER_TYPE t, IDirect3DSurface8 **out)
{
    if (!out || i)
        return D3DERR_INVALIDCALL;
    *out = (IDirect3DSurface8 *)SWAP(This)->back;
    IDirect3DSurface8_AddRef(*out);
    return D3D_OK;
}

const IDirect3DSwapChain8Vtbl swap_vt = {
    sc_QueryInterface, (void *)child_AddRef, sc_Release, sc_Present, sc_GetBackBuffer,
};
