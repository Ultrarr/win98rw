/* USER32.DLL for win98rw: the COMBOBOX control.
 *
 * A combo box is a selection field and a LISTBOX that keeps the items.
 * CBS_SIMPLE shows an EDIT above the list, always open. CBS_DROPDOWN has
 * an EDIT and a button that drops the list down; CBS_DROPDOWNLIST has a
 * field that shows the selected item instead of the EDIT. The drop-down
 * list is a child of the desktop, owned by the combo box; while it is down
 * it has the mouse (combo_list_message). The CB_ messages mostly become
 * LB_ messages, and the keys that move the selection go to the list too.
 * What a program sees of all this is as on Windows 98 SE
 * (docs/testing/win32.md, "List boxes and combo boxes"), and what the user
 * sees too (docs/cleanroom/combo-boxes.md).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

#define ID_LIST 1000
#define ID_EDIT 1001
#define ES_COMBOBOX_ 0x200              /* the EDIT is a combo box's */
#define NOT_TRACKED (-2)

struct cb {
    HWND edit, list;
    WNDPROC edit_proc;              /* the EDIT's own procedure (we subclass it) */
    int fh;                         /* height of the field's item; the field has 3 more on each side */
    int base;                       /* the same as the font (or the program) gives it */
    int list_h;                     /* room for the dropped list */
    int drop_w;                     /* CB_SETDROPPEDWIDTH */
    int dropped, focus, ext_ui;
    int opening;                    /* the button press that dropped the list is down */
    int pushed;                     /* and the mouse is on the button, which looks pressed */
    int scrolling;                  /* the list's scroll bar has the mouse */
    int tracked;                    /* the item selected before the mouse moved over others, or NOT_TRACKED */
    int inner;                      /* the focus goes from the EDIT to the EDIT */
    int quiet;                      /* our own text change: no CBN_EDIT* */
    int noredraw;                   /* WM_SETREDRAW FALSE */
    HFONT font;
};

static struct cb *C(struct wnd *w) { return (struct cb *)w->ctl; }
static int kind(struct wnd *w) { return (int)(w->style & 3); }   /* CBS_SIMPLE 1, DROPDOWN 2, DROPDOWNLIST 3 */
static int ownerdraw(struct wnd *w) { return (w->style & (CBS_OWNERDRAWFIXED | CBS_OWNERDRAWVARIABLE)) != 0; }
static LRESULT lb(struct cb *c, UINT m, WPARAM wp, LPARAM lp) { return SendMessageA(c->list, m, wp, lp); }
static int cur(struct cb *c) { return (int)lb(c, LB_GETCURSEL, 0, 0); }

/* The field without the button; the button; client coordinates. As on
 * Windows 98 from the size of the window, though a WS_EX_STATICEDGE takes
 * some of it, and in a narrow one the button goes on to the left of it. */
static void item_rect(struct wnd *w, RECT *r)
{
    int right = rc_w(&w->wr) - 3;
    if (kind(w) != CBS_SIMPLE)
        right -= GetSystemMetrics(SM_CXVSCROLL);
    rc_set(r, 3, 3, kind(w) == CBS_DROPDOWNLIST ? imax(right, 3) : right, 3 + C(w)->fh);
}
static void button_rect(struct wnd *w, RECT *r)
{
    int right = rc_w(&w->wr) - 2;
    rc_set(r, right - GetSystemMetrics(SM_CXVSCROLL), 2, right, 4 + C(w)->fh);
}

/* ---------------------------------------------------------------- the text */

/* the list's item i as a fresh copy, NULL if there is none */
static char *item_text(struct cb *c, int i)
{
    int n = i < 0 ? -1 : (int)lb(c, LB_GETTEXTLEN, (WPARAM)i, 0);
    char *s = n < 0 ? NULL : mem_alloc((unsigned)n + 5);
    if (s)
        lb(c, LB_GETTEXT, (WPARAM)i, (LPARAM)s);
    return s;
}
static int no_strings(struct wnd *w) { return ownerdraw(w) && !(w->style & CBS_HASSTRINGS); }

/* Puts text into the edit field without the EN_UPDATE/EN_CHANGE the edit
 * sends for WM_SETTEXT turning into CBN_EDITUPDATE/CBN_EDITCHANGE. */
static BOOL edit_text(struct cb *c, const char *s)
{
    HWND edit = c->edit;
    c->quiet++;
    BOOL r = (BOOL)SendMessageA(edit, WM_SETTEXT, 0, (LPARAM)(s ? s : ""));
    struct wnd *e = W(edit);
    if (e && combo_edit(e) && C(e->parent) == c)
        c->quiet--;
    return r;
}

/* ---------------------------------------------------------------- drawing */

static HBRUSH colours(struct wnd *w, HDC dc)
{
    return ctl_colours(w, ctl_owner(w), dc, w->style & WS_DISABLED ? WM_CTLCOLORSTATIC : WM_CTLCOLOREDIT);
}

