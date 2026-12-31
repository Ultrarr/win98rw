/* D3D8TEST.EXE - Direct3D 8 checks for win98rw's D3D8.DLL (stage DX-8):
 * the adapter, formats and caps; a full screen device with a depth
 * buffer; clears, fixed function drawing (transformed vertices, the
 * world/view/projection pipeline from vertex and index buffers, lighting,
 * textures, the depth test), cube maps, vertex shaders 1.1 (transform, arithmetic,
 * swizzles and negation, relative addressing, clipping at the near plane,
 * strips and fans), state blocks, Reset, reference counts; then speed
 * numbers for the fixed function and the shader paths.
 *
 * Imports only D3D8, USER32, GDI32 and KERNEL32 and runs on Windows 98
 * with DirectX 8 too, for comparison: there it writes D3D8TEST.LOG
 * instead of the debug console. "D3D8TEST /T" runs the checks and exits;
 * without /T it also shows a spinning shaded cube for a few seconds. The
 * exit code is the failed check, 0 = pass.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <d3d8.h>
#define TEST "D3D8TEST"
#define TEST_SCREEN
static IDirect3DDevice8 *gdev;
#define TEST_CLEANUP if (gdev) IDirect3DDevice8_Release(gdev)
#include "lib/test.h"
#include "lib/d3d.h"

static HWND win;

/* ------------------------------------------------------------- matrices */

static void mat_id(D3DMATRIX *m)
{
    memset(m, 0, sizeof *m);
    m->_11 = m->_22 = m->_33 = m->_44 = 1;
}

/* ----------------------------------------------------------- the device */

#define W 640
#define H 480

static IDirect3DDevice8 *dev;
static D3DFORMAT back_fmt;
static D3DFORMAT fmt16;             /* the 16-bit format listed for 640x480 */

/* the colour at (x, y) of the back buffer as 0xRRGGBB */
static DWORD px(int x, int y)
{
    IDirect3DSurface8 *bb = NULL;
    HR(IDirect3DDevice8_GetBackBuffer(dev, 0, D3DBACKBUFFER_TYPE_MONO, &bb), D3D_OK);
    D3DLOCKED_RECT lr;
    RECT r = { x, y, x + 1, y + 1 };
    HR(IDirect3DSurface8_LockRect(bb, &lr, &r, D3DLOCK_READONLY), D3D_OK);
    DWORD c;
    if (back_fmt == D3DFMT_R5G6B5) {
        WORD v = *(WORD *)lr.pBits;
        DWORD R = (v >> 11) & 31, G = (v >> 5) & 63, B = v & 31;
        c = (R << 3 | R >> 2) << 16 | (G << 2 | G >> 4) << 8 | (B << 3 | B >> 2);
    } else if (back_fmt == D3DFMT_X1R5G5B5) {
        WORD v = *(WORD *)lr.pBits;
        DWORD R = (v >> 10) & 31, G = (v >> 5) & 31, B = v & 31;
        c = (R << 3 | R >> 2) << 16 | (G << 3 | G >> 2) << 8 | (B << 3 | B >> 2);
    } else {
        c = *(DWORD *)lr.pBits & 0xFFFFFF;
    }
    IDirect3DSurface8_UnlockRect(bb);
    IDirect3DSurface8_Release(bb);
    return c;
}

#define PX(x, y, want, tol) do { DWORD c_ = px(x, y); CHECK(near_col(c_, want, tol), "pixel %d,%d is %x, want %x", x, y, (unsigned)c_, (unsigned)(want)); } while (0)

static void clear(DWORD c)
{
    HR(IDirect3DDevice8_Clear(dev, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, c, 1.0f, 0), D3D_OK);
}

static void scene(int begin)
{
    if (begin)
        HR(IDirect3DDevice8_BeginScene(dev), D3D_OK);
    else
        HR(IDirect3DDevice8_EndScene(dev), D3D_OK);
}

#define TLV_FVF (D3DFVF_XYZRHW | D3DFVF_DIFFUSE)
struct cv { float x, y, z; DWORD c; };
#define CV_FVF (D3DFVF_XYZ | D3DFVF_DIFFUSE)
struct nv { float x, y, z, nx, ny, nz; };
#define NV_FVF (D3DFVF_XYZ | D3DFVF_NORMAL)
struct tv { float x, y, z; DWORD c; float u, v; };
#define TV_FVF (D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1)

/* ------------------------------------------------------ adapter checks */

static void t_adapter(IDirect3D8 *d3d)
{
    CHECK(IDirect3D8_GetAdapterCount(d3d) == 1, "adapter count");
    D3DADAPTER_IDENTIFIER8 id;
    HR(IDirect3D8_GetAdapterIdentifier(d3d, 0, 0, &id), D3D_OK);
    note("adapter: %s", id.Description);
    UINT nm = IDirect3D8_GetAdapterModeCount(d3d, 0);
    CHECK(nm > 0, "no display modes");
    for (UINT i = 0; i < nm; i++) {
        D3DDISPLAYMODE m;
        HR(IDirect3D8_EnumAdapterModes(d3d, 0, i, &m), D3D_OK);
        CHECK(m.Format != D3DFMT_R8G8B8, "24-bit mode exposed by Direct3D");
        if (m.Width == W && m.Height == H && (m.Format == D3DFMT_R5G6B5 || m.Format == D3DFMT_X1R5G5B5))
            fmt16 = m.Format;
    }
    CHECK(fmt16 != D3DFMT_UNKNOWN, "no 640x480 mode of 16 bits");
    note("the list has %s at 16 bits", fmt16 == D3DFMT_R5G6B5 ? "5-6-5" : "5-5-5");
    D3DDISPLAYMODE dm;
    CHECK(IDirect3D8_GetAdapterModeCount(d3d, 1) == 0, "invalid adapter has modes");
    HR(IDirect3D8_EnumAdapterModes(d3d, 0, nm, &dm), D3DERR_INVALIDCALL);
    HR(IDirect3D8_GetAdapterDisplayMode(d3d, 0, &dm), D3D_OK);
    D3DCAPS8 c;
    HR(IDirect3D8_GetDeviceCaps(d3d, 0, D3DDEVTYPE_HAL, &c), D3D_OK);
    CHECK(c.DeviceType == D3DDEVTYPE_HAL, "caps device type");
    CHECK(c.VertexShaderVersion >= D3DVS_VERSION(1, 1), "vertex shader version %x", (unsigned)c.VertexShaderVersion);
    CHECK(c.MaxVertexShaderConst >= 96, "vertex shader constants");
    CHECK(c.MaxStreams >= 1 && c.MaxTextureWidth >= 256 && c.MaxSimultaneousTextures >= 1, "caps limits");
    if (on_w98rw) {
        CHECK(c.TextureCaps & D3DPTEXTURECAPS_VOLUMEMAP_POW2, "missing volume size restriction");
        CHECK(c.PixelShaderVersion == 0, "pixel shaders reported");
        CHECK(!(c.DevCaps & D3DDEVCAPS_HWTRANSFORMANDLIGHT), "hardware T&L reported");
    }
    HR(IDirect3D8_GetDeviceCaps(d3d, 0, D3DDEVTYPE_REF, &c), D3DERR_NOTAVAILABLE);
    HR(IDirect3D8_CheckDeviceType(d3d, 0, D3DDEVTYPE_HAL, D3DFMT_R5G6B5, D3DFMT_R5G6B5, FALSE), D3D_OK);
    HR(IDirect3D8_CheckDeviceType(d3d, 0, D3DDEVTYPE_HAL, D3DFMT_R5G6B5, D3DFMT_X8R8G8B8, FALSE), D3DERR_NOTAVAILABLE);
    HR(IDirect3D8_CheckDeviceFormat(d3d, 0, D3DDEVTYPE_HAL, D3DFMT_R5G6B5, 0, D3DRTYPE_TEXTURE, D3DFMT_A8R8G8B8), D3D_OK);
    HR(IDirect3D8_CheckDeviceFormat(d3d, 0, D3DDEVTYPE_HAL, D3DFMT_R5G6B5, 0, D3DRTYPE_TEXTURE, D3DFMT_A4R4G4B4), D3D_OK);
    HR(IDirect3D8_CheckDeviceFormat(d3d, 0, D3DDEVTYPE_HAL, D3DFMT_R5G6B5, D3DUSAGE_DEPTHSTENCIL, D3DRTYPE_SURFACE,
                                    D3DFMT_D16), D3D_OK);
    HR(IDirect3D8_CheckDepthStencilMatch(d3d, 0, D3DDEVTYPE_HAL, D3DFMT_R5G6B5, D3DFMT_R5G6B5, D3DFMT_D16), D3D_OK);
    HR(IDirect3D8_CheckDeviceMultiSampleType(d3d, 0, D3DDEVTYPE_HAL, D3DFMT_R5G6B5, FALSE, D3DMULTISAMPLE_NONE), D3D_OK);
    if (on_w98rw)
        HR(IDirect3D8_CheckDeviceFormat(d3d, 0, D3DDEVTYPE_HAL, D3DFMT_R5G6B5, 0, D3DRTYPE_CUBETEXTURE,
                                        D3DFMT_R5G6B5), D3D_OK);
    if (dm.Format == D3DFMT_P8 || dm.Format == D3DFMT_UNKNOWN) {
        /* an 8-bit desktop: no windowed device, as on Windows 98 */
        D3DPRESENT_PARAMETERS pp;
        memset(&pp, 0, sizeof pp);
        pp.Windowed = TRUE;
        pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
        pp.BackBufferFormat = D3DFMT_UNKNOWN;
        IDirect3DDevice8 *d = NULL;
        HRESULT hr = IDirect3D8_CreateDevice(d3d, 0, D3DDEVTYPE_HAL, win, D3DCREATE_SOFTWARE_VERTEXPROCESSING, &pp, &d);
        CHECK(FAILED(hr) && !d, "windowed device on an 8-bit desktop");
    }
}

/* The mode list, CheckDeviceType, CheckDeviceFormat and CreateDevice
 * agree on every display format: a card without 32-bit modes offers none
 * (W16H555.DRV stands for a GD5429). */
static HRESULT try_device(IDirect3D8 *d3d, UINT w, UINT h, D3DFORMAT f, WINBOOL windowed)
{
    D3DPRESENT_PARAMETERS pp;
    memset(&pp, 0, sizeof pp);
    pp.BackBufferWidth = w;
    pp.BackBufferHeight = h;
    pp.BackBufferFormat = f;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.hDeviceWindow = win;
    pp.Windowed = windowed;
    IDirect3DDevice8 *d = NULL;
    HRESULT hr = IDirect3D8_CreateDevice(d3d, 0, D3DDEVTYPE_HAL, win, D3DCREATE_SOFTWARE_VERTEXPROCESSING, &pp, &d);
    if (d) {
        HR(IDirect3DDevice8_Clear(d, 0, NULL, D3DCLEAR_TARGET, 0xFF8000, 1.0f, 0), D3D_OK);
        HR(IDirect3DDevice8_Present(d, NULL, NULL, NULL, NULL), D3D_OK);
        IDirect3DDevice8_Release(d);
    }
    pump();
    return hr;
}

