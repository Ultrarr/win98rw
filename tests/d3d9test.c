/* D3D9TEST.EXE - Direct3D 9 checks for win98rw's D3D9.DLL (stage DX-8):
 * the adapter, formats and caps; a full screen device with its implicit
 * swap chain; clears, fixed function drawing from vertex and index buffers
 * with stream offsets and a base vertex index, vertex declarations with
 * two streams, lighting, samplers and mipmap generation, surface copies
 * (ColorFill, StretchRect, UpdateSurface, GetRenderTargetData, GetDC,
 * render target textures), cube maps, vertex shaders 1.1 and 2.0 (dcl, rep, loop,
 * if/else on boolean constants), state block objects, scissor, queries,
 * Reset and Present; then speed numbers for the 2.0 shader path.
 *
 * Imports only D3D9, USER32, GDI32 and KERNEL32 and runs on Windows 98
 * with DirectX 9 too, for comparison: there it writes D3D9TEST.LOG
 * instead of the debug console. "D3D9TEST /T" runs the checks and exits;
 * without /T it also shows a spinning shaded cube for a few seconds. The
 * exit code is the failed check, 0 = pass.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <d3d9.h>
#define TEST "D3D9TEST"
#define TEST_SCREEN
static IDirect3DDevice9 *gdev;
#define TEST_CLEANUP if (gdev) IDirect3DDevice9_Release(gdev)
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

static IDirect3DDevice9 *dev;
static D3DFORMAT back_fmt;
static D3DFORMAT fmt16;             /* the 16-bit format listed for 640x480 */

/* the colour at (x, y) of the back buffer as 0xRRGGBB */
static DWORD px(int x, int y)
{
    IDirect3DSurface9 *bb = NULL;
    HR(IDirect3DDevice9_GetBackBuffer(dev, 0, 0, D3DBACKBUFFER_TYPE_MONO, &bb), D3D_OK);
    D3DLOCKED_RECT lr;
    RECT r = { x, y, x + 1, y + 1 };
    HR(IDirect3DSurface9_LockRect(bb, &lr, &r, D3DLOCK_READONLY), D3D_OK);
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
    IDirect3DSurface9_UnlockRect(bb);
    IDirect3DSurface9_Release(bb);
    return c;
}

#define PX(x, y, want, tol) do { DWORD c_ = px(x, y); CHECK(near_col(c_, want, tol), "pixel %d,%d is %x, want %x", x, y, (unsigned)c_, (unsigned)(want)); } while (0)

static void clear(DWORD c)
{
    HR(IDirect3DDevice9_Clear(dev, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, c, 1.0f, 0), D3D_OK);
}

static void scene(int begin)
{
    if (begin)
        HR(IDirect3DDevice9_BeginScene(dev), D3D_OK);
    else
        HR(IDirect3DDevice9_EndScene(dev), D3D_OK);
}

#define TLV_FVF (D3DFVF_XYZRHW | D3DFVF_DIFFUSE)
struct cv { float x, y, z; DWORD c; };
#define CV_FVF (D3DFVF_XYZ | D3DFVF_DIFFUSE)
struct nv { float x, y, z, nx, ny, nz; };
#define NV_FVF (D3DFVF_XYZ | D3DFVF_NORMAL)
struct tv { float x, y, z; DWORD c; float u, v; };
#define TV_FVF (D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1)

/* DirectX 9.0c exports this COM interface separately from IDirect3D9. */
typedef HRESULT (WINAPI *diagnostic_fn)(const char *, int, DWORD_PTR, DWORD_PTR, const char *, void *);
struct validation;
struct validation_ops {
    HRESULT (WINAPI *query)(struct validation *, REFIID, void **);
    ULONG (WINAPI *addref)(struct validation *);
    ULONG (WINAPI *release)(struct validation *);
    HRESULT (WINAPI *begin)(struct validation *, diagnostic_fn, void *, DWORD_PTR);
    HRESULT (WINAPI *instruction)(struct validation *, const char *, int, const DWORD *, UINT);
    HRESULT (WINAPI *end)(struct validation *);
};
struct validation { const struct validation_ops *vt; };
struct diagnostics {
    UINT count;
    struct { int line; DWORD_PTR level, id; int named; } msg[2];
};

static HRESULT WINAPI diagnostic(const char *file, int line, DWORD_PTR level, DWORD_PTR id, const char *text, void *ctx)
{
    struct diagnostics *d = ctx;
    if (d->count < 2) {
        d->msg[d->count].line = line;
        d->msg[d->count].level = level;
        d->msg[d->count].id = id;
        d->msg[d->count].named = file != NULL;
    }
    d->count++;
    return S_OK;
}

static void t_validator(void)
{
    struct validation *(WINAPI *create)(void) = (void *)GetProcAddress(GetModuleHandleA("d3d9.dll"),
                                                                      "Direct3DShaderValidatorCreate9");
    CHECK(create != NULL, "shader validator factory");
    if (!create)
        return;
    struct validation *v = create(), *other = create();
    CHECK(v && other && v != other, "independent validators");
    if (!v || !other)
        return;
    struct diagnostics log = { 0 }, second = { 0 };
    HR(other->vt->begin(other, diagnostic, &second, 0), S_OK);
    DWORD version = D3DPS_VERSION(3, 0), end = D3DSIO_END;
    static const struct { UINT input, declarations, read, error; } cases[] = {
        { 9, 1, 1, 0 }, { 10, 1, 0, 0x12c }, { 12, 0, 1, 0x167 },
        { 3, 0, 1, 0x3d8 }, { 4, 2, 0, 0x12d }, { 0, 1, 1, 0 }
    };
    for (UINT i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        DWORD input = 0x90000000 | cases[i].input;
        DWORD declare[] = { 0x0200001f, 0x80010005, input | 0x000f0000 };
        DWORD read[] = { 0x02000001, 0x800f0001, input | 0x00e40000 };
        log.count = 0;
        HR(v->vt->begin(v, diagnostic, &log, 0), S_OK);
        HR(v->vt->instruction(v, "shader", 1, &version, 1), S_OK);
        for (UINT j = 0; j < cases[i].declarations; j++)
            HR(v->vt->instruction(v, "shader", 8, declare, 3), S_OK);
        if (cases[i].read)
            HR(v->vt->instruction(v, "shader", 9, read, 3), S_OK);
        HR(v->vt->instruction(v, "shader", 10, &end, 1), S_OK);
        HR(v->vt->end(v), cases[i].error ? E_FAIL : S_OK);
        CHECK(log.count == !!cases[i].error, "case %u diagnostics", i);
        if (cases[i].error) {
            CHECK(log.msg[0].named && log.msg[0].line == (cases[i].read ? 9 : 8), "diagnostic location");
            CHECK(log.msg[0].level == 2 && log.msg[0].id == cases[i].error, "diagnostic id");
        }
    }
    /* A malformed stream fails immediately and this validator cannot restart. */
    DWORD first[] = { 0x02000001, 0x800f0000, 0x90e40000 };
    HR(other->vt->instruction(other, "shader", 7, first, 3), E_FAIL);
    CHECK(second.count == 2 && second.msg[0].id == 0xef && second.msg[1].id == 0xf0, "missing version");
    CHECK(!second.msg[0].named && second.msg[0].line == -1 && second.msg[0].level == 6 &&
          !second.msg[1].named && !second.msg[1].line, "stream diagnostic location");
    HR(other->vt->end(other), E_FAIL);
    second.count = 0;
    HR(other->vt->begin(other, diagnostic, &second, 0), E_FAIL);
    CHECK(second.count == 1 && second.msg[0].id == 0xeb, "restart after stream error");
    CHECK(other->vt->release(other) == 0, "failed validator release");
    HR(v->vt->begin(v, diagnostic, &log, 0), S_OK);
    HR(v->vt->instruction(v, NULL, 0, &version, 1), S_OK);
    HR(v->vt->end(v), E_FAIL);
    CHECK(log.count == 1 && log.msg[0].id == 0xf3, "missing end");
    CHECK(v->vt->release(v) == 0, "validator release");
    note("Shader validator diagnostics: PASS");
}

/* ------------------------------------------------------ adapter checks */

/* These queries also run on SE with DirectX 9.0c without a 3D device. */
static void t_adapter_args(IDirect3D9 *d3d)
{
    const D3DFORMAT f = D3DFMT_X1R5G5B5;
    D3DCAPS9 caps;
    for (UINT i = 0; i < 2; i++) {
        D3DDEVTYPE t = (D3DDEVTYPE)(i * 4);
        DWORD q = 99;
        HR(IDirect3D9_GetDeviceCaps(d3d, 0, t, &caps), D3DERR_INVALIDDEVICE);
        HR(IDirect3D9_CheckDeviceFormatConversion(d3d, 0, t, f, f), D3DERR_INVALIDDEVICE);
        HR(IDirect3D9_CheckDeviceType(d3d, 0, t, f, f, TRUE), D3DERR_INVALIDCALL);
        HR(IDirect3D9_CheckDepthStencilMatch(d3d, 0, t, f, f, D3DFMT_D16), D3DERR_INVALIDCALL);
        HR(IDirect3D9_CheckDeviceFormat(d3d, 0, t, f, 0, D3DRTYPE_TEXTURE, f), D3DERR_INVALIDCALL);
        HR(IDirect3D9_CheckDeviceMultiSampleType(d3d, 0, t, f, TRUE, D3DMULTISAMPLE_NONE, &q), D3DERR_INVALIDCALL);
        CHECK(q == 99, "invalid device changed quality");
    }
    DWORD q = 99;
    HR(IDirect3D9_CheckDeviceMultiSampleType(d3d, 1, D3DDEVTYPE_HAL, f, TRUE, D3DMULTISAMPLE_NONE, &q), D3DERR_INVALIDCALL);
    CHECK(q == 99, "invalid adapter changed quality");
    HR(IDirect3D9_CheckDeviceMultiSampleType(d3d, 0, D3DDEVTYPE_HAL, D3DFMT_UNKNOWN, FALSE,
                                              D3DMULTISAMPLE_4_SAMPLES, &q), D3DERR_INVALIDCALL);
    CHECK(q == 99, "unknown format changed quality");
    for (int i = -1; i <= 17; i++) {
        HRESULT want = i < 0 || i > 16 ? D3DERR_INVALIDCALL : i ? D3DERR_NOTAVAILABLE : D3D_OK;
        q = 99;
        HR(IDirect3D9_CheckDeviceMultiSampleType(d3d, 0, D3DDEVTYPE_HAL, f, FALSE, (D3DMULTISAMPLE_TYPE)i, &q), want);
        CHECK(q == 1, "sample type %d quality %u", i, (unsigned)q);
    }
    note("Adapter argument checks: PASS");
}

