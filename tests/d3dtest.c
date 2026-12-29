/* D3DTEST.EXE - Direct3D Immediate Mode checks for win98rw's D3DIM.DLL
 * (stage DX-6): the interfaces of DirectX 3, 5, 6 and 7, device
 * enumeration, devices on system memory targets, and pixels: clears,
 * flat and Gouraud triangles, the fill rule, the depth test, textures
 * (point sampled, colour keyed, legacy texture handles), alpha blending,
 * fog, transformed and lit vertices with near-plane clipping, a 32-bit
 * target, execute buffers; then speed numbers (small Gouraud triangles,
 * textured fill rate, transformed and lit triangles).
 *
 * Imports only DDRAW, USER32, GDI32 and KERNEL32 and runs on Windows 98
 * too, for comparison: there it writes D3DTEST.LOG instead of the debug
 * console. "D3DTEST /T" runs the checks and exits; without /T it also
 * shows a spinning textured cube for a few seconds at 640x480x16.
 * /H runs just the 16-bit display driver HAL test.
 * The exit code is the failed check, 0 = pass.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <ddraw.h>
#include <d3d.h>
#define TEST "D3DTEST"
#define TEST_SCREEN
#define TEST_FAILS 399
#include "lib/test.h"

int memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *p = a, *q = b;
    for (; n; n--, p++, q++)
        if (*p != *q)
            return *p - *q;
    return 0;
}

static int speed_only;
static HWND win;

static int iabs(int v) { return v < 0 ? -v : v; }

/* --------------------------------------------------------------- vertices */

struct tl {
    float x, y, z, rhw;
    DWORD c, s;
    float u, v;
};
#define TL_FVF (D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_SPECULAR | D3DFVF_TEX1)

static struct tl tv(float x, float y, float z, DWORD c, float u, float v)
{
    struct tl t = { x, y, z, 1.0f, c, 0xFF000000, u, v };
    return t;
}

/* a rectangle as two triangles (6 vertices) */
static void quad(struct tl *o, float x0, float y0, float x1, float y1, float z, DWORD c)
{
    o[0] = tv(x0, y0, z, c, 0, 0);
    o[1] = tv(x1, y0, z, c, 1, 0);
    o[2] = tv(x0, y1, z, c, 0, 1);
    o[3] = tv(x1, y0, z, c, 1, 0);
    o[4] = tv(x1, y1, z, c, 1, 1);
    o[5] = tv(x0, y1, z, c, 0, 1);
}

/* ------------------------------------------------------- DirectDraw 7 side */

static void pf565(DDPIXELFORMAT *f)
{
    f->dwSize = sizeof *f;
    f->dwFlags = DDPF_RGB;
    f->dwRGBBitCount = 16;
    f->dwRBitMask = 0xF800;
    f->dwGBitMask = 0x7E0;
    f->dwBBitMask = 0x1F;
}

static void pf32(DDPIXELFORMAT *f)
{
    f->dwSize = sizeof *f;
    f->dwFlags = DDPF_RGB;
    f->dwRGBBitCount = 32;
    f->dwRBitMask = 0xFF0000;
    f->dwGBitMask = 0xFF00;
    f->dwBBitMask = 0xFF;
}

static IDirectDrawSurface7 *mk7(IDirectDraw7 *dd, int w, int h, int bpp, DWORD caps)
{
    DDSURFACEDESC2 d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    d.ddsCaps.dwCaps = caps & DDSCAPS_VIDEOMEMORY ? caps : caps | DDSCAPS_SYSTEMMEMORY;
    d.dwWidth = (DWORD)w;
    d.dwHeight = (DWORD)h;
    if (bpp == 32)
        pf32(&d.ddpfPixelFormat);
    else
        pf565(&d.ddpfPixelFormat);
    IDirectDrawSurface7 *s = NULL;
    HR(IDirectDraw7_CreateSurface(dd, &d, &s, NULL), DD_OK);
    return s;
}

static IDirectDrawSurface7 *mk_z7_mem(IDirectDraw7 *dd, IDirectDrawSurface7 *rt, int w, int h, DWORD mem)
{
    DDSURFACEDESC2 d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    d.ddsCaps.dwCaps = DDSCAPS_ZBUFFER | mem;
    d.dwWidth = (DWORD)w;
    d.dwHeight = (DWORD)h;
    d.ddpfPixelFormat.dwSize = sizeof d.ddpfPixelFormat;
    d.ddpfPixelFormat.dwFlags = DDPF_ZBUFFER;
    d.ddpfPixelFormat.dwZBufferBitDepth = 16;
    d.ddpfPixelFormat.dwZBitMask = 0xFFFF;
    IDirectDrawSurface7 *z = NULL;
    HR(IDirectDraw7_CreateSurface(dd, &d, &z, NULL), DD_OK);
    HR(IDirectDrawSurface7_AddAttachedSurface(rt, z), DD_OK);
    return z;
}

static IDirectDrawSurface7 *mk_z7(IDirectDraw7 *dd, IDirectDrawSurface7 *rt, int w, int h)
{
    return mk_z7_mem(dd, rt, w, h, DDSCAPS_SYSTEMMEMORY);
}

static BYTE *lock7(IDirectDrawSurface7 *s, LONG *pitch)
{
    DDSURFACEDESC2 d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    HR(IDirectDrawSurface7_Lock(s, NULL, &d, DDLOCK_WAIT, NULL), DD_OK);
    *pitch = d.lPitch;
    return d.lpSurface;
}

/* a pixel of a 565 or 32-bit target as 0xRRGGBB (565 widened) */
static DWORD rgb_at(IDirectDrawSurface7 *s, int x, int y, int bpp)
{
    LONG pitch;
    BYTE *p = lock7(s, &pitch);
    DWORD v;
    if (bpp == 32) {
        v = ((DWORD *)(p + y * pitch))[x] & 0xFFFFFF;
    } else {
        DWORD w = ((WORD *)(p + y * pitch))[x];
        DWORD r = (w >> 11) << 3, g = ((w >> 5) & 63) << 2, b = (w & 31) << 3;
        v = (r | r >> 5) << 16 | (g | g >> 6) << 8 | (b | b >> 5);
    }
    IDirectDrawSurface7_Unlock(s, NULL);
    return v;
}

static int near_rgb(DWORD a, DWORD b, int tol)
{
    for (int sh = 0; sh < 24; sh += 8)
        if (iabs((int)((a >> sh) & 255) - (int)((b >> sh) & 255)) > tol)
            return 0;
    return 1;
}

#define PIX(s, x, y, want, tol) do { DWORD got_ = rgb_at(s, x, y, 16); \
    CHECK(near_rgb(got_, want, tol), "pixel (%d,%d) is %06x, want %06x", x, y, (unsigned)got_, (unsigned)(want)); } while (0)

static int dev_count, have_rgb, have_ramp, have_mmx, have_hal;
static HRESULT WINAPI devs3_cb(GUID *g, char *desc, char *name, D3DDEVICEDESC *hw, D3DDEVICEDESC *sw, void *ctx)
{
    dev_count++;
    if (IsEqualGUID(g, &IID_IDirect3DRGBDevice)) {
        have_rgb = 1;
        CHECK(sw->dwFlags & D3DDD_COLORMODEL, "RGB device desc has no colour model");
        CHECK(sw->dcmColorModel == D3DCOLOR_RGB, "RGB device colour model %u", (unsigned)sw->dcmColorModel);
        CHECK(sw->dwDeviceRenderBitDepth & DDBD_16, "RGB device does not render 16 bits");
    }
    if (IsEqualGUID(g, &IID_IDirect3DRampDevice))
        have_ramp = 1;
    if (IsEqualGUID(g, &IID_IDirect3DMMXDevice))
        have_mmx = 1;
    if (IsEqualGUID(g, &IID_IDirect3DHALDevice))
        have_hal = 1;
    note("device \"%s\" (%s)", desc, name);
    return D3DENUMRET_OK;
}

static int dev7_count, dev7_rgb;
static HRESULT WINAPI devs7_cb(char *desc, char *name, D3DDEVICEDESC7 *d, void *ctx)
{
    dev7_count++;
    if (IsEqualGUID(&d->deviceGUID, &IID_IDirect3DRGBDevice)) {
        dev7_rgb = 1;
        CHECK(d->wMaxTextureBlendStages >= 2, "blend stages %u", d->wMaxTextureBlendStages);
        if (on_w98rw)           /* Windows 98's RGB device does not report it */
            CHECK(d->dwDevCaps & D3DDEVCAPS_DRAWPRIMITIVES2, "no DRAWPRIMITIVES2 cap");
    }
    return D3DENUMRET_OK;
}

static int z16_seen;
static HRESULT WINAPI zfmt_cb(DDPIXELFORMAT *f, void *ctx)
{
    if ((f->dwFlags & DDPF_ZBUFFER) && f->dwZBufferBitDepth == 16)
        z16_seen = 1;
    return D3DENUMRET_OK;
}

static int tex565_seen, tex8888_seen, tex_count;
static HRESULT WINAPI texfmt_cb(DDPIXELFORMAT *f, void *ctx)
{
    tex_count++;
    if ((f->dwFlags & DDPF_RGB) && f->dwRGBBitCount == 16 && f->dwRBitMask == 0xF800)
        tex565_seen = 1;
    if ((f->dwFlags & DDPF_RGB) && (f->dwFlags & DDPF_ALPHAPIXELS) && f->dwRGBBitCount == 32)
        tex8888_seen = 1;
    return D3DENUMRET_OK;
}

static IDirectDrawSurface7 *checker_texture(IDirectDraw7 *dd, WORD a, WORD b)
{
    IDirectDrawSurface7 *t = mk7(dd, 8, 8, 16, DDSCAPS_TEXTURE);
    LONG pitch;
    BYTE *p = lock7(t, &pitch);
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++)
            ((WORD *)(p + y * pitch))[x] = ((x ^ y) & 1) ? b : a;
    HR(IDirectDrawSurface7_Unlock(t, NULL), DD_OK);
    return t;
}

static void draw(IDirect3DDevice7 *dev, D3DPRIMITIVETYPE pt, const struct tl *v, int n)
{
    HR(IDirect3DDevice7_DrawPrimitive(dev, pt, TL_FVF, (void *)v, (DWORD)n, 0), D3D_OK);
}

static void rs(IDirect3DDevice7 *dev, D3DRENDERSTATETYPE s, DWORD v)
{
    HR(IDirect3DDevice7_SetRenderState(dev, s, v), D3D_OK);
}

static void clear(IDirect3DDevice7 *dev, DWORD c)
{
    HR(IDirect3DDevice7_Clear(dev, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, c, 1.0f, 0), D3D_OK);
}

static void ident(D3DMATRIX *m)
{
    memset(m, 0, sizeof *m);
    m->_11 = m->_22 = m->_33 = m->_44 = 1;
}

/* perspective: 90 degrees, near 1, far 100 */
static void persp(D3DMATRIX *m)
{
    memset(m, 0, sizeof *m);
    float n = 1, f = 100;
    m->_11 = 1;
    m->_22 = 1;
    m->_33 = f / (f - n);
    m->_34 = 1;
    m->_43 = -n * f / (f - n);
}

struct xyzc { float x, y, z; DWORD c; };
struct xyzn { float x, y, z, nx, ny, nz; };

