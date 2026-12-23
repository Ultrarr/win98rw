/* SPDX-License-Identifier: GPL-2.0-or-later
 * Where the tab control puts its tabs: their rectangles, the rows, the
 * display area and the answers of its messages for each style, with and
 * without pictures, text, a padding, a size and a smallest width.
 * Every case makes a record. GUITEST compares a checksum of the records of
 * a group with the one of Windows 98 SE. TABSIZES.EXE (TABSIZES_MAIN) is
 * only this, for Windows 98 too, where GUITEST does not load, and prints
 * the records:
 *   <case>: =<answer> n<tabs> r<rows> s<selected> f<focus> [<left top right bottom>...] a<display area> u<arrows> v<whether they show> */
#include "guitest.h"
#include <commctrl.h>
#ifdef TABSIZES_MAIN
#define RECORDS_ALONE
#endif
#define RECORDS_CHECK 282
#include "records.h"

static HWND par, ctl;
static HFONT font, font2;
static HIMAGELIST small, big;

#define S(m, w, l) SendMessageA(ctl, m, (WPARAM)(w), (LPARAM)(l))

static void show(void)
{
    RECT r;
    int n = (int)S(TCM_GETITEMCOUNT, 0, 0);
    P4(" n%d r%d s%d f%d", n, S(TCM_GETROWCOUNT, 0, 0), S(TCM_GETCURSEL, 0, 0), S(TCM_GETCURFOCUS, 0, 0));
    for (int i = 0; i < n; i++) {
        SetRect(&r, -1, -1, -1, -1);
        S(TCM_GETITEMRECT, i, &r);
        P4(" [%d %d %d %d]", r.left, r.top, r.right, r.bottom);
    }
    SetRect(&r, 0, 0, 300, 200);
    S(TCM_ADJUSTRECT, FALSE, &r);
    P4(" a%d %d %d %d", r.left, r.top, r.right, r.bottom);
    /* Windows 98 forgets the arrows when fixed buttons are added */
    DWORD odd = TCS_BUTTONS | TCS_FIXEDWIDTH;
    HWND ud = (GetWindowLongA(ctl, GWL_STYLE) & odd) == odd ? NULL : GetWindow(ctl, GW_CHILD);
    if (ud) {
        GetWindowRect(ud, &r);
        MapWindowPoints(NULL, ctl, (POINT *)&r, 2);
        P4(" u%d %d %d %d", r.left, r.top, r.right, r.bottom);
        P1(" v%d", IsWindowVisible(ud));
    }
}
#define T(name, x) do { put(name); P1(": =%d", x); show(); end_rec(); } while (0)

static LRESULT ins(int i, const char *t, int image)
{
    TCITEMA c;
    zero(&c, sizeof c);
    c.mask = (t ? TCIF_TEXT : 0) | (image >= -1 ? TCIF_IMAGE : 0);
    c.pszText = (LPSTR)t;
    c.iImage = image;
    return S(TCM_INSERTITEMA, i, &c);
}
static LRESULT set(int i, const char *t, int image)
{
    TCITEMA c;
    zero(&c, sizeof c);
    c.mask = (t ? TCIF_TEXT : 0) | (image >= -1 ? TCIF_IMAGE : 0);
    c.pszText = (LPSTR)t;
    c.iImage = image;
    return S(TCM_SETITEMA, i, &c);
}
static void make(DWORD style, int w, int h)
{
    ctl = CreateWindowExA(0, WC_TABCONTROLA, "", WS_CHILD | WS_VISIBLE | style, 10, 10, w, h, par, (HMENU)77, GetModuleHandleA(NULL), NULL);
    S(WM_SETFONT, font, 0);
    pump();
}
static void end(void)
{
    DestroyWindow(ctl);
    ctl = NULL;
    pump();
}
static void hits(void)
{
    static const short at[][2] = { { 1, 1 }, { 2, 2 }, { 5, 5 }, { 8, 8 }, { 12, 12 }, { 30, 10 }, { 60, 3 }, { 100, 12 }, { 299, 5 }, { 50, 60 }, { -5, 5 } };
    put("hits:");
    for (int i = 0; i < (int)(sizeof at / sizeof *at); i++) {
        TCHITTESTINFO t = { { at[i][0], at[i][1] }, 0x55 };
        int r = (int)S(TCM_HITTEST, 0, &t);
        P2(" %d/%x", r, t.flags);
    }
    end_rec();
    if (!(GetWindowLongA(ctl, GWL_STYLE) & (TCS_SCROLLOPPOSITE | TCS_VERTICAL)))
        return;
    /* and along two lines across the window and two down it */
    for (int k = 0; k < 4; k++) {
        int last = -99;
        P1("scan %d:", k);
        for (int i = 0; i < 300; i++) {
            TCHITTESTINFO t = { { i, k ? 188 : 10 }, 0x55 };
            if (k & 1) {
                t.pt.x = k == 1 ? 10 : 288;
                t.pt.y = i;
            }
            int r = (int)S(TCM_HITTEST, 0, &t) * 16 + (int)t.flags;
            if (r != last) {
                P2(" %d=%x", i, r);
                last = r;
            }
        }
        end_rec();
    }
}

