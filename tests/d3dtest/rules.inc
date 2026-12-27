/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of d3dtest.c. What Windows 98 SE answers to unusual arguments, all
 * measured with DDRULES (tools/ddrules). */

/* the caps come back as asked, dwSize is not looked at */
static void check_buffer_desc(IDirect3D7 *d3d)
{
    D3DVERTEXBUFFERDESC d = { 0, D3DVBCAPS_WRITEONLY, D3DFVF_XYZ, 3 }, g;
    IDirect3DVertexBuffer7 *b = NULL;
    HR(IDirect3D7_CreateVertexBuffer(d3d, &d, &b, 0), D3D_OK);
    if (b) {
        memset(&g, 0x12, sizeof g);
        HR(IDirect3DVertexBuffer7_GetVertexBufferDesc(b, &g), D3D_OK);
        CHECK(g.dwSize == 0x12121212 && g.dwCaps == D3DVBCAPS_WRITEONLY && g.dwFVF == D3DFVF_XYZ && g.dwNumVertices == 3,
              "vertex buffer: size %lx caps %lx fvf %lx, %lu", g.dwSize, g.dwCaps, g.dwFVF, g.dwNumVertices);
        IDirect3DVertexBuffer7_Release(b);
    }
    d.dwCaps = D3DVBCAPS_OPTIMIZED;
    HR(IDirect3D7_CreateVertexBuffer(d3d, &d, &b, 0), DDERR_INVALIDPARAMS);
}

static void check_lights(IDirect3DDevice7 *dev)
{
    static const struct { DWORD type; float range, att, theta, phi; HRESULT hr; } t[] = {
        { D3DLIGHT_POINT, 1, 1, 0, 0, D3D_OK }, { D3DLIGHT_POINT, -1, 1, 0, 0, DDERR_INVALIDPARAMS },
        { D3DLIGHT_POINT, 1e30f, 1, 0, 0, DDERR_INVALIDPARAMS }, { D3DLIGHT_POINT, 1, -1, 0, 0, D3D_OK },
        { D3DLIGHT_DIRECTIONAL, -1, 0, 0, 0, DDERR_INVALIDPARAMS }, { 0, 1, 1, 0, 0, DDERR_INVALIDPARAMS },
        { D3DLIGHT_SPOT, 1, 1, 0.5f, 1, D3D_OK }, { D3DLIGHT_SPOT, 1, -1, 0.5f, 1, DDERR_INVALIDPARAMS },
        { D3DLIGHT_SPOT, 1, 1, 1, 0.5f, DDERR_INVALIDPARAMS }, { D3DLIGHT_SPOT, 1, 1, 0.5f, 4, DDERR_INVALIDPARAMS },
    };
    for (unsigned i = 0; i < sizeof t / sizeof *t; i++) {
        D3DLIGHT7 l;
        memset(&l, 0, sizeof l);
        l.dltType = t[i].type;
        l.dvDirection.z = 1;
        l.dvRange = t[i].range;
        l.dvAttenuation0 = t[i].att;
        l.dvTheta = t[i].theta;
        l.dvPhi = t[i].phi;
        HRESULT hr = IDirect3DDevice7_SetLight(dev, 5, &l);
        CHECK(hr == t[i].hr, "light %u: %lx, not %lx", i, hr, t[i].hr);
    }
}

/* A smaller target leaves the viewport alone; what is drawn stays inside
 * the target. A surface that cannot be a target is refused, and the old
 * one is let go all the same. */
