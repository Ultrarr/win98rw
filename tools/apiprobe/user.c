/* APIPROBE's part about USER32's less common calls (docs/testing/win32.md,
 * "Less common exports of USER32"): captions and menu bars drawn anywhere,
 * temporary colours, the pointer's shapes and its last places, blocked
 * input, dragging an object, ending a task, device notifications.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "probe.h"

/* DragObject's messages (Windows 95 SDK) */
enum { WM_DROPOBJECT = 0x22A, WM_QUERYDROPOBJECT, WM_BEGINDRAG, WM_DRAGLOOP, WM_DRAGSELECT, WM_DRAGMOVE };

static HMODULE usr;
#define U(ret, name, ...) ret (WINAPI *p##name)(__VA_ARGS__) = (void *)GetProcAddress(usr, #name)

/* ------------------------------------------------ a window that logs */
static int watch;                       /* messages from here on are logged */
static LRESULT drop_answer;
static const char *cls = "APIPROBE window";
static LRESULT CALLBACK wproc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (watch && (m == WM_DROPOBJECT || m == WM_QUERYDROPOBJECT || m == WM_DRAGLOOP || m == WM_DRAGSELECT ||
                  m == WM_DRAGMOVE)) {
        const DROPSTRUCT *d = (const DROPSTRUCT *)l;
        say("API user drag message %x: wp %d fmt %lx data %lx source %d sink %d at %ld %ld list %lx", m,
            w > 1 ? 2 : (int)w, d->wFmt, d->dwData, d->hwndSource != 0, d->hwndSink == h, d->ptDrop.x, d->ptDrop.y,
            d->dwControlData);
        return drop_answer;
    }
    if (watch > 1 && (m == WM_CLOSE || m == WM_ENDSESSION || m == WM_QUERYENDSESSION || m == WM_SHOWWINDOW ||
                      m == WM_SYSCOMMAND || m == WM_DESTROY))
        say("API user message %x %x %lx", m, w, l);
    if (watch == 3)
        say("INFO user victim message %x %x %lx", m, w, l);
    return DefWindowProcA(h, m, w, l);
}

static HWND make(DWORD style, int x, int y, int w, int h)
{
    static int done;
    if (!done) {
        WNDCLASSA c;
        memset(&c, 0, sizeof c);
        c.lpfnWndProc = wproc;
        c.hInstance = GetModuleHandleA(0);
        c.hIcon = LoadIconA(0, (LPCSTR)IDI_APPLICATION);
        c.hCursor = LoadCursorA(0, (LPCSTR)IDC_ARROW);
        c.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
        c.lpszClassName = cls;
        RegisterClassA(&c);
        done = 1;
    }
    return CreateWindowExA(0, cls, "Caption text", style, x, y, w, h, 0, 0, GetModuleHandleA(0), 0);
}

static void pump(int ms)
{
    DWORD t = GetTickCount();
    MSG m;
    do {
        while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
        Sleep(10);
    } while (GetTickCount() - t < (DWORD)ms);
}

/* ------------------------------------------------ pictures: every pixel
 * as a letter, one for each colour in order of appearance; the log has a
 * sum, with /P the picture */
static int pictures;
static HDC pic;
static DWORD *pix;
#define PW 200
#define PH 50
static void pic_new(void)
{
    BITMAPINFO b;
    if (!pic) {
        memset(&b, 0, sizeof b);
        b.bmiHeader.biSize = sizeof b.bmiHeader;
        b.bmiHeader.biWidth = PW;
        b.bmiHeader.biHeight = -PH;
        b.bmiHeader.biPlanes = 1;
        b.bmiHeader.biBitCount = 32;
        pic = CreateCompatibleDC(0);
        SelectObject(pic, CreateDIBSection(pic, &b, DIB_RGB_COLORS, (void **)&pix, 0, 0));
    }
    GdiFlush();
    for (int i = 0; i < PW * PH; i++)
        pix[i] = 0xFF00FF;
}
static void pic_show(const char *what, long r)
{
    DWORD sum = 5381, col[36];
    int n = 0, x0 = PW, y0 = PH, x1 = -1, y1 = -1;
    char line[PW + 1];
    GdiFlush();
    for (int i = 0; i < PW * PH; i++) {
        DWORD c = pix[i] & 0xFFFFFF;
        sum = sum * 33 + c;
        if (c != 0xFF00FF) {
            int x = i % PW, y = i / PW;
            x0 = x < x0 ? x : x0;
            x1 = x > x1 ? x : x1;
            y0 = y < y0 ? y : y0;
            y1 = y > y1 ? y : y1;
        }
    }
    say("API user picture %s: %ld in %d %d %d %d sum %08lx", what, r, x0, y0, x1, y1, sum);
    if (!pictures)
        return;
    for (int y = 0; y < PH; y++) {
        for (int x = 0; x < PW; x++) {
            DWORD c = pix[y * PW + x] & 0xFFFFFF;
            int k = 0;
            while (k < n && col[k] != c)
                k++;
            if (k == n && n < 36)
                col[n++] = c;
            line[x] = c == 0xFF00FF ? '.' : k < 10 ? (char)('0' + k) : k < 36 ? (char)('a' + k - 10) : '*';
        }
        line[PW] = 0;
        say("PIC %s", line);
    }
    for (int k = 0; k < n; k++)
        say("PIC colour %c %06lx", k < 10 ? '0' + k : 'a' + k - 10, col[k]);
}

