/* OVLTEST.EXE - DirectDraw overlays for win98rw's DDRAW.DLL (stage DX-5):
 * caps and FourCC codes, creating YUY2 and UYVY overlay surfaces (and the
 * formats and caps that are refused), UpdateOverlay with destination
 * colour keys (the primary's, or DDOVER_KEYDESTOVERRIDE), stretching,
 * SetOverlayPosition and GetOverlayPosition, flipping an overlay chain,
 * hiding, one visible overlay at a time.
 *
 * With W98RW_DDOVERLAY=soft DirectDraw draws overlays into the primary
 * with the CPU, so the test also reads back what the overlay put on the
 * screen there. Without overlays (the HEL) it checks that creating one
 * gives DDERR_NOOVERLAYHW. Imports only DDRAW, USER32, GDI32 and KERNEL32;
 * on Windows 98 it writes OVLTEST.LOG. Without /T it also shows an overlay
 * for a few seconds, moving over the screen (red and white halves through a
 * magenta key, a black frame around it), to look at on the laptops.
 * The exit code is the failed check, 0 = pass.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <ddraw.h>

void *memset(void *d, int c, size_t n) { char *p = d; while (n--) *p++ = (char)c; return d; }
void *memcpy(void *d, const void *s, size_t n) { char *p = d; const char *q = s; while (n--) *p++ = *q++; return d; }

#define YUY2 MAKEFOURCC('Y', 'U', 'Y', '2')
#define UYVY MAKEFOURCC('U', 'Y', 'V', 'Y')

static int on_w98rw, soft, test_mode, has_uyvy;
static DDCAPS caps;
static HANDLE logf = INVALID_HANDLE_VALUE;
static HWND win;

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

static void note(const char *fmt, ...)
{
    char b[256];
    va_list ap;
    va_start(ap, fmt);
    lstrcpyA(b, "OVLTEST: ");
    wvsprintfA(b + 9, fmt, ap);
    va_end(ap);
    lstrcatA(b, "\r\n");
    out(b);
}

static void finish(int code)
{
    if (logf != INVALID_HANDLE_VALUE)
        CloseHandle(logf);
    ExitProcess((UINT)code);
}

static int check_no;
#define CHECK(cond, ...) do { check_no++; if (!(cond)) fail_at(check_no, __LINE__, __VA_ARGS__); } while (0)
#define HR(call, want) do { HRESULT hr_ = (call); check_no++; if (hr_ != (want)) fail_at(check_no, __LINE__, "%s returned %x, want %x", #call, (unsigned)hr_, (unsigned)(want)); } while (0)

static void fail_at(int n, int line, const char *fmt, ...)
{
    char b[200];
    va_list ap;
    va_start(ap, fmt);
    wvsprintfA(b, fmt, ap);
    va_end(ap);
    note("FAIL %d (line %d): %s", n, line, b);
    finish(n);
}

static void pump(void)
{
    MSG m;
    for (int i = 0; i < 200 && PeekMessageA(&m, NULL, 0, 0, PM_REMOVE); i++)
        DispatchMessageA(&m);
}

static void desc_init(DDSURFACEDESC *d)
{
    memset(d, 0, sizeof *d);
    d->dwSize = sizeof *d;
}

/* an overlay surface, w x h of FourCC fcc, with backs back buffers */
static HRESULT mk_overlay(IDirectDraw *dd, int w, int h, DWORD fcc, DWORD caps, int backs, IDirectDrawSurface **s)
{
    DDSURFACEDESC d;
    desc_init(&d);
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT | (backs ? DDSD_BACKBUFFERCOUNT : 0);
    d.ddsCaps.dwCaps = caps | (backs ? DDSCAPS_FLIP | DDSCAPS_COMPLEX : 0);
    d.dwWidth = (DWORD)w;
    d.dwHeight = (DWORD)h;
    d.dwBackBufferCount = (DWORD)backs;
    d.ddpfPixelFormat.dwSize = sizeof d.ddpfPixelFormat;
    if (fcc) {
        d.ddpfPixelFormat.dwFlags = DDPF_FOURCC;
        d.ddpfPixelFormat.dwFourCC = fcc;
    } else {
        d.ddpfPixelFormat.dwFlags = DDPF_RGB;
        d.ddpfPixelFormat.dwRGBBitCount = 16;
        d.ddpfPixelFormat.dwRBitMask = 0xF800;
        d.ddpfPixelFormat.dwGBitMask = 0x7E0;
        d.ddpfPixelFormat.dwBBitMask = 0x1F;
    }
    *s = NULL;
    return IDirectDraw_CreateSurface(dd, &d, s, NULL);
}