/* one style from the first tab to the last message */
static void style(const char *what, DWORD st)
{
    RECT r;
    make(st, 300, 200);
    put(what);
    P1(" style %x", GetWindowLongA(ctl, GWL_STYLE));
    end_rec();
    T("empty", 0);
    T("one", ins(0, "one", -2));
    T("longer", ins(1, "a longer text", 0));
    T("no text", ins(2, NULL, 1));
    T("three", ins(3, "xyz", -1));
    SetRect(&r, 0, 0, 300, 200);
    S(TCM_ADJUSTRECT, TRUE, &r);
    P4("larger: %d %d %d %d", r.left, r.top, r.right, r.bottom);
    end_rec();
    hits();
    T("pictures", S(TCM_SETIMAGELIST, 0, small) != 0);
    T("big pictures", S(TCM_SETIMAGELIST, 0, big) == (LRESULT)small);
    T("no pictures", S(TCM_SETIMAGELIST, 0, 0) == (LRESULT)big);
    S(TCM_SETIMAGELIST, 0, small);
    T("padding", S(TCM_SETPADDING, 0, MAKELPARAM(12, 7)));
    T("text after padding", set(0, "new", -2));
    T("size as it is", S(TCM_SETITEMSIZE, 0, MAKELPARAM(96, 0)));
    T("size", S(TCM_SETITEMSIZE, 0, MAKELPARAM(50, 30)));
    T("same size", S(TCM_SETITEMSIZE, 0, MAKELPARAM(50, 30)));
    T("padding back", S(TCM_SETPADDING, 0, MAKELPARAM(6, 3)));
    T("same size again", S(TCM_SETITEMSIZE, 0, MAKELPARAM(50, 30)));
    T("small size", S(TCM_SETITEMSIZE, 0, MAKELPARAM(10, 5)));
    T("size 0 1", S(TCM_SETITEMSIZE, 0, MAKELPARAM(0, 1)));
    T("size 0 0", S(TCM_SETITEMSIZE, 0, MAKELPARAM(0, 0)));
    T("size again", S(TCM_SETITEMSIZE, 0, MAKELPARAM(60, 0)));
    T("least 0", S(TCM_SETMINTABWIDTH, 0, 0));
    T("least 40", S(TCM_SETMINTABWIDTH, 0, 40));
    T("then a size", S(TCM_SETITEMSIZE, 0, MAKELPARAM(61, 0)));
    T("least 90", S(TCM_SETMINTABWIDTH, 0, 90));
    T("least -3", S(TCM_SETMINTABWIDTH, 0, -3));
    T("least -1", S(TCM_SETMINTABWIDTH, 0, -1));
    /* turned text is measured a little differently, ampersands included */
    int flat = !(st & TCS_VERTICAL);
    if (flat)
        T("other font", S(WM_SETFONT, font2, 0));
    T("font back", S(WM_SETFONT, font, 0));
    T("picture gone", set(1, NULL, -1));
    T("text gone", set(0, "", -2));
    T("ampersand", set(1, flat ? "a l&onger text" : "a longer text", -2));
    T("select 3", S(TCM_SETCURSEL, 3, 0));
    T("no list", S(TCM_SETIMAGELIST, 0, 0) == (LRESULT)small);
    T("fifth", ins(4, "the fifth one", -2));
    T("sixth", ins(5, "six", -2));
    T("seventh", ins(6, "number seven", -2));
    T("eighth", ins(0, "eight", -2));
    T("select 7", S(TCM_SETCURSEL, 7, 0));
    T("select 0", S(TCM_SETCURSEL, 0, 0));
    T("select 4", S(TCM_SETCURSEL, 4, 0));
    hits();
    T("wider", SetWindowPos(ctl, NULL, 0, 0, 390, 200, SWP_NOZORDER | SWP_NOMOVE));
    T("narrow", SetWindowPos(ctl, NULL, 0, 0, 120, 200, SWP_NOZORDER | SWP_NOMOVE));
    T("select 6", S(TCM_SETCURSEL, 6, 0));
    T("back", SetWindowPos(ctl, NULL, 0, 0, 300, 200, SWP_NOZORDER | SWP_NOMOVE));
    T("delete", S(TCM_DELETEITEM, 1, 0));
    T("delete selected", S(TCM_DELETEITEM, 5, 0));
    T("delete all", S(TCM_DELETEALLITEMS, 0, 0));
    end();
}

