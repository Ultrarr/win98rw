/* DDRULES.EXE - what DirectDraw and Direct3D answer to unusual calls, on
 * Windows 98 and win98rw: cube maps, palettes of mipmap levels, the two
 * viewport structures and what they do to a vertex, render targets of
 * another size, vertex buffer descriptions, texture loads, device GUIDs.
 * Wine's ddraw tests ask some of it. No device draws, so the desktop only
 * has to have 16 bits a pixel (or 24 on Windows 98). The log goes to
 * C:\DDRULES.LOG and the emulator's debug console; two logs can be compared
 * line by line. /T: to the console alone.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#define INITGUID
#define DIRECTDRAW_VERSION 0x0700
#define DIRECT3D_VERSION 0x0700
#include <stddef.h>
#include <windows.h>
#include <ddraw.h>
#include <d3d.h>
#include "../../tests/lib/probe.h"

int memcmp(const void *a, const void *b, size_t n)      /* IsEqualGUID */
{
    const BYTE *x = a, *y = b;
    for (; n; n--, x++, y++)
        if (*x != *y)
            return *x - *y;
    return 0;
}

static char line[512];
static IDirectDraw *dd1;
static IDirectDraw2 *dd2;
static IDirectDraw4 *dd4;
static IDirectDraw7 *dd7;

#define SAY(...) do { wsprintfA(line, "DDRULES: " __VA_ARGS__); note(line); } while (0)

/* a float as thousandths, in one of a few buffers */
static const char *num(float f)
{
    static char b[16][16];
    static int k;
    char *s = b[k++ & 15];
    union { float f; DWORD u; } v = { f };
    if ((v.u & 0x7F800000) == 0x7F800000)
        lstrcpyA(s, v.u & 0x7FFFFF ? "nan" : v.u >> 31 ? "-inf" : "inf");
    else if (f > 2e6f || f < -2e6f)
        wsprintfA(s, "x%08lx", v.u);
    else
        wsprintfA(s, "%ld", (LONG)(f * 1000 + (f < 0 ? -0.5f : 0.5f)));
    return s;
}

static DWORD refs(void *p)
{
    IUnknown_AddRef((IUnknown *)p);
    return IUnknown_Release((IUnknown *)p);
}

/* ------------------------------------------------------------ enumeration */

static BOOL WINAPI on_w(GUID *g, WCHAR *d, WCHAR *n, void *c) { SAY("  W called"); return TRUE; }
static BOOL WINAPI on_xw(GUID *g, WCHAR *d, WCHAR *n, void *c, HMONITOR m) { SAY("  ExW called"); return TRUE; }
static BOOL WINAPI on_xa(GUID *g, char *d, char *n, void *c, HMONITOR m) { SAY("  ExA called %d", g != NULL); return TRUE; }

static void enumerate(void)
{
    HMODULE h = GetModuleHandleA("DDRAW.DLL");
    HRESULT (WINAPI *xa)(void *, void *, DWORD) = (void *)GetProcAddress(h, "DirectDrawEnumerateExA");
    HRESULT (WINAPI *xw)(void *, void *, DWORD) = (void *)GetProcAddress(h, "DirectDrawEnumerateExW");
    HRESULT (WINAPI *w)(void *, void *) = (void *)GetProcAddress(h, "DirectDrawEnumerateW");
    SAY("EnumerateW: null %lx, real %lx", w(NULL, NULL), w(on_w, NULL));
    if (xw)
        SAY("EnumerateExW: null %lx, real %lx, flags %lx", xw(NULL, NULL, 0), xw(on_xw, NULL, 0), xw(on_xw, NULL, ~0u));
    static const DWORD flags[] = { 0, 1, 2, 4, 7, 8, 0x10, 0x80000000 };
    for (int i = 0; i < 8; i++)
        SAY("EnumerateExA flags %lx: %lx", flags[i], xa(on_xa, NULL, flags[i]));
}

/* ----------------------------------------------- the driver and the window */

static void driver(const char *name, GUID *g)
{
    HMODULE h = GetModuleHandleA("DDRAW.DLL");
    HRESULT (WINAPI *ex)(GUID *, void **, REFIID, IUnknown *) = (void *)GetProcAddress(h, "DirectDrawCreateEx");
    IDirectDraw7 *dd = NULL;
    HRESULT hr = ex(g, (void **)&dd, &IID_IDirectDraw7, NULL);
    SAY("driver %s: %lx", name, hr);
    static const DWORD flags[] = { 0, DDGDI_GETHOSTIDENTIFIER, 2 };
    for (int i = 0; dd && i < 3; i++) {
        DDDEVICEIDENTIFIER2 d;
        memset(&d, 0, sizeof d);
        hr = IDirectDraw7_GetDeviceIdentifier(dd, &d, flags[i]);
        SAY("  flags %lx: %lx '%s' '%s' version %lx.%lx card %lx.%lx.%lx.%lx level %lx", flags[i], hr, d.szDriver,
            d.szDescription, d.liDriverVersion.u.HighPart, d.liDriverVersion.u.LowPart, d.dwVendorId, d.dwDeviceId,
            d.dwSubSysId, d.dwRevision, d.dwWHQLLevel);
        SAY("  %08lx %04x %04x %08lx %08lx", d.guidDeviceIdentifier.Data1, d.guidDeviceIdentifier.Data2,
            d.guidDeviceIdentifier.Data3, *(DWORD *)d.guidDeviceIdentifier.Data4,
            *(DWORD *)(d.guidDeviceIdentifier.Data4 + 4));
    }
    if (dd)
        IDirectDraw7_Release(dd);
}

/* each flag beside DDSCL_SETFOCUSWINDOW, and whether the window was taken:
 * a device window is refused without one */
static void focus(void)
{
    HWND w = CreateWindowExA(0, "STATIC", "", WS_POPUP, 0, 0, 10, 10, NULL, NULL, NULL, NULL);
    for (DWORD f = 0; f <= 0x1000; f = f ? f << 1 : 1) {
        IDirectDraw *dd = NULL;
        DirectDrawCreate(NULL, &dd, NULL);
        HRESULT hr = IDirectDraw_SetCooperativeLevel(dd, w, DDSCL_SETFOCUSWINDOW | f);
        HRESULT dev = IDirectDraw_SetCooperativeLevel(dd, w, DDSCL_NORMAL | DDSCL_SETDEVICEWINDOW);
        SAY("focus window with %lx: %lx, then a device window %lx", f, hr, dev);
        IDirectDraw_Release(dd);
    }
    DestroyWindow(w);
}

