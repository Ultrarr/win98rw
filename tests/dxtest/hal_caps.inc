/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of dxtest.c. */

/* The interface exists on both surfaces even without primary gamma. */
static void t_no_gamma(IDirectDrawSurface *s)
{
    IDirectDrawGammaControl *gc = NULL;
    static DDGAMMARAMP ramp;
    HR(IDirectDrawSurface_QueryInterface(s, &IID_IDirectDrawGammaControl, (void **)&gc), DD_OK);
    HR(IDirectDrawGammaControl_GetGammaRamp(gc, 0, &ramp), DDERR_INVALIDPARAMS);
    HR(IDirectDrawGammaControl_SetGammaRamp(gc, 0, &ramp), DDERR_INVALIDPARAMS);
    IDirectDrawGammaControl_Release(gc);
}

/* W16HIGH and the tested Rage Pro drivers retain the high byte of each
 * channel. DirectDraw still returns all 16 bits of the game's request. */
static void check_ramp(IDirectDrawGammaControl *gc, const DDGAMMARAMP *want, WORD mask)
{
    static DDGAMMARAMP got;
    if (gc)
        HR(IDirectDrawGammaControl_GetGammaRamp(gc, 0, &got), DD_OK);
    else {
        HDC dc = GetDC(NULL);
        CHECK(GetDeviceGammaRamp(dc, &got), "read screen gamma");
        ReleaseDC(NULL, dc);
    }
    for (int i = 0; i < 256; i++)
        if (got.red[i] != (want->red[i] & mask) || got.green[i] != (want->green[i] & mask) ||
            got.blue[i] != (want->blue[i] & mask))
            fail_at(++check_no, __FILE__, __LINE__, "%s gamma at %d: %x %x %x", gc ? "primary" : "screen",
                    i, got.red[i], got.green[i], got.blue[i]);
    check_no++;
}

