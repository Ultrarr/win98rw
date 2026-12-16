/* GUITEST.EXE - a Win32 GUI program for win98rw's USER32.DLL and GDI32.DLL:
 * the screen device, windows and their messages, painting and clipping
 * (checked pixel by pixel), DIB sections and StretchDIBits, posted and
 * sent messages, timers, the shell hook, scroll bars, the EDIT, BUTTON,
 * LISTBOX and COMBOBOX controls, MessageBox closed by a timer pressing Enter, and
 * menus (a menu bar, popups, the keyboard, templates, the system menu),
 * pointers (the animated IDC_WAIT, an .ANI file, start feedback),
 * OLE32's DoDragDrop,
 * a second GUITEST as a child process (/P) with a window of its own, DDE
 * between this one (a DDEML server) and another (/E, the client), a
 * failing one (/F) and the box that says so, and a second thread with a
 * window and a message loop; a program that stops responding (/H):
 * SendMessageTimeout, IsHungAppWindow, the queue's share per thread and
 * Close Program (Ctrl+Alt+Del) ending it; and one stuck in a system DLL
 * (/S) that the kernel's watchdog ends on Ctrl+Alt+Del (test mode only).
 * Built with -nostdlib: imports only KERNEL32, USER32 and GDI32.
 * Prints "GUITEST: PASS" to the QEMU debug console (port E9h) and, at the
 * end, to standard output; the exit code is the failed check, 0 = pass.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <commctrl.h>
#include <dde.h>
#include <ddeml.h>

static int imin_(int a, int b) { return a < b ? a : b; }
void *memcpy(void *d, const void *s, size_t n)   /* -nostdlib: the compiler's copies come here */
{
    BYTE *o = d;
    const BYTE *i = s;
    while (n--)
        *o++ = *i++;
    return d;
}
static int len(const char *s) { int n = 0; while (s[n]) n++; return n; }
static int same(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a == *b; }
static int same_prefix(const char *s, const char *p) { while (*p && *p == *s) p++, s++; return !*p; }
static int contains(const char *s, const char *p) { for (; *s; s++) if (same_prefix(s, p)) return 1; return 0; }

static void e9(const char *s)
{
    for (; *s; s++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
}

static void finish(const char *s, int code)
{
    e9(s);
    /* the screen is in graphics mode: print to the console only at the end */
    DWORD w;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, (DWORD)len(s), &w, NULL);
    ExitProcess((UINT)code);
}

static void fail(int n, const char *what)
{
    char b[96];
    wsprintfA(b, "GUITEST: FAIL %d: %s\r\n", n, what);
    finish(b, n);
}

static void note(const char *what)
{
    char b[96];
    wsprintfA(b, "GUITEST: %s\r\n", what);
    e9(b);
}

static void check_pixel(int n, HDC dc, int x, int y, COLORREF want, const char *what)
{
    COLORREF c = GetPixel(dc, x, y);
    if (c != want) {
        char b[96];
        wsprintfA(b, "%s: pixel %d,%d is %06x, want %06x", what, x, y, (unsigned)c, (unsigned)want);
        fail(n, b);
    }
}

/* let everything queued happen: paints, posted messages */
static void pump(void)
{
    MSG m;
    for (int i = 0; i < 1000 && PeekMessageA(&m, NULL, 0, 0, PM_REMOVE); i++) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
}

#define RED RGB(255, 0, 0)
#define BLUE RGB(0, 0, 255)
#define GREEN RGB(0, 255, 0)

static int got_create, got_size, got_paint, got_destroy, got_user, got_timer, got_command, cmd_code;
static int cb_log[32], cb_n;            /* COMBOBOX notifications, in order */
static int size_cx, size_cy;
static UINT shell_msg;
static int shell_created;
static HWND shell_hwnd;

static int got_dispchange, dispchange_w;

static LRESULT CALLBACK main_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_CREATE:
        got_create++;
        return 0;
    case WM_SIZE:
        got_size++;
        size_cx = LOWORD(lp);
        size_cy = HIWORD(lp);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT r;
        GetClientRect(h, &r);
        HBRUSH red = CreateSolidBrush(RED);
        FillRect(dc, &r, red);
        DeleteObject(red);
        HBRUSH blue = CreateSolidBrush(BLUE);
        HGDIOBJ ob = SelectObject(dc, blue);
        HGDIOBJ op = SelectObject(dc, GetStockObject(NULL_PEN));
        Rectangle(dc, 20, 20, 61, 41);
        SelectObject(dc, ob);
        SelectObject(dc, op);
        DeleteObject(blue);
        EndPaint(h, &ps);
        got_paint++;
        return 0;
    }
    case WM_USER + 1:
        got_user = (int)wp;
        return 0;
    case WM_DISPLAYCHANGE:
        got_dispchange = (int)wp;
        dispchange_w = LOWORD(lp);
        return 0;
    case WM_USER + 2:
        return 42;
    case WM_TIMER:
        if (wp == 7)
            got_timer++;
        return 0;
    case WM_COMMAND:
        got_command = LOWORD(wp);
        cmd_code = HIWORD(wp);
        if (LOWORD(wp) >= 13 && LOWORD(wp) <= 15 && cb_n < 32)
            cb_log[cb_n++] = HIWORD(wp);
        return 0;
    case WM_DESTROY:
        got_destroy++;
        return 0;
    }
    if (shell_msg && m == shell_msg) {
        if (wp == HSHELL_WINDOWCREATED) {
            shell_created++;
            shell_hwnd = (HWND)lp;
        }
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

/* without /T: a window to look at and try by hand, closed by its button */
static LRESULT CALLBACK demo_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_COMMAND && (LOWORD(wp) == 109 || LOWORD(wp) == 110)) {
        HMENU v = GetSubMenu(GetMenu(h), 1);
        CheckMenuItem(v, LOWORD(wp), MF_BYCOMMAND | (GetMenuState(v, LOWORD(wp), MF_BYCOMMAND) & MF_CHECKED ? MF_UNCHECKED : MF_CHECKED));
        return 0;
    }
    if (m == WM_COMMAND && LOWORD(wp) == IDCANCEL && HIWORD(wp) <= BN_CLICKED) {
        DestroyWindow(h);
        return 0;
    }
    if (m == WM_COMMAND && LOWORD(wp) == 104 && HIWORD(wp) <= BN_CLICKED) {
        MessageBoxA(h, "Hello from USER32.DLL.", "win98rw", MB_OK);
        return 0;
    }
    if (m == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

static void demo(HINSTANCE inst, int sw, int sh)
{
    WNDCLASSA wc = { 0, demo_proc, 0, 0, inst, NULL, NULL, (HBRUSH)(COLOR_BTNFACE + 1), NULL, "GuiDemo" };
    RegisterClassA(&wc);
    int ww = imin_(sw, 440), wh = imin_(sh, 350);
    HWND w = CreateWindowExA(0, "GuiDemo", "GUITEST: all checks passed", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                             (sw - ww) / 2, (sh - wh) / 2, ww, wh, NULL, NULL, inst, NULL);
    CreateWindowExA(0, "Static", "USER32 and GDI32 of win98rw. Type, click, drag the window.",
                    WS_CHILD | WS_VISIBLE, 10, 8, 410, 18, w, (HMENU)100, inst, NULL);
    CreateWindowExA(WS_EX_CLIENTEDGE, "Edit", "Multi-line EDIT control.\r\nArrows, Home/End, Shift to select,\r\nCtrl+C / Ctrl+V.",
                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_WANTRETURN,
                    10, 30, 250, 120, w, (HMENU)101, inst, NULL);
    HWND lb = CreateWindowExA(WS_EX_CLIENTEDGE, "ListBox", NULL, WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY,
                              270, 30, 150, 120, w, (HMENU)102, inst, NULL);
    static const char *const items[] = { "486 DX4", "Pentium MMX", "Pentium II", "Pentium III", "Pentium M",
                                         "Crusoe TM5600", "Crusoe TM5800", "K6-2", "Athlon", "Celeron" };
    for (int i = 0; i < 10; i++)
        SendMessageA(lb, LB_ADDSTRING, 0, (LPARAM)items[i]);
    SendMessageA(lb, LB_SETCURSEL, 0, 0);
    CreateWindowExA(0, "Button", "Options", WS_CHILD | WS_VISIBLE | BS_GROUPBOX, 10, 158, 250, 90, w, (HMENU)103, inst, NULL);
    CreateWindowExA(0, "Button", "&Check box", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, 20, 178, 200, 20, w, (HMENU)105, inst, NULL);
    CreateWindowExA(0, "Button", "Radio &one", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_GROUP | BS_AUTORADIOBUTTON, 20, 200, 200, 20, w, (HMENU)106, inst, NULL);
    CreateWindowExA(0, "Button", "Radio &two", WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON, 20, 222, 200, 20, w, (HMENU)107, inst, NULL);
    CheckDlgButton(w, 106, BST_CHECKED);
    CreateWindowExA(0, "Button", "&Message", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_GROUP | BS_PUSHBUTTON, 270, 170, 150, 26, w, (HMENU)104, inst, NULL);
    CreateWindowExA(0, "Button", "Close", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, 270, 210, 150, 26, w, (HMENU)IDCANCEL, inst, NULL);
    HMENU bar = CreateMenu(), file = CreatePopupMenu(), view = CreatePopupMenu(), help = CreatePopupMenu();
    AppendMenuA(file, MF_STRING, 104, "&Message...\tCtrl+M");
    AppendMenuA(file, MF_SEPARATOR, 0, NULL);
    AppendMenuA(file, MF_STRING | MF_GRAYED, 108, "&Print");
    AppendMenuA(file, MF_STRING, IDCANCEL, "E&xit\tAlt+F4");
    AppendMenuA(view, MF_STRING | MF_CHECKED, 109, "&Toolbar");
    AppendMenuA(view, MF_STRING, 110, "&Status bar");
    AppendMenuA(help, MF_STRING, 104, "&About GUITEST");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)file, "&File");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)view, "&View");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)help, "&Help");
    SetMenu(w, bar);
    SetFocus(GetDlgItem(w, 101));
    MSG m;
    while (GetMessageA(&m, NULL, 0, 0)) {
        if (IsDialogMessageA(w, &m))
            continue;
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
}

static void CALLBACK press_enter(HWND h, UINT m, UINT_PTR id, DWORD t)
{
    KillTimer(h, id);
    HWND f = GetFocus();
    PostMessageA(f, WM_KEYDOWN, VK_RETURN, 0x001C0001);
    PostMessageA(f, WM_KEYUP, VK_RETURN, (LPARAM)0xC01C0001);
}

/* the buttons of the active message box are on screen, then 'n' picks &No */
static int mb_buttons_seen;
static UINT_PTR mb_fallback;
static void CALLBACK press_n(HWND h, UINT m, UINT_PTR id, DWORD t)
{
    KillTimer(h, id);
    HWND box = GetActiveWindow();
    HDC dc = GetDC(NULL);
    int seen = 0;
    for (HWND b = GetWindow(box, GW_CHILD); b; b = GetWindow(b, GW_HWNDNEXT)) {
        char cls[16];
        RECT r;
        if (!GetClassNameA(b, cls, sizeof cls) || !same(cls, "Button"))
            continue;
        GetWindowRect(b, &r);
        /* the dark bottom-right edge differs from the gray dialog face */
        if (GetPixel(dc, r.right - 1, r.bottom - 1) == RGB(0, 0, 0))
            seen++;
    }
    ReleaseDC(NULL, dc);
    mb_buttons_seen = seen;
    /* the No button's mnemonic, in whatever language USER32 speaks */
    char no[32];
    WPARAM key = 'n';
    if (GetWindowTextA(GetDlgItem(box, IDNO), no, sizeof no))
        for (int i = 0; no[i]; i++)
            if (no[i] == '&' && no[i + 1]) {
                key = (unsigned char)no[i + 1];
                break;
            }
    PostMessageA(GetFocus(), WM_CHAR, (WPARAM)(unsigned char)(UINT_PTR)CharLowerA((LPSTR)key), 0x00310001);
    /* if 'n' is ignored, Enter picks Yes so the test fails instead of hanging */
    mb_fallback = SetTimer(NULL, 0, 1000, press_enter);
}

/* the template dialog: checks itself in WM_INITDIALOG, then OK ends it */
static int dlg_init, dlg_bad;
static INT_PTR CALLBACK tmpl_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_INITDIALOG) {
        char t[32];
        RECT r;
        dlg_init++;
        if (lp != 42) dlg_bad |= 1;
        if (!GetWindowTextA(h, t, sizeof t) || !same(t, "Template dialog")) dlg_bad |= 2;
        /* 80x12 dialog units are 160x24 pixels with the 8x16 font */
        GetWindowRect(GetDlgItem(h, 12), &r);
        if (r.right - r.left != 160 || r.bottom - r.top != 24) dlg_bad |= 4;
        GetClientRect(h, &r);
        if (r.right != 320 || r.bottom != 160) dlg_bad |= 8;
        if (!GetDlgItemTextA(h, 11, t, sizeof t) || !same(t, "&Name:")) dlg_bad |= 16;
        if (LOWORD(SendMessageA(h, DM_GETDEFID, 0, 0)) != IDOK) dlg_bad |= 32;
        HWND ic = GetWindow(GetDlgItem(h, 11), GW_HWNDPREV);
        if (!ic || !SendMessageA(ic, STM_GETICON, 0, 0)) dlg_bad |= 64;
        if (!(GetWindowLongA(h, GWL_EXSTYLE) & WS_EX_DLGMODALFRAME)) dlg_bad |= 128;
        SetDlgItemTextA(h, 12, "typed");
        CheckDlgButton(h, 13, BST_CHECKED);
        PostMessageA(h, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), 0);
        return TRUE;
    }
    if (m == WM_COMMAND && LOWORD(wp) == IDOK) {
        char t[32];
        GetDlgItemTextA(h, 12, t, sizeof t);
        EndDialog(h, same(t, "typed") && IsDlgButtonChecked(h, 13) ? 77 : 1);
        return TRUE;
    }
    return FALSE;
}

static INT_PTR CALLBACK modeless_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    return m == WM_INITDIALOG;
}

/* ---- the child process (GUITEST /P) and its peer window in the parent */

static int child_painted;
static LPARAM child_notified;
static LRESULT CALLBACK child_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    /* the parent is the same EXE at the same address: a message to the
     * child's window run in the parent's process (wrong) would find this
     * procedure there too, so the procedure says where it runs */
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (m >= WM_USER + 5 && m <= WM_USER + 9 && pid != GetCurrentProcessId())
        return -1;
    switch (m) {
    case WM_USER + 5:
        return (LRESULT)(wp * 2 + (WPARAM)lp);
    case WM_USER + 8:                   /* SendNotifyMessage from the parent */
        child_notified = lp;
        return 0;
    case WM_USER + 9:
        return child_notified;
    case WM_USER + 6:                   /* a send back to the parent, inside a send */
        return SendMessageA((HWND)wp, WM_USER + 7, 0, 0) + 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT r;
        GetClientRect(h, &r);
        HBRUSH b = CreateSolidBrush(RGB(255, 0, 0));
        FillRect(dc, &r, b);
        DeleteObject(b);
        EndPaint(h, &ps);
        child_painted = 1;
        return 0;
    }
    case WM_DESTROY:
        PostQuitMessage(5);
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

static void child_main(HINSTANCE inst)
{
    /* the parent has a class of this name too: classes are per process */
    WNDCLASSA wc = { 0, child_proc, 0, 0, inst, NULL, LoadCursorA(NULL, (LPCSTR)IDC_ARROW),
                     (HBRUSH)(COLOR_WINDOW + 1), NULL, "GuiTest" };
    if (!RegisterClassA(&wc))
        ExitProcess(90);
    HWND w = CreateWindowExA(0, "GuiTest", "GUITEST starting", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                             200, 60, 160, 120, NULL, NULL, inst, NULL);
    if (!w)
        ExitProcess(91);
    /* a COMCTL32 tooltip subclasses the window, as Winamp's do: its
     * procedure is then COMCTL32's (shared), which calls ours. The
     * parent's messages must still run here, not in the parent. */
    HMODULE cc = LoadLibraryA("COMCTL32.DLL");
    void (WINAPI *init)(void) = cc ? (void (WINAPI *)(void))(void *)GetProcAddress(cc, "InitCommonControls") : NULL;
    if (init)
        init();
    HWND tip = CreateWindowExA(WS_EX_TOPMOST, TOOLTIPS_CLASSA, NULL, WS_POPUP | TTS_ALWAYSTIP, 0, 0, 0, 0, w, NULL, inst, NULL);
    TOOLINFOA ti = { 0 };
    ti.cbSize = TTTOOLINFOA_V1_SIZE;
    ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    ti.hwnd = w;
    ti.uId = (UINT_PTR)w;
    ti.lpszText = "GUITEST child";
    if (!tip || !SendMessageA(tip, TTM_ADDTOOLA, 0, (LPARAM)&ti) || GetWindowLongA(w, GWL_WNDPROC) == (LONG)child_proc)
        ExitProcess(93);
    SetWindowTextA(w, "GUITEST child");
    MSG m;
    while (GetMessageA(&m, NULL, 0, 0)) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
    ExitProcess(child_painted ? (UINT)m.wParam + 40 : 92);
}

static LRESULT CALLBACK peer_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_USER + 7)
        return 98;
    return DefWindowProcA(h, m, wp, lp);
}

static void test_processes(HINSTANCE inst)
{
    WNDCLASSA pc = { 0, peer_proc, 0, 0, inst, NULL, NULL, NULL, NULL, "GuiTestPeer" };
    RegisterClassA(&pc);
    HWND peer = CreateWindowExA(0, "GuiTestPeer", "peer", WS_POPUP, 0, 0, 10, 10, NULL, NULL, inst, NULL);
    char line[] = "GUITEST.EXE /P";
    STARTUPINFOA si = { sizeof si };
    PROCESS_INFORMATION pi;
    if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
        fail(64, "CreateProcessA of a Win32 GUI program");
    HWND cw = NULL;
    for (int i = 0; i < 300 && !cw; i++) {
        pump();
        Sleep(10);
        cw = FindWindowA("GuiTest", "GUITEST child");
    }
    if (!cw) {
        DWORD code = 0;
        char b[64];
        GetExitCodeProcess(pi.hProcess, &code);
        wsprintfA(b, "the child's window did not appear (child: %d)", (int)code);
        fail(64, b);
    }
    DWORD cpid = 0;
    GetWindowThreadProcessId(cw, &cpid);
    if (cpid != pi.dwProcessId || cpid == GetCurrentProcessId())
        fail(65, "GetWindowThreadProcessId");
    if (SendMessageA(cw, WM_USER + 5, 20, 2) != 42)
        fail(66, "SendMessage to another process");
    char t[32];
    if (!SetWindowTextA(cw, "renamed") || SendMessageA(cw, WM_GETTEXT, sizeof t, (LPARAM)t) != 7 ||
        !same(t, "renamed") || GetWindowTextA(cw, t, sizeof t) != 7)
        fail(67, "WM_SETTEXT/WM_GETTEXT between processes");
    if (SendMessageA(cw, WM_USER + 6, (WPARAM)peer, 0) != 99)
        fail(68, "a send back from the other process");
    /* SendNotifyMessage to the other process's (subclassed) window: the
     * message runs there, in the window's thread, when it next looks */
    if (!SendNotifyMessageA(cw, WM_USER + 8, 0, 1234))
        fail(152, "SendNotifyMessage to another process");
    LRESULT seen = 0;
    for (int i = 0; i < 100 && seen != 1234; i++) {
        pump();
        Sleep(10);
        seen = SendMessageA(cw, WM_USER + 9, 0, 0);
    }
    if (seen != 1234)
        fail(152, "SendNotifyMessage did not reach the other process's window");
    for (int i = 0; i < 20; i++) {
        pump();
        Sleep(10);
    }
    RECT r;
    GetClientRect(cw, &r);
    POINT c = { r.right / 2, r.bottom / 2 };
    ClientToScreen(cw, &c);
    HDC sdc = GetDC(NULL);
    check_pixel(69, sdc, c.x, c.y, RGB(255, 0, 0), "the child's painting");
    ReleaseDC(NULL, sdc);
    PostMessageA(cw, WM_CLOSE, 0, 0);
    DWORD code = 0;
    for (int i = 0; i < 300 && WaitForSingleObject(pi.hProcess, 0) == WAIT_TIMEOUT; i++)
        pump();
    if (!GetExitCodeProcess(pi.hProcess, &code) || code != 45 || IsWindow(cw)) {
        char b[64];
        wsprintfA(b, "the child's end: exit code %d", (int)code);
        fail(70, b);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    DestroyWindow(peer);
    pump();
}

/* ---- DDE between processes: this GUITEST is a DDEML server, a second
 * one (GUITEST /E) its client, first with DDEML, then with the WM_DDE_*
 * messages by hand. The data, the atoms and the handle of the commands
 * cross from one process's memory to the other's. */
static DWORD dde_id;
static HSZ dde_svc, dde_topic, dde_count;
static char dde_poked[32], dde_cmd[32];
static int dde_connects, dde_disconnects, dde_bumps;

static HDDEDATA CALLBACK dde_server_cb(UINT type, UINT fmt, HCONV c, HSZ h1, HSZ h2, HDDEDATA d, ULONG_PTR d1, ULONG_PTR d2)
{
    char item[32], b[80];
    switch (type) {
    case XTYP_CONNECT:
        dde_connects++;
        return (HDDEDATA)(UINT_PTR)(DdeCmpStringHandles(h1, dde_topic) == 0);
    case XTYP_DISCONNECT:
        dde_disconnects++;
        return 0;
    case XTYP_REQUEST:
    case XTYP_ADVREQ:
        DdeQueryStringA(dde_id, h2, item, sizeof item, CP_WINANSI);
        if (fmt != CF_TEXT)
            return 0;
        if (same(item, "Hello"))
            lstrcpyA(b, "Hello from the server");
        else if (same(item, "State"))
            wsprintfA(b, "%s|%s", dde_poked, dde_cmd);
        else if (same(item, "Count"))
            wsprintfA(b, "%d", dde_bumps);
        else
            return 0;
        return DdeCreateDataHandle(dde_id, (LPBYTE)b, (DWORD)len(b) + 1, 0, h2, CF_TEXT, 0);
    case XTYP_POKE:
        DdeQueryStringA(dde_id, h2, item, sizeof item, CP_WINANSI);
        if (!same(item, "Poked"))
            return (HDDEDATA)DDE_FNOTPROCESSED;
        DdeGetData(d, (LPBYTE)dde_poked, sizeof dde_poked - 1, 0);
        return (HDDEDATA)DDE_FACK;
    case XTYP_EXECUTE:
        DdeGetData(d, (LPBYTE)dde_cmd, sizeof dde_cmd - 1, 0);
        if (same(dde_cmd, "[No]"))
            return (HDDEDATA)DDE_FNOTPROCESSED;
        if (same(dde_cmd, "[Bump]")) {
            dde_bumps++;
            DdePostAdvise(dde_id, dde_topic, dde_count);
        }
        return (HDDEDATA)DDE_FACK;
    case XTYP_ADVSTART:
        return (HDDEDATA)(UINT_PTR)(DdeCmpStringHandles(h2, dde_count) == 0);
    }
    return 0;
}

static int ddec_advised;
static char ddec_adv[16];
static HDDEDATA CALLBACK dde_client_cb(UINT type, UINT fmt, HCONV c, HSZ h1, HSZ h2, HDDEDATA d, ULONG_PTR d1, ULONG_PTR d2)
{
    if (type == XTYP_ADVDATA) {
        ddec_advised++;
        DdeGetData(d, (LPBYTE)ddec_adv, sizeof ddec_adv - 1, 0);
        return (HDDEDATA)DDE_FACK;
    }
    return 0;
}

/* the client by hand: a window that keeps what the server answers */
static HWND raw_server;
static UINT raw_got, raw_flags;
static UINT_PTR raw_lo, raw_hi;
static char raw_text[40];
static LRESULT CALLBACK raw_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_DDE_ACK:
        if (!raw_server) {              /* the answer to WM_DDE_INITIATE: sent, with two atoms */
            raw_server = (HWND)wp;
            GlobalDeleteAtom(LOWORD(lp));
            GlobalDeleteAtom(HIWORD(lp));
            return 0;
        }
        UnpackDDElParam(m, lp, &raw_lo, &raw_hi);
        FreeDDElParam(m, lp);
        raw_got = m;
        return 0;
    case WM_DDE_DATA: {
        UnpackDDElParam(m, lp, &raw_lo, &raw_hi);
        FreeDDElParam(m, lp);
        raw_text[0] = 0;
        raw_flags = 0;
        DDEDATA *d = raw_lo ? GlobalLock((HGLOBAL)raw_lo) : NULL;
        if (d && GlobalSize((HGLOBAL)raw_lo) >= 5) {
            raw_flags = (d->fResponse ? 1 : 0) | (d->fRelease ? 2 : 0) | (d->cfFormat == CF_TEXT ? 4 : 0);
            lstrcpynA(raw_text, (char *)d->Value, sizeof raw_text);
            GlobalUnlock((HGLOBAL)raw_lo);
            GlobalFree((HGLOBAL)raw_lo);
        }
        raw_got = m;
        return 0;
    }
    case WM_DDE_TERMINATE:
        raw_got = m;
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

static int raw_wait(UINT m)
{
    for (int i = 0; i < 500 && raw_got != m; i++) {
        MSG msg;
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE))
            DispatchMessageA(&msg);
        if (raw_got != m)
            Sleep(10);
    }
    int ok = raw_got == m;
    raw_got = 0;
    return ok;
}

