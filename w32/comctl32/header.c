/* COMCTL32.DLL for win98rw: the header control (SysHeader32), alone or
 * on top of a report list view.
 *
 * Items with text, width, format (left, right, centre), an image, a bitmap
 * and an lParam, shown in their own order (HDM_SETORDERARRAY, HDI_ORDER;
 * HDS_DRAGDROP lets the user drag an item to another place). Buttons
 * (HDS_BUTTONS) press and send HDN_ITEMCLICK; dragging a divider sends
 * HDN_BEGINTRACK, HDN_TRACK while moving and HDN_ENDTRACK (a non-zero
 * answer to BEGINTRACK refuses), and every change sends HDN_ITEMCHANGING /
 * HDN_ITEMCHANGED, in Unicode when the parent asked for it with
 * WM_NOTIFYFORMAT. HDM_LAYOUT gives the height from the font (the system
 * font until WM_SETFONT). Drawing sends NM_CUSTOMDRAW.
 *
 * Behaviour that programs see:
 * - an insert with an empty mask fails; width, format and lParam are
 *   taken on insert whatever the mask says;
 * - HDF_STRING and HDF_BITMAP follow whether the item has text or a
 *   bitmap; HDF_IMAGE is set when an image is given and stays;
 * - HDM_GETITEM with a mask bit it does not know returns only the fields
 *   of the first header version;
 * - HDM_SETORDERARRAY moves each listed item to its place in turn and
 *   skips numbers that are no item.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cc.h"

struct hitem {
    char *text;
    int cx, fmt, image;
    LPARAM lp;
    HBITMAP bm;
};
struct hdr {
    struct hitem *it;
    int *ord;                   /* ord[position] = item index */
    int n, cap;
    HFONT font;
    HIMAGELIST il;
    int press, track, trackx, trackcx, scroll;     /* scroll: x offset (list view) */
    int pressed_in;
    int drag, dragx, dragging;  /* HDS_DRAGDROP: item, start x, moved far enough */
    int hotdiv;                 /* HDM_SETHOTDIVIDER, -1 none */
    int filter_timeout;
    BOOL unicode;
};

#define GRIP 8                  /* the pixels on each side of a divider that belong to it */
#define HDI_ALL_V1 (HDI_WIDTH | HDI_TEXT | HDI_FORMAT | HDI_LPARAM | HDI_BITMAP)
#define HDI_KNOWN (HDI_ALL_V1 | HDI_IMAGE | HDI_DI_SETITEM | HDI_ORDER | HDI_FILTER)

static int pos_of(struct hdr *d, int i)
{
    for (int p = 0; p < d->n; p++)
        if (d->ord[p] == i)
            return p;
    return -1;
}

static int item_left(struct hdr *d, int i)
{
    int x = -d->scroll, p = pos_of(d, i);
    for (int k = 0; k < p; k++)
        x += d->it[d->ord[k]].cx;
    return x;
}

static void item_rect(HWND h, struct hdr *d, int i, RECT *r)
{
    RECT c;
    GetClientRect(h, &c);
    r->left = item_left(d, i);
    r->right = r->left + (i < d->n ? d->it[i].cx : 0);
    r->top = 0;
    r->bottom = c.bottom;
}

/* hit: item index; *div is set when on the divider at the right end of that
 * item, to HHT_ONDIVOPEN when the item has no width and would be opened. An
 * item gives a quarter of its width at most to the dividers at its ends. */
static int hit(struct hdr *d, int x, UINT *div)
{
    *div = 0;
    int left = -d->scroll, before = -1, open = 0;       /* the item at the left end */
    for (int p = 0; p < d->n; p++) {
        int i = d->ord[p], w = d->it[i].cx, grip = imin(GRIP, w / 4);
        if (w && x >= left && x < left + w) {
            if (before >= 0 && x < left + grip) {
                *div = open && x > left ? HHT_ONDIVOPEN : HHT_ONDIVIDER;
                return before;
            }
            if (x >= left + w - grip)
                *div = HHT_ONDIVIDER;
            return i;
        }
        left += w;
        before = i;
        open = !w;
    }
    if (before < 0 || x < left || x >= left + GRIP)
        return -1;
    *div = open && x > left ? HHT_ONDIVOPEN : HHT_ONDIVIDER;
    return before;
}