static void t_gamma(IDirectDraw *dd)
{
    static DDGAMMARAMP desk, game, other, r;
    DDCAPS hw = { 0 }, emu = { 0 };
    hw.dwSize = emu.dwSize = sizeof hw;
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
    HR(IDirectDraw_GetCaps(dd, &hw, &emu), DD_OK);
    CHECK(hw.dwCaps2 & DDCAPS2_PRIMARYGAMMA, "no primary gamma");
    CHECK(!(emu.dwCaps2 & DDCAPS2_PRIMARYGAMMA), "HEL reports primary gamma");
    HDC dc = GetDC(NULL);
    CHECK(GetDeviceGammaRamp(dc, &desk), "read desktop gamma");
    ReleaseDC(NULL, dc);
    IDirectDrawSurface *p = mk_primary(dd, 0);
    IDirectDrawGammaControl *gc = NULL;
    HR(IDirectDrawSurface_QueryInterface(p, &IID_IDirectDrawGammaControl, (void **)&gc), DD_OK);
    check_ramp(gc, &desk, 0xffff);
    for (int i = 0; i < 256; i++) {
        game.red[i] = (WORD)(i * 0xe3);
        game.green[i] = (WORD)(i * 0xf1);
        game.blue[i] = (WORD)(i * 0x101);
    }
    HR(IDirectDrawGammaControl_SetGammaRamp(gc, 0, &game), DD_OK);
    check_ramp(gc, &game, 0xffff);
    check_ramp(NULL, &desk, 0xffff);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_FULLSCREEN | DDSCL_EXCLUSIVE), DD_OK);
    HR(IDirectDrawSurface_IsLost(p), DDERR_SURFACELOST);
    HR(IDirectDrawGammaControl_GetGammaRamp(gc, 0, &r), DDERR_SURFACELOST);
    HR(IDirectDrawGammaControl_SetGammaRamp(gc, 0, &desk), DDERR_SURFACELOST);
    check_ramp(NULL, &game, 0xff00);
    HR(IDirectDrawSurface_Restore(p), DD_OK);
    check_ramp(gc, &game, 0xffff);
    for (int i = 0; i < 256; i++)
        game.red[i] = game.green[i];
    HR(IDirectDrawGammaControl_SetGammaRamp(gc, 0, &game), DD_OK);
    check_ramp(NULL, &game, 0xff00);
    SendMessageA(win, WM_ACTIVATEAPP, FALSE, 0);
    check_ramp(NULL, &desk, 0xffff);
    /* The desktop can change its colours while the game is away. */
    other = game;
    for (int i = 0; i < 256; i++)
        other.blue[i] = (WORD)(i * 0xd1);
    dc = GetDC(NULL);
    CHECK(SetDeviceGammaRamp(dc, &other), "change desktop gamma");
    ReleaseDC(NULL, dc);
    SendMessageA(win, WM_ACTIVATEAPP, TRUE, 0);
    check_ramp(NULL, &game, 0xff00);
    HR(IDirectDrawSurface_IsLost(p), DDERR_SURFACELOST);
    HR(IDirectDrawSurface_Restore(p), DD_OK);
    check_ramp(gc, &game, 0xffff);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
    check_ramp(gc, &game, 0xffff);
    check_ramp(NULL, &other, 0xff00);
    dc = GetDC(NULL);
    CHECK(SetDeviceGammaRamp(dc, &desk), "restore desktop gamma");
    ReleaseDC(NULL, dc);
    check_ramp(NULL, &desk, 0xffff);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_FULLSCREEN | DDSCL_EXCLUSIVE), DD_OK);
    HR(IDirectDrawSurface_Restore(p), DD_OK);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_FULLSCREEN | DDSCL_EXCLUSIVE), DD_OK);
    HR(IDirectDrawSurface_IsLost(p), DD_OK);
    IDirectDrawGammaControl_Release(gc);
    check_ramp(NULL, &game, 0xff00);
    IDirectDrawSurface_Release(p);
    check_ramp(NULL, &desk, 0xffff);
    /* Losing the mode ends the current screen override. The primary
     * keeps its full curve even if GDI last programmed another one. */
    p = mk_primary(dd, 0);
    HR(IDirectDrawSurface_QueryInterface(p, &IID_IDirectDrawGammaControl, (void **)&gc), DD_OK);
    HR(IDirectDrawGammaControl_SetGammaRamp(gc, 0, &game), DD_OK);
    dc = GetDC(NULL);
    CHECK(SetDeviceGammaRamp(dc, &other), "override game gamma");
    ReleaseDC(NULL, dc);
    HR(IDirectDraw_SetDisplayMode(dd, 640, 480, 8), DD_OK);
    HR(IDirectDrawGammaControl_GetGammaRamp(gc, 0, &r), DDERR_INVALIDPARAMS);
    HR(IDirectDraw_SetDisplayMode(dd, 640, 480, 16), DD_OK);
    HR(IDirectDrawGammaControl_GetGammaRamp(gc, 0, &r), DDERR_SURFACELOST);
    check_ramp(NULL, &other, 0xff00);
    HR(IDirectDrawSurface_Restore(p), DD_OK);
    check_ramp(gc, &game, 0xffff);
    check_ramp(NULL, &other, 0xff00);
    HR(IDirectDrawGammaControl_SetGammaRamp(gc, 0, &game), DD_OK);
    check_ramp(NULL, &game, 0xff00);
    IDirectDrawGammaControl_Release(gc);
    IDirectDrawSurface_Release(p);
    check_ramp(NULL, &other, 0xff00);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
    dc = GetDC(NULL);
    CHECK(SetDeviceGammaRamp(dc, &desk), "reset desktop after mode change");
    ReleaseDC(NULL, dc);
}

/* Windows 98 SE with a local heap only. A query for a missing heap
 * returns zero, but creating a surface there fails. */
