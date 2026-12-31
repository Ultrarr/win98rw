/* SPDX-License-Identifier: GPL-2.0-or-later
 * Dialogs and menus: the messages a program gets around them, their order
 * and the state it finds in them. The wanted texts are what Windows 98 SE
 * gave (docs/testing/win32.md#dialogs-and-menus), but for four that are ours:
 * places and widths, which come from the font; WM_MEASUREITEM's itemWidth,
 * which is not set there and 0 here; "a destroyed bar" and "a click on a
 * window that is not disabled", where each says why. DLGTEST.EXE
 * (ALONE) is only this, for Windows 98 too; it prints every text. */
#include "guitest.h"
#include "words.h"

static int on;

static int other_font;      /* the menu font is not the one SE's sizes were taken with */

static void is(int n, const char *name, const char *want)
{
    line_is(n, name, other_font ? out : want);
}

static const struct { UINT m; const char *s; } names[] = {
    { WM_ENABLE, "enable" }, { WM_CANCELMODE, "cancel" }, { WM_ENTERIDLE, "idle" }, { WM_INITDIALOG, "init" },
    { WM_SHOWWINDOW, "show" }, { WM_ACTIVATE, "active" }, { WM_SETFOCUS, "focus" }, { WM_KILLFOCUS, "kill" },
    { WM_COMMAND, "command" }, { WM_CLOSE, "close" }, { WM_DESTROY, "destroy" }, { WM_NCDESTROY, "ncdestroy" },
    { WM_SETFONT, "font" }, { DM_GETDEFID, "getdef" }, { DM_SETDEFID, "setdef" }, { BM_SETSTYLE, "style" },
    { BM_SETSTATE, "state" }, { BM_CLICK, "click" }, { WM_NEXTDLGCTL, "next" }, { WM_ENTERMENULOOP, "enter" },
    { WM_EXITMENULOOP, "exit" }, { WM_INITMENU, "initmenu" }, { WM_INITMENUPOPUP, "initpopup" },
    { WM_UNINITMENUPOPUP, "uninitpopup" }, { WM_MENUSELECT, "select" }, { WM_MENUCHAR, "char" },
    { WM_MEASUREITEM, "measure" }, { WM_SYSCOMMAND, "syscommand" }, { WM_TIMER, "timer" },
};

static void logm(const char *who, UINT m, WPARAM wp, LPARAM lp, int full)
{
    char b[80];
    for (unsigned i = 0; on && i < sizeof names / sizeof *names; i++)
        if (names[i].m == m) {
            if (full)
                wsprintfA(b, "%s.%s(%X,%lX)", who, names[i].s, wp, lp);
            else
                wsprintfA(b, "%s.%s", who, names[i].s);
            put(b);
        }
}

/* ---------------------------------------------------------------- dialogs */

static HWND owner;
static int idles, mode;

static LRESULT WINAPI owner_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_ENTERIDLE) {
        if (idles++ == 0)
            logm("o", m, 0, 0, 0);
    } else if (m == WM_ENABLE)
        logm(wp ? "o+" : "o-", m, 0, 0, 0);
    else if (m == WM_ACTIVATE)
        logm(LOWORD(wp) ? "o+" : "o-", m, 0, 0, 0);
    else
        logm("o", m, wp, lp, 0);
    return DefWindowProcA(h, m, wp, lp);
}

/* a template in memory */
static WORD tmpl[1024], *tp;
static void words(const char *s)
{
    do
        *tp++ = (BYTE)*s;
    while (*s++);
}
static DLGTEMPLATE *begin(DWORD style, int n)
{
    static const DLGTEMPLATE none;
    DLGTEMPLATE *t = (DLGTEMPLATE *)tmpl;
    *t = none;
    t->style = style;
    t->cdit = (WORD)n;
    t->x = t->y = 10;
    t->cx = 120;
    t->cy = 60;
    tp = (WORD *)(t + 1);
    *tp++ = 0;
    *tp++ = 0;
    words("dlg");
    return t;
}
static void item(const char *cls, const char *text, DWORD style, int id)
{
    tp = (WORD *)(((DWORD)tp + 3) & ~3u);
    DLGITEMTEMPLATE *t = (DLGITEMTEMPLATE *)tp;
    t->style = style | WS_CHILD | WS_VISIBLE;
    t->dwExtendedStyle = 0;
    t->x = (short)((id & 7) * 14);
    t->y = 5;
    t->cx = 13;
    t->cy = 12;
    t->id = (WORD)id;
    tp = (WORD *)(t + 1);
    words(cls);
    words(text);
    *tp++ = 0;
}

static WNDPROC old_button;
static LRESULT WINAPI button_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    char who[8];
    wsprintfA(who, "b%d", GetDlgCtrlID(h));
    if (m == BM_SETSTYLE || m == BM_SETSTATE)
        logm(who, m, wp, lp, 1);
    else if (m == WM_SETFOCUS || m == WM_KILLFOCUS || m == BM_CLICK)
        logm(who, m, wp, lp, 0);
    return CallWindowProcA(old_button, h, m, wp, lp);
}
static void watch(HWND d, int id)
{
    old_button = (WNDPROC)SetWindowLongA(GetDlgItem(d, id), GWL_WNDPROC, (LONG)button_proc);
}

static void state(HWND d)
{
    num("own", IsWindowEnabled(owner));
    num("vis", (GetWindowLongA(d, GWL_STYLE) & WS_VISIBLE) != 0);
    HWND f = GetFocus();
    HWND top = f ? GetAncestor(f, GA_ROOT) : NULL;
    if (!top || (top != d && top != owner))     /* or in another window of the program */
        put("focus=none");
    else if (f == d)
        put("focus=dlg");
    else if (f == owner)
        put("focus=owner");
    else
        num("focus", GetDlgCtrlID(f));
}

enum { PLAIN, QUIT, END_INIT, RET_FALSE, GONE, GONE_LATER, POSTED, TIMED, FALSE_TIMED, STAY };

static INT_PTR WINAPI dlg_proc(HWND d, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_COMMAND)
        logm("d", m, wp, 0, 1);
    else if (m == WM_ACTIVATE)
        logm(LOWORD(wp) ? "d+" : "d-", m, 0, 0, 0);
    else if (m == WM_SHOWWINDOW)
        logm(wp ? "d+" : "d-", m, 0, 0, 0);
    else if (m != DM_GETDEFID)
        logm("d", m, wp, lp, 0);
    switch (m) {
    case WM_INITDIALOG:
        state(d);
        num("wp", wp ? GetDlgCtrlID((HWND)wp) : 0);
        if (mode == END_INIT)
            EndDialog(d, 77);
        else if (mode == GONE)
            DestroyWindow(d);
        else if (mode == TIMED || mode == FALSE_TIMED)
            SetTimer(d, 1, 200, NULL);
        else if (mode != STAY)
            PostMessageA(d, WM_APP, 0, 0);
        return mode != RET_FALSE && mode != FALSE_TIMED;
    case WM_TIMER:
        KillTimer(d, 1);
        /* fall through */
    case WM_APP:
        put("|");
        state(d);
        if (mode == RET_FALSE) {
            SetFocus(d);
            put("|");
            state(d);
        }
        if (mode == QUIT)
            PostQuitMessage(5);
        else if (mode == GONE_LATER)
            DestroyWindow(d);
        else if (mode == POSTED)
            PostMessageA(d, WM_QUIT, 6, 0);
        else {
            put("| end");
            EndDialog(d, 42);
            put("ended |");
            state(d);
        }
        return TRUE;
    }
    return FALSE;
}

static void one_modal(int how, const char *name, const char *want)
{
    begin(WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME, 3);
    item("BUTTON", "a", BS_PUSHBUTTON | WS_TABSTOP, 11);
    item("BUTTON", "b", BS_DEFPUSHBUTTON | WS_TABSTOP, 12);
    item("EDIT", "c", WS_TABSTOP, 13);
    mode = how;
    idles = 0;
    EnableWindow(owner, TRUE);
    SetActiveWindow(owner);
    SetFocus(owner);
    pump();
    out[0] = 0;
    on = 1;
    SetLastError(0xDEAD);
    INT_PTR r = DialogBoxIndirectParamA(GetModuleHandleA(NULL), (DLGTEMPLATE *)tmpl, owner, (DLGPROC)dlg_proc, 0);
    num("| result", r);
    MSG q = { 0 };
    if (PeekMessageA(&q, NULL, WM_QUIT, WM_QUIT, PM_REMOVE) && q.message == WM_QUIT)
        num("quit", (long)q.wParam);
    state(owner);
    on = 0;
    pump();
    is(220, name, want);
}

