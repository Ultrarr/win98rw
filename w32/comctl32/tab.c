/* COMCTL32.DLL for win98rw: the tab control (SysTabControl32).
 *
 * Items with text, an image and an lParam (plus TCM_SETITEMEXTRA bytes
 * we keep in the lParam slot). Tabs sit in one row along the top; with
 * TCS_MULTILINE they wrap into rows and the row holding the selection is
 * moved next to the display area, as documented. In one row a tab that
 * does not fit is reached with the arrow keys (the row scrolls so the
 * selection shows). TCS_BUTTONS draws push buttons instead of tabs.
 * Selecting sends TCN_SELCHANGING (non-zero refuses) then TCN_SELCHANGE:
 * a tab is selected as the mouse button goes down, a button as it comes up
 * over it. The arrow keys, Home and End move a tab control's selection, and
 * with TCS_BUTTONS the focus, which the space bar then selects.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cc.h"

struct item {
    char *text;
    int image;
    LPARAM lp;          /* the TCM_SETITEMEXTRA bytes when they fit */
    unsigned char *ext; /* ... or here when there are more */
    DWORD state;
    RECT r;             /* laid out, in client coordinates */
    int row;
};
struct tab {
    struct item *it;
    int n, cap;
    int sel, focus, first;      /* first: leftmost tab of a single row */
    int press, over;            /* TCS_BUTTONS: held down with the mouse, which is over it */
    int rows, rowh;
    int fixw, fixh, padx, pady;
    int minw;                   /* TCM_SETMINTABWIDTH, -1: 6 average letters */
    int gap;                    /* between buttons */
    HIMAGELIST il;
    HFONT font;
    HWND tips;
    HWND owner;         /* WM_DRAWITEM goes to the window named at create */
    int cbx;            /* item data bytes (TCM_SETITEMEXTRA) */
    DWORD exstyle;
    int unicode;
};

/* notifications go to the parent only: an owned top-level tab sends none */
static LRESULT tnotify(HWND h, UINT code, NMHDR *nm)
{
    return GetParent(h) ? cc_notify(h, code, nm) : 0;
}

static int text_w(HWND h, struct tab *t, const char *s)
{
    if (!s || !*s)
        return 0;
    HDC dc = GetDC(h);
    HGDIOBJ o = SelectObject(dc, t->font ? t->font : cc_font());
    SIZE sz;
    GetTextExtentPoint32A(dc, s, (int)strlen(s), &sz);
    SelectObject(dc, o);
    ReleaseDC(h, dc);
    return sz.cx;
}

/* the height of the font; ave: its average width */
static int font_h(HWND h, struct tab *t, int *ave)
{
    HDC dc = GetDC(h);
    HGDIOBJ o = SelectObject(dc, t->font ? t->font : cc_font());
    TEXTMETRICA tm;
    GetTextMetricsA(dc, &tm);
    SelectObject(dc, o);
    ReleaseDC(h, dc);
    *ave = tm.tmAveCharWidth;
    return tm.tmHeight;
}

