/* SPDX-License-Identifier: GPL-2.0-or-later
 * COMCTL32's list view: what the messages return, what the notifications
 * say, where the parts of an item are, which pixels are drawn. Every case
 * makes a record. GUITEST compares a checksum of the records of a group
 * with the one of Windows 98 SE. LVTEST.EXE (LISTVIEW_MAIN) is only this, for
 * Windows 98 too, where GUITEST does not load, and prints the records. */
#include "guitest.h"
#include <commctrl.h>
#ifdef LISTVIEW_MAIN
#define RECORDS_ALONE
#endif
#define RECORDS_CHECK 266
#include "records.h"

/* GUITEST does not import COMCTL32 */
static HIMAGELIST (WINAPI *il_create)(int, int, UINT, int, int);
static BOOL (WINAPI *il_destroy)(HIMAGELIST);
static int (WINAPI *il_count)(HIMAGELIST);
static int (WINAPI *il_add)(HIMAGELIST, HBITMAP, HBITMAP);
static BOOL (WINAPI *il_size)(HIMAGELIST, int *, int *);

static HWND par, lv;
static int logging, drawing, asking;    /* these go into the record: notifications, the ones of drawing, questions for an item */
static UINT refuse;                     /* this notification is answered TRUE */
static LRESULT cd_answer, cd_sub;       /* NM_CUSTOMDRAW: to the control's stage, to an item's */
static HIMAGELIST growing;              /* NM_CUSTOMDRAW for item 2 adds pictures to it */
static const char *edit_text;           /* put into the edit box at LVN_BEGINLABELEDIT */

#define L(m, w, l) SendMessageA(lv, m, (WPARAM)(w), (LPARAM)(l))
#define N(a) ((int)(sizeof a / sizeof *a))

static void put_rc(const RECT *r) { P4("(%d,%d,%d,%d)", r->left, r->top, r->right, r->bottom); }

static void put_lvitem(const LVITEMA *t)
{
    P4("{%x %d.%d s%x", t->mask, t->iItem, t->iSubItem, t->mask & LVIF_STATE ? t->state : 0);
    P2("/%x p%d", t->mask & LVIF_STATE ? t->stateMask : 0, t->mask & LVIF_PARAM ? t->lParam : 0);
    if (t->mask & LVIF_TEXT) P1(" n%d", t->cchTextMax);
    put("}");
}

static LRESULT CALLBACK par_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    NMHDR *n = (NMHDR *)lp;
    if (m == WM_NOTIFY && (n->idFrom == 77 || (lv && n->hwndFrom == (HWND)L(LVM_GETHEADER, 0, 0)))) {
        int code = -(int)n->code;
        NMLISTVIEW *l = (NMLISTVIEW *)lp;
        if (n->code == LVN_GETDISPINFOA) {
            NMLVDISPINFOA *d = (NMLVDISPINFOA *)lp;
            if (asking) {
                put(" <disp ");
                put_lvitem(&d->item);
                P1(" p%d>", d->item.lParam);
            }
            if (d->item.mask & LVIF_TEXT) {
                char t[20];
                wsprintfA(t, "call%d.%d", d->item.iItem, d->item.iSubItem);
                lstrcpynA(d->item.pszText, t, d->item.cchTextMax);
            }
            if (d->item.mask & LVIF_IMAGE) d->item.iImage = 1;
            if (d->item.mask & LVIF_STATE) d->item.state = LVIS_CUT & d->item.stateMask;
            if (d->item.mask & LVIF_INDENT) d->item.iIndent = 1;
            return 0;
        }
        if (n->code == NM_CUSTOMDRAW) {
            NMLVCUSTOMDRAW *c = (NMLVCUSTOMDRAW *)lp;
            if (n->hwndFrom != lv)
                return 0;
            if (drawing) {
                P2(" <draw %x st%x", c->nmcd.dwDrawStage, c->nmcd.uItemState);
                if (c->nmcd.dwDrawStage & CDDS_ITEM)
                    P2(" %d p%d", c->nmcd.dwItemSpec, c->nmcd.lItemlParam);
                if (c->nmcd.dwDrawStage & CDDS_SUBITEM)
                    P4(".%d %d-%d", c->iSubItem, c->nmcd.rc.left, c->nmcd.rc.right, 0);
                put(">");
            }
            if (growing && c->nmcd.dwDrawStage == CDDS_ITEMPREPAINT && c->nmcd.dwItemSpec == 2) {
                HIMAGELIST l = growing;
                growing = NULL;
                HBITMAP b = CreateBitmap(16 * 9, 16, 1, 1, NULL);
                il_add(l, b, b);
                DeleteObject(b);
            }
            return c->nmcd.dwDrawStage & CDDS_ITEM ? cd_sub : cd_answer;
        }
        if (logging && n->hwndFrom != lv) {
            NMHEADERA *hd = (NMHEADERA *)lp;
            P4(" <hdr %d i%d b%d", code, hd->iItem, hd->iButton, 0);
            if (hd->pitem && code != 315 && code != 316)
                P2(" m%x w%d", hd->pitem->mask, hd->pitem->mask & HDI_WIDTH ? hd->pitem->cxy : 0);
            put(">");
        } else if (logging && n->code != LVN_ODCACHEHINT) {     /* a hint: how often is the control's affair */
            P1(" <%d", code);
            switch (n->code) {
            /* only what the notification documents: Windows leaves the rest as it was on its stack */
            case LVN_ITEMCHANGING: case LVN_ITEMCHANGED:
                P4(" %d.%d %x>%x", l->iItem, l->iSubItem, l->uOldState, l->uNewState);
                P2(" c%x p%d", l->uChanged, l->lParam);
                break;
            case LVN_INSERTITEM: case LVN_DELETEALLITEMS: case LVN_ITEMACTIVATE:
                P1(" %d", l->iItem);
                break;
            case LVN_DELETEITEM:
                P2(" %d p%d", l->iItem, l->lParam);
                break;
            case LVN_COLUMNCLICK:
                P2(" %d.%d", l->iItem, l->iSubItem);
                break;
            case LVN_BEGINDRAG: case LVN_BEGINRDRAG: case NM_CLICK: case NM_DBLCLK: case NM_RCLICK: case NM_RDBLCLK:
                P4(" %d.%d at %d,%d", l->iItem, l->iSubItem, l->ptAction.x, l->ptAction.y);
                break;
            case LVN_HOTTRACK:
                P4(" %d.%d at %d,%d", l->iItem, l->iSubItem, l->ptAction.x, l->ptAction.y);
                break;
            case LVN_ODSTATECHANGED: {
                NMLVODSTATECHANGE *o = (NMLVODSTATECHANGE *)lp;
                P4(" %d-%d %x>%x", o->iFrom, o->iTo, o->uOldState, o->uNewState);
                break;
            }
            case LVN_ODFINDITEMA: {
                NMLVFINDITEMA *f = (NMLVFINDITEMA *)lp;
                P2(" from %d flags %x", f->iStart, f->lvfi.flags);
                put(">");
                return f->iStart == 3 ? 5 : -1;
            }
            case LVN_KEYDOWN:
                P2(" vk%x f%x", ((NMLVKEYDOWN *)lp)->wVKey, ((NMLVKEYDOWN *)lp)->flags);
                break;
            case LVN_BEGINLABELEDITA: case LVN_ENDLABELEDITA:
                P2(" %d p%d ", ((NMLVDISPINFOA *)lp)->item.iItem, ((NMLVDISPINFOA *)lp)->item.lParam);
                if (n->code == LVN_ENDLABELEDITA)
                    put(((NMLVDISPINFOA *)lp)->item.pszText ? ((NMLVDISPINFOA *)lp)->item.pszText : "no text");
                break;
            }
            put(">");
        }
        if (n->code == LVN_BEGINLABELEDITA && edit_text)
            SetWindowTextA((HWND)L(LVM_GETEDITCONTROL, 0, 0), edit_text);
        return n->code == refuse || (n->code == LVN_ENDLABELEDITA && !refuse);
    }
    if (m == WM_CONTEXTMENU && logging && (nrec < 7 || lstrcmpA(rec + nrec - 7, " <menu>")))
        put(" <menu>");         /* Windows asks for one twice after some clicks */
    if (m == WM_MEASUREITEM && logging)
        P1(" <measure %d>", ((MEASUREITEMSTRUCT *)lp)->itemHeight);
    if (m == WM_DRAWITEM && drawing) {
        DRAWITEMSTRUCT *d = (DRAWITEMSTRUCT *)lp;
        P4(" <drawitem %d type%d a%x s%x", d->itemID, d->CtlType, d->itemAction, d->itemState);
        P1(" p%d", d->itemData);
        put_rc(&d->rcItem);
        put(">");
    }
    return DefWindowProcA(h, m, wp, lp);
}

static HIMAGELIST pic[4];               /* 32x32, 16x16, 12x21, 10x10 */
static HIMAGELIST pictures(int cx, int cy, int n)
{
    HIMAGELIST l = il_create(cx, cy, ILC_COLOR24 | ILC_MASK, n, 1);
    static const COLORREF c[4] = { RGB(255, 0, 0), RGB(0, 255, 0), RGB(0, 0, 255), RGB(255, 255, 0) };
    HDC sc = GetDC(NULL), dc = CreateCompatibleDC(sc);
    for (int i = 0; i < n; i++) {
        HBITMAP b = CreateCompatibleBitmap(sc, cx, cy), m = CreateBitmap(cx, cy, 1, 1, NULL);
        HGDIOBJ o = SelectObject(dc, b);
        RECT r = { 0, 0, cx, cy };
        HBRUSH br = CreateSolidBrush(c[i % 4]);
        FillRect(dc, &r, br);
        DeleteObject(br);
        SelectObject(dc, m);
        PatBlt(dc, 0, 0, cx, cy, BLACKNESS);
        SelectObject(dc, o);
        il_add(l, b, m);
        DeleteObject(m);
        DeleteObject(b);
    }
    DeleteDC(dc);
    ReleaseDC(NULL, sc);
    return l;
}

/* the same size, 8 by 16, on Windows and in win98rw */
static HFONT font(void)
{
    static HFONT f;
    if (!f)
        f = CreateFontA(-13, 0, 0, 0, 400, 0, 0, 0, ANSI_CHARSET, 0, 0, NONANTIALIASED_QUALITY, FIXED_PITCH | FF_MODERN, "Courier New");
    return f;
}

