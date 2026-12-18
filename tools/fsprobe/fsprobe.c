/* FSPROBE.EXE - leaving and regaining full screen on Windows 98 and
 * win98rw: Alt+Tab away from an exclusive 8-bit DirectDraw program and
 * back, a switch from full screen to a window and back, focus, keyboard
 * input and the palette on the screen at each point.
 *
 * Window A is the "game": a popup that takes exclusive mode. Window B is
 * an ordinary task window of a second thread, so that Alt+Tab has
 * somewhere to go. Every message that matters for activation, focus,
 * size, palette and keys is logged in order for both windows, and at
 * each point the probe logs the state: foreground, active and focus
 * windows, minimized, the window rectangle, the display mode,
 * TestCooperativeLevel, IsLost of the surfaces and part of GDI's
 * system palette.
 *
 * The probe needs a driver outside: it writes "@ALTTAB", "@KEY x" and
 * "@SHOT name" lines and waits. The driver sends Alt+Tab or the key, or
 * takes a picture of the screen (tools/fsprobe/fsdrive.py does all
 * three with QEMU's monitor and checks the pictures against the
 * palette). The log goes to C:\FSPROBE.LOG (appended) and the emulator
 * debug console, or the console alone with /T.
 * /B uses 800x600 for full screen instead of 640x480. Without switches
 * the probe takes them from C:\FSPROBE.ARG when that file exists (the
 * Windows 98 StartUp folder passes none).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#include <windows.h>
#include <ddraw.h>
#include <stddef.h>

static HANDLE log_file;
static CRITICAL_SECTION log_cs;
static HWND win_a, win_b;
static DWORD tid_b;
/* IID_IDirectDraw7, here so that the probe needs no dxguid library */
static const GUID iid_dd7 = { 0x15e65ec0, 0x3b9c, 0x11d2, { 0xb9, 0x2f, 0x00, 0x60, 0x97, 0x97, 0xea, 0x5b } };
static IDirectDraw7 *dd;
static IDirectDrawSurface7 *prim, *back;
static IDirectDrawPalette *pal;
static PALETTEENTRY ents[256];
static int mode_w = 640, mode_h = 480;
static volatile LONG act_a, act_b;      /* WM_ACTIVATEAPP counts: TRUE in the low word, FALSE in the high */
static volatile LONG keys_a, keys_b;

void *memset(void *d, int c, size_t n)
{
    char *p = d;
    while (n--)
        *p++ = (char)c;
    return d;
}

