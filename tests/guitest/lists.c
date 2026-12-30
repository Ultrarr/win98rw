/* SPDX-License-Identifier: GPL-2.0-or-later
 * LISTBOX and COMBOBOX: what a program sees of them. The wanted texts are
 * what Windows 98 SE gave (docs/testing/win32.md#list-boxes-and-combo-boxes).
 * LISTTEST.EXE (ALONE) is only this, for Windows 98 too; it prints
 * every text. */
#include "guitest.h"
#include "words.h"
#ifndef ALONE
#include "lists-se.h"
#endif

static void number(const char *name, long v)
{
    char b[64];
    wsprintfA(b, "%s=%ld", name, v);
    put(b);
}

static void is(int n, const char *name)
{
#ifdef ALONE
    line_is(n, name, NULL);
#else
    static int k;
    line_is(n, name, wants_se[k++]);
#endif
}

/* ---------------------------------------------------------------- the parent */

static HWND dad, box;
static int tracking;
static int making;                      /* in CreateWindow */
static int on;                          /* 1: notifications, 2: drawing too */
static int item_h = 20, vkey = -1, chritem = -1;
static HBRUSH brush;

static const char *lbn(int c)
{
    static const char *const n[] = { "ERRSPACE", "0", "SELCHANGE", "DBLCLK", "SELCANCEL", "SETFOCUS", "KILLFOCUS" };
    return c >= -2 && c <= 5 ? n[c == -2 ? 0 : c + 1] : "?";
}
static const char *cbn(int c)
{
    static const char *const n[] = { "ERRSPACE", "0", "SELCHANGE", "DBLCLK", "SETFOCUS", "KILLFOCUS", "EDITCHANGE",
                                     "EDITUPDATE", "DROPDOWN", "CLOSEUP", "SELENDOK", "SELENDCANCEL" };
    return c >= -1 && c <= 10 ? n[c + 1] : "?";
}

static LRESULT CALLBACK dad_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    char b[120];
    switch (m) {
    case 0x0131:                        /* WM_LBTRACKPOINT */
        if (tracking) {
            number("track", (long)wp);
            number("x", (short)LOWORD(lp));
            number("y", (short)HIWORD(lp));
            number("captured", GetCapture() == box);
        }
        return 0;
    case WM_COMMAND:
        if (on) {
            wsprintfA(b, "%s", LOWORD(wp) == 1 ? lbn((short)HIWORD(wp)) : cbn((short)HIWORD(wp)));
            if (LOWORD(wp) == 2 && HIWORD(wp) == CBN_SELCHANGE) {  /* what the field says by then */
                lstrcatA(b, "'");
                GetWindowTextA((HWND)lp, b + len(b), 20);
                lstrcatA(b, "'");
            }
            put(b);
        }
        return 0;
    case WM_MEASUREITEM: {
        MEASUREITEMSTRUCT *i = (MEASUREITEMSTRUCT *)lp;
        if (on) {
            wsprintfA(b, "measure(%u,%u,%d,h%u", i->CtlType, i->CtlID, i->itemID, i->itemHeight);
            if (!making)                /* else it is anything */
                wsprintfA(b + len(b), ",%lX", i->itemData > 0xFFFF ? 0xFFFF : i->itemData);
            lstrcatA(b, ")");
            put(b);
        }
        i->itemHeight = (UINT)(item_h + ((int)i->itemID > 0 ? (int)i->itemID : 0));
        return TRUE;
    }
    case WM_DRAWITEM: {
        DRAWITEMSTRUCT *i = (DRAWITEMSTRUCT *)lp;
        if (on > 1) {
            wsprintfA(b, "draw(%u,%d,a%X,s%X,%ld-%ld,%ld-%ld)", i->CtlType, i->itemID, i->itemAction, i->itemState,
                      i->rcItem.left, i->rcItem.right, i->rcItem.top, i->rcItem.bottom);
            put(b);
        }
        return TRUE;
    }
    case WM_DELETEITEM: {
        DELETEITEMSTRUCT *i = (DELETEITEMSTRUCT *)lp;
        if (on) {
            wsprintfA(b, "delete(%u,%u,%d,%lX)", i->CtlType, i->CtlID, i->itemID, i->itemData > 0xFFFF ? 0xFFFF : i->itemData);
            put(b);
        }
        return TRUE;
    }
    case WM_COMPAREITEM: {
        COMPAREITEMSTRUCT *i = (COMPAREITEMSTRUCT *)lp;
        if (on) {
            wsprintfA(b, "compare(%u,%d:%lX,%d:%lX)", i->CtlType, i->itemID1, i->itemData1 > 0xFFFF ? 0xFFFF : i->itemData1,
                      i->itemID2, i->itemData2 > 0xFFFF ? 0xFFFF : i->itemData2);
            put(b);
        }
        return i->itemData1 < i->itemData2 ? -1 : i->itemData1 > i->itemData2;
    }
    case WM_VKEYTOITEM: case WM_CHARTOITEM:
        if (on) {
            wsprintfA(b, "%s(%X,%d)", m == WM_VKEYTOITEM ? "vkey" : "char", LOWORD(wp), (short)HIWORD(wp));
            put(b);
        }
        return m == WM_VKEYTOITEM ? vkey : chritem;
    case WM_CTLCOLORLISTBOX: case WM_CTLCOLOREDIT: case WM_CTLCOLORSTATIC:
        if (brush) {
            SetBkColor((HDC)wp, RGB(255, 255, 0));
            SetTextColor((HDC)wp, RGB(255, 0, 0));
            return (LRESULT)brush;
        }
        break;
    }
    return DefWindowProcA(h, m, wp, lp);
}

static HWND make(const char *cls, DWORD ex, DWORD style, int cx, int cy, int id)
{
    making = 1;
    box = CreateWindowExA(ex, cls, "text", WS_CHILD | WS_VISIBLE | style, 10, 10, cx, cy, dad, (HMENU)id,
                          GetModuleHandleA(NULL), NULL);
    making = 0;
    return box;
}
static HWND list(DWORD style, int cx, int cy) { return make("LISTBOX", 0, LBS_NOTIFY | style, cx, cy, 1); }
static HWND combo(DWORD style, int cy) { return make("COMBOBOX", 0, style, 100, cy, 2); }

static LRESULT s(UINT m, WPARAM wp, LPARAM lp) { return SendMessageA(box, m, wp, lp); }
static void r(const char *name, UINT m, WPARAM wp, LPARAM lp) { number(name, SendMessageA(box, m, wp, lp)); }

/* "c0" "c1"...: n items */
static void fill(UINT add, int n)
{
    char b[16];
    for (int i = 0; i < n; i++) {
        wsprintfA(b, "%c%d", 'a' + i % 26, i);
        s(add, 0, (LPARAM)b);
    }
}

/* selected, anchor, caret, top and the selected items */
static void st(void)
{
    char b[80];
    int sel[32];
    wsprintfA(b, "[%ld a%ld c%ld t%ld", s(LB_GETCURSEL, 0, 0), s(LB_GETANCHORINDEX, 0, 0), s(LB_GETCARETINDEX, 0, 0),
              s(LB_GETTOPINDEX, 0, 0));
    int n = (int)s(LB_GETSELITEMS, 32, (LPARAM)sel);
    if (n >= 0) {
        lstrcatA(b, ":");
        for (int i = 0; i < n && i < 10; i++)
            wsprintfA(b + len(b), i ? ",%d" : "%d", sel[i]);
    }
    lstrcatA(b, "]");
    put(b);
}

static void rects(const char *name, const RECT *q)
{
    char b[80];
    wsprintfA(b, "%s(%ld,%ld,%ld,%ld)", name, q->left, q->top, q->right, q->bottom);
    put(b);
}
/* a window's place in the parent and its client area */
static void place(const char *name, HWND h)
{
    RECT q, c;
    char b[80];
    GetWindowRect(h, &q);
    MapWindowPoints(NULL, dad, (POINT *)&q, 2);
    GetClientRect(h, &c);
    if (IsWindowVisible(h))
        wsprintfA(b, "%s(%ld,%ld,%ldx%ld/%ldx%ld)", name, q.left, q.top, q.right - q.left, q.bottom - q.top, c.right, c.bottom);
    else                                /* a combo box's list, whose place is only known when it drops */
        wsprintfA(b, "%s(%ldx%ld/%ldx%ld)", name, q.right - q.left, q.bottom - q.top, c.right, c.bottom);
    put(b);
}
static void bar(int which)
{
    SCROLLINFO i = { sizeof i, SIF_ALL, 77, 77, 77, 77, 77 };
    char b[80];
    BOOL ok = GetScrollInfo(box, which, &i);
    wsprintfA(b, "%s%s(%d-%d,p%u,%d,%d)", which == SB_VERT ? "v" : "h",
              GetWindowLongA(box, GWL_STYLE) & (which == SB_VERT ? WS_VSCROLL : WS_HSCROLL) ? "+" : "-",
              i.nMin, i.nMax, i.nPage, i.nPos, ok);
    put(b);
}

