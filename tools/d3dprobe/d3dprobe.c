/* D3DPROBE.EXE - Direct3D through the display driver's HAL, Windows 98 and
 * win98rw: the devices that each interface lists with all their caps, the
 * depth and texture formats, which targets and textures a device takes,
 * and small scenes. A scene logs its results, a checksum of the target and
 * some pixels, so two logs can be compared line by line. Exclusive mode at
 * 640x480x16 (/3: 32 bits). The log goes to C:\D3DPROBE.LOG (appended) and
 * the emulator's debug console, or to the console alone with /T.
 *
 * /S draws the scenes with the RGB device instead, on a system memory
 * target. /P also logs the target of each scene as rows of pixels. /M gives
 * the device textures in system memory and a nonlocal target too: BASE for
 * the Rage Pro crashes on them on Windows 98 SE. /B draws only the scenes
 * with clipped vertices and vertex buffers. /V validates one texture stage:
 * the Banshee's driver crashes Windows 98 SE on the second. /W waits before
 * it reads a scene: 86Box draws a Voodoo's in threads of its own.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#define INITGUID
#define DIRECTDRAW_VERSION 0x0700
#define DIRECT3D_VERSION 0x0700
#include <windows.h>
#include <ddraw.h>
#include <d3d.h>
#include <stddef.h>
#include "../../tests/lib/probe.h"

int memcmp(const void *a, const void *b, size_t n)      /* IsEqualGUID */
{
    const BYTE *x = a, *y = b;
    for (; n; n--, x++, y++)
        if (*x != *y)
            return *x - *y;
    return 0;
}

#define W 256
#define H 128
static HWND win;
static char line[512];
static IDirectDraw7 *dd;
static IDirect3D7 *d3d;
static IDirect3DDevice7 *dev;
static IDirectDrawSurface7 *rt, *zb;
static DWORD bpp = 16;
static int soft, pixels, system_textures, only_buffers, one_stage, slow_card;

#define SAY(...) do { wsprintfA(line, "D3DPROBE: " __VA_ARGS__); note(line); } while (0)

/* ------------------------------------------------------------ the lists */

static void dump(const char *name, const void *data, DWORD size)
{
    const DWORD *p = data;
    for (DWORD i = 0; i < size / 4; i += 8) {
        int n = wsprintfA(line, "D3DPROBE: %s +%lu:", name, i * 4);
        for (DWORD k = i; k < i + 8 && k < size / 4; k++)
            n += wsprintfA(line + n, " %lx", p[k]);
        note(line);
    }
}

static HRESULT WINAPI on_device7(char *desc, char *name, D3DDEVICEDESC7 *d, void *ctx)
{
    SAY("7 device %08lx \"%s\"", d->deviceGUID.Data1, name);
    if (d->dwDevCaps & D3DDEVCAPS_HWRASTERIZATION)
        dump("7 caps", d, sizeof *d);
    return D3DENUMRET_OK;
}

static HRESULT WINAPI on_device(GUID *g, char *desc, char *name, D3DDEVICEDESC *hal, D3DDEVICEDESC *hel, void *ctx)
{
    SAY("%s device %08lx \"%s\" hal %lx/%lx hel %lx/%lx", (char *)ctx, g->Data1, name, hal->dwSize, hal->dwFlags,
        hel->dwSize, hel->dwFlags);
    if (IsEqualGUID(g, &IID_IDirect3DHALDevice)) {
        dump("hal caps", hal, hal->dwSize);
        dump("hel caps", hel, hel->dwSize);
    }
    return D3DENUMRET_OK;
}

static HRESULT WINAPI on_format(DDPIXELFORMAT *f, void *ctx)
{
    SAY("%s format flags %lx fourcc %lx bits %lu masks %lx %lx %lx %lx", (char *)ctx, f->dwFlags, f->dwFourCC,
        f->dwRGBBitCount, f->dwRBitMask, f->dwGBitMask, f->dwBBitMask, f->dwRGBAlphaBitMask);
    return D3DENUMRET_OK;
}

static void lists(void)
{
    DDCAPS hw = { 0 };
    hw.dwSize = sizeof hw;
    IDirectDraw7_GetCaps(dd, &hw, NULL);
    SAY("caps %lx caps2 %lx ddscaps %lx", hw.dwCaps, hw.dwCaps2, hw.ddsCaps.dwCaps);
    SAY("7 devices: %08lx", IDirect3D7_EnumDevices(d3d, on_device7, NULL));
    SAY("depth: %08lx", IDirect3D7_EnumZBufferFormats(d3d, &IID_IDirect3DHALDevice, on_format, (void *)"depth"));
    IDirectDraw *d1;
    IDirect3D *a;
    IDirect3D2 *b;
    IDirect3D3 *c;
    if (DirectDrawCreate(NULL, &d1, NULL))
        return;
    if (!IDirectDraw_QueryInterface(d1, &IID_IDirect3D, (void **)&a)) {
        SAY("1 devices: %08lx", IDirect3D_EnumDevices(a, on_device, (void *)"1"));
        IDirect3D_Release(a);
    }
    if (!IDirectDraw_QueryInterface(d1, &IID_IDirect3D2, (void **)&b)) {
        SAY("2 devices: %08lx", IDirect3D2_EnumDevices(b, on_device, (void *)"2"));
        IDirect3D2_Release(b);
    }
    if (!IDirectDraw_QueryInterface(d1, &IID_IDirect3D3, (void **)&c)) {
        SAY("3 devices: %08lx", IDirect3D3_EnumDevices(c, on_device, (void *)"3"));
        IDirect3D3_Release(c);
    }
    IDirectDraw_Release(d1);
}

/* ------------------------------------------------------------- surfaces */

static const struct { const char *name; DWORD flags, bits, r, g, b, a; } formats[] = {
    { "565", DDPF_RGB, 16, 0xF800, 0x7E0, 0x1F, 0 },
    { "555", DDPF_RGB, 16, 0x7C00, 0x3E0, 0x1F, 0 },
    { "1555", DDPF_RGB | DDPF_ALPHAPIXELS, 16, 0x7C00, 0x3E0, 0x1F, 0x8000 },
    { "4444", DDPF_RGB | DDPF_ALPHAPIXELS, 16, 0xF00, 0xF0, 0xF, 0xF000 },
    { "888", DDPF_RGB, 32, 0xFF0000, 0xFF00, 0xFF, 0 },
    { "8888", DDPF_RGB | DDPF_ALPHAPIXELS, 32, 0xFF0000, 0xFF00, 0xFF, 0xFF000000 },
    { "332", DDPF_RGB, 8, 0xE0, 0x1C, 3, 0 },
    { "pal8", DDPF_RGB | DDPF_PALETTEINDEXED8, 8, 0, 0, 0, 0 },
};
enum { F565, F555, F1555, F4444, F888, F8888, F332, FPAL8, NFORMATS };

static const struct { const char *name; DWORD caps, caps2; } memories[] = {
    { "local", DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM, 0 },
    { "nonlocal", DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM, 0 },
    { "video", DDSCAPS_VIDEOMEMORY, 0 },
    { "any", 0, 0 },
    { "managed", 0, DDSCAPS2_TEXTUREMANAGE },
    { "system", DDSCAPS_SYSTEMMEMORY, 0 },
};
enum { LOCAL, NONLOCAL, VIDEO, ANY, MANAGED, SYSTEM, NMEMORIES };

static DWORD pack(int f, DWORD argb)
{
    DWORD a = argb >> 24, r = argb >> 16 & 255, g = argb >> 8 & 255, b = argb & 255;
    switch (f) {
    case F565: return r >> 3 << 11 | g >> 2 << 5 | b >> 3;
    case F555: return r >> 3 << 10 | g >> 3 << 5 | b >> 3;
    case F1555: return a >> 7 << 15 | r >> 3 << 10 | g >> 3 << 5 | b >> 3;
    case F4444: return a >> 4 << 12 | r >> 4 << 8 | g >> 4 << 4 | b >> 4;
    case F332: case FPAL8: return r >> 5 << 5 | g >> 5 << 2 | b >> 6;
    case F888: return argb & 0xFFFFFF;
    }
    return argb;
}

/* red grows to the right, green downwards, a blue and transparent square
 * in the middle; each mipmap level is darker in blue */
static void paint(IDirectDrawSurface7 *s, int f, int level)
{
    DDSURFACEDESC2 d = { 0 };
    d.dwSize = sizeof d;
    if (IDirectDrawSurface7_Lock(s, NULL, &d, DDLOCK_WAIT, NULL))
        return;
    for (DWORD y = 0; y < d.dwHeight; y++)
        for (DWORD x = 0; x < d.dwWidth; x++) {
            int mid = x >= d.dwWidth / 4 && x < d.dwWidth * 3 / 4 && y >= d.dwHeight / 4 && y < d.dwHeight * 3 / 4;
            DWORD c = 0xFF000000 | (x * 255 / d.dwWidth) << 16 | (y * 255 / d.dwHeight) << 8 | (level * 85 & 255);
            c = pack(f, mid ? 0x000000FF : c);
            BYTE *p = (BYTE *)d.lpSurface + (LONG)y * d.lPitch;
            if (formats[f].bits == 8) p[x] = (BYTE)c;
            else if (formats[f].bits == 16) ((WORD *)p)[x] = (WORD)c;
            else ((DWORD *)p)[x] = c;
        }
    IDirectDrawSurface7_Unlock(s, NULL);
}