static void captions(HWND h)
{
    U(BOOL, DrawCaption, HWND, HDC, const RECT *, UINT);
    U(BOOL, DrawCaptionTempA, HWND, HDC, const RECT *, HFONT, HICON, LPCSTR, UINT);
    U(int, DrawMenuBarTemp, HWND, HDC, const RECT *, HMENU, HFONT);
    static const WORD f[] = { 0, 1, 4, 5, 8, 9, 12, 13, 15, 0x1D, 0x18, 0x2D, 0x2C, 0x1000, 0x100D, 0x100F, 0x8, 0x3D };
    char what[80];
    RECT r = { 5, 3, 165, 21 };
    if (!pDrawCaption || !pDrawCaptionTempA || !pDrawMenuBarTemp) {
        say("API user captions: not exported");
        return;
    }
    SetWindowTextA(h, "Il");
    for (unsigned i = 0; i < sizeof f / sizeof f[0]; i++) {
        pic_new();
        CLR;
        BOOL b = pDrawCaption(h, pic, &r, f[i]);
        const char *e = err();
        wsprintfA(what, "caption %x err %s", f[i], e);
        pic_show(what, b);
    }
    SetRect(&r, 5, 3, 45, 40);
    pic_new();
    pic_show("caption narrow and high", pDrawCaption(h, pic, &r, 13));
    SetRect(&r, 5, 3, 165, 13);
    pic_new();
    pic_show("caption low", pDrawCaption(h, pic, &r, 13));
    SetRect(&r, 5, 3, 165, 21);
    pic_new();
    CLR;
    long v = pDrawCaption(0, pic, &r, 13);
    say("API user caption no window: err %s", err());
    pic_show("caption no window", v);
    CLR;
    v = pDrawCaption(h, 0, &r, 13);
    say("API user caption no DC: %ld err %s", v, err());
    HFONT font = GetStockObject(OEM_FIXED_FONT);
    HICON ic = LoadIconA(0, (LPCSTR)IDI_ERROR);
    char text[8] = "HiH";               /* Windows 98 refuses text that cannot be written to */
    static const char *const names[] = { "plain", "text", "font", "icon", "all", "no window", "no window text", "buttons" };
    for (int i = 0; i < 8; i++) {
        pic_new();
        CLR;
        v = pDrawCaptionTempA(i == 5 || i == 6 ? 0 : h, pic, &r, i == 2 || i == 4 ? font : 0, i == 3 || i == 4 ? ic : 0,
                              i == 1 || i == 4 || i == 6 ? text : 0, i == 7 ? 0x100D : 13);
        const char *e = err();
        wsprintfA(what, "caption temp %s err %s", names[i], e);
        pic_show(what, v);
    }
    HMENU m = CreateMenu(), p = CreatePopupMenu();
    AppendMenuA(p, MF_STRING, 1, "x");
    AppendMenuA(m, MF_POPUP, (UINT_PTR)p, "&Il");
    AppendMenuA(m, MF_STRING | MF_GRAYED, 2, "Ii");
    AppendMenuA(m, MF_STRING, 3, "li\tI");
    SetRect(&r, 5, 3, 165, 40);
    for (int i = 0; i < 5; i++) {
        static const char *const mn[] = { "plain", "font", "no window", "no menu", "narrow" };
        if (i == 4)
            r.right = 30;
        pic_new();
        CLR;
        v = pDrawMenuBarTemp(i == 2 ? 0 : h, pic, &r, i == 3 ? 0 : m, i == 1 ? font : 0);
        const char *e = err();
        wsprintfA(what, "menu bar %s err %s", mn[i], e);
        pic_show(what, v);
        say("API user menu bar rect %ld %ld %ld %ld", r.left, r.top, r.right, r.bottom);
    }
    DestroyMenu(m);
}

