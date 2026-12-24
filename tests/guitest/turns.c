/* SPDX-License-Identifier: GPL-2.0-or-later
 * Windows and USER32's drawing while other threads take the CPU whenever
 * they may (H08c, H08d): loops of one short call let the others run, the
 * messages of a window's life come in their order also when two threads
 * make windows at once, and the pixels are those drawn alone.
 * TURNTEST.EXE (TURNS_MAIN) is only these, for Windows 98 too, where
 * GUITEST does not load. */
#include "guitest.h"

#define W 120                           /* what is drawn on */
#define H 60

static volatile LONG spun, stop;
static HINSTANCE inst;
static DWORD first;                     /* the thread of the checks; the other one has log 1 */
static char seq[2][600];
static int nseq[2];

static DWORD WINAPI spinner(void *arg)
{
    (void)arg;
    while (!stop)
        if (!(++spun & 0xFFF))
            Sleep(0);
    return 0;
}
static DWORD WINAPI waker(void *arg)
{
    (void)arg;
    while (!stop)
        Sleep(1);
    return 0;
}

/* ------------------------------------------------- the life of a window */

static void put(char c)
{
    int t = GetCurrentThreadId() != first;
    if (nseq[t] < (int)sizeof seq[t] - 1)
        seq[t][nseq[t]++] = c;
    seq[t][nseq[t]] = 0;
}

static void draw(HDC dc);
static HWND make(HWND p, int x, int y, int cx, int cy)
{
    return CreateWindowExA(p ? 0 : WS_EX_TOPMOST, "GuiTestTurn", "turn", p ? WS_CHILD | WS_VISIBLE : WS_POPUP, x, y, cx, cy, p,
                           NULL, inst, NULL);
}

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    static const struct { UINT m; char c; } names[] = {
        { WM_NCCREATE, 'n' }, { WM_CREATE, 'c' }, { WM_SIZE, 's' }, { WM_MOVE, 'm' }, { WM_SHOWWINDOW, 'v' },
        { WM_WINDOWPOSCHANGING, 'w' }, { WM_WINDOWPOSCHANGED, 'x' }, { WM_ERASEBKGND, 'e' }, { WM_PAINT, 'p' },
        { WM_PARENTNOTIFY, 'l' }, { WM_DESTROY, 'd' }, { WM_NCDESTROY, 'z' },
    };
    int child = (GetWindowLongA(h, GWL_STYLE) & WS_CHILD) != 0;
    for (int i = 0; i < (int)(sizeof names / sizeof *names); i++)
        if (names[i].m == m)
            put((char)(child ? names[i].c : names[i].c - 32));
    if (m == WM_CREATE && !child) {     /* windows come and go inside the call that makes one */
        HWND c = make(h, 0, 0, 10, 10);
        if (!c || !DestroyWindow(c))
            return -1;
    }
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        draw(BeginPaint(h, &ps));
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

/* The other thread may already have a new window with the old handle */
static int gone(HWND h)
{
    return !IsWindow(h) || GetWindowThreadProcessId(h, NULL) != GetCurrentThreadId();
}

