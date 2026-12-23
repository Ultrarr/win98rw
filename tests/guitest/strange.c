/* SPDX-License-Identifier: GPL-2.0-or-later
 * Unusual requests that Wine's tests make and that ended the program, or
 * never came back, before H01 (docs/testing/win32.md#wine-system-dll-entries). */
#include "guitest.h"
#include <commctrl.h>

/* an MDI child made by CreateWindowEx itself, WS_EX_MDICHILD */
static void mdi_child(HWND parent)
{
    CLIENTCREATESTRUCT cc = { NULL, 1000 };
    HINSTANCE inst = GetModuleHandleA(NULL);
    WNDCLASSA wc = { 0 };
    wc.lpfnWndProc = DefMDIChildProcA;
    wc.hInstance = inst;
    wc.lpszClassName = "StrangeMdi";
    RegisterClassA(&wc);
    HWND cl = CreateWindowExA(0, "MDICLIENT", NULL, WS_CHILD | WS_VISIBLE, 0, 0, 200, 150, parent, NULL, inst, &cc);
    HWND a = CreateWindowExA(WS_EX_MDICHILD, "StrangeMdi", "a", WS_MAXIMIZE, 0, 0, 80, 60, cl, NULL, inst, NULL);
    HWND b = CreateWindowExA(WS_EX_MDICHILD, "StrangeMdi", "b", WS_MAXIMIZE, 0, 0, 80, 60, cl, NULL, inst, NULL);
    if (!cl || !a || !b || GetParent(a) != cl || !(GetWindowLongA(b, GWL_STYLE) & WS_CHILD) ||
        (HWND)SendMessageA(cl, WM_MDIGETACTIVE, 0, 0) != b)
        fail(256, "MDI children made with WS_EX_MDICHILD");
    SendMessageA(cl, WM_MDIDESTROY, (WPARAM)b, 0);
    if (IsWindow(b) || (HWND)SendMessageA(cl, WM_MDIGETACTIVE, 0, 0) != a)
        fail(256, "the MDI child left");
    DestroyWindow(cl);
    UnregisterClassA("StrangeMdi", inst);
}

/* the memory of a multi-line EDIT control: read, and given */
static void edit_handle(HWND parent)
{
    HWND e = CreateWindowExA(0, "Edit", "one", WS_CHILD | ES_MULTILINE, 0, 0, 100, 50, parent, NULL,
                             GetModuleHandleA(NULL), NULL);
    HLOCAL m = (HLOCAL)SendMessageA(e, EM_GETHANDLE, 0, 0);
    const char *t = m ? LocalLock(m) : NULL;
    if (!t || !same(t, "one"))
        fail(257, "EM_GETHANDLE");
    LocalUnlock(m);
    HLOCAL n = LocalAlloc(LMEM_MOVEABLE | LMEM_ZEROINIT, 64);
    lstrcpyA(LocalLock(n), "two\r\nthree");
    LocalUnlock(n);
    LocalFree(m);
    SendMessageA(e, EM_SETHANDLE, (WPARAM)n, 0);
    char b[32];
    GetWindowTextA(e, b, sizeof b);
    if (!same(b, "two\r\nthree") || SendMessageA(e, EM_GETLINECOUNT, 0, 0) != 2)
        fail(257, "EM_SETHANDLE");
    /* the documented way: the old memory is freed first, and the new block
     * can be a smaller one in the same place */
    LocalFree(n);
    volatile char *u = LocalAlloc(LMEM_FIXED, 24);
    volatile char *v = LocalAlloc(LMEM_FIXED, 24);
    for (int i = 0; i < 24; i++)
        u[i] = 'x', v[i] = 'y';
    u[5] = 0;
    SendMessageA(e, EM_SETHANDLE, (WPARAM)u, 0);
    BOOL whole = SendMessageA(e, WM_GETTEXTLENGTH, 0, 0) == 5;
    for (int i = 0; i < 24; i++)
        whole = whole && v[i] == 'y' && (i == 5 || u[i] == 'x');
    LocalFree((HLOCAL)v);
    if (!whole)
        fail(257, "EM_SETHANDLE after the old memory is freed");
    DestroyWindow(e);
}