static void note(const char *s)
{
    EnterCriticalSection(&log_cs);
    if (log_file) {
        DWORD n;
        WriteFile(log_file, s, (DWORD)lstrlenA(s), &n, NULL);
        WriteFile(log_file, "\r\n", 2, &n, NULL);
        FlushFileBuffers(log_file);
    }
    for (; *s; s++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
    __asm__ volatile("outb %0, $0xe9" :: "a"((char)'\n'));
    LeaveCriticalSection(&log_cs);
}

static void pump(void)
{
    MSG m;
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
}

static void settle(int ms)
{
    for (int t = 0; t < ms; t += 30) {
        pump();
        Sleep(30);
    }
    pump();
}

static void say(const char *what, HRESULT hr)
{
    char s[200];
    wsprintfA(s, "FSPROBE: %s: %08lx", what, (unsigned long)hr);
    note(s);
}

static const char *wname(HWND h)
{
    return !h ? "none" : h == win_a ? "A" : h == win_b ? "B" : "other";
}

/* ---------------------------------------------------------- messages */

static const char *msg_name(UINT m)
{
    switch (m) {
    case WM_ACTIVATEAPP: return "ACTIVATEAPP";
    case WM_ACTIVATE: return "ACTIVATE";
    case WM_NCACTIVATE: return "NCACTIVATE";
    case WM_SETFOCUS: return "SETFOCUS";
    case WM_KILLFOCUS: return "KILLFOCUS";
    case WM_SIZE: return "SIZE";
    case WM_MOVE: return "MOVE";
    case WM_SHOWWINDOW: return "SHOWWINDOW";
    case WM_WINDOWPOSCHANGED: return "WINDOWPOSCHANGED";
    case WM_DISPLAYCHANGE: return "DISPLAYCHANGE";
    case WM_PALETTECHANGED: return "PALETTECHANGED";
    case WM_QUERYNEWPALETTE: return "QUERYNEWPALETTE";
    case WM_SYSCOMMAND: return "SYSCOMMAND";
    case WM_KEYDOWN: return "KEYDOWN";
    case WM_KEYUP: return "KEYUP";
    case WM_SYSKEYDOWN: return "SYSKEYDOWN";
    case WM_SYSKEYUP: return "SYSKEYUP";
    case WM_CHAR: return "CHAR";
    case WM_SYSCHAR: return "SYSCHAR";
    case WM_ENTERSIZEMOVE: return "ENTERSIZEMOVE";
    case WM_ERASEBKGND: return "ERASEBKGND";
    case WM_PAINT: return "PAINT";
    }
    return NULL;
}

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    const char *n = msg_name(m);
    int is_b = GetCurrentThreadId() == tid_b;   /* win_a and win_b are not known during CreateWindow */
    if (n) {
        char s[200];
        if (m == WM_WINDOWPOSCHANGED) {
            WINDOWPOS *p = (WINDOWPOS *)l;
            wsprintfA(s, "FSPROBE: %s %s %d,%d %dx%d flags %lx", is_b ? "B" : "A", n, p->x, p->y, p->cx,
                      p->cy, (unsigned long)p->flags & 0x1FFF);
        } else if (m == WM_ACTIVATE || m == WM_SETFOCUS || m == WM_KILLFOCUS)
            wsprintfA(s, "FSPROBE: %s %s %lx %s", is_b ? "B" : "A", n, (unsigned long)LOWORD(w),
                      wname(m == WM_ACTIVATE ? (HWND)l : (HWND)w));
        else if (m == WM_ACTIVATEAPP)
            wsprintfA(s, "FSPROBE: %s %s %lx %s", is_b ? "B" : "A", n, (unsigned long)w,
                      l == (LPARAM)tid_b ? "thread B" : l == (LPARAM)GetCurrentThreadId() ? "own thread" : "other thread");
        else if (m == WM_SYSCOMMAND)
            wsprintfA(s, "FSPROBE: %s %s %lx", is_b ? "B" : "A", n, (unsigned long)(w & 0xFFF0));
        else if (m == WM_PALETTECHANGED)
            wsprintfA(s, "FSPROBE: %s %s from %s", is_b ? "B" : "A", n, wname((HWND)w));
        else if (m == WM_SIZE || m == WM_DISPLAYCHANGE)
            wsprintfA(s, "FSPROBE: %s %s %lx %dx%d", is_b ? "B" : "A", n, (unsigned long)w, LOWORD(l),
                      HIWORD(l));
        else if (m == WM_MOVE)
            wsprintfA(s, "FSPROBE: %s %s %d,%d", is_b ? "B" : "A", n, (short)LOWORD(l), (short)HIWORD(l));
        else
            wsprintfA(s, "FSPROBE: %s %s %lx", is_b ? "B" : "A", n, (unsigned long)w);
        note(s);
    }
    if (m == WM_ACTIVATEAPP)
        InterlockedExchangeAdd(is_b ? &act_b : &act_a, w ? 1 : 0x10000);
    if (m == WM_CHAR)
        InterlockedIncrement(is_b ? &keys_b : &keys_a);
    if (m == WM_CLOSE)
        return 0;
    return DefWindowProcA(h, m, w, l);
}