/* ----------------------------------------------------------------- cubes */

static void desc_init(DDSURFACEDESC2 *d, DWORD caps, DWORD w, DWORD h, DWORD bits)
{
    ZeroMemory(d, sizeof *d);
    d->dwSize = sizeof *d;
    d->dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    d->dwWidth = w;
    d->dwHeight = h;
    d->ddsCaps.dwCaps = caps;
    DDPIXELFORMAT *f = &d->ddpfPixelFormat;
    f->dwSize = sizeof *f;
    if (!bits)
        return;
    d->dwFlags |= DDSD_PIXELFORMAT;
    f->dwFlags = DDPF_RGB;
    f->dwRGBBitCount = bits;
    if (bits == 8)
        f->dwFlags |= DDPF_PALETTEINDEXED8;
    if (bits == 4)
        f->dwFlags |= DDPF_PALETTEINDEXED4;
    if (bits == 16) {
        f->dwRBitMask = 0xF800; f->dwGBitMask = 0x07E0; f->dwBBitMask = 0x1F;
    }
}

static int depth;
static HRESULT WINAPI on_level(IDirectDrawSurface7 *s, DDSURFACEDESC2 *d, void *ctx)
{
    ++*(int *)ctx;
    if (depth++ < 20)
        IDirectDrawSurface7_EnumAttachedSurfaces(s, ctx, on_level);
    depth--;
    IDirectDrawSurface7_Release(s);
    return DDENUMRET_OK;
}

static HRESULT WINAPI on_part(IDirectDrawSurface7 *s, DDSURFACEDESC2 *d, void *ctx)
{
    int below = 0;
    IDirectDrawSurface7_EnumAttachedSurfaces(s, &below, on_level);
    SAY("  part %lux%lu flags %lx caps %lx/%lx mips %lu, %d below, refs %lu", d->dwWidth, d->dwHeight, d->dwFlags,
        d->ddsCaps.dwCaps, d->ddsCaps.dwCaps2, (d->dwFlags & DDSD_MIPMAPCOUNT) ? d->dwMipMapCount : 0, below, refs(s));
    IDirectDrawSurface7_Release(s);
    return DDENUMRET_OK;
}

static HRESULT WINAPI on_any(IDirectDrawSurface7 *s, DDSURFACEDESC2 *d, void *ctx)
{
    ++*(int *)ctx;
    IDirectDrawSurface7_Release(s);
    return DDENUMRET_OK;
}

static int alive(void)
{
    int n = 0;
    IDirectDraw7_EnumSurfaces(dd7, DDENUMSURFACES_ALL | DDENUMSURFACES_DOESEXIST, NULL, &n, on_any);
    return n;
}

#define CUBE DDSCAPS2_CUBEMAP
#define ALL DDSCAPS2_CUBEMAP_ALLFACES
#define TM (DDSCAPS_TEXTURE | DDSCAPS_MIPMAP | DDSCAPS_COMPLEX)

static void cube(const char *name, int ver, DWORD caps, DWORD caps2, DWORD w, DWORD h, DWORD mips, int bits)
{
    DDSURFACEDESC2 d;
    IDirectDrawSurface7 *s = NULL;
    desc_init(&d, caps, w, h, bits);
    d.ddsCaps.dwCaps2 = caps2;
    if (mips) {
        d.dwFlags |= DDSD_MIPMAPCOUNT;
        d.dwMipMapCount = mips;
    }
    HRESULT hr;
    if (ver == 4) {
        IDirectDrawSurface4 *s4 = NULL;
        hr = IDirectDraw4_CreateSurface(dd4, &d, &s4, NULL);
        if (s4) {
            IDirectDrawSurface4_QueryInterface(s4, &IID_IDirectDrawSurface7, (void **)&s);
            IDirectDrawSurface4_Release(s4);
        }
    } else
        hr = IDirectDraw7_CreateSurface(dd7, &d, &s, NULL);
    SAY("cube %s (%d, %lx/%lx, %lux%lu): %lx", name, ver, caps, caps2, w, h, hr);
    if (!s)
        return;
    d.dwSize = sizeof d;
    IDirectDrawSurface7_GetSurfaceDesc(s, &d);
    SAY("  root %lux%lu flags %lx caps %lx/%lx mips %lu, %d in all", d.dwWidth, d.dwHeight, d.dwFlags, d.ddsCaps.dwCaps,
        d.ddsCaps.dwCaps2, (d.dwFlags & DDSD_MIPMAPCOUNT) ? d.dwMipMapCount : 0, alive());
    IDirectDrawSurface7_EnumAttachedSurfaces(s, NULL, on_part);
    static const DWORD want[][2] = {
        { 0, CUBE | DDSCAPS2_CUBEMAP_POSITIVEX }, { 0, CUBE | DDSCAPS2_CUBEMAP_NEGATIVEX },
        { 0, CUBE | DDSCAPS2_CUBEMAP_POSITIVEY }, { 0, CUBE | DDSCAPS2_CUBEMAP_NEGATIVEZ },
        { 0, DDSCAPS2_CUBEMAP_NEGATIVEZ }, { 0, CUBE }, { DDSCAPS_TEXTURE | DDSCAPS_MIPMAP, 0 },
        { DDSCAPS_TEXTURE | DDSCAPS_MIPMAP, DDSCAPS2_MIPMAPSUBLEVEL }, { DDSCAPS_TEXTURE, 0 },
    };
    for (int i = 0; i < 9; i++) {
        DDSCAPS2 c = { want[i][0], want[i][1], 0, { 0 } };
        IDirectDrawSurface7 *a = NULL;
        hr = IDirectDrawSurface7_GetAttachedSurface(s, &c, &a);
        if (a) {
            d.dwSize = sizeof d;
            IDirectDrawSurface7_GetSurfaceDesc(a, &d);
            SAY("  attached %lx/%lx: %lux%lu %lx", want[i][0], want[i][1], d.dwWidth, d.dwHeight, d.ddsCaps.dwCaps2);
            IDirectDrawSurface7_Release(a);
        } else
            SAY("  attached %lx/%lx: %lx", want[i][0], want[i][1], hr);
    }
    SAY("  released: %lu, %d left", IDirectDrawSurface7_Release(s), alive());
}