static void shell_window(void)
{
    HINSTANCE inst = GetModuleHandleA(NULL);
    BOOL (WINAPI *set)(HWND) = (BOOL (WINAPI *)(HWND))GetProcAddress(GetModuleHandleA("USER32.DLL"), "SetShellWindow");
    HWND a = CreateWindowExA(0, "STATIC", "a", WS_POPUP, 0, 0, 9, 9, NULL, NULL, inst, NULL);
    HWND b = CreateWindowExA(0, "STATIC", "b", WS_POPUP, 0, 0, 9, 9, NULL, NULL, inst, NULL);
    if (!set || !set(a) || GetShellWindow() != a || set(b) || GetWindow(a, GW_HWNDNEXT))
        fail(258, "SetShellWindow");
    SetWindowPos(a, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetWindowPos(b, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    if (GetWindow(a, GW_HWNDNEXT) || GetWindow(b, GW_HWNDNEXT) != a)
        fail(258, "the shell's window stays at the bottom");
    DestroyWindow(a);
    if (GetShellWindow() == a || !set(b) || !set(NULL))
        fail(258, "the shell's window is gone");
    DestroyWindow(b);
}

/* the desktop window is everybody's: no program hides or changes it */
static void desktop_window(void)
{
    HWND d = GetDesktopWindow();
    LONG style = GetWindowLongA(d, GWL_STYLE);
    ShowWindow(d, SW_HIDE);
    SetWindowLongA(d, GWL_STYLE, 0);
    EnableWindow(d, FALSE);
    if (GetWindowLongA(d, GWL_STYLE) != style)
        fail(264, "a program changed the desktop window");
}

/* it came back only at a mouse message, which may never come */
static void drag(HWND parent)
{
    POINT p = { 0, 0 };
    BYTE keys[256], held[256];
    int dx = GetSystemMetrics(SM_CXDRAG);
    if (DragDetect(parent, p))
        fail(259, "DragDetect with no button held");
    HWND w = CreateWindowExA(0, "STATIC", "", WS_POPUP, 100, 100, 50, 50, NULL, NULL, GetModuleHandleA(NULL), NULL);
    GetKeyboardState(keys);
    CopyMemory(held, keys, sizeof held);
    held[VK_LBUTTON] = 0x80;
    SetKeyboardState(held);
    PostMessageA(w, WM_MOUSEMOVE, MK_LBUTTON, dx);
    BOOL out = DragDetect(w, p);
    PostMessageA(w, WM_MOUSEMOVE, MK_LBUTTON, dx - 1);
    PostMessageA(w, WM_LBUTTONUP, 0, 0);
    BOOL in = DragDetect(w, p);
    SetKeyboardState(keys);
    if (!out || in)
        fail(259, "DragDetect: the place is in the window's client area");
    DestroyWindow(w);
}

/* BMP files that promise more than they have */
static void bad_bitmaps(void)
{
    static const char name[] = "C:\\STRANGE.BMP";
    struct { BITMAPINFOHEADER h; RGBQUAD c[2]; BYTE bits[4]; } d = { { sizeof d.h, 32, 64, 1, 1, 0, 0, 0, 0, 0, 0 }, { { 0 } }, { 0 } };
    for (int i = 0; i < 2; i++) {
        BITMAPFILEHEADER f = { 0x4D42, sizeof f + sizeof d, 0, 0, sizeof f + sizeof d - 4 };
        DWORD n;
        d.h.biClrUsed = i ? 0x40000000 : 0;
        HANDLE h = CreateFileA(name, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        WriteFile(h, &f, sizeof f, &n, NULL);
        WriteFile(h, &d, sizeof d, &n, NULL);
        CloseHandle(h);
        HBITMAP b = LoadImageA(NULL, name, IMAGE_BITMAP, 0, 0, LR_LOADFROMFILE);
        if (i ? b != NULL : b == NULL)
            fail(260, i ? "a BMP with a colour table past its end" : "a BMP with one row of 64");
        DeleteObject(b);
    }
    DeleteFileA(name);
}

/* a tree view item whose text the parent has */
static int asked;
static WNDPROC old_proc;
static LRESULT CALLBACK tree_parent(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_NOTIFY && ((NMHDR *)lp)->code == TVN_GETDISPINFOA) {
        NMTVDISPINFOA *di = (NMTVDISPINFOA *)lp;
        asked++;
        if (di->item.mask & TVIF_TEXT)
            di->item.pszText = (char *)"from the parent";
        return 0;
    }
    return CallWindowProcA(old_proc, h, m, wp, lp);
}
static void tree(HWND parent)
{
    HMODULE cc = LoadLibraryA("COMCTL32.DLL");
    void (WINAPI *init)(void) = cc ? (void (WINAPI *)(void))GetProcAddress(cc, "InitCommonControls") : NULL;
    if (!init)
        return;
    init();
    old_proc = (WNDPROC)SetWindowLongA(parent, GWL_WNDPROC, (LONG)tree_parent);
    HWND t = CreateWindowExA(0, WC_TREEVIEWA, "", WS_CHILD, 0, 0, 100, 100, parent, NULL, GetModuleHandleA(NULL), NULL);
    TVINSERTSTRUCTA in = { TVI_ROOT, TVI_LAST, { { 0 } } };
    in.item.mask = TVIF_TEXT;
    in.item.pszText = LPSTR_TEXTCALLBACKA;
    HTREEITEM it = (HTREEITEM)SendMessageA(t, TVM_INSERTITEMA, 0, (LPARAM)&in);
    char b[32] = "";
    TVITEMA g = { 0 };
    g.mask = TVIF_TEXT;
    g.hItem = it;
    g.pszText = b;
    g.cchTextMax = sizeof b;
    if (!it || !SendMessageA(t, TVM_GETITEMA, 0, (LPARAM)&g) || !asked || !same(g.pszText, "from the parent"))
        fail(261, "a tree view item with LPSTR_TEXTCALLBACK");
    g.hItem = (HTREEITEM)0xDEADBEEF;
    if (SendMessageA(t, TVM_GETITEMA, 0, (LPARAM)&g))
        fail(261, "a tree view item that is none");
    DestroyWindow(t);
    SetWindowLongA(parent, GWL_WNDPROC, (LONG)old_proc);
}

/* a menu ends when its owner is told to cancel */
static HMENU popup;
static void CALLBACK cancel(HWND h, UINT m, UINT_PTR id, DWORD t)
{
    (void)m; (void)t;
    KillTimer(h, id);
    SendMessageA(h, WM_CANCELMODE, 0, 0);
}
static void menus(HWND parent)
{
    popup = CreatePopupMenu();
    AppendMenuA(popup, MF_STRING, 7, "seven");
    SetTimer(parent, 77, 60, cancel);
    if (TrackPopupMenu(popup, TPM_RETURNCMD, 10, 10, 0, parent, NULL))
        fail(262, "WM_CANCELMODE in a menu");
    /* text in place of a bitmap, a submenu that is gone */
    HMENU sub = CreatePopupMenu();
    AppendMenuA(popup, MF_POPUP, (UINT_PTR)sub, "sub");
    DestroyMenu(sub);
    SetTimer(parent, 77, 60, cancel);
    PostMessageA(parent, WM_KEYDOWN, VK_UP, 0);
    PostMessageA(parent, WM_KEYDOWN, VK_RIGHT, 0);
    TrackPopupMenu(popup, TPM_RETURNCMD, 10, 10, 0, parent, NULL);
    DestroyMenu(popup);
}

/* a pattern brush from a DIB is recorded as the DIB, not in the screen's depth */
static void pattern_record(void)
{
    struct { BITMAPINFOHEADER h; RGBQUAD c[2]; BYTE bits[128]; } d = { { sizeof d.h, 32, 32, 1, 1, 0, 0, 0, 0, 0, 0 }, { { 0 } }, { 0 } };
    HDC dc = CreateEnhMetaFileA(NULL, NULL, NULL, NULL);
    HBRUSH b = CreateDIBPatternBrushPt(&d, DIB_RGB_COLORS), old = SelectObject(dc, b);
    HENHMETAFILE e;
    SelectObject(dc, old);
    e = CloseEnhMetaFile(dc);
    UINT n = GetEnhMetaFileBits(e, 0, NULL);
    if (!b || !e || !n || n > 600)
        fail(263, "a DIB pattern brush in a metafile");
    DeleteEnhMetaFile(e);
    DeleteObject(b);
}

void test_strange(HWND parent)
{
    mdi_child(parent);
    edit_handle(parent);
    shell_window();
    desktop_window();
    drag(parent);
    bad_bitmaps();
    tree(parent);
    menus(parent);
    pattern_record();
}
