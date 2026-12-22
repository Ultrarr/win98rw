/* TASKPROBE.EXE - who may take the foreground, and which windows have a
 * taskbar button, on Windows 98 and win98rw.
 *
 * Foreground: the probe has no window. It starts a second copy of itself
 * ("the program") that shows a window and calls SetForegroundWindow, after
 * the user opened and closed the Start menu, after a program that had the
 * foreground ended, and so on. The program logs what it got.
 * Buttons: windows of many kinds are shown, hidden and changed. On Windows
 * 98 the taskbar's tab control tells how many buttons there are. Our
 * taskbar has none, so there "@SHOT name" pictures show them.
 *
 * A driver outside sends the keys and takes the pictures: tools/fsprobe/
 * fsdrive.py answers the "@KEY x" and "@SHOT name" lines. The log goes to
 * the emulator's debug console and to C:\TASKPROB.LOG (not with /T).
 * Parts: /F foreground only, /B buttons only, /Q the last
 * two foreground cases only, /L a list of the top-level windows and
 * nothing else. Without switches they are taken from C:\TASKPROB.ARG when it exists (WIN.INI's run= passes none).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <commctrl.h>
#include <stddef.h>

static char self[MAX_PATH];
static int no_file, quick;

void *memset(void *d, int c, size_t n)
{
    char *p = d;
    while (n--)
        *p++ = (char)c;
    return d;
}

static void note(const char *s)
{
    if (!no_file) {
        HANDLE f = CreateFileA("C:\\TASKPROB.LOG", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, 0, NULL);
        if (f != INVALID_HANDLE_VALUE) {
            DWORD n;
            SetFilePointer(f, 0, NULL, FILE_END);
            WriteFile(f, s, (DWORD)lstrlenA(s), &n, NULL);
            WriteFile(f, "\r\n", 2, &n, NULL);
            CloseHandle(f);
        }
    }
    for (; *s; s++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
    __asm__ volatile("outb %0, $0xe9" :: "a"((char)'\n'));
}

static void settle(int ms)
{
    MSG m;
    for (DWORD t = GetTickCount(); GetTickCount() - t < (DWORD)ms; Sleep(20))
        while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
}

static void fg_note(const char *who, const char *when, HWND mine)
{
    char s[256], c[64] = "none", t[64] = "";
    HWND f = GetForegroundWindow();
    if (f) {
        GetClassNameA(f, c, sizeof c);
        GetWindowTextA(f, t, sizeof t);
    }
    wsprintfA(s, "TASKPROBE: %s %s: foreground %s \"%s\"%s", who, when, f && f == mine ? "MINE" : c, t,
              mine && IsIconic(mine) ? " (mine is minimized)" : "");
    note(s);
}

static void key(const char *k)
{
    char s[64];
    wsprintfA(s, "@KEY %s", k);
    note(s);
    settle(2500);
}

/* ---------------------------------------------------------- the program */

static const char *who = "program";

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    char s[128];
    if (m == WM_ACTIVATEAPP || m == WM_ACTIVATE || m == WM_SETFOCUS || m == WM_KILLFOCUS) {
        wsprintfA(s, "TASKPROBE: %s %s %x", who, m == WM_ACTIVATEAPP ? "ACTIVATEAPP" : m == WM_ACTIVATE ? "ACTIVATE" :
                  m == WM_SETFOCUS ? "SETFOCUS" : "KILLFOCUS", LOWORD(w));
        note(s);
    }
    return DefWindowProcA(h, m, w, l);
}

static void reg(void)
{
    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = "TaskProbe";
    RegisterClassA(&wc);
}

static HWND make(DWORD ex, DWORD style, const char *title, HWND owner)
{
    return CreateWindowExA(ex, "TaskProbe", title, style, 40, 40, 300, 120, owner, NULL, GetModuleHandleA(NULL), NULL);
}

#define OV WS_OVERLAPPEDWINDOW
static HANDLE start(char k);

static void ask(HWND h)
{
    BOOL r = SetForegroundWindow(h);
    char s[80];
    wsprintfA(s, "TASKPROBE: %s SetForegroundWindow %d", who, r);
    note(s);
    fg_note(who, "asked", h);
}