/* window B: an ordinary task window on its own thread */
static DWORD WINAPI thread_b(void *arg)
{
    tid_b = GetCurrentThreadId();
    win_b = CreateWindowExA(0, "fsprobe", "FSPROBE other", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 60, 60, 300, 200, NULL,
                            NULL, GetModuleHandleA(NULL), NULL);
    SetEvent((HANDLE)arg);
    MSG m;
    while (GetMessageA(&m, NULL, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
    return 0;
}

/* ------------------------------------------------------------- state */

static void state(const char *tag)
{
    char s[400];
    RECT r;
    GetWindowRect(win_a, &r);
    HWND fg = GetForegroundWindow();
    wsprintfA(s, "FSPROBE: [%s] fg %s active %s focus %s iconic %d visible %d topmost %d rect %d,%d,%d,%d", tag,
              wname(fg), wname(GetActiveWindow()), wname(GetFocus()), IsIconic(win_a) ? 1 : 0,
              IsWindowVisible(win_a) ? 1 : 0, (GetWindowLongA(win_a, GWL_EXSTYLE) & WS_EX_TOPMOST) ? 1 : 0, r.left,
              r.top, r.right, r.bottom);
    note(s);
    HDC dc = GetDC(NULL);
    int w = GetDeviceCaps(dc, HORZRES), hh = GetDeviceCaps(dc, VERTRES), bpp = GetDeviceCaps(dc, BITSPIXEL);
    int rc = GetDeviceCaps(dc, RASTERCAPS);
    PALETTEENTRY se[256];
    UINT got = (rc & RC_PALETTE) ? GetSystemPaletteEntries(dc, 0, 256, se) : 0;
    ReleaseDC(NULL, dc);
    wsprintfA(s, "FSPROBE: [%s] gdi %dx%dx%d", tag, w, hh, bpp);
    if (got == 256) {
        static const int at[] = { 0, 1, 9, 10, 100, 245, 246, 255 };
        char *p = s + lstrlenA(s);
        p += wsprintfA(p, " syspal");
        for (int i = 0; i < 8; i++)
            p += wsprintfA(p, " %d=%02x%02x%02x", at[i], se[at[i]].peRed, se[at[i]].peGreen, se[at[i]].peBlue);
    }
    note(s);
    if (!dd)
        return;
    DDSURFACEDESC2 d = { 0 };
    d.dwSize = sizeof d;
    HRESULT hm = IDirectDraw7_GetDisplayMode(dd, &d);
    wsprintfA(s, "FSPROBE: [%s] dd mode %08lx %lux%lux%lu coop %08lx", tag, (unsigned long)hm,
              (unsigned long)d.dwWidth, (unsigned long)d.dwHeight, (unsigned long)d.ddpfPixelFormat.dwRGBBitCount,
              (unsigned long)IDirectDraw7_TestCooperativeLevel(dd));
    if (prim) {
        char *p = s + lstrlenA(s);
        p += wsprintfA(p, " prim %08lx", (unsigned long)IDirectDrawSurface7_IsLost(prim));
        if (back)
            wsprintfA(p, " back %08lx", (unsigned long)IDirectDrawSurface7_IsLost(back));
    }
    note(s);
}

/* --------------------------------------------------- driver requests */

static void wait_for(volatile LONG *v, LONG old, int ms)
{
    for (int t = 0; t < ms && *v == old; t += 30) {
        pump();
        Sleep(30);
    }
}

static void shot(const char *name)
{
    char s[100];
    settle(300);
    wsprintfA(s, "@SHOT %s", name);
    note(s);
    settle(2500);
}

/* Alt+Tab from the driver; returns once window A heard WM_ACTIVATEAPP
 * (either way) or after 20 s */
static void alt_tab(const char *tag)
{
    char s[100];
    LONG a = act_a;
    wsprintfA(s, "@ALTTAB %s", tag);
    note(s);
    wait_for(&act_a, a, 20000);
    if (act_a == a)
        note("FSPROBE: no WM_ACTIVATEAPP for A within 20 s");
    settle(1500);
}

static void key(const char *k, volatile LONG *count)
{
    char s[100];
    LONG c = *count;
    wsprintfA(s, "@KEY %s", k);
    note(s);
    wait_for(count, c, 8000);
    settle(500);
    wsprintfA(s, "FSPROBE: key %s: A chars %ld B chars %ld", k, (long)keys_a, (long)keys_b);
    note(s);
}

/* ---------------------------------------------------------- drawing */

static void make_palette(void)
{
    for (int i = 0; i < 256; i++) {
        ents[i].peRed = (BYTE)i;
        ents[i].peGreen = (BYTE)(i * 3);
        ents[i].peBlue = (BYTE)(255 - i);
        ents[i].peFlags = 0;
    }
}

/* 16x16 blocks, index = row * 16 + column */
static HRESULT draw_blocks(IDirectDrawSurface7 *s, int w, int h)
{
    DDSURFACEDESC2 d = { 0 };
    d.dwSize = sizeof d;
    HRESULT hr = IDirectDrawSurface7_Lock(s, NULL, &d, DDLOCK_WAIT | DDLOCK_WRITEONLY, NULL);
    if (hr)
        return hr;
    for (int y = 0; y < h; y++) {
        BYTE *p = (BYTE *)d.lpSurface + y * d.lPitch;
        int row = y * 16 / h;
        for (int x = 0; x < w; x++)
            p[x] = (BYTE)(row * 16 + x * 16 / w);
    }
    return IDirectDrawSurface7_Unlock(s, NULL);
}

static void release_surfaces(void)
{
    if (back) {
        IDirectDrawSurface7_Release(back);
        back = NULL;
    }
    if (prim) {
        IDirectDrawSurface7_Release(prim);
        prim = NULL;
    }
}

static int full_screen(const char *tag)
{
    char s[100];
    wsprintfA(s, "%s: exclusive", tag);
    say(s, IDirectDraw7_SetCooperativeLevel(dd, win_a, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN | DDSCL_ALLOWREBOOT));
    wsprintfA(s, "%s: SetDisplayMode %dx%dx8", tag, mode_w, mode_h);
    HRESULT hr = IDirectDraw7_SetDisplayMode(dd, mode_w, mode_h, 8, 0, 0);
    say(s, hr);
    if (hr)
        return 0;
    DDSURFACEDESC2 d = { 0 };
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX;
    d.dwBackBufferCount = 1;
    wsprintfA(s, "%s: primary with one back buffer", tag);
    hr = IDirectDraw7_CreateSurface(dd, &d, &prim, NULL);
    say(s, hr);
    if (hr)
        return 0;
    DDSCAPS2 c = { DDSCAPS_BACKBUFFER, 0, 0, { 0 } };
    say("GetAttachedSurface", IDirectDrawSurface7_GetAttachedSurface(prim, &c, &back));
    if (!pal)
        say("CreatePalette", IDirectDraw7_CreatePalette(dd, DDPCAPS_8BIT | DDPCAPS_ALLOW256, ents, &pal, NULL));
    say("SetPalette", IDirectDrawSurface7_SetPalette(prim, pal));
    say("draw back", draw_blocks(back, mode_w, mode_h));
    say("Flip", IDirectDrawSurface7_Flip(prim, NULL, DDFLIP_WAIT));
    say("draw back", draw_blocks(back, mode_w, mode_h));
    return 1;
}

static void windowed(const char *tag)
{
    char s[100];
    release_surfaces();
    wsprintfA(s, "%s: RestoreDisplayMode", tag);
    say(s, IDirectDraw7_RestoreDisplayMode(dd));
    wsprintfA(s, "%s: normal", tag);
    say(s, IDirectDraw7_SetCooperativeLevel(dd, win_a, DDSCL_NORMAL));
    settle(500);
    state("after normal");
    SetWindowLongA(win_a, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
    SetWindowPos(win_a, HWND_NOTOPMOST, 100, 80, 360, 300, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
    settle(500);
    DDSURFACEDESC2 d = { 0 };
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS;
    d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    say("windowed primary", IDirectDraw7_CreateSurface(dd, &d, &prim, NULL));
    IDirectDrawClipper *c = NULL;
    say("CreateClipper", IDirectDraw7_CreateClipper(dd, 0, &c, NULL));
    if (c) {
        IDirectDrawClipper_SetHWnd(c, 0, win_a);
        if (prim)
            say("SetClipper", IDirectDrawSurface7_SetClipper(prim, c));
        IDirectDrawClipper_Release(c);
    }
    if (prim) {
        DDBLTFX fx = { 0 };
        fx.dwSize = sizeof fx;
        fx.dwFillColor = 0;
        RECT r;
        GetClientRect(win_a, &r);
        MapWindowPoints(win_a, NULL, (POINT *)&r, 2);
        say("fill client", IDirectDrawSurface7_Blt(prim, &r, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx));
    }
}

/* ---------------------------------------------------------- sequence */

static void run(void)
{
    say("DirectDrawCreateEx", DirectDrawCreateEx(NULL, (void **)&dd, &iid_dd7, NULL));
    if (!dd)
        return;
    make_palette();
    state("start");

    /* 1. full screen, then Alt+Tab away and back */
    if (!full_screen("1"))
        goto out;
    settle(500);
    state("full screen");
    shot("full");
    /* GDI over the flipped chain: a fill in the window's top left block
     * and an erase of the whole window. Which page does GDI draw on? */
    HDC dc = GetDC(win_a);
    RECT r0 = { 0, 0, mode_w / 16, mode_h / 16 };
    FillRect(dc, &r0, GetStockObject(WHITE_BRUSH));
    ReleaseDC(win_a, dc);
    shot("gdi-fill");
    InvalidateRect(win_a, NULL, TRUE);
    UpdateWindow(win_a);
    shot("gdi-erase");
    say("1: draw back", draw_blocks(back, mode_w, mode_h));
    say("1: Flip", IDirectDrawSurface7_Flip(prim, NULL, DDFLIP_WAIT));
    shot("flip-after-gdi");
    say("1: draw back", draw_blocks(back, mode_w, mode_h));
    alt_tab("away");
    state("away");
    say("away: Restore primary", IDirectDrawSurface7_Restore(prim));
    say("away: Flip", IDirectDrawSurface7_Flip(prim, NULL, 0));
    DDSURFACEDESC2 d = { 0 };
    d.dwSize = sizeof d;
    HRESULT hr = IDirectDrawSurface7_Lock(back, NULL, &d, DDLOCK_WAIT, NULL);
    say("away: Lock back", hr);
    if (!hr)
        IDirectDrawSurface7_Unlock(back, NULL);
    state("away after calls");
    shot("away");
    key("x", &keys_b);
    alt_tab("back");
    state("back");
    say("back: Restore primary", IDirectDrawSurface7_Restore(prim));
    state("back restored");
    say("back: draw primary", draw_blocks(prim, mode_w, mode_h));
    shot("back");                       /* the palette, without a SetPalette or SetEntries */
    say("back: draw back", draw_blocks(back, mode_w, mode_h));
    say("back: Flip", IDirectDrawSurface7_Flip(prim, NULL, DDFLIP_WAIT));
    shot("back-flip");
    key("g", &keys_a);

    /* 2. a window, Alt+Tab away and back in it */
    windowed("2");
    state("windowed");
    shot("windowed");
    alt_tab("away-windowed");
    state("away windowed");
    alt_tab("back-windowed");
    state("back windowed");
    key("w", &keys_a);

    /* 3. full screen again from the window */
    release_surfaces();
    SetWindowLongA(win_a, GWL_STYLE, WS_POPUP | WS_VISIBLE);
    SetWindowPos(win_a, NULL, 0, 0, mode_w, mode_h, SWP_FRAMECHANGED | SWP_NOZORDER);
    if (!full_screen("3"))
        goto out;
    settle(500);
    state("full screen again");
    shot("full2");

    /* 4. leave exclusive mode with the surfaces still there */
    say("4: normal with surfaces", IDirectDraw7_SetCooperativeLevel(dd, win_a, DDSCL_NORMAL));
    settle(500);
    state("normal with surfaces");
    say("4: RestoreDisplayMode", IDirectDraw7_RestoreDisplayMode(dd));
    settle(500);
    state("after RestoreDisplayMode");
    shot("left");
out:
    release_surfaces();
    if (pal) {
        IDirectDrawPalette_Release(pal);
        pal = NULL;
    }
    IDirectDraw7_Release(dd);
    dd = NULL;
    settle(500);
    state("released");
    shot("released");
}

static int has(const char *cmd, const char *sw)
{
    for (const char *p = cmd; *p; p++)
        if ((*p == '/' || *p == '-') && (p[1] | 32) == *sw)
            return 1;
    return 0;
}

void __stdcall start(void)
{
    const char *cmd = GetCommandLineA();
    static char arg[64];
    HANDLE af = CreateFileA("C:\\FSPROBE.ARG", GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (af != INVALID_HANDLE_VALUE) {
        DWORD n = 0;
        ReadFile(af, arg, sizeof arg - 1, &n, NULL);
        CloseHandle(af);
        cmd = arg;
    }
    InitializeCriticalSection(&log_cs);
    if (!has(cmd, "t")) {
        log_file = CreateFileA("C:\\FSPROBE.LOG", GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, NULL);
        if (log_file == INVALID_HANDLE_VALUE)
            ExitProcess(2);
        SetFilePointer(log_file, 0, NULL, FILE_END);
        Sleep(2500);
    }
    if (has(cmd, "b")) {
        mode_w = 800;
        mode_h = 600;
    }
    note("FSPROBE: start");
    WNDCLASSA wc = { 0 };
    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.hbrBackground = GetStockObject(BLACK_BRUSH);
    wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
    wc.lpszClassName = "fsprobe";
    RegisterClassA(&wc);
    HANDLE ev = CreateEventA(NULL, TRUE, FALSE, NULL);
    DWORD tid;
    CloseHandle(CreateThread(NULL, 0, thread_b, ev, 0, &tid));
    WaitForSingleObject(ev, 5000);
    settle(300);
    win_a = CreateWindowExA(0, "fsprobe", "FSPROBE game", WS_POPUP | WS_VISIBLE, 0, 0, mode_w, mode_h, NULL, NULL,
                            wc.hInstance, NULL);
    SetForegroundWindow(win_a);
    SetFocus(win_a);
    settle(500);
    run();
    PostThreadMessageA(tid_b, WM_QUIT, 0, 0);
    DestroyWindow(win_a);
    pump();
    note("FSPROBE: done");
    ExitProcess(0);
}
