/* SPDX-License-Identifier: GPL-2.0-or-later
 * MDI windows: the messages that the frame, the client and the children get,
 * and what is left after each call: places, order, styles, titles, the
 * frame's menu bar, the window menu and the scroll bars. Every step makes a
 * record. GUITEST compares a checksum of the records of a group with the one
 * of Windows 98 SE. MDITEST.EXE (MDI_MAIN) is only this, for Windows 98 too,
 * where GUITEST does not load, and prints the records. */
#include "guitest.h"
#ifdef MDI_MAIN
#define RECORDS_ALONE
#endif
#define RECORDS_CHECK 273
#include "records.h"

#define N(a) ((int)(sizeof a / sizeof *a))
#define FRAME "MDITESTF"
#define KID "MDITESTK"
#define DEF CW_USEDEFAULT
#define FIRST 1000              /* the ID of the first child */

static HWND frame, client, kids[12];
static HMENU menu[2], window_menu[2], file_menu;
static WNDPROC client_was;
static int listening;

static const char *name_of(HWND h)
{
    static char names[N(kids)][4];
    if (!h || h == frame || h == client)
        return !h ? "0" : h == frame ? "F" : "C";
    for (int i = 0; i < N(kids); i++)
        if (kids[i] == h) {
            wsprintfA(names[i], "%d", i);
            return names[i];
        }
    return "?";
}
static void put_names(HWND a, HWND b)
{
    put("(");
    put(name_of(a));
    put(",");
    put(name_of(b));
    put(")");
}

static void hear(HWND h, UINT m, WPARAM w, LPARAM l)
{
    static const struct { UINT m; const char *name; } known[] = {
        { WM_CREATE, "create" }, { WM_DESTROY, "destroy" }, { WM_CHILDACTIVATE, "childact" }, { WM_CLOSE, "close" },
        { WM_MDICREATE, "mdicreate" }, { WM_MDITILE, "tile" }, { WM_MDICASCADE, "cascade" }, { WM_MDIICONARRANGE, "arrange" },
        { WM_MDIREFRESHMENU, "refresh" }, { WM_MDIGETACTIVE, "" }, { WM_MDIDESTROY, "mdidestroy" }, { WM_MDIACTIVATE, "mdiact" },
        { WM_MDIRESTORE, "mdirestore" }, { WM_MDIMAXIMIZE, "mdimax" }, { WM_MDINEXT, "mdinext" }, { WM_SETFOCUS, "focus" },
        { WM_KILLFOCUS, "nofocus" }, { WM_NCACTIVATE, "ncact" }, { WM_SIZE, "size" }, { WM_SYSCOMMAND, "syscmd" },
        { WM_SETREDRAW, "redraw" }, { WM_SHOWWINDOW, "show" }, { WM_MOVE, "move" }, { WM_PARENTNOTIFY, "notify" },
        { WM_WINDOWPOSCHANGING, "changing" }, { WM_WINDOWPOSCHANGED, "changed" }, { WM_SETTEXT, "text" }, { WM_ENABLE, "enable" },
    };
    int i = 0;
    while (i < N(known) && known[i].m != m)
        i++;
    if (i == N(known) || !*known[i].name)
        return;
    put(" ");
    put(name_of(h));
    put(".");
    put(known[i].name);
    if (m == WM_WINDOWPOSCHANGING || m == WM_WINDOWPOSCHANGED)
        P1("%x", ((WINDOWPOS *)l)->flags);
    else if (m == WM_MDIACTIVATE || m == WM_SETFOCUS || m == WM_KILLFOCUS || m == WM_MDINEXT)
        put_names((HWND)w, m == WM_MDINEXT ? NULL : (HWND)l);
    else if (m == WM_NCACTIVATE || m == WM_SHOWWINDOW || m == WM_SETREDRAW)
        P1("%d", w);
    else if (m == WM_SIZE)
        P4("%d(%d,%d)", w, LOWORD(l), HIWORD(l), 0);
    else if (m == WM_MOVE)
        P2("(%d,%d)", (short)LOWORD(l), (short)HIWORD(l));
    else if (m == WM_SYSCOMMAND)
        P2("%x,%x", w, l);
    else if (m == WM_PARENTNOTIFY)
        P2("%d:%d", LOWORD(w), HIWORD(w));
}

