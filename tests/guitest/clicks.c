/* SPDX-License-Identifier: GPL-2.0-or-later
 * Buttons and the focus: what BM_CLICK does besides the click, what a radio
 * button does with the focus, and the control WM_INITDIALOG names. The
 * checksums are of what Windows 98 SE gave
 * (docs/testing/win32.md#buttons-and-the-focus). CLICKTST.EXE (ALONE)
 * is only this, for Windows 98 too; it prints every text. */
#include "guitest.h"
#define WORDS_SUM
#include "words.h"

#define CHECK 13

static HWND top, btn, other;
static WNDPROC old_button;
static int on;

static LRESULT WINAPI hook(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    static const struct { UINT m; const char *s; } n[] = {
        { WM_SETFOCUS, "focus" }, { WM_KILLFOCUS, "kill" }, { WM_LBUTTONDOWN, "down" }, { WM_LBUTTONUP, "up" },
        { BM_CLICK, "click" }, { BM_SETSTATE, "state" }, { BM_SETCHECK, "check" }, { BM_SETSTYLE, "style" },
        { WM_CAPTURECHANGED, "capture" },
    };
    char b[64];
    for (unsigned i = 0; on && i < sizeof n / sizeof *n; i++)
        if (n[i].m == m) {
            wsprintfA(b, "%s(%X,%lX)", n[i].s, m == WM_SETFOCUS || m == WM_KILLFOCUS ? 0 : wp, m == WM_CAPTURECHANGED ? 0 : lp);
            put(b);
        }
    return CallWindowProcA(old_button, h, m, wp, lp);
}
static LRESULT WINAPI top_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (on && m == WM_COMMAND)
        num("BN", HIWORD(wp));
    return DefWindowProcA(h, m, wp, lp);
}

static const struct { const char *name; DWORD style; } kinds[] = {
    { "push", BS_PUSHBUTTON }, { "default", BS_DEFPUSHBUTTON }, { "check", BS_CHECKBOX },
    { "autocheck", BS_AUTOCHECKBOX }, { "radio", BS_RADIOBUTTON }, { "auto3", BS_AUTO3STATE },
    { "groupbox", BS_GROUPBOX }, { "autoradio", BS_AUTORADIOBUTTON }, { "ownerdraw", BS_OWNERDRAW },
};
#define KINDS (sizeof kinds / sizeof *kinds)

static HWND make(DWORD style, int id)
{
    HWND h = CreateWindowExA(0, "BUTTON", "b", WS_CHILD | style, id * 50, 10, 45, 20, top, (HMENU)id, GetModuleHandleA(NULL), NULL);
    if (!h)
        fail(CHECK, "a button");
    return h;
}
static void begin(DWORD style)
{
    other = make(BS_PUSHBUTTON | WS_VISIBLE, 1);
    btn = make(style, 2);
    old_button = (WNDPROC)SetWindowLongA(btn, GWL_WNDPROC, (LONG)hook);
    SetFocus(other);
    pump();
    out[0] = 0;
    on = 1;
}
static void end(void)
{
    HWND f = GetFocus();
    on = 0;
    num("check", SendMessageA(btn, BM_GETCHECK, 0, 0));
    num("state", SendMessageA(btn, BM_GETSTATE, 0, 0));
    put(f == btn ? "on-it" : f == other ? "on-other" : f == top ? "on-top" : f ? "elsewhere" : "nowhere");
    num("tab", (GetWindowLongA(btn, GWL_STYLE) & WS_TABSTOP) != 0);
    DestroyWindow(btn);
    DestroyWindow(other);
    pump();
}