/* -------------------------------------------------- temporary colours */
static void colours_temp(void)
{
    U(BOOL, SetSysColorsTemp, const COLORREF *, const HBRUSH *, UINT);
    COLORREF c[32];
    HBRUSH b[32], was = GetSysColorBrush(COLOR_BTNFACE);
    if (!pSetSysColorsTemp)
        return;
    COLORREF face = GetSysColor(COLOR_BTNFACE), hot = GetSysColor(COLOR_HIGHLIGHT);
    for (int i = 0; i < 32; i++) {
        c[i] = RGB(i, 2 * i, 3 * i);
        b[i] = CreateSolidBrush(c[i]);
    }
    static const BYTE count[] = { 1, 14, 21, 25, 29 };
    for (int i = 0; i < 5; i++) {
        int n = count[i];
        CLR;
        DWORD r = pSetSysColorsTemp(c, b, (UINT)n);
        const char *e = err();
        say("API user temp colours %d: %d %s face new %d brush new %d highlight new %d brush new %d first new %d last new %d", n, r != 0, e,
            GetSysColor(COLOR_BTNFACE) == c[COLOR_BTNFACE], GetSysColorBrush(COLOR_BTNFACE) == b[COLOR_BTNFACE],
            GetSysColor(COLOR_HIGHLIGHT) == c[COLOR_HIGHLIGHT], GetSysColorBrush(COLOR_HIGHLIGHT) == b[COLOR_HIGHLIGHT],
            GetSysColor(0) == c[0], GetSysColor(n - 1) == c[n - 1]);
        if (n == 21) {                  /* another one on top of it */
            DWORD r2 = pSetSysColorsTemp(c + 1, b + 1, 21);
            COLORREF top = GetSysColor(COLOR_BTNFACE);
            BOOL u = pSetSysColorsTemp(0, 0, r2);
            say("API user temp colours twice: %d other %d on top %d back %d the first again %d", r2 != 0, r2 != r, top == c[COLOR_BTNFACE + 1], u,
                GetSysColor(COLOR_BTNFACE) == c[COLOR_BTNFACE]);
        }
        CLR;
        BOOL u = pSetSysColorsTemp(0, 0, r);
        e = err();
        say("API user temp colours back: %d %s face %d highlight %d brush %d", u, e, GetSysColor(COLOR_BTNFACE) == face,
            GetSysColor(COLOR_HIGHLIGHT) == hot, GetSysColorBrush(COLOR_BTNFACE) == was);
    }
    for (int i = 0; i < 32; i++)
        DeleteObject(b[i]);
}

/* ----------------------------------------------- the pointer's shapes */
static void cursors(void)
{
    U(BOOL, SetSystemCursor, HCURSOR, DWORD);
    static BYTE a[128], x[128];
    ICONINFO ii;
    if (!pSetSystemCursor)
        return;
    for (int i = 0; i < 128; i++)
        a[i] = 0xF0, x[i] = 0;
    static const WORD ids[] = { 32512, 32513, 32514, 32649, 32650, 32651, 32640, 32641, 1, 0 };
    HCURSOR was = LoadCursorA(0, (LPCSTR)IDC_ARROW);
    for (unsigned i = 0; i < sizeof ids / sizeof ids[0]; i++) {
        HCURSOR c = CreateCursor(0, 3 + (int)i, 4, 32, 32, a, x);
        HCURSOR old = LoadCursorA(0, MAKEINTRESOURCEA(ids[i]));
        CLR;
        BOOL r = pSetSystemCursor(c, ids[i]);
        const char *e = err();
        HCURSOR now = LoadCursorA(0, MAKEINTRESOURCEA(ids[i]));
        memset(&ii, 0, sizeof ii);
        BOOL g = GetIconInfo(now, &ii);
        BOOL g2 = 0;
        CLR;
        g2 = DestroyCursor(c);
        const char *e2 = err();
        say("API user system cursor %d: %d %s same handle %d now the new %d info %d hot %ld destroy %d %s", ids[i], r, e, old == now,
            now == c, g, g ? ii.xHotspot : 0, g2, e2);
        if (g) {
            DeleteObject(ii.hbmMask);
            if (ii.hbmColor)
                DeleteObject(ii.hbmColor);
        }
    }
    CLR;
    BOOL r = pSetSystemCursor((HCURSOR)0x1234, 32512);
    say("API user system cursor bad: %d %s", r, err());
    CLR;
    r = pSetSystemCursor(LoadCursorA(0, (LPCSTR)IDC_CROSS), 32512);
    say("API user system cursor of the system: %d %s", r, err());
    CLR;
    r = pSetSystemCursor(LoadIconA(0, (LPCSTR)IDI_ERROR), 32512);
    say("API user system cursor an icon: %d %s", r, err());
    CLR;
    r = SystemParametersInfoA(SPI_SETCURSORS, 0, 0, 0);
    const char *e = err();
    memset(&ii, 0, sizeof ii);
    HCURSOR now = LoadCursorA(0, (LPCSTR)IDC_ARROW);
    GetIconInfo(now, &ii);
    say("API user system cursors back: %d %s same handle %d hot %ld", r, e, now == was, ii.xHotspot);
}