static HRESULT texture(int f, int mem, DWORD w, DWORD h, DWORD levels, IDirectDrawSurface7 **out)
{
    DDSURFACEDESC2 d = { 0 };
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    d.dwWidth = w;
    d.dwHeight = h;
    d.ddsCaps.dwCaps = DDSCAPS_TEXTURE | memories[mem].caps;
    d.ddsCaps.dwCaps2 = memories[mem].caps2;
    if (levels > 1) {
        d.dwFlags |= DDSD_MIPMAPCOUNT;
        d.dwMipMapCount = levels;
        d.ddsCaps.dwCaps |= DDSCAPS_MIPMAP | DDSCAPS_COMPLEX;
    }
    DDPIXELFORMAT *p = &d.ddpfPixelFormat;
    p->dwSize = sizeof *p;
    p->dwFlags = formats[f].flags;
    p->dwRGBBitCount = formats[f].bits;
    p->dwRBitMask = formats[f].r;
    p->dwGBitMask = formats[f].g;
    p->dwBBitMask = formats[f].b;
    p->dwRGBAlphaBitMask = formats[f].a;
    *out = NULL;
    HRESULT hr = IDirectDraw7_CreateSurface(dd, &d, out, NULL);
    if (hr)
        return hr;
    if (f == FPAL8) {
        PALETTEENTRY e[256];
        for (int i = 0; i < 256; i++)
            e[i] = (PALETTEENTRY){ (BYTE)((i >> 5) * 36), (BYTE)((i >> 2 & 7) * 36), (BYTE)((i & 3) * 85), 0 };
        IDirectDrawPalette *pal;
        if (!IDirectDraw7_CreatePalette(dd, DDPCAPS_8BIT | DDPCAPS_ALLOW256, e, &pal, NULL)) {
            IDirectDrawSurface7_SetPalette(*out, pal);
            IDirectDrawPalette_Release(pal);
        }
    }
    IDirectDrawSurface7 *s = *out, *next;
    IDirectDrawSurface7_AddRef(s);
    for (int level = 0; ; level++) {
        paint(s, f, level);
        DDSCAPS2 mip = { DDSCAPS_TEXTURE | DDSCAPS_MIPMAP };
        HRESULT more = levels > 1 ? IDirectDrawSurface7_GetAttachedSurface(s, &mip, &next) : DDERR_NOTFOUND;
        IDirectDrawSurface7_Release(s);
        if (more)
            break;
        s = next;
    }
    return DD_OK;
}

static HRESULT target(DWORD w, DWORD h, DWORD caps, DWORD bits, IDirectDrawSurface7 **out)
{
    DDSURFACEDESC2 d = { 0 };
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    d.dwWidth = w;
    d.dwHeight = h;
    d.ddsCaps.dwCaps = caps;
    if (bits) {
        d.dwFlags |= DDSD_PIXELFORMAT;
        d.ddpfPixelFormat = (DDPIXELFORMAT){ sizeof(DDPIXELFORMAT), DDPF_RGB, 0, { bits } };
        d.ddpfPixelFormat.dwRBitMask = bits == 16 ? 0xF800 : 0xFF0000;
        d.ddpfPixelFormat.dwGBitMask = bits == 16 ? 0x7E0 : 0xFF00;
        d.ddpfPixelFormat.dwBBitMask = bits == 16 ? 0x1F : 0xFF;
    }
    if (caps & DDSCAPS_ZBUFFER) {
        d.dwFlags |= DDSD_PIXELFORMAT;
        d.ddpfPixelFormat = (DDPIXELFORMAT){ sizeof(DDPIXELFORMAT), DDPF_ZBUFFER, 0, { 16 } };
        d.ddpfPixelFormat.dwZBitMask = 0xFFFF;
    }
    *out = NULL;
    return IDirectDraw7_CreateSurface(dd, &d, out, NULL);
}

/* --------------------------------------------------------------- scenes */

struct tl { float x, y, z, rhw; DWORD c, s; float u, v; };
#define TL (D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_SPECULAR | D3DFVF_TEX1)
struct lit { float x, y, z; DWORD c; float u, v; };
#define LIT (D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1)

static HRESULT failed;                  /* the first failure of a scene */
static void ok(HRESULT hr) { if (hr && !failed) failed = hr; }
static void rs(DWORD s, DWORD v) { ok(IDirect3DDevice7_SetRenderState(dev, (D3DRENDERSTATETYPE)s, v)); }
static void tss(DWORD st, DWORD s, DWORD v) { ok(IDirect3DDevice7_SetTextureStageState(dev, st, (D3DTEXTURESTAGESTATETYPE)s, v)); }