static void cubes(void)
{
    const DWORD sys = DDSCAPS_SYSTEMMEMORY, px = DDSCAPS2_CUBEMAP_POSITIVEX, nx = DDSCAPS2_CUBEMAP_NEGATIVEX,
                py = DDSCAPS2_CUBEMAP_POSITIVEY;
    cube("all", 7, TM | sys, CUBE | ALL, 32, 32, 0, 16);
    cube("no face", 7, TM | sys, CUBE, 32, 32, 0, 16);
    cube("faces only", 7, TM | sys, ALL, 32, 32, 0, 16);
    cube("+x only without cube", 7, TM | sys, px, 32, 32, 0, 16);
    cube("+x", 7, TM | sys, CUBE | px, 32, 32, 0, 16);
    cube("-x", 7, TM | sys, CUBE | nx, 32, 32, 0, 16);
    cube("+x +y", 7, TM | sys, CUBE | px | py, 32, 32, 0, 16);
    cube("-x +y", 7, TM | sys, CUBE | nx | py, 32, 32, 0, 16);
    cube("version 4", 4, TM | sys, CUBE | ALL, 32, 32, 0, 16);
    cube("two levels", 7, TM | sys, CUBE | ALL, 32, 32, 2, 16);
    cube("one level", 7, TM | sys, CUBE | ALL, 32, 32, 1, 16);
    cube("no mipmap", 7, DDSCAPS_TEXTURE | DDSCAPS_COMPLEX | sys, CUBE | ALL, 32, 32, 0, 16);
    cube("not complex", 7, DDSCAPS_TEXTURE | sys, CUBE | ALL, 32, 32, 0, 16);
    cube("mipmap not complex", 7, DDSCAPS_TEXTURE | DDSCAPS_MIPMAP | sys, CUBE | ALL, 32, 32, 0, 16);
    cube("not a texture", 7, DDSCAPS_COMPLEX | sys, CUBE | ALL, 32, 32, 0, 16);
    cube("plain", 7, DDSCAPS_OFFSCREENPLAIN | sys, CUBE | ALL, 32, 32, 0, 16);
    cube("target", 7, TM | sys | DDSCAPS_3DDEVICE, CUBE | ALL, 32, 32, 0, 16);
    cube("not square", 7, TM | sys, CUBE | ALL, 32, 16, 0, 16);
    cube("not a power of two", 7, DDSCAPS_TEXTURE | DDSCAPS_COMPLEX | sys, CUBE | ALL, 24, 24, 0, 16);
    cube("8 bits", 7, TM | sys, CUBE | ALL, 32, 32, 0, 8);
    cube("no place", 7, TM, CUBE | ALL, 32, 32, 0, 16);
    cube("video", 7, TM | DDSCAPS_VIDEOMEMORY, CUBE | ALL, 32, 32, 0, 16);
    cube("managed", 7, TM, CUBE | ALL | DDSCAPS2_TEXTUREMANAGE, 32, 32, 0, 16);
}

/* -------------------------------------------------------------- palettes */

static void palettes(void)
{
    static PALETTEENTRY e[256];
    IDirectDrawPalette *p = NULL;
    IDirectDraw7_CreatePalette(dd7, DDPCAPS_8BIT | DDPCAPS_ALLOW256, e, &p, NULL);
    for (int ver = 1; ver <= 7; ver = ver == 4 ? 7 : ver + 1) {
        if (ver == 3)
            continue;
        DDSURFACEDESC2 d;
        void *s = NULL;
        desc_init(&d, TM | DDSCAPS_SYSTEMMEMORY, 32, 32, 8);
        if (ver < 4)
            d.dwSize = sizeof(DDSURFACEDESC);
        HRESULT hr = ver == 1 ? IDirectDraw_CreateSurface(dd1, (void *)&d, (void *)&s, NULL)
                   : ver == 2 ? IDirectDraw2_CreateSurface(dd2, (void *)&d, (void *)&s, NULL)
                   : ver == 4 ? IDirectDraw4_CreateSurface(dd4, &d, (void *)&s, NULL)
                              : IDirectDraw7_CreateSurface(dd7, &d, (void *)&s, NULL);
        if (!s) {
            SAY("palettes of version %d: %lx", ver, hr);
            continue;
        }
        static const GUID *const id[] = { &IID_IDirectDrawSurface, &IID_IDirectDrawSurface2, &IID_IDirectDrawSurface3,
                                          &IID_IDirectDrawSurface4, &IID_IDirectDrawSurface7 };
        for (int i = 0; i < 5; i++) {
            IDirectDrawSurface7 *t = NULL, *m = NULL;       /* the first methods are the same */
            IUnknown_QueryInterface((IUnknown *)s, id[i], (void **)&t);
            DDSCAPS2 c = { DDSCAPS_TEXTURE | DDSCAPS_MIPMAP, 0, 0, { 0 } };
            IDirectDrawSurface7_GetAttachedSurface(t, &c, &m);
            IDirectDrawPalette *g = NULL;
            HRESULT h0 = IDirectDrawSurface7_SetPalette(m, NULL), h1 = IDirectDrawSurface7_SetPalette(m, p),
                    h2 = IDirectDrawSurface7_GetPalette(m, &g), h3 = IDirectDrawSurface7_SetPalette(t, p),
                    h4;
            if (g)
                IDirectDrawPalette_Release(g);
            g = NULL;
            h4 = IDirectDrawSurface7_GetPalette(m, &g);
            SAY("palettes of version %d, surface %d: level none %lx, set %lx, get %lx, root set %lx, level get %lx, refs %lu",
                ver, i, h0, h1, h2, h3, h4, refs(p));
            if (g)
                IDirectDrawPalette_Release(g);
            IDirectDrawSurface7_SetPalette(m, NULL);
            IDirectDrawSurface7_SetPalette(t, NULL);
            IDirectDrawSurface7_Release(m);
            IDirectDrawSurface7_Release(t);
        }
        IUnknown_Release((IUnknown *)s);
    }
    IDirectDrawPalette_Release(p);
}

/* --------------------------------------------------------- texture loads */

