/* SPDX-License-Identifier: GPL-2.0-or-later
 * The menu an EDIT control shows for the right button and the menu keys:
 * its items and which of them can be chosen, where it stands, what the
 * control and its parent hear, and what each item does. The checksums are
 * of what Windows 98 SE gave (docs/testing/win32.md#the-menu-of-an-edit-control).
 * FLDMENU.EXE (FLDMENU_MAIN) is only this, for Windows 98 too; it prints
 * every text. */
#include "guitest.h"

#define CHECK 12
#define MN_GETHMENU_ 0x01E1
#define RIGHT_CLICK 1
#define DESTROY 2

static char out[4096];
static HWND top, ed;
static WNDPROC old_edit;
static int on, raw, idles, had_menu, texts, place;
static POINT at;
static const char *keys;

static void put(const char *s)
{
    if (len(out) + len(s) + 2 < (int)sizeof out) {
        lstrcatA(out, s);
        lstrcatA(out, " ");
    }
}
static void put2(const char *fmt, long a, long b)
{
    char t[80];
    wsprintfA(t, fmt, a, b);
    put(t);
}

static int bad;
static DWORD sum;
static void is(const char *name)
{
    int l = len(out);
    if (l)
        out[l - 1] = 0;                 /* the space after the last word */
    for (const char *s = out; *s; s++)
        sum = (sum << 5) + sum + (BYTE)*s;
#ifdef FLDMENU_MAIN
    note(name);
    note(out);
#else
    (void)name;
#endif
    out[0] = 0;
}
/* a group's texts against the ones of Windows 98 SE, by their checksum */
static void group(const char *name, DWORD want)
{
    char t[80];
    wsprintfA(t, "%s: checksum %lX", name, sum);
#ifdef FLDMENU_MAIN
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

static const struct { UINT m; const char *s; } names[] = {
    { WM_CONTEXTMENU, "contextmenu" }, { WM_ENTERMENULOOP, "enter" }, { WM_EXITMENULOOP, "exit" },
    { WM_INITMENU, "initmenu" }, { WM_INITMENUPOPUP, "initpopup" }, { WM_UNINITMENUPOPUP, "uninitpopup" },
    { WM_COMMAND, "command" }, { WM_MENUSELECT, "select" }, { WM_SETFOCUS, "focus" }, { WM_KILLFOCUS, "kill" },
    { WM_RBUTTONDOWN, "rdown" }, { WM_RBUTTONUP, "rup" }, { WM_CAPTURECHANGED, "capture" }, { WM_CUT, "cut" },
    { WM_KEYDOWN, "keydown" }, { WM_KEYUP, "keyup" }, { WM_SYSKEYDOWN, "sysdown" }, { WM_SYSKEYUP, "sysup" },
    { WM_COPY, "copy" }, { WM_PASTE, "paste" }, { WM_CLEAR, "clear" }, { WM_UNDO, "undo" }, { EM_UNDO, "emundo" },
    { EM_SETSEL, "setsel" }, { EM_GETSEL, "getsel" }, { EM_CANUNDO, "canundo" },
    { WM_CANCELMODE, "cancel" },
};

static void logm(const char *who, UINT m, WPARAM wp, LPARAM lp)
{
    char b[96];
    if (!on)
        return;
    for (unsigned i = 0; i < sizeof names / sizeof *names; i++)
        if (names[i].m == m) {
            if (m == WM_CONTEXTMENU)
                wsprintfA(b, "%s.contextmenu(%s,%s)", who, (HWND)wp == ed ? "ed" : "?", lp == -1 ? "-1" : "at");
            else if (m == WM_COMMAND && lp)
                wsprintfA(b, "%s.EN_%X", who, HIWORD(wp));
            else if (m == WM_COMMAND || m == EM_SETSEL)
                wsprintfA(b, "%s.%s(%X,%lX)", who, names[i].s, wp, lp);
            else if (m == WM_MENUSELECT)
                wsprintfA(b, "%s.select(%X,%X)", who, LOWORD(wp), HIWORD(wp));
            else
                wsprintfA(b, "%s.%s", who, names[i].s);
            put(b);
            return;
        }
    if (raw) {
        wsprintfA(b, "%s.%X(%X,%lX)", who, m, wp, lp);
        put(b);
    }
}

/* the menu on the screen, its items by kind, state and number */
static void dump(HWND mw)
{
    HMENU m = (HMENU)SendMessageA(mw, MN_GETHMENU_, 0, 0);
    char b[128], s[64];
    int n = 0;
    if (place) {
        RECT r, c;
        GetWindowRect(mw, &r);
        GetClientRect(ed, &c);
        ClientToScreen(ed, (POINT *)&c);
        put2("place %ld,%ld", r.left - at.x, r.top - at.y);
        put2("client %ld,%ld", r.left - c.left, r.top - c.top);
        return;
    }
    if (!m) {
        put("no-handle");
        return;
    }
    for (int i = 0; i < GetMenuItemCount(m); i++) {
        MENUITEMINFOA t = { sizeof t };
        t.fMask = MIIM_TYPE | MIIM_STATE | MIIM_ID;
        t.dwTypeData = s;
        t.cch = sizeof s;
        s[0] = 0;
        GetMenuItemInfoA(m, (UINT)i, TRUE, &t);
        if (texts)
            wsprintfA(b, "%X/%X/%X", t.fType, t.fState, t.wID);
        else
            wsprintfA(b, "%s", t.fType & MFT_SEPARATOR ? "-" : t.fState & MFS_GRAYED ? "g" : "e");
        put(b);
        if (texts && !(t.fType & MFT_SEPARATOR)) {
            static const char *const en[] = { "&Undo", "Cu&t", "&Copy", "&Paste", "&Delete", "Select &All" };
            /* the Russian ones in code page 1251 */
            static const char *const ru[] = {
                "&\xCE\xF2\xEC\xE5\xED\xE8\xF2\xFC", "&\xC2\xFB\xF0\xE5\xE7\xE0\xF2\xFC",
                "&\xCA\xEE\xEF\xE8\xF0\xEE\xE2\xE0\xF2\xFC", "\xC2\xF1\xF2&\xE0\xE2\xE8\xF2\xFC",
                "&\xD3\xE4\xE0\xEB\xE8\xF2\xFC", "\xC2\xFB\xE4\xE5\xEB\xE8\xF2\xFC \xE2&\xF1\xE5",
            };
            int russian = PRIMARYLANGID(GetUserDefaultLangID()) == LANG_RUSSIAN && GetACP() == 1251;
            put(n < 6 && !lstrcmpA(s, (russian ? ru : en)[n]) ? "text" : "other");
            n++;
        }
    }
    if (texts)
        put2("default %lX", (long)GetMenuDefaultItem(m, TRUE, 0), 0);
}

static void idle(const char *who, HWND h)
{
    HWND mw = FindWindowA("#32768", NULL);
    if (!idles++) {
        had_menu = 1;
        if (on) {
            put("|");
            put(who);
            put("idle");
        }
        if (mw)
            dump(mw);
        if (on)
            put("|");
    }
    if (keys && *keys == RIGHT_CLICK && mw) {       /* on "Copy" */
        RECT r;
        GetWindowRect(mw, &r);
        SetCursorPos((r.left + r.right) / 2, r.top + (r.bottom - r.top) * 55 / 126);
        mouse_event(MOUSEEVENTF_RIGHTDOWN, 0, 0, 0, 0);
        mouse_event(MOUSEEVENTF_RIGHTUP, 0, 0, 0, 0);
        keys++;
    } else if (keys && *keys == DESTROY)
        DestroyWindow(ed);
    else if (keys && *keys)
        PostMessageA(h, WM_KEYDOWN, (BYTE)*keys++, 1);
    else
        PostMessageA(h, WM_CANCELMODE, 0, 0);
}

static LRESULT WINAPI edit_hook(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_ENTERIDLE)
        idle("e", h);
    else
        logm("e", m, wp, lp);
    return CallWindowProcA(old_edit, h, m, wp, lp);
}
static LRESULT WINAPI top_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_ENTERIDLE)
        idle("p", h);
    else if (m < WM_CTLCOLORMSGBOX || m > WM_CTLCOLORSTATIC)
        logm("p", m, wp, lp);
    return DefWindowProcA(h, m, wp, lp);
}

