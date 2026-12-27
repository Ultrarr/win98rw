/* GLPROBE.EXE - OpenGL on Windows 98 and win98rw: what the display driver
 * answers to the OPENGL_GETINFO escape, the pixel formats, which of them
 * ChoosePixelFormat takes for a number of requests, what the wgl calls
 * return in and out of order, the driver's strings and limits, and
 * pictures: every scene's colours are read back with glReadPixels before
 * SwapBuffers and with GetPixel from the screen after it.
 *
 * Switches: /F formats only, /E errors and order only, /D drawing only,
 * /S speed only, /G the state of a new context, /C small pictures pixel
 * by pixel, /L the speed of filling large areas, /X full screen in 640x480x16, /P every pixel's sum in 8 x
 * 6 tiles, /R with /E the calls that some drivers crash or hang in, /T no
 * file: the log goes to C:\GLPROBE.LOG and the emulator's debug console,
 * with /T to the console alone.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <GL/gl.h>
#include "../../tests/lib/probe.h"

#define W 320
#define H 240
#define OPENGL_GETINFO 4353

/* exported, but in no header */
WINGDIAPI int WINAPI wglDescribePixelFormat(HDC, int, UINT, LPPIXELFORMATDESCRIPTOR);
WINGDIAPI int WINAPI wglGetPixelFormat(HDC);
WINGDIAPI BOOL WINAPI wglSwapBuffers(HDC);
WINGDIAPI PROC WINAPI wglGetDefaultProcAddress(LPCSTR);

static int tiles, full, risky;
static HWND win;
static BYTE pix[W * H * 4];

static void out(const char *f, ...)
{
    char s[1100];
    va_list a;
    va_start(a, f);
    wvsprintfA(s, f, a);
    va_end(a);
    note(s);
}
#define E() (unsigned long)GetLastError()

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    return DefWindowProcA(h, m, w, l);
}

static HWND make_window(int x, int y)
{
    RECT r = { 0, 0, W, H };
    DWORD st = full ? WS_POPUP : WS_OVERLAPPED | WS_CAPTION;
    AdjustWindowRect(&r, st, FALSE);
    HWND h = CreateWindowExA(full ? WS_EX_TOPMOST : 0, "glprobe", "GLPROBE", st | WS_CLIPCHILDREN | WS_CLIPSIBLINGS | WS_VISIBLE, x, y,
                             r.right - r.left, r.bottom - r.top, NULL, NULL, GetModuleHandleA(NULL), NULL);
    UpdateWindow(h);
    pump();
    return h;
}

/* ------------------------------------------------------------- escapes */

static void escapes(void)
{
    HDC dc = GetDC(NULL);
    static BYTE b[1024];
    DWORD q = OPENGL_GETINFO, in = 0;
    out("GLPROBE: QUERYESCSUPPORT(OPENGL_GETINFO), 4 bytes: %d, 2 bytes: %d", ExtEscape(dc, QUERYESCSUPPORT, 4, (LPCSTR)&q, 0, NULL),
        ExtEscape(dc, QUERYESCSUPPORT, 2, (LPCSTR)&q, 0, NULL));
    for (int n = 8; n <= 1024; n = n == 8 ? 268 : n == 268 ? 528 : n * 2) {
        for (int i = 0; i < (int)sizeof b; i++)
            b[i] = 0xEE;
        int r = ExtEscape(dc, OPENGL_GETINFO, 4, (LPCSTR)&in, n, (LPSTR)b);
        int last = n;
        while (last && b[last - 1] == 0xEE)
            last--;
        out("GLPROBE: OPENGL_GETINFO, %d bytes: %d, wrote %d: %lx %lx %02x %02x %02x %02x \"%.40s\"", n, r, last, *(DWORD *)b,
            *(DWORD *)(b + 4), b[8], b[9], b[10], b[11], n > 8 ? (char *)b + 8 : "");
    }
    ReleaseDC(NULL, dc);
}

/* ------------------------------------------------------------- formats */

static void describe(int i, const PIXELFORMATDESCRIPTOR *d)
{
    char c[160];
    wsprintfA(c, "colour %d (%d<<%d %d<<%d %d<<%d a %d<<%d) accum %d (%d %d %d %d)", d->cColorBits, d->cRedBits, d->cRedShift, d->cGreenBits,
              d->cGreenShift, d->cBlueBits, d->cBlueShift, d->cAlphaBits, d->cAlphaShift, d->cAccumBits, d->cAccumRedBits, d->cAccumGreenBits,
              d->cAccumBlueBits, d->cAccumAlphaBits);
    out("GLPROBE: format %d: size %d v %d flags %lx type %d %s z %d s %d aux %d layer %d res %d masks %lx %lx %lx", i, d->nSize, d->nVersion,
        d->dwFlags, d->iPixelType, c, d->cDepthBits, d->cStencilBits, d->cAuxBuffers, d->iLayerType, d->bReserved, d->dwLayerMask,
        d->dwVisibleMask, d->dwDamageMask);
}

static void formats(void)
{
    HDC dc = GetDC(win);
    PIXELFORMATDESCRIPTOR d;
    int n = DescribePixelFormat(dc, 1, sizeof d, &d);
    out("GLPROBE: %d formats on %dx%dx%d; with NULL %d, wgl %d", n, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN),
        GetDeviceCaps(dc, BITSPIXEL), DescribePixelFormat(dc, 1, 0, NULL), wglDescribePixelFormat(dc, 1, sizeof d, &d));
    for (int i = 1; i <= n; i++) {
        memset(&d, 0xEE, sizeof d);
        if (DescribePixelFormat(dc, i, sizeof d, &d))
            describe(i, &d);
    }
    SetLastError(0);
    int r = DescribePixelFormat(dc, n + 1, sizeof d, &d);
    out("GLPROBE: format %d: %d err %lu", n + 1, r, E());
    SetLastError(0);
    r = DescribePixelFormat(dc, 0, sizeof d, &d);
    out("GLPROBE: format 0: %d err %lu", r, E());
    SetLastError(0);
    r = DescribePixelFormat(dc, -1, sizeof d, &d);
    out("GLPROBE: format -1: %d err %lu", r, E());
    memset(&d, 0xEE, sizeof d);
    SetLastError(0);
    r = DescribePixelFormat(dc, 1, 20, &d);
    out("GLPROBE: format 1 in 20 bytes: %d err %lu, size %x z %x", r, E(), d.nSize, d.cDepthBits);
    SetLastError(0);
    r = DescribePixelFormat(NULL, 1, sizeof d, &d);
    out("GLPROBE: no DC: %d err %lu", r, E());
    ReleaseDC(win, dc);
}

