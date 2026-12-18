/* LOSTPROBE.EXE - lost surfaces on Windows 98 and win98rw: which
 * surfaces IsLost reports after Alt+Tab away from an exclusive
 * DirectDraw program and back, in a mode of its own and in the
 * desktop's mode, what the calls on a lost surface return, what Restore
 * and RestoreAllSurfaces return, what a restored surface holds, a mode
 * change made by the program itself, a surface that outlives its
 * DirectDraw object, and the free video memory before, during and after
 * all of it, including after a process that ends without releasing its
 * surfaces.
 *
 * Window A is the "game" (exclusive mode); window B is an ordinary task
 * window of a second thread, so that Alt+Tab has somewhere to go. The
 * probe needs a driver outside for Alt+Tab: it writes "@ALTTAB" and
 * "@SHOT name" lines on the debug console and waits (tools/fsprobe/
 * fsdrive.py answers both with QEMU's monitor). The probe runs itself
 * again as child processes: /M measures the free video memory in a
 * fresh process, /L ends without releasing surfaces in an 800x600x8
 * mode of its own, /K the same in the desktop's mode.
 *
 * The log goes to C:\LOSTPROBE.LOG (appended) and the emulator debug
 * console, or the console alone with /T. Without switches the probe
 * takes them from C:\LOSTPROBE.ARG when that file exists (the
 * Windows 98 StartUp folder passes none).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#include <windows.h>
#include <ddraw.h>
#include <stddef.h>

static HANDLE log_file;
static CRITICAL_SECTION log_cs;
static int to_console;
static HWND win_a, win_b;
static DWORD tid_b;
static const GUID iid_dd7 = { 0x15e65ec0, 0x3b9c, 0x11d2, { 0xb9, 0x2f, 0x00, 0x60, 0x97, 0x97, 0xea, 0x5b } };
static IDirectDraw7 *dd;
static volatile LONG act_a;             /* WM_ACTIVATEAPP to A: TRUE in the low word, FALSE in the high */

void *memset(void *d, int c, size_t n)
{
    char *p = d;
    while (n--)
        *p++ = (char)c;
    return d;
}

static void open_log(void)
{
    if (to_console)
        return;
    log_file = CreateFileA("C:\\LOSTPROBE.LOG", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (log_file == INVALID_HANDLE_VALUE)
        ExitProcess(2);
    SetFilePointer(log_file, 0, NULL, FILE_END);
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
    wsprintfA(s, "LOSTPROBE: %s: %08lx", what, (unsigned long)hr);
    note(s);
}

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_ACTIVATEAPP && GetCurrentThreadId() != tid_b) {
        char s[80];
        wsprintfA(s, "LOSTPROBE: A ACTIVATEAPP %lx", (unsigned long)w);
        note(s);
        InterlockedExchangeAdd(&act_a, w ? 1 : 0x10000);
    }
    if (m == WM_CLOSE)
        return 0;
    return DefWindowProcA(h, m, w, l);
}