static void clip(UINT fmt, const char *s)
{
    if (!OpenClipboard(top))
        fail(CHECK, "the clipboard");
    EmptyClipboard();
    if (s) {
        HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, (SIZE_T)len(s) + 2);
        char *p = GlobalLock(g);
        lstrcpyA(p, s);
        p[len(s) + 1] = 0;
        GlobalUnlock(g);
        SetClipboardData(fmt, g);
    }
    CloseClipboard();
}

static void make(DWORD style, const char *text, int a, int b)
{
    ed = CreateWindowExA(0, "EDIT", text, WS_CHILD | WS_VISIBLE | style, 100, 50, 150, 60, top, (HMENU)7,
                         GetModuleHandleA(NULL), NULL);
    if (!ed)
        fail(CHECK, "an EDIT control");
    old_edit = (WNDPROC)SetWindowLongA(ed, GWL_WNDPROC, (LONG)edit_hook);
    SendMessageA(ed, EM_SETSEL, (WPARAM)a, b);
    pump();
}
static void gone(void)
{
    on = 0;
    DestroyWindow(ed);
    ed = NULL;
    pump();
}

static void wait_pump(void)
{
    for (int i = 0; i < 10; i++) {
        pump();
        Sleep(20);
    }
}
static LRESULT ask_menu(const char *k, LPARAM lp)
{
    keys = k;
    idles = had_menu = 0;
    at.x = (short)LOWORD(lp);
    at.y = (short)HIWORD(lp);
    LRESULT r = SendMessageA(ed, WM_CONTEXTMENU, (WPARAM)ed, lp);
    if (!had_menu)
        put("no-menu");
    pump();
    return r;
}
static LPARAM point(int x, int y)
{
    POINT p = { x, y };
    ClientToScreen(ed, &p);
    return MAKELPARAM(p.x, p.y);
}
static void what_is_left(void)
{
    char t[64], c[96];
    DWORD s = (DWORD)SendMessageA(ed, EM_GETSEL, 0, 0);
    GetWindowTextA(ed, t, sizeof t);
    wsprintfA(c, "\"%s\" %d-%d", t, LOWORD(s), HIWORD(s));
    put(c);
    if (OpenClipboard(top)) {
        HGLOBAL g = GetClipboardData(CF_TEXT);
        const char *p = g ? GlobalLock(g) : NULL;
        wsprintfA(c, "clip=%s", p ? p : "none");
        put(c);
        if (p)
            GlobalUnlock(g);
        CloseClipboard();
    }
}