static const struct request {
    DWORD flags;
    BYTE type, colour, alpha, accum, z, stencil, aux;
} asks[] = {
    { PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, PFD_TYPE_RGBA, 24, 0, 0, 32, 0, 0 },      /* Quake II */
    { PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, PFD_TYPE_RGBA, 16, 0, 0, 16, 0, 0 },
    { PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, PFD_TYPE_RGBA, 32, 0, 0, 24, 8, 0 },
    { PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, PFD_TYPE_RGBA, 0, 0, 0, 0, 0, 0 },
    { PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, PFD_TYPE_RGBA, 8, 0, 0, 16, 0, 0 },
    { PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, PFD_TYPE_RGBA, 24, 8, 0, 16, 0, 0 },
    { PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, PFD_TYPE_RGBA, 24, 0, 0, 16, 1, 0 },
    { PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, PFD_TYPE_RGBA, 24, 0, 16, 16, 0, 0 },
    { PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, PFD_TYPE_RGBA, 24, 0, 64, 32, 8, 1 },
    { PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL, PFD_TYPE_RGBA, 24, 0, 0, 16, 0, 0 },
    { PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL, PFD_TYPE_RGBA, 0, 0, 0, 0, 0, 0 },
    { PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER_DONTCARE, PFD_TYPE_RGBA, 16, 0, 0, 16, 0, 0 },
    { PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER | PFD_DEPTH_DONTCARE, PFD_TYPE_RGBA, 16, 0, 0, 0, 0, 0 },
    { PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER | PFD_STEREO, PFD_TYPE_RGBA, 16, 0, 0, 16, 0, 0 },
    { PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER | PFD_SWAP_EXCHANGE, PFD_TYPE_RGBA, 16, 0, 0, 16, 0, 0 },
    { PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER | PFD_SWAP_COPY, PFD_TYPE_RGBA, 16, 0, 0, 16, 0, 0 },
    { PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER | PFD_GENERIC_ACCELERATED, PFD_TYPE_RGBA, 16, 0, 0, 16, 0, 0 },
    { PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_SUPPORT_GDI, PFD_TYPE_RGBA, 16, 0, 0, 16, 0, 0 },
    { PFD_DRAW_TO_BITMAP | PFD_SUPPORT_OPENGL, PFD_TYPE_RGBA, 24, 0, 0, 16, 0, 0 },
    { PFD_DRAW_TO_BITMAP | PFD_SUPPORT_OPENGL | PFD_SUPPORT_GDI, PFD_TYPE_RGBA, 8, 0, 0, 32, 0, 0 },
    { PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, PFD_TYPE_COLORINDEX, 8, 0, 0, 16, 0, 0 },
    { PFD_DRAW_TO_WINDOW | PFD_DRAW_TO_BITMAP | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, PFD_TYPE_RGBA, 16, 0, 0, 16, 0, 0 },
    { 0, PFD_TYPE_RGBA, 0, 0, 0, 0, 0, 0 },
    { PFD_DOUBLEBUFFER, PFD_TYPE_RGBA, 16, 0, 0, 16, 0, 0 },
};

static void ask(PIXELFORMATDESCRIPTOR *d, const struct request *q)
{
    memset(d, 0, sizeof *d);
    d->nSize = sizeof *d;
    d->nVersion = 1;
    d->dwFlags = q->flags;
    d->iPixelType = q->type;
    d->cColorBits = q->colour;
    d->cAlphaBits = q->alpha;
    d->cAccumBits = q->accum;
    d->cDepthBits = q->z;
    d->cStencilBits = q->stencil;
    d->cAuxBuffers = q->aux;
}

static void choices(void)
{
    HDC dc = GetDC(win);
    PIXELFORMATDESCRIPTOR d;
    for (int i = 0; i < (int)(sizeof asks / sizeof *asks); i++) {
        const struct request *q = &asks[i];
        ask(&d, q);
        SetLastError(0);
        int r = ChoosePixelFormat(dc, &d);
        out("GLPROBE: choose %d: %lx type %d c %d a %d acc %d z %d s %d aux %d: %d err %lu", i, q->flags, q->type, q->colour, q->alpha,
            q->accum, q->z, q->stencil, q->aux, r, E());
    }
    ask(&d, &asks[1]);
    d.nSize = 0;
    SetLastError(0);
    int r = ChoosePixelFormat(dc, &d);
    out("GLPROBE: choose with size 0: %d err %lu", r, E());
    d.nSize = sizeof d;
    d.nVersion = 0;
    SetLastError(0);
    r = ChoosePixelFormat(dc, &d);
    out("GLPROBE: choose with version 0: %d err %lu", r, E());
    SetLastError(0);
    r = ChoosePixelFormat(NULL, &d);
    out("GLPROBE: choose without a DC: %d err %lu", r, E());
    ReleaseDC(win, dc);
}

/* -------------------------------------------------- errors and order */

#define TRY(what, call) do { SetLastError(0); DWORD r_ = (DWORD)(call); out("GLPROBE: %s: %lx err %lu", what, r_, E()); } while (0)
#define TRYB(what, call) do { SetLastError(0); DWORD r_ = !!(DWORD)(call); out("GLPROBE: %s: %s err %lu", what, r_ ? "yes" : "no", E()); } while (0)

static HGLRC other_rc;
static HDC other_dc;
static DWORD WINAPI other_thread(void *arg)
{
    TRYB("other thread: current context", wglGetCurrentContext());
    glClear(GL_COLOR_BUFFER_BIT);       /* no context here: nothing happens */
    out("GLPROBE: other thread: glGetError %x, glGetString %s", glGetError(), glGetString(GL_VERSION) ? "yes" : "NULL");
    TRY("other thread: MakeCurrent of a context in use", wglMakeCurrent(other_dc, other_rc));
    TRY("other thread: DeleteContext of a context in use", wglDeleteContext(other_rc));
    TRY("other thread: MakeCurrent(NULL, NULL)", wglMakeCurrent(NULL, NULL));
    return 0;
}