static LRESULT CALLBACK client_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (listening)
        hear(h, m, w, l);
    return CallWindowProcA(client_was, h, m, w, l);
}
static LRESULT CALLBACK kid_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_NCCREATE) {
        const CREATESTRUCTA *c = (const CREATESTRUCTA *)l;
        const MDICREATESTRUCTA *mc = c->lpCreateParams;
        kids[mc->lParam] = h;
        P4("[%d,%d,%d,%d", c->x, c->y, c->cx, c->cy);
        P4(" %x %x %d %x]", c->style, c->dwExStyle, (int)(UINT_PTR)c->hMenu, mc->style);
    }
    if (listening)
        hear(h, m, w, l);
    return DefMDIChildProcA(h, m, w, l);
}
static LRESULT CALLBACK frame_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (listening)
        hear(h, m, w, l);
    return DefFrameProcA(h, client, m, w, l);
}

static void put_menu(const char *name, HMENU m)
{
    put("\r\n   ");
    put(name);
    for (int i = 0; i < GetMenuItemCount(m); i++) {
        char t[64] = "";
        MENUITEMINFOA q;
        zero(&q, sizeof q);
        q.cbSize = sizeof q;
        q.fMask = MIIM_TYPE | MIIM_STATE | MIIM_ID | MIIM_SUBMENU;
        q.dwTypeData = t;
        q.cch = sizeof t;
        GetMenuItemInfoA(m, (UINT)i, TRUE, &q);
        P4(" {%x %x %x ", q.fType, q.fState, q.hSubMenu ? 0 : q.wID, 0);
        if (q.fType & MFT_BITMAP)
            P1("bitmap %d", (UINT_PTR)q.dwTypeData);
        else if (!(q.fType & MFT_SEPARATOR))
            put(i && q.wID == FIRST + 9 ? "more" : t);          /* in the system's language */
        put("}");
    }
}

/* what there is after a step; how long the thumbs are is left out */
static void state(void)
{
    char t[80];
    RECT r;
    POINT o = { 0, 0 };
    BOOL max = 9;
    int shown = 0;
    DWORD style = (DWORD)GetWindowLongA(client, GWL_STYLE);
    GetWindowTextA(frame, t, sizeof t);
    GetClientRect(client, &r);
    put("\r\n   '");
    put(t);
    P4("' client %dx%d %x", r.right, r.bottom, style, 0);
    for (int b = SB_HORZ; b <= SB_VERT; b++) {
        SCROLLINFO s;
        zero(&s, sizeof s);
        s.cbSize = sizeof s;
        s.fMask = SIF_ALL;
        if ((style & (b ? WS_VSCROLL : WS_HSCROLL)) && GetScrollInfo(client, b, &s))
            P4(" bar%d %d..%d at %d", b, s.nMin, s.nMax, s.nPos);
    }
    HWND active = (HWND)SendMessageA(client, WM_MDIGETACTIVE, 0, (LPARAM)&max);
    put(" active ");
    put(name_of(active));
    P1("/%d focus ", max);
    put(name_of(GetFocus()));
    ClientToScreen(client, &o);
    put("\r\n   order");
    for (HWND h = GetWindow(client, GW_CHILD); h && shown < N(kids); h = GetWindow(h, GW_HWNDNEXT), shown++) {
        GetWindowRect(h, &r);
        put(" ");
        put(name_of(h));
        P4("(%d,%d,%dx%d)", r.left - o.x, r.top - o.y, r.right - r.left, r.bottom - r.top);
        P2("%x#%d", (DWORD)GetWindowLongA(h, GWL_STYLE) >> 16, GetWindowLongA(h, GWL_ID));
    }
    put_menu("bar", GetMenu(frame));
    put_menu("windows", window_menu[0]);
}

static void step_start(const char *name)
{
    pump();
    put(name);
    put(":");
    listening = 1;
}
static void step_end(void)
{
    listening = 0;
    state();
    listening = 1;
    put("\r\n   later");
    pump();
    listening = 0;
    state();
    end_rec();
}
#define STEP(name, call) do { step_start(name); call; step_end(); } while (0)

