/* NOHAL.EXE - what DirectDraw answers when the installed display driver
 * has no DirectDraw HAL, Windows 98 and win98rw: the same questions to
 * the default device, to an emulation-only and to a hardware-only one.
 * GetCaps, video memory, the primary and offscreen surfaces of every
 * location, on the desktop and full screen at 640x480x8, x16 and
 * 320x200x8, flipping chains (where the pages are, a Flip without
 * DDFLIP_WAIT, the scan line), colour keys, lost surfaces after a mode
 * change and a depth change of the desktop under a live object.
 * The log goes to C:\NOHAL.LOG (appended) and the emulator debug
 * console, or the console alone with /T.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#define DIRECTDRAW_VERSION 0x0700
#include <windows.h>
#include <ddraw.h>
#include <stddef.h>

static const GUID iid_dd2 = { 0xB3A6F3E0, 0x2B43, 0x11CF, { 0xA2, 0xDE, 0x00, 0xAA, 0x00, 0xB9, 0x33, 0x56 } };
static const GUID iid_dd4 = { 0x9c59509a, 0x39bd, 0x11d1, { 0x8c, 0x4a, 0x00, 0xc0, 0x4f, 0xd9, 0x30, 0xc5 } };
static const GUID iid_gamma = { 0x69C11C3E, 0xB46B, 0x11D1, { 0xAD, 0x7A, 0x00, 0xC0, 0x4F, 0xC2, 0x9B, 0x4E } };
static HANDLE log_file;
static HWND win;
static char line[400];
static IDirectDraw2 *dd;
static const char *dev;

void *memset(void *d, int c, size_t n)
{
    char *p = d;
    while (n--)
        *p++ = (char)c;
    return d;
}

static void put(void)
{
    if (log_file) {
        DWORD n;
        WriteFile(log_file, line, (DWORD)lstrlenA(line), &n, NULL);
        WriteFile(log_file, "\r\n", 2, &n, NULL);
        FlushFileBuffers(log_file);
    }
    for (const char *s = line; *s; s++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
    __asm__ volatile("outb %0, $0xe9" :: "a"((char)'\n'));
}

#define SAY(...) do { int n_ = wsprintfA(line, "NOHAL: %s: ", dev); wsprintfA(line + n_, __VA_ARGS__); put(); } while (0)

static void pump(void)
{
    MSG m;
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
        DispatchMessageA(&m);
}

static void caps(const char *who, const DDCAPS *c)
{
    SAY("%s caps %08lx caps2 %08lx key %08lx fx %08lx pal %08lx sv %08lx", who, c->dwCaps, c->dwCaps2, c->dwCKeyCaps,
        c->dwFXCaps, c->dwPalCaps, c->dwSVCaps);
    SAY("%s surf %08lx old %08lx z %08lx alpha %08lx rop3 %08lx mem %lu/%lu fourcc %lu overlays %lu", who,
        c->ddsCaps.dwCaps, c->ddsOldCaps.dwCaps, c->dwZBufferBitDepths, c->dwAlphaBltConstBitDepths, c->dwRops[6],
        c->dwVidMemFree, c->dwVidMemTotal, c->dwNumFourCCCodes, c->dwMaxVisibleOverlays);
    SAY("%s svb %08lx/%08lx/%08lx vsb %08lx/%08lx/%08lx ssb %08lx/%08lx/%08lx nlvb %08lx", who, c->dwSVBCaps,
        c->dwSVBCKeyCaps, c->dwSVBFXCaps, c->dwVSBCaps, c->dwVSBCKeyCaps, c->dwVSBFXCaps, c->dwSSBCaps,
        c->dwSSBCKeyCaps, c->dwSSBFXCaps, c->dwNLVBCaps);
}

static void device(void)
{
    DDCAPS hw, em;
    memset(&hw, 0, sizeof hw);
    memset(&em, 0, sizeof em);
    hw.dwSize = em.dwSize = sizeof hw;
    SAY("GetCaps %08lx", IDirectDraw2_GetCaps(dd, &hw, &em));
    caps("device", &hw);
    caps("HEL", &em);
    static const DWORD kinds[] = { 0, DDSCAPS_VIDEOMEMORY, DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM,
                                   DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM, DDSCAPS_TEXTURE, DDSCAPS_SYSTEMMEMORY };
    for (int i = 0; i < 6; i++) {
        DDSCAPS q = { kinds[i] };
        DWORD t = 12, f = 34;
        HRESULT hr = IDirectDraw2_GetAvailableVidMem(dd, &q, &t, &f);
        SAY("GetAvailableVidMem %08lx: %08lx %lu/%lu", kinds[i], hr, f, t);
    }
    DWORD n = 0, hz = 0, sl = 0;
    WINBOOL vb;
    HRESULT hr = IDirectDraw2_GetFourCCCodes(dd, &n, NULL);
    SAY("GetFourCCCodes %08lx %lu", hr, n);
    hr = IDirectDraw2_GetScanLine(dd, &sl);
    HRESULT h2 = IDirectDraw2_GetVerticalBlankStatus(dd, &vb), h3 = IDirectDraw2_GetMonitorFrequency(dd, &hz);
    SAY("GetScanLine %08lx, GetVerticalBlankStatus %08lx, GetMonitorFrequency %08lx, WaitForVerticalBlank %08lx", hr, h2, h3,
        IDirectDraw2_WaitForVerticalBlank(dd, DDWAITVB_BLOCKBEGIN, NULL));
    IDirectDraw4 *d4;
    if (!IDirectDraw2_QueryInterface(dd, &iid_dd4, (void **)&d4)) {
        static DDDEVICEIDENTIFIER id;
        hr = IDirectDraw4_GetDeviceIdentifier(d4, &id, 0);
        SAY("GetDeviceIdentifier %08lx \"%s\", TestCooperativeLevel %08lx", hr, id.szDescription,
            IDirectDraw4_TestCooperativeLevel(d4));
        IDirectDraw4_Release(d4);
    }
}

static BYTE *at_of(IDirectDrawSurface *s, LONG *pitch, HRESULT *hr)
{
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    *hr = IDirectDrawSurface_Lock(s, NULL, &d, DDLOCK_WAIT, NULL);
    *pitch = d.lPitch;
    if (*hr)
        return NULL;
    IDirectDrawSurface_Unlock(s, NULL);
    return d.lpSurface;
}

/* below 80000000h: the program's own memory */
static const char *place(const BYTE *p) { return !p ? "nowhere" : (DWORD)p < 0x80000000 ? "own" : "shared"; }