static void hold(int vk, int down)
{
    BYTE k[256];
    GetKeyboardState(k);
    k[vk] = down ? 0x81 : 0;
    SetKeyboardState(k);
}
static void key(const char *name, int vk)
{
    put(name);
    s(WM_KEYDOWN, (WPARAM)vk, 1);
    s(WM_KEYUP, (WPARAM)vk, (LPARAM)0xC0000001);
}
static void chr(int c)
{
    char b[8];
    wsprintfA(b, "'%c'", c);
    put(b);
    s(WM_CHAR, (WPARAM)c, 1);
}
static void click(const char *name, int x, int y, WPARAM keys)
{
    put(name);
    hold(VK_SHIFT, (keys & MK_SHIFT) != 0);
    hold(VK_CONTROL, (keys & MK_CONTROL) != 0);
    s(WM_LBUTTONDOWN, keys | MK_LBUTTON, MAKELPARAM(x, y));
    put("/");
    s(WM_LBUTTONUP, keys, MAKELPARAM(x, y));
    hold(VK_SHIFT, 0);
    hold(VK_CONTROL, 0);
}
static void end(void) { on = 0; SetFocus(dad); DestroyWindow(box); }

/* ---------------------------------------------------------------- list boxes */

static const struct { const char *name; DWORD style; } modes[] = {
    { "single", 0 }, { "multiple", LBS_MULTIPLESEL }, { "extended", LBS_EXTENDEDSEL }, { "nosel", LBS_NOSEL },
    { "both", LBS_MULTIPLESEL | LBS_EXTENDEDSEL },
};

static void mice(int k)
{
    on = 1;
    list(modes[k].style | WS_VSCROLL, 100, 80);
    st();
    fill(LB_ADDSTRING, 20);
    st();
    click("click1", 5, 20, 0); st();
    click("again", 5, 20, 0); st();
    click("ctrl3", 5, 52, MK_CONTROL); st();
    click("shift0", 5, 4, MK_SHIFT); st();
    click("both4", 5, 68, MK_CONTROL | MK_SHIFT); st();
    click("ctrl4", 5, 68, MK_CONTROL); st();
    put("drag"); s(WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(5, 4)); st();
    number("cap", GetCapture() == box);
    s(WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(5, 36)); st();
    s(WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(5, 20)); st();
    s(WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(5, 90)); st();
    s(WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(300, 20)); st();
    s(WM_LBUTTONUP, 0, MAKELPARAM(5, 20)); st();
    number("cap", GetCapture() == box);
    put("dbl"); s(WM_LBUTTONDBLCLK, MK_LBUTTON, MAKELPARAM(5, 20)); put("/"); s(WM_LBUTTONUP, 0, MAKELPARAM(5, 20)); st();
    put("far"); s(WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(5, 4)); s(WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(5, 300)); st();
    s(WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(5, 301)); st(); s(WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(5, -50)); st();
    s(WM_LBUTTONUP, 0, MAKELPARAM(5, -50)); st();
    put("dbl"); s(WM_LBUTTONDBLCLK, MK_LBUTTON, MAKELPARAM(5, 52)); put("/"); s(WM_LBUTTONUP, 0, MAKELPARAM(5, 52)); st();
    put("lost"); s(WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(5, 36)); ReleaseCapture(); st();
    s(WM_LBUTTONUP, 0, MAKELPARAM(5, 36)); st();
    put("focus"); s(WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(5, 20)); SetFocus(dad); number("cap", GetCapture() == box); st();
    s(WM_LBUTTONUP, 0, MAKELPARAM(5, 20));
    is(11, modes[k].name);
    end();
    on = 1;                             /* fewer items than room: a click below them */
    list(modes[k].style, 100, 80);
    fill(LB_ADDSTRING, 2);
    click("below", 5, 60, 0); st();
    s(LB_RESETCONTENT, 0, 0); st();
    click("empty", 5, 5, 0); st();
    is(11, "click below the items");
    end();
}

static void keys(int k)
{
    on = 1;
    list(modes[k].style | WS_VSCROLL, 100, 80);
    fill(LB_ADDSTRING, 20);
    SetFocus(box); st();
    key("down", VK_DOWN); st();
    key("down", VK_DOWN); st();
    key("up", VK_UP); st();
    key("next", VK_NEXT); st();
    key("next", VK_NEXT); st();
    key("prior", VK_PRIOR); st();
    key("end", VK_END); st();
    key("down", VK_DOWN); st();
    key("home", VK_HOME); st();
    key("up", VK_UP); st();
    key("right", VK_RIGHT); st();
    key("left", VK_LEFT); st();
    key("space", VK_SPACE); st();
    key("space", VK_SPACE); st();
    hold(VK_SHIFT, 1);
    key("shift-down", VK_DOWN); st();
    key("shift-down", VK_DOWN); st();
    key("shift-up", VK_UP); st();
    key("shift-space", VK_SPACE); st();
    hold(VK_SHIFT, 0);
    hold(VK_CONTROL, 1);
    key("ctrl-down", VK_DOWN); st();
    key("ctrl-space", VK_SPACE); st();
    key("ctrl-/", VK_OEM_2); st();
    key("ctrl-\\", VK_OEM_5); st();
    hold(VK_CONTROL, 0);
    key("return", VK_RETURN); st();
    key("escape", VK_ESCAPE); st();
    hold(VK_SHIFT, 1); key("shift-f8", VK_F8); hold(VK_SHIFT, 0); key("down", VK_DOWN); st(); key("space", VK_SPACE); st(); key("down", VK_DOWN); st();
    hold(VK_SHIFT, 1); key("shift-f8", VK_F8); hold(VK_SHIFT, 0); key("down", VK_DOWN); st();
    chr('f'); st(); chr('f'); st(); chr('A'); st(); chr('~'); st(); chr('1'); st();
    number("code", s(WM_GETDLGCODE, 0, 0));
    is(11, modes[k].name);
    end();
}

/* items that begin alike, looked for by a letter, and one the caret is not on */
static void letters(void)
{
    static const char *const w[] = { "bee", "ant", "arm", "Air", "[are]", "cat" };
    list(0, 100, 100);
    for (int i = 0; i < 6; i++)
        s(LB_ADDSTRING, 0, (LPARAM)w[i]);
    for (int i = 0; i < 5; i++) {
        chr('a'); st();
    }
    chr('b'); st(); chr('b'); st();
    s(LB_SETCURSEL, 5, 0); s(LB_SETCURSEL, (WPARAM)-1, 0); st(); chr('a'); st();
    s(LB_SETCURSEL, 2, 0); s(LB_SETCURSEL, (WPARAM)-1, 0); st(); key("down", VK_DOWN); st();
    s(LB_SETCURSEL, 2, 0); s(LB_SETCURSEL, (WPARAM)-1, 0); s(LB_SETCARETINDEX, 4, 0); key("up", VK_UP); st();
    is(11, "letters");
    end();
}

/* LBS_WANTKEYBOARDINPUT and what the parent answers */
static void wants(void)
{
    static const int ans[] = { -1, -2, 7 };
    for (int o = 0; o < 2; o++)
        for (int k = 0; k < 3; k++) {
            on = 1;
            vkey = chritem = ans[k];
            list(LBS_WANTKEYBOARDINPUT | (o ? LBS_OWNERDRAWFIXED : 0), 100, 80);
            fill(LB_ADDSTRING, 20);
            key("down", VK_DOWN); st();
            chr('g'); st();
            key("return", VK_RETURN); st();
            number("code", s(WM_GETDLGCODE, 0, 0));
            is(14, o ? "wants keys, owner-drawn" : "wants keys");
            end();
        }
    vkey = chritem = -1;
}

/* the state after items come and go */
static void changes(int k)
{
    on = 1;
    list(modes[k].style | WS_VSCROLL, 100, 80);
    r("cur", LB_SETCURSEL, 0, 0);
    fill(LB_ADDSTRING, 1); st();
    fill(LB_ADDSTRING, 9); st();
    r("cur", LB_SETCURSEL, 3, 0); st();
    r("setsel", LB_SETSEL, TRUE, 3); st();
    r("setsel", LB_SETSEL, TRUE, 5); st();
    r("setsel", LB_SETSEL, FALSE, 3); st();
    r("setsel", LB_SETSEL, TRUE, 50); r("setsel", LB_SETSEL, TRUE, -2); st();
    r("count", LB_GETSELCOUNT, 0, 0);
    r("ins", LB_INSERTSTRING, 0, (LPARAM)"new"); st();
    r("ins", LB_INSERTSTRING, 5, (LPARAM)"new"); st();
    r("ins", LB_INSERTSTRING, 40, (LPARAM)"new"); r("ins", LB_INSERTSTRING, (WPARAM)-1, (LPARAM)"new"); st();
    r("del", LB_DELETESTRING, 0, 0); st();
    r("del", LB_DELETESTRING, 5, 0); st();
    r("del", LB_DELETESTRING, 4, 0); st();
    r("del", LB_DELETESTRING, 3, 0); st();
    r("caret", LB_SETCARETINDEX, 7, FALSE); st();
    r("caret", LB_SETCARETINDEX, 2, FALSE); st();
    r("caret", LB_SETCARETINDEX, 9, TRUE); st();
    r("caret", LB_SETCARETINDEX, 99, TRUE); st();
    r("anchor", LB_SETANCHORINDEX, 4, 0); st();
    r("anchor", LB_SETANCHORINDEX, 99, 0); st();
    r("anchor", LB_SETANCHORINDEX, (WPARAM)-1, 0); st();
    r("cur", LB_SETCURSEL, 9, 0); st();
    r("del", LB_DELETESTRING, 9, 0); st();
    r("cur", LB_SETCURSEL, (WPARAM)-1, 0); st();
    r("cur", LB_SETCURSEL, 77, 0); st();
    r("select", LB_SELECTSTRING, (WPARAM)-1, (LPARAM)"C"); st();
    r("select", LB_SELECTSTRING, (WPARAM)-1, (LPARAM)"zz"); st();
    r("range", LB_SELITEMRANGE, TRUE, MAKELPARAM(1, 3)); st();
    r("range", LB_SELITEMRANGE, TRUE, MAKELPARAM(6, 5)); st();
    r("range", LB_SELITEMRANGE, FALSE, MAKELPARAM(2, 99)); st();
    r("rangeex", LB_SELITEMRANGEEX, 2, 4); st();
    r("rangeex", LB_SELITEMRANGEEX, 3, 1); st();
    r("rangeex", LB_SELITEMRANGEEX, 0, 77); st();
    r("all", LB_SETSEL, TRUE, -1); st();
    r("getsel", LB_GETSEL, 2, 0); r("getsel", LB_GETSEL, 200, 0); r("getsel", LB_GETSEL, (WPARAM)-1, 0);
    r("reset", LB_RESETCONTENT, 0, 0); st();
    r("del", LB_DELETESTRING, 0, 0);
    r("text", LB_GETTEXT, 0, (LPARAM)out + sizeof out - 8); r("len", LB_GETTEXTLEN, 0, 0); r("data", LB_GETITEMDATA, 0, 0);
    is(14, modes[k].name);
    end();
}