static void check_targets(IDirectDraw7 *dd, IDirect3D7 *d3d)
{
    const DWORD caps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | DDSCAPS_SYSTEMMEMORY;
    IDirectDrawSurface7 *big = mk7(dd, 128, 128, 16, caps), *small = mk7(dd, 32, 32, 16, caps);
    IDirect3DDevice7 *dev = NULL;
    HR(IDirect3D7_CreateDevice(d3d, &IID_IDirect3DRGBDevice, big, &dev), D3D_OK);
    if (!dev)
        return;
    check_lights(dev);
    D3DVIEWPORT7 v = { 10, 10, 100, 100, 0.25f, 0.75f }, g;
    HR(IDirect3DDevice7_SetViewport(dev, &v), D3D_OK);
    HR(IDirect3DDevice7_SetRenderTarget(dev, small, 0), D3D_OK);
    CHECK(refs7(big) == 1 && refs7(small) == 2, "targets: %lu and %lu references", refs7(big), refs7(small));
    HR(IDirect3DDevice7_GetViewport(dev, &g), D3D_OK);
    CHECK(!memcmp(&v, &g, sizeof g), "a new target changed the viewport: %lu,%lu %lux%lu", g.dwX, g.dwY, g.dwWidth, g.dwHeight);
    fill7(small, 32, 32, 0);            /* SE leaves out a clear that goes past the target */
    HR(IDirect3DDevice7_Clear(dev, 0, NULL, D3DCLEAR_TARGET, 0xFF0000, 1.0f, 0), D3D_OK);
    struct tl q[6];
    quad(q, 0, 0, 128, 128, 0.5f, 0xFF00FF00);
    rs(dev, D3DRENDERSTATE_ZENABLE, 0);
    HR(IDirect3DDevice7_BeginScene(dev), D3D_OK);
    draw(dev, D3DPT_TRIANGLELIST, q, 6);
    HR(IDirect3DDevice7_EndScene(dev), D3D_OK);
    PIX(small, 10, 10, 0x00FF00, 0);
    PIX(small, 31, 31, 0x00FF00, 0);

    static const struct { D3DVIEWPORT7 v; HRESULT hr; } odd[] = {
        { { 0, 0, 33, 10, 0, 1 }, DDERR_INVALIDPARAMS }, { { 20, 0, 20, 10, 0, 1 }, DDERR_INVALIDPARAMS },
        { { 0xFFFFFFF0, 0, 32, 10, 0, 1 }, DDERR_INVALIDPARAMS }, { { 0, 0, 10, 10, 0.75f, 0.25f }, D3D_OK },
    };
    for (int i = 0; i < 4; i++) {
        v = odd[i].v;
        HRESULT hr = IDirect3DDevice7_SetViewport(dev, &v);
        CHECK(hr == odd[i].hr, "viewport %d: %lx", i, hr);
    }
    HR(IDirect3DDevice7_GetViewport(dev, &g), D3D_OK);
    CHECK(g.dvMinZ == 0.75f && g.dvMaxZ > 0.75f && g.dvMaxZ < 0.752f, "a viewport without depth is made thin");

    IDirectDrawSurface7 *z = mk7(dd, 32, 32, 16, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY), *got = NULL;
    HR(IDirect3DDevice7_SetRenderTarget(dev, z, 0), DDERR_INVALIDCAPS);
    CHECK(refs7(small) == 2 && refs7(z) == 1, "a plain surface took the target's place");
    IDirectDrawSurface7_Release(z);
    z = mk_z7_mem(dd, small, 32, 32, DDSCAPS_SYSTEMMEMORY | DDSCAPS_3DDEVICE);
    HR(IDirectDrawSurface7_DeleteAttachedSurface(small, 0, z), DD_OK);
    HR(IDirect3DDevice7_SetRenderTarget(dev, z, 0), DDERR_INVALIDPIXELFORMAT);
    CHECK(refs7(small) == 1 && refs7(z) == 2, "refused target: %lu and %lu references", refs7(small), refs7(z));
    HR(IDirect3DDevice7_GetRenderTarget(dev, &got), D3D_OK);
    CHECK(got == z, "the refused target is not reported");
    if (got)
        IDirectDrawSurface7_Release(got);
    HR(IDirect3DDevice7_SetRenderTarget(dev, big, 0), D3D_OK);
    CHECK(refs7(big) == 2 && refs7(z) == 1, "target again: %lu and %lu references", refs7(big), refs7(z));
    CHECK(IDirect3DDevice7_Release(dev) == 0, "device still referenced");
    CHECK(IDirectDrawSurface7_Release(z) == 0 && IDirectDrawSurface7_Release(small) == 0 &&
          IDirectDrawSurface7_Release(big) == 0, "targets still referenced");
}