static void t_adapter(IDirect3D9 *d3d)
{
    CHECK(IDirect3D9_GetAdapterCount(d3d) == 1, "adapter count");
    D3DADAPTER_IDENTIFIER9 id;
    HR(IDirect3D9_GetAdapterIdentifier(d3d, 0, 0, &id), D3D_OK);
    note("adapter: %s", id.Description);
    D3DDISPLAYMODE dm;
    CHECK(IDirect3D9_GetAdapterModeCount(d3d, 1, D3DFMT_R5G6B5) == 0, "invalid adapter has modes");
    CHECK(IDirect3D9_GetAdapterModeCount(d3d, 0, D3DFMT_P8) == 0, "8-bit modes in D3D9");
    HR(IDirect3D9_EnumAdapterModes(d3d, 0, D3DFMT_P8, 0, &dm), D3DERR_INVALIDCALL);
    const D3DFORMAT formats[] = { D3DFMT_R5G6B5, D3DFMT_X8R8G8B8, D3DFMT_X1R5G5B5 };
    for (UINT j = 0; j < sizeof formats / sizeof formats[0]; j++) {
        D3DFORMAT f = formats[j];
        UINT n = IDirect3D9_GetAdapterModeCount(d3d, 0, f);
        HR(IDirect3D9_EnumAdapterModes(d3d, 0, f, n, &dm), D3DERR_INVALIDCALL);
        for (UINT i = 0; i < n; i++) {
            HR(IDirect3D9_EnumAdapterModes(d3d, 0, f, i, &dm), D3D_OK);
            CHECK(dm.Format == f, "mode format");
            if (f != D3DFMT_X8R8G8B8 && dm.Width == W && dm.Height == H)
                fmt16 = dm.Format;
        }
    }
    CHECK(fmt16 != D3DFMT_UNKNOWN, "no 640x480 mode of 16 bits");
    note("the list has %s at 16 bits", fmt16 == D3DFMT_R5G6B5 ? "5-6-5" : "5-5-5");
    HR(IDirect3D9_EnumAdapterModes(d3d, 0, fmt16, 0, &dm), D3D_OK);
    CHECK(dm.Format == fmt16, "mode format after switching formats");
    HR(IDirect3D9_GetAdapterDisplayMode(d3d, 0, &dm), D3D_OK);
    D3DCAPS9 c;
    HR(IDirect3D9_GetDeviceCaps(d3d, 0, D3DDEVTYPE_HAL, &c), D3D_OK);
    CHECK(c.DeviceType == D3DDEVTYPE_HAL, "caps device type");
    CHECK(c.VertexShaderVersion >= D3DVS_VERSION(2, 0), "vertex shader version %x", (unsigned)c.VertexShaderVersion);
    CHECK(c.MaxVertexShaderConst >= 256, "vertex shader constants");
    CHECK(c.NumSimultaneousRTs >= 1 && c.MaxStreams >= 1 && c.MaxTextureWidth >= 256, "caps limits");
    CHECK(c.VS20Caps.StaticFlowControlDepth >= 1, "VS20Caps");
    if (on_w98rw) {
        CHECK(c.PixelShaderVersion == 0, "pixel shaders reported");
        CHECK(!(c.DevCaps & D3DDEVCAPS_HWTRANSFORMANDLIGHT), "hardware T&L reported");
        CHECK(c.Caps2 & D3DCAPS2_CANAUTOGENMIPMAP, "autogen mipmaps");
    }
    HR(IDirect3D9_GetDeviceCaps(d3d, 0, D3DDEVTYPE_REF, &c), D3DERR_NOTAVAILABLE);
    HR(IDirect3D9_CheckDeviceType(d3d, 0, D3DDEVTYPE_HAL, D3DFMT_R5G6B5, D3DFMT_R5G6B5, FALSE), D3D_OK);
    HR(IDirect3D9_CheckDeviceType(d3d, 0, D3DDEVTYPE_HAL, D3DFMT_R5G6B5, D3DFMT_X8R8G8B8, FALSE), D3DERR_NOTAVAILABLE);
    HR(IDirect3D9_CheckDeviceFormat(d3d, 0, D3DDEVTYPE_HAL, D3DFMT_R5G6B5, 0, D3DRTYPE_TEXTURE, D3DFMT_A8R8G8B8), D3D_OK);
    HR(IDirect3D9_CheckDeviceFormat(d3d, 0, D3DDEVTYPE_HAL, D3DFMT_R5G6B5, D3DUSAGE_RENDERTARGET, D3DRTYPE_TEXTURE,
                                    D3DFMT_R5G6B5), D3D_OK);
    HR(IDirect3D9_CheckDeviceFormat(d3d, 0, D3DDEVTYPE_HAL, D3DFMT_R5G6B5, D3DUSAGE_DEPTHSTENCIL, D3DRTYPE_SURFACE,
                                    D3DFMT_D16), D3D_OK);
    HR(IDirect3D9_CheckDepthStencilMatch(d3d, 0, D3DDEVTYPE_HAL, D3DFMT_R5G6B5, D3DFMT_R5G6B5, D3DFMT_D16), D3D_OK);
    HR(IDirect3D9_CheckDeviceFormatConversion(d3d, 0, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8, D3DFMT_R5G6B5), D3DERR_NOTAVAILABLE);
    HR(IDirect3D9_CheckDeviceFormatConversion(d3d, 0, D3DDEVTYPE_HAL, D3DFMT_A8R8G8B8, D3DFMT_X8R8G8B8), D3D_OK);
    HR(IDirect3D9_CheckDeviceFormat(d3d, 0, D3DDEVTYPE_HAL, D3DFMT_R5G6B5, D3DUSAGE_AUTOGENMIPMAP,
                                   D3DRTYPE_TEXTURE, D3DFMT_A1R5G5B5), D3DOK_NOAUTOGEN);
    HR(IDirect3D9_CheckDeviceFormat(d3d, 0, D3DDEVTYPE_HAL, D3DFMT_R5G6B5, D3DUSAGE_AUTOGENMIPMAP,
                                   D3DRTYPE_TEXTURE, D3DFMT_A4R4G4B4), D3DOK_NOAUTOGEN);
    DWORD q = 0;
    HR(IDirect3D9_CheckDeviceMultiSampleType(d3d, 0, D3DDEVTYPE_HAL, D3DFMT_R5G6B5, FALSE, D3DMULTISAMPLE_NONE, &q), D3D_OK);
    if (on_w98rw) {
        HR(IDirect3D9_CheckDeviceFormat(d3d, 0, D3DDEVTYPE_HAL, D3DFMT_R5G6B5, 0, D3DRTYPE_CUBETEXTURE, D3DFMT_R5G6B5),
           D3D_OK);
        HR(IDirect3D9_CheckDeviceFormat(d3d, 0, D3DDEVTYPE_HAL, D3DFMT_R5G6B5, D3DUSAGE_QUERY_SRGBREAD, D3DRTYPE_TEXTURE,
                                        D3DFMT_A8R8G8B8), D3DERR_NOTAVAILABLE);
    }
    if (dm.Format == D3DFMT_P8 || dm.Format == D3DFMT_UNKNOWN) {
        /* an 8-bit desktop: no windowed device, as on Windows 98 */
        D3DPRESENT_PARAMETERS pp;
        memset(&pp, 0, sizeof pp);
        pp.Windowed = TRUE;
        pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
        pp.BackBufferFormat = D3DFMT_UNKNOWN;
        IDirect3DDevice9 *d = NULL;
        HRESULT hr = IDirect3D9_CreateDevice(d3d, 0, D3DDEVTYPE_HAL, win, D3DCREATE_SOFTWARE_VERTEXPROCESSING, &pp, &d);
        CHECK(FAILED(hr) && !d, "windowed device on an 8-bit desktop");
    }
}

/* The mode list, CheckDeviceType, CheckDeviceFormat and CreateDevice
 * agree on every display format: a card without 32-bit modes offers none
 * (W16H555.DRV stands for a GD5429). */
static HRESULT try_device(IDirect3D9 *d3d, UINT w, UINT h, D3DFORMAT f, WINBOOL windowed)
{
    D3DPRESENT_PARAMETERS pp;
    memset(&pp, 0, sizeof pp);
    pp.BackBufferWidth = w;
    pp.BackBufferHeight = h;
    pp.BackBufferFormat = f;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.hDeviceWindow = win;
    pp.Windowed = windowed;
    IDirect3DDevice9 *d = NULL;
    HRESULT hr = IDirect3D9_CreateDevice(d3d, 0, D3DDEVTYPE_HAL, win, D3DCREATE_SOFTWARE_VERTEXPROCESSING, &pp, &d);
    if (d) {
        HR(IDirect3DDevice9_Clear(d, 0, NULL, D3DCLEAR_TARGET, 0xFF8000, 1.0f, 0), D3D_OK);
        HR(IDirect3DDevice9_Present(d, NULL, NULL, NULL, NULL), D3D_OK);
        IDirect3DDevice9_Release(d);
    }
    pump();
    return hr;
}

static void t_modes(IDirect3D9 *d3d)
{
    static const D3DFORMAT f[] = { D3DFMT_R5G6B5, D3DFMT_X1R5G5B5, D3DFMT_X8R8G8B8 };
    static const char *const name[] = { "5-6-5", "5-5-5", "32 bits" };
    D3DDISPLAYMODE desk, m, now;
    HR(IDirect3D9_GetAdapterDisplayMode(d3d, 0, &desk), D3D_OK);
    for (UINT k = 0; k < sizeof f / sizeof f[0]; k++) {
        UINT n = IDirect3D9_GetAdapterModeCount(d3d, 0, f[k]);
        UINT listed = 0;
        for (UINT i = 0; i < n; i++) {
            HR(IDirect3D9_EnumAdapterModes(d3d, 0, f[k], i, &m), D3D_OK);
            listed++;
            HRESULT hr = try_device(d3d, m.Width, m.Height, f[k], FALSE);
            /* a large frame may not fit in a small machine's memory */
            int big = (hr == E_OUTOFMEMORY || hr == D3DERR_OUTOFVIDEOMEMORY) && m.Width * m.Height > 1024 * 768;
            CHECK(hr == D3D_OK || big, "%ux%u, %s is in the list, CreateDevice gives %x", m.Width, m.Height, name[k], (unsigned)hr);
        }
        note("full screen, %s: %u modes", name[k], listed);
        /* Presentation can convert to the other native 16-bit layout. */
        int convertible = k < 2 && IDirect3D9_GetAdapterModeCount(d3d, 0, f[1 - k]);
        HRESULT want = listed || convertible ? D3D_OK : D3DERR_NOTAVAILABLE;
        HR(IDirect3D9_CheckDeviceType(d3d, 0, D3DDEVTYPE_HAL, f[k], f[k], FALSE), want);
        if (f[k] == D3DFMT_X8R8G8B8)
            HR(IDirect3D9_CheckDeviceType(d3d, 0, D3DDEVTYPE_HAL, f[k], D3DFMT_A8R8G8B8, FALSE), want);
        if (!listed)
            HR(try_device(d3d, W, H, f[k], FALSE), want);
        /* The type query uses the proposed desktop, creation uses the live one. */
        HRESULT in_window = desk.Format == f[k] ? D3D_OK : D3DERR_NOTAVAILABLE;
        HR(IDirect3D9_CheckDeviceType(d3d, 0, D3DDEVTYPE_HAL, f[k], f[k], TRUE), desk.Format == f[k] ? D3D_OK : want);
        CHECK(SUCCEEDED(try_device(d3d, W / 2, H / 2, f[k], TRUE)) == SUCCEEDED(in_window), "a window of %s", name[k]);
        if (desk.Format == f[k])
            want = D3D_OK;
        HR(IDirect3D9_CheckDeviceFormat(d3d, 0, D3DDEVTYPE_HAL, f[k], 0, D3DRTYPE_TEXTURE, D3DFMT_A8R8G8B8), want);
        HR(IDirect3D9_CheckDepthStencilMatch(d3d, 0, D3DDEVTYPE_HAL, f[k], f[k], D3DFMT_D16), want);
        HR(IDirect3D9_GetAdapterDisplayMode(d3d, 0, &now), D3D_OK);
        CHECK(now.Width == desk.Width && now.Height == desk.Height && now.Format == desk.Format, "the desktop's mode after %s",
              name[k]);
    }
}

static IDirect3DDevice9 *make_device(IDirect3D9 *d3d, D3DPRESENT_PARAMETERS *pp)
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
    pp->PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
    IDirect3DDevice9 *d = NULL;
    if (on_w98rw)
        HR(IDirect3D9_CreateDevice(d3d, 0, D3DDEVTYPE_HAL, win, D3DCREATE_HARDWARE_VERTEXPROCESSING, pp, &d),
           D3DERR_INVALIDCALL);
    HR(IDirect3D9_CreateDevice(d3d, 0, D3DDEVTYPE_HAL, win, D3DCREATE_SOFTWARE_VERTEXPROCESSING, pp, &d), D3D_OK);
    CHECK(d != NULL, "no device");
    back_fmt = pp->BackBufferFormat;
    /* every method is there */
    void **vt = *(void ***)d;
    for (unsigned i = 0; i < sizeof(IDirect3DDevice9Vtbl) / sizeof(void *); i++)
        CHECK(vt[i] != NULL, "device method %u missing", i);
    return d;
}

/* --------------------------------------------------------- fixed function */

/* With a source rectangle win98rw copies the frame instead of flipping,
 * so we can check the cursor pixels in the lockable back buffer. */