static void layout(HWND h, struct tab *t)
{
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    RECT c;
    GetClientRect(h, &c);
    int icx = 0, icy = 0, ave, txt = font_h(h, t, &ave) + 2 * t->pady - 1;
    if (t->il && ImageList_GetIconSize(t->il, &icx, &icy))
        txt = imax(txt, icy + 3);
    t->rowh = t->fixh ? t->fixh : txt + (st & TCS_BUTTONS ? 3 : 0);
    t->gap = st & TCS_BUTTONS ? st & TCS_FLATBUTTONS ? 10 : 3 : 0;
    int x0 = (st & TCS_BUTTONS) && (st & TCS_MULTILINE) ? 0 : 2, minw = t->minw >= 0 ? t->minw : 6 * ave + 2 * t->padx;
    int maxx = c.right - 2;
    int x = x0, row = 0;
    /* widths and rows */
    for (int i = 0; i < t->n; i++) {
        struct item *it = &t->it[i];
        int w;
        if (st & TCS_FIXEDWIDTH) {
            w = t->fixw;
            if (t->il && w < icx + 4)
                w = icx + 4;    /* room for the icon at least */
        } else
            w = imax(minw, text_w(h, t, it->text) + 2 * t->padx + (it->image >= 0 && t->il ? icx + 3 : 0));
        if ((st & TCS_MULTILINE) && x > x0 && x + w > maxx) {
            row++;
            x = x0;
        }
        it->row = row;
        it->r.left = x;
        it->r.right = x + w;
        x += w + t->gap;
    }
    t->rows = t->n ? row + 1 : 1;
    /* single row: shift so the first visible tab starts at the left */
    if (!(st & TCS_MULTILINE) && t->first > 0 && t->first < t->n) {
        int dx = t->it[t->first].r.left - x0;
        for (int i = 0; i < t->n; i++)
            t->it[i].r.left -= dx, t->it[i].r.right -= dx;
    }
    /* rows top to bottom; the selected row goes last (next to the page) */
    int selrow = t->sel >= 0 && t->sel < t->n ? t->it[t->sel].row : 0;
    for (int i = 0; i < t->n; i++) {
        struct item *it = &t->it[i];
        int vis = it->row;
        if (t->rows > 1 && !(st & TCS_BUTTONS)) {
            /* rotate so selrow becomes rows-1 */
            vis = (it->row - selrow - 1 + 2 * t->rows) % t->rows;
        }
        it->r.top = st & TCS_BUTTONS ? vis * (t->rowh + 3) : 2 + vis * t->rowh;
        it->r.bottom = it->r.top + t->rowh;
    }
    /* multi-row tabs stretch to fill each row, as Windows does */
    if ((st & TCS_MULTILINE) && t->rows > 1 && !(st & (TCS_BUTTONS | TCS_FIXEDWIDTH))) {
        for (int r = 0; r < t->rows; r++) {
            int a = -1, b = -1;
            for (int i = 0; i < t->n; i++)
                if (t->it[i].row == r) {
                    if (a < 0)
                        a = i;
                    b = i;
                }
            if (a < 0)
                continue;
            int extra = maxx - t->it[b].r.right, cnt = b - a + 1, acc = 0;
            for (int i = a; i <= b; i++) {
                int add = extra * (i - a + 1) / cnt - extra * (i - a) / cnt;
                t->it[i].r.left += acc;
                acc += add;
                t->it[i].r.right += acc;
            }
        }
    }
}

static int tabs_bottom(HWND h, struct tab *t)
{
    return GetWindowLongA(h, GWL_STYLE) & TCS_BUTTONS ? t->rows * (t->rowh + 3) - 1 : 2 + t->rows * t->rowh;
}

static void page_rect(HWND h, struct tab *t, RECT *r)
{
    /* the display area below the tabs, inside the raised frame */
    GetClientRect(h, r);
    r->top = tabs_bottom(h, t) - 1;
}

static int hit(struct tab *t, int x, int y)
{
    for (int i = 0; i < t->n; i++)
        if (rc_in(&t->it[i].r, x, y))
            return i;
    return -1;
}