static void t_memory_location(IDirectDraw2 *dd, DWORD heap, DWORD left)
{
    DDSCAPS q = { DDSCAPS_OFFSCREENPLAIN | DDSCAPS_NONLOCALVIDMEM };
    DWORD total = 1, avail = 2;
    HR(IDirectDraw2_GetAvailableVidMem(dd, &q, &total, &avail), DD_OK);
    CHECK(!total && !avail, "nonlocal bytes %u/%u", (unsigned)avail, (unsigned)total);
    q.dwCaps |= DDSCAPS_VIDEOMEMORY;
    avail = 1;
    HR(IDirectDraw2_GetAvailableVidMem(dd, &q, NULL, &avail), DD_OK);
    CHECK(!avail, "nonlocal free %u", (unsigned)avail);
    q.dwCaps = DDSCAPS_SYSTEMMEMORY | DDSCAPS_OFFSCREENPLAIN;
    total = 1;
    avail = 2;
    HR(IDirectDraw2_GetAvailableVidMem(dd, &q, &total, &avail), DDERR_INVALIDPARAMS);
    CHECK(total == 1 && avail == 2, "invalid query changed output");

    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    d.dwWidth = 64;
    d.dwHeight = 32;
    IDirectDrawSurface *s = NULL;
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_NONLOCALVIDMEM;
    HR(IDirectDraw2_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDCAPS);
    d.ddsCaps.dwCaps |= DDSCAPS_VIDEOMEMORY;
    HR(IDirectDraw2_CreateSurface(dd, &d, &s, NULL), DDERR_NONONLOCALVIDMEM);
    CHECK(!s, "nonlocal surface returned");
    d.ddsCaps.dwCaps |= DDSCAPS_LOCALVIDMEM;
    HR(IDirectDraw2_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDCAPS);
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_LOCALVIDMEM;
    HR(IDirectDraw2_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDCAPS);
    d.ddsCaps.dwCaps |= DDSCAPS_VIDEOMEMORY;
    HR(IDirectDraw2_GetAvailableVidMem(dd, &d.ddsCaps, &total, &avail), DD_OK);
    CHECK(total == heap && avail == left, "local heap %u/%u", (unsigned)avail, (unsigned)total);
    HR(IDirectDraw2_CreateSurface(dd, &d, &s, NULL), DD_OK);
    HR(IDirectDrawSurface_GetCaps(s, &q), DD_OK);
    CHECK(q.dwCaps == d.ddsCaps.dwCaps, "local surface caps %x", (unsigned)q.dwCaps);
    IDirectDrawSurface_Release(s);
}

/* What the driver's caps rule out (VMPROBE /C on Windows 98 SE): the width
 * comes first, then the kind of surface, then the missing nonlocal heap. */
static void t_driver_takes(IDirectDraw2 *dd)
{
    DDCAPS hw = { 0 };
    hw.dwSize = sizeof hw;
    HR(IDirectDraw2_GetCaps(dd, &hw, NULL), DD_OK);
    DDSURFACEDESC cur = { 0 }, d = { 0 };
    cur.dwSize = d.dwSize = sizeof d;
    HR(IDirectDraw2_GetDisplayMode(dd, &cur), DD_OK);
    IDirectDrawSurface *s = NULL;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    d.dwWidth = cur.dwWidth + 1;
    d.dwHeight = 2;
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY;
    HR(IDirectDraw2_CreateSurface(dd, &d, &s, NULL), DD_OK);
    IDirectDrawSurface_Release(s);
    if (!(hw.dwCaps2 & DDCAPS2_WIDESURFACES)) {
        static const DWORD kinds[] = { DDSCAPS_OFFSCREENPLAIN, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY,
            DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM,
            DDSCAPS_TEXTURE, DDSCAPS_TEXTURE | DDSCAPS_VIDEOMEMORY };
        for (int i = 0; i < (int)(sizeof kinds / sizeof *kinds); i++) {
            d.ddsCaps.dwCaps = kinds[i];
            HR(IDirectDraw2_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDPARAMS);
        }
    }
    d.dwWidth = 64;
    if (!(hw.ddsCaps.dwCaps & DDSCAPS_TEXTURE)) {
        d.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_VIDEOMEMORY;
        HR(IDirectDraw2_CreateSurface(dd, &d, &s, NULL), DDERR_NOTEXTUREHW);
        d.ddsCaps.dwCaps |= DDSCAPS_NONLOCALVIDMEM;
        HR(IDirectDraw2_CreateSurface(dd, &d, &s, NULL), DDERR_NOTEXTUREHW);
        d.ddsCaps.dwCaps = DDSCAPS_TEXTURE;
        HR(IDirectDraw2_CreateSurface(dd, &d, &s, NULL), DD_OK);
        DDSCAPS c = { 0 };
        HR(IDirectDrawSurface_GetCaps(s, &c), DD_OK);
        CHECK(c.dwCaps & DDSCAPS_SYSTEMMEMORY, "texture caps %x", (unsigned)c.dwCaps);
        IDirectDrawSurface_Release(s);
    }
    if (!(hw.ddsCaps.dwCaps & DDSCAPS_ZBUFFER)) {
        d.dwFlags |= DDSD_ZBUFFERBITDEPTH;
        d.dwZBufferBitDepth = 16;
        d.ddsCaps.dwCaps = DDSCAPS_ZBUFFER | DDSCAPS_VIDEOMEMORY;
        HR(IDirectDraw2_CreateSurface(dd, &d, &s, NULL), DDERR_NOZBUFFERHW);
        d.ddsCaps.dwCaps = DDSCAPS_ZBUFFER;
        HR(IDirectDraw2_CreateSurface(dd, &d, &s, NULL), DD_OK);
        IDirectDrawSurface_Release(s);
    }
    note("surfaces the driver's caps rule out: PASS");
}

