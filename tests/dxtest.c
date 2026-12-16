/* DXTEST.EXE - DirectDraw checks for win98rw's DDRAW.DLL (stage DX-2):
 * interfaces and reference counts, modes, surfaces, Lock, Blt and BltFast
 * (fills, copies, colour keys, stretching, mirroring, clipping), GetDC,
 * palettes and the DAC, flipping chains (page flips and copies), lost
 * surfaces after mode changes, the desktop coming back, and speed numbers
 * (blits, fills, keyed sprites and flips per second).
 *
 * Imports only DDRAW, USER32, GDI32 and KERNEL32 and runs on Windows 98
 * too, for comparison: there it writes DXTEST.LOG instead of the debug
 * console. "DXTEST /T" runs the checks and exits; without /T it also
 * shows a few seconds of moving sprites at 640x480x16. Add /W to /T
 * for just the windowed primary checks at the current desktop depth.
 * The exit code is the failed check, 0 = pass.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <ddraw.h>
#include "../w32/lib/w98d3d.h"

void *memset(void *d, int c, size_t n) { char *p = d; while (n--) *p++ = (char)c; return d; }
void *memcpy(void *d, const void *s, size_t n) { char *p = d; const char *q = s; while (n--) *p++ = *q++; return d; }

/* HALTEST.EXE is this file built with DXTEST_HAL: only the display
 * driver's HAL checks (t_hal), on test.img; DXTEST.EXE leaves them out */
#ifdef DXTEST_HAL
#include "../w32/lib/w98disp.h"
#define PROG "HALTEST"
static int video_only;          /* /V: check offscreen video memory on either OS */
static int gamma_only;          /* /G: compare the primary with the screen DC */
static int nonlocal_only;       /* /N: W16AGP.DRV's nonlocal (AGP) heap */
#else
#define PROG "DXTEST"
#endif
#define P ((int)sizeof PROG + 1)       /* the message after "PROG: " */

static int on_w98rw, test_mode;
static HANDLE logf = INVALID_HANDLE_VALUE;
static HWND win;
static IDirectDraw *watch_display;
static DWORD notified_depth;

static void out(const char *s)
{
    if (on_w98rw)
        for (const char *p = s; *p; p++)
            __asm__ volatile("outb %0, $0xe9" :: "a"(*p));
    if (logf != INVALID_HANDLE_VALUE) {
        DWORD w;
        WriteFile(logf, s, (DWORD)lstrlenA(s), &w, NULL);
    }
}

/* the lines people need (speed, the result), shown on the console at the
 * end: during the test the screen is in graphics modes */
static char summary[2048];
static int summary_len;

static void keep(const char *s)
{
    int n = lstrlenA(s);
    if (summary_len + n < (int)sizeof summary) {
        memcpy(summary + summary_len, s, (size_t)n);
        summary_len += n;
    }
}

static void note(const char *fmt, ...)
{
    char b[256];
    va_list ap;
    va_start(ap, fmt);
    lstrcpyA(b, PROG ": ");
    wvsprintfA(b + P, fmt, ap);
    va_end(ap);
    lstrcatA(b, "\r\n");
    out(b);
    if (b[P] == 's' || b[P] == 'F' || b[P] == 'P' || (b[P] == 'd' && b[P + 1] == 'e' && b[P + 2] == 'v'))  /* speed, FAIL, PASS, device */
        keep(b);
}

static void finish(int code)
{
    if (on_w98rw && summary_len) {
        DWORD w;
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), summary, (DWORD)summary_len, &w, NULL);
    }
    if (logf != INVALID_HANDLE_VALUE)
        CloseHandle(logf);
    ExitProcess((UINT)code);
}

static int check_no, fails, first_fail;
#define CHECK(cond, ...) do { check_no++; if (!(cond)) fail_at(check_no, __LINE__, __VA_ARGS__); } while (0)
#define HR(call, want) do { HRESULT hr_ = (call); check_no++; if (hr_ != (want)) fail_hr(check_no, __LINE__, #call, hr_, want); } while (0)

static void fail_at(int n, int line, const char *fmt, ...)
{
    char b[200];
    va_list ap;
    va_start(ap, fmt);
    wvsprintfA(b, fmt, ap);
    va_end(ap);
    note("FAIL %d (line %d): %s", n, line, b);
#ifdef DXTEST_HAL
    /* Later HAL checks need the surfaces and locks just requested. */
    finish(n);
#else
    /* on Windows 98 go on: the log then records every difference from
     * our DirectDraw and the speed lines (at most 50 differences) */
    if (on_w98rw || ++fails >= 50)
        finish(n);
    if (!first_fail)
        first_fail = n;
#endif
}

static void fail_hr(int n, int line, const char *what, HRESULT got, HRESULT want)
{
    fail_at(n, line, "%s returned %x, want %x", what, (unsigned)got, (unsigned)want);
}

static ULONG refs(void *iface)
{
    IUnknown *u = iface;
    IUnknown_AddRef(u);
    return IUnknown_Release(u);
}

static void pump(void)
{
    MSG m;
    for (int i = 0; i < 200 && PeekMessageA(&m, NULL, 0, 0, PM_REMOVE); i++)
        DispatchMessageA(&m);
}

/* --------------------------------------------------------------- helpers */

static IDirectDrawSurface *mk_surface(IDirectDraw *dd, int w, int h, int bpp, DWORD caps)
{
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    d.ddsCaps.dwCaps = caps;
    d.dwWidth = (DWORD)w;
    d.dwHeight = (DWORD)h;
    if (bpp) {
        d.dwFlags |= DDSD_PIXELFORMAT;
        d.ddpfPixelFormat.dwSize = sizeof d.ddpfPixelFormat;
        d.ddpfPixelFormat.dwFlags = DDPF_RGB | (bpp == 8 ? DDPF_PALETTEINDEXED8 : 0);
        d.ddpfPixelFormat.dwRGBBitCount = (DWORD)bpp;
        if (bpp == 16) { d.ddpfPixelFormat.dwRBitMask = 0xF800; d.ddpfPixelFormat.dwGBitMask = 0x7E0; d.ddpfPixelFormat.dwBBitMask = 0x1F; }
        if (bpp == 32) { d.ddpfPixelFormat.dwRBitMask = 0xFF0000; d.ddpfPixelFormat.dwGBitMask = 0xFF00; d.ddpfPixelFormat.dwBBitMask = 0xFF; }
    }
    IDirectDrawSurface *s = NULL;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DD_OK);
    return s;
}

static IDirectDrawSurface *mk_primary(IDirectDraw *dd, int backs)
{
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | (backs ? DDSD_BACKBUFFERCOUNT : 0);
    d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | (backs ? DDSCAPS_FLIP | DDSCAPS_COMPLEX : 0);
    d.dwBackBufferCount = (DWORD)backs;
    IDirectDrawSurface *s = NULL;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DD_OK);
    return s;
}

static BYTE *lock(IDirectDrawSurface *s, LONG *pitch)
{
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    HR(IDirectDrawSurface_Lock(s, NULL, &d, DDLOCK_WAIT, NULL), DD_OK);
    if (pitch)
        *pitch = d.lPitch;
    return d.lpSurface;
}

static void unlock(IDirectDrawSurface *s) { HR(IDirectDrawSurface_Unlock(s, NULL), DD_OK); }

static DWORD px(IDirectDrawSurface *s, int x, int y, int bytes)
{
    LONG pitch;
    BYTE *p = lock(s, &pitch) + y * pitch + x * bytes;
    DWORD v = bytes == 1 ? *p : bytes == 2 ? *(WORD *)p : bytes == 3 ? p[0] | p[1] << 8 | (DWORD)p[2] << 16 : *(DWORD *)p;
    unlock(s);
    return v;
}

static void fill(IDirectDrawSurface *s, RECT *r, DWORD c)
{
    DDBLTFX fx;
    memset(&fx, 0, sizeof fx);
    fx.dwSize = sizeof fx;
    fx.dwFillColor = c;
    HR(IDirectDrawSurface_Blt(s, r, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx), DD_OK);
}

static int modes_seen, has_640_8, has_640_16, has_640_24, has_640_32, has_320_8, has_800_32;
static HRESULT WINAPI mode_cb(DDSURFACEDESC *d, void *ctx __attribute__((unused)))
{
    modes_seen++;
    DWORD w = d->dwWidth, h = d->dwHeight, b = d->ddpfPixelFormat.dwRGBBitCount;
    if (w == 640 && h == 480 && b == 8) has_640_8 = 1;
    if (w == 640 && h == 480 && b == 16) has_640_16 = 1;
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
    HR(IDirectDraw7_CreateSurface(dd7, &a, &t, NULL), emulation ? DDERR_NODIRECTDRAWHW : DDERR_UNSUPPORTED);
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
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    HR(IDirectDraw_GetDisplayMode(dd, &d), DD_OK);
    note("desktop %ux%ux%u", (unsigned)d.dwWidth, (unsigned)d.dwHeight, (unsigned)d.ddpfPixelFormat.dwRGBBitCount);
}

/* Unequal pitches, unaligned starts and widths on either side of each
 * MMX block boundary. Check the entire destination including the border. */
static void t_sprite(IDirectDraw *dd, int bytes)
{
    IDirectDrawSurface *src = mk_surface(dd, 39, 6, 8 * bytes, DDSCAPS_SYSTEMMEMORY);
    IDirectDrawSurface *dst = mk_surface(dd, 45, 8, 8 * bytes, DDSCAPS_SYSTEMMEMORY);
    DDCOLORKEY key = { 0x55, 0x55 };
    HR(IDirectDrawSurface_SetColorKey(src, DDCKEY_SRCBLT, &key), DD_OK);
    LONG pitch;
    BYTE *p = lock(src, &pitch);
    for (int y = 0; y < 6; y++)
        for (int x = 0; x < 39; x++) {
            DWORD v = (x + y) % 3 ? (DWORD)(x + 2 * y) : 0x55u;
            if (bytes == 4) v |= 0xAB000000u;
            memcpy(p + y * pitch + x * bytes, &v, (unsigned)bytes);
        }
    unlock(src);
    for (int w = 1; w <= 37; w++) {
        RECT r = { 1, 0, 1 + w, 6 };
        fill(dst, NULL, 0xEE);
        HR(IDirectDrawSurface_BltFast(dst, 3, 1, src, &r, DDBLTFAST_SRCCOLORKEY), DD_OK);
        p = lock(dst, &pitch);
        int bad = -1;
        for (int y = 0; y < 8 && bad < 0; y++)
            for (int x = 0; x < 45; x++) {
                int sx = x - 2, sy = y - 1;
                DWORD want = 0xEE, got = 0;
                if (sx >= 1 && sx <= w && sy >= 0 && sy < 6 && (sx + sy) % 3)
                    want = (DWORD)(sx + 2 * sy) | (bytes == 4 ? 0xAB000000u : 0);
                memcpy(&got, p + y * pitch + x * bytes, (unsigned)bytes);
                if (got != want) {
                    bad = y * 45 + x;
                    break;
                }
            }
        unlock(dst);
        CHECK(bad < 0, "keyed sprite: %d bytes/pixel, width %d, pixel %d", bytes, w, bad);
    }
    IDirectDrawSurface_Release(dst);
    IDirectDrawSurface_Release(src);
}

/* blits in system memory, 8 bits */
/* mem: DDSCAPS_SYSTEMMEMORY (the HEL) or DDSCAPS_VIDEOMEMORY (a chip
 * driver's blitter, where there is one) */
static void t_blits8(IDirectDraw *dd, DWORD mem)
{
    IDirectDrawSurface *a = mk_surface(dd, 64, 32, 8, mem);
    IDirectDrawSurface *b = mk_surface(dd, 64, 32, 8, mem);
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    HR(IDirectDrawSurface_GetSurfaceDesc(a, &d), DD_OK);
    CHECK(d.lPitch >= 64 && (d.ddsCaps.dwCaps & mem), "pitch %d caps %x", (int)d.lPitch, (unsigned)d.ddsCaps.dwCaps);
    LONG pitch;
    BYTE *p = lock(a, &pitch);
    HR(IDirectDrawSurface_Lock(a, NULL, &d, DDLOCK_WAIT, NULL), DDERR_SURFACEBUSY);
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 64; x++)
            p[y * pitch + x] = (BYTE)(x + y * 3);
    unlock(a);
    HR(IDirectDrawSurface_Unlock(a, NULL), DDERR_NOTLOCKED);
    if (on_w98rw) {
        /* A read through the old interface must leave the surface stamp
         * alone. A later write must advance it even with zero flags. */
        IDirectDrawSurface4 *a4 = NULL;
        HR(IDirectDrawSurface_QueryInterface(a, &IID_IDirectDrawSurface4, (void **)&a4), DD_OK);
        DWORD before, after;
        HR(IDirectDrawSurface4_GetUniquenessValue(a4, &before), DD_OK);
        RECT area = { 1, 2, 7, 4 };
        HR(IDirectDrawSurface_Lock(a, &area, &d, DDLOCK_READONLY | DDLOCK_WAIT, NULL), DD_OK);
        CHECK(*(BYTE *)d.lpSurface == 7 && d.lPitch == pitch, "read-only subrectangle");
        HR(IDirectDrawSurface_Unlock(a, d.lpSurface), DD_OK);
        HR(IDirectDrawSurface4_GetUniquenessValue(a4, &after), DD_OK);
        CHECK(before == after, "read-only lock changed the surface");
        HR(IDirectDrawSurface_GetSurfaceDesc(a, &d), DD_OK);
        CHECK(!(d.dwFlags & DDSD_LPSURFACE), "lock address leaked into GetSurfaceDesc");
        HR(IDirectDrawSurface_Lock(a, NULL, &d, 0, NULL), DD_OK);
        unlock(a);
        HR(IDirectDrawSurface4_GetUniquenessValue(a4, &after), DD_OK);
        CHECK(before != after, "write lock left a stale stamp");
        IDirectDrawSurface4_Release(a4);
    }
    RECT r = { 8, 4, 24, 12 };
    fill(b, NULL, 7);
    fill(b, &r, 5);
    CHECK(px(b, 8, 4, 1) == 5 && px(b, 23, 11, 1) == 5 && px(b, 24, 11, 1) == 7 && px(b, 7, 4, 1) == 7, "colour fill");
    /* copy */
    RECT sr = { 0, 0, 16, 8 };
    HR(IDirectDrawSurface_BltFast(b, 40, 20, a, &sr, DDBLTFAST_WAIT), DD_OK);
    CHECK(px(b, 40, 20, 1) == 0 && px(b, 45, 22, 1) == 5 + 6 && px(b, 55, 27, 1) == 15 + 21, "BltFast copy");
    HR(IDirectDrawSurface_BltFast(b, 50, 30, a, &sr, DDBLTFAST_WAIT), DDERR_INVALIDRECT);
    /* source colour key: value 3 is transparent */
    DDCOLORKEY k = { 3, 3 };
    HR(IDirectDrawSurface_SetColorKey(a, DDCKEY_SRCBLT, &k), DD_OK);
    fill(b, NULL, 200);
    HR(IDirectDrawSurface_BltFast(b, 0, 0, a, NULL, DDBLTFAST_SRCCOLORKEY), DD_OK);
    CHECK(px(b, 3, 0, 1) == 200 && px(b, 0, 1, 1) == 200 && px(b, 4, 0, 1) == 4 && px(b, 2, 0, 1) == 2, "source colour key");
    /* stretch 16x8 -> 32x16, nearest */
    fill(b, NULL, 0);
    RECT dr = { 0, 0, 32, 16 };
    HR(IDirectDrawSurface_Blt(b, &dr, a, &sr, DDBLT_WAIT, NULL), DD_OK);
    CHECK(px(b, 0, 0, 1) == 0 && px(b, 1, 1, 1) == 0 && px(b, 2, 0, 1) == 1 && px(b, 31, 15, 1) == 15 + 21, "stretch");
    /* mirror left-right */
    DDBLTFX fx;
    memset(&fx, 0, sizeof fx);
    fx.dwSize = sizeof fx;
    fx.dwDDFX = DDBLTFX_MIRRORLEFTRIGHT;
    RECT d2 = { 0, 0, 16, 8 };
    HR(IDirectDrawSurface_Blt(b, &d2, a, &sr, DDBLT_DDFX | DDBLT_WAIT, &fx), DD_OK);
    CHECK(px(b, 0, 0, 1) == 15 && px(b, 15, 0, 1) == 0, "mirror");
    if (on_w98rw) {
        HR(IDirectDrawSurface_BltFast(b, 0x7FFFFFFFu, 0, a, &sr, 0), DDERR_INVALIDRECT);
        HR(IDirectDrawSurface_BltFast(b, 0, ~0u, a, &sr, 0), DDERR_INVALIDRECT);
        DDCOLORKEY src = { 3, 5 }, dst = { 100, 102 };
        HR(IDirectDrawSurface_SetColorKey(a, DDCKEY_SRCBLT | DDCKEY_COLORSPACE, &src), DD_OK);
        HR(IDirectDrawSurface_SetColorKey(b, DDCKEY_DESTBLT | DDCKEY_COLORSPACE, &dst), DD_OK);
        p = lock(b, NULL);
        for (int x = 0; x < 16; x++)
            p[x] = (BYTE)(99 + x % 5);
        unlock(b);
        HR(IDirectDrawSurface_BltFast(b, 0, 0, a, &sr, DDBLTFAST_SRCCOLORKEY | DDBLTFAST_DESTCOLORKEY), DD_OK);
        CHECK(px(b, 0, 0, 1) == 99 && px(b, 1, 0, 1) == 1 && px(b, 2, 0, 1) == 2 &&
              px(b, 3, 0, 1) == 102 && px(b, 8, 0, 1) == 8 && px(b, 9, 0, 1) == 103, "combined key ranges");
        fill(b, NULL, 200);
        HR(IDirectDrawSurface_BltFast(b, 0, 0, a, &sr, DDBLTFAST_SRCCOLORKEY), DD_OK);
        CHECK(px(b, 2, 0, 1) == 2 && px(b, 3, 0, 1) == 200 && px(b, 4, 0, 1) == 200 &&
              px(b, 5, 0, 1) == 200 && px(b, 6, 0, 1) == 6, "source key range endpoints");
        fx.ddckSrcColorkey.dwColorSpaceLowValue = 10;
        fx.ddckSrcColorkey.dwColorSpaceHighValue = 12;
        fx.ddckDestColorkey.dwColorSpaceLowValue = 199;
        fx.ddckDestColorkey.dwColorSpaceHighValue = 201;
        fill(b, NULL, 200);
        HR(IDirectDrawSurface_Blt(b, &dr, a, &sr, DDBLT_DDFX | DDBLT_KEYSRCOVERRIDE | DDBLT_KEYDESTOVERRIDE, &fx), DD_OK);
        CHECK(px(b, 5, 0, 1) == 13 && px(b, 6, 0, 1) == 200 && px(b, 11, 0, 1) == 200 &&
              px(b, 12, 0, 1) == 9 && px(b, 22, 0, 1) == 4, "mirrored key overrides");
        HR(IDirectDrawSurface_SetColorKey(b, DDCKEY_SRCBLT | DDCKEY_COLORSPACE, &src), DD_OK);
        HR(IDirectDrawSurface_BltFast(b, 0, 0, a, &sr, 0), DD_OK);
        HR(IDirectDrawSurface_BltFast(b, 2, 0, b, &sr, DDBLTFAST_SRCCOLORKEY), DD_OK);
        CHECK(px(b, 4, 0, 1) == 2 && px(b, 5, 0, 1) == 5 && px(b, 7, 0, 1) == 7 &&
              px(b, 8, 0, 1) == 6, "overlapping keyed sprite");
    }
    /* overlapping copy inside one surface */
    RECT o = { 0, 0, 32, 8 };
    HR(IDirectDrawSurface_BltFast(a, 4, 2, a, &o, DDBLTFAST_WAIT), DD_OK);
    CHECK(px(a, 4, 2, 1) == 0 && px(a, 35, 9, 1) == 31 + 21, "overlapping copy");
    RECT o2 = { 8, 4, 40, 12 };     /* and the other way: the destination before the source */
    HR(IDirectDrawSurface_BltFast(a, 2, 1, a, &o2, DDBLTFAST_WAIT), DD_OK);
    CHECK(px(a, 2, 1, 1) == 4 + 6 && px(a, 33, 8, 1) == 39 + 33, "overlapping copy backwards gave %u %u",
          (unsigned)px(a, 2, 1, 1), (unsigned)px(a, 33, 8, 1));
    RECT bad = { 0, 0, 65, 8 };
    HR(IDirectDrawSurface_Blt(b, &bad, a, &sr, DDBLT_WAIT, NULL), DDERR_INVALIDRECT);
    /* GDI on the surface: red is 249 in the system palette */
    HDC dc;
    HR(IDirectDrawSurface_GetDC(b, &dc), DD_OK);
    HR(IDirectDrawSurface_Lock(b, NULL, &d, DDLOCK_WAIT, NULL), DDERR_SURFACEBUSY);
    HBRUSH br = CreateSolidBrush(RGB(255, 0, 0));
    RECT gr = { 2, 2, 10, 6 };
    FillRect(dc, &gr, br);
    DeleteObject(br);
    HR(IDirectDrawSurface_ReleaseDC(b, dc), DD_OK);
    CHECK(px(b, 2, 2, 1) == 249 && px(b, 10, 6, 1) != 249, "GetDC FillRect gave %u", (unsigned)px(b, 2, 2, 1));
    IDirectDrawSurface_Release(a);
    IDirectDrawSurface_Release(b);
}

static void t_missing_keys(IDirectDraw *dd)
{
    IDirectDrawSurface *a = mk_surface(dd, 8, 2, 8, DDSCAPS_SYSTEMMEMORY);
    IDirectDrawSurface *b = mk_surface(dd, 8, 2, 8, DDSCAPS_SYSTEMMEMORY);
    DDCOLORKEY key = { 3, 3 };
    fill(a, NULL, 3);
    fill(b, NULL, 9);
    for (int i = 0; i < 2; i++) {
        IDirectDrawSurface *s = i ? b : a;
        DWORD which = i ? DDCKEY_DESTBLT : DDCKEY_SRCBLT;
        DWORD blt = i ? DDBLT_KEYDEST : DDBLT_KEYSRC;
        DWORD fast = i ? DDBLTFAST_DESTCOLORKEY : DDBLTFAST_SRCCOLORKEY;
        for (int j = 0; j < 2; j++) {
            if (j) {
                HR(IDirectDrawSurface_SetColorKey(s, which, &key), DD_OK);
                HR(IDirectDrawSurface_SetColorKey(s, which, NULL), DD_OK);
            }
            DDCOLORKEY read;
            HR(IDirectDrawSurface_GetColorKey(s, which, &read), DDERR_NOCOLORKEY);
            HR(IDirectDrawSurface_Blt(b, NULL, a, NULL, DDBLT_WAIT | blt, NULL), DDERR_INVALIDPARAMS);
            HR(IDirectDrawSurface_BltFast(b, 0, 0, a, NULL, DDBLTFAST_WAIT | fast), DDERR_INVALIDPARAMS);
            CHECK(px(b, 0, 0, 1) == 9 && px(b, 7, 1, 1) == 9, "missing key wrote pixels");
        }
    }
    DDBLTFX fx = { 0 };
    fx.dwSize = sizeof fx;
    fx.ddckSrcColorkey = key;
    HR(IDirectDrawSurface_Blt(b, NULL, a, NULL, DDBLT_WAIT | DDBLT_KEYSRCOVERRIDE, &fx), DD_OK);
    CHECK(px(b, 0, 0, 1) == 9, "source override without stored key");
    HR(IDirectDrawSurface_SetColorKey(a, DDCKEY_SRCBLT, &key), DD_OK);
    HR(IDirectDrawSurface_Blt(b, NULL, a, NULL, DDBLT_KEYSRC | DDBLT_KEYSRCOVERRIDE, &fx), DDERR_INVALIDPARAMS);
    HR(IDirectDrawSurface_Blt(b, NULL, a, NULL, DDBLT_KEYSRC | DDBLT_KEYDEST, NULL), DDERR_INVALIDPARAMS);
    CHECK(px(b, 0, 0, 1) == 9, "invalid combination wrote pixels");
    DWORD both = DDBLTFAST_SRCCOLORKEY | DDBLTFAST_DESTCOLORKEY | DDBLTFAST_WAIT;
    HR(IDirectDrawSurface_BltFast(b, 0, 0, a, NULL, both), DD_OK);
    CHECK(px(b, 0, 0, 1) == 3, "BltFast with both flags and only a source key");
    fill(b, NULL, 9);
    HR(IDirectDrawSurface_SetColorKey(b, DDCKEY_DESTBLT, &key), DD_OK);
    fx.ddckDestColorkey = key;
    HR(IDirectDrawSurface_Blt(b, NULL, a, NULL, DDBLT_KEYDEST | DDBLT_KEYDESTOVERRIDE, &fx), DDERR_INVALIDPARAMS);
    HR(IDirectDrawSurface_BltFast(b, 0, 0, a, NULL, both), DD_OK);
    CHECK(px(b, 0, 0, 1) == 3, "BltFast with both flags and both single keys");
    fill(b, NULL, 9);
    HR(IDirectDrawSurface_BltFast(b, 0, 0, a, NULL, DDBLTFAST_WAIT), DD_OK);
    CHECK(px(b, 0, 0, 1) == 3, "plain copy ignored stored keys");
    IDirectDrawSurface_Release(b);
    IDirectDrawSurface_Release(a);
}