static void loads(void)
{
    static PALETTEENTRY e1[256], e2[256];
    for (int i = 0; i < 256; i++) {
        e1[i].peRed = (BYTE)i;
        e2[i].peBlue = (BYTE)(255 - i);
    }
    static const struct { BYTE from, to, fp, tp; } t[] = {
        { 8, 8, 0, 0 }, { 8, 8, 1, 0 }, { 8, 8, 0, 1 }, { 8, 8, 1, 1 }, { 16, 16, 0, 0 },
        { 8, 16, 0, 0 }, { 8, 16, 1, 0 }, { 16, 8, 0, 0 }, { 16, 8, 0, 1 }, { 16, 0, 0, 0 },
        { 4, 4, 0, 0 }, { 4, 4, 1, 0 }, { 4, 4, 1, 1 },
    };
    for (unsigned i = 0; i < sizeof t / sizeof *t; i++) {
        IDirectDrawSurface *s[2] = { 0 };
        IDirect3DTexture *x[2] = { 0 };
        IDirectDrawPalette *p[2] = { 0 }, *g = NULL;
        for (int k = 0; k < 2; k++) {
            DDSURFACEDESC2 d;
            int bits = k ? t[i].to : t[i].from, size = bits ? 32 : 64;
            if (!bits)
                bits = 16;
            desc_init(&d, DDSCAPS_TEXTURE | DDSCAPS_SYSTEMMEMORY, size, size, bits);
            d.dwSize = sizeof(DDSURFACEDESC);
            IDirectDraw_CreateSurface(dd1, (void *)&d, &s[k], NULL);
            if (s[k])
                IDirectDrawSurface_QueryInterface(s[k], &IID_IDirect3DTexture, (void **)&x[k]);
            IDirectDraw_CreatePalette(dd1, bits == 4 ? DDPCAPS_4BIT : DDPCAPS_8BIT | DDPCAPS_ALLOW256, k ? e2 : e1, &p[k], NULL);
            if (s[k] && (k ? t[i].tp : t[i].fp))
                IDirectDrawSurface_SetPalette(s[k], p[k]);
        }
        if (x[0] && x[1]) {
            HRESULT hr = IDirect3DTexture_Load(x[1], x[0]);
            PALETTEENTRY got[1] = { { 0 } };
            HRESULT hg = IDirectDrawSurface_GetPalette(s[1], &g);
            if (g)
                IDirectDrawPalette_GetEntries(g, 0, 3, 1, got);
            SAY("load %d%s into %d%s: %lx, palette %lx %s %d", t[i].from, t[i].fp ? "p" : "", t[i].to, t[i].tp ? "p" : "", hr, hg,
                g == p[0] ? "source's" : g ? "own" : "none", got[0].peRed);
            if (g)
                IDirectDrawPalette_Release(g);
        } else
            SAY("load %d into %d: no textures", t[i].from, t[i].to);
        for (int k = 0; k < 2; k++) {
            if (x[k]) IDirect3DTexture_Release(x[k]);
            if (s[k]) IDirectDrawSurface_Release(s[k]);
            if (p[k]) IDirectDrawPalette_Release(p[k]);
        }
    }
}

/* ---------------------------------------------------- devices and formats */

static HRESULT WINAPI on_z(DDPIXELFORMAT *f, void *ctx)
{
    SAY("  depth %lu/%lu masks %lx %lx", f->dwZBufferBitDepth, f->dwStencilBitDepth, f->dwZBitMask, f->dwStencilBitMask);
    return D3DENUMRET_OK;
}

static IDirectDrawSurface7 *target(DWORD w, DWORD h)
{
    DDSURFACEDESC2 d;
    IDirectDrawSurface7 *s = NULL;
    desc_init(&d, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | DDSCAPS_SYSTEMMEMORY, w, h, 0);
    IDirectDraw7_CreateSurface(dd7, &d, &s, NULL);
    return s;
}

static const GUID junk = { 0x12345678, 1, 2, { 3, 4, 5, 6, 7, 8, 9, 10 } };

static void devices(void)
{
    static const struct { const char *name; const GUID *g; } g[] = {
        { "hal", &IID_IDirect3DHALDevice }, { "tnl", &IID_IDirect3DTnLHalDevice }, { "mmx", &IID_IDirect3DMMXDevice },
        { "ramp", &IID_IDirect3DRampDevice }, { "ref", &IID_IDirect3DRefDevice }, { "rgb", &IID_IDirect3DRGBDevice },
        { "null", &IID_IDirect3DNullDevice }, { "junk", &junk },
    };
    IDirectDrawSurface7 *s7 = target(64, 64);
    IDirectDrawSurface *s1 = NULL;
    IDirectDrawSurface4 *s4 = NULL;
    IDirect3D2 *d2 = NULL;
    IDirect3D3 *d3 = NULL;
    IDirect3D7 *d7 = NULL;
    IDirectDrawSurface7_QueryInterface(s7, &IID_IDirectDrawSurface, (void **)&s1);
    IDirectDrawSurface7_QueryInterface(s7, &IID_IDirectDrawSurface4, (void **)&s4);
    IDirectDraw_QueryInterface(dd1, &IID_IDirect3D2, (void **)&d2);
    IDirectDraw4_QueryInterface(dd4, &IID_IDirect3D3, (void **)&d3);
    IDirectDraw7_QueryInterface(dd7, &IID_IDirect3D7, (void **)&d7);
    for (unsigned i = 0; i < sizeof g / sizeof *g; i++) {
        void *o[4] = { 0 };
        HRESULT h1 = IDirectDrawSurface_QueryInterface(s1, g[i].g, &o[0]),
                h2 = d2 ? IDirect3D2_CreateDevice(d2, g[i].g, s1, (void *)&o[1]) : 1,
                h3 = d3 ? IDirect3D3_CreateDevice(d3, g[i].g, s4, (void *)&o[2], NULL) : 1,
                h7 = d7 ? IDirect3D7_CreateDevice(d7, g[i].g, s7, (void *)&o[3]) : 1;
        SAY("device %s: %lx %lx %lx %lx", g[i].name, h1, h2, h3, h7);
        for (int k = 0; k < 4; k++)
            if (o[k])
                IUnknown_Release((IUnknown *)o[k]);
        HRESULT z3 = d3 ? IDirect3D3_EnumZBufferFormats(d3, g[i].g, on_z, NULL) : 1;
        SAY("depth formats 3 %s: %lx", g[i].name, z3);
        HRESULT z7 = d7 ? IDirect3D7_EnumZBufferFormats(d7, g[i].g, on_z, NULL) : 1;
        SAY("depth formats 7 %s: %lx", g[i].name, z7);
    }
    if (d2) IDirect3D2_Release(d2);
    if (d3) IDirect3D3_Release(d3);
    if (d7) IDirect3D7_Release(d7);
    IDirectDrawSurface_Release(s1);
    IDirectDrawSurface4_Release(s4);
    IDirectDrawSurface7_Release(s7);
}