static void dde_child_main(HINSTANCE inst)
{
    DWORD id = 0, res = 0;
    char b[64];
    MSG msg;
    if (DdeInitializeA(&id, dde_client_cb, APPCMD_CLIENTONLY, 0) != DMLERR_NO_ERROR)
        ExitProcess(101);
    HSZ svc = DdeCreateStringHandleA(id, "GuiTestDde", CP_WINANSI), topic = DdeCreateStringHandleA(id, "Topic", CP_WINANSI);
    HSZ hello = DdeCreateStringHandleA(id, "Hello", CP_WINANSI), state = DdeCreateStringHandleA(id, "State", CP_WINANSI);
    HSZ poked = DdeCreateStringHandleA(id, "Poked", CP_WINANSI), count = DdeCreateStringHandleA(id, "Count", CP_WINANSI);
    HSZ none = DdeCreateStringHandleA(id, "Nothing", CP_WINANSI);
    HCONV c = DdeConnect(id, svc, topic, NULL);
    if (!c)
        ExitProcess(102);
    /* a request: text from the server's process; an item it does not have */
    HDDEDATA d = DdeClientTransaction(NULL, 0, c, hello, CF_TEXT, XTYP_REQUEST, 5000, &res);
    if (!d || DdeGetData(d, (LPBYTE)b, sizeof b, 0) != 22 || !same(b, "Hello from the server"))
        ExitProcess(103);
    DdeFreeDataHandle(d);
    if (DdeClientTransaction(NULL, 0, c, none, CF_TEXT, XTYP_REQUEST, 5000, &res) || DdeGetLastError(id) != DMLERR_NOTPROCESSED)
        ExitProcess(104);
    /* a poke and commands: our bytes there; commands it refuses */
    if (!DdeClientTransaction((LPBYTE)"poke data", 10, c, poked, CF_TEXT, XTYP_POKE, 5000, &res) || !(res & DDE_FACK))
        ExitProcess(105);
    if (DdeClientTransaction((LPBYTE)"[No]", 5, c, 0, 0, XTYP_EXECUTE, 5000, &res) || DdeGetLastError(id) != DMLERR_NOTPROCESSED)
        ExitProcess(106);
    if (!DdeClientTransaction((LPBYTE)"[Do(1)]", 8, c, 0, 0, XTYP_EXECUTE, 5000, &res) || !(res & DDE_FACK))
        ExitProcess(107);
    d = DdeClientTransaction(NULL, 0, c, state, CF_TEXT, XTYP_REQUEST, 5000, &res);
    if (!d || !DdeGetData(d, (LPBYTE)b, sizeof b, 0) || !same(b, "poke data|[Do(1)]"))
        ExitProcess(108);
    DdeFreeDataHandle(d);
    /* an advise loop: the item comes when the server says it changed, and no longer after its end */
    if (!DdeClientTransaction(NULL, 0, c, count, CF_TEXT, XTYP_ADVSTART, 5000, &res))
        ExitProcess(109);
    if (!DdeClientTransaction((LPBYTE)"[Bump]", 7, c, 0, 0, XTYP_EXECUTE, 5000, &res))
        ExitProcess(110);
    for (int i = 0; i < 200 && !ddec_advised; i++) {
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE))
            DispatchMessageA(&msg);
        Sleep(10);
    }
    if (ddec_advised != 1 || !same(ddec_adv, "1"))
        ExitProcess(110);
    if (!DdeClientTransaction(NULL, 0, c, count, CF_TEXT, XTYP_ADVSTOP, 5000, &res) ||
        !DdeClientTransaction((LPBYTE)"[Bump]", 7, c, 0, 0, XTYP_EXECUTE, 5000, &res))
        ExitProcess(111);
    for (int i = 0; i < 10; i++) {
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE))
            DispatchMessageA(&msg);
        Sleep(10);
    }
    if (ddec_advised != 1)
        ExitProcess(111);
    if (!DdeDisconnect(c) || !DdeUninitialize(id))
        ExitProcess(112);

    /* the same server, the messages by hand */
    WNDCLASSA wc = { 0, raw_proc, 0, 0, inst, NULL, NULL, NULL, NULL, "GuiTestRawDde" };
    RegisterClassA(&wc);
    HWND w = CreateWindowExA(0, "GuiTestRawDde", "", WS_POPUP, 0, 0, 0, 0, NULL, NULL, inst, NULL);
    ATOM asvc = GlobalAddAtomA("GuiTestDde"), atopic = GlobalAddAtomA("Topic");
    SendMessageA(HWND_BROADCAST, WM_DDE_INITIATE, (WPARAM)w, MAKELPARAM(asvc, atopic));
    GlobalDeleteAtom(asvc);
    GlobalDeleteAtom(atopic);
    if (!w || !raw_server)
        ExitProcess(113);
    ATOM aitem = GlobalAddAtomA("Hello");
    PostMessageA(raw_server, WM_DDE_REQUEST, (WPARAM)w, MAKELPARAM(CF_TEXT, aitem));
    if (!raw_wait(WM_DDE_DATA) || raw_flags != 7 || !same(raw_text, "Hello from the server") || (ATOM)raw_hi != aitem)
        ExitProcess(114);
    GlobalDeleteAtom(aitem);
    /* the handle of the commands is ours, and the server's answer names it */
    HGLOBAL cmd = GlobalAlloc(GMEM_FIXED, 8);
    lstrcpyA((char *)cmd, "[Raw]");
    PostMessageA(raw_server, WM_DDE_EXECUTE, (WPARAM)w, (LPARAM)cmd);
    if (!raw_wait(WM_DDE_ACK) || !(raw_lo & 0x8000) || (HGLOBAL)raw_hi != cmd)
        ExitProcess(115);
    GlobalFree(cmd);
    HGLOBAL pk = GlobalAlloc(GMEM_FIXED | GMEM_ZEROINIT, 4 + 9);
    ((DDEPOKE *)pk)->fRelease = 1;
    ((DDEPOKE *)pk)->cfFormat = CF_TEXT;
    lstrcpyA((char *)((DDEPOKE *)pk)->Value, "raw poke");
    ATOM apoke = GlobalAddAtomA("Poked");
    if (!PostMessageA(raw_server, WM_DDE_POKE, (WPARAM)w, PackDDElParam(WM_DDE_POKE, (UINT_PTR)pk, apoke)) ||
        !raw_wait(WM_DDE_ACK) || !(raw_lo & 0x8000) || (ATOM)raw_hi != apoke)
        ExitProcess(116);
    GlobalDeleteAtom(apoke);
    PostMessageA(raw_server, WM_DDE_TERMINATE, (WPARAM)w, 0);
    if (!raw_wait(WM_DDE_TERMINATE))
        ExitProcess(117);
    DestroyWindow(w);
    ExitProcess(100);
}

