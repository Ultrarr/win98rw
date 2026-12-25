/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of dxtest.c. */

static int modes_seen, modes_640_16, has_640_8, has_640_16, has_640_24, has_640_32, has_320_8, has_800_32;
static HRESULT WINAPI mode_cb(DDSURFACEDESC *d, void *ctx __attribute__((unused)))
{
    modes_seen++;
    DWORD w = d->dwWidth, h = d->dwHeight, b = d->ddpfPixelFormat.dwRGBBitCount;
    if (w == 640 && h == 480 && b == 8) has_640_8 = 1;
    if (w == 640 && h == 480 && b == 16) has_640_16 = 1, modes_640_16++;
    if (w == 640 && h == 480 && b == 24) has_640_24 = 1;
    if (w == 640 && h == 480 && b == 32) has_640_32 = 1;
    if (w == 320 && h == 200 && b == 8) has_320_8 = 1;
    if (w == 800 && h == 600 && b == 32) has_800_32 = 1;
    return DDENUMRET_OK;
}

static int enum_count;
static BOOL WINAPI enum_cb(GUID *g __attribute__((unused)), char *desc, char *name, void *ctx __attribute__((unused)))
{
    enum_count++;
    if (enum_count == 1)
        note("driver \"%s\" (%s)", desc, name);
    return TRUE;
}

/* ------------------------------------------------------------------ parts */

static void t_objects(void)
{
    IDirectDraw *dd = NULL;
    IDirectDraw2 *dd2 = NULL;
    IDirectDraw4 *dd4 = NULL;
    IDirectDraw7 *dd7 = NULL;
    HR(DirectDrawEnumerateA(enum_cb, NULL), DD_OK);
    CHECK(enum_count == 1, "DirectDrawEnumerateA called back %d times", enum_count);
    HR(DirectDrawCreate(NULL, &dd, NULL), DD_OK);
    CHECK(refs(dd) == 1, "new IDirectDraw has %u references", (unsigned)refs(dd));
    HR(IDirectDraw_QueryInterface(dd, &IID_IDirectDraw2, (void **)&dd2), DD_OK);
    HR(IDirectDraw_QueryInterface(dd, &IID_IDirectDraw4, (void **)&dd4), DD_OK);
    HR(IDirectDraw_QueryInterface(dd, &IID_IDirectDraw7, (void **)&dd7), DD_OK);
    CHECK(refs(dd) == 1 && refs(dd2) == 1 && refs(dd7) == 1, "each interface counts on its own");
    CHECK(IDirectDraw2_Release(dd2) == 0, "IDirectDraw2 release");
    CHECK(IDirectDraw_Release(dd) == 0, "IDirectDraw release");
    /* the object still lives through IDirectDraw4 and 7 */
    DDCAPS c;
    memset(&c, 0, sizeof c);
    c.dwSize = sizeof c;
    DDCAPS h;
    memset(&h, 0, sizeof h);
    h.dwSize = sizeof h;
    HR(IDirectDraw7_GetCaps(dd7, (DDCAPS *)&c, &h), DD_OK);
    CHECK(c.dwCaps & DDCAPS_BLT, "no DDCAPS_BLT");
    /* the runtime marks every device windowed; the HEL is certified only */
    CHECK((c.dwCaps2 & DDCAPS2_CANRENDERWINDOWED) && h.dwCaps2 == DDCAPS2_CERTIFIED,
          "device and HEL dwCaps2 %x/%x", (unsigned)c.dwCaps2, (unsigned)h.dwCaps2);
    note("caps %x %x, %u KiB video memory, %u KiB free", (unsigned)c.dwCaps, (unsigned)c.dwCaps2,
         (unsigned)(c.dwVidMemTotal >> 10), (unsigned)(c.dwVidMemFree >> 10));
    c.dwSize = 12;
    HR(IDirectDraw7_GetCaps(dd7, (DDCAPS *)&c, NULL), DDERR_INVALIDPARAMS);
    IDirectDraw4_Release(dd4);
    IDirectDraw7_Release(dd7);
    void *x = NULL;
    HR(DirectDrawCreateEx(NULL, &x, &IID_IDirectDraw, NULL), DDERR_INVALIDPARAMS);
    HR(DirectDrawCreateEx(NULL, &x, &IID_IDirectDraw7, NULL), DD_OK);
    IDirectDraw7_Release((IDirectDraw7 *)x);
}