/* the two viewport structures are two sights of one, and what
 * TransformVertices makes of a point */
static void check_viewports(IDirectDraw *dd)
{
    IDirectDraw4 *dd4 = NULL;
    IDirect3D3 *d3 = NULL;
    IDirect3DDevice3 *dev = NULL;
    IDirect3DViewport3 *vp = NULL;
    IDirectDrawSurface4 *rt = NULL;
    IDirectDrawSurface *s = mk1(dd, 256, 256, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | DDSCAPS_SYSTEMMEMORY);
    HR(IDirectDraw_QueryInterface(dd, &IID_IDirectDraw4, (void **)&dd4), DD_OK);
    HR(IDirectDraw4_QueryInterface(dd4, &IID_IDirect3D3, (void **)&d3), DD_OK);
    HR(IDirectDrawSurface_QueryInterface(s, &IID_IDirectDrawSurface4, (void **)&rt), DD_OK);
    HR(IDirect3D3_CreateDevice(d3, &IID_IDirect3DRGBDevice, rt, &dev, NULL), D3D_OK);
    HR(IDirect3D3_CreateViewport(d3, &vp, NULL), D3D_OK);
    if (!dev || !vp)
        return;
    D3DVIEWPORT a = { sizeof a, 10, 20, 200, 100, 50, 25, 2, 2, 0.25f, 0.75f };
    D3DVIEWPORT2 b = { .dwSize = sizeof b };
    HR(IDirect3DViewport3_SetViewport(vp, &a), D3DERR_VIEWPORTHASNODEVICE);
    HR(IDirect3DDevice3_AddViewport(dev, vp), D3D_OK);
    HR(IDirect3DViewport3_SetViewport(vp, &a), D3D_OK);
    HR(IDirect3DViewport3_GetViewport2(vp, &b), D3D_OK);
    CHECK(b.dvClipX == -2 && b.dvClipY == 2 && b.dvClipWidth == 4 && b.dvClipHeight == 4 && b.dvMinZ == 0 && b.dvMaxZ == 1,
          "old viewport as a new one");
    b = (D3DVIEWPORT2){ sizeof b, 0, 0, 200, 100, -1, 1, 2, 2, 0, 0 };
    HR(IDirect3DViewport3_SetViewport2(vp, &b), DDERR_INVALIDPARAMS);
    b.dwWidth = 300;
    b.dvMaxZ = 1;
    HR(IDirect3DViewport3_SetViewport2(vp, &b), DDERR_INVALIDPARAMS);
    b.dwWidth = 200;
    HR(IDirect3DViewport3_SetViewport2(vp, &b), D3D_OK);
    HR(IDirect3DViewport3_GetViewport(vp, &a), D3D_OK);
    CHECK(a.dvScaleX == 100 && a.dvScaleY == 50 && a.dvMaxX == 1 && a.dvMaxY == 1, "new viewport as an old one");

    static D3DLVERTEX in[2];
    D3DTLVERTEX out[2];
    D3DHVERTEX h[2];
    in[0].x = 0.5f; in[0].y = 0.25f; in[0].z = 0.5f;
    in[1].x = 3; in[1].y = -2; in[1].z = 2;
    for (int clip = 1; clip >= 0; clip--) {
        D3DTRANSFORMDATA t;
        memset(&t, 0, sizeof t);
        t.dwSize = sizeof t;
        t.lpIn = in; t.dwInSize = sizeof *in;
        t.lpOut = out; t.dwOutSize = sizeof *out;
        t.lpHOut = h;
        out[1].sx = 77;
        DWORD off = 1;
        HR(IDirect3DViewport3_TransformVertices(vp, 2, &t, clip ? D3DTRANSFORM_CLIPPED : D3DTRANSFORM_UNCLIPPED, &off), D3D_OK);
        CHECK(!off && out[0].sx == 150 && out[0].sy == 37.5f && out[0].sz == 0.5f && out[0].rhw == 1, "transformed to %d,%d",
              (int)out[0].sx, (int)out[0].sy);
        if (clip)               /* a point outside keeps its place, the code says why */
            CHECK(out[1].sx == 77 && h[1].dwFlags == (D3DCLIP_RIGHT | D3DCLIP_BOTTOM | D3DCLIP_BACK) &&
                  t.dwClipUnion == h[1].dwFlags && !h[0].dwFlags && h[1].hx == 3, "clip code %lx", h[1].dwFlags);
        else
            CHECK(out[1].sx == 400 && out[1].sy == 150 && !t.dwClipUnion, "unclipped at %d,%d", (int)out[1].sx, (int)out[1].sy);
    }
    HR(IDirect3DDevice3_DeleteViewport(dev, vp), D3D_OK);
    IDirect3DViewport3_Release(vp);
    IDirect3DDevice3_Release(dev);
    IDirectDrawSurface4_Release(rt);
    IDirectDrawSurface_Release(s);
    IDirect3D3_Release(d3);
    IDirectDraw4_Release(dd4);
}

