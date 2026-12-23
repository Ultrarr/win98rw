/* USER32.DLL for win98rw: the LISTBOX control.
 *
 * One, several (LBS_MULTIPLESEL) or a range of items (LBS_EXTENDEDSEL)
 * selected, sorting, item data, owner-drawn items of one height or of
 * their own, columns (LBS_MULTICOLUMN), a horizontal extent and both
 * scroll bars. The states, notifications, sizes and drawing messages are
 * the ones Windows 98 SE gives (docs/testing/win32.md, "List boxes and
 * combo boxes"). The list of a combo box is this control too (combo.c).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

struct item {
    char *s;                        /* NULL: the list keeps no strings, only data */
    DWORD data;
    unsigned char sel;              /* multiple selection only */
    unsigned char h;                /* LBS_OWNERDRAWVARIABLE */
};
enum { ONE, MULTIPLE, EXTENDED };       /* mode */
enum { STRINGS, SAME, VARIABLE };        /* od: not owner-drawn; items of one height, of their own */
struct lb {
    struct item *it;
    int n, cap;
    int cur;                        /* the selected item of a single selection, -1: none */
    int caret, anchor, top;
    /* what the styles said when it was made: later changes count for nothing */
    int mode, od, strings, columns;
    int vs, hs;                     /* made with WS_VSCROLL, WS_HSCROLL: the bars come and go */
    int lh;                         /* item height (not LBS_OWNERDRAWVARIABLE) */
    int cw, colw;                   /* average character, column */
    int extent, xoff;
    int focus, shown;               /* the caret is wanted, is drawn */
    int noredraw, dirty;            /* WM_SETREDRAW FALSE, and something changed since */
    int drag, drag_ctrl, drag_val;  /* the button is down */
    POINT drag_at;
    int add;                        /* Shift+F8: the keys move the caret only */
    LCID locale;
    int *tabs, ntabs;
    HFONT font;
};
#define DRAG_TIMER 0xFFF1
#define DRAG_MS 60

static struct lb *L(struct wnd *w) { return (struct lb *)w->ctl; }
/* who gets WM_DRAWITEM and its like: the parent, or a popup's owner (the
 * COMBOBOX of a drop-down list) */
static struct wnd *drawer(struct wnd *w) { return w->parent && w->parent != desktop ? w->parent : w->owner; }

static void notify(struct wnd *w, int code)
{
    struct wnd *p = drawer(w);
    if (p && (w->style & LBS_NOTIFY))
        SendMessageA(p->h, WM_COMMAND, MAKEWPARAM((u32)w->menu & 0xFFFF, code), (LPARAM)w->h);
}

/* ---------------------------------------------------------------- places */

static int width(struct wnd *w) { return w->cr.right - w->cr.left; }
static int height(struct wnd *w) { return w->cr.bottom - w->cr.top; }
static int rows(struct wnd *w) { return imax(height(w) / L(w)->lh, 1); }        /* of a column */
static int cols(struct wnd *w) { return imax(width(w) / L(w)->colw, 1); }       /* whole ones seen */
static int all_cols(struct wnd *w) { return (L(w)->n + rows(w) - 1) / rows(w); }
static int item_h(struct lb *l, int i) { return l->od != VARIABLE ? l->lh : i >= 0 && i < l->n ? l->it[i].h : 0; }

static void item_rect(struct wnd *w, int i, RECT *r)
{
    struct lb *l = L(w);
    if (l->columns) {
        int n = rows(w), d = i - l->top, c = d >= 0 ? d / n : -((n - 1 - d) / n);
        rc_set(r, c * l->colw, (d - c * n) * l->lh, (c + 1) * l->colw, (d - c * n + 1) * l->lh);
        return;
    }
    int y = 0;
    if (l->od != VARIABLE)
        y = (i - l->top) * l->lh;
    else {
        for (int k = l->top; k < i; k++) y += item_h(l, k);
        for (int k = l->top - 1; k >= i; k--) y -= item_h(l, k);
    }
    rc_set(r, 0, y, width(w) + l->xoff, y + item_h(l, i));
}

/* the first item of a page that ends with item i */
static int page_to(struct wnd *w, int i)
{
    struct lb *l = L(w);
    if (l->columns)
        return imax(i / rows(w) - cols(w) + 1, 0) * rows(w);
    if (l->od != VARIABLE)
        return imax(i - rows(w) + 1, 0);
    int y = item_h(l, i);
    while (i > 0 && (y += item_h(l, i - 1)) <= height(w))
        i--;
    return imax(i, 0);
}
/* the last item of a page that starts with item i */
static int page_from(struct wnd *w, int i)
{
    struct lb *l = L(w);
    if (l->columns)
        return i + rows(w) * cols(w) - 1;
    if (l->od != VARIABLE)
        return i + rows(w) - 1;
    int y = item_h(l, i);
    while (i < l->n - 1 && (y += item_h(l, i + 1)) <= height(w))
        i++;
    return i;
}
static int max_top(struct wnd *w)
{
    struct lb *l = L(w);
    return l->n ? page_to(w, l->n - 1) : 0;
}

/* the item at a client point; one outside gives the nearest seen and *out */
static int item_at(struct wnd *w, int x, int y, int *out)
{
    struct lb *l = L(w);
    int i, cx = width(w), cy = height(w);
    *out = x < 0 || y < 0 || x >= cx || y >= cy;
    x = imax(imin(x, cx - 1), 0);
    y = imax(imin(y, cy - 1), 0);
    if (l->columns) {
        if (y / l->lh >= rows(w))
            *out = 1;
        i = l->top + x / l->colw * rows(w) + imin(y / l->lh, rows(w) - 1);
    } else if (l->od != VARIABLE)
        i = l->top + y / l->lh;
    else
        for (i = l->top; i < l->n && (y -= item_h(l, i)) >= 0; i++) ;
    if (i >= l->n) {
        *out = 1;
        i = l->n - 1;
    }
    return imax(i, 0);
}

int list_item_at(struct wnd *w, int x, int y)
{
    int out, i = item_at(w, x, y, &out);
    return out || !L(w)->n ? -1 : i;
}

/* ---------------------------------------------------------------- drawing */

static int in_drag(struct lb *l, int i) { return i >= imin(l->anchor, l->caret) && i <= imax(l->anchor, l->caret); }
/* is it shown selected; while the mouse draws a range, before the button is up */
static int selected(struct lb *l, int i)
{
    if (l->mode == ONE)
        return i == l->cur;
    if (l->drag && l->mode == EXTENDED) {
        if (in_drag(l, i)) return l->drag_val;
        if (!l->drag_ctrl) return 0;
    }
    return l->it[i].sel;
}