static void show(const char *what, IDirectDrawSurface *s)
{
    DDSCAPS c = { 0 };
    LONG pitch;
    HRESULT hr;
    BYTE *p = at_of(s, &pitch, &hr);
    IDirectDrawSurface_GetCaps(s, &c);
    SAY("%s: caps %08lx pitch %ld, Lock %08lx, %s memory", what, c.dwCaps, pitch, hr, place(p));
}

static HRESULT make(DWORD flags, DWORD caps, DWORD w, DWORD backs, const DDPIXELFORMAT *pf, IDirectDrawSurface **s)
{
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | flags;
    d.ddsCaps.dwCaps = caps;
    d.dwWidth = w;
    d.dwHeight = 32;
    d.dwBackBufferCount = backs;
    if (pf) {
        d.dwFlags |= DDSD_PIXELFORMAT;
        d.ddpfPixelFormat = *pf;
    }
    *s = NULL;
    return IDirectDraw2_CreateSurface(dd, &d, s, NULL);
}

static void surfaces(void)
{
    static const DWORD kinds[] = { 0, DDSCAPS_OFFSCREENPLAIN, DDSCAPS_TEXTURE, DDSCAPS_TEXTURE | DDSCAPS_MIPMAP,
                                   DDSCAPS_3DDEVICE | DDSCAPS_OFFSCREENPLAIN, DDSCAPS_ZBUFFER, DDSCAPS_OVERLAY };
    static const DWORD where[] = { 0, DDSCAPS_SYSTEMMEMORY, DDSCAPS_VIDEOMEMORY, DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM,
                                   DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM };
    IDirectDrawSurface *s;
    char w[80];
    for (int k = 0; k < 7; k++)
        for (int m = 0; m < 5; m++)
            for (DWORD x = 64; x <= 2048; x += 1984) {
                DDPIXELFORMAT z;
                memset(&z, 0, sizeof z);
                z.dwSize = sizeof z;
                z.dwFlags = DDPF_ZBUFFER;
                z.dwZBufferBitDepth = 16;
                z.dwZBitMask = 0xFFFF;
                DWORD c = kinds[k] | where[m];
                HRESULT hr = make(DDSD_WIDTH | DDSD_HEIGHT, c, x, 0, kinds[k] == DDSCAPS_ZBUFFER ? &z : NULL, &s);
                wsprintfA(w, "surface %08lx width %lu", c, x);
                if (hr)
                    SAY("%s: %08lx", w, hr);
                else {
                    show(w, s);
                    IDirectDrawSurface_Release(s);
                }
            }
    static const DWORD chains[] = { 0, DDSCAPS_SYSTEMMEMORY, DDSCAPS_VIDEOMEMORY };
    for (int m = 0; m < 3; m++) {       /* an offscreen flipping chain */
        DWORD c = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_FLIP | DDSCAPS_COMPLEX | chains[m];
        HRESULT hr = make(DDSD_WIDTH | DDSD_HEIGHT | DDSD_BACKBUFFERCOUNT, c, 64, 1, NULL, &s);
        SAY("offscreen chain %08lx: %08lx", c, hr);
        if (!hr)
            IDirectDrawSurface_Release(s);
    }
    for (int f = 0; f < 2; f++) {       /* packed YUV and 5-6-5 textures */
        DDPIXELFORMAT y;
        memset(&y, 0, sizeof y);
        y.dwSize = sizeof y;
        y.dwFlags = f ? DDPF_RGB : DDPF_FOURCC;
        y.dwFourCC = f ? 0 : MAKEFOURCC('Y', 'U', 'Y', '2');
        y.dwRGBBitCount = 16;
        if (f) {
            y.dwRBitMask = 0xF800;
            y.dwGBitMask = 0x7E0;
            y.dwBBitMask = 0x1F;
        }
        static const DWORD k2[] = { DDSCAPS_OFFSCREENPLAIN, DDSCAPS_TEXTURE, DDSCAPS_OVERLAY, DDSCAPS_OVERLAY | DDSCAPS_VIDEOMEMORY };
        for (int k = 0; k < 4; k++) {
            HRESULT hr = make(DDSD_WIDTH | DDSD_HEIGHT, k2[k], 64, 0, &y, &s);
            wsprintfA(w, "%s %08lx", f ? "565" : "YUY2", k2[k]);
            if (hr)
                SAY("%s: %08lx", w, hr);
            else {
                show(w, s);
                IDirectDrawSurface_Release(s);
            }
        }
    }
}