static void clicks(void)
{
    static const struct { const char *name; DWORD style; } how[] = {
        { "", WS_VISIBLE }, { "hidden", 0 }, { "disabled", WS_VISIBLE | WS_DISABLED }, { "notify", WS_VISIBLE | BS_NOTIFY },
    };
    char b[48];
    for (unsigned k = 0; k < sizeof how / sizeof *how; k++)
        for (unsigned i = 0; i < KINDS; i++) {
            /* SE looks for the others of its group for ever */
            if (kinds[i].style == BS_AUTORADIOBUTTON && (k == 1 || k == 2))
                continue;
            begin(kinds[i].style | how[k].style);
            num("answer", SendMessageA(btn, BM_CLICK, 0, 0));
            end();
            wsprintfA(b, "BM_CLICK %s %s", kinds[i].name, how[k].name);
            is(b);
        }
    for (int i = 0; i < 2; i++) {       /* it has the focus already; its window is not the active one */
        begin(WS_VISIBLE);
        HWND w = NULL;
        if (!i)
            SetFocus(btn);
        else
            w = CreateWindowExA(0, "CLICKTOP", "", WS_POPUP | WS_VISIBLE, 0, 200, 50, 50, NULL, NULL, GetModuleHandleA(NULL), NULL);
        put("|");
        SendMessageA(btn, BM_CLICK, 0, 0);
        put(GetActiveWindow() == top ? "active" : "inactive");
        if (w)
            DestroyWindow(w);
        SetActiveWindow(top);
        end();
        is(i ? "BM_CLICK in another window" : "BM_CLICK with the focus");
    }
}

static void focuses(void)
{
    char b[48];
    BYTE ks[256], was[256];
    for (int how = 0; how < 4; how++)
        for (unsigned i = 0; i < KINDS; i++) {
            if (kinds[i].style != BS_RADIOBUTTON && kinds[i].style != BS_AUTORADIOBUTTON && how)
                continue;
            begin(kinds[i].style | WS_VISIBLE | (how == 3 ? BS_NOTIFY : 0));
            if (how == 1)
                SendMessageA(btn, BM_SETCHECK, 1, 0);
            GetKeyboardState(was);
            GetKeyboardState(ks);
            ks[VK_LBUTTON] = 0x80;
            if (how == 2)
                SetKeyboardState(ks);
            put("|");
            SetFocus(btn);
            put("|");
            SetKeyboardState(was);
            SetFocus(other);
            put("|");
            SendMessageA(btn, WM_SETFOCUS, 0, 0);
            end();
            wsprintfA(b, "focus %s %s", kinds[i].name, how == 1 ? "checked" : how == 2 ? "left button" : how == 3 ? "notify" : "");
            is(b);
        }
    /* the mouse */
    for (unsigned i = 0; i < KINDS; i++) {
        begin(kinds[i].style | WS_VISIBLE);
        POINT p = { 5, 5 };
        ClientToScreen(btn, &p);
        num("hit", SendMessageA(btn, WM_NCHITTEST, 0, MAKELPARAM(p.x, p.y)));
        SendMessageA(btn, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(5, 5));
        put("|");
        SendMessageA(btn, WM_LBUTTONUP, 0, MAKELPARAM(5, 5));
        end();
        wsprintfA(b, "mouse %s", kinds[i].name);
        is(b);
    }
}

/* what is left of BM_SETCHECK */
static void checks(void)
{
    char b[48];
    for (unsigned i = 0; i < KINDS; i++) {
        begin(kinds[i].style | WS_VISIBLE);
        for (int c = 1; c < 5; c++) {
            num("set", SendMessageA(btn, BM_SETCHECK, (WPARAM)(c & 3), 0));
            num("now", SendMessageA(btn, BM_GETCHECK, 0, 0));
        }
        end();
        wsprintfA(b, "BM_SETCHECK %s", kinds[i].name);
        is(b);
    }
}