static void new_list(DWORD style, DWORD ex, int w, int h)
{
    if (lv)
        DestroyWindow(lv);
    lv = CreateWindowExA(0, WC_LISTVIEWA, "", WS_CHILD | WS_VISIBLE | LVS_SHAREIMAGELISTS | style, 0, 0, w, h, par, (HMENU)77,
                         GetModuleHandleA(NULL), NULL);
    L(WM_SETFONT, font(), 0);
    L(LVM_SETICONSPACING, 0, MAKELONG(75, 75));
    if (ex)
        L(LVM_SETEXTENDEDLISTVIEWSTYLE, 0, ex);
}
static HIMAGELIST pictures(int w, int h, int n);
static void images(int k)
{
    /* a list view with check boxes takes its state list along */
    if ((k & 2) && !il_count(pic[2])) {
        put("made again ");
        pic[2] = pictures(12, 21, 3);
    }
    if (k & 1) L(LVM_SETIMAGELIST, LVSIL_NORMAL, pic[0]);
    if (k & 1) L(LVM_SETIMAGELIST, LVSIL_SMALL, pic[1]);
    if (k & 2) L(LVM_SETIMAGELIST, LVSIL_STATE, pic[2]);
    if (k & 4) L(LVM_SETIMAGELIST, LVSIL_SMALL, pic[3]);
}
/* The letters are not the same on Windows: where the picture is looked at
 * they are no-break spaces. */
static int blank;
static char *seen(const char *t)
{
    static char b[60];
    if (!blank || t == LPSTR_TEXTCALLBACKA)
        return (char *)t;
    int i = 0;
    for (; t[i] && i < 59; i++)
        b[i] = t[i] == ' ' ? ' ' : (char)0xA0;
    b[i] = 0;
    return b;
}
static int column(int i, int w, int fmt, const char *t)
{
    LVCOLUMNA c;
    zero(&c, sizeof c);
    c.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT | LVCF_SUBITEM;
    c.fmt = fmt;
    c.cx = w;
    c.pszText = seen(t);
    c.iSubItem = i;
    return (int)L(LVM_INSERTCOLUMNA, i, &c);
}
static void columns(void)
{
    column(0, 90, LVCFMT_LEFT, "zero");
    column(1, 60, LVCFMT_RIGHT, "one");
    column(2, 50, LVCFMT_CENTER, "two");
}
static int item(int i, const char *t, UINT mask, UINT state, LPARAM p)
{
    LVITEMA it;
    zero(&it, sizeof it);
    it.mask = LVIF_TEXT | LVIF_PARAM | mask;
    it.iItem = i;
    it.pszText = seen(t);
    it.lParam = p;
    it.iImage = i % 3;
    it.state = state;
    it.stateMask = state;
    return (int)L(LVM_INSERTITEMA, 0, &it);
}
static void sub(int i, int s, const char *t)
{
    LVITEMA it;
    zero(&it, sizeof it);
    it.iSubItem = s;
    it.pszText = seen(t);
    L(LVM_SETITEMTEXTA, i, &it);
}
static const char *const names[] = { "item0", "a longer item one", "two", "item three", "4", "five words in this label", "six", "seven" };
static void fill(int n, UINT mask)
{
    for (int i = 0; i < n; i++) {
        char t[20];
        if (i < 8)
            item(i, names[i], mask, 0, 100 + i);
        else {
            wsprintfA(t, "n%d", i);
            item(i, t, mask, 0, 100 + i);
        }
        if ((GetWindowLongA(lv, GWL_STYLE) & LVS_TYPEMASK) == LVS_REPORT) {
            wsprintfA(t, "s%d", i);
            sub(i, 1, t);
            sub(i, 2, "x");
        }
    }
}
static void set_state(int i, UINT s, UINT m)
{
    LVITEMA it;
    zero(&it, sizeof it);
    it.state = s;
    it.stateMask = m;
    P1(" =%d", L(LVM_SETITEMSTATE, i, &it));
}
static void put_states(void)
{
    int n = (int)L(LVM_GETITEMCOUNT, 0, 0);
    put(" |");
    for (int i = 0; i < n; i++)
        P1(" %x", L(LVM_GETITEMSTATE, i, 0xFFFF));
    P4(" mark %d focus %d sel %d top %d", L(LVM_GETSELECTIONMARK, 0, 0), L(LVM_GETNEXTITEM, -1, LVNI_FOCUSED), L(LVM_GETSELECTEDCOUNT, 0, 0),
       L(LVM_GETTOPINDEX, 0, 0));
}
static void put_rects(int i)
{
    static const char *const nm[4] = { " b", " i", " l", " s" };
    P1(" %d:", i);
    for (int k = 0; k < 4; k++) {
        RECT r = { k, -9, -9, -9 };
        if (L(LVM_GETITEMRECT, i, &r)) {
            put(nm[k]);
            put_rc(&r);
        } else
            put("no");
    }
    POINT p = { -99, -99 };
    P1(" pos=%d", L(LVM_GETITEMPOSITION, i, &p));
    P2("(%d,%d)", p.x, p.y);
}
static void put_view_info(void)
{
    RECT r = { -9, -9, -9, -9 };
    POINT p = { -99, -99 };
    UpdateWindow(lv);           /* the view's size is worked out when it is painted */
    P1(" view=%d", L(LVM_GETVIEWRECT, 0, &r));
    put_rc(&r);
    P1(" origin=%d", L(LVM_GETORIGIN, 0, &p));
    P2("(%d,%d)", p.x, p.y);
    P2(" page %d top %d", L(LVM_GETCOUNTPERPAGE, 0, 0), L(LVM_GETTOPINDEX, 0, 0));
    P2(" spacing %x %x", L(LVM_GETITEMSPACING, 0, 0), L(LVM_GETITEMSPACING, 1, 0));
}
static void put_scroll(void)
{
    DWORD st = (DWORD)GetWindowLongA(lv, GWL_STYLE);
    for (int b = 0; b < 2; b++) {
        SCROLLINFO s;
        zero(&s, sizeof s);
        s.cbSize = sizeof s;
        s.fMask = SIF_ALL;
        GetScrollInfo(lv, b, &s);
        if (st & (b ? WS_VSCROLL : WS_HSCROLL)) {
            P1(b ? " V%d" : " H%d", s.nPos);
            P4("(%d-%d/%d)", s.nMin, s.nMax, s.nPage, 0);
        }
    }
}
static void put_header(void)
{
    HWND hd = (HWND)L(LVM_GETHEADER, 0, 0);
    if (!hd) {
        put(" no header");
        return;
    }
    RECT r;
    GetWindowRect(hd, &r);
    MapWindowPoints(NULL, lv, (POINT *)&r, 2);
    P2(" header %x id %d", GetWindowLongA(hd, GWL_STYLE), GetDlgCtrlID(hd));
    put_rc(&r);
}
static const DWORD views[4] = { LVS_ICON, LVS_SMALLICON, LVS_LIST, LVS_REPORT };

static void put_bounds(int i)
{
    RECT r = { LVIR_BOUNDS, 0, 0, 0 };
    L(LVM_GETITEMRECT, i, &r);
    put_rc(&r);
}

static void lists_new(void)
{
    static const DWORD st[] = { 0, LVS_NOCOLUMNHEADER, LVS_NOSORTHEADER, LVS_AUTOARRANGE, LVS_ALIGNLEFT, LVS_NOSCROLL, LVS_OWNERDATA, LVS_SINGLESEL,
                                LVS_OWNERDRAWFIXED, LVS_SHOWSELALWAYS, WS_BORDER };
    for (int w = 0; w < 4; w++)
        for (int s = 0; s < N(st); s++) {
            if (w == 3 && st[s] == WS_BORDER)
                continue;           /* the header is as wide as with no border */
            P2("new %d %x:", w, st[s]);
            logging = 1;
            new_list(views[w] | st[s], 0, 200, 150);
            logging = 0;
            P1(" style %x", GetWindowLongA(lv, GWL_STYLE));
            put_header();
            if (w != 2) {           /* measured later in a list view */
                put_view_info();
                put_scroll();
            }
            columns();
            put(" columns:");
            put_header();
            put_view_info();
            put_scroll();
            end_rec();
        }
    /* the height of the header */
    for (int f = 0; f < 2; f++) {
        DestroyWindow(lv);
        lv = CreateWindowExA(0, WC_LISTVIEWA, "", WS_CHILD | WS_VISIBLE | LVS_REPORT, 0, 0, 200, 150, par, (HMENU)77, GetModuleHandleA(NULL), NULL);
        HWND hd = (HWND)L(LVM_GETHEADER, 0, 0);
        P1("header %d:", f);
        put_header();
        P1(" font %d", SendMessageA(hd, WM_GETFONT, 0, 0) != 0);
        if (f) {
            L(WM_SETFONT, font(), 0);
            put_header();
            P1(" font %d", SendMessageA(hd, WM_GETFONT, 0, 0) == L(WM_GETFONT, 0, 0));
        }
        columns();
        item(0, "", 0, 0, 1);
        put_header();
        put_bounds(0);
        SetWindowPos(lv, NULL, 0, 0, 210, 150, SWP_NOMOVE | SWP_NOZORDER);
        put_header();
        put_bounds(0);
        L(LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_FULLROWSELECT);
        put_header();
        put_bounds(0);
        SetWindowPos(lv, NULL, 0, 0, 220, 150, SWP_NOMOVE | SWP_NOZORDER);
        put_header();
        L(LVM_SETEXTENDEDLISTVIEWSTYLE, 0, 0);
        put_header();
        put_bounds(0);
        end_rec();
        DestroyWindow(lv);
        lv = NULL;
    }
    new_list(LVS_REPORT, 0, 200, 150);
    static const UINT get[] = { LVM_GETBKCOLOR, LVM_GETTEXTCOLOR, LVM_GETTEXTBKCOLOR, LVM_GETCALLBACKMASK, LVM_GETEXTENDEDLISTVIEWSTYLE, LVM_GETHOTITEM,
                                LVM_GETHOVERTIME, LVM_GETSELECTIONMARK, LVM_GETUNICODEFORMAT, LVM_GETEDITCONTROL, LVM_GETITEMCOUNT, LVM_GETSELECTEDCOUNT,
                                WM_GETDLGCODE, CCM_GETVERSION, LVM_GETTOOLTIPS - 0 };
    put("settings:");
    for (int i = 0; i < N(get) - 1; i++)
        P2(" %x=%x", get[i], L(get[i], 0, 0));
    P1(" hot cursor %d", L(LVM_GETHOTCURSOR, 0, 0) != 0);
    P1(" class style %x", GetClassLongA(lv, GCL_STYLE));
    HWND tip = (HWND)L(LVM_GETTOOLTIPS, 0, 0);
    P1(" tip %d", tip != NULL);
    if (tip)
        P2(" style %x tools %d", GetWindowLongA(tip, GWL_STYLE) & ~(WS_BORDER | WS_CLIPSIBLINGS), SendMessageA(tip, TTM_GETTOOLCOUNT, 0, 0));
    end_rec();
    static const struct { UINT set, get; LPARAM w, v[3]; } two[] = {
        { LVM_SETBKCOLOR, LVM_GETBKCOLOR, 0, { 0x123456, -1, 0 } }, { LVM_SETTEXTCOLOR, LVM_GETTEXTCOLOR, 0, { 0x123456, -1, 0 } },
        { LVM_SETTEXTBKCOLOR, LVM_GETTEXTBKCOLOR, 0, { 0x123456, -1, 0 } }, { LVM_SETHOVERTIME, LVM_GETHOVERTIME, 0, { 5, -1, 0 } },
        { LVM_SETSELECTIONMARK, LVM_GETSELECTIONMARK, 0, { 0, -1, 7 } }, { LVM_SETHOTITEM, LVM_GETHOTITEM, 0, { 0, -1, 7 } } };
    fill(3, 0);
    for (int i = 0; i < N(two); i++) {
        P1("set %x:", two[i].set);
        for (int k = 0; k < 3; k++) {
            BOOL hot = two[i].set == LVM_SETHOTITEM;
            P2(" %x=%x", L(two[i].set, hot ? two[i].v[k] : 0, hot ? 0 : two[i].v[k]), L(two[i].get, 0, 0));
        }
        end_rec();
    }
    put("callback mask:");
    P2(" %d %x", L(LVM_SETCALLBACKMASK, LVIS_CUT | LVIS_FOCUSED | LVIS_SELECTED, 0), L(LVM_GETCALLBACKMASK, 0, 0));
    P2(" %d %x", L(LVM_SETCALLBACKMASK, 0xFFFFFFFF, 0), L(LVM_GETCALLBACKMASK, 0, 0));
    L(LVM_SETCALLBACKMASK, 0, 0);
    put(" extended style:");
    P2(" %x %x", L(LVM_SETEXTENDEDLISTVIEWSTYLE, 0, 0xFFFFFFFF & ~LVS_EX_CHECKBOXES), L(LVM_GETEXTENDEDLISTVIEWSTYLE, 0, 0));
    P2(" %x %x", L(LVM_SETEXTENDEDLISTVIEWSTYLE, LVS_EX_GRIDLINES | LVS_EX_FULLROWSELECT, LVS_EX_FULLROWSELECT), L(LVM_GETEXTENDEDLISTVIEWSTYLE, 0, 0));
    P2(" %x %x", L(LVM_SETEXTENDEDLISTVIEWSTYLE, 0, 0), L(LVM_GETEXTENDEDLISTVIEWSTYLE, 0, 0));
    end_rec();
    put("approximate:");
    for (int w = 0; w < 4; w++) {
        static const LPARAM sz[] = { MAKELONG(-1, -1), MAKELONG(100, 100), MAKELONG(-1, 40) };
        new_list(views[w], 0, 200, 150);
        columns();
        for (int f = 0; f < 2; f++) {
            for (int k = 0; k < 3; k++) {
                DWORD a = L(LVM_APPROXIMATEVIEWRECT, -1, sz[k]), b = L(LVM_APPROXIMATEVIEWRECT, 11, sz[k]), c = L(LVM_APPROXIMATEVIEWRECT, 0, sz[k]);
                P4(" %d,%d %d,%d", LOWORD(a), HIWORD(a), LOWORD(b), HIWORD(b));
                P2(" %d,%d", LOWORD(c), HIWORD(c));
            }
            if (!f)
                fill(5, 0);
        }
        end_rec();
    }
    group("list made", in_font(0xA16099D2));
}