static void defaults(void)
{
    rs(D3DRENDERSTATE_CULLMODE, D3DCULL_NONE);
    rs(D3DRENDERSTATE_LIGHTING, FALSE);
    rs(D3DRENDERSTATE_ZENABLE, D3DZB_FALSE);
    rs(D3DRENDERSTATE_ZWRITEENABLE, TRUE);
    rs(D3DRENDERSTATE_ZFUNC, D3DCMP_LESSEQUAL);
    rs(D3DRENDERSTATE_ZBIAS, 0);
    rs(D3DRENDERSTATE_SHADEMODE, D3DSHADE_GOURAUD);
    rs(D3DRENDERSTATE_FILLMODE, D3DFILL_SOLID);
    rs(D3DRENDERSTATE_ALPHABLENDENABLE, FALSE);
    rs(D3DRENDERSTATE_SRCBLEND, D3DBLEND_ONE);
    rs(D3DRENDERSTATE_DESTBLEND, D3DBLEND_ZERO);
    rs(D3DRENDERSTATE_ALPHATESTENABLE, FALSE);
    rs(D3DRENDERSTATE_ALPHAREF, 0);
    rs(D3DRENDERSTATE_ALPHAFUNC, D3DCMP_ALWAYS);
    rs(D3DRENDERSTATE_COLORKEYENABLE, FALSE);
    rs(D3DRENDERSTATE_SPECULARENABLE, FALSE);
    rs(D3DRENDERSTATE_FOGENABLE, FALSE);
    rs(D3DRENDERSTATE_FOGTABLEMODE, D3DFOG_NONE);
    rs(D3DRENDERSTATE_FOGVERTEXMODE, D3DFOG_NONE);
    rs(D3DRENDERSTATE_DITHERENABLE, FALSE);
    rs(D3DRENDERSTATE_TEXTUREPERSPECTIVE, TRUE);
    rs(D3DRENDERSTATE_CLIPPING, TRUE);
    ok(IDirect3DDevice7_SetTexture(dev, 0, NULL));
    tss(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
    tss(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    tss(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    tss(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    tss(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    tss(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
    tss(0, D3DTSS_MAGFILTER, D3DTFG_POINT);
    tss(0, D3DTSS_MINFILTER, D3DTFN_POINT);
    tss(0, D3DTSS_MIPFILTER, D3DTFP_NONE);
    tss(0, D3DTSS_MIPMAPLODBIAS, 0);
    tss(0, D3DTSS_ADDRESS, D3DTADDRESS_WRAP);
    tss(0, D3DTSS_BORDERCOLOR, 0);
    tss(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    tss(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
}

static void tri(DWORD type, const struct tl *v, DWORD n)
{
    ok(IDirect3DDevice7_DrawPrimitive(dev, (D3DPRIMITIVETYPE)type, TL, (void *)v, n, 0));
}

static void quad(float x0, float y0, float x1, float y1, float z, DWORD c, float u, float v)
{
    struct tl q[4] = { { x0, y0, z, 1, c, 0xFF000000, 0, 0 }, { x1, y0, z, 1, c, 0xFF000000, u, 0 },
                       { x0, y1, z, 1, c, 0xFF000000, 0, v }, { x1, y1, z, 1, c, 0xFF000000, u, v } };
    tri(D3DPT_TRIANGLESTRIP, q, 4);
}

static void begin(void)
{
    failed = 0;
    defaults();
    ok(IDirect3DDevice7_Clear(dev, 0, NULL, D3DCLEAR_TARGET | (zb ? D3DCLEAR_ZBUFFER : 0), 0xFF204060, 1, 0));
    ok(IDirect3DDevice7_BeginScene(dev));
}

static void result(IDirectDrawSurface7 *s, const char *name)
{
    DDSURFACEDESC2 d = { 0 };
    d.dwSize = sizeof d;
    if (slow_card)
        Sleep(60);
    HRESULT hr = IDirectDrawSurface7_Lock(s, NULL, &d, DDLOCK_WAIT, NULL);
    if (hr) {
        SAY("%s: %08lx, lock %08lx", name, failed, hr);
        return;
    }
    DWORD bytes = d.ddpfPixelFormat.dwRGBBitCount / 8, sum = 0, at[8];
    DWORD mask = d.ddpfPixelFormat.dwRBitMask | d.ddpfPixelFormat.dwGBitMask | d.ddpfPixelFormat.dwBBitMask;
    for (DWORD y = 0; y < d.dwHeight; y++)
        for (DWORD x = 0; x < d.dwWidth; x++) {
            const BYTE *p = (BYTE *)d.lpSurface + (LONG)y * d.lPitch + x * bytes;
            DWORD v = (bytes == 2 ? *(WORD *)p : *(DWORD *)p) & mask;
            sum = (sum << 5 | sum >> 27) + v * 0x9E3779B1u;
            if (y % 32 == 16 && y < 128 && x % 128 == 64 && x < 256)
                at[y / 32 * 2 + x / 128] = v;
        }
    SAY("%s: %08lx sum %08lx, %lx %lx %lx %lx %lx %lx %lx %lx", name, failed, sum,
        at[0], at[1], at[2], at[3], at[4], at[5], at[6], at[7]);
    if (pixels)
        for (DWORD y = 0; y < d.dwHeight; y += 4) {
            int n = wsprintfA(line, "D3DPROBE: row %lu", y);
            for (DWORD x = 0; x < d.dwWidth; x += 4) {
                const BYTE *p = (BYTE *)d.lpSurface + (LONG)y * d.lPitch + x * bytes;
                n += wsprintfA(line + n, " %lx", (bytes == 2 ? *(WORD *)p : *(DWORD *)p) & mask);
            }
            note(line);
        }
    IDirectDrawSurface7_Unlock(s, NULL);
}

static void end(const char *name)
{
    ok(IDirect3DDevice7_EndScene(dev));
    result(rt, name);
}

static const struct tl big[3] = {
    { 10, 8, .5f, 1, 0xFFFF0000, 0xFF000000, 0, 0 }, { 246, 20, .5f, 1, 0xFF00FF00, 0xFF000000, 1, 0 },
    { 60, 120, .5f, 1, 0xFF0000FF, 0xFF000000, 0, 1 } };

static void plain_scenes(void)
{
    begin();
    end("clear");
    begin();
    D3DRECT r[2] = { { { 10 }, { 10 }, { 100 }, { 60 } }, { { 90 }, { 40 }, { 400 }, { 100 } } };
    ok(IDirect3DDevice7_Clear(dev, 2, r, D3DCLEAR_TARGET, 0xFFC08040, 1, 0));
    end("clear two");
    begin(); tri(D3DPT_TRIANGLELIST, big, 3); end("gouraud");
    begin(); rs(D3DRENDERSTATE_SHADEMODE, D3DSHADE_FLAT); tri(D3DPT_TRIANGLELIST, big, 3); end("flat");
    begin(); rs(D3DRENDERSTATE_DITHERENABLE, TRUE); tri(D3DPT_TRIANGLELIST, big, 3); end("dither");
    begin(); rs(D3DRENDERSTATE_CULLMODE, D3DCULL_CW); tri(D3DPT_TRIANGLELIST, big, 3); end("cull cw");
    begin(); rs(D3DRENDERSTATE_CULLMODE, D3DCULL_CCW); tri(D3DPT_TRIANGLELIST, big, 3); end("cull ccw");
    begin(); rs(D3DRENDERSTATE_FILLMODE, D3DFILL_WIREFRAME); tri(D3DPT_TRIANGLELIST, big, 3); end("wireframe");
    begin(); rs(D3DRENDERSTATE_FILLMODE, D3DFILL_POINT); tri(D3DPT_TRIANGLELIST, big, 3); end("fill points");
    struct tl f[8];
    for (int i = 0; i < 8; i++)
        f[i] = (struct tl){ 20.0f + 28 * i, i & 1 ? 110 : 20, .5f, 1, 0xFF000000 | 0x203010 * i, 0xFF000000, 0, 0 };
    begin(); tri(D3DPT_POINTLIST, f, 8); end("points");
    begin(); tri(D3DPT_LINELIST, f, 8); end("lines");
    begin(); tri(D3DPT_LINESTRIP, f, 8); end("line strip");
    begin(); tri(D3DPT_TRIANGLESTRIP, f, 8); end("strip");
    begin(); tri(D3DPT_TRIANGLEFAN, f, 8); end("fan");
    WORD ix[12] = { 0, 1, 2, 2, 1, 3, 4, 5, 6, 6, 5, 7 };
    static const D3DPRIMITIVETYPE types[] = { D3DPT_LINELIST, D3DPT_LINESTRIP, D3DPT_TRIANGLELIST, D3DPT_TRIANGLESTRIP, D3DPT_TRIANGLEFAN };
    static const char *const names[] = { "indexed lines", "indexed line strip", "indexed list", "indexed strip", "indexed fan" };
    for (int i = 0; i < 5; i++) {
        begin();
        ok(IDirect3DDevice7_DrawIndexedPrimitive(dev, types[i], TL, f, 8, ix, 12, 0));
        end(names[i]);
    }
    static const char *const funcs[] = { "", "never", "less", "equal", "lessequal", "greater", "notequal", "greaterequal", "always" };
    for (DWORD i = 1; zb && i <= 8; i++) {
        begin();
        rs(D3DRENDERSTATE_ZENABLE, D3DZB_TRUE);
        quad(16, 8, 240, 120, .5f, 0xFF808080, 1, 1);
        rs(D3DRENDERSTATE_ZFUNC, i);
        quad(32, 16, 96, 112, .25f, 0xFFFF0000, 1, 1);
        quad(100, 16, 150, 112, .5f, 0xFF00FF00, 1, 1);
        quad(156, 16, 220, 112, .75f, 0xFF0000FF, 1, 1);
        wsprintfA(line, "depth %s", funcs[i]);
        char name[32];
        lstrcpyA(name, line);
        end(name);
    }
    if (zb) {
        begin();
        rs(D3DRENDERSTATE_ZENABLE, D3DZB_TRUE);
        quad(16, 8, 240, 120, 1, 0xFF808080, 1, 1);
        quad(32, 16, 96, 112, .99f, 0xFFFF0000, 1, 1);
        rs(D3DRENDERSTATE_ZBIAS, 8);
        quad(100, 16, 220, 112, 1, 0xFF00FF00, 1, 1);
        end("depth far");
        /* z = 1: left out, or only behind? */
        begin();
        quad(16, 8, 96, 120, 1, 0xFF808080, 1, 1);
        rs(D3DRENDERSTATE_CLIPPING, FALSE);
        quad(100, 8, 150, 120, 1, 0xFF00FF00, 1, 1);
        rs(D3DRENDERSTATE_ZENABLE, D3DZB_TRUE);
        quad(160, 8, 220, 120, 1, 0xFF0000FF, 1, 1);
        end("far plane");
        begin();
        struct tl slope[3] = { big[0], big[1], big[2] };
        slope[0].z = slope[1].z = 1;
        tri(D3DPT_TRIANGLELIST, slope, 3);
        slope[0].x += 100; slope[1].x += 100; slope[2].x += 100;
        slope[2].z = 1.5f;
        tri(D3DPT_TRIANGLELIST, slope, 3);
        end("far slope");
        begin();
        struct lit deep[3] = { { -.9f, -.9f, 1, 0xFFFF0000, 0, 1 }, { 0, .9f, 1, 0xFF00FF00, 0, 0 }, { .9f, -.9f, 1, 0xFF0000FF, 1, 1 } };
        ok(IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLELIST, LIT, deep, 3, 0));
        end("far transformed");
        begin();
        rs(D3DRENDERSTATE_ZENABLE, D3DZB_TRUE);
        ok(IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLELIST, LIT, deep, 3, 0));
        end("far transformed, depth");
        begin();
        rs(D3DRENDERSTATE_ZENABLE, D3DZB_TRUE);
        slope[2].z = 1;
        tri(D3DPT_TRIANGLELIST, slope, 3);
        slope[0].z = .5f;
        slope[0].x -= 100; slope[1].x -= 100; slope[2].x -= 100;
        tri(D3DPT_TRIANGLELIST, slope, 3);
        end("far slope, depth");
    }
    static const BYTE blends[][2] = { { D3DBLEND_SRCALPHA, D3DBLEND_INVSRCALPHA }, { D3DBLEND_ONE, D3DBLEND_ONE },
        { D3DBLEND_SRCALPHA, D3DBLEND_ONE }, { D3DBLEND_ZERO, D3DBLEND_SRCCOLOR }, { D3DBLEND_DESTCOLOR, D3DBLEND_ZERO },
        { D3DBLEND_INVDESTCOLOR, D3DBLEND_ONE }, { D3DBLEND_BOTHSRCALPHA, D3DBLEND_ZERO }, { D3DBLEND_ZERO, D3DBLEND_ZERO } };
    for (int i = 0; i < 8; i++) {
        begin();
        rs(D3DRENDERSTATE_ALPHABLENDENABLE, TRUE);
        rs(D3DRENDERSTATE_SRCBLEND, blends[i][0]);
        rs(D3DRENDERSTATE_DESTBLEND, blends[i][1]);
        quad(16, 8, 140, 120, .5f, 0x80FF8020, 1, 1);
        quad(80, 8, 240, 120, .5f, 0x4020C0FF, 1, 1);
        char name[32];
        wsprintfA(name, "blend %d %d", blends[i][0], blends[i][1]);
        end(name);
    }
    begin();
    rs(D3DRENDERSTATE_SPECULARENABLE, TRUE);
    struct tl s[3] = { big[0], big[1], big[2] };
    s[0].s = 0xFF00FF00; s[1].s = 0xFFFF0000; s[2].s = 0xFF808080;
    tri(D3DPT_TRIANGLELIST, s, 3);
    end("specular");
    begin();
    rs(D3DRENDERSTATE_FOGENABLE, TRUE);
    rs(D3DRENDERSTATE_FOGCOLOR, 0xFFFFFFFF);
    s[0].s = 0xFF000000; s[1].s = 0; s[2].s = 0x80000000;
    tri(D3DPT_TRIANGLELIST, s, 3);
    end("vertex fog");
    /* outside the target, and past the card's coordinates */
    begin();
    struct tl out[3] = { { -500, -300, .5f, 1, 0xFFFF0000, 0xFF000000, 0, 0 }, { 700, 10, .5f, 1, 0xFF00FF00, 0xFF000000, 1, 0 },
                         { -20, 600, .5f, 1, 0xFF0000FF, 0xFF000000, 0, 1 } };
    tri(D3DPT_TRIANGLELIST, out, 3);
    end("outside");
}

static void geometry_scenes(void)
{
    static const struct lit v[6] = {
        { -.9f, -.9f, .5f, 0xFFFF0000, 0, 1 }, { 0, .9f, .2f, 0xFF00FF00, 0, 0 }, { .9f, -.9f, .8f, 0xFF0000FF, 1, 1 },
        { -2, 0, -.5f, 0xFFFFFF00, 0, 0 }, { 2, .3f, .5f, 0xFF00FFFF, 1, 0 }, { 0, -2, 1.5f, 0xFFFF00FF, 0, 1 } };
    D3DMATRIX id = { ._11 = 1, ._22 = 1, ._33 = 1, ._44 = 1 };
    IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_WORLD, &id);
    IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_VIEW, &id);
    IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_PROJECTION, &id);
    begin();
    ok(IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLELIST, LIT, (void *)v, 3, 0));
    end("transformed");
    begin();
    ok(IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLELIST, LIT, (void *)(v + 3), 3, 0));
    end("clipped");
    D3DVIEWPORT7 old, half = { 64, 32, 128, 64, 0, 1 };
    IDirect3DDevice7_GetViewport(dev, &old);
    begin();
    ok(IDirect3DDevice7_SetViewport(dev, &half));
    ok(IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLELIST, LIT, (void *)v, 6, 0));
    ok(IDirect3DDevice7_Clear(dev, 0, NULL, D3DCLEAR_ZBUFFER, 0, .5f, 0));
    end("viewport");
    IDirect3DDevice7_SetViewport(dev, &old);
}