/* What Windows 98 SE refuses or places alike with every driver seen
 * (VMPROBE /C on the S3 Trio64V2/DX, the GD5429 and the Rage Pro). */
static void t_kinds(IDirectDraw2 *dd)
{
    static const DWORD places[] = { 0, DDSCAPS_VIDEOMEMORY, DDSCAPS_SYSTEMMEMORY };
    DDSURFACEDESC cur = { 0 }, d = { 0 };
    cur.dwSize = d.dwSize = sizeof d;
    HR(IDirectDraw2_GetDisplayMode(dd, &cur), DD_OK);
    IDirectDrawSurface *s = NULL;
    DDSCAPS c = { 0 };
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    for (int i = 0; i < 3; i++) {
        d.dwWidth = 64;
        d.dwHeight = 32;
        d.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_OFFSCREENPLAIN | places[i];
        HR(IDirectDraw2_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDCAPS);
        d.dwHeight = 48;                /* not a power of two */
        d.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_MIPMAP | places[i];
        HR(IDirectDraw2_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDPARAMS);
        d.ddsCaps.dwCaps |= DDSCAPS_COMPLEX;
        HR(IDirectDraw2_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDPARAMS);
        d.dwHeight = 32;
        /* a 3D target or no kind at all: in the screen's format, video memory first */
        for (int k = 0; k < 3; k++) {
            static const DWORD kinds[] = { DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE, DDSCAPS_3DDEVICE, 0 };
            d.ddsCaps.dwCaps = kinds[k] | places[i];
            HR(IDirectDraw2_CreateSurface(dd, &d, &s, NULL), DD_OK);
            HR(IDirectDrawSurface_GetCaps(s, &c), DD_OK);
            CHECK(c.dwCaps == (kinds[k] | (i == 2 ? DDSCAPS_SYSTEMMEMORY : DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM)),
                  "kind %d place %d: caps %x", k, i, (unsigned)c.dwCaps);
            IDirectDrawSurface_Release(s);
        }
        /* another format than the screen's */
        d.dwFlags |= DDSD_PIXELFORMAT;
        d.ddpfPixelFormat.dwSize = sizeof d.ddpfPixelFormat;
        d.ddpfPixelFormat.dwFlags = DDPF_RGB;
        d.ddpfPixelFormat.dwRGBBitCount = 16;
        d.ddpfPixelFormat.dwRBitMask = cur.ddpfPixelFormat.dwRBitMask == 0x7C00 ? 0xF800 : 0x7C00;
        d.ddpfPixelFormat.dwGBitMask = cur.ddpfPixelFormat.dwRBitMask == 0x7C00 ? 0x7E0 : 0x3E0;
        d.ddpfPixelFormat.dwBBitMask = 0x1F;
        d.ddsCaps.dwCaps = DDSCAPS_3DDEVICE | places[i];
        HR(IDirectDraw2_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDPIXELFORMAT);
        d.ddsCaps.dwCaps = places[i];
        HR(IDirectDraw2_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDPIXELFORMAT);
        d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | places[i];
        if (i == 1)
            HR(IDirectDraw2_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDPIXELFORMAT);
        else {
            HR(IDirectDraw2_CreateSurface(dd, &d, &s, NULL), DD_OK);
            HR(IDirectDrawSurface_GetCaps(s, &c), DD_OK);
            CHECK(c.dwCaps == (DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY), "other format in %x", (unsigned)c.dwCaps);
            IDirectDrawSurface_Release(s);
        }
        d.dwFlags &= ~DDSD_PIXELFORMAT;
    }
    note("kinds and formats of surfaces: PASS");
}