static void lists_places(void)
{
    for (int w = 0; w < 4; w++)
        for (int im = 0; im < 4; im++)
            for (int ex = 0; ex < 2; ex++) {
                static const DWORD xs[2] = { LVS_EX_CHECKBOXES, LVS_EX_FULLROWSELECT };
                new_list(views[w], ex ? xs[im & 1] : 0, 260, 150);
                images(im);
                columns();
                fill(8, LVIF_IMAGE);
                P4("places %d images %d ex %x:", w, im, L(LVM_GETEXTENDEDLISTVIEWSTYLE, 0, 0), 0);
                put_view_info();
                put_scroll();
                end_rec();
                for (int i = 0; i < 8; i++) {
                    if (i > 1 && ex && i != 5)
                        continue;
                    put_rects(i);
                    end_rec();
                }
                /* the focused item shows its whole label */
                logging = 0;
                nrec = 0;
                set_state(5, LVIS_FOCUSED, LVIS_FOCUSED);
                UpdateWindow(lv);
                put(" focused");
                put_rects(5);
                put_rects(8);
                put_rects(-1);
                end_rec();
            }
    /* scrolled, other sizes, other styles */
    static const DWORD st[] = { 0, LVS_NOLABELWRAP, LVS_ALIGNLEFT, LVS_NOSCROLL, LVS_NOLABELWRAP | LVS_ALIGNLEFT | LVS_AUTOARRANGE, LVS_NOCOLUMNHEADER };
    static const int by[][2] = { { 0, 10 }, { 0, 17 }, { 30, 0 }, { 0, 1000 }, { 5, -20 }, { -3, 0 }, { 0, -1000 }, { 1000, 0 }, { -1000, 0 } };
    for (int w = 0; w < 4; w++)
        for (int s = 0; s < N(st); s++) {
            new_list(views[w] | st[s], 0, 130, 90);
            images(1);
            columns();
            fill(12, LVIF_IMAGE);
            P2("small %d %x", w, st[s]);
            put_view_info();
            put_scroll();
            put_rects(1);
            put_rects(11);
            end_rec();
            for (int k = 0; k < N(by); k++) {
                if (w == 2 && (by[k][0] == 1000 || by[k][0] == -1000))
                    continue;   /* Windows goes past the last column */
                P2(" by %d,%d", by[k][0], by[k][1]);
                P1("=%d", L(LVM_SCROLL, by[k][0], by[k][1]));
                put_view_info();
                put_scroll();
                put_rects(1);
                end_rec();
            }
            static const int en[] = { 11, 0, 5, 7, 3, 11, 12, -1 };
            for (int k = 0; k < N(en); k++) {
                P2(" ensure %d %d", en[k], L(LVM_ENSUREVISIBLE, en[k], k & 1));
                put_scroll();
                put_rects(3);
                end_rec();
            }
            static const int sb[] = { SB_LINEDOWN, SB_PAGEDOWN, SB_PAGEDOWN, SB_LINEUP, SB_PAGEUP, SB_BOTTOM, SB_TOP, SB_THUMBPOSITION | 4 << 16,
                                      SB_THUMBTRACK | 2 << 16, SB_ENDSCROLL };
            for (int b = 0; b < 2; b++) {
                P1(b ? "sideways" : "down", 0);
                for (int k = 0; k < N(sb); k++) {
                    P1(" /%x", sb[k]);
                    L(b ? WM_HSCROLL : WM_VSCROLL, sb[k], 0);
                    put_scroll();
                }
                end_rec();
            }
            if (w < 2 && s == 4)
                continue;           /* scrolled past the first item for good */
            logging = 1;
            put("resized");
            SetWindowPos(lv, NULL, 0, 0, 300, 200, SWP_NOMOVE | SWP_NOZORDER);
            logging = 0;
            put_view_info();
            put_scroll();
            put_rects(3);
            put_rects(11);
            end_rec();
            /* the same; and it knows its old places again */
            if (st[s] == LVS_NOLABELWRAP || (w == 1 && st[s] == LVS_ALIGNLEFT))
                continue;
            for (int v = 0; v < 4; v++) {
                SetWindowLongA(lv, GWL_STYLE, (GetWindowLongA(lv, GWL_STYLE) & ~LVS_TYPEMASK) | views[(w + v + 1) & 3]);
                P1("turned to %d", (w + v + 1) & 3);
                put_header();
                if (((w + v + 1) & 3) < 2)
                    put_view_info();
                put_scroll();
                put_rects(3);
                end_rec();
            }
        }
    /* items put by hand */
    for (int w = 0; w < 4; w++)
        for (int a = 0; a < 2; a++) {
            new_list(views[w] | (a ? LVS_AUTOARRANGE : 0), 0, 260, 150);
            images(1);
            columns();
            fill(6, LVIF_IMAGE);
            POINT p = { 170, 95 }, q = { 150, 20 }, off = { -20, -10 }, big = { 400, 300 };
            P2("put by hand %d %d:", w, a);
            P2(" =%d %d", L(LVM_SETITEMPOSITION, 1, MAKELPARAM(33, 44)), L(LVM_SETITEMPOSITION32, 2, &p));
            for (int i = 0; i < 4; i++)
                put_rects(i);
            put_view_info();
            end_rec();
            P2(" =%d %d", L(LVM_SETITEMPOSITION32, 3, &q), L(LVM_SETITEMPOSITION32, 9, &q));
            put_rects(0);
            put_rects(3);
            put_view_info();
            put_scroll();
            P1(" =%d", L(LVM_SETITEMPOSITION32, 4, &big));
            put_view_info();
            put_scroll();
            end_rec();
            put("arranged:");
            P1(" %d", L(LVM_ARRANGE, LVA_DEFAULT, 0));
            for (int i = 0; i < 6; i++)
                put_rects(i);
            put_view_info();
            put_scroll();
            end_rec();
            item(2, "put in", LVIF_IMAGE, 0, 7);
            put("another");
            for (int i = 0; i < 7; i++)
                put_rects(i);
            end_rec();
            L(LVM_DELETEITEM, 0, 0);
            put("one less");
            for (int i = 0; i < 6; i++)
                put_rects(i);
            end_rec();
            item(-1, "last", LVIF_IMAGE, 0, 7);
            put_rects((int)L(LVM_GETITEMCOUNT, 0, 0) - 1);
            put_rects(0);
            end_rec();
            if (a)
                continue;
            P1("outside %d", L(LVM_SETITEMPOSITION32, 1, &off));
            put_rects(1);
            put_view_info();
            end_rec();
        }
    static const int sp[][2] = { { 100, 60 }, { -1, -1 }, { 0, 0 }, { 20, 30 }, { 70, 0 }, { 0, 90 }, { 100, 50 } };
    new_list(LVS_ICON, 0, 260, 150);
    images(1);
    fill(3, LVIF_IMAGE);
    put("spacing:");
    for (int k = 0; k < N(sp); k++) {
        DWORD o = L(LVM_SETICONSPACING, 0, MAKELPARAM(sp[k][0], sp[k][1])), n = L(LVM_GETITEMSPACING, 0, 0);
        if (k != 1) {
            P4(" %d,%d %d,%d", LOWORD(o), HIWORD(o), LOWORD(n), HIWORD(n));
            put_rects(1);
        }
        L(LVM_ARRANGE, 0, 0);
        put_rects(2);
        end_rec();
    }
    group("list places", in_font(0x4402F349));
}