static IDirect3DVertexBuffer7 *buffer(DWORD fvf, DWORD caps, DWORD n)
{
    D3DVERTEXBUFFERDESC d = { sizeof d, caps | (soft ? D3DVBCAPS_SYSTEMMEMORY : 0), fvf, n };
    IDirect3DVertexBuffer7 *b = NULL;
    ok(IDirect3D7_CreateVertexBuffer(d3d, &d, &b, 0));
    return b;
}

static void *locked(IDirect3DVertexBuffer7 *b)
{
    void *p = NULL;
    ok(IDirect3DVertexBuffer7_Lock(b, DDLOCK_WAIT, &p, NULL));
    return p;
}

/* ProcessVertices with vertices outside the clip volume: what the buffer
 * holds then, and what is drawn from it */
static void buffer_scenes(void)
{
    static const struct lit in[] = {
        { -1, -1, 2, 0xFFFF0000, 0, 0 }, { 0, 1.5f, 2, 0xFF00FF00, 1, 0 }, { 1, -1, 2, 0xFF0000FF, 0, 1 },
        { -4, 0, 2, 0xFFFF0000, 0, 0 }, { 0, 1, 2, 0xFF00FF00, 1, 0 }, { 5, -1, 3, 0xFF0000FF, 0, 1 },
        { -1, -1, -1, 0xFFFF0000, 0, 0 }, { 0, 1, 2, 0xFF00FF00, 1, 0 }, { 1, -1, 2, 0xFF0000FF, 0, 1 },
        { -1, -1, 90, 0xFFFF0000, 0, 0 }, { 0, 1, 2, 0xFF00FF00, 1, 0 }, { 1, -1, 0, 0xFF0000FF, 0, 1 },
    };
    enum { N = sizeof in / sizeof *in };
    static const struct { const char *name; DWORD caps, op; } ways[] = {
        { "transform", 0, D3DVOP_TRANSFORM }, { "clip", 0, D3DVOP_TRANSFORM | D3DVOP_CLIP },
        { "no clip buffer", D3DVBCAPS_DONOTCLIP, D3DVOP_TRANSFORM },
        /* D3DVOP_CLIP into a no clip buffer crashes SE */
    };
    static WORD idx[] = { 9, 10, 11, 3, 4, 5 };
    D3DMATRIX p = { 0 }, old;
    p._11 = 1; p._22 = 2; p._33 = 1.02f; p._34 = 1; p._43 = -1.02f;
    ok(IDirect3DDevice7_GetTransform(dev, D3DTRANSFORMSTATE_PROJECTION, &old));
    ok(IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_PROJECTION, &p));
    for (int k = 0; k < N; k += 3) {
        begin();
        ok(IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLELIST, LIT, (void *)&in[k], 3, 0));
        end(k == 0 ? "plain inside" : k == 3 ? "plain side" : k == 6 ? "plain behind" : "plain near");
    }
    for (int w = 0; w < 3; w++) {
        failed = 0;
        IDirect3DVertexBuffer7 *src = buffer(LIT, 0, N), *dst = buffer(TL, ways[w].caps, N);
        struct lit *a = src ? locked(src) : NULL;
        if (!a || !dst) {
            SAY("buffer %s: %08lx", ways[w].name, failed);
            continue;
        }
        for (int i = 0; i < N; i++)
            a[i] = in[i];
        ok(IDirect3DVertexBuffer7_Unlock(src));
        begin();
        HRESULT hr = IDirect3DVertexBuffer7_ProcessVertices(dst, ways[w].op, 0, N, src, 0, dev, 0);
        SAY("process %s: %08lx", ways[w].name, hr);
        struct tl *v = locked(dst);
        for (int i = 0; v && i < N; i++)
            SAY("%s %d: %d %d %d %d %08lx %08lx %d %d", ways[w].name, i, (int)(v[i].x * 16), (int)(v[i].y * 16),
                (int)(v[i].z * 1024), (int)(v[i].rhw * 1024), v[i].c, v[i].s, (int)(v[i].u * 16), (int)(v[i].v * 16));
        ok(IDirect3DVertexBuffer7_Unlock(dst));
        if (ways[w].caps) {             /* BASE crashes SE on wild vertices */
            end("buffer not drawn");
            IDirect3DVertexBuffer7_Release(src);
            IDirect3DVertexBuffer7_Release(dst);
            continue;
        }
        ok(IDirect3DDevice7_DrawPrimitiveVB(dev, D3DPT_TRIANGLELIST, dst, 0, 3, 0));
        end("buffer inside");
        for (int k = 3; k < N; k += 3) {
            begin();
            ok(IDirect3DDevice7_DrawPrimitiveVB(dev, D3DPT_TRIANGLELIST, dst, k, 3, 0));
            end(k == 3 ? "buffer side" : k == 6 ? "buffer behind" : "buffer near");
        }
        begin();
        ok(IDirect3DDevice7_DrawIndexedPrimitiveVB(dev, D3DPT_TRIANGLELIST, dst, 0, N, idx, 6, 0));
        end("buffer indexed");
        begin();
        ok(IDirect3DDevice7_DrawIndexedPrimitiveVB(dev, D3DPT_TRIANGLELIST, dst, 0, N, idx, 6, D3DDP_DONOTCLIP));
        end("buffer indexed, no clip");
        /* the same places of the buffer written by the program */
        v = locked(dst);
        for (int i = 0; v && i < 3; i++)
            v[3 + i] = big[i];
        ok(IDirect3DVertexBuffer7_Unlock(dst));
        begin();
        ok(IDirect3DDevice7_DrawPrimitiveVB(dev, D3DPT_TRIANGLELIST, dst, 3, 3, 0));
        end("buffer written");
        v = locked(dst);
        if (v) {
            v[3].x = -200;
            v[4].x = 700;
        }
        ok(IDirect3DVertexBuffer7_Unlock(dst));
        begin();
        ok(IDirect3DDevice7_DrawPrimitiveVB(dev, D3DPT_TRIANGLELIST, dst, 3, 3, 0));
        end("buffer written outside");
        struct tl out[3] = { big[0], big[1], big[2] };
        out[0].x = -200;
        out[1].x = 700;
        begin(); tri(D3DPT_TRIANGLELIST, out, 3); end("the same without a buffer");
        begin();
        ok(IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLELIST, TL, out, 3, D3DDP_DONOTCLIP));
        end("the same, no clip");
        /* over vertices that ProcessVertices found inside */
        WORD inside[3] = { 0, 2, 7 };
        v = locked(dst);
        for (int i = 0; v && i < 3; i++)
            v[inside[i]] = out[i];
        ok(IDirect3DVertexBuffer7_Unlock(dst));
        begin();
        ok(IDirect3DDevice7_DrawIndexedPrimitiveVB(dev, D3DPT_TRIANGLELIST, dst, 0, N, inside, 3, 0));
        end("buffer written, inside ones");
        begin();
        ok(IDirect3DDevice7_DrawIndexedPrimitiveVB(dev, D3DPT_TRIANGLELIST, dst, 0, N, inside, 3, D3DDP_DONOTCLIP));
        end("buffer written, inside ones, no clip");
        /* a buffer mostly of rubbish, one triangle in use */
        struct tl junk[64];
        for (int i = 0; i < 64; i++)
            junk[i] = (struct tl){ -900, 3000, 5, i & 1 ? 0 : -1, 0, 0, 0, 0 };
        junk[20] = big[0]; junk[25] = big[1]; junk[30] = big[2];
        junk[20].x = -100;
        WORD few[3] = { 20, 25, 30 };
        begin();
        ok(IDirect3DDevice7_DrawIndexedPrimitive(dev, D3DPT_TRIANGLELIST, TL, junk, 64, few, 3, 0));
        end("indexed, rubbish between");
        IDirect3DVertexBuffer7_Release(src);
        IDirect3DVertexBuffer7_Release(dst);
    }
    ok(IDirect3DDevice7_SetTransform(dev, D3DTRANSFORMSTATE_PROJECTION, &old));
}