static BYTE *lock(IDirectDrawSurface *s, LONG *pitch)
{
    DDSURFACEDESC d;
    desc_init(&d);
    HR(IDirectDrawSurface_Lock(s, NULL, &d, DDLOCK_WAIT, NULL), DD_OK);
    *pitch = d.lPitch;
    return d.lpSurface;
}

/* a 4:2:2 surface: the left half one colour, the right half another */
struct yuv { BYTE y, u, v; };
static const struct yuv RED = { 81, 90, 240 }, WHITE = { 235, 128, 128 }, BLUE = { 41, 240, 110 };

static void paint(IDirectDrawSurface *s, int w, int h, int uyvy, struct yuv l, struct yuv r)
{
    LONG pitch;
    BYTE *p = lock(s, &pitch);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x += 2) {
            struct yuv c = x < w / 2 ? l : r;
            BYTE *q = p + y * pitch + x * 2;
            if (uyvy) { q[0] = c.u; q[1] = c.y; q[2] = c.v; q[3] = c.y; }
            else { q[0] = c.y; q[1] = c.u; q[2] = c.y; q[3] = c.v; }
        }
    HR(IDirectDrawSurface_Unlock(s, NULL), DD_OK);
}

static IDirectDrawSurface *primary;

static WORD px(int x, int y)
{
    LONG pitch;
    BYTE *p = lock(primary, &pitch);
    WORD v = *(WORD *)(p + y * pitch + x * 2);
    HR(IDirectDrawSurface_Unlock(primary, NULL), DD_OK);
    return v;
}

#define PX(x, y, want) do { WORD v_ = px(x, y); CHECK(v_ == (want), "pixel %d,%d is %x, want %x", x, y, v_, want); } while (0)

static void fill(IDirectDrawSurface *s, int l, int t, int r, int b, DWORD c)
{
    RECT rc = { l, t, r, b };
    DDBLTFX fx;
    memset(&fx, 0, sizeof fx);
    fx.dwSize = sizeof fx;
    fx.dwFillColor = c;
    HR(IDirectDrawSurface_Blt(s, &rc, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx), DD_OK);
}

#define KEY 0xF81F                      /* magenta at 5-6-5 */