static void draw_item(HWND h, HDC dc, struct tab *t, int i, DWORD st)
{
    struct item *it = &t->it[i];
    RECT r = it->r;
    int sel = i == t->sel || (i == t->press && t->over);
    if (st & TCS_OWNERDRAWFIXED) {
        DRAWITEMSTRUCT d;
        memset(&d, 0, sizeof d);
        d.CtlType = ODT_TAB;
        d.CtlID = GetWindowLongA(h, GWL_ID);
        d.itemID = i;
        d.itemAction = ODA_DRAWENTIRE;
        d.itemState = sel ? ODS_SELECTED : 0;
        d.hwndItem = h;
        d.hDC = dc;
        d.rcItem = r;
        d.itemData = t->cbx > (int)sizeof(LPARAM) ? (ULONG_PTR)it->ext : (ULONG_PTR)it->lp;
        if (!(st & TCS_BUTTONS))
            DrawEdge(dc, &r, EDGE_RAISED, BF_LEFT | BF_TOP | BF_RIGHT | BF_SOFT);
        HWND o = t->owner ? t->owner : cc_parent(h);
        if (o)
            SendMessageA(o, WM_DRAWITEM, d.CtlID, (LPARAM)&d);
        return;
    }
    if (st & TCS_BUTTONS) {
        DrawEdge(dc, &r, sel ? EDGE_SUNKEN : EDGE_RAISED, BF_RECT | BF_SOFT | BF_ADJUST);
        if (sel)
            OffsetRect(&r, 1, 1);
    } else {
        if (sel)
            InflateRect(&r, 2, 0), r.top -= 2, r.bottom += 1;
        HPEN hi = CreatePen(PS_SOLID, 1, GetSysColor(COLOR_3DHILIGHT));
        HPEN sh = CreatePen(PS_SOLID, 1, GetSysColor(COLOR_3DSHADOW));
        HPEN dk = CreatePen(PS_SOLID, 1, GetSysColor(COLOR_3DDKSHADOW));
        HGDIOBJ op = SelectObject(dc, hi);
        RECT f = { r.left + 1, r.top + 1, r.right - 1, r.bottom };
        FillRect(dc, &f, GetSysColorBrush(COLOR_3DFACE));
        MoveToEx(dc, r.left, r.bottom - 1, NULL);
        LineTo(dc, r.left, r.top + 2);
        LineTo(dc, r.left + 2, r.top);
        LineTo(dc, r.right - 2, r.top);
        SelectObject(dc, dk);
        MoveToEx(dc, r.right - 2, r.top + 1, NULL);
        LineTo(dc, r.right - 1, r.top + 2);
        LineTo(dc, r.right - 1, r.bottom);
        SelectObject(dc, sh);
        MoveToEx(dc, r.right - 2, r.top + 2, NULL);
        LineTo(dc, r.right - 2, r.bottom);
        SelectObject(dc, op);
        DeleteObject(hi);
        DeleteObject(sh);
        DeleteObject(dk);
        InflateRect(&r, -t->padx / 2, 0);
    }
    if (it->image >= 0 && t->il) {
        int cx, cy;
        ImageList_GetIconSize(t->il, &cx, &cy);
        ImageList_Draw(t->il, it->image, dc, r.left + 3, r.top + (r.bottom - r.top - cy) / 2, ILD_TRANSPARENT);
        r.left += cx + 3;
    }
    if (it->text) {
        UINT fmt = DT_CENTER | DT_VCENTER | DT_SINGLELINE;
        cc_text(dc, it->text, &r, fmt, !IsWindowEnabled(h));
    }
    if (sel && i == t->focus && GetFocus() == h) {
        RECT fr = it->r;
        InflateRect(&fr, -3, -3);
        COLORREF fg = SetTextColor(dc, GetSysColor(COLOR_BTNTEXT)), bk = SetBkColor(dc, GetSysColor(COLOR_BTNFACE));
        DrawFocusRect(dc, &fr);
        SetTextColor(dc, fg);
        SetBkColor(dc, bk);
    }
}

static void paint(HWND h, struct tab *t, HDC given)
{
    PAINTSTRUCT ps;
    HDC dc = given ? given : BeginPaint(h, &ps);
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    RECT c;
    GetClientRect(h, &c);
    HGDIOBJ of = SelectObject(dc, t->font ? t->font : cc_font());
    SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
    RECT top = c;
    top.bottom = tabs_bottom(h, t);
    FillRect(dc, &top, GetSysColorBrush(COLOR_3DFACE));
    if (!(st & TCS_BUTTONS)) {
        RECT p;
        page_rect(h, t, &p);
        DrawEdge(dc, &p, EDGE_RAISED, BF_RECT | BF_SOFT);
    }
    for (int i = 0; i < t->n; i++)
        if (i != t->sel)
            draw_item(h, dc, t, i, st);
    if (t->sel >= 0 && t->sel < t->n)
        draw_item(h, dc, t, t->sel, st);    /* last: it overlaps its neighbours */
    SelectObject(dc, of);
    if (!given)
        EndPaint(h, &ps);
}

static void make_visible(HWND h, struct tab *t, int i)
{
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    if ((st & TCS_MULTILINE) || i < 0 || i >= t->n)
        return;
    RECT c;
    GetClientRect(h, &c);
    if (i < t->first)
        t->first = i;
    layout(h, t);
    while (t->first < i && t->it[i].r.right > c.right - 2) {
        t->first++;
        layout(h, t);
    }
}

/* WinEvents: another tab is selected; the focus is at one */
static void sel_event(HWND h, struct tab *t)
{
    int i = t->sel + 1;
    cc_event(EVENT_OBJECT_SELECTION, h, i);
    if (GetFocus() == h)
        cc_event(EVENT_OBJECT_FOCUS, h, i);
}
#define ALIVE() (DATA(h) == t)

/* A button that has the focus keeps it when a message selects another one. */
static int keeps_focus(HWND h)
{
    return (GetWindowLongA(h, GWL_STYLE) & TCS_BUTTONS) && GetFocus() == h;
}