/* Source coordinates observed on the Windows 98 SE HEL. In particular
 * a 6-to-4 reduction starts at column zero but ends at column five. */
static void t_stretch_samples(IDirectDraw *dd, int bytes)
{
    static const struct {
        int side, key;
        DWORD mirror;
        const char *columns, *rows;
    } cases[] = {
        { 8, 0, 0, "7", "7" },
        { 8, 1, 0, "4", "4" },
        { 6, 0, 0, "0245", "0235" },
        { 8, 0, 0, "12467", "12457" },
        { 8, 1, 0, "02356", "02356" },
        { 8, 1, 0, "146", "146" },
        { 7, 0, 0, "0012334556", "0112334556" },
        { 7, 1, 0, "0112334556", "0112334556" },
        { 8, 0, 0, "0011223344556677", "0246" },
        { 8, 0, DDBLTFX_MIRRORLEFTRIGHT, "64310", "0246" },
        { 8, 0, DDBLTFX_MIRRORUPDOWN, "01346", "6420" },
        { 8, 1, DDBLTFX_MIRRORLEFTRIGHT | DDBLTFX_MIRRORUPDOWN, "64310", "64310" }
    };
    IDirectDrawSurface *src = mk_surface(dd, 10, 10, 8 * bytes, DDSCAPS_SYSTEMMEMORY);
    IDirectDrawSurface *dst = mk_surface(dd, 20, 14, 8 * bytes, DDSCAPS_SYSTEMMEMORY);
    LONG pitch;
    BYTE *p = lock(src, &pitch);
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++) {
            DWORD v = 1 + x + 8 * y;
            memcpy(p + (y + 1) * pitch + (x + 1) * bytes, &v, (unsigned)bytes);
        }
    unlock(src);
    DDCOLORKEY key = { 19, 19 };
    HR(IDirectDrawSurface_SetColorKey(src, DDCKEY_SRCBLT, &key), DD_OK);
    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        int side = cases[i].side;
        RECT sr = { 1, 1, 1 + side, 1 + side };
        RECT dr = { 2, 2, 2 + lstrlenA(cases[i].columns), 2 + lstrlenA(cases[i].rows) };
        DDBLTFX fx = { 0 };
        fx.dwSize = sizeof fx;
        fx.dwDDFX = cases[i].mirror;
        DWORD flags = DDBLT_WAIT | (cases[i].key ? DDBLT_KEYSRC : 0) | (fx.dwDDFX ? DDBLT_DDFX : 0);
        fill(dst, NULL, 0xEE);
        HR(IDirectDrawSurface_Blt(dst, &dr, src, &sr, flags, &fx), DD_OK);
        p = lock(dst, &pitch);
        int bad = 0;
        for (int y = 0; y < 14; y++)
            for (int x = 0; x < 20; x++) {
                DWORD want = 0xEE, got = 0;
                if (x >= 2 && x < dr.right && y >= 2 && y < dr.bottom) {
                    want = 1 + (cases[i].columns[x - 2] - '0') + 8 * (cases[i].rows[y - 2] - '0');
                    if (cases[i].key && want == key.dwColorSpaceLowValue)
                        want = 0xEE;
                }
                memcpy(&got, p + y * pitch + x * bytes, (unsigned)bytes);
                bad += got != want;
            }
        unlock(dst);
        CHECK(!bad, "stretch case %u at %d bpp changed %d wrong pixels", i, 8 * bytes, bad);
    }
    RECT from = { 1, 1, 9, 9 }, odd = { 3, 1, 8, 6 };
    HR(IDirectDrawSurface_Blt(dst, &odd, src, &from, DDBLT_WAIT, NULL), DD_OK);
    CHECK(px(dst, 3, 1, bytes) == 10 && px(dst, 4, 1, bytes) == (bytes == 2 ? 10u : 11u) &&
          px(dst, 7, 1, bytes) == (bytes == 2 ? 15u : 16u), "odd stretch origin at %d bpp", 8 * bytes);

    /* Project [1,9) from an 11-pixel destination onto five source
     * pixels. SE stretches [0,4), or [1,5) with both axes reversed. */
    struct { RGNDATAHEADER h; RECT r; } region = { 0 };
    region.h.dwSize = sizeof region.h;
    region.h.iType = RDH_RECTANGLES;
    region.h.nCount = 1;
    region.h.nRgnSize = sizeof region.r;
    region.h.rcBound = region.r = (RECT){ 3, 3, 11, 11 };
    IDirectDrawClipper *clip = NULL;
    HR(IDirectDraw_CreateClipper(dd, 0, &clip, NULL), DD_OK);
    HR(IDirectDrawClipper_SetClipList(clip, (RGNDATA *)&region, 0), DD_OK);
    RECT five = { 1, 1, 6, 6 }, eleven = { 2, 2, 13, 13 };
    for (int mirror = 0; mirror <= 1; mirror++) {
        DDBLTFX fx = { 0 };
        fx.dwSize = sizeof fx;
        fx.dwDDFX = DDBLTFX_MIRRORLEFTRIGHT | DDBLTFX_MIRRORUPDOWN;
        fill(dst, NULL, 0xEE);
        HR(IDirectDrawSurface_SetClipper(dst, clip), DD_OK);
        DWORD flags = DDBLT_WAIT | DDBLT_KEYSRC | (mirror ? DDBLT_DDFX : 0);
        HR(IDirectDrawSurface_Blt(dst, &eleven, src, &five, flags, &fx), DD_OK);
        HR(IDirectDrawSurface_SetClipper(dst, NULL), DD_OK);
        p = lock(dst, &pitch);
        int bad = 0;
        for (int y = 0; y < 14; y++)
            for (int x = 0; x < 20; x++) {
                DWORD want = 0xEE, got = 0;
                if (x >= 3 && x < 11 && y >= 3 && y < 11) {
                    int u = (x - 3) / 2, v = (y - 3) / 2;
                    want = mirror ? 1 + (4 - u) + 8 * (4 - v) : 1 + u + 8 * v;
                    if (want == key.dwColorSpaceLowValue)
                        want = 0xEE;
                }
                memcpy(&got, p + y * pitch + x * bytes, (unsigned)bytes);
                bad += got != want;
            }
        unlock(dst);
        CHECK(!bad, "clipped stretch at %d bpp, mirror %d: %d wrong pixels", 8 * bytes, mirror, bad);
    }
    IDirectDrawClipper_Release(clip);
    IDirectDrawSurface_Release(dst);
    IDirectDrawSurface_Release(src);

    /* Cross a column table boundary. A new strip must keep the same
     * source origin and rounding as the first strip. */
    if (bytes == 2) {
        src = mk_surface(dd, 513, 1, 16, DDSCAPS_SYSTEMMEMORY);
        dst = mk_surface(dd, 259, 1, 16, DDSCAPS_SYSTEMMEMORY);
        WORD *row = (WORD *)lock(src, NULL);
        for (int x = 0; x < 513; x++)
            row[x] = (WORD)x;
        unlock(src);
        HR(IDirectDrawSurface_Blt(dst, NULL, src, NULL, DDBLT_WAIT, NULL), DD_OK);
        CHECK(px(dst, 0, 0, 2) == 1 && px(dst, 255, 0, 2) == 506 &&
              px(dst, 256, 0, 2) == 508 && px(dst, 258, 0, 2) == 512, "wide stretch");
        IDirectDrawSurface_Release(dst);
        IDirectDrawSurface_Release(src);
    }
}

/* Unaligned starts, complete MMX blocks and scalar tails. Check both
 * output rows of every input row, including the untouched border. */
static void t_double(IDirectDraw *dd, int bytes)
{
    IDirectDrawSurface *src = mk_surface(dd, 21, 5, 8 * bytes, DDSCAPS_SYSTEMMEMORY);
    IDirectDrawSurface *dst = mk_surface(dd, 41, 9, 8 * bytes, DDSCAPS_SYSTEMMEMORY);
    LONG pitch;
    BYTE *p = lock(src, &pitch);
    for (int y = 0; y < 5; y++)
        for (int x = 0; x < 21; x++) {
            int v = y * 21 + x;
            if (bytes == 1) p[y * pitch + x] = (BYTE)v;
            else ((WORD *)(p + y * pitch))[x] = (WORD)(0xA500 + v);
        }
    unlock(src);
    for (int w = 1; w <= 19; w++) {
        RECT sr = { 1, 1, 1 + w, 4 }, dr = { 1, 1, 1 + 2*w, 7 };
        fill(dst, NULL, 0);
        HR(IDirectDrawSurface_Blt(dst, &dr, src, &sr, DDBLT_WAIT, NULL), DD_OK);
        p = lock(dst, &pitch);
        int bad = 0;
        for (int y = 0; y < 9; y++)
            for (int x = 0; x < 41; x++) {
                int want = 0;
                if (x >= 1 && x < dr.right && y >= 1 && y < dr.bottom)
                    want = (bytes == 1 ? 0 : 0xA500) + (1 + (y - 1) / 2) * 21 + 1 + (x - 1) / 2;
                int got = bytes == 1 ? p[y * pitch + x] : ((WORD *)(p + y * pitch))[x];
                bad += got != want;
            }
        unlock(dst);
        CHECK(!bad, "2x stretch at %d bpp width %d changed %d wrong pixels", bytes * 8, w, bad);
    }
    IDirectDrawSurface_Release(dst);
    IDirectDrawSurface_Release(src);
}

/* Explicit clip lists may contain more rectangles than fit in a small
 * stack buffer. Use separated columns to make dropped and extra writes
 * visible, including a change beyond the first 64 rectangles. */
static void t_clip_list(IDirectDraw *dd)
{
    enum { COUNT = 70 };
    struct { RGNDATAHEADER h; RECT r[COUNT]; } in, out;
    memset(&in, 0, sizeof in);
    in.h.dwSize = sizeof in.h;
    in.h.iType = RDH_RECTANGLES;
    in.h.nCount = COUNT;
    in.h.nRgnSize = sizeof in.r;
    in.h.rcBound = (RECT){ 0, 0, 139, 2 };
    for (int i = 0; i < COUNT; i++)
        in.r[i] = (RECT){ 2*i, 0, 2*i + 1, 2 };
    IDirectDrawClipper *c = NULL;
    HR(IDirectDraw_CreateClipper(dd, 0, &c, NULL), DD_OK);
    HR(IDirectDrawClipper_SetClipList(c, (RGNDATA *)&in, 0), DD_OK);
    DWORD size = 0;
    HR(IDirectDrawClipper_GetClipList(c, NULL, NULL, &size), DD_OK);
    CHECK(size == sizeof out, "long clip list size %u", (unsigned)size);
    size = sizeof out - 1;
    HR(IDirectDrawClipper_GetClipList(c, NULL, (RGNDATA *)&out, &size), DDERR_REGIONTOOSMALL);
    CHECK(size == sizeof out, "required clip list size %u", (unsigned)size);
    HR(IDirectDrawClipper_GetClipList(c, NULL, (RGNDATA *)&out, &size), DD_OK);
    CHECK(out.h.nCount == COUNT && out.h.rcBound.right == 139 && out.r[69].left == 138, "clip list tail");
    WINBOOL changed;
    HR(IDirectDrawClipper_IsClipListChanged(c, &changed), DD_OK);
    CHECK(!changed, "fresh clip list changed");
    in.r[69].bottom = 1;
    HR(IDirectDrawClipper_SetClipList(c, (RGNDATA *)&in, 0), DD_OK);
    HR(IDirectDrawClipper_IsClipListChanged(c, &changed), DD_OK);
    CHECK(changed, "change at the end of the clip list missed");
    RECT tail = { 126, 1, 140, 2 };
    HR(IDirectDrawClipper_GetClipList(c, &tail, (RGNDATA *)&out, &size), DD_OK);
    CHECK(out.h.nCount == 6 && out.h.rcBound.left == 126 && out.h.rcBound.right == 137, "filtered clip tail");

    IDirectDrawSurface *dst = mk_surface(dd, 140, 2, 8, DDSCAPS_SYSTEMMEMORY);
    fill(dst, NULL, 1);
    HR(IDirectDrawSurface_SetClipper(dst, c), DD_OK);
    fill(dst, NULL, 9);
    CHECK(px(dst, 0, 0, 1) == 9 && px(dst, 138, 0, 1) == 9 && px(dst, 138, 1, 1) == 1 &&
          px(dst, 137, 0, 1) == 1, "long clipped fill");
    /* Each visible strip is one pixel wide. */
    IDirectDrawSurface *src = mk_surface(dd, 70, 1, 8, DDSCAPS_SYSTEMMEMORY);
    BYTE *pixels = lock(src, NULL);
    for (int x = 0; x < 70; x++)
        pixels[x] = (BYTE)(10 + x);
    unlock(src);
    HR(IDirectDrawSurface_BltFast(dst, 0, 0, src, NULL, DDBLTFAST_WAIT), DDERR_UNSUPPORTED);
    CHECK(px(dst, 1, 0, 1) == 1, "BltFast wrote outside the clip list");
    HR(IDirectDrawSurface_Blt(dst, NULL, src, NULL, DDBLT_WAIT, NULL), DD_OK);
    CHECK(px(dst, 0, 0, 1) == 10 && px(dst, 68, 1, 1) == 44 && px(dst, 138, 0, 1) == 79 &&
          px(dst, 137, 0, 1) == 1, "one-pixel clips of a stretch");
    DDBLTFX fx;
    memset(&fx, 0, sizeof fx);
    fx.dwSize = sizeof fx;
    fx.dwDDFX = DDBLTFX_MIRRORLEFTRIGHT;
    RECT shifted = { -2, 0, 138, 2 };
    HR(IDirectDrawSurface_Blt(dst, &shifted, src, NULL, DDBLT_WAIT | DDBLT_DDFX, &fx), DD_OK);
    CHECK(px(dst, 0, 0, 1) == 78 && px(dst, 136, 0, 1) == 10 && px(dst, 138, 0, 1) == 79,
          "mirror axis moved with the clip");
    RECT wide = { -2147483647, 1, 2147483647, 2 };
    HR(IDirectDrawSurface_Blt(dst, &wide, src, NULL, DDBLT_WAIT, NULL), DD_OK);
    CHECK(px(dst, 0, 1, 1) == 45 && px(dst, 136, 1, 1) == 45 && px(dst, 137, 1, 1) == 1,
          "clipped stretch of a large destination");
    IDirectDrawSurface_Release(src);

    /* A write to column 2 must not change the input for column 4. */
    RECT from = { 0, 0, 138, 1 }, to = { 2, 0, 140, 1 };
    HR(IDirectDrawSurface_Blt(dst, &to, dst, &from, DDBLT_WAIT, NULL), DD_OK);
    CHECK(px(dst, 2, 0, 1) == 78 && px(dst, 4, 0, 1) == 77, "overlapping clip pieces");
    /* Both edges round to the same source coordinate. At the right
     * edge it would be one past the last valid pixel. */
    in.h.nCount = 2;
    in.h.nRgnSize = 2 * sizeof(RECT);
    in.h.rcBound = (RECT){ 1, 0, 8, 1 };
    in.r[0] = (RECT){ 1, 0, 2, 1 };
    in.r[1] = (RECT){ 7, 0, 8, 1 };
    HR(IDirectDrawClipper_SetClipList(c, (RGNDATA *)&in, 0), DD_OK);
    src = mk_surface(dd, 4, 1, 8, DDSCAPS_SYSTEMMEMORY);
    pixels = lock(src, NULL);
    memcpy(pixels, "ABCD", 4);
    unlock(src);
    to = (RECT){ 0, 0, 8, 1 };
    HR(IDirectDrawSurface_Blt(dst, &to, src, NULL, DDBLT_WAIT, NULL), DD_OK);
    CHECK(px(dst, 1, 0, 1) == 'B' && px(dst, 7, 0, 1) == 'D', "rounded clip edges");
    IDirectDrawSurface_Release(src);
    IDirectDrawSurface_Release(dst);
    IDirectDrawClipper_Release(c);
}

/* the desktop's primary in a window, with a clipper */
static COLORREF window_pixel(int x, int y)
{
    HDC dc = GetDC(win);
    COLORREF c = GetPixel(dc, x, y);
    ReleaseDC(win, dc);
    return c;
}

/* The destination is a 32x32 square at client (10,10). */
static void t_window_formats(IDirectDraw *dd, IDirectDrawSurface *primary, RECT *dr)
{
    IDirectDrawSurface *indexed = mk_surface(dd, 7, 6, 8, DDSCAPS_SYSTEMMEMORY);
    IDirectDrawSurface *rgb = mk_surface(dd, 4, 4, 16, DDSCAPS_SYSTEMMEMORY);
    PALETTEENTRY entries[256];
    memset(entries, 0, sizeof entries);
    entries[7].peRed = 255;
    entries[9].peBlue = 255;
    IDirectDrawPalette *pal = NULL;
    HR(IDirectDraw_CreatePalette(dd, DDPCAPS_8BIT | DDPCAPS_ALLOW256, entries, &pal, NULL), DD_OK);
    HR(IDirectDrawSurface_SetPalette(indexed, pal), DD_OK);
    RECT src = { 1, 1, 5, 5 }, top = { 1, 1, 5, 3 };
    fill(indexed, NULL, 9);
    fill(indexed, &top, 7);
    HR(IDirectDrawSurface_Blt(rgb, NULL, indexed, &src, DDBLT_WAIT, NULL), DDERR_UNSUPPORTED);
    HR(IDirectDrawSurface_Blt(primary, dr, indexed, &src, DDBLT_WAIT, NULL), DD_OK);
    CHECK(window_pixel(12, 12) == RGB(255, 0, 0) && window_pixel(20, 36) == RGB(0, 0, 255),
          "windowed indexed stretch");
    entries[7].peRed = 0;
    entries[7].peGreen = 255;
    HR(IDirectDrawPalette_SetEntries(pal, 0, 7, 1, entries + 7), DD_OK);
    HR(IDirectDrawSurface_Blt(primary, dr, indexed, &src, DDBLT_WAIT, NULL), DD_OK);
    CHECK(window_pixel(12, 12) == RGB(0, 255, 0), "stale window palette");
    IDirectDrawSurface_Release(indexed);
    IDirectDrawPalette_Release(pal);

    /* A caller-owned buffer with extra padding cannot be a plain DIB. */
    IDirectDrawSurface4 *rgb4 = NULL;
    HR(IDirectDrawSurface_QueryInterface(rgb, &IID_IDirectDrawSurface4, (void **)&rgb4), DD_OK);
    WORD pixels[4][8];
    memset(pixels, 0, sizeof pixels);
    pixels[3][2] = 0xF800;
    DDSURFACEDESC2 d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_LPSURFACE | DDSD_PITCH;
    d.lpSurface = pixels;
    d.lPitch = sizeof pixels[0];
    HR(IDirectDrawSurface4_SetSurfaceDesc(rgb4, &d, 0), DD_OK);
    HR(IDirectDrawSurface_Blt(primary, dr, rgb, NULL, DDBLT_WAIT, NULL), DD_OK);
    CHECK(window_pixel(29, 37) == RGB(255, 0, 0) && window_pixel(29, 29) == 0, "windowed padded RGB565");
    IDirectDrawSurface4_Release(rgb4);
    IDirectDrawSurface_Release(rgb);
}

static void t_system_pitch(IDirectDraw *dd)
{
    for (int bytes = 1; bytes <= 4; bytes *= 2) {
        IDirectDrawSurface *s = mk_surface(dd, 65, 32, bytes * 8, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY);
        LONG pitch;
        lock(s, &pitch);
        unlock(s);
        CHECK(pitch == 64 * bytes + 8, "system memory pitch %d for %d bits", (int)pitch, bytes * 8);
        IDirectDrawSurface_Release(s);
    }
}

/* GetCaps reports the palette formats supported by the HEL separately
 * from the primary device's palette. Try each small indexed palette. */
static void t_hel_palettes(IDirectDraw *dd)
{
    static const DWORD sizes[] = { sizeof(DDCAPS_DX3), sizeof(DDCAPS_DX5), sizeof(DDCAPS_DX7) };
    const DWORD formats = DDPCAPS_1BIT | DDPCAPS_2BIT | DDPCAPS_4BIT | DDPCAPS_8BIT |
                          DDPCAPS_ALLOW256 | DDPCAPS_8BITENTRIES;
    for (int i = 0; i < 3; i++) {
        DDCAPS hw = { 0 }, hel = { 0 };
        hw.dwSize = hel.dwSize = sizes[i];
        HR(IDirectDraw_GetCaps(dd, &hw, &hel), DD_OK);
        CHECK(hel.dwPalCaps == formats, "HEL palette caps %x at size %u",
              (unsigned)hel.dwPalCaps, (unsigned)sizes[i]);
        hel.dwPalCaps = 0;
        HR(IDirectDraw_GetCaps(dd, NULL, &hel), DD_OK);
        CHECK(hel.dwPalCaps == formats, "standalone HEL palette caps %x", (unsigned)hel.dwPalCaps);
    }
    static const struct { DWORD flag, count; } palettes[] = {
        { DDPCAPS_1BIT, 2 }, { DDPCAPS_2BIT, 4 }, { DDPCAPS_4BIT, 16 }
    };
    for (int i = 0; i < 3; i++) {
        DWORD n = palettes[i].count;
        for (int indexed = 0; indexed < 2; indexed++) {
            PALETTEENTRY in[16] = { 0 }, out[16] = { 0 };
            DWORD flags = palettes[i].flag | (indexed ? DDPCAPS_8BITENTRIES : 0);
            for (DWORD j = 0; j < n; j++)
                if (indexed)
                    ((BYTE *)in)[j] = (BYTE)(31 + j);
                else
                    in[j].peGreen = (BYTE)(33 + j);
            IDirectDrawPalette *p = NULL;
            HR(IDirectDraw_CreatePalette(dd, flags, in, &p, NULL), DD_OK);
            if (!p)
                continue;
            HR(IDirectDrawPalette_GetEntries(p, 0, 0, n, out), DD_OK);
            for (DWORD j = 0; j < n; j++)
                CHECK(indexed ? ((BYTE *)out)[j] == 31 + j : out[j].peGreen == 33 + j,
                      "palette format %x entry %u", (unsigned)flags, (unsigned)j);
            IDirectDrawPalette_Release(p);
        }
    }
}