static void t_overlays(IDirectDraw *dd)
{
    IDirectDrawSurface *s, *o, *u;
    DDSURFACEDESC d;
    /* refused: an RGB overlay in system memory, odd widths, FourCCs the
     * driver does not have or for surfaces that are not overlays */
    HR(mk_overlay(dd, 64, 32, 0, DDSCAPS_OVERLAY | DDSCAPS_SYSTEMMEMORY, 0, &s), DDERR_NOOVERLAYHW);
    if (soft) {                         /* a Windows 98 driver answers these itself */
        HR(mk_overlay(dd, 63, 32, YUY2, DDSCAPS_OVERLAY, 0, &s), DDERR_INVALIDPARAMS);
        HR(mk_overlay(dd, 64, 32, MAKEFOURCC('X', 'Y', 'Z', 'W'), DDSCAPS_OVERLAY, 0, &s), DDERR_INVALIDPIXELFORMAT);
    }
    HR(mk_overlay(dd, 64, 32, YUY2, DDSCAPS_OFFSCREENPLAIN, 0, &s), DDERR_INVALIDPIXELFORMAT);

    /* a YUY2 overlay with one back buffer, in video memory */
    HR(mk_overlay(dd, 64, 32, YUY2, DDSCAPS_OVERLAY, 1, &o), DD_OK);
    desc_init(&d);
    HR(IDirectDrawSurface_GetSurfaceDesc(o, &d), DD_OK);
    CHECK((d.ddsCaps.dwCaps & (DDSCAPS_OVERLAY | DDSCAPS_VIDEOMEMORY | DDSCAPS_FRONTBUFFER)) ==
          (DDSCAPS_OVERLAY | DDSCAPS_VIDEOMEMORY | DDSCAPS_FRONTBUFFER), "overlay caps %x", (unsigned)d.ddsCaps.dwCaps);
    CHECK((d.ddpfPixelFormat.dwFlags & DDPF_FOURCC) && d.ddpfPixelFormat.dwFourCC == YUY2 && d.lPitch >= 128,
          "overlay format %x %x pitch %d", (unsigned)d.ddpfPixelFormat.dwFlags, (unsigned)d.ddpfPixelFormat.dwFourCC, (int)d.lPitch);
    DDSCAPS bc = { DDSCAPS_BACKBUFFER };
    IDirectDrawSurface *back = NULL;
    HR(IDirectDrawSurface_GetAttachedSurface(o, &bc, &back), DD_OK);
    paint(o, 64, 32, 0, RED, WHITE);
    paint(back, 64, 32, 0, BLUE, BLUE);
    LONG x, y;
    HR(IDirectDrawSurface_GetOverlayPosition(o, &x, &y), DDERR_OVERLAYNOTVISIBLE);
    HR(IDirectDrawSurface_SetOverlayPosition(o, 10, 10), DDERR_OVERLAYNOTVISIBLE);

    /* the primary: black, the key (magenta) where the overlay may show */
    fill(primary, 0, 0, 640, 480, 0);
    fill(primary, 100, 100, 300, 200, KEY);
    fill(primary, 320, 100, 400, 140, KEY);
    RECT dr = { 50, 50, 306, 178 };
    HR(IDirectDrawSurface_UpdateOverlay(o, NULL, primary, &dr, DDOVER_SHOW | DDOVER_KEYDEST, NULL), DDERR_NOCOLORKEY);
    DDCOLORKEY k = { KEY, KEY };
    HR(IDirectDrawSurface_SetColorKey(primary, DDCKEY_DESTOVERLAY, &k), DD_OK);
    HR(IDirectDrawSurface_UpdateOverlay(primary, NULL, primary, &dr, DDOVER_SHOW, NULL), DDERR_NOTAOVERLAYSURFACE);
    HR(IDirectDrawSurface_UpdateOverlay(o, NULL, back, &dr, DDOVER_SHOW, NULL), DDERR_INVALIDSURFACETYPE);
    RECT wide = { 0, 0, 600, 32 };      /* 64 to 600: more than the driver stretches */
    if (caps.dwMaxOverlayStretch < 9375)
        HR(IDirectDrawSurface_UpdateOverlay(o, NULL, primary, &wide, DDOVER_SHOW, NULL), DDERR_INVALIDPARAMS);
    RECT bad = { 0, 0, 65, 32 };
    HR(IDirectDrawSurface_UpdateOverlay(o, &bad, primary, &dr, DDOVER_SHOW, NULL), DDERR_INVALIDRECT);

    /* shown, 4 times as large, where the primary is magenta */
    HR(IDirectDrawSurface_UpdateOverlay(o, NULL, primary, &dr, DDOVER_SHOW | DDOVER_KEYDEST, NULL), DD_OK);
    HR(IDirectDrawSurface_GetOverlayPosition(o, &x, &y), DD_OK);
    CHECK(x == 50 && y == 50, "overlay at %d,%d", (int)x, (int)y);
    if (soft) {
        PX(120, 120, 0xF800);           /* the left half: red */
        PX(250, 150, 0xFFFF);           /* the right half: white */
        PX(60, 60, 0);                  /* no key: the primary's */
        PX(200, 190, KEY);              /* below the overlay */
    }
    /* moved, then flipped: the back buffer (blue) shows at the new place */
    HR(IDirectDrawSurface_SetOverlayPosition(o, 150, 100), DD_OK);
    HR(IDirectDrawSurface_GetOverlayPosition(o, &x, &y), DD_OK);
    CHECK(x == 150 && y == 100, "overlay moved to %d,%d", (int)x, (int)y);
    if (soft)
        PX(120, 120, KEY);              /* where it was: the primary's again */
    HR(IDirectDrawSurface_Flip(o, NULL, DDFLIP_WAIT), DD_OK);
    if (soft) {
        PX(160, 110, 0x001F);
        PX(290, 190, 0x001F);
        PX(310, 150, 0);                /* past the key */
    }
    /* a fill of the front buffer shows too (two white pixels a word) */
    fill(o, 0, 0, 64, 32, 0x80EB);
    if (soft)
        PX(160, 110, 0xFFFF);

    /* one visible overlay: a UYVY one shows after the first is hidden,
     * with the key given in UpdateOverlay */
    HR(mk_overlay(dd, 32, 16, has_uyvy ? UYVY : YUY2, DDSCAPS_OVERLAY, 0, &u), DD_OK);
    paint(u, 32, 16, has_uyvy, RED, RED);
    RECT ur = { 320, 100, 384, 132 };
    DDOVERLAYFX fx;
    memset(&fx, 0, sizeof fx);
    fx.dwSize = sizeof fx;
    fx.dckDestColorkey.dwColorSpaceLowValue = fx.dckDestColorkey.dwColorSpaceHighValue = KEY;
    HR(IDirectDrawSurface_UpdateOverlay(u, NULL, primary, &ur, DDOVER_SHOW | DDOVER_KEYDESTOVERRIDE, &fx), DDERR_OUTOFCAPS);
    HR(IDirectDrawSurface_UpdateOverlay(o, NULL, NULL, NULL, DDOVER_HIDE, NULL), DD_OK);
    HR(IDirectDrawSurface_GetOverlayPosition(o, &x, &y), DDERR_OVERLAYNOTVISIBLE);
    if (soft)
        PX(160, 110, KEY);
    HR(IDirectDrawSurface_UpdateOverlay(u, NULL, primary, &ur, DDOVER_SHOW | DDOVER_KEYDESTOVERRIDE, &fx), DD_OK);
    if (soft) {
        PX(330, 110, 0xF800);
        PX(390, 110, KEY);              /* past the overlay */
    }
    DDCAPS c;
    memset(&c, 0, sizeof c);
    c.dwSize = sizeof c;
    HR(IDirectDraw_GetCaps(dd, &c, NULL), DD_OK);
    CHECK(c.dwCurrVisibleOverlays == 1, "%u visible overlays", (unsigned)c.dwCurrVisibleOverlays);
    /* released while shown: it goes, the other can show */
    CHECK(IDirectDrawSurface_Release(u) == 0, "UYVY overlay still referenced");
    HR(IDirectDraw_GetCaps(dd, &c, NULL), DD_OK);
    CHECK(c.dwCurrVisibleOverlays == 0, "%u visible overlays after Release", (unsigned)c.dwCurrVisibleOverlays);
    HR(IDirectDrawSurface_UpdateOverlay(o, NULL, primary, &dr, DDOVER_SHOW | DDOVER_KEYDEST, NULL), DD_OK);
    if (!test_mode) {
        /* to look at: the key everywhere but a frame, the overlay moving */
        paint(o, 64, 32, 0, RED, WHITE);
        fill(primary, 0, 0, 640, 480, 0);
        fill(primary, 16, 16, 624, 464, KEY);
        for (int i = 0; i < 100; i++) {
            HR(IDirectDrawSurface_SetOverlayPosition(o, 4 * i, 2 * i), DD_OK);
            Sleep(50);
        }
    }
    if (soft) {
        /* The surface format stays YUY2 when the desktop depth changes.
         * It can only be restored at its original display depth. */
        HR(IDirectDraw_SetDisplayMode(dd, 640, 480, 8), DD_OK);
        HR(IDirectDrawSurface_IsLost(o), DDERR_SURFACELOST);
        x = y = -1;
        HR(IDirectDrawSurface_GetOverlayPosition(o, &x, &y), DDERR_SURFACELOST);
        CHECK(!x && !y, "lost overlay position");
        HR(IDirectDrawSurface_GetColorKey(primary, DDCKEY_DESTOVERLAY, &k), DDERR_SURFACELOST);
        HR(IDirectDrawSurface_Restore(o), DDERR_WRONGMODE);
        HR(IDirectDrawSurface_IsLost(back), DDERR_SURFACELOST);
        HR(IDirectDraw_SetDisplayMode(dd, 640, 480, 16), DD_OK);
        HR(IDirectDrawSurface_Restore(primary), DD_OK);
        HR(IDirectDrawSurface_Restore(o), DD_OK);
        HR(IDirectDrawSurface_IsLost(back), DD_OK);
        HR(IDirectDrawSurface_GetOverlayPosition(o, &x, &y), DDERR_OVERLAYNOTVISIBLE);
        HR(IDirectDrawSurface_GetColorKey(primary, DDCKEY_DESTOVERLAY, &k), DD_OK);
        CHECK(k.dwColorSpaceLowValue == KEY && k.dwColorSpaceHighValue == KEY, "key after restore");
        paint(o, 64, 32, 0, RED, WHITE);
        fill(primary, 0, 0, 640, 480, KEY);
        HR(IDirectDrawSurface_UpdateOverlay(o, NULL, primary, &dr, DDOVER_SHOW | DDOVER_KEYDEST, NULL), DD_OK);
        PX(100, 110, 0xF800);
    }
    IDirectDrawSurface_Release(back);
    CHECK(IDirectDrawSurface_Release(o) == 0, "YUY2 overlay still referenced");
}