/* -------------------------------------------------------- vertex buffers */

static void buffers(void)
{
    IDirect3D3 *d3 = NULL;
    IDirect3D7 *d7 = NULL;
    IDirectDraw4_QueryInterface(dd4, &IID_IDirect3D3, (void **)&d3);
    IDirectDraw7_QueryInterface(dd7, &IID_IDirect3D7, (void **)&d7);
    static const DWORD caps[] = { 0, D3DVBCAPS_SYSTEMMEMORY, D3DVBCAPS_WRITEONLY, D3DVBCAPS_DONOTCLIP,
                                  D3DVBCAPS_WRITEONLY | D3DVBCAPS_SYSTEMMEMORY, D3DVBCAPS_OPTIMIZED, 0x100 };
    for (int i = 0; i < 7; i++)
        for (int v = 3; v <= 7; v += 4) {
            D3DVERTEXBUFFERDESC d = { sizeof d, caps[i], D3DFVF_XYZ, 1 };
            IDirect3DVertexBuffer7 *b = NULL;
            HRESULT hr = v == 3 ? IDirect3D3_CreateVertexBuffer(d3, &d, (void *)&b, 0, NULL)
                                : IDirect3D7_CreateVertexBuffer(d7, &d, &b, 0);
            SAY("buffer %d caps %lx: %lx", v, caps[i], hr);
            static const DWORD size[] = { sizeof d, 2 * sizeof d, 0, 8, 1000 };
            for (int k = 0; b && k < (i ? 1 : 5); k++) {
                D3DVERTEXBUFFERDESC g[2];
                FillMemory(g, sizeof g, 0x12);
                g[0].dwSize = size[k];
                hr = IDirect3DVertexBuffer7_GetVertexBufferDesc(b, g);
                SAY("  asked with %lu: %lx, size %lu caps %lx fvf %lx n %lx, after %lx", size[k], hr, g[0].dwSize, g[0].dwCaps,
                    g[0].dwFVF, g[0].dwNumVertices, g[1].dwSize);
            }
            if (b)
                IDirect3DVertexBuffer7_Release(b);
        }
    for (int v = 3; v <= 7; v += 4) {
        static const DWORD size[] = { 0, 8, 2 * sizeof(D3DVERTEXBUFFERDESC) };
        for (int k = 0; k < 3; k++) {
            D3DVERTEXBUFFERDESC d[2] = { { size[k], 0, D3DFVF_XYZ, 1 } };
            IDirect3DVertexBuffer7 *b = NULL;
            HRESULT hr = v == 3 ? IDirect3D3_CreateVertexBuffer(d3, d, (void *)&b, 0, NULL)
                                : IDirect3D7_CreateVertexBuffer(d7, d, &b, 0);
            SAY("buffer %d made with size %lu: %lx", v, size[k], hr);
            if (b)
                IDirect3DVertexBuffer7_Release(b);
        }
    }
    IDirect3D3_Release(d3);
    IDirect3D7_Release(d7);
}

/* ------------------------------------------------------------- viewports */

static void show_vp(IDirect3DViewport3 *v, const char *name)
{
    D3DVIEWPORT a;
    D3DVIEWPORT2 b;
    FillMemory(&a, sizeof a, 0xFF);
    FillMemory(&b, sizeof b, 0xFF);
    a.dwSize = sizeof a;
    b.dwSize = sizeof b;
    HRESULT h1 = IDirect3DViewport3_GetViewport(v, &a), h2 = IDirect3DViewport3_GetViewport2(v, &b);
    SAY("viewport %s: %lx %lu,%lu %lux%lu scale %s %s max %s %s z %s %s", name, h1, a.dwX, a.dwY, a.dwWidth, a.dwHeight,
        num(a.dvScaleX), num(a.dvScaleY), num(a.dvMaxX), num(a.dvMaxY), num(a.dvMinZ), num(a.dvMaxZ));
    SAY("  as 2: %lx %lu,%lu %lux%lu clip %s %s %s %s z %s %s", h2, b.dwX, b.dwY, b.dwWidth, b.dwHeight, num(b.dvClipX),
        num(b.dvClipY), num(b.dvClipWidth), num(b.dvClipHeight), num(b.dvMinZ), num(b.dvMaxZ));
}

static void transform(IDirect3DViewport3 *v)
{
    D3DLVERTEX in[4];
    D3DTLVERTEX out[4];
    D3DHVERTEX h[4];
    static const float p[4][3] = { { 0, 0, 0 }, { 0.5f, 0.25f, 0.5f }, { -0.75f, 0.5f, 0.875f }, { 3, -2, 2 } };
    ZeroMemory(in, sizeof in);
    for (int i = 0; i < 4; i++) {
        in[i].x = p[i][0]; in[i].y = p[i][1]; in[i].z = p[i][2];
    }
    for (int f = 1; f <= 2; f++) {
        for (int i = 0; i < 4; i++) {
            out[i].sx = out[i].sy = out[i].sz = out[i].rhw = 77;
            h[i].dwFlags = 0x77;
            h[i].hx = h[i].hy = h[i].hz = 77;
        }
        D3DTRANSFORMDATA t;
        ZeroMemory(&t, sizeof t);
        t.drExtent.x1 = t.drExtent.y1 = t.drExtent.x2 = t.drExtent.y2 = 7;
        t.dwSize = sizeof t;
        t.lpIn = in; t.dwInSize = sizeof *in;
        t.lpOut = out; t.dwOutSize = sizeof *out;
        t.lpHOut = h;
        DWORD off = 0;
        HRESULT hr = IDirect3DViewport3_TransformVertices(v, 4, &t, f, &off);
        SAY("  transform %d: %lx off %lx, union %lx intersection %lx, extent %ld,%ld %ld,%ld", f, hr, off, t.dwClipUnion,
            t.dwClipIntersection, t.drExtent.x1, t.drExtent.y1, t.drExtent.x2, t.drExtent.y2);
        for (int i = 0; i < 4; i++)
            SAY("    %s %s %s %s, code %lx h %s %s %s", num(out[i].sx), num(out[i].sy), num(out[i].sz), num(out[i].rhw),
                h[i].dwFlags, num(h[i].hx), num(h[i].hy), num(h[i].hz));
    }
}

