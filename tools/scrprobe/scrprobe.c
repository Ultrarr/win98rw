/* SCRPROBE.EXE - who has the screen, on Windows 98 and win98rw. Questions about full-screen programs:
 *
 * /P  Does the primary surface stay valid when a program leaves
 *     exclusive mode in the desktop's own mode? A flip chain and an
 *     offscreen surface in video memory go through
 *     SetCooperativeLevel(NORMAL), RestoreDisplayMode and exclusive mode
 *     again, with and without a SetDisplayMode to the desktop's mode.
 * /C  Does the mouse pointer show in what a program reads from the
 *     screen? The primary is filled with one colour and read back with
 *     Lock, Blt and GetPixel while the pointer is over it, and the
 *     pointer is moved over what the program draws. On Windows 98 a
 *     pointer drawn by software needs SwCursor=1 in [display] of
 *     SYSTEM.INI.
 * /B  When does the taskbar go behind a window that covers the screen,
 *     and when does it come back? An active window grows and shrinks, an
 *     inactive one grows, a window loses its caption.
 *
 * /S  Which sizes count as the whole screen for that, and what does it
 *     change when another window is active?
 *
 * /K  What keeps the user in a program? Alt+Tab, Ctrl+Esc and Alt+Esc
 *     are pressed from outside (tools/scrprobe/keys.py) at each "PRESS",
 *     plain, with SPI_SETSCREENSAVERRUNNING, with a keyboard hook that
 *     eats every key, with hot keys, and while another process has the
 *     parameter set and after it ended without clearing it.
 *
 * /D  The same in DirectDraw's exclusive mode, with and without
 *     DDSCL_ALLOWREBOOT and with the hook.
 *
 * /A  Where does Alt+Tab go when the program's window is the only one? A
 *     plain window, one that covers the screen, and exclusive mode in the
 *     desktop's and in another mode; the messages the window gets.
 *
 * All but /K, /D and /A without a switch. The log goes to C:\SCRPROBE.LOG and the
 * emulator's debug console, or the console alone with /T. The switches
 * come from C:\SCRPROBE.ARG when there are none (WIN.INI's run= passes
 * none). Only /K, /D and /A need a driver outside.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#define DIRECTINPUT_VERSION 0x300
#include <windows.h>
#include <ddraw.h>
#include <dinput.h>
#include <stddef.h>

static const GUID iid_dd7 = { 0x15e65ec0, 0x3b9c, 0x11d2, { 0xb9, 0x2f, 0x00, 0x60, 0x97, 0x97, 0xea, 0x5b } };
static HANDLE log_file;
static HWND win;
static IDirectDraw7 *dd;
static int sw, sh;

void *memset(void *d, int c, size_t n)
{
    char *p = d;
    while (n--)
        *p++ = (char)c;
    return d;
}

static void note(const char *s)
{
    if (log_file) {
        DWORD n;
        WriteFile(log_file, s, (DWORD)lstrlenA(s), &n, NULL);
        WriteFile(log_file, "\r\n", 2, &n, NULL);
        FlushFileBuffers(log_file);
    }
    for (; *s; s++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
    __asm__ volatile("outb %0, $0xe9" :: "a"((char)'\n'));
}

static void say(const char *what, HRESULT hr)
{
    char s[200];
    wsprintfA(s, "SCRPROBE: %s: %08lx", what, (unsigned long)hr);
    note(s);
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
    for (DWORD t = GetTickCount(); GetTickCount() - t < (DWORD)ms; Sleep(20))
        pump();
}

static HWND make(const char *title, DWORD style, int x, int y, int w, int h)
{
    return CreateWindowExA(0, "ScrProbe", title, style | WS_VISIBLE, x, y, w, h, NULL, NULL, GetModuleHandleA(NULL), NULL);
}

/* ------------------------------------------------------- the surfaces */

static IDirectDrawSurface7 *prim, *back, *off;

static IDirectDrawSurface7 *surface(DWORD caps, int w, int h, int backs)
{
    DDSURFACEDESC2 d = { 0 };
    IDirectDrawSurface7 *s = NULL;
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | (w ? DDSD_WIDTH | DDSD_HEIGHT : 0) | (backs ? DDSD_BACKBUFFERCOUNT : 0);
    d.dwWidth = (DWORD)w;
    d.dwHeight = (DWORD)h;
    d.dwBackBufferCount = (DWORD)backs;
    d.ddsCaps.dwCaps = caps;
    HRESULT hr = IDirectDraw7_CreateSurface(dd, &d, &s, NULL);
    if (hr)
        say("CreateSurface", hr);
    return s;
}