static int t_windowed(IDirectDraw *dd)
{
    IDirectDrawSurface *p = mk_primary(dd, 0);
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    HR(IDirectDrawSurface_GetSurfaceDesc(p, &d), DD_OK);
    CHECK((int)d.dwWidth == GetSystemMetrics(SM_CXSCREEN), "primary width %u", (unsigned)d.dwWidth);
    CHECK(d.ddsCaps.dwCaps & DDSCAPS_PRIMARYSURFACE, "primary caps %x", (unsigned)d.ddsCaps.dwCaps);
    IDirectDrawClipper *c = NULL;
    HR(IDirectDraw_CreateClipper(dd, 0, &c, NULL), DD_OK);
    HR(IDirectDrawClipper_SetHWnd(c, 0, win), DD_OK);
    HR(IDirectDrawSurface_SetClipper(p, c), DD_OK);
    /* programs that keep a copy of the clip list (Parkan's NGI32) ask
     * IsClipListChanged each frame and copy only into the listed rects */
    {
        WINBOOL ch = FALSE;
        DWORD sz = 0;
        struct { RGNDATAHEADER h; RECT r[16]; } rg;
        RECT wr;
        GetWindowRect(win, &wr);
        HR(IDirectDrawClipper_GetClipList(c, NULL, NULL, &sz), DD_OK);
        sz = sizeof rg;
        HR(IDirectDrawClipper_GetClipList(c, NULL, (RGNDATA *)&rg, &sz), DD_OK);
        CHECK(rg.h.nCount == 1, "clip list of the window: %u rects", (unsigned)rg.h.nCount);
        HR(IDirectDrawClipper_IsClipListChanged(c, &ch), DD_OK);
        CHECK(!ch, "clip list changed right after GetClipList");
        SetWindowPos(win, NULL, wr.left + 8, wr.top + 8, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        HR(IDirectDrawClipper_IsClipListChanged(c, &ch), DD_OK);
        CHECK(ch, "clip list not changed after the window moved");
        SetWindowPos(win, NULL, wr.left, wr.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        sz = sizeof rg;
        HR(IDirectDrawClipper_GetClipList(c, NULL, (RGNDATA *)&rg, &sz), DD_OK);
        HR(IDirectDrawClipper_IsClipListChanged(c, &ch), DD_OK);
        CHECK(!ch, "clip list changed after a fresh GetClipList");
    }
    int bpp = (int)d.ddpfPixelFormat.dwRGBBitCount;
    IDirectDrawSurface *s = mk_surface(dd, 32, 32, 0, DDSCAPS_OFFSCREENPLAIN);
    HDC dc;
    HR(IDirectDrawSurface_GetDC(s, &dc), DD_OK);
    RECT all = { 0, 0, 32, 32 };
    HBRUSH br = CreateSolidBrush(RGB(0, 0, 255));
    FillRect(dc, &all, br);
    DeleteObject(br);
    HR(IDirectDrawSurface_ReleaseDC(s, dc), DD_OK);
    POINT o = { 10, 10 };
    ClientToScreen(win, &o);
    RECT dr = { o.x, o.y, o.x + 32, o.y + 32 };
    HR(IDirectDrawSurface_Blt(p, &dr, s, NULL, DDBLT_WAIT, NULL), DD_OK);
    COLORREF got = window_pixel(20, 20);
    CHECK(got == RGB(0, 0, 255), "windowed Blt: pixel %x (%d bits)", (unsigned)got, bpp);
    IDirectDrawSurface_Release(s);
    if (on_w98rw)
        t_window_formats(dd, p, &dr);
    IDirectDrawSurface_Release(p);
    CHECK(IDirectDrawClipper_Release(c) == 0, "clipper still referenced");
    return bpp;
}

static void t_flip(IDirectDraw *dd, int backs)
{
    IDirectDrawSurface *f = mk_primary(dd, backs), *b = NULL, *b2 = NULL;
    DDSCAPS caps = { DDSCAPS_BACKBUFFER };
    HR(IDirectDrawSurface_GetAttachedSurface(f, &caps, &b), DD_OK);
    caps.dwCaps = DDSCAPS_FLIP;
    if (backs > 1)
        HR(IDirectDrawSurface_GetAttachedSurface(b, &caps, &b2), DD_OK);
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    HR(IDirectDrawSurface_GetSurfaceDesc(b, &d), DD_OK);
    int bytes = (int)d.ddpfPixelFormat.dwRGBBitCount / 8;
    note("flip chain with %d back buffers in %s memory", backs,
         d.ddsCaps.dwCaps & DDSCAPS_VIDEOMEMORY ? "video" : "system");
    fill(f, NULL, 1);
    fill(b, NULL, 2);
    if (b2)
        fill(b2, NULL, 3);
    HR(IDirectDrawSurface_Flip(f, NULL, DDFLIP_WAIT), DD_OK);
    CHECK(px(f, 5, 5, bytes) == 2, "after a flip the front shows %u", (unsigned)px(f, 5, 5, bytes));
    if (b2 && (d.ddsCaps.dwCaps & DDSCAPS_VIDEOMEMORY))
        CHECK(px(b, 5, 5, bytes) == 3 && px(b2, 5, 5, bytes) == 1, "the chain turns");
    HR(IDirectDrawSurface_Flip(b, NULL, DDFLIP_WAIT), DDERR_NOTFLIPPABLE);
    HR(IDirectDrawSurface_Flip(f, NULL, DDFLIP_WAIT), DD_OK);
    CHECK(px(f, 5, 5, bytes) == (backs > 1 ? 3u : (d.ddsCaps.dwCaps & DDSCAPS_VIDEOMEMORY) ? 1u : 2u),
          "second flip shows %u", (unsigned)px(f, 5, 5, bytes));
    if (d.ddsCaps.dwCaps & DDSCAPS_VIDEOMEMORY) {
        /* A page flip reaches the screen at the next vertical blank. Until
         * then a Flip without DDFLIP_WAIT is refused, as a Windows 98
         * display driver does (FLIPPROBE; X-COM retries), unless 20 ms
         * have passed. */
        DWORD t0 = GetTickCount();
        HR(IDirectDrawSurface_Flip(f, NULL, DDFLIP_WAIT), DD_OK);
        HRESULT again = IDirectDrawSurface_Flip(f, NULL, 0);
        CHECK(again == DDERR_WASSTILLDRAWING || (again == DD_OK && GetTickCount() - t0 > 20),
              "Flip(0) right after a flip: %x", (unsigned)again);
        HR(IDirectDraw_WaitForVerticalBlank(dd, DDWAITVB_BLOCKBEGIN, NULL), DD_OK);
        HR(IDirectDrawSurface_GetFlipStatus(f, DDGFS_ISFLIPDONE), DD_OK);
        HR(IDirectDrawSurface_Flip(f, NULL, 0), DD_OK);
        HR(IDirectDrawSurface_Flip(f, NULL, DDFLIP_WAIT), DD_OK);
    }
    HR(IDirectDraw_FlipToGDISurface(dd), DD_OK);
    if (b2)
        IDirectDrawSurface_Release(b2);
    IDirectDrawSurface_Release(b);
    CHECK(IDirectDrawSurface_Release(f) == 0, "front buffer still referenced");
}

/* FlipToGDISurface and GetScanLine as Windows 98 SE answers them
 * (FLIPPROBE): without a primary surface DDERR_NOTFOUND (Half-Life
 * calls it so), with a primary that is no flip chain
 * DDERR_NOTFLIPPABLE; GetScanLine without a display driver's HAL is
 * DDERR_UNSUPPORTED, in the vertical blank as well. */
static void t_flip_gdi(IDirectDraw *dd)
{
    HR(IDirectDraw_FlipToGDISurface(dd), DDERR_NOTFOUND);
    IDirectDrawSurface *p = mk_primary(dd, 0);
    HR(IDirectDraw_FlipToGDISurface(dd), DDERR_NOTFLIPPABLE);
    HR(IDirectDrawSurface_Flip(p, NULL, 0), DDERR_NOTFLIPPABLE);
    CHECK(IDirectDrawSurface_Release(p) == 0, "primary still referenced");
    HR(IDirectDraw_FlipToGDISurface(dd), DDERR_NOTFOUND);
    DWORD line = 0;
    for (int i = 0; i < 4; i++)
        HR(IDirectDraw_GetScanLine(dd, &line), DDERR_UNSUPPORTED);
}

static int rgb16(int r, int g, int b) { return (r >> 3) << 11 | (g >> 2) << 5 | b >> 3; }

/* milliseconds for the speed loops: the performance counter where there
 * is one (Windows 98's GetTickCount lags under QEMU -icount while
 * DirectDraw works the card hard, then jumps) */
static DWORD now(void)
{
    static LONGLONG freq = -1;
    LARGE_INTEGER c;
    if (freq < 0) {
        LARGE_INTEGER f;
        freq = QueryPerformanceFrequency(&f) && f.QuadPart >= 1000 ? f.QuadPart : 0;
    }
    if (!freq || !QueryPerformanceCounter(&c))
        return GetTickCount();
    return (DWORD)(c.QuadPart * 1000 / freq);
}

/* IDirectDraw2 returns the original surface interface. A software game
 * can lock the primary many times per frame, without a flip. Time the
 * calls in groups of twenty, separately from any rendering or scaling. */
static void t_primary2(IDirectDraw *dd)
{
    IDirectDraw2 *dd2 = NULL;
    HR(IDirectDraw_QueryInterface(dd, &IID_IDirectDraw2, (void **)&dd2), DD_OK);
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS;
    d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    IDirectDrawSurface *front = NULL;
    HR(IDirectDraw2_CreateSurface(dd2, &d, &front, NULL), DD_OK);
    if (!front) {
        IDirectDraw2_Release(dd2);
        return;
    }

    RECT area = { 17, 23, 49, 39 };
    HR(IDirectDrawSurface_Lock(front, &area, &d, DDLOCK_WAIT, NULL), DD_OK);
    CHECK(d.dwSize == sizeof d && (d.dwFlags & DDSD_LPSURFACE) && d.lpSurface && d.lPitch >= 1280 &&
          d.ddpfPixelFormat.dwRGBBitCount == 16, "DirectDraw2 primary lock descriptor");
    *(WORD *)d.lpSurface = 0x1234;
    HR(IDirectDrawSurface_Unlock(front, d.lpSurface), DD_OK);
    CHECK(px(front, area.left, area.top, 2) == 0x1234, "DirectDraw2 rectangle origin");

    DWORD ms = test_mode ? 150 : 1000;
    DWORD rate[2];
    for (int part = 0; part < 2; part++) {
        DWORD start = now(), elapsed, n = 0;
        do {
            for (int i = 0; i < 20; i++) {
                HR(IDirectDrawSurface_Lock(front, part ? &area : NULL, &d, DDLOCK_WAIT, NULL), DD_OK);
                HR(IDirectDrawSurface_Unlock(front, d.lpSurface), DD_OK);
            }
            n += 20;
            elapsed = now() - start;
        } while (elapsed < ms);
        rate[part] = (DWORD)((ULONGLONG)n * 1000 / elapsed);
    }
    IDirectDrawSurface *src = mk_surface(dd, 320, 240, 0, DDSCAPS_SYSTEMMEMORY);
    fill(src, NULL, 0x07E0);
    DWORD start = now(), elapsed, n = 0;
    do {
        HR(IDirectDrawSurface_Blt(front, NULL, src, NULL, DDBLT_WAIT, NULL), DD_OK);
        n++;
        elapsed = now() - start;
    } while (elapsed < ms);
    CHECK(px(front, 639, 479, 2) == 0x07E0, "DirectDraw2 scaled primary corner");
    note("speed DD2 primary 640x480x16: %u full and %u partial lock pairs/s, %u 2x blits/s",
         (unsigned)rate[0], (unsigned)rate[1], (unsigned)(n * 1000 / elapsed));
    IDirectDrawSurface_Release(src);
    IDirectDrawSurface_Release(front);
    IDirectDraw2_Release(dd2);
}

/* speed: whole-screen copies, fills, 32x32 keyed sprites and flips */
static void t_speed(IDirectDraw *dd, int w, int h, int bpp)
{
    IDirectDrawSurface *f = mk_primary(dd, 1), *b = NULL;
    DDSCAPS caps = { DDSCAPS_BACKBUFFER };
    HR(IDirectDrawSurface_GetAttachedSurface(f, &caps, &b), DD_OK);
    IDirectDrawSurface *src = mk_surface(dd, w, h, 0, DDSCAPS_SYSTEMMEMORY);
    IDirectDrawSurface *spr = mk_surface(dd, 32, 32, 0, DDSCAPS_SYSTEMMEMORY);
    DDCOLORKEY k = { 0, 0 };
    HR(IDirectDrawSurface_SetColorKey(spr, DDCKEY_SRCBLT, &k), DD_OK);
    RECT half = { 0, 0, 32, 16 };
    fill(spr, NULL, 0);
    fill(spr, &half, 0x1234);
    const int ms = test_mode ? 300 : 1000;
    DWORD t0 = now(), n = 0;
    while (now() - t0 < (DWORD)ms) {
        HR(IDirectDrawSurface_BltFast(b, 0, 0, src, NULL, DDBLTFAST_WAIT), DD_OK);
        n++;
    }
    DWORD copies = n * 1000 / (now() - t0);
    t0 = now(); n = 0;
    while (now() - t0 < (DWORD)ms) {
        fill(b, NULL, n);
        n++;
    }
    DWORD fills = n * 1000 / (now() - t0);
    t0 = now(); n = 0;
    while (now() - t0 < (DWORD)ms) {
        for (int i = 0; i < 100; i++)
            HR(IDirectDrawSurface_BltFast(b, (DWORD)((i * 37) % (w - 32)), (DWORD)((i * 23) % (h - 32)), spr, NULL,
                                          DDBLTFAST_SRCCOLORKEY), DD_OK);
        n += 100;
    }
    DWORD sprites = n * 1000 / (now() - t0);
    /* Keep the same total time and rate. Show variation within the
     * 640x480x16 run without extending the boot test. */
    int samples = test_mode && bpp == 16 ? 3 : 1;
    DWORD rates[3] = { 0 }, elapsed = 0;
    n = 0;
    for (int i = 0; i < samples; i++) {
        t0 = now();
        DWORD count = 0, dt;
        do {
            HR(IDirectDrawSurface_Flip(f, NULL, DDFLIP_WAIT), DD_OK);
            count++;
            dt = now() - t0;
        } while (dt < (DWORD)(ms / samples));
        rates[i] = count * 1000 / dt;
        n += count;
        elapsed += dt;
    }
    DWORD flips = n * 1000 / elapsed;
    if (samples == 3)
        note("speed flip samples 640x480x16: %u, %u, %u flips/s", (unsigned)rates[0], (unsigned)rates[1], (unsigned)rates[2]);
    note("speed %dx%dx%d: %u copies/s (%u KiB/s), %u fills/s, %u sprites 32x32 keyed/s, %u flips/s",
         w, h, bpp, (unsigned)copies, (unsigned)(copies * (DWORD)(w * h * bpp / 8) >> 10),
         (unsigned)fills, (unsigned)sprites, (unsigned)flips);
    IDirectDrawSurface_Release(spr);
    IDirectDrawSurface_Release(src);
    IDirectDrawSurface_Release(b);
    IDirectDrawSurface_Release(f);
}

/* 16 bits in video memory (the chip's blitter, where there is one):
 * fill, copy, both directions of overlap, a 16-bit source colour key,
 * a fill of a rectangle in the middle; then the same copies from
 * video memory at speed */
static void t_vram16(IDirectDraw *dd)
{
    /* the mode's own 16-bit format: 5-5-5 on some cards (Windows 98's Cirrus driver) */
    IDirectDrawSurface *a = mk_surface(dd, 96, 40, 0, DDSCAPS_VIDEOMEMORY);
    IDirectDrawSurface *b = mk_surface(dd, 96, 40, 0, DDSCAPS_VIDEOMEMORY);
    LONG pitch;
    BYTE *p = lock(a, &pitch);
    for (int y = 0; y < 40; y++)
        for (int x = 0; x < 96; x++)
            ((WORD *)(p + y * pitch))[x] = (WORD)(x * 0x101 + y * 7);
    unlock(a);
    fill(b, NULL, 0xF00F);
    RECT r = { 10, 5, 50, 25 };
    fill(b, &r, 0x07E0);
    CHECK(px(b, 10, 5, 2) == 0x7E0 && px(b, 49, 24, 2) == 0x7E0 && px(b, 50, 24, 2) == 0xF00F &&
          px(b, 10, 25, 2) == 0xF00F, "16-bit fill");
    RECT sr = { 0, 0, 40, 20 };
    HR(IDirectDrawSurface_BltFast(b, 50, 18, a, &sr, DDBLTFAST_WAIT), DD_OK);
    CHECK(px(b, 50, 18, 2) == 0 && px(b, 89, 37, 2) == (39 * 0x101 + 19 * 7), "16-bit copy");
    DDCOLORKEY k = { 0x0A0A + 7, 0x0A0A + 7 };      /* the pixel at (10, 1) */
    HR(IDirectDrawSurface_SetColorKey(a, DDCKEY_SRCBLT, &k), DD_OK);
    fill(b, NULL, 0x1111);
    HR(IDirectDrawSurface_BltFast(b, 0, 0, a, &sr, DDBLTFAST_SRCCOLORKEY | DDBLTFAST_WAIT), DD_OK);
    CHECK(px(b, 10, 1, 2) == 0x1111 && px(b, 11, 1, 2) == 0x0B0B + 7 && px(b, 9, 1, 2) == 0x0909 + 7,
          "16-bit source colour key gave %x %x", (unsigned)px(b, 10, 1, 2), (unsigned)px(b, 11, 1, 2));
    RECT o = { 0, 0, 60, 30 };
    HR(IDirectDrawSurface_BltFast(a, 5, 3, a, &o, DDBLTFAST_WAIT), DD_OK);
    CHECK(px(a, 5, 3, 2) == 0 && px(a, 64, 32, 2) == (59 * 0x101 + 29 * 7), "16-bit overlapping copy");
    RECT o2 = { 20, 10, 80, 40 };
    HR(IDirectDrawSurface_BltFast(a, 0, 0, a, &o2, DDBLTFAST_WAIT), DD_OK);
    CHECK(px(a, 0, 0, 2) == (15 * 0x101 + 7 * 7) && px(a, 59, 29, 2) == (79 * 0x101 + 39 * 7),
          "16-bit overlapping copy backwards gave %x %x", (unsigned)px(a, 0, 0, 2), (unsigned)px(a, 59, 29, 2));
    IDirectDrawSurface_Release(a);
    IDirectDrawSurface_Release(b);

    /* speed: a whole screen and 32x32 keyed sprites from video memory */
    IDirectDrawSurface *f = mk_primary(dd, 1), *back = NULL;
    DDSCAPS caps = { DDSCAPS_BACKBUFFER };
    HR(IDirectDrawSurface_GetAttachedSurface(f, &caps, &back), DD_OK);
    IDirectDrawSurface *src = mk_surface(dd, 640, 480, 0, DDSCAPS_VIDEOMEMORY);
    IDirectDrawSurface *spr = mk_surface(dd, 32, 32, 0, DDSCAPS_VIDEOMEMORY);
    DDCOLORKEY z = { 0, 0 };
    HR(IDirectDrawSurface_SetColorKey(spr, DDCKEY_SRCBLT, &z), DD_OK);
    RECT half = { 0, 0, 32, 16 };
    fill(spr, NULL, 0);
    fill(spr, &half, 0x1234);
    const int ms = test_mode ? 300 : 1000;
    DWORD t0 = now(), n = 0;
    while (now() - t0 < (DWORD)ms) {
        HR(IDirectDrawSurface_BltFast(back, 0, 0, src, NULL, DDBLTFAST_WAIT), DD_OK);
        n++;
    }
    DWORD copies = n * 1000 / (now() - t0);
    t0 = now(); n = 0;
    while (now() - t0 < (DWORD)ms) {
        for (int i = 0; i < 100; i++)
            HR(IDirectDrawSurface_BltFast(back, (DWORD)((i * 37) % 608), (DWORD)((i * 23) % 448), spr, NULL,
                                          DDBLTFAST_SRCCOLORKEY | DDBLTFAST_WAIT), DD_OK);
        n += 100;
    }
    DWORD sprites = n * 1000 / (now() - t0);
    CHECK(px(back, 0, 0, 2) == 0x1234 || px(back, 0, 0, 2) == 0, "sprites drawn");
    note("speed 640x480x16 from video memory: %u copies/s (%u KiB/s), %u sprites 32x32 keyed/s",
         (unsigned)copies, (unsigned)(copies * 600), (unsigned)sprites);
    IDirectDrawSurface_Release(spr);
    IDirectDrawSurface_Release(src);
    IDirectDrawSurface_Release(back);
    IDirectDrawSurface_Release(f);
}

static BYTE dac_read(int i, int c)
{
    BYTE v[3];
    __asm__ volatile("outb %b0, %w1" :: "a"((BYTE)i), "d"(0x3C7));
    for (int j = 0; j < 3; j++)
        __asm__ volatile("inb %w1, %0" : "=a"(v[j]) : "d"(0x3C9));
    return v[c];
}

/* Observe the stamps the texture cache uses without loading D3DIM. */
static void t_palette_changes(IDirectDraw *dd, IDirectDrawSurface *p, IDirectDrawPalette *pal, PALETTEENTRY *e)
{
    HMODULE lib = GetModuleHandleA("DDRAW.DLL");
    W98RW_DDSURFACELCL lcl = (W98RW_DDSURFACELCL)(void *)GetProcAddress(lib, "W98RW_DDSurfaceLcl");
    W98RW_DDSURFACESTAMP stamp = (W98RW_DDSURFACESTAMP)(void *)GetProcAddress(lib, "W98RW_DDSurfaceStamp");
    CHECK(lcl && stamp, "palette stamp exports");
    LPDDRAWI_DDRAWSURFACE_LCL l = lcl(p);
    DWORD before = stamp(l);
    HR(IDirectDrawPalette_SetEntries(pal, 0, 0, 256, e), DD_OK);
    HR(IDirectDrawPalette_SetEntries(pal, 0, 10, 0, e), DD_OK);
    CHECK(stamp(l) == before, "unchanged palette invalidated a surface");
    IDirectDrawPalette *other = NULL;
    HR(IDirectDraw_CreatePalette(dd, DDPCAPS_8BIT, e, &other, NULL), DD_OK);
    HR(IDirectDrawPalette_SetEntries(other, 0, 0, 256, e), DD_OK);
    HR(IDirectDrawPalette_SetEntries(other, 0, 10, 1, &e[1]), DD_OK);
    PALETTEENTRY entry;
    HR(IDirectDrawPalette_GetEntries(other, 0, 0, 1, &entry), DD_OK);
    CHECK(entry.peGreen == 0, "reserved black changed");
    HR(IDirectDrawPalette_GetEntries(other, 0, 255, 1, &entry), DD_OK);
    CHECK(entry.peGreen == 255, "reserved white changed");
    CHECK(stamp(l) == before && dac_read(10, 0) == 200 >> 2, "unrelated palette changed the primary");
    IDirectDrawPalette_Release(other);

    BYTE indices[16] = { 0 }, changes[2] = { 17, 89 };
    HR(IDirectDraw_CreatePalette(dd, DDPCAPS_4BIT | DDPCAPS_8BITENTRIES, (PALETTEENTRY *)indices, &other, NULL), DD_OK);
    HR(IDirectDrawPalette_SetEntries(other, 0, 7, 2, (PALETTEENTRY *)changes), DD_OK);
    HR(IDirectDrawPalette_GetEntries(other, 0, 0, 16, (PALETTEENTRY *)indices), DD_OK);
    CHECK(!indices[6] && indices[7] == 17 && indices[8] == 89 && !indices[9], "byte palette entries");
    IDirectDrawPalette_Release(other);

    e[11].peRed = 244;
    e[19].peBlue = 120;
    HR(IDirectDrawPalette_SetEntries(pal, 0, 0, 256, e), DD_OK);
    CHECK(stamp(l) != before && dac_read(11, 0) == 61 && dac_read(19, 2) == 30 && dac_read(10, 0) == 50,
          "sparse palette animation");
    HR(IDirectDraw_SetDisplayMode(dd, 640, 480, 8), DD_OK);
    HR(IDirectDrawSurface_IsLost(p), DDERR_SURFACELOST);
    HR(IDirectDraw_SetDisplayMode(dd, 320, 200, 8), DD_OK);
    HR(IDirectDrawSurface_Restore(p), DD_OK);
    CHECK(dac_read(11, 0) == 61 && dac_read(19, 2) == 30, "restoring the primary lost its palette");

    /* The HEL still applies gamma through the 8-bit palette. */
    IDirectDrawGammaControl *gc = NULL;
    static DDGAMMARAMP ramp;
    HR(IDirectDrawSurface_QueryInterface(p, &IID_IDirectDrawGammaControl, (void **)&gc), DD_OK);
    HR(IDirectDrawGammaControl_GetGammaRamp(gc, 0, &ramp), DD_OK);
    WORD saved = ramp.red[244];
    ramp.red[244] = 0x7800;
    HR(IDirectDrawGammaControl_SetGammaRamp(gc, 0, &ramp), DD_OK);
    CHECK(dac_read(11, 0) == 30 && dac_read(19, 2) == 30, "gamma through the palette");
    ramp.red[244] = saved;
    HR(IDirectDrawGammaControl_SetGammaRamp(gc, 0, &ramp), DD_OK);
    CHECK(dac_read(11, 0) == 61, "restoring the gamma ramp");
    IDirectDrawGammaControl_Release(gc);
}

static void t_palette(IDirectDraw *dd)
{
    PALETTEENTRY e[256], g[256];
    for (int i = 0; i < 256; i++) {
        e[i].peRed = (BYTE)i; e[i].peGreen = (BYTE)(255 - i); e[i].peBlue = (BYTE)(i * 3); e[i].peFlags = 0;
    }
    IDirectDrawPalette *pal = NULL, *p2 = NULL;
    HR(IDirectDraw_CreatePalette(dd, DDPCAPS_8BIT, e, &p2, NULL), DD_OK);
    HR(IDirectDrawPalette_GetEntries(p2, 0, 0, 256, g), DD_OK);
    CHECK(g[0].peRed == 0 && g[0].peGreen == 0 && g[255].peBlue == 255 && g[255].peGreen == 255 && g[1].peGreen == 254,
          "palette without ALLOW256: entries 0 and 255");
    IDirectDrawPalette_Release(p2);
    HR(IDirectDraw_CreatePalette(dd, DDPCAPS_8BIT | DDPCAPS_ALLOW256, e, &pal, NULL), DD_OK);
    HR(IDirectDraw_CreatePalette(dd, DDPCAPS_8BIT | DDPCAPS_4BIT, e, &p2, NULL), DDERR_INVALIDPARAMS);
    IDirectDrawSurface *p = mk_primary(dd, 1);
    HR(IDirectDrawSurface_SetPalette(p, pal), DD_OK);
    CHECK(refs(pal) == 2, "palette references %u", (unsigned)refs(pal));
    e[10].peRed = 200; e[10].peGreen = 100; e[10].peBlue = 40;
    HR(IDirectDrawPalette_SetEntries(pal, 0, 10, 1, &e[10]), DD_OK);
    if (on_w98rw)
        CHECK(dac_read(10, 0) == 200 >> 2 && dac_read(10, 1) == 100 >> 2 && dac_read(10, 2) == 40 >> 2,
              "DAC entry 10 is %u %u %u", dac_read(10, 0), dac_read(10, 1), dac_read(10, 2));
    if (on_w98rw)
        t_palette_changes(dd, p, pal, e);
    LONG pitch;
    BYTE *b = lock(p, &pitch);
    b[0] = 10;
    b[pitch * 199 + 319] = 11;
    unlock(p);
    CHECK(px(p, 0, 0, 1) == 10 && px(p, 319, 199, 1) == 11, "8 bit primary pixels");
    IDirectDrawSurface *second = NULL;
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS;
    d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    HR(IDirectDraw_CreateSurface(dd, &d, &second, NULL), DDERR_PRIMARYSURFACEALREADYEXISTS);
    IDirectDrawSurface_Release(p);
    t_flip(dd, 1);
    CHECK(IDirectDrawPalette_Release(pal) == 0, "palette still referenced");
    /* Dungeon Keeper releases the palette set on its primary once more
     * than it owns, then the primary: the palette has to stay until the
     * primary lets go of it (on Windows 98 the freed memory goes unnoticed) */
    if (on_w98rw) {
        HR(IDirectDraw_CreatePalette(dd, DDPCAPS_8BIT | DDPCAPS_ALLOW256, e, &pal, NULL), DD_OK);
        p = mk_primary(dd, 1);
        HR(IDirectDrawSurface_SetPalette(p, pal), DD_OK);
        IDirectDrawPalette_Release(pal);
        CHECK(IDirectDrawPalette_Release(pal) == 0, "palette released once too often");
        IDirectDrawPalette *got = NULL;
        HR(IDirectDrawSurface_GetPalette(p, &got), DD_OK);
        CHECK(got == pal, "the primary keeps its palette");
        IDirectDrawSurface_Release(p);  /* frees the palette; must not crash */
    }
}

static void t_32(IDirectDraw *dd)
{
    IDirectDrawSurface *a = mk_surface(dd, 16, 16, 32, DDSCAPS_SYSTEMMEMORY);
    IDirectDrawSurface *b = mk_surface(dd, 16, 16, 32, DDSCAPS_VIDEOMEMORY);
    LONG pitch;
    DWORD *p = (DWORD *)lock(a, &pitch);
    for (int i = 0; i < 16; i++)
        p[i] = i & 1 ? 0xFF00FF00u : 0x12345678u;   /* green with junk in the X byte, and colour */
    unlock(a);
    DDCOLORKEY k = { 0x00FF00, 0x00FF00 };
    HR(IDirectDrawSurface_SetColorKey(a, DDCKEY_SRCBLT, &k), DD_OK);
    fill(b, NULL, 0x111111);
    HR(IDirectDrawSurface_BltFast(b, 0, 0, a, NULL, DDBLTFAST_SRCCOLORKEY), DD_OK);
    CHECK(px(b, 1, 0, 4) == 0x111111 && px(b, 2, 0, 4) == 0x12345678u, "32 bit key ignores the X byte");
    if (on_w98rw) {
        DDCOLORKEY range = { 0xAA00FEFFu, 0xAA00FF01u };
        HR(IDirectDrawSurface_SetColorKey(a, DDCKEY_SRCBLT | DDCKEY_COLORSPACE, &range), DD_OK);
        fill(b, NULL, 0x222222);
        HR(IDirectDrawSurface_BltFast(b, 0, 0, a, NULL, DDBLTFAST_SRCCOLORKEY), DD_OK);
        CHECK(px(b, 1, 0, 4) == 0x222222 && px(b, 2, 0, 4) == 0x12345678u, "32 bit range ignores X");
    }
    HDC dc;
    HR(IDirectDrawSurface_GetDC(b, &dc), DD_OK);
    SetPixel(dc, 5, 5, RGB(255, 0, 0));
    HR(IDirectDrawSurface_ReleaseDC(b, dc), DD_OK);
    CHECK((px(b, 5, 5, 4) & 0xFFFFFF) == 0xFF0000, "GetDC 32 bit red is %x", (unsigned)px(b, 5, 5, 4));
    IDirectDrawSurface_Release(a);
    IDirectDrawSurface_Release(b);
}

static int mx_n, mx_360, mx_wh[8][2];
static HRESULT WINAPI modex_cb(DDSURFACEDESC *d, void *ctx __attribute__((unused)))
{
    int w = (int)d->dwWidth, h = (int)d->dwHeight;
    if (d->ddpfPixelFormat.dwRGBBitCount == 8 && (w == 320 || w == 360) && (h == 240 || h == 400 || h == 480)) {
        if (w == 360 && h == 240)
            mx_360 = 1;
        if (mx_n < 8) {
            mx_wh[mx_n][0] = w;
            mx_wh[mx_n++][1] = h;
        }
    }
    return DDENUMRET_OK;
}

static BYTE plane_read(int x, int y, int w)
{
    __asm__ volatile("outb %b0, %w1" :: "a"((BYTE)4), "d"(0x3CE));
    __asm__ volatile("outb %b0, %w1" :: "a"((BYTE)(x & 3)), "d"(0x3CF));
    return ((volatile BYTE *)0xA0000)[y * (w / 4) + x / 4];
}

static void t_modex1(IDirectDraw *dd, int w, int h)
{
    HR(IDirectDraw_SetDisplayMode(dd, (DWORD)w, (DWORD)h, 8), DD_OK);
    CHECK(GetSystemMetrics(SM_CXSCREEN) == w, "screen width %d in %dx%d", GetSystemMetrics(SM_CXSCREEN), w, h);
    IDirectDrawSurface *f = mk_primary(dd, 1), *b = NULL;
    DDSCAPS caps = { DDSCAPS_BACKBUFFER };
    HR(IDirectDrawSurface_GetAttachedSurface(f, &caps, &b), DD_OK);
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    HR(IDirectDrawSurface_GetSurfaceDesc(f, &d), DD_OK);
    int modex = on_w98rw && (d.ddsCaps.dwCaps & DDSCAPS_MODEX);
    note("%dx%dx8 %s", w, h, d.ddsCaps.dwCaps & DDSCAPS_MODEX ? "Mode X" : "linear");
    LONG pitch;
    BYTE *p = lock(f, &pitch);
    CHECK(pitch >= w, "pitch %d", (int)pitch);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            p[y * pitch + x] = (BYTE)(x + y * 3);
    unlock(f);
    if (modex) {
        int ok = 1;
        for (int i = 0; i < 64 && ok; i++) {
            int x = (i * 37) % w, y = (i * 53) % h;
            ok = plane_read(x, y, w) == (BYTE)(x + y * 3);
        }
        CHECK(ok, "Mode X planes do not match the locked copy");
        RECT part = { 7, 9, 12, 11 };
        HR(IDirectDrawSurface_Lock(f, &part, &d, DDLOCK_WRITEONLY | DDLOCK_WAIT, NULL), DD_OK);
        BYTE *q = d.lpSurface;
        q[0] = 101;
        q[d.lPitch + 4] = 102;
        HR(IDirectDrawSurface_Unlock(f, q), DD_OK);
        CHECK(plane_read(7, 9, w) == 101 && plane_read(11, 10, w) == 102 && plane_read(12, 10, w) == 42,
              "Mode X partial unlock");
    }
    fill(b, NULL, 7);
    RECT r = { 10, 10, 30, 20 };
    fill(b, &r, 9);
    HR(IDirectDrawSurface_Flip(f, NULL, DDFLIP_WAIT), DD_OK);
    CHECK(px(f, 5, 5, 1) == 7 && px(f, 12, 12, 1) == 9, "Mode X flip shows %u %u",
          (unsigned)px(f, 5, 5, 1), (unsigned)px(f, 12, 12, 1));
    if (modex)
        CHECK(plane_read(5, 5, w) == 7 && plane_read(13, 12, w) == 9 && plane_read(w - 1, h - 1, w) == 7,
              "Mode X planes after the flip: %u %u", plane_read(5, 5, w), plane_read(13, 12, w));
    fill(f, &r, 11);
    if (modex)
        CHECK(plane_read(10, 10, w) == 11 && plane_read(29, 19, w) == 11 && plane_read(30, 19, w) == 7,
              "Mode X Blt on the primary");
    HDC dc;
    HR(IDirectDrawSurface_GetDC(f, &dc), DD_OK);
    SetPixel(dc, 2, 2, PALETTEINDEX(0));
    HR(IDirectDrawSurface_ReleaseDC(f, dc), DD_OK);
    if (modex)
        CHECK(plane_read(2, 2, w) == px(f, 2, 2, 1), "Mode X GetDC");
    IDirectDrawSurface_Release(b);
    CHECK(IDirectDrawSurface_Release(f) == 0, "Mode X front buffer still referenced");
}

/* Mode X: the unchained VGA modes. A program sees them only with
 * DDSCL_ALLOWMODEX; the primary is a linear copy that Unlock shows. */
static void t_modex(IDirectDraw *dd)
{
    HR(IDirectDraw_EnumDisplayModes(dd, 0, NULL, NULL, modex_cb), DD_OK);
    if (!mx_360)        /* a Mode X mode is not there without DDSCL_ALLOWMODEX */
        HR(IDirectDraw_SetDisplayMode(dd, 360, 240, 8), DDERR_INVALIDMODE);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN | DDSCL_ALLOWMODEX), DD_OK);
    mx_n = 0;
    HR(IDirectDraw_EnumDisplayModes(dd, 0, NULL, NULL, modex_cb), DD_OK);
    for (int i = 0; i < mx_n; i++)
        t_modex1(dd, mx_wh[i][0], mx_wh[i][1]);
    note(mx_n ? "Mode X checks done" : "no Mode X modes");
}