/* An exclusive object stays on its window: Windows 98 SE refuses
 * EXCLUSIVE with another window (DDERR_HWNDALREADYSET) whether or not
 * surfaces, palettes or clippers exist and even after the first window
 * is destroyed; NORMAL with any window is taken and frees the object
 * for a new exclusive window (Worms starts a match this way). */
static void t_coop_window(void)
{
    const DWORD ex = DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN;
    HWND w2 = CreateWindowExA(0, "dxtest", "DXTEST 2", WS_POPUP | WS_VISIBLE, 0, 0, 64, 64, NULL, NULL,
                              GetModuleHandleA(NULL), NULL);
    HWND w3 = CreateWindowExA(0, "dxtest", "DXTEST 3", WS_POPUP | WS_VISIBLE, 0, 0, 64, 64, NULL, NULL,
                              GetModuleHandleA(NULL), NULL);
    IDirectDraw *dd = NULL;
    PALETTEENTRY pe[256];
    memset(pe, 0, sizeof pe);
    HR(DirectDrawCreate(NULL, &dd, NULL), DD_OK);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, ex), DD_OK);
    HR(IDirectDraw_SetCooperativeLevel(dd, w2, ex), DDERR_HWNDALREADYSET);
    HR(IDirectDraw_SetCooperativeLevel(dd, w2, ex | DDSCL_NOWINDOWCHANGES), DDERR_HWNDALREADYSET);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, ex), DD_OK);            /* still on the first window */
    IDirectDrawPalette *pal = NULL;
    HR(IDirectDraw_CreatePalette(dd, DDPCAPS_8BIT | DDPCAPS_ALLOW256, pe, &pal, NULL), DD_OK);
    HR(IDirectDraw_SetCooperativeLevel(dd, w2, ex), DDERR_HWNDALREADYSET);
    if (pal)
        IDirectDrawPalette_Release(pal);
    HR(IDirectDraw_SetCooperativeLevel(dd, w2, ex), DDERR_HWNDALREADYSET);
    HR(IDirectDraw_SetCooperativeLevel(dd, w2, DDSCL_NORMAL), DD_OK);   /* leaves exclusive mode */
    HR(IDirectDraw_SetCooperativeLevel(dd, w3, ex), DD_OK);
    if (w3)
        DestroyWindow(w3);
    HR(IDirectDraw_SetCooperativeLevel(dd, w2, ex), DDERR_HWNDALREADYSET);
    HR(IDirectDraw_SetCooperativeLevel(dd, NULL, DDSCL_NORMAL), DD_OK);
    HR(IDirectDraw_SetCooperativeLevel(dd, w2, ex), DD_OK);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
    /* The window covers the screen and is in front at once, hidden or not;
     * the mode change shows it and makes it topmost. */
    HWND w4 = CreateWindowExA(0, "dxtest", "DXTEST 4", WS_POPUP, 10, 10, 64, 64, NULL, NULL,
                              GetModuleHandleA(NULL), NULL);
    HR(IDirectDraw_SetCooperativeLevel(dd, NULL, DDSCL_NORMAL), DD_OK);
    HR(IDirectDraw_SetCooperativeLevel(dd, w4, ex), DD_OK);
    RECT rc;
    GetWindowRect(w4, &rc);
    CHECK(!rc.left && !rc.top && rc.right == GetSystemMetrics(SM_CXSCREEN) && rc.bottom == GetSystemMetrics(SM_CYSCREEN),
          "SetCooperativeLevel: the window is %ldx%ld", rc.right - rc.left, rc.bottom - rc.top);
    CHECK(!IsWindowVisible(w4) && GetForegroundWindow() == w4, "SetCooperativeLevel: a hidden window is not in front");
    HR(IDirectDraw_SetDisplayMode(dd, 640, 480, 8), DD_OK);
    GetWindowRect(w4, &rc);
    CHECK(rc.right == 640 && rc.bottom == 480 && IsWindowVisible(w4) &&
          (GetWindowLongA(w4, GWL_EXSTYLE) & WS_EX_TOPMOST), "SetDisplayMode: the window is not shown, topmost and 640x480");
    HR(IDirectDraw_RestoreDisplayMode(dd), DD_OK);
    HR(IDirectDraw_SetCooperativeLevel(dd, NULL, DDSCL_NORMAL), DD_OK);
    CHECK(IDirectDraw_Release(dd) == 0, "DirectDraw object of the window checks still referenced");
    if (w4)
        DestroyWindow(w4);
    SetForegroundWindow(win);
    if (w2)
        DestroyWindow(w2);
    pump();
}