/* everything a call says is in the log */
static void life(int x)
{
    int t = GetCurrentThreadId() != first;
    nseq[t] = 0;
    HWND p = make(NULL, x, 10, 100, 80), c = make(p, 5, 5, 50, 40);
    put(p && c ? ' ' : '!');
    ShowWindow(p, SW_SHOWNA);
    put(UpdateWindow(p) ? ' ' : '!');
    MoveWindow(c, 10, 8, 60, 30, TRUE);
    UpdateWindow(p);
    put(' ');
    SetWindowPos(p, NULL, x + 5, 15, 90, 80, SWP_NOZORDER | SWP_NOACTIVATE);
    put(' ');
    RedrawWindow(p, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
    put(' ');
    ShowWindow(p, SW_HIDE);
    put(' ');
    put(DestroyWindow(p) && gone(p) && gone(c) ? '.' : '!');
}

static volatile LONG lives, wrong;
static char want[600];
static DWORD WINAPI other(void *arg)
{
    (void)arg;
    while (!stop) {
        life(400);
        if (!same(seq[1], want))
            wrong = 1;
        lives++;
    }
    return 0;
}

/* --------------------------------------------------------------- drawing */

static void draw(HDC dc)
{
    RECT r = { 2, 2, 60, 20 }, e = { 2, 24, 50, 44 }, b = { 60, 24, 100, 44 }, f = { 64, 2, 110, 20 };
    char t[40];
    FillRect(dc, &r, (HBRUSH)(COLOR_BTNFACE + 1));
    FrameRect(dc, &r, (HBRUSH)GetStockObject(BLACK_BRUSH));
    wsprintfA(t, "%s %03d\t%lX", "Text", 7, 0xABCDUL);
    DrawTextA(dc, t, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_EXPANDTABS);
    DrawEdge(dc, &e, EDGE_SUNKEN, BF_RECT | BF_MIDDLE);
    DrawFrameControl(dc, &b, DFC_BUTTON, DFCS_BUTTONPUSH);
    DrawFocusRect(dc, &e);
    InvertRect(dc, &f);
    TabbedTextOutA(dc, 64, 4, "a\tb", 3, 0, NULL, 64);
    DrawIcon(dc, 80, 20, LoadIconA(NULL, (LPCSTR)IDI_ASTERISK));
    DrawStateA(dc, NULL, NULL, (LPARAM)"Off", 0, 4, 46, 0, 0, DST_TEXT | DSS_DISABLED);
}

static DWORD picture(void)
{
    BITMAPINFO bi = { { sizeof bi.bmiHeader, W, H, 1, 32, 0, 0, 0, 0, 0, 0 }, { { 0, 0, 0, 0 } } };
    DWORD *bits, sum = 0;
    HDC dc = CreateCompatibleDC(NULL);
    HBITMAP b = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
    if (!dc || !b)
        fail(278, "a bitmap to draw on");
    HGDIOBJ o = SelectObject(dc, b);
    PatBlt(dc, 0, 0, W, H, WHITENESS);
    draw(dc);
    GdiFlush();
    for (int i = 0; i < W * H; i++)
        sum = (sum << 5 | sum >> 27) + (bits[i] & 0xFFFFFF);
    SelectObject(dc, o);
    DeleteObject(b);
    DeleteDC(dc);
    return sum;
}

/* ------------------------------------------- loops of one kind of call */

static HDC on;                          /* the bitmap that the loops draw on */
static int do_window(void) { return DestroyWindow(make(NULL, 10, 10, 20, 20)); }
static int do_text(void) { char t[40]; return wsprintfA(t, "%s %05d", "number", 77) == 12; }
static int do_fill(void) { RECT r = { 0, 0, 40, 40 }; return FillRect(on, &r, (HBRUSH)(COLOR_WINDOW + 1)); }
static int do_label(void) { RECT r = { 0, 0, 90, 20 }; return DrawTextA(on, "A label", -1, &r, DT_SINGLELINE); }
static int do_edge(void) { RECT r = { 0, 0, 40, 40 }; return DrawEdge(on, &r, EDGE_RAISED, BF_RECT); }
/* USER32 reads the BIOS's flags in the page at 0, for which the kernel steps through one instruction:
 * nearly all of the first call, a small part of the other one */
static int do_key(void) { return GetKeyState(VK_F24) >= 0; }
static int do_mouse(void)
{
    static int x;
    MSG m;
    SetCursorPos(20 + (x ^= 1), 20);
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
        DispatchMessageA(&m);
    return 1;
}
static const struct { const char *name; int (*fn)(void); } loops[] = {
    { "CreateWindowEx and DestroyWindow", do_window }, { "wsprintf", do_text }, { "FillRect", do_fill },
    { "DrawText", do_label }, { "DrawEdge", do_edge }, { "GetKeyState", do_key },
    { "SetCursorPos and PeekMessage", do_mouse },
};

void test_turns(void)
{
    char b[800];
    DWORD id;
    inst = GetModuleHandleA(NULL);
    first = GetCurrentThreadId();
    stop = 0;
    WNDCLASSA wc = { 0, proc, 0, 0, inst, NULL, NULL, (HBRUSH)(COLOR_WINDOW + 1), NULL, "GuiTestTurn" };
    if (!RegisterClassA(&wc))
        fail(276, "register the class of the turns");
    /* alone first */
    life(200);
    lstrcpyA(want, seq[0]);
    wsprintfA(b, "turns: %s", want);
    note(b);
    DWORD sum = picture();

    HANDLE spin = CreateThread(NULL, 0, spinner, NULL, 0, &id), wake = CreateThread(NULL, 0, waker, NULL, 0, &id);
    SetThreadPriority(wake, THREAD_PRIORITY_TIME_CRITICAL);
    on = CreateCompatibleDC(NULL);
    HBITMAP bmp = CreateBitmap(100, 50, 1, 1, NULL);
    HGDIOBJ o = SelectObject(on, bmp);
    POINT was;
    GetCursorPos(&was);
    HWND under = make(NULL, 0, 0, 60, 60);      /* the mouse moves over it */
    ShowWindow(under, SW_SHOWNA);
    for (int i = 0; i < (int)(sizeof loops / sizeof *loops); i++) {
        LONG last = spun;
        int turns = 0;
        for (DWORD t = GetTickCount(); GetTickCount() - t < 500; last = spun) {
            /* most of the time inside the call: the tick finds the program's own code seldom */
            for (int k = 0; k < 20; k++)
                if (!loops[i].fn())
                    fail(276, loops[i].name);
            turns += spun != last;
        }
        wsprintfA(b, "a thread that only calls %s let others run %d times in half a second", loops[i].name, turns);
        if (turns < 2)                  /* Windows 98 SE: 2 or more */
            fail(276, b);
        note(b);
    }
    DestroyWindow(under);
    SetCursorPos(was.x, was.y);
    SelectObject(on, o);
    DeleteObject(bmp);
    DeleteDC(on);

    /* two threads make, move and destroy windows at once */
    HANDLE th = CreateThread(NULL, 0, other, NULL, 0, &id);
    int rounds = 0;
    for (DWORD t = GetTickCount(); GetTickCount() - t < 1500 || lives < 5; rounds++) {
        life(200);
        if (!same(seq[0], want))
            fail(277, seq[0]);
        if (wrong)
            fail(277, "the other thread's messages");
        if (picture() != sum)
            fail(278, "other pixels than alone");
        if (GetTickCount() - t > 20000)
            fail(277, "the other thread makes no windows");
    }
    stop = 1;
    if (WaitForSingleObject(spin, 5000) || WaitForSingleObject(wake, 5000) || WaitForSingleObject(th, 5000))
        fail(278, "the end of the threads");
    CloseHandle(spin);
    CloseHandle(wake);
    CloseHandle(th);
    UnregisterClassA("GuiTestTurn", inst);
    wsprintfA(b, "turns: windows and pictures %d times, the other thread's windows %ld", rounds, lives);
    note(b);
}

#ifdef TURNS_MAIN
static void say(const char *a, const char *b)
{
    for (; *a; a++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*a));
    if (b)
        say(b, NULL);
}
int same(const char *a, const char *b) { return !lstrcmpA(a, b); }
void note(const char *what) { say("TURNTEST ", what); say("\r\n", NULL); }
void fail(int n, const char *what)
{
    say("TURNTEST FAIL: ", what);
    say("\r\n", NULL);
    ExitProcess((UINT)n);
}
void WINAPI start(void)
{
    test_turns();
    note("done");
    ExitProcess(0);
}
#endif