/* what Wine's test asks: the padding and the least width with every size */
static void sizes(const char *what, DWORD st, const char *text, int least)
{
    char t[60];
    TCITEMA c;
    make(st, 300, 200);
    zero(&c, sizeof c);
    c.mask = TCIF_IMAGE | (text ? TCIF_TEXT : 0);
    c.pszText = (LPSTR)text;
    for (int i = 0; i < 3; i++)
        c.iImage = i, S(TCM_INSERTITEMA, i, &c);
    S(TCM_SETMINTABWIDTH, 0, least);
    wsprintfA(t, "%s, least %d", what, least);
    put(t);
    for (int i = 0; i < 9; i++) {
        RECT r;
        static const short z[][2] = { { 50, 20 }, { 0, 1 }, { 50, 30 }, { 20, 20 }, { 0, 1 } };
        S(TCM_SETIMAGELIST, 0, 0);
        S(TCM_SETPADDING, 0, MAKELPARAM(i, i));
        for (int k = 0; k < 5; k++) {
            if (k == 2)
                S(TCM_SETIMAGELIST, 0, big);
            S(TCM_SETITEMSIZE, 0, MAKELPARAM(z[k][0], z[k][1]));
            S(TCM_GETITEMRECT, 1, &r);
            P2(" %d*%d", r.right - r.left, r.bottom - r.top);
        }
        put(";");
    }
    end_rec();
    end();
}

/* which tabs share a row */
static DWORD seed;
static int rnd(int n)
{
    seed = seed * 1103515245 + 12345;
    return (int)((seed >> 16) % (DWORD)n);
}
static void balance(DWORD st, int cases)
{
    for (int c = 0; c < cases; c++) {
        int w = 100 + rnd(290), n = 2 + rnd(10), most = 2 + rnd(14), row = -1;
        make(st, w, 60);
        S(TCM_SETMINTABWIDTH, 0, 0);
        P1("%d:", w);
        for (int i = 0; i < n; i++) {
            char t[20];
            int k = 1 + rnd(most);
            for (int j = 0; j < k; j++)
                t[j] = 'm';
            t[k] = 0;
            ins(i, t, -2);
            P1(" %d", k * 8 + 12);
        }
        P1(" r%d", S(TCM_GETROWCOUNT, 0, 0));
        for (int i = 0; i < n; i++) {
            RECT r;
            S(TCM_GETITEMRECT, i, &r);
            P4(r.top == row ? " %d-%d" : " / %d-%d", r.left, r.right, 0, 0);
            row = r.top;
        }
        end_rec();
        end();
    }
}