/* ----------------------------------------------- the pointer's places */
static void points(void)
{
    U(int, GetMouseMovePoints, UINT, MOUSEMOVEPOINT *, MOUSEMOVEPOINT *, int, DWORD);
    MOUSEMOVEPOINT in, out[70];
    if (!pGetMouseMovePoints)
        return;
    for (int i = 0; i < 6; i++) {
        mouse_event(MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_MOVE, (DWORD)(10000 + i * 3000), (DWORD)(20000 + i * 1000), 0, (DWORD)(0x100 + i));
        pump(30);
    }
    POINT p;
    GetCursorPos(&p);
    for (int k = 0; k < 8; k++) {
        static const char *const n[] = { "last 4", "size 0", "count 65", "count 0", "resolution 2", "resolution 3", "with time", "not there" };
        memset(&in, 0, sizeof in);
        memset(out, 0, sizeof out);
        in.x = p.x;
        in.y = p.y;
        if (k == 6)
            in.time = 1;
        if (k == 7)
            in.x = p.x + 1;
        CLR;
        int r = pGetMouseMovePoints(k == 1 ? 0 : sizeof in, &in, out, k == 2 ? 65 : k == 3 ? 0 : 4, k == 4 ? 2 : k == 5 ? 3 : 1);
        const char *e = err();
        say("API user mouse points %s: %d %s", n[k], r, e);
        for (int i = 0; i < 4 && r > 0 && r <= 64; i++)
            say("%s user mouse point %s %d: %d %d time %d extra %lx", "API", n[k], i, out[i].x, out[i].y, out[i].time != 0, (DWORD)out[i].dwExtraInfo);
    }
}

/* ------------------------------------------------------- blocked input */
static DWORD WINAPI block_thread(void *a)
{
    U(BOOL, BlockInput, BOOL);
    CLR;
    BOOL r = pBlockInput((BOOL)(INT_PTR)a);
    say("API user block input %d in another thread: %d %s", (int)(INT_PTR)a, r, err());
    return 0;
}
static void in_thread(LPTHREAD_START_ROUTINE f, void *a)
{
    DWORD id;
    HANDLE h = CreateThread(0, 0, f, a, 0, &id);
    WaitForSingleObject(h, 5000);
    CloseHandle(h);
}
static void block(void)
{
    U(BOOL, BlockInput, BOOL);
    if (!pBlockInput)
        return;
    static const char seq[] = "1100101";
    for (int i = 0; seq[i]; i++) {
        CLR;
        BOOL r = pBlockInput(seq[i] - '0');
        const char *e = err();
        POINT p, q;
        GetCursorPos(&p);
        keybd_event(VK_SHIFT, 0x2A, 0, 0);
        mouse_event(MOUSEEVENTF_MOVE, (DWORD)(i & 1 ? 40 : -40), 0, 0, 0);
        pump(30);
        SHORT k = GetAsyncKeyState(VK_SHIFT);
        GetCursorPos(&q);
        keybd_event(VK_SHIFT, 0x2A, KEYEVENTF_KEYUP, 0);
        pump(20);
        say("API user block input %c: %d %s key %d moved %d", seq[i], r, e, k < 0, p.x != q.x);
        if (i == 4)
            in_thread(block_thread, (void *)1), in_thread(block_thread, 0);
    }
    pBlockInput(0);
}