/* copies, fills and keyed copies into video memory in the mode's own
 * format (the SSE blitters on a Pentium III), with odd starts and tails */
static void t_vram(IDirectDraw *dd, int bytes)
{
    enum { W = 200, H = 4 };
    IDirectDrawSurface *a = mk_surface(dd, W, H, 0, DDSCAPS_SYSTEMMEMORY);
    IDirectDrawSurface *b = mk_surface(dd, W, H, 0, DDSCAPS_VIDEOMEMORY);
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    HR(IDirectDrawSurface_GetSurfaceDesc(b, &d), DD_OK);
    CHECK(d.ddsCaps.dwCaps & DDSCAPS_VIDEOMEMORY, "not in video memory");
    DWORD keyv = 0x33, fillv = 0x11;
    LONG pitch;
    BYTE *p = lock(a, &pitch);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            DWORD v = x % 3 == 1 ? keyv : (DWORD)(x + y * 7 + 0x40) & 0xFF;
            BYTE *q = p + y * pitch + x * bytes;
            if (bytes == 1) *q = (BYTE)v; else if (bytes == 2) *(WORD *)q = (WORD)v; else *(DWORD *)q = v;
        }
    unlock(a);
    DDCOLORKEY k = { keyv, keyv };
    HR(IDirectDrawSurface_SetColorKey(a, DDCKEY_SRCBLT, &k), DD_OK);
    fill(b, NULL, fillv);
    RECT sr = { 0, 0, W - 3, H };
    HR(IDirectDrawSurface_BltFast(b, 3, 0, a, &sr, DDBLTFAST_SRCCOLORKEY | DDBLTFAST_WAIT), DD_OK);
    int bad = -1;
    for (int y = 0; y < H && bad < 0; y++)
        for (int x = 0; x < W && bad < 0; x++) {
            int sx = x - 3;
            DWORD want = sx < 0 || sx % 3 == 1 ? fillv : (DWORD)(sx + y * 7 + 0x40) & 0xFF;
            if (px(b, x, y, bytes) != want)
                bad = y * W + x;
        }
    CHECK(bad < 0, "keyed copy into video memory, %d bytes a pixel: pixel %d", bytes, bad);
    /* 64 pixels wide (whole 32-byte blocks): rows kept, transparent, and
     * mixed runs of 8 pixels */
#define T_VRAM_KEY(x, y) ((y) == 1 || ((y) >= 2 && ((x) / 8 + (y)) % 4 == 1) || \
                          ((y) >= 2 && ((x) / 8 + (y)) % 4 == 2 && (x) % 3 == 1))
    p = lock(a, &pitch);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < 64; x++) {
            DWORD v = T_VRAM_KEY(x, y) ? keyv : (DWORD)(x + y * 5 + 0x40) & 0xFF;
            BYTE *q = p + y * pitch + x * bytes;
            if (bytes == 1) *q = (BYTE)v; else if (bytes == 2) *(WORD *)q = (WORD)v; else *(DWORD *)q = v;
        }
    unlock(a);
    fill(b, NULL, fillv);
    RECT sr64 = { 0, 0, 64, H };
    HR(IDirectDrawSurface_BltFast(b, 5, 0, a, &sr64, DDBLTFAST_SRCCOLORKEY | DDBLTFAST_WAIT), DD_OK);
    for (int y = 0; y < H && bad < 0; y++)
        for (int x = 0; x < 72 && bad < 0; x++) {
            int sx = x - 5;
            DWORD want = sx < 0 || sx >= 64 || T_VRAM_KEY(sx, y) ? fillv : (DWORD)(sx + y * 5 + 0x40) & 0xFF;
            if (px(b, x, y, bytes) != want)
                bad = y * W + x;
        }
    CHECK(bad < 0, "keyed blocks into video memory, %d bytes a pixel: pixel %d", bytes, bad);
    HR(IDirectDrawSurface_BltFast(b, 1, 0, a, &sr, DDBLTFAST_WAIT), DD_OK);
    CHECK(px(b, 0, 2, bytes) == fillv && px(b, 2, 2, bytes) == keyv && px(b, W - 4, 3, bytes) == (DWORD)((W - 5 + 21 + 0x40) & 0xFF),
          "copy into video memory, %d bytes a pixel", bytes);
    RECT fr = { 5, 1, W - 1, 3 };
    fill(b, &fr, 0x22);
    CHECK(px(b, 4, 1, bytes) != 0x22 && px(b, 5, 1, bytes) == 0x22 && px(b, W - 2, 2, bytes) == 0x22 && px(b, W - 1, 2, bytes) != 0x22,
          "fill in video memory, %d bytes a pixel", bytes);
    IDirectDrawSurface_Release(a);
    IDirectDrawSurface_Release(b);
}

/* The video memory heap as Windows 98 SE keeps it (VMPROBE on Cirrus):
 * as many surfaces as fit, best fit into the holes, every byte back on
 * release, and Restore only in the display mode a surface was made in. */
static DWORD heap_free(IDirectDraw *dd)
{
    DDCAPS hw = { 0 };
    hw.dwSize = sizeof hw;
    HR(IDirectDraw_GetCaps(dd, &hw, NULL), DD_OK);
    return hw.dwVidMemFree;
}

static void t_vram_heap(IDirectDraw *dd)
{
    enum { MAXN = 4096, SLOT = 256 * 64 };
    IDirectDrawSurface **s = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, MAXN * sizeof *s);
    BYTE **at = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, MAXN * sizeof *at);
    CHECK(s && at, "heap test memory");
    if (!s || !at)
        return;
    DWORD free0 = heap_free(dd), n = 0;
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    d.dwWidth = 256;
    d.dwHeight = 64;
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY;
    HRESULT hr;
    while (n < MAXN && (hr = IDirectDraw_CreateSurface(dd, &d, &s[n], NULL)) == DD_OK) {
        LONG pitch;
        at[n] = lock(s[n], &pitch);
        unlock(s[n]);
        n++;
    }
    CHECK(n > 64 && n < MAXN && hr == DDERR_OUTOFVIDEOMEMORY && heap_free(dd) < SLOT,
          "filled video memory with %u surfaces, then %x, %u bytes left", (unsigned)n, (unsigned)hr,
          (unsigned)heap_free(dd));
    int packed = 1;
    for (DWORD i = 1; i < n; i++)
        packed &= at[i] == at[i - 1] + SLOT;
    CHECK(packed, "surfaces placed one after another");
    DWORD left = heap_free(dd), holes = 0;
    for (DWORD i = 1; i < n; i += 2, holes++) {
        IDirectDrawSurface_Release(s[i]);
        s[i] = NULL;
    }
    CHECK(heap_free(dd) == left + holes * SLOT, "released holes");
    IDirectDrawSurface *x = NULL;
    d.dwWidth = 512;                     /* two holes apart are not one block */
    HR(IDirectDraw_CreateSurface(dd, &d, &x, NULL), DDERR_OUTOFVIDEOMEMORY);
    if (n >= 8) {
        IDirectDrawSurface_Release(s[0]);
        IDirectDrawSurface_Release(s[2]);
        s[0] = s[2] = NULL;              /* four slots in one block at the start */
        d.dwWidth = 256;
        HR(IDirectDraw_CreateSurface(dd, &d, &x, NULL), DD_OK);
        LONG pitch;
        BYTE *p = lock(x, &pitch);
        unlock(x);
        CHECK(p == at[5], "best fit: the hole of surface 5, not the first block (%d slots)",
              (int)((p - at[0]) / SLOT));
        IDirectDrawSurface_Release(x);
        d.dwWidth = 1024;
        HR(IDirectDraw_CreateSurface(dd, &d, &x, NULL), DD_OK);
        p = lock(x, &pitch);
        unlock(x);
        CHECK(p == at[0], "joined holes");
        IDirectDrawSurface_Release(x);
    }
    for (DWORD i = 0; i < n; i++)
        if (s[i])
            IDirectDrawSurface_Release(s[i]);
    CHECK(heap_free(dd) == free0, "every byte back: %u of %u", (unsigned)heap_free(dd), (unsigned)free0);
    /* odd sizes take whole 4-byte rows, nothing more */
    IDirectDrawSurface *a = mk_surface(dd, 33, 7, 8, DDSCAPS_VIDEOMEMORY);
    CHECK(heap_free(dd) == free0 - 36 * 7, "33x7 costs %u", (unsigned)(free0 - heap_free(dd)));
    IDirectDrawSurface_Release(a);

    IDirectDrawSurface *v = mk_surface(dd, 64, 64, 8, DDSCAPS_VIDEOMEMORY);
    HR(IDirectDraw_SetDisplayMode(dd, 800, 600, 8), DD_OK);
    HR(IDirectDrawSurface_IsLost(v), DDERR_SURFACELOST);
    HR(IDirectDrawSurface_Restore(v), DDERR_WRONGMODE);    /* same depth, other size */
    HR(IDirectDraw_SetDisplayMode(dd, 640, 480, 8), DD_OK);
    HR(IDirectDrawSurface_Restore(v), DD_OK);
    DDSCAPS c;
    HR(IDirectDrawSurface_GetCaps(v, &c), DD_OK);
    CHECK(c.dwCaps & DDSCAPS_VIDEOMEMORY, "restored into video memory");
    IDirectDrawSurface_Release(v);
    CHECK(heap_free(dd) == free0, "restored surface released");
    HeapFree(GetProcessHeap(), 0, s);
    HeapFree(GetProcessHeap(), 0, at);
    note("video memory heap: %u surfaces: PASS", (unsigned)n);
}

/* 24 bpp: three bytes a pixel, fills, copies, keys and GDI */
#define px24(s, x, y) px(s, x, y, 3)

static void t_24(IDirectDraw *dd)
{
    HR(IDirectDraw_SetDisplayMode(dd, 640, 480, 24), DD_OK);
    IDirectDrawSurface *p = mk_primary(dd, 1);
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    HR(IDirectDrawSurface_GetSurfaceDesc(p, &d), DD_OK);
    CHECK(d.ddpfPixelFormat.dwRGBBitCount == 24 && d.ddpfPixelFormat.dwRBitMask == 0xFF0000 && d.lPitch >= 640 * 3,
          "24 bpp primary: %u bits, red %x, pitch %d", (unsigned)d.ddpfPixelFormat.dwRGBBitCount,
          (unsigned)d.ddpfPixelFormat.dwRBitMask, (int)d.lPitch);
    RECT r = { 1, 1, 7, 3 };
    fill(p, NULL, 0x102030);
    fill(p, &r, 0x123456);
    CHECK(px24(p, 0, 0) == 0x102030 && px24(p, 1, 1) == 0x123456 && px24(p, 6, 2) == 0x123456 && px24(p, 7, 2) == 0x102030 &&
          px24(p, 639, 479) == 0x102030, "24 bpp fill");
    fill(p, &r, 0x777777);                      /* three equal bytes: the row fill */
    CHECK(px24(p, 3, 2) == 0x777777 && px24(p, 7, 1) == 0x102030, "24 bpp grey fill");
    IDirectDrawSurface *a = mk_surface(dd, 8, 2, 0, DDSCAPS_SYSTEMMEMORY);
    LONG pitch;
    BYTE *b = lock(a, &pitch);
    for (int y = 0; y < 2; y++)
        for (int x = 0; x < 8; x++) {
            DWORD v = x == 2 ? 0x00FF00 : 0x010203u * (DWORD)(x + 1) + (DWORD)y;
            b[y * pitch + x * 3] = (BYTE)v; b[y * pitch + x * 3 + 1] = (BYTE)(v >> 8); b[y * pitch + x * 3 + 2] = (BYTE)(v >> 16);
        }
    unlock(a);
    HR(IDirectDrawSurface_BltFast(p, 20, 10, a, NULL, DDBLTFAST_WAIT), DD_OK);
    CHECK(px24(p, 20, 10) == 0x010203 && px24(p, 27, 11) == 0x081018 + 1 && px24(p, 22, 10) == 0x00FF00, "24 bpp copy");
    DDCOLORKEY k = { 0x00FF00, 0x00FF00 };
    HR(IDirectDrawSurface_SetColorKey(a, DDCKEY_SRCBLT, &k), DD_OK);
    fill(p, NULL, 0x102030);
    HR(IDirectDrawSurface_BltFast(p, 20, 10, a, NULL, DDBLTFAST_SRCCOLORKEY | DDBLTFAST_WAIT), DD_OK);
    CHECK(px24(p, 22, 10) == 0x102030 && px24(p, 23, 10) == 0x04080C, "24 bpp source key");
    HDC dc;
    HR(IDirectDrawSurface_GetDC(p, &dc), DD_OK);
    SetPixel(dc, 5, 5, RGB(255, 0, 0));
    COLORREF c = GetPixel(dc, 5, 5);
    HR(IDirectDrawSurface_ReleaseDC(p, dc), DD_OK);
    CHECK(px24(p, 5, 5) == 0xFF0000 && c == RGB(255, 0, 0), "GetDC 24 bpp red is %x, GetPixel %x", (unsigned)px24(p, 5, 5), (unsigned)c);
    IDirectDrawSurface_Release(a);
    IDirectDrawSurface_Release(p);
    t_flip(dd, 1);
    note("24 bpp checks done");
}

/* -------------------------------------------------------------- the demo */

static void demo(IDirectDraw *dd)
{
    IDirectDrawSurface *f = mk_primary(dd, 2), *b = NULL;
    DDSCAPS caps = { DDSCAPS_BACKBUFFER };
    HR(IDirectDrawSurface_GetAttachedSurface(f, &caps, &b), DD_OK);
    IDirectDrawSurface *spr = mk_surface(dd, 32, 32, 0, DDSCAPS_SYSTEMMEMORY);
    LONG pitch;
    WORD *sp = (WORD *)lock(spr, &pitch);
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 32; x++) {
            int dx = x - 16, dy = y - 16;
            sp[y * pitch / 2 + x] = dx * dx + dy * dy < 225 ? (WORD)rgb16(255 - x * 6, y * 8, 128) : 0;
        }
    unlock(spr);
    DDCOLORKEY k = { 0, 0 };
    IDirectDrawSurface_SetColorKey(spr, DDCKEY_SRCBLT, &k);
    int x[40], y[40], vx[40], vy[40];
    for (int i = 0; i < 40; i++) {
        x[i] = (i * 53) % 600; y[i] = (i * 31) % 440; vx[i] = 1 + i % 5; vy[i] = 1 + i % 3;
    }
    DWORD t0 = GetTickCount(), frames = 0, fps = 0;
    char txt[64] = "";
    note("demo starts");
    while (GetTickCount() - t0 < 8000 && !(GetAsyncKeyState(VK_ESCAPE) & 0x8000)) {
        if (IDirectDrawSurface_IsLost(f) == DDERR_SURFACELOST && IDirectDrawSurface_Restore(f) != DD_OK) {
            Sleep(50);                  /* Alt+Tab: away until the window is active again */
            pump();
            continue;
        }
        fill(b, NULL, (DWORD)rgb16(0, 0, 64));
        for (int i = 0; i < 40; i++) {
            x[i] += vx[i]; y[i] += vy[i];
            if (x[i] < 0 || x[i] > 640 - 32) { vx[i] = -vx[i]; x[i] += vx[i]; }
            if (y[i] < 0 || y[i] > 480 - 32) { vy[i] = -vy[i]; y[i] += vy[i]; }
            IDirectDrawSurface_BltFast(b, (DWORD)x[i], (DWORD)y[i], spr, NULL, DDBLTFAST_SRCCOLORKEY | DDBLTFAST_WAIT);
        }
        HDC dc;
        if (IDirectDrawSurface_GetDC(b, &dc) == DD_OK) {
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(255, 255, 0));
            TextOutA(dc, 8, 8, txt, lstrlenA(txt));
            IDirectDrawSurface_ReleaseDC(b, dc);
        }
        IDirectDrawSurface_Flip(f, NULL, DDFLIP_WAIT);
        frames++;
        DWORD t = GetTickCount() - t0;
        if (t >= 1000 && t / 1000 != fps) {
            fps = t / 1000;
            wsprintfA(txt, "win98rw DirectDraw: %u fps", (unsigned)(frames * 1000 / t));
        }
        pump();
    }
    note("demo: %u frames in %u ms", (unsigned)frames, (unsigned)(GetTickCount() - t0));
    IDirectDrawSurface_Release(spr);
    IDirectDrawSurface_Release(b);
    IDirectDrawSurface_Release(f);
}