/* where the arrows, the scrolling and a new row begin */
static void borders(void)
{
    static const DWORD st[] = { 0, TCS_BUTTONS, TCS_MULTILINE, TCS_MULTILINE | TCS_BUTTONS };
    for (int k = 0; k < 4; k++) {
        make(st[k] | TCS_FIXEDWIDTH, 300, 60);
        ins(0, "a", -2);
        ins(1, "b", -2);
        for (int w = 144; w < 153; w++) {
            S(TCM_SETITEMSIZE, 0, MAKELPARAM(w, 20));
            P1("%d:", w);
            show();
            end_rec();
        }
        for (int i = 2; i < 6; i++)
            ins(i, "c", -2);
        for (int w = 82; w < 91 && k < 2; w++) {
            S(TCM_SETCURSEL, 0, 0);
            S(TCM_SETITEMSIZE, 0, MAKELPARAM(w, 20));
            S(TCM_SETCURSEL, 2, 0);
            P1("%d:", w);
            show();
            end_rec();
        }
        end();
    }
}

/* which message takes a new padding into account */
static void later(DWORD st)
{
    P1("later, style %x", st);
    end_rec();
    for (int k = 0; k < 12; k++) {
        make(st, 200, 100);
        ins(0, "a longer text", 0);
        ins(1, "b", 1);
        ins(2, "a longer text", 2);
        S(TCM_SETPADDING, 0, MAKELPARAM(11, 8));
        P1("%d", k);
        switch (k) {
        case 0: T("nothing", 0); break;
        case 1: T("select", S(TCM_SETCURSEL, 1, 0)); break;
        case 2: T("size", SetWindowPos(ctl, NULL, 0, 0, 190, 100, SWP_NOZORDER | SWP_NOMOVE)); break;
        case 3: T("insert", ins(3, "c", -2)); break;
        case 4: T("list", S(TCM_SETIMAGELIST, 0, big)); break;
        case 5: T("font", S(WM_SETFONT, font, 0)); break;
        case 6: T("delete", S(TCM_DELETEITEM, 1, 0)); break;
        case 7: T("least", S(TCM_SETMINTABWIDTH, 0, 20)); break;
        case 8: T("image", set(1, NULL, 2)); break;
        case 9: T("text", set(1, "bb", -2)); break;
        case 10: T("scrolled", S(TCM_SETCURSEL, 2, 0)); break;
        case 11: T("focus", S(TCM_SETCURFOCUS, 1, 0)); break;
        }
        end();
    }
}

static void heights(DWORD st)
{
    P1("heights, style %x", st);
    end_rec();
    for (int k = 0; k < 24; k++) {
        make(st, 150, 100);
        S(TCM_SETPADDING, 0, MAKELPARAM(6, k & 7));
        if (k >= 8)
            S(TCM_SETIMAGELIST, 0, k >= 16 ? small : big);
        ins(0, "a longer text", 0);
        ins(1, "a longer text", 0);
        P1("%d", k);
        T("", 0);
        end();
    }
    for (int k = 0; k < 12; k++) {
        make(st, 150, 100);
        S(WM_SETFONT, k & 1 ? font2 : font, 0);
        if (k < 10)
            S(TCM_SETITEMSIZE, 0, MAKELPARAM(90, k / 2 * 8 + 2));
        if (k >= 10)
            S(TCM_SETIMAGELIST, 0, big);
        ins(0, "a longer text", 0);
        ins(1, "a longer text", 0);
        P1("%d", k);
        T("set", 0);
        end();
    }
    /* a width smaller than a picture */
    make(st | TCS_FIXEDWIDTH, 150, 100);
    ins(0, "a", 0);
    ins(1, "b", -2);
    T("small", S(TCM_SETITEMSIZE, 0, MAKELPARAM(10, 9)));
    T("list", S(TCM_SETIMAGELIST, 0, big));
    T("small again", S(TCM_SETITEMSIZE, 0, MAKELPARAM(10, 9)));
    T("smaller list", S(TCM_SETIMAGELIST, 0, small) != 0);
    T("smaller again", S(TCM_SETITEMSIZE, 0, MAKELPARAM(10, 9)));
    T("no list", S(TCM_SETIMAGELIST, 0, 0) != 0);
    T("smaller still", S(TCM_SETITEMSIZE, 0, MAKELPARAM(9, 9)));
    end();
}