static void t_dx7(void)
{
    IDirectDraw7 *dd = NULL;
    HR(DirectDrawCreateEx(NULL, (void **)&dd, &IID_IDirectDraw7, NULL), DD_OK);
    HR(IDirectDraw7_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
    IDirect3D7 *d3d = NULL;
    HR(IDirectDraw7_QueryInterface(dd, &IID_IDirect3D7, (void **)&d3d), DD_OK);
    IDirect3D3 *d3d3 = NULL;
    HR(IDirectDraw7_QueryInterface(dd, &IID_IDirect3D3, (void **)&d3d3), E_NOINTERFACE);
    HR(IDirect3D7_EnumDevices(d3d, devs7_cb, NULL), D3D_OK);
    CHECK(dev7_rgb, "Direct3D 7 lists no RGB device (%d devices)", dev7_count);
    HR(IDirect3D7_EnumZBufferFormats(d3d, &IID_IDirect3DRGBDevice, zfmt_cb, NULL), D3D_OK);
    CHECK(z16_seen, "no 16-bit depth format");

    const int W = 64, H = 64;
    IDirectDrawSurface7 *rt = mk7(dd, W, H, 16, DDSCAPS_OFFSCREENPLAIN);
    IDirect3DDevice7 *dev = NULL;
    HR(IDirect3D7_CreateDevice(d3d, &IID_IDirect3DRGBDevice, rt, &dev), DDERR_INVALIDCAPS);
    IDirectDrawSurface7_Release(rt);
    rt = mk7(dd, W, H, 16, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE);
    IDirectDrawSurface7 *z = mk_z7(dd, rt, W, H);
    HR(IDirect3D7_CreateDevice(d3d, &IID_IDirect3DRGBDevice, rt, &dev), D3D_OK);
    HR(IDirect3DDevice7_EnumTextureFormats(dev, texfmt_cb, NULL), D3D_OK);
    CHECK(tex565_seen && tex8888_seen, "texture formats: 565 %d, 8888 %d (%d formats)", tex565_seen, tex8888_seen, tex_count);
    D3DDEVICEDESC7 caps;
    HR(IDirect3DDevice7_GetCaps(dev, &caps), D3D_OK);
    CHECK(IsEqualGUID(&caps.deviceGUID, &IID_IDirect3DRGBDevice), "device GUID");

    /* clear */
    clear(dev, 0x0000FF);
    PIX(rt, 5, 5, 0x0000FF, 0);
    PIX(rt, 63, 63, 0x0000FF, 0);
    if (on_w98rw) {
        /* More than one DP2 buffer, with clipped and empty rectangles. */
        static D3DRECT rects[4097];
        D3DVIEWPORT7 small = { 4, 4, 56, 56, 0, 1 }, full = { 0, 0, 64, 64, 0, 1 };
        HR(IDirect3DDevice7_SetViewport(dev, &small), D3D_OK);
        rects[0] = (D3DRECT){ { 0 }, { 0 }, { 2 }, { 2 } };
        for (int i = 1; i < 4096; i++)
            rects[i] = (D3DRECT){ { 3 }, { 3 }, { 5 }, { 5 } };
        rects[4096] = (D3DRECT){ { 59 }, { 59 }, { 64 }, { 64 } };
        HR(IDirect3DDevice7_Clear(dev, 4097, rects, D3DCLEAR_TARGET, 0x00FF00, 1, 0), D3D_OK);
        PIX(rt, 4, 4, 0x00FF00, 0);
        PIX(rt, 59, 59, 0x00FF00, 0);
        PIX(rt, 3, 3, 0x0000FF, 0);
        PIX(rt, 60, 60, 0x0000FF, 0);
        PIX(rt, 32, 32, 0x0000FF, 0);
        HR(IDirect3DDevice7_SetViewport(dev, &full), D3D_OK);
        clear(dev, 0x0000FF);
    }
    HR(IDirect3DDevice7_BeginScene(dev), D3D_OK);
    HR(IDirect3DDevice7_BeginScene(dev), D3DERR_SCENE_IN_SCENE);

    /* a flat red triangle: inside red, outside blue */
    struct tl v[12];
    v[0] = tv(0, 0, 0.5f, 0xFFFF0000, 0, 0);
    v[1] = tv(32, 0, 0.5f, 0xFFFF0000, 0, 0);
    v[2] = tv(0, 32, 0.5f, 0xFFFF0000, 0, 0);
    draw(dev, D3DPT_TRIANGLELIST, v, 3);
    PIX(rt, 4, 4, 0xFF0000, 0);
    PIX(rt, 30, 30, 0x0000FF, 0);
    PIX(rt, 0, 0, 0xFF0000, 0);        /* the top-left corner is on the top and left edges: drawn */
    PIX(rt, 32, 0, 0x0000FF, 0);       /* the right corner: not */

    /* the fill rule: two triangles sharing an edge, added: no pixel twice */
    clear(dev, 0);
    rs(dev, D3DRENDERSTATE_ALPHABLENDENABLE, TRUE);
    rs(dev, D3DRENDERSTATE_SRCBLEND, D3DBLEND_ONE);
    rs(dev, D3DRENDERSTATE_DESTBLEND, D3DBLEND_ONE);
    v[0] = tv(8.3f, 8.3f, 0.5f, 0xFF004000, 0, 0);
    v[1] = tv(24.6f, 9.1f, 0.5f, 0xFF004000, 0, 0);
    v[2] = tv(7.7f, 23.9f, 0.5f, 0xFF004000, 0, 0);
    v[3] = v[1];
    v[4] = tv(25.2f, 24.4f, 0.5f, 0xFF004000, 0, 0);
    v[5] = v[2];
    draw(dev, D3DPT_TRIANGLELIST, v, 6);
    {
        LONG pitch;
        BYTE *p = lock7(rt, &pitch);
        int bad = 0, drawn = 0;
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                WORD w = ((WORD *)(p + y * pitch))[x];
                if (w == (16 << 5))
                    drawn++;
                else if (w)
                    bad++;
            }
        IDirectDrawSurface7_Unlock(rt, NULL);
        CHECK(!bad, "%d pixels drawn twice (or wrong)", bad);
        CHECK(drawn > 200 && drawn < 320, "%d pixels in the quad", drawn);
    }
    rs(dev, D3DRENDERSTATE_ALPHABLENDENABLE, FALSE);

    /* Gouraud: black to white from left to right */
    clear(dev, 0);
    v[0] = tv(0, 0, 0.5f, 0xFF000000, 0, 0);
    v[1] = tv(64, 0, 0.5f, 0xFFFFFFFF, 0, 0);
    v[2] = tv(0, 64, 0.5f, 0xFF000000, 0, 0);
    v[3] = v[1];
    v[4] = tv(64, 64, 0.5f, 0xFFFFFFFF, 0, 0);
    v[5] = v[2];
    draw(dev, D3DPT_TRIANGLELIST, v, 6);
    PIX(rt, 32, 20, 0x808080, 12);
    PIX(rt, 2, 40, 0x000000, 12);
    PIX(rt, 61, 40, 0xFFFFFF, 12);
    /* flat shading: the first vertex's colour */
    rs(dev, D3DRENDERSTATE_SHADEMODE, D3DSHADE_FLAT);
    draw(dev, D3DPT_TRIANGLELIST, v + 3, 3);
    PIX(rt, 60, 50, 0xFFFFFF, 0);
    rs(dev, D3DRENDERSTATE_SHADEMODE, D3DSHADE_GOURAUD);

    /* depth: green in front, red behind it */
    rs(dev, D3DRENDERSTATE_ZENABLE, D3DZB_TRUE);
    rs(dev, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
    rs(dev, D3DRENDERSTATE_ZFUNC, D3DCMP_LESSEQUAL);
    clear(dev, 0x0000FF);
    quad(v, 10, 10, 40, 40, 0.3f, 0xFF00FF00);
    draw(dev, D3DPT_TRIANGLELIST, v, 6);
    quad(v, 20, 20, 50, 50, 0.6f, 0xFFFF0000);
    draw(dev, D3DPT_TRIANGLELIST, v, 6);
    PIX(rt, 30, 30, 0x00FF00, 0);
    PIX(rt, 45, 45, 0xFF0000, 0);
    PIX(rt, 15, 15, 0x00FF00, 0);
    /* without the test, or with the depth buffer off */
    rs(dev, D3DRENDERSTATE_ZFUNC, D3DCMP_ALWAYS);
    quad(v, 25, 25, 35, 35, 0.9f, 0xFFFFFF00);
    draw(dev, D3DPT_TRIANGLELIST, v, 6);
    PIX(rt, 30, 30, 0xFFFF00, 0);
    rs(dev, D3DRENDERSTATE_ZFUNC, D3DCMP_LESSEQUAL);
    rs(dev, D3DRENDERSTATE_ZENABLE, D3DZB_FALSE);
    quad(v, 26, 26, 34, 34, 0.95f, 0xFF00FFFF);
    draw(dev, D3DPT_TRIANGLELIST, v, 6);
    PIX(rt, 30, 30, 0x00FFFF, 0);

    /* a texture, point sampled: an 8x8 checker on 32x32 pixels */
    IDirectDrawSurface7 *tex = checker_texture(dd, 0xF800, 0xFFFF);
    HR(IDirect3DDevice7_SetTexture(dev, 0, tex), D3D_OK);
    clear(dev, 0x0000FF);
    quad(v, 0, 0, 32, 32, 0.5f, 0xFFFFFFFF);
    draw(dev, D3DPT_TRIANGLELIST, v, 6);
    PIX(rt, 2, 2, 0xFF0000, 0);
    PIX(rt, 6, 2, 0xFFFFFF, 0);
    PIX(rt, 6, 6, 0xFF0000, 0);
    PIX(rt, 29, 2, 0xFFFFFF, 0);
    PIX(rt, 40, 2, 0x0000FF, 0);
    /* modulated with the vertex colour */
    quad(v, 0, 0, 32, 32, 0.5f, 0xFF808080);
    draw(dev, D3DPT_TRIANGLELIST, v, 6);
    PIX(rt, 6, 2, 0x808080, 8);
    /* wrapped: u and v 0..2 repeat the texture */
    quad(v, 32, 32, 64, 64, 0.5f, 0xFFFFFFFF);
    for (int i = 0; i < 6; i++) { v[i].u *= 2; v[i].v *= 2; }
    draw(dev, D3DPT_TRIANGLELIST, v, 6);
    PIX(rt, 33, 33, 0xFF0000, 0);
    PIX(rt, 35, 33, 0xFFFFFF, 0);
    PIX(rt, 49, 33, 0xFF0000, 0);
    /* the colour key: white texels let the background through */
    DDCOLORKEY ck = { 0xFFFF, 0xFFFF };
    HR(IDirectDrawSurface7_SetColorKey(tex, DDCKEY_SRCBLT, &ck), DD_OK);
    rs(dev, D3DRENDERSTATE_COLORKEYENABLE, TRUE);
    clear(dev, 0x0000FF);
    quad(v, 0, 0, 32, 32, 0.5f, 0xFFFFFFFF);
    draw(dev, D3DPT_TRIANGLELIST, v, 6);
    PIX(rt, 2, 2, 0xFF0000, 0);
    PIX(rt, 6, 2, 0x0000FF, 0);
    rs(dev, D3DRENDERSTATE_COLORKEYENABLE, FALSE);
    draw(dev, D3DPT_TRIANGLELIST, v, 6);
    PIX(rt, 6, 2, 0xFFFFFF, 0);
    /* bilinear: between a red and a white texel */
    HR(IDirect3DDevice7_SetTextureStageState(dev, 0, D3DTSS_MAGFILTER, D3DTFG_LINEAR), D3D_OK);
    HR(IDirect3DDevice7_SetTextureStageState(dev, 0, D3DTSS_MINFILTER, D3DTFN_LINEAR), D3D_OK);
    draw(dev, D3DPT_TRIANGLELIST, v, 6);
    PIX(rt, 4, 1, 0xFF8080, 24);
    HR(IDirect3DDevice7_SetTextureStageState(dev, 0, D3DTSS_MAGFILTER, D3DTFG_POINT), D3D_OK);
    HR(IDirect3DDevice7_SetTextureStageState(dev, 0, D3DTSS_MINFILTER, D3DTFN_POINT), D3D_OK);
    HR(IDirect3DDevice7_SetTexture(dev, 0, NULL), D3D_OK);

    /* alpha blending: half white over blue */
    clear(dev, 0x0000FF);
    rs(dev, D3DRENDERSTATE_ALPHABLENDENABLE, TRUE);
    rs(dev, D3DRENDERSTATE_SRCBLEND, D3DBLEND_SRCALPHA);
    rs(dev, D3DRENDERSTATE_DESTBLEND, D3DBLEND_INVSRCALPHA);
    quad(v, 0, 0, 32, 32, 0.5f, 0x80FFFFFF);
    draw(dev, D3DPT_TRIANGLELIST, v, 6);
    PIX(rt, 10, 10, 0x8080FF, 10);
    rs(dev, D3DRENDERSTATE_ALPHABLENDENABLE, FALSE);
    /* alpha test */
    rs(dev, D3DRENDERSTATE_ALPHATESTENABLE, TRUE);
    rs(dev, D3DRENDERSTATE_ALPHAFUNC, D3DCMP_GREATER);
    rs(dev, D3DRENDERSTATE_ALPHAREF, 0x90);
    quad(v, 0, 0, 32, 32, 0.5f, 0x80FF0000);
    draw(dev, D3DPT_TRIANGLELIST, v, 6);
    PIX(rt, 10, 10, 0x8080FF, 10);
    if (on_w98rw) {
        /* Alpha-only texels without a mask use the entire sample. The
         * left half fails the alpha test, the right half passes. */
        DDSURFACEDESC2 d = { 0 };
        d.dwSize = sizeof d;
        d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
        d.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_SYSTEMMEMORY;
        d.dwWidth = d.dwHeight = 4;
        d.ddpfPixelFormat.dwSize = sizeof d.ddpfPixelFormat;
        d.ddpfPixelFormat.dwFlags = DDPF_ALPHA;
        d.ddpfPixelFormat.dwAlphaBitDepth = 32;
        IDirectDrawSurface7 *a = NULL;
        HR(IDirectDraw7_CreateSurface(dd, &d, &a, NULL), DD_OK);
        LONG pitch;
        BYTE *bits = lock7(a, &pitch);
        for (int y = 0; y < 4; y++)
            for (int x = 0; x < 4; x++)
                ((DWORD *)(bits + y * pitch))[x] = x < 2 ? 0x20ffffff : 0xe0000000;
        HR(IDirectDrawSurface7_Unlock(a, NULL), DD_OK);
        HR(IDirect3DDevice7_SetTexture(dev, 0, a), D3D_OK);
        clear(dev, 0x0000ff);
        quad(v, 0, 0, 32, 32, 0.5f, 0xffffffff);
        draw(dev, D3DPT_TRIANGLELIST, v, 6);
        PIX(rt, 6, 10, 0x0000ff, 0);
        PIX(rt, 26, 10, 0, 0);
        HR(IDirect3DDevice7_SetTexture(dev, 0, NULL), D3D_OK);
        IDirectDrawSurface7_Release(a);
    }
    rs(dev, D3DRENDERSTATE_ALPHATESTENABLE, FALSE);

    /* fog: the specular alpha of the vertices is the fog factor */
    rs(dev, D3DRENDERSTATE_FOGENABLE, TRUE);
    rs(dev, D3DRENDERSTATE_FOGCOLOR, 0x00FF00);
    quad(v, 0, 0, 32, 32, 0.5f, 0xFFFF0000);
    for (int i = 0; i < 6; i++)
        v[i].s = 0;
    draw(dev, D3DPT_TRIANGLELIST, v, 6);
    PIX(rt, 10, 10, 0x00FF00, 0);
    for (int i = 0; i < 6; i++)
        v[i].s = 0xFF000000;
    draw(dev, D3DPT_TRIANGLELIST, v, 6);
    PIX(rt, 10, 10, 0xFF0000, 0);
    rs(dev, D3DRENDERSTATE_FOGENABLE, FALSE);
    /* specular is added */
    rs(dev, D3DRENDERSTATE_SPECULARENABLE, TRUE);
    quad(v, 0, 0, 32, 32, 0.5f, 0xFF800000);
    for (int i = 0; i < 6; i++)
        v[i].s = 0xFF000080;
    draw(dev, D3DPT_TRIANGLELIST, v, 6);
    PIX(rt, 10, 10, 0x800080, 8);
    rs(dev, D3DRENDERSTATE_SPECULARENABLE, FALSE);

    /* untransformed vertices: perspective projection, near-plane clipping */
    D3DMATRIX m;
    ident(&m);
    HR(IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_WORLD, &m), D3D_OK);
    HR(IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_VIEW, &m), D3D_OK);
    persp(&m);
    HR(IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_PROJECTION, &m), D3D_OK);
    D3DVIEWPORT7 vp = { 0, 0, (DWORD)W, (DWORD)H, 0, 1 };
    HR(IDirect3DDevice7_SetViewport(dev, &vp), D3D_OK);
    rs(dev, D3DRENDERSTATE_LIGHTING, FALSE);
    rs(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);
    clear(dev, 0);
    struct xyzc c3[3] = { { -1, -1, 2, 0xFF00FF00 }, { 1, -1, 2, 0xFF00FF00 }, { 0, 1, -1, 0xFF00FF00 } };
    HR(IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLELIST, D3DFVF_XYZ | D3DFVF_DIFFUSE, c3, 3, 0), D3D_OK);
    PIX(rt, 32, 45, 0x00FF00, 0);
    PIX(rt, 32, 30, 0x000000, 0);
    PIX(rt, 5, 46, 0x000000, 0);
    /* all of it in front: the corners land where the projection says */
    clear(dev, 0);
    struct xyzc c4[4] = { { -1, 1, 2, 0xFFFF0000 }, { 1, 1, 2, 0xFFFF0000 }, { -1, -1, 2, 0xFFFF0000 }, { 1, -1, 2, 0xFFFF0000 } };
    HR(IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, D3DFVF_XYZ | D3DFVF_DIFFUSE, c4, 4, 0), D3D_OK);
    PIX(rt, 17, 17, 0xFF0000, 0);
    PIX(rt, 46, 46, 0xFF0000, 0);
    PIX(rt, 14, 14, 0x000000, 0);
    PIX(rt, 49, 49, 0x000000, 0);
    /* indexed */
    clear(dev, 0);
    WORD ix[6] = { 0, 1, 2, 2, 1, 3 };
    HR(IDirect3DDevice7_DrawIndexedPrimitive(dev, D3DPT_TRIANGLELIST, D3DFVF_XYZ | D3DFVF_DIFFUSE, c4, 4, ix, 6, 0), D3D_OK);
    PIX(rt, 20, 40, 0xFF0000, 0);
    PIX(rt, 40, 20, 0xFF0000, 0);

    if (on_w98rw) {
        /* A visible triangle in each batch, with degenerate triangles
         * between them. Both batches need the same vertex stream. */
        enum { N = 32772 };
        static WORD many[N];
        memcpy(many, ix, 3 * sizeof(WORD));
        memcpy(many + N - 3, ix + 3, 3 * sizeof(WORD));
        clear(dev, 0);
        HR(IDirect3DDevice7_DrawIndexedPrimitive(dev, D3DPT_TRIANGLELIST, D3DFVF_XYZ | D3DFVF_DIFFUSE,
                                                c4, 4, many, N, 0), D3D_OK);
        PIX(rt, 20, 20, 0xFF0000, 0);
        PIX(rt, 43, 43, 0xFF0000, 0);
        /* Transformed lists, strips and fans go straight into DP2. */
        v[0] = tv(16, 16, 0.5f, 0xFF00FF00, 0, 0);
        v[1] = tv(48, 16, 0.5f, 0xFF00FF00, 0, 0);
        v[2] = tv(16, 48, 0.5f, 0xFF00FF00, 0, 0);
        v[3] = tv(48, 48, 0.5f, 0xFF00FF00, 0, 0);
        clear(dev, 0);
        HR(IDirect3DDevice7_DrawIndexedPrimitive(dev, D3DPT_TRIANGLELIST, TL_FVF, v, 4, many, N, 0), D3D_OK);
        PIX(rt, 20, 20, 0x00FF00, 0);
        PIX(rt, 43, 43, 0x00FF00, 0);
        WORD strip[] = { 0, 1, 2, 3 }, fan[] = { 0, 1, 3, 2 };
        clear(dev, 0);
        HR(IDirect3DDevice7_DrawIndexedPrimitive(dev, D3DPT_TRIANGLESTRIP, TL_FVF, v, 4, strip, 4, 0), D3D_OK);
        PIX(rt, 43, 43, 0x00FF00, 0);
        clear(dev, 0);
        HR(IDirect3DDevice7_DrawIndexedPrimitive(dev, D3DPT_TRIANGLEFAN, TL_FVF, v, 4, fan, 4, 0), D3D_OK);
        PIX(rt, 20, 43, 0x00FF00, 0);
        clear(dev, 0);
        HR(IDirect3DDevice7_DrawIndexedPrimitive(dev, D3DPT_LINESTRIP, TL_FVF, v, 4, fan, 4, 0), D3D_OK);
        PIX(rt, 32, 16, 0x00FF00, 0);
        PIX(rt, 48, 32, 0x00FF00, 0);
        clear(dev, 0);
        HR(IDirect3DDevice7_DrawIndexedPrimitive(dev, D3DPT_POINTLIST, TL_FVF, v, 4, fan, 3, 0), D3D_OK);
        PIX(rt, 16, 16, 0x00FF00, 0);
        PIX(rt, 48, 48, 0x00FF00, 0);
        PIX(rt, 16, 48, 0x000000, 0);
    }

    /* lighting: a directional light straight onto the quad, then from behind */
    rs(dev, D3DRENDERSTATE_LIGHTING, TRUE);
    rs(dev, D3DRENDERSTATE_AMBIENT, 0);
    D3DMATERIAL7 mat;
    memset(&mat, 0, sizeof mat);
    mat.diffuse.r = mat.diffuse.g = mat.diffuse.b = mat.diffuse.a = 1;
    HR(IDirect3DDevice7_SetMaterial(dev, &mat), D3D_OK);
    D3DLIGHT7 l;
    memset(&l, 0, sizeof l);
    l.dltType = D3DLIGHT_DIRECTIONAL;
    l.dcvDiffuse.r = l.dcvDiffuse.g = l.dcvDiffuse.b = 1;
    l.dvDirection.z = 1;
    HR(IDirect3DDevice7_SetLight(dev, 0, &l), D3D_OK);
    HR(IDirect3DDevice7_LightEnable(dev, 0, TRUE), D3D_OK);
    struct xyzn n4[4] = { { -1, 1, 2, 0, 0, -1 }, { 1, 1, 2, 0, 0, -1 }, { -1, -1, 2, 0, 0, -1 }, { 1, -1, 2, 0, 0, -1 } };
    clear(dev, 0x0000FF);
    HR(IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, D3DFVF_XYZ | D3DFVF_NORMAL, n4, 4, 0), D3D_OK);
    PIX(rt, 32, 32, 0xFFFFFF, 8);
    l.dvDirection.z = -1;
    HR(IDirect3DDevice7_SetLight(dev, 0, &l), D3D_OK);
    HR(IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, D3DFVF_XYZ | D3DFVF_NORMAL, n4, 4, 0), D3D_OK);
    PIX(rt, 32, 32, 0x000000, 8);
    rs(dev, D3DRENDERSTATE_AMBIENT, 0x00404040);
    mat.ambient.r = mat.ambient.g = mat.ambient.b = 1;
    HR(IDirect3DDevice7_SetMaterial(dev, &mat), D3D_OK);
    HR(IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, D3DFVF_XYZ | D3DFVF_NORMAL, n4, 4, 0), D3D_OK);
    PIX(rt, 32, 32, 0x404040, 8);
    rs(dev, D3DRENDERSTATE_LIGHTING, FALSE);
    rs(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_CCW);

    /* culling: counter-clockwise triangles go */
    clear(dev, 0);
    v[0] = tv(0, 0, 0.5f, 0xFFFFFFFF, 0, 0);
    v[1] = tv(0, 32, 0.5f, 0xFFFFFFFF, 0, 0);
    v[2] = tv(32, 0, 0.5f, 0xFFFFFFFF, 0, 0);
    draw(dev, D3DPT_TRIANGLELIST, v, 3);
    PIX(rt, 4, 4, 0x000000, 0);
    rs(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);
    draw(dev, D3DPT_TRIANGLELIST, v, 3);
    PIX(rt, 4, 4, 0xFFFFFF, 0);
    rs(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_CCW);

    HR(IDirect3DDevice7_EndScene(dev), D3D_OK);
    HR(IDirect3DDevice7_EndScene(dev), D3DERR_SCENE_NOT_IN_SCENE);

    /* a 32-bit target */
    IDirectDrawSurface7 *rt32 = mk7(dd, 32, 32, 32, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE);
    IDirect3DDevice7 *dev32 = NULL;
    HR(IDirect3D7_CreateDevice(d3d, &IID_IDirect3DRGBDevice, rt32, &dev32), D3D_OK);
    HR(IDirect3DDevice7_Clear(dev32, 0, NULL, D3DCLEAR_TARGET, 0x00123456, 1.0f, 0), D3D_OK);
    CHECK(rgb_at(rt32, 31, 31, 32) == 0x123456, "32-bit clear: %06x", (unsigned)rgb_at(rt32, 31, 31, 32));
    v[0] = tv(0, 0, 0.5f, 0xFFFF8000, 0, 0);
    v[1] = tv(32, 0, 0.5f, 0xFFFF8000, 0, 0);
    v[2] = tv(0, 32, 0.5f, 0xFFFF8000, 0, 0);
    HR(IDirect3DDevice7_BeginScene(dev32), D3D_OK);
    draw(dev32, D3DPT_TRIANGLELIST, v, 3);
    HR(IDirect3DDevice7_EndScene(dev32), D3D_OK);
    CHECK(rgb_at(rt32, 3, 3, 32) == 0xFF8000, "32-bit triangle: %06x", (unsigned)rgb_at(rt32, 3, 3, 32));
    CHECK(IDirect3DDevice7_Release(dev32) == 0, "32-bit device still referenced");
    IDirectDrawSurface7_Release(rt32);

    CHECK(IDirect3DDevice7_Release(dev) == 0, "device still referenced");
    IDirectDrawSurface7_Release(tex);
    IDirectDrawSurface7_Release(z);
    IDirectDrawSurface7_Release(rt);
    IDirect3D7_Release(d3d);
    CHECK(IDirectDraw7_Release(dd) == 0, "DirectDraw 7 object still referenced");
    note("Direct3D 7 checks done");
}

/* ------------------------------------------- Direct3D 7: more features */

/* a depth buffer of a given format */
static IDirectDrawSurface7 *mk_zf(IDirectDraw7 *dd, IDirectDrawSurface7 *rt, int w, int h, int bits, DWORD zmask,
                                  int sbits, DWORD smask)
{
    DDSURFACEDESC2 d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    d.ddsCaps.dwCaps = DDSCAPS_ZBUFFER | DDSCAPS_SYSTEMMEMORY;
    d.dwWidth = (DWORD)w;
    d.dwHeight = (DWORD)h;
    d.ddpfPixelFormat.dwSize = sizeof d.ddpfPixelFormat;
    d.ddpfPixelFormat.dwFlags = DDPF_ZBUFFER | (sbits ? DDPF_STENCILBUFFER : 0);
    d.ddpfPixelFormat.dwZBufferBitDepth = (DWORD)bits;
    d.ddpfPixelFormat.dwStencilBitDepth = (DWORD)sbits;
    d.ddpfPixelFormat.dwZBitMask = zmask;
    d.ddpfPixelFormat.dwStencilBitMask = smask;
    IDirectDrawSurface7 *z = NULL;
    HR(IDirectDraw7_CreateSurface(dd, &d, &z, NULL), DD_OK);
    HR(IDirectDrawSurface7_AddAttachedSurface(rt, z), DD_OK);
    return z;
}

static DWORD z_at(IDirectDrawSurface7 *z, int x, int y, int bytes)
{
    LONG pitch;
    BYTE *p = lock7(z, &pitch);
    DWORD v = bytes == 2 ? ((WORD *)(p + y * pitch))[x] : ((DWORD *)(p + y * pitch))[x];
    IDirectDrawSurface7_Unlock(z, NULL);
    return v;
}

static int stencil24_seen;
static HRESULT WINAPI zfmt_st_cb(DDPIXELFORMAT *f, void *ctx)
{
    if ((f->dwFlags & DDPF_STENCILBUFFER) && f->dwZBufferBitDepth == 32 && f->dwStencilBitMask == 0xFF &&
        f->dwZBitMask == 0xFFFFFF00)
        stencil24_seen = 1;
    return D3DENUMRET_OK;
}

static void fill7(IDirectDrawSurface7 *s, int w, int h, WORD c)
{
    LONG pitch;
    BYTE *p = lock7(s, &pitch);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            ((WORD *)(p + y * pitch))[x] = c;
    HR(IDirectDrawSurface7_Unlock(s, NULL), DD_OK);
}

static void tss(IDirect3DDevice7 *dev, DWORD st, D3DTEXTURESTAGESTATETYPE t, DWORD v)
{
    HR(IDirect3DDevice7_SetTextureStageState(dev, st, t, v), D3D_OK);
}

static DWORD fbits(float f) { union { float f; DWORD d; } u = { f }; return u.d; }

static IDirectDrawSurface7 *next_mip7(IDirectDrawSurface7 *lv)
{
    DDSCAPS2 mc = { DDSCAPS_TEXTURE | DDSCAPS_MIPMAP, 0, 0, { 0 } };
    IDirectDrawSurface7 *nx = NULL;
    HR(IDirectDrawSurface7_GetAttachedSurface(lv, &mc, &nx), DD_OK);
    return nx;
}

/* a 16x16 texture with two mipmap sublevels */
static IDirectDrawSurface7 *mip_chain(IDirectDraw7 *dd, DWORD caps, DWORD caps2, int indexed)
{
    DDSURFACEDESC2 d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT | DDSD_MIPMAPCOUNT;
    d.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_MIPMAP | DDSCAPS_COMPLEX | caps;
    d.ddsCaps.dwCaps2 = caps2;
    d.dwWidth = d.dwHeight = 16;
    d.dwMipMapCount = 3;
    if (indexed) {
        d.ddpfPixelFormat.dwSize = sizeof d.ddpfPixelFormat;
        d.ddpfPixelFormat.dwFlags = DDPF_RGB | DDPF_PALETTEINDEXED8;
        d.ddpfPixelFormat.dwRGBBitCount = 8;
    } else
        pf565(&d.ddpfPixelFormat);
    IDirectDrawSurface7 *mt = NULL;
    HR(IDirectDraw7_CreateSurface(dd, &d, &mt, NULL), DD_OK);
    return mt;
}

static IDirectDrawSurface7 *mk_mip3(IDirectDraw7 *dd, DWORD caps, DWORD caps2, WORD c0, WORD c1, WORD c2)
{
    IDirectDrawSurface7 *mt = mip_chain(dd, caps, caps2, 0);
    if (!mt)
        return NULL;
    const WORD col[3] = { c0, c1, c2 };
    IDirectDrawSurface7 *lv = mt;
    IDirectDrawSurface7_AddRef(lv);
    for (int i = 0; i < 3; i++) {
        fill7(lv, 16 >> i, 16 >> i, col[i]);
        if (i == 2)
            break;
        IDirectDrawSurface7 *nx = next_mip7(lv);
        IDirectDrawSurface7_Release(lv);
        lv = nx;
    }
    IDirectDrawSurface7_Release(lv);
    return mt;
}

/* The software device lists no FourCC texture. Windows 98 SE takes one in
 * SetTexture and in the draw call, draws nothing and fails in EndScene. */
static void t_fourcc_texture(IDirectDraw7 *dd, IDirect3DDevice7 *dev, IDirectDrawSurface7 *rt)
{
    DDSURFACEDESC2 d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    d.dwWidth = d.dwHeight = 8;
    d.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_SYSTEMMEMORY;
    d.ddpfPixelFormat.dwSize = sizeof d.ddpfPixelFormat;
    d.ddpfPixelFormat.dwFlags = DDPF_FOURCC;
    d.ddpfPixelFormat.dwFourCC = MAKEFOURCC('D', 'X', 'T', '1');
    IDirectDrawSurface7 *t = NULL;
    HR(IDirectDraw7_CreateSurface(dd, &d, &t, NULL), DD_OK);
    static const struct tl v[3] = {
        { 0, 0, 0.5f, 1, 0xFFFFFFFF, 0, 0, 0 }, { 40, 0, 0.5f, 1, 0xFFFFFFFF, 0, 1, 0 }, { 0, 40, 0.5f, 1, 0xFFFFFFFF, 0, 0, 1 } };
    DWORD passes = 0;
    clear(dev, 0xFF0000FF);
    HR(IDirect3DDevice7_BeginScene(dev), D3D_OK);
    HR(IDirect3DDevice7_SetTexture(dev, 0, t), D3D_OK);
    HR(IDirect3DDevice7_ValidateDevice(dev, &passes), DDERR_INVALIDPARAMS);
    draw(dev, D3DPT_TRIANGLELIST, v, 3);
    HR(IDirect3DDevice7_EndScene(dev), D3DERR_SCENE_END_FAILED);
    PIX(rt, 8, 8, 0x0000FF, 8);
    HR(IDirect3DDevice7_SetTexture(dev, 0, NULL), D3D_OK);
    HR(IDirect3DDevice7_BeginScene(dev), D3D_OK);
    draw(dev, D3DPT_TRIANGLELIST, v, 3);
    HR(IDirect3DDevice7_EndScene(dev), D3D_OK);
    PIX(rt, 8, 8, 0xFFFFFF, 8);
    IDirectDrawSurface7_Release(t);
}

/* specular colour, fog, blend factors, depth comparisons and texture
 * addresses together, on a texture times the vertex colour: each pixel
 * against the plain arithmetic */
static int chan(DWORD c, int k) { return (int)(c >> k * 8 & 255); }

