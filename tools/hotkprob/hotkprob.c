/* HOTKPROB.EXE - hot keys and the Windows key, on Windows 98 and win98rw.
 *
 * /R  RegisterHotKey's and UnregisterHotKey's answers, and which keys with
 *     the Windows key the shell holds.
 * /K  real keys: what the window in front gets (messages), which top-level
 *     windows come and go and what is minimized, after each key. A driver
 *     outside presses them: tools/fsprobe/fsdrive.py answers the "@KEY x"
 *     and "@SHOT name" lines.
 * /H  a program's own hot keys, pressed the same way.
 * /L  the keys while a program holds the system's own ones back.
 * Without switches all; they are taken from C:\HOTKPROB.ARG when it exists
 * (WIN.INI's run= passes none). The log goes to the emulator's debug console
 * and to C:\HOTKPROB.LOG.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <stddef.h>
#include <ddraw.h>
#include "../../tests/lib/probe.h"

#ifndef MOD_WIN
#define MOD_WIN 8
#endif

static HWND win, second;
static int listening;
static DWORD asked;             /* when the key was asked for */

/* ------------------------------------------------ top-level windows shown */

#define MAXW 64
static struct seen { HWND h; int iconic; } was[MAXW], now[MAXW];
static int nwas, nnow;

static BOOL CALLBACK each(HWND h, LPARAM lp)
{
    if (IsWindowVisible(h) && nnow < MAXW) {
        now[nnow].h = h;
        now[nnow++].iconic = IsIconic(h);
    }
    return TRUE;
}

static void tell(const char *what, HWND h)
{
    char s[320], c[64] = "?", t[64] = "";
    GetClassNameA(h, c, sizeof c);
    GetWindowTextA(h, t, sizeof t);
    wsprintfA(s, "HOTKPROBE:   %s %s \"%s\"%s, %lu ms", what, c, t, GetAsyncKeyState(VK_LWIN) < 0 ? " (Win is down)" : "", GetTickCount() - asked);
    note(s);
}

static HWND front;
static void look(int quiet)
{
    static struct { HWND h; char name[80]; } names[MAXW * 4];
    static int nn;
    nnow = 0;
    EnumWindows(each, 0);
    for (int i = 0; i < nnow; i++) {
        int j = 0, k = 0;
        while (j < nwas && was[j].h != now[i].h) j++;
        while (k < nn && names[k].h != now[i].h) k++;
        if (k == nn && nn < MAXW * 4) {
            names[nn].h = now[i].h;
            GetClassNameA(now[i].h, names[nn++].name, 80);
        }
        if (quiet)
            continue;
        if (j == nwas)
            tell("shown", now[i].h);
        else if (was[j].iconic != now[i].iconic)
            tell(now[i].iconic ? "minimized" : "restored", now[i].h);
    }
    for (int j = 0; j < nwas && !quiet; j++) {
        int i = 0, k = 0;
        while (i < nnow && was[j].h != now[i].h) i++;
        if (i < nnow)
            continue;
        while (k < nn && names[k].h != was[j].h) k++;
        char s[160];
        wsprintfA(s, "HOTKPROBE:   gone %s", k < nn ? names[k].name : "?");
        note(s);
    }
    for (int i = 0; i < nnow; i++)
        was[i] = now[i];
    nwas = nnow;
    HWND f = GetForegroundWindow();
    if (f != front && !quiet) {
        if (f) tell("front", f);
        else note("HOTKPROBE:   front none");
    }
    front = f;
}

/* ------------------------------------------------------------ the windows */

static void tell_msg(const MSG *m)
{
    const char *n = m->message == WM_HOTKEY ? "HOTKEY" : m->message == WM_KEYDOWN ? "KEYDOWN" : m->message == WM_KEYUP ? "KEYUP" :
                    m->message == WM_SYSKEYDOWN ? "SYSKEYDOWN" : m->message == WM_SYSKEYUP ? "SYSKEYUP" : m->message == WM_CHAR ? "CHAR" :
                    m->message == WM_SYSCHAR ? "SYSCHAR" : NULL;
    char s[128];
    if (!n || !listening)
        return;
    wsprintfA(s, "HOTKPROBE:   %s %x %08lx%s, %lu ms", n, (UINT)m->wParam, (DWORD)m->lParam,
              m->hwnd == win ? "" : m->hwnd == second ? " (second window)" : m->hwnd ? " (other window)" : " (no window)", GetTickCount() - asked);
    note(s);
}

