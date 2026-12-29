/* GUITEST.EXE - a Win32 GUI program for win98rw's USER32.DLL and GDI32.DLL:
 * the screen device, windows and their messages, painting and clipping
 * (checked pixel by pixel), DIB sections and StretchDIBits, posted and
 * sent messages, timers, the shell hook, scroll bars, the EDIT, BUTTON,
 * LISTBOX and COMBOBOX controls, MessageBox closed by a timer pressing Enter, and
 * menus (a menu bar, popups, the keyboard, templates, the system menu),
 * pointers (the animated IDC_WAIT, an .ANI file, start feedback),
 * OLE32's DoDragDrop,
 * a second GUITEST as a child process (/P) with a window of its own, DDE
 * between this one (a DDEML server) and another (/E, the client),
 * one that is ended with its menu open (/M), a
 * failing one (/F) and the box that says so, and a second thread with a
 * window and a message loop; a program that stops responding (/H):
 * SendMessageTimeout, IsHungAppWindow, the queue's share per thread and
 * Close Program (Ctrl+Alt+Del) ending it; and one stuck in a system DLL
 * (/S) that the kernel's watchdog ends on Ctrl+Alt+Del (test mode only).
 * Built with -nostdlib: imports only KERNEL32, USER32 and GDI32.
 * Prints "GUITEST: PASS" to the QEMU debug console (port E9h) and, at the
 * end, to standard output; the exit code is the failed check, 0 = pass.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "guitest/guitest.h"
#include <commctrl.h>
#include "../apps/app.h"

static int imin_(int a, int b) { return a < b ? a : b; }
int len(const char *s) { int n = 0; while (s[n]) n++; return n; }
int same(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a == *b; }

static void finish(const char *s, int code)
{
    debug_out(s);
    /* the screen is in graphics mode: print to the console only at the end */
    DWORD w;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, (DWORD)len(s), &w, NULL);
    ExitProcess((UINT)code);
}

void fail(int n, const char *what)
{
    char b[640];
    wsprintfA(b, "GUITEST: FAIL %d: %s\r\n", n, what);
    finish(b, n);
}

void note(const char *what)
{
    debug_out("GUITEST: ");                    /* a text of any length */
    debug_out(what);
    debug_out("\r\n");
}

/* Local classes belong to a module (H05): one name for two modules of the
 * process, each found by its instance; UnregisterClass names the module
 * and refuses while the class has a window. */