static void test_dde(void)
{
    char b[96];
    if (DdeInitializeA(&dde_id, dde_server_cb, CBF_SKIP_REGISTRATIONS | CBF_SKIP_UNREGISTRATIONS, 0) != DMLERR_NO_ERROR)
        fail(176, "DdeInitializeA");
    dde_svc = DdeCreateStringHandleA(dde_id, "GuiTestDde", CP_WINANSI);
    dde_topic = DdeCreateStringHandleA(dde_id, "Topic", CP_WINANSI);
    dde_count = DdeCreateStringHandleA(dde_id, "Count", CP_WINANSI);
    if (!dde_svc || DdeQueryStringA(dde_id, dde_svc, b, sizeof b, CP_WINANSI) != 10 || !same(b, "GuiTestDde") ||
        !DdeNameService(dde_id, dde_svc, 0, DNS_REGISTER))
        fail(176, "DDE string handles, DdeNameService");
    char line[] = "GUITEST.EXE /E";
    STARTUPINFOA si = { sizeof si };
    PROCESS_INFORMATION pi;
    if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
        fail(177, "CreateProcessA of the DDE client");
    DWORD code = 0;
    for (int i = 0; i < 3000 && WaitForSingleObject(pi.hProcess, 0) == WAIT_TIMEOUT; i++) {
        pump();
        Sleep(10);
    }
    pump();
    if (!GetExitCodeProcess(pi.hProcess, &code) || code != 100) {
        wsprintfA(b, "DDE between processes: the client stopped at %d", (int)code);
        fail(177, b);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (dde_connects != 2 || dde_disconnects != 2 || dde_bumps != 2 || !same(dde_poked, "raw poke") || !same(dde_cmd, "[Raw]")) {
        wsprintfA(b, "DDE server: %d connects, %d disconnects, %d bumps, '%s', '%s'", dde_connects, dde_disconnects,
                  dde_bumps, dde_poked, dde_cmd);
        fail(178, b);
    }
    DdeNameService(dde_id, dde_svc, 0, DNS_UNREGISTER);
    if (!DdeUninitialize(dde_id) || DdeGetLastError(dde_id) != DMLERR_INVALIDPARAMETER)
        fail(179, "DdeUninitialize");
    note("DDE between two processes, with DDEML and by hand: PASS");
}

/* GUITEST /F fails: the box that says so appears, is closed, the child ends */
static void test_fault(void)
{
    char line[] = "GUITEST.EXE /F";
    STARTUPINFOA si = { sizeof si };
    PROCESS_INFORMATION pi;
    if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
        fail(82, "CreateProcessA of a failing program");
    HWND box = NULL;
    for (int i = 0; i < 300 && !box; i++) {
        pump();
        Sleep(10);
        box = FindWindowA("#32770", "GUITEST.EXE");
    }
    if (!box)
        fail(82, "no box for the failed program");
    DWORD bpid = 0;
    GetWindowThreadProcessId(box, &bpid);
    char t[400];
    HWND st = GetDlgItem(box, 0xFFFF);
    /* the words are the user's language: Russian in 1251 ("Программа") */
    int ru = PRIMARYLANGID(GetUserDefaultLangID()) == LANG_RUSSIAN && GetACP() == 1251;
    if (bpid != pi.dwProcessId || !st || !GetWindowTextA(st, t, sizeof t) ||
        !same_prefix(t, ru ? "\xCF\xF0\xEE\xE3\xF0\xE0\xEC\xEC\xE0 " : "This program has performed an illegal operation") ||
        !contains(t, ru ? " GUITEST.EXE " : "GUITEST.EXE caused an invalid page fault in") ||
        !contains(t, ru ? "GUITEST.EXE \xEF\xEE \xE0\xE4\xF0\xE5\xF1\xF3 " : "module GUITEST.EXE at ")) {
        e9(t);
        fail(83, "the failure box and its words");
    }
    if (WaitForSingleObject(pi.hProcess, 0) != WAIT_TIMEOUT)
        fail(84, "the failed program ended before its box was closed");
    PostMessageA(box, WM_CLOSE, 0, 0);
    for (int i = 0; i < 300 && WaitForSingleObject(pi.hProcess, 0) == WAIT_TIMEOUT; i++) {
        pump();
        Sleep(10);
    }
    DWORD code = 0;
    if (!GetExitCodeProcess(pi.hProcess, &code) || code != EXCEPTION_ACCESS_VIOLATION || IsWindow(box)) {
        char b[64];
        wsprintfA(b, "the failed program's end: exit code %x", (unsigned)code);
        fail(85, b);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}

/* a second thread of this process with a window and a message loop */
static HANDLE thr_ready, thr_go;
static volatile int thr_got_post, thr_notified;
static volatile LRESULT cb_result = -1;
static volatile ULONG_PTR cb_data;

/* USER32's windows and GDI32's objects grow on demand (no fixed 1024
 * windows or 2048 objects any more): more of each at once than that, all
 * usable, handles still 16-bit, then all gone and their slots used again */
static int enum_n;
static BOOL CALLBACK count_win(HWND h, LPARAM lp)
{
    enum_n += GetWindowLongA(h, GWL_USERDATA) == (LONG)lp;
    return TRUE;
}

#define N_OBJS 3000
#define N_WINS 1500
#define N_TOPS 100

static void test_limits(HINSTANCE inst)
{
    static HGDIOBJ o[N_OBJS];
    for (int i = 0; i < N_OBJS; i++) {
        o[i] = CreateSolidBrush(RGB(i & 255, i >> 8, 7));
        if (!o[i] || (DWORD)o[i] >= 0x10000)
            fail(100, "3000 GDI objects at once (16-bit handles)");
    }
    LOGBRUSH lb;
    if (GetObjectA(o[N_OBJS - 1], sizeof lb, &lb) != sizeof lb || lb.lbColor != RGB((N_OBJS - 1) & 255, (N_OBJS - 1) >> 8, 7))
        fail(100, "the 3000th brush is a brush of its own");
    DWORD top = (DWORD)o[N_OBJS - 1];
    for (int i = 0; i < N_OBJS; i++)
        if (!DeleteObject(o[i]))
            fail(101, "DeleteObject of 3000 brushes");
    for (int i = 0; i < N_OBJS; i++) {
        o[i] = CreatePen(PS_SOLID, 1, RGB(0, 0, i & 255));
        if (!o[i] || (DWORD)o[i] > top)
            fail(101, "deleted objects' slots are used again");
    }
    for (int i = 0; i < N_OBJS; i++)
        DeleteObject(o[i]);

    HWND p = CreateWindowA("STATIC", "many", WS_POPUP, 0, 0, 100, 100, NULL, NULL, inst, NULL);
    HWND last = NULL;
    for (int i = 0; i < N_WINS && p; i++) {
        last = CreateWindowA("STATIC", "", WS_CHILD, i % 90, 0, 10, 10, p, (HMENU)(i + 1), inst, NULL);
        if (!last || (DWORD)last >= 0x10000)
            fail(102, "1500 windows at once (16-bit handles)");
    }
    if (!p || GetDlgItem(p, N_WINS) != last || GetDlgCtrlID(last) != N_WINS)
        fail(102, "the 1500th window is a window of its own");
    static HWND tops[N_TOPS];
    for (int i = 0; i < N_TOPS; i++) {
        tops[i] = CreateWindowA("STATIC", "", WS_POPUP, 0, 0, 10, 10, NULL, NULL, inst, NULL);
        if (!tops[i])
            fail(102, "100 top-level windows");
        SetWindowLongA(tops[i], GWL_USERDATA, 0x5752);
    }
    enum_n = 0;
    EnumWindows(count_win, 0x5752);
    if (enum_n != N_TOPS)
        fail(103, "EnumWindows lists 100 top-level windows");
    for (int i = 0; i < N_TOPS; i++)
        DestroyWindow(tops[i]);
    DestroyWindow(p);
    if (IsWindow(last) || IsWindow(p) || IsWindow(tops[0]))
        fail(103, "1500 windows destroyed with their parent");
    HWND again = CreateWindowA("STATIC", "", WS_POPUP, 0, 0, 10, 10, NULL, NULL, inst, NULL);
    if (!again || (DWORD)again > (DWORD)last)
        fail(103, "destroyed windows' slots are used again");
    DestroyWindow(again);
    note("3000 GDI objects and 1600 windows at once");
}

static LRESULT CALLBACK thr_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_USER + 8)
        return (LRESULT)GetCurrentThreadId();   /* runs in the window's thread */
    if (m == WM_USER + 10) {                    /* busy until the test says go */
        thr_notified = 1;
        WaitForSingleObject(thr_go, 5000);
        return 0;
    }
    if (m == WM_USER + 11) {                    /* answers first, then is busy */
        BOOL ok = ReplyMessage(55);
        WaitForSingleObject(thr_go, 5000);
        return ok ? 66 : 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

static DWORD WINAPI thr_main(LPVOID inst)
{
    WNDCLASSA wc = { 0, thr_proc, 0, 0, (HINSTANCE)inst, NULL, NULL, NULL, NULL, "GuiTestThread" };
    RegisterClassA(&wc);
    CreateWindowExA(0, "GuiTestThread", "thread", WS_POPUP, 0, 0, 10, 10, NULL, NULL, (HINSTANCE)inst, NULL);
    SetEvent(thr_ready);
    MSG m;
    while (GetMessageA(&m, NULL, 0, 0)) {
        if (!m.hwnd && m.message == WM_USER + 9)
            thr_got_post = 1;
        DispatchMessageA(&m);
    }
    return (DWORD)m.wParam;         /* its window goes with it */
}

static void CALLBACK send_cb(HWND h, UINT m, ULONG_PTR d, LRESULT r)
{
    cb_data = d;
    cb_result = r;
}

/* pump until *flag is set, at most ms */
static int pump_until(volatile int *flag, DWORD ms)
{
    DWORD t0 = GetTickCount();
    while (!*flag && GetTickCount() - t0 < ms) {
        pump();
        Sleep(10);
    }
    return *flag;
}

static void test_threads(HINSTANCE inst, HWND mine)
{
    thr_ready = CreateEventA(NULL, TRUE, FALSE, NULL);
    DWORD tid = 0, code = 0;
    HANDLE th = CreateThread(NULL, 0, thr_main, inst, 0, &tid);
    DWORD r;
    while ((r = MsgWaitForMultipleObjects(1, &thr_ready, FALSE, 5000, QS_ALLINPUT)) == WAIT_OBJECT_0 + 1)
        pump();
    HWND tw = FindWindowA("GuiTestThread", "thread");
    DWORD pid = 0;
    if (!th || r != WAIT_OBJECT_0 || !tw || GetWindowThreadProcessId(tw, &pid) != tid ||
        pid != GetCurrentProcessId() || GetWindowThreadProcessId(mine, NULL) == tid)
        fail(71, "a window of another thread (MsgWaitForMultipleObjects, GetWindowThreadProcessId)");
    if ((DWORD)SendMessageA(tw, WM_USER + 8, 0, 0) != tid)
        fail(72, "SendMessage to a window of another thread");
    /* SendNotifyMessage does not wait for a busy receiver */
    thr_go = CreateEventA(NULL, FALSE, FALSE, NULL);
    DWORD t0 = GetTickCount();
    if (!SendNotifyMessageA(tw, WM_USER + 10, 0, 0) || GetTickCount() - t0 > 1000)
        fail(145, "SendNotifyMessage to a window of another thread returns at once");
    if (!pump_until(&thr_notified, 3000))
        fail(145, "SendNotifyMessage: the other thread gets the message");
    SetEvent(thr_go);
    /* SendMessageCallback: the answer comes back to the callback here */
    static volatile int got_cb;
    if (!SendMessageCallbackA(tw, WM_USER + 8, 0, 0, send_cb, 0x1234))
        fail(146, "SendMessageCallback");
    DWORD t1 = GetTickCount();
    while (cb_result == -1 && GetTickCount() - t1 < 3000) {
        MSG pm;
        PeekMessageA(&pm, NULL, 0, 0, PM_NOREMOVE);
        Sleep(10);
    }
    got_cb = cb_result == (LRESULT)tid && cb_data == 0x1234;
    if (!got_cb)
        fail(146, "SendMessageCallback: the callback gets the answer");
    /* ReplyMessage: the sender goes on before the receiver is done */
    if (ReplyMessage(1))
        fail(147, "ReplyMessage outside a message from another thread");
    t0 = GetTickCount();
    LRESULT rr = SendMessageA(tw, WM_USER + 11, 0, 0);
    if (rr != 55 || GetTickCount() - t0 > 2000)
        fail(147, "ReplyMessage answers the sender at once");
    SetEvent(thr_go);
    if (!PostThreadMessageA(tid, WM_USER + 9, 0, 0) || !PostThreadMessageA(tid, WM_QUIT, 6, 0))
        fail(73, "PostThreadMessageA");
    if (WaitForSingleObject(th, 5000) != WAIT_OBJECT_0 || !GetExitCodeThread(th, &code) || code != 6 ||
        !thr_got_post)
        fail(73, "a thread's message loop");
    if (IsWindow(tw) || !IsWindow(mine))
        fail(74, "the windows of a thread that ended");
    CloseHandle(th);
    CloseHandle(thr_ready);
    CloseHandle(thr_go);
}

/* The Bochs VBE registers of QEMU's VGA (index 3: bits per pixel), to see
 * the mode the card is really in */
static int vbe_dispi(int index)
{
    unsigned short v;
    __asm__ volatile("outw %w0, %w1" :: "a"((unsigned short)index), "d"(0x1CE));
    __asm__ volatile("inw %w1, %w0" : "=a"(v) : "d"(0x1CF));
    return v;
}

/* the card's own mode register, on QEMU's standard VGA (Bochs DISPI, id B0Cxh)
 * only: other cards (-vga cirrus) answer -1 */
static int dispi_bpp(void)
{
    return (vbe_dispi(0) & 0xFFF0) == 0xB0C0 ? vbe_dispi(3) : -1;
}

/* The desktop in 16, 24 and 32 bits per pixel through ChangeDisplaySettings
 * and back to the registry's mode: the mode list, WM_DISPLAYCHANGE, the
 * card's mode, the window repainted in the new depth, colours, a DIB and a
 * screen-compatible bitmap, and the palette back in the DAC at 8 bpp */
/* ---- not responding: GUITEST /H stops looking for messages, GUITEST /S
 * loops in KERNEL32 (W98RW_TestStuck, test mode only) */

static void hung_main(HINSTANCE inst)
{
    WNDCLASSA wc = { 0, child_proc, 0, 0, inst, NULL, NULL, (HBRUSH)(COLOR_WINDOW + 1), NULL, "GuiTest" };
    if (!RegisterClassA(&wc) ||
        !CreateWindowExA(0, "GuiTest", "GUITEST hung", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 220, 80, 160, 120,
                         NULL, NULL, inst, NULL))
        ExitProcess(94);
    for (volatile int spin = 1; spin; )
        ;                               /* busy in its own code: preempted, never looks */
    ExitProcess(95);
}

static void stuck_main(void)
{
    BOOL (WINAPI *stuck)(DWORD) = (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "W98RW_TestStuck");
    if (stuck)
        stuck(200);                     /* does not come back in test mode */
    ExitProcess(93);
}

static HANDLE run_child(char *line)
{
    STARTUPINFOA si = { sizeof si };
    PROCESS_INFORMATION pi;
    if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
        fail(110, line);
    CloseHandle(pi.hThread);
    return pi.hProcess;
}

static HWND wait_window(const char *cls, const char *title, int ms)
{
    HWND h = NULL;
    for (int i = 0; i < ms / 50 && !(h = FindWindowA(cls, title)); i++) {
        pump();
        Sleep(50);
    }
    return h;
}

static void test_hung(HWND w)
{
    HMODULE u = GetModuleHandleA("USER32.DLL");
    BOOL (WINAPI *is_hung)(HWND) = (void *)GetProcAddress(u, "IsHungAppWindow");
    LPTHREAD_START_ROUTINE cp = (LPTHREAD_START_ROUTINE)(void *)GetProcAddress(u, "W98RW_CloseProgramThread");
    if (!is_hung || !cp)
        fail(110, "IsHungAppWindow, W98RW_CloseProgramThread");
    char b[96];

    /* Close Program waits for Ctrl+Alt+Del in a thread of its own */
    DWORD tid;
    HANDLE th = CreateThread(NULL, 0, cp, NULL, 0, &tid);
    if (!th)
        fail(110, "the Close Program thread");
    CloseHandle(th);

    DWORD t0 = GetTickCount();
    char line[] = "GUITEST.EXE /H";
    HANDLE child = run_child(line);
    HWND cw = wait_window("GuiTest", "GUITEST hung", 5000);
    if (!cw)
        fail(110, "the hung child's window did not appear");
    Sleep(300);

    /* the answer does not come: SendMessageTimeout gives up after its time */
    DWORD_PTR r = 5;
    DWORD t1 = GetTickCount();
    SetLastError(0);
    if (SendMessageTimeoutA(cw, WM_USER + 5, 1, 2, SMTO_NORMAL, 300, &r) || GetLastError() != ERROR_TIMEOUT || r)
        fail(111, "SendMessageTimeout to a busy thread did not time out");
    DWORD el = GetTickCount() - t1;
    if (el < 250 || el > 3000) {
        wsprintfA(b, "SendMessageTimeout of 300 ms took %d ms", (int)el);
        fail(111, b);
    }
    if (is_hung(cw) && GetTickCount() - t0 < 4000)
        fail(112, "IsHungAppWindow before 5 s");

    /* stuck in a system DLL (GUITEST /S): nothing else runs, the kernel's
     * watchdog notes it after 5 s, and the test press of Ctrl+Alt+Del
     * ends it (and opens Close Program). Meanwhile the hung child's 5 s
     * pass too. */
    char line2[] = "GUITEST.EXE /S";
    DWORD code = 0;
    t1 = GetTickCount();
    HANDLE stuck = run_child(line2);
    if (WaitForSingleObject(stuck, 30000) != WAIT_OBJECT_0 || !GetExitCodeProcess(stuck, &code) || code != 1 ||
        GetTickCount() - t1 < 5000) {
        wsprintfA(b, "the watchdog: exit code %d after %d ms", (int)code, (int)(GetTickCount() - t1));
        fail(118, b);
    }
    CloseHandle(stuck);
    note("the watchdog ended a thread stuck in a system DLL");

    /* not responding after 5 s without looking for messages */
    while (!is_hung(cw) && GetTickCount() - t0 < 20000) {
        pump();
        Sleep(100);
    }
    el = GetTickCount() - t0;
    if (!is_hung(cw) || el < 4800) {
        wsprintfA(b, "IsHungAppWindow: %d after %d ms", is_hung(cw), (int)el);
        fail(112, b);
    }
    t1 = GetTickCount();
    if (SendMessageTimeoutA(cw, WM_USER + 5, 1, 2, SMTO_ABORTIFHUNG, 5000, &r) || GetTickCount() - t1 > 1000)
        fail(113, "SMTO_ABORTIFHUNG waited for a hung thread");
    t1 = GetTickCount();
    if (!SendMessageTimeoutA(HWND_BROADCAST, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 5000, &r) || GetTickCount() - t1 > 2000)
        fail(113, "a broadcast with SMTO_ABORTIFHUNG waited for a hung thread");

    /* its messages fill only its share of the queue */
    int posted = 0;
    while (posted < 1000 && PostMessageA(cw, WM_USER + 9, 0, 0))
        posted++;
    if (posted < 1 || posted > 256 || GetLastError() != ERROR_NOT_ENOUGH_QUOTA) {
        wsprintfA(b, "the hung thread's share of the queue: %d posted, error %d", posted, (int)GetLastError());
        fail(114, b);
    }
    if (!PostMessageA(w, WM_NULL, 0, 0))
        fail(114, "the others still post while a hung thread's share is full");
    pump();

    /* Close Program (the press opened it) lists the hung child as not
     * responding (it looks again each second), End Task ends it */
    HWND dlg = wait_window("W98RWCloseProgram", NULL, 5000);
    if (!dlg)
        fail(115, "Ctrl+Alt+Del did not open Close Program");
    HWND list = GetDlgItem(dlg, 100);
    char t[160] = "";
    int at = -1, n = 0;
    for (int k = 0; k < 40 && len(t) <= 12; k++) {
        n = (int)SendMessageA(list, LB_GETCOUNT, 0, 0);
        at = -1;
        for (int i = 0; i < n; i++)
            if ((HWND)SendMessageA(list, LB_GETITEMDATA, (WPARAM)i, 0) == cw)
                at = i;
        t[0] = 0;
        if (at >= 0)
            SendMessageA(list, LB_GETTEXT, (WPARAM)at, (LPARAM)t);
        if (len(t) <= 12)
            Sleep(100);
    }
    if (at < 0 || !same_prefix(t, "GUITEST hung") || len(t) <= 12) {
        wsprintfA(b, "Close Program's list: %d of %d, \"%s\"", at, n, t);
        fail(116, b);
    }
    SendMessageA(list, LB_SETCURSEL, (WPARAM)at, 0);
    PostMessageA(dlg, WM_COMMAND, 101, 0);      /* End Task */
    if (WaitForSingleObject(child, 5000) != WAIT_OBJECT_0 || !GetExitCodeProcess(child, &code) || code != 1 ||
        IsWindow(cw)) {
        wsprintfA(b, "End Task: exit code %d", (int)code);
        fail(117, b);
    }
    CloseHandle(child);
    for (int i = 0; i < 40 && IsWindow(dlg); i++)
        Sleep(50);
    if (IsWindow(dlg))
        fail(117, "Close Program stayed open after End Task");
    note("Close Program ended a program that did not respond");
}

/* Hash the whole table in order, including repeated colours. The values
 * come from Win98 SE on both Rage Pro display drivers. */
static DWORD palette_hash(const PALETTEENTRY *p, UINT n)
{
    DWORD hash = 0;
    for (UINT i = 0; i < n; i++)
        hash = hash * 31 ^ RGB(p[i].peRed, p[i].peGreen, p[i].peBlue);
    return hash;
}

static void test_system_palette(HDC dc, int indexed)
{
    HPALETTE stock = GetStockObject(DEFAULT_PALETTE);
    PALETTEENTRY e[256];
    if (GetSystemPaletteEntries(NULL, 0, 1, e) ||
        GetSystemPaletteEntries(dc, 15, 3, NULL) != 20 ||
        GetSystemPaletteEntries(dc, 0, 256, e) != 256 ||
        palette_hash(e, 256) != (indexed ? 0xB87F1D87 : 0xB764606B))
        fail(159, "system palette colours or count");
    for (int i = 0; i < 256; i++)
        if (e[i].peFlags != (!indexed && i >= 10 && i < 246 ? PC_NOCOLLAPSE : 0))
            fail(159, "system palette flags");
    e[2].peRed = 42;
    if (GetSystemPaletteEntries(dc, 254, 4, e) != 2 || e[1].peRed != 255 || e[2].peRed != 42 ||
        GetSystemPaletteEntries(dc, 256, 1, e) != 0 ||
        GetSystemPaletteEntries(dc, 33, 4, e) != 4 ||
        RGB(e[1].peRed, e[1].peGreen, e[1].peBlue) != (indexed ? RGB(191, 159, 63) : RGB(51, 51, 0)))
        fail(160, "partial system palette");
    HPALETTE p = CreateHalftonePalette(dc);
    if (!p || (indexed ? p == stock : p != stock) ||
        GetPaletteEntries(p, 0, 256, e) != (indexed ? 256u : 20u) ||
        palette_hash(e, indexed ? 256 : 20) != (indexed ? 0xB764606B : 0x3C0E671B))
        fail(161, "halftone palette for device context");
    if (p != stock)
        DeleteObject(p);
    p = CreateHalftonePalette(NULL);
    if (!p || p == stock || GetPaletteEntries(p, 0, 256, e) != 256 ||
        palette_hash(e, 256) != 0xB764606B)
        fail(162, "halftone palette without a device context");
    for (int i = 0; i < 256; i++)
        if (e[i].peFlags != (i >= 10 && i < 246 ? PC_NOCOLLAPSE : 0))
            fail(162, "halftone palette flags");
    DeleteObject(p);
}

static void test_depths(HWND w, int testmode)
{
    static const int depth[3] = { 16, 32, 24 };
    DEVMODEA dm;
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    char b[96];
    for (int k = 0; k < 3; k++) {
        int found = 0;
        for (DWORD i = 0; i < 200; i++) {
            dm.dmSize = sizeof dm;
            dm.dmDriverExtra = 0;
            if (!EnumDisplaySettingsA(NULL, i, &dm))
                break;
            if ((int)dm.dmPelsWidth == sw && (int)dm.dmPelsHeight == sh && (int)dm.dmBitsPerPel == depth[k])
                found = 1;
        }
        if (!found) {
            if (depth[k] != 16)
                continue;           /* not every card has 24 or 32 bpp (QEMU's Cirrus has no 32) */
            wsprintfA(b, "EnumDisplaySettingsA: no %dx%dx%d", sw, sh, depth[k]);
            fail(86, b);
        }
        dm.dmSize = sizeof dm;
        dm.dmDriverExtra = 0;
        dm.dmFields = DM_BITSPERPEL;
        dm.dmBitsPerPel = (DWORD)depth[k];
        if (ChangeDisplaySettingsA(&dm, CDS_TEST) != DISP_CHANGE_SUCCESSFUL)
            fail(87, "ChangeDisplaySettingsA CDS_TEST");
        got_dispchange = 0;
        got_paint = 0;
        LONG r = ChangeDisplaySettingsA(&dm, 0);
        if (r != DISP_CHANGE_SUCCESSFUL) {
            wsprintfA(b, "ChangeDisplaySettingsA to %d bpp: %d", depth[k], (int)r);
            fail(88, b);
        }
        pump();
        HDC sdc = GetDC(NULL);
        int bpp = GetDeviceCaps(sdc, BITSPIXEL);
        if (bpp != depth[k] || (GetDeviceCaps(sdc, RASTERCAPS) & RC_PALETTE) || GetDeviceCaps(sdc, HORZRES) != sw)
            fail(89, "GetDeviceCaps after a depth change");
        if (depth[k] == 16) {
            test_system_palette(sdc, 0);
            HDC mono = CreateCompatibleDC(sdc);
            PALETTEENTRY m[256];
            if (!mono || GetSystemPaletteEntries(mono, 0, 256, m) != 256 ||
                palette_hash(m, 256) != 0xE6D5BC00)
                fail(163, "monochrome bitmap on 16-bit desktop");
            DeleteDC(mono);
        }
        if (testmode && dispi_bpp() >= 0 && dispi_bpp() != depth[k]) {
            wsprintfA(b, "the card is at %d bpp, want %d", dispi_bpp(), depth[k]);
            fail(90, b);
        }
        if (got_dispchange != depth[k] || dispchange_w != sw)
            fail(91, "WM_DISPLAYCHANGE");
        if (!EnumDisplaySettingsA(NULL, ENUM_CURRENT_SETTINGS, &dm) || (int)dm.dmBitsPerPel != depth[k])
            fail(92, "EnumDisplaySettingsA ENUM_CURRENT_SETTINGS");
        if (!got_paint)
            fail(93, "no repaint after a depth change");
        HDC dc = GetDC(w);
        check_pixel(94, dc, 5, 5, RED, "client in a deeper mode");
        check_pixel(94, dc, 30, 30, BLUE, "rectangle in a deeper mode");
        /* a colour off the 8-bit palette keeps its value (16 bpp: 5 or 6 bits) */
        SetPixel(dc, 3, 3, RGB(200, 104, 48));
        COLORREF c = GetPixel(dc, 3, 3);
        int dr = GetRValue(c) - 200, dg = GetGValue(c) - 104, db = GetBValue(c) - 48;
        if (dr < -8 || dr > 8 || dg < -4 || dg > 4 || db < -8 || db > 8) {
            wsprintfA(b, "SetPixel at %d bpp: %06x", depth[k], (unsigned)c);
            fail(95, b);
        }
        /* a screen-compatible bitmap and BitBlt back */
        HDC mdc = CreateCompatibleDC(dc);
        HBITMAP cb = CreateCompatibleBitmap(dc, 16, 16);
        HGDIOBJ old = SelectObject(mdc, cb);
        BitBlt(mdc, 0, 0, 16, 16, dc, 24, 24, SRCCOPY);
        BitBlt(dc, 70, 10, 16, 16, mdc, 0, 0, SRCCOPY);
        check_pixel(96, dc, 75, 15, BLUE, "a compatible bitmap");
        SelectObject(mdc, old);
        DeleteObject(cb);
        DeleteDC(mdc);
        /* text, drawn in black on white */
        RECT tr = { 100, 40, 160, 60 };
        FillRect(dc, &tr, (HBRUSH)GetStockObject(WHITE_BRUSH));
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(0, 0, 0));
        TextOutA(dc, 100, 40, "MW", 2);
        int ink = 0;
        for (int y = 40; y < 56; y++)
            for (int x = 100; x < 120; x++)
                ink += GetPixel(dc, x, y) == RGB(0, 0, 0);
        if (ink < 10)
            fail(97, "text in a deeper mode");
        ReleaseDC(w, dc);
        ReleaseDC(NULL, sdc);
        wsprintfA(b, "desktop at %dx%dx%d", sw, sh, depth[k]);
        note(b);
    }
    dm.dmSize = sizeof dm;
    dm.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT;
    dm.dmPelsWidth = 123;
    dm.dmPelsHeight = 45;
    if (ChangeDisplaySettingsA(&dm, CDS_TEST) != DISP_CHANGE_BADMODE)
        fail(98, "ChangeDisplaySettingsA of a mode the card lacks");
    got_dispchange = 0;
    if (ChangeDisplaySettingsA(NULL, 0) != DISP_CHANGE_SUCCESSFUL)
        fail(99, "ChangeDisplaySettingsA(NULL) back to the registry's mode");
    pump();
    HDC sdc = GetDC(NULL);
    if (GetDeviceCaps(sdc, BITSPIXEL) != 8 || got_dispchange != 8)
        fail(99, "back at 8 bpp");
    ReleaseDC(NULL, sdc);
    if (testmode) {
        unsigned char r, g, bl;
        __asm__ volatile("outb %b0, %w1" :: "a"((unsigned char)6), "d"(0x3C7));
        __asm__ volatile("inb %w1, %b0" : "=a"(r) : "d"(0x3C9));
        __asm__ volatile("inb %w1, %b0" : "=a"(g) : "d"(0x3C9));
        __asm__ volatile("inb %w1, %b0" : "=a"(bl) : "d"(0x3C9));
        if (r != 0 || g != 32 || bl != 32 || (dispi_bpp() >= 0 && dispi_bpp() != 8))
            fail(99, "palette not in the DAC after the depth changes");
    }
    HDC dc = GetDC(w);
    check_pixel(99, dc, 5, 5, RED, "client back at 8 bpp");
    ReleaseDC(w, dc);
}

/* ------------------------------------------------ pointers, drag and drop */

/* a .CUR file in memory: one 32x32 1-bit image, hot spot hx, hy, a
 * filled square of side n in the corner (to tell the frames apart) */
static int make_cur(BYTE *o, int hx, int hy, int n)
{
    const int bits = 40 + 8 + 128 + 128;
    BYTE *p = o;
    WORD hd[3] = { 0, 2, 1 };
    memcpy(p, hd, 6); p += 6;
    p[0] = 32; p[1] = 32; p[2] = 2; p[3] = 0;
    *(WORD *)(p + 4) = (WORD)hx; *(WORD *)(p + 6) = (WORD)hy;
    *(DWORD *)(p + 8) = bits; *(DWORD *)(p + 12) = 22;
    p += 16;
    BITMAPINFOHEADER bh = { sizeof bh, 32, 64, 1, 1, BI_RGB, 0, 0, 0, 2, 0 };
    memcpy(p, &bh, sizeof bh); p += sizeof bh;
    DWORD pal[2] = { 0, 0xFFFFFF };
    memcpy(p, pal, 8); p += 8;
    for (int y = 0; y < 32; y++)            /* XOR: white square, bottom up */
        *(DWORD *)(p + y * 4) = 31 - y < n ? 0xFF : 0;
    p += 128;
    for (int y = 0; y < 32; y++)            /* AND: transparent but the square */
        *(DWORD *)(p + y * 4) = 31 - y < n ? 0xFFFFFF00 : 0xFFFFFFFF;
    p += 128;
    return (int)(p - o);
}

static BYTE *chunk(BYTE *p, const char *id, const void *data, DWORD n)
{
    memcpy(p, id, 4);
    *(DWORD *)(p + 4) = n;
    memcpy(p + 8, data, n);
    return p + 8 + ((n + 1) & ~1u);
}

static void test_cursors(void)
{
    HCURSOR wait = LoadCursorA(NULL, (LPCSTR)IDC_WAIT), arrow = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
    ICONINFO ii;
    if (!wait || !arrow || wait == arrow || !GetIconInfo(wait, &ii) || ii.fIcon)
        fail(119, "LoadCursor(IDC_WAIT)");
    DeleteObject(ii.hbmColor);
    DeleteObject(ii.hbmMask);
    HCURSOR old = SetCursor(wait);
    if (GetCursor() != wait)
        fail(119, "SetCursor of the animated pointer");
    Sleep(300);
    pump();                                 /* its steps go on: nothing to see from here, nothing must break */
    SetCursor(old);

    /* an .ANI file: 2 frames, 3 steps (rate, seq), written and loaded back */
    static BYTE f[2048], cur[400];
    BYTE *p = f + 12;
    DWORD anih[9] = { 36, 2, 3, 32, 32, 1, 1, 6, 3 };   /* AF_ICON | AF_SEQUENCE */
    DWORD rate[3] = { 6, 12, 6 }, seq[3] = { 0, 1, 0 };
    p = chunk(p, "anih", anih, sizeof anih);
    p = chunk(p, "rate", rate, sizeof rate);
    p = chunk(p, "seq ", seq, sizeof seq);
    BYTE *list = p;
    memcpy(p, "LIST", 4);
    memcpy(p + 8, "fram", 4);
    p += 12;
    int n = make_cur(cur, 3, 4, 4);
    p = chunk(p, "icon", cur, (DWORD)n);
    n = make_cur(cur, 5, 6, 8);
    p = chunk(p, "icon", cur, (DWORD)n);
    *(DWORD *)(list + 4) = (DWORD)(p - list - 8);
    memcpy(f, "RIFF", 4);
    *(DWORD *)(f + 4) = (DWORD)(p - f - 8);
    memcpy(f + 8, "ACON", 4);
    HANDLE h = CreateFileA("C:\\GUITEST.ANI", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    DWORD wr;
    if (h == INVALID_HANDLE_VALUE || !WriteFile(h, f, (DWORD)(p - f), &wr, NULL))
        fail(120, "writing C:\\GUITEST.ANI");
    CloseHandle(h);
    HCURSOR a = LoadCursorFromFileA("C:\\GUITEST.ANI");
    if (!a || !GetIconInfo(a, &ii) || ii.fIcon || ii.xHotspot != 3 || ii.yHotspot != 4)
        fail(120, "LoadCursorFromFile of an .ANI");
    DeleteObject(ii.hbmColor);
    DeleteObject(ii.hbmMask);
    HCURSOR b = LoadImageA(NULL, "C:\\GUITEST.ANI", IMAGE_CURSOR, 0, 0, LR_LOADFROMFILE);
    old = SetCursor(b);
    Sleep(250);
    pump();
    SetCursor(old);
    if (!b || !DestroyCursor(a) || !DestroyCursor(b))
        fail(120, "LoadImage(LR_LOADFROMFILE) of an .ANI");
    DeleteFileA("C:\\GUITEST.ANI");
    /* start feedback: the arrow is the starting pointer until the program
     * (here one that never comes) takes input, at most 5 s */
    HMODULE user = GetModuleHandleA("USER32.DLL");
    void (WINAPI *feedback)(DWORD) = user ? (void *)GetProcAddress(user, "W98RW_StartFeedback") : NULL;
    HCURSOR starting = LoadCursorA(NULL, (LPCSTR)IDC_APPSTARTING);
    if (!feedback || !starting)
        fail(122, "W98RW_StartFeedback, IDC_APPSTARTING");
    old = SetCursor(arrow);
    feedback(0x7FFFFFF0);
    if (GetCursor() != starting)
        fail(122, "start feedback: no starting pointer");
    SetCursor(arrow);
    if (GetCursor() != starting)
        fail(122, "start feedback: SetCursor(arrow) gave the arrow");
    DWORD t0 = GetTickCount();
    while (GetCursor() == starting && GetTickCount() - t0 < 8000) {
        MsgWaitForMultipleObjects(0, NULL, FALSE, 100, QS_ALLINPUT);
        pump();
    }
    if (GetCursor() != arrow)
        fail(122, "start feedback did not end");
    SetCursor(old);
    note("pointers: IDC_WAIT and IDC_APPSTARTING animated, .ANI with rate and seq, start feedback");
}

/* OLE32's DoDragDrop (LoadLibrary: GUITEST links only the three system
 * DLLs) from a source that drops at its third look, on a target window */
static int dt_enter, dt_over, dt_leave, dt_drop, ds_feedback;
static int ds_looks;
static HRESULT STDMETHODCALLTYPE x_qi(void *t, REFIID r, void **o) { *o = t; return S_OK; }
static ULONG STDMETHODCALLTYPE x_ref(void *t) { return 1; }
static HRESULT STDMETHODCALLTYPE ds_query(void *t, BOOL esc, DWORD keys) { return ++ds_looks >= 3 ? DRAGDROP_S_DROP : S_OK; }
static HRESULT STDMETHODCALLTYPE ds_feedback_(void *t, DWORD e) { ds_feedback++; return DRAGDROP_S_USEDEFAULTCURSORS; }
static HRESULT STDMETHODCALLTYPE dt_enter_(void *t, void *d, DWORD k, POINTL p, DWORD *e) { dt_enter++; *e &= DROPEFFECT_COPY; return S_OK; }
static HRESULT STDMETHODCALLTYPE dt_over_(void *t, DWORD k, POINTL p, DWORD *e) { dt_over++; *e &= DROPEFFECT_COPY; return S_OK; }
static HRESULT STDMETHODCALLTYPE dt_leave_(void *t) { dt_leave++; return S_OK; }
static HRESULT STDMETHODCALLTYPE dt_drop_(void *t, void *d, DWORD k, POINTL p, DWORD *e) { dt_drop++; *e &= DROPEFFECT_COPY; return S_OK; }
static void *ds_vt[] = { x_qi, x_ref, x_ref, ds_query, ds_feedback_ };
static void *dt_vt[] = { x_qi, x_ref, x_ref, dt_enter_, dt_over_, dt_leave_, dt_drop_ };
static void *do_vt[12] = { x_qi, x_ref, x_ref };     /* the data: never asked for here */
static void *ds_obj = ds_vt, *dt_obj = dt_vt, *do_obj = do_vt;

static void test_dragdrop(HWND w)
{
    HMODULE ole = LoadLibraryA("OLE32.DLL");
    HRESULT (WINAPI *reg)(HWND, void *) = ole ? (void *)GetProcAddress(ole, "RegisterDragDrop") : NULL;
    HRESULT (WINAPI *revoke)(HWND) = ole ? (void *)GetProcAddress(ole, "RevokeDragDrop") : NULL;
    HRESULT (WINAPI *drag)(void *, void *, DWORD, DWORD *) = ole ? (void *)GetProcAddress(ole, "DoDragDrop") : NULL;
    if (!reg || !revoke || !drag)
        fail(121, "OLE32 drag and drop entry points");
    if (reg(w, &dt_obj) != S_OK || reg(w, &dt_obj) != DRAGDROP_E_ALREADYREGISTERED)
        fail(121, "RegisterDragDrop");
    RECT r;
    GetWindowRect(w, &r);
    POINT was;
    GetCursorPos(&was);
    SetCursorPos((r.left + r.right) / 2, (r.top + r.bottom) / 2);
    DWORD e = 0;
    HRESULT hr = drag(&do_obj, &ds_obj, DROPEFFECT_COPY | DROPEFFECT_MOVE, &e);
    char b[96];
    wsprintfA(b, "DoDragDrop %08x effect %d: enter %d over %d leave %d drop %d feedback %d",
              (unsigned)hr, (int)e, dt_enter, dt_over, dt_leave, dt_drop, ds_feedback);
    if (hr != DRAGDROP_S_DROP || e != DROPEFFECT_COPY || dt_enter != 1 || dt_drop != 1 || dt_leave || !ds_feedback)
        fail(121, b);
    note(b);
    if (revoke(w) != S_OK || revoke(w) != DRAGDROP_E_NOTREGISTERED)
        fail(121, "RevokeDragDrop");
    /* nothing under the pointer: cancelled */
    ds_looks = 0;
    SetCursorPos(1, 1);
    hr = drag(&do_obj, &ds_obj, DROPEFFECT_COPY, &e);
    if (hr != DRAGDROP_S_CANCEL || e != DROPEFFECT_NONE)
        fail(121, "DoDragDrop without a target");
    SetCursorPos(was.x, was.y);
    FreeLibrary(ole);
}

static int cb_saw(int code)
{
    for (int i = 0; i < cb_n; i++)
        if (cb_log[i] == code)
            return 1;
    return 0;
}

/* the three COMBOBOX styles, with the keyboard and a mouse on the list */
/* window properties: more than a handful on one window (Storm's dialogs,
 * Diablo's name box), a removed one is gone, EnumProps sees the rest */
static int props_seen;
static BOOL CALLBACK count_prop(HWND h, LPCSTR name, HANDLE v)
{
    (void)h; (void)name; (void)v;
    props_seen++;
    return TRUE;
}
static void test_props(HWND w)
{
    char name[16] = "GTPROP";
    for (int i = 0; i < 20; i++) {
        name[6] = (char)('A' + i);
        if (!SetPropA(w, name, (HANDLE)(UINT_PTR)(i + 1)))
            fail(123, "SetProp of the 20th property");
    }
    SetPropA(w, "GTPROPC", (HANDLE)33);
    RemovePropA(w, "GTPROPB");
    int ok = GetPropA(w, "GTPROPB") == NULL && GetPropA(w, "GTPROPC") == (HANDLE)33;
    for (int i = 3; i < 20; i++) {
        name[6] = (char)('A' + i);
        ok &= GetPropA(w, name) == (HANDLE)(UINT_PTR)(i + 1);
    }
    props_seen = 0;
    EnumPropsA(w, count_prop);
    for (int i = 0; i < 20; i++) {
        name[6] = (char)('A' + i);
        RemovePropA(w, name);
    }
    if (!ok || props_seen < 19 || GetPropA(w, "GTPROPT"))
        fail(123, "20 window properties: set, get, remove, enumerate");
}

/* GetLastActivePopup: the owned window active last, the owner itself
 * once that one is gone */
static void test_last_popup(void)
{
    HWND top = CreateWindowExA(0, "STATIC", "top", WS_POPUP | WS_VISIBLE, 0, 0, 40, 40, NULL, NULL, NULL, NULL);
    HWND pop = CreateWindowExA(0, "STATIC", "pop", WS_POPUP | WS_VISIBLE, 10, 10, 20, 20, top, NULL, NULL, NULL);
    SetActiveWindow(top);
    int ok = GetLastActivePopup(top) == top;
    SetActiveWindow(pop);
    ok &= GetLastActivePopup(top) == pop && GetLastActivePopup(pop) == pop;
    DestroyWindow(pop);
    ok &= GetLastActivePopup(top) == top;
    DestroyWindow(top);
    if (!ok)
        fail(124, "GetLastActivePopup");
}

/* LockWindowUpdate: one window at a time; the unlock repaints the window
 * and its children, also under a WS_CLIPCHILDREN parent (Half-Life's menu
 * pages) */
static void test_lock_update(void)
{
    HWND p = CreateWindowExA(0, "STATIC", "lock", WS_POPUP | WS_VISIBLE | WS_CLIPCHILDREN, 0, 0, 60, 60, NULL, NULL, NULL, NULL);
    HWND c = CreateWindowExA(0, "STATIC", "", WS_CHILD | WS_VISIBLE, 10, 10, 20, 20, p, NULL, NULL, NULL);
    HWND o = CreateWindowExA(0, "STATIC", "other", WS_POPUP, 0, 0, 10, 10, NULL, NULL, NULL, NULL);
    pump();
    ValidateRect(p, NULL);
    ValidateRect(c, NULL);
    int ok = LockWindowUpdate(p) && !LockWindowUpdate(o);
    InvalidateRect(p, NULL, TRUE);
    RECT r;
    ok &= !GetUpdateRect(c, &r, FALSE);          /* the parent clips its children */
    ok &= LockWindowUpdate(NULL) && GetUpdateRect(c, &r, FALSE) && LockWindowUpdate(o) && LockWindowUpdate(NULL);
    DestroyWindow(o);
    DestroyWindow(p);
    if (!ok)
        fail(127, "LockWindowUpdate");
}

/* Showing a window erases its children at once only if it clips them
 * (WS_CLIPCHILDREN); otherwise they wait for the parent's WM_PAINT. A
 * child that erases with BeginPaint (Half-Life's menu buttons) keeps its
 * WM_PAINT in the second case. */
static int se_erased;
static LRESULT CALLBACK se_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_ERASEBKGND) {
        PAINTSTRUCT ps;
        se_erased++;
        BeginPaint(h, &ps);
        EndPaint(h, &ps);
        return 1;
    }
    return DefWindowProcA(h, m, wp, lp);
}