static int factor(DWORD f, int k, DWORD src, DWORD dst)
{
    switch (f) {
    case D3DBLEND_ONE: return 255;
    case D3DBLEND_SRCCOLOR: return chan(src, k);
    case D3DBLEND_INVSRCCOLOR: return 255 - chan(src, k);
    case D3DBLEND_SRCALPHA: return chan(src, 3);
    case D3DBLEND_INVSRCALPHA: return 255 - chan(src, 3);
    case D3DBLEND_DESTCOLOR: return chan(dst, k);
    default: return 0;
    }
}

static void t_mixed_states(IDirectDraw7 *dd, IDirect3DDevice7 *dev, IDirectDrawSurface7 *rt)
{
    enum { WRAP = D3DTADDRESS_WRAP, MIRROR = D3DTADDRESS_MIRROR, CLAMP = D3DTADDRESS_CLAMP };
    static const struct { BYTE tex, spec, fog, sb, db, addr, zf, lin; } st[] = {
        { 1, 1, 0, 0, 0, WRAP, D3DCMP_LESSEQUAL, 0 },
        { 1, 0, 1, 0, 0, WRAP, D3DCMP_LESSEQUAL, 0 },
        { 1, 1, 1, 0, 0, WRAP, D3DCMP_LESS, 0 },
        { 1, 1, 1, 0, 0, WRAP, D3DCMP_LESSEQUAL, 1 },
        { 0, 1, 1, 0, 0, WRAP, D3DCMP_LESSEQUAL, 0 },
        { 1, 0, 0, 0, 0, MIRROR, D3DCMP_LESSEQUAL, 0 },
        { 1, 0, 0, 0, 0, CLAMP, D3DCMP_LESSEQUAL, 0 },
        { 1, 1, 0, 0, 0, MIRROR, D3DCMP_LESSEQUAL, 1 },
        { 1, 0, 1, 0, 0, CLAMP, D3DCMP_NOTEQUAL, 1 },
        { 1, 1, 1, D3DBLEND_SRCALPHA, D3DBLEND_INVSRCALPHA, WRAP, D3DCMP_LESSEQUAL, 0 },
        { 1, 0, 1, D3DBLEND_ONE, D3DBLEND_ONE, WRAP, D3DCMP_LESSEQUAL, 0 },
        { 1, 0, 0, D3DBLEND_SRCALPHA, D3DBLEND_ONE, WRAP, D3DCMP_LESSEQUAL, 0 },
        { 1, 1, 0, D3DBLEND_ZERO, D3DBLEND_SRCCOLOR, WRAP, D3DCMP_LESSEQUAL, 0 },
        { 1, 0, 0, D3DBLEND_DESTCOLOR, D3DBLEND_INVSRCCOLOR, WRAP, D3DCMP_LESSEQUAL, 1 },
        { 1, 1, 0, 0, 0, WRAP, D3DCMP_NOTEQUAL, 0 },
        { 1, 1, 1, 0, 0, WRAP, D3DCMP_GREATER, 0 },             /* hidden */
    };
    const DWORD left = 0x848284, right = 0xFF4100, dif = 0x80C0A060, spec = 0x60402010, fogc = 0x0000FF, back = 0x204060;
    IDirectDrawSurface7 *t = mk7(dd, 8, 8, 16, DDSCAPS_TEXTURE);
    LONG pitch;
    BYTE *p = lock7(t, &pitch);
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++)
            ((WORD *)(p + y * pitch))[x] = x < 4 ? 0x8410 : 0xFA00;
    HR(IDirectDrawSurface7_Unlock(t, NULL), DD_OK);
    rs(dev, D3DRENDERSTATE_FOGCOLOR, fogc);
    tss(dev, 0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
    for (int i = 0; i < (int)(sizeof st / sizeof *st); i++) {
        struct tl v[6];
        HR(IDirect3DDevice7_SetTexture(dev, 0, st[i].tex ? t : NULL), D3D_OK);
        rs(dev, D3DRENDERSTATE_SPECULARENABLE, st[i].spec);
        rs(dev, D3DRENDERSTATE_FOGENABLE, st[i].fog);
        rs(dev, D3DRENDERSTATE_ALPHABLENDENABLE, st[i].sb != 0);
        rs(dev, D3DRENDERSTATE_SRCBLEND, st[i].sb ? st[i].sb : D3DBLEND_ONE);
        rs(dev, D3DRENDERSTATE_DESTBLEND, st[i].sb ? st[i].db : D3DBLEND_ZERO);
        rs(dev, D3DRENDERSTATE_ZFUNC, st[i].zf);
        tss(dev, 0, D3DTSS_ADDRESS, st[i].addr);
        tss(dev, 0, D3DTSS_MAGFILTER, st[i].lin ? D3DTFG_LINEAR : D3DTFG_POINT);
        tss(dev, 0, D3DTSS_MINFILTER, st[i].lin ? D3DTFN_LINEAR : D3DTFN_POINT);
        clear(dev, back);
        quad(v, 0, 0, 32, 32, 0.5f, dif);
        for (int k = 0; k < 6; k++) {
            v[k].s = spec;
            v[k].u *= 2;
        }
        draw(dev, D3DPT_TRIANGLELIST, v, 6);
        for (int x = 4; x < 32; x += 8) {       /* u = 1/4, 3/4, 5/4, 7/4: the middles of the halves */
            int second = x > 16, rh = x == 12 || x == 28;
            if (second && st[i].addr == MIRROR) rh = !rh;
            if (second && st[i].addr == CLAMP) rh = 1;
            DWORD tc = 0xFF000000 | (rh ? right : left), src = 0, want = 0;
            for (int k = 0; k < 4; k++) {
                int c = st[i].tex ? chan(tc, k) * chan(dif, k) / 255 : chan(dif, k);
                if (st[i].spec && k < 3) c = c + chan(spec, k) > 255 ? 255 : c + chan(spec, k);
                if (st[i].fog && k < 3) c = (c * chan(spec, 3) + chan(fogc, k) * (255 - chan(spec, 3))) / 255;
                src |= (DWORD)c << k * 8;
            }
            for (int k = 0; k < 3; k++) {
                int c = chan(src, k);
                if (st[i].sb)
                    c = (c * factor(st[i].sb, k, src, back) + chan(back, k) * factor(st[i].db, k, src, back)) / 255;
                want |= (DWORD)(c > 255 ? 255 : c) << k * 8;
            }
            if (st[i].zf == D3DCMP_GREATER)
                want = back;
            DWORD got = rgb_at(rt, x, 20, 16);
            CHECK(near_rgb(got, want, 10), "states %d: pixel %d is %06x, want %06x", i, x, (unsigned)got, (unsigned)want);
        }
    }
    rs(dev, D3DRENDERSTATE_SPECULARENABLE, FALSE);
    rs(dev, D3DRENDERSTATE_FOGENABLE, FALSE);
    rs(dev, D3DRENDERSTATE_ALPHABLENDENABLE, FALSE);
    rs(dev, D3DRENDERSTATE_SRCBLEND, D3DBLEND_ONE);
    rs(dev, D3DRENDERSTATE_DESTBLEND, D3DBLEND_ZERO);
    rs(dev, D3DRENDERSTATE_ZFUNC, D3DCMP_LESSEQUAL);
    tss(dev, 0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    tss(dev, 0, D3DTSS_ADDRESS, WRAP);
    tss(dev, 0, D3DTSS_MAGFILTER, D3DTFG_POINT);
    tss(dev, 0, D3DTSS_MINFILTER, D3DTFN_POINT);
    HR(IDirect3DDevice7_SetTexture(dev, 0, NULL), D3D_OK);
    IDirectDrawSurface7_Release(t);
}

/* Two textures and the operations of the second stage, next to the SDK's formulas (one colour each, so filters and
 * coordinates do not matter), on a 565 target. SE's device rounds down, leaves out a second MODULATE without a texture and
 * draws something else for ADDSMOOTH: those two are printed there, not checked. */
static void t_stages(IDirectDraw7 *dd, IDirect3DDevice7 *dev, IDirectDrawSurface7 *rt)
{
    enum { T = D3DTA_TEXTURE, C = D3DTA_CURRENT, D = D3DTA_DIFFUSE, F = D3DTA_TFACTOR, INV = D3DTA_COMPLEMENT };
    static const struct { BYTE op, a1, a2, lin; } st[] = {
        { D3DTOP_MODULATE, T, C, 0 }, { D3DTOP_MODULATE, T, C, 1 }, { D3DTOP_MODULATE2X, T, C, 0 }, { D3DTOP_MODULATE4X, T, C, 1 },
        { D3DTOP_ADD, T, C, 0 }, { D3DTOP_ADDSIGNED, T, C, 0 }, { D3DTOP_SELECTARG1, T, C, 0 }, { D3DTOP_SELECTARG2, T, C, 1 },
        { D3DTOP_SUBTRACT, T, C, 0 }, { D3DTOP_BLENDDIFFUSEALPHA, T, C, 0 }, { D3DTOP_BLENDFACTORALPHA, T, C, 1 },
        { D3DTOP_MODULATE, T | INV, C, 0 }, { D3DTOP_MODULATE, C, F, 0 }, { D3DTOP_ADD, T, D, 0 }, { D3DTOP_ADDSMOOTH, T, C, 0 },
    };
    const DWORD one = 0xC68242, two = 0x84C363, dif = 0x80C0A0E0, fac = 0x40FF8040;
    IDirectDrawSurface7 *t[2];
    for (int k = 0; k < 2; k++) {
        t[k] = mk7(dd, 8, 8, 16, DDSCAPS_TEXTURE);
        fill7(t[k], 8, 8, k ? 0x860C : 0xC408);
        HR(IDirect3DDevice7_SetTexture(dev, (DWORD)k, t[k]), D3D_OK);
    }
    rs(dev, D3DRENDERSTATE_TEXTUREFACTOR, fac);
    tss(dev, 0, D3DTSS_COLOROP, D3DTOP_MODULATE);
    tss(dev, 1, D3DTSS_TEXCOORDINDEX, 0);
    for (int i = 0; i < (int)(sizeof st / sizeof *st); i++) {
        struct tl v[6];
        DWORD want = 0;
        tss(dev, 1, D3DTSS_COLOROP, st[i].op);
        tss(dev, 1, D3DTSS_COLORARG1, st[i].a1);
        tss(dev, 1, D3DTSS_COLORARG2, st[i].a2);
        tss(dev, 1, D3DTSS_MAGFILTER, st[i].lin ? D3DTFG_LINEAR : D3DTFG_POINT);
        tss(dev, 1, D3DTSS_MINFILTER, st[i].lin ? D3DTFN_LINEAR : D3DTFN_POINT);
        clear(dev, 0);
        quad(v, 0, 0, 32, 32, 0.5f, dif);
        draw(dev, D3DPT_TRIANGLELIST, v, 6);
        for (int k = 0; k < 3; k++) {
            int cur = chan(one, k) * chan(dif, k) / 255, a[2], r;
            for (int j = 0; j < 2; j++) {
                int n = j ? st[i].a2 : st[i].a1, w = n & D3DTA_SELECTMASK;
                a[j] = w == T ? chan(two, k) : w == D ? chan(dif, k) : w == F ? chan(fac, k) : cur;
                if (n & INV) a[j] = 255 - a[j];
            }
            int w = st[i].op == D3DTOP_BLENDDIFFUSEALPHA ? chan(dif, 3) : chan(fac, 3), m = a[0] * a[1] / 255;
            switch (st[i].op) {
            case D3DTOP_MODULATE: r = m; break;
            case D3DTOP_MODULATE2X: r = m * 2; break;
            case D3DTOP_MODULATE4X: r = m * 4; break;
            case D3DTOP_ADD: r = a[0] + a[1]; break;
            case D3DTOP_ADDSIGNED: r = a[0] + a[1] - 128; break;
            case D3DTOP_SELECTARG1: r = a[0]; break;
            case D3DTOP_SELECTARG2: r = a[1]; break;
            case D3DTOP_SUBTRACT: r = a[0] - a[1]; break;
            case D3DTOP_ADDSMOOTH: r = a[0] + a[1] - m; break;
            default: r = (a[0] * w + a[1] * (255 - w)) / 255; break;
            }
            want |= (DWORD)(r < 0 ? 0 : r > 255 ? 255 : r) << k * 8;
        }
        DWORD got = rgb_at(rt, 9, 20, 16);
        if (!on_w98rw && (st[i].op == D3DTOP_ADDSMOOTH || st[i].a2 == F)) {
            note("stage 1, case %d: %06x, the formula gives %06x", i, (unsigned)got, (unsigned)want);
            continue;
        }
        CHECK(near_rgb(got, want, st[i].op == D3DTOP_MODULATE4X ? 24 : 12), "stage 1, case %d: %06x, want %06x", i, (unsigned)got, (unsigned)want);
    }
    tss(dev, 1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    tss(dev, 1, D3DTSS_MAGFILTER, D3DTFG_POINT);
    tss(dev, 1, D3DTSS_MINFILTER, D3DTFN_POINT);
    for (int k = 0; k < 2; k++) {
        HR(IDirect3DDevice7_SetTexture(dev, (DWORD)k, NULL), D3D_OK);
        IDirectDrawSurface7_Release(t[k]);
    }
}

/* A shadow by a stencil volume, the usual way: faces that change nothing but the stencil (blending ZERO, ONE), counted up and
 * down with wrapping, then a dark square where the count is not 0. */
static void t_shadow(IDirect3DDevice7 *dev, IDirectDrawSurface7 *rt, IDirectDrawSurface7 *z)
{
    struct tl v[6];
    HR(IDirect3DDevice7_Clear(dev, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, 0x808080, 1.0f, 0), D3D_OK);
    rs(dev, D3DRENDERSTATE_STENCILWRITEMASK, 0xFFFFFFFF);
    rs(dev, D3DRENDERSTATE_STENCILENABLE, TRUE);
    rs(dev, D3DRENDERSTATE_STENCILFUNC, D3DCMP_ALWAYS);
    rs(dev, D3DRENDERSTATE_STENCILFAIL, D3DSTENCILOP_KEEP);
    rs(dev, D3DRENDERSTATE_STENCILZFAIL, D3DSTENCILOP_KEEP);
    rs(dev, D3DRENDERSTATE_ZFUNC, D3DCMP_LESSEQUAL);
    rs(dev, D3DRENDERSTATE_ZWRITEENABLE, FALSE);
    rs(dev, D3DRENDERSTATE_ALPHABLENDENABLE, TRUE);
    rs(dev, D3DRENDERSTATE_SRCBLEND, D3DBLEND_ZERO);
    rs(dev, D3DRENDERSTATE_DESTBLEND, D3DBLEND_ONE);
    /* down first: 0 wraps to 255 */
    rs(dev, D3DRENDERSTATE_STENCILPASS, D3DSTENCILOP_DECR);
    quad(v, 0, 0, 32, 64, 0.5f, 0xFFFF0000);
    draw(dev, D3DPT_TRIANGLELIST, v, 6);
    CHECK(z_at(z, 10, 10, 4) == 0xFFFFFFFF && z_at(z, 40, 10, 4) == 0xFFFFFF00, "volume down: %x %x", (unsigned)z_at(z, 10, 10, 4),
          (unsigned)z_at(z, 40, 10, 4));
    rs(dev, D3DRENDERSTATE_STENCILPASS, D3DSTENCILOP_INCR);
    quad(v, 16, 0, 48, 64, 0.5f, 0xFFFF0000);
    draw(dev, D3DPT_TRIANGLELIST, v, 6);
    CHECK(z_at(z, 20, 10, 4) == 0xFFFFFF00 && z_at(z, 40, 10, 4) == 0xFFFFFF01, "volume up: %x %x", (unsigned)z_at(z, 20, 10, 4),
          (unsigned)z_at(z, 40, 10, 4));
    PIX(rt, 10, 10, 0x808080, 8);               /* the picture is as it was */
    PIX(rt, 40, 10, 0x808080, 8);
    rs(dev, D3DRENDERSTATE_STENCILPASS, D3DSTENCILOP_KEEP);
    rs(dev, D3DRENDERSTATE_STENCILFUNC, D3DCMP_NOTEQUAL);
    rs(dev, D3DRENDERSTATE_STENCILREF, 0);
    rs(dev, D3DRENDERSTATE_SRCBLEND, D3DBLEND_SRCALPHA);
    rs(dev, D3DRENDERSTATE_DESTBLEND, D3DBLEND_INVSRCALPHA);
    quad(v, 0, 0, 64, 64, 0.1f, 0x80000000);
    draw(dev, D3DPT_TRIANGLELIST, v, 6);
    PIX(rt, 10, 10, 0x404040, 10);
    PIX(rt, 20, 10, 0x808080, 8);
    PIX(rt, 40, 10, 0x404040, 10);
    PIX(rt, 56, 10, 0x808080, 8);
    rs(dev, D3DRENDERSTATE_ALPHABLENDENABLE, FALSE);
    rs(dev, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
}

static void t_dx7_more(void)
{
    IDirectDraw7 *dd = NULL;
    HR(DirectDrawCreateEx(NULL, (void **)&dd, &IID_IDirectDraw7, NULL), DD_OK);
    HR(IDirectDraw7_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
    IDirect3D7 *d3d = NULL;
    HR(IDirectDraw7_QueryInterface(dd, &IID_IDirect3D7, (void **)&d3d), DD_OK);
    const int W = 64, H = 64;
    IDirectDrawSurface7 *rt = mk7(dd, W, H, 16, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE);
    IDirectDrawSurface7 *z = mk_z7(dd, rt, W, H);
    IDirect3DDevice7 *dev = NULL;
    HR(IDirect3D7_CreateDevice(d3d, &IID_IDirect3DRGBDevice, rt, &dev), D3D_OK);
    D3DDEVICEDESC7 caps;
    HR(IDirect3DDevice7_GetCaps(dev, &caps), D3D_OK);
    DWORD fc = caps.dpcTriCaps.dwTextureFilterCaps, rc = caps.dpcTriCaps.dwRasterCaps;
    int have_mip = (fc & D3DPTFILTERCAPS_MIPFPOINT) && (fc & D3DPTFILTERCAPS_MIPFLINEAR);
    int have_w = (rc & D3DPRASTERCAPS_WBUFFER) != 0;
    int have_stencil = (caps.dwStencilCaps & (D3DSTENCILCAPS_REPLACE | D3DSTENCILCAPS_INCRSAT | D3DSTENCILCAPS_ZERO)) ==
                       (D3DSTENCILCAPS_REPLACE | D3DSTENCILCAPS_INCRSAT | D3DSTENCILCAPS_ZERO);
    HR(IDirect3D7_EnumZBufferFormats(d3d, &IID_IDirect3DRGBDevice, zfmt_st_cb, NULL), D3D_OK);
    if (on_w98rw)
        CHECK(have_mip && have_w && have_stencil && stencil24_seen, "caps: mip %d, W buffer %d, stencil %d, 24+8 %d",
              have_mip, have_w, have_stencil, stencil24_seen);
    else
        note("caps: mip %d, W buffer %d, stencil %d, 24+8 %d", have_mip, have_w, have_stencil, stencil24_seen);
    t_fourcc_texture(dd, dev, rt);
    HR(IDirect3DDevice7_BeginScene(dev), D3D_OK);
    rs(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);
    struct tl v[6];
    t_mixed_states(dd, dev, rt);
    t_stages(dd, dev, rt);

    /* mipmaps: 16x16 red, 8x8 green, 4x4 blue */
    if (have_mip) {
        IDirectDrawSurface7 *mt = mk_mip3(dd, DDSCAPS_SYSTEMMEMORY, 0, 0xF800, 0x07E0, 0x001F);
        HR(IDirect3DDevice7_SetTexture(dev, 0, mt), D3D_OK);
        clear(dev, 0);
        /* no mipmap filter: always the top level */
        quad(v, 0, 0, 4, 4, 0.5f, 0xFFFFFFFF);
        draw(dev, D3DPT_TRIANGLELIST, v, 6);
        PIX(rt, 2, 2, 0xFF0000, 0);
        /* nearest level: 16 texels on 64, 8 and 4 pixels */
        tss(dev, 0, D3DTSS_MIPFILTER, D3DTFP_POINT);
        quad(v, 0, 0, 64, 32, 0.5f, 0xFFFFFFFF);
        draw(dev, D3DPT_TRIANGLELIST, v, 6);
        PIX(rt, 30, 10, 0xFF0000, 0);
        quad(v, 0, 40, 8, 48, 0.5f, 0xFFFFFFFF);
        draw(dev, D3DPT_TRIANGLELIST, v, 6);
        PIX(rt, 4, 44, 0x00FF00, 0);
        quad(v, 16, 40, 20, 44, 0.5f, 0xFFFFFFFF);
        draw(dev, D3DPT_TRIANGLELIST, v, 6);
        PIX(rt, 18, 42, 0x0000FF, 0);
        if (on_w98rw) {
            /* Change just the middle level of an already cached chain. */
            IDirectDrawSurface7 *middle = next_mip7(mt);
            fill7(middle, 8, 8, 0xFFE0);
            quad(v, 0, 40, 8, 48, 0.5f, 0xFFFFFFFF);
            draw(dev, D3DPT_TRIANGLELIST, v, 6);
            PIX(rt, 4, 44, 0xFFFF00, 0);
            quad(v, 0, 0, 64, 32, 0.5f, 0xFFFFFFFF);
            draw(dev, D3DPT_TRIANGLELIST, v, 6);
            PIX(rt, 30, 10, 0xFF0000, 0);
            fill7(middle, 8, 8, 0x07E0);
            IDirectDrawSurface7_Release(middle);
        }
        /* the bias moves a level down; MAXMIPLEVEL keeps the larger ones away */
        tss(dev, 0, D3DTSS_MIPMAPLODBIAS, fbits(1.0f));
        quad(v, 0, 40, 8, 48, 0.5f, 0xFFFFFFFF);
        draw(dev, D3DPT_TRIANGLELIST, v, 6);
        PIX(rt, 4, 44, 0x0000FF, 0);
        tss(dev, 0, D3DTSS_MIPMAPLODBIAS, 0);
        tss(dev, 0, D3DTSS_MAXMIPLEVEL, 1);
        quad(v, 0, 0, 64, 32, 0.5f, 0xFFFFFFFF);
        draw(dev, D3DPT_TRIANGLELIST, v, 6);
        PIX(rt, 30, 10, 0x00FF00, 0);
        tss(dev, 0, D3DTSS_MAXMIPLEVEL, 0);
        /* linear between the levels: 16 texels on 6 pixels is level 1.4 */
        tss(dev, 0, D3DTSS_MIPFILTER, D3DTFP_LINEAR);
        quad(v, 32, 40, 38, 46, 0.5f, 0xFFFFFFFF);
        draw(dev, D3DPT_TRIANGLELIST, v, 6);
        {
            DWORD c = rgb_at(rt, 35, 43, 16);
            int r = (int)(c >> 16), g = (int)((c >> 8) & 255), b = (int)(c & 255);
            CHECK(r < 16 && g > 90 && g < 210 && b > 50 && b < 170, "linear mipmap filter: %06x", (unsigned)c);
        }
        /* perspective: the far end of a receding quad takes a smaller level */
        tss(dev, 0, D3DTSS_MIPFILTER, D3DTFP_POINT);
        clear(dev, 0);
        quad(v, 0, 0, 64, 64, 0.5f, 0xFFFFFFFF);
        for (int i = 0; i < 6; i++)
            if (v[i].y > 32)
                v[i].rhw = 1.0f / 16;
        draw(dev, D3DPT_TRIANGLELIST, v, 6);
        PIX(rt, 30, 2, 0xFF0000, 0);
        PIX(rt, 30, 62, 0x00FF00, 0);
        tss(dev, 0, D3DTSS_MIPFILTER, D3DTFP_NONE);
        HR(IDirect3DDevice7_SetTexture(dev, 0, NULL), D3D_OK);
        IDirectDrawSurface7_Release(mt);
    }

    /* a texture drawn alone on a 16-bit target is copied in its format:
       the copy follows changes to the texture, and the colour key */
    {
        IDirectDrawSurface7 *t = mk7(dd, 8, 8, 16, DDSCAPS_TEXTURE);
        fill7(t, 8, 8, 0xF800);
        HR(IDirect3DDevice7_SetTexture(dev, 0, t), D3D_OK);
        clear(dev, 0);
        quad(v, 0, 0, 16, 16, 0.5f, 0xFFFFFFFF);
        draw(dev, D3DPT_TRIANGLELIST, v, 6);
        PIX(rt, 8, 8, 0xFF0000, 0);
        fill7(t, 8, 8, 0x001F);
        draw(dev, D3DPT_TRIANGLELIST, v, 6);
        PIX(rt, 8, 8, 0x0000FF, 0);
        DDCOLORKEY ck = { 0x001F, 0x001F };
        HR(IDirectDrawSurface7_SetColorKey(t, DDCKEY_SRCBLT, &ck), DD_OK);
        rs(dev, D3DRENDERSTATE_COLORKEYENABLE, TRUE);
        clear(dev, 0x00FF00);
        draw(dev, D3DPT_TRIANGLELIST, v, 6);
        PIX(rt, 8, 8, 0x00FF00, 0);
        rs(dev, D3DRENDERSTATE_COLORKEYENABLE, FALSE);
        HR(IDirect3DDevice7_SetTexture(dev, 0, NULL), D3D_OK);
        IDirectDrawSurface7_Release(t);
    }

    /* managed textures: where they live is the runtime's business */
    {
        DDSURFACEDESC2 d;
        memset(&d, 0, sizeof d);
        d.dwSize = sizeof d;
        d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
        d.dwWidth = d.dwHeight = 16;
        pf565(&d.ddpfPixelFormat);
        IDirectDrawSurface7 *s = NULL;
        d.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_SYSTEMMEMORY;
        d.ddsCaps.dwCaps2 = DDSCAPS2_TEXTUREMANAGE;
        HR(IDirectDraw7_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDCAPS);
        d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN;
        HR(IDirectDraw7_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDCAPS);
        d.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_SYSTEMMEMORY;
        d.ddsCaps.dwCaps2 = 0;
        HR(IDirectDraw7_CreateSurface(dd, &d, &s, NULL), DD_OK);
        if (s) {
            HR(IDirectDrawSurface7_SetPriority(s, 1), DDERR_INVALIDPARAMS);
            HR(IDirectDrawSurface7_SetLOD(s, 1), DDERR_INVALIDPARAMS);
            IDirectDrawSurface7_Release(s);
        }
    }
    /* Windows 98's software devices refuse managed textures (DDERR_NOTEXTUREHW); ours draws them */
    if (have_mip && on_w98rw) {
        IDirectDrawSurface7 *mt = mk_mip3(dd, 0, DDSCAPS2_TEXTUREMANAGE, 0xF800, 0x07E0, 0x001F);
        IDirectDrawSurface7 *m2 = mk_mip3(dd, 0, DDSCAPS2_TEXTUREMANAGE, 0xFFE0, 0x07FF, 0xF81F);
        DWORD pr = 0;
        HR(IDirectDrawSurface7_SetPriority(mt, 5), DD_OK);
        HR(IDirectDrawSurface7_GetPriority(mt, &pr), DD_OK);
        CHECK(pr == 5, "managed texture priority %u", (unsigned)pr);
        HR(IDirect3DDevice7_PreLoad(dev, mt), D3D_OK);
        HR(IDirect3DDevice7_SetTexture(dev, 0, mt), D3D_OK);
        tss(dev, 0, D3DTSS_MIPFILTER, D3DTFP_POINT);
        clear(dev, 0);
        /* SetLOD: the levels above it are not used */
        static const DWORD want[3] = { 0xFF0000, 0x00FF00, 0x0000FF };
        for (DWORD l = 0; l < 3; l++) {
            HR(IDirectDrawSurface7_SetLOD(mt, l), DD_OK);
            quad(v, 0, 0, 64, 32, 0.5f, 0xFFFFFFFF);
            draw(dev, D3DPT_TRIANGLELIST, v, 6);
            PIX(rt, 30, 10, want[l], 0);
        }
        DWORD lod = 9;
        HR(IDirectDrawSurface7_GetLOD(mt, &lod), DD_OK);
        CHECK(lod == 2, "managed texture LOD %u", (unsigned)lod);
        HR(IDirectDrawSurface7_SetLOD(mt, 0), D3D_OK);
        /* MAXMIPLEVEL with a LOD counts from the full-size level */
        HR(IDirectDrawSurface7_SetLOD(mt, 1), D3D_OK);
        tss(dev, 0, D3DTSS_MAXMIPLEVEL, 2);
        draw(dev, D3DPT_TRIANGLELIST, v, 6);
        PIX(rt, 30, 10, 0x0000FF, 0);
        tss(dev, 0, D3DTSS_MAXMIPLEVEL, 0);
        /* The excluded top level still supplies the colour key. */
        DDCOLORKEY key = { 0x07E0, 0x07E0 };
        HR(IDirectDrawSurface7_SetColorKey(mt, DDCKEY_SRCBLT, &key), DD_OK);
        rs(dev, D3DRENDERSTATE_COLORKEYENABLE, TRUE);
        clear(dev, 0xFF0000);
        draw(dev, D3DPT_TRIANGLELIST, v, 6);
        PIX(rt, 30, 10, 0xFF0000, 0);
        key.dwColorSpaceLowValue = key.dwColorSpaceHighValue = 0x001F;
        HR(IDirectDrawSurface7_SetColorKey(mt, DDCKEY_SRCBLT, &key), DD_OK);
        draw(dev, D3DPT_TRIANGLELIST, v, 6);
        PIX(rt, 30, 10, 0x00FF00, 0);
        rs(dev, D3DRENDERSTATE_COLORKEYENABLE, FALSE);
        HR(IDirectDrawSurface7_SetColorKey(mt, DDCKEY_SRCBLT, NULL), DD_OK);
        HR(IDirectDrawSurface7_SetLOD(mt, 0), D3D_OK);
        /* evicted textures come back on their next use */
        HR(IDirect3D7_EvictManagedTextures(d3d), D3D_OK);
        draw(dev, D3DPT_TRIANGLELIST, v, 6);
        PIX(rt, 30, 10, 0xFF0000, 0);
        /* a texture budget smaller than one texture: every switch evicts */
        if (on_w98rw) {
            SetEnvironmentVariableA("W98RW_D3DTEXMEM", "1");
            for (int i = 0; i < 4; i++) {
                HR(IDirect3DDevice7_SetTexture(dev, 0, i & 1 ? m2 : mt), D3D_OK);
                quad(v, 0, 0, 64, 32, 0.5f, 0xFFFFFFFF);
                draw(dev, D3DPT_TRIANGLELIST, v, 6);
                PIX(rt, 30, 10, i & 1 ? 0xFFFF00 : 0xFF0000, 0);
            }
            /* two stages at once stay, over the budget */
            HR(IDirect3DDevice7_SetTexture(dev, 0, mt), D3D_OK);
            HR(IDirect3DDevice7_SetTexture(dev, 1, m2), D3D_OK);
            tss(dev, 1, D3DTSS_MIPFILTER, D3DTFP_POINT);
            tss(dev, 1, D3DTSS_COLOROP, D3DTOP_ADD);
            tss(dev, 1, D3DTSS_COLORARG1, D3DTA_TEXTURE);
            tss(dev, 1, D3DTSS_COLORARG2, D3DTA_CURRENT);
            draw(dev, D3DPT_TRIANGLELIST, v, 6);
            PIX(rt, 30, 10, 0xFFFF00, 0);
            tss(dev, 1, D3DTSS_COLOROP, D3DTOP_DISABLE);
            tss(dev, 1, D3DTSS_MIPFILTER, D3DTFP_NONE);
            HR(IDirect3DDevice7_SetTexture(dev, 1, NULL), D3D_OK);
            SetEnvironmentVariableA("W98RW_D3DTEXMEM", NULL);
        }
        tss(dev, 0, D3DTSS_MIPFILTER, D3DTFP_NONE);
        HR(IDirect3DDevice7_SetTexture(dev, 0, NULL), D3D_OK);
        IDirectDrawSurface7_Release(m2);
        IDirectDrawSurface7_Release(mt);
    }

    /* A sublevel bound on its own inherits the top level's palette. */
    if (have_mip && on_w98rw) {
        IDirectDrawSurface7 *mt = mip_chain(dd, DDSCAPS_SYSTEMMEMORY, 0, 1);
        IDirectDrawSurface7 *middle = next_mip7(mt);
        PALETTEENTRY entries[256] = { 0 };
        entries[42].peRed = 255;
        IDirectDrawPalette *pal = NULL;
        HR(IDirectDraw7_CreatePalette(dd, DDPCAPS_8BIT | DDPCAPS_ALLOW256, entries, &pal, NULL), DD_OK);
        HR(IDirectDrawSurface7_SetPalette(mt, pal), DD_OK);
        LONG pitch;
        BYTE *p = lock7(middle, &pitch);
        for (int y = 0; y < 8; y++)
            memset(p + y * pitch, 42, 8);
        HR(IDirectDrawSurface7_Unlock(middle, NULL), DD_OK);
        HR(IDirect3DDevice7_SetTexture(dev, 0, middle), D3D_OK);
        quad(v, 0, 0, 16, 16, 0.5f, 0xFFFFFFFF);
        clear(dev, 0);
        draw(dev, D3DPT_TRIANGLELIST, v, 6);
        PIX(rt, 8, 8, 0xFF0000, 0);
        entries[42].peRed = 0;
        entries[42].peBlue = 255;
        HR(IDirectDrawPalette_SetEntries(pal, 0, 42, 1, &entries[42]), DD_OK);
        draw(dev, D3DPT_TRIANGLELIST, v, 6);
        PIX(rt, 8, 8, 0x0000FF, 0);
        HR(IDirect3DDevice7_SetTexture(dev, 0, NULL), D3D_OK);
        IDirectDrawPalette_Release(pal);
        IDirectDrawSurface7_Release(middle);
        IDirectDrawSurface7_Release(mt);
    }

    /* cylindrical wrapping: u from 0.9 to 0.1 goes across the seam */
    {
        IDirectDrawSurface7 *t = mk7(dd, 8, 8, 16, DDSCAPS_TEXTURE);
        LONG pitch;
        BYTE *p = lock7(t, &pitch);
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x++)
                ((WORD *)(p + y * pitch))[x] = x == 0 ? 0x07E0 : 0xF800;
        HR(IDirectDrawSurface7_Unlock(t, NULL), DD_OK);
        HR(IDirect3DDevice7_SetTexture(dev, 0, t), D3D_OK);
        clear(dev, 0);
        quad(v, 0, 0, 32, 32, 0.5f, 0xFFFFFFFF);
        for (int i = 0; i < 6; i++)
            v[i].u = v[i].u ? 0.1f : 0.9f;
        draw(dev, D3DPT_TRIANGLELIST, v, 6);
        PIX(rt, 20, 16, 0xFF0000, 0);
        rs(dev, D3DRENDERSTATE_WRAP0, D3DWRAP_U);
        draw(dev, D3DPT_TRIANGLELIST, v, 6);
        PIX(rt, 20, 16, 0x00FF00, 0);           /* u = 1.025: texel 0 */
        PIX(rt, 10, 16, 0xFF0000, 0);           /* u = 0.96: texel 7 */
        rs(dev, D3DRENDERSTATE_WRAP0, 0);
        HR(IDirect3DDevice7_SetTexture(dev, 0, NULL), D3D_OK);
        IDirectDrawSurface7_Release(t);
    }

    /* W buffer: the depth stored is w between the projection's near (1) and far (100) */
    if (have_w) {
        D3DMATRIX m;
        persp(&m);
        HR(IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_PROJECTION, &m), D3D_OK);
        rs(dev, D3DRENDERSTATE_ZENABLE, D3DZB_USEW);
        rs(dev, D3DRENDERSTATE_ZFUNC, D3DCMP_LESSEQUAL);
        clear(dev, 0);
        quad(v, 0, 0, 32, 32, 0.9f, 0xFF00FF00);           /* z says far, w says 10 */
        for (int i = 0; i < 6; i++)
            v[i].rhw = 0.1f;
        draw(dev, D3DPT_TRIANGLELIST, v, 6);
        quad(v, 0, 0, 32, 32, 0.1f, 0xFFFF0000);           /* z says near, w says 50 */
        for (int i = 0; i < 6; i++)
            v[i].rhw = 0.02f;
        draw(dev, D3DPT_TRIANGLELIST, v, 6);
        PIX(rt, 10, 10, 0x00FF00, 0);
        DWORD zv = z_at(z, 10, 10, 2), want = 65535 * 9 / 99;
        CHECK(iabs((int)zv - (int)want) < 200, "W buffer depth %u, want about %u", (unsigned)zv, (unsigned)want);
        for (int i = 0; i < 6; i++)
            v[i].rhw = 0.2f;
        draw(dev, D3DPT_TRIANGLELIST, v, 6);
        PIX(rt, 10, 10, 0xFF0000, 0);
        rs(dev, D3DRENDERSTATE_ZENABLE, D3DZB_TRUE);
    }
    /* the geometry pipeline: user clip planes, texture matrices, texture
     * coordinate generation, vertex blending (a quad at z = 2 covers
     * pixels 16..48) */
    {
        D3DMATRIX m, tm;
        ident(&m);
        HR(IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_WORLD, &m), D3D_OK);
        HR(IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_VIEW, &m), D3D_OK);
        persp(&m);
        HR(IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_PROJECTION, &m), D3D_OK);
        D3DVIEWPORT7 vp = { 0, 0, (DWORD)W, (DWORD)H, 0, 1 };
        HR(IDirect3DDevice7_SetViewport(dev, &vp), D3D_OK);
        rs(dev, D3DRENDERSTATE_LIGHTING, FALSE);
        rs(dev, D3DRENDERSTATE_ZENABLE, D3DZB_FALSE);
        struct xyzc q4[4] = { { -1, 1, 2, 0xFFFFFFFF }, { 1, 1, 2, 0xFFFFFFFF }, { -1, -1, 2, 0xFFFFFFFF },
                              { 1, -1, 2, 0xFFFFFFFF } };
        const DWORD XC = D3DFVF_XYZ | D3DFVF_DIFFUSE;
        /* a clip plane keeps x >= 0 */
        D3DVALUE pl[4] = { 1, 0, 0, 0 };
        HR(IDirect3DDevice7_SetClipPlane(dev, 0, pl), D3D_OK);
        rs(dev, D3DRENDERSTATE_CLIPPLANEENABLE, 1);
        clear(dev, 0);
        HR(IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, XC, q4, 4, 0), D3D_OK);
        PIX(rt, 20, 32, 0x000000, 0);
        PIX(rt, 30, 32, 0x000000, 0);
        PIX(rt, 34, 32, 0xFFFFFF, 0);
        PIX(rt, 44, 32, 0xFFFFFF, 0);
        /* and a second one y <= 0.5 (world): rows above 24 go */
        D3DVALUE p2[4] = { 0, -1, 0, 0.5f };
        HR(IDirect3DDevice7_SetClipPlane(dev, 3, p2), D3D_OK);
        rs(dev, D3DRENDERSTATE_CLIPPLANEENABLE, 1 | 8);
        clear(dev, 0);
        HR(IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, XC, q4, 4, 0), D3D_OK);
        PIX(rt, 44, 20, 0x000000, 0);
        PIX(rt, 44, 28, 0xFFFFFF, 0);
        PIX(rt, 20, 40, 0x000000, 0);
        rs(dev, D3DRENDERSTATE_CLIPPLANEENABLE, 0);

        /* a texture: left half red, right half green */
        IDirectDrawSurface7 *t = mk7(dd, 8, 8, 16, DDSCAPS_TEXTURE);
        LONG pitch;
        BYTE *pp = lock7(t, &pitch);
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x++)
                ((WORD *)(pp + y * pitch))[x] = x < 4 ? 0xF800 : 0x07E0;
        HR(IDirectDrawSurface7_Unlock(t, NULL), D3D_OK);
        HR(IDirect3DDevice7_SetTexture(dev, 0, t), D3D_OK);
        struct { float x, y, z; DWORD c; float u, v; } t4[4] = {
            { -1, 1, 2, 0xFFFFFFFF, 0, 0 }, { 1, 1, 2, 0xFFFFFFFF, 1, 0 },
            { -1, -1, 2, 0xFFFFFFFF, 0, 1 }, { 1, -1, 2, 0xFFFFFFFF, 1, 1 } };
        const DWORD XCT = D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1;
        clear(dev, 0);
        HR(IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, XCT, t4, 4, 0), D3D_OK);
        PIX(rt, 20, 32, 0xFF0000, 0);
        PIX(rt, 44, 32, 0x00FF00, 0);
        /* the texture matrix: u' = 1 - u (2D coordinates are u v 1 0) */
        ident(&tm);
        tm._11 = -1;
        tm._31 = 1;
        HR(IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_TEXTURE0, &tm), D3D_OK);
        tss(dev, 0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);
        HR(IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, XCT, t4, 4, 0), D3D_OK);
        PIX(rt, 20, 32, 0x00FF00, 0);
        PIX(rt, 44, 32, 0xFF0000, 0);
        /* projected: q = 2, so u' = u / 2 is all red */
        ident(&tm);
        tm._33 = 2;
        HR(IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_TEXTURE0, &tm), D3D_OK);
        tss(dev, 0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT3 | D3DTTFF_PROJECTED);
        HR(IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, XCT, t4, 4, 0), D3D_OK);
        PIX(rt, 44, 32, 0xFF0000, 0);
        /* the camera-space position as coordinates: u = x / 2 + 1/2 */
        ident(&tm);
        tm._11 = 0.5f;
        tm._41 = 0.5f;
        HR(IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_TEXTURE0, &tm), D3D_OK);
        tss(dev, 0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2);
        tss(dev, 0, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION);
        clear(dev, 0);
        HR(IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, XC, q4, 4, 0), D3D_OK);
        PIX(rt, 20, 32, 0xFF0000, 0);
        PIX(rt, 44, 32, 0x00FF00, 0);
        /* the normal: u = nx / 4 + 1/2; the reflection of a facing normal is -z */
        struct xyzn nl[4] = { { -1, 1, 2, -1, 0, 0 }, { 0, 1, 2, -1, 0, 0 }, { -1, -1, 2, -1, 0, 0 }, { 0, -1, 2, -1, 0, 0 } };
        struct xyzn nr[4] = { { 0, 1, 2, 1, 0, 0 }, { 1, 1, 2, 1, 0, 0 }, { 0, -1, 2, 1, 0, 0 }, { 1, -1, 2, 1, 0, 0 } };
        tm._11 = 0.25f;
        HR(IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_TEXTURE0, &tm), D3D_OK);
        tss(dev, 0, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACENORMAL);
        clear(dev, 0);
        HR(IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, D3DFVF_XYZ | D3DFVF_NORMAL, nl, 4, 0), D3D_OK);
        HR(IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, D3DFVF_XYZ | D3DFVF_NORMAL, nr, 4, 0), D3D_OK);
        PIX(rt, 20, 32, 0xFF0000, 0);
        PIX(rt, 44, 32, 0x00FF00, 0);
        for (int i = 0; i < 4; i++) {
            nr[i].nx = 0;
            nr[i].nz = -1;
        }
        ident(&tm);
        tm._31 = 0.25f;                 /* u = Rz / 4 + 1/2 */
        tm._11 = 0;
        tm._41 = 0.5f;
        HR(IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_TEXTURE0, &tm), D3D_OK);
        tss(dev, 0, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEREFLECTIONVECTOR);
        rs(dev, D3DRENDERSTATE_LOCALVIEWER, FALSE);
        HR(IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, D3DFVF_XYZ | D3DFVF_NORMAL, nr, 4, 0), D3D_OK);
        PIX(rt, 44, 32, 0xFF0000, 0);
        rs(dev, D3DRENDERSTATE_LOCALVIEWER, TRUE);
        tss(dev, 0, D3DTSS_TEXCOORDINDEX, 0);
        tss(dev, 0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
        HR(IDirect3DDevice7_SetTexture(dev, 0, NULL), D3D_OK);
        IDirectDrawSurface7_Release(t);

        /* vertex blending: weight 1 is WORLD, weight 0 WORLD1 (0.5 to the right: 8 pixels) */
        if (caps.wMaxVertexBlendMatrices >= 2) {
            ident(&m);
            m._41 = 0.5f;
            HR(IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_WORLD1, &m), D3D_OK);
            rs(dev, D3DRENDERSTATE_VERTEXBLEND, D3DVBLEND_1WEIGHT);
            struct { float x, y, z, b; DWORD c; } b4[4] = {
                { -1, 1, 2, 1, 0xFFFFFFFF }, { 1, 1, 2, 1, 0xFFFFFFFF }, { -1, -1, 2, 1, 0xFFFFFFFF }, { 1, -1, 2, 1, 0xFFFFFFFF } };
            const DWORD XB = D3DFVF_XYZB1 | D3DFVF_DIFFUSE;
            clear(dev, 0);
            HRESULT hb = IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, XB, b4, 4, 0);
            if (!on_w98rw && hb == E_FAIL) {
                /* Windows 98's RGB device reports blend matrices but does not draw blended vertices */
                note("vertex blending: DrawPrimitive returned %lx", (unsigned long)hb);
                goto no_blend;
            }
            HR(hb, D3D_OK);
            PIX(rt, 18, 32, 0xFFFFFF, 0);
            PIX(rt, 52, 32, 0x000000, 0);
            for (int i = 0; i < 4; i++)
                b4[i].b = 0;
            clear(dev, 0);
            HR(IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, XB, b4, 4, 0), D3D_OK);
            PIX(rt, 18, 32, 0x000000, 0);
            PIX(rt, 52, 32, 0xFFFFFF, 0);
            /* half and half: 4 pixels to the right */
            for (int i = 0; i < 4; i++)
                b4[i].b = 0.5f;
            clear(dev, 0);
            HR(IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, XB, b4, 4, 0), D3D_OK);
            PIX(rt, 18, 32, 0x000000, 0);
            PIX(rt, 21, 32, 0xFFFFFF, 0);
            PIX(rt, 51, 32, 0xFFFFFF, 0);
            PIX(rt, 53, 32, 0x000000, 0);
        no_blend:
            rs(dev, D3DRENDERSTATE_VERTEXBLEND, D3DVBLEND_DISABLE);
        }
        rs(dev, D3DRENDERSTATE_ZENABLE, D3DZB_TRUE);
    }
    HR(IDirect3DDevice7_EndScene(dev), D3D_OK);
    CHECK(IDirect3DDevice7_Release(dev) == 0, "device still referenced");
    HR(IDirectDrawSurface7_DeleteAttachedSurface(rt, 0, z), DD_OK);
    IDirectDrawSurface7_Release(z);

    /* stencil, with a 24+8 depth buffer */
    if (have_stencil && stencil24_seen) {
        z = mk_zf(dd, rt, W, H, 32, 0xFFFFFF00, 8, 0xFF);
        HR(IDirect3D7_CreateDevice(d3d, &IID_IDirect3DRGBDevice, rt, &dev), D3D_OK);
        HR(IDirect3DDevice7_BeginScene(dev), D3D_OK);
        rs(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);
        HR(IDirect3DDevice7_Clear(dev, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, 0, 1.0f, 3),
           D3D_OK);
        CHECK(z_at(z, 5, 5, 4) == 0xFFFFFF03, "depth and stencil clear: %x", (unsigned)z_at(z, 5, 5, 4));
        HR(IDirect3DDevice7_Clear(dev, 0, NULL, D3DCLEAR_STENCIL, 0, 1.0f, 0), D3D_OK);
        CHECK(z_at(z, 5, 5, 4) == 0xFFFFFF00, "stencil clear keeps the depth: %x", (unsigned)z_at(z, 5, 5, 4));
        /* mark a square with 1 */
        rs(dev, D3DRENDERSTATE_STENCILENABLE, TRUE);
        rs(dev, D3DRENDERSTATE_STENCILFUNC, D3DCMP_ALWAYS);
        rs(dev, D3DRENDERSTATE_STENCILPASS, D3DSTENCILOP_REPLACE);
        rs(dev, D3DRENDERSTATE_STENCILREF, 1);
        quad(v, 8, 8, 24, 24, 0.5f, 0xFFFF0000);
        draw(dev, D3DPT_TRIANGLELIST, v, 6);
        CHECK((z_at(z, 10, 10, 4) & 0xFF) == 1 && (z_at(z, 30, 30, 4) & 0xFF) == 0, "stencil replace: %x %x",
              (unsigned)z_at(z, 10, 10, 4), (unsigned)z_at(z, 30, 30, 4));
        /* only where it is 1: green over everything */
        rs(dev, D3DRENDERSTATE_STENCILFUNC, D3DCMP_EQUAL);
        rs(dev, D3DRENDERSTATE_STENCILPASS, D3DSTENCILOP_INCRSAT);
        rs(dev, D3DRENDERSTATE_ZFUNC, D3DCMP_ALWAYS);
        quad(v, 0, 0, 64, 64, 0.5f, 0xFF00FF00);
        draw(dev, D3DPT_TRIANGLELIST, v, 6);
        PIX(rt, 10, 10, 0x00FF00, 0);
        PIX(rt, 30, 30, 0x000000, 0);
        CHECK((z_at(z, 10, 10, 4) & 0xFF) == 2, "stencil incrsat: %x", (unsigned)z_at(z, 10, 10, 4));
        /* the depth test fails behind: ZFAIL's operation */
        rs(dev, D3DRENDERSTATE_ZFUNC, D3DCMP_LESS);
        rs(dev, D3DRENDERSTATE_STENCILFUNC, D3DCMP_ALWAYS);
        rs(dev, D3DRENDERSTATE_STENCILZFAIL, D3DSTENCILOP_REPLACE);
        rs(dev, D3DRENDERSTATE_STENCILPASS, D3DSTENCILOP_KEEP);
        rs(dev, D3DRENDERSTATE_STENCILREF, 7);
        quad(v, 0, 0, 16, 16, 0.9f, 0xFF0000FF);
        draw(dev, D3DPT_TRIANGLELIST, v, 6);
        PIX(rt, 10, 10, 0x00FF00, 0);
        PIX(rt, 4, 4, 0x0000FF, 0);
        CHECK((z_at(z, 10, 10, 4) & 0xFF) == 7 && (z_at(z, 4, 4, 4) & 0xFF) == 0, "stencil zfail: %x %x",
              (unsigned)z_at(z, 10, 10, 4), (unsigned)z_at(z, 4, 4, 4));
        /* the write mask keeps bits */
        rs(dev, D3DRENDERSTATE_STENCILZFAIL, D3DSTENCILOP_KEEP);
        rs(dev, D3DRENDERSTATE_STENCILPASS, D3DSTENCILOP_ZERO);
        rs(dev, D3DRENDERSTATE_STENCILWRITEMASK, 0xFE);
        rs(dev, D3DRENDERSTATE_ZFUNC, D3DCMP_ALWAYS);
        draw(dev, D3DPT_TRIANGLELIST, v, 6);
        CHECK((z_at(z, 10, 10, 4) & 0xFF) == 1, "stencil write mask: %x", (unsigned)z_at(z, 10, 10, 4));
        t_shadow(dev, rt, z);
        rs(dev, D3DRENDERSTATE_STENCILENABLE, FALSE);
        HR(IDirect3DDevice7_EndScene(dev), D3D_OK);
        CHECK(IDirect3DDevice7_Release(dev) == 0, "stencil device still referenced");
        IDirectDrawSurface7_Release(z);
    }
    IDirectDrawSurface7_Release(rt);
    IDirect3D7_Release(d3d);
    CHECK(IDirectDraw7_Release(dd) == 0, "DirectDraw 7 object still referenced");
    note("Direct3D 7 feature checks done");
}