/* a device of interface version ver on a 256x256 target */
static void viewports(int ver)
{
    IUnknown *d3 = NULL, *dev = NULL;
    IDirect3DViewport3 *v = NULL;
    IDirectDrawSurface7 *s7 = target(256, 256);
    IDirectDrawSurface *s1 = NULL;
    IDirectDrawSurface4 *s4 = NULL;
    if (ver == 1) {                     /* only a surface of the old interface becomes a device */
        DDSURFACEDESC sd;
        ZeroMemory(&sd, sizeof sd);
        sd.dwSize = sizeof sd;
        sd.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
        sd.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | DDSCAPS_SYSTEMMEMORY;
        sd.dwWidth = sd.dwHeight = 256;
        IDirectDraw_CreateSurface(dd1, &sd, &s1, NULL);
    } else
        IDirectDrawSurface7_QueryInterface(s7, &IID_IDirectDrawSurface, (void **)&s1);
    IDirectDrawSurface7_QueryInterface(s7, &IID_IDirectDrawSurface4, (void **)&s4);
    IDirectDraw_QueryInterface(dd1, ver == 1 ? &IID_IDirect3D : ver == 2 ? &IID_IDirect3D2 : &IID_IDirect3D3, (void **)&d3);
    HRESULT hr = ver == 1 ? IDirectDrawSurface_QueryInterface(s1, &IID_IDirect3DRGBDevice, (void **)&dev)
        : ver == 2 ? IDirect3D2_CreateDevice((IDirect3D2 *)d3, &IID_IDirect3DRGBDevice, s1, (IDirect3DDevice2 **)&dev)
                   : IDirect3D3_CreateDevice((IDirect3D3 *)d3, &IID_IDirect3DRGBDevice, s4, (IDirect3DDevice3 **)&dev, NULL);
    SAY("viewports of version %d: device %lx", ver, hr);
    if (!dev)
        return;
    if (ver == 1)                       /* its methods come after Initialize */
        IDirect3D_CreateViewport((IDirect3D *)d3, (IDirect3DViewport **)&v, NULL);
    else
        IDirect3D3_CreateViewport((IDirect3D3 *)d3, &v, NULL);
    show_vp(v, "alone");
    /* AddViewport has its place after the version's own methods */
    if (ver == 1)
        IDirect3DDevice_AddViewport((IDirect3DDevice *)dev, (IDirect3DViewport *)v);
    else if (ver == 2)
        IDirect3DDevice2_AddViewport((IDirect3DDevice2 *)dev, (IDirect3DViewport2 *)v);
    else
        IDirect3DDevice3_AddViewport((IDirect3DDevice3 *)dev, v);
    show_vp(v, "new");
    static const D3DVIEWPORT a[] = {
        { sizeof *a, 0, 0, 256, 256, 128, 128, 1, 1, 0, 1 },
        { sizeof *a, 10, 20, 200, 100, 100, 50, 1, 1, 0, 1 },
        { sizeof *a, 0, 0, 200, 100, 40, 30, 1, 1, 0, 1 },
        { sizeof *a, 0, 0, 200, 100, 100, 50, 2, 0.5f, 0, 1 },
        { sizeof *a, 0, 0, 200, 100, 0, 0, 1, 1, 0, 1 },
        { sizeof *a, 0, 0, 200, 100, 100, 50, 0, 0, 0, 1 },
        { sizeof *a, 0, 0, 200, 100, 0, 0, 0, 0, 0, 0 },
        { sizeof *a, 0, 0, 200, 100, 100, 50, 1, 1, 0.25f, 0.75f },
        { sizeof *a, 0, 0, 200, 100, 100, 100, 1, 0.75f, 0, 1 },
        { sizeof *a, 0, 0, 200, 100, -100, -50, -1, -1, 0, 1 },
        { sizeof *a, 0, 0, 300, 100, 100, 50, 1, 1, 0, 1 },
        { sizeof *a, 0, 0, 0, 0, 100, 50, 1, 1, 0, 1 },
        { sizeof(D3DVIEWPORT) + 4, 0, 0, 200, 100, 100, 50, 1, 1, 0, 1 },
    };
    static const D3DVIEWPORT2 b[] = {
        { sizeof *b, 0, 0, 200, 100, -1, 1, 2, 2, 0, 1 },
        { sizeof *b, 10, 20, 200, 100, -0.5f, 1.5f, 2, 3, 0.25f, 0.75f },
        { sizeof *b, 0, 0, 200, 100, 0, 0, 0, 0, 0.1f, 0.9f },
        { sizeof *b, 0, 0, 200, 100, -1, 1, 2, 2, 0, 0 },
        { sizeof *b, 0, 0, 200, 100, -1, 1, 2, 2, 0.75f, 0.25f },
        { sizeof *b, 0, 0, 200, 100, -1, 0.5f, 2, 1, 0, 1 },
        { sizeof *b, 0, 0, 300, 300, -1, 1, 2, 2, 0, 1 },
        { sizeof *b, 0, 0, 200, 100, 1, -1, -2, -2, 0, 1 },
    };
    char name[32];
    for (int round = 0; round < 2; round++) {
        for (unsigned i = 0; i < sizeof a / sizeof *a; i++) {
            D3DVIEWPORT x = a[i];
            hr = IDirect3DViewport3_SetViewport(v, &x);
            wsprintfA(name, "%d a%d (%lx)", round, i, hr);
            if (hr)
                SAY("viewport %s refused", name);
            else {
                show_vp(v, name);
                if (i != 11 && !round)
                    transform(v);
            }
        }
        for (unsigned i = 0; i < sizeof b / sizeof *b; i++) {
            D3DVIEWPORT2 x = b[i];
            hr = IDirect3DViewport3_SetViewport2(v, &x);
            wsprintfA(name, "%d b%d (%lx)", round, i, hr);
            if (hr)
                SAY("viewport %s refused", name);
            else {
                show_vp(v, name);
                if (i != 2 && !round)
                    transform(v);
            }
        }
    }
    /* a perspective: w is z, then w is 0.5 - z */
    for (int k = 0; k < 2 && ver == 3; k++) {
        D3DMATRIX m = { 1, 0, 0, 0,  0, 1, 0, 0,  0, 0, 1, 1,  0, 0, -0.25f, 0 };
        if (k) {
            m._34 = -1;
            m._44 = 0.5f;
        }
        IDirect3DDevice3_SetTransform((IDirect3DDevice3 *)dev, D3DTRANSFORMSTATE_PROJECTION, &m);
        for (int i = 0; i < 2; i++) {
            D3DVIEWPORT2 x = b[i];
            SAY("perspective %d b%d: %lx", k, i, IDirect3DViewport3_SetViewport2(v, &x));
            transform(v);
        }
    }
    IUnknown_Release(dev);
    IDirect3DViewport3_Release(v);
    IUnknown_Release(d3);
    IDirectDrawSurface_Release(s1);
    IDirectDrawSurface4_Release(s4);
    IDirectDrawSurface7_Release(s7);
}