static HWND edit13;
static LRESULT send_key(HWND d, HWND to, UINT vk)
{
    MSG m = { 0 };
    m.hwnd = to;
    m.message = WM_KEYDOWN;
    m.wParam = vk;
    m.lParam = 1;
    return IsDialogMessageA(d, &m);
}

/* what the buttons hear as the focus and the default button change */
/* the kinds of the two push buttons, the button Enter presses, the focus */
static void kinds(HWND d)
{
    char b[64];
    wsprintfA(b, "%lX%lX,%lX,%X", GetWindowLongA(GetDlgItem(d, 11), GWL_STYLE) & 0xF,
              GetWindowLongA(GetDlgItem(d, 12), GWL_STYLE) & 0xF, SendMessageA(d, DM_GETDEFID, 0, 0),
              GetFocus() ? GetDlgCtrlID(GetFocus()) : 0);
    put(b);
}

static void defaults(void)
{
    begin(WS_POPUP | WS_CAPTION | WS_VISIBLE, 5);
    item("BUTTON", "&a", BS_PUSHBUTTON | WS_TABSTOP, 11);
    item("BUTTON", "&b", BS_DEFPUSHBUTTON | WS_TABSTOP, 12);
    item("EDIT", "c", WS_TABSTOP, 13);
    item("BUTTON", "&d", BS_AUTOCHECKBOX | WS_TABSTOP, 14);
    item("BUTTON", "&n", BS_PUSHBUTTON | BS_NOTIFY | WS_TABSTOP, 15);
    mode = FALSE_TIMED;
    EnableWindow(owner, TRUE);
    SetFocus(owner);
    pump();
    out[0] = 0;
    on = 1;
    HWND f = CreateDialogIndirectParamA(GetModuleHandleA(NULL), (DLGTEMPLATE *)tmpl, owner, (DLGPROC)dlg_proc, 0);
    state(f);
    DestroyWindow(f);
    put("|");
    state(owner);
    on = 0;
    is(220, "a visible modeless dialog",
       "d.command(400000D,0) d.command(300000D,0) d.init own=1 vis=0 focus=owner wp=B d+.show o-.active "
       "d+.active o.kill d.focus d.kill own=1 vis=1 focus=B d-.active o+.active o.focus d.destroy "
       "d.ncdestroy | own=1 vis=1 focus=dlg");
    static const int how[] = { STAY, FALSE_TIMED };
    out[0] = 0;
    for (int i = 0; i < 4; i++) {       /* a push button gets the first focus */
        mode = how[i & 1];
        if (i == 2)
            ((DLGTEMPLATE *)tmpl)->style &= ~WS_VISIBLE;
        put("|");
        f = CreateDialogIndirectParamA(GetModuleHandleA(NULL), (DLGTEMPLATE *)tmpl, owner, (DLGPROC)dlg_proc, 0);
        kinds(f);
        ShowWindow(f, SW_SHOW);
        kinds(f);
        send_key(f, GetFocus(), VK_TAB);
        kinds(f);
        DestroyWindow(f);
    }
    ((DLGTEMPLATE *)tmpl)->style |= WS_VISIBLE;
    is(220, "the first focus and the default button",
       "| own=1 vis=0 focus=owner wp=B 10,534B000C,B 10,534B000C,B 01,534B000C,C "
       "| own=1 vis=0 focus=owner wp=B 01,534B000C,B 01,534B000C,B 01,534B000C,C "
       "| own=1 vis=0 focus=owner wp=B 10,534B000C,B 10,534B000C,B 01,534B000C,C "
       "| own=1 vis=0 focus=owner wp=B 01,534B000C,0 01,534B000C,B 01,534B000C,C");
    mode = STAY;
    HWND d = CreateDialogIndirectParamA(GetModuleHandleA(NULL), (DLGTEMPLATE *)tmpl, owner, NULL, 0);
    for (int i = 11; i <= 15; i++)
        if (i != 13)
            watch(d, i);
    SetWindowLongA(d, DWL_DLGPROC, (LONG)dlg_proc);
    edit13 = GetDlgItem(d, 13);
    out[0] = 0;
    on = 1;
    state(d);
    num("def", SendMessageA(d, DM_GETDEFID, 0, 0));
    static const int to[] = { 13, 14, 15, 11, 12, 13 };
    for (unsigned i = 0; i < sizeof to / sizeof *to; i++) {
        put("|");
        SendMessageA(d, WM_NEXTDLGCTL, (WPARAM)GetDlgItem(d, to[i]), TRUE);
    }
    is(220, "WM_NEXTDLGCTL to a control",
       "own=1 vis=1 focus=B def=534B000C | d.next b11.kill d.command(100000D,0) b12.style(0,1) "
       "b12.style(1,1) | d.next d.command(200000D,0) b14.focus | d.next b14.kill b15.focus "
       "d.command(6000F,0) b12.style(0,1) b15.style(1,1) | d.next b15.kill d.command(7000F,0) b11.focus "
       "b15.style(0,1) b11.style(1,1) | d.next b11.kill b12.focus b11.style(0,1) b12.style(1,1) | d.next "
       "b12.kill d.command(100000D,0) b12.style(0,1) b12.style(1,1)");
    for (int i = 0; i < 6; i++) {
        put("|");
        send_key(d, GetFocus(), VK_TAB);
    }
    is(220, "Tab",
       "| d.command(200000D,0) b14.focus | b14.kill b15.focus d.command(6000F,0) b12.style(0,1) "
       "b15.style(1,1) | b15.kill d.command(7000F,0) b11.focus b15.style(0,1) b11.style(1,1) | b11.kill "
       "b12.focus b11.style(0,1) b12.style(1,1) | b12.kill d.command(100000D,0) b12.style(0,1) "
       "b12.style(1,1) | d.command(200000D,0) b14.focus");
    for (int i = 0; i < 5; i++) {
        put("|");
        SendMessageA(d, WM_NEXTDLGCTL, i >= 3, FALSE);
        state(d);
    }
    is(220, "WM_NEXTDLGCTL onwards and back",
       "| d.next b14.kill b15.focus d.command(6000F,0) b12.style(0,1) b15.style(1,1) own=1 vis=1 focus=F | "
       "d.next b15.kill d.command(7000F,0) b11.focus b15.style(0,1) b11.style(1,1) own=1 vis=1 focus=B | "
       "d.next b11.kill b12.focus b11.style(0,1) b12.style(1,1) own=1 vis=1 focus=C | d.next b12.kill "
       "b11.focus b12.style(0,1) b11.style(1,1) own=1 vis=1 focus=B | d.next b11.kill b15.focus "
       "d.command(6000F,0) b11.style(0,1) b15.style(1,1) own=1 vis=1 focus=F");
    SetFocus(edit13);
    pump();
    out[0] = 0;
    SendMessageA(d, DM_SETDEFID, 11, 0);
    num("| def", SendMessageA(d, DM_GETDEFID, 0, 0));
    SendMessageA(d, DM_SETDEFID, 14, 0);
    num("| def", SendMessageA(d, DM_GETDEFID, 0, 0));
    SendMessageA(d, DM_SETDEFID, 99, 0);
    num("| def", SendMessageA(d, DM_GETDEFID, 0, 0));
    SendMessageA(d, DM_SETDEFID, 12, 0);
    is(220, "DM_SETDEFID",
       "d.setdef b15.style(0,1) b11.style(1,1) | def=534B000B d.setdef b11.style(0,1) b11.style(1,1) | "
       "def=534B000E d.setdef | def=534B0063 d.setdef b11.style(0,1) b12.style(1,1)");
    send_key(d, edit13, VK_RETURN);
    put("|");
    SetFocus(GetDlgItem(d, 11));
    put("|");
    send_key(d, GetDlgItem(d, 11), VK_RETURN);
    put("|");
    SetFocus(GetDlgItem(d, 14));
    put("|");
    send_key(d, GetDlgItem(d, 14), VK_RETURN);
    put("|");
    send_key(d, GetDlgItem(d, 14), VK_ESCAPE);
    put("|");
    EnableWindow(GetDlgItem(d, 12), FALSE);
    send_key(d, GetDlgItem(d, 14), VK_RETURN);
    put("|");
    is(220, "Enter and Escape",
       "d.command(C,0) | d.command(200000D,0) b11.focus | d.command(C,0) | b11.kill b14.focus | "
       "d.command(C,0) | d.command(2,0) | |");
    EnableWindow(GetDlgItem(d, 12), TRUE);
    MSG c = { 0 };
    c.hwnd = GetDlgItem(d, 14);
    c.message = WM_CHAR;
    c.wParam = 'a';
    c.lParam = 1;
    IsDialogMessageA(d, &c);
    put("|");
    c.hwnd = GetFocus();
    c.wParam = 'd';
    IsDialogMessageA(d, &c);
    put("|");
    pump();
    is(220, "a mnemonic",
       "b11.state(1,0) b11.state(0,0) d.command(B,0) | b14.click b14.state(1,0) b14.state(0,0) "
       "d.command(E,0) |");
    SetFocus(edit13);
    put("|");
    SendMessageA(d, WM_ACTIVATE, WA_INACTIVE, 0);
    put("|");
    SendMessageA(d, WM_ACTIVATE, WA_ACTIVE, 0);
    state(d);
    put("|");
    SetFocus(d);
    state(d);
    put("|");
    ShowWindow(d, SW_HIDE);
    state(d);
    is(220, "activation",
       "b14.kill d.command(100000D,0) | d-.active b12.style(0,1) | d+.active own=1 vis=1 focus=D | d.command(200000D,0) "
       "d.focus d.kill b11.focus own=1 vis=1 focus=B | d-.show d-.active o+.active b11.kill o.focus own=1 "
       "vis=0 focus=owner");
    on = 0;
    HWND b15 = GetDlgItem(d, 15);
    static const WORD style[] = { 0xFFF1, 0, 0x4020, 1 };
    out[0] = 0;
    for (unsigned i = 0; i < sizeof style / sizeof *style; i++) {
        num("before", GetWindowLongA(b15, GWL_STYLE));
        SendMessageA(b15, BM_SETSTYLE, style[i], FALSE);
        num("after", GetWindowLongA(b15, GWL_STYLE));
    }
    is(220, "BM_SETSTYLE",
       "before=50014000 after=50014001 before=50014001 after=50014000 before=50014000 after=50014000 "
       "before=50014000 after=50014001");
    DestroyWindow(d);
}