static HRESULT fill(IDirectDrawSurface7 *s, DWORD c)
{
    DDBLTFX fx = { 0 };
    fx.dwSize = sizeof fx;
    fx.dwFillColor = c;
    return IDirectDrawSurface7_Blt(s, NULL, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx);
}

/* the byte at x, y; -1 when the surface cannot be locked */
static int peek(IDirectDrawSurface7 *s, int x, int y)
{
    DDSURFACEDESC2 d = { 0 };
    d.dwSize = sizeof d;
    if (IDirectDrawSurface7_Lock(s, NULL, &d, DDLOCK_WAIT, NULL))
        return -1;
    int v = ((BYTE *)d.lpSurface)[y * d.lPitch + x];
    IDirectDrawSurface7_Unlock(s, NULL);
    return v;
}

static void surfaces(const char *when)
{
    char s[300];
    wsprintfA(s, "SCRPROBE: %s: IsLost primary %08lx back %08lx offscreen %08lx, coop %08lx, bytes %d %d %d", when,
              prim ? IDirectDrawSurface7_IsLost(prim) : 1, back ? IDirectDrawSurface7_IsLost(back) : 1,
              off ? IDirectDrawSurface7_IsLost(off) : 1, IDirectDraw7_TestCooperativeLevel(dd), prim ? peek(prim, 300, 200) : -2,
              back ? peek(back, 300, 200) : -2, off ? peek(off, 10, 10) : -2);
    note(s);
}

static void drop(void)
{
    if (off) IDirectDrawSurface7_Release(off);
    if (back) IDirectDrawSurface7_Release(back);
    if (prim) IDirectDrawSurface7_Release(prim);
    off = back = prim = NULL;
}

/* how: 1 SetDisplayMode to the desktop's mode, 2 leave with the odd page
 * on the screen, 4 RestoreDisplayMode before NORMAL, 8 no back buffer */
static void leave(const char *name, int how)
{
    char s[120];
    wsprintfA(s, "SCRPROBE: == %s", name);
    note(s);
    if (IDirectDraw7_SetCooperativeLevel(dd, win, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN)) {
        note("SCRPROBE: no exclusive mode");
        return;
    }
    HDC dc = GetDC(NULL);
    int bpp = GetDeviceCaps(dc, BITSPIXEL);
    ReleaseDC(NULL, dc);
    if (how & 1)
        say("SetDisplayMode, the desktop's", IDirectDraw7_SetDisplayMode(dd, sw, sh, bpp, 0, 0));
    if (how & 8)
        prim = surface(DDSCAPS_PRIMARYSURFACE, 0, 0, 0);
    else {
        prim = surface(DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX, 0, 0, 1);
        DDSCAPS2 c = { DDSCAPS_BACKBUFFER, 0, 0, { 0 } };
        if (prim)
            IDirectDrawSurface7_GetAttachedSurface(prim, &c, &back);
    }
    off = surface(DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY, 64, 64, 0);
    if (prim) fill(prim, 0x11111111);
    if (back) fill(back, 0x22222222);
    if (off) fill(off, 0x33333333);
    if ((how & 2) && prim)
        say("Flip", IDirectDrawSurface7_Flip(prim, NULL, DDFLIP_WAIT));
    surfaces("exclusive");
    if (how & 4) {
        say("RestoreDisplayMode", IDirectDraw7_RestoreDisplayMode(dd));
        surfaces("after RestoreDisplayMode, exclusive");
    }
    say("NORMAL", IDirectDraw7_SetCooperativeLevel(dd, win, DDSCL_NORMAL));
    surfaces("normal");
    settle(400);
    surfaces("normal, messages handled");
    say("RestoreDisplayMode", IDirectDraw7_RestoreDisplayMode(dd));
    surfaces("after RestoreDisplayMode");
    if (back)
        say("Flip in normal mode", IDirectDrawSurface7_Flip(prim, NULL, DDFLIP_WAIT));
    if (prim)
        say("Restore primary", IDirectDrawSurface7_Restore(prim));
    surfaces("restored");
    say("exclusive again", IDirectDraw7_SetCooperativeLevel(dd, win, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN));
    surfaces("exclusive again");
    drop();
    say("NORMAL", IDirectDraw7_SetCooperativeLevel(dd, win, DDSCL_NORMAL));
    settle(400);
}

/* surfaces made in normal mode, then exclusive mode for the first time,
 * then SetDisplayMode to the mode that is already set */