/* a key on the button itself */
static void spaces(void)
{
    char b[48];
    for (unsigned i = 0; i < KINDS; i++) {
        begin(kinds[i].style | WS_VISIBLE);
        SetFocus(btn);
        put("|");
        SendMessageA(btn, WM_KEYDOWN, VK_SPACE, 1);
        put(GetCapture() == btn ? "captured |" : "free |");
        SendMessageA(btn, WM_KEYUP, VK_SPACE, (LPARAM)0xC0000001);
        end();
        wsprintfA(b, "space %s", kinds[i].name);
        is(b);
    }
    begin(BS_AUTOCHECKBOX | WS_VISIBLE);
    SendMessageA(btn, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(5, 5));
    put("|");
    SendMessageA(btn, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(100, 5));
    put("|");
    SendMessageA(btn, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(5, 5));
    SendMessageA(btn, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(6, 5));
    put("|");
    SendMessageA(btn, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(100, 5));
    put("|");
    SendMessageA(btn, WM_LBUTTONUP, 0, MAKELPARAM(100, 5));
    end();
    is("the mouse leaves");
    begin(BS_AUTOCHECKBOX | WS_VISIBLE);
    SendMessageA(btn, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(5, 5));
    put("|");
    SetFocus(other);
    put("|");
    SendMessageA(btn, WM_LBUTTONUP, 0, MAKELPARAM(5, 5));
    end();
    is("the focus leaves");
}

/* ---------------------------------------------------------------- dialogs */

static WORD tmpl[512], *tp;
static void words(const char *s)
{
    do
        *tp++ = (BYTE)*s;
    while (*s++);
}
static void item(const char *cls, DWORD style, int id)
{
    tp = (WORD *)(((DWORD)tp + 3) & ~3u);
    DLGITEMTEMPLATE *t = (DLGITEMTEMPLATE *)tp;
    t->style = style | WS_CHILD;
    t->dwExtendedStyle = 0;
    t->x = (short)((id & 7) * 14);
    t->y = 5;
    t->cx = 13;
    t->cy = 12;
    t->id = (WORD)id;
    tp = (WORD *)(t + 1);
    words(cls);
    words("t");
    *tp++ = 0;
}

static INT_PTR WINAPI page_proc(HWND d, UINT m, WPARAM wp, LPARAM lp)
{
    (void)lp;
    if (m == WM_INITDIALOG) {
        num("wp", wp ? GetDlgCtrlID((HWND)wp) : 0);
        return TRUE;
    }
    return FALSE;
}

static void pages(void)
{
    static const struct { const char *name; DWORD style; } s[] = {
        { "popup", WS_POPUP }, { "popup control", WS_POPUP | DS_CONTROL }, { "child", WS_CHILD },
        { "child control", WS_CHILD | DS_CONTROL }, { "page", WS_CHILD | WS_TABSTOP | DS_CONTROL | DS_3DLOOK },
    };
    static const char *const set[] = { "tab stops", "no tab stops", "hidden controls", "disabled first", "nothing" };
    char b[80];
    for (int parent = 0; parent < 2; parent++)
        for (int items = 0; items < 5; items++)
            for (unsigned i = 0; i < 10; i++) {
                static const DLGTEMPLATE none;
                DLGTEMPLATE *t = (DLGTEMPLATE *)tmpl;
                *t = none;
                t->style = s[i / 2].style | (i & 1 ? WS_VISIBLE : 0);
                t->cdit = items == 4 ? 0 : 3;
                t->cx = 120;
                t->cy = 60;
                tp = (WORD *)(t + 1);
                *tp++ = 0;
                *tp++ = 0;
                words("");
                if (items < 4) {
                    DWORD v = items == 2 ? 0 : WS_VISIBLE, tab = items == 1 ? 0 : WS_TABSTOP;
                    item("STATIC", v, 11);
                    item("BUTTON", v | tab | (items == 3 ? WS_DISABLED : 0), 12);
                    item("EDIT", v | tab, 13);
                }
                ShowWindow(top, parent ? SW_HIDE : SW_SHOW);
                SetFocus(top);
                HWND d = CreateDialogIndirectParamA(GetModuleHandleA(NULL), t, top, (DLGPROC)page_proc, 0);
                HWND f = GetFocus();
                num("focus", f && d && IsChild(d, f) ? GetDlgCtrlID(f) : f == d ? 1 : f == top ? 2 : 0);
                DestroyWindow(d);
                pump();
                wsprintfA(b, "%s%s, %s%s", s[i / 2].name, i & 1 ? " visible" : "", set[items], parent ? ", hidden parent" : "");
                is(b);
            }
    ShowWindow(top, SW_SHOW);
}