static void t_cursor(void)
{
    IDirect3DSurface9 *image;
    HR(IDirect3DDevice9_CreateOffscreenPlainSurface(dev, 16, 16, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &image, NULL),
       D3D_OK);
    D3DLOCKED_RECT lock;
    HR(IDirect3DSurface9_LockRect(image, &lock, NULL, 0), D3D_OK);
    for (int y = 0; y < 16; y++)
        memset((BYTE *)lock.pBits + y * lock.Pitch, 0, 16 * sizeof(DWORD));
    ((DWORD *)((BYTE *)lock.pBits + 2 * lock.Pitch))[3] = 0xFFFF0000;
    HR(IDirect3DSurface9_UnlockRect(image), D3D_OK);
    HR(IDirect3DDevice9_SetCursorProperties(dev, 3, 2, image), D3D_OK);
    IDirect3DSurface9_Release(image);
    HR(IDirect3DDevice9_SetCursorProperties(dev, 0, 0, NULL), D3DERR_INVALIDCALL);
    IDirect3DDevice9_SetCursorPosition(dev, 20, 10, 0);
    CHECK(!IDirect3DDevice9_ShowCursor(dev, TRUE), "cursor initially visible");
    RECT src = { 0, 0, W, H };
    clear(0);
    HR(IDirect3DDevice9_Present(dev, &src, NULL, NULL, NULL), D3D_OK);
    PX(20, 10, 0xFF0000, 8);
    PX(21, 10, 0, 8);
    CHECK(IDirect3DDevice9_ShowCursor(dev, FALSE), "cursor was not visible");
    clear(0);
    HR(IDirect3DDevice9_Present(dev, &src, NULL, NULL, NULL), D3D_OK);
    PX(20, 10, 0, 8);
}

static void t_clear_tl(void)
{
    if (on_w98rw) {
        D3DVIEWPORT9 vp = { W - 1, H - 1, 1, 1, 0.0f, 1.0f };
        HR(IDirect3DDevice9_SetViewport(dev, &vp), D3D_OK);
        /* Direct3D 9 keeps a viewport of any size and draws what fits */
        vp.Width = 2;
        HR(IDirect3DDevice9_SetViewport(dev, &vp), D3D_OK);
        HR(IDirect3DDevice9_GetViewport(dev, &vp), D3D_OK);
        CHECK(vp.X == W - 1 && vp.Width == 2, "the viewport is %u, %u", (unsigned)vp.X, (unsigned)vp.Width);
        vp.X = vp.Y = 0;
        vp.Width = W;
        vp.Height = H;
        HR(IDirect3DDevice9_SetViewport(dev, &vp), D3D_OK);
        HR(IDirect3DDevice9_Clear(dev, 1, NULL, D3DCLEAR_TARGET, 0x00FF00, 1.0f, 0), D3D_OK);
        PX(10, 10, 0x00FF00, 8);
    }
    clear(0x000080);
    PX(10, 10, 0x000080, 8);
    PX(630, 470, 0x000080, 8);
    D3DRECT r = { 100, 100, 200, 150 };
    HR(IDirect3DDevice9_Clear(dev, 1, &r, D3DCLEAR_TARGET, 0xFF0000, 1.0f, 0), D3D_OK);
    PX(150, 120, 0xFF0000, 8);
    PX(250, 120, 0x000080, 8);
    clear(0);
    struct tlv v[6];
    tl_quad(v, 100, 100, 300, 200, 0.5f, 0xFF00FF00);
    HR(IDirect3DDevice9_SetFVF(dev, TLV_FVF), D3D_OK);
    HR(IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 2, v, sizeof v[0]), D3DERR_INVALIDCALL);  /* no scene */
    scene(1);
    HR(IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 2, v, sizeof v[0]), D3D_OK);
    scene(0);
    PX(200, 150, 0x00FF00, 8);
    PX(50, 150, 0x000000, 8);
    PX(350, 150, 0x000000, 8);
    DWORD fvf;
    HR(IDirect3DDevice9_GetFVF(dev, &fvf), D3D_OK);
    CHECK(fvf == TLV_FVF, "GetFVF %x", (unsigned)fvf);
    /* the implicit swap chain and its back buffer */
    IDirect3DSwapChain9 *sc = NULL;
    HR(IDirect3DDevice9_GetSwapChain(dev, 0, &sc), D3D_OK);
    HR(IDirect3DDevice9_GetSwapChain(dev, 1, &sc), D3DERR_INVALIDCALL);
    HR(IDirect3DDevice9_GetSwapChain(dev, 0, &sc), D3D_OK);
    CHECK(IDirect3DDevice9_GetNumberOfSwapChains(dev) == 1, "swap chains");
    IDirect3DSurface9 *bb = NULL;
    HR(IDirect3DSwapChain9_GetBackBuffer(sc, 0, D3DBACKBUFFER_TYPE_MONO, &bb), D3D_OK);
    IDirect3DSwapChain9 *cont = NULL;
    HR(IDirect3DSurface9_GetContainer(bb, &IID_IDirect3DSwapChain9, (void **)&cont), D3D_OK);
    CHECK(cont == sc, "back buffer container");
    IDirect3DSwapChain9_Release(cont);
    IDirect3DSurface9_Release(bb);
    D3DPRESENT_PARAMETERS pp;
    HR(IDirect3DSwapChain9_GetPresentParameters(sc, &pp), D3D_OK);
    CHECK(pp.BackBufferWidth == W && pp.BackBufferFormat == D3DFMT_R5G6B5, "GetPresentParameters");
    IDirect3DSwapChain9_Release(sc);
    IDirect3DSwapChain9_Release(sc);
}

static void set_camera(void)
{
    D3DMATRIX m;
    mat_id(&m);
    HR(IDirect3DDevice9_SetTransform(dev, D3DTS_WORLD, &m), D3D_OK);
    HR(IDirect3DDevice9_SetTransform(dev, D3DTS_VIEW, &m), D3D_OK);
    mat_proj(&m);
    HR(IDirect3DDevice9_SetTransform(dev, D3DTS_PROJECTION, &m), D3D_OK);
}

/* D3DFVF_XYZW: four floats of position, then the rest. The format is for
 * shaders; our fixed function draws it too, with w taken as 1. */
static void t_xyzw(void)
{
    struct { float x, y, z, w; DWORD c; float u, v; } p[4] = {
        { -1, -1, 5, 1, 0xFF00FF00, 1, 2 }, { 1, -1, 5, 1, 0xFF00FF00, 3, 4 },
        { -1, 1, 5, 1, 0xFF00FF00, 5, 6 }, { 1, 1, 5, 1, 0xFF00FF00, 7, 8 } };
    const DWORD fvf = D3DFVF_XYZW | D3DFVF_DIFFUSE | D3DFVF_TEX1;
    HR(IDirect3DDevice9_SetFVF(dev, fvf), D3D_OK);
    clear(0);
    scene(1);
    HR(IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, p, sizeof p[0]), D3D_OK);
    scene(0);
    PX(320, 240, 0x00FF00, 8);
    PX(320 - 200, 240, 0x000000, 8);

    IDirect3DVertexBuffer9 *from = NULL, *to = NULL;
    void *m;
    HR(IDirect3DDevice9_CreateVertexBuffer(dev, sizeof p, 0, fvf, D3DPOOL_MANAGED, &from, NULL), D3D_OK);
    HR(IDirect3DVertexBuffer9_Lock(from, 0, 0, &m, 0), D3D_OK);
    memcpy(m, p, sizeof p);
    HR(IDirect3DVertexBuffer9_Unlock(from), D3D_OK);
    struct { float x, y, z, rhw; DWORD c; float u, v; } *o;
    HR(IDirect3DDevice9_CreateVertexBuffer(dev, 4 * sizeof *o, 0, D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1,
                                           D3DPOOL_SYSTEMMEM, &to, NULL), D3D_OK);
    HR(IDirect3DDevice9_SetStreamSource(dev, 0, from, 0, sizeof p[0]), D3D_OK);
    HR(IDirect3DDevice9_ProcessVertices(dev, 0, 0, 4, to, NULL, 0), D3D_OK);
    HR(IDirect3DVertexBuffer9_Lock(to, 0, 0, (void **)&o, 0), D3D_OK);
    CHECK(o[0].x > 100 && o[0].x < 320 && o[3].x > 320 && o[3].x < 540 && o[0].y > 240 && o[3].y < 240,
          "ProcessVertices of XYZW: (%d,%d) (%d,%d)", (int)o[0].x, (int)o[0].y, (int)o[3].x, (int)o[3].y);
    CHECK(o[3].c == 0xFF00FF00 && o[3].u == 7 && o[3].v == 8, "ProcessVertices of XYZW: colour %x, u %d, v %d",
          (unsigned)o[3].c, (int)o[3].u, (int)o[3].v);
    HR(IDirect3DVertexBuffer9_Unlock(to), D3D_OK);
    HR(IDirect3DDevice9_SetStreamSource(dev, 0, NULL, 0, 0), D3D_OK);
    IDirect3DVertexBuffer9_Release(from);
    IDirect3DVertexBuffer9_Release(to);
}