static void enter(void)
{
    note("SCRPROBE: == surfaces from normal mode");
    HDC dc = GetDC(NULL);
    int bpp = GetDeviceCaps(dc, BITSPIXEL);
    ReleaseDC(NULL, dc);
    say("NORMAL", IDirectDraw7_SetCooperativeLevel(dd, win, DDSCL_NORMAL));
    prim = surface(DDSCAPS_PRIMARYSURFACE, 0, 0, 0);
    off = surface(DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY, 64, 64, 0);
    if (prim) fill(prim, 0x11111111);
    if (off) fill(off, 0x33333333);
    surfaces("normal");
    say("exclusive", IDirectDraw7_SetCooperativeLevel(dd, win, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN));
    surfaces("exclusive");
    say("RestoreAllSurfaces", IDirectDraw7_RestoreAllSurfaces(dd));
    if (prim) fill(prim, 0x11111111);
    if (off) fill(off, 0x33333333);
    surfaces("restored");
    say("SetDisplayMode, the desktop's", IDirectDraw7_SetDisplayMode(dd, sw, sh, bpp, 0, 0));
    surfaces("the mode set again");
    say("exclusive once more", IDirectDraw7_SetCooperativeLevel(dd, win, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN));
    surfaces("exclusive once more");
    drop();
    say("NORMAL", IDirectDraw7_SetCooperativeLevel(dd, win, DDSCL_NORMAL));
    settle(400);
}

static void part_primary(void)
{
    enter();
    leave("flip chain, no SetDisplayMode", 0);
    leave("flip chain, SetDisplayMode", 1);
    leave("flip chain flipped once, SetDisplayMode", 1 | 2);
    leave("flip chain, RestoreDisplayMode first", 1 | 4);
    leave("one page, SetDisplayMode", 1 | 8);
}

/* -------------------------------------------------------- the pointer */

#define PX 200
#define PY 150

/* pixels of the 48x48 square at the pointer that do not hold c */
static int others(IDirectDrawSurface7 *s, int x0, int y0, BYTE c)
{
    DDSURFACEDESC2 d = { 0 };
    int n = 0;
    d.dwSize = sizeof d;
    if (IDirectDrawSurface7_Lock(s, NULL, &d, DDLOCK_WAIT | DDLOCK_READONLY, NULL))
        return -1;
    for (int y = 0; y < 48; y++)
        for (int x = 0; x < 48; x++)
            n += ((BYTE *)d.lpSurface)[(y0 + y) * d.lPitch + x0 + x] != c;
    IDirectDrawSurface7_Unlock(s, NULL);
    return n;
}

static void count(const char *what, int n)
{
    char s[160];
    wsprintfA(s, "SCRPROBE: %s: %d", what, n);
    note(s);
}

static void pointer(const char *name, int excl)
{
    char s[120];
    wsprintfA(s, "SCRPROBE: == pointer, %s", name);
    note(s);
    if (IDirectDraw7_SetCooperativeLevel(dd, win, excl ? DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN : DDSCL_NORMAL))
        return;
    prim = surface(DDSCAPS_PRIMARYSURFACE, 0, 0, 0);
    off = surface(DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY, 48, 48, 0);
    if (!prim || !off) {
        drop();
        return;
    }
    RECT sq = { PX - 8, PY - 8, PX + 40, PY + 40 };
    settle(300);
    fill(prim, 0x55555555);
    SetCursorPos(PX, PY);
    settle(200);
    count("Lock right after the pointer came", others(prim, sq.left, sq.top, 0x55));
    say("Blt to memory", IDirectDrawSurface7_Blt(off, NULL, prim, &sq, DDBLT_WAIT, NULL));
    count("Blt to memory", others(off, 0, 0, 0x55));
    fill(off, 0);
    say("BltFast to memory", IDirectDrawSurface7_BltFast(off, 0, 0, prim, &sq, DDBLTFAST_WAIT));
    count("BltFast to memory", others(off, 0, 0, 0x55));
    HDC dc = NULL;
    if (!IDirectDrawSurface7_GetDC(prim, &dc)) {
        COLORREF bg = GetPixel(dc, sq.left, sq.top);
        int n = 0;
        for (int i = 0; i < 48 * 48; i++)
            n += GetPixel(dc, sq.left + i % 48, sq.top + i / 48) != bg;
        IDirectDrawSurface7_ReleaseDC(prim, dc);
        count("GetPixel", n);
    }
    settle(200);
    /* drawn under the pointer, then the pointer moves away */
    fill(prim, 0x66666666);
    SetCursorPos(PX + 200, PY);
    settle(200);
    count("filled under the pointer, the pointer gone", others(prim, sq.left, sq.top, 0x66));
    SetCursorPos(PX, PY);
    settle(200);
    DDSURFACEDESC2 d = { 0 };
    d.dwSize = sizeof d;
    if (!IDirectDrawSurface7_Lock(prim, NULL, &d, DDLOCK_WAIT, NULL)) {
        for (int y = 0; y < 48; y++)
            for (int x = 0; x < 48; x++)
                ((BYTE *)d.lpSurface)[(sq.top + y) * d.lPitch + sq.left + x] = 0x77;
        IDirectDrawSurface7_Unlock(prim, NULL);
    }
    SetCursorPos(PX + 200, PY);
    settle(200);
    count("locked and drawn under the pointer, the pointer gone", others(prim, sq.left, sq.top, 0x77));
    drop();
    IDirectDraw7_SetCooperativeLevel(dd, win, DDSCL_NORMAL);
}