static DWORD WINAPI last_thread(void *arg)
{
    TRY("thread that ends: MakeCurrent", wglMakeCurrent(other_dc, other_rc));
    return 0;
}

static void in_thread(LPTHREAD_START_ROUTINE f)
{
    DWORD id;
    HANDLE t = CreateThread(NULL, 0, f, NULL, 0, &id);
    WaitForSingleObject(t, 10000);
    CloseHandle(t);
}

static void order(void)
{
    PIXELFORMATDESCRIPTOR d;
    HWND w = make_window(20, 20);
    HDC dc = GetDC(w), dc2;
    ask(&d, &asks[1]);
    int f = ChoosePixelFormat(dc, &d), n = DescribePixelFormat(dc, 1, sizeof d, &d);
    TRY("GetPixelFormat before", GetPixelFormat(dc));
    TRY("wglGetPixelFormat before", wglGetPixelFormat(dc));
    TRYB("CreateContext before SetPixelFormat", wglCreateContext(dc));
    TRY("SwapBuffers before", SwapBuffers(dc));
    TRY("wglSwapBuffers before", wglSwapBuffers(dc));
    TRY("glGetError without a context", glGetError());
    TRYB("glGetString without a context", glGetString(GL_VENDOR));
    TRYB("wglGetProcAddress without a context", wglGetProcAddress("glBindTextureEXT"));
    TRYB("wglGetCurrentContext", wglGetCurrentContext());
    TRYB("wglGetCurrentDC", wglGetCurrentDC());
    TRY("MakeCurrent(dc, NULL) without a context", wglMakeCurrent(dc, NULL));
    TRY("MakeCurrent(NULL, NULL) without a context", wglMakeCurrent(NULL, NULL));
    TRY("MakeCurrent of a bad context", wglMakeCurrent(dc, (HGLRC)0x12345));
    TRY("DeleteContext of a bad context", wglDeleteContext((HGLRC)0x12345));
    TRY("DeleteContext(NULL)", wglDeleteContext(NULL));
    TRY("SetPixelFormat(0)", SetPixelFormat(dc, 0, &d));
    TRY("SetPixelFormat(n + 1)", SetPixelFormat(dc, n + 1, &d));
    TRY("SetPixelFormat without a DC", SetPixelFormat(NULL, f, &d));
    out("GLPROBE: the format is %d", f);
    TRY("SetPixelFormat", SetPixelFormat(dc, f, NULL));
    TRY("GetPixelFormat", GetPixelFormat(dc));
    TRY("SetPixelFormat again", SetPixelFormat(dc, f, &d));
    TRY("SetPixelFormat of another", SetPixelFormat(dc, f == 1 ? 2 : f - 1, &d));
    TRY("GetPixelFormat", GetPixelFormat(dc));
    dc2 = GetDC(w);
    TRY("GetPixelFormat of a second DC", GetPixelFormat(dc2));
    HDC wdc = GetWindowDC(w);
    TRY("GetPixelFormat of the window DC", GetPixelFormat(wdc));
    ReleaseDC(w, wdc);
    SetLastError(0);
    HGLRC rc = wglCreateContext(dc), rc2 = wglCreateContext(dc2);
    out("GLPROBE: contexts: %s %s, low words %x %x err %lu", rc ? "yes" : "no", rc2 ? "yes" : "no", LOWORD((DWORD)rc), LOWORD((DWORD)rc2), E());
    TRYB("wglCreateLayerContext(1)", wglCreateLayerContext(dc, 1));
    HWND plain = make_window(60, 60);
    HDC pdc = GetDC(plain);
    TRY("MakeCurrent on a window without a format", wglMakeCurrent(pdc, rc));
    TRYB("then the current context", wglGetCurrentContext());
    TRY("SetPixelFormat of another format there", SetPixelFormat(pdc, f == 1 ? 2 : f - 1, &d));
    TRY("MakeCurrent there", wglMakeCurrent(pdc, rc));
    TRY("MakeCurrent", wglMakeCurrent(dc, rc));
    TRY("the current context is it", wglGetCurrentContext() == rc);
    TRY("the current DC is it", wglGetCurrentDC() == dc);
    TRY("MakeCurrent again", wglMakeCurrent(dc, rc));
    TRY("MakeCurrent with the second DC", wglMakeCurrent(dc2, rc));
    TRY("the current DC is it", wglGetCurrentDC() == dc2);
    glFinish();
    glFinish();
    TRY("ShareLists", wglShareLists(rc, rc2));
    TRY("glIsTexture(77)", (BYTE)glIsTexture(77));
    TRY("CopyContext to the current", wglCopyContext(rc2, rc, GL_ALL_ATTRIB_BITS));
    if (risky)                          /* 3dfx's driver crashes: the source is current */
        TRY("CopyContext", wglCopyContext(rc, rc2, GL_ALL_ATTRIB_BITS));
    static const char *const names[] = { "glBindTextureEXT", "glActiveTextureARB", "wglSwapIntervalEXT", "glLockArraysEXT", "glBegin",
                                         "glNoSuchCall", "wglGetExtensionsStringARB", "wglCreateContext" };
    for (int i = 0; i < 8; i++)
        TRYB(names[i], wglGetProcAddress(names[i]));
    TRYB("wglGetDefaultProcAddress(glBegin)", wglGetDefaultProcAddress("glBegin"));
    LAYERPLANEDESCRIPTOR l;
    TRY("DescribeLayerPlane(1)", wglDescribeLayerPlane(dc, f, 1, sizeof l, &l));
    COLORREF c[4] = { 0 };
    TRY("GetLayerPaletteEntries", wglGetLayerPaletteEntries(dc, 1, 0, 4, c));
    TRY("RealizeLayerPalette", wglRealizeLayerPalette(dc, 1, TRUE));
    TRY("SwapLayerBuffers(main)", wglSwapLayerBuffers(dc, WGL_SWAP_MAIN_PLANE));
    TRY("SwapLayerBuffers(overlay 1)", wglSwapLayerBuffers(dc, WGL_SWAP_OVERLAY1));
    TRY("SwapBuffers", SwapBuffers(dc));
    if (risky)                          /* ATI's driver never returns */
        TRY("SwapBuffers on a window without a context", SwapBuffers(pdc));
    other_rc = rc;
    other_dc = dc;
    in_thread(other_thread);
    TRY("MakeCurrent(NULL, NULL)", wglMakeCurrent(NULL, NULL));
    in_thread(last_thread);
    TRY("MakeCurrent after that thread", wglMakeCurrent(dc, rc));
    TRY("DeleteContext of the current", wglDeleteContext(rc));
    TRYB("then the current context", wglGetCurrentContext());
    TRY("DeleteContext a second time", wglDeleteContext(rc));
    TRY("MakeCurrent of the second", wglMakeCurrent(dc, rc2));
    HBITMAP bm = CreateCompatibleBitmap(dc, 32, 32);
    HDC mdc = CreateCompatibleDC(dc);
    HGDIOBJ old = SelectObject(mdc, bm);
    TRY("DescribePixelFormat of a memory DC", DescribePixelFormat(mdc, 1, sizeof d, &d));
    TRY("GetPixelFormat of a memory DC", GetPixelFormat(mdc));
    TRY("SwapBuffers of a memory DC", SwapBuffers(mdc));
    SelectObject(mdc, old);
    DeleteDC(mdc);
    DeleteObject(bm);
    DestroyWindow(w);                   /* with a context current on it */
    TRY("SwapBuffers of a destroyed window", SwapBuffers(dc));
    glFinish();
    TRY("MakeCurrent(NULL, NULL)", wglMakeCurrent(NULL, NULL));
    TRY("DeleteContext", wglDeleteContext(rc2));
    DestroyWindow(plain);
}