/* ------------------------------------------------------------------ menus */

static HMENU bar, pop, sub;
static int todo;
static const char *keys;

static const char *menu_name(HMENU m)
{
    return m == bar ? "bar" : m == pop ? "pop" : m == sub ? "sub" : m ? "?" : "0";
}

static void bar_info(HWND h)
{
    BOOL (WINAPI *get)(HWND, LONG, LONG, MENUBARINFO *) =
        (BOOL (WINAPI *)(HWND, LONG, LONG, MENUBARINFO *))GetProcAddress(GetModuleHandleA("USER32"), "GetMenuBarInfo");
    static const struct { LONG o, i; } q[] = { { OBJID_MENU, 0 }, { OBJID_MENU, 1 }, { OBJID_MENU, 2 },
                                               { OBJID_CLIENT, 0 }, { OBJID_CLIENT, 1 }, { OBJID_SYSMENU, 0 } };
    for (unsigned k = 0; k < sizeof q / sizeof *q; k++) {
        MENUBARINFO i = { sizeof i };
        HWND w = q[k].o == OBJID_CLIENT ? FindWindowA("#32768", NULL) : h;
        if (!w || !get || !get(w, q[k].o, q[k].i, &i)) {
            put("no");
            continue;
        }
        char b[80];
        wsprintfA(b, "%s,%s,%d%d", menu_name(i.hMenu), i.hwndMenu ? "w" : "0", !!i.fBarFocused, !!i.fFocused);
        put(b);
    }
}

static LRESULT WINAPI menu_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    char b[96];
    if (m == WM_ENTERIDLE) {
        if (todo) {
            put("| idle");
            bar_info(h);
            if (keys && *keys)
                PostMessageA(h, WM_KEYDOWN, (BYTE)*keys++, 1);
            else
                PostMessageA(h, WM_CANCELMODE, 0, 0);
        }
        return 0;
    }
    if (todo && m == WM_MENUSELECT) {
        wsprintfA(b, "select(%s%X,%X,%s)", HIWORD(wp) & MF_POPUP ? "#" : "", LOWORD(wp), HIWORD(wp), menu_name((HMENU)lp));
        put(b);
    } else if (todo && (m == WM_INITMENU || m == WM_INITMENUPOPUP || m == WM_UNINITMENUPOPUP)) {
        wsprintfA(b, "%s(%s,%lX)", m == WM_INITMENU ? "initmenu" : m == WM_INITMENUPOPUP ? "initpopup" : "uninitpopup",
                  menu_name((HMENU)wp), lp);
        put(b);
    } else if (todo && (m == WM_ENTERMENULOOP || m == WM_EXITMENULOOP || m == WM_COMMAND || m == WM_MENUCHAR)) {
        wsprintfA(b, "%s(%X)", m == WM_COMMAND ? "command" : m == WM_ENTERMENULOOP ? "enter" : m == WM_MENUCHAR ? "char" : "exit", wp);
        put(b);
    }
    if (m == WM_MEASUREITEM) {
        MEASUREITEMSTRUCT *s = (MEASUREITEMSTRUCT *)lp;
        wsprintfA(b, "measure(%u,%u,%u,%lu)", s->itemID, s->itemWidth, s->itemHeight, s->itemData);
        put(b);
        s->itemWidth = 30;
        s->itemHeight = 25;
        return TRUE;
    }
    return DefWindowProcA(h, m, wp, lp);
}

static void items(HMENU m)
{
    for (int i = 0; i < GetMenuItemCount(m); i++) {
        MENUITEMINFOA t = { sizeof t };
        t.fMask = MIIM_FTYPE | MIIM_STATE | MIIM_ID | MIIM_SUBMENU | MIIM_BITMAP | MIIM_DATA;
        char b[96];
        GetMenuItemInfoA(m, (UINT)i, TRUE, &t);
        char id[16];
        wsprintfA(id, "%X", t.wID);
        if (t.hSubMenu && t.wID == (UINT)t.hSubMenu)
            lstrcpyA(id, "sub");
        UINT st = GetMenuState(m, (UINT)i, MF_BYPOSITION);
        wsprintfA(b, "%X/%X/%s/%lX/%lX/%X", t.fType, t.fState, id, (DWORD)t.hbmpItem, t.dwItemData, st);
        put(b);
    }
}