static HWND kid(int i, DWORD style, int x, int y, int cx, int cy)
{
    char t[16];
    MDICREATESTRUCTA c = { KID, t, GetModuleHandleA(NULL), x, y, cx, cy, style, i };
    wsprintfA(t, "kid%d", i);
    return (HWND)SendMessageA(client, WM_MDICREATE, 0, (LPARAM)&c);
}
static LRESULT ask(UINT m, int i, LPARAM l)
{
    return SendMessageA(client, m, i < 0 ? 0 : (WPARAM)kids[i], l);
}

static void unmake(void)
{
    listening = 0;
    if (!frame)
        return;
    SetMenu(frame, NULL);
    DestroyWindow(frame);
    DestroyMenu(menu[0]);
    DestroyMenu(menu[1]);
    frame = client = NULL;
    zero(kids, sizeof kids);
    pump();
}
static void make(DWORD style)
{
    HINSTANCE inst = GetModuleHandleA(NULL);
    unmake();
    for (int i = 0; i < 2; i++) {
        menu[i] = CreateMenu();
        window_menu[i] = CreatePopupMenu();
        AppendMenuA(window_menu[i], MF_STRING, 2, i ? "&Zoom" : "&Tile");
    }
    file_menu = CreatePopupMenu();
    AppendMenuA(file_menu, MF_STRING, 1, "&Open");
    AppendMenuA(menu[0], MF_POPUP, (UINT_PTR)file_menu, "&File");
    AppendMenuA(menu[0], MF_POPUP, (UINT_PTR)window_menu[0], "&Window");
    AppendMenuA(menu[1], MF_POPUP, (UINT_PTR)window_menu[1], "W&in");
    frame = CreateWindowExA(0, FRAME, "Frame", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN | WS_VISIBLE, 20, 20, 500, 400,
                            NULL, menu[0], inst, NULL);
    CLIENTCREATESTRUCT cc = { window_menu[0], FIRST };
    client = CreateWindowExA(WS_EX_CLIENTEDGE, "MDICLIENT", "", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | style, 0, 0, 0, 0,
                             frame, (HMENU)77, inst, &cc);
    client_was = (WNDPROC)SetWindowLongA(client, GWL_WNDPROC, (LONG)client_proc);
    RECT r;
    GetClientRect(frame, &r);
    SendMessageA(frame, WM_SIZE, 0, MAKELONG(r.right, r.bottom));
    SetForegroundWindow(frame);
    pump();
}

#define BARS (WS_HSCROLL | WS_VSCROLL)

static void making(void)
{
    make(BARS);
    STEP("new 0", kid(0, 0, DEF, DEF, DEF, DEF));
    STEP("new 1", kid(1, 0, DEF, DEF, DEF, DEF));
    STEP("new 2, placed", kid(2, WS_SYSMENU, 30, 30, 150, 120));
    STEP("new 3, minimized", kid(3, WS_MINIMIZE, DEF, DEF, DEF, DEF));
    STEP("new 4, only x is default", kid(4, 0, DEF, 7, 0, 0));
    STEP("new 5, maximized", kid(5, WS_MAXIMIZE, DEF, DEF, DEF, DEF));
    STEP("new 6", kid(6, 0, DEF, DEF, DEF, DEF));
    make(MDIS_ALLCHILDSTYLES);
    STEP("new 0, hidden", kid(0, WS_CAPTION, 10, 10, 200, 150));
    STEP("new 1, shown", kid(1, WS_CAPTION | WS_VISIBLE, 40, 40, 200, 150));
    STEP("show 0", ShowWindow(kids[0], SW_SHOWNORMAL));
    STEP("activate 0", ask(WM_MDIACTIVATE, 0, 0));
}