static void run_for(DWORD ms)
{
    MSG m;
    for (DWORD t = GetTickCount(); GetTickCount() - t < ms; Sleep(10)) {
        while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
            tell_msg(&m);
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
        if (listening)
            look(0);
    }
}

static HWND make(const char *title, int x)
{
    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = "HotkProb";
    RegisterClassA(&wc);
    return CreateWindowExA(0, "HotkProb", title, WS_OVERLAPPEDWINDOW | WS_VISIBLE, x, 60, 260, 160, NULL, NULL, wc.hInstance, NULL);
}

/* ------------------------------------------------------------ the answers */

static void answer(const char *what, BOOL r)
{
    char s[160];
    DWORD e = GetLastError();
    wsprintfA(s, "HOTKPROBE: %s: %d error %lu", what, r, r ? 0 : e);
    note(s);
}
#define ASK(name, call) (SetLastError(0x1234), answer(name, call))

static void held(UINT mods, const char *name)
{
    char s[700];
    int n = wsprintfA(s, "HOTKPROBE: held with %s:", name);
    for (UINT vk = 1; vk < 255; vk++) {
        SetLastError(0);
        if (RegisterHotKey(win, 99, mods, vk))
            UnregisterHotKey(win, 99);
        else if (n < 680)
            n += wsprintfA(s + n, " %02x", vk);
    }
    note(s);
}

static DWORD WINAPI other_thread(LPVOID p)
{
    ASK("other thread, the window's id 1 again", RegisterHotKey(win, 1, 0, VK_F6));
    ASK("other thread, key held by the first", RegisterHotKey(NULL, 7, 0, VK_F9));
    ASK("other thread, unregister the window's id 1", UnregisterHotKey(win, 1));
    ASK("other thread, no window, F5", RegisterHotKey(NULL, 8, 0, VK_F5));
    return 0;
}

