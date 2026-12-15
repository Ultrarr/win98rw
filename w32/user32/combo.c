/* USER32.DLL for win98rw: the COMBOBOX control.
 *
 * A combo box is a selection field and a LISTBOX that keeps the items.
 * CBS_SIMPLE shows an EDIT above the list, always open. CBS_DROPDOWN has
 * an EDIT and a button that drops the list down; CBS_DROPDOWNLIST has a
 * field that shows the selected item instead of the EDIT. The drop-down
 * list is a popup window owned by the combo box, which captures the mouse
 * while it is down. The CB_ messages mostly become LB_ messages.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

#define ID_LIST 1000
#define ID_EDIT 1001

struct cb {
    HWND edit, list;
    WNDPROC edit_proc;              /* the EDIT's own procedure (we subclass it) */
    int fh;                         /* height of the selection field */
    int list_h;                     /* height of the dropped list */
    int drop_w;                     /* CB_SETDROPPEDWIDTH */
    int dropped, focus, ext_ui;
    int opening;                    /* the button press that dropped the list is down */
    int sel_on_drop;
    int quiet;                      /* our own text change: no CBN_EDIT* */
    HFONT font;
};

/* Puts text into the edit field without the EN_UPDATE/EN_CHANGE the edit
 * sends for WM_SETTEXT turning into CBN_EDITUPDATE/CBN_EDITCHANGE. */
static BOOL quiet_text(struct cb *c, const char *s)
{
    c->quiet++;
    BOOL r = SetWindowTextA(c->edit, s);
    c->quiet--;
    return r;
}

static struct cb *C(struct wnd *w) { return (struct cb *)w->ctl; }
static int kind(struct wnd *w) { return (int)(w->style & 3); }   /* CBS_SIMPLE 1, DROPDOWN 2, DROPDOWNLIST 3 */
static LRESULT lb(struct cb *c, UINT m, WPARAM wp, LPARAM lp) { return SendMessageA(c->list, m, wp, lp); }
static int button_w(void) { return GetSystemMetrics(SM_CXVSCROLL); }

static void button_rect(struct wnd *w, RECT *r)
{
    GetClientRect(w->h, r);
    InflateRect(r, -2, -2);
    r->left = imax(r->right - button_w(), r->left);
}

static void text_rect(struct wnd *w, RECT *r)
{
    GetClientRect(w->h, r);
    InflateRect(r, -2, -2);
    r->right -= button_w();
}

static void notify(struct wnd *w, int code) { notify_parent(w, code); }

/* the EDIT shows the selected item */
static void edit_from_list(struct wnd *w)
{
    struct cb *c = C(w);
    if (c->edit) {
        int i = (int)lb(c, LB_GETCURSEL, 0, 0);
        int n = i >= 0 ? (int)lb(c, LB_GETTEXTLEN, (WPARAM)i, 0) : 0;
        char *s = mem_alloc((unsigned)imax(n, 0) + 5);
        if (!s)
            return;
        s[0] = 0;
        if (i >= 0)
            lb(c, LB_GETTEXT, (WPARAM)i, (LPARAM)s);
        quiet_text(c, s);
        SendMessageA(c->edit, EM_SETSEL, 0, -1);
        mem_free(s);
    }
    InvalidateRect(w->h, NULL, FALSE);
}

static void layout(struct wnd *w)
{
    struct cb *c = C(w);
    RECT r;
    GetClientRect(w->h, &r);
    if (kind(w) == CBS_SIMPLE) {
        if (c->edit) MoveWindow(c->edit, 0, 0, r.right, c->fh, TRUE);
        if (c->list) MoveWindow(c->list, 0, c->fh, r.right, imax(r.bottom - c->fh, 0), TRUE);
    } else if (c->edit) {
        RECT t;
        text_rect(w, &t);
        MoveWindow(c->edit, t.left + 1, t.top + 1, imax(t.right - t.left - 1, 0), imax(t.bottom - t.top - 2, 0), TRUE);
    }
}