static void t_modes(IDirect3D8 *d3d)
{
    static const D3DFORMAT f[] = { D3DFMT_R5G6B5, D3DFMT_X1R5G5B5, D3DFMT_X8R8G8B8, D3DFMT_R8G8B8 };
    static const char *const name[] = { "5-6-5", "5-5-5", "32 bits", "24 bits" };
    D3DDISPLAYMODE desk, m, now;
    HR(IDirect3D8_GetAdapterDisplayMode(d3d, 0, &desk), D3D_OK);
    for (UINT k = 0; k < sizeof f / sizeof f[0]; k++) {
        UINT n = IDirect3D8_GetAdapterModeCount(d3d, 0);
        UINT listed = 0;
        for (UINT i = 0; i < n; i++) {
            HR(IDirect3D8_EnumAdapterModes(d3d, 0, i, &m), D3D_OK);
            if (m.Format != f[k] && !(k < 2 && (m.Format == f[0] || m.Format == f[1])))
                continue;               /* a 16-bit mode serves both formats */
            listed++;
            HRESULT hr = try_device(d3d, m.Width, m.Height, f[k], FALSE);
            /* a large frame may not fit in a small machine's memory */
            int big = (hr == E_OUTOFMEMORY || hr == D3DERR_OUTOFVIDEOMEMORY) && m.Width * m.Height > 1024 * 768;
            CHECK(hr == D3D_OK || big, "%ux%u, %s is in the list, CreateDevice gives %x", m.Width, m.Height, name[k], (unsigned)hr);
        }
        note("full screen, %s: %u modes", name[k], listed);
        HRESULT want = listed ? D3D_OK : D3DERR_NOTAVAILABLE;
        HR(IDirect3D8_CheckDeviceType(d3d, 0, D3DDEVTYPE_HAL, f[k], f[k], FALSE), want);
        if (f[k] == D3DFMT_X8R8G8B8)
            HR(IDirect3D8_CheckDeviceType(d3d, 0, D3DDEVTYPE_HAL, f[k], D3DFMT_A8R8G8B8, FALSE), want);
        if (!listed)
            HR(try_device(d3d, W, H, f[k], FALSE), D3DERR_NOTAVAILABLE);
        /* The type query uses the proposed desktop, creation uses the live one. */
        HRESULT in_window = desk.Format == f[k] ? D3D_OK : D3DERR_NOTAVAILABLE;
        HR(IDirect3D8_CheckDeviceType(d3d, 0, D3DDEVTYPE_HAL, f[k], f[k], TRUE), desk.Format == f[k] ? D3D_OK : want);
        CHECK(SUCCEEDED(try_device(d3d, W / 2, H / 2, f[k], TRUE)) == SUCCEEDED(in_window), "a window of %s", name[k]);
        if (desk.Format == f[k])
            want = D3D_OK;
        HR(IDirect3D8_CheckDeviceFormat(d3d, 0, D3DDEVTYPE_HAL, f[k], 0, D3DRTYPE_TEXTURE, D3DFMT_A8R8G8B8), want);
        HR(IDirect3D8_CheckDepthStencilMatch(d3d, 0, D3DDEVTYPE_HAL, f[k], f[k], D3DFMT_D16), want);
        HR(IDirect3D8_GetAdapterDisplayMode(d3d, 0, &now), D3D_OK);
        CHECK(now.Width == desk.Width && now.Height == desk.Height && now.Format == desk.Format, "the desktop's mode after %s",
              name[k]);
    }
}

/* SE DX8.1: separate focus and presentation windows. */
static void t_device_window(IDirect3D8 *d3d, BOOL zoomed, DWORD depth)
{
    DEVMODEA desktop = { 0 };
    desktop.dmSize = sizeof desktop;
    CHECK(EnumDisplaySettingsA(NULL, ENUM_CURRENT_SETTINGS, &desktop), "read current desktop");
    DWORD style = zoomed ? WS_VISIBLE | WS_CAPTION : WS_POPUP;
    HWND focus = CreateWindowA("STATIC", "focus", style, 0, 0, 320, 240, NULL, NULL, NULL, NULL);
    HWND view = CreateWindowA("STATIC", "view", style, 0, 0, 320, 240, NULL, NULL, NULL, NULL);
    CHECK(focus && view, "separate device windows");
    if (zoomed) {
        /* SE can apply the startup show command to the first caption. */
        ShowWindow(focus, SW_MAXIMIZE);
        ShowWindow(view, SW_MAXIMIZE);
        SetForegroundWindow(view);
        CHECK(GetForegroundWindow() == view, "activate presentation window");
    }
    RECT original;
    CHECK(GetWindowRect(focus, &original), "read focus window");
    LONG proc = GetWindowLongA(focus, GWL_WNDPROC);
    D3DPRESENT_PARAMETERS pp = { 0 };
    pp.BackBufferWidth = W;
    pp.BackBufferHeight = H;
    pp.BackBufferFormat = fmt16;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.hDeviceWindow = view;
    IDirect3DDevice8 *d;
    HR(IDirect3D8_CreateDevice(d3d, 0, D3DDEVTYPE_HAL, focus, D3DCREATE_SOFTWARE_VERTEXPROCESSING, &pp, &d), D3D_OK);
    RECT r;
    CHECK(GetWindowRect(focus, &r) && EqualRect(&original, &r), "focus window resized");
    CHECK(GetWindowRect(view, &r) && r.right == W && r.bottom == H && !!IsWindowVisible(view) == zoomed,
          "device window rect %ld %ld %ld %ld, visible %d", r.left, r.top, r.right, r.bottom, IsWindowVisible(view));
    if (zoomed) {
        CHECK(IsZoomed(view) && IsZoomed(focus), "premature restore");
        SetForegroundWindow(focus);
        CHECK(GetForegroundWindow() == focus, "activate focus window");
    }
    CHECK(GetWindowLongA(focus, GWL_WNDPROC) != proc && GetWindowLongA(view, GWL_WNDPROC) == proc,
          "fullscreen hook on wrong window");
    DEVMODEA mode = { 0 };
    mode.dmSize = sizeof mode;
    mode.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL;
    mode.dmPelsWidth = 800;
    mode.dmPelsHeight = 600;
    mode.dmBitsPerPel = depth;
    BOOL change = ChangeDisplaySettingsA(&mode, CDS_TEST) == DISP_CHANGE_SUCCESSFUL;
    HR(IDirect3DDevice8_TestCooperativeLevel(d), D3D_OK);
    if (change) {
        CHECK(ChangeDisplaySettingsA(&mode, CDS_FULLSCREEN) == DISP_CHANGE_SUCCESSFUL, "replace fullscreen mode");
        if (zoomed) {
            CHECK(GetWindowRect(view, &r) && r.right - r.left == 320 && r.bottom - r.top == 240,
                  "restore rect %ld %ld %ld %ld, zoomed %d focus %d", r.left, r.top, r.right, r.bottom,
                  IsZoomed(view), GetForegroundWindow() == focus);
            CHECK(!IsZoomed(view) && IsZoomed(focus) && (GetWindowLongA(view, GWL_EXSTYLE) & WS_EX_TOPMOST),
                  "device window did not restore above focus");
        } else
            CHECK(GetWindowRect(view, &r) && r.right == 800 && r.bottom == 600, "device window did not follow desktop");
        if (depth == 8) {
            HR(IDirect3DDevice8_TestCooperativeLevel(d), D3DERR_DEVICELOST);
            HR(IDirect3DDevice8_Reset(d, &pp), D3DERR_DEVICELOST);
            CHECK(GetWindowLongA(focus, GWL_WNDPROC) == proc, "lost device retained hook");
            CHECK(!(GetWindowLongA(view, GWL_EXSTYLE) & WS_EX_TOPMOST), "lost device retained topmost window");
        } else {
            HR(IDirect3DDevice8_TestCooperativeLevel(d), D3DERR_DEVICENOTRESET);
            HR(IDirect3DDevice8_Reset(d, &pp), D3D_OK);
            HR(IDirect3DDevice8_TestCooperativeLevel(d), D3D_OK);
            CHECK(GetWindowLongA(focus, GWL_WNDPROC) != proc, "reset dropped hook");
            CHECK(GetSystemMetrics(SM_CXSCREEN) == W, "reset did not reinstate fullscreen width");
        }
    }
    CHECK(!IDirect3DDevice8_Release(d), "device references");
    if (change) {
        CHECK(GetSystemMetrics(SM_CXSCREEN) == (depth == 8 ? 800 : W), "wrong desktop width after Release");
        /* W16H555 can start at a different depth from the registry. */
        desktop.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL;
        CHECK(ChangeDisplaySettingsA(&desktop, CDS_FULLSCREEN) == DISP_CHANGE_SUCCESSFUL, "restore desktop");
    }
    DestroyWindow(view);
    DestroyWindow(focus);
    note("separate device window, zoomed %d, %lu bits, desktop replacement %d", zoomed, depth, change);
}

static IDirect3DDevice8 *make_device(IDirect3D8 *d3d, D3DPRESENT_PARAMETERS *pp)
{
    memset(pp, 0, sizeof *pp);
    pp->BackBufferWidth = W;
    pp->BackBufferHeight = H;
    pp->BackBufferFormat = D3DFMT_R5G6B5;
    pp->BackBufferCount = 1;
    pp->SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp->hDeviceWindow = win;
    pp->Windowed = FALSE;
    pp->EnableAutoDepthStencil = TRUE;
    pp->AutoDepthStencilFormat = D3DFMT_D16;
    pp->Flags = D3DPRESENTFLAG_LOCKABLE_BACKBUFFER;
    IDirect3DDevice8 *d = NULL;
    if (on_w98rw)
        HR(IDirect3D8_CreateDevice(d3d, 0, D3DDEVTYPE_HAL, win, D3DCREATE_HARDWARE_VERTEXPROCESSING, pp, &d),
           D3DERR_INVALIDCALL);
    HR(IDirect3D8_CreateDevice(d3d, 0, D3DDEVTYPE_HAL, win, D3DCREATE_SOFTWARE_VERTEXPROCESSING, pp, &d), D3D_OK);
    CHECK(d != NULL, "no device");
    back_fmt = pp->BackBufferFormat;
    return d;
}

/* --------------------------------------------------------- fixed function */

static void t_clear_tl(void)
{
    if (on_w98rw) {
        HR(IDirect3DDevice8_EndScene(dev), D3DERR_INVALIDCALL);
        HR(IDirect3DDevice8_BeginScene(dev), D3D_OK);
        HR(IDirect3DDevice8_BeginScene(dev), D3DERR_INVALIDCALL);
        HR(IDirect3DDevice8_EndScene(dev), D3D_OK);
        HR(IDirect3DDevice8_Clear(dev, 1, NULL, D3DCLEAR_TARGET, 0, 1.0f, 0), D3DERR_INVALIDCALL);
    }
    clear(0x000080);
    PX(10, 10, 0x000080, 8);
    PX(630, 470, 0x000080, 8);
    D3DRECT r = { 100, 100, 200, 150 };
    HR(IDirect3DDevice8_Clear(dev, 1, &r, D3DCLEAR_TARGET, 0xFF0000, 1.0f, 0), D3D_OK);
    PX(150, 120, 0xFF0000, 8);
    PX(250, 120, 0x000080, 8);
    clear(0);
    /* transformed vertices, no lighting */
    struct tlv v[6];
    tl_quad(v, 100, 100, 300, 200, 0.5f, 0xFF00FF00);
    HR(IDirect3DDevice8_SetVertexShader(dev, TLV_FVF), D3D_OK);
    HR(IDirect3DDevice8_DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 2, v, sizeof v[0]), D3DERR_INVALIDCALL);  /* no scene */
    scene(1);
    HR(IDirect3DDevice8_DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 2, v, sizeof v[0]), D3D_OK);
    scene(0);
    PX(200, 150, 0x00FF00, 8);
    PX(50, 150, 0x000000, 8);
    PX(350, 150, 0x000000, 8);
    DWORD vs;
    HR(IDirect3DDevice8_GetVertexShader(dev, &vs), D3D_OK);
    CHECK(vs == TLV_FVF, "GetVertexShader %x", (unsigned)vs);
}