/* ------------------------------------------------------------- drawing */

static HDC gdc;
static HGLRC grc;

static int start_gl(int i)
{
    PIXELFORMATDESCRIPTOR d;
    ask(&d, &asks[i]);
    gdc = GetDC(win);
    int f = ChoosePixelFormat(gdc, &d);
    if (!f || !SetPixelFormat(gdc, f, &d) || !(grc = wglCreateContext(gdc)) || !wglMakeCurrent(gdc, grc)) {
        out("GLPROBE: no context, format %d, err %lu", f, E());
        return 0;
    }
    DescribePixelFormat(gdc, f, sizeof d, &d);
    out("GLPROBE: drawing with format %d", f);
    describe(f, &d);
    return 1;
}

static void strings(void)
{
    static const struct { const char *n; GLenum e; } s[] = { { "vendor", GL_VENDOR }, { "renderer", GL_RENDERER }, { "version", GL_VERSION } },
        v[] = { { "texture size", GL_MAX_TEXTURE_SIZE }, { "lights", GL_MAX_LIGHTS }, { "clip planes", GL_MAX_CLIP_PLANES },
                { "modelview stack", GL_MAX_MODELVIEW_STACK_DEPTH }, { "red bits", GL_RED_BITS }, { "green bits", GL_GREEN_BITS },
                { "alpha bits", GL_ALPHA_BITS }, { "depth bits", GL_DEPTH_BITS }, { "stencil bits", GL_STENCIL_BITS },
                { "double buffer", GL_DOUBLEBUFFER }, { "read buffer", GL_READ_BUFFER } };
    for (int i = 0; i < 3; i++)
        out("GLPROBE: %s: %s", s[i].n, glGetString(s[i].e));
    const char *x = (const char *)glGetString(GL_EXTENSIONS);
    while (x && *x) {                   /* wsprintf takes 1 KiB at most */
        char t[200];
        lstrcpynA(t, x, sizeof t);
        out("GLPROBE: extensions: %s", t);
        x += lstrlenA(t);
    }
    for (int i = 0; i < 11; i++) {
        GLint k[4] = { -1, -1, -1, -1 };
        glGetIntegerv(v[i].e, k);
        out("GLPROBE: %s: %ld", v[i].n, (long)k[0]);
    }
    GLint k[4];
    glGetIntegerv(GL_VIEWPORT, k);
    out("GLPROBE: viewport: %ld %ld %ld %ld", (long)k[0], (long)k[1], (long)k[2], (long)k[3]);
}

static DWORD sum(const BYTE *p, int n, int step)
{
    DWORD h = 0x811C9DC5;
    for (int i = 0; i < n; i++, p += step)
        h = (h ^ p[0] ^ (DWORD)p[1] << 8 ^ (DWORD)p[2] << 16) * 16777619;
    return h;
}

/* what the scene left in the back buffer and, after SwapBuffers, on the screen */
static void picture(const char *name)
{
    char t[400];
    int e = glGetError();
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadBuffer(GL_BACK);
    memset(pix, 0xEE, sizeof pix);
    glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, pix);
    int e2 = glGetError(), n = 0;
    BOOL sw = SwapBuffers(gdc);
    glFinish();
    n = wsprintfA(t, "GLPROBE: %s: sum %08lx errors %x %x swap %d;", name, sum(pix, W * H, 4), e, e2, sw);
    static const POINT p[] = { { 40, 30 }, { 160, 30 }, { 280, 30 }, { 40, 120 }, { 160, 120 }, { 280, 120 }, { 40, 210 }, { 160, 210 }, { 280, 210 } };
    for (int i = 0; i < 9; i++) {
        const BYTE *q = pix + ((H - 1 - p[i].y) * W + p[i].x) * 4;
        n += wsprintfA(t + n, " %02x%02x%02x", q[0], q[1], q[2]);
    }
    note(t);
    n = wsprintfA(t, "GLPROBE: %s: on the screen", name);
    for (int i = 0; i < 9; i++) {
        COLORREF c = GetPixel(gdc, p[i].x, p[i].y);
        n += wsprintfA(t + n, " %02x%02x%02x", GetRValue(c), GetGValue(c), GetBValue(c));
    }
    note(t);
    for (int y = 0; tiles && y < 6; y++) {
        n = wsprintfA(t, "GLPROBE: %s: row %d", name, y);
        for (int x = 0; x < 8; x++) {
            DWORD s = 0;
            for (int k = 0; k < 40; k++)
                s = s * 33 + sum(pix + (((5 - y) * 40 + k) * W + x * 40) * 4, 40, 4);
            n += wsprintfA(t + n, " %08lx", s);
        }
        note(t);
    }
    pump();
}