static void test_show_erase(HINSTANCE inst)
{
    WNDCLASSA wc = { 0, se_proc, 0, 0, inst, NULL, NULL, NULL, NULL, "GTSHOWER" };
    RegisterClassA(&wc);
    int ok = 1;
    for (int clip = 0; clip < 2; clip++) {
        HWND p = CreateWindowExA(0, "STATIC", "show", WS_POPUP | (clip ? WS_CLIPCHILDREN : 0), 0, 0, 60, 60, NULL, NULL, NULL, NULL);
        HWND c = CreateWindowExA(0, "GTSHOWER", "", WS_CHILD | WS_VISIBLE, 10, 10, 20, 20, p, NULL, inst, NULL);
        se_erased = 0;
        ShowWindow(p, SW_SHOWNA);
        RECT r;
        int pending = GetUpdateRect(c, &r, FALSE);
        ok &= clip ? se_erased == 1 && !pending : se_erased == 0 && pending;
        DestroyWindow(p);
    }
    UnregisterClassA("GTSHOWER", inst);
    if (!ok)
        fail(208, "children erased when the parent is shown");
}

/* SysAnimate32 with a run-length encoded clip: frames after the first
 * are decoded as RLE (delta frames over the picture before), and
 * ACS_TRANSPARENT shows the parent's WM_CTLCOLORSTATIC brush where the
 * frame has the colour of the clip's first pixel (Half-Life's menu logo) */
static HBRUSH an_red;
static LRESULT CALLBACK an_parent(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_CTLCOLORSTATIC)
        return (LRESULT)an_red;
    return DefWindowProcA(h, m, wp, lp);
}

static void put32(BYTE *p, DWORD v) { memcpy(p, &v, 4); }
static int avi_chunk(BYTE *p, const char *id, const void *d, DWORD n)
{
    memcpy(p, id, 4);
    put32(p + 4, n);
    memcpy(p + 8, d, n);
    return 8 + (int)n + (int)(n & 1);
}

static void test_animate(HINSTANCE inst)
{
    /* 4x2, bottom up: 0 = black, 1 = blue, 2 = green. Frame 0 all blue,
     * frame 1 one green pixel at (1, bottom), frame 2 two at the top left */
    static const BYTE f0[] = { 4, 1, 0, 0, 4, 1, 0, 1 }, f1[] = { 0, 2, 1, 0, 1, 2, 0, 1 }, f2[] = { 0, 0, 2, 2, 0, 1 };
    struct { BITMAPINFOHEADER h; RGBQUAD c[3]; } fmt = { { sizeof(BITMAPINFOHEADER), 4, 2, 1, 8, BI_RLE8, 0, 0, 0, 3, 0 },
                                                       { { 0, 0, 0, 0 }, { 255, 0, 0, 0 }, { 0, 255, 0, 0 } } };
    BYTE avih[56] = { 0 }, file[512], movi[128], hdrl[256];
    put32(avih, 100000);
    int n = 0, m = 0;
    memcpy(hdrl, "hdrl", 4);
    n = 4 + avi_chunk(hdrl + 4, "avih", avih, sizeof avih);
    BYTE strl[128];
    memcpy(strl, "strl", 4);
    int sn = 4 + avi_chunk(strl + 4, "strf", &fmt, sizeof fmt);
    n += avi_chunk(hdrl + n, "LIST", strl, (DWORD)sn);
    memcpy(movi, "movi", 4);
    m = 4 + avi_chunk(movi + 4, "00db", f0, sizeof f0);
    m += avi_chunk(movi + m, "00dc", f1, sizeof f1);
    m += avi_chunk(movi + m, "00dc", f2, sizeof f2);
    int len = 12;
    memcpy(file, "RIFF", 4);
    memcpy(file + 8, "AVI ", 4);
    len += avi_chunk(file + len, "LIST", hdrl, (DWORD)n);
    len += avi_chunk(file + len, "LIST", movi, (DWORD)m);
    put32(file + 4, (DWORD)len - 8);
    char path[MAX_PATH];
    GetTempPathA(sizeof path - 16, path);
    lstrcatA(path, "GTANIM.AVI");
    HANDLE fh = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    DWORD wr = 0;
    int ok = fh != INVALID_HANDLE_VALUE && WriteFile(fh, file, (DWORD)len, &wr, NULL) && wr == (DWORD)len;
    if (fh != INVALID_HANDLE_VALUE)
        CloseHandle(fh);
    HMODULE cc = LoadLibraryA("COMCTL32.DLL");
    void (WINAPI *init)(void) = cc ? (void (WINAPI *)(void))(void *)GetProcAddress(cc, "InitCommonControls") : NULL;
    if (init)
        init();
    an_red = CreateSolidBrush(RGB(255, 0, 0));
    WNDCLASSA wc = { 0, an_parent, 0, 0, inst, NULL, NULL, NULL, NULL, "GTANPAR" };
    RegisterClassA(&wc);
    HWND p = CreateWindowExA(WS_EX_TOPMOST, "GTANPAR", "", WS_POPUP | WS_VISIBLE, 0, 0, 40, 20, NULL, NULL, inst, NULL);
    for (int tr = 0; ok && tr < 2; tr++) {
        HWND a = CreateWindowExA(0, ANIMATE_CLASSA, "", WS_CHILD | WS_VISIBLE | (tr ? ACS_TRANSPARENT : 0), 0, 0, 4, 2, p, NULL, inst, NULL);
        ok &= a && SendMessageA(a, ACM_OPENA, 0, (LPARAM)path) && SendMessageA(a, ACM_PLAY, 1, MAKELONG(2, 2));
        SendMessageA(a, ACM_STOP, 0, 0);
        InvalidateRect(a, NULL, FALSE);
        UpdateWindow(a);
        HDC dc = GetDC(a);
        COLORREF top0 = GetPixel(dc, 0, 0), top2 = GetPixel(dc, 2, 0), bot0 = GetPixel(dc, 0, 1), bot1 = GetPixel(dc, 1, 1);
        ReleaseDC(a, dc);
        COLORREF blue = tr ? RGB(255, 0, 0) : RGB(0, 0, 255);
        ok &= top0 == RGB(0, 255, 0) && bot1 == RGB(0, 255, 0) && top2 == blue && bot0 == blue;
        DestroyWindow(a);
    }
    DestroyWindow(p);
    UnregisterClassA("GTANPAR", inst);
    DeleteObject(an_red);
    DeleteFileA(path);
    if (!ok)
        fail(209, "SysAnimate32: RLE frames after the first, ACS_TRANSPARENT");
}

/* CreateHalftonePalette: 256 colours, the default palette's 20 static ones
 * at both ends, black and white among them */
static void test_halftone(void)
{
    HPALETTE p = CreateHalftonePalette(NULL);
    PALETTEENTRY e[256], st[20];
    int ok = p && GetPaletteEntries(p, 0, 256, e) == 256 &&
             GetPaletteEntries(GetStockObject(DEFAULT_PALETTE), 0, 20, st) == 20;
#define SAMEPE(a, b) ((a).peRed == (b).peRed && (a).peGreen == (b).peGreen && (a).peBlue == (b).peBlue)
    for (int i = 0; ok && i < 10; i++)
        ok = SAMEPE(e[i], st[i]) && SAMEPE(e[246 + i], st[10 + i]);
    ok = ok && GetNearestPaletteIndex(p, RGB(0, 0, 0)) == 0 && e[255].peRed == 255 && e[255].peBlue == 255 &&
         e[GetNearestPaletteIndex(p, RGB(51, 102, 153))].peRed == 51 &&
         e[GetNearestPaletteIndex(p, RGB(51, 102, 153))].peBlue == 153;
    DeleteObject(p);
    if (!ok)
        fail(125, "CreateHalftonePalette");
}

/* MPR.DLL without a network: a local drive is not a connection, the rest
 * has no network */
static void test_mpr(void)
{
    HMODULE m = LoadLibraryA("MPR.DLL");
    DWORD (WINAPI *conn)(LPCSTR, LPSTR, LPDWORD) =
        m ? (DWORD (WINAPI *)(LPCSTR, LPSTR, LPDWORD))(void *)GetProcAddress(m, "WNetGetConnectionA") : NULL;
    DWORD (WINAPI *open)(DWORD, DWORD, DWORD, LPVOID, LPHANDLE) =
        m ? (DWORD (WINAPI *)(DWORD, DWORD, DWORD, LPVOID, LPHANDLE))(void *)GetProcAddress(m, "WNetOpenEnumA") : NULL;
    char b[64];
    DWORD n = sizeof b;
    HANDLE h = (HANDLE)1;
    if (!conn || !open || conn("C:", b, &n) != ERROR_NOT_CONNECTED || conn("\\\\srv\\x", b, &n) != ERROR_NO_NETWORK ||
        open(RESOURCE_GLOBALNET, RESOURCETYPE_ANY, 0, NULL, &h) != ERROR_NO_NETWORK || h)
        fail(126, "MPR.DLL WNetGetConnection, WNetOpenEnum");
}

/* what Windows 98 has and win98rw lacked until the stub sweep: the
 * clipboard's text formats made from each other, delayed rendering
 * aside; wsprintfW; character sets; LZ32 and CTL3D32 */