static int select_item(HWND h, struct tab *t, int i)
{
    if (i < 0 || i >= t->n || i == t->sel)
        return 0;
    if (tnotify(h, TCN_SELCHANGING, NULL) || !ALIVE())
        return 0;
    t->sel = t->focus = i;
    make_visible(h, t, i);
    layout(h, t);
    InvalidateRect(h, NULL, TRUE);
    tnotify(h, TCN_SELCHANGE, NULL);
    if (ALIVE())
        sel_event(h, t);
    return ALIVE();
}

/* TCM_SETCURFOCUS and the keys: selects a tab, but only gives a button the
 * focus. */
static void set_focus(HWND h, struct tab *t, int i)
{
    if (i >= t->n || i == t->focus)
        return;
    if (GetWindowLongA(h, GWL_STYLE) & TCS_BUTTONS) {
        if (i < 0)
            return;
        t->focus = i;
        InvalidateRect(h, NULL, FALSE);
        tnotify(h, TCN_FOCUSCHANGE, NULL);
        if (ALIVE())
            cc_event(EVENT_OBJECT_FOCUS, h, t->focus + 1);
        return;
    }
    if (i < 0) {
        /* no focus, no selection: only TCN_SELCHANGE is sent */
        t->sel = t->focus = -1;
        InvalidateRect(h, NULL, TRUE);
        tnotify(h, TCN_SELCHANGE, NULL);
        if (ALIVE())
            sel_event(h, t);
    } else if (i == t->sel)
        t->focus = i;
    else if (!select_item(h, t, i))
        return;
    if (ALIVE() && GetFocus() == h)
        cc_event(EVENT_OBJECT_FOCUS, h, t->focus + 1);
}

/* item data: TCM_SETITEMEXTRA bytes starting at the lParam member */
static void put_data(struct tab *t, struct item *it, const TCITEMA *ti)
{
    const unsigned char *src = (const unsigned char *)&ti->lParam;
    if (t->cbx > (int)sizeof(LPARAM)) {
        if (!it->ext)
            it->ext = mem_alloc(t->cbx);
        if (it->ext)
            memcpy(it->ext, src, t->cbx);
    } else {
        memcpy(&it->lp, src, t->cbx);
    }
}

static void get_data(struct tab *t, struct item *it, TCITEMA *ti)
{
    unsigned char *dst = (unsigned char *)&ti->lParam;
    if (t->cbx > (int)sizeof(LPARAM)) {
        if (it->ext)
            memcpy(dst, it->ext, t->cbx);
        else
            memset(dst, 0, t->cbx);
    } else {
        memcpy(dst, &it->lp, t->cbx);
    }
}

static void set_item(struct tab *t, struct item *it, const TCITEMA *ti)
{
    if (ti->mask & TCIF_TEXT) {
        mem_free(it->text);
        it->text = cc_strdup(ti->pszText);
    }
    if (ti->mask & TCIF_IMAGE)
        it->image = ti->iImage;
    if (ti->mask & TCIF_PARAM)
        put_data(t, it, ti);
    if (ti->mask & TCIF_STATE)
        it->state = (it->state & ~ti->dwStateMask) | (ti->dwState & ti->dwStateMask);
}