static void scrolling(DWORD st)
{
    HWND ud;
    P1("scrolling, style %x", st);
    end_rec();
    make(st, 200, 100);
    for (int i = 0; i < 6; i++)
        ins(i, i & 1 ? "a longer text" : "b", -2);
    T("last", S(TCM_SETCURSEL, 5, 0));
    T("insert first", ins(0, "c", -2));
    T("insert in the middle", ins(4, "c", -2));
    T("delete first", S(TCM_DELETEITEM, 0, 0));
    T("select 4", S(TCM_SETCURSEL, 4, 0));
    T("select 3", S(TCM_SETCURSEL, 3, 0));
    T("select 2", S(TCM_SETCURSEL, 2, 0));
    T("select 6", S(TCM_SETCURSEL, 6, 0));
    T("focus 1", S(TCM_SETCURFOCUS, 1, 0));
    T("focus 5", S(TCM_SETCURFOCUS, 5, 0));
    T("insert at the start", ins(5, "s", -2));
    T("delete the start", S(TCM_DELETEITEM, 5, 0));
    T("shorter", set(5, "s", -2));
    T("select none", S(TCM_SETCURSEL, -1, 0));
    T("wide", SetWindowPos(ctl, NULL, 0, 0, 390, 100, SWP_NOZORDER | SWP_NOMOVE));
    T("size", S(TCM_SETITEMSIZE, 0, MAKELPARAM(30, 0)));
    T("least", S(TCM_SETMINTABWIDTH, 0, 10));
    T("size 2", S(TCM_SETITEMSIZE, 0, MAKELPARAM(31, 0)));
    T("shorter 2", set(1, "s", -2));
    T("shorter 3", set(3, "s", -2));
    T("select 0", S(TCM_SETCURSEL, 0, 0));
    T("longer", set(1, "a text that is so long that it does not fit", -2));
    T("select 1", S(TCM_SETCURSEL, 1, 0));
    T("select 7", S(TCM_SETCURSEL, 7, 0));
    T("select 1 again", S(TCM_SETCURSEL, 1, 0));
    T("narrow", SetWindowPos(ctl, NULL, 0, 0, 200, 100, SWP_NOZORDER | SWP_NOMOVE));
    T("select 0 again", S(TCM_SETCURSEL, 0, 0));
    ud = GetWindow(ctl, GW_CHILD);
    if (ud) {
        char t[40];
        RECT r;
        GetClassNameA(ud, t, sizeof t);
        put(t);
        P2(" style %x id %d", GetWindowLongA(ud, GWL_STYLE), GetWindowLongA(ud, GWL_ID));
        P2(" range %x pos %x", SendMessageA(ud, UDM_GETRANGE, 0, 0), SendMessageA(ud, UDM_GETPOS, 0, 0));
        P1(" buddy %d", SendMessageA(ud, UDM_GETBUDDY, 0, 0) != 0);
        end_rec();
        GetClientRect(ud, &r);
        for (int k = 0; k < 11; k++) {
            int x = k < 8 ? r.right - 4 : 4;
            SendMessageA(ud, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x, r.bottom / 2));
            SendMessageA(ud, WM_LBUTTONUP, 0, MAKELPARAM(x, r.bottom / 2));
            T(k < 8 ? "right" : "left", 0);
            P2("range %x pos %x", SendMessageA(ud, UDM_GETRANGE, 0, 0), SendMessageA(ud, UDM_GETPOS, 0, 0));
            end_rec();
        }
        T("select in sight", S(TCM_SETCURSEL, 6, 0));
        T("scroll to 3", S(WM_HSCROLL, MAKEWPARAM(SB_THUMBPOSITION, 3), ud));
        T("scroll to 30", S(WM_HSCROLL, MAKEWPARAM(SB_THUMBPOSITION, 30), ud));
        T("scroll to 1 without the window", S(WM_HSCROLL, MAKEWPARAM(SB_THUMBPOSITION, 1), 0));
        T("track to 2", S(WM_HSCROLL, MAKEWPARAM(SB_THUMBTRACK, 2), ud));
        T("end", S(WM_HSCROLL, MAKEWPARAM(SB_ENDSCROLL, 0), ud));
        T("line", S(WM_HSCROLL, MAKEWPARAM(SB_LINERIGHT, 0), ud));
    }
    end();
}