static void t_buffers(void)
{
    set_camera();
    HR(IDirect3DDevice9_SetRenderState(dev, D3DRS_LIGHTING, FALSE), D3D_OK);
    HR(IDirect3DDevice9_SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE), D3D_OK);
    IDirect3DVertexBuffer9 *vb = NULL;
    IDirect3DIndexBuffer9 *ib = NULL;
    /* one quad of padding in front: SetStreamSource skips it with an offset */
    HR(IDirect3DDevice9_CreateVertexBuffer(dev, 12 * sizeof(struct cv), D3DUSAGE_WRITEONLY, CV_FVF, D3DPOOL_MANAGED, &vb,
                                           NULL), D3D_OK);
    HR(IDirect3DDevice9_CreateIndexBuffer(dev, 6 * 2, D3DUSAGE_WRITEONLY, D3DFMT_INDEX16, D3DPOOL_MANAGED, &ib, NULL),
       D3D_OK);
    D3DVERTEXBUFFER_DESC vd;
    HR(IDirect3DVertexBuffer9_GetDesc(vb, &vd), D3D_OK);
    CHECK(vd.FVF == CV_FVF && vd.Size == 12 * sizeof(struct cv) && vd.Type == D3DRTYPE_VERTEXBUFFER, "VB desc");
    struct cv *p;
    HR(IDirect3DVertexBuffer9_Lock(vb, 0, 0, (void **)&p, 0), D3D_OK);
    /* padding, a red quad at z 10 (left), a green one at z 5 overlapping it (right) */
    struct cv q[12] = {
        { 0, 0, 0, 0 }, { 0, 0, 0, 0 }, { 0, 0, 0, 0 }, { 0, 0, 0, 0 },
        { -3, -2, 10, 0xFFFF0000 }, { 1, -2, 10, 0xFFFF0000 }, { -3, 2, 10, 0xFFFF0000 }, { 1, 2, 10, 0xFFFF0000 },
        { -0.5f, -1, 5, 0xFF00FF00 }, { 1.5f, -1, 5, 0xFF00FF00 }, { -0.5f, 1, 5, 0xFF00FF00 }, { 1.5f, 1, 5, 0xFF00FF00 },
    };
    memcpy(p, q, sizeof q);
    HR(IDirect3DVertexBuffer9_Unlock(vb), D3D_OK);
    WORD *ix;
    HR(IDirect3DIndexBuffer9_Lock(ib, 0, 0, (void **)&ix, 0), D3D_OK);
    WORD qi[6] = { 0, 1, 2, 2, 1, 3 };
    memcpy(ix, qi, sizeof qi);
    HR(IDirect3DIndexBuffer9_Unlock(ib), D3D_OK);
    HR(IDirect3DDevice9_SetFVF(dev, CV_FVF), D3D_OK);
    HR(IDirect3DDevice9_SetStreamSource(dev, 0, vb, 4 * sizeof(struct cv), sizeof(struct cv)), D3D_OK);
    HR(IDirect3DDevice9_SetIndices(dev, ib), D3D_OK);
    /* the green quad first (base vertex 4): the red one behind it must not cover it */
    clear(0);
    scene(1);
    HR(IDirect3DDevice9_DrawIndexedPrimitive(dev, D3DPT_TRIANGLELIST, 4, 0, 4, 0, 2), D3D_OK);
    HR(IDirect3DDevice9_DrawIndexedPrimitive(dev, D3DPT_TRIANGLELIST, 0, 0, 4, 0, 2), D3D_OK);
    scene(0);
    PX(320 - 60, 240, 0xFF0000, 8);
    PX(320 + 20, 240, 0x00FF00, 8);
    PX(320 + 60, 240, 0x00FF00, 8);
    PX(320 - 120, 240, 0x000000, 8);
    IDirect3DVertexBuffer9 *got = NULL;
    UINT off = 0, stride = 0;
    HR(IDirect3DDevice9_GetStreamSource(dev, 0, &got, &off, &stride), D3D_OK);
    CHECK(got == vb && off == 4 * sizeof(struct cv) && stride == sizeof(struct cv), "GetStreamSource");
    IDirect3DVertexBuffer9_Release(got);
    /* a strip from the same buffer, non-indexed */
    clear(0);
    scene(1);
    HR(IDirect3DDevice9_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, 4, 2), D3D_OK);
    scene(0);
    PX(320 + 60, 240, 0x00FF00, 8);
    PX(320 - 60, 240, 0x000000, 8);

    /* a declaration with two streams: positions from the buffer, colour from a second one */
    IDirect3DVertexBuffer9 *cb = NULL;
    HR(IDirect3DDevice9_CreateVertexBuffer(dev, 4 * 4, 0, 0, D3DPOOL_MANAGED, &cb, NULL), D3D_OK);
    DWORD *col;
    HR(IDirect3DVertexBuffer9_Lock(cb, 0, 0, (void **)&col, 0), D3D_OK);
    col[0] = col[1] = col[2] = col[3] = 0xFFFFFF00;
    HR(IDirect3DVertexBuffer9_Unlock(cb), D3D_OK);
    static const D3DVERTEXELEMENT9 el[] = {
        { 0, 0, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
        { 1, 0, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_COLOR, 0 },
        D3DDECL_END(),
    };
    IDirect3DVertexDeclaration9 *decl = NULL;
    HR(IDirect3DDevice9_CreateVertexDeclaration(dev, el, &decl), D3D_OK);
    UINT ne = 0;
    HR(IDirect3DVertexDeclaration9_GetDeclaration(decl, NULL, &ne), D3D_OK);
    CHECK(ne == 3, "declaration elements %u", ne);
    HR(IDirect3DDevice9_SetVertexDeclaration(dev, decl), D3D_OK);
    HR(IDirect3DDevice9_SetStreamSource(dev, 0, vb, 8 * sizeof(struct cv), sizeof(struct cv)), D3D_OK);
    HR(IDirect3DDevice9_SetStreamSource(dev, 1, cb, 0, 4), D3D_OK);
    clear(0);
    scene(1);
    HR(IDirect3DDevice9_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, 0, 2), D3D_OK);
    scene(0);
    PX(320 + 60, 240, 0xFFFF00, 8);
    IDirect3DVertexDeclaration9 *gd = NULL;
    HR(IDirect3DDevice9_GetVertexDeclaration(dev, &gd), D3D_OK);
    CHECK(gd == decl, "GetVertexDeclaration");
    IDirect3DVertexDeclaration9_Release(gd);
    /* released while set: the device keeps it, and hands it out again */
    CHECK(IDirect3DVertexDeclaration9_Release(decl) == 0, "declaration references");
    HR(IDirect3DDevice9_GetVertexDeclaration(dev, &gd), D3D_OK);
    CHECK(gd == decl, "GetVertexDeclaration after Release");
    IDirect3DVertexDeclaration9_Release(gd);
    static const D3DVERTEXELEMENT9 twice[] = {
        { 0, 0, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
        { 0, 12, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
        D3DDECL_END(),
    };
    HR(IDirect3DDevice9_CreateVertexDeclaration(dev, twice, &gd), E_FAIL);
    HR(IDirect3DDevice9_SetFVF(dev, CV_FVF), D3D_OK);
    HR(IDirect3DDevice9_GetVertexDeclaration(dev, &gd), D3D_OK);
    CHECK(gd == NULL, "declaration after SetFVF");

    if (on_w98rw)
        t_xyzw();
    HR(IDirect3DDevice9_SetStreamSource(dev, 0, NULL, 0, 0), D3D_OK);
    HR(IDirect3DDevice9_SetStreamSource(dev, 1, NULL, 0, 0), D3D_OK);
    HR(IDirect3DDevice9_SetIndices(dev, NULL), D3D_OK);
    /* the device let go: the buffers go with their last reference */
    CHECK(IDirect3DVertexBuffer9_Release(vb) == 0, "VB references");
    CHECK(IDirect3DVertexBuffer9_Release(cb) == 0, "colour VB references");
    CHECK(IDirect3DIndexBuffer9_Release(ib) == 0, "IB references");
}

static void t_light(void)
{
    set_camera();
    HR(IDirect3DDevice9_SetRenderState(dev, D3DRS_LIGHTING, TRUE), D3D_OK);
    HR(IDirect3DDevice9_SetRenderState(dev, D3DRS_AMBIENT, 0), D3D_OK);
    D3DMATERIAL9 m;
    memset(&m, 0, sizeof m);
    m.Diffuse.r = 1; m.Diffuse.g = 0.5f; m.Diffuse.b = 0.25f; m.Diffuse.a = 1;
    HR(IDirect3DDevice9_SetMaterial(dev, &m), D3D_OK);
    D3DLIGHT9 l;
    memset(&l, 0, sizeof l);
    l.Type = D3DLIGHT_DIRECTIONAL;
    l.Diffuse.r = l.Diffuse.g = l.Diffuse.b = l.Diffuse.a = 1;
    l.Direction.z = 1;
    HR(IDirect3DDevice9_SetLight(dev, 0, &l), D3D_OK);
    HR(IDirect3DDevice9_LightEnable(dev, 0, TRUE), D3D_OK);
    struct nv v[4] = { { -1, -1, 5, 0, 0, -1 }, { 1, -1, 5, 0, 0, -1 }, { -1, 1, 5, 0, 0, -1 }, { 1, 1, 5, 0, 0, -1 } };
    HR(IDirect3DDevice9_SetFVF(dev, NV_FVF), D3D_OK);
    clear(0);
    scene(1);
    HR(IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, v, sizeof v[0]), D3D_OK);
    scene(0);
    PX(320, 240, 0xFF8040, 10);
    HR(IDirect3DDevice9_LightEnable(dev, 0, FALSE), D3D_OK);
    HR(IDirect3DDevice9_SetRenderState(dev, D3DRS_LIGHTING, FALSE), D3D_OK);
}

static void fill_quadrants(IDirect3DTexture9 *t)
{
    D3DLOCKED_RECT lr;
    HR(IDirect3DTexture9_LockRect(t, 0, &lr, NULL, 0), D3D_OK);
    /* quadrants: red, green / blue, white */
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++)
            ((DWORD *)((BYTE *)lr.pBits + y * lr.Pitch))[x] =
                y < 4 ? (x < 4 ? 0xFFFF0000 : 0xFF00FF00) : (x < 4 ? 0xFF0000FF : 0xFFFFFFFF);
    HR(IDirect3DTexture9_UnlockRect(t, 0), D3D_OK);
}

static void textured_quad(float half)
{
    struct tv q[4] = {
        { -half, half, 5, 0xFFFFFFFF, 0, 0 }, { half, half, 5, 0xFFFFFFFF, 1, 0 },
        { -half, -half, 5, 0xFFFFFFFF, 0, 1 }, { half, -half, 5, 0xFFFFFFFF, 1, 1 },
    };
    HR(IDirect3DDevice9_SetFVF(dev, TV_FVF), D3D_OK);
    clear(0);
    scene(1);
    HR(IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, q, sizeof q[0]), D3D_OK);
    scene(0);
}

/* The last surface keeps its texture alive and releases its own private
 * interface with it. Exercise the thin end of a rectangular chain. */
static void t_mip_lifetime(void)
{
    IDirect3DTexture9 *t, *other;
    IDirect3DSurface9 *last;
    D3DSURFACE_DESC desc;
    HR(IDirect3DDevice9_CreateTexture(dev, 8, 2, 0, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &t, NULL), D3D_OK);
    HR(IDirect3DTexture9_GetLevelDesc(t, 2, &desc), D3D_OK);
    CHECK(desc.Width == 2 && desc.Height == 1, "rectangular mip level");
    HR(IDirect3DTexture9_GetSurfaceLevel(t, 4, &last), D3DERR_INVALIDCALL);
    HR(IDirect3DTexture9_GetSurfaceLevel(t, 3, &last), D3D_OK);
    HR(IDirect3DDevice9_CreateTexture(dev, 2, 2, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &other, NULL), D3D_OK);
    HR(IDirect3DSurface9_SetPrivateData(last, &IID_IDirect3DTexture9, other, sizeof other, D3DSPD_IUNKNOWN), D3D_OK);
    CHECK(IDirect3DTexture9_Release(t) == 1, "level holds texture");
    HR(IDirect3DSurface9_GetDesc(last, &desc), D3D_OK);
    CHECK(desc.Width == 1 && desc.Height == 1, "last level after texture release");
    CHECK(IDirect3DSurface9_Release(last) == 0, "last level references");
    CHECK(IDirect3DTexture9_Release(other) == 0, "level leaked private interface");
}

static void t_texture(void)
{
    set_camera();
    IDirect3DTexture9 *t = NULL;
    HR(IDirect3DDevice9_CreateTexture(dev, 8, 8, 0, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &t, NULL), D3D_OK);
    CHECK(IDirect3DTexture9_GetLevelCount(t) == 4, "mip levels %u", (unsigned)IDirect3DTexture9_GetLevelCount(t));
    fill_quadrants(t);
    HR(IDirect3DDevice9_SetTexture(dev, 0, (IDirect3DBaseTexture9 *)t), D3D_OK);
    HR(IDirect3DDevice9_SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_MODULATE), D3D_OK);
    HR(IDirect3DDevice9_SetSamplerState(dev, 0, D3DSAMP_MAGFILTER, D3DTEXF_POINT), D3D_OK);
    HR(IDirect3DDevice9_SetSamplerState(dev, 0, D3DSAMP_MINFILTER, D3DTEXF_POINT), D3D_OK);
    HR(IDirect3DDevice9_SetSamplerState(dev, 0, D3DSAMP_MIPFILTER, D3DTEXF_NONE), D3D_OK);
    DWORD v;
    HR(IDirect3DDevice9_GetSamplerState(dev, 0, D3DSAMP_MAGFILTER, &v), D3D_OK);
    CHECK(v == D3DTEXF_POINT, "GetSamplerState");
    HR(IDirect3DDevice9_SetSamplerState(dev, D3DVERTEXTEXTURESAMPLER0, D3DSAMP_MAGFILTER, D3DTEXF_POINT), D3D_OK);
    textured_quad(2);
    /* the quad spans 320 +- 96 and 240 +- 96 */
    PX(320 - 48, 240 - 48, 0xFF0000, 8);
    PX(320 + 48, 240 - 48, 0x00FF00, 8);
    PX(320 - 48, 240 + 48, 0x0000FF, 8);
    PX(320 + 48, 240 + 48, 0xFFFFFF, 8);
    IDirect3DBaseTexture9 *gt = NULL;
    HR(IDirect3DDevice9_GetTexture(dev, 0, &gt), D3D_OK);
    CHECK(gt == (IDirect3DBaseTexture9 *)t, "GetTexture");
    IDirect3DBaseTexture9_Release(gt);
    HR(IDirect3DDevice9_SetTexture(dev, 0, NULL), D3D_OK);
    CHECK(IDirect3DTexture9_Release(t) == 0, "texture references");

    /* AUTOGENMIPMAP: one level to see, the others made from it. With
     * MAXMIPLEVEL 3 the quad samples the 1x1 level: the average of the
     * quadrants. */
    HR(IDirect3DDevice9_CreateTexture(dev, 8, 8, 0, D3DUSAGE_AUTOGENMIPMAP, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &t, NULL),
       D3D_OK);
    CHECK(IDirect3DTexture9_GetLevelCount(t) == 1, "autogen levels %u", (unsigned)IDirect3DTexture9_GetLevelCount(t));
    D3DSURFACE_DESC hidden;
    HR(IDirect3DTexture9_GetLevelDesc(t, 1, &hidden), D3DERR_INVALIDCALL);
    CHECK(IDirect3DTexture9_GetAutoGenFilterType(t) == D3DTEXF_LINEAR, "autogen filter");
    fill_quadrants(t);
    IDirect3DTexture9_GenerateMipSubLevels(t);
    HR(IDirect3DDevice9_SetTexture(dev, 0, (IDirect3DBaseTexture9 *)t), D3D_OK);
    HR(IDirect3DDevice9_SetSamplerState(dev, 0, D3DSAMP_MIPFILTER, D3DTEXF_POINT), D3D_OK);
    HR(IDirect3DDevice9_SetSamplerState(dev, 0, D3DSAMP_MAXMIPLEVEL, 3), D3D_OK);
    textured_quad(2);
    PX(320 - 48, 240 - 48, 0x7F7F7F, 24);
    PX(320 + 48, 240 + 48, 0x7F7F7F, 24);
    HR(IDirect3DDevice9_SetSamplerState(dev, 0, D3DSAMP_MAXMIPLEVEL, 0), D3D_OK);
    HR(IDirect3DDevice9_SetSamplerState(dev, 0, D3DSAMP_MIPFILTER, D3DTEXF_NONE), D3D_OK);
    HR(IDirect3DDevice9_SetTexture(dev, 0, NULL), D3D_OK);
    CHECK(IDirect3DTexture9_Release(t) == 0, "autogen texture references");
}