static void check_hel_stretch(const DDCAPS *sw)
{
    DWORD integer = DDFXCAPS_BLTSTRETCHXN | DDFXCAPS_BLTSTRETCHYN |
                    DDFXCAPS_BLTSHRINKXN | DDFXCAPS_BLTSHRINKYN;
    CHECK((sw->dwFXCaps & integer) == integer && sw->dwSSBFXCaps == sw->dwFXCaps &&
          sw->dwSVBFXCaps == sw->dwFXCaps && sw->dwVSBFXCaps == sw->dwFXCaps,
          "HEL integer stretch and shrink flags");
}

/* DD1/2 report the depth in the old field, DD7 in the pixel format.
 * W16DISP places a 33x32 Z16 surface on its linear heap. */
static void t_depth(IDirectDraw *dd, int video)
{
    DDSURFACEDESC d = { 0 }, r = { 0 };
    d.dwSize = r.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_ZBUFFERBITDEPTH;
    d.dwWidth = 33;
    d.dwHeight = 32;
    d.ddsCaps.dwCaps = DDSCAPS_ZBUFFER;
    d.dwZBufferBitDepth = 16;
    IDirectDrawSurface *s = NULL;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DD_OK);
    HR(IDirectDrawSurface_GetSurfaceDesc(s, &r), DD_OK);
    DWORD mem = video ? DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM : DDSCAPS_SYSTEMMEMORY;
    CHECK(r.dwFlags == (d.dwFlags | DDSD_PITCH) && r.dwZBufferBitDepth == 16 &&
          r.ddsCaps.dwCaps == (mem | DDSCAPS_ZBUFFER) && r.lPitch == (video ? 128 : 72) &&
          r.ddpfPixelFormat.dwFlags == DDPF_ZBUFFER && r.ddpfPixelFormat.dwZBitMask == 0xffff,
          "legacy depth flags %x caps %x pitch %d", (unsigned)r.dwFlags, (unsigned)r.ddsCaps.dwCaps, (int)r.lPitch);
    DDBLTFX fx = { 0 };
    fx.dwSize = sizeof fx;
    fx.dwFillDepth = 0x1234;
    HR(IDirectDrawSurface_Blt(s, NULL, NULL, NULL, DDBLT_WAIT | DDBLT_DEPTHFILL, &fx), DD_OK);
    CHECK(px(s, 32, 31, 2) == fx.dwFillDepth, "16-bit depth fill");
    IDirectDrawSurface_Release(s);
    d.dwZBufferBitDepth = 24;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDPIXELFORMAT);

    IDirectDraw7 *dd7 = NULL;
    IDirectDrawSurface7 *s7 = NULL;
    HR(IDirectDraw_QueryInterface(dd, &IID_IDirectDraw7, (void **)&dd7), DD_OK);
    DDSURFACEDESC2 z = { 0 }, out = { 0 };
    z.dwSize = out.dwSize = sizeof z;
    z.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    z.dwWidth = d.dwWidth;
    z.dwHeight = d.dwHeight;
    z.ddsCaps.dwCaps = DDSCAPS_ZBUFFER;
    z.ddpfPixelFormat.dwSize = sizeof z.ddpfPixelFormat;
    z.ddpfPixelFormat.dwFlags = DDPF_ZBUFFER;
    z.ddpfPixelFormat.dwZBufferBitDepth = 32;
    HR(IDirectDraw7_CreateSurface(dd7, &z, &s7, NULL), DDERR_INVALIDPARAMS);
    z.ddpfPixelFormat.dwZBitMask = 0xffffffff;
    HR(IDirectDraw7_CreateSurface(dd7, &z, &s7, NULL), DD_OK);
    HR(IDirectDrawSurface7_GetSurfaceDesc(s7, &out), DD_OK);
    CHECK(out.dwFlags == (z.dwFlags | DDSD_PITCH) && out.lPitch == 136 &&
          out.ddsCaps.dwCaps == (DDSCAPS_ZBUFFER | DDSCAPS_SYSTEMMEMORY) &&
          out.ddpfPixelFormat.dwZBitMask == 0xffffffff, "32-bit system depth");
    fx.dwFillDepth = 0x12345678;
    HR(IDirectDrawSurface7_Blt(s7, NULL, NULL, NULL, DDBLT_WAIT | DDBLT_DEPTHFILL, &fx), DD_OK);
    HR(IDirectDrawSurface7_Lock(s7, NULL, &out, DDLOCK_WAIT | DDLOCK_READONLY, NULL), DD_OK);
    CHECK(*(DWORD *)out.lpSurface == fx.dwFillDepth, "32-bit depth fill");
    HR(IDirectDrawSurface7_Unlock(s7, NULL), DD_OK);
    IDirectDrawSurface7_Release(s7);
    IDirectDraw7_Release(dd7);
}