/* the field of a CBS_DROPDOWNLIST: the selected item */
static void draw_field(struct wnd *w, HDC dc, HBRUSH bg, int i, const char *s)
{
    struct cb *c = C(w);
    int en = !(w->style & WS_DISABLED), lit = c->focus && !c->dropped;
    HFONT of = SelectObject(dc, ctl_font(c->font));
    RECT r;
    item_rect(w, &r);
    if (ownerdraw(w)) {
        HWND h = w->h;
        LRESULT data = lb(c, LB_GETITEMDATA, (WORD)i, 0);
        if (W(h) != w || !w->combo) {
            SelectObject(dc, of);
            return;
        }
        DRAWITEMSTRUCT di = { ODT_COMBOBOX, (UINT)(u32)w->menu, (UINT)i, ODA_DRAWENTIRE,
                              ODS_COMBOBOXEDIT | (lit ? ODS_SELECTED | ODS_FOCUS : 0) | (en ? 0 : ODS_DISABLED),
                              w->h, dc, r, i >= 0 ? (ULONG_PTR)data : 0 };
        int id = SaveDC(dc);
        IntersectClipRect(dc, r.left, r.top, r.right, r.bottom);
        ctl_send(w, WM_DRAWITEM, di.CtlID, (LPARAM)&di);
        RestoreDC(dc, id);
    } else {
        FillRect(dc, &r, lit ? sysbrush(COLOR_HIGHLIGHT) : bg);
        if (lit)
            SetBkColor(dc, syscolor(COLOR_HIGHLIGHT));
        if (lit || !en)
            SetTextColor(dc, syscolor(en ? COLOR_HIGHLIGHTTEXT : COLOR_GRAYTEXT));
        if (s)
            ExtTextOutA(dc, r.left + 1, r.top + 1, ETO_CLIPPED, &r, s, (UINT)strlen(s), NULL);
        if (lit)                        /* in the colours of the text, as on Windows 98 */
            DrawFocusRect(dc, &r);
    }
    SelectObject(dc, of);
}

/* the field again at once, as the list or the focus changed */
static void field_item(struct wnd *w, int i, const char *s)
{
    struct cb *c = C(w);
    if (kind(w) != CBS_DROPDOWNLIST || c->noredraw || !visible_chain(w))
        return;
    HDC dc = GetDC(w->h);
    if (!dc)
        return;
    HWND h = w->h;
    HBRUSH bg = colours(w, dc);
    if (W(h) == w && w->combo)
        draw_field(w, dc, bg, i, s);
    ReleaseDC(h, dc);
}

static void field(struct wnd *w)
{
    struct cb *c = C(w);
    if (kind(w) != CBS_DROPDOWNLIST || c->noredraw || !visible_chain(w))
        return;
    int i = cur(c);
    char *s = ownerdraw(w) ? NULL : item_text(c, i);
    field_item(w, i, s);
    mem_free(s);
}

static void draw_button(struct wnd *w, HDC dc)
{
    struct cb *c = C(w);
    RECT b;
    button_rect(w, &b);
    arrow_button(dc, &b, 1, !(w->style & WS_DISABLED), c->pushed);
}
static void push(struct wnd *w, int on)
{
    struct cb *c = C(w);
    RECT b;
    if (c->pushed == on)
        return;
    c->pushed = on;
    button_rect(w, &b);
    InvalidateRect(w->h, &b, FALSE);
}
static void button_up(struct wnd *w)
{
    C(w)->opening = 0;
    push(w, 0);
}

static void paint(struct wnd *w, HDC dc)
{
    struct cb *c = C(w);
    RECT r, t;
    rc_set(&r, 0, 0, rc_w(&w->wr), rc_h(&w->wr));
    HBRUSH bg = colours(w, dc);
    r.bottom = imin(r.bottom, c->fh + 6);       /* what the list leaves free under it stays the parent's */
    draw_edge(dc, &r, EDGE_SUNKEN, BF_RECT);
    if (kind(w) != CBS_SIMPLE)
        draw_button(w, dc);                 /* the field is over it in a narrow one */
    item_rect(w, &t);
    InflateRect(&t, 1, 1);
    if (kind(w) == CBS_DROPDOWNLIST) {      /* the field covers the rest */
        HBRUSH o = SelectObject(dc, bg);
        PatBlt(dc, t.left, t.top, rc_w(&t), 1, PATCOPY);
        PatBlt(dc, t.left, t.bottom - 1, rc_w(&t), 1, PATCOPY);
        PatBlt(dc, t.left, t.top, 1, rc_h(&t), PATCOPY);
        PatBlt(dc, t.right - 1, t.top, 1, rc_h(&t), PATCOPY);
        SelectObject(dc, o);
        if (ownerdraw(w)) {
            InflateRect(&t, -1, -1);
            FillRect(dc, &t, bg);
        }
        int i = cur(c);
        char *s = ownerdraw(w) ? NULL : item_text(c, i);
        draw_field(w, dc, bg, i, s);
        mem_free(s);
    } else {
        if (t.right < t.left)               /* no room: Windows 98 fills what is between them */
            rc_set(&t, t.right, t.top, t.left, t.bottom);
        FillRect(dc, &t, bg);
    }
}

/* the EDIT or the field shows the selected item */
static void show_item(struct wnd *w)
{
    struct cb *c = C(w);
    HWND h = w->h;
    int i = cur(c);
    if (W(h) != w || !w->combo)
        return;
    /* SE reads the selection even for a hidden owner-drawn field. */
    char *s = item_text(c, i);
    if (W(h) == w && w->combo) {
        if (c->edit) {
            edit_text(c, no_strings(w) ? NULL : s);
            if (W(h) == w && w->combo && c->focus)
                SendMessageA(c->edit, EM_SETSEL, 0, -1);
        } else
            field_item(w, i, s);
    }
    mem_free(s);
}

/* ---------------------------------------------------------------- sizes */

static int list_width(struct wnd *w) { return imax(C(w)->drop_w, rc_w(&w->wr)); }

static void size_list(struct wnd *w, int h)
{
    set_size(C(w)->list, list_width(w), h);
}

static void layout(struct wnd *w)
{
    struct cb *c = C(w);
    RECT r;
    item_rect(w, &r);
    if (c->edit) {
        ev_quiet += !w->created;            /* it is made in this place on Windows 98 */
        MoveWindow(c->edit, r.left, r.top, rc_w(&r), rc_h(&r), TRUE);
        ev_quiet -= !w->created;
    }
    if (c->list && kind(w) == CBS_SIMPLE)
        MoveWindow(c->list, 0, c->fh + 6, rc_w(&w->wr), imax(rc_h(&w->wr) - c->fh - 6, 0), TRUE);
}