static void set_camera(void)
{
    D3DMATRIX m;
    mat_id(&m);
    HR(IDirect3DDevice8_SetTransform(dev, D3DTS_WORLD, &m), D3D_OK);
    HR(IDirect3DDevice8_SetTransform(dev, D3DTS_VIEW, &m), D3D_OK);
    mat_proj(&m);
    HR(IDirect3DDevice8_SetTransform(dev, D3DTS_PROJECTION, &m), D3D_OK);
}

static void t_buffers(void)
{
    set_camera();
    HR(IDirect3DDevice8_SetRenderState(dev, D3DRS_LIGHTING, FALSE), D3D_OK);
    HR(IDirect3DDevice8_SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE), D3D_OK);
    IDirect3DVertexBuffer8 *vb = NULL;
    IDirect3DIndexBuffer8 *ib = NULL;
    HR(IDirect3DDevice8_CreateVertexBuffer(dev, 8 * sizeof(struct cv), D3DUSAGE_WRITEONLY, CV_FVF, D3DPOOL_MANAGED, &vb),
       D3D_OK);
    HR(IDirect3DDevice8_CreateIndexBuffer(dev, 12 * 2, D3DUSAGE_WRITEONLY, D3DFMT_INDEX16, D3DPOOL_MANAGED, &ib), D3D_OK);
    D3DVERTEXBUFFER_DESC vd;
    HR(IDirect3DVertexBuffer8_GetDesc(vb, &vd), D3D_OK);
    CHECK(vd.FVF == CV_FVF && vd.Size == 8 * sizeof(struct cv) && vd.Type == D3DRTYPE_VERTEXBUFFER, "VB desc");
    struct cv *p;
    HR(IDirect3DVertexBuffer8_Lock(vb, 0, 0, (BYTE **)&p, 0), D3D_OK);
    /* a red quad at z 10 (left), a green one at z 5 overlapping it (right) */
    struct cv q[8] = {
        { -3, -2, 10, 0xFFFF0000 }, { 1, -2, 10, 0xFFFF0000 }, { -3, 2, 10, 0xFFFF0000 }, { 1, 2, 10, 0xFFFF0000 },
        { -0.5f, -1, 5, 0xFF00FF00 }, { 1.5f, -1, 5, 0xFF00FF00 }, { -0.5f, 1, 5, 0xFF00FF00 }, { 1.5f, 1, 5, 0xFF00FF00 },
    };
    memcpy(p, q, sizeof q);
    HR(IDirect3DVertexBuffer8_Unlock(vb), D3D_OK);
    WORD *ix;
    HR(IDirect3DIndexBuffer8_Lock(ib, 0, 0, (BYTE **)&ix, 0), D3D_OK);
    WORD qi[12] = { 0, 1, 2, 2, 1, 3, 0, 1, 2, 2, 1, 3 };
    memcpy(ix, qi, sizeof qi);
    HR(IDirect3DIndexBuffer8_Unlock(ib), D3D_OK);
    HR(IDirect3DDevice8_SetVertexShader(dev, CV_FVF), D3D_OK);
    HR(IDirect3DDevice8_SetStreamSource(dev, 0, vb, sizeof(struct cv)), D3D_OK);
    /* the green quad first: the red one behind it must not cover it */
    clear(0);
    scene(1);
    HR(IDirect3DDevice8_SetIndices(dev, ib, 4), D3D_OK);
    HR(IDirect3DDevice8_DrawIndexedPrimitive(dev, D3DPT_TRIANGLELIST, 0, 4, 6, 2), D3D_OK);
    HR(IDirect3DDevice8_SetIndices(dev, ib, 0), D3D_OK);
    HR(IDirect3DDevice8_DrawIndexedPrimitive(dev, D3DPT_TRIANGLELIST, 0, 4, 0, 2), D3D_OK);
    scene(0);
    /* red quad: x -3..1 at z 10 -> 320 + x * 0.075 * 320 */
    PX(320 - 60, 240, 0xFF0000, 8);
    PX(320 + 20, 240, 0x00FF00, 8);       /* in both: green is nearer */
    PX(320 + 60, 240, 0x00FF00, 8);       /* green only */
    PX(320 - 120, 240, 0x000000, 8);
    IDirect3DVertexBuffer8 *got = NULL;
    UINT stride = 0;
    HR(IDirect3DDevice8_GetStreamSource(dev, 0, &got, &stride), D3D_OK);
    CHECK(got == vb && stride == sizeof(struct cv), "GetStreamSource");
    IDirect3DVertexBuffer8_Release(got);
    /* a strip from the same buffer, non-indexed */
    clear(0);
    scene(1);
    HR(IDirect3DDevice8_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, 4, 2), D3D_OK);
    scene(0);
    PX(320 + 60, 240, 0x00FF00, 8);
    PX(320 - 60, 240, 0x000000, 8);
    HR(IDirect3DDevice8_SetStreamSource(dev, 0, NULL, 0), D3D_OK);
    HR(IDirect3DDevice8_SetIndices(dev, NULL, 0), D3D_OK);
    /* the device let go: the buffers go with their last reference */
    CHECK(IDirect3DVertexBuffer8_Release(vb) == 0, "VB references");
    CHECK(IDirect3DIndexBuffer8_Release(ib) == 0, "IB references");
}

static void t_light(void)
{
    set_camera();
    HR(IDirect3DDevice8_SetRenderState(dev, D3DRS_LIGHTING, TRUE), D3D_OK);
    HR(IDirect3DDevice8_SetRenderState(dev, D3DRS_AMBIENT, 0), D3D_OK);
    D3DMATERIAL8 m;
    memset(&m, 0, sizeof m);
    m.Diffuse.r = 1; m.Diffuse.g = 0.5f; m.Diffuse.b = 0.25f; m.Diffuse.a = 1;
    HR(IDirect3DDevice8_SetMaterial(dev, &m), D3D_OK);
    D3DLIGHT8 l;
    memset(&l, 0, sizeof l);
    l.Type = D3DLIGHT_DIRECTIONAL;
    l.Diffuse.r = l.Diffuse.g = l.Diffuse.b = l.Diffuse.a = 1;
    l.Direction.z = 1;                    /* towards +z: lights a face looking at the camera */
    HR(IDirect3DDevice8_SetLight(dev, 0, &l), D3D_OK);
    HR(IDirect3DDevice8_LightEnable(dev, 0, TRUE), D3D_OK);
    BOOL on = FALSE;
    HR(IDirect3DDevice8_GetLightEnable(dev, 0, &on), D3D_OK);
    CHECK(on, "GetLightEnable");
    D3DLIGHT8 g;
    HR(IDirect3DDevice8_GetLight(dev, 0, &g), D3D_OK);
    CHECK(g.Type == D3DLIGHT_DIRECTIONAL && g.Direction.z == 1, "GetLight");
    HR(IDirect3DDevice8_GetLight(dev, 7, &g), D3DERR_INVALIDCALL);
    struct nv v[4] = { { -1, -1, 5, 0, 0, -1 }, { 1, -1, 5, 0, 0, -1 }, { -1, 1, 5, 0, 0, -1 }, { 1, 1, 5, 0, 0, -1 } };
    HR(IDirect3DDevice8_SetVertexShader(dev, NV_FVF), D3D_OK);
    clear(0);
    scene(1);
    HR(IDirect3DDevice8_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, v, sizeof v[0]), D3D_OK);
    scene(0);
    PX(320, 240, 0xFF8040, 10);
    HR(IDirect3DDevice8_LightEnable(dev, 0, FALSE), D3D_OK);
    HR(IDirect3DDevice8_SetRenderState(dev, D3DRS_LIGHTING, FALSE), D3D_OK);
}

/* Windows 98 SE, DX8.1, REF: these CPU-only resources are independent
 * of the formats advertised for rendering. */