/* ------------------------------------------------ DirectX 7 state blocks */

/* the state number k: what a program sets with one call each */
static void set_state(IDirect3DDevice7 *dev, int k, IDirectDrawSurface7 *tex)
{
    D3DMATRIX m;
    ident(&m);
    m._11 = (float)k;
    HR(IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_WORLD, &m), D3D_OK);
    HR(IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_TEXTURE7, &m), D3D_OK);
    D3DMATERIAL7 mat;
    memset(&mat, 0, sizeof mat);
    mat.power = (float)k;
    HR(IDirect3DDevice7_SetMaterial(dev, &mat), D3D_OK);
    D3DVIEWPORT7 vp = { 0, 0, (DWORD)k * 8, 16, 0, 1 };
    HR(IDirect3DDevice7_SetViewport(dev, &vp), D3D_OK);
    float plane[4] = { (float)k, 0, 0, 0 };
    HR(IDirect3DDevice7_SetClipPlane(dev, 0, plane), D3D_OK);
    HR(IDirect3DDevice7_SetClipPlane(dev, 5, plane), D3D_OK);
    HR(IDirect3DDevice7_SetTexture(dev, 0, tex), D3D_OK);
    HR(IDirect3DDevice7_SetTexture(dev, 1, tex), D3D_OK);
    rs(dev, D3DRENDERSTATE_ALPHAREF, (DWORD)k);     /* for pixels */
    rs(dev, D3DRENDERSTATE_AMBIENT, (DWORD)k);      /* for vertices */
    tss(dev, 1, D3DTSS_BORDERCOLOR, (DWORD)k);      /* for pixels */
    tss(dev, 1, D3DTSS_TEXCOORDINDEX, (DWORD)k);    /* for both */
}