static void test_win98_extras(HWND w)
{
    if (!OpenClipboard(w) || !EmptyClipboard())
        fail(127, "OpenClipboard/EmptyClipboard");
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, 16);
    char *p = GlobalLock(g);
    lstrcpyA(p, "Clip text");
    GlobalUnlock(g);
    DWORD seq = GetClipboardSequenceNumber();
    if (!SetClipboardData(CF_TEXT, g) || !CloseClipboard() || GetClipboardSequenceNumber() == seq)
        fail(127, "SetClipboardData(CF_TEXT)");
    if (!IsClipboardFormatAvailable(CF_TEXT) || !IsClipboardFormatAvailable(CF_OEMTEXT) ||
        !IsClipboardFormatAvailable(CF_UNICODETEXT))
        fail(128, "CF_TEXT on the clipboard offers CF_OEMTEXT and CF_UNICODETEXT too");
    if (GetClipboardData(CF_TEXT))
        fail(128, "GetClipboardData without OpenClipboard fails");
    UINT pri[2] = { CF_BITMAP, CF_UNICODETEXT };
    if (GetPriorityClipboardFormat(pri, 2) != (int)CF_UNICODETEXT)
        fail(128, "GetPriorityClipboardFormat");
    OpenClipboard(w);
    HANDLE u = GetClipboardData(CF_UNICODETEXT), o = GetClipboardData(CF_OEMTEXT);
    WCHAR *wp = u ? GlobalLock(u) : NULL;
    char *op = o ? GlobalLock(o) : NULL;
    if (!wp || wp[0] != 'C' || wp[8] != 't' || wp[9] || !op || !same(op, "Clip text"))
        fail(128, "CF_UNICODETEXT and CF_OEMTEXT made from CF_TEXT");
    if (u) GlobalUnlock(u);
    if (o) GlobalUnlock(o);
    if (GetClipboardOwner() != w)
        fail(128, "GetClipboardOwner");
    UINT rf = RegisterClipboardFormatA("W98RW Test Format");
    char nm[32];
    if (rf < 0xC000 || GetClipboardFormatNameA(rf, nm, sizeof nm) != 17 || !same(nm, "W98RW Test Format"))
        fail(128, "GetClipboardFormatName of a registered format");
    EmptyClipboard();
    CloseClipboard();
    /* wsprintfW */
    WCHAR wb[32];
    if (wsprintfW(wb, L"%d-%s-%04X", -12, L"ab", 0xBEEF) != 11 || wb[0] != '-' || wb[4] != 'a' || wb[7] != 'B' || wb[11])
        fail(129, "wsprintfW");
    /* character sets */
    CHARSETINFO ci;
    if (!TranslateCharsetInfo((DWORD *)(UINT_PTR)RUSSIAN_CHARSET, &ci, TCI_SRCCHARSET) || ci.ciACP != 1251 ||
        !TranslateCharsetInfo((DWORD *)(UINT_PTR)1252, &ci, TCI_SRCCODEPAGE) || ci.ciCharset != ANSI_CHARSET)
        fail(130, "TranslateCharsetInfo");
    /* LZ32 reads an unpacked file as it is; CTL3D32 leaves the look to
     * the system */
    HMODULE lz = LoadLibraryA("LZ32.DLL"), c3 = LoadLibraryA("CTL3D32.DLL");
    INT (WINAPI *lzopen)(LPSTR, LPOFSTRUCT, WORD) = lz ? (void *)GetProcAddress(lz, "LZOpenFileA") : NULL;
    INT (WINAPI *lzread)(INT, LPSTR, INT) = lz ? (void *)GetProcAddress(lz, "LZRead") : NULL;
    void (WINAPI *lzclose)(INT) = lz ? (void *)GetProcAddress(lz, "LZClose") : NULL;
    BOOL (WINAPI *reg3d)(HINSTANCE) = c3 ? (void *)GetProcAddress(c3, "Ctl3dRegister") : NULL;
    char me[MAX_PATH], hd[2];
    OFSTRUCT of;
    GetModuleFileNameA(NULL, me, sizeof me);
    INT h = lzopen ? lzopen(me, &of, OF_READ) : -1;
    if (h < 0 || lzread(h, hd, 2) != 2 || hd[0] != 'M' || hd[1] != 'Z')
        fail(131, "LZ32.DLL LZOpenFile/LZRead of an unpacked file");
    lzclose(h);
    if (!reg3d || !reg3d(GetModuleHandleA(NULL)))
        fail(131, "CTL3D32.DLL Ctl3dRegister");
    FreeLibrary(lz);
    FreeLibrary(c3);
}

/* Compare every pixel against the direct division, including clipped edges
 * and pixels skipped because the source lies outside the bitmap. */
static void test_stretch_blt(void)
{
    static const struct blt_case { int dx, dy, dw, dh, sx, sy, sw, sh, flipx, flipy; } cases[] = {
        { 4, 4, 12, 12, 0, 0, 7, 5, 0, 0 },     /* overlapping, walk backwards */
        { 0, 0, 5, 4, 6, 7, 10, 9, 0, 0 },      /* shrink from a clipped origin */
        { 0, 0, 9, 7, 9, 8, 7, 8, 1, 0 },
        { 6, 7, 9, 9, 0, 0, 6, 5, 0, 1 },
        { 0, 0, 7, 5, 8, 6, 8, 10, 1, 1 },
        { 0, 0, 9, 7, -2, 8, 7, 5, 0, 0 },
        { 0, 0, 10, 7, 0, 9, 10, 5, 0, 0 },
        { 3, 3, 10, 10, 0, 0, 10, 10, 0, 0 },   /* unscaled overlapping rows */
        { 0, 0, 10, 5, -2, 11, 10, 5, 0, 1 },   /* flipped rows clipped on the left */
        { 0, 0, 10, 5, 9, -2, 10, 5, 0, 0 },    /* clipped on the right and top */
    };
    BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), 16, -16, 1, 32, BI_RGB, 0, 0, 0, 0, 0 }, { { 0 } } };
    DWORD *bits;
    HDC dc = CreateCompatibleDC(NULL);
    HBITMAP bm = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
    HGDIOBJ old = SelectObject(dc, bm);
    if (!dc || !bm || !old || IntersectClipRect(dc, 1, 1, 15, 15) == ERROR)
        fail(158, "StretchBlt setup");
    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        const struct blt_case *c = &cases[i];
        for (int p = 0; p < 256; p++)
            bits[p] = p;
        if (!StretchBlt(dc, c->dx, c->dy + (c->flipy ? c->dh : 0), c->dw, c->flipy ? -c->dh : c->dh,
                        dc, c->sx + (c->flipx ? c->sw : 0), c->sy, c->flipx ? -c->sw : c->sw, c->sh, SRCCOPY))
            fail(158, "StretchBlt");
        for (int p = 0; p < 256; p++) {
            int x = p % 16, y = p / 16, u = x - c->dx, v = y - c->dy;
            DWORD want = p;
            if (x >= 1 && x < 15 && y >= 1 && y < 15 && u >= 0 && u < c->dw && v >= 0 && v < c->dh) {
                int sx = c->sx + (c->flipx ? c->dw - 1 - u : u) * c->sw / c->dw;
                int sy = c->sy + (c->flipy ? c->dh - 1 - v : v) * c->sh / c->dh;
                if (sx >= 0 && sx < 16 && sy >= 0 && sy < 16)
                    want = sy * 16 + sx;
            }
            if (bits[p] != want) {
                char msg[64];
                wsprintfA(msg, "StretchBlt case %u at %d,%d: %x, want %x", i, x, y, bits[p], want);
                fail(158, msg);
            }
        }
    }
    /* Only 14 pixels are visible, but the first offset times the source
     * width exceeds 32 bits. At x=1 the source position is exactly 1/2. */
    for (int x = 0; x < 16; x++)
        bits[x] = x;
    if (!StretchBlt(dc, -131072, 1, 131088, 1, dc, -65536, 0, 65544, 1, SRCCOPY))
        fail(158, "StretchBlt with large clipped offset");
    for (int x = 1; x < 15; x++)
        if (bits[16 + x] != (DWORD)(x / 2))
            fail(158, "StretchBlt clipped starting pixel or remainder");
    SelectObject(dc, old);
    DeleteObject(bm);
    DeleteDC(dc);
}

/* GDI that was missing or faked until the stub sweep: mapping modes,
 * arcs, paths, polygon fill modes, flood fill, Bezier curves */
static void test_gdi_curves(void)
{
    HDC sc = GetDC(NULL), m = CreateCompatibleDC(sc);
    HBITMAP bm = CreateCompatibleBitmap(sc, 100, 100);
    ReleaseDC(NULL, sc);
    HGDIOBJ ob = SelectObject(m, bm);
    const COLORREF W = RGB(255, 255, 255), K = 0, R = RGB(255, 0, 0);
#define CLEAR() PatBlt(m, 0, 0, 100, 100, WHITENESS)
    /* anisotropic: 10 logical units are 20 pixels */
    CLEAR();
    SetMapMode(m, MM_ANISOTROPIC);
    SetWindowExtEx(m, 10, 10, NULL);
    SetViewportExtEx(m, 20, 20, NULL);
    POINT pt = { 5, 5 };
    LPtoDP(m, &pt, 1);
    if (pt.x != 10 || pt.y != 10)
        fail(132, "LPtoDP with window 10x10 and viewport 20x20");
    PatBlt(m, 0, 0, 5, 5, BLACKNESS);
    /* Both products exceed 32 bits. Ties round away from zero. */
    SetWindowExtEx(m, 131072, -131072, NULL);
    SetViewportExtEx(m, -65536, -65536, NULL);
    pt.x = pt.y = 131073;
    if (!LPtoDP(m, &pt, 1) || pt.x != -65537 || pt.y != 65537)
        fail(132, "LPtoDP with large signed extents");
    SetMapMode(m, MM_TEXT);
    check_pixel(132, m, 9, 9, K, "PatBlt scaled by the mapping mode");
    check_pixel(132, m, 10, 10, W, "PatBlt scaled by the mapping mode");
    /* isotropic: the viewport shrinks to keep units square */
    SIZE ve;
    SetMapMode(m, MM_ISOTROPIC);
    SetWindowExtEx(m, 100, 100, NULL);
    SetViewportExtEx(m, 50, 200, NULL);
    GetViewportExtEx(m, &ve);
    if (ve.cx != 50 || ve.cy != 50)
        fail(132, "MM_ISOTROPIC keeps logical units square");
    /* metric: y grows upwards */
    SetMapMode(m, MM_LOMETRIC);
    pt.x = 0; pt.y = 10;
    DPtoLP(m, &pt, 1);
    if (pt.y >= 0)
        fail(132, "MM_LOMETRIC: y grows upwards");
    SetMapMode(m, MM_TEXT);
    /* a pie: the top right quarter, counterclockwise from 3 o'clock */
    CLEAR();
    HGDIOBJ obr = SelectObject(m, GetStockObject(BLACK_BRUSH));
    Pie(m, 10, 10, 90, 90, 90, 50, 50, 10);
    check_pixel(133, m, 70, 30, K, "Pie fills its sector");
    check_pixel(133, m, 30, 70, W, "Pie leaves the rest");
    /* a path of two rectangles, the inner one a hole when ALTERNATE */
    CLEAR();
    BeginPath(m);
    Rectangle(m, 10, 10, 40, 40);
    Rectangle(m, 20, 20, 30, 30);
    EndPath(m);
    SetPolyFillMode(m, ALTERNATE);
    if (!FillPath(m))
        fail(134, "BeginPath/EndPath/FillPath");
    check_pixel(134, m, 12, 12, K, "FillPath");
    check_pixel(134, m, 25, 25, W, "FillPath in ALTERNATE mode leaves the hole");
    BeginPath(m);
    MoveToEx(m, 1, 2, NULL);
    LineTo(m, 3, 4);
    EndPath(m);
    POINT pp[4];
    BYTE tt[4];
    if (GetPath(m, NULL, NULL, 0) != 2 || GetPath(m, pp, tt, 4) != 2 || tt[0] != PT_MOVETO || tt[1] != PT_LINETO ||
        pp[1].x != 3 || pp[1].y != 4)
        fail(134, "GetPath");
    AbortPath(m);
    /* WINDING fills both nested squares drawn the same way round */
    CLEAR();
    POINT sq[8] = { { 10, 10 }, { 40, 10 }, { 40, 40 }, { 10, 40 }, { 20, 20 }, { 30, 20 }, { 30, 30 }, { 20, 30 } };
    INT cnt[2] = { 4, 4 };
    SelectObject(m, GetStockObject(NULL_PEN));
    SetPolyFillMode(m, WINDING);
    PolyPolygon(m, sq, cnt, 2);
    check_pixel(135, m, 25, 25, K, "PolyPolygon in WINDING mode");
    SetPolyFillMode(m, ALTERNATE);
    CLEAR();
    PolyPolygon(m, sq, cnt, 2);
    check_pixel(135, m, 25, 25, W, "PolyPolygon in ALTERNATE mode");
    check_pixel(135, m, 15, 15, K, "PolyPolygon in ALTERNATE mode");
    SelectObject(m, GetStockObject(BLACK_PEN));
    /* flood fill inside a frame */
    CLEAR();
    SelectObject(m, GetStockObject(NULL_BRUSH));
    Rectangle(m, 10, 10, 50, 50);
    HBRUSH red = CreateSolidBrush(R);
    SelectObject(m, red);
    if (!FloodFill(m, 30, 30, K))
        fail(136, "FloodFill");
    check_pixel(136, m, 30, 30, R, "FloodFill inside the frame");
    check_pixel(136, m, 11, 11, R, "FloodFill to the frame");
    check_pixel(136, m, 10, 10, K, "FloodFill keeps the frame");
    check_pixel(136, m, 60, 60, W, "FloodFill stays inside");
    /* a straight Bezier */
    CLEAR();
    POINT bz[4] = { { 0, 50 }, { 33, 50 }, { 66, 50 }, { 99, 50 } };
    PolyBezier(m, bz, 4);
    check_pixel(137, m, 50, 50, K, "PolyBezier");
    SelectObject(m, obr);
    DeleteObject(red);
    SelectObject(m, ob);
    DeleteObject(bm);
    DeleteDC(m);
#undef CLEAR
}

static int CALLBACK count_emr(HDC dc, HANDLETABLE *ht, const ENHMETARECORD *r, int nobj, LPARAM lp)
{
    (*(int *)lp)++;
    return PlayEnhMetaFileRecord(dc, ht, r, (UINT)nobj);
}

/* metafiles (recorded and played back), WidenPath, AngleArc and
 * SetTextJustification: stubs before the stub sweep */
static void test_gdi_metafiles(void)
{
    HDC sc = GetDC(NULL), m = CreateCompatibleDC(sc);
    HBITMAP bm = CreateCompatibleBitmap(sc, 100, 100);
    ReleaseDC(NULL, sc);
    HGDIOBJ ob = SelectObject(m, bm);
    const COLORREF W = RGB(255, 255, 255), K = 0, R = RGB(255, 0, 0);
#define CLEAR() PatBlt(m, 0, 0, 100, 100, WHITENESS)
    /* an enhanced metafile: a black square and a red line */
    HDC e = CreateEnhMetaFileA(NULL, NULL, NULL, "GUITEST\0square\0");
    if (!e || GetObjectType(e) != OBJ_ENHMETADC || GetDeviceCaps(e, TECHNOLOGY) != DT_METAFILE)
        fail(138, "CreateEnhMetaFileA");
    HPEN rp = CreatePen(PS_SOLID, 1, R);
    SelectObject(e, GetStockObject(BLACK_BRUSH));
    Rectangle(e, 10, 10, 40, 40);
    SelectObject(e, rp);
    MoveToEx(e, 10, 60, NULL);
    LineTo(e, 90, 60);
    HDC src = CreateCompatibleDC(m);
    HBITMAP sb = CreateCompatibleBitmap(m, 10, 10);
    HGDIOBJ osb = SelectObject(src, sb);
    HBRUSH rb = CreateSolidBrush(R);
    RECT sr = { 0, 0, 10, 10 };
    FillRect(src, &sr, rb);
    BitBlt(e, 60, 10, 10, 10, src, 0, 0, SRCCOPY);
    SelectObject(src, osb);
    DeleteObject(sb);
    DeleteDC(src);
    DeleteObject(rb);
    SetBkMode(e, TRANSPARENT);
    TextOutA(e, 10, 70, "Hi", 2);
    HENHMETAFILE emf = CloseEnhMetaFile(e);
    ENHMETAHEADER eh;
    if (!emf || GetObjectType(emf) != OBJ_ENHMETAFILE || GetEnhMetaFileHeader(emf, sizeof eh, &eh) != sizeof eh ||
        eh.iType != EMR_HEADER || eh.dSignature != ENHMETA_SIGNATURE || eh.nRecords < 6 ||
        eh.rclBounds.left != 10 || eh.rclBounds.top != 10 || eh.rclBounds.right < 89 || eh.rclBounds.bottom < 75)
        fail(138, "CloseEnhMetaFile and its header");
    CLEAR();
    RECT to = { eh.rclBounds.left, eh.rclBounds.top, eh.rclBounds.right + 1, eh.rclBounds.bottom + 1 };
    if (!PlayEnhMetaFile(m, emf, &to))
        fail(138, "PlayEnhMetaFile");
    check_pixel(138, m, 25, 25, K, "PlayEnhMetaFile: the square");
    /* the frame is kept in .01 mm: a pixel either way is as Windows does */
    if (GetPixel(m, 50, 59) != R && GetPixel(m, 50, 60) != R && GetPixel(m, 50, 61) != R)
        fail(138, "PlayEnhMetaFile: the line");
    check_pixel(138, m, 65, 15, R, "PlayEnhMetaFile: the bitmap");
    check_pixel(138, m, 50, 30, W, "PlayEnhMetaFile: nothing else");
    int ink = 0;
    for (int y = 70; y < 90; y++)
        for (int x = 10; x < 30; x++)
            ink += GetPixel(m, x, y) == K;
    if (!ink)
        fail(138, "PlayEnhMetaFile: the text");
    /* its bits, a copy from them, the description, the records */
    UINT n = GetEnhMetaFileBits(emf, 0, NULL);
    BYTE *bits = HeapAlloc(GetProcessHeap(), 0, n);
    char desc[32];
    HENHMETAFILE copy = bits && GetEnhMetaFileBits(emf, n, bits) == n ? SetEnhMetaFileBits(n, bits) : NULL;
    if (!copy || n != eh.nBytes || GetEnhMetaFileDescriptionA(copy, sizeof desc, desc) != 16 || !same(desc, "GUITEST"))
        fail(139, "GetEnhMetaFileBits / SetEnhMetaFileBits / description");
    int recs = 0;
    CLEAR();
    if (!EnumEnhMetaFile(m, copy, count_emr, &recs, &to) || recs != (int)eh.nRecords)
        fail(139, "EnumEnhMetaFile visits every record");
    check_pixel(139, m, 25, 25, K, "EnumEnhMetaFile plays the records");
    DeleteEnhMetaFile(copy);
    HeapFree(GetProcessHeap(), 0, bits);
    /* a Windows metafile, played with the target's own mapping */
    HDC w = CreateMetaFileA(NULL);
    SelectObject(w, GetStockObject(BLACK_BRUSH));
    Rectangle(w, 10, 10, 40, 40);
    HMETAFILE wmf = CloseMetaFile(w);
    if (!w || !wmf || GetObjectType(wmf) != OBJ_METAFILE || GetMetaFileBitsEx(wmf, 0, NULL) <= 18)
        fail(140, "CreateMetaFile / CloseMetaFile");
    CLEAR();
    if (!PlayMetaFile(m, wmf))
        fail(140, "PlayMetaFile");
    check_pixel(140, m, 25, 25, K, "PlayMetaFile: the square");
    check_pixel(140, m, 5, 5, W, "PlayMetaFile: nothing else");
    DeleteMetaFile(wmf);
    /* an EMF as a WMF and back */
    METAFILEPICT mp = { MM_ANISOTROPIC, eh.rclFrame.right - eh.rclFrame.left, eh.rclFrame.bottom - eh.rclFrame.top, NULL };
    UINT wn = GetWinMetaFileBits(emf, 0, NULL, MM_ANISOTROPIC, m);
    BYTE *wb = wn ? HeapAlloc(GetProcessHeap(), 0, wn) : NULL;
    HENHMETAFILE back = wb && GetWinMetaFileBits(emf, wn, wb, MM_ANISOTROPIC, m) == wn ? SetWinMetaFileBits(wn, wb, m, &mp) : NULL;
    CLEAR();
    if (!back || !PlayEnhMetaFile(m, back, &to))
        fail(141, "GetWinMetaFileBits / SetWinMetaFileBits");
    check_pixel(141, m, 25, 25, K, "an EMF through a WMF: the square");
    DeleteEnhMetaFile(back);
    HeapFree(GetProcessHeap(), 0, wb);
    DeleteEnhMetaFile(emf);
    SelectObject(m, GetStockObject(BLACK_PEN));
    DeleteObject(rp);
    /* WidenPath: a line 10 wide becomes an area */
    CLEAR();
    HPEN wide = CreatePen(PS_SOLID, 10, K);
    HGDIOBJ op = SelectObject(m, wide);
    HGDIOBJ obr = SelectObject(m, GetStockObject(BLACK_BRUSH));
    BeginPath(m);
    MoveToEx(m, 20, 50, NULL);
    LineTo(m, 80, 50);
    EndPath(m);
    if (!WidenPath(m) || !FillPath(m))
        fail(142, "WidenPath");
    check_pixel(142, m, 50, 53, K, "WidenPath: the area of the pen");
    check_pixel(142, m, 50, 60, W, "WidenPath: no wider than the pen");
    SelectObject(m, op);
    SelectObject(m, obr);
    DeleteObject(wide);
    /* AngleArc ends a quarter turn on */
    POINT cp;
    MoveToEx(m, 50, 50, NULL);
    if (!AngleArc(m, 50, 50, 20, 0.0f, 90.0f) || !GetCurrentPositionEx(m, &cp) || cp.x < 49 || cp.x > 51 ||
        cp.y < 29 || cp.y > 31)
        fail(143, "AngleArc");
    /* SetTextJustification widens the spaces */
    SIZE s0, s1;
    GetTextExtentPoint32A(m, "a b c", 5, &s0);
    SetTextJustification(m, 9, 2);
    GetTextExtentPoint32A(m, "a b c", 5, &s1);
    SetTextJustification(m, 0, 0);
    if (s1.cx != s0.cx + 9)
        fail(144, "SetTextJustification");
    /* scan line calls answer with the lines there were */
    struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } dbi = { 0 };
    dbi.h.biSize = sizeof dbi.h;
    dbi.h.biWidth = 8;
    dbi.h.biHeight = 8;
    dbi.h.biPlanes = 1;
    dbi.h.biBitCount = 32;
    static DWORD px[8 * 8];
    HBITMAP small = CreateCompatibleBitmap(m, 8, 4);
    if (SetDIBits(m, small, 6, 10, px, (BITMAPINFO *)&dbi, DIB_RGB_COLORS) != 2 ||
        GetDIBits(m, small, 0, 8, px, (BITMAPINFO *)&dbi, DIB_RGB_COLORS) != 4 ||
        SetDIBitsToDevice(m, 0, 0, 8, 8, 0, 0, 0, 20, px, (BITMAPINFO *)&dbi, DIB_RGB_COLORS) != 8)
        fail(148, "SetDIBits / GetDIBits / SetDIBitsToDevice answer with the scan lines done");
    DeleteObject(small);
    SelectObject(m, ob);
    DeleteObject(bm);
    DeleteDC(m);
#undef CLEAR
}