static DWORD WINAPI thread_b(void *arg)
{
    tid_b = GetCurrentThreadId();
    win_b = CreateWindowExA(0, "lostprobe", "LOSTPROBE other", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 60, 60, 300, 200,
                            NULL, NULL, GetModuleHandleA(NULL), NULL);
    SetEvent((HANDLE)arg);
    MSG m;
    while (GetMessageA(&m, NULL, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
    return 0;
}

static void make_window(int w, int h)
{
    win_a = CreateWindowExA(0, "lostprobe", "LOSTPROBE game", WS_POPUP | WS_VISIBLE, 0, 0, w, h, NULL, NULL,
                            GetModuleHandleA(NULL), NULL);
    SetForegroundWindow(win_a);
    SetFocus(win_a);
    settle(300);
}

/* ------------------------------------------------------------ helpers */

static DWORD vfree(DWORD *total)
{
    DDSCAPS2 c = { DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY, 0, 0, { 0 } };
    DWORD t = 0, f = 0;
    HRESULT hr = IDirectDraw7_GetAvailableVidMem(dd, &c, &t, &f);
    if (total)
        *total = t;
    return hr ? 0xFFFFFFFF : f;
}

static void counts(const char *tag)
{
    char s[200];
    DWORD t, f = vfree(&t);
    HDC dc = GetDC(NULL);
    int w = GetDeviceCaps(dc, HORZRES), h = GetDeviceCaps(dc, VERTRES), bpp = GetDeviceCaps(dc, BITSPIXEL);
    ReleaseDC(NULL, dc);
    wsprintfA(s, "LOSTPROBE: [%s] free %lu of %lu, coop %08lx, gdi %dx%dx%d", tag, (unsigned long)f,
              (unsigned long)t, (unsigned long)IDirectDraw7_TestCooperativeLevel(dd), w, h, bpp);
    note(s);
}

#define VID (DDSCAPS_OFFSCREENPLAIN | DDSCAPS_VIDEOMEMORY)
#define SYS (DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY)

static IDirectDrawSurface7 *one(const char *name, int w, int h, DWORD caps)
{
    DDSURFACEDESC2 d = { 0 };
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    d.dwWidth = w;
    d.dwHeight = h;
    d.ddsCaps.dwCaps = caps;
    IDirectDrawSurface7 *s = NULL;
    char t[80];
    wsprintfA(t, "create %s %dx%d", name, w, h);
    say(t, IDirectDraw7_CreateSurface(dd, &d, &s, NULL));
    return s;
}

static IDirectDrawSurface7 *flip_chain(IDirectDrawSurface7 **back)
{
    DDSURFACEDESC2 d = { 0 };
    d.dwSize = sizeof d;
    d.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX;
    d.dwBackBufferCount = 1;
    IDirectDrawSurface7 *p = NULL;
    *back = NULL;
    say("create primary with one back", IDirectDraw7_CreateSurface(dd, &d, &p, NULL));
    if (p) {
        DDSCAPS2 c = { DDSCAPS_BACKBUFFER, 0, 0, { 0 } };
        IDirectDrawSurface7_GetAttachedSurface(p, &c, back);
    }
    return p;
}

/* every byte of the surface's width x height */
static HRESULT fill(IDirectDrawSurface7 *s, BYTE v)
{
    DDSURFACEDESC2 d = { 0 };
    d.dwSize = sizeof d;
    HRESULT hr = IDirectDrawSurface7_Lock(s, NULL, &d, DDLOCK_WAIT | DDLOCK_WRITEONLY, NULL);
    if (hr)
        return hr;
    DWORD bytes = d.dwWidth * (d.ddpfPixelFormat.dwRGBBitCount / 8);
    for (DWORD y = 0; y < d.dwHeight; y++) {
        BYTE *p = (BYTE *)d.lpSurface + y * d.lPitch;
        for (DWORD x = 0; x < bytes; x++)
            p[x] = v;
    }
    return IDirectDrawSurface7_Unlock(s, NULL);
}

/* how much of the pattern is left, and the most common other byte */
static void check(const char *name, IDirectDrawSurface7 *s, BYTE v)
{
    char t[200];
    if (!s)
        return;
    DDSURFACEDESC2 d = { 0 };
    d.dwSize = sizeof d;
    HRESULT hr = IDirectDrawSurface7_Lock(s, NULL, &d, DDLOCK_WAIT | DDLOCK_READONLY, NULL);
    if (hr) {
        wsprintfA(t, "LOSTPROBE: %s content: Lock %08lx", name, (unsigned long)hr);
        note(t);
        return;
    }
    static DWORD hist[256];
    for (int i = 0; i < 256; i++)
        hist[i] = 0;
    DWORD bytes = d.dwWidth * (d.ddpfPixelFormat.dwRGBBitCount / 8), all = bytes * d.dwHeight;
    for (DWORD y = 0; y < d.dwHeight; y++) {
        BYTE *p = (BYTE *)d.lpSurface + y * d.lPitch;
        for (DWORD x = 0; x < bytes; x++)
            hist[p[x]]++;
    }
    BYTE first = *(BYTE *)d.lpSurface;
    IDirectDrawSurface7_Unlock(s, NULL);
    int other = -1;
    for (int i = 0; i < 256; i++)
        if (i != v && hist[i] && (other < 0 || hist[i] > hist[other]))
            other = i;
    wsprintfA(t, "LOSTPROBE: %s content: %lu of %lu bytes %02x, first %02x, most other %02x x%lu", name,
              (unsigned long)hist[v], (unsigned long)all, v, first, other < 0 ? 0 : other,
              other < 0 ? 0UL : (unsigned long)hist[other]);
    note(t);
}

static void lost(const char *name, IDirectDrawSurface7 *s)
{
    if (!s)
        return;
    char t[80];
    wsprintfA(t, "%s IsLost", name);
    say(t, IDirectDrawSurface7_IsLost(s));
}

static void restore(const char *name, IDirectDrawSurface7 *s)
{
    if (!s)
        return;
    char t[80];
    HRESULT hr = IDirectDrawSurface7_Restore(s);
    wsprintfA(t, "%s Restore (free %lu)", name, (unsigned long)vfree(NULL));
    say(t, hr);
}

/* the calls a game makes on a surface it has not restored yet */
static void calls_on(const char *name, IDirectDrawSurface7 *s, IDirectDrawSurface7 *src)
{
    char t[80];
    DDSURFACEDESC2 d = { 0 };
    d.dwSize = sizeof d;
    HRESULT hr = IDirectDrawSurface7_Lock(s, NULL, &d, DDLOCK_WAIT, NULL);
    wsprintfA(t, "%s Lock", name);
    say(t, hr);
    if (!hr)
        IDirectDrawSurface7_Unlock(s, NULL);
    HDC dc = NULL;
    hr = IDirectDrawSurface7_GetDC(s, &dc);
    wsprintfA(t, "%s GetDC", name);
    say(t, hr);
    if (!hr)
        IDirectDrawSurface7_ReleaseDC(s, dc);
    RECT r = { 0, 0, 16, 16 };
    wsprintfA(t, "%s Blt from S", name);
    say(t, IDirectDrawSurface7_Blt(s, &r, src, &r, DDBLT_WAIT, NULL));
    wsprintfA(t, "%s BltFast from S", name);
    say(t, IDirectDrawSurface7_BltFast(s, 0, 0, src, &r, DDBLTFAST_WAIT));
    wsprintfA(t, "S Blt from %s", name);
    say(t, IDirectDrawSurface7_Blt(src, &r, s, &r, DDBLT_WAIT, NULL));
    DDBLTFX fx = { 0 };
    fx.dwSize = sizeof fx;
    wsprintfA(t, "%s colour fill", name);
    say(t, IDirectDrawSurface7_Blt(s, &r, NULL, NULL, DDBLT_COLORFILL | DDBLT_WAIT, &fx));
    DDSURFACEDESC2 g = { 0 };
    g.dwSize = sizeof g;
    wsprintfA(t, "%s GetSurfaceDesc", name);
    say(t, IDirectDrawSurface7_GetSurfaceDesc(s, &g));
}

static void wait_for(volatile LONG *v, LONG old, int ms)
{
    for (int t = 0; t < ms && *v == old; t += 30) {
        pump();
        Sleep(30);
    }
}

static void alt_tab(const char *tag)
{
    char s[100];
    LONG a = act_a;
    wsprintfA(s, "@ALTTAB %s", tag);
    note(s);
    wait_for(&act_a, a, 20000);
    if (act_a == a)
        note("LOSTPROBE: no WM_ACTIVATEAPP for A within 20 s");
    settle(1500);
}

static void shot(const char *name)
{
    char s[100];
    settle(300);
    wsprintfA(s, "@SHOT %s", name);
    note(s);
    settle(2500);
}

static void drop(IDirectDrawSurface7 **s)
{
    if (*s)
        IDirectDrawSurface7_Release(*s);
    *s = NULL;
}

/* ---------------------------------------------------------- sequences */

/* Alt+Tab away and back with a flip chain, two video memory surfaces
 * and one in system memory, in mode w x h x 8 */
static void alt_tab_case(const char *tag, int w, int h)
{
    char t[100];
    wsprintfA(t, "--- %s: Alt+Tab in %dx%dx8", tag, w, h);
    note(t);
    say("exclusive", IDirectDraw7_SetCooperativeLevel(dd, win_a, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN));
    say("SetDisplayMode", IDirectDraw7_SetDisplayMode(dd, w, h, 8, 0, 0));
    settle(300);
    counts("mode set");
    IDirectDrawSurface7 *back, *p = flip_chain(&back);
    IDirectDrawSurface7 *v = one("V", 64, 64, VID), *v2 = one("V2", 256, 256, VID), *s = one("S", 64, 64, SYS);
    counts("created");
    check("new V", v, 0);
    check("new V2", v2, 0);
    check("new back", back, 0);
    say("fill primary", p ? fill(p, 0x11) : E_FAIL);
    say("fill back", back ? fill(back, 0x22) : E_FAIL);
    say("fill V", v ? fill(v, 0x33) : E_FAIL);
    say("fill V2", v2 ? fill(v2, 0x44) : E_FAIL);
    say("fill S", s ? fill(s, 0x55) : E_FAIL);
    alt_tab("away");
    counts("away");
    lost("primary", p);
    lost("back", back);
    lost("V", v);
    lost("V2", v2);
    lost("S", s);
    if (v)
        calls_on("V", v, s);
    if (p) {
        calls_on("primary", p, s);
        say("away: Flip", IDirectDrawSurface7_Flip(p, NULL, 0));
    }
    restore("away: V", v);
    restore("away: primary", p);
    say("away: RestoreAllSurfaces", IDirectDraw7_RestoreAllSurfaces(dd));
    counts("away after calls");
    check("away: S", s, 0x55);
    alt_tab("back");
    counts("back");
    lost("primary", p);
    lost("back", back);
    lost("V", v);
    lost("V2", v2);
    lost("S", s);
    shot("back-before-restore");
    restore("V", v);
    check("V", v, 0x33);
    restore("primary", p);
    lost("back", back);
    check("primary", p, 0x11);
    check("back", back, 0x22);
    say("RestoreAllSurfaces", IDirectDraw7_RestoreAllSurfaces(dd));
    lost("V2", v2);
    check("V2", v2, 0x44);
    check("S", s, 0x55);
    counts("restored");
    shot("back-restored");
    drop(&back);
    drop(&p);
    drop(&v);
    drop(&v2);
    drop(&s);
    counts("released");
    say("RestoreDisplayMode", IDirectDraw7_RestoreDisplayMode(dd));
    say("normal", IDirectDraw7_SetCooperativeLevel(dd, win_a, DDSCL_NORMAL));
    settle(500);
    counts("left");
}

/* the program changes modes itself */
static void mode_case(void)
{
    note("--- C: SetDisplayMode by the program");
    say("exclusive", IDirectDraw7_SetCooperativeLevel(dd, win_a, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN));
    say("640x480x8", IDirectDraw7_SetDisplayMode(dd, 640, 480, 8, 0, 0));
    IDirectDrawSurface7 *back, *p = flip_chain(&back);
    IDirectDrawSurface7 *v = one("V", 64, 64, VID), *s = one("S", 64, 64, SYS);
    say("fill V", v ? fill(v, 0x66) : E_FAIL);
    say("fill S", s ? fill(s, 0x77) : E_FAIL);
    counts("640x480");
    say("800x600x8", IDirectDraw7_SetDisplayMode(dd, 800, 600, 8, 0, 0));
    settle(300);
    counts("800x600");
    lost("primary", p);
    lost("V", v);
    lost("S", s);
    say("RestoreAllSurfaces in another mode", IDirectDraw7_RestoreAllSurfaces(dd));
    lost("primary", p);
    lost("V", v);
    IDirectDrawSurface7 *n = one("N at 800x600", 64, 64, VID);
    say("fill N", n ? fill(n, 0x88) : E_FAIL);
    say("640x480x8 again", IDirectDraw7_SetDisplayMode(dd, 640, 480, 8, 0, 0));
    settle(300);
    counts("640x480 again");
    lost("V", v);
    lost("N", n);
    restore("V", v);
    check("V", v, 0x66);
    restore("N", n);
    restore("primary", p);
    check("primary", p, 0x11);
    check("S", s, 0x77);
    /* a new surface where a released one was */
    drop(&v);
    v = one("V again", 64, 64, VID);
    check("V again", v, 0x66);
    drop(&n);
    drop(&back);
    drop(&p);
    drop(&v);
    drop(&s);
    counts("released");
    say("RestoreDisplayMode", IDirectDraw7_RestoreDisplayMode(dd));
    say("normal", IDirectDraw7_SetCooperativeLevel(dd, win_a, DDSCL_NORMAL));
    settle(500);
}

/* RestoreAllSurfaces with a surface of another mode made first and a
 * surface that can be restored made after it: does it go on? */
static void order_case(void)
{
    note("--- D: RestoreAllSurfaces order");
    say("exclusive", IDirectDraw7_SetCooperativeLevel(dd, win_a, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN));
    say("800x600x8", IDirectDraw7_SetDisplayMode(dd, 800, 600, 8, 0, 0));
    IDirectDrawSurface7 *w = one("W at 800x600", 64, 64, VID);
    say("640x480x8", IDirectDraw7_SetDisplayMode(dd, 640, 480, 8, 0, 0));
    IDirectDrawSurface7 *x = one("X at 640x480", 64, 64, VID);
    say("fill X", x ? fill(x, 0xAA) : E_FAIL);
    say("800x600x8", IDirectDraw7_SetDisplayMode(dd, 800, 600, 8, 0, 0));
    say("640x480x8", IDirectDraw7_SetDisplayMode(dd, 640, 480, 8, 0, 0));
    lost("W", w);
    lost("X", x);
    say("RestoreAllSurfaces", IDirectDraw7_RestoreAllSurfaces(dd));
    lost("W", w);
    lost("X", x);
    check("X", x, 0xAA);
    drop(&w);
    drop(&x);
    counts("released");
    say("RestoreDisplayMode", IDirectDraw7_RestoreDisplayMode(dd));
    say("normal", IDirectDraw7_SetCooperativeLevel(dd, win_a, DDSCL_NORMAL));
    settle(500);
}

/* a surface held after its DirectDraw object was released */
static void orphan_case(void)
{
    note("--- E: surface outlives its object");
    IDirectDraw7 *keep = dd;
    dd = NULL;
    say("second object", DirectDrawCreateEx(NULL, (void **)&dd, &iid_dd7, NULL));
    if (!dd) {
        dd = keep;
        return;
    }
    say("normal", IDirectDraw7_SetCooperativeLevel(dd, win_a, DDSCL_NORMAL));
    counts("second object");
    IDirectDrawSurface7 *v = one("V", 128, 128, VID), *s = one("S", 64, 64, SYS);
    say("fill V", v ? fill(v, 0x99) : E_FAIL);
    counts("second object, V made");
    char t[60];
    wsprintfA(t, "release second object: refs %lu", (unsigned long)IDirectDraw7_Release(dd));
    note(t);
    dd = keep;
    counts("first object");
    lost("orphan V", v);
    lost("orphan S", s);
    check("orphan V", v, 0x99);
    drop(&v);
    drop(&s);
    counts("orphans released");
}

/* ------------------------------------------------------------ children */

static void child_measure(void)
{
    say("normal", IDirectDraw7_SetCooperativeLevel(dd, win_a, DDSCL_NORMAL));
    counts("child: normal");
    say("exclusive", IDirectDraw7_SetCooperativeLevel(dd, win_a, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN));
    say("640x480x8", IDirectDraw7_SetDisplayMode(dd, 640, 480, 8, 0, 0));
    counts("child: 640x480x8");
    say("800x600x8", IDirectDraw7_SetDisplayMode(dd, 800, 600, 8, 0, 0));
    counts("child: 800x600x8");
    say("RestoreDisplayMode", IDirectDraw7_RestoreDisplayMode(dd));
    say("normal", IDirectDraw7_SetCooperativeLevel(dd, win_a, DDSCL_NORMAL));
}

static void child_leak(int own_mode)
{
    say("exclusive", IDirectDraw7_SetCooperativeLevel(dd, win_a, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN));
    if (own_mode)
        say("800x600x8", IDirectDraw7_SetDisplayMode(dd, 800, 600, 8, 0, 0));
    IDirectDrawSurface7 *back, *p = flip_chain(&back);
    for (int i = 0; i < 4; i++)
        one("leaked V", 64, 64, VID);
    one("leaked V2", 256, 256, VID);
    say("fill primary", p ? fill(p, 0x11) : E_FAIL);
    counts("child: before exit");
    note("LOSTPROBE: child ends without releasing anything");
}

static void child(const char *sw, int console)
{
    char path[MAX_PATH], cmd[MAX_PATH + 16];
    GetModuleFileNameA(NULL, path, sizeof path);
    wsprintfA(cmd, "\"%s\" /%s%s", path, sw, console ? " /T" : "");
    STARTUPINFOA si = { 0 };
    si.cb = sizeof si;
    PROCESS_INFORMATION pi;
    char t[80];
    wsprintfA(t, "--- child /%s", sw);
    note(t);
    if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        say("CreateProcess", GetLastError());
        return;
    }
    if (WaitForSingleObject(pi.hProcess, 60000) != WAIT_OBJECT_0)
        note("LOSTPROBE: child did not end within 60 s");
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    settle(1500);
    wsprintfA(t, "child /%s exit code", sw);
    say(t, code);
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
    int is_child = has(cmd, "m") || has(cmd, "l") || has(cmd, "k");
    if (!is_child) {
        HANDLE af = CreateFileA("C:\\LOSTPROBE.ARG", GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        if (af != INVALID_HANDLE_VALUE) {
            DWORD n = 0;
            ReadFile(af, arg, sizeof arg - 1, &n, NULL);
            CloseHandle(af);
            cmd = arg;
        }
    }
    InitializeCriticalSection(&log_cs);
    to_console = has(cmd, "t");
    open_log();
    if (!is_child && !to_console)
        Sleep(2500);
    WNDCLASSA wc = { 0 };
    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.hbrBackground = GetStockObject(BLACK_BRUSH);
    wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
    wc.lpszClassName = "lostprobe";
    RegisterClassA(&wc);
    if (is_child) {
        make_window(640, 480);
        say("child DirectDrawCreateEx", DirectDrawCreateEx(NULL, (void **)&dd, &iid_dd7, NULL));
        if (!dd)
            ExitProcess(1);
        if (has(cmd, "m")) {
            child_measure();
            IDirectDraw7_Release(dd);
        } else
            child_leak(has(cmd, "l"));
        ExitProcess(0);
    }
    note("LOSTPROBE: start");
    child("M", to_console);
    HANDLE ev = CreateEventA(NULL, TRUE, FALSE, NULL);
    DWORD tid;
    CloseHandle(CreateThread(NULL, 0, thread_b, ev, 0, &tid));
    WaitForSingleObject(ev, 5000);
    settle(300);
    make_window(640, 480);
    say("DirectDrawCreateEx", DirectDrawCreateEx(NULL, (void **)&dd, &iid_dd7, NULL));
    if (dd) {
        say("normal", IDirectDraw7_SetCooperativeLevel(dd, win_a, DDSCL_NORMAL));
        counts("start");
        alt_tab_case("A", 800, 600);
        SetWindowPos(win_a, HWND_TOP, 0, 0, 640, 480, SWP_SHOWWINDOW);
        ShowWindow(win_a, SW_RESTORE);
        SetForegroundWindow(win_a);
        settle(500);
        alt_tab_case("B", 640, 480);
        SetForegroundWindow(win_a);
        settle(500);
        mode_case();
        order_case();
        orphan_case();
        IDirectDraw7_Release(dd);
        dd = NULL;
    }
    PostThreadMessageA(tid_b, WM_QUIT, 0, 0);
    DestroyWindow(win_a);
    settle(500);
    child("L", to_console);
    child("M", to_console);
    child("K", to_console);
    child("M", to_console);
    note("LOSTPROBE: done");
    ExitProcess(0);
}