#ifdef DXTEST_HAL
static int hal_seen;

/* "HALTEST /T": the display driver's own HAL (stage DX-10, step 6),
 * with W98RW_DISPLAY=W16DISP.DRV (a 640x480x8 screen and 512 KiB of
 * video memory after it, all of the card's memory as dwVidMemTotal, as
 * the HEL counts it): the hand-made driver's 32-bit half
 * W16THAL.DLL fills and copies 8-bit video memory and counts its calls;
 * what it does not do (system memory, colour keys) stays with the HEL */
typedef DWORD (WINAPI *halcalls_fn)(void);
typedef void (WINAPI *halcounts_fn)(DWORD *);
typedef void (WINAPI *halbusy_fn)(DWORD);

/* blits between two surfaces in video memory at the desktop's mode, by
 * the driver's HAL or (W98RW_DDHAL=0) by the HEL */
static void t_vram_speed(IDirectDrawSurface *a, IDirectDrawSurface *b, int bytes, int hal);

static void t_hal_vram(IDirectDraw *dd, int hal)
{
    IDirectDrawSurface *a = mk_surface(dd, 256, 256, 0, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY);
    IDirectDrawSurface *b = mk_surface(dd, 256, 256, 0, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY);
    LONG pitch;
    lock(b, &pitch);
    unlock(b);
    DDSURFACEDESC desc = { 0 };
    desc.dwSize = sizeof desc;
    HR(IDirectDrawSurface_GetSurfaceDesc(b, &desc), DD_OK);
    int bytes = (int)(desc.ddpfPixelFormat.dwRGBBitCount + 7) / 8;
    CHECK(pitch == desc.lPitch && pitch >= bytes * 256, "video pitch %d", (int)pitch);
    note("device video surface pitch %d, %d bytes/pixel", (int)pitch, bytes);
    fill(a, NULL, 0x25);
    CHECK(px(a, 0, 0, bytes) == 0x25 && px(a, 255, 255, bytes) == 0x25,
          "first and last pixel of the video fill");
    fill(b, NULL, 0x19);
    HR(IDirectDrawSurface_Blt(b, NULL, a, NULL, DDBLT_WAIT, NULL), DD_OK);
    CHECK(px(b, 0, 0, bytes) == 0x25 && px(b, 255, 255, bytes) == 0x25,
          "first and last pixel of the video copy");
    if (!video_only)
        t_vram_speed(a, b, bytes, hal);
    IDirectDrawSurface_Release(b);
    IDirectDrawSurface_Release(a);
}

static void t_vram_speed(IDirectDrawSurface *a, IDirectDrawSurface *b, int bytes, int hal)
{
    const int ms = test_mode ? 300 : 1000;
    /* Drain each batch before sampling the time. Otherwise this can
     * count a long queue of submissions as completed copies. */
    DWORD t0 = now(), n = 0;
    do {
        for (int i = 0; i < 8; i++)
            HR(IDirectDrawSurface_Blt(b, NULL, a, NULL, DDBLT_WAIT, NULL), DD_OK);
        lock(b, NULL);
        unlock(b);
        n += 8;
    } while (now() - t0 < (DWORD)ms);
    DWORD copies = n * 1000 / (now() - t0);
    t0 = now(); n = 0;
    do {
        for (int i = 0; i < 8; i++)
            fill(b, NULL, n++ & 255);
        lock(b, NULL);
        unlock(b);
    } while (now() - t0 < (DWORD)ms);
    DWORD fills = n * 1000 / (now() - t0);
    CHECK(px(b, 255, 255, bytes) == ((n - 1) & 255), "last video fill");
    note("speed video memory 256x256 by the %s: %u copies/s, %u fills/s",
         !on_w98rw ? "runtime" : hal ? "HAL" : "HEL", (unsigned)copies, (unsigned)fills);
}

static DWORD hal_free(IDirectDraw *dd)
{
    DDCAPS hw = { 0 };
    hw.dwSize = sizeof hw;
    HR(IDirectDraw_GetCaps(dd, &hw, NULL), DD_OK);
    return hw.dwVidMemFree;
}

/* The display driver's current page, the surface returned by GDI and
 * the addresses seen through Lock must agree even after a busy Flip. */
static void t_hal_primary(IDirectDraw *dd, HMODULE th)
{
    typedef DWORD (WINAPI *page_fn)(DWORD);
    page_fn page = (page_fn)(void *)GetProcAddress(th, "W16THAL_Page");
    CHECK(page != NULL, "primary page probe");
    DWORD excl = DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN;
    HR(IDirectDraw_SetCooperativeLevel(dd, win, excl), DD_OK);
    DWORD free0 = hal_free(dd);
    for (DWORD runtime = 0; runtime <= 1; runtime++) {
        page(runtime);
        DWORD left = free0 - 640 * 480 - (runtime ? 0 : 64);
        DDSURFACEDESC d = { 0 };
        d.dwSize = sizeof d;
        d.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
        d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_COMPLEX | DDSCAPS_FLIP | DDSCAPS_VIDEOMEMORY;
        d.dwBackBufferCount = 2;
        IDirectDrawSurface *f = NULL, *b = NULL, *g = NULL;
        HR(IDirectDraw_CreateSurface(dd, &d, &f, NULL), DDERR_OUTOFVIDEOMEMORY);
        CHECK(!f && hal_free(dd) == free0, "partial primary allocation leaked");
        f = mk_primary(dd, 2);
        DDSCAPS caps = { 0 };
        HR(IDirectDrawSurface_GetCaps(f, &caps), DD_OK);
        CHECK((caps.dwCaps & DDSCAPS_SYSTEMMEMORY) && hal_free(dd) == free0, "primary fallback");
        IDirectDrawSurface_Release(f);

        d.dwBackBufferCount = 1;
        HR(IDirectDraw_CreateSurface(dd, &d, &f, NULL), DD_OK);
        caps.dwCaps = DDSCAPS_BACKBUFFER;
        HR(IDirectDrawSurface_GetAttachedSurface(f, &caps, &b), DD_OK);
        HR(IDirectDrawSurface_GetCaps(b, &caps), DD_OK);
        CHECK((caps.dwCaps & DDSCAPS_VIDEOMEMORY) && hal_free(dd) == left, "primary page cost");
        BYTE *front = lock(f, NULL);
        front[64 * 640 + 64] = 34;
        unlock(f);
        BYTE *back = lock(b, NULL);
        back[64 * 640 + 64] = 85;
        unlock(b);
        HR(IDirectDrawSurface_Flip(f, NULL, DDFLIP_DONOTWAIT), DDERR_WASSTILLDRAWING);
        CHECK(page(runtime) == (DWORD)front && px(f, 64, 64, 1) == 34, "busy flip moved the front");
        HR(IDirectDrawSurface_Flip(f, NULL, DDFLIP_WAIT), DD_OK);
        CHECK(page(runtime) == (DWORD)back && px(f, 64, 64, 1) == 85 && px(b, 64, 64, 1) == 34,
              "primary pages did not exchange");
        HR(IDirectDraw_GetGDISurface(dd, &g), DD_OK);
        CHECK(g == b, "GDI page did not move to the back");
        IDirectDrawSurface_Release(g);
        HR(IDirectDraw_FlipToGDISurface(dd), DD_OK);
        CHECK(page(runtime) == (DWORD)front && px(f, 64, 64, 1) == 34 && px(b, 64, 64, 1) == 85,
              "return to GDI");
        HR(IDirectDrawSurface_Flip(f, NULL, DDFLIP_WAIT), DD_OK);
        HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
        CHECK(page(runtime) == (DWORD)front, "desktop page on leaving exclusive mode");
        HR(IDirectDraw_SetCooperativeLevel(dd, win, excl), DD_OK);
        HR(IDirectDrawSurface_IsLost(f), DDERR_SURFACELOST);
        HR(IDirectDrawSurface_IsLost(b), DDERR_SURFACELOST);
        CHECK(hal_free(dd) == free0, "lost primary retained its pages");
        HR(IDirectDrawSurface_Restore(f), DD_OK);
        CHECK(hal_free(dd) == left, "restored primary page cost");
        HR(IDirectDrawSurface_Flip(f, NULL, DDFLIP_WAIT), DD_OK);
        IDirectDrawSurface_Release(b);
        IDirectDrawSurface_Release(f);
        CHECK(page(runtime) == (DWORD)front && hal_free(dd) == free0, "rotated primary release");
    }
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
    note("driver primary pages: PASS");
}

/* One overlay, two or three buffers. Release the three-buffer chain
 * after a partial rotation, as in the Rage Pro comparison. */
static void t_hal_overlay_chain(IDirectDraw *dd, IDirectDrawSurface *p, DDSURFACEDESC d)
{
    DWORD free0 = hal_free(dd);
    IDirectDrawSurface *s = NULL;
    d.dwFlags |= DDSD_BACKBUFFERCOUNT;
    d.ddsCaps.dwCaps |= DDSCAPS_COMPLEX | DDSCAPS_FLIP;
    d.dwBackBufferCount = 3;            /* failed after allocation */
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_OUTOFVIDEOMEMORY);
    CHECK(!s && hal_free(dd) == free0, "partial chain leaked");
    d.dwBackBufferCount = 4;            /* overlapping driver buffers */
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDPIXELFORMAT);
    CHECK(!s && hal_free(dd) == free0, "aliased chain leaked");
    for (DWORD n = 2; n <= 3; n++) {
        d.dwBackBufferCount = n - 1;
        d.ddpfPixelFormat.dwFourCC = n == 2 ? MAKEFOURCC('U', 'Y', 'V', 'Y') : MAKEFOURCC('Y', 'U', 'Y', '2');
        HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DD_OK);
        CHECK(hal_free(dd) == free0 - n * 4160, "chain cost");
        IDirectDrawSurface *buf[3] = { s };
        for (DWORD i = 0; i < n; i++) {
            if (i) {
                DDSCAPS c = { i == 1 ? DDSCAPS_BACKBUFFER : DDSCAPS_FLIP };
                HR(IDirectDrawSurface_GetAttachedSurface(buf[i - 1], &c, &buf[i]), DD_OK);
            }
            LONG pitch;
            BYTE *bits = lock(buf[i], &pitch);
            CHECK(pitch == 128, "overlay pitch");
            bits[0] = (BYTE)(0x80 + i);
            unlock(buf[i]);
        }
        RECT dst = { 32, 48, 224, 144 };
        HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, &dst, DDOVER_SHOW, NULL), DD_OK);
        HR(IDirectDrawSurface_Flip(s, NULL, DDFLIP_DONOTWAIT), DDERR_WASSTILLDRAWING);
        for (DWORD i = 0; i <= n + 1; i++) {
            if (i)
                HR(IDirectDrawSurface_Flip(s, NULL, DDFLIP_WAIT), DD_OK);
            CHECK(*lock(s, NULL) == 0x80 + i % n, "overlay front after %u flips", (unsigned)i);
            unlock(s);
        }
        LONG x, y;
        HR(IDirectDrawSurface_GetOverlayPosition(s, &x, &y), DD_OK);
        CHECK(x == 32 && y == 48, "flip moved overlay");
        if (n == 3) {
            HR(IDirectDrawSurface_Flip(s, buf[2], DDFLIP_WAIT), DD_OK);
            CHECK(*lock(s, NULL) == 0x80, "targeted flip front");
            unlock(s);
            CHECK(*lock(buf[1], NULL) == 0x82, "targeted flip moved the other back");
            unlock(buf[1]);
        }
        HR(IDirectDrawSurface_Flip(s, NULL, DDFLIP_NOVSYNC), DD_OK);
        BYTE current = *lock(s, NULL);
        unlock(s);
        CHECK(current == (n == 2 ? 0x80 : 0x82), "UpdateOverlay fallback");
        HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, NULL, DDOVER_HIDE, NULL), DD_OK);
        dst.top = 52;
        HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, &dst, DDOVER_SHOW, NULL), DD_OK);
        HR(IDirectDrawSurface_Flip(s, NULL, DDFLIP_NOVSYNC), DDERR_INVALIDPARAMS);
        CHECK(*lock(s, NULL) == current, "failed flip changed the front");
        unlock(s);
        HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, NULL, DDOVER_HIDE, NULL), DD_OK);
        for (DWORD i = n; i; i--)
            IDirectDrawSurface_Release(buf[i - 1]);
        CHECK(hal_free(dd) == free0, "rotated chain leaked");
    }
}

/* Planar YUV and a code of unknown layout, as the driver allocates
 * them (W16THAL: pitch on 16 bytes in a block of the packed size). */
static void t_hal_planar(IDirectDraw *dd, IDirectDrawSurface *p)
{
    const DWORD yv12 = MAKEFOURCC('Y', 'V', '1', '2'), yvu9 = MAKEFOURCC('Y', 'V', 'U', '9');
    DWORD free0 = hal_free(dd);
    IDirectDrawSurface *s = NULL, *t = NULL;
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    d.dwWidth = 64;
    d.dwHeight = 32;
    d.ddpfPixelFormat.dwSize = sizeof d.ddpfPixelFormat;
    d.ddpfPixelFormat.dwFlags = DDPF_FOURCC;
    d.ddpfPixelFormat.dwFourCC = yv12;
    d.ddsCaps.dwCaps = DDSCAPS_OVERLAY | DDSCAPS_SYSTEMMEMORY;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_NOOVERLAYHW);
    d.ddsCaps.dwCaps = DDSCAPS_OVERLAY;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DD_OK);
    DDSURFACEDESC got = { 0 };
    got.dwSize = sizeof got;
    HR(IDirectDrawSurface_GetSurfaceDesc(s, &got), DD_OK);
    CHECK(got.lPitch == 64 && got.ddpfPixelFormat.dwFlags == DDPF_FOURCC && got.ddpfPixelFormat.dwFourCC == yv12 &&
          got.ddpfPixelFormat.dwYUVBitCount == 12 && hal_free(dd) == free0 - 4160,
          "YV12 overlay pitch %d bits %u", (int)got.lPitch, (unsigned)got.ddpfPixelFormat.dwYUVBitCount);
    LONG pitch;
    BYTE *bits = lock(s, &pitch);
    bits[0] = 0x10;                      /* Y */
    bits[64 * 32] = 0x20;                /* V */
    bits[64 * 32 + 32 * 16 + 32 * 16 - 1] = 0x30;   /* the last U byte */
    unlock(s);
    RECT r = { 8, 4, 16, 8 };
    DDSURFACEDESC l = { 0 };
    l.dwSize = sizeof l;
    HR(IDirectDrawSurface_Lock(s, &r, &l, DDLOCK_WAIT, NULL), DD_OK);
    CHECK((BYTE *)l.lpSurface == bits + 4 * 64 + 8, "planar rectangle in the Y plane");
    unlock(s);
    bits = lock(s, NULL);
    CHECK(bits[0] == 0x10 && bits[64 * 32] == 0x20 && bits[64 * 32 + 1023] == 0x30, "planar readback");
    unlock(s);
    RECT dst = { 32, 48, 160, 112 };
    HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, &dst, DDOVER_SHOW, NULL), DD_OK);
    HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, NULL, DDOVER_HIDE, NULL), DD_OK);
    /* the HEL does not know where the planes' samples go */
    DDBLTFX fx = { 0 };
    fx.dwSize = sizeof fx;
    HR(IDirectDrawSurface_Blt(s, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx), DDERR_UNSUPPORTED);
    d.ddpfPixelFormat.dwFourCC = yvu9;
    HR(IDirectDraw_CreateSurface(dd, &d, &t, NULL), DD_OK);
    HR(IDirectDrawSurface_GetSurfaceDesc(t, &got), DD_OK);
    CHECK(got.lPitch == 64 && got.ddpfPixelFormat.dwYUVBitCount == 9, "YVU9 overlay");
    HR(IDirectDrawSurface_Blt(s, NULL, t, NULL, DDBLT_WAIT, NULL), DDERR_UNSUPPORTED);
    IDirectDrawSurface_Release(t);
    t = NULL;
    HR(IDirectDrawSurface_Blt(s, NULL, s, NULL, DDBLT_WAIT, NULL), DDERR_UNSUPPORTED);
    IDirectDrawSurface_Release(s);
    s = NULL;
    CHECK(hal_free(dd) == free0, "planar overlays leaked");
    d.dwWidth = 68;                      /* the driver's block is short */
    d.ddpfPixelFormat.dwFourCC = yv12;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDPIXELFORMAT);
    d.dwWidth = 64;
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN;
    d.ddpfPixelFormat.dwFourCC = yvu9;   /* the driver's own refusal */
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_OUTOFVIDEOMEMORY);
    CHECK(!s && hal_free(dd) == free0, "refused planar leaked");
    d.ddsCaps.dwCaps = DDSCAPS_OVERLAY;  /* no location: system memory is tried last */
    d.dwHeight = 16;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_NOOVERLAYHW);
    d.ddsCaps.dwCaps = DDSCAPS_OVERLAY | DDSCAPS_VIDEOMEMORY;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_OUTOFVIDEOMEMORY);
    d.dwHeight = 32;
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN;
    d.dwWidth = 70;                      /* the runtime places all three planes */
    d.ddpfPixelFormat.dwFourCC = yv12;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DD_OK);
    bits = lock(s, &pitch);
    CHECK(pitch == 72 && hal_free(dd) == free0 - 72 * 48, "runtime planar allocation %d", (int)pitch);
    bits[72 * 32 + 36 * 16 * 2 - 1] = 0x5a;
    unlock(s);
    IDirectDrawSurface_Release(s);
    s = NULL;
    d.ddpfPixelFormat.dwFourCC = MAKEFOURCC('T', 'E', 'S', 'T');
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDPIXELFORMAT);
    d.dwWidth = 64;                      /* unknown layout: the driver's word */
    d.ddpfPixelFormat.dwYUVBitCount = 7;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DD_OK);
    HR(IDirectDrawSurface_GetSurfaceDesc(s, &got), DD_OK);
    CHECK(got.lPitch == 128 && got.ddpfPixelFormat.dwYUVBitCount == 7, "unknown FourCC kept");
    HR(IDirectDrawSurface_Blt(s, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx), DDERR_UNSUPPORTED);
    IDirectDrawSurface_Release(s);
    CHECK(hal_free(dd) == free0, "FourCC surfaces leaked");
    note("driver planar YUV: PASS");
}

/* W16DISP supplies a duplicate, an unknown format, two packed and two
 * planar ones. All but the duplicate are listed, in driver order. */
static void t_hal_overlay(IDirectDraw *dd)
{
    const DWORD uyvy = MAKEFOURCC('U', 'Y', 'V', 'Y'), yuy2 = MAKEFOURCC('Y', 'U', 'Y', '2');
    const DWORD want[5] = { uyvy, MAKEFOURCC('T', 'E', 'S', 'T'), MAKEFOURCC('Y', 'V', '1', '2'), yuy2,
                            MAKEFOURCC('Y', 'V', 'U', '9') };
    DWORD codes[6] = { 0 }, n = 0;
    HR(IDirectDraw_GetFourCCCodes(dd, &n, NULL), DD_OK);
    CHECK(n == 5, "FourCC count %u", (unsigned)n);
    n = 1;
    HR(IDirectDraw_GetFourCCCodes(dd, &n, codes), DD_OK);
    CHECK(n == 1 && codes[0] == uyvy && !codes[1], "short FourCC list");
    n = 6;
    HR(IDirectDraw_GetFourCCCodes(dd, &n, codes), DD_OK);
    int order = n == 5 && !codes[5];
    for (DWORD i = 0; i < 5; i++)
        order &= codes[i] == want[i];
    CHECK(order, "FourCC order");

    IDirectDrawSurface *p = mk_primary(dd, 0), *s = NULL;
    DWORD free0 = hal_free(dd);
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    d.dwWidth = 64;
    d.dwHeight = 32;
    d.ddpfPixelFormat.dwSize = sizeof d.ddpfPixelFormat;
    d.ddpfPixelFormat.dwFlags = DDPF_FOURCC;
    d.ddpfPixelFormat.dwFourCC = uyvy;
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDPIXELFORMAT);
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DD_OK);
    LONG pitch;
    lock(s, &pitch);
    unlock(s);
    CHECK(pitch == 128 && hal_free(dd) == free0 - 4160, "packed offscreen allocation");
    DDCOLORKEY single = { 0x1c, 0x1c };
    HR(IDirectDrawSurface_SetColorKey(s, DDCKEY_DESTOVERLAY, &single), DDERR_NOTAOVERLAYSURFACE);
    IDirectDrawSurface_Release(s);
    d.dwWidth = 68;                      /* short driver buffer, no fallback */
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDPIXELFORMAT);
    d.dwWidth = 70;                      /* accepted format, no driver allocation */
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DD_OK);
    BYTE *row = lock(s, &pitch);
    CHECK(pitch == 144 && hal_free(dd) == free0 - 144 * 32, "runtime YUV allocation");
    row[31 * pitch + 139] = 0x7b;
    unlock(s);
    row = lock(s, &pitch);
    CHECK(row[31 * pitch + 139] == 0x7b, "last packed YUV byte");
    unlock(s);
    IDirectDrawSurface_Release(s);
    d.ddsCaps.dwCaps = DDSCAPS_OVERLAY | DDSCAPS_VIDEOMEMORY;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDPIXELFORMAT);
    d.ddpfPixelFormat.dwFourCC = yuy2;
    d.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDPIXELFORMAT);
    d.ddsCaps.dwCaps = DDSCAPS_OVERLAY | DDSCAPS_VIDEOMEMORY;
    d.dwWidth = 68;                      /* driver pitch too short */
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDPIXELFORMAT);
    CHECK(!s && hal_free(dd) == free0, "short YUV allocation leaked");
    d.dwWidth = 64;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DD_OK);
    RECT dst = { 32, 48, 224, 144 };
    HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, &dst, DDOVER_SHOW, NULL), DD_OK);
    DDCAPS hw = { 0 }, emu = { 0 };
    hw.dwSize = emu.dwSize = sizeof hw;
    HR(IDirectDraw_GetCaps(dd, &hw, &emu), DD_OK);
    CHECK(hw.dwNumFourCCCodes == 5 && !emu.dwNumFourCCCodes &&
          hw.dwMaxVisibleOverlays == 1 && !hw.dwCurrVisibleOverlays, "overlay caps");
    DDSCAPS caps;
    HR(IDirectDrawSurface_GetCaps(s, &caps), DD_OK);
    CHECK(caps.dwCaps & DDSCAPS_VISIBLE, "overlay is visible");
    HR(IDirectDrawSurface_SetOverlayPosition(s, 208, 240), DD_OK);
    HR(IDirectDrawSurface_SetOverlayPosition(s, 1, 1), DDERR_INVALIDPOSITION);
    HR(IDirectDrawSurface_UpdateOverlay(s, NULL, NULL, NULL, DDOVER_HIDE, NULL), DDERR_INVALIDPARAMS);
    LONG x, y;
    HR(IDirectDrawSurface_GetOverlayPosition(s, &x, &y), DD_OK);
    CHECK(x == 208 && y == 240, "failed move changed position");
    HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, NULL, DDOVER_HIDE, NULL), DD_OK);
    HR(IDirectDrawSurface_GetOverlayPosition(s, &x, &y), DDERR_OVERLAYNOTVISIBLE);
    HR(IDirectDrawSurface_GetCaps(s, &caps), DD_OK);
    CHECK(!x && !y && !(caps.dwCaps & DDSCAPS_VISIBLE), "hidden overlay state");
    dst.top += 2;                        /* W16THAL expects both keys here */
    dst.bottom += 2;
    DDCOLORKEY dest = { 0x1c, 0x2d }, src = { 0x37, 0x37 }, read = { 0x55, 0x77 };
    DWORD show = DDOVER_SHOW | DDOVER_KEYDEST | DDOVER_KEYSRC;
    HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, &dst, DDOVER_SHOW | DDOVER_KEYDEST, NULL), DDERR_INVALIDPARAMS);
    HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, &dst, DDOVER_SHOW | DDOVER_KEYSRC, NULL), DDERR_INVALIDPARAMS);
    HR(IDirectDrawSurface_SetColorKey(p, DDCKEY_DESTOVERLAY, &dest), DD_OK);
    HR(IDirectDrawSurface_SetColorKey(p, DDCKEY_SRCOVERLAY, &src), DD_OK);
    HR(IDirectDrawSurface_GetColorKey(p, DDCKEY_SRCOVERLAY, &read), DDERR_INVALIDPARAMS);
    CHECK(read.dwColorSpaceLowValue == 0x55 && read.dwColorSpaceHighValue == 0x77, "failed key read");
    HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, &dst, show, NULL), DDERR_INVALIDPARAMS);
    HR(IDirectDrawSurface_SetColorKey(s, DDCKEY_SRCOVERLAY | DDCKEY_COLORSPACE, &src), DD_OK);
    HR(IDirectDrawSurface_SetColorKey(s, DDCKEY_SRCOVERLAY | DDCKEY_COLORSPACE, &dest), DDERR_NOCOLORKEYHW);
    HR(IDirectDrawSurface_SetColorKey(p, DDCKEY_DESTOVERLAY | DDCKEY_COLORSPACE, &dest), DDERR_NOCOLORKEYHW);
    HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, &dst, show, NULL), DD_OK);
    DDOVERLAYFX fx = { 0 };
    fx.dwSize = sizeof fx;
    fx.dckSrcColorkey = src;
    HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, &dst, show | DDOVER_KEYSRCOVERRIDE, &fx), DDERR_INVALIDPARAMS);
    HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, &dst, show | DDOVER_KEYDESTOVERRIDE, &fx), DDERR_INVALIDPARAMS);
    HR(IDirectDrawSurface_GetOverlayPosition(s, &x, &y), DD_OK);
    CHECK(x == 32 && y == 50, "failed key change moved overlay");
    HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, NULL, DDOVER_HIDE, NULL), DD_OK);
    HR(IDirectDrawSurface_SetColorKey(s, DDCKEY_SRCOVERLAY, NULL), DD_OK);
    HR(IDirectDrawSurface_GetColorKey(s, DDCKEY_SRCOVERLAY, &read), DDERR_NOCOLORKEY);
    HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, &dst, show, NULL), DDERR_INVALIDPARAMS);
    DWORD mixed = DDOVER_SHOW | DDOVER_KEYDEST | DDOVER_KEYSRCOVERRIDE;
    HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, &dst, mixed, &fx), DD_OK);
    HR(IDirectDrawSurface_GetColorKey(s, DDCKEY_SRCOVERLAY, &read), DDERR_NOCOLORKEY);
    HR(IDirectDrawSurface_GetColorKey(p, DDCKEY_DESTOVERLAY, &read), DD_OK);
    CHECK(read.dwColorSpaceLowValue == 0x1c && read.dwColorSpaceHighValue == 0x1c, "stored overlay key");
    HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, NULL, DDOVER_HIDE, NULL), DD_OK);
    IDirectDrawSurface_Release(s);
    t_hal_overlay_chain(dd, p, d);
    t_hal_planar(dd, p);
    d.dwFlags |= DDSD_CKSRCOVERLAY;
    d.ddckCKSrcOverlay = dest;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_NOCOLORKEYHW);
    CHECK(!s && hal_free(dd) == free0, "unsupported overlay range leaked");
    d.ddckCKSrcOverlay = src;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DD_OK);
    HR(IDirectDrawSurface_UpdateOverlay(s, NULL, p, &dst, show, NULL), DD_OK);
    IDirectDrawSurface_Release(s);
    IDirectDrawSurface_Release(p);
    CHECK(hal_free(dd) == free0, "overlay allocation leaked");
    note("driver FourCC overlays: PASS");
}