static void items(void)
{
    clip(CF_TEXT, "xy");
    make(WS_BORDER, "hello world", 2, 5);
    texts = 1;
    put2("answer %ld", ask_menu(NULL, point(10, 5)), 0);
    texts = 0;
    gone();
    is("items");
}

/* the items that can be chosen: undo, cut, copy, paste, delete, select all */
static void states(void)
{
    static const struct { const char *name; DWORD style; const char *text; int a, b; const char *clip; UINT fmt; int how; } c[] = {
        { "empty", 0, "", 0, 0, NULL, 0, 0 },
        { "text", 0, "hello", 0, 0, NULL, 0, 0 },
        { "part", 0, "hello", 1, 3, NULL, 0, 0 },
        { "all", 0, "hello", 0, -1, NULL, 0, 0 },
        { "backwards", 0, "hello", 5, 0, NULL, 0, 0 },
        { "clip", 0, "hello", 0, 0, "ab", CF_TEXT, 0 },
        { "emptyclip", 0, "hello", 0, 0, "", CF_TEXT, 0 },
        { "oemclip", 0, "hello", 0, 0, "ab", CF_OEMTEXT, 0 },
        { "otherclip", 0, "hello", 0, 0, "ab", CF_SYLK, 0 },
        { "typed", 0, "hello", 5, 5, NULL, 0, 1 },
        { "typedempty", 0, "h", 1, 1, NULL, 0, 2 },
        { "readonly", ES_READONLY, "hello", 1, 3, "ab", CF_TEXT, 0 },
        { "readonlynosel", ES_READONLY, "hello", 1, 1, "ab", CF_TEXT, 0 },
        { "typedreadonly", 0, "hello", 1, 3, "ab", CF_TEXT, 3 },
        { "password", ES_PASSWORD, "hello", 1, 3, "ab", CF_TEXT, 0 },
        { "passwordro", ES_PASSWORD | ES_READONLY, "hello", 1, 3, "ab", CF_TEXT, 0 },
        { "multi", ES_MULTILINE, "hello", 1, 3, "ab", CF_TEXT, 0 },
        { "multiall", ES_MULTILINE, "hello", 0, -1, "ab", CF_TEXT, 0 },
        { "multiempty", ES_MULTILINE, "", 0, 0, "ab", CF_TEXT, 0 },
        { "multityped", ES_MULTILINE, "hello", 5, 5, "ab", CF_TEXT, 1 },
        { "multipassword", ES_MULTILINE | ES_PASSWORD, "hello", 1, 3, "ab", CF_TEXT, 0 },
        { "multipasschar", ES_MULTILINE, "hello", 1, 3, "ab", CF_TEXT, 5 },
        { "multireadonly", ES_MULTILINE | ES_READONLY, "hello", 1, 3, "ab", CF_TEXT, 0 },
        { "number", ES_NUMBER, "123", 1, 2, "ab", CF_TEXT, 0 },
        { "disabled", WS_DISABLED, "hello", 1, 3, "ab", CF_TEXT, 0 },
        { "full", 0, "hello", 0, 0, "ab", CF_TEXT, 4 },
    };
    for (unsigned i = 0; i < sizeof c / sizeof *c; i++) {
        clip(c[i].fmt, c[i].clip);
        make(c[i].style, c[i].text, c[i].a, c[i].b);
        if (c[i].how == 1 || c[i].how == 3)
            SendMessageA(ed, WM_CHAR, 'x', 1);
        if (c[i].how == 2)
            SendMessageA(ed, WM_CHAR, 8, 1);
        if (c[i].how == 3) {
            SendMessageA(ed, EM_SETREADONLY, TRUE, 0);
            SendMessageA(ed, EM_SETSEL, 0, 2);
        }
        if (c[i].how == 4)
            SendMessageA(ed, EM_LIMITTEXT, 5, 0);
        if (c[i].how == 5)
            SendMessageA(ed, EM_SETPASSWORDCHAR, '#', 0);
        put2("hides %lX", SendMessageA(ed, EM_GETPASSWORDCHAR, 0, 0), 0);
        ask_menu(NULL, point(10, 5));
        gone();
        is(c[i].name);
    }
}

