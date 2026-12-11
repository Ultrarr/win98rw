/* COMCTL32.DLL for win98rw: the list view (SysListView32).
 *
 * The four views: large icons (a grid of 32x32 icons over two lines of
 * text), small icons (a grid of rows), list (columns of rows, scrolled
 * sideways) and report (rows with sub-items under a SysHeader32). Items
 * keep text (or LPSTR_TEXTCALLBACK: asked with LVN_GETDISPINFO), an image,
 * a state (selected, focused, cut, drop-highlighted, the state image
 * index for LVS_EX_CHECKBOXES) and an lParam. LVS_OWNERDATA lists are a
 * count of items whose text and images are all asked for. Report lists
 * with LVS_OWNERDRAWFIXED send WM_DRAWITEM; NM_CUSTOMDRAW is sent at the
 * paint and item levels. State changes go through LVN_ITEMCHANGING and
 * LVN_ITEMCHANGED; mouse and keys give NM_CLICK, NM_DBLCLK, NM_RCLICK,
 * NM_RETURN, LVN_KEYDOWN and LVN_COLUMNCLICK. Items are not arranged by
 * hand (LVM_SETITEMPOSITION is ignored) and labels are not edited in
 * place.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cc.h"

#define CB_TEXT ((char *)1)         /* LPSTR_TEXTCALLBACK, as stored */
struct lvitem {
    char *text;                     /* own copy, CB_TEXT or NULL */
    char **sub;                     /* sub-item texts 1..nsub */
    int nsub;
    int image, indent;
    UINT state;
    LPARAM lp;
};
struct col {
    int fmt, sub;
};
struct lv {
    struct lvitem *it;
    int n, cap;
    struct col *col;
    int ncol, colcap;
    HWND hdr;
    HIMAGELIST il[3];               /* LVSIL_NORMAL, LVSIL_SMALL, LVSIL_STATE */
    HFONT font;
    COLORREF bk, fg, textbk;
    DWORD exs;
    UINT cbmask;
    int top;                        /* first row (list view: first column) */
    int hpos;                       /* report: pixels scrolled sideways */
    int focus, anchor;
    int rowh, hdrh, colw, cellw, cellh, measured;
    int in_scroll, lbutton_item, rclick;
    int listcolw;                   /* LVM_SETCOLUMNWIDTH in list view */
    int noredraw;                   /* WM_SETREDRAW FALSE */
    HWND edit;                      /* label being edited */
    int edit_item, ending;
};

static DWORD view(HWND h) { return GetWindowLongA(h, GWL_STYLE) & LVS_TYPEMASK; }

static LRESULT lvnotify(HWND h, UINT code, int i, int sub, UINT newst, UINT oldst, UINT changed, LPARAM lp)
{
    NMLISTVIEW n;
    memset(&n, 0, sizeof n);
    n.iItem = i;
    n.iSubItem = sub;
    n.uNewState = newst;
    n.uOldState = oldst;
    n.uChanged = changed;
    n.lParam = lp;
    return cc_notify(h, code, &n.hdr);
}

/* ------------------------------------------------------------- texts */

static const char *item_text(HWND h, struct lv *v, int i, int sub, char *buf, int n)
{
    struct lvitem *it = &v->it[i];
    const char *t = sub == 0 ? it->text : sub <= it->nsub ? it->sub[sub - 1] : NULL;
    if (t != CB_TEXT)
        return t ? t : "";
    NMLVDISPINFOA d;
    memset(&d, 0, sizeof d);
    d.item.mask = LVIF_TEXT;
    d.item.iItem = i;
    d.item.iSubItem = sub;
    d.item.pszText = buf;
    d.item.cchTextMax = n;
    d.item.lParam = it->lp;
    buf[0] = 0;
    cc_notify(h, LVN_GETDISPINFOA, &d.hdr);
    return d.item.pszText && d.item.pszText != LPSTR_TEXTCALLBACKA ? d.item.pszText : "";
}

static int item_image(HWND h, struct lv *v, int i)
{
    struct lvitem *it = &v->it[i];
    if (it->image != I_IMAGECALLBACK)
        return it->image;
    NMLVDISPINFOA d;
    memset(&d, 0, sizeof d);
    d.item.mask = LVIF_IMAGE;
    d.item.iItem = i;
    d.item.lParam = it->lp;
    d.item.iImage = -1;
    cc_notify(h, LVN_GETDISPINFOA, &d.hdr);
    return d.item.iImage;
}

static int text_width(HWND h, struct lv *v, const char *s)
{
    if (!s || !*s)
        return 0;
    HDC dc = GetDC(h);
    HGDIOBJ o = SelectObject(dc, v->font ? v->font : cc_font());
    SIZE sz;
    GetTextExtentPoint32A(dc, s, (int)strlen(s), &sz);
    SelectObject(dc, o);
    ReleaseDC(h, dc);
    return sz.cx;
}

static char *set_text(char *old, const char *s)
{
    if (old && old != CB_TEXT)
        mem_free(old);
    return s == LPSTR_TEXTCALLBACKA ? CB_TEXT : cc_strdup(s);
}

/* ------------------------------------------------------------ layout */

static void client(HWND h, struct lv *v, RECT *r)
{
    GetClientRect(h, r);
    if (view(h) == LVS_REPORT)
        r->top += v->hdrh;
}

static int col_width(struct lv *v, int c)
{
    HDITEMA hi;
    hi.mask = HDI_WIDTH;
    hi.cxy = 0;
    if (v->hdr)
        SendMessageA(v->hdr, HDM_GETITEMA, c, (LPARAM)&hi);
    return hi.cxy;
}

static int total_width(struct lv *v)
{
    int w = 0;
    for (int c = 0; c < v->ncol; c++)
        w += col_width(v, c);
    return w;
}

static void metrics(HWND h, struct lv *v)
{
    HDC dc = GetDC(h);
    HGDIOBJ o = SelectObject(dc, v->font ? v->font : cc_font());
    TEXTMETRICA tm;
    GetTextMetricsA(dc, &tm);
    SelectObject(dc, o);
    ReleaseDC(h, dc);
    int sx = 0, sy = 0, lx = 32, ly = 32;
    if (v->il[LVSIL_SMALL])
        ImageList_GetIconSize(v->il[LVSIL_SMALL], &sx, &sy);
    if (v->il[LVSIL_NORMAL])
        ImageList_GetIconSize(v->il[LVSIL_NORMAL], &lx, &ly);
    int stx = 0, sty = 0;
    if (v->il[LVSIL_STATE])
        ImageList_GetIconSize(v->il[LVSIL_STATE], &stx, &sty);
    if (v->exs & LVS_EX_CHECKBOXES)
        sty = imax(sty, 13);
    v->rowh = imax(tm.tmHeight + 1, imax(sy, sty) + 1);
    if ((GetWindowLongA(h, GWL_STYLE) & LVS_OWNERDRAWFIXED) && view(h) == LVS_REPORT && !v->measured) {
        MEASUREITEMSTRUCT mi;
        memset(&mi, 0, sizeof mi);
        mi.CtlType = ODT_LISTVIEW;
        mi.CtlID = GetDlgCtrlID(h);
        mi.itemHeight = v->rowh;
        SendMessageA(GetParent(h), WM_MEASUREITEM, mi.CtlID, (LPARAM)&mi);
        v->measured = (int)mi.itemHeight;
    }
    if (v->measured && view(h) == LVS_REPORT)
        v->rowh = v->measured;
    v->cellw = imax(lx + 32, 75);
    v->cellh = ly + 2 * tm.tmHeight + 8;
    /* list and small icon views: the widest label */
    int w = 0;
    if (v->listcolw)
        w = v->listcolw;
    else
        for (int i = 0; i < v->n && i < 2000; i++) {
            char b[260];
            w = imax(w, text_width(h, v, item_text(h, v, i, 0, b, sizeof b)));
        }
    v->colw = imax(w + sx + 10, 40);
}