/* ------------------------------------------------- surfaces and targets */

static void t_surfaces(void)
{
    IDirect3DSurface9 *bb = NULL, *off = NULL, *sys = NULL;
    HR(IDirect3DDevice9_GetBackBuffer(dev, 0, 0, D3DBACKBUFFER_TYPE_MONO, &bb), D3D_OK);
    HR(IDirect3DDevice9_CreateOffscreenPlainSurface(dev, 64, 64, D3DFMT_R5G6B5, D3DPOOL_DEFAULT, &off, NULL), D3D_OK);
    HR(IDirect3DDevice9_CreateOffscreenPlainSurface(dev, 64, 64, D3DFMT_R5G6B5, D3DPOOL_MANAGED, &sys, NULL),
       D3DERR_INVALIDCALL);
    HR(IDirect3DDevice9_CreateOffscreenPlainSurface(dev, 64, 64, D3DFMT_R5G6B5, D3DPOOL_SYSTEMMEM, &sys, NULL), D3D_OK);
    /* ColorFill, then StretchRect to twice the size on the back buffer */
    RECT half = { 0, 0, 32, 64 };
    HR(IDirect3DDevice9_ColorFill(dev, off, NULL, 0xFF0000FF), D3D_OK);
    HR(IDirect3DDevice9_ColorFill(dev, off, &half, 0xFFFF0000), D3D_OK);
    clear(0);
    RECT dst = { 100, 100, 228, 228 };
    HR(IDirect3DDevice9_StretchRect(dev, off, NULL, bb, &dst, D3DTEXF_NONE), D3D_OK);
    PX(110, 150, 0xFF0000, 8);
    PX(220, 150, 0x0000FF, 8);
    PX(240, 150, 0x000000, 8);
    HR(IDirect3DDevice9_StretchRect(dev, sys, NULL, bb, NULL, D3DTEXF_NONE), D3DERR_INVALIDCALL);   /* system memory */
    /* UpdateSurface: system memory to the offscreen surface */
    D3DLOCKED_RECT lr;
    HR(IDirect3DSurface9_LockRect(sys, &lr, NULL, 0), D3D_OK);
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++)
            ((WORD *)((BYTE *)lr.pBits + y * lr.Pitch))[x] = 0x07E0;  /* green */
    HR(IDirect3DSurface9_UnlockRect(sys), D3D_OK);
    RECT sr = { 0, 0, 16, 16 };
    POINT pt = { 40, 40 };
    HR(IDirect3DDevice9_UpdateSurface(dev, sys, &sr, off, &pt), D3D_OK);
    HR(IDirect3DDevice9_StretchRect(dev, off, NULL, bb, &dst, D3DTEXF_LINEAR), D3D_OK);
    PX(100 + 100, 100 + 100, 0x00FF00, 8);
    PX(110, 110, 0xFF0000, 8);
    /* GetRenderTargetData reads the back buffer back */
    IDirect3DSurface9 *rb = NULL;
    HR(IDirect3DDevice9_CreateOffscreenPlainSurface(dev, W, H, D3DFMT_R5G6B5, D3DPOOL_SYSTEMMEM, &rb, NULL), D3D_OK);
    HR(IDirect3DDevice9_GetRenderTargetData(dev, bb, rb), D3D_OK);
    HR(IDirect3DSurface9_LockRect(rb, &lr, NULL, D3DLOCK_READONLY), D3D_OK);
    WORD c = ((WORD *)((BYTE *)lr.pBits + 150 * lr.Pitch))[110];
    HR(IDirect3DSurface9_UnlockRect(rb), D3D_OK);
    CHECK(c == 0xF800, "GetRenderTargetData %x", (unsigned)c);
    /* GetDC on a surface */
    HDC dc = NULL;
    HR(IDirect3DSurface9_GetDC(off, &dc), D3D_OK);
    CHECK(dc != NULL, "GetDC");
    HR(IDirect3DSurface9_LockRect(off, &lr, NULL, 0), D3DERR_INVALIDCALL);
    HR(IDirect3DSurface9_ReleaseDC(off, dc), D3D_OK);
    IDirect3DSurface9_Release(rb);
    IDirect3DSurface9_Release(sys);
    IDirect3DSurface9_Release(off);

    /* a texture as the render target, then drawn with */
    IDirect3DTexture9 *rt = NULL;
    HR(IDirect3DDevice9_CreateTexture(dev, 64, 64, 1, D3DUSAGE_RENDERTARGET, D3DFMT_R5G6B5, D3DPOOL_DEFAULT, &rt, NULL),
       D3D_OK);
    IDirect3DSurface9 *rs = NULL, *z = NULL;
    HR(IDirect3DTexture9_GetSurfaceLevel(rt, 0, &rs), D3D_OK);
    HR(IDirect3DDevice9_GetDepthStencilSurface(dev, &z), D3D_OK);
    HR(IDirect3DDevice9_SetRenderTarget(dev, 1, rs), D3DERR_INVALIDCALL);
    HR(IDirect3DDevice9_SetRenderTarget(dev, 0, NULL), D3DERR_INVALIDCALL);
    HR(IDirect3DDevice9_SetRenderTarget(dev, 0, rs), D3D_OK);
    HR(IDirect3DDevice9_SetDepthStencilSurface(dev, NULL), D3D_OK);
    D3DVIEWPORT9 vp;
    HR(IDirect3DDevice9_GetViewport(dev, &vp), D3D_OK);
    CHECK(vp.Width == 64 && vp.Height == 64, "viewport after SetRenderTarget");
    HR(IDirect3DDevice9_Clear(dev, 0, NULL, D3DCLEAR_TARGET, 0xFF00FFFF, 1.0f, 0), D3D_OK);
    HR(IDirect3DDevice9_Clear(dev, 0, NULL, D3DCLEAR_ZBUFFER, 0, 1.0f, 0), D3DERR_INVALIDCALL);   /* no depth now */
    HR(IDirect3DDevice9_SetRenderTarget(dev, 0, bb), D3D_OK);
    HR(IDirect3DDevice9_SetDepthStencilSurface(dev, z), D3D_OK);
    IDirect3DSurface9_Release(rs);
    IDirect3DSurface9_Release(z);
    set_camera();
    HR(IDirect3DDevice9_SetTexture(dev, 0, (IDirect3DBaseTexture9 *)rt), D3D_OK);
    textured_quad(2);
    PX(320, 240, 0x00FFFF, 8);
    HR(IDirect3DDevice9_SetTexture(dev, 0, NULL), D3D_OK);
    CHECK(IDirect3DTexture9_Release(rt) == 0, "render target texture references");
    IDirect3DSurface9_Release(bb);
}

/* -------------------------------------------------------- vertex shaders */

#define VS11 0xFFFE0101u
#define VS20 0xFFFE0200u
#define END 0x0000FFFFu
#define DST(t, n, m) (0x80000000u | ((DWORD)(t) & 7) << 28 | ((DWORD)(t) & 0x18) << 8 | (DWORD)(m) << 16 | (DWORD)(n))
#define SRC(t, n, sw) (0x80000000u | ((DWORD)(t) & 7) << 28 | ((DWORD)(t) & 0x18) << 8 | (DWORD)(sw) << 16 | (DWORD)(n))
#define RELA 0x2000u
#define L(n) ((DWORD)(n) << 24)            /* vs_2_0: the instruction's length */
#define DCL(usage, idx) (0x80000000u | (DWORD)(usage) | (DWORD)(idx) << 16)
#define F0 0x00000000u                    /* 0.0f */
#define F1 0x3F800000u                    /* 1.0f */
enum { RT_TEMP, RT_INPUT, RT_CONST, RT_ADDR, RT_RASTOUT, RT_ATTROUT, RT_TEXCRDOUT, RT_CONSTINT,
       RT_CONSTBOOL = 14, RT_LOOP = 15 };
#define XYZW 0xE4
#define XXXX 0x00
#define YYYY 0x55
#define ZZZZ 0xAA
#define NEG 0x01000000u                   /* source modifier */
enum { OP_MOV = 1, OP_ADD, OP_SUB, OP_MAD, OP_MUL, OP_RCP, OP_M4x4 = 20, OP_LOOP = 27, OP_ENDLOOP = 29,
       OP_DCL = 31, OP_POW, OP_CRS, OP_SGN, OP_ABS, OP_NRM, OP_SINCOS, OP_REP = 38, OP_ENDREP, OP_IF, OP_IFC, OP_ELSE, OP_ENDIF, OP_MOVA = 46,
       OP_EXPP = 78, OP_LOGP, OP_DEF = 81 };

static IDirect3DVertexShader9 *mkvs(const DWORD *code)
{
    IDirect3DVertexShader9 *s = NULL;
    HR(IDirect3DDevice9_CreateVertexShader(dev, code, &s), D3D_OK);
    return s;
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
    HR(IDirect3DDevice9_SetVertexShaderConstantF(dev, 0, t, 4), D3D_OK);
}

static void vs_tri(const struct cv *v, int n, D3DPRIMITIVETYPE pt, int prims)
{
    clear(0);
    scene(1);
    HR(IDirect3DDevice9_DrawPrimitiveUP(dev, pt, (UINT)prims, v, sizeof v[0]), D3D_OK);
    scene(0);
}

/* the colour a shader gives to a triangle over the middle of the picture */
static void vs_colour(const DWORD *code, const struct cv *tri, DWORD want)
{
    IDirect3DVertexShader9 *s = mkvs(code);
    HR(IDirect3DDevice9_SetVertexShader(dev, s), D3D_OK);
    vs_tri(tri, 3, D3DPT_TRIANGLELIST, 1);
    PX(320, 240, want, 8);
    HR(IDirect3DDevice9_SetVertexShader(dev, NULL), D3D_OK);
    IDirect3DVertexShader9_Release(s);
}

/* the instructions that are not a plain operation on each component; each
 * one follows an instruction with other sources */