/* the messages around it, with nothing chosen and with each item */
static void choices(void)
{
    static const char k[7][10] = {
        { 0 },
        { VK_DOWN, VK_RETURN },
        { VK_DOWN, VK_DOWN, VK_RETURN },
        { VK_DOWN, VK_DOWN, VK_DOWN, VK_RETURN },
        { VK_DOWN, VK_DOWN, VK_DOWN, VK_DOWN, VK_RETURN },
        { VK_UP, VK_UP, VK_RETURN },
        { VK_UP, VK_RETURN },
    };
    static const char *const what[7] = { "nothing", "undo", "cut", "copy", "paste", "delete", "select all" };
    for (int multi = 0; multi < 2; multi++)
        for (int i = 0; i < 7; i++) {
            clip(CF_TEXT, "new");
            make(multi ? ES_MULTILINE | ES_AUTOVSCROLL : ES_AUTOHSCROLL, "hello", 5, 5);
            SetFocus(ed);
            SendMessageA(ed, WM_CHAR, '!', 1);
            SendMessageA(ed, EM_SETSEL, 1, 3);
            pump();
            on = 1;
            put2("answer %ld", ask_menu(k[i], point(10, 5)), 0);
            on = 0;
            what_is_left();
            gone();
            is(what[i]);
        }
    /* by the keys that move in it */
    static const char click[] = { RIGHT_CLICK, 0 };
    clip(CF_TEXT, "new");
    make(0, "hello", 1, 3);
    SetFocus(ed);
    on = 1;
    ask_menu(click, point(10, 5));
    on = 0;
    what_is_left();
    gone();
    is("a right click on copy");
    static const char downs[] = { VK_DOWN, VK_DOWN, VK_DOWN, VK_DOWN, VK_RETURN, 0 };
    clip(CF_TEXT, "new");
    make(0, "hello", 1, 3);
    on = 1;
    ask_menu(downs, point(10, 5));
    on = 0;
    what_is_left();
    gone();
    is("down four times");
}