/* C<letter>:
 * s  shows its window, no SetForegroundWindow
 * f  shows it and calls SetForegroundWindow
 * d  the same 4 s after its start
 * g  like f with a window that covers the screen
 * e  like f, 8 s after its start (the user has typed elsewhere meanwhile)
 * h  shows its window without activating it and asks 3 s later
 * i  shows a first window (a splash screen), destroys it, and shows a
 *    second one 1 s later
 * j  the same with 8 s between them (the user has typed elsewhere)
 * m  shows a first window, starts "w", which takes the foreground, and
 *    shows a second one 3 s later, while "w" has it
 * n  the same 7 s later (the user has typed into "w")
 * w  like s for 12 s
 * b  shows its window minimized and asks 8 s later (ditto)
 * l  a launcher: starts "f" and ends */
static void program(char k)
{
    static char name[] = "program ?";
    HWND h;
    name[8] = k;
    who = name;
    if (k == 'l') {
        CloseHandle(start('f'));
        return;
    }
    reg();
    if (k == 'd' || k == 'e')
        Sleep(k == 'd' ? 4000 : 8000);
    if (k == 'i' || k == 'j') {
        h = make(0, WS_POPUP | WS_BORDER, "splash", NULL);
        ShowWindow(h, SW_SHOWNORMAL);
        fg_note(who, "splash shown", h);
        settle(1000);
        DestroyWindow(h);
        fg_note(who, "splash gone", NULL);
        settle(k == 'i' ? 1000 : 8000);
    }
    if (k == 'm' || k == 'n') {
        h = make(0, OV, "first", NULL);
        ShowWindow(h, SW_SHOWNORMAL);
        fg_note(who, "first shown", h);
        settle(1000);
        CloseHandle(start('w'));
        settle(k == 'm' ? 3000 : 7000);
        fg_note(who, "after w", h);
    }
    h = k == 'g' ? CreateWindowExA(0, "TaskProbe", "program", WS_POPUP, 0, 0, GetSystemMetrics(SM_CXSCREEN),
                                   GetSystemMetrics(SM_CYSCREEN), NULL, NULL, GetModuleHandleA(NULL), NULL)
                 : make(0, WS_OVERLAPPEDWINDOW, "program", NULL);
    ShowWindow(h, k == 'b' ? SW_SHOWMINNOACTIVE : k == 'h' ? SW_SHOWNA : SW_SHOWNORMAL);
    fg_note(who, "shown", h);
    if (k == 'b' || k == 'h')
        settle(k == 'b' ? 8000 : 3000);
    if (k != 's' && k != 'w')
        ask(h);
    settle(k == 'w' ? 12000 : 1500);
    fg_note(who, "later", h);
    DestroyWindow(h);
    settle(300);
}

static HANDLE start(char k)
{
    char cmd[MAX_PATH + 16];
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    wsprintfA(cmd, "%s C%c%s", self, k, no_file ? " /T" : "");
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
        return NULL;
    CloseHandle(pi.hThread);
    return pi.hProcess;
}

static void start_menu(void)
{
    key("ctrl-esc");
    key("esc");
}

/* typed: Start is opened and closed while the program runs */
static void run(const char *what, char k, int typed)
{
    char s[160];
    wsprintfA(s, "TASKPROBE: == %c: %s", k, what);
    note(s);
    fg_note("probe", "before", NULL);
    HANDLE p = start(k);
    if (typed) {
        settle(1500);
        start_menu();
        fg_note("probe", "Start closed", NULL);
    }
    if (p) {
        WaitForSingleObject(p, 30000);
        CloseHandle(p);
    }
    settle(k == 'l' ? 4000 : 500);
    fg_note("probe", "after", NULL);
}

static void foreground(void)
{
    if (quick)
        goto last;
    run("first start, no input", 'f', 0);
    start_menu();
    run("Start opened and closed before it", 'f', 0);
    run("again at once", 'f', 0);
    run("shows its window only", 's', 0);
    run("slow to show its window", 'd', 0);
    run("full screen", 'g', 0);
    run("started by a launcher that ended", 'l', 0);
    run("asks 3 s after an inactive show", 'h', 0);
    run("second window after a splash screen", 'i', 0);
    run("Start opened and closed before its first window", 'e', 1);
    run("Start opened and closed after its splash screen", 'j', 1);
    run("Start opened and closed while it runs", 'b', 1);
last:
    run("second window while its child has the foreground", 'm', 0);
    settle(10000);
    note("TASKPROBE: == n: the same after a key for the child");
    HANDLE p = start('n');
    settle(4000);
    key("x");
    WaitForSingleObject(p, 30000);
    CloseHandle(p);
    settle(8000);
}