/* what the device has: state all, but pixel and vertex of the render states */
static void check_state(IDirect3DDevice7 *dev, const char *when, int all, int pixel, int vertex, int both,
                        IDirectDrawSurface7 *tex)
{
    D3DMATRIX m, m7;
    D3DMATERIAL7 mat;
    D3DVIEWPORT7 vp;
    float p0[4], p5[4];
    DWORD v;
    HR(IDirect3DDevice7_GetTransform(dev, D3DTRANSFORMSTATE_WORLD, &m), D3D_OK);
    HR(IDirect3DDevice7_GetTransform(dev, D3DTRANSFORMSTATE_TEXTURE7, &m7), D3D_OK);
    CHECK((int)m._11 == all && (int)m7._11 == all, "%s: transforms %d %d, want %d", when, (int)m._11, (int)m7._11, all);
    HR(IDirect3DDevice7_GetMaterial(dev, &mat), D3D_OK);
    CHECK((int)mat.power == all, "%s: material %d, want %d", when, (int)mat.power, all);
    HR(IDirect3DDevice7_GetViewport(dev, &vp), D3D_OK);
    CHECK(vp.dwWidth == (DWORD)all * 8, "%s: viewport %u, want %d", when, (unsigned)vp.dwWidth, all * 8);
    HR(IDirect3DDevice7_GetClipPlane(dev, 0, p0), D3D_OK);
    HR(IDirect3DDevice7_GetClipPlane(dev, 5, p5), D3D_OK);
    CHECK((int)p0[0] == all && (int)p5[0] == all, "%s: clip planes %d %d, want %d", when, (int)p0[0], (int)p5[0], all);
    for (DWORD s = 0; s < 2; s++) {
        IDirectDrawSurface7 *t = NULL;
        HR(IDirect3DDevice7_GetTexture(dev, s, &t), D3D_OK);
        CHECK(t == tex, "%s: texture %u is %p, want %p", when, (unsigned)s, t, tex);
        if (t)
            IDirectDrawSurface7_Release(t);
    }
    HR(IDirect3DDevice7_GetRenderState(dev, D3DRENDERSTATE_ALPHAREF, &v), D3D_OK);
    CHECK((int)v == pixel, "%s: ALPHAREF %u, want %d", when, (unsigned)v, pixel);
    HR(IDirect3DDevice7_GetRenderState(dev, D3DRENDERSTATE_AMBIENT, &v), D3D_OK);
    CHECK((int)v == vertex, "%s: AMBIENT %u, want %d", when, (unsigned)v, vertex);
    HR(IDirect3DDevice7_GetTextureStageState(dev, 1, D3DTSS_BORDERCOLOR, &v), D3D_OK);
    CHECK((int)v == pixel, "%s: BORDERCOLOR %u, want %d", when, (unsigned)v, pixel);
    HR(IDirect3DDevice7_GetTextureStageState(dev, 1, D3DTSS_TEXCOORDINDEX, &v), D3D_OK);
    CHECK((int)v == both, "%s: TEXCOORDINDEX %u, want %d", when, (unsigned)v, both);
}

static void set_light(IDirect3DDevice7 *dev, DWORD i, int red, BOOL on)
{
    D3DLIGHT7 l;
    memset(&l, 0, sizeof l);
    l.dltType = D3DLIGHT_DIRECTIONAL;
    l.dcvDiffuse.r = (float)red;
    l.dvDirection.z = 1;
    HR(IDirect3DDevice7_SetLight(dev, i, &l), D3D_OK);
    HR(IDirect3DDevice7_LightEnable(dev, i, on), D3D_OK);
}

static void check_light(IDirect3DDevice7 *dev, const char *when, DWORD i, int red, BOOL on)
{
    D3DLIGHT7 l;
    BOOL e = FALSE;
    HR(IDirect3DDevice7_GetLight(dev, i, &l), D3D_OK);
    HR(IDirect3DDevice7_GetLightEnable(dev, i, &e), D3D_OK);
    CHECK((int)l.dcvDiffuse.r == red && !e == !on, "%s: light %u red %d on %d, want %d %d", when, (unsigned)i,
          (int)l.dcvDiffuse.r, e, red, on);
}

static ULONG refs7(IDirectDrawSurface7 *s)
{
    IDirectDrawSurface7_AddRef(s);
    return IDirectDrawSurface7_Release(s);
}

/* All of it is what Windows 98 SE with DirectX 8.1 does */
static void t_state_blocks(void)
{
    IDirectDraw7 *dd = NULL;
    IDirect3D7 *d3d = NULL;
    IDirect3DDevice7 *dev = NULL;
    HR(DirectDrawCreateEx(NULL, (void **)&dd, &IID_IDirectDraw7, NULL), DD_OK);
    HR(IDirectDraw7_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
    HR(IDirectDraw7_QueryInterface(dd, &IID_IDirect3D7, (void **)&d3d), DD_OK);
    IDirectDrawSurface7 *rt = mk7(dd, 64, 64, 16, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE);
    HR(IDirect3D7_CreateDevice(d3d, &IID_IDirect3DRGBDevice, rt, &dev), D3D_OK);
    IDirectDrawSurface7 *a = mk7(dd, 8, 8, 16, DDSCAPS_TEXTURE), *b = mk7(dd, 8, 8, 16, DDSCAPS_TEXTURE);
    DWORD h, h2;

    /* the three types: made in state 2, applied in state 3 */
    for (int type = D3DSBT_ALL; type <= (int)D3DSBT_VERTEXSTATE; type++) {
        static const char *const names[4] = { "", "all", "pixel", "vertex" };
        int all = type == (int)D3DSBT_ALL, vertex = type != (int)D3DSBT_PIXELSTATE;
        set_state(dev, 2, a);
        set_light(dev, 0, 2, TRUE);
        set_light(dev, 1, 2, FALSE);
        HR(IDirect3DDevice7_CreateStateBlock(dev, type, &h), D3D_OK);
        CHECK(refs7(a) == 3, "a state block holds its texture: %u", (unsigned)refs7(a));
        set_state(dev, 3, b);
        set_light(dev, 0, 3, FALSE);
        set_light(dev, 1, 3, TRUE);
        set_light(dev, (DWORD)type + 4, 3, TRUE);       /* new since */
        HR(IDirect3DDevice7_ApplyStateBlock(dev, h), D3D_OK);
        check_state(dev, names[type], all ? 2 : 3, type != (int)D3DSBT_VERTEXSTATE ? 2 : 3, vertex ? 2 : 3, 2, all ? a : b);
        check_light(dev, names[type], 0, all ? 2 : 3, vertex);
        check_light(dev, names[type], 1, all ? 2 : 3, !vertex);
        check_light(dev, names[type], (DWORD)type + 4, 3, TRUE);
        /* a light made after the block does not join it on Capture */
        HR(IDirect3DDevice7_CaptureStateBlock(dev, h), D3D_OK);
        HR(IDirect3DDevice7_LightEnable(dev, (DWORD)type + 4, FALSE), D3D_OK);
        HR(IDirect3DDevice7_ApplyStateBlock(dev, h), D3D_OK);
        check_light(dev, names[type], (DWORD)type + 4, 3, FALSE);
        HR(IDirect3DDevice7_DeleteStateBlock(dev, h), D3D_OK);
    }

    /* recording leaves the device alone */
    set_state(dev, 2, a);
    set_light(dev, 0, 2, TRUE);
    HR(IDirect3DDevice7_BeginStateBlock(dev), D3D_OK);
    set_state(dev, 3, b);
    set_light(dev, 0, 3, FALSE);
    HR(IDirect3DDevice7_LightEnable(dev, 20, TRUE), D3D_OK);
    check_state(dev, "recording", 2, 2, 2, 2, a);
    check_light(dev, "recording", 0, 2, TRUE);
    D3DLIGHT7 l;
    HR(IDirect3DDevice7_GetLight(dev, 20, &l), DDERR_INVALIDPARAMS);
    HR(IDirect3DDevice7_EndStateBlock(dev, &h), D3D_OK);
    check_state(dev, "recorded", 2, 2, 2, 2, a);
    CHECK(refs7(b) == 1, "a recorded block holds its texture: %u", (unsigned)refs7(b));
    /* light 20 is not there to capture */
    HR(IDirect3DDevice7_CaptureStateBlock(dev, h), D3DERR_LIGHT_SET_FAILED);
    HR(IDirect3DDevice7_DeleteStateBlock(dev, h), D3D_OK);

    HR(IDirect3DDevice7_BeginStateBlock(dev), D3D_OK);
    set_state(dev, 3, b);
    set_light(dev, 0, 3, FALSE);
    HR(IDirect3DDevice7_LightEnable(dev, 20, TRUE), D3D_OK);
    HR(IDirect3DDevice7_EndStateBlock(dev, &h), D3D_OK);
    HR(IDirect3DDevice7_ApplyStateBlock(dev, h), D3D_OK);
    check_state(dev, "applied", 3, 3, 3, 3, b);
    check_light(dev, "applied", 0, 3, FALSE);
    check_light(dev, "applied", 20, 1, TRUE);           /* the default light */
    set_state(dev, 4, a);
    set_light(dev, 0, 4, TRUE);
    HR(IDirect3DDevice7_CaptureStateBlock(dev, h), D3D_OK);
    set_state(dev, 5, NULL);
    set_light(dev, 0, 5, FALSE);
    HR(IDirect3DDevice7_ApplyStateBlock(dev, h), D3D_OK);
    check_state(dev, "captured", 4, 4, 4, 4, a);
    check_light(dev, "captured", 0, 4, TRUE);
    HR(IDirect3DDevice7_DeleteStateBlock(dev, h), D3D_OK);
    HR(IDirect3DDevice7_DeleteStateBlock(dev, h), D3DERR_INVALIDSTATEBLOCK);
    HR(IDirect3DDevice7_CaptureStateBlock(dev, h), D3DERR_INVALIDSTATEBLOCK);

    /* SetLight and LightEnable are recorded apart */
    HR(IDirect3DDevice7_BeginStateBlock(dev), D3D_OK);
    memset(&l, 0, sizeof l);
    l.dltType = D3DLIGHT_DIRECTIONAL;
    l.dcvDiffuse.r = 6;
    l.dvDirection.z = 1;
    HR(IDirect3DDevice7_SetLight(dev, 2, &l), D3D_OK);
    HR(IDirect3DDevice7_EndStateBlock(dev, &h), D3D_OK);
    HR(IDirect3DDevice7_BeginStateBlock(dev), D3D_OK);
    HR(IDirect3DDevice7_LightEnable(dev, 2, TRUE), D3D_OK);
    HR(IDirect3DDevice7_EndStateBlock(dev, &h2), D3D_OK);
    set_light(dev, 2, 7, FALSE);
    HR(IDirect3DDevice7_ApplyStateBlock(dev, h), D3D_OK);
    check_light(dev, "SetLight alone", 2, 6, FALSE);
    set_light(dev, 2, 7, FALSE);
    HR(IDirect3DDevice7_ApplyStateBlock(dev, h2), D3D_OK);
    check_light(dev, "LightEnable alone", 2, 7, TRUE);

    /* MultiplyTransform goes to the device even then */
    D3DMATRIX m;
    ident(&m);
    m._11 = 2;
    HR(IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_WORLD, &m), D3D_OK);
    HR(IDirect3DDevice7_BeginStateBlock(dev), D3D_OK);
    HR(IDirect3DDevice7_MultiplyTransform(dev, D3DTRANSFORMSTATE_WORLD, &m), D3D_OK);
    HR(IDirect3DDevice7_GetTransform(dev, D3DTRANSFORMSTATE_WORLD, &m), D3D_OK);
    CHECK(m._11 == 4, "MultiplyTransform while recording: %d", (int)m._11);

    /* a texture that goes away before its block (Windows 98 would use it) */
    if (on_w98rw) {
        IDirectDrawSurface7 *t = mk7(dd, 8, 8, 16, DDSCAPS_TEXTURE);
        HR(IDirect3DDevice7_SetTexture(dev, 0, t), D3D_OK);
        HR(IDirect3DDevice7_EndStateBlock(dev, &h), D3D_OK);
        CHECK(IDirectDrawSurface7_Release(t) == 0, "texture of a block");
        HR(IDirect3DDevice7_SetTexture(dev, 0, a), D3D_OK);
        HR(IDirect3DDevice7_ApplyStateBlock(dev, h), D3D_OK);
        HR(IDirect3DDevice7_GetTexture(dev, 0, &t), D3D_OK);
        CHECK(t == NULL, "a released texture came back from a state block");
    } else {
        HR(IDirect3DDevice7_EndStateBlock(dev, &h), D3D_OK);
    }
    HR(IDirect3DDevice7_SetTexture(dev, 0, NULL), D3D_OK);
    HR(IDirect3DDevice7_SetTexture(dev, 1, NULL), D3D_OK);
    CHECK(IDirect3DDevice7_Release(dev) == 0, "device still referenced");
    CHECK(IDirectDrawSurface7_Release(a) == 0 && IDirectDrawSurface7_Release(b) == 0, "textures still referenced");
    IDirectDrawSurface7_Release(rt);
    IDirect3D7_Release(d3d);
    CHECK(IDirectDraw7_Release(dd) == 0, "DirectDraw 7 object still referenced");
    note("Direct3D 7 state blocks checked");
}

/* ------------------------------------------------------ Direct3D 2 and 3 */

static IDirectDrawSurface *mk1(IDirectDraw *dd, int w, int h, DWORD caps)
{
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    d.ddsCaps.dwCaps = caps | DDSCAPS_SYSTEMMEMORY;
    d.dwWidth = (DWORD)w;
    d.dwHeight = (DWORD)h;
    pf565(&d.ddpfPixelFormat);
    IDirectDrawSurface *s = NULL;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DD_OK);
    return s;
}

static DWORD rgb1(IDirectDrawSurface *s, int x, int y)
{
    IDirectDrawSurface7 *s7 = NULL;
    HR(IDirectDrawSurface_QueryInterface(s, &IID_IDirectDrawSurface7, (void **)&s7), DD_OK);
    DWORD v = rgb_at(s7, x, y, 16);
    IDirectDrawSurface7_Release(s7);
    return v;
}

#define PIX1(s, x, y, want, tol) do { DWORD got_ = rgb1(s, x, y); \
    CHECK(near_rgb(got_, want, tol), "pixel (%d,%d) is %06x, want %06x", x, y, (unsigned)got_, (unsigned)(want)); } while (0)