static void test_combo(HWND w, HINSTANCE inst)
{
    char tx[32];
    HWND cl = CreateWindowExA(0, "ComboBox", NULL, WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | CBS_SORT | WS_VSCROLL,
                              270, 10, 100, 120, w, (HMENU)13, inst, NULL);
    RECT wr;
    GetWindowRect(cl, &wr);
    SendMessageA(cl, CB_ADDSTRING, 0, (LPARAM)"pear");
    SendMessageA(cl, CB_ADDSTRING, 0, (LPARAM)"apple");
    SendMessageA(cl, CB_ADDSTRING, 0, (LPARAM)"plum");
    SendMessageA(cl, CB_GETLBTEXT, 0, (LPARAM)tx);
    if (!cl || SendMessageA(cl, CB_GETCOUNT, 0, 0) != 3 || !same(tx, "apple") || wr.bottom - wr.top > 40 ||
        SendMessageA(cl, CB_GETCURSEL, 0, 0) != CB_ERR)
        fail(75, "COMBOBOX (CBS_DROPDOWNLIST) items");
    SendMessageA(cl, CB_SETCURSEL, 1, 0);
    if (GetWindowTextA(cl, tx, sizeof tx) != 4 || !same(tx, "pear"))
        fail(75, "COMBOBOX selection text");
    SetFocus(cl);
    cb_n = 0;
    SendMessageA(cl, WM_KEYDOWN, VK_DOWN, 0);
    int down = (int)SendMessageA(cl, CB_GETCURSEL, 0, 0);
    SendMessageA(cl, WM_CHAR, 'a', 0);
    if (down != 2 || !cb_saw(CBN_SELCHANGE) || SendMessageA(cl, CB_GETCURSEL, 0, 0) != 0)
        fail(76, "COMBOBOX keyboard");

    /* the button press drops the list, the release on an item takes it */
    cb_n = 0;
    POINT f = { (wr.right - wr.left) / 2, (wr.bottom - wr.top) / 2 };
    SendMessageA(cl, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(f.x, f.y));
    SendMessageA(cl, WM_LBUTTONUP, 0, MAKELPARAM(f.x, f.y));
    RECT dr;
    SendMessageA(cl, CB_GETDROPPEDCONTROLRECT, 0, (LPARAM)&dr);
    if (!SendMessageA(cl, CB_GETDROPPEDSTATE, 0, 0) || !cb_saw(CBN_DROPDOWN) || GetCapture() != cl)
        fail(77, "COMBOBOX drop-down");
    int ih = (int)SendMessageA(cl, CB_GETITEMHEIGHT, 0, 0);
    POINT it = { wr.left + 10, wr.bottom + 1 + ih + ih / 2 };     /* item 1 on the screen */
    ScreenToClient(cl, &it);
    SendMessageA(cl, WM_MOUSEMOVE, 0, MAKELPARAM(it.x, it.y));
    SendMessageA(cl, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(it.x, it.y));
    SendMessageA(cl, WM_LBUTTONUP, 0, MAKELPARAM(it.x, it.y));
    if (SendMessageA(cl, CB_GETDROPPEDSTATE, 0, 0) || SendMessageA(cl, CB_GETCURSEL, 0, 0) != 1 ||
        !cb_saw(CBN_SELENDOK) || !cb_saw(CBN_SELCHANGE) || cb_log[cb_n - 1] != CBN_CLOSEUP || GetCapture() == cl)
        fail(77, "COMBOBOX choosing from the list");
    cb_n = 0;
    SendMessageA(cl, CB_SHOWDROPDOWN, TRUE, 0);
    SendMessageA(cl, WM_KEYDOWN, VK_DOWN, 0);
    int moved = (int)SendMessageA(cl, CB_GETCURSEL, 0, 0);
    SendMessageA(cl, WM_KEYDOWN, VK_ESCAPE, 0);
    if (moved != 2 || SendMessageA(cl, CB_GETDROPPEDSTATE, 0, 0) || SendMessageA(cl, CB_GETCURSEL, 0, 0) != 1 ||
        !cb_saw(CBN_SELENDCANCEL) || cb_saw(CBN_SELCHANGE))
        fail(78, "COMBOBOX cancelled with Esc");
    pump();

    /* CBS_DROPDOWN: an EDIT that the arrows fill from the list */
    HWND cd = CreateWindowExA(0, "ComboBox", "start", WS_CHILD | WS_VISIBLE | CBS_DROPDOWN | CBS_AUTOHSCROLL,
                              270, 40, 100, 100, w, (HMENU)14, inst, NULL);
    HWND ed = GetWindow(cd, GW_CHILD);
    SendMessageA(cd, CB_ADDSTRING, 0, (LPARAM)"one");
    SendMessageA(cd, CB_ADDSTRING, 0, (LPARAM)"two");
    GetWindowTextA(cd, tx, sizeof tx);
    if (!ed || !same(tx, "start"))
        fail(79, "COMBOBOX (CBS_DROPDOWN) text");
    SendMessageA(cd, CB_SETCURSEL, 1, 0);
    GetWindowTextA(ed, tx, sizeof tx);
    if (!same(tx, "two"))
        fail(79, "COMBOBOX edit follows the selection");
    SetFocus(cd);
    cb_n = 0;
    SendMessageA(ed, WM_KEYDOWN, VK_UP, 0);
    GetWindowTextA(cd, tx, sizeof tx);
    int up = (int)SendMessageA(cd, CB_GETCURSEL, 0, 0);
    SendMessageA(ed, WM_KEYDOWN, VK_END, 0);
    SendMessageA(ed, WM_CHAR, 's', 0);
    char t2[32];
    GetWindowTextA(cd, t2, sizeof t2);
    if (GetFocus() != ed || up != 0 || !same(tx, "one") || !cb_saw(CBN_SELCHANGE) || !cb_saw(CBN_EDITCHANGE) ||
        !same(t2, "ones")) {
        char b[96];
        wsprintfA(b, "COMBOBOX edit and arrows: focus %d up %d '%s' '%s' sel %d edit %d", GetFocus() == ed, up, tx, t2,
                  cb_saw(CBN_SELCHANGE), cb_saw(CBN_EDITCHANGE));
        fail(80, b);
    }

    /* CBS_SIMPLE: the list is always there */
    HWND cs = CreateWindowExA(0, "ComboBox", NULL, WS_CHILD | WS_VISIBLE | CBS_SIMPLE,
                              380, 10, 100, 100, w, (HMENU)15, inst, NULL);
    SendMessageA(cs, CB_ADDSTRING, 0, (LPARAM)"alpha");
    SendMessageA(cs, CB_ADDSTRING, 0, (LPARAM)"beta");
    GetWindowRect(cs, &wr);
    int sel = (int)SendMessageA(cs, CB_SELECTSTRING, (WPARAM)-1, (LPARAM)"b");
    GetWindowTextA(cs, tx, sizeof tx);
    SendMessageA(cs, CB_SHOWDROPDOWN, TRUE, 0);
    if (sel != 1 || !same(tx, "beta") || wr.bottom - wr.top != 100 || SendMessageA(cs, CB_GETDROPPEDSTATE, 0, 0))
        fail(81, "COMBOBOX (CBS_SIMPLE)");
    pump();
    DestroyWindow(cl);
    DestroyWindow(cd);
    DestroyWindow(cs);
    if (IsWindow(ed))
        fail(81, "COMBOBOX destroyed with its parts");
}

/* A launcher closes its splash before opening the main window. The
 * taskbar is visible but was deliberately shown without activation. */
static void test_splash(HINSTANCE inst)
{
    HWND bar = CreateWindowExA(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, "STATIC", "Bar",
                               WS_POPUP, 0, 0, 80, 16, NULL, NULL, inst, NULL);
    if (!bar)
        fail(149, "create tool window");
    ShowWindow(bar, SW_SHOWNA);
    HWND splash = CreateWindowExA(0, "STATIC", "Splash", WS_POPUP | WS_VISIBLE,
                                  10, 20, 80, 40, NULL, NULL, inst, NULL);
    if (!splash || GetForegroundWindow() != splash)
        fail(150, "splash did not activate");
    if (!DestroyWindow(splash) || GetForegroundWindow() == bar)
        fail(151, "closing splash activated the tool window");
    DestroyWindow(bar);
}

/* Win98 SE DIB words for a solid RGB(133,134,135) brush. Inspect
 * the storage directly so these tests do not depend on GetPixel. */
static void test_brush16(HDC dc, WORD *bits, int rgb565, BITMAPINFO *bi)
{
    static const WORD tile[2][16] = {
        { 0x4210, 0x3DF0, 0x4210, 0x3DEF, 0x4210, 0x4210, 0x3E10, 0x4210,
          0x4210, 0x3DEF, 0x4210, 0x3DF0, 0x3E10, 0x4210, 0x4210, 0x4210 },
        { 0x8430, 0x7C10, 0x8430, 0x7C0F, 0x8410, 0x8430, 0x7C10, 0x8430,
          0x8430, 0x7C0F, 0x8430, 0x7C10, 0x7C10, 0x8430, 0x8410, 0x8430 }
    };
    const WORD *want = tile[rgb565];
    RECT r = { 0, 0, 4, 4 };
    HBRUSH b = CreateSolidBrush(RGB(133, 134, 135));
    if (!b || !FillRect(dc, &r, b))
        fail(164, "16-bit FillRect");
    for (int i = 0; i < 16; i++)
        if (bits[i] != want[i])
            fail(164, "16-bit brush tile");
    HGDIOBJ old = SelectObject(dc, b);
    if (!old || !SetBrushOrgEx(dc, 1, 3, NULL) || !PatBlt(dc, 1, 0, 3, 4, PATINVERT))
        fail(165, "offset brush");
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++) {
            int i = y * 4 + x;
            WORD mask = x ? want[((y + 1) & 3) * 4 + x - 1] : 0;
            if (bits[i] != (want[i] ^ mask))
                fail(165, "brush origin or PATINVERT");
        }
    SetBrushOrgEx(dc, 0, 0, NULL);
    /* Clip the middle of each shape to this 4 by 4 DIB. The outlines
     * lie outside it, so this only tests the brush and the ROP. */
    POINT box[4] = { { -6, -6 }, { 10, -6 }, { 10, 10 }, { -6, 10 } };
    HGDIOBJ pen = SelectObject(dc, GetStockObject(NULL_PEN));
    int rop = SetROP2(dc, R2_XORPEN);
    for (int shape = 0; shape < 4; shape++) {
        for (int i = 0; i < 16; i++)
            bits[i] = 0x52A5;
        BOOL ok;
        if (shape == 0) ok = Rectangle(dc, -6, -6, 10, 10);
        else if (shape == 1) ok = Ellipse(dc, -6, -6, 10, 10);
        else if (shape == 2) ok = Polygon(dc, box, 4);
        else ok = RoundRect(dc, -6, -6, 10, 10, 6, 6);
        for (int i = 0; i < 16; i++)
            if (!ok || bits[i] != (want[i] ^ 0x52A5))
                fail(167, "16-bit shape interior with XOR brush");
    }
    SetROP2(dc, rop);
    SelectObject(dc, pen);

    HDC src = CreateCompatibleDC(dc);
    WORD *s;
    HBITMAP bmp = CreateDIBSection(dc, bi, DIB_RGB_COLORS, (void **)&s, NULL, 0);
    HGDIOBJ prev = SelectObject(src, bmp);
    if (!src || !bmp || !prev)
        fail(168, "16-bit source bitmap");
    for (int i = 0; i < 16; i++)
        s[i] = i & 1 ? 0xD6AD : 0xFFFF;
    if (!SetBrushOrgEx(dc, 1, 3, NULL) || !BitBlt(dc, 0, 0, 4, 4, src, 0, 0, MERGECOPY))
        fail(168, "MERGECOPY");
    for (int i = 0; i < 16; i++) {
        int j = ((i + 4) & 12) + ((i + 3) & 3);
        if (bits[i] != (want[j] & s[i]))
            fail(168, "MERGECOPY brush phase or mask");
    }
    SetBrushOrgEx(dc, 0, 0, NULL);
    if (!StretchBlt(dc, 0, 0, 4, 4, src, 0, 0, 2, 2, SRCCOPY))
        fail(169, "16-bit stretch");
    for (int i = 0; i < 16; i++) {
        if (bits[i] != s[(i >> 1) & 1])
            fail(169, "SRCCOPY must preserve bit 15");
        bits[i] = 0;
    }
    if (!StretchBlt(dc, 0, 0, 4, 4, src, 0, 0, 2, 2, PATPAINT))
        fail(169, "PATPAINT");
    for (int i = 0; i < 16; i++) {
        WORD v = s[(i >> 1) & 1] & (rgb565 ? 0xFFFF : 0x7FFF);
        if (bits[i] != (WORD)(want[i] | ~v))
            fail(169, "PATPAINT brush or source bit 15");
    }
    SelectObject(src, prev);
    DeleteObject(bmp);
    DeleteDC(src);
    SelectObject(dc, old);
    DeleteObject(b);
    b = CreateSolidBrush(RGB(5, 1, 4));
    if (!b || !FillRect(dc, &r, b))
        fail(166, "dark brush");
    DeleteObject(b);
    for (int i = 0; i < 16; i++)
        if (bits[i])
            fail(166, "black brush should be uniform");
}

/* Check DIB words directly, including the side pixels where the brush
 * and a one-pixel pen overlap. Windows 98 SE, RGB565. */
static void test_rounded_shapes(HDC screen)
{
    struct { BITMAPINFOHEADER h; DWORD masks[3]; } bi = { 0 };
    bi.h.biSize = sizeof bi.h;
    bi.h.biPlanes = 1;
    bi.h.biWidth = 24;
    bi.h.biHeight = -16;
    bi.h.biBitCount = 16;
    bi.h.biCompression = BI_BITFIELDS;
    bi.masks[0] = 0xF800; bi.masks[1] = 0x7E0; bi.masks[2] = 31;
    WORD *p;
    HDC dc = CreateCompatibleDC(screen);
    HBITMAP bm = CreateDIBSection(screen, (BITMAPINFO *)&bi, DIB_RGB_COLORS, (void **)&p, NULL, 0);
    HGDIOBJ old = SelectObject(dc, bm);
    if (!dc || !bm || !old)
        fail(170, "rounded shape bitmap");
    HGDIOBJ brush = SelectObject(dc, GetStockObject(WHITE_BRUSH));
    HGDIOBJ pen = SelectObject(dc, GetStockObject(BLACK_PEN));
    static const char rows[][24] = {
        ".......#########.......",
        "....###ooooooooo###....",
        "...#ooooooooooooooo#...",
        "..#ooooooooooooooooo#..",
        ".#ooooooooooooooooooo#.",
        "#ooooooooooooooooooooo#",
        "#ooooooooooooooooooooo#",
    };
    for (int i = 0; i < 24 * 16; i++) p[i] = 0x52A5;
    if (!Ellipse(dc, 0, 0, 23, 13))
        fail(170, "wide ellipse");
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 24; x++) {
            char c = y < 13 && x < 23 ? rows[y <= 6 ? y : 12 - y][x] : '.';
            if (p[y * 24 + x] != (c == '#' ? 0 : c == 'o' ? 0xFFFF : 0x52A5))
                fail(170, "ellipse pen and brush spans");
        }
    SelectObject(dc, GetStockObject(NULL_PEN));
    for (int i = 0; i < 24 * 16; i++) p[i] = 0x52A5;
    if (!Ellipse(dc, 0, 0, 14, 14) || p[3] != 0x52A5 || p[4] != 0xFFFF ||
        p[8] != 0xFFFF || p[9] != 0x52A5 || p[12 * 24 + 3] != 0xFFFF || p[13 * 24 + 6] != 0x52A5)
        fail(171, "even ellipse with null pen");

    SelectObject(dc, GetStockObject(BLACK_PEN));
    for (int i = 0; i < 24 * 16; i++) p[i] = 0x52A5;
    if (!RoundRect(dc, 0, 0, 16, 16, 8, 8) || p[2] != 0x52A5 || p[3] != 0 ||
        p[24 + 2] != 0 || p[24 + 3] != 0xFFFF || p[15 * 24 + 12] != 0 || p[15 * 24 + 13] != 0x52A5)
        fail(172, "rounded rectangle corners");
    for (int i = 0; i < 24 * 16; i++) p[i] = 0x52A5;
    IntersectClipRect(dc, 3, 0, 16, 16);
    SetROP2(dc, R2_XORPEN);
    if (!RoundRect(dc, 0, 0, 16, 16, 8, 8) || p[3] != 0xAD5A || p[12] != 0x52A5 ||
        p[24 + 2] != 0x52A5 || p[24 + 3] != 0xAD5A || p[15 * 24 + 6] != 0x52A5)
        fail(173, "clipped XOR brush under the outline");
    SelectObject(dc, pen);
    SelectObject(dc, brush);
    SelectObject(dc, old);
    DeleteObject(bm);
    DeleteDC(dc);
}

/* Windows 98 SE, 16-bit DIBs. A pixel encodes its source column and
 * row in adjacent nibbles. Check all words, including the clipped area. */