static void view3d(void)
{
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glFrustum(-1.0, 1.0, -0.75, 0.75, 1.5, 50.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
}

static void view2d(void)
{
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, W, H, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
}

static void rect(float x0, float y0, float x1, float y1, float s, float t)
{
    glBegin(GL_QUADS);
    glTexCoord2f(0, 0); glVertex2f(x0, y0);
    glTexCoord2f(s, 0); glVertex2f(x1, y0);
    glTexCoord2f(s, t); glVertex2f(x1, y1);
    glTexCoord2f(0, t); glVertex2f(x0, y1);
    glEnd();
}

static void cube(void)
{
    static const signed char f[6][4][3] = {
        { { -1, -1, 1 }, { 1, -1, 1 }, { 1, 1, 1 }, { -1, 1, 1 } },     { { 1, -1, -1 }, { -1, -1, -1 }, { -1, 1, -1 }, { 1, 1, -1 } },
        { { -1, -1, -1 }, { -1, -1, 1 }, { -1, 1, 1 }, { -1, 1, -1 } }, { { 1, -1, 1 }, { 1, -1, -1 }, { 1, 1, -1 }, { 1, 1, 1 } },
        { { -1, 1, 1 }, { 1, 1, 1 }, { 1, 1, -1 }, { -1, 1, -1 } },     { { -1, -1, -1 }, { 1, -1, -1 }, { 1, -1, 1 }, { -1, -1, 1 } },
    };
    static const signed char nrm[6][3] = { { 0, 0, 1 }, { 0, 0, -1 }, { -1, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 } };
    glBegin(GL_QUADS);
    for (int i = 0; i < 6; i++) {
        glNormal3f(nrm[i][0], nrm[i][1], nrm[i][2]);
        glColor3ub((BYTE)(i & 1 ? 255 : 60), (BYTE)(i & 2 ? 255 : 60), (BYTE)(i & 4 ? 255 : 60));
        for (int k = 0; k < 4; k++) {
            glTexCoord2f(k == 1 || k == 2, k >= 2);
            glVertex3f(f[i][k][0], f[i][k][1], f[i][k][2]);
        }
    }
    glEnd();
}

static GLuint tex[2];

static void textures(void)
{
    static BYTE t[64 * 64 * 4];
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            BYTE *p = t + (y * 64 + x) * 4;
            int on = (x >> 3 ^ y >> 3) & 1;
            p[0] = (BYTE)(on ? 255 : x * 4);
            p[1] = (BYTE)(on ? y * 4 : 0);
            p[2] = (BYTE)(on ? 0 : 200);
            p[3] = (BYTE)(on ? 255 : 64);
        }
    glGenTextures(2, tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    for (int i = 0; i < 2; i++) {
        glBindTexture(GL_TEXTURE_2D, tex[i]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, i ? GL_LINEAR : GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, i ? GL_LINEAR : GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D, 0, i ? GL_RGBA : GL_RGB, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, t);
    }
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
}

static void drawing(void)
{
    static const float pos[4] = { 2, 3, 4, 0 }, red[4] = { 1, 0.2f, 0.2f, 1 }, fog[4] = { 0.5f, 0.5f, 0.5f, 1 };
    glViewport(0, 0, W, H);
    glDisable(GL_DITHER);
    glClearColor(0, 0, 1, 0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    picture("clear");

    glEnable(GL_SCISSOR_TEST);
    glScissor(100, 80, 100, 80);
    glClearColor(1, 1, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0, 0, 0, 0);
    picture("scissor");

    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    view2d();
    glBegin(GL_TRIANGLES);
    glColor3f(1, 0, 0); glVertex2f(10, 10);
    glColor3f(0, 1, 0); glVertex2f(310, 10);
    glColor3f(0, 0, 1); glVertex2f(160, 230);
    glEnd();
    picture("gouraud");

    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    view3d();
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glTranslatef(0, 0, -5);
    glRotatef(30, 1, 0, 0);
    glRotatef(40, 0, 1, 0);
    cube();
    glTranslatef(1, 0.5f, 0);
    cube();
    picture("cubes");

    textures();
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, tex[0]);
    cube();
    glBindTexture(GL_TEXTURE_2D, tex[1]);
    glTranslatef(-2, -1, 0);
    cube();
    picture("textured cubes");

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    view2d();
    glColor3f(1, 1, 1);
    glBindTexture(GL_TEXTURE_2D, tex[0]);
    rect(0, 0, 160, 120, 1, 1);
    glBindTexture(GL_TEXTURE_2D, tex[1]);
    rect(160, 0, 320, 120, 2, 2);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    rect(0, 120, 160, 240, 1, 1);
    glBlendFunc(GL_ONE, GL_ONE);
    rect(80, 60, 240, 180, 1, 1);
    glBlendFunc(GL_ZERO, GL_SRC_COLOR);
    rect(200, 90, 320, 200, 1, 1);
    glDisable(GL_BLEND);
    glEnable(GL_ALPHA_TEST);
    glAlphaFunc(GL_GREATER, 0.5f);
    rect(160, 180, 320, 240, 2, 1);
    glDisable(GL_ALPHA_TEST);
    picture("blending");

    static BYTE sub[16 * 16 * 4];
    memset(sub, 0xFF, sizeof sub);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 24, 24, 16, 16, GL_RGBA, GL_UNSIGNED_BYTE, sub);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    rect(0, 0, 320, 240, 1, 1);
    glDisable(GL_TEXTURE_2D);
    picture("part of a texture");

    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    view3d();
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_LIGHTING);
    glEnable(GL_LIGHT0);
    glLightfv(GL_LIGHT0, GL_POSITION, pos);
    glMaterialfv(GL_FRONT_AND_BACK, GL_AMBIENT_AND_DIFFUSE, red);
    glTranslatef(0, 0, -5);
    glRotatef(30, 1, 1, 0);
    cube();
    glDisable(GL_LIGHTING);
    glEnable(GL_FOG);
    glFogi(GL_FOG_MODE, GL_LINEAR);
    glFogf(GL_FOG_START, 3);
    glFogf(GL_FOG_END, 8);
    glFogfv(GL_FOG_COLOR, fog);
    glTranslatef(1.5f, 0, -1);
    cube();
    glDisable(GL_FOG);
    glDisable(GL_DEPTH_TEST);
    picture("light and fog");

    glClear(GL_COLOR_BUFFER_BIT);
    view2d();
    glColor3f(1, 1, 0);
    glBegin(GL_LINES);
    for (int i = 0; i < 16; i++) {
        glVertex2f(10 + 20.0f * (float)i, 10);
        glVertex2f(310, 10 + 14.0f * (float)i);
    }
    glEnd();
    glPointSize(3);
    glBegin(GL_POINTS);
    for (int i = 0; i < 30; i++)
        glVertex2f(5 + 10.0f * (float)i, 200);
    glEnd();
    glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    rect(40, 120, 200, 190, 1, 1);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    picture("lines and points");

    glClear(GL_COLOR_BUFFER_BIT);
    GLuint list = glGenLists(1);
    static const float va[] = { 20, 20, 300, 20, 300, 220, 20, 220 };
    static const BYTE ca[] = { 255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255 };
    static const BYTE ix[] = { 0, 1, 2, 0, 2, 3 };
    glVertexPointer(2, GL_FLOAT, 0, va);
    glColorPointer(4, GL_UNSIGNED_BYTE, 0, ca);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glNewList(list, GL_COMPILE);
    glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_BYTE, ix);
    glEndList();
    glDisableClientState(GL_COLOR_ARRAY);
    glCallList(list);
    glDisableClientState(GL_VERTEX_ARRAY);
    picture("arrays in a list");

    glClear(GL_COLOR_BUFFER_BIT);
    SelectObject(gdc, GetStockObject(SYSTEM_FONT));
    GLuint base = glGenLists(96);
    SetLastError(0);
    BOOL r = wglUseFontBitmapsA(gdc, 32, 96, base);
    out("GLPROBE: wglUseFontBitmaps: %d err %lu", r, E());
    glColor3f(1, 1, 1);
    glRasterPos2f(20, 40);
    glListBase(base - 32);
    glCallLists(12, GL_UNSIGNED_BYTE, "OpenGL 1234 ");
    glRasterPos2f(20, 140);
    glPixelZoom(2, 2);
    glDrawPixels(16, 16, GL_RGBA, GL_UNSIGNED_BYTE, sub);
    glPixelZoom(1, 1);
    glCopyPixels(16, H - 44, 120, 20, GL_COLOR);
    picture("text");

    LOGFONTA lf;
    memset(&lf, 0, sizeof lf);
    lf.lfHeight = -40;
    lf.lfOutPrecision = OUT_TT_ONLY_PRECIS;
    lstrcpyA(lf.lfFaceName, "Arial");
    HFONT hf = CreateFontIndirectA(&lf);
    HGDIOBJ of = SelectObject(gdc, hf);
    static GLYPHMETRICSFLOAT gm[4];
    SetLastError(0);
    r = wglUseFontOutlinesA(gdc, 'A', 4, base, 0, 0.2f, WGL_FONT_POLYGONS, gm);
    out("GLPROBE: wglUseFontOutlines: %d err %lu; A %d x %d, next %d of 1000", r, E(), (int)(gm[0].gmfBlackBoxX * 1000),
        (int)(gm[0].gmfBlackBoxY * 1000), (int)(gm[0].gmfCellIncX * 1000));
    if (r) {
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        view3d();
        glTranslatef(-1.5f, -0.4f, -3);
        glListBase(base - 'A');
        glCallLists(4, GL_UNSIGNED_BYTE, "ABCD");
        picture("outlines");
    }
    SelectObject(gdc, of);
    DeleteObject(hf);
}