/* ---------------------------------------------------------------- lights */

static void lights(void)
{
    IDirect3D7 *d7 = NULL;
    IDirect3DDevice7 *d = NULL;
    IDirectDrawSurface7 *s = target(64, 64);
    IDirectDraw7_QueryInterface(dd7, &IID_IDirect3D7, (void **)&d7);
    IDirect3D7_CreateDevice(d7, &IID_IDirect3DRGBDevice, s, &d);
    if (!d)
        return;
    /* one field after another gets these */
    static const DWORD odd[] = { 0xBF800000, 0x80000000, 0xFF800000, 0x7F800000, 0x7FC00000, 0x40800000, 0x5F800000, 0x7F7FFFFF };
    static const struct { const char *name; int at; } field[] = {
        { "range", offsetof(D3DLIGHT7, dvRange) }, { "falloff", offsetof(D3DLIGHT7, dvFalloff) },
        { "att 0", offsetof(D3DLIGHT7, dvAttenuation0) }, { "att 1", offsetof(D3DLIGHT7, dvAttenuation1) },
        { "att 2", offsetof(D3DLIGHT7, dvAttenuation2) }, { "theta", offsetof(D3DLIGHT7, dvTheta) },
        { "phi", offsetof(D3DLIGHT7, dvPhi) }, { "x", offsetof(D3DLIGHT7, dvDirection) },
        { "red", offsetof(D3DLIGHT7, dcvDiffuse) } };
    for (int type = 0; type <= 5; type++)
        for (int f = 0; f < 9; f++) {
            HRESULT hr[9];
            for (int k = 0; k < 9; k++) {
                D3DLIGHT7 l;
                ZeroMemory(&l, sizeof l);
                l.dltType = type;
                l.dcvDiffuse.r = l.dvDirection.z = l.dvRange = l.dvAttenuation0 = 1;
                l.dvTheta = 0.5f;
                l.dvPhi = 1;
                if (k)
                    *(DWORD *)((BYTE *)&l + field[f].at) = odd[k - 1];
                hr[k] = IDirect3DDevice7_SetLight(d, 0, &l);
            }
            SAY("light %d %s: good %lx, -1 %lx, -0 %lx, -inf %lx, inf %lx, nan %lx, 4 %lx, 2^64 %lx, max %lx", type, field[f].name,
                hr[0], hr[1], hr[2], hr[3], hr[4], hr[5], hr[6], hr[7], hr[8]);
        }
    IDirect3DDevice7_Release(d);
    IDirect3D7_Release(d7);
    IDirectDrawSurface7_Release(s);
}

/* -------------------------------------------------------- render targets */

static void show7(IDirect3DDevice7 *d, const char *name)
{
    D3DVIEWPORT7 v;
    FillMemory(&v, sizeof v, 0xFF);
    HRESULT hr = IDirect3DDevice7_GetViewport(d, &v);
    SAY("target %s: %lx %lu,%lu %lux%lu z %s %s", name, hr, v.dwX, v.dwY, v.dwWidth, v.dwHeight, num(v.dvMinZ), num(v.dvMaxZ));
}

static DWORD pixel(IDirectDrawSurface7 *s, DWORD x, DWORD y)
{
    DDSURFACEDESC2 d;
    d.dwSize = sizeof d;
    if (FAILED(IDirectDrawSurface7_Lock(s, NULL, &d, DDLOCK_WAIT, NULL)))
        return 0xEEEEEEEE;
    DWORD n = d.ddpfPixelFormat.dwRGBBitCount / 8, c = 0;
    const BYTE *p = (const BYTE *)d.lpSurface + y * d.lPitch + x * n;
    for (DWORD i = 0; i < n; i++)
        c |= (DWORD)p[i] << i * 8;
    IDirectDrawSurface7_Unlock(s, NULL);
    return c;
}

static void draw7(IDirect3DDevice7 *d, IDirectDrawSurface7 *s, const char *name, DWORD far_)
{
    static const struct { float x, y, z; DWORD c; } v[3] = { { -1, 1, 0.5f, 0xFFFFFFFF }, { 3, 1, 0.5f, 0xFFFFFFFF },
                                                             { -1, -3, 0.5f, 0xFFFFFFFF } };
    HRESULT hc = IDirect3DDevice7_Clear(d, 0, NULL, D3DCLEAR_TARGET, 0xFF0000FF, 1, 0);
    IDirect3DDevice7_BeginScene(d);
    HRESULT hd = IDirect3DDevice7_DrawPrimitive(d, D3DPT_TRIANGLELIST, D3DFVF_XYZ | D3DFVF_DIFFUSE, (void *)v, 3, 0);
    HRESULT he = IDirect3DDevice7_EndScene(d);
    SAY("  %s: clear %lx draw %lx end %lx, pixels %lx %lx %lx %lx", name, hc, hd, he, pixel(s, 0, 0), pixel(s, 9, 9),
        pixel(s, 12, 12), pixel(s, far_, far_));
}