static HFONT font_of(struct hdr *d) { return d->font ? d->font : (HFONT)GetStockObject(SYSTEM_FONT); }

/* whatever the borders */
static int height(HWND h, struct hdr *d) { return cc_font_height(h, font_of(d), NULL) + 4; }

/* -------------------------------------------------------------- notify */

static WCHAR *to_wide(const char *s)
{
    int n = MultiByteToWideChar(CP_ACP, 0, s, -1, NULL, 0);
    WCHAR *w = mem_alloc((unsigned)imax(n, 1) * sizeof(WCHAR));
    if (w) {
        w[0] = 0;
        MultiByteToWideChar(CP_ACP, 0, s, -1, w, n);
    }
    return w;
}

/* codeA is the ANSI code; a Unicode parent gets the W code (20 lower)
 * and the item's text in Unicode. */
static LRESULT hnotify(HWND h, struct hdr *d, UINT codeA, int i, int button, HDITEMA *item)
{
    NMHEADERA n;
    memset(&n, 0, sizeof n);
    n.iItem = i;
    n.iButton = button;
    n.pitem = item;
    if (!d->unicode)
        return cc_notify(h, codeA, &n.hdr);
    HDITEMW w;
    WCHAR *wt = NULL;
    if (item) {
        memcpy(&w, item, sizeof w);
        if ((item->mask & HDI_TEXT) && item->pszText && item->pszText != LPSTR_TEXTCALLBACKA) {
            wt = to_wide(item->pszText);
            w.pszText = wt;
        }
        n.pitem = (HDITEMA *)&w;
    }
    LRESULT r = cc_notify(h, codeA - (HDN_ITEMCHANGINGA - HDN_ITEMCHANGINGW), &n.hdr);
    if (item) {
        /* the parent may change the width or order it is asked about */
        item->cxy = w.cxy;
        item->iOrder = w.iOrder;
    }
    mem_free(wt);
    return r;
}

static LRESULT custom(HWND h, HDC dc, DWORD stage, DWORD_PTR spec, LPARAM ilp, RECT *r, UINT state)
{
    NMCUSTOMDRAW cd;
    memset(&cd, 0, sizeof cd);
    cd.dwDrawStage = stage;
    cd.hdc = dc;
    cd.rc = *r;
    cd.dwItemSpec = spec;
    cd.uItemState = state;
    cd.lItemlParam = ilp;
    return cc_notify(h, NM_CUSTOMDRAW, &cd.hdr);
}

/* ------------------------------------------------------------- drawing */

static void draw_item(HWND h, struct hdr *d, HDC dc, int i, RECT r, int down)
{
    struct hitem *it = &d->it[i];
    if (it->fmt & HDF_OWNERDRAW) {
        cc_drawitem(cc_parent(h), h, ODT_HEADER, i, down ? ODS_SELECTED : 0, dc, &r, it->lp);
        return;
    }
    FillRect(dc, &r, GetSysColorBrush(COLOR_3DFACE));
    if (down)
        DrawEdge(dc, &r, BDR_SUNKENOUTER, BF_RECT | BF_FLAT | BF_ADJUST);
    else
        DrawEdge(dc, &r, EDGE_RAISED, BF_RECT | BF_SOFT | BF_ADJUST);
    InflateRect(&r, -4, 0);
    if (down)
        OffsetRect(&r, 1, 1);
    if ((it->fmt & HDF_IMAGE) && d->il && it->image >= 0) {
        int cx, cy;
        ImageList_GetIconSize(d->il, &cx, &cy);
        ImageList_Draw(d->il, it->image, dc, r.left, r.top + (r.bottom - r.top - cy) / 2, ILD_TRANSPARENT);
        r.left += cx + 2;
    }
    if ((it->fmt & HDF_BITMAP) && it->bm) {
        BITMAP b;
        if (GetObjectA(it->bm, sizeof b, &b)) {
            HDC m = CreateCompatibleDC(dc);
            HGDIOBJ o = SelectObject(m, it->bm);
            int w = imin(b.bmWidth, r.right - r.left), y = r.top + (r.bottom - r.top - b.bmHeight) / 2;
            int x = (it->fmt & HDF_BITMAP_ON_RIGHT) ? r.right - w : r.left;
            BitBlt(dc, x, y, w, b.bmHeight, m, 0, 0, SRCCOPY);
            SelectObject(m, o);
            DeleteDC(m);
            if (it->fmt & HDF_BITMAP_ON_RIGHT)
                r.right -= w + 2;
            else
                r.left += w + 2;
        }
    }
    if (it->text && (it->fmt & HDF_STRING)) {
        UINT al = (it->fmt & HDF_JUSTIFYMASK) == HDF_RIGHT ? DT_RIGHT
                : (it->fmt & HDF_JUSTIFYMASK) == HDF_CENTER ? DT_CENTER : DT_LEFT;
        cc_text(dc, it->text, &r, al | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, 0);
    }
}