static void test_stretch16(HDC screen)
{
    static const BYTE odd[] = { 1, 3, 5, 7, 9, 11 }, even[] = { 0, 2, 4, 6, 8, 10 };
    static const BYTE wide[] = { 0, 0, 1, 2, 2, 3, 4, 4, 5, 6, 6, 7 };
    static const BYTE tall[] = { 0, 1, 1, 2, 3, 3, 4, 5, 5, 6, 7, 7 };
    static const BYTE x8[] = { 1, 2, 4, 5, 7, 8, 10, 11 }, y8[] = { 0, 2, 3, 5, 6, 8, 9, 11 };
    static const BYTE shifted[] = { 0, 0, 2, 4, 5, 7, 8, 10 }, extra[] = { 0, 1, 2, 3, 4, 5, 6, 7, 7 };
    static const struct sample_case {
        int mode, sw, sh, dw, dh, dx, clip, keep;
        DWORD rop;
        const BYTE *x, *y;
    } cases[] = {
        { BLACKONWHITE, 12, 12, 6, 6, 0, 0, 1, SRCCOPY, odd, odd },
        { BLACKONWHITE, 12, 12, 6, 6, 0, 0, 0, SRCINVERT, even, even },
        { WHITEONBLACK, 12, 12, 6, 6, 0, 0, 0, SRCINVERT, odd, odd },
        { COLORONCOLOR, 8, 8, 12, 12, 0, 0, 0, SRCINVERT, wide, tall },
        { COLORONCOLOR, 12, 12, 8, 8, 1, 0, 1, SRCCOPY, shifted, y8 },
        { HALFTONE, 12, 12, 8, 8, 1, 0, 0, SRCCOPY, x8, y8 },
        { BLACKONWHITE, 8, 8, 9, 9, 1, 0, 1, SRCINVERT, extra, extra },
        { BLACKONWHITE, 12, 8, 6, 12, 0, 1, 0, SRCINVERT, even, tall },
    };
    HDC src = CreateCompatibleDC(screen), dst = CreateCompatibleDC(screen);
    struct { BITMAPINFOHEADER h; DWORD masks[3]; } bi = {
        { sizeof(BITMAPINFOHEADER), 16, -16, 1, 16, BI_RGB, 0, 0, 0, 0, 0 }, { 0xF800, 0x7E0, 31 }
    };
    for (int rgb565 = 0; rgb565 <= 1; rgb565++) {
        WORD *s, *d;
        bi.h.biCompression = rgb565 ? BI_BITFIELDS : BI_RGB;
        HBITMAP a = CreateDIBSection(screen, (BITMAPINFO *)&bi, DIB_RGB_COLORS, (void **)&s, NULL, 0);
        HBITMAP b = CreateDIBSection(screen, (BITMAPINFO *)&bi, DIB_RGB_COLORS, (void **)&d, NULL, 0);
        HGDIOBJ os = SelectObject(src, a), od = SelectObject(dst, b);
        if (!src || !dst || !a || !b || !os || !od)
            fail(174, "16-bit stretch setup");
        for (int p = 0; p < 256; p++) s[p] = 0x8000 + p;
        for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; i++) {
            const struct sample_case *c = &cases[i];
            for (int p = 0; p < 256; p++) d[p] = 0x52A5;
            if (c->clip) IntersectClipRect(dst, 2, 1, 5, 10);
            if (!SetStretchBltMode(dst, c->mode) ||
                !StretchBlt(dst, c->dx, 0, c->dw, c->dh, src, 0, 0, c->sw, c->sh, c->rop))
                fail(174, "16-bit stretch operation");
            for (int p = 0; p < 256; p++) {
                int x = p % 16 - c->dx, y = p / 16;
                WORD want = 0x52A5;
                if (x >= 0 && x < c->dw && y < c->dh &&
                    (!c->clip || (x >= 2 && x < 5 && y >= 1 && y < 10))) {
                    WORD v = (rgb565 || c->keep ? 0x8000 : 0) | (c->y[y] << 4) | c->x[x];
                    want = c->rop == SRCCOPY ? v : want ^ v;
                }
                if (d[p] != want) {
                    char msg[96];
                    wsprintfA(msg, "RGB%d case %u at %d,%d got %x want %x", rgb565 ? 565 : 555, i, p % 16, y, d[p], want);
                    fail(175, msg);
                }
            }
            if (c->clip) SelectClipRgn(dst, NULL);
        }

        /* Even SRCCOPY within the bitmap uses the colour bits and reads
         * the original pixels throughout a genuine stretch. */
        WORD high = rgb565 ? 0x8000 : 0;
        for (int p = 0; p < 256; p++) d[p] = 0x8000 + p;
        SetStretchBltMode(dst, COLORONCOLOR);
        if (!StretchBlt(dst, 0, 0, 12, 12, dst, 0, 0, 8, 8, SRCCOPY))
            fail(176, "in-place expansion");
        for (int p = 0; p < 256; p++) {
            int x = p % 16, y = p / 16;
            WORD want = x < 12 && y < 12 ? high + 16 * tall[y] + wide[x] : 0x8000 + p;
            if (d[p] != want)
                fail(176, "in-place expansion read a changed pixel");
        }

        /* The hole splits the clip. Later pieces still need the original
         * source. Each 2x2 group reduces to its top left word by AND. */
        for (int p = 0; p < 256; p++) d[p] = 0x8000 + p;
        SetStretchBltMode(dst, BLACKONWHITE);
        if (ExcludeClipRect(dst, 5, 4, 8, 6) == ERROR ||
            !StretchBlt(dst, 3, 2, 6, 6, dst, 0, 0, 12, 12, SRCINVERT))
            fail(177, "clipped in-place reduction");
        SelectClipRgn(dst, NULL);
        for (int p = 0; p < 256; p++) {
            int x = p % 16 - 3, y = p / 16 - 2;
            WORD want = 0x8000 + p;
            if (x >= 0 && x < 6 && y >= 0 && y < 6 && !(x >= 2 && x < 5 && y >= 2 && y < 4))
                want ^= high + 32 * y + 2 * x;
            if (d[p] != want)
                fail(177, "source or clip changed across reduction spans");
        }

        /* Moving up one row and growing in both directions distinguishes
         * the order of the right column, bottom row and final corner. */
        for (int p = 0; p < 256; p++) d[p] = 0x8000 + p;
        if (!StretchBlt(dst, 5, 4, 8, 8, dst, 5, 5, 7, 7, SRCINVERT) ||
            d[10 * 16 + 12] != 0x17 || d[11 * 16 + 11] != 0 || d[11 * 16 + 12] != 0x80BC)
            fail(178, "one-pixel expansion order");

        for (int p = 0; p < 256; p++) d[p] = 0x8000 + p;
        if (!StretchBlt(dst, 8, 8, 6, 6, dst, -1, 0, 12, 12, SRCCOPY) ||
            d[8 * 16 + 8] != 0x8088 || d[8 * 16 + 9] != high)
            fail(179, "partial source group at bitmap edge");

        /* With a split clip, moving even an unscaled area down a row
         * can overwrite a later rectangle's source. */
        for (int p = 0; p < 256; p++) d[p] = 0x8000 + p;
        if (ExcludeClipRect(dst, 7, 8, 10, 11) == ERROR ||
            !BitBlt(dst, 5, 6, 7, 7, dst, 5, 5, SRCCOPY))
            fail(180, "split clip setup");
        SelectClipRgn(dst, NULL);
        for (int p = 0; p < 256; p++) {
            int x = p % 16, y = p / 16;
            int copied = x >= 5 && x < 12 && y >= 6 && y < 13 && !(x >= 7 && x < 10 && y >= 8 && y < 11);
            if (d[p] != 0x8000 + p - (copied ? 16 : 0))
                fail(180, "BitBlt read a previous clip rectangle");
        }

        /* With a sign change, X reflects the sampled column but Y
         * reflects the destination row. Both negative starts count. */
        SetStretchBltMode(dst, COLORONCOLOR);
        for (int p = 0; p < 256; p++) d[p] = 0x52A5;
        if (!StretchBlt(dst, 1, 12, 12, -12, src, 8, 0, -8, 8, SRCCOPY))
            fail(181, "mirrored expansion");
        for (int p = 0; p < 256; p++) {
            int x = p % 16, y = p / 16;
            WORD want = 0x52A5;
            if (x >= 1 && x <= 12 && y >= 1 && y <= 12)
                want = high + 16 * tall[12 - y] + 8 - wide[x - 1];
            if (d[p] != want)
                fail(181, "mirrored sample or destination origin");
        }

        /* Reversing a 2x2 group must preserve both columns for AND.
         * The hole must not disturb sampling or the original source. */
        SetStretchBltMode(dst, BLACKONWHITE);
        for (int p = 0; p < 256; p++) d[p] = 0x8000 + p;
        if (ExcludeClipRect(dst, 1, 2, 4, 4) == ERROR ||
            !StretchBlt(dst, 0, 0, 6, 6, dst, 11, 11, -12, -12, SRCINVERT))
            fail(182, "mirrored reduction");
        SelectClipRgn(dst, NULL);
        for (int p = 0; p < 256; p++) {
            int x = p % 16, y = p / 16;
            WORD want = 0x8000 + p;
            if (x < 6 && y < 6 && !(x >= 1 && x < 4 && y >= 2 && y < 4))
                want ^= high + 32 * (5 - y) + 2 * (5 - x);
            if (d[p] != want)
                fail(182, "mirrored source group or split clip");
        }

        /* Equal signed lengths use BitBlt origins. Changing one length
         * shifts both negative origins even without a reflection. */
        for (int p = 0; p < 256; p++) d[p] = 0;
        if (!StretchBlt(dst, 8, 0, -8, 1, src, 8, 0, -8, 1, SRCCOPY) ||
            d[0] != 0x8000 || d[7] != 0x8007 || d[8] != 0)
            fail(183, "equal negative widths");
        if (!StretchBlt(dst, 8, 1, -8, 1, src, 7, 0, -7, 1, SRCCOPY) ||
            d[16] != 0 || d[17] != 0x8001 || d[23] != 0x8007 || d[24] != 0x8007 || d[25] != 0)
            fail(184, "unequal negative widths");

        SetStretchBltMode(dst, WHITEONBLACK);
        if (!StretchBlt(dst, 3, 2, 1, 8, src, 13, 0, -14, 5, SRCCOPY) ||
            d[2 * 16 + 3] != high + 15 || d[9 * 16 + 3] != high + 79)
            fail(185, "reflected group reduced to one column");
        if (!StretchBlt(dst, 0, 2, 2, 1, src, 16, 0, -4, 1, SRCCOPY) ||
            d[32] != 0 || d[33] != high + 15)
            fail(186, "reflected group beyond the right edge");

        for (int p = 0; p < 256; p++) d[p] = 0x8000 + p;
        if (!StretchBlt(dst, 7, 0, -8, 1, dst, 0, 0, 8, 1, SRCCOPY))
            fail(187, "in-place reflection");
        for (int x = 0; x < 8; x++)
            if (d[x] != high + 7 - x)
                fail(187, "reflection read its own output");

        /* A one-pixel change still uses the full stretch sampler when
         * reflecting. Rounding X before reversing repeats column four. */
        static const BYTE reflected[] = { 6, 5, 4, 4, 3, 2, 1, 0 };
        static const BYTE reduced[] = { 0, 1, 2, 4, 5, 6, 7 };
        SetStretchBltMode(dst, COLORONCOLOR);
        if (!StretchBlt(dst, 8, 0, -8, 7, src, 0, 0, 7, 8, SRCCOPY))
            fail(188, "reflected one-pixel size change");
        for (int y = 0; y < 7; y++)
            for (int x = 0; x < 8; x++)
                if (d[y * 16 + x + 1] != high + 16 * reduced[y] + reflected[x])
                    fail(188, "one-pixel shortcut applied to reflection");

        /* Raw DIB heights describe memory order. For 16-bit transfers
         * SE measures the source rectangle from the bottom in either
         * orientation, including top-down input with a nonzero Y. */
        const BITMAPINFO *info = (const BITMAPINFO *)&bi;
        if (StretchDIBits(dst, 0, 0, 8, 8, 0, 2, 8, 8, s, info, DIB_RGB_COLORS, SRCCOPY) != 8 ||
            d[0] != 0x8060 || d[7 * 16 + 7] != 0x80D7)
            fail(189, "top-down DIB subrectangle");
        bi.h.biHeight = 16;
        if (StretchDIBits(dst, 0, 0, 8, 8, 0, 2, 8, 8, s, info, DIB_RGB_COLORS, SRCCOPY) != 8 ||
            d[0] != 0x8090 || d[7 * 16 + 7] != 0x8027)
            fail(189, "bottom-up DIB subrectangle");
        bi.h.biHeight = -16;

        /* Matching negative widths include the starting pixel for a
         * raw DIB, even though StretchBlt uses the BitBlt bounds. */
        for (int p = 0; p < 256; p++) d[p] = 0;
        if (StretchDIBits(dst, 8, 0, -8, 8, 8, 8, -8, 8, s, info, DIB_RGB_COLORS, SRCCOPY) != 8 ||
            d[0] != 0 || d[1] != 0x8001 || d[8] != 0x8008 || d[9] != 0)
            fail(190, "equal negative DIB widths");

        /* Only the positive SRCCOPY takes the packed path here.
         * SRCINVERT repeats the last column and drops the last row. */
        static const BYTE packed[] = { 0, 1, 2, 2, 3, 4, 5, 6 };
        if (StretchDIBits(dst, 0, 0, 8, 7, 0, 8, 7, 8, s, info, DIB_RGB_COLORS, SRCCOPY) != 8)
            fail(191, "DIB stretch row count");
        for (int y = 0; y < 7; y++)
            for (int x = 0; x < 8; x++)
                if (d[y * 16 + x] != 0x8000 + 16 * reduced[y] + packed[x])
                    fail(191, "packed DIB one-pixel change");
        for (int p = 0; p < 256; p++) d[p] = 0x52A5;
        if (StretchDIBits(dst, 0, 0, 8, 7, 0, 8, 7, 8, s, info, DIB_RGB_COLORS, SRCINVERT) != 8 ||
            d[3 * 16 + 3] != (0x52A5 ^ 0x8033) || d[6 * 16 + 7] != (0x52A5 ^ 0x8066))
            fail(192, "DIB raster operation one-pixel change");
        if (StretchDIBits(dst, 0, 0, 8, 8, 0, 14, 8, -8, s, info, DIB_RGB_COLORS, SRCCOPY) != -8 ||
            d[0] != high + 0xA0 || d[7 * 16 + 7] != high + 0x37)
            fail(193, "DIB negative height or scan count");

        /* The bits passed to StretchDIBits can be the destination DIB.
         * Mirroring reads the original row even at equal magnitudes. */
        for (int p = 0; p < 256; p++) d[p] = 0x8000 + p;
        if (StretchDIBits(dst, 7, 0, -8, 1, 0, 15, 8, 1, d, info, DIB_RGB_COLORS, SRCCOPY) != 1)
            fail(194, "in-place DIB reflection");
        for (int x = 0; x < 8; x++)
            if (d[x] != high + 7 - x)
                fail(194, "DIB reflection read a changed word");

        /* An ordinary DIB copy can use earlier writes.
         * The clipped lower band reads row 8 before the middle spans
         * modify it, then row 10 reads the new row 9. */
        for (int p = 0; p < 256; p++) d[p] = 0x8000 + p;
        if (ExcludeClipRect(dst, 7, 6, 10, 9) == ERROR ||
            StretchDIBits(dst, 5, 4, 8, 8, 3, 5, 8, 8, d, info, DIB_RGB_COLORS, SRCCOPY) != 8 ||
            d[6 * 16 + 7] != 0x8067 || d[6 * 16 + 10] != 0x8058 ||
            d[9 * 16 + 7] != 0x8085 || d[10 * 16 + 7] != 0x8083)
            fail(195, "clipped DIB row order");
        SelectClipRgn(dst, NULL);

        /* In a packed reduction column 7 takes the original word
         * at 6 even though column 6 has just been written. */
        for (int p = 0; p < 256; p++) d[p] = 0x8000 + p;
        if (StretchDIBits(dst, 5, 4, 6, 6, 3, 1, 12, 12, d, info, DIB_RGB_COLORS, SRCCOPY) != 12 ||
            d[4 * 16 + 5] != 0x8044 || d[4 * 16 + 6] != 0x8044 ||
            d[4 * 16 + 7] != 0x8046 || d[4 * 16 + 8] != 0x8048)
            fail(196, "packed DIB read order");

        /* SetDIBitsToDevice still counts from the start of a top-down
         * scan-line array even for a nonzero source Y. */
        if (SetDIBitsToDevice(dst, 0, 0, 8, 8, 0, 2, 0, 16, s, info, DIB_RGB_COLORS) != 16 ||
            d[0] != 0x8020 || d[7 * 16 + 7] != 0x8097)
            fail(197, "top-down scan-line transfer");

        /* Switch just the destination between RGB555 and RGB565.
         * A whole-row copy leaves the new low green bit clear, even
         * for white. The raster sampler repeats the old low bit. */
        bi.h.biCompression = rgb565 ? BI_RGB : BI_BITFIELDS;
        HBITMAP other = CreateDIBSection(screen, info, DIB_RGB_COLORS, (void **)&d, NULL, 0);
        bi.h.biCompression = rgb565 ? BI_BITFIELDS : BI_RGB;
        if (!other || !d || SelectObject(dst, other) != b || !SetStretchBltMode(dst, COLORONCOLOR))
            fail(198, "mixed 16-bit DIB setup");
        for (int p = 0; p < 256; p++) s[p] = 0xFC20 | (p & 15);
        s[15] = 0xFFFF;
        WORD copy = rgb565 ? 0x7E00 : 0xF840;
        WORD scaled = rgb565 ? 0x7E00 : 0xF860;
        if (!BitBlt(dst, 0, 0, 16, 1, src, 0, 0, SRCCOPY) ||
            d[0] != copy || d[15] != (rgb565 ? 0x7FFF : 0xFFDF))
            fail(198, "green bits on 16-bit BitBlt");

        if (StretchDIBits(dst, 0, 0, 8, 7, 0, 8, 7, 8, s, info, DIB_RGB_COLORS, SRCCOPY) != 8 ||
            d[3] != copy + 3 || d[7] != copy + 6)
            fail(199, "mixed DIB one-pixel shortcut");
        if (!StretchBlt(dst, 1, 0, 8, 8, src, 0, 0, 12, 12, SRCCOPY))
            fail(200, "mixed 16-bit reduction");
        for (int x = 0; x < 8; x++)
            if (d[1 + x] != scaled + x8[x])
                fail(200, "packed sampling during format conversion");
        for (int x = 0; x < 8; x++) d[x] = 0x52A5;
        if (StretchDIBits(dst, 7, 0, -8, 1, 0, 15, 8, 1, s, info, DIB_RGB_COLORS, SRCINVERT) != 1)
            fail(201, "mixed DIB reflection");
        for (int x = 0; x < 8; x++)
            if (d[x] != (0x52A5 ^ (scaled + 7 - x)))
                fail(201, "mixed DIB conversion before XOR");

        /* RGB555 stores one extra bit in an unscaled 32-bit transfer.
         * Stretching converts only the three colour channels. */
        BITMAPINFO wide_info = { { sizeof(BITMAPINFOHEADER), 16, -16, 1, 32, BI_RGB, 0, 0, 0, 0, 0 } };
        DWORD *pixels;
        HBITMAP wide32 = CreateDIBSection(screen, &wide_info, DIB_RGB_COLORS, (void **)&pixels, NULL, 0);
        if (!wide32 || !pixels || SelectObject(dst, wide32) != other)
            fail(202, "32-bit conversion setup");
        WORD word = rgb565 ? 0x0843 : 0x8443;
        DWORD rgb = rgb565 ? 0x0F081F : 0x0F101F;
        for (int p = 0; p < 256; p++) s[p] = word;
        if (!BitBlt(dst, 0, 0, 8, 8, src, 0, 0, SRCCOPY) ||
            pixels[0] != (rgb | (rgb565 ? 0 : 0x01000000)))
            fail(202, "spare bit on 16 to 32-bit copy");
        s[0] = 0;
        if (!BitBlt(src, 0, 0, 8, 8, dst, 0, 0, SRCCOPY) || s[0] != word)
            fail(203, "spare bit on 32 to 16-bit copy");

        /* The fourth byte follows the previous converted sample.
         * Position 4 follows a hidden pixel. Row 1 follows row 0. */
        pixels[3] = 0x12345678;
        if (ExcludeClipRect(dst, 2, 0, 4, 1) == ERROR ||
            !StretchBlt(dst, 0, 0, 12, 12, src, 0, 0, 8, 8, SRCCOPY) ||
            pixels[0] != rgb || pixels[1] != (rgb | 0x0F000000) || pixels[3] != 0x12345678 ||
            pixels[4] != (rgb | ((rgb & 0xFF00) << 16)) || pixels[16] != pixels[4])
            fail(204, "fourth byte across a clip and row boundary");
        SelectClipRgn(dst, NULL);

        /* Only the column added by the negative-width correction is
         * visible. The raw DIB call tests the original bounds first. */
        pixels[42] = 0;
        if (IntersectClipRect(dst, 10, 2, 16, 16) == ERROR ||
            StretchDIBits(dst, 10, 2, -7, 11, 0, 8, 8, 8, s, info, DIB_RGB_COLORS, SRCCOPY) != 8 ||
            pixels[42] != 0 || !StretchBlt(dst, 10, 2, -7, 11, src, 0, 0, 8, 8, SRCCOPY) ||
            (pixels[42] & 0xFFFFFF) != rgb)
            fail(207, "clipping a negative width before conversion");
        SelectClipRgn(dst, NULL);

        /* A 13-pixel BGR row has one padding byte. */
        wide_info.bmiHeader.biWidth = 13;
        wide_info.bmiHeader.biBitCount = 24;
        BYTE *bytes;
        HBITMAP wide24 = CreateDIBSection(screen, &wide_info, DIB_RGB_COLORS, (void **)&bytes, NULL, 0);
        if (!wide24 || !bytes || SelectObject(dst, wide24) != wide32)
            fail(205, "24-bit conversion setup");
        bytes[39] = 0xA5;
        s[1] = 0;
        if (StretchDIBits(dst, 1, 0, 12, 12, 0, 8, 8, 8, s, info, DIB_RGB_COLORS, SRCCOPY) != 8 ||
            bytes[3] != 31 || bytes[4] != (rgb565 ? 8 : 16) || bytes[5] != 15 ||
            bytes[6] != 31 || bytes[9] != 0 || bytes[39] != 0xA5 || bytes[43] != 31)
            fail(205, "24-bit stretch or padding");
        if (!SetStretchBltMode(src, COLORONCOLOR) ||
            StretchDIBits(src, 0, 0, 8, 8, 1, 4, 12, 12, bytes, &wide_info, DIB_RGB_COLORS, SRCCOPY) != 12 ||
            s[0] != (word & 0x7FFF) || s[1] != 0 || s[2] != (word & 0x7FFF))
            fail(206, "24-bit reduction to 16 bits");
        SelectObject(dst, od);
        DeleteObject(wide24);
        DeleteObject(wide32);

        SelectObject(src, os);
        DeleteObject(other);
        DeleteObject(a);
        DeleteObject(b);
    }
    DeleteDC(src);
    DeleteDC(dst);
}