static void keys(IDirectDrawSurface *p)
{
    static const DWORD where[] = { DDCKEY_SRCBLT, DDCKEY_DESTBLT, DDCKEY_SRCBLT | DDCKEY_COLORSPACE,
                                   DDCKEY_DESTBLT | DDCKEY_COLORSPACE, DDCKEY_SRCOVERLAY, DDCKEY_DESTOVERLAY };
    IDirectDrawSurface *s, *d;
    if (make(DDSD_WIDTH | DDSD_HEIGHT, DDSCAPS_OFFSCREENPLAIN, 64, 0, NULL, &s))
        return;
    if (make(DDSD_WIDTH | DDSD_HEIGHT, DDSCAPS_OFFSCREENPLAIN, 64, 0, NULL, &d))
        return;
    for (int i = 0; i < 6; i++) {
        DDCOLORKEY k = { 3, i == 2 || i == 3 ? 5 : 3 };
        HRESULT a = IDirectDrawSurface_SetColorKey(s, where[i], &k);
        SAY("SetColorKey %lx: offscreen %08lx, primary %08lx", where[i], a, p ? IDirectDrawSurface_SetColorKey(p, where[i], &k) : 1);
    }
    IDirectDrawSurface *to[2] = { d, p };
    for (int t = 0; t < 2; t++) {
        IDirectDrawSurface *o = to[t];
        if (!o)
            continue;
        const char *n = t ? "primary" : "offscreen";
        DDBLTFX fx;
        memset(&fx, 0, sizeof fx);
        fx.dwSize = sizeof fx;
        RECT all = { 0, 0, 64, 32 }, half = { 0, 0, 32, 32 };
        HRESULT fill = IDirectDrawSurface_Blt(o, &all, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
        HRESULT copy = IDirectDrawSurface_Blt(o, &all, s, &all, DDBLT_WAIT, NULL);
        HRESULT async = IDirectDrawSurface_Blt(o, &all, s, &all, DDBLT_ASYNC, NULL);
        HRESULT size = IDirectDrawSurface_Blt(o, &all, s, &half, DDBLT_WAIT, NULL);
        HRESULT fast = IDirectDrawSurface_BltFast(o, 0, 0, s, &all, DDBLTFAST_WAIT | DDBLTFAST_SRCCOLORKEY);
        SAY("Blt to %s: fill %08lx copy %08lx async %08lx stretch %08lx BltFast key %08lx", n, fill, copy, async, size, fast);
        fx.ddckDestColorkey.dwColorSpaceLowValue = fx.ddckDestColorkey.dwColorSpaceHighValue = 3;
        HRESULT dk = IDirectDrawSurface_Blt(o, &all, s, &all, DDBLT_KEYDESTOVERRIDE | DDBLT_WAIT, &fx);
        fx.dwDDFX = DDBLTFX_MIRRORLEFTRIGHT;
        HRESULT mi = IDirectDrawSurface_Blt(o, &all, s, &all, DDBLT_DDFX | DDBLT_WAIT, &fx);
        fx.dwROP = PATCOPY;
        HRESULT pc = IDirectDrawSurface_Blt(o, &all, s, &all, DDBLT_ROP | DDBLT_WAIT, &fx);
        fx.dwROP = SRCPAINT;
        HRESULT sp = IDirectDrawSurface_Blt(o, &all, s, &all, DDBLT_ROP | DDBLT_WAIT, &fx);
        HRESULT st = IDirectDrawSurface_GetBltStatus(o, DDGBS_CANBLT), sd = IDirectDrawSurface_GetBltStatus(o, DDGBS_ISBLTDONE);
        SAY("Blt to %s: dest key %08lx mirror %08lx PATCOPY %08lx SRCPAINT %08lx, status %08lx %08lx", n, dk, mi, pc, sp, st, sd);
    }
    IDirectDrawSurface_Release(s);
    IDirectDrawSurface_Release(d);
}

static void gamma(IDirectDrawSurface *p)
{
    IDirectDrawGammaControl *g;
    static DDGAMMARAMP r;
    HRESULT hr = IDirectDrawSurface_QueryInterface(p, &iid_gamma, (void **)&g);
    HRESULT h2 = hr ? 1 : IDirectDrawGammaControl_GetGammaRamp(g, 0, &r);
    SAY("gamma: interface %08lx, GetGammaRamp %08lx", hr, h2);
    if (!hr)
        IDirectDrawGammaControl_Release(g);
}

static void chain(DWORD mem, DWORD backs)
{
    IDirectDrawSurface *p, *b = NULL, *g = NULL;
    HRESULT hr = make(DDSD_BACKBUFFERCOUNT, DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX | mem, 0, backs, NULL, &p);
    SAY("chain of %lu, location %08lx: %08lx", backs + 1, mem, hr);
    if (hr)
        return;
    DDSCAPS c = { DDSCAPS_BACKBUFFER };
    hr = IDirectDrawSurface_GetAttachedSurface(p, &c, &b);
    if (hr) {
        SAY("no back buffer: %08lx", hr);
        IDirectDrawSurface_Release(p);
        return;
    }
    show("front", p);
    show("back", b);
    LONG pitch;
    BYTE *f0 = at_of(p, &pitch, &hr), *b0 = at_of(b, &pitch, &hr);
    HRESULT f[6];
    for (int i = 0; i < 6; i++)
        f[i] = IDirectDrawSurface_Flip(p, NULL, i < 4 ? 0 : DDFLIP_WAIT);
    SAY("Flip %08lx %08lx %08lx %08lx, with WAIT %08lx %08lx", f[0], f[1], f[2], f[3], f[4], f[5]);
    HRESULT s1 = IDirectDrawSurface_GetFlipStatus(p, DDGFS_CANFLIP), s2 = IDirectDrawSurface_GetFlipStatus(p, DDGFS_ISFLIPDONE);
    SAY("GetFlipStatus %08lx %08lx", s1, s2);
    IDirectDrawSurface_Flip(p, NULL, DDFLIP_WAIT);
    BYTE *f1 = at_of(p, &pitch, &hr), *b1 = at_of(b, &pitch, &hr);
    SAY("after 7 flips: front %s, back %s", f1 == f0 ? "same place" : f1 == b0 ? "at the back's" : "elsewhere",
        b1 == b0 ? "same place" : b1 == f0 ? "at the front's" : "elsewhere");
    hr = IDirectDraw2_GetGDISurface(dd, &g);
    SAY("GetGDISurface %08lx %s, FlipToGDISurface %08lx", hr, g == p ? "front" : g == b ? "back" : "other", IDirectDraw2_FlipToGDISurface(dd));
    if (g)
        IDirectDrawSurface_Release(g);
    static const DWORD how[] = { DDFLIP_WAIT, 0, DDFLIP_NOVSYNC };
    DWORD ms[3];
    for (int i = 0; i < 3; i++) {       /* does a flip wait for the retrace? */
        DWORD t = GetTickCount();
        for (int k = 0; k < 60; k++)
            IDirectDrawSurface_Flip(p, NULL, how[i]);
        ms[i] = (GetTickCount() - t) / 200;
    }
    SAY("60 flips: WAIT %lu, 0 %lu, NOVSYNC %lu (fifths of a second)", ms[0], ms[1], ms[2]);
    /* what a flip does to the pages: the back's 1 comes to the front */
    DDBLTFX fx;
    memset(&fx, 0, sizeof fx);
    fx.dwSize = sizeof fx;
    fx.dwFillColor = 1;
    IDirectDrawSurface_Blt(b, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
    fx.dwFillColor = 2;
    IDirectDrawSurface_Blt(p, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
    IDirectDrawSurface *b2 = NULL;
    DDSCAPS any = { DDSCAPS_FLIP };
    if (backs > 1 && !IDirectDrawSurface_GetAttachedSurface(b, &any, &b2)) {
        fx.dwFillColor = 3;
        IDirectDrawSurface_Blt(b2, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
    }
    IDirectDrawSurface_Flip(p, NULL, DDFLIP_WAIT);
    int px[3];
    IDirectDrawSurface *two[3] = { p, b, b2 };
    for (int i = 0; i < (b2 ? 3 : 2); i++) {
        DDSURFACEDESC d;
        memset(&d, 0, sizeof d);
        d.dwSize = sizeof d;
        px[i] = -1;
        if (!IDirectDrawSurface_Lock(two[i], NULL, &d, DDLOCK_WAIT, NULL)) {
            px[i] = *(BYTE *)d.lpSurface;
            IDirectDrawSurface_Unlock(two[i], NULL);
        }
    }
    SAY("front 2, back 1, Flip: front %d, back %d", px[0], px[1]);
    if (b2) {
        SAY("second back 3, Flip: %d", px[2]);
        IDirectDrawSurface_Release(b2);
    }
    IDirectDrawSurface_Release(b);
    IDirectDrawSurface_Release(p);
}

static int modes;
static HRESULT WINAPI each(DDSURFACEDESC *d, void *ctx)
{
    modes++;
    SAY("mode %lux%lux%lu pitch %ld masks %lx %lx %lx caps %lx", d->dwWidth, d->dwHeight, d->ddpfPixelFormat.dwRGBBitCount,
        d->lPitch, d->ddpfPixelFormat.dwRBitMask, d->ddpfPixelFormat.dwGBitMask, d->ddpfPixelFormat.dwBBitMask, d->ddsCaps.dwCaps);
    return DDENUMRET_OK;
}

static void primary(void)
{
    static const DWORD mem[] = { 0, DDSCAPS_SYSTEMMEMORY, DDSCAPS_VIDEOMEMORY };
    for (int i = 0; i < 3; i++) {
        IDirectDrawSurface *p;
        HRESULT hr = make(0, DDSCAPS_PRIMARYSURFACE | mem[i], 0, 0, NULL, &p);
        SAY("primary, location %08lx: %08lx", mem[i], hr);
        if (hr)
            continue;
        show("primary", p);
        if (!i) {
            keys(p);
            gamma(p);
            SAY("Flip of a single primary %08lx", IDirectDrawSurface_Flip(p, NULL, 0));
        }
        IDirectDrawSurface_Release(p);
    }
}

static void mode(DWORD w, DWORD h, DWORD bpp)
{
    HRESULT hr = IDirectDraw2_SetDisplayMode(dd, w, h, bpp, 0, 0);
    pump();
    SAY("--- mode %lux%lux%lu: %08lx", w, h, bpp, hr);
}

static void full(void)
{
    SAY("exclusive %08lx", IDirectDraw2_SetCooperativeLevel(dd, win, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN | DDSCL_ALLOWMODEX));
    modes = 0;
    SAY("EnumDisplayModes %08lx", IDirectDraw2_EnumDisplayModes(dd, 0, NULL, NULL, each));
    static const WORD m[][3] = { { 640, 480, 8 }, { 640, 480, 16 }, { 320, 200, 8 }, { 800, 600, 8 } };
    for (int i = 0; i < 4; i++) {
        mode(m[i][0], m[i][1], m[i][2]);
        device();
        primary();
        chain(0, 1);
        chain(0, 2);
        chain(DDSCAPS_SYSTEMMEMORY, 1);
        chain(DDSCAPS_VIDEOMEMORY, 1);
        if (!i)
            surfaces();
    }
    /* 320x200 without Mode X */
    IDirectDraw2_SetCooperativeLevel(dd, win, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN);
    mode(320, 200, 8);
    primary();
    chain(0, 1);
    mode(800, 600, 8);
    /* surfaces across a mode change */
    IDirectDrawSurface *p, *s, *y;
    make(0, DDSCAPS_PRIMARYSURFACE, 0, 0, NULL, &p);
    make(DDSD_WIDTH | DDSD_HEIGHT, DDSCAPS_OFFSCREENPLAIN, 64, 0, NULL, &s);
    make(DDSD_WIDTH | DDSD_HEIGHT, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY, 64, 0, NULL, &y);
    mode(640, 480, 8);
    if (y) {
        HRESULT a = IDirectDrawSurface_IsLost(y);
        SAY("after a mode change: SYSTEMMEMORY surface lost %08lx", a);
        IDirectDrawSurface_Release(y);
    }
    if (p && s) {
        HRESULT a = IDirectDrawSurface_IsLost(p), b = IDirectDrawSurface_IsLost(s);
        SAY("after a mode change: primary lost %08lx, surface lost %08lx", a, b);
        a = IDirectDrawSurface_Restore(p);
        b = IDirectDrawSurface_Restore(s);
        SAY("Restore: primary %08lx, surface %08lx", a, b);
        mode(800, 600, 8);
        a = IDirectDrawSurface_IsLost(s);
        b = IDirectDrawSurface_Restore(s);
        SAY("back in its mode: surface lost %08lx, Restore %08lx", a, b);
        mode(640, 480, 16);
        a = IDirectDrawSurface_IsLost(s);
        SAY("in 640x480x16: surface lost %08lx", a);
    }
    if (p)
        IDirectDrawSurface_Release(p);
    if (s)
        IDirectDrawSurface_Release(s);
    SAY("RestoreDisplayMode %08lx", IDirectDraw2_RestoreDisplayMode(dd));
    SAY("normal %08lx", IDirectDraw2_SetCooperativeLevel(dd, win, DDSCL_NORMAL));
    pump();
}

static void depth(DWORD bpp)
{
    DEVMODEA m;
    memset(&m, 0, sizeof m);
    m.dmSize = sizeof m;
    m.dmFields = DM_BITSPERPEL | DM_PELSWIDTH | DM_PELSHEIGHT;
    m.dmPelsWidth = 640;
    m.dmPelsHeight = 480;
    m.dmBitsPerPel = bpp;
    LONG r = ChangeDisplaySettingsA(&m, 0);
    Sleep(1000);
    pump();
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    HRESULT hr = IDirectDraw2_GetDisplayMode(dd, &d);
    SAY("desktop to %lu bits: %ld, GetDisplayMode %08lx %lux%lux%lu", bpp, r, hr, d.dwWidth, d.dwHeight, d.ddpfPixelFormat.dwRGBBitCount);
}

static int has(const char *s, char c)
{
    for (; *s; s++)
        if (*s == '/' && (s[1] | 32) == c)
            return 1;
    return 0;
}

void __stdcall start(void)
{
    const char *cmd = GetCommandLineA();
    if (!has(cmd, 't')) {
        log_file = CreateFileA("C:\\NOHAL.LOG", GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (log_file == INVALID_HANDLE_VALUE)
            ExitProcess(2);
        SetFilePointer(log_file, 0, NULL, FILE_END);
    }
    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "nohal";
    RegisterClassA(&wc);
    win = CreateWindowExA(WS_EX_TOPMOST, "nohal", "nohal", WS_POPUP | WS_VISIBLE, 0, 0, 64, 64, NULL, NULL, wc.hInstance, NULL);
    pump();
    static const char *const names[] = { "default", "hardware", "emulation" };
    static const DWORD ids[] = { 0, DDCREATE_HARDWAREONLY, DDCREATE_EMULATIONONLY };
    for (int i = 0; i < 3; i++) {
        dev = names[i];
        IDirectDraw *d1;
        HRESULT hr = DirectDrawCreate((GUID *)ids[i], &d1, NULL);
        SAY("DirectDrawCreate %08lx", hr);
        if (hr)
            continue;
        IDirectDraw *other;
        for (int k = 0; k < 3; k++) {   /* a second object of each kind meanwhile */
            hr = DirectDrawCreate((GUID *)ids[k], &other, NULL);
            SAY("then %s: %08lx", names[k], hr);
            if (!hr)
                IDirectDraw_Release(other);
        }
        IDirectDraw_QueryInterface(d1, &iid_dd2, (void **)&dd);
        IDirectDraw_Release(d1);
        SAY("normal %08lx", IDirectDraw2_SetCooperativeLevel(dd, win, DDSCL_NORMAL));
        device();
        primary();
        surfaces();
        full();
        depth(16);
        device();
        primary();
        depth(8);
        primary();
        IDirectDraw2_Release(dd);
        pump();
    }
    dev = "end";
    SAY("done");
    ExitProcess(0);
}