/* Only W16DISP accepts alpha-only offscreen surfaces. The HEL stores
 * alpha textures in system memory on both fixtures. */
static void t_alpha_surfaces(IDirectDraw *dd, int video, int emulation)
{
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    d.dwWidth = 33;
    d.dwHeight = 16;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    d.ddsCaps.dwCaps = DDSCAPS_ALPHA;
    IDirectDrawSurface *s = NULL;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDPARAMS);
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN;
    d.dwFlags |= DDSD_ALPHABITDEPTH;
    d.dwAlphaBitDepth = 8;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDPARAMS);
    d.dwFlags = (d.dwFlags & ~DDSD_ALPHABITDEPTH) | DDSD_PIXELFORMAT;
    d.ddpfPixelFormat.dwSize = sizeof d.ddpfPixelFormat;
    d.ddpfPixelFormat.dwFlags = DDPF_ALPHA;
    d.ddpfPixelFormat.dwAlphaBitDepth = 8;
    d.ddpfPixelFormat.dwRGBAlphaBitMask = 0xff;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), video ? DD_OK : DDERR_INVALIDPIXELFORMAT);
    DDSCAPS caps;
    if (video) {
        HR(IDirectDrawSurface_GetCaps(s, &caps), DD_OK);
        CHECK(caps.dwCaps == (DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM),
              "alpha offscreen placement");
        fill(s, NULL, 0x34);
        CHECK(px(s, 32, 15, 1) == 0x34, "driver alpha fill");
        IDirectDrawSurface_Release(s);
        d.ddpfPixelFormat.dwAlphaBitDepth = 2;
        d.ddpfPixelFormat.dwRGBAlphaBitMask = 3;
        IDirectDrawSurface *src = NULL;
        HR(IDirectDraw_CreateSurface(dd, &d, &src, NULL), DD_OK);
        HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DD_OK);
        HR(IDirectDrawSurface_Blt(s, NULL, src, NULL, DDBLT_WAIT, NULL), DDERR_EXCEPTION);
        HR(IDirectDrawSurface_BltFast(s, 0, 0, src, NULL, DDBLTFAST_WAIT), DDERR_UNSUPPORTED);
        IDirectDrawSurface_Release(src);
        IDirectDrawSurface_Release(s);
    }
    d.ddsCaps.dwCaps |= DDSCAPS_SYSTEMMEMORY;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDPIXELFORMAT);
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN;
    d.ddpfPixelFormat.dwAlphaBitDepth = 4;
    d.ddpfPixelFormat.dwRGBAlphaBitMask = 15;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDPIXELFORMAT);
    d.ddsCaps.dwCaps = DDSCAPS_TEXTURE;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DD_OK);
    LONG pitch;
    lock(s, &pitch);
    unlock(s);
    CHECK(pitch == 24, "packed 4-bit alpha pitch %d", (int)pitch);
    IDirectDrawSurface_Release(s);

    IDirectDraw7 *dd7 = NULL;
    IDirectDrawSurface7 *t = NULL;
    HR(IDirectDraw_QueryInterface(dd, &IID_IDirectDraw7, (void **)&dd7), DD_OK);
    DDSURFACEDESC2 a = { 0 }, r = { 0 };
    a.dwSize = r.dwSize = sizeof a;
    a.dwWidth = d.dwWidth;
    a.dwHeight = d.dwHeight;
    a.dwFlags = d.dwFlags;
    a.ddpfPixelFormat = d.ddpfPixelFormat;
    a.ddpfPixelFormat.dwAlphaBitDepth = 8;
    a.ddpfPixelFormat.dwRGBAlphaBitMask = 0;
    a.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_ALPHA;
    HR(IDirectDraw7_CreateSurface(dd7, &a, &t, NULL), DDERR_INVALIDPARAMS);
    a.ddsCaps.dwCaps |= DDSCAPS_VIDEOMEMORY;
    HR(IDirectDraw7_CreateSurface(dd7, &a, &t, NULL), emulation ? DDERR_NODIRECTDRAWHW : DDERR_INVALIDPARAMS);
    a.ddsCaps.dwCaps &= ~DDSCAPS_ALPHA;
    DDCAPS hw = { 0 };
    hw.dwSize = sizeof hw;
    HR(IDirectDraw7_GetCaps(dd7, &hw, NULL), DD_OK);
    HR(IDirectDraw7_CreateSurface(dd7, &a, &t, NULL), emulation ? DDERR_NODIRECTDRAWHW :
       hw.ddsCaps.dwCaps & DDSCAPS_TEXTURE ? DDERR_UNSUPPORTED : DDERR_NOTEXTUREHW);
    a.ddsCaps.dwCaps = DDSCAPS_TEXTURE;
    HR(IDirectDraw7_CreateSurface(dd7, &a, &t, NULL), DD_OK);
    HR(IDirectDrawSurface7_Lock(t, NULL, &r, DDLOCK_WAIT, NULL), DD_OK);
    CHECK(r.ddsCaps.dwCaps == (DDSCAPS_TEXTURE | DDSCAPS_SYSTEMMEMORY) && r.lPitch == 40 &&
          r.ddpfPixelFormat.dwFlags == DDPF_ALPHA && !r.ddpfPixelFormat.dwRGBAlphaBitMask,
          "alpha texture storage");
    *(DWORD *)r.lpSurface = 0x12345678;
    HR(IDirectDrawSurface7_Unlock(t, NULL), DD_OK);
    DDBLTFX fx = { 0 };
    fx.dwSize = sizeof fx;
    HR(IDirectDrawSurface7_Blt(t, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx), DDERR_UNSUPPORTED);
    HDC dc = NULL;
    HR(IDirectDrawSurface7_GetDC(t, &dc), DDERR_INVALIDPIXELFORMAT);
    IDirectDrawSurface7 *src = NULL;
    HR(IDirectDraw7_CreateSurface(dd7, &a, &src, NULL), DD_OK);
    HR(IDirectDrawSurface7_Blt(t, NULL, src, NULL, DDBLT_WAIT, NULL), DDERR_UNSUPPORTED);
    HR(IDirectDrawSurface7_BltFast(t, 0, 0, src, NULL, DDBLTFAST_WAIT), DDERR_UNSUPPORTED);
    IDirectDrawSurface7_Release(src);
    HR(IDirectDrawSurface7_Lock(t, NULL, &r, DDLOCK_WAIT | DDLOCK_READONLY, NULL), DD_OK);
    CHECK(*(DWORD *)r.lpSurface == 0x12345678, "failed fill changed alpha texture");
    HR(IDirectDrawSurface7_Unlock(t, NULL), DD_OK);
    IDirectDrawSurface7_Release(t);
    IDirectDraw7_Release(dd7);

    d.dwFlags &= ~DDSD_PIXELFORMAT;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DD_OK);
    HR(IDirectDrawSurface_GetCaps(s, &caps), DD_OK);
    CHECK(!!(caps.dwCaps & DDSCAPS_VIDEOMEMORY) == video, "default RGB texture placement");
    IDirectDrawSurface_Release(s);
}