static void part_pointer(void)
{
    pointer("normal mode", 0);
    pointer("exclusive mode", 1);
}

/* -------------------------------------------------------- the taskbar */

static HWND bar;
static POINT at;            /* a point of the taskbar */

/* bit 0: the bar is what shows there; bit 1: it is topmost */
static int bar_state(void)
{
    HWND h = WindowFromPoint(at);
    while (h && h != bar && (GetWindowLongA(h, GWL_STYLE) & WS_CHILD))
        h = GetParent(h);
    return (h == bar) | ((GetWindowLongA(bar, GWL_EXSTYLE) & WS_EX_TOPMOST) ? 2 : 0);
}

/* after a change: the bar at once, and every change of it in 2.5 s */
static void watch(const char *what)
{
    static const char *const names[] = { "covered", "in front", "covered, topmost", "in front, topmost" };
    char s[300];
    int was = bar_state();
    DWORD t = GetTickCount();
    int n = wsprintfA(s, "SCRPROBE: %s: %s", what, names[was]);
    while (GetTickCount() - t < 2500) {
        pump();
        int k = bar_state();
        if (k != was && n < 200) {
            DWORD ms = GetTickCount() - t;
            n += wsprintfA(s + n, "; within %s ms %s", ms < 150 ? "150" : ms < 600 ? "600" : "2500", names[k]);
            was = k;
        }
        Sleep(10);
    }
    note(s);
}

static void part_bar(void)
{
    RECT r;
    note("SCRPROBE: == taskbar");
    bar = FindWindowA("Shell_TrayWnd", NULL);
    if (!bar || !GetWindowRect(bar, &r))
        return;
    at.x = (r.left + r.right) / 2;
    at.y = (r.top + r.bottom) / 2;
    HWND a = make("grows", WS_POPUP, 50, 50, 200, 150);
    SetForegroundWindow(a);
    watch("small active window");
    SetWindowPos(a, NULL, 0, 0, sw, sh, SWP_NOZORDER);
    watch("it grows to the screen");
    SetWindowPos(a, NULL, 50, 50, 200, 150, SWP_NOZORDER);
    watch("it shrinks");
    MoveWindow(a, 0, 0, sw, sh, TRUE);
    watch("MoveWindow to the screen");
    MoveWindow(a, 0, 0, sw, sh - 1, TRUE);
    watch("one row less");
    MoveWindow(a, -4, -4, sw + 8, sh + 8, TRUE);
    watch("larger than the screen");
    SetWindowPos(a, NULL, 50, 50, 200, 150, SWP_NOZORDER);
    watch("small again");
    HWND b = make("other", WS_OVERLAPPEDWINDOW, 300, 60, 200, 150);
    SetForegroundWindow(b);
    settle(300);
    SetWindowPos(a, NULL, 0, 0, sw, sh, SWP_NOZORDER | SWP_NOACTIVATE);
    watch("an inactive window grows");
    SetForegroundWindow(a);
    watch("it is activated");
    SetForegroundWindow(b);
    watch("the other is activated");
    DestroyWindow(a);
    ShowWindow(b, SW_MAXIMIZE);
    watch("a maximized window");
    SetWindowLongA(b, GWL_STYLE, WS_POPUP | WS_VISIBLE | WS_MAXIMIZE);
    SetWindowPos(b, NULL, 0, 0, sw, sh, SWP_NOZORDER | SWP_FRAMECHANGED);
    watch("the maximized one without a frame, to the screen");
    ShowWindow(b, SW_HIDE);
    watch("hidden");
    ShowWindow(b, SW_SHOW);
    watch("shown");
    DestroyWindow(b);
    watch("destroyed");
    b = make("caption", WS_OVERLAPPEDWINDOW, 60, 60, 200, 150);
    SetForegroundWindow(b);
    settle(300);
    SetWindowPos(b, NULL, 0, 0, sw, sh, SWP_NOZORDER);
    watch("a window with a caption grows to the screen");
    DestroyWindow(b);
    a = make("topmost", WS_POPUP, 50, 50, 200, 150);
    SetForegroundWindow(a);
    settle(300);
    SetWindowPos(a, HWND_TOPMOST, 0, 0, sw, sh, 0);
    watch("topmost and to the screen");
    SetWindowPos(a, HWND_NOTOPMOST, 50, 50, 200, 150, 0);
    watch("back");
    DestroyWindow(a);
}