static void t_shader_math(const struct cv *tri)
{
    static const float c[7][4] = {      /* c20.. */
        { 0.5f, 2, -0.75f, 0 }, { 3, 0, 4, 0 }, { 0, 1, 0, 0 }, { 0, 0, 0.5f, -0.75f },
        { 0.52359878f, 0, 0, 0 },       /* pi / 6; then D3DSINCOSCONST1 and 2 */
        { -1.5500992e-006f, -2.1701389e-005f, 0.0026041667f, 0.00026041668f },
        { -0.020833334f, -0.125f, 1.0f, 0.5f },
    };
    HR(IDirect3DDevice9_SetVertexShaderConstantF(dev, 20, c[0], 7), D3D_OK);
    /* 0.5 ^ 2, (3 0 4) made unit length, |-0.75| */
    static const DWORD s1[] = {
        VS20, OP_DCL | L(2), DCL(D3DDECLUSAGE_POSITION, 0), DST(RT_INPUT, 0, 15),
        OP_M4x4 | L(3), DST(RT_RASTOUT, 0, 15), SRC(RT_INPUT, 0, XYZW), SRC(RT_CONST, 0, XYZW),
        OP_MOV | L(2), DST(RT_TEMP, 0, 15), SRC(RT_CONST, 22, YYYY),
        OP_POW | L(3), DST(RT_TEMP, 0, 1), SRC(RT_CONST, 20, XXXX), SRC(RT_CONST, 20, YYYY),
        OP_NRM | L(2), DST(RT_TEMP, 1, 7), SRC(RT_CONST, 21, XYZW),
        OP_MOV | L(2), DST(RT_TEMP, 0, 2), SRC(RT_TEMP, 1, ZZZZ),
        OP_ABS | L(2), DST(RT_TEMP, 2, 15), SRC(RT_CONST, 20, XYZW),
        OP_MOV | L(2), DST(RT_TEMP, 0, 4), SRC(RT_TEMP, 2, ZZZZ),
        OP_MOV | L(2), DST(RT_ATTROUT, 0, 15), SRC(RT_TEMP, 0, XYZW), END,
    };
    vs_colour(s1, tri, 0x40CCBF);
    /* (0 1 0) x (0 0 0.5), sign(-0.75) * -0.75, cos(pi / 6) * c[a0 + 20].y */
    static const DWORD s2[] = {
        VS20, OP_DCL | L(2), DCL(D3DDECLUSAGE_POSITION, 0), DST(RT_INPUT, 0, 15),
        OP_M4x4 | L(3), DST(RT_RASTOUT, 0, 15), SRC(RT_INPUT, 0, XYZW), SRC(RT_CONST, 0, XYZW),
        OP_MOV | L(2), DST(RT_TEMP, 0, 15), SRC(RT_CONST, 22, YYYY),
        OP_CRS | L(3), DST(RT_TEMP, 1, 7), SRC(RT_CONST, 22, XYZW), SRC(RT_CONST, 23, XYZW),
        OP_MOV | L(2), DST(RT_TEMP, 0, 1), SRC(RT_TEMP, 1, XXXX),
        OP_SGN | L(4), DST(RT_TEMP, 2, 15), SRC(RT_CONST, 20, XYZW), SRC(RT_TEMP, 4, XYZW), SRC(RT_TEMP, 5, XYZW),
        OP_MUL | L(3), DST(RT_TEMP, 0, 2), SRC(RT_TEMP, 2, ZZZZ), SRC(RT_CONST, 23, 0xFF),
        OP_SINCOS | L(4), DST(RT_TEMP, 3, 3), SRC(RT_CONST, 24, XXXX), SRC(RT_CONST, 25, XYZW), SRC(RT_CONST, 26, XYZW),
        OP_MOVA | L(2), DST(RT_ADDR, 0, 1), SRC(RT_CONST, 20, YYYY),
        OP_MUL | L(4), DST(RT_TEMP, 0, 4), SRC(RT_TEMP, 3, XXXX), SRC(RT_CONST, 20, YYYY) | RELA, SRC(RT_ADDR, 0, XXXX),
        OP_MOV | L(2), DST(RT_ATTROUT, 0, 15), SRC(RT_TEMP, 0, XYZW), END,
    };
    vs_colour(s2, tri, 0x80BFDD);
    /* the partial precision ones of vs_1_1: 2 ^ 0.5 / 2, -log2 |-0.75| */
    static const DWORD s3[] = {
        VS11, OP_DCL, DCL(D3DDECLUSAGE_POSITION, 0), DST(RT_INPUT, 0, 15),
        OP_M4x4, DST(RT_RASTOUT, 0, 15), SRC(RT_INPUT, 0, XYZW), SRC(RT_CONST, 0, XYZW),
        OP_MOV, DST(RT_TEMP, 0, 15), SRC(RT_CONST, 22, YYYY),
        OP_EXPP, DST(RT_TEMP, 1, 15), SRC(RT_CONST, 20, XXXX),
        OP_MUL, DST(RT_TEMP, 0, 1), SRC(RT_TEMP, 1, ZZZZ), SRC(RT_CONST, 20, XXXX),
        OP_LOGP, DST(RT_TEMP, 2, 15), SRC(RT_CONST, 20, ZZZZ),
        OP_MOV, DST(RT_TEMP, 0, 2), SRC(RT_TEMP, 2, ZZZZ) | NEG,
        OP_MOV, DST(RT_ATTROUT, 0, 15), SRC(RT_TEMP, 0, XYZW), END,
    };
    vs_colour(s3, tri, 0xB46AFF);
}

#include "lib/cube.h"

static void t_shaders(void)
{
    HR(IDirect3DDevice9_SetRenderState(dev, D3DRS_LIGHTING, FALSE), D3D_OK);
    HR(IDirect3DDevice9_SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE), D3D_OK);
    HR(IDirect3DDevice9_SetFVF(dev, CV_FVF), D3D_OK);
    vs_matrix();
    struct cv tri[3] = { { -1, -1, 5, 0xFF00FFFF }, { 1, -1, 5, 0xFF00FFFF }, { 0, 1, 5, 0xFF00FFFF } };

    /* 1: vs_1_1 with dcl: the colour is v7 here, found by its usage */
    static const DWORD s1[] = {
        VS11, OP_DCL, DCL(D3DDECLUSAGE_POSITION, 0), DST(RT_INPUT, 3, 15),
        OP_DCL, DCL(D3DDECLUSAGE_COLOR, 0), DST(RT_INPUT, 7, 15),
        OP_M4x4, DST(RT_RASTOUT, 0, 15), SRC(RT_INPUT, 3, XYZW), SRC(RT_CONST, 0, XYZW),
        OP_MOV, DST(RT_ATTROUT, 0, 15), SRC(RT_INPUT, 7, XYZW), END,
    };
    IDirect3DVertexShader9 *h1 = mkvs(s1);
    HR(IDirect3DDevice9_SetVertexShader(dev, h1), D3D_OK);
    vs_tri(tri, 3, D3DPT_TRIANGLELIST, 1);
    PX(320, 240, 0x00FFFF, 8);
    PX(320, 120, 0x000000, 8);
    IDirect3DVertexShader9 *got = NULL;
    HR(IDirect3DDevice9_GetVertexShader(dev, &got), D3D_OK);
    CHECK(got == h1, "GetVertexShader");
    IDirect3DVertexShader9_Release(got);
    UINT size = 0;
    HR(IDirect3DVertexShader9_GetFunction(h1, NULL, &size), D3D_OK);
    CHECK(size == sizeof s1, "shader function size %u", size);

    /* 2: vs_2_0 flow control: r0.x = 0.25 added i0.x = 3 times (rep), r0.y
     * from c[aL] over a loop of 2 (c23, c24), r0.z from if b0 */
    static const DWORD s2[] = {
        VS20, OP_DCL | L(2), DCL(D3DDECLUSAGE_POSITION, 0), DST(RT_INPUT, 0, 15),
        OP_DEF | L(5), DST(RT_CONST, 22, 15), F0, F0, F0, F1,
        OP_M4x4 | L(3), DST(RT_RASTOUT, 0, 15), SRC(RT_INPUT, 0, XYZW), SRC(RT_CONST, 0, XYZW),
        OP_MOV | L(2), DST(RT_TEMP, 0, 15), SRC(RT_CONST, 22, XYZW),
        OP_REP | L(1), SRC(RT_CONSTINT, 0, XYZW),
        OP_ADD | L(3), DST(RT_TEMP, 0, 1), SRC(RT_TEMP, 0, XYZW), SRC(RT_CONST, 20, XXXX),
        OP_ENDREP,
        OP_LOOP | L(2), SRC(RT_LOOP, 0, XYZW), SRC(RT_CONSTINT, 1, XYZW),
        OP_ADD | L(4), DST(RT_TEMP, 0, 2), SRC(RT_TEMP, 0, XYZW), SRC(RT_CONST, 0, YYYY) | RELA, SRC(RT_LOOP, 0, XXXX),
        OP_ENDLOOP,
        OP_IF | L(1), SRC(RT_CONSTBOOL, 0, XXXX),
        OP_MOV | L(2), DST(RT_TEMP, 0, 4), SRC(RT_CONST, 21, YYYY),
        OP_ELSE,
        OP_MOV | L(2), DST(RT_TEMP, 0, 4), SRC(RT_CONST, 21, XXXX),
        OP_ENDIF,
        OP_MOV | L(2), DST(RT_ATTROUT, 0, 15), SRC(RT_TEMP, 0, XYZW), END,
    };
    static const float c20[4] = { 0.25f, 0, 0, 0 }, c21[4] = { 0, 1, 0, 0 };
    static const float c23[8] = { 0, 0.25f, 0, 0, 0, 0.25f, 0, 0 };
    static const int i0[4] = { 3, 0, 0, 0 }, i1[4] = { 2, 23, 1, 0 };
    BOOL b0 = TRUE;
    HR(IDirect3DDevice9_SetVertexShaderConstantF(dev, 20, c20, 1), D3D_OK);
    HR(IDirect3DDevice9_SetVertexShaderConstantF(dev, 21, c21, 1), D3D_OK);
    HR(IDirect3DDevice9_SetVertexShaderConstantF(dev, 23, c23, 2), D3D_OK);
    HR(IDirect3DDevice9_SetVertexShaderConstantI(dev, 0, i0, 1), D3D_OK);
    HR(IDirect3DDevice9_SetVertexShaderConstantI(dev, 1, i1, 1), D3D_OK);
    HR(IDirect3DDevice9_SetVertexShaderConstantB(dev, 0, &b0, 1), D3D_OK);
    IDirect3DVertexShader9 *h2 = mkvs(s2);
    HR(IDirect3DDevice9_SetVertexShader(dev, h2), D3D_OK);
    vs_tri(tri, 3, D3DPT_TRIANGLELIST, 1);
    PX(320, 240, 0xBF7FFF, 10);
    b0 = FALSE;
    HR(IDirect3DDevice9_SetVertexShaderConstantB(dev, 0, &b0, 1), D3D_OK);
    vs_tri(tri, 3, D3DPT_TRIANGLELIST, 1);
    PX(320, 240, 0xBF7F00, 10);
    int ri[4];
    HR(IDirect3DDevice9_GetVertexShaderConstantI(dev, 1, ri, 1), D3D_OK);
    CHECK(ri[0] == 2 && ri[1] == 23, "GetVertexShaderConstantI");
    HR(IDirect3DDevice9_SetVertexShaderConstantF(dev, 255, c20, 2), D3DERR_INVALIDCALL);

    /* 3: a triangle through the near plane: only its front part is drawn */
    HR(IDirect3DDevice9_SetVertexShader(dev, h1), D3D_OK);
    struct cv cut[3] = { { -2, -1, 5, 0xFFFFFF00 }, { 2, -1, 5, 0xFFFFFF00 }, { 0, 3, -5, 0xFFFFFF00 } };
    vs_tri(cut, 3, D3DPT_TRIANGLELIST, 1);
    PX(320, 240, 0xFFFF00, 8);
    PX(320, 40, 0x000000, 8);

    /* the same by indices: the cut triangle makes more indices than it had, which
     * must not change those of the triangle after it */
    struct cv two[6] = { cut[0], cut[1], cut[2],
                         { -3, -2, 5, 0xFF00FFFF }, { -2, -2, 5, 0xFF00FFFF }, { -2.5f, -1.4f, 5, 0xFF00FFFF } };
    static const WORD ti[6] = { 0, 1, 2, 3, 4, 5 };
    clear(0);
    scene(1);
    HR(IDirect3DDevice9_DrawIndexedPrimitiveUP(dev, D3DPT_TRIANGLELIST, 0, 6, 2, ti, D3DFMT_INDEX16, two,
                                               sizeof two[0]), D3D_OK);
    scene(0);
    PX(320, 240, 0xFFFF00, 8);
    PX(200, 326, 0x00FFFF, 8);
    t_shader_math(tri);

    /* bad shaders are refused, and so are pixel shaders here */
    static const DWORD bad[] = { 0xFFFE0300, END };
    IDirect3DVertexShader9 *hb = NULL;
    HR(IDirect3DDevice9_CreateVertexShader(dev, bad, &hb), D3DERR_INVALIDCALL);
    if (on_w98rw) {
        IDirect3DPixelShader9 *ps = NULL;
        static const DWORD ps11[] = { 0xFFFF0101, END };
        HR(IDirect3DDevice9_CreatePixelShader(dev, ps11, &ps), D3DERR_INVALIDCALL);
    }
    HR(IDirect3DDevice9_SetPixelShader(dev, NULL), D3D_OK);

    /* released while set: the device keeps the shader until it is replaced */
    CHECK(IDirect3DVertexShader9_Release(h1) == 0, "shader 1 references");
    vs_tri(tri, 3, D3DPT_TRIANGLELIST, 1);
    PX(320, 240, 0x00FFFF, 8);
    HR(IDirect3DDevice9_SetVertexShader(dev, NULL), D3D_OK);
    CHECK(IDirect3DVertexShader9_Release(h2) == 0, "shader 2 references");
}