/* where it stands, for points inside and outside and for the keyboard */
static void places(void)
{
    static const POINT p[] = { { 10, 5 }, { 0, 0 }, { 149, 59 }, { 150, 60 }, { -1, -1 }, { -20, 30 }, { 200, 100 } };
    char b[40];
    place = 1;
    make(WS_BORDER, "hello world", 4, 4);
    for (int focus = 0; focus < 2; focus++) {
        SetFocus(focus ? ed : top);
        for (unsigned i = 0; i < sizeof p / sizeof *p; i++) {
            ask_menu(NULL, point(p[i].x, p[i].y));
            wsprintfA(b, "place %d,%d focus %d", p[i].x, p[i].y, focus);
            is(b);
        }
        ask_menu(NULL, -1);
        put(GetFocus() == ed ? "focus" : "no focus");
        is("place of the keys");
    }
    gone();
    make(ES_MULTILINE | WS_VSCROLL | WS_HSCROLL, "a\r\nbcd\r\ndefg", 11, 11);
    SetFocus(ed);
    ask_menu(NULL, -1);
    is("place of the keys, multi-line");
    RECT r;
    GetWindowRect(ed, &r);
    ask_menu(NULL, MAKELPARAM(r.right - 5, r.top + 20));
    is("on the scroll bar");
    gone();
    place = 0;
}