/* The room for the items is the window's without the edge that WS_EX_*EDGE
 * give, a WS_BORDER does not count: the page, the bars, the rows. */
static void lists_borders(void)
{
    static const struct { DWORD style, ex; } b[] = {
        { 0, 0 }, { WS_BORDER, 0 }, { 0, WS_EX_CLIENTEDGE }, { 0, WS_EX_STATICEDGE }, { WS_BORDER, WS_EX_CLIENTEDGE },
        { WS_BORDER, WS_EX_STATICEDGE }, { WS_DLGFRAME, 0 }, { WS_THICKFRAME, 0 }, { 0, WS_EX_DLGMODALFRAME },
    };
    for (int v = 0; v < 4; v++)
        for (int k = 0; k < N(b); k++)
            for (int size = 0; size < 2; size++) {
                new_list(views[v], 0, 260, 150);
                SetWindowLongA(lv, GWL_STYLE, GetWindowLongA(lv, GWL_STYLE) | (LONG)b[k].style);
                SetWindowLongA(lv, GWL_EXSTYLE, GetWindowLongA(lv, GWL_EXSTYLE) | (LONG)b[k].ex);
                SetWindowPos(lv, NULL, 0, 0, size ? 120 : 180, size ? 80 : 90, SWP_NOMOVE | SWP_NOZORDER | SWP_FRAMECHANGED);
                images(1);
                if (v == 3)
                    columns();
                fill(8, LVIF_IMAGE);
                pump();
                UpdateWindow(lv);
                P4("borders %d: %x %x %d:", v, b[k].style, b[k].ex, size);
                RECT r;
                GetClientRect(lv, &r);
                put_rc(&r);
                put_scroll();
                P1(" page %d", L(LVM_GETCOUNTPERPAGE, 0, 0));
                L(LVM_SCROLL, 500, 500);
                put_scroll();
                end_rec();
            }
    group("list borders", in_font(0xA9626F1C));
}

static void lists_columns(void)
{
    new_list(LVS_REPORT, 0, 300, 100);
    images(1);
    LVCOLUMNA c;
    zero(&c, sizeof c);
    P1("no mask %d", L(LVM_INSERTCOLUMNA, 0, &c));
    P1(" width %d", L(LVM_GETCOLUMNWIDTH, 0, 0));
    c.mask = LVCF_WIDTH;
    c.cx = -3;
    P1(" -3: %d", L(LVM_INSERTCOLUMNA, 5, &c));
    P1(" width %d", L(LVM_GETCOLUMNWIDTH, 1, 0));
    P4(" outside %d %d list %d", L(LVM_GETCOLUMNWIDTH, 2, 0), L(LVM_GETCOLUMNWIDTH, -1, 0), L(LVM_INSERTCOLUMNA, -1, &c), 0);
    P1(" count %d", SendMessageA((HWND)L(LVM_GETHEADER, 0, 0), HDM_GETITEMCOUNT, 0, 0));
    end_rec();
    new_list(LVS_REPORT, 0, 300, 100);
    images(1);
    columns();
    column(3, 40, LVCFMT_RIGHT, "a long header");
    fill(5, LVIF_IMAGE);
    for (int i = -1; i < 5; i++) {
        char t[30] = "?";
        zero(&c, sizeof c);
        c.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT | LVCF_SUBITEM | LVCF_ORDER | LVCF_IMAGE;
        c.pszText = t;
        c.cchTextMax = 30;
        P2("column %d %d ", i, L(LVM_GETCOLUMNA, i, &c));
        if (i >= 0 && i < 4) {
            put(t);
            P4(" m%x f%x w%d s%d", c.mask, c.fmt, c.cx, c.iSubItem);
            P2(" o%d i%d", c.iOrder, c.iImage);
        }
        end_rec();
    }
    static const int cx[] = { 30, 0, -1, -2, -5, 70 };
    logging = 1;
    for (int k = 0; k < N(cx); k++)
        for (int i = 0; i < 5; i++) {
            P2("set width %d of %d", cx[k], i);
            P1(" =%d", L(LVM_SETCOLUMNWIDTH, i, MAKELPARAM(cx[k], 0)));
            if (i < 4)
                P1(" %d", L(LVM_GETCOLUMNWIDTH, i, 0));
            end_rec();
        }
    logging = 0;
    static const int ord[4] = { 2, 0, 3, 1 };
    int got[4] = { 9, 9, 9, 9 };
    P1("order %d", L(LVM_SETCOLUMNORDERARRAY, 4, ord));
    P1(" %d", L(LVM_GETCOLUMNORDERARRAY, 4, got));
    P4(" %d %d %d %d", got[0], got[1], got[2], got[3]);
    put_view_info();
    put_rects(1);
    for (int s = 0; s < 4; s++)
        for (int k = 0; k < 4; k++) {
            RECT r = { k, s, -9, -9 };
            if (k == 3 && s > 0) continue;
            P4(" sub %d.%d %d", s, k, L(LVM_GETSUBITEMRECT, 1, &r), 0);
            put_rc(&r);
        }
    end_rec();
    for (int i = -2; i < 8; i++) {
        RECT r = { 0, 1, -9, -9 };
        P2(" item %d %d", i, L(LVM_GETSUBITEMRECT, i, &r));
        if (i >= -1) put_rc(&r);
    }
    end_rec();
    P1("subitems with check boxes %d", L(LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_CHECKBOXES | LVS_EX_SUBITEMIMAGES));
    for (int s = 0; s < 3; s++)
        for (int k = 0; k < 3; k++) {
            RECT r = { k, s, -9, -9 };
            P4(" sub %d.%d %d", s, k, L(LVM_GETSUBITEMRECT, 1, &r), 0);
            put_rc(&r);
        }
    put_rects(1);
    end_rec();
    logging = 1;
    for (int i = 3; i >= -1; i--) {
        P2("deleted %d %d", i, L(LVM_DELETECOLUMN, i, 0));
        LVITEMA it;
        char t[20] = "?";
        zero(&it, sizeof it);
        it.iSubItem = 1;
        it.pszText = t;
        it.cchTextMax = 20;
        P1(" text %d ", L(LVM_GETITEMTEXTA, 1, &it));
        put(t);
        put_view_info();
        end_rec();
    }
    logging = 0;
    /* the columns of the list view, and of icons */
    for (int w = 0; w < 3; w++) {
        new_list(views[w], 0, 300, 100);
        images(1);
        P2("width %d: %d", w, L(LVM_GETCOLUMNWIDTH, 0, 0));
        fill(8, LVIF_IMAGE);
        P1(" %d", L(LVM_GETCOLUMNWIDTH, 0, 0));
        P2(" set %d %d", L(LVM_SETCOLUMNWIDTH, 0, 70), L(LVM_GETCOLUMNWIDTH, 0, 0));
        put_rects(7);
        P2(" set %d %d", L(LVM_SETCOLUMNWIDTH, -1, 95), L(LVM_GETCOLUMNWIDTH, 0, 0));
        if (w == 2) {               /* Windows takes the -1 for a width */
            end_rec();
            continue;
        }
        P2(" auto %d %d", L(LVM_SETCOLUMNWIDTH, 0, MAKELPARAM(-1, 0)), L(LVM_GETCOLUMNWIDTH, 0, 0));
        P2(" header %d %d", L(LVM_SETCOLUMNWIDTH, 0, MAKELPARAM(-2, 0)), L(LVM_GETCOLUMNWIDTH, 0, 0));
        P2(" 1 of it %d %d", L(LVM_SETCOLUMNWIDTH, 1, 60), L(LVM_GETCOLUMNWIDTH, 0, 0));
        end_rec();
    }
    static const char *const ws[] = { "", "a", "abc", "a longer text", " " };
    put("string widths:");
    for (int i = 0; i < 5; i++)
        P1(" %d", L(LVM_GETSTRINGWIDTHA, 0, ws[i]));
    P1(" none %d", L(LVM_GETSTRINGWIDTHA, 0, 0));
    end_rec();
    /* the header's words go on to the parent */
    new_list(LVS_REPORT, 0, 300, 100);
    columns();
    fill(3, 0);
    HWND hd = (HWND)L(LVM_GETHEADER, 0, 0);
    logging = 1;
    static const int at[][2] = { { 10, 5 }, { 100, 5 }, { 250, 5 } };
    for (int k = 0; k < 3; k++) {
        P1("header click %d", at[k][0]);
        SendMessageA(hd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(at[k][0], at[k][1]));
        SendMessageA(hd, WM_LBUTTONUP, 0, MAKELPARAM(at[k][0], at[k][1]));
        P1(" width %d", L(LVM_GETCOLUMNWIDTH, 0, 0));
        end_rec();
    }
    put("divider double click");
    SendMessageA(hd, WM_LBUTTONDBLCLK, MK_LBUTTON, MAKELPARAM(90, 5));
    SendMessageA(hd, WM_LBUTTONUP, 0, MAKELPARAM(90, 5));
    P1(" width %d", L(LVM_GETCOLUMNWIDTH, 0, 0));
    end_rec();
    logging = 0;
    group("list columns", in_font(0x6D5DD17A));
}

static void put_hits(UINT m, int y, int w, int step)
{
    int from = -8, wi = -9, ws = -9;
    UINT was = 0xFFFF;
    P1(" y%d", y);
    for (int x = -8; x < w + 8 + step; x += step) {
        LVHITTESTINFO h;
        zero(&h, sizeof h);
        h.pt.x = x;
        h.pt.y = y;
        h.flags = 0xFFFF;
        h.iItem = -77;
        h.iSubItem = -77;
        int r = (int)L(m, 0, &h);
        if (r != h.iItem)
            put(" !");
        int last = x >= w + 8;
        if (last || h.flags != was || r != wi || h.iSubItem != ws) {
            if (x > -8) {
                P4(" %d:%x i%d s%d", from, was, wi, ws);
            }
            from = x;
            was = h.flags;
            wi = r;
            ws = h.iSubItem;
        }
        if (last)
            break;
    }
}
static void lists_hits(void)
{
    static const DWORD ex[] = { 0, LVS_EX_CHECKBOXES, LVS_EX_FULLROWSELECT, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT };
    for (int w = 0; w < 4; w++)
        for (int e = 0; e < 4; e++)
            for (int im = 0; im < 2; im++)
                for (int k = 0; k < 2; k++) {
                    static const int ys[4][8] = { { -5, 0, 1, 20, 40, 50, 76, 149 }, { -5, 0, 1, 10, 17, 30, 60, 150 }, { -5, 0, 1, 16, 17, 40, 140, 155 },
                                                  { -5, 0, 5, 19, 20, 38, 100, 160 } };
                    if (e && im && w != 3)
                        continue;
                    new_list(views[w], ex[e], 230, 150);
                    images(im);
                    columns();
                    fill(w == 2 ? 10 : 5, LVIF_IMAGE);
                    UpdateWindow(lv);
                    P4("hits %d ex %x images %d sub %d:", w, ex[e], im, k);
                    for (int i = 0; i < 8; i++)
                        put_hits(k ? LVM_SUBITEMHITTEST : LVM_HITTEST, ys[w][i], 230, 1);
                    end_rec();
                }
    group("list hits", in_font(0xD65F0133));
}