static void paint(HWND h, struct hdr *d, HDC given)
{
    PAINTSTRUCT ps;
    HDC dc = given ? given : BeginPaint(h, &ps);
    RECT c;
    GetClientRect(h, &c);
    HGDIOBJ of = SelectObject(dc, font_of(d));
    SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
    SetBkMode(dc, TRANSPARENT);
    /* A header only looks at item drawing and post-paint in the answer. */
    LRESULT cdr = custom(h, dc, CDDS_PREPAINT, 0, 0, &c, 0);
    int x = -d->scroll;
    for (int p = 0; p < d->n; p++) {
        int i = d->ord[p];
        struct hitem *it = &d->it[i];
        RECT r = { x, 0, x + it->cx, c.bottom };
        x += it->cx;
        if (r.right <= r.left)
            continue;
        int down = d->press == i && d->pressed_in;
        LRESULT icd = CDRF_DODEFAULT;
        if ((cdr & CDRF_NOTIFYITEMDRAW) && !(it->fmt & HDF_OWNERDRAW))
            icd = custom(h, dc, CDDS_ITEMPREPAINT, (DWORD_PTR)i, it->lp, &r, down ? CDIS_SELECTED : 0);
        if (!(icd & CDRF_SKIPDEFAULT))
            draw_item(h, d, dc, i, r, down);
        if (icd & CDRF_NOTIFYPOSTPAINT)
            custom(h, dc, CDDS_ITEMPOSTPAINT, (DWORD_PTR)i, it->lp, &r, 0);
    }
    if (x < c.right) {      /* the empty part to the right */
        RECT r = { x, 0, c.right, c.bottom };
        FillRect(dc, &r, GetSysColorBrush(COLOR_3DFACE));
        DrawEdge(dc, &r, EDGE_RAISED, BF_RECT | BF_SOFT);
    }
    if (d->hotdiv >= 0 && d->hotdiv <= d->n) {
        int hx = -d->scroll;
        for (int p = 0; p < d->hotdiv; p++)
            hx += d->it[d->ord[p]].cx;
        RECT r = { hx - 1, 0, hx + 1, c.bottom };
        FillRect(dc, &r, GetSysColorBrush(COLOR_HIGHLIGHT));
    }
    if (cdr & CDRF_NOTIFYPOSTPAINT)
        custom(h, dc, CDDS_POSTPAINT, 0, 0, &c, 0);
    SelectObject(dc, of);
    if (!given)
        EndPaint(h, &ps);
}

/* ------------------------------------------------------------- items */

static void fix_format(struct hitem *it)
{
    it->fmt = (it->fmt & ~(HDF_STRING | HDF_BITMAP)) | (it->text ? HDF_STRING : 0) | (it->bm ? HDF_BITMAP : 0);
}