/* real ways to it: the button and the keys */
static void ways(void)
{
    clip(CF_TEXT, "new");
    for (int multi = 0; multi < 2; multi++) {
        make(multi ? ES_MULTILINE : 0, "hello world", 1, 3);
        SetFocus(top);
        pump();
        keys = NULL;
        idles = 0;
        on = 1;
        LRESULT r = SendMessageA(ed, WM_RBUTTONDOWN, MK_RBUTTON, MAKELPARAM(40, 5));
        put2("answer %ld", r, 0);
        put(GetFocus() == ed ? "focus" : "no focus");
        put(GetCapture() == ed ? "captured" : "free");
        r = SendMessageA(ed, WM_RBUTTONUP, 0, MAKELPARAM(40, 5));
        put2("answer %ld", r, 0);
        put(GetFocus() == ed ? "focus" : "no focus");
        on = 0;
        pump();
        what_is_left();
        is("the right button");
        SetFocus(ed);
        BYTE ks[256], was[256];
        GetKeyboardState(was);
        GetKeyboardState(ks);
        ks[VK_SHIFT] = 0x80;
        SetKeyboardState(ks);
        idles = 0;
        on = 1;
        put2("answer %ld", SendMessageA(ed, WM_SYSKEYDOWN, VK_F10, 1), 0);
        on = 0;
        SetKeyboardState(was);
        pump();
        is("Shift+F10");
        /* while the left button is down */
        on = 1;
        idles = 0;
        SendMessageA(ed, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(20, 5));
        put(GetCapture() == ed ? "captured" : "free");
        ask_menu(NULL, point(10, 5));
        SendMessageA(ed, WM_RBUTTONDOWN, MK_LBUTTON | MK_RBUTTON, MAKELPARAM(40, 5));
        put(GetCapture() == ed ? "captured" : "free");
        SendMessageA(ed, WM_RBUTTONUP, MK_LBUTTON, MAKELPARAM(40, 5));
        put(GetCapture() == ed ? "captured" : "free");
        SendMessageA(ed, WM_LBUTTONUP, 0, MAKELPARAM(20, 5));
        on = 0;
        is("with the left button down");
        gone();
    }
}

/* the real keys and the real button, through the queue */
static void real(void)
{
    static const char *const who[] = { "the control", "a window" };
    clip(CF_TEXT, "new");
    make(ES_AUTOHSCROLL, "hello world", 1, 3);
    for (int i = 0; i < 2; i++) {
        SetFocus(i ? top : ed);
        pump();
        keys = NULL;
        idles = 0;
        on = 1;
        keybd_event(VK_APPS, 0x5D, KEYEVENTF_EXTENDEDKEY, 0);
        wait_pump();
        put("released");
        keybd_event(VK_APPS, 0x5D, KEYEVENTF_EXTENDEDKEY | KEYEVENTF_KEYUP, 0);
        wait_pump();
        put("| shift F10");
        idles = 0;
        keybd_event(VK_SHIFT, 0x2A, 0, 0);
        keybd_event(VK_F10, 0x44, 0, 0);
        wait_pump();
        put("released");
        keybd_event(VK_F10, 0x44, KEYEVENTF_KEYUP, 0);
        keybd_event(VK_SHIFT, 0x2A, KEYEVENTF_KEYUP, 0);
        wait_pump();
        on = 0;
        is(who[i]);
    }
    SetFocus(top);
    SetCursorPos(130, 60);
    pump();
    on = 1;
    idles = 0;
    mouse_event(MOUSEEVENTF_RIGHTDOWN, 0, 0, 0, 0);
    wait_pump();
    put("released");
    mouse_event(MOUSEEVENTF_RIGHTUP, 0, 0, 0, 0);
    wait_pump();
    on = 0;
    is("the mouse");
    gone();
}