/* DDCAPS2_PRIMARYGAMMA follows the display driver's ramp in the current
 * mode, also on the disabled device of an emulation-only object (Windows
 * 98 SE, Rage Pro). Neither HEL result reports it. GDI agrees with the
 * device. prim: the primary's methods succeed (the driver's ramp, or the
 * built-in 8-bit palette). */
static void t_gamma_caps(int want, int prim)
{
    static DDGAMMARAMP r;
    HDC dc = GetDC(NULL);
    CHECK(!!GetDeviceGammaRamp(dc, &r) == want, "GDI gamma support %d", want);
    ReleaseDC(NULL, dc);
    for (int emu = 0; emu < 2; emu++) {
        IDirectDraw *dd = NULL;
        HR(DirectDrawCreate(emu ? (GUID *)DDCREATE_EMULATIONONLY : NULL, &dd, NULL), DD_OK);
        HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
        DDCAPS hw = { 0 }, sw = { 0 };
        hw.dwSize = sw.dwSize = sizeof hw;
        HR(IDirectDraw_GetCaps(dd, &hw, &sw), DD_OK);
        CHECK(!!(hw.dwCaps2 & DDCAPS2_PRIMARYGAMMA) == want && !(sw.dwCaps2 & DDCAPS2_PRIMARYGAMMA),
              "%s primary gamma caps %x/%x", emu ? "emulation-only" : "normal",
              (unsigned)hw.dwCaps2, (unsigned)sw.dwCaps2);
        IDirectDrawSurface *p = mk_primary(dd, 0);
        IDirectDrawGammaControl *gc = NULL;
        HR(IDirectDrawSurface_QueryInterface(p, &IID_IDirectDrawGammaControl, (void **)&gc), DD_OK);
        HRESULT want_hr = prim ? DD_OK : DDERR_INVALIDPARAMS;
        HR(IDirectDrawGammaControl_GetGammaRamp(gc, 0, &r), want_hr);
        HR(IDirectDrawGammaControl_SetGammaRamp(gc, 0, &r), want_hr);
        IDirectDrawGammaControl_Release(gc);
        IDirectDrawSurface_Release(p);
        CHECK(IDirectDraw_Release(dd) == 0, "gamma caps object still referenced");
    }
}