static void t_storage(void)
{
    static const struct {
        D3DFORMAT fmt;
        UINT block, pitch[4], size[4];
    } cases[] = {
        { D3DFMT_DXT1, 8, { 24, 16, 8, 8 }, { 48, 16, 8, 8 } },
        { D3DFMT_DXT2, 16, { 48, 32, 16, 16 }, { 96, 32, 16, 16 } },
        { D3DFMT_DXT3, 16, { 48, 32, 16, 16 }, { 96, 32, 16, 16 } },
        { D3DFMT_DXT4, 16, { 48, 32, 16, 16 }, { 96, 32, 16, 16 } },
        { D3DFMT_DXT5, 16, { 48, 32, 16, 16 }, { 96, 32, 16, 16 } },
        { D3DFMT_YUY2, 0, { 24, 12, 8, 4 }, { 192, 48, 16, 4 } },
        { D3DFMT_UYVY, 0, { 24, 12, 8, 4 }, { 192, 48, 16, 4 } },
    };
    RECT aligned = { 4, 4, 8, 8 }, part = { 1, 1, 3, 3 };
    for (UINT i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        D3DFORMAT f = cases[i].fmt;
        UINT block = cases[i].block, pitch = cases[i].pitch[0];
        UINT offset = block ? pitch + block : 4 * pitch + 8;
        IDirect3DSurface8 *s;
        IDirect3DTexture8 *t;
        D3DSURFACE_DESC sd;
        D3DLOCKED_RECT lr;
        HR(IDirect3DDevice8_CreateImageSurface(dev, 12, 8, f, &s), D3D_OK);
        HR(IDirect3DSurface8_GetDesc(s, &sd), D3D_OK);
        CHECK(sd.Pool == D3DPOOL_SYSTEMMEM && sd.Format == f && sd.Size == cases[i].size[0],
              "image %x size %u", f, sd.Size);
        HR(IDirect3DSurface8_LockRect(s, &lr, NULL, 0), D3D_OK);
        CHECK(lr.pBits && (UINT)lr.Pitch == pitch, "image %x pitch %d", f, lr.Pitch);
        BYTE *base = lr.pBits;
        base[offset] = 0x5a;
        HR(IDirect3DSurface8_UnlockRect(s), D3D_OK);
        HR(IDirect3DSurface8_LockRect(s, &lr, &aligned, D3DLOCK_READONLY), D3D_OK);
        CHECK(lr.pBits == base + offset && *(BYTE *)lr.pBits == 0x5a, "image %x block", f);
        HR(IDirect3DSurface8_UnlockRect(s), D3D_OK);
        HR(IDirect3DSurface8_LockRect(s, &lr, &part, 0), block ? D3DERR_INVALIDCALL : D3D_OK);
        if (!block) {
            CHECK(lr.pBits == base + pitch + 2, "YUV %x offset", f);
            HR(IDirect3DSurface8_UnlockRect(s), D3D_OK);
        }
        IDirect3DSurface8_Release(s);

        HR(IDirect3DDevice8_CreateTexture(dev, 12, 8, 0, 0, f, D3DPOOL_SCRATCH, &t), D3D_OK);
        CHECK(IDirect3DTexture8_GetLevelCount(t) == 4, "scratch %x levels", f);
        for (UINT j = 0; j < 4; j++) {
            HR(IDirect3DTexture8_GetLevelDesc(t, j, &sd), D3D_OK);
            CHECK(sd.Pool == D3DPOOL_SCRATCH && sd.Format == f && sd.Size == cases[i].size[j] &&
                  sd.Width == (12u >> j) && sd.Height == (8u >> j), "scratch %x level %u size %u", f, j, sd.Size);
            HR(IDirect3DTexture8_LockRect(t, j, &lr, NULL, 0), D3D_OK);
            CHECK(lr.pBits && (UINT)lr.Pitch == cases[i].pitch[j], "scratch %x level %u pitch %d", f, j, lr.Pitch);
            ((BYTE *)lr.pBits)[sd.Size - 1] = (BYTE)(j + 1);
            if (!j) {
                base = lr.pBits;
                base[offset] = 0x6b;
            }
            HR(IDirect3DTexture8_LockRect(t, j, &lr, NULL, 0), D3DERR_INVALIDCALL);
            HR(IDirect3DTexture8_UnlockRect(t, j), D3D_OK);
            HR(IDirect3DTexture8_UnlockRect(t, j), D3D_OK);
        }
        HR(IDirect3DTexture8_GetSurfaceLevel(t, 0, &s), D3D_OK);
        IDirect3DTexture8_Release(t);
        HR(IDirect3DSurface8_LockRect(s, &lr, &aligned, 0), D3D_OK);
        CHECK(lr.pBits == base + offset && *(BYTE *)lr.pBits == 0x6b, "scratch %x block", f);
        HR(IDirect3DSurface8_UnlockRect(s), D3D_OK);
        HR(IDirect3DSurface8_LockRect(s, &lr, &part, 0), D3D_OK);
        CHECK(lr.pBits == base + (block ? 0 : pitch + 2), "scratch %x partial block", f);
        HR(IDirect3DSurface8_UnlockRect(s), D3D_OK);
        IDirect3DSurface8_Release(s);
        if (block) {
            HR(IDirect3DDevice8_CreateImageSurface(dev, 9, 8, f, &s), D3DERR_INVALIDCALL);
            HR(IDirect3DDevice8_CreateTexture(dev, 8, 6, 1, 0, f, D3DPOOL_SCRATCH, &t), D3DERR_INVALIDCALL);
        } else {
            HR(IDirect3DDevice8_CreateImageSurface(dev, 9, 8, f, &s), D3D_OK);
            HR(IDirect3DSurface8_LockRect(s, &lr, NULL, 0), D3D_OK);
            CHECK(lr.Pitch == 20, "YUV %x odd pitch %d", f, lr.Pitch);
            HR(IDirect3DSurface8_UnlockRect(s), D3D_OK);
            IDirect3DSurface8_Release(s);
        }
    }
    note("DXT and packed YUV image surfaces and scratch textures: PASS");
}

/* Windows 98 SE, DirectX 8.1 REF. The lock rule also applies to a
 * surface obtained from the texture, independently of the lock flags. */
static void t_texture_locks(void)
{
    static const DWORD usage[] = { 0, D3DUSAGE_RENDERTARGET, D3DUSAGE_DYNAMIC };
    for (UINT i = 0; i < 3; i++) {
        IDirect3DTexture8 *t = NULL;
        IDirect3DSurface8 *s = NULL;
        HR(IDirect3DDevice8_CreateTexture(dev, 32, 16, 0, usage[i], D3DFMT_A8R8G8B8,
                                          D3DPOOL_DEFAULT, &t), D3D_OK);
        if (!t)
            continue;
        HR(IDirect3DTexture8_GetSurfaceLevel(t, 0, &s), D3D_OK);
        D3DLOCKED_RECT lr = { 123, (void *)0x123 };
        if (usage[i] == D3DUSAGE_DYNAMIC) {
            HR(IDirect3DTexture8_LockRect(t, 0, &lr, NULL, 0), D3D_OK);
            if (lr.pBits)
                *(DWORD *)lr.pBits = 0x11223344;
            HR(IDirect3DTexture8_UnlockRect(t, 0), D3D_OK);
            HR(IDirect3DSurface8_LockRect(s, &lr, NULL, D3DLOCK_READONLY), D3D_OK);
            CHECK(lr.pBits && *(DWORD *)lr.pBits == 0x11223344, "dynamic texture contents");
            HR(IDirect3DSurface8_UnlockRect(s), D3D_OK);
        } else {
            HR(IDirect3DTexture8_LockRect(t, 0, &lr, NULL, 0), D3DERR_INVALIDCALL);
            CHECK(!lr.pBits && !lr.Pitch, "failed texture lock output");
            lr = (D3DLOCKED_RECT){ 123, (void *)0x123 };
            HR(IDirect3DSurface8_LockRect(s, &lr, NULL, D3DLOCK_READONLY), D3DERR_INVALIDCALL);
            CHECK(!lr.pBits && !lr.Pitch, "failed surface lock output");
        }
        IDirect3DSurface8_Release(s);
        IDirect3DTexture8_Release(t);
    }
    note("Default-pool texture and surface locks: PASS");
}

/* SE packs levels within a CPU cube face and pads between faces. */
static void t_cpu_cubes(void)
{
    static const struct {
        D3DFORMAT fmt;
        UINT edge, levels, stride, pitch[5];
    } cases[] = {
        { D3DFMT_A8, 16, 5, 352, { 16, 8, 4, 4, 4 } },
        { D3DFMT_A8R8G8B8, 16, 5, 1376, { 64, 32, 16, 8, 4 } },
        { D3DFMT_A8R8G8B8, 1, 1, 32, { 4 } }
    };
    for (UINT i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        UINT levels = cases[i].levels;
        for (UINT p = D3DPOOL_SYSTEMMEM; p <= D3DPOOL_SCRATCH; p++) {
            IDirect3DCubeTexture8 *t = NULL;
            HR(IDirect3DDevice8_CreateCubeTexture(dev, cases[i].edge, 0, 0, cases[i].fmt,
                                                  (D3DPOOL)p, &t), D3D_OK);
            if (!t)
                continue;
            CHECK(IDirect3DCubeTexture8_GetLevelCount(t) == levels, "CPU cube levels");
            ULONG_PTR base = 0;
            for (UINT face = 0; face < 6; face++) {
                UINT offset = face * cases[i].stride;
                for (UINT j = 0; j < levels; j++) {
                    D3DLOCKED_RECT lr;
                    HR(IDirect3DCubeTexture8_LockRect(t, (D3DCUBEMAP_FACES)face, j, &lr, NULL, 0), D3D_OK);
                    if (!offset)
                        base = (ULONG_PTR)lr.pBits;
                    CHECK(lr.Pitch == (INT)cases[i].pitch[j] && (ULONG_PTR)lr.pBits == base + offset,
                          "CPU cube face %u level %u", face, j);
                    *(BYTE *)lr.pBits = (BYTE)(face * levels + j);
                    offset += lr.Pitch * (cases[i].edge >> j);
                    HR(IDirect3DCubeTexture8_UnlockRect(t, (D3DCUBEMAP_FACES)face, j), D3D_OK);
                }
            }
            IDirect3DSurface8 *last = NULL;
            HR(IDirect3DCubeTexture8_GetCubeMapSurface(t, D3DCUBEMAP_FACE_NEGATIVE_Z, levels - 1, &last), D3D_OK);
            IDirect3DCubeTexture8_Release(t);
            D3DLOCKED_RECT lr;
            HR(IDirect3DSurface8_LockRect(last, &lr, NULL, D3DLOCK_READONLY), D3D_OK);
            CHECK(*(BYTE *)lr.pBits == 6 * levels - 1, "last cube level after release");
            HR(IDirect3DSurface8_UnlockRect(last), D3D_OK);
            IDirect3DSurface8_Release(last);
        }
    }
    note("CPU cube layout and lifetime: PASS");
}

/* DirectX 8.1 REF on SE supports a full chain even with odd sides.
 * Size uses DWORD alignment. The managed lock can have a larger pitch. */
static void t_odd_textures(void)
{
    static const D3DFORMAT formats[] = { D3DFMT_A8, D3DFMT_A8R8G8B8 };
    for (UINT k = 0; k < 2; k++) {
        for (UINT i = 0; i < 4; i++) {
            D3DPOOL pool = (D3DPOOL)i;
            IDirect3DTexture8 *t = NULL;
            HR(IDirect3DDevice8_CreateTexture(dev, 7, 5, 0, 0, formats[k], pool, &t), D3D_OK);
            if (!t)
                continue;
            CHECK(IDirect3DTexture8_GetLevelCount(t) == 3, "odd mip count");
            for (UINT j = 0; j < 3; j++) {
                UINT w = 7u >> j, h = 5u >> j, bytes = k ? w * 4 : w;
                D3DSURFACE_DESC sd;
                HR(IDirect3DTexture8_GetLevelDesc(t, j, &sd), D3D_OK);
                CHECK(sd.Width == w && sd.Height == h && sd.Format == formats[k] && sd.Pool == pool,
                      "odd texture description");
                CHECK(sd.Size == ((bytes + 3) / 4 * 4) * h, "odd texture size");
                D3DLOCKED_RECT lr;
                if (pool == D3DPOOL_DEFAULT) {
                    HR(IDirect3DTexture8_LockRect(t, j, &lr, NULL, 0), D3DERR_INVALIDCALL);
                    continue;
                }
                HR(IDirect3DTexture8_LockRect(t, j, &lr, NULL, 0), D3D_OK);
                UINT align = pool == D3DPOOL_MANAGED ? 8 : 4;
                CHECK(lr.Pitch == (INT)((bytes + align - 1) / align * align), "odd texture pitch %d", lr.Pitch);
                ((BYTE *)lr.pBits)[(h - 1) * lr.Pitch + bytes - 1] = (BYTE)(42 + j);
                HR(IDirect3DTexture8_UnlockRect(t, j), D3D_OK);
            }
            if (pool != D3DPOOL_DEFAULT) {
                for (UINT j = 0; j < 3; j++) {
                    D3DLOCKED_RECT lr;
                    UINT h = 5u >> j, bytes = (7u >> j) * (k ? 4 : 1);
                    HR(IDirect3DTexture8_LockRect(t, j, &lr, NULL, D3DLOCK_READONLY), D3D_OK);
                    CHECK(((BYTE *)lr.pBits)[(h - 1) * lr.Pitch + bytes - 1] == 42 + j, "odd texture contents");
                    HR(IDirect3DTexture8_UnlockRect(t, j), D3D_OK);
                }
            }
            IDirect3DTexture8_Release(t);
        }
    }
    note("Odd-sized A8 and ARGB mip chains: PASS");
}