/* what the parent says about colours; the background */
static HBRUSH colours(struct wnd *w, HDC dc)
{
    struct wnd *p = drawer(w);
    HBRUSH bg = (HBRUSH)SendMessageA(p ? p->h : w->h, WM_CTLCOLORLISTBOX, (WPARAM)dc, (LPARAM)w->h);
    return bg ? bg : (HBRUSH)DefWindowProcA(w->h, WM_CTLCOLORLISTBOX, (WPARAM)dc, (LPARAM)w->h);
}

/* one item, for ODA_*; bg: NULL with ODA_FOCUS of a list we draw */
static void draw_item(struct wnd *w, HDC dc, int i, UINT action, int caret, HBRUSH bg)
{
    struct lb *l = L(w);
    RECT r;
    int real = i >= 0 && i < l->n, sel = real && selected(l, i);
    item_rect(w, real ? i : 0, &r);
    if (l->od) {
        struct wnd *p = drawer(w);
        if (!real)
            r.bottom = r.top + l->lh;
        DRAWITEMSTRUCT di = { ODT_LISTBOX, (UINT)(u32)w->menu, real ? (UINT)i : (UINT)-1, action,
                              (sel ? ODS_SELECTED : 0) | (caret ? ODS_FOCUS : 0) | (w->style & WS_DISABLED ? ODS_DISABLED : 0),
                              w->h, dc, r, real ? l->it[i].data : 0 };
        if (p)
            SendMessageA(p->h, WM_DRAWITEM, di.CtlID, (LPARAM)&di);
        return;
    }
    if (action == ODA_FOCUS) {
        SetBkColor(dc, RGB(255, 255, 255));
        SetTextColor(dc, 0);
        DrawFocusRect(dc, &r);
        return;
    }
    COLORREF tc = GetTextColor(dc), bc = GetBkColor(dc);
    if (sel) {
        FillRect(dc, &r, sysbrush(COLOR_HIGHLIGHT));
        SetBkColor(dc, syscolor(COLOR_HIGHLIGHT));
        SetTextColor(dc, syscolor(COLOR_HIGHLIGHTTEXT));
    } else {
        FillRect(dc, &r, bg);
        if (w->style & WS_DISABLED)
            SetTextColor(dc, syscolor(COLOR_GRAYTEXT));
    }
    const char *s = l->it[i].s;
    if (s && *s) {
        int x = r.left + (l->columns ? 0 : 2), n = (int)strlen(s);
        if (w->style & LBS_USETABSTOPS) {
            int def = 32 * l->cw / 4;
            TabbedTextOutA(dc, x, r.top, s, n, l->ntabs ? l->ntabs : 1, l->ntabs ? l->tabs : &def, r.left);
        } else
            ExtTextOutA(dc, x, r.top, ETO_CLIPPED, &r, s, (UINT)n, NULL);
    }
    SetTextColor(dc, tc);
    SetBkColor(dc, bc);
}

/* can it be drawn on now; if not, it is drawn whole later */
static int can_draw(struct wnd *w)
{
    struct lb *l = L(w);
    if (l->noredraw) {
        l->dirty = 1;
        return 0;
    }
    return visible_chain(w);
}

/* outside WM_PAINT */
static void draw_now(struct wnd *w, int i, UINT action, int caret)
{
    struct lb *l = L(w);
    HDC dc;
    if (!can_draw(w) || !(dc = GetDC(w->h)))
        return;
    HFONT of = SelectObject(dc, ctl_font(l->font));
    if (l->xoff)
        SetViewportOrgEx(dc, -l->xoff, 0, NULL);
    draw_item(w, dc, i, action, caret, l->od || action != ODA_FOCUS ? colours(w, dc) : NULL);
    SelectObject(dc, of);
    ReleaseDC(w->h, dc);
}

/* The caret (the focus rectangle) is off while anything under it moves. */
static void caret_off(struct wnd *w)
{
    struct lb *l = L(w);
    if (l->shown) {
        l->shown = 0;
        draw_now(w, l->caret, ODA_FOCUS, 0);
    }
}
static void caret_on(struct wnd *w)
{
    struct lb *l = L(w);
    if (l->focus && !l->shown) {
        l->shown = 1;
        draw_now(w, l->caret, ODA_FOCUS, 1);
    }
}
void list_caret(struct wnd *w, int on)
{
    if (!on)
        caret_off(w);
    L(w)->focus = on;
    caret_on(w);
}

static void redraw(struct wnd *w, const RECT *r)
{
    if (L(w)->noredraw)
        L(w)->dirty = 1;
    else
        InvalidateRect(w->h, r, FALSE);
}

static void paint(struct wnd *w, HDC dc, const RECT *upd)
{
    struct lb *l = L(w);
    RECT cr, r, x;
    rc_set(&cr, 0, 0, width(w) + l->xoff, height(w));
    HFONT of = SelectObject(dc, ctl_font(l->font));
    HBRUSH bg = colours(w, dc);
    if (l->xoff)
        SetViewportOrgEx(dc, -l->xoff, 0, NULL);
    RECT u = *upd;
    OffsetRect(&u, l->xoff, 0);
    if (l->od || l->columns)            /* else each item covers its own */
        FillRect(dc, &u, bg);
    if (l->shown && l->od)
        draw_item(w, dc, l->caret, ODA_FOCUS, 0, bg);
    int caret = l->shown;
    l->shown = 0;
    int i = l->top;
    COLORREF tc = GetTextColor(dc), bc = GetBkColor(dc);
    for (rc_set(&r, 0, 0, 0, 0); i < l->n; i++) {
        item_rect(w, i, &r);
        if (l->columns ? r.left >= cr.right : r.top >= cr.bottom)
            break;
        if (!IntersectRect(&x, &r, &u))
            continue;
        SetTextColor(dc, tc);
        SetBkColor(dc, bc);
        draw_item(w, dc, i, ODA_DRAWENTIRE, 0, bg);
    }
    if (!l->od && !l->columns) {
        r = cr;
        if (i == l->n) {
            if (l->n > l->top) {
                item_rect(w, l->n - 1, &x);
                r.top = x.bottom;
            }
            if (r.top < r.bottom)
                FillRect(dc, &r, bg);
        }
    }
    if (caret) {
        l->shown = 1;
        draw_item(w, dc, l->caret, ODA_FOCUS, 1, bg);
    }
    SelectObject(dc, of);
}

/* ---------------------------------------------------------------- scrolling */

static void set_bar(struct wnd *w, int bar, int max, int page, int pos)
{
    SCROLLINFO si = { sizeof si, SIF_ALL, 0, 0, 0, 0, 0 };
    max = imax(max, 0);
    if (!(w->style & LBS_DISABLENOSCROLL) && GetScrollInfo(w->h, bar, &si) &&
        !si.nMin && si.nMax == max && (int)si.nPage == page && si.nPos == pos)
        return;                         /* columns do not grow with every item */
    si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS | (w->style & LBS_DISABLENOSCROLL ? SIF_DISABLENOSCROLL : 0);
    si.nMin = 0;
    si.nMax = max;
    si.nPage = (UINT)page;
    si.nPos = pos;
    SetScrollInfo(w->h, bar, &si, TRUE);
}