static void menu_items(HWND w)
{
    HMENU m = CreatePopupMenu(), s = CreatePopupMenu();
    AppendMenuA(s, MF_STRING, 1, "x");
    AppendMenuA(s, MF_STRING, 2, "y");
    AppendMenuA(m, MF_SEPARATOR, 5, NULL);
    AppendMenuA(m, MF_SEPARATOR | MF_CHECKED, 6, "text");
    AppendMenuA(m, MF_STRING, 7, NULL);
    AppendMenuA(m, MF_STRING, 7, "");
    AppendMenuA(m, MF_POPUP | MF_GRAYED, (UINT_PTR)s, "sub");
    AppendMenuA(m, MF_OWNERDRAW | MF_DISABLED, 8, (LPCSTR)123);
    AppendMenuA(m, MF_BITMAP, 9, (LPCSTR)HBMMENU_MBAR_CLOSE);
    AppendMenuA(m, MF_STRING | MF_DEFAULT | MF_HILITE | MF_MENUBREAK, 10, "z");
    items(m);
    is(237, "items of AppendMenu",
       "800/3/5/0/0/803 800/B/6/0/0/80B 800/3/7/0/0/803 0/0/7/0/0/0 0/1/sub/0/0/211 100/2/8/0/7B/102 "
       "0/0/9/5/0/4 40/80/A/0/0/C0");
    /* which item a command names */
    num("sep", (long)GetMenuState(m, 5, MF_BYCOMMAND));
    num("sub", (long)GetMenuState(m, 2, MF_BYCOMMAND));
    num("popup", (long)GetMenuState(m, (UINT)s, MF_BYCOMMAND));
    static const UINT en[] = { MF_GRAYED, MF_DISABLED, MF_GRAYED | MF_DISABLED, MF_ENABLED };
    for (int k = 0; k < 8; k++) {
        UINT old = (UINT)EnableMenuItem(m, k < 4 ? 7 : 8, MF_BYPOSITION | en[k & 3]);
        num("old", (long)old);
        num("now", (long)GetMenuState(m, k < 4 ? 7 : 8, MF_BYPOSITION));
    }
    num("append", AppendMenuA(m, MF_POPUP, 0x999, "bad"));
    num("insert", InsertMenuA(m, 0x4321, MF_BYCOMMAND, 12, "end"));
    num("insert", InsertMenuA(m, 2, MF_BYCOMMAND, 13, "in the submenu"));
    num("items", GetMenuItemCount(m));
    num("items", GetMenuItemCount(s));
    num("insert", InsertMenuA(m, 99, MF_BYPOSITION, 14, "past the end"));
    num("items", GetMenuItemCount(m));
    num("modify", ModifyMenuA(m, 7, MF_BYPOSITION | MF_CHECKED, 10, "z"));
    num("now", (long)GetMenuState(m, 7, MF_BYPOSITION));
    num("delete", DeleteMenu(m, 13, MF_BYCOMMAND));
    while (GetMenuItemCount(m) > 8)
        RemoveMenu(m, 8, MF_BYPOSITION);
    is(237, "commands",
       "sep=803 sub=0 popup=211 old=0 now=C1 old=1 now=C3 old=3 now=C3 old=3 now=C0 old=FFFFFFFF "
       "now=FFFFFFFF old=FFFFFFFF now=FFFFFFFF old=FFFFFFFF now=FFFFFFFF old=FFFFFFFF now=FFFFFFFF append=0 "
       "insert=1 insert=1 items=9 items=3 insert=1 items=A modify=1 now=88 delete=1");
    num("check", (long)CheckMenuItem(m, 1, MF_BYPOSITION | MF_CHECKED));
    num("check", (long)CheckMenuItem(m, 1, MF_BYPOSITION));
    num("enable", EnableMenuItem(m, 0, MF_BYPOSITION | MF_ENABLED));
    num("enable", EnableMenuItem(m, 5, MF_BYPOSITION | MF_GRAYED));
    num("enable", EnableMenuItem(m, 5, MF_BYPOSITION | MF_DISABLED));
    num("enable", EnableMenuItem(m, 5, MF_BYPOSITION));
    num("enable", EnableMenuItem(m, 55, MF_BYPOSITION));
    num("default", SetMenuDefaultItem(m, 0, TRUE));
    num("get", (long)GetMenuDefaultItem(m, TRUE, 0));
    num("default", SetMenuDefaultItem(m, 4, TRUE));
    num("get", (long)GetMenuDefaultItem(m, TRUE, 0));
    num("get", GetMenuDefaultItem(m, FALSE, 0) == (UINT)s);
    num("get", (long)GetMenuDefaultItem(m, TRUE, GMDI_GOINTOPOPUPS));
    num("default", SetMenuDefaultItem(s, 1, TRUE));
    num("get", (long)GetMenuDefaultItem(m, TRUE, GMDI_GOINTOPOPUPS));
    num("get", (long)GetMenuDefaultItem(m, FALSE, GMDI_GOINTOPOPUPS));
    num("default", SetMenuDefaultItem(m, 1, FALSE));
    num("default", SetMenuDefaultItem(m, 10, FALSE));
    num("get", (long)GetMenuDefaultItem(m, FALSE, 0));
    EnableMenuItem(m, 7, MF_BYPOSITION | MF_GRAYED);
    num("get", (long)GetMenuDefaultItem(m, FALSE, 0));
    num("get", (long)GetMenuDefaultItem(m, FALSE, GMDI_USEDISABLED));
    items(m);
    is(237, "states and the default item",
       "check=8 check=8 enable=3 enable=2 enable=3 enable=3 enable=FFFFFFFF default=0 get=FFFFFFFF default=1 "
       "get=FFFFFFFF get=0 get=FFFFFFFF default=1 get=FFFFFFFF get=FFFFFFFF default=0 default=1 get=A "
       "get=FFFFFFFF get=A 800/0/5/0/0/800 800/3/6/0/0/803 800/3/7/0/0/803 0/0/7/0/0/0 0/1/sub/0/0/211 "
       "100/0/8/0/7B/100 0/0/9/5/0/4 0/1089/A/0/0/1089");

    MENUITEMINFOA t = { sizeof t };
    t.fMask = MIIM_STATE;
    t.fState = MFS_CHECKED;
    num("set", SetMenuItemInfoA(m, 2, TRUE, &t));
    t.fMask = MIIM_ID;
    t.wID = 77;
    num("id", SetMenuItemInfoA(m, 4, TRUE, &t));
    num("found", (long)GetMenuState(m, 77, 0));
    num("itemid", (long)GetMenuItemID(m, 4));
    t.fMask = MIIM_TYPE;
    t.fType = MFT_STRING;
    t.dwTypeData = (LPSTR)"new";
    num("type", SetMenuItemInfoA(m, 0, TRUE, &t));
    t.fMask = MIIM_FTYPE;
    t.fType = MFT_RADIOCHECK;
    num("ftype", SetMenuItemInfoA(m, 3, TRUE, &t));
    t.fMask = MIIM_DATA;
    t.dwItemData = 0x99;
    num("data", SetMenuItemInfoA(m, 3, TRUE, &t));
    t.fMask = MIIM_SUBMENU;
    t.hSubMenu = NULL;
    num("nosub", SetMenuItemInfoA(m, 4, TRUE, &t));
    t.fMask = MIIM_STATE | MIIM_ID;
    t.fState = MFS_DEFAULT;
    t.wID = 11;
    num("insert", InsertMenuItemA(m, 77, FALSE, &t));
    num("insert", InsertMenuItemA(m, 1234, FALSE, &t));
    num("insert", InsertMenuItemA(m, 1234, TRUE, &t));
    items(m);
    num("sub", IsMenu(s));
    is(237, "SetMenuItemInfo",
       "set=1 id=1 found=211 itemid=FFFFFFFF type=1 ftype=1 data=1 nosub=1 insert=1 insert=1 insert=1 "
       "0/0/5/0/0/0 800/3/6/0/0/803 800/B/7/0/0/80B 200/0/7/0/99/200 0/1000/B/0/0/1000 0/1/4D/0/0/1 "
       "100/0/8/0/7B/100 0/0/9/5/0/4 0/1089/A/0/0/1089 0/1000/B/0/0/1000 0/1000/B/0/0/1000 sub=0");
    DestroyMenu(m);

    m = GetSystemMenu(w, FALSE);
    items(m);
    MENUINFO mi = { sizeof mi };
    mi.fMask = MIM_STYLE | MIM_MAXHEIGHT | MIM_HELPID | MIM_MENUDATA;
    GetMenuInfo(m, &mi);
    num("style", (long)mi.dwStyle);
    num("max", (long)mi.cyMax);
    is(237, "the system menu",
       "0/0/F120/9/0/0 0/0/F010/0/0/0 0/0/F000/0/0/0 0/0/F020/B/0/0 0/0/F030/A/0/0 800/3/0/0/0/803 "
       "0/0/F060/8/0/0 style=4000000 max=0");
}

static void menu_rects(HWND w, HMENU m, int n)
{
    RECT f = { 0 }, r;
    for (int i = 0; i < n; i++) {
        SetRect(&r, -1, -1, -1, -1);
        if (!GetMenuItemRect(w, m, (UINT)i, &r)) {
            put("norect");
            continue;
        }
        if (!i)
            f = r;
        char b[64];
        wsprintfA(b, "%ld,%ld,%ld,%ld", r.left - f.left, r.top - f.top, r.right - f.left, r.bottom - f.top);
        put(b);
    }
}

/* the width of a text in the menu font: the system disk has another one */
static int menu_text(HWND w, const char *s)
{
    NONCLIENTMETRICSA nc;
    nc.cbSize = sizeof nc;
    if (!SystemParametersInfoA(SPI_GETNONCLIENTMETRICS, sizeof nc, &nc, 0))
        return 0;
    HFONT f = CreateFontIndirectA(&nc.lfMenuFont);
    HDC dc = GetDC(w);
    HGDIOBJ old = SelectObject(dc, f);
    SIZE z = { 0, 0 };
    GetTextExtentPoint32A(dc, s, (int)len(s), &z);
    SelectObject(dc, old);
    ReleaseDC(w, dc);
    DeleteObject(f);
    return z.cx;
}

static void menu_loop(HWND w, const char *k, WPARAM cmd, LPARAM lp, const char *name, const char *want)
{
    out[0] = 0;
    keys = k;
    todo = 1;
    if (cmd)
        SendMessageA(w, WM_SYSCOMMAND, cmd, lp);
    else {
        SetLastError(0xDEAD);
        num("result", TrackPopupMenu(pop, (UINT)lp, 60, 60, 0, w, NULL));
        num("error", (long)GetLastError());
    }
    put("| after");
    pump();
    todo = 0;
    is(237, name, want);
}

static const char down[] = { VK_DOWN, 0 };
static const char twice[] = { VK_DOWN, VK_DOWN, VK_DOWN, VK_RETURN, 0 };
static const char right[] = { VK_DOWN, VK_DOWN, VK_RIGHT, VK_DOWN, VK_LEFT, VK_ESCAPE, 0 };
static const char into[] = { VK_DOWN, VK_DOWN, VK_RIGHT, VK_RETURN, 0 };
static const char walk[] = { VK_DOWN, VK_RIGHT, VK_RIGHT, VK_LEFT, VK_ESCAPE, VK_ESCAPE, 0 };
static const char enter[] = { VK_DOWN, VK_RETURN, 0 };
static const char grey[] = { VK_UP, VK_RETURN, 0 };