/* W16THAL returns an address inside a larger block. Check rollback
 * and runtime placement while a second request could alias that block. */
static void t_hal_alloc(IDirectDraw *dd, HMODULE th)
{
    halcalls_fn count = (halcalls_fn)(void *)GetProcAddress(th, "W16THAL_Allocations");
    CHECK(count != NULL, "allocation counters");
    DWORD initial = count(), free0 = hal_free(dd);
    DWORD caps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY;
    IDirectDrawSurface *a = mk_surface(dd, 65, 32, 0, caps);
    LONG pitch;
    lock(a, &pitch);
    unlock(a);
    CHECK(pitch == 128 && count() == initial + 1 && hal_free(dd) == free0 - (128 * 32 + 64),
          "driver allocation and pitch %d", (int)pitch);
    fill(a, NULL, 0x37);
    DWORD left = hal_free(dd);
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    d.ddsCaps.dwCaps = caps;
    d.dwHeight = 32;
    IDirectDrawSurface *b = NULL;
    d.dwWidth = 66;
    HR(IDirectDraw_CreateSurface(dd, &d, &b, NULL), DDERR_INVALIDPIXELFORMAT);
    d.dwWidth = 67;
    HR(IDirectDraw_CreateSurface(dd, &d, &b, NULL), DDERR_OUTOFVIDEOMEMORY);
    CHECK(!b && hal_free(dd) == left, "failed request leaked video memory");
    for (int w = 68; w <= 70; w++) {
        b = mk_surface(dd, w, 32, 0, caps);
        lock(b, &pitch);
        unlock(b);
        CHECK(pitch == ((w + 3) & ~3), "runtime pitch %d for width %d", (int)pitch, w);
        fill(b, NULL, 0x61);
        IDirectDrawSurface_Release(b);
        CHECK(hal_free(dd) == left && px(a, 64, 31, 1) == 0x37, "fallback changed live surface");
    }
    IDirectDrawSurface_Release(a);
    CHECK(count() == initial + 0x10001 && hal_free(dd) == free0, "unbalanced driver allocation");

    /* A plain surface lets the runtime choose. Use the same driver
     * pitch as for explicit video memory, then fall back on failure. */
    DDSCAPS got;
    a = mk_surface(dd, 65, 32, 0, DDSCAPS_OFFSCREENPLAIN);
    HR(IDirectDrawSurface_GetCaps(a, &got), DD_OK);
    lock(a, &pitch);
    unlock(a);
    CHECK(got.dwCaps == (caps | DDSCAPS_LOCALVIDMEM) && pitch == 128 &&
          hal_free(dd) == free0 - (128 * 32 + 64), "default driver placement");
    b = mk_surface(dd, 67, 32, 0, DDSCAPS_OFFSCREENPLAIN);
    HR(IDirectDrawSurface_GetCaps(b, &got), DD_OK);
    CHECK(got.dwCaps == (DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY) &&
          hal_free(dd) == free0 - (128 * 32 + 64), "default placement after driver failure");
    IDirectDrawSurface_Release(b);
    IDirectDrawSurface_Release(a);

    /* The driver returns 128 bytes even for 65 16-bit pixels. Reject
     * that pitch against the requested format on the 8-bit desktop. */
    a = mk_surface(dd, 65, 32, 16, DDSCAPS_OFFSCREENPLAIN);
    lock(a, &pitch);
    unlock(a);
    CHECK(pitch >= 130 && count() == initial + 0x30003, "short driver pitch %d", (int)pitch);
    IDirectDrawSurface_Release(a);
    CHECK(hal_free(dd) == free0, "default placement leaked video memory");
    note("driver surface allocation and fallback: PASS");
}

/* Borrow the display for a movie at the other depth and request the
 * original mode again, without releasing exclusive access in between. */
static void t_hal_return(IDirectDraw *dd, halcalls_fn calls)
{
    BOOL (WINAPI *info)(struct w98rw_disp *) =
        (void *)GetProcAddress(GetModuleHandleA("GDI32.DLL"), "W98RW_DispInfo");
    struct w98rw_disp desk, mode;
    CHECK(info && info(&desk) && (desk.flags & W98RW_DISP_DRIVER) && desk.w == 640 && desk.h == 480 &&
          (desk.bpp == 8 || desk.bpp == 16) && calls && calls() != (DWORD)-1, "expected a 640x480 driver desktop");
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN), DD_OK);
    DWORD other = desk.bpp == 8 ? 16 : 8;
    DWORD local = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY;
    DWORD free0 = hal_free(dd);
    IDirectDrawSurface *stale = mk_surface(dd, 65, 32, 0, local);
    IDirectDrawSurface *keep = mk_surface(dd, 65, 32, 0, local);
    DWORD two = hal_free(dd);
    CHECK(two < free0, "two surfaces use video memory");
    HR(IDirectDraw_SetDisplayMode(dd, 640, 480, other), DD_OK);
    HR(IDirectDrawSurface_IsLost(stale), DDERR_SURFACELOST);
    HR(IDirectDrawSurface_IsLost(keep), DDERR_SURFACELOST);
    CHECK(info(&mode) && mode.bpp == (int)other && !(mode.flags & W98RW_DISP_DRIVER) &&
          calls() == (DWORD)-1, "HAL still active on VBE");
    if (other == 16 && (mode.flags & W98RW_DISP_PAN) && mode.vram_size >= 2u * mode.pitch * mode.h) {
        IDirectDrawSurface *front = mk_primary(dd, 1), *back = NULL;
        DDSCAPS caps = { DDSCAPS_BACKBUFFER };
        HR(IDirectDrawSurface_GetAttachedSurface(front, &caps, &back), DD_OK);
        fill(front, NULL, 0);
        fill(back, NULL, 0x1F);
        HR(IDirectDrawSurface_Flip(front, NULL, DDFLIP_WAIT), DD_OK);
        HDC dc = GetDC(NULL);
        COLORREF color = GetPixel(dc, 20, 20);
        ReleaseDC(NULL, dc);
        CHECK(GetBValue(color) >= 248 && !(color & 0xFFFF), "GDI pixel after flip: %lx", color);
        HR(IDirectDraw_FlipToGDISurface(dd), DD_OK);
        IDirectDrawSurface_Release(back);
        IDirectDrawSurface_Release(front);
    }
    HR(IDirectDraw_SetDisplayMode(dd, 640, 480, desk.bpp), DD_OK);
    CHECK(info(&mode) && (mode.flags & W98RW_DISP_DRIVER) && mode.fb == desk.fb &&
          mode.bpp == desk.bpp && mode.pitch == desk.pitch && calls() != (DWORD)-1,
          "driver after mode change: flags %lx, fb %lx, initial %lx", mode.flags, (DWORD)mode.fb, (DWORD)desk.fb);
    CHECK(hal_free(dd) == free0, "heap did not return with the desktop");
    IDirectDrawSurface *fresh = mk_surface(dd, 65, 32, 0, local);
    fill(fresh, NULL, 0x17);
    DWORD one = hal_free(dd);
    IDirectDrawSurface_Release(stale);
    CHECK(hal_free(dd) == one, "late release freed memory in the new mode");
    HR(IDirectDrawSurface_Restore(keep), DD_OK);
    HR(IDirectDrawSurface_IsLost(keep), DD_OK);
    CHECK(hal_free(dd) == two, "Restore did not repeat driver placement");
    fill(keep, NULL, 0x35);
    CHECK(px(fresh, 64, 31, desk.bpp / 8) == 0x17 && px(keep, 64, 31, desk.bpp / 8) == 0x35,
          "new and restored surfaces overlap");
    IDirectDrawSurface_Release(fresh);
    IDirectDrawSurface_Release(keep);
    CHECK(hal_free(dd) == free0, "heap after final release");
    IDirectDrawSurface *primary = mk_primary(dd, 0);
    LONG pitch;
    BYTE *fb = lock(primary, &pitch);
    unlock(primary);
    CHECK(fb == desk.fb && pitch == desk.pitch, "primary after mode change");
    IDirectDrawSurface_Release(primary);
    IDirectDrawSurface *tile = mk_surface(dd, 64, 32, 0, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY);
    DWORD before = calls();
    fill(tile, NULL, 0x25);
    CHECK(calls() > before && px(tile, 63, 31, desk.bpp / 8) == 0x25, "HAL fill after mode change");
    IDirectDrawSurface_Release(tile);
    HR(IDirectDraw_RestoreDisplayMode(dd), DD_OK);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
    note("device mode return %d -> %d -> %d, primary %lx: PASS", desk.bpp, (int)other, desk.bpp, (DWORD)fb);
}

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
            fail_at(++check_no, __LINE__, "%s gamma at %d: %x %x %x", gc ? "primary" : "screen",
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
    HR(IDirectDraw_CreateSurface(a, &d, &s, NULL), DDERR_UNSUPPORTED);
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

/* A temporary GDI mode, a game mode and the original desktop must be
 * distinguishable. W16RECT has a usable HAL only on the last of these. */
static void t_desktop_return(DWORD available)
{
    DEVMODEA dm = { 0 };
    dm.dmSize = sizeof dm;
    dm.dmFields = DM_BITSPERPEL;
    dm.dmBitsPerPel = 16;
    CHECK(ChangeDisplaySettingsA(&dm, 0) == DISP_CHANGE_SUCCESSFUL, "temporary desktop");
    IDirectDraw *dd = NULL;
    HR(DirectDrawCreate(NULL, &dd, NULL), DD_OK);
    DWORD exclusive = DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN;
    HR(IDirectDraw_SetCooperativeLevel(dd, win, exclusive), DD_OK);
    HR(IDirectDraw_RestoreDisplayMode(dd), DD_OK);
    DDSURFACEDESC mode = { 0 };
    mode.dwSize = sizeof mode;
    HR(IDirectDraw_GetDisplayMode(dd, &mode), DD_OK);
    CHECK(mode.ddpfPixelFormat.dwRGBBitCount == 16, "restore without mode change");

    /* Return to the temporary desktop ourselves. A later switch away
     * from it must still restore the saved 8-bit desktop. */
    HR(IDirectDraw_SetDisplayMode(dd, 640, 480, 8), DD_OK);
    HR(IDirectDraw_SetDisplayMode(dd, 640, 480, 16), DD_OK);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
    CHECK(IDirectDraw_Release(dd) == 0, "round trip reference");
    HDC screen = GetDC(NULL);
    CHECK(GetDeviceCaps(screen, BITSPIXEL) == 16, "release after explicit mode return");
    ReleaseDC(NULL, screen);

    HR(DirectDrawCreate(NULL, &dd, NULL), DD_OK);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, exclusive), DD_OK);
    HR(IDirectDraw_SetDisplayMode(dd, 800, 600, 16), DD_OK);
    HR(IDirectDraw_SetDisplayMode(dd, 640, 480, 16), DD_OK);
    HR(IDirectDraw_RestoreDisplayMode(dd), DD_OK);
    HR(IDirectDraw_GetDisplayMode(dd, &mode), DD_OK);
    CHECK(mode.dwWidth == 640 && mode.dwHeight == 480 && mode.ddpfPixelFormat.dwRGBBitCount == 16 &&
          mode.ddpfPixelFormat.dwGBitMask == 0x3E0, "restore after explicit mode return");
    HR(IDirectDraw_SetDisplayMode(dd, 800, 600, 16), DD_OK);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
    HR(IDirectDraw_GetDisplayMode(dd, &mode), DD_OK);
    CHECK(mode.dwWidth == 800 && mode.dwHeight == 600, "v1 NORMAL restored the desktop early");
    watch_display = dd;
    notified_depth = 0;
    HR(IDirectDraw_RestoreDisplayMode(dd), DD_OK);
    watch_display = NULL;
    HR(IDirectDraw_GetDisplayMode(dd, &mode), DD_OK);
    CHECK(notified_depth == 8 && mode.ddpfPixelFormat.dwRGBBitCount == 8 &&
          mode.dwWidth == 640 && mode.dwHeight == 480 && hal_free(dd) == available,
          "desktop, notification or HAL heap after explicit restore");

    IDirectDraw2 *dd2 = NULL;
    HR(IDirectDraw_QueryInterface(dd, &IID_IDirectDraw2, (void **)&dd2), DD_OK);
    HR(IDirectDraw2_SetCooperativeLevel(dd2, win, exclusive), DD_OK);
    HR(IDirectDraw_SetDisplayMode(dd, 640, 480, 16), DD_OK);
    HR(IDirectDraw2_SetCooperativeLevel(dd2, win, DDSCL_NORMAL), DD_OK);
    HR(IDirectDraw_GetDisplayMode(dd, &mode), DD_OK);
    CHECK(mode.ddpfPixelFormat.dwRGBBitCount == 8, "v2 NORMAL did not restore the desktop");
    IDirectDraw2_Release(dd2);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, exclusive), DD_OK);
    HR(IDirectDraw_SetDisplayMode(dd, 640, 480, 16), DD_OK);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
    CHECK(IDirectDraw_Release(dd) == 0, "desktop return reference");
    HDC dc = GetDC(NULL);
    CHECK(GetDeviceCaps(dc, BITSPIXEL) == 8, "final release did not restore the desktop");
    ReleaseDC(NULL, dc);
    note("DirectDraw desktop return: PASS");
}

/* ChangeDisplaySettings while DirectDraw is open, then between two
 * opens in the same process. W16RECT supports RGB555 and XRGB8888 but its
 * test HAL still describes an 8-bit heap. W16DISP refuses the mode. */
static void t_gdi_change(void)
{
    halcalls_fn calls = (halcalls_fn)(void *)GetProcAddress(GetModuleHandleA("DDRAW.DLL"), "W98RW_DDHalCalls");
    IDirectDraw *dd = NULL;
    HR(DirectDrawCreate(NULL, &dd, NULL), DD_OK);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
    DWORD available = hal_free(dd);
    int rect_heap = available == 640 * 800;
    t_source_mask(dd, 0x70006);
    IDirectDrawSurface *p = mk_primary(dd, 0);
    IDirectDrawSurface *v = mk_surface(dd, 65, 32, 0, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY);
    IDirectDrawSurface *s = mk_surface(dd, 65, 32, 0, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY);
    fill(s, NULL, 0x35);
    DDCOLORKEY key = { 0x1c, 0x1c }, read = { 0x55, 0x77 };
    HR(IDirectDrawSurface_SetColorKey(v, DDCKEY_SRCBLT, &key), DD_OK);
    HR(IDirectDrawSurface_SetColorKey(s, DDCKEY_SRCBLT, &key), DD_OK);
    LONG x = -1, y = -2;
    HR(IDirectDrawSurface_GetOverlayPosition(v, &x, &y), DDERR_NOTAOVERLAYSURFACE);
    CHECK(!x && !y, "position on an offscreen");
    DWORD used = hal_free(dd);
    DEVMODEA dm = { 0 };
    dm.dmSize = sizeof dm;
    dm.dmFields = DM_BITSPERPEL;
    dm.dmBitsPerPel = 16;
    watch_display = dd;
    notified_depth = 0;
    LONG expect = rect_heap ? DISP_CHANGE_SUCCESSFUL : DISP_CHANGE_BADMODE;
    CHECK(ChangeDisplaySettingsA(&dm, CDS_TEST) == expect, "test desktop depth");
    HR(IDirectDrawSurface_IsLost(p), DD_OK);
    HR(IDirectDrawSurface_IsLost(v), DD_OK);
    CHECK(!notified_depth && hal_free(dd) == used, "CDS_TEST changed desktop");
    CHECK(ChangeDisplaySettingsA(&dm, 0) == expect, "set desktop depth");
    if (rect_heap) {
        CHECK(notified_depth == 16 && calls() == (DWORD)-1, "stale mode or HAL in WM_DISPLAYCHANGE");
        HR(IDirectDrawSurface_IsLost(p), DDERR_SURFACELOST);
        HR(IDirectDrawSurface_IsLost(v), DDERR_SURFACELOST);
        x = y = -1;
        HR(IDirectDrawSurface_GetOverlayPosition(v, &x, &y), DDERR_SURFACELOST);
        CHECK(!x && !y, "lost position");
        HR(IDirectDrawSurface_GetColorKey(v, DDCKEY_SRCBLT, &read), DDERR_SURFACELOST);
        HR(IDirectDrawSurface_GetColorKey(p, DDCKEY_DESTOVERLAY, &read), DDERR_SURFACELOST);
        CHECK(read.dwColorSpaceLowValue == 0x55 && read.dwColorSpaceHighValue == 0x77, "lost key read");
        HR(IDirectDrawSurface_SetColorKey(v, DDCKEY_SRCBLT, &read), DDERR_SURFACELOST);
        HR(IDirectDrawSurface_GetColorKey(s, DDCKEY_SRCBLT, &read), DD_OK);
        CHECK(read.dwColorSpaceLowValue == 0x1c, "system key after GDI change");
        HR(IDirectDrawSurface_Restore(p), DDERR_WRONGMODE);
        HR(IDirectDrawSurface_Restore(v), DDERR_WRONGMODE);
        HR(IDirectDrawSurface_IsLost(s), DD_OK);
        CHECK(px(s, 64, 31, 1) == 0x35, "GDI switch changed system memory");
        IDirectDraw *second = NULL;
        HR(DirectDrawCreate(NULL, &second, NULL), DD_OK);
        HR(IDirectDraw_SetCooperativeLevel(second, win, DDSCL_NORMAL), DD_OK);
        DDSURFACEDESC mode = { 0 };
        mode.dwSize = sizeof mode;
        HR(IDirectDraw_GetDisplayMode(second, &mode), DD_OK);
        CHECK(mode.ddpfPixelFormat.dwRGBBitCount == 16 && mode.lPitch == 1280 &&
              mode.ddpfPixelFormat.dwGBitMask == 0x3E0, "second object missed RGB555");
        t_source_mask(second, 0x7FFF);
        IDirectDraw_Release(second);
        dm.dmBitsPerPel = 8;
        CHECK(ChangeDisplaySettingsA(&dm, 0) == DISP_CHANGE_SUCCESSFUL && notified_depth == 8,
              "restore desktop depth");
        CHECK(hal_free(dd) == available && calls() != (DWORD)-1, "HAL heap after GDI change");
        HR(IDirectDrawSurface_Restore(p), DD_OK);
        HR(IDirectDrawSurface_Restore(v), DD_OK);
        HR(IDirectDrawSurface_GetColorKey(v, DDCKEY_SRCBLT, &read), DD_OK);
        CHECK(read.dwColorSpaceLowValue == 0x1c, "lost surface accepted a new key");
        DWORD before = calls();
        fill(v, NULL, 0x29);
        CHECK(calls() == before + 1 && px(v, 64, 31, 1) == 0x29, "HAL fill after GDI change");
    } else {
        CHECK(!notified_depth && hal_free(dd) == used, "failed change discarded the heap");
        HR(IDirectDrawSurface_IsLost(p), DD_OK);
        HR(IDirectDrawSurface_IsLost(v), DD_OK);
    }
    watch_display = NULL;
    IDirectDrawSurface_Release(p);
    IDirectDrawSurface_Release(v);
    IDirectDrawSurface_Release(s);
    CHECK(hal_free(dd) == available, "heap after desktop change");
    CHECK(IDirectDraw_Release(dd) == 0, "desktop change kept DirectDraw alive");
    if (rect_heap) {
        /* No initialized objects at either switch. Open the HEL first,
         * then require the real heap back in t_hardware_only. */
        dm.dmBitsPerPel = 16;
        CHECK(ChangeDisplaySettingsA(&dm, 0) == DISP_CHANGE_SUCCESSFUL, "16 bpp between opens");
        HR(DirectDrawCreate((GUID *)DDCREATE_EMULATIONONLY, &dd, NULL), DD_OK);
        HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
        p = mk_primary(dd, 0);
        DDSURFACEDESC desc = { 0 };
        desc.dwSize = sizeof desc;
        HR(IDirectDrawSurface_GetSurfaceDesc(p, &desc), DD_OK);
        CHECK(desc.ddpfPixelFormat.dwRGBBitCount == 16 && desc.lPitch == 1280 &&
              desc.ddpfPixelFormat.dwGBitMask == 0x3E0 && calls() == (DWORD)-1, "reopened HEL primary");
        IDirectDrawSurface_Release(p);
        dm.dmBitsPerPel = 32;
        CHECK(ChangeDisplaySettingsA(&dm, CDS_TEST) == DISP_CHANGE_SUCCESSFUL, "test 32 bpp desktop");
        HR(IDirectDraw_GetDisplayMode(dd, &desc), DD_OK);
        CHECK(desc.ddpfPixelFormat.dwRGBBitCount == 16, "CDS_TEST changed RGB555");
        CHECK(ChangeDisplaySettingsA(&dm, 0) == DISP_CHANGE_SUCCESSFUL, "set 32 bpp desktop");
        HR(IDirectDraw_GetDisplayMode(dd, &desc), DD_OK);
        CHECK(desc.ddpfPixelFormat.dwRGBBitCount == 16 && desc.lPitch == 1280,
              "emulation-only session changed its reported mode");
        t_source_mask(dd, 0x7FFF);
        p = mk_primary(dd, 0);
        HR(IDirectDrawSurface_GetSurfaceDesc(p, &desc), DD_OK);
        DDPIXELFORMAT *pf = &desc.ddpfPixelFormat;
        CHECK(pf->dwRGBBitCount == 32 && desc.lPitch == 2560 && pf->dwRBitMask == 0xFF0000 &&
              pf->dwGBitMask == 0xFF00 && pf->dwBBitMask == 0xFF && calls() == (DWORD)-1,
              "32 bpp desktop format");
        HDC dc = GetDC(NULL);
        CHECK(dc && GetDeviceCaps(dc, BITSPIXEL) == 32, "32 bpp screen DC");
        CHECK(SetPixel(dc, 639, 479, RGB(0x2B, 0xC4, 0x56)) == RGB(0x2B, 0xC4, 0x56), "32 bpp SetPixel");
        CHECK(px(p, 639, 479, 4) == 0x2BC456, "32 bpp primary last pixel");
        RECT last = { 639, 479, 640, 480 };
        fill(p, &last, 0x1177BB);
        CHECK(GetPixel(dc, 639, 479) == RGB(0x11, 0x77, 0xBB), "32 bpp GetPixel");
        ReleaseDC(NULL, dc);
        IDirectDrawSurface_Release(p);
        CHECK(IDirectDraw_Release(dd) == 0, "reopened HEL reference");
        dm.dmBitsPerPel = 8;
        CHECK(ChangeDisplaySettingsA(&dm, 0) == DISP_CHANGE_SUCCESSFUL, "8 bpp between opens");
        t_desktop_return(available);
    }
    note("GDI desktop change: PASS");
}