/* a texture without a palette takes none from the one loaded into it */
static void check_load(IDirectDraw *dd)
{
    static PALETTEENTRY e[2][256];
    IDirectDrawSurface *s[2] = { 0 };
    IDirect3DTexture *x[2] = { 0 };
    IDirectDrawPalette *p[2] = { 0 };
    e[0][3].peRed = 77;
    for (int k = 0; k < 2; k++) {
        DDSURFACEDESC d;
        memset(&d, 0, sizeof d);
        d.dwSize = sizeof d;
        d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
        d.dwWidth = d.dwHeight = 32;
        d.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_SYSTEMMEMORY;
        d.ddpfPixelFormat.dwSize = sizeof d.ddpfPixelFormat;
        d.ddpfPixelFormat.dwFlags = DDPF_RGB | DDPF_PALETTEINDEXED8;
        d.ddpfPixelFormat.dwRGBBitCount = 8;
        HR(IDirectDraw_CreateSurface(dd, &d, &s[k], NULL), DD_OK);
        HR(IDirectDrawSurface_QueryInterface(s[k], &IID_IDirect3DTexture, (void **)&x[k]), DD_OK);
        HR(IDirectDraw_CreatePalette(dd, DDPCAPS_8BIT | DDPCAPS_ALLOW256, e[k], &p[k], NULL), DD_OK);
    }
    HR(IDirectDrawSurface_SetPalette(s[0], p[0]), DD_OK);
    HR(IDirect3DTexture_Load(x[1], x[0]), DDERR_NOPALETTEATTACHED);
    HR(IDirectDrawSurface_SetPalette(s[1], p[1]), DD_OK);
    HR(IDirect3DTexture_Load(x[1], x[0]), D3D_OK);
    PALETTEENTRY got = { 0 };
    HR(IDirectDrawPalette_GetEntries(p[1], 0, 3, 1, &got), DD_OK);
    CHECK(got.peRed == 77, "Load left the palette alone");
    for (int k = 0; k < 2; k++) {
        IDirect3DTexture_Release(x[k]);
        IDirectDrawSurface_Release(s[k]);
        IDirectDrawPalette_Release(p[k]);
    }
}

static void t_rules(void)
{
    IDirectDraw7 *dd = NULL;
    IDirect3D7 *d3d = NULL;
    HR(DirectDrawCreateEx(NULL, (void **)&dd, &IID_IDirectDraw7, NULL), DD_OK);
    HR(IDirectDraw7_SetCooperativeLevel(dd, NULL, DDSCL_NORMAL), DD_OK);
    HR(IDirectDraw7_QueryInterface(dd, &IID_IDirect3D7, (void **)&d3d), DD_OK);
    check_buffer_desc(d3d);
    check_targets(dd, d3d);
    IDirect3D7_Release(d3d);
    IDirectDraw7_Release(dd);

    IDirectDraw *old = NULL;            /* the older Direct3D needs the older DirectDraw */
    HR(DirectDrawCreate(NULL, &old, NULL), DD_OK);
    HR(IDirectDraw_SetCooperativeLevel(old, NULL, DDSCL_NORMAL), DD_OK);
    check_viewports(old);
    check_load(old);
    IDirectDraw_Release(old);
}