static void set_item(struct hitem *it, const HDITEMA *hi, int wide)
{
    if (hi->mask & HDI_WIDTH)
        it->cx = imax(0, hi->cxy);
    if (hi->mask & HDI_FORMAT)
        it->fmt = hi->fmt;
    if (hi->mask & HDI_TEXT) {
        mem_free(it->text);
        it->text = NULL;
        if (hi->pszText == LPSTR_TEXTCALLBACKA || (wide && hi->pszText == (LPSTR)LPSTR_TEXTCALLBACKW))
            it->text = cc_strdup("");
        else if (hi->pszText)
            it->text = wide ? cc_ansi((const WCHAR *)hi->pszText) : cc_strdup(hi->pszText);
    }
    if (hi->mask & HDI_LPARAM)
        it->lp = hi->lParam;
    if (hi->mask & HDI_IMAGE) {
        it->image = hi->iImage;
        it->fmt |= HDF_IMAGE;
    }
    if (hi->mask & HDI_BITMAP)
        it->bm = hi->hbm;
    if (hi->mask & (HDI_TEXT | HDI_BITMAP | HDI_FORMAT))
        fix_format(it);
}

static void get_item(struct hdr *d, int i, HDITEMA *hi, int wide)
{
    struct hitem *it = &d->it[i];
    UINT mask = hi->mask;
    if (mask & ~HDI_KNOWN)
        mask &= HDI_ALL_V1;
    if (mask & HDI_WIDTH)
        hi->cxy = it->cx;
    if ((mask & HDI_TEXT) && hi->pszText && hi->cchTextMax > 0) {
        const char *s = it->text ? it->text : "";
        if (wide) {
            if (!MultiByteToWideChar(CP_ACP, 0, s, -1, (WCHAR *)hi->pszText, hi->cchTextMax))
                ((WCHAR *)hi->pszText)[hi->cchTextMax - 1] = 0;
        } else
            strncpy_(hi->pszText, s, (unsigned)hi->cchTextMax);
    } else if (mask & HDI_TEXT)
        hi->pszText = NULL;
    if (mask & HDI_FORMAT)
        hi->fmt = it->fmt;
    if (mask & HDI_LPARAM)
        hi->lParam = it->lp;
    if (mask & HDI_IMAGE)
        hi->iImage = it->image;
    if (mask & HDI_BITMAP)
        hi->hbm = it->bm;
    if (mask & HDI_ORDER)
        hi->iOrder = pos_of(d, i);
}

/* moves item i to order position p (taken out first, then put back) */
static void move_to(struct hdr *d, int i, int p)
{
    int a = pos_of(d, i);
    if (a < 0 || p < 0 || p >= d->n || a == p)
        return;
    memmove(&d->ord[a], &d->ord[a + 1], (unsigned)(d->n - a - 1) * sizeof(int));
    memmove(&d->ord[p + 1], &d->ord[p], (unsigned)(d->n - 1 - p) * sizeof(int));
    d->ord[p] = i;
}

static int insert_item(HWND h, struct hdr *d, int i, const HDITEMA *hi, int wide)
{
    if (!hi || !hi->mask)
        return -1;
    int cap = d->cap;
    int *ord = cc_grow(d->ord, &cap, d->n, d->n + 1, sizeof *ord);
    if (!ord)
        return -1;
    d->ord = ord;
    struct hitem *all = cc_grow(d->it, &d->cap, d->n, d->n + 1, sizeof *all);
    if (!all)
        return -1;
    d->it = all;
    if (i < 0 || i > d->n)
        i = d->n;
    memmove(&d->it[i + 1], &d->it[i], (unsigned)(d->n - i) * sizeof *d->it);
    struct hitem *it = &d->it[i];
    memset(it, 0, sizeof *it);
    it->image = -1;
    /* width, format and lParam are kept whatever the mask */
    HDITEMA ins = *hi;
    ins.mask |= HDI_WIDTH | HDI_FORMAT | HDI_LPARAM;
    set_item(it, &ins, wide);
    fix_format(it);
    for (int k = 0; k < d->n; k++)
        if (d->ord[k] >= i)
            d->ord[k]++;
    int p = (hi->mask & HDI_ORDER) ? imax(0, imin(hi->iOrder, d->n)) : i;
    memmove(&d->ord[p + 1], &d->ord[p], (unsigned)(d->n - p) * sizeof(int));
    d->ord[p] = i;
    d->n++;
    InvalidateRect(h, NULL, TRUE);
    cc_event(EVENT_OBJECT_CREATE, h, i + 1);
    return i;
}