/* The hosted driver has no stretch callback. A video source changes
 * how SE samples the pixels, even on a copy without a colour key. */
static void t_video_samples(IDirectDrawSurface *src, IDirectDrawSurface *dst)
{
    LONG pitch;
    BYTE *p = lock(src, &pitch);
    for (int y = 0; y < 12; y++)
        for (int x = 0; x < 6; x++)
            p[y * pitch + x] = 1 + x + 16 * y;
    unlock(src);
    RECT from = { 0, 0, 3, 3 }, one = { 2, 2, 3, 3 }, four = { 2, 2, 6, 6 };
    HR(IDirectDrawSurface_Blt(dst, &one, src, &from, DDBLT_WAIT, NULL), DD_OK);
    CHECK(px(dst, 2, 2, 1) == 0x12, "video reduction to centre pixel");
    DDBLTFX fx = { 0 };
    fx.dwSize = sizeof fx;
    fx.dwAlphaSrcConstBitDepth = 8;
    fx.dwAlphaSrcConst = 128;
    fx.ddckSrcColorkey.dwColorSpaceLowValue = fx.ddckSrcColorkey.dwColorSpaceHighValue = 254;
    DWORD alpha = DDBLT_ALPHASRCCONSTOVERRIDE;
    HR(IDirectDrawSurface_Blt(dst, &one, src, &from, alpha, &fx), DD_OK);
    CHECK(px(dst, 2, 2, 1) == 0x23, "plain reduction with alpha");
    HR(IDirectDrawSurface_Blt(dst, &one, src, &from, alpha | DDBLT_KEYSRCOVERRIDE, &fx), DD_OK);
    CHECK(px(dst, 2, 2, 1) == 1, "leading edge with alpha and key");
    HR(IDirectDrawSurface_Blt(dst, &one, src, &from, DDBLT_DDFX, &fx), DD_OK);
    CHECK(px(dst, 2, 2, 1) == 1, "leading edge with empty DDFX");
    HR(IDirectDrawSurface_Blt(dst, &four, src, &from, DDBLT_WAIT, NULL), DD_OK);
    CHECK(px(dst, 3, 2, 1) == 2 && px(dst, 4, 2, 1) == 2, "video expansion 0 1 1 2");
    RECT tall = { 0, 0, 6, 12 }, wide = { 3, 2, 15, 8 };
    HR(IDirectDrawSurface_Blt(dst, &wide, src, &tall, DDBLT_WAIT, NULL), DD_OK);
    CHECK(px(dst, 3, 2, 1) == 1 && px(dst, 14, 7, 1) == 0xA6, "video rows at double width");
}

static void t_hal_alpha(HMODULE th, IDirectDrawSurface *src, IDirectDrawSurface *dst, int rect_heap)
{
    halcounts_fn alpha = (halcounts_fn)(void *)GetProcAddress(th, "W16THAL_Alpha");
    CHECK(alpha != NULL, "missing W16THAL_Alpha");
    DWORD flags = DDBLT_ALPHASRCCONSTOVERRIDE | DDBLT_ALPHADESTCONSTOVERRIDE;
    DDBLTFX fx = { 0 };
    fx.dwAlphaSrcConstBitDepth = fx.dwAlphaDestConstBitDepth = 8;
    fx.dwAlphaSrcConst = 127;
    fx.dwAlphaDestConst = 128;
    fill(dst, NULL, 0x35);
    HR(IDirectDrawSurface_Blt(dst, NULL, src, NULL, DDBLT_ALPHASRCCONSTOVERRIDE, NULL), DDERR_INVALIDPARAMS);
    HR(IDirectDrawSurface_Blt(dst, NULL, src, NULL, DDBLT_ALPHADESTCONSTOVERRIDE, NULL), DDERR_INVALIDPARAMS);
    HR(IDirectDrawSurface_Blt(dst, NULL, src, NULL, flags, &fx), DDERR_INVALIDPARAMS);
    CHECK(px(dst, 0, 0, 1) == 0x35, "invalid alpha changed destination");
    fx.dwSize = sizeof fx;
    HR(IDirectDrawSurface_Blt(dst, NULL, src, NULL, flags, &fx), DD_OK);
    DWORD got[5];
    alpha(got);
    CHECK((got[0] & flags) == flags, "missing constant alpha flags");
    CHECK(got[1] == (rect_heap ? 8 : 0) && got[2] == (rect_heap ? 127 : 0) &&
          got[3] == (rect_heap ? 8 : 0) && got[4] == (rect_heap ? 128 : 0), "HAL alpha constants");
    CHECK(fx.dwAlphaSrcConstBitDepth == 8 && fx.dwAlphaDestConstBitDepth == 8 &&
          fx.dwAlphaSrcConst == 127 && fx.dwAlphaDestConst == 128, "changed caller's alpha constants");
    HR(IDirectDrawSurface_Blt(dst, NULL, src, NULL, DDBLT_ALPHASRC, NULL), DD_OK);
    alpha(got);
    CHECK(got[0] & DDBLT_ALPHASRC, "pixel alpha did not reach the driver");
    RECT small = { 0, 0, 8, 8 };
    /* Both fixtures accept a single video destination key. Neither
     * driver can stretch it. */
    HR(IDirectDrawSurface_Blt(dst, &small, src, NULL, DDBLT_KEYDESTOVERRIDE, &fx), DDERR_NOSTRETCHHW);
}

/* HALTEST /N on wdm.img: W16AGP.DRV lists a 1 MiB nonlocal heap and
 * DDCAPS2_NONLOCALVIDMEM, the kernel's GART reserves the heap through
 * the test miniport. DirectDraw tells the driver where the heap is
 * (UpdateNonLocalHeap), places DDSCAPS_NONLOCALVIDMEM surfaces in it
 * and gives them the card's address. */
typedef DWORD (WINAPI *nonlocal_fn)(DWORD *);

static DWORD nl_free(IDirectDraw2 *dd2, DWORD *total)
{
    DDSCAPS q = { DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM };
    DWORD t = 0, f = 0;
    HR(IDirectDraw2_GetAvailableVidMem(dd2, &q, &t, &f), DD_OK);
    if (total)
        *total = t;
    return f;
}

static void t_nonlocal(IDirectDraw *dd)
{
    HMODULE th = GetModuleHandleA("W16THAL.DLL");
    nonlocal_fn told = th ? (nonlocal_fn)(void *)GetProcAddress(th, "W16THAL_NonLocal") : NULL;
    CHECK(told != NULL, "W16THAL.DLL is not loaded (W98RW_DISPLAY=W16AGP.DRV)");
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
    DDCAPS hw = { 0 }, emu = { 0 };
    hw.dwSize = emu.dwSize = sizeof hw;
    HR(IDirectDraw_GetCaps(dd, &hw, &emu), DD_OK);
    CHECK((hw.dwCaps2 & DDCAPS2_NONLOCALVIDMEM) && (hw.ddsCaps.dwCaps & DDSCAPS_NONLOCALVIDMEM),
          "no nonlocal caps: dwCaps2 %x, ddsCaps %x (is the GART on?)", (unsigned)hw.dwCaps2,
          (unsigned)hw.ddsCaps.dwCaps);
    CHECK(!(emu.dwCaps2 & DDCAPS2_NONLOCALVIDMEM), "HEL caps2 %x", (unsigned)emu.dwCaps2);

    DWORD st[5];
    DWORD heap = told(st);
    CHECK(heap == 1 && st[0] >= 1 && st[3] >= 0xE0000000u && st[4] && !st[2],
          "UpdateNonLocalHeap: heap %d, %u calls, %u bad, linear %x, device %x",
          (int)heap, (unsigned)st[0], (unsigned)st[2], (unsigned)st[3], (unsigned)st[4]);
    DWORD lin = st[3];

    IDirectDraw2 *dd2 = NULL;
    HR(IDirectDraw_QueryInterface(dd, &IID_IDirectDraw2, (void **)&dd2), DD_OK);
    DWORD total, free0 = nl_free(dd2, &total);
    CHECK(total == 0x100000 && free0 == total, "nonlocal memory %u total, %u free", (unsigned)total, (unsigned)free0);

    IDirectDrawSurface *plain = mk_surface(dd, 64, 32, 8, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM);
    IDirectDrawSurface *tex = mk_surface(dd, 64, 32, 8, DDSCAPS_TEXTURE | DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM);
    IDirectDrawSurface *local = mk_surface(dd, 64, 32, 8, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM);
    DDSURFACEDESC d = { 0 };
    d.dwSize = sizeof d;
    HR(IDirectDrawSurface_GetSurfaceDesc(plain, &d), DD_OK);
    CHECK((d.ddsCaps.dwCaps & (DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM | DDSCAPS_LOCALVIDMEM | DDSCAPS_SYSTEMMEMORY)) ==
          (DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM), "nonlocal plain caps %x", (unsigned)d.ddsCaps.dwCaps);
    HR(IDirectDrawSurface_GetSurfaceDesc(tex, &d), DD_OK);
    CHECK((d.ddsCaps.dwCaps & (DDSCAPS_TEXTURE | DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM | DDSCAPS_LOCALVIDMEM)) ==
          (DDSCAPS_TEXTURE | DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM), "nonlocal texture caps %x", (unsigned)d.ddsCaps.dwCaps);
    HR(IDirectDrawSurface_GetSurfaceDesc(local, &d), DD_OK);
    CHECK((d.ddsCaps.dwCaps & (DDSCAPS_NONLOCALVIDMEM | DDSCAPS_LOCALVIDMEM)) == DDSCAPS_LOCALVIDMEM,
          "local surface caps %x", (unsigned)d.ddsCaps.dwCaps);
    DWORD free1 = nl_free(dd2, NULL);
    CHECK(free1 <= free0 - 2 * 64 * 32 && free1 >= free0 - 4 * 4096, "nonlocal free %u after two surfaces (was %u)",
          (unsigned)free1, (unsigned)free0);

    /* the CPU writes the heap through its linear address */
    LONG pitch;
    BYTE *p = lock(plain, &pitch);
    CHECK((DWORD)p >= lin && (DWORD)p < lin + total && pitch >= 64, "nonlocal surface at %x, pitch %d",
          (unsigned)(DWORD)p, (int)pitch);
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 64; x++)
            p[y * pitch + x] = (BYTE)(x + 3 * y);
    unlock(plain);
    p = lock(plain, &pitch);
    int same = 1;
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 64; x++)
            same &= p[y * pitch + x] == (BYTE)(x + 3 * y);
    unlock(plain);
    CHECK(same, "nonlocal pattern not read back");
    BYTE *t = lock(tex, NULL);
    CHECK((DWORD)t >= lin && (DWORD)t < lin + total && t != p, "nonlocal texture at %x", (unsigned)(DWORD)t);
    unlock(tex);

    /* local to nonlocal and back */
    DDBLTFX fx = { 0 };
    fx.dwSize = sizeof fx;
    fx.dwFillColor = 0x5A;
    HR(IDirectDrawSurface_Blt(local, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx), DD_OK);
    HR(IDirectDrawSurface_Blt(tex, NULL, local, NULL, DDBLT_WAIT, NULL), DD_OK);
    CHECK(px(tex, 5, 7, 1) == 0x5A && px(tex, 63, 31, 1) == 0x5A, "local to nonlocal copy");
    HR(IDirectDrawSurface_Blt(local, NULL, plain, NULL, DDBLT_WAIT, NULL), DD_OK);
    CHECK(px(local, 5, 7, 1) == (BYTE)(5 + 21) && px(local, 63, 31, 1) == (BYTE)(63 + 93), "nonlocal to local copy");

    /* more than the heap holds */
    DDSURFACEDESC big = { 0 };
    big.dwSize = sizeof big;
    big.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    big.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY | DDSCAPS_NONLOCALVIDMEM;
    big.dwWidth = 1024;
    big.dwHeight = 1100;
    IDirectDrawSurface *none = NULL;
    HR(IDirectDraw_CreateSurface(dd, &big, &none, NULL), DDERR_OUTOFVIDEOMEMORY);
    CHECK(none == NULL, "surface returned on failure");
    big.dwHeight = 900;                 /* what is left still fits */
    HR(IDirectDraw_CreateSurface(dd, &big, &none, NULL), DD_OK);
    if (none)
        IDirectDrawSurface_Release(none);

    told(st);
    CHECK(st[1] > 0 && !st[2], "the driver saw %u nonlocal surfaces, %u bad", (unsigned)st[1], (unsigned)st[2]);
    IDirectDrawSurface_Release(plain);
    IDirectDrawSurface_Release(tex);
    IDirectDrawSurface_Release(local);
    DWORD free2 = nl_free(dd2, NULL);
    CHECK(free2 == free0, "nonlocal free %u after release, want %u", (unsigned)free2, (unsigned)free0);
    IDirectDraw2_Release(dd2);
    note("nonlocal heap at %x, card address %x", (unsigned)lin, (unsigned)st[4]);
}

static void t_hal(IDirectDraw *dd)
{
    halcalls_fn ddcalls = (halcalls_fn)(void *)GetProcAddress(GetModuleHandleA("DDRAW.DLL"), "W98RW_DDHalCalls");
    HMODULE th = GetModuleHandleA("W16THAL.DLL");
    halcounts_fn counts = th ? (halcounts_fn)(void *)GetProcAddress(th, "W16THAL_Counts") : NULL;
    int on = ddcalls && ddcalls() != (DWORD)-1;
    hal_seen = ddcalls ? on : -1;
    if (gamma_only) {
        t_gamma(dd);
        return;
    }
    if (nonlocal_only) {
        t_nonlocal(dd);
        return;
    }
    if (video_only) {
        /* The stock Windows 98 runtime has no win98rw counter. Compare
         * the public caps and pixel readback at the current depth. */
        DDCAPS hw = { 0 }, emu = { 0 };
        hw.dwSize = emu.dwSize = sizeof hw;
        HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
        HR(IDirectDraw_GetCaps(dd, &hw, &emu), DD_OK);
        note("device caps %x, video memory %u total, %u free, HEL caps %x",
             (unsigned)hw.dwCaps, (unsigned)hw.dwVidMemTotal, (unsigned)hw.dwVidMemFree, (unsigned)emu.dwCaps);
        t_hal_vram(dd, on);
        return;
    }
    for (const char *p = GetCommandLineA(); *p; p++)
        if (p[0] == '/' && (p[1] | 32) == 'm' && (!p[2] || p[2] == ' ')) {
            t_hal_return(dd, ddcalls);
            return;
        }
    if (!counts) {                      /* another driver (by hand) */
        HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
        if (ddcalls)
            note("device display driver HAL %s", on ? "active" : "inactive");
        IDirectDrawSurface *primary = mk_primary(dd, 0);
        LONG pitch;
        BYTE *fb = lock(primary, &pitch);
        unlock(primary);
        note("device primary %lx, pitch %d", (DWORD)fb, (int)pitch);
        IDirectDrawSurface_Release(primary);
        t_hal_vram(dd, on);
        if (on)
            note("device display driver handled %u calls", (unsigned)ddcalls());
        return;
    }
    CHECK(on, "the display driver's HAL is not in use");
    struct w98rw_disp display;
    BOOL (WINAPI *info)(struct w98rw_disp *) =
        (void *)GetProcAddress(GetModuleHandleA("GDI32.DLL"), "W98RW_DispInfo");
    CHECK(info && info(&display) && (display.flags & W98RW_DISP_DRIVER) && display.bpp == 8,
          "the Win16 display driver owns the 8-bit desktop");
    DDCAPS hw, emu;
    memset(&hw, 0, sizeof hw);
    memset(&emu, 0, sizeof emu);
    hw.dwSize = emu.dwSize = sizeof hw;
    HR(IDirectDraw_GetCaps(dd, &hw, &emu), DD_OK);
    int rect_heap = hw.dwVidMemTotal == 640 * 800;
    DWORD heap_bytes = rect_heap ? 640 * 800 : 512 * 1024;
    CHECK((hw.dwCaps & (DDCAPS_BLT | DDCAPS_BLTCOLORFILL | DDCAPS_CANCLIP | DDCAPS_BLTSTRETCH)) ==
          (DDCAPS_BLT | DDCAPS_BLTCOLORFILL) && (emu.dwCaps & DDCAPS_CANCLIP),
          "separate driver %x and HEL %x caps", (unsigned)hw.dwCaps, (unsigned)emu.dwCaps);
    CHECK((hw.dwCaps & DDCAPS_COLORKEY) &&
          hw.dwCKeyCaps == (rect_heap ? DDCKEYCAPS_SRCBLT | DDCKEYCAPS_DESTBLT :
                                        DDCKEYCAPS_SRCOVERLAY | DDCKEYCAPS_DESTOVERLAY) &&
          !hw.dwSSBCKeyCaps && !hw.dwSVBCKeyCaps && !hw.dwVSBCKeyCaps, "driver colour key flags");
    CHECK(!hw.dwFXCaps && !hw.dwPalCaps, "HEL flags in driver result");
    CHECK(hw.dwZBufferBitDepths == (rect_heap ? 0 : DDBD_16) && emu.dwZBufferBitDepths == DDBD_16 &&
          !!(hw.ddsCaps.dwCaps & DDSCAPS_ZBUFFER) == !rect_heap, "driver and software depth masks");
    CHECK(!hw.dwSSBFXCaps && !hw.dwSVBFXCaps && !hw.dwVSBFXCaps, "HEL effects in driver result");
    CHECK(!!(hw.dwCaps & DDCAPS_ALPHA) == rect_heap &&
          hw.dwAlphaBltConstBitDepths == (rect_heap ? DDBD_8 : 0) && !emu.dwAlphaBltConstBitDepths,
          "HAL constant alpha caps");
    check_hel_stretch(&emu);
    CHECK(hw.dwVidMemTotal == heap_bytes && hw.dwVidMemFree == heap_bytes &&
          !emu.dwVidMemTotal && !emu.dwVidMemFree, "driver heap %u/%u, HEL %u/%u",
          (unsigned)hw.dwVidMemFree, (unsigned)hw.dwVidMemTotal, (unsigned)emu.dwVidMemFree, (unsigned)emu.dwVidMemTotal);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);

    t_hel_palettes(dd);
    t_system_pitch(dd);
    IDirectDrawSurface *a = mk_surface(dd, 64, 32, 8, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY);
    IDirectDrawSurface *b = mk_surface(dd, 64, 32, 8, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY);
    IDirectDrawSurface *m = mk_surface(dd, 64, 32, 8, DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY);
    CHECK(!(hw.dwCaps2 & DDCAPS2_PRIMARYGAMMA), "unexpected primary gamma");
    CHECK((hw.dwCaps2 & DDCAPS2_CERTIFIED) && (emu.dwCaps2 & DDCAPS2_CERTIFIED),
          "HAL and HEL certification");
    CHECK((hw.dwCaps2 & DDCAPS2_CANRENDERWINDOWED) && emu.dwCaps2 == DDCAPS2_CERTIFIED,
          "HAL and HEL dwCaps2 %x/%x", (unsigned)hw.dwCaps2, (unsigned)emu.dwCaps2);
    IDirectDraw7 *dd7 = NULL;
    DDDEVICEIDENTIFIER2 id = { 0 };
    HR(IDirectDraw_QueryInterface(dd, &IID_IDirectDraw7, (void **)&dd7), DD_OK);
    HR(IDirectDraw7_GetDeviceIdentifier(dd7, &id, 0), DD_OK);
    CHECK(id.dwWHQLLevel == 1, "DD7 certification level");
    IDirectDraw7_Release(dd7);
    t_no_gamma(a);
    IDirectDrawSurface *p = mk_primary(dd, 0);
    t_no_gamma(p);
    IDirectDrawSurface_Release(p);
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    HR(IDirectDrawSurface_GetSurfaceDesc(a, &d), DD_OK);
    CHECK(d.ddsCaps.dwCaps & DDSCAPS_VIDEOMEMORY, "surface caps %x", (unsigned)d.ddsCaps.dwCaps);
    hw.dwSize = sizeof hw;
    HR(IDirectDraw_GetCaps(dd, &hw, NULL), DD_OK);
    CHECK(d.lPitch == (rect_heap ? 640 : 64) && hw.dwVidMemTotal == heap_bytes &&
          hw.dwVidMemFree == heap_bytes - 2 * d.lPitch * 32,
          "pitch %d, %u bytes of video memory free", (int)d.lPitch, (unsigned)hw.dwVidMemFree);
    IDirectDraw2 *dd2 = NULL;
    HR(IDirectDraw_QueryInterface(dd, &IID_IDirectDraw2, (void **)&dd2), DD_OK);
    DDSCAPS offscreen = { DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY };
    DWORD total = 0, avail = 0;
    HR(IDirectDraw2_GetAvailableVidMem(dd2, &offscreen, &total, &avail), DD_OK);
    CHECK(total == heap_bytes && avail == hw.dwVidMemFree, "DD2 heap %u/%u", (unsigned)avail, (unsigned)total);
    t_memory_location(dd2, heap_bytes, avail);
    IDirectDraw2_Release(dd2);

    DWORD c0[5], c[5], n0 = ddcalls();
    counts(c0);
    RECT r = { 8, 4, 40, 20 };
    fill(a, NULL, 0x11);
    fill(a, &r, 0x5A);
    counts(c);
    CHECK(c[0] == c0[0] + 2 && ddcalls() == n0 + 2, "fills by the driver: %u, HAL calls %u", (unsigned)(c[0] - c0[0]),
          (unsigned)(ddcalls() - n0));
    CHECK(c[2] == c0[2], "Lock before the check");
    HR(IDirectDrawSurface_Lock(a, NULL, &d, DDLOCK_DONOTWAIT, NULL), DDERR_WASSTILLDRAWING);
    counts(c);
    CHECK(c[2] == c0[2] + 1, "DDLOCK_DONOTWAIT retried");
    CHECK(px(a, 8, 4, 1) == 0x5A && px(a, 39, 19, 1) == 0x5A && px(a, 7, 4, 1) == 0x11 && px(a, 40, 19, 1) == 0x11 &&
          px(a, 63, 31, 1) == 0x11, "fill: %x %x %x", (unsigned)px(a, 8, 4, 1), (unsigned)px(a, 7, 4, 1),
          (unsigned)px(a, 40, 19, 1));
    counts(c);
    CHECK(c[2] > c0[2], "Lock of video memory does not reach the driver");

    /* a copy between video memory surfaces, then a part onto itself */
    HR(IDirectDrawSurface_Blt(b, NULL, a, NULL, DDBLT_WAIT, NULL), DD_OK);
    RECT s1 = { 0, 0, 32, 16 }, d1 = { 16, 8, 48, 24 };
    HR(IDirectDrawSurface_Blt(b, &d1, b, &s1, DDBLT_WAIT, NULL), DD_OK);
    counts(c);
    CHECK(c[1] == c0[1] + 2, "copies by the driver: %u", (unsigned)(c[1] - c0[1]));
    CHECK(px(b, 8, 4, 1) == 0x5A && px(b, 7, 4, 1) == 0x11 && px(b, 16, 8, 1) == 0x11 && px(b, 24, 12, 1) == 0x5A &&
          px(b, 47, 23, 1) == 0x5A && px(b, 48, 23, 1) == 0x11, "copy: %x %x %x", (unsigned)px(b, 16, 8, 1),
          (unsigned)px(b, 24, 12, 1), (unsigned)px(b, 47, 23, 1));

    /* System memory always uses the HEL. Only W16RECT takes colour
     * keys, and its Blt callback requires an explicit key in bltFX. */
    DWORD before = ddcalls();
    halbusy_fn busy = (halbusy_fn)(void *)GetProcAddress(th, "W16THAL_SetBusy");
    CHECK(busy != NULL, "missing W16THAL_SetBusy");
    counts(c0);
    busy(2);
    fill(m, NULL, 0x22);
    counts(c);
    CHECK(c[4] == c0[4], "status poll on system memory");
    HR(IDirectDrawSurface_Blt(a, NULL, m, NULL, DDBLT_WAIT, NULL), DD_OK);
    counts(c);
    CHECK(c[4] == c0[4] + 3, "completion polls on video destination: %u", (unsigned)(c[4] - c0[4]));
    busy(1);
    HR(IDirectDrawSurface_Blt(m, NULL, b, NULL, DDBLT_ASYNC, NULL), DD_OK);
    counts(c);
    CHECK(c[4] == c0[4] + 5 && px(m, 8, 4, 1) == 0x5A, "software read of busy video source");
    fill(m, NULL, 0x22);
    CHECK(ddcalls() == before, "HAL called for a system memory blit");
    DDCOLORKEY k = { 0x5A, 0x5A };
    CHECK(emu.dwCKeyCaps == DDCKEYCAPS_SRCBLT && emu.dwSSBCKeyCaps == emu.dwCKeyCaps &&
          emu.dwSVBCKeyCaps == emu.dwCKeyCaps && emu.dwVSBCKeyCaps == emu.dwCKeyCaps, "hosted HEL colour keys");
    HR(IDirectDrawSurface_SetColorKey(m, DDCKEY_DESTBLT, &k), DDERR_NOCOLORKEYHW);
    DDBLTFX missing = { 0 };
    missing.dwSize = sizeof missing;
    missing.ddckDestColorkey = k;
    HR(IDirectDrawSurface_Blt(a, NULL, m, NULL, DDBLT_KEYSRC | DDBLT_KEYDESTOVERRIDE, &missing), DDERR_NOCOLORKEYHW);
    HR(IDirectDrawSurface_Blt(a, NULL, m, NULL, DDBLT_KEYSRC | DDBLT_KEYDEST, NULL), DDERR_INVALIDPARAMS);
    CHECK(ddcalls() == before && px(a, 0, 0, 1) == 0x22, "mixed-memory invalid keys");
    HR(IDirectDrawSurface_SetColorKey(b, DDCKEY_SRCBLT, &k), DD_OK);
    HR(IDirectDrawSurface_Blt(a, NULL, b, NULL, DDBLT_WAIT | DDBLT_KEYSRC, NULL), DD_OK);
    CHECK(ddcalls() == before + rect_heap, "HAL calls for keyed Blt: %u", (unsigned)(ddcalls() - before));
    CHECK(px(a, 0, 0, 1) == 0x11 && px(a, 24, 12, 1) == 0x22, "source key: %x %x", (unsigned)px(a, 0, 0, 1),
          (unsigned)px(a, 24, 12, 1));
    fill(a, NULL, 0x33);
    before = ddcalls();
    HR(IDirectDrawSurface_BltFast(a, 0, 0, b, NULL, DDBLTFAST_WAIT | DDBLTFAST_SRCCOLORKEY), DD_OK);
    CHECK(ddcalls() == before + rect_heap, "HAL calls for keyed BltFast");
    CHECK(px(a, 0, 0, 1) == 0x11 && px(a, 24, 12, 1) == 0x33, "BltFast source key");
    DDBLTFX override = { 0 };
    override.dwSize = sizeof override;
    override.ddckSrcColorkey.dwColorSpaceLowValue = override.ddckSrcColorkey.dwColorSpaceHighValue = 0x11;
    fill(a, NULL, 0x44);
    before = ddcalls();
    HR(IDirectDrawSurface_Blt(a, NULL, b, NULL, DDBLT_WAIT | DDBLT_KEYSRCOVERRIDE, &override), DD_OK);
    CHECK(ddcalls() == before + rect_heap, "HAL calls for overridden key");
    CHECK(px(a, 0, 0, 1) == 0x44 && px(a, 24, 12, 1) == 0x5A, "Blt override");
    HR(IDirectDrawSurface_GetColorKey(b, DDCKEY_SRCBLT, &k), DD_OK);
    CHECK(k.dwColorSpaceLowValue == 0x5A, "override changed surface key");
    /* A stored destination key on the hosted HAL goes through two
     * different paths on SE. The HEL always uses the destination. */
    k.dwColorSpaceLowValue = k.dwColorSpaceHighValue = 0x44;
    HR(IDirectDrawSurface_SetColorKey(a, DDCKEY_DESTBLT, &k), DD_OK);
    before = ddcalls();
    HR(IDirectDrawSurface_BltFast(a, 0, 0, m, NULL, DDBLTFAST_DESTCOLORKEY), DDERR_NOCOLORKEYHW);
    HR(IDirectDrawSurface_Blt(a, NULL, m, NULL, DDBLT_KEYDEST, NULL), DDERR_NOCOLORKEYHW);
    HR(IDirectDrawSurface_Blt(a, NULL, b, NULL, DDBLT_WAIT | DDBLT_KEYDEST, NULL), DD_OK);
    CHECK(px(a, 0, 0, 1) == (rect_heap ? 0x44 : 0x11), "Blt destination key");
    HR(IDirectDrawSurface_BltFast(a, 0, 0, b, NULL, DDBLTFAST_DESTCOLORKEY), DD_OK);
    CHECK(px(a, 0, 0, 1) == 0x11, "BltFast destination key");
    HR(IDirectDrawSurface_Blt(a, NULL, b, NULL, DDBLT_WAIT | DDBLT_KEYDEST | DDBLT_KEYSRC, NULL), DD_OK);
    CHECK(ddcalls() == before + 3 * rect_heap && px(a, 24, 12, 1) == 0x5A, "HAL calls for destination keys");
    k.dwColorSpaceLowValue = k.dwColorSpaceHighValue = 0x33;
    HR(IDirectDrawSurface_SetColorKey(b, DDCKEY_DESTBLT, &k), DD_OK);
    HR(IDirectDrawSurface_SetColorKey(b, DDCKEY_DESTBLT, NULL), DD_OK);
    fill(a, NULL, 0x33);
    HR(IDirectDrawSurface_Blt(a, NULL, b, NULL, DDBLT_KEYDEST, NULL), DD_OK);
    CHECK(px(a, 0, 0, 1) == (rect_heap ? 0x11 : 0x33), "last destination key on source");
    fill(a, NULL, 0x33);
    before = ddcalls();
    DWORD both = DDBLTFAST_SRCCOLORKEY | DDBLTFAST_DESTCOLORKEY;
    HR(IDirectDrawSurface_BltFast(a, 0, 0, b, NULL, both), DDERR_UNSUPPORTED);
    CHECK(ddcalls() == before && px(a, 24, 12, 1) == 0x33, "rejected BltFast changed video surface");
    t_video_samples(a, m);
    t_hal_alpha(th, a, b, rect_heap);

    /* vertical blank and blit status */
    counts(c0);
    HR(IDirectDraw_WaitForVerticalBlank(dd, DDWAITVB_BLOCKBEGIN, NULL), DD_OK);
    HR(IDirectDrawSurface_GetBltStatus(a, DDGBS_CANBLT), DD_OK);
    HR(IDirectDrawSurface_GetBltStatus(m, DDGBS_ISBLTDONE), DD_OK);
    counts(c);
    CHECK(c[3] == c0[3] + 1 && c[4] == c0[4] + 1, "WaitForVerticalBlank %u, GetBltStatus %u",
          (unsigned)(c[3] - c0[3]), (unsigned)(c[4] - c0[4]));
    note("HAL of the display driver: %u calls", (unsigned)ddcalls());
    t_hal_vram(dd, on);
    IDirectDrawSurface_Release(m);
    IDirectDrawSurface_Release(b);
    IDirectDrawSurface_Release(a);
    counts(c0);
    t_depth(dd, !rect_heap);
    counts(c);
    CHECK(c[0] == c0[0] + !rect_heap, "depth fills by the driver");
    t_alpha_surfaces(dd, !rect_heap, 0);
    HR(IDirectDraw_GetCaps(dd, &hw, NULL), DD_OK);
    CHECK(hw.dwVidMemFree == heap_bytes, "video memory after release: %u", (unsigned)hw.dwVidMemFree);
    if (rect_heap) {
        t_hal_return(dd, ddcalls);
        note("rectangular heap: PASS");
    } else {
        t_hal_alloc(dd, th);
        t_hal_overlay(dd);
        t_hal_primary(dd, th);
    }
}