/* Leave a hole between two live handles, swap in reverse order, then
 * put them back. The spare must stay invalid throughout. */
static void check_handle_swap(IDirectDraw *dd, IDirect3DDevice2 *dev, IDirect3DTexture2 *tex, D3DTEXTUREHANDLE h)
{
    IDirect3DTexture2 *extra[2];
    D3DTEXTUREHANDLE handles[2], a, b;
    for (int i = 0; i < 2; i++) {
        IDirectDrawSurface *s = mk1(dd, 8, 8, DDSCAPS_TEXTURE);
        HR(IDirectDrawSurface_QueryInterface(s, &IID_IDirect3DTexture2, (void **)&extra[i]), DD_OK);
        IDirectDrawSurface_Release(s);
        HR(IDirect3DTexture2_GetHandle(extra[i], dev, &handles[i]), D3D_OK);
    }
    IDirect3DTexture2_Release(extra[0]);
    HR(IDirect3DDevice2_SwapTextureHandles(dev, extra[1], tex), D3D_OK);
    HR(IDirect3DTexture2_GetHandle(tex, dev, &a), D3D_OK);
    HR(IDirect3DTexture2_GetHandle(extra[1], dev, &b), D3D_OK);
    CHECK(a == handles[1] && b == h, "swap changed the handle pair");
    HR(IDirect3DDevice2_SetRenderState(dev, D3DRENDERSTATE_TEXTUREHANDLE, handles[0]), DDERR_INVALIDPARAMS);
    HR(IDirect3DDevice2_SwapTextureHandles(dev, tex, extra[1]), D3D_OK);
    HR(IDirect3DTexture2_GetHandle(tex, dev, &a), D3D_OK);
    HR(IDirect3DTexture2_GetHandle(extra[1], dev, &b), D3D_OK);
    CHECK(a == h && b == handles[1], "second swap did not restore handles");
    IDirect3DTexture2_Release(extra[1]);
}

static void t_dx3_5_6(void)
{
    IDirectDraw *dd = NULL;
    HR(DirectDrawCreate(NULL, &dd, NULL), DD_OK);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
    IDirect3D *d1 = NULL;
    IDirect3D2 *d2 = NULL;
    IDirect3D3 *d3 = NULL;
    IDirect3D7 *d7 = NULL;
    HR(IDirectDraw_QueryInterface(dd, &IID_IDirect3D, (void **)&d1), DD_OK);
    HR(IDirectDraw_QueryInterface(dd, &IID_IDirect3D2, (void **)&d2), DD_OK);
    HR(IDirectDraw_QueryInterface(dd, &IID_IDirect3D3, (void **)&d3), DD_OK);
    HR(IDirectDraw_QueryInterface(dd, &IID_IDirect3D7, (void **)&d7), E_NOINTERFACE);
    IDirect3D2 *d2b = NULL;
    HR(IDirect3D_QueryInterface(d1, &IID_IDirect3D2, (void **)&d2b), D3D_OK);
    CHECK(d2b == d2, "IDirect3D2 from IDirect3D is another object");
    IDirect3D2_Release(d2b);
    HR(IDirect3D3_EnumDevices(d3, devs3_cb, NULL), D3D_OK);
    if (on_w98rw) {
        /* as Windows 98 SE: Ramp is listed for DirectX 3 and 5 only */
        CHECK(have_rgb && !have_ramp, "devices: RGB %d, Ramp %d (%d devices)", have_rgb, have_ramp, dev_count);
        DDCAPS caps;
        memset(&caps, 0, sizeof caps);
        caps.dwSize = sizeof caps;
        HR(IDirectDraw_GetCaps(dd, &caps, NULL), DD_OK);
        CHECK(!!(caps.dwCaps & DDCAPS_3D) == have_hal, "DirectDraw caps disagree with the HAL device list");
        char hal[8];
        DWORD len = GetEnvironmentVariableA("W98RW_D3DHAL", hal, sizeof hal);
        if (len && len < sizeof hal && hal[0] == '1')
            CHECK(have_hal, "software HAL missing");
    } else
        note("devices: RGB %d, Ramp %d (%d devices)", have_rgb, have_ramp, dev_count);

    /* Direct3D 5: a device, a viewport, DrawPrimitive with D3DVT_TLVERTEX */
    IDirectDrawSurface *rt = mk1(dd, 64, 64, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE);
    IDirect3DDevice2 *dev2 = NULL;
    HR(IDirect3D2_CreateDevice(d2, &IID_IDirect3DRGBDevice, rt, &dev2), D3D_OK);
    /* the device's own interface asked for through an older one */
    IDirect3DDevice *old = NULL;
    IDirect3DDevice2 *same = NULL;
    HR(IDirect3DDevice2_QueryInterface(dev2, &IID_IDirect3DDevice, (void **)&old), D3D_OK);
    HR(IDirect3DDevice_QueryInterface(old, &IID_IDirect3DDevice2, (void **)&same), D3D_OK);
    CHECK(same == dev2, "IDirect3DDevice2 of the Direct3D 1 interface");
    IDirect3DDevice2_Release(same);
    IDirect3DDevice_Release(old);
    IDirect3DViewport2 *vp2 = NULL;
    HR(IDirect3D2_CreateViewport(d2, &vp2, NULL), D3D_OK);
    HR(IDirect3DDevice2_AddViewport(dev2, vp2), D3D_OK);
    D3DVIEWPORT2 v2 = { sizeof v2, 0, 0, 64, 64, -1.0f, 1.0f, 2.0f, 2.0f, 0.0f, 1.0f };
    HR(IDirect3DViewport2_SetViewport2(vp2, &v2), D3D_OK);
    HR(IDirect3DDevice2_SetCurrentViewport(dev2, vp2), D3D_OK);
    D3DRECT r = { { 0 }, { 0 }, { 64 }, { 64 } };
    HR(IDirect3DViewport2_Clear(vp2, 1, &r, D3DCLEAR_TARGET), D3D_OK);
    PIX1(rt, 10, 10, 0x000000, 0);
    struct tl v[6];
    v[0] = tv(0, 0, 0.5f, 0xFF00FF00, 0, 0);
    v[1] = tv(32, 0, 0.5f, 0xFF00FF00, 0, 0);
    v[2] = tv(0, 32, 0.5f, 0xFF00FF00, 0, 0);
    HR(IDirect3DDevice2_BeginScene(dev2), D3D_OK);
    HR(IDirect3DDevice2_DrawPrimitive(dev2, D3DPT_TRIANGLELIST, D3DVT_TLVERTEX, v, 3, D3DDP_WAIT), D3D_OK);
    PIX1(rt, 4, 4, 0x00FF00, 0);
    /* a texture by handle, TEXTUREMAPBLEND MODULATE */
    IDirectDrawSurface *ts = mk1(dd, 8, 8, DDSCAPS_TEXTURE);
    {
        IDirectDrawSurface7 *t7 = NULL;
        HR(IDirectDrawSurface_QueryInterface(ts, &IID_IDirectDrawSurface7, (void **)&t7), DD_OK);
        LONG pitch;
        BYTE *p = lock7(t7, &pitch);
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x++)
                ((WORD *)(p + y * pitch))[x] = ((x ^ y) & 1) ? 0x001F : 0xFFE0;
        IDirectDrawSurface7_Unlock(t7, NULL);
        IDirectDrawSurface7_Release(t7);
    }
    IDirect3DTexture2 *t2 = NULL;
    HR(IDirectDrawSurface_QueryInterface(ts, &IID_IDirect3DTexture2, (void **)&t2), DD_OK);
    D3DTEXTUREHANDLE th = 0;
    HR(IDirect3DTexture2_GetHandle(t2, dev2, &th), D3D_OK);
    CHECK(th != 0, "texture handle 0");
    if (on_w98rw)
        check_handle_swap(dd, dev2, t2, th);
    HR(IDirect3DDevice2_SetRenderState(dev2, D3DRENDERSTATE_TEXTUREHANDLE, th), D3D_OK);
    HR(IDirect3DDevice2_SetRenderState(dev2, D3DRENDERSTATE_TEXTUREMAPBLEND, D3DTBLEND_MODULATE), D3D_OK);
    quad(v, 32, 32, 64, 64, 0.5f, 0xFFFFFFFF);
    HR(IDirect3DDevice2_DrawPrimitive(dev2, D3DPT_TRIANGLELIST, D3DVT_TLVERTEX, v, 6, D3DDP_WAIT), D3D_OK);
    PIX1(rt, 34, 34, 0xFFFF00, 0);
    PIX1(rt, 38, 34, 0x0000FF, 0);
    HR(IDirect3DDevice2_SetRenderState(dev2, D3DRENDERSTATE_TEXTUREHANDLE, 0), D3D_OK);
    HR(IDirect3DDevice2_EndScene(dev2), D3D_OK);
    IDirect3DTexture2_Release(t2);
    HR(IDirect3DDevice2_DeleteViewport(dev2, vp2), D3D_OK);
    IDirect3DViewport2_Release(vp2);
    CHECK(IDirect3DDevice2_Release(dev2) == 0, "Direct3D 5 device still referenced");

    /* Direct3D 6: IDirectDraw4 surfaces, IDirect3DDevice3, FVF vertices */
    IDirectDraw4 *dd4 = NULL;
    HR(IDirectDraw_QueryInterface(dd, &IID_IDirectDraw4, (void **)&dd4), DD_OK);
    IDirectDrawSurface4 *rt4 = NULL;
    HR(IDirectDrawSurface_QueryInterface(rt, &IID_IDirectDrawSurface4, (void **)&rt4), DD_OK);
    IDirect3DDevice3 *dev3 = NULL;
    HR(IDirect3D3_CreateDevice(d3, &IID_IDirect3DRGBDevice, rt4, &dev3, NULL), D3D_OK);
    IDirect3DViewport3 *vp3 = NULL;
    HR(IDirect3D3_CreateViewport(d3, &vp3, NULL), D3D_OK);
    HR(IDirect3DDevice3_AddViewport(dev3, vp3), D3D_OK);
    HR(IDirect3DViewport3_SetViewport2(vp3, &v2), D3D_OK);
    HR(IDirect3DDevice3_SetCurrentViewport(dev3, vp3), D3D_OK);
    HR(IDirect3DViewport3_Clear2(vp3, 1, &r, D3DCLEAR_TARGET, 0x00FF0000, 1.0f, 0), D3D_OK);
    PIX1(rt, 10, 10, 0xFF0000, 0);
    v[0] = tv(0, 0, 0.5f, 0xFF0000FF, 0, 0);
    v[1] = tv(32, 0, 0.5f, 0xFF0000FF, 0, 0);
    v[2] = tv(0, 32, 0.5f, 0xFF0000FF, 0, 0);
    HR(IDirect3DDevice3_BeginScene(dev3), D3D_OK);
    HR(IDirect3DDevice3_DrawPrimitive(dev3, D3DPT_TRIANGLELIST, TL_FVF, v, 3, 0), D3D_OK);
    PIX1(rt, 4, 4, 0x0000FF, 0);
    /* SetTexture with a texture interface */
    HR(IDirectDrawSurface_QueryInterface(ts, &IID_IDirect3DTexture2, (void **)&t2), DD_OK);
    HR(IDirect3DDevice3_SetTexture(dev3, 0, t2), D3D_OK);
    quad(v, 32, 32, 64, 64, 0.5f, 0xFFFFFFFF);
    HR(IDirect3DDevice3_DrawPrimitive(dev3, D3DPT_TRIANGLELIST, TL_FVF, v, 6, 0), D3D_OK);
    PIX1(rt, 34, 34, 0xFFFF00, 0);
    HR(IDirect3DDevice3_SetTexture(dev3, 0, NULL), D3D_OK);
    IDirect3DTexture2_Release(t2);
    if (on_w98rw) {
        /* no memory for the vertices (Windows 98 does not copy them here):
         * nothing has begun, and the next Begin works */
        HR(IDirect3DDevice3_BeginIndexed(dev3, D3DPT_TRIANGLELIST, TL_FVF, v, 0x3FFFFFF, 0), DDERR_OUTOFMEMORY);
        HR(IDirect3DDevice3_Index(dev3, 0), D3DERR_NOTINBEGIN);
        HR(IDirect3DDevice3_End(dev3, 0), D3DERR_NOTINBEGIN);
        HR(IDirect3DDevice3_BeginIndexed(dev3, D3DPT_TRIANGLELIST, TL_FVF, v, 0x8000001, 0), DDERR_OUTOFMEMORY);
    }
    quad(v, 0, 32, 32, 64, 0.5f, 0xFFFF00FF);
    HR(IDirect3DDevice3_BeginIndexed(dev3, D3DPT_TRIANGLELIST, TL_FVF, v, 6, 0), D3D_OK);
    for (WORD i = 0; i < 6; i++)
        HR(IDirect3DDevice3_Index(dev3, i), D3D_OK);
    HR(IDirect3DDevice3_End(dev3, 0), D3D_OK);
    PIX1(rt, 10, 50, 0xFF00FF, 0);
    HR(IDirect3DDevice3_EndScene(dev3), D3D_OK);
    HR(IDirect3DDevice3_DeleteViewport(dev3, vp3), D3D_OK);
    IDirect3DViewport3_Release(vp3);
    CHECK(IDirect3DDevice3_Release(dev3) == 0, "Direct3D 6 device still referenced");
    IDirectDrawSurface4_Release(rt4);
    IDirectDraw4_Release(dd4);

    /* Direct3D 3: the device is an interface of the surface; execute buffers */
    IDirect3DDevice *dev1 = NULL;
    HR(IDirectDrawSurface_QueryInterface(rt, &IID_IDirect3DRGBDevice, (void **)&dev1), DD_OK);
    IDirect3DViewport *vp1 = NULL;
    HR(IDirect3D_CreateViewport(d1, &vp1, NULL), D3D_OK);
    HR(IDirect3DDevice_AddViewport(dev1, vp1), D3D_OK);
    D3DVIEWPORT v1 = { sizeof v1, 0, 0, 64, 64, 32.0f, 32.0f, 1.0f, 1.0f, 0.0f, 1.0f };
    HR(IDirect3DViewport_SetViewport(vp1, &v1), D3D_OK);
    HR(IDirect3DViewport_Clear(vp1, 1, &r, D3DCLEAR_TARGET), D3D_OK);
    PIX1(rt, 10, 10, 0x000000, 0);
    D3DEXECUTEBUFFERDESC ed;
    memset(&ed, 0, sizeof ed);
    ed.dwSize = sizeof ed;
    ed.dwFlags = D3DDEB_BUFSIZE;
    ed.dwBufferSize = 1024;
    IDirect3DExecuteBuffer *eb = NULL;
    HR(IDirect3DDevice_CreateExecuteBuffer(dev1, &ed, &eb, NULL), D3D_OK);
    HR(IDirect3DExecuteBuffer_Lock(eb, &ed), D3D_OK);
    BYTE *p = ed.lpData;
    v[0] = tv(0, 0, 0.5f, 0xFFFFFF00, 0, 0);
    v[1] = tv(32, 0, 0.5f, 0xFFFFFF00, 0, 0);
    v[2] = tv(0, 32, 0.5f, 0xFFFFFF00, 0, 0);
    memcpy(p, v, 3 * sizeof v[0]);
    BYTE *ins = p + 3 * sizeof v[0], *q = ins;
    D3DINSTRUCTION in = { D3DOP_PROCESSVERTICES, sizeof(D3DPROCESSVERTICES), 1 };
    memcpy(q, &in, sizeof in); q += sizeof in;
    D3DPROCESSVERTICES pv = { D3DPROCESSVERTICES_COPY, 0, 0, 3, 0 };
    memcpy(q, &pv, sizeof pv); q += sizeof pv;
    D3DINSTRUCTION it = { D3DOP_TRIANGLE, sizeof(D3DTRIANGLE), 1 };
    memcpy(q, &it, sizeof it); q += sizeof it;
    D3DTRIANGLE tri;
    tri.v1 = 0; tri.v2 = 1; tri.v3 = 2; tri.wFlags = D3DTRIFLAG_EDGEENABLETRIANGLE;
    memcpy(q, &tri, sizeof tri); q += sizeof tri;
    D3DINSTRUCTION ex = { D3DOP_EXIT, 0, 0 };
    memcpy(q, &ex, sizeof ex); q += sizeof ex;
    HR(IDirect3DExecuteBuffer_Unlock(eb), D3D_OK);
    D3DEXECUTEDATA xd;
    memset(&xd, 0, sizeof xd);
    xd.dwSize = sizeof xd;
    xd.dwVertexCount = 3;
    xd.dwInstructionOffset = (DWORD)(ins - p);
    xd.dwInstructionLength = (DWORD)(q - ins);
    HR(IDirect3DExecuteBuffer_SetExecuteData(eb, &xd), D3D_OK);
    HR(IDirect3DDevice_BeginScene(dev1), D3D_OK);
    HR(IDirect3DDevice_Execute(dev1, eb, vp1, D3DEXECUTE_UNCLIPPED), D3D_OK);
    HR(IDirect3DDevice_EndScene(dev1), D3D_OK);
    PIX1(rt, 4, 4, 0xFFFF00, 0);
    PIX1(rt, 30, 30, 0x000000, 0);
    IDirect3DExecuteBuffer_Release(eb);
    HR(IDirect3DDevice_DeleteViewport(dev1, vp1), D3D_OK);
    IDirect3DViewport_Release(vp1);
    IDirect3DDevice_Release(dev1);

    IDirectDrawSurface_Release(ts);
    IDirectDrawSurface_Release(rt);
    IDirect3D_Release(d1);
    IDirect3D2_Release(d2);
    IDirect3D3_Release(d3);
    CHECK(IDirectDraw_Release(dd) == 0, "DirectDraw object still referenced");
    note("Direct3D 3, 5 and 6 checks done");
}

/* ------------------------------------------------------------------ 8-bit */

static PALETTEENTRY pal8[256];

static DWORD idx_rgb(IDirectDrawSurface *s, int x, int y)
{
    IDirectDrawSurface7 *s7 = NULL;
    HR(IDirectDrawSurface_QueryInterface(s, &IID_IDirectDrawSurface7, (void **)&s7), DD_OK);
    LONG pitch;
    BYTE *p = lock7(s7, &pitch);
    BYTE i = p[y * pitch + x];
    IDirectDrawSurface7_Unlock(s7, NULL);
    IDirectDrawSurface7_Release(s7);
    return (DWORD)pal8[i].peRed << 16 | (DWORD)pal8[i].peGreen << 8 | pal8[i].peBlue;
}

#define PIX8(s, x, y, want, tol) do { DWORD got_ = idx_rgb(s, x, y); \
    CHECK(near_rgb(got_, want, tol), "8-bit pixel (%d,%d) is %06x, want %06x", x, y, (unsigned)got_, (unsigned)(want)); } while (0)

/* An 8-bit palettized target with the Ramp device and the RGB device
   (Direct3D 5 interfaces): colours go to the nearest palette entry and
   the Ramp device lights in grey. */