/* System and scratch levels share one DWORD-aligned block on SE. */
static void t_cpu_mips(void)
{
    static const struct {
        D3DPOOL pool;
        D3DFORMAT fmt;
        UINT pitch[6];
    } cases[] = {
        { D3DPOOL_SYSTEMMEM, D3DFMT_A8R8G8B8, { 128, 64, 32, 16, 8, 4 } },
        { D3DPOOL_SCRATCH, D3DFMT_A8R8G8B8, { 128, 64, 32, 16, 8, 4 } },
        { D3DPOOL_SYSTEMMEM, D3DFMT_R5G6B5, { 64, 32, 16, 8, 4, 4 } }
    };
    for (UINT i = 0; i < 3; i++) {
        IDirect3DTexture8 *t = NULL;
        HR(IDirect3DDevice8_CreateTexture(dev, 32, 16, 0, 0, cases[i].fmt, cases[i].pool, &t), D3D_OK);
        if (!t)
            continue;
        CHECK(IDirect3DTexture8_GetLevelCount(t) == 6, "CPU mip count");
        ULONG_PTR next = 0;
        for (UINT j = 0; j < 6; j++) {
            D3DLOCKED_RECT lr;
            D3DSURFACE_DESC sd;
            HR(IDirect3DTexture8_GetLevelDesc(t, j, &sd), D3D_OK);
            HR(IDirect3DTexture8_LockRect(t, j, &lr, NULL, 0), D3D_OK);
            CHECK(lr.Pitch == (INT)cases[i].pitch[j] && (!j || (ULONG_PTR)lr.pBits == next),
                  "CPU mip %u pitch or address", j);
            CHECK(sd.Size == lr.Pitch * sd.Height, "CPU mip %u size", j);
            *(BYTE *)lr.pBits = (BYTE)(0x40 + j);
            next = (ULONG_PTR)lr.pBits + sd.Size;
            HR(IDirect3DTexture8_UnlockRect(t, j), D3D_OK);
        }
        for (UINT j = 0; j < 6; j++) {
            IDirect3DSurface8 *s = NULL;
            D3DLOCKED_RECT lr;
            HR(IDirect3DTexture8_GetSurfaceLevel(t, j, &s), D3D_OK);
            HR(IDirect3DSurface8_LockRect(s, &lr, NULL, D3DLOCK_READONLY), D3D_OK);
            CHECK(*(BYTE *)lr.pBits == 0x40 + j, "CPU mip %u contents", j);
            HR(IDirect3DSurface8_UnlockRect(s), D3D_OK);
            IDirect3DSurface8_Release(s);
        }
        if (cases[i].pool == D3DPOOL_SYSTEMMEM) {
            IDirect3DTexture8 *dst = NULL;
            HR(IDirect3DDevice8_CreateTexture(dev, 32, 16, 0, D3DUSAGE_DYNAMIC, cases[i].fmt,
                                              D3DPOOL_DEFAULT, &dst), D3D_OK);
            HR(IDirect3DDevice8_UpdateTexture(dev, (IDirect3DBaseTexture8 *)t,
                                              (IDirect3DBaseTexture8 *)dst), D3D_OK);
            for (UINT j = 0; j < 6; j++) {
                D3DLOCKED_RECT lr;
                HR(IDirect3DTexture8_LockRect(dst, j, &lr, NULL, D3DLOCK_READONLY), D3D_OK);
                CHECK(*(BYTE *)lr.pBits == 0x40 + j, "updated mip %u contents", j);
                HR(IDirect3DTexture8_UnlockRect(dst, j), D3D_OK);
            }
            IDirect3DTexture8_Release(dst);
        }
        IDirect3DTexture8_Release(t);
    }
    note("CPU mip layout and surface contents: PASS");
}

/* The surface interface has its own UnlockRect result on SE. */
static void check_surface_lock(IDirect3DSurface8 *s, int lockable)
{
    D3DLOCKED_RECT lr = { 77, (void *)99 };
    HR(IDirect3DSurface8_LockRect(s, &lr, NULL, 0), lockable ? D3D_OK : D3DERR_INVALIDCALL);
    if (lockable) {
        CHECK(lr.Pitch > 0 && lr.pBits, "missing surface data");
        HR(IDirect3DSurface8_UnlockRect(s), D3D_OK);
    } else
        CHECK(!lr.Pitch && !lr.pBits, "failed surface lock output");
    HR(IDirect3DSurface8_UnlockRect(s), D3DERR_INVALIDCALL);
    IDirect3DSurface8_Release(s);
}

static void t_surface_locks(void)
{
    static const DWORD usage[] = { 0, D3DUSAGE_RENDERTARGET, D3DUSAGE_DYNAMIC };
    for (UINT i = 0; i < 3; i++) {
        IDirect3DCubeTexture8 *t = NULL;
        IDirect3DSurface8 *s = NULL;
        HR(IDirect3DDevice8_CreateCubeTexture(dev, 16, 1, usage[i], D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &t), D3D_OK);
        HR(IDirect3DCubeTexture8_GetCubeMapSurface(t, D3DCUBEMAP_FACE_POSITIVE_X, 0, &s), D3D_OK);
        IDirect3DCubeTexture8_Release(t);
        check_surface_lock(s, usage[i] == D3DUSAGE_DYNAMIC);
    }
    for (int lock = 0; lock < 2; lock++) {
        IDirect3DSurface8 *s = NULL;
        HR(IDirect3DDevice8_CreateRenderTarget(dev, 16, 16, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, lock, &s), D3D_OK);
        check_surface_lock(s, lock);
        D3DFORMAT depth = lock ? D3DFMT_D16_LOCKABLE : D3DFMT_D16;
        HR(IDirect3DDevice8_CreateDepthStencilSurface(dev, 16, 16, depth, D3DMULTISAMPLE_NONE, &s), D3D_OK);
        check_surface_lock(s, lock);
    }
    /* Unlocking an idle texture differs from unlocking its level. */
    for (UINT i = 0; i < 4; i++) {
        D3DPOOL pool = (D3DPOOL)i;
        IDirect3DTexture8 *t = NULL;
        IDirect3DSurface8 *s = NULL;
        HR(IDirect3DDevice8_CreateTexture(dev, 16, 16, 1, 0, D3DFMT_A8R8G8B8, pool, &t), D3D_OK);
        HR(IDirect3DTexture8_GetSurfaceLevel(t, 0, &s), D3D_OK);
        HR(IDirect3DTexture8_UnlockRect(t, 0), i < 2 ? D3DERR_DRIVERINTERNALERROR : D3D_OK);
        HR(IDirect3DSurface8_UnlockRect(s), pool < D3DPOOL_SYSTEMMEM ? D3DERR_INVALIDCALL : D3D_OK);
        IDirect3DSurface8_Release(s);
        IDirect3DTexture8_Release(t);
    }
    note("Cube face, render target and depth surface locks: PASS");
}

/* DirectX 8.1 REF on Windows 98 SE. */
static void t_resource_creation(void)
{
    IDirect3DSurface8 *image = (void *)0xdeadbeef;
    HR(IDirect3DDevice8_CreateImageSurface(dev, 64, 64, D3DFMT_UNKNOWN, &image), D3DERR_INVALIDCALL);
    CHECK(!image, "unknown image format left a pointer");
    DWORD usage = D3DUSAGE_DYNAMIC | D3DUSAGE_RENDERTARGET;
    IDirect3DTexture8 *tex = (void *)0xdeadbeef;
    IDirect3DCubeTexture8 *cube = (void *)0xdeadbeef;
    HR(IDirect3DDevice8_CreateTexture(dev, 64, 64, 1, usage, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &tex), D3DERR_INVALIDCALL);
    HR(IDirect3DDevice8_CreateCubeTexture(dev, 64, 1, usage, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &cube), D3DERR_INVALIDCALL);
    CHECK(!tex && !cube, "dynamic render targets returned pointers");
    for (UINT p = 0; p < 4; p++) {
        D3DPOOL pool = (D3DPOOL)p;
        HRESULT odd = pool == D3DPOOL_SCRATCH ? D3D_OK : D3DERR_INVALIDCALL;
        IDirect3DVolumeTexture8 *v = NULL;
        /* SE Rage Pro HAL, which like our device has no P8 rendering. */
        if (on_w98rw) {
            HRESULT want = pool == D3DPOOL_SCRATCH ? D3D_OK : D3DERR_INVALIDCALL;
            tex = (void *)0xdeadbeef;
            cube = (void *)0xdeadbeef;
            v = (void *)0xdeadbeef;
            HR(IDirect3DDevice8_CreateTexture(dev, 64, 64, 1, 0, D3DFMT_P8, pool, &tex), want);
            HR(IDirect3DDevice8_CreateCubeTexture(dev, 64, 1, 0, D3DFMT_P8, pool, &cube), want);
            HR(IDirect3DDevice8_CreateVolumeTexture(dev, 64, 64, 1, 1, 0, D3DFMT_P8, pool, &v), want);
            if (want == D3D_OK) {
                CHECK(tex && cube && v, "missing scratch P8 texture");
                IDirect3DTexture8_Release(tex);
                IDirect3DCubeTexture8_Release(cube);
                IDirect3DVolumeTexture8_Release(v);
            } else
                CHECK(!tex && !cube && !v, "unsupported P8 returned a pointer");
            v = NULL;
        }
        HR(IDirect3DDevice8_CreateCubeTexture(dev, 3, 1, 0, D3DFMT_X8R8G8B8, pool, &cube), odd);
        if (cube)
            IDirect3DCubeTexture8_Release(cube);
        HR(IDirect3DDevice8_CreateVolumeTexture(dev, 2, 2, 3, 1, 0, D3DFMT_X8R8G8B8, pool, &v), odd);
        if (v)
            IDirect3DVolumeTexture8_Release(v);
        for (int dynamic = 0; dynamic < 2; dynamic++) {
            DWORD flags = dynamic ? D3DUSAGE_DYNAMIC : 0;
            HRESULT want = dynamic && (pool == D3DPOOL_MANAGED || pool == D3DPOOL_SCRATCH) ? D3DERR_INVALIDCALL : D3D_OK;
            HR(IDirect3DDevice8_CreateVolumeTexture(dev, 16, 16, 1, 1, flags, D3DFMT_A8R8G8B8, pool, &v), want);
            if (FAILED(want))
                continue;
            IDirect3DVolume8 *level = NULL;
            HR(IDirect3DVolumeTexture8_GetVolumeLevel(v, 0, &level), D3D_OK);
            D3DVOLUME_DESC desc;
            HR(IDirect3DVolume8_GetDesc(level, &desc), D3D_OK);
            CHECK(desc.Usage == flags && desc.Pool == pool && desc.Depth == 1, "volume description");
            D3DLOCKED_BOX box;
            HRESULT lock = pool == D3DPOOL_DEFAULT && !dynamic ? D3DERR_INVALIDCALL : D3D_OK;
            HR(IDirect3DVolume8_LockBox(level, &box, NULL, 0), lock);
            HR(IDirect3DVolume8_UnlockBox(level), lock);
            IDirect3DVolume8_Release(level);
            IDirect3DVolumeTexture8_Release(v);
        }
    }
    note("Surface and volume creation: PASS");
}
static void t_block_cubes(void)
{
    static const D3DFORMAT formats[] = { D3DFMT_DXT1, D3DFMT_DXT2, D3DFMT_DXT3, D3DFMT_DXT4,
                                        D3DFMT_DXT5, D3DFMT_YUY2, D3DFMT_UYVY };
    for (UINT i = 0; i < 7; i++) {
        for (UINT edge = 1; edge <= 8; edge++) {
            IDirect3DCubeTexture8 *cube = NULL;
            HRESULT want = i < 5 && edge % 4 ? D3DERR_INVALIDCALL : D3D_OK;
            HR(IDirect3DDevice8_CreateCubeTexture(dev, edge, 1, 0, formats[i], D3DPOOL_SCRATCH, &cube), want);
            if (!cube)
                continue;
            D3DLOCKED_RECT lr;
            HR(IDirect3DCubeTexture8_LockRect(cube, D3DCUBEMAP_FACE_NEGATIVE_Y, 0, &lr, NULL, 0), D3D_OK);
            CHECK(lr.Pitch > 0 && lr.pBits, "scratch cube data");
            HR(IDirect3DCubeTexture8_UnlockRect(cube, D3DCUBEMAP_FACE_NEGATIVE_Y, 0), D3D_OK);
            IDirect3DCubeTexture8_Release(cube);
        }
    }
    note("Scratch block cubes: PASS");
}