/* deleting around the anchor and the selection */
static void deletes(void)
{
    static const int del[] = { 1, 3, 4, 5, 7 };
    for (int k = 0; k < 5; k++) {
        for (int m = 0; m < 2; m++) {
            list(m ? LBS_EXTENDEDSEL : 0, 100, 80);
            fill(LB_ADDSTRING, 9);
            if (m) { s(LB_SETSEL, TRUE, 4); s(LB_SETANCHORINDEX, 3, 0); }
            else { s(LB_SETCURSEL, 4, 0); s(LB_SETANCHORINDEX, 3, 0); }
            r("del", LB_DELETESTRING, (WPARAM)del[k], 0); st();
            end();
        }
    }
    is(14, "deleting");
}

static void at(int x, int y) { char b[32]; wsprintfA(b, "at(%d,%d)=%lX", x, y, s(LB_ITEMFROMPOINT, 0, MAKELPARAM(x, y))); put(b); }
static void item(int i) { RECT q = { 7, 7, 7, 7 }; number("rect", s(LB_GETITEMRECT, (WPARAM)i, (LPARAM)&q)); rects("", &q); }

/* where the list scrolls to, and its bars */
static void scrolls(void)
{
    static const struct { const char *name; DWORD style; int cy; } t[] = {
        { "whole items", WS_VSCROLL, 80 }, { "a part of an item", WS_VSCROLL | LBS_NOINTEGRALHEIGHT, 88 },
        { "no bar", 0, 80 }, { "bar always", WS_VSCROLL | LBS_DISABLENOSCROLL, 80 }, { "border", WS_VSCROLL | WS_BORDER, 80 },
    };
    for (int k = 0; k < 5; k++) {
        list(t[k].style, 100, t[k].cy);
        place("w", box); bar(SB_VERT);
        fill(LB_ADDSTRING, 3); place("w", box); bar(SB_VERT);
        at(5, 40); at(5, 60); at(5, 300); at(5, -9); at(500, 60); item(-1); item(2); item(3); item(9);
        r("set", LB_SETTOPINDEX, 2, 0); st();
        fill(LB_ADDSTRING, 3); place("w", box); bar(SB_VERT);
        fill(LB_ADDSTRING, 14); bar(SB_VERT);
        r("set", LB_SETTOPINDEX, 2, 0); st(); bar(SB_VERT);
        r("set", LB_SETTOPINDEX, 19, 0); st(); bar(SB_VERT);
        r("set", LB_SETTOPINDEX, 20, 0); st();
        r("set", LB_SETTOPINDEX, (WPARAM)-1, 0); st();
        r("cur", LB_SETCURSEL, 10, 0); st();
        r("cur", LB_SETCURSEL, 11, 0); st();
        r("cur", LB_SETCURSEL, 3, 0); st();
        r("cur", LB_SETCURSEL, 19, 0); st();
        r("cur", LB_SETCURSEL, 0, 0); st();
        s(WM_VSCROLL, SB_LINEDOWN, 0); st();
        s(WM_VSCROLL, SB_PAGEDOWN, 0); st();
        s(WM_VSCROLL, SB_PAGEUP, 0); st();
        s(WM_VSCROLL, SB_LINEUP, 0); st();
        s(WM_VSCROLL, SB_BOTTOM, 0); st();
        s(WM_VSCROLL, SB_TOP, 0); st();
        s(WM_VSCROLL, MAKELONG(SB_THUMBPOSITION, 6), 0); st();
        s(WM_VSCROLL, MAKELONG(SB_THUMBTRACK, 7), 0); st();
        s(WM_MOUSEWHEEL, MAKELONG(0, (WORD)-120), 0); st();
        s(WM_MOUSEWHEEL, MAKELONG(0, 120), 0); st();
        s(LB_SETTOPINDEX, 99, 0);
        SetWindowPos(box, NULL, 0, 0, 100, 160, SWP_NOMOVE | SWP_NOZORDER); place("w", box); st(); bar(SB_VERT);
        r("height", LB_SETITEMHEIGHT, 0, 10); place("w", box); st(); bar(SB_VERT);
        SetWindowPos(box, NULL, 0, 0, 100, 163, SWP_NOMOVE | SWP_NOZORDER); place("w", box); st();
        for (int i = 0; i < 10; i++)
            s(LB_DELETESTRING, 0, 0);
        st(); bar(SB_VERT);
        s(LB_RESETCONTENT, 0, 0);
        st(); bar(SB_VERT);
        is(16, t[k].name);
        end();
    }
}

static void columns(void)
{
    for (int k = 0; k < 3; k++) {
        on = 1;
        list(LBS_MULTICOLUMN | (k == 1 ? WS_HSCROLL : k == 2 ? WS_HSCROLL | LBS_DISABLENOSCROLL | LBS_EXTENDEDSEL : 0), 200, 80);
        place("w", box); bar(SB_HORZ); bar(SB_VERT);
        fill(LB_ADDSTRING, 7); place("w", box); bar(SB_HORZ); item(0); item(6);
        r("width", LB_SETCOLUMNWIDTH, 60, 0); item(0); item(6); bar(SB_HORZ);
        fill(LB_ADDSTRING, 20); place("w", box); bar(SB_HORZ); bar(SB_VERT); item(6); item(26);
        r("set", LB_SETTOPINDEX, 7, 0); st(); bar(SB_HORZ); item(6);
        r("set", LB_SETTOPINDEX, 26, 0); st(); bar(SB_HORZ);
        r("set", LB_SETTOPINDEX, 0, 0); st();
        at(5, 5); at(70, 20); at(70, 79); at(199, 5); at(-3, 5); at(5, 90); at(250, 5);
        SetFocus(box);
        key("right", VK_RIGHT); st();
        key("right", VK_RIGHT); st();
        key("down", VK_DOWN); st();
        key("left", VK_LEFT); st();
        key("next", VK_NEXT); st();
        key("next", VK_NEXT); st();
        key("prior", VK_PRIOR); st();
        key("end", VK_END); st(); bar(SB_HORZ);
        key("right", VK_RIGHT); st();
        key("home", VK_HOME); st();
        r("cur", LB_SETCURSEL, 20, 0); st();
        s(WM_HSCROLL, SB_LINERIGHT, 0); st();
        s(WM_HSCROLL, SB_LINELEFT, 0); st();
        s(WM_HSCROLL, SB_PAGELEFT, 0); st();
        s(WM_HSCROLL, SB_PAGERIGHT, 0); st();
        s(WM_HSCROLL, SB_LEFT, 0); st();
        s(WM_HSCROLL, SB_RIGHT, 0); st();
        s(WM_HSCROLL, MAKELONG(SB_THUMBPOSITION, 1), 0); st();
        click("click", 70, 5, 0); st();
        SetWindowPos(box, NULL, 0, 0, 200, 115, SWP_NOMOVE | SWP_NOZORDER); place("w", box); st(); bar(SB_HORZ); item(26);
        s(LB_RESETCONTENT, 0, 0); bar(SB_HORZ); at(5, 5); at(100, 5);
        is(18, "columns");
        end();
    }
    list(LBS_MULTICOLUMN, 200, 80);     /* the first width comes from the font */
    fill(LB_ADDSTRING, 7); item(6);
    s(WM_SETFONT, (WPARAM)GetStockObject(ANSI_VAR_FONT), 0); item(6);
    is(18, "the width of a column");
    end();
}