/* keys of a dialog that bring the focus to a button */
static INT_PTR WINAPI keys_proc(HWND d, UINT m, WPARAM wp, LPARAM lp)
{
    (void)d;
    (void)lp;
    if (on && m == WM_COMMAND)
        num(LOWORD(wp) == 13 ? "BN" : "other", HIWORD(wp));
    return m == WM_INITDIALOG;
}
static void keys(void)
{
    static const struct { const char *name; int from; UINT m, k; } c[] = {
        { "Down", 12, WM_KEYDOWN, VK_DOWN }, { "Up", 14, WM_KEYDOWN, VK_UP }, { "Tab", 11, WM_KEYDOWN, VK_TAB },
        { "Alt+letter", 11, WM_SYSCHAR, 'x' }, { "letter", 12, WM_CHAR, 'x' }, { "next", 11, 0, 0 },
        { "Down to a checked one", 12, WM_KEYDOWN, VK_DOWN },
    };
    static const DWORD kind[] = { BS_RADIOBUTTON, BS_AUTORADIOBUTTON, BS_AUTOCHECKBOX, BS_PUSHBUTTON };
    static const char *const name[] = { "radio", "autoradio", "autocheck", "push" };
    char b[64];
    for (int k = 0; k < 4; k++)
        for (unsigned i = 0; i < sizeof c / sizeof *c; i++) {
            static const DLGTEMPLATE none;
            DLGTEMPLATE *t = (DLGTEMPLATE *)tmpl;
            *t = none;
            t->style = WS_POPUP | WS_VISIBLE;
            t->cdit = 4;
            t->cx = 120;
            t->cy = 60;
            tp = (WORD *)(t + 1);
            *tp++ = 0;
            *tp++ = 0;
            words("");
            int tabs = c[i].from == 11;         /* then only the hooked one has a tab stop */
            item("EDIT", WS_VISIBLE | WS_TABSTOP, 11);
            item("BUTTON", WS_VISIBLE | WS_GROUP | kind[k] | (tabs ? 0 : WS_TABSTOP), 12);
            item("BUTTON", WS_VISIBLE | kind[k] | (tabs ? WS_TABSTOP : 0), 13);
            item("BUTTON", WS_VISIBLE | kind[k], 14);
            HWND d = CreateDialogIndirectParamA(GetModuleHandleA(NULL), t, top, (DLGPROC)keys_proc, 0);
            HWND h = GetDlgItem(d, 13), f = GetDlgItem(d, c[i].from);
            SetWindowTextA(h, "&x");
            old_button = (WNDPROC)SetWindowLongA(h, GWL_WNDPROC, (LONG)hook);
            SetFocus(f);
            if (i == 6)
                SendMessageA(h, BM_SETCHECK, 1, 0);
            pump();
            out[0] = 0;
            on = 1;
            if (c[i].m) {
                MSG m = { .hwnd = f, .message = c[i].m, .wParam = c[i].k, .lParam = c[i].m == WM_SYSCHAR ? 0x20000001 : 1 };
                IsDialogMessageA(d, &m);
            } else
                SendMessageA(d, WM_NEXTDLGCTL, (WPARAM)h, TRUE);
            on = 0;
            num("check", SendMessageA(h, BM_GETCHECK, 0, 0));
            num("focus", GetFocus() ? GetDlgCtrlID(GetFocus()) : 0);
            DestroyWindow(d);
            pump();
            wsprintfA(b, "%s, %s", name[k], c[i].name);
            is(b);
        }
}

