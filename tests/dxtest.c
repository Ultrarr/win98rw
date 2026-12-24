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
static int banked_only;         /* /B: W16BANK.DRV, a banked driver without CreateSurface */
static int plane_area;          /* /A with /B: a mini-VDD (TESTVXD) keeps the VGA 4-plane area */
static int fills_only;          /* /F: only the fills and lines on the driver's screen, on either OS */
static int from_second;         /* /2: the checks in a second program, this one starts the driver */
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
    if (on_w98rw) {
        /* in one piece: a line of another program's GDI32 in the middle of
         * a result hides it from scripts/test-qemu.sh */
        HANDLE me = GetCurrentThread();
        int prio = GetThreadPriority(me);
        SetThreadPriority(me, THREAD_PRIORITY_TIME_CRITICAL);
        for (const char *p = s; *p; p++)
            __asm__ volatile("outb %0, $0xe9" :: "a"(*p));
        SetThreadPriority(me, prio);
    }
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
    char b[320];   /* failure text plus its source path and line */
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
#define CHECK(cond, ...) do { check_no++; if (!(cond)) fail_at(check_no, __FILE__, __LINE__, __VA_ARGS__); } while (0)
#define HR(call, want) do { HRESULT hr_ = (call); check_no++; if (hr_ != (want)) fail_hr(check_no, __FILE__, __LINE__, #call, hr_, want); } while (0)