/* --------------------------------------------------- dragging an object */
static DWORD WINAPI drag_mouse(void *a)
{
    int how = (int)(INT_PTR)a;
    Sleep(200);
    for (int i = 0; i < 3; i++) {
        mouse_event(MOUSEEVENTF_MOVE, how == 2 ? 0 : 20, how == 2 ? (DWORD)-20 : 10, 0, 0);
        Sleep(60);
    }
    if (how == 1) {
        keybd_event(VK_ESCAPE, 1, 0, 0);
        keybd_event(VK_ESCAPE, 1, KEYEVENTF_KEYUP, 0);
        Sleep(200);
    }
    mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
    return 0;
}
static void drag(HWND h)
{
    U(DWORD, DragObject, HWND, HWND, UINT, ULONG_PTR, HCURSOR);
    if (!pDragObject)
        return;
    SystemParametersInfoA(SPI_SETMOUSE, 0, (int[3]){ 0, 0, 0 }, 0);
    HWND under = CreateWindowExA(0, "STATIC", "", WS_POPUP | WS_VISIBLE, 0, 0, 500, 400, 0, 0, 0, 0);
    SetForegroundWindow(h);
    pump(100);
    for (int i = 0; i < 6; i++) {
        SetCursorPos(150, i == 4 ? 165 : i == 5 ? 145 : 150);
        mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
        pump(50);
        drop_answer = i == 1 ? 0 : i == 2 ? 1 : 0x1235;
        watch = 1;
        DWORD id;
        CloseHandle(CreateThread(0, 0, drag_mouse, (void *)(INT_PTR)(i == 2 ? 1 : i >= 4 ? 2 : 0), 0, &id));
        CLR;
        DWORD r = pDragObject(i == 3 ? h : GetDesktopWindow(), h, 0x8003, 0x4242, LoadCursorA(0, (LPCSTR)IDC_CROSS));
        const char *e = err();
        watch = 0;
        say("API user drag %d: %lx %s capture %d", i, r, e, GetCapture() != 0);
        mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
        pump(300);
    }
    DestroyWindow(under);
}