/* one height for each item */
static void heights(void)
{
    on = 1;
    list(LBS_OWNERDRAWVARIABLE | WS_VSCROLL, 100, 100);
    r("height", LB_GETITEMHEIGHT, 0, 0); place("w", box);
    for (int i = 0; i < 10; i++)
        s(LB_ADDSTRING, 0, i + 1);
    on = 0;
    place("w", box); bar(SB_VERT); item(0); item(2); item(9); item(10); item(-1); item(99);
    r("height", LB_GETITEMHEIGHT, 3, 0); r("height", LB_GETITEMHEIGHT, 30, 0);
    at(5, 5); at(5, 25); at(5, 99); at(5, 200); at(5, -1); at(200, 5);
    r("set", LB_SETTOPINDEX, 3, 0); st(); item(2); item(3); item(5); bar(SB_VERT);
    r("set", LB_SETTOPINDEX, 9, 0); st(); bar(SB_VERT);
    r("cur", LB_SETCURSEL, 0, 0); st(); r("cur", LB_SETCURSEL, 9, 0); st(); r("cur", LB_SETCURSEL, 3, 0); st();
    r("cur", LB_SETCURSEL, 7, 0); st();
    key("next", VK_NEXT); st(); key("prior", VK_PRIOR); st(); key("prior", VK_PRIOR); st(); key("next", VK_NEXT); st();
    s(WM_VSCROLL, SB_PAGEDOWN, 0); st(); s(WM_VSCROLL, SB_PAGEUP, 0); st(); s(WM_VSCROLL, SB_PAGEUP, 0); st();
    r("setheight", LB_SETITEMHEIGHT, 1, 50); r("height", LB_GETITEMHEIGHT, 1, 0); r("height", LB_GETITEMHEIGHT, 2, 0);
    r("setheight", LB_SETITEMHEIGHT, 1, 0); r("setheight", LB_SETITEMHEIGHT, 1, 256); r("setheight", LB_SETITEMHEIGHT, 77, 20);
    r("text", LB_GETTEXTLEN, 1, 0); r("data", LB_GETITEMDATA, 1, 0);
    r("find", LB_FINDSTRING, (WPARAM)-1, 5); r("find", LB_FINDSTRINGEXACT, (WPARAM)-1, 5); r("select", LB_SELECTSTRING, (WPARAM)-1, 5);
    on = 1;
    r("del", LB_DELETESTRING, 2, 0);
    s(LB_SETITEMDATA, 1, 0); r("del", LB_DELETESTRING, 1, 0);
    put("reset"); s(LB_RESETCONTENT, 0, 0);
    s(LB_ADDSTRING, 0, 5); put("destroy");
    DestroyWindow(box);
    is(21, "variable heights");

    static const struct { const char *name; DWORD style; } t[] = {
        { "fixed", LBS_OWNERDRAWFIXED }, { "fixed with strings", LBS_OWNERDRAWFIXED | LBS_HASSTRINGS },
        { "variable with strings", LBS_OWNERDRAWVARIABLE | LBS_HASSTRINGS }, { "strings", 0 },
        { "fixed, sorted", LBS_OWNERDRAWFIXED | LBS_SORT }, { "no data", LBS_OWNERDRAWFIXED | LBS_NODATA },
    };
    for (int k = 0; k < 6; k++) {
        on = 1;
        list(t[k].style, 100, 90);
        r("height", LB_GETITEMHEIGHT, 0, 0); place("w", box); number("style", GetWindowLongA(box, GWL_STYLE) & 0xFFFF);
        LPARAM a = t[k].style & LBS_HASSTRINGS || !k-3 ? (LPARAM)"one" : 5, b = a == 5 ? 2 : (LPARAM)"two", c = a == 5 ? 9 : (LPARAM)"six";
        if (k == 3) { a = (LPARAM)"one"; b = (LPARAM)"two"; c = (LPARAM)"six"; }
        r("add", LB_ADDSTRING, 0, a); r("add", LB_ADDSTRING, 0, b); r("add", LB_ADDSTRING, 0, c);
        r("insert", LB_INSERTSTRING, 1, a);
        r("setdata", LB_SETITEMDATA, 0, 33); r("setdata", LB_SETITEMDATA, 50, 33); r("setdata", LB_SETITEMDATA, (WPARAM)-1, 34);
        r("data", LB_GETITEMDATA, 0, 0); r("data", LB_GETITEMDATA, 1, 0);
        r("find", LB_FINDSTRING, (WPARAM)-1, c); r("select", LB_SELECTSTRING, (WPARAM)-1, c);
        r("len", LB_GETTEXTLEN, 0, 0); r("setheight", LB_SETITEMHEIGHT, 0, 30); r("height", LB_GETITEMHEIGHT, 0, 0); place("w", box);
        s(WM_SETFONT, (WPARAM)GetStockObject(ANSI_VAR_FONT), 0); r("height", LB_GETITEMHEIGHT, 0, 0); place("w", box);
        r("del", LB_DELETESTRING, 0, 0);
        put("destroy");
        DestroyWindow(box);
        is(21, t[k].name);
    }
    on = 0;
}

/* which items the program is asked to draw, and for what */
static void draws(void)
{
    for (int k = 0; k < 3; k++) {
        SetFocus(dad);
        list(LBS_OWNERDRAWFIXED | WS_VSCROLL | (k == 1 ? LBS_EXTENDEDSEL : k == 2 ? LBS_MULTIPLESEL : 0), 100, 80);
        for (int i = 0; i < 6; i++)
            s(LB_ADDSTRING, 0, i);
        on = 2;
        UpdateWindow(box); put("| focus");
        SetFocus(box); put(";"); UpdateWindow(box); put("| down");
        s(WM_KEYDOWN, VK_DOWN, 1); put(";"); UpdateWindow(box); put("| down");
        s(WM_KEYDOWN, VK_DOWN, 1); put(";"); UpdateWindow(box); put("| click");
        s(WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(5, 5)); put(";"); s(WM_LBUTTONUP, 0, MAKELPARAM(5, 5)); put(";"); UpdateWindow(box);
        put("| cursel");
        s(LB_SETCURSEL, 2, 0); put(";"); UpdateWindow(box); put("| setsel");
        s(LB_SETSEL, TRUE, 3); put(";"); UpdateWindow(box); put("| end");
        s(WM_KEYDOWN, VK_END, 1); put(";"); UpdateWindow(box); put("| scroll");
        s(WM_VSCROLL, SB_LINEUP, 0); put(";"); UpdateWindow(box); put("| add");
        s(LB_ADDSTRING, 0, 9); put(";"); UpdateWindow(box); put("| insert");
        s(LB_INSERTSTRING, 2, 9); put(";"); UpdateWindow(box); put("| delete");
        s(LB_DELETESTRING, 3, 0); put(";"); UpdateWindow(box); put("| kill");
        SetFocus(dad); put(";"); UpdateWindow(box); put("| disable");
        EnableWindow(box, FALSE); put(";"); UpdateWindow(box);
        on = 0;
        s(LB_RESETCONTENT, 0, 0);
        UpdateWindow(box);
        EnableWindow(box, TRUE);
        on = 2;
        put("| empty"); SetFocus(box); put(";"); UpdateWindow(box);
        is(22, k == 0 ? "drawing" : k == 1 ? "drawing, extended" : "drawing, multiple");
        end();
    }
}

/* the box around the pixels of colour c, or not of colour c, in q */
static void ink(const char *name, HDC dc, const RECT *q, COLORREF c, int not)
{
    RECT f = { 9999, 9999, -1, -1 };
    for (int y = q->top; y < q->bottom; y++)
        for (int x = q->left; x < q->right; x++)
            if ((GetPixel(dc, x, y) == c) != not) {
                if (x < f.left) f.left = x;
                if (y < f.top) f.top = y;
                if (x >= f.right) f.right = x + 1;
                if (y >= f.bottom) f.bottom = y + 1;
            }
    rects(name, &f);
}

/* where the text's pixels are, from where TextOut has them at (0, 0) */
static void text_ink(const char *name, HDC dc, const RECT *q, COLORREF c, int not)
{
    RECT p = { 0, 0, 40, 20 };
    POINT f = { 99, 99 };
    HDC m = CreateCompatibleDC(dc);
    HBITMAP b = CreateCompatibleBitmap(dc, 40, 20), o = SelectObject(m, b);
    SelectObject(m, GetStockObject(SYSTEM_FONT));
    FillRect(m, &p, GetStockObject(WHITE_BRUSH));
    TextOutA(m, 0, 0, "H", 1);
    for (int y = 0; y < 20; y++)
        for (int x = 0; x < 40; x++)
            if (GetPixel(m, x, y) != RGB(255, 255, 255)) {
                if (x < f.x) f.x = x;
                if (y < f.y) f.y = y;
            }
    DeleteObject(SelectObject(m, o));
    DeleteDC(m);
    int x0 = 9999, y0 = 9999;
    for (int y = q->top; y < q->bottom; y++)
        for (int x = q->left; x < q->right; x++)
            if ((GetPixel(dc, x, y) == c) != not) {
                if (x < x0) x0 = x;
                if (y < y0) y0 = y;
            }
    char s_[60];
    wsprintfA(s_, "%s(%ld,%ld)", name, x0 - f.x, y0 - f.y);
    put(s_);
}