static void test_pixel_colours(HDC screen)
{
    test_system_palette(screen, 1);
    PALETTEENTRY pal[256];
    if (GetSystemPaletteEntries(screen, 0, 256, pal) != 256)
        fail(153, "read desktop palette");
    /* Samples from SE include a red rollover, a blue step and the
     * index of the marker in the fullscreen Flip comparison. */
    static const struct { BYTE index, r, g, b; } colours[] = {
        { 10, 95, 63, 63 }, { 15, 255, 63, 63 }, { 16, 63, 95, 63 },
        { 34, 191, 159, 63 }, { 58, 63, 63, 95 }, { 245, 223, 223, 191 },
    };
    for (unsigned i = 0; i < sizeof colours / sizeof colours[0]; i++) {
        PALETTEENTRY p = pal[colours[i].index];
        if (p.peRed != colours[i].r || p.peGreen != colours[i].g || p.peBlue != colours[i].b)
            fail(153, "initial desktop colours");
    }

    HDC src = CreateCompatibleDC(screen), dst = CreateCompatibleDC(screen);
    struct { BITMAPINFOHEADER h; DWORD masks[3]; } bi = { 0 };
    bi.h.biSize = sizeof bi.h;
    bi.h.biPlanes = 1;
    bi.h.biWidth = 4;
    bi.h.biHeight = -1;
    bi.h.biBitCount = 32;
    DWORD *out;
    HBITMAP wide = CreateDIBSection(screen, (BITMAPINFO *)&bi, DIB_RGB_COLORS, (void **)&out, NULL, 0);
    HGDIOBJ old = SelectObject(dst, wide);
    if (!src || !wide || !old)
        fail(154, "32-bit pixel test bitmap");
    test_system_palette(src, 1);        /* fresh compatible DC */
    test_system_palette(dst, 0);        /* DIB selected on an indexed screen */
    bi.h.biHeight = -4;
    for (int rgb565 = 0; rgb565 <= 1; rgb565++) {
        bi.h.biBitCount = 16;
        bi.h.biCompression = rgb565 ? BI_BITFIELDS : BI_RGB;
        bi.masks[0] = 0xF800; bi.masks[1] = 0x7E0; bi.masks[2] = 31;
        WORD *bits;
        HBITMAP bmp = CreateDIBSection(screen, (BITMAPINFO *)&bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
        HGDIOBJ prev = SelectObject(src, bmp);
        if (!bmp || !prev)
            fail(154, "16-bit pixel test bitmap");
        bits[0] = rgb565 ? 0x0843 : 0x0443;     /* channel values 1, 2, 3 */
        bits[1] = 0;
        bits[2] = rgb565 ? 0xFFFF : 0x7FFF;
        check_pixel(155, src, 0, 0, RGB(16, rgb565 ? 12 : 24, 32), "read 16-bit pixel");
        check_pixel(155, src, 1, 0, RGB(0, 0, 0), "black");
        check_pixel(155, src, 2, 0, RGB(255, 255, 255), "white");
        COLORREF want = RGB(0, rgb565 ? 8 : 0, 16);
        if (SetPixel(src, 3, 0, RGB(11, 6, 12)) != want || bits[3] != (rgb565 ? 0x21 : 1) ||
            GetNearestColor(src, RGB(11, 6, 12)) != want)
            fail(156, "16-bit colour thresholds");
        check_pixel(156, src, 3, 0, want, "16-bit colour after SetPixel");
        if (!BitBlt(dst, 0, 0, 1, 1, src, 0, 0, SRCCOPY) || out[0] != (rgb565 ? 0x0F081F : 0x0F101F))
            fail(157, "16 to 32 bit copy");
        out[0] = 0x080808;
        if (!BitBlt(src, 0, 0, 1, 1, dst, 0, 0, SRCCOPY) || bits[0] != (rgb565 ? 0x0841 : 0x0421))
            fail(157, "32 to 16 bit copy");
        test_brush16(src, bits, rgb565, (BITMAPINFO *)&bi);
        SelectObject(src, prev);
        DeleteObject(bmp);
    }
    SelectObject(dst, old);
    DeleteObject(wide);
    DeleteDC(src);
    DeleteDC(dst);
    note("desktop palette and 16-bit pixels: PASS");
}

void __stdcall start(void)
{
    for (const char *c = GetCommandLineA(); *c; c++)
        if (c[0] == '/' && (c[1] | 0x20) == 'p')
            child_main(GetModuleHandleA(NULL));
    for (const char *c = GetCommandLineA(); *c; c++)
        if (c[0] == '/' && (c[1] | 0x20) == 'e')
            dde_child_main(GetModuleHandleA(NULL));
    for (const char *c = GetCommandLineA(); *c; c++)
        if (c[0] == '/' && (c[1] | 0x20) == 'h')
            hung_main(GetModuleHandleA(NULL));
    for (const char *c = GetCommandLineA(); *c; c++)
        if (c[0] == '/' && (c[1] | 0x20) == 's')
            stuck_main();
    for (const char *c = GetCommandLineA(); *c; c++)
        if (c[0] == '/' && (c[1] | 0x20) == 'f')
            *(volatile int *)0xB0000010 = 1;     /* no handler: the failure box */
    note("Win32 GUI program running");
    HINSTANCE inst = GetModuleHandleA(NULL);
    int testmode = 0;
    for (const char *c = GetCommandLineA(); *c; c++)
        if (c[0] == '/' && (c[1] | 0x20) == 't')
            testmode = 1;

    /* the screen */
    HDC sdc = GetDC(NULL);
    if (!sdc)
        fail(1, "GetDC(NULL)");
    int sw = GetDeviceCaps(sdc, HORZRES), sh = GetDeviceCaps(sdc, VERTRES), bpp = GetDeviceCaps(sdc, BITSPIXEL);
    {
        char b[64];
        wsprintfA(b, "screen %dx%dx%d", sw, sh, bpp);
        note(b);
    }
    if (sw < 320 || sh < 200 || bpp != 8)
        fail(2, "GetDeviceCaps");
    if (testmode) {
        test_pixel_colours(sdc);
        test_rounded_shapes(sdc);
        test_stretch16(sdc);
        /* QEMU's VGA: the DAC holds our palette (entry 6 is the static teal) */
        unsigned char r, g, b;
        __asm__ volatile("outb %b0, %w1" :: "a"((unsigned char)6), "d"(0x3C7));
        __asm__ volatile("inb %w1, %b0" : "=a"(r) : "d"(0x3C9));
        __asm__ volatile("inb %w1, %b0" : "=a"(g) : "d"(0x3C9));
        __asm__ volatile("inb %w1, %b0" : "=a"(b) : "d"(0x3C9));
        if (r != 0 || g != 32 || b != 32)
            fail(42, "palette not in the DAC");
    }
    if (GetSystemMetrics(SM_CXSCREEN) != sw || GetSystemMetrics(SM_CYSCREEN) != sh)
        fail(3, "GetSystemMetrics");
    ReleaseDC(NULL, sdc);

    test_splash(inst);

    /* a class and a window */
    WNDCLASSA wc = { CS_HREDRAW | CS_VREDRAW, main_proc, 0, 0, inst, NULL, LoadCursorA(NULL, (LPCSTR)IDC_ARROW),
                     (HBRUSH)(COLOR_WINDOW + 1), NULL, "GuiTest" };
    if (!RegisterClassA(&wc))
        fail(4, "RegisterClassA");
    int ww = imin_(sw - 40, 300), wh = imin_(sh - 40, 200);
    HWND w = CreateWindowExA(0, "GuiTest", "GUI test", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 10, 10, ww, wh, NULL, NULL, inst, NULL);
    if (!w)
        fail(5, "CreateWindowExA");
    if (got_create != 1 || !got_size)
        fail(6, "WM_CREATE/WM_SIZE");
    RECT cr;
    GetClientRect(w, &cr);
    if (cr.right != size_cx || cr.bottom != size_cy || cr.right <= 0 || cr.right >= ww)
        fail(7, "GetClientRect");
    char title[32];
    if (GetWindowTextA(w, title, sizeof title) != 8 || !same(title, "GUI test"))
        fail(8, "GetWindowTextA");
    if (GetActiveWindow() != w || !IsWindowVisible(w))
        fail(9, "activation");

    /* painting: red client with a blue rectangle */
    pump();
    if (!got_paint)
        fail(10, "WM_PAINT");
    HDC dc = GetDC(w);
    check_pixel(11, dc, 5, 5, RED, "client");
    check_pixel(12, dc, 30, 30, BLUE, "rectangle");
    check_pixel(13, dc, 61, 30, RED, "rectangle right edge");
    ReleaseDC(w, dc);
    /* the caption, on the screen: active caption colour */
    sdc = GetDC(NULL);
    POINT p = { 0, 0 };
    ClientToScreen(w, &p);
    check_pixel(14, sdc, p.x + 120, p.y - 4, GetSysColor(COLOR_ACTIVECAPTION), "caption");
    ReleaseDC(NULL, sdc);

    /* a second window over the first, then moved away: the first repaints */
    HWND w2 = CreateWindowExA(0, "Static", NULL, WS_POPUP | WS_BORDER | WS_VISIBLE, p.x + 2, p.y + 2, 30, 30, NULL, NULL, inst, NULL);
    if (!w2)
        fail(15, "second window");
    pump();
    sdc = GetDC(NULL);
    check_pixel(16, sdc, p.x + 12, p.y + 12, GetSysColor(COLOR_BTNFACE), "window on top");
    ReleaseDC(NULL, sdc);
    got_paint = 0;
    SetWindowPos(w2, NULL, sw - 40, sh - 40, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    pump();
    if (!got_paint)
        fail(17, "repaint after a window moved away");
    dc = GetDC(w);
    check_pixel(18, dc, 10, 10, RED, "uncovered area");
    ReleaseDC(w, dc);
    DestroyWindow(w2);
    pump();

    /* a DIB section blitted to the window */
    BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), 8, -8, 1, 32, BI_RGB, 0, 0, 0, 0, 0 }, { { 0 } } };
    DWORD *bits = NULL;
    HBITMAP bm = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
    if (!bm || !bits)
        fail(19, "CreateDIBSection");
    for (int i = 0; i < 64; i++)
        bits[i] = 0x0000FF00;           /* green */
    HDC mdc = CreateCompatibleDC(NULL);
    HGDIOBJ old = SelectObject(mdc, bm);
    dc = GetDC(w);
    int blt = BitBlt(dc, 100, 10, 8, 8, mdc, 0, 0, SRCCOPY);
    if (!blt)
        fail(20, "BitBlt");
    if (blt != 8)                       /* Windows 98: the rows (MechWarrior 2 checks it) */
        fail(125, "BitBlt did not answer the number of rows");
    check_pixel(21, dc, 103, 13, GREEN, "BitBlt from a DIB section");
    /* StretchDIBits: a 2x2 24-bit image to 20x20 */
    BITMAPINFO b2 = { { sizeof(BITMAPINFOHEADER), 2, 2, 1, 24, BI_RGB, 0, 0, 0, 0, 0 }, { { 0 } } };
    BYTE px[16] = { 255, 0, 0, 0, 0, 255, 0, 0,     /* bottom row: blue, red (BGR) */
                    0, 255, 0, 255, 255, 255, 0, 0 };   /* top row: green, white */
    StretchDIBits(dc, 120, 10, 20, 20, 0, 0, 2, 2, px, &b2, DIB_RGB_COLORS, SRCCOPY);
    check_pixel(22, dc, 122, 12, GREEN, "StretchDIBits top left");
    check_pixel(23, dc, 137, 12, RGB(255, 255, 255), "StretchDIBits top right");
    check_pixel(24, dc, 122, 27, BLUE, "StretchDIBits bottom left");
    check_pixel(25, dc, 137, 27, RED, "StretchDIBits bottom right");
    ReleaseDC(w, dc);
    SelectObject(mdc, old);
    DeleteDC(mdc);
    DeleteObject(bm);

    /* messages */
    PostMessageA(w, WM_USER + 1, 1234, 0);
    pump();
    if (got_user != 1234)
        fail(26, "PostMessageA");
    if (SendMessageA(w, WM_USER + 2, 0, 0) != 42)
        fail(27, "SendMessageA");
    SetTimer(w, 7, 30, NULL);
    DWORD t0 = GetTickCount();
    while (got_timer < 2 && GetTickCount() - t0 < 3000) {
        MSG m;
        if (GetMessageA(&m, NULL, 0, 0)) {
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
    }
    KillTimer(w, 7);
    if (got_timer < 2)
        fail(28, "SetTimer");

    /* the shell hook: a new top-level window is announced */
    shell_msg = RegisterWindowMessageA("SHELLHOOK");
    if (!shell_msg || !RegisterShellHookWindow(w))
        fail(29, "RegisterShellHookWindow");
    HWND w3 = CreateWindowExA(0, "GuiTest", "third", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 40, 120, 80, NULL, NULL, inst, NULL);
    pump();
    if (shell_created != 1 || shell_hwnd != w3)
        fail(30, "HSHELL_WINDOWCREATED");
    DestroyWindow(w3);
    DeregisterShellHookWindow(w);
    SetActiveWindow(w);
    pump();

    /* scroll bar */
    HWND sw2 = CreateWindowExA(0, "GuiTest", NULL, WS_CHILD | WS_VSCROLL | WS_VISIBLE, 150, 40, 60, 80, w, (HMENU)5, inst, NULL);
    SCROLLINFO si = { sizeof si, SIF_RANGE | SIF_PAGE | SIF_POS, 0, 99, 10, 95, 0 };
    if (SetScrollInfo(sw2, SB_VERT, &si, TRUE) != 90 || GetScrollPos(sw2, SB_VERT) != 90)
        fail(31, "SetScrollInfo");
    DestroyWindow(sw2);

    /* controls */
    HWND ed = CreateWindowExA(WS_EX_CLIENTEDGE, "Edit", "hello", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 10, 60, 120, 24, w, (HMENU)10, inst, NULL);
    char tx[32];
    if (!ed || GetWindowTextA(ed, tx, sizeof tx) != 5 || !same(tx, "hello"))
        fail(32, "EDIT text");
    SetFocus(ed);
    SendMessageA(ed, EM_SETSEL, 0, -1);
    SendMessageA(ed, WM_CHAR, 'X', 0);
    SendMessageA(ed, WM_CHAR, 'y', 0);
    GetWindowTextA(ed, tx, sizeof tx);
    if (!same(tx, "Xy") || got_command != 10 || cmd_code != EN_CHANGE)
        fail(33, "EDIT typing");
    SendMessageA(ed, WM_KEYDOWN, VK_HOME, 0);
    SendMessageA(ed, WM_CHAR, '[', 0);
    GetWindowTextA(ed, tx, sizeof tx);
    if (!same(tx, "[Xy"))
        fail(34, "EDIT caret");
    HWND cb = CreateWindowExA(0, "Button", "check", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 10, 90, 100, 20, w, (HMENU)11, inst, NULL);
    SendMessageA(cb, BM_CLICK, 0, 0);
    if (SendMessageA(cb, BM_GETCHECK, 0, 0) != BST_CHECKED || got_command != 11 || cmd_code != BN_CLICKED)
        fail(35, "BUTTON");
    HWND lb = CreateWindowExA(WS_EX_CLIENTEDGE, "ListBox", NULL, WS_CHILD | WS_VISIBLE | LBS_SORT | LBS_NOTIFY | WS_VSCROLL,
                              150, 10, 100, 60, w, (HMENU)12, inst, NULL);
    SendMessageA(lb, LB_ADDSTRING, 0, (LPARAM)"bravo");
    SendMessageA(lb, LB_ADDSTRING, 0, (LPARAM)"alpha");
    SendMessageA(lb, LB_ADDSTRING, 0, (LPARAM)"charlie");
    SendMessageA(lb, LB_GETTEXT, 0, (LPARAM)tx);
    if (SendMessageA(lb, LB_GETCOUNT, 0, 0) != 3 || !same(tx, "alpha"))
        fail(36, "LISTBOX sorting");
    SendMessageA(lb, LB_SETCURSEL, 1, 0);
    SetFocus(lb);
    SendMessageA(lb, WM_KEYDOWN, VK_DOWN, 0);
    if (SendMessageA(lb, LB_GETCURSEL, 0, 0) != 2 || got_command != 12 || cmd_code != LBN_SELCHANGE)
        fail(37, "LISTBOX keyboard");
    pump();
    test_combo(w, inst);
    test_props(w);
    test_last_popup();
    test_lock_update();
    test_show_erase(inst);
    test_animate(inst);
    test_halftone();
    test_mpr();
    test_cursors();
    test_dragdrop(w);
    test_win98_extras(w);
    if (testmode)
        test_stretch_blt();
    test_gdi_curves();
    test_gdi_metafiles();

    /* MessageBox: a timer presses Enter on the focused (second) button */
    SetTimer(NULL, 0, 100, press_enter);
    int r = MessageBoxA(w, "Testing MessageBox.\nThe timer presses Enter.", "GUITEST", MB_YESNO | MB_DEFBUTTON2);
    if (r != IDNO)
        fail(38, "MessageBoxA");
    if (!IsWindowEnabled(w) || GetActiveWindow() != w)
        fail(39, "owner after MessageBox");
    SetTimer(NULL, 0, 100, press_n);
    r = MessageBoxA(w, "Are the buttons drawn?", "GUITEST", MB_YESNO | MB_ICONQUESTION);
    KillTimer(NULL, mb_fallback);
    if (r != IDNO)
        fail(52, "MessageBox mnemonic");
    if (mb_buttons_seen != 2)
        fail(53, "MessageBox buttons drawn");

    /* menus: a bar, keyboard selection, a popup returning its command */
    HMENU bar = CreateMenu(), file = CreatePopupMenu();
    AppendMenuA(file, MF_STRING, 201, "&Open\tCtrl+O");
    AppendMenuA(file, MF_SEPARATOR, 0, NULL);
    AppendMenuA(file, MF_STRING | MF_GRAYED, 202, "&Save");
    AppendMenuA(file, MF_STRING, 203, "E&xit");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)file, "&File");
    AppendMenuA(bar, MF_STRING, 204, "&Help");
    RECT before, after;
    GetClientRect(w, &before);
    if (!SetMenu(w, bar) || GetMenu(w) != bar)
        fail(43, "SetMenu");
    GetClientRect(w, &after);
    if (after.bottom != before.bottom - 19 || after.right != before.right)
        fail(44, "menu bar height");
    if (GetMenuItemCount(bar) != 2 || GetSubMenu(bar, 0) != file || GetMenuStringA(file, 203, tx, sizeof tx, MF_BYCOMMAND) != 5 ||
        !same(tx, "E&xit") || !(GetMenuState(file, 202, MF_BYCOMMAND) & MF_GRAYED) || GetMenuItemID(file, 0) != 201)
        fail(45, "menu items");
    pump();
    got_command = 0;
    /* Alt+F, Down x3 (the separator is skipped), Enter: File > Exit */
    PostMessageA(w, WM_SYSCHAR, 'f', 1 << 29);
    PostMessageA(w, WM_KEYDOWN, VK_DOWN, 0);
    PostMessageA(w, WM_KEYDOWN, VK_DOWN, 0);
    PostMessageA(w, WM_KEYDOWN, VK_DOWN, 0);
    PostMessageA(w, WM_KEYDOWN, VK_RETURN, 0);
    pump();
    if (got_command != 203)
        fail(46, "menu bar from the keyboard");
    /* a popup: Enter on the grayed item does nothing, then Exit */
    PostMessageA(w, WM_KEYDOWN, VK_DOWN, 0);
    PostMessageA(w, WM_KEYDOWN, VK_DOWN, 0);
    PostMessageA(w, WM_KEYDOWN, VK_RETURN, 0);
    PostMessageA(w, WM_KEYDOWN, VK_DOWN, 0);
    PostMessageA(w, WM_KEYDOWN, VK_RETURN, 0);
    if (TrackPopupMenu(file, TPM_RETURNCMD, 100, 100, 0, w, NULL) != 203)
        fail(47, "TrackPopupMenu");
    PostMessageA(w, WM_KEYDOWN, VK_ESCAPE, 0);
    if (TrackPopupMenu(file, TPM_RETURNCMD, 100, 100, 0, w, NULL) != 0)
        fail(48, "TrackPopupMenu cancelled");
    static const WORD tmpl[] = { 0, 0, MF_POPUP | MF_END, 'A', 0, MF_END, 300, 'B', 0 };
    HMENU lm = LoadMenuIndirectA(tmpl);
    if (!lm || GetMenuItemCount(lm) != 1 || GetMenuItemID(GetSubMenu(lm, 0), 0) != 300)
        fail(49, "LoadMenuIndirectA");
    DestroyMenu(lm);
    if (GetMenuItemCount(GetSystemMenu(w, FALSE)) != 7)
        fail(50, "GetSystemMenu");
    pump();

    /* resources: strings, an icon, a bitmap, dialogs from templates */
    if (LoadStringA(inst, 100, tx, sizeof tx) != 15 || !same(tx, "Hello resources") ||
        LoadStringA(inst, 117, tx, sizeof tx) != 12 || !same(tx, "Second block") ||
        LoadStringA(inst, 101, tx, sizeof tx) != 0 || LoadStringA(inst, 100, tx, 6) != 5 || !same(tx, "Hello"))
        fail(54, "LoadStringA");
    const WCHAR *ws = NULL;
    if (LoadStringW(inst, 117, (LPWSTR)&ws, 0) != 12 || !ws || ws[0] != 'S')
        fail(55, "LoadStringW");
    HICON icon = LoadIconA(inst, MAKEINTRESOURCEA(1));
    ICONINFO ii;
    BITMAP rbm;
    if (!icon || LoadIconA(inst, MAKEINTRESOURCEA(1)) != icon || !GetIconInfo(icon, &ii) ||
        !GetObjectA(ii.hbmColor, sizeof rbm, &rbm) || rbm.bmWidth != 32 || rbm.bmHeight != 32)
        fail(56, "LoadIconA");
    DeleteObject(ii.hbmColor);
    DeleteObject(ii.hbmMask);
    HBITMAP bmp = LoadBitmapA(inst, MAKEINTRESOURCEA(2));
    if (!bmp || !GetObjectA(bmp, sizeof rbm, &rbm) || rbm.bmWidth != 16 || rbm.bmHeight != 16)
        fail(57, "LoadBitmapA");
    {
        /* on a white area: the icon's corner stays white, its body is red, the
         * middle blue; the bitmap is green with a yellow top-left quarter */
        HDC dc = GetDC(w);
        RECT wr = { 0, 0, 100, 50 };
        FillRect(dc, &wr, GetSysColorBrush(COLOR_BTNFACE));
        DrawIcon(dc, 0, 0, icon);
        HDC m = CreateCompatibleDC(dc);
        HGDIOBJ o = SelectObject(m, bmp);
        BitBlt(dc, 40, 0, 16, 16, m, 0, 0, SRCCOPY);
        SelectObject(m, o);
        DeleteDC(m);
        DrawIcon(dc, 60, 0, LoadIconA(NULL, IDI_HAND));
        check_pixel(58, dc, 2, 2, RGB(192, 192, 192), "icon mask");
        check_pixel(58, dc, 10, 10, RGB(255, 0, 0), "icon colour");
        check_pixel(58, dc, 15, 15, RGB(0, 0, 255), "icon colour");
        check_pixel(59, dc, 42, 2, RGB(255, 255, 0), "bitmap");
        check_pixel(59, dc, 52, 12, RGB(0, 128, 0), "bitmap");
        check_pixel(60, dc, 60 + 6, 16, RGB(255, 0, 0), "IDI_HAND");
        ReleaseDC(w, dc);
    }
    DeleteObject(bmp);
    INT_PTR dr = DialogBoxParamA(inst, MAKEINTRESOURCEA(3), w, tmpl_proc, 42);
    if (dr != 77 || dlg_init != 1 || dlg_bad) {
        char why[80];
        wsprintfA(why, "DialogBoxParamA: %d, init %d, bad %x", (int)dr, dlg_init, dlg_bad);
        fail(61, why);
    }
    HWND ml = CreateDialogParamA(inst, MAKEINTRESOURCEA(4), w, modeless_proc, 0);
    if (!ml || IsWindowVisible(ml) || !GetDlgItem(ml, 21) || !GetDlgItem(ml, 22) || GetParent(GetDlgItem(ml, 22)) != ml)
        fail(62, "CreateDialogParamA (DIALOGEX)");
    DestroyWindow(ml);
    if (DialogBoxParamA(inst, MAKEINTRESOURCEA(99), w, tmpl_proc, 0) != -1)
        fail(63, "a missing dialog");
    pump();
    test_processes(inst);
    test_dde();
    test_fault();
    test_threads(inst, w);
    test_limits(inst);
    test_depths(w, testmode);
    if (testmode)
        test_hung(w);

    /* a DOS program a GUI program starts runs in a DOS window, next to the
     * desktop (W98RW_DOSRUN unset: no handover); DPMITEST is a DPMI client
     * there, with a host of the window's VM (on disks that have both) */
    if (testmode && SearchPathA(NULL, "DPMITEST.COM", NULL, 0, NULL, NULL) &&
        SearchPathA(NULL, "DOSPRMPT.EXE", NULL, 0, NULL, NULL)) {
        STARTUPINFOA si = { .cb = sizeof si };
        PROCESS_INFORMATION pi;
        DWORD code = 1;
        char cmd[] = "DPMITEST.COM /T";
        if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
            fail(100, "CreateProcess of a DOS program");
        if (WaitForSingleObject(pi.hProcess, 120000) != WAIT_OBJECT_0)
            fail(101, "the DOS program's window did not close");
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        if (code)
            fail(102, "the DOS program's window");
        note("a DOS program with DPMI ran in a DOS window");
    }

    /* the end: destroy and quit */
    int destroyed = got_destroy;
    DestroyWindow(w);
    if (got_destroy != destroyed + 1 || IsWindow(w) || IsWindow(ed))
        fail(40, "DestroyWindow");
    if (IsMenu(bar) || IsMenu(file))
        fail(51, "the window's menu is destroyed with it");
    PostQuitMessage(3);
    MSG m;
    while (GetMessageA(&m, NULL, 0, 0))
        DispatchMessageA(&m);
    if (m.message != WM_QUIT || m.wParam != 3)
        fail(41, "PostQuitMessage");
    if (!testmode)
        demo(inst, sw, sh);
    finish("GUITEST: PASS\r\n", 0);
}