static void targets(void)
{
    IDirect3D7 *d7 = NULL;
    IDirect3DDevice7 *d = NULL;
    IDirectDrawSurface7 *big = target(256, 256), *small = target(64, 64), *z = NULL, *got = NULL;
    IDirectDraw7_QueryInterface(dd7, &IID_IDirect3D7, (void **)&d7);
    HRESULT hr = IDirect3D7_CreateDevice(d7, &IID_IDirect3DRGBDevice, big, &d);
    if (!d) {
        SAY("targets: no device, %lx", hr);
        return;
    }
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_LIGHTING, FALSE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);
    IDirect3DDevice7_SetRenderState(d, D3DRENDERSTATE_ZENABLE, FALSE);
    show7(d, "new device");
    D3DVIEWPORT7 v = { 10, 10, 246, 246, 0.25f, 0.75f };
    IDirect3DDevice7_SetViewport(d, &v);
    draw7(d, big, "big", 200);
    hr = IDirect3DDevice7_SetRenderTarget(d, small, 0);
    SAY("target small: %lx, refs big %lu small %lu", hr, refs(big), refs(small));
    show7(d, "small");
    draw7(d, small, "small, big viewport", 60);
    IDirect3DDevice7_GetRenderTarget(d, &got);
    SAY("target got is small: %d", got == small);
    if (got)
        IDirectDrawSurface7_Release(got);
    v = (D3DVIEWPORT7){ 0, 0, 64, 64, 0, 1 };
    IDirect3DDevice7_SetViewport(d, &v);
    draw7(d, small, "small, own viewport", 60);
    hr = IDirect3DDevice7_SetRenderTarget(d, big, 0);
    SAY("target big again: %lx", hr);
    show7(d, "big again");
    draw7(d, big, "big, small viewport", 200);
    static const D3DVIEWPORT7 bad[] = { { 0, 0, 257, 10, 0, 1 }, { 200, 0, 100, 10, 0, 1 }, { 0, 0, 0, 10, 0, 1 },
        { 0, 0, 10, 10, 0.75f, 0.25f }, { 0, 0, 10, 10, 0, 0 }, { 0, 0, 10, 10, -1, 2 }, { 256, 0, 0, 0, 0, 1 },
        { 0xFFFFFFF0, 0, 32, 10, 0, 1 } };
    for (int i = 0; i < 8; i++) {
        v = bad[i];
        SAY("viewport 7 bad %d: %lx", i, IDirect3DDevice7_SetViewport(d, &v));
        show7(d, "after it");
    }
    /* a depth buffer as the target is refused */
    DDSURFACEDESC2 zd;
    desc_init(&zd, DDSCAPS_ZBUFFER | DDSCAPS_3DDEVICE | DDSCAPS_SYSTEMMEMORY, 64, 64, 0);
    zd.dwFlags |= DDSD_PIXELFORMAT;
    zd.ddpfPixelFormat.dwFlags = DDPF_ZBUFFER;
    zd.ddpfPixelFormat.dwZBufferBitDepth = 16;
    zd.ddpfPixelFormat.dwZBitMask = 0xFFFF;
    IDirectDraw7_CreateSurface(dd7, &zd, &z, NULL);
    if (z) {
        SAY("refs before: big %lu z %lu", refs(big), refs(z));
        hr = IDirect3DDevice7_SetRenderTarget(d, z, 0);
        SAY("target z: %lx, refs big %lu z %lu", hr, refs(big), refs(z));
        got = NULL;
        IDirect3DDevice7_GetRenderTarget(d, &got);
        SAY("target got is z: %d, big: %d", got == z, got == big);
        if (got)
            IDirectDrawSurface7_Release(got);
        show7(d, "after z");
        hr = IDirect3DDevice7_SetRenderTarget(d, small, 0);
        SAY("target small: %lx, refs big %lu small %lu z %lu", hr, refs(big), refs(small), refs(z));
        hr = IDirect3DDevice7_SetRenderTarget(d, big, 0);
        SAY("target big: %lx, refs big %lu small %lu z %lu", hr, refs(big), refs(small), refs(z));
        hr = IDirect3DDevice7_SetRenderTarget(d, big, 0);
        SAY("target big twice: %lx, refs big %lu", hr, refs(big));
    }
    IDirect3DDevice7_Release(d);
    SAY("device gone: refs big %lu small %lu z %lu", refs(big), refs(small), z ? refs(z) : 0);
    if (z)
        IDirectDrawSurface7_Release(z);
    IDirectDrawSurface7_Release(big);
    IDirectDrawSurface7_Release(small);
    IDirect3D7_Release(d7);
}

void WINAPI start(void)
{
    const char *cmd = GetCommandLineA();
    if (!has(cmd, 't'))
        log_open("DDRULES", CREATE_ALWAYS);
    HMODULE h = LoadLibraryA("DDRAW.DLL");
    HRESULT (WINAPI *ex)(GUID *, void **, REFIID, IUnknown *) = (void *)GetProcAddress(h, "DirectDrawCreateEx");
    DirectDrawCreate(NULL, &dd1, NULL);
    IDirectDraw_SetCooperativeLevel(dd1, NULL, DDSCL_NORMAL);
    IDirectDraw_QueryInterface(dd1, &IID_IDirectDraw2, (void **)&dd2);
    IDirectDraw_QueryInterface(dd1, &IID_IDirectDraw4, (void **)&dd4);
    if (!ex || FAILED(ex(NULL, (void **)&dd7, &IID_IDirectDraw7, NULL))) {
        SAY("no DirectDraw 7");
        ExitProcess(1);
    }
    IDirectDraw7_SetCooperativeLevel(dd7, NULL, DDSCL_NORMAL);
    SAY("%d bits", GetDeviceCaps(GetDC(NULL), BITSPIXEL));
    enumerate();
    driver("display", NULL);
    driver("emulation only", (GUID *)DDCREATE_EMULATIONONLY);
    driver("hardware only", (GUID *)DDCREATE_HARDWAREONLY);
    focus();
    cubes();
    palettes();
    loads();
    devices();
    buffers();
    for (int v = 1; v <= 3; v++)
        viewports(v);
    lights();
    targets();
    SAY("done");
    ExitProcess(0);
}
