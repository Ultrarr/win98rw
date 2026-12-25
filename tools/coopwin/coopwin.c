/* COOPWIN.EXE - SetCooperativeLevel with focus and device windows, Windows
 * 98 and win98rw: what each combination of the flags answers, the windows
 * of the program after it, who has the focus, the messages of the window
 * that DirectDraw makes, and going away to another program and back. The
 * log goes to C:\COOPWIN.LOG (appended) and the emulator's debug console,
 * or to the console alone with /T; two logs can be compared line by line.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#define INITGUID
#define DIRECTDRAW_VERSION 0x0700
#include <windows.h>
#include <ddraw.h>
#include "../../tests/lib/probe.h"

static char line[400];
#define SAY(...) do { wsprintfA(line, "COOPWIN: " __VA_ARGS__); note(line); } while (0)

static HWND one, two;
static IDirectDraw7 *dd;
static int quiet = 1, all;              /* all: every message is logged */

static const char *name(HWND h)
{
    static char b[4][40];
    static int i;
    if (!h)
        return "0";
    if (h == one || h == two)
        return h == one ? "one" : "two";
    char *s = b[i++ & 3];
    GetClassNameA(h, s, sizeof b[0]);
    return s;
}

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (all)
        SAY("   %s gets %x %x %x", name(h), m, w, (int)l);
    else if (!quiet && (m == WM_ACTIVATEAPP || m == WM_ACTIVATE || m == WM_SETFOCUS || m == WM_KILLFOCUS ||
                        m == WM_DISPLAYCHANGE || m == WM_SIZE || m == WM_MOVE || m == WM_SHOWWINDOW))
        SAY("   %s msg %x %x", name(h), m, w);
    return DefWindowProcA(h, m, w, l);
}

static void settle(void)
{
    MSG m;
    for (int i = 0; i < 10; i++) {
        while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
        Sleep(20);
    }
}

static BOOL CALLBACK show(HWND h, LPARAM l)
{
    RECT r;
    char t[40];
    GetWindowRect(h, &r);
    GetWindowTextA(h, t, sizeof t);
    SAY("   window %s '%s' style %x ex %x %d,%d-%d,%d owner %s visible %d", name(h), t, (int)GetWindowLongA(h, GWL_STYLE),
        (int)GetWindowLongA(h, GWL_EXSTYLE), (int)r.left, (int)r.top, (int)r.right, (int)r.bottom,
        name(GetWindow(h, GW_OWNER)), IsWindowVisible(h));
    return TRUE;
}