/* The window of a drop-down kind is as high as the field; the height that
 * a program gives it is for the field and the list together. */
static void set_height(struct wnd *w, int h)
{
    if (rc_h(&w->wr) != h)
        set_size(w->h, rc_w(&w->wr), h);
    else
        layout(w);
}
static void sized(struct wnd *w)
{
    struct cb *c = C(w);
    int cy = rc_h(&w->wr);
    if (kind(w) == CBS_SIMPLE)
        c->fh = c->base;
    else if (cy != c->fh + 6) {
        c->fh = c->base;
        if (cy > c->fh + 6)
            c->list_h = cy - c->fh - 6;
        if (!c->dropped)
            size_list(w, c->list_h);
        set_height(w, c->fh + 6);
        return;
    }
    if (kind(w) != CBS_SIMPLE && !c->dropped)
        size_list(w, c->list_h);
    layout(w);
}

/* ---------------------------------------------------------------- the drop-down */

/* the item the edit's text is, or begins */
static void find_text(struct wnd *w)
{
    struct cb *c = C(w);
    int n = GetWindowTextLengthA(c->edit), i = cur(c), to = -1;
    if (no_strings(w)) {
        lb(c, LB_SETCURSEL, (WPARAM)-1, 0);
        lb(c, LB_SETCARETINDEX, 0, 0);
        return;
    }
    char *t = mem_alloc((unsigned)n + 1), *s = item_text(c, i);
    if (!t) {
        mem_free(s);
        return;
    }
    GetWindowTextA(c->edit, t, n + 1);
    if (!s || lstrcmpA(s, t)) {
        if (n)
            to = (int)lb(c, LB_FINDSTRING, (WPARAM)-1, (LPARAM)t);
        if (to != i)
            lb(c, LB_SETCURSEL, (WPARAM)to, 0);
        if (to >= 0)
            show_item(w);
    } else if (c->focus)
        SendMessageA(c->edit, EM_SETSEL, 0, -1);
    mem_free(s);
    mem_free(t);
}

static void drop(struct wnd *w)
{
    struct cb *c = C(w);
    HWND h = w->h;
    if (c->dropped || kind(w) == CBS_SIMPLE || (w->style & WS_DISABLED))
        return;
    ctl_notify(w, CBN_DROPDOWN);
    if (!W(h) || !C(w) || !c->list || c->dropped)
        return;
    if (c->edit)
        find_text(w);
    int i = cur(c), n = (int)lb(c, LB_GETCOUNT, 0, 0), ih = (int)lb(c, LB_GETITEMHEIGHT, 0, 0);
    int height = imax(n ? imin(c->list_h, n * ih + 2) : c->list_h, 2);
    struct wnd *l = W(c->list);
    c->dropped = 1;
    c->tracked = NOT_TRACKED;
    if (i >= 0)                             /* while the list is as high as it can be */
        lb(c, LB_SETTOPINDEX, (WPARAM)i, 0);
    ev_quiet++;
    size_list(w, height);
    ev_quiet--;
    height = imax(rc_h(&l->wr), 2);
    int x = w->wr.left, y = w->wr.bottom;
    if (y + height > scr_h && w->wr.top - height >= 0)
        y = w->wr.top - height;
    field(w);
    list_caret(l, kind(w) == CBS_DROPDOWNLIST);
    ev_quiet++;
    SetWindowPos(c->list, HWND_TOPMOST, x, y, list_width(w), height, SWP_SHOWWINDOW | SWP_NOACTIVATE);
    ev_quiet--;
    if (ev_hooks) {                         /* the order of Windows 98 SE */
        HWND lh = c->list;
        ev(EVENT_OBJECT_REORDER, desktop->h, OBJID_CLIENT, 0);
        ev(EVENT_OBJECT_LOCATIONCHANGE, lh, OBJID_WINDOW, 0);
        ev(EVENT_OBJECT_SHOW, lh, OBJID_WINDOW, 0);
    }
    if (W(h) && c->dropped)
        SetCapture(c->list);
}

static void hide(struct wnd *w)
{
    struct cb *c = C(w);
    HWND cap = GetCapture();
    c->dropped = 0;
    c->tracked = NOT_TRACKED;
    button_up(w);
    list_drag(W(c->list), 0, 0, 0);
    if (cap && (cap == w->h || cap == c->list))
        ReleaseCapture();
    ShowWindow(c->list, SW_HIDE);
    list_caret(W(c->list), 0);
    field(w);
    ctl_notify(w, CBN_CLOSEUP);
}

/* The list goes. Items the mouse only passed over count when it is by the
 * program's or the user's choice; else the one before them comes back. */
static void close_up(struct wnd *w, int ok)
{
    struct cb *c = C(w);
    HWND h = w->h;
    if (!c->dropped)
        return;
    int tracked = c->tracked;
    ctl_notify(w, ok ? CBN_SELENDOK : CBN_SELENDCANCEL);
    if (!W(h) || !c->dropped)
        return;
    if (tracked != NOT_TRACKED) {
        if (!ok)
            lb(c, LB_SETCURSEL, (WPARAM)tracked, 0);
        ctl_notify(w, CBN_SELENDOK);
        if (!W(h) || !c->dropped)
            return;
    }
    if (cur(c) >= 0) {
        ev(EVENT_OBJECT_SELECTION, c->list, OBJID_CLIENT, cur(c) + 1);
        if (!W(h) || !c->dropped)
            return;
    }
    hide(w);
    if (tracked != NOT_TRACKED && W(h)) {
        ctl_notify(w, CBN_SELCHANGE);
        if (W(h) && c->edit)
            show_item(w);
    }
}