static void drop(struct wnd *w)
{
    struct cb *c = C(w);
    if (c->dropped || kind(w) == CBS_SIMPLE || (w->style & WS_DISABLED))
        return;
    notify(w, CBN_DROPDOWN);
    if (!W(w->h))
        return;
    c->sel_on_drop = (int)lb(c, LB_GETCURSEL, 0, 0);
    int n = (int)lb(c, LB_GETCOUNT, 0, 0), ih = (int)lb(c, LB_GETITEMHEIGHT, 0, 0);
    int h = imin(c->list_h, imax(n, 1) * ih + 2);
    if (w->style & CBS_NOINTEGRALHEIGHT)
        h = c->list_h;
    int width = imax(c->drop_w, w->wr.right - w->wr.left);
    int x = w->wr.left, y = w->wr.bottom;
    if (y + h > scr_h && w->wr.top - h >= 0)
        y = w->wr.top - h;
    SetWindowPos(c->list, HWND_TOPMOST, x, y, width, h, SWP_SHOWWINDOW | SWP_NOACTIVATE);
    if (c->sel_on_drop >= 0)
        lb(c, LB_SETCURSEL, (WPARAM)c->sel_on_drop, 0);
    c->dropped = 1;
    SetCapture(w->h);
    InvalidateRect(w->h, NULL, FALSE);
}

static void close_up(struct wnd *w, int ok)
{
    struct cb *c = C(w);
    if (!c->dropped)
        return;
    c->dropped = 0;
    c->opening = 0;
    ShowWindow(c->list, SW_HIDE);
    if (GetCapture() == w->h)
        ReleaseCapture();
    int now = (int)lb(c, LB_GETCURSEL, 0, 0);
    if (ok) {
        notify(w, CBN_SELENDOK);
        if (!W(w->h))
            return;
        if (now != c->sel_on_drop) {
            edit_from_list(w);
            notify(w, CBN_SELCHANGE);
        }
    } else {
        notify(w, CBN_SELENDCANCEL);
        if (!W(w->h))
            return;
        lb(c, LB_SETCURSEL, (WPARAM)c->sel_on_drop, 0);
    }
    InvalidateRect(w->h, NULL, FALSE);
    notify(w, CBN_CLOSEUP);
}

/* a key that moves the selection; 1 if it was one */
static int key_select(struct wnd *w, int vk)
{
    struct cb *c = C(w);
    int n = (int)lb(c, LB_GETCOUNT, 0, 0), i = (int)lb(c, LB_GETCURSEL, 0, 0), to;
    int ih = (int)lb(c, LB_GETITEMHEIGHT, 0, 0), page = imax(c->list_h / imax(ih, 1) - 1, 1);
    switch (vk) {
    case VK_UP: case VK_LEFT: to = i < 0 ? 0 : i - 1; break;
    case VK_DOWN: case VK_RIGHT: to = i + 1; break;
    case VK_PRIOR: to = i - page; break;
    case VK_NEXT: to = i < 0 ? page - 1 : i + page; break;
    case VK_HOME: to = 0; break;
    case VK_END: to = n - 1; break;
    default: return 0;
    }
    if (kind(w) != CBS_DROPDOWNLIST && (vk == VK_LEFT || vk == VK_RIGHT || vk == VK_HOME || vk == VK_END))
        return 0;                   /* the EDIT's own */
    if (!n)
        return 1;
    to = imax(imin(to, n - 1), 0);
    if (to == i)
        return 1;
    lb(c, LB_SETCURSEL, (WPARAM)to, 0);
    if (!c->dropped) {
        edit_from_list(w);
        notify(w, CBN_SELCHANGE);
    }
    return 1;
}

/* keys for the drop-down: 1 if taken */
static int key_common(struct wnd *w, UINT m, int vk)
{
    struct cb *c = C(w);
    if ((m == WM_KEYDOWN && vk == VK_F4) || (m == WM_SYSKEYDOWN && (vk == VK_DOWN || vk == VK_UP))) {
        if (c->dropped)
            close_up(w, 1);
        else
            drop(w);
        return 1;
    }
    if (m != WM_KEYDOWN)
        return 0;
    if (c->dropped && (vk == VK_RETURN || vk == VK_ESCAPE)) {
        close_up(w, vk == VK_RETURN);
        return 1;
    }
    if (c->ext_ui && !c->dropped && vk == VK_DOWN && kind(w) != CBS_SIMPLE) {
        drop(w);
        return 1;
    }
    return key_select(w, vk);
}