static void menu_loops(HWND w)
{
    bar = CreateMenu();
    pop = CreatePopupMenu();
    sub = CreatePopupMenu();
    AppendMenuA(sub, MF_STRING, 21, "&one");
    AppendMenuA(sub, MF_STRING, 22, "&two");
    AppendMenuA(pop, MF_STRING, 31, "&first");
    AppendMenuA(pop, MF_SEPARATOR, 0, NULL);
    AppendMenuA(pop, MF_POPUP, (UINT_PTR)sub, "&second");
    AppendMenuA(pop, MF_STRING, 32, "&third");
    AppendMenuA(pop, MF_STRING | MF_GRAYED, 33, "&grey");
    menu_loop(w, "", 0, 0, "popup: cancelled",
              "enter(1) initmenu(pop,0) initpopup(pop,0) | idle no no no pop,0,11 pop,0,10 ?,0,00 "
              "uninitpopup(pop,0) select(#0,FFFF,0) exit(1) result=1 error=0 | after");
    menu_loop(w, down, 0, 0, "popup: Down",
              "enter(1) initmenu(pop,0) initpopup(pop,0) | idle no no no pop,0,11 pop,0,10 ?,0,00 "
              "select(1F,80,pop) | idle no no no pop,0,11 pop,0,11 ?,0,00 uninitpopup(pop,0) "
              "select(#0,FFFF,0) exit(1) result=1 error=0 | after");
    menu_loop(w, enter, 0, 0, "popup: Enter",
              "enter(1) initmenu(pop,0) initpopup(pop,0) | idle no no no pop,0,11 pop,0,10 ?,0,00 "
              "select(1F,80,pop) | idle no no no pop,0,11 pop,0,11 ?,0,00 uninitpopup(pop,0) "
              "select(#0,FFFF,0) exit(1) result=1 error=0 | after command(1F)");
    menu_loop(w, enter, 0, TPM_RETURNCMD, "popup: TPM_RETURNCMD",
              "enter(1) initmenu(pop,0) initpopup(pop,0) | idle no no no pop,0,11 pop,0,10 ?,0,00 "
              "select(1F,80,pop) | idle no no no pop,0,11 pop,0,11 ?,0,00 uninitpopup(pop,0) "
              "select(#0,FFFF,0) exit(1) result=1F error=0 | after");
    menu_loop(w, enter, 0, TPM_RETURNCMD | TPM_NONOTIFY, "popup: TPM_NONOTIFY",
              "| idle no no no pop,0,11 pop,0,10 ?,0,00 select(1F,80,pop) | idle no no no pop,0,11 pop,0,11 "
              "?,0,00 select(#0,FFFF,0) result=1F error=0 | after");
    menu_loop(w, grey, 0, TPM_RETURNCMD, "popup: a grey item",
              "enter(1) initmenu(pop,0) initpopup(pop,0) | idle no no no pop,0,11 pop,0,10 ?,0,00 "
              "select(21,81,pop) | idle no no no pop,0,11 pop,0,10 ?,0,00 uninitpopup(pop,0) "
              "select(#0,FFFF,0) exit(1) result=0 error=0 | after");
    menu_loop(w, twice, 0, 0, "popup: past the submenu",
              "enter(1) initmenu(pop,0) initpopup(pop,0) | idle no no no pop,0,11 pop,0,10 ?,0,00 "
              "select(1F,80,pop) | idle no no no pop,0,11 pop,0,11 ?,0,00 select(#2,90,pop) | idle no no no "
              "pop,0,11 pop,0,10 ?,0,00 select(20,80,pop) | idle no no no pop,0,11 pop,0,10 ?,0,00 "
              "uninitpopup(pop,0) select(#0,FFFF,0) exit(1) result=1 error=0 | after command(20)");
    menu_loop(w, right, 0, 0, "popup: submenu and back",
              "enter(1) initmenu(pop,0) initpopup(pop,0) | idle no no no pop,0,11 pop,0,10 ?,0,00 "
              "select(1F,80,pop) | idle no no no pop,0,11 pop,0,11 ?,0,00 select(#2,90,pop) | idle no no no "
              "pop,0,11 pop,0,10 ?,0,00 initpopup(sub,2) select(15,80,sub) | idle no no no sub,0,11 sub,0,11 "
              "?,0,00 select(16,80,sub) | idle no no no sub,0,11 sub,0,10 ?,0,00 uninitpopup(sub,0) "
              "select(#2,90,pop) | idle no no no pop,0,11 pop,0,10 ?,0,00 uninitpopup(pop,0) "
              "select(#0,FFFF,0) exit(1) result=1 error=0 | after");
    menu_loop(w, into, 0, 0, "popup: in the submenu",
              "enter(1) initmenu(pop,0) initpopup(pop,0) | idle no no no pop,0,11 pop,0,10 ?,0,00 "
              "select(1F,80,pop) | idle no no no pop,0,11 pop,0,11 ?,0,00 select(#2,90,pop) | idle no no no "
              "pop,0,11 pop,0,10 ?,0,00 initpopup(sub,2) select(15,80,sub) | idle no no no sub,0,11 sub,0,11 "
              "?,0,00 uninitpopup(sub,0) uninitpopup(pop,0) select(#0,FFFF,0) exit(1) result=1 error=0 | "
              "after command(15)");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)pop, "&Menu");
    AppendMenuA(bar, MF_STRING, 41, "&Item");
    SetMenu(w, bar);
    bar_info(w);
    menu_rects(w, bar, 2);
    int other = menu_text(w, "Menu") != 21;
    other_font = other;
    is(237, "the bar at rest", "bar,0,00 bar,0,00 bar,0,00 no no ?,0,00 0,0,37,18 37,0,73,18");
    other_font = 0;
    menu_loop(w, "", SC_KEYMENU, 0, "bar: cancelled",
              "enter(0) initmenu(bar,0) select(#0,90,bar) | idle bar,0,11 bar,0,11 bar,0,10 no no ?,0,00 "
              "select(#0,FFFF,0) exit(0) | after");
    menu_loop(w, enter, SC_KEYMENU, 0, "bar: Down, Enter",
              "enter(0) initmenu(bar,0) select(#0,90,bar) | idle bar,0,11 bar,0,11 bar,0,10 no no ?,0,00 "
              "initpopup(pop,0) select(1F,80,pop) | idle bar,0,11 bar,w,11 bar,0,10 pop,0,11 pop,0,11 ?,0,00 "
              "uninitpopup(pop,0) select(#0,FFFF,0) exit(0) | after command(1F)");
    menu_loop(w, walk, SC_KEYMENU, 0, "bar: walk",
              "enter(0) initmenu(bar,0) select(#0,90,bar) | idle bar,0,11 bar,0,11 bar,0,10 no no ?,0,00 "
              "initpopup(pop,0) select(1F,80,pop) | idle bar,0,11 bar,w,11 bar,0,10 pop,0,11 pop,0,11 ?,0,00 "
              "uninitpopup(pop,0) select(#0,90,bar) select(29,80,bar) | idle bar,0,11 bar,0,10 bar,0,11 no "
              "no ?,0,00 select(#0,2090,?) initpopup(?,10000) select(F120,2087,?) | idle bar,0,00 bar,0,00 "
              "bar,0,00 ?,0,11 ?,0,11 ?,0,11 uninitpopup(?,20000000) select(#0,2090,?) select(29,80,bar) | "
              "idle bar,0,11 bar,0,10 bar,0,11 no no ?,0,00 select(#0,FFFF,0) exit(0) | after");
    menu_loop(w, "", SC_KEYMENU, 'm', "bar: Alt+M",
              "enter(0) initmenu(bar,0) select(#0,90,bar) initpopup(pop,0) select(1F,80,pop) | idle bar,0,11 "
              "bar,w,11 bar,0,10 pop,0,11 pop,0,11 ?,0,00 uninitpopup(pop,0) select(#0,FFFF,0) exit(0) | "
              "after");
    menu_loop(w, "", SC_KEYMENU, 'i', "bar: Alt+I",
              "enter(0) initmenu(bar,0) select(29,80,bar) select(#0,FFFF,0) exit(0) | after command(29)");
    menu_loop(w, "", SC_KEYMENU, 'x', "bar: Alt+X",
              "enter(0) initmenu(bar,0) char(78) select(#0,FFFF,0) exit(0) | after");
    menu_loop(w, down, SC_KEYMENU, ' ', "bar: Alt+Space",
              "enter(0) initmenu(bar,0) select(#0,2090,?) initpopup(?,10000) select(F120,2087,?) | idle "
              "bar,0,00 bar,0,00 bar,0,00 ?,0,11 ?,0,11 ?,0,11 select(F010,2080,?) | idle bar,0,00 bar,0,00 "
              "bar,0,00 ?,0,11 ?,0,10 ?,0,11 uninitpopup(?,20000000) select(#0,FFFF,0) exit(0) | after");
    SetMenu(w, NULL);
    menu_loop(w, "", SC_KEYMENU, 0, "no bar: Alt",
              "enter(0) initmenu(?,0) select(#0,2090,?) | idle no no no no no ?,0,11 select(#0,FFFF,0) "
              "exit(0) | after");
    menu_loop(w, "", SC_KEYMENU, 'x', "no bar: Alt+X",
              "enter(0) initmenu(?,0) char(20000078) select(#0,FFFF,0) exit(0) | after");
    SetMenu(w, bar);
    DestroyMenu(bar);
    /* Windows gives the system menu for the bar that is gone, here it is the old handle */
    menu_loop(w, "", SC_KEYMENU, 0, "a destroyed bar",
              "enter(0) initmenu(?,0) select(#0,2090,?) | idle bar,0,00 no no no no ?,0,11 select(#0,FFFF,0) "
              "exit(0) | after");
    SetMenu(w, NULL);
    bar = NULL;

    pop = CreatePopupMenu();
    menu_loop(w, "", 0, 0, "popup: empty",
              "enter(1) initmenu(pop,0) initpopup(pop,0) uninitpopup(pop,0) exit(1) result=0 error=0 | after");
    AppendMenuA(pop, MF_OWNERDRAW, 1, (LPCSTR)11);
    AppendMenuA(pop, MF_STRING, 2, "text");
    AppendMenuA(pop, MF_OWNERDRAW | MF_MENUBREAK, 3, (LPCSTR)33);
    AppendMenuA(pop, MF_STRING | MF_MENUBARBREAK, 4, "more");
    AppendMenuA(pop, MF_SEPARATOR, 5, NULL);
    out[0] = 0;
    menu_rects(w, pop, 5);
    is(237, "rectangles before it is shown", "0,0,0,0 0,0,0,0 0,0,0,0 0,0,0,0 0,0,0,0");
    other_font = other;
    menu_loop(w, "", 0, 0, "popup: owner drawn",
              "enter(1) initmenu(pop,0) initpopup(pop,0) measure(1,0,13,11) measure(3,0,13,33) | idle no no "
              "no pop,0,11 pop,0,10 ?,0,00 uninitpopup(pop,0) select(#0,FFFF,bar) exit(1) result=1 error=0 | "
              "after");
    menu_rects(w, pop, 5);
    is(237, "rectangles after", "0,0,57,25 0,25,57,42 61,0,103,25 107,0,164,17 107,17,164,26");
    other_font = 0;
    DestroyMenu(pop);
}

