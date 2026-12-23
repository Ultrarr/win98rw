/* SPDX-License-Identifier: GPL-2.0-or-later
 * What the system itself does to a window's style and size: the window
 * edge, static controls with a picture, etched lines, the 3D look of
 * dialogs; and the resource enumerations. The numbers are what Windows 98
 * SE gave (docs/testing/win32.md#frames-and-static-controls). */
#include "guitest.h"

#define FRAMES 104
#define ENUMS 105

static struct { DWORD style, ex; int cx, cy, ccx, ccy; } made;

static void look(HWND h)
{
    RECT r, c;
    GetWindowRect(h, &r);
    GetClientRect(h, &c);
    made.style = (DWORD)GetWindowLongA(h, GWL_STYLE);
    made.ex = (DWORD)GetWindowLongA(h, GWL_EXSTYLE);
    made.cx = r.right - r.left, made.cy = r.bottom - r.top;
    made.ccx = c.right, made.ccy = c.bottom;
}

static int is(DWORD style, DWORD ex, int cx, int cy, int ccx, int ccy)
{
    return made.style == style && made.ex == ex && made.cx == cx && made.cy == cy && made.ccx == ccx && made.ccy == ccy;
}

static void bad(int n, const char *what)
{
    char b[120];
    wsprintfA(b, "style %lx ex %lx, %dx%d, client %dx%d", made.style, made.ex, made.cx, made.cy, made.ccx, made.ccy);
    note(b);
    fail(n, what);
}

/* WS_EX_WINDOWEDGE is the system's to set, a modal frame gives no title
 * bar, a top-level window clips its siblings */
static void edges(HWND parent)
{
    static const struct { DWORD style, ex, got_style, got_ex; int ccx, ccy; } t[] = {
        { WS_POPUP, 0, 0x84000000, 0, 100, 60 },
        { WS_POPUP, WS_EX_WINDOWEDGE, 0x84000000, 0, 100, 60 },
        { WS_POPUP, WS_EX_DLGMODALFRAME, 0x84000000, 0x101, 94, 54 },
        { WS_POPUP | WS_BORDER, WS_EX_DLGMODALFRAME, 0x84800000, 0x101, 94, 54 },
        { WS_POPUP | WS_DLGFRAME, 0, 0x84400000, 0x100, 94, 54 },
        { WS_POPUP | WS_DLGFRAME, WS_EX_CLIENTEDGE, 0x84400000, 0x300, 90, 50 },
        { WS_CHILD | WS_BORDER, WS_EX_DLGMODALFRAME, 0x40800000, 0x101, 94, 54 },
        { WS_CHILD | WS_BORDER, WS_EX_STATICEDGE, 0x40800000, 0x20000, 96, 56 },
    };
    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) {
        HWND h = CreateWindowExA(t[i].ex, "STATIC", "", t[i].style | SS_SIMPLE, 10, 10, 100, 60,
                                 t[i].style & WS_CHILD ? parent : NULL, NULL, NULL, NULL);
        look(h);
        if (!is(t[i].got_style | SS_SIMPLE, t[i].got_ex, 100, 60, t[i].ccx, t[i].ccy))
            bad(FRAMES, "the frame a window is made with");
        DestroyWindow(h);
    }
    HWND h = CreateWindowExA(0, "STATIC", "", WS_POPUP, 10, 10, 100, 60, NULL, NULL, NULL, NULL);
    SetWindowLongA(h, GWL_STYLE, (LONG)(WS_POPUP | WS_CAPTION));
    look(h);
    if (made.style != 0x84C00000 || made.ex != WS_EX_WINDOWEDGE)
        bad(FRAMES, "a frame given later");
    SetWindowLongA(h, GWL_EXSTYLE, 0);
    look(h);
    if (made.ex != WS_EX_WINDOWEDGE)
        bad(FRAMES, "the window edge taken away");
    DestroyWindow(h);
}

static HWND stat(HWND parent, DWORD style, DWORD ex)
{
    return CreateWindowExA(ex, "STATIC", "", WS_CHILD | style, 10, 10, 100, 60, parent, NULL, NULL, NULL);
}

/* a control takes the size of its picture unless it centres it */
static void pictures(HWND parent)
{
    HBITMAP b = CreateBitmap(37, 21, 1, 1, NULL);
    HICON i = LoadIconA(NULL, (LPCSTR)IDI_ASTERISK);
    HWND h = stat(parent, SS_BITMAP, WS_EX_DLGMODALFRAME);
    SendMessageA(h, STM_SETIMAGE, IMAGE_BITMAP, (LPARAM)b);
    look(h);
    if (!is(WS_CHILD | SS_BITMAP, 0x101, 43, 27, 37, 21))
        bad(FRAMES, "a static with a bitmap");
    SendMessageA(h, STM_SETIMAGE, IMAGE_BITMAP, 0);
    look(h);
    if (made.cx || made.cy)
        bad(FRAMES, "a static without its bitmap");
    DestroyWindow(h);
    h = stat(parent, SS_BITMAP | SS_CENTERIMAGE, 0);
    SendMessageA(h, STM_SETIMAGE, IMAGE_BITMAP, (LPARAM)b);
    look(h);
    if (made.cx != 100 || made.cy != 60)
        bad(FRAMES, "a static that centres its bitmap");
    DestroyWindow(h);
    h = stat(parent, SS_ICON, WS_EX_CLIENTEDGE);
    SendMessageA(h, STM_SETICON, (WPARAM)i, 0);
    look(h);
    if (!is(WS_CHILD | SS_ICON, WS_EX_CLIENTEDGE, 36, 36, 32, 32))
        bad(FRAMES, "a static with an icon");
    DestroyWindow(h);
    DeleteObject(b);

    h = stat(parent, SS_ETCHEDHORZ, 0);
    look(h);
    if (!is(WS_CHILD | SS_ETCHEDHORZ, WS_EX_STATICEDGE, 98, 2, 96, 0))
        bad(FRAMES, "an etched line");
    DestroyWindow(h);
    h = stat(parent, SS_ETCHEDVERT, 0);
    look(h);
    if (!is(WS_CHILD | SS_ETCHEDVERT, WS_EX_STATICEDGE, 2, 58, 0, 56))
        bad(FRAMES, "an upright etched line");
    DestroyWindow(h);
    h = stat(parent, SS_SUNKEN, 0);
    look(h);
    if (!is(WS_CHILD | SS_SUNKEN, WS_EX_STATICEDGE, 100, 60, 98, 58))
        bad(FRAMES, "a sunken static");
    DestroyWindow(h);
}