static void looks(void)
{
    static const struct { const char *name; DWORD style; const char *text; } t[] = {
        { "text", 0, "HH" }, { "tabs", LBS_USETABSTOPS, "H\tH" }, { "a tab without tab stops", 0, "H\tH" }, { "disabled", WS_DISABLED, "HH" },
        { "columns", LBS_MULTICOLUMN, "HH" },
    };
    for (int k = 0; k < 5; k++) {
        SetFocus(dad);
        list(t[k].style, 120, 80);
        s(LB_ADDSTRING, 0, (LPARAM)t[k].text);
        s(LB_ADDSTRING, 0, (LPARAM)t[k].text);
        s(LB_SETCURSEL, 1, 0);
        if (k == 3)
            s(LB_SETCURSEL, (WPARAM)-1, 0);
        UpdateWindow(box);
        HDC dc = GetDC(box);
        RECT q;
        COLORREF win = GetSysColor(COLOR_WINDOW);
        s(LB_GETITEMRECT, 0, (LPARAM)&q);
        text_ink("ink", dc, &q, win, 1);
        if (k == 3) text_ink("gray", dc, &q, GetSysColor(COLOR_GRAYTEXT), 0);
        s(LB_GETITEMRECT, 1, (LPARAM)&q);
        ink("bar", dc, &q, GetSysColor(COLOR_HIGHLIGHT), 0);
        if (k != 3) text_ink("chosen", dc, &q, GetSysColor(COLOR_HIGHLIGHTTEXT), 0);
        if (k == 1) {
            int stops[] = { 40 };
            r("tabs", LB_SETTABSTOPS, 1, (LPARAM)stops);
            InvalidateRect(box, NULL, TRUE); UpdateWindow(box);
            s(LB_GETITEMRECT, 0, (LPARAM)&q); text_ink("ink", dc, &q, win, 1);
            r("tabs", LB_SETTABSTOPS, 0, 0);
            InvalidateRect(box, NULL, TRUE); UpdateWindow(box);
            text_ink("ink", dc, &q, win, 1);
        }
        ReleaseDC(box, dc);
        is(23, t[k].name);
        end();
    }
    brush = CreateSolidBrush(RGB(0, 0, 255));
    list(0, 120, 90);
    s(LB_ADDSTRING, 0, (LPARAM)"HH");
    UpdateWindow(box);
    HDC dc = GetDC(box);
    RECT q = { 0, 0, 120, 90 };
    text_ink("text", dc, &q, RGB(255, 0, 0), 0); ink("brush", dc, &q, RGB(0, 0, 255), 0);
    ReleaseDC(box, dc);
    is(23, "the parent's colours");
    end();
    DeleteObject(brush);
    brush = NULL;
}

/* what is found, and the order of LBS_SORT */
static void finds(void)
{
    static const char *const w[] = { "beta", "Alpha", "alpha", "[dir]", "[-c-]", "[a]", "[-z-]", "a_b", "a-b", "ab", "aB", "Zed", "it's", "", " x", "1", "10", "2" };
    char b[80];
    list(LBS_SORT, 100, 80);
    for (int i = 0; i < 18; i++)
        number("", s(LB_ADDSTRING, 0, (LPARAM)w[i]));
    for (int i = 0; i < 18; i++) {
        s(LB_GETTEXT, (WPARAM)i, (LPARAM)b);
        put(b); put("|");
    }
    is(24, "sorted");
    static const char *const f[] = { "a", "AL", "alpha", "dir", "c", "[", "-c", "z", "", "IT", "1" };
    for (int i = 0; i < 11; i++) {
        wsprintfA(b, "%s:%ld,%ld,%ld,%ld,%ld", f[i], s(LB_FINDSTRING, (WPARAM)-1, (LPARAM)f[i]), s(LB_FINDSTRING, 5, (LPARAM)f[i]),
                  s(LB_FINDSTRING, 90, (LPARAM)f[i]), s(LB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)f[i]), s(LB_FINDSTRINGEXACT, 5, (LPARAM)f[i]));
        put(b);
    }
    r("null", LB_FINDSTRING, (WPARAM)-1, 0);
    is(24, "found");
    end();
    list(0, 100, 80);
    r("extent", LB_SETHORIZONTALEXTENT, 300, 0); bar(SB_HORZ); r("extent", LB_GETHORIZONTALEXTENT, 0, 0); place("w", box);
    r("storage", LB_INITSTORAGE, 100, 5000); r("storage", LB_INITSTORAGE, 0, 0); number("locale", s(LB_GETLOCALE, 0, 0) == (long)GetUserDefaultLCID());
    number("locale", s(LB_SETLOCALE, 0x409, 0) == (long)GetUserDefaultLCID()); r("locale", LB_GETLOCALE, 0, 0); r("locale", LB_SETLOCALE, 0x7777, 0);
    is(24, "no horizontal bar");
    end();
    list(WS_HSCROLL | WS_VSCROLL, 100, 80);
    bar(SB_HORZ); fill(LB_ADDSTRING, 10); place("w", box);
    r("extent", LB_SETHORIZONTALEXTENT, 300, 0); bar(SB_HORZ); bar(SB_VERT); place("w", box); item(0); item(2);
    s(WM_HSCROLL, SB_LINERIGHT, 0); bar(SB_HORZ); item(0); s(WM_HSCROLL, SB_PAGERIGHT, 0); bar(SB_HORZ); s(WM_HSCROLL, SB_RIGHT, 0); bar(SB_HORZ); item(1);
    s(WM_HSCROLL, MAKELONG(SB_THUMBPOSITION, 33), 0); bar(SB_HORZ); s(WM_HSCROLL, SB_LINELEFT, 0); bar(SB_HORZ);
    key("right", VK_RIGHT); bar(SB_HORZ); st(); key("left", VK_LEFT); bar(SB_HORZ); st();
    r("cur", LB_SETCURSEL, 9, 0); st(); r("set", LB_SETTOPINDEX, 99, 0); st();
    r("extent", LB_SETHORIZONTALEXTENT, 50, 0); bar(SB_HORZ); bar(SB_VERT); place("w", box); st();
    is(24, "horizontal bar");
    end();
}

static void windows(void)
{
    static const struct { const char *name; DWORD ex, style; int cy; } t[] = {
        { "plain", 0, 0, 90 }, { "border", 0, WS_BORDER, 90 }, { "edge", WS_EX_CLIENTEDGE, 0, 90 }, { "bar", WS_EX_CLIENTEDGE, WS_VSCROLL, 90 },
        { "exact", 0, 0, 80 }, { "small", 0, 0, 10 }, { "no integral", 0, LBS_NOINTEGRALHEIGHT, 90 },
        { "columns", 0, LBS_MULTICOLUMN | WS_HSCROLL, 90 }, { "fixed", 0, LBS_OWNERDRAWFIXED, 90 }, { "both edges", WS_EX_CLIENTEDGE, WS_BORDER, 90 },
    };
    for (int k = 0; k < 10; k++) {
        put(t[k].name);
        make("LISTBOX", t[k].ex, t[k].style, 100, t[k].cy, 1);
        place("", box);
        SetWindowPos(box, NULL, 0, 0, 100, 75, SWP_NOMOVE | SWP_NOZORDER); place("", box);
        s(WM_SETFONT, (WPARAM)GetStockObject(ANSI_VAR_FONT), 0); place("", box); r("h", LB_GETITEMHEIGHT, 0, 0);
        SetWindowPos(box, NULL, 0, 0, 100, 75, SWP_NOMOVE | SWP_NOZORDER); place("", box);
        number("style", GetWindowLongA(box, GWL_STYLE) >> 16); number("ex", GetWindowLongA(box, GWL_EXSTYLE));
        r("text", WM_GETTEXTLENGTH, 0, 0);
        end();
    }
    is(25, "sizes");
    put("bits"); number("", GetClassLongA(make("LISTBOX", 0, 0, 50, 50, 1), GCL_STYLE)); number("", GetClassLongA(box, GCL_CBWNDEXTRA)); end();
    number("", GetClassLongA(make("COMBOBOX", 0, 0, 50, 50, 1), GCL_STYLE)); number("", GetClassLongA(box, GCL_CBWNDEXTRA)); end();
    is(25, "class");
}

/* ---------------------------------------------------------------- combo boxes */

static HWND c_edit, c_list;
static void parts(void)
{
    COMBOBOXINFO i = { .cbSize = sizeof i };
    c_edit = c_list = NULL;
    HMODULE u = GetModuleHandleA("USER32");
    BOOL (WINAPI *info)(HWND, COMBOBOXINFO *) = (void *)GetProcAddress(u, "GetComboBoxInfo");
    if (info && info(box, &i)) {
        c_list = i.hwndList;
        c_edit = i.hwndItem;
        rects("item", &i.rcItem);
        rects("button", &i.rcButton);
        number("state", (long)i.stateButton);
        number("own", i.hwndItem == box ? 1 : !i.hwndItem ? 0 : i.hwndItem == i.hwndList ? 2 : IsWindow(i.hwndItem) ? 3 : 4);
        if (!IsWindow(c_edit)) c_edit = NULL;
    }
}
static void window(const char *name, HWND h)
{
    char b[80];
    if (!h || h == box) return;
    place(name, h);
    wsprintfA(b, "%lX/%lX,id%ld,%s", GetWindowLongA(h, GWL_STYLE), GetWindowLongA(h, GWL_EXSTYLE), GetWindowLongA(h, GWL_ID),
              GetParent(h) == box ? "ours" : GetParent(h) == dad ? "dad's" : GetParent(h) ? "other's" : "nobody's");
    put(b);
    if (h == c_edit)
        return;
    GetClassNameA(h, b, sizeof b);
    put(b);
    number("extra", GetClassLongA(h, GCL_CBWNDEXTRA)); number("class", GetClassLongA(h, GCL_STYLE));
    number("top", FindWindowExA(NULL, NULL, b, NULL) == h);
}
static void cst(void)
{
    char b[80], e[32] = "";
    s(WM_GETTEXT, 32, (LPARAM)e);
    HWND f = GetFocus();
    DWORD z = (DWORD)s(CB_GETEDITSEL, 0, 0);
    wsprintfA(b, "[%ld '%s' %s%d-%d %s]", s(CB_GETCURSEL, 0, 0), e, s(CB_GETDROPPEDSTATE, 0, 0) ? "open " : "", (short)LOWORD(z), (short)HIWORD(z),
              f == dad ? "dad" : f == box ? "combo" : f && f == c_edit ? "edit" : f && f == c_list ? "list" : f ? "?" : "none");
    put(b);
}