/* the EDIT of a combo box: arrows and F4 belong to the combo box */
static LRESULT WINAPI cb_edit_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct wnd *e = W(h), *w = e ? e->parent : NULL;
    struct cb *c = w ? C(w) : NULL;
    if (!c)
        return DefWindowProcA(h, m, wp, lp);
    if ((m == WM_KEYDOWN || m == WM_SYSKEYDOWN) && key_common(w, m, (int)wp))
        return 0;
    if (m == WM_CHAR && c->dropped && (wp == '\r' || wp == 27))
        return 0;
    if (m == WM_GETDLGCODE) {
        LRESULT r = CallWindowProcA(c->edit_proc, h, m, wp, lp) | DLGC_WANTARROWS;
        return c->dropped ? r | DLGC_WANTALLKEYS : r;
    }
    return CallWindowProcA(c->edit_proc, h, m, wp, lp);
}

static void paint(struct wnd *w, HDC dc)
{
    struct cb *c = C(w);
    RECT r;
    GetClientRect(w->h, &r);
    HWND p = w->parent && w->parent != desktop ? w->parent->h : w->h;
    int k = kind(w);
    HBRUSH bg = (HBRUSH)SendMessageA(p, k == CBS_DROPDOWNLIST ? WM_CTLCOLORLISTBOX : WM_CTLCOLOREDIT,
                                     (WPARAM)dc, (LPARAM)w->h);
    if (!bg)
        bg = sysbrush(COLOR_WINDOW);
    if (k == CBS_SIMPLE) {
        if (r.bottom > c->fh) {
            RECT gap = r;
            gap.top = c->fh;
            FillRect(dc, &gap, sysbrush(COLOR_BTNFACE));
        }
        return;
    }
    draw_edge(dc, &r, EDGE_SUNKEN, BF_RECT);
    RECT t;
    text_rect(w, &t);
    FillRect(dc, &t, bg);
    RECT b;
    button_rect(w, &b);
    int en = !(w->style & WS_DISABLED);
    draw_button_face(dc, &b, c->dropped && c->opening, 0);
    sb_arrow(dc, &b, 1, en, c->dropped && c->opening);
    if (k != CBS_DROPDOWNLIST)
        return;
    int i = (int)lb(c, LB_GETCURSEL, 0, 0);
    int hilite = c->focus && !c->dropped;
    if (w->style & (CBS_OWNERDRAWFIXED | CBS_OWNERDRAWVARIABLE)) {
        RECT ir = t;
        InflateRect(&ir, -1, -1);
        DRAWITEMSTRUCT di = { ODT_COMBOBOX, (UINT)(u32)w->menu, (UINT)i, ODA_DRAWENTIRE,
                              ODS_COMBOBOXEDIT | (hilite ? ODS_SELECTED | ODS_FOCUS : 0) | (en ? 0 : ODS_DISABLED),
                              w->h, dc, ir, i >= 0 ? (ULONG_PTR)lb(c, LB_GETITEMDATA, (WPARAM)i, 0) : 0 };
        if (w->parent && w->parent != desktop)
            SendMessageA(w->parent->h, WM_DRAWITEM, di.CtlID, (LPARAM)&di);
        return;
    }
    RECT sel = t;
    InflateRect(&sel, -1, -1);
    if (hilite)
        FillRect(dc, &sel, sysbrush(COLOR_HIGHLIGHT));
    if (i >= 0) {
        int n = (int)lb(c, LB_GETTEXTLEN, (WPARAM)i, 0);
        char *s = mem_alloc((unsigned)imax(n, 0) + 5);
        if (s) {
            lb(c, LB_GETTEXT, (WPARAM)i, (LPARAM)s);
            HFONT of = SelectObject(dc, ctl_font(c->font));
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, !en ? syscolor(COLOR_GRAYTEXT) : hilite ? syscolor(COLOR_HIGHLIGHTTEXT) : GetTextColor(dc));
            RECT tt = sel;
            tt.left += 2;
            DrawTextA(dc, s, -1, &tt, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX | DT_VCENTER);
            SelectObject(dc, of);
            mem_free(s);
        }
    }
    if (hilite)
        DrawFocusRect(dc, &sel);
}

/* screen point in the dropped list's client area: its item, else -1 */
static int list_item_at(struct cb *c, int sx, int sy)
{
    struct wnd *l = W(c->list);
    if (!l || sx < l->cr.left || sx >= l->cr.right || sy < l->cr.top || sy >= l->cr.bottom)
        return -1;
    LRESULT r = lb(c, LB_ITEMFROMPOINT, 0, MAKELPARAM(sx - l->cr.left, sy - l->cr.top));
    return HIWORD(r) ? -1 : (int)LOWORD(r);
}