/* the parts of a tab: runs of the same answer along two lines */
static void parts(const char *what, DWORD st, const char *text, int image, HIMAGELIST il)
{
    RECT r;
    make(st, 200, 150);
    S(TCM_SETIMAGELIST, 0, il);
    ins(0, text, image);
    ins(1, text, image);
    S(TCM_SETITEMSIZE, 0, MAKELPARAM(90, 30));
    put(what);
    P1(" %x", st);
    end_rec();
    for (int i = 0; i < 2; i++) {
        S(TCM_GETITEMRECT, i, &r);
        for (int way = 0; way < 3; way++) {
            int last = -99, x = way == 0 ? r.left - 2 : way == 1 ? (r.left + r.right) / 2 : r.left + 14;
            int y = way ? r.top - 2 : (r.top + r.bottom) / 2;
            P2("%d way %d:", i, way);
            for (; way ? y < r.bottom + 2 : x < r.right + 2; way ? y++ : x++) {
                TCHITTESTINFO t = { { x, y }, 0 };
                int a = (int)S(TCM_HITTEST, 0, &t) * 16 + (int)t.flags;
                if (a != last) {
                    P2(" %d=%x", way ? y - r.top : x - r.left, a & 0xFFF);
                    last = a;
                }
            }
            end_rec();
        }
    }
    end();
}

/* what tabs put in and taken away do to the selection and the focus */
static void moves(DWORD st, int sel, int focus)
{
    for (int i = 0; i < 6; i++)
        for (int k = 0; k < 2; k++) {
            make(st, 300, 100);
            for (int j = 0; j < 6; j++)
                ins(j, "t", -2);
            S(TCM_SETCURSEL, sel, 0);
            if (focus >= 0)
                S(TCM_SETCURFOCUS, focus, 0);
            if (focus == -8 || focus == -7)
                SetFocus(ctl);          /* the control itself */
            if (focus == -7)
                SetFocus(par);
            P4("%x sel %d focus %d at %d:", st, S(TCM_GETCURSEL, 0, 0), S(TCM_GETCURFOCUS, 0, 0), i);
            if (k)
                S(TCM_DELETEITEM, i, 0);
            else
                ins(i, "u", -2);
            P2(k ? " gone %d %d" : " new %d %d", S(TCM_GETCURSEL, 0, 0), S(TCM_GETCURFOCUS, 0, 0));
            S(TCM_SETCURSEL, -1, 0);
            P2(" none %d %d", S(TCM_GETCURSEL, 0, 0), S(TCM_GETCURFOCUS, 0, 0));
            S(TCM_SETCURSEL, 1, 0);
            P2(" 1 %d %d", S(TCM_GETCURSEL, 0, 0), S(TCM_GETCURFOCUS, 0, 0));
            end_rec();
            end();
        }
}