/* ------------------------------------------------- state and pixels */

/* every value glGet knows, by its number */
static void state(void)
{
    glGetError();
    for (GLenum e = 0x0B00; e < 0x8100; e = e == 0x0E00 ? 0x8000 : e + 1) {
        GLfloat v[16];
        char t[400];
        int n, k = 16;
        for (int i = 0; i < 16; i++)
            v[i] = -12345;
        glGetFloatv(e, v);
        if (glGetError())
            continue;
        while (k > 1 && v[k - 1] == -12345)
            k--;
        n = wsprintfA(t, "GLPROBE: state %04x:", e);
        for (int i = 0; i < k; i++) {
            GLfloat m = v[i] < 0 ? -v[i] : v[i];
            n += wsprintfA(t + n, m >= 1000000 ? " %s%lue3" : " %s%lu.%03lu", v[i] < 0 ? "-" : "",
                           m >= 1000000 ? (unsigned long)(m < 4e12f ? m / 1000 : 4e9f) : (unsigned long)m,
                           m >= 1000000 ? 0 : (unsigned long)((m - (float)(unsigned long)m) * 1000 + 0.5f));
        }
        note(t);
    }
}

/* the lowest left w x h pixels, top row first */
static void close_up(const char *name, int w, int h)
{
    char t[1000];
    int e = glGetError();
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pix);
    out("GLPROBE: close %s: errors %x %x", name, e, glGetError());
    for (int y = h - 1; y >= 0; y--) {
        int n = wsprintfA(t, "GLPROBE: close %s %2d:", name, y);
        for (int x = 0; x < w; x++) {
            const BYTE *q = pix + (y * w + x) * 4;
            n += wsprintfA(t + n, " %02x%02x%02x", q[0], q[1], q[2]);
        }
        note(t);
    }
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