/* a click on an item of the dropped list */
static void choose(struct wnd *w)
{
    struct cb *c = C(w);
    HWND h = w->h;
    ctl_notify(w, CBN_SELENDOK);
    if (!W(h) || !c->dropped)
        return;
    hide(w);
    if (W(h))
        ctl_notify(w, CBN_SELCHANGE);
    if (W(h))
        show_item(w);
}

/* The pointer has moved the selection from item was: the field shows it, and
 * the first one is kept for a cancel. */
static void tracked(struct wnd *w, int was)
{
    struct cb *c = C(w);
    if (cur(c) == was)
        return;
    if (c->tracked == NOT_TRACKED)
        c->tracked = was;
    field(w);
}

/* the dropped list, or an item the pointer is on, under a point of it */
static void track(struct wnd *w, struct wnd *l, int x, int y, int button)
{
    struct cb *c = C(w);
    int was = cur(c), i = list_item_at(l, x, y);
    if (button)
        list_drag(l, 1, x, y);          /* scrolls when the pointer leaves it */
    else if (i >= 0 && i != was)
        list_point(l, i);
    tracked(w, was);
}

/* What the list of a combo box does otherwise than a list box (list.c asks
 * first): 1 and *res if the message is done. */
int combo_list_message(struct wnd *l, UINT m, WPARAM wp, LPARAM lp, LRESULT *res)
{
    struct wnd *w = l->owner ? l->owner : l->parent;
    struct cb *c = w && w->combo ? C(w) : NULL;
    if (!c || c->list != l->h)
        return 0;
    int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
    if (kind(w) == CBS_SIMPLE) {
        if (m == WM_LBUTTONDOWN && c->edit && !c->focus)
            SetFocus(c->edit);
        return 0;
    }
    *res = 0;
    switch (m) {
    case WM_MOUSEACTIVATE:
        *res = MA_NOACTIVATE;
        return 1;
    case WM_MOUSEMOVE:
        if (c->dropped)
            track(w, l, x, y, list_dragged(l));
        return 1;
    case WM_TIMER:
        if (c->dropped && list_dragged(l)) {
            int was = cur(c);
            list_drag_timer(l);
            tracked(w, was);
        }
        return 1;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: {
        if (!c->dropped)
            return 1;
        int sx = x + l->cr.left, sy = y + l->cr.top;
        if (rc_in(&l->cr, sx, sy)) {
            if (list_item_at(l, x, y) >= 0)
                track(w, l, x, y, 1);
        } else if (rc_in(&l->wr, sx, sy)) {
            HWND h = l->h;
            HWND ch = w->h;
            c->scrolling = 1;           /* the bar gives the mouse back when it is let go */
            sb_track(l, SB_VERT, sx, sy);
            if (W(ch) != w || C(w) != c)
                return 1;
            c->scrolling = 0;
            if (W(h) && c->dropped) {
                if (!GetCapture())
                    SetCapture(h);
                else if (GetCapture() != h)     /* another window took it */
                    close_up(w, 0);
            }
        } else {                        /* the button (or the field that is one) closes, elsewhere cancels */
            RECT b;
            button_rect(w, &b);
            OffsetRect(&b, w->cr.left, w->cr.top);
            close_up(w, rc_in(kind(w) == CBS_DROPDOWNLIST ? &w->wr : &b, sx, sy));
        }
        return 1;
    }
    case WM_LBUTTONUP:
        if (c->dropped && list_dragged(l)) {
            list_drag(l, 0, 0, 0);
            if (list_item_at(l, x, y) >= 0)
                choose(w);
        }
        return 1;
    case WM_CAPTURECHANGED:
        if (c->dropped && !c->scrolling && (HWND)lp != l->h && (HWND)lp != w->h)
            close_up(w, 0);
        return 1;
    }
    return 0;
}

/* ---------------------------------------------------------------- keys */

/* 1 if the key was the combo box's */
static int key(struct wnd *w, UINT m, WPARAM vk, LPARAM lp)
{
    struct cb *c = C(w);
    int list_only = kind(w) == CBS_DROPDOWNLIST;
    if (m == WM_SYSKEYDOWN) {
        if (vk != VK_DOWN && vk != VK_UP)
            return 0;
        if (c->dropped)
            close_up(w, list_only || !c->ext_ui);
        else
            drop(w);
        return 1;
    }
    switch (vk) {
    case VK_F4:
        if (c->ext_ui)
            return 1;
        if (c->dropped)
            close_up(w, 1);
        else
            drop(w);
        return 1;
    case VK_RETURN: case VK_ESCAPE:     /* the EDIT's come as WM_CHAR */
        if (list_only && c->dropped) {
            close_up(w, vk == VK_RETURN);
            return 1;
        }
        return 0;
    case VK_DOWN:
        if (c->ext_ui && !c->dropped && kind(w) != CBS_SIMPLE) {
            drop(w);
            return 1;
        }
        break;
    case VK_LEFT: case VK_RIGHT: case VK_HOME: case VK_END: case VK_F8:
        if (!list_only)
            return 0;
        break;
    case VK_UP: case VK_PRIOR: case VK_NEXT:
        break;
    default:
        return 0;
    }
    lb(c, WM_KEYDOWN, vk, lp);
    return 1;
}

static int dialog_keys(struct cb *c, LPARAM lp)
{
    MSG *q = (MSG *)lp;             /* the dropped list takes Return and Escape from the dialog */
    return q && c->dropped && (q->message == WM_KEYDOWN || q->message == WM_CHAR) &&
           (q->wParam == VK_RETURN || q->wParam == VK_ESCAPE) ? DLGC_WANTMESSAGE : 0;
}