static void answers(void)
{
    DWORD tid;
    ASK("F9 id 1", RegisterHotKey(win, 1, 0, VK_F9));
    ASK("F9 id 2 same window", RegisterHotKey(win, 2, 0, VK_F9));
    ASK("F9 id 1 again", RegisterHotKey(win, 1, 0, VK_F9));
    ASK("F8 id 1 (another key)", RegisterHotKey(win, 1, 0, VK_F8));
    ASK("F9 id 3 after that", RegisterHotKey(win, 3, 0, VK_F9));
    ASK("F8 id 4 after that", RegisterHotKey(win, 4, 0, VK_F8));
    ASK("unregister id 1", UnregisterHotKey(win, 1));
    ASK("unregister id 1 again", UnregisterHotKey(win, 1));
    ASK("F9 id 1 once more", RegisterHotKey(win, 1, 0, VK_F9));
    ASK("F8 id 5", RegisterHotKey(win, 5, 0, VK_F8));
    ASK("F9 second window id 1", RegisterHotKey(second, 1, 0, VK_F9));
    ASK("F9 no window", RegisterHotKey(NULL, 1, 0, VK_F9));
    ASK("Shift+F9", RegisterHotKey(win, 6, MOD_SHIFT, VK_F9));
    ASK("bad window", RegisterHotKey((HWND)0x7776, 1, 0, VK_F7));
    ASK("bad window, unregister", UnregisterHotKey((HWND)0x7776, 1));
    ASK("desktop window", RegisterHotKey(GetDesktopWindow(), 1, 0, VK_F7));
    ASK("key 0", RegisterHotKey(win, 10, 0, 0));
    ASK("key 1ff", RegisterHotKey(win, 11, 0, 0x1FF));
    ASK("modifier 10", RegisterHotKey(win, 12, 0x10, VK_F4));
    ASK("modifier 100", RegisterHotKey(win, 13, 0x100, VK_F4));
    ASK("id -1", RegisterHotKey(win, -1, 0, VK_F3));
    ASK("id 12345", RegisterHotKey(win, 0x12345, 0, VK_F2));
    ASK("Shift key", RegisterHotKey(win, 14, 0, VK_SHIFT));
    ASK("F12", RegisterHotKey(win, 15, 0, VK_F12));
    ASK("Alt+Tab", RegisterHotKey(win, 16, MOD_ALT, VK_TAB));
    ASK("Ctrl+Esc", RegisterHotKey(win, 17, MOD_CONTROL, VK_ESCAPE));
    ASK("Win alone", RegisterHotKey(win, 18, 0, VK_LWIN));
    ASK("Win+LWIN", RegisterHotKey(win, 19, MOD_WIN, VK_LWIN));
    HANDLE h = CreateThread(NULL, 0, other_thread, NULL, 0, &tid);
    WaitForSingleObject(h, 5000);
    CloseHandle(h);
    Sleep(200);
    ASK("F5 after its thread ended", RegisterHotKey(win, 20, 0, VK_F5));
    HWND t = make("third", 300);
    ASK("F1 on a third window", RegisterHotKey(t, 1, 0, VK_F1));
    DestroyWindow(t);
    ASK("F1 after that window went", RegisterHotKey(win, 21, 0, VK_F1));
    for (int i = -1; i < 32; i++) {
        UnregisterHotKey(win, i);
        UnregisterHotKey(second, i);
        UnregisterHotKey(NULL, i);
    }
    UnregisterHotKey(win, 0x12345);
    UnregisterHotKey(win, 0x2345);
    held(0, "nothing");
    held(MOD_WIN, "Win");
    held(MOD_WIN | MOD_SHIFT, "Win+Shift");
    held(MOD_WIN | MOD_CONTROL, "Win+Ctrl");
    held(MOD_WIN | MOD_ALT, "Win+Alt");
    held(MOD_CONTROL, "Ctrl");
    held(MOD_ALT, "Alt");
}

/* --------------------------------------------------------------- the keys */

static void key(const char *k)
{
    char s[80];
    wsprintfA(s, "@KEY %s", k);
    look(1);
    listening = 1;
    asked = GetTickCount();
    note(s);
    run_for(2800);
    listening = 0;
}

static void shot(const char *n)
{
    char s[64];
    wsprintfA(s, "@SHOT %s", n);
    note(s);
    run_for(1500);
}

/* put everything back: Escape, close what came, our window in front */
static void back(int esc)
{
    while (esc--) {
        note("@KEY esc");
        run_for(1200);
    }
    ShowWindow(second, SW_SHOWNOACTIVATE);
    ShowWindow(win, SW_RESTORE);
    SetForegroundWindow(win);
    SetFocus(win);
    run_for(300);
}

/* SPI_SETSCREENSAVERRUNNING, then DirectDraw's exclusive mode: which keys
 * still work */
static void held_keys(void)
{
    typedef HRESULT (WINAPI *create)(GUID *, LPDIRECTDRAW *, IUnknown *);
    LPDIRECTDRAW dd = NULL;
    back(0);
    RegisterHotKey(win, 1, 0, VK_F9);
    SystemParametersInfoA(SPI_SETSCREENSAVERRUNNING, TRUE, NULL, 0);
    note("HOTKPROBE: SPI_SETSCREENSAVERRUNNING set");
    key("meta_l"); back(1);
    key("meta_l-r"); back(1);
    key("meta_l-m"); back(0);
    key("f9");
    SystemParametersInfoA(SPI_SETSCREENSAVERRUNNING, FALSE, NULL, 0);
    create make_dd = (create)GetProcAddress(LoadLibraryA("DDRAW.DLL"), "DirectDrawCreate");
    if (!make_dd || make_dd(NULL, &dd, NULL) || dd->lpVtbl->SetCooperativeLevel(dd, win, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN)) {
        note("HOTKPROBE: no exclusive mode");
        return;
    }
    run_for(1000);
    note("HOTKPROBE: exclusive mode");
    key("f9");
    key("meta_l"); back(1);
    key("meta_l-r"); back(1);
    key("meta_l-m"); back(0);
    dd->lpVtbl->Release(dd);
}