static void activating(void)
{
    make(BARS);
    for (int i = 0; i < 4; i++)
        kid(i, 0, DEF, DEF, DEF, DEF);
    STEP("activate 1", ask(WM_MDIACTIVATE, 1, 0));
    STEP("activate 1 again", ask(WM_MDIACTIVATE, 1, 0));
    STEP("next", ask(WM_MDINEXT, -1, 0));
    STEP("next of 0", ask(WM_MDINEXT, 0, 0));
    STEP("previous", ask(WM_MDINEXT, -1, 1));
    STEP("disable 2", EnableWindow(kids[2], FALSE));
    STEP("activate the disabled one", ask(WM_MDIACTIVATE, 2, 0));
    STEP("next past it", ask(WM_MDINEXT, -1, 0));
    STEP("enable 2", EnableWindow(kids[2], TRUE));
    STEP("hide 2", ShowWindow(kids[2], SW_HIDE));
    STEP("hide the active one", ShowWindow((HWND)ask(WM_MDIGETACTIVE, -1, 0), SW_HIDE));
    STEP("close 3", SendMessageA(kids[3], WM_CLOSE, 0, 0));
    STEP("destroy 2", ask(WM_MDIDESTROY, 2, 0));
    STEP("destroy 1", ask(WM_MDIDESTROY, 1, 0));
    STEP("destroy 0", ask(WM_MDIDESTROY, 0, 0));
}

static void maximizing(void)
{
    make(BARS);
    for (int i = 0; i < 3; i++)
        kid(i, 0, DEF, DEF, DEF, DEF);
    STEP("maximize 2", ask(WM_MDIMAXIMIZE, 2, 0));
    STEP("the frame's title", SetWindowTextA(frame, "New"));
    STEP("2's title", SetWindowTextA(kids[2], "two"));
    STEP("no title of 2", SetWindowTextA(kids[2], ""));
    STEP("activate 0", ask(WM_MDIACTIVATE, 0, 0));
    STEP("next", ask(WM_MDINEXT, -1, 0));
    STEP("a smaller frame", SetWindowPos(frame, NULL, 0, 0, 450, 350, SWP_NOMOVE | SWP_NOZORDER));
    STEP("a command to restore", SendMessageA(frame, WM_COMMAND, SC_RESTORE, 0));
    STEP("the system menu's maximize", SendMessageA(kids[1], WM_SYSCOMMAND, SC_MAXIMIZE, 0));
    STEP("the menu bar's minimize", SendMessageA(frame, WM_COMMAND, SC_MINIMIZE, 0));
    STEP("ShowWindow", ShowWindow(kids[0], SW_MAXIMIZE));
    STEP("the menu bar's close", SendMessageA(frame, WM_COMMAND, SC_CLOSE, 0));
    STEP("restore", ask(WM_MDIRESTORE, 2, 0));
}

static void window_list(void)
{
    make(0);
    for (int i = 0; i < 8; i++)
        kid(i, 0, DEF, DEF, DEF, DEF);
    STEP("the ninth", kid(8, 0, DEF, DEF, DEF, DEF));
    STEP("the tenth", kid(9, 0, DEF, DEF, DEF, DEF));
    STEP("the eleventh", kid(10, 0, DEF, DEF, DEF, DEF));
    STEP("activate 9", ask(WM_MDIACTIVATE, 9, 0));
    STEP("a title", SetWindowTextA(kids[4], "A & B"));
    STEP("the title later", SendMessageA(client, WM_MDIREFRESHMENU, 0, 0));
    STEP("command of the third", SendMessageA(frame, WM_COMMAND, FIRST + 2, 0));
    STEP("destroy 2", ask(WM_MDIDESTROY, 2, 0));
    STEP("another menu", SendMessageA(client, WM_MDISETMENU, (WPARAM)menu[1], (LPARAM)window_menu[1]));
    STEP("the first menu", SendMessageA(client, WM_MDISETMENU, (WPARAM)menu[0], (LPARAM)window_menu[0]));
}

