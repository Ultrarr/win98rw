/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of dxtest.c. What Windows 98 SE answers to calls a game makes
 * once, all measured with DDRULES (tools/ddrules). */

static BOOL WINAPI enum_w(GUID *g, WCHAR *desc, WCHAR *name, void *ctx)
{
    CHECK(0, "DirectDrawEnumerateW called back");
    return TRUE;
}

/* the wide enumerations are not there, the driver has the name of a DLL */
static void t_driver_names(void)
{
    HR(DirectDrawEnumerateW(enum_w, NULL), DDERR_UNSUPPORTED);
    HR(DirectDrawEnumerateW(NULL, NULL), DDERR_INVALIDPARAMS);
    IDirectDraw7 *dd = NULL;
    HR(DirectDrawCreateEx(NULL, (void **)&dd, &IID_IDirectDraw7, NULL), DD_OK);
    DDDEVICEIDENTIFIER2 d;
    HR(IDirectDraw7_GetDeviceIdentifier(dd, &d, 0), DD_OK);
    int n = lstrlenA(d.szDriver);
    CHECK(n > 4 && !lstrcmpA(d.szDriver + n - 4, ".dll"), "driver %s", d.szDriver);
    HR(IDirectDraw7_GetDeviceIdentifier(dd, &d, DDGDI_GETHOSTIDENTIFIER), DD_OK);
    HR(IDirectDraw7_GetDeviceIdentifier(dd, &d, 2), DDERR_INVALIDPARAMS);

    /* a focus window: alone or with NOWINDOWCHANGES */
    HWND w = CreateWindowExA(0, "STATIC", "", WS_POPUP, 0, 0, 10, 10, NULL, NULL, NULL, NULL);
    HR(IDirectDraw7_SetCooperativeLevel(dd, w, DDSCL_NORMAL | DDSCL_SETFOCUSWINDOW), DDERR_INVALIDPARAMS);
    HR(IDirectDraw7_SetCooperativeLevel(dd, w, DDSCL_NORMAL | DDSCL_SETDEVICEWINDOW), DDERR_NOFOCUSWINDOW);
    HR(IDirectDraw7_SetCooperativeLevel(dd, w, DDSCL_NOWINDOWCHANGES | DDSCL_SETFOCUSWINDOW), DD_OK);
    HR(IDirectDraw7_SetCooperativeLevel(dd, w, DDSCL_NORMAL | DDSCL_SETDEVICEWINDOW), DD_OK);
    IDirectDraw7_Release(dd);
    DestroyWindow(w);
}

static HRESULT make_cube(IDirectDraw7 *dd, DWORD caps, DWORD faces, DWORD w, DWORD h, int bits, IDirectDrawSurface7 **s)
{
    DDSURFACEDESC2 d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    d.dwWidth = w;
    d.dwHeight = h;
    d.ddsCaps.dwCaps = caps;
    d.ddsCaps.dwCaps2 = faces;
    d.ddpfPixelFormat.dwSize = sizeof d.ddpfPixelFormat;
    d.ddpfPixelFormat.dwFlags = DDPF_RGB | (bits == 8 ? DDPF_PALETTEINDEXED8 : 0);
    d.ddpfPixelFormat.dwRGBBitCount = (DWORD)bits;
    if (bits == 16) {
        d.ddpfPixelFormat.dwRBitMask = 0xF800;
        d.ddpfPixelFormat.dwGBitMask = 0x07E0;
        d.ddpfPixelFormat.dwBBitMask = 0x001F;
    }
    return IDirectDraw7_CreateSurface(dd, &d, s, NULL);
}

static int part_count;
static HRESULT WINAPI count_part(IDirectDrawSurface7 *s, DDSURFACEDESC2 *d, void *ctx)
{
    part_count++;
    IDirectDrawSurface7_Release(s);
    return DDENUMRET_OK;
}

static IDirectDrawSurface7 *part(IDirectDrawSurface7 *s, DWORD caps, DWORD caps2)
{
    DDSCAPS2 c = { caps, caps2, 0, { 0 } };
    IDirectDrawSurface7 *a = NULL;
    IDirectDrawSurface7_GetAttachedSurface(s, &c, &a);
    return a;
}

