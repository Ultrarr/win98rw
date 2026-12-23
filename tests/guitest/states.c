/* SPDX-License-Identifier: GPL-2.0-or-later
 * Windows among each other: the Z order of owners and the windows they own,
 * topmost ones, which one becomes active; ways to show a window; a new
 * parent; what is off while WM_SETREDRAW is. The checksums are of what
 * Windows 98 SE gave (docs/testing/win32.md#the-states-of-a-window).
 * WNDSTATE.EXE (STATES_MAIN) is only this, for Windows 98 too; it prints
 * every text. */
#include "guitest.h"

#define CHECK 96

static char out[2048];
static HWND win[9];
static const char names[] = "OABCDGXYZ";        /* win[]: O owns A and B ... (group()) */
static int on, bad;

static void put(const char *s)
{
    if (len(out) + len(s) + 1 < (int)sizeof out)
        lstrcatA(out, s);
}
static void num(const char *f, long v)
{
    char b[64];
    wsprintfA(b, f, v);
    put(b);
}
static DWORD sum;
static void is(void)
{
    for (const char *s = out; *s; s++)
        sum = (sum << 5) + sum + (BYTE)*s;
#ifdef STATES_MAIN
    note(out);
#endif
    out[0] = 0;
}
/* the texts so far against the ones of Windows 98 SE, by their checksum */
static void check(const char *name, DWORD want)
{
    char t[80];
    wsprintfA(t, "%s: checksum %lX", name, sum);
#ifdef STATES_MAIN
    (void)want;
    note(t);
#else
    if (sum != want) {
        bad = 1;
        note(t);
    }
#endif
    sum = 0;
}

static char id(HWND h)
{
    if (!h)
        return '0';
    for (int i = 0; i < 9; i++)
        if (win[i] == h)
            return names[i];
    return '?';
}

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    static const struct { UINT m; const char *name; } told[] = {
        { WM_SHOWWINDOW, "show" }, { WM_QUERYOPEN, "open" }, { WM_NCCALCSIZE, "calc" }, { WM_MOVE, "move" },
        { WM_SIZE, "size" }, { WM_CHILDACTIVATE, "child" }, { WM_GETMINMAXINFO, "minmax" }, { WM_ENABLE, "enable" },
        { WM_CANCELMODE, "cancel" }, { WM_NCACTIVATE, "nc" }, { WM_ACTIVATE, "act" }, { WM_SETFOCUS, "focus" },
        { WM_KILLFOCUS, "kill" },
    };
    /* the activation asks (3) not in every state of the desktop */
    if (on && ((m == WM_WINDOWPOSCHANGING && ((WINDOWPOS *)lp)->flags != (SWP_NOMOVE | SWP_NOSIZE)) ||
               m == WM_WINDOWPOSCHANGED)) {
        num(" %c.", id(h));
        num(m == WM_WINDOWPOSCHANGING ? "ask" : "did", 0);
        num("(%X)", (long)((WINDOWPOS *)lp)->flags);
    }
    for (int i = 0; on && i < (int)(sizeof told / sizeof told[0]); i++)
        if (told[i].m == m) {
            num(" %c.", id(h));
            put(told[i].name);
            if (m != WM_SETFOCUS && m != WM_KILLFOCUS && m != WM_GETMINMAXINFO)
                num("(%X)", (long)wp & 0xffff);
        }
    return DefWindowProcA(h, m, wp, lp);
}
static LRESULT CALLBACK cbt(int code, WPARAM wp, LPARAM lp)
{
    if (on && code == HCBT_MINMAX)
        num(" hook(%d)", lp & 0xffff);
    return CallNextHookEx(NULL, code, wp, lp);
}

static HWND make(int i, DWORD style, HWND rel)
{
    char t[2] = { names[i], 0 };
    return win[i] = CreateWindowExA(0, "STATETST", t, style, 40 + 20 * i, 60, 150, 100, rel, NULL,
                                    GetModuleHandleA(NULL), NULL);
}
static void clear(void)
{
    for (int i = 0; i < 9; i++) {
        if (win[i])
            DestroyWindow(win[i]);
        win[i] = NULL;
    }
}

/* ours from the top; * topmost, - hidden; the active one, the one with the focus */
static void order(void)
{
    put(" =");
    for (HWND h = GetTopWindow(NULL); h; h = GetWindow(h, GW_HWNDNEXT)) {
        if (id(h) == '?')
            continue;
        num(" %c", id(h));
        if (GetWindowLongA(h, GWL_EXSTYLE) & WS_EX_TOPMOST)
            put("*");
        if (!IsWindowVisible(h))
            put("-");
    }
    num(" | %c", id(GetActiveWindow()));
    num("%c", id(GetFocus()));
    is();
}