/* cutting and copying by other ways, a password in more lines, a combo box */
static void others(void)
{
    static const char copy[] = { VK_DOWN, VK_DOWN, VK_DOWN, VK_RETURN, 0 };
    static const struct { const char *name; UINT m, k, with; } c[] = {
        { "WM_CUT", WM_CUT, 0, 0 },
        { "Ctrl+X", WM_CHAR, 24, 0 },
        { "Ctrl+C", WM_CHAR, 3, 0 },
        { "Ctrl+V", WM_CHAR, 22, 0 },
        { "Ctrl+Z", WM_CHAR, 26, 0 },
        { "Shift+Delete", WM_KEYDOWN, VK_DELETE, VK_SHIFT },
        { "Shift+Insert", WM_KEYDOWN, VK_INSERT, VK_SHIFT },
        { "Ctrl+Insert", WM_KEYDOWN, VK_INSERT, VK_CONTROL },
        { "Delete", WM_KEYDOWN, VK_DELETE, 0 },
        { "Backspace", WM_CHAR, 8, 0 },
        { "Alt+Backspace", WM_SYSKEYDOWN, VK_BACK, VK_MENU },
        { "EM_UNDO", EM_UNDO, 0, 0 },
    };
    BYTE ks[256], was[256];
    char b[64];
    GetKeyboardState(was);
    for (int multi = 0; multi < 2; multi++)
        for (unsigned i = 0; i < sizeof c / sizeof *c; i++) {
            clip(CF_TEXT, "new");
            make(multi ? ES_MULTILINE | ES_AUTOVSCROLL : ES_AUTOHSCROLL, "hello", 5, 5);
            SetFocus(ed);
            SendMessageA(ed, WM_CHAR, '!', 1);
            SendMessageA(ed, EM_SETSEL, 1, 3);
            pump();
            GetKeyboardState(ks);
            if (c[i].with) {
                ks[c[i].with] = 0x80;
                SetKeyboardState(ks);
            }
            on = 1;
            SendMessageA(ed, c[i].m, c[i].k, c[i].with == VK_MENU ? 0x20000001 : 1);
            on = 0;
            SetKeyboardState(was);
            what_is_left();
            gone();
            wsprintfA(b, "%s%s", c[i].name, multi ? ", multi-line" : "");
            is(b);
        }
    clip(CF_TEXT, "new");
    make(ES_MULTILINE | ES_PASSWORD, "hello", 1, 3);
    SetFocus(ed);
    ask_menu(copy, point(10, 5));
    what_is_left();
    gone();
    is("copy of a password in more lines");
    HWND cb = CreateWindowExA(0, "COMBOBOX", "", WS_CHILD | WS_VISIBLE | CBS_DROPDOWN, 100, 50, 150, 100, top, (HMENU)8,
                              GetModuleHandleA(NULL), NULL);
    SetWindowTextA(cb, "hello");
    ed = GetWindow(cb, GW_CHILD);
    old_edit = (WNDPROC)SetWindowLongA(ed, GWL_WNDPROC, (LONG)edit_hook);
    SetFocus(cb);
    SendMessageA(ed, EM_SETSEL, 1, 3);
    pump();
    on = 1;
    ask_menu(NULL, point(10, 5));
    on = 0;
    DestroyWindow(cb);
    pump();
    is("a combo box");
    static const char destroy[] = { DESTROY, 0 };
    make(0, "hello", 1, 3);
    SetFocus(ed);
    ask_menu(destroy, point(10, 5));
    put(IsWindow(ed) ? "there" : "gone");
    is("destroyed under its menu");
    /* the frame and the middle */
    ed = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "hello", WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE, 100, 50, 151, 61, top,
                         (HMENU)7, GetModuleHandleA(NULL), NULL);
    old_edit = (WNDPROC)SetWindowLongA(ed, GWL_WNDPROC, (LONG)edit_hook);
    place = 1;
    ask_menu(NULL, -1);
    place = 0;
    gone();
    is("the middle");
}

/* numbers sent as a command are not the menu's */
static void commands(void)
{
    static const UINT id[] = { WM_UNDO, WM_CUT, WM_COPY, WM_PASTE, WM_CLEAR, EM_UNDO, EM_SETSEL, 1, 2, 3, 4, 5, 6 };
    char b[32];
    for (unsigned i = 0; i < sizeof id / sizeof *id; i++) {
        clip(CF_TEXT, "new");
        make(0, "hello", 5, 5);
        SendMessageA(ed, WM_CHAR, '!', 1);
        SendMessageA(ed, EM_SETSEL, 1, 3);
        SendMessageA(ed, WM_COMMAND, id[i], 0);
        what_is_left();
        gone();
        wsprintfA(b, "command %X", id[i]);
        is(b);
    }
}