/* which sizes count, and what another active window changes */
static void part_sizes(void)
{
    static const char *const names[] = { "one row less", "one column less", "from row 1", "the work area", "exactly the screen" };
    RECT wa, r;
    char s[100];
    note("SCRPROBE: == taskbar, sizes");
    bar = FindWindowA("Shell_TrayWnd", NULL);
    if (!bar || !GetWindowRect(bar, &r))
        return;
    at.x = (r.left + r.right) / 2;
    at.y = (r.top + r.bottom) / 2;
    SystemParametersInfoA(SPI_GETWORKAREA, 0, &wa, 0);
    HWND a = make("sizes", WS_POPUP, 50, 50, 200, 150);
    SetForegroundWindow(a);
    settle(300);
    for (int i = 0; i < 5; i++) {
        if (i == 3)
            MoveWindow(a, wa.left, wa.top, wa.right - wa.left, wa.bottom - wa.top, TRUE);
        else
            MoveWindow(a, 0, i == 2, sw - (i == 1), sh - (i == 0) - (i == 2), TRUE);
        wsprintfA(s, "small, then %s", names[i]);
        watch(s);
        if (i < 4) {
            MoveWindow(a, 50, 50, 200, 150, TRUE);
            settle(400);
        }
    }
    MoveWindow(a, 0, 0, sw, sh - 30, TRUE);
    watch("the screen, then 30 rows less");
    MoveWindow(a, 0, 0, sw, sh, TRUE);
    settle(400);
    SetForegroundWindow(FindWindowA("Progman", NULL));
    watch("the desktop is activated");
    SetForegroundWindow(a);
    watch("the window again");
    ShowWindow(a, SW_MINIMIZE);
    watch("minimized");
    ShowWindow(a, SW_RESTORE);
    watch("restored");
    HWND b = make("other", WS_OVERLAPPEDWINDOW, 300, 60, 200, 150);
    SetForegroundWindow(b);
    watch("a new small window");
    SetForegroundWindow(bar);
    watch("the bar is activated");
    SetForegroundWindow(b);
    watch("the small window again");
    ShowWindow(b, SW_MINIMIZE);
    watch("the small window minimized");
    SetForegroundWindow(b);
    ShowWindow(b, SW_RESTORE);
    SetWindowPos(b, NULL, 200, 200, 100, 100, SWP_NOZORDER);
    watch("the small window moved");
    SetWindowPos(a, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    watch("the large window at the bottom");
    DestroyWindow(b);
    watch("the small window destroyed");
    DestroyWindow(a);
    watch("all destroyed");
}

/* ------------------------------------------------------------ the keys */

static HHOOK hook;
static HWND focus;              /* a child of win that has the keys, or NULL */
static int eat_all;             /* or Tab and Esc only */
static char eaten[200];         /* the keys the hook saw, + down, - up, ! eaten */

static LRESULT CALLBACK eat(int code, WPARAM w, LPARAM l)
{
    int all = eat_all || w == VK_TAB || w == VK_ESCAPE;
    int n = lstrlenA(eaten);
    if (n < 180)
        wsprintfA(eaten + n, " %02x%s%s%s", w, l < 0 ? "-" : "+", code < 0 ? "?" : code == HC_NOREMOVE ? "p" : "", all ? "!" : "");
    return code < 0 || !all ? CallNextHookEx(hook, code, w, l) : 1;
}

static void keys(const char *what)
{
    static const char *const names[] = { "alt-tab", "ctrl-esc", "alt-esc" };
    char s[500], t[40];
    for (int i = 0; i < 3; i++) {
        SetForegroundWindow(win);
        if (focus)
            SetFocus(focus);
        settle(400);
        eaten[0] = 0;
        int got = 0;
        wsprintfA(s, "SCRPROBE: PRESS %s", names[i]);
        note(s);
        HWND other = NULL;
        for (DWORD t0 = GetTickCount(); GetTickCount() - t0 < 1800; Sleep(10)) {
            MSG m;
            while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
                if (m.message == WM_HOTKEY || (m.message >= WM_KEYFIRST && m.message <= WM_KEYLAST && (m.wParam == VK_TAB || m.wParam == VK_ESCAPE)))
                    got = (int)m.message;
                DispatchMessageA(&m);
            }
            if (GetForegroundWindow() != win)
                other = GetForegroundWindow();
        }
        t[0] = 0;
        if (other)
            GetClassNameA(other, t, sizeof t);
        BOOL on = 7;
        SystemParametersInfoA(SPI_GETSCREENSAVERRUNNING, 0, &on, 0);
        wsprintfA(s, "SCRPROBE: %s, %s: %s %s, key message %x, hook%s, running %d", what, names[i],
                  other ? "left for" : "stays", t, got, eaten[0] ? eaten : " not called", on);
        note(s);
        if (other && i == 1) {          /* the Start menu goes */
            keybd_event(VK_ESCAPE, 1, 0, 0);
            keybd_event(VK_ESCAPE, 1, KEYEVENTF_KEYUP, 0);
            settle(300);
        }
    }
}