#define POP (WS_POPUP | WS_VISIBLE)
/* X, O and Y next to each other; O owns A and B, A owns C and D, C owns G */
static void group(void)
{
    clear();
    make(6, POP, NULL);
    make(0, POP, NULL);
    make(7, POP, NULL);
    make(1, POP, win[0]);
    make(2, POP, win[0]);
    make(4, POP, win[1]);
    make(3, POP, win[1]);
    make(5, POP, win[3]);
}
static void z(int i, HWND after)
{
    int r = SetWindowPos(win[i], after, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    num("%c", names[i]);
    num(" after %c", (LONG)(LONG_PTR)after >= -2 && (LONG)(LONG_PTR)after < 0 ? 't' + 1 + (int)(LONG_PTR)after :
                     after == HWND_BOTTOM ? 'b' : id(after));
    num(" %d", r);
    order();
}

static void owners(void)
{
    static const signed char moves[][8] = {     /* pairs: window, after: 0-8 one of ours, -1 -2 topmost or not, 10 top, 11 bottom */
        { 2, 11, 0, 11, 5, 11 }, { 1, 11, 3, 10 }, { 3, 11, 1, 10 }, { 7, 10, 3, 7, 3, 6 }, { 0, 6, 0, 3, 3, 1 },
        { 6, -1, 3, -1, 6, 10, 3, 10 }, { 0, -1, 2, 10, 1, 11 }, { 0, -1, 0, 7, 3, -1, 1, -2 },
        { 5, -1, 5, 10, 0, -2 },
    };
    for (int i = 0; i < (int)(sizeof moves / sizeof moves[0]); i++) {
        group();
        order();
        for (int k = 0; k < 8 && (moves[i][k] || moves[i][k + 1]); k += 2) {
            int a = moves[i][k + 1];
            z(moves[i][k], a == -1 ? HWND_TOPMOST : a == -2 ? HWND_NOTOPMOST : a == 10 ? HWND_TOP :
                           a == 11 ? HWND_BOTTOM : win[a]);
        }
    }
    static const char go[] = { 2, 4, 0, 6, 5 };
    for (int i = 0; i < (int)sizeof go; i++) {  /* activated, then hidden: which one is next */
        group();
        SetActiveWindow(win[(int)go[i]]);
        order();
        ShowWindow(win[(int)go[i]], SW_HIDE);
        order();
    }
    clear();
}

static void state(void)
{
    WINDOWPLACEMENT p = { sizeof p };
    HWND h = win[1];
    DWORD s = GetWindowLongA(h, GWL_STYLE);
    on = 0;
    GetWindowPlacement(h, &p);
    put(" |");
    if (s & WS_VISIBLE)
        put(" vis");
    if (s & WS_MINIMIZE)
        put(" min");
    if (s & WS_MAXIMIZE)
        put(" max");
    num(" cmd %d", (long)p.showCmd);
    num(" flags %d", (long)p.flags);
    num(" at %d", p.rcNormalPosition.left);
    num(",%d", p.rcNormalPosition.top);
    num("-%d", p.rcNormalPosition.right);
    num(",%d", p.rcNormalPosition.bottom);
    order();
}
static void show(const signed char *ways)
{
    for (; *ways >= 0; ways++) {
        pump();
        num("show %d:", *ways);
        on = 1;
        num(" -> %d", ShowWindow(win[1], *ways));
        state();
    }
}

static void ways(void)
{
    static const signed char hidden[][3] = { { 1, -1 }, { 2, -1 }, { 3, -1 }, { 4, -1 }, { 5, -1 }, { 6, -1 },
                                             { 7, -1 }, { 8, -1 }, { 9, -1 }, { 11, -1 } };
    for (int k = 0; k < 2; k++)                 /* hidden, shown but not active */
        for (int i = 0; i < 10; i++) {
            if (!k && i == 5)                   /* SW_MINIMIZE activates one of other programs there */
                continue;
            make(1, WS_OVERLAPPEDWINDOW | (k ? WS_VISIBLE : 0), NULL);
            make(0, POP, NULL);
            show(hidden[i]);
            clear();
        }
    make(1, WS_OVERLAPPEDWINDOW, NULL);
    make(0, POP, NULL);
    ShowWindow(win[1], SW_SHOWNOACTIVATE);
    static const signed char big[] = { 3, 3, 4, 3, 9, 3, 6, 4, 6, 3, 6, 1, 1, 11, 7, 7, 8, 2, 9, -1 };
    show(big);
    clear();
    HWND own = make(0, POP, NULL);
    make(7, POP, NULL);
    SetActiveWindow(own);
    make(1, WS_CHILD | WS_CAPTION | WS_THICKFRAME | WS_VISIBLE, own);
    static const signed char child[] = { 0, 1, 7, 9, 3, 9, 2, 3, 0, 8, -1 };
    show(child);
    ShowWindow(own, SW_HIDE);                   /* and in a hidden parent */
    show(child);
    clear();
}

static void parents(void)
{
    static const signed char to[] = { 7, 0, -1, 0 };
    for (int k = 0; k < 4; k++) {               /* a child, a pop-up; shown, hidden */
        make(0, POP, NULL);
        make(7, POP, NULL);
        make(1, (k & 1 ? WS_POPUP : WS_CHILD) | WS_VISIBLE, k & 1 ? NULL : win[0]);
        SetActiveWindow(win[7]);
        if (k & 2)
            ShowWindow(win[1], SW_HIDE);
        for (int i = 0; i < 4; i++) {
            pump();
            on = 1;
            num("parent -> %c", id(SetParent(win[1], to[i] < 0 ? NULL : win[(int)to[i]])));
            on = 0;
            order();
        }
        clear();
    }
    make(1, POP, NULL);
    for (int i = 0; i < 4; i++) {
        on = 1;
        num("enable -> %d", EnableWindow(win[1], i > 1));
        on = 0;
        order();
    }
    for (int i = 0; i < 3; i++) {               /* WM_SETREDRAW is the visible bit, also of a hidden window */
        RECT r;
        SendMessageA(win[1], WM_SETREDRAW, i == 1 || i == 2, 0);
        HDC dc = GetDC(win[1]);
        num("redraw %d", IsWindowVisible(win[1]));
        num(" clip %d", GetClipBox(dc, &r));
        ReleaseDC(win[1], dc);
        order();
        if (i == 1)
            ShowWindow(win[1], SW_HIDE);
    }
    clear();
}

static void flash(void)
{
    static const signed char f[] = { 1, 1, 0, 0, 1, -1, 1, 1, 0, 0 };
    make(1, WS_OVERLAPPEDWINDOW | WS_VISIBLE, NULL);
    make(0, POP, NULL);
    SetActiveWindow(win[1]);
    for (int i = 0; i < (int)sizeof f; i++) {
        if (f[i] < 0) {
            SetActiveWindow(win[0]);
            continue;
        }
        on = 1;
        num("flash %d", f[i]);
        num(" -> %d", FlashWindow(win[1], f[i]));
        on = 0;
        is();
    }
    clear();
}

void test_states(void)
{
    HINSTANCE inst = GetModuleHandleA(NULL);
    WNDCLASSA wc = { 0, proc, 0, 0, inst, NULL, LoadCursorA(NULL, (LPCSTR)IDC_ARROW), (HBRUSH)(COLOR_BTNFACE + 1),
                     NULL, "STATETST" };
    if (!RegisterClassA(&wc))
        fail(CHECK, "class of the windows");
    HWND keep = CreateWindowExA(0, "STATETST", "keep", POP, 0, 0, 10, 10, NULL, NULL, inst, NULL);
    SetForegroundWindow(keep);
    HHOOK hook = SetWindowsHookExA(WH_CBT, cbt, NULL, GetCurrentThreadId());
    owners();
    check("owners and topmost windows", 0xEC58F9C7);
    ways();
    check("ShowWindow", 0x5DC7A95);
    parents();
    check("SetParent, EnableWindow, WM_SETREDRAW", 0x98C492A7);
    flash();
    check("FlashWindow", 0x2557D18);
    UnhookWindowsHookEx(hook);
    DestroyWindow(keep);
    UnregisterClassA("STATETST", inst);
    if (bad)
        fail(CHECK, "states of windows");
}

#ifdef STATES_MAIN
static void say(const char *a)
{
    for (; *a; a++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*a));
}
int len(const char *s) { return lstrlenA(s); }
void note(const char *what) { say("WNDSTATE: "); say(what); say("\r\n"); }
void fail(int n, const char *what)
{
    note("FAIL");
    note(what);
    ExitProcess((UINT)n);
}
void pump(void)
{
    MSG m;
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
}
void WINAPI start(void)
{
    test_states();
    note("done");
    ExitProcess(0);
}
#endif