/* ---------------------------------------------------------- message boxes */

/* A box without an owner: which windows of its thread it takes the input
 * from. a: the main window, b: owned by a, c: disabled before, d: hidden,
 * e: another thread's. */
enum { NPEERS = 5 };
static HWND peers[NPEERS];
static volatile LONG peer_up;

static LRESULT WINAPI peer_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    char who[3] = { (char)GetWindowLongA(h, GWL_USERDATA), 0, 0 };
    if (who[0] && who[0] != 'e') {
        if (m == WM_ENABLE || m == WM_ACTIVATE)
            who[1] = LOWORD(wp) ? '+' : '-';
        if (m != WM_TIMER)
            logm(who, m, wp, lp, 0);
        if (on && (m == WM_SETCURSOR || m == WM_MOUSEACTIVATE) && HIWORD(lp) != WM_MOUSEMOVE) {
            who[1] = 0;
            put(who);
            num(m == WM_SETCURSOR ? "cursor" : "mouse", lp);
        }
        if (on && (m == WM_LBUTTONDOWN || m == WM_NCLBUTTONDOWN || m == WM_LBUTTONUP || m == WM_NCLBUTTONUP)) {
            who[1] = 0;
            put(who);
            num("button", m);
        }
    }
    return DefWindowProcA(h, m, wp, lp);
}

static HWND peer(int i, DWORD style, HWND own)
{
    HWND h = CreateWindowExA(0, "BoxPeer", "peer", style, 10 + 215 * (i % 2), i < 2 ? 10 : i == 4 ? 180 : 330, 200, 120, own, NULL, GetModuleHandleA(NULL), NULL);
    SetWindowLongA(h, GWL_USERDATA, 'a' + i);
    return peers[i] = h;
}

static DWORD WINAPI peer_thread(void *arg)
{
    MSG m;
    peer(4, WS_OVERLAPPEDWINDOW | WS_VISIBLE, NULL);
    InterlockedExchange((LONG *)&peer_up, 1);
    while (GetMessageA(&m, NULL, 0, 0) > 0)
        DispatchMessageA(&m);
    DestroyWindow(peers[4]);
    return 0;
}

static HWND box;
static int click_on = -1, away;

static void peers_on(void)
{
    char b[16];
    int n = 0;
    for (int i = 0; i < NPEERS; i++)
        if (IsWindowEnabled(peers[i]))
            b[n++] = (char)('a' + i);
    b[n] = 0;
    put("| enabled");
    put(b);
}

/* what is active, and who is above it */
static void who_active(void)
{
    char b[16];
    int n = 0;
    HWND act = GetForegroundWindow();
    for (HWND h = GetWindow(act, GW_HWNDFIRST); h && h != act; h = GetWindow(h, GW_HWNDNEXT))
        for (int i = 0; i < NPEERS; i++)
            if (h == peers[i] && i != 4)
                b[n++] = (char)('a' + i);
    b[n] = 0;
    put("active");
    put(act == box ? "box" : act == peers[0] ? "a" : act == peers[1] ? "b" : act == peers[2] ? "c" : act == peers[4] ? "e" : "?");
    put("under");
    put(n ? b : "none");
}

/* a click in the client area of a peer, y above its lower edge */
static void click(int i, int y)
{
    RECT r;
    GetWindowRect(peers[i], &r);
    SetCursorPos(r.right - 80, r.bottom - y);
    mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
    mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
}

static void WINAPI box_up(HWND h, UINT m, UINT_PTR id, DWORD t)
{
    KillTimer(NULL, id);
    if (!box) {
        box = GetActiveWindow();
        peers_on();
        num("owned", GetWindow(box, GW_OWNER) != NULL);
        put("|");
        if (click_on >= 0) {
            if (away) {
                SetForegroundWindow(peers[4]);
                who_active();
                put("|");
            }
            click(click_on, 30);
            SetTimer(NULL, 0, 150, (TIMERPROC)box_up);
            return;
        }
    } else {
        who_active();
        put("|");
        SetActiveWindow(box);
    }
    PostMessageA(GetFocus(), WM_KEYDOWN, VK_RETURN, 0);
}

static void one_box(UINT type, HWND own, int first, const char *name, const char *want)
{
    EnableWindow(peers[0], TRUE);
    EnableWindow(peers[1], TRUE);
    SetActiveWindow(peers[first]);
    pump();
    out[0] = 0;
    on = 1;
    box = NULL;
    SetTimer(NULL, 0, 100, (TIMERPROC)box_up);
    int r = MessageBoxA(own, "text", "box", type);
    peers_on();
    num("result", r);
    for (int i = 0; i < NPEERS; i++)
        if (GetActiveWindow() == peers[i])
            num("active", 0xA + i);
    on = 0;
    pump();
    is(13, name, want);
}