/* The edit in SE asks the combo to cancel the selection before the
 * parent receives CBN_KILLFOCUS. Either message can destroy the pair. */
#define CB_EDITBLUR (WM_USER + 36)

int combo_edit(struct wnd *e)
{
    struct wnd *w = e->parent;
    return w && w->combo && C(w)->edit == e->h;
}

int combo_edit_quiet(struct wnd *e)
{
    return combo_edit(e) && C(e->parent)->quiet;
}

void combo_edit_blur(struct wnd *e)
{
    struct wnd *w = e->parent;
    HWND h = w->h;
    if (C(w)->inner)
        return;
    SendMessageA(h, CB_GETTOPINDEX, 0, 0);
    if (W(h) == w && w->combo && C(w)->focus)
        SendMessageA(h, CB_EDITBLUR, 0, 0);
}

/* the EDIT of a combo box */
static LRESULT WINAPI cb_edit_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct wnd *e = W(h), *w = e ? e->parent : NULL;
    struct cb *c = e && combo_edit(e) ? C(w) : NULL;
    if (!c)
        return DefWindowProcA(h, m, wp, lp);
    switch (m) {
    case WM_KEYDOWN: case WM_SYSKEYDOWN:
        if (key(w, m, wp, lp))
            return 0;
        break;
    case WM_CHAR:
        if (wp != '\r' && wp != 27)
            break;
        if (c->dropped)
            close_up(w, wp == '\r');
        else if (kind(w) == CBS_SIMPLE && wp == '\r')
            ctl_notify(w, CBN_SELENDOK);
        return 0;
    case WM_MOUSEWHEEL:
        return c->dropped || kind(w) == CBS_SIMPLE ? lb(c, m, wp, lp) : 0;
    case WM_KILLFOCUS:
        c->inner = (HWND)wp == w->h;
        break;
    case WM_GETDLGCODE:
        return CallWindowProcA(c->edit_proc, h, m, wp, lp) | dialog_keys(c, lp);
    }
    return CallWindowProcA(c->edit_proc, h, m, wp, lp);
}

static void focus_gone(struct wnd *w)
{
    struct cb *c = C(w);
    HWND h = w->h;
    if (c->dropped)
        close_up(w, 0);
    else if (kind(w) != CBS_SIMPLE)
        ctl_notify(w, CBN_SELENDCANCEL);
    if (!W(h))
        return;
    c->focus = 0;
    if (c->edit)
        SendMessageA(c->edit, EM_SETSEL, 0, 0);
    else
        field(w);
    if (W(h) == w)
        ctl_notify(w, CBN_KILLFOCUS);
}

static void command(struct wnd *w, int code, HWND from)
{
    struct cb *c = C(w);
    HWND h = w->h;
    if (from && from == c->edit) {
        switch (code) {
        case EN_UPDATE:
            if (c->quiet)
                break;
            if (cur(c) >= 0)
                lb(c, LB_SETCURSEL, (WPARAM)-1, 0);
            ctl_notify(w, CBN_EDITUPDATE);
            break;
        case EN_CHANGE:
            if (!c->quiet)
                ctl_notify(w, CBN_EDITCHANGE);
            break;
        case EN_SETFOCUS:
            SendMessageA(c->edit, EM_SETSEL, 0, -1);
            c->focus = 1;
            if (!c->inner)
                ctl_notify(w, CBN_SETFOCUS);
            c->inner = 0;
            break;
        case EN_KILLFOCUS:
            if (c->inner)
                break;
            focus_gone(w);
            break;
        }
    } else if (from && from == c->list) {
        if (code == LBN_SELCHANGE) {
            if (!c->dropped)
                ctl_notify(w, CBN_SELENDOK);
            if (W(h))
                ctl_notify(w, CBN_SELCHANGE);
            if (W(h) && c->list)
                show_item(w);
        } else if (code == LBN_DBLCLK)
            ctl_notify(w, CBN_DBLCLK);
    }
}

/* ---------------------------------------------------------------- the control */