/* The bars follow the items. A bar that comes or goes changes the client
 * area, and WM_SIZE comes back here. */
static void bars(struct wnd *w)
{
    struct lb *l = L(w);
    if (l->noredraw) {
        l->dirty = 1;
        return;
    }
    if (l->vs)
        set_bar(w, SB_VERT, l->n - 1, l->od == VARIABLE ? imax(l->n - max_top(w), 1) : rows(w), l->top);
    if (l->hs && l->columns)
        set_bar(w, SB_HORZ, all_cols(w) - 1, cols(w), l->top / rows(w));
    else if (l->hs)
        set_bar(w, SB_HORZ, l->extent - 1, width(w), l->xoff);
}

/* moves what is seen by (dx, dy) and draws what comes into view */
static void shift(struct wnd *w, int dx, int dy)
{
    if (!can_draw(w))
        return;
    if (!w->upd.n && iabs(dx) < width(w) && iabs(dy) < height(w))
        ScrollWindowEx(w->h, dx, dy, NULL, NULL, NULL, NULL, SW_INVALIDATE);
    else
        InvalidateRect(w->h, NULL, FALSE);
    UpdateWindow(w->h);
}

static void set_top(struct wnd *w, int t)
{
    struct lb *l = L(w);
    if (l->columns)
        t -= t % rows(w);
    t = imax(imin(t, max_top(w)), 0);
    if (t == l->top)
        return;
    RECT a;
    caret_off(w);
    item_rect(w, t, &a);
    l->top = t;
    shift(w, -a.left, -a.top);
    bars(w);
    caret_on(w);
}

static void set_xoff(struct wnd *w, int x)
{
    struct lb *l = L(w);
    x = imax(imin(x, l->extent - width(w)), 0);
    if (x == l->xoff)
        return;
    caret_off(w);
    int d = l->xoff - x;
    l->xoff = x;
    shift(w, d, 0);
    bars(w);
    caret_on(w);
}

static void into_view(struct wnd *w, int i)
{
    struct lb *l = L(w);
    if (i < 0 || i >= l->n)
        return;
    if (i < l->top)
        set_top(w, i);
    else if (page_to(w, i) > l->top)
        set_top(w, page_to(w, i));
}