static void boxes(void)
{
    DWORD tid;
    HANDLE t = CreateThread(NULL, 0, peer_thread, NULL, 0, &tid);
    while (!peer_up) {                  /* its window may take the activation from ours */
        pump();
        Sleep(10);
    }
    peer(0, WS_OVERLAPPEDWINDOW | WS_VISIBLE, NULL);
    peer(1, WS_POPUP | WS_CAPTION | WS_VISIBLE, peers[0]);
    peer(2, WS_OVERLAPPEDWINDOW | WS_VISIBLE | WS_DISABLED, NULL);
    peer(3, WS_OVERLAPPEDWINDOW, NULL);
    SetForegroundWindow(peers[0]);
    pump();
    one_box(MB_TASKMODAL, NULL, 1, "MB_TASKMODAL, no owner",
            "b.cancel b.kill b-.enable a.cancel a-.enable d.cancel d-.enable b-.active | enabled e "
            "owned=0 | b+.enable a+.enable d+.enable b+.active b.focus | enabled abde result=1 "
            "active=B");
    one_box(MB_TASKMODAL, NULL, 0, "MB_TASKMODAL, no owner, the main window active",
            "b.cancel b-.enable a.cancel a.kill a-.enable d.cancel d-.enable a-.active | enabled e "
            "owned=0 | b+.enable a+.enable d+.enable a+.active a.focus | enabled abde result=1 "
            "active=A");
    one_box(MB_TASKMODAL, peers[1], 1, "MB_TASKMODAL with an owner",
            "b.cancel b.kill b-.enable b-.active | enabled ade owned=1 | b+.enable b+.active b.focus "
            "| enabled abde result=1 active=B");
    one_box(MB_APPLMODAL, NULL, 1, "MB_APPLMODAL, no owner",
            "b-.active b.kill | enabled abde owned=0 | b+.active b.focus | enabled abde result=1 "
            "active=B");
    one_box(MB_SYSTEMMODAL, NULL, 1, "MB_SYSTEMMODAL, no owner",
            "b-.active b.kill | enabled abde owned=0 | b+.active b.focus | enabled abde result=1 "
            "active=B");
    click_on = 0;
    one_box(MB_TASKMODAL, NULL, 1, "a click on a window that the box disabled",
            "b.cancel b.kill b-.enable a.cancel a-.enable d.cancel d-.enable b-.active | enabled e "
            "owned=0 | a cursor=201FFFE a cursor=202FFFE active box under none | b+.enable a+.enable "
            "d+.enable b+.active b.focus | enabled abde result=1 active=B");
    one_box(MB_APPLMODAL, peers[0], 0, "a click on the box's owner",
            "a.cancel a.kill a-.enable a-.active | enabled bde owned=1 | a cursor=201FFFE a "
            "cursor=202FFFE active box under none | a+.enable a+.active a.focus | enabled abde "
            "result=1 active=A");
    click_on = 1;
    /* SE sends WM_SETCURSOR as the program takes the button's message, we as
     * the button moves: there each stands before its own button */
    one_box(MB_APPLMODAL, NULL, 0, "a click on a window that is not disabled",
            "a-.active a.kill | enabled abde owned=0 | b mouse=2010001 b+.active b.focus b "
            "cursor=2010001 b cursor=2020001 b button=201 b button=202 active b under none | "
            "b-.active b.kill b+.active b.focus | enabled abde result=1 active=B");
    click_on = 2;
    one_box(MB_APPLMODAL, NULL, 0, "a click on a disabled window next to the box",
            "a-.active a.kill | enabled abde owned=0 | c cursor=201FFFE c cursor=202FFFE active box "
            "under none | a+.active a.focus | enabled abde result=1 active=A");
    away = 1;
    click_on = 0;
    one_box(MB_APPLMODAL, peers[0], 0, "a click on the box's owner, another thread in front",
            "a.cancel a.kill a-.enable a-.active | enabled bde owned=1 | active e under none | a "
            "cursor=201FFFE a cursor=202FFFE active box under none | a+.enable a+.active a.focus | "
            "enabled abde result=1 active=A");
    away = 0;
    PostThreadMessageA(tid, WM_QUIT, 0, 0);
    for (int i = 0; i < 500 && WaitForSingleObject(t, 10); i++)
        pump();
    CloseHandle(t);
    for (int i = 3; i >= 0; i--)
        DestroyWindow(peers[i]);
}

/* What Tab finds, in dialogs made of one letter for each control: B a button,
 * S a label, P ... ) a window with WS_EX_CONTROLPARENT; after it t for
 * WS_TABSTOP, d disabled, h hidden. First without a control, then from each
 * one. SE hangs from a control beside a P when there is no tab stop, and
 * fails when all are in a P that is disabled or hidden. */
static void tabs(void)
{
    static const struct { const char *dlg, *want; } t[] = {
        { "", "=D" }, { "B", "=1 1=1/1" }, { "Bd", "=1 1=1/1" }, { "Bh", "=1 1=1/1" }, { "SBB", "=1 1=1/1 2=2/2 3=3/3" }, { "BdhB", "=1 1=1/1 2=2/2" },
        { "BtdB", "=1 1=1/1 2=2/2" }, { "BBt", "=2 1=2/2 2=2/2" }, { "BBtBtB", "=2 1=2/3 2=3/3 3=2/2 4=2/3" }, { "P)B", "=1" }, { "PB)B", "=2" },
        { "PdB)B", "=3" }, { "PhB)B", "=3" }, { "PBd)B", "=2" }, { "PPB))B", "=3" }, { "BPB)", "=1" }, { "PdBt)B", "=3" }, { "PhB)PB)", "=4" },
    };
    HWND child = CreateWindowExA(0, "BUTTON", "", WS_CHILD, 0, 0, 9, 9, owner, NULL, GetModuleHandleA(NULL), NULL);
    for (int k = 0; k < (int)(sizeof t / sizeof *t); k++) {
        HWND c[8], in[4];
        int n = 0, deep = 0, nest = 0;
        HWND d = CreateWindowExA(0, "STATIC", "", WS_POPUP | WS_VISIBLE, 0, 0, 200, 200, NULL, NULL, GetModuleHandleA(NULL), NULL);
        in[0] = d;
        for (const char *s = t[k].dlg; *s;) {
            char what = *s++;
            if (what == ')') {
                deep--;
                continue;
            }
            DWORD style = WS_CHILD | WS_VISIBLE;
            for (; *s >= 'a'; s++)
                style = *s == 't' ? style | WS_TABSTOP : *s == 'd' ? style | WS_DISABLED : style & ~(DWORD)WS_VISIBLE;
            c[n] = CreateWindowExA(what == 'P' ? WS_EX_CONTROLPARENT : 0, what == 'B' ? "BUTTON" : "STATIC", "", style, 0, n * 8, 40, 40, in[deep], NULL,
                                   GetModuleHandleA(NULL), NULL);
            if (what == 'P') {
                in[++deep] = c[n];
                nest = 1;
            }
            n++;
        }
        for (int from = -1; from < (nest ? 0 : n); from++) {
            char b[40];
            int to[2];
            for (int prev = 0; prev < 2; prev++) {
                HWND g = GetNextDlgTabItem(d, from < 0 ? NULL : c[from], prev);
                to[prev] = g == d ? 'D' : '0';
                for (int i = 0; i < n; i++)
                    if (g && g == c[i])
                        to[prev] = '1' + i;
            }
            wsprintfA(b, from < 0 ? "%s=%c" : "%s=%c/%c", from < 0 ? "" : (char[]){ (char)('1' + from), 0 }, to[0], to[1]);
            put(b);
        }
        if (GetNextDlgTabItem(d, NULL, TRUE) || GetNextDlgTabItem(d, owner, TRUE) || GetNextDlgTabItem(d, child, FALSE))
            put("back or outside");
        if (GetNextDlgTabItem(d, owner, FALSE) != GetNextDlgTabItem(d, NULL, FALSE))
            put("from a window without a parent");
        DestroyWindow(d);
        is(220, t[k].dlg, t[k].want);
    }
    DestroyWindow(child);
}

/* GetNextDlgGroupItem in dialogs without DS_CONTROL: buttons with
 * WS_GROUP (B) and without it (b), hidden (h) and disabled (d). From
 * each one: the next and the previous. A group goes on over the
 * dialog's end to the next WS_GROUP. */
static void groups(void)
{
    static const struct { const char *dlg, *want; } t[] = {
        { "B", "1=1/1" }, { "bbb", "1=2/3 2=3/1 3=1/2" }, { "Bbb", "1=2/3 2=3/1 3=1/2" }, { "BbBb", "1=2/2 2=1/1 3=4/4 4=3/3" },
        { "bbBb", "1=2/4 2=3/1 3=4/2 4=1/3" }, { "bBbBb", "1=4/5 2=3/3 3=2/2 4=5/1 5=1/4" }, { "Bbbbb", "1=2/5 2=3/1 3=4/2 4=5/3 5=1/4" },
        { "BbhbBb", "1=3/3 2=3/1 3=1/1 4=5/5 5=4/4" }, { "BbdbBb", "1=3/3 2=3/1 3=1/1 4=5/5 5=4/4" }, { "BhbbBb", "1=2/3 2=3/3 3=2/2 4=5/5 5=4/4" },
        { "BbbBh", "1=2/3 2=3/1 3=1/2 4=4/4" }, { "Bhbh", "1=1/1 2=2/2" },
    };
    for (int k = 0; k < (int)(sizeof t / sizeof *t); k++) {
        HWND c[8];
        int n = 0;
        HWND d = CreateWindowExA(0, "STATIC", "", WS_POPUP | WS_VISIBLE, 0, 0, 200, 200, NULL, NULL, GetModuleHandleA(NULL), NULL);
        for (const char *s = t[k].dlg; *s;) {
            DWORD style = WS_CHILD | WS_VISIBLE | (*s++ == 'B' ? WS_GROUP : 0);
            for (; *s == 'd' || *s == 'h'; s++)
                style = *s == 'd' ? style | WS_DISABLED : style & ~(DWORD)WS_VISIBLE;
            c[n] = CreateWindowExA(0, "BUTTON", "", style, 0, n * 8, 40, 40, d, NULL, GetModuleHandleA(NULL), NULL);
            n++;
        }
        for (int from = 0; from < n; from++) {
            char b[40];
            int to[2];
            for (int prev = 0; prev < 2; prev++) {
                HWND g = GetNextDlgGroupItem(d, c[from], prev);
                to[prev] = '0';
                for (int i = 0; i < n; i++)
                    if (g && g == c[i])
                        to[prev] = '1' + i;
            }
            wsprintfA(b, "%d=%c/%c", from + 1, to[0], to[1]);
            put(b);
        }
        DestroyWindow(d);
        is(296, t[k].dlg, t[k].want);
    }
}