static void put_item(int i, int s, UINT mask, UINT stmask, int max)
{
    LVITEMA it;
    char t[40] = "?";
    zero(&it, sizeof it);
    it.mask = mask;
    it.iItem = i;
    it.iSubItem = s;
    it.pszText = t;
    it.cchTextMax = max;
    it.state = 0xABCD;
    it.stateMask = stmask;
    it.iImage = 88;
    it.iIndent = 99;
    it.lParam = 66;
    asking = 1;
    LRESULT got = L(LVM_GETITEMA, 0, &it);
    asking = 0;
    P4(" get %d.%d %x=%d", i, s, mask, got);
    if (!got)
        return;
    P4(" s%x i%d d%d p%d ", it.state, it.iImage, it.iIndent, it.lParam);
    put(it.pszText == LPSTR_TEXTCALLBACKA ? "CALLBACK" : it.pszText);
    if (it.pszText != t && it.pszText != LPSTR_TEXTCALLBACKA)
        put(" elsewhere");
    P1(" m%x", it.mask);
}
static void set(int i, int s, UINT mask, const char *t, UINT state, UINT stmask, int im, int ind, LPARAM p)
{
    LVITEMA it;
    zero(&it, sizeof it);
    it.mask = mask;
    it.iItem = i;
    it.iSubItem = s;
    it.pszText = (char *)t;
    it.state = state;
    it.stateMask = stmask;
    it.iImage = im;
    it.iIndent = ind;
    it.lParam = p;
    P4("set %d.%d %x=%d", i, s, mask, L(LVM_SETITEMA, 0, &it));
}

static int CALLBACK cmp(LPARAM a, LPARAM b, LPARAM d) { return d ? (int)(b - a) : (int)(a % 3) - (int)(b % 3); }

static void lists_items(void)
{
    static const DWORD st[] = { 0, LVS_SINGLESEL, LVS_SORTASCENDING, LVS_SORTDESCENDING };
    logging = 1;
    for (int s = 0; s < 4; s++) {
        new_list(LVS_REPORT | st[s], 0, 260, 150);
        columns();
        nrec = 0;
        P1("insert %x:", st[s]);
        P1(" =%d", item(0, "mm", 0, 0, 1));
        P1(" =%d", item(0, "bb", LVIF_STATE, LVIS_SELECTED, 2));
        P1(" =%d", item(5, "Zz", LVIF_STATE, LVIS_SELECTED | LVIS_FOCUSED, 3));
        P1(" =%d", item(1, "cc", LVIF_STATE, LVIS_FOCUSED | LVIS_CUT | INDEXTOSTATEIMAGEMASK(3), 4));
        P1(" =%d", item(-1, "", 0, 0, 5));
        P1(" =%d", item(2, LPSTR_TEXTCALLBACKA, 0, 0, 6));
        P1(" =%d", item(9, "aa", 0, 0, 7));
        put_states();
        end_rec();
        for (int i = 0; i < 7; i++) {
            put_item(i, 0, LVIF_TEXT | LVIF_STATE | LVIF_IMAGE | LVIF_INDENT | LVIF_PARAM, 0xFFFF, 40);
            end_rec();
        }
        put_item(0, 0, LVIF_TEXT, 0, 2);
        put_item(0, 0, LVIF_TEXT, 0, 0);
        put_item(7, 0, LVIF_TEXT, 0, 40);
        put_item(-1, 0, LVIF_TEXT, 0, 40);
        put_item(0, 1, 0x1F, 0xFFFF, 40);
        put_item(0, 9, 0x1F, 0xFFFF, 40);
        put_item(1, 0, LVIF_TEXT | LVIF_NORECOMPUTE, 0, 40);
        put_item(1, 0, LVIF_STATE, LVIS_FOCUSED, 40);
        end_rec();
        static const struct { int i; UINT s, m; } ch[] = { { 0, 2, 2 }, { 0, 2, 2 }, { 1, 3, 3 }, { 1, 0, 1 }, { 2, 8, 8 }, { 2, 4, 0 }, { 3, 0x2002, 0xF002 },
            { -1, 2, 2 }, { -1, 1, 1 }, { -1, 0, 3 }, { -1, 0, 2 }, { 3, 0, 0 }, { 9, 2, 2 }, { -2, 2, 2 }, { 4, 0xFFFF, 0xFFFF }, { -1, 4, 4 }, { -1, 0x1000, 0xF000 } };
        for (int k = 0; k < N(ch); k++) {
            P4("state %d %x/%x", ch[k].i, ch[k].s, ch[k].m, 0);
            set_state(ch[k].i, ch[k].s, ch[k].m);
            put_states();
            end_rec();
        }
        set(1, 0, 0x1F, "new", 2, 2, 5, 3, 70); end_rec();
        set(1, 0, 0x1F, "new", 2, 2, 5, 3, 70); end_rec();
        set(1, 1, LVIF_TEXT, "s1", 0, 0, 0, 0, 0); end_rec();
        set(1, 1, 0x1F, "s2", 2, 2, 5, 3, 70); end_rec();
        set(1, 7, LVIF_TEXT, "s7", 0, 0, 0, 0, 0); end_rec();
        set(1, 0, 0, "s7", 0, 0, 0, 0, 0); end_rec();
        set(99, 0, LVIF_TEXT, "s7", 0, 0, 0, 0, 0); end_rec();
        set(2, 0, LVIF_TEXT | LVIF_IMAGE | LVIF_INDENT, LPSTR_TEXTCALLBACKA, 0, 0, I_IMAGECALLBACK, I_INDENTCALLBACK, 0); end_rec();
        put_item(1, 1, 0x1F, 0xFFFF, 40); end_rec();
        put_item(1, 7, 0x1F, 0xFFFF, 40); end_rec();
        put_item(2, 0, 0x1F, 0xFFFF, 40); end_rec();
        put_item(2, 0, LVIF_TEXT | LVIF_IMAGE | LVIF_INDENT | LVIF_NORECOMPUTE, 0xFFFF, 40); end_rec();
        L(LVM_SETCALLBACKMASK, LVIS_CUT | LVIS_SELECTED, 0);
        put("masked");
        put_item(1, 0, LVIF_STATE, 0xFFFF, 40);
        P1(" %x", L(LVM_GETITEMSTATE, 1, 0xFFFF));
        P1(" %x", L(LVM_GETITEMSTATE, 1, LVIS_FOCUSED));
        set_state(1, 4, 4);
        L(LVM_SETCALLBACKMASK, 0, 0);
        end_rec();
        /* deleting */
        set_state(3, 3, 3);
        nrec = 0;
        P1("delete %d", L(LVM_DELETEITEM, 3, 0)); put_states(); end_rec();
        P1("delete %d", L(LVM_DELETEITEM, 0, 0)); put_states(); end_rec();
        nrec = 0;
        set_state((int)L(LVM_GETITEMCOUNT, 0, 0) - 1, 3, 3);
        nrec = 0;
        P1("delete %d", L(LVM_DELETEITEM, L(LVM_GETITEMCOUNT, 0, 0) - 1, 0)); put_states(); end_rec();
        P2("delete %d %d", L(LVM_DELETEITEM, 77, 0), L(LVM_DELETEITEM, -1, 0)); end_rec();
        P1("sort %d", L(LVM_SORTITEMS, 0, cmp)); put_states();
        P1(" %d", L(LVM_SORTITEMS, 1, cmp)); put_states(); end_rec();
        refuse = LVN_ITEMCHANGING;
        put("refused"); set_state(0, 3, 3); set_state(-1, 2, 2); set(0, 0, LVIF_TEXT, "no", 0, 0, 0, 0, 0); set(0, 0, LVIF_TEXT | LVIF_STATE, "no", 1, 1, 0, 0, 0);
        put_states(); end_rec();
        refuse = LVN_DELETEALLITEMS;
        if (s & 1)
            refuse = 0;
        P1("delete all %d", L(LVM_DELETEALLITEMS, 0, 0)); put_states(); end_rec();
        P1("again %d", L(LVM_DELETEALLITEMS, 0, 0)); end_rec();
        refuse = 0;
        fill(3, 0);
        nrec = 0;
        put("destroyed");
        DestroyWindow(lv);
        lv = NULL;
        end_rec();
    }
    logging = 0;
    /* looking for items */
    for (int w = 0; w < 4; w++) {
        new_list(views[w], 0, 260, 100);
        images(1);
        columns();
        fill(14, LVIF_IMAGE);
        nrec = 0;
        set_state(2, 2, 2); set_state(5, 7, 7); set_state(9, 10, 10);
        nrec = 0;
        P1("next %d:", w);
        static const UINT fl[] = { 0, LVNI_SELECTED, LVNI_FOCUSED, LVNI_CUT, LVNI_DROPHILITED, LVNI_ABOVE, LVNI_BELOW, LVNI_TOLEFT, LVNI_TORIGHT,
                                   LVNI_BELOW | LVNI_SELECTED, LVNI_TORIGHT | LVNI_SELECTED, LVNI_ABOVE | LVNI_BELOW, LVNI_SELECTED | LVNI_CUT };
        static const int from[] = { -1, 0, 5, 6, 13, 14, -5 };
        for (int k = 0; k < N(fl); k++) {
            P1(" /%x", fl[k]);
            for (int i = 0; i < N(from); i++)
                P1(" %d", L(LVM_GETNEXTITEM, from[i], fl[k]));
        }
        end_rec();
        P1("find %d:", w);
        static const struct { UINT f; const char *s; LPARAM p; int from; } fi[] = { { LVFI_STRING, "two", 0, -1 }, { LVFI_STRING, "TWO", 0, -1 },
            { LVFI_STRING, "tw", 0, -1 }, { LVFI_PARTIAL, "tw", 0, -1 }, { LVFI_STRING | LVFI_PARTIAL, "ite", 0, 0 }, { LVFI_PARTIAL, "ite", 0, 3 },
            { LVFI_PARTIAL | LVFI_WRAP, "ite", 0, 3 }, { LVFI_PARAM, "", 104, -1 }, { LVFI_PARAM, "", 104, 4 }, { LVFI_PARAM | LVFI_WRAP, "", 104, 4 },
            { LVFI_WRAP, "two", 0, 5 }, { 0, "two", 0, -1 }, { LVFI_STRING, "", 0, -1 }, { LVFI_PARTIAL, "", 0, 3 }, { LVFI_STRING, "two", 0, 50 }, { 4, "longer", 0, -1 },
            { 4, "a lon", 0, -1 } };
        for (int k = 0; k < N(fi); k++) {
            LVFINDINFOA f = { fi[k].f, fi[k].s, fi[k].p, { 0, 0 }, 0 };
            P1(" %d", L(LVM_FINDITEMA, fi[k].from, &f));
        }
        end_rec();
    }
    /* check boxes */
    new_list(LVS_REPORT, 0, 260, 100);
    columns();
    fill(4, 0);
    logging = 1;
    nrec = 0;
    set_state(1, INDEXTOSTATEIMAGEMASK(3), LVIS_STATEIMAGEMASK);
    P1("check boxes %x", L(LVM_SETEXTENDEDLISTVIEWSTYLE, LVS_EX_CHECKBOXES, LVS_EX_CHECKBOXES)); put_states(); end_rec();
    HIMAGELIST il = (HIMAGELIST)L(LVM_GETIMAGELIST, LVSIL_STATE, 0);
    int cx = 0, cy = 0;
    if (il)
        il_size(il, &cx, &cy);
    P4("list %d of %d, %dx%d", il != NULL, il ? il_count(il) : 0, cx, cy); end_rec();
    P1("inserted %d", item(2, "x", 0, 0, 3)); put_states(); end_rec();
    P1("inserted %d", item(2, "x", LVIF_STATE, 0x2000, 3)); put_states(); end_rec();
    put("all on"); set_state(-1, 0x2000, 0xF000); put_states(); end_rec();
    P1("off %x", L(LVM_SETEXTENDEDLISTVIEWSTYLE, LVS_EX_CHECKBOXES, 0)); put_states();
    P1(" list %d", L(LVM_GETIMAGELIST, LVSIL_STATE, 0) != 0); end_rec();
    P1("on %x", L(LVM_SETEXTENDEDLISTVIEWSTYLE, LVS_EX_CHECKBOXES, LVS_EX_CHECKBOXES)); put_states(); end_rec();
    /* image lists given and taken */
    put("image lists:");
    for (int k = 0; k < 4; k++) {
        LRESULT a = L(LVM_SETIMAGELIST, k, pic[k]), b = L(LVM_GETIMAGELIST, k, 0), c = L(LVM_SETIMAGELIST, k, 0), d = L(LVM_GETIMAGELIST, k, 0);
        P4(" %d %d %d %d", a != 0, b == (LRESULT)pic[k], c == (LRESULT)pic[k], d != 0);
    }
    end_rec();
    logging = 0;
    group("list items", in_font(0x0F50FC9A));
}