static const struct { const char *name; DWORD style; } kinds[] = {
    { "simple", CBS_SIMPLE }, { "dropdown", CBS_DROPDOWN }, { "dropdownlist", CBS_DROPDOWNLIST },
};

static void combo_windows(void)
{
    for (int k = 0; k < 3; k++) {
        combo(kinds[k].style, 100);
        place("w", box); number("style", GetWindowLongA(box, GWL_STYLE)); number("ex", GetWindowLongA(box, GWL_EXSTYLE));
        parts(); window("edit", c_edit); window("list", c_list);
        RECT q;
        s(CB_GETDROPPEDCONTROLRECT, 0, (LPARAM)&q); MapWindowPoints(NULL, dad, (POINT *)&q, 2); rects("dropped", &q);
        r("h", CB_GETITEMHEIGHT, (WPARAM)-1, 0); r("h", CB_GETITEMHEIGHT, 0, 0); r("width", CB_GETDROPPEDWIDTH, 0, 0);
        r("seth", CB_SETITEMHEIGHT, (WPARAM)-1, 20); place("w", box); parts(); if (c_edit && c_edit != box) place("edit", c_edit); place("list", c_list);
        r("seth", CB_SETITEMHEIGHT, 0, 20); place("list", c_list);
        s(CB_GETDROPPEDCONTROLRECT, 0, (LPARAM)&q); MapWindowPoints(NULL, dad, (POINT *)&q, 2); rects("dropped", &q);
        s(WM_SETFONT, (WPARAM)GetStockObject(ANSI_VAR_FONT), 0); place("w", box); parts(); if (c_edit && c_edit != box) place("edit", c_edit); place("list", c_list);
        r("h", CB_GETITEMHEIGHT, (WPARAM)-1, 0); r("h", CB_GETITEMHEIGHT, 0, 0);
        SetWindowPos(box, NULL, 0, 0, 150, 60, SWP_NOMOVE | SWP_NOZORDER); place("w", box); if (c_edit && c_edit != box) place("edit", c_edit); place("list", c_list);
        s(CB_GETDROPPEDCONTROLRECT, 0, (LPARAM)&q); MapWindowPoints(NULL, dad, (POINT *)&q, 2); rects("dropped", &q);
        fill(CB_ADDSTRING, 3); r("show", CB_SHOWDROPDOWN, TRUE, 0); window("list", c_list); number("visible", IsWindowVisible(c_list));
        r("show", CB_SHOWDROPDOWN, FALSE, 0); fill(CB_ADDSTRING, 30); s(CB_SHOWDROPDOWN, TRUE, 0); window("list", c_list);
        SCROLLINFO si = { sizeof si, SIF_ALL, 0, 0, 0, 0, 0 };
        GetScrollInfo(c_list, SB_VERT, &si); number("max", si.nMax); number("page", (long)si.nPage);
        s(CB_SHOWDROPDOWN, FALSE, 0); r("width", CB_SETDROPPEDWIDTH, 222, 0); s(CB_SHOWDROPDOWN, TRUE, 0); place("list", c_list);
        r("setw", CB_SETITEMHEIGHT, 0, 11); place("list", c_list);
        s(CB_SHOWDROPDOWN, FALSE, 0);
        r("code", WM_GETDLGCODE, 0, 0); if (c_edit && c_edit != box) number("code", SendMessageA(c_edit, WM_GETDLGCODE, 0, 0));
        is(58, kinds[k].name);
        end();
    }
    static const struct { const char *name; DWORD style; int cy; } t[] = {
        { "bar", WS_VSCROLL, 100 }, { "bar always", WS_VSCROLL | CBS_DISABLENOSCROLL, 100 }, { "no integral", CBS_NOINTEGRALHEIGHT, 100 },
        { "low", 0, 10 }, { "one", 0, 45 },
    };
    for (int k = 0; k < 5; k++) {
        combo(CBS_DROPDOWNLIST | t[k].style, t[k].cy);
        put(t[k].name); place("w", box); parts(); window("list", c_list);
        s(CB_SHOWDROPDOWN, TRUE, 0); place("empty", c_list); s(CB_SHOWDROPDOWN, FALSE, 0);
        fill(CB_ADDSTRING, 2); s(CB_SHOWDROPDOWN, TRUE, 0); window("two", c_list);
        fill(CB_ADDSTRING, 20); place("more", c_list); s(CB_SHOWDROPDOWN, FALSE, 0); s(CB_SHOWDROPDOWN, TRUE, 0); window("many", c_list);
        s(CB_RESETCONTENT, 0, 0); window("reset", c_list);
        is(58, "drop-down list");
        end();
    }
    combo(CBS_DROPDOWNLIST, 300);       /* no room below on the screen */
    fill(CB_ADDSTRING, 30); parts();
    RECT q;
    GetWindowRect(dad, &q);
    int sh = GetSystemMetrics(SM_CYSCREEN);
    SetWindowPos(dad, NULL, q.left, sh - 100, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    s(CB_SHOWDROPDOWN, TRUE, 0); place("list", c_list); s(CB_SHOWDROPDOWN, FALSE, 0);
    SetWindowPos(dad, NULL, q.left, q.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    is(58, "above");
    end();
}

static void combo_mice(int k)
{
    SetFocus(dad);
    combo(kinds[k].style, 100);
    fill(CB_ADDSTRING, 8);
    parts();
    out[0] = 0;
    on = 1;
    cst();
    HWND e = c_edit;
    put("button"); number("", s(WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(92, 10))); cst();
    number("cap", GetCapture() == box ? 1 : GetCapture() == c_list ? 2 : GetCapture() ? 3 : 0);
    put("/"); number("", s(WM_LBUTTONUP, 0, MAKELPARAM(92, 10))); cst();
    number("cap", GetCapture() == box ? 1 : GetCapture() == c_list ? 2 : GetCapture() ? 3 : 0);
    put("move"); SendMessageA(c_list, WM_MOUSEMOVE, 0, MAKELPARAM(5, 20)); cst(); number("lb", SendMessageA(c_list, LB_GETCURSEL, 0, 0));
    put("press"); SendMessageA(c_list, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(5, 20)); cst();
    put("/"); SendMessageA(c_list, WM_LBUTTONUP, 0, MAKELPARAM(5, 20)); cst();
    number("cap", GetCapture() == box ? 1 : GetCapture() == c_list ? 2 : GetCapture() ? 3 : 0);
    put("again"); s(WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(92, 10)); s(WM_LBUTTONUP, 0, MAKELPARAM(92, 10)); cst();
    put("same"); SendMessageA(c_list, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(5, 20)); SendMessageA(c_list, WM_LBUTTONUP, 0, MAKELPARAM(5, 20)); cst();
    put("again"); s(WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(92, 10)); s(WM_LBUTTONUP, 0, MAKELPARAM(92, 10)); cst();
    put("outside"); SendMessageA(c_list, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(5, -90)); put("/"); SendMessageA(c_list, WM_LBUTTONUP, 0, MAKELPARAM(5, -90)); cst();
    s(CB_SHOWDROPDOWN, FALSE, 0); cst();
    put("drag"); s(WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(92, 10)); s(WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(20, 60)); cst();
    number("lb", SendMessageA(c_list, LB_GETCURSEL, 0, 0)); number("cap", GetCapture() == box ? 1 : GetCapture() == c_list ? 2 : 0);
    if (GetCapture() == c_list) SendMessageA(c_list, WM_LBUTTONUP, 0, MAKELPARAM(20, 40));
    else s(WM_LBUTTONUP, 0, MAKELPARAM(20, 60));
    cst();
    s(CB_SHOWDROPDOWN, FALSE, 0); cst();
    put("field"); s(WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(20, 10)); s(WM_LBUTTONUP, 0, MAKELPARAM(20, 10)); cst();
    put("field"); s(WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(20, 10)); s(WM_LBUTTONUP, 0, MAKELPARAM(20, 10)); cst();
    put("show"); s(CB_SHOWDROPDOWN, TRUE, 0); cst(); put("away"); SetFocus(dad); cst();
    put("back"); SetFocus(box); cst(); put("away"); SetFocus(dad); cst();
    if (e && e != box) { put("typed"); SetFocus(e); SendMessageA(e, WM_CHAR, 'x', 1); cst(); SetFocus(dad); }
    is(59, kinds[k].name);
    end();
}

static void ckey(const char *name, int vk)
{
    HWND f = GetFocus();
    put(name);
    SendMessageA(f, WM_KEYDOWN, (WPARAM)vk, 1);
    SendMessageA(f, WM_KEYUP, (WPARAM)vk, (LPARAM)0xC0000001);
    cst();
}
static void cchr(int c)
{
    char b[8];
    wsprintfA(b, c < 32 ? "%d" : "'%c'", c);
    put(b);
    SendMessageA(GetFocus(), WM_CHAR, (WPARAM)c, 1);
    cst();
}
static void combo_keys(int k)
{
    for (int x = 0; x < 2; x++) {
        SetFocus(dad);
        combo(kinds[k].style, 100);
        fill(CB_ADDSTRING, 12);
        parts();
        out[0] = 0;
        r("ui", CB_SETEXTENDEDUI, (WPARAM)x, 0); r("ui", CB_GETEXTENDEDUI, 0, 0);
        on = 1;
        SetFocus(box); cst();
        ckey("down", VK_DOWN); ckey("down", VK_DOWN); ckey("up", VK_UP); ckey("up", VK_UP); ckey("right", VK_RIGHT); ckey("left", VK_LEFT);
        ckey("next", VK_NEXT); ckey("prior", VK_PRIOR); ckey("end", VK_END); ckey("home", VK_HOME); ckey("return", VK_RETURN); ckey("escape", VK_ESCAPE);
        ckey("f4", VK_F4); number("code", SendMessageA(GetFocus(), WM_GETDLGCODE, 0, 0)); ckey("down", VK_DOWN); ckey("next", VK_NEXT); ckey("return", VK_RETURN);
        s(CB_SHOWDROPDOWN, FALSE, 0);
        ckey("f4", VK_F4); ckey("down", VK_DOWN); ckey("escape", VK_ESCAPE);
        s(CB_SHOWDROPDOWN, FALSE, 0);
        ckey("f4", VK_F4); ckey("down", VK_DOWN); ckey("f4", VK_F4);
        s(CB_SHOWDROPDOWN, FALSE, 0);
        put("alt-down"); SendMessageA(GetFocus(), WM_SYSKEYDOWN, VK_DOWN, 0x20000001); cst(); ckey("down", VK_DOWN);
        put("alt-up"); SendMessageA(GetFocus(), WM_SYSKEYDOWN, VK_UP, 0x20000001); cst();
        s(CB_SHOWDROPDOWN, FALSE, 0);
        int l = len(out);                   /* SE drops the first character after Alt+Up */
        on = 0; cchr('c'); out[l] = 0; on = 1;
        s(WM_SETTEXT, 0, 0); cchr('c'); cchr('?'); cchr(' ');
        s(CB_SHOWDROPDOWN, TRUE, 0); cst(); cchr('d'); cchr('\r'); s(CB_SHOWDROPDOWN, FALSE, 0); cst();
        is(60, kinds[k].name);
        end();
    }
}

static void combo_messages(int k)
{
    char b[40];
    SetFocus(dad);
    combo(kinds[k].style | CBS_AUTOHSCROLL, 100);
    parts();
    out[0] = 0;
    on = 1;
    cst();
    r("cur", CB_SETCURSEL, 0, 0); r("add", CB_ADDSTRING, 0, (LPARAM)"abc"); r("add", CB_ADDSTRING, 0, (LPARAM)"abcd"); r("add", CB_ADDSTRING, 0, (LPARAM)"xyz");
    r("ins", CB_INSERTSTRING, 1, (LPARAM)"[in]"); r("ins", CB_INSERTSTRING, 9, (LPARAM)"in"); cst();
    r("cur", CB_SETCURSEL, 1, 0); cst(); r("cur", CB_SETCURSEL, 88, 0); cst(); r("cur", CB_SETCURSEL, 2, 0); r("cur", CB_SETCURSEL, (WPARAM)-1, 0); cst();
    r("select", CB_SELECTSTRING, (WPARAM)-1, (LPARAM)"ABCD"); cst(); r("select", CB_SELECTSTRING, (WPARAM)-1, (LPARAM)"q"); cst();
    r("find", CB_FINDSTRING, 0, (LPARAM)"ab"); r("find", CB_FINDSTRING, (WPARAM)-1, (LPARAM)"in"); r("find", CB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)"in");
    r("settext", WM_SETTEXT, 0, (LPARAM)"xyz"); cst(); r("settext", WM_SETTEXT, 0, (LPARAM)"none"); cst(); r("settext", WM_SETTEXT, 0, 0); cst();
    r("cur", CB_SETCURSEL, 0, 0); r("editsel", CB_SETEDITSEL, 0, MAKELPARAM(1, 2)); cst(); r("editsel", CB_SETEDITSEL, 0, MAKELPARAM(-1, 0)); cst();
    r("editsel", CB_SETEDITSEL, 0, MAKELPARAM(0, -1)); cst();
    r("len", CB_GETLBTEXTLEN, 0, 0); r("len", CB_GETLBTEXTLEN, 77, 0); r("text", CB_GETLBTEXT, 1, (LPARAM)b); put(b); r("text", CB_GETLBTEXT, 77, (LPARAM)b);
    r("data", CB_SETITEMDATA, 0, 5); r("data", CB_GETITEMDATA, 0, 0); r("data", CB_GETITEMDATA, 99, 0); r("data", CB_SETITEMDATA, 99, 5);
    r("top", CB_SETTOPINDEX, 1, 0); r("top", CB_GETTOPINDEX, 0, 0); r("top", CB_SETTOPINDEX, 99, 0);
    r("limit", CB_LIMITTEXT, 5, 0); r("storage", CB_INITSTORAGE, 10, 100); r("extent", CB_SETHORIZONTALEXTENT, 200, 0); r("extent", CB_GETHORIZONTALEXTENT, 0, 0);
    number("locale", s(CB_GETLOCALE, 0, 0) == (long)GetUserDefaultLCID()); r("locale", CB_SETLOCALE, 0x7777, 0); r("width", CB_SETDROPPEDWIDTH, 50, 0);
    r("h", CB_SETITEMHEIGHT, (WPARAM)-1, 0); r("h", CB_SETITEMHEIGHT, 0, 0); r("h", CB_SETITEMHEIGHT, 0, 300); r("h", CB_SETITEMHEIGHT, (WPARAM)-1, 300); r("h", CB_GETITEMHEIGHT, 0, 0);
    r("del", CB_DELETESTRING, 0, 0); cst(); r("del", CB_DELETESTRING, 99, 0); r("cur", CB_SETCURSEL, 1, 0); r("del", CB_DELETESTRING, 2, 0); cst();
    r("count", CB_GETCOUNT, 0, 0); r("reset", CB_RESETCONTENT, 0, 0); cst(); r("gettext", WM_GETTEXT, 2, (LPARAM)b); r("gettext", WM_GETTEXTLENGTH, 0, 0);
    r("ui", CB_SETEXTENDEDUI, 5, 0); r("copy", WM_COPY, 0, 0);
    s(CB_ADDSTRING, 0, (LPARAM)"abcdef"); s(CB_SETCURSEL, 0, 0); r("gettext", WM_GETTEXT, 4, (LPARAM)b); put(b);
    is(69, kinds[k].name);
    end();
}

/* a list left with another item under the pointer, text that begins like
 * an item, sizes after a field height of the program's own */
static void combo_rest(void)
{
    for (int k = 1; k < 3; k++) {
        SetFocus(dad);
        combo(kinds[k].style | WS_VSCROLL, 100);
        fill(CB_ADDSTRING, 8);
        parts(); out[0] = 0;
        on = 1;
        s(CB_SETCURSEL, 1, 0); SetFocus(box);
        for (int i = 0; i < 4; i++) {
            put("hover");
            s(WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(92, 10)); s(WM_LBUTTONUP, 0, MAKELPARAM(92, 10));
            number("top", SendMessageA(c_list, LB_GETTOPINDEX, 0, 0));
            SendMessageA(c_list, WM_MOUSEMOVE, 0, MAKELPARAM(5, 40)); cst();
            if (i == 0) { put("hide"); s(CB_SHOWDROPDOWN, FALSE, 0); }
            if (i == 1) { put("f4"); SendMessageA(GetFocus(), WM_KEYDOWN, VK_F4, 1); }
            if (i == 2) { put("outside"); SendMessageA(c_list, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(5, -90)); SendMessageA(c_list, WM_LBUTTONUP, 0, MAKELPARAM(5, -90)); }
            if (i == 3) { put("dad"); SetFocus(dad); }
            cst();
        }
        SetFocus(box); s(CB_SETCURSEL, 7, 0); s(CB_SHOWDROPDOWN, TRUE, 0); number("top", SendMessageA(c_list, LB_GETTOPINDEX, 0, 0));
        s(CB_SHOWDROPDOWN, FALSE, 0); s(CB_SETCURSEL, 3, 0); cst(); s(CB_SHOWDROPDOWN, TRUE, 0); number("top", SendMessageA(c_list, LB_GETTOPINDEX, 0, 0));
        s(CB_SETCURSEL, 5, 0); cst();
        s(CB_SHOWDROPDOWN, FALSE, 0);
        is(59, kinds[k].name);
        end();
    }
    combo(CBS_DROPDOWN, 100);
    fill(CB_ADDSTRING, 8); parts(); out[0] = 0;
    on = 1;
    SetFocus(box); s(WM_CHAR, 'c', 1); cst(); s(CB_SHOWDROPDOWN, TRUE, 0); cst(); s(CB_SHOWDROPDOWN, FALSE, 0); cst();
    s(WM_SETTEXT, 0, (LPARAM)"E4"); cst(); s(CB_SHOWDROPDOWN, TRUE, 0); cst(); put("down"); s(WM_KEYDOWN, VK_DOWN, 1); cst(); s(CB_SHOWDROPDOWN, FALSE, 0); cst();
    s(WM_SETTEXT, 0, (LPARAM)"zz"); put("down"); s(WM_KEYDOWN, VK_DOWN, 1); cst();
    s(WM_SETTEXT, 0, (LPARAM)"d"); s(CB_SHOWDROPDOWN, TRUE, 0); cst(); SendMessageA(c_edit, WM_CHAR, 27, 1); cst();
    s(CB_SHOWDROPDOWN, TRUE, 0); cst(); SendMessageA(c_edit, WM_CHAR, 13, 1); cst();
    r("cur", CB_SETCURSEL, 88, 0); cst(); s(CB_SETCURSEL, (WPARAM)-1, 0); cst(); put("up"); s(WM_KEYDOWN, VK_UP, 1); cst();
    is(59, "text and list");
    end();
    for (int k = 0; k < 3; k++) {
        combo(kinds[k].style, 100);
        r("h", CB_SETITEMHEIGHT, (WPARAM)-1, 30); place("w", box);
        SetWindowPos(box, NULL, 0, 0, 120, 90, SWP_NOMOVE | SWP_NOZORDER); place("w", box); r("h", CB_GETITEMHEIGHT, (WPARAM)-1, 0);
        SetWindowPos(box, NULL, 0, 0, 120, 36, SWP_NOMOVE | SWP_NOZORDER); place("w", box);
        r("h", CB_SETITEMHEIGHT, (WPARAM)-1, 8); place("w", box); r("h", CB_GETITEMHEIGHT, (WPARAM)-1, 0);
        SetWindowPos(box, NULL, 0, 0, 120, 14, SWP_NOMOVE | SWP_NOZORDER); place("w", box); r("h", CB_GETITEMHEIGHT, (WPARAM)-1, 0);
        SetWindowPos(box, NULL, 0, 0, 120, 90, SWP_NOMOVE | SWP_NOZORDER); place("w", box); r("h", CB_GETITEMHEIGHT, (WPARAM)-1, 0);
        SetWindowPos(box, NULL, 0, 0, 130, 90, SWP_NOMOVE | SWP_NOZORDER); place("w", box); r("h", CB_GETITEMHEIGHT, (WPARAM)-1, 0);
        RECT q;
        s(CB_GETDROPPEDCONTROLRECT, 0, (LPARAM)&q); MapWindowPoints(NULL, dad, (POINT *)&q, 2); rects("dropped", &q);
        is(58, "a field height of its own");
        end();
    }
}

static void combo_draws(void)
{
    static const struct { const char *name; DWORD style; } t[] = {
        { "fixed list", CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED }, { "variable list", CBS_DROPDOWNLIST | CBS_OWNERDRAWVARIABLE },
        { "fixed", CBS_DROPDOWN | CBS_OWNERDRAWFIXED }, { "fixed simple", CBS_SIMPLE | CBS_OWNERDRAWFIXED },
        { "fixed list with strings", CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS }, { "sorted", CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_SORT },
    };
    for (int k = 0; k < 6; k++) {
        SetFocus(dad);
        on = 1;
        combo(t[k].style, 100);
        place("w", box); parts(); if (c_edit && c_edit != box) place("edit", c_edit); place("list", c_list);
        r("h", CB_GETITEMHEIGHT, (WPARAM)-1, 0); r("h", CB_GETITEMHEIGHT, 0, 0);
        for (int i = 0; i < 3; i++)
            s(CB_ADDSTRING, 0, k == 4 ? (LPARAM)"one" : i ^ 1);
        UpdateWindow(box);
        on = 2;
        put("| cur"); s(CB_SETCURSEL, 1, 0); put(";"); UpdateWindow(box);
        put("| focus"); SetFocus(box); put(";"); UpdateWindow(box);
        put("| drop"); s(CB_SHOWDROPDOWN, TRUE, 0); put(";"); UpdateWindow(box); UpdateWindow(c_list);
        put("| down"); SendMessageA(GetFocus(), WM_KEYDOWN, VK_DOWN, 1); put(";"); UpdateWindow(box); UpdateWindow(c_list);
        put("| close"); on = 1; s(CB_SHOWDROPDOWN, FALSE, 0); on = 2; put(";"); UpdateWindow(box);
        put("| kill"); SetFocus(dad); put(";"); UpdateWindow(box);
        put("| disable"); EnableWindow(box, FALSE); put(";"); UpdateWindow(box); EnableWindow(box, TRUE);
        put("| delete"); r("", CB_DELETESTRING, 1, 0); put(";"); UpdateWindow(box);
        put("destroy"); DestroyWindow(box);
        is(94, t[k].name);
    }
    on = 0;
}

/* The texts hold places and counts of rows, so the fonts must be as high as
 * SE's. The system disk has another one for the window texts. */
static int font_height(int font)
{
    TEXTMETRICA t;
    HDC dc = GetDC(NULL);
    HGDIOBJ old = SelectObject(dc, GetStockObject(font));
    GetTextMetricsA(dc, &t);
    SelectObject(dc, old);
    ReleaseDC(NULL, dc);
    return t.tmHeight;
}

/* LB_SELITEMRANGEEX selects only from a lower item to a higher one */
static void ranges(void)
{
    static const signed char t[][2] = { { 3, 3 }, { 0, 0 }, { 11, 11 }, { 3, 4 }, { 4, 3 }, { 2, 99 }, { 99, 2 }, { 12, 12 }, { -1, -1 }, { -1, 3 }, { 3, -1 }, { 12, 99 } };
    for (int k = 0; k < 4; k++) {
        HWND h = CreateWindowExA(0, "LISTBOX", "", WS_CHILD | WS_VISIBLE | (k & 1 ? LBS_EXTENDEDSEL : LBS_MULTIPLESEL), 0, 0, 100, 120, dad, NULL,
                                 GetModuleHandleA(NULL), NULL);
        for (int i = 0; i < 12; i++)
            SendMessageA(h, LB_ADDSTRING, 0, (LPARAM)"x");
        for (int i = 0; i < (int)(sizeof t / sizeof *t); i++) {
            char b[16];
            SendMessageA(h, LB_SETSEL, k > 1, -1);
            wsprintfA(b, "%d,%d", t[i][0], t[i][1]);
            number(b, (long)SendMessageA(h, LB_SELITEMRANGEEX, (WPARAM)t[i][0], t[i][1]));
            for (int j = 0; j < 12; j++)
                b[j] = SendMessageA(h, LB_GETSEL, (WPARAM)j, 0) > 0 ? '#' : '.';
            b[12] = 0;
            put(b);
        }
        DestroyWindow(h);
        is(14, k & 1 ? "ranges, extended" : "ranges, multiple");
    }
}

/* A click away from item zero distinguishes the item from the key flags. */
static void track_point(void)
{
    for (int notify = 0; notify <= 1; notify++) {
        make("LISTBOX", 0, notify ? LBS_NOTIFY : 0, 110, 110, 1);
        fill(LB_ADDSTRING, 5);
        tracking = 1;
        s(WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(7, 37));
        s(WM_LBUTTONUP, 0, MAKELPARAM(7, 37));
        tracking = 0;
        r("sel", LB_GETCURSEL, 0, 0);
        r("reset", LB_RESETCONTENT, 0, 0);
        r("empty", LB_RESETCONTENT, 0, 0);
        DestroyWindow(box);
    }
    is(14, "list track point and reset");
}

void test_lists(void)
{
    if (font_height(SYSTEM_FONT) != 16 || font_height(ANSI_VAR_FONT) != 13) {
        note("lists: not checked, other fonts than SE's");
        return;
    }
    WNDCLASSA c = { 0, dad_proc, 0, 0, GetModuleHandleA(NULL), NULL, LoadCursorA(NULL, IDC_ARROW), (HBRUSH)(COLOR_BTNFACE + 1), NULL, "ListsDad" };
    RegisterClassA(&c);
    dad = CreateWindowExA(0, "ListsDad", "lists", WS_POPUP | WS_VISIBLE, 40, 40, 320, 300, NULL, NULL, c.hInstance, NULL);
    SetForegroundWindow(dad);
    SetFocus(dad);
    pump();
    for (int k = 0; k < 5; k++) mice(k);
    for (int k = 0; k < 5; k++) keys(k);
    wants();
    for (int k = 0; k < 5; k++) changes(k);
    letters();
    deletes();
    scrolls();
    columns();
    heights();
    draws();
    looks();
    finds();
    windows();
    combo_windows();
    for (int k = 0; k < 3; k++) combo_mice(k);
    for (int k = 0; k < 3; k++) combo_keys(k);
    for (int k = 0; k < 3; k++) combo_messages(k);
    combo_rest();
    combo_draws();
    ranges();
    track_point();
    DestroyWindow(dad);
    if (bad)
        fail(bad, "list boxes and combo boxes");
}

#ifdef ALONE
#define ALONE_GOES_ON
#include "alone.h"
ALONE_MAIN("LISTTEST", test_lists())
#endif