LRESULT WINAPI tab_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct tab *t = DATA(h);
    if (!t && m != WM_NCCREATE)
        return DefWindowProcA(h, m, wp, lp);
    switch (m) {
    case WM_NCCREATE:
        t = mem_alloc(sizeof *t);
        if (!t)
            return FALSE;
        t->sel = t->focus = t->press = -1;
        t->padx = 6;
        t->pady = 3;
        t->fixw = 96;
        t->minw = -1;
        t->cbx = sizeof(LPARAM);
        t->owner = ((CREATESTRUCTA *)lp)->hwndParent;
        SET_DATA(h, t);
        {
            /* vertical tabs are always multi-line */
            DWORD st = GetWindowLongA(h, GWL_STYLE) | WS_CLIPSIBLINGS;
            if (st & TCS_VERTICAL)
                st |= TCS_MULTILINE;
            SetWindowLongA(h, GWL_STYLE, st);
        }
        return DefWindowProcA(h, m, wp, lp);
    case WM_NCDESTROY:
        for (int i = 0; i < t->n; i++)
            mem_free(t->it[i].text), mem_free(t->it[i].ext);
        mem_free(t->it);
        mem_free(t);
        SET_DATA(h, NULL);
        return DefWindowProcA(h, m, wp, lp);
    case WM_CREATE:
        t->unicode = cc_notifyformat(h);
        layout(h, t);
        return 0;
    case WM_SIZE:
        layout(h, t);
        InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_PAINT:
        paint(h, t, (HDC)wp);
        return 0;
    case WM_PRINTCLIENT:
        paint(h, t, (HDC)wp);
        return 0;
    case WM_ERASEBKGND: {
        /* only the page; the tab strip is painted whole in WM_PAINT */
        RECT p;
        page_rect(h, t, &p);
        FillRect((HDC)wp, &p, GetSysColorBrush(COLOR_3DFACE));
        return 1;
    }
    case WM_SETFONT:
        t->font = (HFONT)wp;
        layout(h, t);
        if (lp)
            InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_GETFONT:
        return (LRESULT)t->font;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS | DLGC_WANTCHARS;
    case WM_SETFOCUS: case WM_KILLFOCUS:
        InvalidateRect(h, NULL, FALSE);
        t->focus = t->sel;
        if (m == WM_SETFOCUS && t->focus >= 0)
            cc_event(EVENT_OBJECT_FOCUS, h, t->focus + 1);
        return 0;
    case WM_ENABLE:
        InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_LBUTTONDOWN: {
        int i = hit(t, GET_X_LPARAM_(lp), GET_Y_LPARAM_(lp));
        DWORD st = GetWindowLongA(h, GWL_STYLE);
        /* as on Windows 98 a tab that gets selected does not take the focus */
        if (!(st & TCS_FOCUSNEVER) && (i == t->sel || (st & TCS_FOCUSONBUTTONDOWN)))
            SetFocus(h);
        if (!ALIVE() || i < 0 || i >= t->n)
            return 0;
        if (st & TCS_BUTTONS) {
            t->press = t->focus = i;
            t->over = 1;
            SetCapture(h);
            InvalidateRect(h, NULL, FALSE);
        } else
            select_item(h, t, i);
        return 0;
    }
    case WM_MOUSEMOVE:
        if (t->press >= 0) {
            int over = hit(t, GET_X_LPARAM_(lp), GET_Y_LPARAM_(lp)) == t->press;
            if (over != t->over) {
                t->over = over;
                InvalidateRect(h, NULL, FALSE);
            }
        }
        return 0;
    case WM_LBUTTONUP: {
        int i = t->press;
        if (i >= 0) {
            t->press = -1;
            ReleaseCapture();
            InvalidateRect(h, NULL, FALSE);
        }
        tnotify(h, NM_CLICK, NULL);
        if (!ALIVE() || i < 0)
            return 0;
        if (hit(t, GET_X_LPARAM_(lp), GET_Y_LPARAM_(lp)) == i)
            select_item(h, t, i);
        else
            t->focus = t->sel;
        return 0;
    }
    case WM_CAPTURECHANGED:
        if (t->press >= 0 && (HWND)lp != h) {
            t->press = -1;
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case WM_RBUTTONUP:
        tnotify(h, NM_RCLICK, NULL);
        break;      /* DefWindowProc then offers WM_CONTEXTMENU */
    case WM_KEYDOWN: {
        NMTCKEYDOWN k;
        memset(&k, 0, sizeof k);
        k.wVKey = (WORD)wp;
        k.flags = (UINT)lp;
        tnotify(h, TCN_KEYDOWN, &k.hdr);
        if (!ALIVE())
            return 0;
        switch (wp) {
        case VK_LEFT:
            if (t->focus > 0)
                set_focus(h, t, t->focus - 1);
            break;
        case VK_RIGHT: set_focus(h, t, t->focus + 1); break;
        case VK_HOME: set_focus(h, t, t->n ? 0 : -1); break;
        case VK_END: set_focus(h, t, t->n - 1); break;
        case VK_SPACE:
            if (GetWindowLongA(h, GWL_STYLE) & TCS_BUTTONS)
                select_item(h, t, t->focus);
            break;
        }
        return 0;
    }

    case TCM_GETIMAGELIST:
        return (LRESULT)t->il;
    case TCM_SETIMAGELIST: {
        HIMAGELIST o = t->il;
        t->il = (HIMAGELIST)lp;
        layout(h, t);
        InvalidateRect(h, NULL, TRUE);
        return (LRESULT)o;
    }
    case TCM_GETITEMCOUNT:
        return t->n;
    case TCM_INSERTITEMA: {
        const TCITEMA *ti = (const TCITEMA *)lp;
        if (!ti)
            return -1;
        if (t->n == t->cap) {
            int nc = t->cap ? t->cap * 2 : 8;
            struct item *ni = mem_alloc(nc * sizeof *ni);
            if (!ni)
                return -1;
            if (t->it)
                memcpy(ni, t->it, t->n * sizeof *ni);
            mem_free(t->it);
            t->it = ni;
            t->cap = nc;
        }
        int i = (int)wp;
        if (i < 0 || i > t->n)
            i = t->n;
        memmove(&t->it[i + 1], &t->it[i], (t->n - i) * sizeof *t->it);
        memset(&t->it[i], 0, sizeof *t->it);
        t->it[i].image = -1;
        set_item(t, &t->it[i], ti);
        t->n++;
        if (t->n == 1) {
            t->sel = t->focus = 0;      /* the first tab is selected */
        } else {
            if (t->sel >= i)
                t->sel++;
            if (t->focus < 0)
                t->focus = i;           /* no focus yet: the new tab gets it */
            else if (t->focus >= i)
                t->focus++;
        }
        layout(h, t);
        InvalidateRect(h, NULL, TRUE);
        cc_event(EVENT_OBJECT_CREATE, h, i + 1);
        return i;
    }
    case TCM_GETITEMA: {
        TCITEMA *ti = (TCITEMA *)lp;
        if (!ti)
            return FALSE;
        if ((int)wp < 0 || (int)wp >= t->n) {
            /* the members asked for are cleared; the text is left alone */
            if (ti->mask & TCIF_PARAM)
                memset(&ti->lParam, 0, t->cbx);
            if (ti->mask & TCIF_IMAGE)
                ti->iImage = 0;
            if (ti->mask & TCIF_STATE)
                ti->dwState = 0;
            return FALSE;
        }
        struct item *it = &t->it[wp];
        if ((ti->mask & TCIF_TEXT) && ti->pszText && ti->cchTextMax > 0)
            strncpy_(ti->pszText, it->text ? it->text : "", (unsigned)ti->cchTextMax);
        if (ti->mask & TCIF_IMAGE)
            ti->iImage = it->image;
        if (ti->mask & TCIF_PARAM)
            get_data(t, it, ti);
        if (ti->mask & TCIF_STATE)
            ti->dwState = (it->state | ((int)wp == t->sel ? TCIS_BUTTONPRESSED : 0)) & ti->dwStateMask;
        return TRUE;
    }
    case TCM_SETITEMA:
        if (!lp || (int)wp < 0 || (int)wp >= t->n)
            return FALSE;
        set_item(t, &t->it[wp], (const TCITEMA *)lp);
        layout(h, t);
        InvalidateRect(h, NULL, TRUE);
        return TRUE;
    case TCM_DELETEITEM: {
        int i = (int)wp;
        if (i < 0 || i >= t->n)
            return FALSE;
        cc_event(EVENT_OBJECT_DESTROY, h, i + 1);
        if (!ALIVE() || i >= t->n)
            return FALSE;
        t->press = -1;
        mem_free(t->it[i].text);
        mem_free(t->it[i].ext);
        memmove(&t->it[i], &t->it[i + 1], (t->n - i - 1) * sizeof *t->it);
        t->n--;
        if (t->sel == i)
            t->sel = -1;                /* nothing is selected after that */
        else if (t->sel > i)
            t->sel--;
        if (t->focus == i)
            t->focus = -1;
        else if (t->focus > i)
            t->focus--;
        if (t->first >= t->n)
            t->first = 0;
        layout(h, t);
        InvalidateRect(h, NULL, TRUE);
        return TRUE;
    }
    case TCM_DELETEALLITEMS:
        for (int i = 0; i < t->n; i++)
            mem_free(t->it[i].text), mem_free(t->it[i].ext);
        t->n = 0;
        t->sel = t->focus = t->press = -1;
        t->first = 0;
        layout(h, t);
        InvalidateRect(h, NULL, TRUE);
        return TRUE;
    case TCM_GETITEMRECT:
        if ((int)wp < 0 || (int)wp >= t->n || !lp)
            return FALSE;
        *(RECT *)lp = t->it[wp].r;
        return TRUE;
    case TCM_GETCURSEL:
        return t->sel;
    case TCM_SETCURSEL: {
        int o = t->sel, i = (int)wp;
        if (i >= t->n)
            return -1;
        if (i < 0) {
            t->sel = -1;
            if (!keeps_focus(h))
                t->focus = -1;
            InvalidateRect(h, NULL, TRUE);
            if (o >= 0)
                sel_event(h, t);
            return o;
        }
        t->sel = i;
        if (t->focus < 0 || !keeps_focus(h))
            t->focus = i;
        make_visible(h, t, t->sel);
        layout(h, t);
        InvalidateRect(h, NULL, TRUE);
        if (i != o)
            sel_event(h, t);
        return o;
    }
    case TCM_GETCURFOCUS:
        return t->focus;
    case TCM_SETCURFOCUS:
        set_focus(h, t, (int)wp);
        return 0;
    case TCM_HITTEST: {
        TCHITTESTINFO *hi = (TCHITTESTINFO *)lp;
        if (!hi)
            return -1;
        int i = hit(t, hi->pt.x, hi->pt.y);
        hi->flags = i < 0 ? TCHT_NOWHERE : TCHT_ONITEM;
        return i;
    }
    case TCM_ADJUSTRECT: {
        RECT *r = (RECT *)lp;
        if (!r)
            return -1;
        /* the display area: 2 pixels inside the page's 2-pixel frame, below the tabs */
        int top = t->n ? tabs_bottom(h, t) + 2 : 4, d = wp ? -1 : 1;
        r->left += 4 * d;
        r->right -= 4 * d;
        r->bottom -= 4 * d;
        r->top += top * d;
        return 0;
    }
    case TCM_SETITEMSIZE: {
        LRESULT o = MAKELONG(t->fixw, t->fixh ? t->fixh : t->rowh);
        t->fixw = LOWORD(lp);
        t->fixh = HIWORD(lp);
        layout(h, t);
        InvalidateRect(h, NULL, TRUE);
        return o;
    }
    case TCM_SETPADDING:
        t->padx = LOWORD(lp);
        t->pady = HIWORD(lp);
        layout(h, t);
        return 0;
    case TCM_GETROWCOUNT:
        return t->rows;
    case TCM_GETTOOLTIPS:
        return (LRESULT)t->tips;
    case TCM_SETTOOLTIPS:
        t->tips = (HWND)wp;
        return 0;
    case TCM_SETITEMEXTRA:
        /* only before the first item */
        if ((int)wp < 0 || t->n)
            return FALSE;
        t->cbx = (int)wp;
        return TRUE;
    case TCM_REMOVEIMAGE: {
        int img = (int)wp;
        if (t->il)
            ImageList_Remove(t->il, img);
        for (int i = 0; i < t->n; i++) {
            if (t->it[i].image == img)
                t->it[i].image = -1;
            else if (t->it[i].image > img)
                t->it[i].image--;
        }
        layout(h, t);
        InvalidateRect(h, NULL, TRUE);
        return 0;
    }
    case TCM_SETEXTENDEDSTYLE: {
        DWORD o = t->exstyle, mask = wp ? (DWORD)wp : ~0u;
        t->exstyle = (t->exstyle & ~mask) | ((DWORD)lp & mask);
        return o;
    }
    case TCM_GETEXTENDEDSTYLE:
        return t->exstyle;
    case CCM_SETUNICODEFORMAT: {
        int o = t->unicode;
        t->unicode = wp != 0;
        return o;
    }
    case CCM_GETUNICODEFORMAT:
        return t->unicode;
    case TCM_DESELECTALL:       /* wParam: all but the selected one */
        if (!wp && t->sel >= 0 && (GetWindowLongA(h, GWL_STYLE) & TCS_BUTTONS)) {
            t->sel = t->focus = -1;
            InvalidateRect(h, NULL, TRUE);
            tnotify(h, TCN_SELCHANGE, NULL);
            if (ALIVE())
                sel_event(h, t);
        }
        return 0;
    case TCM_HIGHLIGHTITEM:
        return 0;
    case TCM_SETMINTABWIDTH: {
        int o = t->minw;
        t->minw = (int)lp;
        layout(h, t);
        InvalidateRect(h, NULL, TRUE);
        return o;
    }
    }
    return DefWindowProcA(h, m, wp, lp);
}