/* The initialized objects on the primary device share a selection.
 * A second object keeps the first selection alive after Release. */
static void t_emulation(void)
{
    IDirectDraw *a = NULL, *b = NULL;
    IDirectDraw2 *dd = NULL;
    /* An 8-bit desktop: the hosted test drivers have no ramp there,
     * the built-in desktop applies one through the palette. */
    HDC sdc = GetDC(NULL);
    CHECK(GetDeviceCaps(sdc, BITSPIXEL) == 8, "8-bit desktop for the gamma caps");
    ReleaseDC(NULL, sdc);
#ifdef DXTEST_HAL
    t_gamma_caps(0, 0);
#else
    t_gamma_caps(0, 1);
#endif
    HR(DirectDrawCreate((GUID *)DDCREATE_EMULATIONONLY, &a, NULL), DD_OK);
    HR(DirectDrawCreate(NULL, &b, NULL), DD_OK);
    IDirectDraw_Release(a);
    HR(IDirectDraw_QueryInterface(b, &IID_IDirectDraw2, (void **)&dd), DD_OK);
    HR(IDirectDraw2_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
    DDCAPS hw = { 0 }, sw = { 0 };
    hw.dwSize = sw.dwSize = sizeof hw;
    HR(IDirectDraw2_GetCaps(dd, &hw, &sw), DD_OK);
    CHECK(hw.dwCaps == DDCAPS_NOHARDWARE && !hw.dwVidMemTotal && !hw.dwVidMemFree &&
          !sw.dwVidMemTotal && !sw.dwVidMemFree && (sw.dwCaps & DDCAPS_BLT), "emulation caps");
    CHECK((hw.dwCaps2 & DDCAPS2_CERTIFIED) && (sw.dwCaps2 & DDCAPS2_CERTIFIED),
          "disabled device and HEL certification");
    CHECK(hw.dwCaps2 == (DDCAPS2_CANRENDERWINDOWED | DDCAPS2_CERTIFIED) && sw.dwCaps2 == DDCAPS2_CERTIFIED,
          "emulation dwCaps2 %x/%x", (unsigned)hw.dwCaps2, (unsigned)sw.dwCaps2);
    CHECK(sw.dwCKeyCaps == DDCKEYCAPS_SRCBLT && sw.dwSSBCKeyCaps == sw.dwCKeyCaps &&
          sw.dwSVBCKeyCaps == sw.dwCKeyCaps && sw.dwVSBCKeyCaps == sw.dwCKeyCaps, "emulation colour key caps");
    check_hel_stretch(&sw);
    CHECK(sw.dwZBufferBitDepths == DDBD_16, "emulated depth mask");
    t_depth(b, 0);
    t_alpha_surfaces(b, 0, 1);
    t_fourcc_textures(b, 1);
    DDSCAPS q = { DDSCAPS_VIDEOMEMORY };
    DWORD total = 12, avail = 34;
    HR(IDirectDraw2_GetAvailableVidMem(dd, &q, &total, &avail), DDERR_NODIRECTDRAWHW);
    CHECK(total == 12 && avail == 34, "missing driver changed memory query outputs");
    IDirectDrawSurface *p = mk_primary(b, 0);
    HR(IDirectDrawSurface_GetCaps(p, &q), DD_OK);
    CHECK(q.dwCaps & DDSCAPS_SYSTEMMEMORY, "emulated primary in video memory");
    IDirectDrawSurface_Release(p);
    IDirectDrawSurface *s = mk_surface(b, 65, 32, 0, DDSCAPS_OFFSCREENPLAIN);
    HR(IDirectDrawSurface_GetCaps(s, &q), DD_OK);
    CHECK(q.dwCaps == (DDSCAPS_SYSTEMMEMORY | DDSCAPS_OFFSCREENPLAIN), "emulated offscreen caps");
    fill(s, NULL, 77);
    LONG pitch;
    BYTE *pixels = lock(s, &pitch);
    CHECK(pixels[0] == 77 && pixels[31 * pitch] == 77, "emulated fill");
    unlock(s);
    IDirectDrawSurface *dst = mk_surface(b, 65, 32, 0, DDSCAPS_OFFSCREENPLAIN);
    DDBLTFX fx = { 0 };
    fx.dwSize = sizeof fx;
    fill(dst, NULL, 20);
    fx.dwDDFX = DDBLTFX_ROTATE180;
    HR(IDirectDrawSurface_Blt(dst, NULL, s, NULL, DDBLT_DDFX, &fx), DDERR_NOROTATIONHW);
    fx.dwDDFX = DDBLTFX_ARITHSTRETCHY;
    RECT half = { 0, 0, 65, 16 };
    HR(IDirectDrawSurface_Blt(dst, NULL, s, NULL, DDBLT_DDFX, &fx), DDERR_NOSTRETCHHW);
    HR(IDirectDrawSurface_Blt(dst, NULL, s, &half, DDBLT_DDFX, &fx), DDERR_NOSTRETCHHW);
    CHECK(px(dst, 64, 31, 1) == 20, "arithmetic stretch wrote to the destination");
    fx.ddckDestColorkey.dwColorSpaceLowValue = fx.ddckDestColorkey.dwColorSpaceHighValue = 20;
    HR(IDirectDrawSurface_Blt(dst, NULL, s, NULL, DDBLT_KEYDESTOVERRIDE, &fx), DDERR_NOCOLORKEYHW);
    CHECK(px(dst, 0, 0, 1) == 20, "failed blit changed destination");
    fx.ddckSrcColorkey.dwColorSpaceLowValue = 76;
    fx.ddckSrcColorkey.dwColorSpaceHighValue = 78;
    HR(IDirectDrawSurface_Blt(dst, NULL, s, NULL, DDBLT_KEYSRCOVERRIDE, &fx), DD_OK);
    CHECK(px(dst, 0, 0, 1) == 77 && fx.ddckSrcColorkey.dwColorSpaceHighValue == 78, "inline source key");
    DDCOLORKEY key = { 77, 77 };
    HR(IDirectDrawSurface_SetColorKey(s, DDCKEY_SRCBLT | DDCKEY_COLORSPACE, &key), DD_OK);
    HR(IDirectDrawSurface_SetColorKey(s, DDCKEY_SRCBLT | DDCKEY_COLORSPACE, &fx.ddckSrcColorkey), DDERR_NOCOLORKEYHW);
    HR(IDirectDrawSurface_GetColorKey(s, DDCKEY_SRCBLT, &key), DD_OK);
    CHECK(key.dwColorSpaceLowValue == 77 && key.dwColorSpaceHighValue == 77, "failed range replaced the key");
    HR(IDirectDrawSurface_SetColorKey(dst, DDCKEY_DESTBLT, &key), DDERR_NOCOLORKEYHW);
    HR(IDirectDrawSurface_GetColorKey(dst, DDCKEY_DESTBLT, &key), DDERR_NOCOLORKEY);
    HR(IDirectDrawSurface_Blt(dst, NULL, s, NULL, DDBLT_KEYDEST, NULL), DDERR_INVALIDPARAMS);
    HR(IDirectDrawSurface_BltFast(dst, 0, 0, s, NULL, DDBLTFAST_DESTCOLORKEY), DDERR_INVALIDPARAMS);
    IDirectDrawSurface_Release(dst);
    IDirectDrawSurface_Release(s);
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    d.dwWidth = d.dwHeight = 32;
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY;
    HR(IDirectDraw2_CreateSurface(dd, &d, &s, NULL), DDERR_NODIRECTDRAWHW);
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY;
    d.dwFlags |= DDSD_CKDESTBLT;
    d.ddckCKDestBlt = key;
    HR(IDirectDraw2_CreateSurface(dd, &d, &s, NULL), DDERR_NOCOLORKEYHW);
    d.dwFlags = (d.dwFlags & ~DDSD_CKDESTBLT) | DDSD_CKSRCBLT;
    d.ddckCKSrcBlt = fx.ddckSrcColorkey;
    HR(IDirectDraw2_CreateSurface(dd, &d, &s, NULL), DDERR_NOCOLORKEYHW);
    d.ddckCKSrcBlt = key;
    HR(IDirectDraw2_CreateSurface(dd, &d, &s, NULL), DD_OK);
    HR(IDirectDrawSurface_GetColorKey(s, DDCKEY_SRCBLT, &key), DD_OK);
    CHECK(key.dwColorSpaceLowValue == 77 && key.dwColorSpaceHighValue == 77, "key supplied at creation");
    IDirectDrawSurface_Release(s);
    IDirectDraw_Release(b);
    HR(DirectDrawCreate((GUID *)DDCREATE_HARDWAREONLY, &a, NULL), DD_OK);
    HR(IDirectDraw_GetCaps(a, &hw, NULL), DD_OK);
    CHECK(hw.dwCaps == DDCAPS_NOHARDWARE, "DD2 lost emulation");
    IDirectDraw_Release(a);
    IDirectDraw2_Release(dd);
}

static void t_modes(IDirectDraw *dd)
{
    HR(IDirectDraw_EnumDisplayModes(dd, 0, NULL, NULL, mode_cb), DD_OK);
    note("%d display modes", modes_seen);
    CHECK(has_640_8 && has_320_8, "640x480x8 or 320x200x8 not listed");
    CHECK(modes_640_16 <= 1, "640x480x16 listed %d times", modes_640_16);
    /* a GUID of zeros opens the primary display, any other one is unknown */
    GUID zero = { 0, 0, 0, { 0 } }, one = { 1, 0, 0, { 0 } };
    IDirectDraw *z = NULL;
    HR(DirectDrawCreate(&zero, &z, NULL), DD_OK);
    if (z)
        IDirectDraw_Release(z);
    HR(DirectDrawCreate(&one, &z, NULL), DDERR_INVALIDDIRECTDRAWGUID);
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    HR(IDirectDraw_GetDisplayMode(dd, &d), DD_OK);
    note("desktop %ux%ux%u", (unsigned)d.dwWidth, (unsigned)d.dwHeight, (unsigned)d.ddpfPixelFormat.dwRGBBitCount);
}