/* whole items only, unless the program has its own idea */
static void whole_items(struct wnd *w)
{
    struct lb *l = L(w);
    if ((w->style & LBS_NOINTEGRALHEIGHT) || l->od == VARIABLE)
        return;
    int over = (height(w) + (w->style & WS_HSCROLL ? GetSystemMetrics(SM_CYHSCROLL) : 0)) % l->lh;
    if (over)
        SetWindowPos(w->h, NULL, 0, 0, w->wr.right - w->wr.left, w->wr.bottom - w->wr.top - over,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

static void scroll(struct wnd *w, int bar, int code, int pos)
{
    struct lb *l = L(w);
    int t = l->top, line = l->columns ? rows(w) : 1;
    if (bar == SB_HORZ && !l->columns) {
        int x = l->xoff, page = width(w) * 2 / 3;
        switch (code) {
        case SB_LINELEFT: x -= l->cw; break;
        case SB_LINERIGHT: x += l->cw; break;
        case SB_PAGELEFT: x -= page; break;
        case SB_PAGERIGHT: x += page; break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: x = pos; break;
        case SB_LEFT: x = 0; break;
        case SB_RIGHT: x = l->extent; break;
        default: return;
        }
        if (l->hs)
            set_xoff(w, x);
        return;
    }
    if ((bar == SB_HORZ) != l->columns)
        return;
    switch (code) {
    case SB_LINEUP: t -= line; break;
    case SB_LINEDOWN: t += line; break;
    case SB_PAGEUP: t = l->columns ? t - line * cols(w) : imin(page_to(w, t), t - 1); break;
    case SB_PAGEDOWN: t = l->columns ? t + line * cols(w) : imax(page_from(w, t), t + 1); break;
    case SB_THUMBTRACK: case SB_THUMBPOSITION: t = pos * line; break;
    case SB_TOP: t = 0; break;
    case SB_BOTTOM: t = l->n; break;
    default: return;
    }
    set_top(w, t);
}

/* ---------------------------------------------------------------- selection */

/* A change of the selection: the caret off, the change, the items that
 * look different drawn, the caret in view and on again. */
struct was { int top, n; unsigned char sel[1024]; };

static void change(struct wnd *w, struct was *o)
{
    struct lb *l = L(w);
    caret_off(w);
    o->top = l->top;
    int last = l->top;
    if (l->columns)
        last += rows(w) * (cols(w) + 1);
    else if (l->od == VARIABLE)
        last = page_from(w, l->top) + 2;
    else
        last += rows(w) + 1;
    o->n = imin(imin(last, l->n) - l->top, (int)sizeof o->sel);
    for (int i = 0; i < o->n; i++)
        o->sel[i] = (unsigned char)selected(l, l->top + i);
}
static void changed(struct wnd *w, struct was *o, int view)
{
    struct lb *l = L(w);
    if (can_draw(w))
        for (int on = 0; on < 2; on++)          /* first what is not selected any more */
            for (int i = 0; i < o->n && o->top + i < l->n; i++)
                if (o->sel[i] != on && selected(l, o->top + i) == on) {
                    RECT r;
                    item_rect(w, o->top + i, &r);
                    if (r.top < height(w) && r.left < width(w) + l->xoff)
                        draw_now(w, o->top + i, ODA_SELECT, 0);
                }
    if (view)
        into_view(w, l->caret);
    caret_on(w);
}

static void select_all(struct lb *l, int on)
{
    for (int i = 0; i < l->n; i++) l->it[i].sel = (unsigned char)on;
}
static void select_range(struct lb *l, int a, int b, int on)
{
    for (int i = imax(imin(a, b), 0); i <= imin(imax(a, b), l->n - 1); i++) l->it[i].sel = (unsigned char)on;
}

/* the mouse's range becomes the selection */
static void drag_done(struct wnd *w)
{
    struct lb *l = L(w);
    if (l->mode == EXTENDED) {
        caret_off(w);
        for (int i = 0; i < l->n; i++) l->it[i].sel = (unsigned char)selected(l, i);
        l->drag = 0;
        caret_on(w);
    }
    l->drag = 0;
    KillTimer(w->h, DRAG_TIMER);
}

static void press(struct wnd *w, int i)
{
    struct lb *l = L(w);
    int ctrl = GetKeyState(VK_CONTROL) < 0, shift_ = GetKeyState(VK_SHIFT) < 0;
    struct was o;
    change(w, &o);
    l->drag_ctrl = l->drag_val = 0;
    if (l->mode == ONE)
        l->cur = l->anchor = i;
    else if (l->mode == MULTIPLE) {
        l->it[i].sel ^= 1;
        l->anchor = i;
    } else {
        if (l->anchor < 0)
            l->anchor = l->caret;
        l->drag_ctrl = ctrl;
        l->drag_val = 1;
        if (!ctrl)
            select_all(l, 0);
        else if (shift_)
            select_range(l, l->anchor, l->caret, 0);
        if (shift_)
            select_range(l, l->anchor, i, 1);
        else {
            l->drag_val = l->it[i].sel = ctrl ? !l->it[i].sel : 1;
            l->anchor = i;
        }
    }
    l->caret = i;
    changed(w, &o, 1);
}

/* the pointer with the button down: outside, the list scrolls by a line */
static void drag_to(struct wnd *w, int x, int y)
{
    struct lb *l = L(w);
    int i, out, cy = height(w);
    l->drag_at.x = x;
    l->drag_at.y = y;
    if (!l->n)
        return;
    if (l->columns) {
        if (x < 0) set_top(w, l->top - rows(w));
        else if (x >= width(w)) set_top(w, l->top + rows(w));
        i = item_at(w, x, y, &out);
    } else if (y < 0) {
        set_top(w, l->top - 1);
        i = l->top;
    } else if (y >= cy) {
        set_top(w, l->top + 1);
        i = imin(page_from(w, l->top) + 1, l->n - 1);
    } else
        i = item_at(w, 0, y, &out);
    if (i == l->caret)
        return;
    struct was o;
    change(w, &o);
    l->caret = i;
    if (l->mode == ONE)
        l->cur = l->anchor = i;
    changed(w, &o, 0);
}

/* The list of a combo box, for combo.c: the pointer is on item i; the
 * button is down and the pointer at (x, y), or it is up. */
void list_point(struct wnd *w, int i)
{
    struct lb *l = L(w);
    struct was o;
    change(w, &o);
    l->caret = l->cur = l->anchor = i;
    changed(w, &o, 0);
}
int list_dragged(struct wnd *w) { return w && L(w)->drag; }
void list_drag(struct wnd *w, int down, int x, int y)
{
    if (down) {
        if (!L(w)->drag) {
            L(w)->drag = 1;
            SetTimer(w->h, DRAG_TIMER, DRAG_MS, NULL);
        }
        drag_to(w, x, y);
    } else if (list_dragged(w))
        drag_done(w);
}
void list_drag_timer(struct wnd *w)
{
    struct lb *l = L(w);
    if (l->drag && (l->columns ? l->drag_at.x < 0 || l->drag_at.x >= width(w) : l->drag_at.y < 0 || l->drag_at.y >= height(w)))
        drag_to(w, l->drag_at.x, l->drag_at.y);
}

/* WinEvents: item i (0: the first) has the focus and the selection became
 * what how says; a combo box's list speaks only when the list closes */
static void tell_item(struct wnd *w, int i, int how)
{
    HWND h = w->h;
    if (!ev_hooks || (w->style & LBS_COMBOBOX))
        return;
    if (how != EVENT_OBJECT_SELECTIONREMOVE)
        ev(EVENT_OBJECT_FOCUS, h, OBJID_CLIENT, i + 1);
    if (how)
        ev((DWORD)how, h, OBJID_CLIENT, how == EVENT_OBJECT_SELECTIONWITHIN ? 0 : i + 1);
}
/* the same after a key or a click on i */
static void tell_picked(struct wnd *w, int i, int range)
{
    struct lb *l = L(w);
    if (i >= 0 && i < l->n)
        tell_item(w, i, range ? EVENT_OBJECT_SELECTIONWITHIN : l->mode == ONE || l->it[i].sel ? EVENT_OBJECT_SELECTION :
                  EVENT_OBJECT_SELECTIONREMOVE);
}

/* a key moves the caret to item i; told: LBN_SELCHANGE even if it stays */
static void key_to(struct wnd *w, int i, int told)
{
    struct lb *l = L(w);
    struct was o;
    if (i < 0 || i >= l->n || (l->mode == ONE && i == l->cur && !told))
        return;
    if (l->od) {                        /* the program sees the caret go first */
        caret_off(w);
        l->caret = i;
        caret_on(w);
    }
    change(w, &o);
    l->caret = i;
    if (l->mode == ONE)
        l->cur = l->anchor = i;
    else if (l->mode == EXTENDED) {
        int shift_ = GetKeyState(VK_SHIFT) < 0;
        if (!l->add)
            select_all(l, 0);
        if (shift_)
            select_range(l, imax(l->anchor, 0), i, 1);
        else if (!l->add) {
            l->it[i].sel = 1;
            l->anchor = i;
        }
    }
    changed(w, &o, 1);
    HWND h = w->h;
    tell_picked(w, i, l->mode == EXTENDED && GetKeyState(VK_SHIFT) < 0);
    if (W(h))
        notify(w, LBN_SELCHANGE);
}

static void key(struct wnd *w, int vk)
{
    struct lb *l = L(w);
    HWND h = w->h;
    struct was o;
    int none = l->mode == ONE && l->cur < 0;    /* the first key selects the caret's item */
    int i = l->caret, line = l->columns ? rows(w) : 1, ctrl = GetKeyState(VK_CONTROL) < 0;
    if (w->style & LBS_WANTKEYBOARDINPUT) {
        struct wnd *p = drawer(w);
        int r = p ? (int)SendMessageA(p->h, WM_VKEYTOITEM, MAKEWPARAM(vk, l->caret), (LPARAM)w->h) : -1;
        if (r != -1) {
            key_to(w, r, 1);
            return;
        }
    }
    if (!l->n)
        return;
    switch (vk) {
    case VK_LEFT: case VK_RIGHT:
        if (l->hs && !l->columns)
            return;
        if (l->columns) {
            int to = vk == VK_LEFT ? i - line : i + line;
            i = to < 0 || to >= l->n ? i : to;
            break;
        }
        /* fall through */
    case VK_UP: case VK_DOWN:
        if (!none)
            i += vk == VK_UP || vk == VK_LEFT ? -1 : 1;
        break;
    case VK_PRIOR: i = l->columns ? i - line * cols(w) + 1 : imin(page_to(w, i), i - 1); break;
    case VK_NEXT: i = l->columns ? i + line * cols(w) - 1 : imax(page_from(w, i), i + 1); break;
    case VK_HOME: i = 0; break;
    case VK_END: i = l->n - 1; break;
    case VK_SPACE:
        if (l->mode == ONE)
            return;
        if (l->mode == EXTENDED && !l->add)
            break;
        change(w, &o);
        l->it[i].sel ^= 1;
        l->anchor = i;
        changed(w, &o, 1);
        tell_picked(w, i, 0);
        if (W(h))
            notify(w, LBN_SELCHANGE);
        return;
    case VK_F8:
        if (GetKeyState(VK_SHIFT) < 0)
            l->add = !l->add;
        return;
    case VK_OEM_2: case VK_OEM_5:       /* Ctrl+/ all, Ctrl+\ only the caret's */
        if (l->mode != EXTENDED || !ctrl)
            return;
        change(w, &o);
        select_all(l, vk == VK_OEM_2);
        l->it[i].sel = 1;
        changed(w, &o, 1);
        ev(EVENT_OBJECT_SELECTIONWITHIN, h, OBJID_CLIENT, 0);
        if (W(h))
            notify(w, LBN_SELCHANGE);
        return;
    default:
        return;
    }
    key_to(w, imax(imin(i, l->n - 1), 0), 0);
}

/* ---------------------------------------------------------------- items */

/* "[dir]" and "[-c-]" come after all other names */
static int order(struct lb *l, const char *a, const char *b)
{
    if ((*a == '[') != (*b == '['))
        return *a == '[' ? 1 : -1;
    return CompareStringA(l->locale, NORM_IGNORECASE, a, -1, b, -1) - 2;
}

/* WM_COMPAREITEM: item i (-1: not in the list yet) against another */
static int ask_order(struct wnd *w, int i, DWORD di, int j, DWORD dj)
{
    struct wnd *p = drawer(w);
    COMPAREITEMSTRUCT c = { ODT_LISTBOX, (UINT)(u32)w->menu, w->h, (UINT)i, di, (UINT)j, dj, L(w)->locale };
    return p ? (int)SendMessageA(p->h, WM_COMPAREITEM, c.CtlID, (LPARAM)&c) : 0;
}

/* where LBS_SORT puts it: before the ones equal to it */
static int sorted_pos(struct wnd *w, const char *s)
{
    struct lb *l = L(w);
    int lo = 0, hi = l->n - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        int c = l->strings ? order(l, l->it[mid].s, s) : ask_order(w, mid, l->it[mid].data, -1, (DWORD)s);
        if (c < 0) lo = mid + 1;
        else hi = mid - 1;
    }
    return lo;
}

static int room(struct lb *l, int cap)
{
    if (cap <= l->cap)
        return 1;
    struct item *n = mem_alloc((unsigned)cap * sizeof *n);
    if (!n)
        return 0;
    if (l->it)
        memcpy(n, l->it, (unsigned)l->n * sizeof *n);
    mem_free(l->it);
    l->it = n;
    l->cap = cap;
    return 1;
}

/* WM_MEASUREITEM for item i of LBS_OWNERDRAWVARIABLE */
static void measure(struct wnd *w, int i, ULONG_PTR data)
{
    struct lb *l = L(w);
    struct wnd *p = drawer(w);
    MEASUREITEMSTRUCT mi = { ODT_LISTBOX, (UINT)(u32)w->menu, (UINT)i, 0, (UINT)l->lh, data };
    if (!p)
        return;
    SendMessageA(p->h, WM_MEASUREITEM, mi.CtlID, (LPARAM)&mi);
    if (i < l->n)
        l->it[i].h = (unsigned char)imin((int)mi.itemHeight, 255);
}

static int insert(struct wnd *w, int at, const char *s)
{
    struct lb *l = L(w);
    if (l->n == l->cap && !room(l, l->cap ? l->cap * 2 : 32))
        return LB_ERRSPACE;
    char *copy = NULL;
    if (l->strings) {
        if (!s)
            s = "";
        unsigned len = strlen(s);
        copy = mem_alloc(len + 1);
        if (!copy)
            return LB_ERRSPACE;
        memcpy(copy, s, len);
    }
    int last = at == l->n;
    memmove(&l->it[at + 1], &l->it[at], (unsigned)(l->n - at) * sizeof *l->it);
    struct item *it = &l->it[at];
    it->s = copy;
    it->data = copy ? 0 : (DWORD)s;
    it->sel = 0;
    it->h = (unsigned char)l->lh;
    l->n++;
    if (l->cur >= at)
        l->cur++;
    if (l->od == VARIABLE)
        measure(w, at, copy ? (ULONG_PTR)copy : it->data);
    if (l->noredraw)
        l->dirty = 1;
    else {
        RECT r;
        item_rect(w, at, &r);
        if (r.top < height(w) && r.left < width(w) + l->xoff) {
            if (l->columns || !last)
                redraw(w, NULL);
            else {
                OffsetRect(&r, -l->xoff, 0);
                redraw(w, &r);
            }
        }
        bars(w);
    }
    ev(EVENT_OBJECT_CREATE, w->h, OBJID_CLIENT, at + 1);
    return at;
}

/* WM_DELETEITEM, for items that have data */
static void tell_deleted(struct wnd *w, int i)
{
    struct lb *l = L(w);
    struct wnd *p = drawer(w);
    if (!l->it[i].data || !p)
        return;
    DELETEITEMSTRUCT d = { ODT_LISTBOX, (UINT)(u32)w->menu, (UINT)i, w->h, l->it[i].data };
    SendMessageA(p->h, WM_DELETEITEM, d.CtlID, (LPARAM)&d);
}

static void remove_all(struct wnd *w)
{
    struct lb *l = L(w);
    while (l->n) {
        tell_deleted(w, l->n - 1);
        if (l->n)
            mem_free(l->it[--l->n].s);
    }
    l->cur = -1;
    l->caret = l->top = l->drag = 0;
}

static void remove_at(struct wnd *w, int i)
{
    struct lb *l = L(w);
    tell_deleted(w, i);
    if (i >= l->n)
        return;
    RECT r;
    item_rect(w, i, &r);
    mem_free(l->it[i].s);
    l->n--;
    memmove(&l->it[i], &l->it[i + 1], (unsigned)(l->n - i) * sizeof *l->it);
    if (l->cur == i) l->cur = -1;
    else if (l->cur > i) l->cur--;
    caret_off(w);
    if (l->anchor >= i) l->anchor = -1;
    if (l->caret == i) l->caret--;
    l->caret = imax(imin(l->caret, l->n - 1), 0);
    if (r.top < height(w) && r.left < width(w) + l->xoff)
        redraw(w, NULL);
    into_view(w, l->caret);
    if (l->top > max_top(w))
        set_top(w, l->top);
    if (l->focus)
        l->shown = 1;                   /* drawn with the rest */
    if (l->n <= 1)
        redraw(w, NULL);
    bars(w);
    ev(EVENT_OBJECT_DESTROY, w->h, OBJID_CLIENT, i + 1);
}

/* LB_SETCOUNT: items without data at the end come or go */
static LRESULT set_count(struct wnd *w, int n)
{
    struct lb *l = L(w);
    if (!room(l, n))
        return LB_ERRSPACE;
    caret_off(w);
    for (; l->n < n; l->n++) {
        struct item *it = &l->it[l->n];
        memset(it, 0, sizeof *it);
        it->h = (unsigned char)l->lh;
        if (l->od == VARIABLE)
            measure(w, l->n, 0);
    }
    for (int i = 0; ev_hooks && i < n; i++)     /* on Windows 98 all of them are new */
        ev(EVENT_OBJECT_CREATE, w->h, OBJID_CLIENT, i + 1);
    l->n = n;
    if (l->cur >= n) l->cur = -1;
    if (l->anchor >= n) l->anchor = -1;
    l->caret = imax(imin(l->caret, n - 1), 0);
    l->top = imin(l->top, max_top(w));
    if (l->focus)
        l->shown = 1;                   /* drawn with the rest */
    redraw(w, NULL);
    bars(w);
    return 0;
}

static int fold(int c)
{
    c &= 0xFF;
    if (c < 0x80)
        return c >= 'A' && c <= 'Z' ? c | 32 : c;
    return (int)((u32)CharLowerA((LPSTR)(u32)c) & 0xFF);
}
static int begins(const char *t, const char *s)
{
    while (*s && fold(*t) == fold(*s)) t++, s++;
    return !*s;
}

/* the next item after `after` that is s, or begins with it; "dir" finds
 * "[dir]" and "c" finds "[-c-]" */
static int find(struct wnd *w, int after, const char *s, int exact)
{
    struct lb *l = L(w);
    if (!l->n)
        return LB_ERR;
    if (l->strings && (!s || !*s))
        return LB_ERR;
    if (after < -1 || after >= l->n)
        after = -1;
    int c0 = l->strings ? fold(*s) : 0;
    for (int k = 1; k <= l->n; k++) {
        int i = after + k;
        if (i >= l->n)
            i -= l->n;
        const char *t = l->it[i].s;
        if (!l->strings) {
            if (w->style & LBS_SORT ? !ask_order(w, -1, (DWORD)s, i, l->it[i].data) : l->it[i].data == (DWORD)s)
                return i;
        } else if (*t != *s && *t != '[' && fold(*t) != c0)
            continue;                   /* most of them */
        else if (exact) {
            if (!order(l, t, s))
                return i;
        } else if (begins(t, s) || (*t == '[' && *s != '[' && begins(t[1] == '-' ? t + 2 : t + 1, s)))
            return i;
    }
    return LB_ERR;
}

/* LB_SETCURSEL: item i, or none */
static void set_cur(struct wnd *w, int i)
{
    struct lb *l = L(w);
    struct was o;
    change(w, &o);
    l->cur = i;
    if (i >= 0)
        l->caret = i;
    changed(w, &o, i >= 0);
    if (i >= 0)
        tell_item(w, i, EVENT_OBJECT_SELECTION);
}

static void use_font(struct wnd *w, HFONT f)
{
    struct lb *l = L(w);
    static const char az[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
    TEXTMETRICA tm;
    SIZE z;
    l->font = f;
    HDC dc = GetDC(w->h);
    HFONT of = SelectObject(dc, ctl_font(f));
    GetTextMetricsA(dc, &tm);
    GetTextExtentPoint32A(dc, az, 52, &z);
    SelectObject(dc, of);
    ReleaseDC(w->h, dc);
    l->cw = imax((z.cx / 26 + 1) / 2, 1);
    if (!l->od)
        l->lh = imax(tm.tmHeight, 1);
}

static BOOL make(struct wnd *w)
{
    struct lb *l = mem_alloc(sizeof *l);
    if (!l)
        return FALSE;
    w->ctl = l;
    l->cur = l->anchor = -1;
    l->mode = w->style & LBS_NOSEL ? ONE : w->style & LBS_EXTENDEDSEL ? EXTENDED : w->style & LBS_MULTIPLESEL ? MULTIPLE : ONE;
    l->od = w->style & LBS_OWNERDRAWFIXED ? SAME : w->style & LBS_OWNERDRAWVARIABLE ? VARIABLE : STRINGS;
    l->strings = !l->od || (w->style & LBS_HASSTRINGS);
    l->columns = (w->style & LBS_MULTICOLUMN) != 0;
    l->hs = (w->style & WS_HSCROLL) != 0;
    l->vs = (w->style & WS_VSCROLL) && !l->columns;
    if (l->columns) {                   /* no vertical bar, but its place in the frame's data */
        w->style &= ~WS_VSCROLL;
        w->sbmade = 1;
    }
    l->locale = GetUserDefaultLCID();
    l->lh = 16;
    return TRUE;
}

/* WM_CREATE: the font and the item height */
static void start(struct wnd *w)
{
    struct lb *l = L(w);
    use_font(w, NULL);
    l->colw = 15 * l->cw;
    if (l->od) {
        TEXTMETRICA tm;
        HDC dc = GetDC(w->h);
        HFONT of = SelectObject(dc, ctl_font(NULL));
        GetTextMetricsA(dc, &tm);
        SelectObject(dc, of);
        ReleaseDC(w->h, dc);
        l->lh = tm.tmHeight;
    }
    if (l->od == SAME && drawer(w)) {
        MEASUREITEMSTRUCT mi = { ODT_LISTBOX, (UINT)(u32)w->menu, 0, 0, (UINT)l->lh, 0 };
        SendMessageA(drawer(w)->h, WM_MEASUREITEM, mi.CtlID, (LPARAM)&mi);
        l->lh = imax((int)mi.itemHeight, 1);
    }
    whole_items(w);
    bars(w);
}

/* what GetListBoxInfo tells: the items a column has room for */
int list_rows(struct wnd *w) { return L(w) ? rows(w) : 0; }

LRESULT WINAPI listbox_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct wnd *w = W(h);
    if (!w)
        return 0;
    struct lb *l = L(w);
    struct was o;
    if (!l && m != WM_NCCREATE)         /* after WM_NCDESTROY */
        return DefWindowProcA(h, m, wp, lp);
    LRESULT res;
    if ((w->style & LBS_COMBOBOX) && m != WM_NCCREATE && combo_list_message(w, m, wp, lp, &res))
        return res;
    int i = (int)wp, ok = m >= LB_ADDSTRING && m < LB_MSGMAX && i >= 0 && i < l->n;  /* wParam is an item */
    switch (m) {
    case WM_NCCREATE:
        if (!make(w))
            return FALSE;
        if ((w->style & (LBS_COMBOBOX | WS_CHILD)) == LBS_COMBOBOX)
            w->owner = W(((const CREATESTRUCTA *)lp)->hwndParent);  /* the combo box, not its top-level window */
        break;
    case WM_CREATE:
        start(w);
        return 0;
    case WM_DESTROY:
        remove_all(w);
        return 0;
    case WM_NCDESTROY:
        while (l->n)
            mem_free(l->it[--l->n].s);
        mem_free(l->it);
        mem_free(l->tabs);
        mem_free(l);
        w->ctl = NULL;
        return 0;
    case WM_SETREDRAW:
        l->noredraw = !wp;
        if (wp && l->dirty) {
            l->dirty = 0;
            bars(w);
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        if (!l->noredraw && dc)
            paint(w, dc, &ps.rcPaint);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_SIZE:
        if (wp == SIZE_MINIMIZED || !l->colw)
            return 0;
        whole_items(w);
        if (l->top > max_top(w) || (l->columns && l->top % rows(w)))
            set_top(w, l->top);
        if (l->xoff > imax(l->extent - width(w), 0))
            set_xoff(w, l->xoff);
        bars(w);
        redraw(w, NULL);
        return 0;
    case WM_SETFOCUS:
        l->focus = 1;
        caret_on(w);
        tell_item(w, l->caret, 0);
        if (W(h))
            notify(w, LBN_SETFOCUS);
        return 0;
    case WM_KILLFOCUS:
        if (l->drag) {
            drag_done(w);
            ReleaseCapture();
            notify(w, LBN_SELCHANGE);
        }
        caret_off(w);
        l->focus = 0;
        notify(w, LBN_KILLFOCUS);
        return 0;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS | DLGC_WANTCHARS;
    case WM_SETFONT:
        use_font(w, (HFONT)wp);
        if (!l->od)
            whole_items(w);
        bars(w);
        redraw(w, NULL);
        return 0;
    case WM_GETFONT:
        return (LRESULT)l->font;
    case WM_ENABLE:
        redraw(w, NULL);
        return 0;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK:
        if (!(w->style & LBS_COMBOBOX))
            SetFocus(h);
        i = list_item_at(w, (short)LOWORD(lp), (short)HIWORD(lp));
        if (i < 0)
            return 0;
        if (m == WM_LBUTTONDBLCLK) {
            notify(w, LBN_DBLCLK);
            return 0;
        }
        l->drag_at.x = (short)LOWORD(lp);
        l->drag_at.y = (short)HIWORD(lp);
        press(w, i);
        l->drag = 1;
        SetCapture(h);
        SetTimer(h, DRAG_TIMER, DRAG_MS, NULL);
        tell_picked(w, i, l->mode == EXTENDED && GetKeyState(VK_SHIFT) < 0);
        return 0;
    case WM_MOUSEMOVE:
        if (l->drag)
            drag_to(w, (short)LOWORD(lp), (short)HIWORD(lp));
        return 0;
    case WM_TIMER:
        if (wp != DRAG_TIMER)
            break;
        list_drag_timer(w);
        return 0;
    case WM_LBUTTONUP:
        if (l->drag) {
            drag_done(w);
            ReleaseCapture();
            notify(w, LBN_SELCHANGE);
        }
        return 0;
    case WM_CAPTURECHANGED:
        if (l->drag && (HWND)lp != h) {
            drag_done(w);
            notify(w, LBN_SELCANCEL);
        }
        return 0;
    case WM_VSCROLL: case WM_HSCROLL:
        scroll(w, m == WM_VSCROLL ? SB_VERT : SB_HORZ, LOWORD(wp), HIWORD(wp));
        return 0;
    case WM_MOUSEWHEEL:
        if (!l->vs || (wp & (MK_SHIFT | MK_CONTROL)))
            break;
        set_top(w, l->top - (short)HIWORD(wp) * 3 / WHEEL_DELTA);
        return 1;
    case WM_KEYDOWN:
        key(w, (int)wp);
        return 0;
    case WM_CHAR: {
        if ((u8)wp < 32)
            return 0;
        i = -1;
        if (l->strings) {
            char s[2] = { (char)wp, 0 };
            i = find(w, l->mode == ONE && l->cur < 0 ? -1 : l->caret, s, 0);
        } else if ((w->style & LBS_WANTKEYBOARDINPUT) && drawer(w))
            i = (int)SendMessageA(drawer(w)->h, WM_CHARTOITEM, MAKEWPARAM(wp, l->caret), (LPARAM)h);
        if (i >= 0)
            key_to(w, i, 1);
        return 0;
    }

    case LB_ADDSTRING:
        return insert(w, (w->style & LBS_SORT) ? sorted_pos(w, l->strings && !lp ? "" : (const char *)lp) : l->n, (const char *)lp);
    case LB_INSERTSTRING:
        if (i == -1)
            i = l->n;
        return i < 0 || i > l->n ? LB_ERR : insert(w, i, (const char *)lp);
    case LB_DELETESTRING:
        if (!ok)
            return LB_ERR;
        remove_at(w, i);
        return W(h) ? l->n : LB_ERR;
    case LB_RESETCONTENT:
        caret_off(w);
        remove_all(w);
        if (l->focus)
            l->shown = 1;
        redraw(w, NULL);
        bars(w);
        return 1;
    case LB_GETCOUNT:
        return l->n;
    case LB_GETCURSEL:
        return l->mode == ONE ? l->cur : l->caret;
    case LB_SETCURSEL:
        if (l->mode != ONE)
            return LB_ERR;
        set_cur(w, ok ? i : -1);
        return ok ? i : LB_ERR;
    case LB_GETTEXT:
        if (!ok || !lp)
            return LB_ERR;
        if (!l->it[i].s) {
            *(DWORD *)lp = l->it[i].data;
            return 4;
        }
        lstrcpyA((char *)lp, l->it[i].s);
        return (LRESULT)strlen(l->it[i].s);
    case LB_GETTEXTLEN:
        return !ok ? LB_ERR : l->it[i].s ? (LRESULT)strlen(l->it[i].s) : 4;
    case LB_GETITEMDATA:
        return ok ? (LRESULT)l->it[i].data : LB_ERR;
    case LB_SETITEMDATA:
        if (!ok && i != -1)
            return LB_ERR;
        for (int k = i < 0 ? 0 : i; k < (i < 0 ? l->n : i + 1); k++)
            l->it[k].data = (DWORD)lp;
        return 1;
    case LB_FINDSTRING: case LB_FINDSTRINGEXACT:
        return find(w, i, (const char *)lp, m == LB_FINDSTRINGEXACT);
    case LB_SELECTSTRING:
        if (l->mode != ONE)
            return LB_ERR;
        i = find(w, i, (const char *)lp, 0);
        if (i >= 0)
            set_cur(w, i);
        return i;
    case LB_GETTOPINDEX:
        return l->top;
    case LB_SETTOPINDEX:
        if (!ok)
            return LB_ERR;
        set_top(w, i);
        return 0;
    case LB_GETITEMHEIGHT:
        if (l->od != VARIABLE || !l->n)
            return l->lh;
        return ok ? l->it[i].h : LB_ERR;
    case LB_SETITEMHEIGHT:
        if (lp < 1 || lp > 255 || (l->od == VARIABLE && !ok))
            return LB_ERR;
        if (l->od == VARIABLE)
            l->it[i].h = (unsigned char)lp;
        else
            l->lh = (int)lp;
        redraw(w, NULL);
        return 0;
    case LB_GETITEMRECT: {
        RECT *r = (RECT *)lp, x;
        rc_set(r, 0, 0, 0, 0);
        if (i < -1 || i >= l->n)
            return LB_ERR;
        item_rect(w, i, r);
        return IntersectRect(&x, r, &(RECT){ 0, 0, width(w), height(w) }) ? 1 : 0;
    }
    case LB_ITEMFROMPOINT: {
        int out;
        i = item_at(w, (short)LOWORD(lp), (short)HIWORD(lp), &out);
        return MAKELONG(i, out);
    }
    case LB_GETSEL:
        return !ok ? LB_ERR : l->mode == ONE ? i == l->cur : l->it[i].sel;
    case LB_SETSEL:
        if (l->mode == ONE || (int)lp < -1 || (int)lp >= l->n)
            return LB_ERR;
        if (lp == -1) {
            change(w, &o);
            select_all(l, wp != 0);
            changed(w, &o, 0);
            ev(EVENT_OBJECT_SELECTIONWITHIN, h, OBJID_CLIENT, 0);
            return 0;
        }
        caret_off(w);
        l->it[lp].sel = wp != 0;
        if (wp)
            l->anchor = l->caret = (int)lp;
        {
            RECT r;
            item_rect(w, (int)lp, &r);
            OffsetRect(&r, -l->xoff, 0);
            redraw(w, &r);
        }
        into_view(w, l->caret);
        if (l->focus)
            l->shown = 1;               /* drawn with the item */
        tell_item(w, (int)lp, wp ? EVENT_OBJECT_SELECTION : EVENT_OBJECT_SELECTIONREMOVE);
        return 0;
    case LB_SELITEMRANGE: case LB_SELITEMRANGEEX: {
        if (l->mode == ONE)
            return LB_ERR;
        int a = LOWORD(lp), b = HIWORD(lp), on = wp != 0;
        if (m == LB_SELITEMRANGEEX)
            a = (int)wp, b = (int)lp, on = a < b;   /* the same item twice: not selected */
        if (a < 0 || b < 0)
            return LB_ERR;
        change(w, &o);
        select_range(l, a, b, on);
        changed(w, &o, 0);
        ev(EVENT_OBJECT_SELECTIONWITHIN, h, OBJID_CLIENT, 0);
        return 0;
    }
    case LB_GETSELCOUNT: case LB_GETSELITEMS: {
        if (l->mode == ONE)
            return LB_ERR;
        int c = 0;
        for (int k = 0; k < l->n; k++)
            if (l->it[k].sel) {
                if (m == LB_GETSELITEMS) {
                    if (c >= i) break;
                    ((int *)lp)[c] = k;
                }
                c++;
            }
        return c;
    }
    case LB_GETCARETINDEX:
        return l->caret;
    case LB_SETCARETINDEX:
        if (!ok)
            return LB_ERR;
        caret_off(w);
        l->caret = i;
        into_view(w, i);
        caret_on(w);
        tell_item(w, i, 0);
        return 0;
    case LB_GETANCHORINDEX:
        return l->anchor;
    case LB_SETANCHORINDEX:
        if (!ok)
            return LB_ERR;
        l->anchor = i;
        return 0;
    case LB_SETTABSTOPS: {
        if (!(w->style & LBS_USETABSTOPS) || i < 0 || (i && !lp))
            return FALSE;
        int *t = i ? mem_alloc((unsigned)i * sizeof *t) : NULL;
        if (i && !t)
            return FALSE;
        for (int k = 0; k < i; k++)
            t[k] = ((const int *)lp)[k] * l->cw / 4;
        mem_free(l->tabs);
        l->tabs = t;
        l->ntabs = i;
        redraw(w, NULL);
        return TRUE;
    }
    case LB_SETCOLUMNWIDTH:
        if (l->columns && i > 0) {
            l->colw = i;
            set_top(w, l->top);
            redraw(w, NULL);
            bars(w);
        }
        return 0;
    case LB_GETHORIZONTALEXTENT:
        return l->extent;
    case LB_SETHORIZONTALEXTENT:
        l->extent = imax(i, 0);
        if (l->hs && !l->columns) {
            if (l->xoff > imax(l->extent - width(w), 0))
                set_xoff(w, l->xoff);
            bars(w);
        }
        return 0;
    case LB_SETCOUNT:                   /* works without LBS_NODATA too */
        if (l->strings || i < 0 || i > 32767) {
            SetLastError(ERROR_SETCOUNT_ON_BAD_LB);
            return LB_ERR;
        }
        return set_count(w, i);
    case LB_INITSTORAGE:
        if (i < 0 || !room(l, l->n + i))
            return LB_ERRSPACE;
        return l->cap;
    case LB_GETLOCALE:
        return (LRESULT)l->locale;
    case LB_SETLOCALE: {
        LCID was = l->locale;
        if (!IsValidLocale((LCID)wp, LCID_INSTALLED))
            return LB_ERR;
        l->locale = (LCID)wp;
        return (LRESULT)was;
    }
    case LB_DIR:
        return dir_fill(h, LB_ADDSTRING, (UINT)wp, (LPCSTR)lp);
    }
    return DefWindowProcA(h, m, wp, lp);
}

/* LB_DIR / CB_DIR: the files of spec (wildcards) whose attributes attr
 * allows, "[dir]" for directories with DDL_DIRECTORY, "[-c-]" for the
 * drives with DDL_DRIVES; DDL_EXCLUSIVE leaves out the plain files.
 * Returns the index of the last name added, LB_ERR if none could be. */
LRESULT dir_fill(HWND h, UINT add, UINT attr, LPCSTR spec)
{
    WIN32_FIND_DATAA fd;
    LRESULT last = LB_ERR;
    char t[MAX_PATH + 3];
    if (!spec || !*spec)
        spec = "*.*";
    HANDLE f = FindFirstFileA(spec, &fd);
    if (f != INVALID_HANDLE_VALUE) {
        do {
            DWORD a = fd.dwFileAttributes;
            if (a & FILE_ATTRIBUTE_DIRECTORY) {
                if (!(attr & DDL_DIRECTORY) || !lstrcmpA(fd.cFileName, "."))
                    continue;
                snprintf_(t, sizeof t, "[%s]", fd.cFileName);
            } else {
                if (attr & DDL_EXCLUSIVE) {
                    if (!(a & attr & (DDL_READONLY | DDL_HIDDEN | DDL_SYSTEM | DDL_ARCHIVE)))
                        continue;
                } else if (a & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM) & ~attr)
                    continue;
                strncpy_(t, fd.cFileName, sizeof t);
            }
            CharLowerA(t);
            last = SendMessageA(h, add, 0, (LPARAM)t);
        } while (FindNextFileA(f, &fd));
        FindClose(f);
    }
    if (attr & DDL_DRIVES) {
        DWORD d = GetLogicalDrives();
        for (int i = 0; i < 26; i++)
            if (d & (1u << i)) {
                snprintf_(t, sizeof t, "[-%c-]", 'a' + i);
                last = SendMessageA(h, add, 0, (LPARAM)t);
            }
    }
    return last;
}