static BOOL delete_item(HWND h, struct hdr *d, int i)
{
    if (i < 0 || i >= d->n)
        return FALSE;
    cc_event(EVENT_OBJECT_DESTROY, h, i + 1);
    if (DATA(h) != d || i >= d->n)
        return FALSE;
    mem_free(d->it[i].text);
    memmove(&d->it[i], &d->it[i + 1], (unsigned)(d->n - i - 1) * sizeof *d->it);
    int p = pos_of(d, i);
    memmove(&d->ord[p], &d->ord[p + 1], (unsigned)(d->n - p - 1) * sizeof(int));
    d->n--;
    for (int k = 0; k < d->n; k++)
        if (d->ord[k] > i)
            d->ord[k]--;
    InvalidateRect(h, NULL, TRUE);
    return TRUE;
}

/* A new width is drawn before the parent hears of it, and once more later. */
static void changed(HWND h, struct hdr *d, int i, HDITEMA *hi, int seen)
{
    int width = (hi->mask & HDI_WIDTH) != 0;
    if (seen || width)
        InvalidateRect(h, NULL, TRUE);
    if (width)
        UpdateWindow(h);
    if (DATA(h) != d)
        return;
    hnotify(h, d, HDN_ITEMCHANGEDA, i, 0, hi);
    if (width)
        InvalidateRect(h, NULL, FALSE);
}

static BOOL set_item_msg(HWND h, struct hdr *d, int i, const HDITEMA *hi, int wide)
{
    if (!hi || i < 0 || i >= d->n)
        return FALSE;
    HDITEMA copy = *hi;
    char *atext = NULL;
    if (wide && (hi->mask & HDI_TEXT) && hi->pszText && hi->pszText != (LPSTR)LPSTR_TEXTCALLBACKW)
        copy.pszText = atext = cc_ansi((const WCHAR *)hi->pszText);
    if (hnotify(h, d, HDN_ITEMCHANGINGA, i, 0, &copy)) {
        mem_free(atext);
        return FALSE;
    }
    set_item(&d->it[i], hi, wide);
    int seen = (hi->mask & (HDI_TEXT | HDI_FORMAT | HDI_BITMAP | HDI_IMAGE)) != 0;
    if ((hi->mask & HDI_ORDER) && hi->iOrder >= 0 && hi->iOrder < d->n) {
        seen |= d->ord[hi->iOrder] != i;
        move_to(d, i, hi->iOrder);
        cc_event(EVENT_OBJECT_REORDER, h, 0);
    }
    changed(h, d, i, &copy, seen);
    mem_free(atext);
    return TRUE;
}

static int change_width(HWND h, struct hdr *d, int i, int cx)
{
    HDITEMA hi;
    memset(&hi, 0, sizeof hi);
    hi.mask = HDI_WIDTH;
    hi.cxy = imax(0, cx);
    if (hnotify(h, d, HDN_ITEMCHANGINGA, i, 0, &hi))
        return 0;
    d->it[i].cx = hi.cxy;
    changed(h, d, i, &hi, 0);
    return 1;
}

/* an image list holding a picture of item i, for dragging */
static HIMAGELIST drag_image(HWND h, struct hdr *d, int i)
{
    if (i < 0 || i >= d->n)
        return NULL;
    RECT r;
    item_rect(h, d, i, &r);
    int w = imax(1, r.right - r.left), ht = imax(1, r.bottom - r.top);
    HDC sdc = GetDC(h);
    HDC m = CreateCompatibleDC(sdc);
    HBITMAP bm = CreateCompatibleBitmap(sdc, w, ht);
    ReleaseDC(h, sdc);
    if (!m || !bm) {
        if (m) DeleteDC(m);
        if (bm) DeleteObject(bm);
        return NULL;
    }
    HGDIOBJ ob = SelectObject(m, bm), of = SelectObject(m, font_of(d));
    SetBkMode(m, TRANSPARENT);
    RECT ir = { 0, 0, w, ht };
    draw_item(h, d, m, i, ir, 0);
    SelectObject(m, of);
    SelectObject(m, ob);
    DeleteDC(m);
    HIMAGELIST il = ImageList_Create(w, ht, ILC_COLORDDB, 1, 1);
    if (il)
        ImageList_Add(il, bm, NULL);
    DeleteObject(bm);
    return il;
}