static void place_header(HWND h, struct lv *v)
{
    if (!v->hdr)
        return;
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    if (view(h) != LVS_REPORT || (st & LVS_NOCOLUMNHEADER)) {
        ShowWindow(v->hdr, SW_HIDE);
        v->hdrh = 0;
        return;
    }
    RECT c;
    GetClientRect(h, &c);
    WINDOWPOS wp;
    HDLAYOUT l = { &c, &wp };
    SendMessageA(v->hdr, HDM_LAYOUT, 0, (LPARAM)&l);
    SetWindowPos(v->hdr, NULL, wp.x, wp.y, wp.cx, wp.cy, SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    v->hdrh = wp.cy;
}

/* rows that fit, and per row items for the grids */
static int rows_visible(HWND h, struct lv *v)
{
    RECT c;
    client(h, v, &c);
    int rh = view(h) == LVS_ICON ? v->cellh : v->rowh;
    return imax(1, (c.bottom - c.top) / imax(rh, 1));
}

static int per_row(HWND h, struct lv *v)
{
    RECT c;
    GetClientRect(h, &c);
    int w = view(h) == LVS_ICON ? v->cellw : v->colw;
    return imax(1, c.right / imax(w, 1));
}

/* lines of the scrolled unit: rows, or columns in list view */
static int lines(HWND h, struct lv *v)
{
    switch (view(h)) {
    case LVS_REPORT: return v->n;
    case LVS_LIST: return (v->n + rows_visible(h, v) - 1) / rows_visible(h, v);
    default: return (v->n + per_row(h, v) - 1) / per_row(h, v);
    }
}

static int page(HWND h, struct lv *v)
{
    if (view(h) == LVS_LIST) {
        RECT c;
        GetClientRect(h, &c);
        return imax(1, c.right / v->colw);
    }
    return rows_visible(h, v);
}

static void item_rect(HWND h, struct lv *v, int i, RECT *r)
{
    RECT c;
    client(h, v, &c);
    switch (view(h)) {
    case LVS_REPORT:
        r->left = -v->hpos;
        r->right = r->left + imax(total_width(v), 1);
        r->top = c.top + (i - v->top) * v->rowh;
        r->bottom = r->top + v->rowh;
        break;
    case LVS_LIST: {
        int rows = rows_visible(h, v);
        r->left = (i / rows - v->top) * v->colw;
        r->right = r->left + v->colw;
        r->top = (i % rows) * v->rowh;
        r->bottom = r->top + v->rowh;
        break;
    }
    case LVS_SMALLICON: {
        int pr = per_row(h, v);
        r->left = (i % pr) * v->colw;
        r->right = r->left + v->colw;
        r->top = (i / pr - v->top) * v->rowh;
        r->bottom = r->top + v->rowh;
        break;
    }
    default: {
        int pr = per_row(h, v);
        r->left = (i % pr) * v->cellw;
        r->right = r->left + v->cellw;
        r->top = (i / pr - v->top) * v->cellh;
        r->bottom = r->top + v->cellh;
    }
    }
}

static void update_scroll(HWND h, struct lv *v)
{
    if (v->in_scroll)
        return;
    v->in_scroll = 1;
    int vert = view(h) != LVS_LIST, total = lines(h, v), pg = page(h, v);
    if (v->top > imax(0, total - pg))
        v->top = imax(0, total - pg);
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    int need = total > pg && !(st & LVS_NOSCROLL);
    ShowScrollBar(h, vert ? SB_HORZ : SB_VERT, FALSE);
    ShowScrollBar(h, vert ? SB_VERT : SB_HORZ, need);
    SCROLLINFO si = { sizeof si, SIF_ALL, 0, total - 1, (UINT)pg, v->top, 0 };
    if (need)       /* a range to scroll shows the bar (LVS_NOSCROLL) */
        SetScrollInfo(h, vert ? SB_VERT : SB_HORZ, &si, TRUE);
    if (view(h) == LVS_REPORT) {
        RECT c;
        GetClientRect(h, &c);
        int tw = total_width(v), hneed = tw > c.right && !(st & LVS_NOSCROLL);
        if (!hneed)
            v->hpos = 0;
        v->hpos = imin(v->hpos, imax(0, tw - c.right));
        ShowScrollBar(h, SB_HORZ, hneed);
        SCROLLINFO hi = { sizeof hi, SIF_ALL, 0, tw - 1, (UINT)c.right, v->hpos, 0 };
        if (hneed)
            SetScrollInfo(h, SB_HORZ, &hi, TRUE);
        if (v->hdr)
            SendMessageA(v->hdr, WM_USER + 300, v->hpos, 0);
    }
    v->in_scroll = 0;
}

static void relayout(HWND h, struct lv *v)
{
    metrics(h, v);
    place_header(h, v);
    update_scroll(h, v);
    InvalidateRect(h, NULL, TRUE);
}

static void scroll_to(HWND h, struct lv *v, int top)
{
    int mx = imax(0, lines(h, v) - page(h, v));
    top = imax(0, imin(top, mx));
    if (top == v->top)
        return;
    v->top = top;
    update_scroll(h, v);
    InvalidateRect(h, NULL, TRUE);
}

static int line_of(HWND h, struct lv *v, int i)
{
    switch (view(h)) {
    case LVS_REPORT: return i;
    case LVS_LIST: return i / rows_visible(h, v);
    default: return i / per_row(h, v);
    }
}

static void ensure_visible(HWND h, struct lv *v, int i, int partial)
{
    if (i < 0 || i >= v->n)
        return;
    int l = line_of(h, v, i), pg = page(h, v);
    if (l < v->top)
        scroll_to(h, v, l);
    else if (l >= v->top + pg)
        scroll_to(h, v, l - pg + 1);
}

/* Which part of a row's first column x (from the row's left) is on:
 * the state image (or check box), the small icon, or the label. */
static UINT icon_part(struct lv *v, int x)
{
    int sx, sy;
    if (v->il[LVSIL_STATE] || (v->exs & LVS_EX_CHECKBOXES)) {
        sx = 16;
        if (v->il[LVSIL_STATE])
            ImageList_GetIconSize(v->il[LVSIL_STATE], &sx, &sy);
        if (x < sx)
            return LVHT_ONITEMSTATEICON;
        x -= sx;
    }
    if (v->il[LVSIL_SMALL]) {
        ImageList_GetIconSize(v->il[LVSIL_SMALL], &sx, &sy);
        if (x < sx + 2)
            return LVHT_ONITEMICON;
    }
    return LVHT_ONITEMLABEL;
}

/* Report view hit tests. The row is worked out by truncating division,
 * as Windows does: LVM_SUBITEMHITTEST takes a point a little above the
 * first row as row 0 and further up gives negative rows; LVM_HITTEST
 * says where outside the window a point is. */
static int report_hit(HWND h, struct lv *v, int x, int y, int sub, UINT *flags, int *subitem)
{
    RECT c, cl;
    client(h, v, &c);
    GetClientRect(h, &cl);
    int left = -v->hpos, col = -1, cx = left;
    for (int k = 0; k < v->ncol; k++) {
        int w = col_width(v, k);
        if (x >= cx && x < cx + w) {
            col = k;
            break;
        }
        cx += w;
    }
    int row = (y - c.top) / imax(v->rowh, 1) + v->top;
    *flags = LVHT_NOWHERE;
    if (sub) {
        *subitem = col;
        if (col < 0 || row == -1 || row >= v->n)
            return -1;
        *flags = col == 0 ? icon_part(v, x - left) : LVHT_ONITEMLABEL;
        return row;
    }
    UINT out = 0;
    if (x < 0)
        out |= LVHT_TOLEFT;
    else if (x >= cl.right)
        out |= LVHT_TORIGHT;
    if (y < 0)
        out |= LVHT_ABOVE;
    else if (y >= cl.bottom)
        out |= LVHT_BELOW;
    if (out) {
        *flags = out;
        return -1;
    }
    if (y < c.top || row < 0 || row >= v->n)
        return -1;
    if (col == 0) {
        *flags = icon_part(v, x - left);
        return row;
    }
    if (col > 0 && (v->exs & LVS_EX_FULLROWSELECT)) {
        *flags = LVHT_ONITEM;
        return row;
    }
    return -1;
}

static int hit_item(HWND h, struct lv *v, int x, int y, UINT *flags)
{
    RECT c;
    client(h, v, &c);
    *flags = LVHT_NOWHERE;
    if (view(h) == LVS_REPORT) {
        int sub;
        return report_hit(h, v, x, y, 0, flags, &sub);
    }
    if (y < c.top)
        return -1;
    for (int i = 0; i < v->n; i++) {
        RECT r;
        item_rect(h, v, i, &r);
        if (view(h) == LVS_REPORT) {
            if (y < r.top || y >= r.bottom)
                continue;
            if (x >= r.right && !(v->exs & LVS_EX_FULLROWSELECT))
                return -1;
        }
        if (rc_in(&r, x, y)) {
            *flags = LVHT_ONITEMLABEL;
            int sx = 0, sy = 0;
            if (view(h) != LVS_ICON && (v->exs & LVS_EX_CHECKBOXES) && x < r.left + 16)
                *flags = LVHT_ONITEMSTATEICON;
            else if (v->il[LVSIL_SMALL] && view(h) != LVS_ICON) {
                ImageList_GetIconSize(v->il[LVSIL_SMALL], &sx, &sy);
                if (x < r.left + ((v->exs & LVS_EX_CHECKBOXES) ? 16 : 0) + sx + 2)
                    *flags = LVHT_ONITEMICON;
            }
            return i;
        }
        if (view(h) == LVS_REPORT && r.top > c.bottom)
            break;
    }
    return -1;
}

/* ------------------------------------------------------------ states */

static int set_state(HWND h, struct lv *v, int i, UINT state, UINT mask)
{
    struct lvitem *it = &v->it[i];
    UINT ns = (it->state & ~mask) | (state & mask);
    if (ns == it->state)
        return 1;
    if (lvnotify(h, LVN_ITEMCHANGING, i, 0, ns, it->state, LVIF_STATE, it->lp))
        return 0;
    UINT old = it->state;
    it->state = ns;
    if ((ns & LVIS_FOCUSED) && !(old & LVIS_FOCUSED)) {
        if (v->focus >= 0 && v->focus != i && v->focus < v->n)
            set_state(h, v, v->focus, 0, LVIS_FOCUSED);
        v->focus = i;
    } else if (!(ns & LVIS_FOCUSED) && v->focus == i) {
        v->focus = -1;
    }
    RECT r;
    item_rect(h, v, i, &r);
    if (view(h) == LVS_REPORT) {
        RECT c;
        GetClientRect(h, &c);
        r.left = 0;
        r.right = c.right;
    }
    InvalidateRect(h, &r, TRUE);
    lvnotify(h, LVN_ITEMCHANGED, i, 0, ns, old, LVIF_STATE, it->lp);
    return 1;
}

static void select_only(HWND h, struct lv *v, int i)
{
    for (int k = 0; k < v->n; k++)
        if (k != i && (v->it[k].state & LVIS_SELECTED))
            set_state(h, v, k, 0, LVIS_SELECTED);
    if (i >= 0)
        set_state(h, v, i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
}

static void select_range(HWND h, struct lv *v, int a, int b)
{
    if (a > b) {
        int t = a;
        a = b;
        b = t;
    }
    for (int k = 0; k < v->n; k++) {
        int in = k >= a && k <= b;
        if (in != !!(v->it[k].state & LVIS_SELECTED))
            set_state(h, v, k, in ? LVIS_SELECTED : 0, LVIS_SELECTED);
    }
}

/* LVS_OWNERDATA lists change many items at once with one notice:
 * LVN_ITEMCHANGED for item -1 when all are deselected, and
 * LVN_ODSTATECHANGED for a range that becomes selected. */
static int ownerdata(HWND h) { return (GetWindowLongA(h, GWL_STYLE) & LVS_OWNERDATA) != 0; }

static void od_deselect_all(HWND h, struct lv *v)
{
    int any = 0;
    for (int k = 0; k < v->n; k++)
        if (v->it[k].state & LVIS_SELECTED) {
            v->it[k].state &= ~LVIS_SELECTED;
            any = 1;
        }
    if (any) {
        lvnotify(h, LVN_ITEMCHANGED, -1, 0, 0, LVIS_SELECTED, LVIF_STATE, 0);
        InvalidateRect(h, NULL, TRUE);
    }
}

static void od_select_range(HWND h, struct lv *v, int a, int b)
{
    if (a > b) {
        int t = a;
        a = b;
        b = t;
    }
    if (a == b) {
        set_state(h, v, a, LVIS_SELECTED, LVIS_SELECTED);
        return;
    }
    for (int k = a; k <= b && k < v->n; k++)
        v->it[k].state |= LVIS_SELECTED;
    NMLVODSTATECHANGE n;
    memset(&n, 0, sizeof n);
    n.iFrom = a;
    n.iTo = b;
    n.uNewState = LVIS_SELECTED;
    n.uOldState = 0;
    cc_notify(h, LVN_ODSTATECHANGED, &n.hdr);
    InvalidateRect(h, NULL, TRUE);
}

static void toggle_check(HWND h, struct lv *v, int i)
{
    UINT img = (v->it[i].state & LVIS_STATEIMAGEMASK) >> 12;
    set_state(h, v, i, INDEXTOSTATEIMAGEMASK(img == 2 ? 1 : 2), LVIS_STATEIMAGEMASK);
}

/* ------------------------------------------------------------- items */

static void free_item(struct lvitem *it)
{
    set_text(it->text, NULL);
    for (int s = 0; s < it->nsub; s++)
        set_text(it->sub[s], NULL);
    mem_free(it->sub);
}

static int grow(struct lv *v, int need)
{
    if (need <= v->cap)
        return 1;
    int nc = v->cap ? v->cap : 16;
    while (nc < need)
        nc *= 2;
    struct lvitem *ni = mem_alloc(nc * sizeof *ni);
    if (!ni)
        return 0;
    if (v->it)
        memcpy(ni, v->it, v->n * sizeof *ni);
    mem_free(v->it);
    v->it = ni;
    v->cap = nc;
    return 1;
}

static int set_sub(struct lvitem *it, int sub, const char *s)
{
    if (sub > it->nsub) {
        char **ns = mem_alloc(sub * sizeof *ns);
        if (!ns)
            return 0;
        if (it->sub)
            memcpy(ns, it->sub, it->nsub * sizeof *ns);
        mem_free(it->sub);
        it->sub = ns;
        it->nsub = sub;
    }
    it->sub[sub - 1] = set_text(it->sub[sub - 1], s);
    return 1;
}

static int set_item(HWND h, struct lv *v, const LVITEMA *li)
{
    if (!li || li->iItem < 0 || li->iItem >= v->n)
        return FALSE;
    struct lvitem *it = &v->it[li->iItem];
    if (li->iSubItem) {
        if ((li->mask & LVIF_TEXT) && !set_sub(it, li->iSubItem, li->pszText))
            return FALSE;
    } else {
        if (li->mask & LVIF_TEXT)
            it->text = set_text(it->text, li->pszText);
        if (li->mask & LVIF_IMAGE)
            it->image = li->iImage;
        if (li->mask & LVIF_PARAM)
            it->lp = li->lParam;
        if (li->mask & LVIF_INDENT)
            it->indent = li->iIndent;
        if (li->mask & LVIF_STATE)
            set_state(h, v, li->iItem, li->state, li->stateMask);
    }
    RECT r;
    item_rect(h, v, li->iItem, &r);
    if (view(h) == LVS_REPORT) {
        r.left = 0;
        r.right = 32767;
    }
    InvalidateRect(h, &r, TRUE);
    return TRUE;
}

static int insert_item(HWND h, struct lv *v, const LVITEMA *li)
{
    if (!li || li->iSubItem || !grow(v, v->n + 1))
        return -1;
    int i = li->iItem;
    if (i < 0 || i > v->n)
        i = v->n;
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    if ((st & (LVS_SORTASCENDING | LVS_SORTDESCENDING)) && (li->mask & LVIF_TEXT) && li->pszText &&
        li->pszText != LPSTR_TEXTCALLBACKA) {
        char b[260];
        for (i = 0; i < v->n; i++) {
            int c = stricmp_(li->pszText, item_text(h, v, i, 0, b, sizeof b));
            if ((st & LVS_SORTASCENDING) ? c < 0 : c > 0)
                break;
        }
    }
    memmove(&v->it[i + 1], &v->it[i], (v->n - i) * sizeof *v->it);
    struct lvitem *it = &v->it[i];
    memset(it, 0, sizeof *it);
    if (li->mask & LVIF_TEXT)
        it->text = set_text(NULL, li->pszText);
    it->image = (li->mask & LVIF_IMAGE) ? li->iImage : 0;
    if (li->mask & LVIF_PARAM)
        it->lp = li->lParam;
    if (li->mask & LVIF_INDENT)
        it->indent = li->iIndent;
    /* the state mask does not matter here, as in Windows; selection and
     * focus go through LVN_ITEMCHANGING/CHANGED before LVN_INSERTITEM */
    UINT want = (li->mask & LVIF_STATE) ? li->state : 0;
    it->state = want & ~(LVIS_FOCUSED | LVIS_SELECTED);
    if (v->exs & LVS_EX_CHECKBOXES && !(it->state & LVIS_STATEIMAGEMASK))
        it->state |= INDEXTOSTATEIMAGEMASK(1);
    v->n++;
    if (v->focus >= i)
        v->focus++;
    if (v->anchor >= i)
        v->anchor++;
    if (want & (LVIS_FOCUSED | LVIS_SELECTED))
        set_state(h, v, i, want, LVIS_FOCUSED | LVIS_SELECTED);
    lvnotify(h, LVN_INSERTITEM, i, 0, 0, 0, 0, v->it[i].lp);
    if (!v->listcolw && view(h) != LVS_REPORT && view(h) != LVS_ICON) {
        char b[260];
        int sx = 0, sy = 0;
        if (v->il[LVSIL_SMALL])
            ImageList_GetIconSize(v->il[LVSIL_SMALL], &sx, &sy);
        int w = text_width(h, v, item_text(h, v, i, 0, b, sizeof b)) + sx + 10;
        if (w > v->colw)
            v->colw = w;
    }
    update_scroll(h, v);
    InvalidateRect(h, NULL, TRUE);
    return i;
}

static int delete_item(HWND h, struct lv *v, int i)
{
    if (i < 0 || i >= v->n)
        return FALSE;
    lvnotify(h, LVN_DELETEITEM, i, 0, 0, 0, 0, v->it[i].lp);
    free_item(&v->it[i]);
    memmove(&v->it[i], &v->it[i + 1], (v->n - i - 1) * sizeof *v->it);
    v->n--;
    if (v->focus == i)
        v->focus = -1;
    else if (v->focus > i)
        v->focus--;
    if (v->anchor >= i && v->anchor > 0)
        v->anchor--;
    update_scroll(h, v);
    InvalidateRect(h, NULL, TRUE);
    return TRUE;
}

static void delete_all(HWND h, struct lv *v)
{
    /* LVN_DELETEALLITEMS: non-zero asks for no LVN_DELETEITEM per item */
    int quiet = (int)lvnotify(h, LVN_DELETEALLITEMS, -1, 0, 0, 0, 0, 0);
    for (int i = 0; i < v->n; i++) {
        if (!quiet)
            lvnotify(h, LVN_DELETEITEM, i, 0, 0, 0, 0, v->it[i].lp);
        free_item(&v->it[i]);
    }
    v->n = 0;
    v->focus = -1;
    v->anchor = -1;
    v->top = v->hpos = 0;
    if (!v->listcolw)
        v->colw = 40;
    update_scroll(h, v);
    InvalidateRect(h, NULL, TRUE);
}

static int get_item(HWND h, struct lv *v, LVITEMA *li)
{
    if (!li || li->iItem < 0 || li->iItem >= v->n)
        return FALSE;
    struct lvitem *it = &v->it[li->iItem];
    if ((li->mask & LVIF_TEXT) && li->pszText && li->cchTextMax > 0) {
        const char *t = li->iSubItem == 0 ? it->text : li->iSubItem <= it->nsub ? it->sub[li->iSubItem - 1] : NULL;
        if (t == CB_TEXT)
            li->pszText = LPSTR_TEXTCALLBACKA;
        else
            strncpy_(li->pszText, t ? t : "", (unsigned)li->cchTextMax);
    }
    if (li->iSubItem == 0) {
        if (li->mask & LVIF_IMAGE)
            li->iImage = it->image;
        if (li->mask & LVIF_INDENT)
            li->iIndent = it->indent;
    }
    if (li->mask & LVIF_PARAM)      /* the item's, for any column */
        li->lParam = it->lp;
    if (li->mask & LVIF_STATE)      /* columns have no state */
        li->state = li->iSubItem ? 0 : it->state & li->stateMask;
    return TRUE;
}

/* sort by the caller's comparison of lParams (a stable insertion sort,
 * so equal items keep their order as Windows' merge sort does) */
static void sort_items(HWND h, struct lv *v, LPARAM data, PFNLVCOMPARE cmp)
{
    if (!cmp)
        return;
    for (int i = 1; i < v->n; i++) {
        struct lvitem t = v->it[i];
        int j = i;
        while (j > 0 && cmp(v->it[j - 1].lp, t.lp, data) > 0) {
            v->it[j] = v->it[j - 1];
            j--;
        }
        v->it[j] = t;
    }
    v->focus = -1;
    for (int i = 0; i < v->n; i++)
        if (v->it[i].state & LVIS_FOCUSED)
            v->focus = i;
    InvalidateRect(h, NULL, TRUE);
}

static int find_item(HWND h, struct lv *v, int start, const LVFINDINFOA *f)
{
    if (!f)
        return -1;
    for (int k = 1; k <= v->n; k++) {
        int i = start + k;
        if (i >= v->n) {
            if (!(f->flags & LVFI_WRAP))
                return -1;
            i -= v->n;
        }
        if (i < 0)
            continue;
        if (f->flags & LVFI_PARAM) {
            if (v->it[i].lp == f->lParam)
                return i;
        } else if (f->flags & (LVFI_STRING | LVFI_PARTIAL)) {
            char b[260];
            const char *t = item_text(h, v, i, 0, b, sizeof b);
            if (f->flags & LVFI_PARTIAL) {
                unsigned n = strlen(f->psz);
                char tmp[260];
                strncpy_(tmp, t, sizeof tmp);
                if (n < sizeof tmp)
                    tmp[n] = 0;
                if (!stricmp_(tmp, f->psz))
                    return i;
            } else if (!stricmp_(t, f->psz)) {
                return i;
            }
        }
    }
    return -1;
}

static int next_item(HWND h, struct lv *v, int start, UINT flags)
{
    int dir = (flags & (LVNI_ABOVE | LVNI_TOLEFT)) ? -1 : 1;
    if (view(h) == LVS_LIST && (flags & (LVNI_TOLEFT | LVNI_TORIGHT)))
        dir *= rows_visible(h, v);
    else if ((view(h) == LVS_ICON || view(h) == LVS_SMALLICON) && (flags & (LVNI_ABOVE | LVNI_BELOW)))
        dir *= per_row(h, v);
    for (int i = start + dir; i >= 0 && i < v->n; i += dir) {
        if (i < 0)
            continue;
        UINT st = v->it[i].state;
        if ((flags & LVNI_SELECTED) && !(st & LVIS_SELECTED))
            continue;
        if ((flags & LVNI_FOCUSED) && !(st & LVIS_FOCUSED))
            continue;
        if ((flags & LVNI_CUT) && !(st & LVIS_CUT))
            continue;
        if ((flags & LVNI_DROPHILITED) && !(st & LVIS_DROPHILITED))
            continue;
        return i;
    }
    return -1;
}

/* ------------------------------------------------------------ painting */

static void draw_check(HDC dc, int x, int y, int checked)
{
    RECT r = { x, y, x + 13, y + 13 };
    DrawFrameControl(dc, &r, DFC_BUTTON, DFCS_BUTTONCHECK | (checked ? DFCS_CHECKED : 0));
}

/* Draws row i, or with only >= 0 just that column of a report row. */
static void draw_item(HWND h, struct lv *v, HDC dc, int i, RECT r, int hasfocus, COLORREF fg, COLORREF bk, int only)
{
    struct lvitem *it = &v->it[i];
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    int vw = view(h);
    int sel = (it->state & (LVIS_SELECTED | LVIS_DROPHILITED)) && (hasfocus || (st & LVS_SHOWSELALWAYS) ||
                                                                 (it->state & LVIS_DROPHILITED));
    COLORREF selbk = hasfocus || (it->state & LVIS_DROPHILITED) ? GetSysColor(COLOR_HIGHLIGHT) : GetSysColor(COLOR_3DFACE);
    COLORREF selfg = hasfocus || (it->state & LVIS_DROPHILITED) ? GetSysColor(COLOR_HIGHLIGHTTEXT) : GetSysColor(COLOR_BTNTEXT);
    char buf[260];
    const char *t = only > 0 ? "" : item_text(h, v, i, 0, buf, sizeof buf);
    int img = only > 0 ? -1 : item_image(h, v, i);
    if (vw == LVS_ICON) {
        int cx = 32, cy = 32;
        if (v->il[LVSIL_NORMAL])
            ImageList_GetIconSize(v->il[LVSIL_NORMAL], &cx, &cy);
        int ix = r.left + (r.right - r.left - cx) / 2;
        if (v->il[LVSIL_NORMAL] && img >= 0)
            ImageList_Draw(v->il[LVSIL_NORMAL], img, dc, ix, r.top + 2,
                           (sel ? ILD_SELECTED : 0) | ILD_TRANSPARENT | (it->state & LVIS_OVERLAYMASK));
        RECT tr = { r.left + 2, r.top + cy + 4, r.right - 2, r.bottom - 1 };
        RECT calc = tr;
        DrawTextA(dc, t, -1, &calc, DT_CALCRECT | DT_CENTER | DT_WORDBREAK | DT_NOPREFIX);
        int tw = imin(calc.right - calc.left, tr.right - tr.left);
        tr.left = r.left + (r.right - r.left - tw) / 2 - 1;
        tr.right = tr.left + tw + 2;
        tr.bottom = imin(tr.bottom, tr.top + calc.bottom - calc.top);
        if (sel) {
            HBRUSH b = CreateSolidBrush(selbk);
            FillRect(dc, &tr, b);
            DeleteObject(b);
        }
        SetTextColor(dc, sel ? selfg : fg);
        SetBkMode(dc, TRANSPARENT);
        DrawTextA(dc, t, -1, &tr, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX | DT_END_ELLIPSIS);
        if (i == v->focus && hasfocus)
            DrawFocusRect(dc, &tr);
        return;
    }
    /* one row: check box, small icon, label, sub-items in report view */
    int x = r.left;
    int c0w = vw == LVS_REPORT ? col_width(v, 0) : r.right - r.left;
    int c0r = r.left + c0w;
    if (vw == LVS_REPORT && it->indent && v->il[LVSIL_SMALL]) {
        int sx, sy;
        ImageList_GetIconSize(v->il[LVSIL_SMALL], &sx, &sy);
        x += it->indent * sx;
    }
    if (v->exs & LVS_EX_CHECKBOXES) {
        if (only <= 0)
            draw_check(dc, x + 1, r.top + (r.bottom - r.top - 13) / 2, ((it->state & LVIS_STATEIMAGEMASK) >> 12) == 2);
        x += 16;
    } else if (v->il[LVSIL_STATE]) {
        /* the state image's place is kept even without one */
        int sx, sy;
        ImageList_GetIconSize(v->il[LVSIL_STATE], &sx, &sy);
        if ((it->state & LVIS_STATEIMAGEMASK) && only <= 0)
            ImageList_Draw(v->il[LVSIL_STATE], ((it->state & LVIS_STATEIMAGEMASK) >> 12) - 1, dc, x,
                           r.top + (r.bottom - r.top - sy) / 2, ILD_TRANSPARENT);
        x += sx;
    }
    if (v->il[LVSIL_SMALL]) {
        int sx, sy;
        ImageList_GetIconSize(v->il[LVSIL_SMALL], &sx, &sy);
        if (img >= 0 && only <= 0)
            ImageList_Draw(v->il[LVSIL_SMALL], img, dc, x + 1, r.top + (r.bottom - r.top - sy) / 2,
                           (sel ? ILD_SELECTED : 0) | ILD_TRANSPARENT | (it->state & LVIS_OVERLAYMASK));
        x += sx + 2;
    }
    int full = vw == LVS_REPORT && (v->exs & LVS_EX_FULLROWSELECT);
    RECT lr = { x, r.top, c0r, r.bottom };
    if (vw != LVS_REPORT)
        lr.right = imin(r.right, x + text_width(h, v, t) + 6);
    if (only > 0)
        goto subitems;
    if (!sel && bk != CLR_NONE && bk != CLR_DEFAULT) {
        HBRUSH b = CreateSolidBrush(bk);
        FillRect(dc, &lr, b);
        DeleteObject(b);
    }
    if (sel) {
        RECT sr = full ? (RECT){ x, r.top, r.left + total_width(v), r.bottom } : lr;
        HBRUSH b = CreateSolidBrush(selbk);
        FillRect(dc, &sr, b);
        DeleteObject(b);
    }
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, sel ? selfg : fg);
    RECT tr = lr;
    tr.left += 2;
    tr.right -= 2;
    DrawTextA(dc, t, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
subitems:
    if (vw == LVS_REPORT && only != 0) {
        int cx = c0r;
        SetBkMode(dc, TRANSPARENT);
        for (int c = 1; c < v->ncol; c++) {
            int w = col_width(v, c);
            RECT cr = { cx + 6, r.top, cx + w - 6, r.bottom };
            cx += w;
            if (cr.right <= cr.left || (only > 0 && c != only))
                continue;
            const char *s = item_text(h, v, i, v->col[c].sub, buf, sizeof buf);
            UINT al = (v->col[c].fmt & LVCFMT_JUSTIFYMASK) == LVCFMT_RIGHT ? DT_RIGHT
                    : (v->col[c].fmt & LVCFMT_JUSTIFYMASK) == LVCFMT_CENTER ? DT_CENTER : DT_LEFT;
            SetTextColor(dc, sel && full ? selfg : fg);
            DrawTextA(dc, s, -1, &cr, al | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        }
        if ((v->exs & LVS_EX_GRIDLINES) && only < 0) {
            HPEN p = CreatePen(PS_SOLID, 1, GetSysColor(COLOR_3DFACE));
            HGDIOBJ o = SelectObject(dc, p);
            MoveToEx(dc, r.left, r.bottom - 1, NULL);
            LineTo(dc, r.left + total_width(v), r.bottom - 1);
            int gx = r.left;
            for (int c = 0; c < v->ncol; c++) {
                gx += col_width(v, c);
                MoveToEx(dc, gx - 1, r.top, NULL);
                LineTo(dc, gx - 1, r.bottom);
            }
            SelectObject(dc, o);
            DeleteObject(p);
        }
    }
    if (i == v->focus && hasfocus && only <= 0) {
        RECT fr = full ? (RECT){ x, r.top, r.left + total_width(v), r.bottom } : lr;
        DrawFocusRect(dc, &fr);
    }
}

static LRESULT cd_send(HWND h, NMLVCUSTOMDRAW *cd, DWORD stage)
{
    cd->nmcd.dwDrawStage = stage;
    return cc_notify(h, NM_CUSTOMDRAW, &cd->nmcd.hdr);
}

/* Painting with NM_CUSTOMDRAW: the whole control, each item, and in
 * report view each column of an item when asked (CDRF_NOTIFYSUBITEMDRAW).
 * One NMLVCUSTOMDRAW goes through an item's stages, so colours set at
 * CDDS_ITEMPREPAINT are what its columns see. Text is drawn with a
 * transparent background; the label's own background is filled. */
static void paint(HWND h, struct lv *v, HDC given)
{
    PAINTSTRUCT ps;
    if (v->noredraw) {          /* WM_SETREDRAW FALSE: validate only */
        if (!given) {
            BeginPaint(h, &ps);
            EndPaint(h, &ps);
        }
        return;
    }
    HDC dc = given ? given : BeginPaint(h, &ps);
    RECT c, cl;
    GetClientRect(h, &c);
    client(h, v, &cl);
    HGDIOBJ of = SelectObject(dc, v->font ? v->font : cc_font());
    int hasfocus = GetFocus() == h;
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    int report = view(h) == LVS_REPORT;
    SetBkMode(dc, TRANSPARENT);
    NMLVCUSTOMDRAW cd;
    memset(&cd, 0, sizeof cd);
    cd.nmcd.hdc = dc;
    cd.nmcd.rc = c;
    cd.clrText = v->fg;
    cd.clrTextBk = v->textbk;
    LRESULT cdr = cd_send(h, &cd, CDDS_PREPAINT);
    if (!(cdr & CDRF_SKIPDEFAULT)) {
        HRGN clip = CreateRectRgnIndirect(&cl);
        SelectClipRgn(dc, clip);
        for (int i = 0; i < v->n; i++) {
            RECT r;
            item_rect(h, v, i, &r);
            if (r.bottom <= cl.top || r.right <= 0)
                continue;
            if (r.top >= cl.bottom || r.left >= c.right) {
                if (report || view(h) == LVS_SMALLICON || view(h) == LVS_ICON)
                    if (r.top >= cl.bottom)
                        break;
                continue;
            }
            if ((st & LVS_OWNERDRAWFIXED) && report) {
                DRAWITEMSTRUCT di;
                memset(&di, 0, sizeof di);
                di.CtlType = ODT_LISTVIEW;
                di.CtlID = GetDlgCtrlID(h);
                di.itemID = i;
                di.itemAction = ODA_DRAWENTIRE;
                di.itemState = ((v->it[i].state & LVIS_SELECTED) ? ODS_SELECTED : 0) |
                               (i == v->focus && hasfocus ? ODS_FOCUS : 0);
                di.hwndItem = h;
                di.hDC = dc;
                di.rcItem = r;
                di.itemData = v->it[i].lp;
                SendMessageA(GetParent(h), WM_DRAWITEM, di.CtlID, (LPARAM)&di);
                continue;
            }
            COLORREF fg = v->fg, bk = v->textbk;
            if (!(cdr & CDRF_NOTIFYITEMDRAW)) {
                draw_item(h, v, dc, i, r, hasfocus, fg, bk, -1);
                continue;
            }
            memset(&cd, 0, sizeof cd);
            cd.nmcd.hdc = dc;
            cd.nmcd.rc = r;
            cd.nmcd.dwItemSpec = (DWORD_PTR)i;
            cd.nmcd.uItemState = ((v->it[i].state & LVIS_SELECTED) ? CDIS_SELECTED : 0) |
                                 (i == v->focus && hasfocus ? CDIS_FOCUS : 0);
            cd.nmcd.lItemlParam = v->it[i].lp;
            cd.clrText = v->fg;
            cd.clrTextBk = v->textbk;
            LRESULT ir = cd_send(h, &cd, CDDS_ITEMPREPAINT);
            if (ir & CDRF_SKIPDEFAULT)
                continue;
            if (cd.clrText != CLR_DEFAULT)
                fg = cd.clrText;
            if (cd.clrTextBk != CLR_DEFAULT)
                bk = cd.clrTextBk;
            if (report && (ir & CDRF_NOTIFYSUBITEMDRAW)) {
                int x = r.left;
                for (int k = 0; k < imax(v->ncol, 1); k++) {
                    int w = v->ncol ? col_width(v, k) : r.right - r.left;
                    cd.iSubItem = k;
                    SetRect(&cd.nmcd.rc, x, r.top, x + w, r.bottom);
                    x += w;
                    LRESULT sr = cd_send(h, &cd, CDDS_ITEMPREPAINT | CDDS_SUBITEM);
                    if (!(sr & CDRF_SKIPDEFAULT))
                        draw_item(h, v, dc, i, r, hasfocus, cd.clrText != CLR_DEFAULT ? cd.clrText : fg,
                                  cd.clrTextBk != CLR_DEFAULT ? cd.clrTextBk : bk, k);
                    if (sr & CDRF_NOTIFYPOSTPAINT)
                        cd_send(h, &cd, CDDS_ITEMPOSTPAINT | CDDS_SUBITEM);
                }
                cd.iSubItem = 0;
                cd.nmcd.rc = r;
            } else {
                draw_item(h, v, dc, i, r, hasfocus, fg, bk, -1);
            }
            if (ir & CDRF_NOTIFYPOSTPAINT)
                cd_send(h, &cd, CDDS_ITEMPOSTPAINT);
        }
        SelectClipRgn(dc, NULL);
        DeleteObject(clip);
        if (cdr & CDRF_NOTIFYPOSTPAINT) {
            memset(&cd, 0, sizeof cd);
            cd.nmcd.hdc = dc;
            cd.nmcd.rc = c;
            cd_send(h, &cd, CDDS_POSTPAINT);
        }
    }
    SelectObject(dc, of);
    if (!given)
        EndPaint(h, &ps);
}

/* ----------------------------------------------------------- columns */

static int insert_col(HWND h, struct lv *v, int i, const LVCOLUMNA *lc)
{
    if (!lc || !v->hdr)
        return -1;
    if (v->ncol == v->colcap) {
        int nc = v->colcap ? v->colcap * 2 : 8;
        struct col *n = mem_alloc(nc * sizeof *n);
        if (!n)
            return -1;
        if (v->col)
            memcpy(n, v->col, v->ncol * sizeof *n);
        mem_free(v->col);
        v->col = n;
        v->colcap = nc;
    }
    if (i < 0 || i > v->ncol)
        i = v->ncol;
    HDITEMA hi;
    memset(&hi, 0, sizeof hi);
    hi.mask = HDI_FORMAT | HDI_WIDTH;
    hi.fmt = HDF_STRING | ((lc->mask & LVCF_FMT) ? (lc->fmt & LVCFMT_JUSTIFYMASK) : 0);
    hi.cxy = (lc->mask & LVCF_WIDTH) ? lc->cx : 50;
    if (i == 0)
        hi.fmt &= ~HDF_JUSTIFYMASK;     /* the first column is always left aligned */
    if (lc->mask & LVCF_TEXT) {
        hi.mask |= HDI_TEXT;
        hi.pszText = lc->pszText;
    }
    if (SendMessageA(v->hdr, HDM_INSERTITEMA, i, (LPARAM)&hi) < 0)
        return -1;
    memmove(&v->col[i + 1], &v->col[i], (v->ncol - i) * sizeof *v->col);
    v->col[i].fmt = hi.fmt;
    v->col[i].sub = (lc->mask & LVCF_SUBITEM) ? lc->iSubItem : i;
    v->ncol++;
    update_scroll(h, v);
    InvalidateRect(h, NULL, TRUE);
    return i;
}

static int set_col(HWND h, struct lv *v, int i, const LVCOLUMNA *lc)
{
    if (!lc || i < 0 || i >= v->ncol)
        return FALSE;
    HDITEMA hi;
    memset(&hi, 0, sizeof hi);
    if (lc->mask & LVCF_FMT) {
        hi.mask |= HDI_FORMAT;
        hi.fmt = HDF_STRING | (i ? (lc->fmt & LVCFMT_JUSTIFYMASK) : 0);
        v->col[i].fmt = hi.fmt;
    }
    if (lc->mask & LVCF_WIDTH) {
        hi.mask |= HDI_WIDTH;
        hi.cxy = lc->cx;
    }
    if (lc->mask & LVCF_TEXT) {
        hi.mask |= HDI_TEXT;
        hi.pszText = lc->pszText;
    }
    if (lc->mask & LVCF_SUBITEM)
        v->col[i].sub = lc->iSubItem;
    SendMessageA(v->hdr, HDM_SETITEMA, i, (LPARAM)&hi);
    update_scroll(h, v);
    InvalidateRect(h, NULL, TRUE);
    return TRUE;
}

static int get_col(struct lv *v, int i, LVCOLUMNA *lc)
{
    if (!lc || i < 0 || i >= v->ncol)
        return FALSE;
    HDITEMA hi;
    memset(&hi, 0, sizeof hi);
    hi.mask = HDI_WIDTH | HDI_FORMAT | ((lc->mask & LVCF_TEXT) ? HDI_TEXT : 0);
    hi.pszText = lc->pszText;
    hi.cchTextMax = lc->cchTextMax;
    SendMessageA(v->hdr, HDM_GETITEMA, i, (LPARAM)&hi);
    if (lc->mask & LVCF_FMT)
        lc->fmt = v->col[i].fmt & LVCFMT_JUSTIFYMASK;
    if (lc->mask & LVCF_WIDTH)
        lc->cx = hi.cxy;
    if (lc->mask & LVCF_SUBITEM)
        lc->iSubItem = v->col[i].sub;
    return TRUE;
}

static int set_col_width(HWND h, struct lv *v, int i, int cx)
{
    if (view(h) == LVS_LIST) {
        v->listcolw = cx > 0 ? cx : 0;
        relayout(h, v);
        return TRUE;
    }
    if (i < 0 || i >= v->ncol)
        return FALSE;
    if (cx == LVSCW_AUTOSIZE || cx == LVSCW_AUTOSIZE_USEHEADER) {
        char b[260];
        int w = 0;
        for (int k = 0; k < v->n; k++)
            w = imax(w, text_width(h, v, item_text(h, v, k, v->col[i].sub, b, sizeof b)));
        w += 12;
        if (i == 0 && v->il[LVSIL_SMALL]) {
            int sx, sy;
            ImageList_GetIconSize(v->il[LVSIL_SMALL], &sx, &sy);
            w += sx + 2;
        }
        if (cx == LVSCW_AUTOSIZE_USEHEADER) {
            HDITEMA hi;
            char t[260] = "";
            hi.mask = HDI_TEXT;
            hi.pszText = t;
            hi.cchTextMax = sizeof t;
            SendMessageA(v->hdr, HDM_GETITEMA, i, (LPARAM)&hi);
            w = imax(w, text_width(h, v, t) + 12);
            if (i == v->ncol - 1) {     /* the last column fills the rest */
                RECT c;
                GetClientRect(h, &c);
                int left = 0;
                for (int k = 0; k < i; k++)
                    left += col_width(v, k);
                w = imax(w, c.right - left);
            }
        }
        cx = w;
    }
    LVCOLUMNA lc;
    lc.mask = LVCF_WIDTH;
    lc.cx = cx;
    return set_col(h, v, i, &lc);
}

/* ------------------------------------------------------------ input */

static void click(HWND h, struct lv *v, int x, int y, int dbl, int right)
{
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    UINT fl;
    int i = hit_item(h, v, x, y, &fl);
    int ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0, shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    if (GetFocus() != h)
        SetFocus(h);
    if (i < 0) {
        if (!ctrl && !shift && !right)
            select_only(h, v, -1);
    } else if (fl == LVHT_ONITEMSTATEICON && (v->exs & LVS_EX_CHECKBOXES) && !right) {
        if (!dbl)
            toggle_check(h, v, i);
    } else if (st & LVS_SINGLESEL) {
        select_only(h, v, i);
        v->anchor = i;
    } else if (shift && !right) {
        select_range(h, v, v->anchor < 0 ? i : v->anchor, i);
        set_state(h, v, i, LVIS_FOCUSED, LVIS_FOCUSED);
    } else if (ctrl && !right) {
        set_state(h, v, i, (v->it[i].state ^ LVIS_SELECTED) | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        v->anchor = i;
    } else if (!right || !(v->it[i].state & LVIS_SELECTED)) {
        select_only(h, v, i);
        v->anchor = i;
    }
    NMITEMACTIVATE n;
    memset(&n, 0, sizeof n);
    n.iItem = i;
    n.ptAction.x = x;
    n.ptAction.y = y;
    n.uKeyFlags = (ctrl ? LVKF_CONTROL : 0) | (shift ? LVKF_SHIFT : 0);
    UINT code = right ? (dbl ? NM_RDBLCLK : NM_RCLICK) : (dbl ? NM_DBLCLK : NM_CLICK);
    cc_notify(h, code, &n.hdr);
    if (dbl && !right && i >= 0 && (v->exs & LVS_EX_ONECLICKACTIVATE) == 0)
        cc_notify(h, LVN_ITEMACTIVATE, &n.hdr);
}

static void key(HWND h, struct lv *v, WPARAM vk)
{
    NMLVKEYDOWN k;
    memset(&k, 0, sizeof k);
    k.wVKey = (WORD)vk;
    cc_notify(h, LVN_KEYDOWN, &k.hdr);
    if (!v->n)
        return;
    int cur = v->focus >= 0 ? v->focus : 0, to = cur, vw = view(h);
    int pr = vw == LVS_ICON || vw == LVS_SMALLICON ? per_row(h, v) : 1;
    int rows = vw == LVS_LIST ? rows_visible(h, v) : 1;
    switch (vk) {
    case VK_UP: to = cur - (vw == LVS_LIST ? 1 : pr); break;
    case VK_DOWN: to = cur + (vw == LVS_LIST ? 1 : pr); break;
    case VK_LEFT:
        if (vw == LVS_REPORT) {
            SendMessageA(h, WM_HSCROLL, SB_LINELEFT, 0);
            return;
        }
        to = cur - (vw == LVS_LIST ? rows : 1);
        break;
    case VK_RIGHT:
        if (vw == LVS_REPORT) {
            SendMessageA(h, WM_HSCROLL, SB_LINERIGHT, 0);
            return;
        }
        to = cur + (vw == LVS_LIST ? rows : 1);
        break;
    case VK_HOME: to = 0; break;
    case VK_END: to = v->n - 1; break;
    case VK_PRIOR: to = cur - imax(1, page(h, v) - 1) * (vw == LVS_LIST ? rows : pr); break;
    case VK_NEXT: to = cur + imax(1, page(h, v) - 1) * (vw == LVS_LIST ? rows : pr); break;
    case VK_SPACE:
        if (v->exs & LVS_EX_CHECKBOXES && v->focus >= 0)
            toggle_check(h, v, v->focus);
        else if (v->focus >= 0 && (GetKeyState(VK_CONTROL) & 0x8000))
            set_state(h, v, v->focus, v->it[v->focus].state ^ LVIS_SELECTED, LVIS_SELECTED);
        return;
    case VK_RETURN:
        cc_notify(h, NM_RETURN, NULL);
        return;
    default:
        return;
    }
    to = imax(0, imin(to, v->n - 1));
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    if ((GetKeyState(VK_SHIFT) & 0x8000) && !(st & LVS_SINGLESEL)) {
        if (ownerdata(h)) {
            od_deselect_all(h, v);
            od_select_range(h, v, v->anchor < 0 ? to : v->anchor, to);
        } else {
            select_range(h, v, v->anchor < 0 ? to : v->anchor, to);
        }
        set_state(h, v, to, LVIS_FOCUSED, LVIS_FOCUSED);
    } else if (GetKeyState(VK_CONTROL) & 0x8000) {
        set_state(h, v, to, LVIS_FOCUSED, LVIS_FOCUSED);
    } else {
        if (ownerdata(h)) {
            od_deselect_all(h, v);
            set_state(h, v, to, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        } else {
            select_only(h, v, to);
        }
        v->anchor = to;
    }
    ensure_visible(h, v, to, 0);
}

static void on_scroll(HWND h, struct lv *v, int bar, WPARAM wp)
{
    int vert = view(h) != LVS_LIST;
    if (view(h) == LVS_REPORT && bar == SB_HORZ) {
        RECT c;
        GetClientRect(h, &c);
        int tw = total_width(v), np = v->hpos;
        switch (LOWORD(wp)) {
        case SB_LINELEFT: np -= 8; break;
        case SB_LINERIGHT: np += 8; break;
        case SB_PAGELEFT: np -= c.right; break;
        case SB_PAGERIGHT: np += c.right; break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: np = (short)HIWORD(wp); break;
        case SB_LEFT: np = 0; break;
        case SB_RIGHT: np = tw; break;
        }
        np = imax(0, imin(np, tw - c.right));
        if (np != v->hpos) {
            v->hpos = np;
            update_scroll(h, v);
            InvalidateRect(h, NULL, TRUE);
        }
        return;
    }
    if ((bar == SB_VERT) != vert)
        return;
    int t = v->top, pg = page(h, v);
    switch (LOWORD(wp)) {
    case SB_LINEUP: t--; break;
    case SB_LINEDOWN: t++; break;
    case SB_PAGEUP: t -= pg; break;
    case SB_PAGEDOWN: t += pg; break;
    case SB_THUMBTRACK: case SB_THUMBPOSITION: {
        SCROLLINFO si = { sizeof si, SIF_TRACKPOS, 0, 0, 0, 0, 0 };
        GetScrollInfo(h, bar, &si);
        t = si.nTrackPos;
        if (!t)
            t = (short)HIWORD(wp);
        break;
    }
    case SB_TOP: t = 0; break;
    case SB_BOTTOM: t = v->n; break;
    }
    scroll_to(h, v, t);
}

/* ------------------------------------------------------------ the proc */

static void make_header(HWND h, struct lv *v)
{
    if (v->hdr)
        return;
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    v->hdr = CreateWindowExA(0, WC_HEADERA, NULL,
                             WS_CHILD | HDS_HORZ | ((st & LVS_NOSORTHEADER) ? 0 : HDS_BUTTONS) |
                             (view(h) == LVS_REPORT && !(st & LVS_NOCOLUMNHEADER) ? WS_VISIBLE : 0),
                             0, 0, 0, 0, h, (HMENU)0, cc_inst, NULL);
    /* a header alone would use the system font; ours shows the list's */
    if (v->hdr)
        SendMessageA(v->hdr, WM_SETFONT, (WPARAM)(v->font ? v->font : cc_font()), 0);
}

/* --------------------------------------------------------- label edit */

static void label_rect(HWND h, struct lv *v, int i, RECT *r)
{
    r->left = LVIR_LABEL;
    SendMessageA(h, LVM_GETITEMRECT, (WPARAM)i, (LPARAM)r);
}

/* Ends the edit: with save the text goes to the parent in
 * LVN_ENDLABELEDIT and becomes the label if it answers TRUE. */
static void end_edit(HWND h, struct lv *v, int save)
{
    HWND e = v->edit;
    if (!e || v->ending)
        return;
    v->ending = 1;
    int i = v->edit_item, focus = GetFocus() == e;
    char buf[260];
    buf[0] = 0;
    GetWindowTextA(e, buf, sizeof buf);
    NMLVDISPINFOA di;
    memset(&di, 0, sizeof di);
    di.item.mask = LVIF_TEXT | LVIF_PARAM;
    di.item.iItem = i;
    di.item.pszText = save ? buf : NULL;
    di.item.cchTextMax = save ? (int)strlen(buf) + 1 : 0;
    di.item.lParam = i >= 0 && i < v->n ? v->it[i].lp : 0;
    LRESULT ok = cc_notify(h, LVN_ENDLABELEDITA, &di.hdr);   /* the edit is still there */
    v->edit = NULL;
    if (save && ok && i >= 0 && i < v->n && v->it[i].text != CB_TEXT) {
        LVITEMA li;
        memset(&li, 0, sizeof li);
        li.mask = LVIF_TEXT;
        li.iItem = i;
        li.pszText = buf;
        set_item(h, v, &li);
    }
    DestroyWindow(e);
    if (focus)
        SetFocus(h);
    v->ending = 0;
}

/* The edit class's own procedure (GWL_USERDATA belongs to the program,
 * which may subclass the edit box too). */
static WNDPROC edit_old;

static LRESULT WINAPI edit_sub(HWND e, UINT m, WPARAM wp, LPARAM lp)
{
    WNDPROC old = edit_old;
    HWND h = GetParent(e);
    struct lv *v = h ? DATA(h) : NULL;
    if (m == WM_GETDLGCODE)
        return DLGC_WANTALLKEYS | DLGC_WANTARROWS;
    if (m == WM_KEYDOWN && (wp == VK_RETURN || wp == VK_ESCAPE) && v && v->edit == e) {
        end_edit(h, v, wp == VK_RETURN);
        return 0;
    }
    if (m == WM_CHAR && (wp == '\r' || wp == 27))
        return 0;
    return CallWindowProcA(old, e, m, wp, lp);
}

/* The edit box follows the text's width. */
static void fit_edit(HWND h, struct lv *v)
{
    if (!v->edit)
        return;
    char buf[260];
    GetWindowTextA(v->edit, buf, sizeof buf);
    RECT r;
    label_rect(h, v, v->edit_item, &r);
    int w = imax(text_width(h, v, buf) + 16, r.right - r.left);
    SetWindowPos(v->edit, NULL, r.left, r.top - 1, w, r.bottom - r.top + 2,
                 SWP_NOZORDER | SWP_NOACTIVATE);
}

static HWND edit_label(HWND h, struct lv *v, int i)
{
    HWND f = GetFocus();
    int had = v->edit != NULL;
    if (had)
        end_edit(h, v, 1);
    if (i < 0 || i >= v->n)
        return NULL;
    if (!had && f != h)
        return NULL;    /* only a focused list edits */
    ensure_visible(h, v, i, 0);
    char buf[260];
    const char *t = item_text(h, v, i, 0, buf, sizeof buf);
    RECT r;
    label_rect(h, v, i, &r);
    HWND e = CreateWindowExA(0, "Edit", t, WS_CHILD | WS_BORDER | ES_AUTOHSCROLL | ES_LEFT, r.left, r.top - 1,
                             r.right - r.left, r.bottom - r.top + 2, h, (HMENU)1, cc_inst, NULL);
    if (!e)
        return NULL;
    SendMessageA(e, WM_SETFONT, (WPARAM)(v->font ? v->font : cc_font()), FALSE);
    SendMessageA(e, EM_LIMITTEXT, 259, 0);
    edit_old = (WNDPROC)SetWindowLongA(e, GWL_WNDPROC, (LONG)edit_sub);
    if (v->hdr)
        SetWindowPos(e, v->hdr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    v->edit = e;
    v->edit_item = i;
    NMLVDISPINFOA di;
    memset(&di, 0, sizeof di);
    di.item.mask = LVIF_TEXT | LVIF_PARAM | LVIF_STATE;
    di.item.iItem = i;
    di.item.state = v->it[i].state;
    di.item.lParam = v->it[i].lp;
    di.item.pszText = (char *)t;
    di.item.cchTextMax = (int)strlen(t) + 1;
    if (cc_notify(h, LVN_BEGINLABELEDITA, &di.hdr) || v->edit != e) {
        if (v->edit == e) {
            v->edit = NULL;
            DestroyWindow(e);
        }
        return NULL;
    }
    fit_edit(h, v);
    ShowWindow(e, SW_SHOW);
    SendMessageA(e, EM_SETSEL, 0, -1);
    SetFocus(e);
    return e;
}

LRESULT WINAPI listview_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct lv *v = DATA(h);
    if (!v && m != WM_NCCREATE)
        return DefWindowProcA(h, m, wp, lp);
    switch (m) {
    case WM_NCCREATE:
        v = mem_alloc(sizeof *v);
        if (!v)
            return FALSE;
        v->focus = -1;
        v->anchor = -1;     /* no selection mark yet */
        v->bk = GetSysColor(COLOR_WINDOW);
        v->fg = GetSysColor(COLOR_WINDOWTEXT);
        v->textbk = GetSysColor(COLOR_WINDOW);
        v->colw = 40;
        v->lbutton_item = -1;
        SET_DATA(h, v);
        return DefWindowProcA(h, m, wp, lp);
    case WM_CREATE:
        make_header(h, v);
        relayout(h, v);
        return 0;
    case WM_NCDESTROY:
        v->edit = NULL;
        delete_all(h, v);
        mem_free(v->it);
        mem_free(v->col);
        if (!(GetWindowLongA(h, GWL_STYLE) & LVS_SHAREIMAGELISTS))
            for (int i = 0; i < 3; i++)
                if (v->il[i])
                    ImageList_Destroy(v->il[i]);
        mem_free(v);
        SET_DATA(h, NULL);
        return DefWindowProcA(h, m, wp, lp);
    case WM_STYLECHANGED:
        if ((int)wp == GWL_STYLE)
            relayout(h, v);
        return 0;
    case WM_SIZE:
        place_header(h, v);
        update_scroll(h, v);
        InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_PAINT: case WM_PRINTCLIENT:
        paint(h, v, (HDC)wp);
        return 0;
    case WM_SETREDRAW:
        /* kept here: DefWindowProc would clear WS_VISIBLE */
        v->noredraw = !wp;
        if (wp)
            InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_ERASEBKGND: {
        RECT c;
        if (v->noredraw)
            return TRUE;
        GetClientRect(h, &c);
        if (v->bk != CLR_NONE) {
            HBRUSH b = CreateSolidBrush(v->bk);
            FillRect((HDC)wp, &c, b);
            DeleteObject(b);
        }
        return 1;
    }
    case WM_SETFONT:
        v->font = (HFONT)wp;
        if (v->hdr)
            SendMessageA(v->hdr, WM_SETFONT, wp, lp);
        relayout(h, v);
        return 0;
    case WM_GETFONT:
        return (LRESULT)v->font;
    case WM_SETFOCUS: case WM_KILLFOCUS:
        cc_notify(h, m == WM_SETFOCUS ? NM_SETFOCUS : NM_KILLFOCUS, NULL);
        InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS | DLGC_WANTCHARS;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK:
        click(h, v, GET_X_LPARAM_(lp), GET_Y_LPARAM_(lp), m == WM_LBUTTONDBLCLK || m == WM_RBUTTONDBLCLK,
              m == WM_RBUTTONDOWN || m == WM_RBUTTONDBLCLK);
        return 0;
    case WM_KEYDOWN:
        key(h, v, wp);
        return 0;
    case WM_CHAR: {
        /* type-ahead: the next item starting with the letter */
        if (wp <= ' ' || !v->n)
            return 0;
        char s[2] = { (char)wp, 0 };
        LVFINDINFOA f = { LVFI_PARTIAL | LVFI_WRAP, s, 0, { 0, 0 }, 0 };
        int i = find_item(h, v, v->focus, &f);
        if (i >= 0) {
            select_only(h, v, i);
            v->anchor = i;
            ensure_visible(h, v, i, 0);
        }
        return 0;
    }
    case WM_VSCROLL: case WM_HSCROLL:
        on_scroll(h, v, m == WM_VSCROLL ? SB_VERT : SB_HORZ, wp);
        return 0;
    case WM_MOUSEWHEEL: {
        int d = (short)HIWORD(wp) / WHEEL_DELTA * 3;
        scroll_to(h, v, v->top - d);
        return 0;
    }
    case WM_NOTIFY: {
        NMHDR *n = (NMHDR *)lp;
        if (n && n->hwndFrom == v->hdr && v->hdr) {
            if (n->code == HDN_ITEMCLICKA || n->code == HDN_ITEMCLICKW)
                lvnotify(h, LVN_COLUMNCLICK, -1, ((NMHEADERA *)lp)->iItem, 0, 0, 0, 0);
            else if (n->code == HDN_ITEMCHANGEDA || n->code == HDN_ITEMCHANGEDW) {
                update_scroll(h, v);
                InvalidateRect(h, NULL, TRUE);
            } else if (n->code == HDN_DIVIDERDBLCLICKA || n->code == HDN_DIVIDERDBLCLICKW)
                set_col_width(h, v, ((NMHEADERA *)lp)->iItem, LVSCW_AUTOSIZE);
            /* the parent sees the header's notifications too, as documented */
            HWND p = GetParent(h);
            return p ? SendMessageA(p, WM_NOTIFY, wp, lp) : 0;
        }
        return 0;
    }

    case LVM_GETBKCOLOR: return v->bk;
    case LVM_SETBKCOLOR: v->bk = (COLORREF)lp; InvalidateRect(h, NULL, TRUE); return TRUE;
    case LVM_GETTEXTCOLOR: return v->fg;
    case LVM_SETTEXTCOLOR: v->fg = (COLORREF)lp; InvalidateRect(h, NULL, TRUE); return TRUE;
    case LVM_GETTEXTBKCOLOR: return v->textbk;
    case LVM_SETTEXTBKCOLOR: v->textbk = (COLORREF)lp; InvalidateRect(h, NULL, TRUE); return TRUE;
    case LVM_GETIMAGELIST: return wp < 3 ? (LRESULT)v->il[wp] : 0;
    case LVM_SETIMAGELIST: {
        if (wp >= 3)
            return 0;
        HIMAGELIST o = v->il[wp];
        v->il[wp] = (HIMAGELIST)lp;
        relayout(h, v);
        return (LRESULT)o;
    }
    case LVM_GETITEMCOUNT: return v->n;
    case LVM_SETITEMCOUNT:
        if (GetWindowLongA(h, GWL_STYLE) & LVS_OWNERDATA) {
            /* virtual items: storage for their states, texts asked for */
            int n = (int)wp;
            for (int i = n; i < v->n; i++)
                free_item(&v->it[i]);
            if (n > v->n && grow(v, n))
                for (int i = v->n; i < n; i++) {
                    memset(&v->it[i], 0, sizeof v->it[i]);
                    v->it[i].text = CB_TEXT;
                    v->it[i].image = I_IMAGECALLBACK;
                }
            if (n <= v->cap)
                v->n = n;
            if (v->focus >= v->n)
                v->focus = -1;
            for (int i = 0; i < v->n; i++)
                for (int c = 1; c < v->ncol; c++)
                    set_sub(&v->it[i], v->col[c].sub ? v->col[c].sub : c, LPSTR_TEXTCALLBACKA);
            update_scroll(h, v);
            InvalidateRect(h, NULL, TRUE);
        } else {
            grow(v, (int)wp);
        }
        return TRUE;
    case LVM_GETITEMA: return get_item(h, v, (LVITEMA *)lp);
    case LVM_SETITEMA: return set_item(h, v, (const LVITEMA *)lp);
    case LVM_INSERTITEMA: return insert_item(h, v, (const LVITEMA *)lp);
    case LVM_DELETEITEM: return delete_item(h, v, (int)wp);
    case LVM_DELETEALLITEMS: delete_all(h, v); return TRUE;
    case LVM_GETCALLBACKMASK: return v->cbmask;
    case LVM_SETCALLBACKMASK: v->cbmask = (UINT)wp; return TRUE;
    case LVM_GETNEXTITEM: return next_item(h, v, (int)wp, LOWORD(lp));
    case LVM_FINDITEMA: return find_item(h, v, (int)wp, (const LVFINDINFOA *)lp);
    case LVM_GETITEMRECT: {
        RECT *r = (RECT *)lp;
        if (!r || (int)wp < 0 || (int)wp >= v->n)
            return FALSE;
        int code = r->left;
        item_rect(h, v, (int)wp, r);
        if (view(h) != LVS_ICON && code != LVIR_BOUNDS) {
            int x = r->left + ((v->exs & LVS_EX_CHECKBOXES) ? 16 : 0), sx = 0, sy = 0;
            if (v->il[LVSIL_SMALL])
                ImageList_GetIconSize(v->il[LVSIL_SMALL], &sx, &sy), sx += 2;
            int right0 = view(h) == LVS_REPORT ? r->left + col_width(v, 0) : r->right;
            if (code == LVIR_ICON)
                r->left = x, r->right = x + sx;
            else if (code == LVIR_LABEL)
                r->left = x + sx, r->right = right0;
            else if (code == LVIR_SELECTBOUNDS)
                r->left = x, r->right = (v->exs & LVS_EX_FULLROWSELECT) ? r->right : right0;
        }
        return TRUE;
    }
    case LVM_GETSUBITEMRECT: {
        RECT *r = (RECT *)lp;
        if (!r || (int)wp < 0 || (int)wp >= v->n || view(h) != LVS_REPORT)
            return FALSE;
        int sub = r->top;
        item_rect(h, v, (int)wp, r);
        if (sub > 0 && sub < v->ncol) {
            int x = r->left;
            for (int c = 0; c < sub; c++)
                x += col_width(v, c);
            r->left = x;
            r->right = x + col_width(v, sub);
        }
        return TRUE;
    }
    case LVM_SETITEMPOSITION: case LVM_SETITEMPOSITION32: case LVM_ARRANGE: return TRUE;
    case LVM_GETITEMPOSITION: {
        RECT r;
        if (!lp || (int)wp < 0 || (int)wp >= v->n)
            return FALSE;
        item_rect(h, v, (int)wp, &r);
        ((POINT *)lp)->x = r.left;
        ((POINT *)lp)->y = r.top;
        return TRUE;
    }
    case LVM_GETSTRINGWIDTHA: return text_width(h, v, (const char *)lp);
    case LVM_HITTEST: case LVM_SUBITEMHITTEST: {
        LVHITTESTINFO *hi = (LVHITTESTINFO *)lp;
        if (!hi)
            return -1;
        if (m == LVM_SUBITEMHITTEST && view(h) == LVS_REPORT) {
            hi->iItem = report_hit(h, v, hi->pt.x, hi->pt.y, 1, &hi->flags, &hi->iSubItem);
        } else {
            hi->iItem = hit_item(h, v, hi->pt.x, hi->pt.y, &hi->flags);
            if (m == LVM_SUBITEMHITTEST)
                hi->iSubItem = 0;
        }
        return hi->iItem;
    }
    case LVM_ENSUREVISIBLE: ensure_visible(h, v, (int)wp, (int)lp); return TRUE;
    case LVM_SCROLL:
        if (view(h) == LVS_REPORT) {
            if (lp)
                scroll_to(h, v, v->top + (int)lp / imax(v->rowh, 1));
            if (wp) {
                v->hpos = imax(0, v->hpos + (int)wp);
                update_scroll(h, v);
                InvalidateRect(h, NULL, TRUE);
            }
        } else if (view(h) == LVS_LIST) {
            scroll_to(h, v, v->top + (int)wp / imax(v->colw, 1));
        } else {
            scroll_to(h, v, v->top + (int)lp / imax(view(h) == LVS_ICON ? v->cellh : v->rowh, 1));
        }
        return TRUE;
    case LVM_REDRAWITEMS: case LVM_UPDATE:
        InvalidateRect(h, NULL, TRUE);
        return TRUE;
    case LVM_GETCOLUMNA: return get_col(v, (int)wp, (LVCOLUMNA *)lp);
    case LVM_SETCOLUMNA: return set_col(h, v, (int)wp, (const LVCOLUMNA *)lp);
    case LVM_INSERTCOLUMNA: return insert_col(h, v, (int)wp, (const LVCOLUMNA *)lp);
    case LVM_DELETECOLUMN: {
        int i = (int)wp;
        if (i < 0 || i >= v->ncol)
            return FALSE;
        SendMessageA(v->hdr, HDM_DELETEITEM, i, 0);
        memmove(&v->col[i], &v->col[i + 1], (v->ncol - i - 1) * sizeof *v->col);
        v->ncol--;
        update_scroll(h, v);
        InvalidateRect(h, NULL, TRUE);
        return TRUE;
    }
    case LVM_GETCOLUMNWIDTH:
        if (view(h) == LVS_LIST)
            return v->colw;
        return (int)wp >= 0 && (int)wp < v->ncol ? col_width(v, (int)wp) : 0;
    case LVM_SETCOLUMNWIDTH: return set_col_width(h, v, (int)wp, (short)LOWORD(lp));
    case LVM_GETHEADER: return (LRESULT)v->hdr;
    case LVM_GETVIEWRECT: case LVM_GETORIGIN: {
        if (!lp)
            return FALSE;
        if (m == LVM_GETORIGIN) {
            POINT *p = (POINT *)lp;
            p->x = view(h) == LVS_REPORT ? v->hpos : 0;
            p->y = view(h) == LVS_ICON ? v->top * v->cellh : view(h) == LVS_SMALLICON ? v->top * v->rowh : 0;
            return view(h) != LVS_REPORT && view(h) != LVS_LIST;
        }
        RECT *r = (RECT *)lp;
        GetClientRect(h, r);
        if (v->n) {
            RECT a, b;
            item_rect(h, v, 0, &a);
            item_rect(h, v, v->n - 1, &b);
            UnionRect(r, &a, &b);
        }
        return TRUE;
    }
    case LVM_GETTOPINDEX:
        switch (view(h)) {
        case LVS_REPORT: return v->top;
        case LVS_LIST: return v->top * rows_visible(h, v);
        default: return 0;
        }
    case LVM_GETCOUNTPERPAGE: {
        if (view(h) == LVS_REPORT)
            return rows_visible(h, v);
        if (view(h) == LVS_LIST)
            return rows_visible(h, v) * page(h, v);
        return v->n;
    }
    case LVM_GETSELECTEDCOUNT: {
        int c = 0;
        for (int i = 0; i < v->n; i++)
            c += (v->it[i].state & LVIS_SELECTED) != 0;
        return c;
    }
    case LVM_SETITEMSTATE: {
        const LVITEMA *li = (const LVITEMA *)lp;
        if (!li)
            return FALSE;
        if ((int)wp == -1) {
            for (int i = 0; i < v->n; i++)
                set_state(h, v, i, li->state, li->stateMask);
            return TRUE;
        }
        if ((int)wp < 0 || (int)wp >= v->n)
            return FALSE;
        return set_state(h, v, (int)wp, li->state, li->stateMask);
    }
    case LVM_GETITEMSTATE:
        return (int)wp >= 0 && (int)wp < v->n ? v->it[wp].state & (UINT)lp : 0;
    case LVM_GETITEMTEXTA: {
        LVITEMA *li = (LVITEMA *)lp;
        if (!li || (int)wp < 0 || (int)wp >= v->n || !li->pszText || li->cchTextMax <= 0)
            return 0;
        char b[260];
        const char *t = item_text(h, v, (int)wp, li->iSubItem, b, sizeof b);
        strncpy_(li->pszText, t, (unsigned)li->cchTextMax);
        return (LRESULT)strlen(li->pszText);
    }
    case LVM_SETITEMTEXTA: {
        LVITEMA *li = (LVITEMA *)lp;
        if (!li)
            return FALSE;
        LVITEMA c = *li;
        c.mask = LVIF_TEXT;
        c.iItem = (int)wp;
        return set_item(h, v, &c);
    }
    case LVM_SORTITEMS: sort_items(h, v, wp, (PFNLVCOMPARE)lp); return TRUE;
    case LVM_GETEDITCONTROL: return (LRESULT)v->edit;
    case LVM_EDITLABELA: return (LRESULT)edit_label(h, v, (int)wp);
    case WM_COMMAND:
        /* the label's edit box: kept to the text's size, ended when it
         * loses the focus; nothing goes on to the parent */
        if (v->edit && (HWND)lp == v->edit) {
            if (HIWORD(wp) == EN_KILLFOCUS)
                end_edit(h, v, 1);
            else if (HIWORD(wp) == EN_UPDATE || HIWORD(wp) == EN_CHANGE)
                fit_edit(h, v);
        }
        return 0;
    case LVM_CREATEDRAGIMAGE: return 0;
    case LVM_GETISEARCHSTRINGA: return 0;
    case LVM_SETICONSPACING: {
        LRESULT o = MAKELONG(v->cellw, v->cellh);
        if ((short)LOWORD(lp) > 0)
            v->cellw = (short)LOWORD(lp);
        if ((short)HIWORD(lp) > 0)
            v->cellh = (short)HIWORD(lp);
        InvalidateRect(h, NULL, TRUE);
        return o;
    }
    case LVM_GETITEMSPACING:
        return wp ? MAKELONG(v->colw, v->rowh) : MAKELONG(v->cellw, v->cellh);
    case LVM_SETEXTENDEDLISTVIEWSTYLE: {
        DWORD o = v->exs, mask = wp ? (DWORD)wp : 0xFFFFFFFF;
        v->exs = (v->exs & ~mask) | ((DWORD)lp & mask);
        if ((v->exs & LVS_EX_CHECKBOXES) && !(o & LVS_EX_CHECKBOXES))
            for (int i = 0; i < v->n; i++)
                if (!(v->it[i].state & LVIS_STATEIMAGEMASK))
                    v->it[i].state |= INDEXTOSTATEIMAGEMASK(1);
        relayout(h, v);
        return o;
    }
    case LVM_GETEXTENDEDLISTVIEWSTYLE: return v->exs;
    case LVM_SETCOLUMNORDERARRAY: case LVM_GETCOLUMNORDERARRAY:
        return v->hdr ? SendMessageA(v->hdr, m == LVM_SETCOLUMNORDERARRAY ? HDM_SETORDERARRAY : HDM_GETORDERARRAY,
                                     wp, lp) : 0;
    case LVM_SETHOTITEM: case LVM_GETHOTITEM: case LVM_SETHOTCURSOR: case LVM_GETHOTCURSOR:
    case LVM_APPROXIMATEVIEWRECT: case LVM_SETWORKAREAS: case LVM_GETWORKAREAS: case LVM_GETNUMBEROFWORKAREAS:
    case LVM_GETSELECTIONMARK: case LVM_SETSELECTIONMARK: case LVM_SETHOVERTIME: case LVM_GETHOVERTIME:
    case LVM_SETTOOLTIPS: case LVM_GETTOOLTIPS: case LVM_SETBKIMAGEA: case LVM_GETBKIMAGEA:
        if (m == LVM_GETSELECTIONMARK)
            return v->anchor;
        if (m == LVM_SETSELECTIONMARK) {
            int o = v->anchor;
            v->anchor = (int)lp;
            return o;
        }
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}