static INT_PTR CALLBACK quiet(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    (void)h; (void)wp; (void)lp;
    return m == WM_INITDIALOG;
}

/* a program made for Windows 4.0 has 3D dialogs without asking; an
 * owner-draw button gets no default border */
static void dialog(void)
{
    static WORD t[40];
    DLGTEMPLATE *d = (DLGTEMPLATE *)t;
    d->style = WS_POPUP;
    d->cdit = 1;
    d->cx = 100;
    d->cy = 50;
    WORD *q = (WORD *)(d + 1) + 3;          /* no menu, class or title */
    q = (WORD *)(((DWORD)q + 3) & ~3u);
    DLGITEMTEMPLATE *it = (DLGITEMTEMPLATE *)q;
    it->style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | BS_OWNERDRAW;
    it->x = 1;                              /* 2 pixels: rounded, not cut */
    it->cx = 40;
    it->cy = 20;
    it->id = 7;
    q = (WORD *)(it + 1);
    *q++ = 0xFFFF;
    *q++ = 0x0080;                          /* BUTTON */
    HWND h = CreateDialogIndirectParamA(NULL, d, NULL, quiet, 0), b = h ? GetDlgItem(h, 7) : NULL;
    if (!b) {
        fail(FRAMES, "a dialog");
        return;
    }
    look(h);
    if (GetProcessVersion(0) != 0x40000 || made.style != (0x84000000 | DS_3DLOOK) || made.ex != WS_EX_CONTROLPARENT)
        bad(FRAMES, "a dialog of a 4.0 program");
    ShowWindow(h, SW_SHOW);
    look(b);
    if ((made.style & (WS_BORDER | 0xF)) != BS_OWNERDRAW || !(made.ex & WS_EX_CLIENTEDGE) ||
        SendMessageA(b, WM_GETDLGCODE, 0, 0) != DLGC_BUTTON)
        bad(FRAMES, "an owner-draw button in it");
    RECT r = { 1, 1, -1, 3 };
    MapDialogRect(h, &r);
    LONG u = GetDialogBaseUnits();
    if (r.left != (LOWORD(u) + 2) / 4 || r.right != -(LOWORD(u) - 2) / 4 || r.bottom != (3 * HIWORD(u) + 4) / 8)
        fail(FRAMES, "dialog units are rounded to the nearest pixel");
    DestroyWindow(h);
}

static int seen, stop_at;
static BOOL CALLBACK type_a(HMODULE m, LPSTR t, LONG_PTR p) { (void)m; (void)p; seen |= t == (LPSTR)RT_DIALOG; return TRUE; }
static BOOL CALLBACK type_w(HMODULE m, LPWSTR t, LONG_PTR p) { (void)m; (void)p; seen |= t == (LPWSTR)RT_DIALOG; return TRUE; }
static BOOL CALLBACK name_w(HMODULE m, LPCWSTR t, LPWSTR n, LONG_PTR p)
{
    (void)m;
    seen += t == (LPCWSTR)RT_DIALOG && (n == (LPWSTR)3 || n == (LPWSTR)4) && p == 5;
    return seen != stop_at;
}
static BOOL CALLBACK lang_w(HMODULE m, LPCWSTR t, LPCWSTR n, WORD l, LONG_PTR p)
{
    (void)m; (void)l;
    seen += t == (LPCWSTR)RT_DIALOG && n == (LPCWSTR)3 && p == 5;
    return TRUE;
}

static void enums(void)
{
    HMODULE m = GetModuleHandleA(NULL);
    seen = 0;
    if (!EnumResourceTypesA(m, type_a, 0) || !seen)
        fail(ENUMS, "EnumResourceTypesA");
    seen = 0;
    if (!EnumResourceTypesW(m, type_w, 0) || !seen)
        fail(ENUMS, "EnumResourceTypesW");
    seen = 0, stop_at = 0;
    if (!EnumResourceNamesW(m, (LPCWSTR)RT_DIALOG, name_w, 5) || seen != 2)
        fail(ENUMS, "EnumResourceNamesW");
    seen = 0, stop_at = 1;                  /* the result is the callback's last one */
    if (EnumResourceNamesW(m, (LPCWSTR)RT_DIALOG, name_w, 5) || seen != 1)
        fail(ENUMS, "EnumResourceNamesW stopped");
    seen = 0;
    if (!EnumResourceLanguagesW(m, (LPCWSTR)RT_DIALOG, (LPCWSTR)3, lang_w, 5) || seen != 1)
        fail(ENUMS, "EnumResourceLanguagesW");
    SetLastError(5);
    if (EnumResourceNamesW(m, (LPCWSTR)RT_FONT, name_w, 5) || GetLastError() != 5)
        fail(ENUMS, "EnumResourceNamesW of a type that is not there");
}

void test_frames(HWND parent)
{
    edges(parent);
    pictures(parent);
    dialog();
    enums();
}