static BOOL make(struct wnd *w, const CREATESTRUCTA *cs)
{
    struct cb *c = C(w);
    int simple = kind(w) == CBS_SIMPLE;
    c->base = font_size(NULL, NULL) + 2;
    if (ownerdraw(w)) {
        MEASUREITEMSTRUCT mi = { ODT_COMBOBOX, (UINT)(u32)w->menu, (UINT)-1, 0, (UINT)c->base, 0 };
        ctl_send(w, WM_MEASUREITEM, mi.CtlID, (LPARAM)&mi);
        c->base = imax((int)mi.itemHeight, 1);
    }
    c->fh = c->base;
    c->list_h = imax(cs->cy - c->fh - 6, 0);

    DWORD ls = LBS_COMBOBOX | LBS_NOTIFY | WS_BORDER | WS_CLIPSIBLINGS | (cs->style & (WS_VSCROLL | WS_HSCROLL));
    if (w->style & CBS_SORT) ls |= LBS_SORT;
    if (w->style & CBS_OWNERDRAWFIXED) ls |= LBS_OWNERDRAWFIXED;
    if (w->style & CBS_OWNERDRAWVARIABLE) ls |= LBS_OWNERDRAWVARIABLE;
    if ((w->style & CBS_HASSTRINGS) || !ownerdraw(w)) ls |= LBS_HASSTRINGS;
    if (w->style & CBS_DISABLENOSCROLL) ls |= LBS_DISABLENOSCROLL;
    if (w->style & CBS_NOINTEGRALHEIGHT) ls |= LBS_NOINTEGRALHEIGHT;
    if (simple)
        c->list = CreateWindowExA(WS_EX_CLIENTEDGE, "ComboLBox", NULL, (ls & ~WS_BORDER) | WS_CHILD | WS_VISIBLE,
                                  0, c->fh + 6, cs->cx, c->list_h, w->h, (HMENU)ID_LIST, cs->hInstance, NULL);
    else {
        c->list = CreateWindowExA(WS_EX_TOOLWINDOW, "ComboLBox", NULL, ls | WS_POPUP, 0, 0, cs->cx, c->list_h, w->h, NULL, cs->hInstance, NULL);
        struct wnd *l = W(c->list);
        if (l) {                        /* programs see a child of the desktop */
            l->style = (l->style & ~WS_POPUP) | WS_CHILD;
            l->menu = (HMENU)ID_LIST;
            ev(EVENT_OBJECT_PARENTCHANGE, l->h, OBJID_WINDOW, 0);
            ev(EVENT_OBJECT_LOCATIONCHANGE, l->h, OBJID_WINDOW, 0);
        }
    }
    if (!c->list)
        return FALSE;
    if (kind(w) != CBS_DROPDOWNLIST) {
        DWORD es = WS_CHILD | WS_VISIBLE | ES_NOHIDESEL | ES_COMBOBOX_;
        if (w->style & CBS_AUTOHSCROLL) es |= ES_AUTOHSCROLL;
        if (w->style & CBS_LOWERCASE) es |= ES_LOWERCASE;
        if (w->style & CBS_UPPERCASE) es |= ES_UPPERCASE;
        if (w->style & CBS_OEMCONVERT) es |= ES_OEMCONVERT;
        c->edit = CreateWindowExA(0, "Edit", NULL, es, 3, 3, 10, 10, w->h, (HMENU)ID_EDIT, cs->hInstance, NULL);
        if (!c->edit)
            return FALSE;
        c->edit_proc = (WNDPROC)SetWindowLongA(c->edit, GWL_WNDPROC, (LONG)cb_edit_proc);
        if (w->style & WS_DISABLED)
            EnableWindow(c->edit, FALSE);
    }
    if (simple)
        layout(w);
    else
        set_height(w, c->fh + 6);
    return TRUE;
}

static void set_font(struct wnd *w, HFONT f, BOOL now)
{
    struct cb *c = C(w);
    c->font = f;
    if (c->edit)
        SendMessageA(c->edit, WM_SETFONT, (WPARAM)f, now);
    lb(c, WM_SETFONT, (WPARAM)f, now);
    if (!ownerdraw(w)) {
        c->base = c->fh = font_size(f, NULL) + 2;
        if (kind(w) == CBS_SIMPLE)
            layout(w);
        else {
            set_height(w, c->fh + 6);
            if (!c->dropped)
                size_list(w, c->list_h);
        }
    }
    InvalidateRect(w->h, NULL, FALSE);
}

/* WM_GETTEXT of a CBS_DROPDOWNLIST */
static LRESULT field_text(struct wnd *w, char *out, int size)
{
    char *s = item_text(C(w), cur(C(w)));       /* the bytes of its data, without CBS_HASSTRINGS */
    LRESULT n = s ? (LRESULT)strlen(s) : 0;
    if (out && size > 0) {
        strncpy_(out, s ? s : "", (unsigned)size);
        n = n < size ? n : size;            /* cut short: with the 0 */
    } else if (out)
        n = 0;
    mem_free(s);
    return n;
}

/* the list's owner-draw messages, as the combo box's own. The structure of
 * each begins with the kind and the ID. */
static LRESULT forward(struct wnd *w, UINT m, LPARAM lp)
{
    UINT id = (UINT)(u32)w->menu, *head = (UINT *)lp;
    head[0] = ODT_COMBOBOX;
    head[1] = id;
    switch (m) {
    case WM_DRAWITEM: ((DRAWITEMSTRUCT *)lp)->hwndItem = w->h; break;
    case WM_DELETEITEM: ((DELETEITEMSTRUCT *)lp)->hwndItem = w->h; break;
    case WM_COMPAREITEM: ((COMPAREITEMSTRUCT *)lp)->hwndItem = w->h; break;
    }
    return ctl_send(w, m, id, lp);
}