/* the order position a drag ending at x lands on */
static int drop_pos(struct hdr *d, int x)
{
    int left = -d->scroll;
    for (int p = 0; p < d->n; p++) {
        int w = d->it[d->ord[p]].cx;
        if (x < left + w)
            return p;
        left += w;
    }
    return d->n - 1;
}

LRESULT WINAPI header_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct hdr *d = DATA(h);
    if (!d && m != WM_NCCREATE)
        return DefWindowProcA(h, m, wp, lp);
    int wide = 0;
    switch (m) {
    case HDM_INSERTITEMW: m = HDM_INSERTITEMA; wide = 1; break;
    case HDM_GETITEMW: m = HDM_GETITEMA; wide = 1; break;
    case HDM_SETITEMW: m = HDM_SETITEMA; wide = 1; break;
    }
    switch (m) {
    case WM_NCCREATE:
        d = mem_alloc(sizeof *d);
        if (!d)
            return FALSE;
        d->press = d->track = d->drag = d->hotdiv = -1;
        d->filter_timeout = 1000;
        SET_DATA(h, d);
        return DefWindowProcA(h, m, wp, lp);
    case WM_CREATE:
        d->unicode = cc_created(h, cc_parent(h));
        return 0;
    case WM_NOTIFYFORMAT:
        if (lp == NF_REQUERY)
            d->unicode = cc_notifyformat(h);
        return d->unicode ? NFR_UNICODE : NFR_ANSI;
    case WM_NCDESTROY:
        for (int i = 0; i < d->n; i++)
            mem_free(d->it[i].text);
        mem_free(d->it);
        mem_free(d->ord);
        mem_free(d);
        SET_DATA(h, NULL);
        return DefWindowProcA(h, m, wp, lp);
    case WM_PAINT: case WM_PRINTCLIENT:
        paint(h, d, (HDC)wp);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_SETFONT:
        d->font = (HFONT)wp;        /* drawn with it the next time, whatever lp says */
        return 0;
    case WM_GETFONT:
        return (LRESULT)d->font;
    case WM_SETCURSOR: {
        POINT p;
        UINT div;
        GetCursorPos(&p);
        ScreenToClient(h, &p);
        if (d->track >= 0 || (hit(d, p.x, &div) >= 0 && div)) {
            SetCursor(LoadCursorA(NULL, IDC_SIZEWE));
            return TRUE;
        }
        break;
    }
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: {
        int x = GET_X_LPARAM_(lp);
        UINT div;
        int i = hit(d, x, &div);
        if (i < 0)
            return 0;
        if (div) {
            if (m == WM_LBUTTONDBLCLK) {
                hnotify(h, d, HDN_DIVIDERDBLCLICKA, i, 0, NULL);
                return 0;
            }
            HDITEMA hi;
            memset(&hi, 0, sizeof hi);
            hi.mask = HDI_WIDTH;
            hi.cxy = d->it[i].cx;
            if (hnotify(h, d, HDN_BEGINTRACKA, i, 0, &hi))
                return 0;
            d->track = i;
            d->trackx = x;
            d->trackcx = d->it[i].cx;
            SetCapture(h);
        } else {
            if (cc_style(h) & HDS_DRAGDROP) {
                d->drag = i;
                d->dragx = x;
                d->dragging = 0;
            }
            if (cc_style(h) & HDS_BUTTONS) {
                d->press = i;
                d->pressed_in = 1;
                InvalidateRect(h, NULL, FALSE);
            }
            if (d->drag >= 0 || d->press >= 0)
                SetCapture(h);
        }
        return 0;
    }
    case WM_MOUSEMOVE:
        if (d->track >= 0) {
            int cx = imax(0, d->trackcx + GET_X_LPARAM_(lp) - d->trackx);
            HDITEMA hi;
            memset(&hi, 0, sizeof hi);
            hi.mask = HDI_WIDTH;
            hi.cxy = cx;
            if (!hnotify(h, d, HDN_TRACKA, d->track, 0, &hi))
                change_width(h, d, d->track, cx);
            return 0;
        }
        if (d->drag >= 0 && !d->dragging && imax(GET_X_LPARAM_(lp) - d->dragx, d->dragx - GET_X_LPARAM_(lp)) > GetSystemMetrics(SM_CXDRAG)) {
            if (cc_notify(h, HDN_BEGINDRAG, &(NMHEADERA){ .iItem = d->drag }.hdr)) {
                d->drag = -1;
            } else {
                d->dragging = 1;
                d->press = -1;
            }
        }
        if (d->drag >= 0 && d->dragging) {
            int p = drop_pos(d, GET_X_LPARAM_(lp));
            if (p != d->hotdiv) {
                d->hotdiv = p > pos_of(d, d->drag) ? p + 1 : p;
                InvalidateRect(h, NULL, FALSE);
            }
        } else if (d->press >= 0) {
            RECT r;
            item_rect(h, d, d->press, &r);
            POINT p = { GET_X_LPARAM_(lp), GET_Y_LPARAM_(lp) };
            int in = PtInRect(&r, p);
            if (in != d->pressed_in) {
                d->pressed_in = in;
                InvalidateRect(h, &r, FALSE);
            }
        }
        return 0;
    case WM_LBUTTONUP:
        if (d->track >= 0) {
            int i = d->track;
            d->track = -1;
            ReleaseCapture();
            HDITEMA hi;
            memset(&hi, 0, sizeof hi);
            hi.mask = HDI_WIDTH;
            hi.cxy = d->it[i].cx;
            hnotify(h, d, HDN_ENDTRACKA, i, 0, &hi);
        } else if (d->drag >= 0 && d->dragging) {
            int i = d->drag, p = drop_pos(d, GET_X_LPARAM_(lp));
            d->drag = -1;
            d->hotdiv = -1;
            ReleaseCapture();
            HDITEMA hi;
            memset(&hi, 0, sizeof hi);
            hi.mask = HDI_ORDER;
            hi.iOrder = p;
            NMHEADERA n;
            memset(&n, 0, sizeof n);
            n.iItem = i;
            n.pitem = &hi;
            if (!cc_notify(h, HDN_ENDDRAG, &n.hdr)) {
                move_to(d, i, hi.iOrder);
                cc_event(EVENT_OBJECT_REORDER, h, 0);
            }
            InvalidateRect(h, NULL, TRUE);
        } else if (d->press >= 0) {
            int i = d->press, in = d->pressed_in;
            d->press = d->drag = -1;
            ReleaseCapture();
            InvalidateRect(h, NULL, FALSE);
            if (in)
                hnotify(h, d, HDN_ITEMCLICKA, i, 0, NULL);
        } else if (d->drag >= 0) {
            d->drag = -1;
            ReleaseCapture();
        }
        return 0;
    case WM_RBUTTONUP:
        cc_notify(h, NM_RCLICK, NULL);
        return DefWindowProcA(h, m, wp, lp);
    case WM_CAPTURECHANGED:
        if ((HWND)lp != h && (d->track >= 0 || d->press >= 0 || d->drag >= 0)) {
            d->track = d->press = d->drag = d->hotdiv = -1;
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case WM_USER + 300:     /* ours (list view): horizontal scroll offset */
        d->scroll = (int)wp;
        InvalidateRect(h, NULL, TRUE);
        return 0;

    case HDM_GETITEMCOUNT:
        return d->n;
    case HDM_INSERTITEMA:
        return insert_item(h, d, (int)wp, (const HDITEMA *)lp, wide);
    case HDM_DELETEITEM:
        return delete_item(h, d, (int)wp);
    case HDM_GETITEMA:
        if (!lp || (int)wp < 0 || (int)wp >= d->n)
            return FALSE;
        get_item(d, (int)wp, (HDITEMA *)lp, wide);
        return TRUE;
    case HDM_SETITEMA:
        return set_item_msg(h, d, (int)wp, (const HDITEMA *)lp, wide);
    case HDM_LAYOUT: {
        HDLAYOUT *l = (HDLAYOUT *)lp;
        if (!l || !l->prc || !l->pwpos)
            return FALSE;
        int ht = (cc_style(h) & HDS_HIDDEN) ? 0 : height(h, d);
        l->pwpos->hwndInsertAfter = NULL;
        l->pwpos->x = l->prc->left;
        l->pwpos->y = l->prc->top;
        l->pwpos->cx = l->prc->right - l->prc->left;
        l->pwpos->cy = ht;
        l->pwpos->flags = SWP_NOZORDER | SWP_NOACTIVATE;
        l->prc->top += ht;
        return TRUE;
    }
    case HDM_GETITEMRECT:
        if ((int)wp < 0 || (int)wp >= d->n || !lp)
            return FALSE;
        item_rect(h, d, (int)wp, (RECT *)lp);
        return TRUE;
    case HDM_HITTEST: {
        HDHITTESTINFO *hi = (HDHITTESTINFO *)lp;
        if (!hi)
            return -1;
        UINT div;
        RECT c;
        GetClientRect(h, &c);
        hi->flags = 0;
        hi->iItem = -1;
        if (hi->pt.y < 0)
            hi->flags |= HHT_ABOVE;
        else if (hi->pt.y >= c.bottom)
            hi->flags |= HHT_BELOW;
        if (hi->pt.x < 0)
            hi->flags |= HHT_TOLEFT;
        else if (hi->pt.x >= c.right)
            hi->flags |= HHT_TORIGHT;
        if (hi->flags)
            return -1;
        hi->iItem = hit(d, hi->pt.x, &div);
        hi->flags = hi->iItem < 0 ? HHT_NOWHERE : div ? div : HHT_ONHEADER;
        return hi->iItem;
    }
    case HDM_SETIMAGELIST:
        return (LRESULT)cc_swap(d->il, (HIMAGELIST)lp);
    case HDM_GETIMAGELIST:
        return (LRESULT)d->il;
    case HDM_ORDERTOINDEX:
        return (int)wp >= 0 && (int)wp < d->n ? d->ord[wp] : (LRESULT)wp;
    case HDM_GETORDERARRAY:
        if (!lp || (int)wp != d->n)
            return FALSE;
        memcpy((int *)lp, d->ord, (unsigned)d->n * sizeof(int));
        return TRUE;
    case HDM_SETORDERARRAY: {
        if ((int)wp != d->n)
            return FALSE;
        const int *a = (const int *)lp;
        for (int p = 0; a && p < d->n; p++)
            if (a[p] >= 0 && a[p] < d->n)
                move_to(d, a[p], p);
        InvalidateRect(h, NULL, TRUE);
        cc_event(EVENT_OBJECT_REORDER, h, 0);
        return TRUE;
    }
    case HDM_CREATEDRAGIMAGE:
        return (LRESULT)drag_image(h, d, (int)wp);
    case HDM_SETHOTDIVIDER: {
        int div = (int)lp;
        if (wp) {
            /* a point: the divider nearest to it */
            int x = (short)LOWORD(lp), left = -d->scroll;
            div = d->n;
            for (int p = 0; p < d->n; p++) {
                int w = d->it[d->ord[p]].cx;
                if (x < left + w) {
                    div = x < left + w / 2 ? p : p + 1;
                    break;
                }
                left += w;
            }
        }
        if (div != d->hotdiv) {
            d->hotdiv = div;
            InvalidateRect(h, NULL, FALSE);
        }
        return div;
    }
    case HDM_SETFILTERCHANGETIMEOUT:
        return cc_swap(d->filter_timeout, lp ? (int)lp : d->filter_timeout);
    case HDM_SETUNICODEFORMAT: return cc_swap(d->unicode, wp != 0);
    case HDM_GETUNICODEFORMAT:
        return d->unicode;
    }
    return DefWindowProcA(h, m, wp, lp);
}