static void step(const char *what, LRESULT r)
{
    pump();
    put(what);
    P1(" =%d", r);
    put_states();
    end_rec();
}
static BYTE keys_down[256];
static void with(int vk, int down)
{
    GetKeyboardState(keys_down);
    keys_down[vk] = down ? 0x80 : 0;
    SetKeyboardState(keys_down);
}
static void typed(int vk)
{
    P1("key %x", vk);
    LRESULT r = L(WM_KEYDOWN, vk, 1);
    step("", r);
}
/* a posted click: the control may wait for the button in a loop of its own */
static void click(UINT m, int x, int y, UINT k)
{
    P4("click %x at %d,%d %x", m, x, y, k);
    if (k & MK_SHIFT) with(VK_SHIFT, 1);
    if (k & MK_CONTROL) with(VK_CONTROL, 1);
    PostMessageA(lv, m, (m == WM_RBUTTONDOWN ? MK_RBUTTON : MK_LBUTTON) | k, MAKELPARAM(x, y));
    PostMessageA(lv, m == WM_RBUTTONDOWN ? WM_RBUTTONUP : WM_LBUTTONUP, k, MAKELPARAM(x, y));
    pump();
    with(VK_SHIFT, 0);
    with(VK_CONTROL, 0);
    step("", 0);
}

static void lists_input(void)
{
    static const int keys[] = { VK_DOWN, VK_DOWN, VK_RIGHT, VK_RIGHT, VK_LEFT, VK_UP, VK_NEXT, VK_NEXT, VK_PRIOR, VK_END, VK_DOWN, VK_HOME, VK_UP, VK_SPACE, VK_RETURN,
                                VK_BACK, VK_F2, VK_ESCAPE, 'F', VK_ADD };
    static const DWORD st[] = { 0, LVS_SINGLESEL, LVS_OWNERDATA };
    logging = 1;
    for (int w = 0; w < 4; w++)
        for (int s = 0; s < 3; s++) {
            new_list(views[w] | st[s], 0, 200, 85);
            columns();
            logging = 0;
            if (st[s] == LVS_OWNERDATA)
                L(LVM_SETITEMCOUNT, 12, 0);
            else
                fill(12, 0);
            UpdateWindow(lv);
            logging = 1;
            nrec = 0;
            P2("focus %d %x", w, st[s]);
            SetFocus(lv);
            step("", 0);
            for (int k = 0; k < N(keys); k++)
                typed(keys[k]);
            static const int more[] = { VK_HOME, VK_DOWN, VK_DOWN, VK_END, VK_UP, VK_SPACE };
            for (int c = 0; c < 2; c++) {
                put(c ? "control:" : "shift:");
                with(c ? VK_CONTROL : VK_SHIFT, 1);
                for (int k = 0; k < N(more); k++)
                    typed(more[k]);
                with(c ? VK_CONTROL : VK_SHIFT, 0);
                typed(VK_DOWN);
            }
            if (st[s] == LVS_OWNERDATA && w != 3)
                continue;
            L(LVM_ENSUREVISIBLE, 0, 0);
            pump();
            nrec = 0;
            int dy = w == 3 ? 17 : w == 0 ? 0 : 17, y0 = w == 3 ? 28 : w == 0 ? 16 : 8, dx = w == 0 ? 75 : 0;
            static const struct { UINT m; int n; UINT k; } cl[] = { { WM_LBUTTONDOWN, 1, 0 }, { WM_LBUTTONDOWN, 1, 0 }, { WM_LBUTTONDOWN, 0, 0 }, { WM_LBUTTONDOWN, 1, MK_CONTROL },
                { WM_LBUTTONDOWN, 1, MK_CONTROL }, { WM_LBUTTONDOWN, 0, MK_SHIFT }, { WM_LBUTTONDBLCLK, 1, 0 }, { WM_RBUTTONDOWN, 1, 0 }, { WM_RBUTTONDOWN, 0, 0 },
                { WM_LBUTTONDBLCLK, 0, MK_CONTROL }, { WM_LBUTTONDBLCLK, 0, MK_SHIFT } };
            for (int k = 0; k < N(cl); k++) {
                click(cl[k].m, w ? 10 : 21 + dx * cl[k].n, y0 + dy * cl[k].n, cl[k].k);
                P1("%x at", cl[k].m);
                P1(" no focus", 0);
                nrec = 0;
            }
            click(WM_LBUTTONDOWN, 195, 70, 0);
            click(WM_LBUTTONDOWN, 195, 70, MK_CONTROL);
            click(WM_RBUTTONDOWN, 195, 70, 0);
            click(WM_LBUTTONDBLCLK, 195, 70, 0);
            SetFocus(par);
            step("focus lost", 0);
            click(WM_LBUTTONDOWN, w ? 10 : 21, y0, 0);
        }
    /* check boxes and full rows with the mouse and the space bar */
    for (int s = 0; s < 3; s++) {
        static const DWORD ex[] = { LVS_EX_CHECKBOXES, LVS_EX_FULLROWSELECT, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT };
        new_list(LVS_REPORT, ex[s], 250, 150);
        columns();
        logging = 0;
        fill(4, 0);
        logging = 1;
        SetFocus(lv);
        pump();
        nrec = 0;
        P1("ex %x", ex[s]);
        click(WM_LBUTTONDOWN, 8, 28, 0);
        click(WM_LBUTTONDOWN, 8, 45, 0);
        click(WM_LBUTTONDOWN, 8, 45, 0);
        click(WM_LBUTTONDBLCLK, 8, 45, 0);
        click(WM_LBUTTONDOWN, 40, 45, 0);
        click(WM_LBUTTONDOWN, 170, 62, 0);
        click(WM_LBUTTONDOWN, 240, 62, 0);
        typed(VK_SPACE);
        typed(VK_SPACE);
        set_state(-1, 2, 2);
        nrec = 0;
        typed(VK_SPACE);
        click(WM_LBUTTONDOWN, 8, 45, 0);
        click(WM_RBUTTONDOWN, 8, 45, 0);
    }
    /* the last item focused goes */
    for (int s = 0; s < 2; s++) {
        new_list(LVS_REPORT, 0, 200, 150);
        columns();
        logging = 0;
        fill(5, 0);
        logging = 1;
        SetFocus(lv);
        pump();
        nrec = 0;
        set_state(s ? 4 : 2, 3, 3);
        step("focused", 0);
        step("deleted", L(LVM_DELETEITEM, s ? 4 : 2, 0));
        typed(VK_DOWN);
    }
    /* dragging */
    for (int b = 0; b < 2; b++) {
        new_list(LVS_REPORT, 0, 200, 150);
        columns();
        logging = 0;
        fill(5, 0);
        SetFocus(lv);
        pump();
        logging = 1;
        nrec = 0;
        put(b ? "right drag" : "left drag");
        UINT k = b ? MK_RBUTTON : MK_LBUTTON;
        PostMessageA(lv, b ? WM_RBUTTONDOWN : WM_LBUTTONDOWN, k, MAKELPARAM(20, 28));
        PostMessageA(lv, WM_MOUSEMOVE, k, MAKELPARAM(24, 30));
        PostMessageA(lv, WM_MOUSEMOVE, k, MAKELPARAM(40, 60));
        PostMessageA(lv, b ? WM_RBUTTONUP : WM_LBUTTONUP, 0, MAKELPARAM(40, 60));
        step("", 0);
    }
    logging = 0;
    group("list input", in_font(0xFFCE97D6));
}