static void t_ramp8(void)
{
    IDirectDraw *dd = NULL;
    HR(DirectDrawCreate(NULL, &dd, NULL), DD_OK);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
    IDirect3D2 *d2 = NULL;
    HR(IDirectDraw_QueryInterface(dd, &IID_IDirect3D2, (void **)&d2), DD_OK);

    memset(pal8, 0, sizeof pal8);
    static const DWORD fixed[6] = { 0x000000, 0xFF0000, 0x00FF00, 0x0000FF, 0xFFFF00, 0xFFFFFF };
    for (int i = 0; i < 256; i++) {
        DWORD c = i < 6 ? fixed[i] : (DWORD)((i - 6) * 255 / 249) * 0x010101;
        pal8[i].peRed = (BYTE)(c >> 16);
        pal8[i].peGreen = (BYTE)(c >> 8);
        pal8[i].peBlue = (BYTE)c;
    }
    IDirectDrawPalette *pal = NULL;
    HR(IDirectDraw_CreatePalette(dd, DDPCAPS_8BIT | DDPCAPS_ALLOW256, pal8, &pal, NULL), DD_OK);

    DDSURFACEDESC sd;
    memset(&sd, 0, sizeof sd);
    sd.dwSize = sizeof sd;
    sd.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    sd.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | DDSCAPS_SYSTEMMEMORY;
    sd.dwWidth = sd.dwHeight = 64;
    sd.ddpfPixelFormat.dwSize = sizeof sd.ddpfPixelFormat;
    sd.ddpfPixelFormat.dwFlags = DDPF_RGB | DDPF_PALETTEINDEXED8;
    sd.ddpfPixelFormat.dwRGBBitCount = 8;
    IDirectDrawSurface *rt = NULL;
    HR(IDirectDraw_CreateSurface(dd, &sd, &rt, NULL), DD_OK);
    HR(IDirectDrawSurface_SetPalette(rt, pal), DD_OK);

    static const GUID *const devs[2] = { &IID_IDirect3DRampDevice, &IID_IDirect3DRGBDevice };
    for (int k = 0; k < 2; k++) {
        IDirect3DDevice2 *dev = NULL;
        HR(IDirect3D2_CreateDevice(d2, devs[k], rt, &dev), D3D_OK);
        if (!dev)
            continue;
        IDirect3DViewport2 *vp = NULL;
        HR(IDirect3D2_CreateViewport(d2, &vp, NULL), D3D_OK);
        HR(IDirect3DDevice2_AddViewport(dev, vp), D3D_OK);
        D3DVIEWPORT2 v2 = { sizeof v2, 0, 0, 64, 64, -1.0f, 1.0f, 2.0f, 2.0f, 0.0f, 1.0f };
        HR(IDirect3DViewport2_SetViewport2(vp, &v2), D3D_OK);
        HR(IDirect3DDevice2_SetCurrentViewport(dev, vp), D3D_OK);
        D3DRECT r = { { 0 }, { 0 }, { 64 }, { 64 } };
        HR(IDirect3DViewport2_Clear(vp, 1, &r, D3DCLEAR_TARGET), D3D_OK);
        PIX8(rt, 10, 10, 0x000000, 0);

        HR(IDirect3DDevice2_BeginScene(dev), D3D_OK);
        struct tl v[6];
        v[0] = tv(0, 0, 0.5f, 0xFF00FF00, 0, 0);
        v[1] = tv(32, 0, 0.5f, 0xFF00FF00, 0, 0);
        v[2] = tv(0, 32, 0.5f, 0xFF00FF00, 0, 0);
        HR(IDirect3DDevice2_DrawPrimitive(dev, D3DPT_TRIANGLELIST, D3DVT_TLVERTEX, v, 3, D3DDP_WAIT), D3D_OK);
        PIX8(rt, 4, 4, 0x00FF00, 0);
        /* a colour between entries goes to the nearest one */
        quad(v, 32, 0, 64, 32, 0.5f, 0xFFF0E010);
        HR(IDirect3DDevice2_DrawPrimitive(dev, D3DPT_TRIANGLELIST, D3DVT_TLVERTEX, v, 6, D3DDP_WAIT), D3D_OK);
        PIX8(rt, 40, 10, 0xFFFF00, 0);
        /* blending reads the palette back: half white over black is mid grey
           (the entry is found from 15-bit RGB, so allow its rounding) */
        HR(IDirect3DDevice2_SetRenderState(dev, D3DRENDERSTATE_ALPHABLENDENABLE, TRUE), D3D_OK);
        HR(IDirect3DDevice2_SetRenderState(dev, D3DRENDERSTATE_SRCBLEND, D3DBLEND_SRCALPHA), D3D_OK);
        HR(IDirect3DDevice2_SetRenderState(dev, D3DRENDERSTATE_DESTBLEND, D3DBLEND_INVSRCALPHA), D3D_OK);
        quad(v, 0, 32, 32, 64, 0.5f, 0x80FFFFFF);
        HR(IDirect3DDevice2_DrawPrimitive(dev, D3DPT_TRIANGLELIST, D3DVT_TLVERTEX, v, 6, D3DDP_WAIT), D3D_OK);
        PIX8(rt, 10, 50, 0x808080, 5);
        HR(IDirect3DDevice2_SetRenderState(dev, D3DRENDERSTATE_ALPHABLENDENABLE, FALSE), D3D_OK);

        /* lighting: red ambient light on a white material */
        IDirect3DMaterial2 *mat = NULL;
        HR(IDirect3D2_CreateMaterial(d2, &mat, NULL), D3D_OK);
        D3DMATERIAL m;
        memset(&m, 0, sizeof m);
        m.dwSize = sizeof m;
        m.diffuse.r = m.diffuse.g = m.diffuse.b = m.diffuse.a = 1.0f;
        m.ambient.r = m.ambient.g = m.ambient.b = m.ambient.a = 1.0f;
        HR(IDirect3DMaterial2_SetMaterial(mat, &m), D3D_OK);
        D3DMATERIALHANDLE mh = 0;
        HR(IDirect3DMaterial2_GetHandle(mat, dev, &mh), D3D_OK);
        HR(IDirect3DDevice2_SetLightState(dev, D3DLIGHTSTATE_MATERIAL, mh), D3D_OK);
        HR(IDirect3DDevice2_SetLightState(dev, D3DLIGHTSTATE_AMBIENT, 0x00FF0000), D3D_OK);
        D3DVERTEX lv[3];
        memset(lv, 0, sizeof lv);
        lv[0].x = 0.0f; lv[0].y = 0.0f;
        lv[1].x = 1.0f; lv[1].y = 0.0f;
        lv[2].x = 0.0f; lv[2].y = -1.0f;
        for (int i = 0; i < 3; i++) {
            lv[i].z = 0.5f;
            lv[i].nz = -1.0f;
        }
        HR(IDirect3DDevice2_DrawPrimitive(dev, D3DPT_TRIANGLELIST, D3DVT_VERTEX, lv, 3, D3DDP_WAIT), D3D_OK);
        /* Ramp: the light's intensity is the luminance of red (0.299) */
        PIX8(rt, 36, 36, k == 0 ? 0x4C4C4C : 0xFF0000, k == 0 ? 5 : 0);
        HR(IDirect3DDevice2_EndScene(dev), D3D_OK);
        HR(IDirect3DDevice2_SetLightState(dev, D3DLIGHTSTATE_MATERIAL, 0), D3D_OK);
        IDirect3DMaterial2_Release(mat);
        HR(IDirect3DDevice2_DeleteViewport(dev, vp), D3D_OK);
        IDirect3DViewport2_Release(vp);
        CHECK(IDirect3DDevice2_Release(dev) == 0, "8-bit device still referenced");
    }
    IDirectDrawSurface_Release(rt);
    IDirectDrawPalette_Release(pal);
    IDirect3D2_Release(d2);
    CHECK(IDirectDraw_Release(dd) == 0, "DirectDraw object still referenced");
    note("8-bit target checks done (Ramp and RGB)");
}

/* ------------------------------------------------------------------ speed */

static DWORD rnd_state = 12345;
static DWORD rnd(void) { rnd_state = rnd_state * 1103515245u + 12345u; return rnd_state >> 16; }

/* /Q (QEMU with -icount): time by the TSC, which counts virtual
 * nanoseconds there; Windows 98's tick count can lag behind under load */
static int qtsc;

static DWORD now_ms(void)
{
    if (qtsc) {
        unsigned long long t;
        __asm__ volatile("rdtsc" : "=A"(t));
        return (DWORD)(t / 1000000);
    }
    return GetTickCount();
}

/* the time since t0 once everything drawn so far is on the target: Windows 98's RGB device keeps
   whole frames in its command buffer and draws them later (a lock of the target flushes it) */
static DWORD drawn_ms(IDirectDrawSurface7 *rt, DWORD t0)
{
    DDSURFACEDESC2 d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    if (IDirectDrawSurface7_Lock(rt, NULL, &d, DDLOCK_WAIT, NULL) == DD_OK)
        IDirectDrawSurface7_Unlock(rt, NULL);
    return now_ms() - t0;
}

/* qprof phase markers (tools/qprof): a MOV that does nothing else */
#define PHASE(n) __asm__ volatile(".byte 0xB8," #n ",0x50,0x52,0x4D" ::: "eax")

static void t_speed(void)
{
    const int W = 640, H = 480;
    IDirectDraw7 *dd = NULL;
    HR(DirectDrawCreateEx(NULL, (void **)&dd, &IID_IDirectDraw7, NULL), DD_OK);
    HR(IDirectDraw7_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
    IDirect3D7 *d3d = NULL;
    HR(IDirectDraw7_QueryInterface(dd, &IID_IDirect3D7, (void **)&d3d), DD_OK);
    IDirectDrawSurface7 *rt = mk7(dd, W, H, 16, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE);
    IDirectDrawSurface7 *z = mk_z7(dd, rt, W, H);
    IDirect3DDevice7 *dev = NULL;
    HR(IDirect3D7_CreateDevice(d3d, &IID_IDirect3DRGBDevice, rt, &dev), D3D_OK);
    rs(dev, D3DRENDERSTATE_ZENABLE, D3DZB_TRUE);
    rs(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);
    clear(dev, 0);
    HR(IDirect3DDevice7_BeginScene(dev), D3D_OK);

    /* small Gouraud triangles (about 50 pixels each) with the depth test */
    static struct tl v[600];
    PHASE(1);
    DWORD t0 = now_ms(), n = 0, ms;
    do {
        for (int i = 0; i < 600; i += 3) {
            float x = (float)(rnd() % (W - 16)), y = (float)(rnd() % (H - 16)), zz = (float)(rnd() % 1000) / 1000.0f;
            v[i] = tv(x, y, zz, 0xFF000000 | rnd() << 8, 0, 0);
            v[i + 1] = tv(x + 14, y + 1, zz, 0xFF000000 | rnd(), 0, 0);
            v[i + 2] = tv(x + 2, y + 13, zz, 0xFF000000 | rnd() << 4, 0, 0);
        }
        draw(dev, D3DPT_TRIANGLELIST, v, 600);
        n += 200;
    } while (now_ms() - t0 < 400);
    ms = drawn_ms(rt, t0);
    PHASE(0);
    note("speed small Gouraud triangles with depth: %u per second", (unsigned)(n * 1000 / (ms ? ms : 1)));

    /* fill rate: a textured (64x64, perspective) screen per frame */
    IDirectDrawSurface7 *tex = mk7(dd, 64, 64, 16, DDSCAPS_TEXTURE);
    {
        LONG pitch;
        BYTE *p = lock7(tex, &pitch);
        for (int y = 0; y < 64; y++)
            for (int x = 0; x < 64; x++)
                ((WORD *)(p + y * pitch))[x] = (WORD)(((x ^ y) & 8) ? 0xFFFF : (x * 0x41 + y * 0x800));
        IDirectDrawSurface7_Unlock(tex, NULL);
    }
    HR(IDirect3DDevice7_SetTexture(dev, 0, tex), D3D_OK);
    struct tl q[6];
    quad(q, 0, 0, (float)W, (float)H, 0.5f, 0xFFFFFFFF);
    for (int i = 0; i < 6; i++) {
        q[i].u *= 8;
        q[i].v *= 6;
        if (q[i].y > 0) {               /* the bottom nearer: perspective */
            q[i].rhw = 2.0f;
        }
    }
    rs(dev, D3DRENDERSTATE_ZENABLE, D3DZB_FALSE);
    t0 = now_ms();
    n = 0;
    do {
        draw(dev, D3DPT_TRIANGLELIST, q, 6);
        n++;
    } while (now_ms() - t0 < 400);
    ms = drawn_ms(rt, t0);
    DWORD kpix = (DWORD)((unsigned long long)n * W * H * 1000 / (ms ? ms : 1) / 1000);
    note("speed textured perspective fill: %u.%u Mpixels/s (%u frames 640x480 in %u ms)", (unsigned)(kpix / 1000),
         (unsigned)(kpix % 1000 / 100), (unsigned)n, (unsigned)ms);
    /* the same with the bilinear filter */
    tss(dev, 0, D3DTSS_MAGFILTER, D3DTFG_LINEAR);
    tss(dev, 0, D3DTSS_MINFILTER, D3DTFN_LINEAR);
    t0 = now_ms();
    n = 0;
    do {
        draw(dev, D3DPT_TRIANGLELIST, q, 6);
        n++;
    } while (now_ms() - t0 < 400);
    ms = drawn_ms(rt, t0);
    kpix = (DWORD)((unsigned long long)n * W * H * 1000 / (ms ? ms : 1) / 1000);
    note("speed bilinear textured fill: %u.%u Mpixels/s (%u frames 640x480 in %u ms)", (unsigned)(kpix / 1000),
         (unsigned)(kpix % 1000 / 100), (unsigned)n, (unsigned)ms);
    tss(dev, 0, D3DTSS_MAGFILTER, D3DTFG_POINT);
    tss(dev, 0, D3DTSS_MINFILTER, D3DTFN_POINT);
    HR(IDirect3DDevice7_SetTexture(dev, 0, NULL), D3D_OK);
    rs(dev, D3DRENDERSTATE_ZENABLE, D3DZB_TRUE);

    /* transformed and lit: a 16x16 grid of quads as strips, one light */
    D3DMATRIX m;
    ident(&m);
    HR(IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_WORLD, &m), D3D_OK);
    HR(IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_VIEW, &m), D3D_OK);
    persp(&m);
    m._11 = 0.75f;
    HR(IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_PROJECTION, &m), D3D_OK);
    D3DVIEWPORT7 vp = { 0, 0, (DWORD)W, (DWORD)H, 0, 1 };
    HR(IDirect3DDevice7_SetViewport(dev, &vp), D3D_OK);
    D3DMATERIAL7 mat;
    memset(&mat, 0, sizeof mat);
    mat.diffuse.r = mat.diffuse.g = mat.diffuse.b = mat.diffuse.a = 1;
    HR(IDirect3DDevice7_SetMaterial(dev, &mat), D3D_OK);
    D3DLIGHT7 l;
    memset(&l, 0, sizeof l);
    l.dltType = D3DLIGHT_DIRECTIONAL;
    l.dcvDiffuse.r = l.dcvDiffuse.g = l.dcvDiffuse.b = 1;
    l.dvDirection.x = 0.3f;
    l.dvDirection.z = 1;
    HR(IDirect3DDevice7_SetLight(dev, 0, &l), D3D_OK);
    HR(IDirect3DDevice7_LightEnable(dev, 0, TRUE), D3D_OK);
    static struct xyzn g[17 * 2];
    PHASE(4);
    t0 = now_ms();
    n = 0;
    do {
        for (int row = 0; row < 16; row++) {
            for (int c = 0; c <= 16; c++) {
                float x = -2 + c * 0.25f, y0 = 1.5f - row * 0.1875f, y1 = y0 - 0.1875f;
                float zz = 3 + (float)((c + row) & 3) * 0.05f;
                struct xyzn a = { x, y0, zz, 0, 0.2f, -1 }, b = { x, y1, zz, 0.1f, 0, -1 };
                g[c * 2] = a;
                g[c * 2 + 1] = b;
            }
            HR(IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, D3DFVF_XYZ | D3DFVF_NORMAL, g, 34, 0), D3D_OK);
            n += 32;
        }
    } while (now_ms() - t0 < 400);
    ms = drawn_ms(rt, t0);
    PHASE(0);
    note("speed transformed and lit triangles (big): %u per second", (unsigned)(n * 1000 / (ms ? ms : 1)));
    HR(IDirect3DDevice7_EndScene(dev), D3D_OK);

    IDirect3DDevice7_Release(dev);
    IDirectDrawSurface7_Release(tex);
    IDirectDrawSurface7_Release(z);
    IDirectDrawSurface7_Release(rt);
    IDirect3D7_Release(d3d);
    IDirectDraw7_Release(dd);
}

/* ------------------------------------------------------------------- demo */

static float fsin(float x) { float r; __asm__("fsin" : "=t"(r) : "0"(x)); return r; }
static float fcos(float x) { float r; __asm__("fcos" : "=t"(r) : "0"(x)); return r; }

struct cv { float x, y, z, nx, ny, nz, u, v; };

static void t_demo(void)
{
    IDirectDraw7 *dd = NULL;
    HR(DirectDrawCreateEx(NULL, (void **)&dd, &IID_IDirectDraw7, NULL), DD_OK);
    HR(IDirectDraw7_SetCooperativeLevel(dd, win, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN), DD_OK);
    HR(IDirectDraw7_SetDisplayMode(dd, 640, 480, 16, 0, 0), DD_OK);
    DDSURFACEDESC2 d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX | DDSCAPS_3DDEVICE;
    d.dwBackBufferCount = 1;
    IDirectDrawSurface7 *prim = NULL, *back = NULL;
    HR(IDirectDraw7_CreateSurface(dd, &d, &prim, NULL), DD_OK);
    DDSCAPS2 bc = { DDSCAPS_BACKBUFFER, 0, 0, { 0 } };
    HR(IDirectDrawSurface7_GetAttachedSurface(prim, &bc, &back), DD_OK);
    IDirectDrawSurface7 *z = mk_z7(dd, back, 640, 480);
    IDirect3D7 *d3d = NULL;
    HR(IDirectDraw7_QueryInterface(dd, &IID_IDirect3D7, (void **)&d3d), DD_OK);
    IDirect3DDevice7 *dev = NULL;
    HR(IDirect3D7_CreateDevice(d3d, &IID_IDirect3DRGBDevice, back, &dev), D3D_OK);
    IDirectDrawSurface7 *tex = mk7(dd, 64, 64, 16, DDSCAPS_TEXTURE);
    {
        LONG pitch;
        BYTE *p = lock7(tex, &pitch);
        for (int y = 0; y < 64; y++)
            for (int x = 0; x < 64; x++)
                ((WORD *)(p + y * pitch))[x] = (WORD)(((x ^ y) & 16) ? 0xFFFF : (0xF800 | (x / 2) << 5 | y / 2));
        IDirectDrawSurface7_Unlock(tex, NULL);
    }
    HR(IDirect3DDevice7_SetTexture(dev, 0, tex), D3D_OK);
    rs(dev, D3DRENDERSTATE_ZENABLE, D3DZB_TRUE);
    D3DMATRIX m;
    ident(&m);
    HR(IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_VIEW, &m), D3D_OK);
    persp(&m);
    m._11 = 0.75f;
    HR(IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_PROJECTION, &m), D3D_OK);
    D3DMATERIAL7 mat;
    memset(&mat, 0, sizeof mat);
    mat.diffuse.r = mat.diffuse.g = mat.diffuse.b = mat.diffuse.a = 1;
    mat.ambient.r = mat.ambient.g = mat.ambient.b = 1;
    HR(IDirect3DDevice7_SetMaterial(dev, &mat), D3D_OK);
    rs(dev, D3DRENDERSTATE_AMBIENT, 0x00303030);
    D3DLIGHT7 l;
    memset(&l, 0, sizeof l);
    l.dltType = D3DLIGHT_DIRECTIONAL;
    l.dcvDiffuse.r = l.dcvDiffuse.g = l.dcvDiffuse.b = 1;
    l.dvDirection.x = 0.4f;
    l.dvDirection.y = -0.4f;
    l.dvDirection.z = 1;
    HR(IDirect3DDevice7_SetLight(dev, 0, &l), D3D_OK);
    HR(IDirect3DDevice7_LightEnable(dev, 0, TRUE), D3D_OK);
    /* a cube: 6 faces of 4 vertices */
    static const float fn[6][3] = { { 0, 0, -1 }, { 0, 0, 1 }, { -1, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 } };
    struct cv cube[24];
    WORD ix[36];
    for (int f = 0; f < 6; f++) {
        float nx = fn[f][0], ny = fn[f][1], nz = fn[f][2];
        /* two axes across the face */
        float ax[3] = { 0, 0, 0 }, ay[3] = { 0, 0, 0 };
        if (nx != 0) { ax[2] = nx; ay[1] = 1; }
        else if (ny != 0) { ax[0] = 1; ay[2] = ny; }
        else { ax[0] = -nz; ay[1] = 1; }
        for (int k = 0; k < 4; k++) {
            float sx = (k & 1) ? 1 : -1, sy = (k & 2) ? -1 : 1;
            struct cv c = { nx + sx * ax[0] + sy * ay[0], ny + sx * ax[1] + sy * ay[1], nz + sx * ax[2] + sy * ay[2],
                            nx, ny, nz, (k & 1) ? 1.0f : 0.0f, (k & 2) ? 1.0f : 0.0f };
            cube[f * 4 + k] = c;
        }
        WORD b = (WORD)(f * 4);
        WORD t[6] = { b, (WORD)(b + 1), (WORD)(b + 2), (WORD)(b + 2), (WORD)(b + 1), (WORD)(b + 3) };
        memcpy(ix + f * 6, t, sizeof t);
    }
    rs(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);
    DWORD t0 = GetTickCount(), frames = 0;
    while (GetTickCount() - t0 < 8000 && !(GetAsyncKeyState(VK_ESCAPE) & 0x8000)) {
        float a = (float)(GetTickCount() - t0) * 0.001f;
        float ca = fcos(a), sa = fsin(a), cb = fcos(a * 0.7f), sb = fsin(a * 0.7f);
        memset(&m, 0, sizeof m);
        m._11 = ca; m._13 = -sa;
        m._21 = sa * sb; m._22 = cb; m._23 = ca * sb;
        m._31 = sa * cb; m._32 = -sb; m._33 = ca * cb;
        m._43 = 4.5f; m._44 = 1;
        HR(IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_WORLD, &m), D3D_OK);
        HR(IDirect3DDevice7_Clear(dev, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0x00203060, 1.0f, 0), D3D_OK);
        HR(IDirect3DDevice7_BeginScene(dev), D3D_OK);
        HR(IDirect3DDevice7_DrawIndexedPrimitive(dev, D3DPT_TRIANGLELIST, D3DFVF_XYZ | D3DFVF_NORMAL | D3DFVF_TEX1,
                                                 cube, 24, ix, 36, 0), D3D_OK);
        HR(IDirect3DDevice7_EndScene(dev), D3D_OK);
        HR(IDirectDrawSurface7_Flip(prim, NULL, DDFLIP_WAIT), DD_OK);
        frames++;
        pump();
    }
    note("demo: %u frames in %u ms", (unsigned)frames, (unsigned)(GetTickCount() - t0));
    IDirect3DDevice7_Release(dev);
    IDirect3D7_Release(d3d);
    IDirectDrawSurface7_Release(tex);
    IDirectDrawSurface7_Release(z);
    IDirectDrawSurface7_Release(back);
    IDirectDrawSurface7_Release(prim);
    IDirectDraw7_RestoreDisplayMode(dd);
    IDirectDraw7_SetCooperativeLevel(dd, win, DDSCL_NORMAL);
    IDirectDraw7_Release(dd);
}

/* ------------------------------------------------------------------- main */

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM wp, LPARAM lp) { return DefWindowProcA(h, m, wp, lp); }

/* /H is a separate test for a 16-bit desktop with a native HAL. Require
 * the HAL GUID, check pixels in local video memory, then change just the
 * centre by modulating white with a texture. Ignore the unused RGB555 bit. */
/* The Voodoo's and the Verite's drivers let the program at a surface
 * before the chip has drawn on it, on Windows 98 SE too. */
static BYTE *lock_drawn(IDirectDrawSurface7 *s, LONG *pitch)
{
    Sleep(100);
    return lock7(s, pitch);
}

/* The same scene from strided vertices, from the program's memory and from
 * a vertex buffer: many small draws, most of them indexed, with little or
 * nothing changed between them. The first takes the long way through
 * D3DIM.DLL, the others a short one, and all must give the same picture. */