/* Does the device list this format? Savage4's driver crashes Windows 98 SE
 * when it draws with one that it does not list. */
static HRESULT WINAPI on_listed(DDPIXELFORMAT *p, void *ctx)
{
    int *f = ctx;
    if (*f < NFORMATS && p->dwFlags == formats[*f].flags && p->dwRGBBitCount == formats[*f].bits &&
        (*f == FPAL8 || (p->dwRBitMask == formats[*f].r && p->dwGBitMask == formats[*f].g &&
                         p->dwRGBAlphaBitMask == formats[*f].a)))
        *f = NFORMATS;
    return D3DENUMRET_OK;
}

static int listed(int f)
{
    IDirect3DDevice7_EnumTextureFormats(dev, on_listed, &f);
    return f == NFORMATS;
}

static void texture_scenes(void)
{
    char name[64];
    IDirectDrawSurface7 *t;
    for (int f = 0; f < NFORMATS; f++)
        for (int m = 0; m < NMEMORIES; m++) {
            if (soft ? m != SYSTEM : m == SYSTEM && !system_textures)
                continue;
            DDSURFACEDESC2 d = { 0 };
            d.dwSize = sizeof d;
            HRESULT hr = texture(f, m, 32, 32, 1, &t);
            if (!hr)
                IDirectDrawSurface7_GetSurfaceDesc(t, &d);
            wsprintfA(name, "texture %s %s", formats[f].name, memories[m].name);
            SAY("%s: made %08lx caps %lx pitch %ld", name, hr, d.ddsCaps.dwCaps, d.lPitch);
            if (!hr && !soft && !system_textures && m != MANAGED && (d.ddsCaps.dwCaps & DDSCAPS_SYSTEMMEMORY)) {
                IDirectDrawSurface7_Release(t);
                continue;
            }
            if (hr)
                continue;
            if (!soft && !listed(f)) {
                SAY("%s: not listed", name);
                IDirectDrawSurface7_Release(t);
                continue;
            }
            begin();
            ok(IDirect3DDevice7_SetTexture(dev, 0, t));
            quad(16, 8, 240, 120, .5f, 0xFFFFFFFF, 1, 1);
            DWORD passes = 0;
            HRESULT valid = IDirect3DDevice7_ValidateDevice(dev, &passes);
            ok(IDirect3DDevice7_EndScene(dev));
            wsprintfA(name + lstrlenA(name), " (%08lx %lu)", valid, passes);
            result(rt, name);
            IDirect3DDevice7_SetTexture(dev, 0, NULL);
            IDirectDrawSurface7_Release(t);
        }
    if (texture(F1555, soft ? SYSTEM : LOCAL, 32, 32, 1, &t))
        return;
#define TEXTURED(NAME, U, C, ...) do { begin(); ok(IDirect3DDevice7_SetTexture(dev, 0, t)); __VA_ARGS__; \
        quad(16, 8, 240, 120, .5f, C, U, U); end(NAME); } while (0)
    TEXTURED("linear", 1, 0xFFFFFFFF, tss(0, D3DTSS_MAGFILTER, D3DTFG_LINEAR); tss(0, D3DTSS_MINFILTER, D3DTFN_LINEAR));
    static const char *const adr[] = { "", "wrap", "mirror", "clamp", "border" };
    for (DWORD i = 1; i <= 4; i++) {
        wsprintfA(name, "address %s", adr[i]);
        TEXTURED(name, 3, 0xFFFFFFFF, tss(0, D3DTSS_ADDRESS, i));
    }
    TEXTURED("modulate", 1, 0xFF40C080, (void)0);
    TEXTURED("select diffuse", 1, 0xFF40C080, tss(0, D3DTSS_COLOROP, D3DTOP_SELECTARG2));
    TEXTURED("select texture", 1, 0xFF40C080, tss(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1));
    TEXTURED("modulate2x", 1, 0xFF40C080, tss(0, D3DTSS_COLOROP, D3DTOP_MODULATE2X));
    TEXTURED("add", 1, 0xFF40C080, tss(0, D3DTSS_COLOROP, D3DTOP_ADD));
    TEXTURED("stage off", 1, 0xFF40C080, tss(0, D3DTSS_COLOROP, D3DTOP_DISABLE));
    TEXTURED("blend texture alpha", 1, 0xFF40C080, tss(0, D3DTSS_COLOROP, D3DTOP_BLENDTEXTUREALPHA));
    TEXTURED("alpha test", 1, 0xFFFFFFFF, rs(D3DRENDERSTATE_ALPHATESTENABLE, TRUE); rs(D3DRENDERSTATE_ALPHAREF, 128);
             rs(D3DRENDERSTATE_ALPHAFUNC, D3DCMP_GREATEREQUAL));
    TEXTURED("alpha blend", 1, 0xFFFFFFFF, rs(D3DRENDERSTATE_ALPHABLENDENABLE, TRUE);
             rs(D3DRENDERSTATE_SRCBLEND, D3DBLEND_SRCALPHA); rs(D3DRENDERSTATE_DESTBLEND, D3DBLEND_INVSRCALPHA));
    TEXTURED("alpha modulate", 1, 0x80FFFFFF, tss(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
             rs(D3DRENDERSTATE_ALPHABLENDENABLE, TRUE);
             rs(D3DRENDERSTATE_SRCBLEND, D3DBLEND_SRCALPHA); rs(D3DRENDERSTATE_DESTBLEND, D3DBLEND_INVSRCALPHA));
    /* pairs of operations; an execute-buffer driver knows only the blends
     * of DirectX 5. The first quad shows what a pair is after. */
    static const BYTE colour_ops[] = { D3DTOP_SELECTARG1, D3DTOP_SELECTARG2, D3DTOP_MODULATE, D3DTOP_ADD, D3DTOP_BLENDTEXTUREALPHA };
    for (DWORD i = 0; i < 5; i++)
        for (DWORD a = D3DTOP_DISABLE; a <= D3DTOP_MODULATE; a++) {
            begin();
            ok(IDirect3DDevice7_SetTexture(dev, 0, t));
            tss(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
            rs(D3DRENDERSTATE_ALPHABLENDENABLE, TRUE);
            rs(D3DRENDERSTATE_SRCBLEND, D3DBLEND_SRCALPHA);
            rs(D3DRENDERSTATE_DESTBLEND, D3DBLEND_INVSRCALPHA);
            quad(16, 8, 100, 120, .5f, 0x8040C080, 1, 1);
            tss(0, D3DTSS_COLOROP, colour_ops[i]);
            tss(0, D3DTSS_ALPHAOP, a);
            quad(120, 8, 240, 120, .5f, 0x8040C080, 1, 1);
            DWORD passes = 0x55;
            HRESULT valid = IDirect3DDevice7_ValidateDevice(dev, &passes);
            wsprintfA(name, "ops %d %lu (%08lx %lu)", colour_ops[i], a, valid, passes);
            end(name);
        }
    begin();
    ok(IDirect3DDevice7_SetTexture(dev, 0, t));
    struct tl far_[4] = { { 16, 8, .5f, 1, ~0u, 0xFF000000, 0, 0 }, { 240, 8, .9f, .2f, ~0u, 0xFF000000, 1, 0 },
                          { 16, 120, .5f, 1, ~0u, 0xFF000000, 0, 1 }, { 240, 120, .9f, .2f, ~0u, 0xFF000000, 1, 1 } };
    tri(D3DPT_TRIANGLESTRIP, far_, 4);
    end("perspective");
    /* new pixels in a texture that is in use */
    begin();
    ok(IDirect3DDevice7_SetTexture(dev, 0, t));
    quad(16, 8, 120, 120, .5f, ~0u, 1, 1);
    paint(t, F1555, 3);
    quad(130, 8, 240, 120, .5f, ~0u, 1, 1);
    end("repainted");
    /* flat vertices without a colour or coordinates */
    begin();
    struct { float x, y, z, rhw; } bare[3] = { { 10, 8, .5f, 1 }, { 246, 20, .5f, 1 }, { 60, 120, .5f, 1 } };
    ok(IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLELIST, D3DFVF_XYZRHW, bare, 3, 0));
    end("bare");
    begin();
    struct { float x, y, z, rhw, u, v; } unlit[3] = { { 10, 8, .5f, 1, 0, 0 }, { 246, 20, .5f, 1, 1, 0 }, { 60, 120, .5f, 1, 0, 1 } };
    ok(IDirect3DDevice7_SetTexture(dev, 0, t));
    ok(IDirect3DDevice7_DrawPrimitive(dev, D3DPT_TRIANGLELIST, D3DFVF_XYZRHW | D3DFVF_TEX1, unlit, 3, 0));
    end("coordinates only");
    IDirect3DDevice7_SetTexture(dev, 0, NULL);
    IDirectDrawSurface7_Release(t);
    /* a colour key */
    if (!texture(F565, soft ? SYSTEM : LOCAL, 32, 32, 1, &t)) {
        DDCOLORKEY k = { 0x1F, 0x1F };
        failed = IDirectDrawSurface7_SetColorKey(t, DDCKEY_SRCBLT, &k);
        SAY("colour key: %08lx", failed);
        TEXTURED("keyed", 1, 0xFFFFFFFF, rs(D3DRENDERSTATE_COLORKEYENABLE, TRUE));
        IDirect3DDevice7_SetTexture(dev, 0, NULL);
        IDirectDrawSurface7_Release(t);
    }
    for (int m = soft ? SYSTEM : LOCAL; m < NMEMORIES; m++) {
        if (m == SYSTEM && !soft && !system_textures)
            continue;
        HRESULT hr = texture(F565, m, 64, 64, 4, &t);
        SAY("mipmaps %s: %08lx", memories[m].name, hr);
        if (hr)
            continue;
        for (DWORD i = 1; i <= 3; i++) {
            wsprintfA(name, "mipmaps %s filter %lu", memories[m].name, i);
            TEXTURED(name, 16, 0xFFFFFFFF, tss(0, D3DTSS_MIPFILTER, i));
        }
        IDirect3DDevice7_SetTexture(dev, 0, NULL);
        IDirectDrawSurface7_Release(t);
    }
    /* sizes at and past the limits */
    static const WORD sizes[][2] = { { 1, 1 }, { 2, 2 }, { 4, 4 }, { 8, 8 }, { 256, 32 }, { 1024, 8 }, { 1024, 1024 }, { 2048, 8 }, { 48, 32 } };
    for (int i = 0; i < 9; i++) {
        HRESULT hr = texture(F565, soft ? SYSTEM : LOCAL, sizes[i][0], sizes[i][1], 1, &t);
        SAY("size %dx%d: %08lx", sizes[i][0], sizes[i][1], hr);
        if (hr)
            continue;
        wsprintfA(name, "size %dx%d", sizes[i][0], sizes[i][1]);
        TEXTURED(name, 1, 0xFFFFFFFF, (void)0);
        IDirect3DDevice7_SetTexture(dev, 0, NULL);
        IDirectDrawSurface7_Release(t);
    }
}