void __stdcall start(void)
{
    on_w98rw = GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_Yield") != NULL;
    char v[8];
    for (const char *p = GetCommandLineA(); *p; p++)
        if (p[0] == '/' && (p[1] == 'T' || p[1] == 't'))
            test_mode = 1;
    soft = GetEnvironmentVariableA("W98RW_DDOVERLAY", v, sizeof v) && !lstrcmpiA(v, "soft");
    if (!on_w98rw)
        logf = CreateFileA("OVLTEST.LOG", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "ovltest";
    RegisterClassA(&wc);
    win = CreateWindowExA(0, "ovltest", "OVLTEST", WS_POPUP | WS_VISIBLE, 0, 0, 200, 150, NULL, NULL, wc.hInstance, NULL);
    CHECK(win != NULL, "CreateWindow");
    pump();

    IDirectDraw *dd = NULL;
    HR(DirectDrawCreate(NULL, &dd, NULL), DD_OK);
    DDCAPS c;
    memset(&c, 0, sizeof c);
    c.dwSize = sizeof c;
    HR(IDirectDraw_GetCaps(dd, &c, NULL), DD_OK);
    caps = c;
    DWORD n = 0, codes[8];
    HR(IDirectDraw_GetFourCCCodes(dd, &n, NULL), DD_OK);
    CHECK(n <= 8, "%u FourCC codes", (unsigned)n);
    HR(IDirectDraw_GetFourCCCodes(dd, &n, codes), DD_OK);
    int has_yuy2 = 0;
    for (DWORD i = 0; i < n; i++) {
        has_yuy2 |= codes[i] == YUY2;
        has_uyvy |= codes[i] == UYVY;
    }
    int ovl = (c.dwCaps & DDCAPS_OVERLAY) != 0;
    note("overlays %s, %u visible, stretch %u to %u, %u FourCC codes", ovl ? "yes" : "no",
         (unsigned)c.dwMaxVisibleOverlays, (unsigned)c.dwMinOverlayStretch, (unsigned)c.dwMaxOverlayStretch, (unsigned)n);
    CHECK(!soft || ovl, "no overlays with W98RW_DDOVERLAY=soft");
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN), DD_OK);
    HR(IDirectDraw_SetDisplayMode(dd, 640, 480, 16), DD_OK);
    DDSURFACEDESC d;
    desc_init(&d);
    d.dwFlags = DDSD_CAPS;
    d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    HR(IDirectDraw_CreateSurface(dd, &d, &primary, NULL), DD_OK);
    desc_init(&d);
    HR(IDirectDrawSurface_GetSurfaceDesc(primary, &d), DD_OK);
    IDirectDrawSurface *s;
    if (!ovl) {
        HR(mk_overlay(dd, 64, 32, YUY2, DDSCAPS_OVERLAY, 0, &s), DDERR_NOOVERLAYHW);
        HR(mk_overlay(dd, 64, 32, 0, DDSCAPS_OVERLAY, 0, &s), DDERR_NOOVERLAYHW);
    } else if (has_yuy2 && c.dwMaxVisibleOverlays == 1 && c.dwMaxOverlayStretch >= 4000 &&
               c.dwMinOverlayStretch <= 1000 && (c.dwCKeyCaps & DDCKEYCAPS_DESTOVERLAY)) {
        CHECK(!soft || d.ddpfPixelFormat.dwRBitMask == 0xF800, "the primary is not 5-6-5: %x",
              (unsigned)d.ddpfPixelFormat.dwRBitMask);
        t_overlays(dd);
    } else
        note("overlays unlike the ones checked here: only caps");
    CHECK(IDirectDrawSurface_Release(primary) == 0, "primary still referenced");
    HR(IDirectDraw_RestoreDisplayMode(dd), DD_OK);
    HR(IDirectDraw_SetCooperativeLevel(dd, win, DDSCL_NORMAL), DD_OK);
    CHECK(IDirectDraw_Release(dd) == 0, "DirectDraw object still referenced");
    DestroyWindow(win);
    note("%d checks%s: PASS", check_no, soft ? ", drawn by the CPU" : "");
    finish(0);
}