static void t_texture(void)
{
    set_camera();
    IDirect3DTexture8 *t = NULL;
    HR(IDirect3DDevice8_CreateTexture(dev, 8, 8, 0, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &t), D3D_OK);
    CHECK(IDirect3DTexture8_GetLevelCount(t) == 4, "mip levels %u", (unsigned)IDirect3DTexture8_GetLevelCount(t));
    D3DSURFACE_DESC sd;
    HR(IDirect3DTexture8_GetLevelDesc(t, 1, &sd), D3D_OK);
    CHECK(sd.Width == 4 && sd.Height == 4 && sd.Format == D3DFMT_A8R8G8B8, "level 1 desc");
    HR(IDirect3DTexture8_GetLevelDesc(t, 3, &sd), D3D_OK);
    CHECK(sd.Width == 1 && sd.Height == 1, "last mip level");
    HR(IDirect3DTexture8_GetLevelDesc(t, 4, &sd), D3DERR_INVALIDCALL);
    IDirect3DTexture8_SetLOD(t, 100);
    CHECK(IDirect3DTexture8_GetLOD(t) == 3, "managed LOD limit");
    IDirect3DTexture8_SetLOD(t, 0);
    D3DLOCKED_RECT lr;
    HR(IDirect3DTexture8_LockRect(t, 0, &lr, NULL, 0), D3D_OK);
    /* quadrants: red, green / blue, white */
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++)
            ((DWORD *)((BYTE *)lr.pBits + y * lr.Pitch))[x] =
                y < 4 ? (x < 4 ? 0xFFFF0000 : 0xFF00FF00) : (x < 4 ? 0xFF0000FF : 0xFFFFFFFF);
    HR(IDirect3DTexture8_UnlockRect(t, 0), D3D_OK);
    IDirect3DSurface8 *lv = NULL;
    HR(IDirect3DTexture8_GetSurfaceLevel(t, 0, &lv), D3D_OK);
    IDirect3DTexture8 *cont = NULL;
    HR(IDirect3DSurface8_GetContainer(lv, &IID_IDirect3DTexture8, (void **)&cont), D3D_OK);
    CHECK(cont == t, "GetContainer");
    IDirect3DTexture8_Release(cont);
    IDirect3DSurface8_Release(lv);
    HR(IDirect3DDevice8_SetTexture(dev, 0, (IDirect3DBaseTexture8 *)t), D3D_OK);
    HR(IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_MODULATE), D3D_OK);
    HR(IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_MAGFILTER, D3DTEXF_POINT), D3D_OK);
    HR(IDirect3DDevice8_SetTextureStageState(dev, 0, D3DTSS_MINFILTER, D3DTEXF_POINT), D3D_OK);
    DWORD v;
    HR(IDirect3DDevice8_GetTextureStageState(dev, 0, D3DTSS_MAGFILTER, &v), D3D_OK);
    CHECK(v == D3DTEXF_POINT, "GetTextureStageState");
    struct tv q[4] = {
        { -2, 2, 5, 0xFFFFFFFF, 0, 0 }, { 2, 2, 5, 0xFFFFFFFF, 1, 0 },
        { -2, -2, 5, 0xFFFFFFFF, 0, 1 }, { 2, -2, 5, 0xFFFFFFFF, 1, 1 },
    };
    HR(IDirect3DDevice8_SetVertexShader(dev, TV_FVF), D3D_OK);
    clear(0);
    scene(1);
    HR(IDirect3DDevice8_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, q, sizeof q[0]), D3D_OK);
    scene(0);
    /* the quad spans 320 +- 96 and 240 +- 96 */
    PX(320 - 48, 240 - 48, 0xFF0000, 8);
    PX(320 + 48, 240 - 48, 0x00FF00, 8);
    PX(320 - 48, 240 + 48, 0x0000FF, 8);
    PX(320 + 48, 240 + 48, 0xFFFFFF, 8);
    HR(IDirect3DDevice8_SetTexture(dev, 0, NULL), D3D_OK);
    CHECK(IDirect3DTexture8_Release(t) == 0, "texture references");
}

/* -------------------------------------------------------- vertex shaders */

#define VS11 0xFFFE0101u
#define END 0x0000FFFFu
#define DST(t, n, m) (0x80000000u | ((DWORD)(t) & 7) << 28 | ((DWORD)(t) & 0x18) << 8 | (DWORD)(m) << 16 | (DWORD)(n))
#define SRC(t, n, sw) (0x80000000u | ((DWORD)(t) & 7) << 28 | ((DWORD)(t) & 0x18) << 8 | (DWORD)(sw) << 16 | (DWORD)(n))
#define NEG (1u << 24)
#define RELA 0x2000u
enum { RT_TEMP, RT_INPUT, RT_CONST, RT_ADDR, RT_RASTOUT, RT_ATTROUT, RT_TEXCRDOUT };
#define XYZW 0xE4
#define XXXX 0x00
#define ZZZZ 0xAA
#define WZYX 0x1B
enum { OP_MOV = 1, OP_ADD, OP_SUB, OP_MAD, OP_MUL, OP_RCP, OP_RSQ, OP_DP3, OP_DP4, OP_MIN, OP_MAX, OP_SLT, OP_SGE,
       OP_M4x4 = 20 };

static DWORD mkvs(const DWORD *code)
{
    static const DWORD decl[] = { D3DVSD_STREAM(0), D3DVSD_REG(0, D3DVSDT_FLOAT3), D3DVSD_REG(5, D3DVSDT_D3DCOLOR),
                                  D3DVSD_END() };
    DWORD h = 0;
    HR(IDirect3DDevice8_CreateVertexShader(dev, decl, code, &h, 0), D3D_OK);
    CHECK(h & 1, "shader handle %x", (unsigned)h);
    return h;
}

/* c0..c3: the projection, transposed for m4x4 */
static void vs_matrix(void)
{
    D3DMATRIX m;
    mat_proj(&m);
    float t[16];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            t[i * 4 + j] = m.m[j][i];
    HR(IDirect3DDevice8_SetVertexShaderConstant(dev, 0, t, 4), D3D_OK);
}

static void vs_tri(const struct cv *v, int n, D3DPRIMITIVETYPE pt, int prims)
{
    clear(0);
    scene(1);
    HR(IDirect3DDevice8_DrawPrimitiveUP(dev, pt, (UINT)prims, v, sizeof v[0]), D3D_OK);
    scene(0);
}

#include "lib/cube.h"