static void keys(void)
{
    int full = !has(GetCommandLineA(), 's');
    back(0);
    key("x");
    key("meta_l"); shot("win"); key("meta_l"); back(1);
    key("meta_l 1500"); back(1);
    key("meta_r"); back(1);
    key("shift-meta_l"); back(1);
    key("ctrl-meta_l"); back(1);
    key("alt-meta_l"); back(1);
    key("meta_l-x"); back(0);
    key("meta_l-shift"); back(0);
    key("meta_l-r"); shot("run"); key("meta_l-r"); back(1);
    key("meta_l-r 1500"); back(1);
    key("meta_l-shift-r"); back(1);
    key("meta_l-m"); key("meta_l-shift-m"); back(0);
    key("meta_l-m"); key("meta_l-m"); key("meta_l-shift-m"); back(0);
    key("meta_l-d"); shot("d"); key("meta_l-d"); back(0);
    HWND box = CreateWindowExA(0, "HotkProb", "no minimize box", WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE, 60, 240, 200, 80, NULL, NULL, NULL, NULL);
    key("meta_l-m"); shot("nobox"); key("meta_l-shift-m"); DestroyWindow(box); back(0);
    key("meta_l-m"); key("meta_l-d"); key("meta_l-shift-m"); back(0);
    key("meta_l-tab"); shot("tab"); key("meta_l-tab"); key("ret"); back(0);
    if (full) {
        key("meta_l-e"); shot("e"); key("alt-f4"); back(0);
        key("meta_l-f"); shot("f"); key("alt-f4"); back(0);
        key("meta_l-ctrl-f"); key("alt-f4"); back(0);
        key("meta_l-pause"); shot("pause"); back(1);
        key("meta_l-f1"); shot("f1"); back(1);
        key("meta_l-u"); back(0);
        key("meta_l-l"); back(0);
    }
}

/* a program's own hot keys */
static void own_keys(void)
{
    back(0);
    RegisterHotKey(win, 1, 0, VK_F9);
    RegisterHotKey(second, 2, MOD_WIN, 'Z');
    RegisterHotKey(NULL, 3, MOD_CONTROL | MOD_ALT, 'Q');
    RegisterHotKey(win, 4, MOD_SHIFT, 'S');
    note("HOTKPROBE: hot keys F9, Win+Z, Ctrl+Alt+Q, Shift+S");
    key("f9");
    key("f9 1500");
    key("f9-x");
    key("x-f9");
    key("shift-f9");
    key("meta_l-z"); back(0);
    key("ctrl-alt-q");
    key("shift-s");
    key("s");
}

void __stdcall start(void)
{
    char arg[64] = "";
    DWORD n = 0;
    HANDLE f = CreateFileA("C:\\HOTKPROB.ARG", GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (f != INVALID_HANDLE_VALUE) {
        ReadFile(f, arg, sizeof arg - 1, &n, NULL);
        CloseHandle(f);
        arg[n] = 0;
    }
    const char *c = GetCommandLineA();
    int r = has(c, 'r') || has(arg, 'r'), k = has(c, 'k') || has(arg, 'k'), h = has(c, 'h') || has(arg, 'h'), l = has(c, 'l') || has(arg, 'l');
    log_open("HOTKPROB", CREATE_ALWAYS);
    win = make("first", 20);
    second = make("second", 300);
    SetForegroundWindow(win);
    /* so that we may come back to the front after each key */
    SystemParametersInfoA(SPI_SETFOREGROUNDLOCKTIMEOUT, 0, NULL, 0);
    run_for(3000);
    int all = !r && !k && !h && !l;
    if (r || all) answers();
    if (k || all) keys();
    if (h || all) own_keys();
    if (l || all) held_keys();
    note("HOTKPROBE: done");
    ExitProcess(0);
}