static void arranging(void)
{
    make(0);
    for (int i = 0; i < 5; i++)
        kid(i, 0, DEF, DEF, DEF, DEF);
    STEP("cascade", ask(WM_MDICASCADE, -1, 0));
    STEP("tile", ask(WM_MDITILE, -1, 0));
    STEP("tile one above the other", SendMessageA(client, WM_MDITILE, MDITILE_HORIZONTAL, 0));
    STEP("minimize 1", ShowWindow(kids[1], SW_MINIMIZE));
    STEP("minimize 3", ShowWindow(kids[3], SW_MINIMIZE));
    STEP("tile beside the icons", ask(WM_MDITILE, -1, 0));
    STEP("move an icon", SetWindowPos(kids[1], NULL, 100, 50, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE));
    STEP("arrange", ask(WM_MDIICONARRANGE, -1, 0));
    STEP("maximize 0", ask(WM_MDIMAXIMIZE, 0, 0));
    STEP("cascade", ask(WM_MDICASCADE, -1, 0));
}

static void scrolling(void)
{
    make(BARS);
    kid(0, 0, 0, 0, 150, 120);
    STEP("out to the right", SetWindowPos(kids[0], NULL, 400, 30, 0, 0, SWP_NOSIZE | SWP_NOZORDER));
    STEP("a line", SendMessageA(client, WM_HSCROLL, SB_LINERIGHT, 0));
    STEP("the end of scrolling", SendMessageA(client, WM_HSCROLL, SB_ENDSCROLL, 0));
    STEP("out to the left", SetWindowPos(kids[0], NULL, -60, 0, 0, 0, SWP_NOSIZE | SWP_NOZORDER));
    STEP("back in", SetWindowPos(kids[0], NULL, 10, 10, 0, 0, SWP_NOSIZE | SWP_NOZORDER));
    STEP("out at both", SetWindowPos(kids[0], NULL, 420, 300, 0, 0, SWP_NOSIZE | SWP_NOZORDER));
    STEP("maximize", ask(WM_MDIMAXIMIZE, 0, 0));
    STEP("restore", ask(WM_MDIRESTORE, 0, 0));
    STEP("destroy", ask(WM_MDIDESTROY, 0, 0));
}

static void key(const char *name, UINT m, WPARAM vk, int shift)
{
    BYTE was[256], down[256];
    MSG msg = { (HWND)ask(WM_MDIGETACTIVE, -1, 0), m, vk, 1, 0, { 0, 0 } };
    GetKeyboardState(was);
    zero(down, sizeof down);
    down[VK_CONTROL] = 0x80;
    down[VK_SHIFT] = shift ? 0x80 : 0;
    SetKeyboardState(down);
    STEP(name, P1("%d", TranslateMDISysAccel(client, &msg)));
    SetKeyboardState(was);
}
static void keys(void)
{
    make(0);
    for (int i = 0; i < 4; i++)
        kid(i, 0, DEF, DEF, DEF, DEF);
    key("Ctrl+F6", WM_KEYDOWN, VK_F6, 0);
    key("Ctrl+Tab", WM_KEYDOWN, VK_TAB, 0);
    key("Ctrl+Shift+F6", WM_KEYDOWN, VK_F6, 1);
    key("Ctrl+F5", WM_KEYDOWN, VK_F5, 0);
    key("Ctrl+F6 up", WM_KEYUP, VK_F6, 0);
    key("Ctrl+F4", WM_KEYDOWN, VK_F4, 0);
}

void test_mdi(void)
{
    WNDCLASSA wc = { 0, frame_proc, 0, 0, GetModuleHandleA(NULL), NULL, NULL, (HBRUSH)(COLOR_WINDOW + 1), NULL, FRAME };
    RegisterClassA(&wc);
    wc.lpfnWndProc = kid_proc;
    wc.lpszClassName = KID;
    RegisterClassA(&wc);
    making();
    group("MDI: new children", 0x475BDB6E);
    activating();
    group("MDI: the active child", 0xA519872A);
    maximizing();
    group("MDI: a maximized child", 0xF69859E4);
    window_list();
    group("MDI: the window menu", 0xAFE1A4CB);
    arranging();
    group("MDI: arranging", 0x409E6CEC);
    scrolling();
    group("MDI: scrolling", 0xCE0E54E5);
    keys();
    group("MDI: keys", 0xB380BA96);
    unmake();
    UnregisterClassA(FRAME, wc.hInstance);
    UnregisterClassA(KID, wc.hInstance);
}

#ifdef MDI_MAIN
RECORDS_MAIN("MDITEST", test_mdi)
#endif