/* every colour operation and many second stages: ValidateDevice's answer */
static void validate(void)
{
    IDirectDrawSurface7 *t;
    if (texture(F565, soft ? SYSTEM : LOCAL, 32, 32, 1, &t))
        return;
    failed = 0;
    for (DWORD st = 0; st < (one_stage ? 1 : 2); st++)
        for (DWORD op = D3DTOP_DISABLE; op <= D3DTOP_DOTPRODUCT3; op++) {
            defaults();
            IDirect3DDevice7_SetTexture(dev, 0, t);
            IDirect3DDevice7_SetTexture(dev, 1, st ? t : NULL);
            IDirect3DDevice7_SetTextureStageState(dev, st, D3DTSS_COLOROP, op);
            IDirect3DDevice7_SetTextureStageState(dev, st, D3DTSS_COLORARG2, st ? D3DTA_CURRENT : D3DTA_DIFFUSE);
            DWORD passes = 0x55;
            HRESULT hr = IDirect3DDevice7_ValidateDevice(dev, &passes);
            SAY("validate stage %lu op %lu: %08lx, %lu passes", st, op, hr, passes);
        }
    IDirect3DDevice7_SetTexture(dev, 0, NULL);
    IDirect3DDevice7_SetTexture(dev, 1, NULL);
    defaults();
    IDirectDrawSurface7_Release(t);
}

/* which targets make a device, and changing the target */
static void targets(void)
{
    static const struct { const char *name; DWORD caps, bits; } t[] = {
        { "local", DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM, 0 }, { "nonlocal", DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM, 0 },
        { "system", DDSCAPS_SYSTEMMEMORY, 0 }, { "any", 0, 0 },
        { "local 16", DDSCAPS_VIDEOMEMORY, 16 }, { "local 32", DDSCAPS_VIDEOMEMORY, 32 },
    };
    for (int i = 0; i < 6; i++) {
        IDirectDrawSurface7 *s, *depth = NULL;
        IDirect3DDevice7 *own = NULL;
        if ((t[i].caps & DDSCAPS_NONLOCALVIDMEM) && !system_textures)
            continue;
        HRESULT hr = target(W, H, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | t[i].caps, t[i].bits, &s);
        if (hr) {
            SAY("target %s: %08lx", t[i].name, hr);
            continue;
        }
        HRESULT made = IDirect3D7_CreateDevice(d3d, &IID_IDirect3DHALDevice, s, &own);
        if (own)
            IDirect3DDevice7_Release(own);
        SAY("target %s: device %08lx", t[i].name, made);
        for (int m = 0; m < 2 && !made; m++) {
            HRESULT z = target(W, H, DDSCAPS_ZBUFFER | (m ? DDSCAPS_SYSTEMMEMORY : DDSCAPS_VIDEOMEMORY), 0, &depth);
            HRESULT at = z ? z : IDirectDrawSurface7_AddAttachedSurface(s, depth);
            own = NULL;
            HRESULT with = at ? at : IDirect3D7_CreateDevice(d3d, &IID_IDirect3DHALDevice, s, &own);
            if (own)
                IDirect3DDevice7_Release(own);
            SAY("target %s, depth in %s memory: %08lx %08lx %08lx", t[i].name, m ? "system" : "video", z, at, with);
            if (!at)
                IDirectDrawSurface7_DeleteAttachedSurface(s, 0, depth);
            if (depth)
                IDirectDrawSurface7_Release(depth);
        }
        if (dev && !made) {
            begin();
            ok(IDirect3DDevice7_EndScene(dev));
            HRESULT set = IDirect3DDevice7_SetRenderTarget(dev, s, 0);
            SAY("SetRenderTarget %s: %08lx", t[i].name, set);
            if (!set) {
                ok(IDirect3DDevice7_BeginScene(dev));
                ok(IDirect3DDevice7_Clear(dev, 0, NULL, D3DCLEAR_TARGET, 0xFF602010, 1, 0));
                tri(D3DPT_TRIANGLELIST, big, 3);
                ok(IDirect3DDevice7_EndScene(dev));
                result(s, "other target");
                failed = IDirect3DDevice7_SetRenderTarget(dev, rt, 0);
                result(rt, "first target");
            }
        }
        IDirectDrawSurface7_Release(s);
    }
}