static void test_class_instances(HINSTANCE inst)
{
    static WNDCLASSA wc;                /* static: zero without memset */
    WNDCLASSA got;
    HINSTANCE k32 = GetModuleHandleA("KERNEL32.DLL");
    wc.lpfnWndProc = DefWindowProcA;
    wc.lpszClassName = "GtInstClass";
    wc.hInstance = inst;
    wc.lpszMenuName = "exe";
    if (!RegisterClassA(&wc))
        fail(221, "a local class for the program");
    SetLastError(0);
    if (RegisterClassA(&wc) || GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        fail(222, "the same local class twice");
    wc.hInstance = k32;
    wc.lpszMenuName = "k32";
    if (!RegisterClassA(&wc))
        fail(223, "the same name for another module");
    if (!GetClassInfoA(inst, "GtInstClass", &got) || got.hInstance != inst ||
        !GetClassInfoA(k32, "GtInstClass", &got) || got.hInstance != k32)
        fail(224, "GetClassInfo by the module's instance");
    HWND w = CreateWindowA("GtInstClass", "", 0, 0, 0, 10, 10, NULL, NULL, k32, NULL);
    if (!w || (HINSTANCE)GetClassLongA(w, GCL_HMODULE) != k32)
        fail(225, "CreateWindow with the other module's class");
    SetLastError(0);
    if (UnregisterClassA("GtInstClass", k32) || GetLastError() != ERROR_CLASS_HAS_WINDOWS)
        fail(226, "UnregisterClass of a class with a window");
    DestroyWindow(w);
    if (!UnregisterClassA("GtInstClass", k32))
        fail(227, "UnregisterClass of the other module's class");
    if (!GetClassInfoA(inst, "GtInstClass", &got) || got.hInstance != inst)
        fail(228, "the program's class after the other one went");
    if (!UnregisterClassA("GtInstClass", inst))
        fail(229, "UnregisterClass of the program's class");
    SetLastError(0);
    if (UnregisterClassA("GtInstClass", inst) || GetLastError() != ERROR_CLASS_DOES_NOT_EXIST)
        fail(230, "UnregisterClass of a class that is gone");
    note("local classes by module: PASS");
}

/* Global subclassing: SetClassLong gives BUTTON a window procedure of
 * this program. New buttons here use it, those of another process
 * (GUITEST /G, exit code 0) do not: the address means nothing there. That
 * process also sends a private message to a dialog box here, whose dialog
 * procedure must run in this process. */
static WNDPROC button_proc;
static int button_calls;
static LRESULT CALLBACK sub_button(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    button_calls++;
    return CallWindowProcA(button_proc, h, m, wp, lp);
}

static HWND make_button(void)
{
    return CreateWindowA("BUTTON", "b", WS_POPUP, 0, 0, 40, 20, NULL, NULL, GetModuleHandleA(NULL), NULL);
}

static void class_child_main(void)
{
    HWND b = make_button(), d = FindWindowA("#32770", "GUITEST class test");
    if (!b || !d)
        ExitProcess(1);
    if ((DWORD)GetClassLongA(b, GCL_WNDPROC) < 0x80000000u)
        ExitProcess(2);
    ExitProcess(SendMessageA(d, WM_USER + 700, 1, 0) == 1234 ? 0 : 3);
}

static INT_PTR CALLBACK answer_dlg(HWND d, UINT m, WPARAM wp, LPARAM lp)
{
    if (m != WM_USER + 700)
        return FALSE;
    SetWindowLongA(d, DWL_MSGRESULT, 1234);
    return TRUE;
}

/* a message longer than USER32's log line is shown, not only logged */
static void CALLBACK close_box(HWND h, UINT m, UINT_PTR id, DWORD t)
{
    HWND b = FindWindowA("#32770", "GUITEST long");
    if (b)
        PostMessageA(b, WM_COMMAND, IDCANCEL, 0);
}

static void test_popups(void)
{
    static char text[600];
    for (int i = 0; i < 590; i++)
        text[i] = i % 40 == 39 ? '\n' : 'x';
    UINT_PTR id = SetTimer(NULL, 0, 200, close_box);
    MessageBoxA(NULL, text, "GUITEST long", MB_OKCANCEL);
    KillTimer(NULL, id);
    /* ShowOwnedPopups shows again just what it hid */
    HINSTANCE inst = GetModuleHandleA(NULL);
    HWND o = CreateWindowA("STATIC", "o", WS_POPUP | WS_VISIBLE, 0, 0, 40, 20, NULL, NULL, inst, NULL);
    HWND a = CreateWindowA("STATIC", "a", WS_POPUP | WS_VISIBLE, 0, 0, 20, 20, o, NULL, inst, NULL);
    HWND b = CreateWindowA("STATIC", "b", WS_POPUP, 0, 0, 20, 20, o, NULL, inst, NULL);
    if (!ShowOwnedPopups(o, FALSE) || IsWindowVisible(a) || !IsWindowVisible(o))
        fail(250, "ShowOwnedPopups: hidden");
    if (!ShowOwnedPopups(o, TRUE) || !IsWindowVisible(a) || IsWindowVisible(b))
        fail(251, "ShowOwnedPopups: shown again");
    DestroyWindow(o);
    note("long message box, owned popups: PASS");
}

/* CW_USEDEFAULT as x: y is how a WS_VISIBLE window is shown, unless it is
 * CW_USEDEFAULT too; SetWindowPlacement brings a window back on the screen */
static void test_default_place(void)
{
    HINSTANCE inst = GetModuleHandleA(NULL);
    DWORD style = WS_OVERLAPPED | WS_VISIBLE;
    HWND a = CreateWindowA("STATIC", "a", style, CW_USEDEFAULT, SW_HIDE, 90, 60, NULL, NULL, inst, NULL);
    HWND b = CreateWindowA("STATIC", "b", style, CW_USEDEFAULT, SW_SHOWNOACTIVATE, 90, 60, NULL, NULL, inst, NULL);
    HWND c = CreateWindowA("STATIC", "c", style, CW_USEDEFAULT, CW_USEDEFAULT, 90, 60, NULL, NULL, inst, NULL);
    if (!a || IsWindowVisible(a) || !IsWindowVisible(b) || !IsWindowVisible(c))
        fail(252, "CW_USEDEFAULT: y is the show command");
    WINDOWPLACEMENT p = { sizeof p };
    RECT r;
    if (!GetWindowPlacement(a, &p) || p.showCmd != SW_SHOWNORMAL)
        fail(255, "GetWindowPlacement of a hidden window");
    int off = (int)CW_USEDEFAULT;
    p.showCmd = SW_SHOWNOACTIVATE;
    SetRect(&p.rcNormalPosition, off, off, off + 200, off + 100);
    SetWindowPlacement(a, &p);
    GetWindowRect(a, &r);
    if (r.left < 0 || r.top < 0 || r.right - r.left != 200 || r.bottom - r.top != 100 || !IsWindowVisible(a))
        fail(253, "SetWindowPlacement off the screen");
    SetRect(&p.rcNormalPosition, -50, 10, 150, 110);      /* partly off: as asked */
    SetWindowPlacement(a, &p);
    GetWindowRect(a, &r);
    if (r.left != -50 || r.top != 10)
        fail(254, "SetWindowPlacement partly off the screen");
    DestroyWindow(a);
    DestroyWindow(b);
    DestroyWindow(c);
    note("default place: PASS");
}

static void test_global_subclass(void)
{
    static STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    char line[] = "GUITEST.EXE /G";
    DWORD code = 99;
    HWND a = make_button();
    button_proc = (WNDPROC)SetClassLongA(a, GCL_WNDPROC, (LONG)sub_button);
    if ((WNDPROC)GetClassLongA(a, GCL_WNDPROC) != sub_button || button_calls)
        fail(231, "SetClassLong of BUTTON's window procedure");
    HWND b = make_button();
    if (!b || !button_calls)
        fail(232, "a new button with the class's new procedure");
    HWND d = CreateWindowA("#32770", "GUITEST class test", WS_POPUP, 0, 0, 40, 20, NULL, NULL,
                           GetModuleHandleA(NULL), NULL);
    SetWindowLongA(d, DWL_DLGPROC, (LONG)answer_dlg);
    si.cb = sizeof si;
    if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
        fail(233, "CreateProcess of GUITEST /G");
    while (MsgWaitForMultipleObjects(1, &pi.hProcess, FALSE, 20000, QS_ALLINPUT) == WAIT_OBJECT_0 + 1) {
        MSG msg;
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE))
            DispatchMessageA(&msg);
    }
    DestroyWindow(d);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (code)
        fail(234, code == 3 ? "a private message to another process's dialog" : "a button of another process");
    SetClassLongA(a, GCL_WNDPROC, (LONG)button_proc);
    DestroyWindow(a);
    DestroyWindow(b);
    button_calls = 0;
    b = make_button();
    DestroyWindow(b);
    if (button_calls)
        fail(235, "BUTTON's own procedure put back");
    note("global subclassing stays in the process: PASS");
}