static void lists_labels(void)
{
    static const char *const texts[] = { "new", NULL, "" };
    logging = 1;
    for (int w = 0; w < 4; w++) {
        new_list(views[w] | LVS_EDITLABELS, 0, 250, 150);
        images(1);
        columns();
        logging = 0;
        fill(5, LVIF_IMAGE);
        SetFocus(par);
        logging = 1;
        nrec = 0;
        P1("edit without focus %d", L(LVM_EDITLABELA, 1, 0) != 0);
        end_rec();
        SetFocus(lv);
        pump();
        nrec = 0;
        P1("no such item %d", L(LVM_EDITLABELA, -1, 0) != 0);
        end_rec();
        for (int t = 0; t < 3; t++)
            for (int e = 0; e < 5; e++) {
                edit_text = texts[t];
                P4("edit %d text %d end %d:", w, t, e, 0);
                HWND ed = (HWND)L(LVM_EDITLABELA, 1, 0);
                P1(" %d", ed != NULL);
                if (ed) {
                    RECT r;
                    char b[60];
                    GetWindowRect(ed, &r);
                    MapWindowPoints(NULL, lv, (POINT *)&r, 2);
                    P4(" style %x ex %x id %d limit %d", GetWindowLongA(ed, GWL_STYLE) & ~WS_BORDER, GetWindowLongA(ed, GWL_EXSTYLE), GetDlgCtrlID(ed),
                       SendMessageA(ed, EM_GETLIMITTEXT, 0, 0));
                    put_rc(&r);
                    P2(" sel %x first %d", SendMessageA(ed, EM_GETSEL, 0, 0), GetWindow(lv, GW_CHILD) == ed);
                    P2(" focus %d font %d", GetFocus() == ed, SendMessageA(ed, WM_GETFONT, 0, 0) == (LRESULT)font());
                    GetWindowTextA(ed, b, 60);
                    put(" ");
                    put(b);
                    if (e == 0) SendMessageA(ed, WM_KEYDOWN, VK_RETURN, 1);
                    if (e == 1) SendMessageA(ed, WM_KEYDOWN, VK_ESCAPE, 1);
                    if (e == 2) SetFocus(par);
                    if (e == 3) P1(" cancelled %d", L(LVM_EDITLABELA, -1, 0) != 0);
                    if (e == 4) L(LVM_SCROLL, 0, 5);
                    pump();
                    P1(" left %d", IsWindow(ed) != 0);
                    if (IsWindow(ed)) {
                        SetFocus(lv);
                        P1(" now %d", IsWindow(ed) != 0);
                    }
                }
                P1(" focus %d", GetFocus() == lv);
                put_item(1, 0, LVIF_TEXT, 0, 40);
                put_states();
                end_rec();
                logging = 0;
                set(1, 0, LVIF_TEXT, names[1], 0, 0, 0, 0, 0);
                SetFocus(lv);
                pump();
                logging = 1;
                nrec = 0;
            }
        edit_text = NULL;
        put("grows:");
        HWND ed = (HWND)L(LVM_EDITLABELA, 2, 0);
        if (ed) {
            static const char *const ws[] = { "i", "a rather long text for it", "a text so long that the edit box cannot be as wide as it is", "two words" };
            for (int k = 0; k < 4; k++) {
                RECT r;
                SetWindowTextA(ed, ws[k]);
                GetWindowRect(ed, &r);
                MapWindowPoints(NULL, lv, (POINT *)&r, 2);
                put_rc(&r);
            }
        }
        P1(" item deleted %d", L(LVM_DELETEITEM, 2, 0));
        P1(" left %d", ed && IsWindow(ed));
        end_rec();
        refuse = LVN_BEGINLABELEDITA;
        P1("refused %d", L(LVM_EDITLABELA, 1, 0) != 0);
        end_rec();
        refuse = 0;
    }
    logging = 0;
    group("list labels", in_font(0xA0BF7B0C));
}

static void lists_owned(void)
{
    logging = 1;
    for (int w = 0; w < 4; w++) {
        new_list(views[w] | LVS_OWNERDATA, 0, 230, 90);
        images(1);
        columns();
        nrec = 0;
        P2("owned %d count %d", w, L(LVM_SETITEMCOUNT, 20, 0));
        P1(" %d", L(LVM_GETITEMCOUNT, 0, 0));
        if (w) {                    /* large icons do not make room for the bar */
            put_scroll();
            put_view_info();
        }
        end_rec();
        SetFocus(lv);
        pump();
        nrec = 0;
        put("rects"); put_rects(3); put_rects(19); put_rects(20); end_rec();
        put("get"); put_item(3, 0, 0x1F, 0xFFFF, 40); end_rec();
        put("get"); put_item(3, 1, 0x1F, 0xFFFF, 40); end_rec();
        put("get"); put_item(25, 0, 0x1F, 0xFFFF, 40); end_rec();
        set(3, 0, LVIF_TEXT, "x", 0, 0, 0, 0, 0); end_rec();
        set(3, 0, LVIF_STATE, "x", 2, 2, 0, 0, 0); put_states(); end_rec();
        P1("insert %d", item(1, "x", 0, 0, 1)); end_rec();
        P1("delete %d", L(LVM_DELETEITEM, 1, 0)); put_states(); end_rec();
        P1("sort %d", L(LVM_SORTITEMS, 0, cmp)); end_rec();
        static const struct { int i; UINT s, m; } ch[] = { { 0, 2, 2 }, { 0, 2, 2 }, { 1, 3, 3 }, { 2, 8, 8 }, { 2, 4, 4 }, { -1, 2, 2 }, { -1, 2, 2 }, { -1, 1, 1 },
            { -1, 0, 2 }, { -1, 0, 2 }, { -1, 0, 1 }, { 5, 0x2000, 0xF000 } };
        for (int k = 0; k < N(ch); k++) {
            P4("state %d %x/%x", ch[k].i, ch[k].s, ch[k].m, 0);
            set_state(ch[k].i, ch[k].s, ch[k].m);
            put_states();
            end_rec();
        }
        L(LVM_SETCALLBACKMASK, 0xFFFF, 0);
        P1("masked %x", L(LVM_GETITEMSTATE, 4, 0xFFFF)); set_state(4, 7, 7); P1(" %x", L(LVM_GETITEMSTATE, 4, 0xFFFF)); end_rec();
        L(LVM_SETCALLBACKMASK, 0, 0);
        LVFINDINFOA f = { LVFI_STRING, "x", 0, { 0, 0 }, 0 };
        P2("find %d %d", L(LVM_FINDITEMA, -1, &f), L(LVM_FINDITEMA, 2, &f)); end_rec();
        P1("next %d", L(LVM_GETNEXTITEM, 4, LVNI_BELOW)); end_rec();
        P1("count %d", L(LVM_SETITEMCOUNT, 10, LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL)); put_states(); end_rec();
        P1("count %d", L(LVM_SETITEMCOUNT, 3, 0)); put_states(); end_rec();
        P1("count %d", L(LVM_SETITEMCOUNT, 0, 0)); put_states(); end_rec();
        P1("delete all %d", L(LVM_DELETEALLITEMS, 0, 0)); end_rec();
    }
    logging = 0;
    group("list owned", in_font(0xC15688F5));
}

static int alike(DWORD a, DWORD b)
{
    for (int s = 0; s < 24; s += 8) {
        int d = (int)(a >> s & 255) - (int)(b >> s & 255);
        if (d > 8 || d < -8)
            return 0;
    }
    return 1;
}
static void put_pixels(HWND of, int w, int h)
{
    HDC dc = GetDC(of);
    for (int y = 0; y < h; y++) {
        char line[256];
        int k = 0;
        for (int x = 0; x < w; x++) {
            DWORD c = GetPixel(dc, x, y);
            line[k++] = alike(c, GetSysColor(COLOR_WINDOW)) ? '.' : alike(c, GetSysColor(COLOR_HIGHLIGHT)) ? 'H' :
                        alike(c, GetSysColor(COLOR_BTNFACE)) ? 'F' : alike(c, GetSysColor(COLOR_GRAYTEXT)) ? 'g' : alike(c, 0) ? '#' :
                        alike(c, RGB(255, 0, 0)) ? 'R' : alike(c, RGB(0, 255, 0)) ? 'G' : alike(c, RGB(0, 0, 255)) ? 'B' :
                        alike(c, RGB(255, 255, 0)) ? 'Y' : alike(c, RGB(0, 255, 255)) ? 'C' : '?';
        }
        while (k && line[k - 1] == '.')
            k--;
        line[k] = 0;
        P1("%2d ", y);
        put(line);
        end_rec();
    }
    ReleaseDC(of, dc);
}
/* DrawEdge: the header has soft edges, the others are for comparison */
static void put_edges(UINT how)
{
    HDC dc = GetDC(par);
    RECT r = { 0, 0, 16 * 9, 9 };
    FillRect(dc, &r, GetSysColorBrush(COLOR_BTNFACE));
    for (int k = 0; k < 16; k++) {
        SetRect(&r, k * 9 + 1, 1, k * 9 + 8, 8);
        DrawEdge(dc, &r, k, BF_RECT | how);
    }
    ReleaseDC(par, dc);
    P1("edges %x", how);
    end_rec();
    put_pixels(par, 16 * 9, 9);
}
static void lists_drawn(void)
{
    static const struct { DWORD st, ex; int im, focus; } v[] = {
        { 0, 0, 1, 1 }, { 0, 0, 1, 0 }, { LVS_SHOWSELALWAYS, 0, 0, 0 }, { 0, LVS_EX_CHECKBOXES, 1, 1 }, { 0, LVS_EX_FULLROWSELECT, 3, 1 },
        { LVS_SHOWSELALWAYS, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES, 1, 0 }, { LVS_NOLABELWRAP, LVS_EX_GRIDLINES, 1, 1 },
        { 0, 0, 6, 1 } };
    blank = 1;
    for (int w = 0; w < 4; w++)
        for (int k = 0; k < N(v); k++) {
            if (w != 3 && k > 3 && k < 6)
                continue;
            new_list(views[w] | v[k].st, v[k].ex, 230, w ? 88 : 150);
            images(v[k].im);
            columns();
            fill(w ? 5 : 6, LVIF_IMAGE);
            /* the dots of "..." are the font's */
            if (!(v[k].im & 1))
                L(LVM_SETTEXTCOLOR, 0, GetSysColor(COLOR_WINDOW));
            if (w == 3)
                L(LVM_SETCOLUMNWIDTH, 0, 190);
            LVITEMA it;
            zero(&it, sizeof it);
            it.stateMask = 0xF00F;
            it.state = LVIS_SELECTED | LVIS_FOCUSED | (v[k].im & 2 ? 0x1000 : 0);
            L(LVM_SETITEMSTATE, 1, &it);
            it.state = LVIS_CUT;
            L(LVM_SETITEMSTATE, 2, &it);
            it.state = LVIS_DROPHILITED | (v[k].im & 2 ? 0x2000 : 0);
            if (v[k].ex & LVS_EX_CHECKBOXES)
                it.state = 0x2000;
            L(LVM_SETITEMSTATE, 3, &it);
            it.state = LVIS_SELECTED;
            L(LVM_SETITEMSTATE, 4, &it);
            SetFocus(v[k].focus && (w || v[k].im != 6) ? lv : par);
            UpdateWindow(lv);
            pump();
            P4("drawn %d style %x ex %x images %d", w, v[k].st, v[k].ex, v[k].im);
            end_rec();
            put_pixels(lv, 230, w ? 88 : 150);
        }
    blank = 0;
    /* what the parent hears of the drawing */
    for (int w = 0; w < 4; w++)
        for (int k = 0; k < 5; k++) {
            static const int an[5][2] = { { 0, 0 }, { CDRF_NOTIFYITEMDRAW, 0 }, { CDRF_NOTIFYITEMDRAW | CDRF_NOTIFYPOSTPAINT, CDRF_NOTIFYPOSTPAINT },
                                          { CDRF_NOTIFYITEMDRAW, CDRF_NOTIFYSUBITEMDRAW }, { CDRF_NOTIFYITEMDRAW, CDRF_SKIPDEFAULT } };
            new_list(views[w], 0, 200, 90);
            columns();
            fill(2, 0);
            SetFocus(lv);
            nrec = 0;
            set_state(0, 3, 3);
            nrec = 0;
            UpdateWindow(lv);
            pump();
            cd_answer = an[k][0];
            cd_sub = an[k][1];
            drawing = 1;
            P4("told %d, answers %x %x:", w, an[k][0], an[k][1], 0);
            RedrawWindow(lv, NULL, NULL, RDW_INVALIDATE | RDW_UPDATENOW);
            drawing = 0;
            cd_answer = cd_sub = 0;
            end_rec();
        }
    new_list(LVS_REPORT | LVS_OWNERDRAWFIXED, 0, 200, 90);
    columns();
    fill(2, 0);
    SetFocus(lv);
    nrec = 0;
    set_state(0, 3, 3);
    nrec = 0;
    UpdateWindow(lv);
    pump();
    drawing = 1;
    put("owner drawn");
    RedrawWindow(lv, NULL, NULL, RDW_INVALIDATE | RDW_UPDATENOW);
    drawing = 0;
    end_rec();
    DestroyWindow(lv);
    lv = NULL;
    put_edges(0);
    put_edges(BF_SOFT);
    put_edges(BF_FLAT);
    put_edges(BF_MONO);
    /* GDI32 reads 808080 back as another grey at 16 bits a pixel */
    group("list drawn", in_font(0xDA3BDB09));
}