/* An image stays with the caller, including when the button replaces it. */
static void images(void)
{
    HWND h = CreateWindowA("Button", "", WS_CHILD | WS_VISIBLE | BS_BITMAP, 20, 20, 80, 50, top, NULL, NULL, NULL);
    HDC dc = GetDC(h);
    HBITMAP a = CreateCompatibleBitmap(dc, 8, 8), b = CreateCompatibleBitmap(dc, 4, 4);
    HICON icon = LoadIconA(NULL, IDI_APPLICATION);
    HDC mem = CreateCompatibleDC(dc);
    HGDIOBJ old = SelectObject(mem, a);
    PatBlt(mem, 0, 0, 8, 8, BLACKNESS);
    SelectObject(mem, old);
    DeleteDC(mem);
    UpdateWindow(h);
    if (!h || !a || !b || !icon || SendMessageA(h, BM_SETIMAGE, IMAGE_BITMAP, (LPARAM)a) ||
        !GetUpdateRect(h, NULL, FALSE) || (HBITMAP)SendMessageA(h, BM_GETIMAGE, IMAGE_BITMAP, 0) != a)
        fail(CHECK, "bitmap on a push button");
    UpdateWindow(h);
    if (GetPixel(dc, 40, 25) != RGB(0, 0, 0))
        fail(CHECK, "button bitmap at the centre");
    ReleaseDC(h, dc);
    if (SendMessageA(h, BM_SETIMAGE, IMAGE_ICON, (LPARAM)icon) || SendMessageA(h, BM_GETIMAGE, IMAGE_ICON, 0) ||
        (HBITMAP)SendMessageA(h, BM_SETIMAGE, IMAGE_BITMAP, (LPARAM)b) != a)
        fail(CHECK, "wrong kind or previous button image");
    DestroyWindow(h);
    if (!DeleteObject(a) || !DeleteObject(b))
        fail(CHECK, "button took ownership of a bitmap");
    h = CreateWindowA("Button", "", WS_CHILD | BS_ICON, 20, 20, 80, 50, top, NULL, NULL, NULL);
    if (SendMessageA(h, BM_SETIMAGE, IMAGE_ICON, (LPARAM)icon) ||
        (HICON)SendMessageA(h, BM_GETIMAGE, IMAGE_CURSOR, 0) != icon ||
        (HICON)SendMessageA(h, BM_SETIMAGE, IMAGE_ICON, 0) != icon || SendMessageA(h, BM_GETIMAGE, IMAGE_ICON, 0))
        fail(CHECK, "setting and clearing a button icon");
    DestroyWindow(h);
}

void test_clicks(void)
{
    WNDCLASSA wc = { .lpfnWndProc = top_proc, .hInstance = GetModuleHandleA(NULL), .lpszClassName = "CLICKTOP" };
    RegisterClassA(&wc);
    top = CreateWindowExA(WS_EX_TOPMOST, "CLICKTOP", "", WS_POPUP | WS_VISIBLE, 0, 0, 400, 300, NULL, NULL, wc.hInstance, NULL);
    if (!top)
        fail(CHECK, "a window for the buttons");
    SetForegroundWindow(top);
    pump();
    images();
    clicks();
    group("BM_CLICK", 0x5D59E50B);
    focuses();
    group("the focus and the mouse", 0x20CD9E67);
    checks();
    group("BM_SETCHECK", 0x3BB2A9CC);
    spaces();
    group("the space bar", 0xC36790CE);
    keys();
    group("a dialog's keys", 0x89F12147);
    pages();
    group("WM_INITDIALOG", 0xB4DC5498);
    DestroyWindow(top);
    UnregisterClassA("CLICKTOP", wc.hInstance);
    if (bad)
        fail(CHECK, "buttons and the focus");
}

#ifdef ALONE
#include "alone.h"
ALONE_MAIN("CLICKTST", test_clicks())
#endif