/* -------------------------------------------- state blocks, queries, Reset */

static void t_palettes(void)
{
    PALETTEENTRY entries[256] = { 0 };
    entries[0].peRed = 42;
    HR(IDirect3DDevice9_SetPaletteEntries(dev, 0, entries), D3D_OK);
    entries[0].peRed = 77;
    HR(IDirect3DDevice9_SetPaletteEntries(dev, 4095, entries), D3D_OK);
    HR(IDirect3DDevice9_SetPaletteEntries(dev, 4096, entries), D3DERR_INVALIDCALL);
    HR(IDirect3DDevice9_GetPaletteEntries(dev, 2048, entries), D3D_OK);
    CHECK(!entries[0].peRed, "unwritten palette");
    HR(IDirect3DDevice9_GetPaletteEntries(dev, 0, entries), D3D_OK);
    CHECK(entries[0].peRed == 42, "first palette overwritten");
    HR(IDirect3DDevice9_GetPaletteEntries(dev, 4095, entries), D3D_OK);
    CHECK(entries[0].peRed == 77, "last palette overwritten");

    IDirect3DStateBlock9 *block;
    HR(IDirect3DDevice9_SetCurrentTexturePalette(dev, 4095), D3D_OK);
    HR(IDirect3DDevice9_CreateStateBlock(dev, D3DSBT_ALL, &block), D3D_OK);
    HR(IDirect3DDevice9_SetCurrentTexturePalette(dev, 0), D3D_OK);
    HR(IDirect3DStateBlock9_Apply(block), D3D_OK);
    UINT current;
    HR(IDirect3DDevice9_GetCurrentTexturePalette(dev, &current), D3D_OK);
    CHECK(current == 4095, "state block lost current palette");
    IDirect3DStateBlock9_Release(block);
    HR(IDirect3DDevice9_SetCurrentTexturePalette(dev, 0), D3D_OK);
}

static void t_states(IDirect3D9 *d3d, D3DPRESENT_PARAMETERS *pp)
{
    DWORD v;
    IDirect3DStateBlock9 *sb = NULL, *rec = NULL;
    HR(IDirect3DDevice9_SetRenderState(dev, D3DRS_FOGCOLOR, 0x123456), D3D_OK);
    HR(IDirect3DDevice9_CreateStateBlock(dev, D3DSBT_ALL, &sb), D3D_OK);
    HR(IDirect3DDevice9_SetRenderState(dev, D3DRS_FOGCOLOR, 0x654321), D3D_OK);
    HR(IDirect3DStateBlock9_Apply(sb), D3D_OK);
    HR(IDirect3DDevice9_GetRenderState(dev, D3DRS_FOGCOLOR, &v), D3D_OK);
    CHECK(v == 0x123456, "state block restore %x", (unsigned)v);
    HR(IDirect3DDevice9_BeginStateBlock(dev), D3D_OK);
    HR(IDirect3DDevice9_SetRenderState(dev, D3DRS_AMBIENT, 0x00808080), D3D_OK);
    RECT sc = { 10, 20, 30, 40 };
    HR(IDirect3DDevice9_SetScissorRect(dev, &sc), D3D_OK);
    HR(IDirect3DDevice9_EndStateBlock(dev, &rec), D3D_OK);
    HR(IDirect3DDevice9_GetRenderState(dev, D3DRS_AMBIENT, &v), D3D_OK);
    CHECK(v != 0x00808080, "recording changed the state");
    HR(IDirect3DStateBlock9_Apply(rec), D3D_OK);
    HR(IDirect3DDevice9_GetRenderState(dev, D3DRS_AMBIENT, &v), D3D_OK);
    CHECK(v == 0x00808080, "recorded block");
    RECT gs;
    HR(IDirect3DDevice9_GetScissorRect(dev, &gs), D3D_OK);
    CHECK(gs.left == 10 && gs.bottom == 40, "scissor from the block");
    HR(IDirect3DDevice9_SetRenderState(dev, D3DRS_AMBIENT, 0), D3D_OK);
    HR(IDirect3DStateBlock9_Capture(rec), D3D_OK);
    HR(IDirect3DDevice9_SetRenderState(dev, D3DRS_AMBIENT, 5), D3D_OK);
    HR(IDirect3DStateBlock9_Apply(rec), D3D_OK);
    HR(IDirect3DDevice9_GetRenderState(dev, D3DRS_AMBIENT, &v), D3D_OK);
    CHECK(v == 0, "captured block %x", (unsigned)v);
    CHECK(IDirect3DStateBlock9_Release(sb) == 0, "state block references");
    CHECK(IDirect3DStateBlock9_Release(rec) == 0, "recorded block references");

    /* an event query has passed as soon as it is issued */
    IDirect3DQuery9 *q = NULL;
    HR(IDirect3DDevice9_CreateQuery(dev, D3DQUERYTYPE_EVENT, NULL), D3D_OK);
    HR(IDirect3DDevice9_CreateQuery(dev, D3DQUERYTYPE_EVENT, &q), D3D_OK);
    HR(IDirect3DQuery9_Issue(q, D3DISSUE_END), D3D_OK);
    BOOL done = FALSE;
    HR(IDirect3DQuery9_GetData(q, &done, sizeof done, D3DGETDATA_FLUSH), S_OK);
    CHECK(done, "event query");
    CHECK(IDirect3DQuery9_Release(q) == 0, "query references");
    if (on_w98rw)
        HR(IDirect3DDevice9_CreateQuery(dev, D3DQUERYTYPE_OCCLUSION, NULL), D3DERR_NOTAVAILABLE);

    HR(IDirect3DDevice9_TestCooperativeLevel(dev), D3D_OK);
    HR(IDirect3DDevice9_Reset(dev, pp), D3D_OK);
    HR(IDirect3DDevice9_GetRenderState(dev, D3DRS_AMBIENT, &v), D3D_OK);
    CHECK(v == 0, "Reset kept the state");
    clear(0x00FF00);
    PX(5, 5, 0x00FF00, 8);
    for (int i = 0; i < 3; i++) {
        clear(i & 1 ? 0xFF : 0xFF0000);
        HR(IDirect3DDevice9_Present(dev, NULL, NULL, NULL, NULL), D3D_OK);
    }
    D3DRASTER_STATUS rs;
    HR(IDirect3DDevice9_GetRasterStatus(dev, 0, &rs), D3D_OK);
    IDirect3D9 *back = NULL;
    HR(IDirect3DDevice9_GetDirect3D(dev, &back), D3D_OK);
    CHECK(back == d3d, "GetDirect3D");
    IDirect3D9_Release(back);
    IDirect3DSurface9 *z = NULL;
    HR(IDirect3DDevice9_GetDepthStencilSurface(dev, &z), D3D_OK);
    D3DSURFACE_DESC sd;
    HR(IDirect3DSurface9_GetDesc(z, &sd), D3D_OK);
    CHECK(sd.Format == D3DFMT_D16 && sd.Width == W, "depth buffer desc");
    IDirect3DSurface9_Release(z);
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
            q.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
            HR(IDirect3DDevice9_Reset(dev, &q), D3D_OK);
            back_fmt = f[i];
            IDirect3DSurface9 *bb = NULL, *img = NULL;
            HR(IDirect3DDevice9_GetBackBuffer(dev, 0, 0, D3DBACKBUFFER_TYPE_MONO, &bb), D3D_OK);
            D3DSURFACE_DESC sd;
            HR(IDirect3DSurface9_GetDesc(bb, &sd), D3D_OK);
            CHECK(sd.Format == f[i], "the back buffer's format is %u, want %u", (unsigned)sd.Format, (unsigned)f[i]);
            IDirect3DSurface9_Release(bb);
            clear(0);
            for (int k = 0; k < 4; k++) {
                D3DRECT r = { k * W / 4, 0, (k + 1) * W / 4, H };
                HR(IDirect3DDevice9_Clear(dev, 1, &r, D3DCLEAR_TARGET, col[k], 1.0f, 0), D3D_OK);
                PX(k * W / 4 + 80, 240, col[k], 8);
            }
            HR(IDirect3DDevice9_Present(dev, NULL, NULL, NULL, NULL), D3D_OK);
            HR(IDirect3DDevice9_CreateOffscreenPlainSurface(dev, W, H, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &img, NULL), D3D_OK);
            HR(IDirect3DDevice9_GetFrontBufferData(dev, 0, img), D3D_OK);
            D3DLOCKED_RECT lr;
            HR(IDirect3DSurface9_LockRect(img, &lr, NULL, D3DLOCK_READONLY), D3D_OK);
            for (int k = 0; k < 4; k++)
                for (int y = 0; y < H; y += H - 1) {
                    DWORD c = ((DWORD *)((BYTE *)lr.pBits + y * lr.Pitch))[k * W / 4 + 81] & 0xFFFFFF;
                    CHECK(near_col(c, col[k], 8), "format %u, copy %d: the screen shows %x, want %x", (unsigned)f[i], copy,
                          (unsigned)c, (unsigned)col[k]);
                }
            IDirect3DSurface9_UnlockRect(img);
            IDirect3DSurface9_Release(img);
            DWORD t0 = GetTickCount(), shown = 0, ms;
            do {
                HR(IDirect3DDevice9_Present(dev, NULL, NULL, NULL, NULL), D3D_OK);
                shown++;
            } while ((ms = GetTickCount() - t0) < 300);
            note("speed Present 640x480, %s, %s: %u us", i ? "5-5-5" : "5-6-5", copy ? "copy" : "flip", (unsigned)(ms * 1000 / shown));
        }
    HR(IDirect3DDevice9_Reset(dev, pp), D3D_OK);
    back_fmt = was;
}