/* a full-screen chain with a depth buffer, as games have */
static void chain(void)
{
    DDSURFACEDESC2 d = { 0 };
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX | DDSCAPS_3DDEVICE;
    d.dwBackBufferCount = 1;
    IDirectDrawSurface7 *front, *back, *depth = NULL, *t = NULL, *home = rt;
    HRESULT hr = IDirectDraw7_CreateSurface(dd, &d, &front, NULL);
    SAY("chain: %08lx", hr);
    if (hr)
        return;
    DDSCAPS2 c = { DDSCAPS_BACKBUFFER };
    IDirectDrawSurface7_GetAttachedSurface(front, &c, &back);
    if (!target(640, 480, DDSCAPS_ZBUFFER | DDSCAPS_VIDEOMEMORY, 0, &depth))
        SAY("chain depth: %08lx", IDirectDrawSurface7_AddAttachedSurface(back, depth));
    IDirect3DDevice7 *keep = dev;
    dev = NULL;
    SAY("chain device: %08lx", IDirect3D7_CreateDevice(d3d, &IID_IDirect3DHALDevice, back, &dev));
    if (dev) {
        texture(F565, MANAGED, 64, 64, 1, &t);
        rt = back;
        for (int i = 0; i < 3; i++) {
            begin();
            rs(D3DRENDERSTATE_ZENABLE, D3DZB_TRUE);
            if (t)
                ok(IDirect3DDevice7_SetTexture(dev, 0, t));
            quad(16, 8, 500, 400, .5f, 0xFFFFFFFF, 2, 2);
            quad(100.0f + 40 * i, 100, 300, 460, .4f, 0xFF40FF40, 1, 1);
            end("back buffer");
            SAY("flip: %08lx", IDirectDrawSurface7_Flip(front, NULL, DDFLIP_WAIT));
            result(front, "front buffer");
        }
        rt = home;
        IDirect3DDevice7_Release(dev);
        if (t)
            IDirectDrawSurface7_Release(t);
    }
    dev = keep;
    IDirectDrawSurface7_Release(back);
    IDirectDrawSurface7_Release(front);
    if (depth)
        IDirectDrawSurface7_Release(depth);
}

/* the way DirectX 5 and 6 programs go: a texture handle and Load */
static void old_ways(void)
{
    IDirectDraw *d1;
    IDirect3D2 *d2;
    IDirectDrawSurface *s, *v, *m;
    IDirect3DDevice2 *own;
    if (IDirectDraw7_QueryInterface(dd, &IID_IDirectDraw, (void **)&d1))
        return;
    HRESULT hr = IDirectDraw_QueryInterface(d1, &IID_IDirect3D2, (void **)&d2);
    if (hr) {                           /* from an object of the old kind alone */
        IDirectDraw_Release(d1);
        if (DirectDrawCreate(NULL, &d1, NULL))
            return;
        IDirectDraw_SetCooperativeLevel(d1, win, DDSCL_NORMAL);
        hr = IDirectDraw_QueryInterface(d1, &IID_IDirect3D2, (void **)&d2);
    }
    SAY("Direct3D 2: %08lx", hr);
    if (hr) {
        IDirectDraw_Release(d1);
        return;
    }
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    d.dwWidth = W;
    d.dwHeight = H;
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | DDSCAPS_VIDEOMEMORY;
    hr = IDirectDraw_CreateSurface(d1, &d, &s, NULL);
    SAY("old target: %08lx", hr);
    if (!hr) {
        hr = IDirect3D2_CreateDevice(d2, &IID_IDirect3DHALDevice, s, &own);
        SAY("old device: %08lx", hr);
        if (!hr) {
            IDirect3DViewport2 *vp;
            D3DVIEWPORT2 p = { sizeof p, 0, 0, W, H, -1, 1, 2, 2, 0, 1 };
            IDirect3D2_CreateViewport(d2, &vp, NULL);
            IDirect3DDevice2_AddViewport(own, vp);
            IDirect3DViewport2_SetViewport2(vp, &p);
            IDirect3DDevice2_SetCurrentViewport(own, vp);
            d.dwFlags |= DDSD_PIXELFORMAT;
            d.dwWidth = d.dwHeight = 32;
            d.ddpfPixelFormat = (DDPIXELFORMAT){ sizeof(DDPIXELFORMAT), DDPF_RGB, 0, { 16 } };
            d.ddpfPixelFormat.dwRBitMask = 0xF800;
            d.ddpfPixelFormat.dwGBitMask = 0x7E0;
            d.ddpfPixelFormat.dwBBitMask = 0x1F;
            d.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_SYSTEMMEMORY;
            HRESULT a = IDirectDraw_CreateSurface(d1, &d, &m, NULL);
            d.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_VIDEOMEMORY | DDSCAPS_ALLOCONLOAD;
            HRESULT b = IDirectDraw_CreateSurface(d1, &d, &v, NULL);
            SAY("old textures: %08lx %08lx", a, b);
            if (!a && !b) {
                IDirectDrawSurface7 *m7;
                if (!IDirectDrawSurface_QueryInterface(m, &IID_IDirectDrawSurface7, (void **)&m7)) {
                    paint(m7, F565, 0);
                    IDirectDrawSurface7_Release(m7);
                }
                IDirect3DTexture2 *tm, *tv;
                D3DTEXTUREHANDLE h = 0;
                IDirectDrawSurface_QueryInterface(m, &IID_IDirect3DTexture2, (void **)&tm);
                IDirectDrawSurface_QueryInterface(v, &IID_IDirect3DTexture2, (void **)&tv);
                HRESULT l = IDirect3DTexture2_Load(tv, tm);
                HRESULT g = IDirect3DTexture2_GetHandle(tv, own, &h);
                SAY("Load %08lx GetHandle %08lx", l, g);
                failed = 0;
                D3DRECT r = { { 0 }, { 0 }, { W }, { H } };
                ok(IDirect3DViewport2_Clear(vp, 1, &r, D3DCLEAR_TARGET));
                ok(IDirect3DDevice2_BeginScene(own));
                ok(IDirect3DDevice2_SetRenderState(own, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE));
                ok(IDirect3DDevice2_SetRenderState(own, D3DRENDERSTATE_TEXTUREHANDLE, h));
                static const D3DTEXTUREBLEND modes[] = { D3DTBLEND_DECAL, D3DTBLEND_MODULATE, D3DTBLEND_MODULATEALPHA, D3DTBLEND_COPY, D3DTBLEND_ADD };
                struct tl q[4] = { { 0, 8, .5f, 1, 0xFF80C040, 0xFF000000, 0, 0 }, { 0, 8, .5f, 1, 0xFF80C040, 0xFF000000, 1, 0 },
                                   { 0, 120, .5f, 1, 0xFF80C040, 0xFF000000, 0, 1 }, { 0, 120, .5f, 1, 0xFF80C040, 0xFF000000, 1, 1 } };
                for (int i = 0; i < 5; i++) {
                    q[0].x = q[2].x = 6.0f + 50 * i;
                    q[1].x = q[3].x = 52.0f + 50 * i;
                    ok(IDirect3DDevice2_SetRenderState(own, D3DRENDERSTATE_TEXTUREMAPBLEND, modes[i]));
                    ok(IDirect3DDevice2_DrawPrimitive(own, D3DPT_TRIANGLESTRIP, D3DVT_TLVERTEX, q, 4, 0));
                }
                ok(IDirect3DDevice2_EndScene(own));
                IDirectDrawSurface7 *s7;
                if (!IDirectDrawSurface_QueryInterface(s, &IID_IDirectDrawSurface7, (void **)&s7)) {
                    result(s7, "old scene");
                    IDirectDrawSurface7_Release(s7);
                }
                IDirect3DDevice2_SetRenderState(own, D3DRENDERSTATE_TEXTUREHANDLE, 0);
                IDirect3DTexture2_Release(tm);
                IDirect3DTexture2_Release(tv);
            }
            if (!a) IDirectDrawSurface_Release(m);
            if (!b) IDirectDrawSurface_Release(v);
            IDirect3DDevice2_DeleteViewport(own, vp);
            IDirect3DViewport2_Release(vp);
            IDirect3DDevice2_Release(own);
        }
        IDirectDrawSurface_Release(s);
    }
    IDirect3D2_Release(d2);
    IDirectDraw_Release(d1);
}

/* The filters of DirectX 5 (render states) beside those of DirectX 6
 * (stage states), on one IDirect3DDevice3: equal sums are equal filters. */
