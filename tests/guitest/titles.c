/* SPDX-License-Identifier: GPL-2.0-or-later
 * Title buttons, "What's this?" help and the pointer over windows that come
 * and go (docs/testing/win32.md#title-buttons-and-help). Another thread
 * moves the mouse, because the buttons and the help mode have their own
 * loops. The expected answers are Windows 98 SE's. */
#include "guitest.h"

#define CHECK 2140

static HWND top, kid, off;
static int cursors, closes, commands, hilites, mode_cursor;
static UINT command;
static struct { int n, id; HWND item; } help;

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_SETCURSOR)
        cursors++;
    else if (m == WM_CLOSE) {
        closes++;
        return 0;
    } else if (m == WM_SYSCOMMAND) {
        commands++;
        command = (UINT)wp & 0xFFF0;
    } else if (m == WM_MENUSELECT && (HIWORD(wp) & MF_HILITE) && HIWORD(wp) != 0xFFFF)
        hilites++;
    else if (m == WM_TIMER)
        EndMenu();
    else if (m == WM_HELP && h == top) {
        const HELPINFO *i = (const HELPINFO *)lp;
        help.n++;
        help.id = i->iCtrlId;
        help.item = i->hItemHandle;
    }
    return DefWindowProcA(h, m, wp, lp);
}

static volatile int finished;
static struct { POINT a, b; int click; } moves;     /* press at a, let go at b; then click at the third place */
static POINT third;

static DWORD WINAPI mouse(void *arg)
{
    (void)arg;
    SetCursorPos(moves.a.x, moves.a.y);
    Sleep(60);
    mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
    Sleep(60);
    SetCursorPos(moves.b.x, moves.b.y);
    Sleep(60);
    mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
    Sleep(60);
    if (moves.click) {
        SetCursorPos(third.x, third.y);
        Sleep(60);
        mode_cursor = GetCapture() == top;
        mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
        mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
        Sleep(60);
    }
    finished = 1;
    return 0;
}

static void drive(int ax, int bx, int y, HWND over)
{
    DWORD id, t0 = GetTickCount();
    RECT r;
    closes = commands = 0;
    help.n = 0;
    moves.a.x = ax; moves.b.x = bx;
    moves.a.y = moves.b.y = y;
    moves.click = over != NULL;
    if (over) {
        GetWindowRect(over, &r);
        third.x = r.left + 5;
        third.y = r.top + 5;
    }
    finished = 0;
    CloseHandle(CreateThread(NULL, 0, mouse, NULL, 0, &id));
    while (!finished && GetTickCount() - t0 < 5000) {
        pump();
        Sleep(5);
    }
    pump();
}

static int hit(HWND w, int x, int y) { return (int)SendMessageA(w, WM_NCHITTEST, 0, MAKELPARAM(x, y)); }

static HWND window(const char *name, DWORD style, DWORD ex)
{
    return CreateWindowExA(ex, "TITLES", name, style | WS_VISIBLE, 100, 100, 260, 120, NULL, NULL, GetModuleHandleA(NULL), NULL);
}

static void cells(void)
{
    static const struct { DWORD style, ex; short at[3]; } want[] = {    /* the last pixel of each cell from the right */
        { WS_SYSMENU, WS_EX_CONTEXTHELP, { HTCLOSE, HTHELP, HTCAPTION } },
        { WS_SYSMENU | WS_MINIMIZEBOX, WS_EX_CONTEXTHELP, { HTCLOSE, HTMAXBUTTON, HTMINBUTTON } },
        { WS_SYSMENU, WS_EX_CONTEXTHELP | WS_EX_TOOLWINDOW, { HTCLOSE, HTCAPTION, HTCAPTION } },
        { 0, WS_EX_CONTEXTHELP, { HTCAPTION, HTCAPTION, HTCAPTION } },
        { WS_SYSMENU, 0, { HTCLOSE, HTCAPTION, HTCAPTION } },
    };
    for (unsigned i = 0; i < sizeof want / sizeof *want; i++) {
        HWND w = window("cells", WS_CAPTION | want[i].style, want[i].ex);
        int cell = GetSystemMetrics(want[i].ex & WS_EX_TOOLWINDOW ? SM_CXSMSIZE : SM_CXSIZE);
        RECT r;
        GetWindowRect(w, &r);
        for (int k = 0; k < 3; k++)
            if (hit(w, r.right - 3 - cell * (k + 1), r.top + 3) != want[i].at[k])
                fail(CHECK, "the cells of the title buttons");
        if (hit(w, r.right - 1, r.top + 11) != HTBORDER || hit(w, r.left + 2, r.top + 11) != HTBORDER)
            fail(CHECK, "the border beside the title bar");
        DestroyWindow(w);
    }
}

static INT_PTR CALLBACK no_dlg(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    (void)h; (void)m; (void)wp; (void)lp;
    return 0;
}