/* the other program (/M): opens a menu and is ended there */
void menu_child_main(void)
{
    WNDCLASSA wc = { .lpfnWndProc = DefWindowProcA, .hInstance = GetModuleHandleA(NULL), .lpszClassName = "FMENUEND" };
    RegisterClassA(&wc);
    HWND h = CreateWindowExA(0, "FMENUEND", "", WS_POPUP | WS_VISIBLE, 420, 20, 60, 40, NULL, NULL, wc.hInstance, NULL);
    HMENU m = CreatePopupMenu();
    AppendMenuA(m, MF_STRING, 1, "one");
    TrackPopupMenu(m, 0, 430, 30, 0, h, NULL);
    ExitProcess(1);                     /* the menu ended by itself */
}

/* a program ended with its menu open leaves the menus of the others working */
static void ended(void)
{
    char line[MAX_PATH + 8];
    STARTUPINFOA si = { .cb = sizeof si };
    PROCESS_INFORMATION pi;
    DWORD code = 0;
    GetModuleFileNameA(NULL, line, MAX_PATH);
    lstrcatA(line, " /M");
    if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
        fail(CHECK, "a program with a menu");
    HWND mw = NULL;
    for (int i = 0; i < 500 && !mw; i++) {
        pump();
        Sleep(20);
        mw = FindWindowA("#32768", NULL);
        if (mw && !IsWindowVisible(mw))
            mw = NULL;
    }
    put(mw ? "its menu" : "no menu");
    wait_pump();
    TerminateProcess(pi.hProcess, 99);
    WaitForSingleObject(pi.hProcess, 10000);
    GetExitCodeProcess(pi.hProcess, &code);
    put2("exit %ld", (long)code, 0);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    wait_pump();
    put(mw && IsWindow(mw) && IsWindowVisible(mw) ? "menu there" : "menu gone");
    put(FindWindowA("FMENUEND", NULL) ? "window there" : "window gone");
    make(0, "hello", 1, 3);
    ask_menu(NULL, point(10, 5));
    gone();
    is("a program ended with its menu open");
}

void test_field_menu(void)
{
    WNDCLASSA wc = { .lpfnWndProc = top_proc, .hInstance = GetModuleHandleA(NULL), .lpszClassName = "FMENUTOP" };
    RegisterClassA(&wc);
    top = CreateWindowExA(WS_EX_TOPMOST, "FMENUTOP", "", WS_POPUP | WS_VISIBLE, 0, 0, 400, 300, NULL, NULL, wc.hInstance, NULL);
    if (!top)
        fail(CHECK, "a window for the EDIT controls");
    SetForegroundWindow(top);
    pump();
    items();
    group("items", 0x86B3419A);
    states();
    group("states", 0x5A0A3759);
    choices();
    group("choices", 0xD81893F2);
    places();
    group("places", 0xBA3464F4);
    ways();
    commands();
    group("messages", 0xEEE3D611);
    real();
    group("keys and mouse", 0xF5FEB54D);
    others();
    group("others", 0xDD8F89CA);
    ended();
    group("ended", 0xEAE4326A);
#ifdef FLDMENU_MAIN
    make(0, "hello", 1, 3);
    SetFocus(ed);
    on = raw = 1;
    static const char c[] = { VK_UP, VK_UP, VK_RETURN, 0 };
    ask_menu(c, point(10, 5));
    on = raw = 0;
    gone();
    is("every message");
#endif
    DestroyWindow(top);
    UnregisterClassA("FMENUTOP", wc.hInstance);
    if (bad)
        fail(CHECK, "the menu of an EDIT control");
}

#ifdef FLDMENU_MAIN
static void say(const char *a)
{
    for (; *a; a++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*a));
}
int len(const char *s) { return lstrlenA(s); }
void note(const char *what) { say("FLDMENU: "); say(what); say("\r\n"); }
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
    for (const char *c = GetCommandLineA(); *c; c++)
        if (c[0] == '/' && c[1] == 'M')
            menu_child_main();
    test_field_menu();
    note("done");
    ExitProcess(0);
}
#endif