void test_tabsizes(void)
{
    static const struct { const char *name; DWORD st; } k[] = {
        { "tabs", 0 }, { "fixed", TCS_FIXEDWIDTH }, { "bottom", TCS_BOTTOM }, { "bottom, fixed", TCS_BOTTOM | TCS_FIXEDWIDTH },
        { "own drawing", TCS_OWNERDRAWFIXED }, { "icon left", TCS_FIXEDWIDTH | TCS_FORCEICONLEFT }, { "label left", TCS_FIXEDWIDTH | TCS_FORCELABELLEFT }, { NULL, 0 },
        { "buttons", TCS_BUTTONS }, { "flat buttons", TCS_BUTTONS | TCS_FLATBUTTONS }, { "fixed buttons", TCS_BUTTONS | TCS_FIXEDWIDTH },
        { "bottom buttons", TCS_BUTTONS | TCS_BOTTOM }, { NULL, 0 },
        { "rows", TCS_MULTILINE }, { "ragged rows", TCS_MULTILINE | TCS_RAGGEDRIGHT }, { "fixed rows", TCS_MULTILINE | TCS_FIXEDWIDTH },
        { "bottom rows", TCS_MULTILINE | TCS_BOTTOM }, { "opposite", TCS_MULTILINE | TCS_SCROLLOPPOSITE }, { NULL, 0 },
        { "button rows", TCS_MULTILINE | TCS_BUTTONS }, { "flat button rows", TCS_MULTILINE | TCS_BUTTONS | TCS_FLATBUTTONS },
        { "fixed button rows", TCS_MULTILINE | TCS_BUTTONS | TCS_FIXEDWIDTH }, { "ragged button rows", TCS_MULTILINE | TCS_BUTTONS | TCS_RAGGEDRIGHT }, { NULL, 0 },
        { "left", TCS_VERTICAL }, { "right", TCS_VERTICAL | TCS_RIGHT }, { "left fixed", TCS_VERTICAL | TCS_FIXEDWIDTH },
        { "left buttons", TCS_VERTICAL | TCS_BUTTONS }, { NULL, 0 },
    };
    static const char *const names[] = { "one row", "one row of buttons", "rows", "rows of buttons", "at the side" };
    static const DWORD sums[] = { 0xDE7B5D7E, 0xB17C2FC4, 0x59CFFD3C, 0x512626AC, 0xA729A926 };
    static const int least[] = { -1, -3, 0, 24, 54, 94 };
    INITCOMMONCONTROLSEX ic = { sizeof ic, 0xFFF };
    BOOL (WINAPI *init)(const INITCOMMONCONTROLSEX *);
    *(FARPROC *)&init = GetProcAddress(LoadLibraryA("COMCTL32.DLL"), "InitCommonControlsEx");
    init(&ic);
    HIMAGELIST (WINAPI *make_list)(int, int, UINT, int, int);
    HMODULE cc = GetModuleHandleA("COMCTL32.DLL");
    *(FARPROC *)&make_list = GetProcAddress(cc, "ImageList_Create");
    small = make_list(16, 16, ILC_COLOR, 3, 4);
    big = make_list(21, 21, ILC_COLOR, 3, 4);
    WNDCLASSA wc = { 0, DefWindowProcA, 0, 0, GetModuleHandleA(NULL), NULL, LoadCursorA(NULL, (LPCSTR)IDC_ARROW), GetSysColorBrush(COLOR_WINDOW), NULL, "TABSPARENT" };
    RegisterClassA(&wc);
    par = CreateWindowExA(WS_EX_TOPMOST, "TABSPARENT", "tabs", WS_POPUP | WS_VISIBLE, 40, 40, 420, 380, NULL, NULL, wc.hInstance, NULL);
    SetCursorPos(630, 470);
    /* the same sizes on Windows and in win98rw, also when they are turned */
    font = CreateFontA(16, 8, 0, 0, 400, 0, 0, 0, ANSI_CHARSET, 0, 0, NONANTIALIASED_QUALITY, FIXED_PITCH | FF_MODERN, "Courier New");
    font2 = CreateFontA(16, 16, 0, 0, 400, 0, 0, 0, ANSI_CHARSET, 0, 0, NONANTIALIASED_QUALITY, FIXED_PITCH | FF_MODERN, "Courier New");
    for (int i = 0; i < 2; i++) {
        TEXTMETRICA tm;
        HDC dc = GetDC(par);
        HGDIOBJ old = SelectObject(dc, i ? font2 : font);
        GetTextMetricsA(dc, &tm);
        SelectObject(dc, old);
        ReleaseDC(par, dc);
        P2("font %d*%d", tm.tmAveCharWidth, tm.tmHeight);
        end_rec();
    }
    group("fonts", 0x6ED2AA08);
    int g = 0;
    for (int i = 0; i < (int)(sizeof k / sizeof *k); i++)
        if (k[i].name)
            style(k[i].name, k[i].st);
        else
            group(names[g], sums[g]), g++;
    for (int i = 0; i < (int)(sizeof least / sizeof *least); i++) {
        sizes("text", 0, "Tab 1", least[i]);
        sizes("no text", 0, NULL, least[i]);
        sizes("fixed", TCS_FIXEDWIDTH, "Tab 1", least[i]);
        sizes("buttons", TCS_BUTTONS, "Tab 1", least[i]);
    }
    group("sizes", 0x0263444F);
    seed = 1;
    balance(TCS_MULTILINE, 160);
    balance(TCS_MULTILINE | TCS_BUTTONS, 60);
    balance(TCS_MULTILINE | TCS_BUTTONS | TCS_FLATBUTTONS, 20);
    group("balance", 0x39F9DBE3);
    borders();
    group("borders", 0x87CBB8D4);
    later(0);
    later(TCS_FIXEDWIDTH);
    later(TCS_MULTILINE);
    later(TCS_BUTTONS);
    group("later", 0xA5DC258E);
    heights(0);
    heights(TCS_BUTTONS);
    heights(TCS_BOTTOM);
    heights(TCS_BUTTONS | TCS_BOTTOM);
    group("heights", 0x9A1FFC70);
    scrolling(0);
    scrolling(TCS_BUTTONS);
    scrolling(TCS_BOTTOM);
    group("scrolling", 0x94A95287);
    moves(0, 3, 3);
    moves(TCS_BUTTONS, 3, 3);
    moves(TCS_BUTTONS, 3, 1);
    moves(TCS_BUTTONS, 1, 3);
    moves(TCS_BUTTONS, -1, 3);
    moves(TCS_BUTTONS, 3, -9);
    moves(TCS_BUTTONS, -1, -9);
    moves(TCS_BUTTONS, 3, -8);
    moves(TCS_BUTTONS, 3, -7);
    moves(TCS_BUTTONS, -1, -7);
    moves(TCS_BUTTONS, 3, 7);
    moves(0, -1, -9);
    moves(0, 3, -8);
    moves(0, 3, -7);
    moves(0, -1, -7);
    group("moves", 0x5039E923);
    style("opposite bottom", TCS_MULTILINE | TCS_SCROLLOPPOSITE | TCS_BOTTOM);
    style("opposite left", TCS_VERTICAL | TCS_SCROLLOPPOSITE);
    style("opposite right", TCS_VERTICAL | TCS_SCROLLOPPOSITE | TCS_RIGHT);
    style("opposite buttons", TCS_MULTILINE | TCS_SCROLLOPPOSITE | TCS_BUTTONS);
    style("bottom button rows", TCS_MULTILINE | TCS_BUTTONS | TCS_BOTTOM);
    style("opposite in one row", TCS_SCROLLOPPOSITE);
    style("right buttons", TCS_VERTICAL | TCS_RIGHT | TCS_BUTTONS);
    group("opposite", 0x05E89995);
    static const DWORD ps[] = { 0, TCS_FIXEDWIDTH, TCS_BUTTONS, TCS_FIXEDWIDTH | TCS_FORCEICONLEFT, TCS_FIXEDWIDTH | TCS_FORCELABELLEFT,
        TCS_BOTTOM, TCS_VERTICAL, TCS_VERTICAL | TCS_RIGHT, TCS_VERTICAL | TCS_BUTTONS, TCS_OWNERDRAWFIXED,
        TCS_BOTTOM | TCS_BUTTONS };
    for (int i = 0; i < (int)(sizeof ps / sizeof *ps); i++) {
        parts("text", ps[i], "text", -2, 0);
        parts("picture", ps[i], NULL, 0, small);
        parts("both", ps[i], "text", 0, small);
        parts("neither", ps[i], NULL, -1, small);
        parts("long", ps[i], "a longer text", -2, small);
        parts("long and picture", ps[i], "a longer text", 0, small);
    }
    group("parts", 0xA41232BA);
    DestroyWindow(par);
    HIMAGELIST (WINAPI *drop)(HIMAGELIST);
    *(FARPROC *)&drop = GetProcAddress(cc, "ImageList_Destroy");
    drop(small);
    drop(big);
}

#ifdef TABSIZES_MAIN
RECORDS_MAIN("TABSIZES", test_tabsizes)
#endif