/* is the parameter set? SPI_GETSCREENSAVERRUNNING always answers no */
static int locked(void)
{
    BOOL was = 7;
    SystemParametersInfoA(SPI_SETSCREENSAVERRUNNING, FALSE, &was, 0);
    if (was)
        SystemParametersInfoA(SPI_SETSCREENSAVERRUNNING, TRUE, NULL, 0);
    return was;
}

/* does DirectInput set it for a device that a program has for itself? */
static void devices(HWND other)
{
    static const DWORD how[] = { DISCL_NONEXCLUSIVE | DISCL_FOREGROUND, DISCL_NONEXCLUSIVE | DISCL_BACKGROUND,
                                 DISCL_EXCLUSIVE | DISCL_FOREGROUND, DISCL_EXCLUSIVE | DISCL_BACKGROUND };
    static const char *const names[] = { "shared, foreground", "shared, background", "exclusive, foreground", "exclusive, background" };
    IDirectInputA *di;
    if (DirectInputCreateA(GetModuleHandleA(NULL), 0x300, &di, NULL)) {
        note("SCRPROBE: no DirectInput");
        return;
    }
    for (int i = 0; i < 8; i++) {
        IDirectInputDeviceA *d;
        char s[200];
        int n = wsprintfA(s, "SCRPROBE: %s %s:", i < 4 ? "mouse" : "keyboard", names[i & 3]);
        SetForegroundWindow(win);
        settle(300);
        if (IDirectInput_CreateDevice(di, i < 4 ? &GUID_SysMouse : &GUID_SysKeyboard, &d, NULL))
            continue;
        IDirectInputDevice_SetDataFormat(d, i < 4 ? &c_dfDIMouse : &c_dfDIKeyboard);
        n += wsprintfA(s + n, " set %08lx", (unsigned long)IDirectInputDevice_SetCooperativeLevel(d, win, how[i & 3]));
        n += wsprintfA(s + n, " (keys held %d)", locked());
        n += wsprintfA(s + n, ", acquire %lx", (unsigned long)IDirectInputDevice_Acquire(d));
        n += wsprintfA(s + n, " (%d)", locked());
        SetForegroundWindow(other);
        settle(300);
        n += wsprintfA(s + n, ", other window (%d)", locked());
        SetForegroundWindow(win);
        settle(300);
        n += wsprintfA(s + n, ", back (%d)", locked());
        n += wsprintfA(s + n, ", acquire %lx", (unsigned long)IDirectInputDevice_Acquire(d));
        n += wsprintfA(s + n, " (%d)", locked());
        IDirectInputDevice_Unacquire(d);
        n += wsprintfA(s + n, ", unacquire (%d)", locked());
        IDirectInputDevice_Acquire(d);
        IDirectInputDevice_Release(d);
        wsprintfA(s + n, ", released acquired (%d)", locked());
        note(s);
    }
    IDirectInput_Release(di);
}

static void running(BOOL set)
{
    char s[100];
    BOOL was = 7;
    BOOL ok = SystemParametersInfoA(SPI_SETSCREENSAVERRUNNING, set, &was, 0);
    wsprintfA(s, "SCRPROBE: SPI_SETSCREENSAVERRUNNING %d: %d, was %d", set, ok, was);
    note(s);
}