/* a cube map: six faces, each with its own levels, under the first one */
static void t_cubes(void)
{
    const DWORD tex = DDSCAPS_TEXTURE | DDSCAPS_COMPLEX | DDSCAPS_SYSTEMMEMORY, mip = tex | DDSCAPS_MIPMAP;
    const DWORD all = DDSCAPS2_CUBEMAP | DDSCAPS2_CUBEMAP_ALLFACES;
    IDirectDraw7 *dd = NULL;
    IDirectDrawSurface7 *s = NULL;
    HR(DirectDrawCreateEx(NULL, (void **)&dd, &IID_IDirectDraw7, NULL), DD_OK);
    HR(IDirectDraw7_SetCooperativeLevel(dd, NULL, DDSCL_NORMAL), DD_OK);
    HR(make_cube(dd, mip, all, 32, 32, 16, &s), DD_OK);
    if (s) {
        DDSURFACEDESC2 d;
        d.dwSize = sizeof d;
        HR(IDirectDrawSurface7_GetSurfaceDesc(s, &d), DD_OK);
        CHECK(d.ddsCaps.dwCaps2 == (DDSCAPS2_CUBEMAP | DDSCAPS2_CUBEMAP_POSITIVEX) && d.dwMipMapCount == 6,
              "cube map root: caps2 %lx, %lu levels", d.ddsCaps.dwCaps2, d.dwMipMapCount);
        part_count = 0;
        HR(IDirectDrawSurface7_EnumAttachedSurfaces(s, NULL, count_part), DD_OK);
        CHECK(part_count == 6, "cube map root has %d surfaces attached", part_count);
        for (DWORD f = DDSCAPS2_CUBEMAP_NEGATIVEX; f <= DDSCAPS2_CUBEMAP_NEGATIVEZ; f <<= 1) {
            IDirectDrawSurface7 *a = part(s, 0, DDSCAPS2_CUBEMAP | f), *m = NULL;
            CHECK(a && a != s, "no face %lx", f);
            if (!a)
                continue;
            m = part(a, DDSCAPS_TEXTURE | DDSCAPS_MIPMAP, DDSCAPS2_MIPMAPSUBLEVEL);
            CHECK(m != NULL, "face %lx has no levels", f);
            if (m) {
                HR(IDirectDrawSurface7_GetSurfaceDesc(m, &d), DD_OK);
                CHECK(d.dwWidth == 16 && (d.ddsCaps.dwCaps2 & f), "face %lx: level of %lu, %lx", f, d.dwWidth, d.ddsCaps.dwCaps2);
                IDirectDrawSurface7_Release(m);
            }
            IDirectDrawSurface7_Release(a);
        }
        CHECK(IDirectDrawSurface7_Release(s) == 0, "cube map still referenced");
    }
    s = NULL;
    /* The public DirectDraw 7 rule differs from CreateTexture in D3D8. */
    HR(make_cube(dd, mip, 0, 7, 5, 16, &s), DDERR_INVALIDPARAMS);
    HR(make_cube(dd, mip, DDSCAPS2_CUBEMAP, 32, 32, 16, &s), DDERR_INVALIDPARAMS);
    HR(make_cube(dd, mip, DDSCAPS2_CUBEMAP_ALLFACES, 32, 32, 16, &s), DDERR_INVALIDCAPS);
    HR(make_cube(dd, mip, all, 32, 16, 16, &s), DDERR_INVALIDPARAMS);
    HR(make_cube(dd, tex, all, 24, 24, 16, &s), DDERR_INVALIDPARAMS);
    HR(make_cube(dd, DDSCAPS_TEXTURE | DDSCAPS_SYSTEMMEMORY, all, 32, 32, 16, &s), DDERR_DDSCAPSCOMPLEXREQUIRED);
    CHECK(!s, "a refused cube map was made");

    /* a level of a texture takes no palette of its own */
    PALETTEENTRY e[256];
    memset(e, 0, sizeof e);
    IDirectDrawPalette *p = NULL;
    HR(IDirectDraw7_CreatePalette(dd, DDPCAPS_8BIT, e, &p, NULL), DD_OK);
    HR(make_cube(dd, mip, 0, 32, 32, 8, &s), DD_OK);
    if (s) {
        IDirectDrawSurface7 *m = part(s, DDSCAPS_TEXTURE | DDSCAPS_MIPMAP, 0);
        HR(IDirectDrawSurface7_SetPalette(m, p), DDERR_NOTONMIPMAPSUBLEVEL);
        HR(IDirectDrawSurface7_SetPalette(s, p), DD_OK);
        IDirectDrawSurface7_Release(m);
        IDirectDrawSurface7_Release(s);
    }
    IDirectDrawPalette_Release(p);
    IDirectDraw7_Release(dd);
}