static void old_filters(void)
{
    IDirectDraw *d1;
    IDirectDraw4 *d4;
    IDirect3D3 *d3;
    IDirectDrawSurface4 *s, *t;
    IDirect3DDevice3 *own;
    if (DirectDrawCreate(NULL, &d1, NULL))
        return;
    IDirectDraw_SetCooperativeLevel(d1, win, DDSCL_NORMAL);
    IDirectDraw_QueryInterface(d1, &IID_IDirectDraw4, (void **)&d4);
    IDirectDraw_QueryInterface(d1, &IID_IDirect3D3, (void **)&d3);
    DDSURFACEDESC2 d = { sizeof d, DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT };
    d.dwWidth = W;
    d.dwHeight = H;
    DWORD memory = soft ? DDSCAPS_SYSTEMMEMORY : DDSCAPS_VIDEOMEMORY;
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | memory;
    HRESULT hr = IDirectDraw4_CreateSurface(d4, &d, &s, NULL);
    if (!hr) {
        hr = IDirect3D3_CreateDevice(d3, soft ? &IID_IDirect3DRGBDevice : &IID_IDirect3DHALDevice, s, &own, NULL);
        d.dwFlags |= DDSD_PIXELFORMAT | DDSD_MIPMAPCOUNT;
        d.dwWidth = d.dwHeight = 64;
        d.dwMipMapCount = 4;
        d.ddpfPixelFormat = (DDPIXELFORMAT){ sizeof(DDPIXELFORMAT), DDPF_RGB, 0, { 16 } };
        d.ddpfPixelFormat.dwRBitMask = 0xF800;
        d.ddpfPixelFormat.dwGBitMask = 0x7E0;
        d.ddpfPixelFormat.dwBBitMask = 0x1F;
        d.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_COMPLEX | DDSCAPS_MIPMAP | memory;
        HRESULT made = IDirectDraw4_CreateSurface(d4, &d, &t, NULL);
        SAY("filters: device %08lx texture %08lx", hr, made);
        if (!hr && !made) {
            IDirectDrawSurface4 *level = t;
            IDirectDrawSurface4_AddRef(level);
            for (int l = 0; l < 4; l++) {
                IDirectDrawSurface7 *s7;
                IDirectDrawSurface4 *next = NULL;
                IDirectDrawSurface4_QueryInterface(level, &IID_IDirectDrawSurface7, (void **)&s7);
                paint(s7, F565, l);
                IDirectDrawSurface7_Release(s7);
                DDSCAPS2 mip = { DDSCAPS_TEXTURE | DDSCAPS_MIPMAP, 0, 0, { 0 } };
                IDirectDrawSurface4_GetAttachedSurface(level, &mip, &next);
                IDirectDrawSurface4_Release(level);
                level = next;
            }
            IDirect3DTexture2 *tex;
            IDirectDrawSurface4_QueryInterface(t, &IID_IDirect3DTexture2, (void **)&tex);
            IDirect3DViewport3 *vp;
            D3DVIEWPORT2 p = { sizeof p, 0, 0, W, H, -1, 1, 2, 2, 0, 1 };
            IDirect3D3_CreateViewport(d3, &vp, NULL);
            IDirect3DDevice3_AddViewport(own, vp);
            IDirect3DViewport3_SetViewport2(vp, &p);
            IDirect3DDevice3_SetCurrentViewport(own, vp);
            for (int i = 0; i < 12; i++) {
                failed = 0;
                D3DRECT r = { { 0 }, { 0 }, { W }, { H } };
                ok(IDirect3DViewport3_Clear2(vp, 1, &r, D3DCLEAR_TARGET, 0xFF204060, 1, 0));
                ok(IDirect3DDevice3_BeginScene(own));
                ok(IDirect3DDevice3_SetRenderState(own, D3DRENDERSTATE_CULLMODE, D3DCULL_NONE));
                ok(IDirect3DDevice3_SetTexture(own, 0, tex));
                char name[48];
                if (i < 6) {
                    ok(IDirect3DDevice3_SetRenderState(own, D3DRENDERSTATE_TEXTUREMIN, (DWORD)i + 1));
                    wsprintfA(name, "old filter %d", i + 1);
                } else {
                    int mn = (i - 6) / 3 + 1, mp = (i - 6) % 3 + 1;
                    ok(IDirect3DDevice3_SetTextureStageState(own, 0, D3DTSS_MINFILTER, (DWORD)mn));
                    ok(IDirect3DDevice3_SetTextureStageState(own, 0, D3DTSS_MIPFILTER, (DWORD)mp));
                    wsprintfA(name, "stage filter %d %d", mn, mp);
                }
                struct tl q[4] = { { 6, 8, .5f, 1, ~0u, 0xFF000000, 0, 0 }, { 246, 8, .9f, .3f, ~0u, 0xFF000000, 7, 0 },
                                   { 6, 120, .5f, 1, ~0u, 0xFF000000, 0, 5 }, { 246, 120, .9f, .3f, ~0u, 0xFF000000, 7, 5 } };
                ok(IDirect3DDevice3_DrawPrimitive(own, D3DPT_TRIANGLESTRIP, TL, q, 4, 0));
                ok(IDirect3DDevice3_EndScene(own));
                IDirectDrawSurface7 *s7;
                if (!IDirectDrawSurface4_QueryInterface(s, &IID_IDirectDrawSurface7, (void **)&s7)) {
                    result(s7, name);
                    IDirectDrawSurface7_Release(s7);
                }
            }
            IDirect3DDevice3_SetTexture(own, 0, NULL);
            IDirect3DTexture2_Release(tex);
            IDirect3DDevice3_DeleteViewport(own, vp);
            IDirect3DViewport3_Release(vp);
        }
        if (!made)
            IDirectDrawSurface4_Release(t);
        if (!hr)
            IDirect3DDevice3_Release(own);
        IDirectDrawSurface4_Release(s);
    }
    IDirect3D3_Release(d3);
    IDirectDraw4_Release(d4);
    IDirectDraw_Release(d1);
}

void __stdcall start(void)
{
    const char *cmd = GetCommandLineA();
    if (!has(cmd, 't'))
        log_open("D3DPROBE", OPEN_ALWAYS);
    soft = has(cmd, 's');
    pixels = has(cmd, 'p');
    system_textures = has(cmd, 'm');
    only_buffers = has(cmd, 'b');
    one_stage = has(cmd, 'v');
    slow_card = has(cmd, 'w');
    if (has(cmd, '3'))
        bpp = 32;
    WNDCLASSA wc = { 0 };
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "D3DPROBE";
    RegisterClassA(&wc);
    win = CreateWindowExA(WS_EX_TOPMOST, "D3DPROBE", "D3DPROBE", WS_POPUP | WS_VISIBLE, 0, 0, 640, 480, NULL, NULL, wc.hInstance, NULL);
    HRESULT hr = DirectDrawCreateEx(NULL, (void **)&dd, &IID_IDirectDraw7, NULL);
    if (hr) {
        SAY("no DirectDraw 7: %08lx", hr);
        ExitProcess(1);
    }
    HRESULT a = IDirectDraw7_SetCooperativeLevel(dd, win, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN);
    HRESULT b = IDirectDraw7_SetDisplayMode(dd, 640, 480, bpp, 0, 0);
    HRESULT c = IDirectDraw7_QueryInterface(dd, &IID_IDirect3D7, (void **)&d3d);
    SAY("exclusive %08lx mode %08lx Direct3D %08lx", a, b, c);
    if (c)
        ExitProcess(1);
    lists();
    DWORD mem = soft ? DDSCAPS_SYSTEMMEMORY : DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM;
    a = target(W, H, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | mem, 0, &rt);
    b = target(W, H, DDSCAPS_ZBUFFER | mem, 0, &zb);
    c = a || b ? E_FAIL : IDirectDrawSurface7_AddAttachedSurface(rt, zb);
    SAY("surfaces %08lx %08lx %08lx", a, b, c);
    if (!a) {
        hr = IDirect3D7_CreateDevice(d3d, soft ? &IID_IDirect3DRGBDevice : &IID_IDirect3DHALDevice, rt, &dev);
        SAY("device: %08lx", hr);
        if (!hr) {
            D3DDEVICEDESC7 caps;
            IDirect3DDevice7_GetCaps(dev, &caps);
            dump("device caps", &caps, sizeof caps);
            SAY("textures: %08lx", IDirect3DDevice7_EnumTextureFormats(dev, on_format, (void *)"texture"));
            if (!only_buffers) {
                plain_scenes();
                geometry_scenes();
                texture_scenes();
                validate();
            }
            buffer_scenes();
        }
        if (!soft && !only_buffers)
            targets();
        if (dev)
            IDirect3DDevice7_Release(dev);
        dev = NULL;
        IDirectDrawSurface7_Release(rt);
    }
    if (zb)
        IDirectDrawSurface7_Release(zb);
    if (!soft && !only_buffers) {
        chain();
        old_ways();
    }
    if (!only_buffers)
        old_filters();
    IDirect3D7_Release(d3d);
    IDirectDraw7_RestoreDisplayMode(dd);
    IDirectDraw7_SetCooperativeLevel(dd, win, DDSCL_NORMAL);
    IDirectDraw7_Release(dd);
    note("D3DPROBE: done");
    ExitProcess(0);
}