LRESULT WINAPI combo_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct wnd *w = W(h);
    if (!w)
        return 0;
    struct cb *c = C(w);
    if (!c && m != WM_NCCREATE)
        return DefWindowProcA(h, m, wp, lp);
    if (c && !c->list && m >= CB_GETEDITSEL && m < CB_MSGMAX)
        return CB_ERR;
    switch (m) {
    case WM_NCCREATE:
        c = mem_alloc(sizeof *c);
        if (!c)
            return FALSE;
        w->ctl = c;
        w->combo = 1;
        c->tracked = NOT_TRACKED;
        if (!kind(w))
            w->style |= CBS_SIMPLE;
        if (!ownerdraw(w))
            w->style |= CBS_HASSTRINGS;
        w->style &= ~(WS_VSCROLL | WS_HSCROLL | WS_BORDER);    /* the bars are the list's, the border our own */
        w->exstyle &= ~(DWORD)(WS_EX_CLIENTEDGE | WS_EX_WINDOWEDGE);
        break;
    case WM_CREATE:
        return make(w, (const CREATESTRUCTA *)lp) ? 0 : -1;
    case WM_DESTROY:
        if (c->dropped) {
            c->dropped = 0;
            if (GetCapture() == h || GetCapture() == c->list)
                ReleaseCapture();
        }
        if (c->list && kind(w) != CBS_SIMPLE)
            DestroyWindow(c->list);
        c->list = NULL;
        return 0;
    case WM_NCDESTROY:
        w->combo = 0;
        mem_free(c);
        w->ctl = NULL;
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_SETREDRAW:
        c->noredraw = !wp;
        if (c->edit) SendMessageA(c->edit, m, wp, 0);
        if (c->list) lb(c, m, wp, 0);
        if (wp) InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        if (dc && !c->noredraw && c->list)
            paint(w, dc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_SIZE:
        if (c->list && wp != SIZE_MINIMIZED) {
            sized(w);
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case WM_ENABLE:
        if (!wp) close_up(w, 0);
        if (c->edit) EnableWindow(c->edit, (BOOL)wp);
        if (c->list && kind(w) == CBS_SIMPLE) EnableWindow(c->list, (BOOL)wp);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_SETFONT:
        if (c->list)
            set_font(w, (HFONT)wp, (BOOL)lp);
        return 0;
    case WM_GETFONT:
        return (LRESULT)c->font;
    case WM_SETFOCUS:
        if (c->edit) {
            SetFocus(c->edit);
            return 0;
        }
        c->focus = 1;
        field(w);
        ctl_notify(w, CBN_SETFOCUS);
        return 0;
    case WM_KILLFOCUS:
        if (!c->edit)
            focus_gone(w);
        return 0;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS | DLGC_WANTCHARS | dialog_keys(c, lp);
    case WM_KEYDOWN: case WM_SYSKEYDOWN:
        if (key(w, m, wp, lp))
            return 0;
        if (c->edit && m == WM_KEYDOWN)
            return SendMessageA(c->edit, m, wp, lp);
        break;
    case WM_CHAR:
        return SendMessageA(c->edit ? c->edit : c->list, m, wp, lp);
    case WM_MOUSEWHEEL:
        return c->dropped || kind(w) == CBS_SIMPLE ? lb(c, m, wp, lp) : 0;
    case WM_CUT: case WM_COPY: case WM_PASTE: case WM_CLEAR:
        return c->edit ? SendMessageA(c->edit, m, wp, lp) : CB_ERR;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: {
        RECT b;
        button_rect(w, &b);
        int hit = kind(w) == CBS_DROPDOWNLIST ||
                  (kind(w) == CBS_DROPDOWN && rc_in(&b, (short)LOWORD(lp), (short)HIWORD(lp)));
        if (!c->focus)
            SetFocus(c->edit ? c->edit : h);
        if (!W(h) || !hit)
            return 1;
        if (c->dropped) {
            close_up(w, 1);
            return 1;
        }
        drop(w);
        if (W(h) && c->dropped) {
            c->opening = 1;
            SetCapture(h);
            push(w, 1);
        }
        return 1;
    }
    case WM_MOUSEMOVE: {                /* off the button and back, or into the list */
        struct wnd *l = W(c->list);
        int x = (short)LOWORD(lp) + w->cr.left, y = (short)HIWORD(lp) + w->cr.top;
        if (c->dropped && c->opening && l && rc_in(&l->cr, x, y)) {
            SetCapture(c->list);
            button_up(w);
            track(w, l, x - l->cr.left, y - l->cr.top, 1);
        } else if (c->opening) {
            RECT b;
            button_rect(w, &b);
            push(w, rc_in(&b, (short)LOWORD(lp), (short)HIWORD(lp)));
        }
        return 0;
    }
    case WM_LBUTTONUP:
        if (c->opening) {
            button_up(w);
            if (c->dropped)
                SetCapture(c->list);
        }
        return 1;
    case WM_CAPTURECHANGED:
        if (c->dropped && c->opening && (HWND)lp != h && (HWND)lp != c->list)
            close_up(w, 0);
        return 0;
    case CB_EDITBLUR:
        if (c->edit && c->focus) {
            SendMessageA(h, WM_LBUTTONUP, 0, -1);
            if (W(h) == w && w->combo && c->focus)
                focus_gone(w);
        }
        return 0;
    case WM_COMMAND:
        command(w, HIWORD(wp), (HWND)lp);
        return 0;
    case WM_DRAWITEM: case WM_MEASUREITEM: case WM_DELETEITEM: case WM_COMPAREITEM:
        return forward(w, m, lp);
    case 0x19 /* WM_CTLCOLOR of Windows 3 */: case WM_CTLCOLORMSGBOX: case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: case WM_CTLCOLORBTN:
    case WM_CTLCOLORDLG: case WM_CTLCOLORSCROLLBAR: case WM_CTLCOLORSTATIC:
        if (ctl_owner(w))
            return ctl_send(w, m, wp, lp);
        break;
    case WM_SETTEXT:
        return c->edit ? edit_text(c, (LPCSTR)lp) : CB_ERR;
    case WM_GETTEXT:
        return c->edit ? SendMessageA(c->edit, m, wp, lp) : c->list ? field_text(w, (char *)lp, (int)wp) : 0;
    case WM_GETTEXTLENGTH:
        return c->edit ? SendMessageA(c->edit, m, 0, 0) : c->list ? field_text(w, NULL, 0) : 0;

    case CB_ADDSTRING: return lb(c, LB_ADDSTRING, wp, lp);
    case CB_INSERTSTRING: return lb(c, LB_INSERTSTRING, wp, lp);
    case CB_DELETESTRING: {
        int was = cur(c);
        LRESULT r = lb(c, LB_DELETESTRING, wp, lp);
        if (r >= 0 && was >= 0 && cur(c) < 0 && c->edit)
            edit_text(c, "");
        if (r >= 0 && !c->edit)
            InvalidateRect(h, NULL, FALSE);
        return r;
    }
    case CB_RESETCONTENT:
        lb(c, LB_RESETCONTENT, 0, 0);
        if (c->edit)
            edit_text(c, "");
        if (kind(w) != CBS_SIMPLE)
            size_list(w, imax(c->list_h, c->dropped ? 2 : 0));
        c->tracked = NOT_TRACKED;
        InvalidateRect(h, NULL, FALSE);
        return 1;
    case CB_GETCOUNT: return lb(c, LB_GETCOUNT, 0, 0);
    case CB_GETCURSEL: return cur(c);
    case CB_SETCURSEL: {
        int was = c->dropped && c->tracked == NOT_TRACKED ? cur(c) : NOT_TRACKED;
        LRESULT i = lb(c, LB_SETCURSEL, wp, 0);
        if (W(h) != w || !w->combo)
            return i;
        if (was != NOT_TRACKED && (int)wp != was && (i >= 0 || (int)wp == -1))
            c->tracked = was;
        if (i >= 0)
            lb(c, LB_SETTOPINDEX, (WPARAM)i, 0);
        if (W(h) == w && w->combo)
            show_item(w);
        return i;
    }
    case CB_GETLBTEXT: return lb(c, LB_GETTEXT, wp, lp);
    case CB_GETLBTEXTLEN: return lb(c, LB_GETTEXTLEN, wp, 0);
    case CB_FINDSTRING: return lb(c, LB_FINDSTRING, wp, lp);
    case CB_FINDSTRINGEXACT: return lb(c, LB_FINDSTRINGEXACT, wp, lp);
    case CB_SELECTSTRING: {
        LRESULT i = lb(c, LB_SELECTSTRING, wp, lp);
        if (i >= 0)
            show_item(w);
        return i;
    }
    case CB_GETITEMDATA: return lb(c, LB_GETITEMDATA, wp, 0);
    case CB_SETITEMDATA: return lb(c, LB_SETITEMDATA, wp, lp);
    case CB_GETTOPINDEX: return lb(c, LB_GETTOPINDEX, 0, 0);
    case CB_SETTOPINDEX: return lb(c, LB_SETTOPINDEX, wp, 0);
    case CB_GETITEMHEIGHT:
        return (int)wp == -1 ? c->fh : lb(c, LB_GETITEMHEIGHT, wp, 0);
    case CB_SETITEMHEIGHT:
        if ((int)wp != -1)
            return lb(c, LB_SETITEMHEIGHT, wp, lp);
        if (lp < 0 || lp > 255)
            return CB_ERR;
        if (kind(w) == CBS_SIMPLE) {
            struct wnd *l = W(c->list);
            set_height(w, (int)lp + 6 + (int)(rc_h(&l->wr)));
        } else {
            c->fh = (int)lp;
            set_height(w, c->fh + 6);
        }
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case CB_SHOWDROPDOWN:
        if (wp)
            drop(w);
        else
            close_up(w, 0);
        return TRUE;
    case CB_GETDROPPEDSTATE:
        return c->dropped || kind(w) == CBS_SIMPLE;
    case CB_GETDROPPEDCONTROLRECT:
        *(RECT *)lp = w->wr;
        if (kind(w) != CBS_SIMPLE) {
            ((RECT *)lp)->right = w->wr.left + list_width(w);
            ((RECT *)lp)->bottom += c->list_h;
        }
        return 1;
    case CB_GETDROPPEDWIDTH:
        return kind(w) == CBS_SIMPLE ? CB_ERR : list_width(w);
    case CB_SETDROPPEDWIDTH:
        if (kind(w) == CBS_SIMPLE)
            return CB_ERR;
        c->drop_w = (int)wp;
        return list_width(w);
    case CB_SETEXTENDEDUI:
        if (wp > 1 || kind(w) == CBS_SIMPLE)
            return CB_ERR;
        c->ext_ui = (int)wp;
        return 0;
    case CB_GETEXTENDEDUI: return c->ext_ui;
    case CB_LIMITTEXT:
        if (!c->edit)
            return CB_ERR;
        SendMessageA(c->edit, EM_LIMITTEXT, wp, 0);
        return 1;
    case CB_GETEDITSEL:
        return c->edit ? SendMessageA(c->edit, EM_GETSEL, wp, lp) : CB_ERR;
    case CB_SETEDITSEL:
        if (!c->edit)
            return CB_ERR;
        SendMessageA(c->edit, EM_SETSEL, (WPARAM)(short)LOWORD(lp), (LPARAM)(short)HIWORD(lp));
        return 1;
    case CB_DIR: return dir_fill(c->list, (UINT)wp, (LPCSTR)lp);
    case CB_INITSTORAGE: return lb(c, LB_INITSTORAGE, wp, lp);
    case CB_GETLOCALE: return lb(c, LB_GETLOCALE, 0, 0);
    case CB_SETLOCALE: return lb(c, LB_SETLOCALE, wp, 0);
    case CB_GETHORIZONTALEXTENT: return lb(c, LB_GETHORIZONTALEXTENT, 0, 0);
    case CB_SETHORIZONTALEXTENT: return lb(c, LB_SETHORIZONTALEXTENT, wp, 0);
    }
    return DefWindowProcA(h, m, wp, lp);
}

/* Windows 98's GetComboBoxInfo: where the selection field and the button
 * are (client coordinates), the button's state, and the three windows */
EXPORT BOOL WINAPI GetComboBoxInfo(HWND h, PCOMBOBOXINFO ci)
{
    struct wnd *w = W(h);
    if (!w || !w->combo)
        return fail(ERROR_INVALID_WINDOW_HANDLE);
    if (!ci || ci->cbSize != sizeof *ci)
        return fail(ERROR_INVALID_PARAMETER);
    struct cb *c = C(w);
    item_rect(w, &ci->rcItem);
    if (kind(w) == CBS_SIMPLE) {
        SetRectEmpty(&ci->rcButton);
        ci->stateButton = STATE_SYSTEM_INVISIBLE;
    } else {
        button_rect(w, &ci->rcButton);
        ci->stateButton = c->pushed ? STATE_SYSTEM_PRESSED : 0;
    }
    ci->hwndCombo = h;
    ci->hwndItem = c->edit;
    ci->hwndList = c->list;
    return TRUE;
}