/* the same in exclusive mode, by DDRAW.DLL */
static void part_exclusive_keys(void)
{
    static const DWORD how[] = { DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN | DDSCL_ALLOWREBOOT };
    note("SCRPROBE: == keys in exclusive mode");
    HWND b = make("other", WS_OVERLAPPEDWINDOW, 300, 200, 250, 150);
    for (int i = 0; i < 4; i++) {
        char s[100];
        HWND child = NULL;
        win = make("SCRPROBE", WS_POPUP, 0, 0, sw, sh);
        SetForegroundWindow(win);
        settle(300);
        if (DirectDrawCreateEx(NULL, (void **)&dd, &iid_dd7, NULL))
            break;
        HRESULT hr = IDirectDraw7_SetCooperativeLevel(dd, win, how[i & 1]);
        settle(300);
        wsprintfA(s, "SCRPROBE: exclusive%s: %lx, parameter %d", i & 1 ? ", ALLOWREBOOT" : "", (unsigned long)hr, locked());
        note(s);
        if (i == 2) {                   /* Need for Speed II SE */
            eat_all = 0;
            hook = SetWindowsHookExA(WH_KEYBOARD, eat, NULL, 0);
        }
        if (i == 3) {
            child = CreateWindowExA(0, "ScrProbe", "child", WS_CHILD | WS_VISIBLE, 0, 0, sw, sh, win, NULL, GetModuleHandleA(NULL), NULL);
            SetFocus(child);
        }
        focus = child;
        keys(i == 3 ? "exclusive, focus in a child" : i == 2 ? "exclusive, hook for Tab and Esc" : i ? "exclusive, ALLOWREBOOT" : "exclusive");
        focus = NULL;
        IDirectDraw7_SetCooperativeLevel(dd, win, how[0]);
        say("exclusive once more, parameter", locked());
        if (i == 2)
            UnhookWindowsHookEx(hook);
        SetForegroundWindow(b);
        settle(500);
        say("another window active, parameter", locked());
        SetForegroundWindow(win);
        settle(500);
        say("back, parameter", locked());
        IDirectDraw7_SetCooperativeLevel(dd, win, DDSCL_NORMAL);
        say("normal mode, parameter", locked());
        IDirectDraw7_Release(dd);
        DestroyWindow(win);
        settle(300);
    }
    DestroyWindow(b);
}

static void part_keys(void)
{
    note("SCRPROBE: == keys");
    HWND b = make("other", WS_OVERLAPPEDWINDOW, 300, 200, 250, 150);
    win = make("SCRPROBE", WS_POPUP, 0, 0, sw, sh);
    devices(b);
    keys("plain");
    running(TRUE);
    keys("parameter set");
    SetForegroundWindow(b);
    settle(300);
    running(FALSE);
    keys("cleared");
    for (int i = 0; i < 4; i++) {       /* Need for Speed II SE: the last */
        static const char *const names[] = { "hook, all keys", "hook, Tab and Esc", "hook for every thread, all keys",
                                             "hook for every thread, Tab and Esc" };
        eat_all = !(i & 1);
        hook = SetWindowsHookExA(WH_KEYBOARD, eat, NULL, i < 2 ? GetCurrentThreadId() : 0);
        keys(hook ? names[i] : "no hook");
        UnhookWindowsHookEx(hook);
    }
    say("RegisterHotKey alt-tab", RegisterHotKey(win, 1, MOD_ALT, VK_TAB));
    say("RegisterHotKey ctrl-esc", RegisterHotKey(win, 2, MOD_CONTROL, VK_ESCAPE));
    say("RegisterHotKey alt-esc", RegisterHotKey(win, 3, MOD_ALT, VK_ESCAPE));
    keys("hot keys");
    for (int i = 1; i < 4; i++)
        UnregisterHotKey(win, i);
    char cmd[MAX_PATH + 8];
    STARTUPINFOA si = { sizeof si };
    PROCESS_INFORMATION pi;
    GetModuleFileNameA(NULL, cmd, MAX_PATH);
    lstrcatA(cmd, " /X");
    if (CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        settle(1500);
        keys("another process has it set");
        WaitForSingleObject(pi.hProcess, 20000);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        keys("that process ended");
        running(FALSE);
    }
    DestroyWindow(b);
    DestroyWindow(win);
}

static WNDPROC alone_old;
static LRESULT CALLBACK alone_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_ACTIVATEAPP || m == WM_ACTIVATE || m == WM_SIZE || m == WM_SYSCOMMAND || m == WM_KILLFOCUS || m == WM_SETFOCUS ||
        m == WM_SYSKEYUP || m == WM_KEYUP || m == WM_DISPLAYCHANGE) {
        char s[100];
        wsprintfA(s, "SCRPROBE:   message %x %x %lx", m, w, (unsigned long)(m == WM_SIZE || m == WM_ACTIVATE ? 0 : l));
        note(s);
    }
    return CallWindowProcA(alone_old, h, m, w, l);
}