static void t_hardware_only(void)
{
    IDirectDraw *a = NULL, *b = NULL;
    IDirectDraw7 *no = NULL;
    HR(DirectDrawCreate((GUID *)DDCREATE_HARDWAREONLY, &a, NULL), DD_OK);
    HR(IDirectDraw_SetCooperativeLevel(a, win, DDSCL_NORMAL), DD_OK);
    HR(DirectDrawCreateEx((GUID *)DDCREATE_EMULATIONONLY, (void **)&no, &IID_IDirectDraw7, NULL), E_FAIL);
    CHECK(!no, "mixed creation returned an object");
    DDCAPS hw = { 0 }, sw = { 0 };
    hw.dwSize = sw.dwSize = sizeof hw;
    HR(IDirectDraw_GetCaps(a, &hw, &sw), DD_OK);
    CHECK(!sw.dwCaps && !sw.dwCaps2 && !sw.dwPalCaps && !sw.dwZBufferBitDepths && hw.dwVidMemFree,
          "hardware only caps");
    CHECK(hw.dwCaps2 & DDCAPS2_CERTIFIED, "hardware only certification");
    IDirectDrawSurface *src = mk_surface(a, 64, 32, 0, DDSCAPS_OFFSCREENPLAIN);
    IDirectDrawSurface *dst = mk_surface(a, 64, 32, 0, DDSCAPS_OFFSCREENPLAIN);
    fill(src, NULL, 77);
    fill(dst, NULL, 20);
    DDBLTFX fx = { 0 };
    fx.dwSize = sizeof fx;
    fx.dwDDFX = DDBLTFX_MIRRORLEFTRIGHT;
    HR(IDirectDrawSurface_Blt(dst, NULL, src, NULL, DDBLT_DDFX, &fx), DDERR_NOMIRRORHW);
    RECT small = { 0, 0, 32, 16 };
    HR(IDirectDrawSurface_Blt(dst, NULL, src, &small, DDBLT_WAIT, NULL), DDERR_NOSTRETCHHW);
    CHECK(px(dst, 0, 0, 1) == 20, "hardware only used a software fallback");
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    d.dwWidth = 65;
    d.dwHeight = 32;
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY;
    IDirectDrawSurface *s = NULL;
    HR(IDirectDraw_CreateSurface(a, &d, &s, NULL), DDERR_OUTOFVIDEOMEMORY);
    d.dwFlags |= DDSD_ZBUFFERBITDEPTH;
    d.dwZBufferBitDepth = 16;
    d.ddsCaps.dwCaps = DDSCAPS_ZBUFFER | DDSCAPS_SYSTEMMEMORY;
    HR(IDirectDraw_CreateSurface(a, &d, &s, NULL), DDERR_NOZBUFFERHW);
    d.ddsCaps.dwCaps = DDSCAPS_ZBUFFER | DDSCAPS_VIDEOMEMORY;
    d.dwZBufferBitDepth = 32;
    HR(IDirectDraw_CreateSurface(a, &d, &s, NULL),
       hw.ddsCaps.dwCaps & DDSCAPS_ZBUFFER ? DDERR_UNSUPPORTED : DDERR_NOZBUFFERHW);
    d.dwFlags &= ~DDSD_ZBUFFERBITDEPTH;
    d.ddsCaps.dwCaps = DDSCAPS_TEXTURE | DDSCAPS_SYSTEMMEMORY;
    HR(IDirectDraw_CreateSurface(a, &d, &s, NULL), DDERR_NOTEXTUREHW);
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY;
    HR(DirectDrawCreate(NULL, &b, NULL), DD_OK);
    IDirectDraw_Release(b);
    HR(IDirectDraw_GetCaps(a, NULL, &sw), DD_OK);
    CHECK(sw.dwCaps & DDCAPS_BLT, "default device did not enable the HEL");
    HR(IDirectDrawSurface_Blt(dst, NULL, src, &small, DDBLT_WAIT, NULL), DD_OK);
    CHECK(px(dst, 0, 0, 1) == 77, "HEL unavailable to existing surfaces");
    IDirectDrawSurface_Release(dst);
    IDirectDrawSurface_Release(src);
    HR(IDirectDraw_CreateSurface(a, &d, &s, NULL), DD_OK);
    IDirectDrawSurface_Release(s);
    IDirectDraw_Release(a);
    note("shared DirectDraw creation modes: PASS");
}

/* Toggle one bit per column and leave an exact match at the end.
 * The copied pixels spell out the effective source comparison mask. */
enum key_copy { KEY_PLAIN, KEY_FAST, KEY_WIDE, KEY_MIRROR, KEY_OVERRIDE };