static void buttons(void)
{
    static struct { DLGTEMPLATE d; WORD none[4]; } t = { { WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_CONTEXTHELP, 0, 0, 0, 0, 50, 20 }, { 0 } };
    HWND d = CreateDialogIndirectParamA(GetModuleHandleA(NULL), &t.d, NULL, no_dlg, 0);
    if (!d || !(GetWindowLongA(d, GWL_EXSTYLE) & WS_EX_CONTEXTHELP))
        fail(CHECK + 1, "DS_CONTEXTHELP");
    DestroyWindow(d);

    RECT r;
    GetWindowRect(top, &r);
    int cell = GetSystemMetrics(SM_CXSIZE), y = r.top + 11, close = r.right - 3 - cell / 2, ask = close - cell;
    /* never twice at one place: that is a double click, which presses nothing */
    drive(close - 5, close - 100, y, NULL);
    if (closes || commands)
        fail(CHECK + 2, "the close button let go elsewhere");
    drive(close + 5, close + 5, y, NULL);
    if (closes != 1 || command != SC_CLOSE)
        fail(CHECK + 2, "the close button");
    drive(ask - 5, ask - 5, y, kid);
    if (!mode_cursor || command != SC_CONTEXTHELP || help.n != 1 || help.id != 101 || help.item != kid)
        fail(CHECK + 3, "the help button, then a control");
    drive(ask + 5, ask + 5, y, off);
    if (help.n != 1 || help.id != 102 || help.item != off)
        fail(CHECK + 3, "the help button, then a disabled control");
    drive(ask - 5, ask - 100, y, NULL);
    if (commands || GetCapture())
        fail(CHECK + 3, "the help button let go elsewhere");
    /* F1: the window with the focus, whether or not it takes the key */
    help.n = 0;
    SetFocus(kid);
    keybd_event(VK_F1, 0, 0, 0);
    keybd_event(VK_F1, 0, KEYEVENTF_KEYUP, 0);
    pump();
    if (help.n != 1 || help.id != 101)
        fail(CHECK + 4, "F1");
}

/* A window that comes, goes, or moves under a still pointer: the window
 * there is asked for its pointer (Tomb Raider II hides it over its own) */
static void still_pointer(void)
{
    static const struct { UINT flags; int x; } step[] = {
        { SWP_NOMOVE | SWP_HIDEWINDOW, 0 }, { SWP_NOMOVE | SWP_SHOWWINDOW, 0 }, { 0, 90 }, { 0, 100 }, { SWP_NOMOVE | SWP_FRAMECHANGED, 0 },
    };
    SetCursorPos(200, 180);
    pump();
    cursors = 0;
    HWND w = window("still", WS_POPUP, 0);
    pump();
    if (!cursors)
        fail(CHECK + 5, "a window made under the pointer");
    for (unsigned i = 0; i < sizeof step / sizeof *step; i++) {
        cursors = 0;
        SetWindowPos(w, NULL, step[i].x, 100, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | step[i].flags);
        pump();
        if (i && !cursors)
            fail(CHECK + 5, "a window changed under the pointer");
    }
    /* a menu that opens there has nothing selected until the mouse moves */
    HMENU m = CreatePopupMenu();
    AppendMenuA(m, MF_STRING, 1, "One item of the menu");
    AppendMenuA(m, MF_STRING, 2, "Another item of the menu");
    hilites = 0;
    SetTimer(w, 1, 200, NULL);
    TrackPopupMenu(m, 0, 190, 170, 0, w, NULL);
    KillTimer(w, 1);
    if (hilites)
        fail(CHECK + 6, "a menu opened under the pointer");
    DestroyMenu(m);
    DestroyWindow(w);
}

void test_titles(void)
{
    WNDCLASSA c = { 0 };
    POINT was;
    HINSTANCE inst = GetModuleHandleA(NULL);
    c.lpfnWndProc = proc;
    c.hInstance = inst;
    c.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_CROSS);
    c.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    c.lpszClassName = "TITLES";
    RegisterClassA(&c);
    GetCursorPos(&was);
    cells();
    top = window("titles", WS_CAPTION | WS_SYSMENU, WS_EX_CONTEXTHELP);
    kid = CreateWindowExA(0, "TITLES", "", WS_CHILD | WS_VISIBLE, 10, 10, 60, 30, top, (HMENU)101, inst, NULL);
    off = CreateWindowExA(0, "TITLES", "", WS_CHILD | WS_VISIBLE | WS_DISABLED, 90, 10, 60, 30, top, (HMENU)102, inst, NULL);
    SetForegroundWindow(top);
    pump();
    buttons();
    DestroyWindow(top);
    still_pointer();
    SetCursorPos(was.x, was.y);
    pump();
    UnregisterClassA("TITLES", inst);
}