static void t_buffers(IDirectDraw7 *dd, IDirect3D7 *d3d, IDirect3DDevice7 *dev, IDirectDrawSurface7 *rt, int w, int h)
{
    enum { NV = 700, NI = 300 };
    static struct tl v[NV];
    static WORD idx[NI + 1], first[512 * 128];
    IDirect3DVertexBuffer7 *vb = NULL;
    IDirectDrawSurface7 *tex[2] = { checker_texture(dd, 0xF800, 0x07E0), checker_texture(dd, 0x001F, 0xFFFF) };
    /* a texture that gets new pixels between the draws, as Unreal's light maps do */
    int card = w == 512;
    IDirectDrawSurface7 *light = mk7(dd, 8, 8, 16, DDSCAPS_TEXTURE | (card ? DDSCAPS_VIDEOMEMORY : DDSCAPS_SYSTEMMEMORY)),
                        *pixels = mk7(dd, 8, 8, 16, DDSCAPS_TEXTURE | DDSCAPS_SYSTEMMEMORY);
    D3DDEVICEDESC7 caps;
    memset(&caps, 0, sizeof caps);
    HR(IDirect3DDevice7_GetCaps(dev, &caps), D3D_OK);
    int have_w = (caps.dpcTriCaps.dwRasterCaps & D3DPRASTERCAPS_WBUFFER) != 0;
    D3DVERTEXBUFFERDESC bd = { sizeof bd, D3DVBCAPS_SYSTEMMEMORY, TL_FVF, NV };
    HR(IDirect3D7_CreateVertexBuffer(d3d, &bd, &vb, 0), D3D_OK);
    if (!vb || !tex[0] || !tex[1] || !light || !pixels || w * h > 512 * 128)
        goto done;
    rnd_state = 99;
    for (int i = 0; i < NV; i++) {
        v[i] = tv((float)(rnd() % (DWORD)w), (float)(rnd() % (DWORD)h), i % 5 ? (float)(rnd() % 1000) / 1000 : 1,
                  0xff000000 | rnd() << 8 | (rnd() & 0xff), (float)(rnd() % 40) / 10, (float)(rnd() % 40) / 10);
    }
    void *p;
    HR(IDirect3DVertexBuffer7_Lock(vb, DDLOCK_WAIT, &p, NULL), D3D_OK);
    memcpy(p, v, sizeof v);
    HR(IDirect3DVertexBuffer7_Unlock(vb), D3D_OK);
    rs(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);
    rs(dev, D3DRENDERSTATE_CLIPPING, FALSE);
    rs(dev, D3DRENDERSTATE_ZENABLE, TRUE);
    rs(dev, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
    rs(dev, D3DRENDERSTATE_ZFUNC, D3DCMP_LESSEQUAL);
    for (int way = 0; way < 3; way++) {
        rnd_state = 7;
        HR(IDirect3DDevice7_Clear(dev, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xff000040, 1, 0), D3D_OK);
        tss(dev, 0, D3DTSS_COLOROP, D3DTOP_MODULATE);
        tss(dev, 0, D3DTSS_ADDRESS, D3DTADDRESS_WRAP);
        rs(dev, D3DRENDERSTATE_SHADEMODE, D3DSHADE_GOURAUD);
        rs(dev, D3DRENDERSTATE_ZENABLE, D3DZB_TRUE);
        HR(IDirect3DDevice7_SetTexture(dev, 0, tex[0]), D3D_OK);
        HR(IDirect3DDevice7_BeginScene(dev), D3D_OK);
        for (int i = 0; i < 300; i++) {
            DWORD what = rnd() % 16, n = i == 150 ? NI : 3 + rnd() % (i % 7 ? 12 : 60);
            DWORD span = i == 150 ? NV : 4 + rnd() % 100, low = rnd() % (NV - span + 1);
            DWORD start = i % 3 ? 0 : rnd() % (low + 1), nv = i % 3 ? NV : low + span - start;
            D3DPRIMITIVETYPE pt = i % 4 == 1 ? D3DPT_TRIANGLESTRIP : i % 4 == 2 ? D3DPT_TRIANGLEFAN : D3DPT_TRIANGLELIST;
            WORD *ix = idx + i % 2;             /* the odd draws' indices lie across DWORDs */
            for (DWORD k = 0; k < n; k++)
                ix[k] = (WORD)(low - start + rnd() % span);
            if (what < 6)
                HR(IDirect3DDevice7_SetTexture(dev, 0, what == 5 ? NULL : tex[what & 1]), D3D_OK);
            if (what == 6 || what == 7)
                tss(dev, 0, D3DTSS_COLOROP, what == 6 ? D3DTOP_SELECTARG2 : D3DTOP_MODULATE);
            if (what == 8)
                tss(dev, 0, D3DTSS_ADDRESS, i & 1 ? D3DTADDRESS_CLAMP : D3DTADDRESS_WRAP);
            if (what == 9 || what == 10)
                tss(dev, 0, D3DTSS_ADDRESSU, what == 9 ? D3DTADDRESS_CLAMP : D3DTADDRESS_WRAP);
            if (what == 11)
                rs(dev, D3DRENDERSTATE_SHADEMODE, i & 1 ? D3DSHADE_FLAT : D3DSHADE_GOURAUD);
            if (what == 12) {                   /* a recorded state is not a set one */
                DWORD block = 0;
                HR(IDirect3DDevice7_BeginStateBlock(dev), D3D_OK);
                tss(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
                HR(IDirect3DDevice7_EndStateBlock(dev, &block), D3D_OK);
                if (i & 1)
                    HR(IDirect3DDevice7_ApplyStateBlock(dev, block), D3D_OK);
                HR(IDirect3DDevice7_DeleteStateBlock(dev, block), D3D_OK);
            }
            if (what == 13 && i > 100) {        /* other vertices send what waits */
                struct xyzc t[] = { { -.1f, -.1f, .5f, 0xffffff00 }, { .1f, -.1f, .5f, 0xffff00ff }, { 0, .1f, .5f, 0xff00ffff } };
                rs(dev, D3DRENDERSTATE_LIGHTING, FALSE);
                HR(IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLELIST, D3DFVF_XYZ | D3DFVF_DIFFUSE, t, 3, 0), D3D_OK);
            }
            if (what == 14) {
                LONG pitch;
                BYTE *to = lock7(pixels, &pitch);
                for (int k = 0; k < 64; k++)
                    ((WORD *)(to + k / 8 * pitch))[k % 8] = (WORD)(i * 0x1357 + k * 0x0421);
                HR(IDirectDrawSurface7_Unlock(pixels, NULL), DD_OK);
                HR(IDirectDrawSurface7_Blt(light, NULL, pixels, NULL, DDBLT_WAIT, NULL), DD_OK);
                if (i & 1)
                    HR(IDirect3DDevice7_SetTexture(dev, 0, light), D3D_OK);
            }
            if (what == 15) {                   /* the depth by w, up to another one each time */
                D3DMATRIX m;
                ident(&m);
                m._44 = (float)(i % 5) / 4 + 1.5f;
                HR(IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_PROJECTION, &m), D3D_OK);
                rs(dev, D3DRENDERSTATE_ZENABLE, i % 3 && have_w ? D3DZB_USEW : D3DZB_TRUE);
            }
            struct tl *at = v + (i % 6 == 5 ? low : start);
            D3DDRAWPRIMITIVESTRIDEDDATA sd = { { &at->x, sizeof *at }, { NULL, 0 }, { &at->c, sizeof *at }, { &at->s, sizeof *at },
                                               { { &at->u, sizeof *at } } };
            if (i % 6 == 5) {                   /* in their order */
                n = span < n ? span : n;
                if (way == 2)
                    HR(IDirect3DDevice7_DrawPrimitiveVB(dev, pt, vb, low, n, 0), D3D_OK);
                else if (way)
                    HR(IDirect3DDevice7_DrawPrimitive(dev, pt, TL_FVF, at, n, 0), D3D_OK);
                else
                    HR(IDirect3DDevice7_DrawPrimitiveStrided(dev, pt, TL_FVF, &sd, n, 0), D3D_OK);
            } else if (way == 2)
                HR(IDirect3DDevice7_DrawIndexedPrimitiveVB(dev, pt, vb, start, nv, ix, n, 0), D3D_OK);
            else if (way)
                HR(IDirect3DDevice7_DrawIndexedPrimitive(dev, pt, TL_FVF, at, nv, ix, n, 0), D3D_OK);
            else
                HR(IDirect3DDevice7_DrawIndexedPrimitiveStrided(dev, pt, TL_FVF, &sd, nv, ix, n, 0), D3D_OK);
        }
        HR(IDirect3DDevice7_EndScene(dev), D3D_OK);
        LONG pitch;
        BYTE *at = lock_drawn(rt, &pitch);
        if (!at)
            break;
        int other = 0, drawn = 0;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                WORD c = ((WORD *)(at + y * pitch))[x], *old = &first[y * w + x];
                if (!way)
                    *old = c;
                other += c != *old;
                drawn += c != *(WORD *)at;
            }
        HR(IDirectDrawSurface7_Unlock(rt, NULL), DD_OK);
        CHECK(drawn > w * h / 4, "small draws, way %d: %d pixels", way, drawn);
        CHECK(!other, "small draws, way %d gives %d other pixels", way, other);
    }
done:
    IDirect3DDevice7_SetTexture(dev, 0, NULL);
    rs(dev, D3DRENDERSTATE_ZENABLE, D3DZB_TRUE);
    if (vb) IDirect3DVertexBuffer7_Release(vb);
    if (light) IDirectDrawSurface7_Release(light);
    if (pixels) IDirectDrawSurface7_Release(pixels);
    for (int i = 0; i < 2; i++)
        if (tex[i]) IDirectDrawSurface7_Release(tex[i]);
}

/* Load goes between the draws that wait: each must see the texture as it was
 * then, with all its levels. The clear before the scene waits too, until
 * something looks at the target. */
static void t_load(IDirectDraw7 *dd, IDirect3DDevice7 *dev, IDirectDrawSurface7 *rt)
{
    IDirectDrawSurface7 *from[2] = { mk_mip3(dd, DDSCAPS_SYSTEMMEMORY, 0, 0xF800, 0x07E0, 0x001F),
                                     mk_mip3(dd, DDSCAPS_SYSTEMMEMORY, 0, 0xFFE0, 0x07FF, 0xF81F) };
    IDirectDrawSurface7 *to = mk_mip3(dd, DDSCAPS_VIDEOMEMORY, 0, 0, 0, 0);
    struct tl v[6];
    if (from[0] && from[1] && to) {
        rs(dev, D3DRENDERSTATE_ZENABLE, FALSE);
        rs(dev, D3DRENDERSTATE_SHADEMODE, D3DSHADE_GOURAUD);
        rs(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);
        tss(dev, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        tss(dev, 0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
        tss(dev, 0, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
        tss(dev, 1, D3DTSS_COLOROP, D3DTOP_DISABLE);
        tss(dev, 0, D3DTSS_COLOROP, D3DTOP_MODULATE);
        tss(dev, 0, D3DTSS_MIPFILTER, D3DTFP_POINT);
        HR(IDirect3DDevice7_SetTexture(dev, 0, to), D3D_OK);
        clear(dev, 0xFF);
        Sleep(100);
        PIX(rt, 200, 100, 0x0000FF, 8);
        clear(dev, 0);
        HR(IDirect3DDevice7_BeginScene(dev), D3D_OK);
        for (int i = 0; i < 4; i++) {
            float x = (float)(i * 48);
            if (i < 3)
                HR(IDirect3DDevice7_Load(dev, to, NULL, from[i & 1], NULL, 0), D3D_OK);
            else {                              /* a quarter of it */
                POINT p = { 0, 0 };
                RECT part = { 0, 0, 8, 8 };
                HR(IDirect3DDevice7_Load(dev, to, &p, from[1], &part, 0), D3D_OK);
            }
            quad(v, x, 0, x + 32, 32, 0.5f, 0xFFFFFFFF);
            draw(dev, D3DPT_TRIANGLELIST, v, 6);
            quad(v, x, 40, x + 4, 44, 0.5f, 0xFFFFFFFF);
            draw(dev, D3DPT_TRIANGLELIST, v, 6);
        }
        HR(IDirect3DDevice7_EndScene(dev), D3D_OK);
        Sleep(100);
        /* S3's Savage driver copies before it has drawn, on Windows 98 SE too */
        int early = 1;
        for (int i = 0; i < 4; i++)
            early &= near_rgb(rgb_at(rt, i * 48 + 6, 6, 16), 0xFFFF00, 8);
        if (early)
            note("Load overtakes the draws before it");
        for (int i = 0; !early && i < 4; i++) {
            PIX(rt, i * 48 + 6, 6, i & 1 ? 0xFFFF00 : 0xFF0000, 8);
            PIX(rt, i * 48 + 26, 26, i == 1 ? 0xFFFF00 : 0xFF0000, 8);
            if (i < 3)
                PIX(rt, i * 48 + 1, 41, i & 1 ? 0xFF00FF : 0x0000FF, 8);
        }
        tss(dev, 0, D3DTSS_MIPFILTER, D3DTFP_NONE);
        HR(IDirect3DDevice7_SetTexture(dev, 0, NULL), D3D_OK);
    }
    for (int i = 0; i < 2; i++)
        if (from[i]) IDirectDrawSurface7_Release(from[i]);
    if (to) IDirectDrawSurface7_Release(to);
}

static void t_software_buffers(void)
{
    IDirectDraw7 *dd = NULL;
    IDirect3D7 *d3d = NULL;
    IDirect3DDevice7 *dev = NULL;
    HR(DirectDrawCreateEx(NULL, (void **)&dd, &IID_IDirectDraw7, NULL), DD_OK);
    if (!dd)
        return;
    HR(IDirectDraw7_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
    IDirectDrawSurface7 *rt = mk7(dd, 256, 128, 16, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE), *z = rt ? mk_z7(dd, rt, 256, 128) : NULL;
    HR(IDirectDraw7_QueryInterface(dd, &IID_IDirect3D7, (void **)&d3d), DD_OK);
    if (d3d && z)
        HR(IDirect3D7_CreateDevice(d3d, &IID_IDirect3DRGBDevice, rt, &dev), D3D_OK);
    if (dev) {
        t_buffers(dd, d3d, dev, rt, 256, 128);
        IDirect3DDevice7_Release(dev);
    }
    if (z) IDirectDrawSurface7_Release(z);
    if (rt) IDirectDrawSurface7_Release(rt);
    if (d3d) IDirect3D7_Release(d3d);
    IDirectDraw7_Release(dd);
}

static void t_hardware(void)
{
    if (on_w98rw) {
        BOOL (WINAPI *software)(void) = (void *)GetProcAddress(GetModuleHandleA("DDRAW.DLL"), "W98RW_DDSoftwareHAL");
        CHECK(software && !software(), "disable SoftwareHAL for /H");
    }
    IDirectDraw7 *dd = NULL;
    IDirect3D7 *d3d = NULL;
    IDirectDrawSurface7 *rt = NULL, *tex = NULL, *z = NULL;
    IDirect3DDevice7 *dev = NULL;
    HR(DirectDrawCreateEx(NULL, (void **)&dd, &IID_IDirectDraw7, NULL), DD_OK);
    if (!dd)
        return;
    HR(IDirectDraw7_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
    HR(IDirectDraw7_QueryInterface(dd, &IID_IDirect3D7, (void **)&d3d), DD_OK);
    if (!d3d)
        goto done;
    DDSURFACEDESC2 s = {0};
    s.dwSize = sizeof s;
    s.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    s.dwWidth = 512;
    s.dwHeight = 128;
    s.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | DDSCAPS_VIDEOMEMORY;
    HR(IDirectDraw7_CreateSurface(dd, &s, &rt, NULL), DD_OK);
    if (!rt)
        goto done;
    HR(IDirectDrawSurface7_GetSurfaceDesc(rt, &s), DD_OK);
    DDPIXELFORMAT f = s.ddpfPixelFormat;
    CHECK(f.dwRGBBitCount == 16, "HAL test needs 16-bit colour");
    if (f.dwRGBBitCount != 16)
        goto done;
    DWORD mask = f.dwRBitMask | f.dwGBitMask | f.dwBBitMask;
    z = mk_z7_mem(dd, rt, 512, 128, DDSCAPS_VIDEOMEMORY);
    if (!z)
        goto done;
    HR(IDirect3D7_CreateDevice(d3d, &IID_IDirect3DHALDevice, rt, &dev), D3D_OK);
    if (!dev)
        goto done;
    HR(IDirect3DDevice7_Clear(dev, 0, NULL, D3DCLEAR_TARGET, 0xff0000ff, 1, 0), D3D_OK);
    HR(IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE), D3D_OK);
    HR(IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_ZENABLE, FALSE), D3D_OK);
    /* A crossing triangle extends past the signed 14-bit range. With
     * an 8000-pixel guard and a viewport centre of 256, its right edge
     * would wrap to the left on Rage Pro. Check both sides of the edge. */
    struct xyzc crossing[] = {
        { 0, 1, .5f, 0xff00ff00 }, { 40, 0, .5f, 0xff00ff00 }, { 0, -1, .5f, 0xff00ff00 }
    };
    HR(IDirect3DDevice7_SetRenderState(dev, D3DRENDERSTATE_LIGHTING, FALSE), D3D_OK);
    HR(IDirect3DDevice7_BeginScene(dev), D3D_OK);
    HR(IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLELIST, D3DFVF_XYZ | D3DFVF_DIFFUSE,
                                      crossing, 3, 0), D3D_OK);
    HR(IDirect3DDevice7_EndScene(dev), D3D_OK);
    LONG stride;
    BYTE *pixels = lock_drawn(rt, &stride);
    if (!pixels)
        goto done;
    WORD left = ((WORD *)(pixels + 64 * stride))[64], right = ((WORD *)(pixels + 64 * stride))[384];
    HR(IDirectDrawSurface7_Unlock(rt, NULL), DD_OK);
    note("HAL clipped triangle left %04x right %04x", left, right);
    CHECK((left & mask) == f.dwBBitMask && (right & mask) == f.dwGBitMask,
          "HAL guard band %04x / %04x", left, right);
    /* With clipping, a background in the far plane itself is outside, as
     * on Windows 98 SE. Without, it must leave room for a nearer overlay.
     * Keep a strip of background for a second pixel check. */
    for (int clip = 1; clip >= 0; clip--) {
        HR(IDirect3DDevice7_Clear(dev, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xff0000ff, 1, 0), D3D_OK);
        rs(dev, D3DRENDERSTATE_ZENABLE, TRUE);
        rs(dev, D3DRENDERSTATE_ZWRITEENABLE, TRUE);
        rs(dev, D3DRENDERSTATE_ZFUNC, D3DCMP_LESSEQUAL);
        rs(dev, D3DRENDERSTATE_CLIPPING, (DWORD)clip);
        struct tl panel[6];
        HR(IDirect3DDevice7_BeginScene(dev), D3D_OK);
        quad(panel, 16, 16, 480, 112, 1, 0xff00ff00);
        draw(dev, D3DPT_TRIANGLELIST, panel, 6);
        quad(panel, 128, 32, 384, 96, .9f, 0xffff0000);
        draw(dev, D3DPT_TRIANGLELIST, panel, 6);
        HR(IDirect3DDevice7_EndScene(dev), D3D_OK);
        pixels = lock_drawn(rt, &stride);
        if (!pixels)
            goto done;
        WORD far_pixel = ((WORD *)(pixels + 64 * stride))[64];
        WORD near_pixel = ((WORD *)(pixels + 64 * stride))[240];
        HR(IDirectDrawSurface7_Unlock(rt, NULL), DD_OK);
        note("HAL clipping %d far %04x near %04x", clip, far_pixel, near_pixel);
        CHECK((far_pixel & mask) == (clip ? f.dwBBitMask : f.dwGBitMask) && (near_pixel & mask) == f.dwRBitMask,
              "HAL far plane with clipping %d: %04x / %04x", clip, far_pixel, near_pixel);
    }
    rs(dev, D3DRENDERSTATE_CLIPPING, TRUE);
    rs(dev, D3DRENDERSTATE_ZENABLE, FALSE);
    for (int pass = 0; pass < 2; pass++) {
        LONG pitch;
        if (pass) {
            s.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
            s.dwWidth = s.dwHeight = 16;
            s.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM;
            HR(IDirectDraw7_CreateSurface(dd, &s, &tex, NULL), DD_OK);
            if (!tex)
                goto done;
            BYTE *p = lock7(tex, &pitch);
            if (!p)
                goto done;
            for (int y = 0; y < 16; y++)
                for (int x = 0; x < 16; x++)
                    ((WORD *)(p + pitch * y))[x] = (WORD)(f.dwRBitMask | ~mask);
            HR(IDirectDrawSurface7_Unlock(tex, NULL), DD_OK);
            HR(IDirect3DDevice7_SetTexture(dev, 0, tex), D3D_OK);
        }
        DWORD c = pass ? 0xffffffff : 0xff00ff00;
        struct tl v[] = { tv(8, 8, .5f, c, 0, 0), tv(120, 8, .5f, c, 1, 0), tv(64, 120, .5f, c, 0, 1) };
        HR(IDirect3DDevice7_BeginScene(dev), D3D_OK);
        HR(IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLELIST, TL_FVF, v, 3, 0), D3D_OK);
        HR(IDirect3DDevice7_EndScene(dev), D3D_OK);
        BYTE *p = lock_drawn(rt, &pitch);
        if (!p)
            goto done;
        DWORD centre = ((WORD *)(p + pitch * 64))[64], corner = *(WORD *)p;
        HR(IDirectDrawSurface7_Unlock(rt, NULL), DD_OK);
        note("HAL pass %d centre %04x corner %04x", pass, centre, corner);
        /* the Mystique's red out of a texture is one step short of full */
        DWORD steps = (f.dwRBitMask & -f.dwRBitMask) | (f.dwGBitMask & -f.dwGBitMask) | (f.dwBBitMask & -f.dwBBitMask);
        DWORD want = pass ? f.dwRBitMask : f.dwGBitMask;
        CHECK((centre & mask & ~steps) == (want & ~steps), "HAL centre %04x", centre);
        CHECK((corner & mask) == f.dwBBitMask, "HAL corner %04x", corner);
    }
    t_buffers(dd, d3d, dev, rt, 512, 128);
    if (mask == 0xFFFF)
        t_load(dd, dev, rt);
done:
    if (tex) IDirectDrawSurface7_Release(tex);
    if (dev) IDirect3DDevice7_Release(dev);
    if (z) IDirectDrawSurface7_Release(z);
    if (rt) IDirectDrawSurface7_Release(rt);
    if (d3d) IDirect3D7_Release(d3d);
    IDirectDraw7_Release(dd);
}

#include "d3dtest/rules.inc"

void __stdcall start(void)
{
    test_start();
    const char *cmd = GetCommandLineA();
    int hardware = has(cmd, 'h');
    speed_only = has(cmd, 's');         /* the measurements alone */
    qtsc = has(cmd, 'q');
    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "d3dtest";
    wc.hbrBackground = GetStockObject(WHITE_BRUSH);
    RegisterClassA(&wc);
    win = CreateWindowExA(0, "d3dtest", "D3DTEST", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 40, 200, 150,
                          NULL, NULL, wc.hInstance, NULL);
    CHECK(win != NULL, "CreateWindow");
    pump();

    if (hardware) {
        t_hardware();
        DestroyWindow(win);
        note(fails ? "FAIL hardware" : "PASS hardware");
        finish(fails ? 1 : 0);
    }
    if (!speed_only) {
        t_dx7();
        t_dx7_more();
        t_state_blocks();
        t_dx3_5_6();
        t_rules();
        t_software_buffers();
        /* Windows 98 lists no Ramp device from DirectX 6 on and its RGB device does not look up the 8-bit palette */
        if (on_w98rw)
            t_ramp8();
    }
    t_speed();
    if (!test_mode)
        t_demo();
    DestroyWindow(win);
    note("%d checks", check_no);
    char sp[16];
    DWORD n = GetEnvironmentVariableA("W98RW_D3DSPAN", sp, sizeof sp);
    if (fails)
        note("%d differences", fails);
    else if (n && n < sizeof sp)
        note("pixel loops forced by W98RW_D3DSPAN=%s: PASS", sp);
    else
        note("PASS");
    finish(fails ? 1 : 0);
}