/* -------------------------------------------------------- small calls */
static volatile DWORD hung_tid;
static HWND hung_h;
static DWORD WINAPI hang_thread(void *a)
{
    MSG m;
    (void)a;
    hung_h = make(WS_OVERLAPPEDWINDOW, 300, 200, 100, 80);
    PeekMessageA(&m, 0, 0, 0, PM_REMOVE);
    hung_tid = GetCurrentThreadId();
    Sleep(9000);
    DWORD t = GetTickCount();
    while (GetTickCount() - t < 1500) {
        while (PeekMessageA(&m, 0, 0, 0, PM_REMOVE))
            DispatchMessageA(&m);
        Sleep(20);
    }
    DestroyWindow(hung_h);
    return 0;
}
static void small(HWND h)
{
    U(BOOL, IsHungThread, DWORD);
    U(BOOL, ShowWindowAsync, HWND, int);
    U(HWND, GetNextQueueWindow, HWND, int);
    U(HDESK, GetThreadDesktop, DWORD);
    U(BOOL, SetThreadDesktop, HDESK);
    U(UINT, GetWindowModuleFileNameW, HWND, LPWSTR, UINT);
    U(DWORD, RegisterNetworkCapabilities, DWORD, DWORD);
    U(void, SetDebugErrorLevel, DWORD);
    U(BOOL, PlaySoundEvent, int);
    U(BOOL, HasSystemSleepStarted, void);
    U(BOOL, UserIsSystemResumeAutomatic, void);
    U(DWORD, UserSetDeviceHoldState, DWORD, DWORD);
    U(DWORD, UserTickleTimer, DWORD);
    U(DWORD, WinOldAppHackoMatic, DWORD);
    DWORD id;
    WCHAR w[300];
#define CALL(p, text, x) if (p) { CLR; long r_ = (long)(x); const char *e_ = err(); say("API user " text ": %lx %s", r_, e_); }
    CALL(pGetThreadDesktop, "thread desktop", pGetThreadDesktop(GetCurrentThreadId()))
    CALL(pGetThreadDesktop, "thread desktop of none", pGetThreadDesktop(0x1234))
    CALL(pSetThreadDesktop, "set thread desktop", pSetThreadDesktop((HDESK)0x12345678))
    CALL(pSetThreadDesktop, "set thread desktop to another", pSetThreadDesktop((HDESK)0x44))
    for (int i = 0; i < 300; i++)
        w[i] = 0x5A;
    CALL(pGetWindowModuleFileNameW, "module name W", pGetWindowModuleFileNameW(h, w, 300))
    say("API user module name W wrote: %x %x %x %x", w[0], w[1], w[2], w[299]);
    CALL(pGetWindowModuleFileNameW, "module name W no window", pGetWindowModuleFileNameW(0, w, 300))
    CALL(pRegisterNetworkCapabilities, "network capabilities 0 0", pRegisterNetworkCapabilities(0, 0))
    CALL(pRegisterNetworkCapabilities, "network capabilities 1 1", pRegisterNetworkCapabilities(1, 1))
    CALL(pRegisterNetworkCapabilities, "network capabilities 0 0 again", pRegisterNetworkCapabilities(0, 0))
    CALL(pRegisterNetworkCapabilities, "network capabilities 3 2", pRegisterNetworkCapabilities(3, 2))
    CALL(pRegisterNetworkCapabilities, "network capabilities 3 0", pRegisterNetworkCapabilities(3, 0))
    CALL(pSetDebugErrorLevel, "debug error level", (pSetDebugErrorLevel(1), 0))
    if (pPlaySoundEvent)
        for (int i = -1; i < 12; i++) {
            CLR;
            long r = pPlaySoundEvent(i);
            const char *e = err();
            say("API user sound event %d: %ld %s", i, r, e);
        }
    CALL(pHasSystemSleepStarted, "sleep started", pHasSystemSleepStarted())
    CALL(pUserIsSystemResumeAutomatic, "resume automatic", pUserIsSystemResumeAutomatic())
    if (pUserSetDeviceHoldState)
        for (DWORD i = 0; i < 4; i++) {
            CLR;
            DWORD r = pUserSetDeviceHoldState(i & 1, i >> 1);
            const char *e = err();
            say("INFO user device hold %lu: %lx %s", i, r, e);
        }
    if (pUserTickleTimer)
        for (DWORD i = 0; i < 4; i++) {
            CLR;
            DWORD r = pUserTickleTimer(i);
            const char *e = err();
            say("INFO user tickle %lu: %lx %s", i, r, e);
        }
    if (pWinOldAppHackoMatic)
        for (DWORD i = 0; i < 5; i++) {
            CLR;
            DWORD r = pWinOldAppHackoMatic(i);
            const char *e = err();
            say("INFO user winoldap %lu: %lx %s", i, r, e);
        }
    HWND a = make(WS_OVERLAPPEDWINDOW | WS_VISIBLE, 20, 300, 100, 80), b = make(WS_OVERLAPPEDWINDOW | WS_VISIBLE, 60, 320, 100, 80);
    pump(100);
    if (pGetNextQueueWindow)
        for (int i = 0; i < 4; i++) {
            HWND from = i & 1 ? a : b;
            CLR;
            HWND n = pGetNextQueueWindow(from, i >> 1);
            const char *e = err();
            char name[40] = "";
            GetClassNameA(n, name, sizeof name);
            say("INFO user next queue window %d: %d self %d own %d %s %s", i, n != 0, n == from, n == a || n == b || n == h, name, e);
        }
    DestroyWindow(a);
    DestroyWindow(b);
    HANDLE t = CreateThread(0, 0, hang_thread, 0, 0, &id);
    while (!hung_tid)
        Sleep(10);
    CALL(pIsHungThread, "hung thread self", pIsHungThread(GetCurrentThreadId()))
    CALL(pIsHungThread, "hung thread just started", pIsHungThread(id) != 0)
    CALL(pIsHungThread, "hung thread none", pIsHungThread(0x1234))
    if (pShowWindowAsync) {
        CALL(1, "show async", pShowWindowAsync(hung_h, SW_SHOWNOACTIVATE))
        say("API user show async visible at once: %d", IsWindowVisible(hung_h));
        CALL(1, "show async again", pShowWindowAsync(hung_h, SW_SHOWNA))
        CALL(1, "show async no window", pShowWindowAsync((HWND)0x1234, SW_SHOW))
        CALL(1, "show async own", pShowWindowAsync(h, SW_HIDE))
        say("API user show async own visible at once: %d", IsWindowVisible(h));
        pump(50);
        say("API user show async own visible then: %d", IsWindowVisible(h));
        ShowWindow(h, SW_SHOW);
    }
    pump(6500);
    CALL(pIsHungThread, "hung thread after 7 s", pIsHungThread(id) != 0)
    WaitForSingleObject(t, 300);
    pump(2500);
    say("API user show async visible later: %d", IsWindowVisible(hung_h));
    WaitForSingleObject(t, 5000);
    CloseHandle(t);
}