static int in_rect(const RECT *r, int x, int y) { return x >= r->left && x < r->right && y >= r->top && y < r->bottom; }

/* the list's text as a fresh copy (WM_GETTEXT of a CBS_DROPDOWNLIST) */
static LRESULT sel_text(struct wnd *w, char *out, int size)
{
    struct cb *c = C(w);
    int i = (int)lb(c, LB_GETCURSEL, 0, 0);
    int n = i >= 0 ? (int)lb(c, LB_GETTEXTLEN, (WPARAM)i, 0) : 0;
    if (!out)
        return imax(n, 0);
    if (size <= 0)
        return 0;
    out[0] = 0;
    if (n <= 0)
        return 0;
    char *s = mem_alloc((unsigned)n + 5);
    if (!s)
        return 0;
    lb(c, LB_GETTEXT, (WPARAM)i, (LPARAM)s);
    strncpy_(out, s, (unsigned)size);
    mem_free(s);
    return (LRESULT)strlen(out);
}

LRESULT WINAPI combo_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct wnd *w = W(h);
    if (!w)
        return 0;
    struct cb *c = C(w);
    if (!c && m != WM_NCCREATE)
        return DefWindowProcA(h, m, wp, lp);
    switch (m) {
    case WM_NCCREATE:
        c = mem_alloc(sizeof *c);
        if (!c)
            return FALSE;
        w->ctl = c;
        c->fh = 22;
        w->style &= ~(WS_VSCROLL | WS_HSCROLL);    /* they are the list's */
        break;
    case WM_CREATE: {
        CREATESTRUCTA *cs = (CREATESTRUCTA *)lp;
        DWORD ls = WS_VSCROLL | WS_BORDER;
        if (w->style & CBS_SORT) ls |= LBS_SORT;
        if (w->style & CBS_OWNERDRAWFIXED) ls |= LBS_OWNERDRAWFIXED;
        if (w->style & CBS_OWNERDRAWVARIABLE) ls |= LBS_OWNERDRAWVARIABLE;
        if (w->style & CBS_HASSTRINGS) ls |= LBS_HASSTRINGS;
        if (w->style & CBS_DISABLENOSCROLL) ls |= LBS_DISABLENOSCROLL;
        HINSTANCE inst = cs->hInstance;
        if (kind(w) == CBS_SIMPLE)
            c->list = CreateWindowExA(0, "ListBox", NULL, ls | WS_CHILD | WS_VISIBLE | LBS_NOTIFY,
                                      0, c->fh, cs->cx, imax(cs->cy - c->fh, 0), h, (HMENU)ID_LIST, inst, NULL);
        else
            c->list = CreateWindowExA(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, "ListBox", NULL, ls | WS_POPUP,
                                      0, 0, cs->cx, 100, h, NULL, inst, NULL);
        if (!c->list)
            return -1;
        int ih = (int)lb(c, LB_GETITEMHEIGHT, 0, 0);
        if (!(w->style & (CBS_OWNERDRAWFIXED | CBS_OWNERDRAWVARIABLE)))
            c->fh = ih + 6;
        c->list_h = imax(cs->cy - c->fh, ih + 2);
        if (kind(w) != CBS_DROPDOWNLIST) {
            DWORD es = WS_CHILD | WS_VISIBLE | (kind(w) == CBS_SIMPLE ? WS_BORDER : 0);
            if (w->style & CBS_AUTOHSCROLL) es |= ES_AUTOHSCROLL;
            if (w->style & CBS_LOWERCASE) es |= ES_LOWERCASE;
            if (w->style & CBS_UPPERCASE) es |= ES_UPPERCASE;
            if (w->style & CBS_OEMCONVERT) es |= ES_OEMCONVERT;
            c->edit = CreateWindowExA(0, "Edit", cs->lpszName ? cs->lpszName : "", es, 0, 0, 10, 10,
                                      h, (HMENU)ID_EDIT, inst, NULL);
            if (!c->edit)
                return -1;
            c->edit_proc = (WNDPROC)SetWindowLongA(c->edit, GWL_WNDPROC, (LONG)cb_edit_proc);
        }
        if (kind(w) != CBS_SIMPLE)
            SetWindowPos(h, NULL, 0, 0, cs->cx, c->fh, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        layout(w);
        return 0;
    }
    case WM_DESTROY:
        if (c->dropped) {
            c->dropped = 0;
            if (GetCapture() == h)
                ReleaseCapture();
        }
        if (c->list && kind(w) != CBS_SIMPLE)
            DestroyWindow(c->list);
        c->list = NULL;
        return 0;
    case WM_NCDESTROY:
        mem_free(c);
        w->ctl = NULL;
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        paint(w, dc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_SIZE:
        layout(w);
        return 0;
    case WM_ENABLE:
        if (c->edit) EnableWindow(c->edit, (BOOL)wp);
        if (c->list) EnableWindow(c->list, (BOOL)wp);
        if (!wp) close_up(w, 0);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_SETFONT:
        c->font = (HFONT)wp;
        if (c->edit) SendMessageA(c->edit, WM_SETFONT, wp, lp);
        if (c->list) SendMessageA(c->list, WM_SETFONT, wp, lp);
        if (lp) InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_GETFONT:
        return (LRESULT)c->font;
    case WM_SETFOCUS:
        if (c->edit) {
            SetFocus(c->edit);
            return 0;
        }
        c->focus = 1;
        InvalidateRect(h, NULL, FALSE);
        notify(w, CBN_SETFOCUS);
        return 0;
    case WM_KILLFOCUS:
        if (c->edit)
            return 0;
        c->focus = 0;
        close_up(w, 0);
        InvalidateRect(h, NULL, FALSE);
        notify(w, CBN_KILLFOCUS);
        return 0;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS | DLGC_WANTCHARS | (c->dropped ? DLGC_WANTALLKEYS : 0);
    case WM_KEYDOWN: case WM_SYSKEYDOWN:
        if (key_common(w, m, (int)wp))
            return 0;
        break;
    case WM_CHAR:
        if (kind(w) == CBS_DROPDOWNLIST && wp >= ' ') {
            char s[2] = { (char)wp, 0 };
            int i = (int)lb(c, LB_FINDSTRING, (WPARAM)lb(c, LB_GETCURSEL, 0, 0), (LPARAM)s);
            if (i >= 0 && i != (int)lb(c, LB_GETCURSEL, 0, 0)) {
                lb(c, LB_SETCURSEL, (WPARAM)i, 0);
                if (!c->dropped) {
                    edit_from_list(w);
                    notify(w, CBN_SELCHANGE);
                }
            }
        }
        return 0;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: {
        int sx = (short)LOWORD(lp) + w->cr.left, sy = (short)HIWORD(lp) + w->cr.top;
        if (c->dropped) {
            struct wnd *l = W(c->list);
            if (l && in_rect(&l->cr, sx, sy))
                return 0;           /* chosen when the button comes up */
            if (l && in_rect(&l->wr, sx, sy)) {
                sb_track(l, SB_VERT, sx, sy);
                return 0;
            }
            close_up(w, 0);         /* elsewhere, the field and the button too */
            return 0;
        }
        RECT b;
        button_rect(w, &b);
        int lx = (short)LOWORD(lp), ly = (short)HIWORD(lp);
        if (kind(w) == CBS_DROPDOWNLIST || (kind(w) == CBS_DROPDOWN && in_rect(&b, lx, ly))) {
            SetFocus(c->edit ? c->edit : h);
            drop(w);
            c->opening = 1;
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    }
    case WM_MOUSEMOVE:
        if (c->dropped) {
            int i = list_item_at(c, (short)LOWORD(lp) + w->cr.left, (short)HIWORD(lp) + w->cr.top);
            if (i >= 0 && i != (int)lb(c, LB_GETCURSEL, 0, 0))
                lb(c, LB_SETCURSEL, (WPARAM)i, 0);
        }
        return 0;
    case WM_LBUTTONUP:
        if (c->dropped) {
            int i = list_item_at(c, (short)LOWORD(lp) + w->cr.left, (short)HIWORD(lp) + w->cr.top);
            int was_opening = c->opening;
            c->opening = 0;
            InvalidateRect(h, NULL, FALSE);
            if (i >= 0) {
                lb(c, LB_SETCURSEL, (WPARAM)i, 0);
                close_up(w, 1);
            } else if (!was_opening) {
                close_up(w, 0);
            }
        }
        return 0;
    case WM_CAPTURECHANGED:
        if (c->dropped && (HWND)lp != h)
            close_up(w, 0);
        return 0;
    case WM_COMMAND: {
        int id = LOWORD(wp), code = HIWORD(wp);
        if (id == ID_EDIT && (HWND)lp == c->edit) {
            switch (code) {
            case EN_CHANGE: if (!c->quiet) notify(w, CBN_EDITCHANGE); break;
            case EN_UPDATE: if (!c->quiet) notify(w, CBN_EDITUPDATE); break;
            case EN_SETFOCUS: c->focus = 1; notify(w, CBN_SETFOCUS); break;
            case EN_KILLFOCUS: c->focus = 0; close_up(w, 0); notify(w, CBN_KILLFOCUS); break;
            }
        } else if (id == ID_LIST && (HWND)lp == c->list) {
            if (code == LBN_SELCHANGE) {
                edit_from_list(w);
                notify(w, CBN_SELCHANGE);
            } else if (code == LBN_DBLCLK) {
                notify(w, CBN_DBLCLK);
            }
        }
        return 0;
    }
    case WM_DRAWITEM: case WM_MEASUREITEM: case WM_DELETEITEM: case WM_COMPAREITEM:
        /* the list's owner-draw messages, as the combo box's own */
        if (!w->parent || w->parent == desktop)
            return 0;
        if (m == WM_DRAWITEM) {
            DRAWITEMSTRUCT *d = (DRAWITEMSTRUCT *)lp;
            d->CtlType = ODT_COMBOBOX; d->CtlID = (UINT)(u32)w->menu; d->hwndItem = h;
        } else if (m == WM_MEASUREITEM) {
            MEASUREITEMSTRUCT *mi = (MEASUREITEMSTRUCT *)lp;
            mi->CtlType = ODT_COMBOBOX; mi->CtlID = (UINT)(u32)w->menu;
        }
        return SendMessageA(w->parent->h, m, (WPARAM)(u32)w->menu, lp);
    case WM_CTLCOLORLISTBOX: case WM_CTLCOLOREDIT:
        if (w->parent && w->parent != desktop)
            return SendMessageA(w->parent->h, m, wp, lp);
        break;
    case WM_SETTEXT:
        if (c->edit)
            return quiet_text(c, (LPCSTR)lp);
        if (lp) {
            int i = (int)lb(c, LB_FINDSTRINGEXACT, (WPARAM)-1, lp);
            if (i < 0)
                return CB_ERR;
            lb(c, LB_SETCURSEL, (WPARAM)i, 0);
            InvalidateRect(h, NULL, FALSE);
        }
        return TRUE;
    case WM_GETTEXT:
        if (c->edit)
            return GetWindowTextA(c->edit, (LPSTR)lp, (int)wp);
        return sel_text(w, (char *)lp, (int)wp);
    case WM_GETTEXTLENGTH:
        if (c->edit)
            return GetWindowTextLengthA(c->edit);
        return sel_text(w, NULL, 0);

    case CB_ADDSTRING: return lb(c, LB_ADDSTRING, wp, lp);
    case CB_INSERTSTRING: return lb(c, LB_INSERTSTRING, wp, lp);
    case CB_DELETESTRING: {
        LRESULT r = lb(c, LB_DELETESTRING, wp, lp);
        InvalidateRect(h, NULL, FALSE);
        return r;
    }
    case CB_RESETCONTENT:
        lb(c, LB_RESETCONTENT, 0, 0);
        if (c->edit)
            quiet_text(c, "");
        InvalidateRect(h, NULL, FALSE);
        return CB_OKAY;
    case CB_GETCOUNT: return lb(c, LB_GETCOUNT, 0, 0);
    case CB_GETCURSEL: return lb(c, LB_GETCURSEL, 0, 0);
    case CB_SETCURSEL: {
        LRESULT r = lb(c, LB_SETCURSEL, wp, 0);
        edit_from_list(w);
        return r;
    }
    case CB_GETLBTEXT: return lb(c, LB_GETTEXT, wp, lp);
    case CB_GETLBTEXTLEN: return lb(c, LB_GETTEXTLEN, wp, 0);
    case CB_FINDSTRING: return lb(c, LB_FINDSTRING, wp, lp);
    case CB_FINDSTRINGEXACT: return lb(c, LB_FINDSTRINGEXACT, wp, lp);
    case CB_SELECTSTRING: {
        int i = (int)lb(c, LB_FINDSTRING, wp, lp);
        if (i >= 0) {
            lb(c, LB_SETCURSEL, (WPARAM)i, 0);
            edit_from_list(w);
        }
        return i;
    }
    case CB_GETITEMDATA: return lb(c, LB_GETITEMDATA, wp, 0);
    case CB_SETITEMDATA: return lb(c, LB_SETITEMDATA, wp, lp);
    case CB_GETTOPINDEX: return lb(c, LB_GETTOPINDEX, 0, 0);
    case CB_SETTOPINDEX: return lb(c, LB_SETTOPINDEX, wp, 0) == LB_ERR ? CB_ERR : 0;
    case CB_GETITEMHEIGHT:
        return (int)wp == -1 ? c->fh - 6 : lb(c, LB_GETITEMHEIGHT, wp, 0);
    case CB_SETITEMHEIGHT:
        if ((int)wp == -1) {
            c->fh = LOWORD(lp) + 6;
            if (kind(w) != CBS_SIMPLE)
                SetWindowPos(h, NULL, 0, 0, w->wr.right - w->wr.left, c->fh, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            layout(w);
            return 0;
        }
        return lb(c, LB_SETITEMHEIGHT, wp, lp);
    case CB_SHOWDROPDOWN:
        if (wp)
            drop(w);
        else
            close_up(w, 1);
        return TRUE;
    case CB_GETDROPPEDSTATE:
        return c->dropped;
    case CB_GETDROPPEDCONTROLRECT: {
        RECT *r = (RECT *)lp;
        rc_set(r, w->wr.left, w->wr.top, w->wr.left + imax(c->drop_w, w->wr.right - w->wr.left),
               w->wr.bottom + c->list_h);
        return CB_OKAY;
    }
    case CB_GETDROPPEDWIDTH:
        return imax(c->drop_w, w->wr.right - w->wr.left);
    case CB_SETDROPPEDWIDTH:
        c->drop_w = (int)wp;
        return imax(c->drop_w, w->wr.right - w->wr.left);
    case CB_SETEXTENDEDUI: c->ext_ui = wp != 0; return CB_OKAY;
    case CB_GETEXTENDEDUI: return c->ext_ui;
    case CB_LIMITTEXT:
        if (!c->edit)
            return CB_ERR;
        SendMessageA(c->edit, EM_LIMITTEXT, wp, 0);
        return TRUE;
    case CB_GETEDITSEL:
        return c->edit ? SendMessageA(c->edit, EM_GETSEL, wp, lp) : CB_ERR;
    case CB_SETEDITSEL:
        if (!c->edit)
            return CB_ERR;
        SendMessageA(c->edit, EM_SETSEL, (WPARAM)(short)LOWORD(lp), (LPARAM)(short)HIWORD(lp));
        return TRUE;
    case CB_DIR: return c->list ? dir_fill(c->list, LB_ADDSTRING, (UINT)wp, (LPCSTR)lp) : CB_ERR;
    case CB_INITSTORAGE: return (LRESULT)wp;
    case CB_GETLOCALE: return 0x0409;
    case CB_SETLOCALE: return 0x0409;
    case CB_GETHORIZONTALEXTENT: return 0;
    case CB_SETHORIZONTALEXTENT: return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

/* Windows 98's GetComboBoxInfo: where the selection field and the button
 * are (client coordinates), the button's state, and the three windows */
EXPORT BOOL WINAPI GetComboBoxInfo(HWND h, PCOMBOBOXINFO ci)
{
    struct wnd *w = W(h);
    if (!w || !w->cls || w->cls->wc.lpfnWndProc != combo_proc || !C(w)) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    if (!ci || ci->cbSize != sizeof *ci) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    struct cb *c = C(w);
    if (kind(w) == CBS_SIMPLE) {
        GetClientRect(h, &ci->rcItem);
        InflateRect(&ci->rcItem, -2, -2);
        ci->rcItem.bottom = ci->rcItem.top + c->fh;
        SetRectEmpty(&ci->rcButton);
        ci->stateButton = STATE_SYSTEM_INVISIBLE;
    } else {
        text_rect(w, &ci->rcItem);
        button_rect(w, &ci->rcButton);
        ci->stateButton = c->dropped && c->opening ? STATE_SYSTEM_PRESSED : 0;
    }
    ci->hwndCombo = h;
    ci->hwndItem = c->edit ? c->edit : h;
    ci->hwndList = c->list;
    return TRUE;
}