#define REFS(o, want) do { IUnknown *u_ = (IUnknown *)(o); IUnknown_AddRef(u_); ULONG r_ = IUnknown_Release(u_); \
        CHECK(r_ == (want), "%s has %u references, want %u", #o, (unsigned)r_, (unsigned)(want)); } while (0)

/* A back buffer names its swap chain as the container, and has references
 * of its own, which hold the device and not the chain (as Wine's tests
 * found on Windows). */
static void check_back(IDirect3DDevice9 *d, IDirect3DSwapChain9 *sc, ULONG devrefs)
{
    IDirect3DSurface9 *bb = NULL;
    HR(IDirect3DSwapChain9_GetBackBuffer(sc, 0, D3DBACKBUFFER_TYPE_MONO, &bb), D3D_OK);
    REFS(bb, 1);
    REFS(sc, 1);
    REFS(d, devrefs + 1);
    IDirect3DSwapChain9 *cont = NULL;
    HR(IDirect3DSurface9_GetContainer(bb, &IID_IDirect3DSwapChain9, (void **)&cont), D3D_OK);
    CHECK(cont == sc, "the back buffer's container is %p, want the chain %p", cont, sc);
    IDirect3DSwapChain9_Release(cont);
    IDirect3DDevice9 *no = NULL;
    HR(IDirect3DSurface9_GetContainer(bb, &IID_IDirect3DDevice9, (void **)&no), E_NOINTERFACE);
    CHECK(IDirect3DSurface9_Release(bb) == 0, "back buffer references");
    REFS(d, devrefs);
}

/* SE 9.0c: indices identify distinct surfaces, not the physical images. */
static void t_window_flip(IDirect3D9 *d3d)
{
    DEVMODEA mode = { 0 };
    mode.dmSize = sizeof mode;
    mode.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL;
    mode.dmPelsWidth = 640;
    mode.dmPelsHeight = 480;
    mode.dmBitsPerPel = 16;
    if (ChangeDisplaySettingsA(&mode, CDS_FULLSCREEN) != DISP_CHANGE_SUCCESSFUL) {
        note("no 16-bit desktop for the windowed flip test");
        return;
    }
    D3DPRESENT_PARAMETERS pp = { 0 };
    pp.Windowed = TRUE;
    pp.hDeviceWindow = win;
    pp.BackBufferWidth = pp.BackBufferHeight = 64;
    pp.BackBufferCount = 3;
    pp.Flags = D3DPRESENTFLAG_LOCKABLE_BACKBUFFER;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    IDirect3DDevice9 *d;
    HR(IDirect3D9_CreateDevice(d3d, 0, D3DDEVTYPE_HAL, win, D3DCREATE_SOFTWARE_VERTEXPROCESSING, &pp, &d), D3D_OK);
    IDirect3DSurface9 *s[3], *current;
    for (UINT i = 0; i < 3; i++)
        HR(IDirect3DDevice9_GetBackBuffer(d, 0, i, D3DBACKBUFFER_TYPE_MONO, &s[i]), D3D_OK);
    CHECK(s[0] != s[1] && s[1] != s[2] && s[2] != s[0], "aliased back buffers");
    HR(IDirect3DDevice9_SetRenderTarget(d, 0, s[2]), D3D_OK);
    HR(IDirect3DDevice9_ColorFill(d, s[1], NULL, 0xff00ff00), D3D_OK);
    for (UINT frame = 0; frame < 2; frame++) {
        HR(IDirect3DDevice9_Clear(d, 0, NULL, D3DCLEAR_TARGET, frame ? 0xffffffff : 0xff0000ff, 0, 0), D3D_OK);
        HR(IDirect3DDevice9_Present(d, NULL, NULL, NULL, NULL), D3D_OK);
        HR(IDirect3DDevice9_GetRenderTarget(d, 0, &current), D3D_OK);
        CHECK(current == s[2], "target changed at Present");
        IDirect3DSurface9_Release(current);
        HR(IDirect3DDevice9_GetBackBuffer(d, 0, 0, D3DBACKBUFFER_TYPE_MONO, &current), D3D_OK);
        CHECK(current == s[0], "buffer identity changed at Present");
        D3DLOCKED_RECT lr;
        HR(IDirect3DSurface9_LockRect(current, &lr, NULL, D3DLOCK_READONLY), D3D_OK);
        WORD color = *(WORD *)lr.pBits;
        HR(IDirect3DSurface9_UnlockRect(current), D3D_OK);
        CHECK(frame ? color == 31 : (color == 0x7e0 || color == 0x3e0), "frame %u: pixel %x", frame, color);
        IDirect3DSurface9_Release(current);
    }
    IDirect3DSurface9_Release(s[0]);
    IDirect3DSurface9_Release(s[1]);
    pp.BackBufferCount = 1;
    HR(IDirect3DDevice9_Reset(d, &pp), D3DERR_INVALIDCALL);
    IDirect3DSurface9_Release(s[2]);
    HR(IDirect3DDevice9_Reset(d, &pp), D3D_OK);
    CHECK(!IDirect3DDevice9_Release(d), "windowed flip device references");
    CHECK(ChangeDisplaySettingsA(NULL, 0) == DISP_CHANGE_SUCCESSFUL, "restore desktop");
    note("three independent windowed back buffers");
}

/* a windowed device with an additional swap chain */
static void t_chain(IDirect3D9 *d3d)
{
    IDirect3DDevice9 *d = NULL;
    IDirect3DSwapChain9 *sc = NULL;
    IDirect3DSurface9 *bb = NULL;
    D3DPRESENT_PARAMETERS pp;
    memset(&pp, 0, sizeof pp);
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_COPY;
    pp.BackBufferWidth = pp.BackBufferHeight = 64;
    pp.BackBufferCount = 1;
    pp.hDeviceWindow = win;
    HRESULT hr = IDirect3D9_CreateDevice(d3d, 0, D3DDEVTYPE_HAL, win, D3DCREATE_SOFTWARE_VERTEXPROCESSING, &pp, &d);
    if (FAILED(hr)) {
        note("no windowed device on this desktop (%x): additional swap chains not checked", (unsigned)hr);
        return;
    }
    HR(IDirect3DDevice9_GetSwapChain(d, 0, &sc), D3D_OK);
    check_back(d, sc, 2);
    CHECK(IDirect3DSwapChain9_Release(sc) == 0, "implicit swap chain references");
    HR(IDirect3DDevice9_CreateAdditionalSwapChain(d, &pp, &sc), D3D_OK);
    check_back(d, sc, 2);
    /* the back buffer outlives its chain while the program holds it */
    HR(IDirect3DSwapChain9_GetBackBuffer(sc, 0, D3DBACKBUFFER_TYPE_MONO, &bb), D3D_OK);
    CHECK(IDirect3DSwapChain9_Release(sc) == 0, "swap chain references");
    D3DSURFACE_DESC sd;
    HR(IDirect3DSurface9_GetDesc(bb, &sd), D3D_OK);
    CHECK(sd.Width == 64, "back buffer after its chain: width %u", sd.Width);
    if (on_w98rw)
        HR(IDirect3DSurface9_GetContainer(bb, &IID_IDirect3DSwapChain9, (void **)&sc), E_NOINTERFACE);
    CHECK(IDirect3DSurface9_Release(bb) == 0, "back buffer references after its chain");
    CHECK(IDirect3DDevice9_Release(d) == 0, "windowed device references");
    note("additional swap chain: checked");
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
        VS20, OP_DCL | L(2), DCL(D3DDECLUSAGE_POSITION, 0), DST(RT_INPUT, 0, 15),
        OP_DCL | L(2), DCL(D3DDECLUSAGE_COLOR, 0), DST(RT_INPUT, 1, 15),
        OP_M4x4 | L(3), DST(RT_RASTOUT, 0, 15), SRC(RT_INPUT, 0, XYZW), SRC(RT_CONST, 0, XYZW),
        OP_MOV | L(2), DST(RT_ATTROUT, 0, 15), SRC(RT_INPUT, 1, XYZW), END,
    };
    IDirect3DVertexShader9 *hs = mkvs(s1);
    HR(IDirect3DDevice9_SetFVF(dev, CV_FVF), D3D_OK);
    const char *what[2] = { "fixed function", "vertex shader 2.0" };
    for (int pass = 0; pass < 2; pass++) {
        HR(IDirect3DDevice9_SetVertexShader(dev, pass ? hs : NULL), D3D_OK);
        DWORD t0 = GetTickCount(), n = 0, ms;
        do {
            scene(1);
            HR(IDirect3DDevice9_DrawIndexedPrimitiveUP(dev, D3DPT_TRIANGLELIST, 0, (GRID + 1) * (GRID + 1),
                                                       2 * GRID * GRID, ix, D3DFMT_INDEX16, v, sizeof *v), D3D_OK);
            scene(0);
            n++;
        } while ((ms = GetTickCount() - t0) < 400);
        DWORD tris = n * 2 * GRID * GRID;
        note("speed %s, transformed triangles 640x480x16: %u per second", what[pass],
             (unsigned)(tris * 1000 / (ms ? ms : 1)));
    }
    HR(IDirect3DDevice9_SetVertexShader(dev, NULL), D3D_OK);
    IDirect3DVertexShader9_Release(hs);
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
    HR(IDirect3DDevice9_SetRenderState(dev, D3DRS_LIGHTING, TRUE), D3D_OK);
    HR(IDirect3DDevice9_SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE), D3D_OK);
    D3DLIGHT9 l;
    memset(&l, 0, sizeof l);
    l.Type = D3DLIGHT_DIRECTIONAL;
    l.Diffuse.r = l.Diffuse.g = l.Diffuse.b = 1;
    l.Direction.x = 0.3f; l.Direction.y = -0.5f; l.Direction.z = 0.8f;
    HR(IDirect3DDevice9_SetLight(dev, 0, &l), D3D_OK);
    HR(IDirect3DDevice9_LightEnable(dev, 0, TRUE), D3D_OK);
    D3DMATERIAL9 m;
    memset(&m, 0, sizeof m);
    m.Diffuse.r = 1; m.Diffuse.g = 0.6f; m.Diffuse.b = 0.3f; m.Diffuse.a = 1;
    m.Ambient = m.Diffuse;
    HR(IDirect3DDevice9_SetMaterial(dev, &m), D3D_OK);
    HR(IDirect3DDevice9_SetRenderState(dev, D3DRS_AMBIENT, 0x00202020), D3D_OK);
    HR(IDirect3DDevice9_SetFVF(dev, NV_FVF), D3D_OK);
    DWORD t0 = GetTickCount();
    float a = 0;
    while (GetTickCount() - t0 < 5000) {
        float s, c;
        __asm__("fsincos" : "=t"(c), "=u"(s) : "0"(a));
        D3DMATRIX w;
        mat_id(&w);
        w._11 = c; w._13 = -s; w._31 = s; w._33 = c;
        w._43 = 5;
        D3DMATRIX r;
        mat_id(&r);
        r._22 = 0.8f; r._23 = 0.6f; r._32 = -0.6f; r._33 = 0.8f;
        D3DMATRIX t;
        for (int i = 0; i < 4; i++)
            for (int j = 0; j < 4; j++)
                t.m[i][j] = r.m[i][0] * w.m[0][j] + r.m[i][1] * w.m[1][j] + r.m[i][2] * w.m[2][j] + r.m[i][3] * w.m[3][j];
        HR(IDirect3DDevice9_SetTransform(dev, D3DTS_WORLD, &t), D3D_OK);
        clear(0x301010);
        scene(1);
        HR(IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 12, cube, sizeof cube[0]), D3D_OK);
        scene(0);
        HR(IDirect3DDevice9_Present(dev, NULL, NULL, NULL, NULL), D3D_OK);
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
    wc.lpszClassName = "d3d9test";
    wc.hbrBackground = GetStockObject(BLACK_BRUSH);
    RegisterClassA(&wc);
    win = CreateWindowExA(0, "d3d9test", "D3D9TEST", WS_POPUP | WS_VISIBLE, 0, 0, W, H, NULL, NULL, wc.hInstance, NULL);
    CHECK(win != NULL, "CreateWindow");
    pump();

    IDirect3D9 *d3d = Direct3DCreate9(D3D_SDK_VERSION);
    CHECK(d3d != NULL, "Direct3DCreate9");
    t_adapter_args(d3d);
    t_validator();
    t_adapter(d3d);
    t_modes(d3d);
    D3DPRESENT_PARAMETERS pp;
    dev = gdev = make_device(d3d, &pp);
    if (on_w98rw)
        t_cursor();
    t_clear_tl();
    t_buffers();
    t_light();
    if (on_w98rw)
        t_mip_lifetime();
    t_texture();
    t_surfaces();
    t_shaders();
    t_cube();
    if (on_w98rw)
        t_palettes();
    t_states(d3d, &pp);
    t_formats(&pp);
    t_speed();
    if (!test_mode)
        t_demo();
    gdev = NULL;
    ULONG left = IDirect3DDevice9_Release(dev);
    CHECK(left == 0, "device references left: %u", (unsigned)left);
    t_chain(d3d);
    if (on_w98rw)
        t_window_flip(d3d);
    CHECK(IDirect3D9_Release(d3d) == 0, "Direct3D references");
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