/* ------------------------------------------------ device notifications */
static void devices(HWND h)
{
    U(HANDLE, RegisterDeviceNotificationA, HANDLE, void *, DWORD);
    U(BOOL, UnregisterDeviceNotification, HANDLE);
    static DWORD f[16];
    if (!pRegisterDeviceNotificationA || !pUnregisterDeviceNotification)
        return;
    static const struct { const char *n; DWORD size, type, flags; int win; } c[] = {
        { "interface", 32, 5, 0, 1 },   { "interface short", 28, 5, 0, 1 }, { "interface small", 27, 5, 0, 1 },
        { "all classes", 32, 5, 4, 1 }, { "no window", 32, 5, 0, 0 },       { "bad window", 32, 5, 0, 2 },
        { "service", 32, 5, 1, 1 },     { "volume", 20, 2, 0, 1 },          { "port", 16, 3, 0, 1 },
        { "oem", 20, 0, 0, 1 },         { "handle none", 44, 6, 0, 1 },     { "net", 20, 4, 0, 1 },
        { "size 0", 0, 5, 0, 1 },       { "flags 2", 32, 5, 2, 1 },         { "type 9", 32, 9, 0, 1 },
    };
    for (unsigned i = 0; i < sizeof c / sizeof c[0]; i++) {
        memset(f, 0, sizeof f);
        f[0] = c[i].size;
        f[1] = c[i].type;
        f[3] = 0x53F56307, f[4] = 0x11D0B6BF, f[5] = 0xA000F294, f[6] = 0x8BFB1EC9;
        CLR;
        HANDLE n = pRegisterDeviceNotificationA(c[i].win == 1 ? h : c[i].win ? (HWND)0x1234 : 0, f, c[i].flags);
        const char *e = err();
        CLR;
        BOOL u = pUnregisterDeviceNotification(n);
        const char *e2 = err();
        CLR;
        BOOL v = pUnregisterDeviceNotification(n);
        const char *e3 = err();
        say("API user device notification %s: %d %s end %d %s again %d %s", c[i].n, n != 0, e, u, e2, v, e3);
    }
    CLR;
    HANDLE n = pRegisterDeviceNotificationA(h, 0, 0);
    say("API user device notification no filter: %d %s", n != 0, err());
    CLR;
    BOOL u = pUnregisterDeviceNotification((HANDLE)0x5678);
    say("API user device notification end a bad one: %d %s", u, err());
}

/* ----------------------------------------------------- ending a task */
static void press(int vk) { keybd_event((BYTE)vk, (BYTE)MapVirtualKeyA((UINT)vk, 0), 0, 0); keybd_event((BYTE)vk, (BYTE)MapVirtualKeyA((UINT)vk, 0), KEYEVENTF_KEYUP, 0); }
static volatile int box_key;
static DWORD WINAPI box_keys(void *a)
{
    char text[60];
    (void)a;
    Sleep(1000);
    HWND h = GetForegroundWindow();
    GetWindowTextA(h, text, sizeof text);
    say("INFO user system box in front: '%s'", text);
    press(box_key);
    return 0;
}
/* the program that is to be ended: APIPROBE /VICTIM<n> */
void victim(int how)
{
    MSG m;
    HWND h = make(WS_OVERLAPPEDWINDOW | WS_VISIBLE, 200, 100, 200, 100);
    SetWindowTextA(h, "APIPROBE victim");
    pump(100);
    if (how == 2)
        Sleep(30000);                   /* does not respond */
    watch = 3;
    say("INFO user victim runs");
    while (GetMessageA(&m, 0, 0, 0)) {
        if (how == 1 && m.message == WM_CLOSE)
            continue;
        DispatchMessageA(&m);
        if (!IsWindow(h))
            PostQuitMessage(33);
    }
    ExitProcess(33);
}
/* a program that answers (how 0), or one that does not (2); the key is for
 * the box that asks */
static const struct { int how, down, force, key; } ends[] = {
    { 0, 0, 0, VK_ESCAPE }, { 0, 0, 0, VK_RETURN }, { 0, 0, 1, VK_RETURN }, { 0, 1, 0, VK_RETURN },
    { 2, 0, 0, VK_RETURN }, { 2, 0, 1, VK_RETURN }, { 2, 1, 1, VK_RETURN }, { 1, 0, 1, VK_ESCAPE },
};
static void end_task(const char *me, int only)
{
    U(BOOL, EndTask, HWND, BOOL, BOOL);
    if (!pEndTask)
        return;
    CLR;
    BOOL r = pEndTask((HWND)0x1234, 0, 0);
    say("API user end task no window: %d %s", r, err());
    for (int i = 0; i < (only < 0 ? 2 : 8); i++) {   /* the slow ones only by name */
        STARTUPINFOA si;
        PROCESS_INFORMATION pi;
        char cmd[MAX_PATH + 20];
        DWORD id;
        if (only >= 0 && i != only)
            continue;
        memset(&si, 0, sizeof si);
        si.cb = sizeof si;
        wsprintfA(cmd, "%s /T /VICTIM%d", me, ends[i].how);
        if (!CreateProcessA(0, cmd, 0, 0, 0, 0, 0, 0, &si, &pi))
            return;
        HWND h = 0;
        for (int k = 0; k < 100 && !(h = FindWindowA(cls, "APIPROBE victim")); k++)
            Sleep(50);
        Sleep(ends[i].how == 2 ? 7000 : 500);
        box_key = ends[i].key;
        HANDLE k = CreateThread(0, 0, box_keys, 0, 0, &id);
        DWORD t = GetTickCount();
        CLR;
        r = pEndTask(h, ends[i].down, ends[i].force);
        const char *e = err();
        t = GetTickCount() - t;
        DWORD w = WaitForSingleObject(pi.hProcess, 3000), code = 0;
        GetExitCodeProcess(pi.hProcess, &code);
        say("API user end task %d, shut down %d force %d key %d: %d %s wait %lu code %lx", ends[i].how, ends[i].down, ends[i].force,
            ends[i].key, r, e, w, code);
        say("INFO user end task took %lu", t);
        TerminateProcess(pi.hProcess, 0);
        WaitForSingleObject(k, 5000);
        CloseHandle(k);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        pump(200);
    }
}