/* Which window gets a key when the focus moved, or its window went, between
 * the press and the reading; and what GetKeyState says of the keys then. */
static void key(int vk, int up) { keybd_event((BYTE)vk, 0, up ? KEYEVENTF_KEYUP : 0, 0); }
static void read_keys(HWND a, HWND b)
{
    MSG m;
    for (int idle = 0; idle < 2; idle++, Sleep(20))
        for (; PeekMessageA(&m, NULL, 0, 0, PM_REMOVE); idle = 0) {
            if (m.message >= WM_KEYFIRST && m.message <= WM_KEYLAST) {
                char t[40];
                wsprintfA(t, "%s%X:%s", m.message == WM_KEYUP ? "-" : m.message == WM_KEYDOWN ? "+" : "?", m.wParam,
                          m.hwnd == a ? "a" : m.hwnd == b ? "b" : m.hwnd == owner ? "owner" : m.hwnd ? "other" : "0");
                put(t);
            }
            DispatchMessageA(&m);
        }
    num("ctrl", (GetKeyState(VK_CONTROL) & 0x80) != 0);
}
static HWND edit_in(HWND d, int y)
{
    return CreateWindowExA(0, "EDIT", "", WS_CHILD | WS_VISIBLE, 0, y, 80, 20, d, NULL, GetModuleHandleA(NULL), NULL);
}
static void keys_ahead(void)
{
    SetForegroundWindow(owner);
    HWND a = edit_in(owner, 0), b = edit_in(owner, 30);
    pump();
    SetFocus(a);
    key('X', 0), key('X', 1);
    SetFocus(b);
    key('Y', 0), key('Y', 1);
    read_keys(a, b);
    is(296, "keys before and after the focus moves", "+58:b -58:b +59:b -59:b ctrl=0");
    SetFocus(a);
    key(VK_CONTROL, 0);
    read_keys(a, b);
    key(VK_CONTROL, 1);
    SetFocus(b);
    DestroyWindow(a);
    read_keys(NULL, b);
    is(296, "Ctrl let go, then the window destroyed", "+11:a ctrl=1 -11:b ctrl=0");
    key(VK_CONTROL, 0);
    read_keys(NULL, b);
    key(VK_CONTROL, 1);
    DestroyWindow(b);
    read_keys(NULL, NULL);
    is(296, "the window with the focus destroyed", "+11:b ctrl=1 -11:owner ctrl=0");
    SetFocus(owner);
}

void test_dialogs(void)
{
    WNDCLASSA c = { 0 };
    c.lpfnWndProc = owner_proc;
    c.hInstance = GetModuleHandleA(NULL);
    DLGTEMPLATE *missing = begin(WS_POPUP | DS_MODALFRAME, 1);
    item("MissingDialogControl", "", 0, 1);
    SetLastError(0xdeadbeef);
    INT_PTR result = DialogBoxIndirectParamA(c.hInstance, missing, NULL, dlg_proc, 0);
    DWORD error = GetLastError();
    num("result", result);
    num("error", error);
    line_is(220, "missing dialog control class", "result=FFFFFFFF error=0");
    c.lpszClassName = "DlgOwner";
    RegisterClassA(&c);
    c.lpfnWndProc = menu_proc;
    c.lpszClassName = "MenuOwner";
    RegisterClassA(&c);
    c.lpfnWndProc = peer_proc;
    c.lpszClassName = "BoxPeer";
    RegisterClassA(&c);
    owner = CreateWindowExA(0, "DlgOwner", "owner", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 20, 20, 300, 200, NULL, NULL, c.hInstance, NULL);
    SetForegroundWindow(owner);
    pump();
    one_modal(PLAIN, "a modal dialog",
              "o.cancel o.kill o-.enable d.command(400000D,0) d.command(300000D,0) d.init own=0 vis=0 "
              "focus=none wp=B o-.active d+.active | own=0 vis=0 focus=B | end o+.enable d.focus d-.active "
              "o+.active d.kill o.focus ended | own=1 vis=0 focus=owner d.destroy d.ncdestroy | result=2A "
              "own=1 vis=1 focus=dlg");
    one_modal(TIMED, "a modal dialog with a timer",
              "o.cancel o.kill o-.enable d.command(400000D,0) d.command(300000D,0) d.init own=0 vis=0 "
              "focus=none wp=B o-.active d+.active d+.show o.idle d.timer | own=0 vis=1 focus=B | end "
              "o+.enable d.focus d-.active o+.active d.kill o.focus ended | own=1 vis=0 focus=owner "
              "d.destroy d.ncdestroy | result=2A own=1 vis=1 focus=dlg");
    one_modal(FALSE_TIMED, "WM_INITDIALOG gives FALSE and the dialog is shown",
              "o.cancel o.kill o-.enable d.command(400000D,0) d.command(300000D,0) d.init own=0 vis=0 "
              "focus=none wp=B d+.show o-.active d+.active o.idle d.timer | own=0 vis=1 focus=none | end "
              "o+.enable d-.active o+.active o.focus ended | own=1 vis=0 focus=owner d.destroy d.ncdestroy | "
              "result=2A own=1 vis=1 focus=dlg");
    one_modal(RET_FALSE, "WM_INITDIALOG gives FALSE",
              "o.cancel o.kill o-.enable d.command(400000D,0) d.command(300000D,0) d.init own=0 vis=0 "
              "focus=none wp=B | own=0 vis=0 focus=none o-.active d+.active d.focus d.kill | own=0 vis=0 "
              "focus=B | end o+.enable d.focus d-.active o+.active d.kill o.focus ended | own=1 vis=0 "
              "focus=owner d.destroy d.ncdestroy | result=2A own=1 vis=1 focus=dlg");
    one_modal(END_INIT, "EndDialog in WM_INITDIALOG",
              "o.cancel o.kill o-.enable d.command(400000D,0) d.command(300000D,0) d.init own=0 vis=0 "
              "focus=none wp=B o+.enable d.destroy d.ncdestroy | result=4D own=1 vis=1 focus=none");
    one_modal(GONE, "DestroyWindow in WM_INITDIALOG",
              "o.cancel o.kill o-.enable d.command(400000D,0) d.command(300000D,0) d.init own=0 vis=0 "
              "focus=none wp=B d.destroy d.ncdestroy o+.enable o.focus | result=FFFFFFFF own=1 vis=1 "
              "focus=dlg");
    one_modal(GONE_LATER, "DestroyWindow in the loop",
              "o.cancel o.kill o-.enable d.command(400000D,0) d.command(300000D,0) d.init own=0 vis=0 "
              "focus=none wp=B o-.active d+.active | own=0 vis=0 focus=B d-.active d.destroy d.ncdestroy | "
              "result=0 own=0 vis=1 focus=none");
    one_modal(QUIT, "PostQuitMessage in the loop",
              "o.cancel o.kill o-.enable d.command(400000D,0) d.command(300000D,0) d.init own=0 vis=0 "
              "focus=none wp=B o-.active d+.active | own=0 vis=0 focus=B d-.active d.destroy d.ncdestroy | "
              "result=C quit=5 own=0 vis=1 focus=none");
    one_modal(POSTED, "WM_QUIT posted to the dialog",
              "o.cancel o.kill o-.enable d.command(400000D,0) d.command(300000D,0) d.init own=0 vis=0 "
              "focus=none wp=B o-.active d+.active | own=0 vis=0 focus=B d-.active d.destroy d.ncdestroy | "
              "result=C quit=6 own=0 vis=1 focus=none");
    defaults();
    keys_ahead();
    tabs();
    groups();
    DestroyWindow(owner);
    if (!bad)
        boxes();
    if (bad)
        fail(bad, "dialogs");
    HWND w = CreateWindowExA(0, "MenuOwner", "menus", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 20, 20, 300, 200, NULL, NULL, c.hInstance, NULL);
    SetForegroundWindow(w);
    pump();
    menu_items(w);
    menu_loops(w);
    DestroyWindow(w);
    if (bad)
        fail(bad, "menus");
}

#ifdef ALONE
#define ALONE_GOES_ON
#include "alone.h"
ALONE_MAIN("DLGTEST", test_dialogs())
#endif