#endif

/* ------------------------------------------------------------------- main */

static int got_activateapp = -1;
static IDirectDrawSurface *app_primary;
static HRESULT app_restore = 1;
static LPARAM display_change;           /* the last WM_DISPLAYCHANGE's size */
static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_DISPLAYCHANGE && h == win) {
        display_change = lp;
        if (watch_display) {
            DDSURFACEDESC mode = { 0 };
            mode.dwSize = sizeof mode;
            if (IDirectDraw_GetDisplayMode(watch_display, &mode) == DD_OK)
                notified_depth = mode.ddpfPixelFormat.dwRGBBitCount;
        }
    }
    if (m == WM_ACTIVATEAPP && h == win) {
        got_activateapp = (int)wp;
        /* as games do: restore the surfaces when the program comes back;
         * the mode must be back already */
        if (wp && app_primary)
            app_restore = IDirectDrawSurface_Restore(app_primary);
    }
    return DefWindowProcA(h, m, wp, lp);
}

/* Alt+Tab out of full screen and back, with another thread's window taking
 * the focus: WM_ACTIVATEAPP, the desktop's mode while away, lost surfaces,
 * TestCooperativeLevel, the window minimized; then the program's mode
 * again, Restore in WM_ACTIVATEAPP, the primary drawable */
static HWND other;
static DWORD WINAPI other_thread(LPVOID ev)
{
    other = CreateWindowExA(0, "dxtest", "other", WS_OVERLAPPEDWINDOW, 60, 60, 200, 120,
                            NULL, NULL, GetModuleHandleA(NULL), NULL);
    ShowWindow(other, SW_SHOWNOACTIVATE);
    SetEvent((HANDLE)ev);
    MSG m;
    while (GetMessageA(&m, NULL, 0, 0))
        DispatchMessageA(&m);
    DestroyWindow(other);
    return 0;
}

static void t_alttab(IDirectDraw *dd, DWORD desk_w, DWORD desk_bpp)
{
    IDirectDrawSurface *p = mk_primary(dd, 0);
    IDirectDraw4 *dd4 = NULL;
    HR(IDirectDraw_QueryInterface(dd, &IID_IDirectDraw4, (void **)&dd4), DD_OK);
    HR(IDirectDraw4_TestCooperativeLevel(dd4), DD_OK);
    HANDLE ev = CreateEventA(NULL, FALSE, FALSE, NULL);
    DWORD tid;
    HANDLE t = CreateThread(NULL, 0, other_thread, ev, 0, &tid);
    CHECK(t && WaitForSingleObject(ev, 5000) == WAIT_OBJECT_0 && other, "the other thread's window");
    pump();
    got_activateapp = -1;
    SetForegroundWindow(other);         /* what Alt+Tab does */
    pump();
    CHECK(got_activateapp == 0, "WM_ACTIVATEAPP(FALSE) when another program is activated: %d", got_activateapp);
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    HR(IDirectDraw_GetDisplayMode(dd, &d), DD_OK);
    CHECK(d.dwWidth == desk_w && d.ddpfPixelFormat.dwRGBBitCount == desk_bpp, "the desktop's mode while away: %ux%u",
          (unsigned)d.dwWidth, (unsigned)d.ddpfPixelFormat.dwRGBBitCount);
    HR(IDirectDrawSurface_IsLost(p), DDERR_SURFACELOST);
    HR(IDirectDraw4_TestCooperativeLevel(dd4), DDERR_NOEXCLUSIVEMODE);
    CHECK(IsIconic(win), "the full-screen window is minimized while away");
    app_primary = p;
    app_restore = 1;
    got_activateapp = -1;
    ShowWindow(win, SW_RESTORE);        /* the taskbar button, or Alt+Tab back */
    SetForegroundWindow(win);
    pump();
    CHECK(got_activateapp == 1, "WM_ACTIVATEAPP(TRUE) when it comes back: %d", got_activateapp);
    CHECK(app_restore == DD_OK, "Restore in WM_ACTIVATEAPP: %x", (unsigned)app_restore);
    app_primary = NULL;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    HR(IDirectDraw_GetDisplayMode(dd, &d), DD_OK);
    CHECK(d.dwWidth == 640 && d.ddpfPixelFormat.dwRGBBitCount == 16, "the program's mode again: %ux%u",
          (unsigned)d.dwWidth, (unsigned)d.ddpfPixelFormat.dwRGBBitCount);
    HR(IDirectDraw4_TestCooperativeLevel(dd4), DD_OK);
    HR(IDirectDrawSurface_IsLost(p), DD_OK);
    DDBLTFX fx;
    memset(&fx, 0, sizeof fx);
    fx.dwSize = sizeof fx;
    fx.dwFillColor = 0x1F;
    HR(IDirectDrawSurface_Blt(p, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx), DD_OK);
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    HR(IDirectDrawSurface_Lock(p, NULL, &d, DDLOCK_WAIT, NULL), DD_OK);
    CHECK(*(WORD *)d.lpSurface == 0x1F, "the primary after coming back: %x", *(WORD *)d.lpSurface);
    IDirectDrawSurface_Unlock(p, NULL);
    PostThreadMessageA(tid, WM_QUIT, 0, 0);
    WaitForSingleObject(t, 5000);
    CloseHandle(t);
    CloseHandle(ev);
    IDirectDraw4_Release(dd4);
    IDirectDrawSurface_Release(p);
    note("Alt+Tab checks done");
}

void __stdcall start(void)
{
    on_w98rw = GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_Yield") != NULL;
    const char *cmd = GetCommandLineA();
    int window_only = 0;
    for (const char *p = cmd; *p; p++) {
#ifdef DXTEST_HAL
        if ((p == cmd || p[-1] == ' ') && p[0] == '/' && (p[1] | 32) == 'v' && (!p[2] || p[2] == ' '))
            video_only = 1;
        if ((p == cmd || p[-1] == ' ') && p[0] == '/' && (p[1] | 32) == 'g' && (!p[2] || p[2] == ' '))
            gamma_only = 1;
        if ((p == cmd || p[-1] == ' ') && p[0] == '/' && (p[1] | 32) == 'n' && (!p[2] || p[2] == ' '))
            nonlocal_only = 1;
#endif
        if (p[0] == '/' && (p[1] == 'T' || p[1] == 't'))
            test_mode = 1;
        if ((p == cmd || p[-1] == ' ') && p[0] == '/' && (p[1] == 'W' || p[1] == 'w') && (!p[2] || p[2] == ' '))
            window_only = 1;
    }
    if (!on_w98rw)
        logf = CreateFileA(PROG ".LOG", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "dxtest";
    wc.hbrBackground = GetStockObject(WHITE_BRUSH);
    RegisterClassA(&wc);
    win = CreateWindowExA(0, "dxtest", "DXTEST", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 40, 200, 150,
                          NULL, NULL, wc.hInstance, NULL);
    CHECK(win != NULL, "CreateWindow");
    pump();

    IDirectDraw *dd = NULL;
#ifdef DXTEST_HAL
    {
        /* Before t_hal's object: an initialized object fixes the
         * creation mode of the others. */
        if (gamma_only)
            t_gamma_caps(1, 1);
        HR(DirectDrawCreate(NULL, &dd, NULL), DD_OK);
        t_hal(dd);
        CHECK(IDirectDraw_Release(dd) == 0, "DirectDraw object still referenced");
        if (hal_seen > 0 && GetModuleHandleA("W16THAL.DLL") && !gamma_only && !video_only && !nonlocal_only) {
            t_gdi_change();
            t_emulation();
            t_hardware_only();
        }
        DestroyWindow(win);
        const char *what = hal_seen < 0 ? "DirectDraw" :
                           hal_seen ? "HAL of the display driver" : "no HAL of the display driver";
        note("%s, %d checks: PASS", gamma_only ? "primary gamma" : video_only ? "offscreen video memory" :
             nonlocal_only ? "nonlocal video memory" : what, check_no);
        finish(0);
    }
#endif
    if (test_mode && window_only) {
        /* The built-in desktop applies a ramp only at 8 bpp. */
        HDC sdc = GetDC(NULL);
        int bpp = GetDeviceCaps(sdc, BITSPIXEL);
        ReleaseDC(NULL, sdc);
        t_gamma_caps(0, bpp == 8);
        HR(DirectDrawCreate(NULL, &dd, NULL), DD_OK);
        HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
        int depth = t_windowed(dd);
        CHECK(IDirectDraw_Release(dd) == 0, "windowed DirectDraw still referenced");
        DestroyWindow(win);
        if (!first_fail)
            note("windowed %d bpp: PASS", depth);
        finish(first_fail);
    }
    if (on_w98rw)
        t_emulation();
    t_objects();
    HR(DirectDrawCreate(NULL, &dd, NULL), DD_OK);
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    HR(IDirectDraw_GetDisplayMode(dd, &d), DD_OK);
    DWORD desk_w = d.dwWidth, desk_h = d.dwHeight, desk_bpp = d.ddpfPixelFormat.dwRGBBitCount;
    note("desktop %ux%ux%u", (unsigned)desk_w, (unsigned)desk_h, (unsigned)desk_bpp);
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS;
    d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    IDirectDrawSurface *s = NULL;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_NOCOOPERATIVELEVELSET);
    IDirectDraw4 *dd4 = NULL;
    if (SUCCEEDED(IDirectDraw_QueryInterface(dd, &IID_IDirectDraw4, (void **)&dd4))) {
        DDDEVICEIDENTIFIER id;
        memset(&id, 0, sizeof id);
        HR(IDirectDraw4_GetDeviceIdentifier(dd4, &id, 0), DD_OK);
        note("device %s", id.szDescription);
        IDirectDraw4_Release(dd4);
    }
    t_modes(dd);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL | DDSCL_FULLSCREEN), DD_OK);     /* as on Windows 98 */
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL | DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN), DD_OK);   /* exclusive */
    HR(IDirectDraw_SetCooperativeLevel(dd, NULL, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN), DDERR_INVALIDPARAMS);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
    t_hel_palettes(dd);
    d.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX;
    d.dwBackBufferCount = 1;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_NOEXCLUSIVEMODE);
    d.dwFlags = DDSD_BACKBUFFERCOUNT;   /* the caps count without DDSD_CAPS (MechWarrior 2) */
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_NOEXCLUSIVEMODE);
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH;
    d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    d.dwWidth = 100;
    HR(IDirectDraw_CreateSurface(dd, &d, &s, NULL), DDERR_INVALIDPARAMS);
    t_system_pitch(dd);
    t_blits8(dd, DDSCAPS_SYSTEMMEMORY);
    t_blits8(dd, DDSCAPS_VIDEOMEMORY);
    if (on_w98rw) {
        t_missing_keys(dd);
        t_sprite(dd, 1);
        t_sprite(dd, 2);
        t_sprite(dd, 4);
        t_stretch_samples(dd, 1);
        t_stretch_samples(dd, 2);
        t_stretch_samples(dd, 4);
        t_clip_list(dd);
        t_double(dd, 1);
        t_double(dd, 2);
    }
    t_windowed(dd);
    note("windowed checks done");

    /* full screen */
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN), DD_OK);
    IDirectDrawSurface *old = mk_primary(dd, 0);
    display_change = 0;
    HR(IDirectDraw_SetDisplayMode(dd, 640, 480, 16), DD_OK);
    if (desk_w != 640 || desk_h != 480 || desk_bpp != 16) {
        /* sent to the calling thread's windows before SetDisplayMode
         * returns, as on Windows 98 (Age of Wonders leaves full screen on
         * one that comes later) */
        CHECK(display_change == MAKELPARAM(640, 480), "WM_DISPLAYCHANGE during SetDisplayMode: %x",
              (unsigned)display_change);
        HR(IDirectDrawSurface_IsLost(old), DDERR_SURFACELOST);
        HR(IDirectDrawSurface_Restore(old), DDERR_WRONGMODE);
    }
    IDirectDrawSurface_Release(old);
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    HR(IDirectDraw_GetDisplayMode(dd, &d), DD_OK);
    CHECK(d.dwWidth == 640 && d.ddpfPixelFormat.dwRGBBitCount == 16, "display mode %ux%ux%u", (unsigned)d.dwWidth,
          (unsigned)d.dwHeight, (unsigned)d.ddpfPixelFormat.dwRGBBitCount);
    {   /* GDI draws in DirectDraw's mode, as on Windows 98 (Half-Life's menu) */
        HDC sdc = GetDC(NULL);
        CHECK(GetDeviceCaps(sdc, BITSPIXEL) == 16 && GetDeviceCaps(sdc, HORZRES) == 640, "GDI in the mode: %d bits",
              GetDeviceCaps(sdc, BITSPIXEL));
        ReleaseDC(NULL, sdc);
    }
    note("640x480x16: masks %x %x %x", (unsigned)d.ddpfPixelFormat.dwRBitMask, (unsigned)d.ddpfPixelFormat.dwGBitMask,
         (unsigned)d.ddpfPixelFormat.dwBBitMask);
    t_flip(dd, 1);
    t_flip(dd, 2);
    t_flip_gdi(dd);
    t_vram(dd, 2);
    t_alttab(dd, desk_w, desk_bpp);
    if (has_640_16) {
        t_primary2(dd);
        t_speed(dd, 640, 480, 16);
        t_vram16(dd);
    }
    if (!test_mode)
        demo(dd);

    HR(IDirectDraw_SetDisplayMode(dd, 320, 200, 8), DD_OK);
    CHECK(GetSystemMetrics(SM_CXSCREEN) == 320, "screen width %d in 320x200", GetSystemMetrics(SM_CXSCREEN));
    t_palette(dd);

    if (has_800_32 || has_640_32) {
        int w = has_800_32 ? 800 : 640, h = has_800_32 ? 600 : 480;
        HR(IDirectDraw_SetDisplayMode(dd, (DWORD)w, (DWORD)h, 32), DD_OK);
        t_32(dd);
        t_vram(dd, 4);
        t_flip(dd, 1);
        t_speed(dd, w, h, 32);
    }
    if (has_640_24)
        t_24(dd);
    HR(IDirectDraw_SetDisplayMode(dd, 640, 480, 8), DD_OK);
    t_vram(dd, 1);
    t_vram_heap(dd);
    t_speed(dd, 640, 480, 8);
    t_modex(dd);

    HR(IDirectDraw_RestoreDisplayMode(dd), DD_OK);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    HR(IDirectDraw_GetDisplayMode(dd, &d), DD_OK);
    CHECK(d.ddpfPixelFormat.dwRGBBitCount == desk_bpp && d.dwWidth == desk_w && d.dwHeight == desk_h,
          "desktop is back at %ux%ux%u", (unsigned)d.dwWidth, (unsigned)d.dwHeight,
          (unsigned)d.ddpfPixelFormat.dwRGBBitCount);
    CHECK(IDirectDraw_Release(dd) == 0, "DirectDraw object still referenced");
    /* GDI draws on the screen again */
    pump();
    HDC wdc = GetDC(win);
    SetPixel(wdc, 3, 3, RGB(255, 0, 0));
    COLORREF c = GetPixel(wdc, 3, 3);
    ReleaseDC(win, wdc);
    CHECK(c == RGB(255, 0, 0), "GDI after DirectDraw: %x", (unsigned)c);
    CHECK(GetSystemMetrics(SM_CXSCREEN) == (int)d.dwWidth, "screen width %d after", GetSystemMetrics(SM_CXSCREEN));
    DestroyWindow(win);
    note("%d checks", check_no);
    char cpu[16], hal[16], acc[16];
    DWORD n = GetEnvironmentVariableA("W98RW_DDCPU", cpu, sizeof cpu);
    DWORD nh = GetEnvironmentVariableA("W98RW_DDHAL", hal, sizeof hal);
    DWORD na = GetEnvironmentVariableA("W98RW_ACCEL", acc, sizeof acc);
    if (n && n < sizeof cpu)
        note("blitters forced by W98RW_DDCPU=%s: PASS", cpu);
    else if (nh && nh < sizeof hal)
        note("chip driver set by W98RW_DDHAL=%s: PASS", hal);
    else if (na && na < sizeof acc)
        note("accelerator set by W98RW_ACCEL=%s: PASS", acc);
    else
        note(first_fail ? "%d differences" : "PASS", fails);
    finish(first_fail);
}