/* ------------------------------------------------------- rectangles */
static void rects(void)
{
    U(BOOL, AlignRects, RECT *, DWORD, DWORD, DWORD);
    static const struct { int n, primary; RECT r[4]; } c[] = {
        { 1, 0, { { 5, 7, 645, 487 } } },
        { 2, 0, { { 0, 0, 640, 480 }, { 640, 0, 1280, 480 } } },
        { 2, 0, { { 0, 0, 640, 480 }, { 700, 10, 1500, 610 } } },
        { 2, 0, { { 0, 0, 640, 480 }, { 600, 100, 1400, 700 } } },
        { 2, 1, { { 0, 0, 640, 480 }, { 640, 0, 1440, 600 } } },
        { 2, 0, { { 100, 100, 740, 580 }, { -700, 100, -60, 580 } } },
        { 2, 0, { { 0, 0, 640, 480 }, { 0, 0, 640, 480 } } },
        { 2, 0, { { 0, 0, 640, 480 }, { 3, 477, 643, 957 } } },
        { 3, 0, { { 0, 0, 640, 480 }, { 700, 0, 1340, 480 }, { 1500, 50, 2300, 650 } } },
        { 3, 1, { { 0, 0, 640, 480 }, { 300, 200, 940, 680 }, { 100, -900, 740, -420 } } },
        { 2, 0, { { 0, 0, 640, 480 }, { 900, 900, 1540, 1380 } } },
        { 4, 2, { { 0, 0, 640, 480 }, { 641, 1, 1281, 481 }, { 2, 482, 642, 962 }, { 645, 485, 1285, 965 } } },
        { 2, 0, { { 0, 0, 640, 480 }, { 600, 100, 700, 200 } } },
        { 2, 5, { { 10, 10, 650, 490 }, { 650, 10, 1290, 490 } } },
    };
    if (!pAlignRects)
        return;
    for (unsigned i = 0; i < sizeof c / sizeof c[0]; i++)
        for (DWORD f = 0; f < 32; f = f == 0 ? 1 : f * 2) {
            RECT r[4];
            char s[200], *p = s;
            *s = 0;
            for (int k = 0; k < 4; k++)
                r[k] = c[i].r[k];
            CLR;
            BOOL b = pAlignRects(r, (DWORD)c[i].n, (DWORD)c[i].primary, f);
            const char *e = err();
            for (int k = 0; k < c[i].n; k++)
                p += wsprintfA(p, " (%ld %ld %ld %ld)", r[k].left, r[k].top, r[k].right, r[k].bottom);
            say("API user align %u flags %lx: %d %s%s", i, f, b, e, s);
        }
}

static int on(const char *only, const char *name)
{
    if (!*only)
        return 1;
    while (*name && *only == *name)
        only++, name++;
    return !*name;
}
void user(const char *me, const char *only, int pics)
{
    usr = GetModuleHandleA("USER32.DLL");
    pictures = pics;
    HWND h = make(WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100, 300, 200);
    SetForegroundWindow(h);
    pump(200);
    if (on(only, "rects")) rects();
    if (on(only, "captions")) captions(h);
    if (on(only, "temp")) colours_temp();
    if (on(only, "cursors")) cursors();
    if (on(only, "devices")) devices(h);
    if (on(only, "points")) points();
    if (on(only, "block")) block();
    if (on(only, "drag")) drag(h);
    if (on(only, "small")) small(h);
    if (on(only, "endtask")) end_task(me, -1);
    if (only[0] == 'e' && only[3] >= '0' && only[3] < '8')
        end_task(me, only[3] - '0');    /* end0 to end7: one of them */
    DestroyWindow(h);
}