static void t_shaders(void)
{
    HR(IDirect3DDevice8_SetRenderState(dev, D3DRS_LIGHTING, FALSE), D3D_OK);
    HR(IDirect3DDevice8_SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE), D3D_OK);
    vs_matrix();
    /* 1: transform, colour from the vertex */
    static const DWORD s1[] = {
        VS11, OP_M4x4, DST(RT_RASTOUT, 0, 15), SRC(RT_INPUT, 0, XYZW), SRC(RT_CONST, 0, XYZW),
        OP_MOV, DST(RT_ATTROUT, 0, 15), SRC(RT_INPUT, 5, XYZW), END,
    };
    DWORD h1 = mkvs(s1);
    HR(IDirect3DDevice8_SetVertexShader(dev, h1), D3D_OK);
    struct cv tri[3] = { { -1, -1, 5, 0xFF00FFFF }, { 1, -1, 5, 0xFF00FFFF }, { 0, 1, 5, 0xFF00FFFF } };
    vs_tri(tri, 3, D3DPT_TRIANGLELIST, 1);
    PX(320, 240, 0x00FFFF, 8);
    PX(320, 120, 0x000000, 8);
    DWORD got = 0;
    HR(IDirect3DDevice8_GetVertexShader(dev, &got), D3D_OK);
    CHECK(got == h1, "GetVertexShader");
    DWORD size = 0;
    HR(IDirect3DDevice8_GetVertexShaderFunction(dev, h1, NULL, &size), D3D_OK);
    CHECK(size == sizeof s1, "shader function size %u", (unsigned)size);

    /* 2: arithmetic: oD0 = (rcp(4), 0.5, min(0.5, 0.125), 1) */
    static const float c5[4] = { 0.25f, 0.5f, 0.125f, 1 }, c6[4] = { 2, 1, 4, 1 };
    HR(IDirect3DDevice8_SetVertexShaderConstant(dev, 5, c5, 1), D3D_OK);
    HR(IDirect3DDevice8_SetVertexShaderConstant(dev, 6, c6, 1), D3D_OK);
    static const DWORD s2[] = {
        VS11, OP_M4x4, DST(RT_RASTOUT, 0, 15), SRC(RT_INPUT, 0, XYZW), SRC(RT_CONST, 0, XYZW),
        OP_MUL, DST(RT_TEMP, 1, 15), SRC(RT_CONST, 5, XYZW), SRC(RT_CONST, 6, XYZW),     /* (0.5, 0.5, 0.5, 1) */
        OP_RCP, DST(RT_TEMP, 2, 1), SRC(RT_CONST, 6, ZZZZ),                                /* 0.25 */
        OP_MIN, DST(RT_TEMP, 1, 4), SRC(RT_TEMP, 1, XYZW), SRC(RT_CONST, 5, XYZW),       /* z: 0.125 */
        OP_MOV, DST(RT_ATTROUT, 0, 15), SRC(RT_TEMP, 1, XYZW),
        OP_MOV, DST(RT_ATTROUT, 0, 1), SRC(RT_TEMP, 2, XXXX), END,
    };
    DWORD h2 = mkvs(s2);
    HR(IDirect3DDevice8_SetVertexShader(dev, h2), D3D_OK);
    vs_tri(tri, 3, D3DPT_TRIANGLELIST, 1);
    PX(320, 240, 0x408020, 10);

    /* 3: negation and swizzle: -c12.wzyx with c12 = (-1, -0.5, -0.25, 0) */
    static const float c12[4] = { -1, -0.5f, -0.25f, 0 };
    HR(IDirect3DDevice8_SetVertexShaderConstant(dev, 12, c12, 1), D3D_OK);
    static const DWORD s3[] = {
        VS11, OP_M4x4, DST(RT_RASTOUT, 0, 15), SRC(RT_INPUT, 0, XYZW), SRC(RT_CONST, 0, XYZW),
        OP_MOV, DST(RT_ATTROUT, 0, 15), SRC(RT_CONST, 12, WZYX) | NEG, END,
    };
    DWORD h3 = mkvs(s3);
    HR(IDirect3DDevice8_SetVertexShader(dev, h3), D3D_OK);
    vs_tri(tri, 3, D3DPT_TRIANGLELIST, 1);
    PX(320, 240, 0x004080, 10);

    /* 4: relative addressing: a0.x = c8.x = 2, oD0 = c[a0.x + 9] = c11 */
    static const float c8[4] = { 2, 0, 0, 0 }, c9[4] = { 1, 0, 0, 1 }, c11[4] = { 0, 1, 0, 1 };
    HR(IDirect3DDevice8_SetVertexShaderConstant(dev, 8, c8, 1), D3D_OK);
    HR(IDirect3DDevice8_SetVertexShaderConstant(dev, 9, c9, 1), D3D_OK);
    HR(IDirect3DDevice8_SetVertexShaderConstant(dev, 11, c11, 1), D3D_OK);
    static const DWORD s4[] = {
        VS11, OP_M4x4, DST(RT_RASTOUT, 0, 15), SRC(RT_INPUT, 0, XYZW), SRC(RT_CONST, 0, XYZW),
        OP_MOV, DST(RT_ADDR, 0, 1), SRC(RT_CONST, 8, XXXX),
        OP_MOV, DST(RT_ATTROUT, 0, 15), SRC(RT_CONST, 9, XYZW) | RELA, END,
    };
    DWORD h4 = mkvs(s4);
    HR(IDirect3DDevice8_SetVertexShader(dev, h4), D3D_OK);
    vs_tri(tri, 3, D3DPT_TRIANGLELIST, 1);
    PX(320, 240, 0x00FF00, 8);
    float rb[4];
    HR(IDirect3DDevice8_GetVertexShaderConstant(dev, 11, rb, 1), D3D_OK);
    CHECK(rb[1] == 1 && rb[0] == 0, "GetVertexShaderConstant");

    /* 5: a triangle through the near plane: only its front part is drawn */
    HR(IDirect3DDevice8_SetVertexShader(dev, h1), D3D_OK);
    struct cv cut[3] = { { -2, -1, 5, 0xFFFFFF00 }, { 2, -1, 5, 0xFFFFFF00 }, { 0, 3, -5, 0xFFFFFF00 } };
    vs_tri(cut, 3, D3DPT_TRIANGLELIST, 1);
    PX(320, 240, 0xFFFF00, 8);
    PX(320, 200, 0xFFFF00, 8);
    PX(320, 40, 0x000000, 8);
    PX(320, 300, 0x000000, 8);

    /* 6: a strip and a fan through the shader */
    struct cv quad[4] = { { -1, -1, 5, 0xFF0000FF }, { -1, 1, 5, 0xFF0000FF }, { 1, -1, 5, 0xFF0000FF }, { 1, 1, 5, 0xFF0000FF } };
    vs_tri(quad, 4, D3DPT_TRIANGLESTRIP, 2);
    PX(320 - 40, 240 - 40, 0x0000FF, 8);
    PX(320 + 40, 240 + 40, 0x0000FF, 8);
    struct cv fan[4] = { { -1, -1, 5, 0xFFFF00FF }, { -1, 1, 5, 0xFFFF00FF }, { 1, 1, 5, 0xFFFF00FF }, { 1, -1, 5, 0xFFFF00FF } };
    vs_tri(fan, 4, D3DPT_TRIANGLEFAN, 2);
    PX(320 - 40, 240 + 40, 0xFF00FF, 8);
    PX(320 + 40, 240 - 40, 0xFF00FF, 8);

    /* bad shaders are refused */
    static const DWORD bad[] = { 0xFFFE0300, END };
    DWORD hb = 0;
    static const DWORD decl[] = { D3DVSD_STREAM(0), D3DVSD_REG(0, D3DVSDT_FLOAT3), D3DVSD_END() };
    HR(IDirect3DDevice8_CreateVertexShader(dev, decl, bad, &hb, 0), D3DERR_INVALIDCALL);
    HR(IDirect3DDevice8_SetVertexShader(dev, 0x12345), D3DERR_INVALIDCALL);
    DWORD ps = 0;
    if (on_w98rw)
        HR(IDirect3DDevice8_CreatePixelShader(dev, s1, &ps), D3DERR_INVALIDCALL);

    HR(IDirect3DDevice8_SetVertexShader(dev, CV_FVF), D3D_OK);
    HR(IDirect3DDevice8_DeleteVertexShader(dev, h1), D3D_OK);
    HR(IDirect3DDevice8_DeleteVertexShader(dev, h2), D3D_OK);
    HR(IDirect3DDevice8_DeleteVertexShader(dev, h3), D3D_OK);
    HR(IDirect3DDevice8_DeleteVertexShader(dev, h4), D3D_OK);
    HR(IDirect3DDevice8_DeleteVertexShader(dev, h4), D3DERR_INVALIDCALL);
}

/* ---------------------------------------------------- state blocks, Reset */

static void t_states(IDirect3D8 *d3d, D3DPRESENT_PARAMETERS *pp)
{
    DWORD v, tok, rec;
    if (on_w98rw) {
        PALETTEENTRY entries[256] = { 0 };
        HR(IDirect3DDevice8_SetPaletteEntries(dev, 1, entries), D3DERR_INVALIDCALL);
        for (UINT i = 0; i < 256; i++)
            entries[i].peFlags = 0xff;
        entries[255].peBlue = 17;
        HR(IDirect3DDevice8_SetPaletteEntries(dev, 1, entries), D3D_OK);
        entries[255].peFlags = 0;
        HR(IDirect3DDevice8_SetPaletteEntries(dev, 1, entries), D3DERR_INVALIDCALL);
        HR(IDirect3DDevice8_SetCurrentTexturePalette(dev, 1), D3D_OK);
        HR(IDirect3DDevice8_GetPaletteEntries(dev, 16, entries), D3D_OK);
        CHECK(!entries[255].peBlue, "unset palette across page boundary");
        HR(IDirect3DDevice8_GetPaletteEntries(dev, 17, entries), D3DERR_INVALIDCALL);
        HR(IDirect3DDevice8_GetPaletteEntries(dev, 1, entries), D3D_OK);
        CHECK(entries[255].peBlue == 17 && entries[255].peFlags == 0xff, "palette contents");
    }
    HR(IDirect3DDevice8_SetRenderState(dev, D3DRS_FOGCOLOR, 0x123456), D3D_OK);
    HR(IDirect3DDevice8_CreateStateBlock(dev, D3DSBT_ALL, &tok), D3D_OK);
    HR(IDirect3DDevice8_SetRenderState(dev, D3DRS_FOGCOLOR, 0x654321), D3D_OK);
    HR(IDirect3DDevice8_ApplyStateBlock(dev, tok), D3D_OK);
    HR(IDirect3DDevice8_GetRenderState(dev, D3DRS_FOGCOLOR, &v), D3D_OK);
    CHECK(v == 0x123456, "state block restore %x", (unsigned)v);
    HR(IDirect3DDevice8_BeginStateBlock(dev), D3D_OK);
    HR(IDirect3DDevice8_SetRenderState(dev, D3DRS_AMBIENT, 0x00808080), D3D_OK);
    HR(IDirect3DDevice8_EndStateBlock(dev, &rec), D3D_OK);
    HR(IDirect3DDevice8_GetRenderState(dev, D3DRS_AMBIENT, &v), D3D_OK);
    CHECK(v != 0x00808080, "recording changed the state");
    HR(IDirect3DDevice8_ApplyStateBlock(dev, rec), D3D_OK);
    HR(IDirect3DDevice8_GetRenderState(dev, D3DRS_AMBIENT, &v), D3D_OK);
    CHECK(v == 0x00808080, "recorded block");
    HR(IDirect3DDevice8_DeleteStateBlock(dev, tok), D3D_OK);
    HR(IDirect3DDevice8_DeleteStateBlock(dev, rec), D3D_OK);
    HR(IDirect3DDevice8_ApplyStateBlock(dev, tok), D3DERR_INVALIDCALL);

    HR(IDirect3DDevice8_TestCooperativeLevel(dev), D3D_OK);
    HR(IDirect3DDevice8_Reset(dev, pp), D3D_OK);
    HR(IDirect3DDevice8_GetRenderState(dev, D3DRS_AMBIENT, &v), D3D_OK);
    CHECK(v == 0, "Reset kept the state");
    clear(0x00FF00);
    PX(5, 5, 0x00FF00, 8);
    for (int i = 0; i < 3; i++) {
        clear(i & 1 ? 0xFF : 0xFF0000);
        HR(IDirect3DDevice8_Present(dev, NULL, NULL, NULL, NULL), D3D_OK);
    }
    D3DRASTER_STATUS rs;
    HR(IDirect3DDevice8_GetRasterStatus(dev, &rs), D3D_OK);
    IDirect3D8 *back = NULL;
    HR(IDirect3DDevice8_GetDirect3D(dev, &back), D3D_OK);
    CHECK(back == d3d, "GetDirect3D");
    IDirect3D8_Release(back);
    IDirect3DSurface8 *z = NULL;
    HR(IDirect3DDevice8_GetDepthStencilSurface(dev, &z), D3D_OK);
    D3DSURFACE_DESC sd;
    HR(IDirect3DSurface8_GetDesc(z, &sd), D3D_OK);
    CHECK(sd.Format == D3DFMT_D16 && sd.Width == W, "depth buffer desc");
    IDirect3DSurface8_Release(z);
}

/* A program asks for one of the two 16-bit formats. The screen may have
 * the other one: the buffer is still in the program's format, and what
 * Present shows has its colours. The device returns with *pp. */