/* ---------------------------------------------------------- the buttons */

static HWND tabs;               /* Windows 98's button bar */

static BOOL CALLBACK find_tabs(HWND h, LPARAM l)
{
    char c[64];
    (void)l;
    GetClassNameA(h, c, sizeof c);
    if (!lstrcmpiA(c, "SysTabControl32"))
        tabs = h;
    return !tabs;
}

static void buttons(const char *what)
{
    char s[200];
    settle(700);
    if (!tabs) {
        static int n;
        wsprintfA(s, "TASKPROBE: button %s: see task%02d", what, ++n);
        note(s);
        wsprintfA(s, "@SHOT task%02d", n);
        note(s);
        settle(1800);
        return;
    }
    wsprintfA(s, "TASKPROBE: button %s: %d", what, (int)SendMessageA(tabs, TCM_GETITEMCOUNT, 0, 0));
    note(s);
}

static void bar_rules(void)
{
    HWND h, o;
    HWND bar = FindWindowA("Shell_TrayWnd", NULL);
    if (bar)
        EnumChildWindows(bar, find_tabs, 0);
    who = "window";
    reg();
    buttons("nothing");

    h = make(0, OV, "titled", NULL); ShowWindow(h, SW_SHOW); buttons("titled");
    ShowWindow(h, SW_HIDE); buttons("titled, hidden");
    ShowWindow(h, SW_SHOWNA); buttons("titled, shown again NA");
    SetWindowPos(h, NULL, 0, 0, 0, 0, SWP_HIDEWINDOW | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    buttons("titled, SWP_HIDEWINDOW");
    ShowWindow(h, SW_SHOW);
    SetWindowLongA(h, GWL_STYLE, GetWindowLongA(h, GWL_STYLE) & ~WS_VISIBLE); buttons("titled, WS_VISIBLE cleared");
    SetWindowLongA(h, GWL_STYLE, GetWindowLongA(h, GWL_STYLE) | WS_VISIBLE);
    DestroyWindow(h); buttons("destroyed");

    h = make(0, OV, "", NULL); ShowWindow(h, SW_SHOW); buttons("overlapped without a title");
    SetWindowTextA(h, "named later"); buttons("title set later");
    SetWindowTextA(h, ""); buttons("title removed");
    DestroyWindow(h);
    h = make(0, WS_POPUP, "", NULL); ShowWindow(h, SW_SHOW); buttons("popup without a title");
    DestroyWindow(h);
    h = make(0, WS_POPUP, "", NULL); ShowWindow(h, SW_SHOWNA); buttons("popup without a title, NA");
    DestroyWindow(h);
    h = make(0, WS_POPUP, "popup", NULL); ShowWindow(h, SW_SHOW); buttons("popup with a title");
    DestroyWindow(h);
    h = make(0, WS_POPUP, "empty", NULL); SetWindowPos(h, NULL, 0, 0, 0, 0, SWP_SHOWWINDOW); buttons("popup of size 0");
    DestroyWindow(h);
    h = make(0, OV, "far", NULL); SetWindowPos(h, NULL, 3000, 3000, 200, 100, SWP_SHOWWINDOW); buttons("off the screen");
    DestroyWindow(h);
    h = make(0, OV | WS_DISABLED, "disabled", NULL); ShowWindow(h, SW_SHOW); buttons("disabled");
    DestroyWindow(h);
    h = make(WS_EX_TOOLWINDOW, OV, "tool", NULL); ShowWindow(h, SW_SHOW); buttons("tool window");
    DestroyWindow(h);
    h = make(WS_EX_TOOLWINDOW | WS_EX_APPWINDOW, OV, "tool app", NULL); ShowWindow(h, SW_SHOW); buttons("tool + app window");
    DestroyWindow(h);

    o = make(0, OV, "owner", NULL);
    h = make(0, OV, "owned", o); ShowWindow(h, SW_SHOW); buttons("owned, hidden owner");
    ShowWindow(h, SW_HIDE);
    SetWindowLongA(h, GWL_EXSTYLE, WS_EX_APPWINDOW); ShowWindow(h, SW_SHOW); buttons("owned app window, hidden owner");
    ShowWindow(o, SW_SHOW); buttons("owned app window and its owner");
    DestroyWindow(h); buttons("the owner alone");
    ShowWindow(o, SW_HIDE); buttons("the owner hidden");
    DestroyWindow(o); buttons("nothing left");

    /* last: Windows 98 may leave a button behind */
    h = make(0, OV, "becomes tool", NULL); ShowWindow(h, SW_SHOW);
    SetWindowLongA(h, GWL_EXSTYLE, WS_EX_TOOLWINDOW); buttons("made a tool window while shown");
    ShowWindow(h, SW_HIDE); ShowWindow(h, SW_SHOW); buttons("the same, hidden and shown");
    DestroyWindow(h); buttons("tool window destroyed");
    h = make(WS_EX_TOOLWINDOW, OV, "was tool", NULL); ShowWindow(h, SW_SHOW);
    SetWindowLongA(h, GWL_EXSTYLE, 0); buttons("no longer a tool window, still shown");
    ShowWindow(h, SW_HIDE); ShowWindow(h, SW_SHOW); buttons("that one hidden and shown");
    DestroyWindow(h); buttons("that one destroyed");
}

/* /L: every top-level window, topmost first, hidden ones too */
static BOOL CALLBACK list_one(HWND h, LPARAM l)
{
    char s[400], c[64] = "", t[80] = "";
    RECT r = { 0, 0, 0, 0 };
    DWORD pid = 0;
    (void)l;
    GetClassNameA(h, c, sizeof c);
    GetWindowTextA(h, t, sizeof t);
    GetWindowRect(h, &r);
    GetWindowThreadProcessId(h, &pid);
    wsprintfA(s, "TASKPROBE: window %04x pid %lx %s%s style %08lx ex %08lx owner %04x %d,%d %dx%d class \"%s\" title \"%s\"",
              (unsigned)(UINT_PTR)h, (unsigned long)pid, IsWindowVisible(h) ? "shown" : "hidden", IsIconic(h) ? " minimized" : "",
              (unsigned long)GetWindowLongA(h, GWL_STYLE), (unsigned long)GetWindowLongA(h, GWL_EXSTYLE),
              (unsigned)(UINT_PTR)GetWindow(h, GW_OWNER), (int)r.left, (int)r.top, (int)(r.right - r.left),
              (int)(r.bottom - r.top), c, t);
    note(s);
    return TRUE;
}

void __stdcall start_(void) __asm__("_start@0");
void __stdcall start_(void)
{
    int f = 1, b = 1;
    char prog = 0, list = 0;
    GetModuleFileNameA(NULL, self, sizeof self);
    const char *c = GetCommandLineA();
    if (*c == '"')
        for (c++; *c && *c != '"'; c++) ;
    while (*c && *c != ' ')
        c++;
    static char arg[64] = " ";
    HANDLE a = CreateFileA("C:\\TASKPROB.ARG", GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (a != INVALID_HANDLE_VALUE) {
        DWORD n;
        ReadFile(a, arg + 1, sizeof arg - 2, &n, NULL);
        CloseHandle(a);
        const char *t = c;
        while (*t == ' ' || *t == '"')
            t++;
        if (!*t)
            c = arg;
    }
    for (; *c; c++) {
        if (*c == '/' && (c[1] | 32) == 't') no_file = 1;
        if (*c == '/' && (c[1] | 32) == 'f') b = 0;
        if (*c == '/' && (c[1] | 32) == 'q') quick = 1;
        if (*c == '/' && (c[1] | 32) == 'b') f = 0;
        if (*c == '/' && (c[1] | 32) == 'l') list = 1;
        if (c[-1] == ' ' && *c == 'C' && c[1])
            prog = c[1];
    }
    if (prog) {
        program(prog);
        ExitProcess(0);
    }
    if (list) {
        note("TASKPROBE: windows");
        EnumWindows(list_one, 0);
        note("TASKPROBE: done");
        ExitProcess(0);
    }
    settle(3000);
    if (f)
        foreground();
    if (b)
        bar_rules();
    note("TASKPROBE: done");
    ExitProcess(0);
}