void check_pixel(int n, HDC dc, int x, int y, COLORREF want, const char *what)
{
    COLORREF c = GetPixel(dc, x, y);
    if (c != want) {
        char b[96];
        wsprintfA(b, "%s: pixel %d,%d is %06x, want %06x", what, x, y, (unsigned)c, (unsigned)want);
        fail(n, b);
    }
}

/* let everything queued happen: paints, posted messages */
void pump(void)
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
static void test_depths(HWND w, int testmode)
{
    static const int depth[3] = { 16, 32, 24 };
    DEVMODEA dm;
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    char b[96];
    test_mode_pointer();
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
    /* 3dfx's GLIDE sends an empty one while Half-Life has its own mode */
    static DEVMODEA none;
    HDC now = GetDC(NULL);
    const int bpp = GetDeviceCaps(now, BITSPIXEL);
    if (ChangeDisplaySettingsA(&none, 0) != DISP_CHANGE_BADMODE || GetDeviceCaps(now, BITSPIXEL) != bpp ||
        GetSystemMetrics(SM_CXSCREEN) != sw)
        fail(98, "ChangeDisplaySettingsA of an empty DEVMODE");
    ReleaseDC(NULL, now);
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

static int cb_saw(int code)
{
    for (int i = 0; i < cb_n; i++)
        if (cb_log[i] == code)
            return 1;
    return 0;
}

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
 * ACS_TRANSPARENT shows the background colour the parent sets, not its
 * brush, where the frame has the colour of the clip's first pixel, unless
 * the clip does not say how many colours it has (Half-Life's menu logo) */
static HBRUSH an_red;
static LRESULT CALLBACK an_parent(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_CTLCOLORSTATIC) {
        SetBkColor((HDC)wp, RGB(255, 0, 255));
        return (LRESULT)an_red;
    }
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

/* a 4x2 clip of three frames, 100 ms each, in the temporary folder */
static int anim_file(char *path, int counted)
{
    /* 4x2, bottom up: 0 = black, 1 = blue, 2 = green. Frame 0 all blue,
     * frame 1 one green pixel at (1, bottom), frame 2 two at the top left */
    static const BYTE f0[] = { 4, 1, 0, 0, 4, 1, 0, 1 }, f1[] = { 0, 2, 1, 0, 1, 2, 0, 1 }, f2[] = { 0, 0, 2, 2, 0, 1 };
    struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } fmt = { { sizeof(BITMAPINFOHEADER), 4, 2, 1, 8, BI_RLE8, 0, 0, 0, 3, 0 },
                                                       { { 0, 0, 0, 0 }, { 255, 0, 0, 0 }, { 0, 255, 0, 0 } } };
    static BYTE avih[56], file[2048], movi[128], hdrl[1400], strl[1200];
    const DWORD colours = sizeof fmt.h + (counted ? 3 : 256) * 4;
    if (!counted)
        fmt.h.biClrUsed = 0;
    put32(avih, 100000);
    int n = 0, m = 0;
    memcpy(hdrl, "hdrl", 4);
    n = 4 + avi_chunk(hdrl + 4, "avih", avih, sizeof avih);
    memcpy(strl, "strl", 4);
    int sn = 4 + avi_chunk(strl + 4, "strf", &fmt, colours);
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
    GetTempPathA(MAX_PATH - 16, path);
    lstrcatA(path, "GTANIM.AVI");
    HANDLE fh = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    DWORD wr = 0;
    int ok = fh != INVALID_HANDLE_VALUE && WriteFile(fh, file, (DWORD)len, &wr, NULL) && wr == (DWORD)len;
    if (fh != INVALID_HANDLE_VALUE)
        CloseHandle(fh);
    return ok;
}

static void test_animate(HINSTANCE inst)
{
    char path[MAX_PATH];
    int ok = anim_file(path, 1);
    HMODULE cc = LoadLibraryA("COMCTL32.DLL");
    void (WINAPI *init)(void) = cc ? (void (WINAPI *)(void))(void *)GetProcAddress(cc, "InitCommonControls") : NULL;
    if (init)
        init();
    an_red = CreateSolidBrush(RGB(255, 0, 0));
    WNDCLASSA wc = { 0, an_parent, 0, 0, inst, NULL, NULL, NULL, NULL, "GTANPAR" };
    RegisterClassA(&wc);
    HWND p = CreateWindowExA(WS_EX_TOPMOST, "GTANPAR", "", WS_POPUP | WS_VISIBLE, 0, 0, 40, 20, NULL, NULL, inst, NULL);
    for (int tr = 0; ok && tr < 3; tr++) {   /* 2: transparent, no number of colours */
        ok = anim_file(path, tr < 2);
        HWND a = CreateWindowExA(0, ANIMATE_CLASSA, "", WS_CHILD | WS_VISIBLE | (tr ? ACS_TRANSPARENT : 0), 0, 0, 4, 2, p, NULL, inst, NULL);
        ok &= a && SendMessageA(a, ACM_OPENA, 0, (LPARAM)path) && SendMessageA(a, ACM_PLAY, 1, MAKELONG(2, 2));
        SendMessageA(a, ACM_STOP, 0, 0);
        InvalidateRect(a, NULL, FALSE);
        UpdateWindow(a);
        HDC dc = GetDC(a);
        COLORREF top0 = GetPixel(dc, 0, 0), top2 = GetPixel(dc, 2, 0), bot0 = GetPixel(dc, 0, 1), bot1 = GetPixel(dc, 1, 1);
        ReleaseDC(a, dc);
        COLORREF blue = tr == 1 ? RGB(255, 0, 255) : RGB(0, 0, 255);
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

/* SysAnimate32 plays on a thread of its own unless ACS_TIMER: the
 * program's queue holds no WM_TIMER of the control, so PeekMessage finds
 * it empty and MFC's idle-time work runs (Half-Life starts its game from
 * there), while the frames still change on the screen. With ACS_TIMER
 * the window's thread gets the control's WM_TIMER. */
static void test_animate_thread(HINSTANCE inst)
{
    char path[MAX_PATH];
    int ok = anim_file(path, 1);
    an_red = CreateSolidBrush(RGB(255, 0, 0));
    WNDCLASSA wc = { 0, an_parent, 0, 0, inst, NULL, NULL, NULL, NULL, "GTANTHR" };
    RegisterClassA(&wc);
    HWND p = CreateWindowExA(WS_EX_TOPMOST, "GTANTHR", "", WS_POPUP | WS_VISIBLE, 0, 0, 40, 20, NULL, NULL, inst, NULL);
    for (int tm = 0; ok && tm < 2; tm++) {
        HWND a = CreateWindowExA(0, ANIMATE_CLASSA, "", WS_CHILD | WS_VISIBLE | (tm ? ACS_TIMER : 0), 0, 0, 4, 2, p, NULL, inst, NULL);
        ok &= a && SendMessageA(a, ACM_OPENA, 0, (LPARAM)path) && SendMessageA(a, ACM_PLAY, (WPARAM)-1, MAKELONG(0, -1));
        int timers = 0, empty = 0, green = 0, blue = 0;
        DWORD t0 = GetTickCount();
        while (ok && GetTickCount() - t0 < 700) {
            MSG m;
            if (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
                if (m.message == WM_TIMER && m.hwnd == a)
                    timers++;
                DispatchMessageA(&m);
                continue;
            }
            empty++;
            HDC dc = GetDC(a);
            COLORREF c = GetPixel(dc, 0, 0);
            ReleaseDC(a, dc);
            green += c == RGB(0, 255, 0);
            blue += c == RGB(0, 0, 255);
            Sleep(10);
        }
        SendMessageA(a, ACM_STOP, 0, 0);
        ok &= green && blue;                    /* frames 2 and 0 seen */
        ok &= tm ? timers > 0 : timers == 0 && empty > 0;
        DestroyWindow(a);
    }
    DestroyWindow(p);
    UnregisterClassA("GTANTHR", inst);
    DeleteObject(an_red);
    DeleteFileA(path);
    if (!ok)
        fail(210, "SysAnimate32 plays on its own thread, on the window's timer with ACS_TIMER");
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

/* TAPI32.DLL without a telephony device, as Windows 98 SE without a
 * modem: the program registers, there are no lines, a device number or a
 * line handle is wrong, and lineShutdown takes the handle once */
static void WINAPI tapi_cb(DWORD dev, DWORD msg, DWORD inst, DWORD a, DWORD b, DWORD c) { }

static void test_tapi(void)
{
    HMODULE m = LoadLibraryA("TAPI32.DLL");
    if (!m) { fail(241, "TAPI32.DLL"); return; }
    DWORD (WINAPI *init)(HANDLE *, HINSTANCE, void *, LPCSTR, DWORD *) =
        (DWORD (WINAPI *)(HANDLE *, HINSTANCE, void *, LPCSTR, DWORD *))(void *)GetProcAddress(m, "lineInitialize");
    DWORD (WINAPI *down)(HANDLE) = (DWORD (WINAPI *)(HANDLE))(void *)GetProcAddress(m, "lineShutdown");
    DWORD (WINAPI *caps)(HANDLE, DWORD, DWORD, DWORD, void *) =
        (DWORD (WINAPI *)(HANDLE, DWORD, DWORD, DWORD, void *))(void *)GetProcAddress(m, "lineGetDevCaps");
    DWORD (WINAPI *hang)(HANDLE) = (DWORD (WINAPI *)(HANDLE))(void *)GetProcAddress(m, "lineClose");
    DWORD room[64] = { sizeof room }, lines = 99;
    HANDLE app = NULL;
    if (!init || !down || !caps || !hang) { fail(241, "TAPI32.DLL exports"); return; }
    if (hang(NULL) != 0x80000050)           /* LINEERR_UNINITIALIZED */
        fail(241, "lineClose before lineInitialize");
    if (init(&app, GetModuleHandleA(NULL), (void *)tapi_cb, "GUITEST", &lines) || !app || lines)
        fail(241, "lineInitialize: registered, no lines");
    /* LINEERR_BADDEVICEID, LINEERR_INVALLINEHANDLE */
    if (caps(app, 0, 0x10004, 0, room) != 0x80000002 || hang(NULL) != 0x8000002B)
        fail(241, "lineGetDevCaps and lineClose without a line");
    if (down(app) || (int)down(app) >= 0)
        fail(241, "lineShutdown takes the handle once");
    FreeLibrary(m);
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
    if (!IsClipboardFormatAvailable(CF_TEXT) || GetClipboardData(CF_TEXT))
        fail(128, "published text is available but reading it needs OpenClipboard");
    if (!OpenClipboard(w))
        fail(128, "reopen the clipboard for the owner");
    /* Unicode is still available when a program supplies it explicitly. */
    HGLOBAL u = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, 16);
    WCHAR *wp = u ? GlobalLock(u) : NULL;
    if (!wp)
        fail(128, "allocate Unicode text");
    wp[0] = 0x416;
    wp[1] = 0;
    GlobalUnlock(u);
    if (!SetClipboardData(CF_UNICODETEXT, u) || !CloseClipboard() || !OpenClipboard(w))
        fail(128, "publish Unicode text");
    HANDLE copy = GetClipboardData(CF_UNICODETEXT);
    wp = copy ? GlobalLock(copy) : NULL;
    if (!wp || wp[0] != 0x416 || wp[1])
        fail(128, "explicit Unicode clipboard text");
    GlobalUnlock(copy);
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

static void test_edit_codes(HWND parent, HINSTANCE inst)
{
    for (int i = 0; i < 4; i++) {
        DWORD style = (i & 1 ? ES_MULTILINE : 0) | (i & 2 ? ES_WANTRETURN : 0);
        HWND ed = CreateWindowExA(0, "Edit", "", WS_CHILD | style, 0, 0, 100, 60, parent, NULL, inst, NULL);
        MSG key = { 0 };
        key.hwnd = ed;
        key.message = WM_CHAR;
        key.wParam = VK_TAB;
        LRESULT code = DLGC_WANTCHARS | DLGC_HASSETSEL | DLGC_WANTARROWS;
        if (style & ES_MULTILINE)
            code |= DLGC_WANTALLKEYS;
        if (!ed || SendMessageA(ed, WM_GETDLGCODE, 0, 0) != code ||
            SendMessageA(ed, WM_GETDLGCODE, VK_TAB, (LPARAM)&key) != code)
            fail(32, "EDIT dialog code");
        if (!IsDialogMessageA(parent, &key) || GetWindowTextLengthA(ed))
            fail(32, "dialog Tab in EDIT");
        key.wParam = VK_RETURN;
        if (!IsDialogMessageA(parent, &key))
            fail(32, "dialog Enter in EDIT");
        char text[8];
        GetWindowTextA(ed, text, sizeof text);
        if (!same(text, i == 3 ? "\r\n" : ""))
            fail(32, "EDIT dialog Enter and ES_WANTRETURN");
        DestroyWindow(ed);
    }
}

/* a multi-line EDIT without ES_AUTOHSCROLL breaks lines after a blank; with
 * it they stay whole. The numbers hold on Windows 98 SE too. */
static void test_edit_wrap(HWND parent, HINSTANCE inst)
{
    static const char text[] = "aaaa bbbb cccc dddd\r\nee";
    HDC dc = GetDC(parent);
    HGDIOBJ of = SelectObject(dc, GetStockObject(ANSI_FIXED_FONT));
    SIZE sz;
    GetTextExtentPoint32A(dc, "aaaa bbbb", 9, &sz);
    SelectObject(dc, of);
    ReleaseDC(parent, dc);
    for (int hs = 0; hs < 2; hs++) {
        HWND ed = CreateWindowExA(0, "Edit", "", WS_CHILD | ES_MULTILINE | (hs ? ES_AUTOHSCROLL : 0), 0, 0,
                                  sz.cx + sz.cx / 3, sz.cy * 8, parent, NULL, inst, NULL);
        SendMessageA(ed, WM_SETFONT, (WPARAM)GetStockObject(ANSI_FIXED_FONT), 0);
        SetWindowTextA(ed, text);
        int n = (int)SendMessageA(ed, EM_GETLINECOUNT, 0, 0), i1 = (int)SendMessageA(ed, EM_LINEINDEX, 1, 0);
        int i2 = (int)SendMessageA(ed, EM_LINEINDEX, 2, 0), l0 = (int)SendMessageA(ed, EM_LINELENGTH, 0, 0);
        int at = (int)SendMessageA(ed, EM_LINEFROMCHAR, 16, 0);
        char ln[40];
        *(WORD *)ln = sizeof ln - 1;
        ln[SendMessageA(ed, EM_GETLINE, 1, (LPARAM)ln)] = 0;
        if (hs ? n != 2 || i1 != 21 || i2 != -1 || l0 != 19 || at != 0 || !same(ln, "ee")
               : n != 3 || i1 != 10 || i2 != 21 || l0 != 10 || at != 1 || !same(ln, "cccc dddd")) {
            char why[160];
            wsprintfA(why, "EDIT lines, autohscroll %d: %d lines, 1 at %d, 2 at %d, length %d, line of 16: %d, \"%s\"", hs, n, i1,
                      i2, l0, at, ln);
            fail(239, why);
        }
        if (GetWindowTextLengthA(ed) != (int)sizeof text - 1)
            fail(239, "a broken line leaves the text alone");
        if (!hs) {                              /* wider: everything fits */
            SetWindowPos(ed, NULL, 0, 0, sz.cx * 3, sz.cy * 8, SWP_NOMOVE | SWP_NOZORDER);
            if (SendMessageA(ed, EM_GETLINECOUNT, 0, 0) != 2)
                fail(239, "EDIT lines after WM_SIZE");
        }
        DestroyWindow(ed);
    }
}

/* the button Enter presses has the BS_DEFPUSHBUTTON style */
static BOOL CALLBACK defbtn_proc(HWND d, UINT m, WPARAM wp, LPARAM lp)
{
    return m == WM_INITDIALOG;
}
static int setdef_depth, setdef_deep;
static int btn_type(HWND d, int id) { return (int)(GetWindowLongA(GetDlgItem(d, id), GWL_STYLE) & 0xF); }

/* sets the default button again for every message, as Wine's msg test does:
 * setting it must not ask the dialog itself anything */
static LRESULT CALLBACK setdef_proc(HWND d, UINT m, WPARAM wp, LPARAM lp)
{
    if (setdef_depth < 50) {
        setdef_depth++;
        DefDlgProcA(d, DM_SETDEFID, IDOK, 0);
        setdef_depth--;
    } else
        setdef_deep = 1;
    return DefDlgProcA(d, m, wp, lp);
}

static void test_default_button(HWND parent, HINSTANCE inst)
{
    /* 2 (first in the tab order) and 1, the default button */
    static const struct { DWORD st, ex; WORD n; short x, y, cx, cy; WORD menu, cls, title;
        struct __attribute__((packed)) { DWORD st, ex; short x, y, cx, cy; WORD id, c0, c1, t, extra; } __attribute__((aligned(4))) i[2];
    } __attribute__((packed, aligned(4))) t = {
        WS_POPUP | WS_CAPTION, 0, 2, 0, 0, 100, 40, 0, 0, 0, {
        { WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 50, 5, 40, 14, IDCANCEL, 0xFFFF, 0x80, 0, 0 },
        { WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, 0, 5, 5, 40, 14, IDOK, 0xFFFF, 0x80, 0, 0 } } };
    HWND d = CreateDialogIndirectParamA(inst, (LPCDLGTEMPLATEA)&t, parent, defbtn_proc, 0);
    if (!d)
        fail(240, "CreateDialogIndirectParam");
    ShowWindow(d, SW_SHOW);
    if (GetFocus() != GetDlgItem(d, IDCANCEL) || btn_type(d, IDCANCEL) != BS_DEFPUSHBUTTON || btn_type(d, IDOK) != BS_PUSHBUTTON)
        fail(240, "the focused button is drawn as the default one");
    MSG k = { GetFocus(), WM_KEYDOWN, VK_TAB, 0x000F0001, 0, { 0, 0 } };
    IsDialogMessageA(d, &k);
    if (GetFocus() != GetDlgItem(d, IDOK) || btn_type(d, IDCANCEL) != BS_PUSHBUTTON || btn_type(d, IDOK) != BS_DEFPUSHBUTTON)
        fail(240, "Tab moves the default look");
    SetWindowLongA(d, GWL_WNDPROC, (LONG)setdef_proc);
    if (SendMessageA(d, DM_GETDEFID, 0, 0) != MAKELONG(IDOK, DC_HASDEFID) || setdef_deep)
        fail(240, "DM_SETDEFID sends the dialog messages");
    DestroyWindow(d);
}

static HWND test_edit(HWND w, HINSTANCE inst)
{
    test_edit_codes(w, inst);
    test_edit_wrap(w, inst);
    test_default_button(w, inst);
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
    return ed;
}

/* the three COMBOBOX styles, with the keyboard and a mouse on the list */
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
    if (!SendMessageA(cl, CB_GETDROPPEDSTATE, 0, 0) || !cb_saw(CBN_DROPDOWN) || !GetCapture() || GetCapture() == cl)
        fail(77, "COMBOBOX drop-down");
    int ih = (int)SendMessageA(cl, CB_GETITEMHEIGHT, 0, 0);
    LPARAM it = MAKELPARAM(10, ih + ih / 2);        /* item 1 in the list, which has the mouse */
    HWND list = GetCapture();
    SendMessageA(list, WM_MOUSEMOVE, 0, it);
    SendMessageA(list, WM_LBUTTONDOWN, MK_LBUTTON, it);
    SendMessageA(list, WM_LBUTTONUP, 0, it);
    if (SendMessageA(cl, CB_GETDROPPEDSTATE, 0, 0) || SendMessageA(cl, CB_GETCURSEL, 0, 0) != 1 ||
        !cb_saw(CBN_SELENDOK) || !cb_saw(CBN_SELCHANGE) || cb_log[cb_n - 1] != CBN_SELCHANGE || GetCapture())
        fail(77, "COMBOBOX choosing from the list");
    cb_n = 0;
    SendMessageA(cl, CB_SHOWDROPDOWN, TRUE, 0);
    SendMessageA(cl, WM_KEYDOWN, VK_DOWN, 0);
    int moved = (int)SendMessageA(cl, CB_GETCURSEL, 0, 0);
    SendMessageA(cl, WM_KEYDOWN, VK_ESCAPE, 0);
    /* what a key selected was told and stays */
    if (moved != 2 || SendMessageA(cl, CB_GETDROPPEDSTATE, 0, 0) || SendMessageA(cl, CB_GETCURSEL, 0, 0) != 2 ||
        !cb_saw(CBN_SELENDCANCEL) || !cb_saw(CBN_SELCHANGE))
        fail(78, "COMBOBOX cancelled with Esc");
    pump();

    /* CBS_DROPDOWN: an EDIT that the arrows fill from the list */
    HWND cd = CreateWindowExA(0, "ComboBox", "start", WS_CHILD | WS_VISIBLE | CBS_DROPDOWN | CBS_AUTOHSCROLL,
                              270, 40, 100, 100, w, (HMENU)14, inst, NULL);
    HWND ed = GetWindow(cd, GW_CHILD);
    SendMessageA(cd, CB_ADDSTRING, 0, (LPARAM)"one");
    SendMessageA(cd, CB_ADDSTRING, 0, (LPARAM)"two");
    GetWindowTextA(cd, tx, sizeof tx);
    if (!ed || !same(tx, ""))            /* the window's title is not the edit's text */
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
    if (sel != 1 || !same(tx, "beta") || wr.bottom - wr.top != 100 || !SendMessageA(cs, CB_GETDROPPEDSTATE, 0, 0))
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

static HHOOK all_hook;
static volatile int hook_keys;

static LRESULT CALLBACK count_keys(int code, WPARAM wp, LPARAM lp)
{
    if (code < 0)
        return CallNextHookEx(all_hook, code, wp, lp);
    hook_keys++;
    return 1;
}

static DWORD WINAPI hook_thread(void *events)
{
    HANDLE *e = events;
    all_hook = SetWindowsHookExA(WH_KEYBOARD, count_keys, NULL, 0);
    SetEvent(e[0]);
    WaitForSingleObject(e[1], 20000);
    UnhookWindowsHookEx(all_hook);
    return 0;
}

void __stdcall start(void)
{
    for (const char *c = GetCommandLineA(); *c; c++)
        if (c[0] == '/' && (c[1] | 0x20) == 'p')
            child_main(GetModuleHandleA(NULL));
    for (const char *c = GetCommandLineA(); *c; c++)
        if (c[0] == '/' && (c[1] | 0x20) == 'l')
            launcher_main();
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
        if (c[0] == '/' && (c[1] | 0x20) == 'g')
            class_child_main();
    for (const char *c = GetCommandLineA(); *c; c++)
        if (c[0] == '/' && (c[1] | 0x20) == 'f')
            *(volatile int *)0xB0000010 = 1;     /* no handler: the failure box */
    for (const char *c = GetCommandLineA(); *c; c++)
        if (c[0] == '/' && (c[1] | 0x20) == 'm')
            menu_child_main();
    note("Win32 GUI program running");
    HINSTANCE inst = GetModuleHandleA(NULL);
    int testmode = 0, edit_only = 0;
    for (const char *c = GetCommandLineA(); *c; c++)
        if (c[0] == '/' && (c[1] | 0x20) == 't')
            testmode = 1;
        else if (c[0] == '/' && !lstrcmpiA(c, "/C:edit"))
            edit_only = 1;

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
    if (testmode && !edit_only) {
        test_pixel_colours(sdc);
        test_inverting(sdc);
        test_other_colours(sdc);
        test_dib_words(sdc);
        test_palette_windows();
        test_copy_around();
        test_screen_copies();
        test_rounded_shapes(sdc);
        test_stretch16(sdc);
        test_stretch8(sdc);
        test_comb(sdc);
        test_mixes(sdc);
        test_stretch_rows(sdc);
        test_from8(sdc);
        test_small_mixes(sdc);
        test_text24(sdc);
        test_rows16(sdc);
        test_dib_rows(sdc);
        test_brush_fills(sdc);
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

    if (!edit_only)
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
    if (edit_only) {
        test_edit(w, inst);
        test_edits(w);
        test_fields();
        test_field_menu();
        test_clicks();
        DestroyWindow(w);
        finish("GUITEST: EDIT: PASS\r\n", 0);
    }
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
    /* lowered in place: the first is above it now and repaints; once under
     * it, lowering again draws nothing; raised, it is seen again */
    got_paint = 0;
    SetWindowPos(w2, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE);
    pump();
    if (!got_paint)
        fail(236, "repaint over a lowered window");
    sdc = GetDC(NULL);
    check_pixel(237, sdc, p.x + 12, p.y + 12, RED, "over the lowered window");
    got_paint = 0;
    SetWindowPos(w2, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE);
    SetWindowPos(w2, HWND_TOP, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE);
    pump();
    if (got_paint)
        fail(238, "a repaint nothing asked for");
    check_pixel(239, sdc, p.x + 12, p.y + 12, GetSysColor(COLOR_BTNFACE), "raised again");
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
    HWND ed = test_edit(w, inst);
    char tx[32];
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
    if (DlgDirSelectExA(w, tx, sizeof tx, 12) || !same(tx, "charlie."))
        fail(274, "DlgDirSelectEx: a name without an extension");
    /* a mouse move that PeekMessage leaves in the queue stays new */
    POINT was, in = { 5, 200 };
    MSG seen;
    GetCursorPos(&was);
    ClientToScreen(w, &in);
    pump();
    SetCursorPos(in.x, in.y);
    if (PeekMessageA(&seen, w, WM_MOUSEMOVE, WM_MOUSEMOVE, PM_NOREMOVE) &&
        !(LOWORD(GetQueueStatus(QS_MOUSEMOVE)) & QS_MOUSEMOVE))
        fail(275, "a mouse move left in the queue");
    SetCursorPos(was.x, was.y);
    pump();
    test_combo(w, inst);
    test_props(w);
    test_last_popup();
    test_lock_update();
    test_show_erase(inst);
    test_animate(inst);
    test_animate_thread(inst);
    test_halftone();
    test_mpr();
    test_tapi();
    test_cursors();
    test_dragdrop(w);
    test_win98_extras(w);
    test_formats();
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
    /* SHELL32 59, the installers' question about a restart (ANSI) */
    HMODULE shell = LoadLibraryA("SHELL32.DLL");   /* not on every test disk */
    if (shell) {
        int (WINAPI *restart)(HWND, LPCSTR, DWORD) =
            (int (WINAPI *)(HWND, LPCSTR, DWORD))(void *)GetProcAddress(shell, (LPCSTR)59);
        if (!restart)
            fail(53, "RestartDialog missing");
        SetTimer(NULL, 0, 100, press_n);
        r = restart(w, "GUITEST: ", EWX_REBOOT);
        KillTimer(NULL, mb_fallback);
        if (r != IDNO)
            fail(53, "RestartDialog");
        FreeLibrary(shell);
    }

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
    /* Alt+F selects Open; Down x2 (the separator is skipped), Enter: File > Exit */
    PostMessageA(w, WM_SYSCHAR, 'f', 1 << 29);
    PostMessageA(w, WM_KEYDOWN, VK_DOWN, 0);
    PostMessageA(w, WM_KEYDOWN, VK_DOWN, 0);
    PostMessageA(w, WM_KEYDOWN, VK_RETURN, 0);
    pump();
    if (got_command != 203)
        fail(46, "menu bar from the keyboard");
    /* the same by keys that are all pressed at once: a character comes before the keys after it */
    static const BYTE keys[] = { VK_MENU, 'F', 'F', VK_MENU, VK_DOWN, VK_DOWN, VK_DOWN, VK_DOWN, VK_RETURN, VK_RETURN };
    static const BYTE ups[] = { 0, 0, 1, 1, 0, 1, 0, 1, 0, 1 };
    got_command = 0;
    for (unsigned i = 0; i < sizeof keys; i++)
        keybd_event(keys[i], 0, ups[i] ? KEYEVENTF_KEYUP : 0, 0);
    pump();
    if (got_command != 203)
        fail(46, "menu bar by keybd_event");
    /* SPI_SETSCREENSAVERRUNNING keeps Alt+Tab from the user (SCRPROBE /K) and answers what was set before */
    static const char *const locks[] = { "first lock", "second lock", "unlock" };
    for (int i = 0; i < 3; i++) {
        BOOL was = 7;
        if (!SystemParametersInfoA(SPI_SETSCREENSAVERRUNNING, i < 2, &was, 0) || was != (i > 0))
            fail(284, locks[i]);
    }
    /* a keyboard hook for every thread, set by another one, eats this thread's keys (Need for Speed II SE) */
    HANDLE ends = CreateEventA(NULL, FALSE, FALSE, NULL), set = CreateEventA(NULL, FALSE, FALSE, NULL);
    HANDLE both[2] = { set, ends };
    DWORD hooker_id;
    HANDLE hooker = CreateThread(NULL, 0, hook_thread, both, 0, &hooker_id);
    if (WaitForSingleObject(set, 5000))
        fail(285, "the hook's thread");
    keybd_event('H', 0x23, 0, 0);
    keybd_event('H', 0x23, KEYEVENTF_KEYUP, 0);
    pump();
    if (hook_keys < 2)
        fail(285, "a keyboard hook of another thread");
    SetEvent(ends);
    WaitForSingleObject(hooker, 5000);
    CloseHandle(hooker);
    CloseHandle(set);
    CloseHandle(ends);
    /* a popup: Enter on the grayed item ends the menu with nothing; then Exit */
    PostMessageA(w, WM_KEYDOWN, VK_DOWN, 0);
    PostMessageA(w, WM_KEYDOWN, VK_DOWN, 0);
    PostMessageA(w, WM_KEYDOWN, VK_RETURN, 0);
    if (TrackPopupMenu(file, TPM_RETURNCMD, 100, 100, 0, w, NULL) != 0)
        fail(47, "TrackPopupMenu, a grayed item");
    PostMessageA(w, WM_KEYDOWN, VK_DOWN, 0);
    PostMessageA(w, WM_KEYDOWN, VK_DOWN, 0);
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
    test_class_instances(inst);
    test_global_subclass();
    test_popups();
    test_default_place();
    test_processes(inst);
    test_dde();
    test_fault();
    test_threads(inst, w);
    test_sends();
    test_turns();
    test_defer();
    test_dialogs();
    test_lists();
    test_paints();
    test_scrolls();
    test_edits(w);
    test_fields();
    test_field_menu();
    test_clicks();
    test_states();
    test_texts();
    test_commctl();
    test_pager();
    test_frames(w);
    test_titles();
    test_listview();
    test_ccevents();
    test_toolkeys();
    test_smallctl();
    test_typing();
    test_hotkeys();
    test_tabsizes();
    test_framectl();
    test_scrolbar();
    test_combolook();
    test_params();
    test_updates();
    test_moves();
    test_saves();
    test_mdi();
    test_strange(w);
    test_layers();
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

        /* a DOS window at its prompt leaves the processor to a program that
         * looks for messages between its steps, as FM does in a copy; it
         * took a whole time slice (50 ms) each time */
        char shell[] = "COMMAND.COM";
        if (SearchPathA(NULL, shell, NULL, 0, NULL, NULL)) {
            MSG pm;
            if (!CreateProcessA(NULL, shell, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
                fail(103, "CreateProcess of COMMAND.COM");
            Sleep(2000);
            DWORD t0 = GetTickCount();
            for (int i = 0; i < 40; i++)
                while (PeekMessageA(&pm, NULL, 0, 0, PM_REMOVE))
                    DispatchMessageA(&pm);
            t0 = GetTickCount() - t0;
            /* "exit" ends it: a DOS machine outlives a killed window */
            HWND dw = FindWindowA("W98RW_DosPrompt", NULL);
            for (const char *k = "EXIT\r"; *k; k++) {
                LPARAM code = 1 | (LPARAM)MapVirtualKeyA((UINT)*k, 0) << 16;
                PostMessageA(dw, WM_KEYDOWN, (WPARAM)*k, code);
                PostMessageA(dw, WM_KEYUP, (WPARAM)*k, code | (LPARAM)0xC0000000);
                Sleep(100);
            }
            if (WaitForSingleObject(pi.hProcess, 20000) != WAIT_OBJECT_0)
                fail(105, "COMMAND.COM did not end");
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            if (t0 > 1000)
                fail(104, "a DOS window at its prompt holds the others up");
            note("a DOS window at its prompt takes no time from the others");
        }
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