static void closely(void)
{
    static const BYTE tex[4][4] = { { 255, 0, 0, 255 }, { 0, 255, 0, 128 }, { 0, 0, 255, 64 }, { 200, 200, 200, 0 } };
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, W, 0, H, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glColor3ub(60, 100, 5);
    rect(0, 0, 8, 8, 1, 1);
    close_up("flat", 8, 8);
    glBegin(GL_QUADS);
    glColor3ub(0, 0, 0); glVertex2i(0, 0);
    glColor3ub(100, 255, 30); glVertex2i(16, 0);
    glColor3ub(100, 255, 30); glVertex2i(16, 4);
    glColor3ub(0, 0, 0); glVertex2i(0, 4);
    glEnd();
    close_up("ramp", 16, 4);
    glClearColor(0.235f, 0.39f, 0.02f, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    glClearColor(0, 0, 0, 0);
    close_up("clear", 8, 4);
    glColor3f(1, 1, 1);
    glBegin(GL_TRIANGLES);
    glVertex2f(0.5f, 0.5f); glVertex2f(12.5f, 0.5f); glVertex2f(0.5f, 8.5f);
    glVertex2f(14, 8); glVertex2f(3, 8); glVertex2f(14, 1);
    glEnd();
    close_up("triangles", 16, 10);
    glBegin(GL_LINES);
    glVertex2f(0, 0); glVertex2f(10, 0);
    glVertex2f(0.5f, 2.5f); glVertex2f(9.5f, 6.5f);
    glVertex2f(15.5f, 0.5f); glVertex2f(12.5f, 9.5f);
    glVertex2f(1, 9); glVertex2f(1, 4);
    glVertex2f(9.5f, 9.5f); glVertex2f(5.5f, 7.5f);
    glEnd();
    close_up("lines", 16, 10);
    glLineWidth(3);
    glBegin(GL_LINES);
    glVertex2f(1.5f, 1.5f); glVertex2f(9.5f, 3.5f);
    glVertex2f(13.5f, 1.5f); glVertex2f(12.5f, 8.5f);
    glEnd();
    glLineWidth(1);
    close_up("wide lines", 16, 10);
    glPointSize(1);
    glBegin(GL_POINTS); glVertex2f(1, 1); glVertex2f(3.5f, 1.5f); glVertex2f(5.9f, 1.1f); glEnd();
    glPointSize(2);
    glBegin(GL_POINTS); glVertex2f(1.5f, 6.5f); glVertex2f(5, 6); glEnd();
    glPointSize(3);
    glBegin(GL_POINTS); glVertex2f(9.5f, 6.5f); glVertex2f(14, 6); glEnd();
    glPointSize(1);
    close_up("points", 16, 10);
    glEnable(GL_POINT_SMOOTH);
    glEnable(GL_LINE_SMOOTH);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glPointSize(5);
    glBegin(GL_POINTS); glVertex2f(3.5f, 3.5f); glEnd();
    glPointSize(1);
    glBegin(GL_LINES); glVertex2f(7.5f, 1.5f); glVertex2f(15.5f, 5.5f); glVertex2f(8.5f, 8.5f); glVertex2f(15.5f, 8.5f); glEnd();
    glDisable(GL_POINT_SMOOTH);
    glDisable(GL_LINE_SMOOTH);
    close_up("smooth", 16, 10);
    glBindTexture(GL_TEXTURE_2D, 900);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glEnable(GL_TEXTURE_2D);
    glDisable(GL_BLEND);
    rect(0, 0, 8, 8, 1, 1);
    close_up("nearest", 8, 8);
    glEnable(GL_BLEND);
    glColor3ub(200, 200, 200);
    rect(0, 0, 8, 8, 1, 1);
    close_up("nearest blended", 8, 8);
    glDisable(GL_BLEND);
    glColor3f(1, 1, 1);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    rect(0, 0, 8, 8, 1, 1);
    close_up("linear", 8, 8);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
    rect(0, 0, 8, 8, 1, 1);
    close_up("linear clamped", 8, 8);
    glDisable(GL_TEXTURE_2D);
    glColor4f(1, 0.5f, 0, 0.25f);
    glEnable(GL_POLYGON_STIPPLE);
    static const BYTE st[128] = { 0x0F, 0, 0, 0, 0x33, 0, 0, 0, 0x55, 0, 0, 0, 0x80, 0, 0, 0 };
    glPolygonStipple(st);
    rect(0, 0, 12, 6, 1, 1);
    glDisable(GL_POLYGON_STIPPLE);
    close_up("stipple", 16, 6);
    glEnable(GL_LINE_STIPPLE);
    glLineStipple(2, 0x3353);
    glBegin(GL_LINE_STRIP); glVertex2f(0.5f, 0.5f); glVertex2f(15.5f, 0.5f); glVertex2f(15.5f, 9.5f); glVertex2f(0.5f, 5.5f); glEnd();
    glDisable(GL_LINE_STIPPLE);
    close_up("line stipple", 16, 10);
}

/* ------------------------------------------------------------- speed */

/* for the instruction profiler (tools/qprof): MOV EAX, 4D5250xxh starts
 * phase xx, 0 stops */
#define PHASE(n) __asm__ volatile(".byte 0xB8," #n ",0x50,0x52,0x4D" ::: "eax")

static double now(void)
{
    LARGE_INTEGER t, f;
    QueryPerformanceCounter(&t);
    QueryPerformanceFrequency(&f);
    return (double)t.QuadPart * 1000.0 / (double)f.QuadPart;
}

/* As a game loads a level: new textures, each drawn once, then all of
 * them again and again. */
static void texture_speed(void)
{
    enum { COUNT = 200, SIZE = 128 };
    static GLuint name[COUNT];
    int n, k = 0;
    double t = now(), u = t;
    PHASE(4);
    glEnable(GL_TEXTURE_2D);
    glColor3f(1, 1, 1);
    glGenTextures(COUNT, name);
    for (n = 0; n < COUNT && now() - t < 10000; n++) {
        glBindTexture(GL_TEXTURE_2D, name[n]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, SIZE, SIZE, 0, GL_RGBA, GL_UNSIGNED_BYTE, pix);
        rect(0, 0, 64, 64, 1, 1);
        if (n % 50 == 49) {
            glFinish();
            out("GLPROBE: speed: textures %d to %d: %d us each", n - 49, n + 1, (int)((now() - u) * 20));
            u = now();
        }
    }
    PHASE(5);
    for (t = now(); now() - t < 2000; k++) {
        for (int i = 0; i < n; i++) {
            glBindTexture(GL_TEXTURE_2D, name[i]);
            rect((float)(i % 20) * 16, (float)(i / 20) * 16, (float)(i % 20) * 16 + 16, (float)(i / 20) * 16 + 16, 1, 1);
        }
        SwapBuffers(gdc);
    }
    glFinish();
    out("GLPROBE: speed: %d frames with %d textures in 10 s", (int)(k * 10000.0 / (now() - t)), n);
    PHASE(0);
    glDeleteTextures(n, name);
    glDisable(GL_TEXTURE_2D);
}

static void speed(void)
{
    double t = now();
    int n = 0, k;
    PHASE(1);
    for (; now() - t < 1000; n++)
        for (k = 0; k < 1000; k++)
            glColor4ubv(pix);
    out("GLPROBE: speed: glColor4ubv %d ns", (int)((now() - t) * 1e6 / (1000.0 * n)));
    PHASE(2);
    view2d();
    glDisable(GL_TEXTURE_2D);
    t = now();
    for (n = 0; now() - t < 2000; n++) {
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glBegin(GL_TRIANGLES);
        for (k = 0; k < 1000; k++) {
            float x = (float)(k % 40) * 8, y = (float)(k / 40) * 9;
            glColor3ub((BYTE)k, (BYTE)(k >> 2), (BYTE)n);
            glVertex2f(x, y);
            glVertex2f(x + 7, y);
            glVertex2f(x, y + 8);
        }
        glEnd();
        SwapBuffers(gdc);
    }
    glFinish();
    out("GLPROBE: speed: %d frames of 1000 triangles in 10 s", (int)(n * 10000.0 / (now() - t)));
    PHASE(3);
    t = now();
    for (n = 0; now() - t < 1000; n++) {
        glClear(GL_COLOR_BUFFER_BIT);
        SwapBuffers(gdc);
    }
    glFinish();
    out("GLPROBE: speed: %d empty frames in 10 s", (int)(n * 10000.0 / (now() - t)));
    texture_speed();
}

/* quads of 256 x 192 pixels, many times over */
static void fill_speed(void)
{
    static const struct { const char *what; int tex, lin, z, blend, smooth, persp; } c[] = {
        { "one colour", 0, 0, 0, 0, 0, 0 },        { "Gouraud, depth", 0, 0, 1, 0, 1, 0 },
        { "texture", 1, 0, 0, 0, 0, 0 },           { "texture, depth, perspective", 1, 0, 1, 0, 0, 1 },
        { "bilinear, depth, perspective", 1, 1, 1, 0, 0, 1 },
        { "bilinear, colours, depth, perspective", 1, 1, 1, 0, 1, 1 },
        { "texture, blended", 1, 0, 0, 1, 0, 0 },  { "bilinear, blended, perspective", 1, 1, 1, 1, 0, 1 },
        { "light map: bilinear, multiplied", 1, 1, 1, 2, 0, 1 },
    };
    view3d();
    for (int i = 0; i < 64 * 64 * 4; i++)
        pix[i] = (BYTE)(i * 7 + (i >> 8) * 3);
    glBindTexture(GL_TEXTURE_2D, 901);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, pix);
    glDepthFunc(GL_LEQUAL);
    for (int i = 0; i < (int)(sizeof c / sizeof *c); i++) {
        (c[i].tex ? glEnable : glDisable)(GL_TEXTURE_2D);
        (c[i].z ? glEnable : glDisable)(GL_DEPTH_TEST);
        (c[i].blend ? glEnable : glDisable)(GL_BLEND);
        glBlendFunc(c[i].blend == 2 ? GL_ZERO : GL_SRC_ALPHA, c[i].blend == 2 ? GL_SRC_COLOR : GL_ONE_MINUS_SRC_ALPHA);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, c[i].lin ? GL_LINEAR : GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, c[i].lin ? GL_LINEAR : GL_NEAREST);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glColor3f(1, 1, 1);
        float k = c[i].persp ? 1.25f : 1;       /* the far side: as large on the screen */
        double t = now();
        int n = 0;
        for (; now() - t < 700; n++) {
            glBegin(GL_QUADS);
            if (c[i].smooth) glColor3ub(200, 100, 50);
            glTexCoord2f(0, 0); glVertex3f(-1.6f, -1.2f, -3);
            if (c[i].smooth) glColor3ub(50, 100, 200);
            glTexCoord2f(3, 0); glVertex3f(1.6f * k, -1.2f * k, -3 * k);
            if (c[i].smooth) glColor3ub(100, 250, 20);
            glTexCoord2f(3, 3); glVertex3f(1.6f * k, 1.2f * k, -3 * k);
            if (c[i].smooth) glColor3ub(20, 10, 250);
            glTexCoord2f(0, 3); glVertex3f(-1.6f, 1.2f, -3);
            glEnd();
            glFinish();
        }
        out("GLPROBE: fill: %s: %d thousand pixels a second", c[i].what, (int)(n * 49152.0 / (now() - t)));
    }
    SwapBuffers(gdc);
}