/* the pixels of the list as they are on the screen */
#define SCROLL_W 230
#define SCROLL_H 150
static DWORD *shot(HBITMAP *b)
{
    BITMAPINFO bi;
    DWORD *px = NULL;
    zero(&bi, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = SCROLL_W;
    bi.bmiHeader.biHeight = -SCROLL_H;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    HDC dc = GetDC(par), m = CreateCompatibleDC(dc);
    *b = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void **)&px, NULL, 0);
    HGDIOBJ old = SelectObject(m, *b);
    BitBlt(m, 0, 0, SCROLL_W, SCROLL_H, dc, 0, 0, SRCCOPY);
    GdiFlush();
    SelectObject(m, old);
    DeleteDC(m);
    ReleaseDC(par, dc);
    return px;
}

/* Scrolling moves what is on the screen and draws only what came into
 * view: it has to look as if all of it was drawn again. Windows does not
 * put right the pixels of a state image that stands out above its item
 * (style 0 of view 1), nor those beside one in a report: the second
 * group has no such marks here, and its sum is ours. */
static void lists_scrolled(void)
{
    static const struct { int w; DWORD st, ex; int im; } v[] = {
        { 0, 0, 0, 1 }, { 0, LVS_NOLABELWRAP, LVS_EX_CHECKBOXES, 1 }, { 1, 0, 0, 1 }, { 1, 0, 0, 3 }, { 2, 0, 0, 1 }, { 2, 0, 0, 3 },
        { 3, 0, 0, 1 }, { 3, LVS_NOCOLUMNHEADER, 0, 0 }, { 3, 0, 0, 3 },
        { 3, 0, LVS_EX_FULLROWSELECT, 3 }, { 3, 0, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES, 3 } };
    static const struct { UINT m; int w, l; } s[] = {
        { WM_VSCROLL, SB_LINEDOWN, 0 }, { WM_VSCROLL, SB_LINEDOWN, 0 }, { WM_VSCROLL, SB_PAGEDOWN, 0 }, { WM_VSCROLL, SB_LINEUP, 0 },
        { WM_HSCROLL, SB_LINERIGHT, 0 }, { WM_HSCROLL, SB_LINERIGHT, 0 }, { WM_HSCROLL, SB_LINELEFT, 0 }, { LVM_ENSUREVISIBLE, 25, 0 },
        { LVM_SCROLL, 7, 0 }, { LVM_SCROLL, 0, 40 }, { LVM_SCROLL, 13, -20 }, { LVM_SCROLL, -9, 0 }, { LVM_ENSUREVISIBLE, 3, 0 },
        { WM_VSCROLL, SB_BOTTOM, 0 }, { WM_VSCROLL, SB_LINEUP, 0 }, { WM_HSCROLL, SB_PAGERIGHT, 0 }, { WM_VSCROLL, SB_TOP, 0 } };
    for (int k = 0; k < N(v); k++) {
        if (v[k].w == 3 && v[k].im == 3 && !v[k].ex)
            group("list scrolled", 0x658F64D1);
        for (int covered = 0; covered < 2; covered++) {
            new_list(views[v[k].w] | LVS_SHOWSELALWAYS | v[k].st, v[k].ex, SCROLL_W, SCROLL_H);
            images(v[k].im);
            columns();
            fill(40, LVIF_IMAGE);
            for (int i = 1; i < 40; i += 3)
                set_state(i, LVIS_SELECTED | (v[k].im & 2 ? 0x1000 : 0), 0xF00F);
            nrec = 0;
            SetFocus(par);
            /* a window over a part of it */
            HWND over = covered ? CreateWindowExA(WS_EX_TOPMOST, "STATIC", "", WS_POPUP | WS_VISIBLE, 40 + 60, 40 + 50, 50, 30, par, NULL, NULL, NULL) : NULL;
            UpdateWindow(lv);
            pump();
            P4("view %d style %x ex %x images %d", v[k].w, v[k].st, v[k].ex, v[k].im);
            P1(" covered %d:", covered);
            for (int i = 0; i < N(s); i++) {
                HBITMAP a, b;
                L(s[i].m, s[i].w, s[i].l);
                UpdateWindow(lv);
                DWORD *was = shot(&a);
                RedrawWindow(lv, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW | RDW_ALLCHILDREN);
                DWORD *now = shot(&b);
                int bad = 0;
                for (int n = 0; was && now && n < SCROLL_W * SCROLL_H; n++)
                    bad += was[n] != now[n];
                P2(was && now && !bad ? " same" : " step %d: %d differ", i, bad);
                DeleteObject(a);
                DeleteObject(b);
            }
            end_rec();
            if (over)
                DestroyWindow(over);
        }
    }
    DestroyWindow(lv);
    lv = NULL;
    group("rows scrolled", 0x1CED90A5);
}

/* The parent adds pictures to the image list while the items are painted,
 * so that the list needs more room: the items after that look as before. */
static void pictures_added(void)
{
    blank = 1;
    for (int w = 0; w < 4; w++) {
        HIMAGELIST l = pictures(16, 16, 3);
        HBITMAP a, b;
        new_list(views[w], 0, SCROLL_W, SCROLL_H);
        L(LVM_SETIMAGELIST, w ? LVSIL_SMALL : LVSIL_NORMAL, l);
        columns();
        fill(6, LVIF_IMAGE);
        SetFocus(par);
        UpdateWindow(lv);
        pump();
        nrec = 0;
        DWORD *was = shot(&a);
        cd_answer = CDRF_NOTIFYITEMDRAW;
        growing = l;
        RedrawWindow(lv, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW);
        cd_answer = 0;
        DWORD *now = shot(&b);
        int bad = 0;
        for (int n = 0; was && now && n < SCROLL_W * SCROLL_H; n++)
            bad += was[n] != now[n];
        P4("added %d: asked %d, %d pictures, %d differ", w, !growing, il_count(l), bad);
        end_rec();
        growing = NULL;
        DeleteObject(a);
        DeleteObject(b);
        DestroyWindow(lv);
        lv = NULL;
        il_destroy(l);
    }
    blank = 0;
    group("pictures added", 0xC4C88301);
}

void test_listview(void)
{
    INITCOMMONCONTROLSEX ic = { sizeof ic, ICC_LISTVIEW_CLASSES };
    BOOL (WINAPI *init)(const INITCOMMONCONTROLSEX *);
    HMODULE cc = LoadLibraryA("COMCTL32.DLL");
    *(FARPROC *)&init = GetProcAddress(cc, "InitCommonControlsEx");
    *(FARPROC *)&il_create = GetProcAddress(cc, "ImageList_Create");
    *(FARPROC *)&il_destroy = GetProcAddress(cc, "ImageList_Destroy");
    *(FARPROC *)&il_count = GetProcAddress(cc, "ImageList_GetImageCount");
    *(FARPROC *)&il_add = GetProcAddress(cc, "ImageList_Add");
    *(FARPROC *)&il_size = GetProcAddress(cc, "ImageList_GetIconSize");
    init(&ic);
    pic[0] = pictures(32, 32, 3);
    pic[1] = pictures(16, 16, 3);
    pic[2] = pictures(12, 21, 3);
    pic[3] = pictures(10, 10, 3);
    WNDCLASSA wc = { 0, par_proc, 0, 0, GetModuleHandleA(NULL), NULL, LoadCursorA(NULL, (LPCSTR)IDC_ARROW), GetSysColorBrush(COLOR_WINDOW), NULL, "LVPARENT" };
    RegisterClassA(&wc);
    par = CreateWindowExA(WS_EX_TOPMOST, "LVPARENT", "lists", WS_POPUP | WS_VISIBLE, 40, 40, 420, 380, NULL, NULL, wc.hInstance, NULL);
    SetForegroundWindow(par);
    SetCursorPos(630, 470);
    pump();
    lists_new();
    lists_places();
    lists_borders();
    lists_columns();
    lists_hits();
    lists_items();
    lists_input();
    lists_labels();
    lists_owned();
    lists_drawn();
    lists_scrolled();
    pictures_added();
    DestroyWindow(par);
    lv = NULL;
    for (int i = 0; i < 4; i++)
        il_destroy(pic[i]);
}

#ifdef LISTVIEW_MAIN
RECORDS_MAIN("LVTEST", test_listview)
#endif