/* Alt+Tab with no other window to go to */
static void part_alone(void)
{
    static const char *const kinds[] = { "a window", "a window over the screen", "exclusive, the desktop's mode", "exclusive, another mode" };
    note("SCRPROBE: == alone");
    for (int i = 0; i < 4; i++) {
        char s[200], c[40];
        win = i ? make("SCRPROBE", WS_POPUP, 0, 0, sw, sh) : make("SCRPROBE", WS_OVERLAPPEDWINDOW, 100, 100, 300, 200);
        SetForegroundWindow(win);
        settle(300);
        dd = NULL;
        if (i >= 2) {
            if (DirectDrawCreateEx(NULL, (void **)&dd, &iid_dd7, NULL))
                break;
            say("exclusive", IDirectDraw7_SetCooperativeLevel(dd, win, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN));
            if (i == 3)
                say("SetDisplayMode", IDirectDraw7_SetDisplayMode(dd, 640, 480, 16, 0, 0));
            settle(500);
        }
        alone_old = (WNDPROC)SetWindowLongA(win, GWL_WNDPROC, (LONG)alone_proc);
        for (int j = 0; j < 4; j++) {
            wsprintfA(s, "SCRPROBE: %s, press %d", kinds[i], j + 1);
            note(s);
            note("SCRPROBE: PRESS alt-tab");
            settle(2500);
            HWND f = GetForegroundWindow();
            c[0] = 0;
            if (f)
                GetClassNameA(f, c, sizeof c);
            wsprintfA(s, "SCRPROBE: in front %s, active %d, minimized %d, visible %d, parameter %d", f == win ? "the window" : f ? c : "nothing",
                      GetActiveWindow() == win, IsIconic(win), IsWindowVisible(win), locked());
            note(s);
        }
        SetWindowLongA(win, GWL_WNDPROC, (LONG)alone_old);
        if (dd) {
            IDirectDraw7_SetCooperativeLevel(dd, win, DDSCL_NORMAL);
            IDirectDraw7_Release(dd);
        }
        DestroyWindow(win);
        settle(500);
    }
}

static int has(const char *c, char k)
{
    for (; *c; c++)
        if ((*c == '/' || *c == '-') && (c[1] | 32) == k)
            return 1;
    return 0;
}

void __stdcall start_(void) __asm__("_start@0");
void __stdcall start_(void)
{
    static char arg[64];
    const char *c = GetCommandLineA();
    if (*c == '"')
        for (c++; *c && *c != '"'; c++) ;
    while (*c && *c != ' ')
        c++;
    if (has(c, 'x')) {          /* the other process of /K */
        SystemParametersInfoA(SPI_SETSCREENSAVERRUNNING, TRUE, NULL, 0);
        Sleep(12000);
        ExitProcess(0);
    }
    HANDLE f = CreateFileA("C:\\SCRPROBE.ARG", GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f != INVALID_HANDLE_VALUE) {
        DWORD n;
        ReadFile(f, arg, sizeof arg - 1, &n, NULL);
        CloseHandle(f);
        if (!has(c, 'p') && !has(c, 'c') && !has(c, 'b') && !has(c, 's') && !has(c, 'k') && !has(c, 'd') && !has(c, 'a'))
            c = arg;
    }
    if (!has(c, 't')) {
        log_file = CreateFileA("C:\\SCRPROBE.LOG", GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL);
        if (log_file == INVALID_HANDLE_VALUE)
            log_file = NULL;
    }
    int all = !has(c, 'p') && !has(c, 'c') && !has(c, 'b') && !has(c, 's') && !has(c, 'k') && !has(c, 'd') && !has(c, 'a');
    WNDCLASSA wc = { 0 };
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.hbrBackground = GetStockObject(LTGRAY_BRUSH);
    wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
    wc.lpszClassName = "ScrProbe";
    RegisterClassA(&wc);
    note("SCRPROBE: start");
    settle(4000);               /* the shell comes up */
    sw = GetSystemMetrics(SM_CXSCREEN);
    sh = GetSystemMetrics(SM_CYSCREEN);
    if (all || has(c, 'b'))
        part_bar();
    if (all || has(c, 's'))
        part_sizes();
    if (has(c, 'k'))
        part_keys();
    if (has(c, 'd'))
        part_exclusive_keys();
    if (has(c, 'a'))
        part_alone();
    if (all || has(c, 'p') || has(c, 'c')) {
        win = make("SCRPROBE", WS_POPUP, 0, 0, sw, sh);
        SetForegroundWindow(win);
        SetFocus(win);
        settle(500);
        HRESULT hr = DirectDrawCreateEx(NULL, (void **)&dd, &iid_dd7, NULL);
        if (hr)
            say("DirectDrawCreateEx", hr);
        else {
            if (all || has(c, 'p'))
                part_primary();
            if (all || has(c, 'c'))
                part_pointer();
            IDirectDraw7_Release(dd);
        }
        DestroyWindow(win);
        settle(300);
    }
    note("SCRPROBE: done");
    ExitProcess(0);
}