static void check_source_mask(IDirectDrawSurface *s, IDirectDrawSurface *d, enum key_copy op, DWORD expected)
{
    RECT to = { 0, 0, op == KEY_WIDE ? 66 : 33, 1 };
    fill(d, NULL, 0x55);
    if (op == KEY_FAST)
        HR(IDirectDrawSurface_BltFast(d, 0, 0, s, NULL, DDBLTFAST_SRCCOLORKEY | DDBLTFAST_WAIT), DD_OK);
    else {
        DDBLTFX fx = { 0 };
        fx.dwSize = sizeof fx;
        fx.dwDDFX = DDBLTFX_MIRRORLEFTRIGHT;
        fx.ddckSrcColorkey.dwColorSpaceLowValue = fx.ddckSrcColorkey.dwColorSpaceHighValue = 1;
        DWORD flags = op == KEY_OVERRIDE ? DDBLT_KEYSRCOVERRIDE : DDBLT_KEYSRC;
        if (op == KEY_MIRROR)
            flags |= DDBLT_DDFX;
        HR(IDirectDrawSurface_Blt(d, &to, s, NULL, flags | DDBLT_WAIT, &fx), DD_OK);
    }
    DWORD *p = (DWORD *)lock(d, NULL);
    for (int x = 0; x < to.right; x++) {
        int bit = op == KEY_MIRROR ? 32 - x : op == KEY_WIDE ? x / 2 : x;
        DWORD value = bit < 32 ? 1u << bit : 0;
        CHECK(p[x] == ((value & expected) ? value : 0x55), "source mask %08lx op %d column %d: %08lx",
              expected, op, x, p[x]);
    }
    unlock(d);
}

static void t_source_mask(IDirectDraw *dd, DWORD desktop)
{
    DWORD caps = DDSCAPS_SYSTEMMEMORY | DDSCAPS_OFFSCREENPLAIN;
    IDirectDrawSurface *s = mk_surface(dd, 33, 1, 32, caps);
    IDirectDrawSurface *d = mk_surface(dd, 66, 1, 32, caps);
    DWORD *p = (DWORD *)lock(s, NULL);
    for (int i = 0; i < 32; i++)
        p[i] = 1u << i;
    p[32] = 0;
    unlock(s);
    DDCOLORKEY key = { 0, 0 };
    HR(IDirectDrawSurface_SetColorKey(s, DDCKEY_SRCBLT, &key), DD_OK);
    DWORD first = desktop == 0x70006 ? 0xFFFFFF : desktop;
    check_source_mask(s, d, KEY_PLAIN, first);
    if (desktop == 0x70006) {
        /* Overlap selects the current format, even through BltFast.
         * The first pixel (1) stays transparent, the second (2) moves. */
        RECT part = { 0, 0, 32, 1 };
        HR(IDirectDrawSurface_SetColorKey(d, DDCKEY_SRCBLT, &key), DD_OK);
        HR(IDirectDrawSurface_BltFast(d, 1, 0, d, &part, DDBLTFAST_SRCCOLORKEY), DD_OK);
        CHECK(px(d, 1, 0, 4) == 2 && px(d, 2, 0, 4) == 2, "overlapping key comparison");
        fill(d, NULL, 0x55);
        HR(IDirectDrawSurface_BltFast(d, 0, 0, s, &part, DDBLTFAST_SRCCOLORKEY), DD_OK);
        CHECK(px(d, 0, 0, 4) == 0x55 && px(d, 1, 0, 4) == 2, "partial source reused full mask");
        check_source_mask(s, d, KEY_FAST, first);
    }
    check_source_mask(s, d, KEY_MIRROR, desktop);
    check_source_mask(s, d, KEY_WIDE, desktop);
    check_source_mask(s, d, KEY_FAST, first);
    if (desktop == 0x70006)
        check_source_mask(s, d, KEY_OVERRIDE, first); /* 1 and 0 now compare alike */
    DDSURFACEDESC l = { 0 };
    l.dwSize = sizeof l;
    HR(IDirectDrawSurface_Lock(s, NULL, &l, DDLOCK_WAIT | DDLOCK_READONLY, NULL), DD_OK);
    unlock(s);
    check_source_mask(s, d, KEY_PLAIN, desktop);
    IDirectDrawSurface *other = mk_surface(dd, 8, 1, 8, caps);
    IDirectDrawSurface_Release(other);
    check_source_mask(s, d, KEY_WIDE, 0xFFFFFF);
    check_source_mask(s, d, KEY_FAST, desktop);
    fill(s, NULL, 1);
    HR(IDirectDrawSurface_BltFast(d, 0, 0, s, NULL, DDBLTFAST_SRCCOLORKEY), DD_OK);
    CHECK(px(d, 0, 0, 4) == 1, "fill kept old source mask");
    IDirectDrawSurface_Release(d);
    IDirectDrawSurface_Release(s);
}