static void fail_at(int n, const char *file, int line, const char *fmt, ...)
{
    char b[200];
    va_list ap;
    va_start(ap, fmt);
    wvsprintfA(b, fmt, ap);
    va_end(ap);
    note("FAIL %d (%s:%d): %s", n, file, line, b);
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

static void fail_hr(int n, const char *file, int line, const char *what, HRESULT got, HRESULT want)
{
    fail_at(n, file, line, "%s returned %x, want %x", what, (unsigned)got, (unsigned)want);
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
        if (!(caps & ~(DDSCAPS_SYSTEMMEMORY | DDSCAPS_VIDEOMEMORY)))
            d.ddsCaps.dwCaps |= DDSCAPS_OFFSCREENPLAIN;     /* without a kind only the screen's format is taken */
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
    /* Win98 SE: the address comes back without DDSD_LPSURFACE in dwFlags */
    CHECK(d.lpSurface && !(d.dwFlags & DDSD_LPSURFACE), "Lock flags %lx", d.dwFlags);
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

/* Both programs use the same surface helpers and check counter. */
#include "dxtest/objects.inc"
#include "dxtest/blits.inc"
#include "dxtest/clip.inc"
#include "dxtest/flip.inc"
#include "dxtest/palette.inc"
#include "dxtest/vram.inc"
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
#include "dxtest/hal_memory.inc"
#include "dxtest/hal_caps.inc"
#include "dxtest/hal_brushes.inc"
#include "dxtest/hal_modes.inc"
#include "dxtest/hal.inc"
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
static volatile int other_saw;
static DWORD WINAPI other_thread(LPVOID ev)
{
    other = CreateWindowExA(0, "dxtest", "other", WS_OVERLAPPEDWINDOW, 60, 60, 200, 120,
                            NULL, NULL, GetModuleHandleA(NULL), NULL);
    ShowWindow(other, SW_SHOWNOACTIVATE);
    SetEvent((HANDLE)ev);
    MSG m;
    while (GetMessageA(&m, NULL, 0, 0)) {
        if (!m.hwnd && m.message == WM_APP) {     /* activate the other window from this thread */
            SetForegroundWindow(other);
            other_saw = got_activateapp;
            SetEvent((HANDLE)m.lParam);
            continue;
        }
        DispatchMessageA(&m);
    }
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
    /* the other thread activates its window (Ctrl+Esc opens the shell's
     * Start menu this way): the full-screen program has had
     * WM_ACTIVATEAPP(FALSE), and the desktop's mode is back, by the time
     * that thread's SetForegroundWindow returns, so what it draws next
     * (a menu placed on the screen) sees the desktop */
    got_activateapp = -1;
    other_saw = -2;
    HANDLE done = CreateEventA(NULL, FALSE, FALSE, NULL);
    PostThreadMessageA(tid, WM_APP, 0, (LPARAM)done);
    for (int i = 0; i < 500 && WaitForSingleObject(done, 10) != WAIT_OBJECT_0; i++)
        pump();
    CloseHandle(done);
    CHECK(other_saw == 0, "WM_ACTIVATEAPP(FALSE) before another thread's SetForegroundWindow returns: %d", other_saw);
    CHECK(IsIconic(win), "the full-screen window is minimized when another thread activates");
    ShowWindow(win, SW_RESTORE);
    SetForegroundWindow(win);
    pump();
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    HR(IDirectDraw_GetDisplayMode(dd, &d), DD_OK);
    CHECK(d.dwWidth == 640 && d.ddpfPixelFormat.dwRGBBitCount == 16, "the program's mode after the second switch: %ux%u",
          (unsigned)d.dwWidth, (unsigned)d.ddpfPixelFormat.dwRGBBitCount);
    PostThreadMessageA(tid, WM_QUIT, 0, 0);
    WaitForSingleObject(t, 5000);
    CloseHandle(t);
    CloseHandle(ev);
    IDirectDraw4_Release(dd4);
    IDirectDrawSurface_Release(p);
    note("Alt+Tab checks done");
}

#ifdef DXTEST_HAL
/* GDI gives a display driver its colours through SetPalette, as Windows
 * 98 does: a Mach64's DAC is not reached through the VGA ports in the
 * driver's modes. W16RECT.DRV counts the calls (escape 7018h). */
static void t_driver_palette(void)
{
    HDC dc = GetDC(NULL);
    WORD r[5], r2[5];
    if (ExtEscape(dc, 0x7018, 0, NULL, sizeof r, (LPSTR)r) <= 0 || GetDeviceCaps(dc, BITSPIXEL) != 8) {
        ReleaseDC(NULL, dc);
        return;                     /* not W16RECT.DRV at 8 bpp */
    }
    CHECK(r[0] > 0, "GDI gave the display driver no SetPalette call");
    struct { WORD ver, n; PALETTEENTRY e[20]; } lp = { 0x300, 20, { { 0 } } };
    for (int i = 0; i < 20; i++) {
        lp.e[i].peRed = 0x12; lp.e[i].peGreen = 0x34; lp.e[i].peBlue = (BYTE)(0x40 + i);
        lp.e[i].peFlags = PC_NOCOLLAPSE;
    }
    HPALETTE pal = CreatePalette((LOGPALETTE *)&lp);
    HPALETTE old = SelectPalette(dc, pal, FALSE);
    UINT n = RealizePalette(dc);
    CHECK(ExtEscape(dc, 0x7018, 0, NULL, sizeof r2, (LPSTR)r2) > 0 && r2[0] > r[0],
          "a realized palette (%u colours) did not reach the driver: SetPalette calls %u -> %u", n, r[0], r2[0]);
    /* the colours red first (a COLORREF), as ATI BASE shows them */
    if (r2[1] >= 10 && r2[1] < 246)
        CHECK((r2[3] & 0xFF) == 0x12 && (r2[3] >> 8) == 0x34 && (r2[4] & 0xFF) >= 0x40 && (r2[4] & 0xFF) < 0x54,
              "SetPalette colour %04x%04x is not red, green, blue", r2[4], r2[3]);
    note("driver palette: %u SetPalette calls, the last from %u, %u colours", r2[0], r2[1], r2[2]);
    SelectPalette(dc, old, FALSE);
    RealizePalette(dc);
    DeleteObject(pal);
    ReleaseDC(NULL, dc);
}
#endif

#ifdef DXTEST_HAL
/* /2: as on the desktop, where the shell has enabled the display driver
 * and a game changes the mode. This program's window has started the
 * driver; the checks run in a second HALTEST. Returns its exit code. */
static int second_program(const char *cmd)
{
    char line[300];
    int n = 0;
    for (const char *p = cmd; *p && n < (int)sizeof line - 1; p++) {
        if (p > cmd && p[-1] == ' ' && p[0] == '/' && p[1] == '2' && (!p[2] || p[2] == ' ')) {
            p++;
            continue;
        }
        line[n++] = *p;
    }
    line[n] = 0;
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    CHECK(CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi), "start %s", line);
    DWORD code = 1;
    while (MsgWaitForMultipleObjects(1, &pi.hProcess, FALSE, INFINITE, QS_ALLINPUT) == WAIT_OBJECT_0 + 1)
        pump();
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return (int)code;
}
#endif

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
        if ((p == cmd || p[-1] == ' ') && p[0] == '/' && (p[1] | 32) == 'b' && (!p[2] || p[2] == ' '))
            banked_only = 1;
        if ((p == cmd || p[-1] == ' ') && p[0] == '/' && (p[1] | 32) == 'f' && (!p[2] || p[2] == ' '))
            fills_only = 1;
        if ((p == cmd || p[-1] == ' ') && p[0] == '/' && (p[1] | 32) == 'a' && (!p[2] || p[2] == ' '))
            plane_area = 1;
        if ((p == cmd || p[-1] == ' ') && p[0] == '/' && p[1] == '2' && (!p[2] || p[2] == ' '))
            from_second = 1;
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
    if (from_second) {
        int code = second_program(cmd);
        CHECK(code == 0, "the second program ended with code %d", code);
        DestroyWindow(win);
        note("from a second program: PASS");
        finish(0);
    }
    {
        if (fills_only) {
            if (on_w98rw)
                t_moved_bitmaps();      /* by GDI32's own exports */
            t_driver_brushes();
            DestroyWindow(win);
            note("fills and lines: PASS");
            finish(0);
        }
        /* Before t_hal's object: an initialized object fixes the
         * creation mode of the others. */
        if (gamma_only)
            t_gamma_caps(1, 1);
        if (on_w98rw && !gamma_only && !video_only && !nonlocal_only && !banked_only)
            t_driver_palette(), t_moved_bitmaps(), t_driver_brushes();
        HR(DirectDrawCreate(NULL, &dd, NULL), DD_OK);
        t_hal(dd);
        CHECK(IDirectDraw_Release(dd) == 0, "DirectDraw object still referenced");
        if (hal_seen > 0 && GetModuleHandleA("W16THAL.DLL") && !gamma_only && !video_only && !nonlocal_only &&
            !banked_only) {
            t_gdi_change();
            t_emulation();
            t_hardware_only();
        }
        DestroyWindow(win);
        const char *what = hal_seen < 0 ? "DirectDraw" :
                           hal_seen ? "HAL of the display driver" : "no HAL of the display driver";
        note("%s, %d checks: PASS", gamma_only ? "primary gamma" : video_only ? "offscreen video memory" :
             nonlocal_only ? "nonlocal video memory" : banked_only ? "banked display driver" : what, check_no);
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
    t_static_colours();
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
    t_coop_window();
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
    t_normal_palette(dd);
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
    t_gdi_palette8();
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