static void windows(const char *when)
{
    settle();
    SAY("  %s: foreground %s active %s focus %s screen %dx%d", when, name(GetForegroundWindow()), name(GetActiveWindow()),
        name(GetFocus()), GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
    EnumThreadWindows(GetCurrentThreadId(), show, 0);
}

static void level(HWND h, DWORD flags)
{
    SAY(" level %s %x: %x", name(h), (int)flags, (int)IDirectDraw7_SetCooperativeLevel(dd, h, flags));
}

static void mode(void) { SAY(" mode: %x", (int)IDirectDraw7_SetDisplayMode(dd, 800, 600, 16, 0, 0)); }

static void chain(void)
{
    DDSURFACEDESC2 d;
    ZeroMemory(&d, sizeof d);
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    d.dwBackBufferCount = 1;
    d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX;
    IDirectDrawSurface7 *s = NULL;
    HRESULT hr = IDirectDraw7_CreateSurface(dd, &d, &s, NULL);
    SAY(" flipping chain: %x, flip %x", (int)hr, s ? (int)IDirectDrawSurface7_Flip(s, NULL, DDFLIP_WAIT) : 0);
    if (s)
        IDirectDrawSurface7_Release(s);
}

/* two new windows, the first in front, and a new DirectDraw object */
static void begin(const char *what)
{
    if (IsWindow(one))
        DestroyWindow(one);
    if (IsWindow(two))
        DestroyWindow(two);
    HINSTANCE inst = GetModuleHandleA(NULL);
    one = CreateWindowExA(0, "coopwin", "one", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 40, 200, 150, NULL, NULL, inst, NULL);
    two = CreateWindowExA(0, "coopwin", "two", WS_POPUP | WS_VISIBLE, 300, 40, 200, 150, NULL, NULL, inst, NULL);
    SetForegroundWindow(one);
    settle();
    SAY("case %s", what);
    quiet = 0;
    DirectDrawCreateEx(NULL, (void **)&dd, &IID_IDirectDraw7, NULL);
}

static void end(void)
{
    IDirectDraw7_Release(dd);
    windows("released");
    quiet = 1;
}

#define FOCUS DDSCL_SETFOCUSWINDOW
#define FULL (DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN)
#define MAKE (DDSCL_CREATEDEVICEWINDOW | FULL)
#define DEVICE (DDSCL_SETDEVICEWINDOW | FULL)

static void odd_flags(void)
{
    static const struct { int win; DWORD flags; } t[] = {
        { 0, 0x80 }, { 1, 0x88 }, { 1, 0x91 }, { 1, 0x180 }, { 1, 0x300 }, { 1, 0x200 }, { 1, 0x280 },
        { 1, 0x210 }, { 1, 0x208 }, { 1, 0x108 }, { 1, 0x80 }, { 2, 0x80 }, { 0, 0x80 }, { 1, 0x480 },
        { 0, 0x200 }, { 0, 0x100 }, { 0, 0x311 }, { 1, 0x311 },
    };
    begin("odd flags");
    for (int i = 0; i < (int)(sizeof t / sizeof *t); i++)
        level(t[i].win == 1 ? one : t[i].win ? two : NULL, t[i].flags);
    end();
}

static void messages(void)
{
    static const WORD m[] = { WM_MOUSEMOVE, WM_LBUTTONDOWN, WM_LBUTTONUP, WM_LBUTTONDBLCLK, WM_RBUTTONDOWN, WM_RBUTTONUP,
                              WM_MBUTTONDOWN, WM_MBUTTONUP, WM_MOUSEWHEEL, WM_KEYDOWN, WM_KEYUP, WM_CHAR, WM_SYSKEYDOWN,
                              WM_SYSKEYUP, WM_MOUSEACTIVATE, WM_SETCURSOR, WM_SYSCOMMAND, WM_COMMAND, WM_ACTIVATEAPP,
                              WM_ACTIVATE, WM_SETFOCUS, WM_CLOSE, WM_USER };
    begin("messages of DirectDraw's window");
    level(one, FOCUS);
    level(NULL, MAKE);
    settle();
    HWND d = FindWindowA("DirectDrawDeviceWnd", NULL);
    SAY(" class style %x cursor %x", (int)GetClassLongA(d, GCL_STYLE), (int)GetClassLongA(d, GCL_HCURSOR));
    for (int i = 0; i < (int)(sizeof m / sizeof *m); i++) {
        WPARAM w = 0x41;
        LPARAM l = 0x50005;
        switch (m[i]) {
        case WM_SYSCOMMAND: w = SC_SCREENSAVE; break;
        case WM_ACTIVATEAPP: case WM_ACTIVATE: w = 1; break;
        case WM_SETCURSOR: w = (WPARAM)d; l = HTCLIENT | WM_MOUSEMOVE << 16; break;
        case WM_MOUSEACTIVATE: w = (WPARAM)one; l = HTCLIENT | WM_LBUTTONDOWN << 16; break;
        }
        all = 1;
        LRESULT r = SendMessageA(d, m[i], w, l);
        all = 0;
        SAY(" send %x: %x, there %d, foreground %s focus %s", m[i], (int)r, IsWindow(d) != 0, name(GetForegroundWindow()),
            name(GetFocus()));
        settle();
    }
    level(NULL, DDSCL_NORMAL);
    end();
}

static void away_and_back(void)
{
    begin("another program comes up");
    level(one, FOCUS);
    level(NULL, MAKE);
    mode();
    SAY(" started %d", WinExec("REGEDIT.EXE", SW_SHOW) > 31);
    Sleep(1500);
    windows("away");
    SAY(" test: %x", (int)IDirectDraw7_TestCooperativeLevel(dd));
    if (IsIconic(one))
        ShowWindow(one, SW_RESTORE);
    SetForegroundWindow(one);
    windows("back");
    SAY(" test: %x", (int)IDirectDraw7_TestCooperativeLevel(dd));
    level(NULL, DDSCL_NORMAL);
    end();
}

void __stdcall start(void)
{
    const char *p = GetCommandLineA();
    int console = 0;
    for (; *p; p++)
        if (*p == '/' && (p[1] == 'T' || p[1] == 't'))
            console = 1;
    if (!console)
        log_open("COOPWIN", OPEN_ALWAYS);
    WNDCLASSA wc;
    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "coopwin";
    RegisterClassA(&wc);

    begin("focus window, then DirectDraw's own");
    level(one, FOCUS);
    windows("focus");
    level(NULL, MAKE);
    windows("made");
    mode();
    windows("mode");
    chain();
    level(NULL, MAKE);
    windows("made again");
    level(NULL, FULL);
    SAY(" restore: %x", (int)IDirectDraw7_RestoreDisplayMode(dd));
    level(NULL, DDSCL_NORMAL);
    windows("normal");
    level(NULL, MAKE);
    end();

    begin("released while exclusive");
    level(one, FOCUS);
    level(NULL, MAKE);
    mode();
    end();

    begin("all in one call");
    level(one, FOCUS | MAKE);
    windows("made");
    level(one, DDSCL_NORMAL);
    end();

    begin("no focus window");
    level(NULL, MAKE);
    level(one, MAKE);
    end();

    begin("focus window, then plain exclusive");
    level(one, FOCUS);
    level(one, FULL);
    windows("exclusive");
    level(two, FULL);
    level(one, DDSCL_NORMAL);
    end();

    begin("focus window, exclusive on the other");
    level(one, FOCUS);
    level(two, FULL);
    windows("exclusive");
    end();

    begin("focus window, then a device window");
    level(one, FOCUS);
    level(two, DEVICE);
    windows("device");
    level(one, DDSCL_NORMAL);
    end();

    begin("a device window alone");
    level(two, DDSCL_SETDEVICEWINDOW);
    level(two, DEVICE);
    end();

    odd_flags();

    begin("focus window while exclusive");
    level(one, FULL);
    level(two, FOCUS);
    level(one, FOCUS);
    end();

    begin("DirectDraw's window, then plain exclusive");
    level(one, FOCUS);
    level(NULL, MAKE);
    level(one, FULL);
    windows("exclusive");
    level(NULL, DDSCL_NORMAL);
    windows("normal");
    end();

    messages();
    away_and_back();
    SAY("done");
    ExitProcess(0);
}