static void t_formats(D3DPRESENT_PARAMETERS *pp)
{
    static const D3DFORMAT f[2] = { D3DFMT_R5G6B5, D3DFMT_X1R5G5B5 };
    static const DWORD col[4] = { 0xFF0000, 0x00FF00, 0x0000FF, 0x808080 };
    D3DFORMAT was = back_fmt;
    for (int i = 0; i < 2; i++)
        for (int copy = 0; copy < 2; copy++) {
            D3DPRESENT_PARAMETERS q = *pp;
            q.BackBufferFormat = f[i];
            q.SwapEffect = copy ? D3DSWAPEFFECT_COPY : D3DSWAPEFFECT_FLIP;
            q.FullScreen_PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
            HR(IDirect3DDevice8_Reset(dev, &q), D3D_OK);
            back_fmt = f[i];
            IDirect3DSurface8 *bb = NULL, *img = NULL;
            HR(IDirect3DDevice8_GetBackBuffer(dev, 0, D3DBACKBUFFER_TYPE_MONO, &bb), D3D_OK);
            D3DSURFACE_DESC sd;
            HR(IDirect3DSurface8_GetDesc(bb, &sd), D3D_OK);
            CHECK(sd.Format == f[i], "the back buffer's format is %u, want %u", (unsigned)sd.Format, (unsigned)f[i]);
            IDirect3DSurface8_Release(bb);
            clear(0);
            for (int k = 0; k < 4; k++) {
                D3DRECT r = { k * W / 4, 0, (k + 1) * W / 4, H };
                HR(IDirect3DDevice8_Clear(dev, 1, &r, D3DCLEAR_TARGET, col[k], 1.0f, 0), D3D_OK);
                PX(k * W / 4 + 80, 240, col[k], 8);
            }
            HR(IDirect3DDevice8_Present(dev, NULL, NULL, NULL, NULL), D3D_OK);
            HR(IDirect3DDevice8_CreateImageSurface(dev, W, H, D3DFMT_A8R8G8B8, &img), D3D_OK);
            HR(IDirect3DDevice8_GetFrontBuffer(dev, img), D3D_OK);
            D3DLOCKED_RECT lr;
            HR(IDirect3DSurface8_LockRect(img, &lr, NULL, D3DLOCK_READONLY), D3D_OK);
            for (int k = 0; k < 4; k++)
                for (int y = 0; y < H; y += H - 1) {
                    DWORD c = ((DWORD *)((BYTE *)lr.pBits + y * lr.Pitch))[k * W / 4 + 81] & 0xFFFFFF;
                    CHECK(near_col(c, col[k], 8), "format %u, copy %d: the screen shows %x, want %x", (unsigned)f[i], copy,
                          (unsigned)c, (unsigned)col[k]);
                }
            IDirect3DSurface8_UnlockRect(img);
            IDirect3DSurface8_Release(img);
            DWORD t0 = GetTickCount(), shown = 0, ms;
            do {
                HR(IDirect3DDevice8_Present(dev, NULL, NULL, NULL, NULL), D3D_OK);
                shown++;
            } while ((ms = GetTickCount() - t0) < 300);
            note("speed Present 640x480, %s, %s: %u us", i ? "5-5-5" : "5-6-5", copy ? "copy" : "flip", (unsigned)(ms * 1000 / shown));
        }
    HR(IDirect3DDevice8_Reset(dev, pp), D3D_OK);
    back_fmt = was;
}

/* --------------------------------------------------------------- speed */

#define GRID 24                     /* GRID x GRID quads, 2 triangles each */

static void t_speed(void)
{
    struct cv *v = (struct cv *)HeapAlloc(GetProcessHeap(), 0, sizeof *v * (GRID + 1) * (GRID + 1));
    WORD *ix = (WORD *)HeapAlloc(GetProcessHeap(), 0, 2 * 6 * GRID * GRID);
    CHECK(v && ix, "memory");
    for (int y = 0; y <= GRID; y++)
        for (int x = 0; x <= GRID; x++) {
            struct cv *p = &v[y * (GRID + 1) + x];
            p->x = -2.6f + 5.2f * x / GRID;
            p->y = -2.0f + 4.0f * y / GRID;
            p->z = 5;
            p->c = 0xFF000000 | (DWORD)(x * 10) << 16 | (DWORD)(y * 10);
        }
    int k = 0;
    for (int y = 0; y < GRID; y++)
        for (int x = 0; x < GRID; x++) {
            WORD a = (WORD)(y * (GRID + 1) + x);
            ix[k++] = a; ix[k++] = a + 1; ix[k++] = (WORD)(a + GRID + 1);
            ix[k++] = (WORD)(a + GRID + 1); ix[k++] = a + 1; ix[k++] = (WORD)(a + GRID + 2);
        }
    set_camera();
    vs_matrix();
    static const DWORD s1[] = {
        VS11, OP_M4x4, DST(RT_RASTOUT, 0, 15), SRC(RT_INPUT, 0, XYZW), SRC(RT_CONST, 0, XYZW),
        OP_MOV, DST(RT_ATTROUT, 0, 15), SRC(RT_INPUT, 5, XYZW), END,
    };
    DWORD hs = mkvs(s1);
    const char *what[2] = { "fixed function", "vertex shader 1.1" };
    for (int pass = 0; pass < 2; pass++) {
        HR(IDirect3DDevice8_SetVertexShader(dev, pass ? hs : CV_FVF), D3D_OK);
        DWORD t0 = GetTickCount(), n = 0, ms;
        do {
            scene(1);
            HR(IDirect3DDevice8_DrawIndexedPrimitiveUP(dev, D3DPT_TRIANGLELIST, 0, (GRID + 1) * (GRID + 1),
                                                       2 * GRID * GRID, ix, D3DFMT_INDEX16, v, sizeof *v), D3D_OK);
            scene(0);
            n++;
        } while ((ms = GetTickCount() - t0) < 400);
        DWORD tris = n * 2 * GRID * GRID;
        note("speed %s, transformed triangles 640x480x16: %u per second", what[pass],
             (unsigned)(tris * 1000 / (ms ? ms : 1)));
    }
    HR(IDirect3DDevice8_SetVertexShader(dev, CV_FVF), D3D_OK);
    HR(IDirect3DDevice8_DeleteVertexShader(dev, hs), D3D_OK);
    HeapFree(GetProcessHeap(), 0, v);
    HeapFree(GetProcessHeap(), 0, ix);
}

/* ---------------------------------------------------------------- demo */

static void t_demo(void)
{
    struct nv cube[36];
    static const float face[6][3] = { { 0, 0, -1 }, { 0, 0, 1 }, { -1, 0, 0 }, { 1, 0, 0 }, { 0, -1, 0 }, { 0, 1, 0 } };
    int k = 0;
    for (int f = 0; f < 6; f++) {
        float n[3] = { face[f][0], face[f][1], face[f][2] };
        float u[3] = { n[1], n[2], n[0] }, w[3] = { n[2], n[0], n[1] };
        float c[4][3];
        for (int i = 0; i < 4; i++) {
            float su = (i & 1) ? 1.0f : -1.0f, sw = (i & 2) ? 1.0f : -1.0f;
            for (int j = 0; j < 3; j++)
                c[i][j] = n[j] + su * u[j] + sw * w[j];
        }
        int order[6] = { 0, 1, 2, 2, 1, 3 };
        for (int i = 0; i < 6; i++) {
            struct nv *p = &cube[k++];
            p->x = c[order[i]][0]; p->y = c[order[i]][1]; p->z = c[order[i]][2];
            p->nx = n[0]; p->ny = n[1]; p->nz = n[2];
        }
    }
    set_camera();
    HR(IDirect3DDevice8_SetRenderState(dev, D3DRS_LIGHTING, TRUE), D3D_OK);
    HR(IDirect3DDevice8_SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE), D3D_OK);
    D3DLIGHT8 l;
    memset(&l, 0, sizeof l);
    l.Type = D3DLIGHT_DIRECTIONAL;
    l.Diffuse.r = l.Diffuse.g = l.Diffuse.b = 1;
    l.Direction.x = 0.3f; l.Direction.y = -0.5f; l.Direction.z = 0.8f;
    HR(IDirect3DDevice8_SetLight(dev, 0, &l), D3D_OK);
    HR(IDirect3DDevice8_LightEnable(dev, 0, TRUE), D3D_OK);
    D3DMATERIAL8 m;
    memset(&m, 0, sizeof m);
    m.Diffuse.r = 0.3f; m.Diffuse.g = 0.6f; m.Diffuse.b = 1; m.Diffuse.a = 1;
    m.Ambient = m.Diffuse;
    HR(IDirect3DDevice8_SetMaterial(dev, &m), D3D_OK);
    HR(IDirect3DDevice8_SetRenderState(dev, D3DRS_AMBIENT, 0x00202020), D3D_OK);
    HR(IDirect3DDevice8_SetVertexShader(dev, NV_FVF), D3D_OK);
    DWORD t0 = GetTickCount();
    float a = 0;
    while (GetTickCount() - t0 < 5000) {
        float s, c;
        __asm__("fsincos" : "=t"(c), "=u"(s) : "0"(a));
        D3DMATRIX w;
        mat_id(&w);
        w._11 = c; w._13 = -s; w._31 = s; w._33 = c;
        w._41 = 0; w._42 = 0; w._43 = 5;
        D3DMATRIX r;
        mat_id(&r);
        r._22 = 0.8f; r._23 = 0.6f; r._32 = -0.6f; r._33 = 0.8f;
        D3DMATRIX t;
        for (int i = 0; i < 4; i++)
            for (int j = 0; j < 4; j++)
                t.m[i][j] = r.m[i][0] * w.m[0][j] + r.m[i][1] * w.m[1][j] + r.m[i][2] * w.m[2][j] + r.m[i][3] * w.m[3][j];
        HR(IDirect3DDevice8_SetTransform(dev, D3DTS_WORLD, &t), D3D_OK);
        clear(0x101030);
        scene(1);
        HR(IDirect3DDevice8_DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 12, cube, sizeof cube[0]), D3D_OK);
        scene(0);
        HR(IDirect3DDevice8_Present(dev, NULL, NULL, NULL, NULL), D3D_OK);
        pump();
        a += 0.05f;
    }
}

/* ---------------------------------------------------------------- main */

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM wp, LPARAM lp) { return DefWindowProcA(h, m, wp, lp); }

void __stdcall start(void)
{
    test_start();
    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "d3d8test";
    wc.hbrBackground = GetStockObject(BLACK_BRUSH);
    RegisterClassA(&wc);
    win = CreateWindowExA(0, "d3d8test", "D3D8TEST", WS_POPUP | WS_VISIBLE, 0, 0, W, H, NULL, NULL, wc.hInstance, NULL);
    CHECK(win != NULL, "CreateWindow");
    pump();

    IDirect3D8 *d3d = Direct3DCreate8(D3D_SDK_VERSION);
    CHECK(d3d != NULL, "Direct3DCreate8");
    t_adapter(d3d);
    t_modes(d3d);
    if (on_w98rw) {
        t_device_window(d3d, FALSE, 8);
        t_device_window(d3d, TRUE, 8);
        t_device_window(d3d, FALSE, 16);
        t_device_window(d3d, TRUE, 32);
    }
    D3DPRESENT_PARAMETERS pp;
    dev = gdev = make_device(d3d, &pp);
    if (on_w98rw) {
        HR(IDirect3DDevice8_SetCursorProperties(dev, 0, 0, NULL), D3DERR_INVALIDCALL);
        CHECK(!IDirect3DDevice8_ShowCursor(dev, TRUE), "cursor initially visible");
        CHECK(!IDirect3DDevice8_ShowCursor(dev, FALSE), "a cursor without an image is visible");
    }
    t_clear_tl();
    t_buffers();
    t_light();
    t_storage();
    t_cpu_cubes();
    t_odd_textures();
    t_texture_locks();
    t_cpu_mips();
    t_surface_locks();
    t_resource_creation();
    t_block_cubes();
    t_texture();
    t_shaders();
    t_cube();
    t_states(d3d, &pp);
    t_formats(&pp);
    t_speed();
    if (!test_mode)
        t_demo();
    gdev = NULL;
    ULONG left = IDirect3DDevice8_Release(dev);
    CHECK(left == 0, "device references left: %u", (unsigned)left);
    CHECK(IDirect3D8_Release(d3d) == 0, "Direct3D references");
    pump();
    /* the desktop is back: GDI can draw */
    HDC dc = GetDC(NULL);
    CHECK(dc != NULL, "GetDC after the device");
    ReleaseDC(NULL, dc);
    DestroyWindow(win);
    note("%d checks", check_no);
    note("PASS");
    finish(0);
}