void WINAPI start(void)
{
    const char *a = GetCommandLineA();
    int f = 0, e = 0, d = 0, s = 0, g = 0, k = 0, l = 0, console = 0;
    for (; *a; a++)
        if (*a == '/')
            switch (a[1] & 0xDF) {
            case 'F': f = 1; break;
            case 'E': e = 1; break;
            case 'D': d = 1; break;
            case 'S': s = 1; break;
            case 'G': g = 1; break;
            case 'C': k = 1; break;
            case 'L': l = 1; break;
            case 'X': full = 1; break;
            case 'P': tiles = 1; break;
            case 'R': risky = 1; break;
            case 'T': console = 1; break;
            }
    if (!f && !e && !d && !s && !g && !k && !l)
        f = e = d = s = 1;
    if (!console)
        log_open("GLPROBE", CREATE_ALWAYS);
    WNDCLASSA c;
    memset(&c, 0, sizeof c);
    c.style = CS_OWNDC;
    c.lpfnWndProc = proc;
    c.hInstance = GetModuleHandleA(NULL);
    c.hCursor = LoadCursorA(NULL, IDC_ARROW);
    c.hbrBackground = GetStockObject(BLACK_BRUSH);
    c.lpszClassName = "glprobe";
    RegisterClassA(&c);
    if (full) {
        DEVMODEA m;
        memset(&m, 0, sizeof m);
        m.dmSize = sizeof m;
        m.dmPelsWidth = 640;
        m.dmPelsHeight = 480;
        m.dmBitsPerPel = 16;
        m.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL;
        out("GLPROBE: 640x480x16: %ld", ChangeDisplaySettingsA(&m, CDS_FULLSCREEN));
    }
    win = make_window(full ? 0 : 40, full ? 0 : 40);
    if (f) {
        escapes();
        formats();
        choices();
    }
    if (e)
        order();
    if ((d || s || g || k || l) && start_gl(1)) {
        strings();
        if (g)
            state();
        if (k)
            closely();
        if (d)
            drawing();
        if (s)
            speed();
        if (l)
            fill_speed();
        out("GLPROBE: end: MakeCurrent %d, DeleteContext %d", wglMakeCurrent(NULL, NULL), wglDeleteContext(grc));
    }
    DestroyWindow(win);
    if (full)
        ChangeDisplaySettingsA(NULL, 0);
    out("GLPROBE: done");
    ExitProcess(0);
}
